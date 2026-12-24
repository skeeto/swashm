# odr: a C++ program with its own Arena, Patch, Code, ... linked with
# swashm under LTO (§1.3, §17)
#
#   cmake -DSWASHM_SOURCE_DIR=path/to/swashm ...
#
# Built by the odr CTest through ctest --build-and-test, GCC only: the
# whole project with CMAKE_INTERPROCEDURAL_OPTIMIZATION, as an embedder
# builds it, and the link with -Wodr -Wlto-type-mismatch as errors.
# GCC's LTO merges types by their mangled names, so a swashm type at
# global scope would meet host.cpp's same-named one and fail the link.
# -g keeps every type in the LTO stream: without it, -O2 can optimize a
# type away before GCC compares it. On Darwin, an archive's members
# skipped LTO, so there host links swashm's object instead.
#
# A canary first: two TUs that disagree on a struct must fail to link
# with these flags, or this test would pass without checking anything.
#
# This is free and unencumbered software released into the public domain.
cmake_minimum_required(VERSION 3.21)
project(odr LANGUAGES C CXX)

set(odrflags -Wodr -Wlto-type-mismatch -Werror=odr -Werror=lto-type-mismatch)
string(APPEND CMAKE_CXX_FLAGS " -g")
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION ON)

set(dir "${CMAKE_CURRENT_BINARY_DIR}/canary")
file(WRITE "${dir}/a.cpp" "struct Arena { char *beg, *end; };\n"
  "int len(Arena *a) { return (int)(a->end - a->beg); }\n")
file(WRITE "${dir}/b.cpp" "struct Arena { char *beg, *end; int n; };\n"
  "int len(Arena *);\n"
  "int main() { char b[4]; Arena a = {b, b+1, 2}; return len(&a) - 1 + a.n - 2; }\n")
try_compile(canary "${dir}/build"   # a directory: for CMake before 3.25
  SOURCES "${dir}/a.cpp" "${dir}/b.cpp"
  COMPILE_DEFINITIONS -flto -g
  LINK_OPTIONS -flto ${odrflags}
  OUTPUT_VARIABLE out)
# Match the diagnostic, not the flag: a failed link's output also holds
# its command line, with -Wodr in it, whatever made it fail.
if(canary OR NOT out MATCHES "violates the C\\+\\+ One Definition Rule")
  message(FATAL_ERROR "odr: the canary's ODR violation went undiagnosed:\n${out}")
endif()

include(FetchContent)
FetchContent_Declare(swashm SOURCE_DIR "${SWASHM_SOURCE_DIR}")
FetchContent_MakeAvailable(swashm)

add_executable(host host.cpp)
set_target_properties(host PROPERTIES
  CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
target_compile_options(host PRIVATE -Wall -Wextra -Werror)
target_link_options(host PRIVATE ${odrflags})
target_include_directories(host PRIVATE "${SWASHM_SOURCE_DIR}")
if(APPLE)
  target_sources(host PRIVATE $<TARGET_OBJECTS:swashm>)
else()
  target_link_libraries(host PRIVATE swashm::swashm)
endif()

enable_testing()
add_test(NAME host COMMAND host)
