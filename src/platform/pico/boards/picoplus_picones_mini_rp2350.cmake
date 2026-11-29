# Waveshare RP2350-Zero on the PicoNES Mini PCB, wired as pico-bootLoader's HW_CONFIG 6
# (pico_shared/BoardConfigs.cmake), using none of the GPIOs it leaves unused
set(PICO_BOARD waveshare_rp2350_zero)
set(MITE_DEFAULT_VIDEO_OUTPUT hdmi)
set(MITE_DEFAULT_AUDIO_OUTPUT hdmi)

set(MITE_HDMI_LANE_GPIOS 8 10 12)
set(MITE_HDMI_CLOCK_GPIO 6)
set(MITE_HDMI_SWAPPED_PAIRS 1)
set(MITE_SD_CARD_SPI 0)
set(MITE_SD_CARD_GPIOS 2 3 4 5)

set(MITE_NES_GAMEPAD1_GPIOS 14 15 26)
set(MITE_NES_GAMEPAD2_GPIOS 27 28 29)
