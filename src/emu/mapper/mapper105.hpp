#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/mapper001.hpp>

namespace mite {

// NES-EVENT (Nintendo World Championships 1990): an MMC1 whose first CHR register selects PRG banks
// and runs a timer that ends the competition instead, with its CHR RAM unbanked
class Mapper105 final : public Mapper1
{
private:
    static constexpr u8 TIMER_HOLD = 0x10;
    static constexpr u8 MMC1_CHIP = 0x08;
    // the time limit's DIP switches, as set for the tournament: about 6:15
    static constexpr u32 TIMER_CYCLES = 0x28000000;

    MITE_COLD void hard_reset() override
    {
        reset_registers();
        state_.chr_bank0 = TIMER_HOLD;
        set_chr_bank_index(1, 1);
        apply_banks();
    }

    void apply_banks() override
    {
        u8 reg = state_.chr_bank0;
        bool hold = reg & TIMER_HOLD;

        if (hold) {
            if (state_.timer_running) {
                state_.timer_running = false;
                emu_set_mapper_deadline(std::nullopt);
                emu_remove_irq_source(IRQ_SOURCE_EXTERNAL);
            }
        } else if (!state_.timer_running) {
            state_.timer_running = true;
            emu_set_mapper_deadline(emu_device_time() + TIMER_CYCLES);
        }

        // PRG stays on the first 32 KiB until the bit goes to 0, then back to 1
        if (state_.unlock_step == (hold ? 1 : 0)) {
            state_.unlock_step++;
        }

        u8 bank0 = 0;
        u8 bank1 = 1;
        if (state_.unlock_step == 2) {
            if (reg & MMC1_CHIP) {
                u8 bank = 0x08 | (state_.prg_bank & 0x07);
                switch ((state_.ctrl >> 2) & 0x03) {
                case 2:
                    bank0 = 0x08;
                    bank1 = bank;
                    break;
                case 3:
                    bank0 = bank;
                    bank1 = 0x0F;
                    break;
                default:
                    bank0 = bank & ~1;
                    bank1 = bank | 1;
                    break;
                }
            } else {
                bank0 = reg & 0x06;
                bank1 = bank0 | 1;
            }
        }
        set_prg_bank_index(0, bank0, bank1);

        if (cart.prg_ram_size != 0) {
            set_prg_r_bank(0, (state_.prg_bank & 0x10) ? BANK_BINDING_DISCONNECTED : BANK_BINDING_RAM);
        }
    }

    void on_deadline() override
    {
        emu_add_irq_source(IRQ_SOURCE_EXTERNAL);
    }
};

} // namespace mite
