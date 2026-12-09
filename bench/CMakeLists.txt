# bench/CMakeLists.txt: the benchmarks (§10), with SWASHM_BENCH
#
#   swashm-bench       bench/swashm-bench.cpp on swashm::swashm, through
#                      swashm.h alone: load, instantiate, run(n), print
#                      the checksum and times
#   swashm-bench-test  the same on swashm-testlib (SWASHM_TESTS only),
#                      for --plain
#   bench/<kernel>     with SWASHM_TESTS, a CTest per kernel: the smoke
#                      n of bench/kernels/kernels.txt, checked against
#                      its native checksum. A kernel named in
#                      swashm_bench_pending runs with --skip-internal,
#                      so that the internal trap its pending feature
#                      translates to is a skip (77), not a failure
#   bench/nostore      with SWASHM_TESTS, a store region too small for
#                      swashm_newstore must fail with status 1 (once 77,
#                      a skip, while execution was a stub)
#   bench/loads        with SWASHM_TESTS, --loads 3 loads exactly three
#                      times (run.py times kernels with --loads 1)
#   swashm-bigwasm     bench/bigwasm.cpp: large modules merged from
#                      fuzz/smith.cpp's, for load throughput
#   swashm-big         big.wasm in this directory: design §10.1's
#                      "big", 20,000 functions and 10 MB at bigwasm's
#                      fixed seed, generated, never committed (not in
#                      all: run.py --load makes its own)
#   bench/big          with SWASHM_TESTS on 64-bit hosts, generate
#                      big.wasm (bench/big-generate, at test time, so
#                      cross builds work) and swashm-bench --load-only
#                      loads it
#   bench/usage        with SWASHM_TESTS, swashm-bench's usage text
#   swashm-vshare      with SWASHM_TESTS on 64-bit POSIX hosts,
#                      bench/vshare.cpp as bench/vshare.py builds it;
#                      bench/vshare-* check its exit status: 0 when
#                      every module loads, 1 when one does not
#   swashm-wintime     with SWASHM_TESTS on Windows, bench/wintime.c;
#                      bench/wintime-* check that a malformed CPU is a
#                      usage error (2) and that a good one runs
#   bench/run.py       with SWASHM_TESTS and uv, run.py --self-test:
#                      its verdicts and build-tree check on made-up
#                      data, and the bench sources' 80 columns
#
# bench/kernels/ holds the prebuilt .wasm kernels, and bench/run.py, run
# with uv, is the harness.
#
# This is free and unencumbered software released into the public domain.

add_executable(swashm-bench swashm-bench.cpp)
set(swashm_bench_targets swashm-bench)
target_link_libraries(swashm-bench PRIVATE swashm::swashm)
if(TARGET swashm-testlib)
  add_executable(swashm-bench-test swashm-bench.cpp)
  target_link_libraries(swashm-bench-test PRIVATE swashm-testlib)
  list(APPEND swashm_bench_targets swashm-bench-test)
endif()
foreach(t IN LISTS swashm_bench_targets)
  swashm_flags(${t})
  if(SWASHM_HAVE_NOSTDLIBXX)
    target_link_options(${t} PRIVATE -nostdlib++)
  endif()
endforeach()

# smith's generator is C++20 on its own base, with statics only the fuzz
# harness uses.
add_executable(swashm-bigwasm bigwasm.cpp)
swashm_flags(swashm-bigwasm)
target_compile_options(swashm-bigwasm PRIVATE -Wno-unused-function)
add_custom_command(OUTPUT big.wasm
  COMMAND swashm-bigwasm 20000 ${CMAKE_CURRENT_BINARY_DIR}/big.wasm
  DEPENDS swashm-bigwasm
  COMMENT "Generating bench/big.wasm (10 MB)")
add_custom_target(swashm-big DEPENDS big.wasm)

if(SWASHM_TESTS)
  # Empty from M3, when simd and simdx merged: an internal trap on a
  # kernel is a failure. A later feature-gated kernel goes here until it
  # runs, since swashm-bench --skip-internal also skips a MALFORMED load
  # (tailcall was, on M6's smith branch, until tail calls merged).
  set(swashm_bench_pending)
  file(STRINGS kernels/kernels.txt swashm_kernels REGEX "^[a-z]")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
               kernels/kernels.txt)
  foreach(line IN LISTS swashm_kernels)
    string(REGEX REPLACE "[ \t]+" ";" fields "${line}")
    list(GET fields 0 kernel)
    list(GET fields 3 n)
    list(GET fields 4 checksum)
    set(skip)
    if(kernel IN_LIST swashm_bench_pending)
      set(skip --skip-internal)
    endif()
    add_test(NAME bench/${kernel}
             COMMAND swashm-bench ${skip} --expect ${checksum}
                     ${CMAKE_CURRENT_SOURCE_DIR}/kernels/${kernel}.wasm ${n})
    set_tests_properties(bench/${kernel} PROPERTIES
      LABELS bench TIMEOUT 60 SKIP_RETURN_CODE 77)
  endforeach()
  add_test(NAME bench/nostore
           COMMAND ${CMAKE_COMMAND} -DEXPECT=1
                   "-DCMD=$<TARGET_FILE:swashm-bench>;--region;64;${CMAKE_CURRENT_SOURCE_DIR}/kernels/fib.wasm;1"
                   -P ${CMAKE_CURRENT_SOURCE_DIR}/expectexit.cmake)
  set_tests_properties(bench/nostore PROPERTIES LABELS bench TIMEOUT 60)
  # PASS_REGULAR_EXPRESSION overrides the exit status, so the checksum
  # is in the pattern too.
  add_test(NAME bench/loads
           COMMAND swashm-bench --loads 3
                   ${CMAKE_CURRENT_SOURCE_DIR}/kernels/fib.wasm 20)
  set_tests_properties(bench/loads PROPERTIES LABELS bench TIMEOUT 60
    PASS_REGULAR_EXPRESSION "mean of 3 loads\\).*checksum: 6765")
  # 32-bit hosts: swashm-bench's 256 MiB arena is short of the 640 MiB
  # that swashm_load's perm bound asks for a 10 MB module.
  if(CMAKE_SIZEOF_VOID_P EQUAL 8)
    add_test(NAME bench/big-generate
             COMMAND swashm-bigwasm 20000
                     ${CMAKE_CURRENT_BINARY_DIR}/big-test.wasm)
    add_test(NAME bench/big
             COMMAND swashm-bench --load-only
                     ${CMAKE_CURRENT_BINARY_DIR}/big-test.wasm)
    set_tests_properties(bench/big-generate PROPERTIES
      LABELS bench TIMEOUT 120 FIXTURES_SETUP swashm_big)
    set_tests_properties(bench/big PROPERTIES
      LABELS bench TIMEOUT 120 FIXTURES_REQUIRED swashm_big)
  endif()
  add_test(NAME bench/usage COMMAND swashm-bench)
  set_tests_properties(bench/usage PROPERTIES LABELS bench TIMEOUT 60
    PASS_REGULAR_EXPRESSION "--loads L    load exactly L times \\(default")

  # vshare.cpp includes the unity build itself; its timer is POSIX's,
  # and its 2 GiB of arenas need a 64-bit host.
  if(NOT WIN32 AND CMAKE_SIZEOF_VOID_P EQUAL 8)
    add_executable(swashm-vshare vshare.cpp)
    set_target_properties(swashm-vshare PROPERTIES
      CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
    target_include_directories(swashm-vshare PRIVATE ${PROJECT_SOURCE_DIR})
    target_compile_options(swashm-vshare PRIVATE -O2 -fno-exceptions
      -fno-rtti -fno-threadsafe-statics -ffp-contract=off -fno-math-errno
      -w)
    set(k ${CMAKE_CURRENT_SOURCE_DIR}/kernels)
    add_test(NAME bench/vshare-load
             COMMAND ${CMAKE_COMMAND} -DEXPECT=0
                     "-DCMD=$<TARGET_FILE:swashm-vshare>;1;${k}/fib.wasm"
                     -P ${CMAKE_CURRENT_SOURCE_DIR}/expectexit.cmake)
    # kernels.txt is not a module: the load fails, and so does vshare,
    # after timing fib.
    add_test(NAME bench/vshare-loadfail
             COMMAND ${CMAKE_COMMAND} -DEXPECT=1
                     "-DCMD=$<TARGET_FILE:swashm-vshare>;1;${k}/kernels.txt;${k}/fib.wasm"
                     -P ${CMAKE_CURRENT_SOURCE_DIR}/expectexit.cmake)
    set_tests_properties(bench/vshare-load bench/vshare-loadfail
      PROPERTIES LABELS bench TIMEOUT 60)
  endif()

  if(WIN32)
    enable_language(C)
    add_executable(swashm-wintime wintime.c)
    set(wt $<TARGET_FILE:swashm-wintime>)
    set(fib $<TARGET_FILE:swashm-bench>;${CMAKE_CURRENT_SOURCE_DIR}/kernels/fib.wasm;1)
    foreach(cpu 4294967298 2. 1a 0x 64)
      add_test(NAME bench/wintime-${cpu}
               COMMAND ${CMAKE_COMMAND} -DEXPECT=2 "-DCMD=${wt};${cpu};${fib}"
                       -P ${CMAKE_CURRENT_SOURCE_DIR}/expectexit.cmake)
      set_tests_properties(bench/wintime-${cpu} PROPERTIES
        LABELS bench TIMEOUT 60)
    endforeach()
    add_test(NAME bench/wintime-0 COMMAND swashm-wintime 0 ${fib})
    set_tests_properties(bench/wintime-0 PROPERTIES LABELS bench TIMEOUT 60
      PASS_REGULAR_EXPRESSION "checksum: 1[\r\n].*wintime: [0-9.]+ [0-9.]+ 0")
  endif()

  find_program(SWASHM_UV uv)
  if(SWASHM_UV)
    add_test(NAME bench/run.py
             COMMAND ${SWASHM_UV} run --no-project python
                     ${CMAKE_CURRENT_SOURCE_DIR}/run.py --self-test)
    set_tests_properties(bench/run.py PROPERTIES LABELS bench TIMEOUT 120)
  endif()
endif()
