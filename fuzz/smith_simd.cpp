// smith_simd.cpp: smith's SIMD, the 236 0xfd instructions of Wasm 2.0,
// and the 20 of 3.0's relaxed SIMD
//
// Included by smith.cpp after smith_core.cpp, whose generator calls in
// here when the module allows SIMD (Module.simd, the first choice):
// - v128 is a value type like the rest (valtype), so it appears in
//   params, results, locals, globals, block types, branch values,
//   select and calls, all through smith_core.cpp's generic paths.
// - gensimd yields a v128 through any of the 2.0 instructions with a
//   v128 result, or a scalar through the lane extractions and the tests
//   (any_true, all_true, bitmask). The table below has every opcode
//   with its shape; a class is chosen first, by weight, then an opcode
//   of the class, so shuffles and lane operations are not drowned by
//   the 130 binary operators, while the unary and binary classes weigh
//   enough that none of their opcodes is starved: v128 is as likely as
//   a number, a v128 expression is more often an operation than a
//   leaf, and the smith-census test holds every opcode to a floor.
// - Immediates are always valid: lanes below the lane count, alignment
//   up to the natural one, shuffle lanes below 32.
// - Constants (v128.const, global initializers) come lane by lane from
//   pools of edges for one lane shape: NaN payloads, signaling NaNs, -0,
//   infinities, denormals, the bounds of every integer width, the
//   saturation bounds of narrow and trunc_sat, rounding ties; or splat,
//   or raw bytes. Shift counts favor the edges around each lane width.
// - Loads and stores take smith_core.cpp's masked addresses, or the
//   last bytes of memory, (memory.size << 16) - k, with a small offset,
//   so that accesses straddle the bound.
// - With config.diff, every float operation whose NaN payload is open
//   (arithmetic, sqrt, min, max, rounding, demote, promote) has its
//   result made comparable through a v128 scratch local (canonv):
//   mostly strict, its operands' NaN lanes made canonical first, so any
//   NaN lane but +-canonical in the result still differs; else loose,
//   each arithmetic NaN lane made canonical, so only a non-arithmetic
//   NaN still differs. pmin, pmax, abs and neg work on the bits and
//   keep them.
// - With relaxed SIMD (SMITH_RELAXEDSIMD in Module.features, M8), the
//   table's relaxed rows join their classes: the opcodes 256-275, unary,
//   binary and ternary, chosen as any other, each adding 1 to its
//   class's weight (genvclass). Without it no relaxed row counts in any
//   choice, so every choice means what it meant before.
//   Under config.diff only the 14 that alias a 2.0 instruction (§11.5)
//   take part: madd and nmadd are unfused in swashm and fused in wabt
//   1.0.42, and wabt's i32x4 dot product's add form is wrong even on
//   small inputs (all ones, c 0, give 0x00020402 a lane, not 4). Its
//   i16x8 dot product agrees with swashm's (a and b signed, wrapping),
//   but it stays out too, so smith's choices under config.diff mean
//   what they meant at M8.
//   Relaxed min and max have min's and max's open NaN, made comparable
//   as theirs are.
// The instrumented twin needs nothing here: every SIMD instruction costs
// 1 (§6.6) and none charges dynamically, so smith.cpp's region costs
// count them like any other.
//
// This is free and unencumbered software released into the public domain.

enum {
    V_UN,                           // v128 -> v128
    V_BIN,                          // v128 v128 -> v128
    V_TERN,                         // v128 v128 v128 -> v128
    V_TEST,                         // v128 -> i32
    V_SHIFT,                        // v128 i32 -> v128
    V_SPLAT,                        // t -> v128
    V_EXTRACT,                      // v128 -> t, lane
    V_REPLACE,                      // v128 t -> v128, lane
    V_SHUFFLE,                      // v128 v128 -> v128, 16 lanes
    V_CONST,                        // -> v128, 16 bytes
    V_LOAD,                         // i32 -> v128, memarg
    V_LOADLANE,                     // i32 v128 -> v128, memarg, lane
    V_STORE,                        // i32 v128 ->, memarg
    V_STORELANE,                    // i32 v128 ->, memarg, lane
    NVCLASS
};

// The weight of each class where it can yield the requested type.
static u8 vweights[NVCLASS] = {
    24, 64, 2, 3, 9, 6, 3, 6, 3, 1, 3, 2, 3, 2,
};

struct SimdRange {
    i32 first;
    i32 last;
    u8  cls;
    u8  t;                          // splat, extract, replace: the scalar
    u8  lanes;                      // lane immediates: the lane count
    u8  align;                      // memory: the natural alignment, log2
    u8  nan;                        // 32, 64: an open NaN in f32/f64 lanes
};

static SimdRange vops[] = {
    {  0,   0, V_LOAD,      0,     0,  4, 0},   // v128.load
    {  1,   6, V_LOAD,      0,     0,  3, 0},   // load8x8_s .. load32x2_u
    {  7,   7, V_LOAD,      0,     0,  0, 0},   // load8_splat
    {  8,   8, V_LOAD,      0,     0,  1, 0},
    {  9,   9, V_LOAD,      0,     0,  2, 0},
    { 10,  10, V_LOAD,      0,     0,  3, 0},   // load64_splat
    { 11,  11, V_STORE,     0,     0,  4, 0},   // v128.store
    { 12,  12, V_CONST,     0,     0,  0, 0},
    { 13,  13, V_SHUFFLE,   0,     0,  0, 0},
    { 14,  14, V_BIN,       0,     0,  0, 0},   // i8x16.swizzle
    { 15,  17, V_SPLAT,     T_I32, 0,  0, 0},   // i8x16 .. i32x4.splat
    { 18,  18, V_SPLAT,     T_I64, 0,  0, 0},
    { 19,  19, V_SPLAT,     T_F32, 0,  0, 0},
    { 20,  20, V_SPLAT,     T_F64, 0,  0, 0},
    { 21,  22, V_EXTRACT,   T_I32, 16, 0, 0},   // i8x16.extract_lane_s, _u
    { 23,  23, V_REPLACE,   T_I32, 16, 0, 0},
    { 24,  25, V_EXTRACT,   T_I32, 8,  0, 0},
    { 26,  26, V_REPLACE,   T_I32, 8,  0, 0},
    { 27,  27, V_EXTRACT,   T_I32, 4,  0, 0},
    { 28,  28, V_REPLACE,   T_I32, 4,  0, 0},
    { 29,  29, V_EXTRACT,   T_I64, 2,  0, 0},
    { 30,  30, V_REPLACE,   T_I64, 2,  0, 0},
    { 31,  31, V_EXTRACT,   T_F32, 4,  0, 0},
    { 32,  32, V_REPLACE,   T_F32, 4,  0, 0},
    { 33,  33, V_EXTRACT,   T_F64, 2,  0, 0},
    { 34,  34, V_REPLACE,   T_F64, 2,  0, 0},
    { 35,  76, V_BIN,       0,     0,  0, 0},   // comparisons
    { 77,  77, V_UN,        0,     0,  0, 0},   // v128.not
    { 78,  81, V_BIN,       0,     0,  0, 0},   // and, andnot, or, xor
    { 82,  82, V_TERN,      0,     0,  0, 0},   // v128.bitselect
    { 83,  83, V_TEST,      T_I32, 0,  0, 0},   // v128.any_true
    { 84,  84, V_LOADLANE,  0,     16, 0, 0},   // v128.load8_lane
    { 85,  85, V_LOADLANE,  0,     8,  1, 0},
    { 86,  86, V_LOADLANE,  0,     4,  2, 0},
    { 87,  87, V_LOADLANE,  0,     2,  3, 0},
    { 88,  88, V_STORELANE, 0,     16, 0, 0},   // v128.store8_lane
    { 89,  89, V_STORELANE, 0,     8,  1, 0},
    { 90,  90, V_STORELANE, 0,     4,  2, 0},
    { 91,  91, V_STORELANE, 0,     2,  3, 0},
    { 92,  92, V_LOAD,      0,     0,  2, 0},   // v128.load32_zero
    { 93,  93, V_LOAD,      0,     0,  3, 0},   // v128.load64_zero
    { 94,  94, V_UN,        0,     0,  0, 32},  // f32x4.demote_f64x2_zero
    { 95,  95, V_UN,        0,     0,  0, 64},  // f64x2.promote_low_f32x4
    { 96,  98, V_UN,        0,     0,  0, 0},   // i8x16.abs, neg, popcnt
    { 99, 100, V_TEST,      T_I32, 0,  0, 0},   // all_true, bitmask
    {101, 102, V_BIN,       0,     0,  0, 0},   // i8x16.narrow_i16x8_*
    {103, 106, V_UN,        0,     0,  0, 32},  // f32x4.ceil .. nearest
    {107, 109, V_SHIFT,     0,     0,  0, 0},
    {110, 115, V_BIN,       0,     0,  0, 0},   // i8x16.add .. sub_sat_u
    {116, 117, V_UN,        0,     0,  0, 64},  // f64x2.ceil, floor
    {118, 121, V_BIN,       0,     0,  0, 0},   // i8x16.min_s .. max_u
    {122, 122, V_UN,        0,     0,  0, 64},  // f64x2.trunc
    {123, 123, V_BIN,       0,     0,  0, 0},   // i8x16.avgr_u
    {124, 129, V_UN,        0,     0,  0, 0},   // extadd_pairwise, abs, neg
    {130, 130, V_BIN,       0,     0,  0, 0},   // i16x8.q15mulr_sat_s
    {131, 132, V_TEST,      T_I32, 0,  0, 0},
    {133, 134, V_BIN,       0,     0,  0, 0},   // i16x8.narrow_i32x4_*
    {135, 138, V_UN,        0,     0,  0, 0},   // i16x8.extend_*
    {139, 141, V_SHIFT,     0,     0,  0, 0},
    {142, 147, V_BIN,       0,     0,  0, 0},
    {148, 148, V_UN,        0,     0,  0, 64},  // f64x2.nearest
    {149, 153, V_BIN,       0,     0,  0, 0},   // i16x8.mul .. max_u
    {155, 159, V_BIN,       0,     0,  0, 0},   // avgr_u, extmul
    {160, 161, V_UN,        0,     0,  0, 0},   // i32x4.abs, neg
    {163, 164, V_TEST,      T_I32, 0,  0, 0},
    {167, 170, V_UN,        0,     0,  0, 0},   // i32x4.extend_*
    {171, 173, V_SHIFT,     0,     0,  0, 0},
    {174, 174, V_BIN,       0,     0,  0, 0},   // i32x4.add
    {177, 177, V_BIN,       0,     0,  0, 0},   // i32x4.sub
    {181, 186, V_BIN,       0,     0,  0, 0},   // mul .. dot_i16x8_s
    {188, 191, V_BIN,       0,     0,  0, 0},   // i32x4.extmul
    {192, 193, V_UN,        0,     0,  0, 0},   // i64x2.abs, neg
    {195, 196, V_TEST,      T_I32, 0,  0, 0},
    {199, 202, V_UN,        0,     0,  0, 0},   // i64x2.extend_*
    {203, 205, V_SHIFT,     0,     0,  0, 0},
    {206, 206, V_BIN,       0,     0,  0, 0},   // i64x2.add
    {209, 209, V_BIN,       0,     0,  0, 0},   // i64x2.sub
    {213, 223, V_BIN,       0,     0,  0, 0},   // mul, comparisons, extmul
    {224, 225, V_UN,        0,     0,  0, 0},   // f32x4.abs, neg
    {227, 227, V_UN,        0,     0,  0, 32},  // f32x4.sqrt
    {228, 233, V_BIN,       0,     0,  0, 32},  // f32x4.add .. max
    {234, 235, V_BIN,       0,     0,  0, 0},   // f32x4.pmin, pmax
    {236, 237, V_UN,        0,     0,  0, 0},   // f64x2.abs, neg
    {239, 239, V_UN,        0,     0,  0, 64},  // f64x2.sqrt
    {240, 245, V_BIN,       0,     0,  0, 64},  // f64x2.add .. max
    {246, 247, V_BIN,       0,     0,  0, 0},   // f64x2.pmin, pmax
    {248, 255, V_UN,        0,     0,  0, 0},   // trunc_sat, convert

    // Relaxed SIMD (3.0, M8): ranges from VRELAXED on
    {256, 256, V_BIN,       0,     0,  0, 0},   // i8x16.relaxed_swizzle
    {257, 260, V_UN,        0,     0,  0, 0},   // i32x4.relaxed_trunc_*
    {261, 262, V_TERN,      0,     0,  0, 32},  // f32x4.relaxed_madd, nmadd
    {263, 264, V_TERN,      0,     0,  0, 64},  // f64x2.relaxed_madd, nmadd
    {265, 268, V_TERN,      0,     0,  0, 0},   // relaxed_laneselect
    {269, 270, V_BIN,       0,     0,  0, 32},  // f32x4.relaxed_min, max
    {271, 272, V_BIN,       0,     0,  0, 64},  // f64x2.relaxed_min, max
    {273, 273, V_BIN,       0,     0,  0, 0},   // i16x8.relaxed_q15mulr_s
    {274, 274, V_BIN,       0,     0,  0, 0},   // relaxed_dot_i8x16_i7x16_s
    {275, 275, V_TERN,      0,     0,  0, 0},   // and its add form
};

enum { VRELAXED = 256 };            // the first relaxed SIMD opcode

// Whether the module may use the range: a relaxed one only with relaxed
// SIMD, and under config.diff only one that aliases a 2.0 instruction,
// not madd, nmadd (261-264) or the dot products (274-275).
static b32 vallowed(Module *m, SimdRange *r)
{
    if (r->first < VRELAXED) {
        return 1;
    } else if (!(m->features & SMITH_RELAXEDSIMD)) {
        return 0;
    }
    b32 own = (r->first>=261 && r->last<=264) || r->first>=274;
    return !own || !m->cfg.diff;
}

// Opcodes smith emits by name.
enum {
    VCONST     = 12,
    VSWIZZLE   = 14,
    VI32EQ     = 55,
    VF32NE     = 66,
    VF64NE     = 72,
    VAND       = 78,
    VBITSELECT = 82,
    VDEMOTE    = 94,
    VPROMOTE   = 95,
    VI64EQ     = 214,
};

static i32 vop(i32 sub)
{
    return OP_SIMD + sub;
}

// Lane values for constants, by lane shape, beyond smith_core.cpp's
// scalar pools: the bounds of narrowing, extension and trunc_sat, and
// rounding and demotion edges.
static u8 v8pool[] = {
    0, 1, 0x7f, 0x80, 0xff, 0xfe, 0x81, 0x40, 0x0f, 0x10, 0x1f,
};

static u32 v16pool[] = {
    0, 1, 0x7fff, 0x8000, 0xffff, 0x00ff, 0xff00, 0x0100, 0xff80, 0x007f,
    0xff7f, 0x0080, 0x8001, 0x4000, 0xc000,
};

static u32 v32pool[] = {
    0xffff8000, 0x00007fff, 0x00008000, 0xffff7fff, 0x0000ffff, 0x00010000,
    0x4f800000, 0x4effffff, 0xcf000001, 0xcf000000, 0xbf7fffff, 0x3effffff,
    0x4b000001, 0x4b7fffff, 0x00800000, 0x807fffff, 0x7f800001, 0xff800001,
    0x7fffffff, 0xffffffff, 0x4f7fffff, 0xbf000000,
};

static u64 v64pool[] = {
    0xffffffff80000000, 0x41dfffffffc00000, 0xc1e0000000200000,
    0x41efffffffe00000, 0x41f0000000000000, 0xc1e0000000000000,
    0x7ff0000000000001, 0xfff0000000000001, 0x3810000000000000,
    0x47efffffe0000000, 0x47effffff0000000, 0x47efffffefffffff,
    0x36a0000000000000, 0x3690000000000000, 0x4330000000000001,
    0x7fffffffffffffff, 0xffffffffffffffff, 0xbfefffffffffffff,
    0x3fdfffffffffffff,
};

static u32 vshifts[] = {
    0, 1, 7, 8, 9, 15, 16, 17, 31, 32, 33, 63, 64, 65, 127, 128,
    0xffffffff, 0x80000000,
};


// The table

static SimdRange *vrange(i32 sub)
{
    for (i32 i = 0; i < countof(vops); i++) {
        if (sub>=vops[i].first && sub<=vops[i].last) return vops + i;
    }
    affirm(0);
    return 0;
}

// The type an instruction of the range leaves, 0 for none.
static u8 vresult(SimdRange *r)
{
    switch (r->cls) {
    case V_TEST:    return T_I32;
    case V_EXTRACT: return r->t;
    case V_STORE:
    case V_STORELANE: return 0;
    }
    return T_V128;
}

static b32 vmemclass(i32 cls)
{
    return cls==V_LOAD || cls==V_LOADLANE || cls==V_STORE ||
           cls==V_STORELANE;
}

// Whether the module uses v128 anywhere.
static b32 usessimd(Module *m)
{
    for (i32 i = 0; i < m->ntypes; i++) {
        Type *t = m->types + i;
        for (i32 k = 0; k < t->np; k++) {
            if (t->p[k] == T_V128) return 1;
        }
        for (i32 k = 0; k < t->nr; k++) {
            if (t->r[k] == T_V128) return 1;
        }
    }
    for (i32 i = 0; i < m->nusergl; i++) {
        if (m->globals[i].type == T_V128) return 1;
    }
    for (i32 i = 0; i < m->nfuncs; i++) {
        Func *f = m->funcs + i;
        for (i32 k = 0; k < f->nlocals; k++) {
            if (f->locals[k] == T_V128) return 1;
        }
        for (i32 k = 0; k < f->len; k++) {
            if (f->code[k].op >= OP_SIMD) return 1;
        }
    }
    return 0;
}


// Constants

static void putlane(u8 *p, i32 size, u64 v)
{
    for (i32 i = 0; i < size; i++) {
        p[i] = (u8)(v >> (8*i));
    }
}

// A value from pool a or pool b, or any 4 bytes.
static u64 pick32(Src *s, u32 *a, i32 na, u32 *b, i32 nb)
{
    i32 i = choose(s, na + nb + 1);
    return i<na ? a[i] : i<na+nb ? b[i-na] : takebits(s, 4);
}

static u64 pick64(Src *s, u64 *a, i32 na, u64 *b, i32 nb)
{
    i32 i = choose(s, na + nb + 1);
    return i<na ? a[i] : i<na+nb ? b[i-na] : takebits(s, 8);
}

// One lane's value for the shape: 0-3 integers of 8-64 bits, 4 f32,
// 5 f64; from the pools, or any bits.
static u64 lanevalue(Src *s, i32 shape)
{
    i32 n32 = countof(v32pool);
    i32 n64 = countof(v64pool);
    i32 i   = 0;
    switch (shape) {
    case 0:
        i = choose(s, countof(v8pool) + 1);
        return i<countof(v8pool) ? v8pool[i] : takebits(s, 1);
    case 1:
        i = choose(s, countof(v16pool) + 1);
        return i<countof(v16pool) ? v16pool[i] : takebits(s, 2);
    case 2: return pick32(s, i32pool, countof(i32pool), v32pool, n32);
    case 3: return pick64(s, i64pool, countof(i64pool), v64pool, n64);
    case 4: return pick32(s, f32pool, countof(f32pool), v32pool, n32);
    }
    return pick64(s, f64pool, countof(f64pool), v64pool, n64);
}

// 16 bytes of a v128 constant; all zero once the input is exhausted.
static void genvbytes(Src *s, u8 *p)
{
    static i32 sizes[] = {1, 2, 4, 8, 4, 8};
    i32 shape = choose(s, countof(sizes));
    i32 size  = sizes[shape];
    switch (choose(s, 6)) {
    case 0:                         // zero
        __builtin_memset(p, 0, 16);
        break;
    case 1:                         // all ones
        __builtin_memset(p, 0xff, 16);
        break;
    case 2: {                       // splat
        u64 v = lanevalue(s, shape);
        for (i32 i = 0; i < 16; i += size) {
            putlane(p+i, size, v);
        }
    } break;
    case 3:
    case 4:                         // lane by lane
        for (i32 i = 0; i < 16; i += size) {
            putlane(p+i, size, lanevalue(s, shape));
        }
        break;
    case 5:                         // any bits
        for (i32 i = 0; i < 16; i++) {
            p[i] = (u8)takebits(s, 1);
        }
        break;
    }
}

// 16 shuffle lanes, each below 32; the identity once exhausted.
static void genshuffle(Src *s, u8 *p)
{
    i32 k = 0;
    switch (choose(s, 7)) {
    case 0:                         // identity: the first operand
        for (i32 i = 0; i < 16; i++) p[i] = (u8)i;
        break;
    case 1:                         // the second operand, reversed
        for (i32 i = 0; i < 16; i++) p[i] = (u8)(31 - i);
        break;
    case 2:                         // interleave the low halves
        for (i32 i = 0; i < 16; i++) p[i] = (u8)(i/2 + (i&1)*16);
        break;
    case 3:                         // broadcast one lane
        k = choose(s, 32);
        for (i32 i = 0; i < 16; i++) p[i] = (u8)k;
        break;
    case 4:                         // rotate across both
        k = choose(s, 32);
        for (i32 i = 0; i < 16; i++) p[i] = (u8)((i + k) % 32);
        break;
    default:                        // any
        for (i32 i = 0; i < 16; i++) p[i] = (u8)choose(s, 32);
    }
}

// Room for 16 bytes in the function's pool; an instruction takes at most
// 16, so the pool never fills.
static i32 vpoolat(Gen *g)
{
    Func *f = g->f;
    affirm(f->vpool && f->nvpool<=MAXVPOOL-16);
    i32 at = f->nvpool;
    f->nvpool += 16;
    return at;
}

static void genvconst(Gen *g, b32 zero)
{
    i32 at = vpoolat(g);
    if (!zero) {
        genvbytes(g->s, g->f->vpool + at);
    }
    emit(g, vop(VCONST), 0, 0, at);
    push(g, T_V128);
}

// Swizzle indexes: in range, just past it, or far out.
static void genswizzleindex(Gen *g)
{
    static u8 lanes[] = {0, 1, 7, 8, 15, 16, 17, 31, 0x7f, 0x80, 0xff};
    i32 at = vpoolat(g);
    u8 *p  = g->f->vpool + at;
    for (i32 i = 0; i < 16; i++) {
        i32 k = choose(g->s, countof(lanes) + 2);
        p[i]  = k<countof(lanes) ? lanes[k] : (u8)choose(g->s, 16);
    }
    emit(g, vop(VCONST), 0, 0, at);
    push(g, T_V128);
}


// Operations

// With config.diff, the NaN results of the operations whose payload the
// specification leaves open are made comparable across engines, in one
// of two ways, chosen per instruction:
// - strict (3 in 4): every NaN lane of every float operand is first
//   made the positive canonical NaN (canonin), so the specification
//   demands nan:canonical, of either sign, for every NaN lane of the
//   result; then each lane equal to +-canonical becomes +canonical
//   (canonv), and any other NaN keeps its bits, so an engine that
//   produced an arithmetic but non-canonical NaN still differs;
// - loose: the operands keep their payloads, signaling NaNs included,
//   and each arithmetic NaN lane of the result becomes +canonical, so
//   only a non-arithmetic NaN still differs.
// Both rewrite through a v128 scratch local s, with Q the positive
// canonical NaN in every lane:
//   canonin:      local.set s
//                 v128.bitselect (Q) (local.get s) (ne (local.get s)
//                                                      (local.get s))
//   canonv:       local.set s
//                 v128.bitselect (Q) (local.get s)
//                                (ieq (v128.and (local.get s) (M)) (Q))
// where ne is f32x4.ne or f64x2.ne, ieq i32x4.eq or i64x2.eq, by the
// lane width, and M is Q when loose (the bits every arithmetic NaN has
// set) or every bit but the sign when strict.

static i32 vlanes(Gen *g, i32 bits, u64 v)
{
    i32 at = vpoolat(g);
    for (i32 i = 0; i < 16; i += bits/8) {
        putlane(g->f->vpool+at+i, bits/8, v);
    }
    return at;
}

static u64 canonbits(i32 bits)
{
    return bits==64 ? 0x7ff8000000000000 : 0x7fc00000;
}

static i32 vscratch(Gen *g)
{
    g->f->vscratch = 1;
    return g->nuser + MAXLOOPS + 2;         // after diff's f32 and f64
}

static void canonin(Gen *g, i32 bits)
{
    i32 s = vscratch(g);
    i32 q = vlanes(g, bits, canonbits(bits));
    emit(g, 0x21, s);
    emit(g, vop(VCONST), 0, 0, q);
    emit(g, 0x20, s);
    emit(g, 0x20, s);
    emit(g, 0x20, s);
    emit(g, vop(bits==64 ? VF64NE : VF32NE));
    emit(g, vop(VBITSELECT));
}

static void canonv(Gen *g, i32 bits, b32 strict)
{
    i32 s = vscratch(g);
    i32 q = vlanes(g, bits, canonbits(bits));
    i32 m = strict ? vlanes(g, bits, ~0ull >> (65 - bits)) : q;
    emit(g, 0x21, s);
    emit(g, vop(VCONST), 0, 0, q);
    emit(g, 0x20, s);
    emit(g, 0x20, s);
    emit(g, vop(VCONST), 0, 0, m);
    emit(g, vop(VAND));
    emit(g, vop(VCONST), 0, 0, q);
    emit(g, vop(bits==64 ? VI64EQ : VI32EQ));
    emit(g, vop(VBITSELECT));
}

// Whether an operation of the range is strict (above), choosing one
// for an open-NaN operation under config.diff.
static b32 vstrict(Gen *g, SimdRange *r)
{
    return r->nan && g->m->cfg.diff && chance(g->s, 75);
}

// For a strict operation, make the NaN lanes of the operand on top
// canonical, by the operand's lane width (demote's and promote's
// differ from their results').
static void vcanonin(Gen *g, SimdRange *r, i32 sub, b32 strict)
{
    if (strict) {
        canonin(g, sub==VDEMOTE ? 64 : sub==VPROMOTE ? 32 : r->nan);
    }
}

static Ins *emitv(Gen *g, SimdRange *r, i32 sub, i32 a = 0, i32 b = 0,
                  i64 k = 0, b32 strict = 0)
{
    Ins *in = emit(g, vop(sub), a, b, k);
    if (r->nan && g->m->cfg.diff) {
        canonv(g, r->nan, strict);
    }
    return in;
}

// A shift count: often an edge around some lane width.
static void genshift(Gen *g, i32 d)
{
    if (chance(g->s, 50)) {
        emit(g, 0x41, 0, 0, (i32)vshifts[choose(g->s, countof(vshifts))]);
        push(g, T_I32);
    } else {
        genexpr(g, T_I32, d-1);
    }
}

struct Vmemarg {
    i32 align;
    i64 offset;
    i32 mem;                        // as Ins.mem
    u8  at;                         // the address's type
};

// An address on the stack, and a memarg for the range's access: most
// often smith_core.cpp's masked address, else the last bytes of memory,
// (memory.size << 16) - k, which wraps to a huge address in an empty
// memory. With M7, smith_mem.cpp's, in any memory.
static Vmemarg genvaddr(Gen *g, SimdRange *r, i32 d)
{
    if (g->m->features & SMITH_M7) {
        return genvaddrm(g, r, d);
    }
    Vmemarg ma = {};
    Src    *s  = g->s;
    ma.at      = T_I32;
    ma.align   = choose(s, r->align + 1);
    if (chance(s, 30)) {
        emit(g, 0x3f);              // memory.size
        emit(g, 0x41, 0, 0, 16);
        emit(g, 0x74);              // i32.shl
        emit(g, 0x41, 0, 0, choose(s, 40));
        emit(g, 0x6b);              // i32.sub
        push(g, T_I32);
        ma.offset = chance(s, 50) ? 0 : choose(s, 24);
    } else {
        genaddr(g, d);
        ma.offset = chance(s, 5) ? (i64)(u32)takebits(s, 4) : choose(s, 33);
    }
    return ma;
}

// Emit an instruction of the range, operands first.
static void genvop(Gen *g, SimdRange *r, i32 sub, i32 d)
{
    b32 strict = 0;
    switch (r->cls) {
    case V_UN:
        strict = vstrict(g, r);
        genexpr(g, T_V128, d-1);
        vcanonin(g, r, sub, strict);
        emitv(g, r, sub, 0, 0, 0, strict);
        pop(g, T_V128);
        break;
    case V_BIN:
        strict = vstrict(g, r);
        genexpr(g, T_V128, d-1);
        vcanonin(g, r, sub, strict);
        if (sub==VSWIZZLE && chance(g->s, 50)) {
            genswizzleindex(g);
        } else {
            genexpr(g, T_V128, d-1);
            vcanonin(g, r, sub, strict);
        }
        emitv(g, r, sub, 0, 0, 0, strict);
        pop(g, T_V128);
        pop(g, T_V128);
        break;
    case V_TERN:
        genexpr(g, T_V128, d-1);
        genexpr(g, T_V128, d-1);
        genexpr(g, T_V128, d-1);
        emitv(g, r, sub);
        g->sp -= 3;
        break;
    case V_TEST:
        genexpr(g, T_V128, d-1);
        emitv(g, r, sub);
        pop(g, T_V128);
        break;
    case V_SHIFT:
        genexpr(g, T_V128, d-1);
        genshift(g, d);
        emitv(g, r, sub);
        pop(g, T_I32);
        pop(g, T_V128);
        break;
    case V_SPLAT:
        genexpr(g, r->t, d-1);
        emitv(g, r, sub);
        pop(g, r->t);
        break;
    case V_EXTRACT:
        genexpr(g, T_V128, d-1);
        emitv(g, r, sub, 0, choose(g->s, r->lanes));
        pop(g, T_V128);
        break;
    case V_REPLACE:
        genexpr(g, T_V128, d-1);
        genexpr(g, r->t, d-1);
        emitv(g, r, sub, 0, choose(g->s, r->lanes));
        pop(g, r->t);
        pop(g, T_V128);
        break;
    case V_SHUFFLE: {
        genexpr(g, T_V128, d-1);
        genexpr(g, T_V128, d-1);
        i32 at = vpoolat(g);
        genshuffle(g->s, g->f->vpool + at);
        emitv(g, r, sub, 0, 0, at);
        g->sp -= 2;
    } break;
    case V_CONST:
        genvconst(g, 0);
        return;                     // pushed
    case V_LOAD: {
        Vmemarg ma = genvaddr(g, r, d);
        emitv(g, r, sub, ma.align, 0, ma.offset)->mem = ma.mem;
        pop(g, ma.at);
    } break;
    case V_LOADLANE: {
        Vmemarg ma   = genvaddr(g, r, d);
        genexpr(g, T_V128, d-1);
        i32     lane = choose(g->s, r->lanes);
        emitv(g, r, sub, ma.align, lane, ma.offset)->mem = ma.mem;
        pop(g, T_V128);
        pop(g, ma.at);
    } break;
    case V_STORE:
    case V_STORELANE: {
        Vmemarg ma   = genvaddr(g, r, d);
        i32     lane = 0;
        genexpr(g, T_V128, d-1);
        if (r->cls == V_STORELANE) {
            lane = choose(g->s, r->lanes);
        }
        emitv(g, r, sub, ma.align, lane, ma.offset)->mem = ma.mem;
        pop(g, T_V128);
        pop(g, ma.at);
    } return;                       // nothing pushed
    }
    push(g, vresult(r));
}

// An instruction of one of the classes allowed by mask, leaving t (0
// for none): a class by weight, then one of its opcodes. Each relaxed
// opcode a class allows adds 1 to its weight, so the ternary class,
// whose weight of 2 was bitselect's alone, doesn't starve the five
// relaxed sequences there (madd, nmadd, dot_add) and laneselect, and
// bitselect keeps about half its share. Without relaxed SIMD the
// weights are as before.
static void genvclass(Gen *g, u32 mask, u8 t, i32 d)
{
    i32 weights[NVCLASS] = {};
    i32 total = 0;
    for (i32 c = 0; c < NVCLASS; c++) {
        b32 ok = mask>>c & 1 && (g->m->hasmem || !vmemclass(c));
        for (i32 i = 0; ok && i < countof(vops); i++) {
            SimdRange *r = vops + i;
            if (r->cls!=c || vresult(r)!=t || !vallowed(g->m, r)) {
                continue;
            }
            weights[c] = weights[c] ? weights[c] : vweights[c];
            if (r->first >= VRELAXED) {
                weights[c] += r->last - r->first + 1;
            }
        }
        total += weights[c];
    }
    if (!total) {
        affirm(t);                  // statements check memory first
        genleaf(g, t);
        return;
    }
    i32 c = 0;
    for (i32 w = choose(g->s, total); w >= weights[c]; c++) {
        w -= weights[c];
    }
    i32 k = 0;
    for (i32 i = 0; i < countof(vops); i++) {
        SimdRange *r  = vops + i;
        b32        ok = r->cls==c && vresult(r)==t && vallowed(g->m, r);
        k += ok ? r->last - r->first + 1 : 0;
    }
    k = choose(g->s, k);
    for (i32 i = 0; i < countof(vops); i++) {
        SimdRange *r = vops + i;
        if (r->cls!=c || vresult(r)!=t || !vallowed(g->m, r)) {
            continue;
        } else if (k > r->last - r->first) {
            k -= r->last - r->first + 1;
            continue;
        }
        genvop(g, r, r->first + k, d);
        return;
    }
}

static void gensimd(Gen *g, u8 t, i32 d)
{
    genvclass(g, ~0u, t, d);
}

static void genvload(Gen *g, i32 d)
{
    genvclass(g, 1u<<V_LOAD | 1u<<V_LOADLANE, T_V128, d);
}

static void genvstore(Gen *g, i32 d)
{
    genvclass(g, 1u<<V_STORE | 1u<<V_STORELANE, 0, d);
}

// The v128 on top, combined with a new one by a binary operation or a
// shift, or with a lane replaced.
static void genvusetop(Gen *g, i32 d)
{
    u32 mask = 1u<<V_BIN | 1u<<V_SHIFT | 1u<<V_REPLACE;
    i32 k    = 0;
    for (i32 i = 0; i < countof(vops); i++) {
        SimdRange *r  = vops + i;
        b32        ok = mask>>r->cls & 1 && vallowed(g->m, r);
        k += ok ? r->last - r->first + 1 : 0;
    }
    k = choose(g->s, k);
    for (i32 i = 0; i < countof(vops); i++) {
        SimdRange *r = vops + i;
        if (!(mask>>r->cls & 1) || !vallowed(g->m, r)) {
            continue;
        } else if (k > r->last - r->first) {
            k -= r->last - r->first + 1;
            continue;
        }
        i32 sub = r->first + k;
        switch (r->cls) {
        case V_BIN: {
            b32 strict = vstrict(g, r);
            vcanonin(g, r, sub, strict);        // the v128 on top
            genexpr(g, T_V128, d-1);
            vcanonin(g, r, sub, strict);
            emitv(g, r, sub, 0, 0, 0, strict);
            pop(g, T_V128);
        } break;
        case V_SHIFT:
            genshift(g, d);
            emitv(g, r, sub);
            pop(g, T_I32);
            break;
        case V_REPLACE:
            genexpr(g, r->t, d-1);
            emitv(g, r, sub, 0, choose(g->s, r->lanes));
            pop(g, r->t);
            break;
        }
        return;
    }
}




// Encoding

static void putsimd(Buf *b, Func *f, Ins *in)
{
    i32        sub = in->op - OP_SIMD;
    SimdRange *r   = vrange(sub);
    putbyte(b, 0xfd);
    putuleb(b, (u64)sub);
    switch (r->cls) {
    case V_LOAD:
    case V_STORE:
        putmemarg(b, in);
        break;
    case V_LOADLANE:
    case V_STORELANE:
        putmemarg(b, in);
        putbyte(b, in->b);
        break;
    case V_EXTRACT:
    case V_REPLACE:
        putbyte(b, in->b);
        break;
    case V_CONST:
    case V_SHUFFLE:
        putbytes(b, f->vpool + in->k, 16);
        break;
    }
}

// A v128 global's initializer.
static void putvinit(Buf *b, u8 *bytes)
{
    putbyte(b, 0xfd);
    putuleb(b, 12);
    putbytes(b, bytes, 16);
    putbyte(b, 0x0b);
}
