# Build options and compiler flags shared by all NESmite targets.
#
# Targets opt in by linking `mite::options` (code generation flags), `mite::warnings` (diagnostics)
# and `mite::features` (what the frontend has).

if (NOT CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    message(FATAL_ERROR "NESmite currently supports only GCC and Clang (got ${CMAKE_CXX_COMPILER_ID}).")
endif ()

# The cart RAM pool in KiB: PRG RAM, CHR RAM and nametables. 48 fits every supported board, 28 every
# US commercial game but Romance of the Three Kingdoms II
set(MITE_CART_RAM_KIB 48)

# Linked into the Pico firmware as objects, for LTO without a linker plugin.
if (MITE_PLATFORM STREQUAL "pico")
    set(MITE_LIBRARY_TYPE OBJECT)
else ()
    set(MITE_LIBRARY_TYPE STATIC)
endif ()

#
# mite::options
#

add_library(mite_options INTERFACE)
add_library(mite::options ALIAS mite_options)

target_compile_definitions(mite_options INTERFACE MITE_CART_RAM_KIB=${MITE_CART_RAM_KIB})

# __FILE__ relative to the source folder: builds of the same code elsewhere (build_reference.sh) are
# byte-identical. ccache (CMakeLists.txt) passes the paths relative to the build folder instead.
cmake_path(RELATIVE_PATH PROJECT_SOURCE_DIR BASE_DIRECTORY ${PROJECT_BINARY_DIR}
    OUTPUT_VARIABLE _mite_source_relative)
target_compile_options(mite_options INTERFACE
    -fmacro-prefix-map=${PROJECT_SOURCE_DIR}/= -fmacro-prefix-map=${_mite_source_relative}/=)

# C++ only: the Pico firmware also compiles the Pico SDK's C sources.
set(_mite_cxx $<COMPILE_LANGUAGE:CXX>)
target_compile_options(mite_options INTERFACE
    "$<${_mite_cxx}:-fno-rtti;-fno-exceptions;-fno-threadsafe-statics;-fno-tree-vectorize;-ffast-math>")

if (CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    target_compile_options(mite_options INTERFACE
        $<${_mite_cxx}:-fno-semantic-interposition>
        # Inline only functions declared inline (or called once), so that the code decides what hot
        # paths inline: GCC's own picks cost ~9 KiB of code on the RP2350 for ~1% of speed.
        "$<${_mite_cxx}:-fno-inline-functions;-fno-inline-small-functions>"
        # No guessed targets for virtual calls (mappers, save state writers): each guess adds a
        # compare, a branch and an inlined copy (~10 KiB on RISC-V, no gain on the RP2350).
        $<${_mite_cxx}:-fno-devirtualize-speculatively>)
elseif (CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    target_compile_options(mite_options INTERFACE $<${_mite_cxx}:-fsized-deallocation>)
endif ()

# AVX2 (SIMD palette decoding), BMI and POPCNT
if (CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64)$")
    target_compile_options(mite_options INTERFACE -march=x86-64-v3)
endif ()

if (MITE_PLATFORM STREQUAL "pico")
    # MITE_MCU for the code shared by the microcontrollers, MITE_PICO for the chip's
    target_compile_definitions(mite_options INTERFACE MITE_MCU MITE_PICO)
    # Speed varies by ~1.5% with code placement. 16-byte alignment matches the fetch block and keeps
    # function placement fixed when other functions change (A/B measurements), where 32 only added
    # padding (~3.6 KiB across the firmware). Loops start on a word, as the cores fetch a word at a
    # time: one starting mid-word costs a fetch per iteration.
    target_compile_options(mite_options INTERFACE "$<${_mite_cxx}:-falign-functions=16;-falign-loops=4>")
endif ()

#
# Link-time optimization (non-Debug configurations only)
#

if (MITE_PLATFORM STREQUAL "pico")
    # C++ only: LTO of the Pico SDK's C sources breaks its --wrap'ed functions (printf etc.). The
    # RISC-V toolchain has no linker plugin, so the libraries are object libraries (see
    # MITE_LIBRARY_TYPE) with fat LTO objects. Without a plugin, LTO also keeps every global
    # function: -fwhole-program drops those main() doesn't reach (~8 KiB of code), so definitions
    # used from outside the C++ code need MITE_EXPORT.
    target_compile_options(mite_options INTERFACE
        "$<$<AND:${_mite_cxx},$<NOT:$<CONFIG:Debug>>>:-flto=auto;-ffat-lto-objects>")
    target_link_options(mite_options INTERFACE
        "$<$<NOT:$<CONFIG:Debug>>:-flto=auto;-flto-partition=none;-fwhole-program>")
else ()
    include(CheckIPOSupported)
    check_ipo_supported(RESULT _mite_ipo_supported OUTPUT _mite_ipo_output LANGUAGES CXX)
    if (_mite_ipo_supported)
        set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE ON)
        set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELWITHDEBINFO ON)
        set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_MINSIZEREL ON)
        if (CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
            # Optimize the whole program as a single unit.
            target_link_options(mite_options INTERFACE $<$<NOT:$<CONFIG:Debug>>:-flto-partition=none>)
        endif ()
    else ()
        message(WARNING "LTO not supported: ${_mite_ipo_output}")
    endif ()
endif ()

#
# mite::warnings
#

add_library(mite_warnings INTERFACE)
add_library(mite::warnings ALIAS mite_warnings)

target_compile_options(mite_warnings INTERFACE
    -Wall
    -Wextra
    -Wno-unused-parameter
    -Wno-missing-field-initializers)

#
# mite::features
#

# What the frontend has (outputs, settings), which the menus (src/ui/) adapt to: set by the
# platform's folder as MITE_FEATURE_* macros, each 0 or 1. The emulator doesn't link it.
add_library(mite_features INTERFACE)
add_library(mite::features ALIAS mite_features)
