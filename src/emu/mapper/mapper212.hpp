#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/mapper.hpp>

namespace mite {

// Multicarts (BMC Super HiK 300-in-1). Their games' reset vectors lead to code that writes the register, which
// returns to the menu, so reset needs no handling here.
class Mapper212 final : public Mapper
{
private:
    MITE_COLD void hard_reset() override
    {
        mem_write(0x8000, 0x00);

        // The board drives D7 with the inverse of A4 at $6000-$7FFF, and some menus wait for it. Those reads
        // already lead here, while a read hook would slow every game's PRG RAM reads.
        Span<u8> open_bus = mem_open_bus();
        for (u32 i = 0; i < open_bus.size(); i++) {
            if (!(i & 0x10)) {
                open_bus[i] |= 0x80;
            }
        }
    }

    void mem_write(u16 addr, u8 val) override
    {
        u8 bank = addr & 0x07;
        if (addr & 0x4000) { // 32 KiB PRG bank
            set_prg_bank_index(0, bank & 0x06, bank | 0x01);
        } else {
            set_prg_bank_index(0, bank, bank);
        }
        set_chr_bank_index(0, bank);
        emu_set_nametable_layout((addr & 0x08) ? NAMETABLE_LAYOUT_H_MIRRORING : NAMETABLE_LAYOUT_V_MIRRORING);
    }
};

} // namespace mite
