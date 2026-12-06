# tests/CMakeLists.txt: unit, header, consumer, unityhost and spec tests
#
# Only with SWASHM_TESTS, so never under FetchContent (TE §6.1):
#   unit             unit.cpp: the unity build with SWASHM_TEST, then the
#                    unit_*.inc fragments
#   header-c99, header-c11, header-cxx11, header-cxx20
#                    swashm.h and swashm_test.h alone, -Wall -Wextra
#                    -Wconversion -pedantic -Werror, compiled at test time
#   cconsumer        a project(LANGUAGES C) that fetches swashm, built by
#                    ctest --build-and-test for the same target; its
#                    binary may not need a C++ runtime
#   unityhost        ssg's base.cpp, then SWASHM_HOSTBASE and swashm.cpp,
#                    in one TU with ssg's flags and -Werror (§1.3)
#   unityhost-alone  swashm.cpp alone with -Wall -Wextra -Werror
#   spec2/..., spec3/..., wast/...
#                    one test per .wast, converted at build time by
#                    wast2json.cmake (TE §6.3); exit 77 is Skipped
#   <suite>-<mode>/...
#                    the same JSON through a runner mode, one suite per
#                    entry of SWASHM_SPEC_MODES (§9.2), none by default
#
# The runner is built twice: swashm-spectest on the library, and
# swashm-spectest-test on swashm-testlib, the library with SWASHM_TEST,
# whose test hooks (swashm_test.h) the plain mode needs.
#
# Cache variables: SWASHM_WAST2JSON, SWASHM_SPEC2_DIR, SWASHM_SPEC3_DIR,
# SWASHM_SPEC_EXCLUDE (TE §6.2); SWASHM_SPEC2_JSON_DIR and
# SWASHM_SPEC3_JSON_DIR, pre-converted trees for hosts without wabt,
# which replace conversion for their suite (TE §6.5); SWASHM_SPEC_MODES.
#
# This is free and unencumbered software released into the public domain.

enable_language(C)


# Unit tests

add_executable(swashm-unit unit.cpp)
swashm_flags(swashm-unit)
add_test(NAME unit COMMAND swashm-unit)


# The headers alone, as C99, C11, C++11 and C++20

set(headercheck -Wall -Wextra -Wconversion -pedantic -Werror -fsyntax-only
    ${CMAKE_CURRENT_SOURCE_DIR}/header.c)
add_test(NAME header-c99   COMMAND ${CMAKE_C_COMPILER} -std=c99 ${headercheck})
add_test(NAME header-c11   COMMAND ${CMAKE_C_COMPILER} -std=c11 ${headercheck})
add_test(NAME header-cxx11
  COMMAND ${CMAKE_CXX_COMPILER} -x c++ -std=c++11 ${headercheck})
add_test(NAME header-cxx20
  COMMAND ${CMAKE_CXX_COMPILER} -x c++ -std=c++20 ${headercheck})
set_tests_properties(header-c99 header-c11 header-cxx11 header-cxx20
                     PROPERTIES LABELS build)


# A C-only consumer through FetchContent (§1.6). The inner build targets
# what this one does: a cross build passes on its toolchain file, or else
# its system name and processor, and any flags and emulator. A native
# build passes no system name, which would make CMake cross-compile.

set(cconsumer_options
  "-DSWASHM_SOURCE_DIR=${PROJECT_SOURCE_DIR}"
  "-DCMAKE_C_COMPILER=${CMAKE_C_COMPILER}"
  "-DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}"
  "-DCMAKE_BUILD_TYPE=$<CONFIG>")
if(CMAKE_TOOLCHAIN_FILE)
  list(APPEND cconsumer_options
    "-DCMAKE_TOOLCHAIN_FILE=${CMAKE_TOOLCHAIN_FILE}")
elseif(CMAKE_CROSSCOMPILING)
  list(APPEND cconsumer_options
    "-DCMAKE_SYSTEM_NAME=${CMAKE_SYSTEM_NAME}"
    "-DCMAKE_SYSTEM_PROCESSOR=${CMAKE_SYSTEM_PROCESSOR}")
endif()
foreach(v CMAKE_C_FLAGS CMAKE_CXX_FLAGS CMAKE_EXE_LINKER_FLAGS
          CMAKE_CROSSCOMPILING_EMULATOR)
  if(NOT "${${v}}" STREQUAL "")
    string(REPLACE ";" "$<SEMICOLON>" value "${${v}}")
    list(APPEND cconsumer_options "-D${v}=${value}")
  endif()
endforeach()
add_test(NAME cconsumer
  COMMAND ${CMAKE_CTEST_COMMAND}
    --build-and-test ${CMAKE_CURRENT_SOURCE_DIR}/cconsumer
                     ${CMAKE_CURRENT_BINARY_DIR}/cconsumer
    --build-generator ${CMAKE_GENERATOR}
    --build-makeprogram ${CMAKE_MAKE_PROGRAM}
    --build-options ${cconsumer_options}
    --test-command ${CMAKE_CTEST_COMMAND} --output-on-failure)
set_tests_properties(cconsumer PROPERTIES LABELS build TIMEOUT 600)


# Inclusion into a house-style unity build (§1.3). The host links without
# the C++ runtime where the toolchain can say so.

set(ssgflags -fno-exceptions -fno-rtti -fno-threadsafe-statics
    -fno-asynchronous-unwind-tables -Wall -Wextra -Wconversion
    -Wno-sign-conversion -Wno-unused-parameter -Wno-unused-function)
include(CheckLinkerFlag)
check_linker_flag(CXX -nostdlib++ SWASHM_HAVE_NOSTDLIBXX)
add_executable(swashm-unityhost unityhost/host.cpp)
target_compile_options(swashm-unityhost PRIVATE
  ${ssgflags} ${SWASHM_BASEFLAGS} -Werror)
add_executable(swashm-unityalone unityhost/alone.cpp)
target_compile_options(swashm-unityalone PRIVATE
  -Wall -Wextra ${SWASHM_BASEFLAGS} -Werror)
foreach(t swashm-unityhost swashm-unityalone)
  set_target_properties(${t} PROPERTIES
    CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
  if(SWASHM_HAVE_NOSTDLIBXX)
    target_link_options(${t} PRIVATE -nostdlib++)
  endif()
endforeach()
add_test(NAME unityhost COMMAND swashm-unityhost)
add_test(NAME unityhost-alone COMMAND swashm-unityalone)
set_tests_properties(unityhost unityhost-alone PROPERTIES LABELS build)


# Spec suites (TE §6.3, §9.2)

add_library(swashm-testlib OBJECT ${PROJECT_SOURCE_DIR}/src/swashm.cpp)
target_compile_definitions(swashm-testlib PUBLIC SWASHM_TEST)
target_include_directories(swashm-testlib PUBLIC ${PROJECT_SOURCE_DIR})
swashm_flags(swashm-testlib)

add_executable(swashm-spectest spectest.cpp)
target_link_libraries(swashm-spectest PRIVATE swashm::swashm)
swashm_flags(swashm-spectest)
add_executable(swashm-spectest-test spectest.cpp)
target_link_libraries(swashm-spectest-test PRIVATE swashm-testlib)
swashm_flags(swashm-spectest-test)

find_program(SWASHM_WAST2JSON NAMES wast2json DOC "wabt's wast2json")
set(SWASHM_SPEC2_DIR "${PROJECT_SOURCE_DIR}/ref/spec-2.0/test/core"
    CACHE PATH "Wasm 2.0 .wast tree (empty: no 2.0 spec tests)")
set(SWASHM_SPEC3_DIR ""
    CACHE PATH "Wasm 3.0 .wast tree (empty: no 3.0 spec tests)")
set(SWASHM_SPEC_EXCLUDE "^gc/"
    CACHE STRING "Regex of .wast paths, relative to the tree, to leave out")
set(SWASHM_SPEC2_JSON_DIR ""
    CACHE PATH "Pre-converted 2.0 JSON tree, used instead of SWASHM_SPEC2_DIR")
set(SWASHM_SPEC3_JSON_DIR ""
    CACHE PATH "Pre-converted 3.0 JSON tree, used instead of SWASHM_SPEC3_DIR")
set(SWASHM_SPEC_MODES ""
    CACHE STRING "Runner modes, a suite each: plain chunkN reenter alloc canon")

# Flags for one feature level, from what this wast2json offers: a feature
# that is on by default has only --disable-X, one that is off only
# --enable-X, and the defaults move between wabt releases. Never use
# --enable-all: it turns on compact imports (wabt issue #2845).
function(swashm_wast2json_flags level out)
  execute_process(COMMAND "${SWASHM_WAST2JSON}" --help
                  OUTPUT_VARIABLE help ERROR_QUIET)
  set(on  mutable-globals saturating-float-to-int sign-extension simd
          multi-value bulk-memory reference-types)
  set(off threads code-metadata gc custom-page-sizes compact-imports
          wide-arithmetic)
  set(v3  exceptions tail-call annotations memory64 multi-memory
          extended-const relaxed-simd function-references)
  if(level STREQUAL "3.0")
    list(APPEND on ${v3})
  else()
    list(APPEND off ${v3})
  endif()
  set(flags "")
  foreach(f IN LISTS on)
    if(help MATCHES "--enable-${f}[ \n]")
      list(APPEND flags "--enable-${f}")
    endif()
  endforeach()
  foreach(f IN LISTS off)
    if(help MATCHES "--disable-${f}[ \n]")
      list(APPEND flags "--disable-${f}")
    endif()
  endforeach()
  set(${out} "${flags}" PARENT_SCOPE)
endfunction()

# One converted file's tests: the suite's own, then one per mode. The
# plain mode runs the build with the test hooks.
function(swashm_add_spec_test suite stem level json)
  add_test(NAME "${suite}/${stem}"
           COMMAND swashm-spectest --level "${level}" "${json}")
  set_tests_properties("${suite}/${stem}" PROPERTIES
    LABELS "spec;${suite}" SKIP_RETURN_CODE 77 TIMEOUT 300)
  foreach(mode IN LISTS SWASHM_SPEC_MODES)
    set(runner swashm-spectest)
    if(mode MATCHES "^chunk([0-9]+)$")
      set(args --chunk ${CMAKE_MATCH_1})
    elseif(mode STREQUAL "plain")
      set(args --plain)
      set(runner swashm-spectest-test)
    elseif(mode MATCHES "^(reenter|alloc|canon)$")
      set(args --${mode})
    else()
      message(FATAL_ERROR "swashm: unknown SWASHM_SPEC_MODES entry: ${mode}")
    endif()
    add_test(NAME "${suite}-${mode}/${stem}"
             COMMAND ${runner} --level "${level}" ${args} "${json}")
    set_tests_properties("${suite}-${mode}/${stem}" PROPERTIES
      LABELS "spec;${suite}-${mode}" SKIP_RETURN_CODE 77 TIMEOUT 300)
  endforeach()
endfunction()

function(swashm_add_spec_suite name dir level)
  if(dir STREQUAL "")
    return()
  elseif(NOT IS_DIRECTORY "${dir}")
    message(STATUS "swashm: ${name}: ${dir} not found, skipping")
    return()
  endif()
  swashm_wast2json_flags("${level}" flags)
  message(STATUS "swashm: ${name}: wast2json ${flags}")
  file(GLOB_RECURSE wasts CONFIGURE_DEPENDS RELATIVE "${dir}" "${dir}/*.wast")
  list(SORT wasts)
  set(jsons "")
  foreach(rel IN LISTS wasts)
    if(NOT SWASHM_SPEC_EXCLUDE STREQUAL "" AND
       rel MATCHES "${SWASHM_SPEC_EXCLUDE}")
      continue()
    endif()
    string(REGEX REPLACE "\\.wast$" "" stem "${rel}")
    # Mirror the tree: wast2json names modules after the JSON file, and
    # 3.0 has both memory_grow.wast and multi-memory/memory_grow.wast.
    set(json "${CMAKE_CURRENT_BINARY_DIR}/${name}/${stem}.json")
    add_custom_command(
      OUTPUT "${json}"
      COMMAND "${CMAKE_COMMAND}" "-DWAST2JSON=${SWASHM_WAST2JSON}"
              "-DFLAGS=${flags}" "-DSRC=${dir}/${rel}" "-DOUT=${json}"
              -P "${CMAKE_CURRENT_SOURCE_DIR}/wast2json.cmake"
      DEPENDS "${dir}/${rel}" "${CMAKE_CURRENT_SOURCE_DIR}/wast2json.cmake"
              "${SWASHM_WAST2JSON}"
      COMMENT "wast2json ${name}/${rel}"
      VERBATIM)
    list(APPEND jsons "${json}")
    swashm_add_spec_test(${name} "${stem}" "${level}" "${json}")
  endforeach()
  add_custom_target(swashm-${name}-json ALL DEPENDS ${jsons})
endfunction()

# A tree converted elsewhere: each .json is one .wast's commands, and its
# modules' paths are relative to it, so the tree may move (TE §6.5).
function(swashm_add_json_suite name dir level)
  if(NOT IS_DIRECTORY "${dir}")
    message(STATUS "swashm: ${name}: ${dir} not found, skipping")
    return()
  endif()
  file(GLOB_RECURSE jsons CONFIGURE_DEPENDS RELATIVE "${dir}" "${dir}/*.json")
  list(SORT jsons)
  foreach(rel IN LISTS jsons)
    if(NOT SWASHM_SPEC_EXCLUDE STREQUAL "" AND
       rel MATCHES "${SWASHM_SPEC_EXCLUDE}")
      continue()
    endif()
    string(REGEX REPLACE "\\.json$" "" stem "${rel}")
    swashm_add_spec_test(${name} "${stem}" "${level}" "${dir}/${rel}")
  endforeach()
endfunction()

if(NOT SWASHM_SPEC2_JSON_DIR STREQUAL "")
  swashm_add_json_suite(spec2 "${SWASHM_SPEC2_JSON_DIR}" 2.0)
endif()
if(NOT SWASHM_SPEC3_JSON_DIR STREQUAL "")
  swashm_add_json_suite(spec3 "${SWASHM_SPEC3_JSON_DIR}" 3.0)
endif()
if(NOT SWASHM_WAST2JSON)
  message(STATUS "swashm: wast2json not found, spec conversion disabled")
else()
  if(SWASHM_SPEC2_JSON_DIR STREQUAL "")
    swashm_add_spec_suite(spec2 "${SWASHM_SPEC2_DIR}" 2.0)
  endif()
  if(SWASHM_SPEC3_JSON_DIR STREQUAL "")
    swashm_add_spec_suite(spec3 "${SWASHM_SPEC3_DIR}" 3.0)
  endif()
  if(IS_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/wast")    # swashm's own scripts
    swashm_add_spec_suite(wast "${CMAKE_CURRENT_SOURCE_DIR}/wast" 2.0)
  endif()
endif()
