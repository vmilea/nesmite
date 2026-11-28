#pragma once

#include <emu/bus.hpp>
#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/sachen_regs_mapper.hpp>

namespace mite {

// Sachen 74LS374N, whose registers can be read back, and mapper 243's differently wired version
class Mapper150 final : public SachenRegsMapper
{
private:
    u8 mem_read_low_range(u16 addr) override
    {
        u8 val = open_bus_read(addr);
        if ((addr & 0xC101) == 0x4101) {
            val = (val & 0xF8) | state_.regs[state_.selected];
        }
        return val;
    }

    void apply_regs() override
    {
        const u8* regs = state_.regs;

        static constexpr NametableLayout LAYOUTS[4] = {0x40, NAMETABLE_LAYOUT_H_MIRRORING, NAMETABLE_LAYOUT_V_MIRRORING, NAMETABLE_LAYOUT_BANK0};
        emu_set_nametable_layout(LAYOUTS[(regs[7] >> 1) & 0x03]);

        set_prg_bank_index(0, regs[5] & 0x03);

        u8 chr_bank;
        if (cart.mapper_id == 150) {
            chr_bank = ((regs[4] & 0x01) << 2) | (regs[6] & 0x03);
        } else {
            chr_bank = (regs[2] & 0x01) | ((regs[4] & 0x01) << 1) | ((regs[6] & 0x03) << 2);
        }
        set_chr_bank_index(0, chr_bank);
    }
};

} // namespace mite
