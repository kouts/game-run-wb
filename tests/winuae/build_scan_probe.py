#!/usr/bin/env python3
"""Build a GameLaunch timing probe in an isolated checkout copy."""

import argparse
from pathlib import Path
import shutil
import tempfile

import smoke


def replace_once(source, before, after):
    if source.count(before) != 1:
        raise RuntimeError(f'Could not locate the scan probe boundary {before!r}')
    return source.replace(before, after, 1)


def instrument_app(path):
    source = path.read_text()
    scan_call = '\tstruct RepositoryScanResult result = scanRepositories(session->repositories, drawer,\n'
    scan_with_progress = scan_call + '\t\t&session->settings, &progress);'
    guard = '\tif (result.save == REPOSITORY_SAVE_REQUEST)'
    save = '\t\tsaveGameList(window, &session->savedList);'
    save_probe = ('\t\tULONG saveStarted = scanPhaseStamp();\n' + save +
                  '\n\t\tscanPhaseRecord(SCAN_SAVE, saveStarted);')
    if scan_with_progress in source:
        scan = scan_with_progress
        saving = f'{guard}\n\t{{\n\t\tdrawStatus(ui, GetMBString(MSG_SavingGamelist));\n'
        before_save = f'{saving}{save}\n\t}}'
    else:
        scan = scan_call + '\t\t&session->settings);'
        saving = f'{guard}\n\t{{\n'
        before_save = f'{guard}\n{save}'
    for before, after in (
        ('static BOOL scanSelectedRepository(',
         '#include "scan-phases-capture.h"\n\nstatic BOOL scanSelectedRepository('),
        (scan, '\tscanPhaseOpen();\n\tULONG scanStarted = scanPhaseStamp();\n'
         f'{scan}\n\tscanPhaseRecord(SCAN_TOTAL, scanStarted);'),
        (before_save, f'{saving}{save_probe}\n\t}}\n\tscanPhaseReport();'),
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
        lookup = ('\tuint32_t pathHash = scanKeyHash(path);\n'
                  f'\tslavesList *game = findScanGame({path_index}, path, pathHash);')
        source = instrument_title_index(source, extracted)
    else:
        source = replace_once(source, '\t\tslavesListCountInstancesByTitle(game);',
                              '\t{\n\t\tstarted = scanPhaseStamp();\n\t\tslavesListCountInstancesByTitle(game);\n'
                              '\t\tscanPhaseRecord(SCAN_TITLE, started);\n\t}')
    child_lock = '\t\t\t\tBPTR child = lockScanChild(lock, entryName, names->path);'
    if child_lock not in source:
        child_lock = '\t\t\t\tBPTR child = Lock(names->path, SHARED_LOCK);'
    for before, after in (
        ('#include "strfuncs.h"', '#include "strfuncs.h"\n#include "scan-phases-dos.h"'),
        ('BPTR metadataLock = Lock(names->path, SHARED_LOCK);',
         'BPTR metadataLock = scanProbeLock(names->path, SHARED_LOCK, SCAN_METADATA_LOCK);'),
        (lookup, '\tULONG started = scanPhaseStamp();\n' + lookup +
         '\n\tscanPhaseRecord(SCAN_PATH, started);'),
        (child_lock, '\t\t\t\tULONG childStarted = scanPhaseStamp();\n' + child_lock +
         '\n\t\t\t\tscanPhaseRecord(SCAN_CHILD_LOCK, childStarted);'),
        ('\tif (!settings->titles_from_dirs && readSlaveTitle(game->path, game->title))\n\t\treturn;',
         '\tif (!settings->titles_from_dirs)\n\t{\n\t\tULONG started = scanPhaseStamp();\n'
         '\t\tBOOL hasTitle = readSlaveTitle(game->path, game->title);\n'
         '\t\tscanPhaseRecord(SCAN_HEADER, started);\n\t\tif (hasTitle)\n\t\t\treturn;\n\t}'),
        ('\t\t\t\t\treadGameScanMetadata(names->path, metadata);',
         '\t\t\t\t{\n\t\t\t\t\tULONG started = scanPhaseStamp();\n'
         '\t\t\t\t\treadGameScanMetadata(names->path, metadata);\n'
         '\t\t\t\t\tscanPhaseRecord(SCAN_METADATA, started);\n\t\t\t\t}'),
    ):
        source = replace_once(source, before, after)
    path.write_text(source)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output', type=Path)
    parser.add_argument('--timer-only', action='store_true', help='measure outer scan and save spans only')
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix='gamelaunch-scan-probe-') as temp:
        work = Path(temp)
        for directory in ('src', 'assets'):
            shutil.copytree(smoke.ROOT / directory, work / directory)
        shutil.copyfile(smoke.ROOT / 'Makefile.docker', work / 'Makefile.docker')
        for header in smoke.TESTS.glob('scan-phases*.h'):
            shutil.copyfile(header, work / 'src' / header.name)
        instrument_app(work / 'src/GameLaunchNative.c')
        if not args.timer_only:
            instrument_repository(work / 'src/repository.c')
        smoke.run(str(smoke.VBCC), str(work), 'make', '-f', 'Makefile.docker', 'GameLaunch.native')
        shutil.copyfile(work / 'build/GameLaunch', args.output)


if __name__ == '__main__':
    main()
