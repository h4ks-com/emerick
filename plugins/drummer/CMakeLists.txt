qt_add_library(emerick_drummer_plugin STATIC include/emerick/drummer/plugin.hpp src/plugin.cpp src/regions.cpp
    src/regions.hpp)
set_source_files_properties(qml/DrummerInspector.qml PROPERTIES QT_RESOURCE_ALIAS DrummerInspector.qml)
qt_add_qml_module(emerick_drummer_plugin
    URI Emerick.Drummer
    VERSION 1.0
    QML_FILES qml/DrummerInspector.qml)
target_include_directories(emerick_drummer_plugin PUBLIC include PRIVATE src)
target_link_libraries(emerick_drummer_plugin PUBLIC emerick_app emerick_drummer PRIVATE Qt6::Qml)
emerick_target(emerick_drummer_plugin)

if(EMERICK_BUILD_TESTS)
    emerick_test(emerick_drummer_plugin_tests tests/drummer_plugin_test.cpp)
    target_include_directories(emerick_drummer_plugin_tests PRIVATE src ${PROJECT_SOURCE_DIR}/src/app/tests)
    target_link_libraries(emerick_drummer_plugin_tests PRIVATE emerick_drummer_plugin emerick_drummer emerick_gm_clap
        emerick_drummer_clap emerick_test_clap)
endif()
