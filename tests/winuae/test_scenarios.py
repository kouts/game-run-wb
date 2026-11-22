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

    def test_pinned_pair_stages_same_fixture(self):
        mui, native = self.plans('--compare', 'genre')
        self.assertEqual(mui.build.revision, smoke.MUI_REFERENCE)
        self.assertEqual(native.reference_revision, smoke.MUI_REFERENCE)
        self.assertEqual(mui.driver, ('native-input', 'mui-genre'))
        self.assertEqual(native.driver, ('native-input', 'native-genre'))
        self.assertEqual(mui.options.fixture, native.options.fixture)

        fixture = self.work / 'gameslist.csv'
        fixture.write_bytes(mui.options.fixture.read_bytes())
        fixture.with_name('genres').write_text('genre choices')
        for plan in (mui, native):
            shared = self.shared / plan.build.frontend
            shared.mkdir()
            with mock.patch.object(smoke, 'stage_build', return_value=''), \
                 mock.patch.object(smoke, 'build_probe'), contextlib.redirect_stdout(io.StringIO()):
                smoke.stage_test(shared, plan.with_fixture(fixture))
            self.assertEqual((shared / 'gameslist.csv').read_bytes(), fixture.read_bytes())
            self.assertEqual((shared / 'genres').read_text(), 'genre choices')
            self.assertIn(' '.join(plan.driver), (shared / 'run').read_text())

    def test_exact_archive_staging_and_report(self):
        archive = self.work / 'release.lha'
        archive.write_bytes(b'prebuilt archive\x00')
        plan, = self.plans('--native', '--packaged', '--archive', str(archive), '--workflow', 'locale')
        self.assertEqual(plan.driver, ('native-input', 'locale'))
        with mock.patch.object(smoke, 'run') as command:
            extract = smoke.stage_build(self.work / 'build', self.shared, plan)
            command.assert_not_called()
        self.assertEqual((self.shared / 'iGame-68K.lha').read_bytes(), archive.read_bytes())
        self.assertIn('C:LhA x IGAMETEST:iGame-68K.lha', extract)
        self.assertFalse((self.work / 'build').exists())
        (self.shared / 'version.txt').write_text('Kickstart 47.111, Workbench 47.4\n')
        drawer = self.shared / smoke.PACKAGE_DRAWER
        drawer.mkdir()
        (drawer / 'iGame').write_bytes(b'extracted app')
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

    def test_upgrade_stages_previous_release_output_with_same_archive(self):
        archive = self.work / 'release.lha'
        archive.touch()
        mui, native = self.plans('--previous-release', '--packaged', '--archive', str(archive))
        self.assertEqual(mui.build.revision, smoke.PREVIOUS_RELEASE)
        self.assertIsNone(mui.build.archive)
        self.assertEqual(mui.driver, ('native-input', 'mui-scan'))
        self.assertEqual(native.driver, ('native-input', 'legacy-load'))
        self.assertEqual(native.reference_revision, smoke.PREVIOUS_RELEASE)
        self.assertEqual(native.build.archive, archive)
        self.assertEqual(native.fixture_from, 0)

        legacy = self.work / 'legacy'
        legacy.mkdir()
        for name in ('gameslist.csv', 'igame.prefs', 'repos.prefs', 'genres'):
            (legacy / name).write_text(f'legacy {name}\n')
        with mock.patch.object(smoke, 'build_probe'), contextlib.redirect_stdout(io.StringIO()):
            smoke.stage_test(self.shared, native.with_fixture(legacy / 'gameslist.csv'))
        for original in legacy.iterdir():
            self.assertEqual((self.shared / original.name).read_bytes(), original.read_bytes())
        script = (self.shared / 'run').read_text()
        self.assertLess(script.index('C:LhA x'), script.index('C:Copy IGAMETEST:gameslist.csv'))
        self.assertIn('IGAMETEST:native-input legacy-load', script)

    def test_scenario_failure_reports_passing_guest_members(self):
        args = smoke.parse_options(['--compare', 'preview'])
        failure = RuntimeError('Guest versions differ')

        def compare(_args, _plans, _work, members):
            members.extend(['run-aaaaaaaa', 'run-bbbbbbbb'])
            raise failure

        with mock.patch.object(smoke, 'BASE', self.work), \
             mock.patch.object(smoke, 'run_group', side_effect=compare), \
             contextlib.redirect_stdout(io.StringIO()) as output:
            with self.assertRaisesRegex(RuntimeError, 'Guest versions differ'):
                smoke.run_scenarios(args, smoke.plan_scenarios(args))
        report_path, = self.work.glob('parity-preview-*/result.json')
        report = json.loads(report_path.read_text())
        self.assertEqual(report['kind'], 'scenario')
        self.assertEqual(report['outcome'], 'FAIL')
        self.assertEqual(report['error'], str(failure))
        self.assertEqual(report['members'], ['run-aaaaaaaa', 'run-bbbbbbbb'])
        self.assertEqual(report['reference_revision'], smoke.MUI_REFERENCE)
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
