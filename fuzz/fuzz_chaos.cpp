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
// check). Seeds: any bytes. Owner: M2 smith; host collections, M10
// tests.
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

static void checkresult(swashm_Result r, i64 fuel, Run *run)
{
    checktop(run->x, r);            // a known status, never BADCALL
    if (r.status == SWASHM_TRAP) {
        check(r.trap>=SWASHM_TRAP_UNREACHABLE &&
              r.trap<=SWASHM_TRAP_INTERNAL, "unknown trap code");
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
    cfg.features = SMITH_M6 | SMITH_M7 | SMITH_M8 | SMITH_M9 | SMITH_M10;
    Smith          sm = smith(&a, input, len, cfg);
    Stream         st = newstream(input, len, sm.used);
    swashm_Module *m  = loadsmith(&a, sm.wasm, sm.len, below(&st, 2));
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
    rc.collect   = sm.features & SMITH_EXCEPTIONS ? 16 : 0;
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
        }
    }
    swashm_testset(0);
    statehash(&r);                  // read everything back
    return 0;
}
