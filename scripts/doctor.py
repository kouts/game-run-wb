#!/usr/bin/env python3
"""Check local iGame development prerequisites without building or booting."""

import argparse
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.dont_write_bytecode = True


def succeeds(*command, input_text=None):
    try:
        return subprocess.run(command, input=input_text, text=True, timeout=15,
                              stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode == 0
    except (OSError, subprocess.TimeoutExpired):
        return False


def guest_checks(include_mui=False):
    sys.path.insert(0, str(ROOT / 'tests/winuae'))
    import smoke

    docker = os.environ.get('DOCKER') or 'docker'
    yield f'{docker} server is reachable', succeeds(docker, 'info')
    image = (ROOT / 'config/vbcc-image').read_text(encoding='ascii').strip()
    yield f'pinned VBCC image is available locally ({image})', succeeds(docker, 'image', 'inspect', image)
    for filename in ('baseline.uae', 'baseline.hdf'):
        path = smoke.BASE / filename
        yield f'WinUAE baseline file {path}', path.is_file()
    yield f'amitools xdftool at {smoke.XDFTOOL}', smoke.XDFTOOL.is_file() and succeeds(
        sys.executable, str(smoke.XDFTOOL), '--help')
    executable = smoke.EXE.replace("'", "''")
    yield f'WinUAE executable at {smoke.EXE}', succeeds(
        'powershell.exe', '-NoProfile', '-Command',
        f"if (!(Test-Path -LiteralPath '{executable}' -PathType Leaf)) {{ exit 1 }}")
    yield 'WSL path conversion', succeeds('wslpath', '-w', str(smoke.BASE))
    if include_mui:
        for revision in (smoke.MUI_REFERENCE, smoke.CURRENT_MUI, smoke.PREVIOUS_RELEASE):
            yield f'MUI revision {revision[:8]} in {smoke.MUI_REPO}', succeeds(
                'git', '-C', str(smoke.MUI_REPO), 'cat-file', '-e', f'{revision}^{{commit}}')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--guest', action='store_true', help='also check Docker and WinUAE setup')
    parser.add_argument('--mui', action='store_true', help='also check guest setup and all pinned MUI revisions')
    args = parser.parse_args()
    compiler = shlex.split(os.environ.get('CC') or 'cc')
    checks = [
        (f'Python 3.9+ ({sys.executable})', sys.version_info >= (3, 9)),
        ('Git', shutil.which('git') is not None),
        ('C99 compiler (' + ' '.join(compiler) + ')', succeeds(
            *compiler, '-std=c99', '-fsyntax-only', '-x', 'c', '-',
            input_text='int main(void) { return 0; }\n')),
    ]
    if args.guest or args.mui:
        checks.extend(guest_checks(include_mui=args.mui))
    for description, passed in checks:
        print(f'{"OK" if passed else "MISSING"} {description}')
    return 0 if all(passed for _, passed in checks) else 1


if __name__ == '__main__':
    sys.exit(main())
