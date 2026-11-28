# Frontend without video, for running test ROMs.

add_executable(mite_headless main.cpp)

target_link_libraries(mite_headless PRIVATE
    mite::pc
    mite::options
    mite::warnings)
