# Adafruit Feather RP2040: no HDMI port and no SD slot. Its headers carry 21 GPIOs but not GP14-17,
# so it can't take the Pico DVI Sock's wiring. Each function uses the same silkscreen pins as on the
# Feather RP2350, mostly on the same GPIOs. HDMI uses the composite and audio pins, so HDMI builds
# play sound over HDMI only. GP13 also drives the red LED, which stays on because the controllers'
# clock idles high.
set(PICO_BOARD adafruit_feather_rp2040)

set(MITE_HDMI_LANE_GPIOS 26 28 10)
set(MITE_HDMI_CLOCK_GPIO 2)
set(MITE_HDMI_AUDIO_ONLY 1)
set(MITE_SD_CARD_SPI 0)
set(MITE_SD_CARD_GPIOS 18 19 20 24)
set(MITE_PIO_USB_GPIO 0)

set(MITE_NES_GAMEPAD1_GPIOS 13 12 9)
set(MITE_NES_GAMEPAD2_GPIOS 13 12 8)
set(MITE_LIGHT_GUN_SENSOR_GPIO 7)
set(MITE_LIGHT_GUN_TRIGGER_GPIO 8) # shares NES gamepad 2's data GPIO
set(MITE_COMPOSITE_GPIO_BASE 25)
set(MITE_COMPOSITE_RESISTORS 4700 2200 1000 470 220)
set(MITE_I2S_DATA_GPIO 3)
set(MITE_I2S_CLOCK_GPIO 10)
set(MITE_PWM_AUDIO_GPIOS 10 11)
