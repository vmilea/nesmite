#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/basic_mapper.hpp>

namespace mite {

// Bank registers keep all 8 bits, beyond the boards' 1 or 2 PRG and 4 CHR bits, for larger homebrew ROMs such as
// Lizard's 512 KiB BNROM
class Mapper34 final : public BasicMapper
{
public:
    Mapper34()
    {
        is_bn_rom_ = (cart.chr_rom_size <= 8_KiB);
    }

private:
    void mem_write_low_range(u16 addr, u8 val) override
    {
        if (!is_bn_rom_) {
            switch (addr) {
            case 0x7FFD:
                set_prg_bank_index(0, val);
                break;
            case 0x7FFE:
                set_chr_bank_index(0, val);
                break;
            case 0x7FFF:
                set_chr_bank_index(1, val);
                break;
            default:
                break;
            }
        }

        Mapper::mem_write_low_range(addr, val);
    }

    void mem_write(u16 addr, u8 val) override
    {
        if (is_bn_rom_) {
            set_prg_bank_index(0, val);
        }
    }

    bool is_bn_rom_ = false;
};

} // namespace mite
