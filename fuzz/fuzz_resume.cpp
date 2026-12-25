// fuzz_resume.cpp: sliced, interrupted and yielding runs (§9.5)
//
// Input: smith's bytes (fuzz/smith.cpp), SHAPES (smith_shape.cpp) and
// WRAPS (smith_wrap.cpp) included, then the harness's: the exec's slice,
// the pieces fuel comes in, how often to interrupt, and the calls. The
// module loads once, optimized, and runs twice, each in its own store,
// reentering on a side exec (whose stops become traps):
//   A  the reference: yields don't stop, no interrupts, and each of
//      instantiation and the calls gets CALLFUEL at once;
//   B  the slice from the input (1 to 2^16 or the default), yields that
//      stop, interrupts at random before each start or resume and from
//      host functions, and the same CALLFUEL handed out in pieces of 1
//      to 2^20 at each OUTOFFUEL stop until it is spent; with SHAPES also
//      just what the step needs, at FINE stops a call, one charge after
//      another (smith.cpp's Slicer.fine), so that few places where a
//      call can stop are left out, a host function's throw among them.
// Both make the same calls with the same arguments, and abandon a final
// OUTOFFUEL stop. For some inputs the host drops exceptions, so that
// throws collect (smith.cpp's dropexns). Oracles, each a trap after a
// message on stderr:
//   - B ends each instantiation and call as A does: status, trap code,
//     need, results; and consumes the same total fuel, main and side;
//   - fuel never increases across a stop, and an OUTOFFUEL stop's need
//     exceeds the fuel left;
//   - the same globals after each call, and the same hash of memory,
//     globals and tables at the end;
//   - neither does work that its fuel doesn't pay for, in a call or its
//     instantiation (smith.cpp's checksteps).
// Smith's 3.0 features are on (config.features: tail calls, extended
// constants, peer imports, multi-memory, memory64, relaxed SIMD, typed
// function references, exceptions). Seeds: any bytes. Owner: M2 smith.
//
// This is free and unencumbered software released into the public domain.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../swashm.h"
#include "../swashm_test.h"
#define SMITH_MUTATOR               // smith.cpp's LLVMFuzzerCustomMutator
#include "smith.cpp"

static void differ(char const *what, Outcome *a, Outcome *b, i32 call)
{
    fprintf(stderr, "fuzz_resume: %s at call %d (-1: instantiate)\n",
            what, call);
    sayoutcome("unsliced", a);
    sayoutcome("sliced  ", b);
    __builtin_trap();
}

static void compare(Outcome *a, i64 ca, Outcome *b, i64 cb, i32 call)
{
    // A final stop is resumable in both, whatever its fuel; compare the
    // consumption instead of the remaining fuel.
    if (!sameoutcome(a, b)) {
        differ("outcomes differ", a, b, call);
    } else if (ca != cb) {
        fprintf(stderr, "fuzz_resume: consumed %lld unsliced, %lld sliced\n",
                (long long)ca, (long long)cb);
        differ("fuel differs", a, b, call);
    }
}

extern "C" int LLVMFuzzerTestOneInput(u8 const *data, uz size)
{
    fuzzname = "fuzz_resume";
    if (size > 1<<16) {
        return 0;
    }
    Arena a     = inputarena();
    iz    len   = (iz)size;
    u8   *input = alloc<u8>(&a, len + 1);
    if (len) memcpy(input, data, size);

    SmithConfig    cfg = {};
    cfg.features = SMITH_M6 | SMITH_M7 | SMITH_M8 | SMITH_M9 | SMITH_M10 |
                   SMITH_SHAPES | SMITH_WRAPS;
    Smith          sm = smith(&a, input, len, cfg);
    Stream         st = newstream(input, len, sm.used);
    swashm_Module *m  = loadsmith(&a, sm.wasm, sm.len, 0);

    static long long slices[] = {0, 1, 2, 3, 7, 64, 1000, 1<<16};
    RunConfig ra = {};
    ra.fuel      = CALLFUEL;
    ra.sidefuel  = SIDEFUEL;
    ra.drops     = dropsof(input, len, sm.features, 2);
    RunConfig rb = ra;
    rb.yields     = 1;
    rb.exec.slice = slices[below(&st, countof(slices))];
    rb.fuel       = 0;              // the slicer hands it out

    Stream  hs = newstream(input, len, len);    // B's host interrupts
    hs.rng ^= drawbits(&st, 8);
    Slicer sl = {};
    sl.s            = &st;
    sl.budget       = CALLFUEL;
    sl.interruptpct = below(&st, 4) * 15;
    sl.fine         = sm.features&SMITH_SHAPES ? FINE : 0;

    static Run ua, sb;
    check(setup(&ua, regionblock(0), m, &ra) == SETUP_OK, "setup failed for A");

    // B's setup instantiates with no fuel: the start function, if any,
    // stops at once, and the slicer takes over from there.
    check(setup(&sb, regionblock(1), m, &rb) == SETUP_OK, "setup failed for B");
    if (sl.interruptpct) {
        sb.host.interrupts = &hs;
    }

    Outcome oa = outcome(&ua, ua.init, 0, 0);
    if (ua.init.resumable) {
        swashm_abandon(ua.x);
    }
    ready(&ua);
    i64 ca = CALLFUEL - oa.fuel + ua.host.sidefuel;
    ca += unpaid(&ua, &oa);

    sl.given = 0;
    sl.last  = 0;
    sl.left  = sl.fine;
    sl.burst = BURST;
    swashm_Result rbi = drive(&sl, &sb, sb.init);
    Outcome ob = outcome(&sb, rbi, 0, 0);
    i64     cb = sl.given - ob.fuel + sb.host.sidefuel;
    cb += unpaid(&sb, &ob);
    if (rbi.resumable) {
        swashm_abandon(sb.x);
    }
    sb.inst = rbi.instance ? rbi.instance : sb.inst;
    ready(&sb);
    compare(&oa, ca, &ob, cb, -1);

    Exports e = exportsof(m);
    if (swashm_instancestate(ua.inst)!=SWASHM_READY || !e.n) {
        check(statehash(&ua) == statehash(&sb), "states differ");
        return 0;
    }

    i32 ncalls = 1 + below(&st, MAXCALLS);
    for (i32 call = 0; call < ncalls; call++) {
        Args args = genargs(&st, &e);
        i32  nres = e.sig[args.func].nresults;

        arm(&ua, &e, CALLFUEL, SIDEFUEL);
        i64           side = ua.host.sidefuel;
        swashm_Val    va[MAXRESULTS] = {};
        swashm_Result ra2 = startcall(&ua, &e, &args, va);
        oa = outcome(&ua, ra2, va, nres);
        if (ra2.resumable) {
            swashm_abandon(ua.x);
        }
        ca = CALLFUEL - oa.fuel + ua.host.sidefuel - side;
        checksteps(&ua, ca);
        ca += unpaid(&ua, &oa);

        arm(&sb, &e, 0, SIDEFUEL);
        side = sb.host.sidefuel;
        startslices(&sl, &sb);
        swashm_Val    vb[MAXRESULTS] = {};
        swashm_Result rb2 = drive(&sl, &sb, startcall(&sb, &e, &args, vb));
        ob = outcome(&sb, rb2, vb, nres);
        cb = sl.given - ob.fuel + sb.host.sidefuel - side;
        checksteps(&sb, cb);
        cb += unpaid(&sb, &ob);
        if (rb2.resumable) {
            swashm_abandon(sb.x);
        }
        compare(&oa, ca, &ob, cb, call);

        swashm_Size ne = swashm_exportcount(m);
        for (swashm_Size i = 0; i < ne; i++) {
            check(globalkey(&ua, i) == globalkey(&sb, i), "globals differ");
        }
    }
    check(statehash(&ua) == statehash(&sb), "states differ");
    return 0;
}
