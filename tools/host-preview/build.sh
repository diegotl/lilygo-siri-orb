#!/bin/sh
# Build and run the host preview of the Siri orb.
# Usage: [SIRI_VERSION=26|27] ./tools/host-preview/build.sh [output-dir]
# Writes one full animation cycle as PPM frames to output-dir
# (default /tmp/siri-host-<version>/, see host_main.cpp). SIRI_VERSION picks
# the animation (default 27); set CXX to pick the compiler (default c++).

set -eu

script_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root_dir=$(CDPATH= cd -- "$script_dir/../.." && pwd)
version="${SIRI_VERSION:-27}"
case "$version" in
    26|27) ;;
    *) echo "SIRI_VERSION must be 26 or 27" >&2; exit 1 ;;
esac
binary="${TMPDIR:-/tmp}/siri-host-preview-$version"

"${CXX:-c++}" -std=c++17 -O2 -DSIRI_VERSION="$version" \
    -I"$script_dir" \
    -I"$root_dir/include" \
    "$script_dir/host_main.cpp" \
    "$root_dir/src/main.cpp" \
    "$root_dir/src/siri_$version.cpp" \
    -o "$binary"

"$binary" "$@"
