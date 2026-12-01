# Adafruit Feather RP2350: no HDMI port and no SD slot. All 20 GPIOs on its headers are used. HDMI
# goes through Adafruit's DVI adapter, which plugs into the HSTX connector (GP12-19), and the HSTX
# drives it. The adapter also takes GP2-3 (DDC) and GP10-11 (CEC and hot-plug detect). Audio uses
# these GPIOs, so HDMI builds play sound over HDMI only. GP7 also drives the red LED, which stays on
# because the controllers' clock idles high. GP2 and GP3 have I2C pull-ups. GP8 selects the PSRAM
# chip, which only some boards have.
set(PICO_BOARD adafruit_feather_rp2350)

set(MITE_HDMI_LANE_GPIOS 18 16 12)
set(MITE_HDMI_CLOCK_GPIO 14)
set(MITE_HDMI_DDC_GPIOS 3 2)
set(MITE_HDMI_AUDIO_ONLY 1)
set(MITE_SD_CARD_SPI 0)
set(MITE_SD_CARD_GPIOS 22 23 20 24)
set(MITE_PIO_USB_GPIO 0)

set(MITE_NES_GAMEPAD1_GPIOS 7 4 9)
set(MITE_NES_GAMEPAD2_GPIOS 7 4 6)
set(MITE_LIGHT_GUN_SENSOR_GPIO 5)
set(MITE_LIGHT_GUN_TRIGGER_GPIO 6) # shares NES gamepad 2's data GPIO
set(MITE_COMPOSITE_GPIO_BASE 25)
set(MITE_COMPOSITE_RESISTORS 4700 2200 1000 470 220)
set(MITE_I2S_DATA_GPIO 3)
set(MITE_I2S_CLOCK_GPIO 10)
set(MITE_PWM_AUDIO_GPIOS 10 11)
set(MITE_PSRAM_CS_GPIO 8)
