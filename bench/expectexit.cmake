# bench/expectexit.cmake: run a command and require one exit status
#
#   cmake -DEXPECT=STATUS -DCMD=PROG;ARG;... -P expectexit.cmake
#
# For CTests that must fail in a particular way: WILL_FAIL accepts any
# nonzero status, so it cannot tell a failure (1) from a skip (77).
#
# This is free and unencumbered software released into the public domain.
cmake_minimum_required(VERSION 3.21)

execute_process(COMMAND ${CMD} RESULT_VARIABLE status)
if(NOT "${status}" STREQUAL "${EXPECT}")
  message(FATAL_ERROR "exit status ${status}, wanted ${EXPECT}: ${CMD}")
endif()
