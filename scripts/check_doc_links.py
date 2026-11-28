#!/usr/bin/env python3
"""Checks that the Markdown docs' links to other pages and their headings resolve.

Covers README.md, GUIDELINES.md, and docs/ with its subfolders. Anchors follow GitHub's: the heading in
lower case, without punctuation, spaces as dashes, and -1, -2... for repeats.
"""

import argparse
import glob
import os
import re
import sys

LINK_RE = re.compile(r"\]\(([^)#\s]*\.md)?(#[^)\s]+)?\)")
HEADING_RE = re.compile(r"^ {0,3}#{1,6}\s+(.*?)\s*#*\s*$")
FENCE_RE = re.compile(r"^\s*(`{3,}|~{3,})")


def anchors(path):
    found, seen, fenced = set(), {}, False
    with open(path) as f:
        for line in f:
            if FENCE_RE.match(line):
                fenced = not fenced
            heading = None if fenced else HEADING_RE.match(line)
            if heading:
                slug = re.sub(r"[^\w\- ]", "", heading[1].lower()).replace(" ", "-")
                count = seen.get(slug, 0)
                seen[slug] = count + 1
                found.add(slug if count == 0 else f"{slug}-{count}")
    return found


def main():
    argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter).parse_args()
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    pages = [os.path.join(root, "README.md"), os.path.join(root, "GUIDELINES.md")]
    pages += sorted(glob.glob(os.path.join(root, "docs", "**", "*.md"), recursive=True))
    errors = 0
    for page in pages:
        with open(page) as f:
            text = f.read()
        for link in LINK_RE.finditer(text):
            target, anchor = link[1], link[2]
            if not target and not anchor:
                continue
            path = os.path.normpath(os.path.join(os.path.dirname(page), target)) if target else page
            where = f"{os.path.relpath(page, root)}: {link[0][2:-1]}"
            if not os.path.exists(path):
                print(f"{where}: no such page")
                errors += 1
            elif anchor and anchor[1:] not in anchors(path):
                print(f"{where}: no such heading")
                errors += 1
    sys.exit(1 if errors else 0)


if __name__ == "__main__":
    main()
