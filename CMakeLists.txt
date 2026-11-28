cmake_minimum_required(VERSION 3.25)

# ccache, if installed, caches the compiles. Paths relative to the build folder, which sits beside the
# source (`mite` in build_reference.sh too), let every checkout share the cache.
find_program(MITE_CCACHE ccache)
if (MITE_CCACHE)
    cmake_path(GET CMAKE_SOURCE_DIR PARENT_PATH _mite_source_parent)
    set(CMAKE_C_COMPILER_LAUNCHER ${MITE_CCACHE} base_dir=${_mite_source_parent} hash_dir=false)
    set(CMAKE_CXX_COMPILER_LAUNCHER ${CMAKE_C_COMPILER_LAUNCHER})
endif ()

# Naming a board (MITE_BOARD, see src/platform/pico/board.cmake) is enough to configure its firmware,
# and a build's name (MITE_BUILD) sets the board with the options. Without either, the build is for
# the PC: the SDL and headless frontends.
if (MITE_BUILD)
    include(${CMAKE_CURRENT_SOURCE_DIR}/src/platform/pico/build_name.cmake)
endif ()
if (MITE_BOARD)
    set(MITE_PLATFORM pico)
    include(${CMAKE_CURRENT_SOURCE_DIR}/src/platform/pico/sdk.cmake)
    set(_mite_languages C CXX ASM)
elseif (PICO_BOARD)
    message(FATAL_ERROR "Name the board with MITE_BOARD (see src/platform/pico/board.cmake), not PICO_BOARD")
else ()
    set(MITE_PLATFORM pc)
    set(_mite_languages CXX)
endif ()

project(mite
    VERSION 1.0.0
    DESCRIPTION "NES emulator for microcontrollers"
    LANGUAGES ${_mite_languages})

if (MITE_PLATFORM STREQUAL "pico")
    pico_sdk_init()
endif ()

if (NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif ()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
# The programs sit at the top of the build folder, wherever their source is
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})

find_package(Python3 REQUIRED COMPONENTS Interpreter)

list(APPEND CMAKE_MODULE_PATH ${PROJECT_SOURCE_DIR}/cmake)
include(mite_options)

add_subdirectory(src/base)
add_subdirectory(src/emu)
add_subdirectory(src/ui)
add_subdirectory(src/platform/${MITE_PLATFORM})
