#!/bin/sh
# Removes the outputs of every ../mite_build_*/ build, keeping its configuration, and the reference
# builds in ../mite_reference/.
#
# Usage: scripts/clean.sh
case "$1" in -h | --help) sed -n '2,/^[^#]/s/^# \{0,1\}//p' "$0"; exit 0 ;; esac
set -e
cd "$(dirname "$0")/.."
for build in ../mite_build_*/; do
    [ ! -f "$build/CMakeCache.txt" ] || cmake --build "$build" --target clean
done
rm -rf ../mite_reference
git worktree prune
