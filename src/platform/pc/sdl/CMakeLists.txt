# The desktop frontend, on SDL3.

add_executable(mite
    ../../common/frontend.cpp
    ../../common/input/gamepad_input.cpp
    audio.cpp
    crt_decoder.cpp
    crt_tube.cpp
    main.cpp)

# Unoptimized, the CRT decoder's filters take several times as long, which caps fast-forward: Debug
# builds optimize it as Release does, keeping its asserts and debug info.
set_source_files_properties(crt_decoder.cpp PROPERTIES COMPILE_OPTIONS $<$<CONFIG:Debug>:-O3>)

target_compile_definitions(mite PRIVATE MITE_TRIAGE_SCRIPT="${PROJECT_SOURCE_DIR}/scripts/triage.py")

target_link_libraries(mite PRIVATE
    mite::pc
    mite::options
    mite::warnings
    SDL3::SDL3)
