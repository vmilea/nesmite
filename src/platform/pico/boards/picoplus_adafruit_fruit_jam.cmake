# Adafruit Fruit Jam, wired as pico-bootLoader's HW_CONFIG 8 (pico_shared/BoardConfigs.cmake), using
# none of the GPIOs it leaves unused
set(PICO_BOARD adafruit_fruit_jam)
set(MITE_DEFAULT_VIDEO_OUTPUT hdmi)
set(MITE_DEFAULT_AUDIO_OUTPUT hdmi)

set(MITE_HDMI_LANE_GPIOS 14 16 18)
set(MITE_HDMI_CLOCK_GPIO 12)
set(MITE_HDMI_SWAPPED_PAIRS 1)
set(MITE_HDMI_DDC_GPIOS 21 20)
set(MITE_SD_CARD_SPI 0)
set(MITE_SD_CARD_GPIOS 34 35 36 39)
set(MITE_SD_CARD_UNUSED_GPIOS 37 38)
set(MITE_PIO_USB_GPIO 1)
set(MITE_PIO_USB_POWER_GPIO 11)

set(MITE_PSRAM_CS_GPIO 47)
