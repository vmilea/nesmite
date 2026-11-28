#pragma once

#include <emu/common.hpp>
#include <emu/mapper/mapper004.hpp>

namespace mite {

// Kasheng A9711: an MMC3 with copy protection. Writes to $8003 pick an index (which also reaches the
// bank select) that can replace the PRG banks at $A000-$FFFF with the last $8001 value's low six
// bits, reversed. Reads at $5000-$5FFF answer from a table, at the last write's index there. The
// A9713's 256 KiB outer banks, at $5180, aren't emulated, for lack of a game to test them.
//
// board_regs: the protection's index (0 while the MMC3's banks show), its banks at $A000, $C000 and
// $E000, the last $8001 value, and the read index.
class Mapper121 final : public Mmc3Mapper<MAPPER_FAMILY_MMC3_OUTER>
{
public:
    Mapper121()
        : Mmc3Mapper(MMC3_BOARD_121)
    {
    }

private:
    u8 mem_read_low_range(u16 addr) override
    {
        if ((addr & 0xF000) == 0x5000) {
            static constexpr u8 VALUES[4] = {0x83, 0x83, 0x42, 0x00};
            return VALUES[state_.board_regs[5]];
        }
        return Mapper::mem_read_low_range(addr);
    }

    void mem_write_low_range(u16 addr, u8 val) override
    {
        if ((addr & 0xF000) == 0x5000) {
            state_.board_regs[5] = val & 0x03;
        } else {
            Mapper::mem_write_low_range(addr, val);
        }
    }

    void mem_write(u16 addr, u8 val) override
    {
        switch (addr & 0xE003) {
        case 0x8001: {
            Mmc3Mapper::mem_write(addr, val);
            state_.board_regs[4] = val;
            u8 index = state_.board_regs[0];
            if (index == 0x26 || index == 0x28 || index == 0x2A) { // these apply every value at once
                apply_protection(index);
            }
            break;
        }
        case 0x8003:
            Mmc3Mapper::mem_write(0x8000, val);
            apply_protection(val & 0x3F);
            break;
        default:
            Mmc3Mapper::mem_write(addr, val);
        }
    }

    MITE_NEVER_INLINE void apply_protection(u8 index)
    {
        u8* regs = state_.board_regs;
        u8 bank = 0;
        for (u8 bit = 0; bit < 6; bit++) {
            bank |= ((regs[4] >> bit) & 0x01) << (5 - bit);
        }
        switch (index) {
        case 0x20:
        case 0x26:
        case 0x29:
        case 0x2B:
        case 0x3C:
        case 0x3F:
            regs[3] = bank;
            break;
        case 0x2C:
            if (bank != 0) {
                regs[3] = bank;
            }
            break;
        case 0x28:
            regs[2] = bank;
            break;
        case 0x2A:
            regs[1] = bank;
            break;
        case 0x2F: // keeps the banks
            break;
        default: // the MMC3's banks again
            index = 0;
        }
        regs[0] = index;
        apply_prg_banks();
    }
};

} // namespace mite
