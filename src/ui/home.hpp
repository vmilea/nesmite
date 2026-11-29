#pragma once

#include <base/common.hpp>
#include <emu/frontend_emu.hpp>
#include <ui/menu_common.hpp>
#include <ui/settings.hpp>
#include <string_view>

namespace mite {

// What the frontend does after Home::update()
enum HomeAction : u8
{
    HOME_NONE,
    HOME_SAVE_SETTINGS, // the Settings tab was left, or the resolution kept: save them if they changed
    HOME_TRY_RESOLUTION, // change to the settings' resolution, then ask to keep it (Home::ask_keep_resolution())
    HOME_REVERT_RESOLUTION, // change back to the one before, which wasn't kept
    HOME_START_ROM, // Home::entry()
    HOME_OPEN_FOLDER, // Home::entry()
    HOME_PARENT_FOLDER, // B, in a folder with a parent (RomList::has_parent())
    HOME_RETURN_TO_BOOTLOADER, // B at the root, back to pico-bootLoader's menu (MITE_FEATURE_PICO_BOOTLOADER)
    HOME_LOAD_ENTRIES, // the view moved past the entries loaded: load Home::wanted_first() on
};

// The kinds of entries in Home's list, in its order
enum RomEntryKind : u8
{
    ROM_ENTRY_ROM,
    ROM_ENTRY_FOLDER, // shown with a slash after its name
    ROM_ENTRY_RECENT, // the recently opened ROMs, a folder shown as its name only
};

// The entries Home lists, from the frontend: by kind, from the last, then each kind sorted by title
// ignoring case (except for a list of recently opened ROMs)
class RomList
{
public:
    virtual u32 count() const = 0;

    // The entries that title() and kind() can tell now, a run of those counted: Home asks for others
    // with HOME_LOAD_ENTRIES
    virtual u32 first_loaded() const = 0;
    virtual u32 loaded_count() const = 0;

    // As shown: a ROM's file name as rom_title() gives it, or a folder's name
    virtual std::string_view title(u32 index) const = 0;

    virtual RomEntryKind kind(u32 index) const = 0;

    // Shown below the list with an entry focused: the folder listed ("/" for the root) or the entry's,
    // or the list's label without folders
    virtual std::string_view path(u32 focus) const = 0;

    // Whether B goes back to a parent folder
    virtual bool has_parent() const = 0;

protected:
    ~RomList() = default;
};

// A ROM's file name without ".nes" or ".fds" (in any case), as Home shows it
std::string_view rom_title(std::string_view file_name);

// Lines sharing their colors, as the background darkens a step at a time
inline constexpr u32 HOME_BAND_HEIGHT = 10;

// The screen with no game loaded, with tabs for the ROMs, the settings and About. It draws the whole
// picture as the emulator does, line by line, with its own colors (select_home_palette()).
class Home final
{
public:
    // shown below the version on About, if any
    const char* build_info = nullptr;
    // The output's, which the setting changes on A or once it loses the focus (HOME_TRY_RESOLUTION)
    Resolution output_resolution = RESOLUTION_480P;

    // The ROMs tab first, the focus kept from before (on the game just quit), without a message
    void open(const RomList& roms);

    // Focuses an entry of the list, in the view's middle if it can be, among the entries loaded
    void focus(u32 index);

    // Past HOME_LOAD_ENTRIES: the entries the view wants, up to wanted_end() (excluded)
    u32 wanted_first() const
    {
        return wanted_first_;
    }

    u32 wanted_end() const;

    // Moves the view as wanted, as far as the entries now loaded allow
    void entries_loaded();

    // Opens the Settings tab with a setting focused
    void focus_setting(SettingId id);

    // A notice in place of the tab, once the output has changed resolution, asking whether to keep it:
    // until A (HOME_SAVE_SETTINGS), or B or a few seconds (HOME_REVERT_RESOLUTION)
    void ask_keep_resolution();

    // Shows an error (in red) or a status in place of the list's hints, until a button is pressed
    void show_error(const char* text);
    void show_status(const char* text);

    // Once per frame, with controller 1's buttons (as the NES reads them, before the flip). Changes the
    // settings as the Settings tab does.
    HomeAction update(u8 raw_buttons, Settings& settings);

    // The ROM to start or the folder to open
    u32 entry() const
    {
        return list_focus_;
    }

    // Line y of the picture, as indices into home_colors(y)
    void draw_line(u32 y, u8* pixels, const Settings& settings) const;

private:
    enum Tab : u8
    {
        TAB_ROMS,
        TAB_SETTINGS,
        TAB_ABOUT,
        TABS,
    };

    // In place of the tab
    enum Notice : u8
    {
        NOTICE_NONE,
        NOTICE_QUICK_MENU, // before the first game: how to open the quick menu
        NOTICE_KEEP_RESOLUTION,
    };

    const RomList* roms_ = nullptr;
    Tab tab_ = TAB_ROMS;
    Notice notice_ = NOTICE_NONE;
    u16 notice_frames_ = 0; // since the notice showed
    u8 buttons_ = 0; // last update's
    u8 settings_focus_ = 0;
    u16 held_frames_ = 0; // the d-pad's, since pressed in Home (counting from 1)
    HomeAction deferred_ = HOME_NONE; // returned by the next update
    u32 list_focus_ = 0;
    u32 list_first_ = 0; // at the list's top
    u32 wanted_focus_ = 0;
    u32 wanted_first_ = 0;
    u16 slide_frames_ = 0; // since the focus last changed, for sliding a long name
    u16 hints_frames_ = 0; // since the hints' row last changed, for sliding a long path or message
    char message_[64] = "";
    Ramp message_ramp_ = RAMP_ERROR;

    // Keeps the focus and the view among the entries loaded
    void fit_view();

    // Returns the action from the next update, showing for a frame that Home waits, as the frontend
    // then blocks on it
    HomeAction defer(HomeAction action);
};

// The colors of line y, the same for each band of HOME_BAND_HEIGHT lines
ScanlineColors home_colors(u32 y);

// Gives Home the UI's colors (past the NES's), before it draws.
void select_home_palette();

} // namespace mite
