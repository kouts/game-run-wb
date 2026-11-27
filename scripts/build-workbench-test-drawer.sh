#!/usr/bin/env bash
set -euo pipefail

cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.."

build=$(mktemp -d)
staged=
cleanup() {
    if [[ -n $staged ]]; then
        rm -rf -- "$staged"
    fi
    rm -rf -- "$build"
}
trap cleanup EXIT

cp -R -- src assets Makefile.docker LICENSE HISTORICAL-NOTICES "$build/"
mkdir -- "$build/scripts"
cp -- scripts/package-release.sh scripts/build-catalog.py "$build/scripts/"
./scripts/run-vbcc.sh "$build" make -f Makefile.docker release-native

output="$PWD/tmp"
mkdir -p -- "$output"
staged=$(mktemp -d "$output/.GameLaunch-build.XXXXXX")
install -m 755 -- "$build/build/GameLaunch" "$staged/GameLaunch"
install -m 755 -- "$build/build/GameLaunch.000" "$staged/GameLaunch.000"
cp -p -- "$build/assets/GameLaunch.info" "$build/assets/GameLaunch.iff" "$staged/"
cp -p -- "$build/build/GameLaunch.lha" "$build/build/GameLaunch.lha.manifest.json" "$staged/"

exec {output_lock}<"$output"
flock "$output_lock"
artifacts=(GameLaunch GameLaunch.000 GameLaunch.info GameLaunch.iff GameLaunch.lha GameLaunch.lha.manifest.json)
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
