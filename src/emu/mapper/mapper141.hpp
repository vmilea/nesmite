#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/sachen_regs_mapper.hpp>

namespace mite {

// Sachen 8259: the variants differ in how many of the CHR banks' low address lines come from the slot
class Mapper141 final : public SachenRegsMapper
{
public:
    explicit Mapper141(u8 chr_shift)
        : chr_shift_(chr_shift)
    {
    }

private:
    void apply_regs() override
    {
        const u8* regs = state_.regs;
        bool simple = regs[7] & 0x01;

        static constexpr NametableLayout LAYOUTS[4] = {NAMETABLE_LAYOUT_V_MIRRORING, NAMETABLE_LAYOUT_H_MIRRORING, 0x54, NAMETABLE_LAYOUT_BANK0};
        emu_set_nametable_layout(simple ? NAMETABLE_LAYOUT_V_MIRRORING : LAYOUTS[(regs[7] >> 1) & 0x03]);

        set_prg_bank_index(0, regs[5]);

        for (u8 slot = 0; slot < 4; slot++) {
            u32 bank = slot; // Q Boy's CHR RAM isn't banked
            if (cart.chr_rom_bank_count != 0) {
                u32 reg = regs[simple ? 0 : slot];
                bank = (((u32)regs[4] << 3 | reg) << chr_shift_) | (slot & ((1u << chr_shift_) - 1));
            }
            set_chr_bank_index(slot, (u16)bank);
        }
    }

    u8 chr_shift_; // constant
};

} // namespace mite
