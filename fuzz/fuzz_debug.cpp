// fuzz_debug.cpp: debug stops against a recorded trace (M14, §9.5)
//
// Input: smith's bytes (fuzz/smith.cpp), then the harness's: the export
// calls, and a seed for the hook's choices. The module loads with
// SWASHM_LOAD_DEBUG, and runs twice, each in its own store, with the
// same calls, reentry on the main exec and no yields, each call and the
// instantiation under DFUEL, never refilled:
//   T  the trace: paused before anything runs, and at every event paused
//      again and stepping into, so every site the exec reaches stops;
//      it records each event, at a site or not, with its depth (Wasm
//      frames, a frame record each), function and offset, and where each
//      call starts;
//   R  the replay: before each call the harness may step into, wanting
//      random marks, and pause; at each event the hook may mark or clear
//      a site T reached (BREAK, STMT), pause, and step into, over or out
//      (over and out at sites only, where the stopped frame is plain),
//      wanting random marks, or cancel the step; inside the instance's
//      calls only, since the peer's instantiation is outside the trace's
//      calls.
// Either run's hook may suspend (M16) at a suspendable event, chosen by
// a generator of its own, so that the choices above are the same as if
// it hadn't: it returns SUSPEND, and the driver (rsettle), seeing the
// call stop with DEBUGSTOP, makes the event's moves (T's pause and step
// into, R's marks, pause and step, over and out included) from outside
// the hook, on the suspended exec, and resumes. At other events, and at
// random, the hook returns SUSPEND too, which acts as CONTINUE.
// Oracles, each a trap after a message on stderr:
//   - R's events are those T predicts, in order: from the last one, the
//     next of T's events that isn't at a site (FAULT, THROW, OUTOFFUEL:
//     these always reach the hook), or is at a site marked BREAK, or with
//     a pause pending, or that the step admits: its marks hold all those
//     wanted, at any depth for into, no deeper than the stopped frame
//     for over, shallower for out; with the same kind (BREAK, else STEP,
//     else PAUSE), status, trap, depth, function and offset; a stop at a
//     site clears the step and the pause, and a call's end (complete, or
//     abandoned) the step;
//   - R misses none of them, before each call and at the end;
//   - an event is suspendable exactly at a site with no host frame below
//     (the store's only call); a site event's marks are the model's
//     (none in T), any other event's 0; swashm_debugmark's read (-1)
//     gives the model's marks before and after each change;
//   - a call stops with DEBUGSTOP exactly when the hook suspended, the
//     views from outside then showing the event's depth, function and
//     offset;
//   - R's outcomes are T's, and T's are those of the debug hook's
//     absence, which fuzz_run's D checks against a plain load.
// Seeds: any bytes. Owner: M14 debug.
//
// This is free and unencumbered software released into the public domain.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../swashm.h"
#include "../swashm_test.h"
#include "smith.cpp"

enum {
    DFUEL     = 1<<12,              // per call, and the instantiation
    DMAXCALLS = 8,
    TMAX      = 1<<16,              // trace events; longer traces skip R
    MAXMARKS  = 32,
    DFRAMES   = 4096,
    START     = 255,                // a trace entry: a call starts
};

struct TEvent {
    u8  kind;                       // 0 at a site, SWASHM_EV_*, or START
    u8  status;                     // FAULT
    u8  trap;
    u8  caught;                     // THROW
    i32 depth;                      // Wasm frames
    i32 funcidx;                    // the innermost frame's
    i64 offset;
};

struct Mark {
    i64 offset;
    i32 marks;
};

enum { BOUND_NONE = -1, BOUND_ANY = 1<<30 };

struct Dbg {
    swashm_Exec *x;                 // the exec of the first event: main
    b32          tracing;           // T, else R
    TEvent      *trace;
    i32          len;               // T's, or R's position in T's
    i32          tlen;              // T's, for R
    b32          overflow;
    u64          rng;
    // R's model of the exec's state
    i32          bound;             // deepest depth a step admits
    i32          want;
    b32          pause;
    Mark         marks[MAXMARKS];
    i32          nmarks;
    i64          sites[TMAX];       // T's site offsets, for marks
    i32          nsites;
    i64          events;
    // M16: suspension, by its own generator, and the suspended event
    u64          srng;
    b32          pending;
    TEvent       stop;
    swashm_Instance *indebug;
    i64          suspends;
};

static TEvent tbuf[TMAX];
static Dbg    dbg;

static u32 next(u64 *rng)
{
    *rng = *rng*0x9e3779b97f4a7c15u + 0x632be59bd9b4e019u;
    return (u32)(*rng >> 32);
}

static u32 drand(Dbg *d)
{
    return next(&d->rng);
}

static i32 markof(Dbg *d, i64 offset)
{
    for (i32 i = 0; i < d->nmarks; i++) {
        if (d->marks[i].offset == offset) {
            return d->marks[i].marks;
        }
    }
    return 0;
}

// Whether the model has room for the site's marks.
static b32 canmark(Dbg *d, i64 offset)
{
    for (i32 i = 0; i < d->nmarks; i++) {
        if (d->marks[i].offset == offset) {
            return 1;
        }
    }
    return d->nmarks < MAXMARKS;
}

static void setmark(Dbg *d, i64 offset, i32 marks)
{
    for (i32 i = 0; i < d->nmarks; i++) {
        if (d->marks[i].offset == offset) {
            d->marks[i].marks = marks;
            return;
        }
    }
    check(d->nmarks < MAXMARKS, "too many marks");
    d->marks[d->nmarks++] = Mark{offset, marks};
}

// x's stack as the trace records an event's (depth, function, offset),
// the stopped frame's instance and a debug one's (0 outside the
// instance's calls), and whether a host frame is on it, which a site
// event can be below only in a nested call.
static swashm_DebugFrame dframes[DFRAMES];
static TEvent stackof(swashm_Exec *x, b32 site, swashm_Instance **inst,
                      swashm_Instance **indebug, b32 *hosted)
{
    swashm_DebugFrame *f = dframes;
    TEvent t = {};
    swashm_Size n = swashm_debugframes(x, f, DFRAMES);
    check(n>=1 && n<=DFRAMES, "an event's frames");    // T overflows first
    *hosted = 0;
    for (swashm_Size i = 0; i < n; i++) {
        t.depth += !!f[i].frame.instance;
        *hosted |= !f[i].frame.instance;
        if (f[i].debug && !*indebug) {
            *indebug = f[i].frame.instance;
        }
    }
    t.funcidx = f[0].frame.funcidx;
    t.offset  = f[0].frame.offset;
    *inst     = f[0].frame.instance;
    check(!site || f[0].debug, "a site outside a debug frame");
    return t;
}

// The event as the trace records it, and as stackof.
static TEvent eventof(swashm_DebugEvent *e, swashm_Instance **inst,
                      swashm_Instance **indebug, b32 *hosted)
{
    b32    site = e->event==SWASHM_EV_BREAK || e->event==SWASHM_EV_STEP ||
                  e->event==SWASHM_EV_PAUSE;
    TEvent t    = stackof(e->exec, site, inst, indebug, hosted);
    t.kind   = site ? 0 : (u8)e->event;
    t.status = (u8)e->status;
    t.trap   = (u8)e->trap;
    t.caught = (u8)e->caught;
    return t;
}

static void sayevent(char const *what, TEvent *t)
{
    fprintf(stderr, "  %s: kind %d, status %d, trap %d, caught %d, depth %d,"
            " f%d@%lld\n", what, t->kind, t->status, t->trap, t->caught,
            t->depth, t->funcidx, (long long)t->offset);
}

static void fail(char const *msg, TEvent *want, TEvent *got)
{
    fprintf(stderr, "fuzz_debug: %s, at R's event %lld\n", msg,
            (long long)dbg.events);
    if (want) sayevent("expected", want);
    if (got)  sayevent("got     ", got);
    __builtin_trap();
}

// Whether R stops at T's entry t, and with which site event.
static i32 predict(Dbg *d, TEvent *t)
{
    if (t->kind == START) {
        return 0;
    } else if (t->kind) {
        return t->kind;             // always the hook's
    }
    i32 marks = markof(d, t->offset);
    if (marks & SWASHM_MARK_BREAK) {
        return SWASHM_EV_BREAK;
    } else if (t->depth<=d->bound && (marks & d->want)==d->want) {
        return SWASHM_EV_STEP;
    }
    return d->pause ? SWASHM_EV_PAUSE : 0;
}

// Advance R past T's entries that don't stop, up to the next call's
// start (or the end), which must come before any that does.
static void skipto(Dbg *d, b32 start)
{
    for (;; d->len++) {
        if (d->len >= d->tlen) {
            check(!start, "R calls past T's trace");
            return;
        }
        TEvent *t = &d->trace[d->len];
        if (t->kind == START) {
            check(start, "a call starts in R's model but not in T");
            d->len++;
            d->bound = BOUND_NONE;  // the last call's step ended with it
            d->want  = 0;
            return;
        } else if (predict(d, t)) {
            fail("R missed an event", t, 0);
        }
    }
}

static void steprandom(Dbg *d, swashm_Exec *x, i32 depth, b32 site)
{
    u32 r    = drand(d);
    i32 want = (i32)(r>>8 & 3) % 3; // 0, BREAK or STMT
    switch (r % (site ? 8 : 4)) {
    case 0: case 4:
        swashm_debugstep(x, SWASHM_STEP_INTO, want);
        d->bound = BOUND_ANY;
        d->want  = want;
        break;
    case 1:
        swashm_debugstep(x, SWASHM_STEP_NONE, want);
        d->bound = BOUND_NONE;
        d->want  = 0;
        break;
    case 5:
        check(swashm_debugstep(x, SWASHM_STEP_OVER, want) == SWASHM_OK,
              "a step over at a site");
        d->bound = depth;
        d->want  = want;
        break;
    case 6:
        check(swashm_debugstep(x, SWASHM_STEP_OUT, want) == SWASHM_OK,
              "a step out at a site");
        d->bound = depth - 1;
        d->want  = want;
        break;
    default:
        break;                      // leave it
    }
}

// R's moves at an event (or, suspended, after it, M16), inside the
// instance indebug's calls: marks, a pause, a step, at random. The
// stopped frame at depth, at a site if site.
static void moves(Dbg *d, swashm_Exec *x, swashm_Instance *indebug,
                  i32 depth, b32 site)
{
    u32 r = drand(d);
    if (r%4==0 && d->nsites) {      // mark or clear a site T reached
        i64 at    = d->sites[drand(d) % (u32)d->nsites];
        i32 marks = canmark(d, at) ? (i32)(drand(d) % 4) : -1;  // or read
        i32 old   = swashm_debugmark(indebug, at, marks);
        if (old != markof(d, at)) {
            fprintf(stderr, "fuzz_debug: site %lld's marks %d, not %d\n",
                    (long long)at, old, markof(d, at));
            __builtin_trap();
        }
        if (marks >= 0) {
            setmark(d, at, marks);
            check(swashm_debugmark(indebug, at, -1) == marks,
                  "a site's marks read back");
        }
    }
    if ((r>>2)%8 == 0) {
        swashm_debugpause(x);
        d->pause = 1;
    }
    steprandom(d, x, depth, site);
}

// T's moves: every site the exec reaches stops.
static void tracemoves(swashm_Exec *x)
{
    swashm_debugpause(x);
    swashm_debugstep(x, SWASHM_STEP_INTO, 0);
}

// The hook's return (M16): mostly CONTINUE; at random SUSPEND, a stop
// (pending) where the event is suspendable, else the same as CONTINUE.
static int suspend(Dbg *d, swashm_DebugEvent *e, TEvent *t,
                   swashm_Instance *indebug)
{
    u32 r = next(&d->srng);
    if (r%4) {
        return SWASHM_DEBUG_CONTINUE;
    } else if (e->suspendable) {
        d->pending = 1;
        d->stop    = *t;
        d->indebug = indebug;
    }
    return SWASHM_DEBUG_SUSPEND;
}

static int dhook(void *ctx, swashm_DebugEvent *e)
{
    Dbg *d = (Dbg *)ctx;
    d->x = d->x ? d->x : e->exec;
    check(e->exec == d->x, "an event on the side exec");    // sameexec
    check(!d->pending, "an event while a suspension is pending");
    if (d->tracing && swashm_debugframes(e->exec, 0, 0)>DFRAMES) {
        d->overflow = 1;
    }
    if (d->overflow) {
        return SWASHM_DEBUG_CONTINUE;
    }
    swashm_Instance *inst    = 0;
    swashm_Instance *indebug = 0;
    b32              hosted  = 0;
    TEvent           t       = eventof(e, &inst, &indebug, &hosted);
    b32              site    = !t.kind;
    check(e->suspendable == (site && !hosted),
          "an event suspendable outside the store's only call, or not in it");
    check(e->marks == (site && !d->tracing ? markof(d, t.offset) : 0),
          "an event's marks aren't the model's");

    if (d->tracing) {
        if (d->len < TMAX) {
            d->trace[d->len++] = t;
        } else {
            d->overflow = 1;
        }
        i32 r = suspend(d, e, &t, indebug);
        if (!d->pending) {
            tracemoves(e->exec);
        }
        return r;
    }

    // R: the next event T predicts
    d->events++;
    i32 kind = 0;
    for (;; d->len++) {
        if (d->len >= d->tlen) {
            fail("R's event past T's trace", 0, &t);
        }
        TEvent *p = &d->trace[d->len];
        check(p->kind != START, "R's event past its call's end in T");
        if ((kind = predict(d, p))) {
            break;
        }
    }
    TEvent *p = &d->trace[d->len++];
    i32 got = t.kind ? t.kind : e->event;
    if (got!=kind || t.kind!=p->kind || t.status!=p->status ||
        t.trap!=p->trap || t.caught!=p->caught || t.depth!=p->depth ||
        t.funcidx!=p->funcidx || t.offset!=p->offset) {
        fprintf(stderr, "fuzz_debug: predicted event %d, got %d\n", kind, got);
        fail("R's event differs from T's prediction", p, &t);
    }
    if (site) {                     // the stop clears the step and pause
        d->bound = BOUND_NONE;
        d->want  = 0;
        d->pause = 0;
    }

    // Moves, inside the instance's calls only, after the event if it
    // suspends (rsettle)
    i32 r = suspend(d, e, &t, indebug);
    if (indebug && !d->pending) {
        moves(d, e->exec, indebug, t.depth, site);
    }
    return r;
}

// Settle: resume YIELDED, as settle does, and DEBUGSTOP (M16), only as
// the hook asked, after checking the views from outside the hook and
// making the event's moves.
static swashm_Result rsettle(Run *r, swashm_Result res)
{
    Dbg *d = &dbg;
    for (;;) {
        if (res.status == SWASHM_DEBUGSTOP) {
            check(res.resumable && d->pending,
                  "a debug stop the hook didn't ask for");
            d->pending = 0;
            d->suspends++;
            swashm_Instance *inst    = 0;
            swashm_Instance *indebug = 0;
            b32              hosted  = 0;
            TEvent t = stackof(r->x, 1, &inst, &indebug, &hosted);
            TEvent *p = &d->stop;
            if (t.depth!=p->depth || t.funcidx!=p->funcidx ||
                t.offset!=p->offset || indebug!=d->indebug || hosted) {
                fail("a debug stop's views differ from its event's", p, &t);
            }
            if (d->tracing) {
                tracemoves(r->x);
            } else if (indebug) {
                moves(d, r->x, indebug, t.depth, 1);
            }
            res = swashm_resume(r->x);
            continue;
        }
        check(!d->pending, "a suspension that didn't stop");
        checktop(r->x, res);
        if (res.status!=SWASHM_YIELDED || !res.resumable) {
            return res;
        }
        res = swashm_resume(r->x);
    }
}

static Outcome initoutcome(Run *r)
{
    r->init = rsettle(r, r->init);
    Outcome o = outcome(r, r->init, 0, 0);
    if (r->init.resumable) {
        swashm_abandon(r->x);
    }
    ready(r);
    return o;
}

static Outcome docall(Run *r, Exports *e, Args *a)
{
    arm(r, e, DFUEL, DFUEL);
    swashm_Val    vals[MAXRESULTS] = {};
    swashm_Result res = rsettle(r, startcall(r, e, a, vals));
    Outcome       o   = outcome(r, res, vals, e->sig[a->func].nresults);
    if (res.resumable) {
        swashm_abandon(r->x);
    }
    return o;
}

static void compare(Outcome *a, Outcome *b, i32 call)
{
    if (!sameoutcome(a, b) || a->fuel!=b->fuel) {
        fprintf(stderr, "fuzz_debug: T and R differ at call %d\n", call);
        sayoutcome("T", a);
        sayoutcome("R", b);
        __builtin_trap();
    }
}

extern "C" int LLVMFuzzerTestOneInput(u8 const *data, uz size)
{
    fuzzname = "fuzz_debug";
    if (size > 1<<16) {
        return 0;
    }
    Arena a     = inputarena();
    iz    len   = (iz)size;
    u8   *input = alloc<u8>(&a, len + 1);
    if (len) memcpy(input, data, size);

    SmithConfig cfg = {};
    cfg.features = SMITH_M6 | SMITH_M7 | SMITH_M8 | SMITH_M9 | SMITH_M10;
    Smith          sm = smith(&a, input, len, cfg);
    Stream         st = newstream(input, len, sm.used);
    swashm_Module *m  = loadsmithf(&a, sm.wasm, sm.len, 0, 0,
                                   SWASHM_LOAD_DEBUG);
    Exports        e  = exportsof(m);
    i32 ncalls = 1 + below(&st, DMAXCALLS);
    Args args[DMAXCALLS] = {};
    for (i32 i = 0; i < ncalls; i++) {
        args[i] = genargs(&st, &e);
    }
    u32 seed  = (u32)below(&st, 1<<30);
    u32 arms  = (u32)below(&st, 1<<30);     // R's before each call

    RunConfig rc = {};
    rc.sameexec  = 1;
    rc.fuel      = DFUEL;
    rc.sidefuel  = DFUEL;
    rc.debughook = dhook;
    rc.debugctx  = &dbg;

    // T
    static Run t, r;
    dbg = {};
    dbg.tracing   = 1;
    dbg.trace     = tbuf;
    dbg.srng      = 0x9e3779b97f4a7c15u ^ seed;
    rc.debugpause = 1;
    if (setup(&t, regionblock(0), m, &rc) != SETUP_OK) {
        return 0;
    }
    check(!dbg.x || dbg.x==t.x, "T's events on another exec");
    Outcome tinit = initoutcome(&t);
    b32     live  = swashm_instancestate(t.inst)==SWASHM_READY && e.n;
    Outcome tout[DMAXCALLS] = {};
    for (i32 i = 0; live && i<ncalls && !dbg.overflow; i++) {
        if (dbg.len == TMAX) {
            dbg.overflow = 1;
            break;
        }
        tbuf[dbg.len++] = TEvent{START, 0, 0, 0, 0, 0, 0};
        dbg.x = t.x;
        tout[i] = docall(&t, &e, &args[i]);
    }
    if (dbg.overflow) {
        return 0;
    }
    i32 tlen = dbg.len;

    // R
    Dbg *d = &dbg;
    d->tracing = 0;
    d->len     = 0;
    d->tlen    = tlen;
    d->rng     = 0x2545f4914f6cdd1du ^ seed;
    d->srng    = 0x6a09e667f3bcc909u ^ seed;
    d->pending = 0;
    d->bound   = BOUND_NONE;
    d->pause   = arms & 1;
    d->nsites  = 0;
    for (i32 i = 0; i < tlen; i++) {
        if (!tbuf[i].kind) {
            d->sites[d->nsites++] = tbuf[i].offset;
        }
    }
    rc.debugpause = d->pause;
    d->x = 0;
    check(setup(&r, regionblock(1), m, &rc) == SETUP_OK, "R's setup failed");
    check(!d->x || d->x==r.x, "R's events on another exec");
    d->x = r.x;
    Outcome rinit = initoutcome(&r);
    compare(&tinit, &rinit, -1);
    for (i32 i = 0; live && i<ncalls; i++) {
        skipto(d, 1);
        arms = arms*0x2c1b3c6du + 0x297a2d39u;
        if (arms>>28 & 1) {
            i32 want = (i32)(arms>>24 & 3) % 3;
            swashm_debugstep(r.x, SWASHM_STEP_INTO, want);
            d->bound = BOUND_ANY;
            d->want  = want;
        }
        if (arms>>29 & 1) {
            swashm_debugpause(r.x);
            d->pause = 1;
        }
        Outcome o = docall(&r, &e, &args[i]);
        compare(&tout[i], &o, i);
    }
    skipto(d, 0);
    return 0;
}
