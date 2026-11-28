#pragma once

#include <base/common.hpp>
#include <platform/mcu/input/gamepad.hpp>
#include <bit>

namespace mite {

// For the gamepad drivers, of HID gamepads (gamepad_hid.cpp) and Xbox gamepads (gamepad_xbox.cpp),
// which keep their gamepads by slot.

// The slot a gamepad connecting now would take, GAMEPAD_SLOTS if none is free
u32 gamepad_free_slot();

// Takes the device as the gamepad of the free slot, and polls its IN endpoints every 2 ms from now on.
void gamepad_connect(u32 slot, u8 address);

void gamepad_disconnect(u32 slot);

void gamepad_report(u32 slot, const GamepadState& state);

// The GamepadState buttons of a report's button bits, masks[n] for bit n
inline u32 gamepad_buttons(u32 bits, const u32* masks)
{
    u32 buttons = 0;
    for (; bits != 0; bits &= bits - 1) { // clears the lowest set bit
        buttons |= masks[std::countr_zero(bits)]; // index of the lowest set bit
    }
    return buttons;
}

} // namespace mite
