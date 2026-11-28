#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/flash_mapper.hpp>

namespace mite {

// UNROM 512
//
// With a battery, games save to their flash chip, of which one piece can change (see FlashMapper).
//
// Limitations:
// * no bus conflicts, which only matter to a game writing a value that differs from the ROM's
// * four-screen RAM is separate from the CHR RAM, not its last 8 KiB
class Mapper30 final : public FlashMapper
{
public:
    static constexpr MapperFamily FAMILY = MAPPER_FAMILY_LATCH;

    Mapper30()
    {
        // the rest of the range is for the flash or the LEDs, on all but the board with bus conflicts
        registers_start_ = (cart.submapper == 0 && !has_flash()) || cart.submapper == 2 ? 0x8000 : 0xC000;

        NametableLayout layout = cart.default_nametable_layout;
        if (cart.submapper == 3) {
            nametable_layouts_[0] = NAMETABLE_LAYOUT_H_MIRRORING;
            nametable_layouts_[1] = NAMETABLE_LAYOUT_V_MIRRORING;
        } else if (layout == NAMETABLE_LAYOUT_BANK0) {
            nametable_layouts_[0] = NAMETABLE_LAYOUT_BANK0;
            nametable_layouts_[1] = NAMETABLE_LAYOUT_BANK1;
        } else {
            nametable_layouts_[0] = nametable_layouts_[1] = layout;
        }
    }

private:
    void mem_write(u16 addr, u8 val) override
    {
        if (addr >= registers_start_) {
            set_prg_bank_index(0, val & 0x1F);
            set_chr_bank_index(0, (val >> 5) & 0x03);
            emu_set_nametable_layout(nametable_layouts_[val >> 7]);
            if (has_flash()) {
                show_flash_copies();
            }
        } else if (has_flash()) {
            flash_write(addr, val);
        }
    }

    u16 registers_start_;
    NametableLayout nametable_layouts_[2];
};

} // namespace mite
