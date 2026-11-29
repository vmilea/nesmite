# Murmulator M2, or an RP2350 Plus on the PicoSNES PCB, wired as pico-bootLoader's HW_CONFIG 13
# (pico_shared/BoardConfigs.cmake), using none of the GPIOs it leaves unused
set(PICO_BOARD pico2)
set(MITE_DEFAULT_VIDEO_OUTPUT hdmi)
set(MITE_DEFAULT_AUDIO_OUTPUT hdmi)

set(MITE_HDMI_LANE_GPIOS 14 16 18)
set(MITE_HDMI_CLOCK_GPIO 12)
set(MITE_HDMI_SWAPPED_PAIRS 1)
set(MITE_SD_CARD_SPI 0)
set(MITE_SD_CARD_GPIOS 6 7 4 5)

set(MITE_NES_GAMEPAD1_GPIOS 20 21 26)
set(MITE_NES_GAMEPAD2_GPIOS 20 21 27)
set(MITE_I2S_DATA_GPIO 9)
set(MITE_I2S_CLOCK_GPIO 10)
set(MITE_PSRAM_CS_GPIO 8)
