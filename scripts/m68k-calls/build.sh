#!/bin/sh
# Build the host GCC extension with the two compilers already pinned by the project.
set -eu
source_dir=$1
gcc_image=$2
host_image=$3
docker=${DOCKER:-docker}
# Key both images and this build recipe. Concurrent exports can build independently.
key=$({
	cat "$source_dir/scripts/m68k-calls/calls.c" "$source_dir/scripts/m68k-calls/build.sh"
	printf '%s\n' "$gcc_image" "$host_image"
} | sha256sum | cut -d' ' -f1)
output="$source_dir/build/gcc-plugins/$key"
module="$output/native-calls.so"
if [ ! -f "$module" ]; then
	mkdir -p "$output"
	stage=$(mktemp -d "$output/work.XXXXXX")
	trap 'rm -rf -- "$stage"' EXIT
	cp "$source_dir/scripts/m68k-calls/calls.c" "$stage/"
	"$docker" run --rm --user "$(id -u):$(id -g)" -v "$stage:/work" -w /work "$gcc_image" sh -ec '
		headers=$(m68k-amigaos-gcc -print-file-name=plugin)/include
		cp "$headers/configargs.h" "$headers/plugin-version.h" "$headers/plugin.def" .
		# The plugin ABI is C. The rest of plugin.h contains GCC C++ internals.
		# Import the public declarations and the backend choices from the exact SDK.
		{
			echo "enum plugin_event {"
			echo "#define DEFEVENT(name) name,"
			echo "#include \"plugin.def\""
			echo "#undef DEFEVENT"
			echo "};"
			sed -n "/^struct plugin_gcc_version$/,/^};/p; /^struct plugin_name_args$/,/^};/p;
				/^extern bool plugin_default_version_check /,/);/p;
				/^typedef void (\*plugin_callback_func)/,/);/p;
				/^extern void register_callback /,/);/p" "$headers/plugin.h"
			sed -n "/^extern const char \*m68k_symbolic_call;/,/^extern enum M68K_SYMBOLIC_CALL m68k_symbolic_call_var;/p" \
				"$headers/config/m68k/m68k.h"
		} >calls-api.h'
	"$docker" run --rm --user "$(id -u):$(id -g)" -v "$stage:/work" -w /work "$host_image" \
		cc -std=c99 -Wall -Werror -Os -fPIC -shared -nostdlib -I. calls.c -o native-calls.so
	mv -f "$stage/native-calls.so" "$module"
fi
printf '%s\n' "/opt/code/build/gcc-plugins/$key/native-calls.so"
