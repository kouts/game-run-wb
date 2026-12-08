import csv
import os
from pathlib import Path
import shlex
import subprocess
import tempfile
import unittest
from unittest.mock import patch

from benchmark_rows import build_csv_record_tool, dump_records, saved_list_name
from bench import sha256
import demo
import smoke
from ui_bench import (PHASES, ROOT_PATH, STAGES, STARTUP_LIVE, STARTUP_LIVE_MARKER, UI_STARTUP_MAX_ROWS,
                      expected_startup_rows, install_fixture, prepare_startup_image, read_measurements,
                      stage_startup, stage_warm_library, verify_startup, write_fixture)


def setUpModule():
    directory = tempfile.TemporaryDirectory()
    unittest.addModuleCleanup(directory.cleanup)
    global RECORD_TOOL
    RECORD_TOOL = build_csv_record_tool(Path(directory.name) / 'library-records')


class UIBenchmarkTests(unittest.TestCase):
    def test_fixed_lists_match_search_favourites_and_preview_fixtures(self):
        for size in (1000, 3000):
            with self.subTest(size=size), tempfile.TemporaryDirectory() as directory:
                work = Path(directory)
                write_fixture(work, size)
                with (work / 'gameslist.csv').open(encoding='ascii', newline='') as stream:
                    rows = list(csv.reader(stream, delimiter=';', strict=True))
                self.assertEqual(len(rows), size)
                self.assertEqual([row[1] for row in rows], sorted(row[1] for row in rows))
                self.assertEqual([row[3] for row in rows],
                                 [f'{ROOT_PATH}/{i:04d}/Run.slave' for i in range(1, size + 1)])
                self.assertEqual(sum('alp' in row[1].lower() for row in rows), size // 2)
                self.assertEqual(sum('alph' in row[1].lower() for row in rows), size // 4)
                self.assertFalse(any('alphx' in row[1].lower() for row in rows))
                self.assertEqual([i for i, row in enumerate(rows, 1) if row[4] == '1'],
                                 list(range(4, size + 1, 4)))
                self.assertEqual((work / smoke.HISTORICAL_PREVIEW_NAME).read_bytes(),
                                 smoke.HISTORICAL_PREVIEW.read_bytes())
                self.assertTrue((work / f'UiLibrary/0002/{smoke.SCREENSHOT_FILE}').is_file())
                self.assertTrue((work / 'UiLibrary/0003/Run.info').is_file())
                self.assertFalse((work / 'UiLibrary/0004').exists())

    def test_measurements_require_all_stages_and_real_activity(self):
        counts = {('startup', 'csv-load'): 1, ('startup', 'window-open'): 1,
                  ('startup', 'startup-ready'): 1, ('search-1', 'list'): 6, ('search-2', 'list'): 6,
                  ('groups', 'list'): 4, ('navigation', 'move'): 12,
                  ('first-preview', 'default-load'): 1, ('layout', 'layout-mode'): 2}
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
                    ('startup default-load 10 0', 'startup default-load 10 1', 'Startup ran default-load'),
                    ('first-preview default-load 10 1', 'first-preview default-load 10 2', 'exactly once'),
                    ('navigation default-load 10 0', 'navigation default-load 10 4', 'cached fallback'),
                    ('layout layout-mode 10 2', 'layout layout-mode 10 1', 'both layout changes'),
                    ('layout attach-sort 10 0', 'layout attach-sort 10 1', 'compact width ran attach-sort'),
                    ('layout icon-attempt 10 0', 'layout icon-attempt 10 1', 'compact width ran icon-attempt')):
                with self.subTest(message=message):
                    path.write_text(text.replace(f'phase {before}\n', f'phase {after}\n'), encoding='ascii')
                    with self.assertRaisesRegex(ValueError, message):
                        read_measurements(path)

    def test_fixture_uses_the_requested_fallback_bytes(self):
        with tempfile.TemporaryDirectory() as directory:
            work = Path(directory)
            fallback = work / 'baseline.iff'
            fallback.write_bytes(smoke.solid_ilbm(160, 128))
            write_fixture(work, 1000, fallback)
            self.assertEqual((work / smoke.HISTORICAL_PREVIEW_NAME).read_bytes(), fallback.read_bytes())

    def test_game_preview_fixture_mounts_the_first_game_artwork(self):
        with tempfile.TemporaryDirectory() as directory:
            work = Path(directory)
            write_fixture(work, 1000, game_previews=True)
            screenshot = work / f'UiLibrary/0001/{smoke.SCREENSHOT_FILE}'
            self.assertEqual(screenshot.read_bytes(), smoke.solid_ilbm(120, 72))
            self.assertFalse((work / smoke.HISTORICAL_PREVIEW_NAME).exists())
            with patch('ui_bench.smoke.disk_tool') as tool:
                install_fixture(work / 'disk.hdf', work)
            guest_screenshot = f'ScanBench/UiLibrary/0001/{smoke.SCREENSHOT_FILE}'
            self.assertIn(guest_screenshot, tool.call_args.args)

    def test_startup_stages_only_the_requested_library(self):
        with tempfile.TemporaryDirectory() as directory:
            work = Path(directory)
            fixture = work / 'real.csv'
            records = ''.join(
                f'0;"Game {i} é";"Arcade";"BENCH:Games/{i}/Run.slave";0;0;0;0;0;"";0;1;"OCS";\r\n'
                for i in reversed(range(3, demo.GAME_COUNT)))
            records += ('4;"Beta";"Arcade";"BENCH:Games/2/Run.slave";0;0;0;0;0;"";0;1;"OCS";\r\n'
                        '3;"Zulu";"Arcade";"BENCH:Games/1/Run.slave";0;0;0;0;0;"Alpha; é";0;1;"OCS";\r\n'
                        '0;"alpha";"Arcade";"BENCH:Games/0/Run.slave";0;0;0;0;0;"";0;1;"OCS";\r\n')
            records = records.encode('latin-1')
            fixture.write_bytes(records)
            image, disk, binary, startup = (work / name for name in ('input.hdf', 'guest.hdf', 'probe', 'startup'))
            image.write_bytes(b'input disk')
            empty_csv = work / 'zero.csv'
            empty_csv.touch()
            for kind, source, rows in (('empty', None, 0), ('csv', fixture, demo.GAME_COUNT), ('csv', empty_csv, 0)):
                with self.subTest(kind=kind):
                    folder = work / (source.stem if source else kind)
                    folder.mkdir()
                    expected = stage_startup(folder, source, RECORD_TOOL)
                    self.assertEqual(len(expected), rows)
                    files = {'run', 'launch-app'}
                    if source:
                        files.add('gameslist.csv')
                        self.assertEqual((folder / 'gameslist.csv').read_bytes(), source.read_bytes())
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
                    self.assertEqual('ScanBench/gameslist.csv' in commands, source is not None)
                    self.assertNotIn(f'ScanBench/{smoke.PREFERENCES_FILE}', commands)
                    self.assertNotIn('ScanBench/repos.prefs', commands)

    def test_startup_csv_counts_native_visible_rows_up_to_the_probe_limit(self):
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / 'startup.csv'
            visible = b''.join(f'0;"Game {i:04}";Arcade;SYS:Game/{i};0;0;0;0;0;\n'.encode('ascii')
                               for i in range(UI_STARTUP_MAX_ROWS - 1))
            quoted = b'0;"Title with "quotes"";Arcade;OTHER:Game;0;0;0;0;-1;'
            filtered = b'\n0;Hidden;Arcade;SYS:Hidden;0;0;0; +2 ;0;\r\n0;Dormant;Arcade;SYS:Dormant;0;0;0;0;2;\n'
            source.write_bytes(visible + filtered + quoted)
            expected = expected_startup_rows(source, RECORD_TOOL)
            self.assertEqual(len(expected), UI_STARTUP_MAX_ROWS)
            self.assertEqual(expected[-1], (b'OTHER:Game', b'Title with "quotes"'))
            source.write_bytes(visible + visible.splitlines(keepends=True)[0] + quoted)
            with self.assertRaisesRegex(ValueError, f'at most {UI_STARTUP_MAX_ROWS} visible rows'):
                expected_startup_rows(source, RECORD_TOOL)
            source.write_bytes(filtered + b'invalid\n')
            with self.assertRaisesRegex(ValueError, 'record tool could not decode a complete library'):
                expected_startup_rows(source, RECORD_TOOL)

    def test_candidate_startup_uses_the_selected_filename_and_opaque_snapshots(self):
        with tempfile.TemporaryDirectory() as directory:
            work = Path(directory)
            source = work / 'encoded'
            source.write_bytes(b'\0\xffopaque input')
            filename = 'Library-1.bin'
            tool = work / 'candidate-tool'
            dump = (b'1\tOriginal\tArcade\tSYS:Games/Run.slave\t0\t0\t0\t0\t0\t'
                    b'A\\x09\\xe9\\x5c\\x0a\t0\t2\tOCS\ncount\t1\n')
            for fixture in (None, source):
                with self.subTest(fixture=fixture):
                    folder = Path(tempfile.mkdtemp(dir=work))
                    with patch('benchmark_rows.subprocess.check_output', return_value=dump) as decode:
                        reference = dump if fixture else None
                        expected = stage_startup(folder, fixture, tool, filename=filename, reference=reference)
                        wanted = [(b'SYS:Games/Run.slave', b'A\t\xe9\\\n')] if fixture else []
                        self.assertEqual(expected, wanted)
                        kind = 'present' if fixture else 'empty'
                        run, launch = [(folder / name).read_text() for name in ('run', 'launch-app')]
                        self.assertIn(f'ui-startup-files {kind} {filename} >', run)
                        self.assertIn(f'ui-startup-files {kind} {filename} >>', launch)
                        self.assertEqual(f'Copy SYS:ScanBench/{filename} LauncherTest:saved.raw' in launch, bool(fixture))
                        rows = len(expected)
                        (folder / 'ui-driver.log').write_text(f'UI_STARTUP_VERIFIED {rows} rows, empty selection\n')
                        (folder / 'startup-files.log').write_text(f'UI_STARTUP_FILES_VERIFIED {kind}\n' * 2)
                        (folder / 'startup-rows.bin').write_bytes(b'SYS:Games/Run.slave\0A\t\xe9\\\n\0' if rows else b'')
                        if fixture:
                            (folder / 'startup-before.raw').write_bytes(source.read_bytes())
                            (folder / 'saved.raw').write_bytes(source.read_bytes())
                        hashes = verify_startup(folder, expected, tool, filename=filename, reference=reference,
                                                staged_digest=sha256(source) if fixture else None)
                        self.assertEqual('records_sha256' in hashes, bool(fixture))
                        if fixture:
                            self.assertEqual(decode.call_count, 4)
                            self.assertEqual((folder / 'starting-gameslist.raw').read_bytes(), source.read_bytes())
                            self.assertEqual((folder / 'saved.records').read_bytes(), dump)
                        else:
                            decode.assert_not_called()

    def test_encoded_startup_control_checks_hidden_dormant_and_order_at_every_checkpoint(self):
        with tempfile.TemporaryDirectory() as directory:
            folder = Path(directory)
            source = folder / 'fixture'
            source.write_bytes(b'\0\xff')
            csv = folder / 'independent.csv'
            csv.write_bytes(b'0;Shown;Arcade;SYS:One;0;0;0;0;0;\n'
                            b'0;Hidden;Arcade;SYS:Two;0;9;0;2;0;\n'
                            b'0;Dormant;Arcade;SYS:Three;0;3;0;0;2;\n')
            reference = dump_records(RECORD_TOOL, csv)
            lines = reference.splitlines(keepends=True)
            corrupt = (reference.replace(b'\t9\t', b'\t8\t'),
                       reference.replace(b'\t0\t0\t2\t', b'\t0\t0\t-1\t'),
                       b''.join([lines[0], lines[2], lines[1], lines[3]]))
            filename = 'library.bin'
            with patch('benchmark_rows.dump_records', return_value=reference) as decode:
                with self.assertRaisesRegex(ValueError, 'independent'):
                    stage_startup(folder, source, RECORD_TOOL, filename=filename)
                for bad in corrupt:
                    decode.return_value = bad
                    with self.assertRaisesRegex(RuntimeError, 'Encoded startup fixture, record [23]'):
                        stage_startup(folder, source, RECORD_TOOL, filename=filename, reference=reference)
                decode.return_value = reference
                expected = stage_startup(folder, source, RECORD_TOOL, filename=filename, reference=reference)
                self.assertEqual(expected, [(b'SYS:One', b'Shown')])
                (folder / 'ui-driver.log').write_text('UI_STARTUP_VERIFIED 1 rows, empty selection\n')
                (folder / 'startup-files.log').write_text('UI_STARTUP_FILES_VERIFIED present\n' * 2)
                (folder / 'startup-rows.bin').write_bytes(b'SYS:One\0Shown\0')
                for name in ('startup-before.raw', 'saved.raw'):
                    (folder / name).write_bytes(source.read_bytes())
                for name in ('starting-gameslist.raw', 'startup-before.raw', 'saved.raw'):
                    for bad in corrupt:
                        with self.subTest(name=name, bad=bad):
                            decode.side_effect = lambda tool, path: bad if path.name == name else reference
                            with self.assertRaisesRegex(RuntimeError, f'{name}, record [23]'):
                                verify_startup(folder, expected, RECORD_TOOL, filename=filename, reference=reference,
                                               staged_digest=sha256(source))
                decode.side_effect = None
                stage_startup(folder, source, RECORD_TOOL, filename=filename, reference=reference,
                              check_live_records=True)
                self.assertIn('ui-startup-records 1 >', (folder / 'run').read_text())
                options = dict(filename=filename, reference=reference, staged_digest=sha256(source),
                               check_live_records=True)
                with self.assertRaisesRegex(RuntimeError, 'did not capture the live startup records'):
                    verify_startup(folder, expected, RECORD_TOOL, **options)
                with (folder / 'ui-driver.log').open('a') as log:
                    log.write(f'{STARTUP_LIVE_MARKER}\n')
                live = folder / STARTUP_LIVE
                live.write_bytes(reference)
                self.assertEqual(verify_startup(folder, expected, RECORD_TOOL, **options)['live_records_sha256'],
                                 sha256(live))
                for bad in corrupt:
                    with self.subTest(live=bad):
                        live.write_bytes(bad)
                        with self.assertRaisesRegex(RuntimeError, r'startup-live\.records, record [23]'):
                            verify_startup(folder, expected, RECORD_TOOL, **options)

    def test_warm_candidate_mounts_only_the_byte_copy_of_an_equivalent_fixture(self):
        with tempfile.TemporaryDirectory() as directory:
            work = Path(directory)
            write_fixture(work, 1000)
            canonical = dump_records(RECORD_TOOL, work / 'gameslist.csv')
            source = work / 'encoded'
            source.write_bytes(b'\0\xffwarm input')
            tool = work / 'candidate-tool'
            filename = 'Library.bin'

            def records(executable, path):
                if executable == RECORD_TOOL:
                    return canonical
                self.assertEqual(path.read_bytes(), source.read_bytes())
                return candidate_dump

            with patch('ui_bench.dump_records', side_effect=records):
                candidate_dump = canonical.replace(b'Arcade', b'Adventure', 1)
                with self.assertRaisesRegex(ValueError, 'generated CSV reference records'):
                    stage_warm_library(work, source, tool, RECORD_TOOL, filename=filename)
                candidate_dump = canonical
                stage_warm_library(work, source, tool, RECORD_TOOL, filename=filename)
            with patch('ui_bench.smoke.disk_tool') as disk:
                install_fixture(work / 'guest.hdf', work, filename=filename)
            args = disk.call_args.args
            self.assertEqual(args[args.index('ScanBench/Library.bin') - 1], str(work / 'starting-gameslist.raw'))
            self.assertNotIn('ScanBench/gameslist.csv', args)

    def test_host_and_guest_agree_on_saved_list_filenames(self):
        reserved = (
            smoke.PACKAGE_DRAWER, smoke.HISTORICAL_PREVIEW_NAME, 'launcher', 'genres', 'UiLibrary',
            smoke.PREFERENCES_FILE, f'{smoke.PREFERENCES_FILE}.previous', f'{smoke.PREFERENCES_FILE}.pending',
            f'{smoke.PREFERENCES_FILE}.lock',
            'repos.prefs', 'repos.prefs.previous', 'repos.prefs.next', 'repos.prefs.lock',
        )
        invalid = ('', '.gameslist-save', 'X' * 31, '../other', 'SYS:other', 'other/name', 'name with spaces',
                   'name;"', 'é', 'GAMESLIST.CSV', 'Gameslist.csv')
        valid = ('gameslist.csv', 'Gameslist.v2-bin', f'{smoke.PREFERENCES_FILE}.previous.v2', 'X' * 30)

        with tempfile.TemporaryDirectory() as directory:
            probe = Path(directory) / 'saved-list-path'
            subprocess.run([
                *shlex.split(os.environ.get('CC') or 'cc'), '-std=c99', '-Wall', '-Wextra', '-Werror',
                *shlex.split(os.environ.get('CFLAGS', '')),
                '-I', str(smoke.TESTS), '-I', str(smoke.ROOT / 'tests/host/include'),
                '-x', 'c', '-', *shlex.split(os.environ.get('LDFLAGS', '')), '-o', str(probe),
            ], input=smoke.probe_identity_header().encode('ascii') + b'''#include <exec/types.h>
#include <stdio.h>
#include <string.h>
#include "saved-list-input.h"

int main(int argc, char **argv)
{
    char path[SAVED_LIST_PATH_SIZE];
    if (argc != 2 || !savedListPath(path, argv[1]))
        return 1;
    puts(path);
    return 0;
}
''', check=True)
            for filename in (*invalid, *reserved, *(name.swapcase() for name in reserved)):
                with self.subTest(filename=filename):
                    with self.assertRaisesRegex(ValueError, 'Invalid saved-list filename'):
                        saved_list_name(filename)
                    self.assertEqual(subprocess.run([probe, filename], capture_output=True).returncode, 1)
            for filename in valid:
                with self.subTest(filename=filename):
                    self.assertEqual(saved_list_name(filename), filename)
                    self.assertEqual(subprocess.check_output([probe, filename], text=True),
                                     f'SYS:ScanBench/{filename}\n')

    def test_startup_requires_native_state_and_verified_saved_files(self):
        with tempfile.TemporaryDirectory() as directory:
            work = Path(directory)
            expected_games = [(b'BENCH:Games/2/Run.slave', b'Alpha; \xe9'),
                              (b'BENCH:Games/1/Run.slave', b'Beta [4]')]
            zero_visible = b'0;Hidden;Arcade;SYS:Hidden;0;0;0;1;0;\r\n'
            visible = (b'0;"Original";Arcade;BENCH:Games/2/Run.slave;0;0;0;0;0;"Alpha; \xe9";\r\n'
                       b'4;Beta;Arcade;BENCH:Games/1/Run.slave;0;0;0;0;0;\r\n')
            for fixture, expected in ((None, []), (visible, expected_games), (zero_visible, []), (b'', [])):
                with self.subTest(fixture=fixture):
                    rows = len(expected)
                    folder = Path(tempfile.mkdtemp(dir=work))
                    kind = 'empty' if fixture is None else 'csv'
                    if fixture is not None:
                        (folder / 'gameslist.csv').write_bytes(fixture)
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
