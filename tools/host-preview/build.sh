#!/bin/sh
# Build and run the host preview of the Siri orb.
# Usage: ./tools/host-preview/build.sh [output-dir]
# Writes one full animation cycle as PPM frames to output-dir
# (default /tmp/siri-host-27/, see host_main.cpp). Set CXX to pick the
# compiler (default c++).

set -eu

script_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root_dir=$(CDPATH= cd -- "$script_dir/../.." && pwd)
binary="${TMPDIR:-/tmp}/siri-host-preview"

"${CXX:-c++}" -std=c++17 -O2 \
    -I"$script_dir" \
    -I"$root_dir/include" \
    "$script_dir/host_main.cpp" \
    "$root_dir/src/main.cpp" \
    "$root_dir/src/siri_27.cpp" \
    -o "$binary"

"$binary" "$@"
