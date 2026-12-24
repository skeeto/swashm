# digest.cmake: one spec run's digest file, compared with another's
#
#   cmake -DRUNNER=exe -DARGS="options" -DFILES=list -DOUT=file
#         [-DREF=file] -P digest.cmake
#   cmake -DOUT=file -DREF=file -P digest.cmake
#
# Runs RUNNER with ARGS, split as a Unix shell would, then --digest and
# the JSON files named one per line in FILES, and fails unless it exits
# 0, printing the lines that say why. Writes its digest lines to OUT:
# one per file, "SUITEPATH: digest: HEX commands N", sorted, then
# "total: digest HEX files R" (tests/spectest.cpp, format 1). Nothing in
# them depends on the host, the build tree or the order of FILES, so
# G-det compares spec2-digest's OUT between hosts with diff (§9.7). With
# REF, another run's file, fails unless OUT is the same, naming each
# file whose line differs: a mode that must change nothing observable
# (tests/CMakeLists.txt). Without RUNNER, only compares an existing OUT
# with REF: a committed reference, such as tests/spec2.digest, whose
# lines starting with "#" are comments.
#
# This is free and unencumbered software released into the public domain.
cmake_minimum_required(VERSION 3.21)

set(need RUNNER FILES OUT)
if(NOT DEFINED RUNNER)
  set(need OUT REF)
endif()
foreach(v IN LISTS need)
  if(NOT DEFINED ${v})
    message(FATAL_ERROR "usage: cmake -DRUNNER=exe -DARGS=options "
                        "-DFILES=list -DOUT=file [-DREF=file] -P digest.cmake\n"
                        "       cmake -DOUT=file -DREF=file -P digest.cmake")
  endif()
endforeach()

# The lines of a digest file, comments left out.
function(digest_lines path out)
  file(STRINGS "${path}" lines)
  list(FILTER lines EXCLUDE REGEX "^#")
  set(${out} "${lines}" PARENT_SCOPE)
endfunction()

if(NOT DEFINED RUNNER)
  digest_lines("${OUT}" digests)
  set(note "\nIf the change is intended, copy ${OUT} over it, keeping "
           "its comment lines, and say why in the commit.")
else()
  separate_arguments(args UNIX_COMMAND "${ARGS}")
  file(STRINGS "${FILES}" files)

  execute_process(
    COMMAND "${RUNNER}" ${args} --digest ${files}
    OUTPUT_VARIABLE out
    ERROR_VARIABLE err
    RESULT_VARIABLE rc)
  string(REGEX MATCHALL "[^\n]*\n" lines "${out}")
  set(digests "")
  set(total "")
  set(why "")
  foreach(line IN LISTS lines)
    string(STRIP "${line}" line)
    if(line MATCHES "^total: digest ")
      set(total "${line}")
    elseif(line MATCHES "^[^ ]+: digest: ")
      list(APPEND digests "${line}")
    elseif(line MATCHES
           ": (failed|swap|text|unpaid|alloc|chunk|error|skipped): " OR
           line MATCHES ": setup failed: " OR line MATCHES "^total: ")
      string(APPEND why "${line}\n")
    endif()
  endforeach()
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "digest: ${RUNNER} ${ARGS} exited ${rc}\n${why}${err}")
  endif()
  list(SORT digests)
  list(APPEND digests "${total}")
  list(JOIN digests "\n" text)
  file(WRITE "${OUT}" "${text}\n")
  message(STATUS "digest: ${total}")
  set(note "")
endif()

if(DEFINED REF)
  digest_lines("${REF}" want)
  set(got ${digests})
  set(diff "")
  foreach(line IN LISTS got)
    if(NOT line IN_LIST want)
      string(APPEND diff "  ${line}\n")
    endif()
  endforeach()
  foreach(line IN LISTS want)
    if(NOT line IN_LIST got)
      string(APPEND diff "  expected ${line}\n")
    endif()
  endforeach()
  if(NOT diff STREQUAL "")
    message(FATAL_ERROR "digest: ${OUT} differs from ${REF}:\n${diff}"
                        ${note})
  endif()
  message(STATUS "digest: the same as ${REF}")
endif()
