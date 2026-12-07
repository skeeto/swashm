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
#   cross-syntax/<target>
#                    clang only: swashm.cpp for armv7a and mips with
#                    -Werror -fsyntax-only (no ignored pragma warns)
#   cross-neonf32    clang only: swashm.cpp for armv7a (NEON) at -O2 and
#                    -O3 has no f32 NEON instruction (neonf32.cmake)
#   spec2/..., spec3/..., wast/...
#                    one test per .wast, converted at build time by
#                    wast2json.cmake (TE §6.3); exit 77 is Skipped;
#                    wast/ is tests/wast/, swashm's own scripts, run
#                    with --strict-text --strict-swaps, plus the
#                    arguments of a script's ";; runner: ARGS" lines
#   <suite>-<mode>/...
#                    the same JSON through a runner mode, one suite per
#                    entry of SWASHM_SPEC_MODES (§9.2): spec2-plain and
#                    wast-plain by default
#   spec2-count, spec2-total
#                    spec2's 90 files outside simd/ in one run: under
#                    --load, the runnable commands must be the M2 gate's
#                    27,416 (TE Appendix A's "run"); then, executed,
#                    every one of them must pass (the M2 gate itself);
#                    an --expect miss fails even when every file skips
#   runner/selftest, runner/selftest-test
#                    swashm-spectest --self-test, both builds
#   runner/expect-unrunnable
#                    an --expect miss on a run whose files were all
#                    unrunnable exits 1, not 77 (Skipped)
#   runner/specfiles specfiles.cmake's file and runner-line helpers
#   runner/census-overbound, runner/census-overbound-report
#                    the census fails and reports an overbound load
#   fuzz-regress/<target>
#                    fuzz/regress/<target>/, the findings, replayed
#                    through the target's oracles (§9.5), when the
#                    directory exists at configure time; with SWASHM_FUZZ
#                    fuzz/CMakeLists.txt registers them instead
#   smith-census, smith-census-diff
#                    every SIMD opcode in smith's modules at least 8
#                    times in 1500, plain and with config.diff
#   fuzz-seeds/<target>
#                    the converted spec2 tree, every module and script,
#                    replayed the same way
#
# The runner, spectest.cpp through main_posix.cpp or the CRT-free
# main_win32.cpp, is built twice: swashm-spectest on the library, and
# swashm-spectest-test on swashm-testlib, the library with SWASHM_TEST,
# whose test hooks (swashm_test.h) --plain and --census need. The fuzz
# targets are built likewise as swashm-replay-load and -json, with
# fuzz/main_fuzz.cpp's replayer, which take files and directories.
#
# Cache variables: SWASHM_WAST2JSON, SWASHM_SPEC2_DIR, SWASHM_SPEC3_DIR,
# SWASHM_SPEC_EXCLUDE (TE §6.2); SWASHM_SPEC2_JSON_DIR and
# SWASHM_SPEC3_JSON_DIR, pre-converted trees for hosts without wabt,
# which replace conversion for their suite (TE §6.5), and likewise
# SWASHM_WAST_JSON_DIR for tests/wast (a copy of a build's tests/wast/
# JSON; the scripts' runner lines are read from tests/wast); a file or
# directory whose name starts with a dot is never a test; SWASHM_SPEC_MODES;
# SWASHM_SPEC_ARGS, arguments for every spec test's runner: empty since
# M2, "--load" for M1's decode-and-validate runs.
#
# This is free and unencumbered software released into the public domain.

enable_language(C)


# Unit tests

add_executable(swashm-unit unit.cpp)
swashm_flags(swashm-unit)
add_test(NAME unit COMMAND swashm-unit)

# The public API from C (embed's tests/api.c), on the library itself,
# as strict C99 (§9.3). api-c99 checks the same flags on their own, so
# the rule holds whatever the target's properties become.
set(apiflags -Wall -Wextra -pedantic -Werror)
add_executable(swashm-api api.c)
set_target_properties(swashm-api PROPERTIES
  C_STANDARD 99 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
target_compile_options(swashm-api PRIVATE ${apiflags})
target_link_libraries(swashm-api PRIVATE swashm::swashm)
add_test(NAME api COMMAND swashm-api)
add_test(NAME api-c99
  COMMAND ${CMAKE_C_COMPILER} -std=c99 ${apiflags} -fsyntax-only
          -I${PROJECT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/api.c)
set_tests_properties(api-c99 PROPERTIES LABELS build)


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

# clang warns of pragmas it ignores per target, such as float_control on
# ARM32 and MIPS: swashm.cpp must compile warning-free for those targets
# too, so -Werror builds there work. A clang without the target skips.
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  foreach(target armv7a-linux-gnueabihf mips-linux-gnu)
    add_test(NAME cross-syntax/${target}
      COMMAND ${CMAKE_CXX_COMPILER} --target=${target} -std=c++20
              -fno-exceptions -fno-rtti -fno-threadsafe-statics
              -fno-stack-protector -ffp-contract=off -fno-math-errno
              -Wall -Wextra -Wconversion -Wno-sign-conversion -Wvla -Werror
              -fsyntax-only ${PROJECT_SOURCE_DIR}/src/swashm.cpp)
    set_tests_properties(cross-syntax/${target} PROPERTIES LABELS build
      SKIP_REGULAR_EXPRESSION "unable to create target|No available targets")
  endforeach()
  add_test(NAME cross-neonf32
    COMMAND ${CMAKE_COMMAND} -DCXX=${CMAKE_CXX_COMPILER}
            -DSRC=${PROJECT_SOURCE_DIR}/src/swashm.cpp
            -DOUT=${CMAKE_CURRENT_BINARY_DIR}/neonf32
            -P ${CMAKE_CURRENT_SOURCE_DIR}/neonf32.cmake)
  set_tests_properties(cross-neonf32 PROPERTIES LABELS build
    SKIP_REGULAR_EXPRESSION "unable to create target|No available targets")
endif()


# Spec suites (TE §6.3, §9.2)

add_library(swashm-testlib OBJECT ${PROJECT_SOURCE_DIR}/src/swashm.cpp)
target_compile_definitions(swashm-testlib PUBLIC SWASHM_TEST)
target_include_directories(swashm-testlib PUBLIC ${PROJECT_SOURCE_DIR})
swashm_flags(swashm-testlib)

if(WIN32)
  set(spectest_main main_win32.cpp)
else()
  set(spectest_main main_posix.cpp)
endif()
add_executable(swashm-spectest ${spectest_main})
target_link_libraries(swashm-spectest PRIVATE swashm::swashm)
add_executable(swashm-spectest-test ${spectest_main})
target_link_libraries(swashm-spectest-test PRIVATE swashm-testlib)
foreach(t swashm-spectest swashm-spectest-test)
  swashm_flags(${t})
  if(WIN32)                         # no CRT: kernel32.dll is the only import
    target_link_options(${t} PRIVATE -nostartfiles -static-libgcc)
    target_link_libraries(${t} PRIVATE kernel32)
  endif()
  if(SWASHM_HAVE_NOSTDLIBXX)
    target_link_options(${t} PRIVATE -nostdlib++)
  endif()
endforeach()
add_test(NAME runner/selftest COMMAND swashm-spectest --self-test)
add_test(NAME runner/selftest-test COMMAND swashm-spectest-test --self-test)
set_tests_properties(runner/selftest runner/selftest-test PROPERTIES
  LABELS runner)

include(${CMAKE_CURRENT_SOURCE_DIR}/specfiles.cmake)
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
set(SWASHM_WAST_JSON_DIR ""
    CACHE PATH "Pre-converted tests/wast JSON tree, used instead of converting")
set(SWASHM_SPEC_MODES "plain"
    CACHE STRING
    "Runner modes, a suite each: plain chunkN reenter alloc canon census")
set(SWASHM_SPEC_ARGS ""
    CACHE STRING "Arguments for every spec test's runner (M1: --load)")
separate_arguments(swashm_specargs UNIX_COMMAND "${SWASHM_SPEC_ARGS}")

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

# One converted file's tests: the suite's own, then one per mode, each
# with SWASHM_SPEC_ARGS. The plain and census modes run the build with
# the test hooks. swashm's own scripts, the wast suite, are its
# regression tests, so a swap or a message mismatch there fails. Extra
# arguments go to the runner after SWASHM_SPEC_ARGS.
function(swashm_add_spec_test suite stem level json)
  set(specargs ${swashm_specargs})
  if(suite STREQUAL "wast")
    list(APPEND specargs --strict-text --strict-swaps)
  endif()
  list(APPEND specargs ${ARGN})
  add_test(NAME "${suite}/${stem}"
           COMMAND swashm-spectest --level "${level}" ${specargs}
                   "${json}")
  set_tests_properties("${suite}/${stem}" PROPERTIES
    LABELS "spec;${suite}" SKIP_RETURN_CODE 77 TIMEOUT 300)
  foreach(mode IN LISTS SWASHM_SPEC_MODES)
    set(runner swashm-spectest)
    if(mode MATCHES "^chunk([0-9]+)$")
      set(args --chunk ${CMAKE_MATCH_1})
    elseif(mode MATCHES "^(plain|census)$")
      set(args --${mode})
      set(runner swashm-spectest-test)
    elseif(mode MATCHES "^(reenter|alloc|canon)$")
      set(args --${mode})
    else()
      message(FATAL_ERROR "swashm: unknown SWASHM_SPEC_MODES entry: ${mode}")
    endif()
    add_test(NAME "${suite}-${mode}/${stem}"
             COMMAND ${runner} --level "${level}" ${specargs} ${args}
                     "${json}")
    set_tests_properties("${suite}-${mode}/${stem}" PROPERTIES
      LABELS "spec;${suite}-${mode}" SKIP_RETURN_CODE 77 TIMEOUT 300)
  endforeach()
endfunction()

# The M2 gate's count (§12.2): spec2's 90 files outside simd/, 27,416
# commands, in one runner process. spec2-count checks under --load that
# the converted tree asks for exactly that many, which holds before
# execution exists; spec2-total runs them, and every one must pass. A
# suite without exactly those 90 files, such as a newer tree, gets
# neither, with a warning: the gate tests should never vanish unseen.
# top lists the JSON files at the top of the suite's tree.
function(swashm_add_spec_count name level top)
  if(NOT name STREQUAL "spec2")
    return()
  endif()
  list(LENGTH top n)
  if(NOT n EQUAL 90)
    message(WARNING "swashm: ${name}: ${n} files outside simd/, not 90: "
                    "no spec2-count or spec2-total (the M2 gate)")
    return()
  endif()
  add_test(NAME spec2-count
           COMMAND swashm-spectest --level "${level}" --load
                   --expect-commands 27416 ${top})
  set_tests_properties(spec2-count PROPERTIES
    LABELS "spec;spec2-count" SKIP_RETURN_CODE 77 TIMEOUT 600)
  if(NOT "--load" IN_LIST swashm_specargs)
    add_test(NAME spec2-total
             COMMAND swashm-spectest --level "${level}" ${swashm_specargs}
                     --expect-commands 27416 --expect-passed 27416 ${top})
    set_tests_properties(spec2-total PROPERTIES
      LABELS "spec;spec2-total" SKIP_RETURN_CODE 77 TIMEOUT 600)
  endif()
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
  swashm_spec_files("${dir}" .wast wasts)
  set(jsons "")
  set(top "")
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
    if(NOT rel MATCHES "/")
      list(APPEND top "${json}")
    endif()
    # A script of swashm's own may ask for runner arguments, such as
    # --fuel, with lines ";; runner: ARGS"; editing them reconfigures.
    set(extra "")
    if(name STREQUAL "wast")
      set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
                   "${dir}/${rel}")
      swashm_runner_args("${dir}/${rel}" extra)
    endif()
    swashm_add_spec_test(${name} "${stem}" "${level}" "${json}" ${extra})
  endforeach()
  add_custom_target(swashm-${name}-json ALL DEPENDS ${jsons})
  swashm_add_spec_count(${name} "${level}" "${top}")
endfunction()

# A tree converted elsewhere: each .json is one .wast's commands, and its
# modules' paths are relative to it, so the tree may move (TE §6.5). The
# wast suite's runner arguments come from tests/wast's scripts, which
# the source tree always has.
function(swashm_add_json_suite name dir level)
  if(NOT IS_DIRECTORY "${dir}")
    message(STATUS "swashm: ${name}: ${dir} not found, skipping")
    return()
  endif()
  swashm_spec_files("${dir}" .json jsons)
  set(top "")
  foreach(rel IN LISTS jsons)
    if(NOT SWASHM_SPEC_EXCLUDE STREQUAL "" AND
       rel MATCHES "${SWASHM_SPEC_EXCLUDE}")
      continue()
    endif()
    string(REGEX REPLACE "\\.json$" "" stem "${rel}")
    set(extra "")
    if(name STREQUAL "wast")
      set(wast "${CMAKE_CURRENT_SOURCE_DIR}/wast/${stem}.wast")
      if(EXISTS "${wast}")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
                     "${wast}")
      endif()
      swashm_runner_args("${wast}" extra)
    endif()
    swashm_add_spec_test(${name} "${stem}" "${level}" "${dir}/${rel}"
                         ${extra})
    if(NOT rel MATCHES "/")
      list(APPEND top "${dir}/${rel}")
    endif()
  endforeach()
  swashm_add_spec_count(${name} "${level}" "${top}")
endfunction()

# The runner's own tests on swashm's converted scripts, in jsondir.
function(swashm_add_wast_runner_tests jsondir)
  # The census fails a load over its limits: with a work limit of 0%,
  # every load that does any work is overbound.
  set(json "${jsondir}/datacount.json")
  add_test(NAME runner/census-overbound
           COMMAND swashm-spectest-test --load --census --census-work 0
                   "${json}")
  set_tests_properties(runner/census-overbound PROPERTIES
    LABELS runner WILL_FAIL TRUE)
  add_test(NAME runner/census-overbound-report
           COMMAND swashm-spectest-test --load --census --census-work 0
                   "${json}")
  set_tests_properties(runner/census-overbound-report PROPERTIES
    LABELS runner
    PASS_REGULAR_EXPRESSION ": census: loads [0-9]+ .* overbound [1-9]")
  # Every file unrunnable (an unimplemented mode), so 0 commands: the
  # --expect miss must fail the run (exit 1). A 77 would be Skipped,
  # which ctest does not count as a pass under WILL_FAIL.
  add_test(NAME runner/expect-unrunnable
           COMMAND swashm-spectest --chunk 1 --expect-commands 1
                   "${jsondir}/host.json")
  set_tests_properties(runner/expect-unrunnable PROPERTIES
    LABELS runner WILL_FAIL TRUE SKIP_RETURN_CODE 77)
endfunction()

# specfiles.cmake's helpers themselves
add_test(NAME runner/specfiles
         COMMAND ${CMAKE_COMMAND} "-DWORK=${CMAKE_CURRENT_BINARY_DIR}"
                 -P ${CMAKE_CURRENT_SOURCE_DIR}/specfiles_test.cmake)
set_tests_properties(runner/specfiles PROPERTIES LABELS runner)

if(NOT SWASHM_SPEC2_JSON_DIR STREQUAL "")
  swashm_add_json_suite(spec2 "${SWASHM_SPEC2_JSON_DIR}" 2.0)
endif()
if(NOT SWASHM_SPEC3_JSON_DIR STREQUAL "")
  swashm_add_json_suite(spec3 "${SWASHM_SPEC3_JSON_DIR}" 3.0)
endif()
if(NOT SWASHM_WAST_JSON_DIR STREQUAL "")     # swashm's own, converted
  swashm_add_json_suite(wast "${SWASHM_WAST_JSON_DIR}" 2.0)
  swashm_add_wast_runner_tests("${SWASHM_WAST_JSON_DIR}")
endif()
if(NOT SWASHM_WAST2JSON)
  message(STATUS "swashm: wast2json not found, spec conversion disabled")
  if(SWASHM_WAST_JSON_DIR STREQUAL "")
    message(WARNING "swashm: no wast2json and no SWASHM_WAST_JSON_DIR: "
                    "tests/wast's scripts (fuel, host calls) will not run")
  endif()
else()
  if(SWASHM_SPEC2_JSON_DIR STREQUAL "")
    swashm_add_spec_suite(spec2 "${SWASHM_SPEC2_DIR}" 2.0)
  endif()
  if(SWASHM_SPEC3_JSON_DIR STREQUAL "")
    swashm_add_spec_suite(spec3 "${SWASHM_SPEC3_DIR}" 3.0)
  endif()
  if(SWASHM_WAST_JSON_DIR STREQUAL "")       # swashm's own scripts
    swashm_add_spec_suite(wast "${CMAKE_CURRENT_SOURCE_DIR}/wast" 2.0)
    swashm_add_wast_runner_tests("${CMAKE_CURRENT_BINARY_DIR}/wast")
  endif()
endif()


# Fuzz replays (§9.5), in every build: each fuzz target with
# fuzz/main_fuzz.cpp's replayer, under the build's own flags; on
# swashm-testlib, except fuzz_verify, which includes swashm.cpp itself.
# A target's fuzz-regress test exists when fuzz/regress/<target>/ does,
# here without SWASHM_FUZZ and in fuzz/CMakeLists.txt with it. Only
# fuzz_validdiff, which needs libwabt, replays in SWASHM_FUZZ_WABT
# builds alone.

set(fuzzdir ${PROJECT_SOURCE_DIR}/fuzz)
if(NOT SWASHM_SPEC2_JSON_DIR STREQUAL "")
  set(seeddir "${SWASHM_SPEC2_JSON_DIR}")
elseif(SWASHM_WAST2JSON AND IS_DIRECTORY "${SWASHM_SPEC2_DIR}")
  set(seeddir "${CMAKE_CURRENT_BINARY_DIR}/spec2")
else()
  set(seeddir "")
endif()
foreach(t load json verify run resume stack oom chaos diff)
  add_executable(swashm-replay-${t}
    ${fuzzdir}/fuzz_${t}.cpp ${fuzzdir}/main_fuzz.cpp)
  if(t STREQUAL "verify")
    target_compile_definitions(swashm-replay-${t} PRIVATE SWASHM_TEST)
    target_include_directories(swashm-replay-${t} PRIVATE
      ${PROJECT_SOURCE_DIR})
  else()
    target_link_libraries(swashm-replay-${t} PRIVATE swashm-testlib)
  endif()
  swashm_flags(swashm-replay-${t})
  set(regress ${fuzzdir}/regress/fuzz_${t})
  if(NOT SWASHM_FUZZ AND IS_DIRECTORY ${regress})
    add_test(NAME fuzz-regress/fuzz_${t}
             COMMAND swashm-replay-${t} ${regress})
    set_tests_properties(fuzz-regress/fuzz_${t} PROPERTIES
      LABELS fuzz-regress)
  endif()
  if(t MATCHES "^(load|json)$" AND NOT seeddir STREQUAL "")
    add_test(NAME fuzz-seeds/fuzz_${t} COMMAND swashm-replay-${t} ${seeddir})
    set_tests_properties(fuzz-seeds/fuzz_${t} PROPERTIES
      LABELS fuzz-seeds TIMEOUT 600)
  endif()
endforeach()

# smith's SIMD census (owner smith): in the 1500 modules of smith -n
# 1500, plain and with config.diff, every 0xfd opcode at least 8 times,
# so no SIMD operation is starved of the oracles (M3 round 1).
add_executable(swashm-smith ${fuzzdir}/smith.cpp)
target_compile_definitions(swashm-smith PRIVATE SMITH_MAIN)
swashm_flags(swashm-smith)
add_test(NAME smith-census COMMAND swashm-smith -c 8 1500)
add_test(NAME smith-census-diff COMMAND swashm-smith -d -c 8 1500)
set_tests_properties(smith-census smith-census-diff PROPERTIES
  LABELS fuzz-regress)

# A replay that finds no input fails, rather than passing untested (as
# 32-bit glibc's non-LFS readdir once made it).
set(emptydir "${CMAKE_CURRENT_BINARY_DIR}/fuzz-empty")
file(MAKE_DIRECTORY "${emptydir}")
add_test(NAME runner/replay-empty COMMAND swashm-replay-load "${emptydir}")
set_tests_properties(runner/replay-empty PROPERTIES
  LABELS runner WILL_FAIL TRUE)
add_test(NAME runner/replay-empty-report
         COMMAND swashm-replay-load "${emptydir}")
set_tests_properties(runner/replay-empty-report PROPERTIES
  LABELS runner PASS_REGULAR_EXPRESSION "main_fuzz: no inputs in ")
