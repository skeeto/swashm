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
#   gate-dispatch          dispatch.cmake: run()'s indirect branches at
#                          -O2, and no call in zeroslots()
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

  if(CMAKE_OBJDUMP)
    add_test(NAME gate-dispatch
      COMMAND ${CMAKE_COMMAND} "-DOBJDUMP=${CMAKE_OBJDUMP}"
              "-DOBJ=$<TARGET_OBJECTS:swashm-gate-O2>"
              -P ${CMAKE_CURRENT_SOURCE_DIR}/dispatch.cmake)
    set_tests_properties(gate-dispatch PROPERTIES LABELS gate)
  else()
    message(STATUS "swashm: no objdump, gate-dispatch disabled")
  endif()
endif()
