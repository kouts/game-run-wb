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
cp assets/GameLaunch.info assets/genres assets/GameLaunch.iff assets/GameLaunch.guide LICENSE "$package/"

# AmigaOS 3 uses the localized language names, encoded as single bytes on disk.
copy_catalog() {
	mkdir -p "$package/Catalogs/$2"
	install -m 644 "build/catalogs/$1/GameLaunch.catalog" "$package/Catalogs/$2/GameLaunch.catalog"
}
copy_catalog french "$(printf 'fran\347ais')"
copy_catalog german deutsch
copy_catalog greek greek
copy_catalog italiano italiano
copy_catalog portuguese "$(printf 'portugu\352s')"
copy_catalog turkish "$(printf 't\374rk\347e')"

cd "$stage"
# Store directory entries so Amiga LhA preserves their single-byte names.
LC_ALL=C lha -aq2o6 --system-kanji-code=sjis --archive-kanji-code=sjis "$archive" "$drawer/"
LC_ALL=C lha -tq --system-kanji-code=sjis --archive-kanji-code=sjis "$archive"
mv "$archive" "$source_dir/build/$drawer.lha"
