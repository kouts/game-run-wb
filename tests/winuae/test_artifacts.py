#!/usr/bin/env python3
"""Host-only checks for disposable WinUAE artifact handling."""
import contextlib
import fcntl
import io
import json
import os
from pathlib import Path
import shutil
import tempfile
import time
import unittest
from unittest import mock

import smoke


class ArtifactTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.base = Path(self.temp.name)
        self.patch = mock.patch.object(smoke, 'BASE', self.base)
        self.patch.start()
        self.addCleanup(self.patch.stop)
        self.windows = mock.patch.object(smoke, 'windows_path', return_value=r'C:\tests')
        self.windows.start()
        self.addCleanup(self.windows.stop)

    def owned(self, name, age=10):
        path = self.base / name
        path.mkdir()
        marker = path / smoke.RUN_MARKER
        marker.write_bytes(smoke.RUN_MARKER_CONTENT)
        stamp = time.time() - age * 86400
        os.utime(marker, (stamp, stamp))
        return path

    def test_prune_preview_cutoff_and_delete_scope(self):
        old = self.owned('run-abcdefgh')
        recent = self.owned('run-qrstuvwx', age=1)
        kept = self.owned('run-12345670')
        (kept / smoke.KEEP_MARKER).touch()
        bytes_to_remove = (old / smoke.RUN_MARKER).stat().st_blocks * 512
        unknown = self.base / 'run-12345678'
        unknown.mkdir()
        manual = self.base / 'manual'
        manual.mkdir()
        baseline = self.base / 'baseline.hdf'
        baseline.write_text('baseline')
        symlink = self.base / 'run-12345679'
        symlink.symlink_to(old, target_is_directory=True)
        with mock.patch.object(smoke, 'powershell', return_value='') as ps:
            output = io.StringIO()
            with contextlib.redirect_stdout(output):
                smoke.prune_runs(['--days', '7'])
            self.assertIn(str(old), output.getvalue())
            self.assertNotIn(str(recent), output.getvalue())
            self.assertNotIn(str(kept), output.getvalue())
            self.assertIn(f'1 WinUAE run(s) eligible for removal ({bytes_to_remove} allocated bytes)',
                          output.getvalue())
            self.assertTrue(old.exists())
            ps.assert_not_called()
            preview_kept = io.StringIO()
            with contextlib.redirect_stdout(preview_kept):
                smoke.prune_runs(['--days', '7', '--include-kept'])
            self.assertIn(str(kept), preview_kept.getvalue())
            with contextlib.redirect_stdout(io.StringIO()):
                smoke.prune_runs(['--days', '7', '--delete'])
        self.assertFalse(old.exists())
        for path in (recent, kept, unknown, manual, baseline):
            self.assertTrue(path.exists())
        self.assertTrue(symlink.is_symlink())

    def test_active_emulator_and_runner_lock_block_deletion(self):
        run = self.owned('run-abcdefgh')
        with mock.patch.object(smoke, 'powershell', return_value='RUNNING'):
            with self.assertRaisesRegex(RuntimeError, 'Close WinUAE'):
                smoke.prune_runs(['--delete'])
        with (self.base / '.smoke.lock').open('a') as lock:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
            with self.assertRaisesRegex(RuntimeError, 'Another WinUAE'):
                smoke.prune_runs(['--delete'])
        self.assertTrue(run.exists())

    def test_automatic_retention_limits_age_and_count(self):
        latest = self.owned('run-abcdefgh', age=1)
        recent = self.owned('run-ijklmnop', age=2)
        overflow = self.owned('run-qrstuvwx', age=3)
        expired = self.owned('run-12345678', age=10)
        kept = self.owned('run-12345679', age=6)
        (kept / smoke.KEEP_MARKER).touch()
        protected = self.owned('run-12345670', age=12)
        fixture = protected / 'shared' / smoke.SNAPSHOT_FILE
        alias = self.base / 'alias'
        alias.symlink_to(self.base, target_is_directory=True)
        with mock.patch.object(smoke, 'BASE', alias), \
             mock.patch.object(smoke, 'RUN_RETENTION_LIMIT', 2), \
             mock.patch.object(smoke, 'powershell', return_value=''), \
             contextlib.redirect_stdout(io.StringIO()):
            smoke.remove_old_runs([fixture])
        self.assertTrue(latest.exists())
        self.assertTrue(recent.exists())
        self.assertFalse(overflow.exists())
        self.assertFalse(expired.exists())
        self.assertTrue(kept.exists())
        self.assertTrue(protected.exists())

    def test_retention_bounds_each_run_kind_and_debug_copies(self):
        for prefix in ('ui-bench', 'scan-bench', 'scan-ide-calibration', 'scenario-game-edit'):
            with self.subTest(prefix=prefix):
                self.owned(f'{prefix}-00000000', age=10)
                self.owned(f'{prefix}-00000001', age=3)
                self.owned(f'{prefix}-00000002', age=2)
                self.owned(f'{prefix}-00000003', age=1)
                for suffix, age in (('04', 8), ('05', 4), ('06', 2), ('07', 1)):
                    (self.owned(f'{prefix}-000000{suffix}', age=age) / smoke.KEEP_MARKER).touch()
        unknown = self.base / 'ui-bench-00000008'
        unknown.mkdir()
        with mock.patch.object(smoke, 'RUN_RETENTION_LIMIT', 2), \
             mock.patch.object(smoke, 'UI_BENCH_RETENTION_LIMIT', 2), \
             mock.patch.object(smoke, 'winuae_is_running', return_value=False), \
             contextlib.redirect_stdout(io.StringIO()):
            smoke.remove_old_runs()
        for prefix in ('ui-bench', 'scan-bench', 'scan-ide-calibration', 'scenario-game-edit'):
            self.assertEqual({path.name.rsplit('-', 1)[1] for path in self.base.glob(f'{prefix}-*')},
                             {'00000002', '00000003', '00000006', '00000007'} |
                             ({'00000008'} if prefix == 'ui-bench' else set()))

    def check_scenario_retention(self, failure=None):
        xdftool = self.base / 'xdftool'
        for path in (xdftool, self.base / 'baseline.hdf', self.base / 'baseline.uae'):
            path.touch()
        oldest = self.owned('run-00000000', age=6)
        for index in range(1, 5):
            self.owned(f'run-{index:08}', age=1)

        def run_scenario(args, plans):
            self.assertTrue(oldest.exists())
            self.owned('run-00000005', age=0)
            if failure:
                raise failure

        with mock.patch.object(smoke.sys, 'argv', ['smoke.py']), \
             mock.patch.object(smoke, 'XDFTOOL', xdftool), \
             mock.patch.object(smoke, 'check_guest_tools'), \
             mock.patch.object(smoke, 'run_scenarios', side_effect=run_scenario), \
             mock.patch.object(smoke, 'powershell', return_value=''), \
             contextlib.redirect_stdout(io.StringIO()):
            if failure:
                with self.assertRaisesRegex(RuntimeError, 'scenario failed'):
                    smoke.main()
            else:
                smoke.main()
        expected = {f'run-{index:08}' for index in range(1, 6)}
        self.assertEqual({path.name for path in self.base.glob('run-*')}, expected)

    def test_prunes_after_successful_scenario(self):
        self.check_scenario_retention()

    def test_prunes_after_failed_scenario(self):
        self.check_scenario_retention(RuntimeError('scenario failed'))

    def test_choice_locales_keeps_all_six_debug_guests_until_the_next_run(self):
        for index in range(6):
            (self.owned(f'run-{index:08}', age=1) / smoke.KEEP_MARKER).touch()
        with mock.patch.object(smoke, 'winuae_is_running', return_value=False), \
             contextlib.redirect_stdout(io.StringIO()):
            smoke.remove_old_runs(minimum_runs=6)
            self.assertEqual(len(list(self.base.glob('run-*'))), 6)
            smoke.remove_old_runs()
            self.assertEqual(len(list(self.base.glob('run-*'))), 5)

    def guest(self, *, keep=False, workflow=None, stage_error=None, launch_error=None,
              wait_error=None, stop_error=None, early_exit=False):
        argv = ['--native', '--workflow', workflow] if workflow else []
        if keep:
            argv.append('--keep-artifacts')
        plan = smoke.plan_scenarios(smoke.parse_options(argv))[0]
        events = []
        self.guest_stdout = io.StringIO()
        self.guest_stderr = io.StringIO()
        wait_for_guest = smoke.wait_for_guest

        def prepare(args, work, shared):
            (work / 'test.hdf').write_text('disk')
            (work / 'build').mkdir()
            (shared / 'probe.log').write_text('evidence')
            if workflow == 'real-repositories':
                for name in smoke.REAL_REPOSITORIES:
                    (shared / name).mkdir()
                    (shared / name / 'game.slave').touch()
                (shared / 'expected-slaves.txt').write_text('evidence')
            if stage_error:
                raise stage_error
            return 'config'

        def launch(config):
            if launch_error:
                raise launch_error
            return 'identity'
        def wait(plan, shared, guest):
            if wait_error:
                raise wait_error
            if early_exit:
                return wait_for_guest(plan, shared, guest)
            return 'PASS'
        def stop(identity):
            work = next(self.base.glob('run-*'))
            self.assertTrue((work / 'test.hdf').exists())
            self.assertTrue((work / 'build').exists())
            events.append('stopped')
            if stop_error:
                raise stop_error
        with mock.patch.object(smoke, 'prepare_guest', side_effect=prepare), \
             mock.patch.object(smoke, 'launch_guest', side_effect=launch), \
             mock.patch.object(smoke, 'wait_for_guest', side_effect=wait), \
             mock.patch.object(smoke, 'stop_guest', side_effect=stop), \
             mock.patch.object(smoke, 'verify_guest_result'), \
             contextlib.redirect_stdout(self.guest_stdout), contextlib.redirect_stderr(self.guest_stderr):
            try:
                smoke.run_guest(plan)
            except BaseException as exc:
                error = exc
            else:
                error = None
        work = next(self.base.glob('run-*'))
        self.assertEqual((work / 'shared/probe.log').read_text(), 'evidence')
        report = json.loads((work / 'result.json').read_text())
        self.assertEqual(report['run_id'], work.name)
        self.assertEqual(report['artifacts'], str(work))
        self.assertEqual(report['outcome'], 'FAIL' if error is not None else 'PASS')
        self.assertEqual(report['error'], str(error) if error is not None else None)
        line, = [line for line in self.guest_stdout.getvalue().splitlines()
                 if line.startswith('RUN_RESULT ')]
        self.assertEqual(json.loads(line.split(' ', 1)[1]), report)
        return work, events, error

    def test_pass_cleans_after_stop_and_keeps_logs(self):
        work, events, error = self.guest()
        self.assertIsNone(error)
        self.assertEqual(events, ['stopped'])
        self.assertFalse((work / 'test.hdf').exists())
        self.assertFalse((work / 'build').exists())

    def test_keep_artifacts(self):
        work, events, error = self.guest(keep=True)
        self.assertIsNone(error)
        self.assertEqual(events, ['stopped'])
        self.assertTrue((work / 'test.hdf').exists())
        self.assertTrue((work / 'build').exists())
        self.assertTrue((work / smoke.KEEP_MARKER).is_file())

    def test_failed_staging_cleans(self):
        work, events, error = self.guest(stage_error=RuntimeError('stage'))
        self.assertEqual(str(error), 'stage')
        self.assertEqual(events, [])
        self.assertFalse((work / 'test.hdf').exists())
        self.assertFalse((work / 'build').exists())

    def test_failed_guest_and_interrupt_stop_and_clean(self):
        for failure in (RuntimeError('guest'), KeyboardInterrupt(), SystemExit(143)):
            with self.subTest(failure=type(failure).__name__):
                work, events, error = self.guest(wait_error=failure)
                self.assertIs(error, failure)
                self.assertEqual(events, ['stopped'])
                self.assertFalse((work / 'test.hdf').exists())
                self.assertFalse((work / 'build').exists())
                shutil.rmtree(work)

    def test_early_exit_still_confirms_shutdown_before_removing_the_disk(self):
        with mock.patch.object(smoke, 'powershell', return_value='') as probe:
            work, events, error = self.guest(early_exit=True)
        self.assertEqual(str(error), 'WinUAE exited before the guest test completed')
        probe.assert_called_once_with('identity { "RUNNING" }; exit 0')
        self.assertEqual(events, ['stopped'])
        self.assertFalse((work / 'test.hdf').exists())

    def test_real_repository_copies_are_disposable(self):
        work, events, error = self.guest(workflow='real-repositories')
        self.assertIsNone(error)
        self.assertEqual(events, ['stopped'])
        shared = work / 'shared'
        self.assertEqual((shared / 'expected-slaves.txt').read_text(), 'evidence')
        for name in smoke.REAL_REPOSITORIES:
            self.assertFalse((shared / name).exists())

    def test_unknown_launch_identity_retains_data(self):
        failure = RuntimeError('identity')
        work, events, error = self.guest(launch_error=failure)
        self.assertIs(error, failure)
        self.assertEqual(events, [])
        self.assertTrue((work / 'test.hdf').exists())
        self.assertTrue((work / 'build').exists())
        self.assertTrue((work / smoke.KEEP_MARKER).is_file())

    def test_stop_failure_retains_data(self):
        failure = RuntimeError('stop')
        work, events, error = self.guest(stop_error=failure)
        self.assertIs(error, failure)
        self.assertEqual(events, ['stopped'])
        self.assertTrue((work / 'test.hdf').exists())
        self.assertTrue((work / smoke.KEEP_MARKER).is_file())
        self.assertIn('could not finish cleanup', self.guest_stderr.getvalue())
        self.assertTrue((work / 'build').exists())

    def test_cleanup_error_preserves_guest_failure(self):
        failure = RuntimeError('guest')
        work, events, error = self.guest(wait_error=failure, stop_error=RuntimeError('stop'))
        self.assertIs(error, failure)
        self.assertEqual(events, ['stopped'])
        self.assertTrue((work / 'test.hdf').exists())
        self.assertEqual(json.loads((work / 'result.json').read_text())['cleanup_error'], 'stop')

    def test_disk_delete_failure_keeps_pass_result(self):
        with mock.patch.object(smoke, 'discard_run_data', side_effect=PermissionError('disk')):
            work, events, error = self.guest()
        self.assertIsNone(error)
        self.assertEqual(events, ['stopped'])
        self.assertTrue((work / 'test.hdf').exists())
        self.assertIn('could not finish cleanup', self.guest_stderr.getvalue())

    def test_core_suite_checks_each_app_exit(self):
        shared = self.base / 'shared'
        shared.mkdir()
        fixture = self.base / 'fixture.csv'
        fixture.write_bytes(smoke.EMPTY_LIBRARY)
        (shared / smoke.SNAPSHOT_FILE).write_bytes(smoke.encode_snapshot(fixture.read_bytes()))
        (shared / 'result.txt').write_text('PASS\n')
        for check in smoke.CORE_CHECKS:
            (shared / f'{check}-app-result.txt').write_text('PASS\n')
        plan, = smoke.plan_scenarios(smoke.parse_options(
            ['--native', '--workflow', 'core-suite', '--fixture', str(fixture)]))
        guest = smoke.GuestProcess(self.base)
        with mock.patch.object(smoke, 'powershell') as ps, contextlib.redirect_stdout(io.StringIO()):
            smoke.verify_guest_result(plan, shared, smoke.wait_for_guest(plan, shared, guest))
            (shared / 'window-app-result.txt').write_text('FAIL\n')
            with self.assertRaisesRegex(RuntimeError, 'failure status during the window check'):
                smoke.verify_guest_result(plan, shared, smoke.wait_for_guest(plan, shared, guest))
            ps.assert_not_called()


if __name__ == '__main__':
    unittest.main()
