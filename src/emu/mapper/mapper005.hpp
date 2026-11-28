#pragma once

#include <base/units.hpp>
#include <emu/apu_mapper.hpp>
#include <emu/apu_square.hpp>
#include <emu/bus.hpp>
#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/mapper.hpp>
#include <emu/ppu_mapper.hpp>
#include <cstring>
#include <type_traits>

namespace mite {

// MMC5, with these limitations:
// * no PCM audio or MMC5A registers, and code can't run from ExRAM
// * $2007 accesses to CHR always use the sprite banks
// * the scanline IRQ assumes that rendering stays enabled through the frame
//
// Keep cold paths out of line (MITE_NEVER_INLINE): LTO speculatively inlines mem_read_low_range() into
// the CPU's read path, and the audio drain into the MCU's per-scanline handover while it stays small.
// Compare the `nm -S` sizes of begin_read_cycle<mem_read_inlined> and frontend_get_scanline with the
// previous commit after touching them. Helpers called from several places stay out of line too, as
// copies of them doubled the code's size.

class Mapper5 final : public Mapper
{
public:
    static constexpr MapperFamily FAMILY = MAPPER_FAMILY_MMC5;
    static constexpr u8 STATE_VERSION = 1;

private:
    static constexpr u16 SCANLINE_COUNTER_DOT = 325;
    static constexpr u16 AUDIO_CLOCK_CYCLES = 7457; // about 240 Hz

    MITE_COLD void hard_reset() override
    {
        state_ = {};
        state_.prg_mode = 3;
        state_.prg_ram_protect[0] = 0x01;
        state_.prg_ram_protect[1] = 0x02;
        state_.exram_mode = 3;
        memset(state_.prg_banks + 1, 0xFF, 4);
        state_.audio_clock_time = emu.cpu_time + AUDIO_CLOCK_CYCLES;

        apply_prg_banks();
        apply_chr_banks();
        apply_ext_attributes();
        apply_vertical_split();
    }

    u8 mem_read_low_range(u16 addr) override
    {
        if (0x5C00 <= addr) {
            return (state_.exram_mode >= 2) ? exram()[addr & 0x03FF] : open_bus_read(addr);
        }

        switch (addr) {
        case 0x5015:
            return read_audio_status();
        case 0x5204: { // IRQ status
            u8 val = (state_.irq_pending << 7) | (in_frame() << 6);
            state_.irq_pending = false;
            emu_remove_irq_source(IRQ_SOURCE_EXTERNAL); // IRQ acknowledged
            return val;
        }
        case 0x5205: // product, low byte
            return (u8)(state_.multiplicand * state_.multiplier);
        case 0x5206: // product, high byte
            return (u8)((state_.multiplicand * state_.multiplier) >> 8);
        default:
            return open_bus_read(addr);
        }
    }

    void mem_write_low_range(u16 addr, u8 val) override
    {
        if (0x6000 <= addr) {
            Mapper::mem_write_low_range(addr, val);
            return;
        }
        if (0x5C00 <= addr) {
            // writable during rendering only, unless used as RAM
            if (state_.exram_mode == 2 || (state_.exram_mode < 2 && in_frame())) {
                exram()[addr & 0x03FF] = val;
            }
            return;
        }
        if (addr < 0x5000) {
            return;
        }
        if (addr < 0x5008 || addr == 0x5015) {
            write_audio(addr, val);
            return;
        }
        if (0x5113 <= addr && addr <= 0x5117) {
            state_.prg_banks[addr - 0x5113] = val;
            apply_prg_banks();
            return;
        }
        if (0x5120 <= addr && addr <= 0x512B) {
            state_.chr_banks[addr - 0x5120] = val | (state_.chr_upper_bits << 8);
            apply_chr_banks();
            return;
        }

        switch (addr) {
        case 0x5100:
            state_.prg_mode = val & 0x03;
            apply_prg_banks();
            break;
        case 0x5101:
            state_.chr_mode = val & 0x03;
            apply_chr_banks();
            break;
        case 0x5102:
        case 0x5103:
            state_.prg_ram_protect[addr - 0x5102] = val & 0x03;
            apply_prg_banks();
            break;
        case 0x5104:
            state_.exram_mode = val & 0x03;
            apply_ext_attributes();
            apply_vertical_split();
            break;
        case 0x5105: // pages: CIRAM 0, CIRAM 1, ExRAM, fill
            emu_set_nametable_layout(val);
            break;
        case 0x5106:
            state_.fill_tile = val;
            fill_nametable();
            break;
        case 0x5107:
            state_.fill_color = val & 0x03;
            fill_nametable();
            break;
        case 0x5130:
            state_.chr_upper_bits = val & 0x03;
            apply_ext_attributes();
            break;
        case 0x5200:
            state_.split_mode = val;
            apply_vertical_split();
            break;
        case 0x5201:
            state_.split_scroll = val;
            apply_vertical_split();
            break;
        case 0x5202:
            state_.split_bank = val;
            apply_vertical_split();
            break;
        case 0x5203:
            state_.irq_scanline = val;
            ppu_set_scanline_counter_dot(SCANLINE_COUNTER_DOT);
            break;
        case 0x5204:
            state_.irq_enabled = val >> 7;
            if (state_.irq_enabled && state_.irq_pending) {
                emu_add_irq_source(IRQ_SOURCE_EXTERNAL);
            } else {
                emu_remove_irq_source(IRQ_SOURCE_EXTERNAL);
            }
            ppu_set_scanline_counter_dot(SCANLINE_COUNTER_DOT);
            break;
        case 0x5205:
            state_.multiplicand = val;
            break;
        case 0x5206:
            state_.multiplier = val;
            break;
        default:
            break;
        }
    }

    void update_scanline_counter() override
    {
        MITE_ASSERT(emu.dot == SCANLINE_COUNTER_DOT);

        // The MMC5 detects a scanline at its dot 4, counting from 0 at scanline 0. A pending IRQ is
        // cleared at the end of the frame, approximated by the start of the next one.
        if (emu.scan_y == 261) {
            state_.irq_pending = false;
            emu_remove_irq_source(IRQ_SOURCE_EXTERNAL);
        } else if (emu.scan_y + 1 == state_.irq_scanline) {
            emu_set_mapper_deadline(emu.cpu_time + 7); // 20 dots on
        }
    }

    void on_deadline() override
    {
        state_.irq_pending = true;
        if (state_.irq_enabled) {
            emu_add_irq_source(IRQ_SOURCE_EXTERNAL);
        }
    }

    void on_ppu_ctrl_change(u8 ctrl) override
    {
        set_chr_bg_separate(ctrl & 0x20); // 8x16 sprites
    }

    bool has_expansion_audio() const override
    {
        return true;
    }

    MITE_NEVER_INLINE void catch_up_audio(u32 time) override
    {
        while ((s32)(time - state_.audio_clock_time) >= 0) {
            // timer steps at the clock see the clocked settings, as in the APU
            u32 clock_time = state_.audio_clock_time;
            catch_up_pulses(clock_time - 1);
            clock_audio();
            record_pulses(clock_time);
        }
        catch_up_pulses(time);
    }

    s32 resync_audio(u32 time) override
    {
        MITE_ASSERT((s32)(time - state_.audio_clock_time) < 0); // caught up
        s32 level = 0;
        for (u8 i = 0; i < 2; i++) {
            auto& ch = pulse_synth_[i];
            ch = {time + 1, 0, 0};
            ch.output = pulse_level(i);
            level -= ch.output;
        }
        return level;
    }

    void pause(u32 cycles) override
    {
        state_.audio_clock_time += cycles;
        for (auto& ch : pulse_synth_) {
            ch.edge_time += cycles;
        }
    }

    MITE_COLD void on_state_loaded() override
    {
        fill_nametable();
        apply_ext_attributes();
        apply_vertical_split();
    }

    Span<byte> state() override
    {
        return state_bytes(state_);
    }

    static u8* exram()
    {
        return vram_data + 2_KiB;
    }

    static bool in_frame()
    {
        return emu.scan_y < 240 && ppu_rendering_enabled();
    }

    void fill_nametable() const
    {
        u8* page = vram_data + 3_KiB;
        memset(page, state_.fill_tile, 0x03C0);
        memset(page + 0x03C0, state_.fill_color * 0x55, 0x40);
    }

    // the chip (bit 2) and 8 KiB page (bits 0-1) of PRG RAM: EKROM 8 KiB, ETROM 2 x 8 KiB, EWROM 32 KiB
    static u8 prg_ram_bank_index(u8 val)
    {
        return (cart.prg_ram_bank_count == 2) ? ((val >> 2) & 0x01) : (val & 0x03);
    }

    MITE_NEVER_INLINE void apply_prg_banks() const
    {
        // by mode and slot: the register ($5113 + n), and the bank bits that come from the address
        static constexpr u8 REGS[4][4] = {{4, 4, 4, 4}, {2, 2, 4, 4}, {2, 2, 3, 4}, {1, 2, 3, 4}};
        static constexpr u8 ADDR_BITS[4][4] = {{3, 3, 3, 3}, {1, 1, 1, 1}, {1, 1, 0, 0}, {0, 0, 0, 0}};

        bool has_ram = cart.prg_ram_bank_count != 0;
        bool writable = state_.prg_ram_protect[0] == 0x02 && state_.prg_ram_protect[1] == 0x01;
        BankBindingKind ram_kind = writable ? BANK_BINDING_RAM : BANK_BINDING_READ_ONLY_RAM;
        if (has_ram) {
            set_prg_r_bank(prg_ram_bank_index(state_.prg_banks[0]), ram_kind);
        }

        for (u8 slot = 0; slot < 4; slot++) {
            u8 reg = REGS[state_.prg_mode][slot];
            u8 addr_bits = ADDR_BITS[state_.prg_mode][slot];
            u8 val = (state_.prg_banks[reg] & ~addr_bits) | (slot & addr_bits);
            if (reg == 4 || (val & 0x80) || !has_ram) {
                mem_banks.prg[slot] = {(u16)(val & 0x7F), BANK_BINDING_ROM};
            } else {
                mem_banks.prg[slot] = {prg_ram_bank_index(val), ram_kind};
            }
        }
        update_prg_bank_pointers();
    }

    MITE_NEVER_INLINE void apply_chr_banks() const
    {
        // with 8x16 sprites, the background registers repeat over both pattern tables
        u8 size = 8 >> state_.chr_mode; // in 1 KiB banks
        for (u8 i = 0; i < 8; i++) {
            u8 last = i | (size - 1);
            u8 offset = i & (size - 1);
            mem_banks.chr[i].index = state_.chr_banks[last] * size + offset;
            mem_banks.chr_bg[i].index = state_.chr_banks[8 + (last & 0x03)] * size + offset;
        }
        update_chr_bank_pointers();
    }

    void apply_ext_attributes() const
    {
        set_ext_attributes((state_.exram_mode == 1) ? exram() : nullptr, state_.chr_upper_bits);
    }

    // ExRAM is the split's nametable, unless the CPU uses it
    MITE_NEVER_INLINE void apply_vertical_split() const
    {
        bool on = (state_.split_mode & 0x80) && state_.exram_mode < 2;
        set_vertical_split(on ? exram() : nullptr, state_.split_mode, state_.split_scroll, state_.split_bank);
    }

    // like the APU's squares, without sweeps
    MITE_NEVER_INLINE void write_audio(u16 addr, u8 val)
    {
        u32 time = emu_device_time();
        catch_up_audio(time);
        if (addr == 0x5015) {
            for (u8 i = 0; i < 2; i++) {
                Pulse& pulse = state_.pulses[i];
                pulse.length_enabled = (val >> i) & 0x01;
                if (!pulse.length_enabled) {
                    pulse.length_counter = 0;
                }
            }
        } else {
            u8 i = (addr >> 2) & 0x01;
            Pulse& pulse = state_.pulses[i];
            switch (addr & 0x03) {
            case 0:
                pulse.envelope.ctrl = val;
                break;
            case 2:
                pulse.period = (pulse.period & 0x0700) | val;
                break;
            case 3:
                pulse.period = (pulse.period & 0x00FF) | ((val & 0x07) << 8);
                pulse_synth_[i].position = 0;
                pulse.envelope.start = true;
                if (pulse.length_enabled) {
                    pulse.length_counter = LENGTH_TABLE[val >> 3];
                }
                break;
            default: // no sweep
                break;
            }
        }
        record_pulses(time);
    }

    // the length counters; out of line, as the CPU's read path may inline this mapper's reads
    MITE_NEVER_INLINE u8 read_audio_status()
    {
        catch_up_audio(emu_device_time());
        u8 val = 0;
        for (u8 i = 0; i < 2; i++) {
            val |= (state_.pulses[i].length_counter != 0) << i;
        }
        return val;
    }

    // the envelopes and length counters (twice as fast as the APU's)
    MITE_ALWAYS_INLINE void clock_audio()
    {
        for (Pulse& pulse : state_.pulses) {
            bool halt = pulse.envelope.ctrl & 0x20; // also the envelope's loop flag
            clock_envelope(pulse.envelope, halt);
            if (pulse.length_counter != 0 && !halt) {
                pulse.length_counter--;
            }
        }
        state_.audio_clock_time += AUDIO_CLOCK_CYCLES;
    }

    // muted below period 8 like the APU's squares (ultrasonic on hardware)
    MITE_ALWAYS_INLINE u8 pulse_volume(u8 i) const
    {
        const Pulse& pulse = state_.pulses[i];
        if (pulse.length_counter == 0 || pulse.period < 8) {
            return 0;
        }
        return (pulse.envelope.ctrl & 0x10) ? pulse.envelope.ctrl & 0x0F : pulse.envelope.decay_level;
    }

    MITE_ALWAYS_INLINE u16 pulse_level(u8 i) const
    {
        return square_level(pulse_synth_[i], state_.pulses[i].envelope.ctrl >> 6, pulse_volume(i));
    }

    // the output has the opposite polarity of the APU's
    MITE_ALWAYS_INLINE void catch_up_pulses(u32 time)
    {
        for (u8 i = 0; i < 2; i++) {
            catch_up_square(pulse_synth_[i], time, 2 * (state_.pulses[i].period + 1), state_.pulses[i].envelope.ctrl >> 6, pulse_volume(i), [](u32 change_time, s32 delta) {
                apu_add_expansion_delta(change_time, -delta);
            });
        }
    }

    MITE_NEVER_INLINE void record_pulses(u32 time)
    {
        for (u8 i = 0; i < 2; i++) {
            auto& ch = pulse_synth_[i];
            u16 level = pulse_level(i);
            if (level != ch.output) {
                apu_add_expansion_delta(time, ch.output - level);
                ch.output = level;
            }
        }
    }

    struct Pulse final
    {
        Envelope envelope; // $5000/$5004
        u16 period;
        u8 length_counter;
        bool length_enabled; // $5015
    };

    // saved as a whole
    struct State final
    {
        u32 audio_clock_time; // the next envelope and length counter clock
        Pulse pulses[2];
        u16 chr_banks[12]; // $5120-$5127 for sprites (and the background with 8x8 sprites), $5128-$512B for the background
        u8 prg_banks[5]; // $5113-$5117
        u8 prg_mode;
        u8 chr_mode;
        u8 chr_upper_bits;
        u8 prg_ram_protect[2];
        u8 exram_mode;
        u8 fill_tile;
        u8 fill_color;
        u8 split_mode; // $5200
        u8 split_scroll; // $5201
        u8 split_bank; // $5202
        u8 irq_scanline;
        bool irq_enabled;
        bool irq_pending;
        u8 multiplicand;
        u8 multiplier;
        u8 padding_[3]; // saved
    };

    State state_ = {};
    SynthChannel pulse_synth_[2] = {}; // not saved: rebuilt by resync_audio()
};

} // namespace mite
