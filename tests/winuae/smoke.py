#!/usr/bin/env python3
"""Build and run native AmigaOS smoke tests on an isolated WinUAE disk."""
import argparse
from collections import Counter
from contextlib import contextmanager
import csv
import fcntl
import filecmp
import hashlib
from io import StringIO
import json
from itertools import zip_longest
import os
from pathlib import Path, PureWindowsPath
import re
import shutil
import signal
import struct
import subprocess
import sys
import tempfile
from threading import current_thread, main_thread
import time

from product_identity import APP_DISPLAY_NAME, APP_FILE_STEM, APP_PREFERENCES_FILE
from compact_snapshot import MAGIC as SNAPSHOT_MAGIC, PREVIOUS, STAGED, TEXT_CAPACITY, UPDATE_DRAWER, decode_snapshot, encode_snapshot
from scenarios import CHOICE_LOCALES, FIXTURE, ROW_FIXTURES, SEARCH_CHECKS, TESTS, plan_scenarios
from benchmark_rows import (SNAPSHOT_FILE, EMPTY_SNAPSHOT, RECORD_TOOL_TIMEOUT, SNAPSHOT_MARKER, build_csv_record_tool,
                            dump_records, normalized_snapshot, record_rows, verify_csv_framing)

ROOT = Path(__file__).resolve().parents[2]
TOOLS = Path(os.environ.get('AMITOOLS_DIR', Path.home() / '.local/share/amiga-test-tools/amitools'))
XDFTOOL = TOOLS / 'bin/xdftool'
BASE = Path(os.environ.get('WINUAE_BASE', Path.home() / '.local/share/amiga-test-tools/winuae')).expanduser()
RUN_MARKER = '.launcher-smoke-run'
RUN_MARKER_CONTENT = b'launcher WinUAE smoke run\n'
KEEP_MARKER = '.keep-artifacts'
RUN_RETENTION_DAYS = 7
RUN_RETENTION_LIMIT = 5
UI_BENCH_RETENTION_LIMIT = 20
RUN_NAME = re.compile(r'(run|suite|ui-bench|scan-bench|scan-ide-calibration|scenario-[a-z0-9-]+)-[a-z0-9_]{8}')
BUILT = {}
GUEST_TOOLS = Path(os.environ.get('WINUAE_GUEST_TOOLS', BASE / 'guest-tools')).expanduser()
EXE = os.environ.get('WINUAE_EXE', r'C:\Program Files\WinUAE\winuae64.exe')
TOOLCHAIN = ROOT / 'scripts/run-toolchain.sh'
CORE_CHECKS = ('window', 'close', 'keyboard', 'hidden')
PACKAGE_DRAWER = APP_FILE_STEM
WORKBENCH_ICON = ROOT / 'assets/launcher.info'
CATALOG_FILENAME = f'{PACKAGE_DRAWER}.catalog'
ARCHIVE_FILENAME = f'{PACKAGE_DRAWER}.lha'
PREFERENCES_FILE = APP_PREFERENCES_FILE
SCREENSHOT_FILE = 'preview.iff'
SAVED_LIST_UPDATE_DRAWER = UPDATE_DRAWER
SAVED_LIST_TRACE_FAILURE = 'FAIL: could not record a saved-list attempt'
METADATA_IMPORT_WORKFLOWS = ('metadata-import', 'metadata-import-one')
# Per path, fields that reach consensus; None means the field must remain as saved.
METADATA_IMPORT_VALUES = {
    'LauncherTest:AbandonedPlaces_v1.3_1000/AbandonedPlaces/AbandonedPlaces.slave':
        ('Adventure / 3D', 1992, 2, 'AGA', 'Electronic Zoo', 'ArtGame'),
    'LauncherTest:PublisherSolo_v1.0_1000/PublisherSolo/Run.slave':
        ('Action / Carnival', 1990, 1, 'ECS', 'Publisher Co', ''),
    'LauncherTest:DeveloperSolo_v1.0_1000/DeveloperSolo/Run.slave':
        ('Adventure / Action', 1994, 4, 'AGA', '', 'Developer Studio'),
    'LauncherTest:A/Agony/Agony.slave':
        ('Action / Shooter / Horizontal', 1992, 1, 'ECS', 'Psygnosis', 'Art & Magic'),
    'LauncherTest:c/CHUCKROCK/chuckrock.Slave': ('Platform / Action', 1994, 1, 'ECS', 'Core Design', 'Core Design'),
    'LauncherTest:S/Superfrog_v1.9_0035/Superfrog/Superfrog.slave':
        ('Platform / Action', 1993, 1, 'ECS', 'Team 17', 'Team 17'),
    'LauncherTest:A/AddamsFamily/AddamsFamily.Slave':
        ('Platform / Action', 1992, 1, 'ECS', 'Ocean Software', 'Ocean Software'),
    'LauncherTest:T/Twin/Twin.slave': (None, None, None, 'OCS', 'Twin Co', None),
    'LauncherTest:0_9/3DGalax/3DGalax.Slave': ('Action / Shooter / 3D', 1988, 1, 'OCS', 'Gremlin Graphics', 'Gremlin Graphics'),
}
GAME_DATA_BACKUP_WORKFLOWS = ('game-data-backup', 'game-data-backup-empty')
GAME_DATA_BACKUP_FILENAME = f'{PACKAGE_DRAWER}_Backup.csv'
GAME_DATA_BACKUP_MARKER = b'GameRunWB game data 1\n'
GAME_DATA_BACKUP_RESULTS = 'game-data-backup-results.txt'
GAME_DATA_RESTORE = 'game-data-restore'
GAME_DATA_RESTORE_RESULTS = 'game-data-restore-results.txt'
GAME_DATA_RESTORE_FILES = {'Restore.csv': 'backup', 'Wrong.csv': 'wrong', 'Broken.csv': 'broken', 'Extra.csv': 'extra'}
LOCATION_REMOVAL = 'location-removal'
LOCATION_REMOVAL_GAMES = (('Gone/GoneGame', 'Gone Game'), ('Keep/KeptGame', 'Kept Game'))
LIBRARY_SNAPSHOTS = 'library-snapshots'
GEOMETRY_OBSERVER_LOG = 'geometry-observer.log'
PACKAGE_CATALOGS = {
    'french': 'français', 'german': 'deutsch', 'greek': 'greek',
    'italiano': 'italiano', 'portuguese': 'português', 'turkish': 'türkçe',
}
LOCALE_WORKFLOWS = {'locale': 'french', 'locale-de': 'german'}
WORKFLOWS = (
    'core-suite', 'search-suite', 'settings', 'repositories', 'scan-outcomes', 'keyboard', 'game-edit',
    *METADATA_IMPORT_WORKFLOWS, *GAME_DATA_BACKUP_WORKFLOWS, GAME_DATA_RESTORE, LOCATION_REMOVAL,
    'skipped-rows', 'hidden-genres', 'preview', 'joystick', 'joystick-autosense', *LOCALE_WORKFLOWS,
    'scan-repositories', 'title-storage', 'title-collision-real', 'desktop',
    'real-repositories', 'game-edit-instance-fr', 'real-icon', 'real-whdload', 'choice-locales', *ROW_FIXTURES)
CHOICE_WORKFLOWS = ('genre', 'chipset', 'choices-empty', 'choices-assigned', *CHOICE_LOCALES)
ROW_STEPS = {
    # Genre and chipset indices followed by the titles in Players order.
    'genre': {
        'strategy': (2, 0, ['Dune [1]', 'Dune Trade', 'Dune II']),
        'favourites': (2, 0, ['Dune [1]', 'Dune II']),
        'compact-favourites': (2, 0, ['Dune [1]', 'Dune II']),
        'compact-unknown': (3, 0, ['Dune Unknown', 'Dune Legacy']),
        'compact-strategy': (2, 0, ['Dune [1]', 'Dune II']),
        'wide-strategy': (2, 0, ['Dune [1]', 'Dune II']),
        'query': (2, 0, ['Dune II']),
        'unknown': (3, 0, ['Dune Unknown', 'Dune Legacy']),
        'custom': (4, 0, ['Dune Custom']),
        'lowercase': (5, 0, ['Dune Tactics']),
        'arcade': (1, 0, ['Asteroids']),
    },
    'chipset': {
        'wide': (2, 2, ['Dune Extra', 'Sky Chase', 'Dune Arcade']),
        'mixed-unspecified': (2, 6, ['Empty Chipset decoy']),
        'mixed-unspecified-reset': (2, 2, ['Dune Extra', 'Sky Chase', 'Dune Arcade']),
        'wide-selected': (2, 2, ['Dune Extra', 'Sky Chase', 'Dune Arcade']),
        'compact-selected': (2, 2, ['Dune Extra', 'Sky Chase', 'Dune Arcade']),
        'compact-repeated': (2, 2, ['Dune Extra', 'Sky Chase', 'Dune Arcade']),
        'compact-search': (2, 2, ['Dune Extra', 'Dune Arcade']),
        'compact-cleared': (2, 2, ['Dune Extra', 'Sky Chase', 'Dune Arcade']),
        'compact-rename': (2, 2, ['Dune Extra', 'Dune Arcade', 'Dune Arcade']),
        'wide-restored': (2, 2, ['Dune Extra', 'Dune Arcade', 'Dune Arcade']),
        'hidden-aga': (2, 2, []),
        'hidden-chipset-reset': (2, 0, ['Arcade Hidden']),
        'hidden-genre-reset': (0, 0, ['Arcade Hidden', 'Unique Hidden']),
        'hidden-genre-arcade': (2, 0, ['Arcade Hidden']),
        'hidden-cd32': (2, 5, ['Arcade Hidden']),
        'hidden-selected': (2, 5, ['Arcade Hidden']),
        'hidden-compact-cd32': (2, 5, ['Arcade Hidden']),
        'hidden-compact-aga': (2, 2, []),
        'hidden-reset': (2, 2, []),
        # Every Arcade AGA game is a favourite, so All Games lists the same three rows as Favourites.
        'visible-all': (2, 2, ['Dune Extra', 'Dune Arcade', 'Dune Arcade']),
        'visible-restored': (2, 2, ['Dune Extra', 'Dune Arcade', 'Dune Arcade']),
        'scan-reordered': (2, 2, ['Dune Extra', 'Dune Arcade', 'Dune Arcade']),
        'before-scan': (2, 4, ['OCS Pilot']),
        'after-scan': (2, 0, ['Dune Extra', 'Dune Arcade', 'Dune Arcade',
                               'Empty Chipset decoy', 'ECS Runner', 'OCS Pilot']),
        'scanned': (2, 1, ['ECS Runner', 'OCS Pilot']),
        'file-genre': (3, 2, ['File Solo']),
        'file-genre-edited': (0, 2, ['Dune II', 'Dune Extra', 'Dune Arcade', 'Dune Arcade',
                                     'File Solo', 'Record Solo', 'Rally Pro']),
        'compact-file-genre': (0, 2, ['Dune II', 'Dune Extra', 'Dune Arcade', 'Dune Arcade',
                                      'File Solo', 'Record Solo', 'Rally Pro']),
        'record-genre': (4, 2, ['Record Solo']),
        'record-genre-edited': (0, 2, ['Dune II', 'Dune Extra', 'Dune Arcade', 'Dune Arcade',
                                       'File Solo', 'Record Solo', 'Rally Pro']),
    },
}
LAUNCH_TARGETS = {
    'whdload': 'Space Game.slave',
    'workbench': 'Workbench Game',
}
LAUNCH_DRAWER = 'LauncherTest:Launch Drawer'
LAUNCH_BENCH_DRAWER = 'SYS:LaunchBench'
LAUNCH_BENCH_ROWS = (203, 3000)
LAUNCH_BENCH_WORKLOAD = 'synthetic-whdload-padded-v1'
REAL_LAUNCH_WORKLOAD = 'real-203-plus-dispatch-v1'
REAL_LAUNCH_ROWS = 203
# Every snapshot starts with the marker and its location section, which is empty in the launch fixtures.
EMPTY_LIBRARY = EMPTY_SNAPSHOT.encode('ascii')
# Saved rows list these record-order fields, the record-tool dump order the harness uses for rows.
LIBRARY_ROW_FIELDS = (9, 2, 13, 14, 10, 11, 12, 1, 3, 0, 8, 4, 7, 5, 6, 15)
LIBRARY_ROW_NUMBERS = frozenset((0, 4, 5, 6, 7, 8, 10, 11, 15))
REAL_LAUNCH_TITLE = '! Stage 2 Launch Fixture'
REAL_LAUNCH_SOURCE = 'launch-library.csv'
REAL_LAUNCH_PREVIEW = f"{LAUNCH_DRAWER.split(':', 1)[1]}/{SCREENSHOT_FILE}"
LAUNCH_BENCH_ASSETS = ('genre-suggestions.txt',)
LAUNCH_BENCH_FILES = (SNAPSHOT_FILE, 'launch.prefs', 'run', 'run-native-app', 'native-input', 'launch-fixture',
                      *LAUNCH_BENCH_ASSETS)
LAUNCH_REVISION = re.compile(r'[a-zA-Z0-9][a-zA-Z0-9._/+~-]*')
SHA256_HEX = re.compile(r'[0-9a-f]{64}')
LAUNCH_HOST_MOUNTS = ('win32.map_drives', 'win32.map_drives_auto', 'win32.map_cd_drives',
                      'win32.map_net_drives', 'win32.map_removable_drives')
LAUNCH_HOST_HOOKS = ('win32.exec_before', 'win32.exec_after')
SCAN_DRAWER = 'Repository With Spaces'
SCAN_REPOSITORY = f'LauncherTest:{SCAN_DRAWER}'
SCAN_GAME_PATH = f'{SCAN_REPOSITORY}/Fixture Game/Space Test.slave'
SCAN_GAME_TITLE = 'Fixture Game'
CHOICE_REORDER_PATH = f'{SCAN_REPOSITORY}/Other Game/Reorder.slave'
REAL_REPOSITORIES = ('First Repository', 'Second Repository')
REAL_TITLE_COLLISION_IMAGE = BASE / 'demo-fixture/real-203.hdf'
REAL_TITLE_COLLISION_GAMES = {
    'Superfrog.slave': 'Superfrog',
    'SuperfrogIntro.slave': 'Superfrog Intro',
}
REAL_TITLE_COLLISION_DRAWER = 'Games/Superfrog_v1.9_0035/Superfrog'
SQRXZ = BASE / 'whdload-fixtures/games/Sqrxz'
SEARCH_TITLES = ['Alpha Mission', 'Dune', 'Dune II']
# Keyboard-only Search to Play on search_launch_rows(), by displayed title in title order. Its rows are
# all visible, with no custom title, so the displayed title is the searched and sorted one.
SEARCH_LAUNCH_TITLES = ['Bay Padding', 'Launch Fixture', 'Padding Game 0001']
# Stage: field text, caret, applied query, visible titles, selected title or None. Search stays the
# active String throughout, so its public StringInfo text and caret are checked at every stage.
# The caret stages edit mid-string with no match: Left, then Down and Return keep the caret, then
# typing inserts at it. They reuse the input of diagnostic run-ijw9rh89.
SEARCH_LAUNCH_STEPS = (
    ('tab', '', 0, '', SEARCH_LAUNCH_TITLES, None),
    ('no-match', 'zz', 2, 'zz', [], None),
    ('no-match-return', 'zz', 2, 'zz', [], None),
    ('no-match-down', 'zz', 2, 'zz', [], None),
    ('caret-left', 'zz', 1, 'zz', [], None),
    ('caret-down', 'zz', 1, 'zz', [], None),
    ('caret-return', 'zz', 1, 'zz', [], None),
    ('caret-edit', 'zaz', 2, 'zaz', [], None),
    ('cleared', '', 0, '', SEARCH_LAUNCH_TITLES, None),
    # Up and Down never apply the draft, so the query stays empty and every row stays visible.
    ('down-first', 'a', 1, '', SEARCH_LAUNCH_TITLES, 'Bay Padding'),
    ('down-second', 'a', 1, '', SEARCH_LAUNCH_TITLES, 'Launch Fixture'),
    ('edit-return', 'au', 2, 'au', ['Launch Fixture'], None),
    # An empty draft against the applied "au": Up chooses the one visible row and ticks leave it.
    ('empty-up', '', 0, 'au', ['Launch Fixture'], 'Launch Fixture'),
    ('empty-boundary', '', 0, 'au', ['Launch Fixture'], 'Launch Fixture'),
    ('empty-held', '', 0, 'au', ['Launch Fixture'], 'Launch Fixture'),
    # Editing without Return ends the choice. Live search applies "ba"; Return mode leaves it pending.
    ('empty-edit', 'ba', 2, 'ba', ['Bay Padding'], None),
    ('clear-again', '', 0, '', SEARCH_LAUNCH_TITLES, None),
    ('down-third', '', 0, '', SEARCH_LAUNCH_TITLES, 'Bay Padding'),
    ('down-fourth', '', 0, '', SEARCH_LAUNCH_TITLES, 'Launch Fixture'),
    ('down-last', '', 0, '', SEARCH_LAUNCH_TITLES, 'Padding Game 0001'),
    ('down-boundary', '', 0, '', SEARCH_LAUNCH_TITLES, 'Padding Game 0001'),
    ('up', '', 0, '', SEARCH_LAUNCH_TITLES, 'Launch Fixture'),
    # "ba" would hide Launch Fixture. The loop is parked while "ba" and Down are typed with a tick queued,
    # and live search must then not apply it while a row is chosen, across later ticks.
    ('draft-first', 'ba', 2, '', SEARCH_LAUNCH_TITLES, 'Bay Padding'),
    ('draft-held', 'ba', 2, '', SEARCH_LAUNCH_TITLES, 'Bay Padding'),
    ('draft-second', 'ba', 2, '', SEARCH_LAUNCH_TITLES, 'Launch Fixture'),
    # Caret moves are not edits: the row stays chosen and the final Return plays it, "ba" unapplied.
    ('armed-left', 'ba', 1, '', SEARCH_LAUNCH_TITLES, 'Launch Fixture'),
    ('armed-right', 'ba', 2, '', SEARCH_LAUNCH_TITLES, 'Launch Fixture'),
)
SEARCH_LAUNCH_ENTER = {'empty-edit': ('ba', 2, 'au', ['Launch Fixture'], 'Launch Fixture')}
# The status line at stages where Return's meaning is visible. Held choices say Return plays.
SEARCH_LAUNCH_STATUS = {
    **dict.fromkeys(('down-first', 'down-second', 'down-third', 'down-fourth', 'down-last', 'down-boundary', 'up',
                     'draft-first', 'draft-held', 'draft-second', 'armed-left', 'armed-right'),
                    'Games shown: 3 - Return to play'),
    **dict.fromkeys(('empty-up', 'empty-boundary', 'empty-held'), 'Games shown: 1 - Return to play'),
    'edit-return': 'Games shown: 1 - Down to select',
}
SEARCH_EDIT_STAGES = {'no-match', 'caret-edit', 'cleared', 'down-first', 'edit-return', 'empty-up', 'empty-edit',
                      'clear-again', 'draft-first'}
# Keyboard-only stages inside Search, after Tab: nothing in them may drop Search's choice.
SEARCH_UNFLUSHED_STAGES = {step[0] for step in SEARCH_LAUNCH_STEPS[1:]}
ROW_STEPS['live-search'] = {
    'initial': (0, 0, SEARCH_TITLES),
    'one': (0, 0, SEARCH_TITLES),
    'two': (0, 0, SEARCH_TITLES[1:]),
    'three': (0, 0, SEARCH_TITLES[1:]),
    'short-again': (0, 0, SEARCH_TITLES[1:]),
    'one-again': (0, 0, SEARCH_TITLES[1:]),
    'cleared': (0, 0, SEARCH_TITLES),
    'no-matches': (0, 0, []),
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
    ('Second Repository/RepositoryBeta', 'Repository Beta'),
    ('First Repository/RepositoryAlpha', 'Repository Alpha'),
)
SCAN_OUTCOME_GAMES = (
    ('FirstScan/GameOne', 'Game One'),
    ('MoreScan/GameTwo', 'Game Two'),
    ('MoreScan/GameThree', 'Game Three'),
    ('FailedScan/GameFour', 'Game Four'),
)


def launch_rows(case, played=False, total=2):
    rows = [
        ['0', 'Launch Fixture', 'Unknown', f'{LAUNCH_DRAWER}/{LAUNCH_TARGETS[case]}',
         '1', '5' if played else '4', '1' if played else '0', '0', '0', '', '1992', '1', 'ECS'],
        ['0', 'Existing Favourite', 'Arcade', 'LauncherTest:Untouched',
         '1', '9', '2' if played else '1', '1', '0', 'Keep Me', '1994', '1', 'AGA'],
    ]
    rows.extend(['0', f'Padding Game {i:04d}', 'Arcade', f'LauncherTest:Padding/{i:04d}.slave',
                 '1', '0', '0', '0', '0', '', '1994', '1', 'ECS'] for i in range(1, total - 1))
    return rows


def search_launch_rows(played=False):
    """The launch rows with the hidden, custom-titled second record replaced by a plain visible one."""
    rows = launch_rows('whdload', played, total=3)
    rows[1] = ['0', 'Bay Padding', 'Arcade', 'LauncherTest:Padding/Bay.slave',
               '1', '0', '0', '0', '0', '', '1994', '1', 'ECS']
    return rows


def launch_csv(case, played=False, total=2):
    return EMPTY_LIBRARY + encode_launch_rows(launch_rows(case, played, total))


def encode_launch_rows(rows):
    """Encode record-order rows like the native writer: quoted text, doubled quotes and one LF a row."""
    stream = StringIO(newline='')
    writer = csv.writer(stream, delimiter=';', quoting=csv.QUOTE_NONNUMERIC, lineterminator='\n')
    for row in rows:
        row = [*row, *('', '', '0')[len(row) - 13:]]
        writer.writerow(int(row[i]) if i in LIBRARY_ROW_NUMBERS else row[i] for i in LIBRARY_ROW_FIELDS)
    return stream.getvalue().encode('latin-1')


def decode_library_rows(data, name):
    """Decode snapshot or backup rows into record-order rows of 16 strings."""
    try:
        records = list(csv.reader(StringIO(data.decode('latin-1'), newline=''), delimiter=';', strict=True))
    except csv.Error as exc:
        raise ValueError(f'{name}: {exc}') from exc
    rows = []
    for record in records:
        if not record:
            continue
        if len(record) != len(LIBRARY_ROW_FIELDS):
            raise ValueError(f'{name}: a row has {len(record)} fields')
        row = [''] * len(LIBRARY_ROW_FIELDS)
        for value, index in zip(record, LIBRARY_ROW_FIELDS):
            row[index] = value
        rows.append(row)
    return rows


def split_library(contents, name):
    """Split snapshot bytes into entered/resolved locations and canonical CSV row bytes."""
    contents = decode_snapshot(contents)
    marker = SNAPSHOT_MARKER.encode('ascii')
    end = contents.find(b'\n@\n', len(marker) - 1) if contents.startswith(marker) else -1
    if end < 0:
        raise ValueError(f'{name} has no complete library marker and location section')
    lines = contents[len(marker):end + 1].decode('latin-1').split('\n')[:-1]
    if len(lines) % 2 or any(not entered.startswith('P') or not resolved.startswith('D')
                             for entered, resolved in zip(lines[::2], lines[1::2])):
        raise ValueError(f'{name} has a malformed location record')
    return [(entered[1:], resolved[1:]) for entered, resolved in zip(lines[::2], lines[1::2])], contents[end + 3:]


def real_launch_csv(source, played=False):
    """Prepend a dispatch record and calculate the saved history after a launch."""
    if not source.startswith(EMPTY_LIBRARY):
        raise ValueError('The real launch CSV must be a library snapshot with an empty location section')
    try:
        records = decode_library_rows(source[len(EMPTY_LIBRARY):], 'Invalid real launch CSV')
    except ValueError as exc:
        raise ValueError(str(exc)) from exc
    if len(records) != REAL_LAUNCH_ROWS:
        raise ValueError(f'Expected {REAL_LAUNCH_ROWS} real launch records, found {len(records)}')
    paths = set()
    fields = []
    for index, record in enumerate(records, 1):
        if record[13:] != ['', '', '0'] or record[7:9] != ['0', '0']:
            raise ValueError(f'Real launch record {index} must have no credits or clears and be visible')
        row = record[:13]
        path = row[3].lower()
        if not path.startswith('bench:games/') or not path.endswith('.slave') or path in paths:
            raise ValueError(f'Real launch record {index} must have a distinct BENCH:Games slave path')
        paths.add(path)
        # The native reader refuses values over the fixed field sizes and line breaks.
        for column, limit in ((1, 128), (2, 32), (3, 256), (9, 128), (12, 16)):
            value = row[column]
            if len(value) >= limit or any(char in value for char in '\r\n\0'):
                raise ValueError(f'Real launch record {index} cannot round-trip field {column + 1}')
        if not row[2] or any(not re.fullmatch(r'-?[0-9]{1,10}', row[column]) or
                             not -2**31 <= int(row[column]) < 2**31 for column in (0, 4, 5, 6, 10, 11)):
            raise ValueError(f'Real launch record {index} cannot round-trip its genre or numeric fields')
        instance = int(row[0])
        title = row[9] or (f'{row[1]} [{instance}]' if instance > 0 else row[1])
        if title[:127] <= REAL_LAUNCH_TITLE:
            raise ValueError(f'Real launch record {index} sorts before or ties the dispatch row')
        fields.append(row)
    if EMPTY_LIBRARY + encode_launch_rows(fields) != source:
        raise ValueError('The real launch CSV must already match the native writer byte for byte')
    dispatch = launch_rows('whdload', played)[0]
    dispatch[1] = REAL_LAUNCH_TITLE
    if not played:
        return EMPTY_LIBRARY + encode_launch_rows([dispatch]) + source[len(EMPTY_LIBRARY):]

    recent = sorted((row for row in fields if 1 <= int(row[6]) <= 10), key=lambda row: int(row[6]))
    for row in fields:
        row[6] = '0'
    for rank, row in enumerate(recent[:9], 2):
        row[6] = str(rank)
    return EMPTY_LIBRARY + encode_launch_rows([dispatch, *fields])


def stage_real_launch_csv(shared, library):
    source = library.read_bytes()
    (shared / SNAPSHOT_FILE).write_bytes(encode_snapshot(real_launch_csv(source)))
    (shared / REAL_LAUNCH_SOURCE).write_bytes(source)


def launch_preferences(save_on_exit, *, real_library=False, search=None):
    preferences = f'save_stats_on_exit={int(save_on_exit)}\n'
    if real_library:
        preferences += 'filter_use_enter=0\nhide_side_panel=0\nstart_with_favorites=0\n'
    if search:
        preferences += f'filter_use_enter={int(search == "enter")}\n'
    return preferences


def stage_launch_preview(shared):
    """Give the real-library dispatch game its own screenshot."""
    preview = shared / REAL_LAUNCH_PREVIEW
    preview.parent.mkdir(exist_ok=True)
    preview.write_bytes(solid_ilbm(120, 72))


def verify_launch_log(shared, case, save_on_exit, *, image_tooltype=False):
    log = shared / 'launch.log'
    expected = {
        'whdload': f'{LAUNCH_DRAWER}\nSpace Game.slave\n1\n10\nData Folder\n',
        'workbench': 'Workbench startup\n',
    }[case]
    if image_tooltype:
        expected += 'foo\n'
    expected += '4\n' if save_on_exit else '5\n'
    if not log.is_file() or log.read_text(encoding='ascii') != expected:
        raise RuntimeError('Launcher arguments or play count at dispatch did not match')


def verify_launch(shared, saved, case, save_on_exit, total=2, *, image_tooltype=False, search=False):
    verify_launch_log(shared, case, save_on_exit, image_tooltype=image_tooltype)
    if search:
        # Exact bytes, marker and location section included, under either save policy.
        if decode_snapshot(saved.read_bytes()) != EMPTY_LIBRARY + encode_launch_rows(search_launch_rows(played=True)):
            raise RuntimeError('Search launch saved list bytes did not match exactly one play')
    elif saved_rows(saved) != launch_rows(case, played=True, total=total):
        raise RuntimeError('Launch play count or other saved records did not match')
    print(f'PASS: {APP_DISPLAY_NAME} output and persisted stats match', flush=True)


def verify_timed_launch(shared, args):
    from bench import sha256

    before, dispatch, after = (shared / f'launch-{stage}.csv' for stage in ('before', 'dispatch', 'after'))
    inputs = json.loads((shared / 'launch-inputs.json').read_text(encoding='ascii'))
    if args.launch_library:
        source = (shared / REAL_LAUNCH_SOURCE).read_bytes()
        initial_csv = real_launch_csv(source)
        played_csv = real_launch_csv(source, played=True)
    else:
        initial_csv = launch_csv(args.launch, total=args.launch_rows)
        played_csv = launch_csv(args.launch, played=True, total=args.launch_rows)
    if decode_snapshot(before.read_bytes()) != initial_csv:
        raise RuntimeError('The pre-launch IDE library did not match the staged fixture')
    if decode_snapshot(dispatch.read_bytes()) != (initial_csv if args.save_stats_on_exit else played_csv):
        raise RuntimeError('The dispatch IDE library did not match the selected stats save mode')
    if decode_snapshot(after.read_bytes()) != played_csv:
        raise RuntimeError('The saved launch CSV bytes did not match the expected stats update')
    if args.launch_library:
        verify_launch_log(shared, args.launch, args.save_stats_on_exit)
        print(f'PASS: {APP_DISPLAY_NAME} arguments and complete CSV bytes match', flush=True)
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
    if sha256(args.launch_image) != inputs['image_sha256']:
        raise RuntimeError('Source IDE image changed during the launch run')
    timing = {'rows': args.launch_rows,
              'save_stats_on_exit': args.save_stats_on_exit,
              'frequency_hz': frequency, 'start': start, 'entry': end, 'ticks': end - start,
              'milliseconds': (end - start) * 1000 / frequency,
              'before_sha256': sha256(before), 'dispatch_sha256': sha256(dispatch), 'after_sha256': sha256(after)}
    write_json_record(shared / 'launch-timing.json', timing)


def saved_rows(path):
    _locations, rows = split_library(path.read_bytes(), path)
    return [row[:13] for row in decode_library_rows(rows, path)]


def rows_with_membership(path, membership, *, keep_paths=()):
    rows = saved_rows(path)
    for row in rows:
        if row[8] == '0' and row[3] not in keep_paths:
            row[8] = str(membership)
    return rows


def saved_locations(path):
    """Return the entered location paths of a library snapshot."""
    return [entered for entered, _resolved in saved_location_records(path)]


def saved_location_records(path):
    """Return entered/resolved paths from the snapshot's location section."""
    return split_library(path.read_bytes(), path)[0]


def location_header(paths):
    """Encode entered locations with empty resolved paths for deterministic guest seeds."""
    lines = [SNAPSHOT_MARKER.rstrip('\n')]
    for path in paths:
        if not path or '\n' in path or '\r' in path:
            raise ValueError(f'Invalid repository location: {path!r}')
        lines.extend((f'P{path}', 'D'))
    lines.append('@')
    return ('\n'.join(lines) + '\n').encode('latin-1')


def seed_saved_locations(path, paths):
    """Fill the empty location section of a fixture snapshot."""
    contents = decode_snapshot(path.read_bytes())
    if not contents.startswith(EMPTY_LIBRARY):
        raise ValueError(f'{path} must start with an empty location section')
    path.write_bytes(location_header(paths) + contents[len(EMPTY_LIBRARY):])


def row_field_spans(line):
    """Return the byte spans of a row's fields, stopping at the first malformed field."""
    spans, start = [], 0
    while True:
        if line[start:start + 1] == b'"':
            end = start + 1
            while (end := line.find(b'"', end)) >= 0 and line[end + 1:end + 2] == b'"':
                end += 2
            if end < 0:
                return spans
            end += 1
        else:
            end = line.find(b';', start)
            end = len(line) if end < 0 else end
        spans.append((start, end))
        if end == len(line) or line[end:end + 1] != b';':
            return spans
        start = end + 1


def set_library_membership(path, membership, *, keep_paths=()):
    """Set active staged rows to a preserved membership without reformatting CSV."""
    contents = decode_snapshot(path.read_bytes())
    marker = SNAPSHOT_MARKER.encode('ascii')
    end = contents.find(b'\n@\n', len(marker) - 1) if contents.startswith(marker) else -1
    if end < 0:
        raise ValueError(f'{path} has no complete library marker and location section')
    header, contents = contents[:end + 3], contents[end + 3:]
    keep_paths = set(keep_paths)
    updated = []
    path_column, membership_column = LIBRARY_ROW_FIELDS.index(3), LIBRARY_ROW_FIELDS.index(8)
    for raw_line in contents.splitlines(keepends=True):
        line = raw_line.rstrip(b'\r\n')
        ending = raw_line[len(line):]
        fields = row_field_spans(line)
        if len(fields) == len(LIBRARY_ROW_FIELDS):
            path_start, path_end = fields[path_column]
            path_value = line[path_start + 1:path_end - 1].replace(b'""', b'"').decode('latin-1')
            start, end = fields[membership_column]
            if line[start:end] == b'0' and path_value not in keep_paths:
                line = line[:start] + str(membership).encode('ascii') + line[end:]
        updated.append(line + ending)
    path.write_bytes(header + b''.join(updated))


def verify_package(shared, args):
    drawer = shared / PACKAGE_DRAWER
    archive = shared / f'{PACKAGE_DRAWER}.lha'
    expected = {PACKAGE_DRAWER, *(f'{PACKAGE_DRAWER}{ext}' for ext in ('.000', '.info', '.000.info', '.guide')),
                'genre-suggestions.txt', 'LICENSE'}
    manifest = json.loads(archive.with_suffix('.lha.manifest.json').read_text(encoding='ascii'))
    if manifest['archive_sha256'] != hashlib.sha256(archive.read_bytes()).hexdigest():
        raise RuntimeError('The release manifest describes a different archive')
    hashes = manifest['files']
    catalogs = set(hashes) - expected
    if not expected.issubset(hashes) or any(
            not re.fullmatch(rf'Catalogs/[^/]+/{re.escape(CATALOG_FILENAME)}', name) for name in catalogs):
        raise RuntimeError('The release manifest contains unexpected paths')
    if args.workflow in LOCALE_WORKFLOWS:
        language = PACKAGE_CATALOGS[LOCALE_WORKFLOWS[args.workflow]]
        selected = f'Catalogs/{language}/{CATALOG_FILENAME}'
        if args.locale_fallback and selected in catalogs:
            raise RuntimeError(f'Expected English fallback but archive contains {selected}')
        if not args.locale_fallback and selected not in catalogs:
            raise RuntimeError(f'The release archive is missing {selected}')
    expected.update(catalogs)
    if args.launch:
        expected.add(SNAPSHOT_FILE)
    members = {path.relative_to(drawer).as_posix() for path in drawer.rglob('*') if path.is_file()}
    if expected != members or (shared / f'{PACKAGE_DRAWER}.info').exists():
        raise RuntimeError(f'Unexpected installed files or drawer icon: {sorted(expected ^ members)}')
    for name, digest in hashes.items():
        if hashlib.sha256((drawer / name).read_bytes()).hexdigest() != digest:
            raise RuntimeError(f'Installed {name} differs from the release input')
    return drawer


def smoke_record_tool(shared):
    tool = shared.parent / 'library-records'
    return tool if tool.is_file() else build_csv_record_tool(tool)


def smoke_snapshot(shared, stage):
    return shared / LIBRARY_SNAPSHOTS / f'{stage}.csv'


def decode_smoke_snapshot(tool, path):
    try:
        verify_csv_framing(path, complete=path.stat().st_size != 0)
        return normalized_snapshot(tool, path)[0]
    except ValueError as exc:
        raise RuntimeError(f'{path.name}: {exc}') from exc


def expect_smoke_records(actual, expected, stage):
    for number, (row, want) in enumerate(zip_longest(actual, expected), 1):
        if row is not None and want is not None:
            row, want = normalize_metadata_record(row), normalize_metadata_record(want)
        if row != want:
            raise RuntimeError(f'{stage}, record {number}: expected {want!r}, got {row!r}')


def normalize_metadata_record(row):
    row = list(row)
    if len(row) == 13:
        row.extend((b'', b'', 0))
    elif len(row) == 14:
        row.extend((b'', 0))
    elif len(row) == 15:
        row.append(0)
    return row


def read_smoke_records(path):
    try:
        return record_rows(path.read_bytes())
    except ValueError as exc:
        raise RuntimeError(f'{path}: {exc}') from exc


def smoke_csv_records(shared, path):
    tool = smoke_record_tool(shared)
    try:
        return record_rows(dump_records(tool, path))
    except ValueError as exc:
        raise RuntimeError(str(exc)) from exc


def verify_repository_paths(shared, rows):
    expected = (shared / 'expected-slaves.txt').read_bytes().splitlines()
    actual = sorted(row[3] for row in rows)
    if actual != expected:
        raise RuntimeError(f'Expected {len(expected)} saved slave paths, got {len(actual)} '
                           f'with {len(set(expected) - set(actual))} missing')


def verify_smoke_library(shared, args):
    tool = smoke_record_tool(shared)
    before = smoke_snapshot(shared, 'before')
    final = smoke_snapshot(shared, 'after-exit')
    shutil.copyfile(shared / SNAPSHOT_FILE, final)
    if args.workflow in METADATA_IMPORT_WORKFLOWS:
        expected = [normalize_metadata_record(row) for row in read_smoke_records(before.with_suffix('.records'))]
        count = 1 if args.workflow == 'metadata-import-one' else len(METADATA_IMPORT_VALUES)
        # Shared letter-drawer fields import, while conflicts such as Twin's title, genre, year and players stay saved.
        values = dict(list(METADATA_IMPORT_VALUES.items())[:count])
        for row in expected:
            update = values.pop(row[3].decode('ascii'), None)
            if update:
                genre, year, players, chipset, publisher, developer = update
                if genre is not None:
                    row[2] = genre.encode('latin-1')
                if year is not None:
                    row[10] = year
                if players is not None:
                    row[11] = players
                if chipset is not None:
                    row[12] = chipset.encode('ascii')
                if publisher is not None:
                    row[13] = publisher.encode('ascii')
                if developer is not None:
                    row[14] = developer.encode('ascii')
        if values:
            raise RuntimeError(f'Metadata import fixture has no games at {sorted(values)!r}')
        if (shared / LIBRARY_SNAPSHOTS / 'saves.log').read_bytes() != b'S':
            raise RuntimeError('Metadata import and editor workflow should write the library exactly once')
        result_lines = (shared / 'metadata-import-results.txt').read_text(encoding='ascii').splitlines()
        status = 'Games shown: 9' if count == 1 else 'No games in this view.'
        updated = 'Updated 1 game.' if count == 1 else f'Updated {count} games.'
        # The relaunched app repeats the import with no search applied.
        expected_lines = [f'{updated}\t{status}', f'No games updated.\t{status}', 'No games updated.\tGames shown: 9']
        if result_lines != expected_lines:
            raise RuntimeError(f'Unexpected metadata import requesters: {result_lines!r}')
        if read_guest_status(shared / 'metadata-first-app-result.txt') != 'PASS':
            raise RuntimeError(f'{APP_DISPLAY_NAME} did not exit cleanly before the metadata import restart')
        verify_unchanged_saved_list(before, smoke_snapshot(shared, 'metadata-cancel'))
        first = smoke_snapshot(shared, 'metadata-first')
        verify_unchanged_saved_list(first, smoke_snapshot(shared, 'metadata-reopen'))
        verify_unchanged_saved_list(first, final)
        expect_smoke_records(decode_smoke_snapshot(tool, final), expected, 'Imported metadata after restart')
        if (shared / SAVED_LIST_UPDATE_DRAWER).exists():
            raise RuntimeError('Metadata import left the saved-list staging drawer behind')
        return
    if args.workflow == 'edit-reopen':
        expected = [normalize_metadata_record(row) for row in
                    read_smoke_records(shared / LIBRARY_SNAPSHOTS / 'expected.records')]
        if (shared / LIBRARY_SNAPSHOTS / 'saves.log').read_bytes() != b'S':
            raise RuntimeError('Expected exactly one successful native save while clearing the edited record')
        if expected[0][13:15] != [b'Updated Studio', b'Fixture Developer'] or expected[0][10:13] != [1995, 3, b'AGA']:
            raise RuntimeError('Restart fixture did not retain both credits and the other information edits')
        verify_game_info_chooser(shared, 'Tabletop / Mahjong', 143)
        expected[0][9], expected[0][2], expected[0][10:13] = b'', b'Unknown', [0, 0, b'']
        expected[0][13:15] = [b'', b'']
        expected[0][15] = 0x7f
        cleared = smoke_snapshot(shared, 'clear-save')
        verify_unchanged_saved_list(cleared, final)
        expect_smoke_records(decode_smoke_snapshot(tool, cleared), expected, 'Cleared information fields')
        expect_smoke_records(decode_smoke_snapshot(tool, final), expected, 'Reopened cleared library')
        return

    expected = [normalize_metadata_record(row) for row in read_smoke_records(before.with_suffix('.records'))]
    # Game edit saves pending play history on the first icon Save and again at exit.
    saves = 1 if args.workflow == 'real-repositories' else 9
    if (shared / LIBRARY_SNAPSHOTS / 'saves.log').read_bytes() != b'S' * saves:
        raise RuntimeError(f'Expected exactly {saves} successful native saved-list replacements')
    if (shared / SAVED_LIST_UPDATE_DRAWER).exists():
        raise RuntimeError('Native saved-list replacement left its staging drawer')

    if args.workflow == 'real-repositories':
        expect_smoke_records(expected, [], 'Starting repository library')
        snapshot = smoke_snapshot(shared, 'scan-save')
        verify_unchanged_saved_list(snapshot, final)
        ordered = read_smoke_records(shared / LIBRARY_SNAPSHOTS / 'scan-before-save.records')
        verify_repository_paths(shared, ordered)
        if args.expected_csv:
            control = read_smoke_records(shared / LIBRARY_SNAPSHOTS / 'expected.records')
            expect_smoke_records(sorted(ordered, key=lambda row: row[3]), sorted(control, key=lambda row: row[3]),
                                 'Scanned repository library')
        expect_smoke_records(decode_smoke_snapshot(tool, snapshot), ordered, 'Saved repository library')
        expect_smoke_records(decode_smoke_snapshot(tool, final), ordered, 'Repository library after exit')
        print(f'PASS: saved all {len(ordered)} slave paths across both repositories in scan order')
        return

    verify_editor_rows(shared)
    previous = before
    for stage in ('info-cancel', 'info-favourite', 'info-save', 'properties-cancel', 'properties-save',
                  'add-cancel', 'add-save', 'properties-collision', 'standalone-launch', 'tied-icon',
                  'reserved-cancel', 'recent-icon', 'rename-save'):
        snapshot = smoke_snapshot(shared, stage)
        if stage.endswith('-cancel'):
            if previous.read_bytes() != snapshot.read_bytes():
                raise RuntimeError(f'{stage}: Cancel changed the saved library bytes')
        elif stage == 'info-favourite':
            # The editor save and Add to Favourites. Each quick edit keeps the edited metadata.
            expected[0][2], expected[0][4], expected[0][9] = b'Tabletop / Mahjong', 1, b'edited";title'
            expected[0][10], expected[0][11], expected[0][12], expected[0][13], expected[0][14] = (
                1995, 3, b'AGA', b'Updated Studio', b'Fixture Developer')
        elif stage == 'info-save':
            expected[0][7] = 1
        elif stage == 'properties-save':
            expected[1][3] = b'LauncherTest:edits/new.slave'
        elif stage == 'add-save':
            expected.append([0, b'added', b'Adventure', b'LauncherTest:edits/extra',
                             0, 0, 0, 0, -1, b'', 0, 0, b''])
        elif stage == 'properties-collision':
            if snapshot.read_bytes() != smoke_snapshot(shared, 'add-save').read_bytes():
                raise RuntimeError('The launch path collision changed the saved library bytes')
        elif stage in ('standalone-launch', 'recent-icon'):
            verify_unchanged_saved_list(previous, snapshot)
        elif stage == 'tied-icon':
            expected[-1][5:7] = [1, 1]
            next(row for row in expected if row[3] == b'LauncherTest:edits/tied.slave')[6] = 2
            if encode_snapshot(decode_snapshot(snapshot.read_bytes())) != snapshot.read_bytes():
                raise RuntimeError('Tooltype Save changed the canonical title ranks')
        elif stage == 'rename-save':
            expected[1][9] = b'renamed'
        expect_smoke_records(decode_smoke_snapshot(tool, snapshot), expected, stage)
        previous = snapshot
    verify_unchanged_saved_list(previous, final)
    expect_smoke_records(decode_smoke_snapshot(tool, final), expected, 'Edited library after exit')
    verify_game_info_chooser(shared, 'Arcade', 144)


def verify_game_data_backup(shared, args):
    before = smoke_snapshot(shared, 'before')
    verify_unchanged_saved_list(before, smoke_snapshot(shared, 'backup-cancel'))
    if (shared / LIBRARY_SNAPSHOTS / 'saves.log').read_bytes() != b'':
        raise RuntimeError('Backing up game data should not save the library')
    _, rows = split_library(before.read_bytes(), before)
    backup = (shared / GAME_DATA_BACKUP_FILENAME).read_bytes()
    if backup != GAME_DATA_BACKUP_MARKER + rows:
        raise RuntimeError(f'Unexpected game data backup bytes: {backup!r}')
    games = len(rows.splitlines())
    failed = 'Could not write the game data backup.'
    counted = f'Backed up {games} game.' if games == 1 else f'Backed up {games} games.'
    if args.workflow == 'game-data-backup-empty':
        # The driver deletes the saved list after the first backup; its name must stay reserved.
        expected = [counted, failed, failed, counted, counted, failed]
        if any(path.name.lower() == SNAPSHOT_FILE for path in shared.iterdir()):
            raise RuntimeError('A backup created the absent saved game list')
    else:
        expected = [counted, failed, failed, failed]
        final = smoke_snapshot(shared, 'after-exit')
        shutil.copyfile(shared / SNAPSHOT_FILE, final)
        verify_unchanged_saved_list(before, smoke_snapshot(shared, 'backup-refused'))
        verify_unchanged_saved_list(before, final)
    results = (shared / GAME_DATA_BACKUP_RESULTS).read_text(encoding='ascii').splitlines()
    if results != expected:
        raise RuntimeError(f'Unexpected game data backup requesters: {results!r}')
    if (shared / 'Missing').exists():
        raise RuntimeError('A failed backup created its missing drawer')
    print(f'PASS: the native backup holds the marker and all {games} saved rows without the locations header')


def verify_game_data_restore(shared, args):
    fixtures = TESTS / 'fixtures'
    before = smoke_snapshot(shared, 'before')
    for stage in ('restore-cancel', 'restore-wrong', 'restore-broken'):
        verify_unchanged_saved_list(before, smoke_snapshot(shared, stage))
    restored = (fixtures / f'{GAME_DATA_RESTORE}-expected.csv').read_bytes()
    for stage in ('restore-first', 'restore-repeat', 'restore-reopen'):
        if decode_snapshot(smoke_snapshot(shared, stage).read_bytes()) != restored:
            raise RuntimeError(f'Unexpected saved library after {stage}: '
                               f'{smoke_snapshot(shared, stage).read_bytes()!r}')
    # The later restore changes one game, so the reopened rows were written back in order.
    unchanged = b'"";"Unknown";"";"";0;0;"";"Gamma";"LauncherTest:A/Gamma_v1/G/G.slave";0;0;0;0;0;0;0\n'
    extra = restored.replace(unchanged, b'"";"Racing";"";"";0;0;"";"Gamma";"LauncherTest:A/Gamma_v1/G/G.slave";0;0;1;0;0;0;0\n')
    final = shared / SNAPSHOT_FILE
    for path in (smoke_snapshot(shared, 'restore-extra'), final):
        if restored.count(unchanged) != 1 or decode_snapshot(path.read_bytes()) != extra:
            raise RuntimeError(f'Unexpected saved library after the restart restore: {path.read_bytes()!r}')
    if (shared / LIBRARY_SNAPSHOTS / 'saves.log').read_bytes() != b'SS':
        raise RuntimeError('Each changing restore should save the library exactly once')
    failed = 'Could not read the game data backup.'
    none = 'No games updated.'
    expected = [failed, failed, 'Updated 5 games.', none, none, 'Updated 1 game.']
    results = (shared / GAME_DATA_RESTORE_RESULTS).read_text(encoding='ascii').splitlines()
    if results != expected:
        raise RuntimeError(f'Unexpected game data restore requesters: {results!r}')
    if read_guest_status(shared / 'restore-first-app-result.txt') != 'PASS':
        raise RuntimeError(f'{APP_DISPLAY_NAME} did not exit cleanly before the restore restart')
    if (shared / SAVED_LIST_UPDATE_DRAWER).exists():
        raise RuntimeError('Restore left the saved-list staging drawer behind')
    print('PASS: native restore filled matching games once, rejected inexact files and reopened unchanged and writable')


def location_removal_slave(title):
    """Return the exact staged slave bytes for one location-removal game."""
    with tempfile.TemporaryDirectory() as directory:
        path = Path(directory) / 'Run.slave'
        write_slave_header_title(path, title)
        return path.read_bytes()


def verify_location_removal_frame(shared):
    """Require the requester frame at the size the driver measured on the PAL screen."""
    fitted = re.findall(r'PASS: the removal requester (\d+)x(\d+) fits the 640x256 screen',
                        (shared / 'probe.log').read_text(encoding='latin-1'))
    frame = shared / 'location-removal.ppm'
    if len(fitted) != 1 or not frame.is_file():
        raise RuntimeError('The removal requester frame was not captured on the 640x256 screen')
    data = frame.read_bytes()
    header = re.match(rb'P6\n# window=Remove scan location\? bounds=(\d+),(\d+),(\d+),(\d+) [^\n]*\n'
                      rb'(\d+) (\d+)\n255\n', data)
    if not header:
        raise RuntimeError('The removal requester frame does not show the removal requester')
    left, top, width, height, columns, rows = (int(value) for value in header.groups())
    if ((width, height) != tuple(int(value) for value in fitted[0]) or (columns, rows) != (width, height) or
            left + width > 640 or top + height > 256 or len(data) != header.end() + width * height * 3):
        raise RuntimeError(f'The removal requester frame does not match the fitted requester: {header.group(0)!r}')


def verify_location_removal(shared, args):
    fixtures = TESTS / 'fixtures'
    library = (fixtures / f'{LOCATION_REMOVAL}-gameslist.csv').read_bytes()
    rows = library.split(b'\n@\n', 1)[1]
    backup = (shared / 'Backup.csv').read_bytes()
    if backup != GAME_DATA_BACKUP_MARKER + rows:
        raise RuntimeError(f'Unexpected backup before removing a location: {backup!r}')
    results = (shared / GAME_DATA_BACKUP_RESULTS).read_text(encoding='ascii').splitlines()
    if results != ['Could not write the game data backup.', 'Backed up 2 games.']:
        raise RuntimeError(f'Unexpected backup requesters before removing a location: {results!r}')
    expected = (fixtures / f'{LOCATION_REMOVAL}-expected.csv').read_bytes()
    for stage, path in (('commit', shared / f'{LOCATION_REMOVAL}-committed.csv'), ('reopen', shared / SNAPSHOT_FILE)):
        saved = path.read_bytes()
        if decode_snapshot(saved) != expected:
            raise RuntimeError(f'Unexpected library after removing a location ({stage}): {saved!r}')
    if read_guest_status(shared / f'{LOCATION_REMOVAL}-first-app-result.txt') != 'PASS':
        raise RuntimeError(f'{APP_DISPLAY_NAME} did not exit cleanly before the removal restart')
    if (shared / 'Missing').exists():
        raise RuntimeError('A failed backup created its missing drawer')
    for drawer, title in LOCATION_REMOVAL_GAMES:
        slave = shared / drawer / 'Run.slave'
        if not slave.is_file() or slave.read_bytes() != location_removal_slave(title):
            raise RuntimeError(f'Removing a location touched the game files in {drawer}')
    verify_location_removal_frame(shared)
    print('PASS: only Save & Scan removed the location and its game; the backup and game files are intact')


def verify_game_info_chooser(shared, current, selected, *, require_picker=False,
                             picker_selected=None, require_pal_geometry=False):
    catalog_path = ROOT / 'assets/genre-suggestions.txt'
    catalog_bytes = catalog_path.read_bytes()
    catalog = catalog_bytes.decode('ascii').splitlines()
    if (len(catalog) != 143 or any(len(value.encode('ascii')) > 31 for value in catalog) or
            max(map(len, catalog)) != 29 or hashlib.sha256(catalog_bytes).hexdigest() !=
            '65479cf659f63b7ec6e0a27d92803d6f3add9876fd31bbd40cfdc4be7332fabb'):
        raise RuntimeError('The shipped genre catalog does not have 143 valid labels')
    catalog.sort()
    if catalog[10] != 'Action / Shooter / Horizontal':
        raise RuntimeError('The shipped genre catalog does not have 143 valid labels')
    rows = [line.split('\t') for line in (shared / 'editor-genres.tsv').read_text(encoding='ascii').splitlines()]
    information = [row for row in rows if row and row[0] == 'Game Information']
    labels = ['Unspecified', *catalog, *([] if current in catalog or current == 'Unknown' else [current])]
    if not information or information[0] != ['Game Information', str(selected), *labels]:
        raise RuntimeError('Edit Information did not preserve the current genre or exact catalog order')
    picker_path = shared / 'genre-picker.txt'
    if not require_picker:
        return
    picker = picker_path.read_text(encoding='ascii').splitlines()
    try:
        (left, top, width, height, list_left, list_top, list_width, list_height,
         list_selected, prop_top, prop_visible, prop_total, count) = map(int, picker[0].split())
    except (IndexError, ValueError) as exc:
        raise RuntimeError('Genre ListBrowser geometry trace is missing or malformed') from exc
    observed_labels = picker[1:1 + count]
    buttons = picker[1 + count:]
    expected_picker = selected if picker_selected is None else picker_selected
    invalid = count != len(labels) or observed_labels != labels or list_selected != expected_picker
    if require_pal_geometry:
        invalid = invalid or (width <= 0 or height <= 0 or left < 0 or top < 0 or
                              left + width > 640 or top + height > 256 or
                              list_left < 0 or list_top < 0 or list_width <= 0 or list_height <= 0 or
                              prop_visible <= 0 or prop_total < prop_visible or prop_top > prop_total or
                              len(buttons) != 2 or any(not row.startswith('button ') for row in buttons))
    if invalid:
        raise RuntimeError('Genre ListBrowser did not expose the selected native rows and PAL controls')


def choice_locale_hashes(snapshot, records):
    return {
        'csv_sha256': hashlib.sha256(snapshot.read_bytes()).hexdigest(),
        'records_sha256': hashlib.sha256(records.read_bytes()).hexdigest(),
    }


def choice_locale_expected_snapshots(before, language):
    """Apply the known fixture edits to the CSV bytes, independently of the product writer."""
    literal = {'french': b'Non pr\xe9cis\xe9', 'german': b'Keine Angabe'}[language]
    title = b'Edit French' if language == 'french' else b'Edit German'

    def replace_genre(data, title, old, new, cleared=None):
        row = re.compile(rb'^"";"%s";(.*);"%s";(.*);([0-9]+)$' % (re.escape(old), re.escape(title)), re.MULTILINE)
        data, count = row.subn(lambda match: b'"";"%s";%s;"%s";%s;%s' % (
            new, match[1], title, match[2], match[3] if cleared is None else cleared), data)
        if count != 1:
            raise RuntimeError(f'Unexpected choice-locale fixture row for {title!r}')
        return data

    # Saving keeps the empty location section. Mask 2 records a cleared genre and -1 a standalone game.
    unset = replace_genre(before, title, literal, b'Unknown', b'2')
    edited = replace_genre(unset, b'Edit Unset', b'Unknown', literal)
    added = edited + b'"";"%s";"";"";0;0;"";"Added Literal";"LauncherTest:locliteral.slave";0;-1;0;0;0;0;0\n' % literal
    final = added + b'"";"Unknown";"";"";0;0;"";"Added Unset";"LauncherTest:locunset.slave";0;-1;0;0;0;0;0\n'
    return {
        'info-cancel': before, 'info-unset-save': unset, 'info-literal-save': edited,
        'add-cancel': edited, 'add-literal': added, 'add-unset': final,
    }


def snapshot_matches_csv(snapshot, expected):
    """Compare native snapshot bytes exactly apart from each record's two title-rank hint bytes."""
    def without_title_ranks(data):
        if not data.startswith(SNAPSHOT_MAGIC):
            raise ValueError('Not a native saved-list snapshot')
        decode_snapshot(data)  # Validate text fields, bounded frames, both terminators and EOF.
        normalized = bytearray(data)
        offset = len(SNAPSHOT_MAGIC)

        def frame_length(maximum):
            nonlocal offset
            if offset + 2 > len(data):
                raise ValueError('Incomplete snapshot frame length')
            length = int.from_bytes(data[offset:offset + 2], 'big')
            offset += 2
            if length > maximum or offset + length > len(data):
                raise ValueError('Invalid snapshot frame length')
            return length

        while (length := frame_length(512)):
            offset += length
        max_row_length = 4 + sum(TEXT_CAPACITY.values()) + 9 * 4
        while (length := frame_length(max_row_length)):
            if length < 4:
                raise ValueError('Incomplete snapshot record header')
            normalized[offset:offset + 2] = b'\0\0'
            offset += length
        if offset != len(data):
            raise ValueError('Unexpected bytes after the snapshot')
        return bytes(normalized)

    try:
        return without_title_ranks(snapshot) == without_title_ranks(encode_snapshot(expected))
    except (ValueError, struct.error):
        return False


def verify_choice_locale_library(shared, args):
    language, reopen = CHOICE_LOCALES[args.workflow]
    before = smoke_snapshot(shared, 'before')
    final = smoke_snapshot(shared, 'after-exit')
    tool = smoke_record_tool(shared)
    shutil.copyfile(shared / SNAPSHOT_FILE, final)
    records = {'before': decode_smoke_snapshot(tool, before)}
    if (shared / SAVED_LIST_UPDATE_DRAWER).exists():
        raise RuntimeError('Choice locale run left its saved-list staging drawer')
    if reopen:
        verify_unchanged_saved_list(before, final)
        expected = read_smoke_records(before.parent / 'expected.records')
    else:
        if (before.parent / 'saves.log').read_bytes() != b'SSSS':
            raise RuntimeError('Expected exactly four successful locale editor saves')
        expected_snapshots = choice_locale_expected_snapshots(decode_snapshot(before.read_bytes()), language)
        unchanged = {'info-cancel': 'before', 'add-cancel': 'info-literal-save'}
        for stage, wanted in expected_snapshots.items():
            snapshot = smoke_snapshot(shared, stage)
            if not snapshot_matches_csv(snapshot.read_bytes(), wanted):
                raise RuntimeError(f'{stage}: saved location or record fields differ from the locale edit fixture')
            if stage in unchanged and snapshot.read_bytes() != smoke_snapshot(shared, unchanged[stage]).read_bytes():
                raise RuntimeError(f'{stage}: Cancel changed the saved snapshot bytes')
            records[stage] = decode_smoke_snapshot(tool, snapshot)
        verify_unchanged_saved_list(snapshot, final)
        expected = records['add-unset']
    expect_smoke_records(decode_smoke_snapshot(tool, final), expected, f'{language} locale library')
    verify_choice_locale_trace(shared, language, reopen, records)
    write_json_record(final.with_suffix('.json'), choice_locale_hashes(final, final.with_suffix('.records')))


def verify_choice_locale_trace(shared, language, reopen, records):
    all_caption, unset, info, add, literal, edit_name = {
        'french': ('Genre', 'Non précisé', 'Informations sur le jeu', 'Ajouter un jeu', 2, 'EditFrench'),
        'german': ('Genre', 'Keine Angabe', 'Spielinformationen', 'Spiel hinzufügen', 1, 'EditGerman'),
        'english': ('Genre', 'Unspecified', '', '', 0, ''),
    }[language]
    unset = '[1] ' + unset
    values = ['', 'Keine Angabe', 'Non précisé', 'Unknown', 'Unspecified']
    labels = [all_caption, *values[1:3], unset, values[4]]
    genre_caption = 'Genre : ' if language == 'french' else 'Genre: '
    stages = [
        ('wide-all', 0, ''), ('unset-filter', 3, ''), ('blank', 3, 'Blank'), ('legacy', 3, 'Legacy'),
        ('compact-unset', 3, 'Legacy'), ('french-filter', 2, ''), ('french', 2, 'French'),
        ('german-filter', 1, ''), ('german', 1, 'German'),
        ('english-filter', 4, ''), ('english', 4, 'English'),
    ]
    snapshots = {}
    if not reopen:
        stages += [
            ('edit-filter', literal, ''), ('edit-target', literal, edit_name), ('info-unset', literal, ''),
            ('reedit-filter', 3, ''), ('reedit-target', 3, 'EditUnset'), ('info-literal', 3, ''),
            ('add-start', 0, ''),
        ]
        snapshots = {
            'info-unset': 'info-unset-save', 'reedit-filter': 'info-unset-save', 'reedit-target': 'info-unset-save',
            'info-literal': 'info-literal-save', 'add-start': 'info-literal-save',
        }

    states = read_choice_states(shared / 'choice-states.tsv')
    if list(states) != [f'locale-{stage}' for stage, _, _ in stages]:
        raise RuntimeError(f'{language}: incomplete locale choice trace')
    for position, (stage, genre, selected) in enumerate(stages):
        state = states[f'locale-{stage}']
        context = f'{language}/{stage}'
        _, _, hidden, _, _, width, minimum, genre_width = state['header']
        if hidden or (width == minimum) != (position >= 4) or width < minimum or genre_width <= 0:
            raise RuntimeError(f'{context}: incorrect choice layout {state["header"]}')
        value = values[genre]
        if state['G'] != (genre, 0, value, labels):
            raise RuntimeError(f'{context}: incorrect live genre captions or value {state["G"]!r}')
        expected_rows = sorted(
            (row[3].decode('latin-1'), row[0], row[1].decode('latin-1'), row[10], row[11])
            for row in records[snapshots.get(stage, 'before')]
            if not genre or row[2] == value.encode('latin-1')
        )
        if sorted(state['rows']) != expected_rows:
            raise RuntimeError(f'{context}: visible rows do not match the saved genres')
        index, disabled, path, instance = state['S']
        expected_path = f'Games:Genres/{selected}.slave' if selected else ''
        if path != expected_path or disabled != (not selected) or instance != (0 if selected else -1):
            raise RuntimeError(f'{context}: unexpected selected row {state["S"]!r}')
        detail_genre = genre_caption + (value if value != 'Unknown' else '-')
        if selected and (not 0 <= index < len(state['rows']) or state['rows'][index][0] != path or
                         state['D'] != detail_genre):
            raise RuntimeError(f'{context}: selected row or its genre caption does not match')

    if not reopen:
        editor_labels = [unset, *values[1:3], values[4]]
        expected_editors = [[title, str(index), *editor_labels] for title, index in (
            (info, literal), (info, literal), (info, 0), (add, 0), (add, 0), (add, 0),
        )]
        observed = (shared / 'editor-genres.tsv').read_text(encoding='latin-1').splitlines()
        if [line.split('\t') for line in observed] != expected_editors:
            raise RuntimeError(f'{language}: editor genre captions or starting values do not match')


def verify_saved_list(shared, args):
    directory = verify_package(shared, args) if args.packaged else shared
    saved = directory / SNAPSHOT_FILE
    original = args.fixture or FIXTURE
    if args.workflow == 'core-suite':
        for check in CORE_CHECKS:
            status = (shared / f'{check}-app-result.txt').read_text(encoding='ascii').strip()
            if status != 'PASS':
                raise RuntimeError(f'{APP_DISPLAY_NAME} exited with a failure status during the {check} check')
    if args.launch:
        if args.time_launch:
            verify_timed_launch(shared, args)
        else:
            if getattr(args, 'search_launch', None):
                verify_search_launch(shared, args.search_launch)
            verify_launch(shared, saved, args.launch, args.save_stats_on_exit, args.launch_rows,
                          image_tooltype=args.launch == 'whdload', search=bool(getattr(args, 'search_launch', None)))
        return
    if args.workflow == 'real-whdload':
        verify_real_whdload(shared, saved, args.fixture)
        return
    if args.workflow == 'title-collision-real':
        expected = [
            ['0', title, 'Unknown', f'{SCAN_REPOSITORY}/Fixture Game/{filename}',
             '0', '0', '0', '0', '0', '', '0', '0', '']
            for filename, title in REAL_TITLE_COLLISION_GAMES.items()
        ]
        if sorted(saved_rows(saved)) != sorted(expected) or saved_locations(saved) != [SCAN_REPOSITORY]:
            raise RuntimeError('The real same-drawer scan did not preserve both embedded titles and paths')
        return

    if args.recover_save:
        verify_recovered_library(shared, args)
        return
    if args.workflow == 'skipped-rows':
        verify_damaged_library(shared, args)
        return
    if args.workflow in CHOICE_LOCALES:
        verify_choice_locale_library(shared, args)
        return
    if args.workflow in ('game-edit', 'edit-reopen', 'real-repositories', *METADATA_IMPORT_WORKFLOWS):
        verify_smoke_library(shared, args)
        return
    if args.workflow in GAME_DATA_BACKUP_WORKFLOWS:
        verify_game_data_backup(shared, args)
        return
    if args.workflow == GAME_DATA_RESTORE:
        verify_game_data_restore(shared, args)
        return
    if args.workflow == LOCATION_REMOVAL:
        verify_location_removal(shared, args)
        return
    if args.workflow == 'game-edit-title-instance':
        expected = saved_rows(original)
        actual = saved_rows(saved)
        if actual != expected or not expected or expected[0][0] != '2' or expected[0][9] != '':
            raise RuntimeError('Saving the displayed instance title changed the record or stored a custom Title')
        if (shared / LIBRARY_SNAPSHOTS / 'saves.log').read_bytes() != b'S':
            raise RuntimeError('Expected exactly one successful save for the instance-title editor check')
        verify_game_info_chooser(shared, 'Arcade', 144, require_picker=args.native,
                                 picker_selected=143, require_pal_geometry=True)
        print('PASS: instance 2 retained an empty custom Title after Save')
        return
    if args.packaged:
        if saved.exists():
            raise RuntimeError('The empty install unexpectedly created a games list')
        return
    if args.workflow == 'hidden-genres':
        expected = rows_with_membership(original, -1)
        expected[0][2] = 'Strategy'
        # A drawer's only slave takes the drawer name.
        expected.append(['0', 'scanned fixture', 'Unknown', 'LauncherTest:scanned fixture/Game.slave',
                         '0', '0', '0', '0', '0', '', '0', '0', ''])
        if saved_rows(saved) != expected:
            raise RuntimeError('The hidden-panel genre edit or scan saved unexpected records')
        initial = ['Unspecified', 'Arcade', 'Other', 'Strategy', 'Unused']
        edited = ['Unspecified', 'Fresh File', 'Other', 'Strategy', 'Unused']
        scanned = ['Unspecified', 'Fresh File', 'Strategy', 'Unused']
        choices = (shared / 'editor-genres.tsv').read_text(encoding='ascii').splitlines()
        observed = [line.split('\t') for line in choices]
        expected = [['Add Game', '0', *initial],
                    ['Game Information', '3', 'Unspecified', 'Strategy', 'Unused', 'Arcade'],
                    ['Add Game', '0', *edited], ['Game Information', '2', *scanned]]
        if observed != expected:
            raise RuntimeError(f'Hidden-panel editor choices: expected {expected!r}, got {observed!r}')
        print('PASS: both hidden-panel editors offered current record and file genres')
        return
    if args.workflow in ('joystick', 'joystick-autosense'):
        expected = saved_rows(original)
        expected[1][5:7] = ['1', '1']
        if ((shared / 'joystick-launch.txt').read_text(encoding='ascii').strip() != 'PASS' or
                saved_rows(saved) != expected):
            raise RuntimeError('Joystick launch or its saved play count did not match')
        return
    if args.workflow == 'repositories':
        expected = rows_with_membership(original, -1)
        for title, path in (('Added Repository Game', 'LauncherTest:Added/AddedRepositoryGame/Run.slave'),
                            ('Existing Repository Game', 'LauncherTest:Bench/Games/ExistingRepositoryGame/Run.slave')):
            expected.append(['0', title, 'Unknown', path, '0', '0', '0', '0', '0', '', '0', '0', ''])
        if saved_rows(saved) != expected:
            raise RuntimeError('Save followed by scan did not visit repositories in reverse file order')
        if saved_locations(saved) not in (
                ['BENCH:Empty', 'BENCH:Games', 'LauncherTest:Added', 'OFFLINE:Archive'],
                ['BENCH:Empty', 'BENCH:Games', 'LauncherTest:Added', 'RTEST:', 'OFFLINE:Archive']):
            raise RuntimeError('Save & Scan did not persist the exact scanned locations')
        if (shared / 'first-app-result.txt').read_text(encoding='ascii').strip() != 'PASS':
            raise RuntimeError(f'{APP_DISPLAY_NAME} did not exit cleanly before reopening repositories after restart')
        return
    if args.workflow == 'scan-outcomes':
        # A completed scan with no saved locations forgets every scanned game.
        if saved_rows(saved):
            raise RuntimeError('The persisted library differs after Save Locations or the failed library save')
        if saved_locations(saved) != []:
            raise RuntimeError('The failed library save changed the saved empty location list')
        return
    if args.workflow in ('scan-repositories', 'title-storage'):
        expected = rows_with_membership(original, -1) if args.workflow == 'scan-repositories' else []
        for drawer, title in SAVED_REPO_GAMES:
            expected.append(['0', title, 'Unknown', f'LauncherTest:{drawer}/Game.slave',
                             '0', '0', '0', '0', '0', '', '0', '0', ''])
        scanned = shared / 'scanned-after-reopen.csv' if args.workflow == 'title-storage' else saved
        if saved_rows(scanned) != expected:
            raise RuntimeError('Saved multi-repository scan results did not match')
        if saved_locations(scanned) != [
                'LauncherTest:First Repository', 'LauncherTest:Missing Repository',
                'LauncherTest:Second Repository']:
            raise RuntimeError('Saved multi-repository locations did not match')
        if args.workflow == 'title-storage':
            for row in expected:
                if row[1] == 'Repository Alpha':
                    row[9] = 'Repository Alias'
            if saved_rows(shared / 'scanned-before-reopen.csv') != expected:
                raise RuntimeError('The manual title or its discovered fallback did not survive rescan')
            for stage in ('scan', 'reopen'):
                if read_guest_status(shared / f'{stage}-app-result.txt') != 'PASS':
                    raise RuntimeError(f'{APP_DISPLAY_NAME} did not exit cleanly after the {stage} check')
            standalone = ['0', 'added', 'Unknown', f'LauncherTest:{APP_FILE_STEM}',
                          '0', '0', '0', '0', '-1', '', '0', '0', '']
            if saved_rows(saved) != [standalone]:
                raise RuntimeError('The first standalone add saved an unexpected library')
        return
    if args.workflow == 'settings':
        verify_unchanged_saved_list(original, saved, source_fixture=True)
        if read_guest_status(shared / 'settings-first-app-result.txt') != 'PASS':
            raise RuntimeError(f'{APP_DISPLAY_NAME} did not exit cleanly before restarting with new settings')
        return
    if args.workflow == 'real-icon' and not filecmp.cmp(
            SQRXZ / 'Sqrxz.info', shared / 'Sqrxz-after-cancel.info', shallow=False):
        raise RuntimeError('Game Launch Options changed the real Sqrxz icon after Cancel')
    if args.workflow == 'chipset':
        verify_chipset_library(shared, original, saved)
        return
    if args.scan:
        expected = rows_with_membership(original, -1)
        expected.append(['0', SCAN_GAME_TITLE, 'Unknown', SCAN_GAME_PATH,
                         '0', '0', '0', '0', '0', '', '0', '0', ''])
        if saved_rows(saved) != expected:
            raise RuntimeError('Saved scan results did not match the expected game list')
        if (shared / SAVED_LIST_UPDATE_DRAWER).exists():
            raise RuntimeError('Scan left its temporary save drawer behind')
        if saved_locations(saved) != [SCAN_REPOSITORY]:
            raise RuntimeError('The scan did not persist its repository location metadata')
    else:
        verify_unchanged_saved_list(original, saved, source_fixture=True)


def verify_chipset_library(shared, original, saved):
    tool = smoke_record_tool(shared)
    expected = record_rows(dump_records(tool, original))
    keep_paths = {SCAN_GAME_PATH.encode('ascii'), CHOICE_REORDER_PATH.encode('ascii')}
    for row in expected:
        if row[8] == 0 and row[3] not in keep_paths:
            row[8] = -1
    by_path = {row[3]: row for row in expected}

    def check(path, stage):
        expect_smoke_records(decode_smoke_snapshot(tool, path),
                             expected, stage)

    by_path[b'Games:Chipset/SkyChase.slave'][9] = b'Dune Arcade'
    check(shared / 'before-scan.csv', 'Before scoped scan')
    check(shared / 'scan-reordered.csv', 'After first scoped scan')
    by_path[SCAN_GAME_PATH.encode('ascii')][12] = b'ECS'
    check(shared / 'scan-updated.csv', 'After scoped rescan')
    by_path[b'Games:Chipset/FileSolo.slave'][2] = b'Arcade'
    by_path[b'Games:Chipset/RecordSolo.slave'][2] = b'File Solo'
    check(saved, 'After choice edits')
    if (shared / SAVED_LIST_UPDATE_DRAWER).exists():
        raise RuntimeError('Scan or edit left its temporary save drawer behind')


def verify_unchanged_saved_list(original, saved, *, source_fixture=False):
    expected = original.read_bytes()
    if source_fixture:
        expected = encode_snapshot(expected)
    if expected != saved.read_bytes():
        raise RuntimeError('Launcher modified the saved game list')


def stage_interrupted_save(shared, state):
    drawer = shared / SAVED_LIST_UPDATE_DRAWER
    drawer.mkdir()
    if state == 'drawer':
        return

    (drawer / 'write.lock').touch()
    if state in ('staged', 'backup'):
        (drawer / STAGED).write_bytes(b'Incomplete replacement\n')
    if state == 'backup':
        (shared / SNAPSHOT_FILE).rename(drawer / PREVIOUS)
    elif state == 'promoted':
        (drawer / PREVIOUS).write_bytes(b'Obsolete copy\n')


def verify_recovered_library(shared, args):
    tool = smoke_record_tool(shared)
    before = smoke_snapshot(shared, 'before')
    startup = smoke_snapshot(shared, 'startup')
    verify_unchanged_saved_list(before, startup)
    expected = read_smoke_records(before.with_suffix('.records'))
    expect_smoke_records(decode_smoke_snapshot(tool, startup), expected, 'Recovered startup library')
    if (shared / LIBRARY_SNAPSHOTS / 'saves.log').read_bytes() != b'S':
        raise RuntimeError('Expected exactly one successful native scan save after recovery')
    if (shared / SAVED_LIST_UPDATE_DRAWER).exists():
        raise RuntimeError('Scan left its temporary save drawer behind')
    expected.append([0, SCAN_GAME_TITLE.encode('ascii'), b'Unknown', SCAN_GAME_PATH.encode('ascii'),
                     0, 0, 0, 0, 0, b'', 0, 0, b''])
    expect_smoke_records(read_smoke_records(shared / LIBRARY_SNAPSHOTS / 'scan-before-save.records'),
                         expected, 'Live recovered scan before promotion')
    final = smoke_snapshot(shared, 'after-exit')
    shutil.copyfile(shared / SNAPSHOT_FILE, final)
    verify_unchanged_saved_list(smoke_snapshot(shared, 'scan-save'), final)
    expect_smoke_records(decode_smoke_snapshot(tool, final), expected, 'Saved scan after recovery')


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
            raise RuntimeError('Another WinUAE run or cleanup is in progress') from None
        yield


def new_run_directory(prefix, *, keep=False):
    work = Path(tempfile.mkdtemp(prefix=f'{prefix}-', dir=BASE))
    (work / RUN_MARKER).write_bytes(RUN_MARKER_CONTENT)
    if keep:
        (work / KEEP_MARKER).touch()
    return work


def managed_run_timestamp(work):
    marker = work / RUN_MARKER
    if not marker.is_symlink() and marker.is_file() and marker.read_bytes() == RUN_MARKER_CONTENT:
        return marker.stat().st_mtime
    return None


def managed_runs():
    for work in BASE.iterdir():
        name = RUN_NAME.fullmatch(work.name)
        if name and not work.is_symlink() and work.is_dir():
            timestamp = managed_run_timestamp(work)
            if timestamp is not None:
                yield name[1], timestamp, work


def winuae_is_running():
    configured = PureWindowsPath(EXE).stem.replace("'", "''")
    return bool(powershell(
        f"if ((Get-Process).Name | Where-Object {{ $_ -in 'winuae','winuae64','{configured}' }}) {{ \"RUNNING\" }}"))


def remove_old_runs(inputs=(), *, minimum_runs=0):
    try:
        cutoff = time.time() - RUN_RETENTION_DAYS * 86400
        protected = [path.resolve() for path in inputs if path is not None]
        base = BASE.resolve()
        groups = {}
        for kind, created, work in managed_runs():
            if not any(path.is_relative_to(base / work.name) for path in protected):
                kept = (work / KEEP_MARKER).exists()
                groups.setdefault((kind, kept), []).append((created, work))
        old = []
        for (kind, kept), runs in groups.items():
            limit = RUN_RETENTION_LIMIT
            if kind == 'run':
                limit = max(limit, minimum_runs)
            if not kept and kind == 'ui-bench':
                limit = UI_BENCH_RETENTION_LIMIT
            old.extend(work for index, (created, work) in enumerate(sorted(runs, reverse=True))
                       if index >= limit or created < cutoff)
        if old and not winuae_is_running():
            for work in old:
                shutil.rmtree(work)
            print(f'Removed {len(old)} old WinUAE run(s)')
    except (OSError, subprocess.CalledProcessError) as exc:
        print(f'WARNING: automatic run cleanup could not finish: {exc}', file=sys.stderr)


@contextmanager
def retained_runs(inputs=(), *, minimum_runs=0):
    with runner_lock():
        remove_old_runs(inputs)
        try:
            yield
        finally:
            remove_old_runs(inputs, minimum_runs=minimum_runs)


def allocated_run_bytes(work):
    return sum((Path(directory) / name).lstat().st_blocks * 512
               for directory, _, names in os.walk(work, followlinks=False)
               for name in names)


def prune_runs(argv):
    parser = argparse.ArgumentParser(prog='smoke.py prune', description='Preview or delete old WinUAE runs.')
    parser.add_argument('--days', type=int, default=RUN_RETENTION_DAYS,
                        help='minimum age in days (default: %(default)s, 0 for all)')
    parser.add_argument('--delete', action='store_true', help='delete the listed run directories')
    parser.add_argument('--include-kept', action='store_true',
                        help='also list runs retained for debugging')
    args = parser.parse_args(argv)
    if args.days < 0:
        parser.error('--days must be zero or greater')
    if not BASE.is_dir():
        print(f'No WinUAE runs under {BASE}')
        return

    with runner_lock():
        cutoff = time.time() - args.days * 86400
        runs = sorted(work for _, created, work in managed_runs()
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
        print(f'{len(runs)} WinUAE run(s) {"removed" if args.delete else "eligible for removal"} '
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


def probe_identity_header():
    return (
        f'#define APP_DISPLAY_NAME {json.dumps(APP_DISPLAY_NAME)}\n'
        f'#define APP_FILE_STEM {json.dumps(PACKAGE_DRAWER)}\n'
        f'#define APP_PREFERENCES_FILE {json.dumps(PREFERENCES_FILE)}\n'
    )


def build_once(inputs, output, *command, **options):
    """Run a build command, or copy its output if this process already built the same inputs."""
    # The toolchain container embeds its UTC date. Either image pin can change during a long suite.
    inputs = (inputs, time.strftime('%F', time.gmtime()),
              *((ROOT / 'config' / name).read_bytes() for name in ('gcc-image', 'vbcc-image')))
    if inputs in BUILT:
        output.parent.mkdir(exist_ok=True)
        output.write_bytes(BUILT[inputs])
        return
    run(*command, **options)
    BUILT[inputs] = output.read_bytes()


def build_probe(shared, source, *, wait_for_window=False, launch_image_tooltype=False, extra_cflags=''):
    # Guest executable names are also used by the guest scripts and workflow reports.
    source_file = f'{source.replace("-", "_")}.c'
    shutil.copyfile(TESTS / source_file, shared / source_file)
    if source in ('native-input', 'snapshot-frame', 'package-probe', 'launch-fixture'):
        (shared / 'product-identity.h').write_text(probe_identity_header(), encoding='ascii')
    if source in ('native-input', 'launch-fixture'):
        shutil.copyfile(TESTS / 'launch_clock.h', shared / 'launch_clock.h')
    if source == 'native-input':
        shutil.copyfile(ROOT / 'src/shortcuts.h', shared / 'shortcuts.h')
        for header in TESTS.glob('*_input.h'):
            shutil.copyfile(header, shared / header.name)
    if source == 'launch-fixture':
        shutil.copyfile(TESTS / 'saved_list_input.h', shared / 'saved_list_input.h')
    cflags = '-DSMOKE_WAIT_FOR_WINDOW ' if wait_for_window else ''
    cflags += extra_cflags + (' ' if extra_cflags else '')
    if launch_image_tooltype:
        cflags += '-DSMOKE_LAUNCH_IMAGE_TOOLTYPE '
    inputs = (cflags, (shared / source_file).read_bytes(),
              *((header.name, header.read_bytes()) for header in sorted(shared.glob('*.h'))))
    build_once(inputs, shared / source, str(TOOLCHAIN), str(shared), '/bin/sh', '-c',
               f'vc +aos68k -cpu=68000 -O2 -c99 -I"$NDK32_INC" {cflags}"$1" -lamiga -o "$2"',
               'compile-probe', source_file, source, env={**os.environ, 'AMIGA_TOOLCHAIN': 'vbcc'})


def stage_app_script(shared, fault, workbench_start=False, packaged=False, desktop_start=False, *, case=None,
                     package_cpu=None):
    directory = shared if case is None else shared / case
    output = 'LauncherTest:' if case is None else f'LauncherTest:{case}/'
    status = output + ('app-result.txt' if case is None else 'app-result.tmp')
    member = f'{PACKAGE_DRAWER}.000' if package_cpu == '68000' else PACKAGE_DRAWER
    executable = f'LauncherTest:{PACKAGE_DRAWER}/{member}' if packaged else f'LauncherTest:{PACKAGE_DRAWER}'
    launch = f'C:WBLoad {executable}' if workbench_start else executable
    if desktop_start:
        build_probe(shared, 'workbench-start')
        launch = f'LauncherTest:workbench-start {executable}'
    on_success = ''
    if fault == 'app-exit':
        # Let the standard app handle its UI, then return an error from the launch command.
        (directory / 'fail-after-app').write_text(f'FailAt 21\n{executable}\nQuit 10\n',
                                                 encoding='ascii')
        launch = f'Execute {output}fail-after-app'
    elif fault == 'changed-fixture':
        on_success = f'  C:Echo changed >>LauncherTest:{SNAPSHOT_FILE}\n'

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


def stage_launch(shared, case, save_on_exit, keep_app_icon=False, total=2, *, timed=False, library=None, search=None):
    if search:
        (shared / SNAPSHOT_FILE).write_bytes(EMPTY_LIBRARY + encode_launch_rows(search_launch_rows()))
    elif library is None:
        (shared / SNAPSHOT_FILE).write_bytes(launch_csv(case, total=total))
    else:
        stage_real_launch_csv(shared, library)
    drawer = shared / 'Launch Drawer'
    drawer.mkdir()
    (drawer / 'Space Game.slave').touch()
    if case == 'whdload' and not timed:
        build_probe(shared, 'launch-fixture', launch_image_tooltype=True)
    else:
        build_probe(shared, 'launch-fixture')
    shutil.copyfile(shared / 'launch-fixture', drawer / 'Workbench Game')
    preferences = launch_preferences(save_on_exit, real_library=library is not None, search=search)
    (shared / 'launch.prefs').write_text(preferences, encoding='ascii')
    fixture_mode = 'SETUP_KEEP_APP_ICON' if keep_app_icon else 'SETUP'
    stop_on_error = 'IF WARN\n  C:Echo FAIL >LauncherTest:result.txt\n  Quit 10\nENDIF\n'
    return (
        f'C:Copy LauncherTest:launch.prefs ENVARC:{PREFERENCES_FILE}\n'
        + (stop_on_error if timed else '')
        + f'LauncherTest:launch-fixture {fixture_mode} >LauncherTest:launch-setup.log\n'
        + stop_on_error
    )


def stage_timed_launch(shared):
    library = f'{LAUNCH_BENCH_DRAWER}/{SNAPSHOT_FILE}'
    (shared / 'run-native-app').write_text(
        'FailAt 21\n'
        'Stack 65536\n'
        f'CD {LAUNCH_BENCH_DRAWER}\n'
        f'{LAUNCH_BENCH_DRAWER}/{PACKAGE_DRAWER} >LauncherTest:app.log\n'
        'IF NOT WARN\n'
        f'  C:Copy {library} LauncherTest:launch-after.csv\n'
        '  IF NOT WARN\n'
        '    C:Echo PASS >LauncherTest:app-result.txt\n'
        '    Quit\n'
        '  ENDIF\n'
        'ENDIF\n'
        'C:Echo FAIL >LauncherTest:app-result.txt\n', encoding='ascii')
    return (
        f'C:Assign LauncherApp: {LAUNCH_BENCH_DRAWER}\n'
        f'C:Copy {library} LauncherTest:launch-before.csv\n'
        'IF WARN\n'
        '  C:Echo FAIL >LauncherTest:result.txt\n'
        '  Quit 10\n'
        'ENDIF\n'
    )


def stage_real_whdload(shared, file_log):
    shutil.copytree(SQRXZ, shared / 'Sqrxz')
    (shared / 'whdload.prefs').write_text(
        'NoNetwork\nNoReq\nSplashDelay=0\nConfigDelay=0\nWriteDelay=0\n'
        'CoreDumpPath=LauncherTest:\nExecuteCleanup=Execute LauncherTest:whdload-cleanup\n',
        encoding='ascii')
    (shared / 'whdload-cleanup').write_text(
        f'C:Copy LauncherTest:{SNAPSHOT_FILE} LauncherTest:before-quit.csv\n'
        'IF WARN\n  Quit 10\nENDIF\n'
        'C:Echo RETURNED >LauncherTest:whdload-return.txt\n', encoding='ascii')
    (shared / 'launch.prefs').write_text('save_stats_on_exit=1\n', encoding='ascii')
    build_probe(shared, 'whdload-options')
    option = '' if file_log else ' NOFILELOG'
    stop_on_error = 'IF WARN\n  C:Echo FAIL >LauncherTest:result.txt\n  Quit 10\nENDIF\n'
    return stop_on_error.join((
        'C:Version C:WHDLoad FILE >LauncherTest:whdload-version.txt\n',
        'C:Copy LauncherTest:whdload.prefs S:WHDLoad.prefs\n',
        f'C:Copy LauncherTest:launch.prefs ENVARC:{PREFERENCES_FILE}\n',
        f'LauncherTest:whdload-options{option}\n',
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
    verify_unchanged_saved_list(fixture, shared / 'before-quit.csv', source_fixture=True)
    expected = saved_rows(fixture)
    expected[0][5:7] = ['1', '1']
    if saved_rows(saved) != expected:
        raise RuntimeError(f'Returning to {APP_DISPLAY_NAME} did not persist the expected play count')
    for name in ('Sqrxz.Slave', 'Disk.1'):
        if not filecmp.cmp(SQRXZ / name, shared / 'Sqrxz' / name, shallow=False):
            raise RuntimeError(f'Sqrxz changed its original {name}')
    print(f'PASS: {version} recorded {reads} Sqrxz disk reads, returned and kept the play count')


def instrument_editor_rows(build):
    source = build / 'src/native_list_view.c'
    text = source.read_text(encoding='utf-8')
    observer = r'''static void recordEditorRows(const struct NativeListView *view, const char *event)
{
	if (view->choices.genres.selected)
		return;
	FILE *file = fopen("LauncherTest:editor-rows.txt", "a");
	if (!file)
		return;
	const struct GameRecord *game = nativeListSelection(view);
	ULONG top = ~0UL;
	GetAttr(LISTBROWSER_Top, view->games, &top);
	fprintf(file, "%s %lu %ld %ld %s", event, view->groupIndex, (LONG)top,
		(LONG)nativeAttribute(view->games, LISTBROWSER_Selected, ~0UL), game ? game->path : "-");
	for (struct Node *node = view->rows.lh_Head; node->ln_Succ; node = node->ln_Succ)
	{
		game = nativeRowData(node);
		if (!strcmp(game->title, "tied") || !strcmp(game->customTitle, "tied"))
			fprintf(file, " %s", game->path);
	}
	fprintf(file, "\n");
	fclose(file);
}

'''
    for anchor, replacement in (
        ('enum NativeListUpdate updateNativeList(', observer + 'enum NativeListUpdate updateNativeList('),
        ('struct GameListTransition change =', 'if (event == GAME_LIST_TOOLTYPES)\n'
         '\t\trecordEditorRows(view, "before");\n\tstruct GameListTransition change ='),
        ('refreshed:', 'refreshed:\n\tif (event == GAME_LIST_TOOLTYPES || event == GAME_LIST_FILTER)\n'
         '\t\trecordEditorRows(view, event == GAME_LIST_TOOLTYPES ? "save" : "filter");'),
        ('sortByClickedColumn(view, window);', 'sortByClickedColumn(view, window);\n'
         '\t\trecordEditorRows(view, view->sortColumn == COL_TITLE ? "title" :\n'
         '\t\t\tview->sortColumn == COL_YEAR ? "year" : "unexpected");'),
    ):
        if text.count(anchor) != 1:
            raise RuntimeError(f'Cannot observe editor rows at {anchor}')
        text = text.replace(anchor, replacement)
    source.write_text('#include <stdio.h>\n' + text, encoding='utf-8')


def verify_editor_rows(shared):
    rows = [line.split() for line in (shared / 'editor-rows.txt').read_text('ascii').splitlines()]
    target = 'LauncherTest:edits/tied.slave'
    tied = [target, 'LauncherTest:edits/alias.slave']
    expected = [
        ('title', '0', tied), ('before', '0', tied), ('save', '0', tied),
        ('year', '0', tied[::-1]), ('title', '0', tied[::-1]),
        ('filter', '2', [target]), ('filter', '0', tied), ('filter', '2', [target]),
        ('before', '2', [target]), ('save', '2', [target]), ('filter', '0', tied),
    ]
    if [(r[0], r[1], r[5:]) for r in rows] != expected:
        raise RuntimeError(f'Unexpected editor sorts, group or tied paths: {rows}')
    for before, saved, index in ((rows[1], rows[2], 42), (rows[8], rows[9], 1)):
        if (before[2:] != saved[2:] or saved[3:5] != [str(index), target] or
                not (0 < int(saved[2]) <= index if index == 42 else int(saved[2]) == 0)):
            raise RuntimeError(f'Wrong scroll or selection across tooltype Save: {before} -> {saved}')


def instrument_title_storage(build):
    source = build / 'src/native_list_view.c'
    text = source.read_text(encoding='utf-8')
    anchor = '\treturn NATIVE_LIST_REFRESHED;'
    observer = '''	/* The driver removes the previous snapshot before each change.
	 * Skip the empty startup list so its stale file cannot block the scan writer. */
	if ((event == GAME_LIST_EDIT || event == GAME_LIST_TOOLTYPES || event == GAME_LIST_RELOAD) &&
	    view->rows.lh_Head->ln_Succ)
	{
		struct Node *row = view->rows.lh_Head;
		ULONG game = 0, title = 0;
		GetListBrowserNodeAttrs(row, LBNA_UserData, &game, LBNA_Column, COL_TITLE,
			LBNCA_Text, &title, TAG_DONE);
		FILE *snapshot = fopen("LauncherTest:title-storage.txt", "w");
		if (snapshot)
		{
			fprintf(snapshot, "%lx\\n%s\\n", game, title ? (const char *)title : "");
			fclose(snapshot);
		}
	}
'''
    if text.count(anchor) != 1:
        raise RuntimeError('Cannot observe the rebuilt ListBrowser node text')
    source.write_text('#include <stdio.h>\n\n' + text.replace(anchor, observer + anchor), encoding='utf-8')


def instrument_repositories(build):
    source = build / 'src/native_repositories.c'
    shutil.copyfile(TESTS / 'repositories_input.h', source.with_name('repositories_input.h'))
    text = source.read_text(encoding='utf-8')
    anchors = (
        ('static void repositoryMessage',
         '#define SMOKE_REPOSITORY_GEOMETRY\n#include "repositories_input.h"\n\nstatic void repositoryMessage'),
        ('\tstruct Window *window = dialog->window;\n',
         '\tstruct Window *window = dialog->window;\n'
         '\trecordRepositoryGeometry(window, browser, remove, primary, rows);\n'),
        ('\t\t}\n\t}\n}\n\nBOOL chooseNativeScanDrawers',
         '\t\t}\n\t\trecordRepositoryGeometry(window, browser, remove, primary, rows);\n'
         '\t}\n}\n\nBOOL chooseNativeScanDrawers'),
    )
    for anchor, replacement in anchors:
        if text.count(anchor) != 1:
            raise RuntimeError('Cannot attach the repository editor observer')
        text = text.replace(anchor, replacement)
    source.write_text(text, encoding='utf-8')


def instrument_repository_status(build):
    source = build / 'src/native_main.c'
    text = source.read_text(encoding='utf-8')
    anchor = 'static void drawStatus(struct NativeWindow *ui, const char *text)\n{\n'
    observer = '''\tFILE *file = fopen("LauncherTest:scan-status.txt", "w");
\t/* The input driver can briefly hold the shared lock while reading the previous status. */
\tfor (int attempt = 0; !file && attempt < 20; attempt++)
\t{
\t\tDelay(1);
\t\tfile = fopen("LauncherTest:scan-status.txt", "w");
\t}
\tif (file)
\t{
\t\tfprintf(file, "%s\\n", text ? text : "");
\t\tfclose(file);
\t}
'''
    if text.count(anchor) != 1:
        raise RuntimeError('Cannot attach the repository scan status observer')
    source.write_text(text.replace(anchor, anchor + observer), encoding='utf-8')


def instrument_scan_success_requester(build):
    """Record the exact localized arguments passed to the successful scan requester."""
    source = build / 'src/native_main.c'
    text = source.read_text(encoding='utf-8')
    call = 'showNativeMessage(window, catalogMessage(GLMSG_SCAN_DRAWERS_TITLE),'
    anchor = call + ' message);'
    declaration = ''
    if anchor not in text:
        count = 'countMessage(text, GLMSG_SCAN_STATUS_ADDED_NONE, result.added)'
        anchor = call + '\n\t\t\t' + count + ');'
        declaration = f'\n\t\t\tconst char *message = {count};'
    observer = '{' + declaration + '''\n\t\t\tFILE *file = fopen("LauncherTest:scan-success-requesters.txt", "a");
			if (file)
			{
				fprintf(file, "%s\\n%s\\n%s\\n", catalogMessage(GLMSG_SCAN_DRAWERS_TITLE),
					catalogMessage(GLMSG_ACKNOWLEDGE_OK), message);
				fclose(file);
			}
			showNativeMessage(window, catalogMessage(GLMSG_SCAN_DRAWERS_TITLE), message);
		}'''
    if text.count(anchor) != 1:
        raise RuntimeError('Cannot attach the successful scan requester observer')
    source.write_text(text.replace(anchor, observer), encoding='utf-8')


def probe_source_path(build, name, previous_name):
    """Use the filenames in a probe's staged revision, including older source exports."""
    path = build / 'src' / name
    return path if path.is_file() else path.with_name(previous_name)


def native_main_source(build):
    return probe_source_path(build, 'native_main.c', 'nativeMain.c')


def stage_record_dump(src):
    for name in ('library_record_dump.h', 'library_record_view.h'):
        shutil.copyfile(TESTS.parent / name, src / name)


def instrument_damaged_library(build):
    app = native_main_source(build)
    save_source = build / 'src/saved_list_file.c'
    text = save_source.read_text(encoding='utf-8')
    definitions = re.findall(r'^static enum SavedListSaveResult saveList'
                             r'(\(struct SavedListSession \*session, const struct \w+ \*(\w+)\))\n\{',
                             text, re.M)
    if len(definitions) != 1:
        raise RuntimeError('Cannot attach the saved-list attempts observer')
    parameters, snapshot = definitions[0]
    anchor = '\nenum SavedListSaveResult saveSavedList('
    if text.count(anchor) != 1:
        raise RuntimeError('Cannot attach the saved-list observer before callers')
    # VBCC upgrades stdio append to an exclusive lock. The input driver polls this file.
    observer = f'''
static enum SavedListSaveResult saveList{parameters}
{{
\tenum SavedListSaveResult result = saveListWithoutTrace(session, {snapshot});
\tchar attempt[] = {{
\t\tresult == SAVED_LIST_WARN_PROTECTED || result == SAVED_LIST_PROTECTED ? 'P' : 'W', '\\n'
\t}};
\tBPTR trace = Open("LauncherTest:saved-list-attempts.log", MODE_READWRITE);
\tBOOL observed = FALSE;
\tif (trace)
\t{{
\t\tBOOL written = Seek(trace, 0, OFFSET_END) != -1 && Write(trace, attempt, sizeof(attempt)) == sizeof(attempt);
\t\tobserved = Close(trace) && written;
\t}}
\tif (!observed)
\t\tputs("{SAVED_LIST_TRACE_FAILURE}");
\treturn result;
}}
'''
    text = text.replace('static enum SavedListSaveResult saveList(',
                        'static enum SavedListSaveResult saveListWithoutTrace(', 1)
    save_source.write_text(text.replace(anchor, observer + anchor), encoding='utf-8')
    for source, anchor, log, value in (
        (app, 'static void showErrorText(struct Window *window, const char *message)\n{',
         'warning', 'message'),
        (build / 'src/saved_list_file.c', 'static BPTR acquireUpdate(const struct UpdateDrawer *update)\n{',
         'update', '"acquire"'),
    ):
        text = source.read_text(encoding='utf-8')
        if text.count(anchor) != 1:
            raise RuntimeError(f'Cannot attach the saved-list {log} observer')
        note = (f'\n\tFILE *observation = fopen("LauncherTest:saved-list-{log}.log", "a");'
                f'\n\tif (observation)\n\t{{\n\t\tfputs({value}, observation);'
                '\n\t\tfputc(\'\\n\', observation);\n\t\tfclose(observation);\n\t}')
        source.write_text(text.replace(anchor, anchor + note), encoding='utf-8')
    stage_record_dump(app.parent)
    text = app.read_text(encoding='utf-8')
    anchor = '\tenum SavedListLoadResult loadResult = loadSavedList(&session.savedList);'
    if text.count(anchor) != 1:
        raise RuntimeError('Cannot capture native records immediately after the load attempt')
    header = '#include "version.h"'
    if text.count(header) != 1:
        raise RuntimeError('Cannot include the native record dump observer')
    text = text.replace(header, header + '\n#include "library_record_dump.h"')
    app.write_text(text.replace(anchor, anchor + f'''
\tconst char *loadedRecords = "LauncherTest:{LIBRARY_SNAPSHOTS}/loaded.records";
\tFILE *loadCapture = fopen(loadedRecords, "wb");
\tif (loadCapture)
\t{{
\t\tBOOL dumped = dumpLibraryRecords(loadCapture);
\t\tif (fclose(loadCapture) || !dumped)
\t\t\tremove(loadedRecords);
\t}}
'''), encoding='utf-8')


def instrument_smoke_saves(build, *, capture_scan=False, capture_import=False):
    source = native_main_source(build)
    text = source.read_text(encoding='utf-8')
    anchor = '\treportListSaveResult(window, saveResult);'
    if 'savePlayHistory(savedList)' not in text:
        anchor = '\treportListSaveResult(window, saveSavedList(savedList));'
    if text.count(anchor) != 1:
        raise RuntimeError('Cannot attach the native saved-list completion observer')
    observer = f'''
\tchar saveAttempt = saveResult == SAVED_LIST_SAVED || saveResult == SAVED_LIST_SAVED_CLEANUP_FAILED ? 'S' : 'F';
\tBPTR saveTrace = Open("LauncherTest:{LIBRARY_SNAPSHOTS}/saves.log", MODE_READWRITE);
\tBOOL saveTraceWritten = FALSE;
\tif (saveTrace)
\t{{
\t\tBOOL written = Seek(saveTrace, 0, OFFSET_END) != -1 && Write(saveTrace, &saveAttempt, 1) == 1;
\t\tsaveTraceWritten = Close(saveTrace) && written;
\t}}
\tif (!saveTraceWritten)
\t\tputs("{SAVED_LIST_TRACE_FAILURE}");
'''
    replacement = observer + '\treportListSaveResult(window, saveResult);'
    if 'savePlayHistory(savedList)' not in text:
        replacement = '\tenum SavedListSaveResult saveResult = saveSavedList(savedList);' + replacement
    text = text.replace(anchor, replacement)
    editor = build / 'src/native_game_edit.c'
    editor_text = editor.read_text(encoding='utf-8')
    edit_anchor = 'enum SavedListSaveResult result = saveEditedGameList(session, game, &draft);'
    if edit_anchor not in editor_text:
        edit_anchor = 'enum SavedListSaveResult result = saveEditedGameList(session, game, &draft, metadataDraft);'
    if editor_text.count(edit_anchor) != 1:
        raise RuntimeError('Cannot attach the Edit Information save completion observer')
    edit_observer = f'''
	char saveAttempt = result == SAVED_LIST_SAVED || result == SAVED_LIST_SAVED_CLEANUP_FAILED ? 'S' : 'F';
	BPTR saveTrace = Open("LauncherTest:{LIBRARY_SNAPSHOTS}/saves.log", MODE_READWRITE);
	BOOL saveTraceWritten = FALSE;
	if (saveTrace)
	{{
		BOOL written = Seek(saveTrace, 0, OFFSET_END) != -1 && Write(saveTrace, &saveAttempt, 1) == 1;
		saveTraceWritten = Close(saveTrace) && written;
	}}
	if (!saveTraceWritten)
		puts("{SAVED_LIST_TRACE_FAILURE}");
'''
    editor.write_text(editor_text.replace(edit_anchor, edit_anchor + edit_observer), encoding='utf-8')
    # Game menu quick edits save through the same edited-row replacement.
    quick_anchor = '\tenum SavedListSaveResult saved = saveEditedGameList(&session->savedList, game, &draft);\n'
    if text.count(quick_anchor) != 1:
        raise RuntimeError('Cannot attach the quick edit save completion observer')
    text = text.replace(quick_anchor, quick_anchor + edit_observer.replace('result ==', 'saved =='))
    if capture_import:
        importer = build / 'src/metadata_import.c'
        import_text = importer.read_text(encoding='utf-8')
        import_anchor = '\t\t\tresult.save = saveUpdatedGameList(session, writeImportRow, &draft);'
        if import_text.count(import_anchor) != 1:
            raise RuntimeError('Cannot attach the metadata import save observer')
        import_text = import_text.replace('#include <stdlib.h>', '#include <stdio.h>\n#include <stdlib.h>', 1)
        importer.write_text(import_text.replace(import_anchor, import_anchor + observer.replace('saveResult', 'result.save')),
                            encoding='utf-8')
    if capture_scan:
        repository = build / 'src/repository.c'
        repository_text = repository.read_text(encoding='utf-8')
        scan_anchor = '\tresult.save = saveRepositoryScan(session, draft);'
        if repository_text.count(scan_anchor) != 1:
            raise RuntimeError('Cannot capture live repository records before saveRepositoryScan')
        stage_record_dump(source.parent)
        header = '#include "library_games.h"'
        if repository_text.count(header) != 1:
            raise RuntimeError('Cannot include the repository record dump observer')
        repository_text = repository_text.replace(
            header, header + '\n#include <stdio.h>\n#include "library_record_dump.h"')
        repository_text = repository_text.replace(scan_anchor, f'''
\tconst char *scanRecords = "LauncherTest:{LIBRARY_SNAPSHOTS}/scan-before-save.records";
\tFILE *scanCapture = fopen(scanRecords, "wb");
\tif (scanCapture)
\t{{
\t\tBOOL dumped = dumpLibraryRecords(scanCapture);
\t\tif (fclose(scanCapture) || !dumped)
\t\t\tremove(scanRecords);
\t}}
{scan_anchor}
\tchar scanSaveAttempt = result.save == SAVED_LIST_SAVED || result.save == SAVED_LIST_SAVED_CLEANUP_FAILED ? 'S' : 'F';
\tBPTR scanSaveTrace = Open("LauncherTest:{LIBRARY_SNAPSHOTS}/saves.log", MODE_READWRITE);
\tBOOL scanSaveTraceWritten = FALSE;
\tif (scanSaveTrace)
\t{{
\t\tBOOL written = Seek(scanSaveTrace, 0, OFFSET_END) != -1 && Write(scanSaveTrace, &scanSaveAttempt, 1) == 1;
\t\tscanSaveTraceWritten = Close(scanSaveTrace) && written;
\t}}
\tif (!scanSaveTraceWritten)
\t\tputs("{SAVED_LIST_TRACE_FAILURE}");''')
        repository.write_text(repository_text, encoding='utf-8')
    source.write_text(text, encoding='utf-8')


def instrument_game_edit(build, workflow, translated_title_label=False):
    source = build / 'src/native_game_edit.c'
    shutil.copyfile(TESTS / 'game_edit_input.h', source.with_name('game_edit_input.h'))
    text = source.read_text(encoding='utf-8')
    observer = '#define SMOKE_GAME_EDIT_GEOMETRY\n'
    observer += '#include "game_edit_input.h"\n\n'
    message_anchor = 'static void editMessage('
    if text.count(message_anchor) != 1:
        raise RuntimeError('Cannot attach the game editor alert observer')
    text = text.replace(message_anchor, observer + message_anchor)
    picker_anchor = 'if (openEditor(&picker, parent, window))\n\t{'
    if text.count(picker_anchor) != 1:
        raise RuntimeError('Cannot attach the Genre ListBrowser observer')
    text = text.replace(picker_anchor, picker_anchor + '''
		recordGameEditGeometry(picker.window, (Object *[]){browser,
			gameEditButtons[EDIT_SAVE], gameEditButtons[EDIT_CANCEL]}, 3);
		recordGenrePicker(picker.window, browser, choices,
			(Object *[]){gameEditButtons[EDIT_SAVE], gameEditButtons[EDIT_CANCEL]});''', 1)
    for anchor, controls in (
        ('BOOL saved = FALSE;\n\tif (openEditor(&editor, parent, window))\n\t{',
         'title, genreChoice, publisher, developer'),
        ('if (openEditor(&editor, parent, window) && loadTooltypes(editor.window, &tooltypes, game->path))\n\t{',
         'path, tooltypes.gadget, gameEditButtons[EDIT_BROWSE], path'),
        ('struct GameRecord *added = NULL;\n\tif (openEditor(&editor, parent, window))\n\t{',
         'title, path, genre, genreChoice'),
    ):
        if text.count(anchor) != 1:
            raise RuntimeError('Cannot attach the game editor geometry observer')
        info_controls = controls == 'title, genreChoice, publisher, developer'
        full_info = info_controls and workflow in ('game-edit', 'edit-reopen', *METADATA_IMPORT_WORKFLOWS,
                                                   'game-edit-title-instance', 'chipset', 'hidden-genres',
                                                   'skipped-rows')
        geometry = controls
        if full_info:
            geometry = 'title, genreChoice, publisher, developer, yearField, playersField, chipset'
        geometry_count = 9 if full_info else 6
        call = ('\n\t\trecordGameEditGeometry(editor.window, (Object *[]){' + geometry +
                ', gameEditButtons[EDIT_SAVE], gameEditButtons[EDIT_CANCEL]}, ' + str(geometry_count) + ');')
        if info_controls:
            call = '\n\t\tgameEditGenreSelection = choices.selected;' + call
        if workflow == 'real-icon' and controls.startswith('path, tooltypes'):
            call = '\n\t\trecordIconTooltypes(editor.window, tooltypes.gadget);' + call
        if (workflow in ('game-edit', 'edit-reopen', 'game-edit-title-instance', 'hidden-genres') or workflow in CHOICE_LOCALES) and 'tooltypes.gadget' not in controls:
            call += '\n\t\trecordEditorGenres(editor.window, genreChoice, &choices);'
        text = text.replace(anchor, anchor + call)
    if translated_title_label:
        label = 'label = labels[i];'
        replacement = (label + '\n\t\tif (label == GLMSG_GAME_INFO_TITLE_LABEL)\n'
                       '\t\t\trecordGameEditTitleLabel(catalogMessage(label));')
        if text.count(label) != 1:
            raise RuntimeError('Cannot observe the translated Edit Information Title label')
        text = text.replace(label, replacement)
    source.write_text(text, encoding='utf-8')


def instrument_metadata_import(build):
    source = native_main_source(build)
    text = source.read_text(encoding='utf-8')
    anchor = '\tshowNativeMessage(window, title, message);'
    if text.count(anchor) != 1:
        raise RuntimeError('Cannot attach the metadata import completion observer')
    observer = '''\tFILE *observation = fopen("LauncherTest:metadata-import-results.txt", "a");
\tif (observation)
\t{
\t\tfprintf(observation, "%s\\t%s\\n", message, ui->statusText);
\t\tfclose(observation);
\t}
'''
    source.write_text(text.replace(anchor, observer + anchor), encoding='utf-8')


def instrument_game_data_backup(build):
    source = native_main_source(build)
    text = source.read_text(encoding='utf-8')
    anchors = ('\t\tshowError(window, GLMSG_BACKUP_ERROR_WRITE);',
               '\tshowNativeMessage(window, title, text);')
    for anchor, message in zip(anchors, ('catalogMessage(GLMSG_BACKUP_ERROR_WRITE)', 'text')):
        if text.count(anchor) != 1:
            raise RuntimeError('Cannot attach the game data backup requester observer')
        indent = anchor[:len(anchor) - len(anchor.lstrip('\t'))]
        observer = (f'{indent}FILE *observation = fopen("LauncherTest:{GAME_DATA_BACKUP_RESULTS}", "a");\n'
                    f'{indent}if (observation)\n{indent}{{\n'
                    f'{indent}\tfprintf(observation, "%s\\n", {message});\n'
                    f'{indent}\tfclose(observation);\n{indent}}}\n')
        text = text.replace(anchor, observer + anchor)
    source.write_text(text, encoding='utf-8')


def instrument_game_data_restore(build):
    source = native_main_source(build)
    text = source.read_text(encoding='utf-8')
    anchors = ('\t\tshowError(window, result.error == ERROR_NO_FREE_STORE ? GLMSG_ALERT_RESOURCE_UNAVAILABLE : readError);',
               '\tshowNativeMessage(window, title, message);')
    messages = ('catalogMessage(result.error == ERROR_NO_FREE_STORE ? GLMSG_ALERT_RESOURCE_UNAVAILABLE : readError)',
                'message')
    for anchor, message in zip(anchors, messages):
        if text.count(anchor) != 1:
            raise RuntimeError('Cannot attach the game data restore requester observer')
        indent = anchor[:len(anchor) - len(anchor.lstrip('\t'))]
        observer = (f'{indent}FILE *observation = fopen("LauncherTest:{GAME_DATA_RESTORE_RESULTS}", "a");\n'
                    f'{indent}if (observation)\n{indent}{{\n'
                    f'{indent}\tfprintf(observation, "%s\\n", {message});\n'
                    f'{indent}\tfclose(observation);\n{indent}}}\n')
        text = text.replace(anchor, observer + anchor)
    source.write_text(text, encoding='utf-8')


def instrument_preview(build):
    source = build / 'src/native_preview.c'
    text = source.read_text(encoding='utf-8')
    redraw = 'redrawNativePreviewGadget(preview->area, window);'
    icon_render = 'preview->iconTop, IDS_NORMAL, borderless);'
    record_state = r'''
static BOOL previewDrawn;

static FILE *openPreviewState(const char *path, const char *mode)
{
	/* The native driver can briefly hold a read lock on the last observation. */
	for (int attempt = 0; attempt < 10; attempt++)
	{
		FILE *out = fopen(path, mode);
		if (out)
			return out;
		Delay(1);
	}
	return NULL;
}

void recordPreviewState(const struct NativePreview *preview, const struct Window *window)
{
	FILE *out = openPreviewState("LauncherTest:preview-state.txt", "w");
	if (!out)
		return;
	if (preview->area)
	{
		ULONG area = 0;
		GetAttr(SPACE_AreaBox, preview->area, &area);
		const struct IBox *box = (const struct IBox *)area;
		const char *kind = preview->icon ? "icon" : preview->bitmap ? "image" :
			"missing";
		fprintf(out, "%s %d\nbox %d %d %d %d, picture %lu x %lu\n", kind,
			previewDrawn && strcmp(kind, "missing") != 0,
			box ? window->LeftEdge + box->Left : -1, box ? window->TopEdge + box->Top : -1,
			box ? box->Width : -1, box ? box->Height : -1,
			preview->pictureWidth,
			preview->pictureHeight);
		fprintf(out, "room %d %d\n", window->Width - preview->reservedWidth,
			window->Height - preview->reservedHeight);
	}
	else
		fputs("hidden 1\n", out);
	fclose(out);
	out = fopen("LauncherTest:preview-label.txt", "w");
	if (out)
	{
		if (preview->missingText)
			fputs(preview->missingText, out);
		fclose(out);
	}
}


void recordDetailTextArea(Object *area, const struct Window *window,
	const char text[NATIVE_DETAIL_LINES][GAME_TITLE_CAPACITY])
{
	/* The current Details geometry has its own file so it never lands in the preview record. */
	FILE *out = openPreviewState("LauncherTest:detail-area.txt", "w");
	ULONG bounds = 0;
	if (out)
	{
		if (area)
		{
			GetAttr(SPACE_AreaBox, area, &bounds);
			const struct IBox *box = (const struct IBox *)bounds;
			fprintf(out, "detail %d %d %d %d\n", box ? window->LeftEdge + box->Left : -1,
				box ? window->TopEdge + box->Top : -1, box ? box->Width : -1, box ? box->Height : -1);
			for (int line = 0; line < NATIVE_DETAIL_LINES; line++)
				fprintf(out, "%s\n", text[line]);
		}
		fclose(out);
	}
}
'''
    for anchor, replacement in (
        ('#include <string.h>', '#include <stdio.h>\n#include <string.h>'),
        # After the preview's own library bases, which the launcher does not share.
        ('static struct Library *SpaceBase;', 'static struct Library *SpaceBase;\n' + record_state),
        ('\tif (!preview->area)\n\t\treturn;\n',
         '\tif (!preview->area)\n\t{\n\t\trecordPreviewState(preview, window);\n'
         '\t\treturn;\n\t}\n'),
        ('width, height, 0xc0);', 'width, height, 0xc0), previewDrawn = TRUE;'),
        (icon_render, icon_render[:-1] + ', previewDrawn = TRUE;'),
        (redraw, f'previewDrawn = FALSE;\n\t{redraw}\n'
         '\trecordPreviewState(preview, window);'),
    ):
        if text.count(anchor) != 1:
            raise RuntimeError(f'Cannot attach the preview observer at {anchor!r}')
        text = text.replace(anchor, replacement)
    source.write_text(text, encoding='utf-8')

    source = native_main_source(build)
    text = source.read_text(encoding='utf-8')
    startup = 'static BOOL runWindow(struct NativeWindow *ui, struct NativeSession *session)\n{'
    declarations = ('extern void recordPreviewState(const struct NativePreview *preview, const struct Window *window);\n'
                    'extern void recordDetailTextArea(Object *area, const struct Window *window,\n'
                    '\tconst char text[NATIVE_DETAIL_LINES][GAME_TITLE_CAPACITY]);\n\n')
    detail_text = 'recordDetailTextArea(ui->detailTextArea, ui->window, ui->detailText);'
    details = ('\tif (shown && game)\n\t{\n'
               '\t\tfitNativePreview(&ui->preview, ui->window, ui->layout, ui->list.games);\n'
               '\t\tupdateNativePreview(&ui->preview, ui->window, game);\n\t}')
    observed_details = details.replace(
        '\t\tupdateNativePreview(&ui->preview, ui->window, game);',
        '\t\tupdateNativePreview(&ui->preview, ui->window, game);\n'
        f'\t\t{detail_text}')
    # After the text and page of a selected game, before its artwork loads or waits for a settled row.
    selected_details = '\t\tfitNativePreview(&ui->preview, ui->window, ui->layout, ui->list.games);\n\t}'
    resize = '\t\t\t\t/* The size gadget deactivates the string gadget during the drag. */'
    for anchor, replacement in (
        (resize, f'\t\t\t\t{detail_text}\n\t\t\t\trecordPreviewState(&ui->preview, window);\n' + resize),
        ('static void showSelectedDetails(', declarations + 'static void showSelectedDetails('),
        (details, observed_details + '\n\telse\n\t\trecordPreviewState(&ui->preview, ui->window);'),
        (startup, startup + '\n\trecordPreviewState(&ui->preview, ui->window);'
         f'\n\t{detail_text}'),
        (selected_details, selected_details + '\n\tif (ui->detailTextArea)\n'
         f'\t\t{detail_text}'),
    ):
        if text.count(anchor) != 1:
            raise RuntimeError(f'Cannot attach the preview observer at {anchor!r}')
        text = text.replace(anchor, replacement)
    source.write_text(text, encoding='utf-8')


def stage_test_catalog(shared, build, language, *, only_keys=None):
    target = f'build/catalogs/{language}/{CATALOG_FILENAME}'
    output = target
    sources = Path('assets/catalogs/independent')
    reviewed = sources / 'translations' / f'{language}.json'
    draft = sources / 'drafts' / reviewed.name
    if only_keys:
        source = reviewed if (build / reviewed).is_file() else draft
        data = json.loads((build / source).read_text(encoding='utf-8'))
        data['messages'] = {key: value if key in only_keys else None
                            for key, value in data['messages'].items()}
        working_copy = Path('build/test-catalogs') / reviewed.name
        working_path = build / working_copy
        working_path.parent.mkdir(parents=True, exist_ok=True)
        working_path.write_text(json.dumps(data, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
        output = f'build/test-catalogs/{language}/{CATALOG_FILENAME}'
        run(str(TOOLCHAIN), str(build), 'python3', 'scripts/build-catalog.py', 'catalog',
            str(working_copy), output)
    elif (build / reviewed).is_file():
        run(str(TOOLCHAIN), str(build), 'make', '-f', 'Makefile.docker', target)
    else:
        run(str(TOOLCHAIN), str(build), 'python3', 'scripts/build-catalog.py', 'catalog',
            str(draft), target)
    destination = shared / 'Catalogs' / PACKAGE_CATALOGS[language] / CATALOG_FILENAME
    destination.parent.mkdir(parents=True)
    shutil.copyfile(build / output, destination)


def stage_native_package(build, shared, archive_path=None):
    archive = f'{PACKAGE_DRAWER}.lha'
    if archive_path is None:
        run(str(TOOLCHAIN), str(build), 'make', '-f', 'Makefile.docker', 'release-native')
        archive_path = build / 'build' / archive
    shutil.copyfile(archive_path, shared / archive)
    manifest = archive_path.with_suffix('.lha.manifest.json')
    shutil.copyfile(manifest, (shared / archive).with_suffix('.lha.manifest.json'))
    return (f'C:LhA x LauncherTest:{archive} LauncherTest: >LauncherTest:unpack.log\n'
            'IF WARN\n  C:Echo FAIL >LauncherTest:result.txt\n  Quit 10\nENDIF\n')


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


def stage_choice_screen_preferences(disk, work, display_id=0x00029024, width=1280, height=512, depth=2):
    path = 'Prefs/Env-Archive/Sys/ScreenMode.prefs'
    preferences = work / 'choice-screenmode.prefs'
    disk_tool(disk, 'read', path, str(preferences), read_only=True)
    mode = bytearray(preferences.read_bytes())
    if (len(mode) != 62 or mode[:12] != struct.pack('>4sI4s', b'FORM', 54, b'PREF') or
            mode[12:20] != struct.pack('>4sI', b'PRHD', 6) or mode[26:34] != struct.pack('>4sI', b'SCRM', 28)):
        raise RuntimeError('Unexpected ScreenMode preferences in the disposable guest')
    # NDK display ID, dimensions and depth are stored at offset 50 in ScreenMode.prefs.
    struct.pack_into('>IHHH', mode, 50, display_id, width, height, depth)
    preferences.write_bytes(mode)
    disk_tool(disk, 'delete', path, '+', 'write', str(preferences), path)


def stage_choice_locale_preferences(disk, work, language):
    if language != 'english':
        stage_locale_preferences(disk, work, language)
    elif disk_has(disk, 'Prefs/Env-Archive/Sys/locale.prefs'):
        disk_tool(disk, 'delete', 'Prefs/Env-Archive/Sys/locale.prefs')


def stage_real_repositories(shared):
    collection = BASE / 'whdload-fixtures/games-200'
    archive_drawers = sorted(collection.iterdir())
    if len(archive_drawers) != 200 or any(not drawer.is_dir() for drawer in archive_drawers):
        raise RuntimeError('The real repository scan needs the 200 extracted WHDLoad drawers')
    repositories = tuple(f'LauncherTest:{name}' for name in REAL_REPOSITORIES)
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
    seed_saved_locations(shared / SNAPSHOT_FILE, repositories)
    (shared / 'expected-slaves.txt').write_text('\n'.join(sorted(expected)) + '\n', encoding='latin-1')


def solid_ilbm(width, height):
    """Return an uncompressed, single-plane black ILBM for a pixel assertion."""
    header = struct.pack('>HHhhBBBBHBBhh', width, height, 0, 0, 1, 0, 0, 0, 0, 1, 1, width, height)
    palette = bytes((255, 255, 255, 0, 0, 0))
    body = b'\xff' * (2 * ((width + 15) // 16) * height)
    form = b'ILBM' + b''.join(tag + struct.pack('>I', len(data)) + data
                             for tag, data in ((b'BMHD', header), (b'CMAP', palette), (b'BODY', body)))
    return b'FORM' + struct.pack('>I', len(form)) + form


def stages_snapshot_frame(args):
    """Report whether a run stages snapshot-frame. Workflows that require a frame stage it by default."""
    return bool(args.capture) or args.workflow in (
        'game-edit', 'game-edit-title-instance', LOCATION_REMOVAL, 'skipped-rows')


def app_input_commands(input_mode, capture, app_script='LauncherTest:run-native-app',
                       probe_log='>LauncherTest:probe.log'):
    return (f'C:Run >NIL: Execute {app_script}\n' + capture +
            f'LauncherTest:{input_mode} {probe_log}\n')


def core_suite_commands(capture):
    commands = []
    stop_on_error = 'IF WARN\n  C:Echo FAIL >LauncherTest:result.txt\n  Quit 10\nENDIF\n'
    for check in CORE_CHECKS:
        input_mode = 'native-input' if check == 'window' else f'native-input {check}'
        commands.append(
            f'C:Echo "Core check {check}" >>LauncherTest:probe.log\n' +
            app_input_commands(input_mode, capture if check == 'window' else '',
                               probe_log='>>LauncherTest:probe.log') + stop_on_error +
            'C:Wait 1\n'
            f'C:Rename LauncherTest:app-result.txt LauncherTest:{check}-app-result.txt\n' +
            stop_on_error)
    return ''.join(commands)


def title_storage_restart_commands():
    commands = []
    stop_on_error = 'IF WARN\n  C:Echo FAIL >LauncherTest:result.txt\n  Quit 10\nENDIF\n'
    for completed, snapshot, next_check in (
        ('scan', 'scanned-before-reopen.csv', 'title-storage-reopen'),
        ('reopen', 'scanned-after-reopen.csv', 'first-standalone-add'),
    ):
        commands.extend((
            stop_on_error,
            'C:Wait 1\n',
            f'C:Rename LauncherTest:app-result.txt LauncherTest:{completed}-app-result.txt\n', stop_on_error,
            f'C:Copy LauncherTest:{SNAPSHOT_FILE} LauncherTest:{snapshot}\n', stop_on_error,
            'C:Delete LauncherTest:native-geometry.txt\n', stop_on_error,
        ))
        if next_check == 'first-standalone-add':
            commands.extend((f'C:Copy LauncherTest:empty-library.snapshot LauncherTest:{SNAPSHOT_FILE}\n', stop_on_error))
        commands.append(app_input_commands(f'native-input {next_check}', '', probe_log='>>LauncherTest:probe.log'))
    return ''.join(commands)


def stage_row_preferences(path, name):
    path.write_text(f'save_stats_on_exit=0\nfilter_use_enter={int(name != "live-search")}\n', encoding='ascii')


def stage_smoke_library(shared, args):
    tool = smoke_record_tool(shared)
    snapshots = shared / LIBRARY_SNAPSHOTS
    snapshots.mkdir()
    before = smoke_snapshot(shared, 'before')
    choice_reopen = CHOICE_LOCALES.get(args.workflow, (None, False))[1]
    if choice_reopen:
        producer = json.loads(args.fixture.with_suffix('.json').read_text(encoding='ascii'))
        if producer != choice_locale_hashes(args.fixture, args.fixture_records):
            raise RuntimeError('Locale producer snapshot does not match its verified hashes')
        shutil.copyfile(args.fixture, before)
        verify_unchanged_saved_list(args.fixture, before)
    elif args.workflow == 'real-repositories':
        before.write_bytes(EMPTY_LIBRARY)
    else:
        shutil.copyfile(args.fixture or FIXTURE, before)
        if args.workflow == 'game-edit':
            # Leave the shared two-row fixture intact for the other workflows.
            with before.open('ab') as library:
                for i in range(40):
                    library.write(f'"";"Other";"";"";1990;0;"";"scroll {i:02}";"LauncherTest:edits/pad{i}.slave";0;0;0;0;0;0;0\n'.encode())
                library.write(b'"";"Other";"";"";1999;1;"";"tied";"LauncherTest:edits/tied.slave";0;0;0;0;1;1;0\n'
                              b'"tied";"Other";"";"";1991;2;"";"alias";"LauncherTest:edits/alias.slave";0;0;0;0;0;0;0\n')
        if args.recover_save:
            set_library_membership(before, -1)
            seed_saved_locations(before, [SCAN_REPOSITORY])
    before.write_bytes(encode_snapshot(before.read_bytes()))
    records = decode_smoke_snapshot(tool, before)
    if args.workflow == 'real-repositories':
        expect_smoke_records(records, [], 'Starting repository library')
        if args.expected_csv:
            reference = snapshots / 'expected.csv'
            shutil.copyfile(args.expected_csv, reference)
            decode_smoke_snapshot(tool, reference)
    elif args.workflow == 'edit-reopen' or choice_reopen:
        reference = snapshots / 'expected.records'
        shutil.copyfile(args.fixture_records, reference)
        expected = read_smoke_records(reference)
        expect_smoke_records(records, expected, 'Reopen input library')
    if args.recover_save or args.workflow in ('game-edit', 'game-edit-title-instance', 'real-repositories', *METADATA_IMPORT_WORKFLOWS,
                                              *GAME_DATA_BACKUP_WORKFLOWS, GAME_DATA_RESTORE) or (
            args.workflow in CHOICE_LOCALES and not choice_reopen):
        (snapshots / 'saves.log').touch()
    if args.workflow != 'search-suite':
        shutil.copyfile(before, shared / SNAPSHOT_FILE)
    if args.workflow == 'edit-reopen' or choice_reopen:
        expect_smoke_records(record_rows(dump_records(tool, shared / SNAPSHOT_FILE)), expected, 'Staged reopen library')
    return before


def stage_damaged_library(shared, args):
    (shared / LIBRARY_SNAPSHOTS).mkdir()
    before = smoke_snapshot(shared, 'before')
    shutil.copyfile(args.fixture, before)
    seed_saved_locations(before, ['LauncherTest:Protected Scan'])
    before.write_bytes(encode_snapshot(before.read_bytes(), damaged_rows=True))
    check = subprocess.run([str(smoke_record_tool(shared).resolve()), 'dump', str(before.resolve())],
                           capture_output=True, timeout=RECORD_TOOL_TIMEOUT)
    diagnostic = f'Could not decode a complete library from {before.resolve()}\n'.encode()
    if check.returncode != 1 or check.stdout or check.stderr != diagnostic:
        raise RuntimeError('Expected the strict host decoder to reject the damaged snapshot without records')
    shutil.copyfile(before, shared / SNAPSHOT_FILE)


def verify_damaged_library(shared, args):
    if SAVED_LIST_TRACE_FAILURE.encode('ascii') in (shared / 'app.log').read_bytes().splitlines():
        raise RuntimeError(SAVED_LIST_TRACE_FAILURE)
    verify_unchanged_saved_list(smoke_snapshot(shared, 'before'), shared / SNAPSHOT_FILE)
    if (shared / SAVED_LIST_UPDATE_DRAWER).exists() or (shared / 'saved-list-update.log').exists():
        raise RuntimeError('A damaged library acquired or left behind the staging drawer')
    if (shared / 'saved-list-attempts.log').read_bytes() != b'P\n' * 5:
        raise RuntimeError('Expected exactly five protected native save attempts, including Edit Information')
    expect_smoke_records(read_smoke_records(shared / LIBRARY_SNAPSHOTS / 'loaded.records'),
                         smoke_csv_records(shared, TESTS / 'fixtures/game-edit-gameslist.csv'), 'Native damaged-input load')
    warning = 'Some entries could not be read. Saved game list unchanged.'
    if (shared / 'saved-list-warning.log').read_bytes() != warning.encode('ascii') + b'\n':
        raise RuntimeError(f'Expected exactly one saved-list requester with the message {warning!r}')
    if read_guest_status(shared / 'app-result.txt') != 'PASS':
        raise RuntimeError(f'Expected {APP_DISPLAY_NAME} to exit with PASS after the damaged library')


def stage_search_suite(shared, args, capture):
    before = stage_smoke_library(shared, args)
    expected = read_smoke_records(before.with_suffix('.records'))
    tool = smoke_record_tool(shared)
    commands = []
    for index, check in enumerate(SEARCH_CHECKS):
        directory = shared / check
        directory.mkdir()
        original = directory / 'original.csv'
        shutil.copyfile(before, original)
        expect_smoke_records(decode_smoke_snapshot(tool, original), expected, f'{check} input library')
        stage_row_preferences(directory / 'rows.prefs', check)
        stage_app_script(shared, args.fault if index == 0 else None, case=check)

        output = f'LauncherTest:{check}/'
        fail_case = (f'C:Echo FAIL >{output}result.txt\n'
                     'C:Echo FAIL >LauncherTest:result.txt\n'
                     'Quit 10\n')
        stop_on_error = 'IF WARN\n' + fail_case + 'ENDIF\n'
        move_rows = ('IF EXISTS LauncherTest:rows.tsv\n'
                     f'C:Rename LauncherTest:rows.tsv {output}rows.tsv\n' + stop_on_error +
                     'ENDIF\n')
        # The app wrapper publishes its exit marker after closing the log and saved list.
        commands.append(
            f'C:Echo RUNNING >{output}result.txt\n'
            f'C:Copy {output}original.csv LauncherTest:{SNAPSHOT_FILE}\n' + stop_on_error +
            f'C:Copy {output}rows.prefs ENVARC:{PREFERENCES_FILE}\n' + stop_on_error +
            # A geometrically identical previous window must not satisfy the next startup wait.
            'IF EXISTS LauncherTest:native-geometry.txt\n'
            '  C:Delete LauncherTest:native-geometry.txt\n' + stop_on_error +
            'ENDIF\n' +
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
            f'C:Copy LauncherTest:{SNAPSHOT_FILE} {output}{SNAPSHOT_FILE}\n' + stop_on_error +
            f'IF NOT EXISTS {output}app-result.txt\n' + fail_case + 'ENDIF\n'
            f'C:Echo PASS >{output}result.txt\n' + stop_on_error)
    return ''.join(commands)


def instrument_native_geometry(build):
    source = native_main_source(build)
    anchor = 'static BOOL runWindow(struct NativeWindow *ui, struct NativeSession *session)\n{'
    recorder = '''static BOOL recordNativeGeometry(const struct NativeWindow *ui)
{
	const struct Gadget *games = (const struct Gadget *)ui->list.games;
	const struct Gadget *search = (const struct Gadget *)ui->list.search;
	const struct Gadget *group = (const struct Gadget *)ui->list.group;
	const struct Gadget *genre = (const struct Gadget *)ui->list.genreChooser;
	const struct Gadget *chipset = (const struct Gadget *)ui->list.chipsets;
	FILE *file = fopen("LauncherTest:native-geometry.txt", "w");
	/* The driver's read briefly holds the file and refuses a new one. Log each retried write. */
	int retries = 0;
	for (; !file && retries < 50; retries++)
	{
		Delay(1);
		file = fopen("LauncherTest:native-geometry.txt", "w");
	}
	if (retries)
	{
		FILE *log = fopen("LauncherTest:geometry-observer.log", "a");
		if (log)
		{
			fprintf(log, "details %d retried %d %s\\n", ui->detailsShown, retries, file ? "written" : "failed");
			fclose(log);
		}
	}
	if (file)
	{
		fprintf(file, "%d %d %d %d %d %d %d %d %d\\n", ui->window->Width,
			games->LeftEdge, games->TopEdge, games->Width, games->Height,
			search->LeftEdge, search->TopEdge, search->Width, search->Height);
		fprintf(file, "%d %d %d %d %d %d %d %d\\n",
			group ? group->LeftEdge + group->Width / 2 : 0,
			group ? group->TopEdge : 0, group ? group->Height : 0,
			genre ? genre->LeftEdge + genre->Width / 2 : 0,
			genre ? genre->TopEdge : 0, genre ? genre->Height : 0,
			chipset->LeftEdge + chipset->Width / 2, chipset->TopEdge + chipset->Height / 2);
		fprintf(file, "%d %d\\n",
			ui->list.columns[1].ci_Flags & CIF_FIXED ? ui->list.columns[1].ci_Width : 0,
			ui->list.columns[2].ci_Flags & CIF_FIXED ? ui->list.columns[2].ci_Width : 0);
		fprintf(file, "%d", ui->detailsShown);
		const struct Gadget *pane = (const struct Gadget *)ui->detailsPage;
		fprintf(file, " %d %d %d %d\\n",
			pane ? pane->LeftEdge : 0, pane ? pane->TopEdge : 0,
			pane ? pane->Width : 0, pane ? pane->Height : 0);
		const struct Gadget *clear = (const struct Gadget *)ui->clear;
		fprintf(file, "clear %d %d %d %d\\n", clear->LeftEdge, clear->TopEdge, clear->Width, clear->Height);
		const struct Window *window = ui->window;
		fprintf(file, "limits %d %d screen %d %d borders %d %d %d %d\\n",
			window->MinWidth, window->MinHeight, window->WScreen->Width, window->WScreen->Height,
			window->BorderLeft, window->BorderRight, window->BorderTop, window->BorderBottom);
		BOOL written = !ferror(file);
		return fclose(file) == 0 && written;
	}
	return FALSE;
}

'''
    text = source.read_text(encoding='utf-8')
    wait = '\t\tif (Wait(windowSignal | SIGBREAKF_CTRL_C) & SIGBREAKF_CTRL_C)'
    if text.count(anchor) != 1 or text.count(wait) != 1:
        raise RuntimeError('Cannot attach the native layout observer')
    text = text.replace(anchor, recorder + anchor + '\n\tWORD observedWidth = -1, observedListHeight = -1;'
                        '\n\tWORD observedGenreLeft = -1, observedChipsetLeft = -1, observedChipsetWidth = -1;'
                        '\n\tBOOL observedDetails = FALSE;')
    text = text.replace(wait,
        '\t\tWORD listHeight = ((const struct Gadget *)ui->list.games)->Height;\n'
        # A caption can resize the choosers while the window and the list keep their sizes.
        # The left edges follow the View and Genre widths, and Chipset reports its own.
        '\t\tconst struct Gadget *genreBox = (const struct Gadget *)ui->list.genreChooser;\n'
        '\t\tconst struct Gadget *chipsetBox = (const struct Gadget *)ui->list.chipsets;\n'
        '\t\tif ((observedWidth != ui->window->Width || observedListHeight != listHeight ||\n'
        '\t\t    observedGenreLeft != genreBox->LeftEdge || observedChipsetLeft != chipsetBox->LeftEdge ||\n'
        '\t\t    observedChipsetWidth != chipsetBox->Width ||\n'
        '\t\t    observedDetails != ui->detailsShown) && recordNativeGeometry(ui))\n\t\t{\n'
        '\t\t\tobservedWidth = ui->window->Width;\n\t\t\tobservedListHeight = listHeight;\n'
        '\t\t\tobservedGenreLeft = genreBox->LeftEdge;\n\t\t\tobservedChipsetLeft = chipsetBox->LeftEdge;\n'
        '\t\t\tobservedChipsetWidth = chipsetBox->Width;\n'
        '\t\t\tobservedDetails = ui->detailsShown;\n'
        '\t\t}\n' + wait)
    source.write_text(text, encoding='utf-8')


def instrument_native_choices(build):
    source = native_main_source(build)
    observer = source.with_name('choice_observer.h')
    shutil.copyfile(TESTS / 'choice_observer.h', observer)
    text = source.read_text(encoding='utf-8')
    refresh_definition = re.findall(r'^static BOOL refreshList\([^;{}]+\)\s*\{', text, re.MULTILINE)
    if len(refresh_definition) != 1:
        raise RuntimeError('Cannot find the native list refresh definition')
    for anchor, extra in (
        (refresh_definition[0], '#include "choice_observer.h"\n\n'),
        ('\t\tshowStatus(ui, event != GAME_LIST_TICK);',
         '\t\tchoiceRefreshSerial++;\n'),
        ('\t\tif (Wait(windowSignal | SIGBREAKF_CTRL_C) & SIGBREAKF_CTRL_C)',
         '\t\tobserveNativeChoices(ui);\n'),
    ):
        if text.count(anchor) != 1:
            raise RuntimeError(f'Cannot attach the native choice observer at {anchor!r}')
        text = text.replace(anchor, extra + anchor, 1)
    source.write_text(text, encoding='utf-8')


CHOICE_TRACE = '''\
#define CHOICE_TRACE_SLOTS 16
static struct { ULONG idcmpClass; UWORD code; UBYTE stale; ULONG remaining; } choiceAdmissions[CHOICE_TRACE_SLOTS];
static ULONG choiceAdmitted;
static BOOL choiceTracing;

'''
CHOICE_ADMIT = '''\
\tif (choiceTracing)
\t{
\t\tif (choiceAdmitted < CHOICE_TRACE_SLOTS)
\t\t{
\t\t\tchoiceAdmissions[choiceAdmitted].idcmpClass = message->Class;
\t\t\tchoiceAdmissions[choiceAdmitted].code = message->Code;
\t\t\tchoiceAdmissions[choiceAdmitted].stale = ui->staleEvent;
\t\t\tchoiceAdmissions[choiceAdmitted].remaining = ui->staleInput;
\t\t}
\t\tchoiceAdmitted++;
\t}
'''


def instrument_search_launch(build):
    """Count dispatches and the games shown, for the choice observer's Search line."""
    instrument_native_choices(build)
    source = native_main_source(build)
    text = source.read_text(encoding='utf-8')
    shown = ('\tif (strlen(choiceShown) + strlen(game ? game->path : "") + 2 < sizeof(choiceShown))\n'
             '\t\tstrcat(strcat(choiceShown, game ? game->path : ""), "|");\n')
    for anchor, extra in (
        ('static struct LaunchResult launchGame(struct Window *window, struct GameRecord *game,\n'
         '\tstruct NativeSession *session)\n{',
         'static ULONG choiceLaunches, choiceSubmits, choiceFlushes;\nstatic char choiceShown[1024];\n\n'),
        ('\tstruct LaunchResult result = dispatchGame(', '\tchoiceLaunches++;\n'),
        # Every Search Return the app takes from the hook queue, whether it plays or applies the text.
        ('\tif (command->key == SEARCH_KEY_SUBMIT)\n\t{\n', None),
        # Every time window input, the joystick or a launch drops Search's choice and queued keys.
        ('static void flushSearchKeys(struct NativeWindow *ui)\n{\n', 'flush'),
        ('#include "choice_observer.h"', '#define CHOICE_OBSERVE_SEARCH 1\n'),
        # The raw messages the IDCMP hook admits after the held stage, kept in memory by the hook.
        ('static ULONG __saveds staleInputHook(', 'trace'),
        ('\tui->staleEvent = takeStaleInput(&ui->staleInput, message->Class, message->Code);\n', 'admit'),
    ):
        if text.count(anchor) != 1:
            raise RuntimeError(f'Cannot attach the search launch observer at {anchor!r}')
        if extra == 'trace':
            text = text.replace(anchor, CHOICE_TRACE + anchor, 1)
        elif extra == 'admit':
            text = text.replace(anchor, anchor + CHOICE_ADMIT, 1)
        elif extra == 'flush':
            text = text.replace(anchor, anchor + '\tchoiceFlushes++;\n', 1)
        else:
            text = text.replace(anchor, anchor + '\t\tchoiceSubmits++;\n' if extra is None else extra + anchor, 1)
    anchor = 'static void showGame(struct NativeWindow *ui, const struct GameRecord *game, BOOL deferPreview)\n{\n'
    if text.count(anchor) != 1:
        raise RuntimeError(f'Cannot attach the search launch observer at {anchor!r}')
    source.write_text(text.replace(anchor, anchor + shown, 1), encoding='utf-8')


OBSERVER_STDIO = re.compile(r'\b(FILE|fopen|fprintf|printf|puts|fputs|fputc|stdout|stderr)\b')


def ensure_observer_stdio(build):
    """Observers write with stdio. The product sources no longer include it themselves."""
    src = build / 'src'
    for path in sorted([*src.glob('*.c'), *src.glob('*.h')]):
        text = path.read_text(encoding='utf-8')
        if '#include <stdio.h>' not in text and OBSERVER_STDIO.search(text):
            path.write_text('#include <stdio.h>\n' + text, encoding='utf-8')
    makefile = (build / 'Makefile.docker').read_text(encoding='utf-8')
    if '-nostartfiles' in makefile:
        # Observer stdio pulls libnix's exit reference; product startup deliberately
        # omits the CRT startup object, so provide fatal-exit behavior for probes.
        startup = probe_source_path(build, 'native_startup.c', 'nativeStartup.c')
        text = startup.read_text(encoding='utf-8')
        text += '''
void exit(int status)
{
	struct Process *process = (struct Process *)FindTask(NULL);
	if (process && process->pr_CLI)
		Exit(status);
	Forbid();
	RemTask(NULL);
	for (;;)
		;
}
'''
        startup.write_text(text, encoding='utf-8')


def stage_build(build, shared, plan):
    args, source = plan.options, plan.build
    if source.binary:
        shutil.copyfile(source.binary, shared / PACKAGE_DRAWER)
        return ''
    if source.archive:
        return stage_native_package(build, shared, source.archive)
    # Build from a fresh copy so cached objects and generated catalogs stay local to the run.
    build.mkdir()
    for name in ('src', 'assets'):
        shutil.copytree(ROOT / name, build / name,
                        ignore=shutil.ignore_patterns('*.o', '*.catalog'))
    shutil.copyfile(ROOT / 'Makefile.docker', build / 'Makefile.docker')
    for name in ('config/product.mk', 'config/gcc-image', 'config/vbcc-image',
                 'scripts/build-catalog.py', 'scripts/shorten-relocations.py',
                 'scripts/m68k-calls/build.sh', 'scripts/m68k-calls/calls.c'):
        destination = build / name
        destination.parent.mkdir(exist_ok=True, parents=True)
        shutil.copyfile(ROOT / name, destination)
    if args.workflow in ('repositories', 'scan-outcomes', 'title-collision-real', LOCATION_REMOVAL) or args.scan:
        instrument_repositories(build)
    if args.workflow in ('repositories', 'scan-outcomes'):
        instrument_repository_status(build)
    if args.workflow == 'scan-outcomes':
        instrument_scan_success_requester(build)
    choice_producer = args.workflow in CHOICE_LOCALES and not CHOICE_LOCALES[args.workflow][1]
    if choice_producer or args.workflow in ('game-edit', 'edit-reopen', 'game-edit-title-instance', *METADATA_IMPORT_WORKFLOWS, 'real-icon', 'title-storage',
                                            'skipped-rows', 'hidden-genres', 'chipset'):
        instrument_game_edit(build, args.workflow, translated_title_label=getattr(args, 'test_catalog', None) == 'french-editor')
    if args.workflow in METADATA_IMPORT_WORKFLOWS:
        instrument_metadata_import(build)
    if args.workflow in (*GAME_DATA_BACKUP_WORKFLOWS, LOCATION_REMOVAL):
        instrument_game_data_backup(build)
    if args.workflow == GAME_DATA_RESTORE:
        instrument_game_data_restore(build)
    if choice_producer or args.recover_save or args.workflow in ('game-edit', 'game-edit-title-instance', *METADATA_IMPORT_WORKFLOWS,
                                                                 *GAME_DATA_BACKUP_WORKFLOWS, GAME_DATA_RESTORE,
                                                                 'edit-reopen', 'real-repositories'):
        instrument_smoke_saves(build, capture_scan=args.workflow == 'real-repositories' or args.recover_save,
                               capture_import=args.workflow in (*METADATA_IMPORT_WORKFLOWS, GAME_DATA_RESTORE))
    if args.workflow == 'skipped-rows':
        instrument_damaged_library(build)
    if args.workflow == 'game-edit':
        instrument_editor_rows(build)
    if args.workflow == 'title-storage':
        instrument_title_storage(build)
    if args.workflow in ('preview', 'settings'):
        instrument_preview(build)
    if args.packaged:
        shutil.copyfile(ROOT / 'scripts/package-release.sh', build / 'scripts/package-release.sh')
        shutil.copyfile(ROOT / 'LICENSE', build / 'LICENSE')
    if not args.packaged:
        instrument_native_geometry(build)
    if args.workflow in CHOICE_WORKFLOWS:
        instrument_native_choices(build)
    elif getattr(args, 'search_launch', None):
        instrument_search_launch(build)
    ensure_observer_stdio(build)
    fingerprint = source_fingerprint(build)
    (shared / 'source.sha256').write_text(fingerprint + '\n', encoding='ascii')
    if args.workflow in LOCALE_WORKFLOWS and not args.packaged:
        stage_test_catalog(shared, build, LOCALE_WORKFLOWS[args.workflow])
    if getattr(args, 'test_catalog', None) == 'french-editor':
        stage_test_catalog(shared, build, 'french', only_keys=('game_info.title_label',))
    if args.workflow in CHOICE_LOCALES:
        language, _ = CHOICE_LOCALES[args.workflow]
        if language != 'english':
            stage_test_catalog(shared, build, language)
    if args.packaged:
        return stage_native_package(build, shared)
    cpu = getattr(args, 'native_cpu', None)
    member = f'{PACKAGE_DRAWER}.000' if cpu == '68000' else PACKAGE_DRAWER
    executable = build / 'build' / member
    build_once((fingerprint, source.target), executable,
               str(TOOLCHAIN), str(build), 'make', '-f', 'Makefile.docker', source.target)
    if cpu is not None:
        machine = 'a600-68000' if cpu == '68000' else 'a1200-68020'
        launch_binary_record(executable, machine, allow_unrecorded=True)
    shutil.copyfile(executable, shared / PACKAGE_DRAWER)
    return ''


def source_fingerprint(build):
    digest = hashlib.sha256()
    for path in sorted(build.rglob('*')):
        if path.is_file():
            digest.update(os.fsencode(path.relative_to(build)))
            digest.update(b'\0')
            digest.update(hashlib.sha256(path.read_bytes()).digest())
    return digest.hexdigest()


def write_slave_header_title(path, title):
    """Write a minimal WHDLoad slave header with the requested embedded title."""
    header = bytearray(72)
    header[36:44] = b'WHDLOADS'
    struct.pack_into('>H', header, 44, 10)
    struct.pack_into('>H', header, 68, 40)
    path.write_bytes(header + title.encode('ascii') + b'\0')


def stage_real_title_collision(shared):
    if not REAL_TITLE_COLLISION_IMAGE.is_file():
        raise RuntimeError(f'Missing real-game fixture image: {REAL_TITLE_COLLISION_IMAGE}')
    drawer = shared / SCAN_DRAWER / 'Fixture Game'
    drawer.mkdir(parents=True)
    for filename, title in REAL_TITLE_COLLISION_GAMES.items():
        destination = drawer / filename
        disk_tool(REAL_TITLE_COLLISION_IMAGE, 'open', 'part=1', '+', 'read',
                  f'{REAL_TITLE_COLLISION_DRAWER}/{filename}', str(destination), read_only=True)
        data = destination.read_bytes()
        if (len(data) < 72 or data[36:44] != b'WHDLOADS' or
                int.from_bytes(data[68:70], 'big') < 38):
            raise RuntimeError(f'{filename} did not contain a valid WHDLoad title header')
        offset = 32 + int.from_bytes(data[68:70], 'big')
        embedded = data[offset:].split(b'\0', 1)[0].decode('ascii')
        if embedded != title:
            raise RuntimeError(f'{filename} embedded title was {embedded!r}, expected {title!r}')


def boots_unthrottled(plan):
    """Boot Workbench in WinUAE's warp mode. The input driver restores normal speed before the test."""
    return plan.driver[0] == 'native-input' and not plan.options.time_launch


def stage_test(shared, plan):
    args = plan.options
    if plan.verification != 'probe':
        packaged = args.packaged
        if args.recover_save or args.workflow in ('game-edit', 'game-edit-title-instance', *METADATA_IMPORT_WORKFLOWS,
                                                  *GAME_DATA_BACKUP_WORKFLOWS, GAME_DATA_RESTORE, 'edit-reopen',
                                                  'real-repositories', *CHOICE_LOCALES):
            stage_smoke_library(shared, args)
        elif args.workflow == 'skipped-rows':
            stage_damaged_library(shared, args)
        extract = stage_build(shared.parent / 'build', shared, plan)
        setup = ''
        if args.launch:
            setup = stage_launch(shared, args.launch, args.save_stats_on_exit, packaged, args.launch_rows,
                                 timed=args.time_launch, library=args.launch_library,
                                 search=getattr(args, 'search_launch', None))
        elif args.workflow == 'real-repositories':
            stage_real_repositories(shared)
            if args.expected_csv:
                reference = shared / LIBRARY_SNAPSHOTS / 'expected.records'
                verify_repository_paths(shared, record_rows(reference.read_bytes()))
        elif args.workflow in METADATA_IMPORT_WORKFLOWS:
            data = 'metadata-import-one.csv' if args.workflow == 'metadata-import-one' else 'metadata-import.csv'
            shutil.copyfile(TESTS / 'fixtures' / data, shared / 'A.csv')
        elif args.workflow == GAME_DATA_RESTORE:
            for name, fixture in GAME_DATA_RESTORE_FILES.items():
                shutil.copyfile(TESTS / f'fixtures/{GAME_DATA_RESTORE}-{fixture}.csv', shared / name)
        elif args.workflow in ('title-storage', 'scan-outcomes', 'title-collision-real'):
            (shared / SNAPSHOT_FILE).write_bytes(EMPTY_LIBRARY)
        elif (not packaged and not args.recover_save and plan.verification != 'search-suite'
              and args.workflow not in ('game-edit', 'game-edit-title-instance', 'edit-reopen', 'skipped-rows', *CHOICE_LOCALES)):
            shutil.copyfile(args.fixture or FIXTURE, shared / SNAPSHOT_FILE)
        if args.workflow == 'title-collision-real':
            stage_real_title_collision(shared)
            seed_saved_locations(shared / SNAPSHOT_FILE, [SCAN_REPOSITORY])
            (shared / 'Wrong Scope.slave').touch()
        if args.workflow in ('game-edit', 'game-edit-title-instance', 'edit-reopen', 'skipped-rows', *METADATA_IMPORT_WORKFLOWS):
            shutil.copyfile(ROOT / 'assets/genre-suggestions.txt', shared / 'genre-suggestions.txt')
        if args.workflow == LOCATION_REMOVAL:
            for drawer, title in LOCATION_REMOVAL_GAMES:
                (shared / drawer).mkdir(parents=True)
                write_slave_header_title(shared / drawer / 'Run.slave', title)
        saved = shared / SNAPSHOT_FILE
        if saved.exists():
            fingerprint = hashlib.sha256(saved.read_bytes()).hexdigest()
            print(f'Staged {SNAPSHOT_FILE} SHA-256: {fingerprint}', flush=True)
        if plan.name in ROW_STEPS or plan.name in ('real-repositories', *CHOICE_LOCALES):
            if plan.name == 'genre':
                shutil.copyfile(TESTS / 'fixtures/genre-names.txt', shared / 'genre-suggestions.txt')
            if plan.name == 'chipset':
                (shared / 'genre-suggestions.txt').write_text('Arcade\nFile Solo\n', encoding='ascii')
            stage_row_preferences(shared / 'rows.prefs', plan.name)
            setup = f'C:Copy LauncherTest:rows.prefs ENVARC:{PREFERENCES_FILE}\n'
        if plan.name in CHOICE_LOCALES:
            (shared / 'genre-suggestions.txt').write_text('Keine Angabe\nNon précisé\nUnspecified\n', encoding='latin-1')
            # Amiga names ignore case, so keep this drawer away from the genres file.
            (shared / 'Library/Genres').mkdir(parents=True)
            setup += 'C:Assign Games: LauncherTest:Library\n'
            # The title chooser uses these ordinary slave paths.
            for filename in ('locliteral.slave', 'locunset.slave'):
                (shared / filename).touch()
        if plan.name == 'chipset':
            (shared / SCAN_DRAWER / 'Chipset').mkdir(parents=True)
            setup += f'C:Assign Games: "LauncherTest:{SCAN_DRAWER}"\n'
        if args.scan or plan.name == 'chipset':
            game = shared / SCAN_DRAWER / 'Fixture Game'
            game.mkdir(parents=True)
            (game / 'Space Test.slave').touch()
            (game / 'Space Test.slave.info').touch()
            write_slave_header_title(game / 'Space Test.slave', 'OCS Pilot' if plan.name == 'chipset' else 'Repository Fixture')
            if plan.name == 'chipset':
                reorder = shared / SCAN_DRAWER / 'Other Game'
                reorder.mkdir()
                (reorder / 'Reorder.slave').touch()
                write_slave_header_title(reorder / 'Reorder.slave', 'ECS Pilot')
            # A scan of the volume root would register this extra title.
            (shared / 'Wrong Scope.slave').touch()
            if plan.name == 'chipset':
                seed_saved_locations(shared / SNAPSHOT_FILE, [SCAN_REPOSITORY])
        if args.workflow == 'settings':
            for drawer, slave in (('Alpha Mission', 'Alpha.slave'), ('Dune 2', 'Dune2.slave')):
                game = shared / drawer
                game.mkdir()
                (game / slave).touch()
                (game / SCREENSHOT_FILE).write_bytes(solid_ilbm(120, 150))
            (shared / 'settings.prefs').write_text('filter_use_enter=1\n', encoding='ascii')
            setup = ('C:Assign Games: LauncherTest:\n'
                     f'C:Copy LauncherTest:settings.prefs ENVARC:{PREFERENCES_FILE}\n')
        if args.workflow == 'repositories':
            seed_saved_locations(shared / SNAPSHOT_FILE, ['BENCH:Games', 'BENCH:Empty', 'BENCH:Games'])
            for name, child, title in (
                    ('Added', 'AddedRepositoryGame', 'Added Repository Game'),
                    ('Bench/Games', 'ExistingRepositoryGame', 'Existing Repository Game')):
                drawer = shared / name / child
                drawer.mkdir(parents=True)
                slave = drawer / 'Run.slave'
                slave.touch()
                write_slave_header_title(slave, title)
            (shared / 'Bench/Empty').mkdir()
            (shared / 'Typed').mkdir()
            # Start from the default Settings.
            (shared / 'repository.prefs').write_text('', encoding='ascii')
            setup = ('C:Assign BENCH: LauncherTest:Bench\n'
                     'C:Assign RTEST: LauncherTest:Typed\n'
                     f'C:Copy LauncherTest:repository.prefs ENVARC:{PREFERENCES_FILE}\nC:CD LauncherTest:\n')
        if args.workflow == 'scan-outcomes':
            (shared / SNAPSHOT_FILE).write_bytes(EMPTY_LIBRARY)
            for drawer, _ in SCAN_OUTCOME_GAMES:
                root = shared / drawer
                root.mkdir(parents=True)
                (root / 'Run.slave').touch()
            (shared / 'scan-outcomes.prefs').write_text('remember_view=1\nhide_side_panel=1\n', encoding='ascii')
            setup = f'C:Copy LauncherTest:scan-outcomes.prefs ENVARC:{PREFERENCES_FILE}\n'
        if args.workflow in ('scan-repositories', 'title-storage'):
            for drawer, title in SAVED_REPO_GAMES:
                repository = shared / drawer
                repository.mkdir(parents=True)
                (repository / 'Game.slave').touch()
                write_slave_header_title(repository / 'Game.slave', f'Slave Header {title}')
            seed_saved_locations(shared / SNAPSHOT_FILE, [
                'LauncherTest:First Repository', 'LauncherTest:Missing Repository',
                'LauncherTest:Second Repository'])
            if args.workflow == 'title-storage':
                (shared / 'empty-library.snapshot').write_bytes(encode_snapshot(EMPTY_LIBRARY))
                (shared / 'title-storage.prefs').write_text(
                    'save_stats_on_exit=0\n', encoding='ascii')
                setup = f'C:Copy LauncherTest:title-storage.prefs ENVARC:{PREFERENCES_FILE}\n'
        if args.workflow in ('game-edit', 'skipped-rows', 'game-edit-title-instance'):
            edits = shared / 'edits'
            edits.mkdir()
            for slave in ('focus.slave', 'old.slave', 'new.slave'):
                (edits / slave).touch()
            if args.workflow == 'game-edit':
                (edits / 'tied.slave').touch()
            build_probe(shared, 'game-edit-fixture')
            shutil.copyfile(shared / 'game-edit-fixture', edits / 'extra')
            setup = ('LauncherTest:game-edit-fixture SETUP >LauncherTest:game-edit-setup.log\n'
                     'IF WARN\n  C:Echo FAIL >LauncherTest:result.txt\n  Quit 10\nENDIF\n')
            if args.workflow in ('game-edit', 'game-edit-title-instance'):
                deferred = int(args.workflow == 'game-edit')
                (shared / 'game-edit.prefs').write_text(f'save_stats_on_exit={deferred}\n', encoding='ascii')
                setup += f'C:Copy LauncherTest:game-edit.prefs ENVARC:{PREFERENCES_FILE}\n'
        if args.workflow == 'skipped-rows':
            repository = shared / 'Protected Scan'
            repository.mkdir()
            (repository / 'Game.slave').touch()
            write_slave_header_title(repository / 'Game.slave', 'scanned fixture')
            (shared / 'skipped-rows.prefs').write_text(
                f'save_stats_on_exit={int(args.save_stats_on_exit)}\n', encoding='ascii')
            build_probe(shared, 'joystick-fixture')
            shutil.copyfile(shared / 'joystick-fixture', edits / 'extra')
            shutil.copyfile(WORKBENCH_ICON, edits / 'extra.info')
            setup += f'C:Copy LauncherTest:skipped-rows.prefs ENVARC:{PREFERENCES_FILE}\n'
        if args.workflow == 'hidden-genres':
            shutil.copyfile(TESTS / 'fixtures/genre-names.txt', shared / 'genre-suggestions.txt')
            edits = shared / 'edits'
            edits.mkdir()
            (edits / 'focus.slave').touch()
            (edits / 'old.slave').touch()
            repository = shared / 'scanned fixture'
            repository.mkdir()
            (repository / 'Game.slave').touch()
            seed_saved_locations(shared / SNAPSHOT_FILE, ['LauncherTest:scanned fixture'])
            (shared / 'hidden-genres.prefs').write_text(
                'remember_view=1\nhide_side_panel=1\n', encoding='ascii')
            setup = f'C:Copy LauncherTest:hidden-genres.prefs ENVARC:{PREFERENCES_FILE}\n'
        if args.workflow == 'desktop':
            (shared / 'edits').mkdir()
        if args.workflow == 'real-icon':
            (shared / 'Sqrxz').mkdir()
            for file in ('Sqrxz.Slave', 'Sqrxz.info'):
                shutil.copyfile(SQRXZ / file, shared / 'Sqrxz' / file)
            build_probe(shared, 'game-edit-fixture')
        if args.workflow == 'real-whdload':
            setup = stage_real_whdload(shared, args.fault != 'whdload-no-filelog')
        if args.workflow == 'preview':
            for kind, filename in (('Image', 'image.slave'), ('Icon', 'icon.slave'), ('Plain', 'plain'),
                                   ('Small', 'small.slave')):
                drawer = shared / f'Preview {kind}'
                drawer.mkdir()
                (drawer / filename).touch()
            (shared / 'Preview Image' / SCREENSHOT_FILE).write_bytes(solid_ilbm(320, 192))
            (shared / 'preview-replacement.iff').write_bytes(solid_ilbm(160, 88))
            (shared / 'Preview Small' / SCREENSHOT_FILE).write_bytes(solid_ilbm(16, 24))
            shutil.copyfile(WORKBENCH_ICON, shared / 'Preview Icon/icon.info')
            (shared / 'preview.prefs').write_text('save_stats_on_exit=0\n', encoding='ascii')
            setup = f'C:Copy LauncherTest:preview.prefs ENVARC:{PREFERENCES_FILE}\n'
        if args.workflow in ('joystick', 'joystick-autosense'):
            build_probe(shared, 'joystick-fixture')
            shutil.copyfile(shared / 'joystick-fixture', shared / 'Joystick Game')
            shutil.copyfile(WORKBENCH_ICON, shared / 'Joystick Game.info')
        preserve_fixture_rows = (
            (args.scan and not args.recover_save) or
            args.workflow in ('repositories', 'scan-repositories', 'hidden-genres', 'chipset')
        )
        if preserve_fixture_rows and (shared / SNAPSHOT_FILE).is_file():
            keep_paths = (SCAN_GAME_PATH, CHOICE_REORDER_PATH) if args.workflow == 'chipset' else ()
            set_library_membership(shared / SNAPSHOT_FILE, -1, keep_paths=keep_paths)
        if saved.exists():
            saved.write_bytes(encode_snapshot(saved.read_bytes()))
        if args.recover_save:
            stage_interrupted_save(shared, args.recover_save)
        if packaged:
            build_probe(shared, 'package-probe')
            language = {'locale': ' FRENCH', 'locale-de': ' GERMAN'}.get(args.workflow, '')
            install_data = (f'C:Copy LauncherTest:{SNAPSHOT_FILE} LauncherTest:{PACKAGE_DRAWER}/{SNAPSHOT_FILE}\n'
                            if args.launch else '')
            setup = (extract + install_data +
                     f'C:Assign LauncherApp: LauncherTest:{PACKAGE_DRAWER}\n'
                     f'LauncherTest:package-probe{language} >LauncherTest:package.log\n'
                     'IF WARN\n  C:Echo FAIL >LauncherTest:result.txt\n  Quit 10\nENDIF\n' +
                     setup)
        elif args.time_launch:
            setup = stage_timed_launch(shared) + setup
        elif args.launch:
            setup = 'C:Assign LauncherApp: LauncherTest:\n' + setup
        capture = ''
        if stages_snapshot_frame(args):
            build_probe(shared, 'snapshot-frame')
        if args.capture:
            capture = ('LauncherTest:snapshot-frame >LauncherTest:capture.log\n'
                       'IF WARN\n  C:Echo FAIL >LauncherTest:result.txt\n  Quit 10\nENDIF\n')
        driver, *parameters = plan.driver
        extra_cflags = '-DSMOKE_EXPECT_FRENCH_EDITOR_TITLE_LABEL' \
            if getattr(args, 'test_catalog', None) == 'french-editor' else ''
        if args.workflow == 'scan-outcomes':
            extra_cflags = '-DSMOKE_SCAN_OUTCOMES'
        # The window accepts input briefly before the startup load blocks it. Packaged and timed
        # builds do not record the geometry that marks the end of that load.
        if not packaged and not args.time_launch:
            if extra_cflags:
                build_probe(shared, driver, wait_for_window=True, extra_cflags=extra_cflags)
            else:
                build_probe(shared, driver, wait_for_window=True)
        else:
            if extra_cflags:
                build_probe(shared, driver, extra_cflags=extra_cflags)
            else:
                build_probe(shared, driver)
        desktop_start = packaged and args.workbench_start and not args.launch
        if plan.verification == 'search-suite':
            command = setup + stage_search_suite(shared, args, capture)
        else:
            if not args.time_launch:
                stage_app_script(shared, args.fault, args.workbench_start, packaged, desktop_start,
                                 package_cpu=getattr(args, 'native_cpu', None))
            if plan.verification == 'core-suite':
                command = setup + core_suite_commands(capture)
            else:
                command = setup + app_input_commands(' '.join((driver, *parameters)), capture)
        if args.workflow in ('game-edit', 'skipped-rows'):
            command += ('IF WARN\n  C:Echo FAIL >LauncherTest:result.txt\n  Quit 10\nENDIF\n'
                        'LauncherTest:game-edit-fixture VERIFY >>LauncherTest:probe.log\n')
        if args.workflow == 'real-icon':
            command += ('IF WARN\n  C:Echo FAIL >LauncherTest:result.txt\n  Quit 10\nENDIF\n'
                        'LauncherTest:game-edit-fixture VERIFY-SQRXZ >>LauncherTest:probe.log\n')
        if args.workflow == 'repositories':
            stop_on_error = 'IF WARN\n  C:Echo FAIL >LauncherTest:result.txt\n  Quit 10\nENDIF\n'
            command += (stop_on_error +
                        'C:Wait 1\n'
                        'C:Rename LauncherTest:app-result.txt LauncherTest:first-app-result.txt\n'
                        'IF EXISTS LauncherTest:native-geometry.txt\n'
                        '  C:Delete LauncherTest:native-geometry.txt\n' + stop_on_error +
                        'ENDIF\n'
                        'C:Run >NIL: Execute LauncherTest:run-native-app\n'
                        'LauncherTest:native-input repositories-restart >>LauncherTest:probe.log\n')
        if args.workflow == 'settings':
            stop_on_error = 'IF WARN\n  C:Echo FAIL >LauncherTest:result.txt\n  Quit 10\nENDIF\n'
            command += (stop_on_error +
                        'C:Wait 1\n'
                        'C:Rename LauncherTest:app-result.txt LauncherTest:settings-first-app-result.txt\n' +
                        stop_on_error +
                        'C:Delete LauncherTest:preview-state.txt LauncherTest:detail-area.txt LauncherTest:native-geometry.txt QUIET\n' +
                        app_input_commands('native-input settings-restart', '', probe_log='>>LauncherTest:probe.log'))
        if args.workflow == 'title-storage':
            command += title_storage_restart_commands()
        if args.workflow in (GAME_DATA_RESTORE, LOCATION_REMOVAL, *METADATA_IMPORT_WORKFLOWS):
            stop_on_error = 'IF WARN\n  C:Echo FAIL >LauncherTest:result.txt\n  Quit 10\nENDIF\n'
            first = {GAME_DATA_RESTORE: 'restore', LOCATION_REMOVAL: LOCATION_REMOVAL}.get(args.workflow, 'metadata')
            command += (stop_on_error +
                        'C:Wait 1\n'
                        f'C:Rename LauncherTest:app-result.txt LauncherTest:{first}-first-app-result.txt\n' +
                        stop_on_error +
                        'IF EXISTS LauncherTest:native-geometry.txt\n'
                        '  C:Delete LauncherTest:native-geometry.txt\n' + stop_on_error +
                        'ENDIF\n' +
                        app_input_commands(f'native-input {args.workflow}-reopen', '',
                                           probe_log='>>LauncherTest:probe.log'))
    else:
        driver, = plan.driver
        build_probe(shared, driver)
        command = f'LauncherTest:{driver} >LauncherTest:probe.log\n'

    if boots_unthrottled(plan):
        command = ('LauncherTest:native-input normal-speed >LauncherTest:probe.log\n'
                   'IF WARN\n  C:Echo FAIL >LauncherTest:result.txt\n  Quit 10\nENDIF\n' + command)
    (shared / 'run').write_text(
        'FailAt 21\n'
        'C:Version >LauncherTest:version.txt\n'
        + command +
        'IF WARN\n'
        '  C:Echo FAIL >LauncherTest:result.txt\n'
        'ELSE\n'
        '  C:Echo PASS >LauncherTest:result.txt\n'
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
    if name in CHOICE_WORKFLOWS:
        verify_choice_states(shared, name)
        return
    steps = ROW_STEPS[name]
    rows = read_rows(shared)
    for stage, (genre, chipset, titles) in steps.items():
        if stage not in rows:
            raise RuntimeError(f'{stage}: launcher did not record a row list')
        actual_genre, actual_chipset, actual_titles = rows[stage]
        if (actual_genre, actual_chipset) != (genre, chipset):
            raise RuntimeError(f'{stage}: expected (genre, chipset) {(genre, chipset)}, '
                               f'{APP_DISPLAY_NAME} recorded {(actual_genre, actual_chipset)}')
        for row, (expected, observed) in enumerate(zip_longest(titles, actual_titles), 1):
            if expected != observed:
                raise RuntimeError(f'{stage}, row {row}: expected {expected!r}, launcher {observed!r}')
    print(f'PASS: {APP_DISPLAY_NAME} matched all {len(steps)} {name} states')


def read_choice_states(path):
    stages = {}
    state = None
    for line in path.read_text(encoding='latin-1').splitlines():
        kind, *fields = line.split('\t')
        try:
            if kind == 'H':
                stage, *header = fields
                if stage in stages or len(header) != 8:
                    raise ValueError('invalid stage header')
                state = stages[stage] = {'header': tuple(map(int, header)), 'rows': []}
            elif state is None or kind in state:
                raise ValueError('unexpected or duplicate observation')
            elif kind == 'R':
                path_name, instance, title, year, players = fields
                state['rows'].append((path_name, int(instance), title, int(year), int(players)))
            elif kind in ('L', 'G', 'C'):
                index, disabled, value, *labels = fields
                state[kind] = (int(index), int(disabled), value, labels)
            elif kind == 'S':
                index, launch_disabled, selected_path, instance = fields
                state[kind] = (int(index), int(launch_disabled), selected_path, int(instance))
            elif kind == 'Q':
                # STRINGA_BufferPos is recorded but unsupported on the 3.2 guest (always -1), so the
                # caret comes from the active String's public StringInfo.
                text, _, selected, buffer, buffer_position, query, launches, shown, submits, edits, flushes = fields
                state[kind] = (text, int(buffer_position), query, int(launches),
                               [] if shown == '-' else shown.split('|')[:-1], (int(selected), buffer),
                               int(submits), int(edits), int(flushes))
            elif kind == 'D' and len(fields) == 1:
                state[kind] = fields[0]
            elif kind == 'K':
                # Clear Filters disabled and focused, Search active, the Hidden Games checkmark, Game > Play
                # enabled, the window title and the status line.
                *flags, title, status = fields
                if len(flags) != 5:
                    raise ValueError('invalid Clear Filters record')
                state[kind] = (*map(int, flags), title, status)
            else:
                raise ValueError('unknown observation')
        except ValueError as exc:
            raise RuntimeError(f'Invalid gadget trace in {path}: {line!r}') from exc
    return stages


# Clear Filters after held-click left "a" typed, applied on Return only, and Bay Padding selected.
# Keyboard: Tab into Search, then "z" makes "az": pending on Return and applied by live search; Tab hands the keyboard to Clear and
# Return presses it. Mouse: Hidden Games and Genre 1, then two queued Clear releases. Rows are
# (stage, Search text, Hidden Games, Genre, Clear disabled, Clear focused, Search active or None).
CLEAR_FILTER_STEPS = (
    ('clear-search', 'a', 0, 0, 0, 0, 1),
    ('clear-draft', 'az', 0, 0, 0, 0, 1),
    ('clear-focus', 'az', 0, 0, 0, 1, 0),
    ('cleared-key', '', 0, 0, 1, 0, 1),
    ('clear-click-ready', '', 1, 1, 0, 0, None),
    ('cleared-click', '', 0, 0, 1, 0, 1),
)


def verify_clear_filters(observed, check, paths, mode):
    """Clear by Tab and Return, then by two queued clicks: each one refresh to the opening view."""
    start, held = observed('start'), observed('held-click')
    previous = held
    for stage, text, hidden, genre, disabled, focused, active in CLEAR_FILTER_STEPS:
        state = observed(stage)
        if 'K' not in state:
            raise RuntimeError(f'Search launch {stage}: no Clear Filters record')
        clear_disabled, clear_focused, search_active, checked, play, title, status = state['K']
        field_text, _, query, launches, _, (selected, _), *_ = state['Q']
        serial, sort = state['header'][0], state['header'][3:5]
        check(f'{stage} launches', 1, launches)
        check(f'{stage} search text', text, field_text)
        check(f'{stage} Hidden Games', (hidden, hidden), (state['header'][2], checked))
        check(f'{stage} genre', genre, state['G'][0])
        check(f'{stage} clear disabled', disabled, clear_disabled)
        # Tab from Search must visibly hand the keyboard to the enabled button, and nothing else may.
        check(f'{stage} clear focus', focused, clear_focused)
        check(f'{stage} sort', previous['header'][3:5], sort)
        if active is not None:
            check(f'{stage} search active', (active, active), (search_active, selected))
        if stage == 'clear-search':
            # Tab only activated Search: "a" is typed and applied by its Return, and Bay Padding is still selected.
            check(f'{stage} query', 'a', query)
            check(f'{stage} refreshes', previous['header'][0], serial)
            check(f'{stage} selection', held['S'], state['S'])
            check(f'{stage} game shown', (1, held['K'][5]), (play, title))
        elif stage in ('clear-draft', 'clear-focus'):
            # On Return "az" waits behind the applied "a". Live search applies it and its Tab refreshes.
            live = mode == 'live'
            check(f'{stage} query', 'az' if live else 'a', query)
            check(f'{stage} refreshes', previous['header'][0] + live, serial)
            if not live:
                # Bay Padding stays selected behind the pending "az", so a Return that reached the
                # list instead of Clear would play it; the launch count and saved bytes show it did not.
                check(f'{stage} selection', held['S'], state['S'])
                if stage == 'clear-draft':
                    check(f'{stage} status', 'Press Return to search', status)
        elif stage == 'clear-click-ready':
            check(f'{stage} query', '', query)
        else:
            # One refresh, however many releases were queued: the opening choosers with their All
            # captions, no row, so no game title, Details text or Game > Play, all rows and the count.
            check(f'{stage} query', '', query)
            check(f'{stage} refreshes', previous['header'][0] + 1, serial)
            check(f'{stage} choosers', (start['L'], start['G'], start['C']), (state['L'], state['G'], state['C']))
            check(f'{stage} selection', (-1, 1, '', -1), state['S'])
            check(f'{stage} details', '', state['D'])
            check(f'{stage} game shown', (0, start['K'][5]), (play, title))
            check(f'{stage} rows', [paths[title] for title in SEARCH_LAUNCH_TITLES], [row[0] for row in state['rows']])
            check(f'{stage} status', f'Games shown: {len(SEARCH_LAUNCH_TITLES)}', status)
        previous = state


def read_held(shared, name):
    """Search keys, window message classes, pending launch path and dispatch count of a park."""
    try:
        counts, headers, launch = (shared / name).read_text(encoding='ascii').split('\n')[:3]
        keys, messages = map(int, counts.split())
        label, queued, *raw = headers.split()
        label_launch, rest = launch.split(' ', 1)
        path, dispatches = rest.rsplit(' ', 1)
        if label != 'queued' or label_launch != 'launch':
            raise ValueError(headers)
        return keys, messages, [int(header.split(':')[0], 16) for header in raw], path, int(dispatches)
    except (OSError, ValueError) as exc:
        raise RuntimeError(f'Search launch {name}: no record of the held input') from exc


def verify_search_holds(shared, check, paths):
    """Each park queued an Intuition tick behind the Search keys it held, so the loop ran the tick first."""
    intuiticks = 0x400000
    # An empty draft and Up, "ba" and Down, then Return, then a second tick behind the accepted Return,
    # parked with that launch pending and unplayed.
    for name, keys in (('choice-held-empty.txt', 1), ('choice-held-draft.txt', 1), ('choice-held-return.txt', 1),
                       ('choice-held-launch.txt', 0)):
        held_keys, _, classes, launch, dispatches = read_held(shared, name)
        check(f'{name} queued keys', keys, held_keys)
        check(f'{name} queued tick', True, intuiticks in classes)
        # Only the last park has an accepted Return waiting, and nothing has played yet.
        check(f'{name} pending launch', (paths['Launch Fixture'], 0) if name == 'choice-held-launch.txt' else ('-', 0),
              (launch, dispatches))


def verify_search_launch(shared, mode):
    """Check each keyboard stage from Search, then exactly one dispatch of the selected fixture."""
    states = read_choice_states(shared / 'choice-states.tsv')
    # Title to saved path. Every row is the first instance of its path.
    paths = {row[1]: row[3] for row in search_launch_rows()}

    def check(stage, expected, actual):
        if expected != actual:
            raise RuntimeError(f'Search launch {stage}: expected {expected!r}, launcher {actual!r}')

    def observed(stage):
        if stage not in states or 'Q' not in states[stage]:
            reached = ', '.join(states) or 'none'
            raise RuntimeError(f'Search launch has no {stage} observation (recorded: {reached})')
        return states[stage]

    def rows(state):
        return [(row[0], row[1], row[2]) for row in state['rows']]

    start = observed('start')
    check('start', ([(paths[title], 0, title) for title in SEARCH_LAUNCH_TITLES], '', 0),
          (rows(start), start['Q'][0], start['Q'][3]))
    previous = ''
    previous_edits, previous_flushes = start['Q'][7], start['Q'][8]
    for stage, text, caret, query, titles, selected in SEARCH_LAUNCH_STEPS:
        if mode == 'enter':
            text, caret, query, titles, selected = SEARCH_LAUNCH_ENTER.get(stage, (text, caret, query, titles, selected))
        state = observed(stage)
        field_text, position, applied, launches, shown, string, _, edits, flushes = state['Q']
        # Typing, arrows and Return inside Search reach the window as nothing that drops the choice.
        if stage in SEARCH_UNFLUSHED_STAGES:
            check(f'{stage} flushes', previous_flushes, flushes)
        previous_flushes = flushes
        # Arrows, Return and cursor moves never edit, so the next arrow can move on from this one.
        # Typed or deleted text always does.
        if stage in SEARCH_EDIT_STAGES:
            if edits <= previous_edits:
                raise RuntimeError(f'Search launch {stage} edits: the edit count did not advance')
        else:
            check(f'{stage} edits', previous_edits, edits)
        previous_edits = edits
        # TextVal, the public buffer and caret, and the selected flag of the active String.
        check(stage, (text, (1, text), caret, query), (field_text, string, position, applied))
        check(f'{stage} rows', [(paths[title], 0, title) for title in titles], rows(state))
        path = paths[selected] if selected else ''
        index = titles.index(selected) if selected else -1
        check(f'{stage} selection', (index, 0, path, 0) if selected else (-1, 1, '', -1), state['S'])
        check(f'{stage} launches', 0, launches)
        # The status line says what Return does: play while a choice is held, search or select after an edit.
        status = SEARCH_LAUNCH_STATUS.get(stage, 'Press Return to search' if stage == 'empty-edit' and mode == 'enter'
                                          else 'Games shown: 1 - Down to select' if stage == 'empty-edit' else None)
        if status:
            check(f'{stage} status', status, state['K'][6])
        # Details may clear on a refresh but never show a row other than the one finally selected,
        # and a newly selected row is the last one shown.
        check(f'{stage} games shown', [], [game for game in shown if game not in ('', path)])
        if path and path != previous:
            check(f'{stage} last game shown', path, next((game for game in reversed(shown) if game), ''))
        previous = path
    launched = observed('launched')
    check('launched launches', 1, launched['Q'][3])
    # The launch spent Return's play, but the game Down chose stays selected, so Search still holds its
    # rows in both modes: live search leaves "ba" pending until the next edit, like Return mode.
    resumed, restored = observed('resumed'), observed('restored')
    expected = ('ba', '', [(paths[title], 0, title) for title in SEARCH_LAUNCH_TITLES],
                (1, 0, paths['Launch Fixture'], 0))
    check('resumed', expected, (resumed['Q'][0], resumed['Q'][2], rows(resumed), resumed['S']))
    check('resumed launches', 1, resumed['Q'][3])
    # Return empties the text in both modes, then "a" is typed: unapplied, with every row and no selection.
    check('restored', ('a', '', [(paths[title], 0, title) for title in SEARCH_LAUNCH_TITLES], (-1, 1, '', -1), 1),
          (restored['Q'][0], restored['Q'][2], rows(restored), restored['S'], restored['Q'][3]))
    if restored['Q'][7] <= resumed['Q'][7]:
        raise RuntimeError('Search launch restored edits: the edit count did not advance')

    def field(stage, state, selected, query=''):
        check(f'{stage} launches', 1, state['Q'][3])
        check(f'{stage} rows', [(paths[title], 0, title) for title in SEARCH_LAUNCH_TITLES], rows(state))
        index = SEARCH_LAUNCH_TITLES.index(selected) if selected else -1
        check(f'{stage} selection', (index, 0, paths[selected], 0) if selected else (-1, 1, '', -1), state['S'])
        # Search holds the keyboard: TextVal, the public text and caret, and the selected flag.
        check(f'{stage} text', ('a', (1, 'a'), 1, query), (state['Q'][0], state['Q'][5], state['Q'][1], state['Q'][2]))

    # After the restore, Down Down chooses again from the first row, so Search still has the keyboard.
    rearmed, clicked = observed('rearmed'), observed('search-clicked')
    field('rearmed', rearmed, 'Launch Fixture')
    # The click in Search is drained before Return is typed, so no mouse event can drop the Return.
    field('search-clicked', clicked, 'Launch Fixture')
    check('search-clicked submits', rearmed['Q'][6], clicked['Q'][6])
    # Down Down after the restore edits nothing; the click into Search does.
    check('rearmed edits', restored['Q'][7], rearmed['Q'][7])
    if clicked['Q'][7] <= rearmed['Q'][7]:
        raise RuntimeError('Search launch search-clicked edits: the click did not reach Search')
    # The app takes Return as a Search submit that plays nothing, since the click ended Down's choice.
    # Explicit Return applies the unchanged text in both modes, even one character below the live
    # threshold, and the refresh clears the selection.
    submitted = observed('stale-click-return')
    check('stale-click-return submits', clicked['Q'][6] + 1, submitted['Q'][6])
    refreshed = submitted['header'][0] - clicked['header'][0]
    check('stale-click-return refreshes', 1, refreshed)
    check('stale-click-return edits', clicked['Q'][7], submitted['Q'][7])
    applied = 'a'
    field('stale-click-return', submitted, None, applied)
    # A fresh Down then chooses the first row again in both modes.
    field('order-ready', observed('order-ready'), 'Bay Padding', applied)
    # Another Down and a click on that first row then waited together: the click,
    # a window event, ran first and dropped the Down, so the first row is still selected.
    held = observed('held-click')
    check('held-click launches', 1, held['Q'][3])
    check('held-click rows', [(paths[title], 0, title) for title in SEARCH_LAUNCH_TITLES], rows(held))
    check('held-click selection', (0, 0, paths['Bay Padding'], 0), held['S'])
    # No other row was shown on the way, even if the first row is selected again at the end.
    check('held-click games shown', [], [game for game in held['Q'][4] if game not in ('', paths['Bay Padding'])])
    # Both inputs waited while the loop was held: one Search key, then the row click's messages.
    try:
        counts, headers = (shared / 'choice-held.txt').read_text(encoding='ascii').split('\n')[:2]
        keys, messages = map(int, counts.split())
        label, queued, *raw = headers.split()
        if label != 'queued':
            raise ValueError(headers)
        queued = int(queued)
        raw = [tuple(int(value, 16) for value in header.split(':')) for header in raw]
    except (OSError, ValueError) as exc:
        raise RuntimeError('Search launch held-click: no record of the held input') from exc
    check('held-click queued keys', 1, keys)
    if messages < 1:
        raise RuntimeError('Search launch held-click: the row click had not reached the window while held')
    # The row click itself, as Intuition delivered it: the root layout's GADGETUP and the layout's
    # IDCMPUPDATE notification, both waiting in the window port when the loop was released.
    if not any(idcmp == 0x40 and root for idcmp, _, root in raw) or not any(idcmp == 0x800000 for idcmp, _, _ in raw):
        raise RuntimeError(f'Search launch held-click: the queued messages {headers!r} are not a row click')
    verify_search_holds(shared, check, paths)
    verify_clear_filters(observed, check, paths, mode)
    if 'not-launched' in states:
        raise RuntimeError('Search launch recorded a failed launch stage')
    print(f'PASS: {APP_DISPLAY_NAME} reached and played Launch Fixture from Search by keyboard alone', flush=True)


def verify_choice_states(shared, name):
    if name in ('choices-empty', 'choices-assigned'):
        verify_library_choice_states(shared, name)
        return
    steps = ROW_STEPS[name]
    states = read_choice_states(shared / 'choice-states.tsv')
    if list(states) != list(steps):
        raise RuntimeError(f'{name}: expected captured stages {list(steps)}, got {list(states)}')
    fixture = saved_rows(TESTS / f'fixtures/{ROW_FIXTURES[name]}-gameslist.csv')
    groups = ['View', 'Favourites', 'Recently Played', 'Unplayed', 'Hidden Games']
    sky = 'Games:Chipset/SkyChase.slave'
    selected_games = dict.fromkeys(
        ('wide-selected', 'compact-selected', 'compact-repeated', 'compact-rename', 'wide-restored'), sky)
    selected_games.update(dict.fromkeys(('file-genre-edited', 'compact-file-genre'),
                                        'Games:Chipset/FileSolo.slave'))
    selected_games['record-genre-edited'] = 'Games:Chipset/RecordSolo.slave'
    selected_games.update(dict.fromkeys(('hidden-selected', 'hidden-compact-cd32'),
                                        'Games:Chipset/ArcadeHidden.slave'))
    unchanged = ('wide-selected', 'compact-selected', 'compact-repeated', 'wide-restored',
                 'compact-file-genre', 'hidden-selected', 'hidden-compact-cd32', 'hidden-reset',
                 'compact-favourites', 'wide-strategy')
    is_chipset = name == 'chipset'
    positions = {stage: index for index, stage in enumerate(steps)}
    previous = None
    for stage, (genre, chipset, titles) in steps.items():
        state = states[stage]

        def require(condition, description, observed):
            if not condition:
                raise RuntimeError(f'{stage}: expected {description}, got {observed!r}')

        require(set(state) == {'header', 'rows', 'L', 'G', 'C', 'S', 'D'}, 'complete gadget data', state)
        serial, _chooser, hidden, column, direction, width, minimum, genre_width = state['header']
        expected_compact = stage.startswith(('compact-', 'record-genre', 'hidden-compact-'))
        require((width == minimum) == expected_compact,
                'the intended physical window width', state['header'])
        require(hidden == stage.startswith('hidden-'), 'the intended hidden view', hidden)
        require((column, direction) == (2, int(is_chipset)), 'the Players sort and direction', (column, direction))
        require(width >= minimum > 0 and genre_width > 0, 'laid-out controls', state['header'])
        # Right Amiga+H switches the view to Hidden Games for the hidden- stages, and back to All Games.
        group = (4 if stage.startswith('hidden-') else 0 if stage == 'visible-all' else
                 int(is_chipset or stage != 'strategy'))
        require(state['L'] == (group, 0, '', groups), f'Library choices at index {group}', state['L'])

        if is_chipset:
            genres = ['Genre', 'Adventure', 'Arcade', 'File Solo', 'Hidden Genre',
                      'Record Solo', 'Strategy']
            if stage in ('file-genre-edited', 'compact-file-genre', 'record-genre'):
                genres.remove('File Solo')
            if stage == 'record-genre-edited':
                genres.remove('Record Solo')
            chipsets = ['Chipset', 'ECS', 'AGA', 'aga', 'OCS', 'CD32']
            if positions[stage] >= positions['after-scan']:
                chipsets.remove('OCS')
            chipsets.append('Unspecified')
        else:
            # Blank and exact Unknown are Unspecified; Unknown / Custom keeps its own choice.
            genres = ['Genre', 'Arcade', 'Strategy', 'Unknown', 'Unknown / Custom', 'strategy']
            chipsets = ['Chipset', 'AGA', 'ECS', 'OCS', 'Unspecified']
        raw_genre = genres[genre] if genre else ''
        captions = ['Unspecified' if value == 'Unknown' else value for value in genres]
        require(state['G'] == (genre, 0, raw_genre, captions),
                f'Genre index {genre}, raw value, full order and enabled state', state['G'])
        raw_chipset = chipsets[chipset] if chipset else ''
        if raw_chipset == 'Unspecified':
            raw_chipset = ''
        require(state['C'] == (chipset, 0, raw_chipset, chipsets),
                f'Chipset index {chipset}, raw value, full order and enabled state', state['C'])

        rows = state['rows']
        expected_rows = []
        for row in fixture:
            instance, title, _, path, *_, user_title, year, players, _ = row
            title = user_title or (f'{title} [{instance}]' if int(instance) else title)
            if path == sky and positions[stage] >= positions['compact-rename']:
                title = 'Dune Arcade'
            if title in titles and not int(row[8]):
                expected_rows.append((path, int(instance), title, int(year or 0), int(players or 0)))
        require(Counter(rows) == Counter(expected_rows) and Counter(row[2] for row in rows) == Counter(titles),
                f'attached game identities {expected_rows!r}', rows)
        require([row[4] for row in rows] == sorted((row[4] for row in rows), reverse=is_chipset),
                'attached rows sorted numerically by Players', rows)
        if not is_chipset:
            require([row[2] for row in rows] == titles, f'ordered titles {titles!r}', rows)
        if stage in selected_games:
            selected = selected_games[stage]
            index = next((i for i, row in enumerate(rows) if row[0] == selected), -1)
            require(index >= 0 and state['S'] == (index, 0, selected, 0),
                    f'the same selected record {selected} and enabled Launch', state['S'])
        else:
            require(state['S'] == (-1, 1, '', -1), 'no selected game and disabled Launch', state['S'])
        if stage in unchanged:
            require(previous is not None and serial == previous['header'][0] and rows == previous['rows'],
                    'the same refresh generation and attached order', (serial, rows))
        previous = state
    transitions = (('wide-selected', 'compact-selected', 'wide-restored') if is_chipset else
                   ('favourites', 'compact-favourites', 'wide-strategy'))
    wide, compact, restored = (states[stage]['header'][5] for stage in transitions)
    if not compact < wide or restored != wide:
        raise RuntimeError(f'Expected a wide to compact to wide geometry round trip, got {wide, compact, restored}')
    print(f'PASS: observed all {len(steps)} {name} gadget and attached-row states')


def verify_library_choice_states(shared, name):
    states = read_choice_states(shared / 'choice-states.tsv')
    if name == 'choices-empty':
        genre_labels, chipset_labels = ['Genre'], ['Chipset']
        expected = {
            'initial': (0, '', 0, '', []),
            'all': (0, '', 0, '', []),
        }
    else:
        genre_labels, chipset_labels = ['Genre', 'Puzzle'], ['Chipset', 'AGA', 'ECS']
        expected = {
            'initial': (0, '', 0, '', ['Puzzle One', 'Puzzle Two']),
            'genre-selected': (1, 'Puzzle', 0, '', ['Puzzle One', 'Puzzle Two']),
            'both-selected': (1, 'Puzzle', 1, 'AGA', ['Puzzle One']),
            'genre-cleared': (0, '', 1, 'AGA', ['Puzzle One']),
            'all': (0, '', 0, '', ['Puzzle One', 'Puzzle Two']),
        }
    wanted_stages = list(expected)
    if list(states) != wanted_stages:
        raise RuntimeError(f'{name}: expected captured stages {wanted_stages}, got {list(states)}')
    for stage, state in states.items():
        expected_g, raw_g, expected_c, raw_c, rows = expected[stage]
        if state['G'] != (expected_g, 0, raw_g, genre_labels):
            raise RuntimeError(f'{stage}: expected enabled Genre choices/index/value '
                               f'{(expected_g, 0, raw_g, genre_labels)!r}, got {state["G"]!r}')
        if state['C'] != (expected_c, 0, raw_c, chipset_labels):
            raise RuntimeError(f'{stage}: expected enabled Chipset choices/index/value '
                               f'{(expected_c, 0, raw_c, chipset_labels)!r}, got {state["C"]!r}')
        actual = [row[2] for row in state['rows']]
        if actual != rows:
            raise RuntimeError(f'{stage}: expected visible rows {rows!r}, got {actual!r}')
    print(f'PASS: observed empty/assigned {name} native chooser states and row filtering')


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
                original = case / 'original.csv'
                saved = case / SNAPSHOT_FILE
                before = smoke_snapshot(shared, 'before')
                verify_unchanged_saved_list(before, original)
                verify_unchanged_saved_list(original, saved)
                tool = smoke_record_tool(shared)
                expect_smoke_records(decode_smoke_snapshot(tool, saved),
                                     read_smoke_records(before.with_suffix('.records')), f'{name} saved library')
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
    parser.add_argument('--native', action='store_true', help='run launcher through its ReAction UI')
    scenario = parser.add_mutually_exclusive_group()
    scenario.add_argument('--launch', choices=LAUNCH_TARGETS, help='launch a fixture with launcher')
    parser.add_argument('--time-launch', action='store_true', help='measure Return to WHDLoad fixture entry')
    parser.add_argument('--search-launch', choices=('live', 'enter'),
                        help='reach the WHDLoad fixture from Search by keyboard alone, in this search mode')
    launch_workload = parser.add_mutually_exclusive_group()
    launch_workload.add_argument('--launch-rows', type=int, choices=LAUNCH_BENCH_ROWS,
                                 help='synthetic timed launch library size (default: 203)')
    launch_workload.add_argument('--launch-library', type=Path,
                                 help='real 203-game CSV to stage with one dispatch record')
    parser.add_argument('--launch-profile', type=Path, help='trusted local timed launch IDE profile template')
    parser.add_argument('--launch-image', type=Path, help='timed launch IDE image')
    parser.add_argument('--launch-binary', type=Path, help=f'timed launch CPU-specific {APP_DISPLAY_NAME} executable')
    parser.add_argument('--launch-machine', choices=('a1200-68020', 'a600-68000', 'a600-68000-constrained'),
                        help='timed launch machine (default: a1200-68020)')
    parser.add_argument('--save-stats-on-exit', action='store_true',
                        help='check deferred saving instead of saving before launch')
    parser.add_argument('--workbench-start', action='store_true',
                        help=f'start the {APP_DISPLAY_NAME} from its Workbench tool icon')
    parser.add_argument('--fixture', type=Path, help=f'override the native {SNAPSHOT_FILE} fixture')
    parser.add_argument('--expected-csv', type=Path, help='CSV control for the completed real repository scan')
    parser.add_argument('--packaged', action='store_true',
                        help='install the native archive in a disposable guest with MUI disabled')
    parser.add_argument('--archive', type=Path, help='test an existing native release archive')
    parser.add_argument('--locale-fallback', action='store_true',
                        help='expect English from a package under the selected guest locale')
    parser.add_argument('--base-32', type=Path,
                        help='directory containing baseline.hdf and baseline.uae for stock AmigaOS 3.2')
    parser.add_argument('--native-baseline', type=Path,
                        help='baseline.hdf and baseline.uae directory for an unpackaged native workflow')
    parser.add_argument('--capture', action='store_true', help=f'save the {APP_DISPLAY_NAME} window image in the run directory')
    parser.add_argument('--keep-artifacts', action='store_true',
                        help='keep the disposable disk, build, and staged repository copies')
    scenario.add_argument('--close-gadget', action='store_true', help=f'exit {APP_DISPLAY_NAME} via its close gadget')
    scenario.add_argument('--scan', action='store_true', help='scan a synthetic repository through ASL')
    scenario.add_argument('--sort', action='store_true', help='verify column header sorting')
    scenario.add_argument('--favourites', action='store_true', help='verify Favourites with search and sorting')
    scenario.add_argument('--play-history', action='store_true', help='verify Last, Most and Never Played')
    scenario.add_argument('--hidden', action='store_true', help='verify the native Hidden Games menu')
    scenario.add_argument('--workflow', choices=WORKFLOWS,
                          help='verify a native editing or input workflow')
    parser.add_argument('--fault', choices=('app-exit', 'changed-fixture', 'whdload-no-filelog'),
                        help='deliberately trip a native smoke test assertion')
    parser.add_argument('--recover-save', choices=['drawer', 'staged', 'backup', 'promoted'],
                        help='stage an interrupted save before a scan')
    args = parser.parse_args(argv)
    if args.expected_csv and (args.workflow != 'real-repositories' or not args.expected_csv.is_file()):
        parser.error('--expected-csv requires real-repositories and an existing CSV file')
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
    if args.locale_fallback and (not args.packaged or args.workflow not in LOCALE_WORKFLOWS):
        parser.error('--locale-fallback requires a packaged locale workflow')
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
    if args.fixture and args.workflow in (*ROW_FIXTURES, 'search-suite', 'real-repositories', 'choice-locales'):
        parser.error(f'--workflow {args.workflow} uses its own fixture')
    if args.recover_save and not (args.native and args.scan):
        parser.error('--recover-save requires --native --scan')
    if args.save_stats_on_exit and not (args.launch or args.workflow == 'skipped-rows'):
        parser.error('--save-stats-on-exit requires a launch scenario')
    if args.workbench_start and not (args.launch or args.packaged):
        parser.error('--workbench-start requires a launch scenario or --native --packaged')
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
        args.launch_rows = len(SEARCH_LAUNCH_TITLES) if args.search_launch else 2
    if args.search_launch and (not args.native or args.launch != 'whdload' or args.packaged or
                               args.time_launch or args.workbench_start):
        parser.error('--search-launch requires an unpackaged --native --launch whdload shell run')
    args.native_cpu = None
    if args.native_baseline:
        if not args.native or args.time_launch or args.base_32:
            parser.error('--native-baseline requires an untimed --native run without --base-32')
        try:
            profile = (args.native_baseline / 'baseline.uae').read_bytes()
        except OSError as exc:
            parser.error(str(exc))
        models = re.findall(rb'^cpu_model=([^\r\n]*)', profile, re.MULTILINE)
        if len(models) != 1 or models[0] not in (b'68000', b'68020'):
            parser.error('the native baseline must identify exactly one 68000 or 68020 CPU')
        args.native_cpu = models[0].decode('ascii')
        args.native_profile_sha256 = hashlib.sha256(profile).hexdigest()
    args.baseline = args.native_baseline or args.base_32 or BASE
    return args


def check_prerequisites(args, plans):
    baseline_inputs = tuple(args.baseline / f'baseline.{suffix}' for suffix in ('hdf', 'uae'))
    for path in (XDFTOOL,) if args.time_launch else (XDFTOOL, *baseline_inputs):
        if not path.is_file():
            raise RuntimeError(f'Missing prerequisite: {path}; see CONTRIBUTING.md#winuae-tests')
    check_guest_tools(plans, args.launch_image if args.time_launch else baseline_inputs[0])


def run_inputs(args):
    """Files a run reads, which retention must not remove."""
    return (args.fixture, args.baseline, args.archive, args.launch_image, args.launch_profile, args.launch_binary,
            args.launch_library, args.expected_csv)


def main():
    if sys.argv[1:2] == ['prune']:
        prune_runs(sys.argv[2:])
        return
    args = parse_options(sys.argv[1:])
    plans = plan_scenarios(args)
    check_prerequisites(args, plans)
    with retained_runs(run_inputs(args), minimum_runs=len(plans) if args.workflow == 'choice-locales' else 0):
        run_scenarios(args, plans)


def run_plans(plans, members=None):
    outputs = []
    for plan in plans:
        if plan.fixture_from is not None:
            fixture = smoke_snapshot(outputs[plan.fixture_from], 'after-exit')
            plan = plan.with_fixture(fixture, fixture.with_suffix('.records'))
        outputs.append(run_guest(plan, members))
    return outputs


def run_scenarios(args, plans):
    if len(plans) == 1:
        run_plans(plans)
        return
    work = new_run_directory(f'scenario-{args.workflow}', keep=args.keep_artifacts)
    members = []
    failure = None
    try:
        run_plans(plans, members)
        print(f'PASS: {APP_DISPLAY_NAME} reopened the edited CSV without changing its bytes')
    except BaseException as exc:
        failure = exc
        raise
    finally:
        write_run_result(work, {'kind': 'scenario', 'scenario': args.workflow, 'members': members}, failure)


def run_guest(plan, members=None):
    args = plan.options
    checkout, source_dirty = checkout_state()
    work = new_run_directory('run', keep=args.keep_artifacts)
    if members is not None:
        members.append(work.name)
    shared = work / 'shared'
    shared.mkdir()
    print(f'Test artifacts: {work}', flush=True)

    guest = GuestProcess(work)
    failure = None
    try:
        config_win = prepare_guest(plan, work, shared)
        with guest:
            guest.start(config_win)
            result = wait_for_guest(plan, shared, guest)
        verify_guest_result(plan, shared, result)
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


def run_git(repository, *args, **options):
    """Run Git on this repository, even when the caller is a Git hook that names another one."""
    names = subprocess.check_output(['git', 'rev-parse', '--local-env-vars'], text=True).split()
    env = {name: value for name, value in os.environ.items() if name not in names}
    return run('git', '-C', str(repository), *args, stdout=subprocess.PIPE, env=env, **options).stdout


def checkout_state():
    try:
        revision = run_git(ROOT, 'rev-parse', 'HEAD', stderr=subprocess.DEVNULL).decode().strip()
        changes = run_git(ROOT, 'status', '--porcelain', '--untracked-files=normal', '--',
                          'src', 'assets', 'config/product.mk', 'Makefile.docker', 'scripts', 'LICENSE',
                          stderr=subprocess.DEVNULL)
    except (OSError, subprocess.CalledProcessError):
        return None, None
    return revision, bool(changes)


def report_run(plan, work, shared, checkout, source_dirty, failure, cleanup_error):
    source = plan.build
    built_from_checkout = source.frontend == 'native' and not (source.archive or source.binary)
    version = shared / 'version.txt'
    inputs = shared / 'source.sha256'
    archive = shared / f'{PACKAGE_DRAWER}.lha'
    packaged = plan.options.packaged
    member = f'{PACKAGE_DRAWER}.000' if getattr(plan.options, 'native_cpu', None) == '68000' else PACKAGE_DRAWER
    binary = shared / PACKAGE_DRAWER / member if packaged else shared / PACKAGE_DRAWER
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
        if plan.options.recover_save:
            report['recover_save'] = plan.options.recover_save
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
        if getattr(plan.options, 'native_cpu', None):
            rendered = work / 'test.uae'
            rendered_digest = hashlib.sha256(rendered.read_bytes()).hexdigest() if rendered.is_file() else None
            report['native_profile'] = {
                'cpu': plan.options.native_cpu,
                'source_profile_sha256': plan.options.native_profile_sha256,
                'rendered_profile_sha256': rendered_digest,
            }
        report['guest_version'] = version.read_text(errors='replace').strip() if version.is_file() else None
        report['source_sha256'] = inputs.read_text().strip() if inputs.is_file() else None
        report['archive_sha256'] = (hashlib.sha256(archive.read_bytes()).hexdigest()
                                    if packaged and archive.is_file() else None)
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
    if decode_snapshot((shared / SNAPSHOT_FILE).read_bytes()) != real_launch_csv(source):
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
        raise ValueError('binary metadata must include a recorded launcher source revision')
    expected_workload = launch_workload(args, path.parent)
    if any(workload.get(key) != value for key, value in expected_workload.items()):
        raise ValueError('workload metadata must match the timed launch workload')
    if args.launch_library and inputs['fixtures_sha256'][SNAPSHOT_FILE] != hashlib.sha256(
            path.with_name(SNAPSHOT_FILE).read_bytes()).hexdigest():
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
        except (OSError, ValueError, RuntimeError) as exc:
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


def launch_binary_record(binary, machine, *, allow_unrecorded=False):
    from bench import MACHINES

    expected_cpu = MACHINES[machine]['cpu_model']
    data = binary.read_bytes()
    builds = set(re.findall(rb'%s (680[0-9]0)\n%s: ([^\x00\r\n]*)\n\n', data))
    if len(builds) != 1:
        raise ValueError(f'{binary} must embed one launcher build CPU and source revision')
    cpu_bytes, revision_bytes = builds.pop()
    cpu = cpu_bytes.decode('ascii')
    if cpu != expected_cpu:
        raise ValueError(f'{binary} must identify itself as a {expected_cpu} launcher build (found {cpu})')
    revision = revision_bytes.decode('ascii', errors='replace')
    if not recorded_launch_revision(revision) and not (allow_unrecorded and revision == 'unrecorded'):
        raise ValueError(f'{binary} must embed a recorded launcher source revision')
    return {'cpu': cpu, 'revision': revision, 'sha256': hashlib.sha256(data).hexdigest()}


def render_launch_profile(template, disk, shared, machine):
    from bench import profile_settings, render_profile

    profile = render_profile(template, disk, shared, machine)
    settings = profile_settings(profile)
    disk_geometry = '0,0,0,512,0,,ide0_mainboard'
    quoted_disk = disk.replace('\\', '\\\\')
    control_mount = f'rw,CTL:LauncherTest:{shared},0'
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

    binary = launch_binary_record(shared / PACKAGE_DRAWER, args.launch_machine)
    template_bytes = args.launch_profile.read_bytes()
    template = template_bytes.decode('cp1252')
    profile = render_launch_profile(template, windows_path(disk), windows_path(shared), args.launch_machine)
    config = work / 'test.uae'
    config_win = windows_path(config)
    if ' ' in config_win:
        raise RuntimeError('Test workspace path contains spaces; adjust argument quoting first')
    config.write_bytes(profile.encode('cp1252'))
    shutil.copyfile(ROOT / 'assets/genre-suggestions.txt', shared / 'genre-suggestions.txt')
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
    for name in (PACKAGE_DRAWER, SNAPSHOT_FILE, *LAUNCH_BENCH_ASSETS):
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
    if args.workflow in LOCALE_WORKFLOWS:
        stage_locale_preferences(disk, work, LOCALE_WORKFLOWS[args.workflow])
    elif getattr(args, 'test_locale', None):
        stage_locale_preferences(disk, work, args.test_locale)
    elif args.workflow in CHOICE_LOCALES:
        stage_choice_screen_preferences(disk, work)
        stage_choice_locale_preferences(disk, work, CHOICE_LOCALES[args.workflow][0])
    if args.workflow in ('game-edit-title-instance', LOCATION_REMOVAL) or args.workflow in METADATA_IMPORT_WORKFLOWS:
        # PAL high-res non-interlaced, 640 x 256 x 2, for the seven-field editor and the removal requester.
        stage_choice_screen_preferences(disk, work, 0x00029000, 640, 256, 2)
    if args.launch:
        install_launch_fixture(disk, shared)
    startup = work / 'startup-sequence'
    disk_tool(disk, 'read', 'S/Startup-Sequence', str(startup))
    data = startup.read_bytes()
    marker = b'\nLoadWB\n'
    if data.count(marker) != 1:
        raise RuntimeError('Baseline startup sequence does not contain exactly one LoadWB line')
    startup.write_bytes(data.replace(marker, marker +
        b'C:Wait 3\nIF EXISTS LauncherTest:run\n'
        b'  Execute LauncherTest:run\nEndIF\n'))
    disk_tool(disk, 'rename', 'S/Startup-Sequence', 'S/Original-Startup-Sequence',
              '+', 'write', str(startup), 'S/Startup-Sequence')

    disk_win = windows_path(disk)
    shared_win = windows_path(shared)
    profile = (args.baseline / 'baseline.uae').read_bytes()
    if (getattr(args, 'native_cpu', None) and
            hashlib.sha256(profile).hexdigest() != args.native_profile_sha256):
        raise RuntimeError('The native baseline profile changed during staging')
    lines = profile.decode('cp1252').splitlines()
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
    if boots_unthrottled(plan):
        lines = [line for line in lines if not line.startswith('warp=')] + ['warp=true']
    lines.extend([f'filesystem2=rw,DH1:LauncherTest:{shared_win},0',
                  f'uaehf1=dir,rw,DH1:LauncherTest:{shared_win},0'])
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
            if result := marker_ready():
                return result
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
        if args.time_launch:
            error = shared / 'launch-dispatch-error.txt'
            if error.is_file() and (message := error.read_text(encoding='ascii').strip()):
                raise RuntimeError(message)
        value = read_guest_status(result)
        if value == 'FAIL':
            return value
        if plan.verification == 'app' and value == 'PASS':
            status = read_guest_status(app_result)
            if status in ('PASS', 'FAIL'):
                return 'PASS' if status == 'PASS' else 'APP-FAIL'
        return value if value == 'PASS' and plan.verification != 'app' else None

    timeout = 240 if args.time_launch or args.workflow in CHOICE_LOCALES else 120
    if plan.name == 'game-edit' and getattr(args, 'native_cpu', None) == '68000':
        timeout = 180
    return guest.wait(marker_ready, timeout, 1,
                      early_exit='WinUAE exited before the guest test completed',
                      timeout_error=TimeoutError(f'WinUAE did not produce a result within {timeout} seconds'))


def verify_guest_result(plan, shared, result):
    args = plan.options
    if plan.verification == 'search-suite':
        verify_search_suite(shared, completed=result == 'PASS')
    if result == 'FAIL':
        raise RuntimeError('Amiga guest test failed')
    if result == 'APP-FAIL':
        raise RuntimeError('Launcher command returned a failure status')
    if args.base_32:
        version = (shared / 'version.txt').read_text().strip()
        if version != 'Kickstart 47.96, Workbench 47.2':
            raise RuntimeError(f'Wrong base 3.2 guest version: {version}')
    if plan.verification in ('app', 'core-suite'):
        verify_saved_list(shared, args)
    if args.workflow in ROW_STEPS:
        verify_rows(shared, args.workflow)
    print('Result: PASS')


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
