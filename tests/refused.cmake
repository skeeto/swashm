# refused.cmake: swashm.cpp refuses flags that break it (§1.2)
#
#   cmake -DCXX=c++ -DSRC=swashm.cpp "-DFLAGS=a;b" -DGNU=ON|OFF
#         -P refused.cmake
#
# A host may compile the unity file itself, or have flags for its whole
# project. Those that would change what Wasm's floats give must stop the
# compiler with a message that names swashm, not make a library that is
# wrong. FLAGS are the build's own. GNU adds the flags that only GCC has,
# or that clang's float_control undoes. A plain compile must pass, or
# every flag would seem refused.
#
# This is free and unencumbered software released into the public domain.
cmake_minimum_required(VERSION 3.21)

set(refused -ffast-math -ffinite-math-only -std=c++17)
if(GNU)
  list(APPEND refused -funsafe-math-optimizations -fno-signed-zeros
                      -freciprocal-math -fsingle-precision-constant)
endif()
foreach(flag "" ${refused})
  execute_process(COMMAND "${CXX}" -std=c++20 ${FLAGS} ${flag}
                          -fsyntax-only "${SRC}"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE out)
  if(flag STREQUAL "" AND NOT rc EQUAL 0)
    message(FATAL_ERROR "refused: ${SRC} does not compile:\n${out}")
  elseif(NOT flag STREQUAL "" AND rc EQUAL 0)
    message(FATAL_ERROR "refused: ${SRC} compiles with ${flag}")
  elseif(NOT flag STREQUAL "" AND NOT out MATCHES "error: [^\n]*swashm: ")
    message(FATAL_ERROR "refused: ${flag} fails for another reason:\n${out}")
  endif()
endforeach()
message(STATUS "refused: ${refused}")
