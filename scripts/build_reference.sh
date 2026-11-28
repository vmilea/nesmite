#!/bin/sh
# Builds a commit in a folder of its own, to compare the working tree with, and prints the build's
# folder, e.g. scripts/test_identical.py "$(scripts/build_reference.sh)". The commit is checked out to
# ../mite_reference/<commit>/mite, with its builds beside it, as in the main tree. Both are kept and
# reused, until scripts/clean.sh.
#
# Usage: scripts/build_reference.sh [commit] [build's name]   (default: HEAD, release)
case "$1" in -h | --help) sed -n '2,/^[^#]/s/^# \{0,1\}//p' "$0"; exit 0 ;; esac

cd "$(dirname "$0")/.." || exit 1
commit=$(git rev-parse --verify --quiet "${1:-HEAD}^{commit}")
if [ -z "$commit" ]; then
    echo "Error: no commit ${1:-HEAD}" >&2
    exit 1
fi
name="${2:-release}"
tools=$(realpath tools)
mkdir -p "../mite_reference/$commit" || exit 1
root=$(realpath "../mite_reference/$commit")
# One run per commit at a time: runs in parallel would check out or build in the same folder
exec 9<"$root" && flock 9 || exit 1

if [ ! -d "$root/mite" ]; then
    git worktree add -q --force --detach "$root/mite" "$commit" >&2 || exit 1
fi
build="$root/mite_build_$name"
if ! output=$(cd "$root/mite" && . "$tools/configure_build.sh" &&
    { [ -f "$build/CMakeCache.txt" ] || configure_build "$name" "$build" 2>&1; } &&
    cmake --build "$build" 2>&1 </dev/null); then
    printf '%s\n' "$output" >&2
    exit 1
fi
echo "$build"
