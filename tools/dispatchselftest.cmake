# dispatchselftest.cmake: dispatch.cmake against canned objdump output
#
#   cmake -DDISPATCH=dispatch.cmake -DWORK=dir -P dispatchselftest.cmake
#
# Writes one directory of canned objdump output per case under WORK and
# runs dispatch.cmake with this script as its objdump (FAKE mode below),
# so the gate's reading of each toolchain's output is tested on any host:
#   gnu-cold    GCC x86-64 ELF, where run.cold follows run() in objdump -t
#               (the gate once measured the 2-byte stub and passed); CET
#   collapse    a run() with 10 indirect branches and no baseline fails
#   llvm-coff   llvm-objdump's coff-x86-64 reads as GNU's pe-x86-64
#   ppc64-opd   an ELFv1 symbol names its .opd descriptor
#   s390x       br %r1 counts, br %r14 (return) does not; brasl is a call
#   tail-memmove  tailentry() calling memmove fails, as does an object
#               without tailentry()
#   spills      arm64 [sp operands: at the baseline and a tenth over
#               pass, beyond fails (ACCKILL undone), fewer pass
#
# This is free and unencumbered software released into the public domain.
cmake_minimum_required(VERSION 3.21)

if(FAKE)
  # The canned objdump: the arguments follow the script on the command line.
  set(args "")
  set(after FALSE)
  math(EXPR last "${CMAKE_ARGC} - 1")
  foreach(i RANGE ${last})
    if(after)
      list(APPEND args "${CMAKE_ARGV${i}}")
    elseif(CMAKE_ARGV${i} STREQUAL "-P")
      set(after TRUE)
    endif()
  endforeach()
  list(REMOVE_AT args 0)                       # the script itself
  set(file "")
  if("--version" IN_LIST args)
    set(file version.txt)
  elseif("-t" IN_LIST args)
    set(file syms.txt)
  elseif("-d" IN_LIST args)
    list(FIND args -j j)
    if(j GREATER -1)
      math(EXPR j "${j} + 1")
      list(GET args ${j} sec)
      foreach(a IN LISTS args)
        if(a MATCHES "^--start-address=(.*)$")
          set(file "dis${sec}@${CMAKE_MATCH_1}.txt")
        endif()
      endforeach()
    else()
      foreach(a IN LISTS args)
        if(a MATCHES "^--disassemble(-symbols)?=(.*)$")
          set(file "dis-${CMAKE_MATCH_2}.txt")
        endif()
      endforeach()
    endif()
  elseif("-r" IN_LIST args)
    set(file relocs.txt)
  endif()
  if(NOT file STREQUAL "" AND EXISTS "${FAKE}/${file}")
    execute_process(COMMAND "${CMAKE_COMMAND}" -E cat "${FAKE}/${file}")
  endif()
  return()
endif()

if(NOT DISPATCH OR NOT WORK)
  message(FATAL_ERROR
    "usage: cmake -DDISPATCH=dispatch.cmake -DWORK=dir -P dispatchselftest.cmake")
endif()

set(run _ZN15swashm_internalL3runEP11swashm_ExecPPKPv)
set(gnu "GNU objdump (GNU Binutils) 2.45\n")
set(llvm "LLVM (http://llvm.org/):\n  LLVM version 23.0.0\n")

# A disassembly of n handlers, each of the given instructions, with
# every line in GNU's or llvm's "  ADDR:\tINSN" shape
function(body out format n)
  set(handler "")
  foreach(insn IN LISTS ARGN)
    string(APPEND handler "    10a0:\t${insn}\n")
  endforeach()
  string(REPEAT "${handler}" ${n} text)
  set(${out} "\nx.o:     file format ${format}\n\n\nDisassembly of section .text:\n\n${text}" PARENT_SCOPE)
endfunction()

# One case: its files from name/value pairs, then dispatch.cmake on it
function(runcase name)
  set(dir "${WORK}/dispatch-${name}")
  file(REMOVE_RECURSE "${dir}")
  file(MAKE_DIRECTORY "${dir}")
  set(pairs ${ARGN})
  list(LENGTH pairs n)
  math(EXPR n "${n} / 2 - 1")
  foreach(i RANGE ${n})
    math(EXPR k "${i} * 2")
    math(EXPR v "${k} + 1")
    list(GET pairs ${k} f)
    list(GET pairs ${v} text)
    file(WRITE "${dir}/${f}" "${text}")
  endforeach()
  file(WRITE "${dir}/baselines.txt" "${baselines}")
  execute_process(
    COMMAND "${CMAKE_COMMAND}" "-DOBJDUMP=${CMAKE_COMMAND};-DFAKE=${dir};-P;${CMAKE_CURRENT_LIST_FILE}"
            -DOBJ=x.o "-DCOMPILER=${compiler}"
            "-DBASELINES=${dir}/baselines.txt" -P "${DISPATCH}"
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  set(rc "${rc}" PARENT_SCOPE)
  set(out "${out}${err}" PARENT_SCOPE)
endfunction()

set(failed 0)
function(expect name okrc)
  set(good TRUE)
  if(okrc AND NOT rc EQUAL 0)
    set(good FALSE)
  elseif(NOT okrc AND rc EQUAL 0)
    set(good FALSE)
  endif()
  foreach(re IN ITEMS ${ARGN})
    if(NOT out MATCHES "${re}")
      set(good FALSE)
    endif()
  endforeach()
  if(good)
    message(STATUS "dispatchselftest: ${name}: ok")
  else()
    message(STATUS "dispatchselftest: ${name}: FAILED (rc ${rc})\n${out}")
    math(EXPR failed "${failed} + 1")
    set(failed "${failed}" PARENT_SCOPE)
  endif()
endfunction()

set(zero "\nx.o:     file format elf64-x86-64\n\n    4e30:\tmov    %rdi,%rax\n    4e33:\tret\n")
set(tail _ZN15swashm_internalL9tailentryEPyS0_PNS_4CodeE)

# gnu-cold: the .cold clone, listed after run(), must not stand in for it.
body(hot elf64-x86-64 300 endbr64 "mov    (%rbx),%rax" "add    $0x8,%rbx"
     "jmp    *%rax")
set(compiler GNU-16)
set(baselines "300 GNU-16 elf64-x86-64 cet=1\n")
runcase(gnu-cold
  version.txt "${gnu}"
  syms.txt "0000000000000000 l     F .text\t0000000000004e27 ${run}
0000000000004e30 l     F .text\t0000000000000021 _ZN15swashm_internalL9zeroslotsEPyi
0000000000004e60 l     F .text\t0000000000000030 ${tail}
0000000000000000 l     F .text.unlikely\t0000000000000002 ${run}.cold
"
  "dis.text@0x0.txt" "${hot}"
  "dis.text@0x4e30.txt" "${zero}"
  "dis.text@0x4e60.txt" "${zero}"
  "dis.text.unlikely@0x0.txt" "${zero}")
expect(gnu-cold TRUE "300 indirect branches in 1200 instructions"
       "zeroslots\\(\\): no calls" "tailentry\\(\\): no calls"
       "300 endbr" "within 2% of the baseline 300 for \"GNU-16 elf64-x86-64 cet=1\"")

# collapse: no baseline, yet too few indirect branches fails.
body(flat elf64-x86-64 120 "mov    (%rbx),%rax" "add    $0x8,%rbx"
     "mov    %rax,%rcx" "jmp    0x10a0" "nop" "nop" "nop" "nop" "nop" "nop")
string(APPEND flat "    10a0:\tjmp    *%rax\n")
set(baselines "")
runcase(collapse
  version.txt "${gnu}"
  syms.txt "0000000000000000 l     F .text\t0000000000004e27 ${run}
0000000000004e30 l     F .text\t0000000000000021 _ZN15swashm_internalL9zeroslotsEPyi
0000000000004e60 l     F .text\t0000000000000030 ${tail}
"
  "dis.text@0x0.txt" "${flat}"
  "dis.text@0x4e30.txt" "${zero}"
  "dis.text@0x4e60.txt" "${zero}")
expect(collapse FALSE "1 indirect branches in 1201 instructions"
       "collapsed dispatch")

# llvm-coff: COFF has no sizes, so by symbol; the format reads as pe-.
body(coff coff-x86-64 300 "movq   (%rbx), %rax" "addq   $0x8, %rbx"
     "nop" "jmpq   *%rax")
set(compiler Clang-23)
set(baselines "300 Clang-23 pe-x86-64 cet=0\n")
runcase(llvm-coff
  version.txt "${llvm}"
  syms.txt "[17](sec  1)(fl 0x00)(ty  20)(scl   3) (nx 0) 0x00000000 ${run}
[19](sec  1)(fl 0x00)(ty  20)(scl   3) (nx 0) 0x00004b20 _ZN15swashm_internalL9zeroslotsEPyi
[21](sec  1)(fl 0x00)(ty  20)(scl   3) (nx 0) 0x00004b60 ${tail}
"
  "dis-${run}.txt" "${coff}"
  "dis-_ZN15swashm_internalL9zeroslotsEPyi.txt" "${zero}"
  "dis-${tail}.txt" "${zero}")
expect(llvm-coff TRUE "300 indirect branches in 1200 instructions"
       "within 2% of the baseline 300 for \"Clang-23 pe-x86-64 cet=0\"")

# ppc64-opd: the descriptors at .opd 0x18 and 0x30 point into .text.
body(ppc elf64-powerpc 300 "ld 3, 0(4)" "mtctr 3" "addi 4, 4, 8" "bctr")
set(baselines "")
runcase(ppc64-opd
  version.txt "${llvm}"
  syms.txt "0000000000000018 l     F .opd\t0000000000005c70 ${run}
0000000000000030 l     F .opd\t0000000000000034 _ZN15swashm_internalL9zeroslotsEPyi
0000000000000048 l     F .opd\t0000000000000040 ${tail}
"
  relocs.txt "
RELOCATION RECORDS FOR [.text]:
OFFSET           TYPE                     VALUE
0000000000000018 R_PPC64_REL24            memcpy

RELOCATION RECORDS FOR [.opd]:
OFFSET           TYPE                     VALUE
0000000000000000 R_PPC64_ADDR64           .text
0000000000000018 R_PPC64_ADDR64           .text+0x100
0000000000000020 R_PPC64_TOC              *ABS*
0000000000000030 R_PPC64_ADDR64           .text+0x6000
0000000000000048 R_PPC64_ADDR64           .text+0x6100
"
  "dis.text@0x100.txt" "${ppc}"
  "dis.text@0x6000.txt" "${zero}"
  "dis.text@0x6100.txt" "${zero}")
expect(ppc64-opd TRUE "300 indirect branches in 1200 instructions"
       "no baseline for \"Clang-23 elf64-powerpc cet=0\"")

# s390x: br %r1 dispatches, br %r14 returns; a brasl in zeroslots fails.
body(s390 elf64-s390 300 "lg %r1, 0(%r2)" "la %r2, 8(%r2)" "nopr" "br %r1")
string(APPEND s390 "    10a0:\tbr %r14\n")
runcase(s390x
  version.txt "${llvm}"
  syms.txt "0000000000000000 l     F .text\t0000000000006f5c ${run}
0000000000006f60 l     F .text\t0000000000000026 _ZN15swashm_internalL9zeroslotsEPyi
0000000000006fa0 l     F .text\t0000000000000030 ${tail}
"
  "dis.text@0x0.txt" "${s390}"
  "dis.text@0x6f60.txt" "\nx.o:     file format elf64-s390\n\n    6f60:\tbrasl %r14, 0x6f60\n    6f66:\tR_390_PLT32DBL memset+0x2\n")
expect(s390x FALSE "300 indirect branches in 1201 instructions"
       "zeroslots\\(\\) calls out")

# tail-memmove: tailentry()'s argument move as a memmove call (its empty
# asm undone) fails; so does an object without tailentry().
set(memmove "\nx.o:\tfile format mach-o arm64\n\n    4e60:\tmov x2, x1
    4e64:\tbl 0x4e64 <ltmp0+0x4e64>\n    4e64:\tARM64_RELOC_BRANCH26\t_memmove
    4e68:\tret\n")
body(arm "mach-o arm64" 300 "ldr x9, [x20, #8]!" "add x19, x19, #8" "nop"
     "br x9")
set(compiler Clang-23)
set(baselines "300 Clang-23 mach-o arm64 cet=0\n")
runcase(tail-memmove
  version.txt "${llvm}"
  syms.txt "0000000000000000 l     F __TEXT,__text ${run}
0000000000004e30 l     F __TEXT,__text _ZN15swashm_internalL9zeroslotsEPyi
0000000000004e60 l     F __TEXT,__text ${tail}
"
  "dis-${run}.txt" "${arm}"
  "dis-_ZN15swashm_internalL9zeroslotsEPyi.txt" "${zero}"
  "dis-${tail}.txt" "${memmove}")
expect(tail-memmove FALSE "zeroslots\\(\\): no calls"
       "tailentry\\(\\) calls out")
runcase(tail-missing
  version.txt "${llvm}"
  syms.txt "0000000000000000 l     F __TEXT,__text ${run}
0000000000004e30 l     F __TEXT,__text _ZN15swashm_internalL9zeroslotsEPyi
"
  "dis-${run}.txt" "${arm}"
  "dis-_ZN15swashm_internalL9zeroslotsEPyi.txt" "${zero}")
expect(tail-missing FALSE "_ZN15swashm_internalL9tailentryEP.* missing from x.o")

# spills: 300 handlers, N of them with an [sp operand, against "spills
# 150": 165 passes, 166 fails with the dispatch count unchanged, and
# fewer, 100, passes.
foreach(case "spills-ok;165;TRUE;within 165 \\(the baseline 150"
             "spills-over;166;FALSE;166 stack-pointer operands, beyond 165"
             "spills-fewer;100;TRUE;within 165")
  list(GET case 0 name)
  list(GET case 1 nsp)
  list(GET case 2 okrc)
  list(GET case 3 re)
  math(EXPR nplain "300 - ${nsp}")
  body(a "mach-o arm64" ${nsp} "ldr x8, [sp, #16]" "ldr x9, [x20, #8]!"
       "add x19, x19, #8" "br x9")
  body(b "mach-o arm64" ${nplain} "ldr x8, [x21]" "ldr x9, [x20, #8]!"
       "add x19, x19, #8" "br x9")
  string(REGEX REPLACE "^.*Disassembly of section .text:\n\n" "" b "${b}")
  set(compiler Clang-23)
  set(baselines "300 Clang-23 mach-o arm64 cet=0\nspills 150 Clang-23 mach-o arm64 cet=0\n")
  runcase(${name}
    version.txt "${llvm}"
    syms.txt "0000000000000000 l     F __TEXT,__text ${run}
0000000000004e30 l     F __TEXT,__text _ZN15swashm_internalL9zeroslotsEPyi
0000000000004e60 l     F __TEXT,__text ${tail}
"
    "dis-${run}.txt" "${a}${b}"
    "dis-_ZN15swashm_internalL9zeroslotsEPyi.txt" "${zero}"
    "dis-${tail}.txt" "${zero}")
  expect(${name} ${okrc} "300 indirect branches in 1200 instructions"
         "run\\(\\): ${nsp} stack-pointer operands" "${re}")
endforeach()

if(failed GREATER 0)
  message(FATAL_ERROR "dispatchselftest: ${failed} case(s) failed")
endif()
