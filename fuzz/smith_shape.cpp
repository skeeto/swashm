// smith_shape.cpp: code that emits little, and types that name nothing
//
// Included by smith.cpp after smith_rec.cpp. The translator keeps a
// local.get as an alias, a constant pending, and fuses a branch into what
// came just before it (§6.4, §6.10). What it must then get right, and
// once did not, is code that emits nothing between two things that do.
// smith's other statements seldom make any: each is an expression that
// something takes at once. With SMITH_SHAPES in Module.features (bit 1 of
// the byte before the lead byte: smith.cpp's SMITH_LEADMORE), a module
// has, as well:
//   - a br that moves nothing, right after references were read from their
//     locals, which it leaves on the stack below its block, or drops with
//     the frame it leaves (genquiet): out of a block of its own or to a
//     label that takes nothing, with instructions that emit nothing
//     before it, in slots that numbers or dead objects' words have just
//     been in, and often at the return cell of a call, below which
//     another reference may have waited; or, right before the br, a
//     local set to a reference that only the stack had (genquietset);
//   - a call whose results are an i32 with references above or below it:
//     those dropped, which emits nothing either, and the i32 tested by
//     every kind of compare that a br_if fuses with, or set to a local
//     before a br (gencallbr). Some functions have such types
//     (shapetype);
//   - nullexnref, nullref, nullexternref and nullfuncref, wherever
//     valtype is asked for a type, and more often as locals, next to
//     locals of the types above them (shapelocal). Their values are null,
//     which the translator knows to be no reference to trace;
//   - values of a subtype where a reference is asked for: local.get of a
//     local of a subtype (gensub); local.tee to one, or of one's value,
//     where numbers have just been (gentee); and a br_if to a label of
//     the supertype, after which the value on the stack has that type,
//     though it is where it was, then local.tee'd as such (genretype);
//   - with tail calls, return_call and return_call_ref to the function
//     itself, or another of its type, its params mostly passed as they
//     are, in place (genselftail).
// smith's stack has the type asked for, a supertype of the value's, which
// validation allows. The call budget bounds the tail calls. What these
// leave is often looked at (gensee), into global 0, so that a wrong word
// changes a result; and a function that gencallbr calls allocates enough
// to collect while its caller waits (genshapeentry).
//
// Without SHAPES nothing here consumes input or emits anything.
// Owner: the review of 2026-12-23.
//
// This is free and unencumbered software released into the public domain.

// The census (smith.cpp's -g): Module.shapes counts each as it is made
enum {
    SH_NULLEXN, SH_NULLREF, SH_NULLEXTERN, SH_NULLFUNC, SH_SUB, SH_TEE,
    SH_RETYPE, SH_QUIET, SH_QUIETOUT, SH_QUIETSET, SH_CALLCMP, SH_CALLCOPY,
    SH_SELFTAIL, SH_BURN, NSHAPECENSUS,
};
static_assert((i32)NSHAPECENSUS == (i32)MAXSHAPES);

[[maybe_unused]]
static char const *shapecensusname(i32 i)
{
    static char const *names[NSHAPECENSUS] = {
        "nullexnref locals", "nullref locals", "nullexternref locals",
        "nullfuncref locals", "local.gets of a subtype",
        "local.tees of or to a subtype", "br_ifs that retype a value",
        "brs out of a block that emits nothing",
        "brs that leave references behind",
        "brs right after a set of a new reference",
        "compares of a call's result under references",
        "copies of one before a br", "self tail calls in place",
        "functions that collect at once",
    };
    return names[i];
}


// Types

// One of the bottom types that the module's features have, or 0
static u8 nulltype(Module *m, Src *s)
{
    u8  types[4];
    i32 n = 0;
    if (m->features & SMITH_EXCEPTIONS) {
        types[n++] = T_NULLEXN;
        types[n++] = T_NULLEXN;
    }
    if (m->features & SMITH_GC)       types[n++] = T_NULLREF;
    if (m->features & SMITH_FUNCREFS) {
        types[n++] = chance(s, 50) ? T_NULLEXTERN : T_NULLFUNC;
    }
    return n ? types[choose(s, n)] : (u8)0;
}

// The top type over a bottom one
static u8 topof(u8 t)
{
    switch (t) {
    case T_NULLEXN:    return T_EXNREF;
    case T_NULLREF:    return T_ANYREF;
    case T_NULLEXTERN: return T_EXTERNREF;
    }
    return T_FUNCREF;
}

// A local's type: now and then a bottom type, or the one above it, more
// so after the other of the two (prev), so that a function has both
static u8 shapelocal(Module *m, Src *s, u8 t, u8 prev)
{
    if (!(m->features & SMITH_SHAPES) || !chance(s, 45)) {
        return t;
    }
    u8 b = nulltype(m, s);
    if (!b) {
        return t;
    }
    b32 top = chance(s, 50);
    if (isnulltype(prev) && chance(s, 70)) {
        b   = prev;
        top = 1;
    } else if (prev==topof(b) && chance(s, 50)) {
        top = 0;
    }
    m->shapes[SH_NULLEXN]    += !top && b==T_NULLEXN;
    m->shapes[SH_NULLREF]    += !top && b==T_NULLREF;
    m->shapes[SH_NULLEXTERN] += !top && b==T_NULLEXTERN;
    m->shapes[SH_NULLFUNC]   += !top && b==T_NULLFUNC;
    return top ? topof(b) : b;
}

// A function's type: now and then the results gencallbr looks for, an
// i32 and one or two references, traced ones where there are any
static Type shapetype(Module *m, Src *s, Type t)
{
    if (!(m->features & SMITH_SHAPES) || !chance(s, 45)) {
        return t;
    }
    u8 refs[3];
    t.nr = 2 + choose(s, 2);
    for (i32 i = 0; i < countof(refs); i++) {
        b32 exn = !!(m->features & SMITH_EXCEPTIONS);
        b32 gc  = !!(m->features & SMITH_GC);
        refs[i] = gc && (!exn || chance(s, 60)) ?
                  (m->nrec ? recref(m, s) : gcabstract(s)) :
                  exn ? (u8)T_EXNREF : (u8)T_EXTERNREF;
    }
    i32 at = choose(s, t.nr - chance(s, 70));   // mostly not the last
    for (i32 i = 0; i < t.nr; i++) {
        t.r[i] = i==at ? (u8)T_I32 : refs[i];
    }
    return t;
}

// An array type whose elements are numbers, or -1: gengctypes sees to it
// that there is one
static i32 burntype(Module *m)
{
    for (i32 h = 0; (m->features & SMITH_GC) && h < m->ngc; h++) {
        if (m->gctypes[h].array && !isref(unpacked(m->gctypes[h].f[0]))) {
            return h;
        }
    }
    return -1;
}

// The i32 among the results of a type, all others references, or -1
static i32 lonei32(Type *t)
{
    i32 at = -1;
    for (i32 i = 0; i < t->nr; i++) {
        if (t->r[i]==T_I32 && at<0) {
            at = i;
        } else if (!isref(t->r[i])) {
            return -1;
        }
    }
    return t->nr>1 ? at : -1;
}

// Whether a reference of type a is one of type b
static b32 refsub(Module *m, u8 a, u8 b)
{
    if (!isref(a) || !isref(b) || (nonnull(b) && !nonnull(a))) {
        return 0;
    } else if (a==b || (isnulltype(a) && topof(a)==b)) {
        return 1;
    }
    switch (a) {
    case T_NULLREF:  return isgc(b);
    case T_NULLFUNC: return isconcrete(b);
    }
    if (isgc(a) && isgc(b)) {
        return heapsub(m, a, b);
    } else if (isfuncfamily(a) && isfuncfamily(b)) {
        return !isconcrete(b) || (isconcrete(a) &&
                                  declsub(m, heapidx(a), heapidx(b)));
    }
    return 0;
}

// The locals of a strict subtype of reference type t, into cand
static i32 subs(Gen *g, u8 t, i32 *cand)
{
    i32 n = 0;
    for (i32 i = 0; i < g->nuser; i++) {
        u8 l = localtype(g, i);
        if (l!=t && !(g->unset>>i & 1) && refsub(g->m, l, t)) cand[n++] = i;
    }
    return n;
}

// One of them, or -1
static i32 picksub(Gen *g, u8 t)
{
    i32 cand[MAXPARAMS+MAXLOCALS];
    i32 n = subs(g, t, cand);
    return n ? cand[choose(g->s, n)] : -1;
}


// Expressions

// genleaf's: a local.get of a subtype's local, or false
static b32 gensub(Gen *g, u8 t)
{
    if (!(g->m->features & SMITH_SHAPES) || !isref(t) || !chance(g->s, 35)) {
        return 0;
    }
    i32 l = picksub(g, t);
    if (l < 0) {
        return 0;
    }
    emit(g, 0x20, l);
    push(g, t);
    g->m->shapes[SH_SUB]++;
    return 1;
}

// genexpr's X_TEE to a local of a subtype of t, or false
static b32 genteesub(Gen *g, u8 t, i32 d)
{
    if (!(g->m->features & SMITH_SHAPES) || !isref(t) || !chance(g->s, 40)) {
        return 0;
    }
    i32 l = picksub(g, t);
    if (l < 0) {
        return 0;
    }
    u8 lt = localtype(g, l);
    genexpr(g, lt, d-1);
    emit(g, 0x22, l);
    pop(g, lt);
    push(g, t);
    g->m->shapes[SH_TEE]++;
    return 1;
}

// An expression of reference type t from a value of a subtype, which a
// br_if to a label that takes a t makes a t where it stands
static void genretype(Gen *g, u8 t, i32 d)
{
    Type bt = {};
    bt.nr   = 1;
    bt.r[0] = t;
    i32 l = picksub(g, t);
    if (l<0 || g->nctl>=MAXDEPTH-1 || !blocktypeok(g->m, &bt)) {
        genleaf(g, t);
        return;
    }
    openframe(g, K_BLOCK, bt, 0);
    emit(g, 0x20, l);
    push(g, t);
    genexpr(g, T_I32, d-1);
    emit(g, 0x0d, 0);
    pop(g, T_I32);
    top(g)->targeted = 1;
    putmark(g, newmark(g, 1));
    l = picklocal(g, t);
    if (l>=0 && chance(g->s, 75)) {
        emit(g, 0x22, l);
    }
    closeframe(g);
    g->m->shapes[SH_RETYPE]++;
}


// Statements

// Drop a value of type t that was just emitted
static void dropnew(Gen *g, u8 t)
{
    push(g, t);
    emit(g, 0x1a);
    pop(g, t);
}

// Look at the reference of type t on top of the stack: into the sum in
// global 0, an i64 (genmodule), whether it is null, or with GC what it
// holds, by the module's reader (smith_rec.cpp's genrecread)
static void gensee(Gen *g, u8 t)
{
    if (isgc(t) || t==T_NULLREF) {
        genrecread(g, t);
        return;
    }
    emit(g, 0xd1, t);
    emit(g, 0xad);
    emit(g, 0x23, 0);
    emit(g, 0x42, 0, 0, 31);
    emit(g, 0x7e);
    emit(g, 0x7c);
    emit(g, 0x24, 0);
    pop(g, t);
}

// At the entry of a function with gencallbr's results: garbage, enough
// for a small young generation (swashm_Config.gcyoung) to be collected a
// few times. Those collections cost fuel by what the call's map in the
// caller counts, an eighth of a unit for each.
static void genshapeentry(Gen *g)
{
    Module *m = g->m;
    if (!(m->features & SMITH_SHAPES) || top(g)->dead ||
        lonei32(g->ft)<0 || burntype(m)<0 || !chance(g->s, 85)) {
        return;
    }
    i32 h    = burntype(m);
    u8  t    = m->gctypes[h].f[0];
    i32 size = t==T_V128 ? 16 : t==T_I64 || t==T_F64 ? 8 :
               t==T_I32 || t==T_F32 ? 4 : 1;
    for (i32 n = 3 + choose(g->s, 10); n > 0; n--) {
        emit(g, 0x41, 0, 0, (1024 + choose(g->s, 2048))/size);
        emit(g, 0xfb07, h);
        dropnew(g, (u8)(T_GCNN + h));
    }
    m->shapes[SH_BURN]++;
}

// Instructions that emit nothing: at most a few, the stack as it was
static void genquietops(Gen *g)
{
    for (i32 n = choose(g->s, 4); n > 0; n--) {
        i32 l = picklocal(g, 0);
        switch (choose(g->s, 6)) {
        case 0:
            emit(g, 0x01);                  // nop
            break;
        case 1:
            emit(g, 0x41, 0, 0, 5);         // a constant
            dropnew(g, T_I32);
            break;
        case 2:
            if (l >= 0) {                   // an alias
                emit(g, 0x20, l);
                dropnew(g, localtype(g, l));
            }
            break;
        case 3:
            if (l >= 0) {                   // a set that changes nothing
                emit(g, 0x20, l);
                emit(g, 0x21, l);
            }
            break;
        case 4:
            emit(g, 0xd0, T_FUNCREF);
            dropnew(g, T_FUNCREF);
            break;
        default:
            if (g->nctl < MAXDEPTH-1) {     // an empty block
                openframe(g, K_BLOCK, Type{}, 0);
                closeframe(g);
            }
        }
    }
}

// Words in the next few operand slots that no reference there has: with
// GC, those of dead objects, which a wrong map brings back to life, at a
// cost in fuel; or numbers, products, which are computed there, of what
// might be a heap word, 0 mod 8
static void genjunk(Gen *g, b32 dead)
{
    i32 n    = 1 + choose(g->s, 4);
    i32 base = g->sp;
    dead = (g->m->features & SMITH_GC) && (dead || chance(g->s, 60));
    for (i32 i = 0; i < n; i++) {
        if (dead) {
            genrecnew(g, (u8)(T_GCNN + choose(g->s, g->m->ngc)));
            continue;
        }
        i32 l = picklocal(g, T_I64);
        if (l >= 0) {
            emit(g, 0x20, l);
        } else {
            emit(g, 0x42, 0, 0, 1 + choose(g->s, 16));
        }
        emit(g, 0x42, 0, 0, 8 + 8*(i64)choose(g->s, 1<<16));
        emit(g, 0x7e);
        push(g, T_I64);
    }
    while (g->sp > base) {
        emit(g, 0x1a);
        pop(g, g->stack[g->sp-1]);
    }
}

// A local whose type a collector traces, or else any reference's, or -1
static i32 picktraced(Gen *g)
{
    i32 cand[2][MAXPARAMS+MAXLOCALS];
    i32 n[2] = {};
    b32 gc   = !!(g->m->features & SMITH_GC);
    for (i32 i = 0; i < g->nuser; i++) {
        u8 t = localtype(g, i);
        if (isref(t) && !(g->unset>>i & 1)) {
            b32 traced = isgc(t) || t==T_EXNREF || (gc && t==T_EXTERNREF);
            cand[!traced][n[!traced]++] = i;
        }
    }
    b32 k = !n[0];
    return n[k] ? cand[k][choose(g->s, n[k])] : -1;
}

// One of the functions with an i32 and references as results, or -1
static i32 pickburner(Gen *g)
{
    Module *m   = g->m;
    i32     all = nallfuncs(m);
    i32     n   = 0;
    for (i32 i = 0; i < all; i++) {
        n += lonei32(functype(m, i)) >= 0;
    }
    if (!n) {
        return -1;
    }
    i32 k = choose(g->s, n);
    for (i32 i = 0;; i++) {
        if (lonei32(functype(m, i))>=0 && !k--) {
            return i;
        }
    }
}

// A call, mostly of a function that collects, its results dropped, or
// with sets, some set to locals
static void genquietcall(Gen *g, i32 d, b32 sets)
{
    Module *m  = g->m;
    i32     fi = !sets || chance(g->s, 70) ? pickburner(g) : -1;
    fi = fi<0 ? choose(g->s, nallfuncs(m)) : fi;
    Type *ft = functype(m, fi);
    genargs(g, ft, d);
    emit(g, 0x10, fi);
    popargs(g, ft);
    pushresults(g, ft);
    for (i32 i = ft->nr-1; i >= 0; i--) {
        i32 l = sets && chance(g->s, 30) ? picklocal(g, ft->r[i]) : -1;
        emit(g, l<0 ? 0x1a : 0x21, l<0 ? 0 : l);
        pop(g, ft->r[i]);
    }
}

// A new reference of type t that nothing else has, or for a type without
// any an expression
static void gennewref(Gen *g, u8 t, i32 d)
{
    Module *m = g->m;
    if (isgcconcrete(t)) {
        genrecarg(g, t, d);
    } else if (isgc(t)) {
        genfresh(g, t, d);
    } else if (t==T_EXTERNREF && (m->features & SMITH_GC)) {
        genfresh(g, T_ANYREF, d);
        emit(g, 0xfb1b);                // extern.convert_any
        pop(g, T_ANYREF);
        push(g, t);
    } else if (t==T_EXNREF && m->ntags && g->nctl<MAXDEPTH-2) {
        genreccaught(g, choose(g->s, m->ntags), d);
    } else {
        genexpr(g, t, d-1);
    }
}

// A function whose last result is of type t, or -1
static i32 pickreturner(Gen *g, u8 t)
{
    Module *m = g->m;
    i32     cand[(i32)MAXIMPORTS + MAXFUNCS];
    i32     n = 0;
    for (i32 i = 0; i < nallfuncs(m); i++) {
        Type *ft = functype(m, i);
        if (ft->nr && ft->r[ft->nr-1]==t) cand[n++] = i;
    }
    return n ? cand[choose(g->s, n)] : -1;
}

// A reference's local set to a value that the stack alone has: a call's
// last result, after which an alias makes the stack have as many
// references as the call left; or a block's result. Returns the local,
// or -1 for none
static i32 genquietset(Gen *g, i32 d)
{
    Module *m = g->m;
    i32     l = picktraced(g);
    if (l < 0) {
        return -1;
    }
    u8   t  = localtype(g, l);
    i32  fi = chance(g->s, 40) ? pickreturner(g, t) : -1;
    Type bt = {};
    bt.nr   = 1;
    bt.r[0] = t;
    if (fi >= 0) {
        Type *ft = functype(m, fi);
        genargs(g, ft, d);
        emit(g, 0x10, fi);
        popargs(g, ft);
        pushresults(g, ft);
    } else if (g->nctl<MAXDEPTH-3 && blocktypeok(m, &bt)) {
        genexpr(g, T_I32, d-1);
        openframe(g, K_IF, bt, 1);
        gennewref(g, t, d);
        elsearm(g);
        gennewref(g, t, d);
        closeframe(g);
    } else {
        return -1;
    }
    emit(g, 0x21, l);
    pop(g, t);
    if (fi >= 0) {
        emit(g, 0x20, l);
        push(g, t);
    }
    return l;
}

// Look at the reference in local l, an exnref by throwing it as well, to
// catch it at once: that traps if its exception was freed
static void genseelocal(Gen *g, i32 l)
{
    u8 t = localtype(g, l);
    emit(g, 0x20, l);
    push(g, t);
    gensee(g, t);
    if (t!=T_EXNREF || g->nctl>=MAXDEPTH-2) {
        return;
    }
    Clause in = {CL_CATCHALL, 0, 0};
    openframe(g, K_BLOCK, Type{}, 0);
    emit(g, 0x20, l);
    emit(g, 0xd1, t);
    emit(g, 0x0d, 0);
    top(g)->targeted = 1;
    putmark(g, newmark(g, 1));
    opentry(g, Type{}, &in, 1);
    emit(g, 0x20, l);
    emit(g, 0x0a);
    terminate(g);
    closeframe(g);
    emit(g, 0x00);
    terminate(g);
    closeframe(g);
}

// References read from locals, then a br that moves nothing (above)
static void genquiet(Gen *g, i32 d)
{
    Module *m = g->m;
    Src    *s = g->s;
    if (g->sp>=MAXSTACK-32 || g->nctl>=MAXDEPTH-3) {
        return;
    }
    // All of it at once is what a collection during the call needs to
    // meet a map that names a slot too early (tests/wast/gc/brmap.wast)
    b32 all = chance(s, 40);
    if (all || chance(s, 60)) {
        genjunk(g, all);
    }
    if (all || chance(s, 50)) {
        i32 l = all || chance(s, 50) ? picktraced(g) : -1;
        if (l >= 0) {                   // one that waits below the call
            emit(g, 0x20, l);
            push(g, localtype(g, l));
        }
        genquietcall(g, d, !all);
        if (l >= 0) {
            emit(g, 0x1a);
            pop(g, localtype(g, l));
        }
    }
    i32 base = g->sp;
    for (i32 n = all ? 1 : 1 + choose(s, 3); n > 0; n--) {
        i32 l = picktraced(g);
        if (l < 0) {
            break;
        }
        u8 t = localtype(g, l);
        if (isnulltype(t)) {            // as a block's result, of its top
            Type bt = {};
            bt.nr   = 1;
            bt.r[0] = topof(t);
            openframe(g, K_BLOCK, bt, 0);
            emit(g, 0x20, l);
            push(g, bt.r[0]);
            closeframe(g);
            continue;
        }
        emit(g, 0x20, l);
        push(g, t);
        if (chance(s, 25)) {
            emit(g, 0x41, 0, 0, 7);
            push(g, T_I32);
        }
    }

    i32 out = -1;                       // a label that takes nothing
    for (i32 i = 0; i < g->nctl; i++) {
        Frame *fr = g->ctl + g->nctl-1-i;
        b32 bare = fr->kind!=K_LOOP && !labeltypes(fr).n;
        if (bare && (out<0 || chance(s, 50))) {
            out = i;
        }
    }
    if (out>=0 && chance(s, 30)) {
        genquietops(g);
        emit(g, 0x0c, out);
        g->ctl[g->nctl-1-out].targeted = 1;
        terminate(g);
        m->shapes[SH_QUIETOUT]++;
        return;
    }
    i32 deep = choose(s, 3);
    for (i32 i = 0; i <= deep/2; i++) {
        openframe(g, K_BLOCK, Type{}, 0);
    }
    i32 set = !all && chance(s, 45) ? genquietset(g, d) : -1;
    if (set<0 || chance(s, 25)) {
        genquietops(g);
    }
    emit(g, 0x0c, deep/2);
    g->ctl[g->nctl-1-deep/2].targeted = 1;
    terminate(g);
    for (i32 i = 0; i <= deep/2; i++) {
        closeframe(g);
    }
    m->shapes[SH_QUIET]++;
    if (set >= 0) {
        genseelocal(g, set);
        m->shapes[SH_QUIETSET]++;
    }

    // What it left on the stack: set to where it was, or tested, or as
    // it is for the statements after
    while (g->sp > base) {
        u8  t = g->stack[g->sp-1];
        i32 l = picklocal(g, t);
        switch (choose(s, 4)) {
        case 0:
            return;
        case 1:
            if (l >= 0) {
                emit(g, 0x21, l);
                break;
            }
            [[fallthrough]];
        case 2:
            if (isref(t)) {
                gensee(g, t);
                continue;
            }
            [[fallthrough]];
        default:
            emit(g, 0x1a);
        }
        pop(g, t);
    }
}

// A reference's local set, by local.tee, to the value of a local of a
// subtype, where numbers have just been, and what that leaves looked at.
// The value may first pass a br_if that gives it the local's type.
static void gentee(Gen *g, i32 d)
{
    i32 cand[MAXPARAMS+MAXLOCALS];
    i32 sub[MAXPARAMS+MAXLOCALS];
    i32 n = 0;
    for (i32 i = 0; i < g->nuser; i++) {
        u8 t = localtype(g, i);
        if (isref(t) && subs(g, t, sub)) cand[n++] = i;
    }
    if (!n || g->sp>=MAXSTACK-32 || g->nctl>=MAXDEPTH-2) {
        return;
    }
    i32 l = cand[choose(g->s, n)];
    u8  t = localtype(g, l);
    if (chance(g->s, 80)) {
        genjunk(g, 0);
    }
    if (chance(g->s, 30)) {
        genretype(g, t, d);
    } else {
        emit(g, 0x20, picksub(g, t));
        push(g, t);
    }
    emit(g, 0x22, l);
    g->m->shapes[SH_TEE]++;
    gensee(g, t);
}

// A call, its references dropped, and its i32 tested or copied before a
// branch (above)
static void gencallbr(Gen *g, i32 d)
{
    Module *m  = g->m;
    Src    *s  = g->s;
    i32     fi = pickburner(g);
    if (fi<0 || g->nctl>=MAXDEPTH-2 || g->sp>=MAXSTACK-32) {
        return;
    }
    Type *ft  = functype(m, fi);
    i32   at  = lonei32(ft);
    i32   l   = picklocal(g, T_I32);
    i32   how = choose(s, l<0 ? 4 : 8);
    openframe(g, K_BLOCK, Type{}, 0);
    genargs(g, ft, d);
    emit(g, 0x10, fi);
    popargs(g, ft);
    pushresults(g, ft);
    for (i32 i = ft->nr-1; i > at; i--) {
        emit(g, 0x1a);
        pop(g, ft->r[i]);
    }
    switch (how) {
    case 0:                             // as it is
        break;
    case 1:
        emit(g, 0x45);
        break;
    case 3:                             // a compare, and its negation
    case 2:
        emit(g, 0x41, 0, 0, choose(s, 3));
        emit(g, 0x46 + choose(s, 10));
        if (how == 3) {
            emit(g, 0x45);
        }
        break;
    case 4: case 5:                     // a counter's step
        emit(g, 0x41, 0, 0, 1);
        emit(g, 0x6a);
        emit(g, 0x22, l);
        break;
    default:                            // a copy, and no test
        emit(g, 0x21, l);
    }
    if (how >= 6) {
        pop(g, T_I32);
        for (i32 i = at-1; i >= 0; i--) {
            if (chance(s, 50)) {
                break;                  // the rest left to the branch
            }
            emit(g, 0x1a);
            pop(g, ft->r[i]);
        }
        emit(g, 0x0c, 0);
        m->shapes[SH_CALLCOPY]++;
        top(g)->targeted = 1;
        terminate(g);
        closeframe(g);
        return;
    }
    emit(g, 0x0d, 0);
    pop(g, T_I32);
    m->shapes[SH_CALLCMP]++;
    top(g)->targeted = 1;
    putmark(g, newmark(g, 1));
    for (i32 i = at-1; i >= 0; i--) {   // those below the i32
        emit(g, 0x1a);
        pop(g, ft->r[i]);
    }
    closeframe(g);
}

// return_call or return_call_ref to a function of this one's type, its
// params where they are, mostly under an if
static void genselftail(Gen *g, i32 d)
{
    Module *m = g->m;
    Src    *s = g->s;
    if (!(m->features & SMITH_TAILCALL) || g->nctl>=MAXDEPTH-2 ||
        g->sp>=MAXSTACK-32) {
        return;
    }
    i32 self = (i32)(g->f - m->funcs);
    i32 to   = self;
    if (chance(s, 30)) {
        i32 o = choose(s, m->nfuncs);
        to = m->funcs[o].type==g->f->type ? o : self;
    }
    b32 cond = chance(s, 75);
    if (cond) {
        genexpr(g, T_I32, d-1);
        openframe(g, K_IF, Type{}, 0);
    }
    for (i32 i = 0; i < g->ft->np; i++) {
        u8 t = g->ft->p[i];
        if (chance(s, 10)) {
            genexpr(g, t, d-1);
        } else {
            emit(g, 0x20, i);
            push(g, t);
        }
    }
    if ((m->features & SMITH_FUNCREFS) && chance(s, 25)) {
        emit(g, 0xd2, m->nhosts + to);
        emit(g, 0x15, g->f->type);
    } else {
        emit(g, 0x12, m->nhosts + to);
    }
    popargs(g, g->ft);
    terminate(g);
    if (cond) {
        closeframe(g);
    }
    m->shapes[SH_SELFTAIL]++;
}

static void genshape(Gen *g, i32 d)
{
    switch (choose(g->s, 10)) {
    case 4: case 5: case 6:
        gencallbr(g, d);
        break;
    case 7:
        genselftail(g, d);
        break;
    case 8: case 9:
        gentee(g, d);
        break;
    default:
        genquiet(g, d);
    }
}
