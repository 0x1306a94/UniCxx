cmake_minimum_required(VERSION 3.20)
project(UniCxx LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set_property(GLOBAL PROPERTY USE_FOLDERS ON)

option(UNICXX_BUILD_TESTS "Build UniCxx unit tests" ON)
option(UNICXX_BUILD_EXAMPLES "Include examples/modules in module discovery" ON)

set(UNICXX_VERSION "0.1.0" CACHE STRING "UniCxx release version")
set(UNICXX_APPLE_BUNDLE_ID "io.unicxx.UniCxx" CACHE STRING "Apple UniCxx.framework bundle identifier")

set(UNICXX_MODULE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/modules" CACHE STRING
    "Semicolon-separated list of module root directories to auto-discover")
set(UNICXX_ENABLED_MODULES "" CACHE STRING
    "Optional whitelist of module names to enable (empty = enable all discovered modules)")
set(UNICXX_IDLGEN_EXECUTABLE "" CACHE FILEPATH
    "Prebuilt host unicxx-idlgen executable for cross-compilation")

if(APPLE)
  enable_language(OBJCXX)
endif()

# Third-party dependencies synced via depctl (see DEPS)
set(UNICXX_THIRD_PARTY_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party")
if(NOT EXISTS "${UNICXX_THIRD_PARTY_DIR}/nlohmann_json/single_include/nlohmann/json.hpp")
  message(FATAL_ERROR
    "Missing third_party/nlohmann_json. Run 'depctl' in repository root to sync dependencies.")
endif()

add_library(nlohmann_json INTERFACE)
add_library(nlohmann_json::nlohmann_json ALIAS nlohmann_json)
target_include_directories(nlohmann_json INTERFACE
  "${UNICXX_THIRD_PARTY_DIR}/nlohmann_json/single_include"
)

if(UNICXX_BUILD_TESTS)
  enable_testing()
  if(NOT EXISTS "${UNICXX_THIRD_PARTY_DIR}/googletest/CMakeLists.txt")
    message(FATAL_ERROR
      "Missing third_party/googletest. Run 'depctl' in repository root to sync dependencies.")
  endif()
  set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
  set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
  set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
  add_subdirectory("${UNICXX_THIRD_PARTY_DIR}/googletest" EXCLUDE_FROM_ALL)
  if(TARGET gtest)
    set_target_properties(gtest gtest_main PROPERTIES FOLDER "ThirdParty")
  endif()
endif()

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/UniCxxModule.cmake")

if(NOT CMAKE_CROSSCOMPILING AND NOT UNICXX_IDLGEN_EXECUTABLE)
  add_subdirectory(tools/idlgen)
endif()

add_subdirectory(framework)

set(_effective_module_dirs ${UNICXX_MODULE_DIRS})
if(UNICXX_BUILD_EXAMPLES)
  list(APPEND _effective_module_dirs "${CMAKE_CURRENT_SOURCE_DIR}/examples/modules")
endif()

unicxx_discover_modules(
  DIRS ${_effective_module_dirs}
  ENABLED ${UNICXX_ENABLED_MODULES}
)

if(ANDROID)
  add_subdirectory(targets/android)
elseif(OHOS)
  add_subdirectory(targets/harmony)
else()
  add_subdirectory(targets/host)
  if(APPLE)
    add_subdirectory(targets/apple)
  endif()
endif()

unicxx_sync_generated_manifest()
