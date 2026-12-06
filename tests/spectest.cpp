// spectest.cpp: the spec test runner (§9.2), an M0 stub
//
// Usage: swashm-spectest --level 2.0|3.0 [mode flags] file.json
//
// Exits 77 for every file, which CTest reports as Skipped, so the spec
// suites are wired from M0 and run nothing until M1 replaces this with
// the runner on the public API, json.cpp and a platform layer. Built
// twice (tests/CMakeLists.txt): swashm-spectest on the library, and
// swashm-spectest-test on swashm-testlib, with SWASHM_TEST defined and
// the hooks of swashm_test.h, for --plain. Owner: M1 runner.
//
// This is free and unencumbered software released into the public domain.
#include "../swashm.h"
#ifdef SWASHM_TEST
#  include "../swashm_test.h"
#endif

int main()
{
#ifdef SWASHM_TEST
    swashm_testset(0);
#endif
    return swashm_statusname(SWASHM_OK).len ? 77 : 1;
}
