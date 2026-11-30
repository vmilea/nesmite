#pragma once

#include <base/result.hpp>
#include <base/span.hpp>
#include <base/units.hpp>
#include <emu/common.hpp>
#include <emu/nametable_layout.hpp>

namespace mite {

inline constexpr u32 INES_HEADER_SIZE = 16;

// A Famicom Disk System game runs as an iNES image of mapper 20 whose PRG ROM holds the disk's sides,
// in the .fds file's order, each FDS_SIDE_SIZE bytes padded to FDS_SIDE_STRIDE. The BIOS comes apart,
// from frontend_get_fds_bios().
inline constexpr u16 FDS_MAPPER_ID = 20;
inline constexpr u32 FDS_SIDE_SIZE = 65500;
inline constexpr u32 FDS_SIDE_STRIDE = 64_KiB;
inline constexpr u32 FDS_BIOS_SIZE = 8_KiB;
// Games save by rewriting the disk. The pieces they change are copied to the chip RAM, which the
// battery keeps (see Mapper20).
inline constexpr u32 FDS_PIECE_SIZE = 256;
inline constexpr u32 FDS_PIECE_COPIES = 19;
inline constexpr u16 FDS_DISK_CHANGES_SIZE = FDS_PIECE_COPIES * (FDS_PIECE_SIZE + 2); // the copies, then a 2-byte tag each

// How many bytes the INES_HEADER_SIZE bytes of a header say follow it (trainer, PRG and CHR ROM, but
// not NES 2.0's misc ROMs), or why it can't tell
Result<u32> ines_data_size(const byte* header);

// What the emulator derives from a ROM's iNES header: carts with the same config share save states.
struct CartConfig
{
    u16 mapper_id;
    u8 submapper;
    NametableLayout default_nametable_layout;
    bool has_trainer; // 512 bytes between the header and PRG ROM
    bool dendy; // made for a Dendy, whose frames are longer after the picture
    bool family_keyboard; // the Family BASIC keyboard is plugged in (NES 2.0's default expansion device)
    u32 prg_rom_size; // Size of PRG ROM
    u32 prg_ram_size; // Size of PRG RAM
    u32 prg_nvram_size; // Of the PRG RAM, kept by the battery (see emu_battery_ram())
    u32 chr_rom_size; // Size of CHR ROM
    u32 chr_ram_size; // Size of CHR RAM
    u8 prg_rom_bank_count;
    u8 prg_ram_bank_count;
    u16 chr_rom_bank_count;
    u8 chr_ram_bank_count;
    u8 prg_rom_bits; // Number of bits per PRG ROM bank
    u8 chr_bits; // Number of bits per CHR ROM / RAM bank
    u16 prg_ram_bits_mask;
    u16 chip_ram_size; // Of the RAM inside a mapper chip: in the Namco 163, or a Bandai cart's serial EEPROM
    u16 chip_nvram_size; // Of the chip RAM, from its start, kept by the battery
    u8 disk_side_count; // FDS: the PRG ROM size in the header, while prg_rom_size is the BIOS size

    // From the INES_HEADER_SIZE bytes of a header, or why the emulator can't run the cart
    Result<void> parse(const byte* header);

    // Like parse(), for an iNES file of file_size bytes that starts with header: also fails if the
    // file is too short for what the header describes
    Result<void> parse_file(const byte* header, u32 file_size);

    bool operator==(const CartConfig&) const = default;
};

struct Cart final : CartConfig
{
    const u8* prg_rom; // Points to the start of PRG ROM (FDS: the BIOS, set once loaded)
    const u8* disk; // FDS: the first side, or nullptr
    const u8* chr_rom; // Points to the start of CHR ROM
    const u8* trainer; // Loaded into PRG RAM at $7000 (mapper hacks), or nullptr

    Result<void> load(Span<const byte> file);
};

} // namespace mite
