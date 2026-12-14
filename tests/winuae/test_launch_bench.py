"""Host checks for the native launch timing fixture and result gate."""

from contextlib import redirect_stderr, redirect_stdout
from io import StringIO
import json
from pathlib import Path
import shutil
import tempfile
import unittest
from unittest.mock import Mock, patch

import bench
import smoke
import ui_bench


REVISION = '9db489299b4b826183deb9ec69f00da1d54a6a81'


def app_bytes(cpu, revision=REVISION):
    return f'%s 1.0.0 (2026-11-26)\n%s {cpu}\n%s: {revision}\n\nDeveloper\n\n%s\0'.encode('ascii')


class LaunchBenchmarkTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.shared = Path(directory.name)
        self.image = self.shared / 'image.hdf'
        self.image.write_bytes(b'fixture image')
        self.profile = self.shared / 'ide.uae'
        self.binary = self.shared / smoke.PACKAGE_DRAWER
        self.argv = ('--native', '--launch', 'whdload', '--time-launch',
                     '--launch-profile', str(self.profile), '--launch-image', str(self.image),
                     '--launch-binary', str(self.binary))
        self.write_profile(bench.DEFAULT_MACHINE)
        self.binary.write_bytes(app_bytes('68020'))

    def write_profile(self, machine):
        self.profile.write_text(''.join(f'{key}={value}\n' for key, value in bench.MACHINES[machine].items()) +
                                'hardfile2=rw,:@DISK@,0,0,0,512,0,,ide0_mainboard\n'
                                'uaehf0=hdf,rw,:"@DISK@",0,0,0,512,0,,ide0_mainboard\n'
                                'filesystem2=rw,CTL:LauncherTest:@CONTROL@,0\n'
                                'uaehf1=dir,rw,CTL:LauncherTest:@CONTROL@,0\n', encoding='ascii')

    def test_timed_options_preserve_the_ordinary_fixture_and_enforce_matching_cpu(self):
        ordinary = smoke.parse_options(('--native', '--launch', 'whdload'))
        self.assertEqual(ordinary.launch_rows, 2)
        self.assertEqual(smoke.launch_preferences(False), 'save_stats_on_exit=0\n')
        plan, = smoke.plan_scenarios(ordinary)
        self.assertEqual(plan.driver, ('native-input', 'native-launch', 'whdload'))

        args = smoke.parse_options(self.argv)
        self.assertEqual(args.launch_rows, 203)
        self.assertEqual(args.launch_machine, 'a1200-68020')
        self.write_profile('a600-68000')
        argv = (*self.argv, '--launch-machine', 'a600-68000', '--launch-rows', '3000')
        with redirect_stderr(StringIO()), self.assertRaises(SystemExit):
            smoke.parse_options(argv)
        self.binary.write_bytes(app_bytes('68000'))
        plan, = smoke.plan_scenarios(smoke.parse_options(argv))
        self.assertEqual(plan.options.launch_rows, 3000)
        self.assertEqual(plan.driver, ('native-input', 'native-launch', 'whdload', 'timed'))

    def test_timed_options_require_unambiguous_embedded_revision(self):
        for data in (app_bytes('68020', ''), app_bytes('68020', 'unrecorded'),
                     app_bytes('68020') + app_bytes('68020', '0123456789ab')):
            with self.subTest(data=data), redirect_stderr(StringIO()) as stderr, self.assertRaises(SystemExit):
                self.binary.write_bytes(data)
                smoke.parse_options(self.argv)
            self.assertIn('source revision', stderr.getvalue())

    def test_timed_profile_disables_host_drive_mapping(self):
        template = self.profile.read_text() + 'win32.map_drives=true\nWin32.Map_Drives=TRUE\n'
        profile = smoke.render_launch_profile(template, 'disk', 'control', bench.DEFAULT_MACHINE)
        settings = bench.profile_settings(profile)
        self.assertEqual(settings['win32.map_drives'], ['false'])
        for key in smoke.LAUNCH_HOST_MOUNTS:
            self.assertEqual(settings[key], ['false'])

    def test_timed_profile_rejects_host_execution_hooks(self):
        template = self.profile.read_text()
        for key in ('Win32.Exec_Before', 'win32.exec_after', 'lua'):
            with self.subTest(key=key), self.assertRaisesRegex(ValueError, 'host execution'):
                smoke.render_launch_profile(f'{template}{key}=\n{key}=host-script\n',
                                            'disk', 'control', bench.DEFAULT_MACHINE)

    def test_timed_profile_disables_native_scsi_and_keeps_onboard_ide(self):
        for machine in bench.MACHINES:
            with self.subTest(machine=machine):
                self.write_profile(machine)
                template = self.profile.read_text() + 'scsi=true\nSCSI=scsi\nscsidevice_disable=false\n'
                profile = smoke.render_launch_profile(template, 'disk', 'control', machine)
                settings = bench.profile_settings(profile)
                self.assertEqual(settings['scsi'], ['false'])
                self.assertEqual(settings['cdimage0'], [',disabled'])
                self.assertEqual(settings['scsidevice_disable'], ['false'])
                self.assertEqual(settings['ide'], ['a600/a1200'])
                self.assertEqual(settings['hardfile2'], ['rw,:disk,0,0,0,512,0,,ide0_mainboard'])

    def test_timed_profile_rejects_external_media(self):
        template = self.profile.read_text()
        for key in ('floppy0', 'diskimage0', 'cdimage0', 'flash_file', 'rtc_file', 'statefile', 'uaehf1_root', 'uaehf2'):
            with self.subTest(key=key), self.assertRaises(ValueError):
                smoke.render_launch_profile(f'{template}{key}=external.img\n', 'disk', 'control', bench.DEFAULT_MACHINE)
        with self.assertRaisesRegex(ValueError, 'disposable launch disk or control directory'):
            smoke.render_launch_profile(template.replace('@CONTROL@,0', '@CONTROL@/../external,0'),
                                        'disk', 'control', bench.DEFAULT_MACHINE)

    def test_timed_setup_checks_the_preferences_copy_before_fixture_setup(self):
        with patch.object(smoke, 'build_probe', side_effect=lambda directory, name: (directory / name).touch()):
            setup = smoke.stage_launch(self.shared, 'whdload', True, total=203, timed=True)
        self.assertEqual(setup.splitlines()[:6], [
            f'C:Copy LauncherTest:launch.prefs ENVARC:{smoke.PREFERENCES_FILE}',
            'IF WARN', '  C:Echo FAIL >LauncherTest:result.txt', '  Quit 10', 'ENDIF',
            'LauncherTest:launch-fixture SETUP >LauncherTest:launch-setup.log',
        ])

    def stage_result(self, rows, plays, shared=None):
        shared = shared if shared is not None else self.shared
        (shared / 'launch-before.csv').write_bytes(smoke.launch_csv('whdload', total=rows))
        (shared / 'launch-dispatch.csv').write_bytes(smoke.launch_csv('whdload', played=plays == 5, total=rows))
        (shared / 'launch-after.csv').write_bytes(smoke.launch_csv('whdload', played=True, total=rows))
        (shared / 'launch.log').write_text(f'{smoke.LAUNCH_DRAWER}\nSpace Game.slave\n1\n10\nData Folder\n{plays}\n')
        (shared / 'probe.log').write_text('LAUNCH_CLOCK 1000 1 4294967290 2 4\n')
        inputs = shared / 'launch-inputs.json'
        if not inputs.exists():
            inputs.write_text(json.dumps({'image_sha256': bench.sha256(self.image)}))
        return shared / 'launch-timing.json'

    def test_each_save_mode_checks_dispatch_and_after_close_with_clock_rollover(self):
        for rows in smoke.LAUNCH_BENCH_ROWS:
            self.assertEqual(len(smoke.launch_rows('whdload', total=rows)), rows)
            self.assertEqual(smoke.launch_rows('whdload', total=rows)[:2], smoke.launch_rows('whdload'))
            for mode, plays in (((), 5), (('--save-stats-on-exit',), 4)):
                with self.subTest(rows=rows, mode=mode), redirect_stdout(StringIO()):
                    args = smoke.parse_options((*self.argv, '--launch-rows', str(rows), *mode))
                    timing = self.stage_result(rows, plays)
                    smoke.verify_timed_launch(self.shared, args)
                    result = json.loads(timing.read_text())
                    self.assertEqual((result['ticks'], result['milliseconds']), (10, 10.0))
                    self.assertEqual(result['dispatch_sha256'], result['before_sha256' if mode else 'after_sha256'])

    def test_an_early_last_played_write_invalidates_a_deferred_sample_even_with_the_original_count(self):
        args = smoke.parse_options((*self.argv, '--save-stats-on-exit'))
        timing = self.stage_result(203, 4)
        dispatch = self.shared / 'launch-dispatch.csv'
        dispatch.write_bytes(dispatch.read_bytes().replace(b';1;4;0;0;0;', b';1;4;1;0;0;', 1))
        with self.assertRaisesRegex(RuntimeError, 'dispatch IDE library'):
            smoke.verify_timed_launch(self.shared, args)
        self.assertFalse(timing.exists())

    def test_real_library_rejects_changed_bytes_before_dispatch_or_after_exit(self):
        record_tool = smoke.build_csv_record_tool(self.shared / 'library-records')
        records = [[str(i % 2), f'Game {i}', 'Arcade', f'BENCH:Games/{i}/Run.slave',
                    '1', '7', '1', '0', '0', f'Custom Game {i} é', '1993', '2', 'AGA']
                   for i in range(smoke.REAL_LAUNCH_ROWS)]
        source = self.shared / 'real.csv'
        original = smoke.encode_launch_rows(records)
        source.write_bytes(original)
        for cpu, machine in (('68000', 'a600-68000'), ('68020', 'a1200-68020')):
            self.write_profile(machine)
            self.binary.write_bytes(app_bytes(cpu))
            for deferred in (False, True):
                with self.subTest(cpu=cpu, deferred=deferred), tempfile.TemporaryDirectory() as directory, \
                     redirect_stdout(StringIO()), patch.object(smoke, 'build_probe',
                                                                side_effect=lambda path, name: (path / name).touch()):
                    shared = Path(directory)
                    flags = ('--save-stats-on-exit',) if deferred else ()
                    argv = (*self.argv, '--launch-library', str(source), '--launch-machine', machine, *flags)
                    args = smoke.parse_options(argv)
                    plan, = smoke.plan_scenarios(args)
                    self.assertEqual(plan.driver, ('native-input', 'native-launch-real', 'whdload', 'timed'))
                    self.assertEqual(args.launch_rows, 204)
                    smoke.stage_launch(shared, 'whdload', deferred, total=args.launch_rows, timed=True, library=source)
                    before = (shared / 'gameslist.csv').read_bytes()
                    self.assertEqual(before.partition(b'\n')[2], original)
                    self.assertEqual(smoke.saved_rows(shared / 'gameslist.csv')[1:], records)
                    after = before.replace(b';1;4;0;0;0;', b';1;5;1;0;0;', 1)
                    self.stage_result(args.launch_rows, 4 if deferred else 5, shared)
                    dispatch = before if deferred else after
                    snapshots = {'before': before, 'dispatch': dispatch, 'after': after}
                    for name, expected in snapshots.items():
                        (shared / f'launch-{name}.csv').write_bytes(expected)
                    smoke.verify_timed_launch(shared, args)
                    timing = shared / 'launch-timing.json'
                    self.assertEqual(json.loads(timing.read_bytes())['rows'], 204)
                    for name, expected in snapshots.items():
                        snapshot = shared / f'launch-{name}.csv'
                        snapshot.write_bytes(expected.replace(b'1993', b'1994', 1))
                        timing.unlink(missing_ok=True)
                        with self.assertRaisesRegex(RuntimeError, 'library|CSV bytes'):
                            smoke.verify_timed_launch(shared, args)
                        self.assertFalse(timing.exists())
                        snapshot.write_bytes(expected)

                    startup = shared / 'startup'
                    startup.mkdir()
                    expected = ui_bench.stage_startup(startup, None, record_tool,
                                                      launch_library=source, save_on_exit=deferred)
                    self.assertEqual(expected[0], (f'{smoke.LAUNCH_DRAWER}/Space Game.slave'.encode(),
                                                   smoke.REAL_LAUNCH_TITLE.encode()))
                    self.assertEqual((startup / 'gameslist.csv').read_bytes(), before)
                    flags = (f'save_stats_on_exit={int(deferred)}\nfilter_use_enter=0\n'
                             'hide_side_panel=0\nstart_with_favorites=0\n').encode('ascii')
                    self.assertEqual((startup / 'launch.prefs').read_bytes(), flags)
                    self.assertEqual((shared / 'launch.prefs').read_bytes(), flags)
                    self.assertEqual(smoke.real_launch_workload(startup), smoke.real_launch_workload(shared))
        unsafe = original.replace(b'Custom Game 0 \xe9', smoke.REAL_LAUNCH_TITLE.encode(), 1)
        with self.assertRaisesRegex(ValueError, 'sorts before or ties'):
            smoke.real_launch_csv(unsafe)
        self.assertEqual(source.read_bytes(), original)

    def test_matching_startup_requires_each_interaction_and_persisted_bytes(self):
        record_tool = smoke.build_csv_record_tool(self.shared / 'library-records')
        source = self.shared / 'real.csv'
        rows = [[str(i % 2), f'Game {i}', 'Arcade', f'BENCH:Games/{i}/Run.slave',
                 '0', '0', '0', '0', '0', '', '1993', '2', 'AGA'] for i in range(smoke.REAL_LAUNCH_ROWS)]
        rows[1][1], rows[2][9] = 'Star Pilot', 'Ice Station'
        source.write_bytes(smoke.encode_launch_rows(rows))
        expected = ui_bench.stage_startup(self.shared, None, record_tool, launch_library=source, save_on_exit=True)
        self.assertIn('native-input ui-startup-launch 204', (self.shared / 'run').read_text())
        dispatch, = expected[:1]
        search = [dispatch, (b'BENCH:Games/2/Run.slave', b'Ice Station'),
                  (b'BENCH:Games/1/Run.slave', b'Star Pilot [1]')]

        def capture(rows):
            return b''.join(path + b'\0' + title + b'\0' for path, title in rows)

        prefs = (self.shared / 'launch.prefs').read_bytes()
        startup_log = b'UI_STARTUP_VERIFIED 204 rows, empty selection\n'
        contents = {
            'saved.csv': (self.shared / 'gameslist.csv').read_bytes(),
            'startup-prefs-before': prefs,
            'startup-prefs-after': prefs,
            'ui-driver.log': startup_log + (f'{ui_bench.RENDERED_GAME_PREVIEW_MARKER}\n'
                                            f'{ui_bench.LAUNCH_UI_MARKER}\n').encode('ascii'),
            'startup-files.log': b'UI_STARTUP_FILES_VERIFIED launch-csv\n' * 2,
            'startup-rows.bin': capture(expected),
            'launch-ui-favourites.bin': capture([dispatch]),
            'launch-ui-search.bin': capture(search),
            'launch-ui-restored.bin': capture(expected),
            'launch-ui-selection.path': dispatch[0],
        }
        for filename, data in contents.items():
            (self.shared / filename).write_bytes(data)
        evidence = ui_bench.verify_startup(self.shared, expected, record_tool)['ui_correctness']
        self.assertEqual(evidence['favourites']['rows'], 1)
        self.assertEqual(evidence['quick_search']['rows'], 3)
        self.assertEqual(evidence['quick_search']['query'], 'sta')
        self.assertEqual(evidence['restored']['capture_sha256'], evidence['startup']['capture_sha256'])
        self.assertEqual(evidence['selection']['path'], dispatch[0].decode('ascii'))
        self.assertTrue(evidence['selection']['rendered'])
        self.assertEqual(evidence['persisted']['csv_sha256'], bench.sha256(self.shared / 'gameslist.csv'))
        for filename, corrupted, error in (
            ('ui-driver.log', startup_log, 'verify the real launch library interactions'),
            ('ui-driver.log', startup_log + ui_bench.LAUNCH_UI_MARKER.encode('ascii') + b'\n',
             'rendered game preview'),
            ('launch-ui-favourites.bin', capture([search[1]]), r'launch-ui-favourites\.bin row 1'),
            ('launch-ui-search.bin', capture([search[0], search[2], search[1]]), r'launch-ui-search\.bin row 2'),
            ('launch-ui-restored.bin', capture(expected[::-1]), r'launch-ui-restored\.bin row 1'),
            ('launch-ui-selection.path', search[1][0], 'dispatch path with a rendered game preview'),
            ('saved.csv', contents['saved.csv'][:-1], 'changed the saved game list'),
            ('startup-prefs-before', b'wrong', 'preferences did not match before'),
            ('startup-prefs-after', b'wrong', 'preferences did not match after'),
        ):
            with self.subTest(filename=filename):
                path = self.shared / filename
                path.write_bytes(corrupted)
                with self.assertRaisesRegex(RuntimeError, error):
                    ui_bench.verify_startup(self.shared, expected, record_tool)
                path.write_bytes(contents[filename])

    def test_encoded_real_launch_pairs_with_verified_ui_and_checks_both_save_modes(self):
        record_tool = smoke.build_csv_record_tool(self.shared / 'library-records')
        source = self.shared / 'real.csv'
        rows = [[0, f'Game {i}', 'Arcade', f'BENCH:Games/{i}/Run.slave',
                 0, 0, 0, 0, 0, '', 1993, 2, 'AGA'] for i in range(smoke.REAL_LAUNCH_ROWS)]
        rows[0][9] = 'Star Pilot'
        source.write_bytes(smoke.encode_launch_rows(rows))
        control = self.shared / 'control.csv'
        control.write_bytes(smoke.real_launch_csv(source.read_bytes()))
        reference = smoke.dump_records(record_tool, control)
        played = reference.replace(b'\t4\t0\t0\t0\t', b'\t5\t1\t0\t0\t', 1)
        wrong_flag = reference.replace(b'\t4\t0\t0\t0\t', b'\t4\t1\t0\t0\t', 1)
        self.assertNotEqual(played, reference)
        fixture = self.shared / 'encoded'
        before_bytes, after_bytes = b'\0\xffstart', b'\0\xffupdated'
        fixture.write_bytes(before_bytes)
        filename = 'Library.bin'

        def capture(rows):
            return b''.join(path + b'\0' + title + b'\0' for path, title in rows)

        for deferred in (False, True):
            with self.subTest(deferred=deferred), tempfile.TemporaryDirectory(dir=self.shared) as directory:
                work = Path(directory)
                ui_run = work / 'ui-run'
                startup = ui_run / 'control'
                startup.mkdir(parents=True)
                report_path = ui_run / 'report.json'
                flags = ('--save-stats-on-exit',) if deferred else ()
                argv = (*self.argv, '--launch-library', str(source), '--storage', filename, str(record_tool),
                        '--storage-fixture', str(fixture), *flags)
                with redirect_stderr(StringIO()), self.assertRaises(SystemExit):
                    smoke.parse_options(argv)
                report_path.touch()
                args = smoke.parse_options((*argv, '--launch-ui-report', str(report_path)))
                with patch('benchmark_rows.dump_records', return_value=reference):
                    expected = ui_bench.stage_startup(startup, fixture, record_tool, filename=filename,
                                                      launch_library=source, save_on_exit=deferred,
                                                      csv_tool=record_tool)
                    self.assertIn('ui-startup-files launch-present Library.bin', (startup / 'run').read_text())
                    self.assertIn('native-input ui-startup-launch 204', (startup / 'run').read_text())
                    self.assertIn('Copy SYS:ScanBench/Library.bin LauncherTest:startup-before.raw',
                                  (startup / 'run').read_text())
                    prefs = (startup / 'launch.prefs').read_bytes()
                    for name, data in {
                        smoke.PACKAGE_DRAWER: self.binary.read_bytes(), 'result.txt': b'PASS\n', 'app-rc.txt': b'0\n',
                        'saved.raw': before_bytes, 'startup-before.raw': before_bytes,
                        'startup-prefs-before': prefs, 'startup-prefs-after': prefs,
                        'ui-driver.log': (f'UI_STARTUP_VERIFIED 204 rows, empty selection\n'
                                          f'{ui_bench.RENDERED_GAME_PREVIEW_MARKER}\n'
                                          f'{ui_bench.LAUNCH_UI_MARKER}\n').encode('ascii'),
                        'startup-files.log': b'UI_STARTUP_FILES_VERIFIED launch-present\n' * 2,
                        'startup-rows.bin': capture(expected), 'launch-ui-favourites.bin': capture(expected[:1]),
                        'launch-ui-search.bin': capture([expected[0], (b'BENCH:Games/0/Run.slave', b'Star Pilot')]),
                        'launch-ui-restored.bin': capture(expected), 'launch-ui-selection.path': expected[0][0],
                    }.items():
                        (startup / name).write_bytes(data)
                    details = ui_bench.verify_startup(startup, expected, record_tool, filename=filename,
                                                      reference=reference, staged_digest=bench.sha256(fixture))
                app = smoke.launch_binary_record(self.binary, args.launch_machine)
                artifacts = ui_bench.launch_ui_artifact_digests(startup)
                report = dict(details, app_revision=app['revision'], binary_sha256=app['sha256'],
                              binary_cpu=app['cpu'], machine={'name': args.launch_machine}, rows=len(expected),
                              launch_workload=smoke.real_launch_workload(startup), save_stats_on_exit=deferred,
                              source_profile_sha256=bench.sha256(self.profile), image_sha256=bench.sha256(self.image),
                              emulator_sha256='a' * 64, saved_list_filename=filename,
                              record_tool_sha256=bench.sha256(record_tool), ui_artifact_sha256=artifacts,
                              fixture_sha256={name: artifacts[name] for name in (
                                  *smoke.LAUNCH_BENCH_ASSETS, ui_bench.STARTUP_PREFS, ui_bench.STARTUP_REFERENCE,
                                  'starting-gameslist.raw')})
                report_path.write_text(json.dumps(report))

                shared = work / 'control'
                shared.mkdir()
                # Reuse the real host CSV tool for the independent launch reference.
                with patch.object(smoke, 'smoke_record_tool', return_value=record_tool), \
                     patch('benchmark_rows.dump_records', return_value=reference), \
                     patch.object(smoke, 'build_probe', side_effect=lambda path, name: (path / name).touch()):
                    plan, = smoke.plan_scenarios(args)
                    smoke.stage_test(shared, plan)
                self.assertIn('LaunchBench/Library.bin LauncherTest:launch-before.raw', (shared / 'run').read_text())
                self.assertIn('LaunchBench/Library.bin LauncherTest:launch-after.raw',
                              (shared / 'run-native-app').read_text())
                self.assertEqual((shared / smoke.LAUNCH_LIBRARY_NAME).read_bytes(), b'Library.bin\n')
                self.assertEqual((shared / smoke.REAL_LAUNCH_PREVIEW).read_bytes(),
                                 (startup / ui_bench.LAUNCH_GAME_PREVIEW).read_bytes())
                self.assertIn('hide_screenshots=0\n', (shared / 'launch.prefs').read_text())
                with patch.object(bench, 'emulator_hash', return_value='a' * 64), \
                     patch.object(smoke, 'windows_path', side_effect=str), patch.object(bench, 'install_startup'), \
                     patch.object(smoke, 'install_launch_fixture'), patch.object(smoke, 'disk_tool') as disk_tool:
                    def reject_at_setup(change, failure, message):
                        report_path.write_text(json.dumps(change))
                        with tempfile.TemporaryDirectory(dir=work) as attempt:
                            rejected = Path(attempt) / 'shared'
                            shutil.copytree(shared, rejected)
                            with self.assertRaisesRegex(failure, message):
                                smoke.prepare_launch_image(args, Path(attempt), rejected, Path(attempt) / 'guest.hdf')
                            self.assertFalse((Path(attempt) / 'guest.hdf').exists())
                        disk_tool.assert_not_called()

                    empty = {**report['ui_correctness'], **dict.fromkeys(
                        ('startup', 'favourites', 'quick_search', 'restored', 'selection'), {})}
                    reject_at_setup({**report, 'ui_correctness': empty}, ValueError, 'report observations')
                    wrong_query = {**report['ui_correctness']['quick_search'], 'query': 'other'}
                    reject_at_setup({**report, 'ui_correctness': {**report['ui_correctness'],
                                                                 'quick_search': wrong_query}},
                                    ValueError, 'report observations')
                    for name, data, failure, message in (
                        ('startup-rows.bin', capture(expected).replace(b'Fixture', b'Fiction', 1),
                         RuntimeError, 'startup-rows.bin row 1'),
                        ('launch-ui-favourites.bin', b'', RuntimeError, 'Incomplete launch-ui-favourites'),
                        ('launch-ui-selection.path', b'BENCH:Other/Run.slave', RuntimeError, 'dispatch path'),
                        ('ui-driver.log', b'UI_STARTUP_VERIFIED 204 rows, empty selection\n'
                         + ui_bench.LAUNCH_UI_MARKER.encode() + b'\n', RuntimeError, 'rendered game preview'),
                        ('startup-files.log', b'UI_STARTUP_FILES_VERIFIED launch-present\n',
                         RuntimeError, 'startup files'),
                        ('app-rc.txt', b'10\n', RuntimeError, 'app-rc.txt'),
                        *((asset, b'wrong asset', ValueError, asset) for asset in smoke.LAUNCH_BENCH_ASSETS),
                        (ui_bench.LAUNCH_GAME_PREVIEW, smoke.solid_ilbm(8, 8), ValueError, r'preview\.iff bytes'),
                    ):
                        with self.subTest(artifact=name):
                            path = startup / name
                            original = path.read_bytes()
                            path.write_bytes(data)
                            hashes = {**artifacts, name: bench.sha256(path)}
                            try:
                                reject_at_setup({**report, 'ui_artifact_sha256': hashes,
                                                 'fixture_sha256': {**report['fixture_sha256'], name: hashes[name]}},
                                                failure, message)
                            finally:
                                path.write_bytes(original)
                    report_path.write_text(json.dumps(report))
                    smoke.prepare_launch_image(args, work, shared, work / 'guest.hdf')
                written = disk_tool.call_args.args
                self.assertIn('LaunchBench/Library.bin', written)
                self.assertNotIn('LaunchBench/gameslist.csv', written)
                input_path = shared / 'launch-inputs.json'
                inputs = smoke.read_launch_inputs(input_path, args)
                retained = shared / smoke.PAIRED_LAUNCH_UI
                retained_control = shared / smoke.PAIRED_LAUNCH_CONTROL
                self.assertEqual(inputs['paired_ui_artifacts_sha256'], artifacts)
                for key in ('binary_sha256', 'source_profile_sha256', 'record_tool_sha256',
                            'saved_list_filename', 'records_sha256', 'startup_before_sha256', 'save_stats_on_exit'):
                    with self.subTest(pair_field=key):
                        retained.write_text(json.dumps({**report, key: 'different'}))
                        with self.assertRaisesRegex(ValueError, key):
                            smoke.verify_paired_launch_ui(retained, retained_control, shared, inputs, args)
                retained.write_bytes(report_path.read_bytes())
                (startup / 'launch-ui-selection.path').write_bytes(b'changed after pairing')
                self.assertEqual(smoke.read_launch_inputs(input_path, args), inputs)
                selection_path = retained_control / 'launch-ui-selection.path'
                selection_path.write_bytes(b'changed retained selection')
                with self.assertRaisesRegex(RuntimeError, 'dispatch path'):
                    smoke.verify_timed_launch(shared, args)
                metadata = {}
                smoke.collect_launch_metadata(args, shared, metadata)
                self.assertIn('dispatch path', metadata['launch_metadata_errors']['inputs'])
                self.assertFalse((shared / 'launch-timing.json').exists())
                selection_path.write_bytes(expected[0][0])

                before, dispatch, after = (shared / f'launch-{stage}.raw' for stage in ('before', 'dispatch', 'after'))
                before.write_bytes(before_bytes)
                dispatch.write_bytes(before_bytes if deferred else after_bytes)
                after.write_bytes(after_bytes)
                for stage in ('before', 'after'):
                    (shared / f'launch-prefs-{stage}').write_bytes(prefs)
                (shared / 'launch.log').write_text(f'{smoke.LAUNCH_DRAWER}\nSpace Game.slave\n1\n10\nData Folder\n')
                (shared / 'probe.log').write_text('LAUNCH_CLOCK 1000 1 4294967290 2 4\n')
                dumps = {before_bytes: reference, after_bytes: played, b'inconsistent bytes': played}
                with patch('benchmark_rows.dump_records', side_effect=lambda tool, path: dumps[path.read_bytes()]), \
                     redirect_stdout(StringIO()):
                    smoke.verify_timed_launch(shared, args)
                    timing = smoke.read_launch_timing(shared / 'launch-timing.json', args)
                    self.assertEqual(timing['ticks'], 10)
                    peer = 'before' if deferred else 'after'
                    self.assertEqual(timing['dispatch_sha256'], timing[f'{peer}_sha256'])
                    self.assertEqual(timing['dispatch_records_sha256'], timing[f'{peer}_records_sha256'])
                    if deferred:
                        with patch('benchmark_rows.dump_records',
                                   side_effect=lambda tool, path: wrong_flag if path == dispatch else reference):
                            with self.assertRaisesRegex(RuntimeError, 'launch-dispatch.raw, record 1'):
                                smoke.verify_timed_launch(shared, args)
                    else:
                        dispatch.write_bytes(b'inconsistent bytes')
                        with self.assertRaisesRegex(RuntimeError, 'dispatch bytes'):
                            smoke.verify_timed_launch(shared, args)

    def test_a_corrupt_artifact_prevents_timing_publication(self):
        args = smoke.parse_options(self.argv)
        for file, bad in (('launch-before.csv', b'wrong initial rows'),
                          ('launch-dispatch.csv', smoke.launch_csv('whdload', total=203)),
                          ('launch-after.csv', smoke.launch_csv('whdload', played=True, total=203)[:-1]),
                          ('launch.log', b'wrong arguments or count'),
                          ('probe.log', b'LAUNCH_CLOCK 1000 2 4 1 4294967290\n'),
                          ('probe.log', b'LAUNCH_CLOCK 1000 1 0 1 4\nLAUNCH_CLOCK 1000 1 5 1 8\n')):
            with self.subTest(file=file), redirect_stdout(StringIO()):
                timing = self.stage_result(203, 5)
                (self.shared / file).write_bytes(bad)
                with self.assertRaises(RuntimeError):
                    smoke.verify_timed_launch(self.shared, args)
                self.assertFalse(timing.exists())

    def test_encoded_timed_launch_checks_failures_before_driver_completion(self):
        args = smoke.parse_options(self.argv)
        args.storage = ('Library.bin', self.binary)
        plan, = smoke.plan_scenarios(args)
        guest = Mock()
        guest.wait.side_effect = lambda ready, *_args, **_kwargs: ready()
        app_status = self.shared / 'app-result.txt'
        app_status.write_text('FAIL\n')
        self.assertEqual(smoke.wait_for_guest(plan, self.shared, guest), 'APP-FAIL')
        app_status.write_text('PASS\n')
        self.assertIsNone(smoke.wait_for_guest(plan, self.shared, guest))
        (self.shared / 'result.txt').write_text('PASS\n')
        self.assertEqual(smoke.wait_for_guest(plan, self.shared, guest), 'PASS')
        (self.shared / 'launch-dispatch-error.txt').write_text('Could not read dispatch configuration\n')
        with self.assertRaisesRegex(RuntimeError, 'Could not read dispatch configuration'):
            smoke.wait_for_guest(plan, self.shared, guest)

    def run_timed_report(self, *, damaged_record=None, damage=None, staging_failure=None, shutdown_failure=None,
                         changed_binary=None):
        plan, = smoke.plan_scenarios(smoke.parse_options(self.argv))
        if changed_binary is not None:
            self.binary.write_bytes(changed_binary)

        def prepare(plan, work, shared):
            smoke.stage_build(work / 'build', shared, plan)
            for name in set(smoke.LAUNCH_BENCH_FILES) - set(smoke.LAUNCH_BENCH_ASSETS):
                (shared / name).touch()
            config = smoke.prepare_launch_image(plan.options, work, shared, work / 'test.hdf')
            if staging_failure:
                (shared / 'launch-timing.json').write_bytes(b'{')
                raise staging_failure
            return config

        def wait(_plan, shared, _guest):
            self.stage_result(203, 5, shared)
            return 'PASS'

        verify_guest_result = smoke.verify_guest_result

        def verify(plan, shared, result):
            verify_guest_result(plan, shared, result)
            if damaged_record:
                path = shared / f'launch-{damaged_record}.json'
                if damage is None:
                    path.unlink()
                else:
                    path.write_bytes(damage)

        with tempfile.TemporaryDirectory(dir=self.shared) as base, redirect_stdout(StringIO()) as stdout, \
             redirect_stderr(StringIO()), patch.object(smoke, 'BASE', Path(base)), \
             patch.object(smoke, 'checkout_state', return_value=('runner-checkout', True)), \
             patch.object(smoke, 'prepare_guest', side_effect=prepare), \
             patch.object(smoke, 'windows_path', side_effect=lambda path: str(path)), \
             patch.object(bench, 'emulator_hash', return_value='0' * 64), \
             patch.object(bench, 'install_startup'), patch.object(smoke, 'disk_tool'), \
             patch.object(smoke, 'install_launch_fixture'), \
             patch.object(smoke, 'launch_guest', return_value='identity') as launch, \
             patch.object(smoke, 'wait_for_guest', side_effect=wait), \
             patch.object(smoke, 'verify_guest_result', side_effect=verify), \
             patch.object(smoke, 'stop_guest', side_effect=shutdown_failure):
            error = None
            try:
                smoke.run_guest(plan)
            except Exception as exc:
                error = exc
            work, = Path(base).glob('run-*')
            report = json.loads((work / 'result.json').read_text())
            record, = [line.removeprefix('RUN_RESULT ') for line in stdout.getvalue().splitlines()
                       if line.startswith('RUN_RESULT ')]
            self.assertEqual(json.loads(record), report)
            if staging_failure is not None or (changed_binary is not None and error is not None):
                launch.assert_not_called()
            return report, error

    def test_successful_timed_result_keeps_native_frontend_and_measured_revision(self):
        report, error = self.run_timed_report()
        self.assertIsNone(error)
        self.assertEqual(report['outcome'], 'PASS')
        self.assertEqual(report['launch_timing']['qualification'], 'local-fixture')
        self.assertEqual(report['frontend'], 'native')
        self.assertEqual(report['build_origin'], 'external-binary')
        self.assertEqual(report['app_revision'], REVISION)
        self.assertEqual(report['checkout_revision'], 'runner-checkout')
        self.assertEqual(report['binary_sha256'], bench.sha256(self.binary))
        self.assertEqual(report['launch_inputs']['binary']['cpu'], '68020')

    def test_timed_failure_preserves_original_exception_and_valid_inputs(self):
        failure = RuntimeError('staging failed')
        report, error = self.run_timed_report(staging_failure=failure)
        self.assertIs(error, failure)
        self.assertEqual((report['outcome'], report['error']), ('FAIL', 'staging failed'))
        self.assertIn('launch_inputs', report)
        self.assertNotIn('launch_timing', report)
        self.assertIn('timing', report['launch_metadata_errors'])

    def test_timed_pass_requires_both_complete_metadata_records(self):
        for damaged, damage in (('timing', b'{'), ('inputs', b'{}'), ('inputs', b'\xff'), ('timing', b'[]'),
                                ('timing', None)):
            with self.subTest(record=damaged, damage=damage):
                report, error = self.run_timed_report(damaged_record=damaged, damage=damage)
                self.assertIsInstance(error, RuntimeError)
                self.assertEqual(report['outcome'], 'FAIL')
                self.assertIn(damaged, report['launch_metadata_errors'])
                if damaged == 'inputs':
                    self.assertNotIn('qualification', report['launch_timing'])
                else:
                    self.assertIn('launch_inputs', report)

    def test_shutdown_failure_prevents_verification_and_qualification(self):
        failure = RuntimeError('shutdown failed')
        report, error = self.run_timed_report(shutdown_failure=failure)
        self.assertIs(error, failure)
        self.assertEqual((report['outcome'], report['error'], report['cleanup_error']),
                         ('FAIL', 'shutdown failed', 'shutdown failed'))
        self.assertNotIn('launch_timing', report)

    def test_wrong_cpu_in_staged_bytes_fails_before_guest_start(self):
        report, error = self.run_timed_report(changed_binary=app_bytes('68000'))
        self.assertIsInstance(error, ValueError)
        self.assertIn('68020', report['error'])
        self.assertEqual(report['outcome'], 'FAIL')
        self.assertIsNone(report['app_revision'])

    def test_report_uses_the_revision_of_the_staged_bytes(self):
        revision = '0123456789ab-dirty'
        report, error = self.run_timed_report(changed_binary=app_bytes('68020', revision))
        self.assertIsNone(error)
        self.assertEqual(report['app_revision'], revision)
        self.assertEqual(report['binary_sha256'], bench.sha256(self.binary))

    def test_interrupted_atomic_replace_preserves_the_previous_record(self):
        path = self.shared / 'launch-timing.json'
        smoke.write_json_record(path, {'ticks': 10})
        with patch.object(Path, 'replace', side_effect=OSError('replace interrupted')), \
             self.assertRaisesRegex(OSError, 'replace interrupted'):
            smoke.write_json_record(path, {'ticks': 11})
        self.assertEqual(json.loads(path.read_text()), {'ticks': 10})
        self.assertEqual(list(self.shared.glob('.launch-timing.json.*')), [])
