# Adafruit Feather RP2040 DVI: a Feather RP2040 with an HDMI port on GP16-23, which aren't on its
# header, and its DDC lines on SDA and SCL. No SD slot. Wired as the Feather RP2040 (SPI1 for the SD
# card). Its HDMI builds also play sound over HDMI only, though I2S and PWM have free pins, so that
# all Feathers behave alike. GP13 also drives the red LED, which stays on because the controllers'
# clock idles high.
set(PICO_BOARD adafruit_feather_rp2040_dvi)
set(MITE_DEFAULT_VIDEO_OUTPUT hdmi)

set(MITE_HDMI_LANE_GPIOS 18 20 22)
set(MITE_HDMI_CLOCK_GPIO 16)
set(MITE_HDMI_SWAPPED_PAIRS 1)
set(MITE_HDMI_DDC_GPIOS 3 2)
set(MITE_HDMI_AUDIO_ONLY 1)
set(MITE_SD_CARD_SPI 1)
set(MITE_SD_CARD_GPIOS 14 15 8 24)

set(MITE_NES_GAMEPAD1_GPIOS 13 12 9)
set(MITE_NES_GAMEPAD2_GPIOS 13 12 6)
set(MITE_LIGHT_GUN_SENSOR_GPIO 5)
set(MITE_LIGHT_GUN_TRIGGER_GPIO 6) # shares NES gamepad 2's data GPIO
set(MITE_COMPOSITE_GPIO_BASE 25)
set(MITE_COMPOSITE_RESISTORS 4700 2200 1000 470 220)
set(MITE_I2S_DATA_GPIO 11)
set(MITE_I2S_CLOCK_GPIO 0)
set(MITE_PWM_AUDIO_GPIOS 0 1)
