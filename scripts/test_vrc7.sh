#!/bin/sh
# Compares the VRC7's synth with emu2413, with its output at the chip's rate. See
# tools/vrc7/compare_emu2413.cpp.
#
# Usage: scripts/test_vrc7.sh EMU2413-DIR
#
# EMU2413-DIR holds MesenCE's copy of emu2413, which leaves out the channels and drums the VRC7 lacks:
# Core/Shared/Utilities/ in a checkout of https://github.com/nesdev-org/MesenCE.
case "$1" in -h | --help) sed -n '2,/^[^#]/s/^# \{0,1\}//p' "$0"; exit 0 ;; esac
set -e
root="$(cd "$(dirname "$0")/.." && pwd)"
emu2413="$1"
if [ ! -f "$emu2413/emu2413.cpp" ]; then
    echo "Usage: $0 EMU2413-DIR (with emu2413.cpp)"
    exit 1
fi
scratch="$(mktemp -d)"
trap 'rm -rf "$scratch"' EXIT

g++ -std=c++20 -O2 -w -I"$emu2413" -c "$emu2413/emu2413.cpp" -o "$scratch/emu2413.o"
g++ -std=c++20 -O2 -D_GLIBCXX_ASSERTIONS -I"$root/src" -I"$emu2413" \
    "$root/tools/vrc7/compare_emu2413.cpp" "$scratch/emu2413.o" -o "$scratch/compare"
"$scratch/compare"
