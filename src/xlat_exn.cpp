// xlat_exn.cpp: translation of exception handling (M10, §11.7)
//
// The hooks xtry and xthrow, timed as defs.cpp states, and the reference
// maps: a try_table's Catch entry and clause branch cells, THROW and
// THROWREF, the traced-temp stack (RefNode), a RefMap at every pause
// point of a function holding a traced temp, and Code.reflocals; all
// built in scratch and copied to perm with the offset map by xfinish.
// Owner: M10 exnfront, who also owns, for M10, the parts of xlat.cpp,
// valid.cpp and module.cpp that exception handling needs (§17, M10
// contract).
//
// try_table emits nothing of its own. Its range starts after the
// materialization a block entry needs and ends where its end's hook
// begins, and both bounds are fusion barriers, so no instruction
// straddles one. Each clause's branch cell, in a fixed scratch block of
// its entry, joins its label like a branch with origin 0: a forward
// label patches it and gives it a site; a bound loop label gives its
// position, and its chain's cost, now if the chain closed, else from a
// site opened at the label's base, so it gets the chain's cost when it
// closes. xfinish raises a cost of 0 to 1 where the verifier needs it,
// at a landing at or before the start or inside the range, which only a
// chain with no instruction can give.
//
// Traced temps (vttraced: exnref, (ref exn)) are tracked as valid.cpp
// pushes them: an instruction's first push in live code of a traced
// entry, a pending constant materialized first, adds a node over the
// top one, and its later ones extend that node (refgrp), so a call's or
// an end's traced results are one node whatever their number (§5.5's
// perm row), its untraced entries between them scanned conservatively
// (defs.cpp). Each push first pops the nodes at or above its slot, as
// does each map, against x->top: the entries there are gone, and a node
// straddling it shrinks. A node no map names yet (refnew) changes in
// place, another by a new copy. The spans, and so the collector's work,
// depend on the pushes and pops alone, never on where maps fall, which
// differs in plain mode, nor on the mode's kinds of entry; local.get of
// a traced local copies (xlocal). A loop gives its traced params a node
// as it opens, since its label writes them with no push to follow
// (xrefloop). Maps start once a node exists, when the offset map so far
// supplies the earlier pause points, which held none. A map at a cell
// takes the latest state there: an op's start, at its hook, after its
// operands; a call's return cell, at the next instruction's step, after
// its results; any change between two states at one cell emits nothing,
// so only drops dead values or pushes values already in place.
//
// This is free and unencumbered software released into the public domain.

// Room for one more of n entries of a growing scratch array, doubling
// into a new block; 0 after recording OOM.
template<typename T>
static T *xgrow(Xlat *x, T *a, i32 n, i32 *cap)
{
    if (n < *cap) {
        return a;
    }
    i32 c = *cap ? 2**cap : 16;
    T  *r = makeback<T>(x->scratch, c);
    if (!r) {
        fail(x->err, SWASHM_OOM, "out of memory");
        return 0;
    }
    xcpy(r, a, n*(iz)sizeof(T));
    *cap = c;
    return r;
}

// The slots of tag's parameters.
static i32 xtagslots(swashm_Module *m, u32 tag)
{
    DefType *d = m->types + m->tagtypes[tag];
    i32      n = 0;
    for (i32 i = 0; i < d->nparams; i++) {
        n += vtwidth(d->vals[i]);
    }
    return n;
}


// Reference maps

// A new node over the top one, the newest; -1 after recording OOM.
static i32 xrefnode(Xlat *x, u16 slot, u16 n)
{
    Xstate  *t     = x->t;
    RefNode *nodes = xgrow(x, t->nodes, t->nnodes, &t->capnodes);
    if (!nodes) {
        return -1;
    }
    t->nodes = nodes;
    t->nodes[t->nnodes] = RefNode{slot, n, t->reftop};
    t->reftop = t->refnew = t->nnodes++;
    return t->reftop;
}

// The top node now spans n slots: in place if no map names it, else as
// a new copy, which keeps its instruction's group.
static void xrefset(Xlat *x, u16 n)
{
    Xstate  *t = x->t;
    RefNode *r = t->nodes + t->reftop;
    if (t->refnew == t->reftop) {
        r->n = n;
        return;
    }
    b32 grp = t->refgrp == t->reftop;
    t->reftop = r->up;
    i32 c = xrefnode(x, r->slot, n);
    t->refgrp = grp ? c : t->refgrp;
}

// Pop the nodes at or above top, shrinking one straddling it.
static void xrefsync(Xlat *x, i32 top)
{
    Xstate *t = x->t;
    while (t->reftop>=0 && t->nodes[t->reftop].slot>=top) {
        if (t->refnew == t->reftop) {
            t->refnew = -1;
        }
        t->reftop = t->nodes[t->reftop].up;
    }
    if (t->reftop < 0) {
        return;
    }
    RefNode *r = t->nodes + t->reftop;
    if (r->slot+r->n <= top) {
        return;
    }
    xrefset(x, (u16)(top - r->slot));
}

static void xrefappend(Xlat *x, i32 cell, i32 top)
{
    Xstate *t = x->t;
    if (t->nmaps && t->maps[t->nmaps-1].cell==cell) {
        t->maps[t->nmaps-1].top = top;      // the later state
        t->refnew = -1;
        return;
    }
    affirm(!t->nmaps || t->maps[t->nmaps-1].cell<cell);
    t->refnew = -1;                         // named: fixed from here
    RefMap *maps = xgrow(x, t->maps, t->nmaps, &t->capmaps);
    if (maps) {
        t->maps = maps;
        t->maps[t->nmaps++] = RefMap{cell, top};
    }
}

// The first node: every pause point so far, from the offset map, gets
// an empty map.
static void xrefbackfill(Xlat *x)
{
    Xstate *t   = x->t;
    i32     at  = 0;
    for (i32 i = 0; i < t->nmap;) {
        u32 delta = 0;
        for (i32 s = 0;; s += 7) {
            u8 b = t->map[i++];
            delta |= (u32)(b & 0x7f) << s;
            if (!(b & 0x80)) {
                break;
            }
        }
        while (t->map[i++] & 0x80) {}       // the byte offset's delta
        at += (i32)delta;
        u64 op    = t->ir[at].op;
        u32 flags = irinfo[op].flags;
        if (flags & (CHARGES|CALLS)) {
            xrefappend(x, at, -1);
        }
        if ((flags & CALLS) && !(flags & TERMINATOR)) {
            xrefappend(x, at + irformats[irinfo[op].format].cells, -1);
        }
    }
}

// valid.cpp's pushes: entry e is new on top. Every traced push gets a
// node, whatever its kind: a pending constant (ref.null exn, or a
// local.tee of one) goes home first, as in plain mode, where it is
// already a temp, so both modes build the same nodes.
static void xrefpush(Xlat *x, Operand *e)
{
    Xstate *t = x->t;
    Ctl    *c = x->ctl + x->nctl - 1;
    xrefsync(x, e->slot);
    if (!vttraced(e->type) || t->dead || c->unreachable || c->dead ||
        x->err->status) {
        return;
    }
    xmat(x, e);
    if (!t->nnodes) {
        xrefbackfill(x);
    }
    if (t->reftop>=0 && t->reftop==t->refgrp && t->refat==x->at) {
        RefNode *r = t->nodes + t->reftop;  // below e->slot, by the sync
        xrefset(x, (u16)(e->slot + 1 - r->slot));
        return;
    }
    t->refgrp = xrefnode(x, e->slot, 1);
    t->refat  = x->at;
}

// A loop c opens, its params home: the traced ones get a node, whatever
// their kind and type on entry (a constant, or nullexnref retyped). Its
// label's edges and clause landings write them, with no push to follow,
// unlike any other label's, whose results are pushed at its end.
static void xrefloop(Xlat *x, Ctl *c)
{
    Xstate *t  = x->t;
    i32     lo = -1;
    i32     hi = -1;
    for (i32 k = 0; k < c->nparams; k++) {
        Operand *e = xopd(x, k);
        if (vttraced(e->type)) {
            hi = hi<0 ? e->slot+1 : hi;
            lo = e->slot;
        }
    }
    if (lo<0 || x->err->status) {
        return;
    }
    xrefsync(x, lo);
    if (!t->nnodes) {
        xrefbackfill(x);
    }
    xrefnode(x, (u16)lo, (u16)(hi - lo));
    t->refgrp = -1;
}

// The map at cell: the stack's traced temps now.
static void xrefmap(Xlat *x, i32 cell)
{
    Xstate *t = x->t;
    if (t->nnodes) {
        xrefsync(x, x->top);
        xrefappend(x, cell, t->reftop);
    }
}

// A pending return cell gets its map, the results now pushed.
static void xrefstep(Xlat *x)
{
    Xstate *t = x->t;
    if (t->retcell >= 0) {
        i32 cell = t->retcell;
        t->retcell = -1;
        xrefmap(x, cell);
    }
}

// The op at cell has just got its offset map entry (xmapadd): a pause
// point if it charges or calls, and a call's return cell is another.
static void xrefop(Xlat *x, i32 cell)
{
    Xstate *t     = x->t;
    u64     op    = t->ir[cell].op;
    u32     flags = irinfo[op].flags;
    if (t->retcell>=0 && t->retcell<=cell) {
        xrefstep(x);
    }
    if (flags & (CHARGES|CALLS)) {
        xrefmap(x, cell);
    }
    if ((flags & CALLS) && !(flags & TERMINATOR)) {
        t->retcell = cell + irformats[irinfo[op].format].cells;
    }
}

// The last instruction, a branch at cell, moves (xaddbr): its map goes.
static void xrefunmap(Xlat *x, i32 cell)
{
    Xstate *t = x->t;
    if (t->nmaps && t->maps[t->nmaps-1].cell==cell) {
        t->nmaps--;
    }
}


// Hooks

// xbegin's part: the traced params and locals, as spans. One covers
// every traced param, since a type shared by many functions could
// otherwise cost O(params) per function, each a few bytes; a declared
// local's run is at most one per local entry, each at least 2 bytes.
static void xexnbegin(Xlat *x, ValType *locals, i32 nlocals, i32 nparams)
{
    Xstate *t = x->t;
    if (!t) {
        return;
    }
    t->trycur  = -1;
    t->reftop  = -1;
    t->refnew  = -1;
    t->refgrp  = -1;
    t->retcell = -1;
    i32 n = 0;
    for (i32 i = 0; i < nlocals; i++) {
        n += vttraced(locals[i]);
    }
    if (!n) {
        return;
    }
    t->reflocals = makeback<RefSpan>(x->scratch, n);
    if (!t->reflocals) {
        fail(x->err, SWASHM_OOM, "out of memory");
        return;
    }
    RefSpan *r = 0;                         // the last span
    for (i32 i = 0, slot = 0; i < nlocals; i++) {
        if (!vttraced(locals[i])) {
            // a gap, which only the params' span bridges
        } else if (r && (i<nparams || r->slot+r->n==slot)) {
            r->n = (u16)(slot + 1 - r->slot);
        } else {
            r  = t->reflocals + t->nreflocals++;
            *r = RefSpan{(u16)slot, 1};
        }
        slot += vtwidth(locals[i]);
    }
}

// Nothing fuses across here: a try_table's range bound.
static void xbarrier(Xlat *x)
{
    Xstate *t = x->t;
    xaccpick(x);
    t->cand = -1;
    t->last = -1;
    t->prev = -1;
}

// A clause's branch cell br, outside the IR, to frame g's label.
static void xclause(Xlat *x, Cell *br, Ctl *g)
{
    Xstate *t = x->t;
    Label  *l = &xframeof(x, g)->label;
    if (g->op != CTL_LOOP) {
        xedgeat(x, br, 0, l, 0);
        return;
    }
    br->br.disp = l->pos;
    if (l->closed) {
        br->br.cost = (u16)l->chain;
        return;
    }
    Site *s = xsite(x, br, SITE_BR);        // the chain's cost, at its
    if (s) {                                //   close: from l's base
        if (!t->open) {
            t->openbase = l->base;
        }
        affirm(t->openbase <= l->base);
        s->base = l->base;
        s->next = t->open;
        t->open = s;
    }
}

static void xtry(Xlat *x, Ctl *c, TryClause *clauses, i32 n)
{
    Xstate *t = x->t;
    if (t->dead) {
        c->dead = 1;
        return;
    }
    xpeak(x, x->top);
    Xframe *f = xframenew(x, c);
    if (!f) {
        return;
    }
    xunalias(x);
    Clause *cl = n ? makeback<Clause>(x->scratch, n) : 0;
    Xcatch *ks = xgrow(x, t->catches, t->ncatches, &t->capcatches);
    if (n && !cl) {
        fail(x->err, SWASHM_OOM, "out of memory");
    }
    if (x->err->status) {
        return;
    }
    xbarrier(x);
    t->catches = ks;
    Xcatch *k = ks + t->ncatches;
    *k = Xcatch{};
    k->k.start    = xhere(x);
    k->k.end      = k->k.start;
    k->k.parent   = t->trycur;
    k->k.nclauses = n;
    k->clauses    = cl;
    f->catchx     = t->ncatches++;
    t->trycur     = f->catchx;
    t->nclauses  += n;
    for (i32 i = 0; i < n; i++) {
        Ctl *g    = x->ctl + clauses[i].target;
        u8   kind = clauses[i].kind;
        i32  span = kind==CL_CATCHREF || kind==CL_CATCHALLREF;
        if (kind==CL_CATCH || kind==CL_CATCHREF) {
            span += xtagslots(x->m, clauses[i].tag);
        }
        cl[i].kind = kind;
        cl[i].tag  = clauses[i].tag;
        cl[i].br.br.x = g->base;
        xpeak(x, g->base + span);
        xclause(x, &cl[i].br, g);
    }
}

// xend's part for a try_table, first: its range ends here.
static void xexnend(Xlat *x, Ctl *c)
{
    Xstate *t = x->t;
    Xframe *f = xframeof(x, c);
    if (f->catchx < 0) {
        return;
    }
    xbarrier(x);
    Xcatch *k = t->catches + f->catchx;
    k->k.end  = xhere(x);
    t->trycur = k->k.parent;
}

// THROW base, tag, its payload materialized in its home slots like call
// arguments, or THROWREF of the exnref on top; either ends the block.
static void xthrow(Xlat *x, i32 wasmop, u32 tag)
{
    Xstate *t = x->t;
    if (t->dead) {
        return;
    }
    xpeak(x, x->top);
    xtick(x);
    if (wasmop == WOP_THROWREF) {
        u16 s = xloc(x, xopd(x, 0));
        xemit(x, IR_THROWREF)[1].r.a = s;
    } else {
        i32 np   = x->m->types[x->m->tagtypes[tag]].nparams;
        i32 base = np ? xopd(x, np-1)->slot : x->top;
        for (i32 k = 0; k < np; k++) {
            xmat(x, xopd(x, k));
        }
        xpeak(x, base + xtagslots(x->m, tag));
        Cell *c = xemit(x, IR_THROW);
        c[1].ri.d = (u16)base;
        c[1].ri.i = (i32)tag;
    }
    xdiscard(x);
    xtransfer(x);
}


// The tables into perm, after the offset map. Returns 0 on OOM.
static b32 xexnfinish(Xlat *x)
{
    Xstate *t = x->t;
    Code   *c = x->code;
    Arena  *p = x->perm;
    // An empty table allocates nothing: an injected failure there would
    // fire and be ignored (gate-oom)
    if (t->ncatches) {
        c->catches = make<Catch>(p, t->ncatches);
        c->clauses = t->nclauses ? make<Clause>(p, t->nclauses) : 0;
        if (!c->catches || (t->nclauses && !c->clauses)) {
            fail(x->err, SWASHM_OOM, "out of memory");
            return 0;
        }
        c->ncatches = t->ncatches;
        c->nclauses = t->nclauses;
        for (i32 i = 0, j = 0; i < t->ncatches; i++) {
            Xcatch *k = t->catches + i;
            c->catches[i] = k->k;
            c->catches[i].clause = j;
            for (i32 q = 0; q < k->k.nclauses; q++, j++) {
                Clause cl = k->clauses[q];
                i32    to = cl.br.br.disp;
                if (!cl.br.br.cost && (to<=k->k.start || to<k->k.end)) {
                    cl.br.br.cost = 1;         // a backward edge pays
                }
                c->clauses[j] = cl;
            }
        }
    }
    if (t->nnodes) {
        c->refnodes = make<RefNode>(p, t->nnodes);
        c->refmaps  = t->nmaps ? make<RefMap>(p, t->nmaps) : 0;
        if (!c->refnodes || (t->nmaps && !c->refmaps)) {
            fail(x->err, SWASHM_OOM, "out of memory");
            return 0;
        }
        xcpy(c->refnodes, t->nodes, t->nnodes*(iz)sizeof(RefNode));
        xcpy(c->refmaps, t->maps, t->nmaps*(iz)sizeof(RefMap));
        c->nrefnodes = t->nnodes;
        c->nrefmaps  = t->nmaps;
    }
    if (t->nreflocals) {
        c->reflocals = make<RefSpan>(p, t->nreflocals);
        if (!c->reflocals) {
            fail(x->err, SWASHM_OOM, "out of memory");
            return 0;
        }
        xcpy(c->reflocals, t->reflocals, t->nreflocals*(iz)sizeof(RefSpan));
        c->nreflocals = t->nreflocals;
    }
    return 1;
}
