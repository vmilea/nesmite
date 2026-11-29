// Checks the board's wiring (board.hpp), once per firmware rather than in each file that includes it
#include <platform/pico/board.hpp>
#include <initializer_list>

namespace mite {

static_assert([] {
    for (const NesGamepadGpios& gamepad : NES_GAMEPADS) {
        if (gamepad.clock >= 32 || gamepad.latch >= 32 || gamepad.data >= 32) {
            return false;
        }
    }
#ifdef MITE_LIGHT_GUN_SENSOR_GPIO
    if (LIGHT_GUN_SENSOR_GPIO >= 32 || LIGHT_GUN_TRIGGER_GPIO >= 32) {
        return false;
    }
#endif
    return true;
}(),
    "the NES gamepads' and the light gun's GPIOs must be below 32");

#if defined(MITE_PSRAM_CS_GPIO) && (PICO_RP2040 || !(MITE_PSRAM_CS_GPIO == 0 || MITE_PSRAM_CS_GPIO == 8 || MITE_PSRAM_CS_GPIO == 19 || MITE_PSRAM_CS_GPIO == 47))
#error "The PSRAM's chip select needs an RP2350 GPIO with the XIP_CS1 function: 0, 8, 19 or 47"
#endif

// Two functions share no GPIO, unless no build uses both. A build has one video output and one
// audio output, so two video outputs may share, as two audio outputs may, and the light gun test
// LED (for composite) with HDMI. HDMI and I2S or PWM may too, if the board's HDMI builds play sound
// over HDMI only.
static_assert([] {
    // The outputs a function is for, a bit each: 0 if it is in every build
    struct Builds final
    {
        u32 video;
        u32 audio;
    };
    [[maybe_unused]] constexpr u32 VIDEO_HDMI = 1, VIDEO_COMPOSITE = 2;
    [[maybe_unused]] constexpr u32 AUDIO_HDMI = 1, AUDIO_I2S = 2, AUDIO_PWM = 4;
    constexpr Builds ALWAYS = {0, 0};
    struct Use final
    {
        u64 mask;
        Builds builds;
    };
    Use uses[16] = {};
    u32 count = 0;
    bool fine = true;
    // Whether no build has both (a 0 is in every build)
    auto apart = [](u32 a, u32 b) {
        return a != 0 && b != 0 && (a & b) == 0;
    };
    // A function's GPIOs: each only once, unless shared, as the NES gamepads' clock and latch may be
    auto use = [&](Builds builds, std::initializer_list<u32> gpios, u64 shared = 0) {
        u64 mask = shared;
        for (u32 gpio : gpios) {
            fine = fine && gpio < NUM_BANK0_GPIOS && (mask >> gpio & 1) == 0;
            mask |= gpio < 64 ? 1ull << gpio : 0;
        }
        fine = fine && (shared >> NUM_BANK0_GPIOS) == 0;
        for (u32 i = 0; i < count; i++) {
            bool never_together = apart(builds.video, uses[i].builds.video) || apart(builds.audio, uses[i].builds.audio);
            fine = fine && ((uses[i].mask & mask) == 0 || never_together);
        }
        uses[count++] = {mask, builds};
    };
#ifdef MITE_HDMI_LANE_GPIOS
#ifdef MITE_HDMI_AUDIO_ONLY
    constexpr Builds HDMI = {VIDEO_HDMI, AUDIO_HDMI};
#else
    constexpr Builds HDMI = {VIDEO_HDMI, 0};
#endif
    use(HDMI, {HDMI_LANE_GPIOS[0], HDMI_LANE_GPIOS[0] + 1, HDMI_LANE_GPIOS[1], HDMI_LANE_GPIOS[1] + 1, HDMI_LANE_GPIOS[2], HDMI_LANE_GPIOS[2] + 1, HDMI_CLOCK_GPIO, HDMI_CLOCK_GPIO + 1});
#ifdef MITE_HDMI_DDC_GPIOS
    use(HDMI, {HDMI_DDC_GPIOS[0], HDMI_DDC_GPIOS[1]});
#endif
#endif
#ifdef MITE_COMPOSITE_GPIO_BASE
    use({VIDEO_COMPOSITE, 0}, {COMPOSITE_GPIO_BASE, COMPOSITE_GPIO_BASE + 1, COMPOSITE_GPIO_BASE + 2, COMPOSITE_GPIO_BASE + 3, COMPOSITE_GPIO_BASE + 4});
#endif
#ifdef MITE_I2S_DATA_GPIO
    use({0, AUDIO_I2S}, {I2S_DATA_GPIO, I2S_CLOCK_GPIO, I2S_CLOCK_GPIO + 1});
#endif
#ifdef MITE_PWM_AUDIO_GPIO
    use({0, AUDIO_PWM}, {PWM_AUDIO_GPIO, PWM_AUDIO_GPIO + 1});
#endif
    if (SD_CARD) {
        use(ALWAYS, {SD_CARD->clock, SD_CARD->out, SD_CARD->in, SD_CARD->select}, SD_CARD->unused);
    }
    if (!NES_GAMEPADS.empty()) {
        u64 shared = 0;
        for (const NesGamepadGpios& gamepad : NES_GAMEPADS) {
            shared |= gpio_mask(gamepad.clock, gamepad.latch);
        }
        for (const NesGamepadGpios& gamepad : NES_GAMEPADS) {
            use(ALWAYS, {gamepad.data}, shared);
            shared = 0;
        }
    }
#ifdef MITE_LIGHT_GUN_SENSOR_GPIO
    if (LIGHT_GUN_TRIGGER_HAS_DEDICATED_PIN) {
        use(ALWAYS, {LIGHT_GUN_SENSOR_GPIO, LIGHT_GUN_TRIGGER_GPIO});
    } else {
        use(ALWAYS, {LIGHT_GUN_SENSOR_GPIO});
    }
#endif
#ifdef MITE_LIGHT_GUN_TEST_LED_GPIO
    use({VIDEO_COMPOSITE, 0}, {LIGHT_GUN_TEST_LED_GPIO});
#endif
#ifdef MITE_PIO_USB_GPIO
    use(ALWAYS, {PIO_USB_GPIO, PIO_USB_GPIO + 1});
#ifdef MITE_PIO_USB_POWER_GPIO
    use(ALWAYS, {PIO_USB_POWER_GPIO});
#endif
#endif
#ifdef MITE_PSRAM_CS_GPIO
    use(ALWAYS, {PSRAM_CS_GPIO});
#endif
#ifdef ADAFRUIT_FRUIT_JAM
    use(ALWAYS, {ADAFRUIT_FRUIT_JAM_PERIPH_RESET_PIN}); // held low (main.cpp)
#endif
    return fine;
}(),
    "two functions share a GPIO, or one the chip doesn't have");

} // namespace mite
