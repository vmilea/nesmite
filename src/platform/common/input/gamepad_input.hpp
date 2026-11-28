#pragma once

#include <base/common.hpp>
#include <cstdint>

namespace mite {

// GamepadState::buttons, by position. The low byte is laid out as the NES controller's state, with
// the right and bottom face buttons as A and B.
inline constexpr u32 GAMEPAD_EAST = 1u << 0;
inline constexpr u32 GAMEPAD_SOUTH = 1u << 1;
inline constexpr u32 GAMEPAD_SELECT = 1u << 2; // Share, Create, Back, View
inline constexpr u32 GAMEPAD_START = 1u << 3; // Options, Menu
inline constexpr u32 GAMEPAD_UP = 1u << 4;
inline constexpr u32 GAMEPAD_DOWN = 1u << 5;
inline constexpr u32 GAMEPAD_LEFT = 1u << 6;
inline constexpr u32 GAMEPAD_RIGHT = 1u << 7;
inline constexpr u32 GAMEPAD_NORTH = 1u << 8;
inline constexpr u32 GAMEPAD_WEST = 1u << 9;
inline constexpr u32 GAMEPAD_L1 = 1u << 10;
inline constexpr u32 GAMEPAD_R1 = 1u << 11;
inline constexpr u32 GAMEPAD_L2 = 1u << 12;
inline constexpr u32 GAMEPAD_R2 = 1u << 13;
inline constexpr u32 GAMEPAD_L3 = 1u << 14;
inline constexpr u32 GAMEPAD_R3 = 1u << 15;
inline constexpr u32 GAMEPAD_HOME = 1u << 16; // PS, Guide
inline constexpr u32 GAMEPAD_TOUCH = 1u << 17; // Sony's touchpad button

// A modern gamepad, read in full
struct GamepadState final
{
    u32 buttons;
    // -128 (left, up) to 127, 0 if absent
    s8 left_x;
    s8 left_y;
    s8 right_x;
    s8 right_y;
};

// mask if an analog value (0-255 for full travel) is past half, or still past 3/8 with mask held
inline u32 gamepad_past(s32 value, u32 held, u32 mask)
{
    return value >= ((held & mask) != 0 ? 96 : 128) ? mask : 0;
}

// The controller's buttons from a gamepad: A and B are the right and bottom face buttons, repeated
// by the top and left ones (turbo), and the left stick also steers. stick_buttons holds the
// directions from the stick, last time.
u8 gamepad_controller_buttons(const GamepadState& gamepad, u32 frame, u8& stick_buttons);

// Controller 1's Start shortcuts, with Select (the quick menu, also when pressed first) or a new press
// of Down (quick save), Up (quick load), Right or Left (speed). Each hold of Start allows one
// shortcut, or any number of speed ones. Start reaches the game once released without a shortcut,
// for as long as a usual press or until pressed again.
class StartShortcuts final
{
public:
    // Controller 1's buttons as the game sees them, with Start held back for the shortcuts. frame
    // counts up from any start, one per NES frame.
    u8 filter(u8 buttons, u32 frame);

    // The shortcuts' buttons, of those triggered since the last call
    u32 take_triggered()
    {
        u32 triggered = triggered_;
        triggered_ = 0;
        return triggered;
    }

    // Hides the buttons held from the game until released, as when a menu closes.
    void hide_held(u8 buttons);

private:
    u8 buttons_ = 0; // last filtered
    u8 allowed_ = 0; // left in this hold of Start, all enabled until one is used
    u8 hidden_ = 0; // until released
    u32 tap_end_ = 0; // the frame the game stops seeing Start
    u32 triggered_ = 0;
};

} // namespace mite
