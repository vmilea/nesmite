# Sourced by the scripts that build composite.cpp on a PC. Gives every SDK header it and board.hpp
# include fake_hardware.hpp's content, in $1, along with the generated font.
fake_sdk()
{
    fake_sdk_dir="$1"
    mkdir -p "$1/hardware/structs" "$1/pico" "$1/ui"
    for header in pico.h composite.pio.h hardware/dma.h hardware/gpio.h hardware/irq.h hardware/pio.h \
        hardware/structs/dma_debug.h hardware/sync.h hardware/timer.h pico/multicore.h; do
        echo "#include \"$root/tools/composite/fake_hardware.hpp\"" > "$1/$header"
    done
    python3 -I "$root/tools/ui/font.py" "$root/tools/ui/font_5x5.txt" "$1/ui/font_glyphs.hpp"
}

# Runs g++ on the given flags and sources against the fake SDK, configured as the Pico composite
# build: the wiring of boards/pico.cmake, the features of CMakeLists.txt (in src/platform/pico/)
fake_sdk_cxx()
{
    g++ -std=c++20 -DMITE_MCU -DMITE_PICO $(cmake -DMITE_BOARD=pico -P "$root/src/platform/pico/board.cmake") \
        -DMITE_FEATURE_CRT_SIMULATION=0 -DMITE_FEATURE_COMPOSITE_VIDEO=1 -DMITE_FEATURE_LCD_VIDEO=0 \
        -DMITE_FEATURE_AUDIO_HDMI=0 -DMITE_FEATURE_AUDIO_I2S=1 -DMITE_FEATURE_AUDIO_PWM=1 \
        -DMITE_FEATURE_DIMMED_SCANLINES=0 -DMITE_FEATURE_HDMI_720P=0 -DMITE_FEATURE_PICO_BOOTLOADER=0 \
        -DMITE_FEATURE_BLUETOOTH=0 -I"$fake_sdk_dir" -I"$root/src" -I"$root/src/platform/pico/video" "$@"
}
