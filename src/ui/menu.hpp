#pragma once

#include <base/common.hpp>
#include <ui/menu_common.hpp>
#include <ui/settings.hpp>

namespace mite {

// What the frontend does after Menu::update()
enum MenuAction : u8
{
    MENU_NONE,
    MENU_SETTINGS_CHANGED, // apply them
    MENU_SPEED_CHANGED, // Menu::speed()
    // the picker stays until Menu::slot_done():
    MENU_SAVE_STATE, // in Menu::slot()
    MENU_LOAD_STATE, // from Menu::slot()
    // the menu closed, the game to resume after:
    MENU_RESUME,
    MENU_INSERT_DISK, // Menu::disk_side()
    MENU_RESET,
    MENU_QUIT, // without resuming
};

inline constexpr u32 SAVE_SLOTS = 8;
// 0 for half speed, else NES frames per frame
inline constexpr u8 MAX_SPEED = 4;
inline constexpr u32 TOAST_MS = 3000;
// the toasts' strip of overlay rows, clear of the borders that TVs hide, with the text in the middle
inline constexpr u32 TOAST_FIRST_ROW = 19;
inline constexpr u32 TOAST_ROWS = 3;

// The in-game menus, drawn in the overlay over the paused game: the quick menu, the save-slot picker
// and the settings. And toasts: a strip near the bottom for a few seconds, over the game or the menus.
class Menu final
{
public:
    // For a new game: the selection starts over.
    void reset();

    // used_slots: a bit per slot with a save; newest_slot: the one written last (from 0), which the
    // picker focuses until a slot is saved or loaded. Without storage (!can_save), Save state and
    // Load state are dim and skipped. An FDS game with several disk sides (emu_disk_side_count())
    // gets an entry to insert the next one after disk_side.
    void open(bool can_save, u32 used_slots, u32 newest_slot, u8 speed, u8 max_speed, u8 disk_sides, u8 disk_side, const Settings& settings);

    // As B does in the quick menu (e.g. a key that toggles it)
    void close();

    // Shown from the next tick(), for TOAST_MS from then or until a button is pressed in the menus.
    // Replaces the toast shown, if any.
    void toast(const char* text);

    // After MENU_SAVE_STATE or MENU_LOAD_STATE: closes the menu, or toasts the failure (error) over the
    // picker
    void slot_done(const char* error);

    // Whether tick() will change the overlay (e.g. to wait for the output's vertical blank)
    bool tick_draws(u32 now_ms) const
    {
        return toast_[0] != 0 && (toast_new_ || (s32)(now_ms - toast_end_) >= 0);
    }

    // In a game, the menu open or not, before update(): shows and ends the toasts. Once per frame, or
    // only when tick_draws(). now_ms: a clock in milliseconds.
    void tick(u32 now_ms, const Settings& settings);

    bool is_open() const
    {
        return screen_ != SCREEN_CLOSED;
    }

    // Once per frame while open, with controller 1's buttons (as the NES reads them, before the flip).
    // Changes the settings as the menus do.
    MenuAction update(u8 raw_buttons, Settings& settings);

    u32 slot() const
    {
        return slot_;
    }

    u8 speed() const
    {
        return speed_;
    }

    u8 disk_side() const
    {
        return disk_side_;
    }

private:
    enum Screen : u8
    {
        SCREEN_CLOSED,
        SCREEN_QUICK,
        SCREEN_SAVE,
        SCREEN_LOAD,
        SCREEN_SETTINGS,
        SCREEN_HELP, // the shortcuts
    };

    static constexpr u8 NO_SLOT = 0xFF;

    void draw(const Settings& settings) const;
    void draw_screen(const Settings& settings) const;

    // whether the quick menu shows the entry, and whether it can be focused
    bool quick_entry_shown(u32 entry) const;
    bool quick_entry_enabled(u32 entry) const;

    Screen screen_ = SCREEN_CLOSED;
    bool toast_new_ = false; // its time starts at the next tick()
    bool can_save_ = true;
    bool drawn_crt_picture_ = false; // the window's size can change the settings listed
    u8 buttons_ = 0; // last update's
    u8 held_frames_ = 0; // the d-pad's left or right, since pressed (counting from 1)
    u8 quick_focus_ = 0;
    u8 settings_focus_ = 0;
    u8 speed_ = 1;
    u8 max_speed_ = MAX_SPEED;
    u8 disk_sides_ = 0;
    u8 disk_side_ = 0;
    u8 used_slots_ = 0;
    u8 newest_slot_ = 0;
    u8 last_slot_ = NO_SLOT; // saved or loaded since the game started
    u8 slot_ = 0; // focused in the picker
    u32 toast_end_ = 0;
    char toast_[OVERLAY_COLUMNS + 1] = {}; // empty without a toast
};

} // namespace mite
