#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/basic_mapper.hpp>

namespace mite {

// CNROM with copy protection: the CHR ROM only answers while the right key is latched
class Mapper185 final : public BasicMapper
{
private:
    void mem_write(u16 addr, u8 val) override
    {
        bool chr_enabled = false;
        if (cart.submapper == 0) {
            // no submapper, so the key is unknown: any value with low bits set but $13, a guess Mesen also makes
            chr_enabled = (val & 0x0F) && (val != 0x13);
        } else {
            chr_enabled = (((val & 0x03) + 4) == cart.submapper);
        }
        set_chr_bank_kind(0, chr_enabled ? BANK_BINDING_ROM : BANK_BINDING_DISCONNECTED);
    }
};

} // namespace mite
