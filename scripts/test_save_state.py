#!/usr/bin/env python3
"""Checks that saving and loading state doesn't change emulation. Runs the CPU, PPU and APU test ROMs
with a save, reset and load after every frame, then plays the test plan's save_state games (see
scripts/lib/test_plan.py: one per mapper, plus large PRG RAM and battery-backed carts) with and
without it, and compares their final state.

Prints the failures and a summary, or with --verbose every result. A build given by its name is brought
up to date first.
"""

import argparse
import subprocess
import sys

from lib import headless, paths, test_plan
from lib.paths import REPO


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("-v", "--verbose", action="store_true", help="print every result")
    paths.add_build_options(parser, "test", default="checked")
    args = parser.parse_args()
    runner = headless.runner(args.build)
    test_roms = [REPO / "scripts/test_roms.py", *(["--verbose"] if args.verbose else []), "--build", runner.parent,
                 "--area", "cpu_ppu", "--area", "apu", "--", "--round-trip"]
    status = subprocess.run(test_roms).returncode

    def check(game):
        path, _, input = game
        command = [path, "--frames", 2400, "--input", input, "--state-hash"]
        normal = headless.state(headless.run(runner, *command)[1])
        round_trip = headless.state(headless.run(runner, *command, "--round-trip")[1])
        return "PASS" if normal and normal == round_trip else f"FAIL ({normal} vs {round_trip})"

    games = test_plan.played("save_state")
    results = headless.parallel(check, games)
    for (path, _, _), result in zip(games, results):
        if result != "PASS" or args.verbose:
            print(f"{test_plan.name(path):58} {result}")
    passed = results.count("PASS")
    print(f"{passed}/{len(results)} games passed")
    sys.exit(status or passed != len(results))


if __name__ == "__main__":
    main()
