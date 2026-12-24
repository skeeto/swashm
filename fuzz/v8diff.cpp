// v8diff.cpp: smith's modules and what swashm makes of them, for V8 (§9.5)
//
//   $ node fuzz/v8diff.mjs build/tests/swashm-v8diff FIRST COUNT
//
// fuzz_diff's engines have no GC, no exnref and no typed function
// references, so a rule of theirs that swashm gets wrong in both of its
// translations shows in no fuzzer. V8 has all of 3.0. This program makes
// COUNT modules from the seeds FIRST and up, runs them in swashm, and
// writes a line of JSON for each: the module, what the calls gave, and
// two more modules that let V8 do the same. fuzz/v8diff.mjs starts this
// program, does the same in node's V8, and compares.
//
// A module is smith's, of the features FEATURES in any mix, made fit to
// compare (adapt):
//   - every memory and table has a max close to its min, below any
//     engine's limit, and array.new and array.new_default at most 65,535
//     elements;
//   - a NaN whose bits the specification leaves open is made canonical,
//     as config.diff does, so that everything else compares bit for bit.
//     (config.diff itself would leave the imports out.);
//   - most drops become part of the global "seen", so that a wrong value
//     shows wherever it went: a number whole, a reference by whether it is
//     null, and with GC by what smith's reader makes of it (smith_gc.cpp's
//     genfold) or a ref.test right there, which goes by the type that the
//     validator gave it (after a br_on_cast, say), a function's too. Half
//     the references go into a table instead (keep), so that the final
//     state shows which they are;
//   - some ref.nulls read a local of the bottom type instead (nullref,
//     nullfuncref, nullexternref, nullexnref), whose value the translator
//     treats unlike a constant's;
//   - functions run further: smith's trap early, and what follows a trap
//     tells nothing. So most of its nulls become new objects, i31s,
//     functions and exceptions, as its reference locals do at entry; most
//     addresses, indexes and lengths stay within what is there; and most
//     call_indirects, which seldom find a function of their type, find one
//     put there just before, or are a call of it, or are gone where the
//     module has none (tame);
//   - code of this program's comes between smith's here and there, which
//     leaves the stack as it was (exercise): with GC it makes a struct or
//     an array, writes it with each instruction there is, nearly always in
//     bounds, and reads it back; or tests, casts or branches on a reference
//     of any hierarchy, each way; or compares two. With exceptions it
//     throws one to two clauses of any kind and reads what lands. Or it
//     moves a null from a local to one of a wider type. Smith's own seldom
//     get that far;
//   - with GC the module gets what smith's lack: a passive segment for an
//     array of references, a few types, and a global whose constant
//     expression makes an object of operands (add*). And one in eight gets
//     a start function;
//   - half the modules are the fuel twin, whose count and throws tell
//     which way the code went.
// With -r a module may use relaxed SIMD, its operations with a result of
// swashm's choice (madd, nmadd and the dot products) replaced: only for a
// machine on which V8's choices are swashm's (v8diff.mjs).
//
// Runs in swashm, each in its own store, making the same calls:
//   gc      with SWASHM_F_GC;
//   nogc    for a module without GC, without the feature: exnrefs are
//           traced another way there;
//   stress  for one with GC, collecting at every allocation, or with a
//           young generation of 4 KiB (by the seed).
// Runs that agree share one record. Each export is called once, then some
// again, all on one instance. The modules loop, call and allocate too
// little to run out of fuel, stack or memory here, so that is a fault.
//
// What a call or the final state comes to is a string of words, which the
// driver, a module that imports everything smith's exports, tells V8's
// side word for word (wordval, putsee): the arguments, v128 results and
// exnrefs can't pass through JavaScript, nor can a NaN's payload. The
// other module holds the host functions (smith.cpp's harness) as Wasm
// functions, and smith's imported tags and memories: a trap or an
// exception in them, and a reference through them, is then what it is in
// swashm. Only reenter and grow go through JavaScript, to the driver,
// since they use the module that imports them. yield and charge do
// nothing there: a yield stops swashm, which resumes. When a start
// function throws, there is no instance and so no driver, and the host
// module tells the exception, by the tags that it has.
//
// This is free and unencumbered software released into the public domain.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../swashm.h"
#include "../swashm_test.h"
#pragma GCC diagnostic push         // smith() and more serve the fuzzers
#pragma GCC diagnostic ignored "-Wunused-function"
#include "smith.cpp"
#pragma GCC diagnostic pop

enum : u32 {
    FEATURES = SMITH_M6 | SMITH_M7 | SMITH_M9 | SMITH_M10 | SMITH_M11,
};

enum : i64 {
    BUDGET    = 48,                 // function entries per call
    FUEL      = 1<<28,              // per call and exec: more than they use
    GCFUEL    = 1ll<<32,            //   and with a collection for each
                                    //   allocation, which pays for it
    LOADBYTES = 16<<20,             // a loaded module's
    TEXTBYTES = 4<<20,              // a run's words
};

enum {
    MAXPLAN  = 2*MAXFUNCS,          // calls per module
    DEPTH    = 3,                   // exceptions within exceptions told
    MAXSAID  = 1024,                // words of one value
    HOSTREFS = 10,                  // host references the arguments use
    ARRAYLEN = 0xffff,              // array.new's length is masked with it
    HOSTTAG  = 1000,                // tagid's for the harness's tag
    MAXREENTER = 16,                // reenter's calls within calls: well
                                    //   within swashm's 32
    KEPT     = 16,                  // references kept in each of the tables
};                                  //   for them (keep)


// The module (see the header)

struct Adapt {
    Module *m;
    Func   *f;
    Stream *s;
    Ins    *code;                   // f's, rewritten
    i32     len;
    i32     cap;
    i32     depth;                  // the blocks open at its end
    i32     nest;                   // exceptions in the making (makeexn)
    i32     own;                    // f's locals before scratch adds any
    i32     nans[2];                // canonical NaN lanes in f's pool, of
                                    //   32 and 64 bits; -1 not yet there
    i32     seen;                   // the global, or -1
    i32     tables[3];              // where keep puts exnrefs, functions and
    i32     nkept;                  //   externrefs, or -1
    i32     made;                   // the global of a constant expression's
    i32     madetype;               //   object, or -1, its GC type, and
    i32     madelen;                //   its length if an array
};

static void append(Adapt *p, Ins in)
{
    affirm(p->len < p->cap);
    p->code[p->len++] = in;
    p->depth += in.op==0x02 || in.op==0x03 || in.op==0x04 || in.op==0x1f;
    p->depth -= in.op == 0x0b;
}

static void put(Adapt *p, i32 op, i32 a = 0, i32 b = 0, i64 k = 0)
{
    append(p, Ins{op, a, b, 0, k});
}

// The index of a local of type t that smith's code doesn't use, or -1
// when the function has no room for another.
static i32 scratch(Adapt *p, u8 t)
{
    Func *f  = p->f;
    i32   np = p->m->types[f->type].np;
    for (i32 i = p->own; i < f->nlocals; i++) {
        if (f->locals[i] == t) return np + i;
    }
    if (f->nlocals == countof(f->locals)) {
        return -1;
    }
    f->locals[f->nlocals] = t;
    return np + f->nlocals++;
}

// The lane width of the instruction's result when the bits of a NaN in it
// are open, else 0.
static i32 openbits(Ins *in)
{
    if (in->op >= OP_SIMD) {
        return vrange(in->op - OP_SIMD)->nan;
    } else if (!nanopen(in->op)) {
        return 0;
    }
    return in->op==0xb6 || in->op<=0x97 ? 32 : 64;
}

static u8 scratchtype(Ins *in, i32 bits)
{
    return in->op>=OP_SIMD ? T_V128 : bits==32 ? T_F32 : T_F64;
}

// Make each NaN in the result on the stack the canonical one.
static void canonical(Adapt *p, u8 t, i32 bits)
{
    i32 s = scratch(p, t);
    affirm(s >= 0);                 // adaptfunc took it first
    put(p, 0x21, s);
    if (t != T_V128) {              // smith_core.cpp's canonnan
        put(p, 0x20, s);
        put(p, bits==64 ? 0x44 : 0x43, 0, 0, (i64)canonbits(bits));
        put(p, 0x20, s);
        put(p, 0x20, s);
        put(p, bits==64 ? 0x61 : 0x5b);
        put(p, 0x1b);
        return;
    }
    i32 *q = p->nans + (bits==64);  // smith_simd.cpp's canonv, loose
    if (*q < 0) {
        Func *f = p->f;
        affirm(f->vpool && f->nvpool<=MAXVPOOL-16);
        *q = f->nvpool;
        f->nvpool += 16;
        for (i32 i = 0; i < 16; i += bits/8) {
            putlane(f->vpool + *q + i, bits/8, canonbits(bits));
        }
    }
    put(p, vop(VCONST), 0, 0, *q);
    put(p, 0x20, s);
    put(p, 0x20, s);
    put(p, vop(VCONST), 0, 0, *q);
    put(p, vop(VAND));
    put(p, vop(VCONST), 0, 0, *q);
    put(p, vop(bits==64 ? VI64EQ : VI32EQ));
    put(p, vop(VBITSELECT));
}

// seen = (seen ^ the i64 on the stack) * the FNV prime
static void mixseen(Adapt *p)
{
    put(p, 0x23, p->seen);
    put(p, 0x85);
    put(p, 0x42, 0, 0, 0x100000001b3);
    put(p, 0x7e);
    put(p, 0x24, p->seen);
}

// The top of reference type t's hierarchy, by its code, 0 for a number
static u8 reftop(u8 t)
{
    switch (t) {
    case T_EXNREF:    case SWASHM_NULLEXNREF:       return T_EXNREF;
    case T_EXTERNREF: case SWASHM_NULLEXTERNREF:    return T_EXTERNREF;
    case SWASHM_NULLREF:                            return T_ANYREF;
    case SWASHM_NULLFUNCREF:                        return T_FUNCREF;
    }
    return isgc(t) ? T_ANYREF : isfuncfamily(t) ? T_FUNCREF : 0;
}

// Type t's heap type, for putgcheap: an index below 64 as it is
static i32 heapof(u8 t)
{
    return isconcrete(t) ? heapidx(t) : nullableof(t);
}

// Whether every a but null is also a b, by its type
static b32 refis(Module *m, u8 a, u8 b)
{
    if (isconcrete(a) && isconcrete(b)) {
        return declsub(m, heapidx(a), heapidx(b));
    }
    return a==b || b==reftop(a) || (isgc(a) && isgc(b) && heapsub(m, a, b));
}

// Turn the reference of type t on the stack into an i64 that tells
// something of it.
static void observeref(Adapt *p, u8 t)
{
    static u8 abstract[] = {
        T_EQREF, T_I31REF, T_STRUCTREF, T_ARRAYREF, T_NULLREF,
    };
    Module *m    = p->m;
    i32     how  = m->fold ? below(p->s, 4) : 0;
    i32     test = 0xfb14 + (how & 1);      // ref.test, ref.test null
    i32     k    = below(p->s, m->ngc + countof(abstract));
    if (how>=2 && (isgc(t) || t==T_EXTERNREF)) {
        if (t == T_EXTERNREF) {
            put(p, 0xfb1a);                 // any.convert_extern
        }
        put(p, 0x10, m->nhosts + m->fold - 1);
        return;
    } else if (how && isgc(t)) {
        put(p, test, k<m->ngc ? T_GCREF + k : abstract[k-m->ngc]);
    } else if (how && isfuncfamily(t)) {
        put(p, test, below(p->s, m->ntypes));   // the index: see heapof
    } else {
        put(p, 0xd1, t);
    }
    put(p, 0xad);
}

static void putint(Adapt *p, i32 k)
{
    put(p, 0x41, 0, 0, k);
}

// Move the reference on the stack into the table for its kind, at an index
// of this place's own, and now and then copy a part of the table over
// another. False with nothing done without a table.
static b32 keep(Adapt *p, u8 t)
{
    u8  top   = reftop(t);
    u8  as    = top==T_ANYREF ? (u8)T_EXTERNREF : top;
    i32 table = p->tables[top==T_EXNREF ? 0 : top==T_FUNCREF ? 1 : 2];
    i32 l     = table<0 ? -1 : scratch(p, as);
    if (l < 0) {
        return 0;
    }
    if (as != top) {
        put(p, 0xfb1b);                     // extern.convert_any
    }
    put(p, 0x21, l);
    putint(p, p->nkept++ % KEPT);
    put(p, 0x20, l);
    put(p, 0x26, table);
    if (!below(p->s, 16)) {
        i32 n = below(p->s, KEPT);
        putint(p, below(p->s, KEPT-n+1));
        putint(p, below(p->s, KEPT-n+1));
        putint(p, n);
        put(p, 0xfc0e, table, table);
    }
    return 1;
}

// A drop of a value of type t: into seen or a table, or as it was.
static void observe(Adapt *p, u8 t)
{
    i32 v = -1;
    if (reftop(t) && !below(p->s, 2) && keep(p, t)) {
        return;
    } else if (p->seen<0 || !t || (t==T_V128 && (v = scratch(p, t))<0)) {
        put(p, 0x1a, t);
        return;
    }
    switch (t) {
    case T_I64:                 break;
    case T_I32: put(p, 0xad);   break;
    case T_F64: put(p, 0xbd);   break;
    case T_F32:
        put(p, 0xbc);
        put(p, 0xad);
        break;
    case T_V128:
        put(p, 0x22, v);
        put(p, vop(29), 0, 0);      // i64x2.extract_lane
        mixseen(p);
        put(p, 0x20, v);
        put(p, vop(29), 0, 1);
        break;
    default:
        observeref(p, t);
    }
    mixseen(p);
}

static b32 mostly(Adapt *p)
{
    return below(p->s, 8) != 0;
}

static void pushfield(Adapt *p, u8 t);

// Push a new exception of any of the module's tags, thrown and caught here,
// whose own exnrefs may be new ones as well. False with nothing pushed
// where there is no room.
static b32 makeexn(Adapt *p)
{
    Module *m = p->m;
    Func   *f = p->f;
    if (!m->ntags || p->nest==2 || p->depth>MAXDEPTH-2 ||
        f->nlabels>MAXLABELS-3) {
        return 0;
    }
    i32 x  = below(p->s, m->ntags);
    i32 at = f->nlabels;
    f->labels[f->nlabels++] = CL_CATCHALLREF;
    f->labels[f->nlabels++] = 0;            // no tag
    f->labels[f->nlabels++] = 0;
    put(p, 0x02, 0, 0, (i64)T_EXNREF - 0x80);
    put(p, 0x1f, 1, at, -64);
    p->nest++;
    for (i32 i = 0; i < tagtype(m, x)->np; i++) {
        pushfield(p, tagtype(m, x)->p[i]);
    }
    p->nest--;
    put(p, 0x08, x);
    put(p, 0x0b);
    put(p, 0x00);
    put(p, 0x0b);
    return 1;
}

// Push a reference of type t that isn't null: a function, or a new object,
// i31 or exception. Returns its own type, or 0 with nothing pushed where
// there is none to be had.
static u8 makeref(Adapt *p, u8 t)
{
    Module *m = p->m;
    i32     cand[(i32)MAXFUNCS + MAXGC];
    i32     n = 0;
    if (t==T_EXTERNREF && m->ngc) {
        makeref(p, T_ANYREF);
        put(p, 0xfb1b);                     // extern.convert_any
        return t;
    } else if (t == T_EXNREF) {
        return makeexn(p) ? t : 0;
    } else if (isfuncfamily(t)) {
        n = refcands(m, t, cand);
        if (!n) {
            return 0;
        }
        i32 f = cand[below(p->s, n)];
        put(p, 0xd2, m->nhosts + f);
        return (u8)(T_REF | m->funcs[f].type);
    } else if (!isgc(t)) {
        return 0;
    }
    for (i32 i = 0; i < m->ngc; i++) {
        if (fitsalloc(m, i, t)) cand[n++] = i;
    }
    b32 i31 = t==T_ANYREF || t==T_EQREF || t==T_I31REF;
    i32 k   = below(p->s, n + i31);
    if (n+i31 == 0) {
        return 0;
    } else if (k == n) {
        put(p, 0x41, 0, 0, (i32)drawbits(p->s, 4));
        put(p, 0xfb1c);                     // ref.i31
        return T_I31REF;
    } else if (m->gctypes[cand[k]].array) {
        put(p, 0x41, 0, 0, 8 + below(p->s, 8));
        put(p, 0xfb07, cand[k]);
    } else {
        put(p, 0xfb01, cand[k]);
    }
    return (u8)(T_GCREF + cand[k]);
}

// Push a value to store in a field of storage type t.
static void pushfield(Adapt *p, u8 t)
{
    static i32 ints[] = {
        0, 1, -1, 0x7f, 0x80, 0xff, 0x7fff, 0x8000, 0xffff, 0x12345678,
    };
    Func *f = p->f;
    switch (t) {
    case T_I8: case T_I16: case T_I32:
        putint(p, ints[below(p->s, countof(ints))]);
        return;
    case T_I64: put(p, 0x42, 0, 0, (i64)drawbits(p->s, 8));  return;
    case T_F32: put(p, 0x43, 0, 0, (i64)drawbits(p->s, 4));  return;
    case T_F64: put(p, 0x44, 0, 0, (i64)drawbits(p->s, 8));  return;
    case T_V128:
        affirm(f->vpool && f->nvpool<=MAXVPOOL-16);
        putlane(f->vpool+f->nvpool+0, 8, drawbits(p->s, 8));
        putlane(f->vpool+f->nvpool+8, 8, drawbits(p->s, 8));
        put(p, vop(VCONST), 0, 0, f->nvpool);
        f->nvpool += 16;
        return;
    }
    if ((nonnull(t) || below(p->s, 4)) && makeref(p, t)) {
        return;
    }
    put(p, 0xd0, nullableof(t));
    if (nonnull(t)) {
        put(p, 0xd4);                       // no function has it: a trap
    }
}

// and the integer on the stack, an i64 if wide, with mask
static void maskwith(Adapt *p, b32 wide, i64 mask)
{
    put(p, wide ? 0x42 : 0x41, 0, 0, mask);
    put(p, wide ? 0x83 : 0x71);
}

// A call_indirect, or a return_call_indirect, made to work (tame)
static void tamecall(Adapt *p, Ins *in)
{
    Module *m    = p->m;
    Type   *t    = m->types + in->a;
    Table  *tab  = m->tables + in->b;
    b32     tail = in->op == 0x13;
    i32     f    = -1;
    for (i32 i = 0, at = below(p->s, m->nfuncs); i<m->nfuncs && f<0; i++) {
        i32 k = (at + i) % m->nfuncs;
        f = m->funcs[k].type==in->a ? k : f;
    }
    if (f < 0) {
        put(p, 0x1a);
        for (i32 i = t->np-1; i >= 0; i--) {
            observe(p, t->p[i]);
        }
        for (i32 i = 0; i < t->nr; i++) {
            pushfield(p, t->r[i]);
        }
        *in = Ins{tail ? 0x0f : 0x01, 0, 0, 0, 0};
        return;
    }
    i32 l = scratch(p, tab->addr64 ? T_I64 : T_I32);
    if (l<0 || tab->type!=T_FUNCREF || below(p->s, 2)) {
        put(p, 0x1a);
        *in = Ins{tail ? 0x12 : 0x10, m->nhosts + f, 0, 0, 0};
        return;
    }
    maskwith(p, tab->addr64, 7);
    put(p, 0x22, l);
    put(p, 0xd2, m->nhosts + f);
    put(p, 0x26, in->b);
    put(p, 0x20, l);
}

// Make a trap at the instruction, whose next one is next, less likely (see
// the header).
static void tame(Adapt *p, Ins *in, Ins *next)
{
    Module *m   = p->m;
    i32     op  = in->op;
    i32     cls = op>=OP_SIMD ? (i32)vrange(op-OP_SIMD)->cls : -1;
    if ((op>=0x28 && op<=0x3e) || (cls>=0 && vmemclass(cls))) {
        i32 k    = in->mem ? in->mem-1 : 0;
        b32 wide = (m->features & SMITH_M7) && m->mems[k].addr64;
        i32 l    = -1;                      // the value above the address
        if (op>=0x36 && op<=0x3e) {
            l = scratch(p, stores[op-0x36].t);
        } else if (cls>=0 && cls!=V_LOAD) {
            l = scratch(p, T_V128);
        }
        in->k &= 0xff;
        if (op<=0x35 || cls==V_LOAD) {
            maskwith(p, wide, 0x3fff);
        } else if (l >= 0) {
            put(p, 0x21, l);
            maskwith(p, wide, 0x3fff);
            put(p, 0x20, l);
        }
        return;
    }
    switch (op) {
    case 0x41: case 0x42:           // an index's or a length's mask
        if ((in->k==15 || in->k==31) && next->op==(op==0x41 ? 0x71 : 0x83)) {
            in->k = 7;
        }
        break;
    case 0x25:                      // table.get
        maskwith(p, m->tables[in->a].addr64, 7);
        break;
    case 0xfb06: case 0xfb07:       // array.new, array.new_default
        put(p, 0x41, 0, 0, 8);
        put(p, 0x72);
        break;
    case 0xfb09: case 0xfb0a:       // array.new_data, array.new_elem
    case 0xfb10: case 0xfb11: case 0xfb12: case 0xfb13:     // the bulk ones
    case 0xfc08: case 0xfc0c:       // memory.init, table.init
        maskwith(p, 0, 3);
        break;
    case 0xfc11:                    // table.fill, table.copy
        maskwith(p, m->tables[in->a].addr64, 3);
        break;
    case 0xfc0e:
        maskwith(p, m->tables[in->a].addr64 && m->tables[in->b].addr64, 3);
        break;
    case 0x11: case 0x13:
        tamecall(p, in);
        break;
    }
}

// The bottom of reference type t's hierarchy, nullable, by its code
static u8 bottomof(u8 t)
{
    switch (t) {
    case T_EXNREF:    return SWASHM_NULLEXNREF;
    case T_EXTERNREF: return SWASHM_NULLEXTERNREF;
    }
    return isgc(t) ? SWASHM_NULLREF : SWASHM_NULLFUNCREF;
}

// Code between smith's (see the header)

// Between the writes to an object and the reads, a collection or more:
// now and then make another object, or call the host function that yields,
// if the module imports it.
static void disturb(Adapt *p)
{
    i32 how = below(p->s, 3);
    if (how == 1) {
        makeref(p, T_ANYREF);
        observe(p, T_ANYREF);
    }
    for (i32 i = 0; how==2 && i<p->m->nhosts; i++) {
        if (p->m->hosts[i] == H_YIELD) put(p, 0x10, i);
    }
}

// GC type h, or one that it declares as an ancestor and that has field k
static i32 ancestor(Adapt *p, i32 h, i32 k)
{
    GcType *t = p->m->gctypes;
    for (i32 n = below(p->s, 4); n>0 && t[h].super; n--) {
        h = k<t[t[h].super-1].nf ? t[h].super-1 : h;
    }
    return h;
}

// Read field k of the struct, or the element of the array (k -1, its index
// on top), of type h on the stack.
static void readfield(Adapt *p, i32 h, i32 k)
{
    i32 f  = k<0 ? 0 : k;
    u8  t  = p->m->gctypes[h].f[f];
    i32 op = k<0 ? 0xfb0b : 0xfb02;
    op += ispacked(t) ? 1 + below(p->s, 2) : 0;     // _s, _u
    h = ancestor(p, h, f);
    put(p, op, h, f);
    observe(p, unpacked(p->m->gctypes[h].f[f]));
}

// Push the constant expression's object, if it is of GC type h.
static b32 pushmade(Adapt *p, i32 h)
{
    if (p->made<0 || p->madetype!=h || below(p->s, 4)) {
        return 0;
    }
    put(p, 0x23, p->made);
    if (p->m->globals[p->made].type == T_EXTERNREF) {
        put(p, 0xfb1a);
    }
    put(p, 0xfb16, T_GCREF + h);
    return 1;
}

static void exercisestruct(Adapt *p, i32 h, i32 l)
{
    GcType *t = p->m->gctypes + h;
    if (!pushmade(p, h)) {
        for (i32 k = 0; k < t->nf; k++) {
            pushfield(p, t->f[k]);
        }
        put(p, 0xfb00, h);
    }
    put(p, 0x21, l);
    for (i32 k = 0; k < t->nf; k++) {
        if (t->mut[k] && below(p->s, 2)) {
            put(p, 0x20, l);
            pushfield(p, t->f[k]);
            put(p, 0xfb05, ancestor(p, h, k), k);
        }
    }
    disturb(p);
    for (i32 k = 0; k < t->nf; k++) {
        put(p, 0x20, l);
        readfield(p, h, k);
    }
}

// A passive segment for array type h, -1 for none, and into *n how many
// elements it has. Smith's code may have dropped it: then a trap.
static i32 picksegment(Adapt *p, i32 h, i32 *n)
{
    Module *m    = p->m;
    u8      t    = m->gctypes[h].f[0];
    i32     size = elemsize(t);
    i32     nseg = size ? m->ndatas : m->nelems;
    i32     at   = nseg ? below(p->s, nseg) : 0;
    for (i32 j = 0; j < nseg; j++) {
        i32   i = (at + j) % nseg;
        Elem *e = m->elems + i;
        if (size && m->datas[i].mode==SEG_PASSIVE) {
            *n = m->datas[i].len / size;
            return i;
        } else if (!size && e->mode==SEG_PASSIVE &&
                   (e->type==t || (isgc(t) && isgc(e->type) &&
                                   heapsub(m, e->type, t)))) {
            *n = e->n;
            return i;
        }
    }
    return -1;
}

// An array type whose elements type h's can hold: h or another
static i32 picksource(Adapt *p, i32 h)
{
    Module *m  = p->m;
    i32     at = below(p->s, m->ngc);
    for (i32 i = 0; i < m->ngc; i++) {
        i32     k = (at + i) % m->ngc;
        GcType *t = m->gctypes + k;
        if (t->array && refis(m, t->f[0], m->gctypes[h].f[0])) {
            return k;
        }
    }
    return h;
}

static void exercisearray(Adapt *p, i32 h, i32 l)
{
    GcType *t     = p->m->gctypes + h;
    u8      et    = t->f[0];
    i32     size  = elemsize(et);           // 0 for references
    i32     len   = 1 + below(p->s, et==T_EXNREF ? 2 : 12);
    i32     avail = 0;
    i32     seg   = picksegment(p, h, &avail);
    i32     how   = below(p->s, seg<0 || !avail ? 3 : 4);
    if (pushmade(p, h)) {
        how = -1;
        len = p->madelen;
    } else if (how<2 && !below(p->s, 16)) {
        len = 1 + below(p->s, 1<<15);
    }
    switch (how) {
    case 0:
        pushfield(p, et);
        putint(p, len);
        put(p, 0xfb06, h);
        break;
    case 1:
        putint(p, len);
        put(p, 0xfb07, h);
        break;
    case 2:
        for (i32 i = 0; i < len; i++) {
            pushfield(p, et);
        }
        put(p, 0xfb08, h, len);
        break;
    case 3: {
        len = 1 + below(p->s, avail);
        i32 from = below(p->s, avail - len + 1);
        b32 past = !below(p->s, 32);        // none, from past the end
        from = past ? avail+1 : from;
        putint(p, size ? from*size : from);
        putint(p, past ? 0 : len);
        put(p, size ? 0xfb09 : 0xfb0a, h, seg);
    } break;
    }
    put(p, 0x21, l);

    for (i32 k = t->mut[0] ? below(p->s, 5) : 0; k > 0; k--) {
        // Now and then a trap at the edge: one too many, or none, to or
        // from past the end
        i32 edge = below(p->s, 16) ? 0 : 1 + below(p->s, 3);
        i32 how  = below(p->s, seg<0 ? 5 : 7);
        i32 have = how<4 ? len : how>4 ? avail : len<12 ? len : 12;
        i32 most = have<len ? have : len;   // of the source, and of both
        i32 n    = edge<2 ? below(p->s, most+1) : 0;
        i32 to   = edge==2 ? len+1 : below(p->s, len-n+1);
        i32 from = edge==3 ? have+1 : below(p->s, have-n+1);
        i32 src  = 0;                       // its type
        n += edge == 1;
        put(p, 0x20, l);
        switch (how) {
        case 0:
            putint(p, to<len ? to : edge ? len : 0);
            pushfield(p, et);
            put(p, 0xfb0e, h);
            break;
        case 1:
            putint(p, to);
            pushfield(p, et);
            putint(p, n);
            put(p, 0xfb10, h);
            break;
        case 2: case 3: case 4:             // onto itself, or from another
            putint(p, to);
            src = how<4 ? h : picksource(p, h);
            if (how < 4) {
                put(p, 0x20, l);
            } else {
                for (i32 i = 0; i < have; i++) {
                    pushfield(p, p->m->gctypes[src].f[0]);
                }
                put(p, 0xfb08, src, have);
            }
            putint(p, from);
            putint(p, n);
            put(p, 0xfb11, h, src);
            break;
        default:
            putint(p, to);
            putint(p, size ? from*size : from);
            putint(p, n);
            put(p, size ? 0xfb12 : 0xfb13, h, seg);
        }
    }

    disturb(p);
    put(p, 0x20, l);
    put(p, 0xfb0f);
    observe(p, T_I32);
    for (i32 k = 0; k < 4; k++) {
        put(p, 0x20, l);
        putint(p, below(p->s, 64) ? below(p->s, len) : len);
        readfield(p, h, -1);
    }
}

// What pushref pushed: its type, but for whether it may be null, and what
// it was made as, or 0 for what only the run tells
struct Pushed {
    u8  type;
    b32 null;
    u8  made;
};

// Push a reference of top's hierarchy: a parameter's, a local's or a new
// one, half the time through a local of type top, or the translator would
// know what it is.
static Pushed pushref(Adapt *p, u8 top)
{
    Func *f  = p->f;
    Type *ft = p->m->types + f->type;
    i32   n  = ft->np + f->nuser;
    i32   l  = below(p->s, n);              // 0 of none
    b32   lc = l >= ft->np;                 // unset yet, if non-null
    u8    t  = l>=n ? 0 : lc ? f->locals[l - ft->np] : ft->p[l];
    if (t && reftop(t)==top && !(lc && nonnull(t))) {
        put(p, 0x20, l);
        return Pushed{nullableof(t), !nonnull(t), 0};
    } else if (top==T_ANYREF && t==T_EXTERNREF) {
        put(p, 0x20, l);
        put(p, 0xfb1a);                     // the host's, internalized
        return Pushed{top, 1, 0};
    }
    t = nullableof(makeref(p, top));
    if (!t) {
        put(p, 0xd0, top);
        return Pushed{top, 1, 0};
    }
    l = below(p->s, 2) ? scratch(p, top) : -1;
    if (l < 0) {
        if (t == T_EXNREF) {                // of a block, which is nullable
            put(p, 0xd4);
        }
        return Pushed{t, 0, t};
    }
    put(p, 0x21, l);
    put(p, 0x20, l);
    return Pushed{top, 1, t};
}

// A type of top's hierarchy to test or cast a reference to, which was made
// as one of type made if not 0: half the time one that it is.
static u8 picktarget(Adapt *p, u8 top, u8 made)
{
    static u8 anys[] = {
        T_ANYREF, T_EQREF, T_I31REF, T_STRUCTREF, T_ARRAYREF, T_NULLREF,
    };
    Module *m    = p->m;
    b32     func = top == T_FUNCREF;
    i32     how  = below(p->s, 8);
    if (how<2 && isgc(made)) {
        for (;;) {
            u8 t = anys[below(p->s, countof(anys))];
            if (refis(m, made, t)) return t;
        }
    } else if (how<4 && isconcrete(made)) {
        i32 t = heapidx(made);
        for (i32 n = below(p->s, 4); n>0 && m->decls[t].super; n--) {
            t = m->decls[t].super - 1;
        }
        return (u8)(T_REFNULL | t);
    } else if (how<4 && isgcconcrete(made)) {
        return (u8)(T_GCREF + ancestor(p, gcidx(made), -1));
    } else if (how==4 && isconcrete(made)) {    // a type apart, or the same
        i32 at = below(p->s, m->ntypes);        //   one again
        for (i32 i = 0; i < m->ntypes; i++) {
            i32 t = (at + i) % m->ntypes;
            if (sametype(m->types+t, m->types+heapidx(made))) {
                return (u8)(T_REFNULL | t);
            }
        }
    } else if (how%4 && func) {
        return (u8)(T_REFNULL | below(p->s, m->ntypes));
    } else if (how%2 && top==T_ANYREF) {
        return (u8)(T_GCREF + below(p->s, m->ngc));
    }
    return top==T_ANYREF ? anys[below(p->s, countof(anys))]
         : below(p->s, 2) ? top : bottomof(top);
}

// A test or a cast of a reference of top's hierarchy
static void exercisecast(Adapt *p, u8 top)
{
    b32    cast = below(p->s, 2);
    b32    null = below(p->s, 2);
    Pushed r    = pushref(p, top);
    u8     to   = picktarget(p, top, r.made);
    b32    sure = r.made && refis(p->m, r.made, to);
    cast = cast && (sure || !below(p->s, 8));   // or most would trap
    put(p, (cast ? 0xfb16 : 0xfb14) + null, heapof(to));
    observe(p, cast ? to : (u8)T_I32);
}

// A branch on what a reference of top's hierarchy is, op one of br_on_null,
// br_on_non_null, br_on_cast and br_on_cast_fail. Now and then a number
// goes along, or is left behind, so that the branch has to move values, or
// it leaves two blocks:
//   block (result i32? top?)             ; br_on_null leaves the reference
//     i32?  block?  i32?  reference  op  what fell through dropped  end?
//     i32?  ref.null
//   end
static void exercisebranch(Adapt *p, u8 top, i32 op)
{
    Module *m    = p->m;
    b32     cast = op >= 0xfb18;
    b32     left = !below(p->s, 4);
    b32     more = !below(p->s, 4);
    b32     deep = !below(p->s, 4);
    b32     with = op != 0xd5;
    Type    bt   = {};
    bt.nr   = 2;
    bt.r[0] = T_I32;
    bt.r[1] = top;
    i32 t = more && with ? addtype(m, bt) : 0;
    more = more && t>=0;                    // else the type table is full
    i64 code = with ? (i64)top-0x80 : more ? (i64)T_I32-0x80 : -64;
    put(p, 0x02, 0, 0, more && with ? t : code);
    if (left) putint(p, 5);
    if (deep) put(p, 0x02, 0, 0, -64);
    if (more) putint(p, 6);

    Pushed r = pushref(p, top);
    if (!cast) {
        put(p, op, deep);
        if (!with) observe(p, r.type);
    } else {
        b32 fail  = op == 0xfb19;
        u8  to    = picktarget(p, top, r.made);
        u8  from  = below(p->s, 2) && refis(m, to, r.type) ? r.type : top;
        b32 fnull = r.null || below(p->s, 2);
        b32 tnull = fnull && below(p->s, 2);
        put(p, op, deep, heapof(from), heapof(to));
        p->code[p->len-1].mem = fnull | tnull<<1;   // which are nullable
        if (fail && below(p->s, 2)) {       // it is one: a cast must pass
            put(p, 0xfb16 + tnull, heapof(to));
        }
        observe(p, fail ? to : from);
    }
    if (more) observe(p, T_I32);
    if (deep) put(p, 0x0b);
    if (left) observe(p, T_I32);
    if (more) putint(p, 7);
    if (with) put(p, 0xd0, top);
    put(p, 0x0b);
    if (with) observe(p, top);
    if (more) observe(p, T_I32);
}

// Throw an exception to two clauses, in a try_table of this code's own:
//   block (result i32)
//     block (result ...)
//       block (result ...)
//         try_table (clause 1) (clause 0)  values  throw  end
//         unreachable
//       end
//       read clause 0's values, i32.const 0, br 1
//     end
//     read clause 1's, i32.const 1
//   end
// The first is of any tag, the second mostly one that catches: neither
// may, and then the exception is smith's code's. Now and then it is one
// thrown before, or a host function's, whose call is then the last thing
// in the try_table; or a tail call, whose exception no clause here is for.
static void exerciseexn(Adapt *p)
{
    Module *m = p->m;
    Func   *f = p->f;
    i32     hosts[NXHOSTS] = {-1, -1, -1};
    for (i32 i = 0; i < m->nhosts; i++) {
        if (m->hosts[i] >= XHBASE) {
            hosts[m->hosts[i] - XHBASE] = i;
        }
    }
    i32     x = below(p->s, m->ntags);
    i32     l = scratch(p, T_EXNREF);
    Clause  cl[2] = {};
    Type    types[2] = {};
    i64     codes[2] = {};
    for (i32 i = 0; i < 2; i++) {
        cl[i].kind  = below(p->s, NCLAUSEKINDS);
        cl[i].tag   = i || !below(p->s, 4) ? below(p->s, m->ntags) : x;
        cl[i].depth = i;
        Type *t = types + i;
        if (!payload(m, cl+i, t)) {
            cl[i].kind = CL_CATCHALL;
            *t         = Type{};
        }
        b32 index = t->nr>1 || (t->nr && istyped(t->r[0]));
        codes[i] = !t->nr ? -64 : index ? addtype(m, *t) : (i64)t->r[0]-0x80;
        if (index && codes[i]<0) {
            return;                         // the type table is full
        }
    }
    if (f->nlabels > MAXLABELS-6) {
        return;
    }
    i32 at = f->nlabels;
    for (i32 i = 1; i >= 0; i--) {
        f->labels[f->nlabels++] = cl[i].kind;
        f->labels[f->nlabels++] = cl[i].tag;
        f->labels[f->nlabels++] = cl[i].depth;
    }

    put(p, 0x02, 0, 0, (i64)T_I32 - 0x80);
    put(p, 0x02, 0, 0, codes[1]);
    put(p, 0x02, 0, 0, codes[0]);
    put(p, 0x1f, 2, at, -64);
    if (!below(p->s, 4)) {
        if ((l>=0 && below(p->s, 2)) || !makeexn(p)) {
            put(p, l<0 ? 0xd0 : 0x20, l<0 ? (i32)T_EXNREF : l);
        }                                   // null at first: a trap
        if (hosts[XH_RETHROW]>=0 && below(p->s, 2)) {
            put(p, 0x10, hosts[XH_RETHROW]);
        } else {
            put(p, 0x0a);
        }
    } else if (hosts[XH_THROW]>=0 && !below(p->s, 3)) {
        b32 tail = (m->features & SMITH_TAILCALL) && !m->types[f->type].nr;
        putint(p, 1 | below(p->s, 256));    // even: it doesn't throw
        put(p, tail && !below(p->s, 4) ? 0x12 : 0x10, hosts[XH_THROW]);
    } else {
        Type *t = tagtype(m, x);
        for (i32 i = 0; i < t->np; i++) {
            pushfield(p, t->p[i]);
        }
        put(p, 0x08, x);
    }
    put(p, 0x0b);
    put(p, 0x00);
    for (i32 i = 0; i < 2; i++) {
        put(p, 0x0b);
        for (i32 k = types[i].nr-1; k >= 0; k--) {
            if (types[i].r[k]==T_EXNREF && l>=0) {
                put(p, 0x22, l);
            }
            observe(p, types[i].r[k]);
        }
        putint(p, i);
        if (!i) put(p, 0x0c, 1);
    }
    put(p, 0x0b);
    observe(p, T_I32);
}

// References compared: i31s of the same number or of one other bit, of
// which the last isn't kept, or any, seldom null, with itself, another or
// null; and an i31's number, read either way.
static void exerciseeq(Adapt *p)
{
    static i32 bits[] = {0, 0, 1, 1<<30, (i32)0x80000000};
    i32 l = scratch(p, T_EQREF);
    i32 k = (i32)drawbits(p->s, 4);
    if (l < 0) {
        return;
    } else if (below(p->s, 2)) {
        putint(p, k);
        put(p, 0xfb1c);
        put(p, 0x22, l);
        putint(p, k ^ bits[below(p->s, countof(bits))]);
        put(p, 0xfb1c);
        put(p, 0xd3);
        observe(p, T_I32);
        put(p, 0x20, l);
        put(p, 0xfb16, T_I31REF);
        put(p, 0xfb1d + below(p->s, 2));    // i31.get_s, i31.get_u
    } else {
        if (below(p->s, 8)) {
            makeref(p, T_EQREF);
        } else {
            put(p, 0xd0, T_EQREF);
        }
        put(p, 0x22, l);
        switch (below(p->s, 3)) {
        case 0: put(p, 0x20, l);          break;
        case 1: makeref(p, T_EQREF);      break;
        case 2: put(p, 0xd0, T_NULLREF);  break;
        }
        put(p, 0xd3);
    }
    observe(p, T_I32);
}

// A null out of a local of the bottom type, teed into one of its top
static void exercisenull(Adapt *p)
{
    static u8 tops[] = {T_FUNCREF, T_EXTERNREF, T_EXNREF, T_ANYREF};
    Module *m = p->m;
    u8      t = tops[below(p->s, 2 + (m->ntags>0) + (m->ngc>0))];
    t = t==T_EXNREF && !m->ntags ? (u8)T_ANYREF : t;
    i32 from = scratch(p, bottomof(t));
    i32 to   = scratch(p, t);
    if (from>=0 && to>=0) {
        put(p, 0x20, from);
        put(p, 0x22, to);
        observe(p, t);
        put(p, 0x20, to);
        observe(p, t);
    }
}

static void exercise(Adapt *p)
{
    Module *m = p->m;
    i32     k = below(p->s, 64);
    if (k == 0) {
        exercisenull(p);
        return;
    } else if (k < 4) {
        static u8 tops[] = {T_FUNCREF, T_EXTERNREF, T_EXNREF, T_ANYREF};
        u8 top = tops[below(p->s, m->ngc ? 4 : 3)];
        exercisebranch(p, top, 0xd5 + below(p->s, 2));
        return;
    } else if (m->ntags && (!m->ngc || !below(p->s, 3))) {
        exerciseexn(p);
        return;
    }
    i32 h = below(p->s, m->ngc);
    i32 l = scratch(p, (u8)(T_GCREF + h));
    k = below(p->s, 12);
    if (k == 0) {
        exerciseeq(p);
    } else if (k<8 || l<0) {
        u8 top = k>3 || l<0 ? T_ANYREF : k>1 ? T_FUNCREF
               : m->ntags && below(p->s, 2) ? T_EXNREF : T_EXTERNREF;
        if (below(p->s, 5) < 2) {
            exercisecast(p, top);
        } else {
            exercisebranch(p, top, 0xfb18 + below(p->s, 2));
        }
    } else if (m->gctypes[h].array) {
        exercisearray(p, h, l);
    } else {
        exercisestruct(p, h, l);
    }
}

static void adaptfunc(Adapt *p, Arena *a)
{
    Func *f  = p->f;
    p->len     = 0;
    p->cap     = 64*(f->len + 16);
    p->code    = alloc<Ins>(a, p->cap);
    p->depth   = 0;
    p->own     = f->nlocals;
    p->nans[0] = p->nans[1] = -1;
    for (i32 i = 0; i < f->len; i++) {
        i32 bits = openbits(f->code + i);
        if (bits) {                 // these must have room: three have
            scratch(p, scratchtype(f->code+i, bits));
        }
    }

    i32 np    = p->m->types[f->type].np;
    i32 every = p->seen>=0 && (p->m->ngc || p->m->ntags) ? 16 : 0;
    for (i32 i = 0; i < f->len; i++) {
        Ins in = f->code[i];
        if (every && i>1 && p->depth<MAXDEPTH-5 && !below(p->s, every)) {
            exercise(p);            // regioncosts has room for MAXDEPTH
        }
        for (i32 k = 0; i==1 && k<f->nuser; k++) {      // the entry's mark
            u8 t = f->locals[k];                        //   comes first
            if (isref(t) && !nonnull(t) && below(p->s, 4) && makeref(p, t)) {
                put(p, 0x21, np + k);
            }
        }
        if (in.op==0xfb06 || in.op==0xfb07) {
            maskwith(p, 0, ARRAYLEN);
        }
        if (mostly(p)) {
            tame(p, &in, f->code + (i<f->len-1 ? i+1 : i));
        }
        switch (in.op) {
        case 0x1a:
            observe(p, (u8)in.a);
            continue;
        case 0xd0: {
            i32 how = below(p->s, 8);
            i32 l   = -1;
            if (how<5 && makeref(p, (u8)in.a)) {
                continue;
            } else if (how < 7) {
                l = scratch(p, bottomof((u8)in.a));
            }
            if (l >= 0) {
                put(p, 0x20, l);
                continue;
            }
        } break;
        case OP_SIMD+261: case OP_SIMD+262:     // relaxed, with -r: madd,
        case OP_SIMD+263: case OP_SIMD+264:     //   nmadd, dot_add
        case OP_SIMD+275:
            in.op = vop(VBITSELECT);
            break;
        case OP_SIMD+274:                       // dot
            in.op = vop(VAND);
            break;
        }
        append(p, in);
        i32 bits = openbits(&in);
        if (bits) {
            canonical(p, scratchtype(&in, bits), bits);
        }
    }
    f->code = p->code;
    f->len  = p->len;
    f->live = p->len;
}

// Add the tables for keep, as many as have room.
static void addtables(Adapt *p)
{
    static u8 types[] = {T_EXNREF, T_FUNCREF, T_EXTERNREF};
    Module *m  = p->m;
    i32     at = below(p->s, countof(types));
    for (i32 i = 0; i < countof(types); i++) {
        i32 k = (i32)((at + i) % countof(types));
        p->tables[k] = -1;
        if (m->ntables<MAXTABLES && (types[k]!=T_EXNREF || m->ntags)) {
            m->tables[m->ntables] = Table{types[k], 1, KEPT, KEPT, 0, 0};
            p->tables[k] = m->ntables++;
        }
    }
}

// A max for a memory or table of min: its own if that is close
static u64 closemax(u64 min, b32 hasmax, u64 max)
{
    return hasmax && max>=min && max<min+4 ? max : min+4;
}

// A passive segment of references that one of the module's arrays can
// take, whose items differ: smith's are seldom of such a type.
static void addsegment(Module *m, Stream *s)
{
    i32 at = m->ngc ? below(s, m->ngc) : 0;
    for (i32 i = 0; i<m->ngc && m->nelems<MAXELEMS; i++) {
        GcType *g = m->gctypes + (at + i)%m->ngc;
        u8      t = g->f[0];
        if (!g->array || (t!=T_FUNCREF && !isgc(t))) {
            continue;
        }
        Elem *e  = m->elems + m->nelems++;
        e->mode  = SEG_PASSIVE;
        e->type  = t;
        e->exprs = 1;
        e->n     = MAXELEMLEN;
        for (i32 k = 0; k < e->n; k++) {
            i32 cand[MAXGC];
            i32 n = 0;
            for (i32 h = 0; h < m->ngc; h++) {
                if (heapsub(m, (u8)(T_GCREF + h), t)) cand[n++] = h;
            }
            b32 i31 = t==T_ANYREF || t==T_EQREF || t==T_I31REF;
            e->items[k] = below(s, 3) ? below(s, nallfuncs(m)) : -1;
            if (i31 && below(s, 3)) {
                e->gcitems[k] = GI_I31 | (i64)drawbits(s, 4)<<16;
            } else if (n) {                 // an array's length tells it
                e->gcitems[k] = GI_NEW | cand[below(s, n)]<<8 | (i64)k<<16;
            }
        }
        return;
    }
}

// Types that smith's modules have seldom or never: a GC type that extends
// the open one with the most ancestors, one that holds an exnref and a
// typed function reference, or an array of either, and a function type that
// differs from another in not being final, alone.
static void addtypes(Module *m, Stream *s)
{
    i32 f             = m->funcs[below(s, m->nfuncs)].type;
    i32 depths[MAXGC] = {};
    i32 deep          = -1;
    for (i32 h = 0; h < m->ngc; h++) {      // ancestors come first
        GcType *t = m->gctypes + h;
        depths[h] = t->super ? depths[t->super-1] + 1 : 0;
        deep = t->open && (deep<0 || depths[h]>depths[deep]) ? h : deep;
    }
    if (deep>=0 && m->ngc<MAXGC && below(s, 2)) {
        GcType *t = m->gctypes + m->ngc++;
        *t       = m->gctypes[deep];
        t->super = deep + 1;
    }
    if (m->ngc && m->ngc<MAXGC && below(s, 2)) {
        GcType *t = m->gctypes + m->ngc++;
        i32     k = m->ntags && below(s, 2);
        t->array  = below(s, 2);
        t->nf     = t->array ? 1 : 2;
        t->f[k]   = (u8)(T_REFNULL | f);
        t->f[!k]  = m->ntags ? (u8)T_EXNREF : t->f[k];
        t->mut[0] = t->mut[1] = 1;
    }
    if (m->ngc && m->ntypes<MAXTYPES && plaindecl(m->decls+f)) {
        declare(m, m->types[f], 0, 1, 0);
    }
}

// The operations of a constant expression that push a value of storage type
// t: putcexpr writes a byte for each, or an integer's constant. Many for a
// v128, more than there is room for.
static i32 constcost(u8 t)
{
    switch (t) {
    case T_I8: case T_I16: case T_I32: case T_I64:  return 1;
    case T_F32:                                     return 1 + 4;
    case T_F64:                                     return 1 + 8;
    case T_V128:                                    return 2 + 16;
    }
    return 3;
}

// An index in two bytes, since one alone may be an opcode to putcexpr
static void constindex(Cexpr *e, i32 i)
{
    putcop(e, 0x80 | i, 0);
    putcop(e, 0, 0);
}

static void constvalue(Module *m, Stream *s, Cexpr *e, u8 t)
{
    b32 i31 = t==T_ANYREF || t==T_EQREF || t==T_I31REF;
    switch (t) {
    case T_I8: case T_I16: case T_I32:
        putcop(e, 0x41, (i32)drawbits(s, 4));
        return;
    case T_I64:
        putcop(e, 0x42, (i64)drawbits(s, 8));
        return;
    case T_F32: case T_F64:
        putcop(e, t==T_F32 ? 0x43 : 0x44, 0);
        for (i32 i = 1; i < constcost(t); i++) {
            i32 b = (i32)drawbits(s, 1);
            putcop(e, b==0x23 || b==0x41 || b==0x42 ? 0 : b, 0);
        }
        return;
    }
    if (i31 && below(s, 4)) {
        putcop(e, 0x41, (i32)drawbits(s, 4));
        putcop(e, 0xfb, 0);
        putcop(e, 0x1c, 0);                 // ref.i31
    } else if (t==T_FUNCREF && below(s, 4)) {
        putcop(e, 0xd2, 0);
        constindex(e, below(s, nallfuncs(m)));
    } else if (isgcconcrete(t) || isconcrete(t)) {
        putcop(e, 0xd0, 0);
        constindex(e, isconcrete(t) ? heapidx(t) : m->ntypes + gcidx(t));
    } else {
        putcop(e, 0xd0, 0);
        putcop(e, t, 0);
    }
}

// A global whose constant expression makes an object of operands, where
// smith's have none, or an i31 of 16 bits: of a GC type whose fields all
// have room among MAXCOPS operations. Its own type is abstract, or
// externref.
static void addconstant(Adapt *p)
{
    Module *m = p->m;
    p->made = -1;
    if (!m->ngc || m->nglobals==countof(m->globals)) {
        return;
    }
    i32 at = below(p->s, m->ngc);
    for (i32 i = 0; i < m->ngc; i++) {
        i32     h    = (at + i) % m->ngc;
        GcType *t    = m->gctypes + h;
        i32     cost = 4 + t->array;        // the instruction, a length
        for (i32 k = 0; k < t->nf; k++) {
            cost += constcost(t->f[k]);
        }
        if (!t->nf || cost>MAXCOPS) {
            continue;
        }
        static u8 types[] = {T_ANYREF, T_EQREF, T_STRUCTREF, T_EXTERNREF};
        i32     k = below(p->s, cost+2>MAXCOPS ? 3 : 4);
        Global *g = m->globals + m->nglobals;
        p->made     = m->nglobals++;
        p->madetype = h;
        p->madelen  = 1 + below(p->s, 8);
        g->type     = k==2 && t->array ? (u8)T_ARRAYREF : types[k];
        g->mut      = below(p->s, 2);
        return;
    }
}

// Its expression, once no function type is to come before the GC types
static void writeconstant(Adapt *p)
{
    Module *m    = p->m;
    Global *g    = m->globals + p->made;
    GcType *t    = m->gctypes + p->madetype;
    Cexpr  *e    = &g->expr;
    i32     conv = g->type==T_EXTERNREF ? 2 : 0;
    i32     all  = p->madelen*constcost(t->f[0]) + 5 + conv;
    b32     each = t->array && all<=MAXCOPS && below(p->s, 2);
    i32     n    = each ? p->madelen : t->nf;
    for (i32 k = 0; k < n; k++) {
        constvalue(m, p->s, e, t->f[t->array ? 0 : k]);
    }
    if (t->array && !each) {
        putcop(e, 0x41, p->madelen);
    }
    putcop(e, 0xfb, 0);                     // struct.new, array.new or
    putcop(e, !t->array ? 0 : each ? 8 : 6, 0);     // array.new_fixed
    constindex(e, m->ntypes + p->madetype);
    if (each) {
        putcop(e, p->madelen, 0);
    }
    b32 back = g->type==T_ANYREF && e->n+4<=MAXCOPS && below(p->s, 2);
    if (conv || back) {
        putcop(e, 0xfb, 0);
        putcop(e, 0x1b, 0);                 // extern.convert_any
    }
    if (back) {
        putcop(e, 0xfb, 0);
        putcop(e, 0x1a, 0);                 // any.convert_extern
    }
}

// A start function of exercises alone. Smith's are rare, since they must
// happen to have no parameters and no results.
static void addstart(Module *m, Stream *s, Arena *a)
{
    enum { NOPS = 96 };             // for about three of them
    i32 i = m->nfuncs;
    i32 t = m->start>=0 || i==MAXFUNCS || below(s, 8) ? -1 : addtype(m, {});
    if (t < 0) {
        return;
    }
    Func *f   = m->funcs + i;
    f->type   = t;
    f->code   = alloc<Ins>(a, NOPS+1);
    f->labels = alloc<i32>(a, MAXLABELS);
    f->active = alloc<u8>(a, 1);
    f->vpool  = alloc<u8>(a, MAXVPOOL);
    for (; f->len < NOPS; f->len++) {
        f->code[f->len].op = 0x01;
    }
    f->code[f->len++].op = 0x0b;
    m->start  = m->nhosts + i;
    m->nfuncs = i + 1;
}

static void adapt(Module *m, Stream *s, Arena *a)
{
    Adapt p = {};
    p.m     = m;
    p.s     = s;
    p.seen  = -1;
    b32 some = mostly(&p);          // no memory of 0 pages
    m->memmin    = m->memmin || !some ? m->memmin : 1;
    m->memmax    = (u32)closemax(m->memmin, m->memhasmax, m->memmax);
    m->memhasmax = 1;
    for (i32 i = 0; i < m->nmems; i++) {
        Mem *mm = m->mems + i;
        mm->min    = mm->min || !some ? mm->min : 1;
        mm->max    = closemax(mm->min, mm->hasmax, mm->max);
        mm->hasmax = 1;
    }
    for (i32 i = 0; i < m->ntables; i++) {
        Table *t = m->tables + i;
        t->min    = t->min>=10 || !mostly(&p) ? t->min : 10;
        t->max    = (u32)closemax(t->min, t->hasmax, t->max);
        t->hasmax = 1;
    }
    m->globals[m->special].initk = BUDGET;
    if (m->nglobals < countof(m->globals)) {
        Global *g = m->globals + m->nglobals;
        g->type   = T_I64;
        g->mut    = 1;
        g->initop = 0x42;
        p.seen    = m->nglobals++;
    }
    addtypes(m, s);
    addsegment(m, s);
    addtables(&p);
    addconstant(&p);
    addstart(m, s, a);
    for (i32 i = 0; i < m->nfuncs; i++) {
        if (i != m->fold-1) {       // the reader stays as it is
            p.f = m->funcs + i;
            adaptfunc(&p, a);
        }
    }
    if (p.made >= 0) {
        writeconstant(&p);
    }
}


// The calls

enum {
    A_BITS,                         // a number's or a v128's: lo, hi
    A_NULL,
    A_FUNC,                         // defined function lo
    A_HOST,                         // host reference lo, internalized for
    A_I31,                          //   a GC type; an i31, externalized
    A_EXN,                          //   for externref; a new exception of
};                                  //   the harness's tag, of lo

struct Arg {
    i32 kind;
    u8  type;                       // smith's
    u64 lo;
    u64 hi;
};

struct Planned {
    i32 func;
    Arg args[MAXPARAMS];
};

struct Plan {
    Planned calls[MAXPLAN];
    i32     n;
};

// An argument of type t. A function is one that ref.func gives the type,
// as smith's code takes them (refcands): a non-null type always has one.
static Arg pickarg(Module *m, Stream *s, u8 t)
{
    static u32 i32s[] = {0, 1, 0xffffffff, 0x80000000, 0x7fffffff, 2, 100};
    static u32 f32s[] = {
        0, 0x80000000, 0x7fc00000, 0x7fa00001, 0xffc00123, 0x7f800000,
        0x3f800000,
    };
    static u64 f64s[] = {
        0, 0x8000000000000000, 0x7ff8000000000000, 0x7ff4000000000001,
        0xfff8000000000123, 0x7ff0000000000000, 0x3ff0000000000000,
    };
    Arg r = {};
    i32 k = below(s, 10);
    r.type = t;
    switch (t) {
    case T_I32:
        r.lo = k<7 ? i32s[k] : drawbits(s, 4);
        return r;
    case T_I64:
        r.lo = k<7 ? (u64)(i32)i32s[k] : drawbits(s, 8);
        return r;
    case T_F32:
        r.lo = k<7 ? f32s[k] : drawbits(s, 4);
        return r;
    case T_F64:
        r.lo = k<7 ? f64s[k] : drawbits(s, 8);
        return r;
    case T_V128:
        r.lo = k<4 ? f64s[k] : drawbits(s, 8);
        r.hi = k<7 ? f64s[k] : drawbits(s, 8);
        return r;
    case T_EXNREF:
        r.kind = k<5 ? A_NULL : A_EXN;
        r.lo   = drawbits(s, 1);
        return r;
    case T_EXTERNREF: case T_ANYREF:
        r.kind = k<3 ? A_NULL : k<7 || !m->ngc ? A_HOST : A_I31;
        r.lo   = r.kind==A_I31 ? drawbits(s, 4) : (u64)below(s, HOSTREFS);
        r.lo  &= r.kind==A_HOST && t==T_ANYREF ? ~(u64)1 : ~(u64)0;
        return r;
    case T_EQREF: case T_I31REF:
        r.kind = k<3 ? A_NULL : A_I31;
        r.lo   = drawbits(s, 4);
        return r;
    case T_STRUCTREF: case T_ARRAYREF:
        r.kind = A_NULL;
        return r;
    }
    i32 cand[MAXFUNCS];
    i32 n = refcands(m, t, cand);
    affirm(n || !nonnull(t));
    r.kind = n && (nonnull(t) || k>=3) ? A_FUNC : A_NULL;
    r.lo   = n ? (u64)cand[below(s, n)] : 0;
    return r;
}

// Each function once, then as many again at random
static Plan makeplan(Module *m, Stream *s)
{
    Plan p = {};
    p.n = m->nfuncs + below(s, m->nfuncs + 1);
    for (i32 i = 0; i < p.n; i++) {
        Planned *c = p.calls + i;
        c->func    = i<m->nfuncs ? i : below(s, m->nfuncs);
        Type *t    = m->types + m->funcs[c->func].type;
        for (i32 k = 0; k < t->np; k++) {
            c->args[k] = pickarg(m, s, t->p[k]);
        }
    }
    return p;
}


// Words

struct Text {
    char *data;
    iz    len;
};

[[gnu::format(printf, 2, 3)]]
static void say(Text *t, char const *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    i32 n = vsnprintf(t->data+t->len, (uz)(TEXTBYTES-t->len), fmt, ap);
    va_end(ap);
    check(n>=0 && n<TEXTBYTES-t->len, "too many words");
    t->len += n;
}

// A v128's lane i of 64 bits
static u64 half(swashm_V128 v, i32 i)
{
    u64 r = 0;
    for (i32 k = 7; k >= 0; k--) {
        r = r<<8 | v.bytes[8*i+k];
    }
    return r;
}

// The words of a value, gathered before any is told: telling a GC object
// runs its module's reader, and the other references the host holds don't
// outlive that.
struct Said {
    struct {
        char text[48];
        i32  root;                  // the object to read, or 0
    }   word[MAXSAID];
    i32 n;
};

[[gnu::format(printf, 2, 3)]]
static void word(Said *w, char const *fmt, ...)
{
    check(w->n < MAXSAID, "too many words in a value");
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(w->word[w->n].text, sizeof(w->word[0].text), fmt, ap);
    va_end(ap);
    w->word[w->n++].root = 0;
}

// A word of the extern or any hierarchy: a host reference by its number,
// unless it is in a box, which the host can't look into; an i31's value;
// and an object as one, to be read
static void wordref(Said *w, Run *r, u64 v)
{
    if (!v) {
        word(w, "null");
        return;
    } else if ((v&3) == 2) {
        word(w, "host %llu", swashm_externpayload(v) & 0xff);   // argval's
        return;
    }
    i32 kind = swashm_gckind(r->store, v);
    if (kind == SWASHM_GC_HOST) {
        word(w, "host box");
        return;
    } else if (kind == SWASHM_GC_I31) {
        word(w, "i31 %d", swashm_i31value(v, 1));
    } else {
        check(kind==SWASHM_GC_STRUCT || kind==SWASHM_GC_ARRAY,
              "a reference to nothing");
        word(w, "object");
    }
    w->word[w->n-1].root = swashm_root(r->store, v);
    check(w->word[w->n-1].root > 0, "a reference can't be rooted");
}

static Module *current;             // the module that runs
static u8     *binary;              //   and its bytes

// A function's number: funcid's, or for a failed instance, which exports
// none, its index among the module's own.
static i64 funcnumber(Run *r, swashm_Func *f)
{
    i64          id = funcid(r, f);
    swashm_Frame at = swashm_funcinfo(f);
    return id==-2 && at.instance==r->inst ? at.funcidx - current->nhosts : id;
}

// A tag's number: tagid's, or for a failed instance its index among the
// tags that it imports, or -2 for its own, which JavaScript can't get at.
static i64 tagnumber(Run *r, swashm_Tag *tag)
{
    i64 id = tagid(r, tag);
    for (i32 i = 0, k = 0; i<r->nimports && id==-2; i++) {
        if (r->externs[i].kind == SWASHM_EXTERN_TAG) {
            id = r->externs[i].as.tag==tag ? k : id;
            k++;
        }
    }
    return id;
}

// The words of a value: the driver's (putsee)
static void wordval(Said *w, Run *r, swashm_Val v, i32 depth)
{
    u32 c = (u32)(v.type & 0xff);
    if (isfuncval(v.type)) {
        i64 id = v.as.func ? funcnumber(r, v.as.func) : -1;
        id<0 ? word(w, id==-1 ? "null" : "unknown") : word(w, "func %lld", id);
        return;
    } else if (isgcval(v.type) || c==SWASHM_EXTERNREF) {
        wordref(w, r, v.as.ref);
        return;
    } else if (c == SWASHM_EXNREF) {
        if (!v.as.ref || !depth) {
            word(w, v.as.ref ? "deep" : "null");
            return;
        }
        swashm_Tag *tag = swashm_exntag(r->store, v.as.ref);
        swashm_Val  args[MAXPARAMS] = {};
        i32         n = swashm_exnargs(r->store, v.as.ref, args, MAXPARAMS);
        if (!tag || n<0 || n>MAXPARAMS) {
            word(w, "dead %llx", v.as.ref);     // V8 has none of these
            return;
        }
        i64 id = tagnumber(r, tag);
        if (id < 0) {
            word(w, "unknown");
            return;
        }
        word(w, "tag %lld", id);
        for (i32 i = n-1; i >= 0; i--) {
            wordval(w, r, args[i], depth-1);
        }
        return;
    }
    swashm_V128 x = v.as.v128;
    switch (v.type) {
    case SWASHM_I32: word(w, "i32 %x", (u32)v.as.i32);              return;
    case SWASHM_I64: word(w, "i64 %llx", (u64)v.as.i64);            return;
    case SWASHM_F32: word(w, "f32 %x", v.as.f32);                   return;
    case SWASHM_F64: word(w, "f64 %llx", v.as.f64);                 return;
    case SWASHM_V128: word(w, "v128 %llx %llx", half(x, 1), half(x, 0));
                                                                    return;
    }
    check(0, "a value of an unknown type");
}

// Tell n values, the last first, each object as the reader (a function's
// index, or -1) folds it.
static void sayvals(Text *t, Run *r, i32 reader, swashm_Val *v, i32 n)
{
    static Said w;
    w.n = 0;
    for (i32 i = n-1; i >= 0; i--) {
        wordval(&w, r, v[i], DEPTH);
    }
    for (i32 i = 0; i < w.n; i++) {
        say(t, " %s", w.word[i].text);
        i32 root = w.word[i].root;
        if (!root) {
            continue;
        }
        if (reader >= 0) {
            swashm_Val arg = {SWASHM_ANYREF, {}};
            swashm_Val res = {};
            arg.as.ref = swashm_rootget(r->store, root);
            swashm_setfuel(r->x, FUEL);
            swashm_Result c = swashm_call(r->x, r->funcs[reader], &arg, 1,
                                          &res, 1);
            check(c.status == SWASHM_OK, "the reader failed");
            say(t, " fold %llx", (u64)res.as.i64);
        }
        swashm_unroot(r->store, root);
    }
}

static void saythrown(Text *t, Run *r, i32 reader, u64 exn)
{
    swashm_Val v = {SWASHM_EXNREF, {}};
    v.as.ref = exn;
    sayvals(t, r, reader, &v, 1);
}

static void saymemory(Text *t, swashm_Memory *mem)
{
    swashm_Str b = swashm_membytes(mem);
    u32        h = 0x811c9dc5;
    for (iz i = 0; i < b.len; i += 4) {
        u8 *p = b.data + i;
        u32 w = (u32)p[0] | (u32)p[1]<<8 | (u32)p[2]<<16 | (u32)p[3]<<24;
        if (w) {                    // v8diff.mjs's hash
            h  = (h ^ (u32)(i/4)) * 0x01000193;
            h  = (h ^ w) * 0x01000193;
            h ^= h >> 15;
        }
    }
    say(t, " mem %lld %x", (long long)(b.len>>16), h);
}

// A trap's name, for v8diff.mjs's table
static char const *trapname(i32 trap)
{
    static char const *names[] = {
        "", "unreachable", "memory", "table", "undefined", "uninitialized",
        "signature", "divzero", "overflow", "conversion", "nullfunc",
        "nullref", "nullexn", "host", "internal", "cast", "array",
        "nullstruct", "nullarray", "nulli31",
    };
    static_assert(countof(names) == SWASHM_TRAP_NULLI31+1);
    check(trap>0 && trap<countof(names), "an unknown trap");
    return names[trap];
}


// Runs in swashm

static i32 nested;                  // the status of a nested call that ran
                                    //   out of something, or 0

// A trap: its kind, and where, or for a host function's where that was
// called
struct Trap {
    i32         kind;
    b32         wasm;
    i32         func;
    swashm_Size offset;
};
static Trap sidetrap;               // the side exec's that reenter passed
                                    //   on: its caller's is a host's

static u64 const REENTERMUL = 0x9e3779b97f4a7c15;

// h with a value's word mixed in, for reenter's result, as putreenter does
static u64 reenterword(u64 h, swashm_Val v)
{
    swashm_V128 x = v.as.v128;
    switch (v.type) {
    case SWASHM_I32:  return mix64(h, (u32)v.as.i32);
    case SWASHM_F32:  return mix64(h, v.as.f32);
    case SWASHM_I64:  return mix64(h, (u64)v.as.i64);
    case SWASHM_F64:  return mix64(h, v.as.f64);
    case SWASHM_V128: return mix64(mix64(h, half(x, 1)), half(x, 0));
    }
    return mix64(h, isfuncval(v.type) ? !!v.as.func : !!v.as.ref);
}

static Trap trapof(swashm_Exec *x, swashm_Result r)
{
    swashm_Frame f[3] = {};
    swashm_Size  n    = swashm_backtrace(x, f, countof(f));
    i32          i    = r.trap == SWASHM_TRAP_HOST;
    if (i && n>1 && f[1].instance) {
        // A function that made a tail call has its frame here until the host
        // function returns, but none in V8
        i32 op = binary[f[1].offset];
        i += op==0x12 || op==0x13 || op==0x15;
    }
    Trap t = {};
    t.kind   = r.trap;
    t.wasm   = n>i && f[i].instance;
    t.func   = f[i].funcidx;
    t.offset = f[i].offset;
    return t;
}

// smith.cpp's hostreenter for this comparison: no call starves, and the
// result depends on nothing that V8's side can't see. The argument picks
// a defined function and makes its arguments; -1 before the instance is
// ready, when V8's side has no driver yet, and in calls too deep.
static int reenter(swashm_Call *c)
{
    maybecollect(c);
    Host   *h   = (Host *)c->user;
    Module *m   = current;
    u32     arg = (u32)c->slots[0];
    c->slots[0] = 0xffffffff;
    if (swashm_instancestate(c->caller)!=SWASHM_READY ||
        h->depth==MAXREENTER) {
        return SWASHM_OK;
    }
    i32          k    = (i32)(arg % (u32)m->nfuncs);
    Type        *t    = m->types + m->funcs[k].type;
    swashm_Func *f    = swashm_exportat(c->caller, k).as.func;
    swashm_Type *type = swashm_signature(swashm_functypeof(f)).params;
    swashm_Val   args[MAXPARAMS] = {};
    swashm_Val   res[MAXRESULTS] = {};
    for (i32 i = 0; i < t->np; i++) {
        args[i].type    = type[i];
        args[i].as.v128 = swashm_V128{};
        switch (t->p[i]) {
        case T_I32: case T_F32:
            args[i].as.i32 = (i32)(arg + (u32)i);
            break;
        case T_I64: case T_F64:
            args[i].as.i64 = (i64)(arg * REENTERMUL);
            break;
        }
        i32 cand[MAXFUNCS];
        if (istyped(t->p[i]) && nonnull(t->p[i])) {
            check(refcands(m, t->p[i], cand), "a parameter's type is unused");
            args[i].as.func = swashm_exportat(c->caller, cand[0]).as.func;
        }
    }

    swashm_Exec *x = h->sameexec ? c->exec : h->side;
    h->depth++;                     // no yield stops below here
    swashm_Result r = swashm_call(x, f, args, t->np, res, t->nr);
    h->depth--;
    if (r.resumable) {
        swashm_abandon(x);
    }
    switch (r.status) {
    case SWASHM_OK: {
        u64 sum = 0x100;
        for (i32 i = t->nr-1; i >= 0; i--) {
            sum = reenterword(sum, res[i]);
        }
        c->slots[0] = (u32)sum;
    } return SWASHM_OK;
    case SWASHM_TRAP:
        sidetrap = x==c->exec ? sidetrap : trapof(x, r);
        return r.status;
    case SWASHM_EXCEPTION:
        return hostthrew(c->exec, x==c->exec ? r.status
                                             : swashm_throw(c, r.exn));
    }
    nested = r.status;
    return swashm_trap(c, swashm_str("a nested call ran out of something"));
}

// smith.cpp's hostgrow, but -1 before the instance is ready
static int grow(swashm_Call *c)
{
    if (swashm_instancestate(c->caller) != SWASHM_READY) {
        c->slots[0] = 0xffffffff;
        return SWASHM_OK;
    }
    return hostgrow(c);
}

struct Mode {
    char const *name;
    b32         gc;                 // load with SWASHM_F_GC
    i32         stress;             // swashm_Test.gcstress
    u64         young;              // swashm_Config.gcyoung
};

static swashm_Module *load(u8 *block, u8 *wasm, iz len, b32 gc)
{
    swashm_Arena      perm = {(char *)block, (char *)block + LOADBYTES};
    swashm_LoadConfig conf = {};
    conf.features = gc ? SWASHM_F_V3 : SWASHM_F_V3 & ~SWASHM_F_GC;
    swashm_Load ld = swashm_load(&perm, swashm_Arena{}, {wasm, len}, &conf);
    if (!ld.module) {
        fprintf(stderr, "%s: module rejected: status %d, offset %lld: "
                "%.*s\n", fuzzname, ld.status, (long long)ld.offset,
                (int)ld.message.len, (char *)ld.message.data);
        exit(1);
    }
    return ld.module;
}

// A host reference is by its number. An odd one, always an externref, has a
// payload that takes a box in the any hierarchy (§11.8).
static swashm_Val argval(Run *r, swashm_Type type, Arg *a)
{
    b32        wide = a->type==T_EXTERNREF && (a->lo & 1);
    swashm_Val v    = {type, {}};
    swashm_Val n    = {SWASHM_I32, {}};
    v.as.v128 = swashm_V128{};      // all of it: null is a word of 0
    switch (a->kind) {
    case A_FUNC: v.as.func = r->funcs[a->lo];                       break;
    case A_HOST: v.as.ref  = swashm_externref(a->lo | (u64)wide<<40); break;
    case A_I31:  v.as.ref  = swashm_i31((i32)a->lo);                break;
    case A_EXN:
        n.as.i32 = (i32)a->lo;
        v.as.ref = swashm_newexn(r->store, hosttag(r), &n, 1);
        check(!!v.as.ref, "no room for an exception");
        break;
    case A_BITS:
        switch (a->type) {
        case T_I32: v.as.i32 = (i32)a->lo;                          break;
        case T_F32: v.as.f32 = (u32)a->lo;                          break;
        case T_V128:
            putlane(v.as.v128.bytes+0, 8, a->lo);
            putlane(v.as.v128.bytes+8, 8, a->hi);
            break;
        default:    v.as.i64 = (i64)a->lo;
        }
    }
    return v;
}

// Say how a call or an instantiation on x ended, but for its values.
// False when it ran out of something, or one within it did: say of what.
static b32 sayend(Text *t, swashm_Exec *x, swashm_Result res)
{
    Trap trap = {};
    switch (nested ? nested : res.status) {
    case SWASHM_OK:        say(t, "ok");      return 1;
    case SWASHM_EXCEPTION: say(t, "throw");   return 1;
    case SWASHM_EXHAUSTED: say(t, "stack");   return 0;
    case SWASHM_OUTOFFUEL: say(t, "fuel");    return 0;
    case SWASHM_OOM:       say(t, "memory");  return 0;
    case SWASHM_TRAP:
        trap = trapof(x, res);
        if (trap.kind==SWASHM_TRAP_HOST && sidetrap.kind) {
            trap = sidetrap;
        }
        say(t, "trap %s", trapname(trap.kind));
        if (trap.wasm) {
            say(t, " %d %llx", trap.func, (u64)trap.offset);
        }
        return 1;
    }
    check(0, "an unknown status");
    return 0;
}

// The globals, tables and memories, or of a failed instance the memories
// that it imported, which are the host's
static void saystate(Text *t, Run *r, Module *m, b32 ok)
{
    if (!ok) {
        for (i32 i = 0; i < r->nimports; i++) {
            swashm_Extern e = r->externs[i];
            b32 again = e.kind != SWASHM_EXTERN_MEMORY;
            for (i32 k = 0; k < i; k++) {
                again |= r->externs[k].as.ptr == e.as.ptr;
            }
            if (!again) {
                saymemory(t, e.as.memory);
            }
        }
        return;
    }
    static i32 kinds[] = {
        SWASHM_EXTERN_GLOBAL, SWASHM_EXTERN_TABLE, SWASHM_EXTERN_MEMORY,
    };
    swashm_Size ne = swashm_exportcount(r->module);
    for (i32 k = 0; k < countof(kinds); k++) {
        for (swashm_Size i = 0; i < ne; i++) {
            swashm_Extern e = swashm_exportat(r->inst, i);
            swashm_Val    v = {};
            if (e.kind != kinds[k]) {
                continue;
            } else if (e.kind == SWASHM_EXTERN_GLOBAL) {
                v = swashm_globalget(e.as.global);
                sayvals(t, r, m->fold-1, &v, 1);
            } else if (e.kind == SWASHM_EXTERN_MEMORY) {
                saymemory(t, e.as.memory);
            } else {
                u64 n = swashm_tablesize(e.as.table);
                say(t, " size %llx", n);
                for (u64 j = 0; j < n; j++) {
                    v = swashm_tableget(e.as.table, j);
                    sayvals(t, r, m->fold-1, &v, 1);
                }
            }
        }
    }
}

// Run the module's calls in one mode, on region block slot, and say what
// came of them, as v8diff.mjs reads it: JSON, but for the mode's name.
// False when it ran out of something, and then the rest is missing.
static b32 runmode(Text *t, Module *m, Plan *plan, u8 *wasm, iz len,
                   Mode *mode, i32 slot, Stream s)
{
    static u8 *perm;
    if (!perm) {
        perm = (u8 *)malloc((uz)LOADBYTES);
        check(!!perm, "out of memory");
    }
    swashm_Module *mod = load(perm, wasm, len, mode->gc);

    i64       fuel = mode->stress || mode->young ? GCFUEL : FUEL;
    RunConfig rc   = {};
    rc.sameexec = below(&s, 2) ^ slot;      // the modes differ in these too
    rc.collect  = below(&s, 2) ^ slot;
    rc.yields   = 1;
    rc.fuel     = fuel;
    rc.sidefuel = fuel;
    rc.gc       = mode->gc && m->ngc;
    rc.gcyoung  = mode->young;
    swashm_Test hooks = {};
    hooks.gcstress = mode->stress;
    swashm_testset(&hooks);

    static Run r;
    current  = m;
    binary   = wasm;
    nested   = 0;
    sidetrap = Trap{};
    check(setup(&r, regionblock(slot), mod, &rc)==SETUP_OK, "setup failed");
    swashm_Result res = settle(&r, r.init);
    say(t, "\"init\":\"");
    b32 going = sayend(t, r.x, res);
    b32 live  = going && res.status==SWASHM_OK;
    if (going && res.status==SWASHM_EXCEPTION) {
        saythrown(t, &r, -1, res.exn);
    }
    ready(&r);
    say(t, "\",\"calls\":[");
    for (i32 i = 0; live && going && i<plan->n; i++) {
        Planned     *c = plan->calls + i;
        swashm_Func *f = r.funcs[c->func];
        swashm_Signature sig = swashm_signature(swashm_functypeof(f));
        swashm_Val args[MAXPARAMS]  = {};
        swashm_Val vals[MAXRESULTS] = {};
        for (i32 k = 0; k < sig.nparams; k++) {
            args[k] = argval(&r, sig.params[k], c->args+k);
        }
        swashm_Val budget = {SWASHM_I32, {}};
        budget.as.i32 = BUDGET;
        swashm_Extern g = swashm_exportat(r.inst, m->nfuncs + m->special);
        check(swashm_globalset(g.as.global, budget) == SWASHM_OK,
              "no budget");
        swashm_setfuel(r.x, fuel);
        swashm_setfuel(r.side, fuel);
        sidetrap = Trap{};
        res = settle(&r, swashm_call(r.x, f, args, sig.nparams,
                                     vals, sig.nresults));
        say(t, i ? ",\"" : "\"");
        going = sayend(t, r.x, res);
        if (going && res.status==SWASHM_OK) {
            sayvals(t, &r, m->fold-1, vals, sig.nresults);
        } else if (going && res.status==SWASHM_EXCEPTION) {
            saythrown(t, &r, m->fold-1, res.exn);
        }
        say(t, "\"");
        if (res.resumable) {
            swashm_abandon(r.x);
        }
    }
    say(t, "]");
    if (going) {
        say(t, ",\"state\":\"");
        saystate(t, &r, m, live);
        say(t, "\"");
    }
    swashm_testset(0);
    return going;
}


// Modules for V8

static void putop(Buf *b, i32 op)
{
    if (op >= 0xfb00) {
        putbyte(b, op >> 8);
        putuleb(b, op & 0xff);
    } else {
        putbyte(b, op);
    }
}

static void putopi(Buf *b, i32 op, i64 index)
{
    putop(b, op);
    putuleb(b, (u64)index);
}

static void puttype(Buf *b, u8 *p, i32 np, u8 *r, i32 nr)
{
    putbyte(b, 0x60);
    putuleb(b, (u64)np);
    for (i32 i = 0; i < np; i++) putvaltype(b, p[i]);
    putuleb(b, (u64)nr);
    for (i32 i = 0; i < nr; i++) putvaltype(b, r[i]);
}

static void putimport(Buf *b, char const *mod, char const *name, i32 index,
                      i32 kind)
{
    putname(b, mod, -1);
    putname(b, name, index);
    putbyte(b, kind);
}

static void putexport(Buf *b, char const *name, i32 index, i32 kind, i64 what)
{
    putname(b, name, index);
    putbyte(b, kind);
    putuleb(b, (u64)what);
}

// A function's body, emptied for the next
static void putcode(Buf *sec, Buf *body)
{
    putuleb(sec, (u64)body->len);
    putbytes(sec, body->data, body->len);
    body->len = 0;
}

static void putmagic(Buf *b)
{
    static u8 magic[] = {0, 'a', 's', 'm', 1, 0, 0, 0};
    putbytes(b, magic, countof(magic));
}

// The module's name, alone in a name section, which V8 shows with every
// frame of the module's
static void putmodulename(Buf *b, char const *name)
{
    i32 len = (i32)strlen(name);
    putbyte(b, 0);
    putuleb(b, (u64)len + 8);
    putname(b, "name", -1);
    putbyte(b, 0);
    putuleb(b, (u64)len + 1);
    putname(b, name, -1);
}

// The driver's functions: its imports, smith's functions, then its own. The
// host module has the first imports and the first of its own like it: they
// tell values.
enum { D_NUM, D_FUNC, D_REF, D_MARK, D_HOST, D_NEWEXN, D_SMITH };
enum {
    D_SEEV128, D_SEEREF, D_SEEEXN, D_MIX, D_REENTER, D_GROW, D_STATE, D_OWN,
};

// The driver's types, after smith's, then a block type per tag, the
// harness's first
enum {
    DT_VOID, DT_NUM, DT_FUNC, DT_REF, DT_MARK, DT_HOST, DT_NEWEXN, DT_V128,
    DT_EXN, DT_MIX, DT_I32, DT_TAGS,
};

// js.num's kinds and js.mark's words, in v8diff.mjs's order
enum {
    NUM_I32, NUM_I64, NUM_F32, NUM_F64, NUM_FOLD, NUM_TAG, NUM_SIZE,
    NUM_HIGH, NUM_LOW,              // a v128's halves
};
enum { SAY_OK, SAY_THROW, SAY_NULL, SAY_DEEP, SAY_UNKNOWN };

// Tell the i64 on the stack
static void putnum(Buf *b, i32 kind)
{
    putconst(b, 0x41, kind);
    putopi(b, 0x10, D_NUM);
}

static void putmark(Buf *b, i32 what)
{
    putconst(b, 0x41, what);
    putopi(b, 0x10, D_MARK);
}

// Tell the value of smith's type t on the stack, in wordval's words, in a
// module whose own functions start at index own. An exception's depth is a
// constant, or -1 in D_SEEEXN: its own less one.
static void putsee(Buf *b, i32 own, u8 t, i32 depth)
{
    switch (t) {
    case T_F32:
        putop(b, 0xbc);
        [[fallthrough]];
    case T_I32:
        putop(b, 0xad);
        putnum(b, t==T_I32 ? NUM_I32 : NUM_F32);
        return;
    case T_F64:
        putop(b, 0xbd);
        [[fallthrough]];
    case T_I64:
        putnum(b, t==T_I64 ? NUM_I64 : NUM_F64);
        return;
    case T_V128:
        putopi(b, 0x10, own + D_SEEV128);
        return;
    case T_EXTERNREF:
        putconst(b, 0x41, 0);
        putopi(b, 0x10, own + D_SEEREF);
        return;
    case T_EXNREF:
        if (depth < 0) {
            putopi(b, 0x20, 1);
            putconst(b, 0x41, 1);
            putop(b, 0x6b);
        } else {
            putconst(b, 0x41, depth);
        }
        putopi(b, 0x10, own + D_SEEEXN);
        return;
    }
    if (isgc(t)) {
        putop(b, 0xfb1b);           // extern.convert_any
        putconst(b, 0x41, 1);
        putopi(b, 0x10, own + D_SEEREF);
        return;
    }
    putopi(b, 0x10, D_FUNC);
}

// D_SEEV128: param 0 is the v128
static void putseev128(Buf *b)
{
    putuleb(b, 0);
    for (i32 i = 1; i >= 0; i--) {
        putopi(b, 0x20, 0);
        putopi(b, 0xfd, 29);
        putbyte(b, i);
        putnum(b, i ? NUM_HIGH : NUM_LOW);
    }
    putop(b, 0x0b);
}

// D_SEEREF: param 0 is an externref, which the function reader folds if it
// is an i31 or an object, unless reader is -1, and param 1 whether it was
// of the any hierarchy
static void putseeref(Buf *b, i32 reader)
{
    putuleb(b, 0);
    putopi(b, 0x20, 0);
    putopi(b, 0x20, 1);
    putopi(b, 0x10, D_REF);
    if (reader >= 0) {
        putopi(b, 0x20, 0);
        putop(b, 0xfb1a);
        putop(b, 0xfb14);                   // ref.test (ref eq)
        putbyte(b, T_EQREF);
        putopi(b, 0x04, 0x40);
        putopi(b, 0x20, 0);
        putop(b, 0xfb1a);
        putopi(b, 0x10, reader);
        putnum(b, NUM_FOLD);
        putop(b, 0x0b);
    }
    putop(b, 0x0b);
}

// D_SEEEXN: an exception, at most so deep (params: the exnref, the depth),
// thrown again and caught by each of n tags in turn. Tag 0 is the
// harness's, tag i smith's tag tags[i-1], and type blocks+i the block's
// whose results are its values.
static void putseeexn(Buf *b, i32 own, Module *m, i32 *tags, i32 n, i32 blocks)
{
    putuleb(b, 0);
    putopi(b, 0x20, 0);
    putop(b, 0xd1);
    putopi(b, 0x04, 0x40);
    putmark(b, SAY_NULL);
    putop(b, 0x0f);
    putop(b, 0x0b);
    putopi(b, 0x20, 1);
    putop(b, 0x45);
    putopi(b, 0x04, 0x40);
    putmark(b, SAY_DEEP);
    putop(b, 0x0f);
    putop(b, 0x0b);

    putopi(b, 0x02, 0x40);
    for (i32 i = n-1; i >= 0; i--) {
        putop(b, 0x02);
        putsleb(b, blocks + i);
    }
    putopi(b, 0x1f, 0x40);
    putuleb(b, (u64)(n + 1));
    for (i32 i = 0; i < n; i++) {
        putopi(b, CL_CATCH, i);
        putuleb(b, (u64)i);
    }
    putopi(b, CL_CATCHALL, n);
    putopi(b, 0x20, 0);
    putop(b, 0x0a);
    putop(b, 0x0b);
    putop(b, 0x00);
    for (i32 i = 0; i < n; i++) {
        putop(b, 0x0b);                     // tag i's values are here
        putconst(b, 0x42, i ? tags[i-1] : (i32)HOSTTAG);
        putnum(b, NUM_TAG);
        if (!i) {
            putsee(b, own, T_I32, -1);
        } else {
            Type *t = tagtype(m, tags[i-1]);
            for (i32 k = t->np-1; k >= 0; k--) {
                putsee(b, own, t->p[k], -1);
            }
        }
        putop(b, 0x0f);
    }
    putop(b, 0x0b);
    putmark(b, SAY_UNKNOWN);
    putop(b, 0x0b);
}

// The host module's functions: its imports, after D_MARK, then its own,
// first those that tell values
enum {
    HM_TRAP = D_MARK + 1, HM_REENTER, HM_GROW, HM_RAISE, HM_OWN,
    HM_SEEEXN = HM_OWN + (i32)D_SEEEXN, HM_HOSTS,
};

// The module "host" of smith's imports (see the header): js.trap notes
// that a trap is the host's. Its "thrown" tells an exception, when a start
// function's ended the instantiation, so that there is no driver: js.raise
// throws it.
static iz hostmodule(u8 *dst, Module *m, Arena scratch)
{
    static struct {
        u8  p[4];
        i32 np;
        u8  r[3];
        i32 nr;
    } types[] = {
        {{T_I32}, 1, {}, 0},                                    // 0
        {{}, 0, {}, 0},
        {{T_I32}, 1, {T_I32}, 1},                               // 2
        {{T_I64, T_F64, T_F32, T_I32}, 4, {T_F64, T_I32, T_I64}, 3},
        {{T_EXTERNREF, T_FUNCREF}, 2, {T_FUNCREF, T_EXTERNREF}, 2},
        {{T_EXNREF}, 1, {}, 0},                                 // 5
        {{T_I32}, 1, {T_EXNREF}, 1},
        {{}, 0, {T_I32, T_EXNREF}, 2},                          // 7
        {{T_I64, T_I32}, 2, {}, 0},                             // D_NUM
        {{T_FUNCREF}, 1, {}, 0},
        {{T_EXTERNREF, T_I32}, 2, {}, 0},                       // D_SEEREF
        {{T_V128}, 1, {}, 0},
        {{T_EXNREF, T_I32}, 2, {}, 0},                          // 12
        {{}, 0, {T_I32}, 1},                // the harness's tag's block
    };
    static u8 trap[] = {                    // if (x & 1) js.trap, trap
        0, 0x20, 0, 0x41, 1, 0x71, 0x04, 0x40, 0x10, HM_TRAP, 0x00, 0x0b,
        0x0b,
    };
    static u8 nothing[] = {0, 0x0b};
    static u8 reenter[] = {0, 0x20, 0, 0x10, HM_REENTER, 0x0b};
    static u8 grow[]    = {0, 0x20, 0, 0x10, HM_GROW, 0x0b};
    static u8 mix[]     = {                 // hostmix's sums
        0, 0x20, 1, 0xbd, 0x20, 0, 0x7c, 0xbf, 0x20, 2, 0xbc, 0x20, 3, 0x73,
        0x20, 0, 0x20, 3, 0xad, 0x7c, 0x0b,
    };
    static u8 refs[]    = {0, 0x20, 1, 0x20, 0, 0x0b};
    static u8 throws[]  = {                 // if (x & 1) throw tag x
        0, 0x20, 0, 0x41, 1, 0x71, 0x04, 0x40, 0x20, 0, 0x08, 0, 0x0b, 0x0b,
    };
    static u8 rethrow[] = {                 // null: as trap; throw_ref
        0, 0x20, 0, 0xd1, 0x04, 0x40, 0x10, HM_TRAP, 0x00, 0x0b, 0x20, 0,
        0x0a, 0x0b,
    };
    static u8 newexn[]  = {                 // throw, and return the exnref
        1, 1, 0x69, 0x02, 7, 0x1f, 0x40, 1, 1, 0, 0, 0x20, 0, 0x08, 0,
        0x0b, 0x00, 0x0b, 0x21, 1, 0x1a, 0x20, 1, 0x0b,
    };
    static u8 thrown[]  = {                 // catch what js.raise throws
        0, 0x02, T_EXNREF, 0x1f, 0x40, 1, 3, 0, 0x10, HM_RAISE, 0x0b, 0x00,
        0x0b, 0x41, DEPTH, 0x10, HM_SEEEXN, 0x0b,
    };
    static struct {
        char const *name;
        u8          type;
        u8         *code;
        i32         len;
    } funcs[] = {
        {"trap",    0, trap,    countof(trap)},
        {"yield",   1, nothing, countof(nothing)},
        {"reenter", 2, reenter, countof(reenter)},
        {"grow",    2, grow,    countof(grow)},
        {"charge",  0, nothing, countof(nothing)},
        {"mix",     3, mix,     countof(mix)},
        {"refs",    4, refs,    countof(refs)},
        {"throw",   0, throws,  countof(throws)},
        {"rethrow", 5, rethrow, countof(rethrow)},
        {"newexn",  6, newexn,  countof(newexn)},
        {"thrown",  1, thrown,  countof(thrown)},
    };
    static_assert(countof(funcs) == (i32)NHOSTS + NXHOSTS + 1);

    // One tag and one memory per name, as setup resolves them
    i32 tags[MAXTAGS] = {};
    i32 mems[MAXMEMS] = {};
    i32 ntags = 0;
    i32 nmems = 0;
    for (i32 i = 0; i < m->ntagimp; i++) {
        b32 again = !m->tags[i].import;
        for (i32 k = 0; k < ntags; k++) {
            again |= m->tags[tags[k]].import == m->tags[i].import;
        }
        if (!again) tags[ntags++] = i;
    }
    for (i32 i = 0; i < m->nmemimp; i++) {
        b32 again = 0;
        for (i32 k = 0; k < nmems; k++) {
            again |= m->mems[mems[k]].name == m->mems[i].name;
        }
        if (!again) mems[nmems++] = i;
    }

    Buf out = {dst, 0, MAXOUT};
    Buf sec = newbuf(&scratch, 1<<16);
    putmagic(&out);
    putuleb(&sec, (u64)(countof(types) + 2*ntags));
    for (i32 i = 0; i < countof(types); i++) {
        puttype(&sec, types[i].p, types[i].np, types[i].r, types[i].nr);
    }
    for (i32 i = 0; i < 2*ntags; i++) {     // blocks', then the tags' own
        Type *t = tagtype(m, tags[i%ntags]);
        i32   n = i<ntags ? 0 : t->np;
        puttype(&sec, t->p, n, t->p, t->np-n);
    }
    putsection(&out, 1, &sec);

    static struct {
        char const *name;
        u8          type;
    } js[HM_OWN] = {
        {"num", 8}, {"func", 9}, {"ref", 10}, {"mark", 0},
        {"trap", 1}, {"reenter", 2}, {"grow", 2}, {"raise", 1},
    };
    putuleb(&sec, (u64)countof(js));
    for (i32 i = 0; i < countof(js); i++) {
        putimport(&sec, "js", js[i].name, -1, 0);
        putuleb(&sec, js[i].type);
    }
    putsection(&out, 2, &sec);

    putuleb(&sec, (u64)(HM_HOSTS - HM_OWN + countof(funcs)));
    putuleb(&sec, 11);                      // D_SEEV128, D_SEEREF, D_SEEEXN
    putuleb(&sec, 10);
    putuleb(&sec, 12);
    for (i32 i = 0; i < countof(funcs); i++) {
        putuleb(&sec, funcs[i].type);
    }
    putsection(&out, 3, &sec);

    if (nmems) {
        putuleb(&sec, (u64)nmems);
        for (i32 i = 0; i < nmems; i++) {
            putmemtype(&sec, m->mems + mems[i]);
        }
        putsection(&out, 5, &sec);
    }

    putuleb(&sec, (u64)(1 + ntags));
    putbyte(&sec, 0);
    putuleb(&sec, 0);
    for (i32 i = 0; i < ntags; i++) {
        putbyte(&sec, 0);
        putuleb(&sec, (u64)(countof(types) + ntags + i));
    }
    putsection(&out, 13, &sec);

    putuleb(&sec, (u64)(countof(funcs) + nmems + 1 + ntags));
    for (i32 i = 0; i < countof(funcs); i++) {
        putexport(&sec, funcs[i].name, -1, 0, HM_HOSTS + i);
    }
    for (i32 i = 0; i < nmems; i++) {
        putexport(&sec, "mem", m->mems[mems[i]].name, 2, i);
    }
    putexport(&sec, "tag", -1, 4, 0);
    for (i32 i = 0; i < ntags; i++) {
        putexport(&sec, "tag", m->tags[tags[i]].import-1, 4, 1+i);
    }
    putsection(&out, 7, &sec);

    Buf body = newbuf(&scratch, 1<<12);
    putuleb(&sec, (u64)(HM_HOSTS - HM_OWN + countof(funcs)));
    putseev128(&body);
    putcode(&sec, &body);
    putseeref(&body, -1);
    putcode(&sec, &body);
    putseeexn(&body, HM_OWN, m, tags, 1 + ntags, countof(types)-1);
    putcode(&sec, &body);
    for (i32 i = 0; i < countof(funcs); i++) {
        putuleb(&sec, (u64)funcs[i].len);
        putbytes(&sec, funcs[i].code, funcs[i].len);
    }
    putsection(&out, 10, &sec);
    putmodulename(&out, "host");
    return out.len;
}

// An argument, as argval's
static void putarg(Buf *b, Arg *a)
{
    switch (a->kind) {
    case A_NULL:
        putop(b, 0xd0);
        putheaptype(b, a->type);
        return;
    case A_FUNC:
        putopi(b, 0xd2, D_SMITH + (i64)a->lo);
        return;
    case A_HOST:
        putconst(b, 0x41, (i64)a->lo);
        putopi(b, 0x10, D_HOST);
        if (a->type != T_EXTERNREF) {
            putop(b, 0xfb1a);       // any.convert_extern
        }
        return;
    case A_I31:
        putconst(b, 0x41, (i32)a->lo);
        putop(b, 0xfb1c);           // ref.i31
        if (a->type == T_EXTERNREF) {
            putop(b, 0xfb1b);
        }
        return;
    case A_EXN:
        putconst(b, 0x41, (i64)a->lo);
        putopi(b, 0x10, D_NEWEXN);
        return;
    }
    switch (a->type) {
    case T_I32: putconst(b, 0x41, (i64)a->lo);  return;
    case T_I64: putconst(b, 0x42, (i64)a->lo);  return;
    case T_F32: putconst(b, 0x43, (i64)a->lo);  return;
    case T_F64: putconst(b, 0x44, (i64)a->lo);  return;
    }
    u8 bytes[16];
    putlane(bytes+0, 8, a->lo);
    putlane(bytes+8, 8, a->hi);
    putopi(b, 0xfd, 12);
    putbytes(b, bytes, 16);
}

// What reenter calls in V8, its own work (see it): param 0 its argument,
// then locals k, the sum, a word and a v128
static void putreenter(Buf *b, Module *m)
{
    i32 own = D_SMITH + m->nfuncs;
    putuleb(b, 3);
    putuleb(b, 1);  putbyte(b, T_I32);
    putuleb(b, 2);  putbyte(b, T_I64);
    putuleb(b, 1);  putbyte(b, T_V128);
    putopi(b, 0x20, 0);
    putconst(b, 0x41, m->nfuncs);
    putop(b, 0x70);                         // i32.rem_u
    putopi(b, 0x21, 1);
    putconst(b, 0x42, 0x100);
    putopi(b, 0x21, 2);
    for (i32 k = 0; k < m->nfuncs; k++) {
        Type *t = m->types + m->funcs[k].type;
        putopi(b, 0x20, 1);
        putconst(b, 0x41, k);
        putop(b, 0x46);
        putopi(b, 0x04, 0x40);
        for (i32 i = 0; i < t->np; i++) {
            u8  p = t->p[i];
            i32 cand[MAXFUNCS];
            if (p==T_I32 || p==T_F32) {
                putopi(b, 0x20, 0);
                putconst(b, 0x41, i);
                putop(b, 0x6a);
                if (p == T_F32) putop(b, 0xbe);
            } else if (p==T_I64 || p==T_F64) {
                putopi(b, 0x20, 0);
                putop(b, 0xad);
                putconst(b, 0x42, (i64)REENTERMUL);
                putop(b, 0x7e);
                if (p == T_F64) putop(b, 0xbf);
            } else if (istyped(p) && nonnull(p)) {
                affirm(refcands(m, p, cand));
                putopi(b, 0xd2, D_SMITH + cand[0]);
            } else {
                Arg zero = {p==T_V128 ? A_BITS : A_NULL, p, 0, 0};
                putarg(b, &zero);
            }
        }
        putopi(b, 0x10, D_SMITH + k);
        for (i32 i = t->nr-1; i >= 0; i--) {
            i32 words = 1;                  // reenterword's
            switch (t->r[i]) {
            case T_I64:                             break;
            case T_F64: putop(b, 0xbd);             break;
            case T_F32: putop(b, 0xbc); putop(b, 0xad); break;
            case T_I32: putop(b, 0xad);             break;
            case T_V128:
                putopi(b, 0x22, 4);
                putopi(b, 0xfd, 29);
                putbyte(b, 1);
                words = 2;
                break;
            default:
                putop(b, 0xd1);
                putop(b, 0x45);
                putop(b, 0xad);
            }
            for (; words > 0; words--) {
                putopi(b, 0x21, 3);
                putopi(b, 0x20, 2);
                putopi(b, 0x20, 3);
                putopi(b, 0x10, own + D_MIX);
                putopi(b, 0x21, 2);
                if (words == 2) {
                    putopi(b, 0x20, 4);
                    putopi(b, 0xfd, 29);
                    putbyte(b, 0);
                }
            }
        }
        putopi(b, 0x20, 2);
        putop(b, 0xa7);
        putop(b, 0x0f);
        putop(b, 0x0b);
    }
    putop(b, 0x00);
    putop(b, 0x0b);
}

// The globals and tables, as saystate
static void putstate(Buf *b, i32 own, Module *m, i32 nglobals)
{
    putuleb(b, 2);
    putuleb(b, 1);  putbyte(b, T_I32);
    putuleb(b, 1);  putbyte(b, T_I64);
    for (i32 i = 0; i < nglobals; i++) {
        putopi(b, 0x23, i);
        putsee(b, own, i<m->nglobals ? m->globals[i].type : (u8)T_I64, DEPTH);
    }
    for (i32 i = 0; i < m->ntables; i++) {
        b32 w = m->tables[i].addr64;
        putopi(b, 0xfc10, i);
        if (!w) putop(b, 0xad);
        putnum(b, NUM_SIZE);
        putconst(b, w ? 0x42 : 0x41, 0);
        putopi(b, 0x21, w);
        putopi(b, 0x02, 0x40);
        putopi(b, 0x03, 0x40);
        putopi(b, 0x20, w);
        putopi(b, 0xfc10, i);
        putop(b, w ? 0x5a : 0x4f);          // ge_u
        putopi(b, 0x0d, 1);
        putopi(b, 0x20, w);
        putopi(b, 0x25, i);
        putsee(b, own, m->tables[i].type, DEPTH);
        putopi(b, 0x20, w);
        putconst(b, w ? 0x42 : 0x41, 1);
        putop(b, w ? 0x7c : 0x6a);
        putopi(b, 0x21, w);
        putopi(b, 0x0c, 0);
        putop(b, 0x0b);
        putop(b, 0x0b);
    }
    putop(b, 0x0b);
}

// The driver of a module, its bytes in wasm: "c0".. make the plan's
// calls, "state" tells the globals and tables, and "reenter" and "grow"
// serve the module's host.
static iz drivermodule(u8 *dst, Module *m, Plan *plan, u8 *wasm, b32 twin,
                       Arena scratch)
{
    Buf out  = {dst, 0, MAXOUT};
    Buf sec  = newbuf(&scratch, 1<<18);
    Buf body = newbuf(&scratch, 1<<16);
    i32 own  = D_SMITH + m->nfuncs;
    b32 mem  = m->hasmem;
    b32 m64  = mem && (m->features & SMITH_M7) && m->mems[0].addr64;
    i32 nglobals = m->nglobals + twin + (twin && m->ntags);
    putmagic(&out);

    // smith's types first, as they are, so that they keep their indexes
    // and are the same types; its type section comes first
    affirm(wasm[8] == 1);
    u8 *p = wasm + 9;
    i32 n[2] = {};                          // the section's bytes, groups
    u8 *end = 0;
    for (i32 k = 0; k < 2; k++) {
        for (i32 shift = 0;; shift += 7) {
            n[k] |= (*p & 0x7f) << shift;
            if (!(*p++ & 0x80)) break;
        }
        end = k ? end : p + n[0];
    }
    i32 ntypes = m->ntypes + m->ngc;
    static struct {
        u8  p[2];
        i32 np;
        u8  r[1];
        i32 nr;
    } extra[DT_TAGS] = {
        {{}, 0, {}, 0},                     // DT_VOID
        {{T_I64, T_I32}, 2, {}, 0},         // DT_NUM
        {{T_FUNCREF}, 1, {}, 0},            // DT_FUNC
        {{T_EXTERNREF, T_I32}, 2, {}, 0},   // DT_REF
        {{T_I32}, 1, {}, 0},                // DT_MARK, the harness's tag
        {{T_I32}, 1, {T_EXTERNREF}, 1},     // DT_HOST
        {{T_I32}, 1, {T_EXNREF}, 1},        // DT_NEWEXN
        {{T_V128}, 1, {}, 0},               // DT_V128
        {{T_EXNREF, T_I32}, 2, {}, 0},      // DT_EXN
        {{T_I64, T_I64}, 2, {T_I64}, 1},    // DT_MIX
        {{T_I32}, 1, {T_I32}, 1},           // DT_I32
    };
    putuleb(&sec, (u64)(n[1] + DT_TAGS + 1 + m->ntags));
    putbytes(&sec, p, end - p);
    for (i32 i = 0; i < DT_TAGS; i++) {
        puttype(&sec, extra[i].p, extra[i].np, extra[i].r, extra[i].nr);
    }
    static u8 hosttagtype[] = {T_I32};
    puttype(&sec, 0, 0, hosttagtype, 1);
    for (i32 i = 0; i < m->ntags; i++) {
        puttype(&sec, 0, 0, tagtype(m, i)->p, tagtype(m, i)->np);
    }
    putsection(&out, 1, &sec);

    putuleb(&sec, (u64)(D_SMITH + m->nfuncs + nglobals + m->ntables + mem +
                        1 + m->ntags));
    static char const *js[] = {"num", "func", "ref", "mark", "host"};
    for (i32 i = 0; i < countof(js); i++) {
        putimport(&sec, "js", js[i], -1, 0);
        putuleb(&sec, (u64)(ntypes + DT_NUM + i));
    }
    putimport(&sec, "host", "newexn", -1, 0);
    putuleb(&sec, (u64)(ntypes + DT_NEWEXN));
    for (i32 i = 0; i < m->nfuncs; i++) {
        putimport(&sec, "smith", "f", i, 0);
        putuleb(&sec, (u64)m->funcs[i].type);
    }
    for (i32 i = 0; i < nglobals; i++) {
        if (i < m->nglobals) {
            b32 special = i == m->special;
            putimport(&sec, "smith", special ? "budget" : "g",
                      special ? -1 : i, 3);
            putvaltype(&sec, m->globals[i].type);
            putbyte(&sec, m->globals[i].mut ? 1 : 0);
        } else {
            putimport(&sec, "smith", i==m->nglobals ? "count" : "throws",
                      -1, 3);
            putbyte(&sec, T_I64);
            putbyte(&sec, 1);
        }
    }
    for (i32 i = 0; i < m->ntables; i++) {
        Table *t = m->tables + i;
        putimport(&sec, "smith", "t", i, 1);
        putvaltype(&sec, t->type);
        putlimits(&sec, 1 | t->addr64<<2, t->min, t->max);
    }
    if (mem) {
        putimport(&sec, "smith", "mem", -1, 2);
        if (m->features & SMITH_M7) {
            putmemtype(&sec, m->mems);
        } else {
            putlimits(&sec, 1, m->memmin, m->memmax);
        }
    }
    putimport(&sec, "host", "tag", -1, 4);
    putbyte(&sec, 0);
    putuleb(&sec, (u64)(ntypes + DT_MARK));
    for (i32 i = 0; i < m->ntags; i++) {
        putimport(&sec, "smith", "tag", i, 4);
        putbyte(&sec, 0);
        putuleb(&sec, (u64)m->tags[i].type);
    }
    putsection(&out, 2, &sec);

    static i32 owntypes[D_OWN] = {
        DT_V128, DT_REF, DT_EXN, DT_MIX, DT_I32, DT_I32, DT_VOID,
    };
    putuleb(&sec, (u64)(D_OWN + plan->n));
    for (i32 i = 0; i < D_OWN+plan->n; i++) {
        putuleb(&sec, (u64)(ntypes + (i<D_OWN ? owntypes[i] : (i32)DT_VOID)));
    }
    putsection(&out, 3, &sec);

    putuleb(&sec, (u64)(3 + plan->n));
    putexport(&sec, "reenter", -1, 0, own + D_REENTER);
    putexport(&sec, "grow", -1, 0, own + D_GROW);
    putexport(&sec, "state", -1, 0, own + D_STATE);
    for (i32 i = 0; i < plan->n; i++) {
        putexport(&sec, "c", i, 0, own + D_OWN + i);
    }
    putsection(&out, 7, &sec);

    putuleb(&sec, 1);                       // (elem declare func ...)
    putbyte(&sec, 3);
    putbyte(&sec, 0);
    putuleb(&sec, (u64)m->nfuncs);
    for (i32 i = 0; i < m->nfuncs; i++) {
        putuleb(&sec, (u64)(D_SMITH + i));
    }
    putsection(&out, 9, &sec);

    putuleb(&sec, (u64)(D_OWN + plan->n));
    putseev128(&body);                      // D_SEEV128
    putcode(&sec, &body);
    putseeref(&body, m->fold ? D_SMITH + m->fold-1 : -1);   // D_SEEREF
    putcode(&sec, &body);
    i32 tags[MAXTAGS] = {};                 // D_SEEEXN
    for (i32 i = 0; i < m->ntags; i++) {
        tags[i] = i;
    }
    putseeexn(&body, own, m, tags, 1 + m->ntags, ntypes + DT_TAGS);
    putcode(&sec, &body);

    static u8 mix[] = {0, 0x20, 0, 0x20, 1, 0x85, 0x42};     // D_MIX: mix64
    static u8 fold[] = {
        0x7e, 0x22, 0, 0x20, 0, 0x42, 31, 0x88, 0x85, 0x0b,
    };
    putbytes(&body, mix, countof(mix));
    putsleb(&body, 1111111111111111111);
    putbytes(&body, fold, countof(fold));
    putcode(&sec, &body);

    putreenter(&body, m);                   // D_REENTER
    putcode(&sec, &body);

    putuleb(&body, 0);                      // D_GROW: hostgrow
    if (mem) {
        putopi(&body, 0x20, 0);
        putconst(&body, 0x41, 3);
        putop(&body, 0x71);
        if (m64) putop(&body, 0xad);
        putopi(&body, 0x40, 0);
        if (m64) putop(&body, 0xa7);
    } else {
        putconst(&body, 0x41, -1);
    }
    putop(&body, 0x0b);
    putcode(&sec, &body);

    putstate(&body, own, m, nglobals);      // D_STATE
    putcode(&sec, &body);

    for (i32 i = 0; i < plan->n; i++) {     // D_OWN and up: "c0"..
        Planned *c = plan->calls + i;
        Type    *t = m->types + m->funcs[c->func].type;
        putuleb(&body, 0);
        putopi(&body, 0x02, T_EXNREF);
        putopi(&body, 0x1f, 0x40);
        putuleb(&body, 1);
        putopi(&body, CL_CATCHALLREF, 0);
        putconst(&body, 0x41, BUDGET);
        putopi(&body, 0x24, m->special);
        for (i32 k = 0; k < t->np; k++) {
            putarg(&body, c->args+k);
        }
        putopi(&body, 0x10, D_SMITH + c->func);
        putmark(&body, SAY_OK);
        for (i32 k = t->nr-1; k >= 0; k--) {
            putsee(&body, own, t->r[k], DEPTH);
        }
        putop(&body, 0x0f);
        putop(&body, 0x0b);
        putop(&body, 0x00);
        putop(&body, 0x0b);
        putmark(&body, SAY_THROW);
        putconst(&body, 0x41, DEPTH);
        putopi(&body, 0x10, own + D_SEEEXN);
        putop(&body, 0x0b);
        putcode(&sec, &body);
    }
    putsection(&out, 10, &sec);
    putmodulename(&out, "driver");
    return out.len;
}


// Records

static void writebase64(u8 *p, iz len)
{
    static char const digits[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    for (iz i = 0; i < len; i += 3) {
        u32  v = (u32)p[i]<<16 | (u32)(i+1<len ? p[i+1] : 0)<<8 |
                 (u32)(i+2<len ? p[i+2] : 0);
        char s[4];
        for (i32 k = 0; k < 4; k++) {
            s[k] = i+k-1<len ? digits[v>>(18-6*k) & 63] : '=';
        }
        fwrite(s, 1, 4, stdout);
    }
}

static void writemodule(char const *name, u8 *p, iz len)
{
    printf(",\"%s\":\"", name);
    writebase64(p, len);
    printf("\"");
}

// The record of seed n
static void record(u64 n, u32 features)
{
    static char name[64];           // for smith.cpp's check
    snprintf(name, sizeof(name), "v8diff: seed %llu", n);
    fuzzname = name;

    Arena   a = inputarena();
    Stream  s = {};
    s.rng     = mix64(0x100, n);
    iz      len = 512 + below(&s, 1<<14);
    u8     *in  = alloc<u8>(&a, len);
    for (iz i = 0; i < len; i++) {
        in[i] = (u8)drawbits(&s, 1);
    }
    in[0] = (u8)((in[0] & 0x7f) | (below(&s, 3) ? 0x80 : 0));   // GC more
    Src     src = {in, len, 0};
    Module *m   = alloc<Module>(&a);
    m->cfg.features = features;
    genmodule(m, &src, &a);
    adapt(m, &s, &a);
    b32  twin = below(&s, 2);
    u8  *wasm = alloc<u8>(&a, MAXOUT);
    iz   size = encode(wasm, m, twin, a);
    Plan plan = makeplan(m, &s);

    Mode modes[2] = {{"gc", 1, 0, 0}, {"nogc", 0, 0, 0}};
    if (m->ngc) {
        modes[1] = Mode{"stress", 1, below(&s, 4), 0};
        modes[1].young = modes[1].stress ? 0 : 4096;
    }
    static Text texts[countof(modes)];
    i32 nruns = 0;                  // one, if that shows a fault already
    for (b32 going = 1; going && nruns<countof(modes); nruns++) {
        Text *t = texts + nruns;
        if (!t->data) {
            t->data = (char *)malloc((uz)TEXTBYTES);
            check(!!t->data, "out of memory");
        }
        t->len = 0;
        going  = runmode(t, m, &plan, wasm, size, modes+nruns, nruns, s);
    }

    printf("{\"seed\":%llu", n);
    writemodule("wasm", wasm, size);
    u8 *dst = alloc<u8>(&a, MAXOUT);
    writemodule("host", dst, hostmodule(dst, m, a));
    writemodule("driver", dst, drivermodule(dst, m, &plan, wasm, twin, a));
    printf(",\"plan\":[");
    for (i32 i = 0; i < plan.n; i++) {
        printf("%s%d", i ? "," : "", plan.calls[i].func);
    }
    b32 same = nruns==countof(modes) && texts[0].len==texts[1].len &&
               !memcmp(texts[0].data, texts[1].data, (uz)texts[0].len);
    printf("],\"runs\":[{\"mode\":\"%s%s%s\",%.*s}", modes[0].name,
           same ? ", " : "", same ? modes[1].name : "", (i32)texts[0].len,
           texts[0].data);
    if (nruns==countof(modes) && !same) {
        printf(",{\"mode\":\"%s\",%.*s}", modes[1].name, (i32)texts[1].len,
               texts[1].data);
    }
    printf("]}\n");
}

int main(int argc, char **argv)
{
    u32 features = FEATURES;
    i32 i        = 1;
    if (argc>1 && !strcmp(argv[1], "-r")) {
        features |= SMITH_M8;
        i++;
    }
    if (argc != i+2) {
        fprintf(stderr, "usage: v8diff [-r] FIRST COUNT\n");
        return 2;
    }
    u64 first = strtoull(argv[i], 0, 0);
    u64 count = strtoull(argv[i+1], 0, 0);
    hostfuncs[H_REENTER] = reenter;
    hostfuncs[H_GROW]    = grow;

    // The peer (smith_tail.cpp) is one module for all
    Arena   a  = inputarena();
    Module *pm = alloc<Module>(&a);
    genpeer(pm, &a);
    u8 *peer = alloc<u8>(&a, MAXOUT);
    iz  len  = encode(peer, pm, 0, a);
    printf("{\"peer\":\"");
    writebase64(peer, len);
    printf("\"}\n");
    for (u64 n = first; n < first+count; n++) {
        record(n, features);
    }
    return fflush(stdout) || ferror(stdout);
}
