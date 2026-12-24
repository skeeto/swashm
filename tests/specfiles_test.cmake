# specfiles_test.cmake: specfiles.cmake's helpers on a scratch tree
#
#   cmake -DWORK=dir -P specfiles_test.cmake
#
# This is free and unencumbered software released into the public domain.
cmake_minimum_required(VERSION 3.21)

include("${CMAKE_CURRENT_LIST_DIR}/specfiles.cmake")
if(NOT WORK)
  message(FATAL_ERROR "usage: cmake -DWORK=dir -P specfiles_test.cmake")
endif()

set(dir "${WORK}/specfiles")
file(REMOVE_RECURSE "${dir}")
foreach(f address.json ._address.json simd/simd_load.json
          simd/._simd_load.json .hidden/x.json a.wast notes.txt)
  file(WRITE "${dir}/${f}" "{}\n")
endforeach()
set(failed 0)

swashm_spec_files("${dir}" .json got)
if(NOT got STREQUAL "address.json;simd/simd_load.json")
  message(STATUS "specfiles: json files: got \"${got}\"")
  math(EXPR failed "${failed} + 1")
endif()
swashm_spec_files("${dir}" .wast got)
if(NOT got STREQUAL "a.wast")
  message(STATUS "specfiles: wast files: got \"${got}\"")
  math(EXPR failed "${failed} + 1")
endif()

file(WRITE "${dir}/fuel.wast"
  ";; runner: --fuel 1000\n(module)\n;; runner: --reenter \"two words\"\n")
swashm_runner_args("${dir}/fuel.wast" got)
if(NOT got STREQUAL "--fuel;1000;--reenter;two words")
  message(STATUS "specfiles: runner args: got \"${got}\"")
  math(EXPR failed "${failed} + 1")
endif()
swashm_runner_args("${dir}/missing.wast" got)
if(NOT got STREQUAL "")
  message(STATUS "specfiles: runner args of a missing file: got \"${got}\"")
  math(EXPR failed "${failed} + 1")
endif()

file(WRITE "${dir}/nan.wast"
  ";; runner skips: canon\n;; runner: --fuel 5\n;; runner skips: chunk1 plain\n")
swashm_runner_skips("${dir}/nan.wast" got)
if(NOT got STREQUAL "canon;chunk1;plain")
  message(STATUS "specfiles: runner skips: got \"${got}\"")
  math(EXPR failed "${failed} + 1")
endif()
swashm_runner_args("${dir}/nan.wast" got)
if(NOT got STREQUAL "--fuel;5")
  message(STATUS "specfiles: runner args beside skips: got \"${got}\"")
  math(EXPR failed "${failed} + 1")
endif()
swashm_runner_skips("${dir}/missing.wast" got)
if(NOT got STREQUAL "")
  message(STATUS "specfiles: runner skips of a missing file: got \"${got}\"")
  math(EXPR failed "${failed} + 1")
endif()

# A script that reads its fuel, or runs out of it, says so by what it
# imports or expects; a mention in a comment is no use
file(WRITE "${dir}/reads.wast"
  "(module (import \"swashm\" \"fuel\" (func $fuel (result i64))))\n")
file(WRITE "${dir}/runsout.wast"
  "(assert_trap (invoke \"f\") \"out of fuel\")\n")
file(WRITE "${dir}/readsnot.wast"
  ";; out of fuel, or swashm.fuel\n(import \"swashm\" \"gc\" (func))\n")
foreach(c "reads;1" "runsout;1" "readsnot;0" "missing;0")
  list(GET c 0 stem)
  list(GET c 1 expect)
  swashm_runner_readsfuel("${dir}/${stem}.wast" got)
  if(NOT got STREQUAL expect)
    message(STATUS "specfiles: ${stem} reads its fuel: got \"${got}\"")
    math(EXPR failed "${failed} + 1")
  endif()
endforeach()

# M10: ";; runner digests: test" puts a script's digests on the test
# runner; neither other runner lines nor its absence do
file(WRITE "${dir}/collect.wast"
  ";; runner: --level 3.0\n;; runner digests: test\n(module)\n")
foreach(c "collect;1" "nan;0" "fuel;0" "missing;0")
  list(GET c 0 stem)
  list(GET c 1 expect)
  swashm_runner_testdigests("${dir}/${stem}.wast" got)
  if(NOT got STREQUAL expect)
    message(STATUS "specfiles: runner digests of ${stem}: got \"${got}\"")
    math(EXPR failed "${failed} + 1")
  endif()
endforeach()
swashm_runner_args("${dir}/collect.wast" got)
if(NOT got STREQUAL "--level;3.0")
  message(STATUS "specfiles: runner args beside digests: got \"${got}\"")
  math(EXPR failed "${failed} + 1")
endif()

# The scripts that force collections (swashm.collect) say so: their
# --plain digests would differ from the release runner's otherwise
file(GLOB_RECURSE ehs "${CMAKE_CURRENT_LIST_DIR}/wast/*.wast")
foreach(wast IN LISTS ehs)
  file(STRINGS "${wast}" uses REGEX "\"swashm\" \"collect\"")
  swashm_runner_testdigests("${wast}" got)
  if(NOT uses STREQUAL "" AND NOT got)
    message(STATUS "specfiles: ${wast} calls swashm.collect without "
                   "\";; runner digests: test\"")
    math(EXPR failed "${failed} + 1")
  endif()
endforeach()

# A reference digest applies to its own converter and to a pre-converted
# tree, which names none: swashm_add_spec_digests passes an omitted
# CONVERTER, an unset variable, as "${opt_CONVERTER}", which must read
# as empty rather than as the variable's name (no spec2-digest-ref on
# any matrix host).
file(WRITE "${dir}/ref.digest"
  "# tests/x.digest: made from y, 148 files, converted\n"
  "# by wast2json 1.0.42 --disable-x.\nfile a.json 0123\n")
file(WRITE "${dir}/bare.digest" "file a.json 0123\n")
function(specfiles_ref ref expect)
  cmake_parse_arguments(PARSE_ARGV 2 opt "" "CONVERTER" "")
  swashm_digest_ref_ok("${ref}" "${opt_CONVERTER}" ok made)
  if(NOT "${ok}:${made}" STREQUAL "${expect}")
    message(STATUS "specfiles: digest ref ${ARGN}: got \"${ok}:${made}\"")
    math(EXPR failed "${failed} + 1")
    set(failed ${failed} PARENT_SCOPE)
  endif()
endfunction()
foreach(c "wast2json 1.0.42;1:wast2json 1.0.42"
          "wast2json 1.0.41;0:wast2json 1.0.42"
          "-;1:wast2json 1.0.42")
  list(GET c 0 conv)
  list(GET c 1 expect)
  if(conv STREQUAL "-")
    specfiles_ref("${dir}/ref.digest" "${expect}")
  else()
    specfiles_ref("${dir}/ref.digest" "${expect}" CONVERTER "${conv}")
  endif()
endforeach()
specfiles_ref("${dir}/bare.digest" "1:")
specfiles_ref("${dir}/bare.digest" "0:" CONVERTER "wast2json 1.0.42")

# M9: a suite converted in part by wasm-tools names both converters,
# and a reference applies only to exactly those it names, wherever its
# comment lines wrap; a host with wabt alone matches neither.
set(both "wast2json 1.0.42, wasm-tools 1.264.0")
file(WRITE "${dir}/both.digest"
  "# tests/x.digest: made from y, 241 files outside gc/, converted by\n"
  "# wast2json 1.0.42 with the 3.0 flags and wasm-tools\n"
  "#   1.264.0 (tests/wasmtools.cmake).\nfile a.json 0123\n")
foreach(c "${both};1:${both}"
          "wast2json 1.0.42;0:${both}"
          "wast2json 1.0.42, wasm-tools 1.265.0;0:${both}"
          "-;1:${both}")
  list(GET c 0 conv)
  list(GET c 1 expect)
  if(conv STREQUAL "-")
    specfiles_ref("${dir}/both.digest" "${expect}")
  else()
    specfiles_ref("${dir}/both.digest" "${expect}" CONVERTER "${conv}")
  endif()
endforeach()
specfiles_ref("${dir}/ref.digest" "0:wast2json 1.0.42" CONVERTER "${both}")

# Which files wasm-tools converts: spec3's by the regex, tests/wast's
# types/ and eh/ (M10), never spec2's
set(re "^(ref|type-canon)\\.wast$|^exceptions/")
foreach(c "spec3;ref.wast;1" "spec3;ref_null.wast;0"
          "spec3;type-canon.wast;1" "spec3;exceptions/tag.wast;1"
          "spec3;simd/simd_lane.wast;0" "spec2;ref.wast;0"
          "wast;types/rec.wast;1" "wast;eh/throw.wast;1"
          "wast;fuel.wast;0" "wast;ref.wast;0")
  list(GET c 0 suite)
  list(GET c 1 rel)
  list(GET c 2 expect)
  swashm_wasm_tools_file("${suite}" "${rel}" "${re}" got)
  if(NOT got STREQUAL expect)
    message(STATUS "specfiles: wasm-tools file ${suite} ${rel}: got ${got}")
    math(EXPR failed "${failed} + 1")
  endif()
endforeach()
swashm_wasm_tools_file(spec3 ref.wast "" got)
if(NOT got STREQUAL "0")
  message(STATUS "specfiles: wasm-tools file with no regex: got ${got}")
  math(EXPR failed "${failed} + 1")
endif()

# wasmtools.cmake without wasm-tools writes the skip stub, never a
# conversion
file(WRITE "${dir}/w.wast" "(module)\n")
execute_process(
  COMMAND "${CMAKE_COMMAND}" -DWASM_TOOLS= "-DSRC=${dir}/w.wast"
          "-DOUT=${dir}/wt/w.json"
          -P "${CMAKE_CURRENT_LIST_DIR}/wasmtools.cmake"
  RESULT_VARIABLE rc OUTPUT_QUIET)
file(READ "${dir}/wt/w.json" got)
if(NOT rc EQUAL 0 OR NOT got MATCHES "\"swashm_skip\": \"wasm-tools not found\"")
  message(STATUS "specfiles: wasmtools.cmake without wasm-tools: ${got}")
  math(EXPR failed "${failed} + 1")
endif()

# With wasm-tools (WASM_TOOLS, when the build found it): the modules
# beside the JSON, named after it, and a stub with its error line for a
# script it cannot convert
if(NOT "${WASM_TOOLS}" STREQUAL "")
  file(REMOVE_RECURSE "${dir}/wt")
  file(WRITE "${dir}/w.wast"
    "(module (func (export \"f\") (result i32) (i32.const -9)))\n"
    "(assert_return (invoke \"f\") (i32.const -9))\n")
  file(WRITE "${dir}/bad.wast" "(module (func (i32.const)\n")
  foreach(stem w bad)
    execute_process(
      COMMAND "${CMAKE_COMMAND}" "-DWASM_TOOLS=${WASM_TOOLS}"
              "-DSRC=${dir}/${stem}.wast" "-DOUT=${dir}/wt/${stem}.json"
              -P "${CMAKE_CURRENT_LIST_DIR}/wasmtools.cmake"
      RESULT_VARIABLE rc OUTPUT_QUIET)
    if(NOT rc EQUAL 0)
      message(STATUS "specfiles: wasmtools.cmake on ${stem}.wast: ${rc}")
      math(EXPR failed "${failed} + 1")
    endif()
  endforeach()
  file(READ "${dir}/wt/w.json" got)
  if(NOT EXISTS "${dir}/wt/w.0.wasm" OR got MATCHES "swashm_skip" OR
     NOT got MATCHES "\"filename\": *\"w\\.0\\.wasm\"")
    message(STATUS "specfiles: wasm-tools conversion: ${got}")
    math(EXPR failed "${failed} + 1")
  endif()
  file(READ "${dir}/wt/bad.json" got)
  if(NOT got MATCHES "\"swashm_skip\": \"wasm-tools: [^\"]+\"")
    message(STATUS "specfiles: wasm-tools failure stub: ${got}")
    math(EXPR failed "${failed} + 1")
  endif()
endif()

if(failed GREATER 0)
  message(FATAL_ERROR "specfiles: ${failed} check(s) failed")
endif()
message(STATUS "specfiles: ok")
