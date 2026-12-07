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

if(SWASHM_TESTS)
  # Empty since M3 merged simd and simdx: an internal trap on a kernel
  # is a failure. A later feature-gated kernel goes here until it runs.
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
endif()
