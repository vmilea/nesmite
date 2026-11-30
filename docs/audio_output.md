# Audio output

How each frontend plays the APU's samples: the PC through SDL, and the board over HDMI, I2S or PWM.
The core's side is in [apu.md](apu.md#draining), and what fast-forward and half speed do to the
sound in [fast_forward.md](fast_forward.md#sound).


## PC

The timer, or the display's variable refresh rate, paces the frames, and the audio follows
(`src/platform/pc/sdl/audio.cpp`). The stream's rate is nudged by up to 0.25%, in proportion to the
queue's distance from its target: 25 ms, or 50 ms at half speed. That alone holds the queue near the
target. When the queue runs dry, or exceeds the target by 10 ms, it restarts at the target.

The speed is read at each drain. Half speed plays an octave lower, with twice the cycles per sample,
and 2x to 4x are time-stretched. Uncapped and muted play still drain the APU, but queue nothing.

`mite_headless --wav` writes the samples (48 kHz, mono, 16 bits), time-stretched as fast-forward
plays them when given `--speed N`.


## The board's queue

Core 0 hands the samples to core 1 through a queue (`audio_queue.hpp`). Core 1's line interrupt
empties the queue into the output, whichever output the build has, and applies the volume setting.

* **Filling.** Every 8 NES lines, core 0 takes the samples that the APU has mixed so far
  (`emu_mixed_audio_samples()`), up to 200 at a time, and it takes the rest at the end of a frame.
  Bringing the APU up to date for smaller batches would cost more. At half speed the batches would
  double, so core 0 renders up to the current time instead, as it does once a light gun has fired.
* **Level.** Core 0 nudges the emulator's audio rate to keep the queue at its target. The target
  covers a batch, plus how far the emulator runs ahead of the output.
* **Running dry.** The output holds its last sample until the queue is back at its target.
  `device.py` reports how many times that happened (`audio_underruns()`).
* **Stopping.** When the sound stops for a while (the menu opens, Home shows), core 0 queues a fade
  to silence of a few milliseconds, then enough silence to restart a dry output
  (`audio_queue_fade_out()`). Otherwise the output would hold the game's last sample, and the jump
  to silence when Home shows would click. PWM would also whine while holding it (see [PWM](#pwm)).


## I2S and PWM

I2S and PWM are the audio outputs besides HDMI. Composite video needs one of them. HDMI video can
also use one, on a board with GPIOs to spare, and the HDMI cable then carries no sound.

* **I2S** sends the samples to a DAC board, which gives a line-level signal.
* **PWM** needs no DAC. Two pins carry fast pulses, and a filter turns them into a signal for
  headphones.

`MITE_AUDIO_OUTPUT` picks one at build time, and the setup pages have the wiring of both
([I2S](setup/i2s_audio.md), [PWM](setup/pwm_audio.md)). They share GPIOs, so only one can be wired
at a time. Both are mono, with the same samples on left and right. The code is
`src/platform/pico/audio/audio_i2s.cpp` and `audio_pwm.cpp`. A new kind of output would need an
`audio_<kind>.cpp` and a new value of `MITE_AUDIO_OUTPUT`.

The video output's line interrupt, on core 1, moves samples from the queue to the output, at most
about 64 µs apart. The rate is 800 samples per video frame: 48,000 Hz with HDMI video, and about
48,079 Hz with composite.

### I2S

The PIO generates the clocks and sends the samples, and its fractional divider sets the rate. Its
clock edges are slightly uneven, which the DAC's PLL tolerates.

The interrupt tops up the PIO's FIFO of 8 samples, so the PIO alone sets the pace. The FIFO lasts
over 2 composite lines, so an interrupt can be a line late. The DAC needs its clocks even with no
sound, which is why the last sample repeats while the queue is dry.

### PWM

One PWM slice drives both pins, at 3 periods per sample: about 144 kHz, well above the audio. A
faster carrier gains little, because each period then has fewer levels. Each period's rounding error
is carried into the next, which pushes that noise above the audible range. A slice has no FIFO, so
the interrupt fills a ring of 30 levels, which the DMA sends one per period.

What the output needs to stay quiet:

* **A ramp at startup.** The 47 µF filter capacitor blocks DC from the output. It charges to the
  supply's midpoint through the headphones, which hear any sudden change in that current. So the
  level ramps up from low, where the pins start, to the midpoint, one step per video line. Steps a
  few times slower would fall in the audible range, and whine.
* **Silence on a whole or half step.** A level held a fraction off a whole step whines too: the
  carried rounding then adds a step at a steady rate, often an audible one. On a whole or half step,
  the rounding repeats too fast to hear.
* **Opposed pulses.** Pulses on the right pin end where those on the left begin. Near silence, one
  output is then always high, so the current drawn from the buffer's supply stays level, rather than
  switching at the carrier and reaching the shared ground.

Powering the board on or off still makes noise, which only a mute circuit on the output would hide.
The capacitor charges as the buffer's supply comes up, before the firmware runs, and drains as it
goes down.


## References

* Adafruit's UDA1334A guide: <https://learn.adafruit.com/adafruit-i2s-stereo-decoder-uda1334a>.
