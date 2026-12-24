# neonf32.cmake: no f32 NEON instruction in an armv7a build (§7.9)
#
#   cmake -DCXX=clang++ -DSRC=swashm.cpp -DOUT=dir -P neonf32.cmake
#
# AArch32 Advanced SIMD flushes subnormals to zero and makes default
# NaNs whatever FPSCR says, so f32 lanes on NEON are not IEEE. clang
# compiles f32 vector code and SLP-vectorizes scalar lanes onto NEON for
# armv7a, where __ARM_NEON is on by default; simd.cpp's F32LANES path
# keeps every f32 lane on VFP. Compiles swashm.cpp at -O2 and -O3 and
# fails on any f32 operation on a q or d register. A clang without the
# target prints "unable to create target", which the test skips.
#
# This is free and unencumbered software released into the public domain.
cmake_minimum_required(VERSION 3.21)

file(MAKE_DIRECTORY "${OUT}")
foreach(opt -O2 -O3)
  set(asm "${OUT}/neonf32${opt}.s")
  execute_process(
    COMMAND "${CXX}" --target=armv7a-linux-gnueabihf -std=c++20 ${opt}
            -fno-exceptions -fno-rtti -fno-threadsafe-statics
            -fno-stack-protector -ffp-contract=off -fno-math-errno
            -ffreestanding -S -o "${asm}" "${SRC}"
    RESULT_VARIABLE rc ERROR_VARIABLE err)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${err}")
  endif()
  file(STRINGS "${asm}" bad
       REGEX "^[ \t]*v[a-z]+\\.f32[ \t]+[qd][0-9]+, [qd][0-9]+")
  if(bad)
    list(LENGTH bad n)
    list(GET bad 0 first)
    message(FATAL_ERROR "${opt}: ${n} f32 NEON instructions, as ${first}")
  endif()
endforeach()
