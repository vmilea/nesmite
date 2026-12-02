# Adafruit Metro RP2350: an SD slot, no HDMI port. Wired as the Metro RP2040, by position: D22 and
# D23 sit where it has D12 and D13. HDMI goes through Adafruit's DVI adapter, which plugs into the
# HSTX connector, and the HSTX drives it. The adapter also takes SDA and SCL (DDC) and GP26-27, which
# aren't on the header. PIO-USB drives the USB host pins, and GP29 turns on their 5 V power. GP23 also
# drives the red LED, which glows dimly while I2S or PWM plays. GP47 selects the PSRAM chip, if the
# board has one.
set(PICO_BOARD adafruit_metro_rp2350)
set(MITE_DEFAULT_VIDEO_OUTPUT hdmi)

set(MITE_HDMI_LANE_GPIOS 18 16 12)
set(MITE_HDMI_CLOCK_GPIO 14)
set(MITE_HDMI_DDC_GPIOS 21 20)
set(MITE_SD_CARD_SPI 0)
set(MITE_SD_CARD_GPIOS 34 35 36 39)
set(MITE_SD_CARD_UNUSED_GPIOS 37 38)
set(MITE_PIO_USB_GPIO 32)
set(MITE_PIO_USB_POWER_GPIO 29)

set(MITE_NES_GAMEPAD1_GPIOS 41 42 43)
set(MITE_NES_GAMEPAD2_GPIOS 41 42 44)
set(MITE_LIGHT_GUN_SENSOR_GPIO 10)
set(MITE_LIGHT_GUN_TRIGGER_GPIO 44) # shares NES gamepad 2's data GPIO
set(MITE_COMPOSITE_GPIO_BASE 2)
set(MITE_COMPOSITE_RESISTORS 4700 2200 1000 470 220)
set(MITE_I2S_DATA_GPIO 11)
set(MITE_I2S_CLOCK_GPIO 22)
set(MITE_PWM_AUDIO_GPIOS 22 23)
set(MITE_PSRAM_CS_GPIO 47)
