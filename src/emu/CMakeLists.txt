# Platform-independent emulator core.
#
# A frontend must implement the frontend_* functions declared in frontend_emu.hpp.

add_library(mite_emu ${MITE_LIBRARY_TYPE}
    mapper/basic_mapper.cpp
    mapper/mapper.cpp
    apu.cpp
    bus.cpp
    cart.cpp
    cpu.cpp
    dma.cpp
    emu.cpp
    hot_data.cpp
    memory.cpp
    palette.cpp
    palette_decoder.cpp
    ppu.cpp
    state_codec.cpp)

add_library(mite::emu ALIAS mite_emu)

target_link_libraries(mite_emu
    PUBLIC
        mite::base
    PRIVATE
        mite::options
        mite::warnings)
