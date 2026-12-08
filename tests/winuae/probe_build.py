"""Stage launcher sources and build an instrumented probe for one CPU."""

import io
import os
from pathlib import Path
import re
import shutil
import subprocess
import tarfile
import tempfile

import smoke
from product_identity import product_identity

SOURCE_DRAWERS = ('src', 'assets')
CATALOG_BUILDER = 'scripts/build-catalog.py'
BUILD_FILE = 'Makefile.docker'
PRODUCT_CONFIG = 'config/product.mk'
RELOCATION_TOOL = 'scripts/shorten-relocations.py'
COMPILER_INPUTS = ('config/gcc-image', 'config/vbcc-image',
                   'scripts/m68k-calls/build.sh', 'scripts/m68k-calls/calls.c')
CPU_TARGETS = ('68020', '68000')


def native_target(work, cpu):
    makefile = (work / BUILD_FILE).read_text()
    if 'native-68020:' in makefile:
        _, stem = product_identity(work / PRODUCT_CONFIG)
        target = f'native-{cpu}'
    else:
        # Retained source archives declare their own target and basename.
        legacy = re.search(r'^([\w.-]+)\.native:\s+build/\1(?:\s|$)', makefile, re.M)
        if not legacy:
            raise RuntimeError('Cannot identify the retained native build target')
        stem = legacy[1]
        target = f'{stem}.native' if cpu == '68020' else f'build/{stem}.000'
    binary = f'build/{stem}.000' if cpu == '68000' else f'build/{stem}'
    return target, binary


def add_build_arguments(parser):
    parser.add_argument('output', type=Path)
    parser.add_argument('--cpu', choices=CPU_TARGETS, default='68020', help='target CPU (default: %(default)s)')
    parser.add_argument('--source-rev', metavar='REV',
                        help='instrument the sources committed at REV instead of those in this checkout')


def git(*args):
    return smoke.run('git', '-C', str(smoke.ROOT), '-c', 'core.autocrlf=false', *args,
                     stdout=subprocess.PIPE).stdout


def stage_sources(work, source_rev=None):
    """Put the build inputs in work. Return the full commit ID when they come from a revision."""
    if source_rev is None:
        for name in SOURCE_DRAWERS:
            shutil.copytree(smoke.ROOT / name, work / name)
        shutil.copyfile(smoke.ROOT / BUILD_FILE, work / BUILD_FILE)
        for name in (CATALOG_BUILDER, PRODUCT_CONFIG, RELOCATION_TOOL, *COMPILER_INPUTS):
            source = smoke.ROOT / name
            if source.is_file():
                destination = work / name
                destination.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(source, destination)
        return None
    try:
        found = git('rev-parse', '--verify', '--quiet', '--end-of-options', f'{source_rev}^{{commit}}')
    except subprocess.CalledProcessError:
        raise RuntimeError(f'Unknown source revision {source_rev!r}') from None
    commit = found.decode().strip()
    paths = [*SOURCE_DRAWERS, BUILD_FILE]
    for name in (CATALOG_BUILDER, PRODUCT_CONFIG, RELOCATION_TOOL, *COMPILER_INPUTS):
        if git('ls-tree', '--name-only', commit, '--', name):
            paths.append(name)
    archive = git('archive', '--format=tar', commit, '--', *paths)
    safe = {'filter': 'data'} if hasattr(tarfile, 'data_filter') else {}
    with tarfile.open(fileobj=io.BytesIO(archive)) as tar:
        tar.extractall(work, **safe)
    return commit


def build(args, prefix, instrument):
    """Instrument a scratch copy of the sources and write the probe binary to args.output."""
    with tempfile.TemporaryDirectory(prefix=prefix) as directory:
        work = Path(directory)
        commit = stage_sources(work, args.source_rev)
        target, binary = native_target(work, args.cpu)
        instrument(work)
        smoke.ensure_observer_stdio(work)
        # An inherited SOURCE_REVISION must not label pinned sources as another revision.
        env = {**os.environ, 'SOURCE_REVISION': commit[:12]} if commit else None
        # Timing and capture code can put calls outside the release layout's branch reach.
        smoke.run(str(smoke.TOOLCHAIN), str(work), 'make', '-f', BUILD_FILE, target, 'NATIVE_NEAR_CODE=', env=env)
        shutil.copyfile(work / binary, args.output)
    print(f'Built the {args.cpu} probe from {commit or "this checkout"}: {args.output}')
