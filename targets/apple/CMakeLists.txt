set(_registry_cpp "${CMAKE_CURRENT_BINARY_DIR}/module_registry.cpp")
unicxx_generate_registry(OUTPUT "${_registry_cpp}" TARGET_TYPE APPLE)

get_property(_modules GLOBAL PROPERTY UNICXX_MODULES)
get_property(_apple_headers GLOBAL PROPERTY UNICXX_MODULE_APPLE_HEADERS)
get_property(_apple_mms GLOBAL PROPERTY UNICXX_MODULE_APPLE_MMS)
get_property(_apple_dirs GLOBAL PROPERTY UNICXX_MODULE_APPLE_DIRS)
get_property(_cpp_dirs GLOBAL PROPERTY UNICXX_MODULE_CPP_DIRS)
get_property(_idl_targets GLOBAL PROPERTY UNICXX_MODULE_IDL_TARGETS)

set(_module_targets "")
foreach(_mod IN LISTS _modules)
  list(APPEND _module_targets "unicxx_mod_${_mod}")
endforeach()

if(_apple_headers)
  set_source_files_properties(${_apple_headers} PROPERTIES GENERATED TRUE)
endif()
if(_apple_mms)
  set_source_files_properties(${_apple_mms} PROPERTIES GENERATED TRUE)
endif()

add_library(unicxx_apple_bridge STATIC
  UniCxxBootstrap.h
  UniCxxBootstrap.mm
  "${_registry_cpp}"
  ${_apple_headers}
  ${_apple_mms}
)
set_target_properties(unicxx_apple_bridge PROPERTIES FOLDER "Targets")
source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES UniCxxBootstrap.h UniCxxBootstrap.mm)
source_group("generated" FILES "${_registry_cpp}" ${_apple_headers} ${_apple_mms})

if(_idl_targets)
  add_dependencies(unicxx_apple_bridge ${_idl_targets})
endif()

target_include_directories(unicxx_apple_bridge
  PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}"
    ${_apple_dirs}
    ${_cpp_dirs}
)

target_link_libraries(unicxx_apple_bridge
  PUBLIC
    unicxx_framework
    ${_module_targets}
    "-framework Foundation"
)

target_compile_features(unicxx_apple_bridge PUBLIC cxx_std_20)
target_compile_options(unicxx_apple_bridge PRIVATE
  -fno-exceptions
  -fobjc-arc
  -fvisibility=hidden
)
