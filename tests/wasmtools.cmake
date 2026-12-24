# wasmtools.cmake: convert one .wast to JSON with wasm-tools (§9.2, M9)
#
#   cmake -DWASM_TOOLS=exe -DSRC=x.wast -DOUT=dir/x.json -P wasmtools.cmake
#
# Runs "wasm-tools json-from-wast SRC -o OUT --wasm-dir DIR", DIR being
# OUT's directory, made first since wasm-tools requires it, so that the
# modules land beside the JSON as x.N.wasm (text modules x.N.wat), as
# wast2json's do. wasm-tools takes no feature flags: it converts all of
# 3.0. If it fails, or WASM_TOOLS is empty (not found), writes a stub
# JSON with a "swashm_skip" reason instead, as wast2json.cmake does: the
# runner exits 77 (CTest: Skipped), so a file is never converted by
# wast2json in its place, nor left out of the count.
#
# This is free and unencumbered software released into the public domain.
cmake_minimum_required(VERSION 3.21)

get_filename_component(dir "${OUT}" DIRECTORY)
file(MAKE_DIRECTORY "${dir}")
set(why "")
if("${WASM_TOOLS}" STREQUAL "")
  set(why "wasm-tools not found")
else()
  execute_process(
    COMMAND "${WASM_TOOLS}" json-from-wast "${SRC}" -o "${OUT}"
            --wasm-dir "${dir}"
    RESULT_VARIABLE rc OUTPUT_QUIET ERROR_VARIABLE err)
  if(NOT rc EQUAL 0)
    string(REGEX MATCH "error: [^\n]*" line "${err}")
    if(line STREQUAL "")
      string(REGEX MATCH "[^\n]+" line "${err}")
    endif()
    set(why "wasm-tools: ${line}")
  endif()
endif()
if(NOT why STREQUAL "")
  foreach(v why SRC)
    string(REPLACE "\\" "/" ${v} "${${v}}")
    string(REPLACE "\"" "'" ${v} "${${v}}")
  endforeach()
  file(WRITE "${OUT}" "{\"source_filename\": \"${SRC}\", \"commands\": [], "
                      "\"swashm_skip\": \"${why}\"}\n")
  message(STATUS "wasm-tools: ${SRC}: ${why}")
endif()
