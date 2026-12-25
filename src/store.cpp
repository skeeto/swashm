// store.cpp: stores, execs, functions, memories, tables, globals, tags;
// growth and host reference checks (§3.3, §3.5, §3.6, §4.7)
//
// A store takes its whole region (§3.3): the Store at the front, then
// every object, front to back, never freed. Host-made objects come from
// the front through make, so they fail with 0 and OOM injection reaches
// them. instantiate sizes everything first and then takes space with
// take and takebytes, which cannot fail (§8.1).
//
// Linear memory lives in the region with a movable base, or with a fixed
// base through the swashm_Alloc hook (§3.5). Growth finds room in the
// capacity, in place when the block is the region's newest allocation,
// or in a new block, abandoning the old one, which stays owned by swashm
// so a stale (base, size) pair stays in bounds (I7). Tables grow the
// same way. memgrow and tablegrow only allocate: their callers check the
// limits and charge fuel first (§6.6).
//
// Values cross the API as swashm_Val or as slots (the swashm_Call
// encoding). toslots and slotok check a host's reference words: a
// funcref must be a function of this store (funcword), an externref a
// tagged word (§4.7). Owner: M2 embed.
//
// M9 (§11.6, embed): every reference word crossing the API is checked
// against its exact declared type in canonical form by cvword, which
// cvcheck makes from the public type: null only where nullable, and a
// concrete (ref $t) only a function whose type is $t or a declared
// subtype (canonsub). A value's own type must equal the slot's, as in
// 2.0; concrete indexes are store-relative, as swashm_reftype makes
// them.
//
// M10 (§11.7, embed): exnref words are handles into the store's
// exception heap, and cvword accepts one exactly when exnget finds a
// live exception (noexn: null only), so every exnref the host passes,
// as an argument, a result, a global or a table element, is checked
// there. An exnref global or table is registered as a heap root for
// life (exnroot) when made. A tag is an object of a function type with
// no results.
//
// M11 (§11.8, embed): GC words (the any hierarchy, concrete struct and
// array types, and externalized ones in externrefs) are checked by
// cvword's GC part, gcword, against the store's cage and type table
// (an externref may hold one only in a GC store, where Wasm can make
// one, so other stores' externrefs are M10's, the host's tagged words).
// A global or table whose type the GC heap traces (cvgctraced: the any,
// extern and exn hierarchies' traced types) is registered with it as a
// root for life when made (gcroot), in every store, so the sizes stay
// mode-independent. swashm_Config.gcmax caps the cage, gcyoung sizes
// the young generation (M12, gcyoungof; 0 for GC_YOUNG).
//
// M7 (§11.4, memh): memories and tables of either address type. An i64
// memory's type allows 2^48 pages and an i64 table's any u64 max, but
// mempages and tableelems cap both as they do i32 ones (memmax,
// tablemax), and no table ever holds 2^32 elements.
//
// This is free and unencumbered software released into the public domain.

#if defined(__SANITIZE_ADDRESS__)
#  define SWASHM_ASAN 1
#elif defined(__has_feature)
#  if __has_feature(address_sanitizer)
#    define SWASHM_ASAN 1
#  endif
#endif
#ifdef SWASHM_ASAN
extern "C" void __asan_poison_memory_region(void const volatile *, uz);
extern "C" void __asan_unpoison_memory_region(void const volatile *, uz);
extern "C" void *__asan_region_is_poisoned(void *, uz);
#endif

enum : u64 { PAGE = 65536 };

static iz maxsize()
{
    return (iz)((uz)-1 >> 1);
}

// The max a hook sees: a memory's byte limit, but no more than the
// largest multiple of 64 KiB that fits an iz, so it never wraps and
// stays a whole number of pages (doc/embedding.md §4). No size passed
// with it exceeds it: memtypeok and plan bound min, memgrow the rest.
static iz hookmax(u64 max)
{
    u64 top = (u64)maxsize()/PAGE*PAGE;
    return (iz)(max<top ? max : top);
}

// Object checks: the magic word, and the store when one is given.

static b32 isstore(swashm_Store *s)
{
    return s && s->magic==M_STORE;
}

// A store a pure reader may read (M16): usable, or locked for a debug
// hook, its GC view current (dbgcall). Nothing that allocates, registers
// a type, collects or runs code accepts the debug lock.
static b32 isreadable(swashm_Store *s)
{
    return s && (s->magic==M_STORE || s->magic==M_DEBUGLOCK);
}

static b32 isexec(swashm_Exec *x)
{
    return x && x->magic==M_EXEC;
}

static b32 isinstance(swashm_Instance *i)
{
    return i && i->magic==M_INSTANCE && i->module;
}

static b32 isfunc(swashm_Func *f, swashm_Store *s)
{
    return f && f->magic==M_FUNC && (!s || f->store==s);
}

static b32 istype(swashm_FuncType *t, swashm_Store *s)
{
    CanonType *c = (CanonType *)t;
    return c && c->magic==M_TYPE && c->kind==DT_FUNC && (!s || c->store==s);
}

static b32 istable(swashm_Table *t, swashm_Store *s)
{
    return t && t->magic==M_TABLE && (!s || t->store==s);
}

static b32 ismemory(swashm_Memory *m, swashm_Store *s)
{
    return m && m->magic==M_MEM && (!s || m->store==s);
}

static b32 isglobal(swashm_Global *g, swashm_Store *s)
{
    return g && g->magic==M_GLOBAL && (!s || g->store==s);
}

static b32 istag(swashm_Tag *t, swashm_Store *s)
{
    return t && t->magic==M_TAG && (!s || t->store==s);
}

// Is e a proper extern of store s: a known kind, and an object of that
// kind in s? Kind 0, none, is not.
static b32 externok(swashm_Store *s, swashm_Extern e)
{
    switch (e.kind) {
    case SWASHM_EXTERN_FUNC:   return isfunc(e.as.func, s);
    case SWASHM_EXTERN_TABLE:  return istable(e.as.table, s);
    case SWASHM_EXTERN_MEMORY: return ismemory(e.as.memory, s);
    case SWASHM_EXTERN_GLOBAL: return isglobal(e.as.global, s);
    case SWASHM_EXTERN_TAG:    return istag(e.as.tag, s);
    }
    return 0;
}

static b32 strok(swashm_Str s)
{
    return s.len>=0 && (s.data || !s.len);
}


// Region space

// Region space after instantiate's sizing check, zeroed: it cannot fail,
// and OOM injection never reaches it.
template<typename T>
static T *take(Arena *a, iz count)
{
    iz pad   = -(uptr)a->beg & (alignof(T) - 1);
    iz avail = a->end - a->beg;
    affirm(count>=0 && pad<=avail && count<=(avail - pad)/(iz)sizeof(T));
    T *r = (T *)(a->beg + pad);
    a->beg += pad + count*(iz)sizeof(T);
    STEPS(count*(iz)sizeof(T)/32);
    for (iz i = 0; i < count; i++) {
        new (r+i) T();
    }
    return r;
}

// Bytes for linear memory, 16-aligned and zeroed, or null if they don't
// fit (or OOM injection fails them, unless sized). Zero bytes give a
// valid, never dereferenced, sentinel.
static u8 *takebytes(Arena *a, u64 len, b32 sized)
{
    iz pad   = -(uptr)a->beg & 15;
    iz avail = a->end - a->beg;
    if (pad>avail || len>(u64)(avail - pad) || (!sized && failpoint())) {
        affirm(!sized);
        return 0;
    }
    u8 *r = (u8 *)a->beg + pad;
    a->beg += pad + (iz)len;
    xset(r, 0, (iz)len);
    return r;
}

// A copy of s in the region, or a null string with ok 0.
struct Clone {
    swashm_Str s;
    b32        ok;
};

static Clone clone(Arena *a, swashm_Str s)
{
    Clone r = {};
    byte *p = makebytes(a, s.len, 1);
    if (!p) {
        return r;
    }
    xcpy(p, s.data, s.len);
    r.s  = swashm_Str{(u8 *)p, s.len};
    r.ok = 1;
    return r;
}

// Give an abandoned block back to nobody: ASan builds make any stale
// access a report (§3.5).
static void abandon(void *p, u64 len)
{
    #ifdef SWASHM_ASAN
    __asan_poison_memory_region(p, (uz)len);
    #else
    (void)p;
    (void)len;
    #endif
}

// Call the swashm_Alloc hook. While it runs the store is unavailable:
// its magic word is cleared, so a call into the store from the hook is
// misuse, BADCALL or 0, rather than a reentrant call over frames run()
// has not synced or into space instantiate has planned (§3.5).
static void *hookcall(swashm_Store *s, void *p, iz old, iz size, iz max)
{
    u32 lock = s->magic;
    s->magic = 0;
    void *r = s->conf.alloc(s->conf.allocctx, p, old, size, max);
    s->magic = lock;
    return r;
}

// The same for the gcalloc hook, the GC cage's (gc.cpp).
static void *gchookcall(swashm_Store *s, void *p, iz old, iz size, iz max)
{
    u32 lock = s->magic;
    s->magic = 0;
    void *r = s->conf.gcalloc(s->conf.gcallocctx, p, old, size, max);
    s->magic = lock;
    return r;
}


// Values and references (§4.7)

// The store's functions (§4.7). Every FuncObj is registered when made,
// under its id, and a word names a function exactly when funcs[id] is
// that word. Its bytes decide nothing: a guest may write an image of a
// FuncObj into its linear memory, which lies in the region's front, and
// with a stale GC word (M16's review) learn real addresses to fill it
// in. funcs doubles from 16 as the exception heap's lists do, each old
// copy abandoned, and stays at most 2^30 entries (EXN_MAXSLOT's bound),
// so ids fit an i32. No step gives back region space below a FuncObj,
// so a registered address never becomes anything else.
enum : i32 { FUNC_MAXCAP = 1<<30 };

// The region bytes n more registrations need: every doubling from
// nfuncs and capfuncs, each with its alignment pad. Past FUNC_MAXCAP,
// more than any region holds, so plan's check fails.
static u64 funcgrowbytes(swashm_Store *s, i64 n)
{
    i64 want = (i64)s->nfuncs + n;
    if (want > FUNC_MAXCAP) {
        return (u64)-1 >> 1;
    }
    u64 r = 0;
    for (i64 c = s->capfuncs; want > c;) {
        c  = c ? 2*c : 16;
        r += (u64)c*sizeof(swashm_Func *) + 7;
    }
    return r;
}

// Make room in funcs for n more functions. inject: from make, so it may
// fail (OOM, injection), leaving only spare capacity; else the space was
// sized (instantiate's phase 2) and take cannot fail.
static b32 funcreserve(swashm_Store *s, i64 n, b32 inject)
{
    i64 want = (i64)s->nfuncs + n;
    if (want <= s->capfuncs) {
        return 1;
    } else if (want > FUNC_MAXCAP) {
        return 0;
    }
    i64 cap = s->capfuncs;
    while (cap < want) {
        cap = cap ? 2*cap : 16;
    }
    swashm_Func **p = inject ? make<swashm_Func *>(&s->region, (iz)cap)
                             : take<swashm_Func *>(&s->region, (iz)cap);
    if (!p) {
        return 0;
    }
    xcpy(p, s->funcs, s->nfuncs*(iz)sizeof(*p));
    if (s->capfuncs) {
        abandon(s->funcs, (u64)s->capfuncs*sizeof(*p));
    }
    s->funcs    = p;
    s->capfuncs = (i32)cap;
    return 1;
}

// Register f, made in s, after funcreserve.
static void funcadd(swashm_Store *s, swashm_Func *f)
{
    affirm(s->nfuncs < s->capfuncs);
    f->id = (u32)s->nfuncs;
    s->funcs[s->nfuncs++] = f;
}

// Is w a valid funcref word in this store? Null, 0, is one. Otherwise
// it must be a function s registered (funcadd): funcs[id] is w, where id
// is read at w. To read it at all, w must lie inside the region's
// allocated front and be 8-aligned. The region also holds the memory
// and table blocks that growth abandoned, which ASan builds poison
// (§3.5): a word into one is no function, and is rejected before it is
// read. Any bits read there are only an index, checked against nfuncs.
static b32 funcword(swashm_Store *s, u64 w)
{
    if (!w) {
        return 1;
    }
    uptr p = (uptr)w;
    if (p!=w || p&7) {
        return 0;
    }
    uptr off  = p - s->lo;
    uptr used = (uptr)s->region.beg - s->lo;
    if (off>=used || used-off<sizeof(swashm_Func)) {
        return 0;
    }
    #ifdef SWASHM_ASAN
    if (__asan_region_is_poisoned((void *)p, sizeof(swashm_Func))) {
        return 0;
    }
    #endif
    swashm_Func *f  = (swashm_Func *)p;
    u32          id = f->id;
    b32          r  = id<(u32)s->nfuncs && s->funcs[id]==f;
    // GCC: s kept live to the end. Its interprocedural register
    // allocation sees which registers this clobbers, and with s's dead
    // register taken for funcs, run() saved it around every call here:
    // 123 stack operands on the pe-x86-64 dispatch gate (119 before,
    // limit 122). Clang allocates no registers across functions, and
    // the same constraint there took its x86-64 run() to 1,569.
    #if defined(__GNUC__) && !defined(__clang__)
    __asm__ ("" : : "r"(s));
    #endif
    return r;
}

// Is w a valid word of canonical type cv in s (§4.7, M9)? A concrete
// function reference needs a function whose type is cv's or a declared
// subtype of it. An exnref (M10) needs a live exception of s's heap,
// exactly what exnget accepts; the bottom types hold null alone. A GC
// word (M11) is gcword's to judge: the any hierarchy, a concrete struct
// or array type, and an externref that is no plain host word (an
// externalized i31 or object).
static b32 cvword(swashm_Store *s, u64 cv, u64 w)
{
    u32 code = (u32)(cv & 0xff);
    if (!vtisref(code)) {
        return 1;
    } else if (!w) {
        return (cv & VT_NULLABLE) != 0;
    }
    switch (code) {
    case HT_FUNC:
        return funcword(s, w);
    case VT_CONCRETE: {
        u64 id = cv >> CV_INDEX;
        if (id >= (u64)s->ntypes) {
            return 0;
        } else if (s->byid[id]->kind != DT_FUNC) {
            return gcword(s, cv, w);
        } else if (!funcword(s, w)) {
            return 0;
        }
        return canonsub(((swashm_Func *)(uptr)w)->type, s->byid[id]);
    }
    case HT_EXTERN:                 // externalized GC words: GC stores only
        return (w & 3)==2 || (s->gc.mode==GCM_GC && gcword(s, cv, w));
    case HT_EXN:
        return exnget(&s->exns, w) != 0;
    case HT_ANY:
    case HT_EQ:
    case HT_I31:
    case HT_STRUCT:
    case HT_ARRAY:
        return gcword(s, cv, w);
    }
    return 0;
}

// Is a global or table of canonical type cv one of the GC heap's roots
// (gcroot, M11)? Every type cvgctraced accepts but the exn hierarchy's:
// an exnref word is a handle the GC collector never rewrites, and its
// global or table is already the exception heap's (exnroot). So each is
// registered in one list at most, and a failed registration changes
// nothing.
static b32 gcrooted(swashm_Store *s, u64 cv)
{
    return cvgctraced(s, cv) && !cvtraced(cv);
}

static b32 typeisref(swashm_Type t)
{
    return vtisref((u32)t & 0xff);
}

// Does a value of reference type t carry a swashm_Func pointer in
// swashm_Value's func, rather than a word in ref? funcref, a concrete
// function type (M9) and nofunc, whose only value is null. A concrete
// struct or array type of s is a GC word in ref (M11); a concrete index
// s does not have stays a function's, as before, and no check accepts
// it anyway.
static b32 typeisfunc(swashm_Store *s, swashm_Type t)
{
    switch (t & 0xff) {
    case SWASHM_FUNCREF:
    case SWASHM_NULLFUNCREF:
        return 1;
    case VT_CONCRETE: {
        CanonType *c = cvtype(s, cvform(t));
        return !c || c->kind==DT_FUNC;
    }
    }
    return 0;
}

static i32 typewidth(swashm_Type t)
{
    return t==SWASHM_V128 ? 2 : 1;
}

// Is w a valid word of reference type t (public encoding) in store s?
// Its canonical form decides (cvword), so a (ref $t) word must be a
// function of $t or a declared subtype (M9), and null needs a nullable
// type; 0 for a type the store does not take (cvcheck).
static b32 refok(swashm_Store *s, swashm_Type t, u64 w)
{
    u64 cv = cvcheck(s, t);
    return cv && cvword(s, cv, w);
}

struct RefWord {
    u64 word;
    b32 ok;
};

// The word of v, a reference of type t, checked: ok is 0 unless t is a
// reference type, v's type is exactly t, and the word is valid for it.
static RefWord refword(swashm_Store *s, swashm_Type t, swashm_Val v)
{
    RefWord r = {};
    u64     w = typeisfunc(s, t) ? (u64)(uptr)v.as.func : v.as.ref;
    if (v.type==t && typeisref(t) && refok(s, t, w)) {
        r.word = w;
        r.ok   = 1;
    }
    return r;
}

// Write v, which must be of type t, to slots in the swashm_Call
// encoding, checking reference words. Returns 0 for a mismatch.
static b32 toslots(swashm_Store *s, swashm_Type t, swashm_Val v, u64 *slots)
{
    if (v.type != t) {
        return 0;
    }
    switch (t) {
    case SWASHM_I32:  slots[0] = (u32)v.as.i32;  return 1;
    case SWASHM_I64:  slots[0] = (u64)v.as.i64;  return 1;
    case SWASHM_F32:  slots[0] = v.as.f32;       return 1;
    case SWASHM_F64:  slots[0] = v.as.f64;       return 1;
    case SWASHM_V128: xcpy(slots, v.as.v128.bytes, 16);  return 1;
    }
    RefWord r = refword(s, t, v);
    slots[0] = r.word;
    return r.ok;
}

// The value of type t of store s in slots.
static swashm_Val fromslots(swashm_Store *s, swashm_Type t, u64 *slots)
{
    swashm_Val v = {};
    v.type = t;
    switch (t) {
    case SWASHM_I32:  v.as.i32 = (i32)(u32)slots[0];  return v;
    case SWASHM_I64:  v.as.i64 = (i64)slots[0];       return v;
    case SWASHM_F32:  v.as.f32 = (u32)slots[0];       return v;
    case SWASHM_F64:  v.as.f64 = slots[0];            return v;
    case SWASHM_V128: xcpy(v.as.v128.bytes, slots, 16);  return v;
    }
    if (typeisfunc(s, t)) {
        // A word read through a stale GC word may be any bits (M16's
        // review): checked as call_ref checks it, against the store's
        // functions (funcword), so the host gets a function or null.
        u64 w = funcword(s, slots[0]) ? slots[0] : 0;
        v.as.func = (swashm_Func *)(uptr)w;
    } else {
        v.as.ref = slots[0];
    }
    return v;
}

// Clear the function words among n values of types sig in slots that
// funcword rejects (M16 review fix). Only a stale GC word can put one
// there, read as a field: the raw paths (swashm_callraw's results, the
// same on swashm_resume, a GC store's host function arguments) give the
// host null for it, as fromslots does.
static void funcclean(swashm_Store *s, swashm_Type *sig, i32 n, u64 *slots)
{
    for (i32 i = 0; i < n; i++) {
        STEPS(1);
        if (typeisfunc(s, sig[i]) && !funcword(s, *slots)) {
            *slots = 0;
        }
        slots += sig[i]==SWASHM_V128 ? 2 : 1;
    }
}

// Is a raw slot a valid value of type t? Only references are checked;
// other values are bits.
static b32 slotok(swashm_Store *s, swashm_Type t, u64 w)
{
    return !typeisref(t) || refok(s, t, w);
}


// Stores and execs (§3.3, §4.5)

// A store config with its defaults filled in, or ok 0 if newstore
// refuses it. Shared with the sizing functions (§3.8).
struct StoreConf {
    swashm_Config c;
    b32           ok;
};

// The cage's largest extent for a gcmax (M11): 8-aligned, at most
// GC_MAXEXT, and at least GC_PAD, the dead bytes every cage has, so
// that a small cap still leaves ext <= limit <= max.
// gcmax as the cage's cap. A hooked cage reserves it, so on a 32-bit
// host it is at most 1 GiB, the default, rather than the address space.
static u64 gcmaxext(u64 gcmax, b32 hooked)
{
    if (hooked && sizeof(void *)<8 && (!gcmax || gcmax>(u64)1<<30)) {
        gcmax = (u64)1<<30;
    }
    u64 max = gcmax && gcmax<GC_MAXEXT ? gcmax&~(u64)7 : GC_MAXEXT;
    return max>GC_PAD ? max : (u64)GC_PAD;
}

static StoreConf storeconf(swashm_Config *config)
{
    StoreConf r = {};
    if (config) {
        r.c = *config;
    }
    swashm_Config *c = &r.c;
    if (c->reentry < 0) {
        return r;
    }
    c->mempages   = c->mempages   ? c->mempages   : SWASHM_DEFMEMPAGES;
    c->tableelems = c->tableelems ? c->tableelems : SWASHM_DEFTABLEELEMS;
    c->reentry    = c->reentry    ? c->reentry    : SWASHM_DEFREENTRY;
    if (!c->alloc) {
        c->allocctx = 0;
    }
    if (!c->gcalloc) {
        c->gcallocctx = 0;
    }
    r.ok = 1;
    return r;
}

}   // namespace swashm_internal
swashm_Store *swashm_newstore(swashm_Arena *region, swashm_Config *config)
{
    using namespace swashm_internal;
    if (!region || !region->beg || region->beg>region->end) {
        return 0;
    }
    StoreConf sc = storeconf(config);
    if (!sc.ok) {
        return 0;
    }
    swashm_Config c = sc.c;

    // The region is the caller's again: an earlier store's abandoned
    // blocks in it are no longer stale
    #ifdef SWASHM_ASAN
    __asan_unpoison_memory_region(region->beg,
                                  (uz)(region->end - region->beg));
    #endif

    // Zeroed bytes rather than make: Arena's member initializers give
    // swashm_Store a constructor, which unoptimized builds would emit
    // as an external definition (gate-symbols-O0)
    Arena         a = {region->beg, region->end};
    swashm_Store *s = (swashm_Store *)makebytes(&a, sizeof(swashm_Store),
                                                alignof(swashm_Store));
    if (!s) {
        return 0;
    }
    xset(s, 0, sizeof(*s));
    s->magic  = M_STORE;
    s->region = a;
    s->lo     = (uptr)region->beg;
    s->span   = (uptr)(region->end - region->beg);
    s->conf   = c;
    s->gc.max = gcmaxext(c.gcmax, !!c.gcalloc);
    s->gc.young = gcyoungof(c.gcyoung);     // M12
    s->gc.freeroot = -1;
    gcnocage(&s->gc);                       // no cage until one is needed

    swashm_Memory *e = &s->empty;           // memory 0 of instances
    e->magic = M_MEM;                       //   without one: size 0,
    e->base  = (u8 *)e;                     //   never dereferenced
    e->store = s;

    swashm_Instance *h = &s->hostinst;      // x->r.inst under a host
    h->magic = M_INSTANCE;                  //   function called at
    h->state = SWASHM_READY;                //   depth 0
    h->store = s;
    h->mem0  = e;

    region->beg = region->end;
    return s;
}

void swashm_release(swashm_Store *s)
{
    using namespace swashm_internal;
    if (!isstore(s)) {
        return;
    }
    for (swashm_Memory *m = s->hooked; m; m = m->next) {
        hookcall(s, m->base, (iz)m->cap, 0, hookmax(m->max));
        m->base = (u8 *)m;
        m->size = m->cap = m->max = 0;
    }
    s->hooked = 0;
    if (s->gc.block) {
        #ifdef SWASHM_ASAN
        __asan_unpoison_memory_region(s->gc.block, (uz)s->gc.blocklen);
        #endif
        gchookcall(s, s->gc.block, (iz)s->gc.committed, 0,
                   (iz)s->gc.blocklen);
        s->gc.block = 0;            // the cage is gone with the store
    }
    s->magic  = 0;
}
namespace swashm_internal {

// Return an idle exec to its base: no frames, nothing running. A stopped
// throw, its search and what the call still owes go with the frames.
static void execreset(swashm_Exec *x)
{
    x->r        = Regs{};
    x->r.ip     = x->stub;
    x->r.fp     = x->stack;
    x->r.rec    = x->recs;
    x->r.inst   = &x->store->hostinst;
    x->r.top    = x->stack;
    x->depth    = 0;
    x->landip   = 0;
    x->debt     = 0;
    x->noroom   = 0;
    x->rethrow  = 0;
    x->owed     = 0;
}

// Add n to x->had, that of the bottom activation's host function: the only
// one that a resume runs again.
static void addhad(swashm_Exec *x, i64 n)
{
    u64 *had = x->depth>1 ? &x->acts[0].had : &x->had;
    *had += (u64)n;
}

// Pay what x owes for nested calls (x->owed, runpay in api.cpp) and where
// host functions returned (exnhostret), as far as the fuel goes. Fuel
// comes in by swashm_setfuel alone, so that calls this while x runs, for
// the host functions and the debug hook, and swashm_resume does for what x
// got while suspended. So no Wasm has fuel while x owes any: it gets as far
// as its next charge, like any that has run out, or the next host function
// it calls (hostowes).
static void payowed(swashm_Exec *x)
{
    i64 n = x->owed<x->fuel ? x->owed : x->fuel;
    x->fuel -= n;
    x->owed -= n;
    addhad(x, -n);
    STEPADD(debt, -n);
}

// An exec config with its defaults filled in, or ok 0 if newexec
// refuses it. Shared with swashm_execbytes (§3.8).
struct ExecConf {
    iz  stack;
    i32 frames;
    i64 slice;
    b32 ok;
};

static ExecConf execconf(swashm_ExecConfig *config)
{
    ExecConf          r = {};
    swashm_ExecConfig c = {};
    if (config) {
        c = *config;
    }
    if (c.stack<0 || c.frames<0 || c.slice<0) {
        return r;
    }
    r.stack  = c.stack  ? c.stack  : SWASHM_DEFSTACK;
    r.frames = c.frames ? c.frames : SWASHM_DEFFRAMES;
    r.slice  = c.slice  ? c.slice  : SWASHM_DEFSLICE;
    r.ok     = r.stack >= (iz)sizeof(u64);
    return r;
}

}   // namespace swashm_internal
swashm_Exec *swashm_newexec(swashm_Store *s, swashm_ExecConfig *config)
{
    using namespace swashm_internal;
    if (!isstore(s)) {
        return 0;
    }
    ExecConf c = execconf(config);
    if (!c.ok) {
        return 0;
    }
    iz  stack  = c.stack;
    i32 frames = c.frames;
    i64 slice  = c.slice;

    // Nothing points into these until the exec is linked in, so a
    // failure gives the space back
    Arena       *a    = &s->region;
    byte        *mark = a->beg;
    swashm_Exec *x    = make<swashm_Exec>(a);
    u64         *slots = x ? make<u64>(a, stack/(iz)sizeof(u64)) : 0;
    Frame       *recs  = slots ? make<Frame>(a, frames) : 0;
    Activation  *acts  = recs ? make<Activation>(a, s->conf.reentry) : 0;
    if (!acts) {
        a->beg = mark;
        return 0;
    }

    void *const *labels = 0;
    run(0, &labels);
    x->magic     = M_EXEC;
    x->state     = EXEC_IDLE;
    x->store     = s;
    x->stack     = slots;
    x->stackend  = slots + stack/(iz)sizeof(u64);
    x->recs      = recs;
    x->recend    = recs + frames;
    x->acts      = acts;
    x->fuel      = SWASHM_FUELMAX;
    x->slice     = slice<SWASHM_FUELMAX ? slice : SWASHM_FUELMAX;
    x->stub[0].h = labels[IR_ENTER];
    x->stub[1].r = {};                      // r.d = 0: the callee's frame
    x->stub[2].h = labels[IR_EXIT];         //   at the arguments
    x->calli     = labels[IR_CALLI];        // for callhostfn
    x->tcalli    = labels[IR_TCALLI];
    x->calli64   = labels[IR_CALLI64];      // M7: i64 tables
    x->tcalli64  = labels[IR_TCALLI64];
    x->callr     = labels[IR_CALLR];        // M9: call_ref
    x->tcallr    = labels[IR_TCALLR];
    execreset(x);
    x->stop      = x->r;
    x->next      = s->execs;
    s->execs     = x;
    return x;
}

void swashm_setfuel(swashm_Exec *x, long long fuel)
{
    using namespace swashm_internal;
    if (isexec(x)) {
        x->fuel = fuel<0 ? 0 : fuel>SWASHM_FUELMAX ? SWASHM_FUELMAX : fuel;
        if (x->state == EXEC_RUNNING) {
            payowed(x);
        }
    }
}

long long swashm_fuel(swashm_Exec *x)
{
    using namespace swashm_internal;
    return isexec(x) ? x->fuel : 0;
}

// Reading the magic word races with nothing: it is written once, before
// the exec is handed out, so the check is safe from any thread.
void swashm_interrupt(swashm_Exec *x)
{
    using namespace swashm_internal;
    if (isexec(x)) {
        __atomic_store_n(&x->interrupt, 1, __ATOMIC_RELAXED);
    }
}


// Function types and host functions (§2.3, §4.3)

swashm_FuncType *swashm_newfunctype(swashm_Store *s,
                                    swashm_Type *params, int nparams,
                                    swashm_Type *results, int nresults)
{
    using namespace swashm_internal;
    return (swashm_FuncType *)canonhost(s, params, nparams, results, nresults);
}

swashm_Signature swashm_signature(swashm_FuncType *ft)
{
    using namespace swashm_internal;
    swashm_Signature r = {};
    if (istype(ft, 0)) {
        CanonType *t = (CanonType *)ft;
        r.nparams  = t->nparams;
        r.nresults = t->nresults;
        r.params   = t->nparams  ? t->sig : 0;
        r.results  = t->nresults ? t->sig+t->nparams : 0;
    }
    return r;
}

swashm_Type swashm_reftype(swashm_FuncType *ft, int nullable)
{
    using namespace swashm_internal;
    if (!istype(ft, 0)) {
        return 0;
    }
    CanonType *t  = (CanonType *)ft;
    u64        cv = VT_CONCRETE | (u64)t->id<<CV_INDEX;
    return cvpublic(nullable ? cv|VT_NULLABLE : cv);
}

swashm_Func *swashm_newfunc(swashm_Store *s, swashm_FuncType *ft,
                            swashm_HostFunc fn, void *user)
{
    using namespace swashm_internal;
    if (!isstore(s) || !istype(ft, s) || !fn) {
        return 0;
    }
    if (!funcreserve(s, 1, 1)) {
        return 0;
    }
    swashm_Func *f = make<swashm_Func>(&s->region);
    if (!f) {
        return 0;                   // the reserve stays, spare
    }
    f->magic = M_FUNC;
    f->host  = 1;
    f->type  = (CanonType *)ft;
    f->store = s;
    f->fn    = fn;
    f->user  = user;
    funcadd(s, f);
    return f;
}

int swashm_trap(swashm_Call *call, swashm_Str message)
{
    using namespace swashm_internal;
    if (!call || !isexec(call->exec)) {
        return SWASHM_TRAP;
    }
    swashm_Exec *x = call->exec;
    iz len = strok(message) ? message.len : 0;
    len = len<(iz)sizeof(x->msg)-1 ? len : (iz)sizeof(x->msg)-1;
    xcpy(x->msg, message.data, len);
    x->msglen = (u16)len;
    x->trap   = SWASHM_TRAP_HOST;
    return hostfailed(x, SWASHM_TRAP);
}

int swashm_charge(swashm_Call *call, long long fuel)
{
    using namespace swashm_internal;
    if (!call || !isexec(call->exec) || fuel<0) {
        return SWASHM_BADCALL;
    }
    swashm_Exec *x = call->exec;            // outside run() x->fuel is
    if (fuel > x->fuel) {                   //   all of it (§7.5)
        x->need = fuel;
        return hostfailed(x, SWASHM_OUTOFFUEL);
    }
    x->fuel -= fuel;
    return SWASHM_OK;
}
namespace swashm_internal {


// Memories (§3.5)

// The page limit of a memory type: 2^16 for i32 addresses, 2^48 for
// i64 (M7), but never so many that the size in bytes wraps a u64.
static u64 mempagelimit(Limits lim)
{
    u64 top = lim.flags&SWASHM_ADDR64 ? SWASHM_MAXPAGES64 : SWASHM_MAXPAGES32;
    return top<~(u64)0/PAGE ? top : ~(u64)0/PAGE;
}

// A memory's byte limit: the least of its declared max, the type's
// limit, and the store's cap. Limits were validated: min <= max. Below
// 2^64 for any cap, so neither it nor a size wraps (§11.4).
static u64 memmax(swashm_Store *s, Limits lim)
{
    u64 top   = mempagelimit(lim);
    u64 pages = lim.flags&SWASHM_HASMAX ? lim.max : top;
    pages = pages<top ? pages : top;
    pages = pages<s->conf.mempages ? pages : s->conf.mempages;
    return pages * PAGE;
}

// Fill in a memory of lim's min pages, its block at base.
static void meminit(swashm_Store *s, swashm_Memory *m, Limits lim, u8 *base,
                    b32 hooked)
{
    m->magic = M_MEM;
    m->flags = lim.flags & (SWASHM_HASMAX | SWASHM_ADDR64);
    m->base  = base;
    m->size  = lim.min * PAGE;
    m->cap   = m->size;
    m->max   = memmax(s, lim);
    m->lim   = lim;
    m->store = s;
    if (hooked) {
        m->flags |= MEM_HOOKED;
        m->next   = s->hooked;
        s->hooked = m;
    }
}

// Ask the hook for a fresh block of lim's min pages, or null. The
// caller checked that the sizes fit an iz.
static u8 *hooknew(swashm_Store *s, Limits lim)
{
    u64 min = lim.min * PAGE;
    return (u8 *)hookcall(s, 0, 0, (iz)min, hookmax(memmax(s, lim)));
}

// Give a block back to the hook.
static void hookfree(swashm_Store *s, u8 *base, Limits lim)
{
    hookcall(s, base, (iz)(lim.min*PAGE), 0, hookmax(memmax(s, lim)));
}

// Is a memory type acceptable to this store: valid limits for its
// address type (i64 from M7) within the cap, and a min size that fits
// an iz?
static b32 memtypeok(swashm_Config *c, Limits lim)
{
    if (lim.flags & ~(u32)(SWASHM_HASMAX | SWASHM_ADDR64)) {
        return 0;
    }
    b32 hasmax = lim.flags & SWASHM_HASMAX;
    u64 top    = lim.flags&SWASHM_ADDR64 ? SWASHM_MAXPAGES64
                                         : SWASHM_MAXPAGES32;
    return lim.min<=top && lim.min<=c->mempages &&
           (!hasmax || (lim.max>=lim.min && lim.max<=top)) &&
           lim.min <= (u64)maxsize()/PAGE;
}

}   // namespace swashm_internal
swashm_Memory *swashm_newmemory(swashm_Store *s, swashm_ExternType *type)
{
    using namespace swashm_internal;
    if (!isstore(s) || !type) {
        return 0;
    }
    u32    fl  = (u32)type->flags & (SWASHM_HASMAX | SWASHM_ADDR64);
    Limits lim = {type->min, type->max, fl};
    if (type->flags & ~(SWASHM_HASMAX | SWASHM_ADDR64) ||
        !memtypeok(&s->conf, lim)) {
        return 0;
    }
    if (!(lim.flags & SWASHM_HASMAX)) {
        lim.max = 0;
    }

    Arena         *a    = &s->region;
    byte          *mark = a->beg;
    swashm_Memory *m    = make<swashm_Memory>(a);
    if (!m) {
        return 0;
    }
    if (s->conf.alloc) {
        u8 *base = hooknew(s, lim);
        if (!base) {
            a->beg = mark;
            return 0;
        }
        meminit(s, m, lim, base, 1);
    } else {
        u8 *base = takebytes(a, lim.min*PAGE, 0);
        if (!base) {
            a->beg = mark;
            return 0;
        }
        meminit(s, m, lim, base, 0);
    }
    return m;
}
namespace swashm_internal {

// Grow a memory by pages: the old size in pages, or -1. Allocation only:
// the MEMGROW handler has checked the limits and charged (§6.6), so this
// repeats the check as a backstop and never charges. Likewise tablegrow.
static i64 memgrow(swashm_Store *s, swashm_Memory *m, u64 pages)
{
    u64 old = m->size;
    if (old>m->max || pages>(m->max - old)/PAGE) {
        return -1;
    }
    u64 size = old + pages*PAGE;
    if (size > (u64)maxsize()) {
        return -1;                          // an iz, as hookmax (§11.4)
    }

    if (m->flags & MEM_HOOKED) {
        if (size > m->cap) {
            void *p = hookcall(s, m->base, (iz)m->cap, (iz)size,
                               hookmax(m->max));
            if (!p) {
                return -1;
            }
            harden(p == m->base);           // moving breaks the contract
            m->cap = size;
        }
        m->size = size;                     // committed bytes read as zero
        return (i64)(old / PAGE);
    }

    if (size > m->cap) {
        Arena *a     = &s->region;
        u64    avail = (u64)(a->end - a->beg);
        if ((uptr)m->base+m->cap==(uptr)a->beg && size-m->cap<=avail) {
            a->beg += size - m->cap;        // in place: the newest block
            m->cap  = size;
        } else {
            u64 want = 2*m->cap>size ? 2*m->cap : size;
            want = want<m->max ? want : m->max;
            STEPMARK(steps);
            u8 *p = takebytes(a, want, 0);
            if (!p) {
                want = size;
                p    = takebytes(a, want, 0);
            }
            if (!p) {
                return -1;
            }
            xcpy(p, m->base, (iz)old);
            STEPMOVE(steps, grow);
            abandon(m->base, m->cap);       // never freed, never reused
            m->base = p;
            m->cap  = want;
        }
    }
    xset(m->base+old, 0, (iz)(size - old));
    m->size = size;
    return (i64)(old / PAGE);
}


// Tables (§3.6)

// A table's element limit: the least of its declared max, the i32 index
// range, and the store's cap. A table never holds 2^32 or more elements,
// with i64 indexes too (M7), whatever the cap: the 64 handlers rely on
// it (§11.4).
static u64 tablemax(swashm_Store *s, Limits lim)
{
    u64 max = lim.flags&SWASHM_HASMAX ? lim.max : 0xffffffff;
    max = max<0xffffffff ? max : 0xffffffff;
    return max<s->conf.tableelems ? max : s->conf.tableelems;
}

// Fill in a table of lim's min elements, every one init.
static void tableinit(swashm_Store *s, swashm_Table *t, u64 type, Limits lim,
                      u64 *elems, u64 init)
{
    t->magic = M_TABLE;
    t->flags = lim.flags & (SWASHM_HASMAX | SWASHM_ADDR64);
    t->flags |= (u32)tablefam(s, type) << TABLE_FAMSHIFT;
    t->elems = elems;
    t->size  = lim.min;
    t->cap   = lim.min;
    t->max   = tablemax(s, lim);
    t->type  = type;
    t->lim   = lim;
    t->store = s;
    for (u64 i = 0; i < lim.min; i++) {
        STEPS(1);
        elems[i] = init;
    }
}

// Are a table type's flags and limits acceptable to a store of config
// c? The element type is the caller's to check.
static b32 tabletypeok(swashm_Config *c, swashm_ExternType *type)
{
    if (type->flags & ~(SWASHM_HASMAX | SWASHM_ADDR64)) {
        return 0;
    }
    b32 hasmax = type->flags & SWASHM_HASMAX;
    b32 addr64 = type->flags & SWASHM_ADDR64;   // any u64 max, M7
    u64 min    = type->min;
    u64 max    = type->max;
    return min<=0xffffffff && min<=c->tableelems &&
           (!hasmax || (max>=min && (addr64 || max<=0xffffffff)));
}

}   // namespace swashm_internal
swashm_Table *swashm_newtable(swashm_Store *s, swashm_ExternType *type,
                              swashm_Val init)
{
    using namespace swashm_internal;
    if (!isstore(s) || !type || !tabletypeok(&s->conf, type)) {
        return 0;
    }
    u64    cv  = cvcheck(s, type->type);
    u32    fl  = (u32)type->flags & (SWASHM_HASMAX | SWASHM_ADDR64);
    Limits lim = {type->min, type->max, fl};
    if (!cv || !typeisref(type->type)) {
        return 0;
    }
    if (!(lim.flags & SWASHM_HASMAX)) {
        lim.max = 0;
    }
    RefWord w = refword(s, type->type, init);
    if (!w.ok) {
        return 0;
    }

    Arena        *a     = &s->region;
    byte         *mark  = a->beg;
    swashm_Table *t     = make<swashm_Table>(a);
    u64           avail = (u64)(a->end - a->beg);

    // Elements 8-aligned, as tablegrow's new blocks are, even where
    // alignof(u64) is 4 (i686 SysV): growing in place needs it. A table
    // of exnrefs is a root of the exception heap for life (M10), one of
    // a GC-traced type the GC heap's (M11), and registering it changes
    // nothing when it fails
    byte *e = t && lim.min<=avail/8 ? makebytes(a, (iz)(lim.min*8), 8) : 0;
    if (!e) {
        a->beg = mark;
        return 0;
    }
    tableinit(s, t, cv, lim, (u64 *)e, w.word);
    if ((cvtraced(cv) && !exnroot(s, 0, t)) ||
        (gcrooted(s, cv) && !gcroot(s, 0, t))) {
        a->beg = mark;              // nothing points at it yet
        return 0;
    }
    return t;
}
namespace swashm_internal {

// Grow a table by n elements set to init: the old size, or -1.
static i64 tablegrow(swashm_Store *s, swashm_Table *t, u64 n, u64 init)
{
    u64 old = t->size;
    if (old>t->max || n>t->max-old) {
        return -1;
    }
    u64 size = old + n;

    if (size > t->cap) {
        Arena *a     = &s->region;
        u64    avail = (u64)(a->end - a->beg);
        uptr   end   = (uptr)(t->elems + t->cap);
        if (t->elems && end==(uptr)a->beg && !(end & 7) &&
            size-t->cap<=avail/8) {
            a->beg += (size - t->cap)*8;    // in place: the newest block
            t->cap  = size;
        } else {
            u64 want = 2*t->cap>size ? 2*t->cap : size;
            want = want<t->max ? want : t->max;
            byte *p = want<=avail/8 ? makebytes(a, (iz)(want*8), 8) : 0;
            if (!p) {
                want = size;
                p    = want<=avail/8 ? makebytes(a, (iz)(want*8), 8) : 0;
            }
            if (!p) {
                return -1;
            }
            STEPMARK(steps);
            xcpy(p, t->elems, (iz)(old*8));
            xset(p+size*8, 0, (iz)((want - size)*8));   // no stale bytes
            STEPMOVE(steps, grow);
            abandon(t->elems, t->cap*8);                //   below the front
            t->elems = (u64 *)p;
            t->cap   = want;
        }
    }
    for (u64 i = old; i < size; i++) {
        STEPS(1);
        t->elems[i] = init;
    }
    t->size = size;
    if (n && gcisyoung(&s->gc, init)) {     // M12: the barrier (§11.8)
        gcremember(s, 0, t);
    }
    return (i64)old;
}


// Globals and tags

}   // namespace swashm_internal
swashm_Global *swashm_newglobal(swashm_Store *s, swashm_ExternType *type,
                                swashm_Val init)
{
    using namespace swashm_internal;
    if (!isstore(s) || !type || type->flags&~SWASHM_MUTABLE) {
        return 0;
    }
    u64 cv = cvcheck(s, type->type);
    u64 val[2] = {};
    if (!cv || !toslots(s, type->type, init, val)) {
        return 0;
    }
    Arena         *a    = &s->region;
    byte          *mark = a->beg;
    swashm_Global *g    = make<swashm_Global>(a);
    if (!g) {
        return 0;
    }
    g->val[0] = val[0];
    g->val[1] = val[1];
    g->type   = cv;
    g->mut    = !!(type->flags & SWASHM_MUTABLE);
    g->magic  = M_GLOBAL;
    g->store  = s;
    if ((cvtraced(cv) && !exnroot(s, g, 0)) ||
        (gcrooted(s, cv) && !gcroot(s, g, 0))) {
        a->beg = mark;              // an exnref global is a root (M10), a
        return 0;                   //   GC one the GC heap's (M11); nothing
    }                               //   points at it yet
    return g;
}

swashm_Tag *swashm_newtag(swashm_Store *s, swashm_FuncType *ft)
{
    using namespace swashm_internal;
    if (!isstore(s) || !istype(ft, s) || ((CanonType *)ft)->nresults) {
        return 0;
    }
    swashm_Tag *t = make<swashm_Tag>(&s->region);
    if (!t) {
        return 0;
    }
    t->magic = M_TAG;
    t->type  = (CanonType *)ft;
    t->store = s;
    return t;
}
namespace swashm_internal {


// Region sizing (§3.8)
//
// Each function repeats its constructor's allocations term by term,
// every make's alignment pad counted, so it changes with them. The
// store's lists that double (byid, funcs and the exception heap's
// traced lists) are amortized: 4 entries per entry added, charged to
// the step that adds it, plus a one-time slack here for the first 16
// entries and every doubling's pad. The GC heap's lists (M11: traced
// globals and tables, eager segments' spans, the host's roots) take the
// same.

// n objects of size bytes, with make's alignment pad.
static u64 objbytes(u64 n, u64 size, u64 align)
{
    return satadd(satmul(n, size), align - 1);
}

static u64 growslack(u64 size)
{
    return 16*size + 512;
}

// Might a global or table of public type t be a GC root (gcrooted)?
// Without a store, a concrete index may name a struct or array type.
static b32 gcformrooted(swashm_Type t)
{
    u64 cv = cvform(t);
    return (cv & 0xff)==VT_CONCRETE ||
           (vtgctraced(0, (ValType)(cv & 0xff)) && !cvtraced(cv));
}

}   // namespace swashm_internal
swashm_Size swashm_storebytes(void)
{
    using namespace swashm_internal;
    u64 r = objbytes(1, sizeof(swashm_Store), alignof(swashm_Store));
    r += growslack(sizeof(CanonType *));
    r += growslack(sizeof(swashm_Global *));
    r += growslack(sizeof(swashm_Table *));
    r += growslack(sizeof(swashm_Global *));    // the GC heap's (M11)
    r += growslack(sizeof(swashm_Table *));
    r += growslack(sizeof(GcSpan));
    r += growslack(sizeof(u64));
    r += growslack(sizeof(swashm_Func *));      // funcs (funcword)
    return (iz)r;
}

swashm_Size swashm_execbytes(swashm_ExecConfig *config, swashm_Config *store)
{
    using namespace swashm_internal;
    ExecConf  ec = execconf(config);
    StoreConf sc = storeconf(store);
    if (!ec.ok || !sc.ok) {
        return -1;
    }
    u64 slots = (u64)(ec.stack / (iz)sizeof(u64));
    u64 r = objbytes(1, sizeof(swashm_Exec), alignof(swashm_Exec));
    r = satadd(r, objbytes(slots, sizeof(u64), alignof(u64)));
    r = satadd(r, objbytes((u64)ec.frames, sizeof(Frame), alignof(Frame)));
    r = satadd(r, objbytes((u64)sc.c.reentry, sizeof(Activation),
                           alignof(Activation)));
    return satsize(r);
}

swashm_Size swashm_externbytes(swashm_ExternType *type, swashm_Config *store)
{
    using namespace swashm_internal;
    StoreConf sc = storeconf(store);
    if (!type || !sc.ok) {
        return -1;
    }
    swashm_Signature sig    = type->sig;
    b32              traced = (type->type & 0xff) == HT_EXN;
    b32              gc     = gcformrooted(type->type);
    u64              r      = 0;
    switch (type->kind) {
    case SWASHM_EXTERN_FUNC:
    case SWASHM_EXTERN_TAG:             // as canonhost, newfunc and newtag
        if (sig.nparams<0 || sig.nresults<0 ||
            sig.nparams>SWASHM_MAXPARAMS || sig.nresults>SWASHM_MAXRESULTS ||
            (sig.nparams && !sig.params) || (sig.nresults && !sig.results) ||
            (type->kind==SWASHM_EXTERN_TAG && sig.nresults)) {
            return -1;
        }
        for (i32 i = 0; i < sig.nparams+sig.nresults; i++) {
            swashm_Type t = i<sig.nparams ? sig.params[i]
                                          : sig.results[i-sig.nparams];
            if (!cvform(t)) {
                return -1;
            }
        }
        r = (u64)canonhostbytes(sig.nparams + sig.nresults);
        r += type->kind==SWASHM_EXTERN_FUNC
             ? objbytes(1, sizeof(swashm_Func), alignof(swashm_Func)) +
               4*sizeof(swashm_Func *)          // funcs' growth
             : objbytes(1, sizeof(swashm_Tag), alignof(swashm_Tag));
        return (iz)r;
    case SWASHM_EXTERN_TABLE:           // elements 8-aligned (newtable)
        if (!tabletypeok(&sc.c, type) || !cvform(type->type) ||
            !typeisref(type->type)) {
            return -1;
        }
        r = objbytes(1, sizeof(swashm_Table), alignof(swashm_Table));
        r += type->min*8 + 7;
        r += (u64)exnrootbound(0, traced);
        r += (u64)gcrootbound(0, gc, 0);
        return satsize(r);
    case SWASHM_EXTERN_GLOBAL:
        if (type->flags&~SWASHM_MUTABLE || !cvform(type->type)) {
            return -1;
        }
        r = objbytes(1, sizeof(swashm_Global), alignof(swashm_Global));
        r += (u64)exnrootbound(traced, 0);
        return (iz)(r + (u64)gcrootbound(gc, 0, 0));
    case SWASHM_EXTERN_MEMORY: {        // pages 16-aligned (takebytes)
        u32    fl  = (u32)type->flags & (SWASHM_HASMAX | SWASHM_ADDR64);
        Limits lim = {type->min, type->max, fl};
        if (type->flags & ~(SWASHM_HASMAX | SWASHM_ADDR64) ||
            !memtypeok(&sc.c, lim)) {
            return -1;
        }
        r = objbytes(1, sizeof(swashm_Memory), alignof(swashm_Memory));
        if (!sc.c.alloc) {
            r = satadd(r, satadd(satmul(type->min, PAGE), 15));
        }
        return satsize(r);
    }
    }
    return -1;
}
namespace swashm_internal {


// Results

// A result with a status and a static message, by default the status
// name, import -1. Messages are swashm_str literals: GCC turns cstr's
// loop into a strlen call, which the library may not make.
static swashm_Result outcome(i32 st, swashm_Str msg = {})
{
    swashm_Result r = {};
    r.status  = st;
    r.import  = -1;
    r.message = msg.data ? msg : swashm_statusname(st);
    return r;
}

static swashm_Result badcall()
{
    return outcome(SWASHM_BADCALL);
}

// The result of an instantiation refused for why, WHY_*; OK for none.
static swashm_Result whyrefused(i32 why)
{
    swashm_Str msg = {};
    switch (why) {
    case WHY_UNKNOWN:  msg = swashm_str("unknown import");          break;
    case WHY_MISMATCH: msg = swashm_str("incompatible import type"); break;
    case WHY_COMPLEX:  msg = swashm_str("module too complex");      break;
    case WHY_MEMORY:
        msg = swashm_str("memory size exceeds the store's limit");
        break;
    case WHY_TABLE:
        msg = swashm_str("table size exceeds the store's limit");
        break;
    case WHY_STACK:
        msg = swashm_str("exec stack too small for initializers");
        break;
    default:
        return outcome(SWASHM_OK);
    }
    return outcome(why<=WHY_MISMATCH ? SWASHM_LINKERR : SWASHM_LIMIT, msg);
}

static swashm_Str trapmsg(i32 trap)
{
    switch (trap) {
    case SWASHM_TRAP_UNREACHABLE:
        return swashm_str("unreachable");
    case SWASHM_TRAP_MEMORY:
        return swashm_str("out of bounds memory access");
    case SWASHM_TRAP_TABLE:
        return swashm_str("out of bounds table access");
    case SWASHM_TRAP_UNDEFINED:
        return swashm_str("undefined element");
    case SWASHM_TRAP_UNINITIALIZED:
        return swashm_str("uninitialized element");
    case SWASHM_TRAP_SIGNATURE:
        return swashm_str("indirect call type mismatch");
    case SWASHM_TRAP_DIVZERO:
        return swashm_str("integer divide by zero");
    case SWASHM_TRAP_OVERFLOW:
        return swashm_str("integer overflow");
    case SWASHM_TRAP_CONVERSION:
        return swashm_str("invalid conversion to integer");
    case SWASHM_TRAP_NULLFUNC:
        return swashm_str("null function reference");
    case SWASHM_TRAP_NULLREF:
        return swashm_str("null reference");
    case SWASHM_TRAP_NULLEXN:
        return swashm_str("null exception reference");
    case SWASHM_TRAP_HOST:
        return swashm_str("host function trapped");
    case SWASHM_TRAP_CAST:
        return swashm_str("cast failure");
    case SWASHM_TRAP_ARRAY:
        return swashm_str("out of bounds array access");
    case SWASHM_TRAP_NULLSTRUCT:
        return swashm_str("null structure reference");
    case SWASHM_TRAP_NULLARRAY:
        return swashm_str("null array reference");
    case SWASHM_TRAP_NULLI31:
        return swashm_str("null i31 reference");
    }
    return swashm_str("internal error");
}

// The result of a run on x that ended with st: for a trap its code and
// message (a host's text lives in the exec), for a stop need and
// whether it is resumable.
static swashm_Result runresult(swashm_Exec *x, i32 st)
{
    swashm_Result r = outcome(st);
    switch (st) {
    case SWASHM_OK:
        r.message = swashm_Str{};
        break;
    case SWASHM_TRAP:
        r.trap = x->trap;
        if (r.trap<SWASHM_TRAP_UNREACHABLE || r.trap>SWASHM_TRAP_NULLI31) {
            r.trap = x->trap = SWASHM_TRAP_HOST;
        }
        r.message = trapmsg(r.trap);
        if (r.trap==SWASHM_TRAP_HOST && x->msglen) {
            r.message = swashm_Str{x->msg, x->msglen};
        }
        break;
    case SWASHM_OUTOFFUEL:
        r.need = satfuel(x->need, x->owed);
        [[fallthrough]];
    case SWASHM_INTERRUPTED:
    case SWASHM_YIELDED:
    case SWASHM_DEBUGSTOP:
        r.resumable = x->state == EXEC_SUSPENDED;
        break;
    case SWASHM_EXCEPTION:
        r.exn = x->exn;
        break;
    case SWASHM_LINKERR:
    case SWASHM_LIMIT: {
        swashm_Result w = whyrefused(x->why);
        r.message = w.status==st ? w.message : r.message;
    } break;
    }
    return r;
}

// Drop what x's last failure left for swashm_backtrace and for a host
// function to pass on by its status (§7.6): a later failure would show
// it. x->exn itself stays, a root until x runs again: swashm_Result.exn
// is good until then.
static void forget(swashm_Exec *x)
{
    x->trap      = 0;
    x->msglen    = 0;
    x->why       = 0;
    x->need      = 0;
    x->exnpend   = 0;
    x->stopdepth = 0;
}

// st, for a call or an instantiation that failed before anything ran on
// x: no stack or reentry left for the call, an import missing, no room
// for the instance. It is now the exec's last failure, and has no
// frames. Not for BADCALL: misuse changes nothing.
static i32 refused(swashm_Exec *x, i32 st)
{
    forget(x);
    return st;
}
