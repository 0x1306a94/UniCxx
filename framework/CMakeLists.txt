unicxx_collect_public_headers(
  "${CMAKE_CURRENT_SOURCE_DIR}/include"
  "${CMAKE_CURRENT_SOURCE_DIR}/include/unicxx/platform"
  _fw_public_headers
)

unicxx_collect_src_files(
  "${CMAKE_CURRENT_SOURCE_DIR}/src"
  _fw_src_headers
  _fw_src_files
  _fw_src_plat_dirs
)

set(_fw_has_objc FALSE)
foreach(_src IN LISTS _fw_src_files)
  if(_src MATCHES "\\.(mm|m)$")
    set_source_files_properties("${_src}" PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    set(_fw_has_objc TRUE)
  endif()
endforeach()

set(_fw_all_files
  ${_fw_public_headers}
  ${_fw_src_headers}
  ${_fw_src_files}
)

add_library(unicxx_framework STATIC ${_fw_all_files})
set_target_properties(unicxx_framework PROPERTIES FOLDER "Framework")
source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES ${_fw_all_files})

target_include_directories(unicxx_framework PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}/include"
)
if(_fw_src_plat_dirs)
  target_include_directories(unicxx_framework PRIVATE ${_fw_src_plat_dirs})
endif()

target_compile_features(unicxx_framework PUBLIC cxx_std_20)
if(NOT MSVC)
  target_compile_options(unicxx_framework PRIVATE
    -fno-exceptions
    -fvisibility=hidden
    -fvisibility-inlines-hidden
    -ffunction-sections
    -fdata-sections
  )
endif()

find_package(Threads REQUIRED)
target_link_libraries(unicxx_framework PUBLIC Threads::Threads)
if(APPLE AND _fw_has_objc)
  target_link_libraries(unicxx_framework PUBLIC "-framework Foundation")
elseif(OHOS)
  target_link_libraries(unicxx_framework PUBLIC ace_napi.z)
endif()

if(UNICXX_BUILD_TESTS AND TARGET GTest::gtest_main AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/test")
  unicxx_collect_src_files(
    "${CMAKE_CURRENT_SOURCE_DIR}/test"
    _fw_test_headers
    _fw_test_files
    _fw_test_plat_dirs
  )
  foreach(_src IN LISTS _fw_test_files)
    if(_src MATCHES "\\.(mm|m)$")
      set_source_files_properties("${_src}" PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    endif()
  endforeach()
  if(_fw_test_files)
    add_executable(unicxx_framework_test ${_fw_test_headers} ${_fw_test_files})
    set_target_properties(unicxx_framework_test PROPERTIES FOLDER "Tests")
    source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES ${_fw_test_headers} ${_fw_test_files})
    target_link_libraries(unicxx_framework_test PRIVATE
      unicxx_framework
      GTest::gtest_main
    )
    target_compile_features(unicxx_framework_test PRIVATE cxx_std_20)
    if(NOT MSVC)
      target_compile_options(unicxx_framework_test PRIVATE -fno-exceptions)
    endif()
    add_test(NAME unicxx_framework_test COMMAND unicxx_framework_test)
  endif()
endif()
