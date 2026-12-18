// gc.cpp: the GC heap (M11, §11.8)
//
// The cage at the back of the store region, objects named by 32-bit
// offsets from its fixed top, allocated by the handlers' bump below
// GcView.limit and here past it (gcalloc). The cage claims the region
// through limit: the region's end is top - limit - gcreserve(limit),
// moved only here (gcclaim), with an affirm that no back borrow is open.
// The collector: exact, stop-the-world, sliding mark-compact, every root
// word and header-derived value untrusted (§11.8's candidates). Mark
// from the exact roots (every exec's frames through the CodeGc maps,
// clipped below a call in progress's base, a host call's argument copy
// (interp.cpp's callhostfn), the host's roots, traced
// globals and tables, eager segments, and every allocated exception's
// traced payload slots) into a start bitmap, O(1) per root; trace by
// passes over pending bits with the finger rule, each object traced
// once, a GC_STACK-entry mark stack for back edges and restart passes
// on overflow; expand starts into the mark bitmap, every granule of a
// live object; a prefix count per bitmap word, so that an object's new
// word is GC_PAD + 8 x the marked granules at or above it (a popcount);
// then roots rewritten, and per live run, oldest first, its objects'
// traced fields rewritten and the run slid up toward top by memmove
// (skipped at displacement 0), so address order stays age order. Its
// work, root words, objects and fields traced, bitmap words walked,
// runs and granules moved, is paid as debt (GC_WORKFUEL). The bitmaps,
// counts and stack live in the reserve below the claim (gcreserve), so
// a collection never needs region it does not have. Part of the TCB
// (§9.1). Owner: M11 heap.
//
// Granules. The bitmaps skip the pad: granule i covers the cage bytes at
// offsets (GC_PAD + 8i, GC_PAD + 8i + 8] below top, so an object of word
// w and size b has its header in granule h = (w - GC_PAD)/8 - 1 and
// covers granules h + 1 - b/8 to h. Lower granules are older.
//
// ASan. The handlers bump into [top - limit, top - ext) and write there
// without calling here, so the cage's free part can't be poisoned, nor
// can space a compaction gives back to the front (make() doesn't
// unpoison). What is poisoned is the reserve, which only this file
// touches, whenever no mark is using it.
//
// This is free and unencumbered software released into the public domain.

struct GcRec {                  // a record that passed gcrecord
    u32  r;
    u32  kind;                  // GR_*
    u32  depth;
    u32  size;                  // GT_SIZE: object or element bytes
    u32  count;                 // GT_COUNT: fields, or the element's GK_
    u32  ntraced;
    u32 *traced;                // the traced fields, off << 4 | kind
};

struct GcObj {                  // an object that passed gcobject
    u8   *p;                    // its header
    u64   w;
    u64   b;                    // bytes, a multiple of 8
    u32   len;                  // an array's length
    GcRec rec;
};

enum : i32 { GW_MARK, GW_UPDATE, GW_VERIFY };

// A collection's, a joint exception mark's or the verifier's state, its
// arrays in the reserve.
struct GcMark {
    swashm_Store *s;
    GcHeap       *g;
    u8           *top;
    u64           ext;
    u64          *starts;       // a bit per granule: an object's header
    u64          *marks;        // pending bits, then every live granule
    u32          *counts;       // per marks word: live granules before it
    u32          *stack;        // header granules, behind the finger
    i64           ng, nw;       // granules and bitmap words in use
    i64           finger;       // the pass's granule
    i64           restart;      // the lowest overflowed pending bit
    i32           sp;
    i32           mode;         // GW_*
    b32           exn;          // a joint mark: GK_EXN fields too
    b32           payloads;     // exception payloads are roots
    b32           bad;          // GW_VERIFY: a violation seen
    i64           work;         // objects, fields, bitmap words, moves
    i64           roots;        // root words, in Wasm terms (§11.8)
};

static u32 gcload32(u8 *p)
{
    u32 v;
    __builtin_memcpy(&v, p, 4);
    return v;
}

static u64 gcload64(u8 *p)
{
    u64 v;
    __builtin_memcpy(&v, p, 8);
    return v;
}

static void gcstore32(u8 *p, u32 v)
{
    __builtin_memcpy(p, &v, 4);
}

static void gcstore64(u8 *p, u64 v)
{
    __builtin_memcpy(p, &v, 8);
}

static b32 gcstressed()
{
    #ifdef SWASHM_TEST
    return testhooks.gcstress != 0;
    #else
    return 0;
    #endif
}


// The claim

// The cage's cap: gcmax, else GC_MAXEXT, never below the pad.
static u64 gccap(GcHeap *g)
{
    u64 cap = g->max && g->max<GC_MAXEXT ? g->max & ~(u64)7 : GC_MAXEXT;
    return cap<(u64)GC_PAD ? (u64)GC_PAD : cap;
}

// Where the region's end sits for a claim of limit.
static byte *gcclaimend(u8 *top, u64 limit)
{
    return (byte *)(top - (uz)(limit + gcreserve(limit)));
}

// The largest limit, a multiple of 8, whose claim leaves the region's
// front where it is, or 0 if none: L + gcreserve(L) <= top - beg.
static u64 gcroomfor(u64 avail)
{
    u64 fixed = 4*(u64)GC_STACK;
    if (avail <= fixed) {
        return 0;
    }
    u64 a = avail - fixed;
    u64 q = a / 532;                // 512 cage bytes + their 20 reserve
    u64 r = a - 532*q;
    u64 l = 512*q;
    if (r > 20) {
        u64 more = r - 20;
        l += more<511 ? more : 511;
    }
    return l & ~(u64)7;
}

static u64 gcroom(swashm_Store *s)
{
    GcHeap *g     = &s->gc;
    u64     avail = (u64)((byte *)g->view.top - s->region.beg);
    u64     room  = gcroomfor(avail);
    u64     cap   = gccap(g);
    return room<cap ? room : cap;
}

static void gcpoison(swashm_Store *s, b32 on)
{
    #ifdef SWASHM_ASAN
    GcHeap *g   = &s->gc;
    u8     *top = g->view.top;
    if (gccaged(g)) {
        byte *lo = gcclaimend(top, g->view.limit);
        uz    n  = (uz)((byte *)top - (uz)g->view.limit - lo);
        if (on) {
            __asan_poison_memory_region(lo, n);
        } else {
            __asan_unpoison_memory_region(lo, n);
        }
    }
    #else
    (void)s;
    (void)on;
    #endif
}

// Move the claim to limit, which the caller checked against gcroom, and
// the region's end with it. No back borrow may be open: the end must be
// the old claim's.
static void gcclaim(swashm_Store *s, u64 limit)
{
    GcHeap *g   = &s->gc;
    u8     *top = g->view.top;
    affirm(s->region.end == gcclaimend(top, g->view.limit));
    affirm(limit>=g->view.ext && limit%8==0);
    gcpoison(s, 0);
    g->view.limit = limit;
    s->region.end = gcclaimend(top, limit);
    affirm(s->region.beg <= s->region.end);
    gcpoison(s, 1);
}

// The extent at which an allocation collects first.
static u64 gctrigger(GcHeap *g)
{
    u64 t = g->threshold ? g->threshold : (u64)GC_MINTHRESH;
    return GC_PAD + g->live + t;
}

// Make room for size more bytes: the claim recomputed, at least ext +
// size, else 0 and nothing changed. Stress mode claims exactly that.
static b32 gcgrow(swashm_Store *s, u64 size)
{
    GcHeap *g    = &s->gc;
    u64     need = g->view.ext + size;
    u64     room = gcroom(s);
    if (size>GC_MAXEXT || need>room) {
        return 0;
    }
    u64 limit = gctrigger(g);
    limit = limit<room ? limit : room;
    limit = limit>need ? limit : need;
    gcclaim(s, gcstressed() ? need : limit);
    return 1;
}

static b32 gcinit(swashm_Store *s)
{
    GcHeap *g = &s->gc;
    if (gccaged(g)) {
        return 1;
    }
    byte *end = (byte *)(s->lo + s->span);
    affirm(s->region.end == end);           // no back borrow open
    u8  *top  = (u8 *)((uptr)end & ~(uptr)7);
    u64 need  = GC_PAD + gcreserve(GC_PAD);
    if ((uptr)top<(uptr)s->region.beg ||
        (u64)((byte *)top - s->region.beg)<need) {
        return 0;
    }
    xset(top - GC_PAD, 0, GC_PAD);
    g->view.top   = top;
    g->view.ext   = GC_PAD;
    g->view.limit = GC_PAD;
    g->threshold  = GC_MINTHRESH;
    s->region.end = gcclaimend(top, GC_PAD);
    gcpoison(s, 1);
    return 1;
}


// Records and candidates

// Is r a record start of g's table (§11.8, exactly)? Its field lists
// must lie within the table too.
static b32 gcrecord(GcHeap *g, u32 r, GcRec *out)
{
    u32 *tab  = g->view.tab;
    u64  ntab = g->ntab<0 ? 0 : (u64)g->ntab;
    if (!tab || r<(u32)GC_BOXREC || r>=ntab || ntab-r<=(u64)GT_DISPLAY) {
        return 0;
    }
    u32 info  = tab[r+GT_INFO];
    u32 kind  = info & 0x7f;
    u32 depth = info>>8 & 0xff;
    u64 at    = (u64)r + GT_DISPLAY + depth;
    if (depth>SWASHM_MAXSUBDEPTH || at>=ntab || tab[at]!=r ||
        kind<GR_STRUCT || kind>GR_BOX) {
        return 0;
    }
    GcRec c   = {};
    c.r       = r;
    c.kind    = kind;
    c.depth   = depth;
    c.size    = tab[r+GT_SIZE];
    c.count   = tab[r+GT_COUNT];
    c.ntraced = tab[r+GT_NTRACED];
    if (kind != GR_ARRAY) {
        u64 fields = at + 1;
        if ((u64)c.count+c.ntraced > ntab-fields) {
            return 0;
        }
        c.traced = tab + fields + c.count;
    } else {
        c.ntraced = 0;              // an array's element kind says
    }
    *out = c;
    return 1;
}

// Is w a word that names an object in the cage now (§11.8's
// candidates)? Nonzero, below 2^32, 0 mod 8, a header at top - w that
// names a record start, and a size, overflow-checked, that fits between
// the pad and w.
static b32 gcobject(GcHeap *g, u64 w, GcObj *o)
{
    if (!w || w>0xffffffffu || w&7 || w<=(u64)GC_PAD || w>g->view.ext) {
        return 0;
    }
    u8  *p    = g->view.top - (uz)w;
    u32 type  = gcload32(p);
    u32 len   = gcload32(p + 4);
    GcObj c   = {};
    if (!gcrecord(g, type & GC_TYPEMASK, &c.rec)) {
        return 0;
    }
    u64 b = c.rec.size;
    if (c.rec.kind == GR_ARRAY) {
        b = 8 + (u64)len*c.rec.size;        // below 2^65 - 2^33: no wrap
        c.len = len;
    }
    b = (b + 7) & ~(u64)7;
    if (b<8 || b>w-GC_PAD) {
        return 0;
    }
    c.p = p;
    c.w = w;
    c.b = b;
    *o  = c;
    return 1;
}

// gcobject for a word whose header gcmarkword accepted in this mark (its
// start bit set), decoded again without the checks: gctraceat and
// gcexpand. Nothing writes a header or the table between that check and
// these decodes: marking, tracing and expansion write only the reserve
// and root slots, and gcslide rewrites the traced fields of the objects
// of a run, each within its own extent, at or below its header granule,
// in increasing granule order, then moves the run below its own lowest
// granule, so no header still to be decoded has changed, even where a
// forged object overlaps a real one (§11.8's candidates). Test builds
// check that against gcobject.
static void gcobjectt(GcHeap *g, u64 w, GcObj *o)
{
    u32 *tab   = g->view.tab;
    u8  *p     = g->view.top - (uz)w;
    u32  r     = gcload32(p) & GC_TYPEMASK;
    u32  info  = tab[r+GT_INFO];
    u32  kind  = info & 0x7f;
    u32  depth = info>>8 & 0xff;
    o->p           = p;
    o->w           = w;
    o->len         = 0;
    o->rec.r       = r;
    o->rec.kind    = kind;
    o->rec.depth   = depth;
    o->rec.size    = tab[r+GT_SIZE];
    o->rec.count   = tab[r+GT_COUNT];
    o->rec.ntraced = tab[r+GT_NTRACED];
    o->rec.traced  = tab + r + GT_DISPLAY + depth + 1 + o->rec.count;
    u64 b = o->rec.size;
    if (kind == GR_ARRAY) {
        o->len         = gcload32(p + 4);
        o->rec.ntraced = 0;
        o->rec.traced  = 0;
        b = 8 + (u64)o->len*o->rec.size;
    }
    o->b = (b + 7) & ~(u64)7;
    #ifdef SWASHM_TEST
    GcObj c;
    harden(gcobject(g, w, &c) && c.b==o->b && c.rec.r==r && c.len==o->len &&
           c.rec.ntraced==o->rec.ntraced && c.rec.traced==o->rec.traced);
    #endif
}

// Does o have fields a mark follows? GK_EXN fields only in a joint mark.
static b32 gctraces(GcObj *o, b32 exn)
{
    if (o->rec.kind == GR_ARRAY) {
        u32 k = o->rec.count;
        return k==GK_ANY || k==GK_EXTERN || (exn && k==GK_EXN);
    }
    return o->rec.ntraced != 0;
}

static i64 gcgranule(u64 w)
{
    return (i64)((w - GC_PAD)>>3) - 1;
}

static b32 gcbit(u64 *bits, i64 i)
{
    return (b32)(bits[i>>6]>>(i & 63) & 1);
}

// The header granule of w if w could name an object and its start bit
// is set, else -1: the words a collection marked, so the ones rewritten.
static i64 gcmarked(GcMark *m, u64 w)
{
    if (!w || w>0xffffffffu || w&7 || w<=(u64)GC_PAD || w>m->ext) {
        return -1;
    }
    i64 h = gcgranule(w);
    return gcbit(m->starts, h) ? h : -1;
}

// The word a marked object moves to, or w itself.
static u64 gcforward(GcMark *m, u64 w)
{
    i64 h = gcmarked(m, w);
    if (h < 0) {
        return w;
    }
    u64 below = m->marks[h>>6] & (((u64)2<<(h & 63)) - 1);
    return GC_PAD + 8*((u64)m->counts[h>>6] + (u64)__builtin_popcountll(below));
}

// Is w a valid traced word (gcverify): null, an i31, a host word, an
// exnref handle, or an object's word.
static b32 gcvalid(GcMark *m, u64 w)
{
    if (!w || (w&3)==2) {
        return 1;
    } else if (w & 1) {
        return w<=0xffffffffu || (w&3)==3;
    }
    return gcmarked(m, w) >= 0;
}


// Marking

// Set up m over s's reserve; the reserve unpoisoned, nothing cleared.
static void gcmarkinit(GcMark *m, swashm_Store *s, i32 mode)
{
    GcHeap *g = &s->gc;
    *m = GcMark{};
    m->s      = s;
    m->g      = g;
    m->top    = g->view.top;
    m->ext    = g->view.ext;
    m->mode   = mode;
    m->finger = -1;
    u64 limit = g->view.limit;
    u64 wc    = (limit + 511)/512;
    m->starts = (u64 *)(void *)(m->top - (uz)limit) - wc;
    m->marks  = m->starts - wc;
    m->counts = (u32 *)(void *)m->marks - wc;
    m->stack  = m->counts - GC_STACK;
    affirm((byte *)m->stack == s->region.end);
    m->ng = (i64)((m->ext - GC_PAD)>>3);
    m->nw = (m->ng + 63)>>6;
    affirm((u64)m->nw <= wc);
    gcpoison(s, 0);
}

static void gcclear(GcMark *m)
{
    xset(m->starts, 0, (iz)m->nw*(iz)sizeof(u64));
    xset(m->marks, 0, (iz)m->nw*(iz)sizeof(u64));
    m->work += m->nw;
}

// Mark the object w names, if any, once: its start bit, then, if it has
// fields to follow, a pending bit ahead of the finger, else a push (a
// pending bit and a restart when the stack is full).
static void gcmarkword(GcMark *m, u64 w)
{
    if (!w || w>0xffffffffu || w&7 || w<=(u64)GC_PAD || w>m->ext) {
        return;
    }
    i64 h   = gcgranule(w);
    u64 bit = (u64)1<<(h & 63);
    GcObj o;
    if (m->starts[h>>6]&bit || !gcobject(m->g, w, &o)) {
        return;
    }
    m->starts[h>>6] |= bit;
    m->work++;
    if (!gctraces(&o, m->exn)) {
        return;
    } else if (h > m->finger) {
        m->marks[h>>6] |= bit;
    } else if (m->sp < GC_STACK) {
        m->stack[m->sp++] = (u32)h;
    } else {
        m->marks[h>>6] |= bit;
        m->restart = h<m->restart ? h : m->restart;
    }
}

// The traced fields of o, by mode: marked (GW_MARK), rewritten
// (GW_UPDATE) or checked (GW_VERIFY). A field is used only when it lies
// within the object.
static void gcscan(GcMark *m, GcObj *o)
{
    u32 n    = o->rec.kind==GR_ARRAY ? o->len : o->rec.ntraced;
    u32 ek   = o->rec.count;
    u64 step = ek<=GK_EXN ? gksizes[ek] : 0;
    for (u32 i = 0; i < n; i++) {
        u64 off  = 0;
        u32 kind = 0;
        if (o->rec.kind == GR_ARRAY) {
            off  = 8 + i*step;
            kind = ek;
        } else {
            off  = o->rec.traced[i]>>4;
            kind = o->rec.traced[i] & 15;
        }
        if (kind==GK_EXN && m->exn) {
            if (off+8 <= o->b) {
                m->work++;
                exnmarkword(m->s, gcload64(o->p + off));
            }
            continue;
        } else if (kind!=GK_ANY && kind!=GK_EXTERN) {
            if (o->rec.kind == GR_ARRAY) {
                return;             // no element is traced
            }
            continue;
        }
        u64 size = gksizes[kind];
        if (off+size > o->b) {
            if (o->rec.kind == GR_ARRAY) {
                return;             // nor any later element
            }
            continue;
        }
        u8 *p = o->p + off;
        u64 w = size==4 ? gcload32(p) : gcload64(p);
        switch (m->mode) {
        case GW_MARK:
            m->work++;
            gcmarkword(m, w);
            break;
        case GW_UPDATE: {
            m->work++;
            u64 nw = gcforward(m, w);
            if (nw == w) {
            } else if (size == 4) {
                gcstore32(p, (u32)nw);
            } else {
                gcstore64(p, nw);
            }
        } break;
        case GW_VERIFY:
            m->bad |= !gcvalid(m, w);
            break;
        }
    }
}

// Trace the object whose header is granule h (marked, so a candidate:
// gcobjectt).
static void gctraceat(GcMark *m, i64 h)
{
    GcObj o;
    gcobjectt(m->g, GC_PAD + 8*(u64)(h + 1), &o);
    gcscan(m, &o);
}

// Passes over the pending bits, the finger at each, the stack drained
// after each object, until no pass leaves a restart mark.
static void gctrace(GcMark *m)
{
    for (i64 from = 0; from < m->ng;) {
        m->restart = m->ng;
        m->finger  = from - 1;
        for (i64 i = from>>6; i < m->nw; i++) {
            m->work++;
            for (u64 bits; (bits = m->marks[i]);) {
                i64 h = i*64 + __builtin_ctzll(bits);
                m->marks[i] = bits & (bits - 1);
                m->finger   = h;
                gctraceat(m, h);
                while (m->sp) {
                    gctraceat(m, m->stack[--m->sp]);
                }
            }
        }
        from = m->restart;
    }
}


// Roots

static void gcvisit(GcMark *m, u64 *p)
{
    switch (m->mode) {
    case GW_MARK:   gcmarkword(m, *p);            break;
    case GW_UPDATE: *p = gcforward(m, *p);        break;
    case GW_VERIFY: m->bad |= !gcvalid(m, *p);    break;
    }
}

// The values among n of types vals in slots that cvgctraced accepts.
static void gcvisitvals(GcMark *m, u64 *vals, i32 n, u64 *slots)
{
    for (i32 i = 0, k = 0; i < n; i++) {
        u64 cv = vals[i];
        if (cvgctraced(m->s, cv)) {
            gcvisit(m, slots + k);
            m->roots++;
        }
        k += (cv & 0xff)==VT_V128 ? 2 : 1;
    }
}

static b32 gcpatbit(swashm_Module *mod, i32 pat, i32 k)
{
    return pat<0 || (mod->refbits[pat + k/32]>>(k%32) & 1);
}

// The values among n of types vals that cvgctraced accepts.
static i64 gctracedcount(swashm_Store *s, u64 *vals, i32 n)
{
    i64 k = 0;
    for (i32 i = 0; i < n; i++) {
        k += cvgctraced(s, vals[i]);
    }
    return k;
}

// A GC module's frame of c at fp paused at cell (§11.8's exact maps):
// its traced locals and the traced temps of the map there, every slot
// at or above clip (a call in progress's base, or 0) left alone. Root
// work in Wasm terms: nlocals + mapwasm - k, k the clipped call's
// traced values by type (gcvisitregs), never by the node slots past
// clip, whose layout is the translation's: a return cell's map may be
// a later op's of the same count (xlat_exn.cpp's xrefsplit). A Code may
// have maps and no nodes, its traced values all aliases.
static void gcvisitframe(GcMark *m, swashm_Module *mod, Code *c, u64 *fp,
                         i32 cell, u64 *clip, i64 k)
{
    CodeGc *cg = c->gc;
    if (!cg) {
        return;                     // no exact map: never in a GC store
    }
    for (i32 i = 0; i < c->nreflocals; i++) {
        RefSpan r = c->reflocals[i];
        for (i32 j = 0; j < r.n; j++) {
            u64 *slot = fp + r.slot + j;
            if (gcpatbit(mod, cg->spanpats[i], j) && (!clip || slot<clip)) {
                gcvisit(m, slot);
            }
        }
    }
    RefMap *map = c->nrefmaps ? refmapat(c, cell) : 0;
    for (i32 n = map ? map->top : -1; n >= 0; n = c->refnodes[n].up) {
        RefNode *r = c->refnodes + n;
        for (i32 j = 0; j < r->n; j++) {
            u64 *slot = fp + r->slot + j;
            if (gcpatbit(mod, cg->nodepats[n], j) && (!clip || slot<clip)) {
                gcvisit(m, slot);
            }
        }
    }
    i64 w = cg->nlocals + (map ? cg->mapwasm[map - c->refmaps] : 0);
    m->roots += w>k ? w-k : 0;
}

// The function type of c in inst, or 0 (hand-built tests).
static CanonType *gccodetype(swashm_Instance *inst, Code *c)
{
    swashm_Module *mod = inst->module;
    if (!inst->types || c->typeidx>=(u32)mod->ntypes) {
        return 0;
    }
    return inst->types[c->typeidx];
}

// Where callhostfn (interp.cpp) put the top of a call from Wasm, at ip
// in the frame fp, to the host function of type t, before any argument
// copy: past the call's slots, or past the index (or reference) slot of
// a CALLI, TCALLI, their i64 forms, CALLR or TCALLR that lies above
// them, by callhostfn's own test. The argument copy, if made, adds P.
static u64 *gchostcalltop(swashm_Exec *y, Cell *ip, u64 *fp, CanonType *t)
{
    i32  nslots = t->pslots>t->rslots ? t->pslots : t->rslots;
    u64 *top    = fp + ip[1].r.d + nslots;
    u64 *index  = fp + ip[1].r.a + 1;
    if (index>top && (ip->h==y->calli || ip->h==y->tcalli ||
                      ip->h==y->calli64 || ip->h==y->tcalli64 ||
                      ip->h==y->callr || ip->h==y->tcallr)) {
        top = index;
    }
    return top;
}

// Every frame of the activation of y with registers r, as exn.cpp's
// exnmarkregs walks them. With inprog, a host function, r->target, is
// in progress at the innermost frame (a CALLS start) or as an ENTER
// activation: of the frame, only what lies below its call's base; of
// the call, the copy of its arguments callhostfn keeps above its slots
// (interp.cpp), by its param types, which a stop restores, so a rerun
// reads current words. Only callhostfn's GC form makes the copy, taken
// when the store was GCM_GC at the call: a call from Wasm or an ENTER
// activation may have begun before a nested instantiation first made
// the store GCM_GC (a host function that instantiates), and has the
// copy only if its top is past where callhostfn would put it without
// one by its params (fix heap w2: a CALLI's index word, read as a
// root, failed the heap's verification). Such a call's arguments were
// made in a store with no GC object, so hold none. Callers at their
// return cells wait on a callee whose frame starts at the call's base,
// their callee's fp, k its traced results by the callee's type.
static void gcvisitregs(GcMark *m, swashm_Exec *y, Regs *r, b32 inprog)
{
    Cell            *ip   = r->ip;
    u64             *fp   = r->fp;
    swashm_Instance *inst = r->inst;
    Frame           *rec  = r->rec;
    u64             *clip = 0;
    i64              k    = 0;
    if (inprog && r->target) {
        CanonType *t      = r->target->type;
        i32        nslots = t->pslots>t->rslots ? t->pslots : t->rslots;
        u64       *plain  = ip==y->stub ? fp + nslots
                                        : gchostcalltop(y, ip, fp, t);
        if (t->pslots && r->top==plain+t->pslots) {
            gcvisitvals(m, t->vals, t->nparams, r->top - t->pslots);
        }
        k = gctracedcount(m->s, t->vals, t->nparams);
    }
    if (ip == y->stub) {
        if (!inprog && r->target) {
            CanonType *t = r->target->type;
            gcvisitvals(m, t->vals, t->nparams, fp);
        }
        return;
    }
    clip = inprog ? fp + ip[1].r.d : 0;
    for (;;) {
        Code *c = inst ? codeat(inst->module, ip) : 0;
        if (c) {
            gcvisitframe(m, inst->module, c, fp, (i32)(ip - c->ir), clip, k);
        }
        if (rec <= y->recs) {
            return;
        }
        rec--;
        if (rec->ret == y->stub+2) {
            return;
        }
        CanonType *t = c && inst ? gccodetype(inst, c) : 0;
        k    = t ? gctracedcount(m->s, t->vals + t->nparams, t->nresults) : 0;
        clip = fp;
        ip   = rec->ret;
        fp   = rec->fp;
        inst = rec->inst;
    }
}

// Every root of s, by m's mode: every exec's frames, the host's roots,
// traced globals and tables, eager segments, and with m->payloads every
// allocated exception's traced payload slots, counting root words in
// m->roots. A running exec whose registers hold a host function as the
// target is inside it: the collecting exec runs Wasm, whose target is
// its activation's Wasm function, and an outer activation is always at
// a host call.
static void gcvisitroots(GcMark *m)
{
    swashm_Store *s = m->s;
    GcHeap       *g = m->g;
    i64           w = 0;
    for (swashm_Exec *y = s->execs; y; y = y->next) {
        if (y->state == EXEC_IDLE) {
            continue;
        }
        b32 inprog = y->state==EXEC_RUNNING && y->r.target &&
                     y->r.target->host;
        gcvisitregs(m, y, &y->r, inprog);
        for (i32 d = 0; d < y->depth-1; d++) {
            gcvisitregs(m, y, &y->acts[d].outer, 1);
        }
    }
    for (i32 i = 0; i < g->nroots; i++) {
        gcvisit(m, g->roots + i);
    }
    w += g->nroots;
    for (i32 i = 0; i < g->nglobals; i++) {
        gcvisit(m, g->globals[i]->val);
    }
    w += g->nglobals;
    for (i32 i = 0; i < g->ntables; i++) {
        swashm_Table *t = g->tables[i];
        for (u64 e = 0; e < t->size; e++) {
            gcvisit(m, t->elems + e);
        }
        w += (i64)t->size;
    }
    for (i32 i = 0; i < g->nspans; i++) {
        GcSpan *sp = g->spans + i;
        i64     n  = sp->n;
        if (sp->dropped && sp->dropped[sp->seg>>3]>>(sp->seg&7) & 1) {
            n = 0;                      // elem.drop'd: unrooted, no work
        }
        for (i64 k = 0; k < n; k++) {
            gcvisit(m, sp->words + k);
        }
        w += n;
    }
    if (m->payloads) {
        ExnHeap *h = &s->exns;
        for (i32 i = 0; i < h->nslots; i++) {
            Exn *o = h->slots[i].obj;
            if (o) {
                CanonType *t = o->tag->type;
                gcvisitvals(m, t->vals, t->nparams, exnpayload(o));
            }
        }
    }
    m->roots += w;
}


// Collection

// Every granule of each marked object, then the prefix counts. Returns
// the live granules.
static i64 gcexpand(GcMark *m)
{
    for (i64 i = 0; i < m->nw; i++) {
        m->work++;
        for (u64 bits = m->starts[i]; bits; bits &= bits - 1) {
            i64   h = i*64 + __builtin_ctzll(bits);
            GcObj o;
            gcobjectt(m->g, GC_PAD + 8*(u64)(h + 1), &o);
            i64 lo = h + 1 - (i64)(o.b>>3);
            for (i64 j = lo>>6; j <= h>>6; j++) {
                i64 a = j*64>lo ? j*64 : lo;
                i64 e = j*64+63<h ? j*64+63 : h;
                u64 n = (u64)(e - a + 1);
                u64 r = n==64 ? ~(u64)0 : (((u64)1<<n) - 1)<<(a & 63);
                m->marks[j] |= r;
                m->work++;
            }
        }
    }
    u64 c = 0;
    for (i64 i = 0; i < m->nw; i++) {
        m->counts[i] = (u32)c;
        c += (u64)__builtin_popcountll(m->marks[i]);
    }
    m->work += m->nw;
    return (i64)c;
}

// The first granule at or after i whose bit in bits is v, or ng.
static i64 gcfind(GcMark *m, u64 *bits, i64 i, b32 v)
{
    while (i < m->ng) {
        u64 word = bits[i>>6] ^ (v ? 0 : ~(u64)0);
        word &= ~(u64)0<<(i & 63);
        if (word) {
            i64 r = (i & ~(i64)63) + __builtin_ctzll(word);
            return r<m->ng ? r : m->ng;
        }
        i = (i | 63) + 1;
        m->work++;
    }
    return m->ng;
}

// Per live run [a, e), oldest first: rewrite the traced fields of the
// objects starting in it, then slide it to granule a's new place.
static void gcslide(GcMark *m)
{
    m->mode = GW_UPDATE;
    u64 kept = 0;                   // live granules before the run
    for (i64 a = gcfind(m, m->marks, 0, 1); a < m->ng;) {
        i64 e = gcfind(m, m->marks, a, 0);
        for (i64 h = gcfind(m, m->starts, a, 1); h < e;
             h = gcfind(m, m->starts, h+1, 1)) {
            gctraceat(m, h);
        }
        m->work++;
        if (kept != (u64)a) {
            u8 *src = m->top - GC_PAD - (uz)(8*e);
            u8 *dst = m->top - GC_PAD - (uz)(8*(kept + (u64)(e - a)));
            xmov(dst, src, (iz)(8*(e - a)));
            m->work += e - a;
        }
        kept += (u64)(e - a);
        a = gcfind(m, m->marks, e, 1);
    }
}

static b32 gcverifyheap(swashm_Store *s);

// A whole collection from the exact roots. Returns its work.
static i64 gcrun(swashm_Store *s)
{
    GcHeap *g = &s->gc;
    if (!gccaged(g)) {
        return 0;
    }
    if (gcstressed()) {
        harden(gcverifyheap(s));
    }
    GcMark m;
    gcmarkinit(&m, s, GW_MARK);
    m.payloads = 1;
    gcclear(&m);
    gcvisitroots(&m);
    i64 rootwords = m.roots;
    gctrace(&m);
    i64 live = gcexpand(&m);
    m.mode = GW_UPDATE;
    gcvisitroots(&m);
    gcslide(&m);

    u64 kept      = 8*(u64)live;
    u64 floor     = GC_ROOTWORDS*(u64)rootwords;
    g->view.ext   = GC_PAD + kept;
    g->live       = kept;
    g->threshold  = kept>(u64)GC_MINTHRESH ? kept : (u64)GC_MINTHRESH;
    g->threshold  = g->threshold>floor ? g->threshold : floor;
    g->ncollect++;
    gcpoison(s, 1);

    u64 room  = gcroom(s);
    u64 limit = gctrigger(g);
    limit = limit<room ? limit : room;
    limit = limit>g->view.ext ? limit : g->view.ext;
    gcclaim(s, gcstressed() ? g->view.ext : limit);
    if (gcstressed()) {
        harden(gcverifyheap(s));
    }
    return m.work + rootwords;
}

static i64 gccollect(swashm_Store *s)
{
    return gcrun(s);
}

[[gnu::noinline]]
static i32 gcalloc(swashm_Exec *x, u64 size)
{
    swashm_Store *s = x->store;
    GcHeap       *g = &s->gc;
    gcleave(x);
    if (size>GC_MAXEXT-GC_PAD || !gcinit(s)) {     // the first: the cage
        x->debt = 0;
        gcenter(x);
        return SWASHM_OOM;
    }
    i64 work      = 0;
    b32 collected = 0;
    if (gcstressed() || g->view.ext+size>gctrigger(g)) {
        work     += gcrun(s);
        collected = 1;
    }
    b32 ok = gcgrow(s, size);
    if (!ok && !collected) {
        work += gcrun(s);
        ok    = gcgrow(s, size);
    }
    if (ok) {
        x->debt += work / GC_WORKFUEL;
    } else {
        x->debt = 0;                // the call ends: nobody pays it
    }
    gcenter(x);
    return ok ? SWASHM_OK : SWASHM_OOM;
}

static u32 gcnew(swashm_Store *s, u32 rec, u32 len)
{
    GcHeap *g = &s->gc;
    GcRec   r;
    if (!gcrecord(g, rec, &r) || !gcinit(s)) {
        return 0;
    }
    u64 b = r.size;
    if (r.kind == GR_ARRAY) {
        b = 8 + (u64)len*r.size;
    } else {
        len = 0;
    }
    b = (b + 7) & ~(u64)7;
    u64 need = g->view.ext + b;
    if (b<8 || b>GC_MAXEXT-GC_PAD || failpoint()) {
        return 0;
    } else if (need > g->view.limit) {
        if (need > gcroom(s)) {
            return 0;
        }
        gcclaim(s, need);
    }
    u8 *p = g->view.top - (uz)need;
    gcstore32(p, rec);
    gcstore32(p+4, len);
    xset(p+8, 0, (iz)(b - 8));
    g->view.ext = need;
    return (u32)need;
}


// Root registration and the host's roots

static b32 gcroot(swashm_Store *s, swashm_Global *g, swashm_Table *t)
{
    GcHeap *h = &s->gc;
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

static b32 gcspan(swashm_Store *s, u64 *words, i64 n, u8 *dropped, i32 seg)
{
    GcHeap *h = &s->gc;
    if (!exnreserve(s, &h->spans, h->nspans, &h->capspans)) {
        return 0;
    }
    h->spans[h->nspans].words   = words;
    h->spans[h->nspans].dropped = dropped;
    h->spans[h->nspans].n       = n;
    h->spans[h->nspans].seg     = seg;
    h->nspans++;
    return 1;
}

static iz gcrootbytes(swashm_Store *s, i32 ng, i32 nt, i32 ns)
{
    GcHeap *h = &s->gc;
    i64 r = exngrowbytes(h->nglobals, h->capglobals, ng,
                         (iz)sizeof(swashm_Global *)) +
            exngrowbytes(h->ntables,  h->captables,  nt,
                         (iz)sizeof(swashm_Table *)) +
            exngrowbytes(h->nspans,   h->capspans,   ns,
                         (iz)sizeof(GcSpan));
    iz  max = (iz)((uz)-1 >> 1);
    return r<max ? (iz)r : max;
}

static iz gcrootbound(i32 ng, i32 nt, i32 ns)
{
    return 4*(iz)sizeof(swashm_Global *)*ng +
           4*(iz)sizeof(swashm_Table *)*nt +
           4*(iz)sizeof(GcSpan)*ns;
}

// swashm_gcbytes (§3.8): e = GC_PAD + l + max(64 KiB, l, 8r), rounded
// up to 8, plus its reserve, saturating; -1 for a bad argument.
static iz gcbound(i64 live, i64 young, i64 roots)
{
    if (live<0 || roots<0 || young!=0) {
        return -1;
    }
    u64 l = (u64)live;
    u64 t = satmul(GC_ROOTWORDS, (u64)roots);
    t = t>l ? t : l;
    t = t>(u64)GC_MINTHRESH ? t : (u64)GC_MINTHRESH;
    u64 e = satadd(satadd(GC_PAD, l), t);
    e = satadd(e, 7) & ~(u64)7;
    u64 words = satadd(e, 511) / 512;
    return satsize(satadd(e, satadd(satmul(20, words), 4*(u64)GC_STACK)));
}

// The host's roots: entries of g->roots, a free one holding GC_FREEROOT
// | (next + 1) << 2 | 3, next the following free entry or -1: odd and
// past 2^32, so no collector touches it and no root's word (null, i31,
// object, host word) looks like one, and gcheld gives 0 for it. A root
// is its entry + 1. A new store's freeroot of 0 means nothing until the
// first entry exists.
enum : u64 { GC_FREEROOT = (u64)1 << 63 };

static b32 gcfreeroot(u64 w)
{
    return (w & GC_FREEROOT) && (w & 1);
}

static i32 gchold(swashm_Store *s, u64 w)
{
    GcHeap *g = &s->gc;
    if (!g->nroots) {
        g->freeroot = -1;
    }
    i32 i = g->freeroot;
    if (i>=0 && i<g->nroots) {
        i64 next = (i64)((g->roots[i] & ~GC_FREEROOT)>>2) - 1;
        g->freeroot = next>=-1 && next<g->nroots ? (i32)next : -1;
    } else {
        if (!exnreserve(s, &g->roots, g->nroots, &g->caproots)) {
            return 0;
        }
        i = g->nroots++;
    }
    g->roots[i] = w;
    return i + 1;
}

static u64 gcheld(swashm_Store *s, i32 root)
{
    GcHeap *g = &s->gc;
    u64 w = root>=1 && root<=g->nroots ? g->roots[root-1] : 0;
    return gcfreeroot(w) ? 0 : w;
}

static void gcdrop(swashm_Store *s, i32 root)
{
    GcHeap *g = &s->gc;
    if (root>=1 && root<=g->nroots && !gcfreeroot(g->roots[root-1])) {
        g->roots[root-1] = GC_FREEROOT | (u64)(i64)(g->freeroot + 1)<<2 | 3;
        g->freeroot      = root - 1;
    }
}


// The host's view of words

// Is w a word of canonical type cv in s (cvword's GC part)?
static b32 gcword(swashm_Store *s, u64 cv, u64 w)
{
    GcHeap *g    = &s->gc;
    u32     code = (u32)(cv & 0xff);
    if (!w) {
        return (cv & VT_NULLABLE) != 0;
    }
    b32   small = w <= 0xffffffffu;
    GcObj o     = {};
    b32   obj   = !(w & 7) && gcobject(g, w, &o);
    switch (code) {
    case HT_EXTERN:
        return (w&3)==2 || (small && ((w&1) || obj));
    case HT_ANY:
        return small && ((w&1) || (w&3)==2 || obj);
    case HT_EQ:
        return small && ((w&1) || (obj && o.rec.kind!=GR_BOX));
    case HT_I31:
        return small && (w&1);
    case HT_STRUCT:
        return obj && o.rec.kind==GR_STRUCT;
    case HT_ARRAY:
        return obj && o.rec.kind==GR_ARRAY;
    case HT_EXN:
        return exnget(&s->exns, w) != 0;
    case VT_CONCRETE: {
        CanonType *c = cvtype(s, cv);
        if (!obj || !c || (c->kind!=DT_STRUCT && c->kind!=DT_ARRAY)) {
            return 0;
        }
        GcRec t;
        if (!gcrecord(g, c->gcrec, &t)) {
            return 0;
        }
        return o.rec.r==t.r || (o.rec.depth>=t.depth &&
               g->view.tab[o.rec.r + GT_DISPLAY + t.depth]==t.r);
    }
    }
    return 0;
}


// The joint mark with the exception heap (§11.8)

static i64 gcexntrace(swashm_Store *s)
{
    GcHeap  *g = &s->gc;
    ExnMark *e = s->exns.joint;
    if (!gccaged(g) || !e) {
        return 0;
    }
    GcMark m;
    gcmarkinit(&m, s, GW_MARK);
    m.exn = 1;
    gcclear(&m);
    gcvisitroots(&m);               // payloads excluded
    if (e->t && e->results) {
        CanonType *t = e->t;
        gcvisitvals(&m, t->vals+t->nparams, t->nresults, e->extra);
    } else if (e->t) {
        gcvisitvals(&m, e->t->vals, e->t->nparams, e->extra);
    }
    e->gc = &m;
    exnmarkword(s, 0);              // trace the exceptions marked so far
    gctrace(&m);
    e->gc = 0;
    gcpoison(s, 1);
    return m.work + m.roots;
}

static void gcexnmark(swashm_Store *s, u64 w)
{
    ExnMark *e = s->exns.joint;
    if (e && e->gc) {
        gcmarkword(e->gc, w);
    }
}


// The heap verifier

// Walk the cage from its newest object up to the pad, every header a
// record start, every object fitting, the walk ending at GC_PAD; then
// every traced field and root word valid; the claim's equation; the
// table's slack and the pad zero. 0 on the first violation.
static b32 gcverifyheap(swashm_Store *s)
{
    GcHeap *g = &s->gc;
    u8   *top = g->view.top;
    if (!gccaged(g)) {                      // the stand-in, all zero
        u64 z = 0;
        for (i32 i = 0; i < GC_NOCAGE/8; i++) {
            z |= g->nocage[i];
        }
        return top==(u8 *)(g->nocage + GC_NOCAGE/8) && !z &&
               g->view.ext==GC_NOCAGE && g->view.limit==GC_NOCAGE;
    }
    u64 ext   = g->view.ext;
    u64 limit = g->view.limit;
    if (ext%8 || ext<(u64)GC_PAD || limit<ext || limit%8 ||
        s->region.end!=gcclaimend(top, limit) ||
        s->region.beg>s->region.end) {
        return 0;
    }
    if (g->view.tab && (g->captab<=0 || g->captab&(g->captab - 1) ||
                        g->view.tabmask!=(u32)g->captab-1 ||
                        g->ntab>g->captab)) {
        return 0;
    }
    for (i32 i = 0; g->view.tab && i < GC_TABSLACK; i++) {
        if (g->view.tab[g->captab+i]) {
            return 0;
        }
    }
    for (u64 i = 0; i < (u64)GC_PAD; i += 8) {
        if (gcload64(top - GC_PAD + i)) {
            return 0;
        }
    }

    GcMark m;
    gcmarkinit(&m, s, GW_VERIFY);
    gcclear(&m);
    b32 ok = 1;
    u64 w  = ext;
    for (GcObj o; w > (u64)GC_PAD; w -= o.b) {
        if (!gcobject(g, w, &o)) {
            ok = 0;
            break;
        }
        i64 h = gcgranule(w);
        m.starts[h>>6] |= (u64)1<<(h & 63);
    }
    ok &= w == (u64)GC_PAD;
    if (ok) {
        for (w = ext; w > (u64)GC_PAD;) {
            GcObj o;
            gcobject(g, w, &o);
            gcscan(&m, &o);
            w -= o.b;
        }
        m.payloads = 1;
        gcvisitroots(&m);
        ok = !m.bad;
    }
    gcpoison(s, 1);
    return ok;
}

static b32 gcverify(swashm_Store *s)
{
    return gcverifyheap(s);
}

#ifdef SWASHM_TEST
}   // namespace swashm_internal
swashm_TestGc swashm_testgc(swashm_Store *s)
{
    using namespace swashm_internal;
    swashm_TestGc r = {};
    if (!isstore(s)) {
        return r;
    }
    r.work        = gccollect(s);
    r.collections = s->gc.ncollect;
    r.livebytes   = (long long)s->gc.live;
    r.extent      = (long long)s->gc.view.ext;
    r.verified    = gcverify(s);
    r.top         = gccaged(&s->gc) ? s->gc.view.top : 0;
    return r;
}
namespace swashm_internal {
#endif
