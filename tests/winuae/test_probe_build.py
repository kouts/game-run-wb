import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

import build_scan_probe
import build_ui_probe
import probe_build
import smoke

BEFORE_FORGET = '325fda610f08042c61468e4ed6cd22392c35b4e5'
BUILDERS = (build_scan_probe, build_ui_probe)
PRODUCT = 'APP_DISPLAY_NAME := Launcher\nAPP_FILE_STEM := launcher\n'
# Stands in for scripts/run-toolchain.sh and records what it was asked to build.
FAKE_TOOLCHAIN = '''#!/bin/sh
cd "$1" || exit
mkdir build
case "$5" in
native-68020) binary=build/launcher ;;
native-68000) binary=build/launcher.000 ;;
*) exit 2 ;;
esac
printf '%s %s\\n' "$5" "${SOURCE_REVISION-unset}" > "$binary"
'''


def has_revision(revision):
    try:
        smoke.run_git(smoke.ROOT, 'cat-file', '-e', f'{revision}^{{commit}}', stderr=subprocess.DEVNULL)
    except subprocess.CalledProcessError:
        return False
    return True


def commit_sources(repository):
    def git(*args):
        return smoke.run_git(
            repository, '-c', 'user.name=Test', '-c', 'user.email=test@example.invalid',
            '-c', 'commit.gpgsign=false', '-c', 'core.hooksPath=/dev/null', *args).decode().strip()

    for name in ('src/main.c', 'assets/data', 'Makefile.docker', 'config/product.mk',
                 'scripts/build-catalog.py', 'scripts/shorten-relocations.py',
                 'scripts/m68k-calls/calls.c', 'scripts/m68k-calls/build.sh',
                 'config/gcc-image', 'config/vbcc-image'):
        path = repository / name
        path.parent.mkdir(parents=True, exist_ok=True)
        contents = {'Makefile.docker': 'native-68020: build/launcher\n', 'config/product.mk': PRODUCT}
        path.write_text(contents.get(name, 'committed\n'), encoding='ascii')
    git('init', '--quiet')
    git('add', '.')
    git('commit', '--quiet', '-m', 'sources')
    return git('rev-parse', 'HEAD')


class ProbeInstrumentationTests(unittest.TestCase):
    def assert_probes_instrument(self, revision):
        # BEFORE_FORGET predates the filename change. The checkout uses snake_case.
        list_view = 'nativeListView.c' if revision == BEFORE_FORGET else 'native_list_view.c'
        preview = 'nativePreview.c' if revision == BEFORE_FORGET else 'native_preview.c'
        cases = (
            (build_scan_probe.instrument_sources, {}, 'scan_phases_capture.h',
             {'repository.c': 'scan_phases_dos.h'}),
            (build_scan_probe.instrument_sources, dict(timer_only=True), 'scan_phases_capture.h', {}),
            (build_ui_probe.instrument_sources, {}, 'ui_perf_capture.h',
             {list_view: 'ui_perf_phases.h', preview: 'ui_perf_phases.h'}),
        )
        for instrument, options, main_header, includes in cases:
            with self.subTest(probe=instrument.__module__, **options), tempfile.TemporaryDirectory() as directory:
                work = Path(directory)
                probe_build.stage_sources(work, revision)
                instrument(work, **options)
                record_view = 'library_record_view.h'
                self.assertEqual((work / 'src' / record_view).read_bytes(),
                                 (smoke.TESTS.parent / record_view).read_bytes())
                sources = [(smoke.native_main_source(work), main_header)]
                sources.extend((work / 'src' / name, header) for name, header in includes.items())
                for source, header in sources:
                    app = source.read_text()
                    self.assertIn(f'#include "{header}"', app)
                    self.assertEqual((work / 'src' / header).read_bytes(), (smoke.TESTS / header).read_bytes())

    def test_checkout_sources_accept_the_probes(self):
        self.assert_probes_instrument(None)

    def test_preview_and_settings_observers_attach_to_current_sources(self):
        with tempfile.TemporaryDirectory() as directory:
            work = Path(directory)
            probe_build.stage_sources(work, None)
            smoke.instrument_settings(work)
            smoke.instrument_preview(work)
            smoke.instrument_native_geometry(work)
            self.assertIn('recordSettingsGeometry(window, controls);', (work / 'src/native_settings_dialog.c').read_text())
            self.assertIn('recordPreviewState(&ui->preview, window);', smoke.native_main_source(work).read_text())

    def test_main_history_accepts_the_probes(self):
        if not has_revision(BEFORE_FORGET):
            self.skipTest('the first main revision is not in this checkout')
        self.assert_probes_instrument(BEFORE_FORGET)

    def test_scan_completion_follows_forgotten_row_cleanup(self):
        finish = '\tscanBenchFinish(nativeListCount(&ui->list));'
        for revision, cleanup in ((None, True), (BEFORE_FORGET, False)):
            if revision and not has_revision(revision):
                continue
            with self.subTest(revision=revision), tempfile.TemporaryDirectory() as directory:
                work = Path(directory)
                probe_build.stage_sources(work, revision)
                build_scan_probe.instrument_app(smoke.native_main_source(work))
                app = smoke.native_main_source(work).read_text()
                self.assertEqual(app.count(finish), 1)
                before = app[:app.index(finish)]
                self.assertEqual('forgetRemovedGames' in app, cleanup)
                self.assertTrue(before.endswith('\tforgetRemovedGames();\n' if cleanup else '\t\treturn FALSE;\n'))


class ProbeBuildTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.work = Path(directory.name)
        self.repository = self.work / 'repository'
        self.repository.mkdir()
        self.commit = commit_sources(self.repository)
        root = patch.object(smoke, 'ROOT', self.repository)
        root.start()
        self.addCleanup(root.stop)

    def test_git_calls_ignore_an_inherited_repository(self):
        inherited = self.work / 'inherited'
        inherited.mkdir()
        smoke.run_git(inherited, 'init', '--quiet')
        (inherited / 'staged').touch()
        smoke.run_git(inherited, 'add', '.')
        git_dir = inherited / '.git'

        def contents():
            return {path: path.read_bytes() for path in git_dir.rglob('*') if path.is_file()}

        before = contents()
        fixture, pinned = self.work / 'fixture', self.work / 'pinned'
        pinned.mkdir()
        with patch.dict(os.environ, GIT_DIR=str(git_dir), GIT_WORK_TREE=str(inherited),
                        GIT_INDEX_FILE=str(git_dir / 'index')):
            commit = commit_sources(fixture)
            with patch.object(smoke, 'ROOT', fixture):
                self.assertTrue(has_revision(commit))
                self.assertEqual(smoke.checkout_state(), (commit, False))
                self.assertEqual(probe_build.stage_sources(pinned, 'HEAD'), commit)
        self.assertEqual((pinned / 'src/main.c').read_text(), 'committed\n')
        self.assertEqual(contents(), before)

    def test_revision_excludes_checkout_changes(self):
        (self.repository / 'src/main.c').write_text('edited\n', encoding='ascii')
        (self.repository / 'config/product.mk').write_text('APP_FILE_STEM := edited\n', encoding='ascii')
        (self.repository / 'scripts/m68k-calls/calls.c').write_text('edited\n', encoding='ascii')
        (self.repository / 'src/generated.h').write_text('generated\n', encoding='ascii')
        pinned, current = self.work / 'pinned', self.work / 'current'
        pinned.mkdir()
        current.mkdir()
        self.assertEqual(probe_build.stage_sources(pinned, self.commit[:7]), self.commit)
        self.assertIsNone(probe_build.stage_sources(current))
        self.assertEqual((pinned / 'src/main.c').read_text(), 'committed\n')
        self.assertFalse((pinned / 'src/generated.h').exists())
        for name in ('assets/data', 'scripts/m68k-calls/calls.c',
                     'scripts/m68k-calls/build.sh', 'config/gcc-image', 'config/vbcc-image'):
            self.assertEqual((pinned / name).read_text(), 'committed\n')
        self.assertEqual((pinned / 'config/product.mk').read_text(), PRODUCT)
        self.assertEqual((pinned / 'Makefile.docker').read_text(), 'native-68020: build/launcher\n')
        self.assertEqual((current / 'src/main.c').read_text(), 'edited\n')
        self.assertEqual((current / 'config/product.mk').read_text(), 'APP_FILE_STEM := edited\n')
        self.assertEqual((current / 'scripts/m68k-calls/calls.c').read_text(), 'edited\n')
        self.assertEqual((current / 'src/generated.h').read_text(), 'generated\n')

    def test_unknown_revision_is_rejected(self):
        with self.assertRaisesRegex(RuntimeError, "Unknown source revision 'missing'"):
            probe_build.stage_sources(self.work, 'missing')

    def test_builders_select_the_cpu_target_and_label_pinned_sources(self):
        toolchain = self.work / 'toolchain'
        toolchain.write_text(FAKE_TOOLCHAIN, encoding='ascii')
        toolchain.chmod(0o755)
        output = self.work / 'probe'
        cases = (
            ([], 'native-68020 inherited'),
            (['--cpu', '68020'], 'native-68020 inherited'),
            (['--cpu', '68000'], 'native-68000 inherited'),
            (['--cpu', '68000', '--source-rev', 'HEAD'], f'native-68000 {self.commit[:12]}'),
        )
        for builder in BUILDERS:
            for arguments, built in cases:
                with self.subTest(builder=builder.__name__, arguments=arguments), \
                        patch.object(smoke, 'TOOLCHAIN', toolchain), \
                        patch.object(builder, 'instrument_sources'), \
                        patch.dict('os.environ', SOURCE_REVISION='inherited'), \
                        patch.object(sys, 'argv', ['builder', str(output), *arguments]), \
                        patch('builtins.print'):
                    builder.main()
                    self.assertEqual(output.read_text(), f'{built}\n')


if __name__ == '__main__':
    unittest.main()
