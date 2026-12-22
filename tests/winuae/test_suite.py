import contextlib
import io
import os
from pathlib import Path
import tempfile
import unittest
from unittest import mock

import smoke
import suite


class SuiteTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.base = Path(directory.name)
        self.a600 = self.base / 'fast-a600'
        self.a600.mkdir()
        (self.a600 / 'baseline.uae').write_text('cpu_model=68000\n')

    def parse(self, *argv):
        return suite.parse_suite([*argv, '--a600-baseline', str(self.a600)])

    def test_full_set_covers_every_workflow(self):
        covered = {args.workflow for args in self.parse('full').values()}
        # These run inside core-suite and search-suite.
        covered |= {*smoke.CORE_CHECKS, *smoke.SEARCH_CHECKS}
        self.assertEqual(set(smoke.WORKFLOWS) - covered, set())

    def test_sets_and_names_combine_without_repeats(self):
        self.assertEqual(list(self.parse('sort', 'quick', 'settings')), ['sort', *suite.SETS['quick']])
        with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
            self.parse('unknown')

    def test_archive_and_a600_options_reach_only_their_cases(self):
        archive = self.base / 'release.lha'
        archive.touch()
        planned = self.parse('full', '--archive', str(archive))
        for name, args in planned.items():
            self.assertEqual(args.archive, archive if 'packaged' in name else None, name)
            self.assertEqual(args.native_cpu, '68000' if name.startswith('a600-') else None, name)

    def test_a600_cases_reject_another_cpu(self):
        (self.a600 / 'baseline.uae').write_text('cpu_model=68020\n')
        with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
            self.parse('a600-core-suite')

    def run_suite(self, run_scenarios, *argv, running=False):
        output = io.StringIO()
        with mock.patch.object(smoke, 'BASE', self.base), \
             mock.patch.object(smoke, 'check_prerequisites'), \
             mock.patch.object(smoke, 'winuae_is_running', return_value=running), \
             mock.patch.object(smoke, 'run_scenarios', side_effect=run_scenarios) as runs, \
             contextlib.redirect_stdout(output):
            status = suite.main([*argv, '--a600-baseline', str(self.a600)])
        return status, (next(self.base.glob('suite-*')) / 'summary.txt').read_text(), runs.call_count

    def test_no_case_starts_while_winuae_is_running(self):
        status, summary, runs = self.run_suite(None, 'settings', 'sort', running=True)
        self.assertEqual((status, runs), (1, 0))
        self.assertIn('0 passed, 2 failed', summary)
        self.assertRegex(summary, r'FAIL  sort .*WinUAE is already running')

    def test_failure_without_a_message_is_still_a_failure(self):
        status, summary, _ = self.run_suite(RuntimeError(), 'sort')
        self.assertEqual(status, 1)
        self.assertRegex(summary, r'FAIL  sort .*RuntimeError')

    def test_retention_keeps_every_input(self):
        baseline = self.base / 'run-00000002'
        self.a600.rename(baseline)
        self.a600 = baseline
        (baseline / smoke.RUN_MARKER).write_bytes(smoke.RUN_MARKER_CONTENT)
        os.utime(baseline / smoke.RUN_MARKER, (0, 0))
        self.run_suite(None, 'a600-core-suite')
        self.assertTrue(baseline.is_dir())

    def test_failure_is_reported_and_the_next_case_still_runs(self):
        run = self.base / 'run-00000001'
        run.mkdir()

        def run_scenarios(args, _plans):
            if args.workflow == 'settings':
                # The guest log arrives from a child process, below sys.stdout.
                os.write(1, f'Test artifacts: {run}\nFAIL: the dialog stayed open\n'.encode())
                raise RuntimeError('Amiga guest test failed')

        status, summary, _ = self.run_suite(run_scenarios, 'settings', 'sort')
        self.assertEqual(status, 1)
        self.assertRegex(summary, r'FAIL  settings .*run-00000001  the dialog stayed open')
        self.assertRegex(summary, r'PASS  sort ')
        self.assertIn('1 passed, 1 failed', summary)
        self.assertTrue((run / smoke.KEEP_MARKER).exists())
