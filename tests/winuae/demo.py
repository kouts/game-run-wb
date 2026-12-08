#!/usr/bin/env python3
"""Open launcher with the real 203-game fixture in a disposable WinUAE guest."""

import argparse
import csv
from io import StringIO
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

import bench
import smoke


GAME_COUNT = 203
CONTROL_INPUTS = {'binary': smoke.PACKAGE_DRAWER, 'fixture': 'gameslist.csv', 'snapshot': 'snapshot-frame'}
PREFERENCES = 'start_with_favorites=0\n'
RUN_SCRIPT = f'''FailAt 21
C:Version >LauncherTest:version.txt
C:Info >LauncherTest:volumes.txt
C:Copy LauncherTest:{smoke.PREFERENCES_FILE} ENVARC:{smoke.PREFERENCES_FILE} >LauncherTest:setup.log
IF WARN
  C:Echo FAIL >LauncherTest:capture-result.txt
  Quit 10
ENDIF
C:Run >NIL: Execute LauncherTest:launch-app
C:Wait 5
LauncherTest:snapshot-frame >LauncherTest:capture.log
IF WARN
  C:Echo FAIL >LauncherTest:capture-result.txt
ELSE
  C:Echo PASS >LauncherTest:capture-result.txt
ENDIF
'''
LAUNCH_APP = f'''FailAt 21
Stack 65536
CD LauncherTest:
LauncherTest:{smoke.PACKAGE_DRAWER} >LauncherTest:app.log
C:Echo "$RC" >LauncherTest:app-rc.txt
'''


def fixture_rows(path):
    contents = path.read_text(encoding='latin-1')
    if smoke.saved_locations(path) is not None:
        contents = contents.partition('\n@\n')[2]
    rows = list(csv.reader(StringIO(contents), delimiter=';', strict=True))
    paths = set()
    for number, row in enumerate(rows, 1):
        if len(row) < 9 or row[7:9] != ['0', '0']:
            raise ValueError(f'{path}, row {number}: expected a visible saved-list record')
        game_path = row[3].casefold()
        if not (game_path.startswith('bench:games/') and game_path.endswith('.slave')):
            raise ValueError(f'{path}, row {number}: expected a BENCH:Games slave path')
        paths.add(game_path)
    if len(rows) != GAME_COUNT or len(paths) != GAME_COUNT:
        raise ValueError(f'{path}: expected {GAME_COUNT} distinct game rows, '
                         f'found {len(rows)} rows and {len(paths)} slave paths')
    return len(rows)


def stage_control(shared, inputs):
    shared.mkdir()
    for name, filename in CONTROL_INPUTS.items():
        if name in inputs:
            shutil.copyfile(inputs[name], shared / filename)
    fixture = shared / CONTROL_INPUTS['fixture']
    copied_fixture_digest = bench.sha256(fixture)
    if smoke.saved_locations(fixture) is None:
        smoke.seed_saved_locations(fixture, ['BENCH:Games'])
    assets = smoke.ROOT / 'assets'
    shutil.copyfile(assets / 'genres', shared / 'genres')
    guide = (assets / 'launcher.guide').read_bytes()
    guide = guide.replace(b'{app_name}', smoke.APP_DISPLAY_NAME.encode('ascii'))
    guide = guide.replace(b'{app_stem}', smoke.PACKAGE_DRAWER.encode('ascii'))
    (shared / f'{smoke.PACKAGE_DRAWER}.guide').write_bytes(guide)
    for name, contents in (('run', RUN_SCRIPT), ('launch-app', LAUNCH_APP),
                           (smoke.PREFERENCES_FILE, PREFERENCES)):
        (shared / name).write_text(contents, encoding='ascii')
    return copied_fixture_digest


def wait_for_capture(shared, guest, timeout):
    marker = shared / 'capture-result.txt'
    app_status = shared / 'app-rc.txt'
    frame = shared / 'launcher-window.ppm'

    def capture_complete():
        if app_status.is_file() and (code := app_status.read_text(encoding='ascii').strip()):
            raise RuntimeError(f'launcher exited before the capture (status {code}). See {shared / "app.log"}')
        status = marker.read_text(encoding='ascii').strip() if marker.is_file() else ''
        if status == 'FAIL':
            raise RuntimeError(f'Guest setup or window capture failed. See logs in {shared}')
        return status == 'PASS' and frame.is_file() and frame.stat().st_size > 0

    guest.wait(capture_complete, timeout, 0.25,
               early_exit=f'WinUAE exited before the window capture. See {shared}',
               timeout_error=TimeoutError(f'Window capture timed out. See {shared}'))
    bench.verify_volumes(shared)
    return frame


def run_demo(inputs, timeout, keep_artifacts):
    if smoke.winuae_is_running():
        raise RuntimeError('Close the existing WinUAE session before starting the demo')

    work = Path(tempfile.mkdtemp(prefix='demo-', dir=smoke.BASE))
    print(f'Demo artifacts: {work}', flush=True)
    report = {}
    try:
        disk = work / 'guest.hdf'
        shared = work / 'control'
        config = work / 'demo.uae'
        config_win = smoke.windows_path(config)
        if ' ' in config_win:
            raise ValueError('The Windows path to the demo workspace must be space-free')
        template = inputs['profile'].read_text(encoding='cp1252')
        profile = bench.render_profile(template, smoke.windows_path(disk), smoke.windows_path(shared))
        config.write_bytes(profile.encode('cp1252'))

        copied_fixture_digest = stage_control(shared, inputs)
        fixture = shared / CONTROL_INPUTS['fixture']
        rows = fixture_rows(fixture)
        if 'snapshot' not in inputs:
            smoke.build_probe(shared, CONTROL_INPUTS['snapshot'])
        report.update({
            'expected_game_count': rows,
            'inputs': {name: {'path': str(path), 'sha256': bench.sha256(path)} for name, path in inputs.items()},
            'generated_profile_sha256': bench.sha256(config),
            'staged_fixture_sha256': bench.sha256(fixture),
            'snapshot_sha256': bench.sha256(shared / CONTROL_INPUTS['snapshot']),
        })
        for name, filename in CONTROL_INPUTS.items():
            if name not in inputs:
                continue
            copied_digest = copied_fixture_digest if name == 'fixture' else bench.sha256(shared / filename)
            if copied_digest != report['inputs'][name]['sha256']:
                raise RuntimeError(f'{name} changed during staging')
        bench.write_report(work, report)

        with bench.disposable_disk(disk, keep_artifacts) as guest:
            shutil.copyfile(inputs['image'], disk)
            if bench.sha256(disk) != report['inputs']['image']['sha256']:
                raise RuntimeError('Source image changed during staging')
            bench.install_startup(disk, work / 'startup-sequence')
            if 'whdload' in inputs:
                smoke.disk_tool(disk, 'open', 'part=0', '+', 'write', str(inputs['whdload']), 'C/WHDLoad')
            if smoke.winuae_is_running():
                raise RuntimeError('Another WinUAE session started during staging')
            with guest:
                guest.start(config_win)
                frame = wait_for_capture(shared, guest, timeout)
                report['capture'] = {'path': str(frame), 'sha256': bench.sha256(frame)}
                bench.write_report(work, report)
                if smoke.powershell(guest.identity + ' { "RUNNING" }; exit 0') != 'RUNNING':
                    raise RuntimeError('WinUAE exited before the manual session')
                print(f'launcher window captured: {frame}', flush=True)
                print(f'Inspect the capture for visible rows, an empty search field and Total {rows} games.',
                      flush=True)
                print('WinUAE is open for manual use. Close it when finished.', flush=True)
                smoke.powershell(guest.identity + ' { $p.WaitForExit() }; exit 0')
    except BaseException as exc:
        report.update(outcome='FAIL', error=str(exc) or type(exc).__name__)
        try:
            bench.write_report(work, report)
        except OSError as report_error:
            print(f'WARNING: could not write report in {work}: {report_error}', file=sys.stderr)
        raise
    else:
        report.update(outcome='PASS', error=None)
        bench.write_report(work, report)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--profile', type=Path, required=True, help='IDE benchmark .uae template')
    parser.add_argument('--image', type=Path, required=True, help='RDB hardfile with the real BENCH: library')
    parser.add_argument('--fixture', type=Path, required=True, help='203-row saved list for the image')
    parser.add_argument('--binary', type=Path, required=True, help='launcher executable')
    parser.add_argument('--snapshot', type=Path, help='prebuilt snapshot-frame executable (default: build it)')
    parser.add_argument('--whdload', type=Path, help='optional WHDLoad command to install in the guest copy')
    parser.add_argument('--timeout', type=int, default=120, help='window capture timeout in seconds')
    parser.add_argument('--keep-artifacts', action='store_true', help='keep the writable hardfile after exit')
    args = parser.parse_args()
    if args.timeout <= 0:
        parser.error('--timeout must be positive')
    inputs = {name: path.expanduser().resolve() for name, path in vars(args).items() if isinstance(path, Path)}
    for name, path in inputs.items():
        if not path.is_file():
            parser.error(f'--{name} must name an existing file: {path}')
    if not smoke.XDFTOOL.is_file():
        raise RuntimeError(f'Missing {smoke.XDFTOOL}; see CONTRIBUTING.md#winuae-tests')

    smoke.BASE.mkdir(parents=True, exist_ok=True)
    with smoke.runner_lock():
        run_demo(inputs, args.timeout, args.keep_artifacts)


if __name__ == '__main__':
    try:
        main()
    except KeyboardInterrupt:
        sys.exit(130)
    except (OSError, RuntimeError, ValueError, csv.Error, subprocess.CalledProcessError) as exc:
        print(f'ERROR: {exc}', file=sys.stderr)
        sys.exit(1)
