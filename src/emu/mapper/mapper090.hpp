#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/mapper.hpp>
#include <emu/nametable_layout.hpp>
#include <emu/ppu_mapper.hpp>
#include <cstring>

namespace mite {

// J.Y. Company ASIC. On mapper 90's boards, a jumper inhibits ROM nametables and extended mirroring. Mappers 35 (with
// PRG RAM) and 211 are duplicates of 209, the latter from before extended mirroring was understood.
//
// As the PPU reads nametables from RAM, ROM nametables are copied to the read-only pages after nametable RAM. With more
// than two different pages wanted at once, those of the nametables whose banks were written last get them, and the
// others show one of them: Shin Samurai Spirits 2 leaves its menus' page on a nametable that its fights don't show.
// Writes to a ROM nametable reach the page of nametable RAM that it would show otherwise.
//
// Not emulated: the outer PRG bank, the $6000 window, CHR write protection, the accumulator, the IRQ's CPU sources and
// its unknown mode.
class Mapper90 final : public Mapper
{
public:
    static constexpr MapperFamily FAMILY = MAPPER_FAMILY_JY;
    static constexpr u8 STATE_VERSION = 1;

private:
    // the sprites' first pattern fetch, where a scanline's IRQ clocks are counted at once
    static constexpr u16 IRQ_COUNTER_DOT = 261;

    // $C001
    static constexpr u8 IRQ_SOURCE_MASK = 0x03;
    static constexpr u8 IRQ_SOURCE_PPU_A12 = 0x01;
    static constexpr u8 IRQ_SOURCE_PPU_READS = 0x02;
    static constexpr u8 IRQ_PRESCALER_MASK_7 = 0x04;
    static constexpr u8 IRQ_DIRECTION_MASK = 0xC0;
    static constexpr u8 IRQ_COUNT_UP = 0x40;
    static constexpr u8 IRQ_COUNT_DOWN = 0x80;

    // $D000
    static constexpr u8 PRG_MODE_MASK = 0x03;
    static constexpr u8 PRG_MODE_8_KIB_REVERSED = 0x03;
    static constexpr u8 PRG_LAST_SWITCHABLE = 0x04;
    static constexpr u8 CHR_MODE_MASK = 0x18;
    static constexpr u8 CHR_MODE_4_KIB = 0x08;
    static constexpr u8 ROM_NAMETABLES = 0x20;
    static constexpr u8 ROM_NAMETABLES_ONLY = 0x40;

    // $D001
    static constexpr u8 EXTENDED_MIRRORING = 0x08;

    // $D002, and $B000-$B003: a nametable is in ROM where they differ
    static constexpr u8 ROM_NAMETABLE_SELECT = 0x80;

    // $D003
    static constexpr u8 CHR_OUTER_512_KIB = 0x20;
    static constexpr u8 CHR_LATCH_ENABLED = 0x80;

    static constexpr u16 RAM_NAMETABLE = UINT16_MAX;

    MITE_COLD void hard_reset() override
    {
        state_ = {};
        state_.nametable_order = 0xE4; // 0, 1, 2, 3
        apply_prg_banks();
        apply_chr_banks();
        load_rom_pages();
        apply_nametable_writes();
    }

    // pool_layout() gives these mappers the read-only pages
    static bool has_rom_nametables()
    {
        return cart.mapper_id != 90 && cart.chr_rom != nullptr;
    }

    u8 mem_read_low_range(u16 addr) override
    {
        if (addr < 0x5000) {
            return open_bus_read(addr);
        }

        switch (addr & 0xF803) {
        case 0x5800: // product, low byte
            return (u8)(state_.multiplicand * state_.multiplier);
        case 0x5801: // product, high byte
            return (u8)((state_.multiplicand * state_.multiplier) >> 8);
        case 0x5803:
            return state_.test_register;
        default: // $5000 (solder pads, none), the accumulator
            return 0;
        }
    }

    void mem_write_low_range(u16 addr, u8 val) override
    {
        if (0x6000 <= addr) {
            Mapper::mem_write_low_range(addr, val);
            return;
        }
        switch (addr & 0xF803) {
        case 0x5800:
            state_.multiplicand = val;
            break;
        case 0x5801:
            state_.multiplier = val;
            break;
        case 0x5803: // also resets the accumulator
            state_.test_register = val;
            break;
        default:
            break;
        }
    }

    void mem_write(u16 addr, u8 val) override
    {
        // the registers ignore $x800-$xFFF, except the IRQ's
        if ((addr & 0x0800) && (addr & 0xF000) != 0xC000) {
            return;
        }

        switch (addr >> 12) {
        case 0x8:
            state_.prg_banks[addr & 0x03] = val;
            apply_prg_banks();
            break;
        case 0x9:
            state_.chr_banks_low[addr & 0x07] = val;
            apply_chr_banks();
            break;
        case 0xA:
            state_.chr_banks_high[addr & 0x07] = val;
            apply_chr_banks();
            break;
        case 0xB:
            if (cart.mapper_id != 90) {
                write_nametable_bank(addr & 0x07, val);
            }
            break;
        case 0xC:
            write_irq_register(addr & 0x07, val);
            break;
        case 0xD:
            write_mode_register(addr & 0x03, val);
            break;
        default:
            break;
        }
    }

    void update_scanline_counter() override
    {
        switch (state_.irq_mode & IRQ_SOURCE_MASK) {
        case IRQ_SOURCE_PPU_A12: {
            // A12 rises with each pattern fetch from $1000 after a nametable fetch: the sprites' 8 (8x16 sprites are
            // taken as fetched from there, as empty slots are) and the background's 34
            u8 ctrl = ppu_ctrl_reg();
            clock_irq_counter(((ctrl & 0x28) ? 8 : 0) + ((ctrl & 0x10) ? 34 : 0));
            break;
        }
        case IRQ_SOURCE_PPU_READS:
            clock_irq_counter(170); // one every two dots
            break;
        default:
            break;
        }
    }

    void on_ppu_a12_rise() override
    {
        if ((state_.irq_mode & IRQ_SOURCE_MASK) == IRQ_SOURCE_PPU_A12) {
            clock_irq_counter(1);
        }
    }

    // MMC4-like, in the 4 KiB CHR mode
    bool has_chr_latch() const override
    {
        return (state_.mode & CHR_MODE_MASK) == CHR_MODE_4_KIB && (state_.outer_bank & CHR_LATCH_ENABLED);
    }

    // any row of the high plane of tile $FD or $FE, as on MMC4
    bool latch_chr_banks(u16 addr) override
    {
        u8 bit = 0x02 << ((addr >> 10) & 0x04);
        u8 latches = ((addr & 0xF0) == 0xE0) ? (state_.chr_latches | bit) : (state_.chr_latches & ~bit);
        if (!(addr & 0x08) || state_.chr_latches == latches) {
            return false;
        }
        state_.chr_latches = latches;
        apply_chr_banks();
        return true;
    }

    Span<byte> state() override
    {
        return state_bytes(state_);
    }

    MITE_COLD void on_state_loaded() override
    {
        load_rom_pages();
        apply_nametable_writes();
    }

    // In 32, 16 or 8 KiB banks ($D000 bits 0-1), from the registers of their last 8 KiB, where $8003 may be replaced by
    // the ROM's last bank. The second 8 KiB mode reverses the registers' bits 0-6.
    MITE_NEVER_INLINE void apply_prg_banks() const
    {
        u8 prg_mode = state_.mode & PRG_MODE_MASK;
        u8 size_bits = (prg_mode < 2) ? 2 - prg_mode : 0;
        u8 offset_mask = (1 << size_bits) - 1;
        u8 indices[4];
        for (u8 slot = 0; slot < 4; slot++) {
            u8 reg = slot | offset_mask;
            u8 bank = state_.prg_banks[reg];
            if (prg_mode == PRG_MODE_8_KIB_REVERSED) {
                bank = (bank & 0x88) | (bank & 0x01) << 6 | (bank & 0x02) << 4 | (bank & 0x04) << 2 |
                    (bank & 0x10) >> 2 | (bank & 0x20) >> 4 | (bank & 0x40) >> 6;
            }
            if (reg == 3 && !(state_.mode & PRG_LAST_SWITCHABLE)) {
                bank = (cart.prg_rom_bank_count - 1) >> size_bits;
            }
            indices[slot] = (bank << size_bits) | (slot & offset_mask);
        }
        set_prg_bank_index(indices[0], indices[1], indices[2], indices[3]);
    }

    // In 8, 4, 2 or 1 KiB banks ($D000 bits 3-4), from the registers of their first 1 KiB, within the outer bank. With
    // the latch, a 4 KiB bank comes from the register after it instead when tile $FE was read last.
    MITE_NEVER_INLINE void apply_chr_banks() const
    {
        u8 outer = state_.outer_bank;
        u16 window_mask = (outer & CHR_OUTER_512_KIB) ? 0x1FF : 0x0FF;
        u16 outer_bits = ((outer & 0x18) << 6) | ((outer & CHR_OUTER_512_KIB) ? 0 : (outer & 0x01) << 8);
        u8 size_bits = 3 - ((state_.mode >> 3) & 0x03);
        u8 offset_mask = (1 << size_bits) - 1;
        u8 latches = has_chr_latch() ? state_.chr_latches : 0;
        bool changed = false;
        for (u8 slot = 0; slot < 8; slot++) {
            u8 reg = (slot & ~offset_mask) | ((latches >> (slot & 0x04)) & 0x02);
            u16 bank = (state_.chr_banks_low[reg] | (state_.chr_banks_high[reg] << 8)) << size_bits;
            u16 index = ((bank | (slot & offset_mask)) & window_mask) | outer_bits;
            changed |= mem_banks.chr[slot].index != index;
            mem_banks.chr[slot].index = index;
        }
        if (changed) {
            update_chr_bank_pointers();
        }
    }

    MITE_COLD void write_nametable_bank(u8 reg, u8 val)
    {
        state_.nametable_banks[reg] = val;

        // the nametable moves to the front of the order
        u8 nametable = reg & 0x03;
        u8 order = state_.nametable_order;
        u8 shift = 0;
        while (((order >> shift) & 0x03) != nametable) {
            shift += 2;
        }
        u8 before = order & ((1 << shift) - 1);
        state_.nametable_order = (u8)((order & ~((4 << shift) - 1)) | (before << 2) | nametable);

        apply_nametable_writes();
        apply_nametables();
    }

    // the page of nametable RAM that bit 0 of the low bank register picks
    void apply_nametable_writes() const
    {
        NametableLayout layout = 0;
        for (u8 i = 0; i < 4; i++) {
            layout |= (state_.nametable_banks[i] & 0x01) << (i * 2);
        }
        vram_write_layout = layout;
    }

    // The 2-bit mirroring of $D001, or per nametable, a page of nametable RAM from bit 0 of its low bank register
    // (extended mirroring), or a page of CHR ROM from its bank registers.
    MITE_COLD void apply_nametables()
    {
        u8 mode = state_.mode;
        bool rom = (mode & ROM_NAMETABLES) && has_rom_nametables();
        if (cart.mapper_id == 90 || !(rom || (state_.mirroring & EXTENDED_MIRRORING))) {
            emu_set_nametable_layout(NAMETABLE_LAYOUTS[(state_.mirroring & 0x03) ^ 0x02]);
            return;
        }

        const u8* banks = state_.nametable_banks;
        u16 pages[4];
        for (u8 i = 0; i < 4; i++) {
            bool in_rom = rom && ((mode & ROM_NAMETABLES_ONLY) || ((banks[i] ^ state_.rom_nametable_select) & ROM_NAMETABLE_SELECT));
            pages[i] = in_rom ? (banks[i] | banks[i + 4] << 8) % cart.chr_rom_bank_count : RAM_NAMETABLE;
        }

        // the first two different pages in the order stay in the read-only pages or replace the others
        u16 wanted[2] = {RAM_NAMETABLE, RAM_NAMETABLE};
        for (u8 shift = 0, count = 0; shift < 8 && count < 2; shift += 2) {
            u16 page = pages[(state_.nametable_order >> shift) & 0x03];
            if (page != RAM_NAMETABLE && page != wanted[0]) {
                wanted[count++] = page;
            }
        }
        u16* held = state_.rom_pages;
        for (u16 page : wanted) {
            if (page != RAM_NAMETABLE && page != held[0] && page != held[1]) {
                u8 i = (held[0] == wanted[0] || held[0] == wanted[1]) ? 1 : 0;
                ppu_vram_bank_will_change(); // what was drawn so far saw the old page
                held[i] = page;
                load_rom_page(i);
            }
        }

        NametableLayout layout = 0;
        for (u8 i = 0; i < 4; i++) {
            u8 page = (pages[i] == RAM_NAMETABLE) ? (banks[i] & 0x01) : 2 + (held[1] == pages[i]);
            layout |= page << (i * 2);
        }
        emu_set_nametable_layout(layout);
    }

    MITE_NEVER_INLINE void load_rom_page(u8 i) const
    {
        memcpy(vram_data + 2_KiB + i * 1_KiB, cart.chr_rom + (state_.rom_pages[i] << 10), 1_KiB);
    }

    MITE_COLD void load_rom_pages() const
    {
        if (has_rom_nametables()) {
            load_rom_page(0);
            load_rom_page(1);
        }
    }

    void write_mode_register(u8 reg, u8 val)
    {
        switch (reg) {
        case 0:
            state_.mode = val;
            apply_prg_banks();
            apply_chr_banks();
            if (cart.mapper_id != 90) {
                apply_nametables();
            }
            ppu_update_chr_latch();
            break;
        case 1:
            state_.mirroring = val;
            apply_nametables();
            break;
        case 2: // also CHR write protection
            state_.rom_nametable_select = val;
            if (cart.mapper_id != 90) {
                apply_nametables();
            }
            break;
        default:
            state_.outer_bank = val;
            apply_chr_banks();
            ppu_update_chr_latch();
            break;
        }
    }

    void write_irq_register(u8 reg, u8 val)
    {
        switch (reg) {
        case 0:
            set_irq_enabled(val & 0x01);
            break;
        case 1:
            state_.irq_mode = val;
            ppu_set_scanline_counter_dot(IRQ_COUNTER_DOT);
            break;
        case 2:
            set_irq_enabled(false);
            break;
        case 3:
            set_irq_enabled(true);
            break;
        case 4:
            state_.irq_prescaler = val ^ state_.irq_xor;
            break;
        case 5:
            state_.irq_counter = val ^ state_.irq_xor;
            break;
        case 6:
            state_.irq_xor = val;
            break;
        default: // unknown mode
            break;
        }
    }

    void set_irq_enabled(bool enabled)
    {
        state_.irq_enabled = enabled;
        if (!enabled) {
            state_.irq_prescaler = 0;
            emu_remove_irq_source(IRQ_SOURCE_EXTERNAL); // IRQ acknowledged
        }
    }

    // The prescaler's masked bits wrap from the mask to 0 counting up, or from 0 to the mask counting down, clocking
    // the counter, which raises the IRQ as it wraps likewise. Counting down is counting up on the complements.
    MITE_NEVER_INLINE void clock_irq_counter(u8 clocks)
    {
        u8 direction = state_.irq_mode & IRQ_DIRECTION_MASK;
        if (!state_.irq_enabled || (direction != IRQ_COUNT_UP && direction != IRQ_COUNT_DOWN)) {
            return;
        }

        u8 flip = (direction == IRQ_COUNT_DOWN) ? 0xFF : 0x00;
        u8 mask_bits = (state_.irq_mode & IRQ_PRESCALER_MASK_7) ? 3 : 8;
        u8 mask = (1 << mask_bits) - 1;
        u8 prescaler = state_.irq_prescaler ^ flip;
        u16 steps = (prescaler & mask) + clocks;
        state_.irq_prescaler = ((prescaler & ~mask) | (steps & mask)) ^ flip;

        u16 counter = (state_.irq_counter ^ flip) + (steps >> mask_bits);
        state_.irq_counter = (u8)counter ^ flip;
        if (counter > 0xFF) {
            emu_add_irq_source(IRQ_SOURCE_EXTERNAL);
        }
    }

    // saved as a whole
    struct State final
    {
        u16 rom_pages[2]; // the CHR ROM page in each read-only page
        u8 chr_banks_low[8]; // $9000-$9007
        u8 chr_banks_high[8]; // $A000-$A007
        u8 nametable_banks[8]; // $B000-$B007: low bytes, then high bytes
        u8 prg_banks[4]; // $8000-$8003
        u8 mode; // $D000
        u8 mirroring; // $D001
        u8 rom_nametable_select; // $D002
        u8 outer_bank; // $D003
        u8 irq_mode; // $C001
        u8 irq_xor; // $C006
        u8 irq_prescaler;
        u8 irq_counter;
        bool irq_enabled;
        u8 chr_latches; // bit 1 for $0000-$0FFF, bit 5 for $1000-$1FFF: set by tile $FE, cleared by $FD
        u8 nametable_order; // 2 bits each from the lowest, the one whose bank was written last first
        u8 multiplicand; // $5800
        u8 multiplier; // $5801
        u8 test_register; // $5803
    };

    State state_ = {};
};

using Mapper35 = Mapper90;
using Mapper209 = Mapper90;
using Mapper211 = Mapper90;

} // namespace mite
