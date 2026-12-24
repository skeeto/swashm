# beasm.cmake: no asm on vectors in a big-endian AArch64 build (§7.9)
#
#   cmake -DCXX=clang++ -DSRC=swashm.cpp -DOUT=dir -P beasm.cmake
#
# Clang hands asm a vector there with its bytes in memory order, so an
# instruction on lanes sees each lane's bytes reversed: f32x4.add and mul
# were wrong from M5 to 0.5.0. No test host is big-endian AArch64, so
# this looks at the code: simd.cpp's SIMDA64 keeps such asm for
# little-endian hosts. Compiles swashm.cpp at -O0, which keeps every
# helper, and fails on an asm statement that names a vector register's
# lanes. A clang without the target prints "unable to create target",
# which the test skips.
#
# This is free and unencumbered software released into the public domain.
cmake_minimum_required(VERSION 3.21)
file(MAKE_DIRECTORY "${OUT}")
set(asm "${OUT}/beasm.s")
execute_process(
  COMMAND "${CXX}" --target=aarch64_be-linux-gnu -std=c++20 -O0
          -fno-exceptions -fno-rtti -fno-threadsafe-statics
          -fno-stack-protector -ffp-contract=off -fno-math-errno
          -ffreestanding -S -o "${asm}" "${SRC}"
  RESULT_VARIABLE rc ERROR_VARIABLE err)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "${err}")
endif()
file(READ "${asm}" text)
string(REGEX MATCHALL "//APP[^/]*//NO_APP" asms "${text}")
list(LENGTH asms n)
if(n LESS 100)                      # the dispatch jumps alone are more
  message(FATAL_ERROR "${n} asm statements found: not clang's output?")
endif()
list(FILTER asms INCLUDE REGEX "v[0-9]+\\.[0-9]*[bhsd]")
if(asms)
  list(LENGTH asms n)
  list(GET asms 0 first)
  string(REGEX REPLACE "(//[A-Z_]*|[ \t\n])+" " " first "${first}")
  message(FATAL_ERROR "${n} asm statements on vectors, as${first}")
endif()
