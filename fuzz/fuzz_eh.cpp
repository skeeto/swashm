// fuzz_eh.cpp: exceptions and the exception heap (§9.5, §11.7)
//
// Input: smith's bytes (fuzz/smith.cpp) with every 3.0 feature,
// SMITH_M10 included, SHAPES (smith_shape.cpp) and WRAPS
// (smith_wrap.cpp), then the harness's: whether reentry uses the
// caller's exec, the sliced run's slice and interrupt rate, and the
// calls. The module loads plainly (swashm_testset) and optimized, both
// without SWASHM_F_GC, so that exnref locals are translated as such
// modules have them (§11.7), and runs up to four times, each in its own
// store, reentering on a side exec:
//   P  plain, each of instantiation and the calls under CALLFUEL;
//   O  optimized, the same;
//   S  optimized and sliced, as fuzz_resume's B: yields that stop,
//      interrupts, and the same CALLFUEL in pieces at each OUTOFFUEL
//      stop, so that stops land on throws, landings and collections,
//      and resume from them (a host function that throws unpools
//      first: smith.cpp's unpool); only when reentry uses the side
//      exec, as in fuzz_resume, since a nested stop on the caller's
//      exec cannot resume (§2.2); an interrupt at a host function's
//      rethrow may end S's instantiation or call, not resumable, where
//      O goes on (§11.7, smith.cpp's rethrowstop): then S and C stop
//      for good, and P and O alone go on (sgone); for half the inputs
//      with interrupts, the throw host also interrupts S as it throws,
//      half the time (Host.throwints), so that two host throws pass
//      with an interrupt pending, as in a loop that catches them, which
//      smith's code alone rarely makes;
//   C  as S, and with S, but collecting its heap at every stop, until
//      that has cost STOPWORK (smith.cpp's Slicer.collect), the stopped
//      frames' reference maps and arguments then roots; with SHAPES at
//      FINE more stops a call, one charge after another (Slicer.fine);
//      the same calls, until either run stops for good or a nested call
//      stops (fuel alone may differ: a collection moves later ones'
//      timing and debt).
// After instantiation and after each call, every run collects its heap
// (swashm_testcollect, which charges nothing; all of them, so that their
// heaps and the fuel of later collections stay in step). For half the
// inputs (a harness bit), every host function also collects on entry
// (smith.cpp's maybecollect), with Wasm frames live below it: their
// reference maps, the call's arguments and x->exn are then the roots
// (Host.collect 1: every entry for the first 1024, then powers of two).
// Oracles, each a trap after a message on stderr:
//   - C ends each instantiation and call as S does, but for fuel, with
//     the same globals and state, while it tracks S (tracks);
//   - P, O and S end each instantiation and call alike: status, trap
//     code, need, results (exnrefs by nullness), and for an uncaught
//     exception its tag (by export, or the harness's) and arguments;
//     P and O with the same fuel left and the same host throws, S with
//     the same fuel consumed, main and side;
//   - the same globals after each call, and the same hash of memory,
//     globals and tables at the end;
//   - no run's instantiation or call does work that its fuel doesn't pay
//     for (smith.cpp's checksteps): a throw's search, a collection;
//   - Result.exn names a live exception (smith.cpp's outcome), and so
//     does every non-null exnref result; and no call ends in
//     SWASHM_TRAP_INTERNAL, as throwing one that was freed does;
//   - with collections in host functions: as many in each run, and a
//     host function's live exnref argument stays live across one
//     (smith.cpp's hostexnrethrow), so a frame root the collector
//     missed shows as a freed reachable exception, a dead result, a
//     dead argument, or runs that differ;
//   - the reachable set: the exnrefs in the instance's globals and
//     tables, in any state (swashm_globalof, swashm_tableof: a
//     failed start's are roots too), Result.exn, and the exnref
//     arguments of each of those, to a fixed point. Every one is
//     live after the collection (swashm_exntag nonzero), and the heap
//     keeps no more live objects than the set holds plus the maybe
//     set: the exception each exec may still hold in x->exn until it
//     runs again (smith.cpp's holds: a host throw, or a nested call's
//     uncaught exception, as on the side exec), when live and not
//     reachable, and its arguments, transitively;
//   - the collection count grows with each collection, and live bytes
//     are 0 exactly when nothing is live;
//   - stale and forged words are rejected (swashm_exntag 0,
//     swashm_exnargs -1), never followed: every reachable word with its
//     generation changed or its tag bits cleared; and every word
//     reachable at the previous collection and now in neither set,
//     freed by this one; and at the end, an
//     exception the host made outside any host function, which no root
//     holds, after a collection.
// Seeds: any bytes; fuzz/corpus/fuzz_eh's have the lead byte's bit 6
// (M10) set, picked so that every 3.0 feature and instruction appears;
// fuzz/regress/fuzz_eh/shape-set finds a br fused with the copy of a
// local.set before it, as fuzz_gc's does.
// Owner: M10 tests.
//
// This is free and unencumbered software released into the public domain.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../swashm.h"
#include "../swashm_test.h"
#define SMITH_MUTATOR               // smith.cpp's LLVMFuzzerCustomMutator
#include "smith.cpp"

enum {
    SETBITS = 16,                   // the reachable set's table
    MAXSET  = 1<<(SETBITS-1),
};

// A set of exnref words: open addressing, 0 for empty.
struct WordSet {
    u64 *slots;                     // 1<<SETBITS
    u64 *list;                      // in insertion order
    i32  n;
};

static WordSet newset(Arena *a)
{
    WordSet s = {};
    s.slots = alloc<u64>(a, 1<<SETBITS);
    s.list  = alloc<u64>(a, MAXSET);
    return s;
}

// Empty the set, slot by slot: every word is removed, so no probe
// chain matters.
static void clearset(WordSet *s)
{
    for (i32 i = 0; i < s->n; i++) {
        u64 h = s->list[i] * 1111111111111111111u;
        u32 k = (u32)(h >> (64 - SETBITS));
        for (; s->slots[k] != s->list[i]; k = (k+1) & ((1<<SETBITS)-1)) {}
        s->slots[k] = 0;
    }
    s->n = 0;
}

static b32 inset(WordSet *s, u64 w)
{
    u64 h = w * 1111111111111111111u;
    for (u32 k = (u32)(h >> (64 - SETBITS));; k = (k+1) & ((1<<SETBITS)-1)) {
        if (!s->slots[k]) {
            return 0;
        } else if (s->slots[k] == w) {
            return 1;
        }
    }
}

// Add w; false when it was there already.
static b32 addset(WordSet *s, u64 w)
{
    u64 h = w * 1111111111111111111u;
    for (u32 k = (u32)(h >> (64 - SETBITS));; k = (k+1) & ((1<<SETBITS)-1)) {
        if (s->slots[k] == w) {
            return 0;
        } else if (!s->slots[k]) {
            check(s->n < MAXSET, "too many reachable exceptions");
            s->slots[k]    = w;
            s->list[s->n++] = w;
            return 1;
        }
    }
}

// A run and what its heap checks keep between collections.
struct EhRun {
    Run      r;
    WordSet  reach;                 // at the latest collection
    WordSet  prev;                  //   and the one before
    WordSet  maybe;                 // the latest's maybe set
    i64      collections;
};

static void addval(WordSet *s, swashm_Val v)
{
    if (isexnval(v.type) && v.as.ref) {
        addset(s, v.as.ref);
    }
}

// The reachable set (see the header) into e->reach, the old one kept
// in e->prev.
static void reachable(EhRun *e, u64 exn)
{
    WordSet t = e->prev;
    e->prev   = e->reach;
    e->reach  = t;
    clearset(&e->reach);
    WordSet *s = &e->reach;
    Run     *r = &e->r;

    if (exn) {
        addset(s, exn);
    }
    // Ready or not, its globals and tables are roots, so not through
    // swashm_exportat, which sees only a ready instance's: a start
    // function may store an exception, then trap or throw.
    for (i32 i = 0; r->inst && swashm_globalof(r->inst, i); i++) {
        addval(s, swashm_globalget(swashm_globalof(r->inst, i)));
    }
    for (i32 i = 0; r->inst && swashm_tableof(r->inst, i); i++) {
        swashm_Table *t = swashm_tableof(r->inst, i);
        u64 size = swashm_tablesize(t);
        for (u64 k = 0; k<size && k<SMITH_TABLEELEMS; k++) {
            addval(s, swashm_tableget(t, k));
        }
    }
    for (i32 i = 0; i < s->n; i++) {    // the arguments, transitively
        swashm_Val args[MAXPARAMS] = {};
        i32 na = swashm_exnargs(r->store, s->list[i], args, MAXPARAMS);
        check(na>=0 && na<=MAXPARAMS, "a reachable exception's arguments");
        for (i32 k = 0; k < na; k++) {
            addval(s, args[k]);
        }
    }
}

static void rejected(Run *r, u64 w, char const *what)
{
    swashm_Val args[MAXPARAMS];
    if (swashm_exntag(r->store, w) || swashm_exnargs(r->store, w, args,
                                                       MAXPARAMS) != -1) {
        fprintf(stderr, "fuzz_eh: %s word %016llx accepted\n", what,
                (unsigned long long)w);
        __builtin_trap();
    }
}

// Add the arguments of s's words, transitively, when not in reach.
static void closure(Run *r, WordSet *s, WordSet *reach)
{
    for (i32 i = 0; i < s->n; i++) {
        swashm_Val args[MAXPARAMS] = {};
        i32 na = swashm_exnargs(r->store, s->list[i], args, MAXPARAMS);
        check(na>=0 && na<=MAXPARAMS, "a held exception's arguments");
        for (i32 k = 0; k < na; k++) {
            if (isexnval(args[k].type) && args[k].as.ref &&
                !inset(reach, args[k].as.ref)) {
                addset(s, args[k].as.ref);
            }
        }
    }
}

// The maybe set (see the header) into e->maybe.
static void maybeheld(EhRun *e)
{
    Run     *r = &e->r;
    WordSet *s = &e->maybe;
    clearset(s);
    for (i32 i = 0; i < countof(r->host.held); i++) {
        u64 w = r->host.held[i];
        if (w && swashm_exntag(r->store, w) && !inset(&e->reach, w)) {
            addset(s, w);
        }
    }
    closure(r, s, &e->reach);
}

// Collect, then check the heap against the roots (see the header). exn:
// the latest result's exception, or 0.
static void heapcheck(EhRun *e, u64 exn)
{
    Run *r = &e->r;
    swashm_TestExn t = swashm_testcollect(r->store);
    check(t.collections > e->collections, "a collection went uncounted");
    e->collections = t.collections;
    check(t.live>=0 && (t.live==0)==(t.livebytes==0), "live bytes");

    reachable(e, exn);
    WordSet *s = &e->reach;
    for (i32 i = 0; i < s->n; i++) {
        u64 w = s->list[i];
        check(!!swashm_exntag(r->store, w), "a reachable exception freed");
        rejected(r, w ^ (u64)1<<32, "a forged generation's");
        rejected(r, w & ~(u64)3, "an untagged");
    }
    maybeheld(e);
    if (t.live > s->n + e->maybe.n) {
        fprintf(stderr, "fuzz_eh: %lld live after a collection, %d "
                "reachable, %d maybe held\n", t.live, s->n, e->maybe.n);
        __builtin_trap();
    }
    for (i32 i = 0; i < e->prev.n; i++) {
        u64 w = e->prev.list[i];
        if (!inset(s, w) && !inset(&e->maybe, w)) {
            rejected(r, w, "a freed exception's");
        }
    }
}

static i64 hostthrows(Run *r)
{
    return r->host.throws;
}

static void differ(char const *what, Outcome *a, Outcome *b, i32 call)
{
    fprintf(stderr, "fuzz_eh: %s at call %d (-1: instantiate)\n", what,
            call);
    sayoutcome("first ", a);
    sayoutcome("second", b);
    __builtin_trap();
}

// Whether C, S's run collecting at every stop, still tracks S after an
// instantiation or call: not once either stopped, or a nested call did
// (a collection changes only fuel: later collections' timing and
// debt). While it does, the two must end alike, results included.
static b32 tracks(Run *s, Outcome *a, Run *c, Outcome *b, i32 call)
{
    if (isstop(a->status) || isstop(b->status) || s->host.nestedstop ||
        c->host.nestedstop) {
        return 0;
    } else if (!sameoutcome(a, b)) {
        differ("collections at stops changed a call", a, b, call);
    }
    return 1;
}

// S's instantiation or call ended by an interrupt at a host function's
// rethrow (§11.7), which checktop excused: O, never interrupted, goes
// on, so S (and C with it) can be compared no further.
static b32 sgone(swashm_Result res)
{
    return res.status==SWASHM_INTERRUPTED && !res.resumable;
}

// The result's exception, if its status has one.
static u64 exnof(swashm_Result res)
{
    return res.status==SWASHM_EXCEPTION ? res.exn : 0;
}

extern "C" int LLVMFuzzerTestOneInput(u8 const *data, uz size)
{
    fuzzname = "fuzz_eh";
    if (size > 1<<16) {
        return 0;
    }
    Arena a     = inputarena();
    iz    len   = (iz)size;
    u8   *input = alloc<u8>(&a, len + 1);
    if (len) memcpy(input, data, size);

    SmithConfig cfg = {};
    cfg.features = SMITH_M6 | SMITH_M7 | SMITH_M8 | SMITH_M9 | SMITH_M10 |
                   SMITH_SHAPES | SMITH_WRAPS;
    Smith          sm = smith(&a, input, len, cfg);
    Stream         st = newstream(input, len, sm.used);
    swashm_Module *mp = loadsmith(&a, sm.wasm, sm.len, 1);
    swashm_Module *mo = loadsmith(&a, sm.wasm, sm.len, 0);

    static long long slices[] = {0, 1, 2, 3, 7, 64, 1000, 1<<16};
    RunConfig rc = {};
    rc.sameexec  = below(&st, 2);
    rc.fuel      = CALLFUEL;
    rc.sidefuel  = SIDEFUEL;
    RunConfig rs = rc;
    rs.yields     = 1;
    rs.exec.slice = slices[below(&st, countof(slices))];
    rs.fuel       = 0;              // the slicer hands it out

    Stream hs = newstream(input, len, len);     // S's host interrupts
    hs.rng ^= drawbits(&st, 8);
    Slicer sl = {};
    sl.s            = &st;
    sl.budget       = CALLFUEL;
    sl.interruptpct = below(&st, 4) * 15;
    rc.collect      = below(&st, 2);
    rs.collect      = rc.collect;

    static EhRun p, o, s, c;
    EhRun *runs[] = {&p, &o, &s, &c};
    i32    nruns  = rc.sameexec ? 2 : 4;  // S and C with a side exec alone
    for (i32 i = 0; i < countof(runs); i++) {
        if (!runs[i]->reach.slots) {
            static Arena sets;          // the sets live across inputs
            static u8 *volatile setmem;
            iz cap = 12 * (((iz)8<<SETBITS) + 8*(iz)MAXSET) + 4096;
            if (!setmem) {
                setmem = (u8 *)malloc((uz)cap);
                check(!!setmem, "out of memory");
                sets = Arena{setmem, setmem+cap};
            }
            runs[i]->reach = newset(&sets);
            runs[i]->prev  = newset(&sets);
            runs[i]->maybe = newset(&sets);
        }
        clearset(&runs[i]->reach);
        clearset(&runs[i]->prev);
        clearset(&runs[i]->maybe);
        runs[i]->collections = 0;
    }
    Stream hc  = hs;                    // C's host interrupts, as S's
    Stream ts  = newstream(input, len, len);    // S's at host throws,
    ts.rng ^= 0x7468726f77;             //   apart from hs so that its
    Stream tc  = ts;                    //   draws stay as they were
    Slicer slc = sl;                    // C's slicer: S's, collecting
    slc.collect = SC_EXN;
    slc.fine    = sm.features&SMITH_SHAPES ? FINE : 0;
    Slicer *slicers[] = {0, 0, &sl, &slc};
    check(setup(&p.r, regionblock(0), mp, &rc)==SETUP_OK, "setup failed: P");
    check(setup(&o.r, regionblock(1), mo, &rc)==SETUP_OK, "setup failed: O");
    if (nruns == 4) {
        check(setup(&s.r, regionblock(2), mo, &rs)==SETUP_OK,
              "setup failed: S");
        check(setup(&c.r, regionblock(3), mo, &rs)==SETUP_OK,
              "setup failed: C");
        if (sl.interruptpct) {
            s.r.host.interrupts = &hs;
            c.r.host.interrupts = &hc;
            b32 at = !below(&ts, 2);
            below(&tc, 2);
            s.r.host.throwints = at ? &ts : 0;
            c.r.host.throwints = at ? &tc : 0;
        }
        s.r.host.slicer = &sl;
        c.r.host.slicer = &slc;
    }

    // Instantiation: P and O at once, S and C sliced from no fuel
    p.r.init = settle(&p.r, p.r.init);
    o.r.init = settle(&o.r, o.r.init);
    Outcome op = outcome(&p.r, p.r.init, 0, 0);
    Outcome oo = outcome(&o.r, o.r.init, 0, 0);
    if (!sameoutcome(&op, &oo) || op.fuel!=oo.fuel) {
        differ("plain and optimized instantiations differ", &op, &oo, -1);
    }
    swashm_Result inits[] = {p.r.init, o.r.init, {}, {}};
    Outcome       is[4]   = {op, oo, {}, {}};
    for (i32 i = 2; i < nruns; i++) {
        Run    *r = &runs[i]->r;
        Slicer *x = slicers[i];
        x->given = 0;
        x->last  = 0;
        inits[i] = drive(x, r, r->init);
        is[i]    = outcome(r, inits[i], 0, 0);
        r->inst  = inits[i].instance ? inits[i].instance : r->inst;
    }
    b32 ctrack = nruns == 4;            // C goes on as S does: see tracks
    b32 gone   = nruns==4 && sgone(inits[2]);
    if (gone) {
        ctrack = 0;
    } else if (nruns == 4) {
        i64 co = CALLFUEL - oo.fuel + o.r.host.sidefuel;
        i64 cs = sl.given - is[2].fuel + s.r.host.sidefuel;
        if (!sameoutcome(&oo, is+2) || co!=cs) {
            differ("unsliced and sliced instantiations differ", &oo, is+2,
                   -1);
        }
        ctrack = tracks(&s.r, is+2, &c.r, is+3, -1);
    }
    for (i32 i = 0; i < nruns; i++) {
        if (inits[i].resumable) {
            swashm_abandon(runs[i]->r.x);   // first: its frames are roots
        }
        heapcheck(runs[i], exnof(inits[i]));
        ready(&runs[i]->r);
    }
    nruns = gone ? 2 : nruns;

    Exports e = exportsof(mo);
    b32 live = swashm_instancestate(o.r.inst)==SWASHM_READY && e.n;
    i32 ncalls = live ? 1 + below(&st, MAXCALLS) : 0;
    for (i32 call = 0; call < ncalls; call++) {
        Args args = genargs(&st, &e);
        i32  nres = e.sig[args.func].nresults;
        Outcome       oc[4];
        swashm_Result rr[4];
        i64           consumed[4];
        i64           throws[4];
        for (i32 i = 0; i < nruns; i++) {
            Run    *r = &runs[i]->r;
            Slicer *x = slicers[i];
            if (!ctrack && runs[i]==&c) {
                rr[i] = {};
                continue;
            }
            arm(r, &e, x ? (i64)0 : (i64)CALLFUEL, SIDEFUEL);
            i64 side = r->host.sidefuel;
            i64 thr  = hostthrows(r);
            r->host.nestedstop = 0;
            swashm_Val vals[MAXRESULTS] = {};
            if (x) {
                startslices(x, r);
                rr[i] = drive(x, r, startcall(r, &e, &args, vals));
            } else {
                rr[i] = settle(r, startcall(r, &e, &args, vals));
            }
            oc[i] = outcome(r, rr[i], vals, nres);
            for (i32 k = 0; rr[i].status==SWASHM_OK && k<nres; k++) {
                u64 w = isexnval(vals[k].type) ? vals[k].as.ref : 0;
                check(!w || swashm_exntag(r->store, w),
                      "an exnref result names no live exception");
            }
            i64 given   = x ? x->given : (i64)CALLFUEL;
            consumed[i] = given - oc[i].fuel + r->host.sidefuel - side;
            throws[i]   = hostthrows(r) - thr;
            checksteps(r, consumed[i]);
        }
        if (!sameoutcome(oc+0, oc+1) || oc[0].fuel!=oc[1].fuel ||
            throws[0]!=throws[1]) {
            differ("plain and optimized calls differ", oc+0, oc+1, call);
        }
        gone = nruns==4 && sgone(rr[2]);
        if (nruns==4 && !gone && (!sameoutcome(oc+1, oc+2) ||
                                  consumed[1]!=consumed[2])) {
            fprintf(stderr, "fuzz_eh: consumed %lld unsliced, %lld sliced\n",
                    (long long)consumed[1], (long long)consumed[2]);
            differ("unsliced and sliced calls differ", oc+1, oc+2, call);
        }
        i64 nc = p.r.host.collected;
        check(nc==o.r.host.collected &&
              (nruns<4 || gone || nc==s.r.host.collected),
              "host functions collected unlike");
        b32 cthis = ctrack;
        ctrack = ctrack && tracks(&s.r, oc+2, &c.r, oc+3, call);
        swashm_Size ne = swashm_exportcount(mo);
        for (swashm_Size i = 0; i < ne; i++) {
            u64 kp = globalkey(&p.r, i);
            check(kp==globalkey(&o.r, i) &&
                  (nruns<4 || gone || kp==globalkey(&s.r, i)) &&
                  (!ctrack || kp==globalkey(&c.r, i)), "globals differ");
        }
        for (i32 i = 0; i < nruns; i++) {
            if (runs[i]==&c && !cthis) {
                continue;
            } else if (rr[i].resumable) {
                swashm_abandon(runs[i]->r.x);
            }
            heapcheck(runs[i], exnof(rr[i]));
        }
        nruns = gone ? 2 : nruns;
    }
    u64 h = statehash(&p.r);
    check(h==statehash(&o.r) && (nruns<4 || h==statehash(&s.r)) &&
          (!ctrack || h==statehash(&c.r)), "states differ");

    // A host-made exception outside any host function: no root holds it,
    // so a collection frees it and its word is rejected after
    swashm_Type      ti = SWASHM_I32;
    swashm_FuncType *ft = swashm_newfunctype(o.r.store, &ti, 1, 0, 0);
    swashm_Tag      *tg = ft ? swashm_newtag(o.r.store, ft) : 0;
    swashm_Val       v  = {SWASHM_I32, {}};
    u64 w = tg ? swashm_newexn(o.r.store, tg, &v, 1) : 0;
    if (w) {
        check(swashm_exntag(o.r.store, w) == tg, "a host exception's tag");
        swashm_testcollect(o.r.store);
        rejected(&o.r, w, "a collected host exception's");
    }
    return 0;
}
