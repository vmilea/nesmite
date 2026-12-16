#pragma once

#include <base/common.hpp>

namespace mite {

// NES / SNES gamepads, originals or clones, on the NES_GAMEPADS GPIOs (board.hpp), if the board
// has them, powered at 3.3 V and read on demand as the NES does. Without one wired, it reads as
// released (the data line's pull-up).
//
// A light gun takes gamepad 2's place, its light sensor on LIGHT_GUN_SENSOR_GPIO and its trigger on
// LIGHT_GUN_TRIGGER_GPIO, which may be gamepad 2's data line. Each only pulls its line low, and
// lets it go high while the trigger is pulled or the sensor sees light. Without one wired, both
// read high.

void nes_gamepads_start();

// The buttons as GamepadState::buttons, set if pressed: gamepad 1 in the low half, gamepad 2 in the
// high one. SNES gamepads, recognized by their ID, add X, Y, L and R. Both are read at once, in
// about 37 us.
u32 nes_gamepads_read();

} // namespace mite
