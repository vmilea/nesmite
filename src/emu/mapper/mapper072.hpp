#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/mapper.hpp>

namespace mite {

// Jaleco JF-17 (mapper 72) and JF-19 (mapper 92), which differ in the slot of the switchable PRG bank. A bank
// loads when its bit goes from 0 to 1, so the games write each value twice. No voice samples.
class Mapper72 final : public Mapper
{
public:
    static constexpr MapperFamily FAMILY = MAPPER_FAMILY_LATCH;

    explicit Mapper72(u8 prg_slot)
        : prg_slot_(prg_slot)
    {
    }

private:
    MITE_COLD void hard_reset() override
    {
        state_.latches = 0;
        set_prg_bank_index(1, cart.prg_rom_bank_count - 1);
    }

    void mem_write(u16 addr, u8 val) override
    {
        u8 rising = val & ~state_.latches;
        state_.latches = val;
        if (rising & 0x80) {
            set_prg_bank_index(prg_slot_, val & 0x0F);
        }
        if (rising & 0x40) {
            set_chr_bank_index(0, val & 0x0F);
        }
    }

    Span<byte> state() override
    {
        return state_bytes(state_);
    }

    // saved as a whole
    struct State final
    {
        u8 latches;
    };

    State state_ = {};
    u8 prg_slot_;
};

} // namespace mite
