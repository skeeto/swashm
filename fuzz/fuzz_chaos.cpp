// fuzz_chaos.cpp: arbitrary values in live slots (§9.5)
//
// Input: smith's bytes (fuzz/smith.cpp), then the chaos stream: plain or
// optimized translation, the calls, and the scribbles. The module loads
// once and runs in one store with a chaos hook (swashm_testset), which
// the interpreter calls between instructions with the current frame's
// slots. Every few instructions, as the stream says, the hook writes
// a value into a slot: zero, all ones, a small number, a copy of another
// slot, a flipped bit, or 64 random bits. That breaks every type the
// validator proved, so reference words, addresses, counters and indexes
// all go wild. Instantiation runs under CALLFUEL, then up to MAXCALLS
// export calls, each under CALLFUEL, abandoning resumable stops.
// Oracles: no crash or sanitizer report (§9.1: the TCB checks what it
// follows), every status a known one but BADCALL (the harness misuses
// nothing), resumable exactly for a stop, every trap code a known one,
// and fuel never above what was set. Smith's 3.0 features are on
// (config.features: M6's to M10's), so scribbles reach i64 addresses
// and lengths, memory indexes, table64 indexes, typed references and
// exnref handles too (§11.7: each checked on use, never followed).
// With exceptions in the module, every 16th host function call first
// collects the exception heap (smith.cpp's maybecollect, which backs
// off after its first 64 to a bounded number per run), so that
// collections scan the scribbled slots of the frames below it, the
// traced ones through exnget (§11.7: garbage there can only fail the
// check). With M11's GC in the module too (smith_gc.cpp, which then
// leaves the peer out), it loads with SWASHM_F_GC, those collections
// collect the GC heap as well (Host.gc, unverified), so they scan
// scribbled slots, and between calls the harness scribbles on the heap
// itself: from each GC object it can name (the results, the exported
// globals and the table entries), the header's type record and length
// and the fields after it, within the bytes from the object to the
// cage's dead pad, which are all allocated (swashm_TestGc.top; ASan
// builds poison the free part), then forces a collection
// (swashm_testgc), whose verifier may fail. The collector and the
// handlers treat every header-derived value as untrusted (§11.8's
// candidates, I13), so garbage there can only give wrong values. Seeds:
// any bytes; fuzz/corpus/fuzz_chaos's include at least MINUSES with
// the lead byte's bit 7 (GC) set (corpusdigest), so a campaign starts
// with GC modules. Owner: M2 smith; host collections, M10 tests; heap
// scribbles, M11 tests.
//
// This is free and unencumbered software released into the public domain.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../swashm.h"
#include "../swashm_test.h"
#include "smith.cpp"

struct Chaos {
    Stream *s;
    i32     countdown;
    i32     period;
    i64     writes;
};

static void scribble(void *ctx, unsigned long long *slots, int n)
{
    Chaos *c = (Chaos *)ctx;
    if (n<=0 || --c->countdown>0) {
        return;
    }
    c->countdown = 1 + below(c->s, c->period);
    i32 i = below(c->s, n);
    u64 v = 0;
    switch (below(c->s, 6)) {
    case 0: v = 0;                                          break;
    case 1: v = ~0ull;                                      break;
    case 2: v = (u64)below(c->s, 64);                       break;
    case 3: v = slots[below(c->s, n)];                      break;
    case 4: v = slots[i] ^ (1ull << below(c->s, 64));       break;
    case 5: v = drawbits(c->s, 8);                          break;
    }
    slots[i] = v;
    c->writes++;
}

enum {
    GCPAD     = 65536,              // the cage's dead bytes below top
    MAXTARGET = 64,                 // objects named per scribbling
    MAXREACH  = 512,                // bytes scribbled past an object
};

// The objects the harness can name in r: GC words of the call's
// results, exported globals and table entries
struct Targets {
    u64 w[MAXTARGET];
    i32 n;
};

static void addtarget(Targets *t, Run *r, swashm_Val v)
{
    b32 any = (v.type & 0xff)==SWASHM_EXTERNREF || isgcval(v.type);
    if (!any || t->n==MAXTARGET || !v.as.ref) {
        return;
    }
    i32 kind = swashm_gckind(r->store, v.as.ref);
    if (kind==SWASHM_GC_STRUCT || kind==SWASHM_GC_ARRAY) {
        t->w[t->n++] = v.as.ref;
    }
}

static void targets(Targets *t, Run *r, swashm_Val *vals, i32 n)
{
    for (i32 i = 0; i < n; i++) {
        addtarget(t, r, vals[i]);
    }
    swashm_Size ne = swashm_exportcount(r->module);
    for (swashm_Size i = 0; i < ne; i++) {
        swashm_Extern e = swashm_exportat(r->inst, i);
        if (e.kind == SWASHM_EXTERN_GLOBAL) {
            addtarget(t, r, swashm_globalget(e.as.global));
        } else if (e.kind == SWASHM_EXTERN_TABLE) {
            u64 size = swashm_tablesize(e.as.table);
            for (u64 k = 0; k<size && k<SMITH_TABLEELEMS; k++) {
                addtarget(t, r, swashm_tableget(e.as.table, k));
            }
        }
    }
}

// Scribble on the GC heap through the named objects, then collect.
// Each write lands in [top - w, top - GCPAD): the object and the older
// ones above it, all allocated, never the pad or the free part.
static void scribbleheap(Chaos *c, Run *r, swashm_Val *vals, i32 n)
{
    swashm_TestGc g = swashm_testgc(r->store);  // words are current
    if (!g.top || below(c->s, 2)) {
        return;
    }
    Targets t = {};
    targets(&t, r, vals, n);
    i32 writes = t.n ? 1 + below(c->s, 8) : 0;
    for (i32 i = 0; i < writes; i++) {
        u64 w = t.w[below(c->s, t.n)];
        if (w<GCPAD+8 || w>(u64)g.extent) {
            continue;               // no object: gckind lied
        }
        u64 room = w - GCPAD;       // bytes from the object to the pad
        u64 off  = 0;               // the header's record word
        switch (below(c->s, 4)) {
        case 0:  off = 4;                                        break;
        case 1:  off = 8 + 4*(u64)below(c->s, MAXREACH/4);       break;
        default: break;
        }
        if (off+4 > room) {
            continue;
        }
        u32 v = 0;
        switch (below(c->s, 8)) {
        case 0: v = 0;                                           break;
        case 1: v = ~0u;                                         break;
        case 2: v = (u32)below(c->s, 64);                        break;
        case 3: v = 8 * (u32)below(c->s, 32);   // near a record start
                                                                 break;
        case 4: v = (u32)t.w[below(c->s, t.n)]; // another object
                                                                 break;
        case 5: v = (u32)(w + 8*(u64)below(c->s, 16));          break;
        case 6: v = (u32)drawbits(c->s, 32);                     break;
        case 7: {
            u32 old;
            memcpy(&old, g.top - w + off, 4);
            v = old ^ 1u<<below(c->s, 32);
        } break;
        }
        memcpy(g.top - w + off, &v, 4);
        c->writes++;
    }
    swashm_testgc(r->store);        // unverified: it may well fail
}

static void checkresult(swashm_Result r, i64 fuel, Run *run)
{
    checktop(run->x, r);            // a known status, never BADCALL
    if (r.status == SWASHM_TRAP) {
        check(r.trap>=SWASHM_TRAP_UNREACHABLE &&
              r.trap<=SWASHM_TRAP_NULLI31, "unknown trap code");
    }
    i64 left = swashm_fuel(run->x);
    check(left>=0 && left<=fuel, "fuel out of range");
}

extern "C" int LLVMFuzzerTestOneInput(u8 const *data, uz size)
{
    fuzzname = "fuzz_chaos";
    if (size > 1<<16) {
        return 0;
    }
    Arena a     = inputarena();
    iz    len   = (iz)size;
    u8   *input = alloc<u8>(&a, len + 1);
    if (len) memcpy(input, data, size);

    SmithConfig    cfg = {};
    cfg.features = SMITH_M6 | SMITH_M7 | SMITH_M8 | SMITH_M9 | SMITH_M10 |
                   SMITH_M11;
    Smith          sm = smith(&a, input, len, cfg);
    Stream         st = newstream(input, len, sm.used);
    b32            gc = !!(sm.features & SMITH_GC);
    swashm_Module *m  = loadsmithf(&a, sm.wasm, sm.len, below(&st, 2),
                                   gc ? SWASHM_F_GC : 0);
    Exports        e  = exportsof(m);

    static i32 periods[] = {1, 4, 16, 256};
    Chaos chaos = {};
    chaos.s         = &st;
    chaos.period    = periods[below(&st, countof(periods))];
    chaos.countdown = 1 + below(&st, chaos.period);
    swashm_Test t = {};
    t.chaos    = scribble;
    t.chaosctx = &chaos;

    RunConfig rc = {};
    rc.sameexec  = below(&st, 2);
    rc.yields    = below(&st, 2);
    rc.fuel      = CALLFUEL;
    rc.sidefuel  = SIDEFUEL;
    rc.collect   = sm.features & (SMITH_EXCEPTIONS|SMITH_GC) ? 16 : 0;
    rc.gc        = gc ? 2 : 0;
    static Run r;
    swashm_testset(&t);
    check(setup(&r, regionblock(0), m, &rc) == SETUP_OK, "setup failed");
    swashm_Result init = settle(&r, r.init);
    checkresult(init, CALLFUEL, &r);
    if (init.resumable) {
        swashm_abandon(r.x);
    }
    ready(&r);

    if (swashm_instancestate(r.inst)==SWASHM_READY && e.n) {
        i32 ncalls = 1 + below(&st, MAXCALLS);
        for (i32 call = 0; call < ncalls; call++) {
            Args          args = genargs(&st, &e);
            swashm_Val    vals[MAXRESULTS] = {};
            arm(&r, &e, CALLFUEL, SIDEFUEL);
            swashm_Result res = settle(&r, startcall(&r, &e, &args, vals));
            checkresult(res, CALLFUEL, &r);
            if (res.resumable) {
                swashm_abandon(r.x);
            }
            if (gc) {
                i32 n = res.status==SWASHM_OK ? e.sig[args.func].nresults : 0;
                scribbleheap(&chaos, &r, vals, n);
            }
        }
    }
    swashm_testset(0);
    statehash(&r);                  // read everything back
    return 0;
}
