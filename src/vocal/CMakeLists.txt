add_library(emerick_vocal guide_singer.cpp phrases.cpp pitch_line.cpp kana.cpp oto.cpp utau_singer.cpp world_voice.cpp)
target_include_directories(emerick_vocal PUBLIC include)
target_link_libraries(emerick_vocal PUBLIC emerick_core PRIVATE emerick_engine world Qt6::Core PkgConfig::SNDFILE)
emerick_target(emerick_vocal)

if(EMERICK_BUILD_TESTS)
    emerick_test(emerick_vocal_tests tests/guide_singer_test.cpp tests/phrases_test.cpp tests/pitch_line_test.cpp
        tests/utau_singer_test.cpp)
    target_link_libraries(emerick_vocal_tests PRIVATE emerick_vocal Qt6::Core PkgConfig::SNDFILE)

    add_executable(emerick_vocal_render tools/render_phrase.cpp)
    emerick_target(emerick_vocal_render)
    target_link_libraries(emerick_vocal_render PRIVATE emerick_vocal emerick_engine nlohmann_json::nlohmann_json PkgConfig::SNDFILE)
endif()
