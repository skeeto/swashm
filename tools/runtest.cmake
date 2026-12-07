# runtest.cmake: one run/* CTest of swashm-run (tools/CMakeLists.txt)
#
#   cmake -DRUN=swashm-run -DCASE=case.cmake -P runtest.cmake
#
# CASE sets STATUS, the exit status wanted, REGEX, which must match the
# whole output, stdout and stderr together, and ARGS. Fails on another
# status or other output, so a crash or a sanitizer report after the
# expected text fails too. CASE may also set COPY to a file and a name
# to copy it to first (run/unicode's non-ASCII name).
#
# This is free and unencumbered software released into the public domain.
cmake_minimum_required(VERSION 3.21)

include("${CASE}")
if(COPY)
  list(GET COPY 0 from)
  list(GET COPY 1 to)
  file(COPY_FILE "${from}" "${to}")
endif()
execute_process(COMMAND "${RUN}" ${ARGS}
                RESULT_VARIABLE status
                OUTPUT_VARIABLE out
                ERROR_VARIABLE  out)
if(NOT "${status}" STREQUAL "${STATUS}")
  message(FATAL_ERROR "exit status ${status}, want ${STATUS}:\n${out}")
endif()
if(NOT out MATCHES "^(${REGEX})$")
  message(FATAL_ERROR "output does not match ^(${REGEX})$:\n${out}")
endif()
