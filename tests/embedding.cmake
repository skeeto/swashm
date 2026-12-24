# embedding.cmake: compile the C blocks of doc/embedding.md
#
#   cmake -DDOC=doc/embedding.md -DOUT=dir [-DCC=cc -DINC=srcdir
#         [-DFLAGS=...]] -P embedding.cmake
#
# Extracts every ```c block, in order, into OUT/embedding.c: a block
# whose first line is "// POSIX" under #ifndef _WIN32, "// Win32" under
# #ifdef _WIN32, any other on every host. Then compiles it with CC, with
# warnings as errors, and fails if the compile does, or if the guide has
# lost its blocks. The doc-embedding CTests run this with the host
# compiler and, when there is one, a MinGW cross compiler. Without CC
# it only extracts, for the build to compile with embedding_main.c,
# which runs the blocks (doc-embedding-run). There runquanta's comment
# "... other work ..." is a call of that file's otherwork.
#
# This is free and unencumbered software released into the public domain.
cmake_minimum_required(VERSION 3.21)

file(READ "${DOC}" text)
# Semicolons would split the blocks into list elements
string(REPLACE ";" "@SEMI@" text "${text}")
string(REGEX MATCHALL "```c\n[^`]*```" blocks "${text}")
list(LENGTH blocks nblocks)
if(nblocks LESS 10)
  message(FATAL_ERROR "${DOC}: only ${nblocks} C blocks")
endif()

string(REPLACE "// ... other work ..." "otherwork()@SEMI@" worked "${blocks}")
if(worked STREQUAL blocks)
  message(FATAL_ERROR "${DOC}: runquanta has lost its other work")
endif()
set(blocks "${worked}")

set(out "// Generated from ${DOC} by tests/embedding.cmake\n")
string(APPEND out "void otherwork(void);\n")
set(i 0)
foreach(block IN LISTS blocks)
  math(EXPR i "${i} + 1")
  string(REGEX REPLACE "^```c\n" "" block "${block}")
  string(REGEX REPLACE "```$" "" block "${block}")
  string(REPLACE "@SEMI@" ";" block "${block}")
  if(block MATCHES "^// POSIX\n")
    string(APPEND out "\n// block ${i}\n#ifndef _WIN32\n${block}#endif\n")
  elseif(block MATCHES "^// Win32\n")
    string(APPEND out "\n// block ${i}\n#ifdef _WIN32\n${block}#endif\n")
  else()
    string(APPEND out "\n// block ${i}\n${block}")
  endif()
endforeach()

file(MAKE_DIRECTORY "${OUT}")
file(WRITE "${OUT}/embedding.c" "${out}")
if(NOT CC)
  return()                          # extract only, for doc-embedding-run
endif()
separate_arguments(flags UNIX_COMMAND "${FLAGS}")
execute_process(
  COMMAND "${CC}" -std=gnu99 -Wall -Wextra -pedantic -Werror ${flags}
          "-I${INC}" -c "${OUT}/embedding.c" -o "${OUT}/embedding.o"
  RESULT_VARIABLE status)
if(NOT status EQUAL 0)
  message(FATAL_ERROR "${DOC}: its C blocks don't compile with ${CC}")
endif()
message(STATUS "${DOC}: ${nblocks} C blocks compile with ${CC}")
