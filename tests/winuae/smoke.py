#!/usr/bin/env python3
"""Build and run native AmigaOS smoke tests on an isolated WinUAE disk."""
import argparse
from contextlib import contextmanager
import csv
import fcntl
import filecmp
import hashlib
from io import StringIO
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

from scenarios import FIXTURE, ROW_FIXTURES, SEARCH_CHECKS, TESTS, plan_scenarios

ROOT = Path(__file__).resolve().parents[2]
TOOLS = Path(os.environ.get('GAMELAUNCH_AMITOOLS_DIR', Path.home() / '.local/share/gamelaunch-test-tools/amitools'))
XDFTOOL = TOOLS / 'bin/xdftool'
BASE = Path(os.environ.get('GAMELAUNCH_WINUAE_BASE', Path.home() / '.local/share/gamelaunch-test-tools/winuae')).expanduser()
RUN_MARKER = '.gamelaunch-smoke-run'
RUN_MARKER_CONTENT = b'GameLaunch WinUAE smoke run\n'
KEEP_MARKER = '.keep-artifacts'
RUN_RETENTION_DAYS = 7
RUN_RETENTION_LIMIT = 5
GUEST_TOOLS = Path(os.environ.get('GAMELAUNCH_GUEST_TOOLS', BASE / 'guest-tools')).expanduser()
EXE = os.environ.get('GAMELAUNCH_WINUAE_EXE', r'C:\Program Files\WinUAE\winuae64.exe')
VBCC = ROOT / 'scripts/run-vbcc.sh'
CORE_CHECKS = ('window', 'close', 'keyboard', 'hidden')
PACKAGE_DRAWER = 'GameLaunch'
PREFERENCES_FILE = 'gamelaunch.prefs'
METADATA_FILE = 'gamelaunch.data'
SCREENSHOT_FILE = 'GameLaunch.iff'
SAVED_LIST_UPDATE_DRAWER = '.gamelaunch-save'
PACKAGE_CATALOGS = {
    'french': 'français', 'german': 'deutsch', 'greek': 'greek',
    'italiano': 'italiano', 'portuguese': 'português', 'turkish': 'türkçe',
}
ROW_STEPS = {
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
LAUNCH_DRAWER = 'GameLaunchTest:Launch Drawer'
LAUNCH_BENCH_DRAWER = 'SYS:LaunchBench'
LAUNCH_BENCH_ROWS = (203, 3000)
LAUNCH_BENCH_WORKLOAD = 'synthetic-whdload-padded-v1'
REAL_LAUNCH_WORKLOAD = 'real-203-plus-dispatch-v1'
REAL_LAUNCH_ROWS = 203
REAL_LAUNCH_TITLE = '! Stage 2 Launch Fixture'
REAL_LAUNCH_SOURCE = 'launch-library.csv'
LAUNCH_BENCH_ASSETS = ('genres', 'GameLaunch.iff')
LAUNCH_BENCH_FILES = ('gameslist.csv', 'launch.prefs', 'run', 'run-native-app', 'native-input', 'launch-fixture',
                      *LAUNCH_BENCH_ASSETS)
LAUNCH_REVISION = re.compile(r'[a-zA-Z0-9][a-zA-Z0-9._/+~-]*')
SHA256_HEX = re.compile(r'[0-9a-f]{64}')
LAUNCH_HOST_MOUNTS = ('win32.map_drives', 'win32.map_drives_auto', 'win32.map_cd_drives',
                      'win32.map_net_drives', 'win32.map_removable_drives')
LAUNCH_HOST_HOOKS = ('win32.exec_before', 'win32.exec_after')
SCAN_DRAWER = 'Repository With Spaces'
SCAN_GAME_PATH = f'GameLaunchTest:{SCAN_DRAWER}/Fixture Game/Space Test.slave'
REAL_REPOSITORIES = ('First Repository', 'Second Repository')
SQRXZ = BASE / 'whdload-fixtures/games/Sqrxz'
SEARCH_TITLES = ['Alpha Mission', 'Dune', 'Dune II']
ROW_STEPS['live-search'] = {
    stage: (0, 0, SEARCH_TITLES[1:] if stage in ('three', 'short-again') else SEARCH_TITLES)
    for stage in ('initial', 'one', 'two', 'three', 'short-again', 'cleared')
}
ROW_STEPS['enter-search'] = {
    stage: (0, 0, ['Dune'] if stage == 'group' else SEARCH_TITLES)
    for stage in ('initial', 'one', 'two', 'three', 'tab', 'group')
}
ROW_STEPS['hidden-view'] = {
    'hidden': (0, 0, ['Dune Hidden']),
    'restored': (0, 0, ['Alpha Mission', 'Dune II', 'Dune [1]']),
}
SAVED_REPO_GAMES = (
    ('Second Repository', 'Repository Beta'),
    ('First Repository', 'Repository Alpha'),
)


def launch_rows(case, played=False, total=2):
    rows = [
        ['0', 'Launch Fixture', 'Unknown', f'{LAUNCH_DRAWER}/{LAUNCH_TARGETS[case]}',
         '1', '5' if played else '4', '1' if played else '0', '0', '0', '', '1992', '1', 'ECS'],
        ['0', 'Existing Favourite', 'Arcade', 'GameLaunchTest:Untouched',
         '1', '9', '1', '1', '0', 'Keep Me', '1994', '1', 'AGA'],
    ]
    rows.extend(['0', f'Padding Game {i:04d}', 'Arcade', f'GameLaunchTest:Padding/{i:04d}.slave',
                 '1', '0', '0', '0', '0', '', '1994', '1', 'ECS'] for i in range(1, total - 1))
    return rows


def launch_csv(case, played=False, total=2):
    return encode_launch_rows(launch_rows(case, played, total))


def encode_launch_rows(rows):
    stream = StringIO(newline='')
    writer = csv.writer(stream, delimiter=';', quoting=csv.QUOTE_NONNUMERIC, lineterminator=';\n')
    numeric = {0, 4, 5, 6, 7, 8, 10, 11}
    for row in rows:
        writer.writerow(int(value) if index in numeric else value for index, value in enumerate(row))
    return stream.getvalue().encode('latin-1')


def real_launch_csv(source, played=False):
    """Prepend a dispatch record to the original, canonical 203-game CSV bytes."""
    try:
        records = list(csv.reader(StringIO(source.decode('latin-1'), newline=''), delimiter=';', strict=True))
    except csv.Error as exc:
        raise ValueError(f'Invalid real launch CSV: {exc}') from exc
    if len(records) != REAL_LAUNCH_ROWS:
        raise ValueError(f'Expected {REAL_LAUNCH_ROWS} real launch records, found {len(records)}')
    paths = set()
    fields = []
    for index, record in enumerate(records, 1):
        if len(record) != 14 or record[-1] or record[7:9] != ['0', '0']:
            raise ValueError(f'Real launch record {index} must have 13 fields and be visible')
        row = record[:-1]
        path = row[3].lower()
        if not path.startswith('bench:games/') or not path.endswith('.slave') or path in paths:
            raise ValueError(f'Real launch record {index} must have a distinct BENCH:Games slave path')
        paths.add(path)
        # The native reader copies fixed-size fields and does not unescape doubled quotes.
        for column, limit in ((1, 128), (2, 32), (3, 256), (9, 128), (12, 16)):
            value = row[column]
            if len(value) >= limit or any(char in value for char in '"\r\n\0'):
                raise ValueError(f'Real launch record {index} cannot round-trip field {column + 1}')
        if not row[2] or any(not re.fullmatch(r'-?[0-9]{1,10}', row[column]) or
                             not -2**31 <= int(row[column]) < 2**31 for column in (0, 4, 5, 6, 10, 11)):
            raise ValueError(f'Real launch record {index} cannot round-trip its genre or numeric fields')
        instance = int(row[0])
        title = row[9] or (f'{row[1]} [{instance}]' if instance > 0 else row[1])
        if title[:127] <= REAL_LAUNCH_TITLE:
            raise ValueError(f'Real launch record {index} sorts before or ties the dispatch row')
        fields.append(row)
    if encode_launch_rows(fields) != source:
        raise ValueError('The real launch CSV must already match the native writer byte for byte')
    dispatch = launch_rows('whdload', played)[0]
    dispatch[1] = REAL_LAUNCH_TITLE
    return encode_launch_rows([dispatch]) + source


def stage_real_launch_csv(shared, library):
    source = library.read_bytes()
    (shared / 'gameslist.csv').write_bytes(real_launch_csv(source))
    (shared / REAL_LAUNCH_SOURCE).write_bytes(source)


def launch_preferences(save_on_exit, *, real_library=False):
    preferences = f'save_stats_on_exit={int(save_on_exit)}\n'
    if real_library:
        preferences += ('filter_use_enter=0\nhide_screenshots=0\n'
                        'hide_side_panel=0\nstart_with_favorites=0\n')
    return preferences


def verify_launch_log(shared, case, save_on_exit):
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


def verify_launch(shared, saved, case, save_on_exit, total=2):
    verify_launch_log(shared, case, save_on_exit)
    if saved_rows(saved) != launch_rows(case, played=case not in ('missing', 'no-icon'), total=total):
        raise RuntimeError('Launch play count or other saved records did not match')
    print('PASS: launcher output and persisted stats match', flush=True)


def verify_timed_launch(shared, args):
    before = shared / 'launch-before.csv'
    dispatch = shared / 'launch-dispatch.csv'
    after = shared / 'launch-after.csv'
    if args.launch_library:
        source = (shared / REAL_LAUNCH_SOURCE).read_bytes()
        initial_csv = real_launch_csv(source)
        played_csv = real_launch_csv(source, played=True)
    else:
        initial_csv = launch_csv(args.launch, total=args.launch_rows)
        played_csv = launch_csv(args.launch, played=True, total=args.launch_rows)
    if before.read_bytes() != initial_csv:
        raise RuntimeError('The pre-launch IDE library did not match the staged fixture')
    if dispatch.read_bytes() != (initial_csv if args.save_stats_on_exit else played_csv):
        raise RuntimeError('The dispatch IDE library did not match the selected stats save mode')
    if after.read_bytes() != played_csv:
        raise RuntimeError('The saved launch CSV bytes did not match the expected stats update')
    if args.launch_library:
        verify_launch_log(shared, args.launch, args.save_stats_on_exit)
        print('PASS: launcher arguments and complete CSV bytes match', flush=True)
    else:
        verify_launch(shared, after, args.launch, args.save_stats_on_exit, args.launch_rows)

    clock = re.findall(r'^LAUNCH_CLOCK (\d+) (\d+) (\d+) (\d+) (\d+)$',
                       (shared / 'probe.log').read_text(encoding='ascii'), re.MULTILINE)
    if len(clock) != 1:
        raise RuntimeError('Expected one launch E-clock record')
    frequency, start_hi, start_lo, end_hi, end_lo = map(int, clock[0])
    if not 0 < frequency < 2**32 or max(start_hi, start_lo, end_hi, end_lo) >= 2**32:
        raise RuntimeError('Invalid launch E-clock record')
    start = (start_hi << 32) | start_lo
    end = (end_hi << 32) | end_lo
    if end <= start:
        raise RuntimeError('Launch fixture entry did not follow Return')
    from bench import sha256
    inputs = json.loads((shared / 'launch-inputs.json').read_text(encoding='ascii'))
    if sha256(args.launch_image) != inputs['image_sha256']:
        raise RuntimeError('Source IDE image changed during the launch run')
    timing = {'rows': args.launch_rows,
              'save_stats_on_exit': args.save_stats_on_exit,
              'frequency_hz': frequency, 'start': start, 'entry': end, 'ticks': end - start,
              'milliseconds': (end - start) * 1000 / frequency,
              'before_sha256': sha256(before), 'dispatch_sha256': sha256(dispatch), 'after_sha256': sha256(after)}
    write_json_record(shared / 'launch-timing.json', timing)


def saved_rows(path):
    optional = ['', '0', '0', '']
    with path.open(newline='', encoding='latin-1') as stream:
        return [(row + optional[max(0, len(row) - 9):])[:13]
                for row in csv.reader(stream, delimiter=';')]


def verify_package(shared, args):
    drawer = shared / PACKAGE_DRAWER
    expected = {'GameLaunch', 'GameLaunch.000', 'GameLaunch.info', 'GameLaunch.guide', 'GameLaunch.iff', 'genres', 'LICENSE'}
    catalogs = {f'Catalogs/{native}/GameLaunch.catalog': f'build/catalogs/{source}/GameLaunch.catalog'
                for source, native in PACKAGE_CATALOGS.items()}
    expected.update(catalogs)
    if args.launch:
        expected.add('gameslist.csv')
    members = {path.relative_to(drawer).as_posix() for path in drawer.rglob('*') if path.is_file()}
    if expected != members or (shared / f'{PACKAGE_DRAWER}.info').exists():
        raise RuntimeError(f'Unexpected installed files or drawer icon: {sorted(expected ^ members)}')
    build = shared.parent / 'build'
    inputs = {'GameLaunch': 'build/GameLaunch', 'GameLaunch.000': 'build/GameLaunch.000',
              'GameLaunch.info': 'assets/GameLaunch.info', 'GameLaunch.guide': 'assets/GameLaunch.guide',
              'GameLaunch.iff': 'assets/GameLaunch.iff',
              'genres': 'assets/genres', 'LICENSE': 'LICENSE', **catalogs}
    for name, original in (() if args.archive else inputs.items()):
        if not filecmp.cmp(drawer / name, build / original, shallow=False):
            raise RuntimeError(f'Installed {name} differs from the release input')
    return drawer


def verify_saved_list(shared, args):
    directory = verify_package(shared, args) if args.packaged else shared
    saved = directory / 'gameslist.csv'
    if args.workflow == 'core-suite':
        for check in CORE_CHECKS:
            status = (shared / f'{check}-app-result.txt').read_text(encoding='ascii').strip()
            if status != 'PASS':
                raise RuntimeError(f'GameLaunch exited with a failure status during the {check} check')
    if args.launch:
        if args.time_launch:
            verify_timed_launch(shared, args)
        else:
            verify_launch(shared, saved, args.launch, args.save_stats_on_exit)
        return
    if args.workflow == 'real-whdload':
        verify_real_whdload(shared, saved, args.fixture)
        return

    original = args.fixture or FIXTURE
    if args.workflow == 'real-repositories':
        expected = (shared / 'expected-slaves.txt').read_text(encoding='latin-1').splitlines()
        actual = sorted(row[3] for row in saved_rows(saved))
        if actual != expected:
            raise RuntimeError(f'Expected {len(expected)} saved slave paths, got {len(actual)} '
                               f'with {len(set(expected) - set(actual))} missing')
        print(f'PASS: saved all {len(expected)} slave paths across both repositories')
        return
    if args.packaged:
        if saved.exists():
            raise RuntimeError('The empty install unexpectedly created a games list')
        return
    if args.workflow == 'game-edit':
        expected = saved_rows(original)
        expected[0][2], expected[0][4], expected[0][7], expected[0][9] = 'Adventure', '1', '1', 'edited'
        expected[1][3] = 'gamelaunchtest:edits/new.slave'
        expected[1][9] = 'renamed'
        expected.append(['0', 'added', 'Adventure', 'gamelaunchtest:edits/extra',
                         '0', '0', '0', '0', '0', '', '0', '0', ''])
        if saved_rows(saved) != expected:
            raise RuntimeError('Saved game edits did not match the expected records')
        return
    if args.workflow == 'hidden-genres':
        expected = saved_rows(original)
        expected[0][2] = 'Edited Genre'
        expected.append(['0', 'scanned fixture', 'Scanned Genre', 'GameLaunchTest:Hidden Scan/Game.slave',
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
        if saved.read_bytes() != original.read_bytes() or (shared / SAVED_LIST_UPDATE_DRAWER).exists():
            raise RuntimeError('Protected operations changed the original CSV or left staging')
        if (shared / 'saved-list-update.log').exists():
            raise RuntimeError('A protected operation attempted to acquire the staging drawer')
        warning = 'The original game list was kept. Repair or move gameslist.csv, then restart GameLaunch.'
        if (shared / 'saved-list-warning.log').read_text(encoding='ascii').splitlines() != [warning]:
            raise RuntimeError('Expected exactly one saved-list protection warning')
        if (shared / 'app-result.txt').read_text(encoding='ascii').strip() != 'PASS':
            raise RuntimeError('GameLaunch did not exit cleanly after the protected operations')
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
        for title, path in (('Added Repository Game', 'GameLaunchTest:Added/Run.slave'),
                            ('Existing Repository Game', 'GameLaunchTest:Bench/Games/Run.slave')):
            expected.append(['0', title, 'Unknown', path, '0', '0', '0', '0', '0', '', '0', '0', ''])
        if saved_rows(saved) != expected:
            raise RuntimeError('Save followed by scan did not visit repositories in reverse file order')
        if (shared / 'first-app-result.txt').read_text(encoding='ascii').strip() != 'PASS':
            raise RuntimeError('GameLaunch did not exit cleanly before reopening repositories after restart')
        return
    if args.workflow in ('scan-repositories', 'title-storage'):
        expected = saved_rows(original) if args.workflow == 'scan-repositories' else []
        for drawer, title in SAVED_REPO_GAMES:
            if args.workflow == 'title-storage' and title == 'Repository Alpha':
                title = 'Repository Altered'
            expected.append(['0', title, 'Unknown', f'GameLaunchTest:{drawer}/Game.slave',
                             '0', '0', '0', '0', '0', '', '0', '0', ''])
        if saved_rows(saved) != expected:
            raise RuntimeError('Saved multi-repository scan results did not match')
        return
    if args.workflow == 'title-settings':
        expected = ['0', 'Slave Header Title', 'Unknown', 'GameLaunchTest:TitleFixture/FastLane/Game.slave',
                    '0', '0', '0', '0', '0', '', '0', '0', '']
        if saved_rows(saved) != [expected]:
            raise RuntimeError('Title settings changed the wrong record or created a duplicate')
        if (shared / 'first-app-result.txt').read_text().strip() != 'PASS':
            raise RuntimeError('GameLaunch did not exit cleanly before restarting with new settings')
        return
    if args.workflow == 'real-icon' and not filecmp.cmp(
            SQRXZ / 'Sqrxz.info', shared / 'Sqrxz/Sqrxz.info', shallow=False):
        raise RuntimeError('Game Properties changed the real Sqrxz icon after Cancel')
    chipset_scan = args.workflow == 'chipset'
    if args.scan or chipset_scan:
        expected = saved_rows(original)
        if chipset_scan:
            if not filecmp.cmp(original, shared / 'before-scan.csv', shallow=False):
                raise RuntimeError('Launcher modified the saved game list before the chipset scan')
            for row in expected:
                if row[3] == SCAN_GAME_PATH:
                    row[12] = 'CDTV'
        else:
            expected.append(['0', 'Repository Fixture', 'Unknown', SCAN_GAME_PATH,
                             '0', '0', '0', '0', '0', '', '0', '0', ''])
        if saved_rows(saved) != expected:
            raise RuntimeError('Saved scan results did not match the expected game list')
        if (shared / SAVED_LIST_UPDATE_DRAWER).exists():
            raise RuntimeError('Scan left its temporary save drawer behind')
    else:
        verify_unchanged_saved_list(original, saved)


def verify_unchanged_saved_list(original, saved):
    if not filecmp.cmp(original, saved, shallow=False):
        raise RuntimeError('Launcher modified the saved game list')


def stage_interrupted_save(shared, state):
    drawer = shared / SAVED_LIST_UPDATE_DRAWER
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


def smoke_run_timestamp(work):
    marker = work / RUN_MARKER
    if not marker.is_symlink() and marker.is_file() and marker.read_bytes() == RUN_MARKER_CONTENT:
        return marker.stat().st_mtime
    return None


def managed_smoke_runs():
    for work in BASE.iterdir():
        if re.fullmatch(r'run-[a-z0-9_]{8}', work.name) and not work.is_symlink() and work.is_dir():
            timestamp = smoke_run_timestamp(work)
            if timestamp is not None:
                yield timestamp, work


def winuae_is_running():
    return bool(powershell(
        'if (Get-Process -Name winuae,winuae64 -ErrorAction SilentlyContinue) { "RUNNING" }'))


def remove_old_runs(inputs=()):
    try:
        cutoff = time.time() - RUN_RETENTION_DAYS * 86400
        protected = [path.resolve() for path in inputs if path is not None]
        base = BASE.resolve()
        runs = sorted(((created, work) for created, work in managed_smoke_runs()
                       if not (work / KEEP_MARKER).exists() and
                       not any(path.is_relative_to(base / work.name) for path in protected)), reverse=True)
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
    if args.packaged:
        tools.append(('C/LhA', '--packaged'))
    if args.workflow == 'real-whdload':
        tools.append(('C/WHDLoad', '--workflow real-whdload'))
    if args.workflow == 'game-information':
        tools.append(('Libs/openurl.library', '--workflow game-information'))
    return tools


def check_guest_tools(plans, baseline):
    for plan in plans:
        for path, purpose in guest_tools(plan.options):
            if not (GUEST_TOOLS / path).is_file() and not disk_has(baseline, path):
                raise RuntimeError(f'{purpose} requires {GUEST_TOOLS / path} or {path} on {baseline}; '
                                   'see tests/winuae/README.md#guest-prerequisites')


def stage_guest_tools(disk, shared, args):
    """Install host-provided tools on the disposable disk."""
    staged = []
    for path, _ in guest_tools(args):
        source = GUEST_TOOLS / path
        if source.is_file():
            replace = ('delete', path, '+') if disk_has(disk, path) else ()
            disk_tool(disk, *replace, 'write', str(source), path)
            staged.append(f'{path} {hashlib.sha256(source.read_bytes()).hexdigest()}')
    if staged:
        (shared / 'guest-tools.txt').write_text('\n'.join(staged) + '\n', encoding='ascii')
        print('Staged guest tools:\n  ' + '\n  '.join(staged), flush=True)


def build_probe(shared, source):
    shutil.copyfile(TESTS / f'{source}.c', shared / f'{source}.c')
    if source in ('native-input', 'launch-fixture'):
        shutil.copyfile(TESTS / 'launch-clock.h', shared / 'launch-clock.h')
    if source == 'native-input':
        for header in TESTS.glob('*-input.h'):
            shutil.copyfile(header, shared / header.name)
    run(str(VBCC), str(shared), '/bin/sh', '-c',
        'vc +aos68k -cpu=68000 -O2 -c99 -I"$NDK32_INC" "$1.c" -lamiga -o "$1"',
        'compile-probe', source)


def stage_app_script(shared, fault, workbench_start=False, packaged=False, desktop_start=False, *, case=None):
    directory = shared if case is None else shared / case
    output = 'GameLaunchTest:' if case is None else f'GameLaunchTest:{case}/'
    status = output + ('app-result.txt' if case is None else 'app-result.tmp')
    executable = f'GameLaunchTest:{PACKAGE_DRAWER}/GameLaunch' if packaged else 'GameLaunchTest:GameLaunch'
    launch = f'C:WBLoad {executable}' if workbench_start else executable
    if desktop_start:
        build_probe(shared, 'workbench-start')
        launch = f'GameLaunchTest:workbench-start {executable}'
    on_success = ''
    if fault == 'app-exit':
        # Let the standard app handle its UI, then return an error from the launch command.
        (directory / 'fail-after-app').write_text('FailAt 21\nGameLaunchTest:GameLaunch\nQuit 10\n',
                                                 encoding='ascii')
        launch = f'Execute {output}fail-after-app'
    elif fault == 'changed-fixture':
        on_success = '  C:Echo changed >>GameLaunchTest:gameslist.csv\n'

    publish = '' if case is None else f'C:Rename {status} {output}app-result.txt\n'
    (directory / 'run-native-app').write_text(
        'FailAt 21\n'
        f'{launch} >{output}app.log\n'
        'IF WARN\n'
        f'  C:Echo FAIL >{status}\n'
        'ELSE\n'
        f'{on_success}'
        f'  C:Echo PASS >{status}\n'
        'ENDIF\n'
        f'{publish}', encoding='ascii')


def stage_launch(shared, case, save_on_exit, keep_app_icon=False, total=2, *, timed=False, library=None):
    if library is None:
        (shared / 'gameslist.csv').write_bytes(launch_csv(case, total=total))
    else:
        stage_real_launch_csv(shared, library)
    drawer = shared / 'Launch Drawer'
    drawer.mkdir()
    (drawer / 'Space Game.slave').touch()
    (drawer / 'Failure Game.slave').touch()
    (drawer / 'Cancelled Game.slave').touch()
    (drawer / 'No Icon.slave').touch()
    build_probe(shared, 'launch-fixture')
    shutil.copyfile(shared / 'launch-fixture', drawer / 'Workbench Game')
    preferences = launch_preferences(save_on_exit, real_library=library is not None)
    (shared / 'launch.prefs').write_text(preferences, encoding='ascii')
    fixture_mode = 'SETUP_KEEP_APP_ICON' if keep_app_icon else 'SETUP'
    stop_on_error = 'IF WARN\n  C:Echo FAIL >GameLaunchTest:result.txt\n  Quit 10\nENDIF\n'
    return (
        'C:Copy GameLaunchTest:launch.prefs ENVARC:gamelaunch.prefs\n'
        + (stop_on_error if timed else '')
        + f'GameLaunchTest:launch-fixture {fixture_mode} >GameLaunchTest:launch-setup.log\n'
        + stop_on_error
    )


def stage_timed_launch(shared):
    library = f'{LAUNCH_BENCH_DRAWER}/gameslist.csv'
    (shared / 'run-native-app').write_text(
        'FailAt 21\n'
        'Stack 65536\n'
        f'CD {LAUNCH_BENCH_DRAWER}\n'
        f'{LAUNCH_BENCH_DRAWER}/GameLaunch >GameLaunchTest:app.log\n'
        'IF NOT WARN\n'
        f'  C:Copy {library} GameLaunchTest:launch-after.csv\n'
        '  IF NOT WARN\n'
        '    C:Echo PASS >GameLaunchTest:app-result.txt\n'
        '    Quit\n'
        '  ENDIF\n'
        'ENDIF\n'
        'C:Echo FAIL >GameLaunchTest:app-result.txt\n', encoding='ascii')
    return (
        f'C:Assign GameLaunchApp: {LAUNCH_BENCH_DRAWER}\n'
        f'C:Copy {library} GameLaunchTest:launch-before.csv\n'
        'IF WARN\n'
        '  C:Echo FAIL >GameLaunchTest:result.txt\n'
        '  Quit 10\n'
        'ENDIF\n'
    )


def stage_real_whdload(shared, file_log):
    shutil.copytree(SQRXZ, shared / 'Sqrxz')
    (shared / 'whdload.prefs').write_text(
        'NoNetwork\nNoReq\nSplashDelay=0\nConfigDelay=0\nWriteDelay=0\n'
        'CoreDumpPath=GameLaunchTest:\nExecuteCleanup=Execute GameLaunchTest:whdload-cleanup\n',
        encoding='ascii')
    (shared / 'whdload-cleanup').write_text(
        'C:Copy GameLaunchTest:gameslist.csv GameLaunchTest:before-quit.csv\n'
        'IF WARN\n  Quit 10\nENDIF\n'
        'C:Echo RETURNED >GameLaunchTest:whdload-return.txt\n', encoding='ascii')
    (shared / 'launch.prefs').write_text('save_stats_on_exit=1\n', encoding='ascii')
    build_probe(shared, 'whdload-options')
    option = '' if file_log else ' NOFILELOG'
    stop_on_error = 'IF WARN\n  C:Echo FAIL >GameLaunchTest:result.txt\n  Quit 10\nENDIF\n'
    return stop_on_error.join((
        'C:Version C:WHDLoad FILE >GameLaunchTest:whdload-version.txt\n',
        'C:Copy GameLaunchTest:whdload.prefs S:WHDLoad.prefs\n',
        'C:Copy GameLaunchTest:launch.prefs ENVARC:gamelaunch.prefs\n',
        f'GameLaunchTest:whdload-options{option}\n',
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
        raise RuntimeError('Launcher saved the play count before Quit')
    expected = saved_rows(fixture)
    expected[0][5:7] = ['1', '1']
    if saved_rows(saved) != expected:
        raise RuntimeError('Returning to the launcher did not persist the expected play count')
    for name in ('Sqrxz.Slave', 'Disk.1'):
        if not filecmp.cmp(SQRXZ / name, shared / 'Sqrxz' / name, shallow=False):
            raise RuntimeError(f'Sqrxz changed its original {name}')
    print(f'PASS: {version} recorded {reads} Sqrxz disk reads, returned and kept the play count')


def instrument_settings(build):
    source = build / 'src/nativeSettingsDialog.c'
    shutil.copyfile(TESTS / 'settings-input.h', source.with_name('settings-input.h'))
    text = source.read_text(encoding='utf-8')
    for anchor, replacement in (
        ('struct SettingsGadgets\n',
         '#define GAMELAUNCH_SETTINGS_GEOMETRY\n#include "settings-input.h"\n\nstruct SettingsGadgets\n'),
        ('\tupdateControls(window, &gadgets);\n\tULONG signals',
         '\tupdateControls(window, &gadgets);\n'
         '\tObject *controls[] = { gadgets.filter, (Object *)settingsButtons[SETTINGS_SAVE],\n'
         '\t\t(Object *)settingsButtons[SETTINGS_USE], (Object *)settingsButtons[SETTINGS_CANCEL],\n'
         '\t\tgadgets.titles, gadgets.smartSpaces, gadgets.useData, gadgets.showScreenshots, gadgets.shotSize,\n'
         '\t\tgadgets.showDetails };\n'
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
		FILE *snapshot = fopen("GameLaunchTest:title-storage.txt", "w");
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
        ('static void repositoryMessage', '#define GAMELAUNCH_REPOSITORY_GEOMETRY\n'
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
        ('GameLaunchNative', 'enum SavedListSaveResult saveResult = saveSavedList(savedList);',
         'attempts', 'saveResult == SAVED_LIST_WARN_PROTECTED || saveResult == SAVED_LIST_PROTECTED ? "P" : "W"'),
        ('GameLaunchNative', 'static void showError(struct Window *window, const char *message)\n{',
         'warning', 'message'),
        ('savedListFile', 'static BPTR acquireUpdate(const struct UpdateDrawer *update)\n{',
         'update', '"acquire"'),
    ):
        source = build / f'src/{name}.c'
        text = source.read_text(encoding='utf-8')
        if text.count(anchor) != 1:
            raise RuntimeError(f'Cannot attach the saved-list {log} observer')
        note = (f'\n\tFILE *observation = fopen("GameLaunchTest:saved-list-{log}.log", "a");'
                f'\n\tif (observation)\n\t{{\n\t\tfputs({value}, observation);'
                '\n\t\tfputc(\'\\n\', observation);\n\t\tfclose(observation);\n\t}')
        source.write_text(text.replace(anchor, anchor + note), encoding='utf-8')


def instrument_game_edit(build, workflow):
    source = build / 'src/nativeGameEdit.c'
    shutil.copyfile(TESTS / 'game-edit-input.h', source.with_name('game-edit-input.h'))
    text = source.read_text(encoding='utf-8').replace(
        'struct GameEditor\n', '#define GAMELAUNCH_GAME_EDIT_GEOMETRY\n#include "game-edit-input.h"\n\nstruct GameEditor\n', 1)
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


def instrument_preview(build):
    source = build / 'src/nativePreview.c'
    text = source.read_text(encoding='utf-8')
    record_state = r'''
static BOOL previewDrawn;

void recordPreviewState(const struct NativePreview *preview, const struct Window *window)
{
	FILE *out = fopen("GameLaunchTest:preview-state.txt", "w");
	if (!out)
		return;
	if (preview->area)
	{
		ULONG area = 0;
		GetAttr(SPACE_AreaBox, preview->area, &area);
		const struct IBox *box = (const struct IBox *)area;
		const char *kind = preview->bitmap ? "image" : preview->icon ? "icon" :
			preview->showFallback ? "default" : "missing";
		fprintf(out, "%s %d\nbox %d %d %d %d, picture %lu x %lu\n", kind,
			previewDrawn && strcmp(kind, "missing") != 0,
			box ? window->LeftEdge + box->Left : -1, box ? window->TopEdge + box->Top : -1,
			box ? box->Width : -1, box ? box->Height : -1,
			preview->showFallback ? preview->fallbackWidth : preview->pictureWidth,
			preview->showFallback ? preview->fallbackHeight : preview->pictureHeight);
	}
	else
		fputs("hidden 1\n", out);
	fclose(out);
}
'''
    for anchor, replacement in (
        ('#include <string.h>', '#include <stdio.h>\n#include <string.h>'),
        ('static struct GfxBase *GfxBase;', 'static struct GfxBase *GfxBase;\n' + record_state),
        ('\tif (!preview->area)\n\t\treturn;\n',
         '\tif (!preview->area)\n\t{\n\t\trecordPreviewState(preview, window);\n\t\treturn;\n\t}\n'),
        ('width, height, 0xc0);', 'width, height, 0xc0), previewDrawn = TRUE;'),
        ('bounds.MinY, IDS_NORMAL, borderless);', 'bounds.MinY, IDS_NORMAL, borderless), previewDrawn = TRUE;'),
        ('DoGadgetMethodA((struct Gadget *)preview->area, window, NULL, (Msg)&render);',
         'previewDrawn = FALSE;\n\tDoGadgetMethodA((struct Gadget *)preview->area, window, NULL, (Msg)&render);\n'
         '\trecordPreviewState(preview, window);'),
    ):
        if text.count(anchor) != 1:
            raise RuntimeError(f'Cannot attach the preview observer at {anchor!r}')
        text = text.replace(anchor, replacement)
    source.write_text(text, encoding='utf-8')

    source = build / 'src/GameLaunchNative.c'
    text = source.read_text(encoding='utf-8')
    anchor = 'static BOOL runWindow(struct NativeWindow *ui, struct NativeSession *session)\n{'
    if text.count(anchor) != 1:
        raise RuntimeError('Cannot observe previews at startup')
    declaration = 'extern void recordPreviewState(const struct NativePreview *preview, const struct Window *window);'
    details = '\tif (shown && game)\n\t\tupdateNativePreview(&ui->preview, ui->window, game);'
    if text.count(details) != 1:
        raise RuntimeError('Cannot observe an empty preview after the details pane is rebuilt')
    text = text.replace('static BOOL setDetailsVisible(', declaration + '\n\nstatic BOOL setDetailsVisible(', 1)
    text = text.replace(details, details + '\n\telse\n\t\trecordPreviewState(&ui->preview, ui->window);')
    source.write_text(text.replace(anchor,
        anchor + '\n\trecordPreviewState(&ui->preview, ui->window);'), encoding='utf-8')


def instrument_french_catalog(build):
    source = build / 'src/GameLaunchNative.c'
    text = source.read_text(encoding='utf-8')
    anchor = 'OC_BuiltInLanguage, "english", TAG_DONE'
    if text.count(anchor) != 1:
        raise RuntimeError('Cannot select French in the disposable native build')
    source.write_text(text.replace(anchor, r'OC_BuiltInLanguage, "english", OC_Language, "fran\347ais", TAG_DONE'),
                      encoding='utf-8')


def stage_french_catalog(shared, build):
    target = 'build/catalogs/french/GameLaunch.catalog'
    run(str(VBCC), str(build), 'make', '-f', 'Makefile.docker', target)
    destination = shared / 'Catalogs/français/GameLaunch.catalog'
    destination.parent.mkdir(parents=True)
    shutil.copyfile(build / target, destination)


def stage_native_package(build, shared, archive_path=None):
    archive = f'{PACKAGE_DRAWER}.lha'
    if archive_path is None:
        run(str(VBCC), str(build), 'make', '-f', 'Makefile.docker', 'release-native')
        archive_path = build / 'build' / archive
    shutil.copyfile(archive_path, shared / archive)
    return (f'C:LhA x GameLaunchTest:{archive} GameLaunchTest: >GameLaunchTest:unpack.log\n'
            'IF WARN\n  C:Echo FAIL >GameLaunchTest:result.txt\n  Quit 10\nENDIF\n')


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
        raise RuntimeError('The real repository scan needs the 200 extracted WHDLoad drawers')
    repositories = tuple(f'GameLaunchTest:{name}' for name in REAL_REPOSITORIES)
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


def app_input_commands(input_mode, capture, app_script='GameLaunchTest:run-native-app',
                       probe_log='>GameLaunchTest:probe.log'):
    return (f'C:Run >NIL: Execute {app_script}\n' + capture +
            f'GameLaunchTest:{input_mode} {probe_log}\n')


def core_suite_commands(capture):
    commands = []
    stop_on_error = 'IF WARN\n  C:Echo FAIL >GameLaunchTest:result.txt\n  Quit 10\nENDIF\n'
    for check in CORE_CHECKS:
        input_mode = 'native-input' if check == 'window' else f'native-input {check}'
        commands.append(
            f'C:Echo "Core check {check}" >>GameLaunchTest:probe.log\n' +
            app_input_commands(input_mode, capture if check == 'window' else '',
                               probe_log='>>GameLaunchTest:probe.log') + stop_on_error +
            'C:Wait 1\n'
            f'C:Rename GameLaunchTest:app-result.txt GameLaunchTest:{check}-app-result.txt\n' +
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
        stage_row_preferences(directory / 'rows.prefs', check)
        stage_app_script(shared, args.fault if index == 0 else None, case=check)

        output = f'GameLaunchTest:{check}/'
        fail_case = (f'C:Echo FAIL >{output}result.txt\n'
                     'C:Echo FAIL >GameLaunchTest:result.txt\n'
                     'Quit 10\n')
        stop_on_error = 'IF WARN\n' + fail_case + 'ENDIF\n'
        move_rows = ('IF EXISTS GameLaunchTest:rows.tsv\n'
                     f'C:Rename GameLaunchTest:rows.tsv {output}rows.tsv\n' + stop_on_error +
                     'ENDIF\n')
        # The app wrapper publishes its exit marker after closing the log and saved list.
        commands.append(
            f'C:Echo RUNNING >{output}result.txt\n'
            f'C:Copy {output}original.csv GameLaunchTest:gameslist.csv\n' + stop_on_error +
            f'C:Copy {output}rows.prefs ENVARC:{PREFERENCES_FILE}\n' + stop_on_error +
            app_input_commands(f'native-input {check}', capture if index == 0 else '',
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
            f'C:Copy GameLaunchTest:gameslist.csv {output}gameslist.csv\n' + stop_on_error +
            f'IF NOT EXISTS {output}app-result.txt\n' + fail_case + 'ENDIF\n'
            f'C:Echo PASS >{output}result.txt\n' + stop_on_error)
    return ''.join(commands)


def instrument_native_geometry(build):
    source = build / 'src/GameLaunchNative.c'
    anchor = 'static BOOL runWindow(struct NativeWindow *ui, struct NativeSession *session)\n{'
    recorder = '''static void recordNativeGeometry(const struct NativeWindow *ui)
{
	const struct Gadget *games = (const struct Gadget *)ui->list.games;
	const struct Gadget *search = (const struct Gadget *)ui->list.search;
	const struct Gadget *group = (const struct Gadget *)(ui->compact ? ui->list.group : ui->list.library);
	const struct Gadget *genre = (const struct Gadget *)(ui->compact ? ui->list.genreChooser : ui->list.genres);
	const struct Gadget *chipset = (const struct Gadget *)ui->list.chipsets;
	const struct Gadget *launch = (const struct Gadget *)ui->launch;
	FILE *file = fopen("GameLaunchTest:native-geometry.txt", "w");
	if (file)
	{
		fprintf(file, "%d %d %d %d %d %d %d %d %d\\n", ui->window->Width,
			games->LeftEdge, games->TopEdge, games->Width, games->Height,
			search->LeftEdge, search->TopEdge, search->Width, search->Height);
		fprintf(file, "%d %d %d %d %d %d %d %d %d\\n", ui->compact,
			group ? group->LeftEdge + group->Width / 2 : 0,
			group ? group->TopEdge : 0, group ? group->Height : 0,
			genre ? genre->LeftEdge + genre->Width / 2 : 0,
			genre ? genre->TopEdge : 0, genre ? genre->Height : 0,
			chipset->LeftEdge + chipset->Width / 2, chipset->TopEdge + chipset->Height / 2);
		fprintf(file, "%d %d\\n", launch->LeftEdge + launch->Width / 2,
			launch->TopEdge + launch->Height / 2);
		fprintf(file, "%d %d\\n",
			ui->list.columns[1].ci_Flags & CIF_FIXED ? ui->list.columns[1].ci_Width : 0,
			ui->list.columns[2].ci_Flags & CIF_FIXED ? ui->list.columns[2].ci_Width : 0);
		fclose(file);
	}
}

'''
    text = source.read_text(encoding='utf-8')
    wait = '\t\tif (Wait(windowSignal | SIGBREAKF_CTRL_C) & SIGBREAKF_CTRL_C)'
    if text.count(anchor) != 1 or text.count(wait) != 1:
        raise RuntimeError('Cannot attach the native layout observer')
    text = text.replace(anchor, recorder + anchor + '\n\tWORD observedWidth = -1, observedListHeight = -1;')
    text = text.replace(wait,
        '\t\tWORD listHeight = ((const struct Gadget *)ui->list.games)->Height;\n'
        '\t\tif (observedWidth != ui->window->Width || observedListHeight != listHeight)\n\t\t{\n'
        '\t\t\tobservedWidth = ui->window->Width;\n\t\t\tobservedListHeight = listHeight;\n'
        '\t\t\trecordNativeGeometry(ui);\n\t\t}\n' + wait)
    source.write_text(text, encoding='utf-8')


def stage_build(build, shared, plan):
    args, source = plan.options, plan.build
    if source.binary:
        shutil.copyfile(source.binary, shared / 'GameLaunch')
        return ''
    if source.archive:
        return stage_native_package(build, shared, source.archive)
    # Build from a fresh copy so cached objects and generated catalogs stay local to the run.
    build.mkdir()
    for name in ('src', 'assets'):
        shutil.copytree(ROOT / name, build / name,
                        ignore=shutil.ignore_patterns('*.o', 'GameLaunch_strings.h', '*.catalog'))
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
        instrument_preview(build)
    if args.packaged:
        shutil.copyfile(ROOT / 'scripts/package-release.sh', build / 'scripts/package-release.sh')
        shutil.copyfile(ROOT / 'LICENSE', build / 'LICENSE')
    if args.workflow == 'locale' and not args.packaged:
        instrument_french_catalog(build)
    if not args.packaged:
        instrument_native_geometry(build)
    (shared / 'source.sha256').write_text(source_fingerprint(build) + '\n', encoding='ascii')
    if args.workflow == 'locale' and not args.packaged:
        stage_french_catalog(shared, build)
    if args.packaged:
        return stage_native_package(build, shared)
    run(str(VBCC), str(build), 'make', '-f', 'Makefile.docker', source.target)
    shutil.copyfile(build / 'build/GameLaunch', shared / 'GameLaunch')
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
        packaged = args.packaged
        extract = stage_build(shared.parent / 'build', shared, plan)
        setup = ''
        if args.launch:
            setup = stage_launch(shared, args.launch, args.save_stats_on_exit, packaged, args.launch_rows,
                                 timed=args.time_launch, library=args.launch_library)
        elif args.workflow == 'real-repositories':
            (shared / 'gameslist.csv').touch()
            stage_real_repositories(shared)
        elif args.workflow in ('title-settings', 'title-storage'):
            (shared / 'gameslist.csv').touch()
        elif not packaged and plan.verification != 'search-suite':
            shutil.copyfile(args.fixture or FIXTURE, shared / 'gameslist.csv')
        saved = shared / 'gameslist.csv'
        if saved.exists():
            fingerprint = hashlib.sha256(saved.read_bytes()).hexdigest()
            print(f'Staged gameslist.csv SHA-256: {fingerprint}', flush=True)
        if plan.name in ROW_STEPS or plan.name == 'real-repositories':
            if plan.name == 'genre':
                shutil.copyfile(TESTS / 'fixtures/genre-names.txt', shared / 'genres')
            stage_row_preferences(shared / 'rows.prefs', plan.name)
            setup = f'C:Copy GameLaunchTest:rows.prefs ENVARC:{PREFERENCES_FILE}\n'
        if args.scan or plan.name == 'chipset':
            game = shared / SCAN_DRAWER / 'Fixture Game'
            game.mkdir(parents=True)
            (game / 'Space Test.slave').touch()
            (game / 'Space Test.slave.info').touch()
            metadata = ('title=OCS Pilot\nchipset=CDTV\n' if plan.name == 'chipset'
                        else 'title=Repository Fixture\n')
            (game / METADATA_FILE).write_text(metadata, encoding='ascii')
            # A scan of the requester's default drawer would register this extra title.
            (shared / 'Wrong Scope.slave').touch()
        if args.workflow == 'settings':
            (shared / 'settings.prefs').write_text('filter_use_enter=1\n', encoding='ascii')
            setup = f'C:Copy GameLaunchTest:settings.prefs ENVARC:{PREFERENCES_FILE}\n'
        if args.workflow == 'title-settings':
            drawer = shared / 'TitleFixture/FastLane'
            drawer.mkdir(parents=True)
            header = bytearray(72)
            header[36:44] = b'WHDLOADS'
            struct.pack_into('>H', header, 44, 10)
            struct.pack_into('>H', header, 68, 40)
            (drawer / 'Game.slave').write_bytes(header + b'Slave Header Title\0')
            (drawer / METADATA_FILE).write_text('title=Metadata Title\n', encoding='ascii')
            (shared / 'repos.prefs').write_text('GameLaunchTest:TitleFixture\n', encoding='ascii')
            (shared / 'settings.prefs').write_text('hide_screenshots=1\n', encoding='ascii')
            (shared / SCREENSHOT_FILE).write_bytes(solid_ilbm(160, 320))
            setup = f'C:Copy GameLaunchTest:settings.prefs ENVARC:{PREFERENCES_FILE}\n'
        if args.workflow == 'repositories':
            (shared / 'repos.prefs').write_text('BENCH:Games\nBENCH:Empty\nBENCH:Games\n', encoding='ascii')
            for name, title in (('Added', 'Added Repository Game'), ('Bench/Games', 'Existing Repository Game')):
                drawer = shared / name
                drawer.mkdir(parents=True)
                (drawer / 'Run.slave').touch()
                (drawer / METADATA_FILE).write_text(f'title={title}\n', encoding='ascii')
            (shared / 'Bench/Empty').mkdir()
            (shared / 'Typed').mkdir()
            (shared / 'repository.prefs').write_text(
                'use_metadata_title=1\nhide_screenshots=1\n', encoding='ascii')
            setup = ('C:Assign BENCH: GameLaunchTest:Bench\n'
                     'C:Assign RTEST: GameLaunchTest:Typed\n'
                     f'C:Copy GameLaunchTest:repository.prefs ENVARC:{PREFERENCES_FILE}\nC:CD GameLaunchTest:\n')
        if args.workflow in ('scan-repositories', 'title-storage'):
            for drawer, title in SAVED_REPO_GAMES:
                repository = shared / drawer
                repository.mkdir()
                (repository / 'Game.slave').touch()
                (repository / METADATA_FILE).write_text(f'title={title}\n', encoding='ascii')
            (shared / 'repos.prefs').write_text(
                'GameLaunchTest:First Repository\nGameLaunchTest:Missing Repository\nGameLaunchTest:Second Repository\n',
                encoding='ascii')
            if args.workflow == 'title-storage':
                (shared / 'title-storage.prefs').write_text(
                    'use_metadata_title=1\nhide_screenshots=1\nsave_stats_on_exit=0\n', encoding='ascii')
                setup = f'C:Copy GameLaunchTest:title-storage.prefs ENVARC:{PREFERENCES_FILE}\n'
        if args.workflow in ('game-edit', 'skipped-rows'):
            edits = shared / 'edits'
            edits.mkdir()
            for slave in ('focus.slave', 'old.slave', 'new.slave'):
                (edits / slave).touch()
            (edits / METADATA_FILE).write_text('by=Fixture Publisher\n', encoding='ascii')
            build_probe(shared, 'game-edit-fixture')
            shutil.copyfile(shared / 'game-edit-fixture', edits / 'extra')
            setup = ('GameLaunchTest:game-edit-fixture SETUP >GameLaunchTest:game-edit-setup.log\n'
                     'IF WARN\n  C:Echo FAIL >GameLaunchTest:result.txt\n  Quit 10\nENDIF\n')
        if args.workflow == 'skipped-rows':
            repository = shared / 'Protected Scan'
            repository.mkdir()
            (repository / 'Game.slave').touch()
            (repository / METADATA_FILE).write_text('title=scanned fixture\n', encoding='ascii')
            (shared / 'repos.prefs').write_text('GameLaunchTest:Protected Scan\n', encoding='ascii')
            (shared / 'skipped-rows.prefs').write_text(
                'use_metadata_title=1\nhide_screenshots=1\n'
                f'save_stats_on_exit={int(args.save_stats_on_exit)}\n', encoding='ascii')
            build_probe(shared, 'joystick-fixture')
            shutil.copyfile(shared / 'joystick-fixture', edits / 'extra')
            shutil.copyfile(ROOT / 'assets/GameLaunch.info', edits / 'extra.info')
            setup += f'C:Copy GameLaunchTest:skipped-rows.prefs ENVARC:{PREFERENCES_FILE}\n'
        if args.workflow == 'game-information':
            edits = shared / 'edits'
            edits.mkdir()
            (edits / 'focus.slave').touch()
            (edits / METADATA_FILE).write_text(
                'by=Fixture Publisher\nlemon=101\nhol=202\npouet=303\n', encoding='ascii')
            build_probe(shared, 'openurl-fixture')
            setup = ('GameLaunchTest:openurl-fixture SETUP\n'
                     'IF WARN\n  C:Echo FAIL >GameLaunchTest:result.txt\n  Quit 10\nENDIF\n')
        if args.workflow == 'hidden-genres':
            shutil.copyfile(TESTS / 'fixtures/genre-names.txt', shared / 'genres')
            edits = shared / 'edits'
            edits.mkdir()
            (edits / 'focus.slave').touch()
            (edits / 'old.slave').touch()
            repository = shared / 'Hidden Scan'
            repository.mkdir()
            (repository / 'Game.slave').touch()
            (repository / METADATA_FILE).write_text('title=scanned fixture\ngenre=Scanned Genre\n', encoding='ascii')
            (shared / 'repos.prefs').write_text('GameLaunchTest:Hidden Scan\n', encoding='ascii')
            (shared / 'hidden-genres.prefs').write_text(
                'hide_side_panel=1\nhide_screenshots=1\nuse_metadata_title=1\n', encoding='ascii')
            setup = f'C:Copy GameLaunchTest:hidden-genres.prefs ENVARC:{PREFERENCES_FILE}\n'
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
            (shared / SCREENSHOT_FILE).write_bytes(solid_ilbm(160, 128))
            (shared / 'Preview Image' / SCREENSHOT_FILE).write_bytes(solid_ilbm(160, 96))
            (shared / 'preview-replacement.iff').write_bytes(solid_ilbm(80, 64))
            (shared / 'Preview Small' / SCREENSHOT_FILE).write_bytes(solid_ilbm(16, 24))
            shutil.copyfile(files / 'GameLaunch.info', shared / 'Preview Icon/icon.info')
            (shared / 'preview.prefs').write_text(
                'hide_screenshots=0\nscreenshot_width=80\nscreenshot_height=64\n'
                'save_stats_on_exit=0\n', encoding='ascii')
            setup = f'C:Copy GameLaunchTest:preview.prefs ENVARC:{PREFERENCES_FILE}\n'
        if args.workflow in ('joystick', 'joystick-autosense'):
            build_probe(shared, 'joystick-fixture')
            shutil.copyfile(shared / 'joystick-fixture', shared / 'Joystick Game')
            shutil.copyfile(ROOT / 'assets/GameLaunch.info', shared / 'Joystick Game.info')
        if args.recover_save:
            stage_interrupted_save(shared, args.recover_save)
        if packaged:
            build_probe(shared, 'package-probe')
            language = {'locale': ' FRENCH', 'locale-de': ' GERMAN'}.get(args.workflow, '')
            install_data = (f'C:Copy GameLaunchTest:gameslist.csv GameLaunchTest:{PACKAGE_DRAWER}/gameslist.csv\n'
                            if args.launch else '')
            setup = (extract + install_data +
                     f'C:Assign GameLaunchApp: GameLaunchTest:{PACKAGE_DRAWER}\n'
                     f'GameLaunchTest:package-probe{language} >GameLaunchTest:package.log\n'
                     'IF WARN\n  C:Echo FAIL >GameLaunchTest:result.txt\n  Quit 10\nENDIF\n' +
                     setup)
        elif args.time_launch:
            setup = stage_timed_launch(shared) + setup
        elif args.launch:
            setup = 'C:Assign GameLaunchApp: GameLaunchTest:\n' + setup
        capture = ''
        if args.capture:
            build_probe(shared, 'snapshot-frame')
            capture = ('GameLaunchTest:snapshot-frame >GameLaunchTest:capture.log\n'
                       'IF WARN\n  C:Echo FAIL >GameLaunchTest:result.txt\n  Quit 10\nENDIF\n')
        driver, *parameters = plan.driver
        build_probe(shared, driver)
        desktop_start = packaged and args.workbench_start and not args.launch
        if plan.verification == 'search-suite':
            command = setup + stage_search_suite(shared, args, capture)
        else:
            if not args.time_launch:
                stage_app_script(shared, args.fault, args.workbench_start, packaged, desktop_start)
            if plan.verification == 'core-suite':
                command = setup + core_suite_commands(capture)
            else:
                command = setup + app_input_commands(' '.join((driver, *parameters)), capture)
        if args.workflow in ('game-edit', 'skipped-rows'):
            command += ('IF WARN\n  C:Echo FAIL >GameLaunchTest:result.txt\n  Quit 10\nENDIF\n'
                        'GameLaunchTest:game-edit-fixture VERIFY >>GameLaunchTest:probe.log\n')
        if args.workflow == 'repositories':
            command += ('IF WARN\n  C:Echo FAIL >GameLaunchTest:result.txt\n  Quit 10\nENDIF\n'
                        'C:Wait 1\n'
                        'C:Rename GameLaunchTest:app-result.txt GameLaunchTest:first-app-result.txt\n'
                        'C:Run >NIL: Execute GameLaunchTest:run-native-app\n'
                        'GameLaunchTest:native-input repositories-restart >>GameLaunchTest:probe.log\n')
        if args.workflow == 'title-settings':
            command += ('IF WARN\n  C:Echo FAIL >GameLaunchTest:result.txt\n  Quit 10\nENDIF\n'
                        'C:Wait 1\n'
                        'C:Rename GameLaunchTest:app-result.txt GameLaunchTest:first-app-result.txt\n'
                        'C:Delete GameLaunchTest:preview-state.txt QUIET\n'
                        'C:Run >NIL: Execute GameLaunchTest:run-native-app\n'
                        'GameLaunchTest:native-input title-settings-restart >>GameLaunchTest:probe.log\n')
    else:
        driver, = plan.driver
        build_probe(shared, driver)
        command = f'GameLaunchTest:{driver} >GameLaunchTest:probe.log\n'

    (shared / 'run').write_text(
        'FailAt 21\n'
        'C:Version >GameLaunchTest:version.txt\n'
        + command +
        'IF WARN\n'
        '  C:Echo FAIL >GameLaunchTest:result.txt\n'
        'ELSE\n'
        '  C:Echo PASS >GameLaunchTest:result.txt\n'
        'ENDIF\n', encoding='ascii')


def read_rows(shared):
    rows = {}
    for line in (shared / 'rows.tsv').read_text(encoding='latin-1').splitlines():
        try:
            stage, genre, chipset, count, *titles = line.split('\t')
            if int(count) != len(titles):
                raise ValueError('row count')
            rows[stage] = (int(genre), int(chipset), titles)
        except ValueError as exc:
            raise RuntimeError(f'Invalid row trace in {shared}: {line!r}') from exc
    return rows


def verify_rows(shared, name):
    steps = ROW_STEPS[name]
    rows = read_rows(shared)
    for stage, (genre, chipset, titles) in steps.items():
        if stage not in rows:
            raise RuntimeError(f'{stage}: GameLaunch did not record a row list')
        actual_genre, actual_chipset, actual_titles = rows[stage]
        if (actual_genre, actual_chipset) != (genre, chipset):
            raise RuntimeError(f'{stage}: expected (genre, chipset) {(genre, chipset)}, '
                               f'GameLaunch recorded {(actual_genre, actual_chipset)}')
        for row, (expected, observed) in enumerate(zip_longest(titles, actual_titles), 1):
            if expected != observed:
                raise RuntimeError(f'{stage}, row {row}: expected {expected!r}, GameLaunch {observed!r}')
    print(f'PASS: GameLaunch matched all {len(steps)} {name} states')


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
                    raise RuntimeError('Launcher command returned a failure status')
                verify_unchanged_saved_list(case / 'original.csv', case / 'gameslist.csv')
                verify_rows(case, name)
                outcome = 'PASS'
            except (OSError, RuntimeError) as exc:
                outcome = 'FAIL'
                error = str(exc)
                failures.append(f'{name}: {error}')
        (case / 'result.json').write_text(
            json.dumps({'outcome': outcome, 'error': error}) + '\n', encoding='utf-8')

    if failures:
        raise RuntimeError('\n'.join(failures))


def parse_options(argv):
    parser = argparse.ArgumentParser(description=__doc__,
                                     epilog='Use "smoke.py prune --help" to clean up past runs.')
    parser.add_argument('--native', action='store_true', help='run GameLaunch through its ReAction UI')
    scenario = parser.add_mutually_exclusive_group()
    scenario.add_argument('--launch', choices=LAUNCH_TARGETS, help='launch a fixture with GameLaunch')
    parser.add_argument('--time-launch', action='store_true', help='measure Return to WHDLoad fixture entry')
    launch_workload = parser.add_mutually_exclusive_group()
    launch_workload.add_argument('--launch-rows', type=int, choices=LAUNCH_BENCH_ROWS,
                                 help='synthetic timed launch library size (default: 203)')
    launch_workload.add_argument('--launch-library', type=Path,
                                 help='real 203-game CSV to stage with one dispatch record')
    parser.add_argument('--launch-profile', type=Path, help='trusted local timed launch IDE profile template')
    parser.add_argument('--launch-image', type=Path, help='timed launch IDE image')
    parser.add_argument('--launch-binary', type=Path, help='timed launch CPU-specific GameLaunch executable')
    parser.add_argument('--launch-machine', choices=('a1200-68020', 'a600-68000', 'a600-68000-constrained'),
                        help='timed launch machine (default: a1200-68020)')
    parser.add_argument('--save-stats-on-exit', action='store_true',
                        help='check deferred saving instead of saving before launch')
    parser.add_argument('--workbench-start', action='store_true',
                        help='start the launcher from its Workbench tool icon')
    parser.add_argument('--fixture', type=Path, help='override the native gameslist.csv fixture')
    parser.add_argument('--packaged', action='store_true',
                        help='install the native archive in a disposable guest with MUI disabled')
    parser.add_argument('--archive', type=Path, help='test an existing native release archive')
    parser.add_argument('--base-32', type=Path,
                        help='directory containing baseline.hdf and baseline.uae for stock AmigaOS 3.2')
    parser.add_argument('--capture', action='store_true', help='save the launcher window image in the run directory')
    parser.add_argument('--keep-artifacts', action='store_true',
                        help='keep the disposable disk, build, and staged repository copies')
    scenario.add_argument('--close-gadget', action='store_true', help='exit GameLaunch via its close gadget')
    scenario.add_argument('--scan', action='store_true', help='scan a synthetic repository through ASL')
    scenario.add_argument('--sort', action='store_true', help='verify column header sorting')
    scenario.add_argument('--favourites', action='store_true', help='verify Favourites with search and sorting')
    scenario.add_argument('--play-history', action='store_true', help='verify Last, Most and Never Played')
    scenario.add_argument('--hidden', action='store_true', help='verify the native hidden-only menu')
    scenario.add_argument('--workflow', choices=('core-suite', 'search-suite', 'settings', 'title-settings',
                                                 'repositories', 'keyboard',
                                                 'game-edit', 'skipped-rows', 'hidden-genres', 'preview',
                                                 'joystick', 'joystick-autosense', 'locale', 'locale-de',
                                                 'scan-repositories', 'title-storage', 'desktop',
                                                 'game-information', 'real-repositories',
                                                 'real-icon', 'real-whdload', *ROW_FIXTURES),
                          help='verify a native editing or input workflow')
    parser.add_argument('--fault', choices=('app-exit', 'changed-fixture', 'whdload-no-filelog'),
                        help='deliberately trip a native smoke test assertion')
    parser.add_argument('--recover-save', choices=['drawer', 'staged', 'backup', 'promoted'],
                        help='stage an interrupted save before a scan')
    args = parser.parse_args(argv)
    if args.archive and not (args.packaged and args.native):
        parser.error('--archive requires --packaged with --native')
    if args.archive and not args.archive.is_file():
        parser.error('--archive must name an existing file')
    if args.capture and not args.native:
        parser.error('--capture requires --native')
    if args.packaged and (not args.native or
                          any((args.fixture, args.fault, args.close_gadget, args.scan, args.sort,
                               args.favourites, args.play_history, args.hidden)) or
                          args.workflow not in (None, 'locale', 'locale-de')):
        parser.error('--packaged supports native startup, launch and locale')
    if args.workflow == 'locale-de' and not args.packaged:
        parser.error('--workflow locale-de requires --packaged')
    package_startup = args.native and args.packaged and not (args.launch or args.workflow)
    if args.base_32 and not package_startup:
        parser.error('--base-32 requires --native --packaged without a launch or workflow option')
    if args.fault == 'whdload-no-filelog' and args.workflow != 'real-whdload':
        parser.error('--fault whdload-no-filelog requires --workflow real-whdload')
    if args.workflow == 'real-whdload' and args.fault not in (None, 'whdload-no-filelog'):
        parser.error('--workflow real-whdload supports only the whdload-no-filelog fault')
    if not args.native and (args.fixture or args.fault or args.close_gadget or args.scan or
                            args.launch or args.sort or args.favourites or args.play_history or args.hidden or
                            args.workflow):
        parser.error('native scenarios and fixture or fault overrides require --native')
    if (args.launch or args.sort or args.favourites or args.play_history) and (args.fixture or args.fault):
        parser.error('--launch, --sort, --favourites and --play-history use their own fixtures')
    if args.fixture and args.workflow in (*ROW_FIXTURES, 'search-suite', 'real-repositories'):
        parser.error(f'--workflow {args.workflow} uses its own fixture')
    if args.recover_save and not args.scan:
        parser.error('--recover-save requires --scan')
    if args.save_stats_on_exit and not (args.launch or args.workflow == 'skipped-rows'):
        parser.error('--save-stats-on-exit requires a launch scenario')
    if args.workbench_start and not (args.launch or package_startup):
        parser.error('--workbench-start requires a launch scenario or --native --packaged startup')
    launch_inputs = (args.launch_profile, args.launch_image, args.launch_binary)
    if args.time_launch:
        if args.launch != 'whdload' or args.packaged or args.workbench_start:
            parser.error('--time-launch requires an unpackaged --native --launch whdload shell run')
        if not all(path and path.is_file() for path in launch_inputs):
            parser.error('--time-launch requires existing --launch-profile, --launch-image and --launch-binary files')
        from bench import DEFAULT_MACHINE
        args.launch_machine = args.launch_machine or DEFAULT_MACHINE
        try:
            render_launch_profile(args.launch_profile.read_bytes().decode('cp1252'), 'disk', 'control',
                                  args.launch_machine)
            launch_binary_record(args.launch_binary, args.launch_machine)
            if args.launch_library:
                real_launch_csv(args.launch_library.read_bytes())
        except (OSError, ValueError) as exc:
            parser.error(str(exc))
        args.launch_rows = REAL_LAUNCH_ROWS + 1 if args.launch_library else args.launch_rows or LAUNCH_BENCH_ROWS[0]
    elif any((*launch_inputs, args.launch_machine, args.launch_rows, args.launch_library)):
        parser.error('--launch-profile, --launch-image, --launch-binary, --launch-machine, --launch-rows '
                     'and --launch-library require --time-launch')
    else:
        args.launch_rows = 2
    args.baseline = args.base_32 or BASE
    return args


def main():
    if sys.argv[1:2] == ['prune']:
        prune_runs(sys.argv[2:])
        return
    args = parse_options(sys.argv[1:])
    plans = plan_scenarios(args)
    baseline_inputs = tuple(args.baseline / f'baseline.{suffix}' for suffix in ('hdf', 'uae'))
    for path in (XDFTOOL,) if args.time_launch else (XDFTOOL, *baseline_inputs):
        if not path.is_file():
            raise RuntimeError(f'Missing prerequisite: {path}; see CONTRIBUTING.md#winuae-tests')
    check_guest_tools(plans, args.launch_image if args.time_launch else baseline_inputs[0])
    inputs = (args.fixture, args.baseline, args.archive, args.launch_image, args.launch_profile, args.launch_binary,
              args.launch_library)
    with runner_lock():
        remove_old_runs(inputs)
        try:
            run_scenarios(args, plans)
        finally:
            remove_old_runs(inputs)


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
    # Only the game edit workflow boots a second guest, to reopen the saved edits.
    work = Path(tempfile.mkdtemp(prefix=f'scenario-{args.workflow}-', dir=BASE))
    members = []
    failure = None
    try:
        run_plans(plans, members)
        print('PASS: GameLaunch reopened the edited CSV without changing its bytes')
    except BaseException as exc:
        failure = exc
        raise
    finally:
        write_run_result(work, {'kind': 'scenario', 'scenario': args.workflow, 'members': members}, failure)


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
            logs = ['version.txt', 'probe.log', 'app.log', 'launch-setup.log',
                    'package.log', 'capture.log', 'unpack.log']
            if plan.verification == 'search-suite':
                logs.extend(f'{case}/{name}' for case in SEARCH_CHECKS for name in ('probe.log', 'app.log'))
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
    built_from_checkout = source.frontend == 'native' and not (source.archive or source.binary)
    version = shared / 'version.txt'
    inputs = shared / 'source.sha256'
    archive = shared / f'{PACKAGE_DRAWER}.lha'
    binary = shared / PACKAGE_DRAWER / 'GameLaunch' if archive.is_file() else shared / 'GameLaunch'
    report = {
        'kind': 'guest',
        'scenario': plan.name,
        'frontend': source.frontend,
        'driver': plan.driver,
        'checkout_revision': checkout,
        'native_source_dirty': source_dirty if built_from_checkout else None,
        'app_revision': checkout if built_from_checkout else None,
        'cleanup_error': str(cleanup_error) if cleanup_error is not None else None,
    }
    metadata_failure = None
    if source.binary:
        errors = collect_launch_metadata(plan.options, shared, report)
        if failure is None:
            if errors:
                metadata_failure = RuntimeError('Incomplete timed launch metadata: ' + ', '.join(errors))
            else:
                report['launch_timing']['qualification'] = 'local-fixture'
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
        if not source.binary:
            report['binary_sha256'] = hashlib.sha256(binary.read_bytes()).hexdigest() if binary.is_file() else None
        tools = shared / 'guest-tools.txt'
        report['guest_tools'] = (dict(line.split(' ', 1) for line in tools.read_text().splitlines())
                                 if tools.is_file() else None)
    except (OSError, ValueError) as exc:
        report['artifact_error'] = str(exc)
    write_run_result(work, report, failure if failure is not None else metadata_failure)
    if metadata_failure is not None:
        raise metadata_failure


def require_launch_fields(record, **fields):
    if not isinstance(record, dict):
        raise ValueError('expected a JSON object')
    for key, expected in fields.items():
        value = record.get(key)
        if expected is SHA256_HEX:
            valid = isinstance(value, str) and SHA256_HEX.fullmatch(value)
        else:
            valid = type(value) is expected and value != ''
        if not valid:
            raise ValueError(f'missing or invalid {key}')


def real_launch_workload(shared):
    source = (shared / REAL_LAUNCH_SOURCE).read_bytes()
    if (shared / 'gameslist.csv').read_bytes() != real_launch_csv(source):
        raise ValueError('Staged real launch CSV does not match the original records and dispatch fixture')
    return {'id': REAL_LAUNCH_WORKLOAD, 'rows': REAL_LAUNCH_ROWS + 1, 'fixture_rows': 1,
            'padding_rows': 0, 'real_rows': REAL_LAUNCH_ROWS,
            'source_csv_sha256': hashlib.sha256(source).hexdigest(), 'dispatch_title': REAL_LAUNCH_TITLE}


def launch_workload(args, shared):
    if args.launch_library:
        return real_launch_workload(shared)
    return {'id': LAUNCH_BENCH_WORKLOAD, 'rows': args.launch_rows,
            'fixture_rows': 2, 'padding_rows': args.launch_rows - 2}


def read_launch_inputs(path, args):
    from bench import MACHINES, RECORDED_SETTINGS

    inputs = json.loads(path.read_text(encoding='ascii'))
    require_launch_fields(inputs, machine=dict, binary=dict, workload=dict, fixtures_sha256=dict,
                          image_sha256=SHA256_HEX, profile_sha256=SHA256_HEX, emulator_sha256=SHA256_HEX)
    machine, binary, workload = (inputs[key] for key in ('machine', 'binary', 'workload'))
    require_launch_fields(machine, name=str, cpu=str, profile_settings=dict)
    require_launch_fields(binary, cpu=str, revision=str, sha256=SHA256_HEX)
    require_launch_fields(workload, id=str, rows=int, fixture_rows=int, padding_rows=int)
    require_launch_fields(inputs['fixtures_sha256'], **dict.fromkeys(LAUNCH_BENCH_FILES, SHA256_HEX))
    expected = MACHINES[args.launch_machine]
    cpu = expected['cpu_model']
    if (machine['name'] != args.launch_machine or machine['cpu'] != cpu or
            binary['cpu'] != cpu or any(machine['profile_settings'].get(key) != expected[key]
                                       for key in RECORDED_SETTINGS if key in expected)):
        raise ValueError('machine and binary metadata must match the timed launch profile')
    if not recorded_launch_revision(binary['revision']):
        raise ValueError('binary metadata must include a recorded GameLaunch source revision')
    expected_workload = launch_workload(args, path.parent)
    if any(workload.get(key) != value for key, value in expected_workload.items()):
        raise ValueError('workload metadata must match the timed launch workload')
    if args.launch_library and inputs['fixtures_sha256']['gameslist.csv'] != hashlib.sha256(
            path.with_name('gameslist.csv').read_bytes()).hexdigest():
        raise ValueError('CSV metadata must match the staged real launch fixture')
    return inputs


def read_launch_timing(path, args):
    timing = json.loads(path.read_text(encoding='ascii'))
    require_launch_fields(timing, rows=int, save_stats_on_exit=bool,
                          frequency_hz=int, start=int, entry=int, ticks=int, milliseconds=float,
                          before_sha256=SHA256_HEX, dispatch_sha256=SHA256_HEX, after_sha256=SHA256_HEX)
    if timing['rows'] != args.launch_rows or timing['save_stats_on_exit'] != args.save_stats_on_exit:
        raise ValueError('timing metadata must match the timed launch workload and save mode')
    if (not 0 < timing['frequency_hz'] < 2**32 or not 0 <= timing['start'] < timing['entry'] < 2**64 or
            not 0 < timing['ticks'] == timing['entry'] - timing['start'] or
            timing['milliseconds'] != timing['ticks'] * 1000 / timing['frequency_hz']):
        raise ValueError('invalid timed launch E-clock metadata')
    timing.pop('qualification', None)
    return timing


def collect_launch_metadata(args, shared, report):
    report.update(build_origin='external-binary', binary_sha256=None)
    errors = {}
    for name, read_record in (('inputs', read_launch_inputs), ('timing', read_launch_timing)):
        path = shared / f'launch-{name}.json'
        try:
            report[f'launch_{name}'] = read_record(path, args)
        except (OSError, ValueError, RecursionError) as exc:
            errors[name] = f'{path.name}: {exc}'
    if 'launch_inputs' in report:
        binary = report['launch_inputs']['binary']
        report.update(app_revision=binary['revision'], binary_sha256=binary['sha256'])
    if errors:
        report['launch_metadata_errors'] = errors
    return errors


def write_json_record(path, record):
    stream = tempfile.NamedTemporaryFile(mode='w', encoding='ascii', dir=path.parent,
                                         prefix=f'.{path.name}.', delete=False)
    temporary = Path(stream.name)
    try:
        with stream:
            stream.write(json.dumps(record, indent=2) + '\n')
        temporary.replace(path)
    finally:
        temporary.unlink(missing_ok=True)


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
    if args.workflow == 'real-repositories':
        for name in REAL_REPOSITORIES:
            copy = work / 'shared' / name
            if copy.exists():
                shutil.rmtree(copy)


def install_launch_fixture(disk, shared):
    keep_real = ('rename', 'C/WHDLoad', 'C/Real-WHDLoad', '+') if disk_has(disk, 'C/WHDLoad') else ()
    disk_tool(disk, *keep_real, 'write', str(shared / 'launch-fixture'), 'C/WHDLoad')


def recorded_launch_revision(revision):
    return LAUNCH_REVISION.fullmatch(revision) and revision.lower() not in ('unrecorded', 'unknown')


def launch_binary_record(binary, machine):
    from bench import MACHINES

    expected_cpu = MACHINES[machine]['cpu_model']
    data = binary.read_bytes()
    builds = set(re.findall(rb'%s (680[0-9]0)\n%s: ([^\x00\r\n]*)\n\n', data))
    if len(builds) != 1:
        raise ValueError(f'{binary} must embed one GameLaunch build CPU and source revision')
    cpu_bytes, revision_bytes = builds.pop()
    cpu = cpu_bytes.decode('ascii')
    if cpu != expected_cpu:
        raise ValueError(f'{binary} must identify itself as a {expected_cpu} GameLaunch build (found {cpu})')
    revision = revision_bytes.decode('ascii', errors='replace')
    if not recorded_launch_revision(revision):
        raise ValueError(f'{binary} must embed a recorded GameLaunch source revision')
    return {'cpu': cpu, 'revision': revision, 'sha256': hashlib.sha256(data).hexdigest()}


def render_launch_profile(template, disk, shared, machine):
    from bench import profile_settings, render_profile

    profile = render_profile(template, disk, shared, machine)
    settings = profile_settings(profile)
    disk_geometry = '0,0,0,512,0,,ide0_mainboard'
    quoted_disk = disk.replace('\\', '\\\\')
    control_mount = f'rw,CTL:GameLaunchTest:{shared},0'
    mounts = {'hardfile2': f'rw,:{disk},{disk_geometry}',
              'uaehf0': f'hdf,rw,:"{quoted_disk}",{disk_geometry}',
              'filesystem2': control_mount, 'uaehf1': f'dir,{control_mount}'}
    for key, value in mounts.items():
        if settings[key] != [value]:
            raise ValueError(f'{key} must mount only the disposable launch disk or control directory')
    for key, values in settings.items():
        if key in (*LAUNCH_HOST_HOOKS, 'lua') and any(values):
            raise ValueError(f'The timed launch profile must not enable host execution via {key}')
        if (re.fullmatch(r'(?:floppy|diskimage|cdimage)\d+|uaehf\d+_root|flash_file|rtc_file|statefile(?:_quit)?', key)
                and any(values)):
            raise ValueError(f'The timed launch profile must not mount external media via {key}')
    # Disabling CD slot zero also disables the remaining native CD slots in WinUAE.
    overrides = dict.fromkeys((*LAUNCH_HOST_MOUNTS, 'scsi'), 'false')
    overrides.update(dict.fromkeys(LAUNCH_HOST_HOOKS, ''))
    overrides['cdimage0'] = ',disabled'
    lines = [line for line in profile.splitlines()
             if line.partition('=')[0].strip().lower() not in overrides]
    lines.extend(f'{key}={value}' for key, value in overrides.items())
    return '\n'.join(lines) + '\n'


def prepare_launch_image(args, work, shared, disk):
    from bench import copy_image, emulator_hash, install_startup, machine_record, profile_settings, sha256

    binary = launch_binary_record(shared / 'GameLaunch', args.launch_machine)
    template_bytes = args.launch_profile.read_bytes()
    template = template_bytes.decode('cp1252')
    profile = render_launch_profile(template, windows_path(disk), windows_path(shared), args.launch_machine)
    config = work / 'test.uae'
    config_win = windows_path(config)
    if ' ' in config_win:
        raise RuntimeError('Test workspace path contains spaces; adjust argument quoting first')
    config.write_bytes(profile.encode('cp1252'))
    for name in LAUNCH_BENCH_ASSETS:
        shutil.copyfile(ROOT / 'assets' / name, shared / name)
    machine = machine_record(template, args.launch_machine)
    settings = profile_settings(template)
    machine['profile_settings'].update({key: settings[key][-1]
                                        for key in ('cpuboard_settings', 'cpuboardmem1_size', 'cpuboardmem2_size')
                                        if key in settings})
    inputs = {'machine': machine, 'binary': binary, 'image_sha256': sha256(args.launch_image),
              'profile_sha256': hashlib.sha256(template_bytes).hexdigest(), 'emulator_sha256': emulator_hash(),
              'workload': launch_workload(args, shared),
              'fixtures_sha256': {name: sha256(shared / name) for name in LAUNCH_BENCH_FILES}}

    copy_image(args.launch_image, disk, inputs['image_sha256'])
    install_startup(disk, work / 'startup-sequence')
    directory = LAUNCH_BENCH_DRAWER.split(':', 1)[1]
    commands = ['open', 'part=0', '+', 'makedir', directory]
    for name in ('GameLaunch', 'gameslist.csv', *LAUNCH_BENCH_ASSETS):
        commands.extend(('+', 'write', str(shared / name), f'{directory}/{name}'))
    disk_tool(disk, *commands)
    install_launch_fixture(disk, shared)
    write_json_record(shared / 'launch-inputs.json', inputs)
    return config_win


def prepare_guest(plan, work, shared):
    args = plan.options
    stage_test(shared, plan)
    disk = work / 'test.hdf'
    if args.time_launch:
        return prepare_launch_image(args, work, shared, disk)
    shutil.copyfile(args.baseline / 'baseline.hdf', disk)
    stage_guest_tools(disk, shared, args)
    if args.packaged:
        if disk_has(disk, 'Expansion/MUI'):
            disk_tool(disk, 'delete', 'Expansion/MUI', 'all')
        if args.workflow in ('locale', 'locale-de'):
            stage_locale_preferences(disk, work, 'german' if args.workflow == 'locale-de' else 'french')
    if args.launch:
        install_launch_fixture(disk, shared)
    startup = work / 'startup-sequence'
    disk_tool(disk, 'read', 'S/Startup-Sequence', str(startup))
    data = startup.read_bytes()
    marker = b'\nLoadWB\n'
    if data.count(marker) != 1:
        raise RuntimeError('Baseline startup sequence does not contain exactly one LoadWB line')
    startup.write_bytes(data.replace(marker, marker +
        b'C:Wait 3\nIF EXISTS GameLaunchTest:run\n  Execute GameLaunchTest:run\nEndIF\n'))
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
    lines.extend([f'filesystem2=rw,DH1:GameLaunchTest:{shared_win},0',
                  f'uaehf1=dir,rw,DH1:GameLaunchTest:{shared_win},0'])
    config = work / 'test.uae'
    config.write_text('\n'.join(lines) + '\n', encoding='cp1252')
    config_win = windows_path(config)
    # Paths generated under LOCALAPPDATA contain no spaces in this setup.
    if ' ' in config_win or ' ' in shared_win:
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
                raise RuntimeError('Launcher command returned a failure status')
        if value == 'PASS':
            if args.base_32:
                version = (shared / 'version.txt').read_text().strip()
                if version != 'Kickstart 47.96, Workbench 47.2':
                    raise RuntimeError(f'Wrong base 3.2 guest version: {version}')
            if plan.verification in ('app', 'core-suite'):
                verify_saved_list(shared, args)
            if args.workflow in ROW_STEPS:
                verify_rows(shared, args.workflow)
            print('Result: PASS')
            return True
        return False

    timeout = 240 if args.time_launch else 120
    guest.wait(marker_ready, timeout, 1,
               early_exit='WinUAE exited before the guest test completed',
               timeout_error=TimeoutError(f'WinUAE did not produce a result within {timeout} seconds'))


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
