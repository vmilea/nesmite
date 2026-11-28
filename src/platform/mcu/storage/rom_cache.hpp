#pragma once

#include <base/result.hpp>
#include <base/span.hpp>
#include <emu/cart.hpp>
#include <platform/common/storage/data_files.hpp>
#include <platform/common/storage/io.hpp>
#include <platform/common/storage/nes20_db.hpp>
#include <platform/mcu/storage/flash.hpp>
#include <optional>

namespace mite {

// The ROMs copied to flash, from the SD card or by the host, from rom_cache_start() to the flash's
// end: entries on sector boundaries, each a header page ending with the ROM's iNES header, followed
// by the rest of the ROM. Sectors that no entry covers are free. The cache is a circular log: a new
// ROM goes right after the newest entry, or at the start if it doesn't fit before the end,
// replacing the entries it overlaps, whose headers it erases. A ROM that the DB lists is stored as
// it lists it, with its header and without the bytes appended to its file, and an .fds file as the
// iNES image of its sides (fds.hpp). Entries are found by the ROM as it loads, header included, so
// copies of a file share one, and one whose header a new DB changes is copied again.
inline constexpr u32 ROM_CACHE_MAGIC = 0x43524D4E; // "NMRC"

struct CachedRomHeader final
{
    u32 magic;
    u32 check; // CRC-32 of the rest of the page
    u32 seq; // increases with each entry written
    u32 extent; // offset to the next entry
    // the ROM's identity, from here to the end
    u32 size; // of the ROM, iNES header included
    u32 crc; // CRC-32 of the ROM after its iNES header
    byte zero[PAGE_SIZE - 6 * 4 - INES_HEADER_SIZE];
    byte ines_header[INES_HEADER_SIZE]; // the ROM's start, its rest in the next page
};
static_assert(sizeof(CachedRomHeader) == PAGE_SIZE);

// Whether the entry's ROM matches its CRC
bool cached_rom_intact(const CachedRomHeader& entry);

// The RomId of the entry's ROM, from its CRC, without reading the ROM
RomId cached_rom_id(const CachedRomHeader& entry);

// The newest entry with the ROM's identity, if any
const CachedRomHeader* rom_cache_find(const CachedRomHeader& rom);

// Where a new entry goes, with the header fields that the writer fills in
struct RomCacheSpace final
{
    u32 addr;
    u32 extent;
    u32 seq;
};

// The next space in the log for a ROM of that size, if it fits at all
std::optional<RomCacheSpace> rom_cache_reserve(u32 size);

// An SD card's ROM file in the cache, as the DB lists it, if any, through buffer (two pages and
// more). Takes the file opened from path, and closes it. Reads it for the CRCs that the DB matches it
// by, and the ROM's own, and checks the ROM, so that one the emulator can't run doesn't take flash.
// Then looks the ROM up. If it's missing (or fails its CRC), erases the space reserved, programs the
// ROM after the header page as it reads it again, then the header page if the ROM matched its CRC.
// Returns the entry, its CRC checked, or why it failed. Runs from flash on the RP2040, like FatFs:
// card reads alternate with the writes.
//
// With a PSRAM chip (psram.hpp) large enough, the ROM goes there instead, at its start, as it's
// first read: no second read, and no flash wear. Its header page, written last, leaves the log's
// fields (magic to extent) at 0.
Result<const CachedRomHeader*> rom_cache_add_file(FileReader& file, const char* path, const Nes20DbHeader* db, Span<byte> buffer);

} // namespace mite
