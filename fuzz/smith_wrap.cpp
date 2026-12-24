// smith_wrap.cpp: i32s with something above them
//
// Included by smith.cpp after smith_shape.cpp. A slot that holds an i32 or
// an f32 has zeros in its upper half (I12), but not all the time: the
// translator leaves an i32.wrap_i64 out where every reader of the value
// takes the low half of its slot alone, and writes it out where the slot
// is kept or handed on whole (§6.4 rule 9). Only an i64 with something in
// its upper half shows whether it did, and only code that then looks at
// the whole slot. smith's other statements have such a wrap in 2 modules
// of 400. With SMITH_WRAPS in Module.features (bit 2 of the byte before
// the lead byte: smith.cpp's SMITH_LEADMORE), a module has, as well:
//   - i32.wrap_i64 of such an i64 (genbig: a local, a load, a
//     multiplication and the like) as a part of the expressions, wherever
//     an i32 is asked for, or an f32, by f32.reinterpret_i32; and i64s
//     that are extensions of it or of another i32 (genwrapped). A value
//     that goes somewhere whole, as an argument, a result or what a
//     branch carries, is such a wrap most of the time (genwrapval);
//   - the same after the masks that keep addresses, indexes and lengths
//     in bounds, their values as they were (gendirty);
//   - more locals of these types, the i64 ones set to such values at
//     entry (genwrapentry); more functions that return just an i32 or
//     f32; and some whose types differ by an i64 for an i32 or f32 at the
//     same slot (wraptype), so that one can tail call another with every
//     argument in place (genwraptail);
//   - statements in which wraps go through a local, a global, select, a
//     call, a return and a caught exception; go into a block, an if or a
//     loop as its params, and leave it by falling out, br, br_if and
//     br_table, alone or with others, from where they land or not
//     (genwrapcarry); and wait on the stack while the local that they are
//     in changes (genwrapwait).
// What comes out is looked at with i64.extend_i32_u, which emits nothing
// where the translator takes the zeros for granted: so what is above the
// i32 gets into the sum in global 0 (genseeslot), as it does not in plain
// mode, which writes out every wrap. smith's host functions check the
// slots of their arguments (cleanslots), fuzz_api those of raw results.
//
// Without WRAPS nothing here consumes input or emits anything.
// Owner: the review of 2026-12-23.
//
// This is free and unencumbered software released into the public domain.

// The census (smith.cpp's -g): Module.wraps counts each as it is made
enum {
    WR_I32, WR_F32, WR_I64, WR_MASKED, WR_PARAM, WR_FALL, WR_BR, WR_BRIF,
    WR_BRTABLE, WR_ARMS, WR_LOOP, WR_IN, WR_SET, WR_TEE, WR_WAIT, WR_SELECT,
    WR_CALL, WR_RETURN, WR_THROW, WR_TAIL, WR_GLOBAL, NWRAPCENSUS,
};
static_assert((i32)NWRAPCENSUS == (i32)MAXWRAPS);

[[maybe_unused]]
static char const *wrapcensusname(i32 i)
{
    static char const *names[NWRAPCENSUS] = {
        "i32s that are wraps", "f32s that are wraps",
        "extensions of an i32", "masked i32s with junk above",
        "params' slots looked at", "wraps that fall out of a block",
        "wraps out of a block by br", "wraps out of a block by br_if",
        "wraps out of a block by br_table", "wraps out of both arms",
        "wraps round a loop", "wraps that go into a block, if or loop",
        "local.sets of a wrap", "local.tees of a wrap",
        "wraps that wait on the stack", "selects of wraps",
        "calls with wraps, looked at", "returns of wraps",
        "wraps thrown and caught", "tail calls that cut a local in place",
        "global.sets of a wrap",
    };
    return names[i];
}


// Types

static b32 ishalf(u8 t)
{
    return t==T_I32 || t==T_F32;
}

static u8 halftype(Src *s)
{
    return chance(s, 30) ? T_F32 : T_I32;
}

// A local's type: more of those that wraps go between
static u8 wraplocal(Module *m, Src *s, u8 t)
{
    static u8 types[] = {T_I64, T_I32, T_I64, T_F32};
    if (!(m->features & SMITH_WRAPS) || !chance(s, 40)) {
        return t;
    }
    return types[choose(s, countof(types))];
}

// Defined function i's type: now and then an earlier one's, with an i64
// where that takes an i32 or f32, or the other way round, and its results
// as they are; or t, maybe with an i32 or f32 for its only result
static Type wraptype(Module *m, Src *s, Type t, i32 i)
{
    if (!(m->features & SMITH_WRAPS) || !chance(s, 50)) {
        return t;
    }
    if (i && chance(s, 60)) {
        t = m->types[m->funcs[choose(s, i)].type];
    } else if (chance(s, 50)) {
        t.nr   = 1;
        t.r[0] = halftype(s);
    }
    i32 n = 0;
    for (i32 k = 0; k < t.np; k++) {
        if (t.p[k]==T_I64 && chance(s, 80)) {
            t.p[k] = halftype(s);
            n++;
        } else if (ishalf(t.p[k]) && chance(s, 60)) {
            t.p[k] = T_I64;
            n++;
        }
    }
    if (!n && t.np<MAXPARAMS) {
        t.p[t.np++] = chance(s, 50) ? (u8)T_I64 : halftype(s);
    }
    return t;
}


// Expressions

// An i64 constant with something in its upper half, and in the lower
// often what tells a test of one half from a test of both
static i64 bigconst(Src *s)
{
    static u32 highs[] = {1, 0xffffffff, 0x80000000, 0x7fffffff, 0x9e3779b9};
    static u32 lows[]  = {0, 1, 0, 0xffffffff, 0x80000000, 2};
    i32 h  = choose(s, countof(highs) + 1);
    u32 hi = h<countof(highs) ? highs[h] : (u32)takebits(s, 4);
    i32 l  = choose(s, countof(lows) + 4);
    u32 lo = l<countof(lows) ? lows[l] : l&1 ? (u32)choose(s, 256)
                                             : (u32)takebits(s, 4);
    return (i64)((u64)hi<<32 | lo);
}

static void gensetbig(Gen *g, i32 l)
{
    emit(g, 0x42, 0, 0, bigconst(g->s));
    emit(g, 0x21, l);
}

// An i64 with something in its upper half, mostly: a local as it is, which
// the wrap then leaves where it is, a computation or a load, whose result
// is in a slot of the stack, or a global
static void genbig(Gen *g, i32 d)
{
    static u8 ops[] = {0x7e, 0x7c, 0x7d, 0x84, 0x85, 0x86, 0x87, 0x8a};
    Module *m = g->m;
    Src    *s = g->s;
    i32     k = choose(s, 10);
    i32     l = k ? picklocal(g, T_I64) : -1;
    if (k<6 && l>=0) {
        emit(g, 0x20, l);
        push(g, T_I64);
        return;
    } else if (k==8 && m->hasmem && m->memmin) {
        u8  t  = (m->features & SMITH_M7) ? memat(m, 0) : (u8)T_I32;
        i32 at = 8*choose(s, 4);
        emit(g, t==T_I64 ? 0x42 : 0x41);
        emit(g, 0x42, 0, 0, bigconst(s));
        emit(g, 0x37, choose(s, 4), 0, at);
        emit(g, t==T_I64 ? 0x42 : 0x41);
        emit(g, 0x29, choose(s, 4), 0, at);
        push(g, T_I64);
        return;
    }
    i32 gl = k==9 ? pickglobal(g, T_I64, 0) : -1;
    if (gl >= 0) {
        emit(g, 0x23, gl);
        push(g, T_I64);
    } else if (d>0 && k==7) {
        genexpr(g, T_I64, d-1);
    } else if (l >= 0) {
        emit(g, 0x20, l);
        push(g, T_I64);
    } else {
        emit(g, 0x42, 0, 0, bigconst(s));
        push(g, T_I64);
    }
    emit(g, 0x42, 0, 0, chance(s, 25) ? 1 + choose(s, 63) : bigconst(s));
    emit(g, ops[choose(s, countof(ops))]);
}

// An i32 from the low half of such an i64
static void genlow(Gen *g, i32 d)
{
    genbig(g, d);
    emit(g, 0xa7);
    pop(g, T_I64);
    push(g, T_I32);
}

// The i32 on top of the stack, as it is, with something above it
static void genjunkabove(Gen *g)
{
    static u8 ops[] = {0x84, 0x85, 0x7c, 0x7d};
    emit(g, 0xad);
    emit(g, 0x42, 0, 0, (i64)((u64)bigconst(g->s) >> 32 << 32));
    emit(g, ops[choose(g->s, countof(ops))]);
    emit(g, 0xa7);
}

// An i32 or f32 by way of a wrap
static void genwrap(Gen *g, u8 t, i32 d)
{
    if (d>0 && chance(g->s, 30)) {
        genexpr(g, T_I32, d-1);
        genjunkabove(g);
    } else {
        genlow(g, d);
    }
    g->m->wraps[t==T_F32 ? WR_F32 : WR_I32]++;
    if (t == T_F32) {
        emit(g, 0xbe);
        pop(g, T_I32);
        push(g, T_F32);
    }
}

// Whether there may be more wraps
static b32 wrapsok(Gen *g)
{
    return (g->m->features & SMITH_WRAPS) && g->left>0 && g->sp<MAXSTACK-32;
}

// genexpr's: an expression of type t by way of a wrap, or false
static b32 genwrapped(Gen *g, u8 t, i32 d)
{
    if (!wrapsok(g) || !(ishalf(t) || t==T_I64) ||
        !chance(g->s, t==T_I64 ? 12 : 30)) {
        return 0;
    }
    if (t != T_I64) {
        genwrap(g, t, d);
        return 1;
    } else if (d>0 && chance(g->s, 50)) {
        genexpr(g, T_I32, d-1);     // any i32: what else is above it?
    } else {
        genwrap(g, T_I32, d);
    }
    emit(g, chance(g->s, 30) ? 0xac : 0xad);
    pop(g, T_I32);
    push(g, T_I64);
    g->m->wraps[WR_I64]++;
    return 1;
}

// A value of type t that goes somewhere whole: like genexpr's to a depth
// of d-1, but an i32 or f32 is a wrap most of the time
static void genwrapval(Gen *g, u8 t, i32 d)
{
    if (wrapsok(g) && ishalf(t) && chance(g->s, 75)) {
        genwrap(g, t, d-1);
    } else {
        genexpr(g, t, d-1);
    }
}

// genmask's: the i32 that it made, with something above it again
static void gendirty(Gen *g)
{
    if (wrapsok(g) && chance(g->s, 50)) {
        genjunkabove(g);
        g->m->wraps[WR_MASKED]++;
    }
}


// Statements

// Fold the i64 on top of the stack, or the whole slot of the i32 or f32,
// into the sum in global 0, an i64 (genmodule)
static void genseeslot(Gen *g)
{
    u8 t = g->stack[g->sp-1];
    if (t == T_F32) {
        emit(g, 0xbc);
    }
    if (t != T_I64) {
        emit(g, 0xad);
    }
    emit(g, 0x23, 0);
    emit(g, 0x42, 0, 0, 31);
    emit(g, 0x7e);
    emit(g, 0x7c);
    emit(g, 0x24, 0);
    pop(g, t);
}

// Do that for all the values above base, and drop the others
static void genseeall(Gen *g, i32 base)
{
    while (g->sp > base) {
        u8 t = g->stack[g->sp-1];
        if (ishalf(t) || t==T_I64) {
            genseeslot(g);
        } else {
            emit(g, 0x1a);
            pop(g, t);
        }
    }
}

// genusetop's: do that for the i32 or f32 on top of the stack, or false
static b32 genseetop(Gen *g)
{
    if (!wrapsok(g) || !ishalf(g->stack[g->sp-1]) || !chance(g->s, 50)) {
        return 0;
    }
    genseeslot(g);
    return 1;
}

// Values that leave a block, an if's arms or a loop, one way each, and
// are looked at where they land; for some, others that go in as params
static void genwrapcarry(Gen *g, i32 d)
{
    Module *m = g->m;
    Src    *s = g->s;
    Func   *f = g->f;
    if (g->nctl>=MAXDEPTH-3 || g->sp>=MAXSTACK-32 ||
        f->nlabels>MAXLABELS-8) {
        return;
    }
    Type bt = {};
    bt.nr = 1 + choose(s, 3);
    for (i32 i = 0; i < bt.nr; i++) {
        bt.r[i] = chance(s, 25) ? valtype(m, s) : halftype(s);
    }
    i32   how  = WR_FALL + choose(s, 6);
    b32   deep = chance(s, 50);         // a br out of two blocks
    b32   move = chance(s, 50);         // from other slots than they land in
    b32   in   = how==WR_LOOP ||        // others go in, as params
                 (move && (how==WR_FALL || how==WR_ARMS));
    Types ts   = {bt.r, bt.nr};
    i32   base = g->sp;
    Type  ft   = bt;                    // the frame's type
    if (in) {
        ft.np = bt.nr;
        ft.nr = how==WR_LOOP ? 0 : bt.nr;
        __builtin_memcpy(ft.p, bt.r, sizeof(bt.r));
    }
    if (!blocktypeok(m, &ft)) {
        return;                         // the type table is full
    }
    if (in) {
        genvalues(g, ts, d);
        m->wraps[WR_IN]++;
    }
    switch (how) {
    case WR_FALL:
        openframe(g, K_BLOCK, ft, 0);
        genseeall(g, base);
        genvalues(g, ts, d);
        break;
    case WR_BR:
        openframe(g, K_BLOCK, bt, 0);
        if (deep) {
            openframe(g, K_BLOCK, Type{}, 0);
        }
        if (move) {
            genexpr(g, valtype(m, s), d-1);
        }
        genvalues(g, ts, d);
        emit(g, 0x0c, deep);
        g->ctl[g->nctl-1-deep].targeted = 1;
        terminate(g);
        if (deep) {
            closeframe(g);
            emit(g, 0x00);
            terminate(g);
        }
        break;
    case WR_BRIF:
        openframe(g, K_BLOCK, bt, 0);
        if (move) {
            genexpr(g, valtype(m, s), d-1);
        }
        genvalues(g, ts, d);
        genwrapval(g, T_I32, d);
        emit(g, 0x0d, 0);
        pop(g, T_I32);
        top(g)->targeted = 1;
        putmark(g, newmark(g, 1));
        if (move || deep) {             // others fall out, or the same
            while (g->sp > base) {
                emit(g, 0x1a);
                g->sp--;
            }
            genvalues(g, ts, d);
        }
        break;
    case WR_BRTABLE: {
        i32 n  = choose(s, 4);
        i32 at = f->nlabels;
        openframe(g, K_BLOCK, bt, 0);
        openframe(g, K_BLOCK, bt, 0);
        for (i32 i = 0; i <= n; i++) {
            i32 to = choose(s, 2);
            f->labels[f->nlabels++] = to;
            g->ctl[g->nctl-1-to].targeted = 1;
        }
        if (move) {
            genexpr(g, valtype(m, s), d-1);
        }
        genvalues(g, ts, d);
        genindex(g, d);
        emit(g, 0x0e, n, 0, at);
        terminate(g);
        closeframe(g);
    } break;
    case WR_ARMS:
        genwrapval(g, T_I32, d);
        openframe(g, K_IF, ft, 1);
        genseeall(g, base);
        genvalues(g, ts, d);
        elsearm(g);
        genseeall(g, base);
        genvalues(g, ts, d);
        break;
    case WR_LOOP:
        openframe(g, K_LOOP, ft, 0);
        genseeall(g, base);
        if (top(g)->counter >= 0) {
            genbackedge(g, 0, chance(s, 70), d);
        }
        genseeall(g, base);
        break;
    }
    closeframe(g);
    genseeall(g, base);
    m->wraps[how]++;
}

// Through a local. This and the others below return false if the module
// or the function has nothing for them, and then make nothing.
static b32 genwraplocal(Gen *g, i32 d)
{
    Src *s = g->s;
    u8   t = halftype(s);
    i32  l = picklocal(g, t);
    if (l < 0) {
        return 0;
    }
    genwrapval(g, t, d);
    b32 tee = chance(s, 50);
    if (tee) {
        emit(g, 0x22, l);
        if (chance(s, 50)) {
            genseeslot(g);
        }                               // else left for what follows
    } else {
        emit(g, 0x21, l);
        pop(g, t);
    }
    i32 big = picklocal(g, T_I64);
    if (big>=0 && chance(s, 50)) {
        gensetbig(g, big);              // where it came from, maybe
    }
    emit(g, 0x20, l);
    push(g, t);
    genseeslot(g);
    g->m->wraps[tee ? WR_TEE : WR_SET]++;
    return 1;
}

// One to three wraps of locals that wait on the stack, while one of the
// locals is set, in a branch or not, or something else runs
static b32 genwrapwait(Gen *g, i32 d)
{
    Src *s    = g->s;
    i32  l    = picklocal(g, T_I64);
    i32  base = g->sp;
    if (l<0 || g->nctl>=MAXDEPTH-2 || g->sp>=MAXSTACK-32) {
        return 0;
    }
    for (i32 n = choose(s, 3); n >= 0; n--) {
        emit(g, 0x20, n ? picklocal(g, T_I64) : l);
        emit(g, 0xa7);
        u8 t = halftype(s);
        if (t == T_F32) {
            emit(g, 0xbe);
        }
        push(g, t);
    }
    switch (choose(s, 6)) {
    default:
        gensetbig(g, l);
        break;
    case 2:
        genexpr(g, T_I64, d-1);
        emit(g, 0x22, l);
        genseeslot(g);
        break;
    case 3:
        genwrapval(g, T_I32, d);
        openframe(g, K_IF, Type{}, 0);
        gensetbig(g, l);
        closeframe(g);
        break;
    case 4:
        genquietcall(g, d, 1);
        break;
    case 5:
        if (d > 0) {
            structured(g, K_BLOCK, Type{}, d-1);
        }
    }
    if (chance(s, 75)) {                // else left for what follows
        genseeall(g, base);
    }
    g->m->wraps[WR_WAIT]++;
    return 1;
}

static b32 genwrapselect(Gen *g, i32 d)
{
    u8 t = halftype(g->s);
    genwrapval(g, t, d);
    genwrapval(g, t, d);
    genwrapval(g, T_I32, d);
    emit(g, chance(g->s, 30) ? 0x1c : 0x1b, t);
    pop(g, T_I32);
    pop(g, t);
    genseeslot(g);
    g->m->wraps[WR_SELECT]++;
    return 1;
}

// Whether any of the types is an i32 or f32
static b32 anyhalf(u8 *t, i32 n)
{
    b32 r = 0;
    for (i32 i = 0; i < n; i++) {
        r |= ishalf(t[i]);
    }
    return r;
}

// A call, and its results looked at: of a function of the module that
// returns an i32 or f32, or one that takes one, a host's included
static b32 genwrapcall(Gen *g, i32 d)
{
    Module *m = g->m;
    i32     cand[(i32)MAXIMPORTS + MAXFUNCS];
    i32     n = 0;
    b32     r = chance(g->s, 60);
    for (i32 i = r ? m->nhosts : 0; i < nallfuncs(m); i++) {
        Type *ft = functype(m, i);
        if (r ? anyhalf(ft->r, ft->nr) : anyhalf(ft->p, ft->np)) {
            cand[n++] = i;
        }
    }
    if (!n) {
        return 0;
    }
    i32   fi   = cand[choose(g->s, n)];
    i32   base = g->sp;
    Type *ft   = functype(m, fi);
    genargs(g, ft, d);
    if ((m->features & SMITH_FUNCREFS) && fi>=m->nhosts &&
        chance(g->s, 25)) {
        emit(g, 0xd2, fi);
        emit(g, 0x14, m->funcs[fi - m->nhosts].type);
    } else {
        emit(g, 0x10, fi);
    }
    popargs(g, ft);
    pushresults(g, ft);
    genseeall(g, base);
    m->wraps[WR_CALL]++;
    return 1;
}

// An if whose condition is one bit of the sum, so that what follows it
// runs too, some of the time
static void genwrapif(Gen *g)
{
    emit(g, 0x23, 0);
    emit(g, 0x42, 0, 0, choose(g->s, 64));
    emit(g, 0x88);
    emit(g, 0xa7);
    emit(g, 0x41, 0, 0, 1);
    emit(g, 0x71);
    push(g, T_I32);
    openframe(g, K_IF, Type{}, 0);
}

// The function's results by return, or by br to its label, under an if
static b32 genwrapreturn(Gen *g, i32 d)
{
    if (!anyhalf(g->ft->r, g->ft->nr) || g->nctl>=MAXDEPTH-1) {
        return 0;
    }
    genwrapif(g);
    genvalues(g, labeltypes(g->ctl), d);
    if (chance(g->s, 50)) {
        emit(g, 0x0f);
    } else {
        emit(g, 0x0c, g->nctl-1);
        g->ctl[0].targeted = 1;
    }
    terminate(g);
    closeframe(g);
    g->m->wraps[WR_RETURN]++;
    return 1;
}

// An exception that takes an i32 or f32, caught where it is thrown
static b32 genwrapthrow(Gen *g, i32 d)
{
    Module *m = g->m;
    i32     cand[MAXTAGS];
    i32     n = 0;
    for (i32 x = 0; x < m->ntags; x++) {
        Type *tt = tagtype(m, x);
        if (anyhalf(tt->p, tt->np)) cand[n++] = x;
    }
    if (!n || g->nctl>=MAXDEPTH-2 || g->sp>=MAXSTACK-32) {
        return 0;
    }
    Clause c    = {CL_CATCH, cand[choose(g->s, n)], 0};
    Type   bt   = {};
    i32    base = g->sp;
    if (!payload(m, &c, &bt) || !blocktypeok(m, &bt)) {
        return 0;
    }
    openframe(g, K_BLOCK, bt, 0);
    opentry(g, Type{}, &c, 1);
    genthrowof(g, c.tag, d);
    closeframe(g);
    emit(g, 0x00);
    terminate(g);
    closeframe(g);
    genseeall(g, base);
    m->wraps[WR_THROW]++;
    return 1;
}

// return_call or return_call_ref to a function whose params are all at
// the slots of locals of their types, but for an i64 or more of which it
// takes the low half: nothing has to move, but that has to be cut. Under
// an if too.
static b32 genwraptail(Gen *g)
{
    Module *m = g->m;
    Src    *s = g->s;
    if (!(m->features & SMITH_TAILCALL) || g->nctl>=MAXDEPTH-1 ||
        g->sp>=MAXSTACK-32) {
        return 0;
    }
    i32 at[2*MAXPARAMS];                // by slot, the local there, or -1
    for (i32 k = 0; k < countof(at); k++) {
        at[k] = -1;
    }
    for (i32 i = 0, k = 0; i<g->nuser && k<countof(at); i++) {
        at[k] = g->unset>>i & 1 ? -1 : i;
        k += slots(localtype(g, i));
    }
    i32 cand[MAXFUNCS];
    i32 n = 0;
    for (i32 i = 0; i < m->nfuncs; i++) {
        Type *ft  = functype(m, m->nhosts+i);
        b32   fit = sameresults(ft, g->ft);
        b32   cut = 0;
        for (i32 j = 0, k = 0; j<ft->np && fit; j++) {
            u8 t = ft->p[j];
            u8 l = at[k]<0 ? (u8)0 : localtype(g, at[k]);
            cut |= ishalf(t) && l==T_I64;
            fit  = l==t || (ishalf(t) && l==T_I64) || (ishalf(l) && t==T_I64);
            k   += slots(t);
        }
        if (cut && fit) cand[n++] = i;
    }
    if (!n) {
        return 0;
    }
    i32   to = cand[choose(s, n)];
    Type *ft = functype(m, m->nhosts+to);
    genwrapif(g);
    for (i32 j = 0, k = 0; j < ft->np; j++) {
        u8 t = ft->p[j];
        u8 l = localtype(g, at[k]);
        emit(g, 0x20, at[k]);
        if (l == T_F32 && t==T_I64) {
            emit(g, 0xbc);
        }
        if (l != t) {
            emit(g, l==T_I64 ? 0xa7 : 0xad);
        }
        if (l==T_I64 && t==T_F32) {
            emit(g, 0xbe);
        }
        push(g, t);
        k += slots(t);
    }
    if ((m->features & SMITH_FUNCREFS) && chance(s, 25)) {
        emit(g, 0xd2, m->nhosts + to);
        emit(g, 0x15, m->funcs[to].type);
    } else {
        emit(g, 0x12, m->nhosts + to);
    }
    popargs(g, ft);
    terminate(g);
    closeframe(g);
    m->wraps[WR_TAIL]++;
    return 1;
}

static b32 genwrapglobal(Gen *g, i32 d)
{
    u8  t  = halftype(g->s);
    i32 gl = pickglobal(g, t, 1);
    if (gl < 0) {
        return 0;
    }
    genwrapval(g, t, d);
    emit(g, 0x24, gl);
    pop(g, t);
    emit(g, 0x23, gl);
    push(g, t);
    genseeslot(g);
    g->m->wraps[WR_GLOBAL]++;
    return 1;
}

// dropresults': look at the results that a call of type t left on top of
// the stack, or false
static b32 genseeresults(Gen *g, Type *t)
{
    if (!wrapsok(g) || !anyhalf(t->r, t->nr) || !chance(g->s, 50)) {
        return 0;
    }
    genseeall(g, g->sp - t->nr);
    return 1;
}

// At entry: look at the slots of the i32 and f32 params, and set i64
// locals, which start as zero, to something that a wrap cuts. Then maybe
// leave, by one of the ways that only few functions have.
static void genwrapentry(Gen *g)
{
    if (!wrapsok(g) || top(g)->dead) {
        return;
    }
    for (i32 i = 0; i < g->ft->np; i++) {
        u8 t = g->ft->p[i];
        if (ishalf(t) && chance(g->s, 75)) {
            emit(g, 0x20, i);
            push(g, t);
            genseeslot(g);
            g->m->wraps[WR_PARAM]++;
        }
    }
    for (i32 i = 0; i < g->nuser; i++) {
        if (localtype(g, i)==T_I64 && chance(g->s, i<g->ft->np ? 25 : 75)) {
            gensetbig(g, i);
        }
    }
    if (chance(g->s, 40) && !genwraptail(g)) {
        genwrapreturn(g, 2);
    }
}

// One of these, or where that has nothing to work with, a block. Two
// functions that fit for a tail call are rare, so one is likely then.
static void genwrapstmt(Gen *g, i32 d)
{
    b32 made = 0;
    switch (choose(g->s, 22)) {
    case 6: case 7:
        made = genwraplocal(g, d);
        break;
    case 8: case 9:
        made = genwrapwait(g, d);
        break;
    case 10:
        made = genwrapselect(g, d);
        break;
    case 11: case 12: case 13:
        made = genwrapcall(g, d);
        break;
    case 14: case 15:
        made = genwrapreturn(g, d);
        break;
    case 16: case 17:
        made = genwrapthrow(g, d);
        break;
    case 18: case 19: case 20:
        made = genwraptail(g);
        break;
    case 21:
        made = genwrapglobal(g, d);
    }
    if (!made) {
        genwrapcarry(g, d);
    }
}
