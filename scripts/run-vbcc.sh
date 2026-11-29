#!/bin/sh
# Run a build command in the pinned VBCC image on a supplied source directory.
set -eu

project=$(CDPATH='' cd -- "$(dirname "$0")/.." && pwd)
source=$(CDPATH='' cd -- "$1" && pwd)
shift
image=$(cat "$project/config/vbcc-image")
stamp=VBCC_IMAGE_STAMP
if [ -f "$source/Makefile.docker" ]; then
	build_stamp=$(sed -n '/^build\/\.vbcc-image:/{n;s/.*quote,\$(\([A-Za-z_][A-Za-z0-9_]*\)).*/\1/p;}' "$source/Makefile.docker")
	stamp=${build_stamp:-$stamp}
fi
exec "${DOCKER:-docker}" run --rm --user "$(id -u):$(id -g)" \
	-e "$stamp=$image" -e RELEASE_DATE -e SOURCE_REVISION -e NATIVE_CFLAGS -e NATIVE_LDFLAGS \
	-e NATIVE_NEAR_CODE \
	-v "$source:/opt/code" -w /opt/code "$image" "$@"
