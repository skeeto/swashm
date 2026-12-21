// h_debug.inc: the debug probe's handler and exit (M14)
//
// Included by run() in interp.cpp after its exits, so that its code
// follows every other handler's and moves none of them (RUNPIN). Uses
// run()'s registers, scratch variables and macros only (§7.7). Owner:
// M14 debug.
//
// A PROBE precedes each live instruction of a debug module (xlat.cpp's
// xprobe). Its fast path reads the site's marks and the exec's step and
// pause state, and goes on. It stops, through probing, at a site marked
// SWASHM_MARK_BREAK, after swashm_debugpause (or an abort, which sets
// the pause), or when a step's bound and wanted marks match: rec at or
// below dbgbound, which is 0 without a step and UINTPTR_MAX for one into
// any frame. The verifier checks that w.lo indexes the instance's sites.
// probing folds the fuel register and stops with DBG_PROBE, ip at the
// PROBE, for enter's dbgrun (debug.cpp) to call the hook and run on
// from the instruction after it: the hook runs out of run(), whose
// registers it would otherwise cost (§9.4's dispatch gate). The run
// resumes on x->fuel, so the sum stays exact. A probe
// charges nothing, so a debug module runs on the fuel of its plain
// translation.
//
// This is free and unencumbered software released into the public domain.

L_PROBE:                                    // w.lo site, w.hi operand top
    t0 = inst->dbgsites[ip[1].w.lo];
    if ((t0 & SWASHM_MARK_BREAK) |
        (u64)__atomic_load_n(&x->dbgpause, __ATOMIC_RELAXED)) {
        goto probing;
    }
    if ((uptr)rec<=x->dbgbound &&
        ((u32)t0 & (u32)x->dbgwant)==(u32)x->dbgwant) {
        goto probing;
    }
    NEXT(2);

  probing:                      // ip at the PROBE
    // Two forms of one exit, for the layout of the code around it. On
    // clang arm64 the goto drew L_EXIT, and RUNPIN(20) at its head, to
    // the end of run(), moving nearly every handler off its offset mod 64
    // (matmul 1.11x master's, vm 1.06x, M14 bench); the return keeps
    // every one in place. Elsewhere the return cost clang's x86-64 two
    // stack operands over §9.4's dispatch limit (379 of 377).
    #if defined(__clang__) && defined(__aarch64__)
    SYNC;
    x->fuel += fuel;
    O0RESTORE;
    return DBG_PROBE;
    #else
    x->fuel += fuel;
    status = DBG_PROBE;
    goto stop;
    #endif
