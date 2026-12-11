add_library(emerick_vocal_score expression.cpp phrases.cpp pitch_line.cpp)
target_include_directories(emerick_vocal_score PUBLIC include)
target_link_libraries(emerick_vocal_score PUBLIC emerick_core nlohmann_json::nlohmann_json)
emerick_target(emerick_vocal_score)
if(EMERICK_VIEWER)
    return()
endif()

add_library(emerick_vocal
    cmudict.cpp
    diffsinger_config.cpp
    diffsinger_dictionary.cpp
    diffsinger_models.cpp
    diffsinger_phonemizer.cpp
    diffsinger_singer.cpp
    diffsinger_timing.cpp
    english_guess.cpp
    guide_singer.cpp
    kana.cpp
    onnx_model.cpp
    oto.cpp
    readings.cpp
    resample.cpp
    utau_singer.cpp
    world_voice.cpp
    yaml_reading.cpp)
target_include_directories(emerick_vocal PUBLIC include)
target_link_libraries(emerick_vocal PUBLIC emerick_vocal_score PRIVATE emerick_engine world Qt6::Core PkgConfig::SNDFILE
    onnxruntime rapidyaml nlohmann_json::nlohmann_json)
emerick_target(emerick_vocal)
qt_add_resources(emerick_vocal cmudict PREFIX /cmudict BASE ${cmudict_SOURCE_DIR}
    FILES ${cmudict_SOURCE_DIR}/cmudict.dict ${cmudict_SOURCE_DIR}/LICENSE)
qt_add_resources(emerick_vocal readings PREFIX /readings BASE data
    FILES data/chinese.txt data/unidic-BSD data/pypinyin-LICENSE)
qt_add_resources(emerick_vocal japanese_readings PREFIX /readings BASE data BIG_RESOURCES OPTIONS -no-compress
    FILES data/japanese.bin)

if(EMERICK_BUILD_TESTS)
    emerick_test(emerick_vocal_tests
        tests/diffsinger_models_test.cpp
        tests/diffsinger_phonemizer_test.cpp
        tests/diffsinger_singer_test.cpp
        tests/diffsinger_timing_test.cpp
        tests/expression_test.cpp
        tests/guide_singer_test.cpp
        tests/kana_test.cpp
        tests/phrases_test.cpp
        tests/pitch_line_test.cpp
        tests/readings_test.cpp
        tests/resample_test.cpp
        tests/utau_singer_test.cpp)
    target_include_directories(emerick_vocal_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(emerick_vocal_tests PRIVATE emerick_vocal Qt6::Core PkgConfig::SNDFILE onnxruntime)
    emerick_ship_onnxruntime(emerick_vocal_tests)

    # Render a phrase JSON with a UTAU or DiffSinger voice into a WAV, to check a real voicebank by ear.
    add_executable(emerick_vocal_render tools/render_phrase.cpp)
    emerick_target(emerick_vocal_render)
    target_link_libraries(emerick_vocal_render PRIVATE emerick_vocal emerick_engine nlohmann_json::nlohmann_json
        PkgConfig::SNDFILE)
    emerick_ship_onnxruntime(emerick_vocal_render)
endif()
