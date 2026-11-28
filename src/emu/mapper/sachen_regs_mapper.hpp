#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/basic_mapper.hpp>

namespace mite {

// Sachen's boards with eight 3-bit registers, one selected at $4100 and written at $4101
class SachenRegsMapper : public BasicMapper
{
public:
    static constexpr MapperFamily FAMILY = MAPPER_FAMILY_SACHEN;

protected:
    virtual void apply_regs() = 0;

    // saved as a whole
    struct State final
    {
        u8 regs[8];
        u8 selected;
    };

    State state_ = {};

private:
    MITE_COLD void hard_reset() override
    {
        state_ = {};
        apply_regs();
    }

    void mem_write_low_range(u16 addr, u8 val) override
    {
        switch (addr & 0xC101) {
        case 0x4100:
            state_.selected = val & 0x07;
            break;
        case 0x4101:
            state_.regs[state_.selected] = val & 0x07;
            apply_regs();
            break;
        default:
            break;
        }
    }

    Span<byte> state() override
    {
        return state_bytes(state_);
    }
};

} // namespace mite
