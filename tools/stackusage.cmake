# stackusage.cmake: the frame gate (§7.7, §9.4), from -fstack-usage output
#
#   cmake -DOBJ=swashm.cpp.o -DRUNMAX=512 -DMAX=3840 -P stackusage.cmake
#
# Reads the .su file the compiler wrote beside OBJ (both compilers name
# it after the object, swashm.cpp.o giving swashm.cpp.su) and fails if
# run() takes more than RUNMAX bytes, any function more than MAX bytes,
# or any frame is unbounded (alloca, VLAs). Prints run()'s frame. Lines:
#   clang: file:line:mangled-name<TAB>bytes<TAB>static
#   GCC:   file:line:column:signature<TAB>bytes<TAB>static
# Without a .su file, from a compiler that writes none, the gate is
# skipped: it prints "stackusage: skipped", which the CTest maps to
# Skipped.
#
# This is free and unencumbered software released into the public domain.
cmake_minimum_required(VERSION 3.21)

if(NOT OBJ OR NOT RUNMAX OR NOT MAX)
  message(FATAL_ERROR
    "usage: cmake -DOBJ=x.o -DRUNMAX=n -DMAX=n -P stackusage.cmake")
endif()
string(REGEX REPLACE "\\.(o|obj)$" ".su" su "${OBJ}")
if(NOT EXISTS "${su}")
  message(STATUS "stackusage: skipped: no ${su}")
  return()
endif()

file(STRINGS "${su}" lines)
set(bad "")
set(run "")
set(n 0)
foreach(line IN LISTS lines)
  if(NOT line MATCHES "^(.*)\t([0-9]+)\t([a-z,]+)$")
    continue()
  endif()
  set(func "${CMAKE_MATCH_1}")
  set(bytes "${CMAKE_MATCH_2}")
  set(kind "${CMAKE_MATCH_3}")
  math(EXPR n "${n} + 1")
  if(kind STREQUAL "dynamic")
    list(APPEND bad "unbounded frame: ${func}")
  endif()
  # run(): clang's _ZN15swashm_internalL3run..., or GCC's
  # "swashm_internal::run(", clones included
  if(func MATCHES ":_ZN15swashm_internalL3runEP11swashm_Exec" OR
     func MATCHES " swashm_internal::run\\(swashm_Exec")
    set(run "${bytes}")
    message(STATUS "stackusage: run(): ${bytes} bytes (limit ${RUNMAX})")
    if(bytes GREATER RUNMAX)
      list(APPEND bad "run() frame ${bytes} > ${RUNMAX}: ${func}")
    endif()
  endif()
  if(bytes GREATER MAX)
    list(APPEND bad "frame ${bytes} > ${MAX}: ${func}")
  endif()
endforeach()

if(n EQUAL 0)
  message(FATAL_ERROR "stackusage: no frames in ${su}")
endif()
if(run STREQUAL "")
  list(APPEND bad "run() not found")
endif()
if(bad)
  list(JOIN bad "\n  " bad)
  message(FATAL_ERROR "stackusage: ${su}:\n  ${bad}")
endif()
message(STATUS "stackusage: ${n} functions, all within ${MAX} bytes")
