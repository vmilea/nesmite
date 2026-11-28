# Waveshare RP2040-PiZero: HDMI and an SD slot built in. The controllers, composite video, and I2S
# or PWM audio go on its 40-pin header, wired as on the RP2350-PiZero. Composite uses some of HDMI's
# GPIOs.
set(PICO_BOARD waveshare_rp2040_pizero)
set(MITE_DEFAULT_VIDEO_OUTPUT hdmi)
set(MITE_DEFAULT_AUDIO_OUTPUT hdmi)

set(MITE_HDMI_LANE_GPIOS 26 24 22)
set(MITE_HDMI_CLOCK_GPIO 28)
set(MITE_HDMI_DDC_GPIOS 3 2)
set(MITE_SD_CARD_SPI 0)
set(MITE_SD_CARD_GPIOS 18 19 20 21)
set(MITE_PIO_USB_GPIO 6)

# As in pico-infonesPlus, except gamepad 1's data: pico-infonesPlus puts it on the PIO-USB D+ pin
set(MITE_NES_GAMEPAD1_GPIOS 5 9 4)
set(MITE_NES_GAMEPAD2_GPIOS 10 11 12)

set(MITE_LIGHT_GUN_SENSOR_GPIO 13)
set(MITE_LIGHT_GUN_TRIGGER_GPIO 15)

set(MITE_COMPOSITE_GPIO_BASE 22)
set(MITE_COMPOSITE_RESISTORS 4700 2200 1000 470 220)
set(MITE_I2S_DATA_GPIO 8)
set(MITE_I2S_CLOCK_GPIO 0)
set(MITE_PWM_AUDIO_GPIO 0)
