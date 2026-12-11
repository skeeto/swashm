// smith_mem.cpp: smith's memories and table64: multi-memory and memory64
//
// Included by smith.cpp after smith_tail.cpp. smith_core.cpp's and
// smith_simd.cpp's generators call in here when the module allows
// MULTIMEMORY or MEMORY64 (SMITH_M7 in Module.features, chosen by the
// lead byte's bits 2-3 when SmithConfig.features has them); without
// either nothing here chooses, and 2.0 and M6 modules stay byte for
// byte what they were. Table64 rides on MEMORY64, as in swashm.h.
// - Memories (genmems): memory 0 as genmodule chose it, then with
//   MULTIMEMORY up to MAXMEMS in all, of 0-4 pages, with or without a
//   max; with MEMORY64 each is i64 half the time, its max now and then
//   past 2^16 pages (up to 2^48; not with config.diff, where growth
//   limits must agree between engines). Unless config.diff, the first ones
//   may be imported from "host" as "mem<k>", sometimes one name twice,
//   which the harness (smith.cpp's setup) resolves to one memory, so
//   that memory k and memory 0 can be the same object. All are
//   exported: "mem", "mem1", ...
// - Accesses: every load and store, scalar and SIMD (genvaddrm), picks
//   a memory and names it in the memarg (flag bit 6 and the index;
//   memory 0 too, at times, with MULTIMEMORY). Its address has the
//   memory's type: masked small, near the end of the memory, ((size <<
//   16) - c, near 2^32 or 2^64 in an empty one), or for i64 an edge at
//   or past 2^32 or near 2^64. An i64 memory's offset is now and then
//   past 2^32 or near 2^64, so that the access traps, on the bound or
//   on the overflow of address + offset.
// - memory.size, grow, fill, copy and init name their memories, with
//   operands of each one's address type: copy's length the narrower
//   of its two, init's source and length i32 (§11.4). Lengths and
//   deltas are masked small, or for i64 an edge past 2^32, 2^48 or
//   near 2^64 that fails (grow) or traps (the rest).
// - Data segments (genmdatas) go into any memory, named with flag 2
//   (memory 0 too, at times), with offsets of its type, extended
//   constants included; an i64 memory's offset is at times past 2^32,
//   which traps at instantiation.
// - Table64 (gentable64): with MEMORY64, each table is i64 half the
//   time. smith_core.cpp's and smith_tail.cpp's table operations and
//   call_indirect, return_call_indirect and the indirect prologue take
//   their indexes from tindex and lengths from tlen, of the table's
//   type, and table.copy's length is the narrower; table.init's source
//   and length are i32; active element offsets are i64.
// - The twin (smith.cpp's putbody): with MEMORY64 every function gets
//   an i64 temporary after the i32 one, for the four DYN_*64 charges
//   (putdyn64) of an i64 n: n/32 for memory bulk operations, n/4 for
//   table ones, and for memory.grow and table.grow of a 64-bit memory
//   or table, 2048 per page and n/4 when n <= limit - size, which no n
//   can overflow. The i32 grows of memory k charge as before, reading
//   memory.size of k.
// - usesmems tells which of the two the module uses, for wabt's
//   features in fuzz_diff; memcensus counts what smith -y -c holds to a
//   floor (the smith-census-m7 tests).
//
// This is free and unencumbered software released into the public domain.

static void putlimits(Buf *, i32 flags, u64 min, u64 max);  // smith.cpp
static void putconst(Buf *, i32 op, i64 k);


// Types and choices

static b32 multimem(Module *m)
{
    return m->features & SMITH_MULTIMEMORY;
}

static u8 memat(Module *m, i32 k)
{
    return m->mems[k].addr64 ? T_I64 : T_I32;
}

static u8 tableat(Module *m, i32 ti)
{
    return m->tables[ti].addr64 ? T_I64 : T_I32;
}

// The type of an active data segment's offset.
static u8 dataat(Module *m, Data *d)
{
    return m->mems[d->memory].addr64 ? T_I64 : T_I32;
}

// Memory k's growth limit in pages, as swashm's: its max, the type's,
// and the harness's mempages.
static u64 memcapk(Module *m, i32 k)
{
    Mem *mm  = m->mems + k;
    u64  max = mm->hasmax ? mm->max : mm->addr64 ? (u64)1<<48 : 65536;
    return max<(u64)SMITH_MEMPAGES ? max : (u64)SMITH_MEMPAGES;
}

// A memory of address type t (any when 0), or -1.
static i32 pickmem(Gen *g, u8 t)
{
    Module *m = g->m;
    i32     n = 0;
    for (i32 k = 0; k < m->nmems; k++) {
        n += !t || memat(m, k)==t;
    }
    if (!n) {
        return -1;
    }
    i32 j = choose(g->s, n);
    for (i32 k = 0; k < m->nmems; k++) {
        if ((!t || memat(m, k)==t) && !j--) return k;
    }
    return -1;
}

// A table of address type at, or -1. Without table64, the same choice
// as smith_core.cpp's picktable(g, 0).
static i32 picktableat(Gen *g, u8 at)
{
    Module *m = g->m;
    i32     n = 0;
    for (i32 i = 0; i < m->ntables; i++) {
        n += tableat(m, i) == at;
    }
    if (!n) {
        return -1;
    }
    i32 j = choose(g->s, n);
    for (i32 i = 0; i < m->ntables; i++) {
        if (tableat(m, i)==at && !j--) return i;
    }
    return -1;
}

// Ins.mem for an access to memory k: named but for memory 0, which
// MULTIMEMORY names at times too.
static i32 memref(Gen *g, i32 k)
{
    if (k) {
        return k + 1;
    }
    return multimem(g->m) && chance(g->s, 15);
}

// i64.and with a mask from the list, unless the input says otherwise.
static void genmask64(Gen *g, u64 *masks, i32 n, i32 rawpct)
{
    if (!chance(g->s, rawpct)) {
        emit(g, 0x42, 0, 0, (i64)masks[choose(g->s, n)]);
        push(g, T_I64);
        emit(g, 0x83);
        pop(g, T_I64);
    }
}

// An i64 constant from the list, pushed.
static void genedge64(Gen *g, u64 *edges, i32 n)
{
    emit(g, 0x42, 0, 0, (i64)edges[choose(g->s, n)]);
    push(g, T_I64);
}


// Module structure

// With M7, the memories: memory 0 as genmodule chose it, then with
// MULTIMEMORY more; with MEMORY64 i64 ones; unless config.diff, the
// first ones imported, at times one name twice.
static void genmems(Module *m, Src *s)
{
    if (!(m->features & SMITH_M7) || !m->hasmem) {
        return;
    }
    i32 n     = multimem(m) ? 1 + choose(s, MAXMEMS) : 1;
    i32 names = 0;
    for (i32 i = 0; i < n; i++) {
        Mem *mm  = m->mems + i;
        b32  imp = !m->cfg.diff && i==m->nmemimp && chance(s, 35);
        if (imp && i && chance(s, 40)) {
            *mm = m->mems[choose(s, i)];        // an import again
            m->nmemimp++;
            continue;
        }
        if (!i) {
            mm->min    = m->memmin;
            mm->hasmax = m->memhasmax;
            mm->max    = m->memmax;
        } else {
            mm->min    = chance(s, 15) ? 0 : 1 + (u64)choose(s, 3);
            mm->hasmax = m->cfg.diff || chance(s, 50);
            mm->max    = mm->min + (u64)choose(s, 5);
        }
        mm->addr64 = (m->features & SMITH_MEMORY64) && chance(s, 50);
        // Not with config.diff: the engines' growth limits must agree,
        // and swashm's is SMITH_MEMPAGES, the others' the max
        if (mm->hasmax && !m->cfg.diff && chance(s, 10)) {
            static u64 bigs[] = {65536, 65537, (u64)1<<32, (u64)1<<48};
            mm->max = bigs[mm->addr64 ? choose(s, countof(bigs)) : 0];
        }
        mm->imported = imp;
        mm->name     = names;
        names       += imp;
        m->nmemimp  += imp;
    }
    m->nmems = n;
}

// With MEMORY64, table64 for some tables.
static void gentable64(Module *m, Src *s)
{
    if (!(m->features & SMITH_MEMORY64)) {
        return;
    }
    for (i32 i = 0; i < m->ntables; i++) {
        m->tables[i].addr64 = chance(s, 50);
    }
}

static void genoffset(Module *, Src *, Cexpr *, u8 t, u64 offset);

// With M7, the data segments, into any memory.
static void genmdatas(Module *m, Src *s)
{
    if (!(m->features & SMITH_M7) || !m->nmems) {
        return;
    }
    m->ndatas = choose(s, MAXDATAS+1);
    for (i32 i = 0; i < m->ndatas; i++) {
        Data *d = m->datas + i;
        d->mode = chance(s, 50) ? SEG_PASSIVE : SEG_ACTIVE;
        d->len  = choose(s, MAXDATALEN+1);
        for (i32 k = 0; k < d->len; k++) {
            d->bytes[k] = (u8)takebits(s, 1);
        }
        if (d->mode != SEG_ACTIVE) {
            continue;
        }
        d->memory = multimem(m) ? choose(s, m->nmems) : 0;
        d->named  = d->memory || chance(s, 20);
        u8  t     = dataat(m, d);
        i64 room  = (i64)m->mems[d->memory].min*65536;
        d->len    = d->len<=room ? d->len : (i32)room;
        room     -= d->len;
        d->offset = (u64)choose(s, (i32)(room<65535 ? room : 65535) + 1);
        if (t==T_I64 && chance(s, 4)) {
            static u64 far[] = {
                (u64)1<<32, ~(u64)0, ~(u64)0 - 15, (u64)1<<63,
            };
            d->offset = far[choose(s, countof(far))];   // traps
        }
        if ((m->features & SMITH_EXTCONST) && chance(s, 50)) {
            genoffset(m, s, &d->off, t, d->offset);
        }
    }
}

// Which of MULTIMEMORY and MEMORY64 the module uses: more than one
// memory or a memarg's memory index (memory 0's too), and any 64-bit
// memory or table.
static u32 usesmems(Module *m)
{
    u32 r = 0;
    if (!(m->features & SMITH_M7)) {
        return r;
    }
    r |= m->nmems>1 ? (u32)SMITH_MULTIMEMORY : 0;
    for (i32 k = 0; k < m->nmems; k++) {
        r |= m->mems[k].addr64 ? (u32)SMITH_MEMORY64 : 0;
    }
    for (i32 i = 0; i < m->ntables; i++) {
        r |= m->tables[i].addr64 ? (u32)SMITH_MEMORY64 : 0;
    }
    for (i32 i = 0; i < m->nfuncs; i++) {
        Func *f = m->funcs + i;
        for (i32 k = 0; k < f->len; k++) {
            r |= f->code[k].mem ? (u32)SMITH_MULTIMEMORY : 0;
        }
    }
    return r;
}


// Accesses

// An address into memory k, of its type, pushed: smith_core.cpp's
// masked one for i32, the same masks for i64; else, nearpct percent of
// the time, near the end of the memory, (memory.size << 16) - c; or for
// i64 an edge at or past 2^32 or near 2^64.
static void genmaddr(Gen *g, i32 k, i32 d, i32 nearpct)
{
    Src *s = g->s;
    u8   t = memat(g->m, k);
    b32  w = t == T_I64;
    if (chance(s, nearpct)) {
        emit(g, 0x3f, k);
        emit(g, w ? 0x42 : 0x41, 0, 0, 16);
        emit(g, w ? 0x86 : 0x74);                   // shl
        emit(g, w ? 0x42 : 0x41, 0, 0, choose(s, 40));
        emit(g, w ? 0x7d : 0x6b);                   // sub
        push(g, t);
        return;
    } else if (!w) {
        genaddr(g, d);
        return;
    } else if (chance(s, 8)) {
        static u64 edges[] = {
            0xffffffff, 0x100000000, 0x100000008, 0xfffffffffffffff8,
            0xffffffffffffffff, 0x8000000000000000, 0xffffffff00000000,
        };
        genedge64(g, edges, countof(edges));
        return;
    }
    static u64 masks[] = {0xff, 0x3ff, 0xfff, 0xffff};
    genexpr(g, T_I64, d-1);
    genmask64(g, masks, countof(masks), 15);
}

// A memarg offset for memory k: an i32 memory's as smith_core.cpp's;
// an i64 memory's at times past 2^32, near 2^64, near the end of the
// memory, or anything.
static i64 genmoffset(Gen *g, i32 k)
{
    Src *s = g->s;
    if (memat(g->m, k)==T_I32 || !chance(s, 15)) {
        return chance(s, 5) ? (i64)(u32)takebits(s, 4) : choose(s, 33);
    }
    switch (choose(s, 4)) {
    case 0:  return (i64)takebits(s, 8);
    case 1:  return (i64)(~(u64)0 - (u64)choose(s, 64));
    case 2:  return (i64)(((u64)1<<32) + (u64)choose(s, 64));
    }
    return (i64)(g->m->mems[k].min*65536 - (u64)choose(s, 16));
}

// A load (its value left for the caller to push) or a store of the
// operation, into any memory.
static void genmaccess(Gen *g, MemOp *op, b32 store, i32 d)
{
    i32 k = pickmem(g, 0);
    u8  t = memat(g->m, k);
    genmaddr(g, k, d, 10);
    if (store) {
        genexpr(g, op->t, d-1);
    }
    i32  align  = choose(g->s, op->align+1);
    i64  offset = genmoffset(g, k);
    Ins *in     = emit(g, op->op, align, 0, offset);
    in->mem     = memref(g, k);
    if (store) {
        pop(g, op->t);
    }
    pop(g, t);
}

// The address and memarg of a SIMD access (smith_simd.cpp's genvaddr).
static Vmemarg genvaddrm(Gen *g, SimdRange *r, i32 d)
{
    Vmemarg ma = {};
    i32     k  = pickmem(g, 0);
    ma.align   = choose(g->s, r->align + 1);
    ma.at      = memat(g->m, k);
    genmaddr(g, k, d, 30);
    ma.offset  = genmoffset(g, k);
    ma.mem     = memref(g, k);
    return ma;
}

static void genmsize(Gen *g, u8 t)
{
    i32 k = pickmem(g, t);
    if (k < 0) {
        genleaf(g, t);
        return;
    }
    emit(g, 0x3f, k);
    push(g, t);
}

static void genmgrow(Gen *g, u8 t, i32 d)
{
    static u32 masks[]   = {0, 1, 3};
    static u64 masks64[] = {0, 1, 3};
    static u64 huge[]    = {
        (u64)1<<48, ((u64)1<<48) + 1, 65536, (u64)1<<32,
        0xffffffffffffffff, 0x8000000000000000,
    };
    Module *m = g->m;
    i32     k = pickmem(g, t);
    if (k < 0) {
        genleaf(g, t);
        return;
    }
    if (t == T_I32) {
        genexpr(g, t, d-1);
        genmask(g, masks, countof(masks), 3);
    } else if (chance(g->s, 10)) {
        genedge64(g, huge, countof(huge));      // fails, uncharged
    } else {
        genexpr(g, t, d-1);
        genmask64(g, masks64, countof(masks64), 3);
    }
    i32 dyn = t==T_I64 ? DYN_MEMGROW64 : DYN_MEMGROW;
    emit(g, OP_DYN, dyn, k, (i64)memcapk(m, k));
    emit(g, 0x40, k);
}

// A memory bulk operation's length of type t.
static void genmlen(Gen *g, u8 t, i32 d)
{
    static u64 large[] = {15, 255, 4095};
    static u64 edges[] = {
        0xffffffff, 0x100000000, 0xffffffffffffffff, 0x8000000000000000,
    };
    if (t == T_I32) {
        genlen(g, d, 1);
    } else if (chance(g->s, 6)) {
        genedge64(g, edges, countof(edges));    // traps
    } else {
        genexpr(g, T_I64, d-1);
        genmask64(g, large, countof(large), 5);
    }
}

static void genmfill(Gen *g, i32 d)
{
    i32 k = pickmem(g, 0);
    u8  t = memat(g->m, k);
    genmaddr(g, k, d, 10);
    genexpr(g, T_I32, d-1);
    genmlen(g, t, d);
    emit(g, OP_DYN, t==T_I64 ? DYN_BULK64 : DYN_BULK);
    emit(g, 0xfc0b, k);
    g->sp -= 3;
}

static void genmcopy(Gen *g, i32 d)
{
    i32 dst = pickmem(g, 0);
    i32 src = pickmem(g, 0);
    b32 w   = memat(g->m, dst)==T_I64 && memat(g->m, src)==T_I64;
    genmaddr(g, dst, d, 10);
    genmaddr(g, src, d, 10);
    genmlen(g, w ? T_I64 : T_I32, d);           // the narrower
    emit(g, OP_DYN, w ? DYN_BULK64 : DYN_BULK);
    emit(g, 0xfc0a, dst, src);
    g->sp -= 3;
}

static void genminit(Gen *g, i32 d)
{
    static u32 masks[] = {7, 31};
    i32 k = pickmem(g, 0);
    genmaddr(g, k, d, 10);
    genexpr(g, T_I32, d-1);                     // i32 whatever the memory
    genmask(g, masks, countof(masks), 10);
    genlen(g, d, 0);
    emit(g, OP_DYN, DYN_BULK);
    emit(g, 0xfc08, choose(g->s, g->m->ndatas), k);
    g->sp -= 3;
}


// Table64

// An index into table ti, of its type, pushed: smith_core.cpp's
// genindex for i32, the same masks for i64, else an edge at or past
// 2^32, always out of bounds. Returns the type.
static u8 tindex(Gen *g, i32 ti, i32 d)
{
    static u64 masks[] = {7, 15, 31};
    static u64 edges[] = {
        0xffffffff, 0x100000000, 0x100000001, 0xffffffffffffffff,
        0x8000000000000000,
    };
    u8 t = tableat(g->m, ti);
    if (t == T_I32) {
        genindex(g, d);
    } else if (chance(g->s, 8)) {
        genedge64(g, edges, countof(edges));
    } else {
        genexpr(g, T_I64, d-1);
        genmask64(g, masks, countof(masks), 10);
    }
    return t;
}

// A table bulk operation's length of type t.
static void tlen(Gen *g, u8 t, i32 d)
{
    static u64 small[] = {3, 7, 15, 31};
    static u64 edges[] = {0x100000000, 0xffffffffffffffff};
    if (t == T_I32) {
        genlen(g, d, 0);
    } else if (chance(g->s, 5)) {
        genedge64(g, edges, countof(edges));
    } else {
        genexpr(g, T_I64, d-1);
        genmask64(g, small, countof(small), 5);
    }
}

// table.grow's delta for table64 ti, pushed, and its dynamic charge.
static void gentgrow64(Gen *g, i32 ti, i32 d)
{
    static u64 masks[] = {0, 3, 7, 15};
    static u64 huge[]  = {
        (u64)1<<32, 0xffffffffffffffff, 4097, 0x8000000000000000,
    };
    if (chance(g->s, 8)) {
        genedge64(g, huge, countof(huge));      // fails, uncharged
    } else {
        genexpr(g, T_I64, d-1);
        genmask64(g, masks, countof(masks), 3);
    }
    Table *t = g->m->tables + ti;
    emit(g, OP_DYN, DYN_TABGROW64, ti, (i64)tablecap(t));
}


// Encoding

// A memarg: the alignment, with flag bit 6 and the memory index when
// the instruction names one (Ins.mem), and the offset.
static void putmemarg(Buf *b, Ins *in)
{
    putuleb(b, (u32)in->a | (in->mem ? 0x40u : 0));
    if (in->mem) {
        putuleb(b, (u32)(in->mem - 1));
    }
    putuleb(b, (u64)in->k);
}

static void putmemtype(Buf *b, Mem *mm)
{
    putlimits(b, mm->hasmax | mm->addr64<<2, mm->min, mm->max);
}

// The memory imports, after the functions in the import section.
static void putmemimports(Buf *b, Module *m)
{
    for (i32 i = 0; i < m->nmemimp; i++) {
        putname(b, "host", -1);
        putname(b, "mem", m->mems[i].name);
        putbyte(b, 2);
        putmemtype(b, m->mems+i);
    }
}

// The memory section's contents; whether there are any.
static b32 putmemsec(Buf *b, Module *m)
{
    i32 n = m->nmems - m->nmemimp;
    if (n) {
        putuleb(b, (u64)n);
        for (i32 i = m->nmemimp; i < m->nmems; i++) {
            putmemtype(b, m->mems+i);
        }
    }
    return n > 0;
}

// The twin's code for a charge on an i64 n on top of the stack, with
// the i64 temporary tmp: count += charge(n), leaving n in place. A grow
// charges when n <= limit - size, its size at most the limit.
static void putdyn64(Buf *b, Ins *in, i32 count, i32 tmp)
{
    putbyte(b, 0x21);  putuleb(b, (u32)tmp);    // local.set tmp
    putbyte(b, 0x23);  putuleb(b, (u32)count);
    putbyte(b, 0x20);  putuleb(b, (u32)tmp);
    switch (in->a) {
    case DYN_BULK64:
        putconst(b, 0x42, 5);
        putbyte(b, 0x88);                       // i64.shr_u
        break;
    case DYN_TABLE64:
        putconst(b, 0x42, 2);
        putbyte(b, 0x88);
        break;
    case DYN_MEMGROW64:
    case DYN_TABGROW64:
        if (in->a == DYN_MEMGROW64) {
            putconst(b, 0x42, 11);
            putbyte(b, 0x86);                   // i64.shl: 2048 per page
        } else {
            putconst(b, 0x42, 2);
            putbyte(b, 0x88);
        }
        putconst(b, 0x42, 0);
        putconst(b, 0x42, in->k);
        if (in->a == DYN_MEMGROW64) {
            putbyte(b, 0x3f);  putuleb(b, (u32)in->b);
        } else {
            putbyte(b, 0xfc);  putuleb(b, 16);  putuleb(b, (u32)in->b);
        }
        putbyte(b, 0x7d);                       // limit - size
        putbyte(b, 0x20);  putuleb(b, (u32)tmp);
        putbyte(b, 0x5a);                       // i64.ge_u
        putbyte(b, 0x1b);                       // select
        break;
    }
    putbyte(b, 0x7c);
    putbyte(b, 0x24);  putuleb(b, (u32)count);
    putbyte(b, 0x20);  putuleb(b, (u32)tmp);
}


#ifdef SMITH_MAIN
// The census (smith -y -c)

// The SIMD memory opcodes: loads, store, lanes, zero loads.
static i32 vmemops[] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 84, 85, 86, 87, 88, 89, 90, 91,
    92, 93,
};

enum {
    C_ACCESSX = 0,                  // 0x28-0x3e naming memory 1+
    C_ACCESS64 = C_ACCESSX + 23,    // 0x28-0x3e on an i64 memory
    C_VX       = C_ACCESS64 + 23,   // vmemops naming memory 1+
    C_V64      = C_VX + countof(vmemops),
    C_ITEMS    = C_V64 + countof(vmemops),
    C_SIZEX = C_ITEMS, C_SIZE64, C_GROWX, C_GROW64, C_FILLX, C_FILL64,
    C_COPYX, C_COPYMIX, C_COPY64, C_INITX, C_INIT64, C_NAMED0, C_FAROFF,
    C_MULTI, C_MEM64, C_ZEROPAGE, C_DATAX, C_DATA0, C_DATA64, C_TABLE64,
    C_CALLI64, C_TCALLI64, C_TGET64, C_TSET64, C_TSIZE64, C_TGROW64,
    C_TFILL64, C_TCOPY64, C_TCOPYMIX, C_TINIT64, C_ELEM64, C_EXT64,
    C_IMPORTED, C_TWICE,            // never with config.diff
    NMEMCENSUS
};

static char const *censusnames[] = {
    "memory.size of memory 1+", "memory.size of i64", "memory.grow of 1+",
    "memory.grow of i64", "memory.fill of 1+", "memory.fill of i64",
    "memory.copy between memories", "memory.copy between i32 and i64",
    "memory.copy of i64", "memory.init of 1+", "memory.init of i64",
    "memargs naming memory 0", "i64 offsets past 2^32",
    "modules of memories 2+", "modules of i64 memories",
    "memories of 0 pages", "data segments of memory 1+",
    "data segments naming memory 0", "data segments of i64",
    "modules of table64", "call_indirect of table64",
    "return_call_indirect of table64", "table.get of table64",
    "table.set of table64", "table.size of table64",
    "table.grow of table64", "table.fill of table64",
    "table.copy of table64", "table.copy between i32 and i64",
    "table.init of table64", "element segments of table64",
    "extended constant i64 offsets", "modules of imported memories",
    "modules importing a memory twice",
};
static_assert(countof(censusnames) == NMEMCENSUS - C_ITEMS);

struct MemCensus {
    char const *what;               // 0: not counted in this configuration
    i32         op;                 // the opcode, or -1
};

static MemCensus memcensusitem(SmithConfig cfg, i32 i)
{
    MemCensus r = {};
    r.op = -1;
    if (i < C_ACCESS64) {
        r.what = "load or store naming memory 1+,";
        r.op   = 0x28 + i - C_ACCESSX;
    } else if (i < C_VX) {
        r.what = "load or store of i64,";
        r.op   = 0x28 + i - C_ACCESS64;
    } else if (i < C_V64) {
        r.what = "SIMD load or store naming memory 1+, 0xfd";
        r.op   = vmemops[i - C_VX];
    } else if (i < C_ITEMS) {
        r.what = "SIMD load or store of i64, 0xfd";
        r.op   = vmemops[i - C_V64];
    } else if (i<C_IMPORTED || !cfg.diff) {
        r.what = censusnames[i - C_ITEMS];
    }
    return r;
}

// Add the module's census counts.
static void memcensus(Module *m, i64 *c)
{
    if (!(m->features & SMITH_M7)) {
        return;
    }
    b32 multi = m->nmems > 1;
    b32 mem64 = 0;
    b32 tab64 = 0;
    b32 twice = 0;
    for (i32 k = 0; k < m->nmems; k++) {
        Mem *mm = m->mems + k;
        mem64 |= mm->addr64;
        c[C_ZEROPAGE] += !mm->min;
        for (i32 j = 0; j < k; j++) {
            twice |= mm->imported && m->mems[j].name==mm->name;
        }
    }
    for (i32 i = 0; i < m->ntables; i++) {
        tab64 |= m->tables[i].addr64;
    }
    c[C_MULTI]    += multi;
    c[C_MEM64]    += mem64;
    c[C_TABLE64]  += tab64;
    c[C_IMPORTED] += m->nmemimp > 0;
    c[C_TWICE]    += twice;
    for (i32 i = 0; i < m->ndatas; i++) {
        Data *d = m->datas + i;
        if (d->mode == SEG_ACTIVE) {
            c[C_DATAX]  += d->memory > 0;
            c[C_DATA0]  += d->named && !d->memory;
            c[C_DATA64] += dataat(m, d) == T_I64;
            c[C_EXT64]  += d->off.n && dataat(m, d)==T_I64;
        }
    }
    for (i32 i = 0; i < m->nelems; i++) {
        Elem *e = m->elems + i;
        if (e->mode == SEG_ACTIVE) {
            b32 w = tableat(m, e->table) == T_I64;
            c[C_ELEM64] += w;
            c[C_EXT64]  += e->off.n && w;
        }
    }
    for (i32 f = 0; f < m->nfuncs; f++) {
        Func *fn = m->funcs + f;
        for (i32 i = 0; i < fn->len; i++) {
            Ins *in = fn->code + i;
            i32  op = in->op;
            i32  k  = in->mem ? in->mem-1 : 0;
            b32  ma = op>=0x28 && op<=0x3e;     // has a memarg
            if (ma) {
                c[C_ACCESSX  + op - 0x28] += k > 0;
                c[C_ACCESS64 + op - 0x28] += m->mems[k].addr64;
            } else if (op >= OP_SIMD) {
                for (i32 j = 0; j < countof(vmemops); j++) {
                    if (op-OP_SIMD == vmemops[j]) {
                        c[C_VX  + j] += k > 0;
                        c[C_V64 + j] += m->mems[k].addr64;
                        ma = 1;
                    }
                }
            }
            if (ma) {
                c[C_NAMED0] += in->mem == 1;
                c[C_FAROFF] += m->mems[k].addr64 && (u64)in->k>>32;
            }
            switch (op) {
            case 0x3f:
                c[C_SIZEX]  += in->a > 0;
                c[C_SIZE64] += m->mems[in->a].addr64;
                break;
            case 0x40:
                c[C_GROWX]  += in->a > 0;
                c[C_GROW64] += m->mems[in->a].addr64;
                break;
            case 0xfc0b:
                c[C_FILLX]  += in->a > 0;
                c[C_FILL64] += m->mems[in->a].addr64;
                break;
            case 0xfc0a:
                c[C_COPYX]   += in->a != in->b;
                c[C_COPYMIX] += memat(m, in->a) != memat(m, in->b);
                c[C_COPY64]  += m->mems[in->a].addr64 &&
                                m->mems[in->b].addr64;
                break;
            case 0xfc08:
                c[C_INITX]  += in->b > 0;
                c[C_INIT64] += m->mems[in->b].addr64;
                break;
            case 0x11: c[C_CALLI64]  += m->tables[in->b].addr64;  break;
            case 0x13: c[C_TCALLI64] += m->tables[in->b].addr64;  break;
            case 0x25: c[C_TGET64]   += m->tables[in->a].addr64;  break;
            case 0x26: c[C_TSET64]   += m->tables[in->a].addr64;  break;
            case 0xfc10: c[C_TSIZE64] += m->tables[in->a].addr64; break;
            case 0xfc0f: c[C_TGROW64] += m->tables[in->a].addr64; break;
            case 0xfc11: c[C_TFILL64] += m->tables[in->a].addr64; break;
            case 0xfc0e:
                c[C_TCOPY64]  += m->tables[in->a].addr64 &&
                                 m->tables[in->b].addr64;
                c[C_TCOPYMIX] += tableat(m, in->a) != tableat(m, in->b);
                break;
            case 0xfc0c: c[C_TINIT64] += m->tables[in->b].addr64; break;
            }
        }
    }
}
#endif
