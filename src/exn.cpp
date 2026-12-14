// exn.cpp: the exception heap, the throw routine and the collector
// (M10, §11.7)
//
// The heap: EXN_BLOCK-byte blocks from the store region, one size class
// each, objects named by generation-checked handles (defs.cpp). unwind:
// THROW's, THROWREF's and a host function's exception, searched, made
// room for, charged and committed in that order. collect: a non-moving
// mark and sweep from exact roots (every exec's frames through their
// reference maps, x->exn, the pins, traced globals and tables), its work
// paid as debt. Part of the TCB (§9.1): every word is checked with
// exnget before anything follows it. Owner: M10 exnheap.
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
// at or before cell, then up its parents (defs.cpp's ordering).
static Catch *catchat(Code *c, i32 cell)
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
        if (cell < c->catches[i].end) {
            return c->catches + i;
        }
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
static byte *exnbytes(swashm_Store *s, i64 len, b32 inject)
{
    Arena *a     = &s->region;
    iz     pad   = -(uptr)a->beg & 15;
    iz     avail = a->end - a->beg;
    if (pad>avail || len>(i64)(avail - pad) || (inject && failpoint())) {
        return 0;
    }
    byte *r = a->beg + pad;
    a->beg += pad + (iz)len;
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
    i32 want = exndouble(*cap);
    T  *q    = (T *)exnbytes(s, want*(i64)sizeof(T), 0);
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
// region: a free cell of the class, from an empty or new block if
// needed, and a slot. Changes no program state, only the heap's spare
// capacity. Returns 0 when the region has no room for either.
static b32 exnroom(swashm_Store *s, i32 k)
{
    ExnHeap *h = &s->exns;
    if (!h->freeslot && h->nslots==h->capslots) {
        if (h->capslots > EXN_MAXSLOT) {
            return 0;                       // index EXN_MAXSLOT reached
        }
        i32      want  = exndouble(h->capslots);
        ExnSlot *slots = (ExnSlot *)exnbytes(s, want*(i64)sizeof(ExnSlot), 0);
        u32     *mark  = slots ? (u32 *)exnbytes(s, want*(i64)sizeof(u32), 0)
                               : 0;
        if (!mark) {
            return 0;
        }
        xcpy(slots, h->slots, h->nslots*(iz)sizeof(ExnSlot));
        abandon(h->slots, (u64)h->capslots*sizeof(ExnSlot));
        abandon(h->mark, (u64)h->capslots*sizeof(u32));
        xset(slots+h->nslots, 0, (want - h->nslots)*(iz)sizeof(ExnSlot));
        xset(mark, 0, want*(iz)sizeof(u32));    // all clear between
        h->slots    = slots;                    //   collections
        h->mark     = mark;
        h->capslots = want;
    }
    if (h->free[k]) {
        return 1;
    }

    i32 b = 0;
    if (h->nempty) {
        b = h->empty[--h->nempty];
    } else {
        if (h->nblocks == h->capblocks) {
            i32  want   = exndouble(h->capblocks);
            iz   n      = h->nblocks;
            u8 **blocks = (u8 **)exnbytes(s, want*(i64)sizeof(u8 *), 0);
            u8  *cls    = blocks ? (u8 *)exnbytes(s, want, 0) : 0;
            i32 *empty  = cls ? (i32 *)exnbytes(s, want*(i64)sizeof(i32), 0)
                              : 0;
            if (!empty) {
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
            h->empty     = empty;           // nempty is 0 here
            h->capblocks = want;
        }
        byte *p = exnbytes(s, EXN_BLOCK, 1);
        if (!p) {
            return 0;
        }
        b = h->nblocks++;
        h->blocks[b] = (u8 *)p;
    }

    iz size = exnclasses[k];
    h->class_[b] = (u8)(k + 1);
    for (iz off = EXN_BLOCK - size; off >= 0; off -= size) {
        exnpush(h->free+k, (Exn *)(h->blocks[b] + off));
    }
    return 1;
}

// Make an object of tag t from payload, after exnroom for its class: no
// failure is left. Returns its handle.
static u64 exnalloc(swashm_Store *s, swashm_Tag *t, u64 *payload)
{
    ExnHeap *h = &s->exns;
    i32      n = t->type->pslots;
    i32      k = exnclass(exnsize(n));
    Exn     *o = h->free[k];
    affirm(k>=0 && o);
    h->free[k] = exnnext(o);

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
// exnreserve's doublings from len and cap, each with exnbytes' padding.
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


// Collection

struct ExnMark {
    ExnHeap *h;
    i32      gray;                  // the gray stack's top slot, or -1
    i64      work;                  // words examined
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

// Mark the traced words among t's parameters in slots. Work counts the
// traced slots only (§11.7), so untraced arguments, such as those of an
// activation still at ENTER, never change collection fuel.
static void exnmarktyped(ExnMark *m, CanonType *t, u64 *slots)
{
    for (i32 i = 0, k = 0; i < t->nparams; i++) {
        u64 cv = t->vals[i];
        if (cvtraced(cv)) {
            exnmark(m, slots[k]);
            m->work++;
        }
        k += (cv & 0xff)==VT_V128 ? 2 : 1;
    }
}

// A frame of c at fp paused at cell: its traced locals, and the traced
// temps of the map there. A Code with refnodes has a map at every pause
// point; a missing one is a translator bug, which test builds trap on
// and release builds survive (§11.7: an early free, then INTERNAL).
static void exnmarkframe(ExnMark *m, Code *c, u64 *fp, i32 cell)
{
    for (i32 i = 0; i < c->nreflocals; i++) {
        RefSpan r = c->reflocals[i];
        for (i32 k = 0; k < r.n; k++) {
            exnmark(m, fp[r.slot+k]);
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
        RefNode *r = c->refnodes + n;
        for (i32 k = 0; k < r->n; k++) {
            exnmark(m, fp[r->slot+k]);
        }
        m->work += r->n;
    }
}

// Every frame of the activation of x whose registers are r, from the
// innermost, paused at r->ip, to the one returning to the stub's EXIT.
// Callers are paused at their return cells. An activation still at
// ENTER has no frame yet, only the target's arguments.
static void exnmarkregs(ExnMark *m, swashm_Exec *x, Regs *r)
{
    Cell            *ip   = r->ip;
    u64             *fp   = r->fp;
    swashm_Instance *inst = r->inst;
    Frame           *rec  = r->rec;
    if (ip == x->stub) {
        if (r->target) {
            exnmarktyped(m, r->target->type, fp);
        }
        return;
    }
    for (;;) {
        Code *c = inst ? codeat(inst->module, ip) : 0;
        if (c) {
            exnmarkframe(m, c, fp, (i32)(ip - c->ir));
        }
        if (rec <= x->recs) {
            return;
        }
        rec--;
        if (rec->ret == x->stub+2) {
            return;
        }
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
// object holds yet), if t is nonzero, and the object keep names, if any
// (the exception a throw carries, a root already: marked uncounted, so
// that work, and fuel, are the same with or without it).
static ExnCollected exncollect(swashm_Store *s, CanonType *t, u64 *extra,
                               u64 keep)
{
    ExnCollected r = {};
    ExnHeap     *h = &s->exns;
    ExnMark      m = {h, -1, 0};

    // Roots
    for (swashm_Exec *x = s->execs; x; x = x->next) {
        exnmark(&m, x->exn);
        m.work++;
        if (x->state == EXEC_IDLE) {
            continue;
        }
        exnmarkregs(&m, x, &x->r);
        for (i32 d = 0; d < x->depth-1; d++) {
            exnmarkregs(&m, x, &x->acts[d].outer);
        }
    }
    if (t) {
        exnmarktyped(&m, t, extra);
    }
    exnmark(&m, keep);
    for (i32 i = 0; i < h->npins; i++) {
        exnmark(&m, h->pins[i]);
    }
    m.work += h->npins;
    for (i32 i = 0; i < h->nglobals; i++) {
        exnmark(&m, h->globals[i]->val[0]);
    }
    m.work += h->nglobals;
    for (i32 i = 0; i < h->ntables; i++) {
        swashm_Table *tab = h->tables[i];
        for (u64 e = 0; e < tab->size; e++) {
            exnmark(&m, tab->elems[e]);
        }
        m.work += (i64)tab->size;
    }
    i64 rootwords = m.work;

    // Trace payloads, by each object's tag type
    while (m.gray >= 0) {
        i32 i  = m.gray;
        m.gray = (i32)h->mark[i] - 2;
        Exn *o = h->slots[i].obj;
        exnmarktyped(&m, o->tag->type, exnpayload(o));
    }

    // Sweep the slots: free the unmarked, retiring a slot whose
    // generation would wrap, and clear every mark
    i64 live = 0;
    for (i32 i = 0; i < h->nslots; i++) {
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

#ifdef SWASHM_TEST
swashm_TestExn swashm_testcollect(swashm_Store *s)
{
    swashm_TestExn r = {};
    if (!isstore(s)) {
        return r;
    }
    ExnCollected c = exncollect(s, 0, 0, 0);
    r.live        = c.live;
    r.livebytes   = s->exns.live;
    r.work        = c.work;
    r.collections = s->exns.ncollect;
    r.blocks      = s->exns.nblocks;
    return r;
}
#endif


// Throwing

// Search, read-only (§11.7 step 1): from the frame at x->r, or with tail
// from its caller, outward to the activation's bottom frame, the one
// returning to the stub's EXIT, for the first clause catching tag. A
// frame's cell is its ip's, a caller's the cell before its return cell,
// inside its call. Every frame left behind costs a unit, and every
// clause tested.
static ExnLanding exnsearch(swashm_Exec *x, swashm_Tag *tag, b32 tail)
{
    ExnLanding       r    = {};
    Cell            *ip   = x->r.ip;
    u64             *fp   = x->r.fp;
    swashm_Instance *inst = x->r.inst;
    Frame           *rec  = x->r.rec;
    i32              back = 0;
    if (ip == x->stub) {
        return r;                   // a host function called by ENTER
    }
    for (b32 skip = tail;; skip = 0, back = 1) {
        Code *c = inst ? codeat(inst->module, ip) : 0;
        if (c && !skip) {
            i32 cell = (i32)(ip - c->ir) - back;
            for (Catch *k = catchat(c, cell); k;
                 k = k->parent<0 ? 0 : c->catches+k->parent) {
                for (i32 i = 0; i < k->nclauses; i++) {
                    Clause *cl = c->clauses + k->clause + i;
                    r.work++;
                    if (cl->kind==CL_CATCHALL || cl->kind==CL_CATCHALLREF ||
                        inst->tags[cl->tag]==tag) {
                        r.rec    = rec;
                        r.fp     = fp;
                        r.inst   = inst;
                        r.code   = c;
                        r.clause = cl;
                        return r;
                    }
                }
            }
        }
        r.work++;                   // this frame is passed
        if (rec <= x->recs) {
            return r;
        }
        rec--;
        if (rec->ret == x->stub+2) {
            return r;
        }
        ip   = rec->ret;
        fp   = rec->fp;
        inst = rec->inst;
    }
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

// Out of line and cold: inlined into run(), it took registers from every
// handler (§9.4's dispatch gate).
//
// Interrupts. unwind's charge is a refill: it takes from x->fuel and
// leaves run()'s register empty. A landing that only throws again, or
// calls a host function that throws, never reaches a charge, so a loop
// of them would never see an interrupt there. So THROW and THROWREF
// look first, as refuel does, and stop with nothing changed, resumable
// like any stop at a charging instruction. A host call can't be rerun,
// so there a pending interrupt waits for the landing's next charge, and
// only once host throws have charged a whole slice since it was found
// does the call end, not resumable, as for an unpayable rethrow there.
//
// Resuming. Only a stop at THROW or THROWREF in the bottom activation
// can resume, and the resume reruns the throw on frames frozen since.
// That stop keeps the search (x->landing, its throw's registers as the
// key) and the debt; every other outcome drops both, as execreset does
// when a suspended call is abandoned. So a failed attempt costs O(1)
// after the first, however small the fuel steps, and the collections an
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
    b32           bottom  = x->depth==1 && how!=UW_HOST;
    b32           intr    = __atomic_load_n(&x->interrupt, __ATOMIC_RELAXED);
    if (intr && (how!=UW_HOST || x->intwait>=x->slice)) {
        __atomic_store_n(&x->interrupt, 0, __ATOMIC_RELAXED);
        x->intwait = 0;
        if (!bottom) {
            x->noresume = 1;        // a rerun would call the host again
            x->debt     = 0;
            x->landip   = 0;
        }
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
            x->debt   = 0;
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
            x->debt   = 0;
            x->landip = 0;
            x->trap   = SWASHM_TRAP_INTERNAL;
            return SWASHM_TRAP;
        }
        tag     = o->tag;
        payload = exnpayload(o);
    }

    // Search (or the kept search), make room, charge
    ExnLanding l = {};
    if (x->landip==ip && x->landfp==x->r.fp && x->landrec==x->r.rec) {
        l = x->landing;
    } else {
        l = exnsearch(x, tag, tail);
    }
    x->landip = 0;
    Clause *cl   = l.clause;
    b32     made = !o && (!cl || cl->kind==CL_CATCHREF ||
                          cl->kind==CL_CATCHALLREF);
    iz      size = made ? exnsize(tag->type->pslots) : 0;
    i32     k    = made ? exnclass(size) : -1;
    if (!exnmakeroom(x, k, tag->type, payload, word)) {
        x->debt = 0;
        return SWASHM_OOM;
    }
    i64 cost = l.work + (cl ? cl->br.br.cost : 0) + size/EXN_BYTEFUEL +
               x->debt;
    if (cost > x->fuel) {
        x->need = cost;
        if (bottom) {
            x->landing = l;
            x->landip  = ip;
            x->landfp  = x->r.fp;
            x->landrec = x->r.rec;
        } else {
            x->debt = 0;            // the call ends: nobody pays it
            if (how == UW_HOST) {
                x->noresume = 1;    // a rerun would call the host again
            }
        }
        return SWASHM_OUTOFFUEL;
    }

    // Commit
    x->fuel -= cost;
    x->debt  = 0;
    if (intr) {
        x->intwait += cost;         // a host throw, interrupt pending
    }
    if (made) {
        word = exnalloc(s, tag, payload);
    }
    if (!cl) {
        x->exn = word;
        return SWASHM_EXCEPTION;
    }
    i32  n  = tag->type->pslots;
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
