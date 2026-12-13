# Olimex RP2350pc: an RP2350B with an HDMI port, an SD slot, PSRAM, and four USB-A ports behind a hub
# on the chip's own USB port. PWM audio feeds the headphone jack and the speaker amplifier through the
# board's filter. The ES8311 codec shares that wiring, so GP22 low turns off its power, and GP35 high
# turns off the amplifier.
set(PICO_BOARD olimex_rp2350_xxl)
set(MITE_DEFAULT_VIDEO_OUTPUT hdmi)

set(MITE_HDMI_LANE_GPIOS 12 18 16)
set(MITE_HDMI_CLOCK_GPIO 14)
set(MITE_HDMI_DDC_GPIOS 33 32)
set(MITE_SD_CARD_SPI 1)
set(MITE_SD_CARD_GPIOS 10 11 24 9)
set(MITE_PWM_AUDIO_GPIOS 26 27)
set(MITE_PSRAM_CS_GPIO 8)
set(MITE_HELD_LOW_GPIOS 22)
set(MITE_HELD_HIGH_GPIOS 35)
