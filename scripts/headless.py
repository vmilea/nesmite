#!/usr/bin/env python3
"""Runs mite_headless on a game as the tests do: the release build's, brought up to date first, from
../mite_run (where it reads nes20.db), playing the game's recorded input (games.yaml, see
scripts/lib/test_plan.py) or else the default one, unless --input is given.

  scripts/headless.py ROM [mite_headless options]

e.g. scripts/headless.py game.nes --frames 901 --capture 900 game.ppm
"""

import os
import sys

from lib import headless, paths, test_plan

# mite_headless's options that take a path, and where it is among their values
PATH_OPTIONS = {"--from-state": 1, "--to-state": 1, "--recent": 1, "--battery": 1, "--wav": 1, "--capture": 2,
                "--capture-colors": 2}


def main():
    if len(sys.argv) < 2 or sys.argv[1] in ("-h", "--help"):
        print(__doc__.strip())
        return
    rom, args = os.path.abspath(sys.argv[1]), sys.argv[2:]
    for i, arg in enumerate(args):
        if arg in PATH_OPTIONS and i + PATH_OPTIONS[arg] < len(args):
            args[i + PATH_OPTIONS[arg]] = os.path.abspath(args[i + PATH_OPTIONS[arg]])
    if "--input" not in args:
        args += ["--input", test_plan.input_of(test_plan.load_games(), rom)]
    runner = headless.runner()
    os.chdir(paths.RUN)
    os.execv(runner, [runner, rom, *args])


if __name__ == "__main__":
    main()
