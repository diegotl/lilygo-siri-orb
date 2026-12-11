#!/bin/sh
# Build and run the host preview of the Siri orb.
# Usage: [SIRI_VERSION=6|26|27] ./tools/host-preview/build.sh [output-dir]
# Writes animation PPM frames to output-dir (two cycles for Siri 6).
# The default directory is /tmp/siri-host-<version>/. SIRI_VERSION picks
# the animation (default 27) and SIRI_ROTATION the clockwise turn (0, 90,
# 180 or 270; default 0); set CXX to pick the compiler (default c++).

set -eu

script_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root_dir=$(CDPATH= cd -- "$script_dir/../.." && pwd)
version="${SIRI_VERSION:-27}"
rotation="${SIRI_ROTATION:-0}"
smoothing="${SIRI6_CONTENT_CROSSFADE_SECONDS:-0.0f}"
case "$version" in
    6|26|27) ;;
    *) echo "SIRI_VERSION must be 6, 26 or 27" >&2; exit 1 ;;
esac
if [ "$version" = 6 ]; then
    export SIRI6_ATLAS="$root_dir/assets/siri6/atlas.bin"
    if [ ! -r "$SIRI6_ATLAS" ]; then
        echo "Missing the bundled Siri 6 atlas at $SIRI6_ATLAS" >&2
        exit 1
    fi
fi
binary="${TMPDIR:-/tmp}/siri-host-preview-$version"

"${CXX:-c++}" -std=c++17 -O2 -DSIRI_VERSION="$version" -DSIRI_ROTATION="$rotation" -DSIRI6_CONTENT_CROSSFADE_SECONDS="$smoothing" \
    -I"$script_dir" \
    -I"$root_dir/include" \
    "$script_dir/host_main.cpp" \
    "$root_dir/src/main.cpp" \
    "$root_dir/src/siri_$version.cpp" \
    -o "$binary"

"$binary" "$@"
