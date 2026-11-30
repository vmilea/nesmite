#include <platform/mcu/storage/rom_cache.hpp>
#include <base/crc32.hpp>
#include <base/log.hpp>
#include <base/math.hpp>
#include <base/min_max.hpp>
#include <platform/common/storage/fds.hpp>
#include <platform/mcu/chip.hpp>
#include <platform/mcu/storage/psram.hpp>
#include <platform/mcu/storage/storage.hpp>
#include <cstddef>
#include <cstring>

namespace mite {

// The valid entry at addr, or nullptr
MITE_COLD static const CachedRomHeader* rom_cache_entry(u32 addr)
{
    auto h = reinterpret_cast<const CachedRomHeader*>(addr);
    u32 checked = offsetof(CachedRomHeader, seq);
    bool valid = h->magic == ROM_CACHE_MAGIC && h->check == crc32(reinterpret_cast<const byte*>(h) + checked, PAGE_SIZE - checked) && h->extent != 0 && h->extent % SECTOR_SIZE == 0 && h->extent <= rom_cache_end() - addr && h->size >= INES_HEADER_SIZE && PAGE_SIZE - INES_HEADER_SIZE + h->size <= h->extent;
    return valid ? h : nullptr;
}

// The first entry from addr on, if any, leaving addr after it
MITE_COLD static const CachedRomHeader* next_entry(u32& addr)
{
    for (; addr < rom_cache_end(); addr += SECTOR_SIZE) {
        if (auto h = rom_cache_entry(addr)) {
            addr += h->extent;
            return h;
        }
    }
    return nullptr;
}

MITE_COLD bool cached_rom_intact(const CachedRomHeader& entry)
{
    return crc32(reinterpret_cast<const byte*>(&entry) + PAGE_SIZE, entry.size - INES_HEADER_SIZE) == entry.crc;
}

MITE_COLD RomId cached_rom_id(const CachedRomHeader& entry)
{
    return {entry.crc};
}

MITE_COLD static bool same_rom(const CachedRomHeader& a, const CachedRomHeader& b)
{
    u32 identity = offsetof(CachedRomHeader, size);
    return memcmp(reinterpret_cast<const byte*>(&a) + identity, reinterpret_cast<const byte*>(&b) + identity, PAGE_SIZE - identity) == 0;
}

MITE_COLD const CachedRomHeader* rom_cache_find(const CachedRomHeader& rom)
{
    const CachedRomHeader* found = nullptr;
    u32 addr = rom_cache_start();
    while (auto h = next_entry(addr)) {
        if (same_rom(*h, rom) && (!found || found->seq < h->seq)) {
            found = h;
        }
    }
    return found;
}

MITE_COLD std::optional<RomCacheSpace> rom_cache_reserve(u32 size)
{
    u32 needed = (u32)align_up(PAGE_SIZE - INES_HEADER_SIZE + size, SECTOR_SIZE);
    if (needed > rom_cache_end() - rom_cache_start()) {
        return std::nullopt;
    }
    const CachedRomHeader* newest = nullptr;
    u32 addr = rom_cache_start();
    while (auto h = next_entry(addr)) {
        if (!newest || newest->seq < h->seq) {
            newest = h;
        }
    }
    u32 start = newest ? (u32)newest + newest->extent : rom_cache_start();
    if (needed > rom_cache_end() - start) {
        start = rom_cache_start();
    }
    return RomCacheSpace{start, needed, newest ? newest->seq + 1 : 1};
}

MITE_COLD Result<const CachedRomHeader*> rom_cache_add_file(FileReader& file, const char* path, const Nes20DbHeader* db, Span<byte> buffer)
{
    u32 start = time_us();
    auto header = reinterpret_cast<CachedRomHeader*>(buffer.begin());
    memset(header, 0, sizeof(*header));
    // the file after its iNES header, in whole pages (the last padded)
    Span<byte> part = buffer.sub(PAGE_SIZE, (buffer.size() - PAGE_SIZE) / PAGE_SIZE * PAGE_SIZE);
    // an FDS image's sides, if the file has any (fds.hpp)
    FdsSides sides = {};
    // Fills out with the next ROM bytes after its iNES header: from the file, or the sides of an
    // FDS image, each padded to FDS_SIDE_STRIDE
    auto read_part = [&](Span<byte> out, u32 offset) {
        if (sides.count == 0) {
            file.read(out);
            return;
        }
        for (u32 done = 0; done < out.size();) {
            u32 at = (offset + done) % FDS_SIDE_STRIDE;
            u32 size = min((u32)out.size() - done, (at < FDS_SIDE_SIZE ? FDS_SIDE_SIZE : FDS_SIDE_STRIDE) - at);
            if (at < FDS_SIDE_SIZE) {
                file.read(out.sub(done, size));
            } else {
                memset(out.begin() + done, 0, size);
            }
            done += size;
        }
    };
    // Reads size bytes after the header, passing each part read to use(part, offset). Returns whether
    // they were read.
    auto read = [&](u32 size, auto&& use) {
        for (u32 done = 0; done < size;) {
            u32 read_size = min(size - done, (u32)part.size());
            read_part(part.sub(0, read_size), done);
            if (file.result() != IO_OK) {
                return false;
            }
            use(part.sub(0, read_size), done);
            done += read_size;
        }
        return true;
    };

    u32 file_size = file.size();
    if (file_size < INES_HEADER_SIZE) {
        file.close();
        return err("NOT AN INES FILE");
    }
    file.read(header->ines_header);
    // Opens the file again, up to the ROM's part after its iNES header
    u32 part_at = INES_HEADER_SIZE;
    auto reopen = [&]() {
        file.close();
        if (file.open(path) == IO_OK && part_at != 0) {
            file.read(part.sub(0, part_at));
        }
        return file.result() == IO_OK;
    };
    header->size = file_size;
    if (file.result() == IO_OK) {
        sides = fds_sides(header->ines_header, file_size);
    }
    if (sides.count != 0) {
        fds_ines_header(header->ines_header, sides.count);
        header->size = INES_HEADER_SIZE + sides.count * FDS_SIDE_STRIDE;
        part_at = sides.offset;
    }
    // with a PSRAM chip it fits in, the ROM goes there as it's read, after its header page
    Span<const byte> ram = psram();
    if (PAGE_SIZE - INES_HEADER_SIZE + header->size > ram.size()) {
        ram = {};
    }
    RomCrcs crcs(header->ines_header, header->size);
    bool read_once = file.result() == IO_OK && (part_at == INES_HEADER_SIZE || reopen()) && read(header->size - INES_HEADER_SIZE, [&](Span<byte> data, u32 offset) {
        crcs.add(data);
        if (!ram.is_empty()) {
            psram_write(PAGE_SIZE + offset, data);
        }
    });
    file.close();
    if (!read_once) {
        return err("COULDN'T READ ROM");
    }
    header->crc = crcs.whole;
    if (auto match = db && sides.count == 0 ? nes20_db_find(*db, crcs) : std::nullopt) { // the DB has no FDS images
        memcpy(header->ines_header, match->ines_header, INES_HEADER_SIZE);
        header->size = match->size;
        header->crc = match->crc;
    }
    if (auto parsed = CartConfig{}.parse_file(header->ines_header, header->size); !parsed) {
        return err(parsed);
    }
    if (!ram.is_empty()) {
        psram_write(0, buffer.sub(0, PAGE_SIZE));
        auto entry = reinterpret_cast<const CachedRomHeader*>(ram.begin());
        if (!cached_rom_intact(*entry)) {
            return err("COULDN'T WRITE PSRAM");
        }
        MITE_LOGI("Copied %s (%u bytes) to PSRAM in %u ms", path, (uint)entry->size, (uint)((time_us() - start) / 1000));
        return entry;
    }
    if (auto found = rom_cache_find(*header)) {
        if (cached_rom_intact(*found)) {
            MITE_LOGI("Found %s in flash at %08X in %u ms", path, (uint)found, (uint)((time_us() - start) / 1000));
            return found;
        }
        MITE_LOGE("ROM at %08X doesn't match its CRC, copying it again", (uint)found);
    }
    auto space = rom_cache_reserve(header->size);
    if (!space) {
        return err("ROM TOO LARGE FOR FLASH");
    }
    header->magic = ROM_CACHE_MAGIC;
    header->seq = space->seq;
    header->extent = space->extent;

    if (!reopen()) {
        return err("COULDN'T READ ROM");
    }
    flash_erase(space->addr, space->extent);
    u32 crc = 0;
    bool copied = read(header->size - INES_HEADER_SIZE, [&](Span<byte> data, u32 offset) {
        crc = crc32(data.begin(), (u32)data.size(), crc);
        u32 programmed = (u32)align_up(data.size(), PAGE_SIZE);
        memset(part.begin() + data.size(), 0xFF, programmed - data.size());
        flash_program(space->addr + PAGE_SIZE + offset, part.sub(0, programmed));
    });
    file.close();
    if (!copied || crc != header->crc) {
        return err("COULDN'T READ ROM"); // the second time
    }
    u32 checked = offsetof(CachedRomHeader, seq);
    header->check = crc32(reinterpret_cast<const byte*>(header) + checked, PAGE_SIZE - checked);
    flash_program(space->addr, buffer.sub(0, PAGE_SIZE));
    const CachedRomHeader* entry = rom_cache_entry(space->addr);
    if (!entry || !cached_rom_intact(*entry)) {
        return err("COULDN'T WRITE FLASH");
    }
    MITE_LOGI("Copied %s (%u bytes) to flash at %08X in %u ms", path, (uint)entry->size, (uint)entry, (uint)((time_us() - start) / 1000));
    return entry;
}

} // namespace mite
