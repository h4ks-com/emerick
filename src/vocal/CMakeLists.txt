add_library(emerick_vocal
    diffsinger_config.cpp
    diffsinger_dictionary.cpp
    diffsinger_models.cpp
    diffsinger_phonemizer.cpp
    diffsinger_singer.cpp
    diffsinger_timing.cpp
    guide_singer.cpp
    kana.cpp
    onnx_model.cpp
    oto.cpp
    phrases.cpp
    pitch_line.cpp
    resample.cpp
    utau_singer.cpp
    world_voice.cpp
    yaml_reading.cpp)
target_include_directories(emerick_vocal PUBLIC include)
target_link_libraries(emerick_vocal PUBLIC emerick_core PRIVATE emerick_engine world Qt6::Core PkgConfig::SNDFILE
    onnxruntime rapidyaml nlohmann_json::nlohmann_json)
emerick_target(emerick_vocal)

if(EMERICK_BUILD_TESTS)
    emerick_test(emerick_vocal_tests
        tests/diffsinger_phonemizer_test.cpp
        tests/diffsinger_singer_test.cpp
        tests/diffsinger_timing_test.cpp
        tests/guide_singer_test.cpp
        tests/phrases_test.cpp
        tests/pitch_line_test.cpp
        tests/resample_test.cpp
        tests/utau_singer_test.cpp)
    target_link_libraries(emerick_vocal_tests PRIVATE emerick_vocal Qt6::Core PkgConfig::SNDFILE)
    emerick_ship_onnxruntime(emerick_vocal_tests)

    # Render a phrase JSON with a UTAU or DiffSinger voice into a WAV, to check a real voicebank by ear.
    add_executable(emerick_vocal_render tools/render_phrase.cpp)
    emerick_target(emerick_vocal_render)
    target_link_libraries(emerick_vocal_render PRIVATE emerick_vocal emerick_engine nlohmann_json::nlohmann_json
        PkgConfig::SNDFILE)

    add_executable(emerick_vocal_render_ds tools/render_ds.cpp)
    emerick_target(emerick_vocal_render_ds)
    target_link_libraries(emerick_vocal_render_ds PRIVATE emerick_vocal nlohmann_json::nlohmann_json PkgConfig::SNDFILE)
    emerick_ship_onnxruntime(emerick_vocal_render_ds)
endif()
