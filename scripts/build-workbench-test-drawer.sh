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

cp -R -- src assets Makefile.docker LICENSE "$build/"
mkdir -- "$build/scripts"
cp -- scripts/package-release.sh scripts/check-po-order.py "$build/scripts/"
./scripts/run-vbcc.sh "$build" make -f Makefile.docker release-native

output="$PWD/tmp"
mkdir -p -- "$output"
staged=$(mktemp -d "$output/.iGame-build.XXXXXX")
install -m 755 -- "$build/build/iGame" "$staged/iGame"
install -m 755 -- "$build/build/iGame.000" "$staged/iGame.000"
cp -p -- "$build/assets/iGame.info" "$build/assets/igame.iff" "$staged/"
cp -p -- "$build/build/iGame-68K.lha" "$staged/iGame-68K.lha"

exec {output_lock}<"$output"
flock "$output_lock"
artifacts=(iGame iGame.000 iGame.info igame.iff iGame-68K.lha)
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
