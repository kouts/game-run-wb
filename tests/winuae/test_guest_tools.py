#!/usr/bin/env python3
"""Host-only checks for staging guest tools onto disposable WinUAE disks."""
import contextlib
import hashlib
import io
from pathlib import Path
import tempfile
import unittest
from unittest import mock

import smoke

STARTUP = b'C:SetPatch QUIET\nLoadWB\nEndCLI >NIL:\n'
CONFIG = 'use_gui=yes\nhardfile2=old\nuaehf0=old\n'


@unittest.skipUnless(smoke.XDFTOOL.is_file(), 'amitools xdftool is not installed')
class GuestToolTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.tools = self.root / 'guest-tools'
        for name, value in (('BASE', self.root), ('GUEST_TOOLS', self.tools),
                            ('windows_path', lambda path: rf'C:\t\{Path(path).name}')):
            patch = mock.patch.object(smoke, name, value)
            patch.start()
            self.addCleanup(patch.stop)

    def baseline(self, *installed):
        disk = self.root / 'baseline.hdf'
        disk.unlink(missing_ok=True)
        startup = self.root / 'startup'
        startup.write_bytes(STARTUP)
        commands = ['create', 'size=2Mi', '+', 'format', 'System', 'ffs']
        for path in ('C', 'Libs', 'S', 'Expansion'):
            commands += ['+', 'makedir', path]
        commands += ['+', 'write', str(startup), 'S/Startup-Sequence']
        for path in installed:
            source = self.root / f'baseline-{path.replace("/", "-")}'
            source.write_bytes(f'baseline {path}'.encode())
            if path == 'Expansion/MUI':
                commands += ['+', 'makedir', path]
                path += '/muimaster.library'
            commands += ['+', 'write', str(source), path]
        smoke.disk_tool(disk, *commands)
        (self.root / 'baseline.uae').write_text(CONFIG, encoding='cp1252')
        return hashlib.sha256(disk.read_bytes()).digest()

    def tool(self, path):
        source = self.tools / path
        source.parent.mkdir(parents=True, exist_ok=True)
        source.write_bytes(f'guest-tools {path}'.encode())

    def prepare(self, *argv):
        args = smoke.parse_options(list(argv))
        plans = smoke.plan_scenarios(args)
        plan = next(plan for plan in plans if plan.options.mui == args.mui)
        smoke.check_guest_tools(plans, self.root / 'baseline.hdf')
        work = Path(tempfile.mkdtemp(dir=self.root))
        shared = work / 'shared'
        shared.mkdir()

        def stage(shared, plan):
            (shared / 'launch-fixture').write_bytes(b'launch fixture')
        with mock.patch.object(smoke, 'stage_test', side_effect=stage), \
             contextlib.redirect_stdout(io.StringIO()):
            smoke.prepare_guest(plan, work, shared)
        return work

    def read(self, work, path):
        output = work / 'read'
        output.unlink(missing_ok=True)
        smoke.disk_tool(work / 'test.hdf', 'read', path, str(output), read_only=True)
        return output.read_bytes()

    def test_vanilla_baseline_gets_each_tool_only_where_needed(self):
        digest = self.baseline()
        for path in ('C/LhA', 'C/WHDLoad', 'Libs/openurl.library', smoke.MUI_TOOL):
            self.tool(path)
        cases = (
            (('--native', '--packaged'), {'C/LhA'}, False),
            (('--native', '--workflow', 'real-whdload'), {'C/WHDLoad'}, False),
            (('--native', '--workflow', 'game-information'), {'Libs/openurl.library'}, False),
            (('--mui-scan',), {smoke.MUI_TOOL}, True),
            (('--native', '--launch', 'whdload'), set(), False),
        )
        for argv, staged, mounted in cases:
            with self.subTest(argv=argv):
                work = self.prepare(*argv)
                record = work / 'shared/guest-tools.txt'
                names = {line.split()[0] for line in record.read_text().splitlines()} if record.exists() else set()
                self.assertEqual(names, staged)
                for path in staged - {smoke.MUI_TOOL}:
                    self.assertEqual(self.read(work, path), (self.tools / path).read_bytes())
                config = (work / 'test.uae').read_text(encoding='cp1252')
                startup = self.read(work, 'S/Startup-Sequence')
                self.assertEqual('uaehf2=dir,ro,DH2:IGTOOLS:C:\\t\\guest-tools,-128' in config, mounted)
                self.assertEqual(b'C:Assign MUI: IGTOOLS:MUI\n' in startup, mounted)
                self.assertEqual(smoke.disk_has(work / 'test.hdf', 'C/WHDLoad'),
                                 'C/WHDLoad' in staged or '--launch' in argv)
        self.assertEqual(self.read(work, 'C/WHDLoad'), b'launch fixture')
        self.assertFalse(smoke.disk_has(work / 'test.hdf', 'C/Real-WHDLoad'))
        self.assertEqual(hashlib.sha256((self.root / 'baseline.hdf').read_bytes()).digest(), digest)

    def test_preconfigured_baseline_keeps_its_tools(self):
        self.baseline('C/LhA', 'C/WHDLoad', 'Expansion/MUI')
        work = self.prepare('--native', '--packaged')
        self.assertEqual(self.read(work, 'C/LhA'), b'baseline C/LhA')
        self.assertFalse(smoke.disk_has(work / 'test.hdf', 'Expansion/MUI'))
        work = self.prepare('--native', '--launch', 'whdload')
        self.assertEqual(self.read(work, 'C/Real-WHDLoad'), b'baseline C/WHDLoad')
        self.assertEqual(self.read(work, 'C/WHDLoad'), b'launch fixture')
        work = self.prepare('--mui-scan')
        self.assertNotIn('uaehf2=', (work / 'test.uae').read_text(encoding='cp1252'))
        self.assertTrue(smoke.disk_has(work / 'test.hdf', 'Expansion/MUI'))
        self.tool('C/LhA')
        work = self.prepare('--native', '--packaged')
        self.assertEqual(self.read(work, 'C/LhA'), b'guest-tools C/LhA')

    def test_missing_tools_fail_before_boot(self):
        self.baseline()
        for argv, missing in ((('--native', '--packaged'), 'C/LhA'),
                              (('--native', '--workflow', 'real-whdload'), 'C/WHDLoad'),
                              (('--native', '--workflow', 'game-information'), 'Libs/openurl.library'),
                              (('--compare', 'genre'), smoke.MUI_TOOL)):
            with self.subTest(argv=argv):
                args = smoke.parse_options(list(argv))
                with self.assertRaisesRegex(RuntimeError, str(self.tools / missing)):
                    smoke.check_guest_tools(smoke.plan_scenarios(args), self.root / 'baseline.hdf')


if __name__ == '__main__':
    unittest.main()
