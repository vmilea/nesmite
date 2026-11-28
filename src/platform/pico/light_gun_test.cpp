#include <platform/pico/board.hpp>
#include <pico/stdlib.h>
#include <cstdio>
#include <iterator>

using namespace mite;

// Measures the light gun's light sensor against an LED flashed in front of its lens, as a CRT's
// picture would flash under it, then the trigger while the LED stays lit, and reports over RTT to
// scripts/device.py's light_gun_test.

extern "C" {
// 1 once started (RTT ready), 2 once the report is complete
MITE_EXPORT volatile u32 light_gun_test_state;
}

namespace {

constexpr uint LED = LIGHT_GUN_TEST_LED_GPIO;
constexpr uint SENSOR = LIGHT_GUN_SENSOR_GPIO; // high: light seen
constexpr uint TRIGGER = LIGHT_GUN_TRIGGER_GPIO; // high: pressed
constexpr uint FRAME_US = 16639; // NTSC
constexpr uint FLASHES = 60;
// The beam crosses the gun's view in a few scanlines, the phosphor glows a little longer. 0: no flash,
// to see whether the sensor fires on its own.
constexpr uint FLASH_US[] = {0, 50, 100, 200, 400, 700, 1000};
constexpr uint NONE = ~0u;
constexpr uint TRIGGER_US = 10'000'000;
constexpr uint QUIET_US = 30'000; // after a press or release's last edge

struct Range final
{
    uint count = 0;
    uint min = NONE;
    uint max = 0;

    void add(uint value)
    {
        count++;
        min = value < min ? value : min;
        max = value > max ? value : max;
    }
};

struct Step final
{
    uint seen = 0; // flashes the sensor line rose after
    Range delay; // from the LED on to the line rising
    Range high; // how long the line stayed high
    uint long_high = 0; // still high when the next flash was due
    uint extra_rises = 0; // after the first, in a frame
};

// A press or a release, with the switch's bounce
struct TriggerChange final
{
    bool pressed;
    uint edges;
    uint at; // since the window opened
    uint bounce_us; // from the first edge to the last
};

} // namespace

int main()
{
    stdio_init_all();
    gpio_init(LED);
    gpio_set_dir(LED, GPIO_OUT);
    gpio_set_drive_strength(LED, GPIO_DRIVE_STRENGTH_12MA);
    for (uint gpio : {SENSOR, TRIGGER}) {
        gpio_init(gpio);
        gpio_pull_up(gpio); // as the firmware does: the gun only pulls its lines low
    }
    light_gun_test_state = 1;
    sleep_ms(500); // the gun's power settles

    printf("Light gun test: LED on GP%u, sensor on GP%u, trigger on GP%u, %u flashes per step\n", LED, SENSOR, TRIGGER, FLASHES);
    printf("Flash  Seen   Delay us   High us    Long  Extra\n");
    for (uint width : FLASH_US) {
        Step step;
        uint start = time_us_32(); // after printing, which takes longer than a short flash
        for (uint frame = 0; frame < FLASHES; frame++) {
            bool lit = gpio_get(SENSOR);
            uint rise = NONE, fall = NONE, rises = 0;
            gpio_put(LED, width != 0);
            for (;;) {
                uint t = time_us_32() - start;
                if (t >= width) {
                    gpio_put(LED, false);
                }
                if (t >= FRAME_US) {
                    break;
                }
                if (gpio_get(SENSOR) != lit) {
                    lit = !lit;
                    if (lit) {
                        rise = rises++ == 0 ? t : rise;
                    } else if (rise != NONE && fall == NONE) {
                        fall = t;
                    }
                }
            }
            start += FRAME_US;
            if (rises != 0) {
                step.seen++;
                step.delay.add(rise);
                step.extra_rises += rises - 1;
                if (fall != NONE) {
                    step.high.add(fall - rise);
                } else {
                    step.long_high++;
                }
            }
        }
        auto range = [](char (&out)[24], const Range& r) {
            if (r.count == 0) {
                snprintf(out, sizeof(out), "-");
            } else {
                snprintf(out, sizeof(out), "%u-%u", r.min, r.max);
            }
        };
        char delay[24], high[24];
        range(delay, step.delay);
        range(high, step.high);
        printf("%4u   %2u/%u  %-10s %-10s %4u  %5u\n", width, step.seen, FLASHES, delay, high, step.long_high, step.extra_rises);
    }
    printf("Delay: from the LED on to the sensor line rising. High: how long it stayed high. Long: still high\n"
           "when the next flash was due. Extra: rises after the first in a frame.\n");

    // The LED stays lit while the window is open: the user's cue to pull the trigger
    TriggerChange changes[32];
    uint count = 0;
    bool pressed = gpio_get(TRIGGER);
    gpio_put(LED, true);
    uint start = time_us_32(), last = 0;
    for (uint t = 0; t < TRIGGER_US; t = time_us_32() - start) {
        if (gpio_get(TRIGGER) == pressed) {
            continue;
        }
        pressed = !pressed;
        if (count == 0 || t - last >= QUIET_US) {
            if (count == std::size(changes)) {
                break;
            }
            changes[count++] = {.pressed = pressed, .edges = 0, .at = t, .bounce_us = 0};
        }
        TriggerChange& change = changes[count - 1];
        change.pressed = pressed;
        change.edges++;
        change.bounce_us = t - change.at;
        last = t;
    }
    gpio_put(LED, false);
    printf("Trigger, %u s with the LED lit: %u changes\n", TRIGGER_US / 1'000'000, count);
    for (uint i = 0; i < count; i++) {
        const TriggerChange& change = changes[i];
        printf("%6u ms  %-8s  %3u edges over %u us\n", change.at / 1000, change.pressed ? "pressed" : "released", change.edges, change.bounce_us);
    }
    light_gun_test_state = 2;
    for (;;) {
        tight_loop_contents();
    }
}
