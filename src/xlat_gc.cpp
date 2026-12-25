// xlat_gc.cpp: translation of GC instructions (M11, §11.8)
//
// The hooks xgc, xcast and xbrcast, timed as defs.cpp states: the ops of
// irops_gc.inc with their layout immediates (field ends, struct bytes,
// element sizes' log2, cast depths and final bits) and cast classes
// from the module's types, casts elided where the operand's type already
// fits (§11.8), the GC acc variants where §6.10 allows (xaccpick),
// operands read with xloc (an alias reads its local), and STRUCTNEW*'s
// and ARRAYNEWFIXED's values materialized in their home slots, as call
// arguments are.
// The exact maps of GC modules (CodeGc) are xlat_exn.cpp's machinery
// generalized: in a GC module every traced value (vtgctraced) is a node
// slot or an alias of a traced local, nodes and spans carry patterns,
// and each map counts the traced Wasm values at it. Owner: M11 xlat.
// M12 xlat: the write barrier forms (xgcset; xglobal's GLOBALSETREF and
// xmisc's TABLESETREF in xlat.cpp), chosen by vtbarrier on the static
// types alone, so elision never moves a collection or a unit of fuel.
//
// Each hook is one instruction, so one tick (§6.6); the dynamic charges
// (an allocation's bytes, a bulk op's elements, a collection's debt) are
// the handlers'. Every op that may collect is CHARGES, so it has a map
// at its start; the handlers read reference operands after allocating,
// and acc variants (xaccpick, irops_gcacc.inc) exist for no allocating
// op, so acc never carries a reference across a collection. Plain mode
// emits the same ops, elisions included; it only lacks the pending
// constants (a ref.i31 of a constant, a ref.test known to pass), which
// it writes to their slots, and the acc variants.
//
// This is free and unencumbered software released into the public domain.

// The log2 of a storage kind's bytes (gksizes).
static i32 xgclog2(u8 kind)
{
    switch (gksizes[kind]) {
    case 1:  return 0;
    case 2:  return 1;
    case 4:  return 2;
    case 8:  return 3;
    }
    return 4;
}

// A struct field's end in its object, the IR's fe (§11.8).
static i32 xgcend(FieldType *f)
{
    return (i32)f->off + gksizes[f->kind];
}

// The get op for a field or element of kind, by the instruction's sign
// (s: 1 get_s, 0 get_u, -1 neither), and whether it is an array's.
static i32 xgcget(u8 kind, i32 s, b32 array)
{
    i32 op = 0;
    switch (kind) {
    case GK_I8:     op = s>0 ? IR_STRUCTGET8S  : IR_STRUCTGET8U;   break;
    case GK_I16:    op = s>0 ? IR_STRUCTGET16S : IR_STRUCTGET16U;  break;
    case GK_I32:
    case GK_ANY:    op = IR_STRUCTGET32;                           break;
    case GK_V128:   op = IR_STRUCTGETV;                            break;
    default:        op = IR_STRUCTGET64;                           break;
    }
    return array ? op + (IR_ARRAYGET32 - IR_STRUCTGET32) : op;
}

// The set op for a field or element f, storing the operand on top of
// the validator's stack. REF and EXT, M12's write barrier forms, store
// any and extern words that may be young: only when vtbarrier accepts
// both the field's type and the value's validated type (§11.8). Else
// the plain forms, which a barrier there would never have left: an
// any-hierarchy word as 32 bits, an extern word as 64, exnref and
// funcref words as numbers. Plain and optimized translation read the
// same types, so they pick alike.
static i32 xgcset(Xlat *x, FieldType *f, b32 array)
{
    ValType v     = xopd(x, 0)->type;
    b32     young = vtbarrier(x->m, f->type) && vtbarrier(x->m, v);
    i32     op    = 0;
    switch (f->kind) {
    case GK_I8:     op = IR_STRUCTSET8;   break;
    case GK_I16:    op = IR_STRUCTSET16;  break;
    case GK_I32:    op = IR_STRUCTSET32;  break;
    case GK_V128:   op = IR_STRUCTSETV;   break;
    case GK_ANY:    op = young ? IR_STRUCTSETREF : IR_STRUCTSET32;  break;
    case GK_EXTERN: op = young ? IR_STRUCTSETEXT : IR_STRUCTSET64;  break;
    default:        op = IR_STRUCTSET64;  break;
    }
    return array ? op + (IR_ARRAYSET8 - IR_STRUCTSET8) : op;
}
static_assert(IR_STRUCTGETV-IR_STRUCTGET32==6 &&
              IR_ARRAYGETV-IR_ARRAYGET32==6 &&
              IR_STRUCTSETEXT-IR_STRUCTSET8==6 &&
              IR_ARRAYSETEXT-IR_ARRAYSET8==6, "struct and array ops' order");

// struct.new t: NEWS, the fields in their home slots like call
// arguments, from base, the result's slot; every field 4 bytes or every
// field 8 bytes take the specialized forms (STRUCTNEW4, STRUCTNEW8).
static void xgcstructnew(Xlat *x, u32 type)
{
    DefType *d     = x->m->types + type;
    i32      n     = d->nparams;
    i32      base  = n ? xopd(x, n-1)->slot : x->top;
    i32      slots = 0;
    b32      all4  = n > 0;
    b32      all8  = n > 0;
    for (i32 i = 0; i < n; i++) {
        i32 size = gksizes[d->fields[i].kind];
        all4  &= size == 4;
        all8  &= size == 8;
        slots += size==16 ? 2 : 1;
    }
    for (i32 k = n-1; k >= 0; k--) {
        xmat(x, xopd(x, k));
    }
    xpeak(x, base + (slots>1 ? slots : 1));
    Cell *c = xemit(x, all4 ? IR_STRUCTNEW4 :
                       all8 ? IR_STRUCTNEW8 : IR_STRUCTNEW);
    c[1].r.d  = (u16)base;
    c[2].w.lo = type;
    c[2].w.hi = d->size;
}

// array.new_fixed t n: NEWS, the n values from base.
static void xgcnewfixed(Xlat *x, u32 type, u32 n)
{
    FieldType *f    = x->m->types[type].fields;
    i32        w    = f->kind==GK_V128 ? 2 : 1;
    i32        base = n ? xopd(x, (i32)n-1)->slot : x->top;
    for (i32 k = (i32)n-1; k >= 0; k--) {
        xmat(x, xopd(x, k));
    }
    xpeak(x, base + (n ? w*(i32)n : 1));
    Cell *c = xemit(x, IR_ARRAYNEWFIXED);
    c[1].r.d  = (u16)base;
    c[1].r.a  = (u16)xgclog2(f->kind);
    c[2].w.lo = type;
    c[2].w.hi = n;
}

// Every GC instruction but the casts (defs.cpp): a its type index, b
// its second immediate.
static void xgc(Xlat *x, i32 wop, u32 a, u32 b)
{
    Xstate *t = x->t;
    if (t->dead) {
        return;
    }
    switch (wop) {                          // xsimple's shapes, which tick
    case WOP_REFEQ:
        xsimple(x, IR_REFEQ, 2, 1, VT_I32);
        return;
    case WOP_I31GETS:
        xsimple(x, IR_I31GETS, 1, 1, VT_I32);
        return;
    case WOP_I31GETU:
        xsimple(x, IR_I31GETU, 1, 1, VT_I32);
        return;
    case WOP_ARRAYLEN:
        xsimple(x, IR_ARRAYLEN, 1, 1, VT_I32);
        return;
    case WOP_ANYCONVERTEXTERN:
        xsimple(x, IR_ANYCONVERT, 1, 1, HT_ANY|VT_NULLABLE);
        return;
    case WOP_EXTERNCONVERTANY:
        xsimple(x, IR_EXTCONVERT, 1, 1, VT_EXTERNREF);
        return;
    case WOP_REFI31:
        if (!x->plain && xopd(x, 0)->kind==E_CONST) {
            xpeak(x, x->top);               // an i31 constant: pending
            xtick(x);
            x->out.kind = E_CONST;
            x->out.imm  = (u32)xopd(x, 0)->imm<<1 | 1;
            return;
        }
        xsimple(x, IR_REFI31, 1, 1, HT_I31);
        return;
    }

    xpeak(x, x->top);
    xtick(x);
    DefType   *d = x->m->types + a;
    FieldType *f = d->fields;
    switch (wop) {
    case WOP_STRUCTNEW:
        xgcstructnew(x, a);
        return;
    case WOP_ARRAYNEWFIXED:
        xgcnewfixed(x, a, b);
        return;
    case WOP_STRUCTNEWDEFAULT: {
        Cell *c = xemit(x, IR_STRUCTNEWD);
        c[1].ri.d = (u16)x->top;
        c[1].ri.i = (i32)a;
        xpeak(x, x->top + 1);
        return;
    }
    case WOP_STRUCTGET: case WOP_STRUCTGETS: case WOP_STRUCTGETU: {
        FieldType *g    = f + b;
        Operand   *e    = xopd(x, 0);
        i32        home = e->slot;
        u16        s    = xloc(x, e);
        i32        sign = wop==WOP_STRUCTGETS ? 1 :
                          wop==WOP_STRUCTGETU ? 0 : -1;
        Cell      *c    = xemit(x, xgcget(g->kind, sign, 0));
        c[1].ri.d = (u16)home;
        c[1].ri.a = s;
        c[1].ri.i = xgcend(g);
        xrelease(x, e);
        xpeak(x, home + (g->kind==GK_V128 ? 2 : 1));
        return;
    }
    case WOP_STRUCTSET: {
        FieldType *g = f + b;
        Operand   *r = xopd(x, 1);
        Operand   *v = xopd(x, 0);
        u16        s = xloc(x, r);
        u16        u = xloc(x, v);
        Cell      *c = xemit(x, xgcset(x, g, 0));
        c[1].ri.d = u;
        c[1].ri.a = s;
        c[1].ri.i = xgcend(g);
        xrelease(x, r);
        xrelease(x, v);
        return;
    }
    case WOP_ARRAYNEW: case WOP_ARRAYNEWDEFAULT:
    case WOP_ARRAYNEWDATA: case WOP_ARRAYNEWELEM: {
        b32      dflt = wop == WOP_ARRAYNEWDEFAULT;
        Operand *v    = dflt ? 0 : xopd(x, 1);  // the value or the offset
        Operand *n    = xopd(x, 0);
        i32      home = (v ? v : n)->slot;
        u16      vs   = v ? xloc(x, v) : 0;
        u16      ns   = xloc(x, n);
        i32      op   = IR_ARRAYNEWDATA;
        switch (wop) {
        case WOP_ARRAYNEW:
            op = f->kind==GK_V128 ? IR_ARRAYNEWV : IR_ARRAYNEW;
            break;
        case WOP_ARRAYNEWDEFAULT:   op = IR_ARRAYNEWD;      break;
        case WOP_ARRAYNEWELEM:      op = IR_ARRAYNEWELEM;   break;
        }
        Cell *c = xemit(x, op);
        c[1].r.d  = (u16)home;
        c[1].r.a  = vs;
        c[1].r.b  = ns;
        c[1].r.c  = (u16)xgclog2(f->kind);
        c[2].w.lo = a;
        c[2].w.hi = wop==WOP_ARRAYNEWDATA || wop==WOP_ARRAYNEWELEM ? b : 0;
        if (v) {
            xrelease(x, v);
        }
        xrelease(x, n);
        xpeak(x, home + 1);
        return;
    }
    case WOP_ARRAYGET: case WOP_ARRAYGETS: case WOP_ARRAYGETU: {
        Operand *r    = xopd(x, 1);
        Operand *i    = xopd(x, 0);
        i32      home = r->slot;
        u16      rs   = xloc(x, r);
        u16      is   = xloc(x, i);
        i32      sign = wop==WOP_ARRAYGETS ? 1 : wop==WOP_ARRAYGETU ? 0 : -1;
        Cell    *c    = xemit(x, xgcget(f->kind, sign, 1));
        c[1].r.d = (u16)home;
        c[1].r.a = rs;
        c[1].r.b = is;
        xrelease(x, r);
        xrelease(x, i);
        xpeak(x, home + (f->kind==GK_V128 ? 2 : 1));
        return;
    }
    case WOP_ARRAYSET: {
        Operand *r  = xopd(x, 2);
        Operand *i  = xopd(x, 1);
        Operand *v  = xopd(x, 0);
        u16      rs = xloc(x, r);
        u16      is = xloc(x, i);
        u16      vs = xloc(x, v);
        Cell    *c  = xemit(x, xgcset(x, f, 1));
        c[1].r.d = vs;
        c[1].r.a = rs;
        c[1].r.b = is;
        for (i32 k = 0; k < 3; k++) {
            xrelease(x, xopd(x, k));
        }
        return;
    }
    }

    // The bulk ops: their operands deepest first, as one span's roles
    i32 npop = 0;
    i32 op   = 0;
    switch (wop) {
    case WOP_ARRAYFILL:
        npop = 4;
        op   = f->kind==GK_V128 ? IR_ARRAYFILLV : IR_ARRAYFILL;
        break;
    case WOP_ARRAYCOPY:     npop = 5;  op = IR_ARRAYCOPY;      break;
    case WOP_ARRAYINITDATA: npop = 4;  op = IR_ARRAYINITDATA;  break;
    case WOP_ARRAYINITELEM: npop = 4;  op = IR_ARRAYINITELEM;  break;
    default:
        affirm(0);
        return;
    }
    u16 s[5] = {};
    for (i32 k = 0; k < npop; k++) {
        s[k] = xloc(x, xopd(x, npop-1-k));
    }
    Cell *c = xemit(x, op);
    switch (wop) {
    case WOP_ARRAYFILL:                     // array, i, value, n
        c[1].r.d  = s[2];
        c[1].r.a  = s[0];
        c[1].r.b  = s[1];
        c[1].r.c  = s[3];
        break;
    case WOP_ARRAYCOPY:                     // dst, d, src, s, n
        c[1].r.d  = s[0];
        c[1].r.a  = s[1];
        c[1].r.b  = s[2];
        c[1].r.c  = s[3];
        c[2].w.hi = s[4];
        break;
    default:                                // array, d, s, n
        c[1].r.d  = s[0];
        c[1].r.a  = s[1];
        c[1].r.b  = s[2];
        c[1].r.c  = s[3];
        c[2].w.hi = b;
    }
    c[2].w.lo = a;
    for (i32 k = 0; k < npop; k++) {
        xrelease(x, xopd(x, k));
    }
}


// Casts

// The abstract class of reference type t's heap type (CK_*).
static u32 xgcclass(ValType t)
{
    switch (t & 0xff) {
    case HT_EQ:     return CK_EQ;
    case HT_I31:    return CK_I31;
    case HT_STRUCT: return CK_STRUCT;
    case HT_ARRAY:  return CK_ARRAY;
    case HT_NONE: case HT_NOFUNC: case HT_NOEXTERN: case HT_NOEXN:
        return CK_BOTTOM;
    }
    return CK_TOP;                          // any, func, extern, exn
}

// A concrete target's depth immediate: its depth and final bit.
static u32 xgcdepth(Xlat *x, ValType t)
{
    DefType *d = x->m->types + vtindex(t);
    return d->depth | (d->final ? (u32)GC_CASTFINAL : 0);
}

// Does every non-null value of type from pass a cast to to? Then the
// cast elides to a null test at most (§11.8, review P7).
static b32 xgcfits(Xlat *x, ValType from, ValType to)
{
    u32 nn = ~(u32)VT_NULLABLE;
    return vtisref(from) && vtsub(x->m, from & nn, to & nn);
}

// ref.test and ref.cast (wop from the 0xFB rows) from the operand's type
// to the target's. An elided cast is the word where it is (ref.cast),
// or the constant 1 (ref.test) when null passes or cannot occur, else
// REFCAST or REFTEST with CK_TOP: a null test, which traps CAST for a
// ref.cast as the spec says.
static void xcast(Xlat *x, i32 wop, ValType from, ValType to)
{
    Xstate *t = x->t;
    if (t->dead) {
        return;
    }
    xpeak(x, x->top);
    xtick(x);
    Operand *e    = xopd(x, 0);
    i32      home = e->slot;
    b32      test = wop==WOP_REFTEST || wop==WOP_REFTESTNULL;
    b32      null = (to & VT_NULLABLE) != 0;
    b32      fits = xgcfits(x, from, to);
    xpeak(x, home + 1);
    if (fits && (null || !(from & VT_NULLABLE))) {
        if (!test) {                        // the same word, where it is
            x->out.kind  = e->kind;
            x->out.local = e->local;
            x->out.imm   = e->imm;
            return;
        }
        xrelease(x, e);
        if (x->plain) {
            xconstto(x, home, 1);
        } else {
            x->out.kind = E_CONST;
            x->out.imm  = 1;
        }
        return;
    }
    u16   s = xloc(x, e);
    Cell *c = 0;
    if (!fits && (to & 0xff)==VT_CONCRETE) {
        i32 op = test ? (null ? IR_REFTESTTN : IR_REFTESTT)
                      : (null ? IR_REFCASTTN : IR_REFCASTT);
        c = xemit(x, op);
        c[1].ri.i = vtindex(to);
        c[2].w.lo = xgcdepth(x, to);
    } else {
        c = xemit(x, test ? IR_REFTEST : IR_REFCAST);
        c[1].ri.i = (i32)((fits ? (u32)CK_TOP : xgcclass(to)) |
                          (null ? (u32)CK_NULL : 0));
    }
    c[1].ri.d = (u16)home;
    c[1].ri.a = s;
    xrelease(x, e);
}

// br_on_cast and br_on_cast_fail: the reference on top is the label's
// last value, and stays for the fall-through, retyped. Without values
// to move, BRONCAST(F) or, to a concrete type, BRONCAST(F)T, whose fall
// cost is r.c; else a REFTEST into the slot above the stack, then BRCM
// on it (taken on a pass) or BRNULL (on a failure), which move them. The
// frame has that slot either way: whether a lone value moves depends on
// aliases, and how deep a recursion gets must not. An elided test is
// CK_TOP's, with CK_NULL when null passes.
static void xbrcast(Xlat *x, i32 wop, Ctl *target, ValType from, ValType to)
{
    Xstate *t = x->t;
    if (t->dead) {
        return;
    }
    affirm(x->top+1 <= SWASHM_MAXFRAME);        // valid_gc.cpp checked
    xpeak(x, x->top + 1);
    xtickn(x, xcarried(x, target, 0));
    b32      fail = wop == WOP_BRONCASTFAIL;
    b32      null = (to & VT_NULLABLE) != 0;
    b32      fits = xgcfits(x, from, to);
    b32      conc = !fits && (to & 0xff)==VT_CONCRETE;
    u32      cls  = (fits ? (u32)CK_TOP : conc ? 0 : xgcclass(to)) |
                    (null ? (u32)CK_NULL : 0);
    Operand *ref  = xopd(x, 0);
    Xmove    mv   = xcarry(x, target, 0);
    u16      s    = xloc(x, ref);
    Site    *fall = 0;
    if (mv.n && mv.src!=mv.dst) {
        i32   tmp = x->top;
        Cell *c   = 0;
        if (conc) {
            c = xemit(x, null ? IR_REFTESTTN : IR_REFTESTT);
            c[1].ri.i = vtindex(to);
            c[2].w.lo = xgcdepth(x, to);
        } else {
            c = xemit(x, IR_REFTEST);
            c[1].ri.i = (i32)cls;
        }
        c[1].ri.d = (u16)tmp;
        c[1].ri.a = s;
        c = xemit(x, fail ? IR_BRNULL : IR_BRCM);
        c[1].r.d = mv.dst;
        c[1].r.a = mv.src;
        c[1].r.b = mv.n;
        c[1].r.c = (u16)tmp;
        xedge(x, c+3, target);
        fall = xsite(x, c+2, SITE_FUEL);
    } else {
        i32   op = conc ? (fail ? IR_BRONCASTFT : IR_BRONCASTT)
                        : (fail ? IR_BRONCASTF  : IR_BRONCAST);
        Cell *c  = xemit(x, op);
        c[1].r.a  = s;
        c[1].r.b  = (u16)cls;
        c[2].w.lo = conc ? (u32)vtindex(to) : 0;
        c[2].w.hi = conc ? xgcdepth(x, to) : 0;
        xedge(x, c+3, target);
        fall = xsite(x, c+1, SITE_FALL);
    }
    xclose(x);
    xopen(x, fall);
}
