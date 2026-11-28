#include <platform/pc/input/input_script.hpp>
#include <cstdlib>
#include <cstring>

namespace mite {

bool parse_input_script(const char* text, std::vector<InputStep>& steps)
{
    for (const char* p = text;;) {
        p += strspn(p, " ");
        if (*p == 0) {
            return true;
        }
        u16 buttons = 0;
        for (const char* letter; *p != 0 && (letter = strchr(INPUT_LETTERS, *p)) != nullptr; p++) {
            buttons |= 1 << (letter - INPUT_LETTERS);
        }
        char* end;
        unsigned long frames = strtoul(p, &end, 10);
        if (*p < '0' || *p > '9' || frames == 0 || (*end != ' ' && *end != 0)) {
            return false;
        }
        steps.push_back({buttons, (u32)frames});
        p = end;
    }
}

std::string format_input_script(const std::vector<InputStep>& steps)
{
    std::string text;
    for (size_t i = 0; i < steps.size(); i++) {
        text += i == 0 ? "" : " ";
        for (u32 bit = 0; bit < strlen(INPUT_LETTERS); bit++) {
            if ((steps[i].buttons >> bit & 1) != 0) {
                text += INPUT_LETTERS[bit];
            }
        }
        text += std::to_string(steps[i].frames);
    }
    return text;
}

} // namespace mite
