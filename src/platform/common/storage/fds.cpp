#include <platform/common/storage/fds.hpp>
#include <base/crc32.hpp>
#include <base/log.hpp>
#include <emu/cart.hpp>
#include <platform/common/storage/io.hpp>
#include <cstdio>
#include <cstring>

namespace mite {

// The BIOS dumps accepted, by CRC-32, the preferred first: Rev 1, and the Twin Famicom's
static constexpr u32 FDS_BIOS_CRCS[] = {0x5E607DCF, 0x4DF24A6C};
static constexpr u32 NO_BIOS = sizeof(FDS_BIOS_CRCS) / sizeof(FDS_BIOS_CRCS[0]);

MITE_COLD FdsSides fds_sides(Span<const byte> data, u32 file_size)
{
    if (16 <= data.size() && memcmp(data.begin(), "FDS\x1A", 4) == 0) {
        // the file's whole sides, as some headers count more (Othello (DV 2)'s says 2, for 1)
        u32 count = (file_size - 16) / FDS_SIDE_SIZE;
        return {16, count <= 255 ? count : 0};
    }
    // without a header: the disk info block's start
    bool disk = 15 <= data.size() && data[0] == byte{0x01} && memcmp(data.begin() + 1, "*NINTENDO-HVC*", 14) == 0;
    u32 count = file_size / FDS_SIDE_SIZE;
    return {0, disk && file_size % FDS_SIDE_SIZE == 0 && count <= 255 ? count : 0};
}

MITE_COLD void fds_ines_header(byte* out, u32 side_count)
{
    MITE_ASSERT(1 <= side_count && side_count <= 255);
    u32 prg_units = side_count * (FDS_SIDE_STRIDE / 16_KiB);
    memset(out, 0, INES_HEADER_SIZE);
    memcpy(out, "NES\x1A", 4);
    out[4] = (byte)prg_units; // PRG ROM, in 16 KiB units
    out[6] = (byte)((FDS_MAPPER_ID & 0x0F) << 4 | 0x01); // vertical mirroring
    out[7] = (byte)((FDS_MAPPER_ID & 0xF0) | 0x08); // NES 2.0
    out[9] = (byte)(prg_units >> 8);
    out[10] = (byte)0x09; // 32 KiB of PRG RAM
    out[11] = (byte)0x07; // 8 KiB of CHR RAM
}

MITE_COLD static u32 bios_rank(Span<const byte> data, u32 size)
{
    if (size != FDS_BIOS_SIZE) {
        return NO_BIOS;
    }
    u32 crc = crc32(data.begin(), FDS_BIOS_SIZE);
    u32 rank = 0;
    while (rank < NO_BIOS && FDS_BIOS_CRCS[rank] != crc) {
        rank++;
    }
    return rank;
}

MITE_COLD bool fds_bios_known(Span<const byte> data)
{
    return bios_rank(data, (u32)data.size()) != NO_BIOS;
}

MITE_COLD bool load_fds_bios(const char* rom_path, const char* fallback_path, Span<byte> out, Span<byte> scratch)
{
    MITE_ASSERT(out.size() == FDS_BIOS_SIZE && FDS_BIOS_SCRATCH_SIZE <= scratch.size());

    u32 size = 0;
    IOResult read = read_file(FDS_BIOS_PATH, out, size);
    if (read == IO_OK && bios_rank(out, size) != NO_BIOS) {
        return true;
    }
    if (read == IO_OK) {
        MITE_LOGW("%s isn't a known FDS BIOS", FDS_BIOS_PATH);
    }

    // a dump of a known BIOS in the game's folder, whatever its name, among the 8 KiB .bin and .rom files
    Span<byte> candidate = scratch.sub(0, FDS_BIOS_SIZE);
    auto folder = reinterpret_cast<char*>(scratch.begin()) + FDS_BIOS_SIZE;
    auto path = folder + FDS_BIOS_PATH_SIZE;
    const char* slash = strrchr(rom_path, '/');
    u32 folder_length = slash == nullptr ? 0 : (slash == rom_path ? 1 : (u32)(slash - rom_path));
    if (FDS_BIOS_PATH_SIZE <= folder_length) {
        return false;
    }
    memcpy(folder, rom_path, folder_length);
    folder[folder_length] = '\0';

    const char* separator = folder_length == 0 || folder[folder_length - 1] == '/' ? "" : "/";
    u32 best = NO_BIOS;
    list_folder(folder, [&](const FolderEntry& entry) {
        size_t length = strlen(entry.name);
        auto has_extension = [&](const char* extension) {
            for (u32 i = 0; i < 4; i++) {
                char c = entry.name[length - 4 + i];
                if ((c | 0x20) != extension[i]) { // any case
                    return false;
                }
            }
            return true;
        };
        if (entry.folder || entry.size != FDS_BIOS_SIZE || length < 4 || !(has_extension(".bin") || has_extension(".rom"))) {
            return;
        }
        int path_length = snprintf(path, FDS_BIOS_PATH_SIZE, "%s%s%s", folder, separator, entry.name);
        if (path_length < 0 || FDS_BIOS_PATH_SIZE <= (u32)path_length) {
            return;
        }
        u32 size = 0;
        if (read_file(path, candidate, size) == IO_OK) {
            if (u32 rank = bios_rank(candidate, size); rank < best) {
                best = rank;
                memcpy(out.begin(), candidate.begin(), FDS_BIOS_SIZE);
            }
        }
    });
    const char* source = rom_path;
    if (best == NO_BIOS) {
        source = fallback_path;
        u32 size = 0;
        if (source == nullptr || read_file(source, out, size) != IO_OK || bios_rank(out, size) == NO_BIOS) {
            return false;
        }
    }
    if (write_file(FDS_BIOS_PATH, out) == IO_OK) {
        MITE_LOGI("Imported the FDS BIOS %s %s to %s", source == rom_path ? "next to" : "at", source, FDS_BIOS_PATH);
    }
    return true;
}

} // namespace mite
