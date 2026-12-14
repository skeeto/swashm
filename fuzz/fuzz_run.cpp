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
//     the remaining fuel, the side exec's fuel and the host's charges,
//     and, for a call that doesn't complete, the backtrace: the same
//     frames, functions and byte offsets, each frame well-formed;
//     on every global after each call; and on the hash of memory,
//     globals and tables at the end;
//   - W agrees with O on every outcome and on the final state while it
//     tracks O: until O ends a call other than by completing, trapping
//     or throwing (M10), or a nested call stops (W, with more fuel,
//     would go on);
//   - the twin's counter: for every completed instantiation and call
//     while W tracks, the change in W's "count" equals O's fuel
//     consumed, main and side exec, less the host's swashm_charge
//     total; when anything threw (the twin's "throws" or a host's), a
//     throw's charge beyond its landing's region is the twin's to miss
//     (§11.7: frames passed, clauses examined, object bytes, collection
//     debt), but each search costs at least a unit (a clause examined
//     or a frame passed), so the count plus the throws is at most the
//     fuel consumed, and a throw that charges nothing for its search
//     fails.
// With config.features, smith adds the 3.0 features (tail calls,
// extended constants, multi-memory, memory64, relaxed SIMD, typed
// function references, exceptions) and imports from the peer instance; the twin
// runs against the peer's twin. Seeds: any bytes; smith maps every
// input to a valid module. Owner: M2 smith;
// backtraces, M4 fuzz; tail calls and extended constants, M6 smith;
// multi-memory and memory64, M7 smith; relaxed SIMD, M8 relaxed;
// exceptions, M10 tests.
//
// This is free and unencumbered software released into the public domain.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../swashm.h"
#include "../swashm_test.h"
#include "smith.cpp"

enum {
    MAXTRACE = 32,
};

struct Trace {
    i64 n;
    i32 funcidx[MAXTRACE];
    i64 offset[MAXTRACE];
};

struct Delta {
    i64   consumed;                 // main and side, less the charges
    i64   side;
    i64   charged;
    b32   nestedstop;
    i64   throws;                   // the host's (M10)
    Trace trace;                    // when the call didn't complete
};

static iz wasmlen;                  // the larger module's, for offsets

// The backtrace of the exec's last trap or stop, each frame checked.
static Trace traceof(Run *r)
{
    Trace        t = {};
    swashm_Frame f[MAXTRACE];
    t.n = swashm_backtrace(r->x, f, MAXTRACE);
    check(t.n>=0 && t.n==swashm_backtrace(r->x, 0, 0), "backtrace count");
    for (i64 i = 0; i<t.n && i<MAXTRACE; i++) {
        check(!!f[i].func, "a frame without a function");
        check(!f[i].instance == (f[i].funcidx<0), "a host frame mismatch");
        check(f[i].offset>=-1 && f[i].offset<wasmlen, "a frame's offset");
        t.funcidx[i] = f[i].funcidx;
        t.offset[i]  = f[i].offset;
    }
    return t;
}

static void sametrace(Trace *a, Trace *b, i32 call)
{
    b32 same = a->n == b->n;
    for (i64 i = 0; same && i<a->n && i<MAXTRACE; i++) {
        same = a->funcidx[i]==b->funcidx[i] && a->offset[i]==b->offset[i];
    }
    if (!same) {
        fprintf(stderr, "fuzz_run: backtraces differ at call %d\n", call);
        for (i32 k = 0; k < 2; k++) {
            Trace *t = k ? b : a;
            fprintf(stderr, "  %s:", k ? "second" : "first ");
            for (i64 i = 0; i<t->n && i<MAXTRACE; i++) {
                fprintf(stderr, " f%d@%lld", t->funcidx[i],
                        (long long)t->offset[i]);
            }
            fputs("\n", stderr);
        }
        __builtin_trap();
    }
}

static Outcome docall(Run *r, Exports *e, Args *a, i64 fuel, Delta *d)
{
    arm(r, e, fuel, fuel/CALLFUEL*SIDEFUEL);
    i64 side    = r->host.sidefuel;
    i64 charged = r->host.charged;
    i64 throws  = r->host.throws;
    r->host.nestedstop = 0;
    swashm_Val    vals[MAXRESULTS] = {};
    swashm_Result res = settle(r, startcall(r, e, a, vals));
    Outcome       o   = outcome(r, res, vals, e->sig[a->func].nresults);
    if (res.status != SWASHM_OK) {
        d->trace = traceof(r);
    }
    if (res.resumable) {
        swashm_abandon(r->x);
    }
    d->side       = r->host.sidefuel - side;
    d->charged    = r->host.charged - charged;
    d->consumed   = fuel - o.fuel + d->side - d->charged;
    d->nestedstop = r->host.nestedstop;
    d->throws     = r->host.throws - throws;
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

// throws: W's throws, the twin's and the host's, each a search costing
// at least a unit; with any, only delta + throws <= consumed holds
static void checkcount(i64 delta, i64 consumed, i64 throws, i32 call)
{
    if (throws ? delta+throws>consumed : delta!=consumed) {
        fprintf(stderr, "fuzz_run: twin counted %lld, fuel consumed %lld,"
                " %lld throws, at call %d (-1: instantiate)\n",
                (long long)delta, (long long)consumed, (long long)throws,
                call);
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

    SmithConfig cfg = {};
    cfg.features = SMITH_M6 | SMITH_M7 | SMITH_M8 | SMITH_M9 | SMITH_M10;
    Smith  sm = smith(&a, input, len, cfg);
    Stream st = newstream(input, len, sm.used);
    wasmlen = sm.len>sm.twinlen ? sm.len : sm.twinlen;  // W's frames too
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
    b32 tracking = (oo.status==SWASHM_OK || oo.status==SWASHM_TRAP ||
                    oo.status==SWASHM_EXCEPTION) && !o.host.nestedstop;
    if (tracking) {
        Outcome t = ow;
        t.fuel = oo.fuel;           // W's fuel differs by design
        compare("instantiations of the module and its twin", &oo, &t, -1);
        if (oo.status == SWASHM_OK) {
            i64 consumed = CALLFUEL - oo.fuel + o.host.sidefuel -
                           o.host.charged;
            i64 throws = (i64)twinthrows(&w, &ew) + w.host.throws;
            checkcount((i64)twincount(&w, &ew), consumed, throws, -1);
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
        sametrace(&dp.trace, &dop.trace, call);
        check(dp.side==dop.side && dp.charged==dop.charged &&
              dp.nestedstop==dop.nestedstop && dp.throws==dop.throws,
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
        u64     thrown = twinthrows(&w, &ew);
        Outcome rw2    = docall(&w, &ew, &args, TWINSCALE*CALLFUEL, &dw);
        i64     delta  = (i64)(twincount(&w, &ew) - before);
        i64     throws = (i64)(twinthrows(&w, &ew) - thrown) + dw.throws;
        rw2.fuel = ro.fuel;
        tracking = (ro.status==SWASHM_OK || ro.status==SWASHM_TRAP ||
                    ro.status==SWASHM_EXCEPTION) && !dop.nestedstop;
        if (tracking) {
            compare("module and twin calls", &ro, &rw2, call);
            if (ro.status == SWASHM_OK) {
                checkcount(delta, dop.consumed, throws, call);
            }
        }
    }
    check(statehash(&p) == statehash(&o), "plain and optimized states differ");
    if (tracking) {
        check(statehash(&o) == statehash(&w), "module and twin states differ");
    }
    return 0;
}
