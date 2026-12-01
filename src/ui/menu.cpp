#include <ui/menu.hpp>
#include <ui/menu_common.hpp>
#include <ui/overlay.hpp>
#include <cstdio>
#include <cstring>

namespace mite {

enum QuickEntry : u8
{
    QUICK_DISK,
    QUICK_SAVE,
    QUICK_LOAD,
    QUICK_SPEED,
    QUICK_SETTINGS,
    QUICK_RESET,
    QUICK_HELP,
    QUICK_QUIT,
    QUICK_ENTRIES,
};

static constexpr const char* QUICK_LABELS[QUICK_ENTRIES] = {nullptr, "SAVE STATE", "LOAD STATE", "SPEED", "SETTINGS", "RESET", "HELP", "QUIT"};
static constexpr const char* SPEED_LABELS[MAX_SPEED + 1] = {"0.5X", "1X", "2X", "3X", "4X"};

// Holding Select hides the settings submenu, for a look at the game (the arrows still change values).
static constexpr const char* PREVIEW_TIP = "HOLD " TEXT_ICON_SELECT " TO PREVIEW.";

MITE_COLD void Menu::reset()
{
    quick_focus_ = QUICK_SAVE;
    settings_focus_ = 0;
    last_slot_ = NO_SLOT;
    toast_[0] = 0;
}

MITE_COLD bool Menu::quick_entry_shown(u32 entry) const
{
    return entry != QUICK_DISK || disk_sides_ >= 2;
}

MITE_COLD bool Menu::quick_entry_enabled(u32 entry) const
{
    return quick_entry_shown(entry) && (can_save_ || (entry != QUICK_SAVE && entry != QUICK_LOAD));
}

MITE_COLD void Menu::open(bool can_save, u32 used_slots, u32 newest_slot, u8 speed, u8 max_speed, u8 disk_sides, u8 disk_side, const Settings& settings)
{
    screen_ = SCREEN_QUICK;
    buttons_ = 0xFF; // those held count once pressed again
    held_frames_ = 0;
    can_save_ = can_save;
    disk_sides_ = disk_sides;
    disk_side_ = disk_side;
    if (!quick_entry_enabled(quick_focus_)) {
        quick_focus_ = QUICK_SPEED;
    }
    used_slots_ = (u8)used_slots;
    newest_slot_ = (u8)newest_slot;
    speed_ = speed;
    max_speed_ = max_speed;
    drawn_crt_picture_ = crt_picture;
    draw(settings);
}

MITE_COLD void Menu::close()
{
    screen_ = SCREEN_CLOSED;
    toast_[0] = 0;
    overlay.shown = false;
}

MITE_COLD void Menu::toast(const char* text)
{
    snprintf(toast_, sizeof(toast_), "%s", text);
    toast_new_ = true;
}

MITE_COLD void Menu::slot_done(const char* error)
{
    if (error != nullptr) {
        toast(error);
    } else {
        close();
    }
}

MITE_COLD void Menu::tick(u32 now_ms, const Settings& settings)
{
    if (!tick_draws(now_ms)) {
        return;
    }
    if (toast_new_) {
        toast_new_ = false;
        toast_end_ = now_ms + TOAST_MS;
    } else {
        toast_[0] = 0;
    }
    draw(settings);
}

MITE_COLD MenuAction Menu::update(u8 raw_buttons, Settings& settings)
{
    settings_focus_ = (u8)focusable_setting(settings, settings_focus_, true);
    u8 buttons = menu_input(raw_buttons, settings);
    u32 previous = buttons_;
    u32 pressed = buttons & ~previous;
    buttons_ = buttons;
    bool forward = (pressed & (BUTTON_DOWN | BUTTON_RIGHT)) != 0;
    bool horizontal_pressed = (pressed & (BUTTON_LEFT | BUTTON_RIGHT)) != 0;
    u32 vertical = buttons & (BUTTON_UP | BUTTON_DOWN);
    held_frames_ = (u16)dpad_held_frames(held_frames_, buttons, pressed);
    bool redraw = drawn_crt_picture_ != crt_picture;
    drawn_crt_picture_ = crt_picture;
    // in the picker, loading only reaches used slots (if any)
    auto step_slot = [&](bool forward) {
        u32 slot = slot_;
        do {
            slot = wrap_step(slot, SAVE_SLOTS, forward);
        } while (screen_ == SCREEN_LOAD && (used_slots_ >> slot & 1) == 0 && slot != slot_);
        if (screen_ == SCREEN_SAVE || (used_slots_ >> slot & 1) != 0) {
            slot_ = (u8)slot;
        }
    };

    MenuAction action = MENU_NONE;
    u32 menu_combo = BUTTON_SELECT | BUTTON_START;
    if ((buttons & menu_combo) == menu_combo && (pressed & menu_combo) != 0) {
        action = MENU_RESUME;
    } else if (screen_ == SCREEN_QUICK) {
        if ((pressed & BUTTON_B) != 0) {
            action = MENU_RESUME;
        } else if ((pressed & BUTTON_A) != 0) {
            switch (quick_focus_) {
            case QUICK_SAVE:
            case QUICK_LOAD:
                screen_ = quick_focus_ == QUICK_SAVE ? SCREEN_SAVE : SCREEN_LOAD;
                // where the game in play comes from
                slot_ = last_slot_ != NO_SLOT ? last_slot_ : newest_slot_;
                if (screen_ == SCREEN_LOAD && (used_slots_ >> slot_ & 1) == 0) {
                    step_slot(true); // loading only reaches used slots
                }
                break;
            case QUICK_DISK:
                disk_side_ = (u8)wrap_step(disk_side_, disk_sides_, true);
                action = MENU_INSERT_DISK;
                break;
            case QUICK_SETTINGS:
                screen_ = SCREEN_SETTINGS;
                break;
            case QUICK_RESET:
                action = MENU_RESET;
                break;
            case QUICK_HELP:
                screen_ = SCREEN_HELP;
                break;
            case QUICK_QUIT:
                action = MENU_QUIT;
                break;
            default:
                break;
            }
        } else if (vertical != 0) {
            redraw |= hold_step(quick_focus_, (vertical & BUTTON_DOWN) != 0, held_frames_, MENU_REPEAT_FRAMES, [&](u32 entry, bool down) {
                do {
                    entry = wrap_step(entry, QUICK_ENTRIES, down);
                } while (!quick_entry_enabled(entry));
                return entry;
            });
        } else if (horizontal_pressed && quick_focus_ == QUICK_SPEED) {
            speed_ = (u8)wrap_step(speed_, max_speed_ + 1, forward);
            action = MENU_SPEED_CHANGED;
        }
    } else if (screen_ == SCREEN_SAVE || screen_ == SCREEN_LOAD) {
        if (horizontal_pressed) {
            step_slot(forward);
        } else if ((pressed & BUTTON_B) != 0) {
            screen_ = SCREEN_QUICK;
        } else if ((pressed & BUTTON_A) != 0 && (screen_ == SCREEN_SAVE || (used_slots_ >> slot_ & 1) != 0)) {
            action = screen_ == SCREEN_SAVE ? MENU_SAVE_STATE : MENU_LOAD_STATE;
            last_slot_ = slot_;
        }
    } else if (screen_ == SCREEN_SETTINGS) {
        if ((pressed & BUTTON_B) != 0) {
            screen_ = SCREEN_QUICK;
        } else if (vertical != 0) {
            redraw |= hold_step(settings_focus_, (vertical & BUTTON_DOWN) != 0, held_frames_, MENU_REPEAT_FRAMES, [&](u32 setting, bool down) {
                return step_setting(settings, setting, true, down);
            });
        } else if (change_setting(settings, settings_focus_, buttons, pressed, held_frames_)) {
            action = MENU_SETTINGS_CHANGED;
            redraw = true; // a number repeats while held
        }
    } else if (screen_ == SCREEN_HELP) {
        if ((pressed & (BUTTON_A | BUTTON_B)) != 0) {
            screen_ = SCREEN_QUICK;
        }
    }

    if (action >= MENU_RESUME) {
        screen_ = SCREEN_CLOSED;
    }
    if (pressed != 0) {
        toast_[0] = 0;
    }
    if (redraw || pressed != 0 || ((previous ^ buttons) & BUTTON_SELECT) != 0) {
        draw(settings);
    }
    return action;
}

MITE_COLD void Menu::draw(const Settings& settings) const
{
    overlay_clear();
    bool menu_shown = screen_ != SCREEN_CLOSED && !(screen_ == SCREEN_SETTINGS && (buttons_ & BUTTON_SELECT) != 0);
    if (menu_shown) {
        draw_screen(settings);
    }
    if (toast_[0] != 0) {
        // over the settings' tips, if any
        for (u32 row = TOAST_FIRST_ROW; row < TOAST_FIRST_ROW + TOAST_ROWS; row++) {
            for (OverlayCell& cell : overlay.cells[row]) {
                cell = {0, RAMP_TEXT};
            }
            overlay.brightness[row] = BRIGHTNESS_BAND;
        }
        overlay_text((OVERLAY_COLUMNS - text_cells(toast_)) / 2, TOAST_FIRST_ROW + TOAST_ROWS / 2, toast_, RAMP_ACCENT);
    }
    overlay.shown = menu_shown || toast_[0] != 0;
}

MITE_COLD void Menu::draw_screen(const Settings& settings) const
{
    // the game dimmed, darker in the band's rows [first, end)
    auto band = [](u32 first, u32 end) {
        for (u32 row = 0; row < OVERLAY_ROWS; row++) {
            overlay.brightness[row] = (first <= row && row < end) ? BRIGHTNESS_BAND : BRIGHTNESS_BEHIND_MENU;
        }
    };
    auto put = [](u32 column, u32 row, u8 glyph, Ramp ramp) {
        overlay.cells[row][column] = {glyph, ramp};
    };
    static constexpr u32 TITLE_ROW = 9; // of the picker and the help
    auto title = [](const char* text) {
        overlay_text((OVERLAY_COLUMNS - text_cells(text)) / 2, TITLE_ROW, text, RAMP_TEXT);
    };
    // a value at column, with arrows a space outside it while focused
    auto field = [&](u32 column, u32 row, const char* value, Ramp ramp, bool focused) {
        overlay_text(column, row, value, ramp);
        if (focused) {
            put(column - 2, row, GLYPH_LARROW, ramp);
            put(column + (u32)strlen(value) + 1, row, GLYPH_RARROW, ramp);
        }
    };

    switch (screen_) {
    case SCREEN_QUICK: {
        static constexpr u32 WIDTH = 14, FIRST_ROW = 9;
        u32 column = (OVERLAY_COLUMNS - WIDTH) / 2;
        u32 row = FIRST_ROW;
        for (u32 i = 0; i < QUICK_ENTRIES; i++) {
            if (!quick_entry_shown(i)) {
                continue;
            }
            Ramp ramp = i == quick_focus_ ? RAMP_ACCENT : quick_entry_enabled(i) ? RAMP_TEXT
                                                                                 : RAMP_DIM;
            if (i == QUICK_DISK) {
                // the side going in, as the disk's label names it
                u32 next = wrap_step(disk_side_, disk_sides_, true);
                char label[24];
                if (disk_sides_ == 2) {
                    snprintf(label, sizeof(label), "FLIP TO SIDE %c", (char)('A' + next));
                } else {
                    snprintf(label, sizeof(label), "INSERT DISK %u%c", (uint)(next / 2 + 1), (char)('A' + next % 2));
                }
                overlay_text(column, row, label, ramp);
            } else {
                overlay_text(column, row, QUICK_LABELS[i], ramp);
            }
            if (i == QUICK_SPEED) {
                field(column + 8, row, SPEED_LABELS[speed_], ramp, i == quick_focus_);
            }
            row++;
        }
        band(FIRST_ROW - 1, row + 1);
        break;
    }
    case SCREEN_SAVE:
    case SCREEN_LOAD: {
        static constexpr u32 SLOTS_ROW = 11, SPACING = 4;
        title(screen_ == SCREEN_SAVE ? "SAVE STATE" : "LOAD STATE");
        u32 first = (OVERLAY_COLUMNS - (SPACING * (SAVE_SLOTS - 1) + 1)) / 2;
        u32 reachable = screen_ == SCREEN_LOAD ? (u32)__builtin_popcount(used_slots_) : SAVE_SLOTS;
        for (u32 i = 0; i < SAVE_SLOTS; i++) {
            u32 column = first + SPACING * i;
            bool focused = i == slot_ && reachable != 0;
            Ramp ramp = focused               ? RAMP_ACCENT
                : (used_slots_ >> i & 1) != 0 ? RAMP_TEXT
                                              : RAMP_DIM;
            char name[2] = {(char)('1' + i), 0};
            overlay_text(column, SLOTS_ROW, name, ramp);
            if (focused) {
                // with a single save the arrows have nowhere to go
                Ramp arrows = reachable == 1 ? RAMP_DIM : ramp;
                put(column - 1, SLOTS_ROW, GLYPH_LARROW, arrows);
                put(column + 1, SLOTS_ROW, GLYPH_RARROW, arrows);
            }
        }
        band(TITLE_ROW - 1, SLOTS_ROW + 2);
        break;
    }
    case SCREEN_SETTINGS: {
        static constexpr u32 FIRST_ROW = 8, LABEL_COLUMN = 2, VALUE_COLUMN = 21;
        u32 focus = focusable_setting(settings, settings_focus_, true);
        u32 row = FIRST_ROW - 1;
        for (u32 i = 0; i < SETTING_COUNT; i++) {
            if (!setting_listed(settings, i, true)) {
                continue;
            }
            row++;
            Ramp ramp = i == focus ? RAMP_ACCENT : RAMP_TEXT;
            overlay_text(LABEL_COLUMN, row, SETTING_ENTRIES[i].label, ramp);
            char text[SETTING_TEXT_CAPACITY];
            field(VALUE_COLUMN, row, setting_text(settings, i, text), ramp, i == focus);
        }
        const SettingEntry& focused = SETTING_ENTRIES[focus];
        // two blank rows above the tip
        u32 tip_row = row + 3;
        u32 tip_lines = 0;
        if (focused.previewable) {
            overlay_hint(LABEL_COLUMN, tip_row + tip_lines++, PREVIEW_TIP);
        }
        for (u32 j = 0; j < focused.tip_lines; j++) {
            overlay_hint(LABEL_COLUMN, tip_row + tip_lines++, focused.tip[j]);
        }
        band(FIRST_ROW - 1, tip_row + tip_lines + 1);
        break;
    }
    case SCREEN_HELP: {
        title("SHORTCUTS");
        u32 row = TITLE_ROW + 2;
        static constexpr u32 COLUMN = (OVERLAY_COLUMNS - shortcut_table_cells(0)) / 2;
        layout_shortcuts(0, [&](u32 cell, u32 line, const char* text) {
            overlay_text(COLUMN + cell, row + line, text, RAMP_TEXT);
        });
        band(TITLE_ROW - 1, row + (u32)std::size(SHORTCUTS) + 1);
        break;
    }
    default:
        break;
    }
}

} // namespace mite
