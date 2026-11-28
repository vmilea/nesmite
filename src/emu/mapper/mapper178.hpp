#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/mapper.hpp>

namespace mite {

// Waixing FS305, Nanjing and others: registers at $4800. The sensors, speech chip and solder pads of
// the other submappers aren't emulated.
class Mapper178 final : public Mapper
{
public:
    static constexpr MapperFamily FAMILY = MAPPER_FAMILY_BANK_REGS;

private:
    MITE_COLD void hard_reset() override
    {
        apply_prg_banks();
    }

    void mem_write_low_range(u16 addr, u8 val) override
    {
        if ((addr >> 11) != (0x4800 >> 11)) {
            Mapper::mem_write_low_range(addr, val);
            return;
        }
        u8 index = addr & 0x03;
        if (index == 3) {
            set_prg_r_bank_index(val);
            return;
        }
        regs_[index] = val;
        if (index == 0) {
            emu_set_nametable_layout((val & 0x01) ? NAMETABLE_LAYOUT_H_MIRRORING : NAMETABLE_LAYOUT_V_MIRRORING);
        }
        apply_prg_banks();
    }

    MITE_NEVER_INLINE void apply_prg_banks() const
    {
        u8 inner = regs_[1] & 0x07;
        u8 bank = (u8)(regs_[2] << 3) | inner;
        switch ((regs_[0] >> 1) & 0x03) {
        case 0: // NROM-256
            set_prg_bank_index(0, bank & ~0x01, bank | 0x01);
            break;
        case 1: // UNROM
            set_prg_bank_index(0, bank, bank | 0x07);
            break;
        case 2: // NROM-128
            set_prg_bank_index(0, bank, bank);
            break;
        default: // UNROM, with a choice of two last banks
            set_prg_bank_index(0, bank, bank | 0x06 | (inner & 0x01));
            break;
        }
    }

    Span<byte> state() override
    {
        return state_bytes(regs_);
    }

    u8 regs_[3] = {}; // mode, inner and outer PRG banks
};

} // namespace mite
