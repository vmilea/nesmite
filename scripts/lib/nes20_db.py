"""The ROM header DB, assets/nes20.db (its format is in scripts/make_nes20_db.py, which makes it), and the
iNES headers it corrects, read as mite reads them."""

import struct
import zlib

from .common import fail
from .paths import REPO

PATH = REPO / "assets/nes20.db"
INES_HEADER_SIZE = 16

MAGIC = 0x42444D4E  # "NMDB"
FORMAT = 1
HEADER = struct.Struct("<8I")  # magic check format count header_count board_count sizes_count extras_count
BUCKET_BITS = 12  # also those of a record's header number, below the CRC's other bits
BOARD_BITS, SIZES_BITS, EXTRAS_BITS = 12, 11, 9  # of a header's numbers, from the top bit down
BOARD_SIZE = 3  # bytes 6-8 of an iNES header
SIZES_SIZE = 5  # bytes 4, 5 and 9-11
EXTRAS_SIZE = 4  # bytes 12-15


def offsets(db):
    """Where the DB's headers, buckets, boards, sizes and extras start, and where it ends."""
    _, _, _, count, header_count, board_count, sizes_count, extras_count = HEADER.unpack_from(db)
    headers = HEADER.size + count * 4
    buckets = headers + header_count * 4
    boards = buckets + ((1 << BUCKET_BITS) + 1) * 2
    sizes = boards + board_count * BOARD_SIZE
    extras = sizes + sizes_count * SIZES_SIZE
    return headers, buckets, boards, sizes, extras, extras + extras_count * EXTRAS_SIZE


def read(path=PATH):
    """The DB's bytes, or exits if it's unusable."""
    try:
        with open(path, "rb") as f:
            db = f.read()
    except OSError as e:
        fail(f"Couldn't read the DB {path}: {e.strerror}")
    start = db.ljust(HEADER.size, b"\0")
    magic, check, db_format, *_ = HEADER.unpack_from(start)
    if (magic, db_format) != (MAGIC, FORMAT) or len(db) != offsets(start)[-1] or check != zlib.crc32(db[8:]):
        fail(f"{path} is invalid or from another version")
    return db


def ines_data_size(header):
    """How many bytes an iNES header says follow it (trainer, PRG and CHR ROM), or None."""
    nes20 = header[7] & 0x0C == 0x08

    def rom_size(lsb, msb, unit):
        if not nes20:
            return lsb * unit
        if msb == 0xF:
            return (1 << (lsb >> 2)) * ((lsb & 3) * 2 + 1) if lsb >> 2 <= 29 else None
        return (msb << 8 | lsb) * unit

    prg, chr = rom_size(header[4], header[9] & 0x0F, 16384), rom_size(header[5], header[9] >> 4, 8192)
    return None if prg is None or chr is None else (512 if header[6] & 0x04 else 0) + prg + chr


def ines_mapper(header):
    """The mapper an iNES header gives."""
    mapper = header[7] & 0xF0 | header[6] >> 4
    return mapper | (header[8] & 0x0F) << 8 if header[7] & 0x0C == 0x08 else mapper


def ines_timing(header):
    """The CPU and PPU timing an iNES header gives: ntsc, pal, multi (either) or dendy. An iNES 1.0
    header can't give it: ntsc, as mite assumes."""
    return ("ntsc", "pal", "multi", "dendy")[header[12] & 3] if header[7] & 0x0C == 0x08 else "ntsc"


def loader(db):
    """A function giving a ROM as mite loads it: with the header that the DB gives, and without the bytes
    appended, if it lists the ROM."""
    _, _, _, count, header_count, *_ = HEADER.unpack_from(db)
    headers_offset, buckets_offset, boards_offset, sizes_offset, extras_offset, _ = offsets(db)
    buckets = 1 << BUCKET_BITS
    starts = struct.unpack_from(f"<{buckets + 1}H", db, buckets_offset)
    entries = struct.unpack_from(f"<{count}I", db, HEADER.size)
    headers = struct.unpack_from(f"<{header_count}I", db, headers_offset)
    records = {bucket << (32 - BUCKET_BITS) | entries[i] >> BUCKET_BITS: headers[entries[i] & (buckets - 1)]
               for bucket in range(buckets) for i in range(starts[bucket], starts[bucket + 1])}

    def stored(offset, size, number):
        return db[offset + number * size : offset + (number + 1) * size]

    def load(rom):
        body = rom[INES_HEADER_SIZE:]
        sized = ines_data_size(rom)
        for size in [len(body)] + ([sized] if sized is not None and sized < len(body) else []):
            if (numbers := records.get(zlib.crc32(body[:size]))) is not None:
                board = stored(boards_offset, BOARD_SIZE, numbers >> (SIZES_BITS + EXTRAS_BITS))
                sizes = stored(sizes_offset, SIZES_SIZE, numbers >> EXTRAS_BITS & ((1 << SIZES_BITS) - 1))
                extras = stored(extras_offset, EXTRAS_SIZE, numbers & ((1 << EXTRAS_BITS) - 1))
                return rom[:4] + sizes[:2] + board + sizes[2:] + extras + body[:size]
        return rom

    return load
