#include <platform/common/input/gamepad_input.hpp>
#include <bit>

namespace mite {

static constexpr u32 SHORTCUT_BUTTONS = GAMEPAD_SELECT | GAMEPAD_UP | GAMEPAD_DOWN | GAMEPAD_LEFT | GAMEPAD_RIGHT;
static constexpr u32 SPEED_BUTTONS = GAMEPAD_LEFT | GAMEPAD_RIGHT;
static constexpr u32 DPAD_BUTTONS = GAMEPAD_UP | GAMEPAD_DOWN | GAMEPAD_LEFT | GAMEPAD_RIGHT;
// As long as a usual press, as some games check the gamepad only every few frames
static constexpr u32 START_TAP_FRAMES = 8;
// Turbo, held and released for as many frames (15 Hz)
static constexpr u32 TURBO_FRAMES = 2;

u8 gamepad_controller_buttons(const GamepadState& gamepad, u32 frame, u8& stick_buttons)
{
    u32 state = gamepad.buttons;
    if ((frame / TURBO_FRAMES) % 2 == 0) {
        state |= (state & GAMEPAD_NORTH ? GAMEPAD_EAST : 0) | (state & GAMEPAD_WEST ? GAMEPAD_SOUTH : 0);
    }
    u32 held = stick_buttons;
    u32 stick = gamepad_past(-2 * gamepad.left_x, held, GAMEPAD_LEFT) | gamepad_past(2 * gamepad.left_x, held, GAMEPAD_RIGHT) |
        gamepad_past(-2 * gamepad.left_y, held, GAMEPAD_UP) | gamepad_past(2 * gamepad.left_y, held, GAMEPAD_DOWN);
    stick_buttons = (u8)stick;
    return (u8)(state | stick);
}

u8 StartShortcuts::filter(u8 buttons, u32 frame)
{
    u32 previous = buttons_;
    u32 pressed = buttons & ~previous;
    buttons_ = buttons;
    hidden_ &= buttons;
    if ((buttons & GAMEPAD_START) == 0) {
        if ((previous & GAMEPAD_START) != 0 && allowed_ == SHORTCUT_BUTTONS) {
            tap_end_ = frame + START_TAP_FRAMES;
        }
        return (u8)((frame < tap_end_ ? buttons | GAMEPAD_START : buttons) & ~hidden_);
    }
    if ((pressed & GAMEPAD_START) != 0) {
        allowed_ = SHORTCUT_BUTTONS;
        tap_end_ = 0; // the game sees each press of a quick series, and a shortcut doesn't resume the tap
        // Select also counts if already held, as it's pressed with Start rather than after it
        pressed |= buttons & GAMEPAD_SELECT;
    }
    // An imprecise d-pad may press two directions at once: a direction only counts when held alone,
    // and two shortcuts pressed together are ignored.
    u32 shortcut = pressed & allowed_;
    if (!std::has_single_bit(buttons & DPAD_BUTTONS)) {
        shortcut &= ~DPAD_BUTTONS;
    }
    if (std::has_single_bit(shortcut)) {
        triggered_ |= shortcut;
        allowed_ = (u8)((shortcut & SPEED_BUTTONS) != 0 ? SPEED_BUTTONS : 0);
    }
    u32 hidden = GAMEPAD_START | hidden_ | (allowed_ != SHORTCUT_BUTTONS ? SHORTCUT_BUTTONS : 0);
    return (u8)(buttons & ~hidden);
}

void StartShortcuts::hide_held(u8 buttons)
{
    buttons_ = buttons;
    allowed_ = 0;
    hidden_ = buttons;
    tap_end_ = 0;
}

} // namespace mite
