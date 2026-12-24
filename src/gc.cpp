// gc.cpp: the GC heap (M11, §11.8)
//
// The cage at the back of the store region, objects named by 32-bit
// offsets from its fixed top, allocated by the handlers' bump below
// GcView.limit and here past it (gcalloc). The cage claims the region
// through GcHeap.claim, at or above limit (M12: limit is the nursery's
// stop): the region's end is top - claim - gcreserve(claim), moved only
// here (gcclaim), with an affirm that no back borrow is open.
// The collector: exact, stop-the-world, sliding mark-compact, every root
// word and header-derived value untrusted (§11.8's candidates). Mark
// from the exact roots (every exec's frames through the CodeGc maps,
// clipped below a call in progress's base, a host call's argument copy
// (interp.cpp's callhostfn), the host's roots, traced
// globals and tables, eager segments, and every allocated exception's
// traced payload slots) into a start bitmap, O(1) per root; trace by
// one pass over the pending bits with the finger rule, each object
// traced once, a GC_STACK-entry mark stack for back edges and, for what
// it can't hold, pending bits behind the finger, whose bitmap words are
// listed; expand starts into the mark bitmap, every granule of a
// live object; a prefix count per bitmap word, so that an object's new
// word is GC_PAD + GC_GRAIN x the marked granules at or above it (a
// popcount);
// then roots rewritten, and per live run, oldest first, its objects'
// traced fields rewritten and the run slid up toward top by memmove
// (skipped at displacement 0), so address order stays age order. Its
// work, root words and what is gone through to find them (gcvisitroots),
// objects and fields traced, bitmap words walked, runs and granules
// moved, is paid as debt (GC_WORKFUEL). The bitmaps,
// counts and stack live in the reserve below the claim (gcreserve), so
// a collection never needs region it does not have. Part of the TCB
// (§9.1). Owner: M11 heap, M12 heap.
//
// Generations (M12, §11.8). GcView.old splits the cage: words above it
// are young, made since the last collection. A minor collection
// (gcminorrun) is the same machinery over the young part alone, its
// bitmaps based at old, its roots the frames and host roots plus the
// remembered set: the store buffer's slots (in the pad, checked as slot
// words, rewritten in two phases through the scratch after the buffer,
// since the buffer may name a slot twice), or with sbover a walk of
// every old object's traced fields; the remembered globals and tables;
// the spans registered since the last collection; and every exception's
// payload when exnyoung. Survivors slide up against old and become old:
// after every collection, minor or major, old == ext and the remembered
// set is empty. gcalloc runs a minor when anything is young, a major
// when old passes M11's trigger, and keeps the bump stop (view.limit)
// within old + young and the claim within the trigger + young.
//
// Granules (GC_GRAIN bytes). A mark's bitmaps start at its base word lo
// (GC_PAD for a major, old for a minor): granule i covers the cage bytes
// at offsets (lo + GC_GRAIN i, lo + GC_GRAIN (i + 1)] below top, so an
// object of word w and size b has its header in granule h = (w -
// lo)/GC_GRAIN - 1 and covers granules h + 1 - b/GC_GRAIN to h. Lower
// granules are older.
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
    u64   b;                    // bytes, a multiple of GC_GRAIN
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
    u64           lo;           // the base word: GC_PAD, or old (a minor)
    u64          *starts;       // a bit per granule: an object's header
    u64          *marks;        // pending bits, then every live granule
    u32          *counts;       // per marks word: live granules before it;
                                //   while marking, the spill list's links
    u32          *stack;        // header granules, behind the finger
    i64           ng, nw;       // granules and bitmap words in use
    i64           finger;       // the pass's granule, or past them all
    u32           spill;        // the words with pending bits behind the
                                //   finger's: the last one's index + 1, or
                                //   0, as counts has the next for each
    i32           sp;
    i32           mode;         // GW_*
    b32           exn;          // a joint mark: GK_EXN fields too
    b32           payloads;     // exception payloads are roots
    b32           minor;        // the young part, from the remembered set
    b32           bad;          // GW_VERIFY: a violation seen
    b32           inold;        // GW_VERIFY: scanning an old object whose
                                //   young fields the buffer must name
    i32           nsorted;      // GW_VERIFY: the buffer, sorted in the
                                //   scratch (gcverifyold)
    i64           work;         // objects, fields, bitmap words, moves
    i64           roots;        // root words, in Wasm terms (§11.8)
    b32           met;          // gcvisit marked a word of the part
    i64           walked;       // what else is gone through to find
                                //   them (gcvisitroots): work, but no
                                //   part of the threshold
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

// Stress mode (swashm_Test.gcstress, §11.8), a collection at every
// allocation: 0 none; 1 a major one, or a minor where gcstressmajor saves
// time; 2 a minor one; 3 as 2, with a store buffer of no entries, so
// every barrier overflows. Other values are 1.
enum : i32 { GS_NONE, GS_MAJOR, GS_MINOR, GS_OVERFLOW };

static i32 gcstressmode()
{
    #ifdef SWASHM_TEST
    i32 m = testhooks.gcstress;
    return m>=GS_NONE && m<=GS_OVERFLOW ? m : GS_MAJOR;
    #else
    return GS_NONE;
    #endif
}

static b32 gcstressed()
{
    return gcstressmode() != GS_NONE;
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

// The cage bytes one bitmap word covers, which cost gcreserve 20 bytes:
// a start and a mark word and a u32 prefix count.
enum : u64 { GC_UNIT = 64*(u64)GC_GRAIN };

// The largest claim, a multiple of 8, that leaves the region's front
// where it is, or 0 if none: L + gcreserve(L) <= top - beg.
static u64 gcroomfor(u64 avail)
{
    u64 fixed = 4*(u64)GC_STACK;
    if (avail <= fixed) {
        return 0;
    }
    u64 a = avail - fixed;
    u64 q = a / (GC_UNIT + 20);     // whole units with their reserve
    u64 r = a - (GC_UNIT + 20)*q;
    u64 l = GC_UNIT*q;
    if (r > 20) {
        u64 more = r - 20;
        l += more<GC_UNIT-1 ? more : GC_UNIT-1;
    }
    return l & ~(u64)7;
}

// Does a gcalloc hook hold the cage? Then its block, not the region,
// is below the claim's reserve, and the region's end stays put.
static b32 gchooked(swashm_Store *s)
{
    return !!s->gc.block;
}

// The lowest address the cage and its reserve may reach.
static byte *gcfloor(swashm_Store *s)
{
    return gchooked(s) ? s->gc.block : s->region.beg;
}

static u64 gcroom(swashm_Store *s)
{
    GcHeap *g     = &s->gc;
    u64     avail = (u64)((byte *)g->view.top - gcfloor(s));
    u64     room  = gcroomfor(avail);
    u64     cap   = gccap(g);
    return room<cap ? room : cap;
}

// A hooked cage's bytes from its block's end that a claim needs
// committed: the slack above top, the claim, and its reserve.
static u64 gcneed(GcHeap *g, u64 claim)
{
    u64 slack = (u64)(g->block + g->blocklen - (byte *)g->view.top);
    return slack + claim + gcreserve(claim);
}

// The room within a hooked cage's committed bytes, where a claim needs
// no hook call and so cannot fail.
static u64 gccommitroom(swashm_Store *s)
{
    GcHeap *g     = &s->gc;
    u64     slack = (u64)(g->block + g->blocklen - (byte *)g->view.top);
    u64     room  = g->committed>slack ? gcroomfor(g->committed-slack) : 0;
    u64     cap   = gccap(g);
    return room<cap ? room : cap;
}

// Commit a hooked cage's block to cover claim, in 64 KiB steps, or 0
// when the hook refuses, nothing changed.
static b32 gccommit(swashm_Store *s, u64 claim)
{
    GcHeap *g    = &s->gc;
    u64     need = gcneed(g, claim);
    if (need <= g->committed) {
        return 1;
    }
    u64 want = (need + 0xffff) & ~(u64)0xffff;
    want = want<g->blocklen ? want : g->blocklen;
    if (need>want || failpoint() ||
        !gchookcall(s, g->block, (iz)g->committed, (iz)want,
                    (iz)g->blocklen)) {
        return 0;
    }
    g->committed = want;
    return 1;
}

static void gcpoison(swashm_Store *s, b32 on)
{
    #ifdef SWASHM_ASAN
    GcHeap *g   = &s->gc;
    u8     *top = g->view.top;
    if (gccaged(g)) {
        byte *lo = gcclaimend(top, g->claim);
        uz    n  = (uz)((byte *)top - (uz)g->claim - lo);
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

// Move the claim, which the caller checked against gcroom, and the
// region's end with it, and the bump stop to limit, ext <= limit <=
// claim. No back borrow may be open: the end must be the old claim's.
// The claim is 8-aligned, as top is, so that the reserve's bitmaps
// below it are (GC_GRAIN may be 4); gcroom's room is 8-aligned too. A
// hooked cage's region stays put, and its block is committed for the
// claim first: 0 when the hook refuses, nothing changed (a claim within
// gccommitroom can't fail).
static b32 gcclaim(swashm_Store *s, u64 claim, u64 limit)
{
    GcHeap *g   = &s->gc;
    u8     *top = g->view.top;
    b32     hk  = gchooked(s);
    affirm(hk || s->region.end==gcclaimend(top, g->claim));
    affirm(limit>=g->view.ext && limit<=claim);
    affirm(limit%GC_GRAIN==0 && claim%8==0);
    if (hk && !gccommit(s, claim)) {
        return 0;
    }
    gcpoison(s, 0);
    g->view.limit = limit;
    g->claim      = claim;
    if (!hk) {
        s->region.end = gcclaimend(top, claim);
        affirm(s->region.beg <= s->region.end);
    }
    gcpoison(s, 1);
    return 1;
}

// The old generation's extent at which a major collection runs, T.
static u64 gctrigger(GcHeap *g)
{
    u64 t = g->threshold ? g->threshold : (u64)GC_MINTHRESH;
    return GC_PAD + g->live + t;
}

// The nursery's bytes, Y.
static u64 gcyoungbytes(GcHeap *g)
{
    return g->young ? g->young : gcyoungof(0);
}

// The claim and the bump stop recomputed (§11.8's triggers) for size
// more bytes: the claim min(T + Y, the room, the cap), the limit min(old
// + Y, the claim), each at least ext + size when that fits the room. 0
// when it does not, the claim and limit then at least ext. Stress mode
// sets both to exactly ext + size (ext when it does not fit).
static b32 gclimitsin(swashm_Store *s, u64 size, u64 room, b32 *fits);

// A hooked cage whose hook refuses to commit the usual claim tries the
// least claim that fits size, then what it has committed, which needs no
// hook call and so cannot fail.
static b32 gclimits(swashm_Store *s, u64 size)
{
    b32 fits = 0;
    if (!gclimitsin(s, size, gcroom(s), &fits)) {
        u64 need = s->gc.view.ext + size;       // size <= GC_MAXEXT if fits
        u64 least = (need + 7) & ~(u64)7;
        if (!fits || least>gcroom(s) || !gclimitsin(s, size, least, &fits)) {
            b32 ok = gclimitsin(s, size, gccommitroom(s), &fits);
            affirm(ok);
        }
    }
    return fits;
}

// gclimits within room: 0, nothing changed, when the hook refused.
static b32 gclimitsin(swashm_Store *s, u64 size, u64 room, b32 *out)
{
    GcHeap *g    = &s->gc;
    u64     ext  = g->view.ext;
    u64     need = ext + size;          // size <= GC_MAXEXT: no wrap
    b32     fits = size<=GC_MAXEXT && need<=room;
    u64     claim, limit;
    *out = fits;
    if (gcstressed()) {
        claim = limit = fits ? need : ext;
        claim = (claim + 7) & ~(u64)7;  // within room, 8-aligned
    } else {
        u64 y = gcyoungbytes(g);
        claim = gctrigger(g) + y;       // below 2^35 + 2^32
        claim = claim<room ? claim : room;
        claim = claim>ext  ? claim : ext;
        claim = fits && claim<need ? need : claim;
        claim = (claim + 7) & ~(u64)7;  // within room, 8-aligned
        limit = g->view.old + y;
        limit = limit<claim ? limit : claim;
        limit = limit>ext   ? limit : ext;
        limit = fits && limit<need ? need : limit;
    }
    return gcclaim(s, claim, limit);
}

// Make a hooked cage: reserve its block from the gcalloc hook, gcmax
// and its reserve, and commit the pad's claim at the block's end. 0 when
// the hook refuses or the block exceeds the address space.
static b32 gcinithooked(swashm_Store *s)
{
    GcHeap *g     = &s->gc;
    u64     cap   = gccap(g);
    u64     len   = cap + gcreserve(cap) + 8;
    u64     first = 8 + GC_PAD + gcreserve(GC_PAD);
    first = (first + 0xffff) & ~(u64)0xffff;
    first = first<len ? first : len;
    if (len>(u64)((uz)-1>>1) || failpoint()) {
        return 0;
    }
    byte *b = (byte *)gchookcall(s, 0, 0, (iz)first, (iz)len);
    if (!b) {
        return 0;
    }
    #ifdef SWASHM_ASAN
    __asan_unpoison_memory_region(b, (uz)len);  // a block a hook reuses
    #endif
    u8 *top = (u8 *)((uptr)(b + (uz)len) & ~(uptr)7);
    xset(top - GC_PAD, 0, GC_PAD);
    g->block      = b;
    g->blocklen   = len;
    g->committed  = first;
    g->view.top   = top;
    g->view.ext   = GC_PAD;
    g->view.limit = GC_PAD;
    g->view.old   = GC_PAD;
    g->claim      = GC_PAD;
    g->threshold  = GC_MINTHRESH;
    gcpoison(s, 1);
    return 1;
}

static b32 gcinit(swashm_Store *s)
{
    GcHeap *g = &s->gc;
    if (gccaged(g)) {
        return 1;
    } else if (s->conf.gcalloc) {
        return gcinithooked(s);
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
    g->view.old   = GC_PAD;
    g->claim      = GC_PAD;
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
    if (!(info & GR_START) || depth>SWASHM_MAXSUBDEPTH || at>=ntab ||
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

// b rounded up to GC_GRAIN.
static u64 gcround(u64 b)
{
    return (b + GC_GRAIN - 1) & ~(u64)(GC_GRAIN - 1);
}

// Is w a word that names an object in the cage now (§11.8's
// candidates)? Nonzero, below 2^32, 0 mod GC_GRAIN, a header at top - w
// that names a record start, and a size, overflow-checked, that fits
// between the pad and w. An array's length is read only once its
// record says array, and only counts when its GC_ARRAYHEADER fits.
static b32 gcobject(GcHeap *g, u64 w, GcObj *o)
{
    if (!w || w>0xffffffffu || w%GC_GRAIN || w<=(u64)GC_PAD ||
        w>g->view.ext) {
        return 0;
    }
    u8  *p    = g->view.top - (uz)w;
    u32 type  = gcload32(p);
    GcObj c   = {};
    if (!gcrecord(g, type & GC_TYPEMASK, &c.rec)) {
        return 0;
    }
    u64 b = c.rec.size;
    if (c.rec.kind == GR_ARRAY) {
        c.len = gcload32(p + 4);            // in the cage: w > GC_PAD
        b = GC_ARRAYHEADER + (u64)c.len*c.rec.size;     // below 2^65:
    }                                                   //   no wrap
    b = gcround(b);
    if (b<GC_GRAIN || b>w-GC_PAD) {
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
        b = GC_ARRAYHEADER + (u64)o->len*o->rec.size;
    }
    o->b = gcround(b);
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

// The header granule of an object of word w in m, w > m->lo.
static i64 gcgranule(GcMark *m, u64 w)
{
    return (i64)((w - m->lo)/GC_GRAIN) - 1;
}

// Could w be an object's word in m's part of the cage (lo, ext]? Such a
// word isn't null, and has no bits past ext's 32.
static b32 gcinpart(GcMark *m, u64 w)
{
    return w>m->lo && w<=m->ext && !(w%GC_GRAIN);
}

static b32 gcbit(u64 *bits, i64 i)
{
    return (b32)(bits[i>>6]>>(i & 63) & 1);
}

// The header granule of w if w could name an object and its start bit
// is set, else -1: the words a collection marked, so the ones rewritten.
static i64 gcmarked(GcMark *m, u64 w)
{
    if (!gcinpart(m, w)) {
        return -1;
    }
    i64 h = gcgranule(m, w);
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
    u64 n     = (u64)m->counts[h>>6] + (u64)__builtin_popcountll(below);
    return m->lo + GC_GRAIN*n;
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

// The store buffer's entry i, and the minor's scratch word i after it.
static u8 *gcsbentry(GcHeap *g, i32 i)
{
    return g->view.top - GC_PAD + 4*(uz)i;
}

static u8 *gcsbscratch(GcHeap *g, i32 i)
{
    return gcsbentry(g, GC_SBCAP + i);
}

// Is entry in the sorted buffer?
static b32 gclogged(GcMark *m, u32 entry)
{
    i32 lo = 0, hi = m->nsorted;
    while (lo < hi) {
        i32 mid = lo + (hi - lo)/2;
        if (gcload32(gcsbscratch(m->g, mid)) < entry) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo<m->nsorted && gcload32(gcsbscratch(m->g, lo))==entry;
}

// Is w a young object's word, by the verifier's starts?
static b32 gcyoungobj(GcMark *m, u64 w)
{
    return w>m->g->view.old && gcmarked(m, w)>=0;
}


// Marking

// Set up m over s's reserve for the cage's part (lo, ext], lo GC_PAD
// or old; the reserve unpoisoned, nothing cleared.
static void gcmarkinit(GcMark *m, swashm_Store *s, i32 mode, u64 lo)
{
    GcHeap *g = &s->gc;
    *m = GcMark{};
    m->s      = s;
    m->g      = g;
    m->top    = g->view.top;
    m->ext    = g->view.ext;
    m->lo     = lo;
    m->mode   = mode;
    m->finger = -1;
    u64 claim = g->claim;           // the reserve is the claim's
    u64 wc    = (claim + GC_UNIT - 1)/GC_UNIT;
    m->starts = (u64 *)(void *)(m->top - (uz)claim) - wc;
    m->marks  = m->starts - wc;
    m->counts = (u32 *)(void *)m->marks - wc;
    m->stack  = m->counts - GC_STACK;
    affirm((byte *)m->stack==s->region.end || gchooked(s));
    affirm(lo>=(u64)GC_PAD && lo<=m->ext && lo%GC_GRAIN==0);
    m->ng = (i64)((m->ext - lo)/GC_GRAIN);
    m->nw = (m->ng + 63)>>6;
    affirm((u64)m->nw <= wc);
    gcpoison(s, 0);
}

// The mark stack's entries. The heaps that tests make seldom fill even 4,
// so in the stress modes every other collection has none, and spills all
// that it would push. That mustn't change what is live or what it costs.
static i32 gcstackcap(GcMark *m)
{
    return !gcstressed() ? GC_STACK : m->g->ncollect&1 ? 0 : 4;
}

static void gcclear(GcMark *m)
{
    xset(m->starts, 0, (iz)m->nw*(iz)sizeof(u64));
    xset(m->marks, 0, (iz)m->nw*(iz)sizeof(u64));
    m->work += m->nw;
}

// Mark the object w names, if any, once: its start bit, then, if it has
// fields to follow, a pending bit ahead of the finger, else a push, or a
// pending bit when the stack is full. That one's word goes on the spill
// list, unless it is there, having such a bit already, or is the word
// that the pass is at, which it reads until no bit is left.
// A minor's object must lie wholly in the young part, so that its
// granules are the bitmaps' (a forged one may straddle old).
static void gcmarkword(GcMark *m, u64 w)
{
    if (!gcinpart(m, w)) {
        return;
    }
    i64 h   = gcgranule(m, w);
    u64 bit = (u64)1<<(h & 63);
    GcObj o;
    if (m->starts[h>>6]&bit || !gcobject(m->g, w, &o) || o.b>w-m->lo) {
        return;
    }
    m->starts[h>>6] |= bit;
    m->work++;
    if (!gctraces(&o, m->exn)) {
        return;
    } else if (h > m->finger) {
        m->marks[h>>6] |= bit;
    } else if (m->sp < gcstackcap(m)) {
        m->stack[m->sp++] = (u32)h;
    } else {
        i64 i = h >> 6;
        if (!m->marks[i] && i!=m->finger>>6) {
            m->counts[i] = m->spill;
            m->spill     = (u32)i + 1;
        }
        m->marks[i] |= bit;
    }
}

// The traced field of o at off, by MODE: marked (GW_MARK), rewritten
// (GW_UPDATE) or checked (GW_VERIFY). It is used only when it lies within
// the object, and an exnref only for a joint mark. gcinpart comes first,
// though a mark and gcforward repeat it, so that a null costs no call.
template<i32 MODE>
static void gcfield(GcMark *m, GcObj *o, u64 off, u32 kind)
{
    u8 *p    = o->p + off;
    u64 size = kind==GK_ANY ? 4 : 8;
    if (off+size > o->b) {
        return;
    } else if (kind!=GK_ANY && kind!=GK_EXTERN) {
        if (MODE==GW_MARK && kind==GK_EXN && m->exn) {
            exnmarkword(m->s, gcload64(p));
        }
        return;
    }
    u64 w = size==4 ? gcload32(p) : gcload64(p);
    if (MODE == GW_VERIFY) {
        m->bad |= !gcvalid(m, w);
        if (m->inold && gcyoungobj(m, w)) {         // the barrier's
            u32 ext = size==8 ? GC_SBEXTERN : 0;
            m->bad |= !gclogged(m, (u32)(o->w - off) | ext);
        }
    } else if (!gcinpart(m, w)) {
    } else if (MODE == GW_MARK) {
        gcmarkword(m, w);
    } else if (u64 nw = gcforward(m, w); nw == w) {
    } else if (size == 4) {
        gcstore32(p, (u32)nw);
    } else {
        gcstore64(p, nw);
    }
}

// The traced fields of o. A mark has to go past those that it leaves, so
// each is work, but an array of another kind has none.
template<i32 MODE>
static void gcscan(GcMark *m, GcObj *o)
{
    if (o->rec.kind != GR_ARRAY) {
        m->work += o->rec.ntraced;
        for (u32 i = 0; i < o->rec.ntraced; i++) {
            STEPS(1);
            u32 f = o->rec.traced[i];
            gcfield<MODE>(m, o, f>>4, f&15);
        }
    } else if (gctraces(o, m->exn)) {
        u32 kind = o->rec.count;
        m->work += o->len;
        for (u32 i = 0; i < o->len; i++) {
            STEPS(1);
            gcfield<MODE>(m, o, GC_ARRAYHEADER + (u64)i*gksizes[kind], kind);
        }
    }
}

// Trace the object whose header is granule h (marked, so a candidate:
// gcobjectt).
template<i32 MODE>
static void gctraceat(GcMark *m, i64 h)
{
    GcObj o;
    gcobjectt(m->g, m->lo + GC_GRAIN*(u64)(h + 1), &o);
    gcscan<MODE>(m, &o);
}

// The same, then what that pushes, until the stack is empty.
static void gctracefrom(GcMark *m, i64 h)
{
    gctraceat<GW_MARK>(m, h);
    while (m->sp) {
        STEPS(1);
        gctraceat<GW_MARK>(m, m->stack[--m->sp]);
    }
}

// Trace all that is marked: a pass over the pending bits, the finger at
// each, then the words on the spill list, until none is left. A word is
// listed for a bit that it didn't have, and each bit is one object, never
// marked again, so the list adds no more than the objects do. And no
// work: what a collection costs mustn't depend on how full the stack got.
static void gctrace(GcMark *m)
{
    for (i64 i = 0; i < m->nw; i++) {
        STEPS(1);
        m->work++;
        for (u64 bits; (bits = m->marks[i]);) {
            STEPS(1);
            i64 h = i*64 + __builtin_ctzll(bits);
            m->marks[i] = bits & (bits - 1);
            m->finger   = h;
            gctracefrom(m, h);
        }
    }
    m->finger = 64*m->nw;               // past the last word, all behind it
    while (m->spill) {
        STEPS(1);
        i64 i    = (i64)m->spill - 1;
        u64 bits = m->marks[i];
        m->spill    = m->counts[i];
        m->marks[i] = 0;                // off the list: it may come back
        for (; bits; bits &= bits - 1) {
            STEPS(1);
            gctracefrom(m, i*64 + __builtin_ctzll(bits));
        }
    }
}


// Roots

static void gcvisit(GcMark *m, u64 *p)
{
    switch (m->mode) {
    case GW_MARK:
        if (gcinpart(m, *p)) {
            m->met = 1;
            gcmarkword(m, *p);
        }
        break;
    case GW_UPDATE: *p = gcforward(m, *p);        break;
    case GW_VERIFY: m->bad |= !gcvalid(m, *p);    break;
    }
}

// Is value i of t traced? The verifier's own answer, from the kind of
// the type that the registry's form names, so that a fault in cvs or
// cvgctraced can't hide the words it makes the collectors skip.
static b32 gcverifytraced(swashm_Store *s, CanonType *t, i32 i)
{
    u64 cv = t->vals[i];
    u64 at = cv >> CV_INDEX;
    switch (cv & 0xff) {
    case HT_EXN:
    case HT_ANY:
    case HT_EQ:
    case HT_STRUCT:
    case HT_ARRAY:
    case HT_EXTERN:
        return 1;
    case VT_CONCRETE:
        return (cv & CV_REC ? t->group + at : s->byid[at])->kind != DT_FUNC;
    }
    return 0;
}

// The traced values in slots among t's n values from first on: its
// parameters, or its results.
static void gcvisitvals(GcMark *m, CanonType *t, i32 first, i32 n, u64 *slots)
{
    for (i32 i = first, k = 0; i < first+n; i++) {
        STEPS(1);
        u64 cv = t->cvs[i];
        if (m->mode==GW_VERIFY ? gcverifytraced(m->s, t, i)
                               : cvgctraced(m->s, cv)) {
            gcvisit(m, slots + k);
            m->roots++;
        }
        k += (cv & 0xff)==VT_V128 ? 2 : 1;
    }
}

// The traced ones by pattern pat of n slots of a frame.
static void gcvisitslots(GcMark *m, swashm_Module *mod, i32 pat, u64 *slots,
                         i32 n)
{
    for (i32 j = 0; (j = patnext(mod, pat, j, n)) < n; j++) {
        STEPS(1);
        gcvisit(m, slots + j);
    }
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
        STEPS(1);
        RefSpan r = c->reflocals[i];
        gcvisitslots(m, mod, cg->spanpats[i], fp + r.slot,
                     clipped(fp + r.slot, r.n, clip));
    }
    RefMap *map = c->nrefmaps ? refmapat(c, cell) : 0;
    for (i32 n = map ? map->top : -1; n >= 0; n = c->refnodes[n].up) {
        STEPS(1);
        RefNode *r = c->refnodes + n;
        gcvisitslots(m, mod, cg->nodepats[n], fp + r->slot,
                     clipped(fp + r->slot, r->n, clip));
    }
    i64 w = cg->nlocals + (map ? cg->mapwasm[map - c->refmaps] : 0);
    m->roots += w>k ? w-k : 0;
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
// made in a store with no GC object, so hold none. A copy without a
// traced value isn't gone through, and another's untraced values count
// in m->walked, but not an ENTER activation's: that call is the host's,
// and its work would tell a program's fuel who called it. Callers at
// their return cells wait on a callee whose frame starts at the call's
// base, their callee's fp, k its traced results by the callee's type.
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
        if (t->pslots && r->top==plain+t->pslots &&
            (t->ptraced || m->mode==GW_VERIFY)) {
            gcvisitvals(m, t, 0, t->nparams, r->top - t->pslots);
            m->walked += ip==y->stub ? 0 : t->nparams;
        }
        k = t->ptraced;
    }
    if (ip == y->stub) {
        if (!inprog && r->target) {
            CanonType *t = r->target->type;
            gcvisitvals(m, t, 0, t->nparams, fp);
        }
        return;
    }
    clip = inprog ? fp + ip[1].r.d : 0;
    for (;;) {
        STEPS(1);
        i32 at = (i32)(rec - y->recs);
        if (m->mode==GW_UPDATE && at<y->gcdeep) {
            return;                     // nothing to rewrite from here down
        }
        m->met  = 0;
        Code *c = inst ? codeat(inst->module, ip) : 0;
        if (c) {
            gcvisitframe(m, inst->module, c, fp, (i32)(ip - c->ir), clip, k);
        }
        if (m->mode==GW_MARK && m->met && at<y->gcdeep) {
            y->gcdeep = at;
        }
        m->walked += GC_WORKFUEL;       // this frame, whatever it holds
        if (rec <= y->recs) {
            return;
        }
        rec--;
        if (rec->ret == y->stub+2) {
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

// The slot store buffer entry e names, or 0 for none (§11.8: entries
// are untrusted): a slot word sw = e & ~3, 0 mod 4, the slot wholly in
// the old part, GC_PAD + its size <= sw <= old.
static u8 *gcsbslot(GcHeap *g, u32 e)
{
    u64 sw   = e & ~(u64)3;
    u64 size = e&GC_SBEXTERN ? 8 : 4;
    if (sw<GC_PAD+size || sw>g->view.old) {
        return 0;
    }
    return g->view.top - (uz)sw;
}

// The store buffer's slots as a minor's roots, one work unit per entry
// in each pass. The update is two-phase, since the buffer may name a
// slot twice and forwarding is not idempotent: each entry's new word,
// from its slot's original contents, goes to the scratch (0 to leave
// the slot), then the nonzero ones are written and the scratch zeroed.
static void gcvisitbuffer(GcMark *m)
{
    GcHeap *g = m->g;
    i32     n = g->nsb;
    for (i32 i = 0; i < n; i++) {
        STEPS(1);
        u32 e = gcload32(gcsbentry(g, i));
        u8 *p = gcsbslot(g, e);
        u64 v = !p ? 0 : e&GC_SBEXTERN ? gcload64(p) : gcload32(p);
        switch (m->mode) {
        case GW_MARK:
            gcmarkword(m, v);
            break;
        case GW_UPDATE: {
            u64 nv = gcforward(m, v);
            gcstore32(gcsbscratch(g, i), nv==v ? 0 : (u32)nv);
        } break;
        }
    }
    m->work += n;
    if (m->mode != GW_UPDATE) {
        return;
    }
    for (i32 i = 0; i < n; i++) {
        STEPS(1);
        u32 nv = gcload32(gcsbscratch(g, i));
        if (nv) {
            u32 e = gcload32(gcsbentry(g, i));
            u8 *p = gcsbslot(g, e);
            if (e & GC_SBEXTERN) {
                gcstore64(p, nv);
            } else {
                gcstore32(p, nv);
            }
            gcstore32(gcsbscratch(g, i), 0);
        }
    }
}

// With sbover, instead of the buffer, every old object's traced fields:
// a walk of [old, GC_PAD) by headers, stopping at the first non-object
// (a corrupt heap). One work unit per object, gcscan's per field.
static void gcvisitold(GcMark *m)
{
    GcObj o;
    for (u64 w = m->g->view.old; w>(u64)GC_PAD && gcobject(m->g, w, &o);) {
        STEPS(1);
        m->work++;
        if (m->mode == GW_MARK) {
            gcscan<GW_MARK>(m, &o);
        } else {
            gcscan<GW_UPDATE>(m, &o);
        }
        w -= o.b;
    }
}

// Every root of s, by m's mode: every exec's frames, the host's roots,
// traced globals and tables, eager segments, and with m->payloads every
// allocated exception's traced payload slots, counting root words in
// m->roots, and in m->walked the rest of the walk, which programs could
// otherwise make long for nothing: GC_WORKFUEL per frame, and 1 for each
// exec, table, segment (empty or dropped, too), slot of the exception
// heap, payload value and parameter of a host call in progress. The
// activations have no count: one of Wasm has a frame, and the others are
// calls that the host makes, in progress, within its
// swashm_Config.reentry, or stopped before a first frame, one to an exec.
// So nobody pays for the untraced parameters of those (§9.5). A minor's
// (m->minor) are the frames and the host's roots,
// then the remembered set alone: the remembered globals and tables, the
// spans since the last collection, the payloads when exnyoung (the
// caller's m->payloads), and the store buffer, or with sbover the old
// objects. A running exec whose registers hold a host function as the
// target is inside it: the collecting exec runs Wasm, whose target is
// its activation's Wasm function, and an outer activation is always at
// a host call.
static void gcvisitroots(GcMark *m)
{
    swashm_Store *s = m->s;
    GcHeap       *g = m->g;
    i64           w = 0;
    for (swashm_Exec *y = s->execs; y; y = y->next) {
        STEPS(1);
        m->walked++;
        if (y->state == EXEC_IDLE) {
            continue;
        }
        if (m->mode == GW_MARK) {
            y->gcdeep = 0x7fffffff;
        }
        b32 inprog = y->state==EXEC_RUNNING && y->r.target &&
                     y->r.target->host;
        gcvisitregs(m, y, &y->r, inprog);
        for (i32 d = 0; d < y->depth-1; d++) {
            STEPS(1);
            gcvisitregs(m, y, &y->acts[d].outer, 1);
        }
    }
    for (i32 i = 0; i < g->nroots; i++) {
        STEPS(1);
        gcvisit(m, g->roots + i);
    }
    w += g->nroots;
    swashm_Global **globals  = m->minor ? g->remglobals  : g->globals;
    i32             nglobals = m->minor ? g->nremglobals : g->nglobals;
    for (i32 i = 0; i < nglobals; i++) {
        STEPS(1);
        gcvisit(m, globals[i]->val);
    }
    w += nglobals;
    swashm_Table **tables  = m->minor ? g->remtables  : g->tables;
    i32            ntables = m->minor ? g->nremtables : g->ntables;
    for (i32 i = 0; i < ntables; i++) {
        STEPS(1);
        swashm_Table *t = tables[i];
        for (u64 e = 0; e < t->size; e++) {
            STEPS(1);
            gcvisit(m, t->elems + e);
        }
        w += (i64)t->size;
    }
    m->walked += ntables;
    for (i32 i = m->minor ? g->youngspans : 0; i < g->nspans; i++) {
        STEPS(1);
        m->walked++;
        GcSpan *sp = g->spans + i;
        i64     n  = sp->n;
        if (sp->dropped && sp->dropped[sp->seg>>3]>>(sp->seg&7) & 1) {
            n = 0;                      // elem.drop'd: unrooted
        }
        for (i64 k = 0; k < n; k++) {
            STEPS(1);
            gcvisit(m, sp->words + k);
        }
        w += n;
    }
    if (m->payloads) {
        ExnHeap *h = &s->exns;
        for (i32 i = 0; i < h->nslots; i++) {
            STEPS(1);
            Exn *o = h->slots[i].obj;
            if (o) {
                CanonType *t = o->tag->type;
                gcvisitvals(m, t, 0, t->nparams, exnpayload(o));
                m->walked += t->nparams;
            }
        }
        m->walked += h->nslots;
    }
    if (m->minor && g->sbover) {
        gcvisitold(m);
    } else if (m->minor) {
        gcvisitbuffer(m);
    }
    m->roots += w;
}


// Collection

// Every granule of each marked object, then the prefix counts. Returns
// the live granules.
static i64 gcexpand(GcMark *m)
{
    for (i64 i = 0; i < m->nw; i++) {
        STEPS(1);
        m->work++;
        for (u64 bits = m->starts[i]; bits; bits &= bits - 1) {
            STEPS(1);
            i64   h = i*64 + __builtin_ctzll(bits);
            GcObj o;
            gcobjectt(m->g, m->lo + GC_GRAIN*(u64)(h + 1), &o);
            i64 lo = h + 1 - (i64)(o.b/GC_GRAIN);
            for (i64 j = lo>>6; j <= h>>6; j++) {
                STEPS(1);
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
        STEPS(1);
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
        STEPS(1);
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
        STEPS(1);
        i64 e = gcfind(m, m->marks, a, 0);
        for (i64 h = gcfind(m, m->starts, a, 1); h < e;
             h = gcfind(m, m->starts, h+1, 1)) {
            STEPS(1);
            gctraceat<GW_UPDATE>(m, h);
        }
        m->work++;
        if (kept != (u64)a) {
            u8 *base = m->top - (uz)m->lo;
            u8 *src  = base - (uz)(GC_GRAIN*e);
            u8 *dst  = base - (uz)(GC_GRAIN*(kept + (u64)(e - a)));
            xmov(dst, src, (iz)(GC_GRAIN*(e - a)));
            m->work += e - a;
        }
        kept += (u64)(e - a);
        a = gcfind(m, m->marks, e, 1);
    }
}

static b32 gcverifyheap(swashm_Store *s);
static b32 gcverifyyoung(swashm_Store *s, u64 lo);

// Empty the remembered set (§11.8): every collection's settle step,
// once old == ext.
static void gcforget(GcHeap *g)
{
    for (i32 i = 0; i < g->nremglobals; i++) {
        STEPS(1);
        g->remglobals[i]->remembered = 0;
    }
    for (i32 i = 0; i < g->nremtables; i++) {
        STEPS(1);
        g->remtables[i]->flags &= ~TABLE_REMEMBERED;
    }
    g->nremglobals = 0;
    g->nremtables  = 0;
    g->nsb         = 0;
    g->sbover      = 0;
    g->youngspans  = g->nspans;
    g->exnyoung    = 0;
}

// Is s as every collection leaves it: nothing young, nothing
// remembered? For stress mode, with a verifier.
static b32 gcsettled(swashm_Store *s)
{
    GcHeap *g = &s->gc;
    return g->view.old==g->view.ext && !g->nsb && !g->sbover &&
           !g->nremglobals && !g->nremtables && g->youngspans==g->nspans &&
           !g->exnyoung;
}

// Stress mode's verification around a minor (§11.8). The whole heap's
// (gcverifyheap) before and after every minor made stress mode 2,
// whose minors promote garbage up to the major trigger, quadratic in
// the old generation (gate v1's fuzz_gc timeouts). So a minor checks
// the view, the lists and the young part's headers every time
// (gcverifyyoung), and the whole heap, the barrier's invariant
// included, when its number is a multiple of one per GC_STRESSWALK
// bytes of extent: about GC_STRESSWALK bytes of whole-heap walk per
// minor on average, at every minor while the cage holds less.
enum : u64 { GC_STRESSWALK = 1024 };

static b32 gcstressfull(GcHeap *g)
{
    u64 k = 1 + (g->view.ext - GC_PAD)/GC_STRESSWALK;
    return (u64)g->nminor%k == 0;
}

// Stress mode 1's choice (§11.8): does this allocation run a major, or a
// minor? A major goes through all that is live, so with one at every
// allocation a script takes time in the square of what it builds. What
// they have cost so far is stresskept, the objects that the store's
// majors kept. Until that passes GC_STRESSKEPT, as it never does in a
// short script, every allocation runs one. Each collection pays for
// GC_STRESSEACH objects more, so from then on, with n live, about one
// allocation in n/GC_STRESSEACH does, and every one while n is less. But
// a minor frees and moves only the newest objects, so it can miss a wrong
// map that a major shows. The first allocation from each cell, for each
// cell that its caller waits at, runs a major all the same, while
// stresscells has room.
enum : i64 { GC_STRESSKEPT = 4<<20, GC_STRESSEACH = 128 };

#ifdef SWASHM_TEST
static b32 gcstressmajor(swashm_Exec *x)
{
    GcHeap *g = &x->store->gc;
    if (g->stresskept <= GC_STRESSKEPT + GC_STRESSEACH*g->ncollect) {
        return 1;
    }
    Cell *ip  = x->r.ip;
    Cell *ret = x->r.rec>x->recs ? x->r.rec[-1].ret : 0;
    for (iz i = 0; i < countof(g->stresscells); i++) {
        Cell **pair = g->stresscells[i];
        if (!pair[0]) {
            pair[0] = ip;
            pair[1] = ret;
            return 1;
        } else if (pair[0]==ip && pair[1]==ret) {
            return 0;
        }
    }
    return 0;
}
#else
static b32 gcstressmajor(swashm_Exec *)
{
    return 0;
}
#endif

// A whole collection from the exact roots, the major (M11's). Returns
// its work.
static i64 gcrun(swashm_Store *s)
{
    GcHeap *g = &s->gc;
    if (!gccaged(g)) {
        return 0;
    }
    if (gcstressed()) {
        STEPMARK(steps);
        harden(gcverifyheap(s));
        STEPMOVE(steps, host);
    }
    GcMark m;
    gcmarkinit(&m, s, GW_MARK, GC_PAD);
    m.payloads = 1;
    gcclear(&m);
    gcvisitroots(&m);
    i64 rootwords = m.roots;
    i64 rootwork  = m.roots + m.walked;
    gctrace(&m);
    #ifdef SWASHM_TEST
    for (i64 i = 0; i < m.nw; i++) {
        g->stresskept += __builtin_popcountll(m.starts[i]);
    }
    #endif
    i64 live = gcexpand(&m);
    m.mode = GW_UPDATE;
    gcvisitroots(&m);
    gcslide(&m);

    u64 kept      = GC_GRAIN*(u64)live;
    u64 floor     = GC_ROOTWORDS*(u64)rootwords;
    g->view.ext   = GC_PAD + kept;
    g->view.old   = g->view.ext;        // nothing young (M12)
    g->live       = kept;
    g->threshold  = kept>(u64)GC_MINTHRESH ? kept : (u64)GC_MINTHRESH;
    g->threshold  = g->threshold>floor ? g->threshold : floor;
    g->ncollect++;
    gcforget(g);
    gcpoison(s, 1);
    gclimits(s, 0);
    if (gcstressed()) {
        STEPMARK(steps);
        harden(gcsettled(s) && gcverifyheap(s));
        STEPMOVE(steps, host);
    }
    return m.work + rootwork;
}

static i64 gccollect(swashm_Store *s)
{
    return gcrun(s);
}

// A minor collection (§11.8): the young part (old, ext] marked from the
// frames, the host's roots and the remembered set, its survivors slid
// up against old, every one of them old after. Never changes live or
// threshold. Returns its work.
static i64 gcminorrun(swashm_Store *s)
{
    GcHeap *g = &s->gc;
    if (!gccaged(g)) {
        return 0;
    }
    b32 stress = gcstressed();
    b32 full   = stress && gcstressfull(g);
    u64 lo     = g->view.old;
    if (stress) {
        STEPMARK(steps);
        harden(full ? gcverifyheap(s) : gcverifyyoung(s, lo));
        STEPMOVE(steps, host);
    }
    GcMark m;
    gcmarkinit(&m, s, GW_MARK, g->view.old);
    m.minor    = 1;
    m.payloads = g->exnyoung;
    gcclear(&m);
    gcvisitroots(&m);
    i64 rootwork = m.roots + m.walked;
    gctrace(&m);
    i64 live = gcexpand(&m);
    m.mode = GW_UPDATE;
    gcvisitroots(&m);
    gcslide(&m);

    g->view.ext = g->view.old + GC_GRAIN*(u64)live;
    g->view.old = g->view.ext;          // promotion
    g->ncollect++;
    g->nminor++;
    gcforget(g);
    gcpoison(s, 1);
    gclimits(s, 0);
    if (stress) {
        STEPMARK(steps);
        harden(gcsettled(s) && (full ? gcverifyheap(s) :
                                       gcverifyyoung(s, lo)));
        STEPMOVE(steps, host);
    }
    return m.work + rootwork;
}

static i64 gcminor(swashm_Store *s)
{
    return gcminorrun(s);
}

// The write barrier's slow path (§11.8): append entry, or overflow; at
// the soft limit or on overflow, lower the bump stop to ext in both
// copies of the view, so the next allocation runs a minor. Stress mode 3
// reads the buffer's capacity and soft limit as 0.
static void gcbarrier(swashm_Exec *x, u32 entry)
{
    GcHeap *g = &x->store->gc;
    if (!gccaged(g) || g->sbover) {
        return;                     // the walk covers it, the stop is low
    }
    b32 tiny = gcstressmode() == GS_OVERFLOW;
    i32 cap  = tiny ? 0 : GC_SBCAP;
    i32 soft = tiny ? 0 : GC_SBSOFT;
    if (g->nsb<0 || g->nsb>=cap) {
        g->sbover = 1;
        g->nsbover++;
    } else {
        gcstore32(gcsbentry(g, g->nsb++), entry);
        g->sbmax = g->nsb>g->sbmax ? g->nsb : g->sbmax;
        if (g->nsb < soft) {
            return;
        }
    }
    x->gc.limit   = x->gc.ext;
    g->view.limit = x->gc.ext;
}

// Remember a traced global or table until the next collection (§11.8),
// once, by its flag. gcroot registered it, reserving its list entry.
static void gcremember(swashm_Store *s, swashm_Global *gl, swashm_Table *t)
{
    if (!s) {
        return;                     // hand-built tables (unit tests)
    }
    GcHeap *g = &s->gc;
    if (gl && !gl->remembered && gcrooted(s, gl->type)) {
        affirm(g->nremglobals>=0 && g->nremglobals<g->capremglobals);
        g->remglobals[g->nremglobals++] = gl;
        gl->remembered = 1;
    } else if (t && !(t->flags & TABLE_REMEMBERED) && gcrooted(s, t->type)) {
        affirm(g->nremtables>=0 && g->nremtables<g->capremtables);
        g->remtables[g->nremtables++] = t;
        t->flags |= TABLE_REMEMBERED;
    }
}

// A major collection from an allocation. The payloads of exceptions
// nothing can reach are roots until an exception collection frees them,
// so one runs first if the store has any exceptions.
static i64 gcmajor(swashm_Store *s)
{
    i64 work = s->exns.allocated || s->exns.live ? collect(s) : 0;
    return work + gcrun(s);
}

// run()'s collecting exit (§11.8's triggers): a minor when anything is
// young or for a bulk op's request (size 0), a major when the old part
// passes T, or T + Y with this object, then the claim and limit; if the
// object still does not fit, a major (if none ran) and a retry. Stress
// mode 1 runs a major instead of the minor where gcstressmajor says so,
// else a minor always, as 2 and 3 do.
[[gnu::noinline]]
static i32 gcalloc(swashm_Exec *x, u64 size)
{
    swashm_Store *s = x->store;
    GcHeap       *g = &s->gc;
    gcleave(x);
    if (size>GC_MAXEXT-GC_PAD || !gcinit(s)) {     // the first: the cage
        gcenter(x);
        return SWASHM_OOM;
    }
    i32 stress = gcstressmode();
    i64 work   = 0;
    b32 major  = 0;
    if (stress==GS_MAJOR && gcstressmajor(x)) {
        work += gcmajor(s);
        major = 1;
    } else if (stress || g->view.ext>g->view.old || !size) {
        work += gcminorrun(s);
    }
    u64 t = gctrigger(g);
    if (!major && (g->view.old>t || g->view.old+size>t+gcyoungbytes(g))) {
        work += gcmajor(s);
        major = 1;
    }
    b32 ok = gclimits(s, size);
    if (!ok && !major) {
        work += gcmajor(s);
        ok    = gclimits(s, size);
    }
    STEPADD(debt, work / GC_WORKFUEL);
    x->debt += work / GC_WORKFUEL;  // the op's charge has it, or runpay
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
        b = GC_ARRAYHEADER + (u64)len*r.size;
    }
    b = gcround(b);
    u64 need = g->view.ext + b;
    if (b<GC_GRAIN || b>GC_MAXEXT-GC_PAD || failpoint()) {
        return 0;
    } else if (need > g->claim) {
        if (need>gcroom(s) || !gcclaim(s, (need + 7) & ~(u64)7, need)) {
            return 0;
        }
    } else if (need > g->view.limit) {
        g->view.limit = need;
    }
    u8 *p = g->view.top - (uz)need;
    gcstore32(p, rec);
    xset(p+4, 0, (iz)(b - 4));
    if (r.kind == GR_ARRAY) {
        gcstore32(p+4, len);
    }
    g->view.ext = need;
    return (u32)need;
}


// Root registration and the host's roots

// Room for registry entry n and its remembered list's: both arrays
// doubled at once, each into new region space, neither committed until
// both are made, so a failure changes nothing (§11.8). The list holds
// nrem entries, and its capacity is always the registry's.
template<typename T>
static b32 gcreserve2(swashm_Store *s, T **reg, i32 n, i32 *cap, T **rem,
                      i32 nrem, i32 *caprem)
{
    if (n<*cap && n<*caprem) {
        return 1;
    } else if (*cap > EXN_MAXSLOT) {
        return 0;
    }
    STEPMARK(steps);
    i32   want = exndouble(*cap);
    byte *save = s->region.beg;
    T    *q    = (T *)exntake(s, want*(i64)sizeof(T), 0);
    T    *r    = q ? (T *)exntake(s, want*(i64)sizeof(T), 0) : 0;
    if (!r) {
        s->region.beg = save;       // the first, abandoned
        return 0;
    }
    xcpy(q, *reg, n*(iz)sizeof(T));
    xcpy(r, *rem, nrem*(iz)sizeof(T));
    if (*cap) {
        abandon(*reg, (u64)*cap*sizeof(T));
    }
    if (*caprem) {
        abandon(*rem, (u64)*caprem*sizeof(T));
    }
    xset(q+n, 0, (want - n)*(iz)sizeof(T));
    xset(r+nrem, 0, (want - nrem)*(iz)sizeof(T));
    *reg    = q;
    *rem    = r;
    *cap    = want;
    *caprem = want;
    STEPMOVE(steps, grow);
    return 1;
}

// M12: the new global or table is remembered, its words possibly young.
static b32 gcroot(swashm_Store *s, swashm_Global *g, swashm_Table *t)
{
    GcHeap *h = &s->gc;
    if (g) {
        if (!gcreserve2(s, &h->globals, h->nglobals, &h->capglobals,
                        &h->remglobals, h->nremglobals, &h->capremglobals)) {
            return 0;
        }
        h->globals[h->nglobals++] = g;
    } else {
        if (!gcreserve2(s, &h->tables, h->ntables, &h->captables,
                        &h->remtables, h->nremtables, &h->capremtables)) {
            return 0;
        }
        h->tables[h->ntables++] = t;
    }
    gcremember(s, g, t);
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

// Each global and table grows two arrays: the registry and its list.
static iz gcrootbytes(swashm_Store *s, i32 ng, i32 nt, i32 ns)
{
    GcHeap *h = &s->gc;
    i64 r = 2*exngrowbytes(h->nglobals, h->capglobals, ng,
                           (iz)sizeof(swashm_Global *)) +
            2*exngrowbytes(h->ntables,  h->captables,  nt,
                           (iz)sizeof(swashm_Table *)) +
            exngrowbytes(h->nspans,   h->capspans,   ns,
                         (iz)sizeof(GcSpan));
    iz  max = (iz)((uz)-1 >> 1);
    return r<max ? (iz)r : max;
}

static iz gcrootbound(i32 ng, i32 nt, i32 ns)
{
    return 8*(iz)sizeof(swashm_Global *)*ng +
           8*(iz)sizeof(swashm_Table *)*nt +
           4*(iz)sizeof(GcSpan)*ns;
}

// swashm_gcbytes (§3.8, §11.8): e = GC_PAD + l + max(64 KiB, l, 8r) +
// Y, Y young or GC_YOUNG for 0 (gcyoungof), rounded up to 8, plus its
// reserve and the list of the host's roots (gchold), which any of the r
// words may be, amortized as gcrootbound's lists; saturating. -1 for a
// negative argument.
static iz gcbound(i64 live, i64 young, i64 roots)
{
    if (live<0 || roots<0 || young<0) {
        return -1;
    }
    u64 l = (u64)live;
    u64 t = satmul(GC_ROOTWORDS, (u64)roots);
    t = t>l ? t : l;
    t = t>(u64)GC_MINTHRESH ? t : (u64)GC_MINTHRESH;
    u64 y = gcyoungof((u64)young);
    u64 e = satadd(satadd(satadd(GC_PAD, l), t), y);
    e = satadd(e, 7) & ~(u64)7;
    u64 unit  = 64*(u64)GC_GRAIN;               // gcreserve's
    u64 words = satadd(e, unit-1) / unit;
    e = satadd(e, satadd(satmul(20, words), 4*(u64)GC_STACK));
    return satsize(satadd(e, satmul(4*sizeof(u64), (u64)roots)));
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
    b32   obj   = !(w % GC_GRAIN) && gcobject(g, w, &o);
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
    gcmarkinit(&m, s, GW_MARK, GC_PAD);
    m.exn = 1;
    gcclear(&m);
    gcvisitroots(&m);               // payloads excluded
    if (e->t && e->results) {
        CanonType *t = e->t;
        gcvisitvals(&m, t, t->nparams, t->nresults, e->extra);
    } else if (e->t) {
        gcvisitvals(&m, e->t, 0, e->t->nparams, e->extra);
    }
    e->gc = &m;
    exnmarkword(s, 0);              // trace the exceptions marked so far
    gctrace(&m);
    e->gc = 0;
    gcpoison(s, 1);
    return m.work + m.roots + m.walked;
}

static void gcexnmark(swashm_Store *s, u64 w)
{
    ExnMark *e = s->exns.joint;
    if (e && e->gc) {
        gcmarkword(e->gc, w);
    }
}


// The heap verifier

// Sort the store buffer's n entries into the scratch after it (a heap
// sort), for gclogged's binary search. The caller zeroes them after.
static void gcsortbuffer(GcHeap *g, i32 n)
{
    for (i32 i = 0; i < n; i++) {
        gcstore32(gcsbscratch(g, i), gcload32(gcsbentry(g, i)));
    }
    for (i32 end = n, start = n/2; end > 1;) {
        if (start > 0) {
            start--;                // heapify
        } else {
            end--;                  // the max to the end
            u32 a = gcload32(gcsbscratch(g, 0));
            gcstore32(gcsbscratch(g, 0), gcload32(gcsbscratch(g, end)));
            gcstore32(gcsbscratch(g, end), a);
        }
        for (i32 r = start; 2*r+1 < end;) {
            i32 c = 2*r + 1;
            u32 vc = gcload32(gcsbscratch(g, c));
            if (c+1 < end) {
                u32 vd = gcload32(gcsbscratch(g, c+1));
                if (vd > vc) {
                    c++;
                    vc = vd;
                }
            }
            u32 vr = gcload32(gcsbscratch(g, r));
            if (vr >= vc) {
                break;
            }
            gcstore32(gcsbscratch(g, r), vc);
            gcstore32(gcsbscratch(g, c), vr);
            r = c;
        }
    }
}

// The remembered lists: within their capacities, each listed one
// flagged and registered, each flagged registered one listed once
// (flags cleared and set again to find duplicates).
static b32 gcverifylists(GcHeap *g)
{
    if (g->nremglobals<0 || g->nremglobals>g->capremglobals ||
        g->nremtables<0  || g->nremtables>g->capremtables ||
        g->capremglobals!=g->capglobals || g->capremtables!=g->captables) {
        return 0;
    }
    b32 ok = 1;
    i32 n  = 0;
    for (; n<g->nremglobals && g->remglobals[n]->remembered; n++) {
        g->remglobals[n]->remembered = 0;
    }
    ok &= n == g->nremglobals;
    for (i32 i = 0; i < g->nglobals; i++) {
        ok &= !g->globals[i]->remembered;
    }
    for (i32 i = 0; i < n; i++) {
        g->remglobals[i]->remembered = 1;
    }
    for (n = 0; n<g->nremtables &&
                g->remtables[n]->flags&TABLE_REMEMBERED; n++) {
        g->remtables[n]->flags &= ~TABLE_REMEMBERED;
    }
    ok &= n == g->nremtables;
    for (i32 i = 0; i < g->ntables; i++) {
        ok &= !(g->tables[i]->flags & TABLE_REMEMBERED);
    }
    for (i32 i = 0; i < n; i++) {
        g->remtables[i]->flags |= TABLE_REMEMBERED;
    }
    return ok;
}

// The write barrier's invariant outside the cage (§11.8): every traced
// global, table element, old span word and payload slot holding a
// young object's word is remembered.
static b32 gcverifyremembered(GcMark *m)
{
    swashm_Store *s  = m->s;
    GcHeap       *g  = m->g;
    b32           ok = 1;
    for (i32 i = 0; i < g->nglobals; i++) {
        swashm_Global *gl = g->globals[i];
        ok &= gl->remembered || !gcyoungobj(m, gl->val[0]);
    }
    for (i32 i = 0; i < g->ntables; i++) {
        swashm_Table *t = g->tables[i];
        for (u64 e = 0; !(t->flags&TABLE_REMEMBERED) && e<t->size; e++) {
            ok &= !gcyoungobj(m, t->elems[e]);
        }
    }
    for (i32 i = 0; i<g->youngspans && i<g->nspans; i++) {
        GcSpan *sp = g->spans + i;
        if (!sp->dropped || !(sp->dropped[sp->seg>>3]>>(sp->seg&7) & 1)) {
            for (i64 k = 0; k < sp->n; k++) {
                ok &= !gcyoungobj(m, sp->words[k]);
            }
        }
    }
    ExnHeap *h = &s->exns;
    for (i32 i = 0; !g->exnyoung && i<h->nslots; i++) {
        Exn *o = h->slots[i].obj;
        if (o) {
            CanonType *t = o->tag->type;
            u64       *p = exnpayload(o);
            for (i32 j = 0, k = 0; j < t->nparams; j++) {
                ok &= !gcverifytraced(s, t, j) || !gcyoungobj(m, p[k]);
                k  += (t->vals[j] & 0xff)==VT_V128 ? 2 : 1;
            }
        }
    }
    return ok;
}

// A caged heap's view: the boundary's, limit's and claim's equations,
// the region's end at the claim, the type table's mask and slack, the
// buffer's count, the young spans and the remembered lists. The checks
// that cost no walk of the cage.
static b32 gcverifyview(swashm_Store *s)
{
    GcHeap *g     = &s->gc;
    u64     ext   = g->view.ext;
    u64     limit = g->view.limit;
    u64     old   = g->view.old;
    if (ext%GC_GRAIN || ext<(u64)GC_PAD || limit<ext || limit%GC_GRAIN ||
        old<(u64)GC_PAD || old>ext || old%GC_GRAIN ||
        g->claim<limit || g->claim%8 ||
        (!gchooked(s) &&
         s->region.end!=gcclaimend(g->view.top, g->claim)) ||
        (gchooked(s) && gcneed(g, g->claim)>g->committed) ||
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
    return g->nsb>=0 && g->nsb<=GC_SBCAP && g->youngspans>=0 &&
           g->youngspans<=g->nspans && gcverifylists(g);
}

// Stress mode's check at most minors (gcstressfull): the view, and the
// walk from ext down to lo (old, or old before a minor's promotion),
// every header a record start, every object fitting, the walk meeting
// lo. Fields and roots wait for the next whole-heap check.
static b32 gcverifyyoung(swashm_Store *s, u64 lo)
{
    GcHeap *g = &s->gc;
    if (!gccaged(g) || !gcverifyview(s) || lo<(u64)GC_PAD ||
        lo>g->view.ext) {
        return 0;
    }
    u64 w = g->view.ext;
    for (GcObj o; w > lo; w -= o.b) {
        if (!gcobject(g, w, &o)) {
            return 0;
        }
    }
    return w == lo;
}

// Walk the cage from its newest object up to the pad, every header a
// record start, every object fitting, the walk ending at GC_PAD and
// meeting old; then every traced field and root word valid; the view
// (gcverifyview); the pad zero but the buffer's entries; and the
// barrier's invariant: an old object's traced field holding a young
// object's word is in the buffer (unless sbover), and every other root
// holding one remembered. 0 on the first violation.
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
               g->view.ext==GC_NOCAGE && g->view.limit==GC_NOCAGE &&
               g->view.old==GC_NOCAGE;
    }
    if (!gcverifyview(s)) {
        return 0;
    }
    // The pad is zero but the store buffer's GC_SBCAP entries (M12):
    // the minor's scratch after them is zeroed again by every minor.
    for (u64 i = 4*(u64)GC_SBCAP; i < (u64)GC_PAD; i += 8) {
        if (gcload64(top - GC_PAD + i)) {
            return 0;
        }
    }
    u64 ext = g->view.ext;
    u64 old = g->view.old;
    GcMark m;
    gcmarkinit(&m, s, GW_VERIFY, GC_PAD);
    gcclear(&m);
    b32 ok  = 1;
    b32 met = old == ext;
    u64 w   = ext;
    for (GcObj o; w > (u64)GC_PAD; w -= o.b) {
        if (!gcobject(g, w, &o)) {
            ok = 0;
            break;
        }
        i64 h = gcgranule(&m, w);
        m.starts[h>>6] |= (u64)1<<(h & 63);
        met |= w - o.b == old;
    }
    ok &= w==(u64)GC_PAD && met;
    if (ok) {
        if (!g->sbover) {
            m.nsorted = g->nsb;
            gcsortbuffer(g, g->nsb);
        }
        for (w = ext; w > (u64)GC_PAD;) {
            GcObj o;
            gcobject(g, w, &o);
            m.inold = !g->sbover && w<=old;
            gcscan<GW_VERIFY>(&m, &o);
            w -= o.b;
        }
        m.inold = 0;
        for (i32 i = 0; i < m.nsorted; i++) {
            gcstore32(gcsbscratch(g, i), 0);
        }
        m.payloads = 1;
        gcvisitroots(&m);
        ok = !m.bad && gcverifyremembered(&m);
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
    STEPMARK(steps);
    r.work        = gccollect(s);
    r.collections = s->gc.ncollect;
    r.livebytes   = (long long)s->gc.live;
    r.extent      = (long long)s->gc.view.ext;
    r.verified    = gcverify(s);
    STEPMOVE(steps, host);
    r.top         = gccaged(&s->gc) ? s->gc.view.top : 0;
    r.minors      = s->gc.nminor;
    r.overflows   = s->gc.nsbover;
    r.sbmax       = s->gc.sbmax;
    return r;
}

swashm_TestGc swashm_testgcminor(swashm_Store *s)
{
    using namespace swashm_internal;
    swashm_TestGc r = {};
    if (!isstore(s)) {
        return r;
    }
    STEPMARK(steps);
    r.work        = gcminor(s);
    r.collections = s->gc.ncollect;
    // Nothing is young after a minor: every object below ext is old
    r.livebytes   = gccaged(&s->gc) ? (long long)(s->gc.view.ext - GC_PAD) : 0;
    r.extent      = (long long)s->gc.view.ext;
    r.verified    = gcverify(s);
    STEPMOVE(steps, host);
    r.top         = gccaged(&s->gc) ? s->gc.view.top : 0;
    r.minors      = s->gc.nminor;
    r.overflows   = s->gc.nsbover;
    r.sbmax       = s->gc.sbmax;
    return r;
}
namespace swashm_internal {
#endif
