#!/usr/bin/env bash
set -euo pipefail

cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.."
IFS=$'\t' read -r APP_DISPLAY_NAME APP_FILE_STEM < <(
    awk -F ' := ' '$1 == "APP_DISPLAY_NAME" { name = $2 } $1 == "APP_FILE_STEM" { stem = $2 } END { printf "%s\t%s\n", name, stem }' config/product.mk
)

build=$(mktemp -d)
staged=
cleanup() {
    if [[ -n $staged ]]; then
        rm -rf -- "$staged"
    fi
    rm -rf -- "$build"
}
trap cleanup EXIT

cp -R -- src assets config Makefile.docker LICENSE "$build/"
mkdir -- "$build/scripts"
cp -- scripts/package-release.sh scripts/build-catalog.py "$build/scripts/"
./scripts/run-vbcc.sh "$build" make -f Makefile.docker release-native

output="$PWD/tmp"
mkdir -p -- "$output"
staged=$(mktemp -d "$output/.$APP_FILE_STEM-build.XXXXXX")
install -m 755 -- "$build/build/$APP_FILE_STEM" "$staged/$APP_FILE_STEM"
install -m 755 -- "$build/build/$APP_FILE_STEM.000" "$staged/$APP_FILE_STEM.000"
cp -p -- "$build/assets/launcher.info" "$staged/$APP_FILE_STEM.info"
cp -p -- "$build/build/$APP_FILE_STEM.lha" "$build/build/$APP_FILE_STEM.lha.manifest.json" "$staged/"

exec {output_lock}<"$output"
flock "$output_lock"
artifacts=("$APP_FILE_STEM" "$APP_FILE_STEM.000" "$APP_FILE_STEM.info" "$APP_FILE_STEM.lha" "$APP_FILE_STEM.lha.manifest.json")
for name in "${artifacts[@]}"; do
    if [[ -d $output/$name ]]; then
        printf 'Cannot replace a directory with the build output: %s\n' "$output/$name" >&2
        exit 1
    fi
done
for name in "${artifacts[@]}"; do
    mv -fT -- "$staged/$name" "$output/$name"
done
for name in "${artifacts[@]}"; do
    printf 'Built %s\n' "$output/$name"
done
