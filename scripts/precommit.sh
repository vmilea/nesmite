#!/bin/sh
# The checks a commit needs, going by what changed: none for docs and scripts alone. Otherwise makes
# the default builds (scripts/build.sh), checks the hot data's placement and, if the emulator core
# changed, runs the test ROMs and the save state test. Stops at the first failure.
#
# Usage: scripts/precommit.sh
case "$1" in -h | --help) sed -n '2,/^[^#]/s/^# \{0,1\}//p' "$0"; exit 0 ;; esac

cd "$(dirname "$0")/.." || exit 1
if ! git status --porcelain --no-renames | cut -c4- | grep -qEv '^(docs/|scripts/|\.claude/)|\.md$'; then
    echo "No code changed: nothing to check."
    exit 0
fi
set -e
scripts/build.sh
scripts/test_hot_layout.sh
if [ -n "$(git status --porcelain -- src/emu)" ]; then
    echo "test_roms:"
    scripts/test_roms.py
    echo "test_save_state:"
    scripts/test_save_state.py
fi
echo "All checks passed."
