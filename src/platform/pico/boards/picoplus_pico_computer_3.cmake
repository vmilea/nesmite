# Pico Computer 3, wired as pico-bootLoader's HW_CONFIG 17 (pico_shared/BoardConfigs.cmake), using
# none of the GPIOs it leaves unused
set(PICO_BOARD weact_studio_rp2350b_core)
set(MITE_DEFAULT_VIDEO_OUTPUT hdmi)
set(MITE_DEFAULT_AUDIO_OUTPUT hdmi)

set(MITE_HDMI_LANE_GPIOS 14 16 18)
set(MITE_HDMI_CLOCK_GPIO 12)
set(MITE_HDMI_SWAPPED_PAIRS 1)
set(MITE_SD_CARD_SPI 1)
set(MITE_SD_CARD_GPIOS 30 31 28 33)

set(MITE_NES_GAMEPAD1_GPIOS 4 5 6)
set(MITE_NES_GAMEPAD2_GPIOS 4 5 7)
set(MITE_I2S_DATA_GPIO 22)
set(MITE_I2S_CLOCK_GPIO 10)
set(MITE_PSRAM_CS_GPIO 47)
