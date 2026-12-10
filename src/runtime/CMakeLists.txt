# The built-in effects' param table, which the views read without the engine.
add_library(emerick_effects src/effects.cpp)
target_include_directories(emerick_effects PUBLIC include)
target_link_libraries(emerick_effects PUBLIC emerick_core)
emerick_target(emerick_effects)
if(EMERICK_VIEWER)
    return()
endif()

# The engine's realtime playback and the headless player, which a game links without plugin hosting, device backends
# or file decoding.
add_library(emerick_runtime
    src/audio_backend.cpp
    src/clip_stream.cpp
    src/denormals.cpp
    src/engine.cpp
    src/memory_sound_files.cpp
    src/metronome_sounds.cpp
    src/midi_ports.cpp
    src/part_change.cpp
    src/player.cpp
    src/player_c.cpp
    src/plugin.cpp
    src/rt_amp.cpp
    src/rt_effects.cpp
    src/rt_limiter.cpp
    src/rt_metronome.cpp
    src/rt_midi.cpp
    src/rt_process.cpp
    src/rt_standard_effects.cpp
    src/snapshot_builder.cpp
    src/song.cpp
    src/take_recorder.cpp
    src/true_peak.cpp
    src/virtual_midi_backend.cpp)
target_include_directories(emerick_runtime PUBLIC include)
target_link_libraries(emerick_runtime PUBLIC emerick_core emerick_effects PRIVATE readerwriterqueue nlohmann_json::nlohmann_json)
emerick_target(emerick_runtime)
# The engine builds on the runtime's realtime parts, so it reads their private headers too.
set(emerick_runtime_private_include ${CMAKE_CURRENT_SOURCE_DIR}/src PARENT_SCOPE)

# The runtime must never pull in plugin hosting, device backends, MIDI ports, libsndfile or Qt, so a game can link it
# alone and it stays under its own license.
function(emerick_check_runtime_links target)
    get_target_property(links ${target} LINK_LIBRARIES)
    get_target_property(interface ${target} INTERFACE_LINK_LIBRARIES)
    foreach(link IN LISTS links interface)
        if(link MATCHES "clap|vst3|libremidi|miniaudio|CoreAudio|SNDFILE|sndfile|Qt")
            message(FATAL_ERROR "${target} links ${link}, which the runtime must leave out")
        endif()
        if(TARGET ${link})
            emerick_check_runtime_links(${link})
        endif()
    endforeach()
endfunction()
emerick_check_runtime_links(emerick_runtime)

if(EMERICK_BUILD_TESTS)
    emerick_test(emerick_runtime_tests tests/fixture_test.cpp tests/player_test.cpp tests/song_test.cpp)
    target_link_libraries(emerick_runtime_tests PRIVATE emerick_runtime)
    target_compile_definitions(emerick_runtime_tests PRIVATE EMERICK_RUNTIME_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixture")
endif()

if(EMERICK_RUNTIME_ONLY AND EMSCRIPTEN)
    add_subdirectory(js)
endif()
if(EMERICK_RUNTIME_PYTHON)
    add_subdirectory(python)
endif()
