#pragma once

#include <emu/common.hpp>
#include <emu/mapper/mapper189.hpp>

namespace mite {

// MRCM's boards: an MMC3 with its A0 wired to other address bits, by submapper. Submappers 0 and 3
// switch to mapper 189's banks once $6000-$7FFF is written, though no tested game does.
class Mapper196 final : public Mapper189
{
public:
    Mapper196()
        : Mapper189(MMC3_BOARD_196)
    {
    }

private:
    void mem_write(u16 addr, u8 val) override
    {
        // A1-A3 is NESdev's guess for submapper 0, which fits Super Mali
        static constexpr u8 A0_SOURCES[4] = {0x0E, 0x02, 0x04, 0x02};
        Mmc3Mapper::mem_write((addr & ~0x01) | ((addr & A0_SOURCES[cart.submapper & 0x03]) != 0), val);
    }

    void mem_write_low_range(u16 addr, u8 val) override
    {
        if (0x6000 <= addr && (cart.submapper == 0 || cart.submapper == 3)) {
            state_.board_regs[1] = 1;
            Mapper189::mem_write_low_range(addr, val);
        }
    }
};

} // namespace mite
