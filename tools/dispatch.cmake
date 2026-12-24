# dispatch.cmake: the dispatch gate (§9.4): indirect branches in run()
#
#   cmake -DOBJDUMP=objdump -DOBJ=swashm.cpp.o [-DCOMPILER=Clang-23]
#         [-DBASELINES=dispatch-baselines.txt] -P dispatch.cmake
#
# Counts the indirect branches in run() in the -O2 gate object and prints
# the count: each handler should keep its own dispatch branch, and a
# collapse like perf's (83 of 575) shows here. M0 only prints it; M2
# records per-compiler baselines, and from then on the gate fails beyond
# 2% of its baseline. It also fails if zeroslots() or tailentry() (M6,
# §11.1) calls anything, such as memset, memmove or bzero (§12.3): each
# loop sits behind an empty asm for that, which a compiler or an edit
# could undo with every test still passing. Reads GNU objdump or
# llvm-objdump output; counts arm64 br, x86 jmp *, ppc bctr, arm bx/ldr
# pc/mov pc, riscv jr, s390x br. x86 compilers that default to
# -fcf-protection (CET) put an endbr64 at every handler label, which
# grows run() without changing dispatch; the count of those is printed
# too, for the baselines to record.
# Spills (M5): run()'s stack-pointer-relative operands are counted
# too (arm64 [sp, x86 (%rsp) and (%esp), ppc (r1), riscv (sp)):
# ACCKILL, an empty asm in interp.cpp, keeps clang from spilling acc,
# mem or memsize in the hot handlers (O10), and a compiler that undid
# it would keep every dispatch branch and frame byte, but not this
# count (clang 23 arm64 without it: 105, against 50). A line
# "spills COUNT KEY" in BASELINES is that key's baseline, and more than
# a tenth above it (at least 4) fails; fewer passes, and a key without
# one prints the line to add. GCC's ACCPIN orders loads and changes no
# count, and FUELPIN no longer lowers clang 23's: those are G-perf's.
# Baselines (M2): BASELINES holds lines of "COUNT KEY", where KEY is
# "COMPILER FORMAT cet=N": the compiler's id and major version, the
# object's file format as GNU objdump names it (llvm-objdump's coff-*
# reads as pe-*), and whether endbr appear (__CET__). A count more than
# 2% from its key's baseline fails; a key with no baseline prints the
# line to add, and passes. Whatever the baselines, fewer than 1000
# instructions or 64 indirect branches fails: that is the wrong code
# (once GCC's 2-byte run.cold stub) or a collapse, never a baseline.
# The symbols come from objdump -t, not nm: llvm-nm omits the static
# functions of COFF objects. Only the exact names count, so a GCC clone
# (.cold, .part, .isra) never stands in for the function. Where objdump
# -t gives a section and a size (ELF), the function is disassembled as
# that address range of its section: riscv objects keep local .L labels
# inside run(), where --disassemble-symbols stops, and a ppc64 ELFv1
# symbol names its .opd descriptor, whose relocation gives the code's
# section and offset. Mach-O and COFF list no size, so those disassemble
# by symbol. OBJDUMP may be a list, a command with its arguments, as
# dispatchselftest.cmake's canned objdump is.
#
# This is free and unencumbered software released into the public domain.
cmake_minimum_required(VERSION 3.21)

if(NOT OBJDUMP OR NOT OBJ)
  message(FATAL_ERROR
    "usage: cmake -DOBJDUMP=objdump -DOBJ=x.o -P dispatch.cmake")
endif()

# objdump's output, as a list of lines
function(objdump out)
  execute_process(COMMAND ${OBJDUMP} ${ARGN} "${OBJ}" RESULT_VARIABLE rc
                  OUTPUT_VARIABLE text ERROR_VARIABLE err)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "dispatch: ${OBJDUMP} ${ARGN} failed on ${OBJ}: ${err}")
  endif()
  string(REPLACE ";" "\;" text "${text}")
  string(REPLACE "\n" ";" text "${text}")
  set(${out} "${text}" PARENT_SCOPE)
endfunction()

objdump(syms -t)
execute_process(COMMAND ${OBJDUMP} --version
                OUTPUT_VARIABLE version ERROR_QUIET)
if(version MATCHES "LLVM")
  set(select --disassemble-symbols=)
else()
  set(select --disassemble=)
endif()

# Where a function's code is, by the regex of its name, which never
# matches a dot (with any platform underscore): ${out}_SYM, and for ELF
# ${out}_SEC, ${out}_START and ${out}_STOP, the range to disassemble.
# Every objdump -t format (ELF, Mach-O, COFF) ends a line with the name;
# ELF's has "SECTION<tab>SIZE", then perhaps st_other ("0x60",
# ".hidden"), before it.
function(locate name out)
  set(sym "")
  foreach(line IN LISTS syms)
    if(line MATCHES "[ \t](_?${name})$")
      set(sym "${CMAKE_MATCH_1}")
      if(line MATCHES
         "^([0-9a-fA-F]+) .*[ \t]([^ \t]+)\t([0-9a-fA-F]+)( [^ \t]+)?[ \t]+_?${name}$")
        set(addr "0x${CMAKE_MATCH_1}")
        set(sec "${CMAKE_MATCH_2}")
        set(size "0x${CMAKE_MATCH_3}")
      endif()
      break()
    endif()
  endforeach()
  if(sym STREQUAL "")
    message(FATAL_ERROR "dispatch: ${name} missing from ${OBJ}")
  endif()
  set(${out}_SYM "${sym}" PARENT_SCOPE)
  set(${out}_SEC "" PARENT_SCOPE)
  if(NOT DEFINED sec)
    return()
  endif()
  if(sec STREQUAL ".opd")
    # ppc64 ELFv1: the descriptor's first word is relocated to the code.
    objdump(relocs -r)
    math(EXPR want "${addr}")
    set(inopd FALSE)
    set(code "")
    foreach(line IN LISTS relocs)
      if(line MATCHES "RELOCATION RECORDS FOR \\[(.*)\\]")
        set(inopd FALSE)
        if(CMAKE_MATCH_1 STREQUAL ".opd")
          set(inopd TRUE)
        endif()
      elseif(inopd AND line MATCHES
             "^([0-9a-fA-F]+)[ \t]+[A-Z0-9_]+[ \t]+([^ \t+]+)(\\+0x([0-9a-fA-F]+))?[ \t]*$")
        set(rsec "${CMAKE_MATCH_2}")
        set(radd "${CMAKE_MATCH_4}")
        math(EXPR off "0x${CMAKE_MATCH_1}")
        if(off EQUAL want)
          set(code "${rsec}")
          set(addr "0x0")
          if(NOT radd STREQUAL "")
            set(addr "0x${radd}")
          endif()
          break()
        endif()
      endif()
    endforeach()
    if(code STREQUAL "")
      message(FATAL_ERROR "dispatch: no .opd relocation for ${sym}")
    endif()
    set(sec "${code}")
  endif()
  math(EXPR start "${addr}" OUTPUT_FORMAT HEXADECIMAL)
  math(EXPR stop "${addr} + ${size}" OUTPUT_FORMAT HEXADECIMAL)
  set(${out}_SEC "${sec}" PARENT_SCOPE)
  set(${out}_START "${start}" PARENT_SCOPE)
  set(${out}_STOP "${stop}" PARENT_SCOPE)
endfunction()

locate("_ZN15swashm_internalL3runEP11swashm_ExecPPKPv" run)
locate("_ZN15swashm_internalL9zeroslotsEP[A-Za-z0-9_]*" zero)
locate("_ZN15swashm_internalL9tailentryEP[A-Za-z0-9_]*" tail)

# One located function's disassembly, with relocations
function(disassemble fn out)
  if(${fn}_SEC STREQUAL "")
    set(how "${select}${${fn}_SYM}")
  else()
    set(how -j "${${fn}_SEC}" "--start-address=${${fn}_START}"
            "--stop-address=${${fn}_STOP}")
  endif()
  objdump(text -d -r --no-show-raw-insn ${how})
  set(${out} "${text}" PARENT_SCOPE)
endfunction()

disassemble(run lines)
set(count 0)
set(ninsns 0)
set(nendbr 0)
set(nspill 0)
foreach(line IN LISTS lines)
  if(NOT line MATCHES "^ *[0-9a-f]+:")
    continue()
  endif()
  math(EXPR ninsns "${ninsns} + 1")
  if(line MATCHES "\\[sp[],]" OR line MATCHES "\\(%[er]sp[),]" OR
     line MATCHES "[0-9]\\(r1\\)" OR line MATCHES "[0-9]\\(sp\\)")
    math(EXPR nspill "${nspill} + 1")
  endif()
  if(line MATCHES "[ \t]br[ \t]+x[0-9]+" OR
     line MATCHES "[ \t]jmp[a-z]*[ \t]+\\*" OR
     line MATCHES "[ \t]bctr([ \t]|$)" OR
     line MATCHES "[ \t]bx[ \t]+r[0-9]+" OR
     line MATCHES "[ \t](ldr|mov)[ \t]+pc," OR
     (line MATCHES "[ \t]jr[ \t]+[a-z][a-z0-9]*$" AND
      NOT line MATCHES "[ \t]jr[ \t]+ra$") OR
     (line MATCHES "[ \t]br[ \t]+%r[0-9]+$" AND
      NOT line MATCHES "[ \t]br[ \t]+%r14$"))
    math(EXPR count "${count} + 1")
  elseif(line MATCHES "[ \t]endbr(32|64)")
    math(EXPR nendbr "${nendbr} + 1")
  endif()
endforeach()
message(STATUS
  "dispatch: run(): ${count} indirect branches in ${ninsns} instructions")
message(STATUS "dispatch: run(): ${nspill} stack-pointer operands")
if(nendbr GREATER 0)
  message(STATUS "dispatch: run(): ${nendbr} endbr (CET, -fcf-protection)")
endif()
if(ninsns LESS 1000 OR count LESS 64)
  message(FATAL_ERROR "dispatch: run() (${run_SYM}) has ${ninsns} "
    "instructions and ${count} indirect branches: the wrong code, an "
    "ISA this script cannot read, or a collapsed dispatch")
endif()

if(BASELINES)
  set(format "unknown")
  foreach(line IN LISTS lines)
    if(line MATCHES "file format (.*)$")
      string(STRIP "${CMAKE_MATCH_1}" format)
      break()
    endif()
  endforeach()
  # llvm-objdump says coff-x86-64 and coff-i386 where GNU says pe-*.
  string(REGEX REPLACE "^coff-" "pe-" format "${format}")
  set(cet 0)
  if(nendbr GREATER 0)
    set(cet 1)
  endif()
  set(key "${COMPILER} ${format} cet=${cet}")
  set(baseline "")
  set(spills "")
  if(EXISTS "${BASELINES}")
    file(STRINGS "${BASELINES}" entries)
    foreach(entry IN LISTS entries)
      if(entry MATCHES "^([0-9]+) (.*)$" AND CMAKE_MATCH_2 STREQUAL key)
        set(baseline "${CMAKE_MATCH_1}")
      endif()
      if(entry MATCHES "^spills ([0-9]+) (.*)$" AND CMAKE_MATCH_2 STREQUAL key)
        set(spills "${CMAKE_MATCH_1}")
      endif()
    endforeach()
  endif()
  if(baseline STREQUAL "")
    message(STATUS "dispatch: no baseline for \"${key}\"; to record it:")
    message(STATUS "  ${count} ${key}")
  else()
    math(EXPR diff "${count} - ${baseline}")
    if(diff LESS 0)
      math(EXPR diff "0 - ${diff}")
    endif()
    math(EXPR scaled "${diff} * 50")
    if(scaled GREATER baseline)
      message(FATAL_ERROR "dispatch: run(): ${count} indirect branches, "
        "beyond 2% of the baseline ${baseline} for \"${key}\"")
    endif()
    message(STATUS
      "dispatch: within 2% of the baseline ${baseline} for \"${key}\"")
  endif()
  if(spills STREQUAL "")
    message(STATUS "dispatch: no spill baseline for \"${key}\"; to record it:")
    message(STATUS "  spills ${nspill} ${key}")
  else()
    math(EXPR slack "${spills} / 10")
    if(slack LESS 4)
      set(slack 4)
    endif()
    math(EXPR limit "${spills} + ${slack}")
    if(nspill GREATER limit)
      message(FATAL_ERROR "dispatch: run(): ${nspill} stack-pointer "
        "operands, beyond ${limit} (the baseline ${spills} for "
        "\"${key}\" and a tenth): a register hint (ACCKILL) undone?")
    endif()
    message(STATUS "dispatch: ${nspill} stack-pointer operands, within "
      "${limit} (the baseline ${spills} for \"${key}\")")
  endif()
endif()

# A located function that must call nothing, by name for the messages
function(nocalls fn what)
  disassemble(${fn} lines)
  set(bad "")
  set(n 0)
  foreach(line IN LISTS lines)
    if(line MATCHES "^ *[0-9a-f]+:")
      math(EXPR n "${n} + 1")
    endif()
    set(call "[ \t](bl|blr|blx|call[lq]?|bctrl|jal|jalr|brasl|basr)[ \t]")
    if(line MATCHES "memset|memcpy|memmove|bzero" OR
       (line MATCHES "^ *[0-9a-f]+:" AND line MATCHES "${call}"))
      list(APPEND bad "${line}")
    endif()
  endforeach()
  if(n EQUAL 0)
    message(FATAL_ERROR "dispatch: no instructions in ${${fn}_SYM}")
  endif()
  if(bad)
    list(JOIN bad "\n  " bad)
    message(FATAL_ERROR "dispatch: ${what} calls out:\n  ${bad}")
  endif()
  message(STATUS "dispatch: ${what}: no calls")
endfunction()

nocalls(zero "zeroslots()")
nocalls(tail "tailentry()")
