from contextlib import ExitStack, redirect_stderr
import io
import signal
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import bench
import smoke
from bench import completed_samples, read_phases, render_profile, scan_marker, scan_preferences, verify_csv


PROFILE = (
    'use_gui=no\r\nntsc=false\r\ncpu_speed=real\r\ncpu_model=68020\r\ncpu_multiplier=4\r\n'
    'cachesize=0\r\ncycle_exact=true\r\ncpu_cycle_exact=true\r\ncpu_memory_cycle_exact=true\r\n'
    'hardfile2=rw,:@DISK@,0,0,0,512,0,,ide0_mainboard\r\n'
    'uaehf0=hdf,rw,:"@DISK@",0,0,0,512,0,,ide0_mainboard\r\n'
    'filesystem2=rw,CTL:GameLaunchTest:@CONTROL@,0\r\n'
    'uaehf1=dir,rw,CTL:GameLaunchTest:@CONTROL@,0\r\n'
)


class BenchmarkBootTests(unittest.TestCase):
    def setUp(self):
        stack = ExitStack()
        self.addCleanup(stack.close)
        self.work = Path(stack.enter_context(tempfile.TemporaryDirectory()))
        self.disk = self.work / 'guest.hdf'
        self.disk.touch()
        self.shared = self.work / 'control'
        self.shared.mkdir()
        stack.enter_context(mock.patch.object(smoke, 'windows_path', return_value=r'C:\scratch'))
        stack.enter_context(mock.patch.object(smoke, 'launch_guest', return_value='identity'))
        self.probe = stack.enter_context(mock.patch.object(smoke, 'powershell', return_value=''))
        self.stop = stack.enter_context(mock.patch.object(smoke, 'stop_guest'))

    def boot(self, expect_app=False):
        bench.boot_guest(PROFILE, self.disk, self.shared, self.work / 'bench.uae', 5, expect_app)

    def test_early_exit_uses_owned_identity_and_quarter_second_marker_polls(self):
        (self.shared / 'result.txt').write_text('PASS\n', encoding='ascii')
        self.probe.side_effect = ['RUNNING', '']
        with mock.patch.object(smoke, 'time') as clock:
            clock.monotonic.side_effect = [0, 0, 0.25, 0.50, 0.75, 1.0]
            with self.assertRaisesRegex(RuntimeError, 'WinUAE exited before the guest benchmark completed'):
                self.boot(expect_app=True)
            self.assertEqual(clock.sleep.call_args_list, [mock.call(0.25)] * 4)
        self.assertEqual(self.probe.call_args_list, [mock.call('identity { "RUNNING" }; exit 0')] * 2)
        self.stop.assert_called_once_with('identity')
        self.assertTrue(self.disk.exists())

    def test_app_status_failure_remains_primary_if_stop_fails(self):
        (self.shared / 'result.txt').write_text('PASS\n', encoding='ascii')
        (self.shared / 'app-rc.txt').write_text('10\n', encoding='ascii')
        self.stop.side_effect = RuntimeError('stop failed')
        stderr = io.StringIO()
        with redirect_stderr(stderr), self.assertRaisesRegex(RuntimeError, 'Launcher exited with status 10'):
            self.boot(expect_app=True)
        self.probe.assert_not_called()
        self.stop.assert_called_once_with('identity')
        self.assertIn('stop failed', stderr.getvalue())
        self.assertTrue(self.disk.exists())

    def test_sigterm_stops_the_timed_guest_and_restores_the_handler(self):
        def unexpected_sigterm(_signum, _frame):
            self.fail('The timed guest did not handle SIGTERM')

        previous = signal.signal(signal.SIGTERM, unexpected_sigterm)
        self.addCleanup(signal.signal, signal.SIGTERM, previous)
        self.probe.side_effect = lambda _command: signal.raise_signal(signal.SIGTERM)
        with self.assertRaises(SystemExit) as interrupted:
            self.boot()
        self.assertEqual(interrupted.exception.code, 128 + signal.SIGTERM)
        self.stop.assert_called_once_with('identity')
        self.assertIs(signal.getsignal(signal.SIGTERM), unexpected_sigterm)
        self.assertTrue(self.disk.exists())

    def boot_disposable(self, status, keep=False):
        (self.shared / 'result.txt').write_text(status + '\n', encoding='ascii')
        self.disk.touch()
        with bench.disposable_disk(self.disk, keep) as guest:
            bench.boot_guest(PROFILE, self.disk, self.shared, self.work / 'bench.uae', 5, guest=guest)

    def test_disposable_disk_is_removed_once_winuae_is_confirmed_absent(self):
        self.boot_disposable('PASS')
        self.assertFalse(self.disk.exists())
        with self.assertRaisesRegex(RuntimeError, 'Guest benchmark failed'):
            self.boot_disposable('FAIL')
        self.assertFalse(self.disk.exists())
        self.assertEqual(self.stop.call_count, 2)
        self.disk.touch()
        with self.assertRaisesRegex(OSError, 'staging failed'), bench.disposable_disk(self.disk):
            raise OSError('staging failed')
        self.assertFalse(self.disk.exists())
        self.assertTrue(self.shared.is_dir())

    def test_keep_artifacts_retains_the_disk_after_a_confirmed_exit(self):
        self.boot_disposable('PASS', keep=True)
        self.stop.assert_called_once_with('identity')
        self.assertTrue(self.disk.exists())

    def test_disk_is_retained_while_winuae_could_still_own_it(self):
        stderr = io.StringIO()
        self.stop.side_effect = RuntimeError('stop failed')
        with redirect_stderr(stderr), self.assertRaisesRegex(RuntimeError, 'Guest benchmark failed'):
            self.boot_disposable('FAIL')
        self.assertTrue(self.disk.exists())
        self.stop.side_effect = None
        with mock.patch.object(smoke, 'launch_guest', side_effect=RuntimeError('no identity')), \
                redirect_stderr(stderr), self.assertRaisesRegex(RuntimeError, 'no identity'):
            self.boot_disposable('PASS')
        self.assertTrue(self.disk.exists())
        self.assertEqual(stderr.getvalue().count('shutdown could not be confirmed'), 2)


class BenchmarkTests(unittest.TestCase):
    def test_metadata_flag_changes_only_the_metadata_preference(self):
        preferences = scan_preferences(False)
        self.assertIn('use_metadata_title=0\n', preferences)
        self.assertEqual(scan_preferences(True),
                         preferences.replace('use_metadata_title=0', 'use_metadata_title=1'))

    def test_smart_spaces_flag_changes_only_the_spacing_preference(self):
        for use_metadata in (False, True):
            with self.subTest(use_metadata=use_metadata):
                defaults = scan_preferences(use_metadata)
                self.assertIn('no_smart_spaces=1\n', defaults)
                self.assertEqual(scan_preferences(use_metadata, smart_spaces=True),
                                 defaults.replace('no_smart_spaces=1\n', 'no_smart_spaces=0\n'))

    def test_resume_rejects_a_change_to_smart_spaces(self):
        inputs = {'preferences': scan_preferences(False).splitlines()}
        builds = {'baseline': 'original-binary'}
        report = dict(inputs, samples=[], build_sha256=builds, build_order=list(builds))
        self.assertEqual(completed_samples(report, inputs, builds, 1), set())
        updated = {'preferences': scan_preferences(False, smart_spaces=True).splitlines()}
        with self.assertRaisesRegex(ValueError, 'different preferences'):
            completed_samples(report, updated, builds, 1)

    def test_individual_dos_phases_retain_the_aggregate(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'phases.txt'
            path.write_text('frequency 709379\nscan 100 1\nsave 20 1\nlock 10 2\n'
                            'unlock 2 2\nexamine 8 2\nexnext 20 5\nname-from-lock 15 2\n'
                            'metadata-lock 5 2\n', encoding='ascii')
            self.assertEqual(read_phases(path)['timings']['dos'], {'ticks': 60, 'calls': 15})
            with path.open('a', encoding='ascii') as phases:
                phases.write('info 7 1\ninfo-id-444f5303 0 1\n')
            self.assertEqual(read_phases(path)['timings']['dos'], {'ticks': 67, 'calls': 16})
            with path.open('a', encoding='ascii') as phases:
                phases.write('current-dir 4 2\nchild-lock 20 1\n')
            self.assertEqual(read_phases(path)['timings']['dos'], {'ticks': 71, 'calls': 18})

    def test_profile_substitution_preserves_controller_and_other_settings(self):
        rendered = render_profile(PROFILE, r'C:\bench.hdf', r'C:\control')
        restored = rendered.replace(r'C:\\bench.hdf', '@DISK@').replace(r'C:\bench.hdf', '@DISK@')
        self.assertEqual(PROFILE, restored.replace(r'C:\control', '@CONTROL@'))

    def test_profile_restores_empty_device_field_for_unc_disk(self):
        template = PROFILE.replace('rw,:', 'rw,')
        disk = r'\\wsl.localhost\Ubuntu\gamelaunch\bench.hdf'
        escaped_disk = disk.replace('\\', '\\\\')
        rendered = render_profile(template, disk, r'\\wsl.localhost\Ubuntu\gamelaunch\control')
        self.assertIn(f'hardfile2=rw,:{disk},0,0,0,512,0,,ide0_mainboard', rendered)
        self.assertIn(f'uaehf0=hdf,rw,:"{escaped_disk}",', rendered)
        self.assertEqual(rendered.count('CTL:GameLaunchTest:'), 2)

    def test_profile_rejects_uae_controller_and_additional_mount(self):
        with self.assertRaisesRegex(ValueError, 'GameLaunchTest control directory'):
            render_profile(PROFILE.replace('GameLaunchTest:', 'Other:'), 'disk', 'control')
        with self.assertRaisesRegex(ValueError, 'onboard IDE'):
            render_profile(PROFILE.replace('ide0_mainboard', 'uae2'), 'disk', 'control')
        with self.assertRaisesRegex(ValueError, 'Unexpected storage entry'):
            render_profile(PROFILE + 'uaehf2=dir,rw,DH1:Games:host,0\n', 'disk', 'control')

    def test_profile_rejects_jit_or_unlimited_speed(self):
        with self.assertRaisesRegex(ValueError, 'cachesize=0'):
            render_profile(PROFILE.replace('cachesize=0', 'cachesize=8192'), 'disk', 'control')
        with self.assertRaisesRegex(ValueError, 'cpu_speed=real'):
            render_profile(PROFILE.replace('cpu_speed=real', 'cpu_speed=max'), 'disk', 'control')

    def test_marker_decodes_eclock_low_word_wrap(self):
        sample = scan_marker('SCAN_MARKER 709379 8 4294967293 9 12 3 100 200 80 150')
        self.assertEqual(sample['ticks'], 15)
        self.assertEqual(sample['fast_after'], 150)

    def test_resume_reuses_only_samples_from_matching_images_and_binaries(self):
        inputs = {'image_sha256': 'original-image', 'guest_scripts_sha256': 'original-scripts'}
        builds = {'baseline': 'original-binary', 'candidate': 'new-binary'}
        sample = {'repetition': 1, 'build': 'baseline', 'binary_sha256': 'original-binary'}
        report = dict(inputs, samples=[sample], build_order=list(builds))
        self.assertEqual(completed_samples(report, inputs, builds, 5), {(1, 'baseline')})
        with self.assertRaisesRegex(ValueError, 'different image_sha256'):
            completed_samples(report, dict(inputs, image_sha256='other-image'), builds, 5)
        with self.assertRaisesRegex(ValueError, 'different guest_scripts_sha256'):
            completed_samples(report, dict(inputs, guest_scripts_sha256='other-scripts'), builds, 5)
        with self.assertRaisesRegex(ValueError, 'different build order'):
            completed_samples(report, inputs, dict(reversed(list(builds.items()))), 5)
        with self.assertRaisesRegex(ValueError, 'different baseline binary'):
            completed_samples(report, inputs, dict(builds, baseline='other-binary'), 5)
        report['samples'].append(sample)
        with self.assertRaisesRegex(ValueError, 'Unexpected completed sample'):
            completed_samples(report, inputs, builds, 5)

    def test_csv_requires_complete_matching_snapshots_and_paths(self):
        path = 'BENCH:Games/Demo/Demo.slave'
        row = f'0;"Demo";"Unknown";"{path}";0;0;0;0;0;\n'.encode('ascii')
        with tempfile.TemporaryDirectory() as directory:
            shared = Path(directory)
            (shared / 'saved.csv').write_bytes(row)
            (shared / 'at-marker.csv').write_bytes(row[:-1])
            with self.assertRaisesRegex(ValueError, 'First shared access'):
                verify_csv(shared, {path})
            (shared / 'at-marker.csv').write_bytes(row)
            verify_csv(shared, {path})
            with self.assertRaisesRegex(ValueError, 'first missing'):
                verify_csv(shared, {'BENCH:Games/Missing.slave'})
