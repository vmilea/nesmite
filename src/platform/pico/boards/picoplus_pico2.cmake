# Raspberry Pi Pico 2 with the Adafruit DVI and microSD breakouts, or on the PicoNES PCB, wired as
# pico-bootLoader's HW_CONFIG 2 (pico_shared/BoardConfigs.cmake), using none of the GPIOs it leaves
# unused
set(PICO_BOARD pico2)
set(MITE_DEFAULT_VIDEO_OUTPUT hdmi)
set(MITE_DEFAULT_AUDIO_OUTPUT hdmi)

set(MITE_HDMI_LANE_GPIOS 12 18 16)
set(MITE_HDMI_CLOCK_GPIO 14)
set(MITE_SD_CARD_SPI 0)
set(MITE_SD_CARD_GPIOS 2 3 4 5)
set(MITE_PIO_USB_GPIO 20)

set(MITE_NES_GAMEPAD1_GPIOS 6 8 7)
set(MITE_NES_GAMEPAD2_GPIOS 9 11 10)
set(MITE_LIGHT_GUN_SENSOR_GPIO 27) # as in pico-infonesPlus
set(MITE_LIGHT_GUN_TRIGGER_GPIO 28)
