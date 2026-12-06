# fuzz/CMakeLists.txt: the fuzz targets (§9.5), with SWASHM_FUZZ
#
# No targets yet: M1's runner adds fuzz_load and fuzz_json, M2's smith
# and verify agents the rest. Each is one call:
#
#   swashm_add_fuzzer(<name> [UNITY] <source>...)
#
# It builds the executable <name> from the sources, compiled with the
# mandatory flags, -O1 -g, SWASHM_TEST, ASan and UBSan (aborting on the
# first report), and linked to swashm-fuzzlib, a copy of the library
# built the same way. UNITY marks sources that include src/swashm.cpp
# themselves (fuzz_verify): they get the flags, not the library copy.
# The flags travel as the usage requirements of swashm-fuzzflags, so
# the function works from any directory.
#
# Where the compiler links libFuzzer (Homebrew clang, not Apple's), the
# target is a libFuzzer binary. Elsewhere (GCC) fuzz/main_fuzz.cpp, the
# AFL++ persistent loop and corpus replayer (M1), supplies main(); a
# compiler without ASan gets trap-mode UBSan alone.
#
# This is free and unencumbered software released into the public domain.

include(CheckCXXSourceCompiles)
set(CMAKE_REQUIRED_FLAGS -fsanitize=fuzzer)
check_cxx_source_compiles([[
  #include <stddef.h>
  #include <stdint.h>
  extern "C" int LLVMFuzzerTestOneInput(uint8_t const *, size_t) { return 0; }
]] SWASHM_HAVE_LIBFUZZER)
set(CMAKE_REQUIRED_FLAGS "-fsanitize=address,undefined")
check_cxx_source_compiles("int main() { return 0; }" SWASHM_HAVE_ASAN)
unset(CMAKE_REQUIRED_FLAGS)

set(sanitize ${SWASHM_DEBUG})
if(SWASHM_HAVE_ASAN)
  set(sanitize -fsanitize=address,undefined -fno-sanitize-recover=undefined)
  if(SWASHM_I686)
    list(APPEND sanitize -fno-sanitize=alignment)
  endif()
endif()

add_library(swashm-fuzzflags INTERFACE)
target_include_directories(swashm-fuzzflags INTERFACE ${PROJECT_SOURCE_DIR})
target_compile_options(swashm-fuzzflags INTERFACE
  ${SWASHM_BASEFLAGS} ${SWASHM_WARNINGS} -O1 -g ${sanitize})
target_compile_definitions(swashm-fuzzflags INTERFACE SWASHM_TEST)
target_link_options(swashm-fuzzflags INTERFACE ${sanitize})
if(SWASHM_HAVE_LIBFUZZER)
  target_compile_options(swashm-fuzzflags INTERFACE -fsanitize=fuzzer-no-link)
  target_link_options(swashm-fuzzflags INTERFACE -fsanitize=fuzzer)
endif()

add_library(swashm-fuzzlib OBJECT ${PROJECT_SOURCE_DIR}/src/swashm.cpp)
set_target_properties(swashm-fuzzlib PROPERTIES
  CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
target_link_libraries(swashm-fuzzlib PUBLIC swashm-fuzzflags)

function(swashm_add_fuzzer name)
  cmake_parse_arguments(PARSE_ARGV 1 arg "UNITY" "" "")
  set(sources ${arg_UNPARSED_ARGUMENTS})
  if(NOT SWASHM_HAVE_LIBFUZZER)
    set(driver ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/main_fuzz.cpp)
    if(NOT EXISTS ${driver})
      message(FATAL_ERROR
        "swashm: ${name} needs libFuzzer or fuzz/main_fuzz.cpp")
    endif()
    list(APPEND sources ${driver})
  endif()
  add_executable(${name} ${sources})
  set_target_properties(${name} PROPERTIES
    CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
  if(arg_UNITY)
    target_link_libraries(${name} PRIVATE swashm-fuzzflags)
  else()
    target_link_libraries(${name} PRIVATE swashm-fuzzlib)
  endif()
endfunction()
