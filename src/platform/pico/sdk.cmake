# The board and the Pico SDK, before project(): the SDK picks the cross compiler. By default, the SDK
# and its tools are where the Pico VS Code extension installs them.

include(${CMAKE_CURRENT_LIST_DIR}/board.cmake)
mite_include_board()

# Windows has no HOME
if (DEFINED ENV{HOME})
    set(_mite_pico_tools $ENV{HOME}/.pico-sdk)
else ()
    set(_mite_pico_tools $ENV{USERPROFILE}/.pico-sdk)
endif ()
set(_mite_pico_sdk_version 2.3.1)
set(PICO_SDK_PATH ${_mite_pico_tools}/sdk/${_mite_pico_sdk_version} CACHE PATH "Pico SDK")
if (PICO_PLATFORM MATCHES "riscv")
    set(PICO_TOOLCHAIN_PATH ${_mite_pico_tools}/toolchain/RISCV_PICO_2_3_1_0 CACHE PATH "Compiler")
else ()
    set(PICO_TOOLCHAIN_PATH ${_mite_pico_tools}/toolchain/15_2_Rel1 CACHE PATH "Compiler")
endif ()
set(picotool_DIR ${_mite_pico_tools}/picotool/${_mite_pico_sdk_version}/picotool CACHE PATH "picotool")
set(pioasm_DIR ${_mite_pico_tools}/tools/${_mite_pico_sdk_version}/pioasm CACHE PATH "pioasm")
# Ninja from the PATH, else the one in .pico-sdk
if (CMAKE_GENERATOR MATCHES "Ninja")
    file(GLOB _mite_ninja_dirs ${_mite_pico_tools}/ninja/*)
    find_program(CMAKE_MAKE_PROGRAM ninja PATHS ${_mite_ninja_dirs})
endif ()
foreach (_mite_path IN ITEMS PICO_SDK_PATH PICO_TOOLCHAIN_PATH)
    if (NOT IS_DIRECTORY ${${_mite_path}})
        message(FATAL_ERROR "No ${_mite_path} ${${_mite_path}}: install it with the Pico VS Code extension, "
            "or give its folder with -D${_mite_path}=...")
    endif ()
endforeach ()

# The TinyUSB master branch, newer than the SDK's, and kept here so that SDK updates don't change it
set(PICO_TINYUSB_PATH ${_mite_source_dir}/third_party/tinyusb)

include(${PICO_SDK_PATH}/pico_sdk_init.cmake)
