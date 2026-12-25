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
// place, another by a new copy. A new node that would repeat the one
// popped last, its span and the node below, is that node again
// (refgone), so a push that only replaces the top, as after a debug
// module's PROBE named it, costs no node. The spans, and so the
// collector's work, depend on the pushes and pops alone, never on where
// maps fall, which differs in plain mode, nor on the mode's kinds of
// entry; local.get of a traced local copies (xlocal). A loop gives its
// traced params a node as it opens, since its label writes them with no
// push to follow (xrefloop). Maps start once a node exists, when the
// offset map so far supplies the earlier pause points, which held none.
// A map at a cell takes the latest state there: an op's start, at its
// hook, after its operands; a call's return cell, at the next
// instruction's step, after its results. A return cell keeps its map: an
// op that would start there with other values, since what changed them
// emitted nothing, gets its own cell (xrefsplit), and fusions that would
// move one there don't happen (xrefclash), so plain and optimized
// translations have the same pause points, whose maps name the same
// values and count as many.
//
// In a GC module (M11, §11.8, owner M11 xlat) the maps are exact: every
// vtgctraced type is traced, nodes and spans carry patterns (pats,
// spanpats; -1, or the type's from m->typepats when an instruction's
// traced pushes have gaps: xrefgroup), each map counts the traced Wasm
// values at it (cnt, mapwasm), and a traced local may be aliased, its
// value in the local, with no node. When one such alias must go home,
// all go, and the nodes above the deepest are rebuilt around them in
// slot order (xrefmatall). Maps start at the first traced push, an
// alias's included, so a function may have maps and no nodes.
//
// This is free and unencumbered software released into the public domain.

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

// Is a value of type t traced here: in a GC module (M11, §11.8) every
// type vtgctraced accepts, whose maps are exact, else exnref and (ref
// exn) alone, as M10's.
static b32 xtraced(Xlat *x, ValType t)
{
    return x->t->gc ? vtgctraced(x->m, t) : vttraced(t);
}

// A new node over the top one, with pattern pat (GC modules; -1 every
// slot traced): the node popped last if it is the same, still free if
// it was, else the newest; -1 after recording OOM.
static i32 xrefnode(Xlat *x, u16 slot, u16 n, i32 pat)
{
    Xstate  *t = x->t;
    i32      g = t->refgone;
    if (g>=0 && t->nodes[g].up==t->reftop && t->nodes[g].slot==slot &&
        t->nodes[g].n==n && (!t->gc || t->pats[g]==pat)) {
        t->refgone = -1;                    // the same node again
        t->reftop  = g;
        t->refnew  = t->gonefree ? g : -1;
        t->refgrp  = t->refgrp==g ? -1 : t->refgrp;
        return g;
    }
    RefNode *nodes = xgrow(x, t->nodes, t->nnodes, &t->capnodes);
    if (!nodes) {
        return -1;
    }
    t->nodes = nodes;
    if (t->gc) {
        i32 *pats = xgrow(x, t->pats, t->nnodes, &t->cappats);
        if (!pats) {
            return -1;
        }
        t->pats = pats;
        t->pats[t->nnodes] = pat;
    }
    t->nodes[t->nnodes] = RefNode{slot, n, t->reftop};
    t->reftop = t->refnew = t->nnodes++;
    return t->reftop;
}

// The top node's pattern, -1 outside GC modules.
static i32 xrefpat(Xlat *x, i32 node)
{
    Xstate *t = x->t;
    return t->gc ? t->pats[node] : -1;
}

// The top node now spans n slots from slot with pattern pat: in place if
// no map names it, else as a new copy, which keeps its instruction's
// group.
static void xrefshape(Xlat *x, u16 slot, u16 n, i32 pat)
{
    Xstate  *t = x->t;
    RefNode *r = t->nodes + t->reftop;
    if (t->refnew == t->reftop) {
        r->slot = slot;
        r->n    = n;
        if (t->gc) {
            t->pats[t->reftop] = pat;
        }
        return;
    }
    b32 grp = t->refgrp == t->reftop;
    t->reftop = r->up;
    i32 c = xrefnode(x, slot, n, pat);
    t->refgrp = grp ? c : t->refgrp;
}

// The top node now spans n slots.
static void xrefset(Xlat *x, u16 n)
{
    Xstate *t = x->t;
    xrefshape(x, t->nodes[t->reftop].slot, n, xrefpat(x, t->reftop));
}

// Pop the nodes at or above top, shrinking one straddling it to end with
// its last traced slot below: a pattern still describes its node's
// prefix. One with none left is popped too, or a collection would look at
// it for nothing, and a frame could hold 60,000 of them, each what was
// left of a call's results.
static void xrefsync(Xlat *x, i32 top)
{
    Xstate *t = x->t;
    while (t->reftop >= 0) {
        RefNode *r = t->nodes + t->reftop;
        if (r->slot+r->n <= top) {
            return;
        }
        i32 n = r->slot>=top ? 0 : patlen(x->m, xrefpat(x, t->reftop),
                                          top - r->slot);
        if (n) {
            xrefset(x, (u16)n);
            return;
        }
        t->refgone  = t->reftop;
        t->gonefree = t->refnew == t->reftop;
        if (t->refnew == t->reftop) {
            t->refnew = -1;
        }
        t->reftop = r->up;
    }
}

// GC modules: the traced values on the Wasm operand stack now, whatever
// their kind (a temp, an alias, a pending constant), counted at each
// push by the type pushed (CodeGc.mapwasm). 0 elsewhere.
static i32 xrefcount(Xlat *x)
{
    Xstate *t = x->t;
    return t->gc && x->nopd ? t->cnt[x->nopd] : 0;
}

static void xrefappend(Xlat *x, i32 cell, i32 top, i32 wasm)
{
    Xstate *t = x->t;
    if (t->nmaps && t->maps[t->nmaps-1].cell==cell) {
        t->maps[t->nmaps-1].top = top;      // the later state
        if (t->gc) {
            t->mapwasm[t->nmaps-1] = wasm;
        }
        t->refnew = -1;
        return;
    }
    affirm(!t->nmaps || t->maps[t->nmaps-1].cell<cell);
    t->refnew = -1;                         // named: fixed from here
    RefMap *maps  = xgrow(x, t->maps, t->nmaps, &t->capmaps);
    i32    *wasms = 0;
    if (maps && t->gc) {
        t->maps = maps;
        wasms   = xgrow(x, t->mapwasm, t->nmaps, &t->capwasm);
        if (!wasms) {
            return;
        }
        t->mapwasm = wasms;
        t->mapwasm[t->nmaps] = wasm;
    }
    if (maps) {
        t->maps = maps;
        t->maps[t->nmaps++] = RefMap{cell, top};
    }
}

// The first traced value (M10: the first node): every pause point so
// far, from the offset map, gets an empty map.
static void xrefbackfill(Xlat *x)
{
    Xstate *t   = x->t;
    i32     at  = 0;
    t->mapping  = 1;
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
        if (flags & PAUSES) {
            xrefappend(x, at, -1, 0);
        }
        if ((flags & CALLS) && !(flags & TERMINATOR)) {
            xrefappend(x, at + irformats[irinfo[op].format].cells, -1, 0);
        }
    }
}

// GC modules: is bit k of pattern pat set?
static b32 xrefbit(Xlat *x, i32 pat, i32 k)
{
    swashm_Module *m = x->m;
    return pat>=0 && pat+k/32<m->nrefbits && (m->refbits[pat+k/32]>>(k%32) & 1);
}

// The type pattern the next pushes of this instruction may take (GC
// modules): an else's params or an end's results, by the block type,
// and a call's results, from base. A node over them with a gap between
// traced values takes the type's pattern, so one node serves them all
// (§5.5's perm row).
static void xrefgroup(Xlat *x, i32 base, i32 type, b32 results)
{
    Xstate        *t = x->t;
    swashm_Module *m = x->m;
    if (!t->gc) {
        return;
    }
    t->gat   = x->at;
    t->gbase = base;
    t->gpat  = type>=0 && m->typepats ? m->typepats[2*type + results] : -1;
}

// valid.cpp's pushes: entry e is new on top. An alias joins its local's
// others (xlink). Every traced push gets a node, whatever its kind: a
// pending constant (ref.null exn, or a local.tee of one) goes home
// first, as in plain mode, where it is already a temp, so both modes
// build the same nodes. In a GC module an alias of a traced local gets
// none: its value lives in the local, which reflocals traces, and the
// count says it is there. An alias of another goes home too: an elided
// cast made its i31ref an anyref, whose word the exception collector may
// take for a handle, so both modes must show it that word.
static void xrefpush(Xlat *x, Operand *e)
{
    Xstate *t = x->t;
    Ctl    *c = x->ctl + x->nctl - 1;
    if (e->kind == E_LOCAL) {
        xlink(x, e);
    }
    xrefsync(x, e->slot);
    b32 traced = xtraced(x, e->type);
    if (t->gc) {
        while (x->nopd >= t->capcnt) {      // every entry, cnt[0] unused
            i32 *cnt = xgrow(x, t->cnt, t->capcnt, &t->capcnt);
            if (!cnt) {
                return;
            }
            t->cnt = cnt;
        }
        i32 *cnt = t->cnt;
        cnt[x->nopd] = (x->nopd>1 ? cnt[x->nopd-1] : 0) + traced;
    }
    if (!traced || t->dead || c->unreachable || c->dead || x->err->status) {
        return;
    }
    if (t->gc && e->kind==E_LOCAL && t->tslot && t->tslot[e->local]) {
        if (!t->mapping) {
            xrefbackfill(x);
        }
        return;
    }
    xmat(x, e);
    if (!t->mapping) {
        xrefbackfill(x);
    }
    if (t->reftop>=0 && t->reftop==t->refgrp && t->refat==x->at) {
        RefNode *r = t->nodes + t->reftop;  // below e->slot, by the sync
        if (!t->gc || (t->pats[t->reftop]<0 && r->slot+r->n==e->slot)) {
            xrefset(x, (u16)(e->slot + 1 - r->slot));
            return;
        }
        i32 base = t->gbase;
        if (t->gat==x->at && base<=r->slot &&
            xrefbit(x, t->gpat, e->slot - base)) {
            xrefshape(x, (u16)base, (u16)(e->slot + 1 - base), t->gpat);
            return;
        }
    }
    t->refgrp = xrefnode(x, e->slot, 1, -1);
    t->refat  = x->at;
}

// GC modules: nodes for the traced temps among the top n entries,
// deepest first, one per run of adjacent traced slots.
static void xrefruns(Xlat *x, i32 n)
{
    Xstate *t = x->t;
    for (i32 k = n-1; k >= 0; k--) {
        Operand *e = xopd(x, k);
        if (!xtraced(x, e->type)) {
            continue;
        }
        RefNode *r = t->reftop>=0 ? t->nodes+t->reftop : 0;
        if (r && t->refnew==t->reftop && t->pats[t->reftop]<0 &&
            r->slot+r->n==e->slot) {
            r->n++;
        } else {
            xrefnode(x, e->slot, 1, -1);
        }
    }
}

// A loop c opens, its params home: the traced ones get a node, whatever
// their kind and type on entry (a constant, or nullexnref retyped). Its
// label's edges and clause landings write them, with no push to follow,
// unlike any other label's, whose results are pushed at its end. In a GC
// module the node is exact: one -1 node when the traced params are
// adjacent, else one with the block type's pattern from the first
// param, else one per run.
static void xrefloop(Xlat *x, Ctl *c)
{
    Xstate *t  = x->t;
    i32     lo = -1;
    i32     hi = -1;
    i32     n  = 0;
    for (i32 k = 0; k < c->nparams; k++) {
        Operand *e = xopd(x, k);
        if (xtraced(x, e->type)) {
            hi = hi<0 ? e->slot+1 : hi;
            lo = e->slot;
            n++;
        }
    }
    if (lo<0 || x->err->status) {
        return;
    }
    xrefsync(x, lo);
    if (!t->mapping) {
        xrefbackfill(x);
    }
    i32 pat = -1;
    if (t->gc && n!=hi-lo && c->bt==BT_TYPE && x->m->typepats) {
        pat = x->m->typepats[2*c->type];
    }
    if (!t->gc || n==hi-lo) {
        xrefnode(x, (u16)lo, (u16)(hi - lo), -1);
    } else if (xrefbit(x, pat, lo - c->base)) {
        xrefsync(x, c->base);
        xrefnode(x, c->base, (u16)(hi - c->base), pat);
    } else {
        xrefruns(x, c->nparams);
    }
    t->refgrp = -1;
}

// The map at cell: the stack's traced temps now.
static void xrefmap(Xlat *x, i32 cell)
{
    Xstate *t = x->t;
    if (t->mapping) {
        xrefsync(x, x->top);
        xrefappend(x, cell, t->reftop, xrefcount(x));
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
    if (flags & PAUSES) {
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

// Does a map made now keep alive what map i does, at the same cost? If
// its top node is i's: a node that a map names never changes, nor do
// those below it, and nothing fills their slots again without emitting.
// In a GC module only if it counts as many values, too, since an alias
// has no node. The count alone isn't enough: a drop of a temp and a
// local.get of a traced local leave it as it was, and emit nothing in
// optimized code. Nodes that differ may still name the same slots, as
// when an end pushes a call's results again: that costs a cell.
static b32 xrefsame(Xlat *x, i32 i)
{
    Xstate *t = x->t;
    if (t->gc && t->mapwasm[i]!=xrefcount(x)) {
        return 0;
    }
    xrefsync(x, x->top);
    return t->maps[i].top == t->reftop;
}

// A return cell's map has its caller's values, results included, for a
// collection while the callee runs (without the results, §11.8); a pause
// point starting there with others, as after a drop or an alias's push
// that emit nothing, would overwrite it, and plain mode, emitting more,
// keeps both. So such an op first gets a cell of its own: a COPY of slot
// 0 to itself, fused with nothing.
static void xrefsplit(Xlat *x)
{
    Xstate *t = x->t;
    if (t->dead || x->err->status || !t->nmaps ||
        t->maps[t->nmaps-1].cell!=xhere(x) || xrefsame(x, t->nmaps-1)) {
        return;
    }
    xemit(x, IR_COPY);                      // r.d = r.a = 0
    t->cand = -1;
    t->last = -1;
    t->prev = -1;
}

// Would a pause point moved to cell by a fusion meet a map there with
// other values (xrefsplit)? Then the fusion is skipped. The cell is one
// of the last instructions', so few maps lie at or above it.
static b32 xrefclash(Xlat *x, i32 cell)
{
    Xstate *t = x->t;
    if (cell < 0) {
        return 0;
    }
    for (i32 i = t->nmaps-1; i>=0 && t->maps[i].cell>=cell; i--) {
        if (t->maps[i].cell == cell) {
            return !xrefsame(x, i);
        }
    }
    return 0;
}

// Would a collection at a branch look at slot d, which the branch writes
// itself, once it is paid for (BRCOPY, BRADDNE)? A stop there comes before
// that write, where plain code, whose COPY or add is an instruction of
// its own, has made it. So what the slot held would live on, or in a GC
// module be taken for a reference. An operand slot may have a node, if
// there are any. A traced local is never one that such a branch writes
// (xlocal), but outside GC modules the parameters' span takes in the
// untraced ones between two traced ones, and any number there may be a
// handle's: 3 is the first exception's.
static b32 xrefreads(Xlat *x, i32 d)
{
    Xstate *t = x->t;
    if (d >= x->ctl[0].base) {
        return t->gc || t->mapping;
    }
    RefSpan *r = t->reflocals;
    return !t->gc && t->nreflocals && d>=r->slot && d<r->slot+r->n;
}

// GC modules: an alias of a traced local must be materialized. Every
// one on the stack goes home with it, and the nodes above the deepest
// are rebuilt in slot order around the new ones, so the stack stays
// sorted: each node is copied at most once in its entry's life, since
// no alias remains below it after, and the scan stops at the last
// traced alias, so translation stays linear, as with xunalias's scan.
// One gets a node only if its push was counted, which is when plain mode
// made its own. Neither its local nor its type now tells: an anyref that
// br_on_cast_fail retyped to i31ref was, and what a ref.as_non_null then
// pushed again, still in the same local, was not.
static void xrefmatall(Xlat *x)
{
    Xstate *t    = x->t;
    i32     deep = -1;
    for (i32 k = 0, left = t->ntalias; left && k<x->nopd; k++) {
        Operand *e = xopd(x, k);
        if (e->kind==E_LOCAL && t->tslot[e->local]) {
            deep = k;
            left--;
        }
    }
    affirm(deep >= 0);
    u16 lo = xopd(x, deep)->slot;
    i32 nkeep = 0;
    for (i32 n = t->reftop; n>=0 && t->nodes[n].slot>lo; n = t->nodes[n].up) {
        i32 *keep = xgrow(x, t->keep, nkeep, &t->capkeep);
        if (!keep) {
            return;
        }
        t->keep = keep;
        t->keep[nkeep++] = n;
    }
    if (nkeep) {
        t->reftop = t->nodes[t->keep[nkeep-1]].up;
    }
    if (t->refnew>=0 && t->nodes[t->refnew].slot>lo) {
        t->refnew = -1;
    }
    t->refgrp = -1;
    i32 j = nkeep - 1;                      // the lowest kept node
    for (i32 k = deep; k >= 0; k--) {
        Operand *e = xopd(x, k);
        for (; j>=0 && t->nodes[t->keep[j]].slot<e->slot; j--) {
            RefNode r = t->nodes[t->keep[j]];
            xrefnode(x, r.slot, r.n, t->pats[t->keep[j]]);
        }
        if (e->kind!=E_LOCAL || !t->tslot[e->local]) {
            continue;
        }
        xcopy(x, e->slot, e->local, 1);
        xrelease(x, e);
        i32 i = x->nopd - 1 - k;
        if (t->cnt[i+1] == (i ? t->cnt[i] : 0)) {
            continue;
        }
        RefNode *r = t->reftop>=0 ? t->nodes+t->reftop : 0;
        if (r && t->refnew==t->reftop && t->pats[t->reftop]<0 &&
            r->slot+r->n==e->slot) {
            r->n++;
        } else {
            xrefnode(x, e->slot, 1, -1);
        }
    }
    for (; j >= 0; j--) {
        RefNode r = t->nodes[t->keep[j]];
        xrefnode(x, r.slot, r.n, t->pats[t->keep[j]]);
    }
}


// Hooks

// xbegin's part: the traced params and locals, as spans. One covers
// every traced param, since a type shared by many functions could
// otherwise cost O(params) per function, each a few bytes; a declared
// local's run is at most one per local entry, each at least 2 bytes.
// In a GC module spans are exact (xgcbegin).
static void xgcbegin(Xlat *, ValType *locals, i32 nlocals, i32 nparams,
                     i32 n);

static void xexnbegin(Xlat *x, ValType *locals, i32 nlocals, i32 nparams)
{
    Xstate *t = x->t;
    if (!t) {
        return;
    }
    t->trycur  = -1;
    t->reftop  = -1;
    t->refnew  = -1;
    t->refgone = -1;
    t->refgrp  = -1;
    t->retcell = -1;
    t->gc      = gcmodule(x->m);
    t->gat     = -1;
    t->gpat    = -1;
    i32 n = 0;
    for (i32 i = 0; i < nlocals; i++) {
        n += xtraced(x, locals[i]);
    }
    if (!n) {
        return;
    }
    if (t->gc) {
        xgcbegin(x, locals, nlocals, nparams, n);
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

// xexnbegin's part in a GC module, n locals traced: the traced slots
// (tslot, for aliases) and exact spans. The params take one span, with
// the function type's pattern when untraced params lie between traced
// ones; adjacent traced locals share a span.
static void xgcbegin(Xlat *x, ValType *locals, i32 nlocals, i32 nparams,
                     i32 n)
{
    Xstate *t     = x->t;
    i32     slots = 0;
    for (i32 i = 0; i < nlocals; i++) {
        slots += vtwidth(locals[i]);
    }
    t->nlocals   = n;
    t->tslot     = makeback<u8>(x->scratch, slots);
    t->reflocals = makeback<RefSpan>(x->scratch, n);
    t->spanpats  = makeback<i32>(x->scratch, n);
    if (!t->tslot || !t->reflocals || !t->spanpats) {
        fail(x->err, SWASHM_OOM, "out of memory");
        return;
    }
    i32 lo = -1;                            // the traced params' slots
    i32 hi = -1;
    i32 np = 0;
    for (i32 i = 0, slot = 0; i < nlocals; i++) {
        if (xtraced(x, locals[i])) {
            t->tslot[slot] = 1;
            if (i < nparams) {
                lo  = lo<0 ? slot : lo;
                hi  = slot + 1;
                np++;
            }
        }
        slot += vtwidth(locals[i]);
    }
    i32 pat  = -1;
    i32 from = 0;                           // the first local spanned below
    i32 slot = 0;
    if (np && np!=hi-lo && x->m->typepats) {
        pat = x->m->typepats[2*x->code->typeidx];
    }
    if (xrefbit(x, pat, lo)) {
        t->reflocals[0] = RefSpan{0, (u16)hi};
        t->spanpats[0]  = pat;
        t->nreflocals   = 1;
        from = nparams;
        for (i32 i = 0; i < nparams; i++) {
            slot += vtwidth(locals[i]);
        }
    }
    for (i32 i = from; i < nlocals; i++) {
        i32      k = t->nreflocals - 1;     // the last span
        RefSpan *r = k>=0 ? t->reflocals+k : 0;
        if (!t->tslot[slot]) {
            // a gap
        } else if (r && t->spanpats[k]<0 && r->slot+r->n==slot) {
            r->n++;
        } else {
            t->reflocals[t->nreflocals] = RefSpan{(u16)slot, 1};
            t->spanpats[t->nreflocals++] = -1;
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
    t->catches = ks ? ks : t->catches;      // the old block is xgrow's now
    if (n && !cl) {
        fail(x->err, SWASHM_OOM, "out of memory");
    }
    if (x->err->status) {
        return;
    }
    xbarrier(x);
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


static b32 xgcfinish(Xlat *);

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
    if (t->nnodes || t->nmaps) {            // maps without nodes: GC's
        c->refnodes = t->nnodes ? make<RefNode>(p, t->nnodes) : 0;
        c->refmaps  = t->nmaps  ? make<RefMap>(p, t->nmaps)   : 0;
        if ((t->nnodes && !c->refnodes) || (t->nmaps && !c->refmaps)) {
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
    return xgcfinish(x);
}

// CodeGc, in a GC module whose function has anything traced: the
// patterns, the counts and the traced locals. 0 on OOM.
static b32 xgcfinish(Xlat *x)
{
    Xstate *t = x->t;
    Code   *c = x->code;
    Arena  *p = x->perm;
    if (!t->gc || !(t->nnodes|t->nmaps|t->nreflocals)) {
        return 1;
    }
    CodeGc *g = make<CodeGc>(p);
    if (g) {
        g->nodepats = t->nnodes     ? make<i32>(p, t->nnodes)     : 0;
        g->spanpats = t->nreflocals ? make<i32>(p, t->nreflocals) : 0;
        g->mapwasm  = t->nmaps      ? make<i32>(p, t->nmaps)      : 0;
    }
    if (!g || (t->nnodes && !g->nodepats) ||
        (t->nreflocals && !g->spanpats) || (t->nmaps && !g->mapwasm)) {
        fail(x->err, SWASHM_OOM, "out of memory");
        return 0;
    }
    xcpy(g->nodepats, t->pats, t->nnodes*(iz)sizeof(i32));
    xcpy(g->spanpats, t->spanpats, t->nreflocals*(iz)sizeof(i32));
    xcpy(g->mapwasm, t->mapwasm, t->nmaps*(iz)sizeof(i32));
    g->nlocals = t->nlocals;
    c->gc = g;
    return 1;
}
