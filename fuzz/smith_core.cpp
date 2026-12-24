// smith_core.cpp: smith's function bodies, the 2.0 core
//
// Included by smith.cpp, before smith_simd.cpp, which supplies the SIMD
// expressions and statements this file calls where a module allows
// SIMD (Module.simd). genfunc fills a Func with an instruction list
// that validates by construction: every instruction is emitted against
// a type stack and a control stack that mirror the validator's (§5.4),
// and the list carries marks for the twin's regions (smith.cpp).
// - Expressions (genexpr) push one value of a requested type: a leaf
//   (constant, local, global) or an operator whose operands are
//   expressions, down to a depth.
// - Statements (genstmt) do the rest: drops, sets, stores, bulk and
//   table operations, nested blocks of any block type, branches, calls.
//   Values they leave are consumed later or dropped when a block ends,
//   whose results are then completed with expressions (fixup).
// - After an unconditional transfer the block ends at once, so smith
//   never emits code the validator types as unreachable.
// - A loop's back edges are br_ifs whose condition is cut to zero once
//   the loop's counter local, set before the loop, has counted down.
//   br_table never targets a loop.
// - Memory addresses, table indexes and lengths are masked into small
//   ranges, most of the time, so that most accesses stay in bounds.
// Marks: entry, after if, br_if and else are always region starts; a
// loop's start and a block's end are when the frame's label was
// targeted, which is known when the frame closes.
//
// This is free and unencumbered software released into the public domain.

enum { K_FUNC, K_BLOCK, K_LOOP, K_IF };

struct Gen;

// SIMD, from smith_simd.cpp
static void genvconst(Gen *, b32 zero);     // v128.const
static void gensimd(Gen *, u8 t, i32 d);    // a SIMD operation yielding t
static void genvload(Gen *, i32 d);         // a v128 load
static void genvusetop(Gen *, i32 d);       // combine the v128 on top
static void genvstore(Gen *, i32 d);        // a v128 store

// Tail calls, from smith_tail.cpp
static void genretcall(Gen *, i32 d);       // return_call
static void genretcalli(Gen *, i32 d);      // return_call_indirect
static b32  tailprologue(Gen *, Type *);    // the prologue's call a tail call
static b32  altprologue(Gen *, i32 index);  // the prologue's call, another way

// Memories and table64, from smith_mem.cpp (M7)
struct MemOp;
struct SimdRange;
struct Vmemarg;
static void    genmaccess(Gen *, MemOp *, b32 store, i32 d);  // load, store
static void    genmsize(Gen *, u8 t);             // memory.size yielding t
static void    genmgrow(Gen *, u8 t, i32 d);      // memory.grow yielding t
static void    genmfill(Gen *, i32 d);            // memory.fill
static void    genmcopy(Gen *, i32 d);            // memory.copy
static void    genminit(Gen *, i32 d);            // memory.init
static Vmemarg genvaddrm(Gen *, SimdRange *, i32 d);  // a SIMD access's
static u8      tableat(Module *, i32 ti);         // T_I32, or T_I64
static i32     picktableat(Gen *, u8 at);         // a table of that type
static u8      tindex(Gen *, i32 ti, i32 d);      // an index into ti
static void    tlen(Gen *, u8 t, i32 d);          // a table op's length
static void    gentgrow64(Gen *, i32 ti, i32 d);  // table64's grow delta
static void    putmemarg(Buf *, Ins *);

// Typed function references, from smith_refs.cpp (M9)
static b32  nonnull(u8);                    // (ref func) or (ref $t)
static void genrefconst(Gen *, u8 t);       // ref.func or ref.null of t
static void genrefzero(Gen *, u8 t);        //   the same without input
static void initlocals(Gen *);              // set the non-null locals
static void genasnn(Gen *, u8 t, i32 d);    // ref.as_non_null
static void gencallref(Gen *, u8 t, i32 d); // call_ref yielding t
static void gencallrefs(Gen *, i32 d);      // call_ref, a statement
static void genbronnull(Gen *, b32 non, i32 d);    // br_on_(non_)null
static void genretcallref(Gen *, i32 d);    // return_call_ref
static void refprologue(Gen *, i32 index);  // the prologue's call_ref

// Exceptions, from smith_exn.cpp (M10)
static void genexn(Gen *, i32 d);           // a statement on exceptions
static void genexnexpr(Gen *, u8 t, i32 d); // t from a caught exception
static void exnprologue(Gen *, i32 index);  // the prologue's throw

// GC, from smith_gc.cpp (M11)
static b32  gcexprok(Module *, u8 t);       // whether gengcexpr may make t
static void gengcexpr(Gen *, u8 t, i32 d);  // t from GC operations
static void gengc(Gen *, i32 d);            // a statement on GC objects

// Function types that name GC types, from smith_rec.cpp (RECFUNCS)
static void genrecnew(Gen *, u8 t);         // a default object of (ref $g)
static void genrecarg(Gen *, u8 t, i32 d);  // an object to pass as t
static void genrecexn(Gen *, i32 d);        // an exnref for a field
static void genrecparams(Gen *);            // read the params, at entry
static void genrec(Gen *, i32 d);           // a statement on such types

// Code that emits little, and subtypes, from smith_shape.cpp (SHAPES)
static b32  gensub(Gen *, u8 t);            // a subtype's local, or not
static b32  genteesub(Gen *, u8 t, i32 d);  // local.tee to one, or not
static void genretype(Gen *, u8 t, i32 d);  // one that a br_if makes a t
static void genshape(Gen *, i32 d);         // a statement
static void genshapeentry(Gen *);           // garbage, at entry
static i32  burntype(Module *);             //   and its type
static Type recblock(Module *, Src *);      // a declared block type, maybe

// i32s with something above them, from smith_wrap.cpp (WRAPS)
static b32  genwrapped(Gen *, u8 t, i32 d); // t by way of a wrap, or not
static void genwrapval(Gen *, u8 t, i32 d); //   the same, or genexpr's
static void gendirty(Gen *);                // junk above an i32, or not
static b32  genseetop(Gen *);               // look at a whole slot, or not
static b32  genseeresults(Gen *, Type *);   //   at the results of a call
static void genwrapstmt(Gen *, i32 d);      // a statement
static void genwrapentry(Gen *);            // params and locals, at entry

struct Frame {
    Type bt;                        // a function's params are locals
    i32  kind;
    i32  height;                    // operand stack height below params
    i32  mark;                      // block, if: after end; loop: start
    i32  counter;                   // a loop's counter local, or -1
    b32  dead;                      // after an unconditional transfer
    b32  targeted;                  // some branch targets the label
    b32  haselse;
};

struct Gen {
    Module *m;
    Src    *s;
    Func   *f;
    Type   *ft;
    i32     nuser;                  // params and locals before counters
    u8      stack[MAXSTACK];
    i32     sp;
    Frame   ctl[MAXDEPTH];
    i32     nctl;
    i32     left;                   // instruction budget
    i32     loops;                  // counted loops open
    u32     unset;                  // non-null locals not yet set
};

struct OpRange {
    i32 first;
    i32 last;
    u8  a;                          // operand types, b 0 when unary
    u8  b;
    u8  r;
};

static OpRange opranges[] = {
    {0x45,   0x45,   T_I32, 0,     T_I32},  // i32.eqz
    {0x46,   0x4f,   T_I32, T_I32, T_I32},  // i32 comparisons
    {0x50,   0x50,   T_I64, 0,     T_I32},  // i64.eqz
    {0x51,   0x5a,   T_I64, T_I64, T_I32},
    {0x5b,   0x60,   T_F32, T_F32, T_I32},
    {0x61,   0x66,   T_F64, T_F64, T_I32},
    {0x67,   0x69,   T_I32, 0,     T_I32},  // clz, ctz, popcnt
    {0x6a,   0x78,   T_I32, T_I32, T_I32},
    {0x79,   0x7b,   T_I64, 0,     T_I64},
    {0x7c,   0x8a,   T_I64, T_I64, T_I64},
    {0x8b,   0x91,   T_F32, 0,     T_F32},
    {0x92,   0x98,   T_F32, T_F32, T_F32},
    {0x99,   0x9f,   T_F64, 0,     T_F64},
    {0xa0,   0xa6,   T_F64, T_F64, T_F64},
    {0xa7,   0xa7,   T_I64, 0,     T_I32},  // conversions
    {0xa8,   0xa9,   T_F32, 0,     T_I32},
    {0xaa,   0xab,   T_F64, 0,     T_I32},
    {0xac,   0xad,   T_I32, 0,     T_I64},
    {0xae,   0xaf,   T_F32, 0,     T_I64},
    {0xb0,   0xb1,   T_F64, 0,     T_I64},
    {0xb2,   0xb3,   T_I32, 0,     T_F32},
    {0xb4,   0xb5,   T_I64, 0,     T_F32},
    {0xb6,   0xb6,   T_F64, 0,     T_F32},
    {0xb7,   0xb8,   T_I32, 0,     T_F64},
    {0xb9,   0xba,   T_I64, 0,     T_F64},
    {0xbb,   0xbb,   T_F32, 0,     T_F64},
    {0xbc,   0xbc,   T_F32, 0,     T_I32},  // reinterpretations
    {0xbd,   0xbd,   T_F64, 0,     T_I64},
    {0xbe,   0xbe,   T_I32, 0,     T_F32},
    {0xbf,   0xbf,   T_I64, 0,     T_F64},
    {0xc0,   0xc1,   T_I32, 0,     T_I32},  // sign extension
    {0xc2,   0xc4,   T_I64, 0,     T_I64},
    {0xfc00, 0xfc01, T_F32, 0,     T_I32},  // saturating truncation
    {0xfc02, 0xfc03, T_F64, 0,     T_I32},
    {0xfc04, 0xfc05, T_F32, 0,     T_I64},
    {0xfc06, 0xfc07, T_F64, 0,     T_I64},
};

struct MemOp {
    i32 op;
    u8  t;
    u8  align;                      // natural alignment, log2
};

static MemOp loads[] = {
    {0x28, T_I32, 2}, {0x29, T_I64, 3}, {0x2a, T_F32, 2}, {0x2b, T_F64, 3},
    {0x2c, T_I32, 0}, {0x2d, T_I32, 0}, {0x2e, T_I32, 1}, {0x2f, T_I32, 1},
    {0x30, T_I64, 0}, {0x31, T_I64, 0}, {0x32, T_I64, 1}, {0x33, T_I64, 1},
    {0x34, T_I64, 2}, {0x35, T_I64, 2},
};

static MemOp stores[] = {
    {0x36, T_I32, 2}, {0x37, T_I64, 3}, {0x38, T_F32, 2}, {0x39, T_F64, 3},
    {0x3a, T_I32, 0}, {0x3b, T_I32, 1}, {0x3c, T_I64, 0}, {0x3d, T_I64, 1},
    {0x3e, T_I64, 2},
};

static u32 i32pool[] = {
    0, 1, 0xffffffff, 2, 7, 8, 31, 32, 0x7fffffff, 0x80000000, 0xff, 0x100,
    0xffff, 0x10000, 0xfffffff0,
};

static u64 i64pool[] = {
    0, 1, 0xffffffffffffffff, 2, 63, 64, 0x7fffffffffffffff,
    0x8000000000000000, 0xffffffff, 0x100000000, 0x80000000, 0xffff,
};

static u32 f32pool[] = {
    0, 0x80000000, 0x3f800000, 0xbf800000, 0x7f800000, 0xff800000,
    0x7fc00000, 0xffc00000, 0x7fa00001, 0xffc00123, 0x00000001, 0x7f7fffff,
    0x3f000000, 0x4f000000, 0xcf000000, 0x5f000000, 0x3fc00000, 0x40200000,
};

static u64 f64pool[] = {
    0, 0x8000000000000000, 0x3ff0000000000000, 0xbff0000000000000,
    0x7ff0000000000000, 0xfff0000000000000, 0x7ff8000000000000,
    0xfff8000000000000, 0x7ff4000000000001, 0x7ff8000000000123,
    0x0000000000000001, 0x7fefffffffffffff, 0x3fe0000000000000,
    0x41e0000000000000, 0xc1e0000000000000, 0x43e0000000000000,
    0x41f0000000000000, 0x3ff8000000000000, 0x4004000000000000,
};


// Emission and the stacks

// A drop's a is its operand's type, for v8diff.cpp; no module shows it
static Ins *emit(Gen *g, i32 op, i32 a = 0, i32 b = 0, i64 k = 0)
{
    Func *f = g->f;
    affirm(f->len < MAXINS);
    Ins *r = f->code + f->len++;
    r->op  = op;
    r->a   = op==0x1a && g->sp ? g->stack[g->sp-1] : a;
    r->b   = b;
    r->mem = 0;
    r->k   = k;
    g->left -= op >= 0;
    return r;
}

static i32 newmark(Gen *g, b32 active)
{
    Func *f = g->f;
    affirm(f->nmarks < MAXINS);
    f->active[f->nmarks] = (u8)active;
    return f->nmarks++;
}

static void putmark(Gen *g, i32 id)
{
    emit(g, OP_MARK, id);
}

static Frame *top(Gen *g)
{
    return g->ctl + g->nctl - 1;
}

static void push(Gen *g, u8 t)
{
    affirm(g->sp < MAXSTACK);
    g->stack[g->sp++] = t;
}

static void pop(Gen *g, u8 t)
{
    affirm(g->sp>top(g)->height && g->stack[g->sp-1]==t);
    g->sp--;
}

// The rest of the frame is unreachable: the validator resets the stack.
static void terminate(Gen *g)
{
    top(g)->dead = 1;
    g->sp = top(g)->height;
}

static u8 localtype(Gen *g, i32 i)
{
    return i<g->ft->np ? g->ft->p[i] : g->f->locals[i - g->ft->np];
}

// A local of type t (any type when t is 0), not a counter, nor a
// non-null one still unset (smith_refs.cpp's initlocals), or -1.
static i32 picklocal(Gen *g, u8 t)
{
    i32 n = 0;
    for (i32 i = 0; i < g->nuser; i++) {
        n += (!t || localtype(g, i)==t) && !(g->unset>>i & 1);
    }
    if (!n) {
        return -1;
    }
    i32 k = choose(g->s, n);
    for (i32 i = 0; i < g->nuser; i++) {
        if ((!t || localtype(g, i)==t) && !(g->unset>>i & 1) && !k--) {
            return i;
        }
    }
    return -1;
}

// One of the module's own globals of type t (any when 0), or -1.
static i32 pickglobal(Gen *g, u8 t, b32 mut)
{
    Module *m = g->m;
    i32     n = 0;
    for (i32 i = 0; i < m->nusergl; i++) {
        Global *gl = m->globals + i;
        n += (!t || gl->type==t) && (!mut || gl->mut);
    }
    if (!n) {
        return -1;
    }
    i32 k = choose(g->s, n);
    for (i32 i = 0; i < m->nusergl; i++) {
        Global *gl = m->globals + i;
        if ((!t || gl->type==t) && (!mut || gl->mut) && !k--) return i;
    }
    return -1;
}

// A table of element type t (any when 0), or -1.
static i32 picktable(Gen *g, u8 t)
{
    Module *m = g->m;
    i32     n = 0;
    for (i32 i = 0; i < m->ntables; i++) {
        n += !t || m->tables[i].type==t;
    }
    if (!n) {
        return -1;
    }
    i32 k = choose(g->s, n);
    for (i32 i = 0; i < m->ntables; i++) {
        if ((!t || m->tables[i].type==t) && !k--) return i;
    }
    return -1;
}


// Expressions

static void genconst(Gen *g, u8 t)
{
    Src *s = g->s;
    i32  i = 0;
    if (istyped(t)) {
        genrefconst(g, t);
        return;
    } else if (isgcnn(t)) {
        genrecnew(g, t);
        return;
    }
    switch (t) {
    case T_I32:
        i = choose(s, countof(i32pool) + 4);
        emit(g, 0x41, 0, 0, (i32)(i<countof(i32pool) ? i32pool[i]
                                  : i==countof(i32pool) ? (u32)choose(s, 256)
                                  : (u32)takebits(s, 4)));
        break;
    case T_I64:
        i = choose(s, countof(i64pool) + 3);
        emit(g, 0x42, 0, 0, (i64)(i<countof(i64pool) ? i64pool[i]
                                  : i==countof(i64pool) ? (u64)choose(s, 256)
                                  : takebits(s, 8)));
        break;
    case T_F32:
        i = choose(s, countof(f32pool) + 3);
        emit(g, 0x43, 0, 0, i<countof(f32pool) ? f32pool[i]
                            : (i64)takebits(s, 4));
        break;
    case T_F64:
        i = choose(s, countof(f64pool) + 3);
        emit(g, 0x44, 0, 0, i<countof(f64pool) ? (i64)f64pool[i]
                            : (i64)takebits(s, 8));
        break;
    case T_V128:
        genvconst(g, 0);
        return;
    case T_FUNCREF:
        if (chance(s, 50)) {          // a defined function: those are
            Module *m = g->m;           //   exported, so declared
            emit(g, 0xd2, m->nhosts + choose(s, m->nfuncs));
            break;
        }
        emit(g, 0xd0, T_FUNCREF);
        break;
    default:
        emit(g, 0xd0, t);
    }
    push(g, t);
}

static void genzero(Gen *g, u8 t)
{
    if (istyped(t)) {
        genrefzero(g, t);
        return;
    } else if (isgcnn(t)) {
        genrecnew(g, t);
        return;
    }
    switch (t) {
    case T_I32:  emit(g, 0x41);     break;
    case T_I64:  emit(g, 0x42);     break;
    case T_F32:  emit(g, 0x43);     break;
    case T_F64:  emit(g, 0x44);     break;
    case T_V128: genvconst(g, 1);   return;     // pushes
    default:     emit(g, 0xd0, t);
    }
    push(g, t);
}

static void genleaf(Gen *g, u8 t)
{
    if (gensub(g, t)) {
        return;
    }
    switch (choose(g->s, 5)) {
    case 2: case 3: {
        i32 l = picklocal(g, t);
        if (l >= 0) {
            emit(g, 0x20, l);
            push(g, t);
            return;
        }
    } break;
    case 4: {
        i32 gl = pickglobal(g, t, 0);
        if (gl >= 0) {
            emit(g, 0x23, gl);
            push(g, t);
            return;
        }
    } break;
    }
    genconst(g, t);
}

static void genexpr(Gen *g, u8 t, i32 d);

// i32.and with a mask from the list, unless the input says otherwise.
static void genmask(Gen *g, u32 *masks, i32 n, i32 rawpct)
{
    if (!chance(g->s, rawpct)) {
        emit(g, 0x41, 0, 0, (i32)masks[choose(g->s, n)]);
        push(g, T_I32);
        emit(g, 0x71);
        pop(g, T_I32);
    }
    gendirty(g);                    // with WRAPS
}

static void genaddr(Gen *g, i32 d)
{
    static u32 masks[] = {0xff, 0x3ff, 0xfff, 0xffff};
    genexpr(g, T_I32, d-1);
    genmask(g, masks, countof(masks), 15);
}

static void genindex(Gen *g, i32 d)
{
    static u32 masks[] = {7, 15, 31};
    genexpr(g, T_I32, d-1);
    genmask(g, masks, countof(masks), 10);
}

static void genlen(Gen *g, i32 d, b32 big)
{
    static u32 small[] = {3, 7, 15, 31};
    static u32 large[] = {15, 255, 4095};
    genexpr(g, T_I32, d-1);
    if (big) {
        genmask(g, large, countof(large), 5);
    } else {
        genmask(g, small, countof(small), 5);
    }
}

static void genmemarg(Gen *g, MemOp *op, i32 *align, i64 *offset)
{
    *align  = choose(g->s, op->align+1);
    *offset = chance(g->s, 5) ? (i64)(u32)takebits(g->s, 4)
                              : choose(g->s, 33);
}

static void genargs(Gen *g, Type *t, i32 d)
{
    for (i32 i = 0; i < t->np; i++) {
        if (g->m->nrec && isgcconcrete(t->p[i]) && chance(g->s, 60)) {
            genrecarg(g, t->p[i], d);
        } else {
            genwrapval(g, t->p[i], d);
        }
    }
}

static void popargs(Gen *g, Type *t)
{
    for (i32 i = t->np-1; i >= 0; i--) {
        pop(g, t->p[i]);
    }
}

static void pushresults(Gen *g, Type *t)
{
    for (i32 i = 0; i < t->nr; i++) {
        push(g, t->r[i]);
    }
}

static i64 btcode(Gen *g, Type *bt)
{
    if (bt->decl) {
        return bt->decl - 1;
    } else if (!bt->np && !bt->nr) {
        return -64;
    } else if (!bt->np && bt->nr==1 && !needsindex(bt->r[0])) {
        return (i64)bt->r[0] - 0x80;
    }
    i32 i = addtype(g->m, *bt);
    affirm(i >= 0);                 // genbt checked
    return i;
}

static void structured(Gen *g, i32 kind, Type bt, i32 d);

// Whether the operation's NaN result has a payload the specification
// leaves open (nans_N): arithmetic, rounding, sqrt, min, max, demote
// and promote. abs, neg and copysign work on the bits.
static b32 nanopen(i32 op)
{
    return (op>=0x8d && op<=0x97) || (op>=0x9b && op<=0xa5) ||
           op==0xb6 || op==0xbb;
}

// Whether wasm3 quiets a signaling NaN through the f32 operation, though
// the specification keeps its bits: abs, neg, copysign (and select).
static b32 wasm3quiets(i32 op)
{
    return op==0x8b || op==0x8c || op==0x98;
}

// Make the float on top of the stack canonical if it is a NaN, through
// the function's scratch local (config.diff):
//   local.set s (select (local.get s) (NaN) (eq (local.get s) (local.get s)))
static void canonnan(Gen *g, u8 r)
{
    i32 s = g->nuser + MAXLOOPS + (r==T_F64);
    emit(g, 0x21, s);
    emit(g, 0x20, s);
    if (r == T_F64) {
        emit(g, 0x44, 0, 0, 0x7ff8000000000000);
    } else {
        emit(g, 0x43, 0, 0, 0x7fc00000);
    }
    emit(g, 0x20, s);
    emit(g, 0x20, s);
    emit(g, r==T_F64 ? 0x61 : 0x5b);
    emit(g, 0x1b);
}

// Emit a numeric operation; with config.diff, make an open NaN result
// canonical, and with config.wasm3 also the NaN of an f32 operation
// that wasm3 gets wrong.
static void emitnum(Gen *g, i32 op, u8 r)
{
    emit(g, op);
    SmithConfig *c = &g->m->cfg;
    if (c->diff && (nanopen(op) || (c->wasm3 && wasm3quiets(op)))) {
        canonnan(g, r);
    }
}

static void gennum(Gen *g, u8 t, i32 d)
{
    i32 n = 0;
    for (i32 i = 0; i < countof(opranges); i++) {
        OpRange *r = opranges + i;
        n += r->r==t ? r->last - r->first + 1 : 0;
    }
    i32 k = choose(g->s, n);
    for (i32 i = 0; i < countof(opranges); i++) {
        OpRange *r = opranges + i;
        if (r->r != t) {
            continue;
        } else if (k > r->last - r->first) {
            k -= r->last - r->first + 1;
            continue;
        }
        genexpr(g, r->a, d-1);
        if (r->b) {
            genexpr(g, r->b, d-1);
        }
        emitnum(g, r->first + k, r->r);
        if (r->b) {
            pop(g, r->b);
        }
        pop(g, r->a);
        push(g, t);
        return;
    }
}

static void genload(Gen *g, u8 t, i32 d)
{
    i32 n = 0;
    for (i32 i = 0; i < countof(loads); i++) {
        n += loads[i].t == t;
    }
    i32 k = choose(g->s, n);
    for (i32 i = 0; i < countof(loads); i++) {
        if (loads[i].t==t && !k--) {
            if (g->m->features & SMITH_M7) {
                genmaccess(g, loads+i, 0, d);   // any memory
                push(g, t);
                return;
            }
            i32 align  = 0;
            i64 offset = 0;
            genaddr(g, d);
            genmemarg(g, loads+i, &align, &offset);
            emit(g, loads[i].op, align, 0, offset);
            pop(g, T_I32);
            push(g, t);
            return;
        }
    }
}

// A direct call to a function whose results are exactly [t], or a leaf.
static void gencall(Gen *g, u8 t, i32 d)
{
    Module *m   = g->m;
    i32     n   = 0;
    i32     all = nallfuncs(m);
    for (i32 i = 0; i < all; i++) {
        Type *ft = functype(m, i);
        n += ft->nr==1 && ft->r[0]==t;
    }
    if (!n) {
        genleaf(g, t);
        return;
    }
    i32 k = choose(g->s, n);
    for (i32 i = 0; i < all; i++) {
        Type *ft = functype(m, i);
        if (ft->nr==1 && ft->r[0]==t && !k--) {
            genargs(g, ft, d);
            emit(g, 0x10, i);
            popargs(g, ft);
            push(g, t);
            return;
        }
    }
}

static void gencalli(Gen *g, u8 t, i32 d)
{
    Module *m  = g->m;
    i32     ti = picktable(g, T_FUNCREF);
    i32     n  = 0;
    for (i32 i = 0; i < m->ntypes; i++) {
        n += m->types[i].nr==1 && m->types[i].r[0]==t;
    }
    if (ti<0 || !n) {
        genleaf(g, t);
        return;
    }
    i32 k = choose(g->s, n);
    for (i32 i = 0; i < m->ntypes; i++) {
        Type *ft = m->types + i;
        if (ft->nr==1 && ft->r[0]==t && !k--) {
            genargs(g, ft, d);
            u8 at = tindex(g, ti, d);
            emit(g, 0x11, i, ti);
            pop(g, at);
            popargs(g, ft);
            push(g, t);
            return;
        }
    }
}

enum {
    X_LEAF, X_NUM, X_TEE, X_SELECT, X_BLOCK, X_LOOP, X_IF, X_CALL, X_CALLI,
    X_LOAD, X_MEMSIZE, X_MEMGROW, X_TABSIZE, X_TABGROW, X_ISNULL, X_TABGET,
    X_SIMD, X_ASNN, X_CALLREF, X_EXN, X_GC, X_RETYPE,
};

static void genexpr(Gen *g, u8 t, i32 d)
{
    if (genwrapped(g, t, d)) {
        return;                     // with WRAPS
    } else if (d<=0 || g->left<=0 || g->sp>MAXSTACK-32) {
        genleaf(g, t);
        return;
    }

    Module *m = g->m;
    i32 opts[40];
    i32 n = 0;
    opts[n++] = X_LEAF;
    opts[n++] = X_LEAF;
    if (!isref(t)) {
        for (i32 i = 0; i < 5; i++) opts[n++] = X_NUM;
    }
    if (t == T_V128) {
        // 236 opcodes share the one type: give them more of the picks
        for (i32 i = 0; i < 7; i++) opts[n++] = X_NUM;
    }
    opts[n++] = X_TEE;
    opts[n++] = X_SELECT;
    if (g->nctl<MAXDEPTH-1 &&       // without RECFUNCS, no block type
        (!isgcconcrete(t) || (m->features & SMITH_RECFUNCS))) {
        opts[n++] = X_BLOCK;
        opts[n++] = X_LOOP;
        opts[n++] = X_IF;
    }
    opts[n++] = X_CALL;
    opts[n++] = X_CALLI;
    if (m->hasmem && !isref(t)) {
        opts[n++] = X_LOAD;
        opts[n++] = X_LOAD;
    }
    b32 i64ok = t==T_I64 && (m->features & SMITH_MEMORY64);    // M7
    if (m->hasmem && (t==T_I32 || i64ok)) {
        opts[n++] = X_MEMSIZE;
        opts[n++] = X_MEMGROW;
    }
    if (m->ntables && (t==T_I32 || i64ok)) {
        opts[n++] = X_TABSIZE;
        opts[n++] = X_TABGROW;
    }
    if (t == T_I32) {
        opts[n++] = X_ISNULL;
    }
    if (isref(t)) {
        opts[n++] = X_TABGET;
        opts[n++] = X_TABGET;
    }
    if (m->simd && !isref(t) && t!=T_V128) {
        opts[n++] = X_SIMD;         // lanes and tests (v128 has X_NUM)
    }
    if (m->features & SMITH_FUNCREFS) {
        opts[n++] = X_CALLREF;
        if (nonnull(t)) {
            opts[n++] = X_ASNN;
        }
    }
    if ((m->features & SMITH_EXCEPTIONS) && m->ntags && g->nctl<MAXDEPTH-2) {
        opts[n++] = X_EXN;
        if (t == T_EXNREF) {
            opts[n++] = X_EXN;
        }
    }
    if (gcexprok(m, t)) {
        opts[n++] = X_GC;
        for (i32 i = 0; isgc(t) && i < 4; i++) {
            opts[n++] = X_GC;
        }
    }
    if ((m->features & SMITH_SHAPES) && isref(t)) {
        opts[n++] = X_RETYPE;
    }

    Type bt = {};
    bt.nr   = 1;
    bt.r[0] = t;
    i32 x = opts[choose(g->s, n)];
    switch (x) {
    case X_LEAF:
        genleaf(g, t);
        return;
    case X_NUM:
        if (t == T_V128) {
            gensimd(g, t, d);
        } else {
            gennum(g, t, d);
        }
        return;
    case X_SIMD:
        gensimd(g, t, d);
        return;
    case X_RETYPE:
        genretype(g, t, d);
        return;
    case X_TEE: {
        if (genteesub(g, t, d)) {
            return;
        }
        i32 l = picklocal(g, t);
        if (l < 0) {
            genleaf(g, t);
            return;
        }
        genexpr(g, t, d-1);
        emit(g, 0x22, l);
    } return;
    case X_SELECT: {
        b32 typed = isref(t) || chance(g->s, 30);
        genexpr(g, t, d-1);
        genexpr(g, t, d-1);
        genexpr(g, T_I32, d-1);
        emit(g, typed ? 0x1c : 0x1b, t);
        pop(g, T_I32);
        pop(g, t);
        if (g->m->cfg.diff && g->m->cfg.wasm3 && t==T_F32) {
            canonnan(g, t);
        }
    } return;
    case X_BLOCK: case X_LOOP: case X_IF:
        if (needsindex(t) && addtype(m, bt)<0) {
            genleaf(g, t);          // a typed result takes a type index
            return;
        }
        if (x == X_IF) {
            genexpr(g, T_I32, d-1);
        }
        structured(g, x==X_BLOCK ? K_BLOCK : x==X_LOOP ? K_LOOP : K_IF,
                   bt, d-1);
        if (g->m->cfg.diff && g->m->cfg.wasm3 && t==T_F32) {
            canonnan(g, t);         // wasm3 quiets a signaling NaN result
        }
        return;
    case X_CALL:
        gencall(g, t, d);
        return;
    case X_CALLI:
        gencalli(g, t, d);
        return;
    case X_CALLREF:
        gencallref(g, t, d);
        return;
    case X_ASNN:
        genasnn(g, t, d);
        return;
    case X_EXN:
        genexnexpr(g, t, d);
        return;
    case X_GC:
        gengcexpr(g, t, d);
        return;
    case X_LOAD:
        if (t == T_V128) {
            genvload(g, d);
        } else {
            genload(g, t, d);
        }
        return;
    case X_MEMSIZE:
        if (m->features & SMITH_M7) {
            genmsize(g, t);
            return;
        }
        emit(g, 0x3f);
        push(g, T_I32);
        return;
    case X_MEMGROW: {
        static u32 masks[] = {0, 1, 3};
        if (m->features & SMITH_M7) {
            genmgrow(g, t, d);
            return;
        }
        genexpr(g, T_I32, d-1);
        genmask(g, masks, countof(masks), 3);
        emit(g, OP_DYN, DYN_MEMGROW, 0, (i64)memcap(m));
        emit(g, 0x40);
    } return;
    case X_TABSIZE: {
        i32 ti = picktableat(g, t);     // with table64, maybe none
        if (ti < 0) {
            genleaf(g, t);
            return;
        }
        emit(g, 0xfc10, ti);
        push(g, t);
    } return;
    case X_TABGROW: {
        static u32 masks[] = {0, 3, 7, 15};
        i32 ti = picktableat(g, t);
        if (ti < 0) {
            genleaf(g, t);
            return;
        }
        u8  tt = m->tables[ti].type;
        genexpr(g, tt, d-1);
        if (t == T_I64) {
            gentgrow64(g, ti, d);
        } else {
            genexpr(g, T_I32, d-1);
            genmask(g, masks, countof(masks), 3);
            emit(g, OP_DYN, DYN_TABGROW, ti, (i64)tablecap(m->tables+ti));
        }
        emit(g, 0xfc0f, ti);
        pop(g, t);
        pop(g, tt);
        push(g, t);
    } return;
    case X_ISNULL: {
        u8 rt = chance(g->s, 50) ? T_EXTERNREF : T_FUNCREF;
        if ((m->features & SMITH_EXCEPTIONS) && chance(g->s, 30)) {
            rt = T_EXNREF;
        }
        genexpr(g, rt, d-1);
        emit(g, 0xd1, rt);          // a: the census's (smith_exn.cpp)
        pop(g, rt);
        push(g, T_I32);
    } return;
    case X_TABGET: {
        i32 ti = picktable(g, t);
        if (ti < 0) {
            genleaf(g, t);
            return;
        }
        u8 at = tindex(g, ti, d);
        emit(g, 0x25, ti);
        pop(g, at);
        push(g, t);
    } return;
    }
}


// Blocks

static void genstmt(Gen *g, i32 d);

// Complete the frame's results: drop what doesn't match, then push the
// rest with expressions.
static void fixup(Gen *g)
{
    Frame *fr   = top(g);
    Type  *bt   = &fr->bt;
    i32    base = fr->height;
    i32    keep = 0;
    while (keep<g->sp-base && keep<bt->nr && g->stack[base+keep]==bt->r[keep]) {
        keep++;
    }
    while (g->sp > base+keep) {
        emit(g, 0x1a);
        g->sp--;
    }
    for (i32 i = keep; i < bt->nr; i++) {
        genwrapval(g, bt->r[i], 2);
    }
}

static void genbody(Gen *g, i32 d, i32 max)
{
    Frame *fr = top(g);
    i32    n  = choose(g->s, max+1);
    for (i32 i = 0; i<n && !fr->dead && g->left>0; i++) {
        genstmt(g, d);
    }
    if (!fr->dead) {
        fixup(g);
    }
}

// Open a frame whose params (and condition, for if) are on the stack.
static void openframe(Gen *g, i32 kind, Type bt, b32 haselse)
{
    affirm(g->nctl < MAXDEPTH);
    Frame fr   = {};
    fr.bt      = bt;
    fr.kind    = kind;
    fr.height  = g->sp - bt.np - (kind==K_IF);
    fr.counter = -1;
    fr.haselse = haselse;
    fr.targeted = kind==K_IF && !haselse;   // the false edge
    if (kind==K_LOOP && g->loops<MAXLOOPS) {
        fr.counter = g->nuser + g->loops++;
        emit(g, 0x41, 0, 0, 1 + choose(g->s, 16));
        emit(g, 0x21, fr.counter);
    }
    i64 code = btcode(g, &bt);
    emit(g, kind==K_BLOCK ? 0x02 : kind==K_LOOP ? 0x03 : 0x04, 0, 0, code);
    if (kind == K_IF) {
        pop(g, T_I32);
    }
    fr.mark = newmark(g, 0);
    g->ctl[g->nctl++] = fr;
    if (kind == K_LOOP) {
        putmark(g, fr.mark);
    } else if (kind == K_IF) {
        putmark(g, newmark(g, 1));
    }
}

static void elsearm(Gen *g)
{
    Frame *fr = top(g);
    if (!fr->dead) {
        fr->targeted = 1;           // the then arm jumps to the end
    }
    emit(g, 0x05);
    g->sp    = fr->height;
    fr->dead = 0;
    for (i32 i = 0; i < fr->bt.np; i++) {
        push(g, fr->bt.p[i]);
    }
    putmark(g, newmark(g, 1));
}

static void closeframe(Gen *g)
{
    Frame *fr = top(g);
    emit(g, 0x0b);
    g->sp = fr->height;
    for (i32 i = 0; i < fr->bt.nr; i++) {
        push(g, fr->bt.r[i]);
    }
    g->f->active[fr->mark] = (u8)fr->targeted;
    if (fr->kind != K_LOOP) {
        putmark(g, fr->mark);
    }
    if (fr->counter >= 0) {
        g->loops--;
    }
    g->nctl--;
}

static b32 sameseq(u8 *a, i32 na, u8 *b, i32 nb)
{
    if (na != nb) {
        return 0;
    }
    for (i32 i = 0; i < na; i++) {
        if (a[i] != b[i]) return 0;
    }
    return 1;
}

static void structured(Gen *g, i32 kind, Type bt, i32 d)
{
    b32 haselse = kind==K_IF &&
                  (!sameseq(bt.p, bt.np, bt.r, bt.nr) || chance(g->s, 60));
    openframe(g, kind, bt, haselse);
    genbody(g, d, d>2 ? 8 : 4);
    if (haselse) {
        elsearm(g);
        genbody(g, d, d>2 ? 8 : 4);
    }
    closeframe(g);
}

// A block type: often [] or [t], else a function type with params.
static Type genbt(Gen *g)
{
    Type bt = recblock(g->m, g->s);
    if (bt.decl) {
        return bt;
    }
    switch (choose(g->s, 4)) {
    case 0:
        break;
    case 1:
        bt.nr   = 1;
        bt.r[0] = valtype(g->m, g->s);
        if (needsindex(bt.r[0]) && addtype(g->m, bt)<0) {
            bt = {};                // a typed result takes a type index
        }
        break;
    default:
        bt.np = choose(g->s, 3);
        for (i32 i = 0; i < bt.np; i++) {
            bt.p[i] = valtype(g->m, g->s);
        }
        bt.nr = choose(g->s, 4);
        for (i32 i = 0; i < bt.nr; i++) {
            bt.r[i] = valtype(g->m, g->s);
        }
        if (addtype(g->m, bt) < 0) {
            bt = {};
        }
    }
    if (g->m->cfg.wasm3 && (bt.np>1 || (bt.nr==1 && bt.r[0]==T_F32))) {
        // wasm3 clobbers an enclosing block's result with a block of two
        // or more params from local.get, and quiets a signaling NaN in
        // an f32 result (see config.wasm3)
        return Type{};
    }
    return bt;
}


// Branches

struct Types {
    u8 *t;
    i32 n;
};

static Types labeltypes(Frame *fr)
{
    Types r = {};
    if (fr->kind == K_LOOP) {
        r.t = fr->bt.p;
        r.n = fr->bt.np;
    } else {
        r.t = fr->bt.r;
        r.n = fr->bt.nr;
    }
    return r;
}

static void genvalues(Gen *g, Types ts, i32 d)
{
    for (i32 i = 0; i < ts.n; i++) {
        genwrapval(g, ts.t[i], d);
    }
}

// A guarded back edge to a counted loop, as br_if: taken while the
// condition holds and the counter, decremented on each try, was nonzero.
static void genbackedge(Gen *g, i32 depth, b32 always, i32 d)
{
    Frame *fr = g->ctl + g->nctl-1-depth;
    i32    c  = fr->counter;
    genvalues(g, labeltypes(fr), d);
    if (always) {
        emit(g, 0x41, 0, 0, 1);
        push(g, T_I32);
    } else {
        genexpr(g, T_I32, d-1);
    }
    emit(g, 0x41);                  // c ? cond : 0
    emit(g, 0x20, c);
    emit(g, 0x1b);
    emit(g, 0x20, c);               // c = c ? c-1 : 0
    emit(g, 0x41, 0, 0, 1);
    emit(g, 0x6b);
    emit(g, 0x41);
    emit(g, 0x20, c);
    emit(g, 0x1b);
    emit(g, 0x21, c);
    emit(g, 0x0d, depth);
    pop(g, T_I32);
    fr->targeted = 1;
    putmark(g, newmark(g, 1));
}

static void genbr(Gen *g, b32 conditional, i32 d)
{
    i32    depth = choose(g->s, g->nctl);
    Frame *fr    = g->ctl + g->nctl-1-depth;
    if (fr->kind == K_LOOP) {
        if (fr->counter >= 0) {
            genbackedge(g, depth, !conditional, d);
        }
        return;
    }
    Types ts = labeltypes(fr);
    if (conditional && ts.n>1 && g->m->cfg.wasm3) {
        return;                     // wasm3 loses a value on fallthrough
    }
    genvalues(g, ts, d);
    if (conditional) {
        genexpr(g, T_I32, d-1);
        emit(g, 0x0d, depth);
        pop(g, T_I32);
        fr->targeted = 1;
        putmark(g, newmark(g, 1));
        return;
    }
    emit(g, 0x0c, depth);
    fr->targeted = 1;
    terminate(g);
}

static void genbrtable(Gen *g, i32 d)
{
    Func *f = g->f;
    i32   cand[MAXDEPTH];
    i32   ncand = 0;
    for (i32 i = 0; i < g->nctl; i++) {
        if (g->ctl[g->nctl-1-i].kind != K_LOOP) cand[ncand++] = i;
    }
    i32   dflt = cand[choose(g->s, ncand)];     // the function's is there
    Types ts   = labeltypes(g->ctl + g->nctl-1-dflt);
    i32   same[MAXDEPTH];
    i32   nsame = 0;
    for (i32 i = 0; i < ncand; i++) {
        Types o = labeltypes(g->ctl + g->nctl-1-cand[i]);
        if (sameseq(o.t, o.n, ts.t, ts.n)) same[nsame++] = cand[i];
    }
    i32 n = choose(g->s, 6);
    if (f->nlabels+n+1 > MAXLABELS) {
        return;
    }
    i32 at = f->nlabels;
    for (i32 i = 0; i < n; i++) {
        f->labels[f->nlabels++] = same[choose(g->s, nsame)];
    }
    f->labels[f->nlabels++] = dflt;
    for (i32 i = at; i < f->nlabels; i++) {
        g->ctl[g->nctl-1-f->labels[i]].targeted = 1;
    }
    genvalues(g, ts, d);
    genindex(g, d);
    emit(g, 0x0e, n, 0, at);
    terminate(g);
}


// Statements

enum {
    S_DROP, S_SET, S_GSET, S_NOP, S_USETOP, S_STORE, S_MEMFILL, S_MEMCOPY,
    S_MEMINIT, S_DATADROP, S_TABSET, S_TABFILL, S_TABCOPY, S_TABINIT,
    S_ELEMDROP, S_BLOCK, S_LOOP, S_IF, S_BR, S_BRIF, S_BRTABLE, S_RETURN,
    S_UNREACHABLE, S_CALL, S_CALLI, S_VSTORE, S_RETCALL, S_RETCALLI,
    S_CALLREF, S_BRONNULL, S_BRONNONNULL, S_RETCALLREF, S_EXN, S_GC, S_REC,
    S_SHAPE, S_WRAP,
};

static void dropresults(Gen *g, Type *t)
{
    if (genseeresults(g, t)) {
        return;                     // with WRAPS
    } else if (g->sp - top(g)->height > 16) {
        for (i32 i = t->nr-1; i >= 0; i--) {
            emit(g, 0x1a);
            pop(g, t->r[i]);
        }
    }
}

// Combine the value on top of the stack with a new one, set it, or
// drop it.
static void genusetop(Gen *g, i32 d)
{
    u8 t = g->stack[g->sp-1];
    if (genseetop(g)) {
        return;                     // with WRAPS
    } else if (t == T_V128) {
        if (chance(g->s, 60)) {
            genvusetop(g, d);
            return;
        }
    } else if (!isref(t) && chance(g->s, 60)) {
        i32 n = 0;
        for (i32 i = 0; i < countof(opranges); i++) {
            OpRange *r = opranges + i;
            n += r->a==t && r->b==t && r->r==t ? r->last - r->first + 1 : 0;
        }
        i32 k = choose(g->s, n);
        for (i32 i = 0; i < countof(opranges); i++) {
            OpRange *r = opranges + i;
            if (r->a!=t || r->b!=t || r->r!=t) {
                continue;
            } else if (k > r->last - r->first) {
                k -= r->last - r->first + 1;
                continue;
            }
            genexpr(g, t, d-1);
            emitnum(g, r->first + k, t);
            pop(g, t);
            return;
        }
    }
    i32 l = picklocal(g, t);
    emit(g, l<0 ? 0x1a : 0x21, l<0 ? 0 : l);
    pop(g, t);
}

static void genstmt(Gen *g, i32 d)
{
    Module *m  = g->m;
    Src    *s  = g->s;
    Frame  *fr = top(g);
    if (g->sp - fr->height > 16) {
        emit(g, 0x1a);              // too many values left over
        g->sp--;
        return;
    }

    i32 opts[80];
    i32 n = 0;
    opts[n++] = S_DROP;
    opts[n++] = S_SET;
    opts[n++] = S_SET;
    opts[n++] = S_GSET;
    opts[n++] = S_NOP;
    if (g->sp > fr->height) {
        opts[n++] = S_USETOP;
        opts[n++] = S_USETOP;
    }
    if (m->hasmem) {
        opts[n++] = S_STORE;
        opts[n++] = S_STORE;
        opts[n++] = S_MEMFILL;
        opts[n++] = S_MEMCOPY;
        if (m->ndatas) {
            opts[n++] = S_MEMINIT;
            opts[n++] = S_DATADROP;
        }
        if (m->simd) {
            opts[n++] = S_VSTORE;
        }
    }
    if (m->ntables) {
        opts[n++] = S_TABSET;
        opts[n++] = S_TABFILL;
        opts[n++] = S_TABCOPY;
        if (m->nelems) {
            opts[n++] = S_TABINIT;
            opts[n++] = S_ELEMDROP;
        }
    }
    if (g->nctl < MAXDEPTH-1 && d > 0) {
        opts[n++] = S_BLOCK;
        opts[n++] = S_BLOCK;
        opts[n++] = S_LOOP;
        opts[n++] = S_LOOP;
        opts[n++] = S_IF;
        opts[n++] = S_IF;
    }
    opts[n++] = S_BR;
    opts[n++] = S_BRIF;
    opts[n++] = S_BRIF;
    opts[n++] = S_BRTABLE;
    opts[n++] = S_RETURN;
    opts[n++] = S_UNREACHABLE;
    opts[n++] = S_CALL;
    opts[n++] = S_CALL;
    opts[n++] = S_CALL;
    opts[n++] = S_CALLI;
    if (m->features & SMITH_TAILCALL) {
        opts[n++] = S_RETCALL;
        opts[n++] = S_RETCALL;
        opts[n++] = S_RETCALLI;
    }
    if (m->features & SMITH_FUNCREFS) {
        opts[n++] = S_CALLREF;
        opts[n++] = S_BRONNULL;
        opts[n++] = S_BRONNONNULL;
        if (m->features & SMITH_TAILCALL) {
            opts[n++] = S_RETCALLREF;
        }
    }
    if ((m->features & SMITH_EXCEPTIONS) && m->ntags) {
        opts[n++] = S_EXN;
        opts[n++] = S_EXN;
        opts[n++] = S_EXN;
    }
    if ((m->features & SMITH_GC) && m->ngc) {
        opts[n++] = S_GC;
        opts[n++] = S_GC;
        opts[n++] = S_GC;
    }
    for (i32 i = 0; m->nrec && i < 4; i++) {
        opts[n++] = S_REC;
    }
    for (i32 i = 0; (m->features & SMITH_SHAPES) && i < 8; i++) {
        opts[n++] = S_SHAPE;
    }
    for (i32 i = 0; (m->features & SMITH_WRAPS) && i < 12; i++) {
        opts[n++] = S_WRAP;
    }

    i32 opt = opts[choose(s, n)];
    switch (opt) {
    case S_DROP: {
        u8 t = valtype(m, s);
        genexpr(g, t, d);
        emit(g, 0x1a);
        pop(g, t);
    } break;
    case S_SET: {
        i32 l = picklocal(g, 0);
        if (l >= 0) {
            u8 t = localtype(g, l);
            genexpr(g, t, d);
            emit(g, 0x21, l);
            pop(g, t);
        }
    } break;
    case S_GSET: {
        i32 gl = pickglobal(g, 0, 1);
        if (gl >= 0) {
            u8 t = m->globals[gl].type;
            genexpr(g, t, d);
            emit(g, 0x24, gl);
            pop(g, t);
        }
    } break;
    case S_NOP:
        emit(g, 0x01);
        break;
    case S_USETOP:
        genusetop(g, d);
        break;
    case S_STORE: {
        MemOp *op     = stores + choose(s, countof(stores));
        i32    align  = 0;
        i64    offset = 0;
        if (m->features & SMITH_M7) {
            genmaccess(g, op, 1, d);    // any memory
            break;
        }
        genaddr(g, d);
        genexpr(g, op->t, d-1);
        genmemarg(g, op, &align, &offset);
        emit(g, op->op, align, 0, offset);
        pop(g, op->t);
        pop(g, T_I32);
    } break;
    case S_MEMFILL:
        if (m->features & SMITH_M7) {
            genmfill(g, d);
            break;
        }
        genaddr(g, d);
        genexpr(g, T_I32, d-1);
        genlen(g, d, 1);
        emit(g, OP_DYN, DYN_BULK);
        emit(g, 0xfc0b);
        g->sp -= 3;
        break;
    case S_MEMCOPY:
        if (m->features & SMITH_M7) {
            genmcopy(g, d);
            break;
        }
        genaddr(g, d);
        genaddr(g, d);
        genlen(g, d, 1);
        emit(g, OP_DYN, DYN_BULK);
        emit(g, 0xfc0a);
        g->sp -= 3;
        break;
    case S_MEMINIT: {
        static u32 masks[] = {7, 31};
        if (m->features & SMITH_M7) {
            genminit(g, d);
            break;
        }
        genaddr(g, d);
        genexpr(g, T_I32, d-1);
        genmask(g, masks, countof(masks), 10);
        genlen(g, d, 0);
        emit(g, OP_DYN, DYN_BULK);
        emit(g, 0xfc08, choose(s, m->ndatas));
        g->sp -= 3;
    } break;
    case S_DATADROP:
        emit(g, 0xfc09, choose(s, m->ndatas));
        break;
    case S_TABSET: {
        i32 ti = picktable(g, 0);
        u8  tt = m->tables[ti].type;
        u8  at = tindex(g, ti, d);
        genexpr(g, tt, d-1);
        emit(g, 0x26, ti);
        pop(g, tt);
        pop(g, at);
    } break;
    case S_TABFILL: {
        i32 ti = picktable(g, 0);
        u8  tt = m->tables[ti].type;
        u8  at = tindex(g, ti, d);
        genexpr(g, tt, d-1);
        tlen(g, at, d);
        emit(g, OP_DYN, at==T_I64 ? DYN_TABLE64 : DYN_TABLE);
        emit(g, 0xfc11, ti);
        pop(g, at);
        pop(g, tt);
        pop(g, at);
    } break;
    case S_TABCOPY: {
        i32 dst = picktable(g, 0);
        i32 src = picktable(g, m->tables[dst].type);
        u8  atd = tindex(g, dst, d);
        u8  ats = tindex(g, src, d);
        u8  nt  = atd==T_I64 && ats==T_I64 ? T_I64 : T_I32;     // narrower
        tlen(g, nt, d);
        emit(g, OP_DYN, nt==T_I64 ? DYN_TABLE64 : DYN_TABLE);
        emit(g, 0xfc0e, dst, src);
        g->sp -= 3;
    } break;
    case S_TABINIT: {
        i32 ti = picktable(g, 0);
        i32 cand[MAXELEMS];
        i32 ncand = 0;
        for (i32 i = 0; i < m->nelems; i++) {
            if (m->elems[i].type == m->tables[ti].type) cand[ncand++] = i;
        }
        if (!ncand) {
            break;
        }
        tindex(g, ti, d);           // the source and length are i32
        genindex(g, d);
        genlen(g, d, 0);
        emit(g, OP_DYN, DYN_TABLE);
        emit(g, 0xfc0c, cand[choose(s, ncand)], ti);
        g->sp -= 3;
    } break;
    case S_ELEMDROP:
        emit(g, 0xfc0d, choose(s, m->nelems));
        break;
    case S_BLOCK: case S_LOOP: case S_IF: {
        i32  kind = opt==S_LOOP ? K_LOOP : opt==S_IF ? K_IF : K_BLOCK;
        Type bt   = genbt(g);
        for (i32 i = 0; i < bt.np; i++) {
            genexpr(g, bt.p[i], d-1);
        }
        if (kind == K_IF) {
            genexpr(g, T_I32, d-1);
        }
        structured(g, kind, bt, d-1);
    } break;
    case S_BR:
        genbr(g, 0, d);
        break;
    case S_BRIF:
        genbr(g, 1, d);
        break;
    case S_BRTABLE:
        genbrtable(g, d);
        break;
    case S_RETURN:
        for (i32 i = 0; i < g->ft->nr; i++) {
            genwrapval(g, g->ft->r[i], d);
        }
        emit(g, 0x0f);
        terminate(g);
        break;
    case S_UNREACHABLE:
        if (chance(s, 30)) {
            emit(g, 0x00);
            terminate(g);
        }
        break;
    case S_CALL: {
        i32   fi = choose(s, nallfuncs(m));
        Type *ft = functype(m, fi);
        genargs(g, ft, d);
        emit(g, 0x10, fi);
        popargs(g, ft);
        pushresults(g, ft);
        dropresults(g, ft);
    } break;
    case S_CALLI: {
        i32 ti = picktable(g, T_FUNCREF);
        if (ti < 0) {
            break;
        }
        i32   type = choose(s, m->ntypes);
        Type *ft   = m->types + type;
        genargs(g, ft, d);
        u8 at = tindex(g, ti, d);
        emit(g, 0x11, type, ti);
        pop(g, at);
        popargs(g, ft);
        pushresults(g, ft);
        dropresults(g, ft);
    } break;
    case S_VSTORE:
        genvstore(g, d);
        break;
    case S_RETCALL:
        genretcall(g, d);
        break;
    case S_RETCALLI:
        genretcalli(g, d);
        break;
    case S_CALLREF:
        gencallrefs(g, d);
        break;
    case S_BRONNULL: case S_BRONNONNULL:
        genbronnull(g, opt==S_BRONNONNULL, d);
        break;
    case S_RETCALLREF:
        genretcallref(g, d);
        break;
    case S_EXN:
        genexn(g, d);
        break;
    case S_GC:
        gengc(g, d);
        break;
    case S_REC:
        genrec(g, d);
        break;
    case S_SHAPE:
        genshape(g, d);
        break;
    case S_WRAP:
        genwrapstmt(g, d);
        break;
    }
}


// Functions

// The prologue: with a call budget, return zeros once it is spent, and
// spend one; when recursing, count the entry and call a function, with
// zero arguments, since a generated one might branch out of the
// function before the call (a br_table to the function's label). With
// tail calls, that call sometimes goes another way (altprologue).
static void genprologue(Gen *g, i32 index)
{
    Module *m = g->m;
    i32     b = m->special;
    if (m->cfg.recurse) {
        emit(g, 0x23, b);
        emit(g, 0x41, 0, 0, 1);
        emit(g, 0x6a);
        emit(g, 0x24, b);
        if (altprologue(g, index)) {
            return;                 // with tail calls, another way
        }
        i32   callee = m->nhosts + (index + choose(g->s, m->nfuncs))%m->nfuncs;
        Type *ft     = functype(m, callee);
        for (i32 i = 0; i < ft->np; i++) {
            genzero(g, ft->p[i]);   // no expression: it might branch out
        }
        m->pcallee[index] = callee - m->nhosts;
        if (tailprologue(g, ft)) {
            m->ptail[index] = 1;    // the body is unreachable
            emit(g, 0x12, callee);
            popargs(g, ft);
            terminate(g);
            return;
        }
        emit(g, 0x10, callee);
        popargs(g, ft);
        for (i32 i = 0; i < ft->nr; i++) {
            emit(g, 0x1a);
        }
        return;
    }

    emit(g, 0x23, b);
    push(g, T_I32);
    emit(g, 0x45);
    openframe(g, K_IF, Type{}, 0);
    for (i32 i = 0; i < g->ft->nr; i++) {
        genzero(g, g->ft->r[i]);
    }
    emit(g, 0x0f);
    terminate(g);
    closeframe(g);
    emit(g, 0x23, b);
    emit(g, 0x41, 0, 0, 1);
    emit(g, 0x6b);
    emit(g, 0x24, b);
}

// Sets to declared locals at entry, before the prologue, while the
// translator has emitted nothing: a zero is design §6.4 rule 7's skip
// (the local already holds entry's zero), and a nonzero first, set back
// to zero after, is its guard (a cell is there, so the zero is kept).
// Each set leaves the local as entry made it, so the function computes
// what it did without them, and plain and optimized must agree (the
// twin). No input byte chooses: the budget's low bits pick, and the
// budget is restored, so every input keeps its choices, the harness's
// stream included, and gains only these sets. Func.entry records them
// for the census.
static void entrysets(Gen *g)
{
    i32 left = g->left;
    if (left%4 != 1) {
        return;
    }
    i32 n     = 1 + left/4%4;
    b32 guard = left/16%2;
    for (i32 i = 0; i<g->f->nuser && n>0; i++) {
        i32 l = g->ft->np + i;
        u8  t = localtype(g, l);
        if (istyped(t) || isgcnn(t)) {
            continue;                   // non-null, or no plain null
        }
        if (guard && t>=T_F64 && t<=T_I32) {
            switch (t) {                // -0.0: nonzero bits
            case T_I32: emit(g, 0x41, 0, 0, 1);                     break;
            case T_I64: emit(g, 0x42, 0, 0, 1);                     break;
            case T_F32: emit(g, 0x43, 0, 0, 0x80000000);            break;
            case T_F64: emit(g, 0x44, 0, 0, (i64)((u64)1 << 63));   break;
            }
            emit(g, 0x21, l);
            guard       = 0;
            g->f->entry = 2;
        }
        genzero(g, t);
        emit(g, 0x21, l);
        pop(g, t);
        g->f->entry += !g->f->entry;
        n--;
    }
    g->left = left;
}

static void genfunc(Module *m, Src *s, i32 index)
{
    Gen g   = {};
    g.m     = m;
    g.s     = s;
    g.f     = m->funcs + index;
    g.ft    = m->types + g.f->type;
    g.nuser = g.ft->np + g.f->nuser;
    g.left  = choose(s, MAXBUDGET);

    Frame fr   = {};
    fr.kind    = K_FUNC;
    fr.bt.nr   = g.ft->nr;
    fr.counter = -1;
    __builtin_memcpy(fr.bt.r, g.ft->r, sizeof(fr.bt.r));
    fr.mark    = newmark(&g, 1);
    affirm(fr.mark == 0);           // the entry mark carries the zeroing
    g.ctl[g.nctl++] = fr;
    putmark(&g, fr.mark);

    entrysets(&g);
    genprologue(&g, index);
    i32 live = g.f->len;            // with config.recurse, no body runs
    initlocals(&g);                 // the non-null ones (FUNCREFS)
    genrecparams(&g);               // with RECFUNCS
    genshapeentry(&g);              // with SHAPES
    genwrapentry(&g);               // with WRAPS
    genbody(&g, 5, 24);
    emit(&g, 0x0b);
    g.f->live = m->cfg.recurse ? live : g.f->len;
}
