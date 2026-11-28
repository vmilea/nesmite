#!/usr/bin/env python3
"""Reflows the Markdown docs (root, docs/ and its subfolders) to a fixed column width.

Code must be fenced: an indented code block is indistinguishable from a list continuation here, and
gets reflowed like prose.
"""

import argparse
import glob
import os
import re
import sys

WIDTH = 100

FENCE_RE = re.compile(r"^\s*(`{3,}|~{3,})")
HEADING_RE = re.compile(r"^ {0,3}#{1,6}(\s|$)")
SETEXT_RE = re.compile(r"^ {0,3}=+ *$")
HR_RE = re.compile(r"^ {0,3}((-[ \t]*){3,}|(\*[ \t]*){3,}|(_[ \t]*){3,})$")
BULLET_RE = re.compile(r"^( *)([-*+]|\d{1,9}[.)])( +)(.*)$")
EMPTY_ITEM_RE = re.compile(r"^ *([-*+]|\d{1,9}[.)]) *$")
QUOTE_RE = re.compile(r"^ {0,3}> ?")
LINKDEF_RE = re.compile(r"^ {0,3}\[[^\]]+\]:\s")
HTML_RE = re.compile(r"^ {0,3}<")

# Tokens that would be re-read as block markup if a wrap put them at line start.
NO_LINE_START_RE = re.compile(r"^([-*+>#|=]+|\d{1,9}[.)])$|^[`~]{3,}")


def code_span_end(text, start):
    """End of the code span opening at start; an unterminated run of backticks is literal text."""
    i = start
    while i < len(text) and text[i] == "`":
        i += 1
    run_end = i
    run = i - start
    while i < len(text):
        if text[i] != "`":
            i += 1
            continue
        close = i
        while i < len(text) and text[i] == "`":
            i += 1
        if i - close == run:
            return i
    return run_end


def delimited_end(text, start, opening, closing):
    """End of the bracketed run opening at start, skipping code spans, or None if it never closes."""
    depth = 0
    i = start
    while i < len(text):
        if text[i] == "`":
            i = code_span_end(text, i)
            continue
        depth += (text[i] == opening) - (text[i] == closing)
        i += 1
        if depth == 0:
            return i
    return None


def link_end(text, start):
    """End of the inline link opening at start, or None if the bracket doesn't open one."""
    label_end = delimited_end(text, start, "[", "]")
    if label_end is None or text[label_end : label_end + 1] != "(":
        return None
    return delimited_end(text, label_end, "(", ")")


def tokenize(text):
    """Split on whitespace, keeping code spans and links whole, and block markup off line starts."""
    toks = []
    cur = []
    i = 0
    while i < len(text):
        if text[i] == "`":
            end = code_span_end(text, i)
            cur.append(text[i:end])
            i = end
            continue
        if text[i] == "[":
            end = link_end(text, i)
            if end is not None:
                cur.append(text[i:end])
                i = end
                continue
        if text[i] in " \t":
            if cur:
                toks.append("".join(cur))
                cur = []
        else:
            cur.append(text[i])
        i += 1
    if cur:
        toks.append("".join(cur))

    merged = []
    for tok in toks:
        if merged and NO_LINE_START_RE.match(tok):
            merged[-1] += " " + tok
        else:
            merged.append(tok)
    return merged


def wrap(text, prefix, indent, width):
    toks = tokenize(text)
    if not toks:
        return []
    lines = []
    cur = prefix + toks[0]
    for tok in toks[1:]:
        if len(cur) + 1 + len(tok) <= width:
            cur += " " + tok
        else:
            lines.append(cur)
            cur = indent + tok
    lines.append(cur)
    return lines


def is_verbatim(line):
    return bool(
        HEADING_RE.match(line)
        or SETEXT_RE.match(line)
        or HR_RE.match(line)
        or EMPTY_ITEM_RE.match(line)
        or line.strip().startswith("|")
        or LINKDEF_RE.match(line)
        or HTML_RE.match(line)
    )


def expand_indent(line):
    """Leading tabs advance to 4-column tab stops, as CommonMark reads them.

    Block classification has to happen on the expanded form: wrapping drops the tab, so a line
    the first pass read as a paragraph would come back as a list item on the second.
    """
    width = 0
    for ch in line:
        if ch == " ":
            width += 1
        elif ch == "\t":
            width += 4 - width % 4
        else:
            break
    return " " * width + line.lstrip(" \t")


def reflow(lines, width):
    out = []
    i = 0
    while i < len(lines):
        line = expand_indent(lines[i])

        fence = FENCE_RE.match(line)
        if fence:
            marker = fence.group(1)
            out.append(line)
            i += 1
            while i < len(lines):
                out.append(lines[i])
                i += 1
                closing = out[-1].strip()
                if closing.startswith(marker) and set(closing) == {marker[0]}:
                    break
            continue

        if not line.strip():
            out.append("")
            i += 1
            continue

        if QUOTE_RE.match(line):
            j = i
            while j < len(lines) and QUOTE_RE.match(lines[j]):
                j += 1
            inner = [QUOTE_RE.sub("", l, count=1) for l in lines[i:j]]
            out += ["> " + l if l else ">" for l in reflow(inner, width - 2)]
            i = j
            continue

        if is_verbatim(line):
            out.append(line.rstrip())
            i += 1
            continue

        bullet = BULLET_RE.match(line)
        if bullet:
            lead, marker, gap, first = bullet.groups()
            prefix = lead + marker + gap
        else:
            prefix = re.match(r"^ *", line).group(0)
            first = line[len(prefix) :]
        indent = " " * len(prefix)

        parts = [first]
        i += 1
        while i < len(lines):
            nxt = expand_indent(lines[i])
            if (
                not nxt.strip()
                or FENCE_RE.match(nxt)
                or QUOTE_RE.match(nxt)
                or BULLET_RE.match(nxt)
                or is_verbatim(nxt)
            ):
                break
            parts.append(nxt.strip())
            i += 1
        out += wrap(" ".join(p for p in parts if p), prefix, indent, width)
    return out


def format_text(text, width):
    body = "\n".join(reflow(text.split("\n"), width))
    return body.rstrip("\n") + "\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("paths", nargs="*", help="Markdown files (default: root, docs/ and its subfolders)")
    parser.add_argument("--check", action="store_true", help="report unformatted files, write nothing")
    parser.add_argument("--width", type=int, default=WIDTH, help="wrap column (default: %(default)s)")
    args = parser.parse_args()

    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    paths = args.paths or sorted(
        glob.glob(os.path.join(root, "*.md")) + glob.glob(os.path.join(root, "docs", "**", "*.md"), recursive=True)
    )

    stale = []
    for path in paths:
        if not path.endswith(".md"):
            continue
        with open(path, encoding="utf-8") as f:
            original = f.read()
        formatted = format_text(original, args.width)
        if formatted == original:
            continue
        stale.append(os.path.relpath(path, root))
        if not args.check:
            with open(path, "w", encoding="utf-8") as f:
                f.write(formatted)

    if args.check and stale:
        print("Needs formatting: " + " ".join(stale), file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
