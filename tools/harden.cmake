# harden.cmake: the harden gate (§9.4), a count of harden sites
#
#   cmake -DSRC=src -DMAX=10 -P harden.cmake
#
# Counts the uses of harden( in SRC's *.cpp and *.inc files, all but
# the macro's own #define, and fails if there are more than MAX. Prints
# the count and each file's share. A comment that spells harden( counts
# too, which errs on the strict side.
#
# This is free and unencumbered software released into the public domain.
cmake_minimum_required(VERSION 3.21)

if(NOT SRC OR "${MAX}" STREQUAL "")
  message(FATAL_ERROR "usage: cmake -DSRC=dir -DMAX=n -P harden.cmake")
endif()
file(GLOB files "${SRC}/*.cpp" "${SRC}/*.inc")
if(NOT files)
  message(FATAL_ERROR "harden: no sources in ${SRC}")
endif()
list(SORT files)
set(total 0)
set(report "")
foreach(f IN LISTS files)
  file(READ "${f}" text)
  string(REGEX REPLACE "#[ \t]*define[ \t]+harden\\(" "" text "${text}")
  # Prefix a newline so a use at the very start has a boundary too.
  string(REGEX MATCHALL "[^A-Za-z0-9_]harden\\(" uses "\n${text}")
  list(LENGTH uses n)
  if(n GREATER 0)
    get_filename_component(name "${f}" NAME)
    string(APPEND report "\n  ${name}: ${n}")
    math(EXPR total "${total} + ${n}")
  endif()
endforeach()
if(total GREATER MAX)
  message(FATAL_ERROR "harden: ${total} sites, over ${MAX}:${report}")
endif()
message(STATUS "harden: ${total} sites, at most ${MAX}:${report}")
