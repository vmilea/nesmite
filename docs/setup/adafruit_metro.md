# Adafruit Metro RP2040 / RP2350

Neither board has an HDMI port built in. Adafruit sells compatible breakouts.

The RP2350 model is faster and supports PSRAM.


## Which file to flash

| Metro RP2040 | Metro RP2350 |
| --- | --- |
| `nesmite_adafruit_metro_rp2040_hdmi.uf2` | `nesmite_adafruit_metro_rp2350_hdmi.uf2` |

For composite video, you will need to
[build the firmware yourself](../boards.md#building-for-a-board). The pins are in
[boards.md](../boards.md#adafruit-boards).


## Wiring

The photos below are from Adafruit's store.

### Metro RP2040

![Adafruit Metro RP2040](photos/adafruit_metro_rp2040.jpeg)

HDMI takes extra pins on the Metro RP2040.

```
                                   USB-C end
                         +-------------------+
                         |                   | SCL   GP17 --- HDMI CK-
                         |                   | SDA   GP16 --- HDMI CK+
                         |                   | 3.3V
                         |                   | GND
                      NC |                   | D13   GP13 --- Controller 1 and 2 CLK †
                    3.3V |                   | D12   GP12 --- Controller 1 and 2 OUT †
                   RESET |                   | D11   GP11 --- HDMI D2-
                    3.3V |                   | D10   GP10 --- HDMI D2+
                      5V |                   | D9    GP09 --- Controller 1 D0 †
                     GND |                   | D8    GP08
                     GND |                   |
                     VIN |                   | D7    GP07
                         |                   | D6    GP06 --- Controller 2 D0, light gun D4 (trigger) †
 HDMI D0+ --- GP26    A0 |                   | D5    GP05 --- Light gun D3 (sensor) †
 HDMI D0- --- GP27    A1 |                   | D4    GP04
 HDMI D1+ --- GP28    A2 |                   | D3    GP03
 HDMI D1- --- GP29    A3 |                   | D2    GP02
              GP24   D24 |                   | TX
              GP25   D25 |                   | RX
                         +-------------------+

† Optional: classic NES controllers and light gun.
```

### Metro RP2350

![Adafruit Metro RP2350](photos/adafruit_metro_rp2350.jpeg)

```
                                   USB-C end
                         +-------------------+
                         |                   | SCL   GP21
                         |                   | SDA   GP20
                         |                   | 3.3V
                         |                   | GND
                      NC |                   | D23   GP23 --- Controller 1 and 2 CLK †
                    3.3V |                   | D22   GP22 --- Controller 1 and 2 OUT †
                   RESET |                   | D11   GP11
                    3.3V |                   | D10   GP10
                      5V |                   | D9    GP09 --- Controller 1 D0 †
                     GND |                   | D8    GP08
                     GND |                   |
                     VIN |                   | D7    GP07
                         |                   | D6    GP06 --- Controller 2 D0, light gun D4 (trigger) †
              GP41    A0 |                   | D5    GP05 --- Light gun D3 (sensor) †
              GP42    A1 |                   | D4    GP04
              GP43    A2 |                   | D3    GP03
              GP44    A3 |                   | D2    GP02
              GP45    A4 |                   | TX
              GP46    A5 |                   | RX
                         +-------------------+

† Optional: classic NES controllers and light gun.
```

### HDMI

![Adafruit DVI breakout](photos/adafruit_dvi_breakout.jpeg)
![Adafruit HSTX to DVI adapter](photos/adafruit_rp2350_hstx_to_dvi_adapter.jpeg)

The Metro RP2040 can be wired to an [HDMI breakout](https://www.adafruit.com/product/4984). Keep the
wires short and connect GND. Most displays show nothing unless the breakout's +5V pad is powered
from 5V.

The Metro RP2350 sends the HDMI signal out of its HSTX connector, through an
[HDMI adapter](https://www.adafruit.com/product/6055). Adafruit has a
[guide](https://learn.adafruit.com/using-dvi-video-in-circuitpython/adafruit-hardware) for
connecting it the right way.

### USB gamepads

The USB-C port on the Metro is designed to only draw power, not deliver it. So it can't easily host
a USB device. Even if the board is powered from the DC jack, no current will flow into the gamepad.
Use a USB-C OTG Y-cable instead, so it feeds 5 V into both the board and gamepad.

Alternatively, NESmite can drive a second USB port (PIO-USB), but you'll need to
[build the firmware yourself](../boards.md#building-for-a-board) and wire the USB socket:

* On the Metro RP2040, wire D+ to the TX pin and D- to the RX pin, and power it from 5V. Set the
  TX/RX switch so that TX carries GP0 and RX carries GP1.
* On the Metro RP2350, wire the dedicated USB Host pins. Boards with an RP2350 A2 chip also need a
  4.7 kΩ resistor from each of D+ and D- to GND (chip defect E9).

For two-player games, plug a USB hub into either port.

### NES controllers and light gun

You can also use classic NES peripherals. See NESdev's
[controller port pinout](https://www.nesdev.org/wiki/Controller_port_pinout#Pinout). Both
controllers share the CLK and OUT pins.

Connect GND and power them from 3.3V, which should be enough for modern clones. 5 V can damage the
board.

The light gun trigger shares the D0 pin of controller 2, so unplug controller 2 while using it.
