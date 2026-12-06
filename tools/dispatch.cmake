# dispatch.cmake: the dispatch gate (§9.4): indirect branches in run()
#
#   cmake -DOBJDUMP=objdump -DOBJ=swashm.cpp.o -P dispatch.cmake
#
# Counts the indirect branches in run() in the -O2 gate object and prints
# the count: each handler should keep its own dispatch branch, and a
# collapse like perf's (83 of 575) shows here. M0 only prints it; M2
# records per-compiler baselines, and from then on the gate fails beyond
# 2% of its baseline. It also fails if zeroslots() calls anything, such
# as memset or bzero (§12.3). Reads GNU objdump or llvm-objdump output;
# counts arm64 br, x86 jmp *, ppc bctr, arm bx/ldr pc/mov pc, riscv jr.
# x86 compilers that default to -fcf-protection (CET) put an endbr64 at
# every handler label, which grows run() without changing dispatch; the
# count of those is printed too, for the baselines to record.
# The symbols come from objdump -t, not nm: llvm-nm omits the static
# functions of COFF objects.
#
# This is free and unencumbered software released into the public domain.

if(NOT OBJDUMP OR NOT OBJ)
  message(FATAL_ERROR
    "usage: cmake -DOBJDUMP=objdump -DOBJ=x.o -P dispatch.cmake")
endif()

# The functions' symbols, with any platform underscore or clone suffix.
# Every objdump -t format (ELF, Mach-O, COFF) ends a line with the name.
execute_process(COMMAND "${OBJDUMP}" -t "${OBJ}" RESULT_VARIABLE rc
                OUTPUT_VARIABLE syms ERROR_VARIABLE err)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "dispatch: ${OBJDUMP} -t failed on ${OBJ}: ${err}")
endif()
set(runsym "")
set(zerosym "")
string(REPLACE "\n" ";" syms "${syms}")
foreach(line IN LISTS syms)
  if(line MATCHES "[ \t](_?_ZL3runP11swashm_Exec[A-Za-z0-9_.]*)$")
    set(runsym "${CMAKE_MATCH_1}")
  elseif(line MATCHES "[ \t](_?_ZL9zeroslots[A-Za-z0-9_.]*)$")
    set(zerosym "${CMAKE_MATCH_1}")
  endif()
endforeach()
if(runsym STREQUAL "" OR zerosym STREQUAL "")
  message(FATAL_ERROR "dispatch: run() or zeroslots() missing from ${OBJ}")
endif()

execute_process(COMMAND "${OBJDUMP}" --version
                OUTPUT_VARIABLE version ERROR_QUIET)
if(version MATCHES "LLVM")
  set(select --disassemble-symbols=)
else()
  set(select --disassemble=)
endif()

# One function's disassembly, with relocations, as a list of lines
function(disassemble sym out)
  execute_process(
    COMMAND "${OBJDUMP}" -d -r --no-show-raw-insn "${select}${sym}" "${OBJ}"
    RESULT_VARIABLE rc OUTPUT_VARIABLE text ERROR_VARIABLE err)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "dispatch: ${OBJDUMP} failed on ${OBJ}: ${err}")
  endif()
  string(REPLACE ";" "\;" text "${text}")
  string(REPLACE "\n" ";" text "${text}")
  set(${out} "${text}" PARENT_SCOPE)
endfunction()

disassemble("${runsym}" lines)
set(count 0)
set(ninsns 0)
set(nendbr 0)
foreach(line IN LISTS lines)
  if(NOT line MATCHES "^ *[0-9a-f]+:")
    continue()
  endif()
  math(EXPR ninsns "${ninsns} + 1")
  if(line MATCHES "[ \t]br[ \t]+x[0-9]+" OR
     line MATCHES "[ \t]jmp[a-z]*[ \t]+\\*" OR
     line MATCHES "[ \t]bctr([ \t]|$)" OR
     line MATCHES "[ \t]bx[ \t]+r[0-9]+" OR
     line MATCHES "[ \t](ldr|mov)[ \t]+pc," OR
     (line MATCHES "[ \t]jr[ \t]+[a-z][a-z0-9]*$" AND
      NOT line MATCHES "[ \t]jr[ \t]+ra$"))
    math(EXPR count "${count} + 1")
  elseif(line MATCHES "[ \t]endbr(32|64)")
    math(EXPR nendbr "${nendbr} + 1")
  endif()
endforeach()
if(ninsns EQUAL 0)
  message(FATAL_ERROR "dispatch: no instructions in ${runsym}")
endif()
message(STATUS
  "dispatch: run(): ${count} indirect branches in ${ninsns} instructions")
if(nendbr GREATER 0)
  message(STATUS "dispatch: run(): ${nendbr} endbr (CET, -fcf-protection)")
endif()

disassemble("${zerosym}" lines)
set(bad "")
foreach(line IN LISTS lines)
  if(line MATCHES "memset|memcpy|memmove|bzero" OR
     (line MATCHES "^ *[0-9a-f]+:" AND
      line MATCHES "[ \t](bl|blr|blx|call[lq]?|bctrl|jal|jalr)[ \t]"))
    list(APPEND bad "${line}")
  endif()
endforeach()
if(bad)
  list(JOIN bad "\n  " bad)
  message(FATAL_ERROR "dispatch: zeroslots() calls out:\n  ${bad}")
endif()
message(STATUS "dispatch: zeroslots(): no calls")
