# specfiles_test.cmake: specfiles.cmake's helpers on a scratch tree
#
#   cmake -DWORK=dir -P specfiles_test.cmake
#
# This is free and unencumbered software released into the public domain.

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

if(failed GREATER 0)
  message(FATAL_ERROR "specfiles: ${failed} check(s) failed")
endif()
message(STATUS "specfiles: ok")
