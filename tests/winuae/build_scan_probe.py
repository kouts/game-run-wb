#!/usr/bin/env python3
"""Build a GameLaunch timing probe in an isolated checkout copy."""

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
    draft_call = '\tstruct RepositoryScanResult result = scanRepositories(repositories,\n'
    scan_dialog = draft_call in source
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
    save_function_end = f'\t\tshowError(window, {save_failure});\n}}'
    refreshed = ('\t\tshowGameCount(ui);\n'
                 '\t\tshowGame(ui, nativeListSelection(&ui->list));')
    if scan_with_progress in source:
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
        (scan_dispatch, dispatch + '\n\t\t\t\t\tscanBenchFinish(0);'),
        ('static void saveGameList(', 'static enum SavedListSaveResult saveGameList('),
        (save_function_end, save_function_end[:-1] + '\treturn saveResult;\n}'),
        ('static BOOL scanSelectedRepository(',
         f'#define SCAN_MENU_USER_DATA {scan_command}\n'
         '#include "scan-phases-capture.h"\n\nstatic BOOL scanSelectedRepository('),
        (scan, f'{start}\tscanPhaseOpen();\n\tULONG scanStarted = scanPhaseStamp();\n'
         f'{scan}\n\tscanPhaseRecord(SCAN_TOTAL, scanStarted);'),
        (before_save, f'{saving}{save_probe}\n\t}}\n'
         '\tif (scanBenchPort.status.state == SCAN_BENCH_ABSENT)\n\t\tscanPhaseReport();'),
        (refreshed, refreshed + '\n\t\tif (event == GAME_LIST_RELOAD)\n'
         '\t\t\tscanBenchFinish(nativeListCount(&ui->list));'),
        publish_at,
        ('cleanup:\n\tif (ui.object)', 'cleanup:\n\tscanBenchClose();\n\tif (ui.object)'),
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


def instrument_repository(path):
    source = path.read_text()
    lookup = '\tslavesList *game = slavesListSearchByPath(path, MAX_PATH_SIZE);'
    indexed_lookup = ('\tuint32_t pathHash = scanPathHash(path);\n'
                      '\tslavesList *game = findScanGame(paths, path, pathHash);')
    if indexed_lookup in source:
        lookup = indexed_lookup
    if 'static void initScanTitles(' in source:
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
    for before, after in (
        ('#include "strfuncs.h"', '#include "strfuncs.h"\n#include "scan-phases-dos.h"'),
        ('BPTR metadataLock = Lock(names->path, SHARED_LOCK);',
         'BPTR metadataLock = scanProbeLock(names->path, SHARED_LOCK, SCAN_METADATA_LOCK);'),
        (lookup, '\tULONG started = scanPhaseStamp();\n' + lookup +
         '\n\tscanPhaseRecord(SCAN_PATH, started);'),
        (child_lock, '\t\t\t\tULONG childStarted = scanPhaseStamp();\n' + child_lock +
         '\n\t\t\t\tscanPhaseRecord(SCAN_CHILD_LOCK, childStarted);'),
        (f'\tif (!{drawer_titles} && readSlaveTitle(game->path, game->title))\n\t\treturn;',
         f'\tif (!{drawer_titles})\n'
         '\t{\n\t\tULONG started = scanPhaseStamp();\n'
         '\t\tBOOL hasTitle = readSlaveTitle(game->path, game->title);\n'
         '\t\tscanPhaseRecord(SCAN_HEADER, started);\n\t\tif (hasTitle)\n\t\t\treturn;\n\t}'),
        ('\t\t\t\t\treadGameScanMetadata(names->path, metadata);',
         '\t\t\t\t{\n\t\t\t\t\tULONG started = scanPhaseStamp();\n'
         '\t\t\t\t\treadGameScanMetadata(names->path, metadata);\n'
         '\t\t\t\t\tscanPhaseRecord(SCAN_METADATA, started);\n\t\t\t\t}'),
    ):
        source = replace_once(source, before, after)
    path.write_text(source)


def instrument_sources(work, timer_only=False):
    for header in (*smoke.TESTS.glob('scan-phases*.h'), smoke.TESTS / 'benchmark-rows-capture.h',
                   smoke.TESTS.parent / 'library-record-view.h'):
        shutil.copyfile(header, work / 'src' / header.name)
    instrument_app(smoke.native_main_source(work))
    if not timer_only:
        instrument_repository(work / 'src/repository.c')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    probe_build.add_build_arguments(parser)
    parser.add_argument('--timer-only', action='store_true', help='measure outer scan and save spans only')
    args = parser.parse_args()
    probe_build.build(args, 'gamelaunch-scan-probe-', partial(instrument_sources, timer_only=args.timer_only))


if __name__ == '__main__':
    main()
