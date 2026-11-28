#include <emu/cart.hpp>
#include <base/math.hpp>
#include <base/min_max.hpp>
#include <base/result.hpp>
#include <base/units.hpp>
#include <emu/common.hpp>
#include <emu/mapper/mapper.hpp>
#include <emu/mapper/vrc7_fm.hpp>
#include <emu/memory.hpp>

namespace mite {

static constexpr u8 CONSOLE_TYPE_DEFAULT = 0;
static constexpr u8 CONSOLE_TYPE_EXTENDED = 3;
static constexpr u8 TIMING_PAL = 1;
static constexpr u8 TIMING_DENDY = 3;

template <u32 ChunkSize>
static Result<u32> decode_nes20_rom_size(u8 hi, u8 lo)
{
    if ((hi & 0x0F) == 0x0F) {
        u8 exponent = lo >> 2;
        if (exponent > 29) {
            return err("INVALID ROM SIZE");
        }
        u32 multiplier = (lo & 0x03) * 2 + 1;
        return multiplier * (1u << exponent);
    }
    return pack_u16(lo, hi & 0x0F) * ChunkSize;
}

static Result<u32> decode_nes20_ram_size(u8 value)
{
    if (15 <= value) {
        return err("INVALID RAM SIZE");
    }

    return value == 0 ? 0 : 64u << value;
}

static bool has_ines_magic(const u8* h)
{
    return h[0] == 'N' && h[1] == 'E' && h[2] == 'S' && h[3] == 0x1A;
}

static bool has_nes20_header(const u8* h)
{
    return (h[7] & 0x0C) == 0x08;
}

static Result<void> decode_rom_sizes(const u8* h, u32& prg_rom_size, u32& chr_rom_size)
{
    if (!has_nes20_header(h)) {
        prg_rom_size = h[4] * 16_KiB;
        chr_rom_size = h[5] * 8_KiB;
        return {};
    }
    auto prg_rom = decode_nes20_rom_size<16_KiB>(h[9] & 0x0F, h[4]);
    if (!prg_rom) {
        return err(prg_rom);
    }
    auto chr_rom = decode_nes20_rom_size<8_KiB>(h[9] >> 4, h[5]);
    if (!chr_rom) {
        return err(chr_rom);
    }
    prg_rom_size = prg_rom.value();
    chr_rom_size = chr_rom.value();
    return {};
}

MITE_COLD Result<u32> ines_data_size(const byte* bytes)
{
    auto header = reinterpret_cast<const u8*>(bytes);
    if (!has_ines_magic(header)) {
        return err("NOT AN INES FILE");
    }
    u32 prg_rom_size, chr_rom_size;
    if (auto sizes = decode_rom_sizes(header, prg_rom_size, chr_rom_size); !sizes) {
        return err(sizes);
    }
    return ((header[6] & 0x04) ? 512 : 0) + prg_rom_size + chr_rom_size;
}

MITE_COLD Result<void> CartConfig::parse(const byte* header)
{
    auto h = reinterpret_cast<const u8*>(header);

    if (!has_ines_magic(h)) {
        return err("NOT AN INES FILE");
    }
    bool nes20 = has_nes20_header(h);

    u8 console_type = h[7] & 0x03;
    if (nes20 && console_type == CONSOLE_TYPE_EXTENDED) {
        console_type = h[13];
    }
    if (console_type != CONSOLE_TYPE_DEFAULT) {
        return err("UNSUPPORTED CONSOLE TYPE");
    }
    u8 timing = nes20 ? h[12] & 0x03 : 0;
    if (timing == TIMING_PAL) {
        return err("PAL GAMES NOT SUPPORTED");
    }
    dendy = timing == TIMING_DENDY;

    mapper_id = (h[7] & 0xF0) | (h[6] >> 4);
    if (nes20) {
        mapper_id |= (h[8] & 0x0F) << 8;
        submapper = h[8] >> 4;
    } else {
        submapper = 0;
    }

    if (mapper_id == 77 || ((mapper_id == 4 || mapper_id == 111 || mapper_id == 206) && (h[6] & 0x08))) {
        default_nametable_layout = NAMETABLE_LAYOUT_FOUR_SCREEN;
    } else if ((h[6] & 0x01) || mapper_id == 41 || mapper_id == 228) { // 41 and 228 power up that way
        default_nametable_layout = NAMETABLE_LAYOUT_V_MIRRORING;
    } else {
        default_nametable_layout = NAMETABLE_LAYOUT_H_MIRRORING;
    }
    if (mapper_id == 32 && submapper == 1) {
        default_nametable_layout = NAMETABLE_LAYOUT_BANK0; // Major League: one-screen, hard-wired
    }
    if (mapper_id == 156) {
        default_nametable_layout = NAMETABLE_LAYOUT_BANK0; // until the game picks one
    }
    if (mapper_id == 30 && (h[6] & 0x08)) {
        default_nametable_layout = (h[6] & 0x01) ? NAMETABLE_LAYOUT_FOUR_SCREEN : NAMETABLE_LAYOUT_BANK0;
    }
    if (mapper_id == 30 && submapper == 0 && (h[6] & 0x02)) {
        submapper = 1; // the flashable board, without bus conflicts
    }
    has_trainer = (h[6] & 0x04) != 0;
    family_keyboard = nes20 && (h[15] & 0x3F) == 0x23;

    if (auto sizes = decode_rom_sizes(h, prg_rom_size, chr_rom_size); !sizes) {
        return sizes;
    }
    if (nes20) {
        auto prg_ram = decode_nes20_ram_size(h[10] & 0x0F);
        if (!prg_ram) {
            return err(prg_ram);
        }
        auto non_volatile_prg_ram = decode_nes20_ram_size(h[10] >> 4);
        if (!non_volatile_prg_ram) {
            return err(non_volatile_prg_ram);
        }
        prg_ram_size = prg_ram.value() + non_volatile_prg_ram.value();
        prg_nvram_size = non_volatile_prg_ram.value();

        auto chr_ram = decode_nes20_ram_size(h[11] & 0x0F);
        if (!chr_ram) {
            return err(chr_ram);
        }
        auto non_volatile_chr_ram = decode_nes20_ram_size(h[11] >> 4);
        if (!non_volatile_chr_ram) {
            return err(non_volatile_chr_ram);
        }
        chr_ram_size = chr_ram.value() + non_volatile_chr_ram.value();
    } else {
        prg_ram_size = 8_KiB;
        prg_nvram_size = (h[6] & 0x02) ? prg_ram_size : 0;
        chr_ram_size = 8_KiB;
    }

    // on carts with sound, it holds the channels' positions: as a save it would change all the time,
    // and they save in PRG RAM
    chip_ram_size = mapper_id == 19 ? 128 : 0;
    chip_nvram_size = mapper_id == 19 && (h[6] & 0x02) && (submapper == 1 || submapper == 2) ? chip_ram_size : 0;
    if (mapper_id == 85 && submapper != 1) {
        chip_ram_size = Vrc7Fm::SAVED_SIZE;
    }

    disk_side_count = 0;
    if (mapper_id == FDS_MAPPER_ID) {
        // the RAM adapter's, whatever the header says
        if (prg_rom_size == 0 || prg_rom_size % FDS_SIDE_STRIDE != 0 || 255 < prg_rom_size / FDS_SIDE_STRIDE || has_trainer) {
            return err("INVALID FDS IMAGE");
        }
        disk_side_count = (u8)(prg_rom_size / FDS_SIDE_STRIDE);
        default_nametable_layout = NAMETABLE_LAYOUT_V_MIRRORING;
        prg_rom_size = FDS_BIOS_SIZE;
        prg_ram_size = 32_KiB;
        prg_nvram_size = 0;
        chr_rom_size = 0;
        chr_ram_size = 8_KiB;
        chip_ram_size = FDS_DISK_CHANGES_SIZE + 64 + 32; // then the sound's wave and modulation tables
        chip_nvram_size = FDS_DISK_CHANGES_SIZE;
    }

    if (prg_rom_size < 8_KiB) {
        return err("UNSUPPORTED PRG ROM SIZE");
    }
    if (1024_KiB < chr_rom_size) {
        return err("CHR ROM TOO LARGE");
    }
    if (32_KiB < prg_ram_size) {
        return err("PRG RAM TOO LARGE");
    }
    if (32_KiB < chr_ram_size) {
        return err("CHR RAM TOO LARGE");
    }
    if (chr_rom_size == 0 && chr_ram_size == 0) {
        return err("NO CHR ROM OR RAM");
    }

    // the flash: a copy of each piece a game can change, in PRG RAM it can't reach, and which ones
    auto add_flash_copies = [&](u8 count) {
        prg_ram_size = prg_nvram_size = count * 8_KiB;
        chip_ram_size = chip_nvram_size = count;
    };

    if (mapper_id == 13 || mapper_id == 111) {
        // patch up CPROM / GTROM metadata
        chr_ram_size = 16_KiB;
        if (mapper_id == 111 && chr_rom_size == 0 && 16_KiB <= prg_rom_size) {
            add_flash_copies(2); // every board has the flash: saves don't depend on the header's battery
        }
    } else if ((mapper_id == 22 || ((mapper_id == 23 || mapper_id == 25) && submapper == 3)) && prg_ram_size == 0) {
        // VRC2: the microwire latch at $6000 reads back what was written (Contra, Ganbare Goemon 2)
        prg_ram_size = 2_KiB;
    } else if (mapper_id == 28 || mapper_id == 30) {
        // the boards' RAM, as iNES headers can't say so
        if (!nes20 && chr_rom_size == 0) {
            chr_ram_size = 32_KiB;
        }
        prg_ram_size = 0;
        prg_nvram_size = 0;
        if (mapper_id == 30 && (h[6] & 0x02) && submapper != 2 && 16_KiB <= prg_rom_size) {
            add_flash_copies(1);
        }
    } else if (mapper_id == 212) {
        prg_ram_size = 0; // the board answers reads there (iNES headers can't say it has no RAM)
    } else if (mapper_id == 16 || mapper_id == 157 || mapper_id == 159) {
        // headers give the serial EEPROM as PRG NVRAM, while reads from $6000-$7FFF get its output
        if (mapper_id == 159) {
            chip_ram_size = 128;
        } else if (mapper_id == 157) {
            // every unit has a 24C02, and the header gives Battle Rush's own X24C01
            chip_ram_size = prg_nvram_size == 128 ? 256 + 128 : 256;
        } else if (submapper == 0 || (submapper == 5 && prg_nvram_size == 256)) {
            chip_ram_size = 256;
        }
        chip_nvram_size = chip_ram_size;
        prg_ram_size = 0;
        prg_nvram_size = 0;
    }
    // the boards' CHR RAM besides the CHR ROM, whatever the header says (mapper 176's says)
    u32 mixed_chr_ram_size = 0;
    switch (mapper_id) {
    case 74:
    case 191:
        mixed_chr_ram_size = 2_KiB;
        break;
    case 192:
        mixed_chr_ram_size = 4_KiB;
        break;
    case 77: // all but the first 2 KiB of the pattern tables
        mixed_chr_ram_size = 6_KiB;
        break;
    case 119: // TQROM
    case 195: // of the board's 32 KiB, the banks reach 8
        mixed_chr_ram_size = 8_KiB;
        break;
    }
    if (mixed_chr_ram_size != 0) {
        chr_ram_size = mixed_chr_ram_size;
    } else if (chr_rom_size != 0 && mapper_id != 176) {
        chr_ram_size = 0; // unused (iNES headers can't say so), so that headers differing only there agree
    }

    const MapperType* type = find_mapper_type(mapper_id);
    if (!type) {
        return err("UNSUPPORTED MAPPER");
    }
    u16 prg_bank_size = (u16)min(prg_rom_size, (u32)(type->prg_bank_kib * 1_KiB));
    if (255 < prg_rom_size / prg_bank_size) {
        return err("UNSUPPORTED PRG ROM SIZE"); // bank numbers are 8 bits
    }
    u16 chr_bank_size = (u16)(type->chr_bank_kib * 1_KiB);

    prg_rom_bank_count = (u8)(prg_rom_size / prg_bank_size);
    prg_ram_bank_count = (u8)(prg_ram_size == 0 ? 0 : (prg_ram_size < 8_KiB ? 1 : (prg_ram_size / 8_KiB)));
    chr_rom_bank_count = (u16)(chr_rom_size / chr_bank_size);
    chr_ram_bank_count = (u8)(chr_ram_size == 0 ? 0 : (chr_ram_size < chr_bank_size ? 1 : (chr_ram_size / chr_bank_size)));
    prg_rom_bits = log2u(prg_bank_size);
    chr_bits = log2u(chr_bank_size);
    prg_ram_bits_mask = (u16)((prg_ram_size == 0 ? 8_KiB : min(prg_ram_size, 8_KiB)) - 1); // no PRG RAM: open bus range
    if ((mapper_id == 16 || mapper_id == 157 || mapper_id == 159) && chip_ram_size != 0) {
        prg_ram_bits_mask = 0; // the EEPROM's output, one byte for the whole range
    }

    if (MEM_POOL_SIZE < mem_pool_size(*this)) {
        return err("NOT ENOUGH MEMORY FOR THIS CART");
    }
    return {};
}

MITE_COLD Result<void> CartConfig::parse_file(const byte* header, u32 file_size)
{
    if (file_size < INES_HEADER_SIZE) {
        return err("NOT AN INES FILE");
    }
    if (auto parsed = parse(header); !parsed) {
        return parsed;
    }
    u32 rom_size = disk_side_count != 0 ? disk_side_count * FDS_SIDE_STRIDE : prg_rom_size + chr_rom_size;
    if (file_size < INES_HEADER_SIZE + (has_trainer ? 512 : 0) + rom_size) {
        return err("TRUNCATED FILE");
    }
    return {};
}

MITE_COLD Result<void> Cart::load(Span<const byte> file)
{
    if (auto parsed = parse_file(file.begin(), (u32)file.size()); !parsed) {
        return parsed;
    }
    auto file_data = reinterpret_cast<const u8*>(file.begin());
    trainer = has_trainer ? (file_data + INES_HEADER_SIZE) : nullptr;
    if (disk_side_count != 0) {
        disk = file_data + INES_HEADER_SIZE;
        prg_rom = nullptr;
        chr_rom = nullptr;
        return {};
    }
    disk = nullptr;
    prg_rom = file_data + INES_HEADER_SIZE + (has_trainer ? 512 : 0);
    chr_rom = chr_rom_size ? (prg_rom + prg_rom_size) : nullptr;
    return {};
}

} // namespace mite
