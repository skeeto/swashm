# interfaces.cmake: the design keeps up with the contract (§12.1, §12.3)
#
#   cmake -DDEFS=src/defs.cpp -DDESIGN=doc/design.md -P interfaces.cmake
#
# Every cross-file prototype in defs.cpp (a "[[maybe_unused]] static"
# declaration that ends in ";", not a definition, or one under another
# attribute list, such as interp.cpp's "[[gnu::noinline]] static"
# prototypes, M6) must be named, as
# "name(", in the code block of design §12.3. Fails listing the names
# that are missing, or if it finds neither prototypes nor the section:
# the gate must not pass by losing track of either. §12.3 may list more,
# for milestones not yet built.
#
# This is free and unencumbered software released into the public domain.
cmake_minimum_required(VERSION 3.21)

if(NOT DEFS OR NOT DESIGN)
  message(FATAL_ERROR
    "usage: cmake -DDEFS=defs.cpp -DDESIGN=design.md -P interfaces.cmake")
endif()

file(READ "${DEFS}" defs)
# Declarations only: from the attribute to the closing ");" with no "{"
# or ";" between, so a definition never matches.
string(REGEX MATCHALL
  "\\[\\[[a-z_:, ]+\\]\\][ \t\n]*static[^;{]*[ *&][a-z_0-9]+\\([^;{]*\\);"
  decls "${defs}")
set(names "")
foreach(decl IN LISTS decls)
  string(REGEX MATCH "[ *&]([a-z_0-9]+)\\(" ignored "${decl}")
  list(APPEND names "${CMAKE_MATCH_1}")
endforeach()
list(REMOVE_DUPLICATES names)
list(LENGTH names count)
if(count LESS 20)
  message(FATAL_ERROR
    "interfaces: only ${count} prototypes found in ${DEFS}")
endif()

file(READ "${DESIGN}" design)
string(FIND "${design}" "\n### 12.3 Interfaces\n" begin)
string(FIND "${design}" "\n### 12.4 " end)
if(begin LESS 0 OR end LESS begin)
  message(FATAL_ERROR "interfaces: no §12.3 in ${DESIGN}")
endif()
math(EXPR len "${end} - ${begin}")
string(SUBSTRING "${design}" ${begin} ${len} section)

set(missing "")
foreach(name IN LISTS names)
  if(NOT section MATCHES "[^a-z_0-9]${name}\\(")
    list(APPEND missing "${name}")
  endif()
endforeach()
if(missing)
  list(JOIN missing " " missing)
  message(FATAL_ERROR "interfaces: defs.cpp prototypes missing from "
    "design §12.3: ${missing}")
endif()
message(STATUS "interfaces: ${count} prototypes, all in §12.3")
