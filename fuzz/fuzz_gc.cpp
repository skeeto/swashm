// fuzz_gc.cpp: GC and the GC heap (§9.5, §11.8)
//
// Input: smith's bytes (fuzz/smith.cpp) with every 3.0 feature but the
// peer, SMITH_M11 included (smith_gc.cpp), function types that name GC's
// (smith_rec.cpp), SHAPES (smith_shape.cpp) and WRAPS (smith_wrap.cpp),
// then the harness's: whether reentry uses the caller's exec, whether
// host functions collect, the sliced run's slice and interrupt rate, and
// the calls. The peer is left out since its module loads without
// SWASHM_F_GC, and a store takes modules of one kind (§11.8): with the
// lead byte's bit 7 clear smith makes a module without GC, which still
// loads and runs as one.
// The module and its twin load with SWASHM_F_GC, the module plainly,
// optimized and for debugging, and up to seven runs follow (D or H, not
// both), each in its own store, reentering on a side exec:
//   P  plain, each of instantiation and the calls under CALLFUEL;
//   O  optimized, the same;
//   S  optimized and sliced, as fuzz_resume's B: yields that stop,
//      interrupts, and CALLFUEL in pieces at each OUTOFFUEL stop, so
//      that stops land on allocations and the collections they run,
//      and resume from them; only when reentry uses the side exec,
//      since a nested stop on the caller's exec cannot resume (§2.2);
//      for three inputs in four (by a hash of the bytes, as T's mode) S
//      collects at its stops, major, minor or by turns with the
//      exception heap (smith.cpp's stopcollect), until that has cost
//      STOPWORK, and stops at every charge now and then, FINE times a
//      call (Slicer.fine), so that the collector reads the maps of cells
//      where no allocation is; its fuel is then its own, and it is
//      compared as T is;
//   T  optimized under stress mode (swashm_Test.gcstress: every
//      allocation that can collect does, the heap verified before and
//      after each collection), the hook set around T's own work alone;
//      M12: the mode rotates by input (a hash of its bytes, so the
//      stream's draws are M11's): 1, a major collection each time (or
//      a minor, where a store's majors have cost it much); 2, a minor
//      one; 3, a minor one with every write barrier overflowing the
//      store buffer, so each minor walks the old generation;
//   W  the twin, optimized, with TWINSCALE times the fuel;
//   Y  M12: optimized with a 4 KiB young generation
//      (swashm_Config.gcyoung), so minor collections run every few
//      dozen allocations, between the stores into old objects, globals
//      and tables that smith_gc.cpp makes; for half the inputs (by the
//      hash) every run but Y has that instead and Y the default, 256
//      KiB, so that the runs that must agree on fuel must on that of
//      many collections;
//   H  M13, for half the inputs (by a hash of its bytes, as T's mode):
//      optimized, its cage from a gcalloc hook (smith.cpp's cagehook,
//      which checks that nothing touches what it hasn't committed) with
//      a small gcmax, 128 KiB to 4 MiB, the hook now and then refusing
//      commits past 256 KiB or the reservation itself; compared as T
//      is, and no longer once it ran out of room anywhere (OOM, or the
//      trap that says so of an initializer or the start function);
//   D  for the other half: loaded with SWASHM_LOAD_DEBUG, its hook and
//      driver fuzz_run's (smith_debug.cpp), which step, mark, pause,
//      suspend and read every view at random at its first DEVENTS events,
//      and for three inputs in four collect as S does wherever the call
//      suspends or stops, at any instruction of a debug function; P's
//      outcomes and fuel, or compared as T is when it collects.
// M13: for three inputs in four (by the same hash), every run has host
// arrays (RunConfig.hostarrays): the module's array types registered
// by swashm_storetype before instantiation, the host functions made
// with swashm_importtype, hostrefs making arrays with swashm_newarray
// (written through swashm_arrayview) that it returns as its externref,
// and after each call the harness making one more between calls, each
// kept rooted in a ring of HOSTKEPT (smith.cpp's hostarray).
// For half the inputs every host function collects on entry, both
// heaps, the GC heap through swashm_testgc (smith.cpp's maybecollect
// with Host.gc), while Wasm frames below it hold references. For some the
// host drops exceptions in every run, so that a throw, a call's entry or a
// host function's return collects (smith.cpp's dropexns).
// Oracles, each a trap after a message on stderr:
//   - P's, O's and D's modules have functions with the same frames, entry
//     costs and numbers of reference locals (swashm_testframes);
//   - P and O, and S if it collects nothing at its stops, end each
//     instantiation and call alike: status, trap code, need, results (GC
//     words by smith.cpp's gcwordkey: null, i31 and host words exactly,
//     objects as one key), uncaught exceptions; P and O with the same
//     fuel left, S with the same fuel consumed;
//   - T and Y, and S and D when they collect at their stops, each end
//     each alike too while neither it nor O ran out of fuel (its
//     collections, so its debt, differ: §11.8), and stop being compared
//     once either did, or they differ only in that, or a nested call
//     stopped in either (fuzz_eh's tracks: the host's reentry hands the
//     side what fuel the caller has left, so with other debt it may stop
//     elsewhere, and the module's state differ while the outer call ends
//     alike);
//   - W agrees with O while it tracks O, as fuzz_run's W does (fuel
//     aside), and for each instantiation and call that completed,
//     its counter grew by no more than O consumed, less the host's
//     charges and a unit per throw (the twin models no allocation
//     charge or collection debt: counter <= fuel, §11.8);
//   - each GC result, and each word rooted from earlier results, read
//     through the module's reader (smith_gc.cpp's genfold: fields and
//     types folded into an i64) reads alike in every run compared, so
//     the objects' contents agree whatever their words; the result
//     words are rooted (swashm_root) before any reader runs, and each
//     root, after later calls and collections, still names an object
//     the reader accepts and reads as before;
//   - an uncaught exception's values read alike in every run compared
//     too, and as before once the heap was collected, while only the
//     exception holds them: the reader runs on the side exec, so that
//     the exception lasts; after that they are rooted, as results are;
//   - after instantiation and each call, every run's heap is collected, its
//     exceptions first, and verified (swashm_testgc), and the live bytes left
//     are the same in every run compared: the live set is the reachable set,
//     whatever the run's history of collections and stops. M12: every run but
//     P first collects its young generation alone (swashm_testgcminor) in
//     stress mode, so the heap verifier runs before it, while old objects,
//     globals, tables and payloads may hold young words: it checks the
//     remembered set's invariant (every such word logged or remembered), and
//     after it, that nothing is young. P collects with majors alone, so a
//     minor that freed a reachable object leaves its run fewer live bytes than
//     P's, and its roots unreadable;
//   - the same globals after each call, and the same hash of memory,
//     globals and tables at the end;
//   - no run's instantiation or call does work that its fuel doesn't pay
//     for (smith.cpp's checksteps), T's collections included, which its
//     fuel pays for as any;
//   - no run ends a call, nor the reader, in SWASHM_TRAP_INTERNAL, which
//     throwing an exception that was freed too soon does (smith.cpp's
//     outcome);
//   - M13: every array the host makes is zero, then reads back through
//     its view as written, and costs its documented fuel; each kept
//     one's view, after later calls and collections, has its length,
//     element size and mutability, still zero if immutable, and the
//     reader's fold of it (Wasm's array.len and array.get) equals the
//     fold computed from the view; and each reads alike (fold, bytes)
//     in every run compared; H's hook sees only legal requests, and its
//     block is released with the store;
//   - D's views hold together, every GC word in them a GC value of its
//     store, before and after a collection at a stop, and a failure or a
//     fuel stop in Wasm had its event (fuzz_run's oracles for its D).
// With RECFUNCS, params of GC types get objects: those that the harness
// has rooted, results of earlier calls and its own arrays, where one fits
// (smith.cpp's gcarg). A call that needs one for a (ref $g) param when
// none fits is not made: the harness draws another, or up to three. Before
// each call it drops its oldest array, so that the objects made since then
// move at the next collection, which in S may be the one at the call's
// entry, over its arguments. And T, Y, H and D yield in host functions as
// S does: the call reruns, and reads the arguments that swashm kept
// meanwhile.
// Seeds: fuzz/corpus/fuzz_gc's have the lead byte's bit 7 (M11) set
// (corpusdigest.cpp). fuzz/regress/fuzz_gc's rec-* find the collectors'
// old mistake with a type's own rec group at each place where code can
// see it: a payload, and a call's arguments at its entry, each also of a
// non-null type alone; a host function's, while it runs and when it runs
// again; a young value thrown; and an object that leads from a payload to
// another exception, in the joint mark of both heaps. echo-i31 has an
// echo of an i31ref that yields, and start-oom a start function that H
// has no room for, each once a false alarm. drop-result has a host
// function's result that is all that holds an exception, as the heap
// collects at its return. shape-brcopy* find a fused br whose map names a
// slot too early, the second by fuel alone; shape-set a br fused with the
// copy of a local.set before it, whose map lacks the slot copied from;
// and shape-clash-* each of the fusions that would take a call's map
// (xlat_exn.cpp's xrefclash), but for the eqz one, which the next check
// covers.
// Owner: M11 tests; M12's runs and oracles, M12 tests; M13's, M13 fuzz;
// D and the collections at stops, the review of 2026-12-23.
//
// This is free and unencumbered software released into the public domain.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../swashm.h"
#include "../swashm_test.h"
#define SMITH_MUTATOR               // smith.cpp's LLVMFuzzerCustomMutator
#include "smith.cpp"
#include "smith_debug.cpp"

enum : u32 {
    GCFEATURES = (SMITH_M6 & ~SMITH_PEER) | SMITH_M7 | SMITH_M8 | SMITH_M9 |
                 SMITH_M10 | SMITH_M11 | SMITH_MORE,
};

enum {
    MAXROOTS = 16,                  // results kept rooted per run
    YOUNG    = 4096,                // Y's swashm_Config.gcyoung (M12)
    NRUNS    = 8,                   // P, O, S, T, W, Y, H, D
    DEVENTS  = 100,                 // D's debug events with views
    STACK    = 256<<10,             // each exec's: zeroing 1 MiB, the
                                    //   default, 14 times took 40% of a
                                    //   small input's time
};

// T's fuel for all of its calls together: under a deep stack each of its
// allocations pays for a walk of every frame, and the verifier does
// three more for nothing, so 16 calls of CALLFUEL took 15 s. And less
// for modules with SMITH_MORE, which allocate far more.
enum : i64 { TFUEL = CALLFUEL, TFUELMORE = CALLFUEL/4 };

// Stress mode, 1 to 3, around T's work alone (swashm_testset replaces
// every hook); 0 clears it
static void stress(i32 level)
{
    swashm_Test t = {};
    t.gcstress = level;
    swashm_testset(level ? &t : 0);
}

// T's stress mode for an input: 1 to 3 by an FNV-1a hash of its bytes,
// which consumes nothing from the harness's stream
static i32 stresslevel(u8 const *p, iz len)
{
    u32 h = 0x811c9dc5;
    for (iz i = 0; i < len; i++) {
        h = (h ^ p[i]) * 0x01000193;
    }
    return 1 + (i32)(h % 3);
}

// What S and D collect at their stops, and whether every run but Y has
// Y's small young generation, and Y the default one, from the same
// hash's highest bits
struct Stops {
    i32 s;                          // SC_*
    i32 d;
    b32 young;
};

static Stops stopsof(u8 const *p, iz len)
{
    u32 h = 0x811c9dc5;
    for (iz i = 0; i < len; i++) {
        h = (h ^ p[i]) * 0x01000193;
    }
    static i32 hows[] = {SC_NONE, SC_MAJOR, SC_MINOR, SC_TURNS};
    Stops r = {};
    r.s     = hows[h>>27 & 3];
    r.d     = hows[h>>29 & 3];
    r.young = (i32)(h >> 31);
    return r;
}

// M13's choices for an input, from the same hash's higher bits
struct M13 {
    b32 hostarrays;                 // RunConfig.hostarrays, every run
    b32 hooked;                     // H runs
    u64 gcmax;                      // H's
    i64 limit;                      // H's hook refuses commits past it
    b32 refuse;                     //   or the reservation
};

static M13 m13of(u8 const *p, iz len)
{
    u32 h = 0x811c9dc5;
    for (iz i = 0; i < len; i++) {
        h = (h ^ p[i]) * 0x01000193;
    }
    static u64 gcmaxes[] = {128<<10, 256<<10, 1<<20, 4<<20};
    M13 m = {};
    m.hostarrays = (h>>16 & 3) != 0;
    m.hooked     = h>>18 & 1;
    m.gcmax      = gcmaxes[h>>19 & 3];
    m.limit      = (h>>21 & 3)==0 ? 256<<10 : 0;
    m.refuse     = (h>>23 & 15) == 0;
    return m;
}

struct GcRun {
    Run         r;
    char const *what;               // how it differs from O, for messages
    i32         stress;             // T's stress mode, else 0
    i32         roots[MAXROOTS];    // swashm_root's, 0 for none
    i32         nroots;
    i64         live;               // the latest collection's livebytes
    u64         exn;                // the latest call's exception, or 0
};

static void differ(char const *what, Outcome *a, Outcome *b, i32 call)
{
    fprintf(stderr, "fuzz_gc: %s at call %d (-1: instantiate)\n", what,
            call);
    sayoutcome("first ", a);
    sayoutcome("second", b);
    __builtin_trap();
}

// Whether W, the twin, still tracks O after O's outcome: as fuzz_run's,
// until O ends other than by completing, trapping or throwing, or a
// nested call stops (W, with more fuel, would go on).
static b32 wtracks(Run *o, Outcome *oo)
{
    return (oo->status==SWASHM_OK || oo->status==SWASHM_TRAP ||
            oo->status==SWASHM_EXCEPTION) && !o->host.nestedstop;
}

// Whether T, under stress, still tracks O after an instantiation or
// call: not once either stopped, or a nested call did in either, since
// T's collections change its fuel (§11.8), so where a reentrant call
// on the side runs out (smith.cpp's hostreenter reads what is left).
// While it does, the two must end alike. Y, with its other young
// generation (M12), likewise, and S and D when they collect at stops.
static b32 ttracks(GcRun *o, Outcome *oo, GcRun *t, Outcome *ot, i32 call)
{
    if (isstop(oo->status) || isstop(ot->status) ||
        o->r.host.nestedstop || t->r.host.nestedstop) {
        return 0;
    } else if (!sameoutcome(oo, ot)) {
        char msg[128];
        snprintf(msg, sizeof(msg), "%s changed %s", t->what,
                 call<0 ? "an instantiation" : "a call");
        differ(msg, oo, ot, call);
    }
    return 1;
}

// Whether H, with its small hooked cage (M13), still tracks O: as T
// does, and not once it ran out of room, in a result, an instantiation's
// trap or a host function.
static b32 htracks(GcRun *o, Outcome *oo, GcRun *h, Outcome *oh, i32 call)
{
    if (isstop(oo->status) || isstop(oh->status) ||
        o->r.host.nestedstop || h->r.host.nestedstop ||
        oh->status==SWASHM_OOM || h->r.host.oom ||
        (call<0 && initoom(h->r.init))) {
        return 0;
    } else if (!sameoutcome(oo, oh)) {
        differ(call<0 ? "a hooked cage changed an instantiation" :
                        "a hooked cage changed a call", oo, oh, call);
    }
    return 1;
}

// Whether D, the debug load, still tracks O. It ends every instantiation
// and call as O does, fuel included, whatever its hook does, and a
// failure or a fuel stop in Wasm had its event (dfaulted). When it
// collects at its stops, it tracks O as T does.
static b32 dtracks(GcRun *o, Outcome *oo, GcRun *d, Outcome *od, i32 call)
{
    Trace b = od->status ? traceof(&d->r) : Trace{};
    dfaulted(od->status, &b, call);
    if (dfz.collect) {
        return ttracks(o, oo, d, od, call);
    } else if (!sameoutcome(oo, od) || oo->fuel!=od->fuel) {
        differ(call<0 ? "a debug load instantiates otherwise" :
                        "a debug load calls otherwise", oo, od, call);
    }
    return 1;
}

// The twin's counter against O's fuel consumed, less the host's
// charges: never more, since the twin models no allocation charge or
// collection debt, and less by at least a unit per throw (fuzz_run's).
static void checkcount(i64 delta, i64 consumed, i64 throws, i32 call)
{
    if (delta+throws > consumed) {
        fprintf(stderr, "fuzz_gc: twin counted %lld, fuel consumed %lld, "
                "%lld throws, at call %d (-1: instantiate)\n",
                (long long)delta, (long long)consumed, (long long)throws,
                call);
        __builtin_trap();
    }
}

// Whether the word is one the reader takes: a GC value, null aside
static b32 foldable(Run *r, swashm_Val v)
{
    u64 w = v.as.ref;
    if (isgcval(v.type) || isgcconc(r->inst, v.type)) {
        return 1;
    }
    return (v.type & 0xff)==SWASHM_EXTERNREF && w && (w & 3)!=2;
}

// The reader's fold of word w in run g, called on x, or a key for a
// failed read
static u64 foldon(GcRun *g, swashm_Exec *x, swashm_Func *reader, u64 w)
{
    Run *r = &g->r;
    if (!reader) {
        return 0;
    }
    swashm_Val arg = {SWASHM_ANYREF, {}};
    swashm_Val res = {};
    arg.as.ref = w;
    i64 fuel = swashm_fuel(x);
    swashm_setfuel(x, CALLFUEL);
    startsteps(&r->host);
    stress(g->stress);
    b32 hooked = r==dfz.run;        // D's hook is for the module's calls
    if (hooked) {
        swashm_debughook(x, 0, 0);
    }
    swashm_Result s = swashm_call(x, reader, &arg, 1, &res, 1);
    while (s.status==SWASHM_INTERRUPTED && s.resumable) {
        // An interrupt S's call ended before taking (the slicer's or a
        // host function's, with no refill after it) stops the reader
        // at its first refill, as swashm_interrupt documents: take it,
        // as drive does, and read on.
        s = swashm_resume(x);
    }
    stress(0);
    check(s.status!=SWASHM_TRAP || s.trap!=SWASHM_TRAP_INTERNAL,
          "the reader met a stale word");
    checksteps(r, CALLFUEL - swashm_fuel(x));
    if (s.resumable) {
        swashm_abandon(x);
    }
    if (hooked) {
        swashm_debughook(x, dhook, &dfz);
    }
    swashm_setfuel(x, fuel);
    return s.status==SWASHM_OK ? (u64)res.as.i64 : 0xdead0000u + (u64)s.status;
}

static u64 fold(GcRun *g, swashm_Func *reader, u64 w)
{
    return foldon(g, g->r.x, reader, w);
}

// The values of the exception that ended run g's call, as the reader and
// valkey see them, into key, and their number. The reader runs on the
// side exec: the exception lasts until its own runs again. No root holds
// its objects but the exception.
static i32 readexn(GcRun *g, swashm_Func *reader, u64 *key)
{
    swashm_Val v[MAXRESULTS] = {};
    i32 n = swashm_exnargs(g->r.store, g->exn, v, MAXRESULTS);
    check(n>=0 && n<=MAXRESULTS, "an uncaught exception's values");
    for (i32 k = 0; k < n; k++) {
        swashm_exnargs(g->r.store, g->exn, v, MAXRESULTS);
        key[k] = foldable(&g->r, v[k]) ?
                 foldon(g, g->r.side, reader, v[k].as.ref) :
                 valkey(&g->r, v[k]);
    }
    return n;
}

// Collect and verify run g's heap; its live bytes into g->live. Every
// run but the reference, P, first collects its young generation alone,
// in stress mode so that the verifier checks the remembered set before
// it (see the header). Dead exceptions go before the major, as in
// gcmajor: a run that has had one has freed what they held.
static void gccheck(GcRun *g, b32 reference)
{
    if (!reference) {
        stress(g->stress ? g->stress : 2);
        swashm_TestGc m = swashm_testgcminor(g->r.store);
        stress(0);
        check(!!m.verified, "the GC heap failed to verify after a minor");
    }
    stress(g->stress);
    swashm_testcollect(g->r.store);
    swashm_TestGc t = swashm_testgc(g->r.store);
    stress(0);
    check(!!t.verified, "the GC heap failed to verify");
    check(t.livebytes>=0 && t.livebytes<=t.extent, "live bytes");
    g->live = t.livebytes;
}

// Run g's call or instantiation ended in res: a resumable stop is
// abandoned, D's viewed first (smith_debug.cpp).
static void letgo(GcRun *g, swashm_Result res)
{
    b32 dbg = &g->r == dfz.run;
    if (dbg && res.resumable) {
        dstopped(&g->r, res);
    }
    if (res.resumable) {
        swashm_abandon(g->r.x);
    }
    if (dbg) {
        didle(&g->r);
    }
}

// Root the k-th of some words that the compared runs have alike, v[i] in
// run cmp[i], if the reader takes it and there is room for more.
static void rootword(GcRun **cmp, i32 ncmp, swashm_Val *v)
{
    i32 n = cmp[0]->nroots;
    if (!foldable(&cmp[0]->r, v[0]) || n==MAXROOTS) {
        return;
    }
    for (i32 i = 0; i < ncmp; i++) {
        i32 root = swashm_root(cmp[i]->r.store, v[i].as.ref);
        check(root >= 1, "a result word cannot be rooted");
        cmp[i]->roots[n] = root;
        cmp[i]->nroots   = n + 1;
    }
}

// The reader as run g has it, or 0
static swashm_Func *readerof(GcRun *g, i32 fold)
{
    return fold>=0 && fold<MAXEXPORTS ? g->r.funcs[fold] : 0;
}

// M13: one array made between calls in run g, on a swashm_Call with only
// its exec set, the exec idle; its fuel as it was. 0 when it ran out of
// room (H's small cage).
static b32 betweencalls(GcRun *g, i32 call)
{
    Host *h = &g->r.host;
    if (!h->natypes) {
        return 1;
    }
    swashm_Call c = {};
    c.exec = g->r.x;
    i64 fuel = swashm_fuel(c.exec);
    swashm_setfuel(c.exec, CALLFUEL);
    u64 bits = mix64(0x1313, (u64)call);
    i32 t    = (i32)((bits >> 8) % (u64)h->natypes);
    i64 n    = (i64)((bits >> 16) % 33);
    u64 w    = 0;
    i32 s    = hostarray(h, &c, t, n, bits, &w);
    swashm_setfuel(c.exec, fuel);
    check(s != SWASHM_OUTOFFUEL, "newarray between calls ran out of fuel");
    return s != SWASHM_OOM;
}

// The reader's fold of a numeric array (smith_gc.cpp's genfold) from its
// view: ((GC index + 1) << 40 + len) * 31, plus element 0 as an i64 (a
// packed or 32-bit one zero-extended, a v128 as 0x128).
static u64 viewfold(i32 gc, swashm_Type elem, swashm_ArrayView v)
{
    u64 e = 0;
    if (v.len && elem==SWASHM_V128) {
        e = 0x128;
    } else if (v.len) {                         // host byte order
        u8 b1; unsigned short b2; u32 b4;
        switch (v.size) {
        case 1: memcpy(&b1, v.data, 1); e = b1; break;
        case 2: memcpy(&b2, v.data, 2); e = b2; break;
        case 4: memcpy(&b4, v.data, 4); e = b4; break;
        case 8: memcpy(&e,  v.data, 8);         break;
        }
    }
    return ((((u64)(gc + 1))<<40) + (u64)v.len)*31 + e;
}

// M13: run g's kept host arrays, checked against their records and the
// reader, into key, two words per ring slot (fold, bytes hash), for the
// runs to agree.
static void keptcheck(GcRun *g, swashm_Func *reader, u64 *key)
{
    Host *h = &g->r.host;
    for (i32 k = 0; k < HOSTKEPT; k++) {
        HostArray *a = h->kept + k;
        key[2*k] = key[2*k+1] = 0;
        if (!a->root) {
            continue;
        }
        ArrayType *at = h->atypes + a->type;
        i32        sz = elemsize(at->info.elem);
        u64        w  = swashm_rootget(h->store, a->root);
        check(swashm_gckind(h->store, w) == SWASHM_GC_ARRAY,
              "a kept host array is no array");
        swashm_ArrayView v = swashm_arrayview(h->store, w);
        checkview(h, v, w);
        u64 hash = 0x13;
        if (sz) {
            check(v.data && v.len==a->len && v.size==sz &&
                  v.mut==at->info.mut, "a kept host array's view");
            u8 *p = (u8 *)v.data;
            for (i64 i = 0; i < v.len*v.size; i++) {
                check(v.mut || !p[i], "an immutable host array changed");
                hash = mix64(hash, p[i]);
            }
        } else {
            check(!v.data, "a view of a reference array");
        }
        u64 f = fold(g, reader, w);
        if (sz && reader) {
            v = swashm_arrayview(h->store, swashm_rootget(h->store, a->root));
            u64 want = viewfold(at->gc, at->info.elem, v);
            if (f != want) {
                fprintf(stderr, "fuzz_gc: host array %d (type %d, len %lld) "
                        "folds to %llx, its view to %llx\n", k, at->gc,
                        (long long)a->len, (unsigned long long)f,
                        (unsigned long long)want);
                __builtin_trap();
            }
        }
        key[2*k]   = f;
        key[2*k+1] = hash;
    }
}

extern "C" int LLVMFuzzerTestOneInput(u8 const *data, uz size)
{
    fuzzname = "fuzz_gc";
    if (size > 1<<16) {
        return 0;
    }
    Arena a     = inputarena();
    iz    len   = (iz)size;
    u8   *input = alloc<u8>(&a, len + 1);
    if (len) memcpy(input, data, size);

    SmithConfig cfg = {};
    cfg.features = GCFEATURES;
    Smith          sm = smith(&a, input, len, cfg);
    Stream         st = newstream(input, len, sm.used);
    swashm_Module *mp = loadsmithf(&a, sm.wasm, sm.len, 1, SWASHM_F_GC);
    swashm_Module *mo = loadsmithf(&a, sm.wasm, sm.len, 0, SWASHM_F_GC);
    swashm_Module *mw = loadsmithf(&a, sm.twin, sm.twinlen, 0, SWASHM_F_GC);
    check(swashm_testframes(mp) == swashm_testframes(mo),
          "plain and optimized frames differ");

    static long long slices[] = {0, 1, 2, 3, 7, 64, 1000, 1<<16};
    M13   m13   = m13of(input, len);    // these consume nothing from st
    Stops stops = stopsof(input, len);
    RunConfig rc = {};
    rc.sameexec  = below(&st, 2);
    rc.fuel      = CALLFUEL;
    rc.sidefuel  = SIDEFUEL;
    rc.collect   = below(&st, 2);
    rc.gc        = 1;
    rc.hostarrays = m13.hostarrays;
    rc.gcyoung    = stops.young ? YOUNG : 0;
    rc.drops      = dropsof(input, len, sm.features, 5);
    rc.exec.stack = STACK;
    rc.side.stack = STACK;
    RunConfig rs = rc;
    rs.yields     = 1;
    rs.exec.slice = slices[below(&st, countof(slices))];
    rs.fuel       = 0;              // the slicer hands it out
    RunConfig rw = rc;
    rw.fuel      = TWINSCALE*CALLFUEL;
    rw.sidefuel  = TWINSCALE*SIDEFUEL;
    rw.exec.stack = 2*STACK;        // the twin's frames are larger
    rw.side.stack = 2*STACK;

    Stream hs = newstream(input, len, len);     // S's host interrupts
    hs.rng ^= drawbits(&st, 8);
    Slicer sl = {};
    sl.s            = &st;
    sl.budget       = CALLFUEL;
    sl.interruptpct = below(&st, 4) * 15;
    sl.collect      = stops.s;
    sl.fine         = stops.s ? FINE : 0;

    // regionblock has four blocks, for P, O, T and S, and sizedblock a
    // fifth, Y's, a sixth, H's (M13), and a seventh, D's; W's is its own
    static GcRun p, o, s, t, w, y, h, d;
    static Cage  cage;              // H's hook (M13)
    GcRun *runs[] = {&p, &o, &s, &t, &w, &y, &h, &d};
    static_assert(countof(runs) == NRUNS);
    for (i32 i = 0; i < countof(runs); i++) {
        *runs[i] = GcRun{};
    }
    t.stress = stresslevel(input, len);
    t.what   = "stress mode";
    y.what   = "another young generation";
    s.what   = "collecting at S's stops";
    d.what   = "collecting at D's stops";
    b32 hasS = !rc.sameexec;
    check(setup(&p.r, regionblock(0), mp, &rc)==SETUP_OK, "setup failed: P");
    check(setup(&o.r, regionblock(1), mo, &rc)==SETUP_OK, "setup failed: O");
    RunConfig rt = rc;
    rt.yields    = 1;
    stress(t.stress);
    i32 ts = setup(&t.r, regionblock(2), mo, &rt);
    stress(0);
    check(ts == SETUP_OK, "setup failed: T");
    RunConfig ry = rt;
    ry.gcyoung   = stops.young ? 0 : YOUNG;
    check(setup(&y.r, sizedblock(4, REGION), mo, &ry)==SETUP_OK,
          "setup failed: Y");
    static u8 *wblock;
    if (!wblock) {
        wblock = (u8 *)malloc((uz)REGION);
        check(!!wblock, "out of memory");
    }
    check(setup(&w.r, wblock, mw, &rw)==SETUP_OK, "setup failed: W");
    b32 hasH = m13.hooked;
    if (hasH) {
        RunConfig rh = rt;
        rh.gcmax     = m13.gcmax;
        rh.cage      = &cage;
        cage.limit   = (iz)m13.limit;     // below 2^32: see m13of
        cage.refuse  = m13.refuse;
        cage.reserves = cage.releases = 0;
        check(setup(&h.r, sizedblock(5, REGION), mo, &rh)==SETUP_OK,
              "setup failed: H");
    }
    b32 hasD = !hasH;
    if (hasD) {
        swashm_Module *md = loadsmithf(&a, sm.wasm, sm.len, 0, SWASHM_F_GC,
                                       SWASHM_LOAD_DEBUG);
        check(swashm_testframes(mp) == swashm_testframes(md),
              "plain and debug frames differ");
        RunConfig rd = rt;
        rd.debughook = dhook;
        rd.debugctx  = &dfz;
        wasmlen      = sm.len;
        dstart(&d.r, input, len, DEVENTS, stops.d);
        check(setup(&d.r, sizedblock(6, REGION), md, &rd)==SETUP_OK,
              "setup failed: D");
    }
    if (hasS) {
        check(setup(&s.r, regionblock(3), mo, &rs)==SETUP_OK,
              "setup failed: S");
        if (sl.interruptpct) {
            s.r.host.interrupts = &hs;
        }
    }

    Exports e  = exportsof(mo);
    Exports ew = exportsof(mw);
    check(e.n==ew.n && ew.count>=0, "the twin's exports differ");

    // Instantiation
    p.r.init = settle(&p.r, p.r.init);
    o.r.init = settle(&o.r, o.r.init);
    stress(t.stress);
    t.r.init = settle(&t.r, t.r.init);
    stress(0);
    w.r.init = settle(&w.r, w.r.init);
    y.r.init = settle(&y.r, y.r.init);
    if (hasH) {
        h.r.init = settle(&h.r, h.r.init);
    }
    Outcome op = outcome(&p.r, p.r.init, 0, 0);
    Outcome oo = outcome(&o.r, o.r.init, 0, 0);
    Outcome ot = outcome(&t.r, t.r.init, 0, 0);
    Outcome ow = outcome(&w.r, w.r.init, 0, 0);
    Outcome oy = outcome(&y.r, y.r.init, 0, 0);
    if (!sameoutcome(&op, &oo) || op.fuel!=oo.fuel) {
        differ("plain and optimized instantiations differ", &op, &oo, -1);
    }
    b32 ttrack = ttracks(&o, &oo, &t, &ot, -1);    // T still compared
    b32 ytrack = ttracks(&o, &oo, &y, &oy, -1);    // Y likewise
    b32 dtrack = 0;                                 // D, by dtracks
    if (hasD) {
        d.r.init   = dsettle(&d.r, d.r.init);
        Outcome od = outcome(&d.r, d.r.init, 0, 0);
        dtrack     = dtracks(&o, &oo, &d, &od, -1);
    }
    b32 htrack = 0;                                 // H (M13) as T
    if (hasH) {
        Outcome oh = outcome(&h.r, h.r.init, 0, 0);
        htrack = htracks(&o, &oo, &h, &oh, -1);
    }
    b32 wtrack = wtracks(&o.r, &oo);
    if (wtrack) {
        ow.fuel = oo.fuel;
        if (!sameoutcome(&oo, &ow)) {
            differ("the module and its twin instantiate unlike", &oo, &ow,
                   -1);
        } else if (oo.status == SWASHM_OK) {
            i64 consumed = CALLFUEL - oo.fuel + o.r.host.sidefuel -
                           o.r.host.charged;
            i64 throws   = (i64)twinthrows(&w.r, &ew) + w.r.host.throws;
            checkcount((i64)twincount(&w.r, &ew), consumed, throws, -1);
        }
    }
    b32 strack = hasS;
    if (hasS) {
        sl.given = 0;
        sl.last  = 0;
        sl.left  = sl.fine;
        sl.burst = BURST;
        s.r.init = drive(&sl, &s.r, s.r.init);
        Outcome os = outcome(&s.r, s.r.init, 0, 0);
        s.r.inst = s.r.init.instance ? s.r.init.instance : s.r.inst;
        i64 co = CALLFUEL - oo.fuel + o.r.host.sidefuel;
        i64 cs = sl.given - os.fuel + s.r.host.sidefuel;
        co += unpaid(&o.r, &oo);
        cs += unpaid(&s.r, &os);
        if (sl.collect) {
            strack = ttracks(&o, &oo, &s, &os, -1);
        } else if (!sameoutcome(&oo, &os) || co!=cs) {
            differ("unsliced and sliced instantiations differ", &oo, &os,
                   -1);
        }
    }
    GcRun *cmp[NRUNS];
    i32    ncmp = 0;
    for (i32 i = 0; i < countof(runs); i++) {
        GcRun *g = runs[i];
        if ((g==&s && !hasS) || g->r.store==0) {
            continue;
        }
        letgo(g, g->r.init);
        gccheck(g, g==&p);
        ready(&g->r);
    }
    ncmp = 0;
    cmp[ncmp++] = &p;
    cmp[ncmp++] = &o;
    if (strack) cmp[ncmp++] = &s;
    if (ttrack) cmp[ncmp++] = &t;
    if (wtrack) cmp[ncmp++] = &w;
    if (ytrack) cmp[ncmp++] = &y;
    if (htrack) cmp[ncmp++] = &h;
    if (dtrack) cmp[ncmp++] = &d;
    for (i32 i = 1; i < ncmp; i++) {
        check(cmp[i]->live == p.live, "live bytes differ after instantiate");
    }

    b32 live = swashm_instancestate(o.r.inst)==SWASHM_READY && e.n;
    i32 ncalls = live ? 1 + below(&st, MAXCALLS) : 0;
    i64 tfuel  = sm.features&SMITH_MORE ? TFUELMORE : TFUEL;
    // In the order of runs, whether each is still compared, 0 for always
    b32 *track[] = {0, 0, &strack, &ttrack, &wtrack, &ytrack, &htrack,
                    &dtrack};
    static_assert(countof(track) == NRUNS);
    for (i32 call = 0; call < ncalls; call++) {
        // What calls may pass. The oldest array that the host keeps goes,
        // so that what was made since moves at the next collection, which
        // in S is the one at the call's entry, over its arguments
        for (i32 i = 0; (sm.features&SMITH_RECFUNCS) && i<NRUNS; i++) {
            GcRun *g = runs[i];
            if (track[i] && !*track[i]) {
                continue;
            }
            g->r.host.give  = g->roots;
            g->r.host.ngive = g->nroots;
            if (!betweencalls(g, ~call)) {
                check(g == &h, "newarray before a call found no room");
                htrack = 0;
            }
        }
        // A function with a (ref $g) param needs an object that fits, which
        // every run has or none
        Args args = genargs(&st, &e);
        for (i32 i = 1; i<4 && !canstart(&p.r, &e, &args); i++) {
            args = genargs(&st, &e);
        }
        if (!canstart(&p.r, &e, &args)) {
            continue;
        }
        i32 nres = e.sig[args.func].nresults;
        Outcome       oc[NRUNS] = {};
        swashm_Result rr[NRUNS] = {};
        swashm_Val    vals[NRUNS][MAXRESULTS] = {};
        i64           consumed[NRUNS] = {};
        i64           throws[NRUNS]   = {};
        i64           charged[NRUNS]  = {};
        u64           before = twincount(&w.r, &ew);
        u64           thrown = twinthrows(&w.r, &ew);
        for (i32 i = 0; i < countof(runs); i++) {
            GcRun *g = runs[i];
            Run   *r = &g->r;
            if (track[i] && !*track[i]) {
                continue;
            }
            Exports *ex   = g==&w ? &ew : &e;
            i64      fuel = g==&w ? (i64)TWINSCALE*CALLFUEL :
                            g==&s ? (i64)0 : (i64)CALLFUEL;
            if (g == &t) {
                fuel = tfuel<fuel ? tfuel : fuel;
            }
            check(canstart(r, ex, &args), "a run has no object to pass");
            arm(r, ex, fuel, g==&w ? (i64)TWINSCALE*SIDEFUEL : SIDEFUEL);
            i64 side = r->host.sidefuel;
            i64 thr  = r->host.throws;
            i64 chg  = r->host.charged;
            r->host.nestedstop = 0;
            stress(g->stress);
            if (g == &s) {
                startslices(&sl, r);
                rr[i] = drive(&sl, r, startcall(r, ex, &args, vals[i]));
            } else if (g == &d) {
                dfz.faulted = 0;
                dfz.call    = call;
                rr[i] = dsettle(r, startcall(r, ex, &args, vals[i]));
            } else {
                rr[i] = settle(r, startcall(r, ex, &args, vals[i]));
            }
            stress(0);
            g->exn = rr[i].exn;
            oc[i]  = outcome(r, rr[i], vals[i], nres);
            i64 given   = g==&s ? sl.given : fuel;
            consumed[i] = given - oc[i].fuel + r->host.sidefuel - side;
            charged[i]  = r->host.charged - chg;
            checksteps(r, consumed[i]);
            consumed[i] += unpaid(r, oc+i);
            throws[i]   = r->host.throws - thr;
            tfuel      -= g==&t ? fuel - oc[i].fuel : 0;
        }
        if (!sameoutcome(oc+0, oc+1) || oc[0].fuel!=oc[1].fuel) {
            differ("plain and optimized calls differ", oc+0, oc+1, call);
        }
        if (strack) {
            if (sl.collect) {
                strack = ttracks(&o, oc+1, &s, oc+2, call);
            } else if (!sameoutcome(oc+1, oc+2) || consumed[1]!=consumed[2]) {
                fprintf(stderr, "fuzz_gc: consumed %lld unsliced, %lld "
                        "sliced\n", (long long)consumed[1],
                        (long long)consumed[2]);
                differ("unsliced and sliced calls differ", oc+1, oc+2, call);
            }
        }
        if (ttrack) {
            ttrack = ttracks(&o, oc+1, &t, oc+3, call);
        }
        if (ytrack) {
            ytrack = ttracks(&o, oc+1, &y, oc+5, call);
        }
        if (dtrack) {
            dtrack = dtracks(&o, oc+1, &d, oc+7, call);
        }
        if (htrack) {
            htrack = htracks(&o, oc+1, &h, oc+6, call);
        }
        if (wtrack && (wtrack = wtracks(&o.r, oc+1))) {
            oc[4].fuel = oc[1].fuel;
            if (!sameoutcome(oc+1, oc+4)) {
                differ("the module and its twin call unlike", oc+1, oc+4,
                       call);
            } else if (oc[1].status == SWASHM_OK) {
                i64 delta = (i64)(twincount(&w.r, &ew) - before);
                i64 thr   = (i64)(twinthrows(&w.r, &ew) - thrown) + throws[4];
                checkcount(delta, consumed[1]-charged[1], thr, call);
            }
        }

        // The compared runs, their results rooted, then read
        ncmp = 0;
        cmp[ncmp++] = &p;
        cmp[ncmp++] = &o;
        if (strack) cmp[ncmp++] = &s;
        if (ttrack) cmp[ncmp++] = &t;
        if (wtrack) cmp[ncmp++] = &w;
        if (ytrack) cmp[ncmp++] = &y;
        if (htrack) cmp[ncmp++] = &h;
        if (dtrack) cmp[ncmp++] = &d;
        i32 idx[NRUNS];
        for (i32 i = 0; i < ncmp; i++) {
            for (idx[i] = 0; runs[idx[i]] != cmp[i]; idx[i]++) {}
        }
        for (i32 k = 0; rr[0].status==SWASHM_OK && k<nres; k++) {
            swashm_Val v[NRUNS];
            for (i32 i = 0; i < ncmp; i++) {
                v[i] = vals[idx[i]][k];
            }
            rootword(cmp, ncmp, v);
        }
        b32 uncaught = rr[0].status == SWASHM_EXCEPTION;
        i32 nexn     = 0;           // its values, unrooted until the
        u64 xkey[MAXRESULTS] = {};  //   collections below are over
        for (i32 i = 0; uncaught && i<ncmp; i++) {
            u64 key[MAXRESULTS] = {};
            nexn = readexn(cmp[i], readerof(cmp[i], sm.fold), key);
            if (i == 0) {
                memcpy(xkey, key, sizeof(key));
            }
            check(!memcmp(xkey, key, sizeof(key)),
                  "an uncaught exception's values differ");
        }
        for (i32 i = 0; i < ncmp; i++) {
            letgo(cmp[i], rr[idx[i]]);
        }
        // M13: an array made between calls in each, the execs idle, before
        // the collection; H no longer compared once it found no room
        for (i32 i = 0; i < ncmp; i++) {
            if (!betweencalls(cmp[i], call)) {
                check(cmp[i] == &h, "newarray between calls found no room");
                htrack = 0;
                cmp[i--] = cmp[--ncmp];
            }
        }
        for (i32 i = 0; i < ncmp; i++) {
            gccheck(cmp[i], cmp[i]==&p);
        }
        for (i32 i = 0; uncaught && i<ncmp; i++) {
            u64 key[MAXRESULTS] = {};
            readexn(cmp[i], readerof(cmp[i], sm.fold), key);
            check(!memcmp(xkey, key, sizeof(key)),
                  "a collection changed an uncaught exception's values");
        }
        for (i32 k = 0; k < nexn; k++) {
            swashm_Val v[NRUNS];
            for (i32 i = 0; i < ncmp; i++) {
                swashm_Val x[MAXRESULTS] = {};
                swashm_exnargs(cmp[i]->r.store, cmp[i]->exn, x, MAXRESULTS);
                v[i] = x[k];
            }
            rootword(cmp, ncmp, v);
        }
        for (i32 i = 1; i < ncmp; i++) {
            if (cmp[i]->live != p.live) {
                fprintf(stderr, "fuzz_gc: live bytes %lld and %lld after "
                        "call %d\n", (long long)p.live,
                        (long long)cmp[i]->live, call);
                __builtin_trap();
            }
        }
        // Every root, old and new, read in every compared run; runs that
        // stopped being compared keep their roots unread
        for (i32 k = 0; k < p.nroots; k++) {
            u64 want = 0;
            for (i32 i = 0; i < ncmp; i++) {
                GcRun *g = cmp[i];
                if (g->nroots <= k) {
                    continue;
                }
                u64 word = swashm_rootget(g->r.store, g->roots[k]);
                i32 kind = swashm_gckind(g->r.store, word);
                check(kind >= SWASHM_GC_NULL, "a root names no GC value");
                u64 v = fold(g, readerof(g, sm.fold), word);
                if (i == 0) {
                    want = v;
                } else if (v != want) {
                    fprintf(stderr, "fuzz_gc: root %d reads %llx, then "
                            "%llx, after call %d\n", k,
                            (unsigned long long)want,
                            (unsigned long long)v, call);
                    __builtin_trap();
                }
            }
        }

        // M13: the kept host arrays, alike in every compared run
        if (p.r.host.natypes) {
            u64 want[2*HOSTKEPT], got[2*HOSTKEPT];
            for (i32 i = 0; i < ncmp; i++) {
                GcRun *g = cmp[i];
                check(g->r.host.made == p.r.host.made,
                      "runs made other numbers of host arrays");
                keptcheck(g, readerof(g, sm.fold), i ? got : want);
                if (i && memcmp(want, got, sizeof(want))) {
                    fprintf(stderr, "fuzz_gc: host arrays read otherwise "
                            "after call %d\n", call);
                    __builtin_trap();
                }
            }
        }

        swashm_Size ne = swashm_exportcount(mo);
        for (swashm_Size i = 0; i < ne; i++) {
            u64 kp = globalkey(&p.r, i);
            for (i32 j = 1; j < ncmp; j++) {
                if (cmp[j] != &w) {
                    check(kp == globalkey(&cmp[j]->r, i), "globals differ");
                }
            }
        }
    }
    u64 hp = statehash(&p.r);
    check(hp==statehash(&o.r) && (!strack || hp==statehash(&s.r)) &&
          (!ttrack || hp==statehash(&t.r)) &&
          (!ytrack || hp==statehash(&y.r)) &&
          (!dtrack || hp==statehash(&d.r)) &&
          (!htrack || hp==statehash(&h.r)), "states differ");
    if (hasH) {
        swashm_release(h.r.store);  // the cage back to the hook
        check(!cage.block && cage.reserves==cage.releases,
              "the hooked cage wasn't released");
    }
    return 0;
}
