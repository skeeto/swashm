// smith_tail.cpp: smith's tail calls, return_call and return_call_indirect
//
// Included by smith.cpp after smith_simd.cpp. smith_core.cpp's generator
// calls in here when the module allows tail calls (SMITH_TAILCALL in
// Module.features, the first choice when SmithConfig.features has any
// 3.0 feature); without it nothing here runs or chooses, so 2.0 modules
// stay byte for byte what they were.
// - Statements: return_call of any function, defined or imported (the
//   host functions, and with PEER the peer's Wasm functions), and
//   return_call_indirect through a funcref table, whose elements may be
//   any of those too, each with arguments of any type, v128 and
//   references included. genstmt offers them in every frame: the
//   function's own, block, loop and both arms of if, at any depth, and
//   as with return, the frame ends there (the rest is unreachable).
// - The callee's results must equal the caller's (§11.1), so with tail
//   calls about half the function types (tailtype) take the results of
//   an import or an earlier function: self recursion always matches,
//   mutual recursion and imports then often do. return_call_indirect
//   names a type with the caller's results, a new one at times, and
//   the element it reaches may have another type: that traps.
// - Termination is the call budget's: every defined function's
//   prologue spends one entry and returns zeros once it is spent, which
//   tail calls go through like calls, so self, mutual and indirect tail
//   recursion end within the budget's entries. With config.recurse the
//   prologue's call is a return_call half the time when the results
//   match: a cycle of tail calls alone then runs until the fuel is
//   gone, in one frame (tailonly tells fuzz_stack which functions start
//   one), and any plain call on the cycle exhausts the stack. Since the
//   prologue's call never returns, no body runs under config.recurse,
//   so altprologue gives the prologue the other ways too, so that the
//   stack runs out on them: through a table, through the peer and back,
//   and to a host function.
// - The twin: return_call and return_call_indirect cost 1 and what they
//   carry, and end their region (§6.6), as return does (smith.cpp's
//   regioncosts); the callee's entry pays its own region, as after a
//   call.
// - The peer (PEER, with tail calls): a fixed module, generated here and
//   instantiated by the harness in the same store before a module that
//   imports from "peer", so that calls and tail calls cross instances.
//   Its functions tail call among themselves: f0 counts down by self
//   tail recursion (up to 1024 deep), f1 and f2 are mutually tail
//   recursive (up to 512), f3 tail calls through its own table into f4
//   or f5, and f5 stores into, grows and reads the peer's own memory, so
//   a caller that doesn't reload its memory after the switch back reads
//   the wrong one; f6 passes references and a v128 through. A module
//   imports some of f0, f1, f3, f5 and f6 (f6 when it has SIMD); its
//   twin's peer is the peer's twin, whose count the harness adds. With
//   config.recurse a module may also import f7, which stores the
//   function reference it is given in its own second table and tail
//   calls it, type [] -> [], so that a prologue's recursion passes
//   through the peer and back (altprologue).
//
// This is free and unencumbered software released into the public domain.

static b32 sameresults(Type *a, Type *b)
{
    return sameseq(a->r, a->nr, b->r, b->nr);
}

// The type of defined function i, before its type is added: half the
// time with the results of an import or an earlier function.
static Type tailtype(Module *m, Src *s, Type t, i32 i)
{
    i32 n = m->nhosts + i;
    if (!n || !chance(s, 50)) {
        return t;
    }
    Type *src = functype(m, choose(s, n));
    t.nr = src->nr;
    __builtin_memcpy(t.r, src->r, sizeof(t.r));
    return t;
}

// The imports from the peer, after the hosts'.
static void genpeers(Module *m, Src *s)
{
    for (i32 i = 0; i < NPEERS; i++) {
        if ((i!=P_VALS || m->simd) && chance(s, 45)) {
            addimport(m, NHOSTS + i);
        }
    }
    if (m->cfg.recurse && chance(s, 50)) {
        addimport(m, (i32)NHOSTS + P_BOUNCE);    // for altprologue
    }
}

// return_call of a function with the caller's results, if any.
static void genretcall(Gen *g, i32 d)
{
    Module *m   = g->m;
    i32     all = nallfuncs(m);
    i32     n   = 0;
    for (i32 i = 0; i < all; i++) {
        n += sameresults(functype(m, i), g->ft);
    }
    if (!n) {
        return;                     // the caller is defined: never
    }
    i32 k = choose(g->s, n);
    for (i32 i = 0; i < all; i++) {
        Type *ft = functype(m, i);
        if (sameresults(ft, g->ft) && !k--) {
            genargs(g, ft, d);
            emit(g, 0x12, i);
            popargs(g, ft);
            terminate(g);
            return;
        }
    }
}

// return_call_indirect through a funcref table, with a type of the
// caller's results: an existing one, or now and then a new one.
static void genretcalli(Gen *g, i32 d)
{
    Module *m  = g->m;
    i32     ti = picktable(g, T_FUNCREF);
    if (ti < 0) {
        return;
    }
    i32 n = 0;
    for (i32 i = 0; i < m->ntypes; i++) {
        n += sameresults(m->types+i, g->ft);
    }
    i32 type = -1;
    if (!n || chance(g->s, 20)) {
        Type t = {};
        t.np = choose(g->s, MAXPARAMS+1);
        for (i32 i = 0; i < t.np; i++) {
            t.p[i] = valtype(m, g->s);
        }
        t.nr = g->ft->nr;
        __builtin_memcpy(t.r, g->ft->r, sizeof(t.r));
        type = addtype(m, t);
    } else {
        i32 k = choose(g->s, n);
        for (i32 i = 0; i<m->ntypes && type<0; i++) {
            if (sameresults(m->types+i, g->ft) && !k--) type = i;
        }
    }
    if (type < 0) {
        return;                     // the type table is full
    }
    Type *ft = m->types + type;
    genargs(g, ft, d);
    u8 at = tindex(g, ti, d);
    emit(g, 0x13, type, ti);
    pop(g, at);
    popargs(g, ft);
    terminate(g);
}

// With config.recurse, whether the prologue's call to a callee of type
// ft, its zero arguments on the stack, is a return_call.
static b32 tailprologue(Gen *g, Type *ft)
{
    if (!(g->m->features & SMITH_TAILCALL) || !sameresults(ft, g->ft)) {
        return 0;
    }
    return chance(g->s, 50);
}

// With config.recurse, the defined functions (a bit each) whose
// prologue chain is all tail calls, so that calling one recurses in one
// frame until the fuel runs out: a function enters the chain's
// functions each at the same frame, so once each was entered, the stack
// can no longer run out.
static u32 tailonly(Module *m)
{
    u32 r = 0;
    if (!m->cfg.recurse) {
        return r;
    }
    for (i32 i = 0; i < m->nfuncs; i++) {
        u32 seen = 0;
        i32 f    = i;
        for (; f>=0 && m->ptail[f] && !(seen>>f & 1); f = m->pcallee[f]) {
            seen |= 1u << f;
        }
        r |= (u32)(f>=0 && m->ptail[f]) << i;  // came around the cycle
    }
    return r;
}

// The import index of catalog entry c, or -1.
static i32 findimport(Module *m, i32 c)
{
    for (i32 i = 0; i < m->nhosts; i++) {
        if (m->hosts[i] == c) return i;
    }
    return -1;
}

// The function in each slot of funcref table ti once the active element
// segments are in, as an index, or -1 for null (smith keeps them in
// bounds, and generated code never runs before the prologue's call).
static void tableslots(Module *m, i32 ti, i32 *slot)
{
    Table *t = m->tables + ti;
    for (u32 k = 0; k < t->min; k++) {
        slot[k] = -1;
    }
    for (i32 i = 0; i < m->nelems; i++) {
        Elem *e = m->elems + i;
        if (e->mode!=SEG_ACTIVE || e->table!=ti) {
            continue;
        }
        for (i32 k = 0; k < e->n; k++) {
            i32 f = e->items[k];
            if (f < -1) {
                Global *g = m->globals + (-2 - f);
                f = g->initop==0xd2 ? (i32)g->initk : -1;
            }
            slot[e->offset + (u32)k] = f;
        }
    }
}

// Whether defined function f has the plain type [] -> [], the peer's
// f7's (type (func)): with FUNCREFS, one of a declared type, (sub 1
// (func)) or in a rec group, is neither that type nor a subtype of it,
// and f7's return_call_indirect would trap.
static b32 plainvoid(Module *m, i32 f)
{
    i32   t  = m->funcs[f].type;
    Type *ft = m->types + t;
    return !ft->np && !ft->nr && plaindecl(m->decls+t);
}

// With config.recurse and tail calls, maybe call some other way than
// the direct call to a defined function, so that fuzz_stack runs out of
// stack (and fuel) on the other call paths too, a tail call where the
// results allow, else a call:
//   PRO_INDIRECT  through a table slot holding a defined function, at
//                 its own type (TCALLI, CALLI);
//   PRO_PEER      to the peer's f7 (P_BOUNCE) with a reference to a
//                 defined function of plain type [] -> [] (plainvoid),
//                 which f7 stores in its own table and tail calls
//                 through it: both ways switch instances (TCALLX to a
//                 Wasm import, then TCALLI);
//   PRO_HOST      to the host's trap, with 1 so that it traps: a host
//                 function never recurses, but the stack can still run
//                 out at the call (the host path of TCALLX);
//   PRO_REF       with FUNCREFS, through call_ref (smith_refs.cpp's
//                 refprologue: CALLR, TCALLR);
//   PRO_THROW     with EXCEPTIONS, a call that throws once "entries"
//                 reaches a depth (smith_exn.cpp's exnprologue).
// Each keeps the recursion unconditional and the arguments constant
// (PRO_THROW's up to its depth). Returns whether it emitted the call.
// Without FUNCREFS and EXCEPTIONS the input it consumes, and so the
// module, are what they were before M9, and without EXCEPTIONS before
// M10.
static b32 altprologue(Gen *g, i32 index)
{
    Module *m = g->m;
    if (!(m->features & SMITH_TAILCALL)) {
        return 0;
    }
    b32 refs = !!(m->features & SMITH_FUNCREFS);
    b32 exn  = (m->features & SMITH_EXCEPTIONS) && m->ntags;
    i32 c    = choose(g->s, (refs ? 24 : 20) + (exn ? 4 : 0));
    if (c < 10) {
        return 0;                   // the direct call, half the time
    } else if (c >= (refs ? 24 : 20)) {
        exnprologue(g, index);
        return 1;
    } else if (c >= 20) {
        refprologue(g, index);
        return 1;
    }

    if (c < 15) {
        i32 n = 0;
        i32 slots[MAXTABLES][17];
        for (i32 ti = 0; ti < m->ntables; ti++) {
            if (m->tables[ti].type != T_FUNCREF) {
                continue;
            }
            affirm(m->tables[ti].min <= 16);
            tableslots(m, ti, slots[ti]);
            for (u32 k = 0; k < m->tables[ti].min; k++) {
                n += slots[ti][k] >= m->nhosts;
            }
        }
        if (!n) {
            return 0;
        }
        i32 pick = choose(g->s, n);
        for (i32 ti = 0; ti < m->ntables; ti++) {
            if (m->tables[ti].type != T_FUNCREF) {
                continue;
            }
            for (u32 k = 0; k < m->tables[ti].min; k++) {
                if (slots[ti][k]<m->nhosts || pick--) {
                    continue;
                }
                i32   callee = slots[ti][k];
                i32   type   = m->funcs[callee - m->nhosts].type;
                Type *ft     = m->types + type;
                b32   tail   = sameresults(ft, g->ft);
                for (i32 i = 0; i < ft->np; i++) {
                    genzero(g, ft->p[i]);
                }
                u8 at = tableat(m, ti);
                emit(g, at==T_I32 ? 0x41 : 0x42, 0, 0, k);
                push(g, at);
                emit(g, tail ? 0x13 : 0x11, type, ti);
                pop(g, at);
                popargs(g, ft);
                m->pcallee[index] = callee - m->nhosts;
                m->ptail[index]   = tail;
                m->pkind[index]   = PRO_INDIRECT;
                if (tail) {
                    terminate(g);
                } else {
                    for (i32 i = 0; i < ft->nr; i++) {
                        emit(g, 0x1a);
                    }
                }
                return 1;
            }
        }
        affirm(0);
    }

    b32 tail = !g->ft->nr;          // the peer's f7 and trap: no results
    if (c < 18) {
        i32 bounce = findimport(m, (i32)NHOSTS + P_BOUNCE);
        i32 n      = 0;
        for (i32 i = 0; i < m->nfuncs; i++) {
            n += plainvoid(m, i);
        }
        if (bounce<0 || !n) {
            return 0;
        }
        i32 pick   = choose(g->s, n);
        i32 callee = 0;
        for (;; callee++) {
            if (plainvoid(m, callee) && !pick--) break;
        }
        emit(g, 0xd2, m->nhosts + callee);
        push(g, T_FUNCREF);
        emit(g, tail ? 0x12 : 0x10, bounce);
        pop(g, T_FUNCREF);
        m->pcallee[index] = callee;
        m->ptail[index]   = tail;
        m->pkind[index]   = PRO_PEER;
        if (tail) {
            terminate(g);
        }
        return 1;
    }

    i32 trap = findimport(m, H_TRAP);
    if (trap < 0) {
        return 0;
    }
    emit(g, 0x41, 0, 0, 1);
    push(g, T_I32);
    emit(g, tail ? 0x12 : 0x10, trap);
    pop(g, T_I32);
    m->pcallee[index] = -1;
    m->ptail[index]   = tail;
    m->pkind[index]   = PRO_HOST;
    if (tail) {
        terminate(g);
    }
    return 1;
}


// The peer module

// A peer function's generator, as genfunc's, at entry.
static Gen peerfunc(Module *m, Src *s, Arena *a, i32 index, i32 type)
{
    Func *f = m->funcs + index;
    f->type   = type;
    f->code   = alloc<Ins>(a, 64);
    f->labels = alloc<i32>(a, 1);
    f->active = alloc<u8>(a, 64);
    Gen g   = {};
    g.m     = m;
    g.s     = s;
    g.f     = f;
    g.ft    = m->types + type;
    g.nuser = g.ft->np;
    g.left  = 64;
    Frame fr   = {};
    fr.kind    = K_FUNC;
    fr.bt.nr   = g.ft->nr;
    fr.counter = -1;
    __builtin_memcpy(fr.bt.r, g.ft->r, sizeof(fr.bt.r));
    fr.mark    = newmark(&g, 1);
    g.ctl[g.nctl++] = fr;
    putmark(&g, fr.mark);
    return g;
}

static void pemit(Gen *g, i32 op, i64 k = 0)
{
    emit(g, op, 0, 0, k);
}

// if (local 0 == 0) return k: the base case of f0, f1 and f2.
static void peerbase(Gen *g, u8 t, i64 k)
{
    pemit(g, 0x20);
    push(g, t);
    pemit(g, t==T_I32 ? 0x45 : 0x50);
    pop(g, t);
    push(g, T_I32);
    openframe(g, K_IF, Type{}, 0);
    pemit(g, t==T_I32 ? 0x41 : 0x42, k);
    pemit(g, 0x0f);
    terminate(g);
    closeframe(g);
}

// return_call f with (local 0 - 1) & mask.
static void peerstep(Gen *g, u8 t, i64 mask, i32 f)
{
    b32 w = t == T_I64;
    pemit(g, 0x20);
    pemit(g, w ? 0x42 : 0x41, 1);
    pemit(g, w ? 0x7d : 0x6b);
    pemit(g, w ? 0x42 : 0x41, mask);
    pemit(g, w ? 0x83 : 0x71);
    emit(g, 0x12, f);
    terminate(g);
}

static void genpeer(Module *m, Arena *a)
{
    static Type types[] = {
        {{T_I32}, {T_I32}, 1, 1, 0},
        {{T_I64}, {T_I64}, 1, 1, 0},
        {{T_I32, T_I32}, {T_I32}, 2, 1, 0},
        {{T_FUNCREF, T_EXTERNREF, T_V128, T_F64},
         {T_V128, T_EXTERNREF, T_FUNCREF, T_F64}, 4, 4, 0},
        {{}, {}, 0, 0, 0},
        {{T_FUNCREF}, {}, 1, 0, 0},
    };
    Src s     = {};
    i32 tint  = addtype(m, types[0]);
    i32 tlong = addtype(m, types[1]);
    i32 tpair = addtype(m, types[2]);
    i32 tvals = addtype(m, types[3]);
    i32 tvoid = addtype(m, types[4]);
    i32 tref  = addtype(m, types[5]);
    m->simd      = 1;
    m->hasmem    = 1;
    m->memmin    = 1;
    m->memhasmax = 1;
    m->memmax    = 3;
    m->ntables   = 2;
    m->tables[0].type   = T_FUNCREF;
    m->tables[0].min    = 2;
    m->tables[0].hasmax = 1;
    m->tables[0].max    = 2;
    m->tables[1].type   = T_FUNCREF;
    m->tables[1].min    = 1;
    m->tables[1].hasmax = 1;
    m->tables[1].max    = 1;
    m->nelems            = 1;
    m->elems[0].type     = T_FUNCREF;
    m->elems[0].n        = 2;
    m->elems[0].items[0] = 4;
    m->elems[0].items[1] = 5;
    m->special           = 0;
    m->nglobals          = 1;
    m->globals[0].type   = T_I32;
    m->globals[0].mut    = 1;
    m->globals[0].initop = 0x41;
    m->start             = -1;
    m->nfuncs            = 8;

    Gen g = peerfunc(m, &s, a, 0, tint);        // f0: count down
    peerbase(&g, T_I32, 7);
    peerstep(&g, T_I32, 1023, 0);
    emit(&g, 0x0b);

    for (i32 i = 1; i <= 2; i++) {              // f1, f2: even, odd
        g = peerfunc(m, &s, a, i, tlong);
        peerbase(&g, T_I64, i==1);
        peerstep(&g, T_I64, 511, 3 - i);
        emit(&g, 0x0b);
    }

    g = peerfunc(m, &s, a, 3, tpair);           // f3: through the table
    emit(&g, 0x20, 0);
    emit(&g, 0x20, 1);
    emit(&g, 0x20, 1);
    pemit(&g, 0x41, 1);
    pemit(&g, 0x71);
    emit(&g, 0x13, tpair, 0);
    terminate(&g);
    emit(&g, 0x0b);

    g = peerfunc(m, &s, a, 4, tpair);           // f4: add
    emit(&g, 0x20, 0);
    emit(&g, 0x20, 1);
    pemit(&g, 0x6a);
    emit(&g, 0x0b);

    g = peerfunc(m, &s, a, 5, tpair);           // f5: the peer's memory
    emit(&g, 0x20, 1);                          // [b & 252] = a
    pemit(&g, 0x41, 252);
    pemit(&g, 0x71);
    emit(&g, 0x20, 0);
    emit(&g, 0x36, 2, 0, 0);
    emit(&g, 0x20, 1);                          // grow by bit 8 of b
    pemit(&g, 0x41, 8);
    pemit(&g, 0x76);
    pemit(&g, 0x41, 1);
    pemit(&g, 0x71);
    emit(&g, OP_DYN, DYN_MEMGROW, 0, (i64)memcap(m));
    pemit(&g, 0x40);
    pemit(&g, 0x1a);
    pemit(&g, 0x3f);                            // size + [b & 252]
    emit(&g, 0x20, 1);
    pemit(&g, 0x41, 252);
    pemit(&g, 0x71);
    emit(&g, 0x28, 2, 0, 0);
    pemit(&g, 0x6a);
    emit(&g, 0x0b);

    g = peerfunc(m, &s, a, 6, tvals);           // f6: values through
    emit(&g, 0x20, 2);
    emit(&g, 0x20, 1);
    emit(&g, 0x20, 0);
    emit(&g, 0x20, 3);
    emit(&g, 0x0b);

    g = peerfunc(m, &s, a, 7, tref);            // f7: bounce back
    pemit(&g, 0x41, 0);
    emit(&g, 0x20, 0);
    emit(&g, 0x26, 1);
    pemit(&g, 0x41, 0);
    emit(&g, 0x13, tvoid, 1);
    terminate(&g);
    emit(&g, 0x0b);
}
