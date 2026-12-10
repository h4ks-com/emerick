# One WebAssembly module with no JavaScript glue and no threads, so the main thread, an AudioWorklet and Node all
# instantiate it the same way.
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/empty.cpp "")
add_executable(emerick_runtime_wasm ${CMAKE_CURRENT_BINARY_DIR}/empty.cpp)
target_link_libraries(emerick_runtime_wasm PRIVATE emerick_runtime)
set_target_properties(emerick_runtime_wasm PROPERTIES OUTPUT_NAME emerick_runtime SUFFIX .wasm)

set(exported_functions _malloc _free)
foreach(function create destroy sample_rate audio_count audio_name set_audio play stop request event set_param set_seed render
        playing playing_part queued_part position_ticks queued_at_ticks last_error)
    list(APPEND exported_functions _emerick_player_${function})
endforeach()
list(JOIN exported_functions "," exported_functions)
target_link_options(emerick_runtime_wasm PRIVATE --no-entry -sSTANDALONE_WASM=1 -sALLOW_MEMORY_GROWTH=1
    -sFILESYSTEM=0 -sMALLOC=emmalloc -sEXPORTED_FUNCTIONS=${exported_functions})
