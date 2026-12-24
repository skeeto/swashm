# specfiles.cmake: the spec suites' file helpers (tests/CMakeLists.txt)
#
# No targets or tests here, so specfiles_test.cmake can run these in
# script mode (CTest runner/specfiles).
#
# This is free and unencumbered software released into the public domain.
cmake_minimum_required(VERSION 3.21)

# The files under dir ending in ext (".wast", ".json"), relative to dir
# and sorted, leaving out every path with a component that starts with a
# dot: macOS tar adds an AppleDouble ._X.json beside each file with
# extended attributes, which would become a failing test and change
# spec2's count of 90.
function(swashm_spec_files dir ext out)
  set(depends CONFIGURE_DEPENDS)
  if(CMAKE_SCRIPT_MODE_FILE)
    set(depends "")
  endif()
  file(GLOB_RECURSE all ${depends} RELATIVE "${dir}" "${dir}/*${ext}")
  set(files "")
  foreach(rel IN LISTS all)
    if(NOT rel MATCHES "(^|/)\\.")
      list(APPEND files "${rel}")
    endif()
  endforeach()
  list(SORT files)
  set(${out} "${files}" PARENT_SCOPE)
endfunction()

# The runner arguments a script of swashm's own asks for, such as --fuel,
# with lines ";; runner: ARGS". The JSON does not carry them, so a
# pre-converted tree reads them from the .wast beside tests/wast.
function(swashm_runner_args wast out)
  set(extra "")
  if(EXISTS "${wast}")
    file(STRINGS "${wast}" lines REGEX "^;; runner: ")
    foreach(line IN LISTS lines)
      string(REGEX REPLACE "^;; runner: " "" line "${line}")
      separate_arguments(args UNIX_COMMAND "${line}")
      list(APPEND extra ${args})
    endforeach()
  endif()
  set(${out} "${extra}" PARENT_SCOPE)
endfunction()

# The runner modes (SWASHM_SPEC_MODES entries) a script of swashm's own
# leaves out, with lines ";; runner skips: MODE...": a script that
# checks NaN bits that only some operations canonicalize has no
# --canon run, for instance.
function(swashm_runner_skips wast out)
  set(skips "")
  if(EXISTS "${wast}")
    file(STRINGS "${wast}" lines REGEX "^;; runner skips: ")
    foreach(line IN LISTS lines)
      string(REGEX REPLACE "^;; runner skips: " "" line "${line}")
      separate_arguments(modes UNIX_COMMAND "${line}")
      list(APPEND skips ${modes})
    endforeach()
  endif()
  set(${out} "${skips}" PARENT_SCOPE)
endfunction()

# Whether a script of swashm's own sees how much fuel it has used, by
# swashm.fuel or by running out, so that forced collections, which move
# later ones, change its outcomes, or keep it from ending: it gets no
# gcstops test. out is 1 or 0.
function(swashm_runner_readsfuel wast out)
  set(uses "")
  if(EXISTS "${wast}")
    file(STRINGS "${wast}" uses REGEX "\"swashm\" \"fuel\"|\"out of fuel\"")
  endif()
  set(r 0)
  if(NOT uses STREQUAL "")
    set(r 1)
  endif()
  set(${out} ${r} PARENT_SCOPE)
endfunction()

# Whether a script of swashm's own has its mode digests made by the
# runner with the test hooks, swashm-spectest-test, in every mode, with
# a line ";; runner digests: test" (M10): one whose swashm.collect
# forces collections there alone, which move later collections' work
# and so its fuel, would otherwise differ between --plain, which needs
# the hooks, and the others. out is 1 or 0.
function(swashm_runner_testdigests wast out)
  set(r 0)
  if(EXISTS "${wast}")
    file(STRINGS "${wast}" lines REGEX "^;; runner digests: ")
    foreach(line IN LISTS lines)
      string(REGEX REPLACE "^;; runner digests: " "" line "${line}")
      separate_arguments(words UNIX_COMMAND "${line}")
      foreach(w IN LISTS words)
        if(w STREQUAL "test")
          set(r 1)
        else()
          message(FATAL_ERROR "swashm: ${wast}: unknown runner digests "
                              "word: ${w}")
        endif()
      endforeach()
    endforeach()
  endif()
  set(${out} ${r} PARENT_SCOPE)
endfunction()

# Whether a suite's file, rel (relative to the suite's tree), is
# converted by wasm-tools rather than wast2json (§9.2, M9): in spec3,
# when rel matches regex (SWASHM_WASM_TOOLS_FILES); in wast, swashm's
# own scripts, every file under types/ (M9), eh/ (M10) and gc/ (M11).
# Never in spec2, which is wabt's alone.
function(swashm_wasm_tools_file suite rel regex out)
  set(r 0)
  if(suite STREQUAL "spec3" AND NOT regex STREQUAL "" AND
     rel MATCHES "${regex}")
    set(r 1)
  elseif(suite STREQUAL "wast" AND rel MATCHES "^(types|eh|gc)/")
    set(r 1)
  endif()
  set(${out} ${r} PARENT_SCOPE)
endfunction()

# Whether a reference digest file, ref, applies to a suite converted by
# converter, into out. converter is "wast2json VERSION", or for a suite
# that wasm-tools converted in part, "wast2json VERSION, wasm-tools
# VERSION" (M9). The reference names its converters in "#" comment
# lines, anywhere in them ("converted by wast2json 1.0.42 ... and
# wasm-tools 1.264.0", wrapped as it may be), and applies when they are
# exactly converter's: both, or wast2json's alone. An empty converter,
# a tree converted elsewhere, is taken to be from the converters the
# reference names (tools/remote/pack.sh converts on the machine that
# made the references). made gets the name the reference gives, in
# converter's form, empty when none.
function(swashm_digest_ref_ok ref converter out made)
  file(STRINGS "${ref}" lines REGEX "^#")
  list(JOIN lines " " text)
  string(REGEX REPLACE "[ \t#]+" " " text "${text}")
  string(REGEX MATCH "wast2json [0-9.]*[0-9]" name "${text}")
  string(REGEX MATCH "wasm-tools [0-9.]*[0-9]" wt "${text}")
  if(NOT name STREQUAL "" AND NOT wt STREQUAL "")
    string(APPEND name ", ${wt}")
  endif()
  set(ok 0)
  if("${converter}" STREQUAL "" OR "${converter}" STREQUAL "${name}")
    set(ok 1)
  endif()
  set(${out} ${ok} PARENT_SCOPE)
  set(${made} "${name}" PARENT_SCOPE)
endfunction()
