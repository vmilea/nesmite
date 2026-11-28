#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/mapper.hpp>
#include <emu/mapper/vrc7_fm.hpp>
#include <emu/mapper/vrc_irq.hpp>

namespace mite {

// Konami VRC7. VRC7a (Lagrange Point) selects a register's second half with A4, VRC7b (Tiny Toon
// Adventures 2) with A3, and no other board conflicts, so both are decoded. VRC7b boards have no
// sound, nor the FM's cost in RAM.
class Mapper85 final : public Mapper
{
public:
    static constexpr MapperFamily FAMILY = MAPPER_FAMILY_VRC7;

private:
    MITE_COLD void hard_reset() override
    {
        state_ = {};
        set_prg_bank_index(3, cart.prg_rom_bank_count - 1);
        set_prg_r_bank_kind(BANK_BINDING_DISCONNECTED);
        fm_ = nullptr;
        if (cart.chip_ram_size != 0) {
            fm_ = reinterpret_cast<Vrc7Fm*>(mem_chip_ram());
            fm_->hard_reset(emu_device_time());
        }
    }

    void mem_write(u16 addr, u8 val) override
    {
        // with A5 set, only the sound's data register answers, as in Mesen
        if ((addr & 0x20) && (addr & 0xF018) != 0x9010) {
            return;
        }
        u8 half = (addr & 0x18) != 0;
        switch (addr >> 12) {
        case 0x8:
            set_prg_bank_index(half, val & 0x3F);
            break;
        case 0x9:
            if (!(addr & 0x18)) {
                set_prg_bank_index(2, val & 0x3F);
            } else if ((addr & 0x18) == 0x10 && fm_ && !fm_->muted()) {
                if (addr & 0x20) {
                    fm_->catch_up(emu_device_time());
                    fm_->write_data(val);
                } else {
                    fm_->write_address(val);
                }
            }
            break;
        case 0xE:
            if (half) {
                state_.irq.latch = val;
            } else {
                emu_set_nametable_layout(NAMETABLE_LAYOUTS[(val & 0x03) ^ 0x02]);
                set_prg_r_bank_kind((val & 0x80) ? BANK_BINDING_RAM : BANK_BINDING_DISCONNECTED);
                if (fm_) {
                    fm_->catch_up(emu_device_time());
                    fm_->set_muted((val & 0x40) != 0);
                }
            }
            break;
        case 0xF:
            if (half) {
                state_.irq.acknowledge();
            } else {
                state_.irq.write_control(val);
            }
            break;
        default: // $A000-$DFFF
            set_chr_bank_index(((addr >> 12) - 0xA) * 2 + half, val);
            break;
        }
    }

    void on_deadline() override
    {
        state_.irq.on_deadline();
    }

    bool has_expansion_audio() const override
    {
        return cart.chip_ram_size != 0;
    }

    void catch_up_audio(u32 time) override
    {
        if (fm_) {
            fm_->catch_up(time);
        }
    }

    void pause(u32 cycles) override
    {
        state_.irq.time += cycles;
        if (fm_) {
            fm_->pause(cycles);
        }
    }

    // the FM's level restarts at 0, as the APU's record of it
    s32 resync_audio(u32 time) override
    {
        if (fm_) {
            fm_->restart();
        }
        return 0;
    }

    Span<byte> state() override
    {
        return state_bytes(state_);
    }

    // saved as a whole
    struct State final
    {
        VrcIrq<FAMILY> irq;
    };

    State state_ = {};
    Vrc7Fm* fm_ = nullptr; // not saved
};

} // namespace mite
