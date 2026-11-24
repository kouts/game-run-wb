import csv
from pathlib import Path
import tempfile
import unittest

import smoke
from ui_bench import PHASES, ROOT_PATH, STAGES, read_measurements, write_fixture


class UIBenchmarkTests(unittest.TestCase):
    def test_fixed_lists_match_search_favourites_and_preview_fixtures(self):
        for size in (1000, 3000):
            with self.subTest(size=size), tempfile.TemporaryDirectory() as directory:
                work = Path(directory)
                write_fixture(work, size)
                with (work / 'gameslist.csv').open(encoding='ascii', newline='') as stream:
                    rows = list(csv.reader(stream, delimiter=';', strict=True))
                self.assertEqual(len(rows), size)
                self.assertEqual([row[1] for row in rows], sorted(row[1] for row in rows))
                self.assertEqual([row[3] for row in rows],
                                 [f'{ROOT_PATH}/{i:04d}/Run.slave' for i in range(1, size + 1)])
                self.assertEqual(sum('alp' in row[1].lower() for row in rows), size // 2)
                self.assertEqual(sum('alph' in row[1].lower() for row in rows), size // 4)
                self.assertFalse(any('alphx' in row[1].lower() for row in rows))
                self.assertEqual([i for i, row in enumerate(rows, 1) if row[4] == '1'],
                                 list(range(4, size + 1, 4)))
                self.assertEqual((work / 'igame.iff').read_bytes(),
                                 (smoke.ROOT / 'assets/igame.iff').read_bytes())
                self.assertTrue((work / 'UiGames/0002/igame.iff').is_file())
                self.assertTrue((work / 'UiGames/0003/Run.info').is_file())
                self.assertFalse((work / 'UiGames/0004').exists())

    def test_measurements_require_all_stages_and_real_activity(self):
        counts = {('startup', 'csv-load'): 1, ('startup', 'window-open'): 1,
                  ('startup', 'startup-ready'): 1, ('search-1', 'list'): 6, ('search-2', 'list'): 6,
                  ('groups', 'list'): 4, ('navigation', 'move'): 12}
        lines = ['frequency 100']
        for stage in STAGES:
            lines.append(f'memory {stage} 101 99 1000 1003')
            for phase in PHASES:
                lines.append(f'phase {stage} {phase} 10 {counts.get((stage, phase), 0)}')
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'ui-perf.txt'
            text = '\n'.join(lines) + '\n'
            path.write_text(text, encoding='ascii')
            result = read_measurements(path)
            nav = result['stages']['navigation']
            self.assertEqual(nav['phases']['move'], dict(ticks=10, calls=12, seconds=.1))
            self.assertEqual(nav['memory']['chip_delta'], -2)
            self.assertEqual(nav['memory']['fast_delta'], 3)
            path.write_text(text.replace('navigation move 10 12', 'navigation move 10 11'), encoding='ascii')
            with self.assertRaisesRegex(ValueError, '12 measured keyboard'):
                read_measurements(path)
            path.write_text(text.replace('phase groups render 10 0\n', ''), encoding='ascii')
            with self.assertRaisesRegex(ValueError, 'Incomplete phase report for groups'):
                read_measurements(path)
            path.write_text(text.replace('startup startup-ready 10 1', 'startup startup-ready 9 1'),
                            encoding='ascii')
            with self.assertRaisesRegex(ValueError, 'Startup completed before its window'):
                read_measurements(path)
