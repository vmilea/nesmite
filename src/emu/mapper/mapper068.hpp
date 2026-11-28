#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/mapper.hpp>
#include <emu/nametable_layout.hpp>
#include <emu/ppu_mapper.hpp>
#include <cstring>

namespace mite {

// Sunsoft-4. Nametables can come from CHR ROM (After Burner's sea): as the PPU reads them from RAM, the two selected
// pages are copied to the read-only pages after nametable RAM.
//
// Nantettatte!! Baseball (submapper 1) takes an add-on cassette, whose ROM follows the cart's in the file. It answers
// for a while after each write to $6000-$7FFF with PRG RAM disabled, and the game checks that it stops by reading a
// signature from it. On the board it then reads as open bus, which $8000-$BFFF can't do here: the cart's own ROM is
// shown instead, which doesn't hold the signature either.
class Mapper68 final : public Mapper
{
public:
    static constexpr MapperFamily FAMILY = MAPPER_FAMILY_BANK_REGS;

private:
    static constexpr u8 SUBMAPPER_NANTETTATTE = 1;
    static constexpr u8 CART_BANK_COUNT = 8; // on Nantettatte!! Baseball, before the add-on's
    static constexpr u32 ADDON_CYCLES = 1024 * 105;

    MITE_COLD void hard_reset() override
    {
        state_ = {};
        set_prg_bank_index(1, (has_addon() ? CART_BANK_COUNT : cart.prg_rom_bank_count) - 1);
        set_prg_r_bank_kind(BANK_BINDING_DISCONNECTED);
    }

    static bool has_addon()
    {
        return cart.submapper == SUBMAPPER_NANTETTATTE && CART_BANK_COUNT < cart.prg_rom_bank_count;
    }

    void mem_write_low_range(u16 addr, u8 val) override
    {
        if (0x6000 <= addr && mem_banks.prg_r.kind == BANK_BINDING_DISCONNECTED && has_addon()) {
            state_.addon_answers = true;
            emu_set_mapper_deadline(emu.cpu_time + ADDON_CYCLES);
            apply_prg_bank();
        }
        Mapper::mem_write_low_range(addr, val);
    }

    void mem_write(u16 addr, u8 val) override
    {
        u8 reg = addr >> 12;
        switch (reg) {
        case 0xC:
        case 0xD: {
            u8 i = reg - 0xC;
            u8 page = val & 0x7F;
            if (state_.rom_pages[i] != page) {
                state_.rom_pages[i] = page;
                if (state_.rom_nametables) {
                    ppu_vram_bank_will_change(); // what was drawn so far saw the old page
                    load_rom_page(i);
                }
            }
            break;
        }
        case 0xE: {
            bool rom_nametables = (val & 0x10) != 0;
            if (rom_nametables && !state_.rom_nametables) {
                load_rom_pages();
            }
            state_.rom_nametables = rom_nametables;
            NametableLayout layout = NAMETABLE_LAYOUTS[(val & 0x03) ^ 0x02];
            emu_set_nametable_layout(rom_nametables ? (layout | 0xAA) : layout); // pages 2 and 3
            break;
        }
        case 0xF:
            state_.prg_bank = val & 0x0F;
            apply_prg_bank();
            set_prg_r_bank_kind((val & 0x10) ? BANK_BINDING_RAM : BANK_BINDING_DISCONNECTED);
            break;
        default: // $8000-$BFFF
            set_chr_bank_index(reg - 0x8, val);
            break;
        }
    }

    void on_deadline() override
    {
        state_.addon_answers = false;
        apply_prg_bank();
    }

    // The game counts the cycles its code takes, so unlike the devices' time, this one doesn't stand
    // still. A deadline can't be now, so one due now comes a cycle late.
    void pause(u32 cycles) override
    {
        if (state_.addon_answers) {
            u32 deadline = emu.mapper_deadline - cycles;
            emu_set_mapper_deadline((s32)(deadline - emu.cpu_time) > 0 ? deadline : emu.cpu_time + 1);
        }
    }

    MITE_NEVER_INLINE void apply_prg_bank() const
    {
        u8 bank = state_.prg_bank;
        if (cart.submapper == SUBMAPPER_NANTETTATTE) {
            bool from_addon = !(bank & CART_BANK_COUNT) && state_.addon_answers;
            bank &= CART_BANK_COUNT - 1;
            if (from_addon) {
                bank = CART_BANK_COUNT + bank % (cart.prg_rom_bank_count - CART_BANK_COUNT);
            }
        }
        set_prg_bank_index(0, bank);
    }

    // bit 7 of the page is always set
    MITE_NEVER_INLINE void load_rom_page(u8 i) const
    {
        u32 page = (state_.rom_pages[i] | 0x80u) % (cart.chr_rom_size >> 10);
        memcpy(vram_data + 2_KiB + i * 1_KiB, cart.chr_rom + (page << 10), 1_KiB);
    }

    MITE_NEVER_INLINE void load_rom_pages() const
    {
        load_rom_page(0);
        load_rom_page(1);
    }

    Span<byte> state() override
    {
        return state_bytes(state_);
    }

    MITE_COLD void on_state_loaded() override
    {
        if (state_.rom_nametables) {
            load_rom_pages();
        }
    }

    // saved as a whole
    struct State final
    {
        u8 rom_pages[2]; // the registers
        u8 prg_bank; // the register's bank bits, as an add-on's bank can't be told from the bank in mem_banks
        bool rom_nametables;
        bool addon_answers;
    };

    State state_ = {};
};

} // namespace mite
