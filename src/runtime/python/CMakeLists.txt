find_package(Python 3.10 REQUIRED COMPONENTS Interpreter Development.Module)
find_package(nanobind CONFIG REQUIRED)

nanobind_add_module(emerick_runtime_python NB_STATIC module.cpp)
set_target_properties(emerick_runtime_python PROPERTIES OUTPUT_NAME emerick_runtime)
target_link_libraries(emerick_runtime_python PRIVATE emerick_runtime)
install(TARGETS emerick_runtime_python LIBRARY DESTINATION . COMPONENT python_module)
