#!/bin/sh
# Formats the C++ sources with clang-format (.clang-format), third_party/ aside.
#
# Usage: scripts/clang_format.sh
case "$1" in -h | --help) sed -n '2,/^[^#]/s/^# \{0,1\}//p' "$0"; exit 0 ;; esac
set -e
cd "$(dirname "$0")/.."
git ls-files -z '*.cpp' '*.h' '*.hpp' '*.inc' ':!:third_party/' | xargs -0 clang-format -i
