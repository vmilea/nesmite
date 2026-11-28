#include <emu/bus_emu.hpp>

namespace mite {

// $4017 with the light gun on port 2: bit 3 clear while it sees light, bit 4 set while its trigger
// is pulled, and the upper bits as for a controller
MITE_ALWAYS_INLINE static u8 light_gun_read()
{
    LightGunState light_gun = frontend_get_light_gun_state();
    return (u8)(0x40 | (light_gun.light ? 0 : 0x08) | (light_gun.trigger ? 0x10 : 0));
}

// $4017 bits 1-4 from the Family BASIC keyboard, while enabled: clear for the keys held on its
// current row and column. None are, so where it is doesn't matter. With no keyboard, all read as held.
MITE_ALWAYS_INLINE static u8 keyboard_read()
{
    return cart.family_keyboard && (emu.controller_outputs & 4) ? 0x1E : 0;
}

MITE_NEVER_INLINE u8 port2_read()
{
    return light_gun_connected ? light_gun_read() : controller_read(1) | keyboard_read();
}

u8 mem_peek(u16 addr)
{
    if (0x8000 <= addr) [[likely]] { // $8000-$FFFF ROM
        return prg_data[addr >> 13][addr];
    }

    switch (addr >> 12) {
    case 0:
        [[fallthrough]];
    case 1: // $0000-$1FFF CPU RAM
        return ram_data[addr & 0x07FF];

    case 2:
        [[fallthrough]];
    case 3: // $2000-2007 PPU (mirrored)
        return ppu_mem_peek(addr);

    case 4:
        switch (addr) {
        case 0x4015: // APU status
            return apu_mem_peek(addr);
        case 0x4016: // Controller 1
            return (emu.controller_latches[0] & 1) | 0x40;
        case 0x4017: // Controller 2
            return light_gun_connected ? light_gun_read() : (emu.controller_latches[1] & 1) | 0x40 | keyboard_read();
        default:
            return open_bus_read(addr);
        }

    case 5:
        return open_bus_read(addr);

    case 6:
        [[fallthrough]];
    case 7: // $6000-$7FFF PRG RAM
        return prg_r_data[addr & cart.prg_ram_bits_mask];

    default:
        MITE_DEFAULT_UNREACHABLE;
    }
}

u8 mem_read(u16 addr)
{
    return mem_read_inlined(addr);
}

void mem_write(u16 addr, u8 val)
{
    mem_write_inlined(addr, val);
}

} // namespace mite
