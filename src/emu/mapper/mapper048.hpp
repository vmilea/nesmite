#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/mapper004.hpp>
#include <emu/mapper/mapper033.hpp>

namespace mite {

// Taito TC0690: the TC0190's banks and an MMC3's IRQ counter, whose IRQ comes later
class Mapper48 final : public Mmc3Mapper<MAPPER_FAMILY_MMC3>
{
public:
    Mapper48()
        : Mmc3Mapper(MMC3_BOARD_TC0690)
    {
    }

private:
    void mem_write(u16 addr, u8 val) override
    {
        if (addr < 0xC000) {
            write_taito_bank_register(addr, val);
            return;
        }

        switch (addr & 0xE003) {
        case 0xC000:
            emu_remove_irq_source(IRQ_SOURCE_EXTERNAL); // Flintstones relies on this
            set_irq_latch((u8)((val ^ 0xFF) + (cart.submapper == 1 ? 1 : 0)));
            break;
        case 0xC001:
            emu_remove_irq_source(IRQ_SOURCE_EXTERNAL);
            state_.reload = 1; // on the next clock
            break;
        case 0xC002:
            state_.irq = 1;
            break;
        case 0xC003:
            state_.irq = 0;
            emu_remove_irq_source(IRQ_SOURCE_EXTERNAL); // IRQ acknowledged
            emu_set_mapper_deadline(std::nullopt);
            break;
        case 0xE000:
            emu_set_nametable_layout((val & 0x40) ? NAMETABLE_LAYOUT_H_MIRRORING : NAMETABLE_LAYOUT_V_MIRRORING);
            break;
        }
    }

    void on_deadline() override
    {
        emu_add_irq_source(IRQ_SOURCE_EXTERNAL);
    }
};

} // namespace mite
