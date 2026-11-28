#!/usr/bin/env python3
"""Compares the output of two builds: runs the test plan's regression games (see
scripts/lib/test_plan.py), played with their input, and every test ROM in both, and reports the ROMs
whose video, audio, final state or result differ.

Build the reference with scripts/build_reference.sh. Without a build folder, the release one is
brought up to date first. ROMs that don't run in either build are skipped. Each run is bounded by the
frame count (test ROMs may finish early on their own). Options after -- go to mite_headless, for
every run, e.g. -- --show-every 4 to check that hidden frames don't change the emulation.
"""

import argparse
import difflib
import sys

from lib import headless, test_plan


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter,
                                     usage="%(prog)s [options] REFERENCE [BUILD] [-- MITE_HEADLESS_OPTION...]")
    parser.add_argument("-v", "--verbose", action="store_true", help="also list the ROMs whose output is the same")
    parser.add_argument("--frames", type=int, default=2400, metavar="N", help="frames per ROM (default: %(default)s)")
    parser.add_argument("--ignore-state", action="store_true", help="ignore the final state, for a reference with another SAVE_STATE_VERSION")
    parser.add_argument("--draw-every", type=int, metavar="N",
                        help="the build draws only every Nth frame, and both are compared on those: compare a build with "
                        "itself to check that hidden frames don't change the shown ones")
    parser.add_argument("reference", help="the reference's build folder")
    parser.add_argument("build", nargs="?", help="the build folder (default: ../mite_build_release)")
    own, options = headless.split_options(sys.argv[1:])
    args = parser.parse_args(own)
    reference, runner = headless.runner(args.reference), headless.runner(args.build)
    build_options = []
    if args.draw_every is not None:
        options += ["--hash-every", str(args.draw_every)]
        build_options = ["--show-every", str(args.draw_every)]

    def output(runner, command):
        code, text = headless.run(runner, *command)
        return [line for line in text.splitlines() + [f"EXIT {code}"] if not (args.ignore_state and line.startswith("STATE"))]

    def outputs(rom):
        path, input = rom
        command = [path, "--frames", args.frames, "--input", input, "--output-hash", "--state-hash", *options]
        return output(reference, command), output(runner, command + build_options)

    roms = [(path, input) for path, _, input in test_plan.played("regression")] + [(path, "") for path in test_plan.test_roms()]
    same = differ = skipped = 0
    for (path, _), (a, b) in zip(roms, headless.parallel(outputs, roms)):
        name = test_plan.name(path)
        if not any(line.startswith("HASH") for line in a + b):
            skipped += 1
        elif a == b:
            same += 1
            if args.verbose:
                print(f"{name:58} SAME")
        else:
            differ += 1
            # the first reference line that differs, as hashes are printed every 60 frames
            opcodes = difflib.SequenceMatcher(None, a, b, autojunk=False).get_opcodes()
            words = next((a[i].split() for tag, i, _, _, _ in opcodes if tag in ("replace", "delete")), None)
            first = ("extra output" if words is None else f"by frame {words[1]}" if words[0] == "HASH"
                     else "final state" if words[0] == "STATE" else " ".join(words[:2]))
            print(f"{name:58} DIFFERS ({first})")
    print(f"{same}/{same + differ} ROMs with identical output ({skipped} skipped)")
    sys.exit(differ != 0)


if __name__ == "__main__":
    main()
