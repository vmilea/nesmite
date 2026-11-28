#include <ui/overlay.hpp>

namespace mite {

Overlay overlay;

MITE_COLD void overlay_clear()
{
    for (auto& row : overlay.cells) {
        for (auto& cell : row) {
            cell = {0, RAMP_TEXT};
        }
    }
    for (u8& brightness : overlay.brightness) {
        brightness = BRIGHTNESS_FULL;
    }
}

MITE_COLD static void put_text(u32 column, u32 row, const char* text, Ramp ramp, Ramp icon_ramp)
{
    for (; *text != 0; text++) {
        for (u32 cell = 0; cell < character_cells(*text) && column < OVERLAY_COLUMNS; cell++, column++) {
            overlay.cells[row][column] = {character_glyph(*text, cell), font_icon(*text) != nullptr ? icon_ramp : ramp};
        }
    }
}

MITE_COLD void overlay_text(u32 column, u32 row, const char* text, Ramp ramp)
{
    put_text(column, row, text, ramp, ramp);
}

MITE_COLD void overlay_hint(u32 column, u32 row, const char* text)
{
    put_text(column, row, text, RAMP_DIM, RAMP_TEXT);
}

} // namespace mite
