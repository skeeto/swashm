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
// candidates, I13), so garbage there can only give wrong values. M12:
// the hook's values include words near the cage's extent as the latest
// collection left it (the young range's edge: in it, a word a bulk op
// counts young, past it a forged word it must not), and now and then
// the hook scribbles an entry of the store buffer in the cage's pad
// (§11.8: entries are untrusted, checked as slot words). The M16
// review's fix: the values include a forged function word, the address
// of a copy of a host function's object in an exported memory, its fn
// swapped for one that fails the run (forgefunc), which funcword must
// reject wherever the word goes. And once per process, forgefill: an
// array.fill of 9,000 elements, more than the buffer holds, into an old
// array, of a word the hook forges within, at and past the young
// generation's last object, plainly and under stress modes 2 and 3,
// must finish with at most one collection of its own (a word past ext
// never counts young, and after the fill's collect-first minor nothing
// does, so its rerun never collects again). Seeds: any bytes;
// fuzz/corpus/fuzz_chaos's include at least MINUSES with the lead
// byte's bit 7 (GC) set (corpusdigest), so a campaign starts with GC
// modules. Owner: M2 smith; host collections, M10 tests; heap
// scribbles, M11 tests; M12's, M12 tests; forged functions, the M16
// review's fix.
//
// This is free and unencumbered software released into the public domain.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../swashm.h"
#include "../swashm_test.h"
#include "smith.cpp"

enum {
    GCPAD     = 65536,              // the cage's dead bytes below top
    SBCAP     = 8192,               // its store buffer's entries (M12)
    MAXTARGET = 64,                 // objects named per scribbling
    MAXREACH  = 512,                // bytes scribbled past an object
};

struct Chaos {
    Stream *s;
    i32     countdown;
    i32     period;
    i64     writes;
    u8     *top;                    // the cage's top, or 0 (M12)
    u64     extent;                 //   and its extent, at the latest
                                    //   collection
    Run    *run;                    // once set up, for forgefunc,
    u64     funcs[(i64)MAXIMPORTS + MAXEXPORTS];    // its imported and
    i32     nfuncs;                         //   exported functions
};

// A word near the cage's extent: in the young range below it, or past
// it, 0 mod 4 (M12)
static u64 nearext(Chaos *c)
{
    return c->extent - 64 + 4*(u64)below(c->s, 64);
}

// A forged function must never run: forgefunc's image swaps it in.
static int forged(swashm_Call *)
{
    check(0, "a forged function was called");
    return SWASHM_TRAP;
}

// Note the run's functions, imports and exports, for forgefunc.
static void notefuncs(Chaos *c, Run *r)
{
    c->run    = r;
    c->nfuncs = 0;
    for (i32 k = 0; k < r->nimports; k++) {
        if (r->imports[k]) {
            c->funcs[c->nfuncs++] = (u64)(uz)r->imports[k];
        }
    }
    for (i32 k = 0; k < MAXEXPORTS; k++) {
        if (r->funcs[k]) {
            c->funcs[c->nfuncs++] = (u64)(uz)r->funcs[k];
        }
    }
}

// Is w one of the run's functions?
static b32 runfunc(Chaos *c, u64 w)
{
    for (i32 k = 0; w && k<c->nfuncs; k++) {
        if (w == c->funcs[k]) {
            return 1;
        }
    }
    return 0;
}

// A forged function word (the M16 review's fix) for slot *i: an image
// of a function, its first 8 pointer-sized words (the whole object on
// 64-bit hosts, through fn on 32-bit ones), copied into an exported
// memory at an 8-aligned offset, with each of smith's host function
// pointers in it swapped for forged. Its address goes into the slot.
// The function is the one a slot of the frame holds, when one does
// (that slot becomes *i), so the image has the type the code expects
// there, else one of the run's host functions. The bytes match a real
// function's but its fn, so only the store's own membership (funcword)
// tells them apart, wherever the word lands: call_ref, a cast, a table,
// a host function's arguments or results. 0 without a memory or a
// function.
static u64 forgefunc(Chaos *c, u64 *slots, i32 n, i32 *i)
{
    Run *r = c->run;
    if (!r || !r->inst) {
        return 0;
    }
    swashm_Func *f = 0;
    for (i32 k = 0, at = below(c->s, n); k<n && !f; k++) {
        i32 j = (at + k) % n;
        if (runfunc(c, slots[j])) {
            f  = (swashm_Func *)(uz)slots[j];
            *i = j;
        }
    }
    if (!f && r->nimports) {
        f = r->imports[below(c->s, r->nimports)];
    }
    if (!f) {
        return 0;
    }
    i32 size = 8*(i32)sizeof(void *);
    swashm_Size ne = swashm_exportcount(r->module);
    for (swashm_Size e = 0; e < ne; e++) {
        swashm_Extern x = swashm_exportat(r->inst, e);
        if (x.kind != SWASHM_EXTERN_MEMORY) {
            continue;
        }
        swashm_Str b = swashm_membytes(x.as.memory);
        if (b.len < size) {
            continue;
        }
        swashm_Size m   = (b.len - size)/8 + 1;  // offsets: the first
        u8         *img = b.data + 8*below(c->s, m<4096 ? (i32)m : 4096);
        memcpy(img, (void *)f, (uz)size);
        for (i32 k = 0; k < size; k += (i32)sizeof(void *)) {
            swashm_HostFunc fn;
            memcpy(&fn, img+k, sizeof(fn));
            b32 host = 0;
            for (i32 h = 0; h < NHOSTS; h++) {
                host |= fn == hostfuncs[h];
            }
            for (i32 h = 0; h < NXHOSTS; h++) {
                host |= fn == exnhostfuncs[h];
            }
            if (host) {
                fn = forged;
                memcpy(img+k, &fn, sizeof(fn));
            }
        }
        return (u64)(uz)img;
    }
    return 0;
}

// Scribble an entry of the store buffer, at the pad's bottom (M12):
// mostly the first few, which a run's barriers fill first
static void scribblesb(Chaos *c)
{
    i32 i = below(c->s, 4) ? below(c->s, 64) : below(c->s, SBCAP);
    u32 v = 0;
    switch (below(c->s, 6)) {
    case 0: v = 0;                                          break;
    case 1: v = ~0u;                                        break;
    case 2: v = (u32)nearext(c);                            break;
    case 3: v = (u32)nearext(c) | 1;    // an extern slot's entry
                                                            break;
    case 4: v = (u32)(GCPAD + 4*(u64)below(c->s, 64));     break;
    case 5: v = (u32)drawbits(c->s, 32);                    break;
    }
    memcpy(c->top - GCPAD + 4*i, &v, 4);
    c->writes++;
}

static void scribble(void *ctx, unsigned long long *slots, int n)
{
    Chaos *c = (Chaos *)ctx;
    if (n<=0 || --c->countdown>0) {
        return;
    }
    c->countdown = 1 + below(c->s, c->period);
    i32 i = below(c->s, n);
    u64 v = 0;
    switch (below(c->s, 9)) {
    case 0: v = 0;                                          break;
    case 1: v = ~0ull;                                      break;
    case 2: v = (u64)below(c->s, 64);                       break;
    case 3: v = slots[below(c->s, n)];                      break;
    case 4: v = slots[i] ^ (1ull << below(c->s, 64));       break;
    case 5: v = drawbits(c->s, 8);                          break;
    case 6:
        if (c->top) {
            v = nearext(c);
            break;
        }
        return;
    case 7:
        if (c->top) {
            scribblesb(c);
        }
        return;
    case 8:
        v = forgefunc(c, slots, n, &i);
        if (!v) {
            return;
        }
        break;
    }
    slots[i] = v;
    c->writes++;
}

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
    c->top    = g.top;
    c->extent = (u64)g.extent;
    if (!g.top || below(c->s, 2)) {
        return;
    }
    Targets t = {};
    targets(&t, r, vals, n);
    i32 writes = t.n ? 1 + below(c->s, 8) : 0;
    for (i32 i = 0; i < writes; i++) {
        u64 w = t.w[below(c->s, t.n)];
        if (w<GCPAD+4 || w>(u64)g.extent) {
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
        case 5: v = (u32)(w + 4*(u64)below(c->s, 32));          break;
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
    swashm_TestGc after = swashm_testgc(r->store);  // unverified: it
    c->extent = (u64)after.extent;                  //   may well fail
}

// forgefill's module (M12): $s a struct, $a (array (mut anyref)),
//   make: $arr = array.new_default $a 9000
//   young (result anyref): struct.new $s, young until the next
//     collection, its word the cage's extent
//   fill (param $v anyref) (param $n i32): array.fill $a $arr 0 $v $n
// fill returns nothing: the hook keeps writing slot 0, a result's slot.
static u8 const forgewasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x14, 0x05, 0x5f,
    0x01, 0x7f, 0x00, 0x5e, 0x6e, 0x01, 0x60, 0x00, 0x00, 0x60, 0x00, 0x01,
    0x6e, 0x60, 0x02, 0x6e, 0x7f, 0x00, 0x03, 0x04, 0x03, 0x02, 0x03, 0x04,
    0x06, 0x07, 0x01, 0x63, 0x01, 0x01, 0xd0, 0x01, 0x0b, 0x07, 0x17, 0x03,
    0x04, 0x6d, 0x61, 0x6b, 0x65, 0x00, 0x00, 0x05, 0x79, 0x6f, 0x75, 0x6e,
    0x67, 0x00, 0x01, 0x04, 0x66, 0x69, 0x6c, 0x6c, 0x00, 0x02, 0x0a, 0x23,
    0x03, 0x0b, 0x00, 0x41, 0xa8, 0xc6, 0x00, 0xfb, 0x07, 0x01, 0x24, 0x00,
    0x0b, 0x07, 0x00, 0x41, 0x01, 0xfb, 0x00, 0x00, 0x0b, 0x0d, 0x00, 0x23,
    0x00, 0x41, 0x00, 0x20, 0x00, 0x20, 0x01, 0xfb, 0x10, 0x01, 0x0b
};

struct Forge {
    u64 word;                       // written into slot 0, the param $v,
};                                  //   when nonzero

static void forge(void *ctx, unsigned long long *slots, int n)
{
    Forge *f = (Forge *)ctx;
    if (f->word && n>=2) {
        slots[0] = f->word;
    }
}

// The forged fill (see the header): for each stress mode and forged
// word, a store of its own, its array made and promoted (a verified
// collection), a young struct made (its word y, the extent), then a
// fill of 9,000 elements of the word the hook writes into $v: y - 4,
// within the struct (young, so the fill collects first, then reruns
// and finishes), y (the same, the slot a root the minor rewrites), or
// past y (never young). Every call must finish, with at most two
// collections: young's (in stress mode) and the fill's collect-first
// minor. In stress mode the verifier checks the frames' words before a
// collection, so the word within the struct, no object, is left out
// there. Then, out of stress mode, since the array holds forged words
// the verifier would refuse, a collection for the count, and the store
// is dropped.
static void forgefill(Arena a)
{
    static b32 done;
    if (done) {
        return;
    }
    done = 1;
    swashm_Module *m = loadsmithf(&a, (u8 *)forgewasm, countof(forgewasm),
                                  0, SWASHM_F_GC);
    static i32 modes[] = {0, 2, 3};
    static i64 offs[]  = {-4, 0, 4, 8, 64, 65536};
    iz size = 16<<20;
    for (i32 mi = 0; mi < countof(modes); mi++) {
        for (i32 oi = modes[mi]!=0; oi < countof(offs); oi++) {
            u8 *block = (u8 *)calloc((uz)size, 1);
            check(!!block, "out of memory");
            Forge       f = {};
            swashm_Test t = {};
            t.gcstress = modes[mi];
            t.chaos    = forge;
            t.chaosctx = &f;
            RunConfig rc = {};
            rc.fuel     = CALLFUEL;
            rc.sidefuel = SIDEFUEL;
            rc.region   = size;
            static Run r;
            swashm_testset(&t);
            check(setup(&r, block, m, &rc)==SETUP_OK, "forgefill: setup");
            swashm_Result res = settle(&r, r.init);
            check(res.status == SWASHM_OK, "forgefill: instantiate");
            ready(&r);
            swashm_setfuel(r.x, CALLFUEL);
            res = swashm_call(r.x, r.funcs[0], 0, 0, 0, 0);
            check(res.status == SWASHM_OK, "forgefill: make");
            swashm_TestGc g = swashm_testgc(r.store);
            check(g.verified && g.top, "forgefill: promote");
            swashm_Val y = {};
            swashm_setfuel(r.x, CALLFUEL);
            res = swashm_call(r.x, r.funcs[1], 0, 0, &y, 1);
            check(res.status==SWASHM_OK && y.as.ref, "forgefill: young");

            swashm_Val args[2] = {{SWASHM_ANYREF, {}}, {SWASHM_I32, {}}};
            args[1].as.i32 = 9000;
            f.word = y.as.ref + (u64)offs[oi];
            swashm_setfuel(r.x, CALLFUEL);
            res = swashm_call(r.x, r.funcs[2], args, 2, 0, 0);
            f.word = 0;
            swashm_testset(0);
            if (res.status != SWASHM_OK) {
                fprintf(stderr, "fuzz_chaos: forgefill: stress %d, word "
                        "y%+lld: status %d, trap %d (%.*s)\n",
                        modes[mi], (long long)offs[oi], res.status,
                        res.trap, (int)res.message.len,
                        (char *)res.message.data);
                __builtin_trap();
            }
            swashm_TestGc after = swashm_testgc(r.store);
            check(after.collections-g.collections <= 3,
                  "forgefill: the fill collected more than once");
            free(block);
        }
    }
}

static void checkresult(swashm_Result r, i64 fuel, Run *run)
{
    checktop(r);                    // a known status, never BADCALL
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
    forgefill(a);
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
    rc.scribbled = 1;
    static Run r;
    swashm_testset(&t);
    check(setup(&r, regionblock(0), m, &rc) == SETUP_OK, "setup failed");
    swashm_Result init = settle(&r, r.init);
    checkresult(init, CALLFUEL, &r);
    if (init.resumable) {
        swashm_abandon(r.x);
    }
    ready(&r);
    notefuncs(&chaos, &r);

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
