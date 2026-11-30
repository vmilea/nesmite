#!/bin/sh
# Replaces third_party/tinyusb/ with TinyUSB at another commit, trimmed to what the firmware's build
# reads, and records the commit in its README.md. Prints upstream's commits since the current one
# that touch the kept files. Reviewing the update is up to you: see third_party/tinyusb/README.md.
#
# Usage: scripts/update_tinyusb.sh [commit]   (default: upstream's master)
case "$1" in -h | --help) sed -n '2,/^[^#]/s/^# \{0,1\}//p' "$0"; exit 0 ;; esac

cd "$(dirname "$0")/.." || exit 1
dest=third_party/tinyusb
readme=$dest/README.md
old=$(sed -n 's/^Commit: `\([0-9a-f]*\)`$/\1/p' "$readme")
if [ -z "$old" ]; then
    echo "Error: no 'Commit: \`...\`' line in $readme" >&2
    exit 1
fi

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
clone="$work/tinyusb"
echo "Cloning TinyUSB..." >&2
git clone -q --filter=blob:none --no-checkout https://github.com/hathach/tinyusb.git "$clone" || exit 1
new=$(git -C "$clone" rev-parse --verify --quiet "${1:-origin/master}^{commit}")
if [ -z "$new" ]; then
    echo "Error: no commit ${1:-master} upstream" >&2
    exit 1
fi
old=$(git -C "$clone" rev-parse --verify --quiet "$old^{commit}")
if [ -z "$old" ]; then
    echo "Error: the current commit isn't upstream" >&2
    exit 1
fi
git -C "$clone" -c advice.detachedHead=false checkout -q "$new" || exit 1

# What the TinyUSB CMake in the Pico SDK (src/rp2_common/tinyusb/) and the firmware read: the stack,
# the RP2040 family CMake for the SDK's own board, and the drivers for the chip's port and PIO-USB.
keep="LICENSE src hw/bsp/family_support.cmake hw/bsp/sysview_manifest.cmake hw/bsp/board_api.h
    hw/bsp/ansi_escape.h hw/bsp/rp2040/family.cmake hw/bsp/rp2040/family.c
    hw/bsp/rp2040/pico_sdk_import.cmake hw/bsp/rp2040/boards/pico_sdk"

for path in $keep; do
    if [ ! -e "$clone/$path" ]; then
        echo "Error: upstream has no $path: check what the SDK's TinyUSB CMake reads now" >&2
        exit 1
    fi
done
find "$dest" -mindepth 1 -maxdepth 1 ! -name README.md -exec rm -rf {} +
for path in $keep; do
    mkdir -p "$dest/$(dirname "$path")"
    cp -R "$clone/$path" "$dest/$path"
done
for driver in "$dest"/src/portable/*; do
    [ "${driver##*/}" = raspberrypi ] || rm -rf "$driver"
done
sed -i "s/^Commit: \`[0-9a-f]*\`$/Commit: \`$new\`/" "$readme"

if [ "$old" = "$new" ]; then
    echo "Already at $new: files refreshed."
    exit 0
fi
echo "Updated from $old to $new. Upstream's commits touching the kept files:"
# shellcheck disable=SC2086 # $keep is a list of paths
git -C "$clone" log --oneline --no-decorate "$old..$new" -- $keep
