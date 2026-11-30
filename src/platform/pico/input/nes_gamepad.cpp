#include <platform/pico/input/nes_gamepad.hpp>
#include <platform/pico/board.hpp>
#include <hardware/clocks.h>
#include <hardware/gpio.h>

namespace mite {

// About the NES timing, which clones are made for: the latch pulse, then the low and high halves of
// each clock pulse, after which the next button is on the data line
static constexpr u32 LATCH_NS = 2000;
static constexpr u32 CLOCK_HALF_NS = 1000;

// The gamepads may share GPIOs
static constexpr u32 gamepads_mask(u32 NesGamepadGpios::* gpio)
{
    u32 mask = 0;
    for (const NesGamepadGpios& gamepad : NES_GAMEPADS) {
        mask |= 1u << (gamepad.*gpio);
    }
    return mask;
}

static constexpr u32 LATCH_MASK = gamepads_mask(&NesGamepadGpios::latch);
static constexpr u32 CLOCK_MASK = gamepads_mask(&NesGamepadGpios::clock);
static constexpr u32 DATA_MASK = gamepads_mask(&NesGamepadGpios::data);

// in system clock cycles
static u32 latch_cycles;
static u32 clock_half_cycles;

MITE_COLD void nes_gamepads_start()
{
    u32 cycles_per_us = clock_get_hz(clk_sys) / 1000000;
    latch_cycles = LATCH_NS * cycles_per_us / 1000;
    clock_half_cycles = CLOCK_HALF_NS * cycles_per_us / 1000;
    gpio_init_mask(LATCH_MASK | CLOCK_MASK | DATA_MASK);
    gpio_set_mask(CLOCK_MASK); // idles high
    gpio_set_dir_out_masked(LATCH_MASK | CLOCK_MASK);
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
u16 nes_gamepads_read()
{
    if (NES_GAMEPADS.empty()) {
        return 0;
    }
    gpio_set_mask(LATCH_MASK);
    busy_wait_at_least_cycles(latch_cycles);
    gpio_clr_mask(LATCH_MASK);
    busy_wait_at_least_cycles(clock_half_cycles);
    u32 pressed = 0;
    for (u32 i = 0; i < 8; i++) {
        u32 lines = ~gpio_get_all();
        for (u32 gamepad = 0; gamepad < NES_GAMEPADS.size(); gamepad++) {
            pressed |= ((lines >> NES_GAMEPADS[gamepad].data) & 1) << (8 * gamepad + i);
        }
        gpio_clr_mask(CLOCK_MASK);
        busy_wait_at_least_cycles(clock_half_cycles);
        gpio_set_mask(CLOCK_MASK);
        busy_wait_at_least_cycles(clock_half_cycles);
    }
    return (u16)pressed;
}

} // namespace mite
