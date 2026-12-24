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
#   odr              GCC with LTO only: a C++ program with its own Arena,
#                    Patch, Code, ..., linked with swashm under LTO and
#                    -Werror=odr, built by ctest --build-and-test (§17)
#   globaltypes      every compiler: swashm.cpp, then a global struct
#                    named after each type src/ defines; none may clash
#                    (globaltypes.cmake, §1.3)
#   refused          swashm.cpp stops the compiler, with a message, under
#                    flags that break Wasm's floats (refused.cmake, §1.2)
#   unityhost        ssg's base.cpp, then SWASHM_HOSTBASE and swashm.cpp,
#                    in one TU with ssg's flags and -Werror (§1.3)
#   unityhost-alone  swashm.cpp alone with -Wall -Wextra -Werror
#   cross-syntax/<target>
#                    clang only: swashm.cpp for armv7a and mips with
#                    -Werror -fsyntax-only (no ignored pragma warns)
#   cross-neonf32    clang only: swashm.cpp for armv7a (NEON) at -O2 and
#                    -O3 has no f32 NEON instruction (neonf32.cmake)
#   cross-beasm      clang only: swashm.cpp for big-endian AArch64 has no
#                    asm on vectors (beasm.cmake)
#   spec2/..., spec3/..., wast/...
#                    one test per .wast, converted at build time by
#                    wast2json.cmake (TE §6.3), or by wasmtools.cmake
#                    for the spec3 files SWASHM_WASM_TOOLS_FILES names
#                    and tests/wast/types/ (M9, §9.2), eh/ (M10) and
#                    gc/ (M11);
#                    exit 77 is Skipped, as for a stub of a converter
#                    that failed or is missing; wast/ is tests/wast/, swashm's own
#                    scripts, run with the arguments of a script's
#                    ";; runner: ARGS" lines; all three with
#                    --strict-text --strict-swaps
#   <suite>-<mode>/...
#                    the same JSON through a runner mode, one suite per
#                    entry of SWASHM_SPEC_MODES (§9.2): by default plain,
#                    chunk1, chunk7, chunk1000, reenter, alloc, canon
#                    and (M11) stress, which runs only the GC files,
#                    spec3's gc/ and tests/wast/gc/, under GC stress
#                    mode (M12: stress, stress2, and for tests/wast/gc/
#                    stress3, swashm_Test.gcstress 1 to 3), and gcstops,
#                    which runs those and the exception files, spec3's
#                    exceptions/ and tests/wast/eh/, with a collection
#                    at every stop for fuel (--gcstops 1 to 3: gcstops,
#                    gcstops2, gcstops3), but no script that reads its
#                    fuel, which that changes; a wast script leaves
#                    modes out with ";; runner skips: MODE..." lines
#                    (stress all three, stress2 or stress3 one, and
#                    gcstops likewise)
#   spec2-strict-text, spec2-digest, spec2-digest-<mode>,
#   spec2-canon-digest, spec2-canon-digest-plain, and spec3-... likewise
#                    G-modes and G-det over all of spec2 or spec3 in one
#                    process each (swashm_add_spec_digests,
#                    digest.cmake): spec2-digest writes spec2.digest,
#                    which every mode but canon must reproduce, M14's
#                    debug among them (--debug-every N, stepping into
#                    every instruction and inspecting at every Nth
#                    event), and M16's suspend (--debug-suspend N,
#                    stepping likewise, suspending the call at every
#                    Nth site that may suspend, inspecting there and
#                    resuming); spec3 runs the files whose features
#                    have landed
#   spec2-digest-ref, spec2-canon-digest-ref, and spec3-... likewise
#                    spec2.digest and spec2-canon.digest against the
#                    committed tests/spec2.digest and spec2-canon.digest
#                    (spec3.digest, spec3-canon.digest)
#   <suite>-digest-paid, -paid-chunk1, -paid-reenter
#                    the default, sliced and nested runs again on the
#                    test runner, which counts the work that the library
#                    does and fails what its fuel can't have paid for
#                    (§9.5), as it does in every other mode it runs:
#                    plain, stress, debug and suspend. The digest must be
#                    the release runner's here too
#   wast-digest, wast-digest-<mode>, wast-fuelout-digest[-<mode>]
#                    the same mode digests over tests/wast's scripts,
#                    every mode on the test runner for a script with
#                    ";; runner digests: test" (M10: swashm.collect);
#                    a digest whose files all skip (exit 77, features
#                    not yet implemented) is Skipped, as its files are
#   spec2-count, spec2-total
#                    spec2's 90 files outside simd/ in one run: under
#                    --load, the runnable commands must be the M2 gate's
#                    27,416 (TE Appendix A's "run"); then, executed,
#                    every one of them must pass (the M2 gate itself);
#                    an --expect miss fails even when every file skips
#   runner/selftest, runner/selftest-test
#                    swashm-spectest --self-test, both builds
#   runner/expect-unrunnable, runner/expect-unrunnable-report
#                    an --expect miss on a run whose files were all
#                    unrunnable (a swashm_skip stub) exits 1, not 77
#                    (Skipped), and reports the miss
#   runner/specfiles specfiles.cmake's file and runner-line helpers
#   runner/census-overbound, runner/census-overbound-report
#                    the census fails and reports an overbound load
#   runner/steps-unpaid, runner/steps-unpaid-report
#                    the test runner fails and reports a command that did
#                    more than --steps allows
#   fuzz-regress/<target>
#                    fuzz/regress/<target>/, the findings, replayed
#                    through the target's oracles (§9.5), when the
#                    directory exists at configure time; with SWASHM_FUZZ
#                    fuzz/CMakeLists.txt registers them instead
#   fuzz-regress/fuzz_eh-order
#                    two fuzz_eh inputs in one process, in order: the
#                    first ends with an interrupt the library never
#                    took, and the second's stores reuse its blocks, so
#                    the harness must forget the first's rethrow notes
#   smith-census, smith-census-diff
#                    every SIMD opcode in smith's modules at least 8
#                    times in 1500, plain and with config.diff
#   smith-census-m6, smith-census-m6-diff, smith-census-m6-recurse
#                    the same with the 3.0 features of M6 (-x), and
#                    tail calls and extended constants at least 8 times,
#                    with -r also each way a prologue calls
#   smith-census-m7, smith-census-m7-diff, smith-census-m7-recurse
#                    the same with M7's too (-y), in 3000 modules, and
#                    each memory access opcode naming a memory 1+ and on
#                    an i64 memory, the other memory and table64 forms,
#                    and the segments, at least 8 times
#   smith-census-m8, smith-census-m8-diff, smith-census-m8-recurse
#                    the same with M8's relaxed SIMD too (-z): its 20
#                    opcodes, under config.diff its 14 aliases, each at
#                    least 8 times in 3000
#   smith-census-m9, smith-census-m9-recurse
#                    the same with M9's too (-w), and call_ref,
#                    return_call_ref, ref.as_non_null, br_on_null,
#                    br_on_non_null, declared subtypes, rec groups and
#                    non-null locals at least 8 times; with -r the
#                    instructions in the prologues, the code that runs,
#                    prologues through call_ref too, and no peer
#                    prologue passing a function of a declared type
#   smith-census-m10, smith-census-m10-recurse
#                    the same with M10's too (-v): throw, throw_ref,
#                    try_table, each clause kind, exnref homes, tag
#                    imports and exception hosts; with -r the module
#                    items alone
#   smith-census-m11, smith-census-m11-recurse
#                    the same with M11's GC too (-u): every 0xFB
#                    instruction and ref.eq, GC subtypes, allocating
#                    GC globals, GC tables and segments; with -r the
#                    module items alone
#   smith-census-more, smith-census-more-recurse
#                    the same with smith's own later features too (-g):
#                    function types in the GC rec group and after it,
#                    and calls, throws and catches at them; code that
#                    emits little, bottom types and subtypes; and wraps
#                    of i64s where an i32 or f32 goes somewhere whole
#   fuzz-corpus-digest
#                    smith's modules from fuzz/corpus against
#                    fuzz/corpus.digest: the corpus keeps up with
#                    smith's input format
#   fuzz-regress-m7  every smith target's fuzz/regress/<target>/m7-exec-*
#                    inputs exist and make M7 modules, so the
#                    fuzz-regress replays execute M7's handlers
#   fuzz-regress-m8  the same for M8: fuzz/regress/<target>/m8-exec-*
#                    make relaxed SIMD modules (fuzz_stack aside), picked
#                    so the replays execute all 20 relaxed opcodes
#   fuzz-regress-lead
#                    every smith target's fuzz/regress inputs keep the
#                    lead byte's reserved bits clear, and smith ignores
#                    them, so a later feature's bit changes no finding
#   v8diff           swashm against V8 on smith's modules, of the seeds
#                    named there: GC, exceptions and typed function
#                    references have no other second engine
#                    (fuzz/v8diff.cpp); where node is found and its V8
#                    has all of Wasm 3.0, else a message says why not
#   fuzz-seeds/<target>, fuzz-seeds/spec3/<target>
#                    the converted spec2 and spec3 trees, every module
#                    and script, replayed the same way
#
# The runner, spectest.cpp through main_posix.cpp or the CRT-free
# main_win32.cpp, is built twice: swashm-spectest on the library, and
# swashm-spectest-test on swashm-testlib, the library with SWASHM_TEST,
# whose test hooks (swashm_test.h) --plain and --census need. The fuzz
# targets are built likewise as swashm-replay-load and -json, with
# fuzz/main_fuzz.cpp's replayer, which take files and directories.
#
# Cache variables: SWASHM_WAST2JSON, SWASHM_WASM_TOOLS (M9: the second
# converter) and SWASHM_WASM_TOOLS_FILES (the spec3 files it converts),
# SWASHM_NODE (v8diff's),
# SWASHM_SPEC2_DIR, SWASHM_SPEC3_DIR, SWASHM_SPEC_EXCLUDE (TE §6.2);
# SWASHM_SPEC2_JSON_DIR and SWASHM_SPEC3_JSON_DIR, pre-converted trees
# for hosts without wabt, which replace conversion for their suite (TE
# §6.5), and likewise SWASHM_WAST_JSON_DIR for tests/wast (a copy of a
# build's tests/wast/ JSON; the scripts' runner lines are read from
# tests/wast); a file or directory whose name starts with a dot is never
# a test; SWASHM_SPEC_MODES; SWASHM_SPEC_ARGS, arguments for every spec
# test's runner: empty since M2, "--load" for M1's decode-and-validate
# runs.
#
# This is free and unencumbered software released into the public domain.

enable_language(C)


# Unit tests

add_executable(swashm-unit unit.cpp)
swashm_flags(swashm-unit)
add_test(NAME unit COMMAND swashm-unit)
add_test(NAME unit-steady COMMAND swashm-unit steady)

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
# A multi-config generator is told the configuration to build and test.
foreach(t cconsumer odr)
  set(${t}_build "")
  set(${t}_test "")
endforeach()
if(CMAKE_CONFIGURATION_TYPES)
  set(cconsumer_build --build-config $<CONFIG>)
  set(cconsumer_test  -C $<CONFIG>)
  set(odr_build --build-config Release)
  set(odr_test  -C Release)
endif()
add_test(NAME cconsumer
  COMMAND ${CMAKE_CTEST_COMMAND}
    --build-and-test ${CMAKE_CURRENT_SOURCE_DIR}/cconsumer
                     ${CMAKE_CURRENT_BINARY_DIR}/cconsumer
    --build-generator ${CMAKE_GENERATOR}
    --build-makeprogram ${CMAKE_MAKE_PROGRAM}
    ${cconsumer_build}
    --build-options ${cconsumer_options}
    --test-command ${CMAKE_CTEST_COMMAND} ${cconsumer_test}
                   --output-on-failure)
set_tests_properties(cconsumer PROPERTIES LABELS build TIMEOUT 600)

# swashm's internal types are in a namespace, so a host's same-named
# types never meet them under LTO (§1.3). Only GCC diagnoses ODR
# violations, and only where its LTO links; odr/'s own canary then
# checks that a violation fails the link. globaltypes, for every
# compiler, checks that no internal type of any name is global.
add_test(NAME globaltypes
  COMMAND ${CMAKE_COMMAND} -DCXX=${CMAKE_CXX_COMPILER}
          -DSRC=${PROJECT_SOURCE_DIR}
          -DOUT=${CMAKE_CURRENT_BINARY_DIR}/globaltypes
          "-DFLAGS=${SWASHM_BASEFLAGS}"
          -P ${CMAKE_CURRENT_SOURCE_DIR}/globaltypes.cmake)
set_tests_properties(globaltypes PROPERTIES LABELS build)
set(gnu OFF)
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
  set(gnu ON)
endif()
add_test(NAME refused
  COMMAND ${CMAKE_COMMAND} -DCXX=${CMAKE_CXX_COMPILER}
          -DSRC=${PROJECT_SOURCE_DIR}/src/swashm.cpp
          "-DFLAGS=${SWASHM_BASEFLAGS}" -DGNU=${gnu}
          -P ${CMAKE_CURRENT_SOURCE_DIR}/refused.cmake)
set_tests_properties(refused PROPERTIES LABELS build)
if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
  message(STATUS "swashm: odr: not GCC, skipping")
else()
  include(CheckIPOSupported)
  check_ipo_supported(RESULT SWASHM_HAVE_IPO OUTPUT why LANGUAGES C CXX)
  if(NOT SWASHM_HAVE_IPO)
    string(REGEX REPLACE "\n.*" "" why "${why}")
    message(STATUS "swashm: odr: no LTO (${why}), skipping")
  else()
    list(TRANSFORM cconsumer_options REPLACE "^-DCMAKE_BUILD_TYPE=.*"
         "-DCMAKE_BUILD_TYPE=Release" OUTPUT_VARIABLE odr_options)
    add_test(NAME odr
      COMMAND ${CMAKE_CTEST_COMMAND}
        --build-and-test ${CMAKE_CURRENT_SOURCE_DIR}/odr
                         ${CMAKE_CURRENT_BINARY_DIR}/odr
        --build-generator ${CMAKE_GENERATOR}
        --build-makeprogram ${CMAKE_MAKE_PROGRAM}
        ${odr_build}
        --build-options ${odr_options}
        --test-command ${CMAKE_CTEST_COMMAND} ${odr_test}
                       --output-on-failure)
    set_tests_properties(odr PROPERTIES LABELS build TIMEOUT 600)
  endif()
endif()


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
# ARM32 and MIPS, and of AltiVec vector compares on ppc64: swashm.cpp
# must compile warning-free for those targets too, so -Werror builds
# there work. A clang without the target skips.
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  foreach(target armv7a-linux-gnueabihf mips-linux-gnu
                 powerpc64le-linux-gnu powerpc64-linux-gnu)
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
  add_test(NAME cross-beasm
    COMMAND ${CMAKE_COMMAND} -DCXX=${CMAKE_CXX_COMPILER}
            -DSRC=${PROJECT_SOURCE_DIR}/src/swashm.cpp
            -DOUT=${CMAKE_CURRENT_BINARY_DIR}/beasm
            -P ${CMAKE_CURRENT_SOURCE_DIR}/beasm.cmake)
  set_tests_properties(cross-neonf32 cross-beasm PROPERTIES LABELS build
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
  if(APPLE)                         # as hosts link: swashm.cpp's pragmas
    target_link_options(${t} PRIVATE -Wl,-dead_strip)
  endif()
  if(SWASHM_HAVE_NOSTDLIBXX)
    target_link_options(${t} PRIVATE -nostdlib++)
  endif()
endforeach()
add_test(NAME runner/selftest COMMAND swashm-spectest --self-test)
add_test(NAME runner/selftest-test COMMAND swashm-spectest-test --self-test)
set_tests_properties(runner/selftest runner/selftest-test PROPERTIES
  LABELS runner)

# api.c again with plain translation, on the SWASHM_TEST library: the
# same results, fuel and backtrace offsets (M4 embed)
add_executable(swashm-api-plain api.c)
set_target_properties(swashm-api-plain PROPERTIES
  C_STANDARD 99 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
target_compile_options(swashm-api-plain PRIVATE ${apiflags})
target_compile_definitions(swashm-api-plain PRIVATE SWASHM_API_PLAIN=1)
target_link_libraries(swashm-api-plain PRIVATE swashm-testlib)
add_test(NAME api-plain COMMAND swashm-api-plain)

# swashm_interrupt from another thread (interrupt.c, M4 embed): POSIX
# threads, so not on Windows. §9.3 runs it under TSan on Linux, in a
# tree configured with -fsanitize=thread in CMAKE_C_FLAGS and
# CMAKE_CXX_FLAGS.
if(NOT WIN32)
  find_package(Threads)
  if(Threads_FOUND)
    add_executable(swashm-interrupt interrupt.c)
    set_target_properties(swashm-interrupt PROPERTIES
      C_STANDARD 99 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
    target_compile_options(swashm-interrupt PRIVATE ${apiflags})
    target_link_libraries(swashm-interrupt PRIVATE swashm::swashm
                                                   Threads::Threads)
    add_test(NAME interrupt COMMAND swashm-interrupt)
    set_tests_properties(interrupt PROPERTIES TIMEOUT 300)
  endif()
endif()

# The C blocks of doc/embedding.md compile (embedding.cmake, M4 embed):
# with this build's C compiler, and the Win32 blocks with a MinGW cross
# compiler when one is on PATH
set(docargs -DDOC=${PROJECT_SOURCE_DIR}/doc/embedding.md
            -DINC=${PROJECT_SOURCE_DIR})
add_test(NAME doc-embedding
  COMMAND ${CMAKE_COMMAND} ${docargs} -DCC=${CMAKE_C_COMPILER}
          -DOUT=${CMAKE_CURRENT_BINARY_DIR}/doc-embedding
          -P ${CMAKE_CURRENT_SOURCE_DIR}/embedding.cmake)
set_tests_properties(doc-embedding PROPERTIES LABELS build)
if(NOT WIN32)
  find_program(SWASHM_MINGW_CC NAMES x86_64-w64-mingw32-gcc
               DOC "MinGW cross compiler for doc-embedding-win32")
  if(SWASHM_MINGW_CC)
    add_test(NAME doc-embedding-win32
      COMMAND ${CMAKE_COMMAND} ${docargs} -DCC=${SWASHM_MINGW_CC}
              -DOUT=${CMAKE_CURRENT_BINARY_DIR}/doc-embedding-win32
              -P ${CMAKE_CURRENT_SOURCE_DIR}/embedding.cmake)
    set_tests_properties(doc-embedding-win32 PROPERTIES LABELS build)
  endif()
endif()

# ...and run: embedding_main.c includes the blocks, extracted at build
# time, and runs each recipe (doc-embedding-run, M4 embed). The POSIX
# blocks need threads.
set(docrun ${CMAKE_CURRENT_BINARY_DIR}/doc-embedding-run)
add_custom_command(OUTPUT ${docrun}/embedding.c
  COMMAND ${CMAKE_COMMAND} -DDOC=${PROJECT_SOURCE_DIR}/doc/embedding.md
          -DOUT=${docrun} -P ${CMAKE_CURRENT_SOURCE_DIR}/embedding.cmake
  DEPENDS ${PROJECT_SOURCE_DIR}/doc/embedding.md
          ${CMAKE_CURRENT_SOURCE_DIR}/embedding.cmake VERBATIM)
set_source_files_properties(${docrun}/embedding.c PROPERTIES
  HEADER_FILE_ONLY ON)
if(NOT WIN32)
  find_package(Threads)
endif()
if(WIN32 OR Threads_FOUND)
  add_executable(swashm-embedding embedding_main.c ${docrun}/embedding.c)
  set_target_properties(swashm-embedding PROPERTIES
    C_STANDARD 99 C_STANDARD_REQUIRED ON C_EXTENSIONS ON)
  target_include_directories(swashm-embedding PRIVATE ${docrun})
  target_compile_options(swashm-embedding PRIVATE ${apiflags})
  target_link_libraries(swashm-embedding PRIVATE swashm::swashm)
  if(NOT WIN32)
    target_link_libraries(swashm-embedding PRIVATE Threads::Threads)
  endif()
  add_test(NAME doc-embedding-run COMMAND swashm-embedding)
endif()

include(${CMAKE_CURRENT_SOURCE_DIR}/specfiles.cmake)
find_program(SWASHM_WAST2JSON NAMES wast2json DOC "wabt's wast2json")
# The second converter (M9, §9.2): wasm-tools json-from-wast converts the
# files wast2json cannot, and 3.0's typed references exactly, where
# wast2json types (elem (i32.const 0) $f) funcref, not (ref func).
find_program(SWASHM_WASM_TOOLS NAMES wasm-tools
             DOC "wasm-tools, the converter of SWASHM_WASM_TOOLS_FILES")
# The spec3 files wasm-tools converts, relative to the tree: the seven
# wast2json fails on, and every file whose features.inc rows need
# FUNCREFS or EXCEPTIONS by name. binary needs them only through
# SWASHM_F_V3 (all of 3.0's binary changes) and stays with wast2json:
# its modules are binary or quoted text, with no text typed references
# for wast2json to mistype (design §9.2). No other file moves, so the
# files spec3 ran before M9 keep their conversions and digests.
# tests/wast/types/ and, from M10, tests/wast/eh/ are wasm-tools' too.
# M11: gc/, whose 17 files wast2json cannot convert (§11.8), and from it
# tests/wast/gc/ (specfiles.cmake); ref_null and type-rec were already.
# A tree configured before M11 caches the earlier defaults of this,
# SWASHM_SPEC_EXCLUDE and SWASHM_SPEC_MODES, which would leave gc/ to
# wast2json (stubs) or out: an earlier default is replaced by M11's,
# and any other value kept.
function(swashm_m10default var old)
  if(DEFINED CACHE{${var}} AND "$CACHE{${var}}" STREQUAL "${old}")
    unset(${var} CACHE)
  endif()
endfunction()
swashm_m10default(SWASHM_WASM_TOOLS_FILES
  "^(annotations|ref_null|type-canon|type-equivalence|type-rec|br_if|br_on_non_null|br_on_null|br_table|bulk-memory/table-sub|call_ref|elem|exports|func|imports|instance|linking|local_init|local_tee|ref|ref_as_non_null|ref_is_null|return_call_ref|select|table|unreached-invalid|unreached-valid)\\.wast$|^exceptions/")
swashm_m10default(SWASHM_SPEC_EXCLUDE "^gc/")
swashm_m10default(SWASHM_SPEC_MODES
  "plain;chunk1;chunk7;chunk1000;reenter;alloc;canon")
swashm_m10default(SWASHM_SPEC_MODES             # and before gcstops
  "plain;chunk1;chunk7;chunk1000;reenter;alloc;canon;stress")
set(SWASHM_WASM_TOOLS_FILES
    "^(annotations|ref_null|type-canon|type-equivalence|type-rec|br_if|br_on_non_null|br_on_null|br_table|bulk-memory/table-sub|call_ref|elem|exports|func|imports|instance|linking|local_init|local_tee|ref|ref_as_non_null|ref_is_null|return_call_ref|select|table|unreached-invalid|unreached-valid)\\.wast$|^exceptions/|^gc/"
    CACHE STRING "Regex of spec3 .wast paths that wasm-tools converts (M9)")
set(SWASHM_SPEC2_DIR "${PROJECT_SOURCE_DIR}/ref/spec-2.0/test/core"
    CACHE PATH "Wasm 2.0 .wast tree (empty: no 2.0 spec tests)")
set(SWASHM_SPEC3_DIR "${PROJECT_SOURCE_DIR}/ref/spec-3.0/test/core"
    CACHE PATH "Wasm 3.0 .wast tree (empty: no 3.0 spec tests)")
# Empty from M11: gc/ converts (wasm-tools) and runs, or exits 77 while
# features.inc says GC is missing. A build tree configured before M11
# keeps its cached "^gc/": reconfigure with -DSWASHM_SPEC_EXCLUDE=.
set(SWASHM_SPEC_EXCLUDE ""
    CACHE STRING "Regex of .wast paths, relative to the tree, to leave out")
set(SWASHM_SPEC2_JSON_DIR ""
    CACHE PATH "Pre-converted 2.0 JSON tree, used instead of SWASHM_SPEC2_DIR")
set(SWASHM_SPEC3_JSON_DIR ""
    CACHE PATH "Pre-converted 3.0 JSON tree, used instead of SWASHM_SPEC3_DIR")
set(SWASHM_WAST_JSON_DIR ""
    CACHE PATH "Pre-converted tests/wast JSON tree, used instead of converting")
set(SWASHM_SPEC2_DIGESTS "${CMAKE_CURRENT_SOURCE_DIR}"
    CACHE PATH "Directory of the spec suites' reference digests (empty: none)")
set(SWASHM_SPEC_MODES
    "plain;chunk1;chunk7;chunk1000;reenter;alloc;canon;stress;gcstops"
    CACHE STRING
    "Runner modes, a suite each: plain chunkN reenter alloc canon census stress gcstops")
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

# "wasm-tools VERSION" for the CONVERTER names (§9.2), or empty when
# SWASHM_WASM_TOOLS is not found
function(swashm_wasm_tools_version out)
  set(name "")
  if(SWASHM_WASM_TOOLS)
    execute_process(COMMAND "${SWASHM_WASM_TOOLS}" --version
                    OUTPUT_VARIABLE v ERROR_QUIET)
    string(REGEX MATCH "wasm-tools [0-9.]+" name "${v}")
  endif()
  set(${out} "${name}" PARENT_SCOPE)
endfunction()

# Spec test timeouts, in seconds: a file's tests, and a whole suite's
# digest runs. Under an emulator (rat's qemu-ppc) everything runs some
# hundred times slower, and M6's 10^6-deep tail recursion with --chunk 1
# (tests/wast/tailcall.wast) took 300 s per file and 341 s per digest
# in a Debug build there, so the limits are four times as long.
# The debug digests inspect at every 3rd event, every 17th under an
# emulator: the views cost in proportion (wast-tailcall's 79 s at every
# event, 21 s at every 4th, on the M4 in Debug), and spec3's at every
# event took 593 s of 600 on the ubuntu VM in GCC Debug and timed out on
# ppc32. The suspend digests suspend at every 13th site that may, every
# 73rd under an emulator: a suspension reads the views twice, in the
# hook and suspended, and walks the stack more, so they take as long as
# the debug digests (spec2 19 s against 20 s, spec3 44 s against 44 s,
# on the M4 in Debug). Primes, so a loop's sites take turns being
# inspected.
set(swashm_spectimeout 300)
set(swashm_digesttimeout 600)
set(swashm_debugevery 3)
set(swashm_debugsuspend 13)
if(CMAKE_CROSSCOMPILING_EMULATOR)
  set(swashm_spectimeout 1200)
  set(swashm_digesttimeout 2400)
  set(swashm_debugevery 17)
  set(swashm_debugsuspend 73)
endif()

# One converted file's tests: the suite's own, then one per mode, each
# with SWASHM_SPEC_ARGS. The plain and census modes run the build with
# the test hooks. swashm's own scripts, the wast suite, are its
# regression tests, spec2 passes completely since M3, and spec3 every
# file whose features have landed since M6, so in all three a swap or a
# message mismatch fails (M4: zero --strict-text mismatches).
# Arguments after ARGS go to the runner after SWASHM_SPEC_ARGS; modes
# after SKIP get no test (a script's ";; runner skips:" lines, and
# gcstops for one that reads its fuel: swashm_runner_readsfuel).
function(swashm_add_spec_test suite stem level json)
  cmake_parse_arguments(PARSE_ARGV 4 opt "" "" "ARGS;SKIP")
  set(specargs ${swashm_specargs})
  if(suite MATCHES "^(wast|spec2|spec3)$")
    list(APPEND specargs --strict-text --strict-swaps)
  endif()
  list(APPEND specargs ${opt_ARGS})
  add_test(NAME "${suite}/${stem}"
           COMMAND swashm-spectest --level "${level}" ${specargs}
                   "${json}")
  set_tests_properties("${suite}/${stem}" PROPERTIES
    LABELS "spec;${suite}" SKIP_RETURN_CODE 77 TIMEOUT ${swashm_spectimeout})
  foreach(mode IN LISTS SWASHM_SPEC_MODES)
    if(mode IN_LIST opt_SKIP)
      continue()
    endif()
    set(runner swashm-spectest)
    if(mode MATCHES "^chunk([0-9]+)$")
      set(args --chunk ${CMAKE_MATCH_1})
    elseif(mode MATCHES "^(plain|census)$")
      set(args --${mode})
      set(runner swashm-spectest-test)
    elseif(mode STREQUAL "stress")
      # M11: GC stress (swashm_Test.gcstress), for the GC files alone:
      # spec3's gc/ and tests/wast/gc/ (§11.8). M12: stress mode 1, a
      # major collection at every allocation (at fewer in a long
      # script), as "stress"; mode 2, a minor one, as "stress2"; and for
      # tests/wast/gc/ mode 3, every write barrier overflowing, as
      # "stress3".
      if(NOT stem MATCHES "^gc/")
        continue()
      endif()
      set(levels 1 2)
      if(suite STREQUAL "wast")
        list(APPEND levels 3)
      endif()
      foreach(n IN LISTS levels)
        if("stress${n}" IN_LIST opt_SKIP)
          continue()                # ";; runner skips: stress3"
        endif()
        set(name "${suite}-stress/${stem}")
        if(NOT n EQUAL 1)
          set(name "${suite}-stress${n}/${stem}")
        endif()
        add_test(NAME "${name}"
                 COMMAND swashm-spectest-test --level "${level}" ${specargs}
                         --gcstress ${n} "${json}")
        string(REGEX REPLACE "/.*" "" lab "${name}")
        set_tests_properties("${name}" PROPERTIES
          LABELS "spec;${lab}" SKIP_RETURN_CODE 77
          TIMEOUT ${swashm_spectimeout})
      endforeach()
      continue()
    elseif(mode STREQUAL "gcstops")
      # A stop at every charge, and a collection at every stop: a major
      # one, as "gcstops"; a minor one, "gcstops2"; and the exception
      # heap's, "gcstops3"; for the files with GC or exceptions
      if(NOT stem MATCHES "^(gc|exceptions|eh)/")
        continue()
      endif()
      foreach(n 1 2 3)
        set(name "${suite}-gcstops${n}")
        string(REGEX REPLACE "1$" "" name "${name}")
        if("gcstops${n}" IN_LIST opt_SKIP)
          continue()
        endif()
        add_test(NAME "${name}/${stem}"
                 COMMAND swashm-spectest-test --level "${level}" ${specargs}
                         --gcstops ${n} "${json}")
        set_tests_properties("${name}/${stem}" PROPERTIES
          LABELS "spec;${name}" SKIP_RETURN_CODE 77
          TIMEOUT ${swashm_digesttimeout})
      endforeach()
      continue()
    elseif(mode MATCHES "^(reenter|alloc|canon)$")
      set(args --${mode})
    else()
      message(FATAL_ERROR "swashm: unknown SWASHM_SPEC_MODES entry: ${mode}")
    endif()
    add_test(NAME "${suite}-${mode}/${stem}"
             COMMAND ${runner} --level "${level}" ${specargs} ${args}
                     "${json}")
    set_tests_properties("${suite}-${mode}/${stem}" PROPERTIES
      LABELS "spec;${suite}-${mode}" SKIP_RETURN_CODE 77
      TIMEOUT ${swashm_spectimeout})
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

# The G-modes and G-det tests (§9.2, §9.7) over a whole suite, each one
# runner process over every file given, with --strict-text and
# --strict-swaps (M4: zero mismatches): spec2, spec3 (from M6, its
# files whose features have landed; the others exit 77 and print no
# digest line) and tests/wast in groups of the same runner lines
# (swashm_wast_digests). For spec2, when the tree has its 148 files,
# the M3 count too, 52,893 commands, all passed. spec3 has no count
# until M10: its reference digests pin each running file's commands.
#   SPEC-strict-text      the plain run, SPEC spec2 or spec3 (wast's are
#                         its per-file tests)
#   NAME-digest           --digest, writing NAME.digest in the build
#                         tree: spec2.digest and spec3.digest are the
#                         files G-det compares between hosts
#   NAME-digest-MODE      the same digest from --plain, --chunk 1, 7 and
#                         1000, --reenter, --alloc, --alloc32 (--alloc
#                         reserving as on 32-bit hosts) and --reenter
#                         --chunk 7, which must change nothing observable, fuel
#                         included (digest.cmake); every action starts in
#                         --reenter's trampoline, which grants the whole
#                         budget before its nested call, so reenter-chunk7
#                         runs only start functions chunked (spectest.cpp);
#                         the wast groups, wast-STEM, also run --reenter
#                         --debug-suspend, whose fuel stops the trampoline
#                         passes on from its nested call (M16)
#   SPEC-canon-digest     --canon's, SPEC-canon.digest, and
#   SPEC-canon-digest-plain
#                         --canon --plain's, which must equal it: under
#                         CANONNAN the NaN bits are exact too
#   SPEC-digest-ref, SPEC-canon-digest-ref
#                         SPEC.digest and SPEC-canon.digest against the
#                         committed ones in SWASHM_SPEC2_DIGESTS (tests/),
#                         so that a change in the fuel schedule, in a
#                         trap message or in a NaN's bits fails even when
#                         every mode and host agree; only for the whole
#                         tree (spec2's 148 files, spec3's 258 with
#                         gc/, M11), and when converting, only with the
#                         converters and versions the reference names,
#                         spec3 wast2json's and wasm-tools' (M9; a
#                         pre-converted tree is taken to be from them, as
#                         tools/remote/pack.sh makes on the same machine)
# Arguments after ARGS go to every run (a wast script's runner lines);
# with TESTLIB, every run is swashm-spectest-test's (";; runner digests:
# test", M10), so --plain's runner makes the reference too; CONVERTER
# is "wast2json VERSION" when this build converts the suite, "wast2json
# VERSION, wasm-tools VERSION" when wasm-tools converted some of its
# files (swashm_digest_ref_ok).
function(swashm_add_spec_digests name level jsons)
  cmake_parse_arguments(PARSE_ARGV 3 opt "TESTLIB" "CONVERTER" "ARGS")
  if(NOT name MATCHES "^(spec2|spec3|wast)(-|$)")
    return()
  endif()
  list(LENGTH jsons n)
  set(strict --level "${level}" ${swashm_specargs} --strict-text
             --strict-swaps ${opt_ARGS})
  set(spec 0)                       # spec2 or spec3: canon and references
  set(whole 0)                      # the whole tree, for the references
  if(name STREQUAL "spec3")
    set(spec 1)
    if(n EQUAL 258)
      set(whole 1)
    else()
      message(STATUS "swashm: ${name}: ${n} files, not 258: no reference "
                     "digest tests")
    endif()
  elseif(name STREQUAL "spec2")
    set(spec 1)
    if(n EQUAL 148)
      set(whole 1)
      list(APPEND strict --expect-commands 52893 --expect-passed 52893)
    else()
      message(WARNING "swashm: ${name}: ${n} files, not 148: the digest "
                      "and strict-text tests run without the M3 count, "
                      "and with no reference digest tests")
    endif()
  endif()
  if("--load" IN_LIST swashm_specargs OR n EQUAL 0)
    return()
  endif()
  list(JOIN jsons "\n" text)
  set(list "${CMAKE_CURRENT_BINARY_DIR}/${name}.files")
  file(WRITE "${list}" "${text}\n")
  list(JOIN strict " " args)

  if(spec)
    add_test(NAME ${name}-strict-text
             COMMAND swashm-spectest ${strict} ${jsons})
    set_tests_properties(${name}-strict-text PROPERTIES
      LABELS "spec;${name}-strict-text" TIMEOUT ${swashm_digesttimeout})
  endif()

  set(script ${CMAKE_CURRENT_SOURCE_DIR}/digest.cmake)
  set(out ${CMAKE_CURRENT_BINARY_DIR}/${name})
  set(base swashm-spectest)
  if(opt_TESTLIB)
    set(base swashm-spectest-test)
  endif()
  add_test(NAME ${name}-digest
    COMMAND ${CMAKE_COMMAND} -DRUNNER=$<TARGET_FILE:${base}>
            "-DARGS=${args}" -DFILES=${list} -DOUT=${out}.digest
            -P ${script})
  set_tests_properties(${name}-digest PROPERTIES
    LABELS "spec;${name}-digest" TIMEOUT ${swashm_digesttimeout}
    FIXTURES_SETUP ${name}-digest
    SKIP_REGULAR_EXPRESSION "exited[\n ]+77")   # CMake wraps long lines

  set(modes plain chunk1 chunk7 chunk1000 reenter alloc alloc32
            reenter-chunk7 debug suspend)
  set(margs "--plain" "--chunk 1" "--chunk 7" "--chunk 1000" "--reenter"
            "--alloc" "--alloc32" "--reenter --chunk 7"
            "--debug-every ${swashm_debugevery}"
            "--debug-suspend ${swashm_debugsuspend}")
  if(name MATCHES "^wast-")
    list(APPEND modes reenter-suspend)
    list(APPEND margs "--reenter --debug-suspend ${swashm_debugsuspend}")
  endif()
  if(NOT opt_TESTLIB)               # else the modes above count them
    list(APPEND modes paid paid-chunk1 paid-reenter)
    list(APPEND margs " " "--chunk 1" "--reenter")
  endif()
  foreach(mode IN LISTS modes)
    list(FIND modes ${mode} i)
    list(GET margs ${i} marg)
    set(runner ${base})
    if(mode MATCHES "^(plain|debug|suspend|reenter-suspend|paid.*)$")
      set(runner swashm-spectest-test)      # the stack's check, the steps'
    endif()
    add_test(NAME ${name}-digest-${mode}
      COMMAND ${CMAKE_COMMAND} -DRUNNER=$<TARGET_FILE:${runner}>
              "-DARGS=${args} ${marg}" -DFILES=${list}
              -DOUT=${out}-${mode}.digest -DREF=${out}.digest
              -P ${script})
    set_tests_properties(${name}-digest-${mode} PROPERTIES
      LABELS "spec;${name}-${mode};${name}-digest"
      TIMEOUT ${swashm_digesttimeout} FIXTURES_REQUIRED ${name}-digest
      SKIP_REGULAR_EXPRESSION "exited[\n ]+77")
  endforeach()
  if(NOT spec)
    return()
  endif()

  add_test(NAME ${name}-canon-digest
    COMMAND ${CMAKE_COMMAND} -DRUNNER=$<TARGET_FILE:swashm-spectest>
            "-DARGS=${args} --canon" -DFILES=${list}
            -DOUT=${out}-canon.digest -P ${script})
  set_tests_properties(${name}-canon-digest PROPERTIES
    LABELS "spec;${name}-canon;${name}-digest" TIMEOUT ${swashm_digesttimeout}
    FIXTURES_SETUP ${name}-canon-digest)
  add_test(NAME ${name}-canon-digest-plain
    COMMAND ${CMAKE_COMMAND} -DRUNNER=$<TARGET_FILE:swashm-spectest-test>
            "-DARGS=${args} --canon --plain" -DFILES=${list}
            -DOUT=${out}-canon-plain.digest -DREF=${out}-canon.digest
            -P ${script})
  set_tests_properties(${name}-canon-digest-plain PROPERTIES
    LABELS "spec;${name}-canon;${name}-plain;${name}-digest" TIMEOUT 600
    FIXTURES_REQUIRED ${name}-canon-digest)

  # The committed references, made by the converter their comments name
  if(SWASHM_SPEC2_DIGESTS STREQUAL "" OR NOT whole)
    return()
  endif()
  foreach(kind digest canon-digest)
    string(REPLACE "-digest" "" stem "${name}-${kind}")
    set(ref "${SWASHM_SPEC2_DIGESTS}/${stem}.digest")
    if(NOT EXISTS "${ref}")
      message(WARNING "swashm: ${ref} not found: no ${name}-${kind}-ref")
      continue()
    endif()
    # Quoted: an unset opt_CONVERTER, a pre-converted tree, is empty
    swashm_digest_ref_ok("${ref}" "${opt_CONVERTER}" ok made)
    if(NOT ok)
      message(STATUS "swashm: ${name}: converted by ${opt_CONVERTER}, "
                     "not ${made}: no ${name}-${kind}-ref")
      continue()
    endif()
    add_test(NAME ${name}-${kind}-ref
      COMMAND ${CMAKE_COMMAND} -DOUT=${CMAKE_CURRENT_BINARY_DIR}/${stem}.digest
              -DREF=${ref} -P ${script})
    set_tests_properties(${name}-${kind}-ref PROPERTIES
      LABELS "spec;${name}-digest" FIXTURES_REQUIRED ${name}-${kind})
  endforeach()
endfunction()

# The wast suite's digest groups (swashm_add_spec_digests): the scripts
# without runner arguments as "wast", and each with them as wast-STEM,
# leaving out any script that skips one of the digests' modes; a script
# with ";; runner digests: test" is a group of its own on the test
# runner (swashm_runner_testdigests). files holds five entries a script
# (swashm_wast_entry): its stem, its JSON path, its runner arguments and
# skipped modes, each ","-joined, or "-" for none, and 1 or 0 for the
# test runner.
macro(swashm_wast_entry var stem json extra skips testlib)
  set(_e "${extra}")
  set(_s "${skips}")
  string(REPLACE ";" "," _e "${_e}")
  string(REPLACE ";" "," _s "${_s}")
  if(_e STREQUAL "")
    set(_e -)
  endif()
  if(_s STREQUAL "")
    set(_s -)
  endif()
  list(APPEND ${var} "${stem}" "${json}" "${_e}" "${_s}" "${testlib}")
endmacro()

function(swashm_wast_digests level files converter)
  set(conv "")                      # never an empty value (CMP0174)
  if(NOT converter STREQUAL "")
    set(conv CONVERTER "${converter}")
  endif()
  set(plain "")
  set(dmodes plain chunk1 chunk7 chunk1000 reenter alloc debug suspend)
  list(LENGTH files n)
  set(i 0)
  while(i LESS n)
    math(EXPR j "${i}+1")
    math(EXPR k "${i}+2")
    math(EXPR l "${i}+3")
    math(EXPR t "${i}+4")
    list(GET files ${i} stem)
    list(GET files ${j} json)
    list(GET files ${k} extra)
    list(GET files ${l} skips)
    list(GET files ${t} testlib)
    math(EXPR i "${i}+5")
    string(REPLACE "," ";" extra "${extra}")
    string(REPLACE "," ";" skips "${skips}")
    list(REMOVE_ITEM extra -)
    list(REMOVE_ITEM skips -)
    set(out 0)
    foreach(m IN LISTS skips)
      if(m IN_LIST dmodes)
        set(out 1)
      endif()
    endforeach()
    set(test "")
    if(testlib)
      set(test TESTLIB)
    endif()
    if(out)
      continue()
    elseif(extra STREQUAL "" AND NOT testlib)
      list(APPEND plain "${json}")
    else()
      string(REPLACE "/" "-" group "wast-${stem}")
      swashm_add_spec_digests(${group} "${level}" "${json}" ${conv} ${test}
                              ARGS ${extra})
    endif()
  endwhile()
  swashm_add_spec_digests(wast "${level}" "${plain}" ${conv})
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
  execute_process(COMMAND "${SWASHM_WAST2JSON}" --version
                  OUTPUT_VARIABLE version OUTPUT_STRIP_TRAILING_WHITESPACE
                  ERROR_QUIET)
  set(converter "wast2json ${version}")
  swashm_wasm_tools_version(wtversion)
  swashm_spec_files("${dir}" .wast wasts)
  set(jsons "")
  set(top "")
  set(wastfiles "")
  set(nwt 0)                        # files for wasm-tools
  foreach(rel IN LISTS wasts)
    if(NOT SWASHM_SPEC_EXCLUDE STREQUAL "" AND
       rel MATCHES "${SWASHM_SPEC_EXCLUDE}")
      continue()
    endif()
    string(REGEX REPLACE "\\.wast$" "" stem "${rel}")
    # Mirror the tree: wast2json names modules after the JSON file, and
    # 3.0 has both memory_grow.wast and multi-memory/memory_grow.wast.
    set(json "${CMAKE_CURRENT_BINARY_DIR}/${name}/${stem}.json")
    # wasm-tools converts the spec3 files of SWASHM_WASM_TOOLS_FILES and
    # tests/wast's types/ and eh/ (specfiles.cmake)
    swashm_wasm_tools_file("${name}" "${rel}" "${SWASHM_WASM_TOOLS_FILES}"
                           wt)
    # A script of swashm's own may ask for runner arguments, such as
    # --fuel, with lines ";; runner: ARGS"; editing them reconfigures.
    # One that asks for --level 3.0 is converted at that level (M6).
    set(extra "")
    set(skips "")
    set(fileflags "${flags}")
    if(name STREQUAL "wast")
      swashm_runner_args("${dir}/${rel}" extra)
      if(extra MATCHES "(^|;)--level;3\\.0(;|$)")
        swashm_wast2json_flags(3.0 fileflags)
      endif()
    endif()
    if(wt)
      # wasm-tools has no feature flags: it converts all of 3.0. Without
      # it, wasmtools.cmake writes a stub that the runner skips (77).
      math(EXPR nwt "${nwt} + 1")
      set(tool "")
      if(SWASHM_WASM_TOOLS)
        set(tool "${SWASHM_WASM_TOOLS}")
      endif()
      add_custom_command(
        OUTPUT "${json}"
        COMMAND "${CMAKE_COMMAND}" "-DWASM_TOOLS=${tool}"
                "-DSRC=${dir}/${rel}" "-DOUT=${json}"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/wasmtools.cmake"
        DEPENDS "${dir}/${rel}" "${CMAKE_CURRENT_SOURCE_DIR}/wasmtools.cmake"
                ${tool}
        COMMENT "wasm-tools ${name}/${rel}"
        VERBATIM)
    else()
      add_custom_command(
        OUTPUT "${json}"
        COMMAND "${CMAKE_COMMAND}" "-DWAST2JSON=${SWASHM_WAST2JSON}"
                "-DFLAGS=${fileflags}" "-DSRC=${dir}/${rel}" "-DOUT=${json}"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/wast2json.cmake"
        DEPENDS "${dir}/${rel}" "${CMAKE_CURRENT_SOURCE_DIR}/wast2json.cmake"
                "${SWASHM_WAST2JSON}"
        COMMENT "wast2json ${name}/${rel}"
        VERBATIM)
    endif()
    list(APPEND jsons "${json}")
    if(NOT rel MATCHES "/")
      list(APPEND top "${json}")
    endif()
    if(name STREQUAL "wast")
      set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
                   "${dir}/${rel}")
      swashm_runner_skips("${dir}/${rel}" skips)
      swashm_runner_readsfuel("${dir}/${rel}" readsfuel)
      if(readsfuel)
        list(APPEND skips gcstops)
      endif()
      swashm_runner_testdigests("${dir}/${rel}" testlib)
      swashm_wast_entry(wastfiles "${stem}" "${json}" "${extra}" "${skips}"
                        ${testlib})
    endif()
    swashm_add_spec_test(${name} "${stem}" "${level}" "${json}"
                         ARGS ${extra} SKIP ${skips})
  endforeach()
  add_custom_target(swashm-${name}-json ALL DEPENDS ${jsons})
  swashm_add_spec_count(${name} "${level}" "${top}")
  # A suite converted by both names both; with wasm-tools missing, its
  # files are stubs and the suite is wast2json's alone, another set of
  # conversions, which no reference digest names (§9.2)
  if(nwt GREATER 0 AND SWASHM_WASM_TOOLS)
    message(STATUS "swashm: ${name}: ${nwt} files by ${wtversion}")
    string(APPEND converter ", ${wtversion}")
  elseif(nwt GREATER 0)
    message(STATUS "swashm: ${name}: wasm-tools not found: ${nwt} files "
                   "are skip stubs")
  endif()
  if(name STREQUAL "wast")
    swashm_wast_digests("${level}" "${wastfiles}" "${converter}")
  else()
    swashm_add_spec_digests(${name} "${level}" "${jsons}"
                            CONVERTER "${converter}")
  endif()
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
  set(all "")
  set(wastfiles "")
  foreach(rel IN LISTS jsons)
    if(NOT SWASHM_SPEC_EXCLUDE STREQUAL "" AND
       rel MATCHES "${SWASHM_SPEC_EXCLUDE}")
      continue()
    endif()
    string(REGEX REPLACE "\\.json$" "" stem "${rel}")
    set(extra "")
    set(skips "")
    if(name STREQUAL "wast")
      set(wast "${CMAKE_CURRENT_SOURCE_DIR}/wast/${stem}.wast")
      if(EXISTS "${wast}")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
                     "${wast}")
      endif()
      swashm_runner_args("${wast}" extra)
      swashm_runner_skips("${wast}" skips)
      swashm_runner_readsfuel("${wast}" readsfuel)
      if(readsfuel)
        list(APPEND skips gcstops)
      endif()
      swashm_runner_testdigests("${wast}" testlib)
      swashm_wast_entry(wastfiles "${stem}" "${dir}/${rel}" "${extra}"
                        "${skips}" ${testlib})
    endif()
    swashm_add_spec_test(${name} "${stem}" "${level}" "${dir}/${rel}"
                         ARGS ${extra} SKIP ${skips})
    list(APPEND all "${dir}/${rel}")
    if(NOT rel MATCHES "/")
      list(APPEND top "${dir}/${rel}")
    endif()
  endforeach()
  swashm_add_spec_count(${name} "${level}" "${top}")
  if(name STREQUAL "wast")
    swashm_wast_digests("${level}" "${wastfiles}" "")
  else()
    swashm_add_spec_digests(${name} "${level}" "${all}")
  endif()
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

  # The test runner fails a command that did more work than its fuel can
  # have paid for (§9.5): with 0 steps a unit, any that does much.
  set(json "${jsondir}/steps.json")
  set(args --level 3.0 --steps 0 "${json}")
  add_test(NAME runner/steps-unpaid COMMAND swashm-spectest-test ${args})
  set_tests_properties(runner/steps-unpaid PROPERTIES
    LABELS runner WILL_FAIL TRUE)
  add_test(NAME runner/steps-unpaid-report
           COMMAND swashm-spectest-test ${args})
  set_tests_properties(runner/steps-unpaid-report PROPERTIES
    LABELS runner
    PASS_REGULAR_EXPRESSION ": unpaid: steps [0-9]+ of 8192, fuel [0-9]+")
endfunction()

# Every file unrunnable, a swashm_skip stub (wast2json.cmake's), so 0
# commands: the --expect miss must fail the run (exit 1). A 77 would be
# Skipped, which ctest does not count as a pass under WILL_FAIL; the
# report checks that the failure is the miss, not a usage or I/O error
# (exit 2), which WILL_FAIL alone would also pass.
set(stub "${CMAKE_CURRENT_BINARY_DIR}/unrunnable.json")
file(WRITE "${stub}" "{\"source_filename\": \"unrunnable.wast\", "
                     "\"commands\": [], \"swashm_skip\": \"a stub\"}\n")
add_test(NAME runner/expect-unrunnable
         COMMAND swashm-spectest --expect-commands 1 "${stub}")
set_tests_properties(runner/expect-unrunnable PROPERTIES
  LABELS runner WILL_FAIL TRUE SKIP_RETURN_CODE 77)
add_test(NAME runner/expect-unrunnable-report
         COMMAND swashm-spectest --expect-commands 1 "${stub}")
set_tests_properties(runner/expect-unrunnable-report PROPERTIES
  LABELS runner
  PASS_REGULAR_EXPRESSION
    "unrunnable 1 errors 0 [^\n]*\ntotal: expected 1 commands, got 0\n"
  FAIL_REGULAR_EXPRESSION "error:|usage:")

# specfiles.cmake's helpers themselves, and wasmtools.cmake
set(wt "")
if(SWASHM_WASM_TOOLS)
  set(wt "${SWASHM_WASM_TOOLS}")
endif()
add_test(NAME runner/specfiles
         COMMAND ${CMAKE_COMMAND} "-DWORK=${CMAKE_CURRENT_BINARY_DIR}"
                 "-DWASM_TOOLS=${wt}"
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
# The converted spec3 tree too (M6): tail calls and extended constants
# reach the seeds and G-oom only through it.
if(NOT SWASHM_SPEC3_JSON_DIR STREQUAL "")
  set(seeddir3 "${SWASHM_SPEC3_JSON_DIR}")
elseif(SWASHM_WAST2JSON AND IS_DIRECTORY "${SWASHM_SPEC3_DIR}")
  set(seeddir3 "${CMAKE_CURRENT_BINARY_DIR}/spec3")
else()
  set(seeddir3 "")
endif()
foreach(t load json verify run resume stack oom chaos diff api eh gc debug)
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
  if(NOT SWASHM_FUZZ AND t STREQUAL "eh")
    add_test(NAME fuzz-regress/fuzz_eh-order COMMAND swashm-replay-eh
             ${regress}/m10-order-1 ${regress}/m10-order-2)
    set_tests_properties(fuzz-regress/fuzz_eh-order PROPERTIES
      LABELS fuzz-regress)
  endif()
  if(t MATCHES "^(load|json)$" AND NOT seeddir STREQUAL "")
    add_test(NAME fuzz-seeds/fuzz_${t} COMMAND swashm-replay-${t} ${seeddir})
    set_tests_properties(fuzz-seeds/fuzz_${t} PROPERTIES
      LABELS fuzz-seeds TIMEOUT 600)
  endif()
  if(t MATCHES "^(load|json)$" AND NOT seeddir3 STREQUAL "")
    add_test(NAME fuzz-seeds/spec3/fuzz_${t}
             COMMAND swashm-replay-${t} ${seeddir3})
    set_tests_properties(fuzz-seeds/spec3/fuzz_${t} PROPERTIES
      LABELS fuzz-seeds TIMEOUT 600)
  endif()
endforeach()

# G-oom (§9.7, owner fuzz): fuzz_oom sweeps every module of the
# converted spec2 and spec3 trees and of tests/wast, failing each
# allocation of load, instantiate and calls in turn (fuzz/fuzz_oom.cpp),
# the spec3 modules under the default features, so with tail calls and
# extended constants (M6), multi-memory and memory64 (M7) and typed
# function references (M9). Not under an emulator: the sweep takes over
# 30 minutes per suite in QEMU (rat's ppc32, M4 gate), and G-oom is
# judged on native trees.
if(NOT seeddir STREQUAL "" AND NOT CMAKE_CROSSCOMPILING_EMULATOR)
  add_test(NAME gate-oom/spec2 COMMAND swashm-replay-oom ${seeddir})
  set_tests_properties(gate-oom/spec2 PROPERTIES
    LABELS gate-oom TIMEOUT 1800)
endif()
if(NOT seeddir3 STREQUAL "" AND NOT CMAKE_CROSSCOMPILING_EMULATOR)
  add_test(NAME gate-oom/spec3 COMMAND swashm-replay-oom ${seeddir3})
  set_tests_properties(gate-oom/spec3 PROPERTIES
    LABELS gate-oom TIMEOUT 1800)
endif()
if(NOT SWASHM_WAST_JSON_DIR STREQUAL "")
  set(oomwast "${SWASHM_WAST_JSON_DIR}")
elseif(SWASHM_WAST2JSON)
  set(oomwast "${CMAKE_CURRENT_BINARY_DIR}/wast")
else()
  set(oomwast "")
endif()
if(NOT oomwast STREQUAL "" AND NOT CMAKE_CROSSCOMPILING_EMULATOR)
  add_test(NAME gate-oom/wast COMMAND swashm-replay-oom ${oomwast})
  set_tests_properties(gate-oom/wast PROPERTIES
    LABELS gate-oom TIMEOUT 1800)
endif()

# smith's SIMD census (owner smith): in the 1500 modules of smith -n
# 1500, plain and with config.diff, every 0xfd opcode at least 8 times,
# so no SIMD operation is starved of the oracles (M3 round 1).
add_executable(swashm-smith ${fuzzdir}/smith.cpp)
target_compile_definitions(swashm-smith PRIVATE SMITH_MAIN)
swashm_flags(swashm-smith)
add_test(NAME smith-census COMMAND swashm-smith -c 8 1500)
add_test(NAME smith-census-diff COMMAND swashm-smith -d -c 8 1500)
# M6 smith: with the 3.0 features (-x), also return_call,
# return_call_indirect, extended constants, peer imports and, with -r,
# tail call prologues and prologues calling through a table, the peer
# and a host, each at least 8 times (with -r in 2000 modules: the
# prologue's choices leave one SIMD opcode at 7 in 1500).
add_test(NAME smith-census-m6 COMMAND swashm-smith -x -c 8 1500)
add_test(NAME smith-census-m6-diff COMMAND swashm-smith -x -d -c 8 1500)
add_test(NAME smith-census-m6-recurse COMMAND swashm-smith -x -r -c 8 2000)
# M7 smith: with multi-memory and memory64 too (-y), each scalar and
# SIMD memory access naming a memory 1+ and on an i64 memory, memory.*
# with indexes and i64 operands, table64's operations, segments and
# memory imports (smith_mem.cpp's memcensus), each at least 8 times, in
# 3000 modules: M7's choices spread the 1500's thinner.
add_test(NAME smith-census-m7 COMMAND swashm-smith -y -c 8 3000)
add_test(NAME smith-census-m7-diff COMMAND swashm-smith -y -d -c 8 3000)
add_test(NAME smith-census-m7-recurse COMMAND swashm-smith -y -r -c 8 3000)
# M8 relaxed: with relaxed SIMD too (-z), its 20 opcodes at least 8 times
# each (config.diff: the 14 that alias 2.0's; fuzz/smith_simd.cpp).
add_test(NAME smith-census-m8 COMMAND swashm-smith -z -c 8 3000)
add_test(NAME smith-census-m8-diff COMMAND swashm-smith -z -d -c 8 3000)
add_test(NAME smith-census-m8-recurse COMMAND swashm-smith -z -r -c 8 3000)
# M9 smith: with typed function references too (-w, M8's included), the
# five new instructions, declared subtypes, explicit rec groups and
# non-null locals (smith_refs.cpp), each at least 8 times in 3000
# modules; with -r, the instructions counted in the prologues alone,
# since no body runs, and prologues through call_ref. No -d: wasm3,
# config.diff's oracle, has no typed references.
add_test(NAME smith-census-m9 COMMAND swashm-smith -w -c 8 3000)
add_test(NAME smith-census-m9-recurse COMMAND swashm-smith -w -r -c 8 3000)
# M10 tests: with exceptions too (-v, M9's included), smith_exn.cpp's
# census: throw, throw_ref, try_table, each clause kind and ref.is_null
# of an exnref in code that may run, and modules with exnref locals,
# globals, tables and params, defined tags, each kind of tag import and
# each exception host, each at least 8 times in 3000 modules; with -r,
# the module items alone, since no body runs. No -d, as for M9.
add_test(NAME smith-census-m10 COMMAND swashm-smith -v -c 8 3000)
add_test(NAME smith-census-m10-recurse COMMAND swashm-smith -v -r -c 8 3000)
# M11 tests: with GC too (-u, M10's included), smith_gc.cpp's census:
# each 0xFB instruction and ref.eq in code that may run, and modules
# with declared GC subtypes, allocating GC globals, GC tables and
# segments with allocating items, each at least 8 times in 3000
# modules; with -r, the module items alone. No -d, as for M9.
add_test(NAME smith-census-m11 COMMAND swashm-smith -u -c 8 3000)
add_test(NAME smith-census-m11-recurse COMMAND swashm-smith -u -r -c 8 3000)
# The review of 2026-12-23: with smith's own later features too (-g, M11's
# included), smith_rec.cpp's census: calls, tail calls, blocks, throws
# and catch clauses at function types that name the GC types, and modules
# with each way they come to be there, smith_shape.cpp's shapes and
# smith_wrap.cpp's wraps, each at least 8 times in 4000 modules; with -r,
# the module items, the shapes and the wraps. No -d, as for M9.
add_test(NAME smith-census-more COMMAND swashm-smith -g -c 8 4000)
add_test(NAME smith-census-more-recurse COMMAND swashm-smith -g -r -c 8 4000)
set_tests_properties(smith-census smith-census-diff smith-census-m6
  smith-census-m6-diff smith-census-m6-recurse smith-census-m7
  smith-census-m7-diff smith-census-m7-recurse smith-census-m8
  smith-census-m8-diff smith-census-m8-recurse smith-census-m9
  smith-census-m9-recurse smith-census-m10 smith-census-m10-recurse
  smith-census-m11 smith-census-m11-recurse smith-census-more
  smith-census-more-recurse
  PROPERTIES
  LABELS fuzz-regress)

# swashm against V8 (fuzz/v8diff.cpp, v8diff.mjs), a few seconds of it. Any
# seeds must agree. Of these, half have SMITH_RECFUNCS and half have
# SMITH_SHAPES. 0.5.0 fails 256 of the 1,700, its local.tee fault alone 17,
# and each fault made up for the review of 2026-12-23 at least one, unless
# V8 can't show it (§9.5). A change to smith or v8diff.cpp makes other
# modules of them, which may miss a fault: then pick them again, with old
# faults put back in copies of the library. Count by going on with the seed
# after each one at which the script says that the program ended.
# --single-threaded keeps V8 to one core, and is no slower here.
add_executable(swashm-v8diff ${fuzzdir}/v8diff.cpp)
target_link_libraries(swashm-v8diff PRIVATE swashm-testlib)
swashm_flags(swashm-v8diff)
find_program(SWASHM_NODE NAMES node DOC "node, for the comparison with V8")
set(nov8 "node not found")
if(CMAKE_CROSSCOMPILING)
  set(nov8 "a cross build")
elseif(SWASHM_NODE)
  execute_process(COMMAND "${SWASHM_NODE}" ${fuzzdir}/v8diff.mjs --probe
    RESULT_VARIABLE rc OUTPUT_VARIABLE nov8 ERROR_VARIABLE nov8
    OUTPUT_STRIP_TRAILING_WHITESPACE)
  if(rc EQUAL 0)
    set(nov8 "")
  elseif(nov8 STREQUAL "")
    set(nov8 "${SWASHM_NODE} failed (${rc})")
  endif()
endif()
if(nov8 STREQUAL "")
  add_test(NAME v8diff COMMAND "${SWASHM_NODE}" --single-threaded
           ${fuzzdir}/v8diff.mjs $<TARGET_FILE:swashm-v8diff> 300 1700)
  set_tests_properties(v8diff PROPERTIES LABELS fuzz-regress TIMEOUT 600)
else()
  message(STATUS "swashm: ${nov8}: no comparison with V8 (v8diff)")
endif()

# fuzz/corpus keeps up with smith's input format (owner fuzz, M6): the
# digest of the modules smith makes from the corpus of every target on
# smith, as fuzz/corpusdigest.cpp describes, against fuzz/corpus.digest.
add_executable(swashm-corpusdigest ${fuzzdir}/corpusdigest.cpp)
swashm_flags(swashm-corpusdigest)
add_test(NAME fuzz-corpus-digest
         COMMAND swashm-corpusdigest ${fuzzdir}/corpus
                 ${fuzzdir}/corpus.digest)
set_tests_properties(fuzz-corpus-digest PROPERTIES LABELS fuzz-regress)
add_test(NAME fuzz-regress-m7
         COMMAND swashm-corpusdigest -7 ${fuzzdir}/regress)
set_tests_properties(fuzz-regress-m7 PROPERTIES LABELS fuzz-regress)
add_test(NAME fuzz-regress-m8
         COMMAND swashm-corpusdigest -8 ${fuzzdir}/regress)
set_tests_properties(fuzz-regress-m8 PROPERTIES LABELS fuzz-regress)
add_test(NAME fuzz-regress-lead
         COMMAND swashm-corpusdigest -l ${fuzzdir}/regress)
set_tests_properties(fuzz-regress-lead PROPERTIES LABELS fuzz-regress)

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

# The remote matrix scripts' own tests (owner remote): matrix.sh,
# stop.sh and report.sh against a stub host.sh on this machine. A POSIX
# sh and ps are needed, so not on Windows.
if(NOT WIN32)
  add_test(NAME remote/selftest
           COMMAND sh ${PROJECT_SOURCE_DIR}/tools/remote/selftest.sh
                   ${CMAKE_CURRENT_BINARY_DIR}/remote-selftest)
  set_tests_properties(remote/selftest PROPERTIES
    LABELS remote TIMEOUT 600)
endif()
