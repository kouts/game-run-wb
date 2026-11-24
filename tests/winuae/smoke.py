#!/usr/bin/env python3
"""Build and run native AmigaOS smoke tests on an isolated WinUAE disk."""
import argparse
from contextlib import contextmanager
import csv
import fcntl
import filecmp
import hashlib
import json
from itertools import zip_longest
import os
from pathlib import Path
import re
import shutil
import signal
import struct
import subprocess
import sys
import tempfile
from threading import current_thread, main_thread
import time

from scenarios import (
    CURRENT_MUI, FIXTURE, MUI_REFERENCE, PREVIOUS_RELEASE, ROW_FIXTURES, SEARCH_CHECKS, TESTS, plan_scenarios,
)

ROOT = Path(__file__).resolve().parents[2]
TOOLS = Path(os.environ.get('IGAME_AMITOOLS_DIR', Path.home() / '.local/share/igame-test-tools/amitools'))
XDFTOOL = TOOLS / 'bin/xdftool'
BASE = Path(os.environ.get('IGAME_WINUAE_BASE', Path.home() / '.local/share/igame-test-tools/winuae')).expanduser()
RUN_MARKER = '.igame-smoke-run'
RUN_MARKER_CONTENT = b'iGame WinUAE smoke run\n'
KEEP_MARKER = '.keep-artifacts'
RUN_RETENTION_DAYS = 7
RUN_RETENTION_LIMIT = 20
GUEST_TOOLS = Path(os.environ.get('IGAME_GUEST_TOOLS', BASE / 'guest-tools')).expanduser()
GUEST_TOOLS_VOLUME = 'IGTOOLS'
MUI_TOOL = 'MUI/Libs/muimaster.library'
EXE = os.environ.get('IGAME_WINUAE_EXE', r'C:\Program Files\WinUAE\winuae64.exe')
VBCC = ROOT / 'scripts/run-vbcc.sh'
CORE_CHECKS = ('window', 'close', 'keyboard', 'hidden')
MUI_REPO = Path(os.environ.get('IGAME_MUI_REFERENCE', ROOT.parent / 'iGame')).expanduser().resolve()
PACKAGE_DRAWER = 'iGame-68K'
LEGACY_FILES = ('gameslist.csv', 'igame.prefs', 'repos.prefs', 'genres')
PACKAGE_CATALOGS = {
    'french': 'français', 'german': 'deutsch', 'greek': 'greek',
    'italiano': 'italiano', 'portuguese': 'português', 'turkish': 'türkçe',
}
PARITY_STEPS = {
    # Genre and chipset indices followed by the titles in Players order.
    'genre': {
        'strategy': (2, 0, ['Dune [1]', 'Dune Trade', 'Dune II']),
        'favourites': (2, 0, ['Dune [1]', 'Dune II']),
        'query': (2, 0, ['Dune II']),
        'unknown': (3, 0, ['Dune Unknown']),
        'unused': (4, 0, []),
        'lowercase': (5, 0, ['Dune Tactics']),
        'arcade': (1, 0, ['Asteroids']),
    },
    'chipset': {
        'ecs': (0, 1, ['ECS Pilot [1]', 'ECS Runner']),
        'aga': (0, 2, ['Rally Pro', 'Dune Trade', 'Sky Chase', 'Dune II']),
        'strategy': (3, 2, ['Rally Pro', 'Dune Trade', 'Dune II']),
        'favourites': (3, 2, ['Rally Pro', 'Dune II']),
        'query': (3, 2, ['Dune II']),
        'lowercase': (0, 3, ['lowercase aga decoy']),
        'ocs': (0, 4, ['OCS Pilot']),
        'hidden-only': (0, 5, []),
        'all': (2, 0, ['OCS Pilot', 'ECS Runner', 'Empty Chipset decoy', 'Sky Chase']),
        'before-scan': (2, 2, ['Sky Chase']),
        'after-scan': (0, 2, ['Rally Pro', 'Sky Chase', 'Dune II']),
        'stale': (0, 4, []),
        'scanned': (0, 6, ['OCS Pilot']),
    },
}
LAUNCH_TARGETS = {
    'whdload': 'Space Game.slave',
    'workbench': 'Workbench Game',
    'missing': 'Missing Game.slave',
    'failed': 'Failure Game.slave',
    'cancelled': 'Cancelled Game.slave',
    'no-icon': 'No Icon.slave',
}
LAUNCH_DRAWER = 'IGAMETEST:Launch Drawer'
SCAN_DRAWER = 'Repository With Spaces'
SCAN_GAME_PATH = f'IGAMETEST:{SCAN_DRAWER}/Fixture Game/Space Test.slave'
REAL_REPOSITORIES = ('First Repository', 'Second Repository')
SQRXZ = BASE / 'whdload-fixtures/games/Sqrxz'
SEARCH_TITLES = ['Alpha Mission', 'Dune', 'Dune II']
PARITY_STEPS['live-search'] = {
    stage: (0, 0, SEARCH_TITLES[1:] if stage in ('three', 'short-again') else SEARCH_TITLES)
    for stage in ('initial', 'one', 'two', 'three', 'short-again', 'cleared')
}
PARITY_STEPS['enter-search'] = {
    stage: (0, 0, ['Dune'] if stage == 'group' else SEARCH_TITLES)
    for stage in ('initial', 'one', 'two', 'three', 'tab', 'group')
}
PARITY_STEPS['hidden-view'] = {
    'hidden': (0, 0, ['Dune Hidden']),
    'restored': (0, 0, ['Alpha Mission', 'Dune II', 'Dune [1]']),
}
SAVED_REPO_GAMES = (
    ('Second Repository', 'Repository Beta'),
    ('First Repository', 'Repository Alpha'),
)


def launch_rows(case, played=False):
    return [
        ['0', 'Launch Fixture', 'Unknown', f'{LAUNCH_DRAWER}/{LAUNCH_TARGETS[case]}',
         '1', '5' if played else '4', '1' if played else '0', '0', '0', '', '1992', '1', 'ECS'],
        ['0', 'Existing Favourite', 'Arcade', 'IGAMETEST:Untouched',
         '1', '9', '1', '1', '0', 'Keep Me', '1994', '1', 'AGA'],
    ]


def verify_launch(shared, saved, case, save_on_exit):
    log = shared / 'launch.log'
    dispatched = case not in ('missing', 'no-icon')
    if not dispatched:
        if log.exists():
            raise RuntimeError('A launcher was called for an unavailable entry')
    else:
        expected = {
            'whdload': f'{LAUNCH_DRAWER}\nSpace Game.slave\n1\n10\nData Folder\n',
            'failed': f'{LAUNCH_DRAWER}\nFailure Game.slave\n0\n0\n\n',
            'cancelled': f'{LAUNCH_DRAWER}\nCancelled Game.slave\n0\n0\n\n',
            'workbench': 'Workbench startup\n',
        }[case]
        expected += '4\n' if save_on_exit else '5\n'
        if not log.is_file() or log.read_text(encoding='ascii') != expected:
            raise RuntimeError('Launcher arguments or play count at dispatch did not match')

    if saved_rows(saved) != launch_rows(case, played=dispatched):
        raise RuntimeError('Launch play count or other saved records did not match')
    print('PASS: launcher output and persisted stats match', flush=True)


def saved_rows(path):
    optional = ['', '0', '0', '']
    with path.open(newline='', encoding='latin-1') as stream:
        return [(row + optional[max(0, len(row) - 9):])[:13]
                for row in csv.reader(stream, delimiter=';')]


def stage_previous_release_input(destination, original):
    numeric = {0, 4, 5, 6, 7, 8, 10, 11}
    with destination.open('w', newline='', encoding='ascii') as stream:
        writer = csv.writer(stream, delimiter=';', quoting=csv.QUOTE_NONNUMERIC, lineterminator=';\n')
        for row in saved_rows(original):
            writer.writerow(int(value) if index in numeric else value for index, value in enumerate(row))


def verify_package(shared, args):
    drawer = shared / PACKAGE_DRAWER
    legacy = args.previous_release or args.workflow == 'legacy-import'
    expected = {'iGame', 'iGame.000', 'iGame.info', 'iGame.guide', 'igame.iff', 'genres', 'LICENSE'}
    catalogs = {f'Catalogs/{native}/iGame.catalog': f'build/catalogs/{source}/iGame.catalog'
                for source, native in PACKAGE_CATALOGS.items()}
    expected.update(catalogs)
    if legacy:
        expected.update(LEGACY_FILES)
    elif args.launch:
        expected.add('gameslist.csv')
    members = {path.relative_to(drawer).as_posix() for path in drawer.rglob('*') if path.is_file()}
    if expected != members or (shared / f'{PACKAGE_DRAWER}.info').exists():
        raise RuntimeError(f'Unexpected installed files or drawer icon: {sorted(expected ^ members)}')
    build = shared.parent / 'build'
    inputs = {'iGame': 'build/iGame', 'iGame.000': 'build/iGame.000', 'iGame.info': 'assets/iGame.info',
              'iGame.guide': 'assets/iGame.guide', 'igame.iff': 'assets/igame.iff',
              'LICENSE': 'LICENSE', **catalogs}
    if not legacy:
        inputs['genres'] = 'assets/genres'
    for name, original in (() if args.archive else inputs.items()):
        if not filecmp.cmp(drawer / name, build / original, shallow=False):
            raise RuntimeError(f'Installed {name} differs from the release input')
    return drawer


def verify_saved_list(shared, args):
    directory = verify_package(shared, args) if args.packaged and args.native else shared
    saved = directory / 'gameslist.csv'
    if args.workflow == 'legacy-import':
        for name in LEGACY_FILES:
            original = args.fixture.with_name(name)
            imported = directory / name
            if not imported.is_file() or imported.read_bytes() != original.read_bytes():
                raise RuntimeError(f'iGame did not preserve the legacy {name} file')
        print('PASS: ReAction preserved all four legacy files byte for byte')
        return
    if args.workflow == 'core-suite':
        for check in CORE_CHECKS:
            status = (shared / f'{check}-app-result.txt').read_text(encoding='ascii').strip()
            if status != 'PASS':
                raise RuntimeError(f'iGame exited with a failure status during the {check} check')
    if args.launch:
        verify_launch(shared, saved, args.launch, args.save_stats_on_exit)
        return
    if args.workflow == 'real-whdload':
        verify_real_whdload(shared, saved, args.fixture)
        return

    original = args.fixture or FIXTURE
    if args.compare == 'real-repositories':
        expected = (shared / 'expected-slaves.txt').read_text(encoding='latin-1').splitlines()
        actual = sorted(row[3] for row in saved_rows(saved))
        if actual != expected:
            raise RuntimeError(f'Expected {len(expected)} saved slave paths, got {len(actual)} '
                               f'with {len(set(expected) - set(actual))} missing')
        print(f'PASS: saved all {len(expected)} slave paths across both repositories')
        return
    if args.packaged and not args.previous_release:
        if saved.exists():
            raise RuntimeError('The empty install unexpectedly created a games list')
        return
    if args.workflow == 'game-edit':
        expected = saved_rows(original)
        expected[0][2], expected[0][4], expected[0][7], expected[0][9] = 'Adventure', '1', '1', 'edited'
        expected[1][3] = 'igametest:edits/new.slave'
        expected[1][9] = 'renamed'
        expected.append(['0', 'added', 'Adventure', 'igametest:edits/extra',
                         '0', '0', '0', '0', '0', '', '0', '0', ''])
        if saved_rows(saved) != expected:
            raise RuntimeError('Saved game edits did not match the expected records')
        return
    if args.workflow == 'hidden-genres':
        expected = saved_rows(original)
        expected[0][2] = 'Edited Genre'
        expected.append(['0', 'scanned fixture', 'Scanned Genre', 'IGAMETEST:Hidden Scan/Game.slave',
                         '0', '0', '0', '0', '0', '', '0', '0', ''])
        if saved_rows(saved) != expected:
            raise RuntimeError('The hidden-panel genre edit or scan saved unexpected records')
        initial = ['Unknown', 'Arcade', 'Other', 'Strategy', 'Unused']
        edited = ['Unknown', 'Arcade', 'Edited Genre', 'Fresh File', 'Other', 'Strategy', 'Unused']
        scanned = [*edited[:5], 'Scanned Genre', *edited[5:]]
        expected = [['Add a Game', '0', *initial], ['Item information', '1', *initial],
                    ['Add a Game', '0', *edited], ['Item information', '2', *scanned]]
        choices = (shared / 'editor-genres.tsv').read_text(encoding='ascii').splitlines()
        observed = [line.split('\t') for line in choices]
        if observed != expected:
            raise RuntimeError(f'Hidden-panel editor choices: expected {expected!r}, got {observed!r}')
        print('PASS: both hidden-panel editors offered record, file, edited, retained and scanned genres')
        return
    if args.workflow == 'skipped-rows':
        if saved.read_bytes() != original.read_bytes() or (shared / '.igame-save').exists():
            raise RuntimeError('Protected operations changed the original CSV or left staging')
        if (shared / 'saved-list-update.log').exists():
            raise RuntimeError('A protected operation attempted to acquire the staging drawer')
        warning = 'The original game list was kept. Repair or move gameslist.csv, then restart iGame.'
        if (shared / 'saved-list-warning.log').read_text(encoding='ascii').splitlines() != [warning]:
            raise RuntimeError('Expected exactly one saved-list protection warning')
        if (shared / 'app-result.txt').read_text(encoding='ascii').strip() != 'PASS':
            raise RuntimeError('iGame did not exit cleanly after the protected operations')
        return
    if args.workflow in ('joystick', 'joystick-autosense'):
        expected = saved_rows(original)
        expected[1][5:7] = ['1', '1']
        if ((shared / 'joystick-launch.txt').read_text(encoding='ascii').strip() != 'PASS' or
                saved_rows(saved) != expected):
            raise RuntimeError('Joystick launch or its saved play count did not match')
        return
    if args.workflow == 'repositories':
        expected = saved_rows(original)
        for title, path in (('Added Repository Game', 'IGAMETEST:Added/Run.slave'),
                            ('Existing Repository Game', 'IGAMETEST:Bench/Games/Run.slave')):
            expected.append(['0', title, 'Unknown', path, '0', '0', '0', '0', '0', '', '0', '0', ''])
        if saved_rows(saved) != expected:
            raise RuntimeError('Save followed by scan did not visit repositories in reverse file order')
        if (shared / 'first-app-result.txt').read_text(encoding='ascii').strip() != 'PASS':
            raise RuntimeError('iGame did not exit cleanly before reopening repositories after restart')
        return
    if args.workflow in ('scan-repositories', 'title-storage'):
        expected = saved_rows(original) if args.workflow == 'scan-repositories' else []
        for drawer, title in SAVED_REPO_GAMES:
            if args.workflow == 'title-storage' and title == 'Repository Alpha':
                title = 'Repository Altered'
            expected.append(['0', title, 'Unknown', f'IGAMETEST:{drawer}/Game.slave',
                             '0', '0', '0', '0', '0', '', '0', '0', ''])
        if saved_rows(saved) != expected:
            raise RuntimeError('Saved multi-repository scan results did not match')
        return
    if args.workflow == 'title-settings':
        expected = ['0', 'Slave Header Title', 'Unknown', 'IGAMETEST:TitleFixture/FastLane/Game.slave',
                    '0', '0', '0', '0', '0', '', '0', '0', '']
        if saved_rows(saved) != [expected]:
            raise RuntimeError('Title settings changed the wrong record or created a duplicate')
        if (shared / 'first-app-result.txt').read_text().strip() != 'PASS':
            raise RuntimeError('iGame did not exit cleanly before restarting with new settings')
        return
    if args.workflow == 'real-icon' and not filecmp.cmp(
            SQRXZ / 'Sqrxz.info', shared / 'Sqrxz/Sqrxz.info', shallow=False):
        raise RuntimeError('Game Properties changed the real Sqrxz icon after Cancel')
    chipset_scan = (args.compare or args.workflow) == 'chipset'
    if args.scan or args.mui_scan or chipset_scan:
        expected = saved_rows(original)
        if args.mui:
            # MUI has always stored generated display titles for visible duplicate entries.
            for row in expected:
                if int(row[0]) > 0 and not row[9] and row[7:9] == ['0', '0']:
                    row[9] = f'{row[1]} [{row[0]}]'[:127]
        if chipset_scan:
            if not filecmp.cmp(original, shared / 'before-scan.csv', shallow=False):
                raise RuntimeError('iGame modified the saved game list before the chipset scan')
            for row in expected:
                if row[3] == SCAN_GAME_PATH:
                    row[12] = 'CDTV'
        else:
            expected.append(['0', 'Repository Fixture', 'Unknown', SCAN_GAME_PATH,
                             '0', '0', '0', '0', '0', '', '0', '0', ''])
        if saved_rows(saved) != expected:
            raise RuntimeError('Saved scan results did not match the expected game list')
        if (shared / '.igame-save').exists():
            raise RuntimeError('Scan left its temporary save drawer behind')
    else:
        verify_unchanged_saved_list(original, saved)


def verify_unchanged_saved_list(original, saved):
    if not filecmp.cmp(original, saved, shallow=False):
        raise RuntimeError('iGame modified the saved game list')


def stage_interrupted_save(shared, state):
    drawer = shared / '.igame-save'
    drawer.mkdir()
    if state == 'drawer':
        return

    (drawer / 'write.lock').touch()
    if state in ('staged', 'backup'):
        (drawer / 'next.csv').write_text('Incomplete replacement\n', encoding='ascii')
    if state == 'backup':
        (shared / 'gameslist.csv').rename(drawer / 'previous.csv')
    elif state == 'promoted':
        (drawer / 'previous.csv').write_text('Obsolete copy\n', encoding='ascii')


def run(*args, **kwargs):
    return subprocess.run(args, check=True, **kwargs)


def windows_path(path):
    return run('wslpath', '-w', str(path), capture_output=True, text=True).stdout.strip()


def powershell(command):
    return run('powershell.exe', '-NoProfile', '-NonInteractive', '-Command', command,
               capture_output=True, text=True).stdout.strip()


@contextmanager
def runner_lock():
    with (BASE / '.smoke.lock').open('a') as lock:
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            raise RuntimeError('Another WinUAE smoke run or cleanup is in progress') from None
        yield


def smoke_run_timestamp(work, base_win):
    marker = work / RUN_MARKER
    if not marker.is_symlink() and marker.is_file() and marker.read_bytes() == RUN_MARKER_CONTENT:
        return marker.stat().st_mtime
    config = work / 'test.uae'
    if config.is_symlink() or not config.is_file():
        return None
    # Runs made before the marker was introduced have these two self-references.
    directory = f'{base_win}\\{work.name}'
    lines = config.read_text(encoding='cp1252', errors='replace').splitlines()
    if (any(line.startswith(f'hardfile2=rw,DH0:{directory}\\test.hdf,') for line in lines) and
            any(line.startswith(f'filesystem2=rw,DH1:IGAMETEST:{directory}\\shared,') for line in lines)):
        return config.stat().st_mtime
    return None


def managed_smoke_runs():
    base_win = windows_path(BASE)
    for work in BASE.iterdir():
        if re.fullmatch(r'run-[a-z0-9_]{8}', work.name) and not work.is_symlink() and work.is_dir():
            timestamp = smoke_run_timestamp(work, base_win)
            if timestamp is not None:
                yield timestamp, work


def winuae_is_running():
    return bool(powershell(
        'if (Get-Process -Name winuae,winuae64 -ErrorAction SilentlyContinue) { "RUNNING" }'))


def remove_old_runs(inputs=()):
    try:
        cutoff = time.time() - RUN_RETENTION_DAYS * 86400
        protected = [path.resolve() for path in inputs if path is not None]
        runs = sorted(((created, work) for created, work in managed_smoke_runs()
                       if not (work / KEEP_MARKER).exists() and
                       not any(path.is_relative_to(work) for path in protected)), reverse=True)
        old = [work for index, (created, work) in enumerate(runs)
               if index >= RUN_RETENTION_LIMIT or created < cutoff]
        if old and not winuae_is_running():
            for work in old:
                shutil.rmtree(work)
            print(f'Removed {len(old)} old smoke run(s)')
    except (OSError, subprocess.CalledProcessError) as exc:
        print(f'WARNING: automatic run cleanup could not finish: {exc}', file=sys.stderr)


def allocated_run_bytes(work):
    return sum((Path(directory) / name).lstat().st_blocks * 512
               for directory, _, names in os.walk(work, followlinks=False)
               for name in names)


def prune_runs(argv):
    parser = argparse.ArgumentParser(prog='smoke.py prune', description='Preview or delete old smoke runs.')
    parser.add_argument('--days', type=int, default=RUN_RETENTION_DAYS,
                        help='minimum age in days (default: %(default)s, 0 for all)')
    parser.add_argument('--delete', action='store_true', help='delete the listed run directories')
    parser.add_argument('--include-kept', action='store_true',
                        help='also list runs retained for debugging')
    args = parser.parse_args(argv)
    if args.days < 0:
        parser.error('--days must be zero or greater')
    if not BASE.is_dir():
        print(f'No WinUAE smoke runs under {BASE}')
        return

    with runner_lock():
        cutoff = time.time() - args.days * 86400
        runs = sorted(work for created, work in managed_smoke_runs()
                      if created < cutoff and (args.include_kept or not (work / KEEP_MARKER).exists()))
        if args.delete and runs and winuae_is_running():
            raise RuntimeError('Close WinUAE before deleting old smoke runs')
        total = 0
        for work in runs:
            size = allocated_run_bytes(work)
            if args.delete:
                shutil.rmtree(work)
            total += size
            print(f'{"Removed" if args.delete else "Would remove"} {work} ({size} allocated bytes)')
        print(f'{len(runs)} smoke run(s) {"removed" if args.delete else "eligible for removal"} '
              f'({total} allocated bytes)')


def disk_tool(disk, *args, read_only=False):
    env = dict(os.environ, PYTHONPATH=str(TOOLS))
    options = ('-r',) if read_only else ()
    run(sys.executable, str(XDFTOOL), *options, str(disk), *args, env=env)


def disk_has(disk, path):
    env = dict(os.environ, PYTHONPATH=str(TOOLS))
    return subprocess.run([sys.executable, str(XDFTOOL), '-r', str(disk), 'list', path],
                          stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, env=env).returncode == 0


def guest_tools(args):
    """Return the (path, purpose) tools a guest needs, staged from GUEST_TOOLS or kept from the baseline."""
    tools = []
    if args.packaged and args.native:
        tools.append(('C/LhA', '--packaged'))
    if args.workflow == 'real-whdload':
        tools.append(('C/WHDLoad', '--workflow real-whdload'))
    if args.workflow == 'game-information':
        tools.append(('Libs/openurl.library', '--workflow game-information'))
    return tools


def check_guest_tools(plans, baseline):
    for plan in plans:
        args = plan.options
        for path, purpose in guest_tools(args):
            if not (GUEST_TOOLS / path).is_file() and not disk_has(baseline, path):
                raise RuntimeError(f'{purpose} requires {GUEST_TOOLS / path} or {path} on {baseline}; '
                                   'see tests/winuae/README.md#guest-prerequisites')
        if args.mui and not (GUEST_TOOLS / MUI_TOOL).is_file() and not disk_has(baseline, 'Expansion/MUI'):
            raise RuntimeError(f'MUI runs need a standalone MUI tree with {GUEST_TOOLS / MUI_TOOL} '
                               f'or Expansion/MUI on {baseline}; see tests/winuae/README.md#guest-prerequisites')


def stage_guest_tools(disk, shared, args):
    """Install host-provided tools on the disposable disk; return whether to mount the MUI tree."""
    staged = []
    for path, _ in guest_tools(args):
        source = GUEST_TOOLS / path
        if source.is_file():
            replace = ('delete', path, '+') if disk_has(disk, path) else ()
            disk_tool(disk, *replace, 'write', str(source), path)
            staged.append(f'{path} {hashlib.sha256(source.read_bytes()).hexdigest()}')
    mount_mui = args.mui and not disk_has(disk, 'Expansion/MUI')
    if mount_mui:
        staged.append(f'{MUI_TOOL} {hashlib.sha256((GUEST_TOOLS / MUI_TOOL).read_bytes()).hexdigest()}')
    if staged:
        (shared / 'guest-tools.txt').write_text('\n'.join(staged) + '\n', encoding='ascii')
        print('Staged guest tools:\n  ' + '\n  '.join(staged), flush=True)
    return mount_mui


def build_probe(shared, source):
    shutil.copyfile(TESTS / f'{source}.c', shared / f'{source}.c')
    if source == 'native-input':
        for header in TESTS.glob('*-input.h'):
            shutil.copyfile(header, shared / header.name)
    run(str(VBCC), str(shared), '/bin/sh', '-c',
        'vc +aos68k -cpu=68000 -O2 -c99 -I"$NDK32_INC" "$1.c" -lamiga -o "$1"',
        'compile-probe', source)


def stage_app_script(shared, fault, workbench_start=False, packaged=False, desktop_start=False, *, case=None):
    directory = shared if case is None else shared / case
    output = 'IGAMETEST:' if case is None else f'IGAMETEST:{case}/'
    status = output + ('app-result.txt' if case is None else 'app-result.tmp')
    executable = f'IGAMETEST:{PACKAGE_DRAWER}/iGame' if packaged else 'IGAMETEST:iGame'
    launch = f'C:WBLoad {executable}' if workbench_start else executable
    if desktop_start:
        build_probe(shared, 'workbench-start')
        launch = f'IGAMETEST:workbench-start {executable}'
    on_success = ''
    if fault == 'app-exit':
        # Let the standard app handle its UI, then return an error from the launch command.
        (directory / 'fail-after-app').write_text('FailAt 21\nIGAMETEST:iGame\nQuit 10\n',
                                                 encoding='ascii')
        launch = f'Execute {output}fail-after-app'
    elif fault == 'changed-fixture':
        on_success = '  C:Echo changed >>IGAMETEST:gameslist.csv\n'

    publish = '' if case is None else f'C:Rename {status} {output}app-result.txt\n'
    (directory / 'run-native-app').write_text(
        'FailAt 21\n'
        f'{launch} >{output}igame.log\n'
        'IF WARN\n'
        f'  C:Echo FAIL >{status}\n'
        'ELSE\n'
        f'{on_success}'
        f'  C:Echo PASS >{status}\n'
        'ENDIF\n'
        f'{publish}', encoding='ascii')


def stage_launch(shared, case, save_on_exit, keep_app_icon=False):
    with (shared / 'gameslist.csv').open('w', newline='', encoding='ascii') as stream:
        writer = csv.writer(stream, delimiter=';', quoting=csv.QUOTE_NONNUMERIC, lineterminator=';\n')
        numeric = {0, 4, 5, 6, 7, 8, 10, 11}
        for row in launch_rows(case):
            writer.writerow(int(value) if index in numeric else value for index, value in enumerate(row))
    drawer = shared / 'Launch Drawer'
    drawer.mkdir()
    (drawer / 'Space Game.slave').touch()
    (drawer / 'Failure Game.slave').touch()
    (drawer / 'Cancelled Game.slave').touch()
    (drawer / 'No Icon.slave').touch()
    build_probe(shared, 'launch-fixture')
    shutil.copyfile(shared / 'launch-fixture', drawer / 'Workbench Game')
    (shared / 'launch.prefs').write_text(f'save_stats_on_exit={int(save_on_exit)}\n', encoding='ascii')
    fixture_mode = 'SETUP_KEEP_APP_ICON' if keep_app_icon else 'SETUP'
    return (
        'C:Copy IGAMETEST:launch.prefs ENVARC:igame.prefs\n'
        f'IGAMETEST:launch-fixture {fixture_mode} >IGAMETEST:launch-setup.log\n'
        'IF WARN\n'
        '  C:Echo FAIL >IGAMETEST:result.txt\n'
        '  Quit 10\n'
        'ENDIF\n'
    )


def stage_real_whdload(shared, file_log):
    shutil.copytree(SQRXZ, shared / 'Sqrxz')
    (shared / 'whdload.prefs').write_text(
        'NoNetwork\nNoReq\nSplashDelay=0\nConfigDelay=0\nWriteDelay=0\n'
        'CoreDumpPath=IGAMETEST:\nExecuteCleanup=Execute IGAMETEST:whdload-cleanup\n',
        encoding='ascii')
    (shared / 'whdload-cleanup').write_text(
        'C:Copy IGAMETEST:gameslist.csv IGAMETEST:before-quit.csv\n'
        'IF WARN\n  Quit 10\nENDIF\n'
        'C:Echo RETURNED >IGAMETEST:whdload-return.txt\n', encoding='ascii')
    (shared / 'launch.prefs').write_text('save_stats_on_exit=1\n', encoding='ascii')
    build_probe(shared, 'whdload-options')
    option = '' if file_log else ' NOFILELOG'
    stop_on_error = 'IF WARN\n  C:Echo FAIL >IGAMETEST:result.txt\n  Quit 10\nENDIF\n'
    return stop_on_error.join((
        'C:Version C:WHDLoad FILE >IGAMETEST:whdload-version.txt\n',
        'C:Copy IGAMETEST:whdload.prefs S:WHDLoad.prefs\n',
        'C:Copy IGAMETEST:launch.prefs ENVARC:igame.prefs\n',
        f'IGAMETEST:whdload-options{option}\n',
        '',
    ))


def verify_real_whdload(shared, saved, fixture):
    marker = shared / 'whdload-return.txt'
    if not marker.is_file() or marker.read_text().strip() != 'RETURNED':
        raise RuntimeError('WHDLoad did not run its cleanup command')
    log = shared / '.whdl_log'
    lines = log.read_text(encoding='latin-1').splitlines() if log.is_file() else []
    reads = sum('[Disk]' in line and 'disk=1' in line.split() for line in lines)
    if not any('Sqrxz.Slave' in line for line in lines) or not reads:
        raise RuntimeError('No Sqrxz disk reads in the real WHDLoad log')
    version = (shared / 'whdload-version.txt').read_text().strip()
    if not version.startswith('WHDLoad '):
        raise RuntimeError(f'Unexpected WHDLoad executable version: {version}')
    if not filecmp.cmp(fixture, shared / 'before-quit.csv', shallow=False):
        raise RuntimeError('iGame saved the play count before Quit')
    expected = saved_rows(fixture)
    expected[0][5:7] = ['1', '1']
    if saved_rows(saved) != expected:
        raise RuntimeError('Returning to iGame did not persist the expected play count')
    for name in ('Sqrxz.Slave', 'Disk.1'):
        if not filecmp.cmp(SQRXZ / name, shared / 'Sqrxz' / name, shallow=False):
            raise RuntimeError(f'Sqrxz changed its original {name}')
    print(f'PASS: {version} recorded {reads} Sqrxz disk reads, returned and kept the play count')


def stage_mui_archive(build, revision):
    if not MUI_REPO.is_dir():
        raise RuntimeError(f'MUI reference checkout not found: {MUI_REPO}; set IGAME_MUI_REFERENCE')
    try:
        archive = run('git', 'archive', revision, 'src', 'catalogs', 'make_includes',
                      'Makefile.docker', cwd=MUI_REPO, stdout=subprocess.PIPE).stdout
    except subprocess.CalledProcessError as error:
        raise RuntimeError(f'MUI revision {revision} unavailable in {MUI_REPO}; '
                           'set IGAME_MUI_REFERENCE to the old checkout with that revision') from error
    run('tar', '-xf', '-', '-C', str(build), input=archive)


def stage_mui_reference(build):
    stage_mui_archive(build, MUI_REFERENCE)
    instrument_mui_rows(build)


def instrument_mui_hidden_shortcut(build):
    source = build / 'src/iGameGUI.c'
    text = source.read_text(encoding='utf-8')
    anchor = 'STR_ID(MSG_MNMainMenuShowHidehiddenentries)'
    lines = text.splitlines(keepends=True)
    matches = [index for index, line in enumerate(lines) if anchor in line]
    if len(matches) != 1 or ', 0 ,TICK' not in lines[matches[0]]:
        raise RuntimeError('Cannot add the test-only shortcut to the MUI hidden menu')
    index = matches[0]
    lines[index] = lines[index].replace(', 0 ,TICK', ', "H" ,TICK', 1)
    source.write_text(''.join(lines), encoding='utf-8')


def instrument_mui_rows(build):
    shutil.copyfile(TESTS / 'mui-list-observer.h', build / 'src/mui-list-observer.h')
    main = build / 'src/iGameMain.c'
    source = main.read_text(encoding='utf-8')
    for anchor, replacement in (
        ('int main(int argc, char **argv)', '#include "mui-list-observer.h"\n\nint main(int argc, char **argv)'),
        ('ULONG eventId = DoMethod(app->App, MUIM_Application_Input, &signals);',
         'ULONG eventId = DoMethod(app->App, MUIM_Application_Input, &signals);\n\t\tobserveParityList();'),
    ):
        if source.count(anchor) != 1:
            raise RuntimeError('Cannot attach the MUI list observer')
        source = source.replace(anchor, replacement)
    main.write_text(source, encoding='utf-8')


def stage_previous_release(build):
    stage_mui_archive(build, PREVIOUS_RELEASE)
    main = build / 'src/iGameMain.c'
    source = main.read_text(encoding='utf-8')
    anchor = 'app_start();'
    if source.count(anchor) != 1:
        raise RuntimeError(f'Cannot invoke the preferences writer in {PREVIOUS_RELEASE}')
    main.write_text(source.replace(anchor, anchor +
        '\n\tset(app->CH_StartWithFavorites, MUIA_Selected, TRUE);\n\tsettings_save();'), encoding='utf-8')


def instrument_settings(build):
    source = build / 'src/nativeSettingsDialog.c'
    shutil.copyfile(TESTS / 'settings-input.h', source.with_name('settings-input.h'))
    text = source.read_text(encoding='utf-8')
    for anchor, replacement in (
        ('struct SettingsGadgets\n',
         '#define IGAME_SETTINGS_GEOMETRY\n#include "settings-input.h"\n\nstruct SettingsGadgets\n'),
        ('\tupdateControls(window, &gadgets);\n\tULONG signals',
         '\tupdateControls(window, &gadgets);\n'
         '\tObject *controls[] = { gadgets.filter, (Object *)settingsButtons[SETTINGS_SAVE],\n'
         '\t\t(Object *)settingsButtons[SETTINGS_USE], (Object *)settingsButtons[SETTINGS_CANCEL],\n'
         '\t\tgadgets.titles, gadgets.smartSpaces, gadgets.useData, gadgets.hideScreenshots, gadgets.shotSize,\n'
         '\t\tgadgets.hidePanel };\n'
         '\trecordSettingsGeometry(window, controls, sizeof(controls) / sizeof(controls[0]));\n\tULONG signals'),
    ):
        if text.count(anchor) != 1:
            raise RuntimeError('Cannot attach the settings geometry observer')
        text = text.replace(anchor, replacement)
    source.write_text(text, encoding='utf-8')


def instrument_title_storage(build):
    source = build / 'src/nativeListView.c'
    text = source.read_text(encoding='utf-8')
    anchor = '\treturn NATIVE_LIST_REFRESHED;'
    observer = '''	if (event == GAME_LIST_EDIT || event == GAME_LIST_RELOAD)
	{
		struct Node *row = view->rows.lh_Head;
		ULONG game = 0, title = 0;
		if (row->ln_Succ)
			GetListBrowserNodeAttrs(row, LBNA_UserData, &game, LBNA_Column, COL_TITLE,
				LBNCA_Text, &title, TAG_DONE);
		FILE *snapshot = fopen("IGAMETEST:title-storage.txt", "w");
		if (snapshot)
		{
			fprintf(snapshot, "%lx\\n%s\\n", game, title ? (const char *)title : "");
			fclose(snapshot);
		}
	}
'''
    if text.count(anchor) != 1:
        raise RuntimeError('Cannot observe the rebuilt ListBrowser node text')
    source.write_text(text.replace(anchor, observer + anchor), encoding='utf-8')


def instrument_repositories(build):
    source = build / 'src/nativeRepositories.c'
    shutil.copyfile(TESTS / 'repositories-input.h', source.with_name('repositories-input.h'))
    text = source.read_text(encoding='utf-8')
    for anchor, replacement in (
        ('static void repositoryMessage', '#define IGAME_REPOSITORY_GEOMETRY\n'
         '#include "repositories-input.h"\n\nstatic void repositoryMessage'),
        ('\t\tWait(signal);', '\t\trecordRepositoryGeometry(window, browser, remove, rows);\n\t\tWait(signal);'),
        ('\tActivateLayoutGadget((struct Gadget *)layout, window, NULL, (ULONG)field);\n\tULONG signals',
         '\trecordPathCancel(window);\n'
         '\tActivateLayoutGadget((struct Gadget *)layout, window, NULL, (ULONG)field);\n\tULONG signals'),
    ):
        if text.count(anchor) != 1:
            raise RuntimeError('Cannot attach the repository editor observer')
        text = text.replace(anchor, replacement)
    source.write_text(text, encoding='utf-8')


def instrument_skipped_rows(build):
    for name, anchor, log, value in (
        ('iGameNative', 'enum SavedListSaveResult saveResult = saveSavedList(savedList);',
         'attempts', 'saveResult == SAVED_LIST_WARN_PROTECTED || saveResult == SAVED_LIST_PROTECTED ? "P" : "W"'),
        ('iGameNative', 'static void showError(struct Window *window, const char *message)\n{',
         'warning', 'message'),
        ('savedListFile', 'static BPTR acquireUpdate(void)\n{',
         'update', '"acquire"'),
    ):
        source = build / f'src/{name}.c'
        text = source.read_text(encoding='utf-8')
        if text.count(anchor) != 1:
            raise RuntimeError(f'Cannot attach the saved-list {log} observer')
        note = (f'\n\tFILE *observation = fopen("IGAMETEST:saved-list-{log}.log", "a");'
                f'\n\tif (observation)\n\t{{\n\t\tfputs({value}, observation);'
                '\n\t\tfputc(\'\\n\', observation);\n\t\tfclose(observation);\n\t}')
        source.write_text(text.replace(anchor, anchor + note), encoding='utf-8')


def instrument_game_edit(build, workflow):
    source = build / 'src/nativeGameEdit.c'
    shutil.copyfile(TESTS / 'game-edit-input.h', source.with_name('game-edit-input.h'))
    text = source.read_text(encoding='utf-8').replace(
        'struct GameEditor\n', '#define IGAME_GAME_EDIT_GEOMETRY\n#include "game-edit-input.h"\n\nstruct GameEditor\n', 1)
    for anchor, controls in (
        ('BOOL saved = FALSE;\n\tif (openEditor(&editor, parent, window))\n\t{',
         'title, genre, favourite, hidden'),
        ('if (openEditor(&editor, parent, window) && loadTooltypes(editor.window, &tooltypes, game->path))\n\t{',
         'path, tooltypes.gadget, gameEditButtons[EDIT_BROWSE], path'),
        ('slavesList *added = NULL;\n\tif (openEditor(&editor, parent, window))\n\t{',
         'title, path, genre, genreChoice'),
    ):
        if text.count(anchor) != 1:
            raise RuntimeError('Cannot attach the game editor geometry observer')
        call = (f'\n\t\trecordGameEditGeometry(editor.window, (Object *[]){{{controls}, '
                'gameEditButtons[EDIT_SAVE], gameEditButtons[EDIT_CANCEL]}, 6);')
        if workflow == 'real-icon' and controls.startswith('path, tooltypes'):
            call += '\n\t\trecordIconTooltypes(editor.window, tooltypes.gadget);'
        if workflow == 'hidden-genres' and 'tooltypes.gadget' not in controls:
            call += '\n\t\trecordEditorGenres(editor.window, genreChoice, &choices);'
        if workflow == 'game-information' and controls == 'title, genre, favourite, hidden':
            declaration = 'Object *title, *genre, *genreChoice, *favourite, *hidden;'
            if text.count(declaration) != 1:
                raise RuntimeError('Cannot attach the information fields observer')
            text = text.replace(declaration, declaration + '\n\tObject *readOnlyFields[5];')
            for index, value in enumerate(('year', 'details.publisher', 'game->chipset', 'players', 'plays')):
                field = f'LAYOUT_AddChild, readOnlyField({value})'
                if text.count(field) != 1:
                    raise RuntimeError(f'Cannot observe the information field {value}')
                text = text.replace(field, f'LAYOUT_AddChild, readOnlyFields[{index}] = readOnlyField({value})')
            call += '\n\t\trecordGameInformation(editor.window, readOnlyFields);'
        text = text.replace(anchor, anchor + call)
    source.write_text(text, encoding='utf-8')


def instrument_preview(build, track_hidden=False):
    source = build / 'src/nativePreview.c'
    text = source.read_text(encoding='utf-8')
    record_state = r'''
static const char *previewSource;
static BOOL previewDrawn;

static void recordPreviewState(const struct NativePreview *preview, const struct Window *window)
{
	FILE *out = fopen("IGAMETEST:preview-state.txt", "w");
	if (!out)
		return;
	if (preview->area)
	{
		ULONG area = 0;
		GetAttr(SPACE_AreaBox, preview->area, &area);
		const struct IBox *box = (const struct IBox *)area;
		fprintf(out, "%s %d\nbox %d %d %d %d, picture %lu x %lu\n", previewSource, previewDrawn,
			box ? window->LeftEdge + box->Left : -1, box ? window->TopEdge + box->Top : -1,
			box ? box->Width : -1, box ? box->Height : -1,
			preview->pictureWidth, preview->pictureHeight);
	}
	else
		fputs("hidden 1\n", out);
	fclose(out);
}
'''
    for anchor, replacement in (
        ('#include <string.h>', '#include <stdio.h>\n#include <string.h>'),
        ('static struct GfxBase *GfxBase;', 'static struct GfxBase *GfxBase;\n' + record_state),
        ('width, height, 0xc0);', 'width, height, 0xc0), previewDrawn = TRUE;'),
        ('bounds.MinY, IDS_NORMAL, NULL);', 'bounds.MinY, IDS_NORMAL, NULL), previewDrawn = TRUE;'),
        ('if (AddPart(path, "igame.iff", sizeof(path)) && loadPicture(preview, window, path))\n\t\t\treturn;',
         'if (AddPart(path, "igame.iff", sizeof(path)) && loadPicture(preview, window, path))\n'
         '\t\t{\n\t\t\tpreviewSource = "image";\n\t\t\treturn;\n\t\t}'),
        ('if (preview->icon)\n\t\t\treturn;',
         'if (preview->icon)\n\t\t{\n\t\t\tpreviewSource = "icon";\n\t\t\treturn;\n\t\t}'),
        ('loadPicture(preview, window, DEFAULT_SCREENSHOT_FILE);',
         'previewSource = loadPicture(preview, window, DEFAULT_SCREENSHOT_FILE) ? "default" : "missing";'),
        ('DoGadgetMethodA((struct Gadget *)preview->area, window, NULL, (Msg)&render);',
         'previewDrawn = FALSE;\n\tDoGadgetMethodA((struct Gadget *)preview->area, window, NULL, (Msg)&render);\n'
         '\trecordPreviewState(preview, window);'),
        ('\tif (window && (removed || preview->area))\n\t\tDoMethod(windowObject, WM_RETHINK);',
         '\tif (window && (removed || preview->area))\n\t{\n\t\tpreviewDrawn = FALSE;\n'
         '\t\tDoMethod(windowObject, WM_RETHINK);\n\t}\n\tif (window)\n\t\trecordPreviewState(preview, window);'),
    ):
        if text.count(anchor) != 1:
            raise RuntimeError(f'Cannot attach the preview observer at {anchor!r}')
        text = text.replace(anchor, replacement)
    if track_hidden:
        anchor = '\tif (!placement)\n\t\treturn;'
        if text.count(anchor) != 1:
            raise RuntimeError('Cannot observe when preview settings hide the gadget')
        text = text.replace(anchor, '\tif (!placement)\n\t{\n'
            '\t\trecordPreviewState(preview, window);\n\t\treturn;\n\t}')
    source.write_text(text, encoding='utf-8')

    if not track_hidden:
        source = build / 'src/iGameNative.c'
        text = source.read_text(encoding='utf-8')
        anchor = '\tupdateNativePreview(&ui->preview, ui->window, game);'
        if text.count(anchor) != 1:
            raise RuntimeError('Cannot observe the panes after selecting a game')
        # Write the bounds before the preview observer signals that selection is complete.
        text = text.replace(anchor,
            '\tFILE *out = fopen("IGAMETEST:pane-state.txt", "w");\n'
            '\tif (out) {\n'
            '\t\tconst struct Gadget *games = (const struct Gadget *)ui->list.games;\n'
            '\t\tconst struct Gadget *genres = (const struct Gadget *)ui->list.genres;\n'
            '\t\tfprintf(out, "%d %d %d %d %d %d\\n", ui->window->Width, ui->window->MinWidth,\n'
            '\t\t\tgames->LeftEdge, games->Width, genres->LeftEdge, genres->Width);\n'
            '\t\tfclose(out);\n'
            '\t}\n' + anchor)
        source.write_text(text, encoding='utf-8')


def instrument_mui_preview(build):
    source = build / 'src/funcs.c'
    text = source.read_text(encoding='utf-8')
    anchor = '\t\t\treplaceScreenshot();'
    if text.count(anchor) != 1:
        raise RuntimeError('Cannot attach the MUI preview observer')
    trace = (
        '\n\t\t\tFILE *out = fopen("IGAMETEST:preview-state.txt", "w");\n'
        '\t\t\tif (out) {\n'
        '\t\t\t\tconst char *kind = !strcmp(screenshot_path, DEFAULT_SCREENSHOT_FILE) ? "default" :\n'
        '\t\t\t\t\tstrcasestr(screenshot_path, ".info") ? "icon" :\n'
        '\t\t\t\t\tstrstr(screenshot_path, "Preview Small/") ? "small" : "image";\n'
        '\t\t\t\tfprintf(out, "%s 1\\n", kind);\n'
        '\t\t\t\tif (!strcmp(kind, "small")) {\n'
        '\t\t\t\t\tObject *image = app->IM_GameImage_0;\n'
        '\t\t\t\t\tstruct Window *window = (struct Window *)xget(app->WI_MainWindow, MUIA_Window_Window);\n'
        '\t\t\t\t\tif (window)\n'
        '\t\t\t\t\t\tfprintf(out, "box %d %d %d %d\\n", window->LeftEdge + _mleft(image),\n'
        '\t\t\t\t\t\t\twindow->TopEdge + _mtop(image), _mwidth(image), _mheight(image));\n'
        '\t\t\t\t}\n'
        '\t\t\t\tfclose(out);\n'
        '\t\t\t}'
    )
    text = text.replace(anchor, anchor + trace)
    anchor = '\t\tget_screenshot_path(game_title, image_path);'
    if text.count(anchor) != 1:
        raise RuntimeError('Cannot trace the MUI preview path resolution')
    trace = ('\n\t\tFILE *resolution = fopen("IGAMETEST:preview-resolution.txt", "a");\n'
             '\t\tif (resolution) { fprintf(resolution, "%s -> %s\\n", game_title, image_path); fclose(resolution); }')
    source.write_text(text.replace(anchor, anchor + trace), encoding='utf-8')
    main = build / 'src/iGameMain.c'
    text = main.read_text(encoding='utf-8')
    anchor = '\tapp_start();'
    if text.count(anchor) != 1:
        raise RuntimeError('Cannot attach the MUI startup preview observer')
    trace = ('\n\tif (app->IM_GameImage_0) {\n'
             '\t\tFILE *out = fopen("IGAMETEST:preview-state.txt", "w");\n'
             '\t\tif (out) { fputs("default 1\\n", out); fclose(out); }\n\t}')
    main.write_text(text.replace(anchor, anchor + trace), encoding='utf-8')


def instrument_french_catalog(build):
    source = build / 'src/iGameNative.c'
    text = source.read_text(encoding='utf-8')
    anchor = 'OC_BuiltInLanguage, "english", TAG_DONE'
    if text.count(anchor) != 1:
        raise RuntimeError('Cannot select French in the disposable native build')
    source.write_text(text.replace(anchor, r'OC_BuiltInLanguage, "english", OC_Language, "fran\347ais", TAG_DONE'),
                      encoding='utf-8')


def stage_french_catalog(shared, build):
    target = 'build/catalogs/french/iGame.catalog'
    run(str(VBCC), str(build), 'make', '-f', 'Makefile.docker', target)
    destination = shared / 'Catalogs/français/iGame.catalog'
    destination.parent.mkdir(parents=True)
    shutil.copyfile(build / target, destination)


def stage_native_package(build, shared, archive_path=None):
    archive = f'{PACKAGE_DRAWER}.lha'
    if archive_path is None:
        run(str(VBCC), str(build), 'make', '-f', 'Makefile.docker', 'release-native')
        archive_path = build / 'build' / archive
    shutil.copyfile(archive_path, shared / archive)
    return (f'C:LhA x IGAMETEST:{archive} IGAMETEST: >IGAMETEST:unpack.log\n'
            'IF WARN\n  C:Echo FAIL >IGAMETEST:result.txt\n  Quit 10\nENDIF\n')


def stage_locale_preferences(disk, work, language):
    country_name = {'french': 'france', 'german': 'deutschland'}[language]
    country_file = work / f'{country_name}.country'
    disk_tool(disk, 'read', f'Locale/Countries/{country_file.name}', str(country_file))
    country = country_file.read_bytes()
    if country[:4] != b'FORM' or country[8:30] != b'PREFPRHD\x00\x00\x00\x06' + bytes(6) + b'CTRY':
        raise RuntimeError(f'Unexpected preference format for {country_file.name}')
    size, = struct.unpack_from('>I', country, 30)
    if size != 504 or len(country) != 34 + size:
        raise RuntimeError('Unexpected AmigaOS 3.2 CountryPrefs size')
    # LocalePrefs from the NDK. Use the stock CountryPrefs chunk.
    settings = struct.pack('>16x32s300siI', country_name.encode('ascii'),
                           PACKAGE_CATALOGS[language].encode('latin-1'), 0, 0) + country[34:]
    payload = country[8:26] + struct.pack('>4sI', b'LCLE', len(settings)) + settings
    preferences = work / 'locale.prefs'
    preferences.write_bytes(struct.pack('>4sI', b'FORM', len(payload)) + payload)
    disk_tool(disk, 'write', str(preferences), 'Prefs/Env-Archive/Sys/locale.prefs')


def stage_real_repositories(shared):
    collection = BASE / 'whdload-fixtures/games-200'
    archive_drawers = sorted(collection.iterdir())
    if len(archive_drawers) != 200 or any(not drawer.is_dir() for drawer in archive_drawers):
        raise RuntimeError('The real scan comparison needs the 200 extracted WHDLoad drawers')
    repositories = tuple(f'IGAMETEST:{name}' for name in REAL_REPOSITORIES)
    expected = []
    for repository, selected, excluded in zip(repositories, (archive_drawers[:100], archive_drawers[100:]),
                                              (archive_drawers[100:], archive_drawers[:100])):
        destination = shared / repository.split(':')[1]
        copy = subprocess.run(
            ['robocopy.exe', windows_path(collection), windows_path(destination),
             '/E', '/MT:8', '/R:1', '/W:1', '/NFL', '/NDL', '/NJH', '/NJS',
             '/XD', *(path.name for path in excluded)], capture_output=True, text=True)
        if copy.returncode >= 8:
            raise RuntimeError(copy.stdout + copy.stderr)
        if {path.name for path in destination.iterdir()} != {path.name for path in selected}:
            raise RuntimeError(f'Copied the wrong archive drawers to {repository}')
        for source in selected:
            for path in source.rglob('*'):
                relative = path.relative_to(source)
                if (path.suffix.casefold() == '.slave' and path.is_file() and
                        all(part.casefold() != 'data' for part in relative.parts[:-1])):
                    expected.append(f'{repository}/{source.name}/{relative.as_posix()}')
    if len(expected) != 203:
        raise RuntimeError(f'Expected 203 real slave files from the pinned collection, found {len(expected)}')
    (shared / 'repos.prefs').write_text('\n'.join(repositories) + '\n', encoding='ascii')
    (shared / 'expected-slaves.txt').write_text('\n'.join(sorted(expected)) + '\n', encoding='latin-1')


def solid_ilbm(width, height):
    """Return an uncompressed, single-plane black ILBM for a pixel assertion."""
    header = struct.pack('>HHhhBBBBHBBhh', width, height, 0, 0, 1, 0, 0, 0, 0, 1, 1, width, height)
    palette = bytes((255, 255, 255, 0, 0, 0))
    body = b'\xff' * (2 * ((width + 15) // 16) * height)
    form = b'ILBM' + b''.join(tag + struct.pack('>I', len(data)) + data
                             for tag, data in ((b'BMHD', header), (b'CMAP', palette), (b'BODY', body)))
    return b'FORM' + struct.pack('>I', len(form)) + form


def app_input_commands(input_mode, capture, app_script='IGAMETEST:run-native-app',
                       probe_log='>IGAMETEST:probe.log'):
    return (f'C:Run >NIL: Execute {app_script}\n' + capture +
            f'IGAMETEST:{input_mode} {probe_log}\n')


def core_suite_commands(capture):
    commands = []
    stop_on_error = 'IF WARN\n  C:Echo FAIL >IGAMETEST:result.txt\n  Quit 10\nENDIF\n'
    for check in CORE_CHECKS:
        input_mode = 'native-input' if check == 'window' else f'native-input {check}'
        commands.append(
            f'C:Echo "Core check {check}" >>IGAMETEST:probe.log\n' +
            app_input_commands(input_mode, capture if check == 'window' else '',
                               probe_log='>>IGAMETEST:probe.log') + stop_on_error +
            'C:Wait 1\n'
            f'C:Rename IGAMETEST:app-result.txt IGAMETEST:{check}-app-result.txt\n' +
            stop_on_error)
    return ''.join(commands)


def stage_row_preferences(path, name):
    path.write_text('save_stats_on_exit=0\nhide_screenshots=1\n'
                    f'filter_use_enter={int(name != "live-search")}\n', encoding='ascii')


def stage_search_suite(shared, args, capture):
    commands = []
    for index, check in enumerate(SEARCH_CHECKS):
        directory = shared / check
        directory.mkdir()
        original = directory / 'original.csv'
        shutil.copyfile(args.fixture, original)
        stage_row_preferences(directory / 'parity.prefs', check)
        stage_app_script(shared, args.fault if index == 0 else None, case=check)

        output = f'IGAMETEST:{check}/'
        fail_case = (f'C:Echo FAIL >{output}result.txt\n'
                     'C:Echo FAIL >IGAMETEST:result.txt\n'
                     'Quit 10\n')
        stop_on_error = 'IF WARN\n' + fail_case + 'ENDIF\n'
        move_rows = ''.join(
            f'IF EXISTS IGAMETEST:{name}\n'
            f'C:Rename IGAMETEST:{name} {output}{name}\n' + stop_on_error +
            'ENDIF\n' for name in ('parity-rows.tsv', 'parity-window.txt'))
        # The app wrapper publishes its exit marker after closing the log and saved list.
        commands.append(
            f'C:Echo RUNNING >{output}result.txt\n'
            f'C:Copy {output}original.csv IGAMETEST:gameslist.csv\n' + stop_on_error +
            f'C:Copy {output}parity.prefs ENVARC:igame.prefs\n' + stop_on_error +
            app_input_commands(f'native-input native-{check}', capture if index == 0 else '',
                               output + 'run-native-app', f'>{output}probe.log') +
            'IF WARN\n'
            f'  C:Echo FAIL >{output}probe-result.txt\n'
            f'  Skip collect{index}\n'
            'ENDIF\n'
            f'C:Echo PASS >{output}probe-result.txt\n'
            f'Lab wait{index}\n'
            f'IF NOT EXISTS {output}app-result.txt\n'
            '  C:Wait 1\n'
            f'  Skip wait{index} BACK\n'
            'ENDIF\n'
            f'Lab collect{index}\n' + move_rows +
            f'C:Copy IGAMETEST:gameslist.csv {output}gameslist.csv\n' + stop_on_error +
            f'IF NOT EXISTS {output}app-result.txt\n' + fail_case + 'ENDIF\n'
            f'C:Echo PASS >{output}result.txt\n' + stop_on_error)
    return ''.join(commands)


def stage_build(build, shared, plan):
    args, source = plan.options, plan.build
    if source.archive:
        return stage_native_package(build, shared, source.archive)
    # Build from a fresh copy so cached objects and generated catalogs stay local to the run.
    build.mkdir()
    if args.previous_release and args.mui:
        stage_previous_release(build)
    elif args.compare and args.mui:
        stage_mui_reference(build)
        if args.compare == 'hidden-view':
            instrument_mui_hidden_shortcut(build)
    elif args.mui:
        stage_mui_archive(build, source.revision)
        if args.workflow == 'edit-reopen':
            instrument_mui_rows(build)
    else:
        for name in ('src', 'assets'):
            shutil.copytree(ROOT / name, build / name,
                            ignore=shutil.ignore_patterns('*.o', 'iGame_strings.h', '*.catalog'))
        shutil.copyfile(ROOT / 'Makefile.docker', build / 'Makefile.docker')
        (build / 'scripts').mkdir()
        shutil.copyfile(ROOT / 'scripts/check-po-order.py', build / 'scripts/check-po-order.py')
    if args.workflow in ('settings', 'title-settings'):
        instrument_settings(build)
    if args.workflow == 'repositories':
        instrument_repositories(build)
    if args.workflow in ('game-edit', 'game-information', 'real-icon', 'title-storage', 'skipped-rows', 'hidden-genres'):
        instrument_game_edit(build, args.workflow)
    if args.workflow == 'skipped-rows':
        instrument_skipped_rows(build)
    if args.workflow == 'title-storage':
        instrument_title_storage(build)
    if args.workflow in ('preview', 'title-settings'):
        if args.mui:
            instrument_mui_preview(build)
        else:
            instrument_preview(build, args.workflow == 'title-settings')
    if args.packaged and args.native:
        shutil.copyfile(ROOT / 'scripts/package-release.sh', build / 'scripts/package-release.sh')
        shutil.copyfile(ROOT / 'LICENSE', build / 'LICENSE')
    if args.workflow == 'locale' and not args.packaged:
        instrument_french_catalog(build)
    (shared / 'source.sha256').write_text(source_fingerprint(build) + '\n', encoding='ascii')
    if args.workflow == 'locale' and not args.packaged:
        stage_french_catalog(shared, build)
    if args.packaged and args.native:
        return stage_native_package(build, shared)
    run(str(VBCC), str(build), 'make', '-f', 'Makefile.docker', source.target)
    shutil.copyfile(build / source.binary, shared / 'iGame')
    return ''


def source_fingerprint(build):
    digest = hashlib.sha256()
    for path in sorted(build.rglob('*')):
        if path.is_file():
            digest.update(os.fsencode(path.relative_to(build)))
            digest.update(b'\0')
            digest.update(hashlib.sha256(path.read_bytes()).digest())
    return digest.hexdigest()


def stage_test(shared, plan):
    args = plan.options
    if plan.verification != 'probe':
        packaged = args.packaged and args.native
        legacy_import = args.workflow == 'legacy-import'
        extract = stage_build(shared.parent / 'build', shared, plan)
        setup = ''
        if args.launch:
            setup = stage_launch(shared, args.launch, args.save_stats_on_exit, packaged)
        elif args.compare == 'real-repositories':
            (shared / 'gameslist.csv').touch()
            stage_real_repositories(shared)
        elif args.workflow in ('title-settings', 'title-storage'):
            (shared / 'gameslist.csv').touch()
        elif args.previous_release and args.mui:
            stage_previous_release_input(shared / 'gameslist.csv', args.fixture or FIXTURE)
        elif (not packaged or args.previous_release or legacy_import) and plan.verification != 'search-suite':
            shutil.copyfile(args.fixture or FIXTURE, shared / 'gameslist.csv')
        saved = shared / 'gameslist.csv'
        if saved.exists():
            fingerprint = hashlib.sha256(saved.read_bytes()).hexdigest()
            print(f'Staged gameslist.csv SHA-256: {fingerprint}', flush=True)
        if args.compare or plan.name in PARITY_STEPS:
            (shared / 'fixture.sha256').write_text(f'{fingerprint}\n', encoding='ascii')
            if plan.name == 'genre':
                genres = args.fixture.with_name('genres') if args.compare else TESTS / 'fixtures/genre-names.txt'
                shutil.copyfile(genres, shared / 'genres')
            stage_row_preferences(shared / 'parity.prefs', plan.name)
            setup = 'C:Copy IGAMETEST:parity.prefs ENVARC:igame.prefs\n'
        if args.scan or args.mui_scan or plan.name == 'chipset':
            game = shared / SCAN_DRAWER / 'Fixture Game'
            game.mkdir(parents=True)
            (game / 'Space Test.slave').touch()
            if not args.previous_release:
                (game / 'Space Test.slave.info').touch()
            metadata = ('title=OCS Pilot\nchipset=CDTV\n' if plan.name == 'chipset'
                        else 'title=Repository Fixture\n')
            (game / 'igame.data').write_text(metadata, encoding='ascii')
            # A scan of the requester's default drawer would register this extra title.
            (shared / 'Wrong Scope.slave').touch()
        if args.previous_release or legacy_import:
            setup = 'C:Delete ENVARC:igame.prefs QUIET\n' + setup
            if args.native:
                files = LEGACY_FILES[1:] if packaged or legacy_import else ('igame.prefs',)
                for name in files:
                    shutil.copyfile(args.fixture.with_name(name), shared / name)
            elif args.packaged:
                (shared / 'genres').write_text('Upgrade fixture genre\n', encoding='ascii')
        if args.mui_scan or (args.mui and args.compare == 'chipset'):
            (shared / 'repos.prefs').write_text(f'IGAMETEST:{SCAN_DRAWER}\n', encoding='ascii')
        if args.workflow == 'settings':
            (shared / 'settings.prefs').write_text('filter_use_enter=1\n', encoding='ascii')
            setup = 'C:Copy IGAMETEST:settings.prefs ENVARC:igame.prefs\n'
        if args.workflow == 'title-settings':
            drawer = shared / 'TitleFixture/FastLane'
            drawer.mkdir(parents=True)
            header = bytearray(72)
            header[36:44] = b'WHDLOADS'
            struct.pack_into('>H', header, 44, 10)
            struct.pack_into('>H', header, 68, 40)
            (drawer / 'Game.slave').write_bytes(header + b'Slave Header Title\0')
            (drawer / 'igame.data').write_text('title=Metadata Title\n', encoding='ascii')
            (shared / 'repos.prefs').write_text('IGAMETEST:TitleFixture\n', encoding='ascii')
            (shared / 'settings.prefs').write_text('hide_screenshots=1\n', encoding='ascii')
            (shared / 'igame.iff').write_bytes(solid_ilbm(160, 320))
            setup = 'C:Copy IGAMETEST:settings.prefs ENVARC:igame.prefs\n'
        if args.workflow == 'repositories':
            (shared / 'repos.prefs').write_text('BENCH:Games\nBENCH:Empty\nBENCH:Games\n', encoding='ascii')
            for name, title in (('Added', 'Added Repository Game'), ('Bench/Games', 'Existing Repository Game')):
                drawer = shared / name
                drawer.mkdir(parents=True)
                (drawer / 'Run.slave').touch()
                (drawer / 'igame.data').write_text(f'title={title}\n', encoding='ascii')
            (shared / 'Bench/Empty').mkdir()
            (shared / 'Typed').mkdir()
            (shared / 'repository.prefs').write_text(
                'use_igame.data_title=1\nhide_screenshots=1\n', encoding='ascii')
            setup = ('C:Assign BENCH: IGAMETEST:Bench\n'
                     'C:Assign RTEST: IGAMETEST:Typed\n'
                     'C:Copy IGAMETEST:repository.prefs ENVARC:igame.prefs\nC:CD IGAMETEST:\n')
        if args.workflow in ('scan-repositories', 'title-storage'):
            for drawer, title in SAVED_REPO_GAMES:
                repository = shared / drawer
                repository.mkdir()
                (repository / 'Game.slave').touch()
                (repository / 'igame.data').write_text(f'title={title}\n', encoding='ascii')
            (shared / 'repos.prefs').write_text(
                'IGAMETEST:First Repository\nIGAMETEST:Missing Repository\nIGAMETEST:Second Repository\n',
                encoding='ascii')
            if args.workflow == 'title-storage':
                (shared / 'title-storage.prefs').write_text(
                    'use_igame.data_title=1\nhide_screenshots=1\nsave_stats_on_exit=0\n', encoding='ascii')
                setup = 'C:Copy IGAMETEST:title-storage.prefs ENVARC:igame.prefs\n'
        if args.workflow in ('game-edit', 'skipped-rows'):
            edits = shared / 'edits'
            edits.mkdir()
            for slave in ('focus.slave', 'old.slave', 'new.slave'):
                (edits / slave).touch()
            (edits / 'igame.data').write_text('by=Fixture Publisher\n', encoding='ascii')
            build_probe(shared, 'game-edit-fixture')
            shutil.copyfile(shared / 'game-edit-fixture', edits / 'extra')
            setup = ('IGAMETEST:game-edit-fixture SETUP >IGAMETEST:game-edit-setup.log\n'
                     'IF WARN\n  C:Echo FAIL >IGAMETEST:result.txt\n  Quit 10\nENDIF\n')
        if args.workflow == 'skipped-rows':
            repository = shared / 'Protected Scan'
            repository.mkdir()
            (repository / 'Game.slave').touch()
            (repository / 'igame.data').write_text('title=scanned fixture\n', encoding='ascii')
            (shared / 'repos.prefs').write_text('IGAMETEST:Protected Scan\n', encoding='ascii')
            (shared / 'skipped-rows.prefs').write_text(
                'use_igame.data_title=1\nhide_screenshots=1\n'
                f'save_stats_on_exit={int(args.save_stats_on_exit)}\n', encoding='ascii')
            build_probe(shared, 'joystick-fixture')
            shutil.copyfile(shared / 'joystick-fixture', edits / 'extra')
            shutil.copyfile(ROOT / 'assets/iGame.info', edits / 'extra.info')
            setup += 'C:Copy IGAMETEST:skipped-rows.prefs ENVARC:igame.prefs\n'
        if args.workflow == 'game-information':
            edits = shared / 'edits'
            edits.mkdir()
            (edits / 'focus.slave').touch()
            (edits / 'igame.data').write_text(
                'by=Fixture Publisher\nlemon=101\nhol=202\npouet=303\n', encoding='ascii')
            build_probe(shared, 'openurl-fixture')
            setup = ('IGAMETEST:openurl-fixture SETUP\n'
                     'IF WARN\n  C:Echo FAIL >IGAMETEST:result.txt\n  Quit 10\nENDIF\n')
        if args.workflow == 'hidden-genres':
            shutil.copyfile(TESTS / 'fixtures/genre-names.txt', shared / 'genres')
            edits = shared / 'edits'
            edits.mkdir()
            (edits / 'focus.slave').touch()
            (edits / 'old.slave').touch()
            repository = shared / 'Hidden Scan'
            repository.mkdir()
            (repository / 'Game.slave').touch()
            (repository / 'igame.data').write_text('title=scanned fixture\ngenre=Scanned Genre\n', encoding='ascii')
            (shared / 'repos.prefs').write_text('IGAMETEST:Hidden Scan\n', encoding='ascii')
            (shared / 'hidden-genres.prefs').write_text(
                'hide_side_panel=1\nhide_screenshots=1\nuse_igame.data_title=1\n', encoding='ascii')
            setup = 'C:Copy IGAMETEST:hidden-genres.prefs ENVARC:igame.prefs\n'
        if args.workflow == 'desktop':
            (shared / 'edits').mkdir()
        if args.workflow == 'real-icon':
            (shared / 'Sqrxz').mkdir()
            for file in ('Sqrxz.Slave', 'Sqrxz.info'):
                shutil.copyfile(SQRXZ / file, shared / 'Sqrxz' / file)
        if args.workflow == 'real-whdload':
            setup = stage_real_whdload(shared, args.fault != 'whdload-no-filelog')
        if args.workflow == 'preview':
            for kind, filename in (('Image', 'image.slave'), ('Icon', 'icon.slave'), ('Plain', 'plain'),
                                   ('Small', 'small.slave')):
                drawer = shared / f'Preview {kind}'
                drawer.mkdir()
                (drawer / filename).touch()
            files = ROOT / 'assets'
            (shared / 'igame.iff').write_bytes(solid_ilbm(160, 128))
            (shared / 'Preview Image/igame.iff').write_bytes(solid_ilbm(160, 96))
            (shared / 'preview-replacement.iff').write_bytes(solid_ilbm(80, 64))
            (shared / 'Preview Small/igame.iff').write_bytes(solid_ilbm(16, 24))
            shutil.copyfile(files / 'iGame.info', shared / 'Preview Icon/icon.info')
            (shared / 'preview.prefs').write_text(
                'hide_screenshots=0\nscreenshot_width=80\nscreenshot_height=64\n'
                'save_stats_on_exit=0\nno_guigfx=0\n', encoding='ascii')
            setup = 'C:Copy IGAMETEST:preview.prefs ENVARC:igame.prefs\n'
        if args.workflow in ('joystick', 'joystick-autosense'):
            build_probe(shared, 'joystick-fixture')
            shutil.copyfile(shared / 'joystick-fixture', shared / 'Joystick Game')
            shutil.copyfile(ROOT / 'assets/iGame.info', shared / 'Joystick Game.info')
        if args.recover_save:
            stage_interrupted_save(shared, args.recover_save)
        if packaged:
            build_probe(shared, 'package-probe')
            language = {'locale': ' FRENCH', 'locale-de': ' GERMAN'}.get(args.workflow, '')
            install_data = ''.join(
                f'C:Copy IGAMETEST:{name} IGAMETEST:{PACKAGE_DRAWER}/{name}\n'
                for name in LEGACY_FILES if (shared / name).is_file())
            setup = (f'IGAMETEST:package-probe{language} >IGAMETEST:package.log\n'
                     'IF WARN\n  C:Echo FAIL >IGAMETEST:result.txt\n  Quit 10\nENDIF\n' +
                     extract + install_data +
                     f'C:Assign IGAMEAPP: IGAMETEST:{PACKAGE_DRAWER}\n' + setup)
        elif args.launch:
            setup = 'C:Assign IGAMEAPP: IGAMETEST:\n' + setup
        capture = ''
        if args.capture:
            build_probe(shared, 'snapshot-frame')
            capture = ('IGAMETEST:snapshot-frame >IGAMETEST:capture.log\n'
                       'IF WARN\n  C:Echo FAIL >IGAMETEST:result.txt\n  Quit 10\nENDIF\n')
        driver, *parameters = plan.driver
        build_probe(shared, driver)
        desktop_start = packaged and args.workbench_start and not args.launch
        if plan.verification == 'search-suite':
            command = setup + stage_search_suite(shared, args, capture)
        else:
            stage_app_script(shared, args.fault, args.workbench_start, packaged, desktop_start)
            if plan.verification == 'core-suite':
                command = setup + core_suite_commands(capture)
            else:
                command = setup + app_input_commands(' '.join((driver, *parameters)), capture)
        if args.workflow in ('game-edit', 'skipped-rows'):
            command += ('IF WARN\n  C:Echo FAIL >IGAMETEST:result.txt\n  Quit 10\nENDIF\n'
                        'IGAMETEST:game-edit-fixture VERIFY >>IGAMETEST:probe.log\n')
        if args.workflow == 'repositories':
            command += ('IF WARN\n  C:Echo FAIL >IGAMETEST:result.txt\n  Quit 10\nENDIF\n'
                        'C:Wait 1\n'
                        'C:Rename IGAMETEST:app-result.txt IGAMETEST:first-app-result.txt\n'
                        'C:Run >NIL: Execute IGAMETEST:run-native-app\n'
                        'IGAMETEST:native-input repositories-restart >>IGAMETEST:probe.log\n')
        if args.workflow == 'title-settings':
            command += ('IF WARN\n  C:Echo FAIL >IGAMETEST:result.txt\n  Quit 10\nENDIF\n'
                        'C:Wait 1\n'
                        'C:Rename IGAMETEST:app-result.txt IGAMETEST:first-app-result.txt\n'
                        'C:Delete IGAMETEST:preview-state.txt QUIET\n'
                        'C:Run >NIL: Execute IGAMETEST:run-native-app\n'
                        'IGAMETEST:native-input title-settings-restart >>IGAMETEST:probe.log\n')
    else:
        driver, = plan.driver
        build_probe(shared, driver)
        command = f'IGAMETEST:{driver} >IGAMETEST:probe.log\n'

    (shared / 'run').write_text(
        'FailAt 21\n'
        'C:Version >IGAMETEST:version.txt\n'
        + command +
        'IF WARN\n'
        '  C:Echo FAIL >IGAMETEST:result.txt\n'
        'ELSE\n'
        '  C:Echo PASS >IGAMETEST:result.txt\n'
        'ENDIF\n', encoding='ascii')


def read_parity_rows(shared):
    rows = {}
    for line in (shared / 'parity-rows.tsv').read_text(encoding='latin-1').splitlines():
        try:
            stage, genre, chipset, count, *titles = line.split('\t')
            if int(count) != len(titles):
                raise ValueError('row count')
            # MUI samples during input dispatch. The last sample is the settled state.
            rows[stage] = (int(genre), int(chipset), titles)
        except ValueError as exc:
            raise RuntimeError(f'Invalid parity trace in {shared}: {line!r}') from exc
    return rows


def verify_row_steps(steps, rows, frontend, expected_label='expected'):
    for stage, (genre, chipset, titles) in steps.items():
        if stage not in rows:
            raise RuntimeError(f'{stage}: {frontend} did not record a row list')
        actual_genre, actual_chipset, actual_titles = rows[stage]
        if (actual_genre, actual_chipset) != (genre, chipset):
            raise RuntimeError(f'{stage}: expected (genre, chipset) {(genre, chipset)}, '
                               f'{frontend} recorded {(actual_genre, actual_chipset)}')
        for row, (expected, observed) in enumerate(zip_longest(titles, actual_titles), 1):
            if expected != observed:
                raise RuntimeError(f'{stage}, row {row}: {expected_label} {expected!r}, {frontend} {observed!r}')


def verify_native_rows(shared, name):
    steps = PARITY_STEPS[name]
    verify_row_steps(steps, read_parity_rows(shared), 'ReAction')
    print(f'PASS: ReAction matched all {len(steps)} {name} states')


def read_guest_status(path):
    return path.read_text(errors='replace').strip() if path.is_file() else ''


def verify_search_suite(shared, completed):
    failures = []
    for name in SEARCH_CHECKS:
        case = shared / name
        error = None
        status = read_guest_status(case / 'result.txt')
        outcome = 'SKIP'
        if status or completed:
            try:
                probe_status = read_guest_status(case / 'probe-result.txt')
                if probe_status == 'FAIL':
                    raise RuntimeError('Amiga guest input failed')
                if status != 'PASS' or probe_status != 'PASS':
                    raise RuntimeError('Amiga guest did not complete the case')
                if read_guest_status(case / 'app-result.txt') != 'PASS':
                    raise RuntimeError('iGame launch command returned a failure status')
                verify_unchanged_saved_list(case / 'original.csv', case / 'gameslist.csv')
                verify_native_rows(case, name)
                outcome = 'PASS'
            except (OSError, RuntimeError) as exc:
                outcome = 'FAIL'
                error = str(exc)
                failures.append(f'{name}: {error}')
        (case / 'result.json').write_text(
            json.dumps({'outcome': outcome, 'error': error}) + '\n', encoding='utf-8')

    if failures:
        raise RuntimeError('\n'.join(failures))


def run_parity_pair(plans, pair, members):
    scenario = plans[0].name
    steps = PARITY_STEPS[scenario]
    fixture = pair / 'gameslist.csv'
    shutil.copyfile(plans[0].options.fixture, fixture)
    if scenario == 'genre':
        shutil.copyfile(TESTS / 'fixtures/genre-names.txt', pair / 'genres')
    print(f'Paired comparison: {pair}', flush=True)
    mui, native = run_plans(tuple(plan.with_fixture(fixture) for plan in plans), members)
    fixture = (mui / 'fixture.sha256').read_text(encoding='ascii').strip()
    version = (mui / 'version.txt').read_text(encoding='ascii').strip()
    summary = [
        f'MUI reference: {MUI_REFERENCE} ({mui})',
        f'ReAction: {native}',
        f'Guest: {version}',
        f'Staged gameslist.csv SHA-256: {fixture}',
    ]
    try:
        if fixture != (native / 'fixture.sha256').read_text(encoding='ascii').strip():
            raise RuntimeError('The frontends loaded different saved lists')
        if version != (native / 'version.txt').read_text(encoding='ascii').strip():
            raise RuntimeError('The frontends ran on different guest versions')
        mui_size = (mui / 'parity-window.txt').read_text(encoding='ascii').split()
        native_size = (native / 'parity-window.txt').read_text(encoding='ascii').split()
        if any(len(size) != 2 or any(not part.isdigit() or int(part) == 0 for part in size)
               for size in (mui_size, native_size)):
            raise RuntimeError('A frontend did not record valid window dimensions')
        tools = mui / 'guest-tools.txt'
        standalone_mui = tools.is_file() and any(
            line.split(' ', 1)[0] == MUI_TOOL
            for line in tools.read_text(encoding='ascii').splitlines())
        if mui_size != native_size and not standalone_mui:
            raise RuntimeError(f'Opening window sizes differ: MUI {"x".join(mui_size)}, '
                               f'ReAction {"x".join(native_size)}')
        summary.append(f'Opening windows measured {"x".join(mui_size)} for MUI and '
                       f'{"x".join(native_size)} for ReAction')
        if standalone_mui:
            summary.append('MUI used the standalone fixture defaults.')
        if scenario == 'genre' and not filecmp.cmp(mui / 'genres', native / 'genres', shallow=False):
            raise RuntimeError('The frontends loaded different genre names')
        mui_rows = read_parity_rows(mui)
        verify_row_steps(steps, mui_rows, 'MUI')
        verify_row_steps(steps, read_parity_rows(native), 'ReAction', expected_label='MUI')
        summary.append(f'PASS: MUI and ReAction matched all {len(steps)} {scenario} states')
        summary.extend(f'{stage}: {", ".join(mui_rows[stage][2]) or "(empty)"}' for stage in steps)
    except (OSError, RuntimeError) as exc:
        summary.append(f'ERROR: {exc}')
        raise
    finally:
        (pair / 'comparison.txt').write_text('\n'.join(summary) + '\n', encoding='utf-8')
        print('\n'.join(summary), flush=True)


def parse_options(argv):
    parser = argparse.ArgumentParser(description=__doc__,
                                     epilog='Use "smoke.py prune --help" to clean up past runs.')
    frontend = parser.add_mutually_exclusive_group()
    frontend.add_argument('--native', action='store_true', help='run iGame through its ReAction UI')
    frontend.add_argument('--mui-scan', action='store_true', help='scan with the existing MUI 68k target')
    frontend.add_argument('--mui-launch', choices=LAUNCH_TARGETS, help='launch a fixture with MUI 68k')
    frontend.add_argument('--compare', choices=(*PARITY_STEPS, 'preview', 'real-repositories'),
                          help='compare MUI and ReAction in separate guests')
    frontend.add_argument('--previous-release', action='store_true',
                          help='read data generated by the archived MUI release')
    scenario = parser.add_mutually_exclusive_group()
    scenario.add_argument('--launch', choices=LAUNCH_TARGETS, help='launch a fixture with native iGame')
    parser.add_argument('--reference-launch', action='store_true',
                        help='expect the original MUI failure-reporting behavior')
    parser.add_argument('--save-stats-on-exit', action='store_true',
                        help='check deferred saving instead of saving before launch')
    parser.add_argument('--workbench-start', action='store_true',
                        help='start iGame from its Workbench tool icon')
    parser.add_argument('--check-mui-reopen', action='store_true',
                        help='also reopen the edited games list in MUI after the native game-edit workflow')
    parser.add_argument('--fixture', type=Path, help='override the native gameslist.csv fixture')
    parser.add_argument('--packaged', action='store_true',
                        help='install the native archive in a disposable guest with MUI disabled')
    parser.add_argument('--archive', type=Path, help='test an existing native release archive')
    parser.add_argument('--base-32', type=Path,
                        help='directory containing baseline.hdf and baseline.uae for stock AmigaOS 3.2')
    parser.add_argument('--capture', action='store_true', help='save the iGame window image in the run directory')
    parser.add_argument('--keep-artifacts', action='store_true',
                        help='keep the disposable disk, build, and staged repository copies')
    scenario.add_argument('--close-gadget', action='store_true', help='exit iGame via its close gadget')
    scenario.add_argument('--scan', action='store_true', help='scan a synthetic repository through ASL')
    scenario.add_argument('--sort', action='store_true', help='verify header sorting against the MUI reference')
    scenario.add_argument('--favourites', action='store_true', help='verify Favourites with search and sorting')
    scenario.add_argument('--play-history', action='store_true', help='verify Last, Most and Never Played')
    scenario.add_argument('--hidden', action='store_true', help='verify the native hidden-only menu')
    scenario.add_argument('--workflow', choices=('core-suite', 'search-suite', 'settings', 'title-settings',
                                                 'repositories', 'keyboard',
                                                 'game-edit', 'skipped-rows', 'hidden-genres', 'preview',
                                                 'joystick', 'joystick-autosense', 'locale', 'locale-de',
                                                 'scan-repositories', 'title-storage', 'desktop',
                                                 'game-information', 'legacy-import',
                                                 'real-icon', 'real-whdload', *ROW_FIXTURES),
                          help='verify a native editing or input workflow')
    parser.add_argument('--fault', choices=('app-exit', 'changed-fixture', 'whdload-no-filelog'),
                        help='deliberately trip a native smoke test assertion')
    parser.add_argument('--recover-save', choices=['drawer', 'staged', 'backup', 'promoted'],
                        help='stage an interrupted save before a scan')
    args = parser.parse_args(argv)
    if args.archive and not (args.packaged and (args.native or args.previous_release)):
        parser.error('--archive requires --packaged with --native or --previous-release')
    if args.archive and not args.archive.is_file():
        parser.error('--archive must name an existing file')
    if args.capture and not (args.native or args.compare or args.previous_release or args.mui_scan or args.mui_launch):
        parser.error('--capture needs an iGame scenario')
    if args.packaged and (not (args.native or args.previous_release) or
                          any((args.fixture, args.fault, args.close_gadget, args.scan, args.sort,
                               args.favourites, args.play_history, args.hidden)) or
                          args.workflow not in (None, 'locale', 'locale-de', 'legacy-import')):
        parser.error('--packaged supports native startup, launch, locale, legacy import and previous-release upgrade')
    if args.workflow == 'locale-de' and not args.packaged:
        parser.error('--workflow locale-de requires --packaged')
    package_startup = args.native and args.packaged and not (args.launch or args.workflow)
    if args.base_32 and not package_startup:
        parser.error('--base-32 requires --native --packaged without a launch or workflow option')
    if args.fault == 'whdload-no-filelog' and args.workflow != 'real-whdload':
        parser.error('--fault whdload-no-filelog requires --workflow real-whdload')
    if args.workflow == 'real-whdload' and args.fault not in (None, 'whdload-no-filelog'):
        parser.error('--workflow real-whdload supports only the whdload-no-filelog fault')
    if args.compare and (args.reference_launch or args.save_stats_on_exit or args.workbench_start or
                         args.recover_save):
        parser.error('--compare uses its own guest setup')
    if not args.native and (args.fixture or args.fault or args.close_gadget or args.scan or
                            args.launch or args.sort or args.favourites or args.play_history or args.hidden or
                            args.workflow):
        parser.error('native scenarios and fixture or fault overrides require --native')
    if args.check_mui_reopen and args.workflow != 'game-edit':
        parser.error('--check-mui-reopen requires --native --workflow game-edit')
    if (args.launch or args.sort or args.favourites or args.play_history) and (args.fixture or args.fault):
        parser.error('--launch, --sort, --favourites and --play-history use their own fixtures')
    if args.fixture and (args.workflow in ROW_FIXTURES or args.workflow in ('legacy-import', 'search-suite')):
        parser.error(f'--workflow {args.workflow} uses its own fixture')
    if args.recover_save and not (args.scan or args.mui_scan):
        parser.error('--recover-save requires --scan or --mui-scan')
    args.mui = args.mui_scan or args.mui_launch is not None
    args.launch = args.launch or args.mui_launch
    if args.reference_launch and not args.mui_launch:
        parser.error('--reference-launch requires --mui-launch')
    if args.save_stats_on_exit and not (args.launch or args.workflow == 'skipped-rows'):
        parser.error('--save-stats-on-exit requires a launch scenario')
    if args.workbench_start and not (args.launch or package_startup):
        parser.error('--workbench-start requires a launch scenario or --native --packaged startup')
    args.baseline = args.base_32 or BASE
    return args


def main():
    if sys.argv[1:2] == ['prune']:
        prune_runs(sys.argv[2:])
        return
    args = parse_options(sys.argv[1:])
    plans = plan_scenarios(args)
    for path in (XDFTOOL, args.baseline / 'baseline.hdf', args.baseline / 'baseline.uae'):
        if not path.is_file():
            raise RuntimeError(f'Missing prerequisite: {path}; see CONTRIBUTING.md#winuae-tests')
    check_guest_tools(plans, args.baseline / 'baseline.hdf')
    with runner_lock():
        remove_old_runs((args.fixture, args.baseline, args.archive))
        run_scenarios(args, plans)


def run_plans(plans, members=None):
    outputs = []
    for plan in plans:
        if plan.fixture_from is not None:
            plan = plan.with_fixture(outputs[plan.fixture_from] / 'gameslist.csv')
        outputs.append(run_guest(plan, members))
    return outputs


def run_scenarios(args, plans):
    if len(plans) == 1:
        run_plans(plans)
        return
    name = args.compare or ('previous-release' if args.previous_release else args.workflow)
    prefix = 'parity' if args.compare else 'scenario'
    work = Path(tempfile.mkdtemp(prefix=f'{prefix}-{name}-', dir=BASE))
    members = []
    failure = None
    try:
        run_group(args, plans, work, members)
    except BaseException as exc:
        failure = exc
        raise
    finally:
        write_run_result(work, {
            'kind': 'scenario',
            'scenario': name,
            'members': members,
            'reference_revision': next((plan.reference_revision for plan in plans
                                        if plan.reference_revision), None),
        }, failure)


def run_group(args, plans, work, members):
    if args.compare == 'real-repositories':
        mui, native = run_plans(plans, members)
        for filename in ('fixture.sha256', 'version.txt', 'expected-slaves.txt'):
            if not filecmp.cmp(mui / filename, native / filename, shallow=False):
                raise RuntimeError(f'MUI and ReAction used a different {filename} in the real scan pair')
        labels = [sorted((row[3], row[1]) for row in saved_rows(guest / 'gameslist.csv'))
                  for guest in (mui, native)]
        if labels[0] != labels[1]:
            for original, current in zip(labels[0], labels[1]):
                if original != current:
                    raise RuntimeError(f'Repository scan differs: MUI {original!r}, ReAction {current!r}')
        print(f'PASS: both frontends saved the same {len(labels[0])} real game paths and titles')
    elif args.compare == 'preview':
        mui, native = run_plans(plans, members)
        for filename in ('fixture.sha256', 'version.txt'):
            if not filecmp.cmp(mui / filename, native / filename, shallow=False):
                raise RuntimeError(f'MUI and ReAction used a different {filename} in the preview pair')
        print('PASS: both frontends used the selected screenshot, icon, and installed fallback, '
              'and enlarged the small screenshot to fit')
    elif args.compare:
        run_parity_pair(plans, work, members)
    elif args.previous_release:
        release = run_guest(plans[0], members)
        prefs = release / 'igame.prefs'
        if not prefs.is_file() or 'start_with_favorites=1' not in prefs.read_text(encoding='ascii'):
            raise RuntimeError(f'{PREVIOUS_RELEASE} did not write the expected preferences')
        native = run_guest(plans[1].with_fixture(release / 'gameslist.csv'), members)
        directory = native / PACKAGE_DRAWER if args.packaged else native
        if not filecmp.cmp(prefs, directory / 'igame.prefs', shallow=False):
            raise RuntimeError(f'ReAction modified the {PREVIOUS_RELEASE} preferences')
        if args.packaged:
            for name in ('repos.prefs', 'genres'):
                if not filecmp.cmp(release / name, directory / name, shallow=False):
                    raise RuntimeError(f'ReAction modified the {PREVIOUS_RELEASE} {name} file')
        print(f'PASS: ReAction loaded and preserved {PREVIOUS_RELEASE} data and preferences')
    elif args.workflow == 'game-edit':
        _, _, *mui = run_plans(plans, members)
        if mui:
            if read_parity_rows(mui[0]).get('reopen', (0, 0, []))[2] != ['added', 'renamed']:
                raise RuntimeError('MUI did not reopen the edited games list with the expected visible titles')
            print('PASS: both frontends reopened the edited CSV without changing its bytes')
        else:
            print('PASS: ReAction reopened the edited CSV without changing its bytes')


def run_guest(plan, members=None):
    args = plan.options
    checkout, source_dirty = checkout_state()
    work = Path(tempfile.mkdtemp(prefix='run-', dir=BASE))
    if members is not None:
        members.append(work.name)
    (work / RUN_MARKER).write_bytes(RUN_MARKER_CONTENT)
    if args.keep_artifacts:
        (work / KEEP_MARKER).touch()
    shared = work / 'shared'
    shared.mkdir()
    print(f'Test artifacts: {work}', flush=True)

    guest = GuestProcess(work)
    failure = None
    try:
        config_win = prepare_guest(plan, work, shared)
        with guest:
            guest.start(config_win)
            wait_for_guest(plan, shared, guest)
    except BaseException as exc:
        failure = exc
        raise
    finally:
        cleanup_error = guest.cleanup_error
        try:
            if guest.could_be_running:
                (work / KEEP_MARKER).touch()
            elif not args.keep_artifacts:
                discard_run_data(work, args)
        except BaseException as exc:
            cleanup_error = exc
            print(f'WARNING: could not finish cleanup for {work}: {exc}', file=sys.stderr)
            if failure is None and not isinstance(exc, OSError):
                failure = exc
                raise
        finally:
            if guest.could_be_running:
                print(f'Kept {work} because WinUAE shutdown could not be confirmed', file=sys.stderr)
            logs = ['version.txt', 'probe.log', 'igame.log', 'launch-setup.log',
                    'preview-resolution.txt', 'package.log', 'capture.log', 'unpack.log']
            if plan.verification == 'search-suite':
                logs.extend(f'{case}/{name}' for case in SEARCH_CHECKS for name in ('probe.log', 'igame.log'))
            for name in logs:
                log = shared / name
                try:
                    if log.is_file():
                        if '/' in name:
                            print(name)
                        print(log.read_text(errors='replace').strip())
                except OSError as exc:
                    print(f'WARNING: could not print {log}: {exc}', file=sys.stderr)
            report_run(plan, work, shared, checkout, source_dirty, failure, cleanup_error)
    return shared


def checkout_state():
    try:
        revision = run('git', 'rev-parse', 'HEAD', cwd=ROOT, text=True,
                       stdout=subprocess.PIPE, stderr=subprocess.DEVNULL).stdout.strip()
        changes = run('git', 'status', '--porcelain', '--untracked-files=normal', '--',
                      'src', 'assets', 'Makefile.docker', 'scripts', 'LICENSE',
                      cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL).stdout
    except (OSError, subprocess.CalledProcessError):
        return None, None
    return revision, bool(changes)


def report_run(plan, work, shared, checkout, source_dirty, failure, cleanup_error):
    source = plan.build
    revision = source.revision
    if source.frontend == 'native' and not source.archive:
        revision = checkout
    version = shared / 'version.txt'
    inputs = shared / 'source.sha256'
    archive = shared / f'{PACKAGE_DRAWER}.lha'
    binary = (shared / PACKAGE_DRAWER if archive.is_file() else shared) / 'iGame'
    report = {
        'kind': 'guest',
        'scenario': plan.name,
        'frontend': source.frontend,
        'driver': plan.driver,
        'checkout_revision': checkout,
        'native_source_dirty': source_dirty if source.frontend == 'native' and not source.archive else None,
        'app_revision': revision,
        'reference_revision': plan.reference_revision,
        'cleanup_error': str(cleanup_error) if cleanup_error is not None else None,
    }
    try:
        if plan.verification == 'search-suite':
            report['cases'] = {}
            for name in SEARCH_CHECKS:
                case = shared / name
                result = case / 'result.json'
                guest_status = read_guest_status(case / 'result.txt')
                if result.is_file():
                    summary = json.loads(result.read_text(encoding='utf-8'))
                elif guest_status:
                    summary = {'outcome': 'INCOMPLETE', 'error': None}
                else:
                    summary = {'outcome': 'SKIP', 'error': None}
                report['cases'][name] = {'artifacts': f'shared/{name}', 'guest_status': guest_status or None, **summary}
        report['guest_version'] = version.read_text(errors='replace').strip() if version.is_file() else None
        report['source_sha256'] = inputs.read_text().strip() if inputs.is_file() else None
        report['archive_sha256'] = hashlib.sha256(archive.read_bytes()).hexdigest() if archive.is_file() else None
        report['binary_sha256'] = hashlib.sha256(binary.read_bytes()).hexdigest() if binary.is_file() else None
        tools = shared / 'guest-tools.txt'
        report['guest_tools'] = (dict(line.split(' ', 1) for line in tools.read_text().splitlines())
                                 if tools.is_file() else None)
    except OSError as exc:
        report['artifact_error'] = str(exc)
    write_run_result(work, report, failure)


def write_run_result(work, report, failure):
    report.update(run_id=work.name, artifacts=str(work), outcome='FAIL' if failure is not None else 'PASS',
                  error=str(failure) if failure is not None else None)
    try:
        (work / 'result.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    except OSError as exc:
        if failure is None:
            raise
        print(f'WARNING: could not write result for {work}: {exc}', file=sys.stderr)
    print('RUN_RESULT ' + json.dumps(report, sort_keys=True), flush=True)


def discard_run_data(work, args):
    (work / 'test.hdf').unlink(missing_ok=True)
    build = work / 'build'
    if build.exists():
        shutil.rmtree(build)
    if args.compare == 'real-repositories':
        for name in REAL_REPOSITORIES:
            copy = work / 'shared' / name
            if copy.exists():
                shutil.rmtree(copy)


def prepare_guest(plan, work, shared):
    args = plan.options
    stage_test(shared, plan)
    disk = work / 'test.hdf'
    shutil.copyfile(args.baseline / 'baseline.hdf', disk)
    mount_mui = stage_guest_tools(disk, shared, args)
    if args.packaged and args.native:
        if disk_has(disk, 'Expansion/MUI'):
            disk_tool(disk, 'delete', 'Expansion/MUI', 'all')
        if args.workflow in ('locale', 'locale-de'):
            stage_locale_preferences(disk, work, 'german' if args.workflow == 'locale-de' else 'french')
    if args.launch:
        keep_real = ('rename', 'C/WHDLoad', 'C/Real-WHDLoad', '+') if disk_has(disk, 'C/WHDLoad') else ()
        disk_tool(disk, *keep_real, 'write', str(shared / 'launch-fixture'), 'C/WHDLoad')
    startup = work / 'startup-sequence'
    disk_tool(disk, 'read', 'S/Startup-Sequence', str(startup))
    data = startup.read_bytes()
    marker = b'\nLoadWB\n'
    if data.count(marker) != 1:
        raise RuntimeError('Baseline startup sequence does not contain exactly one LoadWB line')
    mui_assigns = (f'C:Assign MUI: {GUEST_TOOLS_VOLUME}:MUI\nC:Assign LIBS: MUI:Libs ADD\n'
                   'IF EXISTS MUI:Locale\n  C:Assign LOCALE: MUI:Locale ADD\nEndIF\n'
                   f'IF EXISTS {GUEST_TOOLS_VOLUME}:Libs\n  C:Assign LIBS: {GUEST_TOOLS_VOLUME}:Libs ADD\nEndIF\n'
                   ).encode('ascii') if mount_mui else b''
    startup.write_bytes(data.replace(marker, marker + mui_assigns +
        b'C:Wait 3\nIF EXISTS IGAMETEST:run\n  Execute IGAMETEST:run\nEndIF\n'))
    disk_tool(disk, 'rename', 'S/Startup-Sequence', 'S/Original-Startup-Sequence',
              '+', 'write', str(startup), 'S/Startup-Sequence')

    disk_win = windows_path(disk)
    shared_win = windows_path(shared)
    lines = (args.baseline / 'baseline.uae').read_text(encoding='cp1252').splitlines()
    replacement = {
        'use_gui=': 'use_gui=no',
        'hardfile2=': f'hardfile2=rw,DH0:{disk_win},32,1,2,512,0,,uae2',
        'uaehf0=': f'uaehf0=hdf,rw,DH0:"{disk_win.replace(chr(92), chr(92)*2)}",32,1,2,512,0,,uae2',
    }
    if args.workflow in ('joystick', 'joystick-autosense'):
        replacement['joyport1='] = 'joyport1=kbd1'
    for key in replacement:
        if sum(line.startswith(key) for line in lines) != 1:
            raise RuntimeError(f'Expected exactly one {key} in baseline config')
    if any(line.startswith(('filesystem2=', 'uaehf1=', 'uaehf2=')) for line in lines):
        raise RuntimeError('Baseline config already contains a directory filesystem, uaehf1 or uaehf2')
    lines = [next((v for k, v in replacement.items() if line.startswith(k)), line)
             for line in lines]
    if args.workflow in ('joystick', 'joystick-autosense'):
        lines = [line for line in lines if not line.startswith('joyport1mode=')]
        lines.append('joyport1mode=djoy' if args.workflow == 'joystick-autosense' else 'joyport1mode=cd32joy')
    lines.extend([f'filesystem2=rw,DH1:IGAMETEST:{shared_win},0',
                  f'uaehf1=dir,rw,DH1:IGAMETEST:{shared_win},0'])
    tools_win = windows_path(GUEST_TOOLS) if mount_mui else ''
    if mount_mui:
        lines.extend([f'filesystem2=ro,DH2:{GUEST_TOOLS_VOLUME}:{tools_win},-128',
                      f'uaehf2=dir,ro,DH2:{GUEST_TOOLS_VOLUME}:{tools_win},-128'])
    config = work / 'test.uae'
    config.write_text('\n'.join(lines) + '\n', encoding='cp1252')
    config_win = windows_path(config)
    # Paths generated under LOCALAPPDATA contain no spaces in this setup.
    if ' ' in config_win or ' ' in shared_win or ' ' in tools_win:
        raise RuntimeError('Test workspace path contains spaces; adjust argument quoting first')
    return config_win


def launch_guest(config_win):
    exe = EXE.replace("'", "''")
    cfg = config_win.replace("'", "''")
    identity = powershell(
        f"$ErrorActionPreference='Stop'; "
        f"$p=Start-Process -FilePath '{exe}' -ArgumentList '-f','{cfg}' -PassThru; "
        '"$($p.Id) $($p.StartTime.ToUniversalTime().Ticks)"')
    try:
        pid, started = map(int, identity.split())
    except ValueError as exc:
        raise RuntimeError('WinUAE launch did not return a process identity') from exc
    print(f'WinUAE PID: {pid}', flush=True)
    return (f'$p=Get-Process -Id {pid} -ErrorAction SilentlyContinue; '
            f'if ($p -and $p.StartTime.ToUniversalTime().Ticks -eq {started})')


def stop_guest(find_process):
    powershell("$ErrorActionPreference='Stop'; " + find_process + ' { '
               'try { Stop-Process -InputObject $p -Force -ErrorAction Stop } '
               'catch { if (!$p.HasExited) { throw } }; '
               "if (!$p.WaitForExit(10000)) { throw 'WinUAE did not stop within 10 seconds' } }; exit 0")


class GuestProcess:
    """Own the launched PID and start time until shutdown is confirmed."""

    def __init__(self, work):
        self.work = work
        self.identity = None
        self.could_be_running = False
        self.cleanup_error = None
        self._previous_sigterm = None

    def __enter__(self):
        if current_thread() is main_thread():
            self._previous_sigterm = signal.signal(signal.SIGTERM, terminate)
        return self

    def start(self, config_win):
        # Launch can succeed on Windows before Python receives its identity.
        self.could_be_running = True
        self.identity = launch_guest(config_win)

    def wait(self, marker_ready, timeout, interval, *, early_exit, timeout_error):
        next_probe = time.monotonic()
        deadline = next_probe + timeout
        while (now := time.monotonic()) < deadline:
            if marker_ready():
                return
            if now >= next_probe:
                if powershell(self.identity + ' { "RUNNING" }; exit 0') != 'RUNNING':
                    raise RuntimeError(early_exit)
                # Marker polling can be faster than the Windows process check.
                next_probe = now + 1
            time.sleep(interval)
        raise timeout_error

    def __exit__(self, _type, failure, _traceback):
        try:
            if self.identity is not None:
                stop_guest(self.identity)
                self.could_be_running = False
        except BaseException as exc:
            self.cleanup_error = exc
            print(f'WARNING: could not finish cleanup for {self.work}: {exc}', file=sys.stderr)
            if failure is None:
                raise
        finally:
            if self._previous_sigterm is not None:
                signal.signal(signal.SIGTERM, self._previous_sigterm)


def wait_for_guest(plan, shared, guest):
    args = plan.options
    result = shared / 'result.txt'
    app_result = shared / 'app-result.txt'

    def marker_ready():
        value = read_guest_status(result)
        if plan.verification == 'search-suite' and value in ('PASS', 'FAIL'):
            verify_search_suite(shared, completed=value == 'PASS')
        if value == 'FAIL':
            raise RuntimeError('Amiga guest test failed')
        if plan.verification == 'app' and value == 'PASS':
            value = read_guest_status(app_result)
            if value == 'FAIL':
                raise RuntimeError('iGame launch command returned a failure status')
        if value == 'PASS':
            if args.base_32:
                version = (shared / 'version.txt').read_text().strip()
                if version != 'Kickstart 47.96, Workbench 47.2':
                    raise RuntimeError(f'Wrong base 3.2 guest version: {version}')
            if plan.verification in ('app', 'core-suite'):
                verify_saved_list(shared, args)
            if args.workflow in PARITY_STEPS:
                verify_native_rows(shared, args.workflow)
            print('Result: PASS')
            return True
        return False

    guest.wait(marker_ready, 120, 1,
               early_exit='WinUAE exited before the guest test completed',
               timeout_error=TimeoutError('WinUAE did not produce a result within 120 seconds'))


def terminate(signum, _frame):
    # Raise in Python so finally blocks can stop the emulator and release its disk.
    sys.exit(128 + signum)


if __name__ == '__main__':
    signal.signal(signal.SIGTERM, terminate)
    try:
        main()
    except KeyboardInterrupt:
        sys.exit(130)
    except (OSError, RuntimeError, subprocess.CalledProcessError, TimeoutError) as exc:
        print(f'ERROR: {exc}', file=sys.stderr)
        sys.exit(1)
