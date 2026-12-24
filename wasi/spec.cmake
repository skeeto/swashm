# spec.cmake: run one WASI program as a wasi-testsuite spec says
#
#   cmake -DWASI=swashm-wasi -DSPEC=prog.json -DWORK=dir -P spec.cmake
#   cmake -DWASI=swashm-wasi -DWASM=prog.wasm -DWORK=dir -P spec.cmake
#
# The spec is a JSON object in the suite's legacy form, every field
# optional; with WASM alone it is prog.json beside prog.wasm, if any.
#   args       the program's arguments, after FILE.wasm
#   env        an object of variables, passed with -e
#   root       a directory beside the spec, copied to WORK/root less its
#              *.cleanup files, and mounted read-write as /
#   exit_code  the expected exit status (0)
#   stdout     the expected start of standard output
#   stderr     the same for standard error
# and this repository's own:
#   wasm       the program, beside the spec (the spec's name)
#   files      an object of paths and contents, written under WORK/root,
#              which is then mounted as / even without root; contents
#              end with a newline, added if missing, and @VAR@ expands
#   links      an object of paths and targets, symlinks made the same way
#   junctions  the same for Windows junctions, to absolute targets
#   modes      an object of paths under WORK/root and modes, such as
#              "444", which they have while the program runs. On Windows
#              that's the read-only attribute, or nothing
#   host       "windows": the test passes at once elsewhere, and "posix":
#              it does on Windows
#   options    swashm-wasi options before FILE.wasm
#   stdin      standard input's text (none), like a file's contents
#   pipe       arguments for another run of the program, alongside, whose
#              standard output is this one's input by a pipe, in the
#              place of stdin, which goes to that run
#   trap       true: the program must trap, an exit status of 134, or 3
#              on Windows, unless exit_code says otherwise
#   wasmtime   false: never compared with wasmtime
# In strings of files, links and options, @ROOT@ is WORK/root, @WORK@ is
# WORK, and @SECRET@ is WORK/secret, a file beside the mount that no
# program may reach. WORK is emptied first, so each test needs its own.
#
# With RUNNER=wasmtime, wasmtime runs the program instead, its options
# translated (-d as --dir, -e as --env, -E as --inherit-env), for the same
# results. A spec with wasmtime false, or with an option that wasmtime has
# nothing like, passes at once and runs nothing. One such is -r: programs
# can write to all of wasmtime's mounts.
#
# This is free and unencumbered software released into the public domain.
cmake_minimum_required(VERSION 3.21)

if(SPEC)
  get_filename_component(dir ${SPEC} DIRECTORY)
  get_filename_component(name ${SPEC} NAME_WLE)
  file(READ ${SPEC} json)
  string(JSON wasm ERROR_VARIABLE err GET "${json}" wasm)
  if(err)
    set(wasm ${name}.wasm)
  endif()
  set(WASM ${dir}/${wasm})
else()
  get_filename_component(dir ${WASM} DIRECTORY)
  get_filename_component(name ${WASM} NAME_WLE)
  set(json "{}")
  if(EXISTS ${dir}/${name}.json)
    file(READ ${dir}/${name}.json json)
  endif()
endif()

string(JSON host ERROR_VARIABLE err GET "${json}" host)
if(NOT err AND ((host STREQUAL "windows" AND NOT CMAKE_HOST_WIN32) OR
                (host STREQUAL "posix" AND CMAKE_HOST_WIN32)))
  return()
endif()

string(JSON modes ERROR_VARIABLE err GET "${json}" modes)
if(NOT err AND EXISTS ${WORK}/root) # a run cut short leaves them
  execute_process(COMMAND chmod -R u+rwx ${WORK}/root)
endif()
file(REMOVE_RECURSE ${WORK})
file(MAKE_DIRECTORY ${WORK})
# Exact bytes: file(WRITE) writes CRLF on Windows. (@VAR@ would expand.)
function(writefile path content)
  file(CONFIGURE OUTPUT "${path}" CONTENT "${content}" @ONLY
       NEWLINE_STYLE UNIX)
endfunction()
writefile(${WORK}/secret "secret\n")
string(JSON stdin ERROR_VARIABLE err GET "${json}" stdin)
if(err)
  set(stdin "")
endif()
writefile(${WORK}/stdin "${stdin}")

function(expand out s)
  string(REPLACE "@ROOT@" "${WORK}/root" s "${s}")
  string(REPLACE "@WORK@" "${WORK}" s "${s}")
  string(REPLACE "@SECRET@" "${WORK}/secret" s "${s}")
  set(${out} "${s}" PARENT_SCOPE)
endfunction()

# The elements of a JSON array field, in out.
function(jsonlist out field)
  set(r "")
  string(JSON n ERROR_VARIABLE err LENGTH "${json}" ${field})
  if(NOT err AND n GREATER 0)
    math(EXPR last "${n} - 1")
    foreach(i RANGE ${last})
      string(JSON v GET "${json}" ${field} ${i})
      list(APPEND r "${v}")
    endforeach()
  endif()
  set(${out} "${r}" PARENT_SCOPE)
endfunction()

# The keys of a JSON object field, in out.
function(jsonkeys out field)
  set(r "")
  string(JSON n ERROR_VARIABLE err LENGTH "${json}" ${field})
  if(NOT err AND n GREATER 0)
    math(EXPR last "${n} - 1")
    foreach(i RANGE ${last})
      string(JSON k MEMBER "${json}" ${field} ${i})
      list(APPEND r "${k}")
    endforeach()
  endif()
  set(${out} "${r}" PARENT_SCOPE)
endfunction()

set(mount 0)
string(JSON root ERROR_VARIABLE err GET "${json}" root)
if(NOT err)
  file(COPY ${dir}/${root}/ DESTINATION ${WORK}/root)
  # LIST_DIRECTORIES lists every directory, matching or not
  file(GLOB_RECURSE junk LIST_DIRECTORIES true ${WORK}/root/*)
  list(FILTER junk INCLUDE REGEX "[.]cleanup$")
  if(junk)
    file(REMOVE_RECURSE ${junk})
  endif()
  set(mount 1)
endif()
jsonkeys(files files)
foreach(f IN LISTS files)
  string(JSON v GET "${json}" files ${f})
  expand(v "${v}")
  writefile(${WORK}/root/${f} "${v}")
  set(mount 1)
endforeach()
jsonkeys(links links)
foreach(l IN LISTS links)
  string(JSON v GET "${json}" links ${l})
  expand(v "${v}")
  get_filename_component(parent ${WORK}/root/${l} DIRECTORY)
  file(MAKE_DIRECTORY ${parent})
  file(CREATE_LINK "${v}" ${WORK}/root/${l} RESULT r SYMBOLIC)
  if(NOT r EQUAL 0)
    message(FATAL_ERROR "${name}: cannot make symlink ${l}: ${r}")
  endif()
  set(mount 1)
endforeach()
jsonkeys(junctions junctions)
foreach(l IN LISTS junctions)
  string(JSON v GET "${json}" junctions ${l})
  expand(v "${v}")
  file(MAKE_DIRECTORY ${WORK}/root)
  file(TO_NATIVE_PATH ${WORK}/root/${l} link)
  file(TO_NATIVE_PATH "${v}" target)
  execute_process(COMMAND cmd /c mklink /J ${link} ${target}
                  RESULT_VARIABLE r OUTPUT_QUIET)
  if(NOT r EQUAL 0)
    message(FATAL_ERROR "${name}: cannot make junction ${l}")
  endif()
  set(mount 1)
endforeach()
if(mount)
  file(MAKE_DIRECTORY ${WORK}/root)
endif()

jsonlist(options options)
set(opts "")
foreach(o IN LISTS options)
  expand(o "${o}")
  list(APPEND opts "${o}")
endforeach()
if(mount)
  list(PREPEND opts -d ${WORK}/root::/)
endif()
string(JSON n ERROR_VARIABLE err LENGTH "${json}" env)
if(NOT err AND n GREATER 0)
  math(EXPR last "${n} - 1")
  foreach(i RANGE ${last})
    string(JSON k MEMBER "${json}" env ${i})
    string(JSON v GET "${json}" env ${k})
    list(APPEND opts -e "${k}=${v}")
  endforeach()
endif()
jsonlist(args args)
jsonlist(pipe pipe)

if(RUNNER STREQUAL "wasmtime")
  string(JSON ok ERROR_VARIABLE err GET "${json}" wasmtime)
  if(NOT err AND NOT ok)
    return()
  endif()
  set(cmd ${WASI} run)
  set(prev "")
  foreach(o IN LISTS opts)
    if(prev STREQUAL "-d")
      list(APPEND cmd --dir "${o}")
    elseif(prev STREQUAL "-e")
      list(APPEND cmd --env "${o}")
    elseif(o STREQUAL "-E")
      list(APPEND cmd --inherit-env)
    elseif(NOT o MATCHES "^-[de]$")
      return()                      # nothing to compare
    endif()
    set(prev "${o}")
    if(NOT o MATCHES "^-[de]$")
      set(prev "")
    endif()
  endforeach()
  list(APPEND cmd -- ${WASM})
else()
  set(cmd ${WASI} ${opts} ${WASM})
endif()
if(pipe)                            # two commands for execute_process
  set(cmd ${cmd} ${pipe} COMMAND ${cmd})
endif()
list(APPEND cmd ${args})

jsonkeys(modes modes)
foreach(m IN LISTS modes)
  string(JSON v GET "${json}" modes ${m})
  if(NOT CMAKE_HOST_WIN32)
    execute_process(COMMAND chmod ${v} ${WORK}/root/${m})
  elseif(v MATCHES "^[0145]")       # its owner can't write to it
    file(CHMOD ${WORK}/root/${m} PERMISSIONS OWNER_READ)
  endif()
endforeach()

execute_process(COMMAND ${cmd}
  INPUT_FILE ${WORK}/stdin
  OUTPUT_VARIABLE out
  ERROR_VARIABLE err
  RESULT_VARIABLE status
  WORKING_DIRECTORY ${WORK}
  ENCODING UTF-8)                   # not the console's code page

if(modes)                           # so that anybody can remove them
  execute_process(COMMAND chmod -R u+rwx ${WORK}/root)
endif()

string(JSON want ERROR_VARIABLE e GET "${json}" exit_code)
if(e)
  set(want 0)
  string(JSON trap ERROR_VARIABLE e GET "${json}" trap)
  if(NOT e AND trap)
    if(CMAKE_HOST_WIN32)
      set(want 3)
    else()
      set(want 134)
    endif()
  endif()
endif()
set(why "")
if(NOT status STREQUAL want)
  set(why "exit status ${status}, not ${want}")
endif()
foreach(stream stdout stderr)
  string(JSON expect ERROR_VARIABLE e GET "${json}" ${stream})
  if(stream STREQUAL "stdout")
    set(got "${out}")
  else()
    set(got "${err}")
  endif()
  string(LENGTH "${expect}" len)
  string(SUBSTRING "${got}" 0 ${len} head)
  if(NOT e AND NOT head STREQUAL expect AND
     NOT (stream STREQUAL "stderr" AND RUNNER STREQUAL "wasmtime"))
    string(APPEND why "\n${stream} does not begin [${expect}]")
  endif()
endforeach()
if(why)
  string(REPLACE ";" " " show "${cmd}")
  message(FATAL_ERROR "${name}: ${why}\n$ ${show}\n"
                      "stdout: [${out}]\nstderr: [${err}]")
endif()
