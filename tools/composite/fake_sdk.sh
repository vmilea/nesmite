# Sourced by the scripts that build composite.cpp on a PC. Gives every SDK header it and board.hpp
# include fake_hardware.hpp's content, in $1, along with the generated font.
fake_sdk()
{
    mkdir -p "$1/hardware/structs" "$1/pico" "$1/ui"
    for header in pico.h composite.pio.h hardware/dma.h hardware/gpio.h hardware/irq.h hardware/pio.h \
        hardware/structs/dma_debug.h hardware/sync.h hardware/timer.h pico/multicore.h; do
        echo "#include \"$root/tools/composite/fake_hardware.hpp\"" > "$1/$header"
    done
    python3 -I "$root/tools/ui/font.py" "$root/tools/ui/font_5x5.txt" "$1/ui/font_glyphs.hpp"
}

# The Pico's wiring (src/platform/pico/boards/pico.cmake), as board.hpp takes it
pico_board_flags()
{
    cmake -DMITE_BOARD=pico -P "$root/src/platform/pico/board.cmake"
}
