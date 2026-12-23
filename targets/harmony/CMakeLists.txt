set(_registry_cpp "${CMAKE_CURRENT_BINARY_DIR}/module_registry.cpp")
unicxx_generate_registry(OUTPUT "${_registry_cpp}" TARGET_TYPE HARMONY)

get_property(_modules GLOBAL PROPERTY UNICXX_MODULES)
set(_module_targets "")
foreach(_mod IN LISTS _modules)
  list(APPEND _module_targets "unicxx_mod_${_mod}")
endforeach()

add_library(unicxx SHARED
  napi_entry.cpp
  "${_registry_cpp}"
)

target_link_libraries(unicxx PRIVATE
  unicxx_framework
  ${_module_targets}
  ace_napi.z
)

unicxx_configure_shared_target(
  TARGET unicxx
  EXPORT_MAP "${CMAKE_CURRENT_SOURCE_DIR}/export.map"
)
