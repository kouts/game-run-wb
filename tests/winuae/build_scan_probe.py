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


def present(source, *forms):
    """Return the form this revision uses, or the first so its absence is reported."""
    return next((form for form in forms if form in source), forms[0])


def instrument_app(path):
    source = path.read_text()
    scan = ('\tstruct RepositoryScanResult result = scanAndSaveRepositories('
            '&session->savedList, &draft, &progress);')
    # Match the top-level cleanup after the scan, excluding the indented error path.
    after_scan = '\n\tdiscardRepositoryDraft(&draft);'
    refreshed = '\tif (!refreshList(ui, GAME_LIST_RELOAD, NULL))\n\t\treturn FALSE;'
    # Finish after the reload frees forgotten rows, when the revision has that cleanup.
    if refreshed + '\n\tforgetRemovedGames();' in source:
        refreshed += '\n\tforgetRemovedGames();'
    startup = '\tif (runWindow(&ui, &session))'
    wait = '\t\tif (Wait(windowSignal | SIGBREAKF_CTRL_C) & SIGBREAKF_CTRL_C)'
    for before, after in (
        ('\twhile (TRUE)\n\t{\n' + wait,
         '\tULONG probeSignal = scanBenchSignal();\n\twhile (TRUE)\n\t{\n'
         '\t\tULONG signals = Wait(windowSignal | probeSignal | SIGBREAKF_CTRL_C);\n'
         '\t\tif (signals & SIGBREAKF_CTRL_C)'),
        ('\n\t}\n\ndone:\n',
         '\n\t\tif (signals & probeSignal)\n\t\t\tscanBenchCommands(ui);\n\t}\n\ndone:\n'),
        ('\t\t\tULONG action = event & WMHI_GADGETMASK;',
         '\t\t\tULONG action = event & WMHI_GADGETMASK;\n'
         '\t\t\tif (eventClass == WMHI_RAWKEY || eventClass == WMHI_MENUPICK)\n'
         '\t\t\t\tscanBenchTrace(eventClass, action);'),
        (refreshed, refreshed + '\n\tscanBenchFinish(nativeListCount(&ui->list));'),
        ('static BOOL scanSelectedRepository(',
         '#define SCAN_MENU_USER_DATA CMD_SCAN_LIBRARY\n'
         '#include "scan_phases_capture.h"\n\nstatic BOOL scanSelectedRepository('),
        # A scan through the drawer dialog starts after the user confirms it.
        (scan, '\tscanBenchStart();\n\tscanPhaseOpen();\n' + scan + '\n'
         '\tif ((result.save == SAVED_LIST_SAVED || '
         'result.save == SAVED_LIST_SAVED_CLEANUP_FAILED) && !result.error)\n'
         '\t\tscanBenchSaveCommitted();'),
        (after_scan, after_scan + '\n\tif (scanBenchPort.status.state == SCAN_BENCH_ABSENT)\n'
         '\t\tscanPhaseReport();'),
        (startup, '\tscanBenchPublish(nativeListCount(&ui.list));\n' + startup),
        ('\ncleanup:\n', '\ncleanup:\n\tscanBenchClose();\n'),
    ):
        source = replace_once(source, before, after)
    path.write_text(source)


def instrument_combined_scan(path):
    source = path.read_text()
    repository_save = '\tresult.save = saveRepositoryScan(session, draft);'
    entry = '\tconst struct RepositoryScanProgress *progress)\n{\n\tstruct GameRecord *last'
    header = present(source, '#include "library_games.h"', '#include "libraryGames.h"')
    source = replace_once(source, header, header + '\n#include "scan_phases.h"')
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
    # Earlier revisions allocated the title index and freed it after the scan.
    if 'struct ScanTable' in source:
        cleanup = '\tfreeScanTable(&index.tables[SCAN_TITLE_KEY]);'
        source = replace_once(source, cleanup, '\tULONG indexStarted = scanPhaseStamp();\n' + cleanup +
                              '\n\tscanPhaseRecord(SCAN_TITLE_INDEX, indexStarted);')
        index = '\tstruct ScanTable *titles = &index->tables[SCAN_TITLE_KEY];\n\ttitles->buckets ='
        added, game = 'items[i].added', 'items[i].game'
    else:
        index = ('\tmemset(index->buckets, 0, sizeof(index->buckets));\n'
                 '\tfor (struct GameRecord *game = liveGameLibrary.first; game != firstNew; game = game->next)')
        added, game = 'games[i]->newInDrawer', 'games[i]'
    read_title = (f'\t\tif ({added} && !readSlaveTitle({game}->path, {game}->title))\n'
                  f"\t\t\t{game}->title[0] = '\\0';")
    for before, after in (
        (index, '\tULONG indexStarted = scanPhaseStamp();\n' + index),
        (registration, '\tscanPhaseRecord(SCAN_TITLE_INDEX, indexStarted);\n'
         '\tULONG titleStarted = scanPhaseStamp();\n' + registration +
         '\n\tscanPhaseRecord(SCAN_TITLE, titleStarted);'),
        (read_title, f'\t\tif ({added})\n\t\t{{\n'
         '\t\t\tULONG headerStarted = scanPhaseStamp();\n'
         f'\t\t\tif (!readSlaveTitle({game}->path, {game}->title))\n'
         f"\t\t\t\t{game}->title[0] = '\\0';\n"
         '\t\t\tscanPhaseRecord(SCAN_HEADER, headerStarted);\n\t\t}'),
    ):
        source = replace_once(source, before, after)
    return source


def instrument_repository(path):
    source = path.read_text()
    lookup = '\tstruct GameRecord *existing = findScanGame(index, path, pathHash);'
    child_lock = '\t\t\t\tBPTR child = lockScanChild(lock, entryName, names->path);'
    source = instrument_deferred_titles(source)
    header = present(source, '#include "library_games.h"', '#include "libraryGames.h"')
    for before, after in (
        (header, header + '\n#include "scan_phases_dos.h"'),
        (lookup, '\tULONG lookupStarted = scanPhaseStamp();\n' + lookup +
         '\n\tscanPhaseRecord(SCAN_PATH, lookupStarted);'),
        (child_lock, '\t\t\t\tULONG childStarted = scanPhaseStamp();\n' + child_lock +
         '\n\t\t\t\tscanPhaseRecord(SCAN_CHILD_LOCK, childStarted);'),
    ):
        source = replace_once(source, before, after)
    path.write_text(source)


def instrument_sources(work, timer_only=False):
    for header in (*smoke.TESTS.glob('scan_phases*.h'), smoke.TESTS / 'benchmark_rows_capture.h',
                   smoke.TESTS.parent / 'library_record_view.h'):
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
