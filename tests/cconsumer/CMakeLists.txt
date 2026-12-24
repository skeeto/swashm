# cconsumer: a C-only project that fetches swashm (§1.6, §9.3)
#
#   cmake -DSWASHM_SOURCE_DIR=path/to/swashm ...
#
# Built by the cconsumer CTest through ctest --build-and-test. CMake
# links app with the C driver, and check.cmake runs it, through the
# cross build's emulator if any, then fails if the binary needs a C++
# runtime (libc++, libstdc++). The project's own flags are strict, and
# must not turn swashm's warnings into errors.
#
# This is free and unencumbered software released into the public domain.
cmake_minimum_required(VERSION 3.21)
project(cconsumer LANGUAGES C)

add_compile_options(-Wall -Wextra -Wpedantic -Wshadow -Werror)
set(CMAKE_COMPILE_WARNING_AS_ERROR ON)

include(FetchContent)
FetchContent_Declare(swashm SOURCE_DIR "${SWASHM_SOURCE_DIR}")
FetchContent_MakeAvailable(swashm)

add_executable(app main.c)
target_link_libraries(app PRIVATE swashm::swashm)

enable_testing()
find_program(OTOOL otool)
string(REPLACE ";" "$<SEMICOLON>" emulator "${CMAKE_CROSSCOMPILING_EMULATOR}")
add_test(NAME app
  COMMAND ${CMAKE_COMMAND} "-DAPP=$<TARGET_FILE:app>"
          "-DEMULATOR=${emulator}"
          "-DOBJDUMP=${CMAKE_OBJDUMP}" "-DOTOOL=${OTOOL}"
          -P ${CMAKE_CURRENT_SOURCE_DIR}/check.cmake)
