#!/usr/bin/env python3
"""Prints the games of a test plan's list (see scripts/lib/test_plan.py), a line each: the path of its
file, then the list's other fields, separated by "|".
"""

import argparse

from lib.test_plan import entries


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("list", help="the list's name, e.g. scenes")
    args = parser.parse_args()
    for path, fields in entries(args.list):
        print("|".join([str(path)] + fields))


if __name__ == "__main__":
    main()
