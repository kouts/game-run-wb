#!/usr/bin/env python3
"""Build an iGame 68K timing probe in an isolated checkout copy."""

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
    for before, after in (
        ('static BOOL scanSelectedRepository(',
         '#include "scan-phases-capture.h"\n\nstatic BOOL scanSelectedRepository('),
        ('\tstruct RepositoryScanResult result = scanRepositories(',
         '\tscanPhaseOpen();\n\tULONG scanStarted = scanPhaseStamp();\n'
         '\tstruct RepositoryScanResult result = scanRepositories('),
        ('&session->settings, session->canSave);',
         '&session->settings, session->canSave);\n\tscanPhaseRecord(SCAN_TOTAL, scanStarted);'),
        ('\tif (result.save != REPOSITORY_SAVE_SKIP)\n'
         '\t\tsaveGameList(window, result.save == REPOSITORY_SAVE_WRITE);',
         '\tif (result.save != REPOSITORY_SAVE_SKIP)\n\t{\n'
         '\t\tULONG saveStarted = scanPhaseStamp();\n'
         '\t\tsaveGameList(window, result.save == REPOSITORY_SAVE_WRITE);\n'
         '\t\tscanPhaseRecord(SCAN_SAVE, saveStarted);\n\t}\n\tscanPhaseReport();'),
    ):
        source = replace_once(source, before, after)
    path.write_text(source)


def instrument_title_index(source):
    # Keep new-row work in the title phase. Report setup, cleanup and retitling separately.
    for statement, indent, timer, phase in (
        ('\tinitScanTitles(index);', '\t', 'ULONG started', 'SCAN_TITLE_INDEX'),
        ('\tfreeScanTable(&index->tables[SCAN_TITLE_KEY]);', '\t', 'ULONG started', 'SCAN_TITLE_INDEX'),
        ('\t\t\tstruct ScanEntry **oldLink = findScanTitleLink(titles, game);',
         '\t\t\t', 'ULONG titleStarted', 'SCAN_TITLE_INDEX'),
        ('\t\t\trefreshScanTitle(titles, oldLink);', '\t\t\t', 'titleStarted', 'SCAN_TITLE_INDEX'),
        ('\tregisterScanTitle(index, game, isSlaveFile(path));', '\t', 'started', 'SCAN_TITLE'),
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
        lookup = ('\tuint32_t pathHash = scanKeyHash(path);\n'
                  '\tslavesList *game = findScanGame(&index->tables[SCAN_PATH_KEY], path, pathHash);')
        source = instrument_title_index(source)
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
    with tempfile.TemporaryDirectory(prefix='igame-scan-probe-') as temp:
        work = Path(temp)
        for directory in ('src', 'assets'):
            shutil.copytree(smoke.ROOT / directory, work / directory)
        shutil.copyfile(smoke.ROOT / 'Makefile.docker', work / 'Makefile.docker')
        for header in smoke.TESTS.glob('scan-phases*.h'):
            shutil.copyfile(header, work / 'src' / header.name)
        instrument_app(work / 'src/iGameNative.c')
        if not args.timer_only:
            instrument_repository(work / 'src/repository.c')
        smoke.run(str(smoke.VBCC), str(work), 'make', '-f', 'Makefile.docker', 'iGame.native')
        shutil.copyfile(work / 'build/iGame', args.output)


if __name__ == '__main__':
    main()
