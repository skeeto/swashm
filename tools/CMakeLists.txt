# tools/CMakeLists.txt: the static gates (§9.4); swashm-run later (M4)
#
# Added when SWASHM_TOOLS or SWASHM_TESTS is on. The gates are CTests,
# labeled "gate", so they exist with SWASHM_TESTS, whatever SWASHM_TOOLS
# says; swashm-run (M4) goes after them under SWASHM_TOOLS alone. The
# gate objects compile swashm.cpp at -O2 and at -O0 with the mandatory
# flags alone (no sanitizer, no -Og, no SWASHM_CHECKED) and -fstack-usage,
# whatever the build type:
#   gate-symbols           symcheck.cmake on libswashm.a as configured
#   gate-symbols-O0        symcheck.cmake on the -O0 object, where vague
#                          linkage shows
#   gate-symbols-selftest  symcheck.cmake fails on symfixture.cpp, which
#                          holds one of each violation, and names each
#   gate-frames-O2         stackusage.cmake: run() <= 512 B, every frame
#                          <= 3840 B
#   gate-frames-O0         stackusage.cmake: run() and every frame
#                          <= 3840 B
#   gate-frames-ppc32-O0   the same, clang only, cross-compiled for
#   gate-frames-i686-O0    powerpc-linux-gnu and i686-linux-gnu
#   gate-dispatch          dispatch.cmake: run()'s indirect branches at
#                          -O2 within 2% of dispatch-baselines.txt,
#                          and no call in zeroslots()
#   gate-harden            harden.cmake: at most 10 harden sites in src/
#   gate-verifier-size     verifiersize.cmake: the verifier part of
#                          verify.cpp, "// The verifier" up to
#                          "// The linker", at most 600 lines (§6.13)
#   gate-static-selftest   gateselftest.cmake: both of those fail one
#                          past their limits, on fixtures
#   gate-dispatch-selftest dispatchselftest.cmake: dispatch.cmake reads
#                          canned objdump output of each toolchain right
# 3840 B keeps every frame clear of stack probes on Windows: mingw GCC
# probes frames of 4000 B and more (CHECK_STACK_LIMIT), and Win64 adds
# 32 B of shadow space to the frames other hosts measure.
#
# This is free and unencumbered software released into the public domain.

if(SWASHM_TESTS)
  foreach(level O2 O0)
    add_library(swashm-gate-${level} OBJECT
      ${PROJECT_SOURCE_DIR}/src/swashm.cpp)
    set_target_properties(swashm-gate-${level} PROPERTIES
      CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
    target_compile_options(swashm-gate-${level} PRIVATE
      ${SWASHM_BASEFLAGS} -${level} -fstack-usage)
  endforeach()
  add_library(swashm-symfixture OBJECT symfixture.cpp)
  set_target_properties(swashm-symfixture PROPERTIES
    CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
  target_compile_options(swashm-symfixture PRIVATE ${SWASHM_BASEFLAGS} -O2)

  if(APPLE)
    set(symformat darwin)
  else()
    set(symformat sysv)
  endif()
  set(symcheck -P ${CMAKE_CURRENT_SOURCE_DIR}/symcheck.cmake)
  add_test(NAME gate-symbols
    COMMAND ${CMAKE_COMMAND} "-DNM=${CMAKE_NM}" -DFORMAT=${symformat}
            "-DLIB=$<TARGET_FILE:swashm>" ${symcheck})
  add_test(NAME gate-symbols-O0
    COMMAND ${CMAKE_COMMAND} "-DNM=${CMAKE_NM}" -DFORMAT=${symformat}
            "-DLIB=$<TARGET_OBJECTS:swashm-gate-O0>" ${symcheck})
  add_test(NAME gate-symbols-selftest
    COMMAND ${CMAKE_COMMAND} "-DNM=${CMAKE_NM}" -DFORMAT=${symformat}
            "-DLIB=$<TARGET_OBJECTS:swashm-symfixture>"
            "-DSYMCHECK=${CMAKE_CURRENT_SOURCE_DIR}/symcheck.cmake"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/symselftest.cmake)

  set(stackusage -P ${CMAKE_CURRENT_SOURCE_DIR}/stackusage.cmake)
  add_test(NAME gate-frames-O2
    COMMAND ${CMAKE_COMMAND} "-DOBJ=$<TARGET_OBJECTS:swashm-gate-O2>"
            -DRUNMAX=512 -DMAX=3840 ${stackusage})
  add_test(NAME gate-frames-O0
    COMMAND ${CMAKE_COMMAND} "-DOBJ=$<TARGET_OBJECTS:swashm-gate-O0>"
            -DRUNMAX=3840 -DMAX=3840 ${stackusage})
  set_tests_properties(gate-symbols gate-symbols-O0 gate-symbols-selftest
                       gate-frames-O2 gate-frames-O0 PROPERTIES LABELS gate)
  set_tests_properties(gate-frames-O2 gate-frames-O0 PROPERTIES
    SKIP_REGULAR_EXPRESSION "stackusage: skipped")

  # clang also checks -O0 frames on 32-bit targets, where 64-bit values
  # take register pairs and their temporaries the most stack: ppc32 (the
  # worst, found late on rat.local) and i686. A custom command, not an
  # object library, since CMake adds -arch on Apple, which a foreign
  # --target refuses. Compile only, so no sysroot is needed; a clang
  # without the target gets no test.
  if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    file(GLOB gatedeps ${PROJECT_SOURCE_DIR}/src/*.cpp
                       ${PROJECT_SOURCE_DIR}/src/*.inc
                       ${PROJECT_SOURCE_DIR}/swashm.h)
    set(probe ${CMAKE_CURRENT_BINARY_DIR}/crossprobe.cpp)
    file(WRITE ${probe} "int f(long long x) { return (int)x; }\n")
    foreach(cross "ppc32;powerpc-linux-gnu;"
                  "i686;i686-linux-gnu;-msse2 -mfpmath=sse")
      list(GET cross 0 name)
      list(GET cross 1 triple)
      list(GET cross 2 extra)
      separate_arguments(extra)
      set(flags --target=${triple} -std=c++20 ${SWASHM_BASEFLAGS} ${extra}
                -O0 -fstack-usage)
      execute_process(
        COMMAND ${CMAKE_CXX_COMPILER} --target=${triple} -c ${probe}
                -o ${CMAKE_CURRENT_BINARY_DIR}/crossprobe-${name}.o
        RESULT_VARIABLE rc OUTPUT_QUIET ERROR_QUIET)
      if(NOT rc EQUAL 0)
        message(STATUS "swashm: no clang ${triple}, no gate-frames-${name}-O0")
        continue()
      endif()
      set(obj ${CMAKE_CURRENT_BINARY_DIR}/gate-${name}-O0.o)
      add_custom_command(OUTPUT ${obj}
        COMMAND ${CMAKE_CXX_COMPILER} ${flags} -c
                ${PROJECT_SOURCE_DIR}/src/swashm.cpp -o ${obj}
        DEPENDS ${gatedeps} VERBATIM)
      add_custom_target(swashm-gate-${name}-O0 ALL DEPENDS ${obj})
      add_test(NAME gate-frames-${name}-O0
        COMMAND ${CMAKE_COMMAND} -DOBJ=${obj} -DRUNMAX=3840 -DMAX=3840
                ${stackusage})
      set_tests_properties(gate-frames-${name}-O0 PROPERTIES LABELS gate)
    endforeach()
  endif()

  add_test(NAME gate-harden
    COMMAND ${CMAKE_COMMAND} "-DSRC=${PROJECT_SOURCE_DIR}/src" -DMAX=10
            -P ${CMAKE_CURRENT_SOURCE_DIR}/harden.cmake)
  add_test(NAME gate-verifier-size
    COMMAND ${CMAKE_COMMAND} "-DFILE=${PROJECT_SOURCE_DIR}/src/verify.cpp"
            -DMAX=600 -P ${CMAKE_CURRENT_SOURCE_DIR}/verifiersize.cmake)
  add_test(NAME gate-static-selftest
    COMMAND ${CMAKE_COMMAND} "-DDIR=${CMAKE_CURRENT_BINARY_DIR}/gatefixtures"
            "-DTOOLS=${CMAKE_CURRENT_SOURCE_DIR}"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/gateselftest.cmake)
  set_tests_properties(gate-harden gate-verifier-size gate-static-selftest
                       PROPERTIES LABELS gate)

  add_test(NAME gate-dispatch-selftest
    COMMAND ${CMAKE_COMMAND}
            "-DDISPATCH=${CMAKE_CURRENT_SOURCE_DIR}/dispatch.cmake"
            "-DWORK=${CMAKE_CURRENT_BINARY_DIR}"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/dispatchselftest.cmake)
  set_tests_properties(gate-dispatch-selftest PROPERTIES LABELS gate)

  if(CMAKE_OBJDUMP)
    string(REGEX MATCH "^[0-9]+" swashm_major "${CMAKE_CXX_COMPILER_VERSION}")
    add_test(NAME gate-dispatch
      COMMAND ${CMAKE_COMMAND} "-DOBJDUMP=${CMAKE_OBJDUMP}"
              "-DOBJ=$<TARGET_OBJECTS:swashm-gate-O2>"
              "-DCOMPILER=${CMAKE_CXX_COMPILER_ID}-${swashm_major}"
              "-DBASELINES=${CMAKE_CURRENT_SOURCE_DIR}/dispatch-baselines.txt"
              -P ${CMAKE_CURRENT_SOURCE_DIR}/dispatch.cmake)
    set_tests_properties(gate-dispatch PROPERTIES LABELS gate)
  else()
    message(STATUS "swashm: no objdump, gate-dispatch disabled")
  endif()
endif()
