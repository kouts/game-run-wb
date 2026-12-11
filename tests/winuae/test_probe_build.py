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

BASELINE = '9db489299b4b826183deb9ec69f00da1d54a6a81'
RETAINED = '4b0effb8e3e7f2122ec4da86b951280290366db1'
BEFORE_FORGET = '325fda610f08042c61468e4ed6cd22392c35b4e5'
BUILDERS = (build_scan_probe, build_ui_probe)
# Stands in for scripts/run-toolchain.sh and records what it was asked to build.
FAKE_VBCC = '''#!/bin/sh
cd "$1" || exit
mkdir build
case "$5" in
launcher.native) binary=build/launcher ;;
build/launcher.000) binary=$5 ;;
*) exit 2 ;;
esac
printf '%s %s\\n' "$5" "${SOURCE_REVISION-unset}" > "$binary"
'''


def has_revision(revision):
    return subprocess.run(['git', '-C', str(smoke.ROOT), 'cat-file', '-e', f'{revision}^{{commit}}'],
                          capture_output=True).returncode == 0


def commit_sources(repository):
    def git(*args):
        return subprocess.run(
            ['git', '-C', str(repository), '-c', 'user.name=Test', '-c', 'user.email=test@example.invalid',
             '-c', 'commit.gpgsign=false', '-c', 'core.hooksPath=/dev/null', *args],
            check=True, capture_output=True, text=True).stdout.strip()

    for name in ('src/main.c', 'assets/data', 'Makefile.docker', 'config/product.mk',
                 'scripts/m68k-calls/calls.c', 'scripts/m68k-calls/build.sh',
                 'config/gcc-image', 'config/vbcc-image'):
        path = repository / name
        path.parent.mkdir(parents=True, exist_ok=True)
        contents = 'launcher.native: build/launcher\n' if name == 'Makefile.docker' else 'committed\n'
        path.write_text(contents, encoding='ascii')
    git('init', '--quiet')
    git('add', '.')
    git('commit', '--quiet', '-m', 'sources')
    return git('rev-parse', 'HEAD')


class ProbeInstrumentationTests(unittest.TestCase):
    def assert_probes_instrument(self, revision):
        cases = (
            (build_scan_probe.instrument_sources, {}, 'scan-phases-capture.h',
             {'repository.c': 'scan-phases-dos.h'}),
            (build_scan_probe.instrument_sources, dict(timer_only=True), 'scan-phases-capture.h', {}),
            (build_ui_probe.instrument_sources, {}, 'ui-perf-capture.h',
             {'nativeListView.c': 'ui-perf-phases.h',
              'nativePreview.c': 'ui-perf-phases.h'}),
        )
        for instrument, options, main_header, includes in cases:
            with self.subTest(probe=instrument.__module__, **options), tempfile.TemporaryDirectory() as directory:
                work = Path(directory)
                probe_build.stage_sources(work, revision)
                instrument(work, **options)
                record_view = 'library-record-view.h'
                self.assertEqual((work / 'src' / record_view).read_bytes(),
                                 (smoke.TESTS.parent / record_view).read_bytes())
                sources = [(smoke.native_main_source(work), main_header)]
                sources.extend((work / 'src' / name, header) for name, header in includes.items())
                for source, header in sources:
                    app = source.read_text()
                    self.assertIn(f'#include "{header}"', app)
                    expected = (smoke.TESTS / header).read_bytes()
                    if header == 'ui-perf-capture.h' and 'static Object *newChoiceRow(' in app:
                        expected = expected.replace(
                            b'(ui->list.group ? ui->list.group : ui->list.library)', b'ui->list.group')
                    self.assertEqual((work / 'src' / header).read_bytes(), expected)

    def test_checkout_sources_accept_the_probes(self):
        self.assert_probes_instrument(None)

    def test_retained_sources_accept_the_probes(self):
        revisions = [revision for revision in (BASELINE, RETAINED) if has_revision(revision)]
        if not revisions:
            self.skipTest('historical probe sources are not in this checkout')
        for revision in revisions:
            with self.subTest(revision=revision):
                self.assert_probes_instrument(revision)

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

    def test_revision_excludes_checkout_changes(self):
        (self.repository / 'src/main.c').write_text('edited\n', encoding='ascii')
        (self.repository / 'config/product.mk').write_text('edited\n', encoding='ascii')
        (self.repository / 'scripts/m68k-calls/calls.c').write_text('edited\n', encoding='ascii')
        (self.repository / 'src/generated.h').write_text('generated\n', encoding='ascii')
        pinned, current = self.work / 'pinned', self.work / 'current'
        pinned.mkdir()
        current.mkdir()
        self.assertEqual(probe_build.stage_sources(pinned, self.commit[:7]), self.commit)
        self.assertIsNone(probe_build.stage_sources(current))
        self.assertEqual((pinned / 'src/main.c').read_text(), 'committed\n')
        self.assertFalse((pinned / 'src/generated.h').exists())
        for name in ('assets/data', 'config/product.mk', 'scripts/m68k-calls/calls.c',
                     'scripts/m68k-calls/build.sh', 'config/gcc-image', 'config/vbcc-image'):
            self.assertEqual((pinned / name).read_text(), 'committed\n')
        self.assertEqual((pinned / 'Makefile.docker').read_text(), 'launcher.native: build/launcher\n')
        self.assertEqual((current / 'src/main.c').read_text(), 'edited\n')
        self.assertEqual((current / 'config/product.mk').read_text(), 'edited\n')
        self.assertEqual((current / 'scripts/m68k-calls/calls.c').read_text(), 'edited\n')
        self.assertEqual((current / 'src/generated.h').read_text(), 'generated\n')

    def test_unknown_revision_is_rejected(self):
        with self.assertRaisesRegex(RuntimeError, "Unknown source revision 'missing'"):
            probe_build.stage_sources(self.work, 'missing')

    def test_builders_select_the_cpu_target_and_label_pinned_sources(self):
        vbcc = self.work / 'vbcc'
        vbcc.write_text(FAKE_VBCC, encoding='ascii')
        vbcc.chmod(0o755)
        output = self.work / 'probe'
        cases = (
            ([], 'launcher.native inherited'),
            (['--cpu', '68020'], 'launcher.native inherited'),
            (['--cpu', '68000'], 'build/launcher.000 inherited'),
            (['--cpu', '68000', '--source-rev', 'HEAD'], f'build/launcher.000 {self.commit[:12]}'),
        )
        for builder in BUILDERS:
            for arguments, built in cases:
                with self.subTest(builder=builder.__name__, arguments=arguments), \
                        patch.object(smoke, 'TOOLCHAIN', vbcc), \
                        patch.object(builder, 'instrument_sources'), \
                        patch.dict('os.environ', SOURCE_REVISION='inherited'), \
                        patch.object(sys, 'argv', ['builder', str(output), *arguments]), \
                        patch('builtins.print'):
                    builder.main()
                    self.assertEqual(output.read_text(), f'{built}\n')


if __name__ == '__main__':
    unittest.main()
