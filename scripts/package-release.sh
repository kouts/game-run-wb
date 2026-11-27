#!/bin/sh
set -eu

cd "$(dirname "$0")/.."
source_dir=$PWD
# Stage the catalog names on the container filesystem before writing the archive.
stage=$(mktemp -d)
archive_dir=
trap 'rm -r -- "$stage"; if [ -n "$archive_dir" ]; then rm -r -- "$archive_dir"; fi' EXIT
archive_dir=$(mktemp -d "$source_dir/build/.package.XXXXXX")

drawer=GameLaunch
archive="$archive_dir/$drawer.lha"
package="$stage/$drawer"
mkdir "$package"
install -m 755 build/GameLaunch "$package/GameLaunch"
install -m 755 build/GameLaunch.000 "$package/GameLaunch.000"
cp assets/GameLaunch.info assets/genres assets/GameLaunch.iff assets/GameLaunch.guide LICENSE HISTORICAL-NOTICES "$package/"

python3 scripts/build-catalog.py stage "$package" "$@"

cd "$stage"
# Store directory entries so Amiga LhA preserves their single-byte names.
LC_ALL=C lha -aq2o6 --system-kanji-code=sjis --archive-kanji-code=sjis "$archive" "$drawer/"
LC_ALL=C lha -tq --system-kanji-code=sjis --archive-kanji-code=sjis "$archive"
python3 - "$package" "$archive" <<'PY'
import hashlib
import json
import os
from pathlib import Path
import sys

drawer, archive = map(Path, sys.argv[1:])
files = {
    os.fsencode(path.relative_to(drawer).as_posix()).decode('latin-1'):
    hashlib.sha256(path.read_bytes()).hexdigest()
    for path in drawer.rglob('*') if path.is_file()
}
manifest = {'archive_sha256': hashlib.sha256(archive.read_bytes()).hexdigest(), 'files': files}
archive.with_suffix('.lha.manifest.json').write_text(
    json.dumps(manifest, indent=2, sort_keys=True) + '\n', encoding='ascii')
PY
mv "$archive" "$source_dir/build/$drawer.lha"
mv "$archive.manifest.json" "$source_dir/build/$drawer.lha.manifest.json"
