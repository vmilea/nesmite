# Adafruit Fruit Jam: an RP2350B with an HDMI port, an SD slot, two USB-A ports behind a hub on the
# PIO-USB GPIOs (GP11 turns on their 5 V), and a TLV320DAC3100 codec for the headphone jack and
# speaker. The codec's I2C is the HDMI port's DDC, and its reset also resets the Wi-Fi chip. The header
# has a layout of its own, as D8 and D9 also go to the Wi-Fi chip's serial port, D9 through a resistor
# from the chip's output: D9 carries the gamepad clock, an output, and D8 the light gun's light
# sensor. GP47 selects the PSRAM chip.
set(PICO_BOARD adafruit_fruit_jam)
set(MITE_DEFAULT_VIDEO_OUTPUT hdmi)

set(MITE_HDMI_LANE_GPIOS 14 16 18)
set(MITE_HDMI_CLOCK_GPIO 12)
set(MITE_HDMI_SWAPPED_PAIRS 1)
set(MITE_HDMI_DDC_GPIOS 21 20)
set(MITE_SD_CARD_SPI 0)
set(MITE_SD_CARD_GPIOS 34 35 36 39)
set(MITE_SD_CARD_UNUSED_GPIOS 37 38)
set(MITE_PIO_USB_GPIO 1)
set(MITE_PIO_USB_POWER_GPIO 11)
set(MITE_I2S_DATA_GPIO 24)
set(MITE_I2S_CLOCK_GPIO 26)
set(MITE_TLV320_GPIOS 20 21 22)

set(MITE_NES_GAMEPAD1_GPIOS 9 10 6)
set(MITE_NES_GAMEPAD2_GPIOS 9 10 7)
set(MITE_LIGHT_GUN_SENSOR_GPIO 8)
set(MITE_LIGHT_GUN_TRIGGER_GPIO 7) # shares NES gamepad 2's data GPIO
set(MITE_COMPOSITE_GPIO_BASE 41)
set(MITE_COMPOSITE_RESISTORS 4700 2200 1000 470 220)
set(MITE_PSRAM_CS_GPIO 47)
