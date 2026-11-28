# PicoNES Micro

![PicoNES Micro](photos/picones_micro.jpeg)

Designed by [Gavin Knight](https://github.com/DynaMight1124):
[PCB files](https://github.com/PicoPlus-devel/pico_shared/tree/main/PCB).

It has HDMI, a microSD card slot, and a USB port for gamepads. The gamepad goes in the USB-A
(PIO-USB) port, and power in the USB-C one.


## Which file to flash

| PicoNES Micro | File |
| --- | --- |
| RP2350-USB-A | `nesmite_picones_micro_hdmi_piousb.uf2` |


## PIO-USB

The RP2350-USB-A has a resistor (R13) on its USB-A port that lets the port act as a USB device. When
the port acts as a host instead, to read gamepads, that resistor gets in the way:

* Hot-swapping doesn't work. Have the gamepad plugged in _before_ powering up the board.
* Some cheap (low-speed) gamepads only work through a USB hub.

For a permanent fix:

* If the RP2350 chip has revision A4, remove
  [resistor R13](https://www.waveshare.com/wiki/RP2350-USB-A#accordion3). Note that after removing
  it, the PIO-USB port can no longer be used as a USB device.
* On older revisions of the RP2350, removing the resistor isn't enough. A chip defect (E9) weakens
  the internal pull-downs, so each of the port's data lines would also need a pull-down resistor.
