# verifiersize.cmake: the verifier size gate (§6.13, §9.4)
#
#   cmake -DFILE=src/verify.cpp -DMAX=600 -P verifiersize.cmake
#
# The verifier part of verify.cpp runs from its section heading, the
# line "// The verifier", up to the next section's, "// The linker".
# Counts its lines, blank and comment lines included, and fails if there
# are more than MAX, or if either heading is missing: the gate must not
# pass by losing track of the section.
#
# This is free and unencumbered software released into the public domain.
cmake_minimum_required(VERSION 3.21)

if(NOT FILE OR "${MAX}" STREQUAL "")
  message(FATAL_ERROR
    "usage: cmake -DFILE=verify.cpp -DMAX=n -P verifiersize.cmake")
endif()
file(READ "${FILE}" text)
string(PREPEND text "\n")
set(head "\n// The verifier\n")
set(next "\n// The linker\n")
string(FIND "${text}" "${head}" begin)
string(FIND "${text}" "${next}" end)
if(begin LESS 0 OR end LESS begin)
  message(FATAL_ERROR "verifiersize: no verifier section in ${FILE}: "
    "expected the headings \"// The verifier\" then \"// The linker\"")
endif()
math(EXPR len "${end} - ${begin}")
string(SUBSTRING "${text}" ${begin} ${len} section)
string(REGEX REPLACE "[^\n]" "" newlines "${section}")
string(LENGTH "${newlines}" lines)
if(lines GREATER MAX)
  message(FATAL_ERROR "verifiersize: the verifier is ${lines} lines, "
    "over ${MAX}")
endif()
message(STATUS "verifiersize: the verifier is ${lines} lines, at most ${MAX}")
