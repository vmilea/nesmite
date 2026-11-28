# PicoNES Micro with a Waveshare RP2350-USB-A: HDMI and an SD card. It has no NES controller ports,
# so gamepads go in the USB-A port, driven by PIO-USB.
set(PICO_BOARD waveshare_rp2350_usb_a)
set(MITE_DEFAULT_VIDEO_OUTPUT hdmi)
set(MITE_DEFAULT_AUDIO_OUTPUT hdmi)

set(MITE_HDMI_LANE_GPIOS 7 9 26)
set(MITE_HDMI_CLOCK_GPIO 28)
set(MITE_SD_CARD_SPI 0)
set(MITE_SD_CARD_GPIOS 6 3 4 5)
set(MITE_PIO_USB_GPIO 12)
