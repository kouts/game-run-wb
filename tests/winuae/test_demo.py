"""Exercise the manual demo's saved-list validation and guest staging."""

from pathlib import Path
import tempfile
import unittest

import demo
import smoke


class DemoTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.work = Path(directory.name)
        self.fixture = self.work / 'library.csv'
        self.rows = [f'"";"Unknown";"";"";0;0;"";"Game {index}";"BENCH:Games/{index}.slave";0;0;0;0;0;0;0\n'
                     for index in range(demo.GAME_COUNT)]

    def write_fixture(self, rows, header=smoke.EMPTY_SNAPSHOT):
        self.fixture.write_text(header + ''.join(rows), encoding='ascii')

    def test_fixture_requires_distinct_visible_games_on_bench(self):
        self.write_fixture(self.rows)
        self.assertEqual(demo.fixture_rows(self.fixture), demo.GAME_COUNT)
        for last, error in (
            (self.rows[0], 'distinct game rows'),
            (self.rows[-1].replace('BENCH:', 'Games:'), 'BENCH:Games slave path'),
            (self.rows[-1][:-8] + '1;0;0;0\n', 'visible saved-list record'),
            ('', 'distinct game rows'),
        ):
            with self.subTest(error=error, last=last):
                self.write_fixture([*self.rows[:-1], last])
                with self.assertRaisesRegex(ValueError, error):
                    demo.fixture_rows(self.fixture)

    def test_stage_control_seeds_the_location_and_clears_favourites(self):
        self.write_fixture(self.rows)
        binary = self.work / 'native'
        binary.write_bytes(b'test binary')
        shared = self.work / 'control'
        demo.stage_control(shared, {'fixture': self.fixture, 'binary': binary})
        staged = shared / smoke.SNAPSHOT_FILE
        expected = smoke.location_header(['BENCH:Games']) + ''.join(self.rows).encode('ascii')
        self.assertEqual(staged.read_bytes(), smoke.encode_snapshot(expected))
        self.assertEqual(demo.fixture_rows(staged), demo.GAME_COUNT)
        self.assertEqual((shared / smoke.PACKAGE_DRAWER).read_bytes(), binary.read_bytes())
        self.assertEqual((shared / smoke.PREFERENCES_FILE).read_text(), 'start_with_favorites=0\n')
        self.assertEqual({file.name for file in shared.iterdir()}, {
            smoke.PACKAGE_DRAWER, smoke.SNAPSHOT_FILE, smoke.PREFERENCES_FILE,
            'genre-suggestions.txt', f'{smoke.PACKAGE_DRAWER}.guide', 'run', 'launch-app',
        })

    def test_stage_control_preserves_an_existing_location_header(self):
        self.write_fixture(self.rows, smoke.SNAPSHOT_MARKER + 'PBENCH:Games\nDBENCH:Games\n@\n')
        shared = self.work / 'control'
        demo.stage_control(shared, {'fixture': self.fixture})
        self.assertEqual((shared / smoke.SNAPSHOT_FILE).read_bytes(), smoke.encode_snapshot(self.fixture.read_bytes()))
