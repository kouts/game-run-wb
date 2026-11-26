#!/usr/bin/env python3
"""Measure startup or warm ReAction interactions on a calibrated IDE guest."""

import argparse
import csv
import json
from pathlib import Path
import shutil
import tempfile

import bench
import demo
import smoke


STAGES = ('startup', 'search-1', 'search-2', 'groups', 'navigation', 'first-preview', 'layout')
PHASES = ('list', 'detach-free', 'visit-alloc', 'attach-sort', 'selection', 'choices',
          'row-alloc', 'move', 'preview', 'default-load', 'game-load', 'default-decode',
          'game-decode', 'icon-attempt', 'render', 'csv-load', 'window-open',
          'startup-ready', 'preview-layout', 'layout-mode')
IMAGE_WORK = ('default-load', 'game-load', 'default-decode', 'game-decode', 'icon-attempt')
LIST_WORK = ('list', 'detach-free', 'visit-alloc', 'attach-sort', 'row-alloc')
DEFAULT_FALLBACK = smoke.ROOT / 'assets/GameLaunch.iff'
ROOT_PATH = 'SYS:ScanBench/UiLibrary'
PREFERENCES = ('hide_side_panel=0\nhide_screenshots=0\n'
               'screenshot_width=160\nscreenshot_height=128\n'
               'filter_use_enter=0\nstart_with_favorites=0\nsave_stats_on_exit=0\n')
RUN_SETUP = '''FailAt 21
Version FULL >GameLaunchTest:versions.txt
Version scsi.device FULL >>GameLaunchTest:versions.txt
Info >GameLaunchTest:volumes.txt
'''
RUN_DRIVER = '''\
C:Run >NIL: Execute GameLaunchTest:launch-app
GameLaunchTest:native-input {mode} {rows} >GameLaunchTest:ui-driver.log
'''
RUN_SCRIPT = RUN_SETUP + 'Copy SYS:ScanBench/gamelaunch.prefs ENVARC:gamelaunch.prefs\n' + RUN_DRIVER + '''\
IF WARN
  Echo FAIL >GameLaunchTest:result.txt
ELSE
  Copy SYS:ScanBench/gameslist.csv GameLaunchTest:saved.csv
  IF WARN
    Echo FAIL >GameLaunchTest:result.txt
  ELSE
    Echo PASS >GameLaunchTest:result.txt
  ENDIF
ENDIF
'''
STARTUP_CHECK = 'GameLaunchTest:native-input ui-startup-files {library} {redirect}GameLaunchTest:startup-files.log\n'


def expected_startup_rows(path):
    demo.fixture_rows(path)
    rows = []
    with path.open(encoding='latin-1', newline='') as stream:
        for row in csv.reader(stream, delimiter=';', strict=True):
            instance = int(row[0])
            title = row[9] if len(row) > 9 else ''
            if not title:
                title = f'{row[1]} [{instance}]' if instance > 0 else row[1]
            # Saved titles and the instance-suffixed label fit in a 128-byte C buffer.
            rows.append((row[3].encode('latin-1'), title.encode('latin-1')[:127]))
    # Startup sorts the displayed titles with strcmp, so compare guest bytes.
    return sorted(rows, key=lambda row: row[1])


def stage_startup(folder, fixture):
    if fixture is None:
        expected, library = [], 'empty'
    else:
        staged = folder / 'gameslist.csv'
        shutil.copyfile(fixture, staged)
        expected, library = expected_startup_rows(staged), 'csv'
    check_before = STARTUP_CHECK.format(library=library, redirect='>')
    check_after = STARTUP_CHECK.format(library=library, redirect='>>')
    app_failed = '''IF WARN
  Echo 10 >GameLaunchTest:app-rc.txt
  Quit 10
ENDIF
'''
    run = RUN_SETUP + check_before + '''IF WARN
  Echo FAIL >GameLaunchTest:result.txt
  Quit 10
ENDIF
''' + RUN_DRIVER.format(mode='ui-startup', rows=len(expected)) + '''IF WARN
  Echo FAIL >GameLaunchTest:result.txt
ELSE
  Echo PASS >GameLaunchTest:result.txt
ENDIF
'''
    launch = bench.LAUNCH_APP.removesuffix('Echo "$RC" >GameLaunchTest:app-rc.txt\n')
    launch += app_failed + check_after + app_failed
    if fixture is not None:
        launch += 'Copy SYS:ScanBench/gameslist.csv GameLaunchTest:saved.csv\n' + app_failed
    launch += 'Echo 0 >GameLaunchTest:app-rc.txt\n'
    (folder / 'run').write_text(run, encoding='ascii')
    (folder / 'launch-app').write_text(launch, encoding='ascii')
    return expected


def prepare_startup_image(source, disk, binary, folder, startup):
    shutil.copyfile(source, disk)
    bench.install_startup(disk, startup)
    commands = [
        'makedir', 'ScanBench', '+',
        'write', str(binary), 'ScanBench/GameLaunch', '+',
        'write', str(smoke.ROOT / 'assets/genres'), 'ScanBench/genres',
    ]
    csv = folder / 'gameslist.csv'
    if csv.is_file():
        commands.extend(('+', 'write', str(csv), 'ScanBench/gameslist.csv'))
    smoke.disk_tool(disk, 'open', 'part=0', '+', *commands)


def write_fixture(folder, rows, fallback=DEFAULT_FALLBACK):
    if rows not in (1000, 3000):
        raise ValueError('Expected a fixed 1,000- or 3,000-row fixture')
    with (folder / 'gameslist.csv').open('w', encoding='ascii', newline='\n') as output:
        for i in range(1, rows + 1):
            group = 'Alpha' if i <= rows // 4 else 'Alpine' if i <= rows // 2 else 'Zulu'
            title = f'{group} {i:04d}'
            path = f'{ROOT_PATH}/{i:04d}/Run.slave'
            output.write(f'0;"{title}";"Arcade";"{path}";{int(i % 4 == 0)};0;0;0;0;"";0;1;"OCS";\n')
    (folder / 'gamelaunch.prefs').write_text(PREFERENCES, encoding='ascii')
    (folder / 'repos.prefs').write_text(f'{ROOT_PATH}\n', encoding='ascii')
    shutil.copyfile(fallback, folder / 'GameLaunch.iff')
    (folder / 'UiLibrary').mkdir()
    for i in (1, 2, 3):
        drawer = folder / 'UiLibrary' / f'{i:04d}'
        drawer.mkdir()
        (drawer / 'Run.slave').touch()
    (folder / 'UiLibrary/0002/GameLaunch.iff').write_bytes(smoke.solid_ilbm(160, 96))
    shutil.copyfile(smoke.ROOT / 'assets/GameLaunch.info', folder / 'UiLibrary/0003/Run.info')


def install_fixture(disk, folder):
    guest = 'ScanBench'
    commands = [
        'write', str(folder / 'gameslist.csv'), f'{guest}/gameslist.csv', '+',
        'write', str(folder / 'GameLaunch.iff'), f'{guest}/GameLaunch.iff', '+',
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
    if stages['first-preview']['phases']['default-load']['calls'] != 1:
        raise ValueError('The first selection did not load the fallback exactly once')
    if stages['navigation']['phases']['default-load']['calls']:
        raise ValueError('Navigation reloaded the cached fallback')
    layout = stages['layout']['phases']
    if layout['layout-mode']['calls'] < 2:
        raise ValueError('The layout stage did not apply both layout changes')
    for phase in (*LIST_WORK, *IMAGE_WORK):
        if layout[phase]['calls']:
            raise ValueError(f'Crossing the compact width ran {phase}')
    return dict(frequency=frequency, stages=stages)


def verify_startup(folder, expected):
    rows = len(expected)
    driver_log = (folder / 'ui-driver.log').read_text(encoding='ascii').splitlines()
    if f'UI_STARTUP_VERIFIED {rows} rows, empty selection' not in driver_log:
        raise RuntimeError('Guest did not verify startup rows and empty selection')
    library = 'csv' if rows else 'empty'
    checks = (folder / 'startup-files.log').read_text(encoding='ascii').splitlines()
    if checks.count(f'UI_STARTUP_FILES_VERIFIED {library}') != 2:
        raise RuntimeError('Guest did not verify the startup files before launch and after exit')
    saved = folder / 'saved.csv'
    if rows and (folder / 'gameslist.csv').read_bytes() != saved.read_bytes():
        raise RuntimeError('Startup changed the saved game list')
    if not rows and saved.exists():
        raise RuntimeError('Empty startup produced a saved game list')
    capture = folder / 'startup-rows.bin'
    if not capture.is_file():
        raise RuntimeError('Guest did not capture the attached startup rows')
    fields = capture.read_bytes().split(b'\0')
    if len(fields) != 2 * rows + 1 or fields[-1]:
        raise RuntimeError(f'Incomplete startup row capture for {rows} rows')
    for index, want in enumerate(expected):
        actual = tuple(fields[2 * index:2 * index + 2])
        if actual != want:
            raise RuntimeError(f'Startup row {index + 1} (path, title) was {actual!r}, expected {want!r}')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--profile', required=True, type=Path, help='calibrated IDE template')
    parser.add_argument('--image', required=True, type=Path, help='disposable-copy RDB input')
    parser.add_argument('--probe', required=True, type=Path, help='instrumented GameLaunch binary')
    parser.add_argument('--no-memory-sampling', action='store_true',
                        help='require a probe built with --no-memory-sampling')
    bench.add_machine_argument(parser)
    parser.add_argument('--driver', type=Path, help='prebuilt native-input')
    workloads = parser.add_mutually_exclusive_group(required=True)
    workloads.add_argument('--rows', type=int, choices=(1000, 3000), help='fixed warm interaction fixture')
    workloads.add_argument('--startup-empty', action='store_true',
                           help='measure startup with no saved list or preferences')
    workloads.add_argument('--startup-csv', type=Path,
                           help='measure startup with an explicit real 203-game CSV and default preferences')
    parser.add_argument('--fallback', type=Path,
                        help='fallback preview IFF, such as the baseline bytes for a layout-only comparison')
    parser.add_argument('--check-raster', action='store_true', help='check rendered list states after timing')
    parser.add_argument('--timeout', type=int, default=300)
    parser.add_argument('--keep-artifacts', action='store_true',
                        help='keep the disposable guest disk after WinUAE exits')
    args = parser.parse_args()
    startup_only = args.rows is None
    if startup_only and (args.fallback or args.check_raster):
        parser.error('--fallback and --check-raster require --rows')
    template = args.profile.read_bytes().decode('cp1252')
    bench.render_profile(template, 'DUMMY', 'DUMMY', args.machine)
    binary_cpu = bench.check_binary_cpu(args.probe, args.machine)
    image_digest = bench.sha256(args.image)
    output = Path(tempfile.mkdtemp(prefix='ui-bench-', dir=smoke.BASE))
    print(f'UI benchmark artifacts: {output}', flush=True)
    shared = output / 'control'
    shared.mkdir()
    if startup_only:
        expected = stage_startup(shared, args.startup_csv)
        rows = len(expected)
    else:
        rows = args.rows
        write_fixture(shared, rows, args.fallback or DEFAULT_FALLBACK)
        mode = 'ui-perf-raster' if args.check_raster else 'ui-perf'
        (shared / 'run').write_text(RUN_SCRIPT.format(rows=rows, mode=mode), encoding='ascii')
        (shared / 'launch-app').write_text(bench.LAUNCH_APP, encoding='ascii')
    if args.driver:
        shutil.copyfile(args.driver, shared / 'native-input')
    else:
        smoke.build_probe(shared, 'native-input')
    disk = output / 'guest.hdf'
    with bench.disposable_disk(disk, args.keep_artifacts) as guest:
        if startup_only:
            prepare_startup_image(args.image, disk, args.probe, shared, output / 'startup-sequence')
        else:
            bench.prepare_image(args.image, disk, args.probe, shared, output / 'startup-sequence')
            install_fixture(disk, shared)
        with smoke.runner_lock():
            if smoke.winuae_is_running():
                raise RuntimeError('Another process owns WinUAE')
            bench.boot_guest(template, disk, shared, output / 'bench.uae', args.timeout,
                             expect_app=True, guest=guest, machine=args.machine)
    bench.verify_volumes(shared)
    assets = ('run', 'launch-app', 'native-input')
    if startup_only:
        verify_startup(shared, expected)
        workload = 'startup-csv' if rows else 'startup-empty'
        details = dict(workload=workload)
        if rows:
            assets += ('gameslist.csv',)
    else:
        details = verify_warm(shared, rows, args.check_raster)
        assets += ('gameslist.csv', 'gamelaunch.prefs', 'repos.prefs', 'GameLaunch.iff',
                   'UiLibrary/0002/GameLaunch.iff', 'UiLibrary/0003/Run.info')
    if bench.sha256(args.image) != image_digest:
        raise RuntimeError('Source IDE image bytes changed during the run')
    report = read_measurements(shared / 'ui-perf.txt', require_memory=not args.no_memory_sampling,
                               startup_only=startup_only)
    if args.no_memory_sampling and any('memory_low_water' in stage for stage in report['stages'].values()):
        raise RuntimeError('The probe was built with memory sampling enabled')
    memory = report['stages']['startup']['memory']
    bench.verify_guest_memory(args.machine, memory['chip_before'], memory['fast_before'])
    fixture_digests = {name: bench.sha256(shared / name) for name in assets}
    fixture_digests['genres'] = bench.sha256(smoke.ROOT / 'assets/genres')
    report.update(rows=rows, memory_sampling=not args.no_memory_sampling,
                  machine=bench.machine_record(template, args.machine),
                  binary_cpu=binary_cpu, binary_sha256=bench.sha256(args.probe), image_sha256=image_digest,
                  profile_sha256=bench.sha256(args.profile), emulator_sha256=bench.emulator_hash(),
                  fixture_sha256=fixture_digests,
                  versions=(shared / 'versions.txt').read_text(encoding='latin-1').strip(), **details)
    (output / 'report.json').write_text(json.dumps(report, indent=2) + '\n', encoding='ascii')
    if startup_only:
        startup = report['stages']['startup']['phases']
        print(f"PASS: {rows} exact rows, empty selection; first window {startup['window-open']['seconds']:.3f}s, "
              f"usable list {startup['startup-ready']['seconds']:.3f}s; see report.json")
    else:
        print('PASS: exact UI rows, selection, previews and saved CSV; see report.json')


def verify_warm(shared, rows, check_raster):
    expected = (f'UI_VERIFIED {rows} exact row IDs, empty selection after rebuilds, 12 timed moves, '
                'stable compact crossing')
    driver_log = (shared / 'ui-driver.log').read_text(encoding='ascii').splitlines()
    if expected not in driver_log:
        raise RuntimeError('Guest did not verify the row and selection invariants')
    if check_raster and 'UI_RASTER_VERIFIED zero, one and scrolled-to-filter reset' not in driver_log:
        raise RuntimeError('Guest did not verify the raster changes')
    if (shared / 'gameslist.csv').read_bytes() != (shared / 'saved.csv').read_bytes():
        raise RuntimeError('Warm measurement changed the saved game list')
    focus = [line.split()[1] for line in driver_log if line.startswith('UI_LAYOUT_FOCUS ')]
    if focus not in (['kept'], ['lost']):
        raise RuntimeError('Guest did not report search focus after the compact crossing')
    return dict(layout_search_focus=focus[0])


if __name__ == '__main__':
    main()
