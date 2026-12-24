// smith_rec.cpp: function types that name the GC types (§9.5, §11.8)
//
// Included by smith.cpp after smith_gc.cpp. smith_gc.cpp's function types
// come before the GC group, so they never name one of its types, and the
// collectors meet no signature or tag that does. With SMITH_RECFUNCS in
// Module.features (bit 0 of the byte before the lead byte: smith.cpp's
// SMITH_LEADMORE; it brings GC and FUNCREFS along), a module has them,
// where compilers put them:
//   - 1 to MAXREC function types in the GC group itself, before or after
//     its struct and array types (Module.recbase, nrec): their params and
//     results are (ref null $g) and (ref $g) of the group's types, of its
//     function types, and whatever else a type may be; most often one a
//     tag can have, or one with its params as its results; now and then a
//     declared subtype of the one before. The registry keeps such a
//     reference by its position in the group;
//   - up to 3 function types after the group, alone or in a rec group of
//     two, which may extend one of the group's; and any other function or
//     block type made later that names a type of the group, or one of
//     those, is written after it too (Decl.place);
//   - GC types' fields that are references to the group's function types,
//     and with EXCEPTIONS exnrefs, mostly each to an exception that
//     nothing else holds (genrecexn): so a collection of the exceptions
//     marks the GC heap too (§11.8), and has to go from a payload to an
//     object and on to the next exception;
//   - (ref null $g) and (ref $g) wherever valtype is asked for a type:
//     params, results, locals, globals, block types. A (ref $g) is an
//     allocation, a cast, ref.as_non_null of the nullable one, or what
//     has that type already; at depth 0 it is a default object;
//   - about half of the module's functions take the group's types, which
//     so are called directly, by call_ref and call_indirect, and by all
//     tail calls; block types name them too (Type.decl);
//   - tags take them, defined and imported alike;
//   - the hosts' echo functions, imported at one of those types: they
//     give back their arguments, once they have collected and yielded;
//   - statements that make such calls, and that hold an exception of such
//     a tag while other code runs, then catch it by its tag. Arguments
//     and payloads are mostly objects made on the spot. What comes back,
//     what a function finds in its params at entry, and now and then a
//     local, goes through the module's reader (smith_gc.cpp's genfold),
//     into a sum in global 0, an i64: so a reference that a collection
//     lost changes a result, with no need of the heap verifier.
// The harness passes objects that earlier calls gave it to params of
// these types (smith.cpp's gcarg), and makes no call that needs one for a
// (ref $g) param while it has none.
//
// Everything else tracks types as before: two different types here are
// one to smith only when their codes and declarations are equal.
//
// Without RECFUNCS nothing here consumes input or emits anything.
// Owner: the review of 2026-12-23.
//
// This is free and unencumbered software released into the public domain.

enum { MAXREC = 4 };

// Where a type that names t's types can be, or m's types that name it
static i32 placeof(Module *m, Type *t)
{
    for (i32 i = 0; i < t->np+t->nr; i++) {
        u8 v = i<t->np ? t->p[i] : t->r[i-t->np];
        if (isgcconcrete(v) ||
            (isconcrete(v) && m->decls[heapidx(v)].place!=PL_BEFORE)) {
            return PL_AFTER;
        }
    }
    return PL_BEFORE;
}

// The type section's indexes, as encode writes it: m->types' (typeindex)
// and the GC types' (gcbase)
static void settypeindex(Module *m)
{
    hastypeindexes = 1;
    i32 n = 0;
    for (i32 place = PL_BEFORE; place <= PL_AFTER; place++) {
        if (place==PL_GROUP && !m->recfirst) {
            gcbase = n;
            n     += m->ngc;
        }
        for (i32 i = 0; i < m->ntypes; i++) {
            if (m->decls[i].place == place) typeindexes[i] = n++;
        }
        if (place==PL_GROUP && m->recfirst) {
            gcbase = n;
            n     += m->ngc;
        }
    }
}

// (ref null $g) or, less often, (ref $g)
static u8 recref(Module *m, Src *s)
{
    i32 g = choose(s, m->ngc);
    return (u8)((chance(s, 35) ? T_GCNN : T_GCREF) + g);
}

// valtype's choice, once the group's types exist
static u8 recvaltype(Module *m, Src *s)
{
    return recref(m, s);
}

// Ahead of the GC types: how many function types join them, for the
// fields that may name them.
static void genrecbase(Module *m, Src *s)
{
    if (!(m->features & SMITH_RECFUNCS) || m->ntypes>MAXTYPES-12) {
        return;
    }
    m->recbase  = m->ntypes;
    m->nrec     = 1 + choose(s, MAXREC);
    m->recfirst = chance(s, 50);
}

// A type of the group, or after it: mostly references into the group
static u8 rectype(Module *m, Src *s)
{
    i32 k = choose(s, 10);
    if (k < 6) {
        return recref(m, s);
    } else if (k == 6) {
        return (u8)(T_REFNULL | (m->recbase + choose(s, m->nrec)));
    }
    return valtype(m, s);
}

// Whether GC type h fits t and has an exnref among its fields
static b32 fitsexn(Module *m, i32 h, u8 t)
{
    b32 r = 0;
    for (i32 k = 0; k < m->gctypes[h].nf; k++) {
        r |= m->gctypes[h].f[k] == T_EXNREF;
    }
    return r && fitsalloc(m, h, t);
}

// The GC types that do, into cand
static i32 exncands(Module *m, u8 t, i32 *cand)
{
    i32 n = 0;
    for (i32 h = 0; h < m->ngc; h++) {
        if (fitsexn(m, h, t)) cand[n++] = h;
    }
    return n;
}

// One of the group's types with an exnref in it, or any type as above
static u8 recexntype(Module *m, Src *s)
{
    i32 cand[MAXGC];
    i32 n = exncands(m, T_ANYREF, cand);
    if (!n || !chance(s, 60)) {
        return rectype(m, s);
    }
    return (u8)((chance(s, 35) ? T_GCNN : T_GCREF) + cand[choose(s, n)]);
}

static Type recfunc(Module *m, Src *s, b32 tag)
{
    Type t   = {};
    i32  how = tag ? 0 : choose(s, 4);
    if (how < 2) {                  // a tag's: no results, 1 to 3 params
        t.np = 1 + choose(s, 3);
    } else if (how == 2) {          // an echo's: its params again
        t.np = 1 + choose(s, 3);
        t.nr = t.np;
    } else {
        t.np = choose(s, 4);
        t.nr = choose(s, 3);
    }
    for (i32 i = 0; i < t.np; i++) {
        t.p[i] = tag ? recexntype(m, s) : rectype(m, s);
    }
    for (i32 i = 0; i < t.nr; i++) {
        t.r[i] = how==2 ? t.p[i] : rectype(m, s);
    }
    return t;
}

// A supertype for a new function type, 1 + an open one of the group's
// from first on, or 0, now and then; *t becomes what a subtype may be
static i32 recsuper(Module *m, Src *s, i32 first, Type *t)
{
    if (first==m->ntypes || !chance(s, 30)) {
        return 0;
    }
    i32 i = first + choose(s, m->ntypes-first);
    if (!m->decls[i].open) {
        return 0;
    }
    *t = m->types[i];
    vary(s, t);
    return i + 1;
}

// After the GC types: the group's function types, those after it, and
// the tags that take them
static void genrecfuncs(Module *m, Src *s)
{
    if (!m->nrec && !(m->features & SMITH_SHAPES)) {
        return;
    }
    Type fold = {};                 // genfold's, sure of its place then
    fold.np   = 1;
    fold.p[0] = T_ANYREF;
    fold.nr   = 1;
    fold.r[0] = T_I64;
    addtype(m, fold);
    if (!m->nrec) {
        return;
    }
    for (i32 i = 0; i < m->nrec; i++) {
        Type t     = recfunc(m, s, !i && m->ntags);
        i32  super = recsuper(m, s, m->recbase, &t);
        i32  j     = declare(m, t, super, chance(s, 30), 0);
        m->decls[j].place = PL_GROUP;
    }
    i32 n = choose(s, 4);
    for (i32 i = 0; i < n; i++) {
        Type t     = recfunc(m, s, 0);
        i32  super = recsuper(m, s, m->recbase, &t);
        b32  pair  = i+1<n && chance(s, 40);
        i32  j     = declare(m, t, super, chance(s, 30), pair ? 2 : 0);
        m->decls[j].place = PL_AFTER;
        if (pair) {                 // a rec group of two
            t = recfunc(m, s, 0);
            j = declare(m, t, 0, 0, -1);
            m->decls[j].place = PL_AFTER;
            i++;
        }
    }
    m->nlater = n;

    i32 cand[2*MAXREC];
    i32 ncand = 0;
    for (i32 i = 0; i < m->nrec+m->nlater; i++) {
        Type *t = m->types + m->recbase + i;
        if (!t->nr && t->np<=3) cand[ncand++] = m->recbase + i;
    }
    for (i32 x = 0; ncand && x<m->ntags; x++) {
        Tag *tg = m->tags + x;
        if (tg->import==0 || !chance(s, 80)) {
            continue;
        }
        i32 t = cand[choose(s, ncand)];
        for (i32 k = 0; k < m->ntags; k++) {    // one tag per name
            if (k==x || (tg->import>0 && m->tags[k].import==tg->import)) {
                m->tags[k].type = t;
            }
        }
    }
}

// The echo hosts, each at a type whose results are its params
static void genechos(Module *m, Src *s)
{
    i32 cand[2*MAXREC];
    i32 n = 0;
    for (i32 i = 0; i < m->nrec+m->nlater; i++) {
        Type *t = m->types + m->recbase + i;
        if (t->np && sameseq(t->p, t->np, t->r, t->nr)) {
            cand[n++] = m->recbase + i;
        }
    }
    for (i32 k = 0; n && k<NECHOS; k++) {
        if (chance(s, 60)) {
            m->hosts[m->nhosts]      = EHBASE + k;
            m->hosttype[m->nhosts++] = cand[choose(s, n)];
        }
    }
}

// A function's type, one of the group's or after it, half the time, or
// -1: then as without RECFUNCS
static i32 pickrec(Module *m, Src *s)
{
    if (!m->nrec || !chance(s, 50)) {
        return -1;
    }
    return m->recbase + choose(s, m->nrec+m->nlater);
}

// A block type of the group's, or one with no decl for genbt to go on
static Type recblock(Module *m, Src *s)
{
    Type t = {};
    if (m->nrec && chance(s, 25)) {
        i32 i  = m->recbase + choose(s, m->nrec+m->nlater);
        t      = m->types[i];
        t.decl = 1 + i;
    }
    return t;
}


// Bodies

// A default object of (ref $g) type t, with no input: smith's fields are
// all defaultable. An array has one element.
static void genrecnew(Gen *g, u8 t)
{
    i32 h = gcidx(t);
    if (g->m->gctypes[h].array) {
        emit(g, 0x41, 0, 0, 1);
        emit(g, 0xfb07, h);
    } else {
        emit(g, 0xfb01, h);
    }
    push(g, t);
}

// An exception of tag x, thrown and caught at once, as an exnref:
//     block $h (result exnref)
//       try_table (catch_all_ref $h)  args  throw x  end
//       unreachable
//     end
static void genreccaught(Gen *g, i32 x, i32 d)
{
    Clause in = {CL_CATCHALLREF, 0, 0};
    Type  *tt = tagtype(g->m, x);
    Type   h  = {};
    h.nr   = 1;
    h.r[0] = T_EXNREF;
    openframe(g, K_BLOCK, h, 0);
    opentry(g, Type{}, &in, 1);
    for (i32 i = 0; i < tt->np; i++) {
        if (isgcconcrete(tt->p[i])) {
            genrecarg(g, tt->p[i], d);
        } else {
            genexpr(g, tt->p[i], d-1);
        }
    }
    emit(g, 0x08, x);
    popargs(g, tt);
    terminate(g);
    closeframe(g);
    emit(g, 0x00);
    terminate(g);
    closeframe(g);
}

// An exnref for a new object's field or element, mostly an exception
// that the object alone then holds: an expression would mostly give null
static void genrecexn(Gen *g, i32 d)
{
    Module *m = g->m;
    if (m->ntags && g->left>0 && g->nctl<MAXDEPTH-2 && g->sp<MAXSTACK-32 &&
        chance(g->s, d>0 ? 80 : 60)) {
        genreccaught(g, choose(g->s, m->ntags), d-1);
    } else {
        genexpr(g, T_EXNREF, d);
    }
}

// An object of GC type h, as t, with an exception in each of its exnrefs
static void genreccell(Gen *g, i32 h, u8 t, i32 d)
{
    GcType *ty = g->m->gctypes + h;
    for (i32 k = 0; k < ty->nf; k++) {
        u8 f = unpacked(ty->f[k]);
        if (f == T_EXNREF) {
            genrecexn(g, d);
        } else {
            genexpr(g, f, d-1);
        }
    }
    emit(g, ty->array ? 0xfb08 : 0xfb00, h, ty->array);
    for (i32 k = ty->nf-1; k >= 0; k--) {
        pop(g, unpacked(ty->f[k]));
    }
    push(g, t);
}

// An argument, or an exception's value, of concrete GC type t: an object
// made for it, where an expression would mostly give null, and half the
// time after one that nothing keeps, so that the next collection moves
// it; often one that holds an exception, where t allows that
static void genrecarg(Gen *g, u8 t, i32 d)
{
    b32 room = g->left>0 && g->sp<MAXSTACK-32;
    if (d>0 && room && chance(g->s, 50)) {
        u8 dead = (u8)(T_GCNN + choose(g->s, g->m->ngc));
        genrecnew(g, dead);
        emit(g, 0x1a);
        pop(g, dead);
    }
    i32 h = room && g->nctl<MAXDEPTH-2 && chance(g->s, 60) ?
            pickgc(g, fitsexn, t) : -1;
    if (h >= 0) {
        genreccell(g, h, t, d);
    } else if (d<=0 || !room) {
        genrecnew(g, nonnullof(t));
        pop(g, nonnullof(t));
        push(g, t);
    } else {
        genalloc(g, pickgc(g, fitsalloc, t), t, d);
    }
}

// Read the reference of GC type t on top of the stack, contents and all:
// the module's reader folds it (genfold's function, the next one after
// the last), into a sum in global 0. So a word that a collection missed
// shows, whatever it names by then.
static void genrecread(Gen *g, u8 t)
{
    emit(g, 0x10, g->m->nhosts + g->m->nfuncs);
    emit(g, 0x23, 0);
    emit(g, 0x42, 0, 0, 31);
    emit(g, 0x7e);
    emit(g, 0x7c);
    emit(g, 0x24, 0);
    pop(g, t);
}

// Read the GC values among the n results of types t on top of the stack,
// and drop the others.
static void genrecresults(Gen *g, u8 *t, i32 n)
{
    for (i32 i = n-1; i >= 0; i--) {
        if (isgc(t[i])) {
            genrecread(g, t[i]);
        } else {
            emit(g, 0x1a);
            pop(g, t[i]);
        }
    }
}

static b32 isrectype(Module *m, i32 type)
{
    return type>=m->recbase && type<m->recbase+m->nrec+m->nlater;
}

// At a function's entry, read what its type of the group made its
// params, mostly: a call may have stopped there, and its host collected
static void genrecparams(Gen *g)
{
    Module *m = g->m;
    if (!m->nrec || top(g)->dead || !isrectype(m, g->f->type)) {
        return;
    }
    for (i32 i = 0; i < g->ft->np; i++) {
        u8 t = g->ft->p[i];
        if (isgc(t) && chance(g->s, 75)) {
            emit(g, 0x20, i);
            push(g, t);
            genrecread(g, t);
        }
    }
}

// Objects that nothing keeps
static void genrecdead(Gen *g)
{
    for (i32 n = 1 + choose(g->s, 3); n > 0; n--) {
        u8 t = (u8)(T_GCNN + choose(g->s, g->m->ngc));
        genrecnew(g, t);
        emit(g, 0x1a);
        pop(g, t);
    }
}

// A call of a host function, which may collect both heaps, but of none
// that may trap or throw instead
static void genrechost(Gen *g, i32 d)
{
    Module *m = g->m;
    i32     cand[MAXIMPORTS];
    i32     n = 0;
    for (i32 i = 0; i < m->nhosts; i++) {
        i32 h = m->hosts[i];
        i32 x = h - XHBASE;
        if (h!=H_TRAP && x!=XH_THROW && x!=XH_RETHROW) {
            cand[n++] = i;
        }
    }
    if (n) {
        i32   i  = cand[choose(g->s, n)];
        Type *ft = functype(m, i);
        genargs(g, ft, d);
        emit(g, 0x10, i);
        popargs(g, ft);
        pushresults(g, ft);
        genrecresults(g, ft->r, ft->nr);
    }
}

// A call at one of the types, of a defined function or an echo, directly
// or by call_ref, and what it returns read
static void genreccall(Gen *g, i32 d)
{
    Module *m   = g->m;
    i32     all = nallfuncs(m);
    i32     n   = 0;
    for (i32 i = 0; i < all; i++) {
        n += isrectype(m, i<m->nhosts ? m->hosttype[i]
                                      : m->funcs[i-m->nhosts].type);
    }
    if (!n) {
        return;
    }
    i32 k = choose(g->s, n);
    for (i32 i = 0; i < all; i++) {
        i32 type = i<m->nhosts ? m->hosttype[i] : m->funcs[i-m->nhosts].type;
        if (!isrectype(m, type) || k--) {
            continue;
        }
        Type *ft = m->types + type;
        genargs(g, ft, d);
        if (i>=m->nhosts && chance(g->s, 30)) {
            emit(g, 0xd2, i);
            emit(g, 0x14, type);
        } else {
            emit(g, 0x10, i);
        }
        popargs(g, ft);
        pushresults(g, ft);
        genrecresults(g, ft->r, ft->nr);
        return;
    }
}

// An exception of a tag of one of the types, held as an exnref while
// other code runs, then thrown again, caught by its tag, and read:
//     block $c (result payload)
//       try_table (catch x $c)
//         an exception of x (genreccaught)
//         dead objects, a host call, a block of statements
//         throw_ref
//       end
//       unreachable
//     end
static void genreccatch(Gen *g, i32 d)
{
    Module *m = g->m;
    i32     cand[2][MAXTAGS];           // 1: a value may hold another
    i32     n[2] = {};                  //   exception
    for (i32 x = 0; x < m->ntags; x++) {
        Type *t = tagtype(m, x);
        b32   k = 0;
        for (i32 i = 0; i < t->np; i++) {
            i32 h[MAXGC];
            k |= isgcconcrete(t->p[i]) && exncands(m, t->p[i], h);
        }
        if (isrectype(m, m->tags[x].type)) cand[k][n[k]++] = x;
    }
    if (n[0]+n[1]==0 || g->nctl>=MAXDEPTH-5 || g->sp>=MAXSTACK-32) {
        return;
    }
    b32 k = n[1] && (!n[0] || chance(g->s, 70));
    i32 x = cand[k][choose(g->s, n[k])];
    Clause out = {CL_CATCH, x, 0};
    Type   bt  = {};
    if (!payload(m, &out, &bt) || !blocktypeok(m, &bt)) {
        return;
    }
    openframe(g, K_BLOCK, bt, 0);       // $c
    opentry(g, Type{}, &out, 1);
    genreccaught(g, x, d);
    genrecdead(g);
    if (chance(g->s, 70)) {
        genrechost(g, d);
    }
    if (d>0 && chance(g->s, 50)) {      // in a block, below which it stays
        openframe(g, K_BLOCK, Type{}, 0);
        genbody(g, d-1, 2);
        closeframe(g);
    }
    emit(g, 0x0a);
    pop(g, T_EXNREF);
    terminate(g);
    closeframe(g);
    emit(g, 0x00);
    terminate(g);
    closeframe(g);                      // $c: the payload
    genrecresults(g, bt.r, bt.nr);
}

static void genrec(Gen *g, i32 d)
{
    i32 l = -1;
    i32 k = choose(g->s, 10);
    switch (k>=6 && !g->m->ntags ? k-6 : k) {
    case 0: case 1: case 2:
        genreccall(g, d);
        break;
    case 6: case 7: case 8: case 9:
        genreccatch(g, d);
        break;
    case 5:
        genrecdead(g);
        break;
    default:                        // read a local
        l = picklocal(g, (u8)((chance(g->s, 30) ? T_GCNN : T_GCREF) +
                              choose(g->s, g->m->ngc)));
        if (l >= 0) {
            u8 t = localtype(g, l);
            emit(g, 0x20, l);
            push(g, t);
            genrecread(g, t);
        }
    }
}


// The census (smith.cpp's -g): what calls, throws and catches the types
// of the group or after it in code that runs, and modules with each way
// a type comes to be there.
enum {
    RC_CALL, RC_CALLI, RC_CALLREF, RC_TAIL, RC_THROW, RC_CATCH, RC_CATCHREF,
    RC_BLOCK, RC_CALLECHO, RC_READ, RC_NONNULL, RC_FUNCFIELD, RC_LATER,
    RC_LATERREC, RC_SUPER,
    RC_FIRST, RC_TAGDEF, RC_TAGIMP, RC_ECHO, RC_GLOBAL, NRECCENSUS,
};

[[maybe_unused]]
static char const *reccensusname(i32 i)
{
    static char const *names[NRECCENSUS] = {
        "calls at a type of the GC group", "call_indirect at one",
        "call_ref at one", "tail calls at one", "throws of a tag of one",
        "catch clauses of one", "catch_ref clauses of one",
        "blocks of one", "calls of an echo", "reads through the reader",
        "(ref $g) locals",
        "modules with fields of the group's function types",
        "modules with function types after the GC group",
        "modules with a rec group after it",
        "modules with supertypes among them",
        "modules whose GC group starts with function types",
        "modules defining a tag of one", "modules importing a tag of one",
        "modules importing an echo", "modules with GC globals of $g",
    };
    return names[i];
}

[[maybe_unused]]
static void reccensus(Module *m, i64 *c)
{
    b32 has[NRECCENSUS] = {};
    i32 lo = m->recbase;
    i32 hi = m->recbase + m->nrec;
    if (!m->nrec) {
        return;
    }
    for (i32 f = 0; f < m->nfuncs; f++) {
        Func *fn = m->funcs + f;
        for (i32 k = 0; k < fn->live; k++) {
            Ins *in = fn->code + k;
            i32  t  = -1;           // the function type it names
            switch (in->op) {
            case 0x10: case 0x12:
                t = in->a<m->nhosts ? m->hosttype[in->a]
                                    : m->funcs[in->a - m->nhosts].type;
                c[RC_CALLECHO] += in->a<m->nhosts && m->hosts[in->a]>=EHBASE;
                c[RC_READ]     += in->a-m->nhosts == m->fold-1;
                break;
            case 0x11: case 0x13: case 0x14: case 0x15:
                t = in->a;
                break;
            case 0x02: case 0x03: case 0x04:
                t = in->k<0 ? -1 : (i32)in->k;
                break;
            case 0x08:
                t = m->tags[in->a].type;
                break;
            case 0x1f:
                for (i32 j = 0; j < in->a; j++) {
                    i32 *cl = fn->labels + in->b + 3*j;
                    i32  tt = m->tags[cl[1]].type;
                    c[RC_CATCH]    += cl[0]==CL_CATCH && tt>=lo && tt<hi;
                    c[RC_CATCHREF] += cl[0]==CL_CATCHREF && tt>=lo && tt<hi;
                }
                break;
            }
            if (t<lo || t>=hi) {
                continue;
            }
            switch (in->op) {
            case 0x10: c[RC_CALL]++;     break;
            case 0x11: c[RC_CALLI]++;    break;
            case 0x14: c[RC_CALLREF]++;  break;
            case 0x08: c[RC_THROW]++;    break;
            case 0x12: case 0x13: case 0x15:
                c[RC_TAIL]++;
                break;
            default:
                c[RC_BLOCK]++;
            }
        }
        for (i32 k = 0; k < fn->nuser; k++) {
            c[RC_NONNULL] += isgcnn(fn->locals[k]);
        }
    }
    for (i32 i = 0; i < m->ngc; i++) {
        for (i32 k = 0; k < m->gctypes[i].nf; k++) {
            has[RC_FUNCFIELD] |= isconcrete(m->gctypes[i].f[k]);
        }
    }
    for (i32 i = 0; i < m->nlater; i++) {
        has[RC_LATER]     = 1;
        has[RC_LATERREC] |= m->decls[hi+i].rec > 0;
    }
    for (i32 i = 0; i < m->nrec+m->nlater; i++) {
        has[RC_SUPER] |= !!m->decls[lo+i].super;
    }
    has[RC_FIRST] = m->recfirst;
    for (i32 x = 0; x < m->ntags; x++) {
        Tag *tg = m->tags + x;
        if (tg->type>=lo && tg->type<hi) {
            has[tg->import<0 ? RC_TAGDEF : RC_TAGIMP] = 1;
        }
    }
    for (i32 i = 0; i < m->nhosts; i++) {
        has[RC_ECHO] |= m->hosts[i] >= EHBASE;
    }
    for (i32 i = 0; i < m->nusergl; i++) {
        has[RC_GLOBAL] |= isgcconcrete(m->globals[i].type);
    }
    for (i32 i = RC_FUNCFIELD; i < NRECCENSUS; i++) {
        c[i] += has[i];
    }
}
