#pragma once

#include <emu/apu_mapper.hpp>
#include <emu/apu_square.hpp>
#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/mapper.hpp>
#include <emu/mapper/vrc_irq.hpp>

namespace mite {

// Konami VRC6 (mappers 24 and 26, which swap A0 and A1). Of $B003, only what the commercial games
// use: CHR banking mode 0, and no nametables from CHR ROM.
class Mapper24 final : public Mapper
{
public:
    static constexpr MapperFamily FAMILY = MAPPER_FAMILY_VRC;

private:
    static constexpr u8 SAW = 2; // channel index, after the pulses
    static constexpr u8 SAW_STEPS = 14;

    MITE_COLD void hard_reset() override
    {
        state_ = {};
        set_prg_bank_index(0, 1, 0, cart.prg_rom_bank_count - 1);
    }

    void mem_write(u16 addr, u8 val) override
    {
        u8 reg = addr & 0x03;
        if (cart.mapper_id == 26) {
            reg = (reg >> 1) | ((reg & 0x01) << 1);
        }
        switch (addr >> 12) {
        case 0x8:
            set_prg_bank_index(0, (val & 0x0F) * 2, (val & 0x0F) * 2 + 1);
            break;
        case 0xB:
            if (reg == 3) {
                state_.banking_style = val;
                apply_nametable_layout();
                set_prg_r_bank_kind((val & 0x80) ? BANK_BINDING_RAM : BANK_BINDING_DISCONNECTED);
                break;
            }
            [[fallthrough]];
        case 0x9:
        case 0xA:
            write_audio((addr >> 12) - 0x9, reg, val);
            break;
        case 0xC:
            set_prg_bank_index(2, val & 0x1F);
            break;
        case 0xD:
            set_chr_bank_index(reg, val);
            break;
        case 0xE:
            set_chr_bank_index(4 + reg, val);
            apply_nametable_layout();
            break;
        default: // $F000
            if (reg == 0) {
                state_.irq.latch = val;
            } else if (reg == 1) {
                state_.irq.write_control(val);
            } else if (reg == 2) {
                state_.irq.acknowledge();
            }
            break;
        }
    }

    void on_deadline() override
    {
        state_.irq.on_deadline();
    }

    bool has_expansion_audio() const override
    {
        return true;
    }

    MITE_NEVER_INLINE void catch_up_audio(u32 time) override
    {
        for (u8 i = 0; i < SAW; i++) {
            catch_up_pulse(i, time);
        }
        catch_up_saw(time);
    }

    s32 resync_audio(u32 time) override
    {
        saw_accumulator_ = 0;
        s32 level = 0;
        for (u8 i = 0; i <= SAW; i++) {
            auto& ch = synth_[i];
            ch = {time + 1, 0, 0};
            ch.output = channel_level(i);
            level -= ch.output;
        }
        return level;
    }

    void pause(u32 cycles) override
    {
        state_.irq.time += cycles;
        for (auto& ch : synth_) {
            ch.edge_time += cycles;
        }
    }

    Span<byte> state() override
    {
        return state_bytes(state_);
    }

    // $B003 selects the mirroring, or with bit 5 clear (Esper Dream 2, at boot) the low bits of R6 and
    // R7 pick the pages
    MITE_NEVER_INLINE void apply_nametable_layout() const
    {
        u8 style = state_.banking_style;
        if (style & 0x20) {
            emu_set_nametable_layout(NAMETABLE_LAYOUTS[((style >> 2) & 0x03) ^ 0x02]);
        } else {
            u8 r6 = mem_banks.chr[6].index & 0x01;
            u8 r7 = mem_banks.chr[7].index & 0x01;
            emu_set_nametable_layout((style & 0x04) ? (r6 * 0x11 + r7 * 0x44) : (r6 * 0x05 + r7 * 0x50));
        }
    }

    MITE_NEVER_INLINE void write_audio(u8 channel, u8 reg, u8 val)
    {
        u32 time = emu_device_time();
        catch_up_audio(time);
        if (reg < 3) {
            state_.audio_regs[channel][reg] = val;
            if (reg == 2 && !(val & 0x80)) {
                // disabling restarts the sequence
                synth_[channel].position = 0;
                if (channel == SAW) {
                    saw_accumulator_ = 0;
                }
            }
        } else if (channel == 0) { // $9003
            state_.frequency_control = val & 0x07;
        }
        for (u8 i = 0; i <= SAW; i++) {
            u16 level = channel_level(i);
            if (level != synth_[i].output) {
                apu_add_expansion_delta(time, synth_[i].output - level);
                synth_[i].output = level;
            }
        }
    }

    MITE_NEVER_INLINE u16 channel_level(u8 i) const
    {
        const u8* regs = state_.audio_regs[i];
        if (!(regs[2] & 0x80)) {
            return 0;
        }
        if (i == SAW) {
            return (saw_accumulator_ >> 3) * SQUARE_WEIGHT;
        }
        // the top bit ignores the duty
        bool high = (regs[0] & 0x80) || synth_[i].position <= ((regs[0] >> 4) & 0x07);
        return high ? (regs[0] & 0x0F) * SQUARE_WEIGHT : 0;
    }

    // in CPU cycles, 0 while the channel's timer stands still
    MITE_NEVER_INLINE u32 timer_period(u8 i) const
    {
        const u8* regs = state_.audio_regs[i];
        u8 control = state_.frequency_control;
        if (!(regs[2] & 0x80) || (control & 0x01)) {
            return 0;
        }
        u32 period = regs[1] | ((regs[2] & 0x0F) << 8);
        return (period >> ((control & 0x04) ? 8 : (control & 0x02) * 2)) + 1;
    }

    // Steps a timer up to and including time without a level change, returns the steps
    MITE_NEVER_INLINE static u32 step_timer(SynthChannel& ch, u32 time, u32 period)
    {
        if ((s32)(time - ch.edge_time) < 0) {
            return 0;
        }
        u32 steps = (time - ch.edge_time) / period + 1;
        ch.edge_time += steps * period;
        return steps;
    }

    // the output has the opposite polarity of the APU's
    MITE_ALWAYS_INLINE void catch_up_pulse(u8 i, u32 time)
    {
        SynthChannel& ch = synth_[i];
        u32 period = timer_period(i);
        if (period == 0) {
            ch.edge_time = time + 1;
            return;
        }
        u8 ctrl = state_.audio_regs[i][0];
        u16 volume_level = (ctrl & 0x0F) * SQUARE_WEIGHT;
        if (volume_level != 0 && !(ctrl & 0x80)) {
            // from change to change (two per waveform period): high through the duty step, then low
            u8 duty = (ctrl >> 4) & 0x07;
            for (;;) {
                u8 steps = ((ch.position <= duty) ? duty + 1 : 16) - ch.position;
                u32 change_time = ch.edge_time + (steps - 1) * period;
                if ((s32)(time - change_time) < 0) {
                    break;
                }
                ch.position = (ch.position + steps) & 0x0F;
                u16 level = (ch.position <= duty) ? volume_level : 0;
                apu_add_expansion_delta(change_time, ch.output - level);
                ch.output = level;
                ch.edge_time = change_time + period;
            }
        }
        ch.position = (ch.position + step_timer(ch, time, period)) & 0x0F;
    }

    MITE_ALWAYS_INLINE void catch_up_saw(u32 time)
    {
        SynthChannel& ch = synth_[SAW];
        u32 period = timer_period(SAW);
        if (period == 0) {
            ch.edge_time = time + 1;
            return;
        }
        u8 rate = state_.audio_regs[SAW][0] & 0x3F;
        if (rate != 0 || saw_accumulator_ != 0) {
            // from even step to even step, where the rate adds up and the last one restarts
            for (;;) {
                u8 steps = 2 - (ch.position & 1);
                u32 change_time = ch.edge_time + (steps - 1) * period;
                if ((s32)(time - change_time) < 0) {
                    break;
                }
                ch.position += steps;
                if (ch.position == SAW_STEPS) {
                    ch.position = 0;
                    saw_accumulator_ = 0;
                } else {
                    saw_accumulator_ += rate;
                }
                u16 level = (saw_accumulator_ >> 3) * SQUARE_WEIGHT;
                if (level != ch.output) {
                    apu_add_expansion_delta(change_time, ch.output - level);
                    ch.output = level;
                }
                ch.edge_time = change_time + period;
            }
        }
        ch.position = (ch.position + step_timer(ch, time, period)) % SAW_STEPS;
    }

    // saved as a whole
    struct State final
    {
        VrcIrq<FAMILY> irq;
        u8 audio_regs[3][3]; // $x000-$x002 of the pulses ($9000, $A000) and the saw ($B000)
        u8 frequency_control; // $9003
        u8 banking_style; // $B003
        u8 padding_; // saved
    };

    State state_ = {};
    SynthChannel synth_[3] = {}; // not saved: rebuilt by resync_audio()
    u8 saw_accumulator_ = 0;
};

using Mapper26 = Mapper24;

} // namespace mite
