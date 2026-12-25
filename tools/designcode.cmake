# designcode.cmake: the design's listings and records keep up with the
# code (§6.13, §7.1, §7.4, §9.5, §11.1, §12, §16 question 10)
#
#   cmake -DROOT=source-dir -DDESIGN=doc/design.md -P designcode.cmake
#
# Fails, listing what is wrong, unless:
#   - the version agrees in swashm.h's SWASHM_VERSION, CMakeLists.txt's
#     and the design's project(swashm VERSION ...), and
#     doc/embedding.md's GIT_TAG v<version>;
#   - the least CMake agrees in CMakeLists.txt, §1.4 and every script
#     under bench/, tests/, tools/ and wasi/. "cmake -P" gives a script
#     that states none the rules of CMake 2, before CMake 4;
#   - §7.1 names every macro run() defines from OA to its first handler
#     fragment, the handler vocabulary §12.1 freezes;
#   - §7.4's listing of the host call is interp.cpp's, statement for
#     statement, comments and spacing aside, and so is h_tail.inc's copy,
#     tailhost, but for its label (§11.1);
#   - §6.13 names verify.cpp's constexpr tables and every defs.cpp
#     function that verify() itself calls; its linker paragraph every op
#     linkcode() names, and its Tables item every op whose flags in
#     src/irops_*.inc hold X2FTABLE (M6: TCALL and TCALLI); an item
#     "**Name** (Mn" for each "// - Name (Mn, §" item of verify.cpp's
#     header, and no "until Mk" for a k up to the latest such n (M10);
#   - §7.3 names every other host-call block in src/h_*.inc (a label
#     ending in "host:", M6's tailhost), and §7.4's step 2 every op
#     whose label callhostfn() tests for the index slot (M6: TCALLI),
#     and its hoststatus list every status that callhostfell()'s switch
#     handles with a case of its own (M10: BADCALL);
#   - §11.7's size classes start at exnclasses[0], its step 1 names
#     every op exntailcall() tests, and the function it says saves the
#     pin count is an interp.cpp function touching npins (M10);
#   - §9.2's --strict-text row names every suite run with it, and its
#     CTest wiring every spec timeout in tests/CMakeLists.txt; §9.3's
#     table every smith-census test there (M6);
#   - §9.5 says of no target with a fuzz/regress directory that it has
#     none;
#   - §12.1 or §12.2 names every src/*.cpp and src/*.inc, so every file
#     has an owner, and each milestone's table in §12.2 has a row for
#     every agent its result names ("four agents (tail, ...)", M6);
#   - the design holds no experiment-report phrases ("notes for the
#     lead", "to take or leave");
#   - each "N runs, worst ..." in bench/baseline.md lists N ratios;
#   - §11.8 and §12.2 state bench/run.py's GC_LIMIT as the GC kernels'
#     limit, "within 1.30x of their twins" (M11);
#   - before §17, the design holds none of M11's layout phrases that
#     M12 replaced ("top - limit - gcreserve", "gcreserve(limit)",
#     "0 mod 8", "low bits 000)", "8 B header +", "8-byte granule",
#     "young not 0"), and every "**Mn gate round" record from M12 on
#     says what became of G-fuzz (M12 fix design v1).
# Anything it looks for and cannot find fails too, so the gate cannot
# pass by losing track. Its messages are ASCII. gateselftest.cmake runs
# it on fixtures.
#
# This is free and unencumbered software released into the public domain.
cmake_minimum_required(VERSION 3.21)

if(NOT ROOT OR NOT DESIGN)
  message(FATAL_ERROR
    "usage: cmake -DROOT=dir -DDESIGN=design.md -P designcode.cmake")
endif()
file(READ "${DESIGN}" design)
set(missing "")

function(need path)
  if(NOT EXISTS "${ROOT}/${path}")
    message(FATAL_ERROR "designcode: no ${path} under ${ROOT}")
  endif()
endfunction()

# The text from heading "### NUM " up to the next "### " heading
function(section out num)
  string(FIND "${design}" "\n### ${num} " begin)
  if(begin LESS 0)
    message(FATAL_ERROR "designcode: no section ${num} in ${DESIGN}")
  endif()
  string(SUBSTRING "${design}" ${begin} -1 rest)
  string(SUBSTRING "${rest}" 1 -1 after)
  string(FIND "${after}" "\n### " end)
  if(end GREATER_EQUAL 0)
    math(EXPR end "${end} + 1")
    string(SUBSTRING "${rest}" 0 ${end} rest)
  endif()
  set(${out} "${rest}" PARENT_SCOPE)
endfunction()

# text from the first "from" on, through the first "to" after it
function(between out text from to what)
  string(FIND "${text}" "${from}" b)
  if(b LESS 0)
    message(FATAL_ERROR "designcode: no ${what}")
  endif()
  string(SUBSTRING "${text}" ${b} -1 rest)
  string(FIND "${rest}" "${to}" e)
  if(e LESS 0)
    message(FATAL_ERROR "designcode: no end of ${what}")
  endif()
  string(LENGTH "${to}" n)
  math(EXPR e "${e} + ${n}")
  string(SUBSTRING "${rest}" 0 ${e} rest)
  set(${out} "${rest}" PARENT_SCOPE)
endfunction()

# Code without // comments and whitespace
function(squeeze out text)
  string(REGEX REPLACE "//[^\n]*" "" text "${text}")
  string(REGEX REPLACE "[ \t\n]+" "" text "${text}")
  set(${out} "${text}" PARENT_SCOPE)
endfunction()

# The version
need(swashm.h)
need(CMakeLists.txt)
need(doc/embedding.md)
file(READ "${ROOT}/swashm.h" header)
file(READ "${ROOT}/CMakeLists.txt" cmakelists)
file(READ "${ROOT}/doc/embedding.md" embedding)
if(NOT header MATCHES "#define SWASHM_VERSION +\"([0-9.]+)\"")
  message(FATAL_ERROR "designcode: no SWASHM_VERSION in swashm.h")
endif()
set(version "${CMAKE_MATCH_1}")
set(vre "project\\(swashm VERSION ([0-9.]+)")
foreach(pair "CMakeLists.txt;cmakelists" "design;design")
  list(GET pair 0 name)
  list(GET pair 1 var)
  if(NOT "${${var}}" MATCHES "${vre}")
    message(FATAL_ERROR "designcode: no project(swashm VERSION in ${name}")
  endif()
  if(NOT CMAKE_MATCH_1 STREQUAL version)
    list(APPEND missing "version:${name}:${CMAKE_MATCH_1}")
  endif()
endforeach()
if(NOT embedding MATCHES "GIT_TAG +v([0-9.]+)")
  message(FATAL_ERROR "designcode: no GIT_TAG in doc/embedding.md")
endif()
if(NOT CMAKE_MATCH_1 STREQUAL version)
  list(APPEND missing "version:embedding.md:${CMAKE_MATCH_1}")
endif()

# The least CMake
set(mre "\ncmake_minimum_required\\(VERSION ([0-9.]+)\\)")
if(NOT "\n${cmakelists}" MATCHES "${mre}")
  message(FATAL_ERROR "designcode: no cmake_minimum_required in CMakeLists.txt")
endif()
set(least "${CMAKE_MATCH_1}")
section(cmakesec 1.4)
file(GLOB_RECURSE scripts RELATIVE "${ROOT}"
  "${ROOT}/bench/*.cmake" "${ROOT}/tests/*.cmake" "${ROOT}/tools/*.cmake"
  "${ROOT}/wasi/*.cmake")
if(NOT scripts)
  message(FATAL_ERROR "designcode: no scripts under ${ROOT}")
endif()
foreach(f 1.4 ${scripts})
  set(text "${cmakesec}")
  if(NOT f STREQUAL "1.4")
    file(READ "${ROOT}/${f}" text)
  endif()
  set(has none)
  if("\n${text}" MATCHES "${mre}")
    set(has "${CMAKE_MATCH_1}")
  endif()
  if(NOT has STREQUAL least)
    list(APPEND missing "cmake:${f}:${has}")
  endif()
endforeach()

# §7.1: run()'s vocabulary
need(src/interp.cpp)
file(READ "${ROOT}/src/interp.cpp" interp)
between(vocab "${interp}" "#define OA" "#include \"h_" "run()'s macros")
string(REGEX MATCHALL "#[ ]*define[ ]+[A-Z][A-Z0-9_]*" defs "${vocab}")
list(TRANSFORM defs REPLACE "^#[ ]*define[ ]+" "")
list(REMOVE_DUPLICATES defs)
list(LENGTH defs nmacros)
if(nmacros LESS 4)
  message(FATAL_ERROR "designcode: only ${nmacros} macros in run()")
endif()
section(s71 7.1)
foreach(m IN LISTS defs)
  if(NOT s71 MATCHES "[^A-Za-z0-9_]${m}[^A-Za-z0-9_]")
    list(APPEND missing "7.1:${m}")
  endif()
endforeach()

# §7.4: the host call
between(hc "${interp}" "\n  hostcall:" "goto *ip->h;" "hostcall in interp.cpp")
section(s74 7.4)
between(dhc "${s74}" "\n  hostcall:" "goto *ip->h;" "hostcall in 7.4")
squeeze(hc "${hc}")
squeeze(dhc "${dhc}")
if(NOT hc STREQUAL dhc)
  list(APPEND missing "7.4:hostcall")
endif()

# §11.1: tailhost, GCC on AArch64's copy of hostcall for the tail calls'
# host path, which no fuzz build compiles (they are clang's): hostcall's
# statements but for its label
need(src/h_tail.inc)
file(READ "${ROOT}/src/h_tail.inc" htail)
between(th "${htail}" "\n  tailhost:" "goto *ip->h;" "tailhost in h_tail.inc")
string(REPLACE "\n  tailhost:" "\n  hostcall:" th "${th}")
squeeze(th "${th}")
if(NOT th STREQUAL hc)
  list(APPEND missing "11.1:tailhost")
endif()

# §6.13: the verifier's tables and contract helpers
need(src/verify.cpp)
need(src/defs.cpp)
file(READ "${ROOT}/src/verify.cpp" verifycpp)
file(READ "${ROOT}/src/defs.cpp" defscpp)
section(s613 6.13)
string(REGEX MATCHALL "static constexpr [A-Za-z0-9_]+ [a-z][a-z0-9_]*[{ =]"
       tabs "${verifycpp}")
list(TRANSFORM tabs REPLACE "^static constexpr [A-Za-z0-9_]+ " "")
list(TRANSFORM tabs REPLACE "[{ =]$" "")
between(vbody "${verifycpp}" "\nstatic b32 verify(" "\n}\n" "verify() in verify.cpp")
string(REGEX MATCHALL "[a-z][a-z0-9_]*\\(" calls "${vbody}")
list(TRANSFORM calls REPLACE "\\($" "")
list(REMOVE_DUPLICATES calls)
set(helpers "")
foreach(fn IN LISTS calls)
  if(defscpp MATCHES "\nstatic[^\n;{]* \\**${fn}\\(" OR
     defscpp MATCHES "\n\\[\\[maybe_unused\\]\\] static[^\n;{]* \\**${fn}\\(")
    list(APPEND helpers "${fn}")
  endif()
endforeach()
foreach(name IN LISTS tabs helpers)
  if(NOT s613 MATCHES "[^A-Za-z0-9_]${name}[^A-Za-z0-9_]")
    list(APPEND missing "6.13:${name}")
  endif()
endforeach()

# §6.13: the ops the linker rewrites, and the funcref-table ops
between(lbody "${verifycpp}" "\nstatic void linkcode(" "\n}\n" "linkcode() in verify.cpp")
string(REGEX MATCHALL "IR_[A-Z0-9_]+" lops "${lbody}")
list(TRANSFORM lops REPLACE "^IR_" "")
list(REMOVE_DUPLICATES lops)
if(NOT lops)
  message(FATAL_ERROR "designcode: no ops in linkcode()")
endif()
between(s613l "${s613}\n" "**The linker**" "\n\n" "the linker in 6.13")
foreach(op IN LISTS lops)
  if(NOT s613l MATCHES "`${op}`")
    list(APPEND missing "6.13:linker:${op}")
  endif()
endforeach()
file(GLOB iropsfiles "${ROOT}/src/irops_*.inc")
set(fops "")
foreach(f IN LISTS iropsfiles)
  file(STRINGS "${f}" lines REGEX "^IR\\([A-Z0-9_]+,.*X2FTABLE")
  foreach(l IN LISTS lines)
    string(REGEX MATCH "^IR\\(([A-Z0-9_]+)," ignored "${l}")
    list(APPEND fops "${CMAKE_MATCH_1}")
  endforeach()
endforeach()
if(NOT fops)
  message(FATAL_ERROR "designcode: no X2FTABLE op in src/irops_*.inc")
endif()
between(s613t "${s613}" "**Tables.**" "\n- " "the Tables item in 6.13")
foreach(op IN LISTS fops)
  if(NOT s613t MATCHES "`${op}`")
    list(APPEND missing "6.13:tables:${op}")
  endif()
endforeach()

# §6.13: an item for each of verify.cpp's header items that names its
# milestone, and no promise left for a milestone already reached
string(REGEX MATCHALL "\n// - [A-Z][A-Za-z ]* \\(M[0-9]+, §" vitems
       "${verifycpp}")
if(NOT vitems)
  message(FATAL_ERROR "designcode: no milestone items in verify.cpp's header")
endif()
set(latest 0)
foreach(it IN LISTS vitems)
  string(REGEX MATCH "// - ([A-Z][A-Za-z ]*) \\(M([0-9]+)," ignored "${it}")
  set(name "${CMAKE_MATCH_1}")
  set(num "${CMAKE_MATCH_2}")
  if(num GREATER latest)
    set(latest "${num}")
  endif()
  string(FIND "${s613}" "**${name}** (M${num}" at)
  if(at LESS 0)
    string(REPLACE " " "-" n "${name}")
    list(APPEND missing "6.13:item:${n}")
  endif()
endforeach()
string(REGEX MATCHALL "until M[0-9]+" promises "${s613}")
foreach(p IN LISTS promises)
  string(REGEX MATCH "[0-9]+$" num "${p}")
  if(NOT num GREATER latest)
    list(APPEND missing "6.13:stale:M${num}")
  endif()
endforeach()

# §7.3: host-call blocks besides hostcall; §7.4: callhostfn's index slot
section(s73 7.3)
file(GLOB hfiles "${ROOT}/src/h_*.inc")
foreach(f IN LISTS hfiles)
  file(STRINGS "${f}" lines REGEX "^  [a-z_]+host:")
  foreach(l IN LISTS lines)
    string(REGEX MATCH "^  ([a-z_]+host):" ignored "${l}")
    set(label "${CMAKE_MATCH_1}")
    if(NOT s73 MATCHES "`${label}`")
      list(APPEND missing "7.3:${label}")
    endif()
  endforeach()
endforeach()
between(chf "${interp}" "\nstatic i32 callhostfn(" "\n}\n" "callhostfn() in interp.cpp")
string(REGEX MATCHALL "ip->h *== *x->[a-z0-9_]+" slotops "${chf}")
list(TRANSFORM slotops REPLACE "^ip->h *== *x->" "")
if(NOT slotops)
  message(FATAL_ERROR "designcode: no index-slot test in callhostfn()")
endif()
between(s742 "${s74}" "\n2. " "\n3. " "step 2 of 7.4")
foreach(op IN LISTS slotops)
  string(TOUPPER "${op}" up)
  if(NOT s742 MATCHES "`${up}`")
    list(APPEND missing "7.4:step2:${up}")
  endif()
endforeach()

# §7.4: each status callhostfell() handles on its own; a case followed by
# a statement ends its group
between(chl "${interp}" "\nstatic i32 callhostfell(" "\n}\n"
        "callhostfell() in interp.cpp")
between(chs "${chl}" "switch (status) {" "\n    }\n"
        "callhostfell()'s switch")
string(REPLACE ";" "," chs "${chs}")
string(REGEX MATCHALL "case SWASHM_[A-Z]+:[^\n]*\n +[^c \n][^\n]*" own
       "${chs}")
if(NOT own)
  message(FATAL_ERROR "designcode: no status cases in callhostfell()")
endif()
between(s74s "${s74}\n" "At `hoststatus`" "\n\n" "the hoststatus list in 7.4")
foreach(c IN LISTS own)
  string(REGEX MATCH "^case SWASHM_([A-Z]+):" ignored "${c}")
  set(st "${CMAKE_MATCH_1}")
  if(NOT st STREQUAL "OK" AND NOT s74s MATCHES "`${st}`")
    list(APPEND missing "7.4:status:${st}")
  endif()
endforeach()

# §11.7: the size classes, the tail calls a host throw looks past, and
# who saves the pin count
need(src/exn.cpp)
file(READ "${ROOT}/src/exn.cpp" exncpp)
section(s117 11.7)
if(NOT defscpp MATCHES "exnclasses\\[[A-Z_]+\\] = {[ \n]*([0-9]+),")
  message(FATAL_ERROR "designcode: no exnclasses in defs.cpp")
endif()
set(class0 "${CMAKE_MATCH_1}")
if(NOT s117 MATCHES "\\*\\*Size classes\\*\\* run from ([0-9]+) B")
  message(FATAL_ERROR "designcode: no size classes in 11.7")
endif()
if(NOT CMAKE_MATCH_1 STREQUAL class0)
  list(APPEND missing "11.7:classes:${CMAKE_MATCH_1}")
endif()
between(etc "${exncpp}" "\nstatic b32 exntailcall(" "\n}\n" "exntailcall() in exn.cpp")
string(REGEX MATCHALL "labels\\[IR_[A-Z0-9_]+\\]" tops "${etc}")
if(NOT tops)
  message(FATAL_ERROR "designcode: no ops in exntailcall()")
endif()
between(s1171 "${s117}" "\n1. " "\n2. " "step 1 of 11.7")
foreach(op IN LISTS tops)
  string(REGEX REPLACE "^labels\\[IR_|\\]$" "" op "${op}")
  if(NOT s1171 MATCHES "`${op}`")
    list(APPEND missing "11.7:tail:${op}")
  endif()
endforeach()
if(NOT s117 MATCHES "`([a-z_]+)` saves the[ \n]+pin[ \n]+count")
  message(FATAL_ERROR "designcode: no pin count saver in 11.7")
endif()
set(saver "${CMAKE_MATCH_1}")
string(FIND "${interp}" "\nstatic i32 ${saver}(" at)
set(ok 0)
if(at GREATER_EQUAL 0)
  string(SUBSTRING "${interp}" ${at} -1 rest)
  string(FIND "${rest}" "\n}\n" e)
  string(SUBSTRING "${rest}" 0 ${e} body)
  if(body MATCHES "npins")
    set(ok 1)
  endif()
endif()
if(NOT ok)
  list(APPEND missing "11.7:pins:${saver}")
endif()

# §9.2: the strict suites and the timeouts; §9.3: the census tests
need(tests/CMakeLists.txt)
file(READ "${ROOT}/tests/CMakeLists.txt" testscm)
section(s92 9.2)
if(NOT testscm MATCHES
   "suite MATCHES \"\\^\\(([a-z0-9|]+)\\)\\$\"\\)[ \n]*list\\(APPEND specargs --strict-text")
  message(FATAL_ERROR "designcode: no strict suites in tests/CMakeLists.txt")
endif()
string(REPLACE "|" ";" strict "${CMAKE_MATCH_1}")
string(REGEX MATCH "\n\\| `--strict-text` \\|[^\n]*" s92row "${s92}")
if(NOT s92row)
  message(FATAL_ERROR "designcode: no --strict-text row in 9.2")
endif()
foreach(suite IN LISTS strict)
  if(NOT s92row MATCHES "`${suite}/`")
    list(APPEND missing "9.2:strict:${suite}")
  endif()
endforeach()
string(REGEX MATCHALL "set\\(swashm_[a-z]+timeout [0-9]+\\)" touts "${testscm}")
if(NOT touts)
  message(FATAL_ERROR "designcode: no spec timeouts in tests/CMakeLists.txt")
endif()
between(s92w "${s92}\n" "**CTest wiring**" "\n\n" "the CTest wiring in 9.2")
foreach(t IN LISTS touts)
  string(REGEX MATCH "([0-9]+)\\)$" ignored "${t}")
  set(secs "${CMAKE_MATCH_1}")
  if(NOT s92w MATCHES "[^0-9]${secs}[^0-9]")
    list(APPEND missing "9.2:timeout:${secs}")
  endif()
endforeach()
section(s93 9.3)
string(REGEX MATCHALL "add_test\\(NAME smith-census[a-z0-9-]*" census "${testscm}")
list(TRANSFORM census REPLACE "^add_test\\(NAME " "")
foreach(t IN LISTS census)
  if(NOT s93 MATCHES "`${t}`")
    list(APPEND missing "9.3:${t}")
  endif()
endforeach()

# §9.5: targets with regress inputs
section(s95 9.5)
file(GLOB regress RELATIVE "${ROOT}/fuzz/regress" "${ROOT}/fuzz/regress/*")
foreach(t IN LISTS regress)
  if(IS_DIRECTORY "${ROOT}/fuzz/regress/${t}" AND s95 MATCHES "`${t}` has none")
    list(APPEND missing "9.5:${t}-has-regress")
  endif()
endforeach()

# §12: an owner for every source file
section(s121 12.1)
section(s122 12.2)
set(s12 "${s121}${s122}")
file(GLOB srcs RELATIVE "${ROOT}/src" "${ROOT}/src/*.cpp" "${ROOT}/src/*.inc")
list(LENGTH srcs nsrcs)
if(nsrcs EQUAL 0)
  message(FATAL_ERROR "designcode: no src/*.cpp under ${ROOT}")
endif()
foreach(f IN LISTS srcs)
  string(FIND "${s12}" "`${f}`" a)
  string(FIND "${s12}" "`src/${f}`" b)
  if(a LESS 0 AND b LESS 0)
    list(APPEND missing "12:${f}")
  endif()
endforeach()
# A milestone's agents, as its result names them, each have a row
string(REPLACE ";" "," s122m "${s122}")
string(REPLACE "\n**M" ";" s122m "${s122m}")
foreach(m IN LISTS s122m)
  if(m MATCHES "^([0-9]+):.* agents \\(([a-z, ]+)\\)")
    set(num "${CMAKE_MATCH_1}")
    string(REGEX REPLACE ",? and |, " ";" agents "${CMAKE_MATCH_2}")
    foreach(a IN LISTS agents)
      if(NOT m MATCHES "\n\\| ${a} \\|")
        list(APPEND missing "12.2:M${num}:${a}")
      endif()
    endforeach()
  endif()
endforeach()

# Experiment reports left in the design
foreach(phrase "notes for the lead" "to take or leave")
  string(FIND "${design}" "${phrase}" at)
  if(at GREATER_EQUAL 0)
    string(REPLACE " " "-" p "${phrase}")
    list(APPEND missing "report:${p}")
  endif()
endforeach()

# M11's layout statements that M12 replaced (claim apart from limit,
# 4-byte headers and granules, swashm_gcbytes' young), left nowhere
# before §17's history (M12 fix design v1)
string(FIND "${design}" "\n## 17. " at17)
if(at17 LESS 0)
  set(pre17 "${design}")
else()
  string(SUBSTRING "${design}" 0 ${at17} pre17)
endif()
string(REGEX REPLACE "[ \n]+" " " pre17 "${pre17}")
foreach(phrase "top - limit - gcreserve" "gcreserve(limit)" "0 mod 8"
        "low bits 000)" "8 B header +" "8-byte granule" "young not 0")
  string(FIND "${pre17}" "${phrase}" at)
  if(at GREATER_EQUAL 0)
    string(REGEX REPLACE "[^A-Za-z0-9]+" "-" p "${phrase}")
    string(REGEX REPLACE "-$" "" p "${p}")
    list(APPEND missing "m11layout:${p}")
  endif()
endforeach()

# A gate round's record from M12 on, in §12.2 ("**Mn gate round", to
# its paragraph's end) and §17 (to the next "- **" entry), says what
# became of G-fuzz, run or owed, so a binding item cannot drop out of
# the record (M12 fix design v1)
set(rest "${design}")
while(TRUE)
  string(REGEX MATCH "\\*\\*M([0-9]+) gate round ([^*\n]*)\\*\\*" m "${rest}")
  if(NOT m)
    break()
  endif()
  set(mnum "${CMAKE_MATCH_1}")
  string(REPLACE " " "-" rname "${CMAKE_MATCH_2}")
  string(FIND "${rest}" "${m}" at)
  string(LENGTH "${m}" n)
  math(EXPR at "${at} + ${n}")
  string(SUBSTRING "${rest}" ${at} -1 rest)
  if(mnum LESS 12)
    continue()
  endif()
  set(rec "${rest}")
  foreach(stop "\n\n" "\n- **")
    string(FIND "${rec}" "${stop}" e)
    if(e GREATER_EQUAL 0)
      string(SUBSTRING "${rec}" 0 ${e} rec)
    endif()
  endforeach()
  string(FIND "${rec}" "G-fuzz" g)
  if(g LESS 0)
    list(APPEND missing "gfuzz:M${mnum}:${rname}")
  endif()
endwhile()

# bench/baseline.md's run counts
if(EXISTS "${ROOT}/bench/baseline.md")
  file(READ "${ROOT}/bench/baseline.md" baseline)
  string(REGEX REPLACE "[ \n]+" " " flat "${baseline}")
  string(REPLACE ". " ";" flat "${flat}")      # a sentence ends a list
  string(REGEX MATCHALL "[0-9]+ runs, worst [^;]*" counts "${flat}")
  foreach(c IN LISTS counts)
    string(REGEX REPLACE "\\([^)]*\\)" "" c2 "${c}")
    string(REGEX MATCH "^[0-9]+" n "${c2}")
    string(REGEX MATCHALL "[0-9]+\\.[0-9]+x" ratios "${c2}")
    list(LENGTH ratios k)
    if(NOT k EQUAL n)
      list(APPEND missing "baseline:${n}-runs-${k}-ratios")
    endif()
  endforeach()
endif()

# The GC kernel item's binding limit: bench/run.py's GC_LIMIT, the
# number its --gc verdict uses, is the one §11.8 and §12.2's M11 gate
# state ("within 1.30x of their twins"), so the design cannot judge the
# kernels against an aim the gate does not apply (M11 fix design w1)
if(EXISTS "${ROOT}/bench/run.py")
  file(STRINGS "${ROOT}/bench/run.py" gclim REGEX "^GC_LIMIT = ")
  string(REGEX MATCH "[0-9]+\\.[0-9]+" gclim "${gclim}")
  if(NOT gclim)
    message(FATAL_ERROR "designcode: no GC_LIMIT in bench/run.py")
  endif()
  foreach(num 11.8 12.2)
    section(sgc ${num})
    string(REGEX REPLACE "[ \n]+" " " flat "${sgc}")
    string(FIND "${flat}" "within ${gclim}x of their twins" at)
    if(at LESS 0)
      list(APPEND missing "${num}:gclimit:${gclim}")
    endif()
  endforeach()
endif()

if(missing)
  list(JOIN missing " " missing)
  message(FATAL_ERROR "designcode: the design disagrees: ${missing}")
endif()
message(STATUS "designcode: version ${version}, ${nmacros} macros, the "
  "host call, ${nsrcs} owned files and the records agree with the design")
