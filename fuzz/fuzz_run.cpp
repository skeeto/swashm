// fuzz_run.cpp: plain against optimized translation, and the fuel twin (§9.5)
//
// Input: smith's bytes (fuzz/smith.cpp), then the harness's: whether
// reentry uses the caller's exec or a side exec, whether yields stop,
// and the calls. Each input becomes a smith module and its twin. The
// module loads three times, plainly (swashm_testset), optimized, and
// for debugging (M14), and the twin once, optimized; each load must
// succeed. Four runs follow, each in its own store: P (plain), O
// (optimized), W (the twin, with TWINSCALE times the fuel) and D (the
// debug load, with a debug hook on both execs, dhook). Each instantiates (the start function under
// CALLFUEL), then makes up to MAXCALLS export calls, the same in each
// run, each under CALLFUEL with the call budget reset; a YIELDED call
// is resumed until it ends, and in D a DEBUGSTOP (M16), any other
// resumable stop abandoned.
// Oracles, each a trap after a message on stderr:
//   - D agrees with P on every outcome, backtrace, host effect, global
//     and the final state: its hook, at each event, at random marks or
//     clears a site, steps (into, over, out or not, wanting random
//     marks) or pauses, and reads every view, which must hold together
//     (dhook), but never refuels or aborts, so nothing it does shows;
//     and a call or instantiation of D that traps, exhausts the stack,
//     runs out of memory or of fuel in Wasm (with frames: not in an
//     instantiation's segments; for fuel, no host function innermost,
//     whose own swashm_charge stop raises none) had a FAULT or
//     OUTOFFUEL event whose frames, functions and offsets are the
//     backtrace's after;
//   - D's suspensions (M16): the hook also returns SUSPEND at random,
//     at any event, which stops the call with a resumable DEBUGSTOP
//     exactly where the event is suspendable (a site in the store's
//     only call: the main exec, no host call in progress) and acts as
//     CONTINUE elsewhere; the driver (dsettle) reads the views from
//     outside the hook, which must be the event's frames and the
//     backtrace's, steps (into, over, out or none) or pauses at random,
//     and resumes, so that a suspension shows in nothing either; D's
//     YIELDED, OUTOFFUEL and INTERRUPTED stops are viewable likewise,
//     the views the backtrace's frames (its end, after a stop a host
//     function passed on from a nested call: samelive), and its idle
//     exec refuses the views and steps over or out;
//   - D's events: suspendable as just said, and with the marks that
//     swashm_debugmark reads (-1) at a site event, 0 at any other;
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
//     (§11.7: frames passed, clauses examined, try_tables without any or
//     closed, object bytes, collection debt), but each search costs at
//     least a unit (a clause examined or a frame passed), so the count
//     plus the throws is at most the fuel consumed, and a throw that
//     charges nothing for its search fails;
//   - no run's instantiation or call does work that its fuel doesn't pay
//     for (smith.cpp's checksteps).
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

// D's hook state (M14): a generator seeded by the input, the views'
// scratch, and the frames of the latest FAULT or OUTOFFUEL event; M16's
// D run, and the frames of the event the hook suspended, if pending.
enum { DMAXEVENTS = 1000 };         // events with actions and views, and
                                    //   yields with views (dsettle)
struct DbgFuzz {
    u64   rng;
    i64   events;
    b32   faulted;
    Trace fault;
    Run  *run;
    b32   pending;
    Trace stop;
    i32   call;                     // for messages, -1: instantiate
    i64   suspends;
    i64   yields;                   // YIELDED stops viewed
};
static DbgFuzz dfz;
static char    dscratch[8<<20];

static u32 drand(DbgFuzz *d)
{
    d->rng = d->rng*0x9e3779b97f4a7c15u + 0x632be59bd9b4e019u;
    return (u32)(d->rng >> 32);
}

// Read the views of x's frames, checking that they hold together, and
// return frame 0's module (0 if none, or not a debug frame's). The
// operand stack, which re-validates its function, of frame 0 and of
// frame pick (-1: none). Event e, or outside the hook 0, x suspended,
// at a site if site (M16).
static swashm_Module *dviews(swashm_Exec *x, swashm_DebugEvent *e,
                             b32 site, Trace *t, i64 pick)
{
    static swashm_DebugFrame fr[MAXTRACE];
    static swashm_Val        vals[64];
    swashm_Size n = swashm_debugframes(x, fr, MAXTRACE);
    check(n>=0 && n==swashm_debugframes(x, 0, 0), "debug frame count");
    t->n = n;
    for (i64 i = 0; i<n && i<MAXTRACE; i++) {
        swashm_Frame *f = &fr[i].frame;
        check(!!f->func, "a debug frame without a function");
        check(!f->instance == (f->funcidx<0), "a debug host frame mismatch");
        check(f->offset>=-1 && f->offset<wasmlen, "a debug frame's offset");
        t->funcidx[i] = f->funcidx;
        t->offset[i]  = f->offset;
        swashm_Arena sc = {dscratch, dscratch + sizeof(dscratch)};
        swashm_Size  nl = swashm_debuglocals(x, (swashm_Size)i, vals,
                                             countof(vals));
        swashm_Size  ns = i && i!=pick ? fr[i].nlocals<0 ? -1 : 0 :
                          swashm_debugstack(x, (swashm_Size)i, vals,
                                            countof(vals), sc);
        if (fr[i].nlocals < 0) {
            check(nl==-1 && ns==-1, "views of a frame without them");
        } else {
            check(fr[i].debug && nl==fr[i].nlocals, "a debug frame's locals");
            check(ns>=0 || f->offset<0, "a debug frame's stack");
        }
    }
    swashm_Size np = swashm_debugpayload(x, vals, countof(vals));
    check((e && e->event==SWASHM_EV_THROW) == (np>=0),
          "a payload's presence");
    if (!n || !fr[0].debug) {
        check(!site, "a site event outside a debug frame");
        return 0;
    }
    swashm_Module *m = swashm_moduleof(fr[0].frame.instance);
    check(!site || swashm_debugsite(m, fr[0].frame.offset)==
                   fr[0].frame.offset, "a site event off its site");
    if (e) {
        i32 marks = swashm_debugmark(fr[0].frame.instance,
                                     fr[0].frame.offset, -1);
        check(!site || (marks>=0 && e->marks==marks),
              "a site event's marks aren't the site's");
    }
    return m;
}

static void  sametrace(Trace *, Trace *, i32 call);
static Trace traceof(Run *);
static void  samelive(Trace *, Trace *, b32 exact, i32 call);

static int dhook(void *ctx, swashm_DebugEvent *e)
{
    DbgFuzz     *d = (DbgFuzz *)ctx;
    swashm_Exec *x = e->exec;
    b32 site = e->event==SWASHM_EV_BREAK || e->event==SWASHM_EV_STEP ||
               e->event==SWASHM_EV_PAUSE;
    check(site || !e->marks, "marks at an event not at a site");
    check(!d->pending, "an event while a suspension is pending");
    b32 suspendable = site && x==d->run->x && !d->run->host.depth;
    check(e->suspendable == suspendable, "an event's suspendable is wrong");
    if (e->event==SWASHM_EV_FAULT || e->event==SWASHM_EV_OUTOFFUEL) {
        dviews(x, e, 0, &d->fault, -1);
        d->faulted = 1;
    }
    if (d->events++ >= DMAXEVENTS) {
        swashm_debugstep(x, SWASHM_STEP_NONE, 0);
        return SWASHM_DEBUG_CONTINUE;
    }
    Trace          t = {};
    u32            p = drand(d);
    swashm_Module *m = dviews(x, e, site, &t, p%4 ? -1 : (i64)((p>>2) % 64));
    u32            r = drand(d);
    if (m && r%4==0) {              // mark or clear a site
        swashm_DebugInfo  info = swashm_debuginfo(m);
        swashm_DebugFrame f0;
        swashm_debugframes(x, &f0, 1);
        swashm_Size at = swashm_debugsite(m, drand(d) % info.bytes.len);
        if (at >= 0) {
            i32 marks = (i32)(drand(d) % 4);
            check(swashm_debugmark(f0.frame.instance, at, marks) >= 0,
                  "a site's marks");
        }
    }
    r >>= 2;
    switch (r % 8) {
    case 0: case 1: case 2:
        swashm_debugstep(x, SWASHM_STEP_INTO, (i32)(r>>3 & 3) % 3);  break;
    case 3: swashm_debugstep(x, SWASHM_STEP_OVER, 0);               break;
    case 4: swashm_debugstep(x, SWASHM_STEP_OUT, 0);                break;
    case 5: swashm_debugpause(x);                                   break;
    default: break;                 // run to the next mark
    }
    if (drand(d)%4) {
        return SWASHM_DEBUG_CONTINUE;
    } else if (e->suspendable) {
        d->pending = 1;             // DEBUGSTOP next (dsettle)
        d->stop    = t;
    }
    return SWASHM_DEBUG_SUSPEND;    // elsewhere CONTINUE
}

// D stopped resumably (M16): the views from outside the hook, which
// must be the backtrace's frames, and at a DEBUGSTOP those of the event
// that suspended; then, at random, a step or a pause.
static void dstopped(Run *r, swashm_Result res)
{
    DbgFuzz *d    = &dfz;
    b32      site = res.status == SWASHM_DEBUGSTOP;
    Trace    t    = {};
    u32      p    = drand(d);
    i64      pick = p%4 ? -1 : (i64)(p>>2 & 63);
    swashm_Module *m = dviews(r->x, 0, site, &t, pick);
    Trace    b    = traceof(r);
    samelive(&t, &b, site || !r->host.nestedstop, d->call);
    if (site) {
        check(!!m, "a debug stop outside a debug frame");
        sametrace(&d->stop, &t, d->call);
    }
    u32 c    = drand(d);
    i32 want = (i32)(c>>3 & 3) % 3;
    i32 st   = SWASHM_OK;
    switch (c % 8) {
    case 0: st = swashm_debugstep(r->x, SWASHM_STEP_INTO, want);    break;
    case 1: st = swashm_debugstep(r->x, SWASHM_STEP_OVER, want);    break;
    case 2: st = swashm_debugstep(r->x, SWASHM_STEP_OUT, want);     break;
    case 3: st = swashm_debugstep(r->x, SWASHM_STEP_NONE, 0);       break;
    case 4: swashm_debugpause(r->x);                                break;
    default: break;
    }
    check(st == SWASHM_OK, "a step refused on a suspended exec");
}

// D's settle: resume YIELDED, as settle does, and DEBUGSTOP, each only
// as the hook asked, its views read first (dstopped).
static swashm_Result dsettle(Run *r, swashm_Result res)
{
    for (;;) {
        if (res.status == SWASHM_DEBUGSTOP) {
            check(res.resumable && dfz.pending,
                  "a debug stop the hook didn't ask for");
            dfz.pending = 0;
            dfz.suspends++;
            dstopped(r, res);
            res = swashm_resume(r->x);
            continue;
        }
        check(!dfz.pending, "a suspension that didn't stop");
        checktop(r->x, res);
        if (res.status!=SWASHM_YIELDED || !res.resumable) {
            return res;
        }
        if (drand(&dfz)%4==0 && dfz.yields++<DMAXEVENTS) {
            dstopped(r, res);       // capped: a stack's walks are long
        }
        res = swashm_resume(r->x);
    }
}

// D's exec, idle after a call: its views and steps over or out refused.
static void didle(Run *r)
{
    swashm_Val v[1];
    check(!swashm_debugframes(r->x, 0, 0), "an idle exec's frames");
    check(swashm_debuglocals(r->x, 0, v, 1) == -1, "an idle exec's locals");
    check(swashm_debugstep(r->x, SWASHM_STEP_OVER, 0) == SWASHM_BADCALL &&
          swashm_debugstep(r->x, SWASHM_STEP_OUT, 0) == SWASHM_BADCALL,
          "a step over or out on an idle exec");
}

// D's call or instantiation ended in status, its backtrace b: a failure
// or a fuel stop in Wasm came with its event, of the same frames. One
// without frames ran no Wasm: an instantiation's segments, or its
// allocations. A fuel stop with a host function innermost is that
// function's own (its swashm_charge), no charge of Wasm's: no event.
static void dfaulted(i32 status, Trace *b, i32 call)
{
    b32 fault = (status==SWASHM_TRAP || status==SWASHM_EXHAUSTED ||
                 status==SWASHM_OOM || status==SWASHM_OUTOFFUEL) && b->n;
    if (status==SWASHM_OUTOFFUEL && b->n && b->funcidx[0]<0) {
        fault = 0;
    }
    if (!fault) {
        return;
    }
    if (!dfz.faulted) {
        fprintf(stderr, "fuzz_run: D ended with status %d at call %d "
                "without an event\n", status, call);
        __builtin_trap();
    }
    sametrace(&dfz.fault, b, call);
}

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

// A suspended exec's views t against its backtrace b. A stop a host
// function passed on from a nested call it made (swashm_backtrace's
// rule) leaves that call's frames in b, above the host function: there
// the views, live, show only the frames from the host function out, the
// end of b. Elsewhere, and always with exact set (at a site, or when no
// nested call stopped), the two are the same.
static void samelive(Trace *t, Trace *b, b32 exact, i32 call)
{
    i64 k = b->n - t->n;
    if (exact || k<=0 || !t->n || t->funcidx[0]>=0) {
        sametrace(t, b, call);
        return;
    }
    if (b->n > MAXTRACE) {
        return;                     // b's outer frames weren't kept
    }
    Trace s = {};
    s.n = t->n;
    for (i64 i = 0; i < t->n; i++) {
        s.funcidx[i] = b->funcidx[k+i];
        s.offset[i]  = b->offset[k+i];
    }
    sametrace(t, &s, call);
}

static Outcome docall(Run *r, Exports *e, Args *a, i64 fuel, Delta *d)
{
    b32 dbg = r == dfz.run;
    arm(r, e, fuel, fuel/CALLFUEL*SIDEFUEL);
    i64 side    = r->host.sidefuel;
    i64 charged = r->host.charged;
    i64 throws  = r->host.throws;
    r->host.nestedstop = 0;
    swashm_Val    vals[MAXRESULTS] = {};
    swashm_Result res = startcall(r, e, a, vals);
    res = dbg ? dsettle(r, res) : settle(r, res);
    Outcome       o   = outcome(r, res, vals, e->sig[a->func].nresults);
    if (res.status != SWASHM_OK) {
        d->trace = traceof(r);
    }
    if (dbg && res.resumable && isstop(res.status)) {
        dstopped(r, res);           // OUTOFFUEL, INTERRUPTED
    }
    if (res.resumable) {
        swashm_abandon(r->x);
    }
    if (dbg) {
        didle(r);
    }
    d->side       = r->host.sidefuel - side;
    d->charged    = r->host.charged - charged;
    d->consumed   = fuel - o.fuel + d->side - d->charged;
    checksteps(r, fuel - o.fuel + d->side);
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
    swashm_Module *md = loadsmithf(&a, sm.wasm, sm.len, 0, 0,
                                   SWASHM_LOAD_DEBUG);
    static Run p, o, w, d;
    dfz = {};
    dfz.run  = &d;
    dfz.call = -1;
    dfz.rng = 0x2545f4914f6cdd1du;
    for (iz i = 0; i < len; i++) {
        dfz.rng = (dfz.rng ^ input[i]) * 1111111111111111111u;
    }

    RunConfig rc = {};
    rc.sameexec  = below(&st, 2);
    rc.yields    = below(&st, 2);
    rc.fuel      = CALLFUEL;
    rc.sidefuel  = SIDEFUEL;
    RunConfig rw = rc;
    rw.fuel      = TWINSCALE*CALLFUEL;
    rw.sidefuel  = TWINSCALE*SIDEFUEL;
    RunConfig rd = rc;
    rd.debughook = dhook;
    rd.debugctx  = &dfz;

    check(setup(&p, regionblock(0), mp, &rc) == SETUP_OK, "setup failed for P");
    check(setup(&o, regionblock(1), mo, &rc) == SETUP_OK, "setup failed for O");
    check(setup(&w, regionblock(2), mw, &rw) == SETUP_OK, "setup failed for W");
    check(setup(&d, regionblock(3), md, &rd) == SETUP_OK, "setup failed for D");

    Exports e = exportsof(mo);
    Exports ew = exportsof(mw);
    check(e.n==ew.n && ew.count>=0, "the twin's exports differ");

    Outcome op = initoutcome(&p);
    Outcome oo = initoutcome(&o);
    Outcome ow = initoutcome(&w);
    compare("plain and optimized instantiations", &op, &oo, -1);
    d.init = dsettle(&d, d.init);
    Outcome od = outcome(&d, d.init, 0, 0);
    Trace   td = d.init.status ? traceof(&d) : Trace{};
    if (d.init.resumable) {
        if (isstop(d.init.status)) {
            dstopped(&d, d.init);
        }
        swashm_abandon(d.x);
    }
    didle(&d);
    ready(&d);
    compare("plain and debug instantiations", &op, &od, -1);
    dfaulted(od.status, &td, -1);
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
        check(statehash(&p) == statehash(&d), "plain and debug states differ");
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
        Delta dd = {};
        dfz.faulted = 0;
        dfz.call    = call;
        Outcome rd2 = docall(&d, &e, &args, CALLFUEL, &dd);
        compare("plain and debug calls", &rp, &rd2, call);
        sametrace(&dp.trace, &dd.trace, call);
        check(dp.side==dd.side && dp.charged==dd.charged &&
              dp.nestedstop==dd.nestedstop && dp.throws==dd.throws,
              "plain and debug host effects differ");
        dfaulted(rd2.status, &dd.trace, call);
        swashm_Size ne = swashm_exportcount(mo);
        for (swashm_Size i = 0; i < ne; i++) {
            check(globalkey(&p, i) == globalkey(&o, i),
                  "plain and optimized globals differ");
            check(globalkey(&p, i) == globalkey(&d, i),
                  "plain and debug globals differ");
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
    check(statehash(&p) == statehash(&d), "plain and debug states differ");
    if (tracking) {
        check(statehash(&o) == statehash(&w), "module and twin states differ");
    }
    return 0;
}
