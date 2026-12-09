# specfiles.cmake: the spec suites' file helpers (tests/CMakeLists.txt)
#
# No targets or tests here, so specfiles_test.cmake can run these in
# script mode (CTest runner/specfiles).
#
# This is free and unencumbered software released into the public domain.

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

# Whether a reference digest file, ref, applies to a suite converted by
# converter ("wast2json VERSION"), into out: it does when it names that
# converter in a "# ... wast2json VERSION" comment line, or when
# converter is empty, a tree converted elsewhere, taken to be from the
# converter the reference names (tools/remote/pack.sh converts on the
# machine that made the references). made gets the name the reference
# gives, empty when none.
function(swashm_digest_ref_ok ref converter out made)
  file(STRINGS "${ref}" line REGEX "^#.* wast2json [0-9.]+")
  string(REGEX MATCH "wast2json [0-9.]+" name "${line}")
  set(ok 0)
  if("${converter}" STREQUAL "" OR "${converter}" STREQUAL "${name}")
    set(ok 1)
  endif()
  set(${out} ${ok} PARENT_SCOPE)
  set(${made} "${name}" PARENT_SCOPE)
endfunction()
