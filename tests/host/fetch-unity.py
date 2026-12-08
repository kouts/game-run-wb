#!/usr/bin/env python3
"""Cache the pinned Unity host-test sources after checking the archive."""

import errno
import hashlib
import io
from pathlib import Path
import sys
import tarfile
import tempfile
from urllib.request import urlopen

REVISION = 'b6763fbd9cedfacaa89e2ad9fd00d615a234e355'
SHA256 = '50edf40d4c433cfb7935a3de0d8a3c1f497576fdd472acf48bf84507651025fc'
URL = f'https://codeload.github.com/ThrowTheSwitch/Unity/tar.gz/{REVISION}'
FILES = ('LICENSE.txt', 'src/unity.c', 'src/unity.h', 'src/unity_internals.h')


def complete(cache):
    return all((cache / name).is_file() for name in FILES)


def provision(cache):
    if complete(cache):
        return
    if cache.exists():
        raise OSError(f'Incomplete cache at {cache}. Remove it and retry.')
    with urlopen(URL, timeout=30) as response:
        data = response.read()
    if hashlib.sha256(data).hexdigest() != SHA256:
        raise ValueError('Unity v2.7.0 archive SHA-256 mismatch')

    cache.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=cache.parent, prefix='.unity-') as work:
        staged = Path(work) / cache.name
        (staged / 'src').mkdir(parents=True)
        with tarfile.open(fileobj=io.BytesIO(data), mode='r:gz') as archive:
            for name in FILES:
                with archive.extractfile(f'Unity-{REVISION}/{name}') as source:
                    (staged / name).write_bytes(source.read())
        try:
            staged.rename(cache)
        except OSError as error:
            # A concurrent provisioner may have published the same verified source.
            if error.errno not in (errno.EEXIST, errno.ENOTEMPTY) or not complete(cache):
                raise


if __name__ == '__main__':
    try:
        cache = Path('build/host') / f'unity-{REVISION}-{SHA256[:12]}'
        provision(cache)
        print(cache)
    except (OSError, ValueError, tarfile.TarError) as error:
        sys.exit(f'Unity v2.7.0: {error}')
