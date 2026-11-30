#include <platform/mcu/audio/audio_output.hpp>
#include <platform/mcu/audio/audio_queue.hpp>
#include <platform/mcu/video/output_common.hpp>
#include <platform/pico/board.hpp>
#include <hardware/dma.h>
#include <hardware/gpio.h>
#include <hardware/pwm.h>
#include <cstring>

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
// enough that the output coupling capacitor charging makes no pop
static constexpr u32 RAMP_FEEDS = 4096;

struct PwmOutput final
{
    u32 read;
    u32 write; // to words
    u32 level; // the last one sent, repeated while the queue is dry
    u32 remainder; // rounding carried to the next period, which moves its error above the audio
    u32 ramp; // feeds left to the middle level
    // 800 samples per output frame: rounded, as the queue's nudging covers the difference
    u32 period; // in system clock cycles
    volatile s32 scale; // from a sample to a level, in periods times 65536
    u32 underruns; // times the queue ran dry while playing
    u32 data_channel;
    u32 control_channel;
    const u32* words_start; // read by the control channel
    bool playing; // since the queue last reached the target
    u32 words[WORDS]; // the levels of the channels, as the slice's compare register
};

static PwmOutput MITE_OUTPUT_BSS audio_output;

MITE_COLD void audio_output_start()
{
    auto& a = audio_output;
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

MITE_COLD void audio_output_stop()
{
    auto& a = audio_output;
    pwm_set_enabled(pwm_gpio_to_slice_num(PWM_AUDIO_GPIO), false);
    // the control channel first, or it would restart the data channel
    for (u32 channel : {a.control_channel, a.data_channel}) {
        dma_channel_cleanup(channel);
        dma_channel_unclaim(channel);
    }
}

// Fills the words up to the one the DMA reads next, a sample's at a time.
void MITE_NEVER_INLINE __scratch_x("audio") audio_output_feed()
{
    auto& a = audio_output;
    auto& q = audio_queue;
    u32 read = a.read;
    u32 written = q.written.load(std::memory_order_acquire);
    s32 scale = a.scale;
    u32 write = a.write;
    u32 level = a.level;
    u32 remainder = a.remainder;
    u32 period = a.period;
    u32 middle = period << 15; // in periods times 65536
    u32 sent = (dma_hw->ch[a.data_channel].read_addr - reinterpret_cast<uintptr_t>(a.words)) / sizeof(u32);
    if (a.ramp != 0) {
        a.ramp--;
        level = middle - a.ramp * (middle / RAMP_FEEDS);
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
            a.underruns++;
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
    a.read = read;
    q.read.store(read, std::memory_order_release);
}

void audio_output_set_gain(u32 gain)
{
    audio_output.scale = (s32)(((u64)gain * audio_output.period) >> 16);
}

u32 audio_underruns()
{
    return audio_output.underruns;
}

} // namespace mite
