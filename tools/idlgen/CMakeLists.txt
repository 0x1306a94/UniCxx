cmake_minimum_required(VERSION 3.20)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  project(unicxx-idlgen LANGUAGES CXX)
  set(CMAKE_CXX_STANDARD 20)
  set(CMAKE_CXX_STANDARD_REQUIRED ON)
  set(CMAKE_CXX_EXTENSIONS OFF)
endif()

set(_idlgen_headers
  src/ast.h
  src/parser.h
  src/generator.h
)

set(_idlgen_sources
  src/parser.cpp
  src/naming.cpp
  src/cpp_generator.cpp
  src/android_generator.cpp
  src/apple_generator.cpp
  src/harmony_generator.cpp
)

add_library(unicxx_idlgen_lib STATIC
  ${_idlgen_headers}
  ${_idlgen_sources}
)
set_target_properties(unicxx_idlgen_lib PROPERTIES FOLDER "Tools")
source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES ${_idlgen_headers} ${_idlgen_sources})

target_include_directories(unicxx_idlgen_lib PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_features(unicxx_idlgen_lib PUBLIC cxx_std_20)
if(NOT MSVC)
  target_compile_options(unicxx_idlgen_lib PRIVATE -fno-exceptions)
endif()

add_executable(unicxx-idlgen src/main.cpp)
set_target_properties(unicxx-idlgen PROPERTIES FOLDER "Tools")
source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES src/main.cpp)
target_link_libraries(unicxx-idlgen PRIVATE unicxx_idlgen_lib)
target_compile_features(unicxx-idlgen PRIVATE cxx_std_20)
if(NOT MSVC)
  target_compile_options(unicxx-idlgen PRIVATE -fno-exceptions)
endif()

if(UNICXX_BUILD_TESTS AND TARGET GTest::gtest_main)
  add_executable(unicxx_idlgen_test test/idlgen_test.cpp)
  set_target_properties(unicxx_idlgen_test PROPERTIES FOLDER "Tests")
  source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES test/idlgen_test.cpp)
  target_link_libraries(unicxx_idlgen_test PRIVATE unicxx_idlgen_lib GTest::gtest_main)
  target_compile_features(unicxx_idlgen_test PRIVATE cxx_std_20)
  if(NOT MSVC)
    target_compile_options(unicxx_idlgen_test PRIVATE -fno-exceptions)
  endif()
  add_test(NAME unicxx_idlgen_test COMMAND unicxx_idlgen_test)
endif()
