#!/usr/bin/env python3
"""Compares the audio of two builds: runs the test plan's regression games (see
scripts/lib/test_plan.py), played with their input, and the audio test ROMs in both, and reports the
ROMs whose samples differ, by how much: the largest sample difference, and the RMS of the difference
in dBFS. Needs numpy.

Build the reference with scripts/build_reference.sh. Without a build folder, the release one is
brought up to date first. ROMs that don't run in either build are skipped.
"""

import argparse
import re
import sys
import tempfile
from pathlib import Path

import numpy as np

from lib import headless, test_plan
from lib.paths import ROMS


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("-v", "--verbose", action="store_true", help="also list the ROMs whose audio is the same")
    parser.add_argument("--frames", type=int, default=2400, metavar="N", help="frames per ROM (default: %(default)s)")
    parser.add_argument("reference", help="the reference's build folder")
    parser.add_argument("build", nargs="?", help="the build folder (default: ../mite_build_release)")
    args = parser.parse_args()
    reference, runner = headless.runner(args.reference), headless.runner(args.build)

    roms = [(path, input) for path, _, input in test_plan.played("regression")]
    roms += [(path, "") for path in test_plan.test_roms() if re.search("apu|dmc|volume|mixer", str(path.relative_to(ROMS)))]
    with tempfile.TemporaryDirectory() as out:
        def record(item):
            index, (path, input) = item
            wavs = [Path(out) / f"{index}.ref.wav", Path(out) / f"{index}.wav"]
            for r, wav in zip((reference, runner), wavs):
                headless.run(r, path, "--frames", args.frames, "--input", input, "--wav", wav)
            return [np.fromfile(wav, np.int16)[22:].astype(np.int64) if wav.exists() else None for wav in wavs]  # past the 44-byte header

        same = differ = skipped = 0
        for (path, _), (a, b) in zip(roms, headless.parallel(record, enumerate(roms))):
            name = test_plan.name(path)
            if a is None and b is None:
                skipped += 1
                continue
            if a is None or b is None:
                differ += 1
                print(f"{name:58} DIFFERS (only in the {'reference' if b is None else 'build'})")
                continue
            if len(a) == len(b) and np.array_equal(a, b):
                same += 1
                if args.verbose:
                    print(f"{name:58} SAME")
                continue
            differ += 1
            n = min(len(a), len(b))
            diff = a[:n] - b[:n]
            rms = np.sqrt(np.mean(diff.astype(np.float64) ** 2)) if n else 0
            db = f"{20 * np.log10(rms / 32768):.1f} dBFS" if rms else "-inf dBFS"
            length = f", {len(b) - len(a):+d} samples" if len(a) != len(b) else ""
            print(f"{name:58} DIFFERS (max {int(np.abs(diff).max()) if n else 0}, RMS {db}{length})")
    print(f"{same}/{same + differ} ROMs with identical audio ({skipped} skipped)")
    sys.exit(differ != 0)


if __name__ == "__main__":
    main()
