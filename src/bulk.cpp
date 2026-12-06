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
