#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/mapper.hpp>

namespace mite {

// Mappers 227 and 242: a write's address holds everything. Used by multicarts, and by Chinese RPGs
// with PRG RAM. Solder pads selecting among a multicart's menus aren't emulated.
class Mapper227 final : public Mapper
{
public:
    static constexpr MapperFamily FAMILY = MAPPER_FAMILY_LATCH;

    explicit Mapper227(bool has_a19)
        : has_a19_(has_a19)
    {
        // multicarts, but not Wenzi Guangchang + Pailei (mapper 242), which has no PRG RAM either
        protects_chr_ram_ = (cart.prg_ram_bank_count == 0 && cart.chr_rom == nullptr && (has_a19 || cart.submapper != 0));
    }

private:
    MITE_COLD void hard_reset() override
    {
        soft_reset();
    }

    MITE_COLD void soft_reset() override
    {
        first_chip_locked_ = 0;
        mem_write(0x8000, 0);
    }

    Span<byte> state() override
    {
        return state_bytes(first_chip_locked_);
    }

    void mem_write(u16 addr, u8 val) override
    {
        u8 bank = (addr >> 2) & 0x1F;
        if (has_a19_) {
            bank |= (addr >> 3) & 0x20;
        } else if (cart.prg_rom_bank_count == 40) {
            // ET-113: 128 KiB more, with a new menu, in view after reset. The menu looks into the first chip
            // with low addresses, and starts its games with a high one, as they leave the bit clear:
            // they were made for a board without it.
            if (0xC000 <= addr && (addr & 0x500) == 0x400) {
                first_chip_locked_ = 1;
            }
            if (!first_chip_locked_ && !(addr & 0x400)) {
                bank = 0x20 | (bank & 0x07);
            }
        }
        bool nrom = addr & 0x80;
        bool whole_32k = addr & 0x01;
        u8 high;
        if (nrom) {
            high = whole_32k ? bank | 0x01 : bank;
        } else if (addr & 0x200) {
            high = bank | 0x07;
        } else {
            high = bank & (cart.submapper == 2 ? 0x20 : ~0x07);
        }
        set_prg_bank_index(0, whole_32k ? bank & ~0x01 : bank, high);
        emu_set_nametable_layout((addr & 0x02) ? NAMETABLE_LAYOUT_H_MIRRORING : NAMETABLE_LAYOUT_V_MIRRORING);

        if (protects_chr_ram_) {
            set_chr_bank_kind(0, nrom ? BANK_BINDING_READ_ONLY_RAM : BANK_BINDING_RAM);
        }
    }

    bool has_a19_;
    bool protects_chr_ram_;
    u8 first_chip_locked_ = 0;
};

} // namespace mite
