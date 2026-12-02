# Adafruit Metro RP2040: an SD slot, no HDMI port. The Metros share a layout, by position: NES port
# signals in their order on A0-A3, the light gun's sensor on D10, audio on the three pins after it,
# and composite on D2-D6. HDMI goes through a breakout on D2-D9, in the breakout's order, and PIO-USB
# on D24 and D25. SDA and SCL stay free for I2C devices, and TX and RX, which the board's TX/RX switch
# swaps, stay free. GP13 also drives the red LED, which glows dimly while I2S or PWM plays.
set(PICO_BOARD adafruit_metro_rp2040)

set(MITE_HDMI_LANE_GPIOS 4 6 8)
set(MITE_HDMI_CLOCK_GPIO 2)
set(MITE_SD_CARD_SPI 0)
set(MITE_SD_CARD_GPIOS 18 19 20 23)
set(MITE_SD_CARD_UNUSED_GPIOS 21 22)
set(MITE_PIO_USB_GPIO 24)

set(MITE_NES_GAMEPAD1_GPIOS 26 27 28)
set(MITE_NES_GAMEPAD2_GPIOS 26 27 29)
set(MITE_LIGHT_GUN_SENSOR_GPIO 10)
set(MITE_LIGHT_GUN_TRIGGER_GPIO 29) # shares NES gamepad 2's data GPIO
set(MITE_COMPOSITE_GPIO_BASE 2)
set(MITE_COMPOSITE_RESISTORS 4700 2200 1000 470 220)
set(MITE_I2S_DATA_GPIO 11)
set(MITE_I2S_CLOCK_GPIO 12)
set(MITE_PWM_AUDIO_GPIOS 12 13)
