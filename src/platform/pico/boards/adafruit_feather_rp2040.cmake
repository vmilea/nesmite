# Adafruit Feather RP2040: no HDMI port and no SD slot. The Feathers share a layout, by the silkscreen:
# NES port signals in their order down the right edge, the SD card on the SPI pins and D24, composite
# on D25 and A0-A3, and audio on TX, RX and D11. HDMI goes through a breakout, wired to the left edge
# but for its clock on D10-D11. It shares the composite and audio pins, so HDMI builds play sound over
# HDMI only. SDA and SCL stay free for I2C devices. GP13 also drives the red LED, which stays on
# because the controllers' clock idles high.
set(PICO_BOARD adafruit_feather_rp2040)

set(MITE_HDMI_LANE_GPIOS 26 28 0)
set(MITE_HDMI_CLOCK_GPIO 10)
set(MITE_HDMI_AUDIO_ONLY 1)
set(MITE_SD_CARD_SPI 0)
set(MITE_SD_CARD_GPIOS 18 19 20 24)

set(MITE_NES_GAMEPAD1_GPIOS 13 12 9)
set(MITE_NES_GAMEPAD2_GPIOS 13 12 8)
set(MITE_LIGHT_GUN_SENSOR_GPIO 7)
set(MITE_LIGHT_GUN_TRIGGER_GPIO 8) # shares NES gamepad 2's data GPIO
set(MITE_COMPOSITE_GPIO_BASE 25)
set(MITE_COMPOSITE_RESISTORS 4700 2200 1000 470 220)
set(MITE_I2S_DATA_GPIO 11)
set(MITE_I2S_CLOCK_GPIO 0)
set(MITE_PWM_AUDIO_GPIOS 0 1)
