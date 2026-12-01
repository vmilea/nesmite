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

g++ -std=c++20 -O1 -g -fsanitize=address,undefined -DMITE_FEATURE_COMPOSITE_VIDEO=1 -DMITE_FEATURE_AUDIO_HDMI=0 -DMITE_FEATURE_AUDIO_I2S=1 -DMITE_FEATURE_AUDIO_PWM=1 -DMITE_FEATURE_PICO_BOOTLOADER=0 -DMITE_MCU -DMITE_PICO $(pico_board_flags) \
    -I"$scratch" -I"$root/src" -I"$root/src/platform/pico/video" \
    "$root/tools/composite/test_composite.cpp" "$root/src/emu/palette.cpp" "$root/src/ui/overlay.cpp" -o "$scratch/test_composite"
"$scratch/test_composite"
