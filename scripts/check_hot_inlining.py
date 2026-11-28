#!/usr/bin/env python3
"""Fails if hot code inlines or calls a function whose inlining GCC decides on its own.

GCC inlines a function declared inline (in a class included) within size limits, and a function
called once unless its caller grows too much: an unrelated edit can tip either. So a hot function
must not inline or call such a function from src/ without MITE_ALWAYS_INLINE or MITE_NEVER_INLINE
(or MITE_COLD), unless it's trivial: in src/base/, or small enough that inlining doesn't grow the
code.
"""
import argparse
import os
import re
import subprocess
import sys
from collections import defaultdict

TRIVIAL_BYTES = 32  # per site: about what a call with its arguments takes

parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
parser.add_argument("elf", help="the firmware")
parser.add_argument("hot", help="a regex matching the hot functions' names")
args = parser.parse_args()
elf, hot_re = args.elf, re.compile(args.hot)
root = os.path.dirname(os.path.dirname(os.path.abspath(__file__))) + "/"

die_re = re.compile(r"^0x([0-9a-f]+):(\s+)(DW_TAG_\w+|NULL)")
attr_re = re.compile(r"^\s+(DW_AT_\w+)\s*\((.*)$")
range_re = re.compile(r"\[0x([0-9a-f]+), 0x([0-9a-f]+)\)")

dies = {}
stack = []
cur = None
last_attr = None
dump = subprocess.Popen(["llvm-dwarfdump", "--debug-info", elf], stdout=subprocess.PIPE, text=True)
for line in dump.stdout:
    m = die_re.match(line)
    if m:
        off, depth, tag = int(m.group(1), 16), len(m.group(2)), m.group(3)
        while stack and stack[-1][0] >= depth:
            stack.pop()
        if tag == "NULL":
            cur = None
            continue
        cur = {"tag": tag, "children": [], "ranges": []}
        if stack:
            dies[stack[-1][1]]["children"].append(off)
        dies[off] = cur
        stack.append((depth, off))
        last_attr = None
        continue
    if cur is None:
        continue
    m = attr_re.match(line)
    if m:
        name, val = m.groups()
        last_attr = name
        if name in ("DW_AT_abstract_origin", "DW_AT_specification", "DW_AT_call_origin"):
            r = re.match(r"0x([0-9a-f]+)", val)
            if r:
                cur[name] = int(r.group(1), 16)
        elif name in ("DW_AT_name", "DW_AT_linkage_name", "DW_AT_decl_file"):
            r = re.match(r'"(.*)"\)', val)
            if r:
                cur[name] = r.group(1)
        elif name == "DW_AT_decl_line":
            cur[name] = int(val.rstrip(")"), 0)
        elif name == "DW_AT_low_pc":
            cur["low"] = int(val.rstrip(")"), 16)
        elif name == "DW_AT_high_pc":
            cur["high"] = int(val.rstrip(")"), 16)
        cur["ranges"] += [(int(a, 16), int(b, 16)) for a, b in range_re.findall(val)]
    elif last_attr == "DW_AT_ranges":
        cur["ranges"] += [(int(a, 16), int(b, 16)) for a, b in range_re.findall(line)]
if dump.wait() != 0:
    sys.exit("llvm-dwarfdump failed")


def size(d):
    spans = d["ranges"] or ([(d["low"], d["high"])] if "low" in d and "high" in d else [])
    return sum(b - a for a, b in spans if a and 0 < b - a < 0x10000)


def chain(off):
    """The DIE and those it refers to, through abstract origins and specifications."""
    seen = []
    while off is not None and off not in seen and off in dies:
        seen.append(off)
        off = dies[off].get("DW_AT_abstract_origin", dies[off].get("DW_AT_specification"))
    return [dies[o] for o in seen]


def attr(off, name):
    return next((d[name] for d in chain(off) if name in d), None)


def where(off):
    d = next((d for d in chain(off) if "DW_AT_decl_file" in d and "DW_AT_decl_line" in d), None)
    return (d["DW_AT_decl_file"], d["DW_AT_decl_line"]) if d else (None, 0)


sources = {}


def declaration(off):
    """The source of the function's declaration, up to its name."""
    path, line = where(off)
    if path not in sources:
        try:
            with open(path) as f:
                sources[path] = f.read().split("\n")
        except (OSError, TypeError):
            sources[path] = []
    lines = sources[path]
    text = " ".join(lines[max(0, line - 3) : line])
    return re.split(r"[;{}]\s", text)[-1], lines[line - 1] if lines else ""


def decided(off):
    text, _ = declaration(off)
    return re.search(r"MITE_(ALWAYS_INLINE|LAMBDA_ALWAYS_INLINE|NEVER_INLINE|COLD)\b", text)


def declared_inline(off):
    text, line = declaration(off)
    return line[:1] in (" ", "\t") or re.search(r"\b(inline|constexpr)\b", text)


def key(off):
    return (attr(off, "DW_AT_linkage_name") or attr(off, "DW_AT_name"),) + where(off)


uses = defaultdict(int)  # by key: inlined and call sites in the whole program
for d in dies.values():
    if d["tag"] == "DW_TAG_inlined_subroutine" and "DW_AT_abstract_origin" in d:
        uses[key(d["DW_AT_abstract_origin"])] += 1
    elif d["tag"] in ("DW_TAG_call_site", "DW_TAG_GNU_call_site") and "DW_AT_call_origin" in d:
        uses[key(d["DW_AT_call_origin"])] += 1

functions = [o for o, d in dies.items() if d["tag"] == "DW_TAG_subprogram" and (d["ranges"] or "low" in d)]
names = [attr(o, "DW_AT_linkage_name") or attr(o, "DW_AT_name") or "?" for o in functions]
demangled = subprocess.run(["c++filt"], input="\n".join(names), capture_output=True, text=True).stdout.split("\n")
display = dict(zip(names, demangled))

inlined = {}  # key -> [callee DIE, bytes, sites, callers]
called = {}  # key -> [callee DIE, callers]


def walk(off, caller):
    for c in dies[off]["children"]:
        d = dies[c]
        if d["tag"] == "DW_TAG_inlined_subroutine" and "DW_AT_abstract_origin" in d:
            e = inlined.setdefault(key(d["DW_AT_abstract_origin"]), [d["DW_AT_abstract_origin"], 0, 0, set()])
            e[1] += size(d)
            e[2] += 1
            e[3].add(caller)
            walk(c, caller)
        elif d["tag"] in ("DW_TAG_call_site", "DW_TAG_GNU_call_site"):
            if "DW_AT_call_origin" in d:
                called.setdefault(key(d["DW_AT_call_origin"]), [d["DW_AT_call_origin"], set()])[1].add(caller)
        else:
            walk(c, caller)


for off, name in zip(functions, demangled):
    if hot_re.search(name):
        walk(off, name.split("(")[0])


def ours(off):
    path, _ = where(off)
    return path is not None and path.startswith(root + "src/")


def describe(off, callers, extra=""):
    path, line = where(off)
    name = attr(off, "DW_AT_linkage_name") or attr(off, "DW_AT_name")
    name = display.get(name) or subprocess.run(["c++filt", name], capture_output=True, text=True).stdout.strip()
    return f"  {path[len(root):]}:{line} {name.split('(')[0]}{extra} <- {', '.join(sorted(callers))}"


found = []
for k, (off, nbytes, sites, callers) in inlined.items():
    path, _ = where(off)
    if ours(off) and not decided(off) and not path.startswith(root + "src/base/"):
        if nbytes > TRIVIAL_BYTES * sites:
            found.append(describe(off, callers, f" (inlined, {nbytes} bytes)"))
for k, (off, callers) in called.items():
    if ours(off) and not decided(off) and (declared_inline(off) or uses[k] == 1):
        found.append(describe(off, callers, " (called)"))

if found:
    print(f"{os.path.basename(os.path.dirname(os.path.abspath(elf)))}: hot code leaves these to GCC:")
    print("\n".join(sorted(found)))
    sys.exit(1)
