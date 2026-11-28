#pragma once

#include <base/common.hpp>

namespace mite {

// NES gamepads (or clones) on the NES_GAMEPADS GPIOs (board.hpp), if the board has them, powered at
// 3.3 V, read on demand as the NES does. Without one wired, it reads as released (the data line's
// pull-up).
//
// A light gun takes gamepad 2's place, its light sensor on LIGHT_GUN_SENSOR_GPIO and its trigger on
// LIGHT_GUN_TRIGGER_GPIO, which may be gamepad 2's data line. Each only pulls its line low, and
// lets it go high while the trigger is pulled or the sensor sees light. Without one wired, both
// read high.

void nes_gamepads_start();

// The buttons as the NES reads them (bit 0 A, B, Select, Start, Up, Down, Left, bit 7 Right), set if
// pressed: controller 1's in the low byte, controller 2's in the high one. Both are read at once, in
// about 18 us.
u16 nes_gamepads_read();

} // namespace mite
