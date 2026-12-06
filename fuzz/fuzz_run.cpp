// fuzz_run.cpp: plain against optimized translation, and the fuel twin (§9.5)
//
// Input: smith's bytes (fuzz/smith.cpp), then the harness's: whether
// reentry uses the caller's exec or a side exec, whether yields stop,
// and the calls. Each input becomes a smith module and its twin. The
// module loads twice, plainly (swashm_testset) and optimized, and the
// twin once, optimized; each load must succeed. Three runs follow, each
// in its own store: P (plain), O (optimized) and W (the twin, with
// TWINSCALE times the fuel). Each instantiates (the start function under
// CALLFUEL), then makes up to MAXCALLS export calls, the same in each
// run, each under CALLFUEL with the call budget reset; a YIELDED call
// is resumed until it ends, any other resumable stop abandoned.
// Oracles, each a trap after a message on stderr:
//   - P and O agree on every outcome: status, trap code, resumability,
//     need, results (bits, NaN payloads included; funcrefs by export),
//     the remaining fuel, the side exec's fuel and the host's charges;
//     on every global after each call; and on the hash of memory,
//     globals and tables at the end;
//   - W agrees with O on every outcome and on the final state while it
//     tracks O: until O ends a call other than by completing or
//     trapping, or a nested call stops (W, with more fuel, would go on);
//   - the twin's counter: for every completed instantiation and call
//     while W tracks, the change in W's "count" equals O's fuel
//     consumed, main and side exec, less the host's swashm_charge total.
// Seeds: any bytes; smith maps every input to a valid module. Owner: M2 smith.
//
// This is free and unencumbered software released into the public domain.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../swashm.h"
#include "../swashm_test.h"
#include "smith.cpp"

struct Delta {
    i64 consumed;                   // main and side, less the charges
    i64 side;
    i64 charged;
    b32 nestedstop;
};

static Outcome docall(Run *r, Exports *e, Args *a, i64 fuel, Delta *d)
{
    arm(r, e, fuel, fuel/CALLFUEL*SIDEFUEL);
    i64 side    = r->host.sidefuel;
    i64 charged = r->host.charged;
    r->host.nestedstop = 0;
    swashm_Val    vals[MAXRESULTS] = {};
    swashm_Result res = settle(r, startcall(r, e, a, vals));
    Outcome       o   = outcome(r, res, vals, e->sig[a->func].nresults);
    if (res.resumable) {
        swashm_abandon(r->x);
    }
    d->side       = r->host.sidefuel - side;
    d->charged    = r->host.charged - charged;
    d->consumed   = fuel - o.fuel + d->side - d->charged;
    d->nestedstop = r->host.nestedstop;
    return o;
}

static void compare(char const *what, Outcome *a, Outcome *b, i32 call)
{
    if (!sameoutcome(a, b) || a->fuel!=b->fuel) {
        fprintf(stderr, "fuzz_run: %s differ at call %d\n", what, call);
        sayoutcome("first ", a);
        sayoutcome("second", b);
        __builtin_trap();
    }
}

static void checkcount(i64 delta, i64 consumed, i32 call)
{
    if (delta != consumed) {
        fprintf(stderr, "fuzz_run: twin counted %lld, fuel consumed %lld,"
                " at call %d (-1: instantiate)\n", (long long)delta,
                (long long)consumed, call);
        __builtin_trap();
    }
}

static Outcome initoutcome(Run *r)
{
    r->init = settle(r, r->init);
    Outcome o = outcome(r, r->init, 0, 0);
    if (r->init.resumable) {
        swashm_abandon(r->x);
    }
    ready(r);
    return o;
}

extern "C" int LLVMFuzzerTestOneInput(u8 const *data, uz size)
{
    fuzzname = "fuzz_run";
    if (size > 1<<16) {
        return 0;
    }
    Arena a     = inputarena();
    iz    len   = (iz)size;
    u8   *input = alloc<u8>(&a, len + 1);
    if (len) memcpy(input, data, size);

    Smith  sm = smith(&a, input, len, SmithConfig{});
    Stream st = newstream(input, len, sm.used);
    swashm_Module *mp = loadsmith(&a, sm.wasm, sm.len, 1);
    swashm_Module *mo = loadsmith(&a, sm.wasm, sm.len, 0);
    swashm_Module *mw = loadsmith(&a, sm.twin, sm.twinlen, 0);

    RunConfig rc = {};
    rc.sameexec  = below(&st, 2);
    rc.yields    = below(&st, 2);
    rc.fuel      = CALLFUEL;
    rc.sidefuel  = SIDEFUEL;
    RunConfig rw = rc;
    rw.fuel      = TWINSCALE*CALLFUEL;
    rw.sidefuel  = TWINSCALE*SIDEFUEL;

    static Run p, o, w;
    check(setup(&p, regionblock(0), mp, &rc) == SETUP_OK, "setup failed for P");
    check(setup(&o, regionblock(1), mo, &rc) == SETUP_OK, "setup failed for O");
    check(setup(&w, regionblock(2), mw, &rw) == SETUP_OK, "setup failed for W");

    Exports e = exportsof(mo);
    Exports ew = exportsof(mw);
    check(e.n==ew.n && ew.count>=0, "the twin's exports differ");

    Outcome op = initoutcome(&p);
    Outcome oo = initoutcome(&o);
    Outcome ow = initoutcome(&w);
    compare("plain and optimized instantiations", &op, &oo, -1);
    b32 tracking = (oo.status==SWASHM_OK || oo.status==SWASHM_TRAP) &&
                   !o.host.nestedstop;
    if (tracking) {
        Outcome t = ow;
        t.fuel = oo.fuel;           // W's fuel differs by design
        compare("instantiations of the module and its twin", &oo, &t, -1);
        if (oo.status == SWASHM_OK) {
            i64 consumed = CALLFUEL - oo.fuel + o.host.sidefuel -
                           o.host.charged;
            checkcount((i64)twincount(&w, &ew), consumed, -1);
        }
    }
    if (swashm_instancestate(o.inst) != SWASHM_READY || !e.n) {
        check(statehash(&p) == statehash(&o), "states differ");
        return 0;
    }

    i32 ncalls = 1 + below(&st, MAXCALLS);
    for (i32 call = 0; call < ncalls; call++) {
        Args  args = genargs(&st, &e);
        Delta dp = {}, dop = {}, dw = {};
        Outcome rp = docall(&p, &e, &args, CALLFUEL, &dp);
        Outcome ro = docall(&o, &e, &args, CALLFUEL, &dop);
        compare("plain and optimized calls", &rp, &ro, call);
        check(dp.side==dop.side && dp.charged==dop.charged &&
              dp.nestedstop==dop.nestedstop,
              "plain and optimized host effects differ");
        swashm_Size ne = swashm_exportcount(mo);
        for (swashm_Size i = 0; i < ne; i++) {
            check(globalkey(&p, i) == globalkey(&o, i),
                  "plain and optimized globals differ");
        }

        if (!tracking) {
            continue;
        }
        u64     before = twincount(&w, &ew);
        Outcome rw2    = docall(&w, &ew, &args, TWINSCALE*CALLFUEL, &dw);
        i64     delta  = (i64)(twincount(&w, &ew) - before);
        rw2.fuel = ro.fuel;
        tracking = (ro.status==SWASHM_OK || ro.status==SWASHM_TRAP) &&
                   !dop.nestedstop;
        if (tracking) {
            compare("module and twin calls", &ro, &rw2, call);
            if (ro.status == SWASHM_OK) {
                checkcount(delta, dop.consumed, call);
            }
        }
    }
    check(statehash(&p) == statehash(&o), "plain and optimized states differ");
    if (tracking) {
        check(statehash(&o) == statehash(&w), "module and twin states differ");
    }
    return 0;
}
