# gateselftest.cmake: the harden, verifier size, interfaces, design
# files and design code gates' self-test
#
#   cmake -DDIR=scratch -DTOOLS=tools -P gateselftest.cmake
#
# Writes fixtures under DIR and runs harden.cmake, verifiersize.cmake,
# interfaces.cmake, designfiles.cmake and designcode.cmake on them, failing unless each
# gate passes at its limit, fails one past it with the right count, and
# fails a verify.cpp without its headings. interfaces.cmake must pass a
# design naming every prototype, ignoring definitions and comments, and
# fail one missing a prototype, a design without §12.3, and a defs.cpp
# with no prototypes. designfiles.cmake must pass a design naming a
# tree's files, areas and targets, and fail one losing any of them, the
# digest constants or §9.5, and a tree with no unit fragment.
# designcode.cmake must pass a design agreeing with a small tree, and
# fail each disagreement it checks (a script that states no CMake
# version; M10: a missing §6.13 item, a stale
# "until Mk", §7.4's status list, §11.7's classes, tail calls and pin
# count; M12: an M11 layout phrase, a gate round record without
# G-fuzz), a design without §7.4 and a tree without swashm.h.
# The harden fixture also holds what must not count: the #define, an
# identifier ending in harden, and a .h file outside the glob.
#
# This is free and unencumbered software released into the public domain.
cmake_minimum_required(VERSION 3.21)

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
       "[[maybe_unused]] static Code *codeat(Cell *ip)\n{ return 0; }\n"
       "[[gnu::noinline, gnu::used]]\nstatic void noin(u64 *);\n")
file(WRITE "${DIR}/defs.cpp" "${idefs}")
set(isec "")
foreach(i RANGE 1 19)
  string(APPEND isec "static void proto${i}(Xlat *);\n")
endforeach()
set(ihead "# d\n\n### 12.3 Interfaces\n\n```cpp\n")
set(itail "```\n\n### 12.4 Dependencies\n\nsplit(\n")
string(APPEND isec "static void noin(u64 *);\n")
file(WRITE "${DIR}/ok.md" "${ihead}${isec}static Load *split(Arena *);\n${itail}")
file(WRITE "${DIR}/short.md" "${ihead}${isec}${itail}")
string(REPLACE "static void noin(u64 *);\n" "" nonoin "${isec}")
file(WRITE "${DIR}/nonoin.md" "${ihead}${nonoin}static Load *split(Arena *);\n${itail}")
string(REPLACE "### 12.3 Interfaces" "### 12.3 Interface" nosec "${ihead}")
file(WRITE "${DIR}/nosec.md" "${nosec}${isec}static Load *split(Arena *);\n${itail}")
expect(interfaces.cmake pass "-DDEFS=${DIR}/defs.cpp" "-DDESIGN=${DIR}/ok.md")
expect(interfaces.cmake "missing from design .*12.3: split"
       "-DDEFS=${DIR}/defs.cpp" "-DDESIGN=${DIR}/short.md")
expect(interfaces.cmake "missing from design .*12.3: noin"
       "-DDEFS=${DIR}/defs.cpp" "-DDESIGN=${DIR}/nonoin.md")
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

# designcode: a tree with a version, run()'s macros and host call and
# h_tail.inc's copy, a verifier table and helper, a regress directory,
# two sources, a baseline and run.py's GC limit, against a design that
# agrees, then designs and trees that each break one (codetree3: the
# copy drifts)
set(croot "${DIR}/codetree")
file(REMOVE_RECURSE "${croot}")
file(WRITE "${croot}/swashm.h" "#define SWASHM_VERSION      \"1.2.3\"\n")
file(WRITE "${croot}/CMakeLists.txt" "cmake_minimum_required(VERSION 3.21)\n"
  "project(swashm VERSION 1.2.3 LANGUAGES CXX)\n")
file(WRITE "${croot}/tools/x.cmake" "# x\ncmake_minimum_required(VERSION 3.21)\n")
file(WRITE "${croot}/doc/embedding.md" "  GIT_TAG        v1.2.3)\n")
file(WRITE "${croot}/src/interp.cpp"
  "    #define OA        fp[ip[1].r.a]\n    #define NEXT(n)   goto *ip->h\n"
  "    #  define PUT(e)  acc = (e)\n    #define TRAP(k)   goto trap\n"
  "    #include \"h_ctl.inc\"\n    #define LATER 1\n"
  "  hostcall:                     // f\n    SYNC;\n"
  "    fuel = (i64)t0;   // the next slice\n    ip = e;\n    goto *ip->h;\n"
  "static i32 callhostfn(swashm_Exec *x)\n{\n"
  "    if (ip->h==x->calli) {\n    }\n    hc.npins = s->exns.npins;\n}\n"
  "static i32 callhostfell(swashm_Exec *x)\n{\n"
  "    switch (status) {\n"
  "    case SWASHM_BADCALL:    // a\n        return status;\n"
  "    case SWASHM_OOM:\n    case SWASHM_TRAP:\n        return status;\n"
  "    }\n}\n")
file(WRITE "${croot}/src/exn.cpp"
  "// exn.cpp\nstatic b32 exntailcall(Cell *ip)\n{\n"
  "    return ip->h==labels[IR_TCALLX] || ip->h==labels[IR_TCALLR];\n}\n")
file(WRITE "${croot}/src/h_x.inc" "  otherhost:   // a copy\n    goto *ip->h;\n")
file(WRITE "${croot}/src/h_tail.inc"
  "#if TAILHOSTCOPY\n  tailhost:    // a copy\n    SYNC;\n"
  "    fuel = (i64)t0;\n    ip = e;\n    goto *ip->h;\n#endif\n")
file(WRITE "${croot}/src/irops_x.inc"
  "IR(CALLI,   CALLI, 1, CALLS|X2FTABLE)\nIR(ADD,     X, 1, 0)\n")
file(WRITE "${croot}/tests/CMakeLists.txt"
  "set(swashm_spectimeout 300)\n  if(suite MATCHES \"^(wast|spec2)$\")\n"
  "    list(APPEND specargs --strict-text --strict-swaps)\n"
  "add_test(NAME smith-census COMMAND swashm-smith)\n")
file(WRITE "${croot}/src/verify.cpp"
  "// The rules:\n// - Things (M3, §1.1): they hold.\n"
  "static constexpr Packs packs{mkpacks()};\n"
  "static b32 verify(swashm_Module *m, Code *c)\n{\n"
  "    return accfield(c->n) && local(c);\n}\n"
  "static void linkcode(swashm_Module *m)\n{\n"
  "    if (op==IR_CALL || op==IR_TCALL) {\n    }\n}\n")
file(WRITE "${croot}/src/defs.cpp"
  "// The contract\n"
  "[[maybe_unused]] static constexpr i32 accfield(u32 flags)\n{\n}\n"
  "static constexpr i32 exnclasses[EXN_NCLASS] = {\n    16, 32,\n};\n")
file(WRITE "${croot}/fuzz/regress/fuzz_t/x" "")
file(WRITE "${croot}/bench/run.py" "GC_JUDGED = {\"gc_tree\"}\nGC_LIMIT = 1.30\n")
file(WRITE "${croot}/bench/baseline.md"
  "Runs: clang 2 runs, worst 1.1x (a 0.5 s arm)\nand 1.2x. GCC 1 runs, worst 1.0x; done.\n")
set(c71 "### 7.1 Dispatch\n\n`OA`, `NEXT`, `PUT` and `TRAP`.\n\n")
string(CONCAT c74 "### 7.4 Host calls\n\n```cpp\n  hostcall:\n    SYNC;\n"
        "    fuel = (i64)t0;\n    ip = e;   // resume\n    goto *ip->h;\n```\n\n"
        "1. Folds.\n2. For `CALLI` the slot.\n3. Calls.\n\n"
        "At `hoststatus`:\n- `TRAP` traps.\n- `BADCALL` too.\n\n")
string(CONCAT c613 "### 6.13 The verifier\n\n`packs` and `accfield(flags)`.\n"
        "- **Tables.** `CALLI`'s.\n- **Things** (M3, §1.1): hold.\n"
        "- **The rest.**, until M4\n\n"
        "**The linker** rewrites `CALL` and `TCALL`.\n\n")
string(CONCAT c95 "### 7.3 Calls\n\n`otherhost` and `tailhost` copy it.\n\n"
        "### 9.2 Runner\n\n| `--strict-text` | `spec2/` and `wast/` |\n\n"
        "**CTest wiring**: `TIMEOUT 300`.\n\n"
        "### 9.3 Tests\n\n| `smith-census` | it |\n\n"
        "### 9.5 Fuzzing\n\n`fuzz_t` has some.\n\n")
string(CONCAT c12 "### 11.8 GC\n\nThe kernels run within 1.30x of\ntheir twins; 1.15x is an aim.\n\n"
        "### 12.1 Rules\n\n`src/interp.cpp`\n\n### 12.2 M\n\n"
        "Gate: the `gc_*` kernels within 1.30x of their twins.\n\n"
        "| `verify.cpp`, `defs.cpp`, `exn.cpp` |\n\n**M6: x.**\n\n| a | `h_x.inc`, `h_tail.inc` |\n"
        "| b | `irops_x.inc` |\n\nResult: two agents (a, b).\n\n"
        "**M11 gate round w1** (x): passes.\n\n"
        "**M12 gate round r0** (x): passes; G-fuzz owed.\n\n")
string(CONCAT c117 "### 11.7 Exceptions\n\n1. Search, past `TCALLX` or `TCALLR`.\n"
        "2. Room.\n\n- **Size classes** run from 16 B.\n"
        "`callhostfn` saves the\n  pin count.\n\n")
string(APPEND c12 "${c117}")
string(CONCAT c14 "\n### 1.4 CMake\n\ncmake_minimum_required(VERSION 3.21)  # why\n"
        "project(swashm VERSION 1.2.3 LANGUAGES CXX)\n\n")
file(WRITE "${DIR}/cok.md" "${c14}${c613}${c71}${c74}${c95}${c12}")
string(REPLACE "1.2.3" "1.2.4" cver "${c14}")
file(WRITE "${DIR}/cver.md" "${cver}${c613}${c71}${c74}${c95}${c12}")
string(REPLACE "3.21" "3.20" cmin "${c14}")
file(WRITE "${DIR}/cmin.md" "${cmin}${c613}${c71}${c74}${c95}${c12}")
string(REPLACE "`PUT` and " "" c71put "${c71}")
file(WRITE "${DIR}/c71.md" "${c14}${c613}${c71put}${c74}${c95}${c12}")
string(REPLACE "    ip = e;" "    ip = e;\n    ACCKILL;" c74k "${c74}")
file(WRITE "${DIR}/c74.md" "${c14}${c613}${c71}${c74k}${c95}${c12}")
string(REPLACE "`packs` and " "" c613t "${c613}")
file(WRITE "${DIR}/c613.md" "${c14}${c613t}${c71}${c74}${c95}${c12}")
string(REPLACE " and `accfield(flags)`" "" c613h "${c613}")
file(WRITE "${DIR}/c613h.md" "${c14}${c613h}${c71}${c74}${c95}${c12}")
string(REPLACE "has some" "has none" c95n "${c95}")
file(WRITE "${DIR}/c95.md" "${c14}${c613}${c71}${c74}${c95n}${c12}")
string(REPLACE ", `defs.cpp`" "" c12d "${c12}")
file(WRITE "${DIR}/c12.md" "${c14}${c613}${c71}${c74}${c95}${c12d}")
file(WRITE "${DIR}/crep.md"
  "${c14}${c613}${c71}${c74}${c95}${c12}Notes for the lead to take or leave.\n")
file(WRITE "${DIR}/cno74.md" "${c14}${c613}${c71}${c95}${c12}")
string(REPLACE " and `TCALL`" "" c613lk "${c613}")
file(WRITE "${DIR}/c613lk.md" "${c14}${c613lk}${c71}${c74}${c95}${c12}")
string(REPLACE "`CALLI`'s" "CALLI's" c613ft "${c613}")
file(WRITE "${DIR}/c613ft.md" "${c14}${c613ft}${c71}${c74}${c95}${c12}")
string(REPLACE "For `CALLI` the" "For the" c742 "${c74}")
file(WRITE "${DIR}/c742.md" "${c14}${c613}${c71}${c742}${c95}${c12}")
string(REPLACE "`otherhost`" "it" c73 "${c95}")
file(WRITE "${DIR}/c73.md" "${c14}${c613}${c71}${c74}${c73}${c12}")
string(REPLACE " and `wast/`" "" c92s "${c95}")
file(WRITE "${DIR}/c92s.md" "${c14}${c613}${c71}${c74}${c92s}${c12}")
string(REPLACE "TIMEOUT 300" "TIMEOUT 30" c92t "${c95}")
file(WRITE "${DIR}/c92t.md" "${c14}${c613}${c71}${c74}${c92t}${c12}")
string(REPLACE "`smith-census`" "census" c93 "${c95}")
file(WRITE "${DIR}/c93.md" "${c14}${c613}${c71}${c74}${c93}${c12}")
string(REPLACE "| b |" "| c |" c122 "${c12}")
file(WRITE "${DIR}/c122.md" "${c14}${c613}${c71}${c74}${c95}${c122}")
string(REPLACE "**Things** (M3" "**Things** (M2" c613i "${c613}")
file(WRITE "${DIR}/c613i.md" "${c14}${c613i}${c71}${c74}${c95}${c12}")
string(REPLACE "until M4" "until M3" c613u "${c613}")
file(WRITE "${DIR}/c613u.md" "${c14}${c613u}${c71}${c74}${c95}${c12}")
string(REPLACE "`BADCALL`" "BADCALL" c74s "${c74}")
file(WRITE "${DIR}/c74s.md" "${c14}${c613}${c71}${c74s}${c95}${c12}")
string(REPLACE "from 16 B" "from 32 B" c117c "${c12}")
file(WRITE "${DIR}/c117c.md" "${c14}${c613}${c71}${c74}${c95}${c117c}")
string(REPLACE " or `TCALLR`" "" c117t "${c12}")
file(WRITE "${DIR}/c117t.md" "${c14}${c613}${c71}${c74}${c95}${c117t}")
string(REPLACE "`callhostfn` saves" "`callhost` saves" c117p "${c12}")
file(WRITE "${DIR}/c117p.md" "${c14}${c613}${c71}${c74}${c95}${c117p}")
string(REPLACE "within 1.30x of\ntheir" "within 1.15x of\ntheir" c118 "${c12}")
file(WRITE "${DIR}/c118.md" "${c14}${c613}${c71}${c74}${c95}${c118}")
string(REPLACE "kernels within 1.30x" "kernels within 1.15x" c122g "${c12}")
file(WRITE "${DIR}/c122g.md" "${c14}${c613}${c71}${c74}${c95}${c122g}")
string(REPLACE "; G-fuzz owed" "" c122f "${c12}")
file(WRITE "${DIR}/c122f.md" "${c14}${c613}${c71}${c74}${c95}${c122f}")
file(WRITE "${DIR}/cm11.md"
  "${c14}${c613}${c71}${c74}${c95}${c12}Kept at `top - limit -\ngcreserve(limit)`.\n")
set(cargs "-DROOT=${croot}")
expect(designcode.cmake pass ${cargs} "-DDESIGN=${DIR}/cok.md")
expect(designcode.cmake "disagrees: version:design:1.2.4\n"
       ${cargs} "-DDESIGN=${DIR}/cver.md")
expect(designcode.cmake "disagrees: cmake:1.4:3.20\n"
       ${cargs} "-DDESIGN=${DIR}/cmin.md")
expect(designcode.cmake "disagrees: 7.1:PUT\n" ${cargs} "-DDESIGN=${DIR}/c71.md")
expect(designcode.cmake "disagrees: 7.4:hostcall\n"
       ${cargs} "-DDESIGN=${DIR}/c74.md")
expect(designcode.cmake "disagrees: 6.13:packs\n"
       ${cargs} "-DDESIGN=${DIR}/c613.md")
expect(designcode.cmake "disagrees: 6.13:accfield\n"
       ${cargs} "-DDESIGN=${DIR}/c613h.md")
expect(designcode.cmake "disagrees: 9.5:fuzz_t-has-regress\n"
       ${cargs} "-DDESIGN=${DIR}/c95.md")
expect(designcode.cmake "disagrees: 12:defs.cpp\n"
       ${cargs} "-DDESIGN=${DIR}/c12.md")
expect(designcode.cmake "disagrees: report:to-take-or-leave\n"
       ${cargs} "-DDESIGN=${DIR}/crep.md")
expect(designcode.cmake "disagrees: gfuzz:M12:r0\n"
       ${cargs} "-DDESIGN=${DIR}/c122f.md")
expect(designcode.cmake
       "disagrees: m11layout:top-limit-gcreserve[ \n]+m11layout:gcreserve-limit\n"
       ${cargs} "-DDESIGN=${DIR}/cm11.md")
expect(designcode.cmake "no section 7.4 in" ${cargs} "-DDESIGN=${DIR}/cno74.md")
expect(designcode.cmake "disagrees: 6.13:linker:TCALL\n"
       ${cargs} "-DDESIGN=${DIR}/c613lk.md")
expect(designcode.cmake "disagrees: 6.13:tables:CALLI\n"
       ${cargs} "-DDESIGN=${DIR}/c613ft.md")
expect(designcode.cmake "disagrees: 7.3:otherhost\n"
       ${cargs} "-DDESIGN=${DIR}/c73.md")
expect(designcode.cmake "disagrees: 7.4:step2:CALLI\n"
       ${cargs} "-DDESIGN=${DIR}/c742.md")
expect(designcode.cmake "disagrees: 9.2:strict:wast\n"
       ${cargs} "-DDESIGN=${DIR}/c92s.md")
expect(designcode.cmake "disagrees: 9.2:timeout:300\n"
       ${cargs} "-DDESIGN=${DIR}/c92t.md")
expect(designcode.cmake "disagrees: 9.3:smith-census\n"
       ${cargs} "-DDESIGN=${DIR}/c93.md")
expect(designcode.cmake "disagrees: 12.2:M6:b\n"
       ${cargs} "-DDESIGN=${DIR}/c122.md")
expect(designcode.cmake "disagrees: 6.13:item:Things\n"
       ${cargs} "-DDESIGN=${DIR}/c613i.md")
expect(designcode.cmake "disagrees: 6.13:stale:M3\n"
       ${cargs} "-DDESIGN=${DIR}/c613u.md")
expect(designcode.cmake "disagrees: 7.4:status:BADCALL\n"
       ${cargs} "-DDESIGN=${DIR}/c74s.md")
expect(designcode.cmake "disagrees: 11.7:classes:32\n"
       ${cargs} "-DDESIGN=${DIR}/c117c.md")
expect(designcode.cmake "disagrees: 11.7:tail:TCALLR\n"
       ${cargs} "-DDESIGN=${DIR}/c117t.md")
expect(designcode.cmake "disagrees: 11.7:pins:callhost\n"
       ${cargs} "-DDESIGN=${DIR}/c117p.md")
expect(designcode.cmake "disagrees: 11.8:gclimit:1.30\n"
       ${cargs} "-DDESIGN=${DIR}/c118.md")
expect(designcode.cmake "disagrees: 12.2:gclimit:1.30\n"
       ${cargs} "-DDESIGN=${DIR}/c122g.md")
file(COPY "${croot}/" DESTINATION "${DIR}/codetree3")
file(WRITE "${DIR}/codetree3/src/h_tail.inc"
  "#if 1\n  tailhost:\n    SYNC;\n    fuel = (i64)t0;\n    goto *ip->h;\n")
expect(designcode.cmake "disagrees: 11.1:tailhost\n"
       "-DROOT=${DIR}/codetree3" "-DDESIGN=${DIR}/cok.md")
file(COPY "${croot}/" DESTINATION "${DIR}/codetree2")
file(WRITE "${DIR}/codetree2/doc/embedding.md" "  GIT_TAG        v0.1.0)\n")
file(WRITE "${DIR}/codetree2/bench/baseline.md" "clang 3 runs, worst 1.1x and 1.2x.\n")
file(WRITE "${DIR}/codetree2/tests/a/y.cmake" "message(x)\n")
expect(designcode.cmake
       "disagrees: version:embedding.md:0.1.0[ \n]+cmake:tests/a/y.cmake:none[ \n]+baseline:3-runs-2-ratios\n"
       "-DROOT=${DIR}/codetree2" "-DDESIGN=${DIR}/cok.md")
expect(designcode.cmake "no swashm.h under"
       "-DROOT=${DIR}/designtree" "-DDESIGN=${DIR}/cok.md")

if(failures)
  message(FATAL_ERROR "gateselftest:${failures}")
endif()
message(STATUS "gateselftest: the five gates hold their limits")
