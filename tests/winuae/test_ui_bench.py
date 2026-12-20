import csv
from io import StringIO
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from benchmark_rows import SNAPSHOT_FILE, EMPTY_SNAPSHOT, build_csv_record_tool
from compact_snapshot import decode_snapshot, encode_snapshot
import demo
import smoke
from ui_bench import (PHASES, ROOT_PATH, STAGES, UI_STARTUP_MAX_ROWS, expected_startup_rows, install_fixture,
                      prepare_startup_image, read_measurements, stage_startup, verify_startup, write_fixture)


def setUpModule():
    directory = tempfile.TemporaryDirectory()
    unittest.addModuleCleanup(directory.cleanup)
    global RECORD_TOOL
    RECORD_TOOL = build_csv_record_tool(Path(directory.name) / 'library-records')


def fixture_game(title, path, *, edited='', instance=0, hidden=0, membership=0):
    return edited, 'Arcade', '', '', 0, 1, 'OCS', title, path, instance, membership, 0, hidden, 0, 0, 0


def fixture_snapshot(rows, *, ending='\n'):
    output = StringIO(newline='')
    output.write(EMPTY_SNAPSHOT)
    csv.writer(output, delimiter=';', quoting=csv.QUOTE_NONNUMERIC, lineterminator=ending).writerows(rows)
    return output.getvalue().encode('latin-1')


class UIBenchmarkTests(unittest.TestCase):
    def test_fixed_lists_match_search_favourites_and_preview_fixtures(self):
        for size in (1000, 3000):
            with self.subTest(size=size), tempfile.TemporaryDirectory() as directory:
                work = Path(directory)
                write_fixture(work, size)
                with StringIO(decode_snapshot((work / SNAPSHOT_FILE).read_bytes()).decode('ascii')) as stream:
                    self.assertEqual(stream.read(len(EMPTY_SNAPSHOT)), EMPTY_SNAPSHOT)
                    rows = list(csv.reader(stream, delimiter=';', strict=True))
                self.assertEqual(len(rows), size)
                self.assertEqual([row[7] for row in rows], sorted(row[7] for row in rows))
                self.assertEqual([row[8] for row in rows],
                                 [f'{ROOT_PATH}/{i:04d}/Run.slave' for i in range(1, size + 1)])
                self.assertEqual(sum('alp' in row[7].lower() for row in rows), size // 2)
                self.assertEqual(sum('alph' in row[7].lower() for row in rows), size // 4)
                self.assertFalse(any('alphx' in row[7].lower() for row in rows))
                self.assertEqual([i for i, row in enumerate(rows, 1) if row[11] == '1'],
                                 list(range(4, size + 1, 4)))
                self.assertTrue((work / f'UiLibrary/0002/{smoke.SCREENSHOT_FILE}').is_file())
                self.assertTrue((work / 'UiLibrary/0003/Run.info').is_file())
                self.assertFalse((work / 'UiLibrary/0004').exists())

    def test_measurements_require_all_stages_and_real_activity(self):
        counts = {('startup', 'csv-load'): 1, ('startup', 'window-open'): 1,
                  ('startup', 'startup-ready'): 1, ('search-1', 'list'): 6, ('search-2', 'list'): 6,
                  ('groups', 'list'): 4, ('navigation', 'move'): 12,
                  ('first-preview', 'game-load'): 1, ('layout', 'layout-mode'): 2}
        lines = ['frequency 100']
        for stage in STAGES:
            lines.append(f'memory {stage} 101 99 1000 1003')
            lines.append(f'low-memory {stage} 88 990 52 587 5')
            for phase in PHASES:
                lines.append(f'phase {stage} {phase} 10 {counts.get((stage, phase), 0)}')
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'ui-perf.txt'
            text = '\n'.join(lines) + '\n'
            path.write_text(text, encoding='ascii')
            result = read_measurements(path, require_memory=True)
            nav = result['stages']['navigation']
            self.assertEqual(nav['phases']['move'], dict(ticks=10, calls=12, seconds=.1))
            self.assertEqual(nav['memory']['chip_delta'], -2)
            self.assertEqual(nav['memory']['fast_delta'], 3)
            self.assertEqual(nav['memory_low_water']['largest_fast_low'], 587)
            path.write_text(text.replace('low-memory startup 88 990 52 587 5\n', ''), encoding='ascii')
            with self.assertRaisesRegex(ValueError, 'low-water mark for startup'):
                read_measurements(path, require_memory=True)
            path.write_text(text.replace('navigation move 10 12', 'navigation move 10 11'), encoding='ascii')
            with self.assertRaisesRegex(ValueError, '12 measured keyboard'):
                read_measurements(path)
            path.write_text(text.replace('phase groups render 10 0\n', ''), encoding='ascii')
            with self.assertRaisesRegex(ValueError, 'Incomplete phase report for groups'):
                read_measurements(path)
            path.write_text(text.replace('startup startup-ready 10 1', 'startup startup-ready 9 1'),
                            encoding='ascii')
            with self.assertRaisesRegex(ValueError, 'Startup completed before its window'):
                read_measurements(path)
            for before, after, message in (
                    ('startup game-load 10 0', 'startup game-load 10 1', 'Startup ran game-load'),
                    ('first-preview game-load 10 1', 'first-preview game-load 10 2', 'exactly once'),
                    ('layout layout-mode 10 2', 'layout layout-mode 10 1', 'both layout changes'),
                    ('layout attach-sort 10 0', 'layout attach-sort 10 1', 'compact width ran attach-sort'),
                    ('layout icon-attempt 10 0', 'layout icon-attempt 10 1', 'compact width ran icon-attempt')):
                with self.subTest(message=message):
                    path.write_text(text.replace(f'phase {before}\n', f'phase {after}\n'), encoding='ascii')
                    with self.assertRaisesRegex(ValueError, message):
                        read_measurements(path)

    def test_fixture_mounts_the_first_game_artwork(self):
        with tempfile.TemporaryDirectory() as directory:
            work = Path(directory)
            write_fixture(work, 1000)
            screenshot = work / f'UiLibrary/0001/{smoke.SCREENSHOT_FILE}'
            self.assertEqual(screenshot.read_bytes(), smoke.solid_ilbm(120, 72))
            with patch('ui_bench.smoke.disk_tool') as tool:
                install_fixture(work / 'disk.hdf', work)
            guest_screenshot = f'ScanBench/UiLibrary/0001/{smoke.SCREENSHOT_FILE}'
            self.assertIn(guest_screenshot, tool.call_args.args)

    def test_startup_stages_only_the_requested_library(self):
        with tempfile.TemporaryDirectory() as directory:
            work = Path(directory)
            fixture = work / 'real.csv'
            rows = [fixture_game(f'Game {i} é', f'BENCH:Games/{i}/Run.slave')
                    for i in reversed(range(3, demo.GAME_COUNT))]
            rows.extend((fixture_game('Beta', 'BENCH:Games/2/Run.slave', instance=4),
                         fixture_game('Zulu', 'BENCH:Games/1/Run.slave', instance=3, edited='Alpha; é'),
                         fixture_game('alpha', 'BENCH:Games/0/Run.slave')))
            fixture.write_bytes(fixture_snapshot(rows, ending='\r\n'))
            image, disk, binary, startup = (work / name for name in ('input.hdf', 'guest.hdf', 'probe', 'startup'))
            image.write_bytes(b'input disk')
            empty_csv = work / 'zero.csv'
            empty_csv.write_bytes(fixture_snapshot(()))
            for kind, source, rows in (('empty', None, 0), ('csv', fixture, demo.GAME_COUNT), ('csv', empty_csv, 0)):
                with self.subTest(kind=kind):
                    folder = work / (source.stem if source else kind)
                    folder.mkdir()
                    expected = stage_startup(folder, source, RECORD_TOOL)
                    self.assertEqual(len(expected), rows)
                    files = {'run', 'launch-app'}
                    if source:
                        files.add(SNAPSHOT_FILE)
                        self.assertEqual((folder / SNAPSHOT_FILE).read_bytes(), encode_snapshot(source.read_bytes()))
                    if rows:
                        self.assertEqual(expected[:2], [(b'BENCH:Games/1/Run.slave', b'Alpha; \xe9'),
                                                        (b'BENCH:Games/2/Run.slave', b'Beta [4]')])
                        self.assertEqual(expected[-1], (b'BENCH:Games/0/Run.slave', b'alpha'))
                    self.assertEqual({path.name for path in folder.iterdir()}, files)
                    run, launch = [(folder / name).read_text(encoding='ascii') for name in ('run', 'launch-app')]
                    self.assertIn(f'ui-startup-files {kind} >LauncherTest:startup-files.log', run)
                    self.assertIn(f'ui-startup {rows} >LauncherTest:ui-driver.log', run)
                    self.assertNotIn(f'Copy SYS:ScanBench/{smoke.PREFERENCES_FILE}', run)
                    self.assertLess(run.index('ui-startup-files'), run.index('C:Run'))
                    self.assertLess(launch.index('launcher >'), launch.index('ui-startup-files'))
                    self.assertLess(launch.index('ui-startup-files'), launch.index('Echo 0 >'))
                    self.assertEqual('LauncherTest:saved.csv' in launch, source is not None)
                    with patch('ui_bench.bench.install_startup') as hook, patch('ui_bench.smoke.disk_tool') as tool:
                        prepare_startup_image(image, disk, binary, folder, startup)
                    self.assertEqual(image.read_bytes(), disk.read_bytes())
                    hook.assert_called_once_with(disk, startup)
                    commands = tool.call_args.args
                    self.assertEqual(f'ScanBench/{SNAPSHOT_FILE}' in commands, source is not None)
                    self.assertNotIn(f'ScanBench/{smoke.PREFERENCES_FILE}', commands)

    def test_startup_csv_counts_native_visible_rows_up_to_the_probe_limit(self):
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / 'startup.csv'
            visible = [fixture_game(f'Game {i:04}', f'SYS:Game/{i}') for i in range(UI_STARTUP_MAX_ROWS - 1)]
            quoted = fixture_game('Title with "quotes"', 'OTHER:Game', membership=-1)
            filtered = [fixture_game('Hidden', 'SYS:Hidden', hidden=2), fixture_game('Dormant', 'SYS:Dormant', membership=2)]
            source.write_bytes(fixture_snapshot([*visible, *filtered, quoted]).rstrip(b'\n'))
            expected = expected_startup_rows(source, RECORD_TOOL)
            self.assertEqual(len(expected), UI_STARTUP_MAX_ROWS)
            self.assertEqual(expected[-1], (b'OTHER:Game', b'Title with "quotes"'))
            source.write_bytes(fixture_snapshot([*visible, visible[0], quoted]))
            with self.assertRaisesRegex(ValueError, f'at most {UI_STARTUP_MAX_ROWS} visible rows'):
                expected_startup_rows(source, RECORD_TOOL)
            source.write_bytes(fixture_snapshot(filtered) + b'invalid\n')
            with self.assertRaisesRegex(ValueError, 'record tool could not decode a complete library'):
                expected_startup_rows(source, RECORD_TOOL)

    def test_startup_requires_native_state_and_verified_saved_files(self):
        with tempfile.TemporaryDirectory() as directory:
            work = Path(directory)
            expected_games = [(b'BENCH:Games/2/Run.slave', b'Alpha; \xe9'),
                              (b'BENCH:Games/1/Run.slave', b'Beta [4]')]
            zero_visible = fixture_snapshot([fixture_game('Hidden', 'SYS:Hidden', hidden=1)], ending='\r\n')
            visible = fixture_snapshot([fixture_game('Original', 'BENCH:Games/2/Run.slave', edited='Alpha; é'),
                                        fixture_game('Beta', 'BENCH:Games/1/Run.slave', instance=4)], ending='\r\n')
            for fixture, expected in ((None, []), (visible, expected_games), (zero_visible, []), (fixture_snapshot(()), [])):
                with self.subTest(fixture=fixture):
                    rows = len(expected)
                    folder = Path(tempfile.mkdtemp(dir=work))
                    kind = 'empty' if fixture is None else 'csv'
                    if fixture is not None:
                        (folder / SNAPSHOT_FILE).write_bytes(fixture)
                    driver = folder / 'ui-driver.log'
                    driver.write_text('UI_STARTUP_VERIFIED 1 rows, empty selection\n', encoding='ascii')
                    with self.assertRaisesRegex(RuntimeError, 'startup rows and empty selection'):
                        verify_startup(folder, expected, RECORD_TOOL)
                    driver.write_text(f'UI_STARTUP_VERIFIED {rows} rows, empty selection\n', encoding='ascii')
                    files = folder / 'startup-files.log'
                    check = f'UI_STARTUP_FILES_VERIFIED {kind}\n'
                    files.write_text(check, encoding='ascii')
                    with self.assertRaisesRegex(RuntimeError, 'before launch and after exit'):
                        verify_startup(folder, expected, RECORD_TOOL)
                    files.write_text(check * 2, encoding='ascii')
                    saved = folder / 'saved.csv'
                    if fixture is not None:
                        saved.write_bytes(fixture + b'\n')
                        with self.assertRaisesRegex(RuntimeError, 'changed the saved game list'):
                            verify_startup(folder, expected, RECORD_TOOL)
                        saved.write_bytes(fixture)
                    else:
                        saved.touch()
                        with self.assertRaisesRegex(RuntimeError, 'produced a saved game list'):
                            verify_startup(folder, expected, RECORD_TOOL)
                        saved.unlink()
                    capture = folder / 'startup-rows.bin'
                    with self.assertRaisesRegex(RuntimeError, 'did not capture'):
                        verify_startup(folder, expected, RECORD_TOOL)
                    # Keep all success markers and CSV bytes while changing the attached rows.
                    if rows:
                        alpha, beta = expected
                        for observed in ([beta, alpha], [alpha, alpha], [alpha, (beta[0], b'Beta')]):
                            with self.subTest(observed=observed):
                                capture.write_bytes(b''.join(path + b'\0' + title + b'\0'
                                                             for path, title in observed))
                                with self.assertRaisesRegex(RuntimeError, r'startup-rows\.bin row [12]'):
                                    verify_startup(folder, expected, RECORD_TOOL)
                        capture.write_bytes(alpha[0] + b'\0' + alpha[1])
                        with self.assertRaisesRegex(RuntimeError, r'Incomplete startup-rows\.bin capture'):
                            verify_startup(folder, expected, RECORD_TOOL)
                    capture.write_bytes(b''.join(path + b'\0' + title + b'\0' for path, title in expected))
                    verify_startup(folder, expected, RECORD_TOOL)

    def test_startup_report_requires_both_timings_and_only_the_startup_stage(self):
        counts = {'csv-load': 1, 'window-open': 1, 'startup-ready': 1}
        ticks = {'csv-load': 0, 'window-open': 10, 'startup-ready': 12}
        lines = ['frequency 100', 'memory startup 101 99 1000 1003', 'low-memory startup 88 990 52 587 5']
        lines.extend(f'phase startup {phase} {ticks.get(phase, 0)} {counts.get(phase, 0)}' for phase in PHASES)
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'ui-perf.txt'
            report = '\n'.join(lines) + '\n'
            path.write_text(report, encoding='ascii')
            stages = read_measurements(path, startup_only=True, require_memory=True)['stages']
            self.assertEqual(list(stages), ['startup'])
            self.assertEqual(stages['startup']['phases']['window-open']['seconds'], .10)
            self.assertEqual(stages['startup']['phases']['startup-ready']['seconds'], .12)
            with self.assertRaisesRegex(ValueError, 'Expected UI stages'):
                read_measurements(path)
            path.write_text(report + 'memory search-1 101 99 1000 1003\n', encoding='ascii')
            with self.assertRaisesRegex(ValueError, 'Expected UI stages'):
                read_measurements(path, startup_only=True)
            for phase, value in (('window-open', 10), ('startup-ready', 12)):
                path.write_text(report.replace(f'{phase} {value} 1', f'{phase} {value} 0'), encoding='ascii')
                with self.assertRaisesRegex(ValueError, f'one startup measurement for {phase}'):
                    read_measurements(path, startup_only=True)
