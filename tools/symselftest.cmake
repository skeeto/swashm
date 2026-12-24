# symselftest.cmake: the symbol gate's self-test, on symfixture.cpp
#
#   cmake -DNM=nm -DLIB=symfixture.o -DFORMAT=darwin|sysv
#         -DSYMCHECK=symcheck.cmake -P symselftest.cmake
#
# Runs symcheck.cmake on the fixture object, which holds one of each
# violation, and fails unless symcheck fails and names every one.
#
# This is free and unencumbered software released into the public domain.
cmake_minimum_required(VERSION 3.21)

if(NOT NM OR NOT LIB OR NOT FORMAT OR NOT SYMCHECK)
  message(FATAL_ERROR "usage: cmake -DNM=nm -DLIB=x.o -DFORMAT=darwin|sysv"
                      " -DSYMCHECK=symcheck.cmake -P symselftest.cmake")
endif()
execute_process(
  COMMAND "${CMAKE_COMMAND}" "-DNM=${NM}" "-DLIB=${LIB}"
          "-DFORMAT=${FORMAT}" -P "${SYMCHECK}"
  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE out)
if(rc EQUAL 0)
  message(FATAL_ERROR "symselftest: symcheck passed the fixture:\n${out}")
endif()
set(missing "")
foreach(want
    "undefined symbol: _?sin([^A-Za-z0-9_]|$)"
    "external definition: [^\n]*fixture_external"
    "external definition: [^\n]*fixture_inline"
    "writable data: [^\n]*fixture_counter")
  if(NOT out MATCHES "${want}")
    list(APPEND missing "${want}")
  endif()
endforeach()
if(missing)
  list(JOIN missing "\n  " missing)
  message(FATAL_ERROR
    "symselftest: symcheck missed:\n  ${missing}\nits output:\n${out}")
endif()
message(STATUS "symselftest: symcheck caught every violation")
