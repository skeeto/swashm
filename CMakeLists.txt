# swashm: WebAssembly interpreter library, fuel-metered and sandboxed.
# Builds on its own or inside another project (add_subdirectory or
# FetchContent):
#
#   target: swashm (alias swashm::swashm), a STATIC library of the unity
#           build src/swashm.cpp; consumers include swashm.h
#   SWASHM_TESTS:  unit, header, consumer, unityhost and spec tests, and
#                  the static gates as CTests (top level: ON)
#   SWASHM_TOOLS:  swashm-run, the command-line runner (tools/,
#                  M4); the gates need only SWASHM_TESTS (top level: ON)
#   SWASHM_WASI:   swashm-wasi, a WASI preview 1 host for running
#                  programs, and its tests (wasi/, OFF)
#   SWASHM_FUZZ:   fuzz targets (OFF)
#   SWASHM_BENCH:  benchmarks (OFF)
#   SWASHM_WERROR: warnings are errors in swashm's own targets (top
#                  level: ON)
#
# Under FetchContent nothing test-related is configured, and the library
# links into a C-only project with the C driver: it references no C++
# runtime (§1.6). Never SHARED: that would link a C++ runtime.
#
# This is free and unencumbered software released into the public domain.
cmake_minimum_required(VERSION 3.21)
project(swashm VERSION 0.6.1 LANGUAGES CXX)

option(SWASHM_TESTS  "Build tests and spec suites" ${PROJECT_IS_TOP_LEVEL})
option(SWASHM_TOOLS  "Build swashm-run" ${PROJECT_IS_TOP_LEVEL})
option(SWASHM_WASI   "Build swashm-wasi, a WASI host" OFF)
option(SWASHM_FUZZ   "Build fuzz targets" OFF)
option(SWASHM_BENCH  "Build benchmarks" OFF)
option(SWASHM_WERROR "Treat warnings as errors" ${PROJECT_IS_TOP_LEVEL})

if(PROJECT_IS_TOP_LEVEL AND NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()

# i686, as the compiler targets it: w64devkit, -m32 builds and cross
# compilers without a toolchain file report the host's processor. Cached
# by the check, so -DSWASHM_I686=ON or OFF overrides it.
include(CheckCXXSourceCompiles)
set(swashm_trytype "${CMAKE_TRY_COMPILE_TARGET_TYPE}")
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
check_cxx_source_compiles("
#ifndef __i386__
#  error not i686
#endif
int swashm_i686;" SWASHM_I686)
check_cxx_source_compiles("
#if !defined(__aarch64__) || defined(__clang__)
#  error not AArch64 GCC
#endif
int swashm_gccarm64;" SWASHM_GCCARM64)
check_cxx_source_compiles("
#if !defined(__SEH__) || !defined(__AVX__) || defined(__clang__)
#  error not Win64 GCC with AVX
#endif
int swashm_win64avx;" SWASHM_WIN64AVX)
set(CMAKE_TRY_COMPILE_TARGET_TYPE "${swashm_trytype}")

# GCC with AVX for Win64 stores 32-byte vectors on a stack aligned to 16,
# as if it were to 32, and the program faults (w64devkit's is patched not
# to). swashm.cpp avoids that for itself. This does for swashm's own
# programs; a host must see to its own.
if(SWASHM_WIN64AVX AND PROJECT_IS_TOP_LEVEL)
  add_compile_options(-mprefer-vector-width=128)
endif()

# Every translation unit that compiles swashm.cpp needs these (§1.5): no
# C++ runtime references, no stack protector, and Wasm float semantics.
set(SWASHM_BASEFLAGS
  -fno-exceptions -fno-rtti -fno-threadsafe-statics -fno-stack-protector
  -ffp-contract=off -fno-math-errno)
if(SWASHM_I686)
  list(APPEND SWASHM_BASEFLAGS -msse2 -mfpmath=sse)
endif()
# AArch64 GCC: each of run()'s handlers starts on a 32-byte boundary.
# GCC aligns a label reached only by jumps, as handlers are, when its
# block runs often enough, and spread over 800 indirect targets almost
# none does at the default threshold. Unaligned, the M4's vm kernel ran
# 1.33-1.45 s in each of 48 placements of M9's entries (h_ctl.inc's
# REFPLACE), and aligned 1.25-1.27 s in each of them, at every load
# address tried; master runs 1.32 s, or 1.24 s at one load address in
# 16, which ASLR finds within 25 runs, so R1 had failed on vm alone.
# Labels with a fallthrough stay unaligned: -falign-labels pads those
# too, and fib and hostcall ran 4% and 25% slower. A performance choice
# only, unit_core checks it (M9 fix refx w3, §17).
# Cross-compiled gate objects (tools/CMakeLists.txt) leave these out.
set(SWASHM_GCCARM64FLAGS -falign-jumps=32 --param=align-threshold=1000)
if(SWASHM_GCCARM64)
  list(APPEND SWASHM_BASEFLAGS ${SWASHM_GCCARM64FLAGS})
endif()

# A parent project's flags come before these. Its -Wpedantic would warn
# of every handler, since run() needs GNU's labels as values, and its
# -Werror would then stop the build. (swashm_flags turns off CMake's own
# -Werror, which comes last.)
set(SWASHM_WARNINGS -Wall -Wextra -Wconversion -Wno-sign-conversion -Wvla
                    -Wno-pedantic)
if(SWASHM_WERROR)
  list(APPEND SWASHM_WARNINGS -Werror)
else()
  list(APPEND SWASHM_WARNINGS -Wno-error)
endif()

# Debug builds optimize a little (-Og alone runs at -O2 speed), trap on
# undefined behavior with no sanitizer runtime, and make affirm trap
# (SWASHM_CHECKED): about half of Release's speed in all. GCC 12 lacks
# -fsanitize-trap, so the older spelling stands in. i686 drops the
# alignment check: 8-byte fields are 4-aligned in its structs.
set(SWASHM_DEBUG "")
include(CheckCXXCompilerFlag)
check_cxx_compiler_flag(-fsanitize-trap=undefined SWASHM_HAVE_UBTRAP)
if(SWASHM_HAVE_UBTRAP)
  set(SWASHM_DEBUG -fsanitize=undefined -fsanitize-trap=undefined)
else()
  check_cxx_compiler_flag(-fsanitize-undefined-trap-on-error
                          SWASHM_HAVE_UBTRAP2)
  if(SWASHM_HAVE_UBTRAP2)
    set(SWASHM_DEBUG -fsanitize=undefined -fsanitize-undefined-trap-on-error)
  else()
    message(WARNING "swashm: Debug builds without UBSan")
  endif()
endif()
if(SWASHM_DEBUG AND SWASHM_I686)
  list(APPEND SWASHM_DEBUG -fno-sanitize=alignment)
endif()
# With a trap for each of those checks, LLVM's block placement takes five
# minutes or more over run(), whose thousand indirect branches each reach
# every handler: it looks for tails to duplicate. Without that the
# library compiles in half a minute, and runs as fast. Link-time
# optimization would leave it to every link, so Debug has none.
set(SWASHM_DEBUGPLACE "")
if(SWASHM_DEBUG AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  set(CMAKE_REQUIRED_FLAGS "-mllvm -tail-dup-placement=0")
  check_cxx_source_compiles("int main() { return 0; }"
                            SWASHM_HAVE_TAILDUP)
  unset(CMAKE_REQUIRED_FLAGS)
  if(SWASHM_HAVE_TAILDUP)
    set(SWASHM_DEBUGPLACE "SHELL:-mllvm -tail-dup-placement=0")
  endif()
endif()

# Flags for swashm's own targets that compile swashm.cpp or its pieces:
# the library, the unit tests, the unity hosts. Release is -O2 rather
# than CMake's -O3, the level the frame and dispatch gates and the
# benchmarks measure; with no build type at all, -O2 too, never -O0 by
# accident.
function(swashm_flags target)
  set_target_properties(${target} PROPERTIES
    CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF
    INTERPROCEDURAL_OPTIMIZATION_DEBUG OFF)
  target_compile_options(${target} PRIVATE
    ${SWASHM_BASEFLAGS} ${SWASHM_WARNINGS}
    "$<$<CONFIG:Debug>:-Og;-g3;${SWASHM_DEBUG};${SWASHM_DEBUGPLACE}>"
    "$<$<CONFIG:Release>:-O2>")
  target_compile_definitions(${target} PRIVATE
    "$<$<CONFIG:Debug>:SWASHM_CHECKED>")
  target_link_options(${target} PRIVATE
    "$<$<CONFIG:Debug>:${SWASHM_DEBUG}>")
  if(NOT SWASHM_WERROR)
    set_target_properties(${target} PROPERTIES COMPILE_WARNING_AS_ERROR OFF)
  endif()
  if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    target_compile_options(${target} PRIVATE -O2)
  endif()
endfunction()

add_library(swashm STATIC src/swashm.cpp)
add_library(swashm::swashm ALIAS swashm)
target_include_directories(swashm PUBLIC
  $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}>)
swashm_flags(swashm)

if(SWASHM_TESTS)
  enable_testing()                  # never include(CTest) in a library
  add_subdirectory(tests)
endif()
if(SWASHM_TOOLS OR SWASHM_TESTS)    # the gates are tests
  add_subdirectory(tools)
endif()
if(SWASHM_FUZZ)
  add_subdirectory(fuzz)
endif()
if(SWASHM_WASI)                     # after fuzz: swashm_add_fuzzer
  add_subdirectory(wasi)
endif()
if(SWASHM_BENCH)
  add_subdirectory(bench)
endif()
