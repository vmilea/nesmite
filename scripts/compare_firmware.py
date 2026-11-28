#!/usr/bin/env python3
"""Compares two firmware ELFs: the size of each section, then each symbol whose size or section
changed, appeared or went, by section. A symbol that changed section is listed under its new one,
with the old one in brackets.

Usage: scripts/compare_firmware.py reference.elf new.elf
e.g. scripts/compare_firmware.py "$(scripts/build_reference.sh HEAD pico_composite_pwm)/mite_pico.elf" \\
     ../mite_build_pico_composite_pwm/mite_pico.elf
"""

import argparse
import collections
import subprocess

from lib.paths import TOOLCHAIN

READELF = TOOLCHAIN / "arm-none-eabi-readelf"


def read(elf):
    """Returns ({section: size}, {symbol: (section, size)}) of the allocated sections."""

    def lines(*args):
        return subprocess.run([READELF, "-W", *args, elf], check=True, capture_output=True,
                              text=True).stdout.splitlines()

    sections, names = {}, {}
    for line in lines("-S"):
        if not line.lstrip().startswith("["):
            continue
        fields = line.split("]", 1)[1].split()
        if len(fields) < 7 or fields[0] == "Name":
            continue
        index = int(line.split("[", 1)[1].split("]")[0])
        name, size, flags = fields[0], int(fields[4], 16), fields[6]
        names[index] = name
        if "A" in flags:
            sections[name] = size
    symbols = collections.defaultdict(lambda: [set(), 0])
    for line in lines("-s", "-C"):
        fields = line.split(None, 7)
        if len(fields) < 8 or not fields[0].endswith(":") or fields[3] not in ("FUNC", "OBJECT"):
            continue
        size, section = int(fields[2], 0), names.get(int(fields[6]) if fields[6].isdigit() else -1)
        if section not in sections:
            continue
        # Statics may share a name: summed, under each of their sections
        symbols[fields[7]][0].add(section)
        symbols[fields[7]][1] += size
    return sections, {name: (" ".join(sorted(s)), size) for name, (s, size) in symbols.items()}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("reference")
    parser.add_argument("new")
    args = parser.parse_args()
    old_sections, old_symbols = read(args.reference)
    new_sections, new_symbols = read(args.new)

    print(f'{"section":32} {"reference":>10} {"new":>10} {"change":>8}')
    for name in sorted(old_sections.keys() | new_sections.keys(),
                       key=lambda n: (n not in new_sections, n)):
        old, new = old_sections.get(name), new_sections.get(name)
        if old == new:
            continue
        change = (new or 0) - (old or 0)
        print(f'{name:32} {"-" if old is None else old:>10} {"-" if new is None else new:>10} '
              f'{change:+8}')

    changed = collections.defaultdict(list)
    for name in old_symbols.keys() | new_symbols.keys():
        old, new = old_symbols.get(name), new_symbols.get(name)
        if old == new:
            continue
        section = (new or old)[0]
        note = ""
        if new is None:
            note = " (gone)"
        elif old is None:
            note = " (new)"
        elif old[0] != new[0]:
            note = f" [{old[0]}]"
        change = (new[1] if new else 0) - (old[1] if old else 0)
        changed[section].append((change, name + note))
    for section in sorted(changed):
        print(f"\n{section}: {sum(c for c, _ in changed[section]):+}")
        for change, name in sorted(changed[section], key=lambda e: (-abs(e[0]), e[1])):
            print(f"  {change:+7}  {name}")


main()
