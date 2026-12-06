// fuzz_oom.cpp: allocation failures and arena sizes (§9.5)
//
// Input: a mode byte, failure indexes and arena sizes, then a module:
// smith's bytes (mode even) or raw module bytes (mode odd). Steps:
//   1. Load with arenas at the §5.5 bounds, no failure: the reference.
//   2. Load again with the k-th allocation failing (swashm_testset).
//   3. Load into one shared arena of size P (from the input, up to the
//      bound), then of size P + D.
//   4. If the module loaded: set up a store and instantiate under
//      CALLFUEL as the reference; then again in a fresh store with the
//      k2-th allocation of instantiate failing, and once more in the same
//      store without failure.
//   5. Set up stores in regions of size Z and 2Z (from the input).
//   6. Call the exports with the k3-th allocation failing.
// Oracles, each a trap after a message on stderr:
//   - an injected load fails with OOM and *perm exactly as it was, or
//     gives the reference's status, function, offset and message (when
//     it makes fewer than k allocations);
//   - every OOM load leaves *perm exactly as it was;
//   - a larger arena never fails where a smaller one succeeded, and both
//     agree with the reference unless the smaller ran out (OOM);
//   - an injected instantiation fails with OOM, or ends as the
//     reference does; after an OOM, instantiating again in the same
//     store ends as the reference does: OOM created nothing;
//   - a larger region never fails where a smaller one succeeded;
//   - calls under injection: no crash, and known statuses.
// Seeds: any bytes; the suites' .wasm files with a leading odd byte.
// Owner: M2 smith.
//
// This is free and unencumbered software released into the public domain.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../swashm.h"
#include "../swashm_test.h"
#include "smith.cpp"

static void fail(char const *what, swashm_Load a, swashm_Load b)
{
    fprintf(stderr, "fuzz_oom: %s\n", what);
    fprintf(stderr, "  %d %d %lld %.*s\n", a.status, a.func,
            (long long)a.offset, (int)a.message.len, (char *)a.message.data);
    fprintf(stderr, "  %d %d %lld %.*s\n", b.status, b.func,
            (long long)b.offset, (int)b.message.len, (char *)b.message.data);
    __builtin_trap();
}

static b32 sameload(swashm_Load a, swashm_Load b)
{
    return a.status==b.status && a.func==b.func && a.offset==b.offset &&
           a.message.len==b.message.len &&
           (!a.message.len ||
            !memcmp(a.message.data, b.message.data, (uz)a.message.len));
}

// Load into perm and scratch, made of exact-size blocks so a sanitizer
// sees any overrun; checks *perm after a failure.
static swashm_Load loadinto(swashm_Str wasm, iz permsize, iz scratchsize,
                            i32 failafter)
{
    char        *pb   = (char *)malloc((uz)(permsize ? permsize : 1));
    char        *sb   = (char *)malloc((uz)(scratchsize ? scratchsize : 1));
    swashm_Arena perm = {pb, pb + permsize};
    swashm_Arena scr  = {sb, sb + scratchsize};
    swashm_Arena save = perm;
    check(pb && sb, "out of memory");
    swashm_Test t = {};
    t.failafter = failafter;
    swashm_testset(&t);
    swashm_Load ld = swashm_load(&perm, scr, wasm, 0);
    swashm_testset(0);
    check(perm.end == save.end, "the end of *perm moved");
    if (ld.status != SWASHM_OK) {
        check(perm.beg == save.beg, "a failed load changed *perm");
    }
    free(pb);
    free(sb);
    return ld;
}

// Whether the binary has a start section, whose code may grow memory
// or tables: an injected failure there changes results, not statuses.
static b32 hasstart(swashm_Str w)
{
    for (iz i = 8; i < w.len;) {
        u8  id    = w.data[i++];
        u64 size  = 0;
        for (i32 shift = 0; i<w.len && shift<35; shift += 7) {
            u8 c = w.data[i++];
            size |= (u64)(c & 0x7f) << shift;
            if (!(c & 0x80)) break;
        }
        if (id == 8) {
            return 1;
        } else if (size > (u64)(w.len - i)) {
            break;
        }
        i += (iz)size;
    }
    return 0;
}

static i32 instantiateonce(Run *r, u8 *block, swashm_Module *m,
                           RunConfig *rc, i32 failafter)
{
    swashm_Test t = {};
    t.failafter = failafter;
    // The injection covers setup's own allocations too: those fail as
    // SETUP_FAIL (a null object), which is allowed.
    swashm_testset(&t);
    i32 s = setup(r, block, m, rc);
    swashm_testset(0);
    return s;
}

extern "C" int LLVMFuzzerTestOneInput(u8 const *data, uz size)
{
    fuzzname = "fuzz_oom";
    if (size<8 || size>1<<16) {
        return 0;
    }
    Arena  a     = inputarena();
    iz     len   = (iz)size;
    u8    *input = alloc<u8>(&a, len + 1);
    memcpy(input, data, size);
    u8     mode  = input[0];
    i32    k     = 1 + (i32)(input[1] | (input[2]&15)<<8);  // 1..4096
    i32    k2    = 1 + input[3];
    i32    k3    = 1 + input[4];
    u8     psel  = input[5];
    u8     zsel  = input[6];
    u8    *body  = input + 7;
    iz     blen  = len - 7;

    swashm_Str wasm = {};
    Stream     st   = newstream(input, len, len);
    if (mode & 1) {
        wasm = {body, blen};
    } else {
        Smith sm = smith(&a, body, blen, SmithConfig{});
        wasm = {sm.wasm, sm.len};
    }

    iz permbound    = SWASHM_LOAD_PERM_PER_BYTE*wasm.len +
                      SWASHM_LOAD_PERM_FIXED;
    iz scratchbound = SWASHM_LOAD_SCRATCH_PER_BYTE*wasm.len +
                      SWASHM_LOAD_SCRATCH_FIXED;    // at least the bound

    // 1-2: reference and injected loads
    swashm_Load ref = loadinto(wasm, permbound, scratchbound, 0);
    check(ref.status != SWASHM_OOM, "OOM within the bounds");
    swashm_Load inj = loadinto(wasm, permbound, scratchbound, k);
    if (inj.status!=SWASHM_OOM && !sameload(ref, inj)) {
        fail("an injected failure changed the load", ref, inj);
    }

    // 3: a shared arena of P, then P + D
    iz p  = (permbound + scratchbound) * (psel & 63) / 64;
    iz d  = 1 + (permbound + scratchbound) * (psel >> 6) / 4;
    swashm_Load small = loadinto(wasm, p, 0, 0);
    swashm_Load large = loadinto(wasm, p+d, 0, 0);
    if (small.status != SWASHM_OOM) {
        if (!sameload(small, large)) {
            fail("a larger arena changed the load", small, large);
        } else if (!sameload(small, ref)) {
            fail("a smaller arena changed the load", ref, small);
        }
    } else if (large.status!=SWASHM_OOM && !sameload(large, ref)) {
        fail("a larger arena changed the load", ref, large);
    }
    if (ref.status != SWASHM_OK) {
        return 0;
    }

    // 4: instantiation, reference and injected
    iz            cap  = permbound;
    u8           *mem  = alloc<u8>(&a, cap);
    swashm_Arena  perm = {(char *)mem, (char *)mem + cap};
    swashm_Module *m   = swashm_load(&perm, swashm_Arena{}, wasm, 0).module;
    check(!!m, "the module no longer loads");

    RunConfig rc = {};
    rc.fuel      = CALLFUEL;
    rc.sidefuel  = SIDEFUEL;
    static Run r0, r1;
    i32 s = setup(&r0, regionblock(0), m, &rc);
    check(s == SETUP_OK, "setup failed");
    swashm_Result want = settle(&r0, r0.init);

    s = instantiateonce(&r1, regionblock(1), m, &rc, k2);
    if (s == SETUP_OK) {
        swashm_Result got = settle(&r1, r1.init);
        if (got.status == SWASHM_OOM) {
            swashm_Extern imports[NHOSTS] = {};
            for (i32 i = 0; i < r1.nimports; i++) {
                imports[i].kind    = SWASHM_EXTERN_FUNC;
                imports[i].as.func = r1.imports[i];
            }
            swashm_setfuel(r1.x, CALLFUEL);
            got = settle(&r1, swashm_instantiate(r1.x, m, imports,
                                                 r1.nimports));
            check(got.status == want.status,
                  "instantiation after an OOM differs");
        } else {
            check(got.status==want.status || hasstart(wasm),
                  "an injected failure changed the instantiation");
        }
    }

    // 5: regions Z and 2Z
    static i64 regions[] = {1<<12, 1<<14, 1<<16, 1<<18, 1<<20, 1<<22};
    RunConfig rz = rc;
    rz.exec.stack  = 1<<12;
    rz.exec.frames = 64;
    rz.region = regions[zsel % countof(regions)] + (zsel>>3)*4096;
    if (rz.region > REGION/2) {
        rz.region = REGION/2;
    }
    s = setup(&r1, regionblock(1), m, &rz);
    b32 smallok = s==SETUP_OK && settle(&r1, r1.init).status!=SWASHM_OOM;
    rz.region *= 2;
    s = setup(&r1, regionblock(1), m, &rz);
    b32 largeok = s==SETUP_OK && settle(&r1, r1.init).status!=SWASHM_OOM;
    check(!smallok || largeok, "a larger region failed");

    // 6: calls under injection
    if (want.resumable) {
        swashm_abandon(r0.x);
    }
    ready(&r0);
    Exports e = exportsof(m);
    if (swashm_instancestate(r0.inst)==SWASHM_READY && e.n) {
        swashm_Test t = {};
        t.failafter = k3;
        swashm_testset(&t);
        for (i32 call = 0; call < 4; call++) {
            Args          args = genargs(&st, &e);
            swashm_Val    vals[MAXRESULTS] = {};
            arm(&r0, &e, CALLFUEL, SIDEFUEL);
            swashm_Result res = settle(&r0, startcall(&r0, &e, &args, vals));
            check(res.status>=SWASHM_OK && res.status<=SWASHM_BADCALL,
                  "unknown status");
            if (res.resumable) {
                swashm_abandon(r0.x);
            }
        }
        swashm_testset(0);
    }
    return 0;
}
