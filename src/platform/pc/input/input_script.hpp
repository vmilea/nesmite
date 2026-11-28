#pragma once

#include <base/common.hpp>
#include <string>
#include <vector>

namespace mite {

// Controller 1 from power-on as text, e.g. "60 A6 54 TR10": steps of the buttons held (letters of
// INPUT_LETTERS, or none) and for how many frames. After the last step, none are held.
inline constexpr char INPUT_LETTERS[] = "ABSTUDLRM"; // A B Select sTart Up Down Left Right, M: quick menu
// M's bit, past the controller's buttons
inline constexpr u16 INPUT_MENU = 1 << 8;

struct InputStep final
{
    u16 buttons;
    u32 frames;
};

// Appends the text's steps. Returns false if it's malformed.
bool parse_input_script(const char* text, std::vector<InputStep>& steps);

// The steps as text, as parse_input_script() reads them
std::string format_input_script(const std::vector<InputStep>& steps);

} // namespace mite
