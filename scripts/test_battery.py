#!/usr/bin/env python3
"""Checks that battery RAM survives a power cycle: a game run on the save its first run wrote has to
end differently, and a save of another size is refused and left alone.

The games are the test plan's battery list (see scripts/lib/test_plan.py): a game per line, its file
name, then the check it serves, and for second_run its frames and input. A build given by its name is
brought up to date first.
"""

import argparse
import sys
import tempfile
from pathlib import Path

from lib import headless, paths, test_plan

FAILED = []


def check(name, passed):
    print(f"{name:58} {'PASS' if passed else 'FAIL'}")
    if not passed:
        FAILED.append(name)


def differ(a, b):
    """Whether two captures exist and differ."""
    return a.exists() and b.exists() and a.stat().st_size and b.stat().st_size and a.read_bytes() != b.read_bytes()


def second_run(runner, game, temp, frames, input):
    """Some games only start once their save exists, or enter a name, which creates it."""
    save = temp / "save"
    save.unlink(missing_ok=True)
    first, second = (headless.state(headless.run(runner, game, "--frames", frames, "--input", input, "--battery", save,
                                                 "--state-hash")[1]) for _ in range(2))
    check(game.name, first and second and first != second)


def unrom512_flash(runner, game, temp, *_):
    """Dungeons & Doomknights: a flash save takes long to reach by playing, so a copy of the game runs its
    own save routine ($C76C) at power-on. The real game then starts with the cursor on Continue."""
    rom = bytearray(game.read_bytes())
    last = len(rom) - 0x4000
    stub = rom.index(bytes(24), last + 0x2000)
    reset = rom[-4:-2]
    rom[stub : stub + 19] = bytes([0x78, 0xD8, 0xA2, 0xFF, 0x9A, 0x20, 0x6C, 0xC7, 0xA9, 0, 0x8D, 0, 0x20, 0x8D, 1, 0x20, 0x4C]) + reset
    rom[-4:-2] = (0xC000 + stub - last).to_bytes(2, "little")
    (temp / "saves.nes").write_bytes(rom)
    headless.run(runner, temp / "saves.nes", "--frames", 60, "--battery", temp / "flash")
    headless.run(runner, game, "--frames", 400, "--capture", 390, temp / "blank.ppm")
    headless.run(runner, game, "--frames", 400, "--battery", temp / "flash", "--capture", 390, temp / "saved.ppm")
    check(f"{game.name} (flash)", differ(temp / "saved.ppm", temp / "blank.ppm"))


def gtrom_flash(runner, game, temp, *_):
    """Anguna, on GTROM, where the main game and Dungeon Rush save to different pieces: a copy runs both
    save routines, Dungeon Rush's first with a best of 5, from free space in their banks. The real game
    then offers Continue on the title menu ("Down, A" reaches Dungeon Rush either way), and shows the
    best."""
    rom = bytearray(game.read_bytes())
    at = lambda bank, addr: 16 + bank * 0x8000 + addr - 0x8000
    stub = bytes([0xA9, 5, 0x8D, 0xF8, 5, 0x20, 0xF1, 0x81, 0xA9, 0xC7, 0x8D, 0, 0x50, 0x20, 0x1A, 0x82, 0xA9, 0, 0x8D, 0, 0x20, 0x4C, 0xF0, 0xFF])
    for bank in (7, 14):
        rom[at(bank, 0x9000) : at(bank, 0x9000) + len(stub)] = stub
    for bank in (0, 14):  # a bank switch takes effect at the next instruction
        rom[at(bank, 0xFFE0) : at(bank, 0xFFE0) + 8] = bytes([0xA9, 0xCE, 0x8D, 0, 0x50, 0x4C, 0, 0x90])
    rom[at(0, 0xFFFC) : at(0, 0xFFFC) + 2] = bytes([0xE0, 0xFF])
    (temp / "saves.nes").write_bytes(rom)
    headless.run(runner, temp / "saves.nes", "--frames", 10, "--battery", temp / "gtrom")
    for kind, battery in ("blank", []), ("saved", ["--battery", temp / "gtrom"]):
        headless.run(runner, game, "--frames", 910, "--input", "450 T10 160 D8 52 A8", *battery,
                     "--capture", 600, temp / f"{kind}_menu.ppm", "--capture", 900, temp / f"{kind}_best.ppm")
    check(f"{game.name} (main)", differ(temp / "saved_menu.ppm", temp / "blank_menu.ppm"))
    check(f"{game.name} (Dungeon Rush)", differ(temp / "saved_best.ppm", temp / "blank_best.ppm"))


def wrong_size(runner, game, temp, *_):
    """Any game with battery RAM."""
    bad = temp / "bad"
    bad.write_bytes(b"short")
    code, _ = headless.run(runner, game, "--frames", 2, "--battery", bad)
    check("A save of another size", code == 3 and bad.read_bytes() == b"short")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    paths.add_build_options(parser, "test", default="release")
    args = parser.parse_args()
    runner = headless.runner(args.build)
    checks = {f.__name__: f for f in (second_run, unrom512_flash, gtrom_flash, wrong_size)}
    with tempfile.TemporaryDirectory() as temp:
        for game, (kind, *fields) in test_plan.entries("battery"):
            if kind in checks:
                checks[kind](runner, game, Path(temp), *fields)
            else:
                print(f"Unknown check for {game.name}: {kind}")
                FAILED.append(game.name)
    sys.exit(1 if FAILED else 0)


if __name__ == "__main__":
    main()
