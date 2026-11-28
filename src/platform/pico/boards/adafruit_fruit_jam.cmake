# Adafruit Fruit Jam: an RP2350B with an HDMI port, an SD slot, a headphone jack and two USB-A
# ports. Only HDMI is supported, with the gamepads on the USB-A ports, which sit behind a hub on the
# PIO-USB GPIOs. GP11 turns on their 5 V power. The firmware holds the headphone jack's DAC and the
# Wi-Fi chip in reset with GP22 (main.cpp), as it uses neither. The header has a layout of its own,
# as its D8 and D9 also go to the Wi-Fi chip's serial port, D9 through a resistor from the Wi-Fi
# chip's output: D9 carries the gamepads' clock, an output, and D8 the light gun's light sensor.
# The HDMI port's DDC lines go to GP20-21. GP47 selects the PSRAM chip.
set(PICO_BOARD adafruit_fruit_jam)
set(MITE_DEFAULT_VIDEO_OUTPUT hdmi)
set(MITE_DEFAULT_AUDIO_OUTPUT hdmi)

set(MITE_HDMI_LANE_GPIOS 14 16 18)
set(MITE_HDMI_CLOCK_GPIO 12)
set(MITE_HDMI_SWAPPED_PAIRS 1)
set(MITE_HDMI_DDC_GPIOS 21 20)
set(MITE_SD_CARD_SPI 0)
set(MITE_SD_CARD_GPIOS 34 35 36 39)
set(MITE_SD_CARD_UNUSED_GPIOS 37 38)
set(MITE_PIO_USB_GPIO 1)
set(MITE_PIO_USB_POWER_GPIO 11)

set(MITE_NES_GAMEPAD1_GPIOS 9 10 6)
set(MITE_NES_GAMEPAD2_GPIOS 9 10 7)
set(MITE_LIGHT_GUN_SENSOR_GPIO 8)
set(MITE_LIGHT_GUN_TRIGGER_GPIO 7) # shares NES gamepad 2's data GPIO
set(MITE_PSRAM_CS_GPIO 47)
