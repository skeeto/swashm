# designcode.cmake: the design's listings and records keep up with the
# code (§6.13, §7.1, §7.4, §9.5, §12, §16 question 10)
#
#   cmake -DROOT=source-dir -DDESIGN=doc/design.md -P designcode.cmake
#
# Fails, listing what is wrong, unless:
#   - the version agrees in swashm.h's SWASHM_VERSION, CMakeLists.txt's
#     and the design's project(swashm VERSION ...), and
#     doc/embedding.md's GIT_TAG v<version>;
#   - §7.1 names every macro run() defines from OA to its first handler
#     fragment, the handler vocabulary §12.1 freezes;
#   - §7.4's listing of the host call is interp.cpp's, statement for
#     statement, comments and spacing aside;
#   - §6.13 names verify.cpp's constexpr tables and every defs.cpp
#     function that verify() itself calls;
#   - §9.5 says of no target with a fuzz/regress directory that it has
#     none;
#   - §12.1 or §12.2 names every src/*.cpp and src/*.inc, so every file
#     has an owner;
#   - the design holds no experiment-report phrases ("notes for the
#     lead", "to take or leave");
#   - each "N runs, worst ..." in bench/baseline.md lists N ratios.
# Anything it looks for and cannot find fails too, so the gate cannot
# pass by losing track. Its messages are ASCII. gateselftest.cmake runs
# it on fixtures.
#
# This is free and unencumbered software released into the public domain.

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

# Experiment reports left in the design
foreach(phrase "notes for the lead" "to take or leave")
  string(FIND "${design}" "${phrase}" at)
  if(at GREATER_EQUAL 0)
    string(REPLACE " " "-" p "${phrase}")
    list(APPEND missing "report:${p}")
  endif()
endforeach()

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

if(missing)
  list(JOIN missing " " missing)
  message(FATAL_ERROR "designcode: the design disagrees: ${missing}")
endif()
message(STATUS "designcode: version ${version}, ${nmacros} macros, the "
  "host call, ${nsrcs} owned files and the records agree with the design")
