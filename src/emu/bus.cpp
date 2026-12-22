#include <emu/bus_emu.hpp>

namespace mite {

MITE_NEVER_INLINE u8 port2_read()
{
    if (light_gun_connected) {
        // The light gun clears bit 3 while it sees light and sets bit 4 while its trigger is pulled.
        // The upper bits are as for a controller.
        LightGunState light_gun = frontend_get_light_gun_state();
        return (u8)(0x40 | (light_gun.light ? 0 : 0x08) | (light_gun.trigger ? 0x10 : 0));
    }
    // While enabled, the Family BASIC keyboard clears bits 1-4 for the keys held on the row and
    // column it scans, and none are. Without a keyboard, every key reads as held.
    return controller_read(1) | (cart.family_keyboard && (emu.controller_outputs & 4) ? 0x1E : 0);
}

u8 mem_peek(u16 addr)
{
    return mem_pure_read_inlined(addr);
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
