"""Exercise scenario planning and staging without an emulator or compiler."""

import contextlib
import csv
import hashlib
import io
import re
import json
from pathlib import Path
import shutil
import tempfile
import unittest
from unittest import mock

import benchmark_rows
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

    def test_metadata_import_fixture_uses_the_mrv2k_columns(self):
        fixture = Path(smoke.ROOT / 'tests/winuae/fixtures/metadata-import.csv')
        with fixture.open(encoding='latin-1', newline='') as source:
            rows = list(csv.reader(source, delimiter=';', strict=True))
        self.assertEqual(len(rows), 12)
        self.assertTrue(all(len(row) == 32 for row in rows))
        self.assertEqual(
            [(row[0], row[4], row[5], row[6], row[8], row[10], row[11]) for row in rows[:3]],
            [
                ('Abandoned Places', 'Adventure / 3D', 'Electronic Zoo', 'ArtGame', '1992', '2', 'AGA'),
                ('Publisher Solo', 'Action / Carnival', 'Publisher Co', '', '1990', '1', 'ECS'),
                ('Developer Solo', 'Adventure / Action', '', 'Developer Studio', '1994', '4', 'AGA'),
            ],
        )
        self.assertEqual(
            [(row[20], row[14], row[16]) for row in rows],
            [
                ('AbandonedPlaces_v1.3_1000.lha', 'AbandonedPlaces', 'AbandonedPlaces.slave'),
                ('PublisherSolo_v1.0_1000.lha', 'PublisherSolo', 'Run.slave'),
                ('DeveloperSolo_v1.0_1000.lha', 'DeveloperSolo', 'Run.slave'),
                ('UnknownValues_v1.0_1000.lha', 'UnknownValues', 'Run.slave'),
                ('Agony_v2.1_0960.lha', 'Agony', 'Agony.slave'),
                ('ChuckRock_v1.2_0767.lha', 'ChuckRock', 'ChuckRock.slave'),
                ('Superfrog_v1.7_0035.lha', 'Superfrog', 'Superfrog.slave'),
                ('Twin_v1.0_0001.lha', 'Twin', 'Twin.slave'),
                ('Twin_v1.1_0002.lha', 'Twin', 'Twin.slave'),
                ('AddamsFamily_v1.4_BETA_0419.lha', 'AddamsFamily', 'AddamsFamily.Slave'),
                ('AddamsFamily_v1.3_0419.lha', 'AddamsFamily', 'AddamsFamily.Slave'),
                ('3DGalax_v1.0_1085.lha', '3DGalax', '3DGalax.Slave'),
            ],
        )
        self.assertEqual((rows[3][8], rows[3][10]), ('19xx', '0'))
        self.assertEqual([(row[0], row[4], row[5], row[6], row[8], row[10], row[11]) for row in rows[-3:-1]],
                         [('Addams Family (Beta)', 'Platform / Action', 'Ocean Software', 'Ocean Software', '1992', '1', 'ECS'),
                          ('Addams Family, The', 'Platform / Action', 'Ocean Software', 'Ocean Software', '1992', '1', 'ECS')])
        twin = rows[7:9]
        self.assertEqual([(row[14], row[16]) for row in twin], [('Twin', 'Twin.slave'), ('Twin', 'Twin.slave')])
        self.assertNotEqual(twin[0][0], twin[1][0])
        self.assertNotEqual(twin[0][4], twin[1][4])
        self.assertNotEqual(twin[0][8], twin[1][8])
        self.assertNotEqual(twin[0][10], twin[1][10])
        self.assertEqual((twin[0][5], twin[1][5], twin[0][11], twin[1][11]),
                         ('Twin Co', 'Twin Co', 'OCS', 'OCS'))
        self.assertEqual(rows[0][20], 'AbandonedPlaces_v1.3_1000.lha')
        snapshot = Path(smoke.ROOT / 'tests/winuae/fixtures/metadata-import-gameslist.csv').read_text()
        self.assertIn('LauncherTest:A/AddamsFamily/AddamsFamily.Slave', snapshot)
        self.assertIn('LauncherTest:0_9/3DGalax/3DGalax.Slave', snapshot)
        self.assertEqual((rows[-1][0], rows[-1][14], rows[-1][16], rows[-1][20]),
                         ('3D Galax', '3DGalax', '3DGalax.Slave', '3DGalax_v1.0_1085.lha'))

    def test_metadata_import_workflows_plan_the_synthetic_library(self):
        for workflow in ('metadata-import', 'metadata-import-one'):
            with self.subTest(workflow=workflow):
                plan, = self.plans('--native', '--workflow', workflow)
                self.assertEqual(plan.fixture_from, None)
                self.assertEqual(plan.options.fixture.name, 'metadata-import-gameslist.csv')
                self.assertEqual(plan.driver, ('native-input', workflow))

    def test_metadata_import_instrumentation_matches_current_native_sources(self):
        build = self.work / 'metadata-build'
        source = build / 'src'
        source.mkdir(parents=True)
        for name in ('native_main.c', 'native_game_edit.c'):
            shutil.copyfile(smoke.ROOT / 'src' / name, source / name)
        smoke.instrument_metadata_import(build)
        smoke.instrument_game_edit(build, 'metadata-import')
        main_text = (source / 'native_main.c').read_text(encoding='utf-8')
        editor_text = (source / 'native_game_edit.c').read_text(encoding='utf-8')
        self.assertIn('metadata-import-results.txt', main_text)
        self.assertIn('publisher, developer, yearField', editor_text)

    def test_game_data_backup_workflows_plan_their_libraries(self):
        for workflow in ('game-data-backup', 'game-data-backup-empty'):
            with self.subTest(workflow=workflow):
                plan, = self.plans('--native', '--workflow', workflow)
                self.assertEqual(plan.options.fixture.name, f'{workflow}-gameslist.csv')
                self.assertEqual(plan.driver, ('native-input', workflow))

    def test_game_data_backup_instrumentation_matches_current_native_source(self):
        build = self.work / 'backup-build'
        source = build / 'src'
        source.mkdir(parents=True)
        shutil.copyfile(smoke.ROOT / 'src/native_main.c', source / 'native_main.c')
        smoke.instrument_game_data_backup(build)
        text = (source / 'native_main.c').read_text(encoding='utf-8')
        self.assertEqual(text.count('game-data-backup-results.txt'), 2)

    def test_game_data_backup_verification_requires_marker_rows_and_messages(self):
        args = smoke.parse_options(['--native', '--workflow', 'game-data-backup'])
        snapshots = self.shared / smoke.LIBRARY_SNAPSHOTS
        snapshots.mkdir()
        library = (smoke.TESTS / 'fixtures/game-data-backup-gameslist.csv').read_bytes()
        for stage in ('before', 'backup-cancel', 'backup-refused'):
            smoke.smoke_snapshot(self.shared, stage).write_bytes(library)
        (snapshots / 'saves.log').touch()
        (self.shared / smoke.SNAPSHOT_FILE).write_bytes(library)
        rows = library.split(b'\n@\n', 1)[1]
        backup = self.shared / smoke.GAME_DATA_BACKUP_FILENAME
        backup.write_bytes(smoke.GAME_DATA_BACKUP_MARKER + rows)
        failed = 'Could not write the game data backup.'
        (self.shared / smoke.GAME_DATA_BACKUP_RESULTS).write_text(
            f'Backed up 4 games.\n{failed}\n{failed}\n{failed}\n', encoding='ascii')
        smoke.verify_game_data_backup(self.shared, args)
        backup.write_bytes(library)
        with self.assertRaisesRegex(RuntimeError, 'backup bytes'):
            smoke.verify_game_data_backup(self.shared, args)

    def test_empty_game_data_backup_requires_the_saved_list_to_stay_absent(self):
        args = smoke.parse_options(['--native', '--workflow', 'game-data-backup-empty'])
        snapshots = self.shared / smoke.LIBRARY_SNAPSHOTS
        snapshots.mkdir()
        library = (smoke.TESTS / 'fixtures/game-data-backup-empty-gameslist.csv').read_bytes()
        for stage in ('before', 'backup-cancel'):
            smoke.smoke_snapshot(self.shared, stage).write_bytes(library)
        (snapshots / 'saves.log').touch()
        (self.shared / smoke.GAME_DATA_BACKUP_FILENAME).write_bytes(smoke.GAME_DATA_BACKUP_MARKER)
        failed = 'Could not write the game data backup.'
        (self.shared / smoke.GAME_DATA_BACKUP_RESULTS).write_text(
            f'Backed up 0 games.\n{failed}\n{failed}\nBacked up 0 games.\nBacked up 0 games.\n{failed}\n',
            encoding='ascii')
        smoke.verify_game_data_backup(self.shared, args)
        (self.shared / 'Games_Data.SNAPSHOT').write_bytes(smoke.GAME_DATA_BACKUP_MARKER)
        with self.assertRaisesRegex(RuntimeError, 'absent saved game list'):
            smoke.verify_game_data_backup(self.shared, args)

    def test_game_data_restore_workflow_plans_its_library(self):
        plan, = self.plans('--native', '--workflow', 'game-data-restore')
        self.assertEqual(plan.options.fixture.name, 'game-data-restore-gameslist.csv')
        self.assertEqual(plan.driver, ('native-input', 'game-data-restore'))

    def test_game_data_restore_instrumentation_matches_current_native_source(self):
        build = self.work / 'restore-build'
        source = build / 'src'
        source.mkdir(parents=True)
        shutil.copyfile(smoke.ROOT / 'src/native_main.c', source / 'native_main.c')
        smoke.instrument_game_data_restore(build)
        text = (source / 'native_main.c').read_text(encoding='utf-8')
        self.assertEqual(text.count('game-data-restore-results.txt'), 2)

    def test_game_data_restore_verification_requires_exact_saves_bytes_and_messages(self):
        args = smoke.parse_options(['--native', '--workflow', 'game-data-restore'])
        snapshots = self.shared / smoke.LIBRARY_SNAPSHOTS
        snapshots.mkdir()
        fixtures = smoke.TESTS / 'fixtures'
        library = (fixtures / 'game-data-restore-gameslist.csv').read_bytes()
        restored = (fixtures / 'game-data-restore-expected.csv').read_bytes()
        extra = restored.replace(b'"";"Unknown";"";"";0;0;"";"Gamma";"LauncherTest:A/Gamma_v1/G/G.slave";0;0;0;',
                                 b'"";"Racing";"";"";0;0;"";"Gamma";"LauncherTest:A/Gamma_v1/G/G.slave";0;0;1;')
        for stage in ('before', 'restore-cancel', 'restore-wrong', 'restore-broken'):
            smoke.smoke_snapshot(self.shared, stage).write_bytes(library)
        for stage in ('restore-first', 'restore-repeat', 'restore-reopen'):
            smoke.smoke_snapshot(self.shared, stage).write_bytes(restored)
        smoke.smoke_snapshot(self.shared, 'restore-extra').write_bytes(extra)
        (self.shared / smoke.SNAPSHOT_FILE).write_bytes(extra)
        (snapshots / 'saves.log').write_bytes(b'SS')
        (self.shared / 'restore-first-app-result.txt').write_text('PASS\n', encoding='ascii')
        failed = 'Could not read the game data backup.'
        (self.shared / smoke.GAME_DATA_RESTORE_RESULTS).write_text(
            f'{failed}\n{failed}\nUpdated 5 games.\nNo games updated.\nNo games updated.\nUpdated 1 game.\n',
            encoding='ascii')
        smoke.verify_game_data_restore(self.shared, args)
        (snapshots / 'saves.log').write_bytes(b'SSS')
        with self.assertRaisesRegex(RuntimeError, 'exactly once'):
            smoke.verify_game_data_restore(self.shared, args)
        (snapshots / 'saves.log').write_bytes(b'SS')
        smoke.smoke_snapshot(self.shared, 'restore-reopen').write_bytes(library)
        with self.assertRaisesRegex(RuntimeError, 'restore-reopen'):
            smoke.verify_game_data_restore(self.shared, args)

    def test_location_removal_workflow_plans_its_library(self):
        plan, = self.plans('--native', '--workflow', 'location-removal')
        self.assertEqual(plan.options.fixture.name, 'location-removal-gameslist.csv')
        self.assertEqual(plan.driver, ('native-input', 'location-removal'))

    def test_only_location_removal_requires_snapshot_frame_by_default(self):
        for workflow, staged in (('location-removal', True), ('repositories', False), ('scan-outcomes', False)):
            with self.subTest(workflow=workflow):
                plan, = self.plans('--native', '--workflow', workflow)
                self.assertEqual(smoke.stages_snapshot_frame(plan.options), staged)
                plan, = self.plans('--native', '--workflow', workflow, '--capture')
                self.assertTrue(smoke.stages_snapshot_frame(plan.options))

    def stage_location_removal_results(self):
        fixtures = smoke.TESTS / 'fixtures'
        library = (fixtures / 'location-removal-gameslist.csv').read_bytes()
        rows = library.split(b'\n@\n', 1)[1]
        (self.shared / 'Backup.csv').write_bytes(smoke.GAME_DATA_BACKUP_MARKER + rows)
        (self.shared / smoke.GAME_DATA_BACKUP_RESULTS).write_text(
            'Could not write the game data backup.\nBacked up 2 games.\n', encoding='ascii')
        expected = (fixtures / 'location-removal-expected.csv').read_bytes()
        (self.shared / smoke.SNAPSHOT_FILE).write_bytes(expected)
        (self.shared / 'location-removal-committed.csv').write_bytes(expected)
        (self.shared / 'location-removal-first-app-result.txt').write_text('PASS\n', encoding='ascii')
        (self.shared / 'probe.log').write_text(
            'PASS: the removal requester 586x90 fits the 640x256 screen with text 520 of 578 pixels; '
            'labels match\n', encoding='ascii')
        (self.shared / 'location-removal.ppm').write_bytes(
            b'P6\n# window=Remove scan location? bounds=27,83,586,90 fontHeight=8\n586 90\n255\n' +
            bytes(586 * 90 * 3))
        for drawer, title in smoke.LOCATION_REMOVAL_GAMES:
            (self.shared / drawer).mkdir(parents=True)
            smoke.write_slave_header_title(self.shared / drawer / 'Run.slave', title)
        return library

    def test_location_removal_verification_requires_backup_commit_and_game_files(self):
        args = smoke.parse_options(['--native', '--workflow', 'location-removal'])
        library = self.stage_location_removal_results()
        smoke.verify_location_removal(self.shared, args)
        (self.shared / 'location-removal-committed.csv').write_bytes(library)
        with self.assertRaisesRegex(RuntimeError, r'\(commit\)'):
            smoke.verify_location_removal(self.shared, args)

    def test_location_removal_verification_requires_the_fitted_requester_frame(self):
        args = smoke.parse_options(['--native', '--workflow', 'location-removal'])
        self.stage_location_removal_results()
        frame = self.shared / 'location-removal.ppm'
        captured = frame.read_bytes()
        frame.unlink()
        with self.assertRaisesRegex(RuntimeError, 'frame was not captured'):
            smoke.verify_location_removal(self.shared, args)
        frame.write_bytes(captured.replace(b'586 90\n', b'586 89\n'))
        with self.assertRaisesRegex(RuntimeError, 'does not match the fitted requester'):
            smoke.verify_location_removal(self.shared, args)

    def test_title_storage_uses_native_scan_then_restart_workflow(self):
        plans = self.plans('--native', '--workflow', 'title-storage')
        self.assertEqual(len(plans), 1)
        self.assertEqual(plans[0].driver, ('native-input', 'title-storage'))
        commands = smoke.title_storage_restart_commands()
        self.assertIn('native-input title-storage-reopen', commands)
        self.assertIn(f'C:Copy LauncherTest:{smoke.SNAPSHOT_FILE} LauncherTest:scanned-before-reopen.csv', commands)

    def test_real_title_collision_plan_stages_a_native_scan(self):
        plan, = self.plans('--native', '--workflow', 'title-collision-real')
        self.assertEqual(plan.driver, ('native-input', 'title-collision-real'))
        image = self.work / 'fixture.hdf'
        image.touch()

        def write_header(image, *args, **kwargs):
            target = Path(args[-1])
            title = 'Superfrog' if target.name == 'Superfrog.slave' else 'Superfrog Intro'
            smoke.write_slave_header_title(target, title)

        with mock.patch.object(smoke, 'REAL_TITLE_COLLISION_IMAGE', image), \
                mock.patch.object(smoke, 'disk_tool', side_effect=write_header) as read_game:
            smoke.stage_real_title_collision(self.shared)
        game_drawer = self.shared / smoke.SCAN_DRAWER / 'Fixture Game'
        self.assertEqual(sorted(path.name for path in game_drawer.iterdir()),
                         ['Superfrog.slave', 'SuperfrogIntro.slave'])
        self.assertEqual(read_game.call_count, 2)
        self.assertTrue(all(call.args[1:4] == ('open', 'part=1', '+') for call in read_game.call_args_list))

    def test_slave_header_fixture_uses_wdhload_header_offsets(self):
        slave = self.work / 'fixture.slave'
        smoke.write_slave_header_title(slave, 'A Test Title')
        data = slave.read_bytes()
        self.assertEqual(data[36:44], b'WHDLOADS')
        self.assertEqual(data[44:46], b'\x00\x0a')
        self.assertEqual(data[68:70], b'\x00\x28')
        self.assertEqual(data[72:], b'A Test Title\0')

    def test_recovery_stages_each_interrupted_state_and_preserves_backup_bytes(self):
        fixture = b'0;"Game";"Unknown";"SYS:Game";0;0;0;0;0;\n'
        states = {
            'drawer': set(),
            'staged': {'write.lock', smoke.STAGED},
            'backup': {'write.lock', smoke.STAGED, smoke.PREVIOUS},
            'promoted': {'write.lock', smoke.PREVIOUS},
        }
        for state, entries in states.items():
            with self.subTest(state=state):
                shared = self.shared / state
                shared.mkdir()
                active = shared / smoke.SNAPSHOT_FILE
                active.write_bytes(fixture)
                smoke.stage_interrupted_save(shared, state)
                drawer = shared / smoke.SAVED_LIST_UPDATE_DRAWER
                self.assertEqual({p.name for p in drawer.iterdir()}, entries)
                if state == 'backup':
                    self.assertFalse(active.exists())
                    self.assertEqual((drawer / smoke.PREVIOUS).read_bytes(), fixture)
                else:
                    self.assertEqual(active.read_bytes(), fixture)

    def test_recovery_verifies_pre_scan_bytes_and_all_post_scan_records(self):
        plan, = self.plans('--native', '--scan', '--recover-save', 'backup')
        self.assertEqual(plan.driver, ('native-input', 'scan', 'recover'))
        with mock.patch.object(smoke, 'stage_build', return_value=''), \
             mock.patch.object(smoke, 'build_probe'), contextlib.redirect_stdout(io.StringIO()):
            smoke.stage_test(self.shared, plan)
        self.assertTrue((self.shared / 'Wrong Scope.slave').is_file())
        original = smoke.smoke_snapshot(self.shared, 'before').read_bytes()
        drawer = self.shared / smoke.SAVED_LIST_UPDATE_DRAWER
        self.assertEqual((drawer / smoke.PREVIOUS).read_bytes(), original)
        self.assertFalse((self.shared / smoke.SNAPSHOT_FILE).exists())
        shutil.rmtree(drawer)
        scanned_csv = smoke.decode_snapshot(original) + (f'"";"Unknown";"";"";0;0;"";"{smoke.SCAN_GAME_TITLE}";"{smoke.SCAN_GAME_PATH}";'
                              '0;0;0;0;0;0;0\n').encode('ascii')
        scanned = smoke.encode_snapshot(scanned_csv)
        startup = smoke.smoke_snapshot(self.shared, 'startup')
        startup.write_bytes(original)
        scan_save = smoke.smoke_snapshot(self.shared, 'scan-save')
        scan_save.write_bytes(scanned)
        live = benchmark_rows.dump_records(smoke.smoke_record_tool(self.shared), scan_save)
        (startup.parent / 'scan-before-save.records').write_bytes(live)
        (self.shared / smoke.SNAPSHOT_FILE).write_bytes(scanned)
        (startup.parent / 'saves.log').write_bytes(b'S')
        smoke.verify_saved_list(self.shared, plan.options)
        startup.write_bytes(scanned)
        with self.assertRaisesRegex(RuntimeError, 'modified the saved game list'):
            smoke.verify_saved_list(self.shared, plan.options)
        startup.write_bytes(original)
        (self.shared / smoke.SNAPSHOT_FILE).write_bytes(original)
        scan_save.write_bytes(original)
        with self.assertRaisesRegex(RuntimeError, 'Saved scan after recovery, record 6'):
            smoke.verify_saved_list(self.shared, plan.options)

    def test_csv_recovery_seeds_one_scan_root_before_restart_snapshot(self):
        plan, = self.plans('--native', '--scan', '--recover-save', 'backup')
        with mock.patch.object(smoke, 'stage_build', return_value=''), \
             mock.patch.object(smoke, 'build_probe'), contextlib.redirect_stdout(io.StringIO()):
            smoke.stage_test(self.shared, plan)
        before = smoke.smoke_snapshot(self.shared, 'before')
        previous = self.shared / smoke.SAVED_LIST_UPDATE_DRAWER / smoke.PREVIOUS
        self.assertEqual(previous.read_bytes(), before.read_bytes())
        self.assertEqual(smoke.saved_locations(before), [smoke.SCAN_REPOSITORY])
        self.assertTrue(smoke.saved_rows(before))
        self.assertTrue(all(row[8] != '0' for row in smoke.saved_rows(before)))

    def test_normal_scan_keeps_the_asl_drawer_workflow(self):
        plan, = self.plans('--native', '--scan')
        self.assertEqual(plan.driver, ('native-input', 'scan'))
        with mock.patch.object(smoke, 'stage_build', return_value=''), \
             mock.patch.object(smoke, 'build_probe'), contextlib.redirect_stdout(io.StringIO()):
            smoke.stage_test(self.shared, plan)
        self.assertTrue((self.shared / 'Wrong Scope.slave').is_file())

    def test_membership_staging_preserves_literal_quotes_and_publisher_bytes(self):
        header = smoke.location_header(['Games:Quoted"; Drawer'])
        source = (b'"Alias";"Arcade";"Studio ""North""";"";1994;5;"AGA";"A ""quoted"" title";'
                  b'"Games:Quoted"";.slave";0;0;1;4;2;3;0\r\n')
        kept = b'"";"Arcade";"";"";0;0;"";"Kept";"Games:Kept"";.slave";0;0;0;0;0;0;0\n'
        path = self.work / 'literal.csv'
        path.write_bytes(header + source + kept)
        smoke.set_library_membership(path, -1, keep_paths=('Games:Kept";.slave',))
        self.assertEqual(path.read_bytes(), header + source.replace(b'.slave";0;0;', b'.slave";0;-1;') + kept)

    def test_scan_observers_capture_live_records_before_save_and_result_after(self):
        build = self.work / 'observer-build'
        source = build / 'src'
        source.mkdir(parents=True)
        for name in ('native_main.c', 'native_game_edit.c', 'repository.c'):
            shutil.copyfile(smoke.ROOT / 'src' / name, source / name)
        smoke.instrument_smoke_saves(build, capture_scan=True)
        repository = (source / 'repository.c').read_text()
        before = repository.index('dumpLibraryRecords(scanCapture)')
        save = repository.index('result.save = saveRepositoryScan(session, draft);')
        self.assertLess(before, save)
        completion = repository.index('scanSaveAttempt = result.save')
        self.assertGreater(completion, save)

    def test_skipped_rows_stages_the_same_location_snapshot_as_its_control(self):
        plan, = self.plans('--native', '--workflow', 'skipped-rows')
        with mock.patch.object(smoke, 'stage_build', return_value=''), \
             mock.patch.object(smoke, 'build_probe', side_effect=lambda folder, name, **_: (folder / name).touch()), \
             contextlib.redirect_stdout(io.StringIO()):
            smoke.stage_test(self.shared, plan)
        before = smoke.smoke_snapshot(self.shared, 'before')
        fixture = plan.options.fixture.read_bytes()
        expected = smoke.encode_snapshot(
            smoke.location_header(['LauncherTest:Protected Scan']) + fixture[len(smoke.EMPTY_LIBRARY):],
            damaged_rows=True)
        self.assertEqual(before.read_bytes(), expected)
        self.assertEqual((self.shared / smoke.SNAPSHOT_FILE).read_bytes(), expected)
        self.assertEqual((self.shared / 'genre-suggestions.txt').read_bytes(), (smoke.ROOT / 'assets/genre-suggestions.txt').read_bytes())

    def test_native_baseline_selects_both_cpu_targets(self):
        profile = self.work / 'baseline.uae'
        for cpu, target in (('68000', 'native-68000'), ('68020', 'native-68020')):
            with self.subTest(cpu=cpu):
                contents = f'cpu_model={cpu}\n'.encode('ascii')
                profile.write_bytes(contents)
                plan, = self.plans('--native', '--native-baseline', str(self.work), '--workflow', 'settings')
                self.assertEqual(plan.build.target, target)
                self.assertEqual(plan.options.native_cpu, cpu)
                self.assertEqual(plan.options.baseline, self.work)
                self.assertEqual(plan.options.native_profile_sha256, hashlib.sha256(contents).hexdigest())

    def test_native_baseline_rejects_unknown_or_ambiguous_cpu(self):
        profile = self.work / 'baseline.uae'
        for contents in ('cpu_model=68030\n', 'cpu_model=68000\ncpu_model=68020\n', ''):
            with self.subTest(profile=contents), contextlib.redirect_stderr(io.StringIO()):
                profile.write_text(contents)
                with self.assertRaises(SystemExit):
                    self.plans('--native', '--native-baseline', str(self.work))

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
                if name == 'chipset':
                    self.assertEqual(smoke.saved_locations(shared / smoke.SNAPSHOT_FILE),
                                     [smoke.SCAN_REPOSITORY])
                    expected_rows = smoke.rows_with_membership(
                        plan.options.fixture, -1,
                        keep_paths=(smoke.SCAN_GAME_PATH, smoke.CHOICE_REORDER_PATH))
                else:
                    expected_rows = smoke.saved_rows(plan.options.fixture)
                    for row in expected_rows:
                        row[2] = row[2] or 'Unknown'
                self.assertEqual(smoke.saved_rows(shared / smoke.SNAPSHOT_FILE), expected_rows)
                self.assertEqual((shared / 'rows.prefs').read_text(),
                                 'save_stats_on_exit=0\n'
                                 f'filter_use_enter={int(name != "live-search")}\n')
                self.assertIn(' '.join(plan.driver), (shared / 'run').read_text())
                if name == 'genre':
                    smoke.verify_saved_list(shared, plan.options)
                    self.assertEqual((shared / 'genre-suggestions.txt').read_bytes(),
                                     (smoke.TESTS / 'fixtures/genre-names.txt').read_bytes())
                if name == 'chipset':
                    game = shared / smoke.SCAN_DRAWER / 'Fixture Game'
                    self.assertTrue((game / 'Space Test.slave').is_file())
                    self.assertTrue((game / 'Space Test.slave').read_bytes().endswith(b'OCS Pilot\0'))
                    self.assertFalse((game / 'game-metadata.txt').exists())
                    reorder = shared / smoke.SCAN_DRAWER / 'Other Game'
                    self.assertTrue((reorder / 'Reorder.slave').is_file())
                    self.assertTrue((reorder / 'Reorder.slave').read_bytes().endswith(b'ECS Pilot\0'))
                    self.assertFalse((reorder / 'game-metadata.txt').exists())
                    self.assertEqual((shared / 'genre-suggestions.txt').read_text(), 'Arcade\nFile Solo\n')
                    self.assertTrue((shared / 'Wrong Scope.slave').is_file())
                    self.assertEqual(smoke.saved_locations(shared / smoke.SNAPSHOT_FILE),
                                     [smoke.SCAN_REPOSITORY])
                    self.assertTrue((shared / smoke.SCAN_DRAWER / 'Chipset').is_dir())
                    self.assertIn(f'C:Assign Games: "LauncherTest:{smoke.SCAN_DRAWER}"',
                                  (shared / 'run').read_text())

    def test_search_suite_stages_one_build_and_preserves_each_case_before_reset(self):
        plan, = self.plans('--native', '--workflow', 'search-suite', '--fault', 'changed-fixture')
        self.assertEqual(plan.driver, ('native-input',))
        with mock.patch.object(smoke, 'stage_build', return_value='') as build, \
             mock.patch.object(smoke, 'build_probe') as probe:
            smoke.stage_test(self.shared, plan)
        build.assert_called_once_with(self.work / 'build', self.shared, plan)
        probe.assert_called_once_with(self.shared, 'native-input', wait_for_window=True)

        script = (self.shared / 'run').read_text()
        steps = []
        for name, enter in (('live-search', 0), ('enter-search', 1)):
            case = self.shared / name
            self.assertEqual((case / 'original.csv').read_bytes(), smoke.encode_snapshot(plan.options.fixture.read_bytes()))
            self.assertEqual((case / 'rows.prefs').read_text(),
                             'save_stats_on_exit=0\n'
                             f'filter_use_enter={enter}\n')
            prefix = f'LauncherTest:{name}/'
            app = (case / 'run-native-app').read_text()
            self.assertEqual('C:Echo changed' in app, name == 'live-search')
            self.assertIn(f'C:Rename {prefix}app-result.tmp {prefix}app-result.txt', app)
            steps.extend((
                f'C:Copy {prefix}original.csv LauncherTest:{smoke.SNAPSHOT_FILE}',
                f'C:Copy {prefix}rows.prefs ENVARC:{smoke.PREFERENCES_FILE}',
                'IF EXISTS LauncherTest:native-geometry.txt',
                'C:Delete LauncherTest:native-geometry.txt',
                f'C:Run >NIL: Execute {prefix}run-native-app',
                f'LauncherTest:native-input {name} >{prefix}probe.log',
                f'IF NOT EXISTS {prefix}app-result.txt',
                f'C:Rename LauncherTest:rows.tsv {prefix}rows.tsv',
                f'C:Copy LauncherTest:{smoke.SNAPSHOT_FILE} {prefix}{smoke.SNAPSHOT_FILE}',
            ))
        offset = 0
        for command in steps:
            position = script.find(command, offset)
            self.assertGreaterEqual(position, 0, command)
            offset = position + len(command)

    def test_search_suite_reports_changed_first_snapshot_after_second_case_passes(self):
        plan, = self.plans('--native', '--workflow', 'search-suite', '--fault', 'changed-fixture')
        original = smoke.encode_snapshot(plan.options.fixture.read_bytes())
        smoke.stage_search_suite(self.shared, plan.options, '')
        for name in ('live-search', 'enter-search'):
            case = self.shared / name
            (case / smoke.SNAPSHOT_FILE).write_bytes(original)
            for filename in ('result.txt', 'probe-result.txt', 'app-result.txt'):
                (case / filename).write_text('PASS\n')
            (case / 'rows.tsv').write_text(''.join(
                '\t'.join((stage, str(genre), str(chipset), str(len(titles)), *titles)) + '\n'
                for stage, (genre, chipset, titles) in smoke.ROW_STEPS[name].items()))
        (self.shared / 'result.txt').write_text('PASS\n')
        guest = mock.Mock()
        guest.wait.side_effect = lambda ready, *_args, **_kwargs: ready()
        changed = self.shared / 'live-search' / smoke.SNAPSHOT_FILE
        with contextlib.redirect_stdout(io.StringIO()) as output:
            result = smoke.wait_for_guest(plan, self.shared, guest)
            smoke.verify_guest_result(plan, self.shared, result)
            changed.write_bytes(original + b'changed\n')
            with self.assertRaisesRegex(RuntimeError, 'live-search: Launcher modified the saved game list') as caught:
                smoke.verify_guest_result(plan, self.shared, result)
            smoke.report_run(plan, self.work, self.shared, 'checkout', False, caught.exception, None)

        self.assertIn(f'PASS: {smoke.APP_DISPLAY_NAME} matched all 6 enter-search states', output.getvalue())
        report = json.loads((self.work / 'result.json').read_text())
        self.assertEqual(report['outcome'], 'FAIL')
        self.assertEqual(report['error'], 'live-search: Launcher modified the saved game list')
        self.assertEqual(report['cases']['live-search']['outcome'], 'FAIL')
        self.assertEqual(report['cases']['enter-search']['outcome'], 'PASS')
        self.assertEqual(changed.read_bytes(), original + b'changed\n')
        self.assertEqual((self.shared / 'enter-search' / smoke.SNAPSHOT_FILE).read_bytes(), original)

    def test_decoder_timeout_reports_the_snapshot(self):
        tool = self.work / 'decoder'
        tool.write_text('#!/usr/bin/env python3\nimport time\ntime.sleep(10)\n')
        tool.chmod(0o755)
        snapshot = self.work / 'input.csv'
        snapshot.write_bytes(b'\x00')
        with mock.patch.object(benchmark_rows, 'RECORD_TOOL_TIMEOUT', 0.1):
            with self.assertRaisesRegex(ValueError, r'input\.csv: record tool timed out after 0\.1 seconds'):
                smoke.dump_records(tool, snapshot)

    def test_smoke_verifies_only_after_guest_shutdown(self):
        plan, = self.plans('--native', '--workflow', 'search-suite')

        def prepare(_plan, _work, shared):
            (shared / 'result.txt').write_text('PASS\n')
            return 'profile'

        with mock.patch.object(smoke, 'BASE', self.work), \
             mock.patch.object(smoke, 'prepare_guest', side_effect=prepare), \
             mock.patch.object(smoke, 'launch_guest', return_value='pid-and-start'), \
             mock.patch.object(smoke, 'stop_guest') as stop, \
             mock.patch.object(smoke, 'verify_search_suite') as verify, \
             mock.patch.object(smoke, 'discard_run_data'), contextlib.redirect_stdout(io.StringIO()):
            verify.side_effect = lambda *_args, **_kwargs: stop.assert_called_once_with('pid-and-start')
            smoke.run_guest(plan)
        verify.assert_called_once()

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
        saved = self.shared / smoke.SNAPSHOT_FILE
        original = smoke.encode_snapshot(plan.options.fixture.read_bytes())
        saved.write_bytes(original)
        (self.shared / 'result.txt').write_text('PASS\n')
        app_result = self.shared / 'app-result.txt'
        trace = self.shared / 'rows.tsv'
        hidden = 'hidden\t0\t0\t1\tDune Hidden\n'
        restored = 'restored\t0\t0\t3\tAlpha Mission\tDune II\tDune [1]\n'

        def check(marker_ready, *_args, **_kwargs):
            self.assertFalse(marker_ready())
            app_result.write_text('PASS\n')
            return marker_ready()

        guest = mock.Mock()
        guest.wait.side_effect = check
        result = smoke.wait_for_guest(plan, self.shared, guest)
        self.assertEqual(result, 'PASS')
        trace.write_text(hidden)
        with self.assertRaisesRegex(RuntimeError, 'restored: launcher did not record a row list'):
            smoke.verify_guest_result(plan, self.shared, result)
        trace.write_text(hidden + restored.replace('Dune II\tDune [1]', 'Dune [1]\tDune II'))
        with self.assertRaisesRegex(RuntimeError, 'restored, row 2'):
            smoke.verify_guest_result(plan, self.shared, result)
        trace.write_text(hidden + restored)
        saved.write_bytes(original + b'changed')
        with self.assertRaisesRegex(RuntimeError, 'modified the saved game list'):
            smoke.verify_guest_result(plan, self.shared, result)
        saved.write_bytes(original)
        with contextlib.redirect_stdout(io.StringIO()) as output:
            smoke.verify_guest_result(plan, self.shared, result)
        self.assertEqual(output.getvalue().splitlines(),
                         [f'PASS: {smoke.APP_DISPLAY_NAME} matched all 2 hidden-view states', 'Result: PASS'])

    def test_observed_genre_rows_preserve_identity_across_layouts(self):
        steps = {
            'strategy': (2, 0, ['Dune [1]', 'Dune Trade', 'Dune II']),
            'favourites': (2, 0, ['Dune [1]', 'Dune II']),
            'compact-favourites': (2, 0, ['Dune [1]', 'Dune II']),
            'wide-strategy': (2, 0, ['Dune [1]', 'Dune II']),
        }
        trace = self.shared / 'choice-states.tsv'
        lines = []
        for stage, (genre, chipset, _titles) in steps.items():
            strategy = stage == 'strategy'
            compact = stage.startswith('compact')
            lines.extend([
                f'H\t{stage}\t{1 if strategy else 2}\t1\t0\t2\t0\t'
                f'{440 if compact else 620}\t440\t90',
                f'L\t{int(not strategy)}\t0\t\tView\tFavourites\tRecently Played\tUnplayed\tHidden Games',
                f'G\t{genre}\t0\tStrategy\tGenre\tArcade\tStrategy\tUnspecified\tUnknown / Custom\tstrategy',
                f'C\t{chipset}\t0\t\tChipset\tAGA\tECS\tOCS\tUnspecified',
                'S\t-1\t1\t\t-1',
                'D\t',
                'R\tGames:Genre/Dune.slave\t1\tDune [1]\t1992\t2',
            ])
            if strategy:
                lines.append('R\tGames:Genre/DuneTrade.slave\t0\tDune Trade\t1992\t4')
            lines.append('R\tGames:Genre/Dune2.slave\t0\tDune II\t1992\t10')
        observed = '\n'.join(lines) + '\n'
        with mock.patch.dict(smoke.ROW_STEPS, {'genre': steps}), contextlib.redirect_stdout(io.StringIO()):
            trace.write_text(observed)
            smoke.verify_rows(self.shared, 'genre')
            trace.write_text(observed.replace(
                'H\tcompact-favourites\t2\t1\t0\t2\t0\t440\t440\t90',
                'H\tcompact-favourites\t2\t1\t0\t2\t0\t620\t440\t90'))
            with self.assertRaisesRegex(RuntimeError, 'intended physical window width'):
                smoke.verify_rows(self.shared, 'genre')
            trace.write_text(observed.replace('Games:Genre/Dune.slave', 'Games:Genre/Wrong.slave'))
            with self.assertRaisesRegex(RuntimeError, 'attached game identities'):
                smoke.verify_rows(self.shared, 'genre')
            trace.write_text(observed.replace('G\t2\t0\tStrategy', 'G\t2\t0\tstrategy'))
            with self.assertRaisesRegex(RuntimeError, 'Genre index 2, raw value'):
                smoke.verify_rows(self.shared, 'genre')

    def test_native_chipset_scan_checks_the_saved_list_and_staging(self):
        plan, = self.plans('--native', '--workflow', 'chipset')
        initial = self.work / 'chipset-origin.csv'
        shutil.copyfile(plan.options.fixture, initial)
        smoke.set_library_membership(initial, -1, keep_paths=(
            smoke.SCAN_GAME_PATH, smoke.CHOICE_REORDER_PATH))
        original = initial.read_bytes()
        before = self.shared / 'before-scan.csv'
        reordered = self.shared / 'scan-reordered.csv'
        updated = self.shared / 'scan-updated.csv'
        saved = self.shared / smoke.SNAPSHOT_FILE
        renamed = original.replace(
            b'"";"Arcade";"";"";1994;6;"AGA";"Sky Chase";',
            b'"Dune Arcade";"Arcade";"";"";1994;6;"AGA";"Sky Chase";')
        original = renamed
        # A scan no longer reads legacy sidecars, so ECS Pilot stays ECS.
        rescanned = renamed
        updated_chipset = rescanned.replace(b';"OCS";', b';"ECS";')
        final = updated_chipset.replace(b'"";"File Solo";"";"";1996;', b'"";"Arcade";"";"";1996;')
        final = final.replace(b'"";"Record Solo";"";"";1997;', b'"";"File Solo";"";"";1997;')
        before.write_bytes(renamed)
        reordered.write_bytes(rescanned)
        updated.write_bytes(updated_chipset)
        saved.write_bytes(final)
        smoke.verify_saved_list(self.shared, plan.options)

        staging = self.shared / smoke.SAVED_LIST_UPDATE_DRAWER
        staging.mkdir()
        with self.assertRaisesRegex(RuntimeError, 'left its temporary save drawer'):
            smoke.verify_saved_list(self.shared, plan.options)
        staging.rmdir()

        saved.write_bytes(final.replace(b';1995;3;', b';1995;4;'))
        with self.assertRaisesRegex(RuntimeError, 'After choice edits, record'):
            smoke.verify_saved_list(self.shared, plan.options)
        saved.write_bytes(final)
        ecs_path = b'LauncherTest:Repository With Spaces/Other Game/Reorder.slave'
        ecs_row = next(line for line in final.splitlines(keepends=True) if ecs_path in line)
        self.assertIn(b';"ECS";', ecs_row)
        saved.write_bytes(final.replace(ecs_row, ecs_row.replace(b';"ECS";', b';"AGA";')))
        with self.assertRaisesRegex(RuntimeError, 'After choice edits, record'):
            smoke.verify_saved_list(self.shared, plan.options)
        saved.write_bytes(final)
        # The first game row follows the marker and the empty location section.
        row = updated_chipset.splitlines(keepends=True)[2].replace(
            b'LauncherTest:Repository With Spaces/Other Game/Reorder.slave',
            b'LauncherTest:Wrong Scope.slave')
        updated.write_bytes(updated_chipset + row)
        with self.assertRaisesRegex(RuntimeError, 'After scoped rescan, record'):
            smoke.verify_saved_list(self.shared, plan.options)
        updated.write_bytes(updated_chipset)
        # A legacy sidecar-only title/chipset refresh must be rejected.
        reordered.write_bytes(renamed.replace(b';"ECS";', b';"AGA";', 1))
        with self.assertRaisesRegex(RuntimeError, 'After first scoped scan, record'):
            smoke.verify_saved_list(self.shared, plan.options)

    def test_repositories_restart_discards_the_first_windows_geometry(self):
        plan, = self.plans('--native', '--workflow', 'repositories')
        with mock.patch.object(smoke, 'stage_build', return_value=''), \
             mock.patch.object(smoke, 'build_probe'):
            smoke.stage_test(self.shared, plan)
        command = (self.shared / 'run').read_text(encoding='ascii')
        self.assertIn(
            'C:Rename LauncherTest:app-result.txt LauncherTest:first-app-result.txt\n'
            'IF EXISTS LauncherTest:native-geometry.txt\n'
            '  C:Delete LauncherTest:native-geometry.txt\n'
            'IF WARN\n  C:Echo FAIL >LauncherTest:result.txt\n  Quit 10\nENDIF\n'
            'ENDIF\n'
            'C:Run >NIL: Execute LauncherTest:run-native-app\n'
            'LauncherTest:native-input repositories-restart ',
            command)

    def test_real_repositories_scan_requires_every_slave_path(self):
        plan, = self.plans('--native', '--workflow', 'real-repositories')
        self.assertEqual(plan.driver, ('native-input', 'real-repositories'))
        paths = ['LauncherTest:First Repository/A/A.slave', 'LauncherTest:Second Repository/B/B.slave']

        def repositories(shared):
            (shared / 'expected-slaves.txt').write_text('\n'.join(paths) + '\n')

        with mock.patch.object(smoke, 'stage_build', return_value=''), mock.patch.object(smoke, 'build_probe'), \
             mock.patch.object(smoke, 'stage_real_repositories', side_effect=repositories) as stage, \
             contextlib.redirect_stdout(io.StringIO()):
            smoke.stage_test(self.shared, plan)
        stage.assert_called_once_with(self.shared)
        saved = self.shared / smoke.SNAPSHOT_FILE
        self.assertEqual(saved.read_bytes(), smoke.encode_snapshot(smoke.EMPTY_LIBRARY))
        self.assertIn(f'C:Copy LauncherTest:rows.prefs ENVARC:{smoke.PREFERENCES_FILE}', (self.shared / 'run').read_text())

        rows = [f'"";"Unknown";"";"";0;0;"";"Game";"{path}";0;0;0;0;0;0;0\n' for path in paths]
        (self.shared / smoke.LIBRARY_SNAPSHOTS / 'saves.log').write_bytes(b'S')
        captured = smoke.smoke_snapshot(self.shared, 'scan-save')
        ordered = captured.with_name('scan-before-save.records')
        saved.write_text(smoke.EMPTY_SNAPSHOT + ''.join(rows))
        shutil.copyfile(saved, captured)
        ordered.write_bytes(smoke.dump_records(smoke.smoke_record_tool(self.shared), saved))
        with contextlib.redirect_stdout(io.StringIO()):
            smoke.verify_saved_list(self.shared, plan.options)
        saved.write_text(smoke.EMPTY_SNAPSHOT + rows[0])
        shutil.copyfile(saved, captured)
        ordered.write_bytes(smoke.dump_records(smoke.smoke_record_tool(self.shared), saved))
        with self.assertRaisesRegex(RuntimeError, '1 missing'):
            smoke.verify_saved_list(self.shared, plan.options)

    def test_exact_archive_staging_and_report(self):
        archive = self.work / 'release.lha'
        archive.write_bytes(b'prebuilt archive\x00')
        archive.with_suffix('.lha.manifest.json').write_text('{}', encoding='ascii')
        plan, = self.plans('--native', '--packaged', '--archive', str(archive), '--workflow', 'locale')
        self.assertEqual(plan.driver, ('native-input', 'locale'))
        with mock.patch.object(smoke, 'run') as command:
            extract = smoke.stage_build(self.work / 'build', self.shared, plan)
            command.assert_not_called()
        self.assertEqual((self.shared / smoke.ARCHIVE_FILENAME).read_bytes(), archive.read_bytes())
        self.assertIn(f'C:LhA x LauncherTest:{smoke.ARCHIVE_FILENAME}', extract)
        self.assertFalse((self.work / 'build').exists())
        (self.shared / 'version.txt').write_text('Kickstart 47.111, Workbench 47.4\n')
        drawer = self.shared / smoke.PACKAGE_DRAWER
        drawer.mkdir()
        (drawer / smoke.PACKAGE_DRAWER).write_bytes(b'extracted app')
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

    def test_smoke_digests_unpacked_executable_even_if_archive_name_exists(self):
        plan, = self.plans('--native', '--workflow', 'search-suite')
        (self.shared / smoke.ARCHIVE_FILENAME).write_bytes(b'opaque fixture')
        executable = b'unpacked app'
        (self.shared / smoke.PACKAGE_DRAWER).write_bytes(executable)
        with contextlib.redirect_stdout(io.StringIO()):
            smoke.report_run(plan, self.work, self.shared, 'checkout', False, None, None)
        report = json.loads((self.work / 'result.json').read_text())
        self.assertIsNone(report['archive_sha256'])
        self.assertEqual(report['binary_sha256'], hashlib.sha256(executable).hexdigest())

    def test_search_launch_plans_a_keyboard_driver_on_three_rows(self):
        for mode in ('live', 'enter'):
            with self.subTest(mode=mode):
                plan, = self.plans('--native', '--launch', 'whdload', '--search-launch', mode)
                self.assertEqual(plan.driver, ('native-input', 'native-launch', 'whdload', 'search'))
                self.assertEqual(plan.options.launch_rows, len(smoke.SEARCH_LAUNCH_TITLES))
                preferences = smoke.launch_preferences(False, search=mode)
                self.assertIn(f'filter_use_enter={int(mode == "enter")}\n', preferences)
        self.assertNotIn('filter_use_enter', smoke.launch_preferences(True))
        for argv in (('--launch', 'workbench'), ('--packaged', '--launch', 'whdload'),
                     ('--launch', 'whdload', '--workbench-start')):
            with self.subTest(argv=argv), contextlib.redirect_stderr(io.StringIO()), \
                    self.assertRaises(SystemExit):
                smoke.parse_options(['--native', *argv, '--search-launch', 'live'])

    def test_search_launch_titles_follow_the_staged_launch_rows(self):
        (self.shared / 'launch-fixture').touch()
        with mock.patch.object(smoke, 'build_probe'):
            smoke.stage_launch(self.shared, 'whdload', False, search='live')
        rows = smoke.saved_rows(self.shared / smoke.SNAPSHOT_FILE)
        self.assertEqual(rows, smoke.search_launch_rows())
        # Every row is visible under its own title, with only Launch Fixture runnable.
        self.assertEqual(sorted(row[1] for row in rows), smoke.SEARCH_LAUNCH_TITLES)
        self.assertEqual([row[7] for row in rows], ['0'] * 3)
        self.assertEqual([row[9] for row in rows], [''] * 3)
        self.assertEqual(rows[0], smoke.launch_rows('whdload', total=3)[0])
        self.assertEqual(rows[2], smoke.launch_rows('whdload', total=3)[2])
        # The legacy launch rows keep their hidden, custom-titled favourite.
        self.assertEqual(smoke.launch_rows('whdload')[1][7], '1')
        for step in smoke.SEARCH_LAUNCH_STEPS:
            query = step[3]
            self.assertEqual([title for title in smoke.SEARCH_LAUNCH_TITLES if query in title.lower()], step[4])
            self.assertLessEqual(step[2], len(step[1]))

    def test_search_launch_verifies_exact_saved_bytes(self):
        saved = self.shared / smoke.SNAPSHOT_FILE
        log = self.shared / 'launch.log'
        record = f'{smoke.LAUNCH_DRAWER}\nSpace Game.slave\n1\n10\nData Folder\nfoo\n'
        played = smoke.EMPTY_LIBRARY + smoke.encode_launch_rows(smoke.search_launch_rows(played=True))
        for save_on_exit in (False, True):
            with self.subTest(save_on_exit=save_on_exit):
                log.write_text(record + ('4\n' if save_on_exit else '5\n'), encoding='ascii')
                saved.write_bytes(played)
                with contextlib.redirect_stdout(io.StringIO()):
                    smoke.verify_launch(self.shared, saved, 'whdload', save_on_exit, 3,
                                        image_tooltype=True, search=True)
                saved.write_bytes(played + smoke.EMPTY_LIBRARY)
                with self.assertRaisesRegex(RuntimeError, 'saved list bytes'):
                    smoke.verify_launch(self.shared, saved, 'whdload', save_on_exit, 3,
                                        image_tooltype=True, search=True)
                # A second child start appends a second record.
                saved.write_bytes(played)
                log.write_text((record + ('4\n' if save_on_exit else '5\n')) * 2, encoding='ascii')
                with self.assertRaisesRegex(RuntimeError, 'play count at dispatch'):
                    smoke.verify_launch(self.shared, saved, 'whdload', save_on_exit, 3,
                                        image_tooltype=True, search=True)

    def test_search_launch_instrumentation_matches_current_native_source(self):
        build = self.work / 'search-launch-build'
        source = build / 'src'
        source.mkdir(parents=True)
        shutil.copyfile(smoke.ROOT / 'src/native_main.c', source / 'native_main.c')
        smoke.instrument_search_launch(build)
        text = (source / 'native_main.c').read_text(encoding='utf-8')
        self.assertEqual(text.count('choiceLaunches++;'), 1)
        self.assertEqual(text.count('strcat(strcat(choiceShown'), 1)
        # The hook keeps its admissions in memory; the observer writes them later.
        self.assertEqual(text.count('choiceAdmitted++;'), 1)
        self.assertLess(text.index('#define CHOICE_TRACE_SLOTS'), text.index('static ULONG __saveds staleInputHook('))
        self.assertLess(text.index('#define CHOICE_OBSERVE_SEARCH'), text.index('#include "choice_observer.h"'))
        self.assertTrue((source / 'choice_observer.h').is_file())

    # One Search key in the hook queue; a row click's root GADGETUP and notification in the port.
    HELD_CLICK = '1 2\nqueued 2 40:0:1 800000:0:0\n'

    def write_search_launch_states(self, change=None, mode='live'):
        paths = {row[1]: row[3] for row in smoke.search_launch_rows()}
        titles = smoke.SEARCH_LAUNCH_TITLES
        stages = [('start', '', 0, '', titles, None, 0, 0)]
        enter = smoke.SEARCH_LAUNCH_ENTER if mode == 'enter' else {}
        stages += [(step[0], *enter.get(step[0], step[1:]), 0, 1) for step in smoke.SEARCH_LAUNCH_STEPS]
        stages.append(('launched', 'ba', 2, '', titles, 'Launch Fixture', 1, 0))
        # The launched game stays selected, so the pending "ba" stays pending in both modes.
        stages.append(('resumed', 'ba', 2, '', titles, 'Launch Fixture', 1, 0))
        stages.append(('restored', 'a', 1, '', titles, None, 1, 0))
        stages.append(('rearmed', 'a', 1, '', titles, 'Launch Fixture', 1, 1))
        stages.append(('search-clicked', 'a', 1, '', titles, 'Launch Fixture', 1, 1))
        # Explicit Return applies the unchanged "a" in both modes and clears the selection.
        applied = 'a'
        stages.append(('stale-click-return', 'a', 1, applied, titles, None, 1, 1))
        stages.append(('order-ready', 'a', 1, applied, titles, 'Bay Padding', 1, 1))
        stages.append(('held-click', 'a', 1, applied, titles, 'Bay Padding', 1, 0))
        # Clear Filters: by Tab and Return from the typed "a" with Bay Padding selected and a typed "z"
        # ("az" waits on Return; live search applies it and its Tab refreshes), then by click from
        # Hidden Games and Genre 1. Stage: (refreshes since the last stage, query, rows, selected, status).
        live = mode == 'live'
        pending = ('az', [], None, 'No games in this view.') if live else ('a', titles, 'Bay Padding', 'Press Return to search')
        clear_extra = {
            'clear-search': (0, applied, titles, 'Bay Padding', 'Games shown: 3 - Down to select'),
            'clear-draft': (int(live), *pending),
            'clear-focus': (int(live), *pending),
            'cleared-key': (1, '', titles, None, 'Games shown: 3'),
            'clear-click-ready': (2, '', [], None, 'No games in this view.'),
            'cleared-click': (1, '', titles, None, 'Games shown: 3'),
        }
        clear = {step[0]: step[1:] for step in smoke.CLEAR_FILTER_STEPS}
        stages += [(stage, text, len(text), clear_extra[stage][1], clear_extra[stage][2], clear_extra[stage][3], 1,
                    0 if active is None else active)
                   for stage, (text, _, _, _, _, active) in clear.items()]
        lines = []
        previous = None
        serial = submits = edits = 0
        for stage, text, position, query, rows, selected, launches, active in stages:
            shown = f'|{paths[selected]}|' if selected and selected != previous else '-'
            previous = selected
            buffer = text
            # Refreshes count up between observations.
            serial += clear_extra[stage][0] if stage in clear else 1
            submits += stage == 'stale-click-return'
            stage_submits = submits
            edits += stage in smoke.SEARCH_EDIT_STAGES or stage in ('restored', 'search-clicked')
            stage_edits = edits
            # Tab and the launch drop Search keys; the later pointer stages are not checked.
            stage_flushes = 0 if stage == 'start' else 1 if stage in ('tab', *smoke.SEARCH_UNFLUSHED_STAGES) else 5
            if change:
                (text, buffer, position, query, rows, selected, launches, shown, active, stage_submits, serial,
                 stage_edits, stage_flushes) = change(stage, text, buffer, position, query, rows, selected, launches,
                                                      shown, active, stage_submits, serial, stage_edits, stage_flushes)
            hidden, genre, disabled, focused, _ = clear[stage][1:] if stage in clear else (0, 0, 0, 0, None)
            lines.append(f'H\t{stage}\t{serial}\t1\t{hidden}\t0\t0\t640\t400\t100')
            lines.append('L\t0\t0\t\tView\tFavourites')
            lines.append(f'G\t{genre}\t0\t{"Arcade" if genre else ""}\tGenre\tArcade')
            lines.append('C\t0\t0\t\tChipset\tECS')
            lines += [f'R\t{paths[title]}\t0\t{title}\t1994\t1' for title in rows]
            lines.append(f'S\t{rows.index(selected)}\t0\t{paths[selected]}\t0' if selected else 'S\t-1\t1\t\t-1')
            lines.append('D\t')
            # STRINGA_BufferPos reads -1 on the guest; the public caret follows the buffer.
            lines.append(f'Q\t{text}\t-1\t{active}\t{buffer}\t{position}\t{query}\t{launches}\t{shown}\t{stage_submits}\t{stage_edits}\t{stage_flushes}')
            status = clear_extra[stage][4] if stage in clear else smoke.SEARCH_LAUNCH_STATUS.get(stage, 'Games shown: 3')
            if stage == 'empty-edit':
                status = 'Press Return to search' if mode == 'enter' else 'Games shown: 1 - Down to select'
            title = f'GameRunWB - {selected}' if selected else 'GameRunWB'
            lines.append(f'K\t{disabled}\t{focused}\t{active}\t{hidden}\t{int(bool(selected))}\t{title}\t{status}')
        (self.shared / 'choice-states.tsv').write_text('\n'.join(lines) + '\n', encoding='latin-1')
        (self.shared / 'choice-held.txt').write_text(self.HELD_CLICK, encoding='ascii')
        for name, keys in (('empty', 1), ('draft', 1), ('return', 1), ('launch', 0)):
            pending = paths['Launch Fixture'] if name == 'launch' else '-'
            (self.shared / f'choice-held-{name}.txt').write_text(self.held_tick(keys, pending), encoding='ascii')

    @staticmethod
    def held_tick(keys, pending='-', dispatches=0):
        return f'{keys} 1\nqueued 1 400000:0:0\nlaunch {pending} {dispatches}\n'

    def test_choice_states_record_clear_filters_and_status(self):
        trace = self.shared / 'choice-states.tsv'
        trace.write_text('H\tcleared\t3\t1\t0\t0\t0\t640\t400\t100\n'
                         'K\t1\t0\t1\t0\t0\tGameRunWB\tGames shown: 3\n', encoding='latin-1')
        self.assertEqual((1, 0, 1, 0, 0, 'GameRunWB', 'Games shown: 3'),
                         smoke.read_choice_states(trace)['cleared']['K'])
        trace.write_text('H\tcleared\t3\t1\t0\t0\t0\t640\t400\t100\nK\t1\t0\n', encoding='latin-1')
        with self.assertRaisesRegex(RuntimeError, 'Invalid gadget trace'):
            smoke.read_choice_states(trace)

    def test_search_launch_verification_rejects_incomplete_clear_filters(self):
        def mutate(stage, kind, replace):
            def apply(lines):
                current = None
                for index, line in enumerate(lines):
                    fields = line.split('\t')
                    if fields[0] == 'H':
                        current = fields[1]
                    if current == stage and fields[0] == kind:
                        lines[index] = '\t'.join(replace(fields))
                return lines
            return apply

        def field(index, value):
            return lambda fields: fields[:index] + [value] + fields[index + 1:]

        def bump(fields):
            return fields[:2] + [str(int(fields[2]) + 1)] + fields[3:]

        # K fields: 1 disabled, 2 focused, 3 Search active, 4 Hidden Games, 5 Play, 6 title, 7 status.
        failures = {
            # Two refreshes, or none, instead of one, including from the second queued release.
            'cleared-key refreshes': mutate('cleared-key', 'H', bump),
            'cleared-click refreshes': mutate('cleared-click', 'H', bump),
            'cleared-key search text': mutate('cleared-key', 'Q', field(1, 'z')),
            'cleared-click query': mutate('cleared-click', 'Q', field(6, 'a')),
            'cleared-key Hidden Games': mutate('cleared-key', 'K', field(4, '1')),
            'cleared-click genre': mutate('cleared-click', 'G', field(1, '1')),
            # A wrong All caption or changed sort metadata.
            'cleared-click choosers': mutate('cleared-click', 'G', field(4, 'Every Genre')),
            'cleared-key sort': mutate('cleared-key', 'H', field(5, '1')),
            'cleared-key selection': mutate('cleared-key', 'S', lambda f: ['S', '0', '0', 'LauncherTest:Padding/Bay.slave', '0']),
            # Stale Details text, game title or Game > Play after the selection is gone.
            'cleared-key details': mutate('cleared-key', 'D', field(1, 'Genre: Arcade')),
            'cleared-click game shown': mutate('cleared-click', 'K', field(6, 'GameRunWB - Bay Padding')),
            'cleared-key game shown': mutate('cleared-key', 'K', field(5, '1')),
            'cleared-key status': mutate('cleared-key', 'K', field(7, 'Games shown: 3 - Down to select')),
            'cleared-key clear disabled': mutate('cleared-key', 'K', field(1, '0')),
            # The keyboard stays on Clear instead of returning to Search.
            'cleared-key search active': mutate('cleared-key', 'K', field(3, '0')),
            'clear-focus search active': mutate('clear-focus', 'K', field(3, '1')),
            # Run 7o3_ocka: Tab left Search, but nothing showed Clear had the keyboard and the key did nothing.
            'clear-focus clear focus': mutate('clear-focus', 'K', field(2, '0')),
            'cleared-key clear focus': mutate('cleared-key', 'K', field(2, '1')),
            # Tab into Search only activates it: same query, refresh and selected game.
            'clear-search refreshes': mutate('clear-search', 'H', bump),
            'clear-search selection': mutate('clear-search', 'S', lambda f: ['S', '-1', '1', '', '-1']),
            'clear-search search active': mutate('clear-search', 'Q', field(3, '0')),
            # Live search applies "az" and refreshes again on Tab.
            'clear-draft query': mutate('clear-draft', 'Q', field(6, 'a')),
            'clear-focus refreshes': mutate('clear-focus', 'H', lambda f: f[:2] + [str(int(f[2]) - 1)] + f[3:]),
            'clear-click-ready genre': mutate('clear-click-ready', 'G', field(1, '0')),
        }
        for message, apply in failures.items():
            with self.subTest(message=message):
                self.write_search_launch_states()
                tsv = self.shared / 'choice-states.tsv'
                tsv.write_text('\n'.join(apply(tsv.read_text(encoding='latin-1').split('\n'))), encoding='latin-1')
                with self.assertRaisesRegex(RuntimeError, f'Search launch {message}'):
                    smoke.verify_search_launch(self.shared, 'live')

    def test_search_launch_verification_rejects_unsafe_explicit_clear(self):
        QUERY, SELECTED, LAUNCHES, SERIAL = 3, 5, 6, 10

        def change(stage, index, value):
            def apply(current, *fields):
                fields = list(fields)
                if current == stage:
                    fields[index] = value(fields[index])
                return tuple(fields)
            return apply

        failures = {
            # Return applied the draft, or Tab refreshed it.
            'clear-draft query': change('clear-draft', QUERY, lambda _: 'az'),
            'clear-focus refreshes': change('clear-focus', SERIAL, lambda serial: serial + 1),
            # The selected game must still be behind the pending draft when Return reaches Clear.
            'clear-focus selection': change('clear-focus', SELECTED, lambda _: None),
            # Return on Clear also played the selected game.
            'cleared-key launches': change('cleared-key', LAUNCHES, lambda launches: launches + 1),
        }
        for message, apply in failures.items():
            with self.subTest(message=message):
                self.write_search_launch_states(change=apply, mode='enter')
                with self.assertRaisesRegex(RuntimeError, f'Search launch {message}'):
                    smoke.verify_search_launch(self.shared, 'enter')

    def test_search_launch_verification_accepts_one_deliberate_launch(self):
        for mode in ('live', 'enter'):
            with self.subTest(mode=mode):
                self.write_search_launch_states(mode=mode)
                with contextlib.redirect_stdout(io.StringIO()):
                    smoke.verify_search_launch(self.shared, mode)

    def test_search_launch_verification_checks_status_and_parked_ticks(self):
        for mode in ('live', 'enter'):
            with self.subTest(mode=mode):
                self.write_search_launch_states(mode=mode)
                trace = self.shared / 'choice-states.tsv'
                original = trace.read_text(encoding='latin-1')
                # Return to play must show while a choice is held, and an edit must take it away.
                stale = original.replace('Games shown: 1 - Return to play', 'Games shown: 1', 1)
                trace.write_text(stale, encoding='latin-1')
                with self.assertRaisesRegex(RuntimeError, 'Search launch empty-up status'):
                    smoke.verify_search_launch(self.shared, mode)
                trace.write_text(original, encoding='latin-1')
                # A park that queued no tick would not show that the tick ran before the arrow.
                held = self.shared / 'choice-held-empty.txt'
                held.write_text('1 1\nqueued 1 800000:0:0\nlaunch - 0\n', encoding='ascii')
                with self.assertRaisesRegex(RuntimeError, 'choice-held-empty.txt queued tick'):
                    smoke.verify_search_launch(self.shared, mode)
                held.write_text(self.held_tick(1), encoding='ascii')
                # The launch park must hold the accepted Return before it plays: not missing, not spent.
                pending = smoke.search_launch_rows()[0][3]
                held = self.shared / 'choice-held-launch.txt'
                for record in (self.held_tick(0), self.held_tick(0, pending, 1)):
                    held.write_text(record, encoding='ascii')
                    with self.assertRaisesRegex(RuntimeError, 'choice-held-launch.txt pending launch'):
                        smoke.verify_search_launch(self.shared, mode)

    def test_search_launch_verification_rejects_stale_rows_order_and_extra_launches(self):
        stale = smoke.search_launch_rows()[0][3]  # Launch Fixture, before down-third lands
        TEXT, BUFFER, POSITION, QUERY, ROWS, SELECTED, LAUNCHES, SHOWN, ACTIVE, SUBMITS, SERIAL, EDITS, FLUSHES = range(13)

        def at(name, field, value):
            def change(stage, *state):
                if stage != name:
                    return state
                state = list(state)
                state[field] = value(state[field]) if callable(value) else value
                return tuple(state)
            return change

        failures = {
            'down-first selection': at('down-first', SELECTED, 'Launch Fixture'),
            'edit-return launches': at('edit-return', LAUNCHES, 1),
            'down-third games shown': at('down-third', SHOWN, lambda shown: f'|{stale}|' + shown.lstrip('-')),
            # Up and Down never submit the draft, and live ticks leave the chosen rows alone.
            'down-first': at('down-first', QUERY, 'a'),
            'draft-first': at('draft-first', QUERY, 'ba'),
            'draft-held rows': at('draft-held', ROWS, ['Bay Padding']),
            'draft-held selection': at('draft-held', SELECTED, None),
            'draft-second selection': at('draft-second', SELECTED, 'Bay Padding'),
            # A newly selected row whose details were never shown.
            'down-second last game shown': at('down-second', SHOWN, '-'),
            'no-match-down': at('no-match-down', TEXT, ''),
            # Tab must leave Search the active String, with its public text and caret current.
            'tab': at('tab', ACTIVE, 0),
            'caret-left': at('caret-left', POSITION, 2),
            'caret-return': at('caret-return', POSITION, 2),
            'caret-edit': at('caret-edit', BUFFER, 'zza'),
            'edit-return': at('edit-return', BUFFER, 'a'),
            'up': at('up', ACTIVE, 0),
            'start': at('start', ROWS, smoke.SEARCH_LAUNCH_TITLES[1:]),
            'launched launches': at('launched', LAUNCHES, 2),
            # The counted launch kept the game Down chose selected, so live search must not apply "ba".
            'resumed': at('resumed', QUERY, 'ba'),
            'rearmed selection': at('rearmed', SELECTED, 'Padding Game 0001'),
            'rearmed text': at('rearmed', ACTIVE, 0),
            # The click must leave Search active, with the caret after the text and no submit yet.
            'search-clicked text': at('search-clicked', ACTIVE, 0),
            'search-clicked submits': at('search-clicked', SUBMITS, 1),
            # A Return dropped by a mouse-event fence never reaches the app as a submit.
            'stale-click-return submits': at('stale-click-return', SUBMITS, 0),
            'stale-click-return launches': at('stale-click-return', LAUNCHES, 2),
            'stale-click-return text': at('stale-click-return', POSITION, 0),
            # Return refreshes the unchanged text exactly once.
            'stale-click-return refreshes': at('stale-click-return', SERIAL, lambda serial: serial + 1),
            # Without the click ending the choice, Down would move on from Launch Fixture.
            'order-ready selection': at('order-ready', SELECTED, 'Padding Game 0001'),
            # Run fxo8b0of: a Down that advanced the edit count made the next one start over at row zero.
            'down-second edits': at('down-second', EDITS, lambda edits: edits + 1),
            # Run 36_j8_5v: Left moved the caret and counted as an edit, which ends the chosen row.
            'armed-left edits': at('armed-left', EDITS, lambda edits: edits + 1),
            'armed-left selection': at('armed-left', SELECTED, None),
            'armed-right': at('armed-right', POSITION, 0),
            'caret-down edits': at('caret-down', EDITS, lambda edits: edits + 1),
            'caret-edit edits': at('caret-edit', EDITS, lambda edits: edits - 1),
            'rearmed edits': at('rearmed', EDITS, lambda edits: edits + 1),
            'search-clicked edits': at('search-clicked', EDITS, lambda edits: edits - 1),
            # A window event between two legal Downs dropped the choice the first one made.
            'down-third flushes': at('down-third', FLUSHES, 2),
            # A queued Down running before the older click would move off the first row.
            'held-click selection': at('held-click', SELECTED, 'Launch Fixture'),
            # The Down ran first and showed the second row, then the click restored the first.
            'held-click games shown': at('held-click', SHOWN, '|' + '|'.join(
                row[3] for row in smoke.search_launch_rows() if row[1] in ('Launch Fixture', 'Bay Padding')) + '|'),
        }
        for message, change in failures.items():
            with self.subTest(message=message):
                self.write_search_launch_states(change)
                with self.assertRaisesRegex(RuntimeError, f'Search launch {message}'):
                    smoke.verify_search_launch(self.shared, 'live')
        explicit = {
            # Explicit Return applies the unchanged text in both modes, even the one letter below the live
            # threshold: one refresh that clears the selection.
            'stale-click-return refreshes': at('stale-click-return', SERIAL, lambda serial: serial - 1),
            'stale-click-return selection': at('stale-click-return', SELECTED, 'Launch Fixture'),
            'stale-click-return submits': at('stale-click-return', SUBMITS, 0),
            'stale-click-return': at('stale-click-return', QUERY, ''),
        }
        for mode in ('enter', 'live'):
            for message, change in explicit.items():
                with self.subTest(mode=mode, message=message):
                    self.write_search_launch_states(change, mode=mode)
                    with self.assertRaisesRegex(RuntimeError, f'Search launch {message}'):
                        smoke.verify_search_launch(self.shared, mode)

    def test_search_launch_verification_requires_both_held_inputs(self):
        for record, message in (('0 2\nqueued 2 40:0:1 800000:0:0\n', 'held-click queued keys'),
                                ('1 0\nqueued 0\n', 'held-click: the row click had not reached'),
                                (None, 'held-click: no record of the held input'),
                                ('1 2\n', 'held-click: no record of the held input'),
                                # Counted input that is not a row click: two key presses.
                                ('1 2\nqueued 2 400:4d:0 400:44:0\n', 'held-click: the queued messages'),
                                # A notification without the root release.
                                ('1 1\nqueued 1 800000:0:0\n', 'held-click: the queued messages')):
            with self.subTest(record=record):
                self.write_search_launch_states()
                held = self.shared / 'choice-held.txt'
                if record is None:
                    held.unlink()
                else:
                    held.write_text(record, encoding='ascii')
                with self.assertRaisesRegex(RuntimeError, f'Search launch {message}'):
                    smoke.verify_search_launch(self.shared, 'live')

    def test_search_launch_verification_rejects_wrong_row_identity(self):
        self.write_search_launch_states()
        tsv = self.shared / 'choice-states.tsv'
        text = tsv.read_text(encoding='latin-1').replace('LauncherTest:Padding/Bay.slave\t0\tBay', 'LauncherTest:Padding/Bay.slave\t1\tBay', 1)
        tsv.write_text(text, encoding='latin-1')
        with self.assertRaisesRegex(RuntimeError, 'Search launch start'):
            smoke.verify_search_launch(self.shared, 'live')

    def test_search_launch_verification_names_the_missing_stage(self):
        self.write_search_launch_states()
        tsv = self.shared / 'choice-states.tsv'
        kept = tsv.read_text(encoding='latin-1').split('H\tdown-third')[0]
        tsv.write_text(kept, encoding='latin-1')
        with self.assertRaisesRegex(RuntimeError, 'no down-third observation'):
            smoke.verify_search_launch(self.shared, 'live')

    def test_search_keyboard_driver_keeps_stage_names_and_keys_in_step(self):
        source = (smoke.ROOT / 'tests/winuae/search_keyboard_input.h').read_text(encoding='ascii')
        names = re.findall(r'"([a-z-]+)"', source.split('searchKeyStageNames[] = {')[1].split('};')[0])
        keys = source.split('searchKeyStageKeys[][SEARCH_STAGE_KEYS] = {')[1].split('};')[0].count('{')
        self.assertEqual(names, [step[0] for step in smoke.SEARCH_LAUNCH_STEPS])
        self.assertEqual(keys, len(names) + 1)  # The final Return has no observation.
        self.assertNotIn('struct SearchKeyStage', source)

    def test_packaged_launch_installs_its_list_after_extracting_the_exact_archive(self):
        archive = self.work / 'release.lha'
        archive.write_bytes(b'prebuilt archive')
        stem = smoke.PACKAGE_DRAWER
        names = (stem, f'{stem}.000', f'{stem}.info', f'{stem}.000.info', f'{stem}.guide', 'genre-suggestions.txt', 'LICENSE')
        archive.with_suffix('.lha.manifest.json').write_text(json.dumps({
            'archive_sha256': hashlib.sha256(archive.read_bytes()).hexdigest(),
            'files': dict.fromkeys(names, hashlib.sha256(b'').hexdigest()),
        }), encoding='ascii')
        plan, = self.plans('--native', '--packaged', '--archive', str(archive), '--launch', 'whdload')
        self.assertEqual(plan.driver, ('native-input', 'packaged-launch', 'whdload'))
        def probe(shared, source, **kwargs):
            (shared / source).touch()

        with mock.patch.object(smoke, 'build_probe', side_effect=probe) as build_probe, \
                contextlib.redirect_stdout(io.StringIO()):
            smoke.stage_test(self.shared, plan)
        build_probe.assert_any_call(self.shared, 'launch-fixture', launch_image_tooltype=True)
        script = (self.shared / 'run').read_text()
        copy = f'C:Copy LauncherTest:{smoke.SNAPSHOT_FILE} LauncherTest:{stem}/{smoke.SNAPSHOT_FILE}\n'
        self.assertLess(script.index('C:LhA x'), script.index(copy))
        self.assertLess(script.index(copy), script.index('C:Run'))

        drawer = self.shared / smoke.PACKAGE_DRAWER
        for name in (*names, smoke.SNAPSHOT_FILE):
            member = drawer / name
            member.parent.mkdir(parents=True, exist_ok=True)
            member.touch()
        self.assertEqual(smoke.verify_package(self.shared, plan.options), drawer)
        (drawer / 'genre-suggestions.txt').unlink()
        with self.assertRaisesRegex(RuntimeError, 'Unexpected installed files'):
            smoke.verify_package(self.shared, plan.options)

    def test_choice_locale_screen_uses_pal_super_high_res_laced(self):
        stock = bytes.fromhex('464f524d000000365052454650524844000000060000000000005343524d0000001c'
                              '0000000000000000000000000000000000029004ffffffff00020001')
        disk = self.work / 'test.hdf'
        prefs = 'Prefs/Env-Archive/Sys/ScreenMode.prefs'
        staged = self.work / 'choice-screenmode.prefs'

        def tool(_disk, operation, name, target, *args, **kwargs):
            self.assertEqual(name, prefs)
            if operation == 'read':
                self.assertTrue(kwargs['read_only'])
                Path(target).write_bytes(stock)

        with mock.patch.object(smoke, 'disk_tool', side_effect=tool) as mocked:
            smoke.stage_choice_screen_preferences(disk, self.work)
        self.assertEqual(staged.read_bytes(), stock[:50] + bytes.fromhex('00029024050002000002') + stock[60:])
        mocked.assert_called_with(disk, 'delete', prefs, '+', 'write', str(staged), prefs)

    def test_choice_locales_stage_and_verify_producer_bytes_in_two_reopen_locales(self):
        plans = self.plans('--native', '--workflow', 'choice-locales')
        self.assertEqual([(plan.driver[1], plan.fixture_from) for plan in plans], [
            ('choice-fr', None), ('choice-de-reopen', 0), ('choice-en-reopen', 0),
            ('choice-de', None), ('choice-fr-reopen', 3), ('choice-en-reopen', 3),
        ])
        outputs = []

        def stage_member(plan, _members):
            shared = self.shared / str(len(outputs))
            shared.mkdir()
            smoke.stage_test(shared, plan)
            args = plan.options
            self.assertIn(f'native-input {plan.name}', (shared / 'run').read_text())
            self.assertEqual((shared / 'genre-suggestions.txt').read_text(encoding='latin-1').splitlines(),
                             ['Keine Angabe', 'Non précisé', 'Unspecified'])
            before = smoke.smoke_snapshot(shared, 'before')
            current = shared / smoke.SNAPSHOT_FILE
            self.assertEqual(current.read_bytes(), before.read_bytes())
            if plan.fixture_from is None:
                source = smoke.decode_snapshot(before.read_bytes())
                self.assertIn(b'"";"Unknown";"";"";0;0;"";"Blank";', source)
                stages = {name: smoke.encode_snapshot(content) for name, content in
                          smoke.choice_locale_expected_snapshots(source, smoke.CHOICE_LOCALES[plan.name][0]).items()}
                for stage, data in stages.items():
                    smoke.smoke_snapshot(shared, stage).write_bytes(data)
                (before.parent / 'saves.log').write_bytes(b'SSSS')
                current.write_bytes(stages['add-unset'])
                self.assertEqual([row[2] for row in smoke.smoke_csv_records(shared, current)][:5],
                                 [b'Unknown', b'Unknown', b'Non pr\xe9cis\xe9', b'Keine Angabe', b'Unspecified'])
                checkpoint = smoke.smoke_snapshot(shared, 'info-cancel')
                checkpoint.write_bytes(smoke.encode_snapshot(source.replace(
                    b'"";"Unknown";"";"";0;0;"";"Blank";', b'"";"Different";"";"";0;0;"";"Blank";')))
                with self.assertRaisesRegex(RuntimeError, 'info-cancel: saved location or record fields'):
                    smoke.verify_saved_list(shared, args)
                checkpoint.write_bytes(before.read_bytes())
                rank_changed = bytearray(before.read_bytes())
                rank_changed[len(b'GRWBLIB\x03') + 2 + 2:len(b'GRWBLIB\x03') + 2 + 4] = b'\x12\x34'
                checkpoint.write_bytes(rank_changed)
                with self.assertRaisesRegex(RuntimeError, 'info-cancel: Cancel changed the saved snapshot bytes'):
                    smoke.verify_saved_list(shared, args)
                checkpoint.write_bytes(before.read_bytes())
                checkpoint = smoke.smoke_snapshot(shared, 'add-unset')
                checkpoint.write_bytes(smoke.encode_snapshot(smoke.decode_snapshot(stages['add-unset']).replace(
                    b'"Unspecified";"";"";0;0;"";"English Literal";',
                    b'"Unknown";"";"";0;0;"";"English Literal";')))
                with self.assertRaisesRegex(RuntimeError, 'add-unset: saved location or record fields'):
                    smoke.verify_saved_list(shared, args)
                checkpoint.write_bytes(stages['add-unset'])
            else:
                producer = outputs[plan.fixture_from] / smoke.LIBRARY_SNAPSHOTS / 'after-exit.csv'
                self.assertEqual(before.read_bytes(), producer.read_bytes())
                self.assertEqual((before.parent / 'expected.records').read_bytes(),
                                 producer.with_suffix('.records').read_bytes())
                current.write_bytes(before.read_bytes() + b'changed')
                with self.assertRaisesRegex(RuntimeError, 'modified the saved game list'):
                    smoke.verify_saved_list(shared, args)
                current.write_bytes(before.read_bytes())

            smoke.verify_saved_list(shared, args)
            outputs.append(shared)
            return shared

        with mock.patch.object(smoke, 'stage_build', return_value=''),              mock.patch.object(smoke, 'build_probe'), mock.patch.object(smoke, 'verify_choice_locale_trace'),              mock.patch.object(smoke, 'run_guest', side_effect=stage_member), contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(smoke.run_plans(plans), outputs)

        final = smoke.smoke_snapshot(outputs[0], 'after-exit')
        records = final.with_suffix('.records')
        records.write_bytes(records.read_bytes() + b'\n')
        damaged = plans[1].with_fixture(final, records)
        with self.assertRaisesRegex(RuntimeError, 'producer snapshot does not match its verified hashes'):
            smoke.stage_smoke_library(self.work, damaged.options)

    def test_choice_snapshot_comparison_ignores_only_title_rank_hints(self):
        expected = smoke.launch_csv('whdload')
        encoded = bytearray(smoke.encode_snapshot(expected))
        offset = len(b'GRWBLIB\x03')
        while True:
            length = int.from_bytes(encoded[offset:offset + 2], 'big')
            offset += 2
            if not length:
                break
            offset += length
        first_length = int.from_bytes(encoded[offset:offset + 2], 'big')
        self.assertGreater(first_length, 4)
        encoded[offset + 2:offset + 4] = b'\x12\x34'
        self.assertTrue(smoke.snapshot_matches_csv(bytes(encoded), expected))
        self.assertTrue(smoke.snapshot_matches_csv(smoke.encode_snapshot(expected), expected))
        self.assertFalse(smoke.snapshot_matches_csv(expected, expected))
        self.assertFalse(smoke.snapshot_matches_csv(b'GRWBLIB\x03\0\x05x', expected))

        changed = expected.replace(b'"Launch Fixture"', b'"Changed Fixture"', 1)
        self.assertFalse(smoke.snapshot_matches_csv(smoke.encode_snapshot(changed), expected))

        extra_empty_title = bytearray(smoke.encode_snapshot(expected))
        offset = len(b'GRWBLIB\x03')
        while (length := int.from_bytes(extra_empty_title[offset:offset + 2], 'big')):
            offset += 2 + length
        offset += 2  # Skip the empty location-section terminator.
        frame_length = int.from_bytes(extra_empty_title[offset:offset + 2], 'big')
        payload_start, payload_end = offset + 2, offset + 2 + frame_length
        payload = bytearray(extra_empty_title[payload_start:payload_end])
        present = int.from_bytes(payload[2:4], 'big') | 1
        payload[2:4] = present.to_bytes(2, 'big')
        payload[4:4] = b'\0'  # Add an explicit empty custom-title field.
        replacement = len(payload).to_bytes(2, 'big') + payload
        extra_empty_title[offset:payload_end] = replacement
        self.assertFalse(smoke.snapshot_matches_csv(bytes(extra_empty_title), expected))

    def test_choice_locale_english_reopen_checks_display_caption_and_raw_value(self):
        from scenarios import CHOICE_LOCALES

        plan = self.plans('--native', '--workflow', 'choice-locales')[2]
        language, reopen = CHOICE_LOCALES[plan.name]
        records = smoke.smoke_csv_records(self.shared, plan.options.fixture)
        labels = ['Genre', 'Keine Angabe', 'Non précisé', '[1] Unspecified', 'Unspecified']
        values = ['', 'Keine Angabe', 'Non précisé', 'Unknown', 'Unspecified']
        trace = self.shared / 'choice-states.tsv'
        lines = []
        for position, (stage, genre, selection) in enumerate((
            ('wide-all', 0, ''), ('unset-filter', 3, ''), ('blank', 3, 'Blank'), ('legacy', 3, 'Legacy'),
            ('compact-unset', 3, 'Legacy'), ('french-filter', 2, ''), ('french', 2, 'French'),
            ('german-filter', 1, ''), ('german', 1, 'German'),
            ('english-filter', 4, ''), ('english', 4, 'English'),
        )):
            compact = int(position >= 4)
            lines.extend((
                f'H\tlocale-{stage}\t{position}\t1\t0\t0\t0\t{440 if compact else 640}\t440\t70',
                'L\t0\t0\t\tView', 'C\t0\t0\t\tChipset',
                '\t'.join(('G', str(genre), '0', values[genre], *labels)),
            ))
            visible = [row for row in records if not genre or row[2].decode('latin-1') == values[genre]]
            paths = [row[3].decode('latin-1') for row in visible]
            for row, path in zip(visible, paths):
                lines.append(f'R\t{path}\t{row[0]}\t{row[1].decode("latin-1")}\t{row[10]}\t{row[11]}')
            if selection:
                path = f'Games:Genres/{selection}.slave'
                detail_genre = 'Genre: ' + (values[genre] if genre != 3 else '-')
                lines += [f'S\t{paths.index(path)}\t0\t{path}\t0', f'D\t{detail_genre}']
            else:
                lines += ['S\t-1\t1\t\t-1', 'D\t']
        text = '\n'.join(lines) + '\n'
        trace.write_text(text, encoding='latin-1')
        smoke.verify_choice_locale_trace(self.shared, language, reopen, {'before': records})
        trace.write_text(text.replace('D\tGenre: ', 'D\tGenre - '), encoding='latin-1')
        with self.assertRaisesRegex(RuntimeError, 'selected row or its genre caption does not match'):
            smoke.verify_choice_locale_trace(self.shared, language, reopen, {'before': records})
        missing_genre = 'S\t0\t0\tGames:Genres/Blank.slave\t0\nD\tGenre: -\n'
        self.assertIn(missing_genre, text)
        trace.write_text(text.replace(missing_genre, missing_genre[:-2] + 'Unspecified\n'), encoding='latin-1')
        with self.assertRaisesRegex(RuntimeError, 'selected row or its genre caption does not match'):
            smoke.verify_choice_locale_trace(self.shared, language, reopen, {'before': records})
        trace.write_text(text.replace('G\t3\t0\tUnknown\t', 'G\t3\t0\tUnspecified\t', 1), encoding='latin-1')
        with self.assertRaisesRegex(RuntimeError, 'incorrect live genre captions or value'):
            smoke.verify_choice_locale_trace(self.shared, language, reopen, {'before': records})

    def test_game_edit_reopens_its_saved_output(self):
        edit, reopen = self.plans('--native', '--workflow', 'game-edit')
        self.assertEqual(edit.driver, ('native-input', 'game-edit'))
        self.assertEqual(reopen.driver, ('native-input', 'edit-reopen'))
        outputs = [self.work / name for name in ('edited', 'reopened')]
        with mock.patch.object(smoke, 'run_guest', side_effect=outputs) as run:
            smoke.run_plans((edit, reopen))
        staged = smoke.smoke_snapshot(outputs[0], 'after-exit')
        self.assertEqual([call.args[0].options.fixture for call in run.call_args_list], [edit.options.fixture, staged])
        self.assertEqual(run.call_args_list[1].args[0].options.fixture_records, staged.with_suffix('.records'))

    def test_french_instance_title_editor_plan_uses_a_pal_fixture_catalog(self):
        plan, = self.plans('--native', '--workflow', 'game-edit-instance-fr')
        self.assertEqual(plan.driver, ('native-input', 'game-edit-title-instance'))
        self.assertEqual(plan.options.fixture.name, 'game-edit-instance-gameslist.csv')
        self.assertEqual(plan.options.test_catalog, 'french-editor')
        self.assertEqual(plan.options.test_locale, 'french')

    def test_pal_high_res_noninterlaced_screen_preferences(self):
        stock = bytes.fromhex('464f524d000000365052454650524844000000060000000000005343524d0000001c'
                              '0000000000000000000000000000000000029004ffffffff00020001')
        disk = self.work / 'test.hdf'
        prefs = 'Prefs/Env-Archive/Sys/ScreenMode.prefs'
        staged = self.work / 'choice-screenmode.prefs'

        def tool(_disk, operation, name, target, *args, **kwargs):
            self.assertEqual(name, prefs)
            if operation == 'read':
                self.assertTrue(kwargs['read_only'])
                Path(target).write_bytes(stock)

        with mock.patch.object(smoke, 'disk_tool', side_effect=tool):
            smoke.stage_choice_screen_preferences(disk, self.work, 0x00029000, 640, 256, 2)
        self.assertEqual(staged.read_bytes(), stock[:50] + bytes.fromhex('00029000028001000002') + stock[60:])

    def stage_game_info_genre_capture(self, shared, selected, legacy=None, picker_selection=None):
        catalog = sorted((smoke.ROOT / 'assets/genre-suggestions.txt').read_text(encoding='ascii').splitlines())
        labels = ['Unspecified', *catalog]
        if legacy:
            labels.append(legacy)
        fields = ['Game Information', str(selected), *labels]
        (shared / 'editor-genres.tsv').write_text('\t'.join(fields) + '\n', encoding='ascii')
        if picker_selection is not None:
            geometry = (
                f'265 89 368 167 6 12 356 133 {picker_selection} 1027 133 1160 {len(labels)}'
            )
            capture = [geometry, *labels, 'button 359 246', 'button 538 246']
            (shared / 'genre-picker.txt').write_text('\n'.join(capture) + '\n', encoding='ascii')

    def test_instance_title_save_verifier_rejects_a_persisted_custom_suffix(self):
        shared = self.work / 'shared-instance-title'
        snapshots = shared / smoke.LIBRARY_SNAPSHOTS
        snapshots.mkdir(parents=True)
        fixture = smoke.TESTS / 'fixtures/game-edit-instance-gameslist.csv'
        saved = shared / smoke.SNAPSHOT_FILE
        shutil.copyfile(fixture, saved)
        (snapshots / 'saves.log').write_bytes(b'S')
        self.stage_game_info_genre_capture(shared, 144, 'Arcade', picker_selection=143)
        options = self.plans('--native', '--workflow', 'game-edit-instance-fr')[0].options
        smoke.verify_saved_list(shared, options)

        persisted = fixture.read_bytes().replace(b'\n@\n"";', b'\n@\n"alpha [2]";', 1)
        self.assertNotEqual(persisted, saved.read_bytes())
        saved.write_bytes(persisted)
        with self.assertRaisesRegex(RuntimeError, 'custom Title'):
            smoke.verify_saved_list(shared, options)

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
