#!/bin/sh
# Checks the composite video signal on a PC, without a board: the colors, and the firmware's own output
# code (src/platform/pico/video/composite.cpp) against a fake DMA. See tools/composite/test_composite.cpp.
#
# Usage: scripts/test_composite.sh
case "$1" in -h | --help) sed -n '2,/^[^#]/s/^# \{0,1\}//p' "$0"; exit 0 ;; esac
set -e
root="$(cd "$(dirname "$0")/.." && pwd)"
scratch="$(mktemp -d)"
trap 'rm -rf "$scratch"' EXIT

. "$root/tools/composite/fake_sdk.sh"
fake_sdk "$scratch"

fake_sdk_cxx -O1 -g -fsanitize=address,undefined "$root/tools/composite/test_composite.cpp" "$root/src/emu/palette.cpp" "$root/src/ui/overlay.cpp" -o "$scratch/test_composite"
"$scratch/test_composite"
