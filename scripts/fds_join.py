#!/usr/bin/env python3
"""Joins a Famicom Disk System game's disks, dumped as separate .fds files, into one file, so that
the game can ask for each of them (the quick menu's INSERT DISK 2A).
"""

import argparse
import sys

SIDE_SIZE = 65500
HEADER_SIZE = 16


# The file's sides, counted from its size as the emulator does (some headers count more)
def read_sides(path):
    with open(path, "rb") as f:
        data = f.read()
    if data[:4] == b"FDS\x1a":
        data = data[HEADER_SIZE:]
        data = data[: len(data) - len(data) % SIDE_SIZE]
    elif data[:15] != b"\x01*NINTENDO-HVC*" or len(data) % SIDE_SIZE != 0:
        sys.exit(f"{path}: not an .fds file")
    if not data:
        sys.exit(f"{path}: no disk side")
    return [data[i : i + SIDE_SIZE] for i in range(0, len(data), SIDE_SIZE)]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("output", help="the file to write, not existing yet")
    parser.add_argument("inputs", nargs="+", metavar="input", help="the disks, in order (two or more)")
    args = parser.parse_args()
    if len(args.inputs) < 2:
        parser.error("give two disks or more")
    output, inputs = args.output, args.inputs
    sides = [side for path in inputs for side in read_sides(path)]
    if len(sides) > 255:
        sys.exit("over 255 sides")
    try:
        with open(output, "xb") as f:
            f.write(b"FDS\x1a" + bytes([len(sides)]) + bytes(HEADER_SIZE - 5))
            f.write(b"".join(sides))
    except FileExistsError:
        sys.exit(f"{output}: already exists")
    print(f"{output}: {len(sides)} sides")


if __name__ == "__main__":
    main()
