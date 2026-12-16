# Waveshare RP2040-PiZero and RP2350-PiZero

![RP2040-PiZero](photos/rp2040_pizero.jpeg)

Both boards have mini-HDMI and a microSD card slot built in. The RP2350-PiZero is faster and
supports PSRAM.


## Which file to flash

| RP2040-PiZero | RP2350-PiZero |
| --- | --- |
| `nesmite_waveshare_rp2040_pizero_hdmi.uf2` | `nesmite_waveshare_rp2350_pizero_hdmi.uf2` |


## Wiring

No wiring is needed unless you plan to use the classic NES controllers and light gun, or the
alternative audio circuits.

```
                               microSD card end
                                  +---------+
                              3V3 |  1   2  | 5V
                             GP02 |  3   4  | 5V
                             GP03 |  5   6  | GND
                             GP14 |  7   8  | GP04 --- Controller 1 D0 †
                              GND |  9   10 | GP05 --- Controller 1 CLK †
                             GP17 | 11   12 | GP18
                             GP27 | 13   14 | GND
                             GP22 | 15   16 | GP23
                              3V3 | 17   18 | GP24
      Controller 2 OUT † --- GP11 | 19   20 | GND
       Controller 2 D0 † --- GP12 | 21   22 | GP25
      Controller 2 CLK † --- GP10 | 23   24 | GP08 --- I2S DIN ‡
                              GND | 25   26 | GP07
      I2S BCLK / PWM L ‡ --- GP00 | 27   28 | GP01 --- I2S LRCK / PWM R ‡
Light gun D4 (trigger) † --- GP15 | 29   30 | GND
                             GP06 | 31   32 | GP09 --- Controller 1 OUT †
 Light gun D3 (sensor) † --- GP13 | 33   34 | GND
                             GP19 | 35   36 | GP16
                             GP26 | 37   38 | GP20
                              GND | 39   40 | GP21
                                  +---------+

† Optional: classic NES controllers and light gun.
‡ Optional: I2S or PWM audio.
```

### HDMI

**WARNING:** PiZero boards may not boot properly if powered on while connected to a display. Press
the **RUN** button on the board to reset.

Mini-HDMI adapters can be fiddly. If there is no image, or it appears garbled, try a short mini-HDMI
to HDMI cable instead.

The RP2350-PiZero's built-in HDMI cannot output a 720p signal because it isn't wired for HSTX.

### Audio

Sound goes to HDMI by default. Alternatively, wire an [I2S breakout](i2s_audio.md) or a
[PWM filter](pwm_audio.md) and pick it from **Settings > Audio Out**.

### USB gamepads

PiZero boards have two USB-C ports, labeled **USB** and **PIO-USB**. NESmite supports gamepads only
on the **USB** port. The **PIO-USB** port may be used to power the board.

For two-player games, plug a USB-A hub through a USB-C OTG adapter. A USB-C hub is unlikely to work:
the boards pull their CC pins low, which tells the hub that it's plugged into a device rather than a
host, so the hub never switches on.

### NES controllers and light gun

You can also use classic NES / SNES controllers, and the NES light gun: see the
[NES](https://www.nesdev.org/wiki/Controller_port_pinout#Pinout) and
[SNES](https://snes.nesdev.org/wiki/Controller_connector#Pinout) pinouts. The latter calls CLK /OE
and OUT OUT0.

Connect GND and power them from 3V3, which should be enough for modern clones. 5 V can damage the
board.

The controller pins are the same as in pico-infonesPlus, except controller 1's D0: it's on GP4
instead of GP6, which the RP2040-PiZero's PIO-USB port uses.
