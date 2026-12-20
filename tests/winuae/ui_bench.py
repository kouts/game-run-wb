#!/usr/bin/env python3
"""Measure startup or warm ReAction interactions on a calibrated IDE guest."""

import argparse
import csv
import hashlib
import json
from pathlib import Path
import shutil

import bench
from benchmark_rows import (SNAPSHOT_FILE, EMPTY_SNAPSHOT, attached_rows, build_csv_record_tool, dump_records, normalized_snapshot,
                            record_rows, verify_attached_rows, verify_csv_framing, visible_saved_row)
import smoke
from compact_snapshot import encode_snapshot


STAGES = ('startup', 'search-1', 'search-2', 'groups', 'navigation', 'first-preview', 'layout')
PHASES = ('list', 'detach-free', 'visit-alloc', 'attach-sort', 'selection', 'choices',
          'row-alloc', 'move', 'preview', 'game-load',
          'game-decode', 'icon-attempt', 'render', 'csv-load', 'window-open',
          'startup-ready', 'preview-layout', 'layout-mode')
IMAGE_WORK = ('game-load', 'game-decode', 'icon-attempt')
LIST_WORK = ('list', 'detach-free', 'visit-alloc', 'attach-sort', 'row-alloc')
ROOT_PATH = 'SYS:ScanBench/UiLibrary'
UI_STARTUP_MAX_ROWS = 5000  # Matches ui-perf-wire-input.h.
PREFERENCES = ('hide_side_panel=0\n'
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
RUN_SCRIPT = RUN_SETUP + f'Copy SYS:ScanBench/{smoke.PREFERENCES_FILE} ENVARC:{smoke.PREFERENCES_FILE}\n' + RUN_DRIVER + f'''\
IF WARN
  Echo FAIL >LauncherTest:result.txt
ELSE
  Copy SYS:ScanBench/{SNAPSHOT_FILE} LauncherTest:saved.csv
  IF WARN
    Echo FAIL >LauncherTest:result.txt
  ELSE
    Echo PASS >LauncherTest:result.txt
  ENDIF
ENDIF
'''
STARTUP_CHECK = 'LauncherTest:native-input ui-startup-files {library} {redirect}LauncherTest:startup-files.log\n'
STARTUP_PREFS = 'launch.prefs'
LAUNCH_SEARCH = 'sta'  # Matches the native driver's live-search input.
LAUNCH_UI_MARKER = 'UI_LAUNCH_VERIFIED favourites, live search, game preview and restored list'
RENDERED_GAME_PREVIEW_MARKER = 'UI_LAUNCH_GAME_PREVIEW_RENDERED'
LAUNCH_GAME_PREVIEW = smoke.REAL_LAUNCH_PREVIEW
LAUNCH_UI_ROWS = {
    'startup': 'startup-rows.bin', 'favourites': 'launch-ui-favourites.bin',
    'quick_search': 'launch-ui-search.bin', 'restored': 'launch-ui-restored.bin',
}


def expected_startup_rows(path, tool):
    visible = [row for row in record_rows(dump_records(tool, path)) if visible_saved_row(row)]
    if len(visible) > UI_STARTUP_MAX_ROWS:
        raise ValueError(f'{path}: expected at most {UI_STARTUP_MAX_ROWS} visible rows, found {len(visible)}')
    return attached_rows(visible)


def startup_library_kind(folder):
    if (folder / STARTUP_PREFS).is_file():
        return 'launch-csv'
    return 'csv' if (folder / SNAPSHOT_FILE).is_file() else 'empty'


def stage_startup(folder, fixture, tool, *, launch_library=None, save_on_exit=False):
    staged = folder / SNAPSHOT_FILE
    setup = RUN_SETUP
    if launch_library:
        smoke.stage_real_launch_csv(folder, launch_library)
        preferences = smoke.launch_preferences(save_on_exit, real_library=True)
        (folder / STARTUP_PREFS).write_text(preferences, encoding='ascii')
        smoke.stage_launch_preview(folder)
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
        staged.write_bytes(encode_snapshot(fixture.read_bytes()))
    expected = []
    if staged.is_file():
        verify_csv_framing(staged, complete=False, allow_blank=True)
        expected = expected_startup_rows(staged, tool)
    library = startup_library_kind(folder)
    check_before = STARTUP_CHECK.format(library=library, redirect='>')
    check_after = STARTUP_CHECK.format(library=library, redirect='>>')
    app_failed = '''IF WARN
  Echo 10 >LauncherTest:app-rc.txt
  Quit 10
ENDIF
'''
    mode = 'ui-startup-launch' if launch_library else 'ui-startup'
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
        launch += f'Copy SYS:ScanBench/{SNAPSHOT_FILE} LauncherTest:saved.csv\n' + app_failed
    if launch_library:
        launch += f'C:Copy ENVARC:{smoke.PREFERENCES_FILE} LauncherTest:startup-prefs-after\n' + app_failed
    launch += 'Echo 0 >LauncherTest:app-rc.txt\n'
    (folder / 'run').write_text(run, encoding='ascii')
    (folder / 'launch-app').write_text(launch, encoding='ascii')
    return expected


def prepare_startup_image(source, disk, binary, folder, startup, *, image_digest=None):
    bench.copy_image(source, disk, image_digest)
    bench.install_startup(disk, startup)
    commands = [
        'makedir', 'ScanBench', '+',
        'write', str(binary), 'ScanBench/launcher', '+',
        'write', str(smoke.ROOT / 'assets/genre-suggestions.txt'), 'ScanBench/genre-suggestions.txt',
    ]
    if (folder / SNAPSHOT_FILE).is_file():
        commands.extend(('+', 'write', str(folder / SNAPSHOT_FILE), f'ScanBench/{SNAPSHOT_FILE}'))
    smoke.disk_tool(disk, 'open', 'part=0', '+', *commands)


def write_fixture(folder, rows):
    if rows not in (1000, 3000):
        raise ValueError('Expected a fixed 1,000- or 3,000-row fixture')
    snapshot = folder / SNAPSHOT_FILE
    with snapshot.open('w', encoding='ascii', newline='\n') as output:
        output.write(EMPTY_SNAPSHOT)
        writer = csv.writer(output, delimiter=';', quoting=csv.QUOTE_NONNUMERIC, lineterminator='\n')
        for i in range(1, rows + 1):
            group = 'Alpha' if i <= rows // 4 else 'Alpine' if i <= rows // 2 else 'Zulu'
            title = f'{group} {i:04d}'
            path = f'{ROOT_PATH}/{i:04d}/Run.slave'
            writer.writerow(('', 'Arcade', '', '', 0, 1, 'OCS', title, path, 0, 0, int(i % 4 == 0), 0, 0, 0, 0))
    snapshot.write_bytes(encode_snapshot(snapshot.read_bytes()))
    (folder / smoke.PREFERENCES_FILE).write_text(PREFERENCES, encoding='ascii')
    (folder / 'UiLibrary').mkdir()
    for i in (1, 2, 3):
        drawer = folder / 'UiLibrary' / f'{i:04d}'
        drawer.mkdir()
        (drawer / 'Run.slave').touch()
    (folder / f'UiLibrary/0001/{smoke.SCREENSHOT_FILE}').write_bytes(smoke.solid_ilbm(120, 72))
    (folder / f'UiLibrary/0002/{smoke.SCREENSHOT_FILE}').write_bytes(smoke.solid_ilbm(160, 96))
    shutil.copyfile(smoke.WORKBENCH_ICON, folder / 'UiLibrary/0003/Run.info')


def install_fixture(disk, folder):
    guest = 'ScanBench'
    commands = [
        'write', str(folder / SNAPSHOT_FILE), f'{guest}/{SNAPSHOT_FILE}', '+',
        'makedir', f'{guest}/UiLibrary',
    ]
    for drawer in sorted((folder / 'UiLibrary').iterdir()):
        guest_drawer = f'{guest}/UiLibrary/{drawer.name}'
        commands.extend(('+', 'makedir', guest_drawer))
        for file in sorted(drawer.iterdir()):
            commands.extend(('+', 'write', str(file), f'{guest_drawer}/{file.name}'))
    smoke.disk_tool(disk, 'open', 'part=0', '+', *commands)


def read_measurements(path, *, require_memory=False, startup_only=False):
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
    if stages['first-preview']['phases']['game-load']['calls'] != 1:
        raise ValueError('The first selection did not load the expected preview exactly once')
    layout = stages['layout']['phases']
    if layout['layout-mode']['calls'] < 2:
        raise ValueError('The layout stage did not apply both layout changes')
    for phase in (*LIST_WORK, *IMAGE_WORK):
        if layout[phase]['calls']:
            raise ValueError(f'Crossing the compact width ran {phase}')
    return dict(frequency=frequency, stages=stages)


def verify_ui_snapshots(folder, tool, workload):
    staged = folder / SNAPSHOT_FILE
    saved = folder / 'saved.csv'
    if not staged.is_file():
        if saved.exists():
            raise RuntimeError('Empty startup produced a saved game list')
        return {}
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


def verify_startup(folder, expected, tool, *, save_on_exit=False):
    library = startup_library_kind(folder)
    driver_log = verify_startup_markers(folder, len(expected), library)
    hashes = verify_ui_snapshots(folder, tool, 'Startup')
    if library == 'launch-csv':
        prefs = (folder / STARTUP_PREFS).read_bytes()
        if prefs != smoke.launch_preferences(save_on_exit, real_library=True).encode('ascii'):
            raise RuntimeError('The staged launch UI preferences changed during the run')
        for moment in ('before', 'after'):
            if (folder / f'startup-prefs-{moment}').read_bytes() != prefs:
                raise RuntimeError(f'Guest startup preferences did not match {moment} the run')
        records = record_rows((folder / SNAPSHOT_FILE).with_suffix('.records').read_bytes())
        hashes['ui_correctness'] = verify_launch_ui(folder, expected, records, driver_log)
        return hashes
    verify_attached_rows(folder / 'startup-rows.bin', expected)
    return hashes


def verify_launch_ui(folder, expected, records, driver_log):
    if driver_log.count(LAUNCH_UI_MARKER) != 1:
        raise RuntimeError('Guest did not verify the real launch library interactions')
    if driver_log.count(RENDERED_GAME_PREVIEW_MARKER) != 1:
        raise RuntimeError('Guest did not verify the rendered game preview')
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
    if not selection.is_file() or selection.read_bytes() != target.encode('ascii'):
        raise RuntimeError('Guest did not capture the dispatch path with a rendered game preview')
    evidence['selection'] = dict(path=target, title=title, index=0, preview='game', rendered=True,
                                 capture=selection.name, capture_sha256=bench.sha256(selection))
    evidence['persisted'] = {
        'csv_sha256': bench.sha256(folder / 'saved.csv'),
        'prefs_before_sha256': bench.sha256(folder / 'startup-prefs-before'),
        'prefs_after_sha256': bench.sha256(folder / 'startup-prefs-after'),
    }
    return evidence


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--profile', required=True, type=Path, help='calibrated IDE template')
    parser.add_argument('--image', required=True, type=Path, help='disposable-copy RDB input')
    parser.add_argument('--probe', required=True, type=Path, help='instrumented launcher binary')
    parser.add_argument('--no-memory-sampling', action='store_true',
                        help='require a probe built with --no-memory-sampling')
    bench.add_machine_argument(parser)
    parser.add_argument('--driver', type=Path, help='prebuilt native-input')
    workloads = parser.add_mutually_exclusive_group(required=True)
    workloads.add_argument('--rows', type=int, choices=(1000, 3000),
                           help='measure browsing with a fixed warm fixture and per-game previews')
    workloads.add_argument('--startup-empty', action='store_true',
                           help='measure startup with no saved list or preferences')
    workloads.add_argument('--startup-csv', type=Path,
                           help=f'measure startup with a saved CSV of up to {UI_STARTUP_MAX_ROWS} visible rows '
                                'and default preferences')
    workloads.add_argument('--startup-launch-library', type=Path,
                           help='measure startup and verify UI with the real 203 records and dispatch row')
    parser.add_argument('--save-stats-on-exit', action='store_true',
                        help='use deferred stats preferences for --startup-launch-library')
    parser.add_argument('--record-tool', type=Path, help='host CSV library-records executable (built by default)')
    parser.add_argument('--check-raster', action='store_true', help='check rendered list states after timing')
    parser.add_argument('--timeout', type=int, default=300)
    parser.add_argument('--keep-artifacts', action='store_true',
                        help='keep the disposable guest disk after WinUAE exits')
    args = parser.parse_args()
    startup_only = args.rows is None
    if startup_only and args.check_raster:
        parser.error('--check-raster requires --rows')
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
    inputs = (args.profile, args.image, args.probe, args.driver, args.startup_csv, args.startup_launch_library,
              args.record_tool)
    with smoke.retained_runs(inputs):
        run_benchmark(args, template_bytes, template, binary_cpu)


def run_benchmark(args, template_bytes, template, binary_cpu):
    startup_only = args.rows is None
    source_profile_digest = hashlib.sha256(template_bytes).hexdigest()
    image_digest = bench.sha256(args.image)
    output = smoke.new_run_directory('ui-bench', keep=args.keep_artifacts)
    print(f'UI benchmark artifacts: {output}', flush=True)
    shared = output / 'control'
    shared.mkdir()
    probe = args.probe
    if args.startup_launch_library:
        probe = shared / smoke.PACKAGE_DRAWER
        shutil.copyfile(args.probe, probe)
        binary = smoke.launch_binary_record(probe, args.machine)
        binary_cpu = binary['cpu']
    tool = args.record_tool or output / 'library-records'
    if not args.record_tool:
        build_csv_record_tool(tool)
    tool_digest = bench.sha256(tool)
    if startup_only:
        expected = stage_startup(shared, args.startup_csv, tool, launch_library=args.startup_launch_library,
                                 save_on_exit=args.save_stats_on_exit)
        rows = len(expected)
    else:
        rows = args.rows
        write_fixture(shared, rows)
        mode = 'ui-perf-raster' if args.check_raster else 'ui-perf'
        script = RUN_SCRIPT.format(rows=rows, mode=mode)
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
                                  image_digest=image_digest)
        else:
            bench.prepare_image(args.image, disk, args.probe, shared, output / 'startup-sequence',
                                image_digest=image_digest)
            install_fixture(disk, shared)
        if smoke.winuae_is_running():
            raise RuntimeError('Another process owns WinUAE')
        bench.boot_guest(template, disk, shared, output / 'bench.uae', args.timeout,
                         expect_app=True, guest=guest, machine=args.machine)
    bench.verify_volumes(shared)
    assets = ('run', 'launch-app', 'native-input')
    preview_asset = LAUNCH_GAME_PREVIEW if args.startup_launch_library else f'UiLibrary/0001/{smoke.SCREENSHOT_FILE}'
    if startup_only:
        details = verify_startup(shared, expected, tool, save_on_exit=args.save_stats_on_exit)
        if args.startup_launch_library:
            if bench.sha256(probe) != binary['sha256']:
                raise RuntimeError('The staged launch UI binary changed during the run')
            workload = smoke.real_launch_workload(shared)
            details.update(workload=workload['id'], launch_workload=workload, app_revision=binary['revision'],
                           save_stats_on_exit=args.save_stats_on_exit)
            assets += (STARTUP_PREFS, preview_asset)
        else:
            details['workload'] = 'startup-csv' if args.startup_csv else 'startup-empty'
    else:
        details = verify_warm(shared, rows, args.check_raster, tool)
        assets += (SNAPSHOT_FILE, smoke.PREFERENCES_FILE, preview_asset,
                   f'UiLibrary/0002/{smoke.SCREENSHOT_FILE}', 'UiLibrary/0003/Run.info')
    if (shared / SNAPSHOT_FILE).is_file() and SNAPSHOT_FILE not in assets:
        assets += (SNAPSHOT_FILE,)
    if bench.sha256(args.image) != image_digest:
        raise RuntimeError('Source IDE image bytes changed during the run')
    if bench.sha256(tool) != tool_digest:
        raise RuntimeError('Record tool changed during the run')
    report = read_measurements(shared / 'ui-perf.txt', require_memory=not args.no_memory_sampling,
                               startup_only=startup_only)
    if args.no_memory_sampling and any('memory_low_water' in stage for stage in report['stages'].values()):
        raise RuntimeError('The probe was built with memory sampling enabled')
    memory = report['stages']['startup']['memory']
    bench.verify_guest_memory(args.machine, memory['chip_before'], memory['fast_before'])
    fixture_digests = {name: bench.sha256(shared / name) for name in assets}
    fixture_digests['genre-suggestions.txt'] = bench.sha256(smoke.ROOT / 'assets/genre-suggestions.txt')
    report.update(rows=rows, memory_sampling=not args.no_memory_sampling,
                  machine=bench.machine_record(template, args.machine),
                  binary_cpu=binary_cpu, binary_sha256=bench.sha256(probe), image_sha256=image_digest,
                  profile_sha256=hashlib.sha256(template_bytes).hexdigest(), emulator_sha256=bench.emulator_hash(),
                  source_profile_sha256=source_profile_digest,
                  record_tool_sha256=tool_digest,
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


def verify_warm(shared, rows, check_raster, tool):
    expected = f'UI_VERIFIED {rows} exact row IDs, empty selection after rebuilds, 12 timed moves, stable resize'
    driver_log = (shared / 'ui-driver.log').read_text(encoding='ascii').splitlines()
    if expected not in driver_log:
        raise RuntimeError('Guest did not verify the row and selection invariants')
    if check_raster and 'UI_RASTER_VERIFIED zero, one and scrolled-to-filter reset' not in driver_log:
        raise RuntimeError('Guest did not verify the raster changes')
    if not (shared / SNAPSHOT_FILE).is_file():
        raise RuntimeError('Missing the staged warm fixture')
    hashes = verify_ui_snapshots(shared, tool, 'Warm measurement')
    focus = [line.split()[1] for line in driver_log if line.startswith('UI_LAYOUT_FOCUS ')]
    if focus not in (['kept'], ['lost']):
        raise RuntimeError('Guest did not report search focus after the layout crossing')
    return dict(layout_search_focus=focus[0], **hashes)


if __name__ == '__main__':
    main()
