# Olimex RP2350pc

![Olimex RP2350pc](photos/olimex_rp2350pc.jpeg)

This is an all-in-one board with HDMI, SD card, four USB-A ports, and a headset jack. It comes with
16 MiB of flash and 8 MiB PSRAM.


## Which file to flash

`nesmite_olimex_rp2350pc_hdmi.uf2`

To flash it, power the board through the USB-C port labeled **PGM** while holding **BOOT**.


## Wiring

No wiring is needed.

### Audio

Sound goes to HDMI by default. Select **PWM** from **Settings > Audio Out** to use the headset jack
instead. The PWM circuit on this board is quite basic and can pick up a faint whine at 720p.

Speaker output is not currently supported.

### USB gamepads

Plug up to two gamepads into the USB-A ports and power the board through the USB-C port labeled
**PWR**. The USB-A ports don't work when powering over the **PGM** port.
