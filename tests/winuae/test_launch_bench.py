"""Host checks for the native launch timing fixture and result gate."""

from contextlib import redirect_stderr, redirect_stdout
from io import StringIO
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import bench
import smoke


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
        self.binary = self.shared / 'GameLaunch'
        self.argv = ('--native', '--launch', 'whdload', '--time-launch',
                     '--launch-profile', str(self.profile), '--launch-image', str(self.image),
                     '--launch-binary', str(self.binary))
        self.write_profile(bench.DEFAULT_MACHINE)
        self.binary.write_bytes(app_bytes('68020'))

    def write_profile(self, machine):
        self.profile.write_text(''.join(f'{key}={value}\n' for key, value in bench.MACHINES[machine].items()) +
                                'hardfile2=rw,:@DISK@,0,0,0,512,0,,ide0_mainboard\n'
                                'uaehf0=hdf,rw,:"@DISK@",0,0,0,512,0,,ide0_mainboard\n'
                                'filesystem2=rw,CTL:GameLaunchTest:@CONTROL@,0\n'
                                'uaehf1=dir,rw,CTL:GameLaunchTest:@CONTROL@,0\n', encoding='ascii')

    def test_timed_options_preserve_the_ordinary_fixture_and_enforce_matching_cpu(self):
        ordinary = smoke.parse_options(('--native', '--launch', 'whdload'))
        self.assertEqual(ordinary.launch_rows, 2)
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
            'C:Copy GameLaunchTest:launch.prefs ENVARC:gamelaunch.prefs',
            'IF WARN', '  C:Echo FAIL >GameLaunchTest:result.txt', '  Quit 10', 'ENDIF',
            'GameLaunchTest:launch-fixture SETUP >GameLaunchTest:launch-setup.log',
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

        def wait(plan, shared, guest):
            self.stage_result(203, 5, shared)
            smoke.verify_timed_launch(shared, plan.options)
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

    def test_shutdown_failure_after_verification_cannot_qualify_a_timed_run(self):
        failure = RuntimeError('shutdown failed')
        report, error = self.run_timed_report(shutdown_failure=failure)
        self.assertIs(error, failure)
        self.assertEqual((report['outcome'], report['error'], report['cleanup_error']),
                         ('FAIL', 'shutdown failed', 'shutdown failed'))
        self.assertNotIn('qualification', report['launch_timing'])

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
