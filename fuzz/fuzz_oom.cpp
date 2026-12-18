// fuzz_oom.cpp: allocation failures and arena sizes (§9.5, G-oom)
//
// Two kinds of input. A raw module, starting with "\0asm", is swept,
// which is the G-oom gate over the suites' modules (CTest gate-oom/*):
//   L. Load it, with no failure, as the reference: in separate arenas
//      at the §5.5 bounds, and in one shared arena with the NAMES,
//      CUSTOM and CANONNAN flags. Then load it again with allocation
//      k = 1, 2, ... failing (every k up to 4096, then a stride; see
//      nextk), until the failure no longer fires.
//   I. If it loaded, set up a store whose imports match the module's
//      types (functions returning zeros, zero globals, null tables),
//      and instantiate, the start function under CALLFUEL, as the
//      reference; then sweep k over instantiate likewise, each in a
//      fresh store, instantiating again in the same store after an OOM.
//   S. If it loaded, O2 below, unhooked and hooked, at offsets from the
//      module's length.
//   C. If it instantiated, call every exported function with zero
//      arguments, each under SWEEPFUEL, in a fresh store as the
//      reference; then sweep k over the same calls likewise. An export
//      taking a non-nullable reference (M9) is not called, zero being
//      no value of its type, and concrete imports, typed relative to
//      the module, mostly fail to link: both the same in every store.
// Whether the k-th failure fired is learned by probing the rest of the
// countdown with swashm_newstore, which allocates once (fired). Any
// other input is one case, a mode byte, failure indexes and arena
// sizes, then a module: smith's bytes (mode even; tail calls, extended
// constants, multi-memory, memory64, relaxed SIMD, exceptions and GC
// on, no peer imports, no typed function references, whose concrete
// types the value code here doesn't know) or raw module bytes (mode
// odd). With exceptions (M10), smith's modules throw and catch, keep
// exnrefs in globals and tables, and call the exception hosts
// (smith.cpp's setup makes the tags), so injection reaches the
// exception heap's block allocation (§11.7: unwind collects and retries
// before OOM), and the load bounds see exnref locals and traced pushes.
// With GC (M11, the lead byte's bit 7), they allocate in loops, in
// global initializers and in segment items at instantiation, and in
// the small regions of step 5 the GC heap's claims meet the front, so
// gcalloc's forced collection and its OOM run (§11.8: the exec idle and
// the store usable after it); smith_gc.cpp's function types name only
// abstract GC types, a zero argument for which is null. Mode bits 1-3
// add the
// NAMES, CUSTOM and CANONNAN flags to steps 1-3. Steps:
//   1. Load with arenas at the §5.5 bounds, no failure: the reference.
//   2. Load again with the k-th allocation failing.
//   3. Load into one shared arena of size P (from the input, up to the
//      bound), then of size P + D.
//   4. If the module loaded: set up a store and instantiate under
//      CALLFUEL as the reference (smith's host functions for smith's
//      modules, the sweep's matching imports for raw ones); then again
//      in a fresh store with the k2-th allocation failing, and once
//      more in the same store without failure.
//   5. Set up stores in regions of size Z and 2Z (from the input).
//   6. Call the exports in a fresh store as the reference, then in the
//      first store with the k3-th allocation failing.
//   7. O2, unhooked and hooked, at offsets from k3 and k2.
// Oracles, each a trap after a message on stderr:
//   - a load whose injected failure fired fails with OOM, *perm exactly
//     as it was, and loading again into the same arena gives the
//     reference; or, when the reference failed, it gives the same
//     failure (the first error wins); a load whose failure didn't fire
//     gives the reference's status, function, offset and message;
//   - every load leaves the end of *perm, and every failed load all of
//     *perm, exactly as it was;
//   - a larger arena never fails where a smaller one succeeded, and both
//     agree with the reference unless the smaller ran out (OOM);
//   - an instantiation whose injected failure fired fails with OOM, or
//     with the reference's failure, or the module has a start function
//     (whose memory.grow and table.grow may fail and change results);
//     after an OOM, instantiating again in the same store ends as the
//     reference does, its instance and memory at the same offsets in
//     the region: OOM created nothing; one whose failure didn't fire
//     ends as the reference does;
//   - a larger region never fails where a smaller one succeeded, one
//     that made every import the larger did;
//   - calls under injection: no crash, known statuses, and never an
//     internal trap; calls whose failure didn't fire agree with the
//     reference on what they computed (status, trap, fuel, results,
//     exported globals, memory 0's bytes) and the sizes they left
//     (memory 0, exported memories and tables); once one fired, calls
//     agree up to the first that computed differently, and none
//     computes the same but leaves different sizes (see judgecalls);
//   - O2: a store in a region of exactly the sizing functions' sum (§3.8)
//     for itself, an exec, the imports and the instance, at the given
//     offset, instantiates at fuel 0 as one in REGION does: never OOM
//     (see sizedcheck).
// Seeds: any bytes; the suites' .wasm files with a leading odd byte for
// one case each, or as they are for a sweep. fuzz/regress/fuzz_oom has
// modules for the sweep that its other inputs lack: a name section,
// and grows that only fit the region without doubling, so the fallback
// allocations fail. Owner: M2 smith; M4 fuzz; exceptions, M10 tests;
// GC, M11 tests.
//
// This is free and unencumbered software released into the public domain.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../swashm.h"
#include "../swashm_test.h"
#include "smith.cpp"

enum : i64 {
    MAXINPUT    = 1<<16,
    RAWMEMPAGES = 256,              // 16 MiB, the cap on raw modules' memories
    SWEEPFUEL   = 1<<16,            // per call in the sweep
    STRIDEFROM  = 4096,             // sweeps try every k up to here
};

static void fail(char const *what, swashm_Load a, swashm_Load b)
{
    fprintf(stderr, "fuzz_oom: %s\n", what);
    fprintf(stderr, "  %d %d %lld %.*s\n", a.status, a.func,
            (long long)a.offset, (int)a.message.len, (char *)a.message.data);
    fprintf(stderr, "  %d %d %lld %.*s\n", b.status, b.func,
            (long long)b.offset, (int)b.message.len, (char *)b.message.data);
    __builtin_trap();
}

static void failresult(char const *what, swashm_Result a, swashm_Result b)
{
    fprintf(stderr, "fuzz_oom: %s\n", what);
    fprintf(stderr, "  status %d trap %d\n", a.status, a.trap);
    fprintf(stderr, "  status %d trap %d\n", b.status, b.trap);
    __builtin_trap();
}

static b32 sameload(swashm_Load a, swashm_Load b)
{
    return a.status==b.status && a.func==b.func && a.offset==b.offset &&
           a.message.len==b.message.len &&
           (!a.message.len ||
            !memcmp(a.message.data, b.message.data, (uz)a.message.len));
}

static b32 sameresult(swashm_Result a, swashm_Result b)
{
    return a.status==b.status && a.trap==b.trap;
}

// Make the k-th allocation from now fail; 0 clears the hooks.
static void inject(i32 k)
{
    swashm_Test t = {};
    t.failafter = k;
    swashm_testset(&t);
}

// Whether the injected failure happened: probe the rest of the
// countdown with up to n calls that allocate once each, then clear the
// hooks. After inject(k), k probes always tell. In a sweep, where k-1
// fired, so did k unless exactly one allocation remains: one probe.
static b32 fired(i32 n)
{
    static char probe[1<<16];
    b32 r = 1;
    for (i32 i = 0; i<n && r; i++) {
        swashm_Arena region = {probe, probe + sizeof(probe)};
        r = !!swashm_newstore(&region, 0);
    }
    swashm_testset(0);
    return r;
}

struct Loaded {
    swashm_Load ld;
    b32         fired;              // the injected failure happened
};

// Load into perm and scratch, made of exact-size blocks so a sanitizer
// sees any overrun, with the failafter-th allocation failing (0: none),
// probing up to probes times to learn whether it fired. Checks *perm,
// and after an OOM, loads again into the same arena, which must give
// ref when given.
static Loaded loadinto(swashm_Str wasm, iz permsize, iz scratchsize,
                       u32 flags, i32 failafter, i32 probes,
                       swashm_Load *ref)
{
    Loaded       r    = {};
    char        *pb   = (char *)malloc((uz)(permsize ? permsize : 1));
    char        *sb   = (char *)malloc((uz)(scratchsize ? scratchsize : 1));
    swashm_Arena perm = {pb, pb + permsize};
    swashm_Arena scr  = {sb, sb + scratchsize};
    swashm_Arena save = perm;
    check(pb && sb, "out of memory");
    swashm_LoadConfig conf = {};
    conf.flags = flags;
    inject(failafter);
    r.ld    = swashm_load(&perm, scr, wasm, &conf);
    r.fired = failafter && fired(probes);
    swashm_testset(0);
    check(perm.end == save.end, "the end of *perm moved");
    if (r.ld.status != SWASHM_OK) {
        check(perm.beg == save.beg, "a failed load changed *perm");
    }
    if (r.ld.status==SWASHM_OOM && ref) {
        swashm_Load again = swashm_load(&perm, scr, wasm, &conf);
        if (!sameload(*ref, again)) {
            fail("a load after an OOM differs", *ref, again);
        }
    }
    free(pb);
    free(sb);
    return r;
}

// The oracle for a load with an injected failure.
static void judgeload(swashm_Load ref, Loaded inj)
{
    if (!inj.fired) {
        if (!sameload(ref, inj.ld)) {
            fail("a failure that never fired changed the load", ref, inj.ld);
        }
    } else if (inj.ld.status != SWASHM_OOM) {
        if (ref.status==SWASHM_OK || !sameload(ref, inj.ld)) {
            fail("an injected failure was swallowed", ref, inj.ld);
        }
    }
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


// Raw modules: a store whose imports are made to match the module's own
// types, so that any module can instantiate.

struct Raw {
    u8            *block;           // the region's first byte
    swashm_Store  *store;
    swashm_Exec   *x;
    swashm_Extern *imports;
    swashm_Size    nimports;
    swashm_Size    made;            // imports created, the rest kind 0
};

struct Inst {
    swashm_Result res;
    b32           fired;
    iz            at;               // the instance's offset in the region
    iz            memat;            // memory 0's, or -1
};

static int hostzero(swashm_Call *c)
{
    for (i32 i = 0; i < c->nresults; i++) {
        c->slots[i] = 0;
    }
    return SWASHM_OK;
}

// Set up a store in the first size bytes of the block, an exec, and the
// imports, an extern of kind 0 where one doesn't fit. Returns 0 when the
// store or exec doesn't fit, or an injected failure hits them.
static b32 rawsetup(Raw *r, Arena *a, u8 *block, iz size, swashm_Module *m)
{
    *r = {};
    r->block = block;
    swashm_Arena  region = {(char *)block, (char *)block + size};
    swashm_Config conf   = {};
    conf.mempages = RAWMEMPAGES;
    r->store = swashm_newstore(&region, &conf);
    swashm_ExecConfig ec = {};
    ec.stack  = 1<<16;
    ec.frames = 1<<10;
    r->x = r->store ? swashm_newexec(r->store, &ec) : 0;
    if (!r->x) {
        return 0;
    }
    r->nimports = swashm_importcount(m);
    r->imports  = alloc<swashm_Extern>(a, (iz)r->nimports);
    for (swashm_Size i = 0; i < r->nimports; i++) {
        swashm_ExternType t    = swashm_importinfo(m, i).type;
        swashm_Val        zero;
        swashm_Extern    *e    = r->imports + i;
        memset(&zero, 0, sizeof(zero));     // every byte: {} sets just .i32
        zero.type = t.type;
        switch (t.kind) {
        case SWASHM_EXTERN_FUNC: {
            swashm_Signature s  = t.sig;
            swashm_FuncType *ft = swashm_newfunctype(r->store, s.params,
                                                     s.nparams, s.results,
                                                     s.nresults);
            e->as.func = ft ? swashm_newfunc(r->store, ft, hostzero, 0) : 0;
        } break;
        case SWASHM_EXTERN_TABLE:
            e->as.table = swashm_newtable(r->store, &t, zero);
            break;
        case SWASHM_EXTERN_MEMORY:
            e->as.memory = swashm_newmemory(r->store, &t);
            break;
        case SWASHM_EXTERN_GLOBAL:
            e->as.global = swashm_newglobal(r->store, &t, zero);
            break;
        }
        e->kind = e->as.ptr ? t.kind : 0;
        r->made += !!e->as.ptr;
    }
    return 1;
}

// Instantiate with the failafter-th allocation failing (0: none) and
// up to probes probes; the start function under CALLFUEL, abandoning a
// final stop.
static Inst rawinstantiate(Raw *r, swashm_Module *m, i32 failafter,
                           i32 probes)
{
    Inst i = {};
    swashm_setfuel(r->x, CALLFUEL);
    inject(failafter);
    i.res   = swashm_instantiate(r->x, m, r->imports, r->nimports);
    i.fired = failafter && fired(probes);
    swashm_testset(0);
    if (i.res.resumable) {
        swashm_abandon(r->x);
    }
    i.at    = -1;
    i.memat = -1;
    if (i.res.instance) {
        i.at = (u8 *)i.res.instance - r->block;
        swashm_Memory *mem = swashm_memoryof(i.res.instance, 0);
        if (mem && swashm_membytes(mem).len) {
            i.memat = swashm_membytes(mem).data - r->block;
        }
    }
    return i;
}

// A GC module's constant expression that found no room (M11, §11.8):
// the instance failed with a trap, as a start function's may, since
// phase 4 had written before it.
static b32 initoom(swashm_Result r)
{
    static char const msg[] = "out of memory in an initializer";
    return r.status==SWASHM_TRAP && r.trap==SWASHM_TRAP_HOST &&
           r.message.len==(swashm_Size)sizeof(msg)-1 &&
           !memcmp(r.message.data, msg, sizeof(msg)-1);
}

// The oracle for an instantiation with an injected failure, when the
// store it ran in may instantiate again.
static void judgeinst(Raw *r, swashm_Module *m, b32 start, Inst want,
                      Inst got)
{
    if (!got.fired) {
        if (!sameresult(want.res, got.res)) {
            failresult("a failure that never fired changed instantiation",
                       want.res, got.res);
        }
    } else if (got.res.status == SWASHM_OOM) {
        Inst again = rawinstantiate(r, m, 0, 0);
        if (!sameresult(want.res, again.res)) {
            failresult("instantiation after an OOM differs",
                       want.res, again.res);
        }
        // In a region laid out as the reference's: the OOM took nothing
        check(again.at==want.at && again.memat==want.memat,
              "an instantiation's OOM consumed region space");
    } else if (!start && !initoom(got.res) &&
               (want.res.status==SWASHM_OK || !sameresult(want.res, got.res))) {
        failresult("an injected failure was swallowed by instantiate",
                   want.res, got.res);
    }
}

// An uncaught exception (3.0) is an ordinary end; under injection a
// throw may find no room for its object (§11.7), and ends with OOM.
static void checkcall(swashm_Result r, b32 injected)
{
    check(r.status==SWASHM_OK || r.status==SWASHM_TRAP ||
          r.status==SWASHM_EXHAUSTED || r.status==SWASHM_OUTOFFUEL ||
          r.status==SWASHM_EXCEPTION ||
          (injected && r.status==SWASHM_OOM),
          "a call ended with an unexpected status");
    if (r.status == SWASHM_TRAP) {
        check(r.trap>=SWASHM_TRAP_UNREACHABLE && r.trap<=SWASHM_TRAP_NULLI31
              && r.trap!=SWASHM_TRAP_INTERNAL,
              "an unknown or internal trap");
    }
}

// What the call oracle compares after each call. What the module
// computed: the status, trap, remaining fuel and results, the exported
// globals, and memory 0's bytes up to its last nonzero one. And the
// sizes it left: memory 0's, and every exported memory's and table's.
struct Effect {
    u64 computed;
    u64 sizes;
};

static u64 rawvalbits(swashm_Val v)
{
    switch (v.type) {
    case SWASHM_I32: case SWASHM_F32:          return (u32)v.as.i32;
    case SWASHM_I64: case SWASHM_F64:          return (u64)v.as.i64;
    case SWASHM_V128:                          return v128key(v.as.v128);
    case SWASHM_FUNCREF:                       return !!v.as.func;
    }
    return !!v.as.ref;              // references: only null or not
}

static Effect effect(swashm_Instance *inst, swashm_Module *m,
                     swashm_Exec *x, swashm_Result cr, swashm_Val *res,
                     i32 nres)
{
    Effect o = {};
    u64 c = mix64(0x100, (u64)cr.status);
    c = mix64(c, (u64)cr.trap);
    c = mix64(c, (u64)swashm_fuel(x));
    for (i32 i = 0; cr.status==SWASHM_OK && i<nres; i++) {
        c = mix64(c, rawvalbits(res[i]));
    }
    u64 z = 0x200;
    swashm_Memory *mem = swashm_memoryof(inst, 0);
    if (mem) {
        swashm_Str b   = swashm_membytes(mem);
        iz         end = b.len;
        for (; end>0 && !b.data[end-1]; end--) {}
        for (iz k = 0; k < end; k += 8) {
            u64 w = 0;
            memcpy(&w, b.data+k, (uz)(end-k<8 ? end-k : 8));
            c = mix64(c, w);
        }
        z = mix64(z, (u64)b.len);
    }
    swashm_Size ne = swashm_exportcount(m);
    for (swashm_Size i = 0; i < ne; i++) {
        swashm_Extern e = swashm_exportat(inst, i);
        switch (e.kind) {
        case SWASHM_EXTERN_GLOBAL:
            c = mix64(c, rawvalbits(swashm_globalget(e.as.global)));
            break;
        case SWASHM_EXTERN_MEMORY:
            z = mix64(z, (u64)swashm_membytes(e.as.memory).len);
            break;
        case SWASHM_EXTERN_TABLE:
            z = mix64(z, swashm_tablesize(e.as.table));
            break;
        }
    }
    o.computed = c;
    o.sizes    = z;
    return o;
}

// Call every exported function with zero arguments, each under fuel,
// abandoning stops, and record each call's effect when given out, one
// per export. injected: a failure may be injected.
static void rawcalls(Raw *r, swashm_Instance *inst, swashm_Module *m,
                     Arena scratch, i64 fuel, Effect *out, b32 injected)
{
    swashm_Size ne = swashm_exportcount(m);
    for (swashm_Size i = 0; i < ne; i++) {
        swashm_Port p = swashm_exportinfo(m, i);
        if (p.type.kind != SWASHM_EXTERN_FUNC) {
            continue;
        }
        // Store-relative types (M9): introspection's are the module's
        Arena            tmp  = scratch;
        swashm_Func     *f    = swashm_exportat(inst, i).as.func;
        swashm_Signature s    = swashm_signature(swashm_functypeof(f));
        swashm_Val      *args = alloc<swashm_Val>(&tmp, s.nparams);
        swashm_Val      *res  = alloc<swashm_Val>(&tmp, s.nresults);
        b32              skip = 0;
        for (i32 k = 0; k < s.nparams; k++) {
            args[k].type = s.params[k];
            skip |= !!(s.params[k] & SWASHM_NONNULL);
        }
        if (skip) {
            if (out) {
                out[i] = {};
            }
            continue;
        }
        swashm_setfuel(r->x, fuel);
        swashm_Result cr = swashm_call(r->x, f, args, s.nparams,
                                       res, s.nresults);
        checkcall(cr, injected);
        if (cr.resumable) {
            swashm_abandon(r->x);
        }
        if (out) {
            out[i] = effect(inst, m, r->x, cr, res, s.nresults);
        }
    }
}

// The oracle for calls with an injected failure, against the effects
// of the same calls without one. Calls must agree up to the first that
// differs in what it computed, after which state may have diverged.
// The failure can only have refused an allocation of memory.grow or
// table.grow, whose recovery leaves nothing different, and otherwise
// returns -1, which the module computes from: so a call that computed
// the same but left different sizes had a grow claim success it didn't
// have, or a grow that failed silently.
static void judgecalls(swashm_Module *m, Effect *want, Effect *got,
                       b32 injected)
{
    swashm_Size ne = swashm_exportcount(m);
    for (swashm_Size i = 0; i < ne; i++) {
        if (swashm_exportinfo(m, i).type.kind != SWASHM_EXTERN_FUNC) {
            continue;
        } else if (want[i].computed != got[i].computed) {
            check(injected, "a failure that never fired changed a call");
            return;
        }
        check(want[i].sizes == got[i].sizes,
              "an injected failure changed sizes but not results");
    }
}


// O2: a region of exactly the sizing functions' sum (§3.8) holds the
// store, an exec, imports matching the module's types (tags too) and the
// instance, hooked or not. Instantiation runs at fuel 0, so a start
// function, whose grows the bounds don't count, stops before its first
// step. The reference is the same in a REGION-sized region.

// A swashm_Alloc hook reserving each memory at its max, zeroed.
static void *callochook(void *, void *ptr, iz, iz size, iz max)
{
    if (!ptr) {
        return size<=max ? calloc((uz)(max ? max : 1), 1) : 0;
    } else if (!size) {
        free(ptr);
    }
    return size ? ptr : 0;
}

struct Sized {
    swashm_Result res;
    b32           skip;             // a bound was -1, or too large
};

// Instantiate m in a store in the first size bytes of block, or, for
// size 0, in exactly the sum of the bounds.
static Sized sizedrun(Arena a, swashm_Module *m, u8 *block, iz size,
                      b32 hooked)
{
    Sized             r    = {};
    swashm_Config     conf = {};
    swashm_ExecConfig ec   = {};
    conf.mempages = RAWMEMPAGES;
    conf.alloc    = hooked ? callochook : 0;
    ec.stack      = 1<<16;
    ec.frames     = 1<<10;
    swashm_Size n = swashm_importcount(m);
    if (!size) {
        iz parts[] = {swashm_storebytes(), swashm_execbytes(&ec, &conf),
                      swashm_instancebytes(m, &conf)};
        for (i32 i = 0; i < countof(parts) && !r.skip; i++) {
            r.skip = parts[i]<0 || parts[i]>REGION-16-size;
            size  += r.skip ? 0 : parts[i];
        }
        for (swashm_Size i = 0; i < n && !r.skip; i++) {
            swashm_ExternType t = swashm_importinfo(m, i).type;
            iz e = swashm_externbytes(&t, &conf);
            r.skip = e<0 || e>REGION-16-size;
            size  += r.skip ? 0 : e;
        }
        if (r.skip) {
            return r;
        }
    }

    swashm_Arena  region = {(char *)block, (char *)block + size};
    swashm_Store *s      = swashm_newstore(&region, &conf);
    swashm_Exec  *x      = s ? swashm_newexec(s, &ec) : 0;
    check(!!x, "a store or exec didn't fit its bounds");
    swashm_Extern *imports = alloc<swashm_Extern>(&a, (iz)n);
    for (swashm_Size i = 0; i < n; i++) {
        swashm_ExternType t = swashm_importinfo(m, i).type;
        swashm_Signature  g = t.sig;
        swashm_Val        zero;
        swashm_Extern    *e = imports + i;
        swashm_FuncType  *ft = 0;
        memset(&zero, 0, sizeof(zero));
        zero.type = t.type;
        switch (t.kind) {
        case SWASHM_EXTERN_FUNC:
        case SWASHM_EXTERN_TAG:
            ft = swashm_newfunctype(s, g.params, g.nparams, g.results,
                                    g.nresults);
            if (ft && t.kind==SWASHM_EXTERN_FUNC) {
                e->as.func = swashm_newfunc(s, ft, hostzero, 0);
            } else if (ft) {
                e->as.tag = swashm_newtag(s, ft);
            }
            break;
        case SWASHM_EXTERN_TABLE:
            e->as.table = swashm_newtable(s, &t, zero);
            break;
        case SWASHM_EXTERN_MEMORY:
            e->as.memory = swashm_newmemory(s, &t);
            break;
        case SWASHM_EXTERN_GLOBAL:
            e->as.global = swashm_newglobal(s, &t, zero);
            break;
        }
        e->kind = e->as.ptr ? t.kind : 0;
    }
    swashm_setfuel(x, 0);
    r.res = swashm_instantiate(x, m, imports, n);
    if (r.res.resumable) {
        swashm_abandon(x);
    }
    if (hooked) {
        swashm_release(s);
    }
    return r;
}

// The O2 oracle, at off bytes into the region block.
static void sizedcheck(Arena a, swashm_Module *m, b32 hooked, i32 off)
{
    Sized want = sizedrun(a, m, regionblock(0), REGION, hooked);
    if (want.res.status == SWASHM_OOM) {
        return;                     // more than REGION
    }
    Sized got = sizedrun(a, m, regionblock(1)+off, 0, hooked);
    if (!got.skip && (got.res.status==SWASHM_OOM ||
                      !sameresult(want.res, got.res))) {
        failresult("a region of the bounds' sum changed instantiation",
                   want.res, got.res);
    }
}


// The sweep

// The sweep tries every k up to STRIDEFROM, then steps by k/1024, so a
// sweep of n allocations takes at most about STRIDEFROM + 1024 ln(n /
// STRIDEFROM) runs: br_table.0.wasm, the suite's largest at 33,574
// allocations, takes 6,250 rather than 33,574. Below a step of s, up to
// s probes tell whether it fired.
static i32 nextk(i32 k)
{
    return k<STRIDEFROM ? k+1 : k+k/1024;
}

static void sweepload(swashm_Str wasm, iz permbound, iz scratchbound,
                      u32 flags, b32 shared)
{
    iz psize = shared ? permbound+scratchbound : permbound;
    iz ssize = shared ? 0 : scratchbound;
    swashm_Load ref = loadinto(wasm, psize, ssize, flags, 0, 0, 0).ld;
    check(ref.status != SWASHM_OOM, "OOM within the bounds");
    for (i32 k = 1, prev = 0;; prev = k, k = nextk(k)) {
        Loaded inj = loadinto(wasm, psize, ssize, flags, k, k-prev, &ref);
        judgeload(ref, inj);
        if (!inj.fired) {
            break;
        }
    }
}

static void sweep(Arena a, swashm_Str wasm)
{
    iz permbound    = SWASHM_LOAD_PERM_PER_BYTE*wasm.len +
                      SWASHM_LOAD_PERM_FIXED;
    iz scratchbound = SWASHM_LOAD_SCRATCH_PER_BYTE*wasm.len +
                      SWASHM_LOAD_SCRATCH_FIXED;
    sweepload(wasm, permbound, scratchbound, 0, 0);
    sweepload(wasm, permbound, scratchbound,
              SWASHM_LOAD_NAMES|SWASHM_LOAD_CUSTOM|SWASHM_LOAD_CANONNAN, 1);

    u8           *mem  = alloc<u8>(&a, permbound);
    swashm_Arena  perm = {(char *)mem, (char *)mem + permbound};
    swashm_Module *m   = swashm_load(&perm, swashm_Arena{}, wasm, 0).module;
    if (!m) {
        return;
    }
    b32   start = hasstart(wasm);
    Raw   r     = {};
    Arena tmp   = a;
    check(rawsetup(&r, &tmp, regionblock(0), REGION, m), "setup failed");
    Inst want = rawinstantiate(&r, m, 0, 0);
    for (i32 k = 1, prev = 0;; prev = k, k = nextk(k)) {
        tmp = a;
        check(rawsetup(&r, &tmp, regionblock(1), REGION, m), "setup failed");
        Inst got = rawinstantiate(&r, m, k, k-prev);
        judgeinst(&r, m, start, want, got);
        if (!got.fired) {
            break;
        }
    }
    sizedcheck(a, m, 0, (i32)(wasm.len & 15));    // O2
    sizedcheck(a, m, 1, (i32)(wasm.len>>4 & 15));

    if (want.res.status != SWASHM_OK) {
        return;
    }
    swashm_Size ne   = swashm_exportcount(m);
    Effect     *ref  = alloc<Effect>(&a, (iz)ne);
    Effect     *outs = alloc<Effect>(&a, (iz)ne);
    for (i32 k = 0, prev = 0;; prev = k, k = nextk(k)) {
        tmp = a;
        check(rawsetup(&r, &tmp, regionblock(1), REGION, m), "setup failed");
        Inst got = rawinstantiate(&r, m, 0, 0);
        if (!sameresult(want.res, got.res)) {
            failresult("instantiation differs", want.res, got.res);
        }
        inject(k);                  // k = 0: the reference
        rawcalls(&r, got.res.instance, m, tmp, SWEEPFUEL, k ? outs : ref, k);
        b32 hit = k && fired(k-prev);
        swashm_testset(0);
        if (k) {
            judgecalls(m, ref, outs, hit);
            if (!hit) {
                break;
            }
        }
    }
}


// One case

// Steps 4-7 for a raw module.
static void rawcase(Arena a, swashm_Module *m, b32 start, i32 k2, i32 k3,
                    u8 zsel)
{
    Raw   r0  = {};
    Raw   r1  = {};
    Arena tmp = a;
    check(rawsetup(&r0, &tmp, regionblock(0), REGION, m), "setup failed");
    Inst want = rawinstantiate(&r0, m, 0, 0);
    Arena tmp1 = tmp;
    check(rawsetup(&r1, &tmp1, regionblock(1), REGION, m), "setup failed");
    judgeinst(&r1, m, start, want, rawinstantiate(&r1, m, k2, k2));

    static i64 regions[] = {1<<12, 1<<14, 1<<16, 1<<18, 1<<20, 1<<22};
    iz size = (iz)(regions[zsel % countof(regions)] + (zsel>>3)*4096);
    size = size<REGION/2 ? size : REGION/2;
    // An import that only the larger region made is the smaller's OOM,
    // though it ends as LINKERR: the larger then links, and may run out
    // later (M11: a GC module's cage)
    tmp1 = tmp;
    b32 smallok = rawsetup(&r1, &tmp1, regionblock(1), size, m) &&
                  rawinstantiate(&r1, m, 0, 0).res.status!=SWASHM_OOM;
    swashm_Size smallmade = r1.made;
    tmp1 = tmp;
    b32 largeok = rawsetup(&r1, &tmp1, regionblock(1), 2*size, m) &&
                  rawinstantiate(&r1, m, 0, 0).res.status!=SWASHM_OOM;
    smallok = smallok && smallmade==r1.made;
    check(!smallok || largeok, "a larger region failed");

    if (want.res.status == SWASHM_OK) {
        // The reference calls in a fresh store, then r0's under injection
        swashm_Size ne   = swashm_exportcount(m);
        Effect     *ref  = alloc<Effect>(&tmp, (iz)ne);
        Effect     *outs = alloc<Effect>(&tmp, (iz)ne);
        tmp1 = tmp;
        check(rawsetup(&r1, &tmp1, regionblock(1), REGION, m),
              "setup failed");
        Inst again = rawinstantiate(&r1, m, 0, 0);
        if (!sameresult(want.res, again.res)) {
            failresult("instantiation differs", want.res, again.res);
        }
        rawcalls(&r1, again.res.instance, m, tmp1, CALLFUEL, ref, 0);
        inject(k3);
        rawcalls(&r0, want.res.instance, m, tmp, CALLFUEL, outs, 1);
        judgecalls(m, ref, outs, fired(k3));
    }
    sizedcheck(a, m, 0, k3 & 15);                  // 7, O2
    sizedcheck(a, m, 1, k2 & 15);
}

// Instantiate in a fresh store with the failafter-th allocation failing,
// which covers setup's own allocations too: those fail as SETUP_FAIL (a
// null object), which is allowed. Probes failafter times.
static Inst instantiateonce(Run *r, u8 *block, swashm_Module *m,
                            RunConfig *rc, i32 failafter)
{
    Inst i = {};
    inject(failafter);
    i32 s = setup(r, block, m, rc);
    i.fired = fired(failafter);
    i.res   = r->init;
    if (s != SETUP_OK) {
        i.res        = {};
        i.res.status = -1;
    }
    return i;
}

// Steps 4-7 for a smith module.
static void smithcase(Arena a, swashm_Module *m, b32 start, i32 k2, i32 k3,
                      u8 zsel, Stream *st)
{
    RunConfig rc = {};
    rc.fuel      = CALLFUEL;
    rc.sidefuel  = SIDEFUEL;
    static Run r0, r1;
    i32 s = setup(&r0, regionblock(0), m, &rc);
    check(s == SETUP_OK, "setup failed");
    swashm_Result want = settle(&r0, r0.init);

    Inst inj = instantiateonce(&r1, regionblock(1), m, &rc, k2);
    if (inj.res.status >= 0) {
        swashm_Result got = settle(&r1, inj.res);
        if (got.status == SWASHM_OOM) {
            // setup's imports, host memories (M7) included
            swashm_setfuel(r1.x, CALLFUEL);
            got = settle(&r1, swashm_instantiate(r1.x, m, r1.externs,
                                                 r1.nimports));
            check(got.status == want.status,
                  "instantiation after an OOM differs");
            check(!got.instance || !want.instance ||
                  (u8 *)got.instance-regionblock(1) ==
                  (u8 *)want.instance-regionblock(0),
                  "an instantiation's OOM consumed region space");
        } else if (!inj.fired) {
            check(got.status == want.status,
                  "a failure that never fired changed instantiation");
        } else {
            check(start || initoom(got) || (want.status!=SWASHM_OK &&
                                            got.status==want.status),
                  "an injected failure was swallowed by instantiate");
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
        inject(k3);
        for (i32 call = 0; call < 4; call++) {
            Args          args = genargs(st, &e);
            swashm_Val    vals[MAXRESULTS] = {};
            arm(&r0, &e, CALLFUEL, SIDEFUEL);
            swashm_Result res = settle(&r0, startcall(&r0, &e, &args, vals));
            check(res.status>=SWASHM_OK && res.status<SWASHM_BADCALL,
                  "unknown status");
            check(res.status!=SWASHM_TRAP || res.trap!=SWASHM_TRAP_INTERNAL,
                  "an internal trap");
            if (res.resumable) {
                swashm_abandon(r0.x);
            }
        }
        swashm_testset(0);
    }
    sizedcheck(a, m, 0, k3 & 15);                  // 7, O2
    sizedcheck(a, m, 1, k2 & 15);
}

extern "C" int LLVMFuzzerTestOneInput(u8 const *data, uz size)
{
    fuzzname = "fuzz_oom";
    if (size<8 || size>(uz)MAXINPUT) {
        return 0;
    }
    Arena  a     = inputarena();
    iz     len   = (iz)size;
    u8    *input = alloc<u8>(&a, len + 1);
    memcpy(input, data, size);
    if (!memcmp(input, "\0asm", 4)) {
        sweep(a, swashm_Str{input, len});
        return 0;
    }

    u8     mode  = input[0];
    i32    k     = 1 + (i32)(input[1] | (input[2]&15)<<8);  // 1..4096
    i32    k2    = 1 + input[3];
    i32    k3    = 1 + input[4];
    u8     psel  = input[5];
    u8     zsel  = input[6];
    u8    *body  = input + 7;
    iz     blen  = len - 7;

    swashm_Str wasm = {};
    if (mode & 1) {
        wasm = {body, blen};
    } else {
        SmithConfig cfg = {};
        cfg.features = SMITH_TAILCALL | SMITH_EXTCONST | SMITH_M7 | SMITH_M8 |
                       SMITH_M10 | SMITH_M11;
        Smith sm = smith(&a, body, blen, cfg);
        wasm = {sm.wasm, sm.len};
    }
    Stream st = newstream(input, len, len);     // after smith's 3.0 choice

    iz permbound    = SWASHM_LOAD_PERM_PER_BYTE*wasm.len +
                      SWASHM_LOAD_PERM_FIXED;
    iz scratchbound = SWASHM_LOAD_SCRATCH_PER_BYTE*wasm.len +
                      SWASHM_LOAD_SCRATCH_FIXED;    // at least the bound

    // 1-2: reference and injected loads, with the mode's flags
    u32 flags = (mode&2 ? SWASHM_LOAD_NAMES    : 0) |
                (mode&4 ? SWASHM_LOAD_CUSTOM   : 0) |
                (mode&8 ? SWASHM_LOAD_CANONNAN : 0);
    swashm_Load ref = loadinto(wasm, permbound, scratchbound, flags,
                               0, 0, 0).ld;
    check(ref.status != SWASHM_OOM, "OOM within the bounds");
    judgeload(ref, loadinto(wasm, permbound, scratchbound, flags,
                            k, k, &ref));

    // 3: a shared arena of P, then P + D
    iz p  = (permbound + scratchbound) * (psel & 63) / 64;
    iz d  = 1 + (permbound + scratchbound) * (psel >> 6) / 4;
    swashm_Load small = loadinto(wasm, p, 0, flags, 0, 0, 0).ld;
    swashm_Load large = loadinto(wasm, p+d, 0, flags, 0, 0, 0).ld;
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

    // 4-6: instantiation and calls
    u8           *mem  = alloc<u8>(&a, permbound);
    swashm_Arena  perm = {(char *)mem, (char *)mem + permbound};
    swashm_Module *m   = swashm_load(&perm, swashm_Arena{}, wasm, 0).module;
    check(!!m, "the module no longer loads");
    if (mode & 1) {
        rawcase(a, m, hasstart(wasm), k2, k3, zsel);
    } else {
        smithcase(a, m, hasstart(wasm), k2, k3, zsel, &st);
    }
    return 0;
}
