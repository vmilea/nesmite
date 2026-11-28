#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/basic_mapper.hpp>

namespace mite {

// Konami VRC1
class Mapper75 final : public BasicMapper
{
public:
    static constexpr MapperFamily FAMILY = MAPPER_FAMILY_VRC;

private:
    void mem_write(u16 addr, u8 val) override
    {
        const auto& chr = mem_banks.chr;
        switch (addr & 0xF000) {
        case 0x8000:
            set_prg_bank_index(0, val);
            break;
        case 0x9000:
            emu_set_nametable_layout((val & 0x01) ? NAMETABLE_LAYOUT_H_MIRRORING : NAMETABLE_LAYOUT_V_MIRRORING);
            set_chr_bank_index(0, (u16)((chr[0].index & 0x0F) | ((val & 0x02) << 3)), (u16)((chr[1].index & 0x0F) | ((val & 0x04) << 2)));
            break;
        case 0xA000:
            set_prg_bank_index(1, val);
            break;
        case 0xC000:
            set_prg_bank_index(2, val);
            break;
        case 0xE000:
            set_chr_bank_index(0, (u16)((chr[0].index & 0x10) | (val & 0x0F)));
            break;
        case 0xF000:
            set_chr_bank_index(1, (u16)((chr[1].index & 0x10) | (val & 0x0F)));
            break;
        }
    }
};

} // namespace mite
