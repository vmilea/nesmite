# What knows nothing of the NES or a platform.

add_library(mite_base ${MITE_LIBRARY_TYPE}
    crc32.cpp
    log.cpp)

add_library(mite::base ALIAS mite_base)

set(generated_dir ${CMAKE_CURRENT_BINARY_DIR}/generated)
configure_file(version.hpp.in ${generated_dir}/base/version.hpp @ONLY)

target_include_directories(mite_base PUBLIC
    ${PROJECT_SOURCE_DIR}/src
    ${generated_dir})

target_link_libraries(mite_base PRIVATE
    mite::options
    mite::warnings)
