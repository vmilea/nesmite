# The menus, shared by the frontends.

# The font's glyphs
set(font_dir ${PROJECT_SOURCE_DIR}/tools/ui)
set(generated_dir ${CMAKE_CURRENT_BINARY_DIR}/generated)
add_custom_command(OUTPUT ${generated_dir}/ui/font_glyphs.hpp
    COMMAND ${Python3_EXECUTABLE} -I ${font_dir}/font.py ${font_dir}/font_5x5.txt ${generated_dir}/ui/font_glyphs.hpp
    DEPENDS ${font_dir}/font.py ${font_dir}/font_5x5.txt
    VERBATIM)

add_library(mite_ui ${MITE_LIBRARY_TYPE}
    home.cpp
    menu.cpp
    menu_common.cpp
    overlay.cpp
    settings.cpp
    ${generated_dir}/ui/font_glyphs.hpp)

add_library(mite::ui ALIAS mite_ui)

target_include_directories(mite_ui PUBLIC ${generated_dir})

target_link_libraries(mite_ui
    PUBLIC
        mite::base
        mite::emu
        mite::features
    PRIVATE
        mite::options
        mite::warnings)
