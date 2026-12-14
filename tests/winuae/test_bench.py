from contextlib import contextmanager, ExitStack, redirect_stderr, redirect_stdout
import hashlib
import io
import json
import signal
import shutil
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import bench
import calibrate_disk
import smoke
import ui_bench
from bench import completed_samples, read_phases, render_profile, scan_marker, verify_scan_snapshots


PROFILE = (
    'use_gui=no\r\nntsc=false\r\ncpu_speed=real\r\ncpu_model=68020\r\ncpu_multiplier=4\r\n'
    'cachesize=0\r\ncycle_exact=true\r\ncpu_cycle_exact=true\r\ncpu_memory_cycle_exact=true\r\n'
    'chipset=aga\r\nchipset_compatible=A1200\r\nide=a600/a1200\r\n'
    'hardfile2=rw,:@DISK@,0,0,0,512,0,,ide0_mainboard\r\n'
    'uaehf0=hdf,rw,:"@DISK@",0,0,0,512,0,,ide0_mainboard\r\n'
    'filesystem2=rw,CTL:LauncherTest:@CONTROL@,0\r\n'
    'uaehf1=dir,rw,CTL:LauncherTest:@CONTROL@,0\r\n'
)


SAVED_HEADER = bench.location_header(True)


def setUpModule():
    directory = tempfile.TemporaryDirectory()
    unittest.addModuleCleanup(directory.cleanup)
    global RECORD_TOOL
    RECORD_TOOL = bench.build_csv_record_tool(Path(directory.name) / 'library-records')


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
            binary = Path(directory) / 'launcher'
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
            profile.write_bytes(A600_PROFILE.encode('cp1252'))
            common = ['--profile', str(profile), '--image', 'image.hdf']
            for runner, extra in ((bench, ['--expected-paths', 'paths', '--build', 'a=binary', '--ready']),
                                  (ui_bench, ['--probe', 'probe', '--rows', '1000']),
                                  (calibrate_disk, [])):
                with self.subTest(runner=runner.__name__), \
                        mock.patch.object(sys, 'argv', ['runner', *common, *extra]), \
                        mock.patch.object(smoke, 'runner_lock') as runner_lock, \
                        mock.patch.object(tempfile, 'mkdtemp') as mkdtemp:
                    with self.assertRaisesRegex(ValueError, 'a1200-68020 .* cpu_model=68020'):
                        runner.main()
                    mkdtemp.assert_not_called()
                    runner_lock.assert_not_called()

    def test_csv_scan_requires_the_ready_probe_before_creating_artifacts(self):
        with tempfile.TemporaryDirectory() as directory:
            work = Path(directory)
            (work / 'a600.uae').write_bytes(A600_PROFILE.encode('cp1252'))
            argv = ['bench', '--profile', str(work / 'a600.uae'), '--image', str(work / 'image.hdf'),
                    '--expected-paths', str(work / 'paths'), '--build', f'a={work / "binary"}',
                    '--machine', 'a600-68000']
            with mock.patch.object(sys, 'argv', argv), mock.patch.object(smoke, 'runner_lock') as runner_lock, \
                    mock.patch.object(tempfile, 'mkdtemp') as mkdtemp, redirect_stderr(io.StringIO()) as stderr, \
                    self.assertRaises(SystemExit):
                bench.main()
            self.assertIn('need --ready', stderr.getvalue())
            mkdtemp.assert_not_called()
            runner_lock.assert_not_called()


class BenchmarkTests(unittest.TestCase):
    def test_record_dump_accepts_optional_escaped_publisher(self):
        dump = (b'0\tTitle\tGenre\tPath\t0\t0\t0\t0\t0\t\t1992\t2\tAGA\tStudio\\x09Name\n'
                b'count\t1\n')
        row, = bench.record_rows(dump)
        self.assertEqual(row[12], b'AGA')
        self.assertEqual(row[13], b'Studio\tName')

    def test_resume_rejects_changed_preferences(self):
        inputs = {'preferences': bench.PREFERENCES.splitlines()}
        builds = {'baseline': 'original-binary'}
        report = dict(inputs, samples=[], build_sha256=builds, build_order=list(builds))
        self.assertEqual(completed_samples(report, inputs, builds, 1), set())
        updated = {'preferences': bench.PREFERENCES.replace('save_stats_on_exit=0', 'save_stats_on_exit=1').splitlines()}
        with self.assertRaisesRegex(ValueError, 'different preferences'):
            completed_samples(report, updated, builds, 1)

    def test_individual_dos_phases_retain_the_aggregate(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'phases.txt'
            path.write_text('frequency 709379\nscan 100 1\nsave 20 1\nlock 10 2\n'
                            'unlock 2 2\nexamine 8 2\nexnext 20 5\nname-from-lock 15 2\n', encoding='ascii')
            self.assertEqual(read_phases(path)['timings']['dos'], {'ticks': 55, 'calls': 13})
            with path.open('a', encoding='ascii') as phases:
                phases.write('info 7 1\ninfo-id-444f5303 0 1\n')
            self.assertEqual(read_phases(path)['timings']['dos'], {'ticks': 62, 'calls': 14})
            with path.open('a', encoding='ascii') as phases:
                phases.write('current-dir 4 2\nchild-lock 20 1\n')
            self.assertEqual(read_phases(path)['timings']['dos'], {'ticks': 66, 'calls': 16})

    def test_unchanged_rescan_can_skip_saving(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'phases.txt'
            path.write_text('frequency 709379\nscan 100 1\nsave 0 0\n', encoding='ascii')
            self.assertEqual(read_phases(path)['timings']['save'], {'ticks': 0, 'calls': 0})
            path.write_text('frequency 709379\nscan 100 1\nsave 20 0\n', encoding='ascii')
            with self.assertRaisesRegex(ValueError, 'Invalid save timings'):
                read_phases(path)

    def test_profile_substitution_preserves_controller_and_other_settings(self):
        rendered = render_profile(PROFILE, r'C:\bench.hdf', r'C:\control')
        restored = rendered.replace(r'C:\\bench.hdf', '@DISK@').replace(r'C:\bench.hdf', '@DISK@')
        self.assertEqual(PROFILE, restored.replace(r'C:\control', '@CONTROL@'))

    def test_profile_restores_empty_device_field_for_unc_disk(self):
        template = PROFILE.replace('rw,:', 'rw,')
        disk = r'\\wsl.localhost\Ubuntu\launcher\bench.hdf'
        escaped_disk = disk.replace('\\', '\\\\')
        rendered = render_profile(template, disk, r'\\wsl.localhost\Ubuntu\launcher\control')
        self.assertIn(f'hardfile2=rw,:{disk},0,0,0,512,0,,ide0_mainboard', rendered)
        self.assertIn(f'uaehf0=hdf,rw,:"{escaped_disk}",', rendered)
        self.assertEqual(rendered.count('CTL:LauncherTest:'), 2)

    def test_profile_rejects_uae_controller_and_additional_mount(self):
        with self.assertRaisesRegex(ValueError, 'LauncherTest control directory'):
            render_profile(PROFILE.replace('LauncherTest:', 'Other:'), 'disk', 'control')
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

    def test_resume_retains_the_selected_record_comparison(self):
        builds = {'pinned': 'old-binary', 'candidate': 'new-binary', 'third': 'other'}
        inputs = {'same_csv': None, 'same_records': ['pinned', 'candidate'],
                  'record_tool_sha256': 'decoder'}
        report = dict(inputs, build_order=list(builds), build_sha256=builds, samples=[
            {'repetition': 1, 'build': 'pinned', 'binary_sha256': builds['pinned'],
             'records_sha256': 'records'},
            {'repetition': 1, 'build': 'candidate', 'binary_sha256': builds['candidate'],
             'records_sha256': 'records'},
        ])
        self.assertEqual(completed_samples(report, inputs, builds, 1),
                         {(1, 'pinned'), (1, 'candidate')})
        for changed in (None, ['pinned', 'third']):
            with self.assertRaisesRegex(ValueError, 'different same_records'):
                completed_samples(report, dict(inputs, same_records=changed), builds, 1)
        with self.assertRaisesRegex(ValueError, 'different record_tool_sha256'):
            completed_samples(report, dict(inputs, record_tool_sha256='other'), builds, 1)
        report['samples'][1]['records_sha256'] = 'different-records'
        with self.assertRaisesRegex(ValueError, 'different or missing records_sha256'):
            completed_samples(report, inputs, builds, 1)
        del report['samples'][1]['records_sha256']
        with self.assertRaisesRegex(ValueError, 'different or missing records_sha256'):
            completed_samples(report, inputs, builds, 1)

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
        header = SAVED_HEADER.encode('ascii')
        with tempfile.TemporaryDirectory() as directory:
            shared = Path(directory)
            (shared / 'saved.csv').write_bytes(header + row)
            (shared / 'at-marker.csv').write_bytes(header + row[:-1])
            with self.assertRaisesRegex(ValueError, 'First shared access'):
                verify_scan_snapshots(shared, {path}, RECORD_TOOL)
            for name in ('saved.csv', 'at-marker.csv'):
                (shared / name).write_bytes(bench.location_header(False).encode('ascii') + row)
            with self.assertRaisesRegex(ValueError, 'resolved scan location'):
                verify_scan_snapshots(shared, {path}, RECORD_TOOL)
            for name in ('saved.csv', 'at-marker.csv'):
                (shared / name).write_bytes(header + row)
            verify_scan_snapshots(shared, {path}, RECORD_TOOL)
            with self.assertRaisesRegex(ValueError, 'first missing'):
                verify_scan_snapshots(shared, {'BENCH:Games/Missing.slave'}, RECORD_TOOL)
            for name in ('saved.csv', 'at-marker.csv'):
                (shared / name).write_bytes(header + row + b'\n')
            with self.assertRaisesRegex(ValueError, 'Blank record'):
                verify_scan_snapshots(shared, {path}, RECORD_TOOL)

    def test_encoded_scan_compares_stored_order_with_the_independent_final_control(self):
        path1, path2 = ('BENCH:Games/' + name + '/Run.slave' for name in ('Demo', 'Second'))
        with tempfile.TemporaryDirectory() as directory:
            shared = Path(directory)
            reference, reversed_csv = shared / 'expected.csv', shared / 'reversed.csv'
            rows = [f'0;"Game";"Unknown";"{path}";0;0;0;0;0;\n' for path in (path1, path2)]
            reference.write_text(''.join(rows))
            reversed_csv.write_text(''.join(reversed(rows)))
            expected = hashlib.sha256(bench.dump_records(RECORD_TOOL, reference)).hexdigest()
            wrong = bench.dump_records(RECORD_TOOL, reversed_csv)
            for name in ('saved.raw', 'at-marker.raw'):
                (shared / name).write_bytes(b'\0\xffsame scan bytes')
            with mock.patch('benchmark_rows.dump_records', return_value=wrong) as decode:
                verify_scan_snapshots(shared, {path1, path2}, RECORD_TOOL, filename='Library.bin')
                with self.assertRaisesRegex(ValueError, 'Decoded scan records differ from --expected-csv'):
                    verify_scan_snapshots(shared, {path1, path2}, RECORD_TOOL, filename='Library.bin',
                                          expected_records_digest=expected)
                decode.return_value = b'count\t2\n'
                with self.assertRaisesRegex(ValueError, r'saved\.raw: Invalid record-tool dump count'):
                    verify_scan_snapshots(shared, {path1, path2}, RECORD_TOOL, filename='Library.bin',
                                          expected_records_digest=expected)


class ReadyScanTests(unittest.TestCase):
    PATH = 'BENCH:Games/Demo/Demo.slave'
    ROW = f'0;"Demo";"Unknown";"{PATH}";0;0;0;0;0;\n'
    MARKER = 'SCAN_MARKER 709379 2 100 2 210 3 1000 2000 900 1900\n'
    STARTED = 'SCAN_STARTED 2 120\n'
    COMMITTED = 'SCAN_SAVE_COMMITTED 2 180\n'
    READY = 'SCAN_READY 2 200 0 1\n'
    OBSERVATIONS = ('SCAN_OBSERVED before 2 98 1000 2000 850 1700\n'
                    'SCAN_OBSERVED ready 2 204 850 1950 800 1600\n'
                    'SCAN_OBSERVED saved 2 211 900 1900 825 1650\n')
    FOCUS = 'SCAN_FOCUS 7\n'
    ROWS = 'SCAN_ROWS 1 -1\n'
    CAPTURE = PATH.encode('ascii') + b'\0Demo\0'
    MEMORY = 'SCAN_MEMORY 800 1800 700 1500 4\n'

    def test_list_ready_uses_app_timestamp_and_checks_both_row_counts(self):
        # App can finish before the next CSV poll on either CPU.
        log = self.MARKER + self.STARTED + self.COMMITTED + self.OBSERVATIONS
        sample = scan_marker(log + self.READY + self.MEMORY, require_memory=True, ready_rows=1)
        self.assertEqual(sample['ticks'], 110)
        self.assertEqual(sample['list_ready']['ticks'], 100)
        self.assertEqual(sample['chip_after'], 900)
        self.assertEqual(sample['dispatch']['ticks'], 20)
        self.assertEqual(sample['save_committed']['ticks'], 80)
        self.assertEqual(sample['memory_observations']['ready'], dict(eclock_ticks=(2 << 32) + 204,
                         offset_ticks=4, offset_seconds=4 / 709379,
                         chip_free=850, fast_free=1950, largest_chip=800, largest_fast=1600))
        self.assertEqual(sample['memory_observed_until'], 'both-checkpoints-observed')
        for ready, error in (
            ('', 'one scan-ready timing record'),
            (self.READY * 2, 'one scan-ready timing record'),
            (self.READY.replace('0 1', '1 1'), 'visible row count'),
            (self.READY.replace('0 1', '0 2'), 'visible row count'),
            (self.READY.replace('2 200', '2 99'), 'scan-ready time'),
        ):
            with self.subTest(record=ready), self.assertRaisesRegex(ValueError, error):
                scan_marker(log + ready + self.MEMORY, require_memory=True, ready_rows=1)
        with self.assertRaisesRegex(ValueError, 'PAL scan timing'):
            scan_marker(self.MARKER.replace('709379', '715909') + self.STARTED + self.READY, ready_rows=1)
        with self.assertRaisesRegex(ValueError, 'memory low-water'):
            scan_marker(log + self.READY + self.MEMORY.replace('800 ', '875 ', 1), ready_rows=1)

    def test_save_commit_must_precede_csv_access_and_list_ready(self):
        marker = self.MARKER.replace('900 1900', '0 0')
        for ready in (self.READY, self.READY.replace('2 200', '2 220')):
            log = marker + self.STARTED + ready
            for commit, error in (
                ('', 'one scan save-committed record'),
                (self.COMMITTED * 2, 'one scan save-committed record'),
                (self.COMMITTED.replace('180', '119'), 'outside its timing boundaries'),
                (self.COMMITTED.replace('180', '205' if ready == self.READY else '211'),
                 'outside its timing boundaries'),
            ):
                with self.subTest(ready=ready, commit=commit), self.assertRaisesRegex(ValueError, error):
                    scan_marker(log + commit, ready_rows=1, sample_memory=False)

    def test_memory_requires_three_bounded_observations_and_a_plausible_count(self):
        timing = self.MARKER + self.STARTED + self.COMMITTED + self.READY
        sample = scan_marker(timing + self.OBSERVATIONS + self.MEMORY, ready_rows=1)
        self.assertEqual(sample['memory_observations']['before']['offset_ticks'], -2)
        self.assertEqual(sample['memory_observations']['saved']['offset_ticks'], 1)
        with self.assertRaisesRegex(ValueError, 'one scan memory record'):
            scan_marker(timing + self.OBSERVATIONS, ready_rows=1)
        for count in (2, 5):
            with self.subTest(count=count), self.assertRaisesRegex(ValueError, 'memory sample count'):
                scan_marker(timing + self.OBSERVATIONS + self.MEMORY.replace(' 4\n', f' {count}\n'), ready_rows=1)
        for point, stamp, impossible in (
            ('before', '2 98', '1 4294000000'),
            ('saved', '2 211', '4294967295 4294967295'),
            ('ready', '2 204', '4294967295 4294967295'),
        ):
            with self.subTest(point=point), self.assertRaisesRegex(ValueError, f'{point} was outside its offset bound'):
                scan_marker(timing + self.OBSERVATIONS.replace(stamp, impossible) + self.MEMORY, ready_rows=1)

    def test_dispatch_requires_a_single_start_within_the_short_deadline(self):
        for started, error in (
            ('', 'one scan dispatch'),
            (self.STARTED * 2, 'one scan dispatch'),
            (self.STARTED.replace('120', '99'), 'dispatch was outside'),
        ):
            with self.subTest(started=started), self.assertRaisesRegex(ValueError, error):
                scan_marker(self.MARKER + started + self.READY, ready_rows=1, sample_memory=False)
        marker = self.MARKER.replace('2 210', '2 5000210')
        ready = self.READY.replace('2 200', '2 5000200')
        with self.assertRaisesRegex(ValueError, 'dispatch was outside'):
            scan_marker(marker + 'SCAN_STARTED 2 3546996\n' + ready, ready_rows=1, sample_memory=False)

    def test_rejects_impossible_endpoint_memory_and_keeps_zero_free_valid(self):
        chip, fast = 1024 * 1024, 0
        with tempfile.TemporaryDirectory() as directory:
            shared = Path(directory)
            (shared / 'scan-phases.txt').write_text('frequency 709379\nscan 30 1\nsave 20 1\n')
            (shared / 'scan-rows.bin').write_bytes(self.CAPTURE)
            for name in ('saved.csv', 'at-marker.csv'):
                (shared / name).write_text(SAVED_HEADER + self.ROW)
            log = shared / 'scan.log'
            marker = 'SCAN_MARKER 709379 2 100 2 210 3 1000 0 0 0\n'
            before = 'SCAN_OBSERVED before 2 98 1000 0 850 0\n'
            saved = 'SCAN_OBSERVED saved 2 211 0 0 0 0\n'
            ready = 'SCAN_OBSERVED ready 2 204 0 0 0 0\n'
            base = self.FOCUS + self.STARTED + self.COMMITTED + self.READY + self.ROWS + 'SCAN_MEMORY 0 0 0 0 3\n'
            log.write_text(base + marker + before + saved + ready)
            inputs = dict(ready=True, rescan=False, sample_memory=True, limits=(chip, fast), tool=RECORD_TOOL)
            machine = 'a600-68000-constrained'
            sample = bench.read_scan_sample(shared, machine, {self.PATH}, **inputs)
            self.assertEqual(sample['memory_observations']['ready']['chip_free'], 0)
            for altered_marker, altered_saved, altered_ready in (
                (marker.replace('1000 0 0 0', '1000 0 0 500'), saved.replace('0 0 0 0', '0 500 0 0'), ready),
                (marker, saved, ready.replace('0 0 0 0', '0 700 0 0')),
                (marker, saved, ready.replace('0 0 0 0', '1100000 0 0 0')),
            ):
                log.write_text(base + altered_marker + before + altered_saved + altered_ready)
                with self.assertRaisesRegex(RuntimeError, 'Guest memory does not match'):
                    bench.read_scan_sample(shared, machine, {self.PATH}, **inputs)
        a1200 = PROFILE + 'chipmem_size=4\nfastmem_size=8\ncpuboardmem1_size=64\n'
        limits = bench.scan_memory_limits(a1200, 'a1200-68020')
        self.assertEqual(limits, (2 * chip, 72 * chip))
        with self.assertRaisesRegex(RuntimeError, 'Guest memory does not match'):
            bench.verify_guest_memory('a1200-68020', chip, 73 * chip, endpoint=True, limits=limits)

    def test_timing_only_keeps_guard_sample_and_rejects_timed_memory(self):
        timing = self.STARTED + self.COMMITTED + self.READY
        log = self.MARKER.replace('900 1900', '0 0') + timing
        sample = scan_marker(log, ready_rows=1, sample_memory=False)
        self.assertEqual(sample['chip_before'], 1000)
        self.assertNotIn('memory_low_water', sample)
        self.assertNotIn('chip_after', sample)
        self.assertNotIn('memory_observations', sample)
        for unexpected in (log + self.MEMORY, log + self.OBSERVATIONS, self.MARKER + timing):
            with self.assertRaisesRegex(ValueError, 'Timing-only sample'):
                scan_marker(unexpected, ready_rows=1, sample_memory=False)

    def test_rescan_fixture_must_be_complete_visible_and_match_manifest(self):
        with tempfile.TemporaryDirectory() as directory:
            fixture = Path(directory) / 'fixture.csv'
            def rows():
                bench.verify_csv_framing(fixture, allow_blank=True)
                return bench.record_rows(bench.dump_records(RECORD_TOOL, fixture))

            fixture.write_text(self.ROW)
            bench.verify_scan_rows(rows(), {self.PATH}, start_fixture=True)
            with self.assertRaisesRegex(ValueError, 'first missing'):
                bench.verify_scan_rows(rows(), {self.PATH + '2'}, start_fixture=True)
            fixture.write_text(self.ROW.replace('0;0;0;0;0;', '0;0;0;1;0;'))
            with self.assertRaisesRegex(ValueError, 'visible'):
                bench.verify_scan_rows(rows(), {self.PATH}, start_fixture=True)
            fixture.write_text(self.ROW.rstrip())
            with self.assertRaisesRegex(ValueError, 'incomplete row'):
                bench.verify_scan_rows(rows(), {self.PATH}, start_fixture=True)

    def test_legacy_quotes_and_reference_bytes_cover_fields_beyond_paths(self):
        with tempfile.TemporaryDirectory() as directory:
            shared = Path(directory)
            fixture = shared / 'reference.csv'
            title = 'Title; with "quotes"'
            row = self.ROW.replace('"Demo"', f'"{title}"')
            fixture.write_bytes(row.encode('ascii'))
            records = bench.record_rows(bench.dump_records(RECORD_TOOL, fixture))
            self.assertEqual(bench.attached_rows(records), [(self.PATH.encode('ascii'), title.encode('ascii'))])
            for name in ('saved.csv', 'at-marker.csv'):
                (shared / name).write_bytes((SAVED_HEADER + row).encode('ascii'))
            verify_scan_snapshots(shared, {self.PATH}, RECORD_TOOL, expected_csv_digest=bench.sha256(fixture))
            for name in ('saved.csv', 'at-marker.csv'):
                (shared / name).write_bytes((SAVED_HEADER + row.replace('"Unknown"', '"Adventure"')).encode('ascii'))
            verify_scan_snapshots(shared, {self.PATH}, RECORD_TOOL)
            with self.assertRaisesRegex(ValueError, 'differ from --expected-csv'):
                verify_scan_snapshots(shared, {self.PATH}, RECORD_TOOL, expected_csv_digest=bench.sha256(fixture))

    def test_prepare_image_stages_fixture_at_the_app_saved_list_location(self):
        with tempfile.TemporaryDirectory() as directory:
            work = Path(directory)
            source, disk, binary = (work / name for name in ('image.hdf', 'guest.hdf', 'probe'))
            source.touch()
            fixture = work / 'starting-gameslist.csv'
            fixture.write_text(self.ROW)
            with mock.patch.object(bench, 'install_startup'), mock.patch.object(smoke, 'disk_tool') as disk_tool:
                bench.prepare_image(source, disk, binary, work, work / 'startup-sequence')
            disk_tool.assert_called_with(disk, 'open', 'part=0', '+', 'write', str(fixture),
                                         'ScanBench/gameslist.csv')
            (work / 'starting-locations').write_text(SAVED_HEADER)
            with mock.patch.object(bench, 'install_startup'), mock.patch.object(smoke, 'disk_tool') as disk_tool:
                bench.prepare_image(source, disk, binary, work, work / 'startup-sequence')
            staged = work / 'starting-snapshot.csv'
            self.assertEqual(staged.read_text(), SAVED_HEADER + self.ROW)
            disk_tool.assert_called_with(disk, 'open', 'part=0', '+', 'write', str(staged),
                                         'ScanBench/gameslist.csv')
            self.assertNotIn('ScanBench/repos.prefs', disk_tool.call_args_list[0].args)

    def run_mock_benchmark(self, stack, machine, *, rescan, sample_memory):
        work = Path(stack.enter_context(tempfile.TemporaryDirectory()))
        (work / 'profile').write_bytes(MACHINE_PROFILES[machine].encode('cp1252'))
        (work / 'image').touch()
        (work / 'paths').write_text(self.PATH + '\n')
        fixture = work / 'fixture'
        fixture.write_text(self.ROW)
        cpu = bench.MACHINES[machine]['cpu_model'].encode('ascii')
        (work / 'probe').write_bytes(b'%s ' + cpu + b'\n%s: \0' + bench.SCAN_READY_PROTOCOL + b'\0')

        def boot(_template, _disk, shared, *_args, **kwargs):
            self.assertEqual(kwargs['machine'], machine)
            self.assertTrue((shared / 'scan-ready-mode').is_file())
            mode, arm = 'rescan' if rescan else 'ready', 'memory' if sample_memory else 'timing'
            self.assertIn(f'native-input scan-bench {mode} 1 {arm}', (shared / 'run').read_text())
            self.assertEqual((shared / 'starting-locations').read_text(), bench.location_header(rescan))
            self.assertFalse((shared / 'repos.prefs').exists())
            staged = shared / 'starting-gameslist.csv'
            if rescan:
                self.assertEqual(staged.read_bytes(), fixture.read_bytes())
            else:
                self.assertFalse(staged.exists())
            marker, ready = self.MARKER, self.READY
            if rescan:
                ready = ready.replace('2 200 0 1', '2 200 1 1')
            if not sample_memory:
                marker = marker.replace('900 1900', '0 0')
            if machine == 'a600-68000-constrained':
                marker = marker.replace('1000 2000', '1000 0')
            memory = self.OBSERVATIONS + self.MEMORY if sample_memory else ''
            (shared / 'scan.log').write_text(self.FOCUS + marker + self.STARTED + self.COMMITTED + ready + memory + self.ROWS)
            (shared / 'scan-rows.bin').write_bytes(self.CAPTURE)
            (shared / 'scan-phases.txt').write_text('frequency 709379\nscan 30 1\nsave 20 1\n')
            for name in ('saved.csv', 'at-marker.csv'):
                (shared / name).write_text(SAVED_HEADER + self.ROW)
            (shared / 'versions.txt').write_text('Kickstart\n')
            (shared / 'volumes.txt').write_text('Mounted BENCH\n')

        argv = ['bench', '--profile', str(work / 'profile'), '--image', str(work / 'image'),
                '--expected-paths', str(work / 'paths'), '--build', f'a={work / "probe"}',
                '--machine', machine, '--repeat', '1', '--expected-csv', str(fixture)]
        argv += ['--rescan-fixture', str(fixture)] if rescan else ['--ready']
        if not sample_memory:
            argv.append('--no-memory-sampling')
        for target, key, options in (
            (sys, 'argv', {'new': argv}),
            (smoke, 'BASE', {'new': work}),
            (smoke, 'runner_lock', {}),
            (smoke, 'winuae_is_running', {'return_value': False}),
            (smoke, 'build_probe', {'side_effect': lambda shared, name: (shared / name).touch()}),
            (bench, 'emulator_hash', {'return_value': 'emulator'}),
            (bench, 'install_startup', {}),
            (smoke, 'disk_tool', {}),
        ):
            stack.enter_context(mock.patch.object(target, key, **options))
        stack.enter_context(redirect_stdout(io.StringIO()))
        return work, boot

    def test_extended_report_routes_and_checks_both_cpus_with_sampling_on_and_off(self):
        for machine in ('a1200-68020', 'a600-68000'):
            for memory in (True, False):
                with self.subTest(machine=machine, memory=memory), ExitStack() as stack:
                    work, boot = self.run_mock_benchmark(stack, machine, rescan=True, sample_memory=memory)
                    with mock.patch.object(bench, 'boot_guest', side_effect=boot):
                        bench.main()
                    report_path, = work.glob('scan-bench-*/report.json')
                    report = json.loads(report_path.read_text())
                    sample, = report['samples']
                    self.assertEqual(report['status'], 'complete')
                    self.assertEqual(report['machine']['name'], machine)
                    self.assertEqual(report['machine']['cpu'], bench.MACHINES[machine]['cpu_model'])
                    self.assertEqual(report['build_cpus'], {'a': bench.MACHINES[machine]['cpu_model']})
                    self.assertEqual(report['preferences'], bench.PREFERENCES.splitlines())
                    self.assertEqual(report['workload'], 'rescan')
                    self.assertEqual(report['csv_timing_end'], 'first-shared-access-after-successful-save')
                    self.assertTrue(report['image_copy_verified'])
                    self.assertEqual(report['memory_sampling'], memory)
                    self.assertEqual(report['start_fixture_sha256'], bench.sha256(work / 'fixture'))
                    self.assertEqual(report['start_fixture_records_sha256'],
                                     bench.sha256(report_path.parent / sample['artifact_directory'] /
                                                  'control/starting-gameslist.records'))
                    self.assertEqual(sample['list_ready']['startup_rows'], 1)
                    saved = SAVED_HEADER.encode('ascii') + (work / 'fixture').read_bytes()
                    self.assertEqual(sample['csv_sha256'], hashlib.sha256(saved).hexdigest())
                    self.assertEqual('memory_low_water' in sample, memory)
                    self.assertEqual('memory_observations' in sample, memory)
                    if memory:
                        self.assertEqual(sample['memory_observations']['saved'],
                                         dict(eclock_ticks=(2 << 32) + 211, chip_free=900, fast_free=1900,
                                              offset_ticks=1, offset_seconds=1 / 709379,
                                              largest_chip=825, largest_fast=1650))
                    self.assertEqual(sample['attached_rows']['selected_index'], -1)
                    self.assertEqual(report['expected_csv_sha256'], bench.sha256(work / 'fixture'))
                    self.assertEqual(report['summary']['a']['median_list_ready_seconds'],
                                     sample['list_ready']['seconds'])

    def test_rescan_compares_a_csv_build_and_an_opaque_candidate(self):
        with ExitStack() as stack:
            work, boot = self.run_mock_benchmark(stack, 'a1200-68020', rescan=True, sample_memory=False)
            opaque = b'\x00\xffopaque fixture'
            (work / 'encoded').write_bytes(opaque)
            dump = bench.dump_records(RECORD_TOOL, work / 'fixture')
            tool = work / 'candidate-tool'
            tool.write_text(
                '#!/usr/bin/env python3\nfrom pathlib import Path\nimport sys\n'
                f'assert sys.argv[1] == "dump" and Path(sys.argv[2]).read_bytes() == {opaque!r}\n'
                f'sys.stdout.buffer.write({dump!r})\n',
                encoding='ascii',
            )
            tool.chmod(0o755)
            args = [*sys.argv, '--build', f'candidate={work / "probe"}',
                    '--storage', 'candidate', 'gameslist.bin', str(tool),
                    '--storage-fixture', 'candidate', str(work / 'encoded'),
                    '--same-records', 'a', 'candidate']

            for option, message in (('--expected-csv', 'known final records'),
                                    ('--same-records', 'one CSV and one encoded build')):
                index = args.index(option)
                end = index + (2 if option == '--expected-csv' else 3)
                with mock.patch.object(sys, 'argv', args[:index] + args[end:]), \
                        mock.patch.object(bench, 'boot_guest') as unqualified, \
                        redirect_stderr(io.StringIO()) as error, self.assertRaises(SystemExit):
                    bench.main()
                self.assertIn(message, error.getvalue())
                unqualified.assert_not_called()

            def boot_storage(template, disk, shared, *args, **kwargs):
                run = shared / 'run'
                script = run.read_text()
                if 'gameslist.bin' not in script:
                    return boot(template, disk, shared, *args, **kwargs)
                self.assertIn('scan-bench rescan 1 timing gameslist.bin >', script)
                self.assertIn('Copy SYS:ScanBench/gameslist.bin LauncherTest:saved.raw', script)
                self.assertEqual((shared / 'starting-gameslist.raw').read_bytes(), opaque)
                self.assertIn('ScanBench/gameslist.bin', smoke.disk_tool.call_args.args)
                self.assertEqual((shared / smoke.PREFERENCES_FILE).read_text(), bench.STORAGE_PREFERENCES)
                self.assertEqual((shared / 'repos.prefs').read_text(), 'BENCH:Games\n')
                self.assertFalse((shared / 'starting-locations').exists())
                (shared / 'scan.log').write_text(
                    self.FOCUS + self.MARKER.replace('900 1900', '0 0') + self.STARTED + self.COMMITTED +
                    self.READY.replace('2 200 0 1', '2 200 1 1') + self.ROWS
                )
                (shared / 'scan-rows.bin').write_bytes(self.CAPTURE)
                (shared / 'scan-phases.txt').write_text('frequency 709379\nscan 30 1\nsave 20 1\n')
                for name in ('saved.raw', 'at-marker.raw'):
                    (shared / name).write_bytes(opaque)
                (shared / 'versions.txt').write_text('Kickstart\n')
                (shared / 'volumes.txt').write_text('Mounted BENCH\n')

            with mock.patch.object(sys, 'argv', args), mock.patch.object(bench, 'boot_guest', side_effect=boot_storage):
                bench.main()
            report_path, = work.glob('scan-bench-*/report.json')
            report = json.loads(report_path.read_text())
            control, candidate = report['samples']
            self.assertEqual(control['records_sha256'], candidate['records_sha256'])
            self.assertNotEqual(control['csv_sha256'], candidate['saved_list_sha256'])
            self.assertNotIn('csv_sha256', candidate)
            self.assertEqual(report['build_storage']['candidate']['filename'], 'gameslist.bin')
            self.assertEqual(report['build_storage']['candidate']['preferences'],
                             bench.STORAGE_PREFERENCES.splitlines())
            self.assertNotIn('preferences', report['build_storage']['a'])
            artifacts = report_path.parent / candidate['artifact_directory'] / 'control'
            for stage in ('starting-gameslist', 'at-marker', 'saved'):
                self.assertEqual((artifacts / (stage + '.raw')).read_bytes(), opaque)
                self.assertEqual((artifacts / (stage + '.records')).read_bytes(), dump)

    def test_rescan_rejects_divergent_staged_records_before_preparing_the_image(self):
        with ExitStack() as stack:
            work, _ = self.run_mock_benchmark(stack, 'a1200-68020', rescan=True, sample_memory=False)
            opaque = b'\x00\xffopaque fixture'
            source = work / 'encoded'
            source.write_bytes(opaque)
            dump = bench.dump_records(RECORD_TOOL, work / 'fixture')
            different = dump.replace(b'\tUnknown\t', b'\tAdventure\t')
            self.assertNotEqual(different, dump)
            tool = work / 'candidate-tool'
            tool.write_text(
                '#!/usr/bin/env python3\nfrom pathlib import Path\nimport sys\n'
                'path = Path(sys.argv[2])\n'
                f'assert sys.argv[1] == "dump" and path.read_bytes() == {opaque!r}\n'
                f'sys.stdout.buffer.write({different!r} if path.name == "starting-gameslist.raw" else {dump!r})\n',
                encoding='ascii',
            )
            tool.chmod(0o755)
            args = sys.argv.copy()
            args += ['--storage', 'a', 'gameslist.bin', str(tool), '--storage-fixture', 'a', str(source)]
            with mock.patch.object(sys, 'argv', args), \
                    mock.patch.object(bench, 'prepare_image') as prepare, \
                    mock.patch.object(bench, 'boot_guest') as boot, \
                    self.assertRaisesRegex(ValueError, 'staged rescan fixture.*CSV reference records'):
                bench.main()
            prepare.assert_not_called()
            boot.assert_not_called()
            records, = work.glob('scan-bench-*/1-a/control/starting-gameslist.records')
            self.assertEqual(records.read_bytes(), different)
            self.assertEqual(records.with_suffix('.raw').read_bytes(), opaque)

    def test_changed_image_copy_fails_before_staging_and_cannot_be_resumed_as_complete(self):
        with ExitStack() as stack:
            work, boot = self.run_mock_benchmark(stack, 'a1200-68020', rescan=False, sample_memory=False)
            copy = shutil.copyfile

            def copy_changed_image(source, destination):
                if source == work / 'image':
                    source.write_bytes(b'changed since hashing')
                return copy(source, destination)

            with mock.patch.object(shutil, 'copyfile', side_effect=copy_changed_image), \
                    mock.patch.object(bench, 'boot_guest') as guest, \
                    self.assertRaisesRegex(RuntimeError, 'copied IDE image'):
                bench.main()
            bench.install_startup.assert_not_called()
            smoke.disk_tool.assert_not_called()
            guest.assert_not_called()
            report_path, = work.glob('scan-bench-*/report.json')
            self.assertEqual(json.loads(report_path.read_text())['samples'], [])

            (work / 'image').write_bytes(b'')
            with mock.patch.object(sys, 'argv', [*sys.argv, '--resume', str(report_path.parent)]), \
                    mock.patch.object(bench, 'boot_guest', side_effect=boot) as guest:
                bench.main()
            guest.assert_called_once()
            sample, = json.loads(report_path.read_text())['samples']
            self.assertEqual(sample['artifact_directory'], '1-a-retry2')

    def test_ready_scan_requires_focus_actual_attached_titles_and_empty_selection(self):
        for fault, exception, error in (
            ('focus', ValueError, 'focus acknowledgment'),
            ('selection', ValueError, 'empty selection'),
            ('title', RuntimeError, r'scan-rows\.bin row 1'),
        ):
            with self.subTest(fault=fault), ExitStack() as stack:
                _, boot = self.run_mock_benchmark(stack, 'a600-68000', rescan=False, sample_memory=False)

                def wrong_capture(template, disk, shared, *args, **kwargs):
                    boot(template, disk, shared, *args, **kwargs)
                    log = shared / 'scan.log'
                    if fault == 'focus':
                        log.write_text(log.read_text().replace('SCAN_FOCUS 7', 'SCAN_FOCUS 3'))
                    elif fault == 'selection':
                        log.write_text(log.read_text().replace('SCAN_ROWS 1 -1', 'SCAN_ROWS 1 0'))
                    else:
                        (shared / 'scan-rows.bin').write_bytes(self.CAPTURE.replace(b'Demo\0', b'Wrong\0'))

                with mock.patch.object(bench, 'boot_guest', side_effect=wrong_capture), \
                        self.assertRaisesRegex(exception, error):
                    bench.main()

    def test_report_finalization_runs_under_the_runner_lock(self):
        with ExitStack() as stack:
            _, boot = self.run_mock_benchmark(stack, 'a1200-68020', rescan=False, sample_memory=False)
            locked = False
            write_report = bench.write_report
            writes = []

            @contextmanager
            def lock():
                nonlocal locked
                locked = True
                try:
                    yield
                finally:
                    locked = False

            def check_report(output, report):
                self.assertTrue(locked)
                writes.append(report['status'])
                write_report(output, report)

            with mock.patch.object(smoke, 'runner_lock', lock), \
                    mock.patch.object(bench, 'write_report', side_effect=check_report), \
                    mock.patch.object(bench, 'boot_guest', side_effect=boot):
                bench.main()
            self.assertEqual(writes[-1], 'complete')

    def test_incomplete_sample_is_recorded_and_retried_from_a_fresh_directory(self):
        with ExitStack() as stack:
            work, boot = self.run_mock_benchmark(stack, 'a600-68000-constrained', rescan=False,
                                                 sample_memory=False)

            def missing_ready(template, disk, shared, *args, **kwargs):
                boot(template, disk, shared, *args, **kwargs)
                (shared / 'scan.log').write_text(
                    self.MARKER.replace('2000 900 1900', '0 0 0') + self.STARTED)

            with mock.patch.object(bench, 'boot_guest', side_effect=missing_ready):
                with self.assertRaisesRegex(ValueError, 'one scan-ready timing record'):
                    bench.main()
            report_path, = work.glob('scan-bench-*/report.json')
            incomplete = json.loads(report_path.read_text())
            self.assertEqual(incomplete['status'], 'incomplete')
            self.assertEqual(incomplete['samples'], [])
            self.assertNotIn('summary', incomplete)
            self.assertEqual(incomplete['active_sample']['artifact_directory'], '1-a')
            # Older reports could publish the active path before making its directory.
            first = report_path.parent / '1-a'
            shutil.rmtree(first)
            with mock.patch.object(sys, 'argv', [*sys.argv, '--resume', str(report_path.parent)]), \
                    mock.patch.object(bench, 'boot_guest', side_effect=boot):
                bench.main()
            complete = json.loads(report_path.read_text())
            self.assertEqual(complete['status'], 'complete')
            self.assertEqual(complete['incomplete_samples'], [incomplete['active_sample']])
            self.assertEqual(complete['samples'][0]['artifact_directory'], '1-a-retry2')
