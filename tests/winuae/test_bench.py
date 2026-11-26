from contextlib import ExitStack, redirect_stderr, redirect_stdout
import io
import json
import signal
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import bench
import calibrate_disk
import smoke
import ui_bench
from bench import completed_samples, read_phases, render_profile, scan_marker, scan_preferences, verify_csv


PROFILE = (
    'use_gui=no\r\nntsc=false\r\ncpu_speed=real\r\ncpu_model=68020\r\ncpu_multiplier=4\r\n'
    'cachesize=0\r\ncycle_exact=true\r\ncpu_cycle_exact=true\r\ncpu_memory_cycle_exact=true\r\n'
    'chipset=aga\r\nchipset_compatible=A1200\r\nide=a600/a1200\r\n'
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


A600_PROFILE = (PROFILE.replace('cpu_model=68020\r\ncpu_multiplier=4', 'cpu_model=68000\r\ncpu_multiplier=2')
                .replace('chipset=aga', 'chipset=ecs').replace('chipset_compatible=A1200', 'chipset_compatible=A600')) + (
    'cpu_compatible=true\r\nblitter_cycle_exact=true\r\nimmediate_blits=false\r\n'
    'bogomem_size=0\r\nchipmem_size=4\r\nfastmem_size=4\r\n'
    'z3mem_size=0\r\ncpuboard_type=none\r\n'
)
CONSTRAINED_PROFILE = (A600_PROFILE.replace('chipmem_size=4', 'chipmem_size=2')
                       .replace('fastmem_size=4', 'fastmem_size=0'))
MACHINE_PROFILES = {'a1200-68020': PROFILE, 'a600-68000': A600_PROFILE,
                    'a600-68000-constrained': CONSTRAINED_PROFILE}


class MachineTests(unittest.TestCase):
    def test_each_machine_accepts_only_its_own_profile(self):
        for machine in MACHINE_PROFILES:
            for name, profile in MACHINE_PROFILES.items():
                with self.subTest(machine=machine, profile=name):
                    if machine == name:
                        render_profile(profile, 'disk', 'control', machine)
                    else:
                        with self.assertRaisesRegex(ValueError, f'The {machine} benchmark profile must set'):
                            render_profile(profile, 'disk', 'control', machine)

    def test_default_machine_keeps_the_calibrated_68020_checks(self):
        extra = PROFILE + 'fastmem_size=8\r\ncpuboard_type=Blizzard1230IV\r\ncpuboardmem1_size=64\r\n'
        self.assertEqual(render_profile(extra, 'disk', 'control'),
                         render_profile(extra, 'disk', 'control', 'a1200-68020'))
        with self.assertRaisesRegex(ValueError, 'cpu_model=68020'):
            render_profile(A600_PROFILE, 'disk', 'control')

    def test_profiles_cannot_override_the_validated_machine_or_mounts(self):
        for profile, machine in ((PROFILE, 'a1200-68020'), (A600_PROFILE, 'a600-68000')):
            for setting, field in ((' CPU_MULTIPLIER = 4', 'cpu_multiplier'),
                                   (' cpu_multiplier.utf8 = 4', 'cpu_multiplier.utf8'),
                                   (' config_host_path.utf8 = override.uae', 'config_host_path.utf8'),
                                   (' quickstart = a1200,0', 'quickstart'),
                                   (' config_host_path = override.uae', 'config_host_path'),
                                   (' cpu_frequency = 28000000', 'cpu_frequency'),
                                   ('  Hardfile3 = another-disk.hdf', 'hardfile3')):
                with self.subTest(machine=machine, field=field), self.assertRaisesRegex(ValueError, field):
                    render_profile(profile + setting + '\r\n', 'disk', 'control', machine)
        with self.assertRaisesRegex(ValueError, 'chipset_compatible=A1200'):
            render_profile(PROFILE.replace('chipset_compatible=A1200', 'chipset_compatible=A600'),
                           'disk', 'control')

    def test_a600_rejects_faster_timing_and_extra_hardware(self):
        for setting in ('fastmem2_size=1', 'fastmem_size_k=512', 'z3mem_size=16', 'gfxcard_size=4',
                        'cpuboard_type=Blizzard1230IV', 'cpuboardmem1_size=64', 'cpu_throttle=500.0',
                        'finegrain_cpu_speed=1024', 'addmem1=0xc00000,0x80000', 'cpu_type=68020'):
            with self.subTest(setting=setting):
                key = setting.partition('=')[0]
                profile = A600_PROFILE.replace(f'{key}=0\r\n', '').replace(f'{key}=none\r\n', '')
                with self.assertRaisesRegex(ValueError, f'must not set {key}='):
                    render_profile(profile + setting + '\r\n', 'disk', 'control', 'a600-68000')
        with self.assertRaisesRegex(ValueError, 'cpu_multiplier=2'):
            render_profile(A600_PROFILE.replace('cpu_multiplier=2', 'cpu_multiplier=4'),
                           'disk', 'control', 'a600-68000')

    def test_guest_memory_must_match_a_machine_with_fixed_sizes(self):
        mib = 1024 * 1024
        bench.verify_guest_memory('a1200-68020', 2 * mib, 64 * mib)
        bench.verify_guest_memory('a600-68000', mib, 3 * mib)
        bench.verify_guest_memory('a600-68000-constrained', mib // 2, 0)
        for machine, chip, fast in (('a600-68000', mib, 0), ('a600-68000', mib, 8 * mib),
                                    ('a600-68000-constrained', 2 * mib, 0),
                                    ('a600-68000-constrained', mib // 2, mib)):
            with self.subTest(machine=machine, chip=chip, fast=fast), \
                    self.assertRaisesRegex(RuntimeError, 'Guest memory does not match'):
                bench.verify_guest_memory(machine, chip, fast)

    def test_binary_target_must_run_on_the_machine(self):
        with tempfile.TemporaryDirectory() as directory:
            binary = Path(directory) / 'GameLaunch'
            binary.write_bytes(b'\0%s 68020\n%s: 9db4892\0')
            self.assertEqual(bench.check_binary_cpu(binary, 'a1200-68020'), '68020')
            with self.assertRaisesRegex(ValueError, 'built for the 68020'):
                bench.check_binary_cpu(binary, 'a600-68000')
            binary.write_bytes(b'\0%s 68000\n%s: 9db4892\0')
            for machine in MACHINE_PROFILES:
                self.assertEqual(bench.check_binary_cpu(binary, machine), '68000')
            binary.write_bytes(b'unmarked')
            self.assertIsNone(bench.check_binary_cpu(binary, 'a600-68000'))

    def test_runners_default_to_the_68020_before_creating_artifacts(self):
        with tempfile.TemporaryDirectory() as directory:
            profile = Path(directory) / 'a600.uae'
            profile.write_text(A600_PROFILE, encoding='cp1252', newline='')
            common = ['--profile', str(profile), '--image', 'image.hdf']
            for runner, extra in ((bench, ['--expected-paths', 'paths', '--build', 'a=binary']),
                                  (ui_bench, ['--probe', 'probe', '--rows', '1000']),
                                  (calibrate_disk, [])):
                with self.subTest(runner=runner.__name__), \
                        mock.patch.object(sys, 'argv', ['runner', *common, *extra]), \
                        mock.patch.object(tempfile, 'mkdtemp') as mkdtemp:
                    with self.assertRaisesRegex(ValueError, 'a1200-68020 .* cpu_model=68020'):
                        runner.main()
                    mkdtemp.assert_not_called()

    def test_scan_report_records_the_selected_machine_and_binary_target(self):
        with tempfile.TemporaryDirectory() as directory:
            work = Path(directory)
            (work / 'a600.uae').write_text(A600_PROFILE, encoding='cp1252', newline='')
            (work / 'image.hdf').touch()
            (work / 'paths').write_text('BENCH:Games/Demo/Demo.slave\n', encoding='ascii')
            (work / 'binary').write_bytes(b'%s 68000\n%s: ')

            def boot(_template, _disk, shared, *_args, **kwargs):
                self.assertEqual(kwargs['machine'], 'a600-68000')
                (shared / 'scan.log').write_text('SCAN_MARKER 100 0 0 0 50 3 1000 2000 900 1900\n'
                                                  'SCAN_MEMORY 850 1800 700 1500 4\n')
                row = '0;"Demo";"Unknown";"BENCH:Games/Demo/Demo.slave";0;0;0;0;0;\n'
                for name in ('saved.csv', 'at-marker.csv'):
                    (shared / name).write_text(row, newline='')
                (shared / 'versions.txt').write_text('Kickstart\n')
                (shared / 'volumes.txt').write_text('Mounted BENCH\n')

            argv = ['bench', '--profile', str(work / 'a600.uae'), '--image', str(work / 'image.hdf'),
                    '--expected-paths', str(work / 'paths'), '--build', f'a={work / "binary"}',
                    '--machine', 'a600-68000', '--repeat', '1']
            with mock.patch.object(sys, 'argv', argv), mock.patch.object(smoke, 'BASE', work), \
                    mock.patch.object(smoke, 'runner_lock'), \
                    mock.patch.object(smoke, 'winuae_is_running', return_value=False), \
                    mock.patch.object(smoke, 'build_probe',
                                      side_effect=lambda shared, name: (shared / name).touch()), \
                    mock.patch.object(bench, 'emulator_hash', return_value='emulator'), \
                    mock.patch.object(bench, 'prepare_image'), \
                    mock.patch.object(bench, 'boot_guest', side_effect=boot), \
                    redirect_stdout(io.StringIO()):
                bench.main()
            report, = work.glob('scan-bench-*/report.json')
            report = json.loads(report.read_text(encoding='ascii'))
            self.assertEqual(report['machine']['name'], 'a600-68000')
            self.assertEqual(report['machine']['cpu'], '68000')
            self.assertEqual(report['machine']['profile_settings']['fastmem_size'], '4')
            self.assertEqual(report['build_cpus'], {'a': '68000'})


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

    def test_memory_marks_observed_low_water_and_accepts_chip_only(self):
        marker = 'SCAN_MARKER 709379 8 4294967293 9 12 3 100 0 80 0\n'
        sample = scan_marker(marker + 'SCAN_MEMORY 75 0 55 0 5', require_memory=True)
        self.assertEqual(sample['memory_observed_until'], 'first-shared-access-to-saved-list')
        self.assertEqual(sample['memory_low_water'],
                         dict(chip_free_low=75, fast_free_low=0, largest_chip_low=55,
                              largest_fast_low=0, samples=5))
        with self.assertRaisesRegex(ValueError, 'memory record'):
            scan_marker(marker, require_memory=True)
        with self.assertRaisesRegex(ValueError, 'memory low-water'):
            scan_marker(marker + 'SCAN_MEMORY 90 0 55 0 5')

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
