#pragma once

namespace mite {

// A PWM slice's two channels, the same samples on both, for an analog filter to smooth. The right
// channel's pulses end where the left's begin: near silence, the current the buffer draws from its
// supply stays level rather than switching at the carrier, which would otherwise reach the shared
// ground.
// A slice has no FIFO: the line IRQ fills a ring of levels, which the DMA sends one per period.
static_assert(PWM_AUDIO_GPIO % 2 == 0); // a slice's channel A
static constexpr u32 PERIODS_PER_SAMPLE = 3;
// Over 3 composite lines, in whole samples: a sample's words never wrap
static constexpr u32 WORDS = 10 * PERIODS_PER_SAMPLE;
// The level of silence (half the period), reached from low (as the pins start) over a moment, slowly
// enough that the output coupling capacitor charging makes no pop, and left the same way before the
// pins are released
static constexpr u32 RAMP_FEEDS = 4096;
static constexpr u32 RAMP_DOWN = 1u << 31; // in ramp: down to low, which then stays

struct PwmOutput final
{
    u32 write; // to words
    u32 level; // the last one sent, repeated while the queue is dry
    u32 remainder; // rounding carried to the next period, which moves its error above the audio
    volatile u32 ramp; // feeds left to the middle level, or to low with RAMP_DOWN
    // 800 samples per output frame: rounded, as the queue's nudging covers the difference
    u32 period; // in system clock cycles
    u32 data_channel;
    u32 control_channel;
    const u32* words_start; // read by the control channel
    bool playing; // since the queue last reached the target
    u32 words[WORDS]; // the levels of the channels, as the slice's compare register
};

static PwmOutput MITE_OUTPUT_BSS pwm;

MITE_COLD static void pwm_start()
{
    auto& a = pwm;
    memset(&a, 0, sizeof(a));
    a.ramp = RAMP_FEEDS;
    a.period = (output_timing().frame_cycles + SAMPLES_PER_FRAME * PERIODS_PER_SAMPLE / 2) / (SAMPLES_PER_FRAME * PERIODS_PER_SAMPLE);
    a.words_start = a.words;
    a.data_channel = dma_claim_unused_channel(true);
    a.control_channel = dma_claim_unused_channel(true);
    u32 slice = pwm_gpio_to_slice_num(PWM_AUDIO_GPIO);

    pwm_config config = pwm_get_default_config();
    pwm_config_set_wrap(&config, a.period - 1);
    pwm_config_set_output_polarity(&config, false, true);
    pwm_init(slice, &config, false);
    // both low: inverted, the right level is the period minus the left
    for (u32 i = 0; i < WORDS; i++) {
        a.words[i] = a.period << 16;
    }
    pwm_hw->slice[slice].cc = a.period << 16;
    gpio_set_function(PWM_AUDIO_GPIO, GPIO_FUNC_PWM);
    gpio_set_function(PWM_AUDIO_GPIO + 1, GPIO_FUNC_PWM);

    // The data channel sends the words and chains to the control channel, which restarts it.
    dma_channel_config data = dma_channel_get_default_config(a.data_channel);
    channel_config_set_dreq(&data, pwm_get_dreq(slice));
    channel_config_set_chain_to(&data, a.control_channel);
    dma_channel_configure(a.data_channel, &data, &pwm_hw->slice[slice].cc, a.words, WORDS, false);
    dma_channel_config control = dma_channel_get_default_config(a.control_channel);
    channel_config_set_read_increment(&control, false);
    dma_channel_configure(a.control_channel, &control, &dma_hw->ch[a.data_channel].al3_read_addr_trig, &a.words_start, 1, true);
    pwm_set_enabled(slice, true);
}

// While PWM plays, waits as the level ramps down to low (after any ramp up, which the feed counts down)
MITE_COLD static void pwm_ramp_down()
{
    while (pwm.ramp != 0) {
        __wfe();
    }
    pwm.ramp = RAMP_DOWN | RAMP_FEEDS;
    while (pwm.ramp != RAMP_DOWN) {
        __wfe();
    }
}

// Releases the pins
MITE_COLD static void pwm_stop()
{
    auto& a = pwm;
    pwm_set_enabled(pwm_gpio_to_slice_num(PWM_AUDIO_GPIO), false);
    // the control channel first, or it would restart the data channel
    for (u32 channel : {a.control_channel, a.data_channel}) {
        dma_channel_cleanup(channel);
        dma_channel_unclaim(channel);
    }
    gpio_deinit(PWM_AUDIO_GPIO);
    gpio_deinit(PWM_AUDIO_GPIO + 1);
}

// Fills the words up to the one the DMA reads next, a sample's at a time.
MITE_ALWAYS_INLINE static void pwm_feed()
{
    auto& a = pwm;
    auto& q = audio_queue;
    u32 read = q.read.load(std::memory_order_relaxed);
    u32 written = q.written.load(std::memory_order_acquire);
    u32 write = a.write;
    u32 level = a.level;
    u32 remainder = a.remainder;
    u32 period = a.period;
    // in periods times 65536 (no overflow: gain <= 65536, period < 65536)
    s32 scale = (s32)(((u32)audio_output.gain * period) >> 16);
    u32 middle = period << 15; // in periods times 65536
    u32 sent = (dma_hw->ch[a.data_channel].read_addr - reinterpret_cast<uintptr_t>(a.words)) / sizeof(u32);
    if (u32 ramp = a.ramp; ramp != 0) {
        u32 left = ramp & ~RAMP_DOWN;
        left -= left != 0;
        a.ramp = left | (ramp & RAMP_DOWN);
        u32 step = left * (middle / RAMP_FEEDS);
        level = (ramp & RAMP_DOWN) != 0 ? step : middle - step;
        a.playing = false;
    } else {
        a.playing = a.playing || (s32)(written - read) >= audio_target();
    }
    u32 end = a.playing ? written : read;
    u32* out = a.words + write;
    s32 room = (s32)(sent - write) - 1;
    room += room < 0 ? (s32)WORDS : 0;
    for (; room >= (s32)PERIODS_PER_SAMPLE; room -= PERIODS_PER_SAMPLE) {
        if (read != end) {
            level = (u32)(q.samples[read & (AUDIO_QUEUE_SIZE - 1)] * scale) + middle;
            read++;
        } else if (a.playing) {
            a.playing = false;
            audio_output.underruns++;
        }
        for (u32 i = 0; i < PERIODS_PER_SAMPLE; i++) {
            remainder += level;
            u32 count = remainder >> 16;
            remainder &= 0xFFFF;
            out[i] = (period << 16) + count - (count << 16);
        }
        out += PERIODS_PER_SAMPLE;
        if (out == a.words + WORDS) {
            out = a.words;
        }
    }
    a.write = (u32)(out - a.words);
    a.level = level;
    a.remainder = remainder;
    q.read.store(read, std::memory_order_release);
}

} // namespace mite
