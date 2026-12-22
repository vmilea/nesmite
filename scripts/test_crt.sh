#!/bin/sh
# Compares the live CRT picture with the reference model on game frames, flat colors and known edges.
# Needs the test plan's scenes (tools/composite/scenes.sh). See tools/composite/compare_live.cpp.
#
# Usage: scripts/test_crt.sh
case "$1" in -h | --help) sed -n '2,/^[^#]/s/^# \{0,1\}//p' "$0"; exit 0 ;; esac
set -e
root="$(cd "$(dirname "$0")/.." && pwd)"
"$root/scripts/build.sh" release
headless="$root/../mite_build_release/mite_headless"
scratch="$(mktemp -d)"
trap 'rm -rf "$scratch"' EXIT

. "$root/tools/composite/fake_sdk.sh"
fake_sdk "$scratch"

fake_sdk_cxx -O2 -D_GLIBCXX_ASSERTIONS -march=x86-64-v3 "$root/tools/composite/compare_live.cpp" \
    "$root/src/platform/pc/sdl/crt_decoder.cpp" "$root/src/platform/pc/sdl/crt_tube.cpp" "$root/src/base/log.cpp" \
    "$root/src/emu/palette.cpp" "$root/src/ui/overlay.cpp" $(pkg-config --cflags --libs sdl3) -o "$scratch/compare_live"

. "$root/tools/composite/scenes.sh"
capture_scenes "$headless" "$scratch"

"$scratch/compare_live" "$scratch"/*.colors
