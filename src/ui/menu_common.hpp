#pragma once

#include <base/common.hpp>
#include <ui/overlay.hpp>
#include <ui/settings.hpp>
#include <iterator>

namespace mite {

// What the in-game menus and Home share: the buttons they read, and the settings they list.

// as the NES reads them
inline constexpr u8 BUTTON_A = 0x01;
inline constexpr u8 BUTTON_B = 0x02;
inline constexpr u8 BUTTON_SELECT = 0x04;
inline constexpr u8 BUTTON_START = 0x08;
inline constexpr u8 BUTTON_UP = 0x10;
inline constexpr u8 BUTTON_DOWN = 0x20;
inline constexpr u8 BUTTON_LEFT = 0x40;
inline constexpr u8 BUTTON_RIGHT = 0x80;

// The value after, or before, value in [0, count), wrapping around
u32 wrap_step(u32 value, u32 count, bool forward);

// Whether the game gets the CRT picture rather than the sharp one, set by the frontend: each has
// settings of its own, and the menus list the ones of the picture shown
#if MITE_FEATURE_CRT_SIMULATION
extern bool crt_picture;
#else
inline constexpr bool crt_picture = false;
#endif

// Whether Home lists a setting, or the quick menu
bool setting_listed(u32 setting, bool quick_menu);

// The next setting listed, or the one before, wrapping around
u32 step_setting(u32 setting, bool quick_menu, bool forward);

// The setting to focus for a focused one: the one in its row since the picture changed, or else the
// next listed
u32 focusable_setting(u32 setting, bool quick_menu);

// Whether a button held since its press (held_frames from 1, 0 if released since) acts this frame: on
// the press, then repeating after a pause, and faster later on if fast
bool autorepeat(u32 held_frames, bool fast);

// Changes a setting as Left and Right do, a number repeating while they're held (held_frames: since
// pressed, as for autorepeat()), and as A does: it resets Overclock lines. Returns whether it changed.
bool change_setting(Settings& settings, u32 id, u32 buttons, u32 pressed, u32 held_frames);

// A setting's value as shown, which may be in the buffer
inline constexpr u32 SETTING_TEXT_CAPACITY = 16; // e.g. "262 (+100%)", with room for any u16
const char* setting_text(const Settings& settings, u32 id, char (&buffer)[SETTING_TEXT_CAPACITY]);

// The shortcuts: Start with a button, and what they do, the quick menu's first
struct Shortcut final
{
    const char* button;
    const char* action;
};
inline constexpr Shortcut SHORTCUTS[] = {{TEXT_ICON_SELECT, "QUICK MENU"}, {TEXT_ICON_DOWN, "SAVE STATE"}, {TEXT_ICON_UP, "LOAD STATE"}, {TEXT_ICON_LEFT, "SLOW DOWN"}, {TEXT_ICON_RIGHT, "SPEED UP"}};
inline constexpr const char* SHORTCUT_START = TEXT_ICON_START " + ";

// In a table of the shortcuts from first on: the cells of the widest button, the cell where the actions
// start (after two spaces), and the cells of the widest row
constexpr u32 shortcut_button_cells(u32 first)
{
    u32 cells = 0;
    for (u32 i = first; i < std::size(SHORTCUTS); i++) {
        cells = max(cells, text_cells(SHORTCUTS[i].button));
    }
    return cells;
}
constexpr u32 shortcut_action_cell(u32 first)
{
    return text_cells(SHORTCUT_START) + shortcut_button_cells(first) + 2;
}
constexpr u32 shortcut_table_cells(u32 first)
{
    u32 cells = 0;
    for (u32 i = first; i < std::size(SHORTCUTS); i++) {
        cells = max(cells, text_cells(SHORTCUTS[i].action));
    }
    return shortcut_action_cell(first) + cells;
}

// Lays out the shortcuts from first on as a table, calling draw(cell, row, text) with cells from its
// left: Start, the button centered in its column, then the action
template <typename Draw>
void layout_shortcuts(u32 first, Draw draw)
{
    u32 column = text_cells(SHORTCUT_START), width = shortcut_button_cells(first);
    for (u32 i = first; i < std::size(SHORTCUTS); i++) {
        draw(0, i - first, SHORTCUT_START);
        draw(column + (width - text_cells(SHORTCUTS[i].button)) / 2, i - first, SHORTCUTS[i].button);
        draw(shortcut_action_cell(first), i - first, SHORTCUTS[i].action);
    }
}

// The controllers' buttons (a byte each) with A and B swapped
inline u16 flip_ab(u16 states)
{
    u16 a = states & 0x0101, b = states & 0x0202;
    return (u16)((states & ~0x0303) | a << 1 | b >> 1);
}

// Controller 1's buttons as the menus read them: flipped too, for the same feel as in games
inline u8 menu_input(u8 buttons, const Settings& settings)
{
    return settings.flip_ab ? (u8)flip_ab(buttons) : buttons;
}

} // namespace mite
