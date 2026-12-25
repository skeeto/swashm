# widevec.cmake: no vector over 128 bits in a Win64 object (§9.4)
#
#   cmake -DOBJDUMP=objdump -DOBJ=x.o -P widevec.cmake
#
# OBJ is swashm.cpp compiled by GCC for Win64 with AVX. That compiler
# aligns the stack to 16 bytes, but moves 32 and 64 bytes to and from it
# with instructions that fault at any address that isn't a multiple of
# that, so swashm.cpp has it use vectors of 128 bits. Fails, naming the
# functions, if OBJ uses any %ymm or %zmm register, and also if it has no
# AVX instruction, since then it was compiled without.
#
# This is free and unencumbered software released into the public domain.
cmake_minimum_required(VERSION 3.21)

if(NOT OBJDUMP OR NOT OBJ)
  message(FATAL_ERROR
    "usage: cmake -DOBJDUMP=objdump -DOBJ=x.o -P widevec.cmake")
endif()
execute_process(COMMAND "${OBJDUMP}" -d --no-show-raw-insn "${OBJ}"
                RESULT_VARIABLE rc OUTPUT_VARIABLE text ERROR_VARIABLE err)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "widevec: ${OBJDUMP} failed on ${OBJ}: ${err}")
endif()
if(NOT text MATCHES "[ \t]vmov[a-z0-9]+[ \t][^\n]*%xmm")
  message(FATAL_ERROR "widevec: ${OBJ} has no AVX instruction")
endif()
string(REGEX MATCHALL "<[^>\n]+>:\n|[^\n]*%[yz]mm[^\n]*" lines "${text}")
set(bad "")
set(fn "")
foreach(line IN LISTS lines)
  if(line MATCHES "^<(.*)>:\n$")
    set(fn "${CMAKE_MATCH_1}")
  else()
    list(APPEND bad "${fn}: ${line}")
  endif()
endforeach()
list(LENGTH bad n)
if(n GREATER 0)
  list(SUBLIST bad 0 10 bad)
  list(JOIN bad "\n  " bad)
  message(FATAL_ERROR
    "widevec: ${OBJ}: ${n} uses of 32 or 64-byte vectors:\n  ${bad}")
endif()
message(STATUS "widevec: ${OBJ}: no vector over 128 bits")
