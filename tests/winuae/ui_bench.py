#!/usr/bin/env python3
"""Measure startup or warm ReAction interactions on a calibrated IDE guest."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil

import bench
from benchmark_rows import (CSV_LIST, attached_rows, build_csv_record_tool, dump_records, normalized_snapshot,
                            record_rows, saved_list_name, snapshot_name, verify_attached_rows, verify_csv_framing,
                            visible_saved_row)
from build_ui_probe import CODEC_PHASES, CODEC_REPORT, CODEC_SNAPSHOT
import smoke


STAGES = ('startup', 'search-1', 'search-2', 'groups', 'navigation', 'first-preview', 'layout')
PHASES = ('list', 'detach-free', 'visit-alloc', 'attach-sort', 'selection', 'choices',
          'row-alloc', 'move', 'preview', 'default-load', 'game-load', 'default-decode',
          'game-decode', 'icon-attempt', 'render', 'csv-load', 'window-open',
          'startup-ready', 'preview-layout', 'layout-mode')
IMAGE_WORK = ('default-load', 'game-load', 'default-decode', 'game-decode', 'icon-attempt')
LIST_WORK = ('list', 'detach-free', 'visit-alloc', 'attach-sort', 'row-alloc')
DEFAULT_FALLBACK = smoke.HISTORICAL_PREVIEW
ROOT_PATH = 'SYS:ScanBench/UiLibrary'
UI_STARTUP_MAX_ROWS = 5000  # Matches ui-perf-wire-input.h.
PREFERENCES = ('hide_side_panel=0\nhide_screenshots=0\n'
               'screenshot_width=160\nscreenshot_height=128\n'
               'filter_use_enter=0\nstart_with_favorites=0\nsave_stats_on_exit=0\n')
RUN_SETUP = '''FailAt 21
Version FULL >LauncherTest:versions.txt
Version scsi.device FULL >>LauncherTest:versions.txt
Info >LauncherTest:volumes.txt
'''
RUN_DRIVER = '''\
C:Run >NIL: Execute LauncherTest:launch-app
LauncherTest:native-input {mode} {rows} >LauncherTest:ui-driver.log
'''
RUN_SCRIPT = RUN_SETUP + f'Copy SYS:ScanBench/{smoke.PREFERENCES_FILE} ENVARC:{smoke.PREFERENCES_FILE}\n' + RUN_DRIVER + '''\
IF WARN
  Echo FAIL >LauncherTest:result.txt
ELSE
  Copy SYS:ScanBench/{filename} LauncherTest:{snapshot}
  IF WARN
    Echo FAIL >LauncherTest:result.txt
  ELSE
    Echo PASS >LauncherTest:result.txt
  ENDIF
ENDIF
'''
STARTUP_CHECK = 'LauncherTest:native-input ui-startup-files {library}{argument} {redirect}LauncherTest:startup-files.log\n'
STARTUP_PREFS = 'launch.prefs'
STARTUP_REFERENCE = 'startup-expected.records'
STARTUP_LIVE = 'startup-live.records'
STARTUP_LIVE_MARKER = 'UI_STARTUP_RECORDS_CAPTURED'
LAUNCH_SEARCH = 'sta'  # Matches the native driver's live-search input.
LAUNCH_UI_MARKER = 'UI_LAUNCH_VERIFIED favourites, live search, fallback and restored list'
RENDERED_FALLBACK_MARKER = 'UI_LAUNCH_FALLBACK_RENDERED'
RENDERED_GAME_PREVIEW_MARKER = 'UI_LAUNCH_GAME_PREVIEW_RENDERED'
GAME_PREVIEWS = 'ui-game-previews'
LAUNCH_GAME_PREVIEW = f"{smoke.LAUNCH_DRAWER.split(':', 1)[1]}/{smoke.SCREENSHOT_FILE}"
LAUNCH_UI_ROWS = {
    'startup': 'startup-rows.bin', 'favourites': 'launch-ui-favourites.bin',
    'quick_search': 'launch-ui-search.bin', 'restored': 'launch-ui-restored.bin',
}
LAUNCH_UI_ARTIFACTS = (
    *LAUNCH_UI_ROWS.values(), 'launch-ui-selection.path', 'ui-driver.log', 'startup-files.log',
    'result.txt', 'app-rc.txt', STARTUP_PREFS, 'startup-prefs-before', 'startup-prefs-after',
    CSV_LIST, STARTUP_REFERENCE, 'starting-gameslist.raw', 'startup-before.raw', 'saved.raw',
    smoke.PACKAGE_DRAWER, *smoke.LAUNCH_BENCH_ASSETS,
)


def expected_startup_rows(path, tool, *, reference=None):
    records = record_rows(dump_records(tool, path)) if reference is None else reference
    visible = [row for row in records if visible_saved_row(row)]
    if len(visible) > UI_STARTUP_MAX_ROWS:
        raise ValueError(f'{path}: expected at most {UI_STARTUP_MAX_ROWS} visible rows, found {len(visible)}')
    return attached_rows(visible)


def staged_library(folder, filename):
    return folder / (CSV_LIST if filename == CSV_LIST else 'starting-gameslist.raw')


def startup_library_kind(folder, filename):
    if (folder / STARTUP_PREFS).is_file():
        return 'launch-csv' if filename == CSV_LIST else 'launch-present'
    if not staged_library(folder, filename).is_file():
        return 'empty'
    return 'csv' if filename == CSV_LIST else 'present'


def stage_startup(folder, fixture, tool, *, filename=CSV_LIST, launch_library=None, save_on_exit=False,
                  reference=None, csv_tool=None, check_live_records=False, codec_phases=False, game_previews=False):
    filename = saved_list_name(filename)
    staged = staged_library(folder, filename)
    setup = RUN_SETUP
    if launch_library:
        smoke.stage_real_launch_csv(folder, launch_library)
        preferences = smoke.launch_preferences(save_on_exit, real_library=True)
        (folder / STARTUP_PREFS).write_text(preferences, encoding='ascii')
        if game_previews:
            screenshot = folder / LAUNCH_GAME_PREVIEW
            screenshot.parent.mkdir()
            screenshot.write_bytes(smoke.solid_ilbm(120, 72))
        else:
            shutil.copyfile(DEFAULT_FALLBACK, folder / smoke.HISTORICAL_PREVIEW_NAME)
        if filename != CSV_LIST:
            if fixture is None or csv_tool is None:
                raise ValueError('Encoded launch UI requires a fixture and a CSV control decoder')
            shutil.copyfile(smoke.ROOT / 'assets/genres', folder / 'genres')
            reference = dump_records(csv_tool, folder / CSV_LIST)
        setup += f'''C:Copy LauncherTest:launch.prefs ENVARC:{smoke.PREFERENCES_FILE}
IF NOT WARN
  C:Copy ENVARC:{smoke.PREFERENCES_FILE} LauncherTest:startup-prefs-before
ENDIF
IF WARN
  Echo FAIL >LauncherTest:result.txt
  Quit 10
ENDIF
'''
    if fixture is not None:
        shutil.copyfile(fixture, staged)
    expected = []
    if staged.is_file():
        if filename == CSV_LIST:
            verify_csv_framing(staged, complete=False, allow_blank=True)
            expected = expected_startup_rows(staged, tool)
        else:
            if reference is None:
                raise ValueError('Encoded startup requires a complete independent CSV or canonical record control')
            records = record_rows(reference)
            smoke.expect_smoke_records(normalized_snapshot(tool, staged)[0], records, 'Encoded startup fixture')
            (folder / STARTUP_REFERENCE).write_bytes(reference)
            expected = expected_startup_rows(staged, tool, reference=records)
    library = startup_library_kind(folder, filename)
    argument = '' if filename == CSV_LIST else f' {filename}'
    check_before = STARTUP_CHECK.format(library=library, argument=argument, redirect='>')
    check_after = STARTUP_CHECK.format(library=library, argument=argument, redirect='>>')
    app_failed = '''IF WARN
  Echo 10 >LauncherTest:app-rc.txt
  Quit 10
ENDIF
'''
    if fixture is not None and filename != CSV_LIST:
        check_before += '''IF WARN
  Echo FAIL >LauncherTest:result.txt
  Quit 10
ENDIF
''' + f'Copy SYS:ScanBench/{filename} LauncherTest:startup-before.raw\n'
    mode = 'ui-startup-launch' if launch_library else ('ui-startup-records' if check_live_records else 'ui-startup')
    run = setup + check_before + '''IF WARN
  Echo FAIL >LauncherTest:result.txt
  Quit 10
ENDIF
''' + RUN_DRIVER.format(mode=mode, rows=len(expected)) + '''IF WARN
  Echo FAIL >LauncherTest:result.txt
ELSE
  Echo PASS >LauncherTest:result.txt
ENDIF
'''
    launch = bench.LAUNCH_APP.removesuffix('Echo "$RC" >LauncherTest:app-rc.txt\n')
    launch += app_failed + check_after + app_failed
    if staged.is_file():
        launch += f'Copy SYS:ScanBench/{filename} LauncherTest:{snapshot_name("saved", filename)}\n' + app_failed
    if codec_phases and staged.is_file():
        launch += (f'C:Copy SYS:ScanBench/{CODEC_SNAPSHOT} LauncherTest:{CODEC_SNAPSHOT}\n'
                   + app_failed)
    if launch_library:
        launch += f'C:Copy ENVARC:{smoke.PREFERENCES_FILE} LauncherTest:startup-prefs-after\n' + app_failed
    launch += 'Echo 0 >LauncherTest:app-rc.txt\n'
    (folder / 'run').write_text(run, encoding='ascii')
    (folder / 'launch-app').write_text(launch, encoding='ascii')
    return expected


def prepare_startup_image(source, disk, binary, folder, startup, *, image_digest=None, filename=CSV_LIST):
    bench.copy_image(source, disk, image_digest)
    bench.install_startup(disk, startup)
    genres = folder / 'genres' if startup_library_kind(folder, filename) == 'launch-present' else (
        smoke.ROOT / 'assets/genres')
    commands = [
        'makedir', 'ScanBench', '+',
        'write', str(binary), 'ScanBench/launcher', '+',
        'write', str(genres), 'ScanBench/genres',
    ]
    staged = staged_library(folder, filename)
    if staged.is_file():
        commands.extend(('+', 'write', str(staged), f'ScanBench/{filename}'))
    fallback = folder / smoke.HISTORICAL_PREVIEW_NAME
    if fallback.is_file():
        commands.extend(('+', 'write', str(fallback), f'ScanBench/{smoke.HISTORICAL_PREVIEW_NAME}'))
    smoke.disk_tool(disk, 'open', 'part=0', '+', *commands)


def write_fixture(folder, rows, fallback=DEFAULT_FALLBACK, *, game_previews=False):
    if rows not in (1000, 3000):
        raise ValueError('Expected a fixed 1,000- or 3,000-row fixture')
    with (folder / CSV_LIST).open('w', encoding='ascii', newline='\n') as output:
        for i in range(1, rows + 1):
            group = 'Alpha' if i <= rows // 4 else 'Alpine' if i <= rows // 2 else 'Zulu'
            title = f'{group} {i:04d}'
            path = f'{ROOT_PATH}/{i:04d}/Run.slave'
            output.write(f'0;"{title}";"Arcade";"{path}";{int(i % 4 == 0)};0;0;0;0;"";0;1;"OCS";\n')
    (folder / smoke.PREFERENCES_FILE).write_text(PREFERENCES, encoding='ascii')
    (folder / 'repos.prefs').write_text(f'{ROOT_PATH}\n', encoding='ascii')
    if not game_previews:
        shutil.copyfile(fallback, folder / smoke.HISTORICAL_PREVIEW_NAME)
    (folder / 'UiLibrary').mkdir()
    for i in (1, 2, 3):
        drawer = folder / 'UiLibrary' / f'{i:04d}'
        drawer.mkdir()
        (drawer / 'Run.slave').touch()
    (folder / f'UiLibrary/0002/{smoke.SCREENSHOT_FILE}').write_bytes(smoke.solid_ilbm(160, 96))
    if game_previews:
        (folder / f'UiLibrary/0001/{smoke.SCREENSHOT_FILE}').write_bytes(smoke.solid_ilbm(120, 72))
    shutil.copyfile(smoke.WORKBENCH_ICON, folder / 'UiLibrary/0003/Run.info')


def stage_warm_library(folder, fixture, tool, csv_tool, *, filename):
    staged = staged_library(folder, filename)
    shutil.copyfile(fixture, staged)
    if dump_records(tool, staged) != dump_records(csv_tool, folder / CSV_LIST):
        raise ValueError('Warm fixture does not decode to the generated CSV reference records')


def install_fixture(disk, folder, *, filename=CSV_LIST):
    guest = 'ScanBench'
    commands = [
        'write', str(staged_library(folder, filename)), f'{guest}/{filename}', '+',
        'makedir', f'{guest}/UiLibrary',
    ]
    fallback = folder / smoke.HISTORICAL_PREVIEW_NAME
    if fallback.is_file():
        commands.extend(('+', 'write', str(fallback), f'{guest}/{fallback.name}'))
    for drawer in sorted((folder / 'UiLibrary').iterdir()):
        guest_drawer = f'{guest}/UiLibrary/{drawer.name}'
        commands.extend(('+', 'makedir', guest_drawer))
        for file in sorted(drawer.iterdir()):
            commands.extend(('+', 'write', str(file), f'{guest_drawer}/{file.name}'))
    smoke.disk_tool(disk, 'open', 'part=0', '+', *commands)


def read_measurements(path, *, require_memory=False, startup_only=False, game_previews=False):
    records = path.read_text(encoding='ascii').splitlines()
    if not records or not records[0].startswith('frequency '):
        raise ValueError('Missing UI timer frequency')
    frequency = int(records[0].split()[1])
    if frequency <= 0:
        raise ValueError('Invalid UI timer frequency')
    stages = {}
    for line in records[1:]:
        kind, stage, *values = line.split()
        sample = stages.setdefault(stage, {'phases': {}})
        if kind == 'memory' and len(values) == 4 and 'memory' not in sample:
            chip_before, chip_after, fast_before, fast_after = map(int, values)
            sample['memory'] = dict(chip_before=chip_before, chip_after=chip_after,
                                    chip_delta=chip_after - chip_before, fast_before=fast_before,
                                    fast_after=fast_after, fast_delta=fast_after - fast_before)
        elif kind == 'low-memory' and len(values) == 5 and 'memory_low_water' not in sample:
            sample['memory_low_water'] = values
        elif kind == 'phase' and len(values) == 3 and values[0] not in sample['phases']:
            phase, ticks, calls = values
            ticks, calls = int(ticks), int(calls)
            sample['phases'][phase] = dict(ticks=ticks, calls=calls, seconds=ticks / frequency)
        else:
            raise ValueError(f'Malformed or duplicate UI measurement {line!r}')
    expected_stages = ('startup',) if startup_only else STAGES
    if set(stages) != set(expected_stages):
        raise ValueError(f'Expected UI stages {expected_stages}, got {tuple(stages)}')
    for name, sample in stages.items():
        if 'memory' not in sample or set(sample['phases']) != set(PHASES):
            raise ValueError(f'Incomplete phase report for {name}')
        if 'memory_low_water' in sample:
            memory = sample['memory']
            sample['memory_low_water'] = bench.memory_low_water(
                sample['memory_low_water'], memory['chip_before'], memory['fast_before'],
                memory['chip_after'], memory['fast_after'])
        elif require_memory:
            raise ValueError(f'Missing UI memory low-water mark for {name}')
    startup = stages['startup']['phases']
    for phase in ('csv-load', 'window-open', 'startup-ready'):
        if startup[phase]['calls'] != 1:
            raise ValueError(f'Expected one startup measurement for {phase}')
    if startup['startup-ready']['ticks'] < max(startup['window-open']['ticks'], startup['csv-load']['ticks']):
        raise ValueError('Startup completed before its window or saved list was ready')
    for phase in (*IMAGE_WORK, 'preview-layout'):
        if startup[phase]['calls']:
            raise ValueError(f'Startup ran {phase} before the list accepted input')
    if startup_only:
        return dict(frequency=frequency, stages=stages)
    for stage, minimum in (('search-1', 6), ('search-2', 6), ('groups', 4)):
        if stages[stage]['phases']['list']['calls'] < minimum:
            raise ValueError(f'{stage} did not measure {minimum} list rebuilds')
    if stages['navigation']['phases']['move']['calls'] != 12:
        raise ValueError('Expected exactly 12 measured keyboard moves')
    load = 'game-load' if game_previews else 'default-load'
    if stages['first-preview']['phases'][load]['calls'] != 1:
        raise ValueError('The first selection did not load the expected preview exactly once')
    if stages['navigation']['phases']['default-load']['calls']:
        raise ValueError('Navigation reloaded the cached fallback')
    layout = stages['layout']['phases']
    if layout['layout-mode']['calls'] < 2:
        raise ValueError('The layout stage did not apply both layout changes')
    for phase in (*LIST_WORK, *IMAGE_WORK):
        if layout[phase]['calls']:
            raise ValueError(f'Crossing the compact width ran {phase}')
    return dict(frequency=frequency, stages=stages)


def verify_ui_snapshots(folder, tool, filename, workload, *, reference=None, staged_digest=None):
    staged = staged_library(folder, filename)
    saved = folder / snapshot_name('saved', filename)
    if not staged.is_file() and reference is None:
        if saved.exists():
            raise RuntimeError('Empty startup produced a saved game list')
        return {}
    if reference is not None:
        records = record_rows(reference)
        for path in (staged, folder / 'startup-before.raw', saved):
            if not path.is_file() or bench.sha256(path) != staged_digest:
                raise RuntimeError(f'{workload}: {path.name} changed the staged library bytes')
            smoke.expect_smoke_records(normalized_snapshot(tool, path)[0], records, path.name)
        return dict(saved_list_sha256=staged_digest, startup_before_sha256=staged_digest,
                    records_sha256=hashlib.sha256(reference).hexdigest())
    if not saved.is_file() or bench.sha256(staged) != bench.sha256(saved):
        raise RuntimeError(f'{workload} changed the saved game list')
    _, initial_digest = normalized_snapshot(tool, staged)
    _, saved_digest = normalized_snapshot(tool, saved)
    if initial_digest != saved_digest:
        raise RuntimeError(f'{workload} changed the decoded saved records')
    return dict(saved_list_sha256=bench.sha256(saved), records_sha256=saved_digest)


def verify_startup_markers(folder, rows, library):
    driver_log = (folder / 'ui-driver.log').read_text(encoding='ascii').splitlines()
    if driver_log.count(f'UI_STARTUP_VERIFIED {rows} rows, empty selection') != 1:
        raise RuntimeError('Guest did not verify startup rows and empty selection')
    checks = (folder / 'startup-files.log').read_text(encoding='ascii').splitlines()
    if checks.count(f'UI_STARTUP_FILES_VERIFIED {library}') != 2:
        raise RuntimeError('Guest did not verify the startup files before launch and after exit')
    return driver_log


def verify_startup(folder, expected, tool, *, filename=CSV_LIST, reference=None, staged_digest=None,
                   save_on_exit=None, check_live_records=False):
    library = startup_library_kind(folder, filename)
    driver_log = verify_startup_markers(folder, len(expected), library)
    if filename != CSV_LIST and staged_library(folder, filename).is_file() and reference is None:
        raise ValueError('Missing independent encoded startup reference')
    hashes = verify_ui_snapshots(folder, tool, filename, 'Startup', reference=reference,
                                 staged_digest=staged_digest)
    if library in ('launch-csv', 'launch-present'):
        prefs = (folder / STARTUP_PREFS).read_bytes()
        if save_on_exit is not None and prefs != smoke.launch_preferences(save_on_exit, real_library=True).encode('ascii'):
            raise RuntimeError('The staged launch UI preferences changed during the run')
        for moment in ('before', 'after'):
            if (folder / f'startup-prefs-{moment}').read_bytes() != prefs:
                raise RuntimeError(f'Guest startup preferences did not match {moment} the run')
        records = record_rows(reference if reference is not None else (folder / 'gameslist.records').read_bytes())
        hashes['ui_correctness'] = verify_launch_ui(folder, expected, records, driver_log, filename=filename)
        return hashes
    verify_attached_rows(folder / 'startup-rows.bin', expected)
    if check_live_records:
        live = folder / STARTUP_LIVE
        if driver_log.count(STARTUP_LIVE_MARKER) != 1 or not live.is_file():
            raise RuntimeError('Guest did not capture the live startup records')
        smoke.expect_smoke_records(smoke.read_smoke_records(live), record_rows(reference), live.name)
        hashes['live_records_sha256'] = bench.sha256(live)
    return hashes


def verify_launch_ui(folder, expected, records, driver_log, *, filename=CSV_LIST):
    game_previews = (folder / GAME_PREVIEWS).is_file()
    marker = LAUNCH_UI_MARKER.replace('fallback', 'game preview') if game_previews else LAUNCH_UI_MARKER
    if driver_log.count(marker) != 1:
        raise RuntimeError('Guest did not verify the real launch library interactions')
    if game_previews and driver_log.count(RENDERED_GAME_PREVIEW_MARKER) != 1:
        raise RuntimeError('Guest did not verify the rendered game preview')
    if not game_previews and filename != CSV_LIST and driver_log.count(RENDERED_FALLBACK_MARKER) != 1:
        raise RuntimeError('Guest did not verify the rendered launch fallback')
    favourites = attached_rows(row for row in records if visible_saved_row(row) and row[4])
    search = [row for row in expected if LAUNCH_SEARCH.encode('ascii') in row[1].lower()]
    evidence = {}
    for (stage, capture), rows in zip(LAUNCH_UI_ROWS.items(), (expected, favourites, search, expected)):
        path = folder / capture
        verify_attached_rows(path, rows)
        evidence[stage] = dict(rows=len(rows), selection='empty', preview='none',
                               capture=capture, capture_sha256=bench.sha256(path))
    evidence['quick_search']['query'] = LAUNCH_SEARCH
    target, title = f'{smoke.LAUNCH_DRAWER}/{smoke.LAUNCH_TARGETS["whdload"]}', smoke.REAL_LAUNCH_TITLE
    selection = folder / 'launch-ui-selection.path'
    preview = 'game preview' if game_previews else 'fallback'
    if not selection.is_file() or selection.read_bytes() != target.encode('ascii'):
        raise RuntimeError(f'Guest did not capture the dispatch path with a rendered {preview}')
    evidence['selection'] = dict(path=target, title=title, index=0,
                                 preview='game' if game_previews else 'fallback', rendered=True,
                                 capture=selection.name, capture_sha256=bench.sha256(selection))
    raw_hash_key = 'csv_sha256' if filename == CSV_LIST else 'raw_sha256'
    evidence['persisted'] = {
        raw_hash_key: bench.sha256(folder / snapshot_name('saved', filename)),
        'prefs_before_sha256': bench.sha256(folder / 'startup-prefs-before'),
        'prefs_after_sha256': bench.sha256(folder / 'startup-prefs-after'),
    }
    return evidence


def launch_ui_artifact_digests(folder):
    artifacts = LAUNCH_UI_ARTIFACTS
    if (folder / GAME_PREVIEWS).is_file():
        artifacts = tuple(name for name in artifacts if name != smoke.HISTORICAL_PREVIEW_NAME)
        artifacts += (GAME_PREVIEWS, LAUNCH_GAME_PREVIEW)
    for name in artifacts:
        if not (folder / name).is_file():
            raise ValueError(f'Paired launch UI is missing {name} in {folder}')
    return {name: bench.sha256(folder / name) for name in artifacts}


CODEC_FILENAMES = {
    'inline-csv': CSV_LIST, 'compact-csv': CSV_LIST,
    'compact-tsv': 'gameslist.tsv', 'compact-binary': 'gameslist.bin',
}


def verify_codec_phases(shared, codec, filename, tool, report):
    path = shared / CODEC_REPORT
    snapshot = shared / CODEC_SNAPSHOT
    if codec is None:
        if path.exists() or snapshot.exists():
            raise ValueError('Codec probe requires --codec-phases')
        return None

    staged = staged_library(shared, filename)
    present = staged.is_file()
    if snapshot.is_file() != present:
        raise ValueError('Scratch codec snapshot presence differs from the startup fixture')
    count = 0
    snapshot_report = None
    if present:
        control = record_rows(dump_records(tool, staged))
        actual = dump_records(tool, snapshot)
        count = len(control)
        smoke.expect_smoke_records(record_rows(actual), control, snapshot.name)
        snapshot_report = dict(bytes=snapshot.stat().st_size, sha256=bench.sha256(snapshot),
                               records_sha256=hashlib.sha256(actual).hexdigest())

    records = path.read_text(encoding='ascii').splitlines()
    frequency = report['frequency']
    if (len(records) != len(CODEC_PHASES) + 1 or
            records[0].split() != ['codec-phases-v1', codec, str(frequency)]):
        raise ValueError('Invalid codec phase report, codec variant or EClock frequency')
    phases = {}
    for name, line in zip(CODEC_PHASES, records[1:]):
        fields = line.split()
        if (len(fields) != 3 or fields[0] != name or
                any(not value.isdecimal() or len(value) > 10 for value in fields[1:])):
            raise ValueError(f'Invalid codec phase line {line!r}')
        ticks, calls = map(int, fields[1:])
        if max(ticks, calls) > 0xffffffff or (ticks and not calls):
            raise ValueError(f'Invalid codec phase counts for {name}')
        phases[name] = dict(ticks=ticks, calls=calls, seconds=ticks / frequency)

    binary = codec == 'compact-binary'
    tsv = codec == 'compact-tsv'
    expect = {
        'read-codec': 1, 'read-build': count, 'read-publish': int(tsv or binary),
        'read-decode': 2 * count if codec == 'compact-csv' else count,
        'read-crc': 1 + count + bool(count) if binary else 0,
        'write-codec': 1, 'write-pool': int(binary), 'write-encode': count, 'write-finish': 1,
    }
    if binary:
        expect.update({'read-stdio': 3 + count + bool(count), 'read-frame': 2 + bool(count),
                       'read-alloc': int(bool(count)), 'write-crc': phases['write-stdio']['calls'] - 1})
    else:
        expect.update({'write-crc': 0, 'write-stdio': count + int(tsv)})
        if not tsv:
            expect['read-alloc'] = 2
    if not present:
        expect = dict.fromkeys(CODEC_PHASES, 0)
    for name, calls in expect.items():
        if phases[name]['calls'] != calls:
            raise ValueError(f'Expected {calls} {name} calls, saw {phases[name]["calls"]}')
    if present:
        minimum = {
            'read-stdio': 2 if tsv else count + 1,
            'read-frame': count + int(tsv) if not binary else 2,
            'read-alloc': int(bool(count)) if tsv else 0,
            'write-stdio': count + 2 + bool(count) if binary else count,
        }
        for name, calls in minimum.items():
            if phases[name]['calls'] < calls:
                raise ValueError(f'Expected at least {calls} {name} calls, saw {phases[name]["calls"]}')
        if tsv and not count and phases['read-alloc']['calls']:
            raise ValueError('Empty TSV unexpectedly allocated backing')

    for operation in ('read', 'write'):
        total = phases[f'{operation}-codec']['ticks']
        subtotal = sum(phases[name]['ticks'] for name in CODEC_PHASES
                       if name.startswith(operation + '-') and name not in ('read-codec', 'write-codec', 'write-finish'))
        if subtotal > total:
            raise ValueError(f'Summed {operation} subphases exceed the codec span')
    if phases['read-codec']['ticks'] > report['stages']['startup']['phases']['csv-load']['ticks']:
        raise ValueError('Codec load exceeded the saved-list load span')
    return dict(codec=codec, frequency=frequency, stored_rows=count, phases=phases, snapshot=snapshot_report,
                report_sha256=bench.sha256(path))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--profile', required=True, type=Path, help='calibrated IDE template')
    parser.add_argument('--image', required=True, type=Path, help='disposable-copy RDB input')
    parser.add_argument('--probe', required=True, type=Path, help='instrumented launcher binary')
    parser.add_argument('--no-memory-sampling', action='store_true',
                        help='require a probe built with --no-memory-sampling')
    parser.add_argument('--codec-phases', choices=CODEC_FILENAMES,
                        help='require and verify the named codec diagnostic probe on a startup fixture')
    bench.add_machine_argument(parser)
    parser.add_argument('--driver', type=Path, help='prebuilt native-input')
    workloads = parser.add_mutually_exclusive_group(required=True)
    workloads.add_argument('--rows', type=int, choices=(1000, 3000),
                           help='fixed warm fixture for historical probes that render a fallback IFF')
    workloads.add_argument('--startup-empty', action='store_true',
                           help='measure startup with no saved list or preferences')
    workloads.add_argument('--startup-csv', type=Path,
                           help=f'measure startup with a saved CSV of up to {UI_STARTUP_MAX_ROWS} visible rows '
                                'and default preferences')
    workloads.add_argument('--startup-library', type=Path,
                           help=f'measure startup with an encoded candidate library up to {UI_STARTUP_MAX_ROWS} visible rows')
    workloads.add_argument('--startup-launch-library', type=Path,
                           help='measure startup and verify UI with the real 203 records and dispatch row')
    parser.add_argument('--save-stats-on-exit', action='store_true',
                        help='use deferred stats preferences for --startup-launch-library')
    parser.add_argument('--storage', nargs=2, metavar=('FILENAME', 'TOOL'),
                        help='use this candidate saved-list filename and host record tool')
    startup_control = parser.add_mutually_exclusive_group()
    startup_control.add_argument('--expected-csv', type=Path, help='independent CSV control for --startup-library')
    startup_control.add_argument('--expected-records', type=Path,
                                 help='independent canonical record dump for --startup-library')
    parser.add_argument('--storage-fixture', type=Path, help='encoded counterpart of --startup-launch-library')
    parser.add_argument('--check-live-records', action='store_true',
                        help='capture and verify the live list after --startup-library reaches ready')
    parser.add_argument('--warm-fixture', type=Path, help='candidate encoding of the selected --rows fixture')
    parser.add_argument('--record-tool', type=Path, help='host CSV library-records executable (built by default)')
    parser.add_argument('--fallback', type=Path,
                        help='fallback preview IFF, such as the baseline bytes for a layout-only comparison')
    parser.add_argument('--game-previews', action='store_true',
                        help='stage per-game artwork for current builds in the browse workloads')
    parser.add_argument('--check-raster', action='store_true', help='check rendered list states after timing')
    parser.add_argument('--timeout', type=int, default=300)
    parser.add_argument('--keep-artifacts', action='store_true',
                        help='keep the disposable guest disk after WinUAE exits')
    args = parser.parse_args()
    startup_only = args.rows is None
    if startup_only and (args.fallback or args.check_raster):
        parser.error('--fallback and --check-raster require --rows')
    if args.game_previews and (args.fallback or (startup_only and not args.startup_launch_library)):
        parser.error('--game-previews requires a browse workload and replaces --fallback')
    filename = CSV_LIST
    if args.storage:
        try:
            filename = saved_list_name(args.storage[0])
        except ValueError as error:
            parser.error(str(error))
        if filename == CSV_LIST or args.startup_csv:
            parser.error('--storage needs a distinct filename and cannot use a CSV startup workload')
        decoder = Path(args.storage[1])
        if not decoder.is_file() or not os.access(decoder, os.X_OK):
            parser.error('--storage requires an executable host decoder')
    if args.codec_phases and (not startup_only or args.startup_launch_library or
                             filename != CODEC_FILENAMES[args.codec_phases]):
        parser.error('--codec-phases requires --startup-empty or a matching --startup-csv/--startup-library')
    if args.startup_library and not args.storage:
        parser.error('--startup-library requires --storage')
    if args.check_live_records and not args.startup_library:
        parser.error('--check-live-records requires --startup-library')
    control = args.expected_records or args.expected_csv
    if bool(control) != bool(args.startup_library) or (control and not control.is_file()):
        parser.error('--startup-library requires an existing --expected-csv or --expected-records control')
    if control and (not args.startup_library.is_file() or control.samefile(args.startup_library)):
        parser.error('--startup-library and its independent control must be separate existing files')
    if bool(args.storage_fixture) != bool(args.storage and args.startup_launch_library):
        parser.error('--storage-fixture is required for encoded --startup-launch-library with --storage')
    if args.storage_fixture and not args.storage_fixture.is_file():
        parser.error('--storage-fixture must be an existing encoded library')
    if bool(args.warm_fixture) != bool(args.storage and not startup_only):
        parser.error('--warm-fixture is required for candidate warm runs and requires --rows and --storage')
    if args.save_stats_on_exit and not args.startup_launch_library:
        parser.error('--save-stats-on-exit requires --startup-launch-library')
    template_bytes = args.profile.read_bytes()
    template = template_bytes.decode('cp1252')
    binary_cpu = None
    if args.startup_launch_library:
        template = smoke.render_launch_profile(template, '@DISK@', '@CONTROL@', args.machine)
    else:
        bench.render_profile(template, 'DUMMY', 'DUMMY', args.machine)
        binary_cpu = bench.check_binary_cpu(args.probe, args.machine)
    inputs = (args.profile, args.image, args.probe, args.driver, args.startup_csv, args.startup_library,
              args.startup_launch_library, control, args.storage_fixture, args.warm_fixture, args.record_tool,
              args.fallback, Path(args.storage[1]) if args.storage else None)
    with smoke.retained_runs(inputs):
        run_benchmark(args, template_bytes, template, binary_cpu, filename, control)


def run_benchmark(args, template_bytes, template, binary_cpu, filename, control):
    startup_only = args.rows is None
    source_profile_digest = hashlib.sha256(template_bytes).hexdigest()
    image_digest = bench.sha256(args.image)
    output = smoke.new_run_directory('ui-bench', keep=args.keep_artifacts)
    print(f'UI benchmark artifacts: {output}', flush=True)
    shared = output / 'control'
    shared.mkdir()
    if args.game_previews:
        (shared / GAME_PREVIEWS).touch()
    probe = args.probe
    if args.startup_launch_library:
        probe = shared / smoke.PACKAGE_DRAWER
        shutil.copyfile(args.probe, probe)
        binary = smoke.launch_binary_record(probe, args.machine)
        binary_cpu = binary['cpu']
    csv_tool = args.record_tool or output / 'library-records'
    if not args.record_tool and (not args.storage or args.warm_fixture or args.expected_csv or args.storage_fixture):
        build_csv_record_tool(csv_tool)
    tool = Path(args.storage[1]) if args.storage else csv_tool
    tool_digest = bench.sha256(tool)
    startup_fixture = args.startup_library or args.startup_csv or args.storage_fixture
    reference = staged_digest = None
    if startup_only:
        if control:
            reference = dump_records(csv_tool, control) if args.expected_csv else control.read_bytes()
        expected = stage_startup(shared, startup_fixture, tool, filename=filename,
                                 launch_library=args.startup_launch_library, save_on_exit=args.save_stats_on_exit,
                                 reference=reference, csv_tool=csv_tool, check_live_records=args.check_live_records,
                                 codec_phases=bool(args.codec_phases), game_previews=args.game_previews)
        if args.storage and startup_fixture:
            reference = (shared / STARTUP_REFERENCE).read_bytes()
            staged_digest = bench.sha256(staged_library(shared, filename))
        rows = len(expected)
    else:
        rows = args.rows
        write_fixture(shared, rows, args.fallback or DEFAULT_FALLBACK, game_previews=args.game_previews)
        if args.warm_fixture:
            stage_warm_library(shared, args.warm_fixture, tool, csv_tool, filename=filename)
        mode = 'ui-perf-raster' if args.check_raster else 'ui-perf'
        script = RUN_SCRIPT.format(rows=rows, mode=mode, filename=filename, snapshot=snapshot_name('saved', filename))
        (shared / 'run').write_text(script, encoding='ascii')
        (shared / 'launch-app').write_text(bench.LAUNCH_APP, encoding='ascii')
    if args.driver:
        shutil.copyfile(args.driver, shared / 'native-input')
    else:
        smoke.build_probe(shared, 'native-input')
    disk = output / 'guest.hdf'
    with bench.disposable_disk(disk, args.keep_artifacts) as guest:
        if startup_only:
            prepare_startup_image(args.image, disk, probe, shared, output / 'startup-sequence',
                                  image_digest=image_digest, filename=filename)
        else:
            bench.prepare_image(args.image, disk, args.probe, shared, output / 'startup-sequence',
                                image_digest=image_digest)
            install_fixture(disk, shared, filename=filename)
        if smoke.winuae_is_running():
            raise RuntimeError('Another process owns WinUAE')
        bench.boot_guest(template, disk, shared, output / 'bench.uae', args.timeout,
                         expect_app=True, guest=guest, machine=args.machine)
    bench.verify_volumes(shared)
    assets = ('run', 'launch-app', 'native-input')
    preview_asset = smoke.HISTORICAL_PREVIEW_NAME
    if args.game_previews:
        preview_asset = LAUNCH_GAME_PREVIEW if args.startup_launch_library else f'UiLibrary/0001/{smoke.SCREENSHOT_FILE}'
        assets += (GAME_PREVIEWS,)
    if startup_only:
        details = verify_startup(shared, expected, tool, filename=filename, reference=reference,
                                 staged_digest=staged_digest, save_on_exit=args.save_stats_on_exit,
                                 check_live_records=args.check_live_records)
        if args.startup_launch_library:
            if bench.sha256(probe) != binary['sha256']:
                raise RuntimeError('The staged launch UI binary changed during the run')
            workload = smoke.real_launch_workload(shared)
            details.update(workload=workload['id'], launch_workload=workload, app_revision=binary['revision'],
                           save_stats_on_exit=args.save_stats_on_exit)
            assets += (STARTUP_PREFS, preview_asset)
            if args.storage:
                details['ui_artifact_sha256'] = launch_ui_artifact_digests(shared)
        else:
            details['workload'] = 'startup-library' if args.startup_library else (
                'startup-csv' if args.startup_csv else 'startup-empty')
    else:
        details = verify_warm(shared, rows, args.check_raster, tool, filename=filename)
        assets += (CSV_LIST, smoke.PREFERENCES_FILE, 'repos.prefs', preview_asset,
                   f'UiLibrary/0002/{smoke.SCREENSHOT_FILE}', 'UiLibrary/0003/Run.info')
    staged = staged_library(shared, filename).name
    if (shared / staged).is_file() and staged not in assets:
        assets += (staged,)
    if reference is not None:
        if (shared / STARTUP_REFERENCE).read_bytes() != reference:
            raise RuntimeError('The staged startup record control changed during the run')
        assets += (STARTUP_REFERENCE,)
    if bench.sha256(args.image) != image_digest:
        raise RuntimeError('Source IDE image bytes changed during the run')
    if bench.sha256(tool) != tool_digest:
        raise RuntimeError('Record tool changed during the run')
    report = read_measurements(shared / 'ui-perf.txt', require_memory=not args.no_memory_sampling,
                               startup_only=startup_only, game_previews=args.game_previews)
    if args.no_memory_sampling and any('memory_low_water' in stage for stage in report['stages'].values()):
        raise RuntimeError('The probe was built with memory sampling enabled')
    codec_phases = verify_codec_phases(shared, args.codec_phases, filename, tool, report)
    if codec_phases is not None:
        report['codec_phases'] = codec_phases
    memory = report['stages']['startup']['memory']
    bench.verify_guest_memory(args.machine, memory['chip_before'], memory['fast_before'])
    fixture_digests = {name: bench.sha256(shared / name) for name in assets}
    fixture_digests['genres'] = (details['ui_artifact_sha256']['genres'] if 'ui_artifact_sha256' in details else
                                 bench.sha256(smoke.ROOT / 'assets/genres'))
    report.update(rows=rows, memory_sampling=not args.no_memory_sampling,
                  machine=bench.machine_record(template, args.machine),
                  binary_cpu=binary_cpu, binary_sha256=bench.sha256(probe), image_sha256=image_digest,
                  profile_sha256=hashlib.sha256(template_bytes).hexdigest(), emulator_sha256=bench.emulator_hash(),
                  source_profile_sha256=source_profile_digest,
                  saved_list_filename=filename, record_tool_sha256=tool_digest,
                  fixture_sha256=fixture_digests,
                  versions=(shared / 'versions.txt').read_text(encoding='latin-1').strip(), **details)
    (output / 'report.json').write_text(json.dumps(report, indent=2) + '\n', encoding='ascii')
    if startup_only:
        startup = report['stages']['startup']['phases']
        print(f"PASS: {rows} exact rows, empty selection; first window {startup['window-open']['seconds']:.3f}s, "
              f"usable list {startup['startup-ready']['seconds']:.3f}s; see report.json")
        if args.startup_launch_library:
            print('PASS: real library Favourites, live search, dispatch preview, restored rows and saved bytes')
    else:
        print('PASS: exact UI rows, selection, previews and saved library; see report.json')


def verify_warm(shared, rows, check_raster, tool, *, filename=CSV_LIST):
    layout = 'resize' if (shared / GAME_PREVIEWS).is_file() else 'compact crossing'
    expected = (f'UI_VERIFIED {rows} exact row IDs, empty selection after rebuilds, 12 timed moves, '
                f'stable {layout}')
    driver_log = (shared / 'ui-driver.log').read_text(encoding='ascii').splitlines()
    if expected not in driver_log:
        raise RuntimeError('Guest did not verify the row and selection invariants')
    if check_raster and 'UI_RASTER_VERIFIED zero, one and scrolled-to-filter reset' not in driver_log:
        raise RuntimeError('Guest did not verify the raster changes')
    if not staged_library(shared, filename).is_file():
        raise RuntimeError('Missing the staged warm fixture')
    hashes = verify_ui_snapshots(shared, tool, filename, 'Warm measurement')
    focus = [line.split()[1] for line in driver_log if line.startswith('UI_LAYOUT_FOCUS ')]
    if focus not in (['kept'], ['lost']):
        raise RuntimeError('Guest did not report search focus after the compact crossing')
    return dict(layout_search_focus=focus[0], **hashes)


if __name__ == '__main__':
    main()
