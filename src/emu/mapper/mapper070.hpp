#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/basic_mapper.hpp>

namespace mite {

// Bandai's boards with a 74161 and a 7432. Mapper 152 can also switch between one-screen layouts, while the
// layout of mapper 70 is fixed.
class Mapper70 final : public BasicMapper
{
public:
    static constexpr MapperFamily FAMILY = MAPPER_FAMILY_LATCH;

    explicit Mapper70(bool switches_nametables)
        : switches_nametables_(switches_nametables)
    {
    }

private:
    void mem_write(u16 addr, u8 val) override
    {
        set_prg_bank_index(0, (val >> 4) & 0x07);
        set_chr_bank_index(0, val & 0x0F);
        if (switches_nametables_) {
            emu_set_nametable_layout((val & 0x80) ? NAMETABLE_LAYOUT_BANK1 : NAMETABLE_LAYOUT_BANK0);
        }
    }

    bool switches_nametables_;
};

} // namespace mite
