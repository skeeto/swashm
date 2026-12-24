// irops_exn.inc: IR ops for exception handling (M10, §11.7)
//
// Rows IR(NAME, FORMAT, WIDTH, FLAGS); irops.inc explains the columns
// and the names. Included last, after the acc variants, so that no
// earlier op renumbers. Owner: M10 exnheap (the rows from M10's
// contract), handlers in h_exn.inc.
//
// try_table emits no IR: its Catch entry and clause branch cells live in
// the Code (defs.cpp). Both ops end their block (TERMINATOR) and call
// unwind (exn.cpp) through run()'s unwinding exit, which charges the
// throw's work, the clause's cost, a new object's bytes and the debt
// (§6.6): CHARGES, so each has a reference map and an offset map entry,
// and a stop reruns it, its search going on from where it was. Their own
// region's static cost is paid before them as for any instruction.
//   THROW     ri.d the payload's base: the tag's parameters,
//             materialized in their home slots like call arguments;
//             ri.i the tag index (X1TAG). The 't' role checks base + P
//             against the frame, P the tag type's parameter slots
//   THROWREF  r.a the exnref: null traps SWASHM_TRAP_NULLEXN, a word
//             exnget rejects SWASHM_TRAP_INTERNAL
//
// This is free and unencumbered software released into the public domain.
IR(THROW,       THROW, 1, TRAPS|CHARGES|TERMINATOR|X1TAG)
IR(THROWREF,    A,     1, TRAPS|CHARGES|TERMINATOR)
