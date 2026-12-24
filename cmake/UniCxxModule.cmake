include_guard(GLOBAL)

get_filename_component(UNICXX_ROOT_DIR "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)

function(unicxx_apply_cxx_options TARGET)
  if(NOT MSVC)
    target_compile_options(${TARGET} PRIVATE
      -fno-exceptions
      -fno-rtti
      -fvisibility=hidden
      -fvisibility-inlines-hidden
      -ffunction-sections
      -fdata-sections
    )
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
      target_compile_options(${TARGET} PRIVATE $<$<NOT:$<CONFIG:Debug>>:-Oz>)
    else()
      target_compile_options(${TARGET} PRIVATE $<$<NOT:$<CONFIG:Debug>>:-Os>)
    endif()
    if(ANDROID OR OHOS)
      target_compile_options(${TARGET} PRIVATE $<$<NOT:$<CONFIG:Debug>>:-flto=thin>)
    endif()
  endif()
endfunction()

function(_unicxx_to_pascal_case INPUT OUTPUT_VAR)
  string(REPLACE "-" "_" _normalized "${INPUT}")
  string(REPLACE "_" ";" _parts "${_normalized}")
  set(_result "")
  foreach(_part IN LISTS _parts)
    if(NOT _part STREQUAL "")
      string(SUBSTRING "${_part}" 0 1 _first)
      string(TOUPPER "${_first}" _first)
      string(SUBSTRING "${_part}" 1 -1 _rest)
      string(APPEND _result "${_first}${_rest}")
    endif()
  endforeach()
  set(${OUTPUT_VAR} "${_result}" PARENT_SCOPE)
endfunction()

# Resolves active platform subdirectories relative to any platform/ root.
function(unicxx_get_platform_dirs OUT_DIRS)
  set(_dirs "")
  if(ANDROID)
    list(APPEND _dirs "android")
  elseif(OHOS)
    list(APPEND _dirs "harmony")
  elseif(IOS)
    list(APPEND _dirs "apple" "apple/ios")
  elseif(APPLE)
    list(APPEND _dirs "apple" "apple/macos")
  elseif(WIN32)
    list(APPEND _dirs "windows")
  elseif(UNIX)
    list(APPEND _dirs "linux")
  endif()
  set(${OUT_DIRS} "${_dirs}" PARENT_SCOPE)
endfunction()

# Collects direct files inside a platform directory (without recursing into sub-platform folders
# like apple/ios or apple/macos, which are collected explicitly when active).
function(unicxx_collect_platform_files PLATFORM_ROOT OUT_HEADERS OUT_SOURCES)
  unicxx_get_platform_dirs(_active_plats)
  set(_headers "")
  set(_sources "")
  foreach(_plat IN LISTS _active_plats)
    set(_plat_dir "${PLATFORM_ROOT}/${_plat}")
    if(EXISTS "${_plat_dir}")
      file(GLOB _h CONFIGURE_DEPENDS
        "${_plat_dir}/*.h"
        "${_plat_dir}/*.hpp"
      )
      file(GLOB _s CONFIGURE_DEPENDS
        "${_plat_dir}/*.cpp"
        "${_plat_dir}/*.cc"
        "${_plat_dir}/*.c"
        "${_plat_dir}/*.mm"
        "${_plat_dir}/*.m"
      )
      list(APPEND _headers ${_h})
      list(APPEND _sources ${_s})
    endif()
  endforeach()
  set(${OUT_HEADERS} "${_headers}" PARENT_SCOPE)
  set(${OUT_SOURCES} "${_sources}" PARENT_SCOPE)
endfunction()

# Collects public headers under INCLUDE_ROOT while keeping only active platform/<os>/ subdirs.
function(unicxx_collect_public_headers INCLUDE_ROOT PLATFORM_ROOT OUT_HEADERS)
  set(_result "")
  if(EXISTS "${INCLUDE_ROOT}")
    file(GLOB_RECURSE _all_h CONFIGURE_DEPENDS
      "${INCLUDE_ROOT}/*.h"
      "${INCLUDE_ROOT}/*.hpp"
    )
    set(_known_plats "apple;android;harmony;linux;windows")
    foreach(_f IN LISTS _all_h)
      set(_is_plat_specific FALSE)
      if(PLATFORM_ROOT)
        foreach(_p IN LISTS _known_plats)
          string(FIND "${_f}" "${PLATFORM_ROOT}/${_p}/" _pos)
          if(NOT _pos EQUAL -1)
            set(_is_plat_specific TRUE)
            break()
          endif()
        endforeach()
      endif()
      if(NOT _is_plat_specific)
        list(APPEND _result "${_f}")
      endif()
    endforeach()
  endif()
  if(PLATFORM_ROOT AND EXISTS "${PLATFORM_ROOT}")
    unicxx_collect_platform_files("${PLATFORM_ROOT}" _active_h _unused_s)
    list(APPEND _result ${_active_h})
  endif()
  set(${OUT_HEADERS} "${_result}" PARENT_SCOPE)
endfunction()

# Collects common sources under SRC_ROOT (excluding SRC_ROOT/platform/) plus active SRC_ROOT/platform/<os>/.
function(unicxx_collect_src_files SRC_ROOT OUT_HEADERS OUT_SOURCES OUT_PLAT_DIRS)
  set(_headers "")
  set(_sources "")
  set(_plat_dirs "")
  if(EXISTS "${SRC_ROOT}")
    file(GLOB_RECURSE _all_h CONFIGURE_DEPENDS
      "${SRC_ROOT}/*.h"
      "${SRC_ROOT}/*.hpp"
    )
    file(GLOB_RECURSE _all_s CONFIGURE_DEPENDS
      "${SRC_ROOT}/*.cpp"
      "${SRC_ROOT}/*.cc"
      "${SRC_ROOT}/*.c"
    )
    set(_plat_prefix "${SRC_ROOT}/platform/")
    foreach(_f IN LISTS _all_h)
      string(FIND "${_f}" "${_plat_prefix}" _pos)
      if(_pos EQUAL -1)
        list(APPEND _headers "${_f}")
      endif()
    endforeach()
    foreach(_f IN LISTS _all_s)
      string(FIND "${_f}" "${_plat_prefix}" _pos)
      if(_pos EQUAL -1)
        list(APPEND _sources "${_f}")
      endif()
    endforeach()
    if(EXISTS "${SRC_ROOT}/platform")
      unicxx_collect_platform_files("${SRC_ROOT}/platform" _plat_h _plat_s)
      list(APPEND _headers ${_plat_h})
      list(APPEND _sources ${_plat_s})
      unicxx_get_platform_dirs(_active_plats)
      foreach(_plat IN LISTS _active_plats)
        if(EXISTS "${SRC_ROOT}/platform/${_plat}")
          list(APPEND _plat_dirs "${SRC_ROOT}/platform/${_plat}")
        endif()
      endforeach()
    endif()
  endif()
  set(${OUT_HEADERS} "${_headers}" PARENT_SCOPE)
  set(${OUT_SOURCES} "${_sources}" PARENT_SCOPE)
  set(${OUT_PLAT_DIRS} "${_plat_dirs}" PARENT_SCOPE)
endfunction()

# Ensures a runnable host unicxx-idlgen binary is ready during CMake configure phase so that
# generated files exist immediately on disk (visible in Xcode / IDEs before the first build).
function(unicxx_ensure_idlgen OUT_BIN)
  if(UNICXX_IDLGEN_EXECUTABLE)
    if(NOT EXISTS "${UNICXX_IDLGEN_EXECUTABLE}")
      message(FATAL_ERROR "UNICXX_IDLGEN_EXECUTABLE does not exist: ${UNICXX_IDLGEN_EXECUTABLE}")
    endif()
    set(${OUT_BIN} "${UNICXX_IDLGEN_EXECUTABLE}" PARENT_SCOPE)
    return()
  endif()

  if(CMAKE_CROSSCOMPILING)
    message(FATAL_ERROR
      "Cross-compiling requires a prebuilt host unicxx-idlgen. "
      "Build tools/idlgen on the host first and pass -DUNICXX_IDLGEN_EXECUTABLE=/path/to/unicxx-idlgen.")
  endif()

  get_property(_cached_bin GLOBAL PROPERTY _UNICXX_BOOTSTRAPPED_IDLGEN)
  if(_cached_bin AND EXISTS "${_cached_bin}")
    set(${OUT_BIN} "${_cached_bin}" PARENT_SCOPE)
    return()
  endif()

  set(_idlgen_src "${UNICXX_ROOT_DIR}/tools/idlgen")
  set(_idlgen_build "${CMAKE_BINARY_DIR}/_host_idlgen")

  set(_gen_args "")
  if(NOT CMAKE_HOST_WIN32)
    set(_gen_args -G "Unix Makefiles")
  endif()

  message(STATUS "UniCxx: bootstrapping host unicxx-idlgen in ${_idlgen_build}")
  execute_process(
    COMMAND "${CMAKE_COMMAND}" ${_gen_args}
      -S "${_idlgen_src}"
      -B "${_idlgen_build}"
      -DCMAKE_BUILD_TYPE=Release
      -DUNICXX_BUILD_TESTS=OFF
    RESULT_VARIABLE _cfg_rc
    OUTPUT_QUIET
  )
  if(NOT _cfg_rc EQUAL 0)
    message(FATAL_ERROR "Failed to configure host unicxx-idlgen (exit ${_cfg_rc})")
  endif()

  execute_process(
    COMMAND "${CMAKE_COMMAND}"
      --build "${_idlgen_build}"
      --target unicxx-idlgen
      --parallel
    RESULT_VARIABLE _build_rc
    OUTPUT_QUIET
  )
  if(NOT _build_rc EQUAL 0)
    message(FATAL_ERROR "Failed to build host unicxx-idlgen (exit ${_build_rc})")
  endif()

  set(_bin "${_idlgen_build}/unicxx-idlgen${CMAKE_HOST_EXECUTABLE_SUFFIX}")
  if(NOT EXISTS "${_bin}")
    set(_bin "${_idlgen_build}/Release/unicxx-idlgen${CMAKE_HOST_EXECUTABLE_SUFFIX}")
  endif()
  if(NOT EXISTS "${_bin}")
    message(FATAL_ERROR "Bootstrapped unicxx-idlgen binary not found in ${_idlgen_build}")
  endif()

  set_property(GLOBAL PROPERTY _UNICXX_BOOTSTRAPPED_IDLGEN "${_bin}")
  set(${OUT_BIN} "${_bin}" PARENT_SCOPE)
endfunction()

# Convention-over-configuration module registration:
#   <module>/
#     module.cmake
#     idl/<name>.unicxx           (optional; generated immediately at configure time)
#     include/**/*.h              (public headers, shown in IDE project tree)
#     src/**/*.{h,hpp,cpp}        (common sources, excluding src/platform/**)
#     src/platform/<os>/**        (auto-selected by target platform; zero #ifdef macros)
#     test/*_test.cpp             (optional; auto-registered to CTest when UNICXX_BUILD_TESTS=ON)
function(unicxx_add_module)
  cmake_parse_arguments(MOD
    ""
    "NAME;IDL"
    "DEPS;APPLE_LIBS;ANDROID_LIBS;HARMONY_LIBS;LINUX_LIBS;WINDOWS_LIBS"
    ${ARGN}
  )

  if(NOT MOD_NAME)
    message(FATAL_ERROR "unicxx_add_module requires NAME")
  endif()

  set(_mod_root "${CMAKE_CURRENT_LIST_DIR}")
  set(_lib_target "unicxx_mod_${MOD_NAME}")

  # 1. Public headers (include/, with optional include/unicxx/<name>/platform/<os>/)
  set(_public_headers "")
  set(_public_includes "")
  if(EXISTS "${_mod_root}/include")
    list(APPEND _public_includes "${_mod_root}/include")
    unicxx_collect_public_headers(
      "${_mod_root}/include"
      "${_mod_root}/include/unicxx/${MOD_NAME}/platform"
      _public_headers
    )
  endif()

  # 2. Common & active platform sources under src/ and src/platform/<os>/
  set(_src_headers "")
  set(_src_files "")
  set(_src_plat_dirs "")
  if(EXISTS "${_mod_root}/src")
    list(APPEND _public_includes "${_mod_root}/src")
    unicxx_collect_src_files(
      "${_mod_root}/src"
      _src_headers
      _src_files
      _src_plat_dirs
    )
    list(APPEND _public_includes ${_src_plat_dirs})
  endif()

  # Enable ARC for Objective-C++ platform files automatically and link Foundation
  set(_has_objc_sources FALSE)
  foreach(_src IN LISTS _src_files)
    if(_src MATCHES "\\.(mm|m)$")
      set_source_files_properties("${_src}" PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
      set(_has_objc_sources TRUE)
    endif()
  endforeach()

  # 3. Optional IDL auto-discovery & immediate configure-time generation
  set(_idl_file "")
  if(MOD_IDL)
    get_filename_component(_idl_file "${MOD_IDL}" ABSOLUTE BASE_DIR "${_mod_root}")
  elseif(EXISTS "${_mod_root}/idl/${MOD_NAME}.unicxx")
    set(_idl_file "${_mod_root}/idl/${MOD_NAME}.unicxx")
  endif()

  set(_gen_files "")
  set(_gen_root "${CMAKE_BINARY_DIR}/generated")
  if(_idl_file)
    set(_manifest "${_gen_root}/manifests/${MOD_NAME}.cmake")
    unicxx_ensure_idlgen(_idlgen_bin)

    set(_idl_targets "cpp")
    if(ANDROID)
      set(_idl_targets "cpp,android-jni")
    elseif(OHOS)
      set(_idl_targets "cpp,harmony-napi")
    elseif(APPLE)
      set(_idl_targets "cpp,apple")
    endif()

    execute_process(
      COMMAND "${_idlgen_bin}"
        --idl "${_idl_file}"
        --out "${_gen_root}"
        --targets "${_idl_targets}"
        --cmake-manifest "${_manifest}"
      RESULT_VARIABLE _gen_rc
    )
    if(NOT _gen_rc EQUAL 0)
      message(FATAL_ERROR "unicxx-idlgen failed for ${_idl_file} (exit ${_gen_rc})")
    endif()

    # Re-run configure automatically whenever the IDL file or idlgen binary changes
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
      "${_idl_file}"
      "${_idlgen_bin}"
    )

    include("${_manifest}")
    unicxx_record_generated_files(
      "${_manifest}"
      ${UNICXX_GEN_CPP_HEADERS}
      ${UNICXX_GEN_CPP_SOURCES}
      ${UNICXX_GEN_APPLE_HEADERS}
      ${UNICXX_GEN_APPLE_PRIVATE_HEADERS}
      ${UNICXX_GEN_APPLE_SOURCES}
      ${UNICXX_GEN_ANDROID_SOURCES}
      ${UNICXX_GEN_ANDROID_KOTLIN}
      ${UNICXX_GEN_HARMONY_HEADERS}
      ${UNICXX_GEN_HARMONY_SOURCES}
      ${UNICXX_GEN_HARMONY_DTS}
    )
    list(APPEND _gen_files ${UNICXX_GEN_CPP_HEADERS} ${UNICXX_GEN_CPP_SOURCES})
    if(ANDROID)
      list(APPEND _gen_files ${UNICXX_GEN_ANDROID_SOURCES})
    elseif(OHOS)
      list(APPEND _gen_files ${UNICXX_GEN_HARMONY_HEADERS} ${UNICXX_GEN_HARMONY_SOURCES})
      list(APPEND _public_includes "${_gen_root}/harmony/napi")
    endif()
    list(APPEND _public_includes "${_gen_root}/cpp")
    set_property(GLOBAL APPEND PROPERTY UNICXX_MODULE_CPP_DIRS "${_gen_root}/cpp")

    # UNICXX_IDL_MODULES lists modules with platform bindings only; modules whose IDL declares
    # nothing but @internal types generate C++ code only and are skipped by the registries.
    if(UNICXX_GEN_APPLE_HEADERS OR UNICXX_GEN_ANDROID_SOURCES OR UNICXX_GEN_HARMONY_SOURCES)
      set_property(GLOBAL APPEND PROPERTY UNICXX_IDL_MODULES "${MOD_NAME}")
      set_property(GLOBAL APPEND PROPERTY UNICXX_MODULE_APPLE_DIRS
        "${_gen_root}/apple/unicxx/${MOD_NAME}")
    endif()
    set_property(GLOBAL PROPERTY "UNICXX_MOD_${MOD_NAME}_APPLE_PUBLIC_HEADERS"
      ${UNICXX_GEN_APPLE_HEADERS})
    set_property(GLOBAL PROPERTY "UNICXX_MOD_${MOD_NAME}_APPLE_PRIVATE_HEADERS"
      ${UNICXX_GEN_APPLE_PRIVATE_HEADERS})
    set_property(GLOBAL PROPERTY "UNICXX_MOD_${MOD_NAME}_APPLE_SOURCES"
      ${UNICXX_GEN_APPLE_SOURCES})
    if(UNICXX_GEN_APPLE_OBJC_PREFIXES)
      set_property(GLOBAL APPEND PROPERTY UNICXX_MODULE_APPLE_OBJC_PREFIXES
        ${UNICXX_GEN_APPLE_OBJC_PREFIXES})
    endif()
  endif()

  set(_local_files
    ${_public_headers}
    ${_src_headers}
    ${_src_files}
  )
  if(_idl_file)
    list(APPEND _local_files "${_idl_file}")
  endif()

  add_library(${_lib_target} STATIC
    ${_local_files}
    ${_gen_files}
  )
  set_target_properties(${_lib_target} PROPERTIES FOLDER "Modules")

  source_group(TREE "${_mod_root}" FILES ${_local_files})
  if(_gen_files)
    source_group(TREE "${_gen_root}" PREFIX "generated" FILES ${_gen_files})
  endif()

  list(REMOVE_DUPLICATES _public_includes)
  target_include_directories(${_lib_target} PUBLIC ${_public_includes})

  set(_platform_libs "")
  if(ANDROID)
    list(APPEND _platform_libs ${MOD_ANDROID_LIBS})
  elseif(OHOS)
    list(APPEND _platform_libs ${MOD_HARMONY_LIBS})
  elseif(APPLE)
    list(APPEND _platform_libs ${MOD_APPLE_LIBS})
    if(_has_objc_sources)
      list(APPEND _platform_libs "-framework Foundation")
    endif()
  elseif(WIN32)
    list(APPEND _platform_libs ${MOD_WINDOWS_LIBS})
  elseif(UNIX)
    list(APPEND _platform_libs ${MOD_LINUX_LIBS})
  endif()

  target_link_libraries(${_lib_target}
    PUBLIC
      unicxx_framework
      ${MOD_DEPS}
      ${_platform_libs}
  )
  if(UNICXX_GEN_CPP_SOURCES AND TARGET yyjson::yyjson)
    target_link_libraries(${_lib_target} PRIVATE yyjson::yyjson)
  endif()
  target_compile_features(${_lib_target} PUBLIC cxx_std_20)
  unicxx_apply_cxx_options(${_lib_target})

  set_property(GLOBAL APPEND PROPERTY UNICXX_MODULES "${MOD_NAME}")

  # 4. Optional module unit tests (test/*_test.cpp and test/platform/<os>/*_test.{cpp,mm})
  if(UNICXX_BUILD_TESTS AND TARGET GTest::gtest_main AND EXISTS "${_mod_root}/test")
    file(GLOB _test_srcs CONFIGURE_DEPENDS "${_mod_root}/test/*_test.cpp")
    file(GLOB _test_hdrs CONFIGURE_DEPENDS "${_mod_root}/test/*.h")
    if(EXISTS "${_mod_root}/test/platform")
      unicxx_collect_platform_files("${_mod_root}/test/platform" _plat_test_h _plat_test_s)
      list(APPEND _test_hdrs ${_plat_test_h})
      list(APPEND _test_srcs ${_plat_test_s})
    endif()
    foreach(_tsrc IN LISTS _test_srcs)
      if(_tsrc MATCHES "\\.(mm|m)$")
        set_source_files_properties("${_tsrc}" PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
      endif()
    endforeach()
    if(_test_srcs)
      set(_test_target "unicxx_${MOD_NAME}_test")
      add_executable(${_test_target} ${_test_srcs} ${_test_hdrs})
      set_target_properties(${_test_target} PROPERTIES FOLDER "Tests")
      source_group(TREE "${_mod_root}" FILES ${_test_srcs} ${_test_hdrs})
      target_link_libraries(${_test_target} PRIVATE
        ${_lib_target}
        GTest::gtest_main
      )
      target_compile_features(${_test_target} PRIVATE cxx_std_20)
      if(NOT MSVC)
        target_compile_options(${_test_target} PRIVATE -fno-exceptions)
      endif()
      add_test(NAME ${_test_target} COMMAND ${_test_target})
    endif()
  endif()
endfunction()

function(unicxx_record_generated_files)
  foreach(_f IN LISTS ARGN)
    if(NOT _f STREQUAL "")
      set_property(GLOBAL APPEND PROPERTY UNICXX_RECORDED_GENERATED_FILES "${_f}")
    endif()
  endforeach()
endfunction()

# Compares previously recorded generated files against the current configure pass, deleting only
# files that are no longer generated (and pruning empty parent directories) so unchanged files
# preserve their timestamps for fast incremental builds.
function(unicxx_sync_generated_manifest)
  set(_gen_root "${CMAKE_BINARY_DIR}/generated")
  set(_record_file "${_gen_root}/.unicxx_generated_manifest.txt")

  get_property(_current GLOBAL PROPERTY UNICXX_RECORDED_GENERATED_FILES)
  if(_current)
    list(REMOVE_DUPLICATES _current)
    list(SORT _current)
  else()
    set(_current "")
  endif()

  set(_apple_stale FALSE)
  if(EXISTS "${_record_file}")
    file(STRINGS "${_record_file}" _previous)
    foreach(_old IN LISTS _previous)
      if(_old STREQUAL "")
        continue()
      endif()
      list(FIND _current "${_old}" _idx)
      if(_idx EQUAL -1)
        if(EXISTS "${_old}")
          file(REMOVE "${_old}")
        endif()
        string(FIND "${_old}" "${_gen_root}/apple/" _apple_pos)
        if(NOT _apple_pos EQUAL -1)
          set(_apple_stale TRUE)
        endif()
        get_filename_component(_dir "${_old}" DIRECTORY)
        while(_dir AND NOT _dir STREQUAL "${_gen_root}" AND EXISTS "${_dir}")
          file(GLOB _children "${_dir}/*")
          if(_children)
            break()
          endif()
          file(REMOVE_RECURSE "${_dir}")
          get_filename_component(_parent "${_dir}" DIRECTORY)
          if(_parent STREQUAL "${_dir}")
            break()
          endif()
          set(_dir "${_parent}")
        endwhile()
      endif()
    endforeach()
  endif()

  if(_apple_stale)
    foreach(_fw_dir
      "${CMAKE_BINARY_DIR}/targets/apple/UniCxx.framework"
      "${CMAKE_BINARY_DIR}/targets/apple/Debug/UniCxx.framework"
      "${CMAKE_BINARY_DIR}/targets/apple/Release/UniCxx.framework"
    )
      if(EXISTS "${_fw_dir}")
        file(REMOVE_RECURSE "${_fw_dir}")
      endif()
    endforeach()
  endif()

  if(_current OR EXISTS "${_record_file}")
    file(MAKE_DIRECTORY "${_gen_root}")
    string(JOIN "\n" _content ${_current})
    if(NOT _content STREQUAL "")
      string(APPEND _content "\n")
    endif()
    _unicxx_write_file_if_changed("${_record_file}" "${_content}")
  endif()
endfunction()

# Auto-discover and include modules across multiple root directories.
function(unicxx_discover_modules)
  cmake_parse_arguments(DISC "" "" "DIRS;ENABLED" ${ARGN})

  set(_normalized_dirs "")
  foreach(_raw_dir IN LISTS DISC_DIRS)
    if(NOT _raw_dir STREQUAL "")
      get_filename_component(_abs_dir "${_raw_dir}" ABSOLUTE BASE_DIR "${UNICXX_ROOT_DIR}")
      if(NOT EXISTS "${_abs_dir}")
        message(FATAL_ERROR "UniCxx module directory does not exist: ${_abs_dir}")
      endif()
      list(APPEND _normalized_dirs "${_abs_dir}")
    endif()
  endforeach()
  list(REMOVE_DUPLICATES _normalized_dirs)

  set(_discovered_names "")
  set(_discovered_files "")

  foreach(_root_dir IN LISTS _normalized_dirs)
    file(GLOB _entries RELATIVE "${_root_dir}" "${_root_dir}/*")
    list(SORT _entries)
    foreach(_entry IN LISTS _entries)
      set(_mod_cmake "${_root_dir}/${_entry}/module.cmake")
      if(IS_DIRECTORY "${_root_dir}/${_entry}" AND EXISTS "${_mod_cmake}")
        list(FIND _discovered_names "${_entry}" _dup_idx)
        if(NOT _dup_idx EQUAL -1)
          message(FATAL_ERROR
            "Duplicate UniCxx module '${_entry}' discovered at ${_mod_cmake}")
        endif()
        list(APPEND _discovered_names "${_entry}")
        list(APPEND _discovered_files "${_mod_cmake}")
      endif()
    endforeach()
  endforeach()

  set(_included_names "")
  list(LENGTH _discovered_names _count)
  if(_count GREATER 0)
    math(EXPR _last_idx "${_count} - 1")
    foreach(_idx RANGE 0 ${_last_idx})
      list(GET _discovered_names ${_idx} _mod_name)
      list(GET _discovered_files ${_idx} _mod_file)

      set(_should_enable TRUE)
      if(DISC_ENABLED)
        list(FIND DISC_ENABLED "${_mod_name}" _allow_idx)
        if(_allow_idx EQUAL -1)
          set(_should_enable FALSE)
        endif()
      endif()

      if(_should_enable)
        message(STATUS "UniCxx: enabling module '${_mod_name}' (${_mod_file})")
        include("${_mod_file}")
        list(APPEND _included_names "${_mod_name}")
      endif()
    endforeach()
  endif()

  if(DISC_ENABLED)
    foreach(_req IN LISTS DISC_ENABLED)
      list(FIND _included_names "${_req}" _found_idx)
      if(_found_idx EQUAL -1)
        message(FATAL_ERROR
          "Requested UniCxx module '${_req}' was not found in UNICXX_MODULE_DIRS (${_normalized_dirs})")
      endif()
    endforeach()
  endif()
endfunction()

function(_unicxx_write_file_if_changed PATH CONTENT)
  if(EXISTS "${PATH}")
    file(READ "${PATH}" _existing)
    if(_existing STREQUAL "${CONTENT}")
      return()
    endif()
  endif()
  file(WRITE "${PATH}" "${CONTENT}")
endfunction()

function(unicxx_generate_registry)
  cmake_parse_arguments(REG "" "OUTPUT;TARGET_TYPE" "" ${ARGN})
  if(NOT REG_OUTPUT)
    message(FATAL_ERROR "unicxx_generate_registry requires OUTPUT")
  endif()
  if(NOT REG_TARGET_TYPE)
    set(REG_TARGET_TYPE "HOST")
  endif()

  get_property(_modules GLOBAL PROPERTY UNICXX_MODULES)
  get_property(_idl_modules GLOBAL PROPERTY UNICXX_IDL_MODULES)

  set(_code "// Auto-generated by UniCxxModule.cmake. Do not edit manually.\n")
  if(REG_TARGET_TYPE STREQUAL "ANDROID")
    string(APPEND _code "#include <jni.h>\n\nnamespace unicxx::registry {\n\n")
    foreach(_mod IN LISTS _modules)
      _unicxx_to_pascal_case("${_mod}" _pascal)
      string(APPEND _code "bool Register${_pascal}Cpp();\n")
    endforeach()
    foreach(_mod IN LISTS _idl_modules)
      _unicxx_to_pascal_case("${_mod}" _pascal)
      string(APPEND _code "bool Register${_pascal}Jni(JNIEnv* env);\n")
    endforeach()
    string(APPEND _code "\nbool RegisterAllJniModules(JNIEnv* env) {\n")
    foreach(_mod IN LISTS _modules)
      _unicxx_to_pascal_case("${_mod}" _pascal)
      string(APPEND _code "  if (!Register${_pascal}Cpp()) return false;\n")
    endforeach()
    foreach(_mod IN LISTS _idl_modules)
      _unicxx_to_pascal_case("${_mod}" _pascal)
      string(APPEND _code "  if (!Register${_pascal}Jni(env)) return false;\n")
    endforeach()
    string(APPEND _code "  return true;\n}\n\n}  // namespace unicxx::registry\n")
  elseif(REG_TARGET_TYPE STREQUAL "HARMONY")
    string(APPEND _code "#include <napi/native_api.h>\n\nnamespace unicxx::registry {\n\n")
    foreach(_mod IN LISTS _modules)
      _unicxx_to_pascal_case("${_mod}" _pascal)
      string(APPEND _code "bool Register${_pascal}Cpp();\n")
    endforeach()
    foreach(_mod IN LISTS _idl_modules)
      _unicxx_to_pascal_case("${_mod}" _pascal)
      string(APPEND _code "napi_value Register${_pascal}Napi(napi_env env, napi_value exports);\n")
    endforeach()
    string(APPEND _code "\nnapi_value RegisterAllNapiModules(napi_env env, napi_value exports) {\n")
    foreach(_mod IN LISTS _modules)
      _unicxx_to_pascal_case("${_mod}" _pascal)
      string(APPEND _code "  Register${_pascal}Cpp();\n")
    endforeach()
    foreach(_mod IN LISTS _idl_modules)
      _unicxx_to_pascal_case("${_mod}" _pascal)
      string(APPEND _code "  Register${_pascal}Napi(env, exports);\n")
    endforeach()
    string(APPEND _code "  return exports;\n}\n\n}  // namespace unicxx::registry\n")
  else()
    string(APPEND _code "namespace unicxx::registry {\n\n")
    foreach(_mod IN LISTS _modules)
      _unicxx_to_pascal_case("${_mod}" _pascal)
      string(APPEND _code "bool Register${_pascal}Cpp();\n")
    endforeach()
    string(APPEND _code "\nbool RegisterAllCppModules() {\n")
    foreach(_mod IN LISTS _modules)
      _unicxx_to_pascal_case("${_mod}" _pascal)
      string(APPEND _code "  if (!Register${_pascal}Cpp()) return false;\n")
    endforeach()
    string(APPEND _code "  return true;\n}\n\n}  // namespace unicxx::registry\n")
  endif()

  _unicxx_write_file_if_changed("${REG_OUTPUT}" "${_code}")
endfunction()

function(unicxx_configure_shared_target)
  cmake_parse_arguments(CFG "" "TARGET;EXPORT_MAP" "" ${ARGN})
  if(NOT CFG_TARGET)
    message(FATAL_ERROR "unicxx_configure_shared_target requires TARGET")
  endif()

  target_compile_features(${CFG_TARGET} PRIVATE cxx_std_20)
  unicxx_apply_cxx_options(${CFG_TARGET})

  if(ANDROID OR OHOS)
    target_link_options(${CFG_TARGET} PRIVATE
      -Wl,--gc-sections
      -Wl,--exclude-libs,ALL
      $<$<NOT:$<CONFIG:Debug>>:-flto=thin>
    )
    if(ANDROID)
      target_link_options(${CFG_TARGET} PRIVATE
        -Wl,--icf=safe
        -Wl,-z,max-page-size=16384
      )
    else()
      target_link_options(${CFG_TARGET} PRIVATE
        -Wl,--icf=all
      )
    endif()
    if(CFG_EXPORT_MAP)
      target_link_options(${CFG_TARGET} PRIVATE
        "-Wl,--version-script=${CFG_EXPORT_MAP}"
      )
    endif()
  endif()
endfunction()
