# wasi/CMakeLists.txt: swashm-wasi, a WASI preview 1 host (SWASHM_WASI)
#
# Added when SWASHM_WASI is on, which it isn't by default: the library
# is the point, and the host a program built on it. Its tests are
# CTests whenever SWASHM_TESTS is on too:
#   wasi-unit             main_test.cpp: the core on an in-memory
#                         platform that checks the core's use of it
#                         (label wasi)
#   wasi-stdio            stdio_test.cpp: the standard streams, whose
#                         other ends it holds, not on Windows (label
#                         wasi)
#   wasi-posix            posix_test.cpp: calls of the POSIX layer itself,
#                         not on Windows (label wasi)
#   wasi-win32            win32_test.cpp: the same for the Windows layer,
#                         on Windows (label wasi)
#   wasi-win32-share      its renames again, on this computer's share of
#                         the drive, \\localhost\C$. That takes an
#                         administrator's rights, and without them it's
#                         skipped (label wasi)
#   wasi-test/NAME        each tests/NAME.json, this repository's own
#                         end-to-end tests, run by spec.cmake (label wasi)
#   wasi-wasmtime/NAME    the same under wasmtime, when it is found and
#                         not on Windows, where it differs from itself
#                         elsewhere, for the same results. Those that it
#                         can't give, as with -r, pass without a run
#                         (label wasi-wasmtime)
#   wasi-dap/NAME         each tests/dap/NAME.dap, a DAP session played
#                         to swashm-wasi --dap in a real process by
#                         dap.cmake (label wasi)
#   wasi-suite/LANG/NAME  each wasm32-wasip1 program of a checkout of
#                         WebAssembly/wasi-testsuite (prod/testsuite-
#                         base) named by SWASHM_WASI_TESTSUITE, run by
#                         spec.cmake as its JSON spec says (label
#                         wasi-suite)
#   fuzz-regress/fuzz_wasi, fuzz-regress/fuzz_dap
#                         the findings of the fuzz targets below, in
#                         fuzz/regress, replayed (labels fuzz-regress and
#                         wasi)
# With SWASHM_FUZZ too, the fuzz targets fuzz_wasi (fuzz_wasi.cpp, random
# calls on that platform) and fuzz_dap (fuzz_dap.cpp, random --dap
# sessions on it), built as fuzz/CMakeLists.txt's targets are.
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
else()                              # --dap's input thread
  find_package(Threads REQUIRED)
  target_link_libraries(swashm-wasi PRIVATE Threads::Threads)
endif()

if(SWASHM_TESTS)
  add_executable(wasi-unit main_test.cpp)
  swashm_flags(wasi-unit)
  target_link_libraries(wasi-unit PRIVATE swashm::swashm)
  add_test(NAME wasi-unit COMMAND wasi-unit)
  set_tests_properties(wasi-unit PROPERTIES LABELS wasi)

  if(NOT WIN32)
    add_executable(wasi-stdio stdio_test.cpp)
    swashm_flags(wasi-stdio)
    add_test(NAME wasi-stdio
      COMMAND wasi-stdio $<TARGET_FILE:swashm-wasi>
              ${CMAKE_CURRENT_SOURCE_DIR}/tests/stdio.wasm
              ${CMAKE_CURRENT_BINARY_DIR}/stdio)
    add_executable(wasi-posix posix_test.cpp)
    swashm_flags(wasi-posix)
    target_link_libraries(wasi-posix PRIVATE swashm::swashm Threads::Threads)
    add_test(NAME wasi-posix COMMAND wasi-posix)
    set_tests_properties(wasi-stdio wasi-posix PROPERTIES LABELS wasi)
  else()
    add_executable(wasi-win32 win32_test.cpp)
    swashm_flags(wasi-win32)
    target_link_libraries(wasi-win32 PRIVATE swashm::swashm
                          kernel32 ntdll bcrypt)
    add_test(NAME wasi-win32 COMMAND wasi-win32)
    string(REGEX REPLACE "^([A-Za-z]):" "//localhost/\\1$" share
           ${CMAKE_CURRENT_BINARY_DIR})
    add_test(NAME wasi-win32-share COMMAND wasi-win32 ${share})
    set_tests_properties(wasi-win32 wasi-win32-share PROPERTIES LABELS wasi)
    set_tests_properties(wasi-win32-share PROPERTIES SKIP_RETURN_CODE 77)
  endif()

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

  file(GLOB scripts ${CMAKE_CURRENT_SOURCE_DIR}/tests/dap/*.dap)
  foreach(script IN LISTS scripts)
    get_filename_component(name ${script} NAME_WLE)
    add_test(NAME wasi-dap/${name}
      COMMAND ${CMAKE_COMMAND} -DWASI=$<TARGET_FILE:swashm-wasi>
              -DSCRIPT=${script}
              -DWORK=${CMAKE_CURRENT_BINARY_DIR}/dap/${name}
              -P ${CMAKE_CURRENT_SOURCE_DIR}/dap.cmake)
    set_tests_properties(wasi-dap/${name} PROPERTIES LABELS wasi)
  endforeach()

  # The fuzz targets' findings, replayed in every build, as
  # tests/CMakeLists.txt does for the others: here without SWASHM_FUZZ
  if(NOT SWASHM_FUZZ)
    foreach(t wasi dap)
      add_executable(swashm-replay-${t}
        fuzz_${t}.cpp ${PROJECT_SOURCE_DIR}/fuzz/main_fuzz.cpp)
      swashm_flags(swashm-replay-${t})
      target_link_libraries(swashm-replay-${t} PRIVATE swashm::swashm)
      add_test(NAME fuzz-regress/fuzz_${t}
        COMMAND swashm-replay-${t}
                ${PROJECT_SOURCE_DIR}/fuzz/regress/fuzz_${t})
      set_tests_properties(fuzz-regress/fuzz_${t} PROPERTIES
                           LABELS "fuzz-regress;wasi")
    endforeach()
  endif()
endif()
if(SWASHM_FUZZ)
  foreach(target fuzz_wasi fuzz_dap)
    swashm_add_fuzzer(${target} ${target}.cpp)
    # Its findings, replayed as fuzz/CMakeLists.txt does for the others
    set(regress ${PROJECT_SOURCE_DIR}/fuzz/regress/${target})
    if(SWASHM_HAVE_LIBFUZZER)
      add_test(NAME fuzz-regress/${target}
               COMMAND ${target} -runs=0 ${regress})
    else()
      add_test(NAME fuzz-regress/${target} COMMAND ${target} ${regress})
    endif()
    set_tests_properties(fuzz-regress/${target} PROPERTIES
                         LABELS "fuzz-regress;wasi")
  endforeach()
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
