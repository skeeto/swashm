# gateselftest.cmake: the harden, verifier size, interfaces and design
# files gates' self-test
#
#   cmake -DDIR=scratch -DTOOLS=tools -P gateselftest.cmake
#
# Writes fixtures under DIR and runs harden.cmake, verifiersize.cmake,
# interfaces.cmake and designfiles.cmake on them, failing unless each
# gate passes at its limit, fails one past it with the right count, and
# fails a verify.cpp without its headings. interfaces.cmake must pass a
# design naming every prototype, ignoring definitions and comments, and
# fail one missing a prototype, a design without §12.3, and a defs.cpp
# with no prototypes. designfiles.cmake must pass a design naming a
# tree's files, areas and targets, and fail one losing any of them, the
# digest constants or §9.5, and a tree with no unit fragment.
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

# interfaces: 20 prototypes, one split over two lines, plus definitions
# and a commented-out prototype that must not count
set(idefs "[[maybe_unused]] static i32 vtwidth(ValType t)\n{\n    return 1;\n}\n")
foreach(i RANGE 1 19)
  string(APPEND idefs "[[maybe_unused]] static void proto${i}(Xlat *);\n")
endforeach()
string(APPEND idefs "[[maybe_unused]]\nstatic swashm_Load *split(Arena *perm,\n"
       "                            i32 n);   // two lines\n"
       "//   static Exn *exnget(ExnHeap *, u64 w);\n"
       "[[maybe_unused]] static Code *codeat(Cell *ip)\n{ return 0; }\n")
file(WRITE "${DIR}/defs.cpp" "${idefs}")
set(isec "")
foreach(i RANGE 1 19)
  string(APPEND isec "static void proto${i}(Xlat *);\n")
endforeach()
set(ihead "# d\n\n### 12.3 Interfaces\n\n```cpp\n")
set(itail "```\n\n### 12.4 Dependencies\n\nsplit(\n")
file(WRITE "${DIR}/ok.md" "${ihead}${isec}static Load *split(Arena *);\n${itail}")
file(WRITE "${DIR}/short.md" "${ihead}${isec}${itail}")
string(REPLACE "### 12.3 Interfaces" "### 12.3 Interface" nosec "${ihead}")
file(WRITE "${DIR}/nosec.md" "${nosec}${isec}static Load *split(Arena *);\n${itail}")
expect(interfaces.cmake pass "-DDEFS=${DIR}/defs.cpp" "-DDESIGN=${DIR}/ok.md")
expect(interfaces.cmake "missing from design .*12.3: split"
       "-DDEFS=${DIR}/defs.cpp" "-DDESIGN=${DIR}/short.md")
expect(interfaces.cmake "no .*12.3 in"
       "-DDEFS=${DIR}/defs.cpp" "-DDESIGN=${DIR}/nosec.md")
expect(interfaces.cmake "only 0 prototypes"
       "-DDEFS=${DIR}/ok.md" "-DDESIGN=${DIR}/ok.md")

# designfiles: a tree of two unit fragments, two fuzz targets (one under
# §1.1's glob), a test source and the digest constants, against a design
# naming them all, then designs that each lose one
set(droot "${DIR}/designtree")
file(REMOVE_RECURSE "${droot}")
file(WRITE "${droot}/tests/unit_a.inc" "")
file(WRITE "${droot}/tests/unit_a_b.inc" "")
file(WRITE "${droot}/tests/x.c" "")
file(WRITE "${droot}/fuzz/fuzz_t.cpp" "")
file(WRITE "${droot}/fuzz/fuzz_u.cpp" "")
file(WRITE "${droot}/tests/spectest.cpp"
  "enum {\n    DIGEST_INIT = 0x2a,\n};\n\n"
  "static u64 digbyte(u64 h, u8 b)\n{\n    return (h ^ b) * 987654321u;\n}\n")
string(CONCAT d11 "# d\n\n### 1.1 Files\n\n```\ntests/x.c    a test\n"
        "tests/spectest.cpp the runner\n"
        "tests/unit_*.inc   fragments: a,\n                   a_b\n"
        "fuzz/fuzz_*.cpp    targets\n```\n\n")
set(d93 "### 9.3 Tests\n\n| `unit_a.inc` | a |\n| `unit_a_b.inc` | b |\n\n")
set(d95 "### 9.5 Fuzzing\n\n| `fuzz_t` | t |\n| `fuzz_u` | u |\n\n")
set(dig "### 17 Notes\n\nh starts at 0x2a, times 987654321.\n")
file(WRITE "${DIR}/dok.md" "${d11}${d93}${d95}${dig}")
string(REPLACE "tests/x.c " "tests/y.c " nox "${d11}")
file(WRITE "${DIR}/dnox.md" "${nox}${d93}${d95}${dig}")
string(REPLACE "a,\n" "\n" noarea "${d11}")
file(WRITE "${DIR}/dnoarea.md" "${noarea}${d93}${d95}${dig}")
string(REPLACE "| `unit_a_b.inc` | b |\n" "" no93 "${d93}")
file(WRITE "${DIR}/dno93.md" "${d11}${no93}${d95}${dig}")
string(REPLACE "| `fuzz_u` | u |\n" "| `fuzz_uu` | u |\n" no95 "${d95}")
file(WRITE "${DIR}/dno95.md" "${d11}${d93}${no95}${dig}")
string(REPLACE " 0x2a," " 0x2b," wrongdig "${dig}")
file(WRITE "${DIR}/ddig.md" "${d11}${d93}${d95}${wrongdig}")
file(WRITE "${DIR}/dnosec.md" "${d11}${d93}${dig}")
set(dargs "-DROOT=${droot}")
expect(designfiles.cmake pass ${dargs} "-DDESIGN=${DIR}/dok.md")
expect(designfiles.cmake "missing from the design: 1.1:tests/x.c\n"
       ${dargs} "-DDESIGN=${DIR}/dnox.md")
expect(designfiles.cmake "missing from the design: 1.1:a\n"
       ${dargs} "-DDESIGN=${DIR}/dnoarea.md")
expect(designfiles.cmake "missing from the design: 9.3:unit_a_b.inc\n"
       ${dargs} "-DDESIGN=${DIR}/dno93.md")
expect(designfiles.cmake "missing from the design: 9.5:fuzz_u\n"
       ${dargs} "-DDESIGN=${DIR}/dno95.md")
expect(designfiles.cmake "missing from the design: digest:0x2a,987654321"
       ${dargs} "-DDESIGN=${DIR}/ddig.md")
expect(designfiles.cmake "no section 9.5 in" ${dargs} "-DDESIGN=${DIR}/dnosec.md")
expect(designfiles.cmake "no tests/unit_.*inc under"
       "-DROOT=${DIR}/nonesuch" "-DDESIGN=${DIR}/dok.md")

if(failures)
  message(FATAL_ERROR "gateselftest:${failures}")
endif()
message(STATUS "gateselftest: the four gates hold their limits")
