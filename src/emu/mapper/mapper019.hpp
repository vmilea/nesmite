#pragma once

#include <emu/apu_mapper.hpp>
#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/mapper.hpp>
#include <emu/ppu_mapper.hpp>
#include <cstring>

namespace mite {

// Namco 129 / 163. Its 128 bytes of internal RAM hold the sound's channels and waves, and on some
// carts the game's save. Nametables can come from CHR ROM (Mindseeker, Mappy Kids): as the PPU reads
// them from RAM, up to two such pages at a time are copied to the read-only pages after nametable RAM.
// Pattern tables from nametable RAM ($E800 clear, banks $E0 and up) aren't supported, as no game seen
// uses them.
//
// Sound: the chip plays one channel at a time, for 15 CPU cycles each. Here they all update at once,
// each time around, and their average plays, which spares the whine of the real chip's switching with
// 7 or 8 channels. Carts differ in how loud it is, which is ignored: this is about the middle.
class Mapper19 final : public Mapper
{
public:
    static constexpr MapperFamily FAMILY = MAPPER_FAMILY_NAMCO;

private:
    static constexpr u16 IRQ_ENABLED = 0x8000;
    static constexpr u16 IRQ_COUNTER_END = 0x7FFF;
    static constexpr u8 NO_ROM_PAGE = 0xFF; // these bank numbers select nametable RAM
    static constexpr u32 CHANNEL_CYCLES = 15;
    // Levels per wave step at full volume, shared by the channels playing, in 1/16 steps: a single
    // channel's full range is about 6 times that of an APU square (15.5 dB, as carts range from 11 to 19.5 dB)
    static constexpr s32 FULL_WEIGHT = 150;

    MITE_COLD void hard_reset() override
    {
        state_ = {};
        state_.irq_time = emu_device_time();
        state_.audio_time = emu_device_time() + 1;
        for (u8 slot = 0; slot < 4; slot++) {
            state_.nametables[slot] = 0xE0 | ((cart.default_nametable_layout >> (slot * 2)) & 0x01);
        }
        state_.rom_pages[0] = NO_ROM_PAGE;
        state_.rom_pages[1] = NO_ROM_PAGE;
        chip_ram_ = mem_chip_ram();
        set_prg_bank_index(3, cart.prg_rom_bank_count - 1);
    }

    u8 mem_read_low_range(u16 addr) override
    {
        if (addr < 0x4800) {
            return open_bus_read(addr);
        }

        switch (addr & 0xF800) {
        case 0x4800: {
            catch_up_audio(emu_device_time());
            u8 val = chip_ram_[state_.chip_address];
            advance_chip_address();
            return val;
        }
        case 0x5000:
            catch_up_irq();
            return (u8)state_.irq_counter;
        default: // $5800
            catch_up_irq();
            return (u8)(state_.irq_counter >> 8);
        }
    }

    void mem_write_low_range(u16 addr, u8 val) override
    {
        if (0x6000 <= addr) {
            // a write protect for each 2 KiB, all of them unless the upper bits match
            u8 protect = state_.chip_port;
            if ((protect & 0xF0) == 0x40 && !((protect >> ((addr >> 11) & 0x03)) & 0x01)) {
                Mapper::mem_write_low_range(addr, val);
            }
            return;
        }

        switch (addr & 0xF800) {
        case 0x4800:
            catch_up_audio(emu_device_time());
            chip_ram_[state_.chip_address] = val;
            advance_chip_address();
            break;
        case 0x5000:
            write_irq_counter((state_.irq_counter & 0xFF00) | val);
            break;
        case 0x5800:
            write_irq_counter((state_.irq_counter & 0x00FF) | (val << 8));
            break;
        }
    }

    void mem_write(u16 addr, u8 val) override
    {
        u8 slot = (addr >> 11) & 0x03;
        switch (addr >> 13) {
        case 0x4: // $8000-$9FFF
            set_chr_bank_index(slot, val);
            break;
        case 0x5: // $A000-$BFFF
            set_chr_bank_index(4 + slot, val);
            break;
        case 0x6: // $C000-$DFFF
            if (state_.nametables[slot] != val) {
                state_.nametables[slot] = val;
                apply_nametables();
            }
            break;
        default: // $E000-$FFFF
            if (slot == 3) {
                state_.chip_port = val;
                state_.chip_address = val & 0x7F;
                break;
            }
            if (slot == 0) {
                catch_up_audio(emu_device_time());
                state_.sound_disabled = (val & 0x40) != 0;
            }
            set_prg_bank_index(slot, val & 0x3F);
            break;
        }
    }

    void on_deadline() override
    {
        catch_up_irq();
        schedule_irq();
    }

    bool has_expansion_audio() const override
    {
        return has_sound();
    }

    // Bytes 0, 2 and 4 of a channel hold its frequency, 1, 3 and 5 its phase, whose top byte is the
    // position in the wave. 4 has the wave's length too, 6 its start and 7 the volume.
    MITE_NEVER_INLINE void catch_up_audio(u32 time) override
    {
        if ((s32)(time - state_.audio_time) < 0) {
            return;
        }
        if (state_.sound_disabled || !has_sound()) {
            state_.audio_time = time + 1;
            return;
        }

        u8* ram = chip_ram_;
        u8 count = channel_count();
        s32 weight = FULL_WEIGHT / count;
        u32 period = CHANNEL_CYCLES * count;
        u32 audio_time = state_.audio_time;
        s32 level = audio_level_;
        do {
            s32 sum = 0;
            u8* ch = ram + 0x80;
            for (u8 i = 0; i < count; i++) {
                ch -= 8;
                u32 phase = ch[1] | (ch[3] << 8) | ((u32)ch[5] << 16);
                u32 frequency = ch[0] | (ch[2] << 8) | ((u32)(ch[4] & 0x03) << 16);
                u32 length = (u32)(256 - (ch[4] & 0xFC)) << 16;
                phase += frequency;
                while (phase >= length) {
                    phase -= length;
                }
                ch[1] = (u8)phase;
                ch[3] = (u8)(phase >> 8);
                ch[5] = (u8)(phase >> 16);
                sum += channel_output(ch);
            }
            s32 new_level = (sum * weight) >> 4;
            if (new_level != level) {
                apu_add_expansion_delta(audio_time, new_level - level);
                level = new_level;
            }
            audio_time += period;
        } while ((s32)(time - audio_time) >= 0);
        state_.audio_time = audio_time;
        audio_level_ = level;
    }

    s32 resync_audio(u32 time) override
    {
        s32 sum = 0;
        u8 count = channel_count();
        for (u8 i = 1; i <= count; i++) {
            sum += channel_output(chip_ram_ + 0x80 - i * 8);
        }
        audio_level_ = (sum * (FULL_WEIGHT / count)) >> 4;
        return audio_level_;
    }

    void pause(u32 cycles) override
    {
        state_.irq_time += cycles;
        state_.audio_time += cycles;
    }

    Span<byte> state() override
    {
        return state_bytes(state_);
    }

    MITE_COLD void on_state_loaded() override
    {
        for (u8 i = 0; i < 2; i++) {
            if (state_.rom_pages[i] != NO_ROM_PAGE) {
                load_rom_page(i, state_.rom_pages[i]);
            }
        }
    }

    MITE_NEVER_INLINE static void load_rom_page(u8 i, u8 page)
    {
        memcpy(vram_data + 2_KiB + i * 1_KiB, cart.chr_rom + ((page % cart.chr_rom_bank_count) << 10), 1_KiB);
    }

    // A page holding a wanted ROM nametable stays. With more than two wanted at once, which games
    // pass through while writing the registers one by one, the rest show the first page.
    MITE_NEVER_INLINE void apply_nametables()
    {
        if (cart.chr_rom == nullptr || cart.default_nametable_layout == NAMETABLE_LAYOUT_FOUR_SCREEN) {
            // no ROM to copy, or those pages are nametable RAM on this board
            NametableLayout layout = 0;
            for (u8 slot = 0; slot < 4; slot++) {
                layout |= (state_.nametables[slot] & 0x01) << (slot * 2);
            }
            emu_set_nametable_layout(layout);
            return;
        }

        const u8* wanted = state_.nametables;
        u8* held = state_.rom_pages;
        NametableLayout layout = 0;
        for (u8 slot = 0; slot < 4; slot++) {
            u8 val = wanted[slot];
            u8 page = val & 0x01;
            if (val < 0xE0) {
                u8 i = (held[1] == val) ? 1 : 0;
                if (held[i] != val) {
                    for (u8 candidate = 0; candidate < 2; candidate++) {
                        u8 old = held[candidate];
                        if (old == NO_ROM_PAGE || (old != wanted[0] && old != wanted[1] && old != wanted[2] && old != wanted[3])) {
                            ppu_vram_bank_will_change(); // what was drawn so far saw the old page
                            load_rom_page(candidate, val);
                            held[candidate] = val;
                            i = candidate;
                            break;
                        }
                    }
                }
                page = 2 + i;
            }
            layout |= page << (slot * 2);
        }
        emu_set_nametable_layout(layout);
    }

    // the carts without sound save in the chip's RAM, which mustn't change on its own
    static bool has_sound()
    {
        return cart.submapper != 1 && cart.submapper != 2;
    }

    u8 channel_count() const
    {
        return ((chip_ram_[0x7F] >> 4) & 0x07) + 1;
    }

    MITE_ALWAYS_INLINE s32 channel_output(const u8* ch) const
    {
        u8 position = ch[5] + ch[6]; // in 4-bit samples, wrapping
        u8 sample = (chip_ram_[position >> 1] >> ((position & 0x01) * 4)) & 0x0F;
        return (sample - 8) * (ch[7] & 0x0F);
    }

    void advance_chip_address()
    {
        if ((state_.chip_port & 0x80) && state_.chip_address != 0x7F) {
            state_.chip_address++;
        }
    }

    // The counter isn't stepped: it's brought up to date when it's read or written, and at the deadline
    // where it ends. It stays at the end until a write gives it another value.
    MITE_NEVER_INLINE void catch_up_irq()
    {
        u32 now = emu_device_time();
        u32 cycles = now - state_.irq_time;
        state_.irq_time = now;
        u16 count = state_.irq_counter & IRQ_COUNTER_END;
        if (!(state_.irq_counter & IRQ_ENABLED) || count == IRQ_COUNTER_END) {
            return;
        }
        if ((u32)(IRQ_COUNTER_END - count) <= cycles) {
            state_.irq_counter |= IRQ_COUNTER_END;
            emu_add_irq_source(IRQ_SOURCE_EXTERNAL);
        } else {
            state_.irq_counter += (u16)cycles;
        }
    }

    MITE_NEVER_INLINE void schedule_irq() const
    {
        u16 count = state_.irq_counter & IRQ_COUNTER_END;
        if ((state_.irq_counter & IRQ_ENABLED) && count != IRQ_COUNTER_END) {
            emu_set_mapper_deadline(state_.irq_time + (IRQ_COUNTER_END - count));
        } else {
            emu_set_mapper_deadline(std::nullopt);
        }
    }

    MITE_NEVER_INLINE void write_irq_counter(u16 value)
    {
        catch_up_irq();
        state_.irq_counter = value;
        emu_remove_irq_source(IRQ_SOURCE_EXTERNAL);
        schedule_irq();
    }

    // saved as a whole
    struct State final
    {
        u32 irq_time; // when irq_counter was last brought up to date
        u32 audio_time; // of the next update
        u16 irq_counter; // and IRQ_ENABLED
        u8 chip_port; // $F800: write protects and auto-increment
        u8 chip_address;
        u8 nametables[4]; // the registers
        u8 rom_pages[2]; // the CHR ROM page in each read-only page
        bool sound_disabled;
        u8 padding_; // saved
    };

    State state_ = {};
    u8* chip_ram_ = nullptr; // not saved
    s32 audio_level_ = 0; // not saved: rebuilt by resync_audio()
};

} // namespace mite
