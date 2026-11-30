#include <platform/mcu/audio/audio_output.hpp>
#include <platform/mcu/audio/audio_queue.hpp>
#include <platform/mcu/video/output_common.hpp>
#include <platform/pico/board.hpp>
#include <audio_i2s.pio.h>
#include <hardware/gpio.h>
#include <hardware/pio.h>
#include <cstring>

namespace mite {

// I2S to a DAC that makes its own clock from the bit clock (UDA1334A, PCM5102A): 16 bits per channel,
// the same samples on both, at the output's rate. In pio1, as HDMI fills pio0 and composite video sets
// pio0's window of GPIOs. On the RP2040, it goes beside composite in pio0, leaving pio1 to PIO-USB.
#if MITE_FEATURE_COMPOSITE_VIDEO && NUM_PIOS == 2
static pio_hw_t* const PIO_BLOCK = pio0;
static constexpr u32 SM = 1;
#else
static pio_hw_t* const PIO_BLOCK = pio1;
static constexpr u32 SM = 0;
#endif
static_assert(I2S_DATA_GPIO < 32 && I2S_CLOCK_GPIO + 1 < 32, "I2S GPIOs must be in the PIO's default window, below 32");

struct I2sOutput final
{
    u32 read;
    u32 word; // the last one sent, repeated while the queue is dry: the DAC needs its clocks
    volatile s32 gain; // times 65536
    u32 underruns; // times the queue ran dry while playing
    u32 offset; // of the program in the PIO
    bool playing; // since the queue last reached the target
};

static I2sOutput MITE_OUTPUT_BSS audio_output;

MITE_COLD void audio_output_start()
{
    memset(&audio_output, 0, sizeof(audio_output));
    PIO pio = PIO_BLOCK;
    u32 offset = pio_add_program(pio, &audio_i2s_program);
    audio_output.offset = offset;
    pio_sm_set_consecutive_pindirs(pio, SM, I2S_DATA_GPIO, 1, true);
    pio_sm_set_consecutive_pindirs(pio, SM, I2S_CLOCK_GPIO, 2, true);
    for (u32 gpio : {I2S_DATA_GPIO, I2S_CLOCK_GPIO, I2S_CLOCK_GPIO + 1}) {
        pio_gpio_init(pio, gpio);
    }
    pio_sm_config config = audio_i2s_program_get_default_config(offset);
    sm_config_set_out_pins(&config, I2S_DATA_GPIO, 1);
    sm_config_set_sideset_pins(&config, I2S_CLOCK_GPIO);
    sm_config_set_out_shift(&config, false, true, 32);
    sm_config_set_fifo_join(&config, PIO_FIFO_JOIN_TX);
    // 800 samples per output frame (of 2 cycles per bit, 32 bits), as a clock divider times 256
    u32 divider = (u32)(((u64)output_timing().frame_cycles * 256 + SAMPLES_PER_FRAME * 32) / (SAMPLES_PER_FRAME * 64));
    sm_config_set_clkdiv_int_frac8(&config, (u16)(divider >> 8), (u8)divider);
    pio_sm_init(pio, SM, offset + audio_i2s_offset_entry_point, &config);
    pio_sm_set_enabled(pio, SM, true);
}

MITE_COLD void audio_output_stop()
{
    pio_sm_set_enabled(PIO_BLOCK, SM, false);
    pio_remove_program(PIO_BLOCK, &audio_i2s_program, audio_output.offset);
}

// Its FIFO holds 8 samples, over 2 of composite's lines.
void MITE_NEVER_INLINE __scratch_x("audio") audio_output_feed()
{
    auto& a = audio_output;
    auto& q = audio_queue;
    u32 read = a.read;
    u32 written = q.written.load(std::memory_order_acquire);
    s32 gain = a.gain;
    a.playing = a.playing || (s32)(written - read) >= audio_target();
    while (!pio_sm_is_tx_fifo_full(PIO_BLOCK, SM)) {
        if (a.playing && read != written) {
            u32 sample = (u16)((q.samples[read & (AUDIO_QUEUE_SIZE - 1)] * gain) >> 16);
            read++;
            a.word = sample | (sample << 16);
        } else if (a.playing) {
            a.playing = false;
            a.underruns++;
        }
        PIO_BLOCK->txf[SM] = a.word;
    }
    a.read = read;
    q.read.store(read, std::memory_order_release);
}

void audio_output_set_gain(u32 gain)
{
    audio_output.gain = (s32)gain;
}

u32 audio_underruns()
{
    return audio_output.underruns;
}

} // namespace mite
