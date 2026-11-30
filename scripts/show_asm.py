#!/usr/bin/env python3
"""Prints the assembly a build makes of a source file, with the build's own flags.

e.g. show_asm.py --build pico2_riscv_hdmi src/emu/apu.cpp

Takes the command for the file from the build's compile_commands.json (configure the build first)
and compiles it without LTO, so inlining across files differs from the firmware's.
"""

import argparse
import json
import os
import shlex
import subprocess
import sys

from lib import paths

DROP = {"-c", "-flto", "-flto=auto", "-ffat-lto-objects"}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    paths.add_build_options(parser, "compile with")
    parser.add_argument("source", metavar="FILE")
    args = parser.parse_args()
    source = args.source
    build = paths.chosen_build(args)
    try:
        with open(os.path.join(build, "compile_commands.json")) as f:
            entries = json.load(f)
    except FileNotFoundError:
        sys.exit(f"Error: {build} has no compile_commands.json: configure it first")
    path = os.path.realpath(source)
    entry = next((e for e in entries if os.path.realpath(os.path.join(e["directory"], e["file"])) == path), None)
    if entry is None:
        sys.exit(f"Error: {source} isn't compiled in {build}")
    args = entry["arguments"] if "arguments" in entry else shlex.split(entry["command"])
    command = []
    skip = False
    for arg in args:
        if skip:
            skip = False
        elif arg == "-o":
            skip = True
        elif arg not in DROP:
            command.append(arg)
    sys.exit(subprocess.run(command + ["-fno-lto", "-S", "-o", "-"], cwd=entry["directory"]).returncode)


if __name__ == "__main__":
    main()
