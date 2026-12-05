add_library(emerick_vocal pitch_line.cpp)
target_include_directories(emerick_vocal PUBLIC include)
target_link_libraries(emerick_vocal PUBLIC emerick_core)
emerick_target(emerick_vocal)

if(EMERICK_BUILD_TESTS)
    emerick_test(emerick_vocal_tests tests/pitch_line_test.cpp)
    target_link_libraries(emerick_vocal_tests PRIVATE emerick_vocal)
endif()
