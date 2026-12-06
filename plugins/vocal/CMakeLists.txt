qt_add_library(emerick_vocal_view STATIC include/emerick/vocal/track_phrases.hpp src/track_phrases.cpp)
set_source_files_properties(qml/VocalInspector.qml PROPERTIES QT_RESOURCE_ALIAS VocalInspector.qml)
set_source_files_properties(qml/VocalEditor.qml PROPERTIES QT_RESOURCE_ALIAS VocalEditor.qml)
qt_add_qml_module(emerick_vocal_view
    URI Emerick.Vocal
    VERSION 1.0
    QML_FILES qml/VocalEditor.qml qml/VocalInspector.qml)
target_include_directories(emerick_vocal_view PUBLIC include)
target_link_libraries(emerick_vocal_view PUBLIC emerick_view_data emerick_vocal_score PRIVATE Qt6::Qml)
emerick_target(emerick_vocal_view)
if(EMERICK_VIEWER)
    return()
endif()

qt_add_library(emerick_vocal_plugin STATIC include/emerick/vocal/editor.hpp include/emerick/vocal/plugin.hpp
    include/emerick/vocal/renders.hpp src/editor.cpp src/editor_actions.cpp src/editor_actions.hpp src/plugin.cpp
    src/render_cache.cpp src/render_cache.hpp src/renders.cpp src/singers.cpp)
target_include_directories(emerick_vocal_plugin PUBLIC include PRIVATE src)
target_link_libraries(emerick_vocal_plugin PUBLIC emerick_app emerick_vocal emerick_vocal_view)
emerick_target(emerick_vocal_plugin)

if(EMERICK_BUILD_TESTS)
    emerick_test(emerick_vocal_plugin_tests tests/vocal_plugin_test.cpp tests/vocal_editor_test.cpp)
    target_include_directories(emerick_vocal_plugin_tests PRIVATE src ${PROJECT_SOURCE_DIR}/src/app/tests)
    target_link_libraries(emerick_vocal_plugin_tests PRIVATE emerick_vocal_plugin)
endif()
