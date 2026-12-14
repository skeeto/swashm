// fuzz_diff.cpp: swashm against wasm3 and wabt's interpreter (§9.5)
//
// Input: smith's bytes with config.diff (fuzz/smith.cpp): no imports,
// canonical NaNs wherever the specification leaves a payload open, a
// max on every memory and table, and a small call budget. Then the
// harness's choices: the calls and their arguments (references null).
// The module runs in swashm (optimized, CALLFUEL per call) and in each
// reference engine built in:
//   wasm3     with -DSWASHM_DIFF_WASM3 (CMake SWASHM_FUZZ_WASM3), 2.0
//             without SIMD, linked from an out-of-tree libm3.a built
//             with -Dd_m3GuardedMemory=0; it sits out every module that
//             uses v128 (Smith.simd); the wasm3 checkout in use runs
//             return_call, return_call_indirect and extended constants,
//             and multi-memory, memory64 and table64, so modules with
//             those take part (an active data segment out of bounds,
//             which smith makes in i64 memories, is no trap in wasm3:
//             it drops out);
//   wabt      with -DSWASHM_DIFF_WABT (CMake SWASHM_FUZZ_WABT), libwabt's
//             interpreter in process, its features cut back to 2.0, SIMD
//             included, plus tail calls, extended constants,
//             multi-memory, memory64 and relaxed SIMD for a module that
//             uses them (Smith.features; smith keeps global.get of
//             defined globals out of constant expressions under
//             config.diff, which wabt rejects, and of relaxed SIMD
//             generates only the 14 instructions that alias 2.0's,
//             since wabt fuses madd and gets the dot product's add
//             form wrong, §11.5).
// Each instantiates (the start function included), then makes the same
// export calls, each with the budget reset. Oracles, each a trap after
// both outcomes on stderr:
//   - every engine instantiates, or traps, as swashm does;
//   - every call completes or traps as in swashm, and a completed call
//     has the same results: integers exactly, floats exactly or both
//     NaN, references by nullness, v128 exactly (where the payload is
//     open smith fixed up each NaN lane in the module, and the rest is
//     deterministic: in strict operations, canonical operands make any
//     result NaN but +-canonical a difference, the specification's
//     canonical rule; in loose ones, payload-carrying operands, only a
//     non-arithmetic NaN differs, the arithmetic rule);
//   - after each call, every memory and the numeric globals (v128
//     exactly) are the same.
// Comparison stops for the input, without a verdict, once any engine
// runs out of resources: swashm OUTOFFUEL or EXHAUSTED, wasm3 "stack
// overflow" or an error that is no trap, wabt "call stack exhausted",
// since the engines' limits differ; that engine drops out and the rest
// go on; when swashm drops out, the first engine left stands in as the
// base. Built without either engine, fuzz_diff compares swashm with
// itself, plain against optimized, which keeps it building and running
// everywhere. With wasm3 built in, smith avoids the shapes wasm3 gets
// wrong (config.wasm3: br_if out of a multi-value block, not taken;
// blocks of two or more params; a signaling NaN out of an f32 block).
// fuzz/campaign.sh -3 builds it so.
// Seeds: any bytes. Run with
// ASAN_OPTIONS=detect_container_overflow=0 when wabt is in, since
// libwabt.a is not instrumented. Owner: M2 smith; SIMD, M3 smith;
// memories, M7 smith; relaxed SIMD, M8 relaxed.
//
// The swashm side keeps house style; the engines' sides are written as
// their APIs demand.
//
// This is free and unencumbered software released into the public domain.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../swashm.h"
#include "../swashm_test.h"
#include "smith.cpp"

#ifdef SWASHM_DIFF_WASM3
#  include <wasm3.h>
#endif
#ifdef SWASHM_DIFF_WABT
#  include <wabt/binary-reader.h>
#  include <wabt/feature.h>
#  include <wabt/interp/binary-reader-interp.h>
#  include <wabt/interp/interp.h>
#endif

enum {
    R_OK,
    R_TRAP,
    R_SKIP,                         // resources ran out: stop comparing
};

// One engine's outcome of a call or instantiation, in swashm's types.
// A v128 is its image's low half in vals, its high half in hi.
struct Res {
    i32         status;             // R_*
    u64         vals[MAXRESULTS];
    u64         hi[MAXRESULTS];
    swashm_Type types[MAXRESULTS];
    i32         n;
    char        message[96];
};

// The engine-independent state: memories and numeric globals.
struct DiffState {
    u64 mem;
    u64 globals;
};

static void setmessage(Res *r, char const *s)
{
    iz len = (iz)strlen(s);
    len = len<countof(r->message)-1 ? len : countof(r->message)-1;
    memcpy(r->message, s, (uz)len);
    r->message[len] = 0;
}

static b32 isnan32(u64 v)
{
    return (v & 0x7f800000)==0x7f800000 && (v & 0x007fffff);
}

static b32 isnan64(u64 v)
{
    return (v & 0x7ff0000000000000)==0x7ff0000000000000 &&
           (v & 0x000fffffffffffff);
}

// Whether results agree. A v128 agrees bit for bit: where the payload is
// open smith fixed up each NaN lane of the result in the module, and
// every other lane is deterministic. A strict operation (smith_simd.cpp)
// had its NaN operand lanes made canonical, so the specification allows
// only +-canonical NaN lanes, which smith made +canonical; any other NaN
// differs. A loose one had each arithmetic NaN lane made canonical, so
// exactness checks the arithmetic rule alone: a non-arithmetic NaN
// differs, a non-canonical arithmetic one where nan:canonical is due
// does not.
static b32 sameval(swashm_Type t, u64 a, u64 b, u64 ahi, u64 bhi)
{
    switch (t) {
    case SWASHM_F32:  return a==b || (isnan32(a) && isnan32(b));
    case SWASHM_F64:  return a==b || (isnan64(a) && isnan64(b));
    case SWASHM_V128: return a==b && ahi==bhi;
    }
    return a == b;
}

static void sayres(char const *name, Res *r)
{
    fprintf(stderr, "  %-6s status %d", name, r->status);
    for (i32 i = 0; i < r->n; i++) {
        if (r->types[i] == SWASHM_V128) {
            fprintf(stderr, " %016llx:%016llx", (unsigned long long)r->hi[i],
                    (unsigned long long)r->vals[i]);
        } else {
            fprintf(stderr, " %llx", (unsigned long long)r->vals[i]);
        }
    }
    fprintf(stderr, "%s%s\n", r->message[0] ? " " : "", r->message);
}

static void compare(char const *base, char const *engine, Res *s, Res *o,
                    i32 call)
{
    b32 same = s->status == o->status;
    if (same && s->status==R_OK) {
        same = s->n == o->n;
        for (i32 i = 0; same && i < s->n; i++) {
            same = sameval(s->types[i], s->vals[i], o->vals[i],
                           s->hi[i], o->hi[i]);
        }
    }
    if (!same) {
        fprintf(stderr, "fuzz_diff: %s and %s differ at call %d"
                " (-1: instantiate)\n", base, engine, call);
        sayres(base, s);
        sayres(engine, o);
        __builtin_trap();
    }
}

static void comparestate(char const *base, char const *engine,
                         DiffState a, DiffState b, i32 call)
{
    if (a.mem!=b.mem || a.globals!=b.globals) {
        fprintf(stderr, "fuzz_diff: %s and %s states differ after call"
                " %d: memory %s, globals %s\n", base, engine, call,
                a.mem==b.mem ? "same" : "differs",
                a.globals==b.globals ? "same" : "differs");
        __builtin_trap();
    }
}

static u64 hashbytes(u8 *p, iz len)
{
    u64 h = mix64(0x100, (u64)len);
    for (iz i = 0; i < len; i += 8) {
        u64 w = 0;
        memcpy(&w, p+i, (uz)(len-i<8 ? len-i : 8));
        h = mix64(h, w);
    }
    return h;
}

// A global for the state hash: NaNs by class, references by nullness,
// v128 exactly (both halves, hi for its high one).
static u64 globalword(swashm_Type t, u64 v, u64 hi)
{
    switch (t) {
    case SWASHM_F32:       return isnan32(v) ? 0x7fc00000 : v;
    case SWASHM_F64:       return isnan64(v) ? 0x7ff8000000000000 : v;
    case SWASHM_V128:      return mix64(v, hi);
    case SWASHM_FUNCREF:
    case SWASHM_EXTERNREF: return !!v;
    }
    return v;
}

struct Halves {
    u64 lo;
    u64 hi;
};

static Halves halves(u8 *image)
{
    Halves h = {};
    memcpy(&h.lo, image, 8);
    memcpy(&h.hi, image+8, 8);
    return h;
}

// The exports smith made, by name, for the engines that look up names.
struct Names {
    char func[MAXEXPORTS][16];      // by Exports index
    char global[MAXEXPORTS][16];    // numeric globals, in export order
    i32  nglobals;
    i32  nmems;                     // memories ("mem", "mem1", ...), all
};                                  //   defined, in index order

// wasm3 cannot read reference globals, so states leave them out.
static b32 isreftype(swashm_Type t)
{
    return t==SWASHM_FUNCREF || t==SWASHM_EXTERNREF;
}

static void cname(char *dst, swashm_Str s)
{
    iz len = s.len<15 ? s.len : 15;
    memcpy(dst, s.data, (uz)len);
    dst[len] = 0;
}

static Names namesof(swashm_Module *m, Exports *e)
{
    Names n = {};
    for (i32 i = 0; i < e->n; i++) {
        cname(n.func[i], swashm_exportinfo(m, e->index[i]).name);
    }
    swashm_Size ne = swashm_exportcount(m);
    for (swashm_Size i = 0; i<ne && n.nglobals<MAXEXPORTS; i++) {
        swashm_Port p = swashm_exportinfo(m, i);
        if (p.type.kind==SWASHM_EXTERN_GLOBAL && !isreftype(p.type.type)) {
            cname(n.global[n.nglobals++], p.name);
        } else if (p.type.kind == SWASHM_EXTERN_MEMORY) {
            n.nmems++;
        }
    }
    return n;
}


// swashm

static Res swashmres(Run *r, swashm_Result res, swashm_Val *vals, i32 n)
{
    checktop(r->x, res);
    Res o = {};
    switch (res.status) {
    case SWASHM_OK:
        o.status = R_OK;
        o.n      = n;
        for (i32 i = 0; i < n; i++) {
            o.types[i] = vals[i].type;
            o.vals[i]  = vals[i].type==SWASHM_FUNCREF ? !!vals[i].as.func
                       : vals[i].type==SWASHM_EXTERNREF ? !!vals[i].as.ref
                       : valbits(vals[i]);
            if (vals[i].type == SWASHM_V128) {
                Halves h  = halves(vals[i].as.v128.bytes);
                o.vals[i] = h.lo;
                o.hi[i]   = h.hi;
            }
        }
        break;
    case SWASHM_TRAP:
        o.status = R_TRAP;
        break;
    default:
        o.status = R_SKIP;
    }
    if (res.status != SWASHM_OK) {
        char buf[96];
        snprintf(buf, sizeof(buf), "%.*s", (int)res.message.len,
                 (char *)res.message.data);
        setmessage(&o, buf);
    }
    (void)r;
    return o;
}

static DiffState swashmstate(Run *r)
{
    DiffState   s  = {};
    s.mem          = 0x100;
    s.globals      = 0x100;
    swashm_Size ne = swashm_exportcount(r->module);
    for (swashm_Size i = 0; i < ne; i++) {
        swashm_Extern e = swashm_exportat(r->inst, i);
        if (e.kind == SWASHM_EXTERN_MEMORY) {
            swashm_Str b = swashm_membytes(e.as.memory);
            s.mem = mix64(s.mem, hashbytes(b.data, b.len));
        } else if (e.kind == SWASHM_EXTERN_GLOBAL) {
            swashm_Val v = swashm_globalget(e.as.global);
            Halves     h = halves(v.as.v128.bytes);
            if (v.type != SWASHM_V128) {
                h.lo = valbits(v);
            }
            if (!isreftype(v.type)) {
                s.globals = mix64(s.globals, globalword(v.type, h.lo, h.hi));
            }
        }
    }
    return s;
}


#ifdef SWASHM_DIFF_WASM3
// wasm3

struct W3 {
    IM3Environment env;
    IM3Runtime     rt;
    IM3Module      mod;
};

static b32 w3trap(M3Result err)
{
    return !strncmp(err, "[trap]", 6) && strcmp(err, m3Err_trapStackOverflow);
}

static Res w3err(M3Result err)
{
    Res r = {};
    r.status = w3trap(err) ? R_TRAP : R_SKIP;
    setmessage(&r, err);
    return r;
}

static Res w3open(W3 *w, u8 *wasm, iz len)
{
    Res r = {};
    w->env = m3_NewEnvironment();
    w->rt  = m3_NewRuntime(w->env, 8<<20, 0);
    check(w->env && w->rt, "wasm3: out of memory");
    M3Result err = m3_ParseModule(w->env, &w->mod, wasm, (uint32_t)len);
    if (err) {
        return w3err(err);
    }
    err = m3_LoadModule(w->rt, w->mod);
    if (err) {
        w->mod = 0;
        return w3err(err);
    }
    err = m3_RunStart(w->mod);
    return err ? w3err(err) : r;
}

static void w3close(W3 *w)
{
    if (w->rt) m3_FreeRuntime(w->rt);
    if (w->env) m3_FreeEnvironment(w->env);
    *w = {};
}

static void w3budget(W3 *w)
{
    IM3Global g = m3_FindGlobal(w->mod, "budget");
    if (g) {
        M3TaggedValue v = {};
        v.type      = c_m3Type_i32;
        v.value.i32 = (uint32_t)budgetvalue;
        check(!m3_SetGlobal(g, &v), "wasm3: cannot reset budget");
    }
}

static swashm_Type w3type(M3ValueType t)
{
    switch (t) {
    case c_m3Type_i32:       return SWASHM_I32;
    case c_m3Type_i64:       return SWASHM_I64;
    case c_m3Type_f32:       return SWASHM_F32;
    case c_m3Type_f64:       return SWASHM_F64;
    case c_m3Type_funcref:   return SWASHM_FUNCREF;
    case c_m3Type_externref: return SWASHM_EXTERNREF;
    default:                 return 0;
    }
}

static Res w3call(W3 *w, char const *name, Args *a)
{
    IM3Function f   = 0;
    M3Result    err = m3_FindFunctionIn(&f, w->mod, name);
    if (err) {
        return w3err(err);
    }
    union Slot { uint32_t i32; uint64_t i64; float f32; double f64;
                 void const *ref; };
    Slot        args[MAXPARAMS] = {};
    void const *argp[MAXPARAMS] = {};
    for (i32 i = 0; i < a->n; i++) {
        swashm_Val v = a->v[i];
        switch (v.type) {
        case SWASHM_I32: args[i].i32 = (uint32_t)v.as.i32;           break;
        case SWASHM_I64: args[i].i64 = (uint64_t)v.as.i64;           break;
        case SWASHM_F32: memcpy(&args[i].f32, &v.as.f32, 4);        break;
        case SWASHM_F64: memcpy(&args[i].f64, &v.as.f64, 8);        break;
        default:         args[i].ref = 0;
        }
        argp[i] = args + i;
    }
    w3budget(w);
    err = m3_Call(f, (uint32_t)a->n, argp);
    if (err) {
        return w3err(err);
    }
    Res      r  = {};
    uint32_t nr = m3_GetRetCount(f);
    check(nr <= MAXRESULTS, "wasm3: too many results");
    Slot        rets[MAXRESULTS] = {};
    void const *retp[MAXRESULTS] = {};
    for (uint32_t i = 0; i < nr; i++) {
        retp[i] = rets + i;
    }
    err = m3_GetResults(f, nr, retp);
    if (err) {
        return w3err(err);
    }
    r.n = (i32)nr;
    for (uint32_t i = 0; i < nr; i++) {
        swashm_Type t = w3type(m3_GetRetType(f, i));
        u64         v = 0;
        switch (t) {
        case SWASHM_I32: v = rets[i].i32;                        break;
        case SWASHM_I64: v = rets[i].i64;                        break;
        case SWASHM_F32: { u32 b; memcpy(&b, &rets[i].f32, 4); v = b; } break;
        case SWASHM_F64: memcpy(&v, &rets[i].f64, 8);            break;
        default:         v = !!rets[i].ref;
        }
        r.types[i] = t;
        r.vals[i]  = v;
    }
    return r;
}

static DiffState w3state(W3 *w, Names *n)
{
    DiffState s = {};
    s.mem = 0x100;
    for (i32 i = 0; i < n->nmems; i++) {
        size_t size = 0;
        u8    *mem  = m3_GetMemory(w->mod, &size, (u32)i);  // 0 when empty
        s.mem = mix64(s.mem, hashbytes(mem, mem ? (iz)size : 0));
    }
    s.globals = 0x100;
    for (i32 i = 0; i < n->nglobals; i++) {
        IM3Global     g = m3_FindGlobal(w->mod, n->global[i]);
        M3TaggedValue v = {};
        check(g && !m3_GetGlobal(g, &v), "wasm3: a global is missing");
        swashm_Type t = w3type(v.type);
        u64         x = 0;
        switch (t) {
        case SWASHM_I32: x = v.value.i32;                          break;
        case SWASHM_I64: x = v.value.i64;                          break;
        case SWASHM_F32: { u32 b; memcpy(&b, &v.value.f32, 4); x = b; } break;
        case SWASHM_F64: memcpy(&x, &v.value.f64, 8);              break;
        default:         x = !!v.value.ref;
        }
        s.globals = mix64(s.globals, globalword(t, x, 0));
    }
    return s;
}
#endif


#ifdef SWASHM_DIFF_WABT
// wabt's interpreter

namespace wi = wabt::interp;

struct Wb {
    wi::Store         *store;
    wi::Instance::Ptr  inst;
    wi::Module::Ptr    mod;
};

// 2.0 with SIMD, and the 3.0 features the module uses (Smith.features).
static wabt::Features wbfeatures(u32 uses)
{
    wabt::Features f;
    f.disable_exceptions();
    f.disable_tail_call();
    f.disable_memory64();
    f.disable_multi_memory();
    f.disable_extended_const();
    f.disable_relaxed_simd();
    f.disable_threads();
    f.disable_function_references();
    f.disable_gc();
    f.disable_code_metadata();
    f.disable_custom_page_sizes();
    f.disable_compact_imports();
    f.disable_wide_arithmetic();
    f.enable_mutable_globals();
    f.enable_sat_float_to_int();
    f.enable_sign_extension();
    f.enable_simd();
    f.enable_multi_value();
    f.enable_bulk_memory();
    f.enable_reference_types();
    if (uses & SMITH_TAILCALL) {
        f.enable_tail_call();
    }
    if (uses & SMITH_EXTCONST) {
        f.enable_extended_const();
    }
    if (uses & SMITH_MULTIMEMORY) {
        f.enable_multi_memory();
    }
    if (uses & SMITH_MEMORY64) {
        f.enable_memory64();
    }
    if (uses & SMITH_RELAXEDSIMD) {
        f.enable_relaxed_simd();
    }
    return f;
}

static Res wbtrap(wi::Trap::Ptr &trap)
{
    Res         r = {};
    std::string m = trap ? trap->message() : std::string("failed");
    r.status = m.find("call stack exhausted")!=std::string::npos ||
               m.find("stack overflow")!=std::string::npos ? R_SKIP : R_TRAP;
    setmessage(&r, m.c_str());
    return r;
}

static Res wbopen(Wb *w, u8 *wasm, iz len, u32 uses)
{
    Res            r = {};
    wabt::Features f = wbfeatures(uses);
    w->store = new wi::Store(f);
    wabt::ReadBinaryOptions options(f, 0, false, true, false);
    wabt::Errors    errors;
    wi::ModuleDesc  desc;
    if (wabt::Failed(wi::ReadBinaryInterp("smith", wasm, (uz)len, options,
                                          &errors, &desc))) {
        r.status = R_SKIP;
        setmessage(&r, "wabt rejected the module");
        return r;
    }
    w->mod = wi::Module::New(*w->store, desc);
    wi::RefVec        imports;
    wi::Trap::Ptr     trap;
    w->inst = wi::Instance::Instantiate(*w->store, w->mod.ref(), imports,
                                        &trap);
    if (!w->inst) {
        return wbtrap(trap);
    }
    return r;
}

static void wbclose(Wb *w)
{
    w->inst.reset();
    w->mod.reset();
    delete w->store;
    w->store = 0;
}

static swashm_Type wbtype(wabt::Type t)
{
    switch (t) {
    case wabt::Type::I32:       return SWASHM_I32;
    case wabt::Type::I64:       return SWASHM_I64;
    case wabt::Type::F32:       return SWASHM_F32;
    case wabt::Type::F64:       return SWASHM_F64;
    case wabt::Type::V128:      return SWASHM_V128;
    case wabt::Type::FuncRef:   return SWASHM_FUNCREF;
    case wabt::Type::ExternRef: return SWASHM_EXTERNREF;
    default:                    return 0;
    }
}

// The value's bits, a v128's in two halves of its image (wabt keeps the
// little-endian image, on little-endian hosts like ours).
static Halves wbbits(swashm_Type t, wi::Value v)
{
    Halves h = {};
    switch (t) {
    case SWASHM_I32: h.lo = v.Get<u32>();  break;
    case SWASHM_I64: h.lo = v.Get<u64>();  break;
    case SWASHM_F32: { float x = v.Get<float>(); u32 b; memcpy(&b, &x, 4);
                       h.lo = b; } break;
    case SWASHM_F64: { double x = v.Get<double>(); memcpy(&h.lo, &x, 8); }
                     break;
    case SWASHM_V128: { ::v128 x = v.Get<::v128>(); h = halves(x.v); } break;
    default: h.lo = v.Get<wi::Ref>() != wi::Ref::Null;
    }
    return h;
}

// The export's Ref by name and kind.
static wi::Ref wbexport(Wb *w, char const *name, wabt::ExternalKind kind)
{
    auto &types = w->mod->export_types();
    for (uz i = 0; i < types.size(); i++) {
        if (types[i].name==name && types[i].type->kind==kind) {
            return w->inst->exports()[i];
        }
    }
    return wi::Ref::Null;
}

static void wbbudget(Wb *w)
{
    wi::Ref ref = wbexport(w, "budget", wabt::ExternalKind::Global);
    if (ref != wi::Ref::Null) {
        auto g = w->store->UnsafeGet<wi::Global>(ref);
        g->UnsafeSet(wi::Value::Make((u32)budgetvalue));
    }
}

static Res wbcall(Wb *w, char const *name, Args *a)
{
    wi::Ref ref = wbexport(w, name, wabt::ExternalKind::Func);
    check(ref != wi::Ref::Null, "wabt: a function is missing");
    auto        f = w->store->UnsafeGet<wi::Func>(ref);
    wi::Values  params, results;
    for (i32 i = 0; i < a->n; i++) {
        swashm_Val v = a->v[i];
        switch (v.type) {
        case SWASHM_I32: params.push_back(wi::Value::Make((u32)v.as.i32)); break;
        case SWASHM_I64: params.push_back(wi::Value::Make((u64)v.as.i64)); break;
        case SWASHM_F32: {
            float x; memcpy(&x, &v.as.f32, 4);
            params.push_back(wi::Value::Make(x));
        } break;
        case SWASHM_F64: {
            double x; memcpy(&x, &v.as.f64, 8);
            params.push_back(wi::Value::Make(x));
        } break;
        case SWASHM_V128: {
            ::v128 x; memcpy(x.v, v.as.v128.bytes, 16);
            params.push_back(wi::Value::Make(x));
        } break;
        default:
            params.push_back(wi::Value::Make(wi::Ref::Null));
        }
    }
    wbbudget(w);
    wi::Trap::Ptr trap;
    if (wabt::Failed(f->Call(*w->store, params, results, &trap))) {
        return wbtrap(trap);
    }
    Res   r  = {};
    auto &rt = f->type().results;
    r.n = (i32)rt.size();
    check(r.n <= MAXRESULTS, "wabt: too many results");
    for (i32 i = 0; i < r.n; i++) {
        Halves h   = wbbits(wbtype(rt[(uz)i]), results[(uz)i]);
        r.types[i] = wbtype(rt[(uz)i]);
        r.vals[i]  = h.lo;
        r.hi[i]    = h.hi;
    }
    return r;
}

static DiffState wbstate(Wb *w, Names *n)
{
    DiffState s = {};
    s.mem = 0x100;
    for (auto ref : w->inst->memories()) {
        auto m = w->store->UnsafeGet<wi::Memory>(ref);
        s.mem = mix64(s.mem, hashbytes(m->UnsafeData(), (iz)m->ByteSize()));
    }
    s.globals = 0x100;
    for (i32 i = 0; i < n->nglobals; i++) {
        wi::Ref ref = wbexport(w, n->global[i], wabt::ExternalKind::Global);
        check(ref != wi::Ref::Null, "wabt: a global is missing");
        auto        g = w->store->UnsafeGet<wi::Global>(ref);
        swashm_Type t = wbtype(g->type().type);
        Halves      h = wbbits(t, g->Get());
        s.globals = mix64(s.globals, globalword(t, h.lo, h.hi));
    }
    return s;
}
#endif


// The engines in this build, the first being the base the others are
// compared with: swashm, or once it drops out, the first of the rest.
struct Engines {
    char const *base;
    Res         res;
    DiffState   state;
    b32         have;               // a base result for this step
};

static void against(Engines *en, char const *name, Res *r, DiffState st,
                    b32 withstate, i32 call)
{
    if (!en->have) {
        en->base  = name;
        en->res   = *r;
        en->state = st;
        en->have  = 1;
        return;
    }
    compare(en->base, name, &en->res, r, call);
    if (withstate) {
        comparestate(en->base, name, en->state, st, call);
    }
}

extern "C" int LLVMFuzzerTestOneInput(u8 const *data, uz size)
{
    fuzzname = "fuzz_diff";
    if (size > 1<<16) {
        return 0;
    }
    Arena a     = inputarena();
    iz    len   = (iz)size;
    u8   *input = alloc<u8>(&a, len + 1);
    if (len) memcpy(input, data, size);

    SmithConfig cfg = {};
    cfg.diff     = 1;
    cfg.features = SMITH_TAILCALL | SMITH_EXTCONST | SMITH_M7 | SMITH_M8;
    #ifdef SWASHM_DIFF_WASM3
    cfg.wasm3    = 1;
    #endif
    budgetvalue = DIFF_BUDGET;
    Smith          sm = smith(&a, input, len, cfg);
    Stream         st = newstream(input, len, sm.used);
    swashm_Module *m  = loadsmith(&a, sm.wasm, sm.len, 0);
    Exports        e  = exportsof(m);
    Names          nm = namesof(m, &e);
    Engines        en = {};
    DiffState      none = {};

    // Instantiation in each engine; an engine that runs out of
    // resources drops out.
    RunConfig rc = {};
    rc.fuel      = 16*CALLFUEL;
    rc.sidefuel  = SIDEFUEL;
    static Run r;
    check(setup(&r, regionblock(0), m, &rc) == SETUP_OK, "setup failed");
    Res sr = swashmres(&r, r.init, 0, 0);
    if (r.init.resumable) {
        swashm_abandon(r.x);
    }
    ready(&r);
    b32 sw = sr.status != R_SKIP;
    if (sw) against(&en, "swashm", &sr, none, 0, -1);
    #if !defined(SWASHM_DIFF_WASM3) && !defined(SWASHM_DIFF_WABT)
    static Run p;
    b32 sp = sw;                    // plain translation stands in
    if (sp) {
        swashm_Module *mp = loadsmith(&a, sm.wasm, sm.len, 1);
        check(setup(&p, regionblock(1), mp, &rc) == SETUP_OK,
              "setup failed");
        Res pr = swashmres(&p, p.init, 0, 0);
        if (p.init.resumable) {
            swashm_abandon(p.x);
        }
        ready(&p);
        sp = pr.status != R_SKIP;
        if (sp) against(&en, "plain", &pr, none, 0, -1);
    }
    #endif
    #ifdef SWASHM_DIFF_WASM3
    W3  w3  = {};
    Res r3  = {};
    r3.status = R_SKIP;             // no SIMD in wasm3: it sits out
    if (!sm.simd) {
        r3 = w3open(&w3, sm.wasm, sm.len);
    }
    b32 sw3 = r3.status != R_SKIP;
    if (sw3) against(&en, "wasm3", &r3, none, 0, -1);
    #endif
    #ifdef SWASHM_DIFF_WABT
    Wb  wb  = {};
    Res rb  = wbopen(&wb, sm.wasm, sm.len, sm.features);
    b32 swb = rb.status != R_SKIP;
    if (swb) against(&en, "wabt", &rb, none, 0, -1);
    #endif

    b32 ok     = en.have && en.res.status==R_OK;    // ready for calls
    i32 ncalls = ok && e.n ? 1 + below(&st, MAXCALLS) : 0;
    for (i32 call = 0; call < ncalls; call++) {
        Args args = genargs(&st, &e);
        for (i32 i = 0; i < args.n; i++) {
            args.ref[i] = -1;       // references null: engines differ
            if (args.v[i].type == SWASHM_EXTERNREF) args.v[i].as.ref = 0;
        }
        en.have = 0;
        if (sw) {
            swashm_Val    vals[MAXRESULTS] = {};
            arm(&r, &e, 16*CALLFUEL, SIDEFUEL);
            swashm_Result res = startcall(&r, &e, &args, vals);
            Res sr = swashmres(&r, res, vals, e.sig[args.func].nresults);
            if (res.resumable) {
                swashm_abandon(r.x);
            }
            sw = sr.status != R_SKIP;
            if (sw) against(&en, "swashm", &sr, swashmstate(&r), 1, call);
        }
        #if !defined(SWASHM_DIFF_WASM3) && !defined(SWASHM_DIFF_WABT)
        if (sp) {
            swashm_Val    vals[MAXRESULTS] = {};
            arm(&p, &e, 16*CALLFUEL, SIDEFUEL);
            swashm_Result res = startcall(&p, &e, &args, vals);
            Res pr = swashmres(&p, res, vals, e.sig[args.func].nresults);
            if (res.resumable) {
                swashm_abandon(p.x);
            }
            sp = pr.status != R_SKIP;
            if (sp) against(&en, "plain", &pr, swashmstate(&p), 1, call);
        }
        #endif
        #ifdef SWASHM_DIFF_WASM3
        if (sw3) {
            r3  = w3call(&w3, nm.func[args.func], &args);
            sw3 = r3.status != R_SKIP;
            if (sw3) against(&en, "wasm3", &r3, w3state(&w3, &nm), 1, call);
        }
        #endif
        #ifdef SWASHM_DIFF_WABT
        if (swb) {
            rb  = wbcall(&wb, nm.func[args.func], &args);
            swb = rb.status != R_SKIP;
            if (swb) against(&en, "wabt", &rb, wbstate(&wb, &nm), 1, call);
        }
        #endif
        if (!en.have) {
            break;                  // every engine dropped out
        }
    }

    #ifdef SWASHM_DIFF_WASM3
    w3close(&w3);
    #endif
    #ifdef SWASHM_DIFF_WABT
    wbclose(&wb);
    #endif
    (void)nm;
    return 0;
}
