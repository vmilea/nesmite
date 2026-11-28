#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/mapper.hpp>
#include <emu/ppu_mapper.hpp>

namespace mite {

// how the board wires the MMC3
enum Mmc3Board : u8
{
    MMC3_BOARD_TXROM, // mapper 4
    MMC3_BOARD_TC0690, // mapper 48
    MMC3_BOARD_TXSROM, // mapper 118
    MMC3_BOARD_197, // CHR banks set together, like the next boards' (see apply_chr_banks())
    // with CHR RAM besides the CHR ROM (see chr_ram_banks())
    MMC3_BOARD_TQROM, // mapper 119
    MMC3_BOARD_74,
    MMC3_BOARD_191,
    MMC3_BOARD_192, // Waixing FS308
    MMC3_BOARD_195, // Waixing FS303
    // with outer banks instead (outer_prg_bank(), outer_chr_bank()), in MAPPER_FAMILY_MMC3_OUTER
    MMC3_BOARD_QJ, // mapper 47
    MMC3_BOARD_115,
    MMC3_BOARD_215,
    MMC3_BOARD_189,
    MMC3_BOARD_196, // mapper 189's banks
    MMC3_BOARD_121,
    // and the older MMC3's IRQ (see has_old_irq())
    MMC3_BOARD_AA6023, // mapper 268
    MMC3_BOARD_114, // mapper 115's banks
};

inline constexpr u16 MMC3_PRERENDER_TRIGGER_DOT = 5;

// This is an approximation from the pattern tables in PPUCTRL, updated when they change. Timing
// will be incorrect if a game has sprite and background tiles in the same pattern table.
// Returns the dot of the visible scanlines.
MITE_ALWAYS_INLINE u16 set_mmc3_trigger_dots()
{
    bool swapped_sprites_and_background = (ppu_ctrl_reg() & 0x18) == 0x10;
    u16 dot = swapped_sprites_and_background ? 325 : 261;
    // With those, the background's first pattern fetch on the pre-render scanline raises A12 after
    // it stayed low through vblank, for an extra clock.
    ppu_set_scanline_counter_dot(dot, swapped_sprites_and_background ? MMC3_PRERENDER_TRIGGER_DOT : UINT16_MAX);
    return dot;
}

// The board is checked at run time: a copy of the code per board cost ~1 KiB each. The boards with
// outer banks have a copy of their own, in their family, as both kinds don't fit in one mapper slot.
template <MapperFamily F>
class Mmc3Mapper : public Mapper
{
    static_assert(F == MAPPER_FAMILY_MMC3 || F == MAPPER_FAMILY_MMC3_OUTER);

public:
    static constexpr MapperFamily FAMILY = F;
    static constexpr u8 STATE_VERSION = 1;

    explicit Mmc3Mapper(Mmc3Board board)
        : board_(board)
    {
        MITE_ASSERT((board >= MMC3_BOARD_QJ) == OUTER);
    }

protected:
    static constexpr bool OUTER = F == MAPPER_FAMILY_MMC3_OUTER; // QJ and after

    void update_scanline_counter() override
    {
        MITE_ASSERT(emu.dot == state_.trigger_dot || (emu.scan_y == 261 && emu.dot == MMC3_PRERENDER_TRIGGER_DOT));

        clock_scanline_counter();
    }

    void on_ppu_a12_rise() override
    {
        clock_scanline_counter();
    }

    void on_ppu_ctrl_change(u8 ctrl) override
    {
        if (state_.trigger_dot != UINT16_MAX) { // counting since the first latch write
            update_trigger_dots();
        }
    }

    void clock_scanline_counter()
    {
        u8 counter = state_.scanline_counter;
        if (counter == 0 || state_.reload) {
            state_.scanline_counter = state_.latch;
        } else {
            state_.scanline_counter--;
        }
        if (state_.scanline_counter == 0 && state_.irq) {
            if (!OUTER && board_ == MMC3_BOARD_TC0690) {
                // The board's delay isn't documented: Mesen's values, which the games confirm. 6 keeps The Jetsons (submapper 1) still, Flintstones and Captain Saver need ~22.
                emu_set_mapper_deadline(emu_device_time() + (cart.submapper == 1 ? 6 : 22));
            } else if (!has_old_irq() || counter != 0 || state_.reload) {
                emu_add_irq_source(IRQ_SOURCE_EXTERNAL);
            }
        }
        state_.reload = 0;
    }

    // MMC6 (mapper 4's submapper 1), the older MMC3 (submapper 4) and some clones don't raise an IRQ
    // when the counter reloads with 0 from 0
    bool has_old_irq() const
    {
        return (OUTER && board_ >= MMC3_BOARD_AA6023) || mmc3_submapper() == 1 || mmc3_submapper() == 4;
    }

    // other boards' submappers mean something else
    u8 mmc3_submapper() const
    {
        return !OUTER && board_ == MMC3_BOARD_TXROM ? cart.submapper : 0;
    }

    Span<byte> state() override
    {
        return state_bytes(state_);
    }

    void set_irq_latch(u8 val)
    {
        state_.latch = val;
        update_trigger_dots();
    }

    MITE_NEVER_INLINE void update_trigger_dots()
    {
        if (mmc3_submapper() == 3) {
            // MC-ACC: "IRQ is being asserted on the falling edge of A12 instead of the
            //          rising edge, so it occurs 4 PPU cycles later compared to MMC3."
            state_.trigger_dot = 265;
            ppu_set_scanline_counter_dot(state_.trigger_dot);
        } else {
            state_.trigger_dot = set_mmc3_trigger_dots();
        }
    }

    // saved as a whole
    struct State final
    {
        u8 banks[8];
        u8 bits;
        u8 irq;
        u8 scanline_counter;
        u8 latch;
        u8 reload; // $C001 written since the last clock
        u8 prg_ram_control; // $A001
        u16 trigger_dot;
        // the board's own: outer banks (QJ and after), mapper 121's protection, where the RAM is (FS303)
        u8 board_regs[OUTER ? 6 : 4];
    };

    MITE_COLD void hard_reset() override
    {
        // Some games on MMC3 clones never set their CHR banks, and need these (Fengchen Yixialu).
        state_ = {.banks = {0, 2, 4, 5, 6, 7, 0, 1}, .trigger_dot = UINT16_MAX};
        if (!OUTER && board_ == MMC3_BOARD_195) {
            state_.board_regs[0] = 0x80; // RAM at banks $28-$2B
        }

        apply_chr_banks();
        apply_prg_banks();
    }

    MITE_NEVER_INLINE void mem_write(u16 addr, u8 val) override
    {
        if (addr < 0xA000) [[likely]] { // bank select / bank data
            if (addr & 1) {
                u8 index = state_.bits & 0x07;
                state_.banks[index] = val;
                if (index < 6) {
                    if (!OUTER && board_ >= MMC3_BOARD_197) {
                        apply_chr_banks(); // 197's wiring, the RAM's banks
                    } else {
                        apply_chr_bank(index);
                    }
                } else {
                    apply_prg_bank(index);
                }
            } else {
                u8 toggled_bits = state_.bits ^ val;
                state_.bits = val;
                if (toggled_bits & 0xC0) [[unlikely]] {
                    if (toggled_bits & 0x80) {
                        apply_chr_banks();
                    }
                    if (toggled_bits & 0x40) {
                        apply_prg_banks();
                    }
                }
            }
            return;
        }

        switch (addr >> 13) {
        case 5: // nametable arrangement / PRG RAM protect
            if (addr & 0x01) {
                state_.prg_ram_control = val; // QJ only, MMC6 games need the protection ignored
            } else if (OUTER || board_ != MMC3_BOARD_TXSROM) {
                emu_set_nametable_layout((val & 0x01) ? NAMETABLE_LAYOUT_H_MIRRORING : NAMETABLE_LAYOUT_V_MIRRORING);
            }
            break;
        case 6: // IRQ latch / reload
            if (addr & 0x01) {
                state_.reload = 1; // on the next clock
            } else {
                set_irq_latch(val);
            }
            break;
        case 7: // IRQ disable / enable
            state_.irq = addr & 0x01;
            if (!state_.irq) {
                emu_remove_irq_source(IRQ_SOURCE_EXTERNAL); // IRQ acknowledged
            }
            break;
        default:
            MITE_DEFAULT_UNREACHABLE;
        }
    }

    // Some clones scramble which register each address reaches and the bank select's index: modes 1-4
    // are mapper 215's, 5 is mapper 114's submapper 0 (submapper 1 has mode 4).
    MITE_NEVER_INLINE void write_scrambled(u16 addr, u8 val, u8 mode)
    {
        static constexpr u8 REGS[5][8] = {
            {3, 2, 0, 4, 1, 5, 6, 7},
            {0, 1, 2, 3, 4, 5, 6, 7},
            {5, 0, 1, 2, 3, 7, 6, 4},
            {3, 1, 0, 5, 2, 4, 6, 7},
            {3, 2, 0, 4, 1, 5, 6, 7},
        };
        static constexpr u8 INDICES[5][8] = {
            {0, 2, 6, 1, 7, 3, 4, 5},
            {0, 5, 4, 1, 7, 2, 6, 3},
            {0, 6, 3, 7, 5, 2, 4, 1},
            {0, 2, 5, 3, 6, 1, 7, 4},
            {0, 3, 1, 5, 6, 7, 2, 4},
        };
        if (mode != 0) {
            // registers numbered by A14, A13 and A0
            u8 reg = REGS[mode - 1][((addr >> 12) & 0x06) | (addr & 0x01)];
            addr = 0x8000 | ((reg & 0x06) << 12) | (reg & 0x01);
            if (reg == 0) {
                val = (val & 0xC0) | INDICES[mode - 1][val & 0x07];
            }
        }
        Mmc3Mapper::mem_write(addr, val);
    }

    MITE_NEVER_INLINE void apply_chr_banks() const
    {
        if (!OUTER && board_ == MMC3_BOARD_197) {
            // The MMC3 sees PPU A11 as its A10, and its A11 is grounded (submapper 0), tied high (1) or PPU
            // A11 too (2). Its banks reach CHR ROM from A11 up, so each one sets 2 KiB.
            const u8* regs = state_.banks;
            bool a11_high = cart.submapper == 1;
            bool a11_wired = cart.submapper == 2;
            u8 banks[4] = {
                u8(regs[a11_high] & ~0x01), // the MMC3's $0000 or $0800
                u8(regs[a11_high || a11_wired] | 0x01), // $0400 or $0C00
                regs[a11_high ? 4 : 2], // $1000 or $1800
                regs[a11_high || a11_wired ? 5 : 3], // $1400 or $1C00
            };
            if (state_.bits & 0x80) {
                std::swap(banks[0], banks[2]);
                std::swap(banks[1], banks[3]);
            }
            for (u8 slot = 0; slot < 8; slot++) {
                mem_banks.chr[slot].index = (banks[slot >> 1] << 1) | (slot & 0x01);
            }
            update_chr_bank_pointers();
            return;
        }
        // two 2 KiB banks, then four 1 KiB banks, or the other way round
        u8 swap = (state_.bits & 0x80) ? 4 : 0;
        bool has_chr_ram_banks = !OUTER && board_ >= MMC3_BOARD_TQROM;
        ChrRamBanks ram = has_chr_ram_banks ? chr_ram_banks() : ChrRamBanks{};
        auto bind_chr = [this, swap, has_chr_ram_banks, ram](u8 slot, u8 bank) {
            auto& binding = mem_banks.chr[slot ^ swap];
            binding.index = board_chr_bank(slot ^ swap, bank);
            if (has_chr_ram_banks) {
                binding.kind = (bank & ram.mask) == ram.match ? BANK_BINDING_RAM : BANK_BINDING_ROM;
            }
        };
        bind_chr(0, state_.banks[0] & ~0x01);
        bind_chr(1, state_.banks[0] | 0x01);
        bind_chr(2, state_.banks[1] & ~0x01);
        bind_chr(3, state_.banks[1] | 0x01);
        bind_chr(4, state_.banks[2]);
        bind_chr(5, state_.banks[3]);
        bind_chr(6, state_.banks[4]);
        bind_chr(7, state_.banks[5]);
        update_chr_bank_pointers();
        apply_board_nametables();
    }

    MITE_ALWAYS_INLINE void apply_chr_bank(u8 index) const
    {
        if (state_.bits & 0x80) [[unlikely]] {
            // four 1 KiB banks, then two 2 KiB banks
            switch (index) {
            case 0:
                set_chr_bank_index(4, board_chr_bank(4, state_.banks[0] & ~0x01), board_chr_bank(5, state_.banks[0] | 0x01));
                break;
            case 1:
                set_chr_bank_index(6, board_chr_bank(6, state_.banks[1] & ~0x01), board_chr_bank(7, state_.banks[1] | 0x01));
                break;
            case 2:
                set_chr_bank_index(0, board_chr_bank(0, state_.banks[2]));
                break;
            case 3:
                set_chr_bank_index(1, board_chr_bank(1, state_.banks[3]));
                break;
            case 4:
                set_chr_bank_index(2, board_chr_bank(2, state_.banks[4]));
                break;
            case 5:
                set_chr_bank_index(3, board_chr_bank(3, state_.banks[5]));
                break;
            default:
                MITE_DEFAULT_UNREACHABLE;
            }
        } else {
            // two 2 KiB banks, then four 1 KiB banks
            switch (index) {
            case 0:
                set_chr_bank_index(0, board_chr_bank(0, state_.banks[0] & ~0x01), board_chr_bank(1, state_.banks[0] | 0x01));
                break;
            case 1:
                set_chr_bank_index(2, board_chr_bank(2, state_.banks[1] & ~0x01), board_chr_bank(3, state_.banks[1] | 0x01));
                break;
            case 2:
                set_chr_bank_index(4, board_chr_bank(4, state_.banks[2]));
                break;
            case 3:
                set_chr_bank_index(5, board_chr_bank(5, state_.banks[3]));
                break;
            case 4:
                set_chr_bank_index(6, board_chr_bank(6, state_.banks[4]));
                break;
            case 5:
                set_chr_bank_index(7, board_chr_bank(7, state_.banks[5]));
                break;
            default:
                MITE_DEFAULT_UNREACHABLE;
            }
        }
        apply_board_nametables();
    }

    MITE_NEVER_INLINE void apply_prg_banks() const
    {
        mem_banks.prg[1].index = board_prg_bank(1, state_.banks[7]); // $A000-$BFFF switchable
        mem_banks.prg[3].index = board_prg_bank(3, 0xFF); // $E000-$FFFF fixed to last bank
        if (state_.bits & 0x40) [[unlikely]] {
            mem_banks.prg[0].index = board_prg_bank(0, 0xFE); // $8000-$9FFF fixed to second-last bank
            mem_banks.prg[2].index = board_prg_bank(2, state_.banks[6]); // $C000-$DFFF switchable
        } else {
            mem_banks.prg[0].index = board_prg_bank(0, state_.banks[6]); // $8000-$9FFF switchable
            mem_banks.prg[2].index = board_prg_bank(2, 0xFE); // $C000-$DFFF fixed to second-last bank
        }
        update_prg_bank_pointers();
    }

    MITE_ALWAYS_INLINE void apply_prg_bank(u8 index) const
    {
        if (index == 6) {
            if (state_.bits & 0x40) [[unlikely]] {
                set_prg_bank_index(2, board_prg_bank(2, state_.banks[6])); // $C000-$DFFF switchable
            } else {
                set_prg_bank_index(0, board_prg_bank(0, state_.banks[6])); // $8000-$9FFF switchable
            }
        } else {
            MITE_ASSERT(index == 7);
            set_prg_bank_index(1, board_prg_bank(1, state_.banks[7])); // $A000-$BFFF switchable
        }
    }

    // the bank at a slot (8 KiB at $8000-$FFFF, 1 KiB at $0000-$1FFF) for the MMC3's bank there
    u8 board_prg_bank(u8 slot, u8 bank) const
    {
        if constexpr (OUTER) {
            return outer_prg_bank(slot, bank);
        }
        return bank;
    }

    u16 board_chr_bank(u8 slot, u8 bank) const
    {
        if constexpr (OUTER) {
            return outer_chr_bank(slot, bank);
        }
        return bank;
    }

    MITE_NEVER_INLINE u8 outer_prg_bank(u8 slot, u8 bank) const
    {
        const u8* regs = state_.board_regs;
        switch (board_) {
        case MMC3_BOARD_QJ:
            return (bank & 0x0F) | (regs[0] << 4);
        case MMC3_BOARD_AA6023: {
            // Which bits come from the MMC3 rather than the offset. ROMs are under 2 MiB, so nothing
            // above A20 matters.
            u8 from_mmc3 = (0x3F | (regs[1] & 0x40) | ((regs[1] & 0x20) << 2)) ^ ((regs[0] & 0x40) >> 2) ^ ((regs[1] & 0x80) >> 2);
            u8 offset = ((regs[0] & 0x07) << 4) | ((regs[1] & 0x10) << 3);
            u8 index = (bank & from_mmc3) | (offset & ~from_mmc3);
            if (regs[3] & 0x10) { // GNROM-like
                u8 low_bits = (regs[1] & 0x02) ? (regs[3] & 0x0C) | slot : (regs[3] & 0x0E) | (slot & 1);
                index = (index & 0xF0) | low_bits;
            }
            return index;
        }
        case MMC3_BOARD_114:
        case MMC3_BOARD_115: {
            u8 a18 = regs[0] & 0x40;
            if (regs[0] & 0x80) {
                return nrom_prg_bank(slot, (regs[0] & 0x0F) | (a18 >> 2), regs[0]);
            }
            return (bank & 0x1F) | (a18 >> 1);
        }
        case MMC3_BOARD_196:
            if (!regs[1]) { // until turned on
                return bank;
            }
            [[fallthrough]];
        case MMC3_BOARD_189:
            return (regs[0] << 2) | slot; // 32 KiB
        case MMC3_BOARD_215: {
            // bit 6 of $5000 takes A17 from $5001, for a 128 KiB outer bank instead of 256 KiB
            u8 outer = (regs[1] & 0x03) << 4; // in 16 KiB banks
            bool a17_outer = regs[0] & 0x40;
            if (regs[0] & 0x80) {
                u8 inner = a17_outer ? (regs[0] & 0x07) | ((regs[1] & 0x10) >> 1) : regs[0] & 0x0F;
                return nrom_prg_bank(slot, outer | inner, regs[0]);
            }
            return (outer << 1) | (a17_outer ? (bank & 0x0F) | (regs[1] & 0x10) : bank & 0x1F);
        }
        case MMC3_BOARD_121: // the protection's banks at $A000-$FFFF, while its index (regs[0]) is set
            return slot != 0 && regs[0] != 0 ? regs[slot] : bank;
        default:
            MITE_DEFAULT_UNREACHABLE;
        }
    }

    MITE_NEVER_INLINE u16 outer_chr_bank(u8 slot, u8 bank) const
    {
        const u8* regs = state_.board_regs;
        switch (board_) {
        case MMC3_BOARD_QJ:
            return (bank & 0x7F) | (regs[0] << 7);
        case MMC3_BOARD_AA6023: {
            u8 a17 = (regs[0] & 0x80) ? (regs[0] & 0x08) << 4 : bank & 0x80;
            u16 index = (bank & 0x7F) | a17 | ((regs[0] & 0x30) << 4);
            if (regs[3] & 0x10) { // GNROM-like
                index = (index & ~0x7F) | ((regs[2] & 0x0F) << 3) | slot;
            }
            return index;
        }
        case MMC3_BOARD_114:
        case MMC3_BOARD_115:
            return bank | ((regs[1] & 0x01) << 8);
        case MMC3_BOARD_189:
        case MMC3_BOARD_196:
            return bank;
        case MMC3_BOARD_215: {
            u16 outer = (regs[1] & 0x0C) << 6;
            return outer | ((regs[0] & 0x40) ? (bank & 0x7F) | ((regs[1] & 0x20) << 2) : bank);
        }
        case MMC3_BOARD_121:
            return bank | ((slot & 0x04) << 6); // PPU A12 drives CHR A18
        default:
            MITE_DEFAULT_UNREACHABLE;
        }
    }

    // a clone's PRG override: a 16 KiB bank at $8000 and $C000, or 32 KiB if bit 5 of ctrl is set
    static u8 nrom_prg_bank(u8 slot, u8 bank16, u8 ctrl)
    {
        if (ctrl & 0x20) {
            bank16 = (bank16 & ~0x01) | (slot >> 1);
        }
        return (bank16 << 1) | (slot & 0x01);
    }

    // The boards with CHR RAM besides the CHR ROM put it at the MMC3's banks whose bits under mask equal
    // match. Like the ROM, it takes the bank's low bits (see update_chr_bank_pointers()).
    struct ChrRamBanks final
    {
        u8 mask;
        u8 match;
    };

    ChrRamBanks chr_ram_banks() const
    {
        switch (board_) {
        case MMC3_BOARD_TQROM:
            return {0x40, 0x40};
        case MMC3_BOARD_74:
            return {0xFE, 0x08};
        case MMC3_BOARD_191:
            return {0x80, 0x80};
        case MMC3_BOARD_192:
            return {0xFC, 0x08};
        case MMC3_BOARD_195: {
            // The bank last written with bit 7 set (see on_ignored_chr_write()) picks where the RAM is by
            // bits 1, 3 and 6: 4 KiB of it, 2 KiB with bit 6 set, or none with all three set or bit 4.
            static constexpr u8 MATCHES[7] = {0x28, 0x00, 0x4C, 0x64, 0x46, 0x7C, 0x0A};
            u8 latch = state_.board_regs[0];
            u8 place = ((latch & 0x40) >> 4) | ((latch & 0x08) >> 2) | ((latch & 0x02) >> 1);
            if (place == 7 || (latch & 0x10)) {
                return {0x00, 0x01}; // none
            }
            return {u8((latch & 0x40) ? 0xFE : 0xFC), MATCHES[place]};
        }
        default:
            MITE_DEFAULT_UNREACHABLE;
        }
    }

    // FS303: its GAL latches the bank of a PPU write with bit 7 set, which is always in ROM
    void on_ignored_chr_write(u16 addr) override
    {
        if (!OUTER && board_ == MMC3_BOARD_195) {
            u8 bank = (u8)mem_banks.chr[addr >> 10].index;
            if (bank & 0x80) {
                state_.board_regs[0] = bank;
                apply_chr_banks();
            }
        }
    }

    // TxSROM: bit 7 of the CHR banks at $0000-$0FFF picks the nametable pages
    void apply_board_nametables() const
    {
        if (!OUTER && board_ == MMC3_BOARD_TXSROM) {
            const u8* banks = state_.banks;
            if (state_.bits & 0x80) {
                emu_set_nametable_layout((banks[2] >> 7) | ((banks[3] >> 7) << 2) | ((banks[4] >> 7) << 4) | ((banks[5] >> 7) << 6));
            } else {
                emu_set_nametable_layout(((banks[0] >> 7) * 0x05) | ((banks[1] >> 7) * 0x50));
            }
        }
    }

    State state_ = {};
    Mmc3Board board_;
};

} // namespace mite
