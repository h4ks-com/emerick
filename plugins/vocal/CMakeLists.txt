qt_add_library(emerick_vocal_plugin STATIC include/emerick/vocal/plugin.hpp include/emerick/vocal/renders.hpp
    include/emerick/vocal/track_phrases.hpp src/plugin.cpp src/render_cache.cpp src/render_cache.hpp src/renders.cpp
    src/singers.cpp src/track_phrases.cpp)
set_source_files_properties(qml/VocalInspector.qml PROPERTIES QT_RESOURCE_ALIAS VocalInspector.qml)
qt_add_qml_module(emerick_vocal_plugin
    URI Emerick.Vocal
    VERSION 1.0
    QML_FILES qml/VocalInspector.qml)
target_include_directories(emerick_vocal_plugin PUBLIC include PRIVATE src)
target_link_libraries(emerick_vocal_plugin PUBLIC emerick_app emerick_vocal PRIVATE Qt6::Qml)
emerick_target(emerick_vocal_plugin)

if(EMERICK_BUILD_TESTS)
    emerick_test(emerick_vocal_plugin_tests tests/vocal_plugin_test.cpp)
    target_include_directories(emerick_vocal_plugin_tests PRIVATE src ${PROJECT_SOURCE_DIR}/src/app/tests)
    target_link_libraries(emerick_vocal_plugin_tests PRIVATE emerick_vocal_plugin)
endif()
