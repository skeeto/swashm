// fuzz_api.cpp: the embedding API two ways, and its misuse (§2, §9.5)
//
// Input: smith's bytes (fuzz/smith.cpp; tail calls, extended constants,
// multi-memory, memory64, relaxed SIMD and typed function references
// on, no peer imports, which Q could not resolve), then the harness's:
// reentry on the caller's exec or a side exec, whether yields stop, and
// a sequence of API operations. The module loads once, optimized, and
// instantiates in three stores, each with smith's host functions:
//   P  smith's setup: memories in the store region (its own PREGION),
//      imports passed directly, calls through swashm_call;
//   Q  memories from a swashm_Alloc hook (calloc'd reservations, never
//      moved), imports (host functions, and M7's imported memories)
//      defined in a linker and resolved from it, calls through
//      swashm_callraw;
//   F  a foreign store, whose objects the misuse operations pass in.
// Each operation applies to P and Q alike: export calls (arguments from
// the stream), resume and abandon in any exec state, setfuel,
// interrupt, global, table and memory access through the API (any
// index, values of any type; any memory of several), externtype,
// export lookups, backtraces, and misuse: wrong argument counts and
// types, functions, references and table values from F, calls and
// instantiation while suspended, resumes while idle, objects of the
// wrong kind, null objects.
// With typed function references (M9) in the module, values take the
// store-relative types of their slots, concrete and non-null ones
// included, and the operations add: values of those types for globals,
// tables and calls (nulls, functions of other types, of the type
// itself); misused calls passing a null to a non-null parameter or a
// function of another arity to a (ref $t) one; and host functions of an
// export's own type (its rec group's, reached through hostref) or of
// its signature interned anew, which answer with valid and invalid
// references, are called, stored in tables and globals of their
// reference type, and met again from Wasm through those tables.
// Operations only those modules draw, so a 2.0 or M7 input makes the
// choices it made before M9.
// Oracles, each a trap after a message on stderr:
//   - P and Q agree on every operation: status, trap code, resumability,
//     need, results (funcrefs by export), remaining fuel, backtraces
//     (functions, offsets, names), and every answer of the API; and on
//     the hash of memory, globals and tables after each operation;
//   - misuse gets the documented refusal (SWASHM_BADCALL, 0, -1, kind 0
//     or type 0) and changes no state; a call, resume or instantiation
//     made correctly never does, and is resumable exactly for a stop
//     (smith's checktop);
//   - a reference is accepted where it fits its slot's type and refused
//     where it cannot (null in a non-null slot, a function of another
//     arity in a (ref $t), any invalid host result, which traps); only
//     declared subtyping, which the API doesn't show, goes unchecked;
//   - a set global or table element reads back as set; memgrow and
//     tablegrow return the old size and grow by exactly n, or return -1
//     and change nothing; externtype reports the current sizes;
//   - Q's memories never move, its hook sees only legal requests, and
//     swashm_release returns every block the hook reserved.
// Seeds: any bytes; smith-sized ones (fuzz_run's corpus) reach the
// multi-function modules the oracles need. P's region holds its memories
// and never frees, so instantiation stops at MAXINSTS new instances,
// before P alone runs out. Owner: M4 fuzz; M7's features, M7 smith;
// M9's, M9 fuzz.
//
// This is free and unencumbered software released into the public domain.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../swashm.h"
#include "../swashm_test.h"
#include "smith.cpp"

enum {
    MAXOPS    = 48,
    MAXSLOTS  = 2*MAXPARAMS + 2*MAXRESULTS,
    MAXFRAMES = 64,
    MAXINSTS  = 3,                  // opinstantiate's new instances
    MAXHOSTS  = 8,                  // ophostfunc's host functions
};

// P's region holds every memory (Q's come from the hook) and frees
// nothing, so each instantiation takes up to MAXMEMS*SMITH_MEMPAGES of
// it that Q doesn't: unbounded, P alone runs out (SWASHM_OOM, as
// documented) and the stores no longer compare. MAXINSTS keeps the
// original and the new instances, each at its memory and table caps
// twice over (growth abandons blocks), with 8 MiB for the store and
// execs, within PREGION, P's own block (Q and F keep REGION).
enum : i64 { PREGION = 144<<20 };
static_assert((1+MAXINSTS) * 2*((i64)MAXMEMS*SMITH_MEMPAGES*65536 +
                                (i64)MAXTABLES*SMITH_TABLEELEMS*16) +
              (8<<20) <= PREGION, "MAXINSTS too large for PREGION");

static u8 *pregion()
{
    static u8 *block;
    if (!block) {
        block = (u8 *)malloc((uz)PREGION);
        check(!!block, "out of memory");
    }
    return block;
}


// The hook: reservations from calloc, so committed bytes read as zero.

struct Hook {
    i32  live;                      // reserved and not yet released
    i64  reserved;                  // bytes, of the live blocks
};

static void *hookalloc(void *ctx, void *ptr, swashm_Size old,
                       swashm_Size size, swashm_Size max)
{
    Hook *h = (Hook *)ctx;
    if (!ptr) {
        check(old==0 && size>=0 && size<=max && max<=(swashm_Size)REGION,
              "hook: a bad reservation");
        void *p = calloc((uz)(max ? max : 1), 1);
        check(!!p, "out of memory");
        h->live++;
        h->reserved += max;
        return p;
    } else if (!size) {
        check(h->live > 0, "hook: a release without a reservation");
        free(ptr);
        h->live--;
        h->reserved -= max;
        return 0;
    }
    check(size>old && size<=max, "hook: a bad growth");
    return ptr;
}


// Q's setup: smith's, but with the hook and a linker

static void setupq(Run *r, u8 *block, swashm_Module *m, RunConfig *rc,
                   Hook *hook, Run *foreign)
{
    *r = {};
    r->module = m;
    swashm_Arena  region = {(char *)block, (char *)block + REGION};
    swashm_Config conf   = {};
    conf.mempages   = SMITH_MEMPAGES;
    conf.tableelems = SMITH_TABLEELEMS;
    conf.alloc      = hookalloc;
    conf.allocctx   = hook;
    r->store = swashm_newstore(&region, &conf);
    check(!!r->store, "Q's store failed");
    r->x    = swashm_newexec(r->store, &rc->exec);
    r->side = swashm_newexec(r->store, 0);
    check(r->x && r->side, "Q's execs failed");
    r->host.main      = r->x;
    r->host.side      = r->side;
    r->host.sameexec  = rc->sameexec;
    r->host.yields    = rc->yields;
    r->host.sidescale = rc->sidefuel / SIDEFUEL;

    swashm_Linker *l = swashm_newlinker(r->store);
    check(!!l, "Q's linker failed");
    swashm_Size n = swashm_importcount(m);
    check(n <= MAXIMPORTS, "too many imports");
    for (swashm_Size i = 0; i < n; i++) {
        swashm_Port p = swashm_importinfo(m, i);
        if (p.type.kind == SWASHM_EXTERN_MEMORY) {
            // smith_mem.cpp's "mem<k>", as smith's setup makes them: an
            // earlier import of the name is the same memory (the linker
            // has it), else a new one of the import's type, defined
            swashm_Extern e = {};
            for (swashm_Size j = 0; j<i && !e.kind; j++) {
                swashm_Port q = swashm_importinfo(m, j);
                if (r->externs[j].kind==SWASHM_EXTERN_MEMORY &&
                    q.name.len==p.name.len &&
                    !memcmp(q.name.data, p.name.data, (uz)q.name.len)) {
                    e = r->externs[j];
                }
            }
            if (!e.kind) {
                e.kind      = SWASHM_EXTERN_MEMORY;
                e.as.memory = swashm_newmemory(r->store, &p.type);
                check(!!e.as.memory, "Q's memory failed");
                check(swashm_define(l, p.module, p.name, e) == SWASHM_OK,
                      "define failed");
            }
            r->externs[i] = e;
            continue;
        }
        i32 h = 0;
        for (; h<NHOSTS && !samestr(p.name, hostspecs[h].name); h++) {}
        check(h<NHOSTS && p.type.kind==SWASHM_EXTERN_FUNC, "unknown import");
        swashm_Signature s  = p.type.sig;
        swashm_FuncType *ft = swashm_newfunctype(r->store, s.params, s.nparams,
                                                 s.results, s.nresults);
        swashm_Func *f = ft ? swashm_newfunc(r->store, ft, hostfuncs[h],
                                             &r->host) : 0;
        check(!!f, "Q's host function failed");
        swashm_Extern e = {};
        e.kind    = SWASHM_EXTERN_FUNC;
        e.as.func = f;
        check(swashm_define(l, p.module, p.name, e) == SWASHM_OK,
              "define failed");
        r->imports[i] = f;
        r->externs[i] = e;
    }
    r->nimports = (i32)n;

    // Externs and instances of another store are refused
    swashm_Extern fe = n ? foreign->externs[0] : swashm_Extern{};
    if (fe.kind) {
        check(swashm_define(l, swashm_str("x"), swashm_str("y"), fe) ==
              SWASHM_BADCALL, "define of a foreign extern");
    }
    if (foreign->inst) {
        check(swashm_defineinstance(l, swashm_str("x"), foreign->inst) ==
              SWASHM_BADCALL, "defineinstance of a foreign instance");
    }

    swashm_Extern imports[MAXIMPORTS] = {};
    if (n) {
        swashm_Result bad = swashm_resolve(l, m, imports, n-1);
        check(bad.status == SWASHM_BADCALL, "resolve into too small an array");
    }
    swashm_Result res = swashm_resolve(l, m, imports, MAXIMPORTS);
    check(res.status == SWASHM_OK, "resolve failed");
    for (swashm_Size i = 0; i < n; i++) {
        check(imports[i].kind==r->externs[i].kind &&
              imports[i].as.ptr==r->externs[i].as.ptr,
              "resolve found another");
    }
    swashm_setfuel(r->x, rc->fuel);
    swashm_setfuel(r->side, rc->sidefuel);
    r->init = swashm_instantiate(r->x, m, imports, n);
    r->inst = r->init.instance;
}


// Comparing P and Q

// A host function of ophostfunc's, one in each of P and Q: how it
// answers, and what its last answer was.
struct HostRef {
    Run *run;
    u32  modes;                     // two bits per result: see hostanswer
    b32  bad;                       // last answer: an invalid reference
    b32  unsure;                    //   or one only subtyping decides
};

struct Pair {
    Run             *p;
    Run             *q;
    Run             *f;
    Exports          e;
    iz               wasmlen;
    b32              m9;            // the module uses typed references
    b32              suspended;     // both execs hold a suspended call
    b32              pending;       //   and it is opcall's
    swashm_Signature sig;           // opcall's function, P's store types
    swashm_Signature qsig;          //   and Q's
    HostRef          hosts[2][MAXHOSTS];    // P's and Q's
    i32              nhosts;
    swashm_Val       pres[MAXRESULTS];      // P's results
    u64              qslots[MAXSLOTS];      // Q's arguments and results
    i32              op;            // the operation, for messages
    i32              insts;         // opinstantiate's, at most MAXINSTS
};

static void differ(Pair *pr, char const *what)
{
    fprintf(stderr, "fuzz_api: operation %d: %s\n", pr->op, what);
    __builtin_trap();
}

static void sameres(Pair *pr, swashm_Result a, swashm_Result b,
                    char const *what)
{
    if (a.status!=b.status || a.trap!=b.trap ||
        a.resumable!=b.resumable || a.need!=b.need) {
        fprintf(stderr, "  P: status %d trap %d resumable %d need %lld\n",
                a.status, a.trap, a.resumable, (long long)a.need);
        fprintf(stderr, "  Q: status %d trap %d resumable %d need %lld\n",
                b.status, b.trap, b.resumable, (long long)b.need);
        differ(pr, what);
    }
}

static void samestate(Pair *pr)
{
    if (swashm_fuel(pr->p->x) != swashm_fuel(pr->q->x)) {
        differ(pr, "fuel differs");
    } else if (statehash(pr->p) != statehash(pr->q)) {
        differ(pr, "states differ");
    }
}

// The backtraces of both execs: the same frames, by function index,
// offset, name and kind.
static void sametrace(Pair *pr)
{
    swashm_Frame a[MAXFRAMES], b[MAXFRAMES];
    swashm_Size  na = swashm_backtrace(pr->p->x, a, MAXFRAMES);
    swashm_Size  nb = swashm_backtrace(pr->q->x, b, MAXFRAMES);
    check(swashm_backtrace(pr->p->x, 0, 0) == na, "backtrace count");
    if (na != nb) {
        fprintf(stderr, "  P %lld frames, Q %lld\n", (long long)na,
                (long long)nb);
        differ(pr, "backtraces differ");
    }
    for (swashm_Size i = 0; i<na && i<MAXFRAMES; i++) {
        if (a[i].funcidx!=b[i].funcidx || a[i].offset!=b[i].offset ||
            !a[i].instance!=!b[i].instance || !a[i].func!=!b[i].func ||
            a[i].name.len!=b[i].name.len) {
            fprintf(stderr, "  frame %lld: P %d @%lld, Q %d @%lld\n",
                    (long long)i, a[i].funcidx, (long long)a[i].offset,
                    b[i].funcidx, (long long)b[i].offset);
            differ(pr, "backtrace frames differ");
        }
        check(a[i].funcidx>=-1 && a[i].offset>=-1 &&
              a[i].offset<pr->wasmlen, "a frame out of range");
        check(!a[i].instance == (a[i].funcidx<0), "a host frame mismatch");
    }
}


// Values

// The slots a list of types takes in the raw encoding.
static i32 nslots(swashm_Type *t, i32 n)
{
    i32 s = 0;
    for (i32 i = 0; i < n; i++) {
        s += t[i]==SWASHM_V128 ? 2 : 1;
    }
    return s;
}

// Is t a reference type? One whose value is a function pointer (funcref,
// concrete, nofunc), or else a word (externref, noextern)?
static b32 isreftype(swashm_Type t)
{
    switch (t & 0xff) {
    case SWASHM_FUNCREF: case SWASHM_EXTERNREF:
    case SWASHM_NULLFUNCREF: case SWASHM_NULLEXTERNREF:
        return 1;
    }
    return !!(t & SWASHM_CONCRETE);
}

static b32 isfunctype(swashm_Type t)
{
    return isfuncval(t) || (t & 0xff)==SWASHM_NULLFUNCREF;
}

static void toraw(swashm_Val *v, i32 n, u64 *slots)
{
    for (i32 i = 0, k = 0; i < n; i++) {
        switch (v[i].type) {
        case SWASHM_I32: case SWASHM_F32:
            slots[k++] = (u32)v[i].as.i32;
            break;
        case SWASHM_V128:
            memcpy(slots+k, v[i].as.v128.bytes, 16);
            k += 2;
            break;
        default:
            if (isfunctype(v[i].type)) {    // a pointer, whatever the width
                slots[k++] = (u64)(uz)v[i].as.func;
            } else {
                slots[k++] = (u64)v[i].as.i64;
            }
        }
    }
}

static swashm_Val fromraw(swashm_Type t, u64 *slot)
{
    swashm_Val v;
    memset(&v, 0, sizeof(v));
    v.type = t;
    switch (t) {
    case SWASHM_I32: case SWASHM_F32:
        v.as.i32 = (i32)(u32)slot[0];
        break;
    case SWASHM_V128:
        memcpy(v.as.v128.bytes, slot, 16);
        break;
    default:
        if (isfunctype(t)) {
            v.as.func = (swashm_Func *)(uz)slot[0];
        } else {
            v.as.i64 = (i64)slot[0];
        }
    }
    return v;
}

// An exported function of r from an index drawn from the stream, or 0.
static swashm_Func *randfunc(Stream *s, Run *r)
{
    i32 i = below(s, MAXEXPORTS + 1) - 1;
    return i<0 ? 0 : r->funcs[i];
}

// A typed reference (M9) of type t, from the stream: for a concrete
// type a function of exactly that type half the time, else any
// function or null, so that every fit and misfit comes up.
static swashm_Val randref(Stream *s, Run *r, swashm_Type t)
{
    swashm_Val v;
    memset(&v, 0, sizeof(v));
    v.type = t;
    switch (t & 0xff) {
    case SWASHM_EXTERNREF: case SWASHM_NULLEXTERNREF:
        v.as.ref = below(s, 3) ? swashm_externref(drawbits(s, 2)) : 0;
        return v;
    case SWASHM_NULLFUNCREF:
        v.as.func = below(s, 3) ? 0 : randfunc(s, r);
        return v;
    }
    if ((t & SWASHM_CONCRETE) && below(s, 2)) {
        v.as.func = funcarg(r->inst, t, below(s, MAXEXPORTS + 1) - 1);
    } else {
        v.as.func = randfunc(s, r);
    }
    return v;
}

// A value of the type, from the stream: a function of r for a funcref.
static swashm_Val randval(Stream *s, Run *r, swashm_Type t)
{
    swashm_Val v;
    memset(&v, 0, sizeof(v));
    v.type = t;
    if (t!=SWASHM_FUNCREF && t!=SWASHM_EXTERNREF && isreftype(t)) {
        return randref(s, r, t);
    }
    switch (t) {
    case SWASHM_I32: case SWASHM_F32:
        v.as.i32 = (i32)drawbits(s, 4);
        break;
    case SWASHM_V128:
        for (i32 i = 0; i < 16; i++) {
            v.as.v128.bytes[i] = (u8)drawbits(s, 1);
        }
        break;
    case SWASHM_FUNCREF: {
        i32 i = below(s, MAXEXPORTS + 1) - 1;
        v.as.func = i<0 ? 0 : r->funcs[i];
    } break;
    case SWASHM_EXTERNREF:
        v.as.ref = below(s, 3) ? swashm_externref(drawbits(s, 2)) : 0;
        break;
    default:
        v.as.i64 = (i64)drawbits(s, 8);
    }
    return v;
}

// A value type: with m9 (the module uses typed references), also the
// 3.0 reference types, a concrete one being an export's own (store-
// relative, of r), so that a 2.0 module draws as before M9.
static swashm_Type randtype(Stream *s, Run *r, b32 m9)
{
    static swashm_Type types[] = {
        SWASHM_I32, SWASHM_I64, SWASHM_F32, SWASHM_F64, SWASHM_V128,
        SWASHM_FUNCREF, SWASHM_EXTERNREF,
        SWASHM_FUNCREF|SWASHM_NONNULL, SWASHM_EXTERNREF|SWASHM_NONNULL,
        SWASHM_NULLFUNCREF, SWASHM_NULLEXTERNREF,
    };
    if (!m9) {
        return types[below(s, 7)];
    }
    i32 i = below(s, countof(types) + 1);
    if (i < countof(types)) {
        return types[i];
    }
    i32 k = below(s, MAXEXPORTS);
    for (i32 j = 0; j < MAXEXPORTS; j++) {
        swashm_Func *f = r->funcs[(k + j) % MAXEXPORTS];
        if (f) {
            return swashm_reftype(swashm_functypeof(f), below(s, 2));
        }
    }
    return SWASHM_FUNCREF;
}

// Two values, each of its own run, the same: funcrefs by export.
static b32 sameval(Run *a, swashm_Val x, Run *b, swashm_Val y)
{
    return x.type==y.type && valkey(a, x)==valkey(b, y);
}

// May v, holding no function but r's own, go in a slot of type t (r's
// store)? 1 if it may, 0 if not, and 2 when only declared subtyping,
// which the API doesn't show, decides: a function of another type of
// the same arity in a (ref $t). Function subtypes keep the arity, so
// a function of another arity than t's (found from an export of type
// t, if any) never fits.
static i32 fits(Run *r, swashm_Type t, swashm_Val v)
{
    if (v.type != t) {
        return 0;
    } else if (!isreftype(t)) {
        return 1;
    }
    b32 nullable = !(t & SWASHM_NONNULL);
    if (!isfunctype(t)) {
        u64 w = v.as.ref;
        if (!w) {
            return nullable;
        }
        return (t & 0xff)==SWASHM_EXTERNREF && (w&3)==2;
    }
    swashm_Func *f = v.as.func;
    if (!f) {
        return nullable;
    } else if ((t & 0xff) == SWASHM_NULLFUNCREF) {
        return 0;
    } else if (!(t & SWASHM_CONCRETE)) {
        return 1;
    }
    swashm_FuncType *ft = swashm_functypeof(f);
    if (swashm_reftype(ft, nullable) == t) {
        return 1;
    }
    swashm_Func *g = funcarg(r->inst, t, 0);
    if (g) {
        swashm_Signature a = swashm_signature(ft);
        swashm_Signature b = swashm_signature(swashm_functypeof(g));
        if (a.nparams!=b.nparams || a.nresults!=b.nresults) {
            return 0;
        }
    }
    return 2;
}

// Check a status against a fit: SWASHM_OK where it fits, SWASHM_BADCALL
// where it doesn't, either when subtyping decides.
static void checkfit(i32 fit, i32 status, char const *what)
{
    if (fit == 2) {
        check(status==SWASHM_OK || status==SWASHM_BADCALL, what);
    } else {
        check(status == (fit ? SWASHM_OK : SWASHM_BADCALL), what);
    }
}

// P's value as Q's: the function of the same export.
static swashm_Val toq(Pair *pr, swashm_Val v)
{
    if (isfunctype(v.type) && v.as.func) {
        i64 id = funcid(pr->p, v.as.func);
        check(id>=0 && id<MAXEXPORTS, "a value of no export");
        v.as.func = pr->q->funcs[id];
    }
    return v;
}

// A function's parameters and results in its store's types.
static swashm_Signature storesig(swashm_Func *f)
{
    return swashm_signature(swashm_functypeof(f));
}

// The arguments for f, a function of r, as startcall makes them: a
// typed reference (M9) takes f's store-relative parameter type, and a
// function of that type.
static void typedargs(Run *r, swashm_Func *f, Args *a, swashm_Val *args)
{
    for (i32 i = 0; i < a->n; i++) {
        args[i] = a->v[i];
        if (args[i].type == SWASHM_FUNCREF) {
            args[i].as.func = a->ref[i]<0 ? 0 : r->funcs[a->ref[i]];
        } else if (isfuncval(args[i].type)) {
            swashm_Signature ss = storesig(f);
            args[i].type    = ss.params[i];
            args[i].as.func = funcarg(r->inst, ss.params[i], a->ref[i]);
        }
    }
}


// Operations

enum {
    OP_CALL, OP_RESUME, OP_ABANDON, OP_SETFUEL, OP_INTERRUPT, OP_GLOBAL,
    OP_TABLE, OP_TABLEGROW, OP_MEMORY, OP_EXTERNS, OP_MISCALL,
    OP_MISOBJ, OP_INSTANTIATE,
    OP_HOSTFUNC,                    // M9 modules only: their draws
    NOPS,
};

// P's and Q's results of opcall's function, the same, and each a value
// of its type.
static void sameresults(Pair *pr)
{
    swashm_Signature sig = pr->sig;
    for (i32 i = 0, k = 0; i < sig.nresults; i++) {
        swashm_Val qv = fromraw(pr->qsig.results[i], pr->qslots+k);
        k += sig.results[i]==SWASHM_V128 ? 2 : 1;
        if (!sameval(pr->p, pr->pres[i], pr->q, qv)) {
            differ(pr, "call results differ");
        }
        check(fits(pr->p, sig.results[i], pr->pres[i]) != 0,
              "a result doesn't fit its type");
    }
}

// Call an export, P through swashm_call and Q through swashm_callraw.
// The results go to the Pair's arrays (pres, qslots), not the stack: a
// call that suspends fills them on resume.
static void opcall(Pair *pr, Stream *st)
{
    if (!pr->e.n) {
        return;
    }
    Args a = genargs(st, &pr->e);
    swashm_Func *pf = pr->p->funcs[pr->e.index[a.func]];
    swashm_Func *qf = pr->q->funcs[pr->e.index[a.func]];
    check(pf && qf, "an exported function is missing");
    swashm_Signature sig = storesig(pf);
    swashm_Val pargs[MAXPARAMS], qargs[MAXPARAMS];
    typedargs(pr->p, pf, &a, pargs);
    typedargs(pr->q, qf, &a, qargs);
    if (pr->suspended) {
        swashm_Val res[MAXRESULTS];
        u64        slots[MAXSLOTS] = {};
        toraw(qargs, a.n, slots);
        swashm_Result rp = swashm_call(pr->p->x, pf, pargs, a.n, res,
                                       sig.nresults);
        swashm_Result rq = swashm_callraw(pr->q->x, qf, slots, MAXSLOTS);
        sameres(pr, rp, rq, "calls differ");
        check(rp.status == SWASHM_BADCALL, "a call while suspended");
        return;
    }
    memset(pr->pres, 0, sizeof(pr->pres));
    memset(pr->qslots, 0, sizeof(pr->qslots));
    toraw(qargs, a.n, pr->qslots);
    i32 ns = nslots(sig.params, sig.nparams);
    i32 nr = nslots(sig.results, sig.nresults);
    i32 n  = ns>nr ? ns : nr;
    n += below(st, 2);              // extra slots are allowed
    if (below(st, 4)) {
        arm(pr->p, &pr->e, CALLFUEL, SIDEFUEL);
        arm(pr->q, &pr->e, CALLFUEL, SIDEFUEL);
    }
    swashm_Result rp = swashm_call(pr->p->x, pf, pargs, a.n, pr->pres,
                                   sig.nresults);
    swashm_Result rq = swashm_callraw(pr->q->x, qf, pr->qslots, n);
    sameres(pr, rp, rq, "calls differ");
    checktop(rp);                   // a correct call while idle
    pr->sig  = sig;
    pr->qsig = storesig(qf);
    if (rp.status == SWASHM_OK) {
        sameresults(pr);
    } else {
        sametrace(pr);
    }
    pr->suspended = pr->pending = rp.resumable;
    samestate(pr);
}

static void opresume(Pair *pr)
{
    swashm_Result rp = swashm_resume(pr->p->x);
    swashm_Result rq = swashm_resume(pr->q->x);
    sameres(pr, rp, rq, "resumes differ");
    if (!pr->suspended) {
        check(rp.status == SWASHM_BADCALL, "a resume while idle");
        return;
    }
    checktop(rp);
    if (rp.status != SWASHM_OK) {
        sametrace(pr);
    } else if (pr->pending) {
        sameresults(pr);
    }
    pr->suspended = rp.resumable;
    pr->pending  &= rp.resumable;
    samestate(pr);
}

static void opabandon(Pair *pr)
{
    swashm_abandon(pr->p->x);
    swashm_abandon(pr->q->x);
    pr->suspended = pr->pending = 0;
    samestate(pr);
}

// A random export index of the kind, or -1.
static i32 pickexport(Pair *pr, Stream *st, i32 kind)
{
    swashm_Size ne = swashm_exportcount(pr->p->module);
    i32 n = 0;
    for (swashm_Size i = 0; i < ne; i++) {
        n += swashm_exportinfo(pr->p->module, i).type.kind == kind;
    }
    if (!n) {
        return -1;
    }
    i32 k = below(st, n);
    for (swashm_Size i = 0; i < ne; i++) {
        if (swashm_exportinfo(pr->p->module, i).type.kind==kind && !k--) {
            return (i32)i;
        }
    }
    return -1;
}

static void opglobal(Pair *pr, Stream *st)
{
    i32 i = pickexport(pr, st, SWASHM_EXTERN_GLOBAL);
    if (i < 0) {
        return;
    }
    swashm_Global *pg = swashm_exportat(pr->p->inst, i).as.global;
    swashm_Global *qg = swashm_exportat(pr->q->inst, i).as.global;
    swashm_ExternType t = swashm_externtype(swashm_exportat(pr->p->inst, i));
    swashm_Type ty = below(st, 4) ? t.type : randtype(st, pr->p, pr->m9);
    swashm_Val  v  = randval(st, pr->p, ty);
    swashm_Val  w  = toq(pr, v);
    swashm_Val before = swashm_globalget(pg);
    i32 sp = swashm_globalset(pg, v);
    i32 sq = swashm_globalset(qg, w);
    if (sp != sq) {
        differ(pr, "globalset differs");
    }
    i32 fit = t.flags&SWASHM_MUTABLE ? fits(pr->p, t.type, v) : 0;
    checkfit(fit, sp, "globalset's status");
    b32 ok = sp == SWASHM_OK;
    swashm_Val after = swashm_globalget(pg);
    check(sameval(pr->p, after, pr->p, ok ? v : before),
          "a global doesn't read back");
    if (!sameval(pr->p, after, pr->q, swashm_globalget(qg))) {
        differ(pr, "globals differ");
    }
}

static void optable(Pair *pr, Stream *st, b32 grow)
{
    i32 i = pickexport(pr, st, SWASHM_EXTERN_TABLE);
    if (i < 0) {
        return;
    }
    swashm_Table *pt = swashm_exportat(pr->p->inst, i).as.table;
    swashm_Table *qt = swashm_exportat(pr->q->inst, i).as.table;
    swashm_ExternType t = swashm_externtype(swashm_exportat(pr->p->inst, i));
    u64 size = swashm_tablesize(pt);
    check(size==t.min && size==swashm_tablesize(qt), "table sizes");
    swashm_Type ty = below(st, 4) ? t.type : randtype(st, pr->p, pr->m9);
    swashm_Val  v  = randval(st, pr->p, ty);
    swashm_Val  w  = toq(pr, v);
    i32 fit = fits(pr->p, t.type, v);
    if (grow) {
        u64 n = (u64)below(st, 3)<<below(st, 13);
        i64 gp = swashm_tablegrow(pt, n, v);
        i64 gq = swashm_tablegrow(qt, n, w);
        if (gp != gq) {
            differ(pr, "tablegrow differs");
        }
        check(gp==-1 || (fit && gp==(i64)size), "tablegrow's result");
        check(swashm_tablesize(pt) == (gp<0 ? size : size+n),
              "a table grew wrong");
        if (gp>=0 && n) {
            check(sameval(pr->p, swashm_tableget(pt, size+n-1), pr->p, v),
                  "a grown element doesn't read back");
        }
    } else {
        u64 k = below(st, 4) ? (u64)below(st, (i32)size+2) : drawbits(st, 8);
        i32 sp = swashm_tableset(pt, k, v);
        i32 sq = swashm_tableset(qt, k, w);
        if (sp != sq) {
            differ(pr, "tableset differs");
        }
        checkfit(k<size ? fit : 0, sp, "tableset's status");
        b32 ok = sp == SWASHM_OK;
        swashm_Val gp = swashm_tableget(pt, k);
        swashm_Val gq = swashm_tableget(qt, k);
        check(k<size || !gp.type, "tableget out of range");
        check(!ok || sameval(pr->p, gp, pr->p, v),
              "a table element doesn't read back");
        if (!sameval(pr->p, gp, pr->q, gq)) {
            differ(pr, "table elements differ");
        }
    }
    samestate(pr);
}

static void opmemory(Pair *pr, Stream *st, Hook *hook)
{
    // Memory 0, or with several (M7) any of them: a draw only then, so
    // that an input from before M7 makes the same choices
    i32 nmems = 0;
    for (; nmems<MAXMEMS && swashm_memoryof(pr->p->inst, nmems); nmems++) {}
    i32 k = nmems>1 ? below(st, nmems) : 0;
    swashm_Memory *pm = swashm_memoryof(pr->p->inst, k);
    swashm_Memory *qm = swashm_memoryof(pr->q->inst, k);
    if (!pm) {
        check(!qm, "memoryof differs");
        return;
    }
    swashm_Str pb = swashm_membytes(pm);
    swashm_Str qb = swashm_membytes(qm);
    check(pb.len==qb.len && pb.len%65536==0, "memory sizes");
    swashm_Extern e = {};
    e.kind      = SWASHM_EXTERN_MEMORY;
    e.as.memory = pm;
    check(swashm_externtype(e).min == (u64)pb.len/65536, "memory min");
    u64 n  = (u64)below(st, 3) << below(st, 5);
    i64 gp = swashm_memgrow(pm, n);
    i64 gq = swashm_memgrow(qm, n);
    if (gp != gq) {
        differ(pr, "memgrow differs");
    }
    check(gp==-1 || gp==pb.len/65536, "memgrow's result");
    swashm_Str pa = swashm_membytes(pm);
    swashm_Str qa = swashm_membytes(qm);
    check(pa.len == (gp<0 ? pb.len : pb.len + (iz)n*65536),
          "a memory grew wrong");
    check(qa.len==pa.len && (!qb.len || qa.data==qb.data),
          "Q's memory moved");
    for (iz i = pb.len; i < pa.len; i++) {
        if (pa.data[i] | qa.data[i]) {
            differ(pr, "grown memory not zero");
        }
    }
    check(hook->live > 0, "the hook holds no memory");
    if (pa.len && below(st, 2)) {
        iz at = (iz)(drawbits(st, 4) % (u64)pa.len);
        u8 b  = (u8)drawbits(st, 1);
        pa.data[at] = qa.data[at] = b;
    }
    samestate(pr);
}

// A store-relative type st and its module-relative form mt (M9): the
// same but for a concrete index, whose type the module resolves
// (swashm_modulesig) to the arity of st's, when an export has type st.
static void sametype(Pair *pr, swashm_Type st, swashm_Type mt)
{
    check((u32)st == (u32)mt, "store and module types differ");
    if (!(st & SWASHM_CONCRETE)) {
        check(st == mt, "a store type has an index");
        return;
    }
    swashm_Signature ms = swashm_modulesig(pr->p->module,
                                           (swashm_Size)(mt >> 32));
    swashm_Func *g = funcarg(pr->p->inst, st, 0);
    if (g) {
        swashm_Signature ss = storesig(g);
        check(ms.nparams==ss.nparams && ms.nresults==ss.nresults,
              "modulesig differs from the store's type");
    }
}

// Exports by name and index, their types, and functypes.
static void opexterns(Pair *pr, Stream *st)
{
    swashm_Module *m  = pr->p->module;
    swashm_Size    ne = swashm_exportcount(m);
    if (!ne) {
        return;
    }
    swashm_Size   i  = below(st, (i32)ne);
    swashm_Port   p  = swashm_exportinfo(m, i);
    swashm_Extern ep = swashm_exportat(pr->p->inst, i);
    swashm_Extern eq = swashm_export(pr->q->inst, p.name);
    check(ep.kind==p.type.kind && eq.kind==ep.kind, "export kinds");
    check(swashm_export(pr->p->inst, p.name).as.ptr == ep.as.ptr,
          "export by name and index differ");
    swashm_ExternType tp = swashm_externtype(ep);
    swashm_ExternType tq = swashm_externtype(eq);
    check(tp.kind==tq.kind && tp.flags==tq.flags && tp.type==tq.type &&
          tp.min==tq.min && tp.max==tq.max &&
          tp.sig.nparams==tq.sig.nparams && tp.sig.nresults==tq.sig.nresults,
          "extern types differ");
    if (ep.kind == SWASHM_EXTERN_FUNC) {
        swashm_Signature s = swashm_signature(swashm_functypeof(ep.as.func));
        check(s.nparams==p.type.sig.nparams &&
              s.nresults==p.type.sig.nresults, "a function's signature");
        for (i32 k = 0; k < s.nparams+s.nresults; k++) {
            swashm_Type st = k<s.nparams ? s.params[k]
                                         : s.results[k-s.nparams];
            swashm_Type mt = k<s.nparams ? p.type.sig.params[k]
                                         : p.type.sig.results[k-s.nparams];
            sametype(pr, st, mt);
        }
    } else if (ep.kind==SWASHM_EXTERN_GLOBAL || ep.kind==SWASHM_EXTERN_TABLE) {
        sametype(pr, tp.type, p.type.type);
    }
    swashm_Signature none = swashm_modulesig(m, -1);
    check(!none.nparams && !none.nresults && !none.params && !none.results,
          "modulesig out of range");
    none = swashm_modulesig(m, __PTRDIFF_MAX__);  // past any type index
    check(!none.nparams && !none.nresults, "modulesig out of range");
    check(!swashm_exportat(pr->p->inst, ne).kind &&
          !swashm_exportat(pr->p->inst, -1).kind, "exportat out of range");
    check(!swashm_export(pr->p->inst, swashm_str("no such export")).kind,
          "export of a missing name");
}

// Misused calls: each must be BADCALL in both interfaces, and change
// nothing. The raw interface sees no counts or types, only slots: there
// the misuse is the function itself, a bad reference in a slot, or too
// few slots.
static void opmiscall(Pair *pr, Stream *st)
{
    if (!pr->e.n) {
        return;
    }
    u64  hp = statehash(pr->p);
    Args a  = genargs(st, &pr->e);
    swashm_Signature sig = pr->e.sig[a.func];
    swashm_Val args[MAXPARAMS+1];
    swashm_Val res[MAXRESULTS+1];
    memset(args, 0, sizeof(args));
    memset(res, 0, sizeof(res));
    swashm_Func *pf    = pr->p->funcs[pr->e.index[a.func]];
    i32          nargs = a.n;
    i32          nres  = sig.nresults;
    b32          raw   = 0;         // the slots themselves are bad
    typedargs(pr->p, pf, &a, args);
    switch (below(st, pr->m9 ? 8 : 6)) {
    case 0:                         // an argument count off by one
        nargs = a.n ? a.n-1 : 1;
        break;
    case 1:                         // a result count off by one
        nres = nres ? nres-1 : 1;
        break;
    case 2: {                       // a wrong type
        if (!a.n) {
            nargs = 1;
            break;
        }
        i32 i = below(st, a.n);
        swashm_Type t = randtype(st, pr->p, pr->m9);
        if (t == args[i].type) {
            t = t==SWASHM_I32 ? SWASHM_I64 : SWASHM_I32;
        }
        args[i] = randval(st, pr->p, t);
    } break;
    case 3:                         // a foreign function
        pf = pr->f->funcs[pr->e.index[a.func]];
        break;
    case 4: {                       // a foreign or forged reference
        i32 i = 0;
        for (; i<a.n && !isfuncval(args[i].type); i++) {}
        if (i == a.n) {
            pf = 0;                 // none: a null function instead
            break;
        }
        args[i].as.func = below(st, 2) ? pr->f->funcs[pr->e.index[0]]
                                       : (swashm_Func *)pr->p->store;
        pf  = args[i].as.func ? pf : 0;
        raw = 1;
    } break;
    case 5:                         // an object of the wrong kind
        pf = (swashm_Func *)(below(st, 2) ? (void *)pr->p->inst
                                          : (void *)pr->p->x);
        break;
    case 6: {                       // null for a non-null parameter (M9)
        i32 i = 0;
        for (; i<a.n && !(isreftype(args[i].type) &&
                          (args[i].type & SWASHM_NONNULL)); i++) {}
        if (i == a.n) {
            pf = 0;
            break;
        }
        memset(&args[i].as, 0, sizeof(args[i].as));
        raw = 1;
    } break;
    case 7: {                       // a function of another arity for a
        i32 i = 0;                  //   (ref $t) parameter (M9)
        for (; i<a.n && !(args[i].type&SWASHM_CONCRETE); i++) {}
        swashm_Func *g = i<a.n ? funcarg(pr->p->inst, args[i].type, 0) : 0;
        swashm_Func *h = 0;
        if (g) {
            swashm_Signature gs = storesig(g);
            i32 k = below(st, MAXEXPORTS);
            for (i32 j = 0; j<MAXEXPORTS && !h; j++) {
                swashm_Func *c = pr->p->funcs[(k + j) % MAXEXPORTS];
                if (c) {
                    swashm_Signature cs = storesig(c);
                    h = cs.nparams!=gs.nparams ||
                        cs.nresults!=gs.nresults ? c : 0;
                }
            }
        }
        if (!h) {
            pf = 0;
            break;
        }
        args[i].as.func = h;
        check(!fits(pr->p, args[i].type, args[i]), "an arity misfit fits");
        raw = 1;
    } break;
    }
    swashm_Result r = swashm_call(pr->p->x, pf, args, nargs, res, nres);
    check(r.status == SWASHM_BADCALL, "a misused call");

    i32 ns   = nslots(sig.params, sig.nparams);
    i32 nr   = nslots(sig.results, sig.nresults);
    i32 need = ns>nr ? ns : nr;
    if (pf!=pr->p->funcs[pr->e.index[a.func]] || raw) {
        u64 slots[MAXSLOTS] = {};
        toraw(args, a.n, slots);
        r = swashm_callraw(pr->p->x, pf, slots, need);
        check(r.status == SWASHM_BADCALL, "a misused raw call");
    } else if (need) {
        u64 slots[MAXSLOTS] = {};
        r = swashm_callraw(pr->p->x, pf, below(st, 2) ? slots : 0,
                           below(st, need));
        check(r.status == SWASHM_BADCALL, "a raw call with too few slots");
    }
    check(statehash(pr->p) == hp, "a misused call changed the state");
}

// Objects of the wrong kind, foreign objects and null objects: refused.
static void opmisobj(Pair *pr, Stream *st)
{
    u64  hp = statehash(pr->p);
    Run *p  = pr->p;
    swashm_Val v;
    memset(&v, 0, sizeof(v));
    v.type = SWASHM_I32;
    void *wrong = below(st, 2) ? (void *)p->inst : (void *)p->store;
    if (!below(st, 3)) {
        wrong = 0;
    }
    void *notinst  = wrong==(void *)p->inst  ? (void *)p->x : wrong;
    void *notstore = wrong==(void *)p->store ? (void *)p->x : wrong;
    check(swashm_globalset((swashm_Global *)wrong, v) == SWASHM_BADCALL,
          "globalset of a wrong object");
    check(!swashm_globalget((swashm_Global *)wrong).type,
          "globalget of a wrong object");
    check(!swashm_tablesize((swashm_Table *)wrong), "tablesize");
    check(!swashm_tableget((swashm_Table *)wrong, 0).type, "tableget");
    check(swashm_tableset((swashm_Table *)wrong, 0, v) == SWASHM_BADCALL,
          "tableset of a wrong object");
    check(swashm_tablegrow((swashm_Table *)wrong, 1, v) == -1, "tablegrow");
    check(swashm_memgrow((swashm_Memory *)wrong, 1) == -1, "memgrow");
    check(!swashm_membytes((swashm_Memory *)wrong).data, "membytes");
    check(!swashm_functypeof((swashm_Func *)wrong), "functypeof");
    check(swashm_instancestate((swashm_Instance *)notinst) == SWASHM_FAILED,
          "instancestate");
    check(!swashm_moduleof((swashm_Instance *)notinst), "moduleof");
    check(!swashm_memoryof((swashm_Instance *)notinst, 0), "memoryof");
    check(!swashm_exportat((swashm_Instance *)p->store, 0).kind, "exportat");
    check(!swashm_newexec((swashm_Store *)p->x, 0), "newexec");
    check(!swashm_newlinker((swashm_Store *)notstore), "newlinker");
    check(swashm_resume((swashm_Exec *)wrong).status == SWASHM_BADCALL,
          "resume of a wrong object");
    swashm_abandon((swashm_Exec *)wrong);
    swashm_interrupt((swashm_Exec *)0);
    swashm_setfuel((swashm_Exec *)wrong, 5);
    check(swashm_backtrace((swashm_Exec *)wrong, 0, 0) == 0, "backtrace");
    swashm_Extern e = {};
    e.kind   = 1 + below(st, 5);
    e.as.ptr = wrong;
    check(!swashm_externtype(e).kind, "externtype of a wrong object");
    check(!swashm_reftype((swashm_FuncType *)wrong, 1),
          "reftype of a wrong object");
    check(!swashm_modulesig((swashm_Module *)wrong, 0).nparams,
          "modulesig of a wrong object");

    // A foreign table element or global value, of the slot's type when
    // a function's (M9's concrete and non-null ones), and a foreign type
    i32 ti = pickexport(pr, st, SWASHM_EXTERN_TABLE);
    swashm_Func *ff = pr->f->funcs[pr->e.n ? pr->e.index[0] : 0];
    if (ti>=0 && ff) {
        swashm_Extern  x = swashm_exportat(p->inst, ti);
        swashm_Table  *t = x.as.table;
        swashm_Type    y = swashm_externtype(x).type;
        swashm_Val     fv;
        memset(&fv, 0, sizeof(fv));
        fv.type    = isfuncval(y) ? y : (swashm_Type)SWASHM_FUNCREF;
        fv.as.func = ff;
        check(swashm_tableset(t, 0, fv) == SWASHM_BADCALL,
              "tableset of a foreign function");
        check(swashm_tablegrow(t, 1, fv) == -1,
              "tablegrow with a foreign function");
    }
    i32 gi = pickexport(pr, st, SWASHM_EXTERN_GLOBAL);
    if (gi>=0 && ff) {
        swashm_Extern  x = swashm_exportat(p->inst, gi);
        swashm_Global *g = x.as.global;
        swashm_Type    y = swashm_externtype(x).type;
        swashm_Val     fv;
        memset(&fv, 0, sizeof(fv));
        fv.type    = isfuncval(y) ? y : (swashm_Type)SWASHM_FUNCREF;
        fv.as.func = ff;
        check(swashm_globalset(g, fv) == SWASHM_BADCALL,
              "globalset of a foreign function");
    }
    if (ff) {
        swashm_FuncType *ft = swashm_functypeof(ff);
        check(!swashm_newfunc(p->store, ft, hostfuncs[0], 0),
              "newfunc of a foreign type");
    }
    check(statehash(pr->p) == hp, "a misused object changed the state");
}

// Instantiate again in P and Q: refused while suspended, else a new
// instance that behaves the same in both, MAXINSTS times at most.
static void opinstantiate(Pair *pr)
{
    if (!pr->suspended) {
        if (pr->insts == MAXINSTS) {
            return;
        }
        pr->insts++;
    }
    swashm_Extern pimp[MAXIMPORTS] = {};
    swashm_Extern qimp[MAXIMPORTS] = {};
    for (i32 i = 0; i < pr->p->nimports; i++) {
        pimp[i] = pr->p->externs[i];
        qimp[i] = pr->q->externs[i];
    }
    if (!pr->suspended && pr->p->nimports) {
        qimp[0] = pr->f->externs[0];                // foreign: refused
        swashm_Result r = swashm_instantiate(pr->q->x, pr->p->module, qimp,
                                             pr->p->nimports);
        check(r.status == SWASHM_BADCALL, "instantiate with a foreign import");
        qimp[0] = pr->q->externs[0];
    }
    arm(pr->p, &pr->e, CALLFUEL, SIDEFUEL);
    arm(pr->q, &pr->e, CALLFUEL, SIDEFUEL);
    swashm_Result rp = swashm_instantiate(pr->p->x, pr->p->module, pimp,
                                          pr->p->nimports);
    swashm_Result rq = swashm_instantiate(pr->q->x, pr->q->module, qimp,
                                          pr->q->nimports);
    sameres(pr, rp, rq, "instantiations differ");
    if (pr->suspended) {
        check(rp.status == SWASHM_BADCALL, "instantiate while suspended");
        return;
    }
    checktop(rp);
    pr->suspended = rp.resumable;
    pr->pending   = 0;
    if (rp.status != SWASHM_OK) {
        sametrace(pr);
    }
    check(swashm_instancestate(rp.instance)==swashm_instancestate(rq.instance),
          "instance states differ");
}

// ophostfunc's host function: each result answers by two bits of the
// modes (results past 16 by 0): 0, a value of its type (for a function
// reference one of that very type, else null); 1, null; 2, an export of
// any type; 3, a forged word, the store's address for a function and
// low bits 01 for an externref. It records whether the answer holds an
// invalid reference, which must trap, or one only subtyping decides.
// Numbers are the result's index.
static int hostanswer(swashm_Call *c)
{
    HostRef         *h   = (HostRef *)c->user;
    Run             *r   = h->run;
    swashm_Signature sig = swashm_signature(c->type);
    h->bad = h->unsure = 0;
    for (i32 i = 0, k = 0; i < sig.nresults; i++) {
        swashm_Type t    = sig.results[i];
        u32         mode = i<16 ? h->modes>>(2*i) & 3 : 0;
        u64        *slot = c->slots + k;
        k += t==SWASHM_V128 ? 2 : 1;
        if (!isreftype(t)) {
            slot[0] = (u64)i;
            if (t == SWASHM_V128) {
                slot[1] = 0;
            }
            continue;
        } else if (mode == 3) {
            slot[0] = isfunctype(t) ? (u64)(uz)r->store : 1;
            h->bad  = 1;
            continue;
        }
        swashm_Val v;
        memset(&v, 0, sizeof(v));
        v.type = t;
        if (!isfunctype(t)) {
            b32 null = mode==1 || (t & 0xff)==SWASHM_NULLEXTERNREF;
            v.as.ref = null && mode!=2 ? 0 : swashm_externref(i);
            slot[0]  = v.as.ref;
        } else {
            if (mode==0 && (t & 0xff)!=SWASHM_NULLFUNCREF) {
                v.as.func = funcarg(r->inst, t, 0);
            } else if (mode == 2) {
                u32 at = h->modes >> 24;
                for (i32 j = 0; j<MAXEXPORTS && !v.as.func; j++) {
                    v.as.func = r->funcs[(at + (u32)j) % MAXEXPORTS];
                }
            }
            slot[0] = (u64)(uz)v.as.func;
        }
        i32 fit = fits(r, t, v);
        h->bad    |= !fit;
        h->unsure |= fit == 2;
    }
    return SWASHM_OK;
}

// A host function of an export's type, in P and Q (M9): the export's own
// type, a module type that may be in a rec group, or its signature
// interned anew (store-relative concrete types in swashm_newfunctype).
// Called directly, with arguments of its parameter types, it answers
// as hostanswer does: invalid references trap. Then maybe stored in a
// table, where Wasm can call it, and made the value of a new global
// and table of its reference type, nulls refused where non-null.
static void ophostfunc(Pair *pr, Stream *st)
{
    if (!pr->e.n || pr->suspended || pr->nhosts==MAXHOSTS) {
        return;
    }
    i32  k     = below(st, pr->e.n);
    b32  own   = below(st, 2);
    u32  modes = (u32)drawbits(st, 4);
    Run *runs[2] = {pr->p, pr->q};
    swashm_Func *h[2] = {};
    for (i32 j = 0; j < 2; j++) {
        Run             *r  = runs[j];
        swashm_Func     *g  = r->funcs[pr->e.index[k]];
        swashm_FuncType *ft = swashm_functypeof(g);
        if (!own) {
            swashm_Signature s = swashm_signature(ft);
            ft = swashm_newfunctype(r->store, s.params, s.nparams,
                                    s.results, s.nresults);
            check(!!ft, "newfunctype of store types failed");
        }
        HostRef *hr = pr->hosts[j] + pr->nhosts;
        hr->run   = r;
        hr->modes = modes;
        h[j] = swashm_newfunc(r->store, ft, hostanswer, hr);
        check(!!h[j], "newfunc failed");
        swashm_Type a = swashm_reftype(ft, 0);
        swashm_Type b = swashm_reftype(ft, 1);
        check((a & SWASHM_CONCRETE) && (a & SWASHM_NONNULL) &&
              b==(a & ~(swashm_Type)SWASHM_NONNULL), "reftype's flags");
        check(!own || swashm_reftype(swashm_functypeof(h[j]), 1)==b,
              "a host function of an export's type has another");
    }
    check(swashm_reftype(swashm_functypeof(h[0]), 1) ==
          swashm_reftype(swashm_functypeof(h[1]), 1), "host types differ");
    HostRef *hp = pr->hosts[0] + pr->nhosts++;

    // Call it: arguments of its types, functions of each store's own
    swashm_Signature s = storesig(h[0]);
    check(s.nparams<=MAXPARAMS && s.nresults<=MAXRESULTS, "a long type");
    swashm_Val args[2][MAXPARAMS];
    swashm_Val res[2][MAXRESULTS];
    memset(args, 0, sizeof(args));
    memset(res, 0, sizeof(res));
    b32 argsfit = 1;
    for (i32 i = 0; i < s.nparams; i++) {
        swashm_Type t = s.params[i];
        if (isfuncval(t)) {
            i64 from = below(st, MAXEXPORTS + 1) - 1;
            for (i32 j = 0; j < 2; j++) {
                args[j][i].type    = t;
                args[j][i].as.func = funcarg(runs[j]->inst, t, from);
            }
        } else if (isreftype(t)) {
            b32 null = (t & 0xff)==SWASHM_NULLEXTERNREF ||
                       (t & 0xff)==SWASHM_NULLFUNCREF ||
                       (!(t & SWASHM_NONNULL) && below(st, 2));
            args[0][i].type   = args[1][i].type = t;
            args[0][i].as.ref = args[1][i].as.ref =
                null ? 0 : swashm_externref(i);
        } else {
            args[0][i] = args[1][i] = randval(st, pr->p, t);
        }
        argsfit &= fits(pr->p, t, args[0][i]) == 1;
    }
    arm(pr->p, &pr->e, CALLFUEL, SIDEFUEL);
    arm(pr->q, &pr->e, CALLFUEL, SIDEFUEL);
    swashm_Result rp = swashm_call(pr->p->x, h[0], args[0], s.nparams,
                                   res[0], s.nresults);
    swashm_Result rq = swashm_call(pr->q->x, h[1], args[1], s.nparams,
                                   res[1], s.nresults);
    sameres(pr, rp, rq, "host calls differ");
    if (!argsfit) {
        check(rp.status == SWASHM_BADCALL, "a host call with misfits");
    } else if (isstop(rp.status)) {
        checktop(rp);               // a pending interrupt: not resumed,
        swashm_abandon(pr->p->x);   //   as res is this frame's
        swashm_abandon(pr->q->x);
    } else {
        checktop(rp);
        if (!hp->unsure && hp->bad) {
            check(rp.status==SWASHM_TRAP && rp.trap==SWASHM_TRAP_HOST,
                  "a host's invalid reference didn't trap");
        } else if (!hp->unsure) {
            check(rp.status == SWASHM_OK, "a host's valid answer trapped");
        }
        if (rp.status == SWASHM_OK) {
            for (i32 i = 0; i < s.nresults; i++) {
                if (!sameval(pr->p, res[0][i], pr->q, res[1][i])) {
                    differ(pr, "host results differ");
                }
                check(fits(pr->p, s.results[i], res[0][i]) != 0,
                      "a host result doesn't fit its type");
            }
        } else {
            sametrace(pr);
        }
    }
    samestate(pr);
    if (below(st, 2)) {
        return;
    }

    // Into a table, from which Wasm may call it, if of a function type
    i32 ti = pickexport(pr, st, SWASHM_EXTERN_TABLE);
    if (ti >= 0) {
        swashm_Extern x    = swashm_exportat(pr->p->inst, ti);
        swashm_Type   ty   = swashm_externtype(x).type;
        u64           size = swashm_tablesize(x.as.table);
        u64           at   = (u64)below(st, (i32)size+1);
        if (isfunctype(ty)) {
            i32 sts[2];
            for (i32 j = 0; j < 2; j++) {
                swashm_Table *t = swashm_exportat(runs[j]->inst, ti).as.table;
                swashm_Val    v;
                memset(&v, 0, sizeof(v));
                v.type    = ty;
                v.as.func = h[j];
                sts[j] = swashm_tableset(t, at, v);
                if (!sts[j]) {
                    check(swashm_tableget(t, at).as.func == h[j],
                          "a host function doesn't read back");
                }
            }
            if (sts[0] != sts[1]) {
                differ(pr, "tableset of a host function differs");
            }
            swashm_Val v;
            memset(&v, 0, sizeof(v));
            v.type    = ty;
            v.as.func = h[0];
            checkfit(at<size ? fits(pr->p, ty, v) : 0, sts[0],
                     "tableset of a host function");
        }
    }

    // A new global and table of its reference type
    b32 nullable = below(st, 2);
    b32 null     = below(st, 2);
    for (i32 j = 0; j < 2; j++) {
        swashm_Store     *store = runs[j]->store;
        swashm_ExternType gt    = {};
        gt.kind  = SWASHM_EXTERN_GLOBAL;
        gt.flags = SWASHM_MUTABLE;
        gt.type  = swashm_reftype(swashm_functypeof(h[j]), nullable);
        swashm_Val init;
        memset(&init, 0, sizeof(init));
        init.type    = gt.type;
        init.as.func = null ? 0 : h[j];
        b32 ok = nullable || !null;
        swashm_Global *g = swashm_newglobal(store, &gt, init);
        check(!g == !ok, "newglobal of a reference type");
        if (g) {
            swashm_Val v = swashm_globalget(g);
            check(v.type==gt.type && v.as.func==init.as.func,
                  "a new global doesn't read back");
            swashm_Extern e = {};
            e.kind      = SWASHM_EXTERN_GLOBAL;
            e.as.global = g;
            check(swashm_externtype(e).type == gt.type,
                  "a new global's type");
        }
        swashm_ExternType tt = {};
        tt.kind = SWASHM_EXTERN_TABLE;
        tt.type = gt.type;
        tt.min  = 1 + (u64)(modes & 3);
        swashm_Table *t = swashm_newtable(store, &tt, init);
        check(!t == !ok, "newtable of a reference type");
        if (t) {
            swashm_Val v = swashm_tableget(t, tt.min-1);
            check(v.type==tt.type && v.as.func==init.as.func,
                  "a new table doesn't read back");
        }
    }
}

extern "C" int LLVMFuzzerTestOneInput(u8 const *data, uz size)
{
    fuzzname = "fuzz_api";
    if (size > 1<<16) {
        return 0;
    }
    Arena a     = inputarena();
    iz    len   = (iz)size;
    u8   *input = alloc<u8>(&a, len + 1);
    if (len) memcpy(input, data, size);

    SmithConfig    cfg = {};
    cfg.features = SMITH_TAILCALL | SMITH_EXTCONST | SMITH_M7 |  // no peer
                   SMITH_M8 | SMITH_M9;
    Smith          sm = smith(&a, input, len, cfg);
    Stream         st = newstream(input, len, sm.used);
    swashm_Module *m  = loadsmith(&a, sm.wasm, sm.len, 0);

    RunConfig rc = {};
    rc.sameexec  = below(&st, 2);
    rc.yields    = below(&st, 2);
    rc.fuel      = CALLFUEL;
    rc.sidefuel  = SIDEFUEL;
    static Run p, q, f;
    static Hook hook;
    hook = {};
    RunConfig prc = rc;
    prc.region = PREGION;
    check(setup(&p, pregion(), m, &prc) == SETUP_OK, "setup failed");
    check(setup(&f, regionblock(2), m, &rc) == SETUP_OK, "setup failed");
    setupq(&q, regionblock(1), m, &rc, &hook, &f);

    Pair pr = {};
    pr.p       = &p;
    pr.q       = &q;
    pr.f       = &f;
    pr.e       = exportsof(m);
    pr.wasmlen = sm.len;
    pr.m9      = !!(sm.features & SMITH_FUNCREFS);
    pr.op      = -1;
    p.init = settle(&p, p.init);
    q.init = settle(&q, q.init);
    f.init = settle(&f, f.init);
    sameres(&pr, p.init, q.init, "instantiations differ");
    if (p.init.status != SWASHM_OK) {
        sametrace(&pr);
    }
    if (p.init.resumable) {
        swashm_abandon(p.x);
        swashm_abandon(q.x);
    }
    if (f.init.resumable) {
        swashm_abandon(f.x);
    }
    ready(&p);
    ready(&q);
    ready(&f);
    check(swashm_instancestate(p.inst) == swashm_instancestate(q.inst),
          "instance states differ");
    if (swashm_instancestate(p.inst) != SWASHM_READY) {
        swashm_release(q.store);
        check(!hook.live, "release left hooked memory");
        return 0;
    }
    samestate(&pr);

    i32 nops = 1 + below(&st, MAXOPS);
    for (pr.op = 0; pr.op < nops; pr.op++) {
        switch (below(&st, pr.m9 ? NOPS : OP_HOSTFUNC)) {
        case OP_CALL:        opcall(&pr, &st);                  break;
        case OP_RESUME:      opresume(&pr);                     break;
        case OP_ABANDON:     opabandon(&pr);                    break;
        case OP_SETFUEL: {
            i64 fuel = below(&st, 2) ? below(&st, 4096) - 8
                                     : (i64)(drawbits(&st, 3) & 0x3fffff);
            swashm_setfuel(p.x, fuel);
            swashm_setfuel(q.x, fuel);
            check(swashm_fuel(p.x)>=0 && swashm_fuel(p.x)<=SWASHM_FUELMAX,
                  "setfuel doesn't clamp");
            samestate(&pr);
        } break;
        case OP_INTERRUPT:
            swashm_interrupt(p.x);
            swashm_interrupt(q.x);
            break;
        case OP_GLOBAL:      opglobal(&pr, &st);                break;
        case OP_TABLE:       optable(&pr, &st, 0);              break;
        case OP_TABLEGROW:   optable(&pr, &st, 1);              break;
        case OP_MEMORY:      opmemory(&pr, &st, &hook);         break;
        case OP_EXTERNS:     opexterns(&pr, &st);               break;
        case OP_MISCALL:     opmiscall(&pr, &st);               break;
        case OP_MISOBJ:      opmisobj(&pr, &st);                break;
        case OP_INSTANTIATE: opinstantiate(&pr);                break;
        case OP_HOSTFUNC:    ophostfunc(&pr, &st);             break;
        }
    }
    samestate(&pr);
    i32 live = hook.live;
    swashm_release(q.store);
    check(!hook.live && !hook.reserved, "release left hooked memory");
    check(live>=0, "the hook's count");
    return 0;
}
