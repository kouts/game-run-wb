#!/bin/sh
# Run a build command in a pinned Amiga toolchain image on a supplied source directory.
# Build files that declare the GCC image rule use config/gcc-image. Retained revisions and
# the test helper programs use config/vbcc-image. AMIGA_TOOLCHAIN=gcc or vbcc overrides this.
set -eu

project=$(CDPATH='' cd -- "$(dirname "$0")/.." && pwd)
source=$(CDPATH='' cd -- "$1" && pwd)
shift
toolchain=${AMIGA_TOOLCHAIN:-}
if [ -z "$toolchain" ]; then
	toolchain=vbcc
	if [ -f "$source/Makefile.docker" ] && grep -q '^build/\.gcc-image:' "$source/Makefile.docker"; then
		toolchain=gcc
	fi
fi
case $toolchain in
	gcc)
		image=$(cat "$project/config/gcc-image")
		stamp=GCC_IMAGE_STAMP
		;;
	vbcc)
		image=$(cat "$project/config/vbcc-image")
		stamp=VBCC_IMAGE_STAMP
		if [ -f "$source/Makefile.docker" ]; then
			build_stamp=$(sed -n '/^build\/\.vbcc-image:/{n;s/.*quote,\$(\([A-Za-z_][A-Za-z0-9_]*\)).*/\1/p;}' "$source/Makefile.docker")
			stamp=${build_stamp:-$stamp}
		fi
		;;
	*)
		echo "Unknown AMIGA_TOOLCHAIN '$toolchain'. Use gcc or vbcc." >&2
		exit 2
		;;
esac
if [ "$toolchain" = gcc ] && [ -f "$source/scripts/m68k-calls/build.sh" ]; then
	GCC_CALLS_PLUGIN=$(sh "$source/scripts/m68k-calls/build.sh" "$source" "$image" "$(cat "$source/config/vbcc-image")")
	export GCC_CALLS_PLUGIN
fi
exec "${DOCKER:-docker}" run --rm --user "$(id -u):$(id -g)" \
	-e "$stamp=$image" -e RELEASE_DATE -e SOURCE_REVISION -e NATIVE_CFLAGS -e NATIVE_LDFLAGS \
	-e NATIVE_NEAR_CODE -e GCC_CALLS_PLUGIN \
	-v "$source:/opt/code" -w /opt/code "$image" "$@"
