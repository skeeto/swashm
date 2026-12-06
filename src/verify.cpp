// verify.cpp: the IR verifier, the linker, the disassembler (§6.13)
//
// The verifier is the trusted half of translation: it reads only the IR,
// the format table, the Code fields and the module's counts. M0 stubs:
// verify rejects everything, irlen knows no instruction, and linkcode
// does nothing, which is safe while nothing runs module code (until
// M2). Owner: M2 verify.
//
// This is free and unencumbered software released into the public domain.

// Check the invariants run() relies on, for one function, before linking.
static b32 verify(swashm_Module *, Code *, Arena)
{
    return 0;
}

// An instruction's length in cells, 0 if malformed or past avail.
static i32 irlen(Cell *, i32)
{
    return 0;
}

// Rewrite op numbers to handler labels and CALL code indexes to Code *,
// and pick call variants by the callee. Cannot fail.
static void linkcode(swashm_Module *, Code *, void *const *)
{
}
