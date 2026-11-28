#pragma once

#include <base/common.hpp>
#include <base/span.hpp>
#include <emu/cart.hpp>

namespace mite {

// Famicom Disk System games: an .fds file runs as an iNES image (FDS_MAPPER_ID, cart.hpp), with the BIOS
// from FDS_BIOS_PATH.

inline constexpr const char* FDS_BIOS_PATH = "mite/bios/disksys.rom";

// Where an .fds file's sides are, from its first bytes
struct FdsSides final
{
    u32 offset; // after the header, if any
    u32 count; // 0 if not an .fds file
};

// For a file of file_size bytes, of which data holds the first (16 or more, if the file has them)
FdsSides fds_sides(Span<const byte> data, u32 file_size);

// The header of the image of a game with that many sides (1-255)
void fds_ines_header(byte* out, u32 side_count);

// Whether data is a BIOS that games run with (FDS_BIOS_SIZE bytes, with a known CRC)
bool fds_bios_known(Span<const byte> data);

// Of the paths load_fds_bios() looks at, and the memory it needs meanwhile
inline constexpr u32 FDS_BIOS_PATH_SIZE = 1024;
inline constexpr u32 FDS_BIOS_SCRATCH_SIZE = FDS_BIOS_SIZE + 2 * FDS_BIOS_PATH_SIZE;

// Reads the BIOS (FDS_BIOS_SIZE bytes) into out. Without a known one at FDS_BIOS_PATH, imports one
// found next to the game at rom_path, else at fallback_path (if not null), using scratch
// (FDS_BIOS_SCRATCH_SIZE bytes or more). Returns whether out holds it.
bool load_fds_bios(const char* rom_path, const char* fallback_path, Span<byte> out, Span<byte> scratch);

} // namespace mite
