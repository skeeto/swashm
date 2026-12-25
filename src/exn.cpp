// exn.cpp: the exception heap, the throw routine and the collector
// (M10, §11.7)
//
// The heap: EXN_BLOCK-byte blocks from the store region, one size class
// each, objects named by generation-checked handles (defs.cpp). unwind:
// THROW's, THROWREF's and a host function's exception, its handler
// searched for, paying on the way, then made room for, charged and
// committed in that order. collect: a non-moving mark and sweep from
// exact roots (every exec's frames through their reference maps, x->exn,
// the pins, traced globals and tables), its work paid as debt. Part of
// the TCB (§9.1): every word is checked with exnget before anything
// follows it. Owner: M10 exnheap; M11 heap for the GC hooks: frames of
// GC modules read through their exact maps, and in a store whose GC
// objects hold exnrefs a joint mark with the GC heap (§11.8:
// gcexntrace, exnmarkword, gcexnmark).
//
// Free cells. A block's cells are all live objects or free cells, told
// apart by Exn.nslots, EXN_FREECELL in a free one, whose tag field links
// its class's free list. Only the slot table points at live objects, so
// no handle reaches a free cell: exnget reads the slot's obj, which
// freeing clears. Slot links (ExnHeap.freeslot, ExnSlot.next) are an
// index + 1, so that 0, a new store's, is the empty list.
//
// Region space. Blocks come from the front of the region with OOM
// injection (§9.5), and a failure is only a full heap: unwind collects
// and retries before SWASHM_OOM. The slot table, mark array, block lists
// and traced lists double into new space, abandoning the old copies
// (store.cpp's abandon: ASan builds poison them), without injection, so
// that exnroot cannot fail once exnrootbytes has sized it (§8.1).
//
// This is free and unencumbered software released into the public domain.

enum : u32 { EXN_FREECELL = 0xffffffff };   // Exn.nslots of a free cell

// The innermost Catch of c holding cell, or 0: the last entry starting
// at or before cell, then up its parents (defs.cpp's ordering), counting
// in *passed those that end before cell.
static Catch *catchat(Code *c, i32 cell, i64 *passed)
{
    i32 lo = 0;
    i32 hi = c->ncatches;
    while (lo < hi) {                       // the first entry past cell
        i32 mid = lo + (hi - lo)/2;
        if (c->catches[mid].start <= cell) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    for (i32 i = lo - 1; i >= 0; i = c->catches[i].parent) {
        STEPS(1);
        if (cell < c->catches[i].end) {
            return c->catches + i;
        }
        ++*passed;
    }
    return 0;
}

// The reference map of c at cell, or 0.
static RefMap *refmapat(Code *c, i32 cell)
{
    i32 lo = 0;
    i32 hi = c->nrefmaps;
    while (lo < hi) {
        i32 mid = lo + (hi - lo)/2;
        if (c->refmaps[mid].cell < cell) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo<c->nrefmaps && c->refmaps[lo].cell==cell ? c->refmaps+lo : 0;
}


// Region space and growth

// len bytes from the front of s's region, 16-aligned and not zeroed, or
// 0 if they don't fit (or, with inject, OOM injection fails them).
static byte *exntake(swashm_Store *s, i64 len, b32 inject)
{
    Arena *a     = &s->region;
    iz     pad   = -(uptr)a->beg & 15;
    iz     avail = a->end - a->beg;
    if (pad>avail || len>(i64)(avail - pad) || (inject && failpoint())) {
        return 0;
    }
    byte *r = a->beg + pad;
    a->beg += pad + (iz)len;
    xset(r, 0, (iz)len);            // funcword trusts the front (store.cpp)
    return r;
}

// The capacity after the next doubling of cap, at least 16. Capacities
// stay at most 2^30, the slot table's (EXN_MAXSLOT + 1), so this never
// overflows.
static i32 exndouble(i32 cap)
{
    return cap ? 2*cap : 16;
}

// Room for element n of the array at *p, capacity *cap: doubled into new
// region space, the old copy abandoned, the new elements zeroed. Returns
// 0, changing nothing, when the region has no room.
template<typename T>
static b32 exnreserve(swashm_Store *s, T **p, i32 n, i32 *cap)
{
    if (n < *cap) {
        return 1;
    } else if (*cap > EXN_MAXSLOT) {
        return 0;
    }
    STEPMARK(steps);
    i32 want = exndouble(*cap);
    T  *q    = (T *)exntake(s, want*(i64)sizeof(T), 0);
    if (!q) {
        return 0;
    }
    xcpy(q, *p, n*(iz)sizeof(T));
    if (*cap) {
        abandon(*p, (u64)*cap*sizeof(T));   // ASan: stale reads report
    }
    xset(q+n, 0, (want - n)*(iz)sizeof(T));
    *p   = q;
    *cap = want;
    STEPMOVE(steps, grow);
    return 1;
}

// The size of an object of n payload slots.
static iz exnsize(i64 n)
{
    return EXN_HEADER + 8*(iz)n;
}

// Free cell links, through the tag field.
static Exn *exnnext(Exn *o)
{
    return (Exn *)(void *)o->tag;
}

static void exnpush(Exn **list, Exn *o)
{
    o->nslots = EXN_FREECELL;
    o->tag    = (swashm_Tag *)(void *)*list;
    *list     = o;
}

// Make sure that an object of class k can be made without touching the
// region: a slot, and a free cell of the class or an empty block, a new
// one if need be. An empty block stays so until exnalloc: a throw may
// stop here to pay for its object, and while it waits, another exec's of
// another class can use the block too. Were it k's from here on, two
// throws could take the last block from each other for ever (§11.7).
// Changes no program state, only the heap's spare capacity. Returns 0
// when the region has no room for either. A pair or triple of arrays
// that doesn't fit whole gives back the part that did, so a failed
// attempt takes only completed doublings (§11.7).
static b32 exnroom(swashm_Store *s, i32 k)
{
    ExnHeap *h = &s->exns;
    if (!h->freeslot && h->nslots==h->capslots) {
        if (h->capslots > EXN_MAXSLOT) {
            return 0;                       // index EXN_MAXSLOT reached
        }
        STEPMARK(steps);
        byte    *at    = s->region.beg;
        i32      want  = exndouble(h->capslots);
        ExnSlot *slots = (ExnSlot *)exntake(s, want*(i64)sizeof(ExnSlot), 0);
        u32     *marks = slots ? (u32 *)exntake(s, want*(i64)sizeof(u32), 0)
                               : 0;
        if (!marks) {
            s->region.beg = at;
            return 0;
        }
        xcpy(slots, h->slots, h->nslots*(iz)sizeof(ExnSlot));
        abandon(h->slots, (u64)h->capslots*sizeof(ExnSlot));
        abandon(h->mark, (u64)h->capslots*sizeof(u32));
        xset(slots+h->nslots, 0, (want - h->nslots)*(iz)sizeof(ExnSlot));
        xset(marks, 0, want*(iz)sizeof(u32));   // all clear between
        h->slots    = slots;                    //   collections
        h->mark     = marks;
        h->capslots = want;
        STEPMOVE(steps, grow);
    }
    if (h->free[k] || h->nempty) {
        return 1;
    }

    if (h->nblocks == h->capblocks) {
        STEPMARK(steps);
        byte *at     = s->region.beg;
        i32   want   = exndouble(h->capblocks);
        iz    n      = h->nblocks;
        u8  **blocks = (u8 **)exntake(s, want*(i64)sizeof(u8 *), 0);
        u8   *cls    = blocks ? (u8 *)exntake(s, want, 0) : 0;
        i32  *empty  = cls ? (i32 *)exntake(s, want*(i64)sizeof(i32), 0)
                           : 0;
        if (!empty) {
            s->region.beg = at;
            return 0;
        }
        xcpy(blocks, h->blocks, n*(iz)sizeof(u8 *));
        xcpy(cls, h->class_, n);
        abandon(h->blocks, (u64)h->capblocks*sizeof(u8 *));
        abandon(h->class_, (u64)h->capblocks);
        abandon(h->empty, (u64)h->capblocks*sizeof(i32));
        xset(cls+n, 0, want-n);
        h->blocks    = blocks;
        h->class_    = cls;
        h->empty     = empty;               // nempty is 0 here
        h->capblocks = want;
        STEPMOVE(steps, grow);
    }
    byte *p = exntake(s, EXN_BLOCK, 1);
    if (!p) {
        return 0;
    }
    i32 b = h->nblocks++;
    h->blocks[b] = (u8 *)p;                 // its class_ is 0 already
    h->empty[h->nempty++] = b;
    return 1;
}

// A free cell of class k, after exnroom for it: from the class's list, or
// from an empty block, which becomes the class's.
static Exn *exncell(ExnHeap *h, i32 k)
{
    if (!h->free[k]) {
        affirm(h->nempty > 0);
        i32 b    = h->empty[--h->nempty];
        iz  size = exnclasses[k];
        h->class_[b] = (u8)(k + 1);
        for (iz off = EXN_BLOCK - size; off >= 0; off -= size) {
            STEPS(1);
            exnpush(h->free+k, (Exn *)(h->blocks[b] + off));
        }
    }
    Exn *o = h->free[k];
    h->free[k] = exnnext(o);
    return o;
}

// Does a payload of tag type t hold a young GC object's word (M12,
// §11.8)? Then the next minor collection visits every payload.
static b32 exnisyoung(swashm_Store *s, CanonType *t, u64 *payload)
{
    if (!gccaged(&s->gc)) {
        return 0;                   // no GC object yet
    }
    for (i32 i = 0, k = 0; i < t->nparams; i++) {
        STEPS(1);
        u64 cv = t->cvs[i];
        if (cvgctraced(s, cv) && gcisyoung(&s->gc, payload[k])) {
            return 1;
        }
        k += (cv & 0xff)==VT_V128 ? 2 : 1;
    }
    return 0;
}

// Make an object of tag t from payload, after exnroom for its class: no
// failure is left. Returns its handle. A throw (unwind) and exnnew both
// make theirs here, so this is where a young payload word sets exnyoung.
static u64 exnalloc(swashm_Store *s, swashm_Tag *t, u64 *payload)
{
    ExnHeap *h = &s->exns;
    i32      n = t->type->pslots;
    i32      k = exnclass(exnsize(n));
    affirm(k >= 0);
    Exn *o = exncell(h, k);

    i32 i = h->freeslot - 1;
    if (i >= 0) {
        h->freeslot = h->slots[i].next;
    } else {
        affirm(h->nslots < h->capslots);
        i = h->nslots++;
    }
    h->slots[i].obj  = o;
    h->slots[i].next = 0;
    o->tag    = t;
    o->slot   = (u32)i;
    o->nslots = (u32)n;
    xcpy(exnpayload(o), payload, n*(iz)sizeof(u64));
    h->allocated += exnclasses[k];
    if (!s->gc.exnyoung && exnisyoung(s, t->type, payload)) {
        s->gc.exnyoung = 1;         // M12: the barrier (§11.8)
    }
    return exnhandle(h->slots[i].gen, i);
}

static u64 exnnew(swashm_Store *s, swashm_Tag *t, u64 *payload)
{
    i32 k = exnclass(exnsize(t->type->pslots));
    if (k<0 || !exnroom(s, k)) {
        return 0;
    }
    return exnalloc(s, t, payload);
}

static b32 exnpin(swashm_Store *s, u64 w)
{
    ExnHeap *h = &s->exns;
    if (!exnreserve(s, &h->pins, h->npins, &h->cappins)) {
        return 0;
    }
    h->pins[h->npins++] = w;
    return 1;
}

static b32 exnroot(swashm_Store *s, swashm_Global *g, swashm_Table *t)
{
    ExnHeap *h = &s->exns;
    if (g) {
        if (!exnreserve(s, &h->globals, h->nglobals, &h->capglobals)) {
            return 0;
        }
        h->globals[h->nglobals++] = g;
    } else {
        if (!exnreserve(s, &h->tables, h->ntables, &h->captables)) {
            return 0;
        }
        h->tables[h->ntables++] = t;
    }
    return 1;
}

// The region bytes that n more elements of size bytes need, by
// exnreserve's doublings from len and cap, each with exntake's padding.
static i64 exngrowbytes(i32 len, i32 cap, i32 n, iz size)
{
    i64 r = 0;
    for (i64 want = (i64)len + n, c = cap; want > c;) {
        c  = c ? 2*c : 16;
        r += c*size + 15;
    }
    return r;
}

static iz exnrootbytes(swashm_Store *s, i32 ng, i32 nt)
{
    ExnHeap *h = &s->exns;
    i64 r = exngrowbytes(h->nglobals, h->capglobals, ng,
                         (iz)sizeof(swashm_Global *)) +
            exngrowbytes(h->ntables,  h->captables,  nt,
                         (iz)sizeof(swashm_Table *));
    iz  max = (iz)((uz)-1 >> 1);
    return r<max ? (iz)r : max;     // saturated: no region holds it
}

// The store-independent share of exnrootbytes (§3.8): the traced lists'
// growth amortized at 4 entries per global or table, which with
// swashm_storebytes' slack covers each list's whole history.
static iz exnrootbound(i32 ng, i32 nt)
{
    return 4*(iz)sizeof(swashm_Global *)*ng +
           4*(iz)sizeof(swashm_Table *)*nt;
}

// Every copy a doubling array ever takes when it holds at most n
// elements of size bytes: capacities 16, 32, ... up to 2n sum to under
// 4n + 32 elements, plus exntake's padding for each of at most 32.
static u64 exngrowbound(u64 n, u64 size)
{
    return satadd(satmul(satadd(satmul(4, n), 32), size), 15*32);
}

// An upper bound of the region bytes s's heap takes over the store's
// life (§3.8, swashm_exnbytes), from live, the most exception bytes
// reachable at once at 32 + 16 per payload slot (with what swashm_newexn
// makes in one outermost call), slots, the largest payload, and roots,
// the most root words a collection scans. Pins add one root per 32
// live bytes. Every threshold is at most t, so resident object bytes
// stay within b: those live at the last collection plus those allocated
// since. A class gets a block only when all its own are full, so it holds
// at most b / unit + 1, and the heap takes a new one only when none is
// empty either. Every object takes at least 16 class bytes, and at least
// 32 in live's count. Slots retired at a spent generation are not
// counted. -1 for a bad argument.
static iz exnbound(i64 live, i32 slots, i64 roots)
{
    if (live<0 || roots<0 || slots<0 || slots>2*SWASHM_MAXPARAMS) {
        return -1;
    }
    u64 l = (u64)live;
    u64 t = satmul(EXN_ROOTWORDS, satadd((u64)roots, l/32));
    t = t>l ? t : l;
    t = t>(u64)EXN_MINTHRESH ? t : (u64)EXN_MINTHRESH;
    u64 b  = satadd(l, t);              // resident object bytes
    u64 nb = 0;                         // blocks
    for (i32 k = 0; k <= exnclass(exnsize(slots)); k++) {
        u64 unit = (u64)(EXN_BLOCK/exnclasses[k]*exnclasses[k]);
        nb = satadd(nb, b/unit + 1);
    }
    u64 n = satadd(l/32, t/16);         // resident objects, so slots
    u64 r = satmul(nb, EXN_BLOCK + 15);
    r = satadd(r, exngrowbound(n,    sizeof(ExnSlot)));
    r = satadd(r, exngrowbound(n,    sizeof(u32)));
    r = satadd(r, exngrowbound(nb,   sizeof(u8 *)));
    r = satadd(r, exngrowbound(nb,   1));
    r = satadd(r, exngrowbound(nb,   sizeof(i32)));
    r = satadd(r, exngrowbound(l/32, sizeof(u64)));     // pins
    return satsize(r);
}


// Collection

struct GcMark;                      // gc.cpp's

struct ExnMark {
    ExnHeap      *h;
    i32           gray;             // the gray stack's top slot, or -1
    i64           work;             // words examined
    i64           walked;           // work for the frames, tables and
                                    //   displaced exceptions gone through,
                                    //   apart from the root words, which
                                    //   alone set the threshold
    // M11, a joint mark with the GC heap (§11.8): GC-traced payload
    // slots go through gcexnmark into gc, gcexntrace's mark, and the
    // extra roots of exncollect are its GC roots too
    swashm_Store *s;
    b32           cross;
    GcMark       *gc;
    CanonType    *t;
    u64          *extra;
    b32           results;
};

// Mark the object w names, if any: every candidate goes through exnget.
// A marked slot's mark is the gray link below it, plus 2, so never 0.
static void exnmark(ExnMark *m, u64 w)
{
    Exn *o = exnget(m->h, w);
    if (o && !m->h->mark[o->slot]) {
        m->h->mark[o->slot] = (u32)(m->gray + 2);
        m->gray = (i32)o->slot;
    }
}

// Trace o's payload: its exnref slots marked, and in a joint mark its
// GC-traced slots through gcexnmark. Work counts every value, traced or
// not: a live exception is gone through in every collection.
static void exntrace(ExnMark *m, Exn *o)
{
    CanonType *t     = o->tag->type;
    u64       *slots = exnpayload(o);
    m->work += t->nparams;
    for (i32 i = 0, k = 0; i < t->nparams; i++) {
        STEPS(1);
        u64 cv = t->cvs[i];
        if (cvtraced(cv)) {
            exnmark(m, slots[k]);
        } else if (m->cross && cvgctraced(m->s, cv)) {
            gcexnmark(m->s, slots[k]);
        }
        k += (cv & 0xff)==VT_V128 ? 2 : 1;
    }
}

static void exndrain(ExnMark *m)
{
    while (m->gray >= 0) {
        STEPS(1);
        i32 i   = m->gray;
        m->gray = (i32)m->h->mark[i] - 2;
        exntrace(m, m->h->slots[i].obj);
    }
}

// The joint mark's callback (M11, §11.8: gcexntrace): mark the
// exception w names, if any, then trace every exception marked and not
// yet traced, so that gcexntrace's GC mark sees their payloads before
// it goes on. gcexnmark only marks, so this never recurses. Nothing
// outside a joint mark.
static void exnmarkword(swashm_Store *s, u64 w)
{
    ExnMark *m = s->exns.joint;
    if (m) {
        exnmark(m, w);
        exndrain(m);
    }
}

// Mark the traced words among n values in slots. Work counts the traced
// slots only (§11.7), as in exnmarkparams.
static void exnmarkvals(ExnMark *m, u64 *vals, i32 n, u64 *slots)
{
    for (i32 i = 0, k = 0; i < n; i++) {
        STEPS(1);
        u64 cv = vals[i];
        if (cvtraced(cv)) {
            exnmark(m, slots[k]);
            m->work++;
        }
        k += (cv & 0xff)==VT_V128 ? 2 : 1;
    }
}

static void exnmarktyped(ExnMark *m, CanonType *t, u64 *slots)
{
    exnmarkvals(m, t->cvs, t->nparams, slots);
}

// How many of the n slots at slot lie below clip, all if it is 0.
static i32 clipped(u64 *slot, i32 n, u64 *clip)
{
    return !clip || n<=clip-slot ? n : clip>slot ? (i32)(clip - slot) : 0;
}

// The function type of c in inst, or 0 (hand-built tests).
static CanonType *codetype(swashm_Instance *inst, Code *c)
{
    swashm_Module *mod = inst->module;
    if (!inst->types || c->typeidx>=(u32)mod->ntypes) {
        return 0;
    }
    return inst->types[c->typeidx];
}

// A GC module's frame (M11, §11.8): the slots of its exact maps whose
// pattern bits are set, below clip as in exnmarkframe. This collector
// never writes a slot and checks every candidate with exnget, so it
// reads the arguments of a host call in progress as M10 does. Work in
// Wasm terms, nlocals + mapwasm - k, k the traced results of the call
// that the frame waits for. A map is absent where no traced value is on
// the stack, and present, nodes or not, where one is: a Code whose
// traced values are all aliases of traced locals has maps and no nodes
// (§11.8).
static void exnmarkexact(ExnMark *m, swashm_Module *mod, Code *c, u64 *fp,
                         i32 cell, u64 *clip, i64 k)
{
    CodeGc *cg = c->gc;
    for (i32 i = 0; i < c->nreflocals; i++) {
        STEPS(1);
        RefSpan r = c->reflocals[i];
        i32     p = cg->spanpats[i];
        for (i32 j = 0; (j = patnext(mod, p, j, r.n)) < r.n; j++) {
            STEPS(1);
            exnmark(m, fp[r.slot+j]);
        }
    }
    RefMap *map = c->nrefmaps ? refmapat(c, cell) : 0;
    for (i32 n = map ? map->top : -1; n >= 0; n = c->refnodes[n].up) {
        STEPS(1);
        RefNode *r  = c->refnodes + n;
        i32      rn = clipped(fp + r->slot, r->n, clip);
        i32      p  = cg->nodepats[n];
        for (i32 j = 0; (j = patnext(mod, p, j, rn)) < rn; j++) {
            STEPS(1);
            exnmark(m, fp[r->slot+j]);
        }
    }
    i64 w = cg->nlocals + (map ? cg->mapwasm[map - c->refmaps] : 0);
    m->work += w>k ? w-k : 0;
}

// A frame of c at fp paused at cell: its traced locals, and the traced
// temps of the map there below clip, the frame of the call it waits for
// (0 for none). The map has the call's results above that, in slots
// which are the callee's until it returns: a dead exnref in one would
// keep its exception, and which are dead there depends on the callee's
// translation. A Code with refnodes has a map at every pause point; a
// missing one is a translator bug, which test builds trap on and
// release builds survive (§11.7: an early free, then INTERNAL). A GC
// module's frame is exnmarkexact's, whose Code may have maps without
// nodes, k its count of the call's results.
static void exnmarkframe(ExnMark *m, swashm_Module *mod, Code *c, u64 *fp,
                         i32 cell, u64 *clip, i64 k)
{
    if (c->gc) {
        exnmarkexact(m, mod, c, fp, cell, clip, k);
        return;
    }
    for (i32 i = 0; i < c->nreflocals; i++) {
        STEPS(1);
        RefSpan r = c->reflocals[i];
        for (i32 j = 0; j < r.n; j++) {
            STEPS(1);
            exnmark(m, fp[r.slot+j]);
        }
        m->work += r.n;
    }
    if (!c->nrefnodes) {
        return;
    }
    RefMap *map = refmapat(c, cell);
    #ifdef SWASHM_TEST
    if (!map) {
        __builtin_trap();
    }
    #endif
    for (i32 n = map ? map->top : -1; n >= 0; n = c->refnodes[n].up) {
        STEPS(1);
        RefNode *r  = c->refnodes + n;
        i32      rn = clipped(fp + r->slot, r->n, clip);
        for (i32 j = 0; j < rn; j++) {
            STEPS(1);
            exnmark(m, fp[r->slot+j]);
        }
        m->work += rn;
    }
}

// The arguments in slots of a call of type t that has no frame yet, or of
// a host function that the host called. Work counts the traced slots only
// (§11.7), so untraced ones never change collection fuel. Nobody pays for
// those (§9.5), and only the host makes such calls, one stopped before a
// first frame to an exec and up to swashm_Config.reentry in progress, so
// they take no loop either.
static void exnmarkparams(ExnMark *m, CanonType *t, u64 *slots)
{
    for (i32 j = 0; j < t->pexns; j++) {
        STEPS(1);
        exnmark(m, slots[cvslot(t->cvs[j])]);
    }
    m->work += t->pexns;
}

// Every frame of the activation of x whose registers are r, from the
// innermost, paused at r->ip, to the one returning to the stub's EXIT.
// Callers are paused at their return cells, each waiting for a callee
// whose frame starts at the call's base. An activation still at ENTER
// has no frame yet, only the target's arguments.
static void exnmarkregs(ExnMark *m, swashm_Exec *x, Regs *r)
{
    Cell            *ip   = r->ip;
    u64             *fp   = r->fp;
    swashm_Instance *inst = r->inst;
    Frame           *rec  = r->rec;
    u64             *clip = 0;
    i64              k    = 0;
    if (ip == x->stub) {
        if (r->target) {
            exnmarkparams(m, r->target->type, fp);
        }
        return;
    }
    for (;;) {
        STEPS(1);
        Code *c = inst ? codeat(inst->module, ip) : 0;
        if (c) {
            exnmarkframe(m, inst->module, c, fp, (i32)(ip - c->ir), clip, k);
        }
        m->walked += EXN_WORKFUEL;      // this frame, whatever it holds
        if (rec <= x->recs) {
            return;
        }
        rec--;
        if (rec->ret == x->stub+2) {
            return;
        }
        CanonType *t = c && inst ? codetype(inst, c) : 0;
        k    = t ? t->rtraced : 0;
        clip = fp;
        ip   = rec->ret;
        fp   = rec->fp;
        inst = rec->inst;
    }
}

struct ExnCollected {
    i64 work;
    i64 live;                       // objects kept
};

// A whole collection of s's heap (§11.7), with the traced words among
// t's parameters at extra as more roots (a THROW's payload, which no
// object holds yet), or with results among its results (a host
// function's), if t is nonzero, and the object keep names, if any (the
// exception a throw carries, a root already: marked uncounted, so that
// work, and fuel, are the same with or without it).
static ExnCollected exncollect(swashm_Store *s, CanonType *t, u64 *extra,
                               u64 keep, b32 results = 0)
{
    ExnCollected r = {};
    ExnHeap     *h = &s->exns;
    ExnMark      m = {};
    m.h       = h;
    m.gray    = -1;
    m.s       = s;
    m.cross   = s->gc.exnfields && gccaged(&s->gc);
    m.t       = t;
    m.extra   = extra;
    m.results = results;

    // Roots
    for (swashm_Exec *x = s->execs; x; x = x->next) {
        STEPS(1);
        exnmark(&m, x->exn);
        m.work++;
        for (i32 i = 0; x->exn && i<x->nkept; i++) {
            STEPS(1);
            exnmark(&m, x->acts[i].kept);
            m.walked++;
        }
        if (x->state == EXEC_IDLE) {
            continue;
        }
        exnmarkregs(&m, x, &x->r);
        for (i32 d = 0; d < x->depth-1; d++) {
            STEPS(1);
            exnmarkregs(&m, x, &x->acts[d].outer);
        }
    }
    if (t && results) {
        exnmarkvals(&m, t->cvs+t->nparams, t->nresults, extra);
    } else if (t) {
        exnmarktyped(&m, t, extra);
    }
    exnmark(&m, keep);
    for (i32 i = 0; i < h->npins; i++) {
        STEPS(1);
        exnmark(&m, h->pins[i]);
    }
    m.work += h->npins;
    for (i32 i = 0; i < h->nglobals; i++) {
        STEPS(1);
        exnmark(&m, h->globals[i]->val[0]);
    }
    m.work += h->nglobals;
    for (i32 i = 0; i < h->ntables; i++) {
        STEPS(1);
        swashm_Table *tab = h->tables[i];
        for (u64 e = 0; e < tab->size; e++) {
            STEPS(1);
            exnmark(&m, tab->elems[e]);
        }
        m.work += (i64)tab->size;
    }
    m.walked += h->ntables;
    i64 rootwords = m.work;
    m.work += m.walked;

    // Trace payloads, by each object's tag type; in a store with GC
    // objects holding exnrefs, jointly with a mark of the GC heap
    // (M11, §11.8), which leaves no exception to trace
    if (m.cross) {
        h->joint = &m;
        m.work  += gcexntrace(s);
        h->joint = 0;
    }
    exndrain(&m);

    // Sweep the slots: free the unmarked, retiring a slot whose
    // generation would wrap, and clear every mark
    i64 live = 0;
    for (i32 i = 0; i < h->nslots; i++) {
        STEPS(1);
        ExnSlot *sl = h->slots + i;
        Exn     *o  = sl->obj;
        if (o && !h->mark[i]) {
            o->nslots = EXN_FREECELL;
            sl->obj   = 0;
            if (sl->gen != 0xffffffff) {
                sl->gen++;
                sl->next    = h->freeslot;
                h->freeslot = i + 1;
            }
        } else if (o) {
            live += exnclasses[exnclass(exnsize(o->nslots))];
            r.live++;
        }
        h->mark[i] = 0;
    }
    m.work += h->nslots;

    // Sweep the blocks: rebuild the free lists, and empty blocks with no
    // live object
    for (i32 k = 0; k < EXN_NCLASS; k++) {
        h->free[k] = 0;
    }
    h->nempty = 0;
    for (i32 b = 0; b < h->nblocks; b++) {
        STEPS(1);
        if (!h->class_[b]) {
            h->empty[h->nempty++] = b;
            continue;
        }
        i32  k     = h->class_[b] - 1;
        iz   size  = exnclasses[k];
        Exn *list  = 0;
        Exn *tail  = 0;
        b32  inuse = 0;
        for (iz off = EXN_BLOCK - size; off >= 0; off -= size) {
            STEPS(1);
            Exn *o = (Exn *)(h->blocks[b] + off);
            if (o->nslots == EXN_FREECELL) {
                tail = tail ? tail : o;
                exnpush(&list, o);
            } else {
                inuse = 1;
            }
        }
        m.work += EXN_BLOCK / size;
        if (!inuse) {
            h->class_[b] = 0;
            h->empty[h->nempty++] = b;
        } else if (list) {
            tail->tag  = (swashm_Tag *)(void *)h->free[k];
            h->free[k] = list;
        }
    }

    i64 floor = EXN_ROOTWORDS * rootwords;
    h->allocated = 0;
    h->live      = live;
    h->threshold = (i64)EXN_MINTHRESH>live ? (i64)EXN_MINTHRESH : live;
    h->threshold = h->threshold>floor ? h->threshold : floor;
    h->ncollect++;
    r.work = m.work;
    return r;
}

static i64 collect(swashm_Store *s)
{
    return exncollect(s, 0, 0, 0).work;
}

// The steps that throws may take because a collection has emptied the
// blocks: one of each class to fill with free cells again. It is work of
// the collection's to go through those cells, so one that is charged for
// has paid for this too. An outermost call's (exnsettle) and a test's
// haven't (§9.5's refill).
[[maybe_unused]] static constexpr i64 exnrefill()
{
    i64 n = 0;
    for (i32 k = 0; k < EXN_NCLASS; k++) {
        n += EXN_BLOCK / exnclasses[k];
    }
    return n;
}

// At an outermost call's entry, with nothing running in s: collect when
// allocated has passed the threshold, which only swashm_newexn's
// objects can do, since every throw collects before passing it. The
// call's arguments, typed by t, are roots. Charges no fuel: the host
// made the garbage. Never at a resume, so that sliced and unsliced runs
// collect at the same points and pay the same fuel.
static void exnsettle(swashm_Store *s, CanonType *t, u64 *args)
{
    ExnHeap *h         = &s->exns;
    i64      threshold = h->threshold ? h->threshold : (i64)EXN_MINTHRESH;
    if (h->allocated > threshold) {
        exncollect(s, t, args, 0);
        STEPADD(refill, exnrefill());
    }
}

// Where a host function called from Wasm returns, with status: collect
// when allocated has passed the threshold, which only swashm_newexn's
// objects can do, so that a call looping over a host function that
// makes exceptions keeps the heap within peak live exceptions plus the
// threshold (§3.8). The results, with OK, are roots, and the caller's
// frame, paused at the call, holds the rest. The Wasm that calls it so
// often pays, on whatever exec made the exceptions: a collection may go
// through the whole GC heap too, which the threshold doesn't know of. The
// host function is over, and may not run again for this. So what the fuel
// can't pay is owed, as for a nested call (runpay). Not where a host
// function runs as an activation's target (the stub's ENTER): no Wasm runs
// there, and the host's words live until it does (swashm.h).
static void exnhostret(swashm_Exec *x, CanonType *t, u64 *args, i32 status)
{
    swashm_Store *s         = x->store;
    ExnHeap      *h         = &s->exns;
    i64           threshold = h->threshold ? h->threshold : (i64)EXN_MINTHRESH;
    if (x->r.ip!=x->stub && h->allocated>threshold) {
        CanonType *results = status==SWASHM_OK ? t : 0;
        i64        due     = exncollect(s, results, args, 0, 1).work /
                             EXN_WORKFUEL;
        STEPADD(debt, due);
        x->owed += due;
        addhad(x, due);
        payowed(x);
    }
}

#ifdef SWASHM_TEST
}   // namespace swashm_internal
swashm_TestExn swashm_testcollect(swashm_Store *s)
{
    using namespace swashm_internal;
    swashm_TestExn r = {};
    if (!isstore(s)) {
        return r;
    }
    STEPMARK(steps);
    ExnCollected c = exncollect(s, 0, 0, 0);
    STEPMOVE(steps, host);
    STEPADD(refill, exnrefill());
    r.live        = c.live;
    r.livebytes   = s->exns.live;
    r.work        = c.work;
    r.collections = s->exns.ncollect;
    r.blocks      = s->exns.nblocks;
    return r;
}
namespace swashm_internal {
#endif


// Throwing

// Search, read-only (§11.7 step 1): from the frame at x->r, or with tail
// from its caller, outward to the activation's bottom frame, the one
// returning to the stub's EXIT, for the first clause catching tag. A
// frame's cell is its ip's, a caller's the cell before its return cell,
// inside its call.
static ExnLanding exnsearchstart(swashm_Exec *x, b32 tail)
{
    ExnLanding r = {};
    r.ip   = x->r.ip;
    r.fp   = x->r.fp;
    r.inst = x->r.inst;
    r.rec  = x->r.rec;
    r.skip = tail;
    r.done = r.ip == x->stub;       // a host function called by ENTER
    return r;
}

// Search frames until the search is done or unwind has to look between
// two: the fuel no longer covers it, or an interrupt is pending. At least
// one, adding a unit to r->work for whatever it looks at: a frame left
// behind, each clause tested, and each try_table that has none or that
// catchat stepped over. Were one kind free, a throw could look at as
// many as there are frames times try_tables for nothing.
static void exnsearch(swashm_Exec *x, swashm_Tag *tag, ExnLanding *r)
{
    ExnLanding l = *r;              // in registers
    do {
        STEPS(1);
        Code *c = l.inst ? codeat(l.inst->module, l.ip) : 0;
        if (c && c->ncatches && !l.skip) {
            i32 cell = (i32)(l.ip - c->ir) - l.back;
            i64 passed = 0;
            for (Catch *k = catchat(c, cell, &passed); k;
                 k = k->parent<0 ? 0 : c->catches+k->parent) {
                STEPS(1);
                l.work += !k->nclauses;
                for (i32 i = 0; i < k->nclauses; i++) {
                    STEPS(1);
                    Clause *cl = c->clauses + k->clause + i;
                    l.work++;
                    if (cl->kind==CL_CATCHALL || cl->kind==CL_CATCHALLREF ||
                        l.inst->tags[cl->tag]==tag) {
                        l.work  += passed;
                        l.code   = c;
                        l.clause = cl;
                        l.done   = 1;
                        *r = l;
                        return;
                    }
                }
            }
            l.work += passed;
        }
        l.work++;                   // this frame is passed
        l.skip = 0;
        l.back = 1;
        if (l.rec<=x->recs || (--l.rec)->ret==x->stub+2) {
            l.done = 1;
            break;
        }
        l.ip   = l.rec->ret;
        l.fp   = l.rec->fp;
        l.inst = l.rec->inst;
    } while (l.work<=x->fuel &&
             !__atomic_load_n(&x->interrupt, __ATOMIC_RELAXED));
    *r = l;
}

// Is ip a host call made by a tail call (§11.1), whose frame Wasm has
// already replaced?
static b32 exntailcall(Cell *ip)
{
    void *const *labels = 0;
    run(0, &labels);
    return ip->h==labels[IR_TCALLX] || ip->h==labels[IR_TCALLI] ||
           ip->h==labels[IR_TCALLI64] || ip->h==labels[IR_TCALLR];
}

// Make room for an object of class k (§11.7 step 2): collect first when
// the bytes allocated since the last collection would pass the
// threshold, or when the region has no room left, the collection's fuel
// becoming x->debt. The THROW payload at payload, typed by t, is a root.
// With k negative, no object is made, and only a threshold already
// passed collects: swashm_newexn's objects count toward it but never
// collect, so every throw checks it, or a loop of host-made exceptions
// thrown and dropped would fill the region (keep: the thrown object).
static b32 exnmakeroom(swashm_Exec *x, i32 k, CanonType *t, u64 *payload,
                       u64 keep)
{
    swashm_Store *s         = x->store;
    ExnHeap      *h         = &s->exns;
    i64           threshold = h->threshold ? h->threshold : (i64)EXN_MINTHRESH;
    i64           size      = k<0 ? 0 : exnclasses[k];
    b32           collected = 0;
    if (h->allocated + size > threshold) {
        x->debt += exncollect(s, t, payload, keep).work / EXN_WORKFUEL;
        collected = 1;
    }
    if (k<0 || exnroom(s, k)) {
        return 1;
    }
    if (!collected) {
        x->debt += exncollect(s, t, payload, keep).work / EXN_WORKFUEL;
    }
    return exnroom(s, k);
}

// Pay what the fuel can of the search so far.
static void exnpay(swashm_Exec *x, ExnLanding *l)
{
    i64 n = l->work<x->fuel ? l->work : x->fuel;
    x->fuel -= n;
    l->work -= n;
}

// The fuel can't pay the search so far and due, the landing's charge,
// which is paid whole or not at all. What there is goes to the search,
// and need is what is still unpaid of both. OK if the debug hook then
// brings the fuel to that, else the stop's status.
static i32 exnshort(swashm_Exec *x, ExnLanding *l, i64 due)
{
    exnpay(x, l);
    x->need = l->work + due;
    return x->dbghook ? dbgfuel(x, x->need) : SWASHM_OUTOFFUEL;
}

// Stop the throw at x->r with status, its search paid as far as the fuel
// went. A resume goes on from l; when none can, the call ends, and the
// rest of the search is runpay's, with the debt.
static i32 exnstop(swashm_Exec *x, ExnLanding *l, i32 how, i32 status)
{
    STEPADD(debt, l->work);
    if (x->depth==1 && !x->dbgabort) {
        x->landing = *l;
        x->landip  = x->r.ip;
        x->landfp  = x->r.fp;
        x->landrec = x->r.rec;
        x->rethrow = how == UW_HOST;
    } else {
        x->debt  += l->work;
        x->landip = 0;
    }
    return status;
}

// Out of line and cold: inlined into run(), it took registers from every
// handler (§9.4's dispatch gate).
//
// Fuel. The search has no bound but the stack's frames times a
// function's try_tables, so it is paid as it goes: before each frame the
// fuel must cover the frames so far. A stop pays for those as far as the
// fuel goes, even one that ends the call: a host function may swallow a
// nested call's, and Wasm make that call again. The landing, the object
// and the debt are then charged at once, before anything changes. If the
// fuel can't cover them all, what there is goes to the debt first
// (runpay). So where a throw stops, and what it has paid there, depends
// on the fuel it got alone, never on the pieces the fuel came in, but
// for what a debug hook adds short of need, which the next resume
// spends.
//
// Interrupts. unwind's charge is a refill: it takes from x->fuel and
// leaves run()'s register empty. A landing that only throws again, or
// calls a host function that throws, never reaches a charge, so a loop
// of them would never see an interrupt there. So THROW and THROWREF
// look first, as refuel does, and before each frame, and stop with only
// fuel spent, resumable like any stop at a charging instruction, and so
// does a host function's throw in the bottom activation. Nothing resumes
// a nested one, and its host function has already run. So there a pending
// interrupt waits for the landing's next charge, and ends the nested call
// only once host throws have charged a whole slice since it was found,
// this one's search so far included.
//
// Resuming. Only a stop in the bottom activation can resume, and the
// resume goes on with the throw on frames frozen since: run() reruns a
// THROW or THROWREF, and for a host function's throw x->rethrow has
// runpay (api.cpp) come here first, with the exception still in x->exn,
// since a rerun of the call would run the host function again. The stop
// keeps the search (x->landing, its throw's registers as the
// key), done or not, and what is left of the debt; every other outcome
// drops the one, and leaves the other to runpay, and execreset drops both
// when a suspended call is abandoned. So the resumes of one throw search
// each frame once, however small the fuel steps, and the collections an
// abandoned throw caused are charged to no later call.
[[gnu::noinline]]
static i32 unwind(swashm_Exec *x, i32 how)
{
    swashm_Store *s       = x->store;
    ExnHeap      *h       = &s->exns;
    Cell         *ip      = x->r.ip;
    swashm_Tag   *tag     = 0;
    u64          *payload = 0;
    u64           word    = 0;
    Exn          *o       = 0;
    b32           tail    = 0;
    b32           stops   = x->depth==1 || how!=UW_HOST;
    b32           intr    = __atomic_load_n(&x->interrupt, __ATOMIC_RELAXED);
    if (intr && (stops || x->intwait>=x->slice)) {
        __atomic_store_n(&x->interrupt, 0, __ATOMIC_RELAXED);
        x->intwait = 0;
        x->rethrow = x->depth==1 && how==UW_HOST;
        x->landip  = x->depth==1 ? x->landip : 0;
        return SWASHM_INTERRUPTED;
    } else if (!intr) {
        x->intwait = 0;
    }

    switch (how) {
    case UW_THROW:
        tag     = x->r.inst->tags[ip[1].ri.i];
        payload = x->r.fp + ip[1].ri.d;
        break;
    case UW_THROWREF:
        word = x->r.fp[ip[1].r.a];
        if (!word) {
            x->landip = 0;
            x->trap   = SWASHM_TRAP_NULLEXN;
            return SWASHM_TRAP;
        }
        break;
    case UW_HOST:
        word = x->exn;
        tail = ip!=x->stub && exntailcall(ip);
        break;
    default:
        x->trap = SWASHM_TRAP_INTERNAL;
        return SWASHM_TRAP;
    }
    if (how != UW_THROW) {
        o = exnget(h, word);
        if (!o) {
            x->landip = 0;
            x->trap   = SWASHM_TRAP_INTERNAL;
            return SWASHM_TRAP;
        }
        tag     = o->tag;
        payload = exnpayload(o);
    }

    // Search, or go on where a stop left off
    b32        kept = x->landip==ip && x->landfp==x->r.fp &&
                      x->landrec==x->r.rec;
    ExnLanding l    = kept ? x->landing : exnsearchstart(x, tail);
    STEPADD(debt, -l.work);
    b32        told = kept && l.done;   // the debug hook knows this throw
    while (!l.done) {
        i32 status = l.work>x->fuel ? exnshort(x, &l, 0) : SWASHM_OK;
        intr = __atomic_load_n(&x->interrupt, __ATOMIC_RELAXED);
        if (status==SWASHM_OK && intr && (stops || x->intwait>=x->slice)) {
            __atomic_store_n(&x->interrupt, 0, __ATOMIC_RELAXED);
            x->intwait = 0;
            status     = SWASHM_INTERRUPTED;
            exnpay(x, &l);
        }
        if (status != SWASHM_OK) {
            return exnstop(x, &l, how, status);
        }
        i64 work = l.work;
        exnsearch(x, tag, &l);
        if (intr) {
            x->intwait += l.work - work;    // a nested host throw's
        }
    }
    if (!told && x->dbghook) {
        exnpay(x, &l);                  // so that the hook sees it paid
        if (dbgthrow(x, tag, payload, l.clause!=0)) {   // M14: aborted
            return exnstop(x, &l, how, SWASHM_INTERRUPTED);
        }
    }
    x->landip = 0;

    // Make room, charge
    Clause *cl   = l.clause;
    b32     made = !o && (!cl || cl->kind==CL_CATCHREF ||
                          cl->kind==CL_CATCHALLREF);
    iz      size = made ? exnsize(tag->type->pslots) : 0;
    i32     k    = made ? exnclass(size) : -1;
    gcleave(x);                     // a joint mark reads the GC heap
    STEPADD(debt, -x->debt);
    b32     room = exnmakeroom(x, k, tag->type, payload, word);
    STEPADD(debt, x->debt);         // so what it added
    gcenter(x);
    if (!room) {
        STEPADD(debt, l.work);
        x->debt += l.work;              // all that runpay has to look for
        return SWASHM_OOM;
    }
    i32 n    = tag->type->pslots;
    i32 vals = !cl                    ? 0 :         // as a branch's (§6.6)
               cl->kind==CL_CATCH     ? n :
               cl->kind==CL_CATCHREF  ? n + 1 : 0;
    i64 due  = (cl ? cl->br.br.cost : 0) + vals/4 + size/EXN_BYTEFUEL +
               x->debt;
    if (l.work+due > x->fuel) {
        i32 status = exnshort(x, &l, due);
        if (status != SWASHM_OK) {
            return exnstop(x, &l, how, status);
        }
    }

    // Commit
    x->fuel -= l.work + due;
    STEPADD(debt, -x->debt);
    x->debt  = 0;
    if (intr) {
        x->intwait += due;          // a nested host throw's, as above
    }
    if (made) {
        word = exnalloc(s, tag, payload);
    }
    if (!cl) {
        x->nkept     = x->exn ? x->nkept : 0;   // Wasm's own: x ran since
        x->exn       = word;
        x->exnthrown = 0;           // now the call's Result.exn
        return SWASHM_EXCEPTION;
    }
    u64 *to = l.fp + cl->br.br.x;
    switch (cl->kind) {
    case CL_CATCH:
        xmov(to, payload, n*(iz)sizeof(u64));
        break;
    case CL_CATCHREF:
        xmov(to, payload, n*(iz)sizeof(u64));
        to[n] = word;
        break;
    case CL_CATCHALLREF:
        to[0] = word;
        break;
    }
    x->r.ip   = l.code->ir + cl->br.br.disp;
    x->r.fp   = l.fp;
    x->r.rec  = l.rec;
    x->r.inst = l.inst;
    x->exn    = 0;
    return SWASHM_OK;
}
