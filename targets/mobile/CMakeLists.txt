cmake_minimum_required(VERSION 3.20)
project(UniCxxMobile LANGUAGES C CXX)

if(ANDROID)
  set(_unicxx_platform "android")
  set(_unicxx_prepare_hint "make android-prepare")
elseif(OHOS)
  set(_unicxx_platform "harmony")
  set(_unicxx_prepare_hint "make harmony-prepare")
else()
  message(FATAL_ERROR
    "targets/mobile/CMakeLists.txt is only intended for Android or HarmonyOS builds.")
endif()

get_filename_component(_unicxx_root "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(_unicxx_config "${_unicxx_root}/build_tools/${_unicxx_platform}_config.cmake")
if(NOT EXISTS "${_unicxx_config}")
  message(FATAL_ERROR
    "Missing ${_unicxx_config}. Run '${_unicxx_prepare_hint}' in repository root first.")
endif()

include("${_unicxx_config}")
add_subdirectory("${_unicxx_root}" "${CMAKE_CURRENT_BINARY_DIR}/unicxx")
