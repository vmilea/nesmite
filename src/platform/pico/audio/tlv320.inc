#pragma once

namespace mite {

// The TLV320DAC3100 codec on the Fruit Jam, and on the Feather as pico-bootLoader wires it, which stays
// silent until set up over I2C. Held in reset unless I2S plays (board_start()). It has no master clock: its PLL
// multiplies the bit clock by 64 (R 2, J 32), then NDAC 8, MDAC 2 and the default oversampling of 128
// divide that down to the sample rate, so it follows ours.
static constexpr u32 TLV320_SDA_GPIO = TLV320_GPIOS[0];
static constexpr u32 TLV320_SCL_GPIO = TLV320_GPIOS[1];
static constexpr u32 TLV320_RESET_GPIO = TLV320_GPIOS[2];
static_assert(TLV320_SDA_GPIO % 2 == 0 && TLV320_SCL_GPIO == TLV320_SDA_GPIO + 1, "the TLV320's SDA and SCL must be an I2C pair");
static_assert(MITE_FEATURE_AUDIO_HDMI, "HDMI audio takes over when the TLV320 doesn't answer");
static i2c_inst_t* const TLV320_I2C = I2C_INSTANCE(TLV320_SDA_GPIO / 2 % 2);
static constexpr u8 TLV320_ADDRESS = 0x18;
static constexpr u32 TLV320_CHECK_US = 250'000; // between headphone checks

struct Tlv320 final
{
    u32 next_check; // in us
    bool headphones; // plugged in, which mutes the speaker
};

static Tlv320 tlv320;

// Writes a register of the page selected (register 0). False if the codec didn't answer.
MITE_COLD static bool tlv320_write(u8 reg, u8 value)
{
    const u8 bytes[2] = {reg, value};
    return i2c_write_timeout_us(TLV320_I2C, TLV320_ADDRESS, bytes, 2, false, 2000) == 2;
}

// With the bit clock running
MITE_COLD static bool tlv320_start()
{
    auto& t = tlv320;
    t.headphones = true; // the speaker stays muted until the first check, after the detection debounce
    t.next_check = time_us_32() + TLV320_CHECK_US;

    // A device left mid-byte by a reset may hold SDA low: clock it out, then send a stop. The lines are
    // only ever pulled low.
    for (u32 gpio : {TLV320_SDA_GPIO, TLV320_SCL_GPIO}) {
        gpio_init(gpio);
        gpio_pull_up(gpio);
    }
    for (u32 i = 0; i < 9 && !gpio_get(TLV320_SDA_GPIO); i++) {
        gpio_set_dir(TLV320_SCL_GPIO, GPIO_OUT);
        busy_wait_us(5);
        gpio_set_dir(TLV320_SCL_GPIO, GPIO_IN);
        busy_wait_us(5);
    }
    gpio_set_dir(TLV320_SDA_GPIO, GPIO_OUT);
    busy_wait_us(5);
    gpio_set_dir(TLV320_SDA_GPIO, GPIO_IN);
    i2c_init(TLV320_I2C, 400'000);
    gpio_set_function(TLV320_SDA_GPIO, GPIO_FUNC_I2C);
    gpio_set_function(TLV320_SCL_GPIO, GPIO_FUNC_I2C);

    gpio_put(TLV320_RESET_GPIO, true);
    busy_wait_ms(2); // it needs at least 1 ms before any block powers up

    // Register writes (register 0 selects the page), or a wait in ms. The gain is in the amplifiers, as
    // digital gain may clip: headphones 8 dB - 10 dB, infonesPlus's level; speaker 18 dB - 1 dB, 6 dB
    // under it, near the cap of Adafruit's Fruit Jam library, as at that level its amplifier would clip
    // loud parts on 5 V.
    struct Step final
    {
        u8 reg;
        u8 value;
    };
    static constexpr u8 WAIT = 0xFF;
    static constexpr Step STEPS[] = {
        // the PLL from the bit clock, P 1, R 2, J 32, the codec's clock from the PLL; NDAC 8, MDAC 2
        {0x04, 0x07}, {0x06, 32}, {0x05, 0x92}, {WAIT, 10}, {0x0B, 0x88}, {0x0C, 0x82},
        // page 3: the headset detection timer from the internal oscillator
        {0x00, 3}, {0x10, 0x01},
        // page 1: the DACs to the mixers; headphones at 8 dB, the speaker at 18 dB, muted; both on;
        // their analog volumes, -10 and -1 dB; the mic bias always on, for the headset detection
        {0x00, 1}, {0x23, 0x44}, {0x28, 0x46}, {0x29, 0x46}, {0x2A, 0x10}, {0x1F, 0xC4}, {0x20, 0x86},
        {0x24, 0x94}, {0x25, 0x94}, {0x26, 0x82}, {0x2E, 0x0B},
        // page 0: headset detection with a 64 ms debounce; the DACs on, unmuted
        {0x00, 0}, {0x43, 0x88}, {0x3F, 0xD4}, {0x40, 0x00}};
    for (const Step& step : STEPS) {
        if (step.reg == WAIT) {
            busy_wait_ms(step.value);
        } else if (!tlv320_write(step.reg, step.value)) {
            return false;
        }
    }
    return true;
}

// Holds the codec in reset, silent, and leaves the I2C lines idle, pulled up
MITE_COLD static void tlv320_stop()
{
    gpio_put(TLV320_RESET_GPIO, false);
    gpio_init(TLV320_SDA_GPIO);
    gpio_init(TLV320_SCL_GPIO);
}

// Every few frames: mutes the speaker while headphones are plugged in.
MITE_COLD static void tlv320_check_headphones()
{
    auto& t = tlv320;
    u32 now = time_us_32();
    if ((s32)(now - t.next_check) < 0) {
        return;
    }
    t.next_check = now + TLV320_CHECK_US;
    u8 flags = 0x2E; // the register, then its value
    if (i2c_write_timeout_us(TLV320_I2C, TLV320_ADDRESS, &flags, 1, true, 2000) != 1 || i2c_read_timeout_us(TLV320_I2C, TLV320_ADDRESS, &flags, 1, false, 2000) != 1) {
        return;
    }
    bool headphones = (flags & 0x10) != 0;
    if (headphones != t.headphones && tlv320_write(0x00, 1) && tlv320_write(0x2A, headphones ? 0x10 : 0x14) && tlv320_write(0x00, 0)) {
        t.headphones = headphones;
    }
}

} // namespace mite
