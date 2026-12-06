# bench/CMakeLists.txt: the benchmarks (§10), with SWASHM_BENCH
#
#   swashm-bench       bench/swashm-bench.cpp on swashm::swashm, through
#                      swashm.h alone: load, instantiate, run(n), print
#                      the checksum and times
#   swashm-bench-test  the same on swashm-testlib (SWASHM_TESTS only),
#                      for --plain
#   bench/<kernel>     with SWASHM_TESTS, a CTest per kernel: the smoke
#                      n of bench/kernels/kernels.txt, checked against
#                      its native checksum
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
  file(STRINGS kernels/kernels.txt swashm_kernels REGEX "^[a-z]")
  foreach(line IN LISTS swashm_kernels)
    string(REGEX REPLACE "[ \t]+" ";" fields "${line}")
    list(GET fields 0 kernel)
    list(GET fields 3 n)
    list(GET fields 4 checksum)
    add_test(NAME bench/${kernel}
             COMMAND swashm-bench --expect ${checksum}
                     ${CMAKE_CURRENT_SOURCE_DIR}/kernels/${kernel}.wasm ${n})
    set_tests_properties(bench/${kernel} PROPERTIES
      LABELS bench TIMEOUT 60)
  endforeach()
  add_test(NAME bench/nostore
           COMMAND ${CMAKE_COMMAND} -DEXPECT=1
                   "-DCMD=$<TARGET_FILE:swashm-bench>;--region;64;${CMAKE_CURRENT_SOURCE_DIR}/kernels/fib.wasm;1"
                   -P ${CMAKE_CURRENT_SOURCE_DIR}/expectexit.cmake)
  set_tests_properties(bench/nostore PROPERTIES LABELS bench TIMEOUT 60)
endif()
