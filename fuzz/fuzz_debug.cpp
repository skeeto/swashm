// fuzz_debug.cpp: debug stops against a recorded trace (M14, §9.5)
//
// Input: smith's bytes (fuzz/smith.cpp), then the harness's: the export
// calls, and a seed for the hook's choices. The lead byte's bit 7 gives a
// module with GC (smith_gc.cpp), which loads with SWASHM_F_GC; without
// it an input makes the module it made before GC came to this target.
// The module loads with SWASHM_LOAD_DEBUG, and runs twice, each in its
// own store, with the same calls, reentry on the main exec and no
// yields, each call and the instantiation under DFUEL, never refilled:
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
// While R is suspended it also collects, by a third generator, when the
// module has GC or exceptions (collectstopped): the exceptions, the young
// objects or all, forced, so for no fuel; T never does.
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
//     absence, which fuzz_run's D checks against a plain load;
//   - the views show in R what they showed in T: at some of T's events T
//     digests the locals of the first frames, the operand stacks of two
//     and a throw's payload, in the hook, and R does the same where it
//     stops at one. A reference counts for what it leads to, read with
//     the readers of GC objects and exceptions (digestval), which must
//     agree among themselves, so that where an object lies makes no
//     difference;
//   - a collection while R is suspended changes nothing that the views
//     show, and each reference in them is then the word that a root of
//     the same object holds.
// A collection that a run makes itself charges fuel, and R's forced ones
// change when that happens. So if either run has made one, their fuel may
// differ, and once either has run out of it, everything may; any other
// difference is a fault all the same (verdict). YOUNG keeps those rare:
// mostly the first allocation, after constant expressions made objects.
// Seeds: any bytes; fuzz/corpus/fuzz_debug's include GC modules. Owner:
// M14 debug; GC, the review of 2026-12-23.
//
// This is free and unencumbered software released into the public domain.
#include <stdarg.h>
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
    MAXVIEWS  = 48,                 // events whose views T digests
    VFRAMES   = 3,                  // frames whose locals they cover, the
    VSTACKS   = 2,                  //   first of them with their stacks
    VVALUES   = 48,                 // values of each view
    VDEPTH    = 3,                  // references followed from a value
    VFIELDS   = 8,                  // fields or elements of each object
    YOUNG     = 8<<20,              // swashm_Config.gcyoung
};

struct TEvent {
    u8  kind;                       // 0 at a site, SWASHM_EV_*, or START
    u8  status;                     // FAULT
    u8  trap;
    u8  caught;                     // THROW
    i32 depth;                      // Wasm frames
    i32 funcidx;                    // the innermost frame's
    i64 offset;
    u64 views;                      // T's digest of them, or 0
};

struct Mark {
    i64 offset;
    i32 marks;
};

enum { BOUND_NONE = -1, BOUND_ANY = 1<<30 };

struct Dbg {
    Run         *run;               // T's or R's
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
    i32          nviews;            // T's digests
    // R's collections while suspended, by a generator of their own
    b32          collects;
    u64          crng;
    i64          forced;            // of the GC heap
    i64          forcedexn;         // of the exceptions
    // How R differs from T, for the verdict
    b32          failed;            // in an event or an outcome: R's hook
                                    //   then lets it run
    b32          fuel;              // in a call's fuel
    b32          starved;           // T or R has run out of fuel, T before
                                    //   where R is
    i32          ended;             // the status of T's call, now R's. That
                                    //   and R's own tell of a host function's
                                    //   swashm_charge, which has no event
    char         how[1024];
    i32          howlen;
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

// Add to what the verdict prints.
[[gnu::format(printf, 1, 2)]]
static void sayhow(char const *fmt, ...)
{
    Dbg    *d    = &dbg;
    i32     room = countof(d->how) - d->howlen;
    va_list ap;
    va_start(ap, fmt);
    i32 n = vsnprintf(d->how+d->howlen, (uz)room, fmt, ap);
    va_end(ap);
    d->howlen += n<room ? n : room-1;
}

static void sayevent(char const *what, TEvent *t)
{
    sayhow("  %s: kind %d, status %d, trap %d, caught %d, depth %d,"
           " f%d@%lld, views %llx\n", what, t->kind, t->status, t->trap,
           t->caught, t->depth, t->funcidx, (long long)t->offset, t->views);
}

static void fail(char const *msg, TEvent *want, TEvent *got)
{
    dbg.failed = 1;
    sayhow("fuzz_debug: %s, at R's event %lld\n", msg, (long long)dbg.events);
    if (want) sayevent("expected", want);
    if (got)  sayevent("got     ", got);
}


// The views

static u64 digestval(swashm_Store *, swashm_Instance *, swashm_Val, i32);

// Element i of a numeric array's view, as valbits gives its value
static u64 viewbits(swashm_ArrayView a, swashm_Size i)
{
    u8         *p = (u8 *)a.data + i*a.size;
    u8          b1; unsigned short b2; u32 b4; u64 b8;
    swashm_V128 b16;
    switch (a.size) {
    case 1:  memcpy(&b1, p, 1);   return b1;
    case 2:  memcpy(&b2, p, 2);   return b2;
    case 4:  memcpy(&b4, p, 4);   return b4;
    case 8:  memcpy(&b8, p, 8);   return b8;
    default: memcpy(&b16, p, 16); return v128key(b16);
    }
}

// What an extern or any word leads to: null, an i31 or a host's reference
// as itself, an object by its type and its first fields or elements, to
// depth. The store may be locked (in the hook) or not.
static u64 digestref(swashm_Store *s, swashm_Instance *inst, u64 w, i32 depth)
{
    swashm_GcInfo o = swashm_gcinfo(s, w);
    check(o.kind>=0 && o.kind==swashm_gckind(s, w),
          "a view's reference names nothing");
    u64 h = mix64(0x100, (u64)o.kind);
    if (o.kind!=SWASHM_GC_STRUCT && o.kind!=SWASHM_GC_ARRAY) {
        return (w & 3) ? mix64(h, w) : h;       // no word of a box
    }
    swashm_Module *m = swashm_moduleof(inst);
    swashm_Size    t = swashm_moduletypeof(inst, o.type);
    check(t>=0 && swashm_instancetype(inst, t, 0)==o.type,
          "an object's type isn't its module's");
    h = mix64(mix64(h, (u64)t), (u64)o.len);
    swashm_ArrayView a = swashm_arrayview(s, w);
    check(!a.data || (o.kind==SWASHM_GC_ARRAY && a.len==o.len),
          "an object's array view");
    for (swashm_Size i = 0; depth && i<o.len && i<VFIELDS; i++) {
        swashm_Size  k = o.kind==SWASHM_GC_ARRAY ? 0 : i;
        swashm_Field f = swashm_typefield(s, o.type, k);
        swashm_Field g = swashm_modulefield(m, t, k);
        swashm_Val   v = swashm_gcget(s, w, i);
        check(f.type && v.type && f.mut==g.mut &&
              (f.type==g.type || (f.type & g.type & SWASHM_CONCRETE)),
              "an object's field");
        check(!a.data || (a.size==elemsize(f.type) && (!a.mut || f.mut) &&
                          viewbits(a, i)==valbits(v)),
              "an array's view differs from its elements");
        h = mix64(h, digestval(s, inst, v, depth-1));
    }
    return h;
}

// What a value holds, in words that T and R share
static u64 digestval(swashm_Store *s, swashm_Instance *inst, swashm_Val v,
                     i32 depth)
{
    u32 c    = (u32)(v.type & 0xff);
    b32 func = c==SWASHM_FUNCREF || c==SWASHM_NULLFUNCREF;
    b32 num  = c>=SWASHM_V128 && c<=SWASHM_I32;
    if (v.type & SWASHM_CONCRETE) {
        swashm_Size t = swashm_moduletypeof(inst, v.type);
        check(t >= 0, "a view's type isn't its module's");
        func = swashm_moduletype(swashm_moduleof(inst), t).kind ==
               SWASHM_DEF_FUNC;
        num  = 0;
    }
    if (func) {
        swashm_Frame f = swashm_funcinfo(v.as.func);
        return !v.as.func ? 0 : mix64((u64)f.funcidx, f.instance==inst);
    } else if (num) {
        return mix64(c, valbits(v));
    } else if (c!=SWASHM_EXNREF && c!=SWASHM_NULLEXNREF) {
        return digestref(s, inst, v.as.ref, depth);
    } else if (!v.as.ref) {
        return 1;
    }
    swashm_Val args[MAXPARAMS] = {};
    i32        n = swashm_exnargs(s, v.as.ref, args, MAXPARAMS);
    check(n>=0 && swashm_exntag(s, v.as.ref), "a view's exnref is stale");
    u64 h = mix64(0x69, (u64)n);
    for (i32 i = 0; depth && i<n && i<MAXPARAMS; i++) {
        h = mix64(h, digestval(s, inst, args[i], depth-1));
    }
    return h;
}

// The values that the views of an exec show, in its hook or suspended:
// locals and operand stacks of its first frames, and in the hook a
// throw's payload, each with its instance
struct Views {
    swashm_Val       v[(VFRAMES+VSTACKS+1)*VVALUES];
    swashm_Instance *inst[(VFRAMES+VSTACKS+1)*VVALUES];
    i32              n;
};

// Up to VVALUES of the n values just read at the end of w are inst's.
static void addviews(Views *w, swashm_Size n, swashm_Instance *inst)
{
    n = n<(swashm_Size)VVALUES ? n : (swashm_Size)VVALUES;
    for (; n > 0; n--) {
        w->inst[w->n++] = inst;
    }
}

static void readviews(Views *w, swashm_Exec *x)
{
    static char       scratch[8<<20];
    swashm_DebugFrame f[VFRAMES];
    swashm_Size       nf   = swashm_debugframes(x, f, VFRAMES);
    swashm_Instance  *inst = 0;     // the innermost Wasm frame's
    w->n = 0;
    for (i32 i = 0; i<VFRAMES && i<nf; i++) {
        inst = inst ? inst : f[i].frame.instance;
        if (f[i].nlocals < 0) {
            continue;
        }
        swashm_Size n = swashm_debuglocals(x, i, w->v+w->n, VVALUES);
        check(n == f[i].nlocals, "a view's locals");
        addviews(w, n, f[i].frame.instance);
        if (i < VSTACKS) {          // -1: too large a body for scratch
            swashm_Arena a = {scratch, scratch+sizeof(scratch)};
            n = swashm_debugstack(x, i, w->v+w->n, VVALUES, a);
            addviews(w, n, f[i].frame.instance);
        }
    }
    if (inst) {
        addviews(w, swashm_debugpayload(x, w->v+w->n, VVALUES), inst);
    }
}

static u64 digestviews(swashm_Store *s, Views *w)
{
    u64 h = 0x100;
    for (i32 i = 0; i < w->n; i++) {
        h = mix64(h, digestval(s, w->inst[i], w->v[i], VDEPTH));
    }
    return h | 1;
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
            return;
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
        u32         i     = drand(d) % (u32)d->nsites;
        swashm_Size at    = (swashm_Size)d->sites[i];
        i32         marks = canmark(d, at) ? (i32)(drand(d) % 4) : -1;
        i32         old   = swashm_debugmark(indebug, at, marks);   // -1: read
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
    if (d->overflow || d->failed) {
        return SWASHM_DEBUG_CONTINUE;
    }
    static Views     views;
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
        // The first few events' views, then one in 16's
        if (d->nviews<MAXVIEWS && (d->len<8 || !(mix64(7, (u64)d->len)&15))) {
            readviews(&views, e->exec);
            t.views = digestviews(d->run->store, &views);
            d->nviews++;
        }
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
    d->starved |= e->event == SWASHM_EV_OUTOFFUEL;
    i32 kind = 0;
    for (;; d->len++) {
        if (d->len>=d->tlen || d->trace[d->len].kind==START) {
            d->starved |= d->ended == SWASHM_OUTOFFUEL;
            fail("R's event past its call's end in T", 0, &t);
            return SWASHM_DEBUG_CONTINUE;
        } else if ((kind = predict(d, &d->trace[d->len]))) {
            break;
        }
    }
    TEvent *p   = &d->trace[d->len++];
    i32     got = t.kind ? t.kind : e->event;
    d->starved |= p->kind == SWASHM_EV_OUTOFFUEL;
    if (p->views) {
        readviews(&views, e->exec);
        t.views = digestviews(d->run->store, &views);
    }
    if (got!=kind || t.kind!=p->kind || t.status!=p->status ||
        t.trap!=p->trap || t.caught!=p->caught || t.depth!=p->depth ||
        t.funcidx!=p->funcidx || t.offset!=p->offset || t.views!=p->views) {
        sayhow("fuzz_debug: predicted event %d, got %d\n", kind, got);
        fail("R's event differs from T's prediction", p, &t);
        return SWASHM_DEBUG_CONTINUE;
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

// Is v an extern or any word of the instance's store that a root can hold?
static b32 rootable(swashm_Store *s, swashm_Instance *inst, swashm_Val v)
{
    u32 c = (u32)(v.type & 0xff);
    if (v.type & SWASHM_CONCRETE) {
        swashm_Size t = swashm_moduletypeof(inst, v.type);
        return swashm_moduletype(swashm_moduleof(inst), t).kind !=
               SWASHM_DEF_FUNC && swashm_gckind(s, v.as.ref)>=0;
    }
    return (isgcval(v.type) || c==SWASHM_EXTERNREF) &&
           swashm_gckind(s, v.as.ref)>=0;
}

// R is suspended: half the time collect, and check that the views follow
// (see the header).
static void collectstopped(Dbg *d, swashm_Exec *x)
{
    static Views before, after;
    static i32   roots[countof(before.v)];
    swashm_Store *s   = d->run->store;
    u32           how = next(&d->crng);
    if (!d->collects || how%2) {
        return;
    }
    readviews(&before, x);
    u64 want = digestviews(s, &before);
    for (i32 i = 0; i < before.n; i++) {
        b32 ok = rootable(s, before.inst[i], before.v[i]);
        roots[i] = ok ? swashm_root(s, before.v[i].as.ref) : 0;
    }
    how >>= 1;
    if (how%4 == 0) {
        swashm_testcollect(s);
        d->forcedexn++;
    } else {
        swashm_TestGc g = how%4==1 ? swashm_testgc(s) : swashm_testgcminor(s);
        check(g.verified, "the GC heap failed to verify");
        d->forced += !!g.top;       // without a heap yet it counts nothing
    }
    readviews(&after, x);
    check(after.n == before.n, "a collection changed what the views show");
    for (i32 i = 0; i < after.n; i++) {
        if (roots[i]) {
            check(after.v[i].as.ref == swashm_rootget(s, roots[i]),
                  "a view's reference is not its object's after a collection");
            swashm_unroot(s, roots[i]);
        }
    }
    check(digestviews(s, &after) == want,
          "a collection changed what the views lead to");
}

// Settle: resume YIELDED, as settle does, and DEBUGSTOP (M16), only as
// the hook asked, after checking the views from outside the hook,
// collecting (R) and making the event's moves.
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
                fputs(d->how, stderr);
                __builtin_trap();
            }
            if (d->tracing) {
                tracemoves(r->x);
            } else {
                collectstopped(d, r->x);
                if (indebug) {
                    moves(d, r->x, indebug, t.depth, 1);
                }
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
    Dbg *d    = &dbg;
    b32  same = sameoutcome(a, b);
    if (d->failed) {
        return;
    }
    d->starved |= a->status==SWASHM_OUTOFFUEL || b->status==SWASHM_OUTOFFUEL;
    if (!same || a->fuel!=b->fuel) {
        d->failed = !same;
        d->fuel   = 1;
        sayhow("fuzz_debug: T and R differ at call %d: status %d and %d, trap "
               "%d and %d, fuel %lld and %lld, first result %llx and %llx\n",
               call, a->status, b->status, a->trap, b->trap,
               (long long)a->fuel, (long long)b->fuel, a->results[0],
               b->results[0]);
    }
}

// Whether the run collected of itself, besides the forced collections and
// the one of each heap made here to ask
static b32 collected(Run *r, i64 forced, i64 forcedexn)
{
    swashm_TestGc g = swashm_testgc(r->store);
    return g.collections > forced+!!g.top ||
           swashm_testcollect(r->store).collections > forcedexn+1;
}

// R is over: whether how it differed from T, if it did, is a fault (see
// the header).
static void verdict(Run *t, Run *r)
{
    Dbg *d = &dbg;
    if (d->failed || d->fuel) {
        b32 excused = (d->starved || !d->failed) &&
                      (d->forced || d->forcedexn) &&
                      (collected(t, 0, 0) ||
                       collected(r, d->forced, d->forcedexn));
        if (!excused) {
            fputs(d->how, stderr);
            __builtin_trap();
        }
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
    cfg.features = SMITH_M6 | SMITH_M7 | SMITH_M8 | SMITH_M9 | SMITH_M10 |
                   SMITH_M11;
    Smith          sm = smith(&a, input, len, cfg);
    Stream         st = newstream(input, len, sm.used);
    b32            gc = !!(sm.features & SMITH_GC);
    swashm_Module *m  = loadsmithf(&a, sm.wasm, sm.len, 0,
                                   gc ? SWASHM_F_GC : 0, SWASHM_LOAD_DEBUG);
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
    rc.gcyoung   = YOUNG;

    // T
    static Run t, r;
    dbg = {};
    dbg.run       = &t;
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
        tbuf[dbg.len++] = TEvent{START, 0, 0, 0, 0, 0, 0, 0};
        dbg.x = t.x;
        tout[i] = docall(&t, &e, &args[i]);
    }
    if (dbg.overflow) {
        return 0;
    }
    i32 tlen = dbg.len;

    // R
    Dbg *d = &dbg;
    d->run     = &r;
    d->tracing = 0;
    d->ended   = tinit.status;
    d->len     = 0;
    d->tlen    = tlen;
    d->rng     = 0x2545f4914f6cdd1du ^ seed;
    d->srng    = 0x6a09e667f3bcc909u ^ seed;
    d->crng    = 0xbb67ae8584caa73bu ^ seed;
    d->collects = !!(sm.features & (SMITH_GC | SMITH_EXCEPTIONS));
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
    for (i32 i = 0; live && i<ncalls && !d->failed; i++) {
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
        d->ended = tout[i].status;
        Outcome o = docall(&r, &e, &args[i]);
        compare(&tout[i], &o, i);
    }
    if (!d->failed) {
        skipto(d, 0);
    }
    verdict(&t, &r);
    return 0;
}
