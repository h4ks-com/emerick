add_library(emerick_vocal guide_singer.cpp phrases.cpp pitch_line.cpp)
target_include_directories(emerick_vocal PUBLIC include)
target_link_libraries(emerick_vocal PUBLIC emerick_core)
emerick_target(emerick_vocal)

if(EMERICK_BUILD_TESTS)
    emerick_test(emerick_vocal_tests tests/guide_singer_test.cpp tests/phrases_test.cpp tests/pitch_line_test.cpp)
    target_link_libraries(emerick_vocal_tests PRIVATE emerick_vocal)
endif()
