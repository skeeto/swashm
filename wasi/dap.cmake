# dap.cmake: play a script to swashm-wasi --dap in a real process
#
#   cmake -DWASI=swashm-wasi -DSCRIPT=name.dap -DWORK=dir -P dap.cmake
#
# A script's lines: "> " and a request's JSON without seq and type,
# which are added before it is framed; "< " and text that the output
# must hold, each after the last one found; "# " a comment. @DIR@ is
# the script's directory. The whole input goes to standard input at
# once, read by swashm-wasi's input thread as the program runs, and
# the session must end by itself with status 0.
#
# This is free and unencumbered software released into the public domain.
cmake_minimum_required(VERSION 3.21)

get_filename_component(dir ${SCRIPT} DIRECTORY)
# Lines as a list, brackets encoded: in a list an unbalanced [ hides
# each ; after it until a ], merging elements
file(READ ${SCRIPT} text)
string(REPLACE "[" "@LB@" text "${text}")
string(REPLACE "]" "@RB@" text "${text}")
string(REPLACE ";" "@SC@" text "${text}")
string(REPLACE "\r" "" text "${text}")
string(REPLACE "\n" ";" lines "${text}")
file(REMOVE_RECURSE ${WORK})
file(MAKE_DIRECTORY ${WORK})

set(input "")
set(expects "")
set(seq 0)
foreach(line IN LISTS lines)
  string(REPLACE "@DIR@" "${dir}" line "${line}")
  string(REPLACE "@LB@" "[" line "${line}")
  string(REPLACE "@RB@" "]" line "${line}")
  string(REPLACE "@SC@" "\\;" line "${line}")
  if(line MATCHES "^> \\{(.*)$")
    math(EXPR seq "${seq} + 1")
    set(body "{\"seq\":${seq},\"type\":\"request\",${CMAKE_MATCH_1}")
    string(LENGTH "${body}" len)
    string(APPEND input "Content-Length: ${len}\r\n\r\n${body}")
  elseif(line MATCHES "^< (.*)$")
    string(REPLACE "[" "@LB@" want "${CMAKE_MATCH_1}")
    string(REPLACE "]" "@RB@" want "${want}")
    list(APPEND expects "${want}")
  elseif(NOT line MATCHES "^(#.*)?$")
    message(FATAL_ERROR "${SCRIPT}: not a script line: ${line}")
  endif()
endforeach()
# Not file(WRITE), which on Windows writes text: each \r\n would become
# \r\r\n. The bodies are one line each, so every newline is a header's
file(CONFIGURE OUTPUT ${WORK}/input CONTENT "${input}" @ONLY
     NEWLINE_STYLE CRLF)

execute_process(COMMAND ${WASI} --dap
  INPUT_FILE ${WORK}/input
  OUTPUT_FILE ${WORK}/output
  ERROR_VARIABLE err
  RESULT_VARIABLE status
  TIMEOUT 120)
file(READ ${WORK}/output out)
if(NOT status EQUAL 0)
  message(FATAL_ERROR "status ${status}, stderr:\n${err}\noutput:\n${out}")
endif()

set(rest "${out}")
foreach(want IN LISTS expects)
  string(REPLACE "@LB@" "[" want "${want}")
  string(REPLACE "@RB@" "]" want "${want}")
  string(FIND "${rest}" "${want}" at)
  if(at LESS 0)
    message(FATAL_ERROR "no ${want} after the last match in:\n${out}")
  endif()
  string(LENGTH "${want}" len)
  math(EXPR at "${at} + ${len}")
  string(SUBSTRING "${rest}" ${at} -1 rest)
endforeach()
