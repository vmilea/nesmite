# Adafruit Metro RP2040: an SD slot, no HDMI port. Each function uses the same silkscreen pins as on
# the Feathers. The Metro RP2350 differs in two places: D22-23 instead of D12-13, and composite on
# A0-A4. HDMI uses the composite and audio pins, so HDMI builds play sound over HDMI only. PIO-USB
# is on TX and RX, which the board's TX/RX switch swaps. GP13 also drives the red LED, which stays
# on because the controllers' clock idles high. GP16 and GP17 have I2C pull-ups.
set(PICO_BOARD adafruit_metro_rp2040)

set(MITE_HDMI_LANE_GPIOS 26 28 10)
set(MITE_HDMI_CLOCK_GPIO 16)
set(MITE_HDMI_AUDIO_ONLY 1)
set(MITE_SD_CARD_SPI 0)
set(MITE_SD_CARD_GPIOS 18 19 20 23)
set(MITE_SD_CARD_UNUSED_GPIOS 21 22)
set(MITE_PIO_USB_GPIO 0)

set(MITE_NES_GAMEPAD1_GPIOS 13 12 9)
set(MITE_NES_GAMEPAD2_GPIOS 13 12 6)
set(MITE_LIGHT_GUN_SENSOR_GPIO 5)
set(MITE_LIGHT_GUN_TRIGGER_GPIO 6) # shares NES gamepad 2's data GPIO
set(MITE_COMPOSITE_GPIO_BASE 25)
set(MITE_COMPOSITE_RESISTORS 4700 2200 1000 470 220)
set(MITE_I2S_DATA_GPIO 17)
set(MITE_I2S_CLOCK_GPIO 10)
set(MITE_PWM_AUDIO_GPIOS 10 11)
