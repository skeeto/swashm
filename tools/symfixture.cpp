// symfixture.cpp: one of each symbol gate violation (gate-symbols-selftest)
//
// symcheck.cmake must reject this object and name every offender, so a
// parser change that silently skips lines fails a test instead of
// passing a bad library. Never part of the library.
//
// This is free and unencumbered software released into the public domain.

extern "C" double sin(double);              // an undefined libm reference

int fixture_external(int x)                 // a non-swashm external
{
    return x + 1;
}

[[gnu::used]] static int fixture_counter;   // writable data

[[gnu::noinline]] inline int fixture_inline(int x)      // a weak definition
{
    return x * 3;
}

[[gnu::used]] static double fixture_use(double x)
{
    fixture_counter++;
    return sin(x) + fixture_inline((int)x);
}
