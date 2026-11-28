#pragma once

#include <emu/apu_mapper.hpp>
#include <emu/apu_square.hpp>
#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/mapper.hpp>

namespace mite {

// Sunsoft FME-7, 5A and 5B. Of the 5B's sound chip, only what Gimmick! (the only game using it) needs:
// the tones at a fixed volume, without the noise and the envelope.
// 3 dB steps, with volume 12 at 1.3 dB below another chip's full-volume square (NESdev's NSFe page)
static constexpr MITE_HOT_RODATA_ALONE u16 VOLUME_LEVELS[16] = {0, 9, 13, 18, 26, 37, 52, 73, 104, 147, 207, 293, 413, 584, 825, 1165};

class Mapper69 final : public Mapper
{
public:
    static constexpr MapperFamily FAMILY = MAPPER_FAMILY_BANK_SELECT;

private:
    static constexpr u8 IRQ_ENABLED = 0x01;
    static constexpr u8 IRQ_COUNTER_ENABLED = 0x80;

    static constexpr u8 TONES = 3;
    static constexpr u8 AUDIO_REG_NOISE_PERIOD = 6;
    static constexpr u8 AUDIO_REG_MIXER = 7;
    static constexpr u8 AUDIO_REG_VOLUME = 8;
    static constexpr u8 AUDIO_REG_COUNT = 11; // the ones kept, up to the envelope's
    static constexpr u8 TONE_PERIOD_UNIT = 16; // in CPU cycles

    MITE_COLD void hard_reset() override
    {
        state_ = {};
        for (u8 i = 0; i < 8; i++) {
            mem_banks.chr[i].index = i;
        }
        update_chr_bank_pointers();

        mem_banks.prg[0].index = 0;
        mem_banks.prg[1].index = 1;
        mem_banks.prg[2].index = cart.prg_rom_bank_count - 2;
        mem_banks.prg[3].index = cart.prg_rom_bank_count - 1;
        update_prg_bank_pointers();
    }

    void mem_write(u16 addr, u8 val) override
    {
        switch (addr >> 13) {
        case 4: // $8000
            state_.cmd = val & 0x0F;
            break;
        case 5: // $A000
            execute(val);
            break;
        case 6: // $C000
            state_.audio_select = val;
            break;
        default: // $E000
            write_audio(val);
            break;
        }
    }

    void on_deadline() override
    {
        MITE_ASSERT(irq_scheduled());

        emu_add_irq_source(IRQ_SOURCE_EXTERNAL);
        catch_up_irq_counter();
        schedule_irq();
    }

    bool has_expansion_audio() const override
    {
        return true;
    }

    MITE_NEVER_INLINE void catch_up_audio(u32 time) override
    {
        for (u8 i = 0; i < TONES; i++) {
            SynthChannel& ch = synth_[i];
            if ((s32)(time - ch.edge_time) < 0) {
                continue;
            }
            u32 period = tone_period(i);
            u16 volume = VOLUME_LEVELS[state_.audio_regs[AUDIO_REG_VOLUME + i] & 0x0F];
            if (volume == 0 || tone_disabled(i)) {
                // the level holds, while the timer runs on
                u32 steps = (time - ch.edge_time) / period + 1;
                ch.edge_time += steps * period;
                ch.position ^= steps & 1;
                continue;
            }
            do {
                ch.position ^= 1;
                u16 level = ch.position ? volume : 0;
                apu_add_expansion_delta(ch.edge_time, level - ch.output);
                ch.output = level;
                ch.edge_time += period;
            } while ((s32)(time - ch.edge_time) >= 0);
        }
    }

    s32 resync_audio(u32 time) override
    {
        s32 level = 0;
        for (u8 i = 0; i < TONES; i++) {
            auto& ch = synth_[i];
            ch = {time + 1, 0, 0};
            ch.output = tone_level(i);
            level += ch.output;
        }
        return level;
    }

    void pause(u32 cycles) override
    {
        state_.irq_time += cycles;
        for (auto& ch : synth_) {
            ch.edge_time += cycles;
        }
    }

    Span<byte> state() override
    {
        return state_bytes(state_);
    }

    void execute(u8 param)
    {
        u8 cmd = state_.cmd;
        switch (cmd) {
        case 0x8:
            if (param & 0x40) {
                set_prg_r_bank(param & 0x3F, (param & 0x80) ? BANK_BINDING_RAM : BANK_BINDING_DISCONNECTED);
            } else {
                set_prg_r_bank(param & 0x3F, BANK_BINDING_ROM);
            }
            break;
        case 0x9:
        case 0xA:
        case 0xB:
            set_prg_bank_index(cmd - 9, param & 0x3F);
            break;
        case 0xC:
            emu_set_nametable_layout(NAMETABLE_LAYOUTS[(param & 0x03) ^ 0x02]);
            break;
        case 0xD:
            catch_up_irq_counter();
            state_.irq_control = param & (IRQ_ENABLED | IRQ_COUNTER_ENABLED);
            emu_remove_irq_source(IRQ_SOURCE_EXTERNAL); // IRQ acknowledged
            schedule_irq();
            break;
        case 0xE:
            catch_up_irq_counter();
            state_.irq_counter = (state_.irq_counter & 0xFF00) | param;
            schedule_irq();
            break;
        case 0xF:
            catch_up_irq_counter();
            state_.irq_counter = (state_.irq_counter & 0x00FF) | (param << 8);
            schedule_irq();
            break;
        default:
            set_chr_bank_index(cmd, param);
            break;
        }
    }

    bool irq_scheduled() const
    {
        u8 both = IRQ_ENABLED | IRQ_COUNTER_ENABLED;
        return (state_.irq_control & both) == both;
    }

    // The counter isn't stepped: it's brought up to date when its registers are written and when it
    // passes 0, at the mapper's deadline. Only that deadline is needed: without the IRQ enabled, no
    // one sees the counter pass 0.
    MITE_NEVER_INLINE void catch_up_irq_counter()
    {
        u32 now = emu_device_time();
        if (state_.irq_control & IRQ_COUNTER_ENABLED) {
            state_.irq_counter = (u16)(state_.irq_counter - (now - state_.irq_time));
        }
        state_.irq_time = now;
    }

    // needs the counter up to date
    MITE_NEVER_INLINE void schedule_irq() const
    {
        if (irq_scheduled()) {
            emu_set_mapper_deadline(state_.irq_time + state_.irq_counter + 1);
        } else {
            emu_set_mapper_deadline(std::nullopt);
        }
    }

    MITE_NEVER_INLINE void write_audio(u8 val)
    {
        u8 reg = state_.audio_select; // its upper bits disable the writes
        if (AUDIO_REG_COUNT <= reg || state_.audio_regs[reg] == val) {
            return;
        }
        u32 time = emu_device_time();
        catch_up_audio(time);
        if (reg < AUDIO_REG_NOISE_PERIOD) {
            // the timer counts up to the period, so that a shorter one may have just passed
            u8 i = reg / 2;
            SynthChannel& ch = synth_[i];
            u32 last_step = ch.edge_time - tone_period(i);
            state_.audio_regs[reg] = val;
            ch.edge_time = last_step + tone_period(i);
            if ((s32)(ch.edge_time - time) <= 0) {
                ch.edge_time = time + 1;
            }
            return;
        }
        state_.audio_regs[reg] = val;
        for (u8 i = 0; i < TONES; i++) {
            u16 level = tone_level(i);
            if (level != synth_[i].output) {
                apu_add_expansion_delta(time, level - synth_[i].output);
                synth_[i].output = level;
            }
        }
    }

    bool tone_disabled(u8 i) const
    {
        return (state_.audio_regs[AUDIO_REG_MIXER] >> i) & 0x01;
    }

    MITE_NEVER_INLINE u16 tone_level(u8 i) const
    {
        return (synth_[i].position || tone_disabled(i)) ? VOLUME_LEVELS[state_.audio_regs[AUDIO_REG_VOLUME + i] & 0x0F] : 0;
    }

    // between level changes, in CPU cycles: period 0 acts as 1
    MITE_NEVER_INLINE u32 tone_period(u8 i) const
    {
        const u8* regs = &state_.audio_regs[i * 2];
        u32 period = regs[0] | ((regs[1] & 0x0F) << 8);
        return (period != 0 ? period : 1) * TONE_PERIOD_UNIT;
    }

    // saved as a whole
    struct State final
    {
        u32 irq_time; // when the counter was last brought up to date
        u16 irq_counter;
        u8 irq_control;
        u8 cmd;
        u8 audio_select;
        u8 audio_regs[AUDIO_REG_COUNT];
    };

    State state_ = {};
    SynthChannel synth_[TONES] = {}; // not saved: rebuilt by resync_audio()
};

} // namespace mite
