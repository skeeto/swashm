// fuzz_gc.cpp: GC and the GC heap (§9.5, §11.8)
//
// Input: smith's bytes (fuzz/smith.cpp) with every 3.0 feature but the
// peer, SMITH_M11 included (smith_gc.cpp), then the harness's: whether
// reentry uses the caller's exec, whether host functions collect, the
// sliced run's slice and interrupt rate, and the calls. The peer is
// left out since its module loads without SWASHM_F_GC, and a store
// takes modules of one kind (§11.8): with the lead byte's bit 7 clear
// smith makes a module without GC, which still loads and runs as one.
// The module and its twin load with
// SWASHM_F_GC, the module plainly and optimized, and up to six runs
// follow, each in its own store, reentering on a side exec:
//   P  plain, each of instantiation and the calls under CALLFUEL;
//   O  optimized, the same;
//   S  optimized and sliced, as fuzz_resume's B: yields that stop,
//      interrupts, and CALLFUEL in pieces at each OUTOFFUEL stop, so
//      that stops land on allocations and the collections they run,
//      and resume from them; only when reentry uses the side exec,
//      since a nested stop on the caller's exec cannot resume (§2.2);
//      an interrupt at a host function's rethrow may end S for good
//      (fuzz_eh's sgone), after which P, O and T alone go on;
//   T  optimized under stress mode (swashm_Test.gcstress: every
//      allocation that can collect does, the heap verified before and
//      after each collection), the hook set around T's own work alone;
//      M12: the mode rotates by input (a hash of its bytes, so the
//      stream's draws are M11's): 1, a major collection each time; 2, a
//      minor one; 3, a minor one with every write barrier overflowing
//      the store buffer, so each minor walks the old generation;
//   W  the twin, optimized, with TWINSCALE times the fuel;
//   Y  M12: optimized with a 4 KiB young generation
//      (swashm_Config.gcyoung), so minor collections run every few
//      dozen allocations, between the stores into old objects, globals
//      and tables that smith_gc.cpp makes.
// For half the inputs every host function collects on entry, both
// heaps, the GC heap through swashm_testgc (smith.cpp's maybecollect
// with Host.gc), while Wasm frames below it hold references.
// Oracles, each a trap after a message on stderr:
//   - P, O and S end each instantiation and call alike: status, trap
//     code, need, results (GC words by smith.cpp's gcwordkey: null, i31
//     and host words exactly, objects as one key), uncaught exceptions;
//     P and O with the same fuel left, S with the same fuel consumed;
//   - T and Y each end each alike too while neither it nor O ran out of
//     fuel (its collections, so its debt, differ: §11.8), and stop being
//     compared once either did, or they differ only in that, or a
//     nested call stopped in either (fuzz_eh's tracks: the host's
//     reentry hands the side what fuel the caller has left, so with
//     other debt it may stop elsewhere, and the module's state differ
//     while the outer call ends alike);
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
//   - after instantiation and each call, every run's heap is collected
//     and verified (swashm_testgc), and the live bytes left are the
//     same in every run compared: the live set is the reachable set,
//     whatever the run's history of collections and stops. M12: every
//     run but P first collects its young generation alone
//     (swashm_testgcminor) in stress mode, so the heap verifier runs
//     before it, while old objects, globals, tables and payloads may
//     hold young words: it checks the remembered set's invariant (every
//     such word logged or remembered), and after it, that nothing is
//     young. P collects with majors alone, so a minor that freed a
//     reachable object leaves its run fewer live bytes than P's, and
//     its roots unreadable;
//   - the same globals after each call, and the same hash of memory,
//     globals and tables at the end.
// Seeds: fuzz/corpus/fuzz_gc's have the lead byte's bit 7 (M11) set.
// Owner: M11 tests; M12's runs and oracles, M12 tests.
//
// This is free and unencumbered software released into the public domain.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../swashm.h"
#include "../swashm_test.h"
#include "smith.cpp"

enum : u32 {
    GCFEATURES = (SMITH_M6 & ~SMITH_PEER) | SMITH_M7 | SMITH_M8 | SMITH_M9 |
                 SMITH_M10 | SMITH_M11,
};

enum {
    MAXROOTS = 16,                  // results kept rooted per run
    YOUNG    = 4096,                // Y's swashm_Config.gcyoung (M12)
};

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

struct GcRun {
    Run  r;
    i32  stress;                    // T's stress mode, else 0
    i32  roots[MAXROOTS];           // swashm_root's, 0 for none
    i32  nroots;
    i64  live;                      // the latest collection's livebytes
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
// While it does, the two must end alike. Y, with its small young
// generation (M12), likewise.
static b32 ttracks(GcRun *o, Outcome *oo, GcRun *t, Outcome *ot, i32 call)
{
    if (isstop(oo->status) || isstop(ot->status) ||
        o->r.host.nestedstop || t->r.host.nestedstop) {
        return 0;
    } else if (!sameoutcome(oo, ot)) {
        b32 young = !t->stress;
        differ(call<0 ? (young ? "a small young generation changed an "
                                 "instantiation"
                               : "stress mode changed an instantiation") :
                        (young ? "a small young generation changed a call"
                               : "stress mode changed a call"),
               oo, ot, call);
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
static b32 foldable(swashm_Val v)
{
    u64 w = v.as.ref;
    if (isgcval(v.type)) {
        return 1;
    }
    return (v.type & 0xff)==SWASHM_EXTERNREF && w && (w & 3)!=2;
}

// The reader's fold of word w in run g, or a key for a failed read
static u64 fold(GcRun *g, swashm_Func *reader, u64 w)
{
    Run *r = &g->r;
    if (!reader) {
        return 0;
    }
    swashm_Val arg = {SWASHM_ANYREF, {}};
    swashm_Val res = {};
    arg.as.ref = w;
    i64 fuel = swashm_fuel(r->x);
    swashm_setfuel(r->x, CALLFUEL);
    stress(g->stress);
    swashm_Result s = swashm_call(r->x, reader, &arg, 1, &res, 1);
    while (s.status==SWASHM_INTERRUPTED && s.resumable) {
        // An interrupt S's call ended before taking (the slicer's or a
        // host function's, with no refill after it) stops the reader
        // at its first refill, as swashm_interrupt documents: take it,
        // as drive does, and read on.
        rethrowstop(r->x, s);
        s = swashm_resume(r->x);
    }
    stress(0);
    if (s.resumable) {
        swashm_abandon(r->x);
    }
    swashm_setfuel(r->x, fuel);
    return s.status==SWASHM_OK ? (u64)res.as.i64 : 0xdead0000u + (u64)s.status;
}

// Collect and verify run g's heap; its live bytes into g->live. Every
// run but the reference, P, first collects its young generation alone,
// in stress mode so that the verifier checks the remembered set before
// it (see the header).
static void gccheck(GcRun *g, b32 reference)
{
    if (!reference) {
        stress(g->stress ? g->stress : 2);
        swashm_TestGc m = swashm_testgcminor(g->r.store);
        stress(0);
        check(!!m.verified, "the GC heap failed to verify after a minor");
    }
    stress(g->stress);
    swashm_TestGc t = swashm_testgc(g->r.store);
    stress(0);
    check(!!t.verified, "the GC heap failed to verify");
    check(t.livebytes>=0 && t.livebytes<=t.extent, "live bytes");
    g->live = t.livebytes;
}

// The reader as run g has it, or 0
static swashm_Func *readerof(GcRun *g, i32 fold)
{
    return fold>=0 && fold<MAXEXPORTS ? g->r.funcs[fold] : 0;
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

    static long long slices[] = {0, 1, 2, 3, 7, 64, 1000, 1<<16};
    RunConfig rc = {};
    rc.sameexec  = below(&st, 2);
    rc.fuel      = CALLFUEL;
    rc.sidefuel  = SIDEFUEL;
    rc.collect   = below(&st, 2);
    rc.gc        = 1;
    RunConfig rs = rc;
    rs.yields     = 1;
    rs.exec.slice = slices[below(&st, countof(slices))];
    rs.fuel       = 0;              // the slicer hands it out
    RunConfig rw = rc;
    rw.fuel      = TWINSCALE*CALLFUEL;
    rw.sidefuel  = TWINSCALE*SIDEFUEL;

    Stream hs = newstream(input, len, len);     // S's host interrupts
    hs.rng ^= drawbits(&st, 8);
    Slicer sl = {};
    sl.s            = &st;
    sl.budget       = CALLFUEL;
    sl.interruptpct = below(&st, 4) * 15;

    // regionblock has four blocks, for P, O, T and S, and sizedblock a
    // fifth, Y's; W's is its own
    static GcRun p, o, s, t, w, y;
    GcRun *runs[] = {&p, &o, &s, &t, &w, &y};
    for (i32 i = 0; i < countof(runs); i++) {
        *runs[i] = GcRun{};
    }
    t.stress = stresslevel(input, len);
    b32 hasS = !rc.sameexec;
    check(setup(&p.r, regionblock(0), mp, &rc)==SETUP_OK, "setup failed: P");
    check(setup(&o.r, regionblock(1), mo, &rc)==SETUP_OK, "setup failed: O");
    stress(t.stress);
    i32 ts = setup(&t.r, regionblock(2), mo, &rc);
    stress(0);
    check(ts == SETUP_OK, "setup failed: T");
    RunConfig ry = rc;
    ry.gcyoung   = YOUNG;
    check(setup(&y.r, sizedblock(4, REGION), mo, &ry)==SETUP_OK,
          "setup failed: Y");
    static u8 *wblock;
    if (!wblock) {
        wblock = (u8 *)malloc((uz)REGION);
        check(!!wblock, "out of memory");
    }
    check(setup(&w.r, wblock, mw, &rw)==SETUP_OK, "setup failed: W");
    if (hasS) {
        check(setup(&s.r, regionblock(3), mo, &rs)==SETUP_OK,
              "setup failed: S");
        if (sl.interruptpct) {
            s.r.host.interrupts = &hs;
        }
        s.r.host.slicer = &sl;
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
        s.r.init = drive(&sl, &s.r, s.r.init);
        Outcome os = outcome(&s.r, s.r.init, 0, 0);
        s.r.inst = s.r.init.instance ? s.r.init.instance : s.r.inst;
        i64 co = CALLFUEL - oo.fuel + o.r.host.sidefuel;
        i64 cs = sl.given - os.fuel + s.r.host.sidefuel;
        if (os.status==SWASHM_INTERRUPTED && !os.resumable) {
            strack = 0;             // fuzz_eh's sgone
        } else if (!sameoutcome(&oo, &os) || co!=cs) {
            differ("unsliced and sliced instantiations differ", &oo, &os,
                   -1);
        }
    }
    GcRun *cmp[6];
    i32    ncmp = 0;
    for (i32 i = 0; i < countof(runs); i++) {
        GcRun *g = runs[i];
        if ((g==&s && !hasS) || g->r.store==0) {
            continue;
        }
        swashm_Result res = g->r.init;
        if (res.resumable) {
            swashm_abandon(g->r.x);
        }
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
    for (i32 i = 1; i < ncmp; i++) {
        check(cmp[i]->live == p.live, "live bytes differ after instantiate");
    }

    b32 live = swashm_instancestate(o.r.inst)==SWASHM_READY && e.n;
    i32 ncalls = live ? 1 + below(&st, MAXCALLS) : 0;
    for (i32 call = 0; call < ncalls; call++) {
        Args args = genargs(&st, &e);
        i32  nres = e.sig[args.func].nresults;
        Outcome       oc[6] = {};
        swashm_Result rr[6] = {};
        swashm_Val    vals[6][MAXRESULTS] = {};
        i64           consumed[6] = {};
        i64           throws[6]   = {};
        i64           charged[6]  = {};
        u64           before = twincount(&w.r, &ew);
        u64           thrown = twinthrows(&w.r, &ew);
        for (i32 i = 0; i < countof(runs); i++) {
            GcRun *g = runs[i];
            Run   *r = &g->r;
            if ((g==&s && !strack) || (g==&t && !ttrack) ||
                (g==&w && !wtrack) || (g==&y && !ytrack)) {
                continue;
            }
            Exports *ex   = g==&w ? &ew : &e;
            i64      fuel = g==&w ? (i64)TWINSCALE*CALLFUEL :
                            g==&s ? (i64)0 : (i64)CALLFUEL;
            arm(r, ex, fuel, g==&w ? (i64)TWINSCALE*SIDEFUEL : SIDEFUEL);
            i64 side = r->host.sidefuel;
            i64 thr  = r->host.throws;
            i64 chg  = r->host.charged;
            r->host.nestedstop = 0;
            stress(g->stress);
            if (g == &s) {
                startslices(&sl, r);
                rr[i] = drive(&sl, r, startcall(r, ex, &args, vals[i]));
            } else {
                rr[i] = settle(r, startcall(r, ex, &args, vals[i]));
            }
            stress(0);
            oc[i] = outcome(r, rr[i], vals[i], nres);
            i64 given   = g==&s ? sl.given : fuel;
            consumed[i] = given - oc[i].fuel + r->host.sidefuel - side;
            charged[i]  = r->host.charged - chg;
            throws[i]   = r->host.throws - thr;
        }
        if (!sameoutcome(oc+0, oc+1) || oc[0].fuel!=oc[1].fuel) {
            differ("plain and optimized calls differ", oc+0, oc+1, call);
        }
        if (strack) {
            if (rr[2].status==SWASHM_INTERRUPTED && !rr[2].resumable) {
                strack = 0;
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
        i32 idx[6];
        for (i32 i = 0; i < ncmp; i++) {
            idx[i] = cmp[i]==&p ? 0 : cmp[i]==&o ? 1 : cmp[i]==&s ? 2 :
                     cmp[i]==&t ? 3 : cmp[i]==&w ? 4 : 5;
        }
        if (rr[0].status == SWASHM_OK) {
            for (i32 k = 0; k < nres; k++) {
                if (!foldable(vals[0][k]) || p.nroots==MAXROOTS) {
                    continue;
                }
                for (i32 i = 0; i < ncmp; i++) {
                    GcRun *g = cmp[i];
                    i32 root = swashm_root(g->r.store, vals[idx[i]][k].as.ref);
                    check(root >= 1, "a result word cannot be rooted");
                    g->roots[g->nroots] = root;
                }
                i32 n = p.nroots + 1;
                for (i32 i = 0; i < ncmp; i++) {
                    cmp[i]->nroots = n;
                }
            }
        }
        for (i32 i = 0; i < ncmp; i++) {
            GcRun *g = cmp[i];
            if (rr[idx[i]].resumable) {
                swashm_abandon(g->r.x);
            }
            gccheck(g, g==&p);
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
    u64 h = statehash(&p.r);
    check(h==statehash(&o.r) && (!strack || h==statehash(&s.r)) &&
          (!ttrack || h==statehash(&t.r)) && (!ytrack || h==statehash(&y.r)),
          "states differ");
    return 0;
}
