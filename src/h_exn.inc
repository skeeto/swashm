// h_exn.inc: exception handlers: THROW, THROWREF (M10, §11.7)
//
// Included by run() in interp.cpp, last. Handlers use run()'s registers,
// its scratch variables and its macros only, and follow §7.7, as
// h_ctl.inc's do. Both hand the throw to run()'s unwinding exit with
// t0 = UW_*, which syncs, folds the fuel register, calls unwind
// (exn.cpp) and either continues at the landing or returns its status.
// unwind reads the operands from the IR at x->r.ip. Owner: M10 exnheap.
//
// This is free and unencumbered software released into the public domain.

  L_THROW:                      // ri.d payload base, ri.i tag
    t0 = UW_THROW;
    goto unwinding;

  L_THROWREF:                   // r.a the exnref
    t0 = UW_THROWREF;
    goto unwinding;
