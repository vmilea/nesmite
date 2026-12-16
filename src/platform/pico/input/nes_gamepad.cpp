#include <platform/pico/input/nes_gamepad.hpp>
#include <platform/common/input/gamepad_input.hpp>
#include <platform/pico/board.hpp>
#include <hardware/clocks.h>
#include <hardware/gpio.h>

namespace mite {

// About the NES timing, which clones are made for: the latch pulse, then the low and high halves of
// each clock pulse, after which the next button is on the data line
static constexpr u32 LATCH_NS = 2000;
static constexpr u32 CLOCK_HALF_NS = 1000;

// A NES gamepad sends A, B, Select, Start, Up, Down, Left and Right, then reads pressed (released on
// some clones). A SNES gamepad sends B, Y, Select, Start, the directions, A, X, L and R, then its ID
// (4 released bits), then reads pressed.
static constexpr u32 READ_BITS = 17;
static constexpr u32 SNES_ID_MASK = 0x1F000;
static constexpr u32 SNES_ID = 0x10000;

// The gamepads may share GPIOs
static constexpr u64 gamepads_mask(u32 NesGamepadGpios::* gpio)
{
    u64 mask = 0;
    for (const NesGamepadGpios& gamepad : NES_GAMEPADS) {
        mask |= gpio_mask(gamepad.*gpio);
    }
    return mask;
}

static constexpr u64 LATCH_MASK = gamepads_mask(&NesGamepadGpios::latch);
static constexpr u64 CLOCK_MASK = gamepads_mask(&NesGamepadGpios::clock);
static constexpr u64 DATA_MASK = gamepads_mask(&NesGamepadGpios::data);

// in system clock cycles
static u32 latch_cycles;
static u32 clock_half_cycles;

MITE_COLD void nes_gamepads_start()
{
    u32 cycles_per_us = clock_get_hz(clk_sys) / 1000000;
    latch_cycles = LATCH_NS * cycles_per_us / 1000;
    clock_half_cycles = CLOCK_HALF_NS * cycles_per_us / 1000;
    gpio_init_mask64(LATCH_MASK | CLOCK_MASK | DATA_MASK);
    gpio_set_mask64(CLOCK_MASK); // idles high
    gpio_set_dir_out_masked64(LATCH_MASK | CLOCK_MASK);
    for (const NesGamepadGpios& gamepad : NES_GAMEPADS) {
        gpio_pull_up(gamepad.data);
    }
#ifdef MITE_LIGHT_GUN_SENSOR_GPIO
    gpio_init(LIGHT_GUN_SENSOR_GPIO);
    gpio_pull_up(LIGHT_GUN_SENSOR_GPIO);
    if (LIGHT_GUN_TRIGGER_HAS_DEDICATED_PIN) {
        gpio_init(LIGHT_GUN_TRIGGER_GPIO);
        gpio_pull_up(LIGHT_GUN_TRIGGER_GPIO);
    }
#endif
}

// A gamepad's shift register loads the buttons while the latch is high, then shifts the next one
// out on each rising edge of the clock. The data line is low for a pressed button.
u32 nes_gamepads_read()
{
    if (NES_GAMEPADS.empty()) {
        return 0;
    }
    gpio_set_mask64(LATCH_MASK);
    busy_wait_at_least_cycles(latch_cycles);
    gpio_clr_mask64(LATCH_MASK);
    busy_wait_at_least_cycles(clock_half_cycles);
    std::array<u32, NES_GAMEPADS.size()> pressed = {};
    for (u32 i = 0; i < READ_BITS; i++) {
        for (u32 gamepad = 0; gamepad < NES_GAMEPADS.size(); gamepad++) {
            pressed[gamepad] |= (u32)!gpio_get(NES_GAMEPADS[gamepad].data) << i;
        }
        gpio_clr_mask64(CLOCK_MASK);
        busy_wait_at_least_cycles(clock_half_cycles);
        gpio_set_mask64(CLOCK_MASK);
        busy_wait_at_least_cycles(clock_half_cycles);
    }
    u32 buttons = 0;
    for (u32 gamepad = 0; gamepad < NES_GAMEPADS.size(); gamepad++) {
        u32 bits = pressed[gamepad];
        u32 gamepad_buttons = bits & 0xFF; // a NES gamepad, laid out as GamepadState
        if ((bits & SNES_ID_MASK) == SNES_ID) {
            gamepad_buttons = (bits & 0xFC) | (bits & 1 ? GAMEPAD_SOUTH : 0) | (bits & 2 ? GAMEPAD_WEST : 0) |
                (bits & 0x100 ? GAMEPAD_EAST : 0) | (bits & 0x200 ? GAMEPAD_NORTH : 0) |
                (bits & 0x400 ? GAMEPAD_L1 : 0) | (bits & 0x800 ? GAMEPAD_R1 : 0);
        }
        buttons |= gamepad_buttons << (16 * gamepad);
    }
    return buttons;
}

} // namespace mite
