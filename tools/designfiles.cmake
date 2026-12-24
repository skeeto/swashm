# designfiles.cmake: the design keeps up with the tree (§1.1, §9.3, §9.5)
#
#   cmake -DROOT=source-dir -DDESIGN=doc/design.md -P designfiles.cmake
#
# Fails, listing what is missing, unless:
#   - §1.1's file list names every tests/*.c, tests/*.cpp, tests/*.cmake,
#     fuzz/*.cpp, fuzz/*.sh, tools/*.cpp, tools/*.cmake and tools/*.wat,
#     by its path or by a glob entry such as fuzz/fuzz_*.cpp, and its
#     tests/unit_*.inc entry names the area of every unit fragment;
#   - §9.3 names every tests/unit_*.inc as `unit_AREA.inc`;
#   - §9.5 names every fuzz/fuzz_*.cpp target as `fuzz_NAME`;
#   - the design gives spectest.cpp's digest constants (DIGEST_INIT and
#     digbyte's multiplier) together, at most 200 bytes apart.
# A missing section, no unit fragment, no fuzz target or no digest
# constant fails too: the gate must not pass by losing track of them.
# Its messages are ASCII ("1.1:tests/x.c", not the section sign), since
# a Windows console's code page garbles anything else.
# gateselftest.cmake runs it on fixtures.
#
# This is free and unencumbered software released into the public domain.
cmake_minimum_required(VERSION 3.21)

if(NOT ROOT OR NOT DESIGN)
  message(FATAL_ERROR
    "usage: cmake -DROOT=dir -DDESIGN=design.md -P designfiles.cmake")
endif()
file(READ "${DESIGN}" design)
set(missing "")

# The text from heading "### NUM " up to the next "### " heading
function(section out num)
  string(FIND "${design}" "\n### ${num} " begin)
  if(begin LESS 0)
    message(FATAL_ERROR "designfiles: no section ${num} in ${DESIGN}")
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

function(quote out text)
  string(REGEX REPLACE "([][.+*?^$()|\\\\])" "\\\\\\1" q "${text}")
  set(${out} "${q}" PARENT_SCOPE)
endfunction()

# §1.1: paths and globs
section(files 1.1)
string(REGEX MATCHALL "[a-z_/]+\\*[a-z_.*]*" globs "${files}")
set(globres "")
foreach(g IN LISTS globs)
  quote(q "${g}")
  string(REPLACE "\\*" "[^/]*" q "${q}")
  list(APPEND globres "^${q}$")
endforeach()
file(GLOB paths RELATIVE "${ROOT}"
  "${ROOT}/tests/*.c" "${ROOT}/tests/*.cpp" "${ROOT}/tests/*.cmake"
  "${ROOT}/fuzz/*.cpp" "${ROOT}/fuzz/*.sh"
  "${ROOT}/tools/*.cpp" "${ROOT}/tools/*.cmake" "${ROOT}/tools/*.wat")
list(LENGTH paths npaths)
foreach(p IN LISTS paths)
  quote(q "${p}")
  if(files MATCHES "[ \n]${q}[ \n,;]")
    continue()
  endif()
  set(found FALSE)
  foreach(re IN LISTS globres)
    if(p MATCHES "${re}")
      set(found TRUE)
      break()
    endif()
  endforeach()
  if(NOT found)
    list(APPEND missing "1.1:${p}")
  endif()
endforeach()

file(GLOB units RELATIVE "${ROOT}/tests" "${ROOT}/tests/unit_*.inc")
list(LENGTH units nunits)
if(nunits EQUAL 0)
  message(FATAL_ERROR "designfiles: no tests/unit_*.inc under ${ROOT}")
endif()
if(NOT files MATCHES "\ntests/unit_\\*\\.inc([^\n]*(\n +[^\n]*)*)")
  message(FATAL_ERROR "designfiles: no tests/unit_*.inc entry in section 1.1")
endif()
set(unitentry "${CMAKE_MATCH_1}\n")
section(unitsec 9.3)
foreach(u IN LISTS units)
  string(REGEX REPLACE "^unit_(.*)\\.inc$" "\\1" area "${u}")
  if(NOT unitentry MATCHES "[ ,:]${area}[,\n]")
    list(APPEND missing "1.1:${area}")
  endif()
  if(NOT unitsec MATCHES "`${u}`")
    list(APPEND missing "9.3:${u}")
  endif()
endforeach()

# §9.5: targets
file(GLOB targets RELATIVE "${ROOT}/fuzz" "${ROOT}/fuzz/fuzz_*.cpp")
list(LENGTH targets ntargets)
if(ntargets EQUAL 0)
  message(FATAL_ERROR "designfiles: no fuzz/fuzz_*.cpp under ${ROOT}")
endif()
section(fuzzsec 9.5)
foreach(t IN LISTS targets)
  string(REGEX REPLACE "\\.cpp$" "" t "${t}")
  if(NOT fuzzsec MATCHES "`${t}`")
    list(APPEND missing "9.5:${t}")
  endif()
endforeach()

# The digest's constants
file(READ "${ROOT}/tests/spectest.cpp" spectest)
if(NOT spectest MATCHES "DIGEST_INIT = (0x[0-9a-fA-F]+)")
  message(FATAL_ERROR "designfiles: no DIGEST_INIT in spectest.cpp")
endif()
set(init "${CMAKE_MATCH_1}")
set(re "digbyte\\([^)]*\\)\n{\n *return \\(h \\^ b\\) \\* ([0-9]+)u")
if(NOT spectest MATCHES "${re}")
  message(FATAL_ERROR "designfiles: no digbyte multiplier in spectest.cpp")
endif()
set(mult "${CMAKE_MATCH_1}")
string(FIND "${design}" "${mult}" at)
set(near FALSE)
if(at GREATER_EQUAL 0)
  math(EXPR from "${at} - 200")
  if(from LESS 0)
    set(from 0)
  endif()
  string(SUBSTRING "${design}" ${from} 400 window)
  string(FIND "${window}" "${init}" i)
  if(i GREATER_EQUAL 0)
    set(near TRUE)
  endif()
endif()
if(NOT near)
  list(APPEND missing "digest:${init},${mult}")
endif()

if(missing)
  list(JOIN missing " " missing)
  message(FATAL_ERROR "designfiles: missing from the design: ${missing}")
endif()
message(STATUS "designfiles: ${npaths} files, ${nunits} unit fragments, "
  "${ntargets} fuzz targets and the digest constants, all in the design")
