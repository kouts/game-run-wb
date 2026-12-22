#!/bin/sh
set -eu

cd "$(dirname "$0")/.."
source_dir=$PWD
# Stage the catalog names on the container filesystem before writing the archive.
stage=$(mktemp -d)
archive_dir=
trap 'rm -r -- "$stage"; if [ -n "$archive_dir" ]; then rm -r -- "$archive_dir"; fi' EXIT
archive_dir=$(mktemp -d "$source_dir/build/.package.XXXXXX")

drawer=${APP_FILE_STEM:?APP_FILE_STEM must be exported}
display_name=${APP_DISPLAY_NAME:?APP_DISPLAY_NAME must be exported}
archive="$archive_dir/$drawer.lha"
package="$stage/$drawer"
mkdir "$package"
install -m 755 "build/$drawer" "$package/$drawer"
install -m 755 "build/$drawer.000" "$package/$drawer.000"
cp assets/genre-suggestions.txt LICENSE "$package/"
cp assets/launcher-020.info "$package/$drawer.info"
cp assets/launcher-000.info "$package/$drawer.000.info"
python3 - "$display_name" "$drawer" assets/launcher.guide "$package/$drawer.guide" <<'PY'
from pathlib import Path
import sys

display_name, file_stem, source, destination = sys.argv[1:]
display_name = display_name.strip()
guide = Path(source).read_text(encoding='latin-1')
guide = guide.replace('{app_name}', display_name)
guide = guide.replace('{app_stem}', file_stem)
if '{app_name}' in guide or '{app_stem}' in guide:
    raise SystemExit('Unresolved product placeholder in AmigaGuide template')
Path(destination).write_text(guide, encoding='latin-1')
PY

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
