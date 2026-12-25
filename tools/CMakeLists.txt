# tools/CMakeLists.txt: the static gates (§9.4) and swashm-run (M4)
#
# Added when SWASHM_TOOLS or SWASHM_TESTS is on. The gates are CTests,
# labeled "gate", so they exist with SWASHM_TESTS, whatever SWASHM_TOOLS
# says; swashm-run follows them under SWASHM_TOOLS alone. The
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
#                          <= 3840 B (8 KiB when the tree's own
#                          compiler is 32-bit ARM GCC, §7.7)
#   gate-frames-test-O0    the same on an -O0 SWASHM_TEST object, whose
#                          checked slot operands cost frame: run()
#                          and every frame <= 16 KiB, so 32 reentries
#                          fit in Windows' 1 MiB main stack (the
#                          CRT-free test runner)
#   gate-frames-ppc32-O0   the same, clang only, cross-compiled for
#   gate-frames-i686-O0    powerpc-linux-gnu and i686-linux-gnu
#   gate-frames-ppc32-O2   as gate-frames-O2, cross-compiled likewise
#   gate-frames-i686-O2
#   gate-frames-armhf-O0   armhf GCC, when arm-linux-gnueabihf-g++ or
#   gate-frames-armhf-O2   arm-linux-musleabihf-g++ exists: run() and
#                          every frame <= 8 KiB at -O0, its own limit
#                          (§7.7), and as gate-frames-O2 at -O2
#   gate-arm32probe        the probe that gives a tree whose own
#   gate-arm32probe-native compiler is 32-bit ARM GCC the armhf -O0
#                          limit takes armhf GCC, and a GNU tree's
#                          own compiler exactly when it is 32-bit ARM
#   gate-dispatch         dispatch.cmake: run()'s indirect branches at
#                          -O2 within 2% of dispatch-baselines.txt,
#                          and no call in zeroslots()
#   gate-dispatch-O0       the same of the -O0 object, on AArch64 alone,
#                          where run() dispatches on its own at -O0
#   gate-dispatch-pe64     the same on mingw GCC cross-compiled objects,
#   gate-dispatch-pe32     when x86_64- and i686-w64-mingw32-g++ exist
#   gate-avx-pe64          widevec.cmake: the same GCC with AVX stores no
#                          32-byte vector on its 16-byte aligned stack
#   gate-dispatch-x64      the same, clang only, cross-compiled for
#                          x86_64-linux-gnu (its spill count)
#   gate-debug-arm64       the library compiles with the Debug flags for
#                          AArch64, when aarch64-linux-gnu-g++ or
#                          aarch64-linux-musl-g++ exists: the latter, GCC
#                          14 from Homebrew, is older than our own trees'
#   gate-apple-debug       tests/api.c on the library, both compiled by
#   gate-apple-release     Apple clang with the Debug and Release flags,
#                          on a Mac whose tree uses another compiler
#   gate-harden            harden.cmake: at most 10 harden sites in src/
#   gate-verifier-size     verifiersize.cmake: the verifier part of
#                          verify.cpp, "// The verifier" up to
#                          "// The linker", at most 700 lines (§6.13)
#   gate-interfaces        interfaces.cmake: every cross-file prototype
#                          in defs.cpp is named in design §12.3
#   gate-design            designfiles.cmake: design §1.1, §9.3 and §9.5
#                          name every test, gate and fuzz source, unit
#                          fragment and fuzz target, and the design
#                          gives spectest.cpp's digest constants
#   gate-design-code       designcode.cmake: the versions, listings and
#                          records that the design shares with the code,
#                          and the CMake version of every script
#   gate-static-selftest   gateselftest.cmake: those five fail on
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
  add_library(swashm-gate-test-O0 OBJECT
    ${PROJECT_SOURCE_DIR}/src/swashm.cpp)
  set_target_properties(swashm-gate-test-O0 PROPERTIES
    CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
  target_compile_options(swashm-gate-test-O0 PRIVATE
    ${SWASHM_BASEFLAGS} -O0 -DSWASHM_TEST -fstack-usage)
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

  # A tree whose own compiler is armhf GCC, native or cross, takes the
  # armhf -O0 limit below (§7.7), as gate-frames-armhf-O0 does, or its
  # gate-frames-O0 fails on the frame that gate passes. The probe
  # compiles only for 32-bit ARM (__arm__; AArch64 defines it not).
  # gate-arm32probe checks that it tells the two apart: the armhf GCC,
  # where one exists, takes it, and a GNU tree's own compiler takes it
  # exactly when that tree got the armhf limit.
  set(armhfO0 8192)
  set(frameO0 3840)
  set(arm32src "#if !defined(__arm__)
#  error not 32-bit ARM
#endif
int main(void) { return 0; }
")
  set(arm32probe ${CMAKE_CURRENT_BINARY_DIR}/arm32probe.cpp)
  file(WRITE ${arm32probe} "${arm32src}")
  if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
    check_cxx_source_compiles("${arm32src}" SWASHM_GNU_ARM32)
    if(SWASHM_GNU_ARM32)
      set(frameO0 ${armhfO0})
    endif()
    add_test(NAME gate-arm32probe-native
      COMMAND ${CMAKE_CXX_COMPILER} -fsyntax-only ${arm32probe})
    if(NOT SWASHM_GNU_ARM32)
      set_tests_properties(gate-arm32probe-native PROPERTIES WILL_FAIL ON)
    endif()
    set_tests_properties(gate-arm32probe-native PROPERTIES LABELS gate)
  endif()

  set(stackusage -P ${CMAKE_CURRENT_SOURCE_DIR}/stackusage.cmake)
  add_test(NAME gate-frames-O2
    COMMAND ${CMAKE_COMMAND} "-DOBJ=$<TARGET_OBJECTS:swashm-gate-O2>"
            -DRUNMAX=512 -DMAX=3840 ${stackusage})
  add_test(NAME gate-frames-O0
    COMMAND ${CMAKE_COMMAND} "-DOBJ=$<TARGET_OBJECTS:swashm-gate-O0>"
            -DRUNMAX=${frameO0} -DMAX=${frameO0} ${stackusage})
  add_test(NAME gate-frames-test-O0
    COMMAND ${CMAKE_COMMAND} "-DOBJ=$<TARGET_OBJECTS:swashm-gate-test-O0>"
            -DRUNMAX=16384 -DMAX=16384 ${stackusage})
  set_tests_properties(gate-symbols gate-symbols-O0 gate-symbols-selftest
                       gate-frames-O2 gate-frames-O0 gate-frames-test-O0
                       PROPERTIES LABELS gate)
  set_tests_properties(gate-frames-O2 gate-frames-O0 gate-frames-test-O0
    PROPERTIES SKIP_REGULAR_EXPRESSION "stackusage: skipped")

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
    # Clang's x86-64 spills (dispatch-baselines.txt), which only a cross
    # check saw: M6's tail calls once raised them by a third (§17).
    execute_process(
      COMMAND ${CMAKE_CXX_COMPILER} --target=x86_64-linux-gnu -c ${probe}
              -o ${CMAKE_CURRENT_BINARY_DIR}/crossprobe-x64.o
      RESULT_VARIABLE rc OUTPUT_QUIET ERROR_QUIET)
    # The host's objdump may be GNU's for another architecture (aarch64
    # Linux), which can't read x86-64: use the compiler's llvm-objdump.
    string(REGEX MATCH "^[0-9]+" major "${CMAKE_CXX_COMPILER_VERSION}")
    get_filename_component(cxxdir ${CMAKE_CXX_COMPILER} DIRECTORY)
    find_program(SWASHM_X64_OBJDUMP NAMES llvm-objdump llvm-objdump-${major}
                 HINTS ${cxxdir} /usr/lib/llvm-${major}/bin)
    if(rc EQUAL 0 AND SWASHM_X64_OBJDUMP)
      set(obj ${CMAKE_CURRENT_BINARY_DIR}/gate-dispatch-x64.o)
      add_custom_command(OUTPUT ${obj}
        COMMAND ${CMAKE_CXX_COMPILER} --target=x86_64-linux-gnu -std=c++20
                ${SWASHM_BASEFLAGS} -O2 -c
                ${PROJECT_SOURCE_DIR}/src/swashm.cpp -o ${obj}
        DEPENDS ${gatedeps} VERBATIM)
      add_custom_target(swashm-gate-dispatch-x64 ALL DEPENDS ${obj})
      add_test(NAME gate-dispatch-x64
        COMMAND ${CMAKE_COMMAND} "-DOBJDUMP=${SWASHM_X64_OBJDUMP}" -DOBJ=${obj}
                -DCOMPILER=Clang-${major}
                "-DBASELINES=${CMAKE_CURRENT_SOURCE_DIR}/dispatch-baselines.txt"
                -P ${CMAKE_CURRENT_SOURCE_DIR}/dispatch.cmake)
      set_tests_properties(gate-dispatch-x64 PROPERTIES LABELS gate)
    endif()
  endif()

  add_test(NAME gate-harden
    COMMAND ${CMAKE_COMMAND} "-DSRC=${PROJECT_SOURCE_DIR}/src" -DMAX=10
            -P ${CMAKE_CURRENT_SOURCE_DIR}/harden.cmake)
  add_test(NAME gate-verifier-size
    COMMAND ${CMAKE_COMMAND} "-DFILE=${PROJECT_SOURCE_DIR}/src/verify.cpp"
            -DMAX=700 -P ${CMAKE_CURRENT_SOURCE_DIR}/verifiersize.cmake)
  add_test(NAME gate-interfaces
    COMMAND ${CMAKE_COMMAND} "-DDEFS=${PROJECT_SOURCE_DIR}/src/defs.cpp"
            "-DDESIGN=${PROJECT_SOURCE_DIR}/doc/design.md"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/interfaces.cmake)
  add_test(NAME gate-design
    COMMAND ${CMAKE_COMMAND} "-DROOT=${PROJECT_SOURCE_DIR}"
            "-DDESIGN=${PROJECT_SOURCE_DIR}/doc/design.md"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/designfiles.cmake)
  add_test(NAME gate-design-code
    COMMAND ${CMAKE_COMMAND} "-DROOT=${PROJECT_SOURCE_DIR}"
            "-DDESIGN=${PROJECT_SOURCE_DIR}/doc/design.md"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/designcode.cmake)
  add_test(NAME gate-static-selftest
    COMMAND ${CMAKE_COMMAND} "-DDIR=${CMAKE_CURRENT_BINARY_DIR}/gatefixtures"
            "-DTOOLS=${CMAKE_CURRENT_SOURCE_DIR}"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/gateselftest.cmake)
  set_tests_properties(gate-harden gate-verifier-size gate-interfaces
                       gate-design gate-design-code gate-static-selftest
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
    # Its stack-pointer operands show whether clang still reaches run()'s
    # locals from the frame pointer. From M14 to 0.5.0 it didn't, for one
    # slot too many, and every kernel took 1.6 times the cycles at -O0.
    # On x86 run() has one dispatch branch at -O0. The compiler says what
    # it targets: CMAKE_SYSTEM_PROCESSOR is the Mac's own processor also
    # where CMAKE_OSX_ARCHITECTURES is x86_64.
    set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
    check_cxx_source_compiles("
#if !defined(__aarch64__) || __SIZEOF_POINTER__ != 8
#  error not 64-bit AArch64
#endif
int swashm_arm64;" SWASHM_ARM64)
    if(SWASHM_ARM64)
      add_test(NAME gate-dispatch-O0
        COMMAND ${CMAKE_COMMAND} "-DOBJDUMP=${CMAKE_OBJDUMP}"
                "-DOBJ=$<TARGET_OBJECTS:swashm-gate-O0>"
                "-DCOMPILER=${CMAKE_CXX_COMPILER_ID}-${swashm_major}-O0"
                "-DBASELINES=${CMAKE_CURRENT_SOURCE_DIR}/dispatch-baselines.txt"
                -P ${CMAKE_CURRENT_SOURCE_DIR}/dispatch.cmake)
      set_tests_properties(gate-dispatch-O0 PROPERTIES LABELS gate)
    endif()
  else()
    message(STATUS "swashm: no objdump, gate-dispatch disabled")
  endif()

  # mingw GCC once collapsed run()'s dispatch to one indirect branch on
  # PE (M3: inlined v128 constants in the shared goto block), which only
  # Windows hosts saw. Where the cross compilers exist, check it here.
  # The host's AArch64 GCC handler alignment (SWASHM_GCCARM64FLAGS) is
  # not theirs: those builds compile without it (M9 gate round w3).
  set(crossflags ${SWASHM_BASEFLAGS})
  list(REMOVE_ITEM crossflags ${SWASHM_GCCARM64FLAGS})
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
      COMMAND ${SWASHM_${name}_CXX} -std=c++20 ${crossflags} ${extra}
              -O2 -c ${PROJECT_SOURCE_DIR}/src/swashm.cpp -o ${obj}
      DEPENDS ${gatedeps} VERBATIM)
    add_custom_target(swashm-gate-dispatch-${name} ALL DEPENDS ${obj})
    add_test(NAME gate-dispatch-${name}
      COMMAND ${CMAKE_COMMAND} "-DOBJDUMP=${SWASHM_${name}_OBJDUMP}"
              -DOBJ=${obj} -DCOMPILER=GNU-${major}
              "-DBASELINES=${CMAKE_CURRENT_SOURCE_DIR}/dispatch-baselines.txt"
              -P ${CMAKE_CURRENT_SOURCE_DIR}/dispatch.cmake)
    set_tests_properties(gate-dispatch-${name} PROPERTIES LABELS gate)
    # The flags of swashm.cpp alone: not those that CMakeLists.txt gives
    # our own programs in a tree with AVX
    if(name STREQUAL "pe64")
      set(obj ${CMAKE_CURRENT_BINARY_DIR}/gate-avx-pe64.o)
      add_custom_command(OUTPUT ${obj}
        COMMAND ${SWASHM_pe64_CXX} -std=c++20 ${crossflags} -O2
                -march=x86-64-v3 -c ${PROJECT_SOURCE_DIR}/src/swashm.cpp
                -o ${obj}
        DEPENDS ${gatedeps} VERBATIM)
      add_custom_target(swashm-gate-avx-pe64 ALL DEPENDS ${obj})
      add_test(NAME gate-avx-pe64
        COMMAND ${CMAKE_COMMAND} "-DOBJDUMP=${SWASHM_pe64_OBJDUMP}"
                -DOBJ=${obj} -P ${CMAKE_CURRENT_SOURCE_DIR}/widevec.cmake)
      set_tests_properties(gate-avx-pe64 PROPERTIES LABELS gate)
    endif()
  endforeach()

  # armhf GCC gives every 64-bit temporary its own stack slot at -O0,
  # zero-extensions included, so its -O0 run() is about 7 KiB, over
  # 3840 B; Linux armhf has no stack probes, so it gets its own limit,
  # 8 KiB, which holds it from growing further (§7.7). Its -O2 frames
  # meet the usual limits. Debian's cross compiler or Homebrew's musl
  # one; compile only, as above.
  find_program(SWASHM_ARMHF_CXX
               NAMES arm-linux-gnueabihf-g++ arm-linux-musleabihf-g++)
  if(SWASHM_ARMHF_CXX)
    set(armflags ${crossflags})
    list(REMOVE_ITEM armflags -msse2 -mfpmath=sse)
    foreach(lim "O0;${armhfO0};${armhfO0}" "O2;512;3840")
      list(GET lim 0 level)
      list(GET lim 1 runmax)
      list(GET lim 2 max)
      set(obj ${CMAKE_CURRENT_BINARY_DIR}/gate-armhf-${level}.o)
      add_custom_command(OUTPUT ${obj}
        COMMAND ${SWASHM_ARMHF_CXX} -std=c++20 ${armflags} -${level}
                -fstack-usage -c ${PROJECT_SOURCE_DIR}/src/swashm.cpp
                -o ${obj}
        DEPENDS ${gatedeps} VERBATIM)
      add_custom_target(swashm-gate-armhf-${level} ALL DEPENDS ${obj})
      add_test(NAME gate-frames-armhf-${level}
        COMMAND ${CMAKE_COMMAND} -DOBJ=${obj} -DRUNMAX=${runmax}
                -DMAX=${max} ${stackusage})
      set_tests_properties(gate-frames-armhf-${level} PROPERTIES
        LABELS gate SKIP_REGULAR_EXPRESSION "stackusage: skipped")
    endforeach()
    add_test(NAME gate-arm32probe
      COMMAND ${SWASHM_ARMHF_CXX} -fsyntax-only ${arm32probe})
    set_tests_properties(gate-arm32probe PROPERTIES LABELS gate)
  else()
    message(STATUS "swashm: no armhf GCC, no gate-frames-armhf")
  endif()

  # An older GCC than our trees use, at -Og: 14.2 had an internal error
  # there, on AArch64 alone, from M12 to 0.5.0 (gcxlog, interp.cpp).
  find_program(SWASHM_ARM64_CXX
               NAMES aarch64-linux-gnu-g++ aarch64-linux-musl-g++)
  if(SWASHM_ARM64_CXX)
    set(arm64flags ${crossflags})
    list(REMOVE_ITEM arm64flags -msse2 -mfpmath=sse)
    add_test(NAME gate-debug-arm64
      COMMAND ${SWASHM_ARM64_CXX} -std=c++20 ${arm64flags} -Og
              -DSWASHM_CHECKED ${SWASHM_DEBUG}
              -c ${PROJECT_SOURCE_DIR}/src/swashm.cpp
              -o ${CMAKE_CURRENT_BINARY_DIR}/gate-debug-arm64.o)
    set_tests_properties(gate-debug-arm64 PROPERTIES LABELS gate)
  endif()

  # Apple clang, a Mac's default compiler, which no tree of ours uses:
  # it failed to assemble Debug builds from M14 to M16, unseen (RUNPIN,
  # interp.cpp). /usr/bin/c++ is a stub without the developer tools.
  if(APPLE AND NOT CMAKE_CXX_COMPILER_ID STREQUAL "AppleClang")
    set(apple ${CMAKE_CURRENT_BINARY_DIR}/gate-apple)
    file(WRITE ${apple}probe.cpp "int main() { return 0; }\n")
    execute_process(
      COMMAND /usr/bin/c++ ${SWASHM_DEBUG} ${apple}probe.cpp -o ${apple}probe
      RESULT_VARIABLE rc OUTPUT_QUIET ERROR_QUIET)
    if(rc EQUAL 0)
      foreach(build "debug;-Og;-g;-DSWASHM_CHECKED;${SWASHM_DEBUG}"
                    "release;-O2")
        list(POP_FRONT build name)
        add_custom_command(OUTPUT ${apple}-${name}.o
          COMMAND /usr/bin/c++ -std=c++20 ${crossflags} ${build} -c
                  ${PROJECT_SOURCE_DIR}/src/swashm.cpp -o ${apple}-${name}.o
          DEPENDS ${gatedeps} VERBATIM)
        add_custom_command(OUTPUT ${apple}-${name}
          COMMAND /usr/bin/cc -std=c99 ${build} -I${PROJECT_SOURCE_DIR}
                  ${PROJECT_SOURCE_DIR}/tests/api.c ${apple}-${name}.o
                  -o ${apple}-${name}
          DEPENDS ${apple}-${name}.o ${PROJECT_SOURCE_DIR}/tests/api.c
                  ${PROJECT_SOURCE_DIR}/swashm.h VERBATIM)
        add_custom_target(swashm-gate-apple-${name} ALL
          DEPENDS ${apple}-${name})
        add_test(NAME gate-apple-${name} COMMAND ${apple}-${name})
        set_tests_properties(gate-apple-${name} PROPERTIES LABELS gate)
      endforeach()
    else()
      message(STATUS "swashm: no Apple clang, no gate-apple")
    endif()
  endif()
endif()

# swashm-run (M4 embed), under SWASHM_TOOLS: the command-line runner and
# embedding example. With SWASHM_TESTS and wabt's wat2wasm, run/* CTests
# (label "tool") run it on swashm-run-test.wat: results, host imports,
# traps with backtraces, fuel, both memory modes, arguments, misuse; and
# on swashm-run-start.wat, whose start function prints.

if(SWASHM_TOOLS)
  add_executable(swashm-run swashm-run.cpp)
  swashm_flags(swashm-run)
  target_link_libraries(swashm-run PRIVATE swashm::swashm)
  if(WIN32)
    target_link_libraries(swashm-run PRIVATE kernel32 shell32)
  endif()
endif()

find_program(SWASHM_WAT2WASM NAMES wat2wasm DOC "wabt's wat2wasm")
if(SWASHM_TOOLS AND SWASHM_TESTS AND SWASHM_WAT2WASM)
  # The module, and a copy named outside any one ANSI code page, which
  # run/unicode makes itself: a build rule naming it fails on Windows,
  # where Ninja runs commands through cmd.exe in the ANSI code page.
  set(runwasm ${CMAKE_CURRENT_BINARY_DIR}/swashm-run-test.wasm)
  set(uniwasm ${CMAKE_CURRENT_BINARY_DIR}/tëst-тест.wasm)
  add_custom_command(OUTPUT ${runwasm}
    COMMAND ${SWASHM_WAT2WASM} --debug-names
            ${CMAKE_CURRENT_SOURCE_DIR}/swashm-run-test.wat -o ${runwasm}
    DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/swashm-run-test.wat VERBATIM)
  add_custom_target(swashm-run-test-wasm ALL DEPENDS ${runwasm})
  set(startwasm ${CMAKE_CURRENT_BINARY_DIR}/swashm-run-start.wasm)
  add_custom_command(OUTPUT ${startwasm}
    COMMAND ${SWASHM_WAT2WASM} --debug-names
            ${CMAKE_CURRENT_SOURCE_DIR}/swashm-run-start.wat -o ${startwasm}
    DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/swashm-run-start.wat VERBATIM)
  add_custom_target(swashm-run-start-wasm ALL DEPENDS ${startwasm})

  # run/NAME: swashm-run with ARGS must exit with STATUS (0 success, 1 a
  # failed module, 2 usage) and print exactly what REGEX matches, stdout
  # and stderr together (runtest.cmake anchors it at both ends). Each
  # case goes to a file, so no command line carries the regex.
  function(swashm_runtest name status regex)
    set(case ${CMAKE_CURRENT_BINARY_DIR}/run/${name}.cmake)
    set(args "")
    foreach(a IN LISTS ARGN)
      string(APPEND args " [==[${a}]==]")
    endforeach()
    file(WRITE ${case} "set(STATUS ${status})\nset(REGEX [==[${regex}]==])\n"
                       "set(ARGS${args})\n")
    add_test(NAME run/${name}
      COMMAND ${CMAKE_COMMAND} -DRUN=$<TARGET_FILE:swashm-run> -DCASE=${case}
              -P ${CMAKE_CURRENT_SOURCE_DIR}/runtest.cmake)
    set_tests_properties(run/${name} PROPERTIES LABELS tool)
  endfunction()
  set(w ${runwasm})
  set(at "at offset 0x[0-9a-f]+")
  set(usage "usage: swashm-run [^\n]*\n(  [^\n]*\n)+")
  swashm_runtest(add 0 "i32 -3\n" ${w} add 2 -5)
  swashm_runtest(add-hex 0 "i32 -1\n" ${w} add 0xffffffff 0)
  swashm_runtest(unicode 0 "i32 3\n" ${uniwasm} add 1 2)
  file(APPEND ${CMAKE_CURRENT_BINARY_DIR}/run/unicode.cmake
       "set(COPY [==[${runwasm}]==] [==[${uniwasm}]==])\n")
  swashm_runtest(unicode-export 2 "swashm-run: no exported function \"\\\\xd1\\\\x82\"\n"
                 ${w} т)
  swashm_runtest(hello 0 "hello, world\n" ${w} hello)
  swashm_runtest(trap 1 "swashm-run: trap: integer divide by zero\n  #0 func 7 \"div\" ${at}\n  #1 func 8 \"callsdiv\" ${at}\n"
                 ${w} callsdiv 0)
  swashm_runtest(hosttrap 1 "swashm-run: trap: boom\n  #0 host function\n  #1 func 9 \"boom\" ${at}\n"
                 ${w} boom)
  swashm_runtest(hosttrap-escaped 1 "swashm-run: trap: a\\\\x1b[[]2J\\\\x0a  #0 func 0 \"b\"\n  #0 host function\n  #1 func 14 \"forge\" ${at}\n"
                 ${w} forge)
  swashm_runtest(fuel 1 "swashm-run: out of fuel [(]the next step needs [0-9]+[)]\n  #0 func 6 \"spin\" ${at}\n"
                 -f 1000 ${w} spin)
  swashm_runtest(fuel-zero 1 "swashm-run: out of fuel [(]the next step needs [0-9]+[)]\n  #0 func 4 \"add\"\n"
                 -f 0 ${w} add 1 2)
  swashm_runtest(fuel-negative 2 "${usage}" -f -1 ${w} add 1 2)
  swashm_runtest(hostfuel 0 "i64 99[0-9][0-9]\ni64 99[0-9][0-9]\n"
                 -f 10000 ${w} fuel)
  swashm_runtest(floats 0 "f64 3.1415926535897931 0x400921fb54442d18\nf32 1.5 0x3fc00000\n"
                 ${w} swap 1.5 0x400921fb54442d18)
  swashm_runtest(v128 0 "v128 0x000102030405060708090a0b0c0d0e0f\n"
                 ${w} id128 0x000102030405060708090a0b0c0d0e0f)
  swashm_runtest(grow-hook 0 "i32 1\n" -H ${w} grow)
  swashm_runtest(grow-region 0 "i32 1\n" -r ${w} grow)
  swashm_runtest(grow-cap 0 "i32 -1\n" -p 1 ${w} grow)
  swashm_runtest(list 0 "(import \"host\" \"[a-z_0-9]+\" func [^\n]*\n)+(export \"[a-z_0-9]+\" [^\n]*\n)*export \"add\" func [[]i32 i32[]] -> [[]i32[]]\n(export \"[a-z_0-9]+\" [^\n]*\n)+"
                 -l ${w})
  swashm_runtest(badarg 2 "swashm-run: argument \"x\" is not i32\n" ${w} add x 1)
  swashm_runtest(badcount 2 "swashm-run: \"add\" takes [[]i32 i32[]] -> [[]i32[]]\n" ${w} add 1)
  swashm_runtest(noexport 2 "swashm-run: no exported function \"nope\"\n" ${w} nope)
  swashm_runtest(noinput 2 "swashm-run: cannot read \"[^\n]*nonexistent.wasm\"\n"
                 ${CMAKE_CURRENT_BINARY_DIR}/nonexistent.wasm)
  swashm_runtest(usage 2 "${usage}" -f)
  swashm_runtest(cap-zero 2 "${usage}" -p 0 ${w} grow)
  swashm_runtest(stack-small 2 "${usage}" -s 7 ${w} add 1 2)
  swashm_runtest(stack-zero 2 "${usage}" -s 0 ${w} add 1 2)
  swashm_runtest(stack-region 2 "swashm-run: store region too small for the stack [(]-R, -s[)]\n"
                 -R 4 -s 0x10000000 ${w} add 1 2)

  # What the start function printed comes out whatever is wrong next
  set(w ${startwasm})
  swashm_runtest(start 0 "started\ni32 7\n" ${w} id 7)
  swashm_runtest(start-noexport 2 "started\nswashm-run: no exported function \"nope\"\n"
                 ${w} nope)
  swashm_runtest(start-badcount 2 "started\nswashm-run: \"id\" takes [[]i32[]] -> [[]i32[]]\n"
                 ${w} id)
  swashm_runtest(start-badarg 2 "started\nswashm-run: argument \"x\" is not i32\n"
                 ${w} id x)

  # Typed references (M9): names, module-relative indexes, null
  # arguments, never a host pointer. wat2wasm can't convert them.
  find_program(SWASHM_WASM_TOOLS NAMES wasm-tools
               DOC "wasm-tools, the converter of SWASHM_WASM_TOOLS_FILES")
  if(SWASHM_WASM_TOOLS)
    set(refswasm ${CMAKE_CURRENT_BINARY_DIR}/swashm-run-refs.wasm)
    add_custom_command(OUTPUT ${refswasm}
      COMMAND ${SWASHM_WASM_TOOLS} parse
              ${CMAKE_CURRENT_SOURCE_DIR}/swashm-run-refs.wat -o ${refswasm}
      DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/swashm-run-refs.wat VERBATIM)
    add_custom_target(swashm-run-refs-wasm ALL DEPENDS ${refswasm})
    set(w ${refswasm})
    swashm_runtest(refs-nt 0 "[(]ref [$]1[)] func\n" ${w} nt)
    swashm_runtest(refs-nn 0 "[(]ref null [$]1[)] null\n" ${w} nn)
    swashm_runtest(refs-nf 0 "[(]ref func[)] func\n" ${w} nf)
    swashm_runtest(refs-nofunc 0 "nullfuncref null\n" ${w} nofunc)
    swashm_runtest(refs-null 0 "i32 -1\n" ${w} callr null)
    swashm_runtest(refs-nonnull 2 "swashm-run: argument \"null\" is not [(]ref [$]1[)]\n"
                   ${w} nonnull null)
    swashm_runtest(refs-badarg 2 "swashm-run: argument \"x\" is not [(]ref null [$]1[)]\n"
                   ${w} callr x)
    swashm_runtest(refs-badcount 2 "swashm-run: \"callr\" takes [[][(]ref null [$]1[)][]] -> [[]i32[]]\n"
                   ${w} callr)
    swashm_runtest(refs-extern 0 "[(]ref extern[)] 42\n" ${w} ext 42)
    swashm_runtest(refs-extern-null 2 "swashm-run: argument \"null\" is not [(]ref extern[)]\n"
                   ${w} ext null)
    swashm_runtest(refs-nullextern 0 "i32 1\n" ${w} next null)
    swashm_runtest(refs-list 0 "export \"nt\" func [[][]] -> [[][(]ref [$]1[)][]]\n(export [^\n]*\n)*export \"nofunc\" func [[][]] -> [[]nullfuncref[]]\nexport \"callr\" func [[][(]ref null [$]1[)][]] -> [[]i32[]]\n(export [^\n]*\n)*"
                   -l ${w})

    # GC values (M11), and what an externref or an anyref of the other
    # hierarchy holds
    set(v3wasm ${CMAKE_CURRENT_BINARY_DIR}/swashm-run-v3.wasm)
    add_custom_command(OUTPUT ${v3wasm}
      COMMAND ${SWASHM_WASM_TOOLS} parse
              ${CMAKE_CURRENT_SOURCE_DIR}/swashm-run-v3.wat -o ${v3wasm}
      DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/swashm-run-v3.wat VERBATIM)
    add_custom_target(swashm-run-v3-wasm ALL DEPENDS ${v3wasm})
    set(w ${v3wasm})
    swashm_runtest(gc-abstract 0 "anyref struct\neqref i31 3\ni31ref i31 -5\nstructref struct\narrayref array\n"
                   ${w} abstract)
    swashm_runtest(gc-nulls 0 "anyref null\nnullref null\n[(]ref null [$]0[)] null\n"
                   ${w} nulls)
    swashm_runtest(gc-concrete 0 "[(]ref [$]0[)] struct\n[(]ref [$]1[)] array\n[(]ref [$]2[)] func\n"
                   ${w} concrete)
    swashm_runtest(gc-in 0 "anyref 42\n" ${w} in 42)
    swashm_runtest(gc-in-max 0 "anyref 1073741823\n" ${w} in 0x3fffffff)
    swashm_runtest(gc-in-big 0 "anyref extern\n" ${w} in 0x40000000)
    swashm_runtest(gc-in-huge 0 "anyref extern\n" ${w} in 0x3fffffffffffffff)
    swashm_runtest(gc-out 0 "externref struct\nexternref i31 6\n" ${w} out)
    swashm_runtest(gc-null 0 "i32 1\ni32 1\n" ${w} isnull null null)
    swashm_runtest(gc-badarg 2 "swashm-run: argument \"5\" is not anyref\n"
                   ${w} isnull 5 null)
    swashm_runtest(list64 0 "export \"mem\" memory i64 1 10\nexport \"mem32\" memory 1 10\nexport \"tab64\" table funcref i64 1 10\n(export [^\n]*\n)*"
                   -l ${w})
    swashm_runtest(gc-list 0 "(export [^\n]*\n)*export \"tab\" table eqref 1\nexport \"glob\" global anyref\nexport \"abstract\" func [[][]] -> [[]anyref eqref i31ref structref arrayref[]]\nexport \"nulls\" func [[][]] -> [[]anyref nullref [(]ref null [$]0[)][]]\n(export [^\n]*\n)*"
                   -l ${w})
  else()
    message(STATUS "swashm: no wasm-tools, no run/refs-* or run/gc-* tests")
  endif()
endif()
