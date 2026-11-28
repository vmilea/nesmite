#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/flash_mapper.hpp>

namespace mite {

// GTROM
//
// Games save to their flash chip, of which two pieces can change (see FlashMapper).
//
// Limitations:
// * the "bonus RAM" at PPU $3000-$3EFF isn't implemented (not used in any game?)
// * reading the register doesn't overwrite it with open bus
class Mapper111 final : public FlashMapper
{
public:
    static constexpr MapperFamily FAMILY = MAPPER_FAMILY_LATCH;

private:
    void mem_write_low_range(u16 addr, u8 val) override
    {
        if ((0x5000 <= addr && addr <= 0x5FFF) || (0x7000 <= addr && addr <= 0x7FFF)) {
            apply_banks(val);
        }
    }

    void mem_write(u16 addr, u8 val) override
    {
        if (has_flash()) {
            flash_write(addr, val);
        }
    }

    void apply_banks(u8 val)
    {
        set_vram_bank_index((val >> 5) & 0x01);
        set_prg_bank_index(0, val & 0x0F);
        set_chr_bank_index(0, (val >> 4) & 0x01);
        if (has_flash()) {
            show_flash_copies();
        }
    }
};

} // namespace mite
