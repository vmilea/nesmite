# Waveshare RP2350-PiZero, wired as pico-bootLoader's HW_CONFIG 7 (pico_shared/BoardConfigs.cmake),
# using none of the GPIOs it leaves unused
set(PICO_BOARD waveshare_rp2350_pizero)
set(MITE_DEFAULT_VIDEO_OUTPUT hdmi)

set(MITE_HDMI_LANE_GPIOS 36 34 32)
set(MITE_HDMI_CLOCK_GPIO 38)
set(MITE_HDMI_DDC_GPIOS 45 44)
set(MITE_SD_CARD_SPI 1)
set(MITE_SD_CARD_GPIOS 30 31 40 43)
set(MITE_SD_CARD_UNUSED_GPIOS 41 42)
set(MITE_PIO_USB_GPIO 28)

set(MITE_NES_GAMEPAD1_GPIOS 5 9 6)
set(MITE_NES_GAMEPAD2_GPIOS 10 11 12)
set(MITE_PSRAM_CS_GPIO 47)
