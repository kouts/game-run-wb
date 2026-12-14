#!/bin/sh
# Run a build command in a pinned Amiga toolchain image on a supplied source directory.
# Builds use config/gcc-image. AMIGA_TOOLCHAIN=vbcc runs config/vbcc-image instead, which
# the WinUAE helper programs use for 68000-compatible guest probes.
set -eu

project=$(CDPATH='' cd -- "$(dirname "$0")/.." && pwd)
source=$(CDPATH='' cd -- "$1" && pwd)
shift
unset GCC_IMAGE_STAMP GCC_CALLS_PLUGIN
case ${AMIGA_TOOLCHAIN:-gcc} in
	gcc)
		image=$(cat "$project/config/gcc-image")
		GCC_IMAGE_STAMP=$image
		# The GCC image has no host C compiler, so the VBCC image's host cc builds the extension.
		GCC_CALLS_PLUGIN=$(sh "$source/scripts/m68k-calls/build.sh" "$source" "$image" "$(cat "$source/config/vbcc-image")")
		export GCC_IMAGE_STAMP GCC_CALLS_PLUGIN
		;;
	vbcc)
		image=$(cat "$project/config/vbcc-image")
		;;
	*)
		echo "Unknown AMIGA_TOOLCHAIN '$AMIGA_TOOLCHAIN'. Use gcc or vbcc." >&2
		exit 2
		;;
esac
exec "${DOCKER:-docker}" run --rm --user "$(id -u):$(id -g)" \
	-e GCC_IMAGE_STAMP -e RELEASE_DATE -e SOURCE_REVISION -e NATIVE_CFLAGS -e NATIVE_LDFLAGS \
	-e GCC_CALLS_PLUGIN \
	-v "$source:/opt/code" -w /opt/code "$image" "$@"
