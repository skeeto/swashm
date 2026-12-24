// smith_debug.cpp: a debug-loaded run, its hook and its driver (M14, M16)
//
// Included after smith.cpp by the targets that compare a run D of the
// module loaded with SWASHM_LOAD_DEBUG with the others: fuzz_run, whose
// header tells what D does and what it checks, and fuzz_gc. One D per
// input, dfz its state: set dfz up (dstart), make dhook both execs' hook
// (RunConfig.debughook, dfz its context), and drive every call and
// instantiation of D with dsettle, its other resumable stops viewed by
// dstopped, its idle exec checked by didle, and its outcome and
// backtrace by dfaulted.
//
// In a GC store the values the views give are checked too: a word of a
// GC type is a GC value of the store, whose fields can be read
// (dvalues). With dfz.collect, D's heap is collected at its stops
// (smith.cpp's stopcollect), so at suspensions any site may be the one
// whose maps the collector reads, and the views must hold together
// after it too. That moves later collections, so D's fuel is then its
// own.
// Owner: M14 debug; moved from fuzz_run.cpp for fuzz_gc's D, the review
// of 2026-12-23.
//
// This is free and unencumbered software released into the public domain.

enum {
    MAXTRACE = 32,
};

struct Trace {
    i64 n;
    i32 funcidx[MAXTRACE];
    i64 offset[MAXTRACE];
};

static iz wasmlen;                  // the larger module's, for offsets

// D's hook state (M14): a generator seeded by the input, the views'
// scratch, and the frames of the latest FAULT or OUTOFFUEL event; M16's
// D run, and the frames of the event the hook suspended, if pending.
struct DbgFuzz {
    u64   rng;
    i64   maxevents;                // events with actions and views, and
                                    //   yields with views (dsettle)
    i32   collect;                  // SC_*: at its stops
    i32   turn;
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

// Start an input's D, seeded by the input's bytes.
static void dstart(Run *r, u8 *input, iz len, i64 maxevents, i32 collect)
{
    dfz = {};
    dfz.run       = r;
    dfz.call      = -1;
    dfz.maxevents = maxevents;
    dfz.collect   = collect;
    dfz.rng       = 0x2545f4914f6cdd1du;
    for (iz i = 0; i < len; i++) {
        dfz.rng = (dfz.rng ^ input[i]) * 1111111111111111111u;
    }
}

static u32 drand(DbgFuzz *d)
{
    d->rng = d->rng*0x9e3779b97f4a7c15u + 0x632be59bd9b4e019u;
    return (u32)(d->rng >> 32);
}

// The n values, up to cap of them, that a view gave of a frame of inst:
// a word of a GC type is a GC value of D's store, whose first and last
// fields or elements can be read.
static void dvalues(swashm_Instance *inst, swashm_Val *v, i64 n, i64 cap)
{
    swashm_Store *s = dfz.run->store;
    for (i64 i = 0; dfz.run->host.gc && i<n && i<cap; i++) {
        if (!isgcval(v[i].type) && !isgcconc(inst, v[i].type)) {
            continue;
        }
        u64           w = v[i].as.ref;
        swashm_GcInfo g = swashm_gcinfo(s, w);
        check(g.kind >= SWASHM_GC_NULL, "a viewed GC word is no GC value");
        check(!g.len || (swashm_gcget(s, w, 0).type &&
                         swashm_gcget(s, w, g.len-1).type),
              "a viewed object's fields");
    }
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
        dvalues(f->instance, vals, nl, countof(vals));
        swashm_Size  ns = i && i!=pick ? fr[i].nlocals<0 ? -1 : 0 :
                          swashm_debugstack(x, (swashm_Size)i, vals,
                                            countof(vals), sc);
        if (fr[i].nlocals < 0) {
            check(nl==-1 && ns==-1, "views of a frame without them");
        } else {
            check(fr[i].debug && nl==fr[i].nlocals, "a debug frame's locals");
            check(ns>=0 || f->offset<0, "a debug frame's stack");
            dvalues(f->instance, vals, ns, countof(vals));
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
    if (d->events++ >= d->maxevents) {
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
// that suspended; then, with collect, a collection, and the views again;
// then, at random, a step or a pause.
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
    if (d->collect) {
        Trace u = {};
        stopcollect(r, d->collect, &d->turn);
        dviews(r->x, 0, site, &u, pick);
        sametrace(&t, &u, d->call);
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
        if (drand(&dfz)%4==0 && dfz.yields++<dfz.maxevents) {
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
        fprintf(stderr, "%s: D ended with status %d at call %d without "
                "an event\n", fuzzname, status, call);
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
        fprintf(stderr, "%s: backtraces differ at call %d\n", fuzzname,
                call);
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
