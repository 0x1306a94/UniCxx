set(_registry_cpp "${CMAKE_CURRENT_BINARY_DIR}/module_registry.cpp")
unicxx_generate_registry(OUTPUT "${_registry_cpp}" TARGET_TYPE HOST)

get_property(_modules GLOBAL PROPERTY UNICXX_MODULES)
set(_module_targets "")
foreach(_mod IN LISTS _modules)
  list(APPEND _module_targets "unicxx_mod_${_mod}")
endforeach()

add_executable(unicxx_host_demo
  main.cpp
  "${_registry_cpp}"
)
set_target_properties(unicxx_host_demo PROPERTIES FOLDER "Targets")
source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES main.cpp)
source_group("generated" FILES "${_registry_cpp}")

target_link_libraries(unicxx_host_demo PRIVATE
  unicxx_framework
  ${_module_targets}
)
target_compile_features(unicxx_host_demo PRIVATE cxx_std_20)
if(NOT MSVC)
  target_compile_options(unicxx_host_demo PRIVATE -fno-exceptions)
endif()
