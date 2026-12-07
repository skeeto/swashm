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
#   gate-frames-ppc32-O2   as gate-frames-O2, cross-compiled likewise
#   gate-frames-i686-O2
#   gate-dispatch          dispatch.cmake: run()'s indirect branches at
#                          -O2 within 2% of dispatch-baselines.txt,
#                          and no call in zeroslots()
#   gate-dispatch-pe64     the same on mingw GCC cross-compiled objects,
#   gate-dispatch-pe32     when x86_64- and i686-w64-mingw32-g++ exist
#   gate-harden            harden.cmake: at most 10 harden sites in src/
#   gate-verifier-size     verifiersize.cmake: the verifier part of
#                          verify.cpp, "// The verifier" up to
#                          "// The linker", at most 600 lines (§6.13)
#   gate-interfaces        interfaces.cmake: every cross-file prototype
#                          in defs.cpp is named in design §12.3
#   gate-static-selftest   gateselftest.cmake: those three fail on
#                          fixtures past their limits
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

  # clang also checks frames on 32-bit targets, where 64-bit values take
  # register pairs and their temporaries the most stack: ppc32 (the
  # worst, found late on rat.local) and i686; at -O2 too, where v128
  # temporaries inlined into run() once spilled there (M3). A custom
  # command, not an object library, since CMake adds -arch on Apple,
  # which a foreign --target refuses. Compile only, so no sysroot is
  # needed; a clang without the target gets no test.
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
      execute_process(
        COMMAND ${CMAKE_CXX_COMPILER} --target=${triple} -c ${probe}
                -o ${CMAKE_CURRENT_BINARY_DIR}/crossprobe-${name}.o
        RESULT_VARIABLE rc OUTPUT_QUIET ERROR_QUIET)
      if(NOT rc EQUAL 0)
        message(STATUS "swashm: no clang ${triple}, no gate-frames-${name}")
        continue()
      endif()
      foreach(lim "O0;3840" "O2;512")
        list(GET lim 0 level)
        list(GET lim 1 runmax)
        set(flags --target=${triple} -std=c++20 ${SWASHM_BASEFLAGS} ${extra}
                  -${level} -fstack-usage)
        set(obj ${CMAKE_CURRENT_BINARY_DIR}/gate-${name}-${level}.o)
        add_custom_command(OUTPUT ${obj}
          COMMAND ${CMAKE_CXX_COMPILER} ${flags} -c
                  ${PROJECT_SOURCE_DIR}/src/swashm.cpp -o ${obj}
          DEPENDS ${gatedeps} VERBATIM)
        add_custom_target(swashm-gate-${name}-${level} ALL DEPENDS ${obj})
        add_test(NAME gate-frames-${name}-${level}
          COMMAND ${CMAKE_COMMAND} -DOBJ=${obj} -DRUNMAX=${runmax}
                  -DMAX=3840 ${stackusage})
        set_tests_properties(gate-frames-${name}-${level}
                             PROPERTIES LABELS gate)
      endforeach()
    endforeach()
  endif()

  add_test(NAME gate-harden
    COMMAND ${CMAKE_COMMAND} "-DSRC=${PROJECT_SOURCE_DIR}/src" -DMAX=10
            -P ${CMAKE_CURRENT_SOURCE_DIR}/harden.cmake)
  add_test(NAME gate-verifier-size
    COMMAND ${CMAKE_COMMAND} "-DFILE=${PROJECT_SOURCE_DIR}/src/verify.cpp"
            -DMAX=600 -P ${CMAKE_CURRENT_SOURCE_DIR}/verifiersize.cmake)
  add_test(NAME gate-interfaces
    COMMAND ${CMAKE_COMMAND} "-DDEFS=${PROJECT_SOURCE_DIR}/src/defs.cpp"
            "-DDESIGN=${PROJECT_SOURCE_DIR}/doc/design.md"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/interfaces.cmake)
  add_test(NAME gate-static-selftest
    COMMAND ${CMAKE_COMMAND} "-DDIR=${CMAKE_CURRENT_BINARY_DIR}/gatefixtures"
            "-DTOOLS=${CMAKE_CURRENT_SOURCE_DIR}"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/gateselftest.cmake)
  set_tests_properties(gate-harden gate-verifier-size gate-interfaces
                       gate-static-selftest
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

  # mingw GCC once collapsed run()'s dispatch to one indirect branch on
  # PE (M3: inlined v128 constants in the shared goto block), which only
  # Windows hosts saw. Where the cross compilers exist, check it here.
  file(GLOB gatedeps ${PROJECT_SOURCE_DIR}/src/*.cpp
                     ${PROJECT_SOURCE_DIR}/src/*.inc
                     ${PROJECT_SOURCE_DIR}/swashm.h)
  foreach(cross "pe64;x86_64-w64-mingw32;"
                "pe32;i686-w64-mingw32;-msse2 -mfpmath=sse")
    list(GET cross 0 name)
    list(GET cross 1 triple)
    list(GET cross 2 extra)
    separate_arguments(extra)
    find_program(SWASHM_${name}_CXX ${triple}-g++)
    find_program(SWASHM_${name}_OBJDUMP ${triple}-objdump)
    if(NOT SWASHM_${name}_CXX OR NOT SWASHM_${name}_OBJDUMP)
      continue()
    endif()
    execute_process(COMMAND ${SWASHM_${name}_CXX} -dumpversion
                    OUTPUT_VARIABLE version OUTPUT_STRIP_TRAILING_WHITESPACE)
    string(REGEX MATCH "^[0-9]+" major "${version}")
    set(obj ${CMAKE_CURRENT_BINARY_DIR}/gate-dispatch-${name}.o)
    add_custom_command(OUTPUT ${obj}
      COMMAND ${SWASHM_${name}_CXX} -std=c++20 ${SWASHM_BASEFLAGS} ${extra}
              -O2 -c ${PROJECT_SOURCE_DIR}/src/swashm.cpp -o ${obj}
      DEPENDS ${gatedeps} VERBATIM)
    add_custom_target(swashm-gate-dispatch-${name} ALL DEPENDS ${obj})
    add_test(NAME gate-dispatch-${name}
      COMMAND ${CMAKE_COMMAND} "-DOBJDUMP=${SWASHM_${name}_OBJDUMP}"
              -DOBJ=${obj} -DCOMPILER=GNU-${major}
              "-DBASELINES=${CMAKE_CURRENT_SOURCE_DIR}/dispatch-baselines.txt"
              -P ${CMAKE_CURRENT_SOURCE_DIR}/dispatch.cmake)
    set_tests_properties(gate-dispatch-${name} PROPERTIES LABELS gate)
  endforeach()
endif()
