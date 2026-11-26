"""Exercise scenario planning and staging without an emulator or compiler."""

import contextlib
import hashlib
import io
import json
from pathlib import Path
import tempfile
import unittest
from unittest import mock

import smoke


class ScenarioTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.work = Path(directory.name)
        self.shared = self.work / 'shared'
        self.shared.mkdir()

    def plans(self, *argv):
        return smoke.plan_scenarios(smoke.parse_options(argv))

    def test_native_row_workflows_stage_their_fixtures(self):
        for name in smoke.ROW_STEPS:
            with self.subTest(workflow=name):
                plan, = self.plans('--native', '--workflow', name)
                self.assertEqual(plan.driver, ('native-input', name))
                with mock.patch.object(smoke, 'disk_has') as disk_has:
                    smoke.check_guest_tools((plan,), self.work / 'baseline.hdf')
                disk_has.assert_not_called()

                shared = self.shared / name
                shared.mkdir()
                with mock.patch.object(smoke, 'stage_build', return_value=''), \
                     mock.patch.object(smoke, 'build_probe'), contextlib.redirect_stdout(io.StringIO()):
                    smoke.stage_test(shared, plan)
                self.assertEqual((shared / 'gameslist.csv').read_bytes(), plan.options.fixture.read_bytes())
                self.assertEqual((shared / 'rows.prefs').read_text(),
                                 'save_stats_on_exit=0\nhide_screenshots=1\n'
                                 f'filter_use_enter={int(name != "live-search")}\n')
                self.assertIn(' '.join(plan.driver), (shared / 'run').read_text())
                if name == 'genre':
                    self.assertEqual((shared / 'genres').read_bytes(),
                                     (smoke.TESTS / 'fixtures/genre-names.txt').read_bytes())
                if name == 'chipset':
                    game = shared / smoke.SCAN_DRAWER / 'Fixture Game'
                    self.assertTrue((game / 'Space Test.slave').is_file())
                    self.assertEqual((game / 'gamelaunch.data').read_text(), 'title=OCS Pilot\nchipset=CDTV\n')
                    self.assertFalse((shared / 'repos.prefs').exists())

    def test_search_suite_stages_one_build_and_preserves_each_case_before_reset(self):
        plan, = self.plans('--native', '--workflow', 'search-suite', '--fault', 'changed-fixture')
        self.assertEqual(plan.driver, ('native-input',))
        with mock.patch.object(smoke, 'stage_build', return_value='') as build, \
             mock.patch.object(smoke, 'build_probe') as probe:
            smoke.stage_test(self.shared, plan)
        build.assert_called_once_with(self.work / 'build', self.shared, plan)
        probe.assert_called_once_with(self.shared, 'native-input')

        script = (self.shared / 'run').read_text()
        steps = []
        for name, enter in (('live-search', 0), ('enter-search', 1)):
            case = self.shared / name
            self.assertEqual((case / 'original.csv').read_bytes(), plan.options.fixture.read_bytes())
            self.assertEqual((case / 'rows.prefs').read_text(),
                             'save_stats_on_exit=0\nhide_screenshots=1\n'
                             f'filter_use_enter={enter}\n')
            prefix = f'GameLaunchTest:{name}/'
            app = (case / 'run-native-app').read_text()
            self.assertEqual('C:Echo changed' in app, name == 'live-search')
            self.assertIn(f'C:Rename {prefix}app-result.tmp {prefix}app-result.txt', app)
            steps.extend((
                f'C:Copy {prefix}original.csv GameLaunchTest:gameslist.csv',
                f'C:Copy {prefix}rows.prefs ENVARC:gamelaunch.prefs',
                f'C:Run >NIL: Execute {prefix}run-native-app',
                f'GameLaunchTest:native-input {name} >{prefix}probe.log',
                f'IF NOT EXISTS {prefix}app-result.txt',
                f'C:Rename GameLaunchTest:rows.tsv {prefix}rows.tsv',
                f'C:Copy GameLaunchTest:gameslist.csv {prefix}gameslist.csv',
            ))
        offsets = [script.index(command) for command in steps]
        self.assertEqual(offsets, sorted(offsets))

    def test_search_suite_reports_changed_first_snapshot_after_second_case_passes(self):
        plan, = self.plans('--native', '--workflow', 'search-suite', '--fault', 'changed-fixture')
        original = plan.options.fixture.read_bytes()
        for name in ('live-search', 'enter-search'):
            case = self.shared / name
            case.mkdir()
            (case / 'original.csv').write_bytes(original)
            (case / 'gameslist.csv').write_bytes(original)
            for filename in ('result.txt', 'probe-result.txt', 'app-result.txt'):
                (case / filename).write_text('PASS\n')
            (case / 'rows.tsv').write_text(''.join(
                '\t'.join((stage, str(genre), str(chipset), str(len(titles)), *titles)) + '\n'
                for stage, (genre, chipset, titles) in smoke.ROW_STEPS[name].items()))
        (self.shared / 'result.txt').write_text('PASS\n')
        guest = mock.Mock()
        guest.wait.side_effect = lambda ready, *_args, **_kwargs: self.assertTrue(ready())
        changed = self.shared / 'live-search/gameslist.csv'
        with contextlib.redirect_stdout(io.StringIO()) as output:
            smoke.wait_for_guest(plan, self.shared, guest)
            changed.write_bytes(original + b'changed\n')
            with self.assertRaisesRegex(RuntimeError, 'live-search: Launcher modified the saved game list') as caught:
                smoke.wait_for_guest(plan, self.shared, guest)
            smoke.report_run(plan, self.work, self.shared, 'checkout', False, caught.exception, None)

        self.assertIn('PASS: GameLaunch matched all 6 enter-search states', output.getvalue())
        report = json.loads((self.work / 'result.json').read_text())
        self.assertEqual(report['outcome'], 'FAIL')
        self.assertEqual(report['error'], 'live-search: Launcher modified the saved game list')
        self.assertEqual(report['cases']['live-search']['outcome'], 'FAIL')
        self.assertEqual(report['cases']['enter-search']['outcome'], 'PASS')
        self.assertEqual(changed.read_bytes(), original + b'changed\n')
        self.assertEqual((self.shared / 'enter-search/gameslist.csv').read_bytes(), original)

    def test_search_suite_timeout_reports_last_guest_status_for_each_case(self):
        plan, = self.plans('--native', '--workflow', 'search-suite')
        for name, status in (('live-search', 'PASS'), ('enter-search', 'RUNNING')):
            case = self.shared / name
            case.mkdir()
            (case / 'result.txt').write_text(status + '\n')
        with contextlib.redirect_stdout(io.StringIO()):
            smoke.report_run(plan, self.work, self.shared, 'checkout', False, TimeoutError('timed out'), None)
        cases = json.loads((self.work / 'result.json').read_text())['cases']
        self.assertEqual(cases['live-search']['guest_status'], 'PASS')
        self.assertEqual(cases['enter-search']['guest_status'], 'RUNNING')
        self.assertEqual(cases['enter-search']['outcome'], 'INCOMPLETE')

    def test_native_rows_and_saved_list_required_before_guest_passes(self):
        plan, = self.plans('--native', '--workflow', 'hidden-view')
        saved = self.shared / 'gameslist.csv'
        original = plan.options.fixture.read_bytes()
        saved.write_bytes(original)
        (self.shared / 'result.txt').write_text('PASS\n')
        app_result = self.shared / 'app-result.txt'
        trace = self.shared / 'rows.tsv'
        hidden = 'hidden\t0\t0\t1\tDune Hidden\n'
        restored = 'restored\t0\t0\t3\tAlpha Mission\tDune II\tDune [1]\n'

        def check(marker_ready, *_args, **_kwargs):
            self.assertFalse(marker_ready())
            app_result.write_text('PASS\n')
            trace.write_text(hidden)
            with self.assertRaisesRegex(RuntimeError, 'restored: GameLaunch did not record a row list'):
                marker_ready()
            trace.write_text(hidden + restored.replace('Dune II\tDune [1]', 'Dune [1]\tDune II'))
            with self.assertRaisesRegex(RuntimeError, 'restored, row 2'):
                marker_ready()
            trace.write_text(hidden + restored)
            saved.write_bytes(original + b'changed')
            with self.assertRaisesRegex(RuntimeError, 'modified the saved game list'):
                marker_ready()
            saved.write_bytes(original)
            self.assertTrue(marker_ready())

        guest = mock.Mock()
        guest.wait.side_effect = check
        with contextlib.redirect_stdout(io.StringIO()) as output:
            smoke.wait_for_guest(plan, self.shared, guest)
        self.assertEqual(output.getvalue().splitlines(),
                         ['PASS: GameLaunch matched all 2 hidden-view states', 'Result: PASS'])

    def test_native_chipset_scan_checks_the_saved_list_and_staging(self):
        plan, = self.plans('--native', '--workflow', 'chipset')
        original = plan.options.fixture.read_bytes()
        before = self.shared / 'before-scan.csv'
        saved = self.shared / 'gameslist.csv'
        before.write_bytes(original)
        saved.write_bytes(original.replace(b';"OCS";', b';"CDTV";'))
        smoke.verify_saved_list(self.shared, plan.options)
        staging = self.shared / smoke.SAVED_LIST_UPDATE_DRAWER
        staging.mkdir()
        with self.assertRaisesRegex(RuntimeError, 'left its temporary save drawer'):
            smoke.verify_saved_list(self.shared, plan.options)
        staging.rmdir()
        saved.write_bytes(original)
        with self.assertRaisesRegex(RuntimeError, 'Saved scan results did not match'):
            smoke.verify_saved_list(self.shared, plan.options)
        before.write_bytes(original + b'changed')
        with self.assertRaisesRegex(RuntimeError, 'modified the saved game list before the chipset scan'):
            smoke.verify_saved_list(self.shared, plan.options)

    def test_real_repositories_scan_requires_every_slave_path(self):
        plan, = self.plans('--native', '--workflow', 'real-repositories')
        self.assertEqual(plan.driver, ('native-input', 'real-repositories'))
        paths = ['GameLaunchTest:First Repository/A/A.slave', 'GameLaunchTest:Second Repository/B/B.slave']

        def repositories(shared):
            (shared / 'expected-slaves.txt').write_text('\n'.join(paths) + '\n')

        with mock.patch.object(smoke, 'stage_build', return_value=''), mock.patch.object(smoke, 'build_probe'), \
             mock.patch.object(smoke, 'stage_real_repositories', side_effect=repositories) as stage, \
             contextlib.redirect_stdout(io.StringIO()):
            smoke.stage_test(self.shared, plan)
        stage.assert_called_once_with(self.shared)
        saved = self.shared / 'gameslist.csv'
        self.assertEqual(saved.read_bytes(), b'')
        self.assertIn('C:Copy GameLaunchTest:rows.prefs ENVARC:gamelaunch.prefs', (self.shared / 'run').read_text())

        rows = [f'0;"Game";"Unknown";"{path}";0;0;0;0;0;\n' for path in paths]
        saved.write_text(''.join(rows))
        with contextlib.redirect_stdout(io.StringIO()):
            smoke.verify_saved_list(self.shared, plan.options)
        saved.write_text(rows[0])
        with self.assertRaisesRegex(RuntimeError, '1 missing'):
            smoke.verify_saved_list(self.shared, plan.options)

    def test_exact_archive_staging_and_report(self):
        archive = self.work / 'release.lha'
        archive.write_bytes(b'prebuilt archive\x00')
        plan, = self.plans('--native', '--packaged', '--archive', str(archive), '--workflow', 'locale')
        self.assertEqual(plan.driver, ('native-input', 'locale'))
        with mock.patch.object(smoke, 'run') as command:
            extract = smoke.stage_build(self.work / 'build', self.shared, plan)
            command.assert_not_called()
        self.assertEqual((self.shared / 'GameLaunch.lha').read_bytes(), archive.read_bytes())
        self.assertIn('C:LhA x GameLaunchTest:GameLaunch.lha', extract)
        self.assertFalse((self.work / 'build').exists())
        (self.shared / 'version.txt').write_text('Kickstart 47.111, Workbench 47.4\n')
        drawer = self.shared / smoke.PACKAGE_DRAWER
        drawer.mkdir()
        (drawer / 'GameLaunch').write_bytes(b'extracted app')
        with contextlib.redirect_stdout(io.StringIO()):
            smoke.report_run(plan, self.work, self.shared, 'checkout', True, None, None)
        data = json.loads((self.work / 'result.json').read_text())
        self.assertEqual(data['archive_sha256'], hashlib.sha256(archive.read_bytes()).hexdigest())
        self.assertEqual(data['binary_sha256'], hashlib.sha256(b'extracted app').hexdigest())
        self.assertEqual(data['guest_version'], 'Kickstart 47.111, Workbench 47.4')
        self.assertEqual(data['checkout_revision'], 'checkout')
        self.assertIsNone(data['app_revision'])
        self.assertIsNone(data['native_source_dirty'])
        self.assertIsNone(data['source_sha256'])

    def test_packaged_launch_installs_its_list_after_extracting_the_exact_archive(self):
        archive = self.work / 'release.lha'
        archive.write_bytes(b'prebuilt archive')
        plan, = self.plans('--native', '--packaged', '--archive', str(archive), '--launch', 'whdload')
        self.assertEqual(plan.driver, ('native-input', 'packaged-launch', 'whdload'))
        def probe(shared, source):
            (shared / source).touch()

        with mock.patch.object(smoke, 'build_probe', side_effect=probe), contextlib.redirect_stdout(io.StringIO()):
            smoke.stage_test(self.shared, plan)
        script = (self.shared / 'run').read_text()
        copy = 'C:Copy GameLaunchTest:gameslist.csv GameLaunchTest:GameLaunch/gameslist.csv\n'
        self.assertLess(script.index('C:LhA x'), script.index(copy))
        self.assertLess(script.index(copy), script.index('C:Run'))

        drawer = self.shared / smoke.PACKAGE_DRAWER
        for name in ('GameLaunch', 'GameLaunch.000', 'GameLaunch.info', 'GameLaunch.guide', 'GameLaunch.iff',
                     'gameslist.csv', 'genres', 'LICENSE',
                     *(f'Catalogs/{language}/GameLaunch.catalog' for language in smoke.PACKAGE_CATALOGS.values())):
            member = drawer / name
            member.parent.mkdir(parents=True, exist_ok=True)
            member.touch()
        self.assertEqual(smoke.verify_package(self.shared, plan.options), drawer)
        (drawer / 'genres').unlink()
        with self.assertRaisesRegex(RuntimeError, 'Unexpected installed files'):
            smoke.verify_package(self.shared, plan.options)

    def test_game_edit_reopens_its_saved_output(self):
        edit, reopen = self.plans('--native', '--workflow', 'game-edit')
        self.assertEqual(edit.driver, ('native-input', 'game-edit'))
        self.assertEqual(reopen.driver, ('native-input', 'edit-reopen'))
        outputs = [self.work / name for name in ('edited', 'reopened')]
        with mock.patch.object(smoke, 'run_guest', side_effect=outputs) as run:
            smoke.run_plans((edit, reopen))
        self.assertEqual([call.args[0].options.fixture for call in run.call_args_list],
                         [edit.options.fixture, outputs[0] / 'gameslist.csv'])

    def test_scenario_failure_reports_passing_guest_members(self):
        args = smoke.parse_options(['--native', '--workflow', 'game-edit'])
        failure = RuntimeError('Reopen failed')

        def run_plans(_plans, members):
            members.extend(['run-aaaaaaaa', 'run-bbbbbbbb'])
            raise failure

        with mock.patch.object(smoke, 'BASE', self.work), \
             mock.patch.object(smoke, 'run_plans', side_effect=run_plans), \
             contextlib.redirect_stdout(io.StringIO()) as output:
            with self.assertRaisesRegex(RuntimeError, 'Reopen failed'):
                smoke.run_scenarios(args, smoke.plan_scenarios(args))
        report_path, = self.work.glob('scenario-game-edit-*/result.json')
        report = json.loads(report_path.read_text())
        self.assertEqual(report['kind'], 'scenario')
        self.assertEqual(report['outcome'], 'FAIL')
        self.assertEqual(report['error'], str(failure))
        self.assertEqual(report['members'], ['run-aaaaaaaa', 'run-bbbbbbbb'])
        self.assertEqual(json.loads(output.getvalue().split(' ', 1)[1]), report)

    def test_source_fingerprint_uses_names_and_contents(self):
        first = self.work / 'source'
        first.write_bytes(b'original')
        fingerprint = smoke.source_fingerprint(self.work)
        second = self.work / 'other-name'
        first.rename(second)
        self.assertNotEqual(smoke.source_fingerprint(self.work), fingerprint)
        second.rename(first)
        self.assertEqual(smoke.source_fingerprint(self.work), fingerprint)
        first.write_bytes(b'changed')
        self.assertNotEqual(smoke.source_fingerprint(self.work), fingerprint)
