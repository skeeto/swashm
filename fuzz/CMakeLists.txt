# fuzz/CMakeLists.txt: the fuzz targets (§9.5), with SWASHM_FUZZ
#
# Targets: fuzz_load (swashm_load's oracles) and fuzz_json (the spec
# runner's JSON parser and command reader), from M1's runner; M2's smith
# and verify agents add the rest, and M4's fuzz agent fuzz_api (the
# embedding API two ways, and its misuse). Each is one call:
#
#   swashm_add_fuzzer(<name> [UNITY] <source>...)
#
# It builds the executable <name> from the sources, compiled with the
# mandatory flags, -O1 -g, SWASHM_TEST, ASan and UBSan (aborting on the
# first report), and linked to swashm-fuzzlib, a copy of the library
# built the same way. UNITY marks sources that include src/swashm.cpp
# themselves (fuzz_verify): they get the flags, not the library copy.
# The flags travel as the usage requirements of swashm-fuzzflags, so
# the function works from any directory.
#
# Where the compiler links libFuzzer (Homebrew clang, not Apple's), the
# target is a libFuzzer binary, and SWASHM_LIBFUZZER is defined, for
# smith's mutator. Elsewhere (GCC) fuzz/main_fuzz.cpp, the
# AFL++ persistent loop and corpus replayer, supplies main(); a compiler
# without ASan gets trap-mode UBSan alone. For AFL++, configure with
# afl-g++-fast as the compiler, so main_fuzz.cpp's persistent loop is the
# driver; afl-clang-fast++ accepts -fsanitize=fuzzer and links AFL++'s
# own libFuzzer-compatible driver instead, which works as well.
#
# CTests: fuzz-regress/<target> replays fuzz/regress/<target>/, every
# finding, when it exists at configure time (label fuzz-regress),
# fuzz-regress/fuzz_eh-order two of its inputs in one process, and
# fuzz-campaign-selftest tests campaign.sh's G-fuzz check (-T); builds
# without SWASHM_FUZZ replay it through tests/CMakeLists.txt instead,
# every target but fuzz_validdiff, which needs libwabt. A new target
# joins both lists.
#
# Seeds: the target swashm-fuzz-seeds copies the converted spec2 tree's
# modules to seeds/fuzz_load and its scripts to seeds/fuzz_json in this
# build directory, and the spec3 tree's, when converted, to a spec3
# directory under each (libFuzzer reads corpus directories
# recursively). A campaign starts from a corpus directory of its own,
# with the seeds as a second, read-only corpus:
#
#   cmake --build build/fuzz --target swashm-fuzz-seeds
#   mkdir -p corpus/fuzz_load
#   build/fuzz/fuzz/fuzz_load corpus/fuzz_load build/fuzz/fuzz/seeds/fuzz_load
#
# This is free and unencumbered software released into the public domain.

include(CheckCXXSourceCompiles)
set(CMAKE_REQUIRED_FLAGS -fsanitize=fuzzer)
check_cxx_source_compiles([[
  #include <stddef.h>
  #include <stdint.h>
  extern "C" int LLVMFuzzerTestOneInput(uint8_t const *, size_t) { return 0; }
]] SWASHM_HAVE_LIBFUZZER)
set(CMAKE_REQUIRED_FLAGS "-fsanitize=address,undefined")
check_cxx_source_compiles("int main() { return 0; }" SWASHM_HAVE_ASAN)
unset(CMAKE_REQUIRED_FLAGS)

set(sanitize ${SWASHM_DEBUG})
if(SWASHM_HAVE_ASAN)
  set(sanitize -fsanitize=address,undefined -fno-sanitize-recover=undefined)
  if(SWASHM_I686)
    list(APPEND sanitize -fno-sanitize=alignment)
  endif()
endif()

add_library(swashm-fuzzflags INTERFACE)
target_include_directories(swashm-fuzzflags INTERFACE ${PROJECT_SOURCE_DIR})
target_compile_options(swashm-fuzzflags INTERFACE
  ${SWASHM_BASEFLAGS} ${SWASHM_WARNINGS} -O1 -g ${sanitize})
target_compile_definitions(swashm-fuzzflags INTERFACE SWASHM_TEST)
target_link_options(swashm-fuzzflags INTERFACE ${sanitize})
if(SWASHM_HAVE_LIBFUZZER)
  target_compile_options(swashm-fuzzflags INTERFACE -fsanitize=fuzzer-no-link)
  target_compile_definitions(swashm-fuzzflags INTERFACE SWASHM_LIBFUZZER)
  target_link_options(swashm-fuzzflags INTERFACE -fsanitize=fuzzer)
endif()

add_library(swashm-fuzzlib OBJECT ${PROJECT_SOURCE_DIR}/src/swashm.cpp)
set_target_properties(swashm-fuzzlib PROPERTIES
  CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
target_link_libraries(swashm-fuzzlib PUBLIC swashm-fuzzflags)

function(swashm_add_fuzzer name)
  cmake_parse_arguments(PARSE_ARGV 1 arg "UNITY" "" "")
  set(sources ${arg_UNPARSED_ARGUMENTS})
  if(NOT SWASHM_HAVE_LIBFUZZER)
    set(driver ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/main_fuzz.cpp)
    if(NOT EXISTS ${driver})
      message(FATAL_ERROR
        "swashm: ${name} needs libFuzzer or fuzz/main_fuzz.cpp")
    endif()
    list(APPEND sources ${driver})
  endif()
  add_executable(${name} ${sources})
  set_target_properties(${name} PROPERTIES
    CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
  if(arg_UNITY)
    target_link_libraries(${name} PRIVATE swashm-fuzzflags)
  else()
    target_link_libraries(${name} PRIVATE swashm-fuzzlib)
  endif()
endfunction()

swashm_add_fuzzer(fuzz_load fuzz_load.cpp)
swashm_add_fuzzer(fuzz_json fuzz_json.cpp)
swashm_add_fuzzer(fuzz_verify UNITY fuzz_verify.cpp)

# M2 smith: the targets on smith's modules, each including fuzz/smith.cpp
swashm_add_fuzzer(fuzz_run fuzz_run.cpp)
swashm_add_fuzzer(fuzz_resume fuzz_resume.cpp)
swashm_add_fuzzer(fuzz_stack fuzz_stack.cpp)
swashm_add_fuzzer(fuzz_oom fuzz_oom.cpp)
swashm_add_fuzzer(fuzz_chaos fuzz_chaos.cpp)
swashm_add_fuzzer(fuzz_diff fuzz_diff.cpp)

# M4 fuzz: the embedding API two ways, and its misuse
swashm_add_fuzzer(fuzz_api fuzz_api.cpp)

# M10 tests: exceptions and the exception heap
swashm_add_fuzzer(fuzz_eh fuzz_eh.cpp)

# M11 tests: GC and the GC heap
swashm_add_fuzzer(fuzz_gc fuzz_gc.cpp)

# M14 debug: debug stops against a recorded trace
swashm_add_fuzzer(fuzz_debug fuzz_debug.cpp)

# fuzz_diff against wasm3: off by default; libm3.a built out of tree
# from a wasm3 checkout with -Dd_m3GuardedMemory=0 (fuzz/fuzz_diff.cpp).
option(SWASHM_FUZZ_WASM3 "Build fuzz_diff against wasm3" OFF)
if(SWASHM_FUZZ_WASM3)
  set(SWASHM_WASM3_INCLUDE "" CACHE PATH "wasm3 source directory (wasm3.h)")
  set(SWASHM_WASM3_LIB "" CACHE FILEPATH "wasm3 static library (libm3.a)")
  if(NOT EXISTS "${SWASHM_WASM3_INCLUDE}/wasm3.h" OR
     NOT EXISTS "${SWASHM_WASM3_LIB}")
    message(FATAL_ERROR "swashm: SWASHM_FUZZ_WASM3 needs "
      "SWASHM_WASM3_INCLUDE and SWASHM_WASM3_LIB")
  endif()
  target_compile_definitions(fuzz_diff PRIVATE SWASHM_DIFF_WASM3)
  target_include_directories(fuzz_diff SYSTEM PRIVATE ${SWASHM_WASM3_INCLUDE})
  target_link_libraries(fuzz_diff PRIVATE ${SWASHM_WASM3_LIB})
endif()

foreach(t fuzz_load fuzz_json fuzz_verify fuzz_run fuzz_resume fuzz_stack
          fuzz_oom fuzz_chaos fuzz_diff fuzz_api fuzz_eh fuzz_gc fuzz_debug)
  set(regress ${CMAKE_CURRENT_SOURCE_DIR}/regress/${t})
  if(IS_DIRECTORY ${regress})
    if(SWASHM_HAVE_LIBFUZZER)
      add_test(NAME fuzz-regress/${t} COMMAND ${t} -runs=0 ${regress})
    else()
      add_test(NAME fuzz-regress/${t} COMMAND ${t} ${regress})
    endif()
    set_tests_properties(fuzz-regress/${t} PROPERTIES LABELS fuzz-regress)
  endif()
endforeach()

# Two fuzz_eh inputs in one process, in this order (tests/CMakeLists.txt)
set(regress ${CMAKE_CURRENT_SOURCE_DIR}/regress/fuzz_eh)
add_test(NAME fuzz-regress/fuzz_eh-order
         COMMAND fuzz_eh ${regress}/m10-order-1 ${regress}/m10-order-2)
set_tests_properties(fuzz-regress/fuzz_eh-order PROPERTIES
  LABELS fuzz-regress)

# G-fuzz's check, campaign.sh -O (which targets owe their budget, from
# the ledger and git), on its fixture repository; skipped without git
find_program(SWASHM_SH sh)
if(SWASHM_SH)
  add_test(NAME fuzz-campaign-selftest
    COMMAND ${SWASHM_SH} ${CMAKE_CURRENT_SOURCE_DIR}/campaign.sh -T)
  set_tests_properties(fuzz-campaign-selftest PROPERTIES
    LABELS gate SKIP_RETURN_CODE 77)
endif()

# The seeds come from the spec2 tree the tests directory converts, or
# from SWASHM_SPEC2_JSON_DIR; flattened, since names are unique per tree.
# The spec3 tree (SWASHM_SPEC3_JSON_DIR, or the converted one) keeps its
# layout, since 3.0 has both memory_grow.wast and
# multi-memory/memory_grow.wast; without one, only spec2's are copied.
# Neither variable is set when SWASHM_TESTS is off.
if(SWASHM_SPEC2_JSON_DIR)
  set(seedsrc "${SWASHM_SPEC2_JSON_DIR}")
else()
  set(seedsrc "${PROJECT_BINARY_DIR}/tests/spec2")
endif()
if(SWASHM_SPEC3_JSON_DIR)
  set(seedsrc3 "${SWASHM_SPEC3_JSON_DIR}")
else()
  set(seedsrc3 "${PROJECT_BINARY_DIR}/tests/spec3")
endif()
set(seedscript ${CMAKE_CURRENT_BINARY_DIR}/seeds.cmake)
file(WRITE ${seedscript} [[
cmake_minimum_required(VERSION 3.21)
if(NOT IS_DIRECTORY "${SRC}")       # an empty SRC would be the root
  message(FATAL_ERROR "swashm: no converted spec2 tree \"${SRC}\": configure "
    "with SWASHM_TESTS and wast2json, or set SWASHM_SPEC2_JSON_DIR")
endif()
file(GLOB_RECURSE wasm "${SRC}/*.wasm")
file(GLOB_RECURSE json "${SRC}/*.json")
file(MAKE_DIRECTORY "${DST}/fuzz_load" "${DST}/fuzz_json")
file(COPY ${wasm} DESTINATION "${DST}/fuzz_load")
file(COPY ${json} DESTINATION "${DST}/fuzz_json")
if(IS_DIRECTORY "${SRC3}")
  file(COPY "${SRC3}/" DESTINATION "${DST}/fuzz_load/spec3"
       FILES_MATCHING PATTERN "*.wasm")
  file(COPY "${SRC3}/" DESTINATION "${DST}/fuzz_json/spec3"
       FILES_MATCHING PATTERN "*.json")
endif()
]])
add_custom_target(swashm-fuzz-seeds
  COMMAND ${CMAKE_COMMAND} "-DSRC=${seedsrc}" "-DSRC3=${seedsrc3}"
          "-DDST=${CMAKE_CURRENT_BINARY_DIR}/seeds" -P ${seedscript}
  COMMENT "Copying fuzz seeds from ${seedsrc} and ${seedsrc3}"
  VERBATIM)
add_test(NAME fuzz-seeds-missing
  COMMAND ${CMAKE_COMMAND} -DSRC= -DSRC3=
          -DDST=${CMAKE_CURRENT_BINARY_DIR}/noseeds -P ${seedscript})
set_tests_properties(fuzz-seeds-missing PROPERTIES LABELS fuzz-seeds
  TIMEOUT 60 PASS_REGULAR_EXPRESSION "no converted spec2 tree")
foreach(suite spec2 spec3)
  if(TARGET swashm-${suite}-json)
    add_dependencies(swashm-fuzz-seeds swashm-${suite}-json)
  endif()
endforeach()

# fuzz_validdiff: swashm_load's verdicts against libwabt's reader and
# validator, configured to 2.0. Off by default: it links libwabt.a (and
# the libcrypto it needs for SHA-256) from Homebrew, or from the cache
# variables below, and builds its one source with C++ exceptions and
# RTTI as wabt's headers expect, with wabt's headers as system headers.
option(SWASHM_FUZZ_WABT "Build fuzz_validdiff against libwabt" OFF)
if(SWASHM_FUZZ_WABT)
  find_path(SWASHM_WABT_INCLUDE wabt/validator.h
    HINTS /opt/homebrew/opt/wabt/include /usr/local/opt/wabt/include
    DOC "libwabt include directory")
  find_library(SWASHM_WABT_LIB NAMES libwabt.a wabt
    HINTS /opt/homebrew/opt/wabt/lib /usr/local/opt/wabt/lib
    DOC "libwabt static library")
  find_library(SWASHM_WABT_CRYPTO NAMES crypto
    HINTS /opt/homebrew/opt/openssl/lib /opt/homebrew/opt/openssl@4/lib
          /opt/homebrew/opt/openssl@3/lib
    DOC "libcrypto, for libwabt's SHA-256")
  if(NOT SWASHM_WABT_INCLUDE OR NOT SWASHM_WABT_LIB)
    message(FATAL_ERROR "swashm: SWASHM_FUZZ_WABT needs libwabt "
      "(set SWASHM_WABT_INCLUDE and SWASHM_WABT_LIB)")
  endif()
  swashm_add_fuzzer(fuzz_validdiff fuzz_validdiff.cpp)
  target_include_directories(fuzz_validdiff SYSTEM PRIVATE
    ${SWASHM_WABT_INCLUDE})
  target_compile_options(fuzz_validdiff PRIVATE -fexceptions -frtti)
  target_link_libraries(fuzz_validdiff PRIVATE ${SWASHM_WABT_LIB})
  if(SWASHM_WABT_CRYPTO)
    target_link_libraries(fuzz_validdiff PRIVATE ${SWASHM_WABT_CRYPTO})
  endif()
  # fuzz_diff against libwabt's interpreter, under the same option
  target_compile_definitions(fuzz_diff PRIVATE SWASHM_DIFF_WABT)
  target_include_directories(fuzz_diff SYSTEM PRIVATE ${SWASHM_WABT_INCLUDE})
  target_compile_options(fuzz_diff PRIVATE -fexceptions -frtti)
  target_link_libraries(fuzz_diff PRIVATE ${SWASHM_WABT_LIB})
  if(SWASHM_WABT_CRYPTO)
    target_link_libraries(fuzz_diff PRIVATE ${SWASHM_WABT_CRYPTO})
  endif()
  set(regress ${CMAKE_CURRENT_SOURCE_DIR}/regress/fuzz_validdiff)
  if(IS_DIRECTORY ${regress})
    if(SWASHM_HAVE_LIBFUZZER)
      add_test(NAME fuzz-regress/fuzz_validdiff
               COMMAND fuzz_validdiff -runs=0 ${regress})
    else()
      add_test(NAME fuzz-regress/fuzz_validdiff
               COMMAND fuzz_validdiff ${regress})
    endif()
    set_tests_properties(fuzz-regress/fuzz_validdiff PROPERTIES
      LABELS fuzz-regress)
  endif()
endif()
