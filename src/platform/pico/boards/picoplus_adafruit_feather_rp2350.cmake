# Adafruit Feather RP2350 with the DVI adapter on the HSTX connector, wired as pico-bootLoader's
# HW_CONFIG 14 (pico_shared/BoardConfigs.cmake), using none of the GPIOs it leaves unused
set(PICO_BOARD adafruit_feather_rp2350)
set(MITE_DEFAULT_VIDEO_OUTPUT hdmi)
set(MITE_DEFAULT_AUDIO_OUTPUT hdmi)

set(MITE_HDMI_LANE_GPIOS 18 16 12)
set(MITE_HDMI_CLOCK_GPIO 14)
set(MITE_HDMI_DDC_GPIOS 3 2)
set(MITE_SD_CARD_SPI 0)
set(MITE_SD_CARD_GPIOS 6 23 4 5)
set(MITE_PIO_USB_GPIO 24)

set(MITE_PSRAM_CS_GPIO 8)
