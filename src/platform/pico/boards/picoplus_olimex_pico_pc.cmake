# Olimex RP2040-PICO-PC with a Raspberry Pi Pico 2, wired as pico-bootLoader's HW_CONFIG 15
# (pico_shared/BoardConfigs.cmake), using none of the GPIOs it leaves unused. Its headphone jack takes
# PWM audio on two slices.
set(PICO_BOARD pico2)
set(MITE_DEFAULT_VIDEO_OUTPUT hdmi)

set(MITE_HDMI_LANE_GPIOS 14 18 16)
set(MITE_HDMI_CLOCK_GPIO 12)
set(MITE_HDMI_SWAPPED_PAIRS 1)
set(MITE_SD_CARD_SPI 0)
set(MITE_SD_CARD_GPIOS 6 7 4 22)

set(MITE_NES_GAMEPAD1_GPIOS 5 9 20) # on the UEXT connector
set(MITE_PWM_AUDIO_GPIOS 28 27)
set(MITE_PSRAM_CS_GPIO 8)
set(MITE_FLASH_RESERVED_END 266240) # pico-launcher
