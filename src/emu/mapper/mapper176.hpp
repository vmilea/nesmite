#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/mapper004.hpp>
#include <emu/ppu_mapper.hpp>

namespace mite {

// 8025 ASIC (FK23C multicarts, Waixing's FS005): an MMC3 inside outer banks, with four more bank
// registers, up to 32 KiB of PRG RAM and CHR ROM mixed with CHR RAM. What only ROMs too large to load
// use isn't emulated (submappers 3-5, PRG above A20), nor the solder pads selecting among a multicart's
// menus.
class Mapper176 final : public Mapper
{
public:
    static constexpr MapperFamily FAMILY = MAPPER_FAMILY_FK23;

private:
    // saved as a whole
    struct State final
    {
        u8 banks[12];
        u8 bank_select; // $8000
        u8 mode; // $5xx0
        u8 prg_base; // $5xx1
        u8 chr_base; // $5xx2
        u8 extended; // $5xx3
        u8 mirroring; // $A000
        u8 ram_config; // $A001
        u8 cnrom_latch;
        u8 irq;
        u8 scanline_counter;
        u8 latch;
        u8 reload; // $C001 written since the last clock
        u8 counting; // since the first latch write
    };

    static constexpr u8 RAM_CONFIG_ENABLED = 0x20;

    MITE_COLD void hard_reset() override
    {
        state_ = {.banks = {0, 2, 4, 5, 6, 7, 0, 1, 0xFE, 0xFF, 0xFF, 0xFF}};
        apply_prg_ram();
        apply_prg_banks();
        apply_chr_banks();
    }

    MITE_COLD void soft_reset() override
    {
        hard_reset(); // multicarts return to their menu
        emu_set_nametable_layout(NAMETABLE_LAYOUT_V_MIRRORING);
    }

    Span<byte> state() override
    {
        return state_bytes(state_);
    }

    void update_scanline_counter() override
    {
        clock_scanline_counter();
    }

    void on_ppu_a12_rise() override
    {
        clock_scanline_counter();
    }

    void on_ppu_ctrl_change(u8 ctrl) override
    {
        if (state_.counting) {
            set_mmc3_trigger_dots();
        }
    }

    void clock_scanline_counter()
    {
        if (state_.scanline_counter == 0 || state_.reload) {
            state_.scanline_counter = state_.latch;
        } else {
            state_.scanline_counter--;
        }
        if (state_.scanline_counter == 0 && state_.irq) {
            emu_add_irq_source(IRQ_SOURCE_EXTERNAL);
        }
        state_.reload = 0;
    }

    // FS005's copy protection: with the outer registers off, $5000-$5FFF are the second half of RAM bank 2
    MITE_NEVER_INLINE u8* low_range_ram(u16 addr) const
    {
        if (0x5000 <= addr && (state_.ram_config & 0x60) == RAM_CONFIG_ENABLED && cart.prg_ram_bank_count != 0) {
            return mem_prg_ram() + (2 % cart.prg_ram_bank_count) * 8_KiB + (addr & 0x1FFF);
        }
        return nullptr;
    }

    u8 mem_read_low_range(u16 addr) override
    {
        const u8* ram = low_range_ram(addr);
        return ram ? *ram : Mapper::mem_read_low_range(addr);
    }

    void mem_write_low_range(u16 addr, u8 val) override
    {
        if (0x6000 <= addr) {
            Mapper::mem_write_low_range(addr, val);
        } else if (u8* ram = low_range_ram(addr)) {
            *ram = val;
        } else if (0x5000 <= addr && (addr & 0x10)) {
            switch (addr & 0x03) {
            case 0:
                state_.mode = val;
                break;
            case 1:
                state_.prg_base = val & 0x7F;
                break;
            case 2:
                state_.chr_base = val;
                state_.cnrom_latch = 0;
                break;
            default:
                state_.extended = (cart.submapper == 1 || cart.submapper == 2) ? val & 0x02 : 0;
                break;
            }
            apply_prg_banks();
            apply_chr_banks();
        }
    }

    void mem_write(u16 addr, u8 val) override
    {
        if (uses_cnrom_latch() && (addr < 0xA000 || 0xC000 <= addr)) {
            state_.cnrom_latch = val;
            apply_chr_banks();
        }

        switch (addr & 0xE003) {
        case 0x8000: {
            u8 toggled_bits = state_.bank_select ^ val;
            state_.bank_select = val;
            if (toggled_bits & 0x40) {
                apply_prg_banks();
            }
            if (toggled_bits & 0x80) {
                apply_chr_banks();
            }
            break;
        }
        case 0x8001: {
            u8 index = state_.bank_select & (state_.extended ? 0x0F : 0x07);
            if (index < 12) {
                state_.banks[index] = val;
                if (6 <= index && index < 10) {
                    apply_prg_banks();
                } else {
                    apply_chr_banks();
                }
            }
            break;
        }
        case 0xA000:
            state_.mirroring = val;
            apply_mirroring();
            break;
        case 0xA001:
            // the RAM configuration needs bit 5, and otherwise this works as on an MMC3
            state_.ram_config = (cart.submapper == 2 && (val & RAM_CONFIG_ENABLED)) ? val : val & 0xC0;
            apply_prg_ram();
            apply_chr_banks();
            apply_mirroring();
            break;
        case 0xC000:
            state_.latch = val;
            state_.counting = 1;
            set_mmc3_trigger_dots();
            break;
        case 0xC001:
            state_.reload = 1; // on the next clock
            break;
        case 0xE000:
            state_.irq = 0;
            emu_remove_irq_source(IRQ_SOURCE_EXTERNAL); // IRQ acknowledged
            break;
        case 0xE001:
            state_.irq = 1;
            break;
        default:
            break;
        }
    }

    bool uses_cnrom_latch() const
    {
        return cart.submapper == 1 && (state_.mode & 0x60) == 0x40;
    }

    MITE_NEVER_INLINE void apply_mirroring() const
    {
        u8 mask = (state_.ram_config & (RAM_CONFIG_ENABLED | 0x08)) == (RAM_CONFIG_ENABLED | 0x08) ? 0x03 : 0x01;
        emu_set_nametable_layout(NAMETABLE_LAYOUTS[(state_.mirroring & mask) ^ 0x02]);
    }

    MITE_NEVER_INLINE void apply_prg_ram() const
    {
        u8 config = state_.ram_config;
        BankBindingKind kind = BANK_BINDING_RAM;
        if (!(config & 0x80)) {
            kind = BANK_BINDING_DISCONNECTED;
        } else if ((config & 0x60) == 0x40) {
            kind = BANK_BINDING_READ_ONLY_RAM; // an MMC3's write protection
        }
        set_prg_r_bank((config & RAM_CONFIG_ENABLED) ? config & 0x03 : 0, kind);
    }

    MITE_NEVER_INLINE void apply_prg_banks() const
    {
        u8 base = state_.prg_base << 1;
        u8 mode = state_.mode & 0x07;
        if (!state_.extended && mode == 3) { // NROM-128
            set_prg_bank_index(base, base | 0x01, base, base | 0x01);
        } else if (!state_.extended && mode == 4) { // NROM-256
            base &= ~0x03;
            set_prg_bank_index(base, base | 0x01, base | 0x02, base | 0x03);
        } else {
            u8 mask = (state_.extended || (mode == 0 && cart.submapper == 1)) ? 0xFF : 0x3F >> mode;
            auto bank = [base, mask](u8 inner) -> u8 {
                return (inner & mask) | (base & ~mask);
            };
            u8 switchable = bank(state_.banks[6]);
            u8 fixed = bank(state_.extended ? state_.banks[8] : 0xFE);
            u8 last = bank(state_.extended ? state_.banks[9] : 0xFF);
            if (state_.bank_select & 0x40) {
                set_prg_bank_index(fixed, bank(state_.banks[7]), switchable, last);
            } else {
                set_prg_bank_index(switchable, bank(state_.banks[7]), fixed, last);
            }
        }
    }

    MITE_NEVER_INLINE void apply_chr_banks() const
    {
        u16 base = (u16)state_.chr_base << 3;
        u16 indexes[8];
        if (state_.mode & 0x40) { // the PPU picks the 1 KiB banks
            if (uses_cnrom_latch()) {
                u8 mask = (state_.mode & 0x10) ? 0x08 : 0x18;
                base = (base & ~mask) | ((state_.cnrom_latch << 3) & mask);
            }
            for (u8 slot = 0; slot < 8; slot++) {
                indexes[slot] = base | slot;
            }
        } else {
            const u8* banks = state_.banks;
            bool extended = state_.extended;
            const u8 inner[8] = {
                (u8)(extended ? banks[0] : banks[0] & ~0x01),
                extended ? banks[10] : (u8)(banks[0] | 0x01),
                (u8)(extended ? banks[1] : banks[1] & ~0x01),
                extended ? banks[11] : (u8)(banks[1] | 0x01),
                banks[2],
                banks[3],
                banks[4],
                banks[5],
            };
            u8 swap = (state_.bank_select & 0x80) ? 4 : 0;
            u8 mask = (state_.mode & 0x10) ? 0x7F : 0xFF;
            for (u8 slot = 0; slot < 8; slot++) {
                indexes[slot ^ swap] = (inner[slot] & mask) | (base & ~mask);
            }
        }

        bool has_ram = cart.chr_ram_bank_count != 0;
        bool all_ram = cart.chr_rom == nullptr || ((state_.mode & 0x20) && has_ram);
        bool first_ram = (state_.ram_config & (RAM_CONFIG_ENABLED | 0x04)) == (RAM_CONFIG_ENABLED | 0x04) && has_ram;
        for (u8 slot = 0; slot < 8; slot++) {
            auto& binding = mem_banks.chr[slot];
            binding.index = indexes[slot];
            binding.kind = (all_ram || (first_ram && indexes[slot] < 8)) ? BANK_BINDING_RAM : BANK_BINDING_ROM;
        }
        update_chr_bank_pointers();
    }

    State state_ = {};
};

} // namespace mite
