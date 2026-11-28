#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/mapper.hpp>
#include <emu/mapper/mapper004.hpp>
#include <emu/memory.hpp>

namespace mite {

// Tengen RAMBO-1, an MMC3 with more banks whose IRQ counter also has a mode counting CPU cycles. There it isn't
// stepped: it's brought up to date when its registers are written and at the mapper's deadline.
// Mapper 158: bit 7 of the CHR banks at $0000-$0FFF picks the nametable pages.
class Mapper64 final : public Mapper
{
public:
    static constexpr MapperFamily FAMILY = MAPPER_FAMILY_RAMBO;

    explicit Mapper64(bool nametables_from_chr)
        : nametables_from_chr_(nametables_from_chr)
    {
    }

private:
    static constexpr u32 CYCLES_PER_CLOCK = 4;
    static constexpr u32 SCANLINE_IRQ_DELAY = 2;

    MITE_COLD void hard_reset() override
    {
        state_ = {};
        state_.time = emu_device_time();
        apply_chr_banks();
        apply_prg_banks();
    }

    void mem_write(u16 addr, u8 val) override
    {
        switch (addr & 0xE001) {
        case 0x8000: {
            u8 toggled_bits = state_.bits ^ val;
            state_.bits = val;
            if (toggled_bits & 0xA0) {
                apply_chr_banks();
            }
            if (toggled_bits & 0x40) {
                apply_prg_banks();
            }
            break;
        }
        case 0x8001: {
            u8 index = state_.bits & 0x0F;
            state_.banks[index] = val;
            if (index == 6 || index == 7 || index == 15) {
                apply_prg_banks();
            } else {
                apply_chr_banks();
            }
            break;
        }
        case 0xA000:
            if (!nametables_from_chr_) {
                emu_set_nametable_layout((val & 0x01) ? NAMETABLE_LAYOUT_H_MIRRORING : NAMETABLE_LAYOUT_V_MIRRORING);
            }
            break;
        case 0xC000:
            catch_up();
            state_.latch = val;
            start_counting();
            schedule();
            break;
        case 0xC001: {
            catch_up();
            state_.reload = true;
            start_counting();
            bool cycle_mode = (val & 0x01) != 0;
            if (state_.cycle_mode && !cycle_mode) {
                // leaving cycle mode runs one last clock, which takes the reload
                emu_set_mapper_deadline(std::nullopt);
                if (clock_counter() && state_.irq) {
                    emu_add_irq_source(IRQ_SOURCE_EXTERNAL);
                }
            }
            state_.cycle_mode = cycle_mode;
            if (cycle_mode) {
                state_.time = emu_device_time() + 1; // the IRQ comes a cycle after a clock, and only the IRQ can be seen
                schedule();
            }
            break;
        }
        case 0xE000:
            catch_up();
            state_.irq = false;
            emu_remove_irq_source(IRQ_SOURCE_EXTERNAL); // IRQ acknowledged
            emu_set_mapper_deadline(std::nullopt);
            break;
        case 0xE001:
            catch_up();
            state_.irq = true;
            schedule();
            break;
        }
    }

    void update_scanline_counter() override
    {
        clock_from_a12();
    }

    void on_ppu_a12_rise() override
    {
        clock_from_a12();
    }

    void on_ppu_ctrl_change(u8 ctrl) override
    {
        if (state_.counting) {
            set_mmc3_trigger_dots();
        }
    }

    void on_deadline() override
    {
        if (state_.cycle_mode) {
            catch_up();
            schedule();
        } else {
            emu_add_irq_source(IRQ_SOURCE_EXTERNAL);
        }
    }

    void pause(u32 cycles) override
    {
        state_.time += cycles;
    }

    Span<byte> state() override
    {
        return state_bytes(state_);
    }

    void start_counting()
    {
        if (!state_.counting) {
            state_.counting = true;
            set_mmc3_trigger_dots();
        }
    }

    void clock_from_a12()
    {
        if (!state_.cycle_mode && clock_counter() && state_.irq) {
            emu_set_mapper_deadline(emu_device_time() + SCANLINE_IRQ_DELAY);
        }
    }

    // A reload lasts one clock more than the MMC3's, unless the latch is 0 or 1.
    u8 reload_value() const
    {
        return (state_.latch <= 1) ? state_.latch : (u8)(state_.latch + 1);
    }

    // returns whether the counter is now 0
    MITE_NEVER_INLINE bool clock_counter()
    {
        if (state_.reload) {
            state_.reload = false;
            state_.counter = reload_value();
        } else if (state_.counter == 0) {
            state_.counter = state_.latch;
        } else {
            state_.counter--;
        }
        return state_.counter == 0;
    }

    MITE_NEVER_INLINE void catch_up()
    {
        if (!state_.cycle_mode) {
            return;
        }

        u32 clocks = (u32)((s32)(emu_device_time() - state_.time) / (s32)CYCLES_PER_CLOCK);
        if (clocks == 0) {
            return;
        }
        state_.time += clocks * CYCLES_PER_CLOCK;

        bool reached_zero = false;
        if (state_.reload) {
            reached_zero = clock_counter();
            clocks--;
        }
        if (clocks != 0) {
            u32 period = state_.latch + 1u;
            u32 clocks_to_zero = state_.counter ? state_.counter : period;
            if (clocks < clocks_to_zero) {
                state_.counter = (u8)(clocks_to_zero - clocks);
            } else {
                reached_zero = true;
                u32 past_zero = (clocks - clocks_to_zero) % period;
                state_.counter = past_zero ? (u8)(period - past_zero) : 0;
            }
        }
        if (reached_zero && state_.irq) {
            emu_add_irq_source(IRQ_SOURCE_EXTERNAL);
        }
    }

    // sets the deadline to the next time the counter reaches 0, needs the counter up to date
    MITE_NEVER_INLINE void schedule() const
    {
        if (!state_.cycle_mode) {
            return;
        }

        if (state_.irq) {
            u32 clocks = state_.reload ? 1u + reload_value() : (state_.counter ? state_.counter : state_.latch + 1u);
            emu_set_mapper_deadline(state_.time + clocks * CYCLES_PER_CLOCK);
        } else {
            emu_set_mapper_deadline(std::nullopt);
        }
    }

    MITE_NEVER_INLINE void apply_chr_banks() const
    {
        const u8* banks = state_.banks;
        bool small_banks = (state_.bits & 0x20) != 0;
        const u8 chr[8] = {
            small_banks ? banks[0] : (u8)(banks[0] & ~0x01),
            small_banks ? banks[8] : (u8)(banks[0] | 0x01),
            small_banks ? banks[1] : (u8)(banks[1] & ~0x01),
            small_banks ? banks[9] : (u8)(banks[1] | 0x01),
            banks[2],
            banks[3],
            banks[4],
            banks[5],
        };
        u8 swap = (state_.bits & 0x80) ? 4 : 0;
        bool changed = false;
        for (u8 i = 0; i < 8; i++) {
            auto& bank = mem_banks.chr[i ^ swap];
            changed |= bank.index != chr[i];
            bank.index = chr[i];
        }
        if (changed) {
            update_chr_bank_pointers();
        }

        if (nametables_from_chr_) {
            NametableLayout layout = 0;
            for (u8 i = 0; i < 4; i++) {
                layout |= (NametableLayout)((mem_banks.chr[i].index >> 7) << (i * 2));
            }
            emu_set_nametable_layout(layout);
        }
    }

    MITE_NEVER_INLINE void apply_prg_banks() const
    {
        const u8* banks = state_.banks;
        u8 last = (u8)(cart.prg_rom_bank_count - 1);
        if (state_.bits & 0x40) {
            set_prg_bank_index(banks[15], banks[7], banks[6], last);
        } else {
            set_prg_bank_index(banks[6], banks[7], banks[15], last);
        }
    }

    // saved as a whole
    struct State final
    {
        u32 time; // of the last clock in cycle mode
        u8 banks[16];
        u8 bits;
        u8 latch;
        u8 counter;
        bool reload; // $C001 written since the last clock
        bool irq;
        bool cycle_mode;
        bool counting; // since the first write to $C000 or $C001, the PPU calls at the trigger dots
        u8 padding_; // saved
    };

    State state_ = {};
    bool nametables_from_chr_;
};

} // namespace mite
