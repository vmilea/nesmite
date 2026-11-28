# Adafruit Metro RP2350: an SD slot, no HDMI port. HDMI goes through Adafruit's DVI adapter, which
# plugs into the HSTX connector, and the HSTX drives it. The adapter also takes GP20-21 (DDC) and
# GP26-27. I2S sends its data on GP21 (SCL), so HDMI builds play sound over HDMI only. PIO-USB
# drives the USB host pins, and GP29 turns on their 5 V power. Each function uses the same
# silkscreen pins as on the Metro RP2040, except D22-23 instead of D12-13, and composite on A0-A4.
# GP23 also drives the red LED, which stays on because the controllers' clock idles high. GP47
# selects the PSRAM chip, if the board has one.
set(PICO_BOARD adafruit_metro_rp2350)
set(MITE_DEFAULT_VIDEO_OUTPUT hdmi)
set(MITE_DEFAULT_AUDIO_OUTPUT hdmi)

set(MITE_HDMI_LANE_GPIOS 18 16 12)
set(MITE_HDMI_CLOCK_GPIO 14)
set(MITE_HDMI_DDC_GPIOS 21 20)
set(MITE_HDMI_AUDIO_ONLY 1)
set(MITE_SD_CARD_SPI 0)
set(MITE_SD_CARD_GPIOS 34 35 36 39)
set(MITE_SD_CARD_UNUSED_GPIOS 37 38)
set(MITE_PIO_USB_GPIO 32)
set(MITE_PIO_USB_POWER_GPIO 29)

set(MITE_NES_GAMEPAD1_GPIOS 23 22 9)
set(MITE_NES_GAMEPAD2_GPIOS 23 22 6)
set(MITE_LIGHT_GUN_SENSOR_GPIO 5)
set(MITE_LIGHT_GUN_TRIGGER_GPIO 6) # shares NES gamepad 2's data GPIO
set(MITE_COMPOSITE_GPIO_BASE 41)
set(MITE_COMPOSITE_RESISTORS 4700 2200 1000 470 220)
set(MITE_I2S_DATA_GPIO 21)
set(MITE_I2S_CLOCK_GPIO 10)
set(MITE_PWM_AUDIO_GPIO 10)
set(MITE_PSRAM_CS_GPIO 47)
