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
        self.rows = [f'0;"Game {index}";"Unknown";"BENCH:Games/{index}.slave";0;0;0;0;0\n'
                     for index in range(demo.GAME_COUNT)]

    def test_fixture_requires_distinct_visible_games_on_bench(self):
        self.fixture.write_text(''.join(self.rows), encoding='ascii')
        self.assertEqual(demo.fixture_rows(self.fixture), demo.GAME_COUNT)
        for last, error in (
            (self.rows[0], 'distinct game rows'),
            (self.rows[-1].replace('BENCH:', 'Games:'), 'BENCH:Games slave path'),
            (self.rows[-1][:-4] + '1;0\n', 'visible saved-list record'),
            ('', 'distinct game rows'),
        ):
            with self.subTest(error=error, last=last):
                self.fixture.write_text(''.join(self.rows[:-1]) + last, encoding='ascii')
                with self.assertRaisesRegex(ValueError, error):
                    demo.fixture_rows(self.fixture)

    def test_stage_control_seeds_the_location_and_clears_favourites(self):
        self.fixture.write_text(''.join(self.rows), encoding='ascii')
        binary = self.work / 'native'
        binary.write_bytes(b'test binary')
        shared = self.work / 'control'
        demo.stage_control(shared, {'fixture': self.fixture, 'binary': binary})
        staged = shared / 'gameslist.csv'
        self.assertEqual(staged.read_bytes(), smoke.location_header(['BENCH:Games']) + self.fixture.read_bytes())
        self.assertEqual(demo.fixture_rows(staged), demo.GAME_COUNT)
        self.assertEqual((shared / smoke.PACKAGE_DRAWER).read_bytes(), binary.read_bytes())
        self.assertEqual((shared / smoke.PREFERENCES_FILE).read_text(), 'start_with_favorites=0\n')
        self.assertEqual({file.name for file in shared.iterdir()}, {
            smoke.PACKAGE_DRAWER, 'gameslist.csv', smoke.PREFERENCES_FILE,
            'genres', f'{smoke.PACKAGE_DRAWER}.guide', 'run', 'launch-app',
        })

    def test_stage_control_preserves_an_existing_location_header(self):
        self.fixture.write_bytes(b'@locations\nPBENCH:Games\nDBENCH:Games\n@\n' + ''.join(self.rows).encode('ascii'))
        shared = self.work / 'control'
        demo.stage_control(shared, {'fixture': self.fixture})
        self.assertEqual((shared / 'gameslist.csv').read_bytes(), self.fixture.read_bytes())
