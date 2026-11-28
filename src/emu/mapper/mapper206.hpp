#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/mapper.hpp>

namespace mite {

// Namco 108. On mappers 88 and 154, PPU A12 also selects the upper half of a larger CHR ROM.
class Mapper206 : public Mapper
{
public:
    static constexpr MapperFamily FAMILY = MAPPER_FAMILY_BANK_SELECT;

    explicit Mapper206(u8 chr_1k_bank_bits = 0)
        : chr_1k_bank_bits_(chr_1k_bank_bits)
    {
    }

protected:
    MITE_COLD void hard_reset() override
    {
        state_.selected_bank = 0;

        mem_banks.prg[0].index = 0;
        mem_banks.prg[1].index = 1;
        mem_banks.prg[2].index = cart.prg_rom_bank_count - 2;
        mem_banks.prg[3].index = cart.prg_rom_bank_count - 1;
        update_prg_bank_pointers();

        for (u8 i = 0; i < 8; i++) {
            mem_banks.chr[i].index = (i < 4) ? i : (i | chr_1k_bank_bits_);
        }
        update_chr_bank_pointers();
    }

    MITE_NEVER_INLINE void mem_write(u16 addr, u8 val) override
    {
        if (0xA000 <= addr) {
            return;
        }

        if (addr & 1) {
            switch (state_.selected_bank) {
            case 0: {
                set_chr_bank_index(0, val & 0x3E, (val & 0x3E) | 0x01);
                break;
            }
            case 1: {
                set_chr_bank_index(2, val & 0x3E, (val & 0x3E) | 0x01);
                break;
            }
            case 2:
                set_chr_bank_index(4, (val & 0x3F) | chr_1k_bank_bits_);
                break;
            case 3:
                set_chr_bank_index(5, (val & 0x3F) | chr_1k_bank_bits_);
                break;
            case 4:
                set_chr_bank_index(6, (val & 0x3F) | chr_1k_bank_bits_);
                break;
            case 5:
                set_chr_bank_index(7, (val & 0x3F) | chr_1k_bank_bits_);
                break;
            case 6:
                set_prg_bank_index(0, val & 0x0F);
                break;
            case 7:
                set_prg_bank_index(1, val & 0x0F);
                break;
            }
        } else {
            state_.selected_bank = val & 0x07;
        }
    }

    Span<byte> state() override
    {
        return state_bytes(state_);
    }

    // saved as a whole
    struct State final
    {
        u8 selected_bank;
    };

    State state_ = {};

private:
    u8 chr_1k_bank_bits_;
};

// NAMCOT-3446: 2 KiB CHR banks only, set by registers 2-5
class Mapper76 final : public Mapper206
{
private:
    void mem_write(u16 addr, u8 val) override
    {
        if (addr < 0xA000 && (addr & 1) && state_.selected_bank < 6) {
            if (2 <= state_.selected_bank) {
                set_chr_bank_index(state_.selected_bank - 2, val & 0x3F);
            }
            return;
        }
        Mapper206::mem_write(addr, val);
    }
};

// NAMCOT-3425: bit 5 of the 2 KiB CHR banks' registers also picks the page of nametables $2000, $2400 and of
// $2800, $2C00
class Mapper95 final : public Mapper206
{
private:
    void mem_write(u16 addr, u8 val) override
    {
        Mapper206::mem_write(addr, val);
        u8 upper = (mem_banks.chr[2].index >> 5) & 0x01;
        u8 lower = (mem_banks.chr[0].index >> 5) & 0x01;
        emu_set_nametable_layout((NametableLayout)(lower * 0x05 + upper * 0x50));
    }
};

// NAMCOT-3453: bit 6 of any write picks the one-screen page
class Mapper154 final : public Mapper206
{
public:
    Mapper154()
        : Mapper206(0x40)
    {
    }

private:
    void mem_write(u16 addr, u8 val) override
    {
        emu_set_nametable_layout((val & 0x40) ? NAMETABLE_LAYOUT_BANK1 : NAMETABLE_LAYOUT_BANK0);
        Mapper206::mem_write(addr, val);
    }
};

} // namespace mite
