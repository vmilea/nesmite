#pragma once

#include <emu/common.hpp>
#include <emu/mapper/mapper115.hpp>

namespace mite {

// Mapper 115 behind scrambled registers, with the older MMC3's IRQ (Aladdin hangs on the newer one's)
class Mapper114 final : public Mapper115
{
public:
    Mapper114()
        : Mapper115(MMC3_BOARD_114)
    {
    }

private:
    void mem_write(u16 addr, u8 val) override
    {
        write_scrambled(addr, val, cart.submapper == 1 ? 4 : 5);
    }
};

} // namespace mite
