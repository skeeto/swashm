// xlat.cpp: the translator: virtual stack, regions and costs, labels and
// patch chains, branches, calls, emitters (§6)
//
// M0's null translator. It obeys the hook contract in defs.cpp, so M1
// validates against it unchanged, but it emits nothing per instruction:
// every function translates to [TRAP SWASHM_TRAP_INTERNAL], with a valid
// frame and no fuel cost. It leaves every result E_TEMP and never reads
// an operand. xtick, xread and xemit, for xlat_simd.cpp, are stubs too.
// Owner: M2 xlat.
//
// This is free and unencumbered software released into the public domain.

// Slots taken by n values, v128 counted twice.
static i32 xslots(ValType *types, i32 n)
{
    i32 r = 0;
    for (i32 i = 0; i < n; i++) {
        r += vtwidth(types[i]);
    }
    return r;
}

static void xbegin(Xlat *x, Code *c, DefType *type, ValType *locals,
                   i32 nlocals)
{
    affirm(nlocals >= type->nparams);
    i32 p = xslots(type->vals, type->nparams);
    i32 r = xslots(type->vals + type->nparams, type->nresults);
    i32 l = xslots(locals + type->nparams, nlocals - type->nparams);
    if (p + (l>4 ? l : 4) > SWASHM_MAXFRAME || r > SWASHM_MAXFRAME) {
        failat(x->err, x->at, SWASHM_LIMIT, "function frame too large");
        return;
    }
    c->pslots = (u16)p;
    c->rslots = (u16)r;
    c->zfrom  = (u16)p;
    c->zcount = (u16)l;
}

static void xsimple(Xlat *, i32, i32, i32, ValType) {}
static void xlocal(Xlat *, i32, u32) {}
static void xglobal(Xlat *, i32, u32) {}
static void xconst(Xlat *, ValType, u64, u64) {}
static void xblock(Xlat *, Ctl *) {}
static void xelse(Xlat *, Ctl *) {}
static void xend(Xlat *, Ctl *) {}
static void xbr(Xlat *, i32, Ctl *) {}
static void xbrtable(Xlat *, Ctl **, i32) {}
static void xreturn(Xlat *) {}
static void xcall(Xlat *, i32, u32, u32) {}
static void xmem(Xlat *, i32, u32, u64) {}
static void xmisc(Xlat *, i32, u32, u32) {}

// For xlat_simd.cpp: count one instruction, the operand slot to read,
// and a new instruction to fill in. The stubs emit into the sink.
static void xtick(Xlat *) {}

static u16 xread(Xlat *x, i32 k)
{
    return x->opd[x->nopd-1-k].slot;
}

static Cell *xemit(Xlat *x, i32 irop)
{
    xset(x->sink, 0, (iz)sizeof(x->sink));
    x->sink[0].op = (u64)irop;
    return x->sink;
}

// Emit the body, [TRAP INTERNAL], at the front of perm, and finish the
// Code. The frame covers the parameters, the results and the locals,
// padded so that zfrom + 4 <= frameslots (§6.7).
static void xfinish(Xlat *x)
{
    Code *c  = x->code;
    Cell *ir = make<Cell>(x->perm, 2);
    if (!ir) {
        fail(x->err, SWASHM_OOM, "out of memory");
        return;
    }
    ir[0].op   = IR_TRAP;
    ir[1].w.lo = SWASHM_TRAP_INTERNAL;
    i32 frame = c->zfrom + (c->zcount>4 ? c->zcount : 4);
    frame = frame>c->rslots ? frame : c->rslots;
    c->ir         = ir;
    c->len        = 2;
    c->cost       = 0;
    c->frameslots = (u16)frame;
}
