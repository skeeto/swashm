# symcheck.cmake: the symbol gate (§9.4), nm over libswashm.a
#
#   cmake -DNM=nm -DLIB=libswashm.a -DFORMAT=darwin|sysv -P symcheck.cmake
#
# LIB is a library or an object. FORMAT darwin reads `nm -m` (Mach-O),
# sysv reads `nm -f sysv` (ELF and COFF). Fails, listing every offender,
# when LIB:
# - references an undefined symbol outside the allowlist: memcpy, memmove
#   and memset, on Darwin also bzero and __bzero, which clang calls for
#   a memset of zeros (the latter on x86), and compiler-runtime helpers
#   (64-bit division and shifts, bit counts, float conversions on 32-bit
#   hosts, __aeabi_*, the GOT symbol of i686 PIC). Never
#   __stack_chk_fail, ___chkstk_ms, __cxa_*, _Unwind_*, operator new or
#   libm;
# - defines a symbol with external linkage other than swashm_*. The
#   exceptions: the placement new template's instantiations, _ZnwI*,
#   which -O0 emits with vague linkage, since a global operator new
#   cannot be static; and i686 PIC's hidden COMDAT thunks,
#   __x86.get_pc_thunk.*, which every PIE build has;
# - has writable data: .data, .bss, common, small data, thread-locals.
#   Relocated constants (.data.rel.ro, __DATA,__const) are read-only.
# Platform underscores (Darwin, i686 COFF) are accepted on every name.
#
# This is free and unencumbered software released into the public domain.
cmake_minimum_required(VERSION 3.21)

if(NOT NM OR NOT LIB OR NOT FORMAT)
  message(FATAL_ERROR
    "usage: cmake -DNM=nm -DLIB=lib.a -DFORMAT=darwin|sysv -P symcheck.cmake")
endif()

set(undef_ok
  "memcpy|memmove|memset"
  "__u?(div|mod)[sd]i3|__u?divmod[sd]i4"
  "__(popcount|clz|ctz|ffs|parity|bswap)[sd]i2"
  "__(ashl|ashr|lshr|mul|neg)di3|__u?cmpdi2"
  "__fix(uns)?[sd]f[sd]i|__float(un)?[sd]i[sd]f"
  "__aeabi_[a-z0-9_]+"
  "_GLOBAL_OFFSET_TABLE_")
if(FORMAT STREQUAL "darwin")
  list(APPEND undef_ok "(__)?bzero")
endif()
list(JOIN undef_ok "|" undef_ok)
set(undef_ok "^_?(${undef_ok})$")
set(extern_ok
  "^_?(swashm_[A-Za-z0-9_]+|_ZnwI[A-Za-z0-9_]+|__x86\\.get_pc_thunk\\.[a-z]+)$")

if(FORMAT STREQUAL "darwin")
  execute_process(COMMAND "${NM}" -m "${LIB}" RESULT_VARIABLE rc
                  OUTPUT_VARIABLE out ERROR_VARIABLE err)
else()
  execute_process(COMMAND "${NM}" -f sysv "${LIB}" RESULT_VARIABLE rc
                  OUTPUT_VARIABLE out ERROR_VARIABLE err)
endif()
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "symcheck: ${NM} failed on ${LIB}: ${err}")
endif()
string(REPLACE ";" "\;" out "${out}")
string(REPLACE "\n" ";" lines "${out}")

set(bad "")
set(nsyms 0)
set(nundef 0)
foreach(line IN LISTS lines)
  if(FORMAT STREQUAL "darwin")
    # "addr (seg,sect) attributes name": the name is the last token, and
    # the attributes say external or non-external, among others: "weak
    # external automatically hidden", "non-external [no dead strip]",
    # "(undefined) [weak ]external", "(common) (alignment 2^3) external"
    if(NOT line MATCHES
       "^[0-9a-fA-F ]*(\\(([^)]*)\\)) (.*external.*) ([^ ]+)$")
      continue()
    endif()
    set(sect "${CMAKE_MATCH_2}")
    set(attrs "${CMAKE_MATCH_3}")
    set(name "${CMAKE_MATCH_4}")
    set(local OFF)
    if(attrs MATCHES "(^| )non-external")
      set(local ON)
    endif()
    set(undefined OFF)
    if(sect STREQUAL "undefined")
      set(undefined ON)
    endif()
    set(writable OFF)
    if(sect MATCHES "^(__DATA,__(data|bss|common|thread_.*)|common)$")
      set(writable ON)
    endif()
  else()
    # "name |value |class |type |size |line |section"
    set(f "([^|]*)\\|")
    if(NOT line MATCHES "^([^|]+)\\|${f}${f}${f}${f}${f}(.*)$")
      continue()
    endif()
    string(STRIP "${CMAKE_MATCH_1}" name)
    string(STRIP "${CMAKE_MATCH_3}" class)
    string(STRIP "${CMAKE_MATCH_7}" sect)
    if(name STREQUAL "Name" OR name MATCHES "^\\." OR name STREQUAL "@feat.00")
      continue()                    # header, section and COFF marker symbols
    endif()
    set(local OFF)
    if(class MATCHES "^[a-z]$" AND NOT class STREQUAL "w" AND
       NOT class STREQUAL "v")
      set(local ON)
    endif()
    set(undefined OFF)
    if(class STREQUAL "U" OR sect STREQUAL "*UND*")
      set(undefined ON)
    endif()
    # By section where nm names it (ELF), else by class (COFF, where
    # relocated constants are in .rdata, class r)
    set(writable OFF)
    if(sect STREQUAL "")
      if(class MATCHES "^[BbCcDdGgSs]$")
        set(writable ON)
      endif()
    elseif(class MATCHES "^[Cc]$" OR sect STREQUAL "COMMON" OR
           (sect MATCHES "^\\.(data|bss|sdata|sbss|tdata|tbss)([.$].*)?$" AND
            NOT sect MATCHES "^\\.data\\.rel\\.ro"))
      set(writable ON)
    endif()
  endif()

  math(EXPR nsyms "${nsyms} + 1")
  if(undefined)
    math(EXPR nundef "${nundef} + 1")
    if(NOT name MATCHES "${undef_ok}")
      list(APPEND bad "undefined symbol: ${name}")
    endif()
    continue()
  endif()
  if(writable)
    list(APPEND bad "writable data: ${name} (${sect})")
  endif()
  if(NOT local AND NOT name MATCHES "${extern_ok}")
    list(APPEND bad "external definition: ${name}")
  endif()
endforeach()

if(nsyms EQUAL 0)
  message(FATAL_ERROR "symcheck: no symbols read from ${LIB}")
endif()
if(bad)
  list(JOIN bad "\n  " bad)
  message(FATAL_ERROR "symcheck: ${LIB}:\n  ${bad}")
endif()
message(STATUS
  "symcheck: ${LIB}: ${nsyms} symbols, ${nundef} undefined, all allowed")
