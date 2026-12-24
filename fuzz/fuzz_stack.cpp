// fuzz_stack.cpp: stack exhaustion under any slicing (§9.5)
//
// Input: smith's bytes (fuzz/smith.cpp), with config.recurse: every
// function first counts its entry in the global "entries" and calls
// another, so any call recurses until a stack runs out; with tail
// calls, the call is sometimes a return_call, and goes now and then
// through a table, through the peer instance and back, to a host
// function that traps, or with typed function references through
// call_ref (smith_tail.cpp's altprologue), so that the stack runs out
// on each call path, tail calls' included. With exceptions (M10), the
// module items (tags, imported ones too, exnref globals, tables and
// params) come in, and a prologue may throw once "entries" reaches a
// depth of 1 to 2^14 (smith_exn.cpp's exnprologue), its call inside a
// try_table whose clause catches another tag: the throw passes every
// frame below it, examining each clause, and ends the call uncaught
// (or traps, landing on another prologue's), unless the stack or the
// fuel runs out first. Then the
// harness's: the value stack size and frame record count of the exec,
// the slicing, and the export to call. The module loads once, optimized,
// and runs in fresh stores with that exec configuration, reentering on
// a side exec. Each run instantiates under STACKFUEL at once, then calls
// the one export with the same arguments:
//   R  STACKFUEL at once;
//   B  sliced (fuzz_resume's slicer, interrupts and yields included),
//      with the main exec's fuel R consumed if R was EXHAUSTED, else
//      STACKFUEL;
//   C  when R was EXHAUSTED, sliced, with one unit less than R's main
//      exec consumed.
// Oracles, each a trap after a message on stderr:
//   - R doesn't complete: every function recurses unconditionally (or
//     throws, which ends the call with EXCEPTION, never OK);
//   - B ends as R does (status, trap code, need, results), with the same
//     entries and the same fuel consumed, main and side: exhaustion at
//     the same depth, and a throw's search (a unit per frame passed,
//     clause examined, and try_table without a clause or closed, §11.7)
//     costs the same in slices; unless an interrupt at a host function's
//     rethrow ends B's call, not resumable (§11.7, smith.cpp's
//     rethrowstop), where R goes on;
//   - C stops with OUTOFFUEL, never EXHAUSTED, at no more entries than
//     R: running out of fuel and of stack never stand in for each other;
//     or, as B may, with that interrupt;
//   - when every prologue call from the export on is a return_call
//     (Smith.tailonly, config.features), R stops with OUTOFFUEL, or
//     EXHAUSTED with no more entries than functions: a tail call cycle
//     runs in constant stack.
// Seeds: any bytes. Owner: M2 smith; exceptions, M10 tests.
//
// This is free and unencumbered software released into the public domain.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../swashm.h"
#include "../swashm_test.h"
#include "smith.cpp"

enum : i64 {
    STACKFUEL = 1<<24,
};

struct Result {
    Outcome o;
    i64     consumed;               // by the main exec
    i64     side;                   // by the side exec
    i64     entries;
    b32     ready;
};

static i64 entriesof(Run *r, Exports *e)
{
    return (i64)(u32)globalkey(r, e->entries);
}

// One run: setup, instantiate, then the call with the slicer, or with
// all of budget at once when sl is null.
static Result onerun(Run *r, swashm_Module *m, RunConfig *rc, Exports *e,
                     Args *args, Slicer *sl, i64 budget)
{
    Result res = {};
    check(setup(r, regionblock(0), m, rc) == SETUP_OK, "setup failed");
    r->init = settle(r, r->init);
    if (r->init.resumable) {
        swashm_abandon(r->x);
    }
    ready(r);
    if (swashm_instancestate(r->inst) != SWASHM_READY) {
        return res;
    }
    res.ready = 1;

    swashm_Val    vals[MAXRESULTS] = {};
    swashm_Result cr = {};
    i64           side = r->host.sidefuel;
    if (sl) {
        arm(r, e, 0, SIDEFUEL);
        sl->budget = budget;
        startslices(sl, r);
        cr = drive(sl, r, startcall(r, e, args, vals));
    } else {
        arm(r, e, budget, SIDEFUEL);
        cr = settle(r, startcall(r, e, args, vals));
    }
    res.o = outcome(r, cr, vals, e->sig[args->func].nresults);
    if (cr.resumable) {
        swashm_abandon(r->x);
    }
    i64 given = sl ? sl->given : budget;
    res.consumed = given - res.o.fuel;
    res.side     = r->host.sidefuel - side;
    res.entries  = entriesof(r, e);
    return res;
}

// A sliced call ended by an interrupt at a host function's rethrow
// (§11.7), which checktop excused: R, never interrupted, goes on.
static b32 interruptended(Result *r)
{
    return r->o.status==SWASHM_INTERRUPTED && !r->o.resumable;
}

static void differ(char const *what, Result *a, Result *b)
{
    fprintf(stderr, "fuzz_stack: %s\n", what);
    fprintf(stderr, "  entries %lld and %lld,"
            " consumed %lld+%lld and %lld+%lld\n",
            (long long)a->entries, (long long)b->entries,
            (long long)a->consumed, (long long)a->side,
            (long long)b->consumed, (long long)b->side);
    sayoutcome("first ", &a->o);
    sayoutcome("second", &b->o);
    __builtin_trap();
}

extern "C" int LLVMFuzzerTestOneInput(u8 const *data, uz size)
{
    fuzzname = "fuzz_stack";
    if (size > 1<<16) {
        return 0;
    }
    Arena a     = inputarena();
    iz    len   = (iz)size;
    u8   *input = alloc<u8>(&a, len + 1);
    if (len) memcpy(input, data, size);

    SmithConfig    cfg = {};
    cfg.recurse  = 1;
    cfg.features = SMITH_M6 | SMITH_M7 | SMITH_M8 | SMITH_M9 | SMITH_M10;
    Smith          sm  = smith(&a, input, len, cfg);
    Stream         st  = newstream(input, len, sm.used);
    swashm_Module *m   = loadsmith(&a, sm.wasm, sm.len, 0);
    Exports        e   = exportsof(m);
    check(e.entries >= 0, "no entries global");

    static swashm_Size stacks[] = {1<<12, 1<<14, 1<<16, 1<<18, 1<<20};
    static int         frames[] = {8, 64, 500, 4096, 16384};
    RunConfig rc  = {};
    rc.exec.stack  = stacks[below(&st, countof(stacks))];
    rc.exec.frames = frames[below(&st, countof(frames))];
    rc.fuel        = STACKFUEL;
    rc.sidefuel    = SIDEFUEL;
    Args args = genargs(&st, &e);

    static Run r;
    i32 s = setup(&r, regionblock(0), m, &rc);
    if (s != SETUP_OK) {
        // Only the exec configuration may fail to fit.
        check(r.store && r.side && !r.x, "setup failed");
        return 0;
    }

    Result rr = onerun(&r, m, &rc, &e, &args, 0, STACKFUEL);
    if (!rr.ready) {
        return 0;
    }
    check(rr.o.status != SWASHM_OK, "unbounded recursion completed");
    b32 exhausted = rr.o.status == SWASHM_EXHAUSTED;
    if (sm.tailonly>>args.func & 1) {
        // Tail calls alone: once each function on the cycle was entered,
        // at the one frame, the stack can no longer run out.
        if (exhausted && rr.entries>(i64)e.n) {
            differ("a tail call cycle exhausted the stack", &rr, &rr);
        }
        check(exhausted || rr.o.status==SWASHM_OUTOFFUEL,
              "a tail call cycle ended other than by fuel or stack");
    }

    RunConfig rs = rc;
    rs.yields = 1;
    static long long slices[] = {0, 1, 3, 64, 1<<16};
    rs.exec.slice = slices[below(&st, countof(slices))];
    Slicer sl = {};
    sl.s            = &st;
    sl.interruptpct = below(&st, 3) * 20;

    Result rb = onerun(&r, m, &rs, &e, &args, &sl,
                       exhausted ? rr.consumed : STACKFUEL);
    if (interruptended(&rb)) {
        return 0;
    } else if (!sameoutcome(&rr.o, &rb.o) || rr.entries!=rb.entries ||
        rr.consumed!=rb.consumed || rr.side!=rb.side) {
        differ("a sliced run ends differently", &rr, &rb);
    }

    if (exhausted && rr.consumed>0) {
        Result rc2 = onerun(&r, m, &rs, &e, &args, &sl, rr.consumed - 1);
        if ((rc2.o.status!=SWASHM_OUTOFFUEL && !interruptended(&rc2)) ||
            rc2.entries>rr.entries) {
            differ("one unit less fuel doesn't stop for fuel", &rr, &rc2);
        }
    }
    return 0;
}
