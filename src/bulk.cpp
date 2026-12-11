// bulk.cpp: helpers for the memory, table and reference handlers (§7.7)
//
// The stateful parts of the handlers in h_mem.inc and h_ref.inc, which
// rule 1 keeps out of run(): little-endian loads and stores, segment
// lengths, reference families and word checks, table fill and copy, and
// the evaluation of table.init's element items. Handlers check bounds and
// charge fuel themselves, so these helpers only act: every bound is
// checked by the time they run, and nothing here traps or charges.
// Owner: M2 memref, then M7 memh.
//
// This is free and unencumbered software released into the public domain.


// Linear memory: little-endian on every host (§7.9). The handlers form
// the pointer only after the bounds check, and these access it unaligned
// through the builtins, swapping on big-endian hosts.

static u32 load16(u8 *p)
{
    u16 r;
    __builtin_memcpy(&r, p, 2);
    #if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    r = __builtin_bswap16(r);
    #endif
    return r;
}

static u32 load32(u8 *p)
{
    u32 r;
    __builtin_memcpy(&r, p, 4);
    #if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    r = __builtin_bswap32(r);
    #endif
    return r;
}

static u64 load64(u8 *p)
{
    u64 r;
    __builtin_memcpy(&r, p, 8);
    #if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    r = __builtin_bswap64(r);
    #endif
    return r;
}

static void store16(u8 *p, u16 v)
{
    #if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    v = __builtin_bswap16(v);
    #endif
    __builtin_memcpy(p, &v, 2);
}

static void store32(u8 *p, u32 v)
{
    #if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    v = __builtin_bswap32(v);
    #endif
    __builtin_memcpy(p, &v, 4);
}

static void store64(u8 *p, u64 v)
{
    #if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    v = __builtin_bswap64(v);
    #endif
    __builtin_memcpy(p, &v, 8);
}


// Segments (§8.3)

// Is bit i set in a per-instance dropped-segment bitmap?
static b32 segdropped(u8 *bits, u32 i)
{
    return bits[i>>3]>>(i&7) & 1;
}

static void segdrop(u8 *bits, u32 i)
{
    bits[i>>3] |= (u8)(1u << (i&7));
}

// The length memory.init sees in data segment i: 0 once dropped. Active
// segments are dropped by instantiation, which applies them before any
// Wasm can run, so only a passive segment has bytes to give; reading the
// mode as well keeps this right whichever order instantiate sets bits.
static u64 datalen(swashm_Instance *inst, u32 i)
{
    DataSeg *seg = inst->module->datas + i;
    if (seg->mode!=SEG_PASSIVE || segdropped(inst->datadropped, i)) {
        return 0;
    }
    return (u64)seg->bytes.len;
}

// The length table.init sees in element segment i, as datalen: active
// and declarative segments are dropped by instantiation.
static u64 elemlen(swashm_Instance *inst, u32 i)
{
    ElemSeg *seg = inst->module->elems + i;
    if (seg->mode!=SEG_PASSIVE || segdropped(inst->elemdropped, i)) {
        return 0;
    }
    return (u64)seg->count;
}


// References (§4.7)

enum : i32 { RF_NONE, RF_FUNC, RF_EXTERN, RF_EXN, RF_ANY };

// The family of a reference type from its code, the low byte of both a
// ValType and a canonical type: tables of one family hold words of one
// encoding. Concrete types are function types until GC, which must split
// them by kind (§11.8).
static i32 reffamily(u64 type)
{
    switch (type & 0xff) {
    case HT_FUNC:   case HT_NOFUNC:   case VT_CONCRETE:  return RF_FUNC;
    case HT_EXTERN: case HT_NOEXTERN:                    return RF_EXTERN;
    case HT_EXN:    case HT_NOEXN:                       return RF_EXN;
    case HT_ANY:    case HT_EQ:       case HT_I31:
    case HT_STRUCT: case HT_ARRAY:    case HT_NONE:      return RF_ANY;
    }
    return RF_NONE;
}

// May the word w, read from a slot, not enter table t? Function tables
// take only null and checked funcref words, so CALLI can follow them
// unchecked (§4.7). Other words are never followed.
static b32 badref(swashm_Store *store, swashm_Table *t, u64 w)
{
    return w && reffamily(t->type)==RF_FUNC && !funcword(store, w);
}


// Tables. Bounds are checked: elements [i, i+n) lie in the table. The
// elems pointer is read on each call, since growth moves it (§3.6).

static void tablefill(swashm_Table *t, u64 i, u64 w, u64 n)
{
    for (u64 k = 0; k < n; k++) {
        t->elems[i+k] = w;
    }
}

// table.copy: memmove semantics, so dst and src may be the same table.
static void tablecopy(swashm_Table *dst, u64 d, swashm_Table *src, u64 s,
                      u64 n)
{
    if (n) {
        xmov(dst->elems+d, src->elems+s, (iz)n*(iz)sizeof(u64));
    }
}

// Write items [s, s+n) of a segment into t from d, evaluating each one
// for inst (§8.3): ITEM_FUNC is inst->funcs[index], ITEM_NULL is 0, and
// ITEM_GLOBAL the global's word. Bounds are checked, but not dropped
// bits, so instantiation may apply active segments with it too. Returns
// 0, having written the items before it, when a global holds a word a
// function table may not take: a broken invariant (TRAP_INTERNAL), since
// constant expressions read only immutable globals, whose words were
// checked when they were made.
static b32 tableinitseg(swashm_Instance *inst, swashm_Table *t, u64 d,
                        ElemSeg *seg, u64 s, u64 n)
{
    for (u64 k = 0; k < n; k++) {
        ElemItem item = seg->items[s+k];
        u64 w = 0;
        switch (item.op) {
        case ITEM_FUNC:
            w = (u64)(uptr)inst->funcs[item.index];
            break;
        case ITEM_GLOBAL:
            w = inst->globals[item.index]->val[0];
            if (badref(inst->store, t, w)) {
                return 0;
            }
            break;
        }
        t->elems[d+k] = w;
    }
    return 1;
}


// Memories by index and i64 addresses (M7, §11.4). The M ops, which run
// in interp.cpp's memxop out of run() (h_mem.inc holds only their
// entries), load a memory's base and size from inst->mems[k] on every
// execution, through these helpers, and read an address, delta, d or n
// by the memory object's address type: u64 for an i64 memory, the low
// 32 bits for an i32 one.
// Import matching requires equal address types, so the object's type is
// the validator's. Each check is done without arithmetic that can wrap.

// v as an address or length of memory m.
static u64 memx(swashm_Memory *m, u64 v)
{
    return m->flags&SWASHM_ADDR64 ? v : (u32)v;
}

// The n bytes of an MEMX or LANEMEMX access at address a, with cell 2's
// offset, in the memory cell 3's w.lo names, or null when any byte is
// out of bounds: the check of every M access, in interp.cpp's memxop
// (§11.4), the sum formed without wrapping before any pointer.
static u8 *memxea(swashm_Instance *inst, Cell *ip, u64 a, u64 n)
{
    swashm_Memory *m = inst->mems[ip[3].w.lo];
    u64 ea;
    if (__builtin_add_overflow(memx(m, a), ip[2].k, &ea) ||
        m->size<n || ea>m->size-n) {
        return 0;
    }
    return m->base + (uptr)ea;
}

// Does [d, d+n) run past memory m's size, d by its address type? n is
// already the op's length.
static b32 memxout(swashm_Memory *m, u64 d, u64 n)
{
    d = memx(m, d);
    return d>m->size || n>m->size-d;
}

// Address a of memory m, bounds checked.
static u8 *memxp(swashm_Memory *m, u64 a)
{
    return m->base + (uptr)memx(m, a);
}

// memory.copy's n: u64 only when both sides are i64 memories, the
// narrower address type otherwise.
static u64 memxlen(swashm_Memory *d, swashm_Memory *s, u64 n)
{
    return d->flags & s->flags & SWASHM_ADDR64 ? n : (u32)n;
}

// The pages a memory.grow of v asks memory m for, or all ones when the
// limits refuse it: the memory's max (its declared max, its type's 2^16
// or 2^48 pages and the store's mempages, the least of them), and each
// of those again, compared without overflow. Nothing grows here.
static u64 memgrowpages(swashm_Memory *m, u64 v)
{
    u64 n     = memx(m, v);
    u64 pages = m->size >> 16;
    u64 limit = m->flags&SWASHM_ADDR64 ? SWASHM_MAXPAGES64 : SWASHM_MAXPAGES32;
    if (m->size>m->max || n>(m->max - m->size)>>16 ||
        pages+n>limit || pages+n>m->store->conf.mempages) {
        return ~(u64)0;                     // n < 2^48 past the first test
    }
    return n;
}

// Grow memory m by n pages, from memgrowpages, charged already: memory
// .grow's result in m's address type, the old size in pages, or -1 as
// all ones for an i64 memory, 0xffffffff for an i32 one.
static u64 memgrowx(swashm_Store *s, swashm_Memory *m, u64 n)
{
    i64 r = n==~(u64)0 ? -1 : memgrow(s, m, n);
    return r<0 ? memx(m, ~(u64)0) : (u64)r;
}


// Tables with i64 addresses (M7, §11.4): their index, d and n are u64,
// and a table never holds 2^32 or more elements (store.cpp), so a large
// index is out of bounds like any other.

// v as an index or length of table t.
static u64 tabx(swashm_Table *t, u64 v)
{
    return t->flags&SWASHM_ADDR64 ? v : (u32)v;
}

// table.copy's n: u64 only when both tables are i64, else 32 bits.
static u64 tabxlen(swashm_Table *d, swashm_Table *s, u64 n)
{
    return d->flags & s->flags & SWASHM_ADDR64 ? n : (u32)n;
}
