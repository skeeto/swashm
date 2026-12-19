# wasi/CMakeLists.txt: swashm-wasi, a WASI preview 1 host (SWASHM_WASI)
#
# Added when SWASHM_WASI is on, which it isn't by default: the library
# is the point, and the host a program built on it. Its tests are
# CTests whenever SWASHM_TESTS is on too:
#   wasi-unit             main_test.cpp: the core on an in-memory
#                         platform that checks the core's use of it
#                         (label wasi)
#   wasi-test/NAME        each tests/NAME.json, this repository's own
#                         end-to-end tests, run by spec.cmake (label wasi)
#   wasi-wasmtime/NAME    the same under wasmtime, when it is found and
#                         not on Windows, where it differs from itself
#                         elsewhere, for the same results (label
#                         wasi-wasmtime)
#   wasi-suite/LANG/NAME  each wasm32-wasip1 program of a checkout of
#                         WebAssembly/wasi-testsuite (prod/testsuite-
#                         base) named by SWASHM_WASI_TESTSUITE, run by
#                         spec.cmake as its JSON spec says (label
#                         wasi-suite)
# With SWASHM_FUZZ too, the fuzz target fuzz_wasi: fuzz_wasi.cpp, random
# calls on that platform, built as fuzz/CMakeLists.txt's targets are.
#
# This is free and unencumbered software released into the public domain.
if(WIN32)
  add_executable(swashm-wasi main_win32.cpp)
else()
  add_executable(swashm-wasi main_posix.cpp)
endif()
swashm_flags(swashm-wasi)
target_link_libraries(swashm-wasi PRIVATE swashm::swashm)
if(WIN32)                           # no CRT, as tests/main_win32.cpp
  include(CheckLinkerFlag)
  check_linker_flag(CXX -nostdlib++ SWASHM_WASI_NOSTDLIBXX)
  target_link_options(swashm-wasi PRIVATE -nostartfiles -static-libgcc)
  if(SWASHM_WASI_NOSTDLIBXX)
    target_link_options(swashm-wasi PRIVATE -nostdlib++)
  endif()
  target_link_libraries(swashm-wasi PRIVATE kernel32 ntdll bcrypt)
endif()

if(SWASHM_TESTS)
  add_executable(wasi-unit main_test.cpp)
  swashm_flags(wasi-unit)
  target_link_libraries(wasi-unit PRIVATE swashm::swashm)
  add_test(NAME wasi-unit COMMAND wasi-unit)
  set_tests_properties(wasi-unit PROPERTIES LABELS wasi)

  file(GLOB specs ${CMAKE_CURRENT_SOURCE_DIR}/tests/*.json)
  if(NOT WIN32)
    find_program(SWASHM_WASMTIME wasmtime)
  endif()
  foreach(spec IN LISTS specs)
    get_filename_component(name ${spec} NAME_WLE)
    add_test(NAME wasi-test/${name}
      COMMAND ${CMAKE_COMMAND} -DWASI=$<TARGET_FILE:swashm-wasi>
              -DSPEC=${spec} -DWORK=${CMAKE_CURRENT_BINARY_DIR}/test/${name}
              -P ${CMAKE_CURRENT_SOURCE_DIR}/spec.cmake)
    set_tests_properties(wasi-test/${name} PROPERTIES LABELS wasi)
    if(SWASHM_WASMTIME)
      add_test(NAME wasi-wasmtime/${name}
        COMMAND ${CMAKE_COMMAND} -DWASI=${SWASHM_WASMTIME} -DRUNNER=wasmtime
                -DSPEC=${spec}
                -DWORK=${CMAKE_CURRENT_BINARY_DIR}/wasmtime/${name}
                -P ${CMAKE_CURRENT_SOURCE_DIR}/spec.cmake)
      set_tests_properties(wasi-wasmtime/${name} PROPERTIES
                           LABELS wasi-wasmtime)
    endif()
  endforeach()
endif()
if(SWASHM_FUZZ)
  swashm_add_fuzzer(fuzz_wasi fuzz_wasi.cpp)
  # Its findings, replayed as fuzz/CMakeLists.txt does for the others
  set(regress ${PROJECT_SOURCE_DIR}/fuzz/regress/fuzz_wasi)
  if(SWASHM_HAVE_LIBFUZZER)
    add_test(NAME fuzz-regress/fuzz_wasi COMMAND fuzz_wasi -runs=0 ${regress})
  else()
    add_test(NAME fuzz-regress/fuzz_wasi COMMAND fuzz_wasi ${regress})
  endif()
  set_tests_properties(fuzz-regress/fuzz_wasi PROPERTIES
                       LABELS "fuzz-regress;wasi")
endif()

set(SWASHM_WASI_TESTSUITE "" CACHE PATH
    "A wasi-testsuite checkout, for the wasi-suite tests")
if(SWASHM_TESTS AND SWASHM_WASI_TESTSUITE)
  set(suite ${SWASHM_WASI_TESTSUITE}/tests)
  file(GLOB programs RELATIVE ${suite}
       ${suite}/*/testsuite/wasm32-wasip1/*.wasm)
  if(NOT programs)
    message(FATAL_ERROR
      "SWASHM_WASI_TESTSUITE: no wasm32-wasip1 programs in ${suite}")
  endif()
  foreach(p IN LISTS programs)
    string(REGEX MATCH "^([^/]+)/testsuite/wasm32-wasip1/(.+)[.]wasm$" _ ${p})
    set(name wasi-suite/${CMAKE_MATCH_1}/${CMAKE_MATCH_2})
    add_test(NAME ${name}
      COMMAND ${CMAKE_COMMAND} -DWASI=$<TARGET_FILE:swashm-wasi>
              -DWASM=${suite}/${p}
              -DWORK=${CMAKE_CURRENT_BINARY_DIR}/${name}
              -P ${CMAKE_CURRENT_SOURCE_DIR}/spec.cmake)
    set_tests_properties(${name} PROPERTIES LABELS wasi-suite)
  endforeach()
endif()
