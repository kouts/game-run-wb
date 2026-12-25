#!/usr/bin/env python3
"""Compile host suites, prepare native headers, or publish a compilation database."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
UNITY = 'tests/host/fetch-unity.py'
SCAN_BASELINE = ROOT / 'tests/host/scan-csv-sha256.json'
SCAN_RECORD_BASELINE = ROOT / 'tests/host/scan-record-sha256.json'
SAVED_LIST_FIXTURE_SHA256 = '0e8e0825001087a59161f34ae4d22e0ff7f041a0c46ec861ec11bf039ded8a8e'
SUITES = {
    'saved-list': ('src/library_games.c', 'src/library_codec.c', 'src/format_text.c', 'src/text_utilities.c', 'tests/host/file_stream.c',
                   'tests/host/saved_list.c'),
    'saved-list-file': ('src/saved_list_file.c', 'src/library_games.c', 'src/library_codec.c', 'src/metadata_import.c',
                        'src/file_replacement.c', 'src/file_replacement_dos.c', 'src/repository.c',
                        'src/game_list.c', 'src/format_text.c', 'src/session_choices.c',
                        'src/text_search.c', 'src/text_utilities.c',
                        'tests/host/file_stream.c', 'tests/host/csv_fixture.c', 'tests/host/saved_list_file.c'),
    'repository': ('src/repository.c', 'src/library_games.c', 'src/library_codec.c',
                   'src/format_text.c', 'src/text_search.c', 'src/text_utilities.c', 'tests/host/file_stream.c',
                   'tests/host/csv_fixture.c', 'tests/host/repository.c', 'tests/host/scan_scale.c'),
    'repository-draft': ('src/repository_draft.c', 'src/library_codec.c', 'src/library_games.c',
                         'src/text_utilities.c', 'src/format_text.c', 'tests/host/repository_draft.c',
                         'tests/host/file_stream.c'),
    'file-replacement': ('src/file_replacement.c', 'tests/host/file_stream.c', 'tests/host/file_replacement.c'),
    'game-list': ('src/format_text.c', 'src/game_list.c', 'src/library_games.c', 'src/session_choices.c',
                  'src/text_search.c', 'src/text_utilities.c', 'tests/host/file_stream.c', 'tests/host/game_list.c'),
    'session-choices': ('src/format_text.c', 'src/session_choices.c', 'src/game_list.c', 'src/text_search.c',
                        'src/library_games.c', 'src/library_codec.c', 'src/text_utilities.c',
                        'tests/host/file_stream.c', 'tests/host/csv_fixture.c', 'tests/host/session_choices.c'),
    'game-launch': ('src/format_text.c', 'src/game_list.c', 'src/launch.c', 'src/library_games.c', 'src/session_choices.c',
                    'src/text_search.c', 'src/text_utilities.c',
                    'tests/host/file_stream.c', 'tests/host/game_launch.c'),
    'native-settings': ('src/text_utilities.c', 'src/format_text.c', 'src/native_settings.c',
                        'src/file_replacement.c', 'src/file_replacement_dos.c',
                        'tests/host/file_stream.c', 'tests/host/dos_files.c',
                        'tests/host/native_settings.c'),
    'native-file-stream': ('src/file_stream.c', 'tests/host/native_file_stream.c'),
    'native-text-line': ('tests/host/native_text_line.c',),
    'native-tags': ('tests/host/native_tags.c',),
    'native-preview-files': ('tests/host/native_preview_files.c',),
    'string-helpers': ('src/text_utilities.c', 'src/text_search.c', 'src/native_runtime.c', 'tests/host/string_helpers.c'),
}
FLAGS = ('-D__saveds=', '-std=c99', '-Wall', '-Wextra', '-Werror', '-Itests/host/include', '-Isrc')


def env_words(name, default=''):
    return shlex.split(os.environ.get(name) or default)


def recipe(name):
    command = [*env_words('CC', 'cc'), *FLAGS, *env_words('CFLAGS')]
    sources = SUITES[name]
    if name == 'repository':
        command += ['-D_POSIX_C_SOURCE=200809L', '-include', 'tests/host/include/scan_counters.h']
    if name == 'file-replacement':
        command += ['-Dfflush=replacementTestFlush', '-Dfclose=replacementTestClose']
    if name == 'session-choices':
        command += ['-Drealloc=choiceTestRealloc', '-Dcalloc=choiceTestCalloc',
                    '-Dfgets=choiceTestGets', '-Dferror=choiceTestReadError']
    if name == 'saved-list-file':
        command += ['-Wno-unused-parameter', '-Dfopen=savedListTestOpen',
                    '-Dsetvbuf=savedListTestSetvbuf', '-Dfflush=savedListTestFlush',
                    '-Dferror=savedListTestError', '-Dmalloc=savedListTestMalloc',
                    '-Dcalloc=savedListTestCalloc', '-Drealloc=savedListTestRealloc']
    if name == 'repository-draft':
        command += ['-Dmalloc=repositoryTestMalloc']
    if name == 'native-settings':
        unity = subprocess.check_output([sys.executable, UNITY], cwd=ROOT, text=True).strip()
        command += [f'-I{unity}/src', '-Dferror=settingsTestReadError', '-Dfclose=settingsTestClose']
        sources += (f'{unity}/src/unity.c',)
    return command, sources


def build_record_tool(binary):
    sources = ('src/library_games.c', 'src/library_codec.c', 'src/text_utilities.c',
               'src/game_list.c', 'src/format_text.c', 'src/session_choices.c', 'src/text_search.c', 'tests/host/file_stream.c',
               'tests/host/csv_fixture.c', 'tests/host/library_records.c')
    binary.parent.mkdir(parents=True, exist_ok=True)
    subprocess.run([*env_words('CC', 'cc'), *FLAGS, *env_words('CFLAGS'), *sources,
                    *env_words('LDFLAGS'), '-o', str(binary.resolve())], cwd=ROOT, check=True)


def verify_scan_snapshots(work, extended):
    expected = json.loads(SCAN_BASELINE.read_text(encoding='utf-8'))
    if not extended:
        expected = {name: digest for name, digest in expected.items()
                    if not name.endswith(('-1000.csv', '-5000.csv'))}
    snapshots = {path.name: path for path in work.glob('*.csv')}
    if snapshots.keys() != expected.keys():
        missing = sorted(expected.keys() - snapshots.keys())
        unexpected = sorted(snapshots.keys() - expected.keys())
        raise SystemExit(f'Scan snapshots differ from baseline set (missing {missing}, unexpected {unexpected})')
    for name in sorted(snapshots):
        digest = hashlib.sha256(snapshots[name].read_bytes()).hexdigest()
        if digest != expected[name]:
            raise SystemExit(f'{name} changed: expected SHA-256 {expected[name]}, got {digest}')
        if extended:
            print(f'{name} SHA-256 {digest}')
    print(f'PASS: {len(expected)} scan CSV snapshots match the baseline')


def verify_scan_records(work):
    expected = json.loads(SCAN_RECORD_BASELINE.read_text(encoding='utf-8'))
    tool = work / 'library-records'
    build_record_tool(tool)
    snapshots = sorted(work.glob('*.csv'))
    for path in snapshots:
        records = subprocess.check_output([str(tool), 'dump', str(path)])
        digest = hashlib.sha256(records).hexdigest()
        if digest != expected.get(path.stem):
            raise SystemExit(f'{path.name} decoded records changed: expected SHA-256 '
                             f'{expected.get(path.stem)}, got {digest}')
    print(f'PASS: {len(snapshots)} decoded scan record sets match the baseline')

    def library_row(publisher=b'', developer=b'', mask=b'0'):
        return (b'GameRunWB library 1\n@\n"\t";"";"' + publisher + b'";"' + developer +
                b'";0;2;"ECS";"Title\\; """"quote""""";"BENCH:Games/Demo\xe9.slave";-2147483648;1;1;1;2147483647;0;' +
                mask + b'\n')

    fixture = library_row()
    expected_dump = (b'-2147483648\tTitle\\x5c; ""quote""\tUnknown\tBENCH:Games/Demo\\xe9.slave'
                     b'\t1\t2147483647\t0\t1\t1\t\\x09\t0\t2\tECS\ncount\t1\n')
    source = work / 'record-tool-input'
    output = work / 'record-tool-output'
    source.write_bytes(fixture)
    subprocess.run([str(tool), 'encode', str(source), str(output)], check=True)
    for path in (source, output):
        if subprocess.check_output([str(tool), 'dump', str(path)]) != expected_dump:
            raise SystemExit(f'{path.name} does not preserve the canonical field and escape order')

    canonical = work / 'record-tool-canonical'
    encoded = work / 'record-tool-canonical-output'
    canonical.write_bytes(expected_dump)
    subprocess.run([str(tool), 'encode-records', str(canonical), str(encoded)], check=True)
    if encoded.read_bytes() != output.read_bytes():
        raise SystemExit('Canonical encoder changed the CSV writer output')

    previous = encoded.read_bytes()
    invalid_records = {
        'missing final newline': expected_dump[:-1],
        'wrong record count': expected_dump.replace(b'count\t1', b'count\t0'),
        'number overflow': expected_dump.replace(b'2147483647', b'2147483648'),
        'raw NUL': expected_dump.replace(b'\\xe9', b'\0'),
        'escaped NUL': expected_dump.replace(b'\\xe9', b'\\x00'),
        'malformed escape': expected_dump.replace(b'\\xe9', b'\\xg9'),
        'embedded line feed unsupported by CSV': expected_dump.replace(b'\\xe9', b'\\x0a'),
    }
    for reason, records in invalid_records.items():
        canonical.write_bytes(records)
        result = subprocess.run([str(tool), 'encode-records', str(canonical), str(encoded)],
                                capture_output=True)
        if result.returncode != 1 or result.stdout or encoded.read_bytes() != previous:
            raise SystemExit(f'Canonical encoder did not safely reject {reason}: {result.stderr!r}')

    published_fixture = library_row(publisher=b'Studio; \\Works')
    published_dump = expected_dump.replace(b'\tECS\n', b'\tECS\tStudio; \\x5cWorks\n')
    source.write_bytes(published_fixture)
    if subprocess.check_output([str(tool), 'dump', str(source)]) != published_dump:
        raise SystemExit('Record dump did not capture the optional Publisher column')
    canonical.write_bytes(published_dump)
    subprocess.run([str(tool), 'encode-records', str(canonical), str(encoded)], check=True)
    if subprocess.check_output([str(tool), 'dump', str(encoded)]) != published_dump:
        raise SystemExit('Canonical encoder did not preserve the Publisher value')

    extended_fixture = library_row(developer=b'Developer', mask=b'4')
    extended_dump = expected_dump.replace(b'\tECS\n', b'\tECS\t\tDeveloper\t4\n')
    source.write_bytes(extended_fixture)
    if subprocess.check_output([str(tool), 'dump', str(source)]) != extended_dump:
        raise SystemExit('Record dump did not capture Developer and the clear mask')
    canonical.write_bytes(extended_dump)
    subprocess.run([str(tool), 'encode-records', str(canonical), str(encoded)], check=True)
    if subprocess.check_output([str(tool), 'dump', str(encoded)]) != extended_dump:
        raise SystemExit('Canonical encoder did not preserve the Developer-only row and clear mask')


def run_suite(name, scan_scale=False):
    command, sources = recipe(name)
    with tempfile.TemporaryDirectory(prefix=f'whd-launcher-{name}-') as directory:
        work = Path(directory)
        binary = work / name
        subprocess.run([*command, *sources, *env_words('LDFLAGS'), '-o', str(binary)],
                       cwd=ROOT, check=True)
        if name == 'repository':
            (work / 'Repo/Ready').mkdir(parents=True)
            (work / 'Repo/Offline').mkdir()
        if name == 'session-choices':
            shutil.copyfile(ROOT / 'assets/genre-suggestions.txt', work / 'PROGDIR:genre-suggestions.txt')
        arguments = ['--scan-scale'] if scan_scale else []
        subprocess.run([str(binary), *arguments], cwd=work, check=True)
        if name == 'repository':
            verify_scan_snapshots(work, scan_scale)
            verify_scan_records(work)
        if name == 'saved-list-file':
            digest = hashlib.sha256((work / 'oracle.csv').read_bytes()).hexdigest()
            if digest != SAVED_LIST_FIXTURE_SHA256:
                raise SystemExit(f'Saved-list fixture changed: expected {SAVED_LIST_FIXTURE_SHA256}, got {digest}')
            print(f'PASS: 3,000-row saved-list fixture SHA-256 {digest}')


def prepare_native_headers():
    # Use the pinned NDK with its portable prototypes.
    subprocess.run([str(ROOT / 'scripts/run-toolchain.sh'), str(ROOT), 'make', '-f', 'Makefile.docker',
                    'build/catalogMessageData.h', 'build/productIdentity.h'], check=True)
    with tempfile.TemporaryDirectory(dir=ROOT / 'build', prefix='clangd-ndk-') as ndk:
        relative = Path(ndk).relative_to(ROOT)
        subprocess.run([str(ROOT / 'scripts/run-toolchain.sh'), str(ROOT), 'make', '-f', 'Makefile.docker',
                        'ndk-headers', f'NDK_DESTINATION=/opt/code/{relative}'], check=True)
        target = ROOT / 'build/clangd-ndk'
        target.mkdir(exist_ok=True)
        # Keep the include path stable across database updates.
        shutil.copytree(ndk, target, dirs_exist_ok=True)


def compile_database(include_native):
    records = {}
    for suite in SUITES:
        command, sources = recipe(suite)
        for source in sources:
            records.setdefault(source, {
                'directory': str(ROOT), 'file': source, 'arguments': [*command, '-c', source],
            })
    if include_native:
        prepare_native_headers()
        for path in sorted((ROOT / 'src').glob('*.c')):
            source = path.relative_to(ROOT).as_posix()
            records[source] = {
                'directory': str(ROOT), 'file': source,
                'arguments': [
                    'clang', '-std=c99', '-Ibuild', '-isystem', 'build/clangd-ndk',
                    # The NDK uses long in HOOKFUNC and 32-bit ULONG in the Hook fields.
                    '-Wno-error=incompatible-function-pointer-types', '-c', source,
                ],
            }
    destination = ROOT / 'build/compile_commands.json'
    with tempfile.NamedTemporaryFile(mode='w', dir=destination.parent, delete=False) as output:
        temporary = Path(output.name)
        try:
            json.dump(list(records.values()), output, indent=2)
            output.write('\n')
            output.close()
            temporary.replace(destination)
        finally:
            temporary.unlink(missing_ok=True)
    print(f'Wrote {destination}')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('operation', choices=(*SUITES, 'compdb', 'native-headers', 'scan-scale', 'build-record-tool'),
                        help='scan-scale runs the repository fixtures up to 5,000 slaves')
    parser.add_argument('--native', action='store_true', help='index all application sources with the native NDK')
    parser.add_argument('--output', type=Path, help='output executable for build-record-tool')
    args = parser.parse_args()
    if args.operation == 'build-record-tool':
        if args.output is None:
            parser.error('build-record-tool requires --output')
        build_record_tool(args.output)
    elif args.output is not None:
        parser.error('--output is only supported by build-record-tool')
    elif args.operation == 'compdb':
        compile_database(args.native)
    elif args.operation == 'native-headers':
        prepare_native_headers()
    elif args.operation == 'scan-scale':
        run_suite('repository', scan_scale=True)
    else:
        run_suite(args.operation)


if __name__ == '__main__':
    try:
        main()
    except subprocess.CalledProcessError as error:
        sys.exit(error.returncode if error.returncode > 0 else 128 - error.returncode)
