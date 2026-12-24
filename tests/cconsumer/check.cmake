# check.cmake: run the consumer, then check its dynamic dependencies
#
#   cmake -DAPP=app [-DEMULATOR=qemu-ppc;...] [-DOBJDUMP=objdump]
#         [-DOTOOL=otool] -P check.cmake
#
# Runs app, through EMULATOR when cross-compiling, and fails if app
# fails, or if it records a C++ runtime: an LC_LOAD_DYLIB (Mach-O),
# NEEDED (ELF) or DLL Name (PE) entry naming libc++ or libstdc++. Uses
# objdump -p, or otool -L where there is no objdump.
#
# This is free and unencumbered software released into the public domain.
cmake_minimum_required(VERSION 3.21)

execute_process(COMMAND ${EMULATOR} "${APP}" RESULT_VARIABLE rc
                OUTPUT_VARIABLE out ERROR_VARIABLE out)
message(STATUS "app: ${out}")
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "app failed: ${rc}")
endif()

if(OBJDUMP)
  execute_process(COMMAND "${OBJDUMP}" -p "${APP}" RESULT_VARIABLE rc
                  OUTPUT_VARIABLE deps ERROR_VARIABLE err)
elseif(OTOOL)
  execute_process(COMMAND "${OTOOL}" -L "${APP}" RESULT_VARIABLE rc
                  OUTPUT_VARIABLE deps ERROR_VARIABLE err)
else()
  message(FATAL_ERROR "no objdump or otool to read ${APP}")
endif()
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "cannot read ${APP}: ${err}")
endif()

set(names "")
set(lib "lib[A-Za-z0-9_.+-]*\\.(dylib|so[.0-9]*|dll|DLL)")
set(dll "[A-Za-z0-9_.+-]+\\.(dll|DLL)")
string(REGEX MATCHALL "(${lib}|${dll})" names "${deps}")
list(REMOVE_DUPLICATES names)
message(STATUS "dynamic dependencies: ${names}")
foreach(name IN LISTS names)
  if(name MATCHES "c\\+\\+|stdc\\+\\+")
    message(FATAL_ERROR "${APP} needs a C++ runtime: ${name}")
  endif()
endforeach()
