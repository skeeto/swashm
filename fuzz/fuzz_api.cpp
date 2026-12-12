// fuzz_api.cpp: the embedding API two ways, and its misuse (§2, §9.5)
//
// Input: smith's bytes (fuzz/smith.cpp; tail calls, extended constants,
// multi-memory, memory64 and relaxed SIMD on, no peer imports, which Q
// could not resolve), then the harness's: reentry on the caller's exec
// or a side exec, whether yields stop, and a sequence of API operations.
// The module loads once, optimized, and instantiates in three stores,
// each with smith's host functions:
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
// Oracles, each a trap after a message on stderr:
//   - P and Q agree on every operation: status, trap code, resumability,
//     need, results (funcrefs by export), remaining fuel, backtraces
//     (functions, offsets, names), and every answer of the API; and on
//     the hash of memory, globals and tables after each operation;
//   - misuse gets the documented refusal (SWASHM_BADCALL, 0, -1, kind 0
//     or type 0) and changes no state; a call, resume or instantiation
//     made correctly never does, and is resumable exactly for a stop
//     (smith's checktop);
//   - a set global or table element reads back as set; memgrow and
//     tablegrow return the old size and grow by exactly n, or return -1
//     and change nothing; externtype reports the current sizes;
//   - Q's memories never move, its hook sees only legal requests, and
//     swashm_release returns every block the hook reserved.
// Seeds: any bytes; smith-sized ones (fuzz_run's corpus) reach the
// multi-function modules the oracles need. P's region holds its memories
// and never frees, so instantiation stops at MAXINSTS new instances,
// before P alone runs out. Owner: M4 fuzz; M7's features, M7 smith.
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

struct Pair {
    Run             *p;
    Run             *q;
    Run             *f;
    Exports          e;
    iz               wasmlen;
    b32              suspended;     // both execs hold a suspended call
    b32              pending;       //   and it is opcall's
    swashm_Signature sig;           // opcall's function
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
        case SWASHM_FUNCREF:
            slots[k++] = (u64)(uz)v[i].as.func;
            break;
        default:
            slots[k++] = (u64)v[i].as.i64;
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
    case SWASHM_FUNCREF:
        v.as.func = (swashm_Func *)(uz)slot[0];
        break;
    default:
        v.as.i64 = (i64)slot[0];
    }
    return v;
}

// A value of the type, from the stream: a function of r for a funcref.
static swashm_Val randval(Stream *s, Run *r, swashm_Type t)
{
    swashm_Val v;
    memset(&v, 0, sizeof(v));
    v.type = t;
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

static swashm_Type randtype(Stream *s)
{
    static swashm_Type types[] = {
        SWASHM_I32, SWASHM_I64, SWASHM_F32, SWASHM_F64, SWASHM_V128,
        SWASHM_FUNCREF, SWASHM_EXTERNREF,
    };
    return types[below(s, countof(types))];
}

// Two values, each of its own run, the same: funcrefs by export.
static b32 sameval(Run *a, swashm_Val x, Run *b, swashm_Val y)
{
    return x.type==y.type && valkey(a, x)==valkey(b, y);
}


// Operations

enum {
    OP_CALL, OP_RESUME, OP_ABANDON, OP_SETFUEL, OP_INTERRUPT, OP_GLOBAL,
    OP_TABLE, OP_TABLEGROW, OP_MEMORY, OP_EXTERNS, OP_MISCALL,
    OP_MISOBJ, OP_INSTANTIATE, NOPS,
};

// P's and Q's results of opcall's function, the same.
static void sameresults(Pair *pr)
{
    swashm_Signature sig = pr->sig;
    for (i32 i = 0, k = 0; i < sig.nresults; i++) {
        swashm_Val qv = fromraw(sig.results[i], pr->qslots+k);
        k += sig.results[i]==SWASHM_V128 ? 2 : 1;
        if (!sameval(pr->p, pr->pres[i], pr->q, qv)) {
            differ(pr, "call results differ");
        }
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
    swashm_Signature sig = pr->e.sig[a.func];
    swashm_Val pargs[MAXPARAMS], qargs[MAXPARAMS];
    for (i32 i = 0; i < a.n; i++) {
        pargs[i] = qargs[i] = a.v[i];
        if (a.v[i].type == SWASHM_FUNCREF) {
            pargs[i].as.func = a.ref[i]<0 ? 0 : pr->p->funcs[a.ref[i]];
            qargs[i].as.func = a.ref[i]<0 ? 0 : pr->q->funcs[a.ref[i]];
        }
    }
    swashm_Func *pf = pr->p->funcs[pr->e.index[a.func]];
    swashm_Func *qf = pr->q->funcs[pr->e.index[a.func]];
    check(pf && qf, "an exported function is missing");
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
    pr->sig = sig;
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
    swashm_Type ty = below(st, 4) ? t.type : randtype(st);
    swashm_Val  v  = randval(st, pr->p, ty);
    swashm_Val  w  = v;
    if (ty == SWASHM_FUNCREF) {
        w.as.func = !v.as.func ? 0 : pr->q->funcs[valkey(pr->p, v)];
    }
    swashm_Val before = swashm_globalget(pg);
    i32 sp = swashm_globalset(pg, v);
    i32 sq = swashm_globalset(qg, w);
    if (sp != sq) {
        differ(pr, "globalset differs");
    }
    b32 ok = t.flags&SWASHM_MUTABLE && ty==t.type;
    check(sp == (ok ? SWASHM_OK : SWASHM_BADCALL), "globalset's status");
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
    swashm_Type ty = below(st, 4) ? t.type : randtype(st);
    swashm_Val  v  = randval(st, pr->p, ty);
    swashm_Val  w  = v;
    if (ty == SWASHM_FUNCREF) {
        w.as.func = !v.as.func ? 0 : pr->q->funcs[valkey(pr->p, v)];
    }
    b32 typed = ty == t.type;
    if (grow) {
        u64 n = (u64)below(st, 3)<<below(st, 13);
        i64 gp = swashm_tablegrow(pt, n, v);
        i64 gq = swashm_tablegrow(qt, n, w);
        if (gp != gq) {
            differ(pr, "tablegrow differs");
        }
        check(gp==-1 || (typed && gp==(i64)size), "tablegrow's result");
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
        b32 ok = typed && k<size;
        check(sp == (ok ? SWASHM_OK : SWASHM_BADCALL), "tableset's status");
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
    }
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
    for (i32 i = 0; i < a.n; i++) {
        args[i] = a.v[i];
        if (args[i].type == SWASHM_FUNCREF) {
            args[i].as.func = a.ref[i]<0 ? 0 : pr->p->funcs[a.ref[i]];
        }
    }
    swashm_Func *pf    = pr->p->funcs[pr->e.index[a.func]];
    i32          nargs = a.n;
    i32          nres  = sig.nresults;
    b32          raw   = 0;         // the slots themselves are bad
    switch (below(st, 6)) {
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
        swashm_Type t = randtype(st);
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
        for (; i<a.n && args[i].type!=SWASHM_FUNCREF; i++) {}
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

    // A foreign table element or global value
    i32 ti = pickexport(pr, st, SWASHM_EXTERN_TABLE);
    swashm_Func *ff = pr->f->funcs[pr->e.n ? pr->e.index[0] : 0];
    if (ti>=0 && ff) {
        swashm_Table *t = swashm_exportat(p->inst, ti).as.table;
        swashm_Val    fv;
        memset(&fv, 0, sizeof(fv));
        fv.type    = SWASHM_FUNCREF;
        fv.as.func = ff;
        check(swashm_tableset(t, 0, fv) == SWASHM_BADCALL,
              "tableset of a foreign function");
        check(swashm_tablegrow(t, 1, fv) == -1,
              "tablegrow with a foreign function");
    }
    i32 gi = pickexport(pr, st, SWASHM_EXTERN_GLOBAL);
    if (gi>=0 && ff) {
        swashm_Global *g = swashm_exportat(p->inst, gi).as.global;
        swashm_Val     fv;
        memset(&fv, 0, sizeof(fv));
        fv.type    = SWASHM_FUNCREF;
        fv.as.func = ff;
        check(swashm_globalset(g, fv) == SWASHM_BADCALL,
              "globalset of a foreign function");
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
    cfg.features = SMITH_TAILCALL | SMITH_EXTCONST | SMITH_M7 | SMITH_M8;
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
        switch (below(&st, NOPS)) {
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
        }
    }
    samestate(&pr);
    i32 live = hook.live;
    swashm_release(q.store);
    check(!hook.live && !hook.reserved, "release left hooked memory");
    check(live>=0, "the hook's count");
    return 0;
}
