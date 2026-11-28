#!/usr/bin/env python3
"""Writes the patched copies of nes_test_roms that the test scripts run, beside their originals in
../roms/nes_test_roms/ (see docs/testing.md).

  scripts/patch_test_roms.py

instr_timing_stable.nes skips the unstable opcodes, whose timing instr_timing measures by running
them: the emulator aborts on them. The MMC3 tests for the older MMC3 revision and the MMC6 get a NES
2.0 header with their submapper, 4 and 1.
"""

import argparse
import zlib

from lib.paths import TEST_ROMS

UNSTABLE_OPCODES = (0x8B, 0x93, 0x9B, 0x9C, 0x9E, 0x9F, 0xAB)
OPCODE_TABLE = 0x2522  # in instr_timing.nes: an entry per opcode, 0xFF to skip it


def skip_unstable(rom):
    for opcode in UNSTABLE_OPCODES:
        rom[OPCODE_TABLE + opcode] = 0xFF


def submapper(number, chr_ram=0):
    def patch(rom):
        rom[7] |= 0x08  # NES 2.0
        rom[8] = number << 4
        rom[10] = 7  # 8 KiB of PRG RAM
        rom[11] = chr_ram  # 7: 8 KiB of CHR RAM
    return patch


# original, its CRC-32, copy, patch
PATCHES = [
    ("instr_timing/instr_timing.nes", 0x81DD9A27, "instr_timing/instr_timing_stable.nes", skip_unstable),
    ("mmc3_test_2/rom_singles/6-MMC3_alt.nes", 0x59322B74, "mmc3_test_2/rom_singles/6-MMC3_alt_submapper4.nes", submapper(4)),
    ("mmc3_irq_tests/5.MMC3_rev_A.nes", 0x1D814D25, "mmc3_irq_tests/5.MMC3_rev_A_submapper4.nes", submapper(4, chr_ram=7)),
    ("mmc3_test/6-MMC6.nes", 0x9F1A68ED, "mmc3_test/6-MMC6_submapper1.nes", submapper(1)),
]


def main():
    argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter).parse_args()
    for original, crc, copy, patch in PATCHES:
        rom = bytearray((TEST_ROMS / original).read_bytes())
        if zlib.crc32(rom) != crc:
            raise SystemExit(f"{original} isn't the expected version (CRC-32 {zlib.crc32(rom):08X})")
        patch(rom)
        (TEST_ROMS / copy).write_bytes(rom)
        print(f"Wrote {copy}")


if __name__ == "__main__":
    main()
