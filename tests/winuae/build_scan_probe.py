#!/usr/bin/env python3
"""Build a launcher timing probe in an isolated checkout copy."""

import argparse
from functools import partial
import shutil

import probe_build
import smoke


def replace_once(source, before, after):
    if source.count(before) != 1:
        raise RuntimeError(f'Could not locate the scan probe boundary {before!r}')
    return source.replace(before, after, 1)


def instrument_app(path):
    source = path.read_text()
    current_call = '\tstruct RepositoryScanResult result = scanRepositories(repositories, &progress);'
    current = current_call in source
    draft_call = '\tstruct RepositoryScanResult result = scanRepositories(repositories,\n'
    combined_call = ('\tstruct RepositoryScanResult result = scanAndSaveRepositories('
                     '&session->savedList, &draft, &progress);')
    combined = combined_call in source
    scan_dialog = current or draft_call in source or combined
    scan_call = (draft_call if scan_dialog else
                 '\tstruct RepositoryScanResult result = scanRepositories(session->repositories, drawer,\n')
    scan_with_progress = scan_call + '\t\t&session->settings, &progress);'
    guard = '\tif (result.save == REPOSITORY_SAVE_REQUEST)'
    save = '\t\tsaveGameList(window, &session->savedList);'
    save_probe = ('\t\tULONG saveStarted = scanPhaseStamp();\n'
                  '\t\tenum SavedListSaveResult saved = saveGameList(window, &session->savedList);\n'
                  '\t\tscanPhaseRecord(SCAN_SAVE, saveStarted);\n'
                  '\t\tif (saved == SAVED_LIST_SAVED && !result.error)\n'
                  '\t\t\tscanBenchSaveCommitted();')
    fresh_messages = 'nativeLocale.h' in source
    lookup = smoke.catalog_lookup_name(source)
    save_failure = (f'{lookup}(GLMSG_LIBRARY_ERROR_SAVE)' if fresh_messages else
                    'GetMBString(MSG_ListSaveFailed)')
    repository_failure = (f'{lookup}(GLMSG_SCAN_DRAWERS_ERROR_LOAD)' if fresh_messages else
                          'GetMBString(MSG_RepositoryLoadFailed)')
    save_function_end = f'\t\tshowError(window, {save_failure});\n'
    if 'SAVED_LIST_SAVED_CLEANUP_FAILED' in source:
        save_function_end += ('\telse if (saveResult == SAVED_LIST_SAVED_CLEANUP_FAILED)\n'
                              f'\t\tshowError(window, {lookup}(GLMSG_LIBRARY_ERROR_SAVE_CLEANUP));\n')
    save_function_end += '}'
    refreshed = ('\t\tshowGameCount(ui);\n'
                 '\t\tshowGame(ui, nativeListSelection(&ui->list));')
    if combined:
        scan = combined_call
        saving = ''
        before_save = ('\tprocess->pr_WindowPtr = oldWindow;\n'
                       '\tendWindowBusy(window, &busy);\n'
                       '\tdiscardRepositoryDraft(&draft);')
        save_probe = ''
    elif current:
        scan = current_call
        saving = f'{guard}\n\t{{\n\t\tdrawStatus(ui, {lookup}(GLMSG_LIBRARY_STATUS_SAVING));\n'
        current_save = '\t\tsaveResult = saveGameList(window, &session->savedList);'
        before_save = f'{saving}{current_save}\n\t}}'
        save_probe = ('\t\tULONG saveStarted = scanPhaseStamp();\n' + current_save + '\n'
                      '\t\tscanPhaseRecord(SCAN_SAVE, saveStarted);\n'
                      '\t\tif (saveResult == SAVED_LIST_SAVED && !result.error)\n'
                      '\t\t\tscanBenchSaveCommitted();')
    elif scan_with_progress in source:
        scan = scan_with_progress
        saving_status = (f'{lookup}(GLMSG_LIBRARY_STATUS_SAVING)' if fresh_messages else
                         'GetMBString(MSG_SavingGamelist)')
        saving = f'{guard}\n\t{{\n\t\tdrawStatus(ui, {saving_status});\n'
        before_save = f'{saving}{save}\n\t}}'
    else:
        scan = scan_call + '\t\t&session->settings);'
        saving = f'{guard}\n\t{{\n'
        before_save = f'{guard}\n{save}'
    wait = '\t\tif (Wait(windowSignal | SIGBREAKF_CTRL_C) & SIGBREAKF_CTRL_C)'
    # Previous revisions still use a separate menu ID and an offset for dispatch.
    direct_menu_actions = 'enum WindowAction' in source
    scan_command = 'CMD_SCAN_LIBRARY' if direct_menu_actions else 'MENU_SCAN'
    scan_action = scan_command if direct_menu_actions else f'MENU_COMMAND + {scan_command}'
    scan_case = f'\t\t\t\tcase {scan_action}:\n'
    scan_dispatch = (scan_case +
                     '\t\t\t\t\tif (scanSelectedRepository(ui, session) &&\n'
                     '\t\t\t\t\t    !refreshList(ui, GAME_LIST_RELOAD, NULL))\n'
                     '\t\t\t\t\t\treturn FALSE;')
    publish = '\tscanBenchPublish(nativeListCount(&ui.list));\n'
    startup = '\tif (runWindow(&ui, &session))'
    legacy_load = ('\tif (!loadNativeRepositories(&session.repositories))\n'
                   f'\t\tshowError(ui.window, {repository_failure});')
    publish_at = ((startup, publish + startup) if scan_dialog else
                  (legacy_load, legacy_load + '\n\telse if (session.repositories)\n\t' + publish.rstrip()))
    # A scan through the drawer dialog starts after the user confirms it.
    dispatch = scan_dispatch if scan_dialog else scan_dispatch.replace(
        scan_case, scan_case + '\t\t\t\t\tscanBenchStart();\n')
    start = '\tscanBenchStart();\n' if scan_dialog else ''
    if current:
        scan_end = '\tdrawStatus(ui, ui->statusText);\n\t}\n\treturn TRUE;\n}'
        completion = [(scan_end, scan_end.replace('\n\treturn TRUE;',
                      '\n\tscanBenchFinish(nativeListCount(&ui->list));\n\treturn TRUE;'))]
    elif combined:
        refreshed_scan = ('\tif (!refreshList(ui, GAME_LIST_RELOAD, NULL))\n'
                          '\t\treturn FALSE;')
        # Finish after the reload frees forgotten rows, when the revision has that cleanup.
        forgotten_scan = refreshed_scan + '\n\tforgetRemovedGames();'
        if forgotten_scan in source:
            refreshed_scan = forgotten_scan
        completion = [(refreshed_scan,
                       refreshed_scan + '\n\tscanBenchFinish(nativeListCount(&ui->list));')]
    else:
        completion = [
            (scan_dispatch, dispatch + '\n\t\t\t\t\tscanBenchFinish(0);'),
            ('static void saveGameList(', 'static enum SavedListSaveResult saveGameList('),
            (save_function_end, save_function_end[:-1] + '\treturn saveResult;\n}'),
            (refreshed, refreshed + '\n\t\tif (event == GAME_LIST_RELOAD)\n'
             '\t\t\tscanBenchFinish(nativeListCount(&ui->list));'),
        ]
    for before, after in (
        ('\twhile (TRUE)\n\t{\n' + wait,
         '\tULONG probeSignal = scanBenchSignal();\n\twhile (TRUE)\n\t{\n'
         '\t\tULONG signals = Wait(windowSignal | probeSignal | SIGBREAKF_CTRL_C);\n'
         '\t\tif (signals & SIGBREAKF_CTRL_C)'),
        ('\n\t}\n\ndone:\n\tif (statsChanged)',
         '\n\t\tif (signals & probeSignal)\n\t\t\tscanBenchCommands(ui);\n\t}\n\ndone:\n\tif (statsChanged)'),
        ('\t\t\tULONG action = event & WMHI_GADGETMASK;',
         '\t\t\tULONG action = event & WMHI_GADGETMASK;\n'
         '\t\t\tif (eventClass == WMHI_RAWKEY || eventClass == WMHI_MENUPICK)\n'
         '\t\t\t\tscanBenchTrace(eventClass, action);'),
        *completion,
        ('static BOOL scanSelectedRepository(',
         f'#define SCAN_MENU_USER_DATA {scan_command}\n'
         '#include "scan-phases-capture.h"\n\nstatic BOOL scanSelectedRepository('),
        (scan, (f'{start}\tscanPhaseOpen();\n{scan}\n'
                '\tif ((result.save == SAVED_LIST_SAVED || '
                'result.save == SAVED_LIST_SAVED_CLEANUP_FAILED) && !result.error)\n'
                '\t\tscanBenchSaveCommitted();') if combined else
         f'{start}\tscanPhaseOpen();\n\tULONG scanStarted = scanPhaseStamp();\n'
         f'{scan}\n\tscanPhaseRecord(SCAN_TOTAL, scanStarted);'),
        (before_save, (before_save + '\n\tif (scanBenchPort.status.state == SCAN_BENCH_ABSENT)\n'
                       '\t\tscanPhaseReport();') if combined else
         f'{saving}{save_probe}\n\t}}\n'
         '\tif (scanBenchPort.status.state == SCAN_BENCH_ABSENT)\n\t\tscanPhaseReport();'),
        publish_at,
        ('\ncleanup:\n', '\ncleanup:\n\tscanBenchClose();\n'),
    ):
        source = replace_once(source, before, after)
    path.write_text(source)


def instrument_title_index(source, extracted):
    # Keep new-row work in the title phase. Report setup, cleanup and retitling separately.
    retitle_indent = '\t' if extracted else '\t\t\t'
    count_instances = 'countInstances' if extracted else 'isSlaveFile(path)'
    title_timer = 'ULONG started' if extracted else 'started'
    for statement, indent, timer, phase in (
        ('\tinitScanTitles(index);', '\t', 'ULONG started', 'SCAN_TITLE_INDEX'),
        ('\tfreeScanTable(&index->tables[SCAN_TITLE_KEY]);', '\t', 'ULONG started', 'SCAN_TITLE_INDEX'),
        (f'{retitle_indent}struct ScanEntry **oldLink = findScanTitleLink(titles, game);',
         retitle_indent, 'ULONG titleStarted', 'SCAN_TITLE_INDEX'),
        (f'{retitle_indent}refreshScanTitle(titles, oldLink);',
         retitle_indent, 'titleStarted', 'SCAN_TITLE_INDEX'),
        (f'\tregisterScanTitle(index, game, {count_instances});', '\t', title_timer, 'SCAN_TITLE'),
    ):
        source = replace_once(source, statement, f'{indent}{timer} = scanPhaseStamp();\n'
                              f'{statement}\n{indent}scanPhaseRecord({phase}, {timer.split()[-1]});')
    return source


def instrument_combined_scan(path):
    source = path.read_text()
    repository_save = '\tresult.save = saveRepositoryScan(session, draft);'
    if repository_save not in source:
        return
    entry = '\tconst struct RepositoryScanProgress *progress)\n{\n\tstruct GameRecord *last'
    source = replace_once(source, '#include "strfuncs.h"', '#include "strfuncs.h"\n#include "scan-phases.h"')
    source = replace_once(source, entry, entry.replace('{\n', '{\n\tULONG scanStarted = scanPhaseStamp();\n'))
    source = replace_once(source, '\tif (!changed)\n\t\treturn result;',
        '\tscanPhaseRecord(SCAN_TOTAL, scanStarted);\n\tif (!changed)\n\t\treturn result;')
    source = replace_once(source, repository_save,
        '\tULONG saveStarted = scanPhaseStamp();\n' + repository_save +
        '\n\tscanPhaseRecord(SCAN_SAVE, saveStarted);')
    path.write_text(source)


def instrument_deferred_titles(source):
    registration = ('\tfor (struct GameRecord *game = firstNew; game; game = game->next)\n'
                    '\t\tregisterScanTitle(index, game);')
    cleanup = '\tfreeScanTable(&index.tables[SCAN_TITLE_KEY]);'
    read_title = ('\t\tif (items[i].added && !readSlaveTitle(items[i].game->path, items[i].game->title))\n'
                  "\t\t\titems[i].game->title[0] = '\\0';")
    index = '\tstruct ScanTable *titles = &index->tables[SCAN_TITLE_KEY];\n\ttitles->buckets ='
    for before, after in (
        (index, '\tULONG indexStarted = scanPhaseStamp();\n' + index),
        (registration, '\tscanPhaseRecord(SCAN_TITLE_INDEX, indexStarted);\n'
         '\tULONG titleStarted = scanPhaseStamp();\n' + registration +
         '\n\tscanPhaseRecord(SCAN_TITLE, titleStarted);'),
        (cleanup, '\tULONG indexStarted = scanPhaseStamp();\n' + cleanup +
         '\n\tscanPhaseRecord(SCAN_TITLE_INDEX, indexStarted);'),
        (read_title, '\t\tif (items[i].added)\n\t\t{\n'
         '\t\t\tULONG headerStarted = scanPhaseStamp();\n'
         '\t\t\tif (!readSlaveTitle(items[i].game->path, items[i].game->title))\n'
         "\t\t\t\titems[i].game->title[0] = '\\0';\n"
         '\t\t\tscanPhaseRecord(SCAN_HEADER, headerStarted);\n\t\t}'),
    ):
        source = replace_once(source, before, after)
    return source


def instrument_repository(path):
    source = path.read_text()
    lookup = '\tslavesList *game = slavesListSearchByPath(path, MAX_PATH_SIZE);'
    indexed_lookup = ('\tuint32_t pathHash = scanPathHash(path);\n'
                      '\tslavesList *game = findScanGame(paths, path, pathHash);')
    if indexed_lookup in source:
        lookup = indexed_lookup
    current_game_lookup = ('\tstruct GameRecord *existing = findScanGame(index, path, pathHash);')
    if current_game_lookup in source:
        lookup = current_game_lookup
    current_register = '\tregisterScanTitle(index, game);'
    if 'static void registerScanTitles(' in source:
        timed_lookup = ('\tULONG lookupStarted = scanPhaseStamp();\n' + lookup +
                        '\n\tscanPhaseRecord(SCAN_PATH, lookupStarted);')
        source = instrument_deferred_titles(source)
    elif current_register in source:
        if current_game_lookup in source:
            timed_lookup = ('\tULONG lookupStarted = scanPhaseStamp();\n' + current_game_lookup +
                            '\n\tscanPhaseRecord(SCAN_PATH, lookupStarted);')
        else:
            path_hash = '\tuint32_t pathHash = scanKeyHash(path);\n'
            lookup = path_hash + '\tif (findScanGame(index, path, pathHash))'
            timed_lookup = (path_hash + '\tULONG lookupStarted = scanPhaseStamp();\n'
                            '\tBOOL known = findScanGame(index, path, pathHash) != NULL;\n'
                            '\tscanPhaseRecord(SCAN_PATH, lookupStarted);\n\tif (known)')
        source = replace_once(source, current_register, '\tULONG titleStarted = scanPhaseStamp();\n'
                              + current_register + '\n\tscanPhaseRecord(SCAN_TITLE, titleStarted);')
        title_index = '\tinitScanTitles(index);'
        source = replace_once(source, title_index, '\tULONG titleStarted = scanPhaseStamp();\n'
                              + title_index + '\n\tscanPhaseRecord(SCAN_TITLE_INDEX, titleStarted);')
    elif 'static void initScanTitles(' in source:
        extracted = 'static void retitleRegisteredGame(' in source
        path_index = 'index' if extracted else '&index->tables[SCAN_PATH_KEY]'
        record = 'struct GameRecord' if '#include "libraryGames.h"' in source else 'slavesList'
        lookup = ('\tuint32_t pathHash = scanKeyHash(path);\n'
                  f'\t{record} *game = findScanGame({path_index}, path, pathHash);')
        source = instrument_title_index(source, extracted)
    else:
        source = replace_once(source, '\t\tslavesListCountInstancesByTitle(game);',
                              '\t{\n\t\tstarted = scanPhaseStamp();\n\t\tslavesListCountInstancesByTitle(game);\n'
                              '\t\tscanPhaseRecord(SCAN_TITLE, started);\n\t}')
    child_lock = '\t\t\t\tBPTR child = lockScanChild(lock, entryName, names->path);'
    if child_lock not in source:
        child_lock = '\t\t\t\tBPTR child = Lock(names->path, SHARED_LOCK);'
    drawer_titles = 'settings->drawerTitles' if 'settings->drawerTitles' in source else 'settings->titles_from_dirs'
    title_reader = f'\tif (!{drawer_titles} && readSlaveTitle(game->path, game->title))\n\t\treturn;'
    if current_register not in source:
        timed_lookup = ('\tULONG started = scanPhaseStamp();\n' + lookup +
                        '\n\tscanPhaseRecord(SCAN_PATH, started);')
        source = replace_once(source, title_reader, f'\tif (!{drawer_titles})\n'
                              '\t{\n\t\tULONG started = scanPhaseStamp();\n'
                              '\t\tBOOL hasTitle = readSlaveTitle(game->path, game->title);\n'
                              '\t\tscanPhaseRecord(SCAN_HEADER, started);\n\t\tif (hasTitle)\n\t\t\treturn;\n\t}')
    for before, after in (
        ('#include "strfuncs.h"', '#include "strfuncs.h"\n#include "scan-phases-dos.h"'),
        (lookup, timed_lookup),
        (child_lock, '\t\t\t\tULONG childStarted = scanPhaseStamp();\n' + child_lock +
         '\n\t\t\t\tscanPhaseRecord(SCAN_CHILD_LOCK, childStarted);'),
    ):
        source = replace_once(source, before, after)
    path.write_text(source)


def instrument_sources(work, timer_only=False):
    for header in (*smoke.TESTS.glob('scan-phases*.h'), smoke.TESTS / 'benchmark-rows-capture.h',
                   smoke.TESTS.parent / 'library-record-view.h'):
        shutil.copyfile(header, work / 'src' / header.name)
    instrument_app(smoke.native_main_source(work))
    instrument_combined_scan(work / 'src/repository.c')
    if not timer_only:
        instrument_repository(work / 'src/repository.c')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    probe_build.add_build_arguments(parser)
    parser.add_argument('--timer-only', action='store_true', help='measure outer scan and save spans only')
    args = parser.parse_args()
    probe_build.build(args, 'launcher-scan-probe-', partial(instrument_sources, timer_only=args.timer_only))


if __name__ == '__main__':
    main()
