// smith_refs.cpp: typed function references, rec groups and subtypes (§11.6)
//
// Included by smith.cpp after smith_mem.cpp. With SMITH_FUNCREFS in
// Module.features (M9, chosen by the lead byte's bit 5: smith.cpp's
// genmodule), a module may use 3.0's typed function references:
//   - value types (ref func), (ref $t) and (ref null $t) wherever a
//     type goes (valtype: params, results, locals, globals, block
//     types), coded in smith's u8 type codes as T_FUNCNN, T_REF | t and
//     T_REFNULL | t (t < 64, MAXTYPES being 40), and encoded by
//     putvaltype; a non-null (ref $t) only for a type some earlier
//     defined function has, so that ref.func always makes one;
//   - type declarations before the functions' own (genrectypes): chains
//     of declared subtypes, sub and sub final, with the variance
//     validation allows (a subtype's results narrowed to non-null, its
//     params widened to nullable), explicit rec groups whose members
//     refer to each other and may extend one another, and self-referring
//     types; some functions take these types;
//   - tables of (ref null $t), and of (ref $t) with an initializer
//     (retypetables), their active segments of expressions of the type
//     (fixelems); globals of every reference type, initialized by
//     ref.func of a function of the type or a declared subtype of it,
//     or ref.null;
//   - non-null locals, each set at the function's top level before the
//     body, which reads no local before it is set (Gen.unset), so every
//     later local.get is valid however deeply nested;
//   - the instructions: ref.func typed by its function, ref.null $t,
//     typed select, ref.as_non_null, call_ref, br_on_null and
//     br_on_non_null to any block, if or function label, and with tail
//     calls return_call_ref; a (ref $t) where $t has no function, which
//     smith never asks for, would be ref.null then ref.as_non_null,
//     which traps;
//   - with config.recurse, prologues calling through call_ref
//     (refprologue), the code that runs there, since no body does.
// smith tracks types exactly, by index, and only ever pushes a value of
// the type it asked for; a function of a declared subtype of $t is such
// a value (refcands), as is any function a funcref, so the declared
// subtyping is exercised at ref.func, in globals and tables, at calls
// through call_ref and in call_indirect's display test, while the
// generator itself never needs a subtype relation beyond the chain.
// Two types smith keeps apart may be one canonical type (identical rec
// groups): validation only gains, since smith relies on equality alone.
//
// Fuel (§6.6, §11.6's table): every new instruction costs 1, br_on_null
// and br_on_non_null end a region as br_if does and the next one starts
// after them, return_call_ref ends one, and call_ref does not
// (smith.cpp's endsregion).
//
// Without SMITH_FUNCREFS nothing here consumes input or emits anything,
// so every older module is unchanged byte for byte.
//
// This is free and unencumbered software released into the public domain.

static Type randtype(Module *, Src *, i32 maxp, i32 maxr);   // smith.cpp

static b32 isconcrete(u8 t)
{
    return t >= T_REF;
}

static i32 heapidx(u8 t)
{
    return t & 0x3f;
}

// Non-nullable: (ref func), (ref $t) or, with RECFUNCS, (ref $g)
static b32 nonnull(u8 t)
{
    return t==T_FUNCNN || (t & 0xc0)==T_REF || isgcnn(t);
}

static u8 nullableof(u8 t)
{
    if (t == T_FUNCNN) {
        return T_FUNCREF;
    } else if (isgcnn(t)) {
        return (u8)(T_GCREF + gcidx(t));
    }
    return (t & 0xc0)==T_REF ? (u8)(T_REFNULL | heapidx(t)) : t;
}

static u8 nonnullof(u8 t)
{
    if (t == T_FUNCREF) {
        return T_FUNCNN;
    } else if (isgcconcrete(t)) {
        return (u8)(T_GCNN + gcidx(t));
    }
    return (t & 0xc0)==T_REFNULL ? (u8)(T_REF | heapidx(t)) : t;
}

// A reference type whose non-null form smith can name: funcref and the
// typed ones (not externref, whose (ref extern) smith never uses).
static b32 isfuncfamily(u8 t)
{
    return t==T_FUNCREF || istyped(t);
}

static void putvaltype(Buf *b, u8 t)
{
    if (t == T_FUNCNN) {
        putbyte(b, 0x64);
        putbyte(b, T_FUNCREF);
    } else if (isgcconcrete(t)) {   // smith_gc.cpp
        putbyte(b, nonnull(t) ? 0x64 : 0x63);
        putsleb(b, gcbase + gcidx(t));
    } else if (isconcrete(t)) {
        putbyte(b, nonnull(t) ? 0x64 : 0x63);
        putsleb(b, typeindex(heapidx(t)));
    } else {
        putbyte(b, t);
    }
}

// The heap type of ref.null: an index for a concrete type
static void putheaptype(Buf *b, u8 t)
{
    if (isconcrete(t)) {
        putsleb(b, typeindex(heapidx(t)));
    } else if (isgcconcrete(t)) {   // smith_gc.cpp
        putsleb(b, gcbase + gcidx(t));
    } else {
        putbyte(b, nullableof(t));
    }
}

// Whether type a is b or declares b as an ancestor
static b32 declsub(Module *m, i32 a, i32 b)
{
    for (i32 n = 0; a>=0 && n<MAXTYPES; n++) {
        if (a == b) {
            return 1;
        }
        a = m->decls[a].super - 1;
    }
    return 0;
}

// Defined functions, of those typed so far, whose ref.func has type t:
// for a concrete t, those of its type or a declared subtype; for (ref
// func) and funcref, all. Writes up to MAXFUNCS indexes into cand.
static i32 refcands(Module *m, u8 t, i32 *cand)
{
    i32 n = 0;
    for (i32 i = 0; i < m->ntyped; i++) {
        if (!isconcrete(t) || declsub(m, m->funcs[i].type, heapidx(t))) {
            cand[n++] = i;
        }
    }
    return n;
}

// A reference type for valtype: (ref func), (ref null $t) of any type
// so far, or (ref $t) of a type some typed function has.
static u8 refvaltype(Module *m, Src *s)
{
    switch (choose(s, 4)) {
    case 0:
        return T_FUNCNN;
    case 1: case 2:
        if (m->ntypes) {
            return (u8)(T_REFNULL | choose(s, m->ntypes));
        }
        break;
    case 3:
        if (m->ntyped) {
            return (u8)(T_REF | m->funcs[choose(s, m->ntyped)].type);
        }
        break;
    }
    return T_FUNCREF;
}

// Append a type as it is, without addtype's sharing: a member of a rec
// group or a declared subtype is a type of its own.
static i32 declare(Module *m, Type t, i32 super, b32 open, i32 rec)
{
    affirm(m->ntypes < MAXTYPES);
    m->types[m->ntypes] = t;
    m->decls[m->ntypes].super = super;
    m->decls[m->ntypes].open  = open;
    m->decls[m->ntypes].rec   = rec;
    return m->ntypes++;
}

// Narrow or widen a subtype's references within what matching allows:
// results to non-null, params to nullable.
static void vary(Src *s, Type *t)
{
    for (i32 i = 0; i < t->nr; i++) {
        if ((isfuncfamily(t->r[i]) || isgcconcrete(t->r[i])) &&
            chance(s, 30)) {
            t->r[i] = nonnullof(t->r[i]);
        }
    }
    for (i32 i = 0; i < t->np; i++) {
        if ((isfuncfamily(t->p[i]) || isgcconcrete(t->p[i])) &&
            chance(s, 30)) {
            t->p[i] = nullableof(t->p[i]);
        }
    }
}

// Type declarations ahead of the functions' (above), and how many.
static void genrectypes(Module *m, Src *s)
{
    if (!(m->features & SMITH_FUNCREFS)) {
        return;
    }
    i32 ngroups = choose(s, 5);
    for (i32 k = 0; k<ngroups && m->ntypes<=MAXTYPES-12; k++) {
        switch (choose(s, 3)) {
        case 0: {                   // a chain of declared subtypes
            Type t = randtype(m, s, 3, 2);
            i32  p = declare(m, t, 0, 1, 0);
            for (i32 n = choose(s, 4); n > 0; n--) {
                Type u    = m->types[p];
                b32  open = chance(s, 60);
                vary(s, &u);
                p = declare(m, u, p + 1, open, 0);
                if (!open) {
                    break;          // final: no more subtypes
                }
            }
        } break;
        case 1: {                   // an explicit rec group
            i32 base = m->ntypes;
            i32 size = 1 + choose(s, 3);
            for (i32 j = 0; j < size; j++) {
                Type t     = {};
                i32  super = 0;
                if (j && m->decls[base+j-1].open && chance(s, 50)) {
                    t     = m->types[base+j-1];     // extends the last
                    super = base + j;
                    vary(s, &t);
                } else {
                    t = randtype(m, s, 3, 2);
                    if (t.np && chance(s, 70)) {    // refers within
                        t.p[choose(s, t.np)] =
                            (u8)(T_REFNULL | (base + choose(s, size)));
                    }
                }
                b32 open = chance(s, 40);
                declare(m, t, super, open, j ? -1 : size);
            }
        } break;
        case 2: {                   // a singleton referring to itself
            Type t = randtype(m, s, 2, 2);
            u8   r = (u8)(T_REFNULL | m->ntypes);
            if (t.nr && chance(s, 50)) {
                t.r[choose(s, t.nr)] = r;
            } else if (t.np < MAXPARAMS) {
                t.p[t.np++] = r;
            }
            declare(m, t, 0, chance(s, 30), 0);
        } break;
        }
    }
    m->ndecl = m->ntypes;
}

// A function's type, of the declared ones now and then, else -1.
static i32 pickdecl(Module *m, Src *s)
{
    if (!(m->features & SMITH_FUNCREFS) || !m->ndecl || !chance(s, 35)) {
        return -1;
    }
    return choose(s, m->ndecl);
}

// After the functions' types: some funcref tables of a function's type,
// nullable or, with an initializer, not.
static void retypetables(Module *m, Src *s)
{
    if (!(m->features & SMITH_FUNCREFS)) {
        return;
    }
    for (i32 i = 0; i < m->ntables; i++) {
        Table *t = m->tables + i;
        if (t->type!=T_FUNCREF || !chance(s, 35)) {
            continue;
        }
        i32 f = choose(s, m->nfuncs);
        u8  h = (u8)m->funcs[f].type;
        if (chance(s, 40)) {
            t->type  = (u8)(T_REF | h);
            t->initf = 1 + f;
        } else {
            t->type  = (u8)(T_REFNULL | h);
        }
    }
}

// A global's initializer when its type is typed: ref.func of a function
// of the type, else ref.null, nullable made where no function fits.
static void genrefinit(Src *s, Module *m, Global *g)
{
    i32 cand[MAXFUNCS];
    i32 n = refcands(m, g->type, cand);
    if (!n) {
        g->type = nullableof(g->type);
    }
    if (n && (nonnull(g->type) || chance(s, 60))) {
        g->initop = 0xd2;
        g->initk  = m->nhosts + cand[choose(s, n)];
        return;
    }
    g->initop = 0xd0;
    g->initk  = g->type;
}

// Active segments into typed tables: expressions, each a function of
// the type, or null where the table allows.
static void fixelems(Module *m, Src *s)
{
    for (i32 i = 0; i < m->nelems; i++) {
        Elem *e = m->elems + i;
        if (!istyped(e->type)) {
            continue;
        }
        i32 cand[MAXFUNCS];
        i32 n = refcands(m, e->type, cand);
        affirm(n);                  // the table's type is a function's
        e->exprs = 1;
        for (i32 k = 0; k < e->n; k++) {
            i32 it = e->items[k];
            b32 ok = it<-1 || (it==-1 && !nonnull(e->type));
            for (i32 j = 0; !ok && j<n; j++) {
                ok = it == m->nhosts + cand[j];
            }
            if (!ok) {
                e->items[k] = m->nhosts + cand[choose(s, n)];
            }
        }
    }
}

// Whether the module uses any of this file's features.
static b32 usesrefs(Module *m)
{
    for (i32 i = 0; i < m->ntypes; i++) {
        Type *t = m->types + i;
        if (!plaindecl(m->decls+i)) return 1;
        for (i32 k = 0; k < t->np; k++) {
            if (istyped(t->p[k])) return 1;
        }
        for (i32 k = 0; k < t->nr; k++) {
            if (istyped(t->r[k])) return 1;
        }
    }
    for (i32 i = 0; i < m->ntables; i++) {
        if (istyped(m->tables[i].type)) return 1;
    }
    for (i32 i = 0; i < m->nglobals; i++) {
        if (istyped(m->globals[i].type)) return 1;
    }
    for (i32 i = 0; i < m->nfuncs; i++) {
        Func *f = m->funcs + i;
        for (i32 k = 0; k < f->nlocals; k++) {
            if (istyped(f->locals[k])) return 1;
        }
        for (i32 k = 0; k < f->len; k++) {
            switch (f->code[k].op) {
            case 0x14: case 0x15: case 0xd4: case 0xd5: case 0xd6:
                return 1;
            }
        }
    }
    return 0;
}

// The new instructions, in the order of liverefops's bits
static i32 refopcodes[] = {0x14, 0x15, 0xd4, 0xd5, 0xd6};

// Which of refopcodes appear in code that may run (Func.live), a bit
// each: with config.recurse, in the prologues alone.
static u32 liverefops(Module *m)
{
    u32 r = 0;
    for (i32 f = 0; f < m->nfuncs; f++) {
        Func *fn = m->funcs + f;
        for (i32 k = 0; k < fn->live; k++) {
            for (i32 i = 0; i < countof(refopcodes); i++) {
                r |= (u32)(fn->code[k].op == refopcodes[i]) << i;
            }
        }
    }
    return r;
}


// Function bodies

// A value of typed reference type t: ref.func of a function of the
// type, or for a nullable one sometimes ref.null.
static void genrefconst(Gen *g, u8 t)
{
    Module *m = g->m;
    i32     cand[MAXFUNCS];
    i32     n = refcands(m, t, cand);
    if (!nonnull(t) && (!n || chance(g->s, 30))) {
        emit(g, 0xd0, t);
    } else if (n) {
        emit(g, 0xd2, m->nhosts + cand[choose(g->s, n)]);
    } else {
        emit(g, 0xd0, nullableof(t));   // smith never asks for this
        emit(g, 0xd4);
    }
    push(g, t);
}

// The same without input: the first function of the type, or null.
static void genrefzero(Gen *g, u8 t)
{
    Module *m = g->m;
    i32     cand[MAXFUNCS];
    i32     n = refcands(m, t, cand);
    if (!nonnull(t)) {
        emit(g, 0xd0, t);
    } else if (n) {
        emit(g, 0xd2, m->nhosts + cand[0]);
    } else {
        emit(g, 0xd0, nullableof(t));
        emit(g, 0xd4);
    }
    push(g, t);
}

// Set the non-null locals at the top level, first thing, each from an
// expression that reads only the locals already set.
static void initlocals(Gen *g)
{
    Func *f = g->f;
    for (i32 k = 0; k < f->nuser; k++) {
        if (nonnull(f->locals[k])) {
            g->unset |= 1u << (g->ft->np + k);
        }
    }
    for (i32 k = 0; k<f->nuser && !top(g)->dead; k++) {
        u8 t = f->locals[k];
        if (nonnull(t)) {
            genexpr(g, t, 2);
            emit(g, 0x21, g->ft->np + k);
            pop(g, t);
            g->unset &= ~(1u << (g->ft->np + k));
        }
    }
}

// A nullable funcref-family type: funcref or (ref null $t).
static u8 nullref(Gen *g)
{
    Module *m = g->m;
    if (!m->ntypes || chance(g->s, 30)) {
        return T_FUNCREF;
    }
    return (u8)(T_REFNULL | choose(g->s, m->ntypes));
}

// ref.as_non_null yielding the non-null t
static void genasnn(Gen *g, u8 t, i32 d)
{
    u8 n = nullableof(t);
    genexpr(g, n, d-1);
    emit(g, 0xd4);
    pop(g, n);
    push(g, t);
}

// The reference operand of call_ref: (ref $type), or nullable
static void genref(Gen *g, i32 type, i32 d)
{
    u8 rt = (u8)((chance(g->s, 50) ? T_REF : T_REFNULL) | type);
    genexpr(g, rt, d-1);
    pop(g, rt);
}

// call_ref of a type with the one result t
static void gencallref(Gen *g, u8 t, i32 d)
{
    Module *m = g->m;
    i32     n = 0;
    for (i32 i = 0; i < m->ntypes; i++) {
        n += m->types[i].nr==1 && m->types[i].r[0]==t;
    }
    if (!n) {
        genleaf(g, t);
        return;
    }
    i32 k = choose(g->s, n);
    for (i32 i = 0; i < m->ntypes; i++) {
        Type *ft = m->types + i;
        if (ft->nr==1 && ft->r[0]==t && !k--) {
            genargs(g, ft, d);
            genref(g, i, d);
            emit(g, 0x14, i);
            popargs(g, ft);
            push(g, t);
            return;
        }
    }
}

// call_ref as a statement, of any type, its results left or dropped
static void gencallrefs(Gen *g, i32 d)
{
    Module *m = g->m;
    if (!m->ntypes) {
        return;
    }
    i32   type = choose(g->s, m->ntypes);
    Type *ft   = m->types + type;
    genargs(g, ft, d);
    genref(g, type, d);
    emit(g, 0x14, type);
    popargs(g, ft);
    pushresults(g, ft);
    dropresults(g, ft);
}

// br_on_null (or br_on_non_null) to a block, if or function label,
// leaving what falls through: the non-null reference with the label's
// values below it (the label's values less its reference).
static void genbronnull(Gen *g, b32 non, i32 d)
{
    i32    depth = choose(g->s, g->nctl);
    Frame *fr    = g->ctl + g->nctl-1-depth;
    if (fr->kind == K_LOOP) {
        return;                     // back edges are counted (genbr)
    }
    Types ts = labeltypes(fr);
    u8    rt = 0;
    if (non) {
        if (!ts.n || !isref(ts.t[ts.n-1])) {
            return;                 // the label must end in a reference
        }
        rt = nullableof(ts.t[ts.n-1]);
        ts.n--;
    } else {
        rt = nullref(g);
    }
    genvalues(g, ts, d);
    genexpr(g, rt, d-1);
    emit(g, non ? 0xd6 : 0xd5, depth);
    pop(g, rt);
    if (!non) {
        push(g, nonnullof(rt));
    }
    fr->targeted = 1;
    putmark(g, newmark(g, 1));
}

// return_call_ref of a type with the caller's results
static void genretcallref(Gen *g, i32 d)
{
    Module *m = g->m;
    i32     n = 0;
    for (i32 i = 0; i < m->ntypes; i++) {
        n += sameresults(m->types+i, g->ft);
    }
    if (!n) {
        return;
    }
    i32 k = choose(g->s, n);
    for (i32 i = 0; i < m->ntypes; i++) {
        Type *ft = m->types + i;
        if (sameresults(ft, g->ft) && !k--) {
            genargs(g, ft, d);
            genref(g, i, d);
            emit(g, 0x15, i);
            popargs(g, ft);
            terminate(g);
            return;
        }
    }
}

// With config.recurse, the prologue's call through a reference
// (smith_tail.cpp's altprologue, PRO_REF): ref.func of any defined
// function, its type plain or declared, then call_ref of that type, or
// return_call_ref where the results allow, so that the stack runs out
// at CALLR's and TCALLR's frame push too. Now and then the reference
// goes through ref.as_non_null (REFASNN), or through a block's
// br_on_non_null (always taken), or a block runs br_on_null (never
// taken) on another one first, so that each runs once per frame. In
// the blocks an i32 below the branch's values makes them move, as
// BRNONNULL and BRNULL do (xlat.cpp's xbrnull): in place, they would
// be BRNZ64 and BRZ64.
static void refprologue(Gen *g, i32 index)
{
    Module *m      = g->m;
    i32     callee = choose(g->s, m->nfuncs);
    i32     type   = m->funcs[callee].type;
    Type   *ft     = m->types + type;
    b32     tail   = sameresults(ft, g->ft);
    for (i32 i = 0; i < ft->np; i++) {
        genzero(g, ft->p[i]);
    }

    u8   rt  = (u8)(T_REF | type);
    i32  how = choose(g->s, 4);
    Type bt  = {};                  // how 2 and 3: the block's
    bt.nr    = 1;
    bt.r[0]  = how==2 ? (u8)T_I32 : nullableof(rt);
    if (how==3 && addtype(m, bt)<0) {
        how = 1;                    // no room for the block's type
    }

    switch (how) {
    case 2:                         // block (result i32), dropped
        openframe(g, K_BLOCK, bt, 0);
        emit(g, 0x41);
        emit(g, 0x41);
        emit(g, 0xd2, m->nhosts + callee);
        emit(g, 0xd5, 0);
        top(g)->targeted = 1;
        putmark(g, newmark(g, 1));
        emit(g, 0x1a);
        emit(g, 0x1a);
        closeframe(g);
        emit(g, 0x1a);
        pop(g, T_I32);
        break;
    case 3:                         // block (result (ref null t))
        openframe(g, K_BLOCK, bt, 0);
        emit(g, 0x41);
        emit(g, 0xd2, m->nhosts + callee);
        emit(g, 0xd6, 0);
        top(g)->targeted = 1;
        putmark(g, newmark(g, 1));
        emit(g, 0x1a);
        emit(g, 0xd0, bt.r[0]);     // never reached
        closeframe(g);
        rt = bt.r[0];
        break;
    }
    if (how != 3) {
        emit(g, 0xd2, m->nhosts + callee);
        push(g, rt);
    }
    if (how == 1) {
        emit(g, 0xd4);
    }

    emit(g, tail ? 0x15 : 0x14, type);
    pop(g, rt);
    popargs(g, ft);
    m->pcallee[index] = callee;
    m->ptail[index]   = tail;
    m->pkind[index]   = PRO_REF;
    if (tail) {
        terminate(g);
    } else {
        for (i32 i = 0; i < ft->nr; i++) {
            emit(g, 0x1a);
        }
    }
}
