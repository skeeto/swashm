# wast2json.cmake: convert one .wast to JSON, or a skip stub (TE §6.3)
#
#   cmake -DWAST2JSON=exe -DFLAGS=a;b -DSRC=x.wast -DOUT=x.json
#         -P wast2json.cmake
#
# Converts one .wast. If wast2json fails, writes a stub JSON with a
# "swashm_skip" reason instead: the runner exits 77 (CTest: Skipped), and
# one unconvertible file never breaks the build (TE §6.3).
#
# This is free and unencumbered software released into the public domain.
cmake_minimum_required(VERSION 3.21)

get_filename_component(dir "${OUT}" DIRECTORY)
file(MAKE_DIRECTORY "${dir}")
execute_process(
  COMMAND "${WAST2JSON}" ${FLAGS} "${SRC}" -o "${OUT}"
  RESULT_VARIABLE rc OUTPUT_QUIET ERROR_VARIABLE err)
if(NOT rc EQUAL 0)
  string(REGEX MATCH "error: [^\n]*" why "${err}")
  foreach(v why SRC)
    string(REPLACE "\\" "/" ${v} "${${v}}")
    string(REPLACE "\"" "'" ${v} "${${v}}")
  endforeach()
  file(WRITE "${OUT}" "{\"source_filename\": \"${SRC}\", \"commands\": [], "
                      "\"swashm_skip\": \"wast2json: ${why}\"}\n")
  message(STATUS "wast2json failed on ${SRC}: ${why}")
endif()
