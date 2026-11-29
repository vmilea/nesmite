# Waveshare RP2350-USB-A, alone or on the PicoNES Micro PCB, wired as pico-bootLoader's HW_CONFIG 9
# (pico_shared/BoardConfigs.cmake), using none of the GPIOs it leaves unused
set(PICO_BOARD waveshare_rp2350_usb_a)
set(MITE_DEFAULT_VIDEO_OUTPUT hdmi)
set(MITE_DEFAULT_AUDIO_OUTPUT hdmi)

set(MITE_HDMI_LANE_GPIOS 7 9 26)
set(MITE_HDMI_CLOCK_GPIO 28)
set(MITE_SD_CARD_SPI 0)
set(MITE_SD_CARD_GPIOS 6 3 4 5)
set(MITE_PIO_USB_GPIO 12)
