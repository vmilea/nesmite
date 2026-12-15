# PicoNES

![PicoNES v2.1](photos/picones_v2.1.jpeg)

Designed by [John Park](https://twitter.com/johnedgarpark):
[PCB files](https://github.com/PicoPlus-devel/pico_shared/tree/main/PCB).

It has HDMI, a microSD card slot, and two NES controller ports. From version 2.1, port 2 also takes
a light gun.


## Which file to flash

| PicoNES | File |
| --- | --- |
| Pico / Pico W | `nesmite_pico_hdmi.uf2` |
| Pico 2 / Pico 2 W | `nesmite_pico2_hdmi.uf2` |

PicoNES reuses the Raspberry Pi Pico binaries. Leave **Settings > Audio Out** on **HDMI**: this PCB
has no I2S or PWM circuit.
