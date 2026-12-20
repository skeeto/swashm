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
//   8. M13, the GC host API (gcapi): swashm_moduletype, swashm_storetype,
//      swashm_importtype, swashm_arrayview and swashm_newarray, hostile
//      (out-of-range indexes, null and wrong objects, abstract and
//      forged types, negative and huge lengths, forged words, too little
//      fuel, a store of the other GC mode), in a store with its cage
//      from a gcalloc hook (smith.cpp's cagehook) or in its region, and
//      in a second with failure k4 (from k3) injected for a run of them;
//      for a smith module, instantiation in a hooked store with failure
//      k4 too (gchookedinst).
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
//     (see sizedcheck);
//   - step 8: each answer as swashm.h documents it (see gcapi); under
//     injection storetype and importtype give 0 or the reference's
//     type, and the reference's once it is over; newarray's failures
//     change nothing, and a small array fits after them; a hooked
//     instantiation is judged as step 4's; the hook sees only legal
//     requests, nothing touches what it hasn't committed, and each
//     hooked store releases its block.
// Seeds: any bytes; the suites' .wasm files with a leading odd byte for
// one case each, or as they are for a sweep. fuzz/regress/fuzz_oom has
// modules for the sweep that its other inputs lack: a name section,
// and grows that only fit the region without doubling, so the fallback
// allocations fail. Owner: M2 smith; M4 fuzz; exceptions, M10 tests;
// GC, M11 tests; the GC host API (step 8), M13 fuzz.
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

// Step 8 (M13): the GC host API, hostile and under injection

enum {
    GCTYPES = 64,                   // module types and imports tried
    GCWORDS = 16,                   // arrays kept for arrayview
};

struct GcApi {
    swashm_Store *s;
    swashm_Exec  *x;
    Cage         *cage;             // its hook's, or 0
    u8           *lo, *hi;          // its region
};

// A store in the first size bytes of block, an exec, and the hook
static GcApi gcapistore(u8 *block, iz size, u64 gcmax, Cage *cage)
{
    GcApi g = {};
    swashm_Arena  region = {(char *)block, (char *)block + size};
    swashm_Config conf   = {};
    conf.gcmax = gcmax;
    if (cage) {
        check(!cage->block, "a cage still reserved");
        conf.gcalloc    = cagehook;
        conf.gcallocctx = cage;
    }
    swashm_ExecConfig ec = {};
    ec.stack  = 1<<12;
    ec.frames = 64;
    g.s    = swashm_newstore(&region, &conf);
    g.x    = g.s ? swashm_newexec(g.s, &ec) : 0;
    g.cage = cage;
    g.lo   = block;
    g.hi   = block + size;
    check(!!g.x, "a store or exec didn't fit");
    return g;
}

// Release g's store if hooked: the hook sees the block back.
static void gcapirelease(GcApi *g)
{
    if (g->cage) {
        i32 n = g->cage->reserves;
        swashm_release(g->s);
        check(!g->cage->block && g->cage->releases==n,
              "the cage wasn't released");
    }
}

// A view of word w in g's store, as documented: empty, or a numeric
// array's inside the store's memory, of an array word.
// The largest swashm_Size: 2^31 - 1 on a 32-bit host, 2^63 - 1 else.
static constexpr swashm_Size SZMAX = (swashm_Size)((uz)-1 >> 1);

static void gcapiview(GcApi *g, swashm_ArrayView v, u64 w)
{
    if (!v.data) {
        check(!v.len && !v.size && !v.mut, "an empty array view isn't zero");
        return;
    }
    check(v.size==1 || v.size==2 || v.size==4 || v.size==8 || v.size==16,
          "an array view's element size");
    check(v.len>=0 && (u64)v.len<=0xffffffff, "an array view's length");
    u8  *p  = (u8 *)v.data;
    u8  *e  = p + (iz)v.len*v.size;
    b32  in = p>=g->lo && e<=g->hi;
    Cage *c = g->cage;
    if (c && c->block) {
        in |= p>=c->block+c->len-c->committed && e<=c->block+c->len;
    }
    check(in, "an array view outside its store's memory");
    check(swashm_gckind(g->s, w) == SWASHM_GC_ARRAY,
          "an array view of no array");
}

static void checkinfo(swashm_TypeInfo ti, i32 index)
{
    if (!ti.kind) {
        check(!ti.mut && !ti.elem && !ti.nfields && !ti.final &&
              !ti.ngroup && !ti.super, "no type's info isn't zero");
        return;
    }
    check((ti.final==0 || ti.final==1) && ti.ngroup>=1 &&
          ti.super>=-1 && ti.super<index, "a type's group or supertype");
    switch (ti.kind) {
    case SWASHM_DEF_FUNC:
        check(!ti.mut && !ti.elem && !ti.nfields, "a type's info");
        break;
    case SWASHM_DEF_STRUCT:
        check(!ti.mut && !ti.elem && ti.nfields>=0, "a struct type's info");
        break;
    case SWASHM_DEF_ARRAY:
        check((ti.mut==0 || ti.mut==1) && ti.elem && !ti.nfields,
              "an array type's info");
        break;
    default:
        check(0, "a type's kind");
    }
}

// A length for newarray: hostile now and then
static i64 gclen(Stream *st)
{
    static i64 lens[] = {
        -1, -((i64)1<<40), (i64)1<<16, (i64)1<<20, (i64)1<<28,
        0xffffffff, (i64)1<<32, (i64)1<<40, 0x7fffffffffffffff,
        (i64)0x8000000000000000u,
    };
    i32 k = below(st, 4 + countof(lens));
    return k<4 ? (i64)below(st, 1 + (k<<4)) : lens[k-4];
}

// A word for arrayview: one made, near one, or forged
static u64 gcword(Stream *st, u64 *made, i32 nmade)
{
    u64 w = nmade ? made[below(st, nmade)] : 0;
    switch (below(st, 10)) {
    case 0:  return 0;
    case 1:  return swashm_i31((i32)drawbits(st, 4));
    case 2:  return swashm_externref(1 + below(st, 1000));
    case 3:  return drawbits(st, 8);
    case 4:  return drawbits(st, 4);
    case 5:  return w + (u64)(4*below(st, 16)) - 32;
    case 6:  return w ^ (u64)1<<below(st, 64);
    case 7:  return (u64)-1;
    }
    return w;
}

// A newarray and its oracles: the documented status for the arguments
// as far as they decide it (misuse BADCALL; a non-null reference element
// with len above 0 BADCALL; a negative len BADCALL; BADCALL for nothing
// else), nothing made or paid unless OK, OUTOFFUEL only for too little
// fuel, and the exact fuel for a numeric array; OK when fit, for a
// small array with the fuel and the room it needs; an OK array zero, as
// long and wide as asked, of its type's mutability, then filled through
// its view when mutable. ti is the type's info, or kind 0 for a type
// that is no concrete array type of the store.
static swashm_Object gcnewarray(GcApi *g, swashm_Type type,
                                swashm_TypeInfo ti, i64 len, b32 fit)
{
    swashm_Call c = {};
    c.exec = g->x;
    i64 fuel = swashm_fuel(g->x);
    i64 most = (i64)((uz)-1 >> 1);      // a 32-bit host's lengths stay
    len = len>most ? most : len<-most-1 ? -most-1 : len;   // as hostile
    swashm_Object o = swashm_newarray(&c, type, (swashm_Size)len);
    check(o.status==SWASHM_OK || o.status==SWASHM_OUTOFFUEL ||
          o.status==SWASHM_OOM || o.status==SWASHM_BADCALL,
          "newarray's status");
    i32 size = elemsize(ti.elem);
    b32 bad  = ti.kind!=SWASHM_DEF_ARRAY || len<0 ||
               (!size && (ti.elem & SWASHM_NONNULL) && len);
    check(bad == (o.status==SWASHM_BADCALL),
          bad ? "newarray's misuse accepted" : "newarray's use refused");
    b32 small = !bad && size && len<=64;
    if (small && fit && arraycost(len, size)<=fuel) {
        check(o.status == SWASHM_OK, "no room for a small array");
    }
    if (o.status != SWASHM_OK) {
        check(!o.word && swashm_fuel(g->x)==fuel,
              "a failed newarray changed something");
        if (o.status==SWASHM_OUTOFFUEL && size && len<=0xffff) {
            check(arraycost(len, size) > fuel, "newarray ran out with fuel");
        }
        return o;
    }
    i64 used = fuel - swashm_fuel(g->x);
    check(swashm_fuel(g->x) >= 0, "newarray overdrew fuel");
    check(size ? used==arraycost(len, size) :
                 used==arraycost(len, 4) || used==arraycost(len, 8),
          "newarray's fuel");
    swashm_ArrayView v = swashm_arrayview(g->s, o.word);
    gcapiview(g, v, o.word);
    if (!size) {
        check(!v.data, "a view of a reference array");
        return o;
    }
    check(v.data && v.len==len && v.size==size && v.mut==ti.mut,
          "a new array's view");
    u8 *p = (u8 *)v.data;
    for (i64 i = 0; i < len*size; i++) {
        check(!p[i], "a new array isn't zero");
    }
    for (i64 i = 0; v.mut && i < len*size; i++) {
        p[i] = arraybyte(o.word, i);
    }
    return o;
}

// Re-view a made array: still as made, and as written when mutable.
static void gcreview(GcApi *g, u64 w, swashm_TypeInfo ti, i64 len)
{
    i32 size = elemsize(ti.elem);
    swashm_ArrayView v = swashm_arrayview(g->s, w);
    gcapiview(g, v, w);
    if (!size) {
        check(!v.data, "a view of a reference array");
        return;
    }
    check(v.data && v.len==len && v.size==size && v.mut==ti.mut,
          "an array's view changed");
    u8 *p = (u8 *)v.data;
    for (i64 i = 0; i < len*size; i++) {
        check(p[i] == (v.mut ? arraybyte(w, i) : 0),
              "an array's bytes changed");
    }
}

// Step 8: moduletype, storetype, importtype, arrayview and newarray,
// on store A (the reference, no injection) and B (the k-th allocation
// failing for a run of operations), both with a hooked cage or not and
// one gcmax, and on C, a store fixed in the other GC mode by the peer
// module's types (plain, as loaded without SWASHM_F_GC). Oracles:
//   - moduletype: kind 0 and all zero out of range or for another
//     object; otherwise a kind and the fields it documents, function
//     types first in smith's modules;
//   - storetype and importtype: 0 out of range, for an import that is
//     no function or tag, and for misuse (null or wrong objects); in A,
//     (ref $t) with SWASHM_NONNULL, (ref null $t) without, otherwise
//     the same; in B, under injection, 0 or A's, and A's once the
//     injection is over (types registered in prefix order are the same
//     store-relative types in any store); importtype's signature has
//     the import's arity and abstract types; in C, a GC module's struct
//     and array types are 0, and newarray in C is BADCALL;
//   - newarray and arrayview: gcnewarray's and gcapiview's oracles, for
//     the module's array types, other types, hostile lengths and fuel;
//     every word made reads back as made after the rest, and after
//     injection a small array still fits;
//   - the hook sees only legal requests (cagehook), and each hooked
//     store releases its block.
static void gcapi(swashm_Module *m, i32 k, Stream *st)
{
    static Cage cages[2];
    static u64  gcmaxes[] = {0, 128<<10, 1<<20, 8<<20};
    b32 hooked = below(st, 2);
    u64 gcmax  = gcmaxes[below(st, countof(gcmaxes))];
    for (i32 i = 0; i < countof(cages); i++) {
        cages[i].limit  = 0;
        cages[i].refuse = 0;
    }

    // moduletype, alone and hostile
    i32 ntypes = 0;
    for (; ntypes < 1<<16; ntypes++) {
        swashm_TypeInfo ti = swashm_moduletype(m, ntypes);
        checkinfo(ti, ntypes);
        if (!ti.kind) {
            break;
        }
    }
    static swashm_Size badidx[] = {     // past any index on any host
        -1, -SZMAX, SZMAX/2+1, SZMAX,
    };
    for (i32 i = 0; i < countof(badidx); i++) {
        check(!swashm_moduletype(m, badidx[i]).kind, "moduletype's range");
    }
    check(!swashm_moduletype(0, 0).kind, "moduletype of no module");
    swashm_Size nimports = swashm_importcount(m);

    // A: the reference
    GcApi a = gcapistore(regionblock(0), REGION, gcmax, hooked ? cages : 0);
    check(!swashm_moduletype((swashm_Module *)a.s, 0).kind,
          "moduletype of a store");
    i32 nt = ntypes<GCTYPES ? ntypes : GCTYPES;
    static swashm_Type     reft[GCTYPES][2];
    static swashm_TypeInfo info[GCTYPES];
    for (i32 t = 0; t < nt; t++) {
        info[t] = swashm_moduletype(m, t);
        for (i32 n = 0; n < 2; n++) {
            swashm_Type r = swashm_storetype(a.s, m, t, n);
            reft[t][n] = r;
            check(!r || ((r & SWASHM_CONCRETE) &&
                         (!(r & SWASHM_NONNULL))==n), "storetype's type");
        }
        check(!reft[t][0]==!reft[t][1] &&
              (!reft[t][0] || reft[t][1]==(reft[t][0] & ~(swashm_Type)
                                           SWASHM_NONNULL)),
              "storetype's nullable differs");
    }
    for (i32 i = 0; i < countof(badidx); i++) {
        check(!swashm_storetype(a.s, m, badidx[i], 0), "storetype's range");
    }
    check(!swashm_storetype(a.s, m, ntypes, 1), "storetype's range");
    check(!swashm_storetype(0, m, 0, 0) && !swashm_storetype(a.s, 0, 0, 0) &&
          !swashm_storetype((swashm_Store *)m, m, 0, 0) &&
          !swashm_storetype(a.s, (swashm_Module *)a.s, 0, 0),
          "storetype's misuse");
    check(!swashm_importtype(0, m, 0) && !swashm_importtype(a.s, 0, 0) &&
          !swashm_importtype((swashm_Store *)m, m, 0) &&
          !swashm_importtype(a.s, (swashm_Module *)a.s, 0) &&
          !swashm_importtype(a.s, m, -1) &&
          !swashm_importtype(a.s, m, nimports) &&
          !swashm_importtype(a.s, m, SZMAX),
          "importtype's misuse");
    i32 ni = nimports<GCTYPES ? (i32)nimports : GCTYPES;
    static swashm_Type refi[GCTYPES];
    for (i32 i = 0; i < ni; i++) {
        swashm_Port      p  = swashm_importinfo(m, i);
        swashm_FuncType *ft = swashm_importtype(a.s, m, i);
        b32 fn = p.type.kind==SWASHM_EXTERN_FUNC ||
                 p.type.kind==SWASHM_EXTERN_TAG;
        check(fn || !ft, "importtype of no function or tag");
        check(fn ? p.typeidx>=0 && p.typeidx<ntypes : p.typeidx==-1,
              "an import's type index");
        refi[i] = ft ? swashm_reftype(ft, 0) : 0;
        swashm_TypeInfo ti = fn ? swashm_moduletype(m, p.typeidx) :
                                  swashm_TypeInfo{};
        check(!fn || ti.kind==SWASHM_DEF_FUNC, "an import's type kind");
        if (ft) {
            // moduletype's promise: newfunctype makes this very type if
            // and only if it is final, alone in its group and without a
            // supertype (signatures naming no concrete type, which would
            // need translating, only)
            swashm_Signature y = p.type.sig;
            b32 plain = 1;
            for (i32 j = 0; j < y.nparams+y.nresults; j++) {
                swashm_Type v = j<y.nparams ? y.params[j] :
                                              y.results[j-y.nparams];
                plain &= !(v & SWASHM_CONCRETE);
            }
            swashm_FuncType *nf = plain ? swashm_newfunctype(a.s,
                y.params, y.nparams, y.results, y.nresults) : 0;
            b32 single = ti.final && ti.ngroup==1 && ti.super<0;
            check(!nf || (nf==ft)==single, "newfunctype vs. moduletype's "
                  "final singleton");
        }
        if (ft) {
            swashm_Signature x = swashm_signature(ft);
            swashm_Signature y = p.type.sig;
            check(refi[i] && x.nparams==y.nparams && x.nresults==y.nresults,
                  "importtype's arity");
            for (i32 j = 0; j < x.nparams+x.nresults; j++) {
                swashm_Type u = j<x.nparams ? x.params[j] :
                                              x.results[j-x.nparams];
                swashm_Type v = j<x.nparams ? y.params[j] :
                                              y.results[j-x.nparams];
                check(u==v || ((u & SWASHM_CONCRETE) &&
                               (v & SWASHM_CONCRETE)),
                      "importtype's signature");
            }
        }
    }

    // A's arrays, with fuel from the input
    static i64 fuels[] = {0, 1, 3, CALLFUEL};
    swashm_setfuel(a.x, fuels[below(st, countof(fuels))]);
    u64             made[GCWORDS]     = {};
    swashm_TypeInfo madeinfo[GCWORDS] = {};
    i64             madelen[GCWORDS]  = {};
    i32             nmade = 0;
    i64             abytes = 0;         // made in A, roughly
    i64             roomy  = gcmax ? (i64)gcmax/4 : 1<<20;
    b32             cage   = !hooked || gcmax;  // a hook reserves it
    for (i32 n = 0; n < 8 && nt; n++) {
        i32 t = below(st, nt);
        i64 len = gclen(st);
        swashm_TypeInfo ti = reft[t][0] ? info[t] : swashm_TypeInfo{};
        swashm_Type ty = reft[t][below(st, 2)];
        if (!ty) {
            ty = (swashm_Type)drawbits(st, 8);
            ti = {};
            if (ty & SWASHM_CONCRETE) {
                continue;           // maybe an array type of the store
            }
        }
        swashm_Object o = gcnewarray(&a, ty, ti, len, cage && abytes<roomy);
        if (o.status == SWASHM_OK) {
            abytes += 12 + len*(elemsize(ti.elem) ? elemsize(ti.elem) : 8);
        }
        if (o.status==SWASHM_OK && nmade<GCWORDS) {
            made[nmade]     = o.word;
            madeinfo[nmade] = ti;
            madelen[nmade]  = len;
            nmade++;
        }
    }
    // misuse: no call, no exec, the wrong object, abstract types
    swashm_Call bc = {};
    check(swashm_newarray(0, 0, 0).status == SWASHM_BADCALL &&
          swashm_newarray(&bc, 0, 0).status == SWASHM_BADCALL,
          "newarray's misuse accepted");
    bc.exec = (swashm_Exec *)a.s;
    check(swashm_newarray(&bc, reft[0][0], 0).status == SWASHM_BADCALL,
          "newarray on a store as exec");
    static swashm_Type abstract[] = {
        SWASHM_I32, SWASHM_V128, SWASHM_ARRAYREF,
        SWASHM_ARRAYREF|SWASHM_NONNULL, SWASHM_FUNCREF, SWASHM_ANYREF,
        SWASHM_CONCRETE|SWASHM_NONNULL|((swashm_Type)1<<40),
    };
    for (i32 i = 0; i < countof(abstract); i++) {
        gcnewarray(&a, abstract[i], swashm_TypeInfo{}, 1, 1);
    }
    for (i32 n = 0; n < 12; n++) {
        u64 w = gcword(st, made, nmade);
        gcapiview(&a, swashm_arrayview(a.s, w), w);
    }
    check(!swashm_arrayview((swashm_Store *)m, made[0]).data &&
          !swashm_arrayview(0, made[0]).data, "arrayview's misuse");

    // B: the same under injection, its first failure at k
    GcApi b = gcapistore(regionblock(1), REGION, gcmax, hooked ? cages+1 : 0);
    swashm_setfuel(b.x, CALLFUEL);
    u64             bmade[GCWORDS] = {};
    swashm_TypeInfo binfo[GCWORDS] = {};
    i64             blen[GCWORDS]  = {};
    i32             nb = 0;
    i64             bytes = 0;
    i32             tried[8];       // types storetype took, or -1
    for (i32 n = 0; n < 8; n++) {
        tried[n] = -1;
    }
    inject(k);
    for (i32 n = 0; n < 8; n++) {
        if (!nt) {
            break;
        } else if (below(st, 2)) {
            i32 t = below(st, nt);
            i32 j = below(st, 2);
            swashm_Type r = swashm_storetype(b.s, m, t, j);
            check(!r || r==reft[t][j], "storetype differs under injection");
            tried[n] = t;
        } else if (ni && below(st, 2)) {
            i32 i = below(st, ni);
            swashm_FuncType *ft = swashm_importtype(b.s, m, i);
            check(!ft || swashm_reftype(ft, 0)==refi[i],
                  "importtype differs under injection");
        } else {
            // B's own type: registered here, under injection too
            i32 t = below(st, nt);
            i64 len = gclen(st);
            swashm_Type r = swashm_storetype(b.s, m, t, 0);
            check(!r || r==reft[t][0], "storetype differs under injection");
            tried[n] = t;
            if (!r) {
                continue;
            }
            swashm_Object o = gcnewarray(&b, r, info[t], len, 0);
            if (o.status == SWASHM_OK) {
                bytes += 12 + len*(elemsize(info[t].elem) ?
                                   elemsize(info[t].elem) : 8);
            }
            if (o.status==SWASHM_OK && nb<GCWORDS) {
                bmade[nb] = o.word;
                binfo[nb] = info[t];
                blen[nb]  = len;
                nb++;
            }
        }
    }
    fired(k);                       // clears the injection
    for (i32 n = 0; n < 8; n++) {
        if (tried[n] >= 0) {
            i32 t = tried[n];
            check(swashm_storetype(b.s, m, t, 0) == reft[t][0],
                  "storetype differs after injection");
        }
    }
    // a small array of an array type of A's fits B after injection, but
    // in a hooked cage of 4 GiB (gcmax 0), which no hook here reserves,
    // or past a quarter of gcmax
    for (i32 t = 0; t < nt; t++) {
        if (info[t].kind!=SWASHM_DEF_ARRAY || !reft[t][0] ||
            (!elemsize(info[t].elem) && (info[t].elem & SWASHM_NONNULL))) {
            continue;
        }
        swashm_Type r = swashm_storetype(b.s, m, t, 0);
        check(r == reft[t][0], "storetype differs after injection");
        swashm_Object o = gcnewarray(&b, r, info[t], 1, cage && bytes<roomy);
        check(o.status==SWASHM_OK || !cage || bytes>=roomy,
              "no room for an array after injection");
        break;
    }

    // C: a store in the plain mode (the peer's types) refuses GC types
    GcApi c = gcapistore(regionblock(2), 1<<20, 0, 0);
    swashm_Module *peer = peermodule(0);
    check(!!swashm_storetype(c.s, peer, 0, 0), "the peer's type");
    for (i32 t = 0; t < nt; t++) {
        if (info[t].kind==SWASHM_DEF_STRUCT ||
            info[t].kind==SWASHM_DEF_ARRAY) {
            check(!swashm_storetype(c.s, m, t, 0),
                  "a plain store took a GC type");
        }
        if (reft[t][0]) {
            swashm_Call cc = {};
            cc.exec = c.x;
            check(swashm_newarray(&cc, reft[t][0], 0).status==SWASHM_BADCALL,
                  "newarray in a plain store");
        }
    }

    // Every word made reads back as made, in A and B, and in no other
    for (i32 i = 0; i < nmade; i++) {
        gcreview(&a, made[i], madeinfo[i], madelen[i]);
        check(!swashm_arrayview(c.s, made[i]).data,
              "a view in another store");
    }
    for (i32 i = 0; i < nb; i++) {
        gcreview(&b, bmade[i], binfo[i], blen[i]);
        check(!swashm_arrayview(c.s, bmade[i]).data,
              "a view in another store");
    }
    gcapirelease(&a);
    gcapirelease(&b);
}

// Step 8 for a smith module (M13): instantiation in a store whose cage a
// gcalloc hook reserves (a gcmax from the input), the reference, then
// in a fresh one with the k-th allocation failing (the cage's reservation
// and commits among them), judged as step 4 judges; each store releases
// its block to the hook.
static void gchookedinst(swashm_Module *m, b32 start, i32 k, Stream *st)
{
    static Cage cages[2];
    static u64  gcmaxes[] = {0, 128<<10, 1<<20, 8<<20};
    static Run  r0, r1;
    RunConfig rc = {};
    rc.fuel      = CALLFUEL;
    rc.sidefuel  = SIDEFUEL;
    rc.gcmax     = gcmaxes[below(st, countof(gcmaxes))];
    rc.cage      = cages;
    check(setup(&r0, regionblock(0), m, &rc) == SETUP_OK, "setup failed");
    swashm_Result want = settle(&r0, r0.init);
    rc.cage = cages + 1;
    Inst inj = instantiateonce(&r1, regionblock(1), m, &rc, k);
    if (inj.res.status >= 0) {
        swashm_Result got = settle(&r1, inj.res);
        if (got.status == SWASHM_OOM) {
            swashm_setfuel(r1.x, CALLFUEL);
            got = settle(&r1, swashm_instantiate(r1.x, m, r1.externs,
                                                 r1.nimports));
            check(got.status == want.status,
                  "a hooked instantiation after an OOM differs");
        } else if (!inj.fired) {
            check(got.status == want.status,
                  "a failure that never fired changed a hooked instantiation");
        } else {
            check(start || initoom(got) || (want.status!=SWASHM_OK &&
                                            got.status==want.status),
                  "an injected failure was swallowed by a hooked instantiate");
        }
        if (got.resumable) {
            swashm_abandon(r1.x);
        }
    }
    if (want.resumable) {
        swashm_abandon(r0.x);
    }
    Run *runs[] = {&r0, &r1};
    for (i32 i = 0; i < countof(runs); i++) {
        if (runs[i]->store) {
            swashm_release(runs[i]->store);
        }
    }
    check(!cages[0].block && !cages[1].block, "a hooked cage not released");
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

    // 8 (M13): the GC host API, its failure index from k3's
    i32 k4 = 1 + (k3 - 1)%24;
    gcapi(m, k4, &st);
    if (!(mode & 1)) {
        gchookedinst(m, hasstart(wasm), k4, &st);
    }
    return 0;
}
