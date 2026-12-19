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
        plan, = plans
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
        for path in ('C/LhA', 'C/WHDLoad'):
            self.tool(path)
        cases = (
            (('--native', '--packaged'), {'C/LhA'}),
            (('--native', '--workflow', 'real-whdload'), {'C/WHDLoad'}),
            (('--native', '--launch', 'whdload'), set()),
        )
        for argv, staged in cases:
            with self.subTest(argv=argv):
                work = self.prepare(*argv)
                record = work / 'shared/guest-tools.txt'
                names = {line.split()[0] for line in record.read_text().splitlines()} if record.exists() else set()
                self.assertEqual(names, staged)
                for path in staged:
                    self.assertEqual(self.read(work, path), (self.tools / path).read_bytes())
                self.assertEqual(smoke.disk_has(work / 'test.hdf', 'C/WHDLoad'),
                                 'C/WHDLoad' in staged or '--launch' in argv)
        self.assertEqual(self.read(work, 'C/WHDLoad'), b'launch fixture')
        self.assertFalse(smoke.disk_has(work / 'test.hdf', 'C/Real-WHDLoad'))
        self.assertEqual(hashlib.sha256((self.root / 'baseline.hdf').read_bytes()).digest(), digest)

    def test_only_guests_that_restore_normal_speed_boot_unthrottled(self):
        self.baseline()
        for argv, unthrottled in ((('--native', '--sort'), True), ((), False)):
            with self.subTest(argv=argv):
                config = (self.prepare(*argv) / 'test.uae').read_text(encoding='cp1252')
                self.assertEqual('warp=true' in config.splitlines(), unthrottled)
                shared = Path(tempfile.mkdtemp(dir=self.root))
                plan, = smoke.plan_scenarios(smoke.parse_options(list(argv)))
                with mock.patch.object(smoke, 'stage_build', return_value=''), \
                     mock.patch.object(smoke, 'build_probe'), contextlib.redirect_stdout(io.StringIO()):
                    smoke.stage_test(shared, plan)
                commands = (shared / 'run').read_text().splitlines()
                self.assertEqual(commands[2].startswith('LauncherTest:native-input normal-speed '), unthrottled)

    def test_builds_are_reused_only_for_identical_inputs(self):
        def compile_probe(*command, **_options):
            (Path(command[1]) / command[-1]).write_bytes(b'executable')

        with mock.patch.object(smoke, 'BUILT', {}), \
             mock.patch.object(smoke, 'run', side_effect=compile_probe) as run:
            for flags, builds in (('', 1), ('', 1), ('-DSMOKE_SCAN_OUTCOMES', 2)):
                shared = Path(tempfile.mkdtemp(dir=self.root))
                smoke.build_probe(shared, 'native-input', extra_cflags=flags)
                self.assertEqual((shared / 'native-input').read_bytes(), b'executable')
                self.assertEqual(run.call_count, builds)

    def test_builds_are_not_reused_after_the_date_or_toolchain_changes(self):
        output = self.root / 'output'
        config = self.root / 'config'
        config.mkdir()
        for name in ('gcc-image', 'vbcc-image'):
            (config / name).write_text('first')
        with mock.patch.object(smoke, 'BUILT', {}), mock.patch.object(smoke, 'ROOT', self.root), \
             mock.patch.object(smoke.time, 'strftime', return_value='2026-12-15') as date, \
             mock.patch.object(smoke, 'run', side_effect=lambda *_args: output.write_bytes(b'built')) as run:
            smoke.build_once('inputs', output, 'build')
            smoke.build_once('inputs', output, 'build')
            self.assertEqual(run.call_count, 1)
            date.return_value = '2026-12-16'
            smoke.build_once('inputs', output, 'build')
            for builds, name in enumerate(('gcc-image', 'vbcc-image'), 3):
                (config / name).write_text('second')
                smoke.build_once('inputs', output, 'build')
                self.assertEqual(run.call_count, builds)

    def test_running_check_includes_the_configured_emulator(self):
        with mock.patch.object(smoke, 'EXE', r"D:\Tools\Test's UAE [1].exe"), \
             mock.patch.object(smoke, 'powershell', return_value='RUNNING') as powershell:
            self.assertTrue(smoke.winuae_is_running())
        self.assertIn("$_ -in 'winuae','winuae64','Test''s UAE [1]' ", powershell.call_args.args[0])

    def test_preconfigured_baseline_keeps_its_tools(self):
        self.baseline('C/LhA', 'C/WHDLoad', 'Expansion/MUI')
        work = self.prepare('--native', '--packaged')
        self.assertEqual(self.read(work, 'C/LhA'), b'baseline C/LhA')
        self.assertFalse(smoke.disk_has(work / 'test.hdf', 'Expansion/MUI'))
        work = self.prepare('--native', '--launch', 'whdload')
        self.assertEqual(self.read(work, 'C/Real-WHDLoad'), b'baseline C/WHDLoad')
        self.assertEqual(self.read(work, 'C/WHDLoad'), b'launch fixture')
        self.tool('C/LhA')
        work = self.prepare('--native', '--packaged')
        self.assertEqual(self.read(work, 'C/LhA'), b'guest-tools C/LhA')

    def test_missing_tools_fail_before_boot(self):
        self.baseline()
        for argv, missing in ((('--native', '--packaged'), 'C/LhA'),
                              (('--native', '--workflow', 'real-whdload'), 'C/WHDLoad')):
            with self.subTest(argv=argv):
                args = smoke.parse_options(list(argv))
                with self.assertRaisesRegex(RuntimeError, str(self.tools / missing)):
                    smoke.check_guest_tools(smoke.plan_scenarios(args), self.root / 'baseline.hdf')


if __name__ == '__main__':
    unittest.main()
