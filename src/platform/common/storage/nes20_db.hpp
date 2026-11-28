#pragma once

#include <base/common.hpp>
#include <base/data_buffer.hpp>
#include <base/span.hpp>
#include <emu/cart.hpp>
#include <optional>

namespace mite {

// Made by scripts/make_nes20_db.py, read where it lies (on the board, in flash): the NES 2.0 headers
// that replace those of the ROM files it lists, by the CRC-32 of the ROM after its header, whose top
// NES20_DB_BUCKET_BITS bits pick its bucket. Headers are held in three tables of distinct parts, as
// these repeat far more than their combinations do. A Nes20DbHeader, then:
// - a record per ROM ordered by CRC (u32): the CRC's other bits above the number of its header,
// - the distinct headers (u32): the numbers of its board, sizes and extras, from the top bit down,
// - where each bucket starts in the records, then the record count (u16 each),
// - the boards (iNES header bytes 6-8 each), sizes (4, 5 and 9-11) and extras (12-15).
inline constexpr u32 NES20_DB_MAGIC = 0x42444D4E; // "NMDB"
inline constexpr u32 NES20_DB_FORMAT = 1;
inline constexpr u32 NES20_DB_BUCKET_BITS = 12; // also those of a record's header number
inline constexpr u32 NES20_DB_BUCKETS = 1u << NES20_DB_BUCKET_BITS;
inline constexpr u32 NES20_DB_BOARD_BITS = 12;
inline constexpr u32 NES20_DB_SIZES_BITS = 11;
inline constexpr u32 NES20_DB_EXTRAS_BITS = 9;
inline constexpr u32 NES20_DB_BOARD_SIZE = 3;
inline constexpr u32 NES20_DB_SIZES_SIZE = 5;
inline constexpr u32 NES20_DB_EXTRAS_SIZE = 4;

struct Nes20DbHeader final
{
    u32 magic;
    u32 check; // CRC-32 of the rest of the DB
    u32 format;
    u32 count; // of records
    u32 header_count; // their distinct headers
    u32 board_count;
    u32 sizes_count;
    u32 extras_count;

    const u32* records() const
    {
        return reinterpret_cast<const u32*>(this + 1);
    }
    const u32* headers() const
    {
        return records() + count;
    }
    const u16* buckets() const
    {
        return reinterpret_cast<const u16*>(headers() + header_count);
    }
    const byte* boards() const
    {
        return reinterpret_cast<const byte*>(buckets() + NES20_DB_BUCKETS + 1);
    }
    const byte* sizes() const
    {
        return boards() + board_count * NES20_DB_BOARD_SIZE;
    }
    const byte* extras() const
    {
        return sizes() + sizes_count * NES20_DB_SIZES_SIZE;
    }

    // Whether it starts an intact DB of this format, within size bytes
    bool valid(u32 size) const;
};

// The CRC-32s that the DB matches a ROM file by, of what follows its iNES header: all of it, and the
// part that the header's sizes cover, without the bytes some files have appended
struct RomCrcs final
{
    u32 whole = 0;
    u32 sized = 0;
    u32 sized_size = 0; // 0 if the part isn't less than all
    u32 added = 0; // so far

    // For a file of file_size bytes (INES_HEADER_SIZE or more) that starts with ines_header
    RomCrcs(const byte* ines_header, u32 file_size);

    // Adds the next bytes after the header, up to the file's end
    void add(Span<const byte> data);
};

// A ROM file as the DB lists it
struct Nes20Match final
{
    byte ines_header[INES_HEADER_SIZE];
    u32 size; // of the file to keep, header included: without the bytes appended, if any
    u32 crc; // of what's kept after the header
};

// Looks a ROM file up in a valid DB, once all its CRCs are added
std::optional<Nes20Match> nes20_db_find(const Nes20DbHeader& db, const RomCrcs& crcs);

// On the PC, where the DB is a file in the current folder (pc/storage/nes20_db.cpp)

// Reads the DB. Returns whether it's there and valid, or else logs why not.
bool load_nes20_db(DataBuffer& out_db);

// Replaces a ROM file's header, and drops the bytes appended, if the DB lists it (db may be empty)
void apply_nes20_db(const DataBuffer& db, DataBuffer& rom);

} // namespace mite
