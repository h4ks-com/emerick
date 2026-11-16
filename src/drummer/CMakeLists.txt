add_library(emerick_drummer device.cpp drum_map.cpp dynamics.cpp fills.cpp kit.cpp library.cpp performer.cpp region.cpp
    render.cpp selection.cpp)
target_include_directories(emerick_drummer PUBLIC include)
target_link_libraries(emerick_drummer PUBLIC emerick_core nlohmann_json::nlohmann_json)
emerick_target(emerick_drummer)
# The Drummer CLAP bundle links these into a loadable module.
set_target_properties(emerick_drummer PROPERTIES POSITION_INDEPENDENT_CODE ON)

add_library(emerick_drummer_device MODULE clap/drummer_plugin.cpp clap/params.cpp)
target_link_libraries(emerick_drummer_device PRIVATE emerick_drummer emerick_clap_support)
set_target_properties(emerick_drummer_device PROPERTIES PREFIX "" SUFFIX ".clap" OUTPUT_NAME "Emerick Drummer"
    LIBRARY_OUTPUT_DIRECTORY ${emerick_bundled_clap_folder})
if(APPLE)
    set_target_properties(emerick_drummer_device PROPERTIES BUNDLE TRUE BUNDLE_EXTENSION clap)
    set(drummer_resources "$<TARGET_BUNDLE_CONTENT_DIR:emerick_drummer_device>/Resources")
    set(drummer_bundle "$<TARGET_BUNDLE_DIR:emerick_drummer_device>")
else()
    set(drummer_resources "$<TARGET_FILE_DIR:emerick_drummer_device>")
    set(drummer_bundle "$<TARGET_FILE:emerick_drummer_device>")
endif()
emerick_target(emerick_drummer_device)
add_custom_command(TARGET emerick_drummer_device POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory ${drummer_resources}
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_CURRENT_SOURCE_DIR}/data/library.bin
        ${drummer_resources}/drummer-library.bin)

add_library(emerick_drummer_clap INTERFACE)
add_dependencies(emerick_drummer_clap emerick_drummer_device)
target_compile_definitions(emerick_drummer_clap INTERFACE EMERICK_DRUMMER_CLAP="${drummer_bundle}")

if(EMERICK_BUILD_TESTS)
    emerick_test(emerick_drummer_tests
        tests/drum_map_test.cpp
        tests/library_test.cpp
        tests/performer_test.cpp
        tests/region_test.cpp
        tests/render_test.cpp
        tests/selection_test.cpp)
    target_link_libraries(emerick_drummer_tests PRIVATE emerick_drummer)
    target_include_directories(emerick_drummer_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_definitions(emerick_drummer_tests PRIVATE
        EMERICK_DRUMMER_LIBRARY="${CMAKE_CURRENT_SOURCE_DIR}/data/library.bin")

    emerick_test(emerick_drummer_device_tests tests/device_test.cpp tests/device_state_test.cpp)
    target_include_directories(emerick_drummer_device_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/clap)
    target_link_libraries(emerick_drummer_device_tests PRIVATE emerick_engine emerick_drummer emerick_drummer_clap
        emerick_clap_support
        nlohmann_json::nlohmann_json)
    target_sources(emerick_drummer_device_tests PRIVATE clap/params.cpp)
    target_compile_definitions(emerick_drummer_device_tests PRIVATE
        EMERICK_DRUMMER_LIBRARY="${CMAKE_CURRENT_SOURCE_DIR}/data/library.bin")
endif()
