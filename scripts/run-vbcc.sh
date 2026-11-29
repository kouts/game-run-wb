#!/bin/sh
# Run a build command in the pinned VBCC image on a supplied source directory.
set -eu

project=$(CDPATH='' cd -- "$(dirname "$0")/.." && pwd)
source=$(CDPATH='' cd -- "$1" && pwd)
shift
image=$(cat "$project/config/vbcc-image")
stamp=VBCC_IMAGE_STAMP
# Archived makefiles use the former stamp variable for incremental builds.
if [ -f "$source/Makefile.docker" ] && grep -q 'GAMELAUNCH_VBCC_IMAGE' "$source/Makefile.docker"; then
	stamp=GAMELAUNCH_VBCC_IMAGE
fi
exec "${DOCKER:-docker}" run --rm --user "$(id -u):$(id -g)" \
	-e "$stamp=$image" -e RELEASE_DATE -e SOURCE_REVISION -e NATIVE_CFLAGS -e NATIVE_LDFLAGS \
	-e NATIVE_NEAR_CODE \
	-v "$source:/opt/code" -w /opt/code "$image" "$@"
