#pragma once

#include <base/assert.hpp>
#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/mapper.hpp>

namespace mite {

// MMC1, and the MMC1A (mapper 155), whose PRG RAM is always enabled
class Mapper1 : public Mapper
{
public:
    static constexpr MapperFamily FAMILY = MAPPER_FAMILY_MMC1;

protected:
    MITE_COLD void reset_registers()
    {
        state_.shift_counter = 5;
        state_.data = 0;
        // CHR-ROM bank mode 1, PRG-ROM bank mode 3, default nametable layout
        state_.ctrl = (0x01 << 4) | (0x03 << 2) | ((cart.default_nametable_layout == NAMETABLE_LAYOUT_H_MIRRORING) ? 0x03 : 0x02);
        state_.chr_bank0 = 0;
        state_.chr_bank1 = (u8)((cart.chr_rom_bank_count ? cart.chr_rom_bank_count : cart.chr_ram_bank_count) - 1);
        state_.prg_bank = 0;
        state_.last_write_time = 0;
    }

    // saved as a whole
    struct State final
    {
        u8 shift_counter;
        u8 data;
        u8 ctrl;
        u8 chr_bank0;
        u8 chr_bank1;
        u8 prg_bank;
        u8 unlock_step; // Mapper105
        bool timer_running; // Mapper105
        u32 last_write_time;
    };

    State state_ = {};

private:
    MITE_COLD void hard_reset() override
    {
        reset_registers();
        apply_banks();
    }

    void mem_write(u16 addr, u8 val) override
    {
        u32 previous_write_time = state_.last_write_time;
        state_.last_write_time = emu.cpu_time;

        if (val & 0x80) {
            state_.shift_counter = 5;
            state_.data = 0;
            state_.ctrl |= (0x03 << 2); // PRG-ROM bank mode 3
            apply_banks();
            return;
        }

        // "When the serial port is written to on consecutive cycles, it ignores every write after
        // the first. In practice, this only happens when the CPU executes read-modify-write
        // instructions, which first write the original value before writing the modified one on
        // the next cycle. This restriction only applies to the data being written on bit 0; the
        // bit 7 reset is never ignored."
        if (previous_write_time + 1 == state_.last_write_time) {
            return;
        }

        state_.data = (state_.data >> 1) | ((val & 0x01) << 4);
        if (--state_.shift_counter != 0) {
            return;
        }

        state_.shift_counter = 5;
        u8 data = state_.data;
        state_.data = 0;
        switch ((addr >> 13) - 4) {
        case 0:
            state_.ctrl = data;
            apply_nametable_layout();
            break;
        case 1:
            state_.chr_bank0 = data;
            break;
        case 2:
            state_.chr_bank1 = data;
            break;
        default:
            state_.prg_bank = data;
            break;
        }
        apply_banks();
    }

    Span<byte> state() override
    {
        return state_bytes(state_);
    }

    void apply_nametable_layout() const
    {
        emu_set_nametable_layout(NAMETABLE_LAYOUTS[state_.ctrl & 0x03]);
    }

    virtual void apply_banks()
    {
        // Update CHR banks.
        if (state_.ctrl & 0x10) {
            // Switch two separate 4 KiB banks.
            mem_banks.chr[0].index = state_.chr_bank0;
            mem_banks.chr[1].index = state_.chr_bank1;
        } else {
            // Switch 8 KiB at a time.
            mem_banks.chr[0].index = state_.chr_bank0 & ~1;
            mem_banks.chr[1].index = state_.chr_bank0 | 1;
        }
        update_chr_bank_pointers();

        // Update PRG banks. Note that for 512 KiB ROMS, the 256 KiB
        // bank selection also applies to the normally "fixed" bank.
        u8 prg_rom_bank = get_prg_rom_bank();
        switch ((state_.ctrl >> 2) & 0x03) {
        case 0:
            [[fallthrough]];
        case 1:
            // Switch 32 KiB at $8000, ignoring low bit of bank number.
            mem_banks.prg[0].index = prg_rom_bank & ~1;
            mem_banks.prg[1].index = prg_rom_bank | 1;
            break;
        case 2:
            // Fix first bank at $8000 and switch 16 KiB bank at $C000.
            mem_banks.prg[0].index = prg_rom_bank & 0x10;
            mem_banks.prg[1].index = prg_rom_bank;
            break;
        default:
            // Switch 16 KiB bank at $8000 and fix last bank at $C000.
            mem_banks.prg[0].index = prg_rom_bank;
            mem_banks.prg[1].index = 0x0F | (prg_rom_bank & 0x10); // assumes the number of banks is a power of two
            break;
        }
        update_prg_bank_pointers();

        // Update PRG RAM bank.
        if (cart.prg_ram_size != 0) { // SOROM / SXROM / SZROM
            BankBindingKind kind;
            if (cart.mapper_id == 1) {
                // on MMC1B and later, the R flag disables PRG RAM
                kind = (state_.prg_bank & 0x10) ? BANK_BINDING_DISCONNECTED : BANK_BINDING_RAM;
            } else {
                kind = BANK_BINDING_RAM;
            }
            set_prg_r_bank(get_prg_ram_bank(), kind);
        }
    }

    u8 get_prg_rom_bank() const
    {
        u8 bank = state_.prg_bank & 0x0F; // bit 4 is the PRG RAM's
        if (cart.prg_rom_size == 512_KiB) {
            return bank | (state_.chr_bank0 & 0x10); // SUROM / SXROM
        } else {
            return bank;
        }
    }

    u8 get_prg_ram_bank() const
    {
        if (cart.prg_ram_size == 32_KiB) {
            return (state_.chr_bank0 >> 2) & 0x03; // SXROM
        } else if (cart.prg_ram_size == 16_KiB) {
            if (16_KiB <= cart.chr_rom_size) {
                return (state_.chr_bank0 >> 4) & 0x01; // SZROM
            } else {
                return (state_.chr_bank0 >> 3) & 0x01; // SOROM
            }
        } else {
            MITE_ASSERT(cart.prg_ram_size == 8_KiB);
            return 0;
        }
    }
};

} // namespace mite
