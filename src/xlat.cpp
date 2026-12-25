// xlat.cpp: the translator: virtual stack, regions and costs, labels and
// patch chains, branches, calls, emitters (§6)
//
// The validator calls one hook per instruction of live code, with the
// timing defs.cpp states. Each hook emits its instruction's IR at
// perm->beg and states its result's location in x->out. The virtual
// stack keeps local.get as an alias and constants pending until an
// instruction needs them in a slot (§6.4). Immediate forms, retargeting
// of the last producer and compare+branch fusion (§6.10) rewrite only
// the last instruction, and never across a bound label. Plain mode
// (x->plain) turns all of that off and charges the same fuel (§6.12).
//
// Fuel (§6.6). acc counts non-free instructions in translation order,
// one per ticking hook, and one for every 4 slots of values that a
// branch, a return or a tail call carries. The open sites pay for the
// current chain: each receives acc - base when the chain closes, at a
// conditional branch or an unconditional transfer, or at a FUEL split
// when the chain would pass 65,535. A loop label bound while the open
// chain has no room left for whatever comes next splits first, so its
// chain, and so every backward edge, costs at least 1. A FUEL may cost
// nothing: the function may end there.
//
// Translator-dead code: after an unconditional transfer, until a label
// that some edge reaches binds, hooks emit nothing, and xblock marks the
// frames entered there dead, so no hook runs inside them. No alias is
// ever on the stack then: aliases exist only above the innermost frame's
// height, since every control entry materializes them all.
//
// The offset map (§6.14) has one entry per TRAPS, CHARGES or CALLS op:
// two unsigned LEB128 deltas from the previous entry (the first from 0,
// 0), the op's cell index, then the module byte offset of its Wasm
// instruction. noffmap counts its bytes. A fused compare+branch takes
// the br_if's or if's offset. In perm a long map has marks before it.
//
// Owner: M2 xlat; M6 tail adds the tail calls, M7 memx the M and 64
// forms of memory and table ops (§11.4), M9 refx call_ref, the null
// branches and ref.as_non_null (§11.6), M12 xlat GLOBALSETREF and
// TABLESETREF (§11.8).
//
// This is free and unencumbered software released into the public domain.

struct Xframe {                 // the translator's state for a Ctl
    Label   label;              // the branch target: a loop's start, else
                                //   its end
    Label   els;                // IF: the false edge's, the else arm
    Xframe *nextloop;           // loops bound in the current chain
    i32     catchx;             // CTL_TRY: its Catch entry (M10)
};

struct Xcatch {                 // a Catch entry being built (M10)
    Catch   k;                  // its clause field is set by xfinish
    Clause *clauses;            // in scratch, never moved: patches and
};                              //   sites point at their branch cells

struct Xstate {
    Cell     *ir;               // the body's first cell, at perm->beg
    i32       cand;             // the last instruction's cell if it
                                //   produces and no label bound since,
                                //   else -1: the retarget candidate
    i32       eqzof;            // the latest I32EQZ's operand producer
                                //   if it was the candidate, else -1
    i32       last, prev;       // the last two instructions' cells, -1
                                //   if a label bound after them
    b32       dead;             // translator-dead: emit nothing
    u32       acc;              // units so far (§6.6)
    Site     *open;             // the sites paying for the current chain
    u32       openbase;         // their oldest base
    Xframe   *loops;            // loop labels bound in the current chain
    u32       entry;            // the entry chain's cost, once closed
    i32       nfuel;            // FUEL splits, for the IR bound
    i32       nprobes;          // M14: PROBEs, likewise
    i64       over;             // IR bytes past the bound's 32 per byte:
                                //   relaxed dot_add (xlat_simd.cpp)
    i32       peak;             // frame slots the IR touches
    i32       first;            // the first instruction's offset
    Site     *freesites;
    Patch    *freepatches;
    Xframe  **frames;           // by control depth: Ctl.xframe - 1
    i32       capframes;
    u16      *lslot;            // each local's slot, 0 when all are i
    u16      *aliases;          // per local slot: its topmost alias on the
    i32       naliases;         //   stack, index + 1, 0 for none (xlink)
    u8       *map;              // the offset map, in scratch
    i32       nmap, capmap;
    i32       mapcell, mapat;   // its last entry
    byte     *hole;             // the largest block a growing array
    iz        holelen;          //   left (xresize), free for another

    // Exception handling (M10, xlat_exn.cpp), all in scratch
    Xcatch   *catches;          // try_tables, in the order they open
    i32       ncatches, capcatches;
    i32       nclauses;         // their clauses, in all
    i32       trycur;           // the innermost open entry, -1 if none
    RefNode  *nodes;            // the traced temps' persistent stack
    i32       nnodes, capnodes;
    i32       reftop;           // its top: the stack's traced temps, but
                                //   for nodes at or above x->top
    i32       refnew;           // the top node if no map names it yet,
                                //   free to grow or shrink, else -1
    i32       refgone;          // the node popped last, -1 for none: a
    b32       gonefree;         //   node it would repeat takes it; free:
                                //   it was refnew
    i32       refgrp, refat;    // the node of instruction refat's traced
                                //   pushes, -1 for none
    RefMap   *maps;             // sorted by cell, once nnodes > 0
    i32       nmaps, capmaps;
    i32       retcell;          // a call's return cell awaiting its map,
                                //   -1 for none
    RefSpan  *reflocals;        // traced params and locals, spans
    i32       nreflocals;
    b32       mapping;          // maps started: a traced value appeared

    // GC modules (M11, §11.8, xlat_exn.cpp): exact maps, all in scratch
    b32       gc;               // gcmodule(x->m)
    i32      *pats;             // per node, its pattern (CodeGc.nodepats)
    i32       cappats;
    i32      *spanpats;         // per reflocals span
    i32      *mapwasm;          // per map, the traced Wasm values
    i32       capwasm;
    i32      *cnt;              // cnt[i]: traced among x->opd[0, i), as
    i32       capcnt;           //   pushed
    u8       *tslot;            // per local slot: its local is traced
    i32       ntalias;          // aliases of traced locals on the stack
    i32       nlocals;          // traced locals (CodeGc.nlocals)
    i32      *keep;             // xrefmatall's nodes to copy
    i32       capkeep;
    i32       gat, gbase, gpat; // instruction gat's pushes from gbase may
                                //   take type pattern gpat (xrefgroup)
};

// xlat_exn.cpp: the reference map at an op's start and return cell, the
// clause edges, and the tables' copy to perm; for GC modules (M11) the
// exact maps' rules: a pushing instruction's type pattern, the cell a
// return cell's map keeps (xrefsplit, xrefclash), and the traced
// aliases' materialization. xrefreads: which slots a fused branch may
// not write.
static void xrefop(Xlat *, i32 cell);
static void xrefunmap(Xlat *, i32 cell);
static void xrefstep(Xlat *);
static void xrefloop(Xlat *, Ctl *);
static void xexnbegin(Xlat *, ValType *locals, i32 nlocals, i32 nparams);
static void xexnend(Xlat *, Ctl *);
static b32  xexnfinish(Xlat *);
static void xrefgroup(Xlat *, i32 base, i32 type, b32 results);
static void xrefsplit(Xlat *);
static b32  xrefclash(Xlat *, i32 cell);
static b32  xrefreads(Xlat *, i32 d);
static void xrefmatall(Xlat *);


// Emission

// Cells emitted so far.
static i32 xhere(Xlat *x)
{
    return (i32)((Cell *)x->perm->beg - x->t->ir);
}

// Space for n zeroed cells at the IR end. Once perm is full it records
// OOM and returns the sink, which absorbs the writes until the load
// fails at the instruction's end (§3.4). Dead code writes to the sink.
static Cell *xcells(Xlat *x, i32 n)
{
    affirm(n>0 && n<=countof(x->sink));
    Arena *a = x->perm;
    Cell  *c = x->sink;
    if (x->t->dead || x->err->status) {
        // the sink
    } else if (n > (a->end - a->beg)/(iz)sizeof(Cell)) {
        fail(x->err, SWASHM_OOM, "out of memory");
    } else {
        c = (Cell *)a->beg;
        a->beg += n*(iz)sizeof(Cell);
    }
    xset(c, 0, n*(iz)sizeof(*c));
    return c;
}

// Move a growing scratch array of n entries to a block of c entries,
// from the top of the hole if it fits, else new, and the old block is
// the hole if larger than what remains of it. Arrays growing together,
// such as a debug module's maps and offset map, so reuse each other's
// blocks, and a load's scratch stays within its per-byte bound. 0
// after recording OOM.
template<typename T>
static T *xresize(Xlat *x, T *a, i32 n, i32 *cap, i32 c)
{
    Xstate *t    = x->t;
    iz      size = c*(iz)sizeof(T);
    T      *r    = 0;
    if (t->holelen >= size) {               // from the hole's top
        byte *p = t->hole + t->holelen - size;
        p -= (uptr)p & (alignof(T) - 1);
        if (p >= t->hole) {
            r = (T *)p;
            t->holelen = p - t->hole;
            xset(r, 0, size);
        }
    }
    if (!r && !(r = makeback<T>(x->scratch, c))) {
        fail(x->err, SWASHM_OOM, "out of memory");
        return 0;
    }
    xcpy(r, a, n*(iz)sizeof(T));
    if (*cap*(iz)sizeof(T) > t->holelen) {
        t->hole    = (byte *)a;
        t->holelen = *cap*(iz)sizeof(T);
    }
    *cap = c;
    return r;
}

// Room for one more of n entries of a growing scratch array, doubling;
// 0 after recording OOM.
template<typename T>
static T *xgrow(Xlat *x, T *a, i32 n, i32 *cap)
{
    return n<*cap ? a : xresize(x, a, n, cap, *cap ? 2**cap : 16);
}

static void xuleb(Xstate *t, u32 v)
{
    do {
        u8 b = v & 0x7f;
        v >>= 7;
        t->map[t->nmap++] = (u8)(b | (v ? 0x80 : 0));
    } while (v);
}

// An offset map entry for the instruction at cell, at x->at.
static void xmapadd(Xlat *x, i32 cell)
{
    Xstate *t = x->t;
    affirm(cell>=t->mapcell && x->at>=t->mapat);
    if (t->capmap - t->nmap < 10) {
        i32 cap = t->capmap ? 2*t->capmap : 256;
        u8 *map = xresize(x, t->map, t->nmap, &t->capmap, cap);
        if (!map) {
            return;
        }
        t->map = map;
    }
    xuleb(t, (u32)(cell - t->mapcell));
    xuleb(t, (u32)(x->at - t->mapat));
    t->mapcell = cell;
    t->mapat   = x->at;
    xrefop(x, cell);
}

// The last instruction is final: no fusion rewrites it any more. If the
// one before it, with no label bound between, left a slot it reads in
// acc, make it the variant that reads acc instead (§6.10, irops_acc.inc):
// r.a first, then r.b, r.c and a store's value r.d. Called before the
// next instruction is emitted, and before a label binds.
static void xaccpick(Xlat *x)
{
    Xstate *t = x->t;
    if (x->plain || x->err->status || t->prev<0 || t->last<0) {
        return;
    }
    Cell *p = t->ir + t->prev;
    Cell *c = t->ir + t->last;
    if (!(irinfo[p[0].op].flags & ACCPUT) ||
        t->prev+irformats[irinfo[p[0].op].format].cells != t->last) {
        return;
    }
    i16 const *var = accops.var[c[0].op];
    u16        d   = p[1].r.d;
    u16        r[] = {c[1].r.d, c[1].r.a, c[1].r.b, c[1].r.c};
    for (i32 k = 1; k <= 4; k++) {
        if (var[k&3] && r[k&3]==d) {
            c[0].op = (u64)var[k&3];
            return;
        }
    }
}

// Append an instruction of irop's format, its cells zeroed but cell 0,
// and return cell 0. It gets an offset map entry if it may trap, charge
// or call, and becomes the retarget candidate if it produces.
static Cell *xemit(Xlat *x, i32 irop)
{
    Xstate *t    = x->t;
    IrInfo  info = irinfo[irop];
    if (info.flags & PAUSES) {
        xrefsplit(x);                       // a return cell keeps its map
    }
    xaccpick(x);
    Cell   *c    = xcells(x, irformats[info.format].cells);
    c[0].op = (u64)irop;
    t->cand = -1;
    t->prev = t->last;
    t->last = -1;
    if (c != x->sink) {
        i32 at = (i32)(c - t->ir);
        t->last = at;
        if (info.flags & (TRAPS|PAUSES)) {
            xmapadd(x, at);
        }
        t->cand = info.flags&PRODUCES ? at : -1;
    }
    return c;
}

// SWASHM_LOAD_DEBUG (M14): before each instruction in live code a PROBE,
// whose site records the instruction's offset and the PROBE's cell, and
// whose w.hi is the operand stack's top, which every entry below has
// reached: debug modules translate plain (§6.12). Labels bind inside the
// next hooks, so branches land on the next instruction's PROBE, and a
// call returns to one. Dead code takes no site.
static void xprobe(Xlat *x)
{
    ModuleDebug *d = x->ld->debug;
    if (!d || x->t->dead || x->err->status) {
        return;
    }
    affirm(x->plain);
    Cell *c = xemit(x, IR_PROBE);
    if (c != x->sink) {
        i32 site = d->nprobes++;
        d->offsets[site] = (u32)x->at;
        d->cells[site]   = (u32)(c - x->t->ir);
        c[1].w.lo = (u32)site;
        c[1].w.hi = (u32)x->top;
        x->t->nprobes++;
    }
}

static void xcopy(Xlat *x, i32 dst, i32 src, i32 width)
{
    if (width == 1) {
        Cell *c = xemit(x, IR_COPY);
        c[1].r.d = (u16)dst;
        c[1].r.a = (u16)src;
    } else {
        Cell *c = xemit(x, IR_MOVE);
        c[1].r.d = (u16)dst;
        c[1].r.a = (u16)src;
        c[1].r.b = (u16)width;
    }
}

// Write a scalar constant's slot bits to dst.
static void xconstto(Xlat *x, i32 dst, u64 imm)
{
    if (imm <= 0xffffffffu) {
        Cell *c = xemit(x, IR_CONST32);
        c[1].ri.d = (u16)dst;
        c[1].ri.i = (i32)(u32)imm;
    } else {
        Cell *c = xemit(x, IR_CONST64);
        c[1].r.d = (u16)dst;
        c[2].k   = imm;
    }
}

// The instruction needs a frame of this many slots. The validator bounds
// what pushes and scratch slots take, but not a catch's values at the
// function's label, which no push has reached (xtry).
static void xpeak(Xlat *x, i32 slots)
{
    Xstate *t = x->t;
    if (slots > t->peak) {
        t->peak = slots;
        if (slots > SWASHM_MAXFRAME) {
            failat(x->err, x->at, SWASHM_LIMIT, "function frame too large");
        }
    }
}


// Fuel sites and labels (§6.5, §6.6)

static Site *xsite(Xlat *x, Cell *cell, u8 which)
{
    Xstate *t = x->t;
    Site   *s = t->freesites;
    if (s) {
        t->freesites = s->next;
    } else if (!(s = makeback<Site>(x->scratch))) {
        fail(x->err, SWASHM_OOM, "out of memory");
        return 0;
    }
    *s = Site{};
    s->cell  = cell;
    s->which = which;
    return s;
}

static Patch *xpatch(Xlat *x)
{
    Xstate *t = x->t;
    Patch  *p = t->freepatches;
    if (p) {
        t->freepatches = p->next;
    } else if (!(p = makeback<Patch>(x->scratch))) {
        fail(x->err, SWASHM_OOM, "out of memory");
        return 0;
    }
    *p = Patch{};
    return p;
}

// Site s pays for the current chain from here on.
static void xopen(Xlat *x, Site *s)
{
    Xstate *t = x->t;
    if (!s) {
        return;
    }
    if (!t->open) {
        t->openbase = t->acc;
    }
    s->base = t->acc;
    s->next = t->open;
    t->open = s;
}

static void xfill(Xlat *x, Site *s, u32 cost)
{
    affirm(cost <= 65535);
    switch (s->which) {
    case SITE_BR:   s->cell->br.cost = (u16)cost;  break;
    case SITE_FALL: s->cell->r.c     = (u16)cost;  break;
    case SITE_FUEL: s->cell->w.lo    = cost;       break;
    case SITE_CODE: x->t->entry      = cost;       break;
    }
}

// The chain ends here: each open site gets its cost, and so does each
// loop label bound in it.
static void xclose(Xlat *x)
{
    Xstate *t = x->t;
    for (Site *s = t->open; s;) {
        Site *next = s->next;
        xfill(x, s, t->acc - s->base);
        s->next = t->freesites;
        t->freesites = s;
        s = next;
    }
    t->open = 0;
    for (Xframe *f = t->loops; f; f = f->nextloop) {
        f->label.chain  = t->acc - f->label.base;
        f->label.closed = 1;
    }
    t->loops = 0;
}

// After an unconditional transfer: nothing follows until a label binds.
static void xtransfer(Xlat *x)
{
    xclose(x);
    x->t->dead = 1;
}

// Split the chain with a FUEL instruction, which pays for the rest.
static void xsplit(Xlat *x)
{
    xclose(x);
    x->t->nfuel++;
    Cell *c = xemit(x, IR_FUEL);
    xopen(x, xsite(x, c+1, SITE_FUEL));
}

// Add n units to the chain (§6.6), splitting it first if it would pass
// the u16 costs: at a hook's start, before it emits anything.
static void xcharge(Xlat *x, i32 n)
{
    Xstate *t = x->t;
    if (t->dead) {
        return;
    }
    if (t->acc+(u32)n - t->openbase > 65535) {
        xsplit(x);
    }
    t->acc += (u32)n;
}

// Count one non-free instruction.
static void xtick(Xlat *x)
{
    xcharge(x, 1);
}

// Count one that carries n slots of values, for a unit per 4 more: by
// what the types say, whether or not they are in place already or a
// conditional branch is taken.
static void xtickn(Xlat *x, i32 n)
{
    xcharge(x, 1 + n/4);
}

// Bind a forward label here if some edge targets it: its patches get
// their displacements and its sites join the open chain, which they
// prepay from here. A label without edges binds nothing. Returns
// whether it bound.
static b32 xbind(Xlat *x, Label *l)
{
    Xstate *t = x->t;
    if (!l->patches) {
        return 0;
    }
    i32 here = xhere(x);
    for (Patch *p = l->patches; p;) {
        Patch *next = p->next;
        p->br->br.disp = here - p->origin;
        p->next = t->freepatches;
        t->freepatches = p;
        p = next;
    }
    for (Site *s = l->sites; s;) {
        Site *next = s->next;
        xopen(x, s);
        s = next;
    }
    xaccpick(x);
    l->patches = 0;
    l->sites   = 0;
    l->pos     = here;
    l->base    = t->acc;
    t->cand    = -1;
    t->last    = -1;
    t->prev    = -1;
    t->dead    = 0;
    return 1;
}

// Bind a loop's label at its start. The chain must have room for the
// most that one instruction adds: if the first in the loop split it, it
// would end at the label, whose chain, a branch back's cost, would be 0.
static void xbindloop(Xlat *x, Xframe *f)
{
    enum {
        VALS = SWASHM_MAXPARAMS>SWASHM_MAXRESULTS ? SWASHM_MAXPARAMS
                                                  : SWASHM_MAXRESULTS,
        MOST = 1 + 2*VALS/4,    // xtickn, for v128s
    };
    Xstate *t = x->t;
    if (t->acc+MOST - t->openbase > 65535) {
        xsplit(x);
    }
    xaccpick(x);
    f->label.pos    = xhere(x);
    f->label.base   = t->acc;
    f->label.chain  = 0;
    f->label.closed = 0;
    f->nextloop     = t->loops;
    t->loops        = f;
    t->cand         = -1;
    t->last         = -1;
    t->prev         = -1;
}

// Point branch cell br at label l: backward to a bound loop label, with
// its cost now, else a forward patch and a site waiting for the cost.
// Its displacement counts from cell at: br's own, or for a try_table's
// clause, outside the IR, 0 (xlat_exn.cpp).
static void xedgeat(Xlat *x, Cell *br, i32 at, Label *l, b32 backward)
{
    Xstate *t = x->t;
    if (x->err->status || t->dead) {
        return;
    }
    if (backward) {
        u32 cost = l->closed ? l->chain : t->acc - l->base;
        affirm(cost>=1 && cost<=65535);
        br->br.disp = l->pos - at;
        br->br.cost = (u16)cost;
        return;
    }
    Patch *p = xpatch(x);
    Site  *s = xsite(x, br, SITE_BR);
    if (!p || !s) {
        return;
    }
    p->br      = br;
    p->origin  = at;
    p->next    = l->patches;
    l->patches = p;
    s->next    = l->sites;
    l->sites   = s;
}

static void xedgeto(Xlat *x, Cell *br, Label *l, b32 backward)
{
    xedgeat(x, br, (i32)(br - x->t->ir), l, backward);
}

static Xframe *xframeof(Xlat *x, Ctl *c)
{
    affirm(c->xframe>0 && c->xframe<=x->t->capframes);
    return x->t->frames[c->xframe-1];
}

static void xedge(Xlat *x, Cell *br, Ctl *c)
{
    xedgeto(x, br, &xframeof(x, c)->label, c->op==CTL_LOOP);
}

// Fresh state for frame c, kept per control depth and reused.
static Xframe *xframenew(Xlat *x, Ctl *c)
{
    Xstate *t     = x->t;
    i32     depth = (i32)(c - x->ctl);
    if (depth >= t->capframes) {
        i32      cap    = t->capframes ? 2*t->capframes : 16;
        cap = cap>depth ? cap : depth+1;
        Xframe **frames = makeback<Xframe *>(x->scratch, cap);
        if (!frames) {
            fail(x->err, SWASHM_OOM, "out of memory");
            return 0;
        }
        xcpy(frames, t->frames, t->capframes*(iz)sizeof(*frames));
        t->frames    = frames;
        t->capframes = cap;
    }
    Xframe *f = t->frames[depth];
    if (!f && !(f = makeback<Xframe>(x->scratch))) {
        fail(x->err, SWASHM_OOM, "out of memory");
        return 0;
    }
    *f = Xframe{};
    f->label.pos = -1;
    f->els.pos   = -1;
    f->catchx    = -1;
    t->frames[depth] = f;
    c->xframe = depth + 1;
    return f;
}


// The virtual stack (§6.4)

// Operand k, 0 the top.
static Operand *xopd(Xlat *x, i32 k)
{
    return x->opd + x->nopd - 1 - k;
}

// Entry e leaves the stack, or its value went home: an alias leaves its
// local's list.
static void xrelease(Xlat *x, Operand *e)
{
    Xstate *t = x->t;
    if (e->kind == E_LOCAL) {
        if (e->above) {
            x->opd[e->above-1].below = e->below;
        } else {
            t->aliases[e->local] = e->below;
        }
        if (e->below) {
            x->opd[e->below-1].above = e->above;
        }
        t->naliases--;
        if (t->tslot) {
            t->ntalias -= t->tslot[e->local];
        }
        e->kind = E_TEMP;
    }
}

// Entry e, new on top (xrefpush), is an alias: it heads its local's list,
// which goes down the stack.
static void xlink(Xlat *x, Operand *e)
{
    Xstate *t = x->t;
    u16     k = (u16)x->nopd;               // e's index + 1, <= MAXFRAME
    e->below = t->aliases[e->local];
    affirm(e->below < k);                   // else one popped, not released
    if (e->below) {
        x->opd[e->below-1].above = k;
    }
    t->aliases[e->local] = k;
    t->naliases++;
    if (t->tslot) {
        t->ntalias += t->tslot[e->local];
    }
}

// The result is an alias of the local at slot l.
static void xalias(Xlat *x, i32 l)
{
    x->out.kind  = E_LOCAL;
    x->out.local = (u16)l;
}

// Write an alias or a pending constant into its home slot. In a GC
// module an alias of a traced local takes every other with it, so the
// traced temps' nodes stay in slot order (xrefmatall).
static void xmat(Xlat *x, Operand *e)
{
    Xstate *t = x->t;
    if (e->low) {                           // the wrap, into its home
        Cell *c = xemit(x, IR_I32WRAPI64);
        c[1].r.d = e->slot;
        c[1].r.a = e->kind==E_LOCAL ? e->local : e->slot;
        xrelease(x, e);
        e->low = 0;
        return;
    }
    switch (e->kind) {
    case E_LOCAL:
        if (t->tslot && t->tslot[e->local]) {
            xrefmatall(x);
            if (e->kind != E_LOCAL) {
                break;
            }
            affirm(x->err->status);     // its OOM: this one alone, as ever
        }
        xcopy(x, e->slot, e->local, vtwidth(e->type));
        xrelease(x, e);
        break;
    case E_CONST:
        xconstto(x, e->slot, e->imm);
        e->kind = E_TEMP;
        break;
    }
}

// The slot to read e from: its local for an alias, else its home slot,
// where a pending constant is materialized first.
static u16 xloc(Xlat *x, Operand *e)
{
    if (e->kind==E_CONST || e->low) {
        xmat(x, e);
    }
    return e->kind==E_LOCAL ? e->local : e->slot;
}

// The same for an op that reads the slot as an i32: its upper half may
// be junk.
static u16 xloclow(Xlat *x, Operand *e)
{
    if (e->kind == E_CONST) {
        xmat(x, e);
    }
    return e->kind==E_LOCAL ? e->local : e->slot;
}

// Before the local at slot l is written, materialize its aliases, the
// topmost first.
static void xinvalidate(Xlat *x, i32 l)
{
    Xstate *t = x->t;
    while (t->aliases[l]) {
        xmat(x, x->opd + t->aliases[l] - 1);
    }
}

// At a control entry, materialize every alias on the stack. The scan
// stops at the last one, pushed since the previous scan, as was all above
// it: no entry is scanned twice, so this needs no charge (§5.5).
static void xunalias(Xlat *x)
{
    Xstate *t = x->t;
    for (i32 k = 0; t->naliases && k<x->nopd; k++) {
        Operand *e = xopd(x, k);
        if (e->kind == E_LOCAL) {
            xmat(x, e);
        }
    }
}

// The innermost frame's entries are discarded (br, br_table, return,
// unreachable): release their aliases.
static void xdiscard(Xlat *x)
{
    Xstate *t = x->t;
    i32     h = x->ctl[x->nctl-1].height;
    for (i32 i = x->nopd-1; t->naliases && i>=h; i--) {
        xrelease(x, x->opd + i);
    }
}

// Rewrite the last instruction to write slot instead of e's home slot,
// if it produced e: e is a temp in the slot it wrote, and no label was
// bound since (§6.4 rule 5). The caller checks for aliases of slot.
static b32 xretarget(Xlat *x, Operand *e, i32 slot)
{
    Xstate *t = x->t;
    if (x->plain || x->err->status || t->cand<0 || e->kind!=E_TEMP) {
        return 0;
    }
    Cell *c = t->ir + t->cand;
    if (c[1].r.d != e->slot) {
        return 0;
    }
    c[1].r.d = (u16)slot;
    t->cand  = -1;
    return 1;
}


// Branches (§6.5)

struct Xmove {                  // the values a branch carries
    u16 dst, src, n;            // slots
};

// The slots of the values a branch to c carries, the top entries above
// skip others (the condition or index).
static i32 xcarried(Xlat *x, Ctl *c, i32 skip)
{
    i32 n     = c->op==CTL_LOOP ? c->nparams : c->nresults;
    i32 slots = 0;
    for (i32 k = 0; k < n; k++) {
        slots += vtwidth(xopd(x, skip+k)->type);
    }
    return slots;
}

// Where a branch to c finds those values: a single one wherever it is,
// more than one materialized into their home slots, contiguous.
static Xmove xcarry(Xlat *x, Ctl *c, i32 skip)
{
    Xmove mv = {};
    i32   n  = c->op==CTL_LOOP ? c->nparams : c->nresults;
    mv.dst = c->base;
    if (!n) {
        return mv;
    }
    if (n > 1) {
        for (i32 k = 0; k < n; k++) {
            xmat(x, xopd(x, skip+k));
        }
    }
    mv.src = xloc(x, xopd(x, skip+n-1));
    mv.n   = (u16)xcarried(x, c, skip);
    return mv;
}

// Relations of the compare and compare+branch ops, in the X-list order
// eq ne lt_s lt_u gt_s gt_u le_s le_u ge_s ge_u, and their negations.
static_assert(IR_I32GEU-IR_I32EQ==9 && IR_I32LEU-IR_I32EQ==7, "i32 rels");
static_assert(IR_I32GEUI-IR_I32EQI==9 && IR_I32LEUI-IR_I32EQI==7, "i32 rels");
static_assert(IR_I64GEU-IR_I64EQ==9 && IR_I64LEU-IR_I64EQ==7, "i64 rels");
static_assert(IR_I64GEUI-IR_I64EQI==9 && IR_I64LEUI-IR_I64EQI==7, "i64 rels");
static_assert(IR_BRGEU-IR_BREQ==9 && IR_BRLEU-IR_BREQ==7, "br rels");
static_assert(IR_BRGEUI-IR_BREQI==9 && IR_BRLEUI-IR_BREQI==7, "br rels");
static_assert(IR_BRGEU64-IR_BREQ64==9 && IR_BRLEU64-IR_BREQ64==7, "br rels");
static_assert(IR_BRGEU64I-IR_BREQ64I==9 && IR_BRLEU64I-IR_BREQ64I==7, "rels");
static_assert(IR_BRGEUIW-IR_BREQIW==9 && IR_BRLEUIW-IR_BREQIW==7, "rels");
static i8 const xrelnot[10] = {1, 0, 8, 9, 6, 7, 4, 5, 2, 3};

// Float relations, eq ne lt gt le ge, and their negations among the
// fused branches' eq ne lt gt le ge nlt ngt nle nge: eq and ne negate
// each other exactly, but with a NaN operand every ordered relation is
// false, so !(a < b) is nlt, never ge (irops_fused.inc).
static_assert(IR_F32GE-IR_F32EQ==5 && IR_F64GE-IR_F64EQ==5, "f rels");
static_assert(IR_F32GEK-IR_F32EQK==5 && IR_F64GEK-IR_F64EQK==5, "f rels");
static_assert(IR_BRF32NGE-IR_BRF32EQ==9 && IR_BRF64NGE-IR_BRF64EQ==9, "rels");
static_assert(IR_BRF32NGEK-IR_BRF32EQK==9 && IR_BRF64NGEK-IR_BRF64EQK==9,
              "rels");
static i8 const xfrelnot[6] = {1, 0, 6, 7, 8, 9};

// The compare+branch op taking the branch when compare op is true, or
// false if invert, or -1 if it has none. imm: a DAI compare's imm32,
// which picks the imm16 form when it fits, else for i32 the BRCK form.
static i32 xfuse(i32 op, i32 imm, b32 invert)
{
    i32 base = -1;
    i32 rel  = 0;
    b32 i16k = imm == (i16)imm;
    switch (op) {
    case IR_I32EQZ: return invert ? IR_BRNZ   : IR_BRZ;
    case IR_I64EQZ: return invert ? IR_BRNZ64 : IR_BRZ64;
    }
    if (op>=IR_F32EQ && op<=IR_F32GE) {
        rel = op - IR_F32EQ;
        return IR_BRF32EQ + (invert ? xfrelnot[rel] : rel);
    } else if (op>=IR_F64EQ && op<=IR_F64GE) {
        rel = op - IR_F64EQ;
        return IR_BRF64EQ + (invert ? xfrelnot[rel] : rel);
    } else if (op>=IR_F32EQK && op<=IR_F32GEK) {
        rel = op - IR_F32EQK;
        return IR_BRF32EQK + (invert ? xfrelnot[rel] : rel);
    } else if (op>=IR_F64EQK && op<=IR_F64GEK) {
        rel = op - IR_F64EQK;
        return IR_BRF64EQK + (invert ? xfrelnot[rel] : rel);
    }
    if (op>=IR_I32EQ && op<=IR_I32GEU) {
        base = IR_BREQ;     rel = op - IR_I32EQ;
    } else if (op>=IR_I32EQI && op<=IR_I32GEUI) {
        base = i16k ? IR_BREQI : IR_BREQIW;
        rel  = op - IR_I32EQI;
    } else if (op>=IR_I64EQ && op<=IR_I64GEU) {
        base = IR_BREQ64;   rel = op - IR_I64EQ;
    } else if (op>=IR_I64EQI && op<=IR_I64GEUI && i16k) {
        base = IR_BREQ64I;  rel = op - IR_I64EQI;
    } else {
        return -1;
    }
    return base + (invert ? xrelnot[rel] : rel);
}

struct XmapAt {                 // the offset map's end, to undo an entry
    i32 nmap, cell, at;
};

// Fuse branch br, the last instruction, BRNZ, BRNEI or BRNE on the slot
// an i32.add k just before it wrote, into BRADDNEI or BRADDNE: an add
// and a branch on its result, which a loop counter's tee and br_if make
// (§6.10). The branch's offset map entry, added since m, moves to the
// add's cell. Returns the branch, wherever it now is.
static Cell *xaddbr(Xlat *x, Cell *br, XmapAt m)
{
    Xstate *t = x->t;
    if (x->plain || x->err->status || br==x->sink || t->prev<0 ||
        t->last!=(i32)(br - t->ir) || t->prev+2!=t->last) {
        return br;
    }
    Cell *c  = t->ir + t->prev;
    i32   op = (i32)br[0].op;
    u16   d  = c[1].ri.d;
    u16   a  = br[1].r.a;
    u16   b  = br[1].r.b;
    i32   fo = -1;
    if (accops.base[c[0].op]!=IR_I32ADDI || xrefclash(x, t->prev)) {
        return br;                          // its acc variant reads a slot
    }
    if (d<x->ctl[0].base && xrefreads(x, d)) {
        return br;                          // a temp's is popped: no node's
    }
    if (op==IR_BRNZ || op==IR_BRNEI) {
        fo = a==d ? IR_BRADDNEI : -1;
        b  = op==IR_BRNZ ? 0 : b;
    } else if (op == IR_BRNE) {
        fo = (a==d) != (b==d) ? IR_BRADDNE : -1;
        b  = a==d ? b : a;
    }
    if (fo < 0) {
        return br;
    }
    u16 src = c[1].ri.a;
    u32 k   = (u32)c[1].ri.i;
    xrefunmap(x, t->last);                  // the branch moves to the add
    x->perm->beg = (byte *)(c + 4);         // 2 + 3 cells become 4
    xset(c, 0, 4*(iz)sizeof(Cell));
    c[0].op   = (u64)fo;
    c[1].r.d  = d;
    c[1].r.a  = src;
    c[1].r.b  = b;
    c[2].w.lo = k;
    t->nmap    = m.nmap;
    t->mapcell = m.cell;
    t->mapat   = m.at;
    xmapadd(x, t->prev);
    t->last = t->prev;
    t->prev = -1;
    t->cand = -1;
    return c;
}

// Cells of the last instruction, the retarget candidate, or 0 if it is
// not the last any more: fusion rewrites only the last instruction.
static i32 xcandlen(Xlat *x)
{
    Xstate *t = x->t;
    if (x->plain || x->err->status || t->cand<0) {
        return 0;
    }
    i32 n = irformats[irinfo[t->ir[t->cand].op].format].cells;
    return xhere(x)==t->cand+n ? n : 0;
}

// A conditional branch on the i32 cond, taken when it is nonzero, or
// when zero if invert. A compare or eqz that just produced cond fuses
// into it (§6.10 rows 1, 4 and 8): DA, DAB and DAI compares become BRC
// or BRCI, i32 compares against a wide imm and float compares against
// a constant (DAK) become BRCK. Either way cell 1's r.c is the fall
// cost; xbrcell finds the branch cell.
static Cell *xcondbr(Xlat *x, Operand *cond, b32 invert)
{
    Xstate *t = x->t;
    XmapAt  m = {t->nmap, t->mapcell, t->mapat};
    i32     n = xcandlen(x);
    if (n && cond->kind==E_TEMP && t->ir[t->cand+1].r.d==cond->slot &&
        t->ir[t->cand].op==IR_I32EQZ && t->eqzof>=0) {
        // eqz of a compare that just produced its operand: drop the eqz
        // and fuse the compare, inverted, which is exact for floats too
        // since the fused negations are NaN-correct
        i32 p  = t->eqzof;
        i32 pn = irformats[irinfo[t->ir[p].op].format].cells;
        i32 pop = accops.base[t->ir[p].op];         // final, so maybe acc's
        if (p+pn==t->cand && xfuse(pop, t->ir[p+1].ri.i, 0)>=0 &&
            !xrefclash(x, p)) {
            x->perm->beg = (byte *)(t->ir + t->cand);    // the same slot
            t->cand = p;
            t->last = p;
            t->prev = -1;
            n       = pn;
            invert  = !invert;
        }
    }
    if (n && cond->kind==E_TEMP && t->ir[t->cand+1].r.d==cond->slot &&
        !xrefclash(x, t->cand)) {
        Cell *c  = t->ir + t->cand;
        i32   op = accops.base[c[0].op];
        i32   br = xfuse(op, c[1].ri.i, invert);
        if (br >= 0) {
            i32 k    = c[1].ri.i;           // DAI: the imm, over r.b, r.c
            i32 grow = irformats[irinfo[br].format].cells - n;
            affirm(grow==1 || grow==2);
            if (xcells(x, grow) == x->sink) {
                return x->sink;             // out of memory
            }
            c[0].op  = (u64)br;
            c[1].r.d = 0;
            if (irinfo[op].format == FMT_DAI) {
                c[1].r.b = irinfo[br].format==FMT_BRCI ? (u16)k : 0;
                c[1].r.c = 0;
                if (irinfo[br].format == FMT_BRCK) {
                    c[2].k = (u32)k;
                }
            }
            xmapadd(x, t->cand);
            t->cand = -1;
            return xaddbr(x, c, m);
        }
    }
    u16   s = xloclow(x, cond);
    Cell *c = xemit(x, invert ? IR_BRZ : IR_BRNZ);
    c[1].r.a = s;
    return xaddbr(x, c, m);
}

// The branch cell of a conditional branch from xcondbr.
static Cell *xbrcell(Xlat *x, Cell *c)
{
    if (c == x->sink) {
        return c + 2;
    }
    return c + irformats[irinfo[c[0].op].format].branch;
}

// Return n slots from src.
static void xret(Xlat *x, i32 src, i32 n)
{
    if (!n || !src) {
        xemit(x, IR_RETP);
    } else if (n == 1) {
        xemit(x, IR_RET1)[1].r.a = (u16)src;
    } else {
        Cell *c = xemit(x, IR_RETN);
        c[1].r.a = (u16)src;
        c[1].r.b = (u16)n;
    }
}

// Return the function's results, the top entries. A single result's
// producer writes slot 0 directly when R <= P (RETP, §6.4 rule 6).
static void xreturnop(Xlat *x)
{
    Code *code = x->code;
    i32   n    = x->ctl->nresults;
    if (n == 1) {
        Operand *e = xopd(x, 0);
        i32      w = vtwidth(e->type);
        if (e->kind==E_LOCAL && !e->low) {
            xret(x, e->local, w);
        } else {
            xmat(x, e);
            if (code->rslots<=code->pslots && xretarget(x, e, 0)) {
                xemit(x, IR_RETP);
            } else {
                xret(x, e->slot, w);
            }
        }
    } else {
        for (i32 k = 0; k < n; k++) {
            xmat(x, xopd(x, k));
        }
        xret(x, n ? xopd(x, n-1)->slot : 0, code->rslots);
    }
    xdiscard(x);
    xtransfer(x);
}


// Hooks

// Set the Code's slot fields and ctl[0]'s state, and open the entry
// chain. The IR starts at perm->beg.
static void xbegin(Xlat *x, Code *c, DefType *type, ValType *locals,
                   i32 nlocals)
{
    affirm(nlocals >= type->nparams);
    i32 p = 0;
    i32 r = 0;
    i32 l = 0;
    b32 wide = 0;
    for (i32 i = 0; i < type->nresults; i++) {
        r += vtwidth(type->vals[type->nparams+i]);
    }
    for (i32 i = 0; i < nlocals; i++) {
        i32 w = vtwidth(locals[i]);
        wide |= w > 1;
        if (i < type->nparams) {
            p += w;
        } else {
            l += w;
        }
    }
    if (p + (l>4 ? l : 4) > SWASHM_MAXFRAME || r > SWASHM_MAXFRAME) {
        failat(x->err, x->at, SWASHM_LIMIT, "function frame too large");
        return;
    }
    c->pslots = (u16)p;
    c->rslots = (u16)r;
    c->zfrom  = (u16)p;
    c->zcount = (u16)l;

    Xstate *t = makeback<Xstate>(x->scratch);
    u16    *a = makeback<u16>(x->scratch, p+l);
    u16    *s = wide ? makeback<u16>(x->scratch, nlocals) : 0;
    if (!t || !a || (wide && !s) || !makebytes(x->perm, 0, alignof(Cell))) {
        fail(x->err, SWASHM_OOM, "out of memory");
        return;
    }
    x->t = t;
    t->ir      = (Cell *)x->perm->beg;
    t->cand    = -1;
    t->eqzof   = -1;
    t->last    = -1;
    t->prev    = -1;
    t->first   = x->at;
    t->aliases = a;
    t->lslot   = s;
    for (i32 i = 0, slot = 0; wide && i<nlocals; i++) {
        s[i] = (u16)slot;
        slot += vtwidth(locals[i]);
    }
    if (xframenew(x, x->ctl)) {
        xopen(x, xsite(x, 0, SITE_CODE));
    }
    xexnbegin(x, locals, nlocals, type->nparams);
}

// nop, drop, select, the fixed-signature rows, ref.is_null, and from M9
// ref.as_non_null.
static void xbinary(Xlat *x, i32 irop, i32 home);

static void xsimple(Xlat *x, i32 irop, i32 npop, i32, ValType result)
{
    Xstate *t = x->t;
    if (t->dead) {
        return;
    }
    xpeak(x, x->top);
    xtick(x);
    if (irop == IR_NONE) {                  // nop, drop
        if (npop) {
            xrelease(x, xopd(x, 0));
            t->cand = -1;
        }
        return;
    }
    if (!x->plain && x->wop==WOP_I32WRAPI64) {  // no code: read low
        Operand *e = xopd(x, 0);
        x->out.kind  = e->kind;
        x->out.local = e->local;
        x->out.imm   = (u32)e->imm;
        x->out.low   = e->kind != E_CONST;
        return;
    }
    if (!x->plain && x->wop==WOP_I64EXTENDI32U && !xopd(x, 0)->low) {
        irop = IR_RETYPE;                       // I12: zero-extended already
    }
    if (irop==IR_RETYPE || irop==IR_REFASNN) {  // the same bits, where
        Operand *e = xopd(x, 0);                //   they are
        if (irop == IR_REFASNN) {               // ref.as_non_null checks
            u16 a = xloc(x, e);                 //   them (M9)
            xemit(x, IR_REFASNN)[1].r.a = a;
        }
        x->out.kind  = e->kind;
        x->out.local = e->local;
        x->out.imm   = e->imm;
        x->out.low   = e->low;              // f32.reinterpret_i32
        return;
    }

    affirm(npop>=1 && npop<=3);
    i32 home = xopd(x, npop-1)->slot;
    xpeak(x, home + vtwidth(result));
    if (npop == 1) {
        Operand *e    = xopd(x, 0);
        u16      a    = xloclow(x, e);      // every unary op's i32 is read low
        b32      prod = xcandlen(x) && e->kind==E_TEMP &&
                        t->ir[t->cand+1].r.d==e->slot;
        i32      from = prod ? t->cand : -1;
        Cell    *c    = xemit(x, irop);
        c[1].r.d = (u16)home;
        c[1].r.a = a;
        if (irop == IR_I32EQZ) {
            t->eqzof = from;
        }
    } else if (npop == 2) {
        xbinary(x, irop, home);
    } else {                                // select
        u16   a = xloc(x, xopd(x, 2));
        u16   b = xloc(x, xopd(x, 1));
        u16   s = xloclow(x, xopd(x, 0));
        Cell *c = xemit(x, irop);
        c[1].r.d = (u16)home;
        c[1].r.a = a;
        c[1].r.b = b;
        c[1].r.c = s;
    }
    for (i32 k = 0; k < npop; k++) {
        xrelease(x, xopd(x, k));
    }

    // NaN canonicalization (§7.8): the result again, in place
    i32 canon = -1;
    switch (irop) {
    case IR_F32ADD:   case IR_F32SUB:   case IR_F32MUL:   case IR_F32DIV:
    case IR_F32MIN:   case IR_F32MAX:   case IR_F32SQRT:  case IR_F32CEIL:
    case IR_F32FLOOR: case IR_F32TRUNC: case IR_F32NEAREST:
    case IR_F32DEMOTEF64:
        canon = IR_CANONF32;
        break;
    case IR_F64ADD:   case IR_F64SUB:   case IR_F64MUL:   case IR_F64DIV:
    case IR_F64MIN:   case IR_F64MAX:   case IR_F64SQRT:  case IR_F64CEIL:
    case IR_F64FLOOR: case IR_F64TRUNC: case IR_F64NEAREST:
    case IR_F64PROMOTEF32:
        canon = IR_CANONF64;
        break;
    }
    if (canon>=0 && (x->m->flags & SWASHM_LOAD_CANONNAN)) {
        Cell *c = xemit(x, canon);
        c[1].r.d = (u16)home;
        c[1].r.a = (u16)home;
    }
}

// The row computing the same with its operands swapped, or -1:
// commutative integer ops, and compares mirrored (k < x is x > k, exact
// for floats too). Float arithmetic never swaps, since which NaN payload
// propagates depends on the order (§6.4).
static i32 xmirror(i32 wop)
{
    static u8 const pairs[][2] = {
        {0x48, 0x4a}, {0x49, 0x4b}, {0x4c, 0x4e}, {0x4d, 0x4f},    // i32
        {0x53, 0x55}, {0x54, 0x56}, {0x57, 0x59}, {0x58, 0x5a},    // i64
        {0x5d, 0x5e}, {0x5f, 0x60}, {0x63, 0x64}, {0x65, 0x66},    // f32, f64
    };
    WasmOp op = wasmops[wop];
    if (op.prefix) {
        return -1;
    }
    switch (op.code) {
    case 0x46: case 0x47: case 0x51: case 0x52:             // eq, ne
    case 0x5b: case 0x5c: case 0x61: case 0x62:
    case 0x6a: case 0x6c: case 0x71: case 0x72: case 0x73:  // add mul and
    case 0x7c: case 0x7e: case 0x83: case 0x84: case 0x85:  //   or xor
        return wop;
    }
    for (i32 i = 0; i < countof(pairs); i++) {
        if (op.code == pairs[i][0]) return wasmoprow(0, pairs[i][1]);
        if (op.code == pairs[i][1]) return wasmoprow(0, pairs[i][0]);
    }
    return -1;
}

// The integer shift-then-ALU op (irops_fused.inc) for shift producer
// sop and consumer op, and the count: a rotr is a rotl by -k. -1 if none.
static_assert(IR_I32XORROTLI-IR_I32ADDSHLI==15, "shift-alu order");
static_assert(IR_I64ADDSHLI-IR_I32ADDSHLI==16, "shift-alu order");
static i32 xshiftop(i32 sop, i32 op, i32 *k)
{
    u32 n  = (u32)*k;
    i32 sh = 0;                             // the shift's column
    b32 wide = 0;
    switch (sop) {
    case IR_I32SHLI:  sh = 0;                       break;
    case IR_I32SHRSI: sh = 1;                       break;
    case IR_I32SHRUI: sh = 2;                       break;
    case IR_I32ROTLI: sh = 3;                       break;
    case IR_I32ROTRI: sh = 3;  n = 0 - n;           break;
    case IR_I64SHLI:  sh = 0;  wide = 1;            break;
    case IR_I64SHRSI: sh = 1;  wide = 1;            break;
    case IR_I64SHRUI: sh = 2;  wide = 1;            break;
    case IR_I64ROTLI: sh = 3;  wide = 1;            break;
    case IR_I64ROTRI: sh = 3;  wide = 1;  n = 0 - n; break;
    default:          return -1;
    }
    i32 row = -1;                           // the op's row of four
    switch (op) {
    case IR_I32ADD: row = wide ? -1 : 0;    break;
    case IR_I32AND: row = wide ? -1 : 1;    break;
    case IR_I32OR:  row = wide ? -1 : 2;    break;
    case IR_I32XOR: row = wide ? -1 : 3;    break;
    case IR_I64ADD: row = wide ?  0 : -1;   break;
    case IR_I64AND: row = wide ?  1 : -1;   break;
    case IR_I64OR:  row = wide ?  2 : -1;   break;
    case IR_I64XOR: row = wide ?  3 : -1;   break;
    }
    if (row < 0) {
        return -1;
    }
    *k = (i32)(n & (wide ? 63 : 31));
    return IR_I32ADDSHLI + 16*wide + 4*row + sh;
}

// Fuse the last instruction, the producer of temp operand l or r, into
// binary op irop reading slots a and b (§6.10): an integer shift by a
// constant into an add, and, or or xor (DABI), commutative, so the
// count's operand goes in r.a; an f64 add, sub or mul into another
// (DABC), keeping the operand order. Returns whether it did.
static_assert(IR_F64SUB-IR_F64ADD==1 && IR_F64MUL-IR_F64ADD==2, "f64 ops");
static_assert(IR_F64MULMULR-IR_F64ADDADD==17, "f64 chain order");
static b32 xfusebinary(Xlat *x, i32 irop, i32 home, Operand *l, Operand *r,
                       u16 a, u16 b)
{
    Xstate *t = x->t;
    if (!xcandlen(x)) {
        return 0;
    }
    Cell *c    = t->ir + t->cand;
    i32   cop  = (i32)c[0].op;
    u16   cd   = c[1].r.d;
    b32   left = l->kind==E_TEMP && l->slot==cd;
    b32   rite = r->kind==E_TEMP && r->slot==cd;
    if (!left && !rite) {
        return 0;
    }
    u16 other = left ? b : a;
    if (irinfo[cop].format == FMT_DAI) {
        i32 k  = c[1].ri.i;
        i32 op = xshiftop(cop, irop, &k);
        if (op < 0) {
            return 0;
        }
        c[0].op  = (u64)op;
        c[1].r.d = (u16)home;               // r.a, the shifted, stays
        c[1].r.b = other;
        c[1].r.c = (u16)k;
        return 1;
    }
    b32 f1 = cop>=IR_F64ADD && cop<=IR_F64MUL;
    b32 f2 = irop>=IR_F64ADD && irop<=IR_F64MUL;
    if (!f1 || !f2 || irinfo[cop].format!=FMT_DAB) {
        return 0;
    }
    i32 op = IR_F64ADDADD + 3*(cop - IR_F64ADD) + (irop - IR_F64ADD);
    c[0].op  = (u64)(op + (left ? 0 : 9));
    c[1].r.d = (u16)home;                   // r.a and r.b stay
    c[1].r.c = other;
    return 1;
}

// A binary op, with a constant operand as an immediate where a form
// exists (§6.4 rule 1): imm32 for integers when it fits, imm64 bits for
// floats; x - k is x + -k. Else it may fuse with its producer.
static void xbinary(Xlat *x, i32 irop, i32 home)
{
    Operand *l   = xopd(x, 1);
    Operand *r   = xopd(x, 0);
    i32      wop = x->wop;
    if (!x->plain && l->kind==E_CONST && r->kind!=E_CONST) {
        i32 m = xmirror(wop);
        if (m >= 0) {
            Operand *e = l;
            l   = r;
            r   = e;
            wop = m;
        }
    }
    if (!x->plain && r->kind==E_CONST) {
        i32     immop = wasmops[wop].immop;
        u64     k     = r->imm;
        ValType type  = r->type;
        if (wop == WOP_I32SUB) {
            immop = IR_I32ADDI;
            k     = (u32)(0u - (u32)k);
        } else if (wop == WOP_I64SUB) {
            immop = IR_I64ADDI;
            k     = 0 - k;
        }
        b32 fits = type==VT_I32 || type==VT_F32 || type==VT_F64 ||
                   (type==VT_I64 && (i64)(i32)k==(i64)k);
        if (immop>=0 && fits) {
            u16   a = xloclow(x, l);
            Cell *c = xemit(x, immop);
            c[1].r.d = (u16)home;
            c[1].r.a = a;
            if (irinfo[immop].format == FMT_DAK) {
                c[2].k = k;
            } else {
                c[1].ri.i = (i32)(u32)k;
            }
            return;
        }
    }
    l = xopd(x, 1);                         // no imm form: irop's order
    r = xopd(x, 0);
    u16 a = xloclow(x, l);
    u16 b = xloclow(x, r);
    if (xfusebinary(x, irop, home, l, r, a, b)) {
        return;                             // still the candidate
    }
    Cell *c = xemit(x, irop);
    c[1].r.d = (u16)home;
    c[1].r.a = a;
    c[1].r.b = b;
}

// local.get, set and tee. Outside GC modules a traced local (r) is never
// aliased (M10, §11.7); in a GC module one may be, its value living in
// the local (§11.8). Either way a set of a traced local (g) is no
// BRCOPY's COPY.
static void xlocal(Xlat *x, i32 wasmop, u32 index)
{
    Xstate *t = x->t;
    if (t->dead) {
        return;
    }
    xpeak(x, x->top);
    xtick(x);
    i32 l = t->lslot ? t->lslot[index] : (i32)index;
    i32 w = vtwidth(x->locals[index]);
    b32 r = !t->gc && vttraced(x->locals[index]);
    b32 g = r || (t->tslot && t->tslot[l]);
    if (wasmop == WOP_LOCALGET) {
        xpeak(x, x->top + w);
        if (x->plain || r) {
            xcopy(x, x->top, l, w);
        } else {
            xalias(x, l);
        }
        return;
    }

    // set, tee: the value goes to the local, after its aliases go home
    Operand *e = xopd(x, 0);
    if (r && wasmop==WOP_LOCALTEE && e->kind==E_LOCAL) {
        xmat(x, e);                         // nullexnref's: the result stays
    }                                       //   in its home slot
    if (e->low) {                           // the wrap, into the local
        i32 src = e->kind==E_LOCAL ? e->local : e->slot;
        xrelease(x, e);
        e->low = 0;
        if (src != l) {
            xinvalidate(x, l);
        }
        Cell *c = xemit(x, IR_I32WRAPI64);
        c[1].r.d = (u16)l;
        c[1].r.a = (u16)src;
        t->cand  = -1;
    } else if (e->kind==E_LOCAL && e->local==l) {
        xrelease(x, e);                     // it is there already
    } else {
        u8  kind = e->kind;
        i32 src  = kind==E_LOCAL ? e->local : e->slot;
        u64 imm  = e->imm;
        xrelease(x, e);
        xinvalidate(x, l);
        if (kind == E_CONST) {
            // A declared local still holds entry's zero while nothing is
            // emitted at the top level: no write yet, nor any label a
            // loop could return to (§6.7). Plain mode keeps the CONST.
            if (x->plain || imm || l<x->code->zfrom || x->nctl!=1 ||
                xhere(x)) {
                xconstto(x, l, imm);
            }
        } else if (kind==E_LOCAL || (r && wasmop==WOP_LOCALTEE) ||
                   !xretarget(x, e, l)) {
            xcopy(x, l, src, w);
        }
        if (kind==E_CONST && r && wasmop==WOP_LOCALTEE) {
            x->out.kind = E_CONST;          // still pending, for its home
            x->out.imm  = imm;
        } else if (g) {
            t->last = -1;   // no BRCOPY: the popped temp is live until
        }                   //   the COPY, but the br's map won't say so
    }
    if (wasmop==WOP_LOCALTEE && !x->plain && !r) {
        xalias(x, l);                       // plain: still in its home slot
    }
}

static void xglobal(Xlat *x, i32 wasmop, u32 index)
{
    Xstate *t = x->t;
    if (t->dead) {
        return;
    }
    xpeak(x, x->top);
    xtick(x);
    i32 w = vtwidth(x->m->globals[index].type);
    if (wasmop == WOP_GLOBALGET) {
        Cell *c = xemit(x, w==2 ? IR_GLOBALGETV : IR_GLOBALGET);
        c[1].ri.d = (u16)x->top;
        c[1].ri.i = (i32)index;
        xpeak(x, x->top + w);
    } else {
        Operand *e  = xopd(x, 0);
        u16      s  = xloc(x, e);
        i32      op = w==2 ? IR_GLOBALSETV : IR_GLOBALSET;
        if (t->gc && vtbarrier(x->m, x->m->globals[index].type)) {
            op = IR_GLOBALSETREF;           // M12's barrier (§11.8)
        }
        Cell    *c  = xemit(x, op);
        c[1].ri.d = s;
        c[1].ri.i = (i32)index;
        xrelease(x, e);
    }
}

// A constant stays pending (§6.4), but for plain mode and v128.
static void xconst(Xlat *x, ValType type, u64 lo, u64 hi)
{
    Xstate *t = x->t;
    if (t->dead) {
        return;
    }
    xpeak(x, x->top);
    xtick(x);
    i32 home = x->top;
    xpeak(x, home + vtwidth(type));
    if (vtwidth(type) == 2) {
        Cell *c = xemit(x, IR_CONSTV);
        c[1].r.d = (u16)home;
        for (i32 i = 0; i < 8; i++) {       // the LE image on any host
            ((u8 *)(c+2))[i] = (u8)(lo >> 8*i);
            ((u8 *)(c+3))[i] = (u8)(hi >> 8*i);
        }
    } else if (x->plain) {
        xconstto(x, home, lo);
    } else {
        x->out.kind = E_CONST;
        x->out.imm  = lo;
    }
}

// block, loop, if: aliases go home, loop and if params too, and a loop
// binds its label here. if branches to its else arm on a false condition.
static void xblock(Xlat *x, Ctl *c)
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
    switch (c->op) {
    case CTL_BLOCK:
        xunalias(x);
        return;
    case CTL_LOOP:
        xunalias(x);
        for (i32 k = 0; k < c->nparams; k++) {
            xmat(x, xopd(x, k));
        }
        xrefloop(x, c);                     // M10: its label writes them
        xbindloop(x, f);
        return;
    }

    affirm(c->op == CTL_IF);
    xtick(x);
    Operand *cond = xopd(x, 0);
    Cell    *br   = 0;
    if (cond->kind == E_LOCAL) {            // read where it is
        i32 l = cond->local;
        xrelease(x, cond);
        xunalias(x);
        for (i32 k = 1; k <= c->nparams; k++) {
            xmat(x, xopd(x, k));
        }
        br = xemit(x, IR_BRZ);
        br[1].r.a = (u16)l;
    } else {
        xunalias(x);
        for (i32 k = 1; k <= c->nparams; k++) {
            xmat(x, xopd(x, k));
        }
        br = xcondbr(x, cond, 1);
    }
    xedgeto(x, xbrcell(x, br), &f->els, 0);
    xclose(x);
    xopen(x, xsite(x, br+1, SITE_FALL));
}

// The then arm ends: its results go home and jump to the end, and the
// else arm starts at the false edge.
static void xelse(Xlat *x, Ctl *c)
{
    Xstate *t = x->t;
    Xframe *f = xframeof(x, c);
    xpeak(x, x->top);
    xrefgroup(x, c->base, c->bt==BT_TYPE ? (i32)c->type : -1, 0);
    if (!t->dead) {
        for (i32 k = 0; k < c->nresults; k++) {
            xmat(x, xopd(x, k));
        }
        Cell *br = xemit(x, IR_BR);
        xedgeto(x, br+1, &f->label, 0);
        xtransfer(x);
    }
    xbind(x, &f->els);
}

// Results go home on the live path, then the frame's labels bind. The
// function's end returns, on the live path and from the function's
// label, where branches left the results in their home slots.
static void xend(Xlat *x, Ctl *c)
{
    Xstate *t = x->t;
    Xframe *f = xframeof(x, c);
    xpeak(x, x->top);
    if (c->op == CTL_FUNC) {                // free, but for its results
        xcharge(x, x->code->rslots / 4);
    }
    xrefgroup(x, c->base, c->bt==BT_TYPE ? (i32)c->type : -1, 1);
    if (c->op == CTL_TRY) {
        xexnend(x, c);                      // the range closes here
    }
    if (c->op == CTL_FUNC) {
        if (!t->dead) {
            xreturnop(x);
        }
        if (xbind(x, &f->label)) {
            xret(x, c->base, x->code->rslots);
            xtransfer(x);
        }
        return;
    }
    if (!t->dead) {
        for (i32 k = 0; k < c->nresults; k++) {
            xmat(x, xopd(x, k));
        }
    }
    if (c->op == CTL_IF) {                  // no else: the false edge
        xbind(x, &f->els);
    }
    if (c->op == CTL_LOOP) {
        if (t->loops == f) {                // no branch can target it now
            t->loops = f->nextloop;
        }
        affirm(f->label.closed || t->loops!=f);
    } else {
        xbind(x, &f->label);
    }
}

// An unconditional br that moves nothing, after a COPY, the last
// instruction with no label bound since: the COPY grows into BRCOPY,
// which takes the br's offset map entry (§6.10). Returns its branch
// cell, or 0 if it doesn't fuse and the caller emits BR.
static Cell *xbrcopy(Xlat *x)
{
    Xstate *t = x->t;
    if (x->plain || x->err->status || t->last<0 ||
        t->last+2!=xhere(x) || t->ir[t->last].op!=IR_COPY ||
        xrefclash(x, t->last)) {
        return 0;
    }
    // The br's map may name the slot the COPY writes, and BRCOPY charges,
    // so may stop, before it writes
    if (xrefreads(x, t->ir[t->last+1].r.d)) {
        return 0;
    }
    Cell *c = t->ir + t->last;
    if (xcells(x, 1) == x->sink) {
        return 0;                           // out of memory
    }
    c[0].op = (u64)IR_BRCOPY;
    xmapadd(x, t->last);
    t->cand = -1;
    t->prev = -1;
    return c + 2;
}

// br_on_null, or br_on_non_null if nonnull (M9, §11.6), the reference
// on top: br_if's shape with a 64-bit test of the reference, BRNULL or
// BRNONNULL when values move, else BRZ64 or BRNZ64. br_on_null's label
// takes the values below the reference, which stays, now non-null, for
// the fall path. br_on_non_null's label ends with the reference itself,
// which the validator pops after, so its alias goes.
static void xbrnull(Xlat *x, b32 nonnull, Ctl *target)
{
    Operand *ref  = xopd(x, 0);
    Xmove    mv   = xcarry(x, target, !nonnull);
    u16      s    = xloc(x, ref);
    Site    *fall = 0;
    if (mv.n && mv.src!=mv.dst) {
        Cell *c = xemit(x, nonnull ? IR_BRNONNULL : IR_BRNULL);
        c[1].r.d = mv.dst;
        c[1].r.a = mv.src;
        c[1].r.b = mv.n;
        c[1].r.c = s;
        xedge(x, c+3, target);
        fall = xsite(x, c+2, SITE_FUEL);
    } else {
        Cell *c = xemit(x, nonnull ? IR_BRNZ64 : IR_BRZ64);
        c[1].r.a = s;
        xedge(x, c+2, target);
        fall = xsite(x, c+1, SITE_FALL);
    }
    if (nonnull) {
        xrelease(x, ref);
    }
    xclose(x);
    xopen(x, fall);
}

static void xbr(Xlat *x, i32 wasmop, Ctl *target)
{
    Xstate *t = x->t;
    if (t->dead) {
        return;
    }
    xpeak(x, x->top);
    b32 above = wasmop!=WOP_BR && wasmop!=WOP_BRONNONNULL;
    xtickn(x, xcarried(x, target, above));
    if (wasmop == WOP_BR) {
        if (target == x->ctl) {             // the function's label: return
            xreturnop(x);
            return;
        }
        Xmove mv = xcarry(x, target, 0);
        if (mv.n && mv.src!=mv.dst) {
            Cell *c = xemit(x, IR_BRM);
            c[1].r.d = mv.dst;
            c[1].r.a = mv.src;
            c[1].r.b = mv.n;
            xedge(x, c+2, target);
        } else {
            Cell *b = xbrcopy(x);
            xedge(x, b ? b : xemit(x, IR_BR)+1, target);
        }
        xdiscard(x);
        xtransfer(x);
        return;
    }

    if (wasmop==WOP_BRONNULL || wasmop==WOP_BRONNONNULL) {
        xbrnull(x, wasmop==WOP_BRONNONNULL, target);
        return;
    }

    // br_if: the values stay where they are on the fall path
    Operand *cond = xopd(x, 0);
    Xmove    mv   = xcarry(x, target, 1);
    Site    *fall = 0;
    if (mv.n && mv.src!=mv.dst) {
        u16   s = xloc(x, cond);
        Cell *c = xemit(x, IR_BRCM);
        c[1].r.d = mv.dst;
        c[1].r.a = mv.src;
        c[1].r.b = mv.n;
        c[1].r.c = s;
        xedge(x, c+3, target);
        fall = xsite(x, c+2, SITE_FUEL);
    } else {
        Cell *c = xcondbr(x, cond, 0);
        xedge(x, xbrcell(x, c), target);
        fall = xsite(x, c+1, SITE_FALL);
    }
    xrelease(x, cond);
    xclose(x);
    xopen(x, fall);
}

// One BRTABLE: the values move from one span to each entry's dst.
static void xbrtable(Xlat *x, Ctl **targets, i32 n)
{
    Xstate *t = x->t;
    if (t->dead) {
        return;
    }
    xpeak(x, x->top);
    xtickn(x, xcarried(x, targets[n-1], 1));
    Xmove    mv  = xcarry(x, targets[n-1], 1);
    Operand *idx = xopd(x, 0);
    u16      s   = xloclow(x, idx);
    Cell    *c   = xemit(x, IR_BRTABLE);
    c[1].r.a  = s;
    c[1].r.b  = mv.src;
    c[1].r.c  = mv.n;
    c[2].w.lo = (u32)(n - 1);
    for (i32 i = 0; i < n; i++) {
        Cell *b = xcells(x, 1);
        b->br.x = targets[i]->base;
        xedge(x, b, targets[i]);
    }
    xrelease(x, idx);
    xdiscard(x);
    xtransfer(x);
}

static void xreturn(Xlat *x)
{
    Xstate *t = x->t;
    if (t->dead) {
        return;
    }
    xpeak(x, x->top);
    xtickn(x, x->code->rslots);
    xreturnop(x);
}

// The callee's frame starts at the first argument, materialized in its
// home slot with the rest (§6.7). A tail call (§11.1) ends the chain and
// the function: TCALL replaces the frame, and TCALLX and TCALLI do too
// unless the callee is a host function, which returns to the RETN that
// follows them, of the R result slots, at the base, that the callee and
// this function share. An i64 table's call_indirect and
// return_call_indirect are CALLI64 and TCALLI64 (§11.4), alike but for
// the index's width. call_ref and return_call_ref (M9, §11.6) are CALLR
// and TCALLR, in CALLI's format: the reference where CALLI has its
// index, the type in cell 2's w.lo, and no table.
//
// A TCALL whose np arguments are, in order, aliases of the locals at
// slots 0, 1, ... (a v128 taking two) has them already where the callee
// wants them: it releases the aliases, emits no COPY, and names base 0,
// which tailentry moves nothing from (§6.4 rule 8). Anything else, as a
// reordered or partial match, materializes them all. The peak keeps the
// home base, so the frame, and with it each stack check, is unchanged.
static b32 xinplace(Xlat *x, i32 np)
{
    i32 slot = 0;
    for (i32 k = np-1; k >= 0; k--) {
        Operand *e = xopd(x, k);
        if (e->kind!=E_LOCAL || e->local!=slot || e->low) {
            return 0;
        }
        slot += vtwidth(e->type);
    }
    return 1;
}

static void xcall(Xlat *x, i32 wasmop, u32 index, u32 table)
{
    Xstate *t = x->t;
    if (t->dead) {
        return;
    }
    xpeak(x, x->top);
    swashm_Module *m        = x->m;
    i32            byref    = wasmop==WOP_CALLREF ||
                              wasmop==WOP_RETURNCALLREF;
    i32            indirect = wasmop==WOP_CALLINDIRECT ||
                              wasmop==WOP_RETURNCALLINDIRECT || byref;
    i32            tail     = wasmop==WOP_RETURNCALL ||
                              wasmop==WOP_RETURNCALLINDIRECT ||
                              wasmop==WOP_RETURNCALLREF;
    u32            typeidx  = indirect ? index : m->functypes[index];
    DefType       *d        = m->types + typeidx;
    i32            np       = d->nparams;
    i32            base     = np       ? xopd(x, indirect+np-1)->slot :
                              indirect ? xopd(x, 0)->slot : x->top;
    i32            home     = base;
    i32            ps       = 0;
    i32            rs       = 0;
    for (i32 i = 0; i < d->nparams; i++) {
        ps += vtwidth(d->vals[i]);
    }
    for (i32 i = 0; i < d->nresults; i++) {
        rs += vtwidth(d->vals[d->nparams+i]);
    }
    // A tail call moves the arguments, or the results of a host callee
    xtickn(x, !tail ? 0 : ps>rs ? ps : rs);
    if (tail && np && !indirect && index>=(u32)m->nfuncimports &&
        !x->plain && xinplace(x, np)) {
        for (i32 k = 0; k < np; k++) {
            xrelease(x, xopd(x, k));
        }
        base = 0;
    }
    for (i32 k = 0; k < np; k++) {
        xmat(x, xopd(x, indirect+k));
    }
    b32 local = 0;
    if (indirect) {
        Operand *e  = xopd(x, 0);
        u16      s  = xloc(x, e);
        i32      op = byref ? (tail ? IR_TCALLR : IR_CALLR) :
                      irpick(m, tail ? IR_TCALLI : IR_CALLI, table, 0);
        Cell    *c  = xemit(x, op);
        c[1].r.d  = (u16)base;
        c[1].r.a  = s;
        c[2].w.lo = typeidx;
        c[2].w.hi = table;
        xrelease(x, e);
    } else if (index < (u32)m->nfuncimports) {
        Cell *c = xemit(x, tail ? IR_TCALLX : IR_CALLX);
        c[1].ri.d = (u16)base;
        c[1].ri.i = (i32)index;
    } else {
        Cell *c = xemit(x, tail ? IR_TCALL : IR_CALL);
        c[1].r.d  = (u16)base;
        c[2].w.lo = index - (u32)m->nfuncimports;
        local = 1;
    }
    xpeak(x, home + (ps>rs ? ps : rs));
    xrefgroup(x, home, (i32)typeidx, 1);
    if (tail) {
        if (!local) {
            Cell *c = xemit(x, IR_RETN);
            c[1].r.a = (u16)base;
            c[1].r.b = (u16)rs;
        }
        xdiscard(x);
        xtransfer(x);
    }
}

// Fuse the last instruction, the producer of address temp a, into load
// or store irop of value slot v (the loaded or the stored): i32.add k
// with offset 0 into the A form, i32.shl k into the X form (§6.10 row 7,
// irops_fused.inc). Returns whether it did.
static_assert(IR_I32STORE16-IR_I32LOAD==12, "memory op order");
static_assert(IR_I32STORE16A-IR_I32LOADA==12, "memory op order");
static_assert(IR_I32STORE16X-IR_I32LOADX==12, "memory op order");
static b32 xfusemem(Xlat *x, i32 irop, Operand *a, u16 v, u64 offset)
{
    Xstate *t = x->t;
    if (!xcandlen(x) || irop<IR_I32LOAD || irop>IR_I32STORE16) {
        return 0;
    }
    Cell *c   = t->ir + t->cand;
    i32   cop = (i32)c[0].op;
    if (a->kind!=E_TEMP || a->slot!=c[1].ri.d) {
        return 0;
    }
    b32 produces = (irinfo[irop].flags & PRODUCES) != 0;
    if (cop==IR_I32ADDI && !offset) {
        c[0].op   = (u64)(IR_I32LOADA + (irop - IR_I32LOAD));
        c[1].ri.d = v;                      // ri.a and the add's k stay
    } else if (cop == IR_I32SHLI) {
        i32 k = c[1].ri.i & 31;
        if (xcells(x, 1) == x->sink) {
            return 1;                       // out of memory
        }
        c[0].op   = (u64)(IR_I32LOADX + (irop - IR_I32LOAD));
        c[1].r.d  = v;                      // r.a, the shifted, stays
        c[1].r.b  = (u16)k;
        c[1].r.c  = 0;
        c[2].w.lo = (u32)offset;
    } else {
        return 0;
    }
    xmapadd(x, t->cand);
    t->cand = produces ? t->cand : -1;
    return 1;
}

// Fuse i64 store irop of slot v at slot a plus offset into the last
// instruction, an I64STORE of v at a plus offset + 8 with no label bound
// since, as an I64STORE2 at offset (§6.10, irops_fused.inc). Its check
// and its trap are the first store's, whose offset map entry it keeps.
// The last instruction is not final yet, so not an acc variant: xaccpick
// picks I64STORE2_AD later. Returns whether it did.
static b32 xstorepair(Xlat *x, i32 irop, u16 a, u16 v, u64 offset)
{
    Xstate *t = x->t;
    if (x->plain || x->err->status || irop!=IR_I64STORE || t->last<0 ||
        t->last+2!=xhere(x)) {
        return 0;
    }
    Cell *c = t->ir + t->last;
    if (c[0].op!=(u64)IR_I64STORE || c[1].ri.d!=v || c[1].ri.a!=a ||
        (u32)c[1].ri.i!=offset+8) {
        return 0;
    }
    c[0].op   = (u64)IR_I64STORE2;
    c[1].ri.i = (i32)(u32)offset;
    return 1;
}

// Loads (DAI) and stores (SAI) of memory 0 with i32 addresses and a u32
// offset; any other access is irop's M form, MEMX, which no fusion
// touches: cell 2 the u64 offset, cell 3's w.lo the memory (§6.8,
// §11.4). An offset of 2^32 or more takes MEMX too, though validation
// leaves none for an i32 memory.
static void xmem(Xlat *x, i32 irop, u32 memidx, u64 offset)
{
    Xstate *t = x->t;
    if (t->dead) {
        return;
    }
    xpeak(x, x->top);
    xtick(x);
    i32 op = offset>0xffffffffu ? irmemx(irop)
                                : irpick(x->m, irop, memidx, 0);
    if (op != irop) {
        b32      store = !(irinfo[op].flags & PRODUCES);
        Operand *a     = xopd(x, store);
        i32      home  = a->slot;
        u16      as    = xloc(x, a);
        u16      vs    = store ? xloc(x, xopd(x, 0)) : (u16)home;
        Cell    *c     = xemit(x, op);
        c[1].r.d  = vs;
        c[1].r.a  = as;
        c[2].k    = offset;
        c[3].w.lo = memidx;
        for (i32 k = 0; k <= store; k++) {
            xrelease(x, xopd(x, k));
        }
        xpeak(x, home + (store ? 0 : irinfo[op].width));
        return;
    }
    if (irinfo[irop].format == FMT_SAI) {
        Operand *a  = xopd(x, 1);
        Operand *v  = xopd(x, 0);
        u16      as = xloclow(x, a);
        u16      vs = xloclow(x, v);        // stores write the low bytes
        if (!xfusemem(x, irop, a, vs, offset) &&
            !xstorepair(x, irop, as, vs, offset)) {
            Cell *c = xemit(x, irop);
            c[1].ri.d = vs;
            c[1].ri.a = as;
            c[1].ri.i = (i32)(u32)offset;
        }
        xrelease(x, a);
        xrelease(x, v);
    } else {
        Operand *a    = xopd(x, 0);
        i32      home = a->slot;
        u16      as   = xloclow(x, a);
        if (!xfusemem(x, irop, a, (u16)home, offset)) {
            Cell *c = xemit(x, irop);
            c[1].ri.d = (u16)home;
            c[1].ri.a = as;
            c[1].ri.i = (i32)(u32)offset;
        }
        xrelease(x, a);
        xpeak(x, home + 1);
    }
}

// Memory size and growth, tables, bulk operations, references, and
// unreachable: DX, BULK and TRAP ops, operands deepest first. irpick
// names the op: the M form off memory 0 with i32 addresses, the 64 form
// of an i64 table (§11.4); their fields are the 2.0 op's. In a GC
// module, table.set of an i32 table whose type vtbarrier accepts is
// TABLESETREF, with TABLESET's fields (M12, §11.8).
static void xmisc(Xlat *x, i32 irop, u32 a, u32 b)
{
    Xstate *t = x->t;
    if (t->dead) {
        return;
    }
    xpeak(x, x->top);
    xtick(x);
    if (irop == IR_TRAP) {
        xemit(x, IR_TRAP)[1].w.lo = a;
        xdiscard(x);
        xtransfer(x);
        return;
    }

    i32 npop = 0;
    switch (irop) {
    case IR_MEMSIZE:   case IR_TABLESIZE: case IR_DATADROP:
    case IR_ELEMDROP:  case IR_REFFUNC:
        npop = 0;
        break;
    case IR_MEMGROW:   case IR_TABLEGET:
        npop = 1;
        break;
    case IR_TABLESET:  case IR_TABLEGROW:
        npop = 2;
        break;
    case IR_TABLEFILL: case IR_MEMINIT:   case IR_MEMCOPY:
    case IR_MEMFILL:   case IR_TABLEINIT: case IR_TABLECOPY:
        npop = 3;
        break;
    default:
        affirm(0);
    }
    u16 s[3] = {};
    for (i32 k = 0; k < npop; k++) {
        s[k] = xloc(x, xopd(x, npop-1-k));
    }
    i32    op   = irpick(x->m, irop, a, b);
    if (op==IR_TABLESET && t->gc && vtbarrier(x->m, x->m->tables[a].type)) {
        op = IR_TABLESETREF;                // M12's barrier (§11.8)
    }
    IrInfo info = irinfo[op];
    i32    home = npop ? xopd(x, npop-1)->slot : x->top;
    i32    d    = info.flags&PRODUCES ? home : 0;
    Cell  *c    = xemit(x, op);
    if (info.format == FMT_DX) {
        c[1].ri.d = (u16)(irop==IR_TABLESET ? s[1] : d);
        c[1].ri.a = s[0];
        c[1].ri.i = (i32)a;
    } else {
        affirm(info.format == FMT_BULK);
        c[1].r.d  = (u16)d;
        c[1].r.a  = s[0];
        c[1].r.b  = s[1];
        c[1].r.c  = s[2];
        c[2].w.lo = a;
        c[2].w.hi = b;
    }
    for (i32 k = 0; k < npop; k++) {
        xrelease(x, xopd(x, k));
    }
    if (info.flags & PRODUCES) {
        xpeak(x, home + 1);
    }
}

// For xlat_simd.cpp: the slot to read operand k from (0 the top), a
// pending constant materialized first.
static u16 xread(Xlat *x, i32 k)
{
    return xloc(x, xopd(x, k));
}

// Set the marks of c's offset map.
static void xmapmarks(Code *c)
{
    Err      err   = {};
    Reader   r     = {c->offmap, c->offmap+c->noffmap, c->offmap, &err};
    MapMark *marks = mapmarks(c);
    MapMark  m     = {};
    for (i32 k = 0; k<c->noffmap/MAPSTEP && !err.status;) {
        m.cell += (i32)readdelta(&r);
        m.at   += readdelta(&r);
        m.pos   = (i32)(r.beg - r.base);
        if (m.pos >= (k + 1)*MAPSTEP) {
            marks[k++] = m;
        }
    }
}

// Finish the Code: the frame covers every slot the IR touches (xpeak),
// the locals padded to zfrom + 4 (§6.7), and the results; the entry cost
// adds the zeroing (§6.6); the offset map follows the IR in perm, its
// marks first. Then the verifier, which must accept it (§6.13).
static iz vfneed(i32);                  // verify.cpp

static void xfinish(Xlat *x)
{
    Xstate *t = x->t;
    Code   *c = x->code;
    xrefstep(x);
    affirm(!t->open && !t->naliases && !t->ntalias);
    i32 frame = c->zfrom + (c->zcount>4 ? c->zcount : 4);
    frame = frame>t->peak ? frame : t->peak;
    frame = frame>c->rslots ? frame : c->rslots;
    c->ir         = t->ir;
    c->len        = xhere(x);
    c->cost       = t->entry + c->zcount/4u;
    c->frameslots = (u16)frame;

    #ifdef SWASHM_TEST
    // §6.12's bound, measured on the instructions, plus FUEL splits and
    // relaxed dot_add's excess
    i64 bytes = (i64)x->at + 1 - t->first;
    affirm((i64)c->len*8 <= 32*bytes + 64 + 16*(i64)t->nfuel + t->over +
                            16*(i64)t->nprobes);
    #endif

    if (t->nmap) {
        iz    marks = t->nmap/MAPSTEP*(iz)sizeof(MapMark);
        byte *p     = makebytes(x->perm, marks+t->nmap, alignof(MapMark));
        if (!p) {
            fail(x->err, SWASHM_OOM, "out of memory");
            return;
        }
        c->offmap  = (u8 *)(p + marks);
        c->noffmap = t->nmap;
        xcpy(c->offmap, t->map, t->nmap);
        xmapmarks(c);
    }
    if (!xexnfinish(x)) {
        return;
    }
    if (vfneed(c->len) > x->scratch->end-x->scratch->beg) {
        fail(x->err, SWASHM_OOM, "out of memory");  // verify's bitmaps
        return;
    }
    if (!verify(x->m, c, *x->scratch)) {
        failat(x->err, x->at, SWASHM_LIMIT,
               "internal error: IR verification failed");
    }
}

#ifdef SWASHM_TEST
}   // namespace swashm_internal
unsigned long long swashm_testframes(swashm_Module *m)
{
    using namespace swashm_internal;
    u64 h = 0x100;
    for (i32 i = 0; i < m->nfuncs-m->nfuncimports; i++) {
        Code *c   = m->codes + i;
        u32   k[] = {c->frameslots, c->cost, c->gc ? (u32)c->gc->nlocals : 0};
        for (i32 j = 0; j < countof(k); j++) {
            h = (h ^ k[j]) * 1111111111111111111u;
        }
    }
    return h;
}
namespace swashm_internal {
#endif
