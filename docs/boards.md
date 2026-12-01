# Boards

Which boards run NESmite, how to build the firmware for one, and what each GPIO is for. The pages in
`setup/`, which the README links for players, explain how to set up each board and wire what it
lacks. To run and measure the firmware from the PC, see [device.md](device.md).


## Boards

| Board | Chip, flash | Built in | Status |
| --- | --- | --- | --- |
| Waveshare RP2040-PiZero | RP2040, 16 MiB | HDMI, SD slot | Tested (the main test board) |
| Waveshare RP2350-PiZero | RP2350B, 16 MiB | HDMI, SD slot | Tested, on its ARM and RISC-V cores |
| Raspberry Pi Pico | RP2040, 2 MiB | | Tested with composite video |
| Adafruit Metro RP2350 | RP2350B, 16 MiB | SD slot | Tested with HDMI through Adafruit's DVI adapter |
| Adafruit Feather RP2350 | RP2350A, 8 MiB | | Tested with HDMI through Adafruit's DVI adapter |
| Raspberry Pi Pico 2 W | RP2350A, 4 MiB | | Tested occasionally, outside the regular runs |
| Raspberry Pi Pico W | RP2040, 2 MiB | | Tested occasionally, outside the regular runs |
| Raspberry Pi Pico 2 | RP2350A, 4 MiB | | Untested |
| Adafruit Feather RP2040 | RP2040, 8 MiB | | Untested |
| Adafruit Metro RP2040 | RP2040, 16 MiB | SD slot | Untested |
| Adafruit Feather RP2040 DVI | RP2040, 8 MiB | HDMI | Untested |
| Adafruit Fruit Jam | RP2350B, 16 MiB | HDMI, SD slot, USB-A ports, headphone jack, PSRAM | Untested |
| [PicoNES PCBs](https://github.com/PicoPlus-devel/pico_shared/tree/main/PCB) | by the board they carry | HDMI, SD slot | Untested |

* **The Pico boards** (Pico, Pico W, Pico 2, Pico 2 W) are all wired the same way. The Pico firmware
  also runs on a Pico W, and the Pico 2 firmware on a Pico 2 W, because the wireless chip uses none
  of the firmware's GPIOs.
* **The PicoNES PCBs** come in three kinds. v2.x carries a Pico or a Pico 2, wired like the Pico
  boards. Mini carries a Waveshare RP2040-Zero or RP2350-Zero. Micro carries a Waveshare
  RP2350-USB-A and takes USB gamepads only.
* **Flash size** limits the games. A ROM runs from a cache in flash
  ([storage.md](storage.md#rom-cache)), which holds about 1.6 MiB on a Pico. Kirby's Adventure fits,
  but the largest ROMs don't.
* **PSRAM.** The Fruit Jam has an 8 MiB PSRAM chip built in. The RP2350-PiZero, Feather RP2350 and
  Metro RP2350 may have one, usually 8 MiB. The firmware finds the chip at startup and runs ROMs
  from it ([storage.md](storage.md#psram)), so the flash's size no longer limits them.
* **Composite video needs an accurate clock**, so boards with a ceramic resonator instead of a
  crystal aren't supported ([composite_output.md](composite_output.md#design-decisions)).


## Building for a board

Each build is for one board and one set of outputs, and is named after them: the board's file in
`src/platform/pico/boards/`, then a word for each option, in this order:

```text
<board>[_riscv]_(hdmi|composite)[_piousb]
```

| Word | Means |
| --- | --- |
| `riscv` | Builds for an RP2350's RISC-V cores instead of its ARM ones |
| `hdmi`, `composite` | The video output ([hdmi_output.md](hdmi_output.md), [composite_output.md](composite_output.md)) |
| `piousb` | Reads the USB gamepads on the board's PIO-USB port ([peripherals.md](peripherals.md#pio-usb-port)) |

So `pico2_composite` is a Pico 2 (or Pico 2 W) with composite video. The audio output isn't part of
the name: the settings pick it among those the build offers
([audio_output.md](audio_output.md#i2s-and-pwm)). The scripts, the build folders and the release
files go by these names: `scripts/build.sh NAME` builds one in `../mite_build_NAME/`, where the
CMake option `MITE_BUILD` gives the name.

The firmware needs CMake, Ninja, Python 3, and the Pico SDK with its toolchains, at the versions in
`src/platform/pico/sdk.cmake`. The build looks for them where the Pico VS Code extension installs
them (`.pico-sdk` in the user's folder): it downloads an SDK version, its toolchains, CMake and
Ninja when it creates or imports a project that uses that version. To use other folders, pass
`-DPICO_SDK_PATH` and `-DPICO_TOOLCHAIN_PATH`. On Linux and macOS, the SDK's picotool needs libusb
1.0 for the RP2350.

```sh
cmake -S . -B ../mite_build_pico2_composite -G Ninja -DMITE_BUILD=pico2_composite
cmake --build ../mite_build_pico2_composite
```

Add `--target mite_uf2` for a `mite.uf2` file to copy to the board
([firmware.md](firmware.md#standalone-start)).

On Windows, run the commands in PowerShell, each on one line, after putting the extension's CMake
and Ninja on the PATH (with the versions in your `.pico-sdk` folder):

```powershell
$env:Path = "$HOME\.pico-sdk\cmake\v4.3.4\bin;$HOME\.pico-sdk\ninja\v1.13.2;$env:Path"
```

The name sets these options, which a build of your own board's file sets instead
([below](#your-own-board)):

| Option | Values |
| --- | --- |
| `MITE_BOARD` | The name of a file in `src/platform/pico/boards/`, or the path of your own board's file |
| `MITE_VIDEO_OUTPUT` | `hdmi` or `composite` |
| `MITE_PIO_USB` | `ON` reads the USB gamepads on the board's PIO-USB port |
| `PICO_PLATFORM` | `rp2350-riscv` builds for an RP2350's RISC-V cores |

If the board file names a default video output, a build that sets none uses it. CMake stops with an
error if the board file gives no GPIOs for the video output, or none for I2S or PWM with composite
video. The build also checks that no two functions share a GPIO, unless they're never used together:
two video outputs, two audio outputs, HDMI and the light gun test LED, and, on the Feathers and
Metros, HDMI and I2S or PWM audio.

By default, `scripts/build.sh` builds the PC's builds and a few firmware ones that together cover
every output (HDMI from both drivers, at both resolutions) and core. Two of them have a narrow
purpose. `waveshare_rp2350_pizero_riscv_composite` makes sure that composite video and I2S and PWM
audio still build for the RISC-V cores. `waveshare_rp2040_pizero_hdmi_piousb` builds PIO-USB for the
RP2040.

### Releases

`scripts/release.sh` builds a release's UF2 files into `../mite_release/<version>/`, one for each of
the boards' usual setups, named `nesmite_<build's name>.uf2`. The setup pages use the same names. It
skips the RISC-V cores, builds only HDMI for the Adafruit boards, and enables PIO-USB on the PicoNES
Micro and the Fruit Jam. The version is the one in `CMakeLists.txt`, which Home also shows. Releases
are uploaded to GitHub by hand, for example with
`gh release create v<version> ../mite_release/<version>/*.uf2`.

### pico-bootLoader

[pico-bootLoader](https://github.com/PicoPlus-devel/pico-bootLoader) starts a program picked from an
RP2350 board's SD card, and keeps the first 512 KiB of flash. The CMake option
`MITE_PICO_BOOTLOADER` (ARM cores only) moves NESmite's flash layout past them.

pico-bootLoader numbers the boards it supports (`HW_CONFIG`), and its programs share their wiring
(`pico_shared/BoardConfigs.cmake`), which differs from NESmite's. The `picoplus_` boards follow it,
and drive no GPIO that it leaves unused, so that NESmite runs on boards built for it. Their NES
gamepads, light gun, I2S audio and the Olimex PICO-PC's PWM jack are on its pins (offered beside
HDMI audio), with the TLV320DAC3100 codec of the Fruit Jam and Feather set up as
[audio_output.md](audio_output.md#the-tlv320dac3100-codec) explains (untested, as is the Olimex
jack). They leave out what NESmite lacks (Wii controllers) and pins it can't use (the Pico Computer
3's light gun, above GPIO 32). Their I2S and PWM volumes start louder than in other builds, as
pico-bootLoader's other programs are louder.

`scripts/build_for_pico_bootloader.sh` builds them into `../mite_pico_bootloader/emu/`, as on the
card: one `<HW_CONFIG>/picoNESmite.uf2` per board. The card also needs the line
`picoNESmite;nes;Nintendo Entertainment System (NESmite)` in `/emu/emulators.txt`, and in
`/emu/console.txt` on a card with categories. Other programs may overwrite the ROM cache and the FDS
BIOS, which NESmite checks and writes again. `device.py` refuses these builds.

### Your own board

Start from a copy of the closest file in `src/platform/pico/boards/`.
`src/platform/pico/board.cmake` lists what a board file sets: the Pico SDK board, which gives the
chip and the flash; the GPIOs of each function the board has; and, optionally, the default video
output. Build it with the options above, for example:

```sh
cmake -S . -B ../mite_build_my_board -G Ninja -DMITE_BOARD=path/to/my_board.cmake \
    -DMITE_VIDEO_OUTPUT=hdmi
cmake --build ../mite_build_my_board --target mite_uf2
```

For a board the SDK doesn't know, `pico` (RP2040) or `pico2` (RP2350A) usually works as the SDK
board, because the firmware asks the flash chip for its size. An RP2350B, an unusual flash chip, or
pins that the SDK's header assigns to something else need an SDK board header. Put it in an `sdk/`
folder next to the board's file, named after the board.


## Pins

The board files give each function's GPIOs. The setup pages show the pins that the releases use,
numbered as on the board. The PicoNES files follow the PCBs' traces rather than their silkscreen,
which on v2.1 swaps the labels D3 and D4.

The firmware takes the 3.3 V regulator out of power-save mode, so that its output ripples less, by
driving high the GPIO that the Pico SDK's board header names, unless the board file uses it: the
RP2040-PiZero's header names an HDMI GPIO. A Pico W or Pico 2 W wires that GPIO to its Wi-Fi chip,
which holds the regulator's mode pin instead: the firmware recognizes them by the voltage on GP29,
and leaves them alone.

### PiZero boards

Both boards have the same GPIOs on their 40-pin headers, in a different order from a Raspberry Pi's.
The schematics are on Waveshare's wiki
([RP2040-PiZero](https://www.waveshare.com/wiki/RP2040-PiZero),
[RP2350-PiZero](https://www.waveshare.com/wiki/RP2350-PiZero)).

| Pin | Signal | Pin | Signal |
| --- | ------ | --- | ------ |
| 1   | 3V3    | 2   | 5V     |
| 3   | GP2    | 4   | 5V     |
| 5   | GP3    | 6   | GND    |
| 7   | GP14   | 8   | GP4    |
| 9   | GND    | 10  | GP5    |
| 11  | GP17   | 12  | GP18   |
| 13  | GP27   | 14  | GND    |
| 15  | GP22   | 16  | GP23   |
| 17  | 3V3    | 18  | GP24   |
| 19  | GP11   | 20  | GND    |
| 21  | GP12   | 22  | GP25   |
| 23  | GP10   | 24  | GP8    |
| 25  | GND    | 26  | GP7    |
| 27  | GP0    | 28  | GP1    |
| 29  | GP15   | 30  | GND    |
| 31  | GP6    | 32  | GP9    |
| 33  | GP13   | 34  | GND    |
| 35  | GP19   | 36  | GP16   |
| 37  | GP26   | 38  | GP20   |
| 39  | GND    | 40  | GP21   |

Some of these GPIOs are also wired to the boards' own ports, so their header pins aren't free:

| Used for | RP2040-PiZero | RP2350-PiZero |
| --- | --- | --- |
| HDMI video | GP22-29 | GP32-39 |
| HDMI DDC and CEC | GP2, GP3, GP16 | GP44-46 |
| SD card | GP18-21 | GP30-31, GP40-43 |
| PIO-USB port | GP6, GP7 | GP28, GP29 |

The NES gamepads use the same GPIOs as in pico-infonesPlus, except gamepad 1's data, which is on GP4
instead of GP6. On the RP2040-PiZero, GP6 belongs to the PIO-USB port. When a USB host powers the
board through that port, the host tries to talk over GP6 and GP7, and gamepad 1 would see button
presses that nobody made. The light gun takes GP13 and GP15.

Composite video and I2S or PWM audio also go on the header, on both boards. On the RP2040-PiZero,
composite uses some of HDMI's GPIOs, so leave its HDMI port empty.

| Function | GPIO (header pin) |
| --- | --- |
| Composite | GP22-26 (15, 16, 18, 22, 37) |
| I2S | GP8 data (24), GP0 bit clock (27), GP1 word select (28) |
| PWM audio | GP0 left (27), GP1 right (28) |

### Pico boards

They're wired like the PicoNES PCB v2.x, so the PCB uses the Pico firmware. Down the left edge,
starting at the USB end, come the SD card (GP2-5), the NES gamepads (GP6-11), and HDMI on the Pico
DVI Sock's GPIOs (GP12-19), which continue along the right edge. The light gun takes GP27 and GP28.

Composite video takes five GPIOs in a row on the right edge, GP16-20, four of which HDMI also uses.
Audio and PIO-USB use the remaining GPIOs, none of them HDMI's, so that they work alongside HDMI.
PWM audio needs an even GPIO and the next one, and only GP0 and GP1 are free for that. I2S uses them
too, for its clocks, and puts its data on GP26.

No release uses PIO-USB, on GP21 D+ (pin 27) and GP22 D- (pin 29), or the light gun test LED, on
GP15 (pin 20).

### Adafruit boards

On the Feathers and Metros, each function uses the same silkscreen pins, so a circuit built for one
board fits the others, even though the GPIOs behind the pins differ. The Metro RP2350 has two
exceptions: D23 and D22 sit where the others have D13 and D12, and composite video takes A0-A4
instead of D25 and A0-A3. Each board's file explains its choices.

Composite video and PWM audio avoid the GPIOs that have an LED or an I2C pull-up, which would
distort the signal. The red LED shares a GPIO with the NES gamepads' clock, which idles high, so the
LED stays on.

HDMI differs by board:

* **The Feather RP2040 and Metro RP2040** have no HDMI port. HDMI uses the composite and audio pins,
  so HDMI builds play sound over HDMI only.
* **The Feather RP2350 and Metro RP2350** send HDMI through Adafruit's DVI adapter, which plugs into
  the HSTX connector (GP12-19), and the firmware drives it with the HSTX. The adapter also takes the
  I2C GPIOs (for DDC) and two more (for CEC and hot-plug detect). Audio uses some of them, so HDMI
  builds play sound over HDMI only.
* **The Feather RP2040 DVI and Fruit Jam** have an HDMI port built in, which the Fruit Jam drives
  with the HSTX. On the Feather RP2040 DVI, the port's DDC lines go to SDA and SCL, and I2S sends
  its data on SCL, so HDMI builds play sound over HDMI only.

USB gamepads normally go in the board's USB-C port, and the board then needs power from elsewhere,
as its setup page explains. Builds with PIO-USB read the gamepads on a second USB port instead:

* **The Fruit Jam:** its two USB-A ports, through a hub. Its release file uses them.
* **The Metro RP2350:** its USB Host pins.
* **The other boards:** TX (D+) and RX (D-). The Metro RP2040's TX/RX switch swaps these two pins:
  set it so that TX carries GP0 and RX carries GP1.

The Fruit Jam's headphone jack and speaker are its I2S output, on a TLV320DAC3100 codec
([audio_output.md](audio_output.md#the-tlv320dac3100-codec)). The codec shares a reset line with the
Wi-Fi chip, held low unless I2S plays. Its header has a layout of its own: D8 and D9 are also wired
to the Wi-Fi chip's serial port, D9 through a resistor from the Wi-Fi chip's output. So D9 carries
the gamepads' clock, an output, and D8 the light gun's light sensor.

#### Feather RP2040

| Function | GPIO (silkscreen) |
| --- | --- |
| NES gamepads | GP13 clock (D13), GP12 latch (D12), GP9 data 1 (D9), GP8 data 2 (D6) |
| Light gun | GP7 light sensor (D5), GP8 trigger (gamepad 2's data) |
| HDMI | GP26 D0 (A0, A1), GP28 D1 (A2, A3), GP10 D2 (D10, D11), GP2 clock (SDA, SCL) |
| Composite | GP25-29 (D25, A0-A3) |
| I2S | GP3 data (SCL), GP10 bit clock (D10), GP11 word select (D11) |
| PWM audio | GP10 left (D10), GP11 right (D11) |
| SD card | GP18 clock (SCK), GP19 MOSI, GP20 MISO, GP24 CS (D24) |
| PIO-USB | GP0 D+ (TX), GP1 D- (RX) |

#### Feather RP2040 DVI

| Function | GPIO (silkscreen) |
| --- | --- |
| NES gamepads | GP13 clock (D13), GP12 latch (D12), GP9 data 1 (D9), GP6 data 2 (D6) |
| Light gun | GP5 light sensor (D5), GP6 trigger (gamepad 2's data) |
| HDMI | built in: GP18 D0, GP20 D1, GP22 D2, GP16 clock, GP3 and GP2 DDC (SCL, SDA) |
| Composite | GP25-29 (D25, A0-A3) |
| I2S | GP3 data (SCL), GP10 bit clock (D10), GP11 word select (D11) |
| PWM audio | GP10 left (D10), GP11 right (D11) |
| SD card | GP14 clock (SCK), GP15 MOSI, GP8 MISO, GP24 CS (D24) |
| PIO-USB | GP0 D+ (TX), GP1 D- (RX) |

#### Feather RP2350

| Function | GPIO (silkscreen) |
| --- | --- |
| NES gamepads | GP7 clock (D13), GP4 latch (D12), GP9 data 1 (D9), GP6 data 2 (D6) |
| Light gun | GP5 light sensor (D5), GP6 trigger (gamepad 2's data) |
| HDMI | HSTX connector: GP18 D0, GP16 D1, GP12 D2, GP14 clock, GP3 and GP2 DDC |
| Composite | GP25-29 (D25, A0-A3) |
| I2S | GP3 data (SCL), GP10 bit clock (D10), GP11 word select (D11) |
| PWM audio | GP10 left (D10), GP11 right (D11) |
| SD card | GP22 clock (SCK), GP23 MOSI, GP20 MISO, GP24 CS (D24) |
| PIO-USB | GP0 D+ (TX), GP1 D- (RX) |

#### Metro RP2040

| Function | GPIO (silkscreen) |
| --- | --- |
| NES gamepads | GP13 clock (D13), GP12 latch (D12), GP9 data 1 (D9), GP6 data 2 (D6) |
| Light gun | GP5 light sensor (D5), GP6 trigger (gamepad 2's data) |
| HDMI | GP26 D0 (A0, A1), GP28 D1 (A2, A3), GP10 D2 (D10, D11), GP16 clock (SDA, SCL) |
| Composite | GP25-29 (D25, A0-A3) |
| I2S | GP17 data (SCL), GP10 bit clock (D10), GP11 word select (D11) |
| PWM audio | GP10 left (D10), GP11 right (D11) |
| SD card | built in: GP18 clock, GP19 MOSI, GP20 MISO, GP23 CS |
| PIO-USB | GP0 D+ (TX), GP1 D- (RX) |

#### Metro RP2350

| Function | GPIO (silkscreen) |
| --- | --- |
| NES gamepads | GP23 clock (D23), GP22 latch (D22), GP9 data 1 (D9), GP6 data 2 (D6) |
| Light gun | GP5 light sensor (D5), GP6 trigger (gamepad 2's data) |
| HDMI | HSTX connector: GP18 D0, GP16 D1, GP12 D2, GP14 clock, GP21 and GP20 DDC |
| Composite | GP41-45 (A0-A4) |
| I2S | GP21 data (SCL), GP10 bit clock (D10), GP11 word select (D11) |
| PWM audio | GP10 left (D10), GP11 right (D11) |
| SD card | built in: GP34 clock, GP35 MOSI, GP36 MISO, GP39 CS |
| PIO-USB | USB host pins: GP32 D+, GP33 D-, GP29 turns on their 5 V power |

#### Fruit Jam

| Function | GPIO (silkscreen) |
| --- | --- |
| NES gamepads | GP9 clock (D9), GP10 latch (D10), GP6 data 1 (D6), GP7 data 2 (D7) |
| Light gun | GP8 light sensor (D8), GP7 trigger (gamepad 2's data) |
| HDMI | built in: GP14 D0, GP16 D1, GP18 D2, GP12 clock, GP21 and GP20 DDC |
| SD card | built in: GP34 clock, GP35 MOSI, GP36 MISO, GP39 CS |
| PIO-USB | built in, to the USB-A ports' hub: GP1 D+, GP2 D-, GP11 turns on their 5 V power |
| Composite | GP41-45 (A1-A5) |
| I2S | built in, to the codec: GP24 data, GP26 bit clock, GP27 word select; GP20 and GP21 I2C (DDC); GP22 reset, shared with the Wi-Fi chip |

## Wiring

The setup pages cover the wiring. A few points apply to other boards and setups:

* **Adafruit's DVI adapter** works only if its flat cable goes in the right way round at both ends,
  as
  [Adafruit shows](https://learn.adafruit.com/using-dvi-video-in-circuitpython/adafruit-hardware).
  Otherwise the display gets no signal.
* **The Pico DVI Sock** works with the Pico firmware, sound included, as the firmware sends HDMI on
  the Sock's GPIOs. On a Pico 2, these are the HSTX ones. The Sock leaves DDC, CEC, hot-plug detect
  and +5 V unconnected. The firmware needs none of them, but most displays show nothing until the +5
  V pad gets power (3.3 V is likely enough).
* **The light gun's lines** need no resistors: the gun only pulls them low, and the firmware pulls
  them up. On the Adafruit boards, the trigger shares NES gamepad 2's data GPIO, so unplug that
  gamepad when using the light gun.

### PIO-USB port

On the PiZero boards, the PIO-USB GPIOs go to a USB-C port. On the Metro RP2350 they go to the USB
host pins, and on the Fruit Jam to the USB-A ports, through a hub. On these two boards, the firmware
turns on the ports' power. On the other boards, wire a USB socket's D+ and D- to the PIO-USB GPIOs.
A USB-C socket also needs a 56 kΩ resistor from each CC pin to 5 V, or USB-C hubs won't connect.
[peripherals.md](peripherals.md#pio-usb-port) says what the port needs on each board.
