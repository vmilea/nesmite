#pragma once

#include <base/common.hpp>
#include <platform/common/input/gamepad_input.hpp>
#include <cstdint>

namespace mite {

// USB gamepads on the USB port, or the PIO-USB port (MITE_PIO_USB), directly or through a hub: any
// HID gamepad, or an Xbox 360, One or Series one (see gamepad_driver.hpp), read in full
// (GamepadState). Each takes the lowest free slot, its player, until unplugged.

inline constexpr u32 GAMEPAD_SLOTS = 2;

void gamepad_start();

// Handles the pending USB events, taking the gamepads' reports and asking for the next ones: call it
// often, as the gamepads aren't polled in between.
void gamepad_update();

// Runs TinyUSB's timed work (the waits while a device connects, timeouts): call it once per frame.
void gamepad_update_timers();

bool gamepad_connected(u32 slot);

// All 0 without a gamepad
const GamepadState& gamepad_state(u32 slot);

// Deconfigures the gamepads, so they work again next time without being replugged.
void gamepad_stop();

} // namespace mite
