#pragma once

#include <base/common.hpp>
#include <platform/common/input/gamepad_input.hpp>
#include <cstdint>

namespace mite {

// USB gamepads on the USB port, or the PIO-USB port (MITE_PIO_USB), directly or through a hub: any
// HID gamepad, or an Xbox 360, One or Series one (see gamepad_driver.hpp), read in full
// (GamepadState), and Bluetooth gamepads (bluetooth.hpp). The players are numbered in the order their
// gamepads connected: when one disconnects, those after it move up.

inline constexpr u32 GAMEPAD_SLOTS = 2;

// With storage, Bluetooth gamepads may pair (bluetooth_start())
void gamepad_start(bool storage);

// Handles the pending USB events. Call it often, as a USB gamepad's next report waits for it. Polling
// Bluetooth can take several scanlines.
void gamepad_update(bool poll_bluetooth);

// The slow work, once per frame, after the picture: TinyUSB's timed work (the waits while a device
// connects, timeouts) and a Bluetooth poll
void gamepad_end_frame();

bool gamepad_connected(u32 player);

// All 0 without a gamepad
const GamepadState& gamepad_state(u32 player);

// Deconfigures the gamepads, so they work again next time without being replugged.
void gamepad_stop();

} // namespace mite
