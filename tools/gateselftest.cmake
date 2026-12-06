# gateselftest.cmake: the harden and verifier size gates' self-test
#
#   cmake -DDIR=scratch -DTOOLS=tools -P gateselftest.cmake
#
# Writes fixtures under DIR and runs harden.cmake and verifiersize.cmake
# on them, failing unless each gate passes at its limit, fails one past
# it with the right count, and fails a verify.cpp without its headings.
# The harden fixture also holds what must not count: the #define, an
# identifier ending in harden, and a .h file outside the glob.
#
# This is free and unencumbered software released into the public domain.

if(NOT DIR OR NOT TOOLS)
  message(FATAL_ERROR
    "usage: cmake -DDIR=scratch -DTOOLS=tools -P gateselftest.cmake")
endif()
set(failures "")

# Runs gate script with args; want is "pass" or a regex its failure
# output must match.
function(expect script want)
  execute_process(
    COMMAND "${CMAKE_COMMAND}" ${ARGN} -P "${TOOLS}/${script}"
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE out)
  if(want STREQUAL "pass")
    if(NOT rc EQUAL 0)
      set(bad "${script} ${ARGN}: failed:\n${out}")
    endif()
  elseif(rc EQUAL 0)
    set(bad "${script} ${ARGN}: passed:\n${out}")
  elseif(NOT out MATCHES "${want}")
    set(bad "${script} ${ARGN}: no \"${want}\":\n${out}")
  endif()
  if(bad)
    set(failures "${failures}\n${bad}" PARENT_SCOPE)
  endif()
endfunction()

# harden: 7 sites in a .cpp, 4 in a .inc, 11 in all
set(hdir "${DIR}/harden")
file(REMOVE_RECURSE "${hdir}")
file(WRITE "${hdir}/a.cpp" "#define harden(c)    while (!(c)) __builtin_trap()
harden(a); harden(b);
    harden(c);              // one
static void f() { if (x) harden(d); }
#define CHECK(x) harden(x); \\
    harden(x+1)
unharden(e); xharden(f);
")
file(APPEND "${hdir}/a.cpp" "(harden(g))\n")
file(WRITE "${hdir}/b.inc" "harden(h)\nharden(i) harden(j)\n  harden(k);\n")
file(WRITE "${hdir}/c.h" "harden(l)\n")
expect(harden.cmake pass "-DSRC=${hdir}" -DMAX=11)
expect(harden.cmake "harden: 11 sites, over 10:.*a.cpp: 7.*b.inc: 4"
       "-DSRC=${hdir}" -DMAX=10)

# verifier size: a section of exactly 601 lines, blank lines included
set(vfile "${DIR}/verify.cpp")
set(body "// verify.cpp\n\n\n// The verifier\n")
foreach(i RANGE 2 601)
  math(EXPR odd "${i} % 3")
  if(odd EQUAL 0)
    string(APPEND body "\n")
  else()
    string(APPEND body "static int v${i};\n")
  endif()
endforeach()
string(APPEND body "// The linker\n\nstatic int l;\n")
file(WRITE "${vfile}" "${body}")
expect(verifiersize.cmake pass "-DFILE=${vfile}" -DMAX=601)
expect(verifiersize.cmake "the verifier is 601 lines, over 600"
       "-DFILE=${vfile}" -DMAX=600)
string(REPLACE "// The linker\n" "// The Linker\n" renamed "${body}")
file(WRITE "${DIR}/noheading.cpp" "${renamed}")
expect(verifiersize.cmake "no verifier section"
       "-DFILE=${DIR}/noheading.cpp" -DMAX=600)

if(failures)
  message(FATAL_ERROR "gateselftest:${failures}")
endif()
message(STATUS "gateselftest: both gates hold their limits")
