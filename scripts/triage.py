#!/usr/bin/env python3
"""Keeps the games' inputs, and finds the games that show a blank screen: their emulation went wrong.

  triage.py check [DIR] [--all | --match PATTERN]  checks the games under DIR (default: ../roms/)
  triage.py failing                              prints the games that fail, not waived, with their mapper
  triage.py browse                               opens a page that shows the games' pictures, with filters
  triage.py input ROM [--set]                    prints a game's input, or sets it from the standard input

The test plan's games.yaml (see scripts/lib/test_plan.py) has an entry for each game, by the
checksum of its file, under the first file name it was found with: its mapper and timing (from its header, updated on every run), its status,
an optional comment, and the input scripts/test_identical.py plays, if not the default (mite's
Ctrl+Shift+R records it). Statuses:

  ok           shows something
  fail         shows a blank screen: fewer than 10 frames after the first second have more than one
               color (it may change), playing for 10 seconds
  waived       a failure that's tolerated (set by hand, kept while the game fails)
  unsupported  refused by the emulator, e.g. a PAL game or an unsupported mapper
  unchecked    its input was set since the last check

A game is checked once (not in a folder with a name in EXCLUDED, at any depth), and again when
unchecked, or with --all, or when --match matches its file name (e.g. --match '*Mario*').
A check saves the last frame of each half second in ../mite_triage/pics/ as an animated PNG, named
after the file name's stem (with the checksum if another game has the same name), and
../mite_triage/index.html shows them.
"""

import argparse
import fnmatch
import itertools
import json
import os
import struct
import subprocess
import sys
import tempfile
import webbrowser
import zlib
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from urllib.parse import quote

import yaml
from lib import nes20_db
from lib.paths import REPO, ROMS, RUN, build as build_folder
from lib.test_plan import DEFAULT_INPUT, GAMES, checksum, load_games as load

TRIAGE = REPO.parent / "mite_triage"
PICS = TRIAGE / "pics"
PAGE = TRIAGE / "index.html"
FRAMES = 600
PIC_FRAMES = 30  # between a picture's frames: half a second
EXCLUDED = {"nes_test_roms"}
FIELDS = ["file", "checksum", "mapper", "timing", "status", "comment", "input"]


class Quoted(str):
    pass


yaml.SafeDumper.add_representer(Quoted, lambda dumper, text: dumper.represent_scalar("tag:yaml.org,2002:str", text, style='"'))


# An entry per game, sorted by file name, with a blank line between them, and the text quoted alike
# (a checksum of digits only must be)
def save(games):
    def dump(row):
        row = {f: row[f] for f in FIELDS if f in row} | row
        row = {key: Quoted(value) if isinstance(value, str) else value for key, value in row.items()}
        return yaml.safe_dump([row], sort_keys=False, allow_unicode=True, width=float("inf"))

    GAMES.parent.mkdir(parents=True, exist_ok=True)
    temp = GAMES.with_suffix(".tmp")
    temp.write_text("\n".join(dump(row) for row in sorted(games.values(), key=lambda row: row["file"])))
    temp.replace(GAMES)
    write_page(games)


# Each game's picture, named after its file, with the checksum if another game has the same name
def pics(games):
    names = Counter(row["file"] for row in games.values())
    return {c: PICS / f"{Path(row['file']).stem}{f' ({c})' if names[row['file']] > 1 else ''}.png" for c, row in games.items()}


# The page that shows the games, from scripts/triage.html with their data
def write_page(games):
    paths = pics(games)
    data = [
        {
            "title": Path(row["file"]).stem,
            "mapper": row.get("mapper"),
            "timing": row.get("timing"),
            "status": row.get("status", "unchecked"),
            "comment": row.get("comment", ""),
            "pic": f"pics/{quote(paths[c].name)}" if paths[c].exists() else None,
        }
        for c, row in sorted(games.items(), key=lambda item: item[1]["file"])
    ]
    page = (REPO / "scripts/triage.html").read_text().replace("/*GAMES*/[]", json.dumps(data).replace("</", "<\\/"))
    TRIAGE.mkdir(exist_ok=True)
    PAGE.write_text(page)


# The PPMs that mite_headless captures, as an animated PNG that shows each as long as it took. Viewers
# without animation show the first.
def write_png(path, ppms):
    width, height = 256, 240

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    def compressed(ppm):
        pixels = ppm[-width * height * 3:]
        return zlib.compress(b"".join(b"\0" + pixels[y * width * 3:(y + 1) * width * 3] for y in range(height)), 9)

    sequence = itertools.count()
    header = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)  # 8-bit RGB
    png = [b"\x89PNG\r\n\x1a\n", chunk(b"IHDR", header), chunk(b"acTL", struct.pack(">II", len(ppms), 0))]  # looped
    for i, ppm in enumerate(ppms):
        png.append(chunk(b"fcTL", struct.pack(">IIIIIHHBB", next(sequence), width, height, 0, 0, PIC_FRAMES, 60, 0, 0)))
        png.append(chunk(b"IDAT", compressed(ppm)) if i == 0 else chunk(b"fdAT", struct.pack(">I", next(sequence)) + compressed(ppm)))
    png.append(chunk(b"IEND", b""))
    path.write_bytes(b"".join(png))


# The game's entry, added if new
def entry(games, path):
    c = checksum(path)
    return games.setdefault(c, {"file": Path(path).name, "checksum": c})


# Plays the game, sets its status, and saves a frame every PIC_FRAMES as its picture (those it
# reached: none if it didn't run)
def check(runner, path, row, pic, temp):
    captures = {frame: Path(temp) / f"{row['checksum']}_{frame}.ppm" for frame in range(PIC_FRAMES - 1, FRAMES, PIC_FRAMES)}
    result = subprocess.run(
        [runner, path, "--frames", str(FRAMES), "--fail-blank", "60", "--input", row.get("input", DEFAULT_INPUT)]
        + [arg for frame, capture in captures.items() for arg in ("--capture", str(frame), capture)],
        cwd=RUN, capture_output=True, text=True, errors="replace", check=False,
    )
    # a missing FDS BIOS is a setup fault, not a game fault
    if result.returncode == 3 or "FDS BIOS NOT FOUND" in result.stderr:
        raise SystemExit(f"{path}: {result.stderr}")
    ppms = []
    for capture in captures.values():
        if capture.exists():
            ppms.append(capture.read_bytes())
            capture.unlink()
    if ppms:
        write_png(pic, ppms)
    else:
        pic.unlink(missing_ok=True)
    if result.returncode == 4:
        row["status"] = "unsupported"
    elif result.returncode in (0, 2):
        row["status"] = "ok"
    elif row.get("status") != "waived":
        row["status"] = "fail"  # a blank screen or a crash


def check_dir(root, recheck):
    # the results are kept, so they must come from the current code
    build = build_folder("release")
    dry_run = subprocess.run(["ninja", "-C", build, "-n", "mite_headless"], capture_output=True, text=True, check=False)
    if "no work to do" not in dry_run.stdout:
        raise SystemExit(f"{build} is missing or out of date: run scripts/build.sh release")
    games = load()
    root = root.resolve()
    # each game once, from the file with its known name, or else the first found
    paths = {}
    for path in sorted(root.rglob("*")):
        if path.suffix.lower() in (".nes", ".fds") and EXCLUDED.isdisjoint(path.relative_to(root).parts[:-1]):
            row = entry(games, path)
            if row["checksum"] not in paths or path.name == row["file"]:
                paths[row["checksum"]] = path
    rows = [
        games[c] for c in paths
        if games[c].get("status", "unchecked") == "unchecked" or (recheck is not None and fnmatch.fnmatch(games[c]["file"], recheck))
    ]
    load_rom = nes20_db.loader(nes20_db.read())
    for c, path in paths.items():
        if path.suffix.lower() == ".fds":
            games[c]["mapper"], games[c]["timing"] = 20, "ntsc"  # no header: the Famicom's disk drive
        else:
            header = load_rom(path.read_bytes())
            games[c]["mapper"], games[c]["timing"] = nes20_db.ines_mapper(header), nes20_db.ines_timing(header)
    print(f"Checking {len(rows)} of {len(paths)} games", flush=True)
    runner = build / "mite_headless"
    pic_paths = pics(games)
    PICS.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as temp, ThreadPoolExecutor(os.cpu_count()) as pool:
        list(pool.map(lambda row: check(runner, paths[row["checksum"]], row, pic_paths[row["checksum"]], temp), rows))
    # those under a name that a new game came to share
    for pic in set(PICS.glob("*.png")) - set(pic_paths.values()):
        pic.unlink()
    for row in rows:
        if row["status"] == "fail":
            print(f"fail  {row['file']}")
    save(games)
    failing = sum(row.get("status") == "fail" for row in games.values())
    print(f"{failing} of {len(games)} games in {GAMES.name} fail, not waived (triage.py failing lists them).")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest="command", required=True)
    check = commands.add_parser("check", help="check the games under a folder")
    check.add_argument("dir", nargs="?", type=Path, default=ROMS, help="the folder (default: ../roms/)")
    recheck = check.add_mutually_exclusive_group()
    recheck.add_argument("--all", action="store_true", help="check again the games already checked")
    recheck.add_argument("--match", metavar="PATTERN", help="check again those whose file name matches, e.g. '*Mario*'")
    commands.add_parser("failing", help="print the games that fail, not waived, with their mapper")
    commands.add_parser("browse", help="open a page that shows the games' pictures, with filters")
    game_input = commands.add_parser("input", help="print a game's input")
    game_input.add_argument("rom")
    game_input.add_argument("--set", action="store_true", help="set it from the standard input instead")
    args = parser.parse_args()
    if args.command == "check":
        check_dir(args.dir, "*" if args.all else args.match)
    elif args.command == "failing":
        for row in sorted(load().values(), key=lambda row: row["file"]):
            if row.get("status") == "fail":
                print(f"{row['mapper']:>3}  {row['file']}" + (f"  # {row['comment']}" if "comment" in row else ""))
    elif args.command == "browse":
        write_page(load())
        webbrowser.open(PAGE.as_uri())
    elif args.set:
        games = load()
        row = entry(games, args.rom)
        row["input"] = sys.stdin.read().strip()
        row["status"] = "unchecked"
        save(games)
    else:
        print(load().get(checksum(args.rom), {}).get("input", DEFAULT_INPUT))


if __name__ == "__main__":
    main()
