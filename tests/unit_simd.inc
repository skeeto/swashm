// unit_simd.inc: unit tests for simd.cpp and the h_simd.inc handlers
//
// Included by unit.cpp, which provides expect and has included the whole
// unity build, and after unit_memref.inc, whose MrEnv (an instance with
// one 64 KiB memory, an exec, 32 slots) these tests run in. Seven layers:
// - The big-endian swaps, directly: each reverses the bytes of its
//   lanes, twice is the identity, and the image accessors agree with a
//   bytewise reading of the image, so a big-endian host's view is the
//   swap of the raw native one. (ppc32 under QEMU runs this file with
//   SIMDBE set, for real.)
// - A reference, written lane by lane in scalar code from the spec's
//   definitions and independent of simd.cpp (it parses the op's name,
//   computes in i64, and uses the compiler's own float operations and
//   conversions), against every non-memory op run through run() on
//   hand-linked IR: random lanes drawn from edge values (0, ±1, the
//   minimum and maximum of each width, ±0, ±inf, NaNs with payloads,
//   halves, the conversion bounds) and random bits. A float result lane
//   the reference makes NaN accepts any NaN, as the spec does; every
//   other lane must match exactly. Each vector result is computed twice,
//   into a fresh destination and in place over the first operand, and
//   scalar operands carry garbage in their upper halves.
// - The helpers that work on whole vectors where numeric.cpp has a scalar
//   one, against that one to the bit, NaN payloads included, on every
//   pair of float edges; saturating bytes on every pair, and swizzles and
//   shuffles by every index.
// - Hand-computed vectors for the edges the spec singles out: saturation,
//   the minimum's abs, q15mulr's one overflow, dot's wrap, narrowing,
//   trunc_sat's clamps and NaN, min/max of ±0 and NaN, pmin/pmax's
//   operand choice, nearest's ties, masked lane and shift counts.
// - Memory: every load and store form at offsets, the last byte in
//   bounds and the first out, a u32 address plus offset past 2^32
//   (no wrap), lane loads and stores with masked lane indexes.
// - The superinstructions against the plain ops they replace: shifts by
//   an immediate, K ops, the extend pair, and A loads, whose address
//   plus k wraps at 2^32 before the bounds check.
// - Relaxed SIMD (M8): madd and nmadd on inputs whose fused result
//   differs, against a reference that rounds the product, and the dot
//   products, a and b signed with wrapping i16 pair sums and exact
//   i32 quad sums (the reference interpreter's, §11.5). All six are
//   translator sequences of 2.0 IR ops (xsimdseq in xlat_simd.cpp), so
//   these run through a loaded module, in both translations.
// Owner: M3 simd; M8 relaxed adds the relaxed tests.
//
// This is free and unencumbered software released into the public domain.

struct SimdV {
    u64 s[2];                       // the little-endian image, as in slots
};

static b32 simdeq(SimdV a, SimdV b)
{
    return a.s[0]==b.s[0] && a.s[1]==b.s[1];
}

// Lane i of n bytes, read bytewise from the image on any host
static u64 simdlane(SimdV v, i32 n, i32 i)
{
    u8 *p = (u8 *)v.s + n*i;
    u64 r = 0;
    for (i32 k = n-1; k >= 0; k--) {
        r = r<<8 | p[k];
    }
    return r;
}

static i64 simdlanes(SimdV v, i32 n, i32 i)
{
    i32 sh = 64 - 8*n;
    return (i64)(simdlane(v, n, i) << sh) >> sh;
}

static void simdput(SimdV *v, i32 n, i32 i, u64 x)
{
    u8 *p = (u8 *)v->s + n*i;
    for (i32 k = 0; k < n; k++) {
        p[k] = (u8)(x >> 8*k);
    }
}

static SimdV simd64(u64 a, u64 b)
{
    SimdV v = {};
    simdput(&v, 8, 0, a);
    simdput(&v, 8, 1, b);
    return v;
}

static SimdV simd32(u32 a, u32 b, u32 c, u32 d)
{
    SimdV v = {};
    u32 x[4] = {a, b, c, d};
    for (i32 i = 0; i < 4; i++) {
        simdput(&v, 4, i, x[i]);
    }
    return v;
}

static SimdV simd16(u16 a, u16 b, u16 c, u16 d, u16 e, u16 f, u16 g, u16 h)
{
    SimdV v = {};
    u16 x[8] = {a, b, c, d, e, f, g, h};
    for (i32 i = 0; i < 8; i++) {
        simdput(&v, 2, i, x[i]);
    }
    return v;
}

static SimdV simd8(u8 const (&x)[16])
{
    SimdV v = {};
    for (i32 i = 0; i < 16; i++) {
        simdput(&v, 1, i, x[i]);
    }
    return v;
}

static u32 fbits(f32 f) { return __builtin_bit_cast(u32, f); }
static u64 dbits(f64 f) { return __builtin_bit_cast(u64, f); }
static f32 bitsf(u32 x) { return __builtin_bit_cast(f32, x); }
static f64 bitsd(u64 x) { return __builtin_bit_cast(f64, x); }


// Running one op

enum {
    SIMD_A = 4, SIMD_B = 6, SIMD_C = 8, SIMD_X = 10, SIMD_D = 12,
};

struct SimdOut {
    SimdV v;
    u64   x;                        // a scalar result's slot
    i32   status;
};

// Run op once from hand-linked IR: v128 operands a, b, c in their slots,
// scalar x, lane in r.c, a shuffle's indexes in c's bytes; d its
// destination (SIMD_D, or SIMD_A for in place).
static SimdOut simdgo(MrEnv *e, i32 op, SimdV a, SimdV b, SimdV c, u64 x,
                      i32 lane, u16 d)
{
    mrreset(e);
    e->stack[SIMD_A]   = a.s[0];
    e->stack[SIMD_A+1] = a.s[1];
    e->stack[SIMD_B]   = b.s[0];
    e->stack[SIMD_B+1] = b.s[1];
    e->stack[SIMD_C]   = c.s[0];
    e->stack[SIMD_C+1] = c.s[1];
    e->stack[SIMD_X]   = x;
    Cell *ip = mrop(e, op);
    switch (irinfo[op].format) {
    case FMT_DA:
    case FMT_TEST:    ip[1].r = {d, SIMD_A, 0, 0};             break;
    case FMT_DAB:     ip[1].r = {d, SIMD_A, SIMD_B, 0};        break;
    case FMT_DABC:    ip[1].r = {d, SIMD_A, SIMD_B, SIMD_C};   break;
    case FMT_SPLAT:   ip[1].r = {d, SIMD_X, 0, 0};             break;
    case FMT_SHIFT:   ip[1].r = {d, SIMD_A, SIMD_X, 0};        break;
    case FMT_DABI:    ip[1].r = {d, SIMD_A, 0, (u16)lane};     break;
    case FMT_LANEGET: ip[1].r = {d, SIMD_A, 0, (u16)lane};     break;
    case FMT_LANESET: ip[1].r = {d, SIMD_A, SIMD_X, (u16)lane}; break;
    case FMT_SHUF:
        ip[1].r = {d, SIMD_A, SIMD_B, 0};
        ip[2].k = c.s[0];           // the bytes in memory order
        ip[3].k = c.s[1];
        break;
    default:
        __builtin_trap();
    }
    SimdOut r = {};
    r.status = mrgo(e);
    r.v.s[0] = e->stack[d];
    r.v.s[1] = e->stack[d+1];
    r.x      = e->stack[d];
    return r;
}

// Does op produce a v128 (else a scalar)?
static b32 simdvres(i32 op)
{
    i32 f = irinfo[op].format;
    return f!=FMT_TEST && f!=FMT_LANEGET;
}

// Run op, into a fresh destination and in place; both must agree and
// leave the operands' other slots alone.
static SimdOut simdrun(MrEnv *e, i32 op, SimdV a, SimdV b = {},
                       SimdV c = {}, u64 x = 0, i32 lane = 0)
{
    SimdOut r = simdgo(e, op, a, b, c, x, lane, SIMD_D);
    expect(r.status == SWASHM_OK);
    if (simdvres(op)) {
        expect(e->stack[SIMD_A]==a.s[0] && e->stack[SIMD_B+1]==b.s[1]);
        SimdOut s = simdgo(e, op, a, b, c, x, lane, SIMD_A);
        expect(s.status==SWASHM_OK && simdeq(s.v, r.v));
    } else {
        expect(e->stack[SIMD_D+1] == 0xdeadbeef);
    }
    return r;
}

static SimdV simdv(MrEnv *e, i32 op, SimdV a, SimdV b = {}, SimdV c = {},
                   u64 x = 0, i32 lane = 0)
{
    return simdrun(e, op, a, b, c, x, lane).v;
}

static u64 simdx(MrEnv *e, i32 op, SimdV a, i32 lane = 0)
{
    return simdrun(e, op, a, {}, {}, 0, lane).x;
}


// The reference

struct SimdRef {
    SimdV v;
    u64   x;
    b32   anynan;                   // float result lanes: NaN matches NaN
    i32   rn;                       // result lane width, for anynan
};


// The op's suffix after its shape, and the shape's lane bytes
static char const *simdsuffix(i32 op, i32 *n, b32 *fl)
{
    char const *name = irnames[op];
    *fl = name[0]=='F' || (name[0]=='C' && name[5]=='F');
    if (name[0] == 'C') {           // CANONF32X4, CANONF64X2
        *n = name[6]=='3' ? 4 : 8;
        return "CANON";
    }
    if (name[0] == 'V') {
        *n = 1;
        return name + 4;
    }
    switch (name[1]) {
    case '8': *n = 1; break;
    case '1': *n = 2; break;
    case '3': *n = 4; break;
    default:  *n = 8; break;
    }
    return name + 5;
}

static b32 sfx(char const *s, char const *t)
{
    return streq(cstr(s), cstr(t));
}

static b32 sfxstarts(char const *s, char const *t)
{
    for (; *t; s++, t++) {
        if (*s != *t) return 0;
    }
    return 1;
}

static i64 clampi(i64 x, i64 lo, i64 hi)
{
    return x<lo ? lo : x>hi ? hi : x;
}

static b32 fnan32(u64 x) { f32 f = bitsf((u32)x); return f != f; }
static b32 fnan64(u64 x) { f64 f = bitsd(x);      return f != f; }

// A float lane op on n-byte lanes: x, y as bits
static u64 reffloat(char const *s, i32 n, u64 a, u64 b)
{
    if (n == 4) {
        f32 x = bitsf((u32)a), y = bitsf((u32)b);
        f32 nan = __builtin_nanf("");
        if (sfx(s, "ADD")) return fbits(x + y);
        if (sfx(s, "SUB")) return fbits(x - y);
        if (sfx(s, "MUL")) return fbits(x * y);
        if (sfx(s, "DIV")) return fbits(x / y);
        if (sfx(s, "MIN") || sfx(s, "MAX")) {
            if (x!=x || y!=y) return fbits(nan);
            if (x==0 && y==0) {
                b32 neg = (b32)(sfx(s, "MIN") ? (a|b)>>31 : (a&b)>>31);
                return neg ? 0x80000000u : 0;
            }
            return sfx(s, "MIN") ? (x<y ? a : b) : (x>y ? a : b);
        }
        if (sfx(s, "PMIN")) return y<x ? b : a;
        if (sfx(s, "PMAX")) return x<y ? b : a;
        if (sfx(s, "EQ"))   return x==y ? 0xffffffffu : 0;
        if (sfx(s, "NE"))   return x!=y ? 0xffffffffu : 0;
        if (sfx(s, "LT"))   return x<y  ? 0xffffffffu : 0;
        if (sfx(s, "GT"))   return x>y  ? 0xffffffffu : 0;
        if (sfx(s, "LE"))   return x<=y ? 0xffffffffu : 0;
        if (sfx(s, "GE"))   return x>=y ? 0xffffffffu : 0;
        if (sfx(s, "ABS"))  return a & 0x7fffffffu;
        if (sfx(s, "NEG"))  return a ^ 0x80000000u;
        if (sfx(s, "CANON")) return x!=x ? 0x7fc00000u : a;
        if (x != x) return fbits(nan);
        if (sfx(s, "SQRT"))    return fbits(__builtin_sqrtf(x));
        if (sfx(s, "CEIL"))    return fbits(__builtin_ceilf(x));
        if (sfx(s, "FLOOR"))   return fbits(__builtin_floorf(x));
        if (sfx(s, "TRUNC"))   return fbits(__builtin_truncf(x));
        if (sfx(s, "NEAREST")) return fbits(__builtin_rintf(x));
    } else {
        f64 x = bitsd(a), y = bitsd(b);
        f64 nan = __builtin_nan("");
        u64 t = ~(u64)0;
        if (sfx(s, "ADD")) return dbits(x + y);
        if (sfx(s, "SUB")) return dbits(x - y);
        if (sfx(s, "MUL")) return dbits(x * y);
        if (sfx(s, "DIV")) return dbits(x / y);
        if (sfx(s, "MIN") || sfx(s, "MAX")) {
            if (x!=x || y!=y) return dbits(nan);
            if (x==0 && y==0) {
                b32 neg = (b32)(sfx(s, "MIN") ? (a|b)>>63 : (a&b)>>63);
                return neg ? (u64)1<<63 : 0;
            }
            return sfx(s, "MIN") ? (x<y ? a : b) : (x>y ? a : b);
        }
        if (sfx(s, "PMIN")) return y<x ? b : a;
        if (sfx(s, "PMAX")) return x<y ? b : a;
        if (sfx(s, "EQ"))   return x==y ? t : 0;
        if (sfx(s, "NE"))   return x!=y ? t : 0;
        if (sfx(s, "LT"))   return x<y  ? t : 0;
        if (sfx(s, "GT"))   return x>y  ? t : 0;
        if (sfx(s, "LE"))   return x<=y ? t : 0;
        if (sfx(s, "GE"))   return x>=y ? t : 0;
        if (sfx(s, "ABS"))  return a & (t>>1);
        if (sfx(s, "NEG"))  return a ^ ~(t>>1);
        if (sfx(s, "CANON")) return x!=x ? 0x7ff8000000000000u : a;
        if (x != x) return dbits(nan);
        if (sfx(s, "SQRT"))    return dbits(__builtin_sqrt(x));
        if (sfx(s, "CEIL"))    return dbits(__builtin_ceil(x));
        if (sfx(s, "FLOOR"))   return dbits(__builtin_floor(x));
        if (sfx(s, "TRUNC"))   return dbits(__builtin_trunc(x));
        if (sfx(s, "NEAREST")) return dbits(__builtin_rint(x));
    }
    __builtin_trap();
    return 0;
}

// An integer lane op, same shape in and out: unsigned a, b and signed
// sa, sb of n bytes; the result's low n bytes count
static u64 refint(char const *s, i32 n, u64 a, u64 b, i64 sa, i64 sb)
{
    u64 mask = n==8 ? ~(u64)0 : ((u64)1<<8*n) - 1;
    i64 smin = n==8 ? (i64)((u64)1<<63) : -((i64)1 << (8*n-1));
    i64 smax = n==8 ? (i64)(~(u64)0>>1) : ((i64)1 << (8*n-1)) - 1;
    if (sfx(s, "ADD"))     return a + b;
    if (sfx(s, "SUB"))     return a - b;
    if (sfx(s, "MUL"))     return a * b;
    if (sfx(s, "ADDSATS")) return (u64)clampi(sa + sb, smin, smax);
    if (sfx(s, "SUBSATS")) return (u64)clampi(sa - sb, smin, smax);
    if (sfx(s, "ADDSATU")) return a+b>mask ? mask : a+b;
    if (sfx(s, "SUBSATU")) return a<b ? 0 : a-b;
    if (sfx(s, "MINS"))    return sa<sb ? a : b;
    if (sfx(s, "MINU"))    return a<b ? a : b;
    if (sfx(s, "MAXS"))    return sa>sb ? a : b;
    if (sfx(s, "MAXU"))    return a>b ? a : b;
    if (sfx(s, "AVGRU"))   return (a + b + 1) / 2;
    if (sfx(s, "Q15MULRSATS")) {
        return (u64)clampi((sa*sb + 0x4000) >> 15, smin, smax);
    }
    if (sfx(s, "EQ"))      return a==b   ? mask : 0;
    if (sfx(s, "NE"))      return a!=b   ? mask : 0;
    if (sfx(s, "LTS"))     return sa<sb  ? mask : 0;
    if (sfx(s, "LTU"))     return a<b    ? mask : 0;
    if (sfx(s, "GTS"))     return sa>sb  ? mask : 0;
    if (sfx(s, "GTU"))     return a>b    ? mask : 0;
    if (sfx(s, "LES"))     return sa<=sb ? mask : 0;
    if (sfx(s, "LEU"))     return a<=b   ? mask : 0;
    if (sfx(s, "GES"))     return sa>=sb ? mask : 0;
    if (sfx(s, "GEU"))     return a>=b   ? mask : 0;
    if (sfx(s, "AND"))     return a & b;
    if (sfx(s, "ANDNOT"))  return a & ~b;
    if (sfx(s, "OR"))      return a | b;
    if (sfx(s, "XOR"))     return a ^ b;
    if (sfx(s, "NOT"))     return ~a;
    if (sfx(s, "NEG"))     return 0 - a;
    if (sfx(s, "ABS"))     return sa<0 ? 0-a : a;
    if (sfx(s, "POPCNT")) {
        u64 c = 0;
        for (u64 v = a; v; v >>= 1) c += v & 1;
        return c;
    }
    __builtin_trap();
    return 0;
}

// The saturating truncation of f to a 32-bit integer, in f64
static u32 reftsat(f64 f, b32 sign)
{
    if (f != f) return 0;
    if (sign) {
        if (f <= -2147483648.0) return 0x80000000u;
        if (f >= 2147483647.0)  return 0x7fffffffu;
        return (u32)(i32)f;
    }
    if (f <= 0)            return 0;
    if (f >= 4294967295.0) return 0xffffffffu;
    return (u32)(u64)f;
}

static SimdRef simdref(i32 op, SimdV a, SimdV b, SimdV c, u64 x, i32 lane)
{
    SimdRef r = {};
    i32  n  = 0;
    b32  fl = 0;
    char const *s = simdsuffix(op, &n, &fl);
    i32  lanes = 16/n;
    iz   len   = cstr(s).len;
    b32  sgn   = len && s[len-1]=='S';  // a signed form: ..._S, ...S
    r.rn = n;
    r.anynan = fl;

    if (sfx(s, "SPLAT")) {
        for (i32 i = 0; i < lanes; i++) simdput(&r.v, n, i, x);
        r.anynan = 0;
    } else if (sfxstarts(s, "EXTRACTLANE")) {
        i32 k = lane % lanes;
        u64 v = simdlane(a, n, k);
        if (sgn) v = (u32)(i32)simdlanes(a, n, k);
        r.x = v;
    } else if (sfx(s, "REPLACELANE")) {
        r.v = a;
        simdput(&r.v, n, lane % lanes, x);
        r.anynan = 0;
    } else if (sfx(s, "SHUFFLE")) {
        for (i32 i = 0; i < 16; i++) {
            u32 k = (u32)simdlane(c, 1, i) & 31;
            simdput(&r.v, 1, i, k<16 ? simdlane(a, 1, k) : simdlane(b, 1, k-16));
        }
    } else if (sfx(s, "SWIZZLE")) {
        for (i32 i = 0; i < 16; i++) {
            u64 k = simdlane(b, 1, i);
            simdput(&r.v, 1, i, k<16 ? simdlane(a, 1, (i32)k) : 0);
        }
    } else if (sfx(s, "BITSELECT")) {
        r.v.s[0] = (a.s[0] & c.s[0]) | (b.s[0] & ~c.s[0]);
        r.v.s[1] = (a.s[1] & c.s[1]) | (b.s[1] & ~c.s[1]);
    } else if (sfx(s, "ANYTRUE")) {
        r.x = (a.s[0] | a.s[1]) != 0;
    } else if (sfx(s, "ALLTRUE")) {
        r.x = 1;
        for (i32 i = 0; i < lanes; i++) r.x &= simdlane(a, n, i) != 0;
    } else if (sfx(s, "BITMASK")) {
        for (i32 i = 0; i < lanes; i++) {
            r.x |= (u64)(simdlanes(a, n, i) < 0) << i;
        }
    } else if (sfx(s, "SHL") || sfx(s, "SHRS") || sfx(s, "SHRU")) {
        i32 k = (i32)(x % (u64)(8*n));
        for (i32 i = 0; i < lanes; i++) {
            u64 v = simdlane(a, n, i);
            if (sfx(s, "SHL"))  v <<= k;
            if (sfx(s, "SHRU")) v >>= k;
            if (sfx(s, "SHRS")) v = (u64)(simdlanes(a, n, i) >> k);
            simdput(&r.v, n, i, v);
        }
    } else if (sfxstarts(s, "NARROW")) {
        i32 m = 2*n;                // input lanes
        for (i32 i = 0; i < lanes; i++) {
            i64 v = i < lanes/2 ? simdlanes(a, m, i) : simdlanes(b, m, i-lanes/2);
            i64 hi = sgn ? ((i64)1<<(8*n-1)) - 1 : ((i64)1<<8*n) - 1;
            i64 lo = sgn ? -((i64)1<<(8*n-1)) : 0;
            simdput(&r.v, n, i, (u64)clampi(v, lo, hi));
        }
    } else if (sfxstarts(s, "EXTEND") || sfxstarts(s, "EXTMUL")) {
        b32 high = s[6] == 'H';
        b32 sign = sgn;
        i32 m    = n/2;
        for (i32 i = 0; i < lanes; i++) {
            i32 k = high ? i + lanes : i;
            i64 va = sign ? simdlanes(a, m, k) : (i64)simdlane(a, m, k);
            i64 vb = sign ? simdlanes(b, m, k) : (i64)simdlane(b, m, k);
            u64 v  = s[3]=='M' ? (u64)va * (u64)vb : (u64)va;
            simdput(&r.v, n, i, v);
        }
    } else if (sfxstarts(s, "EXTADDPAIRWISE")) {
        b32 sign = sgn;
        i32 m    = n/2;
        for (i32 i = 0; i < lanes; i++) {
            i64 v0 = sign ? simdlanes(a, m, 2*i)   : (i64)simdlane(a, m, 2*i);
            i64 v1 = sign ? simdlanes(a, m, 2*i+1) : (i64)simdlane(a, m, 2*i+1);
            simdput(&r.v, n, i, (u64)(v0 + v1));
        }
    } else if (sfx(s, "DOTI16X8S")) {
        for (i32 i = 0; i < 4; i++) {
            i64 v = simdlanes(a, 2, 2*i)*simdlanes(b, 2, 2*i) +
                    simdlanes(a, 2, 2*i+1)*simdlanes(b, 2, 2*i+1);
            simdput(&r.v, 4, i, (u64)v);
        }
    } else if (sfxstarts(s, "TRUNCSATF32X4")) {
        for (i32 i = 0; i < 4; i++) {
            f64 f = bitsf((u32)simdlane(a, 4, i));
            simdput(&r.v, 4, i, reftsat(f, sgn));
        }
        r.anynan = 0;
    } else if (sfxstarts(s, "TRUNCSATF64X2")) {
        for (i32 i = 0; i < 2; i++) {
            simdput(&r.v, 4, i, reftsat(bitsd(simdlane(a, 8, i)), s[13]=='S'));
        }
        r.anynan = 0;
    } else if (sfx(s, "CONVERTI32X4S") || sfx(s, "CONVERTI32X4U")) {
        for (i32 i = 0; i < 4; i++) {
            u32 v = (u32)simdlane(a, 4, i);
            f32 f = sgn ? (f32)(i32)v : (f32)v;
            simdput(&r.v, 4, i, fbits(f));
        }
    } else if (sfxstarts(s, "CONVERTLOWI32X4")) {
        for (i32 i = 0; i < 2; i++) {
            u32 v = (u32)simdlane(a, 4, i);
            f64 f = sgn ? (f64)(i32)v : (f64)v;
            simdput(&r.v, 8, i, dbits(f));
        }
    } else if (sfx(s, "DEMOTEF64X2ZERO")) {
        for (i32 i = 0; i < 2; i++) {
            simdput(&r.v, 4, i, fbits((f32)bitsd(simdlane(a, 8, i))));
        }
    } else if (sfx(s, "PROMOTELOWF32X4")) {
        for (i32 i = 0; i < 2; i++) {
            simdput(&r.v, 8, i, dbits((f64)bitsf((u32)simdlane(a, 4, i))));
        }
    } else {                        // lanewise, same shape
        for (i32 i = 0; i < lanes; i++) {
            u64 va = simdlane(a, n, i);
            u64 vb = simdlane(b, n, i);
            u64 v  = fl ? reffloat(s, n, va, vb)
                        : refint(s, n, va, vb, simdlanes(a, n, i),
                                 simdlanes(b, n, i));
            simdput(&r.v, n, i, v);
        }
        b32 cmp = sfx(s, "EQ") || sfx(s, "NE") || sfx(s, "LT") ||
                  sfx(s, "GT") || sfx(s, "LE") || sfx(s, "GE") ||
                  sfx(s, "ABS") || sfx(s, "NEG") || sfx(s, "PMIN") ||
                  sfx(s, "PMAX") || sfx(s, "CANON");
        r.anynan = fl && !cmp;      // these are exact on NaNs too
    }
    if (sfx(s, "DEMOTEF64X2ZERO")) r.rn = 4;
    if (sfxstarts(s, "CONVERTLOWI32X4") || sfx(s, "PROMOTELOWF32X4")) {
        r.rn = 8;
    }
    return r;
}

// Does the result match the reference? NaN lanes match any NaN where
// the reference allows it.
static b32 simdmatch(SimdRef want, SimdV got)
{
    if (!want.anynan) {
        return simdeq(want.v, got);
    }
    i32 n = want.rn;
    for (i32 i = 0; i < 16/n; i++) {
        u64 w = simdlane(want.v, n, i);
        u64 g = simdlane(got, n, i);
        b32 wn = n==4 ? fnan32(w) : fnan64(w);
        b32 gn = n==4 ? fnan32(g) : fnan64(g);
        if (wn ? !gn : w!=g) return 0;
    }
    return 1;
}


// Random lanes

static u64 simdrng(u64 *s)
{
    *s ^= *s << 13;
    *s ^= *s >> 7;
    *s ^= *s << 17;
    return *s;
}

// Float edges: zeros, infinities, quiet and signaling NaNs with payloads
// of either sign, halves, the integers' and conversions' bounds, and
// where fractions end (2^22, 2^23; 2^51, 2^52)
static u32 const simdf32s[] = {
    0, 0x80000000, 0x3f800000, 0xbf800000, 0x7f800000, 0xff800000,
    0x7fc00000, 0xffc00000, 0x7fa00001, 0x7f800001, 0xff812345,
    0x3f000000, 0x3fc00000, 0x40200000, 0xc0200000, 0xbf000000,
    0x4f000000, 0xcf000000, 0x4f800000, 0xcf000001, 0x4effffff,
    0x00000001, 0x80000001, 0x007fffff, 0x7f7fffff, 0xff7fffff,
    0x3effffff, 0x4b000001, 0x4b7fffff, 0x3f7fffff,
    0x7fd55555, 0xffe00001, 0xbf000001, 0x4a800001, 0xca800003, 0xcaffffff,
};
static u64 const simdf64s[] = {
    0, 0x8000000000000000, 0x3ff0000000000000, 0xbff0000000000000,
    0x7ff0000000000000, 0xfff0000000000000, 0x7ff8000000000000,
    0xfff8000000000000, 0x7ff4000000000001, 0x7ff0000000000001,
    0x3fe0000000000000, 0x3ff8000000000000, 0x4004000000000000,
    0xc004000000000000, 0x41e0000000000000, 0xc1e0000000000000,
    0x41dfffffffc00000, 0xc1e0000000200000, 0x41efffffffe00000,
    0x41f0000000000000, 0xc1dfffffffc00000, 0x0000000000000001,
    0x000fffffffffffff, 0x7fefffffffffffff, 0x3810000000000000,
    0x47efffffe0000000, 0x47efffff00000000, 0x36a0000000000000,
    0x4330000000000001, 0x3fdfffffffffffff,
    0x7ff80000deadbeef, 0xfffc000000000001, 0xfff00000ffffffff,
    0xbfe0000000000001, 0x4320000000000001, 0xc320000000000003,
    0xc32fffffffffffff,
};

// A lane of n bytes: an integer edge, a float edge of that width, or
// random bits
static u64 simdedge(u64 *rng, i32 n)
{
    static u64 const ints[] = {
        0, 1, 2, 3, 0x7f, 0x80, 0x81, 0xff, 0x100, 0x7fff, 0x8000, 0x8001,
        0xffff, 0x10000, 0x7fffffff, 0x80000000, 0x80000001, 0xffffffff,
        0x7fffffffffffffff, 0x8000000000000000, ~(u64)0, ~(u64)1, 0x40,
        0xc000, 0x4000, 16, 15, 31, 32,
    };
    u64 mask = n==8 ? ~(u64)0 : ((u64)1<<8*n) - 1;
    u64 r    = simdrng(rng);
    switch (r % 4) {
    case 0:  return ints[(r>>8) % countof(ints)] & mask;
    case 1:  return (ints[(r>>8) % countof(ints)] ^ mask) & mask;
    case 2:
        if (n == 4) return simdf32s[(r>>8) % countof(simdf32s)];
        if (n == 8) return simdf64s[(r>>8) % countof(simdf64s)];
        return (r >> 20) & mask;
    }
    return simdrng(rng) & mask;
}

static SimdV simdrand(u64 *rng, i32 n)
{
    SimdV v = {};
    for (i32 i = 0; i < 16/n; i++) {
        simdput(&v, n, i, simdedge(rng, n));
    }
    return v;
}

// Every non-memory op against the reference
static void unit_simd_ref(MrEnv *e)
{
    u64 rng = 0x2545f4914f6cdd1d;
    for (i32 op = IR_V128LOAD; op <= IR_CANONF64X2; op++) {
        i32 f = irinfo[op].format;
        if (f==FMT_DAI || f==FMT_SAI || f==FMT_LANEMEM) {
            continue;
        }
        i32  n  = 0;
        b32  fl = 0;
        char const *s = simdsuffix(op, &n, &fl);
        // operand shape: the input's lanes, which differ from the
        // result's for conversions, narrowing and widening
        i32 in = n;
        if (sfxstarts(s, "NARROW"))          in = 2*n;
        if (sfxstarts(s, "EXT") && !sfxstarts(s, "EXTRACT")) in = n/2;
        if (sfxstarts(s, "TRUNCSATF64") || sfx(s, "DEMOTEF64X2ZERO")) {
            in = 8;
        }
        if (sfxstarts(s, "CONVERTLOW") || sfx(s, "PROMOTELOWF32X4")) {
            in = 4;
        }
        if (sfx(s, "DOTI16X8S"))             in = 2;
        i32 fails = 0;
        for (i32 t = 0; t < 400; t++) {
            SimdV a = simdrand(&rng, in);
            SimdV b = simdrand(&rng, in);
            SimdV c = simdrand(&rng, simdrng(&rng)%2 ? 1 : 8);
            if (t%3==0 && (sfx(s, "SWIZZLE") || sfx(s, "SHUFFLE"))) {
                for (i32 i = 0; i < 16; i++) {      // mostly in range
                    simdput(&b, 1, i, simdrng(&rng) % 20);
                    simdput(&c, 1, i, simdrng(&rng) % 36);
                }
            }
            u64 x    = simdrng(&rng);
            i32 lane = (i32)(simdrng(&rng) % 40);
            if (t % 2) {
                x = simdedge(&rng, n) | (simdrng(&rng) << (8*n % 64 ? 8*n : 0));
            }
            SimdRef want = simdref(op, a, b, c, x, lane);
            SimdOut got  = simdrun(e, op, a, b, c, x, lane);
            b32 ok = simdvres(op) ? simdmatch(want, got.v) : want.x==got.x;
            if (!ok && fails++ < 3) {
                fprintf(stderr, "simd %s: a=%016llx%016llx b=%016llx%016llx"
                        " x=%llx lane=%d: got %016llx%016llx/%llx,"
                        " want %016llx%016llx/%llx\n", irnames[op],
                        a.s[1], a.s[0], b.s[1], b.s[0], x, lane,
                        got.v.s[1], got.v.s[0], got.x,
                        want.v.s[1], want.v.s[0], want.x);
            }
            expect(ok);
        }
    }
}


// The swaps and the image accessors

static void unit_simd_swap()
{
    u8 img[16];
    for (i32 i = 0; i < 16; i++) {
        img[i] = (u8)(0x10 + i);
    }
    u8x16 raw;
    __builtin_memcpy(&raw, img, 16);

    u16x8 v16 = swap16((u16x8)raw);
    u32x4 v32 = swap32((u32x4)raw);
    u64x2 v64 = swap64((u64x2)raw);
    u8 b16[16], b32[16], b64[16];
    __builtin_memcpy(b16, &v16, 16);
    __builtin_memcpy(b32, &v32, 16);
    __builtin_memcpy(b64, &v64, 16);
    for (i32 i = 0; i < 16; i++) {      // bytes reversed within lanes
        expect(b16[i] == img[(i & ~1)  + (1 - (i & 1))]);
        expect(b32[i] == img[(i & ~3)  + (3 - (i & 3))]);
        expect(b64[i] == img[(i & ~7)  + (7 - (i & 7))]);
    }
    expect(simdeq(SimdV{{swap16(v16)[0], 0}}, SimdV{{((u16x8)raw)[0], 0}}));
    u32x4 back = swap32(v32);
    expect(back[0]==((u32x4)raw)[0] && back[3]==((u32x4)raw)[3]);
    u64x2 back64 = swap64(v64);
    expect(back64[0]==((u64x2)raw)[0] && back64[1]==((u64x2)raw)[1]);

    // The accessors read lanes as the bytewise little-endian reading
    // does: on a big-endian host that is the swap of the raw load
    SimdV v = simd8({0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17,
                     0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f});
    u16x8 l16 = ld16(v.s);
    u32x4 l32 = ld32(v.s);
    u64x2 l64 = ld64(v.s);
    for (i32 i = 0; i < 8; i++) expect(l16[i] == simdlane(v, 2, i));
    for (i32 i = 0; i < 4; i++) expect(l32[i] == simdlane(v, 4, i));
    for (i32 i = 0; i < 2; i++) expect(l64[i] == simdlane(v, 8, i));
    expect(l32[0] == 0x13121110u);
    u32x4 bev = swap32((u32x4)raw);         // a big-endian raw load
    expect(SIMDBE ? bev[0]==0x13121110u : bev[0]==0x10111213u);
    SimdV w = {};
    st16(w.s, l16);  expect(simdeq(w, v));
    st32(w.s, l32);  expect(simdeq(w, v));
    st64(w.s, l64);  expect(simdeq(w, v));
    stf32(w.s, ldf32(v.s));  expect(simdeq(w, v));
    stf64(w.s, ldf64(v.s));  expect(simdeq(w, v));
}


// f32 lanes keep subnormals and IEEE NaN rules (§7.9). AArch32 NEON
// flushes subnormals, so there the f32 helpers go lane by lane through
// the scalar helpers (F32LANES): check the handlers, then the lane
// path itself, which other hosts never take through a handler.
static void unit_simd_subnormal(MrEnv *e)
{
    u32 s1 = 1, s2 = 2, sm = 0x007fffff, ninf = 0xff800000;
    SimdV one = simd32(s1, s1, s1, s1);
    SimdV zero = {};
    SimdV all = simd32(~0u, ~0u, ~0u, ~0u);

    SimdV a = simd32(s1, sm, 0x80000001, 0x00400000);
    SimdV b = simd32(s1, s1, 0x80000001, 0x00400000);
    SimdV sum = simd32(s2, 0x00800000, 0x80000002, 0x00800000);
    SimdV dif = simd32(0, 0x007ffffe, 0, 0);
    SimdV pro = {};     // a subnormal product underflows to +0
    SimdV big = simd32(0x3f800000, 0x40000000, 0xbf000000, 0x3f800000);
    expect(simdeq(simdv(e, IR_F32X4ADD, a, b), sum));
    expect(simdeq(simdv(e, IR_F32X4SUB, a, b), dif));
    expect(simdeq(simdv(e, IR_F32X4MUL, a, b), pro));
    expect(simdeq(simdv(e, IR_F32X4MUL, b, big),     // half an ulp: even
                  simd32(s1, s2, 0, 0x00400000)));
    expect(simdeq(simdv(e, IR_F32X4DIV, a, b),
                  simd32(0x3f800000, 0x4afffffe, 0x3f800000, 0x3f800000)));
    expect(simdeq(simdv(e, IR_F32X4LT, zero, one), all));
    expect(simdeq(simdv(e, IR_F32X4GT, one, zero), all));
    expect(simdeq(simdv(e, IR_F32X4LE, one, zero), zero));
    expect(simdeq(simdv(e, IR_F32X4GE, zero, one), zero));
    expect(simdeq(simdv(e, IR_F32X4EQ, one, zero), zero));
    expect(simdeq(simdv(e, IR_F32X4NE, one, zero), all));
    expect(simdeq(simdv(e, IR_F32X4PMIN, one, zero), zero));
    expect(simdeq(simdv(e, IR_F32X4PMAX, zero, one), one));
    // -inf + -inf is -inf, not a default NaN (spec simd_f32x4_arith)
    SimdV ni = simd32(ninf, ninf, ninf, ninf);
    expect(simdeq(simdv(e, IR_F32X4ADD, ni, ni), ni));

    // The lane path directly, with its out-of-line lane helpers
    SimdV r;
    zip32(r.s, a.s, b.s, lf32add);  expect(simdeq(r, sum));
    zip32(r.s, a.s, b.s, lf32sub);  expect(simdeq(r, dif));
    zip32(r.s, a.s, b.s, lf32mul);  expect(simdeq(r, pro));
    zip32(r.s, ni.s, ni.s, lf32add);  expect(simdeq(r, ni));
    zip32(r.s, b.s, big.s, lf32mul);
    expect(simdeq(r, simd32(s1, s2, 0, 0x00400000)));
    zip32(r.s, a.s, b.s, lf32div);
    expect(simdeq(r, simd32(0x3f800000, 0x4afffffe, 0x3f800000, 0x3f800000)));
    zip32(r.s, zero.s, one.s, lf32min);  expect(simdeq(r, zero));
    zip32(r.s, zero.s, one.s, lf32max);  expect(simdeq(r, one));
    zip32(r.s, zero.s, one.s, lf32lt);  expect(simdeq(r, all));
    zip32(r.s, one.s, zero.s, lf32gt);  expect(simdeq(r, all));
    zip32(r.s, one.s, zero.s, lf32le);  expect(simdeq(r, zero));
    zip32(r.s, zero.s, one.s, lf32ge);  expect(simdeq(r, zero));
    zip32(r.s, one.s, one.s, lf32eq);   expect(simdeq(r, all));
    SimdV nan = simd32(0x7fc00000, s1, 0x7fc00000, s1);
    zip32(r.s, nan.s, nan.s, lf32ne);
    expect(simdeq(r, simd32(~0u, 0, ~0u, 0)));
}


// Which NaN add and mul return (simdnanorder.wast): with two quiet NaN
// lanes, a's, through run() (at -O0 on x86-64 and AArch64, h_simd.inc's
// inline forms) and the helpers directly; a signaling a comes back
// quieted. sub rides along. GCC at -O0 on x86-64 returned b's.
static void unit_simd_nanorder(MrEnv *e)
{
    SimdV a32 = simd32(0x7fe00001, 0x7fe00002, 0xffe00003, 0x7fe00004);
    SimdV b32 = simd32(0x7fd00001, 0xffd00002, 0x7fd00003, 0x7fd00004);
    SimdV s32 = simd32(0x7fa00001, 0xffa00002, 0x7f800003, 0x7f800004);
    SimdV q32 = simd32(0x7fe00001, 0xffe00002, 0x7fc00003, 0x7fc00004);
    SimdV a64 = simd64(0x7ff8000000000011, 0xfff8000000000012);
    SimdV b64 = simd64(0x7ffc000000000001, 0xfffc000000000002);
    SimdV s64 = simd64(0x7ff0000000000011, 0xfff4000000000012);
    SimdV q64 = simd64(0x7ff8000000000011, 0xfffc000000000012);
    i32 ops32[] = {IR_F32X4ADD, IR_F32X4SUB, IR_F32X4MUL};
    i32 ops64[] = {IR_F64X2ADD, IR_F64X2SUB, IR_F64X2MUL};
    for (i32 i = 0; i < 3; i++) {
        expect(simdeq(simdv(e, ops32[i], a32, b32), a32));
        expect(simdeq(simdv(e, ops32[i], b32, a32), b32));
        expect(simdeq(simdv(e, ops32[i], s32, b32), q32));
        expect(simdeq(simdv(e, ops64[i], a64, b64), a64));
        expect(simdeq(simdv(e, ops64[i], b64, a64), b64));
        expect(simdeq(simdv(e, ops64[i], s64, b64), q64));
    }

    void (*f32s[])(u64 *, u64 *, u64 *) = {f32x4add, f32x4sub, f32x4mul};
    void (*f64s[])(u64 *, u64 *, u64 *) = {f64x2add, f64x2sub, f64x2mul};
    for (i32 i = 0; i < 3; i++) {
        SimdV r;
        f32s[i](r.s, a32.s, b32.s);  expect(simdeq(r, a32));
        f32s[i](r.s, s32.s, b32.s);  expect(simdeq(r, q32));
        f64s[i](r.s, a64.s, b64.s);  expect(simdeq(r, a64));
        f64s[i](r.s, s64.s, b64.s);  expect(simdeq(r, q64));
    }
}


// Whole-vector helpers to the bit, where unit_simd_ref takes any NaN and
// random lanes: min, max and rounding against numeric.cpp's helpers on
// every pair of float edges, each in every lane, saturating bytes on
// every pair, byte shuffles by every index in every lane, and lane loads
// at every lane, the destination apart and on each operand.
typedef void SimdBin(u64 *, u64 *, u64 *);
typedef void SimdLoadLane(u64 *, u64 *, u8 *, i32);

static void simdbin(MrEnv *e, i32 op, SimdBin *h, SimdV a, SimdV b, SimdV want)
{
    expect(simdeq(simdv(e, op, a, b), want));   // apart, and on a
    h(b.s, a.s, b.s);
    expect(simdeq(b, want));
}

static void unit_simd_exact(MrEnv *e)
{
    struct { i32 op; SimdBin *h; u32 (*f)(u32, u32); } mm32[] = {
        {IR_F32X4MIN, f32x4min, f32min}, {IR_F32X4MAX, f32x4max, f32max},
    };
    struct { i32 op; u32 (*f)(u32); } rd32[] = {
        {IR_F32X4CEIL,  f32ceil},  {IR_F32X4FLOOR,   f32floor},
        {IR_F32X4TRUNC, f32trunc}, {IR_F32X4NEAREST, f32nearest},
    };
    i32 n32 = countof(simdf32s);
    for (i32 t = 0; t < n32*n32; t++) {
        SimdV a = {}, b = {}, want = {};
        for (i32 i = 0; i < 4; i++) {
            simdput(&a, 4, i, simdf32s[(t + i)/n32 % n32]);
            simdput(&b, 4, i, simdf32s[(t + i) % n32]);
        }
        for (i32 k = 0; k < countof(mm32); k++) {
            for (i32 i = 0; i < 4; i++) {
                u32 x = (u32)simdlane(a, 4, i), y = (u32)simdlane(b, 4, i);
                simdput(&want, 4, i, mm32[k].f(x, y));
            }
            simdbin(e, mm32[k].op, mm32[k].h, a, b, want);
        }
        for (i32 k = 0; t<n32 && k<countof(rd32); k++) {
            for (i32 i = 0; i < 4; i++) {
                simdput(&want, 4, i, rd32[k].f((u32)simdlane(b, 4, i)));
            }
            expect(simdeq(simdv(e, rd32[k].op, b), want));
        }
    }

    struct { i32 op; SimdBin *h; u64 (*f)(u64, u64); } mm64[] = {
        {IR_F64X2MIN, f64x2min, f64min}, {IR_F64X2MAX, f64x2max, f64max},
    };
    struct { i32 op; u64 (*f)(u64); } rd64[] = {
        {IR_F64X2CEIL,  f64ceil},  {IR_F64X2FLOOR,   f64floor},
        {IR_F64X2TRUNC, f64trunc}, {IR_F64X2NEAREST, f64nearest},
    };
    i32 n64 = countof(simdf64s);
    for (i32 t = 0; t < n64*n64; t++) {
        u64 x[2] = {simdf64s[t/n64], simdf64s[(t + 1)/n64 % n64]};
        u64 y[2] = {simdf64s[t%n64], simdf64s[(t + 1) % n64]};
        SimdV a = simd64(x[0], x[1]), b = simd64(y[0], y[1]);
        for (i32 k = 0; k < countof(mm64); k++) {
            simdbin(e, mm64[k].op, mm64[k].h, a, b,
                    simd64(mm64[k].f(x[0], y[0]), mm64[k].f(x[1], y[1])));
        }
        for (i32 k = 0; t<n64 && k<countof(rd64); k++) {
            expect(simdeq(simdv(e, rd64[k].op, b),
                          simd64(rd64[k].f(y[0]), rd64[k].f(y[1]))));
        }
    }

    for (i32 t = 0; t < 65536; t += 16) {
        SimdV a = {}, b = {}, sum = {}, dif = {};
        for (i32 i = 0; i < 16; i++) {
            i32 x = (i8)((t + i)>>8), y = (i8)(t + i);
            simdput(&a, 1, i, (u64)x);
            simdput(&b, 1, i, (u64)y);
            simdput(&sum, 1, i, (u64)clampi(x + y, -128, 127));
            simdput(&dif, 1, i, (u64)clampi(x - y, -128, 127));
        }
        simdbin(e, IR_I8X16ADDSATS, i8x16addsats, a, b, sum);
        simdbin(e, IR_I8X16SUBSATS, i8x16subsats, a, b, dif);
    }

    SimdV a = {}, b = {};
    for (i32 i = 0; i < 16; i++) {
        simdput(&a, 1, i, (u64)(0xa0 + i));
        simdput(&b, 1, i, (u64)(0xb0 + i));
    }
    for (i32 t = 0; t < 256; t++) {
        SimdV idx = {}, swizzle = {}, shuffle = {};
        for (i32 i = 0; i < 16; i++) {
            i32 x = (t + i) & 255;
            simdput(&idx, 1, i, (u64)x);
            simdput(&swizzle, 1, i, (u64)(x<16 ? 0xa0 + x : 0));
            simdput(&shuffle, 1, i, (u64)(0xa0 + (x & 31)));
        }
        simdbin(e, IR_I8X16SWIZZLE, i8x16swizzle, a, idx, swizzle);
        expect(simdeq(simdv(e, IR_I8X16SHUFFLE, a, b, idx), shuffle));
        SimdV d = b;
        i8x16shuffle(d.s, a.s, d.s, (u8 *)idx.s);
        expect(simdeq(d, shuffle));
    }

    SimdLoadLane *loads[] = {
        v128load8lane, v128load16lane, v128load32lane, v128load64lane,
    };
    u8 m[16];
    for (i32 i = 0; i < 16; i++) m[i] = (u8)(0xf0 - 7*i);
    for (i32 k = 0; k < 32*countof(loads); k++) {
        i32   n = 1 << k/32;
        SimdV v = simd64(0x0706050403020100, 0x0f0e0d0c0b0a0908);
        SimdV want = v;
        for (i32 i = 0; i < n; i++) {
            simdput(&want, 1, n*(k % (16/n)) + i, m[k%8 + i]);
        }
        loads[k/32](v.s, v.s, m + k%8, k%32);
        expect(simdeq(v, want));
    }
}


// Hand vectors

static void unit_simd_vectors(MrEnv *e)
{
    SimdV z = {};
    u64   garbage = 0xdeadbeef00000000;

    // Integer arithmetic and saturation
    SimdV a8 = simd8({0x7f, 0x80, 0xff, 0x01, 0x00, 0x7f, 0x80, 0xfe,
                      0x10, 0x20, 0x30, 0x40, 0x50, 0x60, 0x70, 0x90});
    SimdV b8 = simd8({0x01, 0xff, 0x01, 0xff, 0x80, 0x80, 0x80, 0x03,
                      0x10, 0x20, 0x30, 0x40, 0x50, 0x60, 0x70, 0x90});
    expect(simdeq(simdv(e, IR_I8X16ADD, a8, b8),
                  simd8({0x80, 0x7f, 0x00, 0x00, 0x80, 0xff, 0x00, 0x01,
                         0x20, 0x40, 0x60, 0x80, 0xa0, 0xc0, 0xe0, 0x20})));
    expect(simdeq(simdv(e, IR_I8X16ADDSATS, a8, b8),
                  simd8({0x7f, 0x80, 0x00, 0x00, 0x80, 0xff, 0x80, 0x01,
                         0x20, 0x40, 0x60, 0x7f, 0x7f, 0x7f, 0x7f, 0x80})));
    expect(simdeq(simdv(e, IR_I8X16ADDSATU, a8, b8),
                  simd8({0x80, 0xff, 0xff, 0xff, 0x80, 0xff, 0xff, 0xff,
                         0x20, 0x40, 0x60, 0x80, 0xa0, 0xc0, 0xe0, 0xff})));
    expect(simdeq(simdv(e, IR_I8X16SUBSATS, a8, b8),
                  simd8({0x7e, 0x81, 0xfe, 0x02, 0x7f, 0x7f, 0x00, 0xfb,
                         0, 0, 0, 0, 0, 0, 0, 0})));
    expect(simdeq(simdv(e, IR_I8X16SUBSATU, a8, b8),
                  simd8({0x7e, 0x00, 0xfe, 0x00, 0x00, 0x00, 0x00, 0xfb,
                         0, 0, 0, 0, 0, 0, 0, 0})));
    expect(simdeq(simdv(e, IR_I8X16ABS, a8),
                  simd8({0x7f, 0x80, 0x01, 0x01, 0x00, 0x7f, 0x80, 0x02,
                         0x10, 0x20, 0x30, 0x40, 0x50, 0x60, 0x70, 0x70})));
    expect(simdeq(simdv(e, IR_I8X16POPCNT, a8),
                  simd8({7, 1, 8, 1, 0, 7, 1, 7, 1, 1, 2, 1, 2, 2, 3, 2})));
    expect(simdeq(simdv(e, IR_I8X16AVGRU, a8, b8),
                  simd8({0x40, 0xc0, 0x80, 0x80, 0x40, 0x80, 0x80, 0x81,
                         0x10, 0x20, 0x30, 0x40, 0x50, 0x60, 0x70, 0x90})));
    expect(simdeq(simdv(e, IR_I32X4ABS, simd32(0x80000000, 0xffffffff, 5, 0)),
                  simd32(0x80000000, 1, 5, 0)));
    expect(simdeq(simdv(e, IR_I64X2ABS, simd64((u64)1<<63, ~(u64)0)),
                  simd64((u64)1<<63, 1)));
    expect(simdeq(simdv(e, IR_I64X2MUL, simd64(0x100000001, ~(u64)0),
                        simd64(0x100000001, ~(u64)0)),
                  simd64(0x200000001, 1)));
    expect(simdeq(simdv(e, IR_I16X8MUL, simd16(0x8000, 0xffff, 300, 7, 0, 0, 0, 0),
                        simd16(0x8000, 0xffff, 300, 9, 0, 0, 0, 0)),
                  simd16(0, 1, 0x5f90, 63, 0, 0, 0, 0)));

    // q15mulr: the one overflow saturates; rounding is half up
    SimdV q = simd16(0x8000, 0x8000, 0x4000, 0x7fff, 0xffff, 1, 0x0001, 0);
    SimdV p = simd16(0x8000, 0x7fff, 0x4000, 0x7fff, 0xffff, 0x4000, 0xc000, 0);
    expect(simdeq(simdv(e, IR_I16X8Q15MULRSATS, q, p),
                  simd16(0x7fff, 0x8001, 0x2000, 0x7ffe, 0, 1, 0, 0)));

    // dot: (-32768)^2 * 2 wraps to -2^31
    expect(simdeq(simdv(e, IR_I32X4DOTI16X8S,
                        simd16(0x8000, 0x8000, 1, 2, 0xffff, 3, 7, 0),
                        simd16(0x8000, 0x8000, 3, 4, 2, 0xffff, 1, 0)),
                  simd32(0x80000000, 11, 0xfffffffb, 7)));

    // Narrowing saturates; unsigned narrowing reads signed inputs
    SimdV n16 = simd16(0x7fff, 0x8000, 0x0080, 0xff7f, 0x00ff, 0x0100,
                       0xffff, 5);
    expect(simdeq(simdv(e, IR_I8X16NARROWI16X8S, n16, n16),
                  simd8({0x7f, 0x80, 0x7f, 0x80, 0x7f, 0x7f, 0xff, 5,
                         0x7f, 0x80, 0x7f, 0x80, 0x7f, 0x7f, 0xff, 5})));
    expect(simdeq(simdv(e, IR_I8X16NARROWI16X8U, n16, z),
                  simd8({0xff, 0, 0x80, 0, 0xff, 0xff, 0, 5,
                         0, 0, 0, 0, 0, 0, 0, 0})));
    expect(simdeq(simdv(e, IR_I16X8NARROWI32X4U,
                        simd32(0x10000, 0xffffffff, 0x8000, 0x7fffffff), z),
                  simd16(0xffff, 0, 0x8000, 0xffff, 0, 0, 0, 0)));

    // Widening, pairwise sums, extended products
    expect(simdeq(simdv(e, IR_I16X8EXTENDHIGHI8X16S, a8),
                  simd16(0x10, 0x20, 0x30, 0x40, 0x50, 0x60, 0x70, 0xff90)));
    expect(simdeq(simdv(e, IR_I16X8EXTENDLOWI8X16U, a8),
                  simd16(0x7f, 0x80, 0xff, 0x01, 0, 0x7f, 0x80, 0xfe)));
    expect(simdeq(simdv(e, IR_I64X2EXTENDHIGHI32X4S, simd32(0, 0, 0x80000000, 1)),
                  simd64(0xffffffff80000000, 1)));
    expect(simdeq(simdv(e, IR_I16X8EXTADDPAIRWISEI8X16S, a8),
                  simd16(0xffff, 0x0000, 0x007f, 0xff7e, 0x0030, 0x0070,
                         0x00b0, 0x0000)));
    expect(simdeq(simdv(e, IR_I32X4EXTADDPAIRWISEI16X8U,
                        simd16(0xffff, 0xffff, 1, 2, 0, 0, 0x8000, 0x8000)),
                  simd32(0x1fffe, 3, 0, 0x10000)));
    expect(simdeq(simdv(e, IR_I32X4EXTMULHIGHI16X8U,
                        simd16(0, 0, 0, 0, 0xffff, 2, 0, 0),
                        simd16(0, 0, 0, 0, 0xffff, 3, 0, 0)),
                  simd32(0xfffe0001, 6, 0, 0)));
    expect(simdeq(simdv(e, IR_I64X2EXTMULLOWI32X4S,
                        simd32(0x80000000, 0xffffffff, 0, 0),
                        simd32(0x80000000, 7, 0, 0)),
                  simd64(0x4000000000000000, 0xfffffffffffffff9)));

    // Shifts mask their counts to the lane width
    SimdV s32 = simd32(0x80000001, 1, 0xffffffff, 0x40000000);
    expect(simdeq(simdv(e, IR_I32X4SHRS, s32, z, z, garbage | 33),
                  simd32(0xc0000000, 0, 0xffffffff, 0x20000000)));
    expect(simdeq(simdv(e, IR_I32X4SHRU, s32, z, z, 32),
                  s32));
    expect(simdeq(simdv(e, IR_I8X16SHL, a8, z, z, 9),
                  simd8({0xfe, 0x00, 0xfe, 0x02, 0x00, 0xfe, 0x00, 0xfc,
                         0x20, 0x40, 0x60, 0x80, 0xa0, 0xc0, 0xe0, 0x20})));
    expect(simdeq(simdv(e, IR_I64X2SHRS, simd64((u64)1<<63, 4), z, z, 127),
                  simd64(~(u64)0, 0)));

    // Bitwise, tests, bitmasks
    SimdV m = simd64(0xff00ff00ff00ff00, 0x0123456789abcdef);
    expect(simdeq(simdv(e, IR_V128BITSELECT, simd64(~(u64)0, ~(u64)0), z, m), m));
    expect(simdeq(simdv(e, IR_V128ANDNOT, m, simd64(~(u64)0, 0)),
                  simd64(0, simdlane(m, 8, 1))));
    expect(simdx(e, IR_V128ANYTRUE, simd64(0, 1)) == 1);
    expect(simdx(e, IR_V128ANYTRUE, z) == 0);
    expect(simdx(e, IR_I8X16ALLTRUE, m) == 0);
    expect(simdx(e, IR_I16X8ALLTRUE, simd16(1, 1, 1, 1, 1, 1, 1, 0x100)) == 1);
    expect(simdx(e, IR_I32X4ALLTRUE, simd32(1, 1, 0, 1)) == 0);
    expect(simdx(e, IR_I64X2ALLTRUE, simd64(1, (u64)1<<63)) == 1);
    expect(simdx(e, IR_I8X16BITMASK, a8) == 0x80c6);
    expect(simdx(e, IR_I16X8BITMASK, n16) == 0x4a);
    expect(simdx(e, IR_I32X4BITMASK, s32) == 0x5);
    expect(simdx(e, IR_I64X2BITMASK, simd64(0, (u64)1<<63)) == 2);

    // Lanes: masked indexes; signed extraction is an i32, zero-extended
    expect(simdx(e, IR_I8X16EXTRACTLANES, a8, 1) == 0xffffff80);
    expect(simdx(e, IR_I8X16EXTRACTLANEU, a8, 17) == 0x80);
    expect(simdx(e, IR_I16X8EXTRACTLANES, n16, 9) == 0xffff8000);
    expect(simdx(e, IR_I32X4EXTRACTLANE, s32, 2) == 0xffffffff);
    expect(simdx(e, IR_I64X2EXTRACTLANE, m, 3) == simdlane(m, 8, 1));
    expect(simdeq(simdv(e, IR_I32X4REPLACELANE, s32, z, z, garbage | 7, 5),
                  simd32(0x80000001, 7, 0xffffffff, 0x40000000)));
    expect(simdeq(simdv(e, IR_I8X16SPLAT, z, z, z, 0x1234),
                  simd64(0x3434343434343434, 0x3434343434343434)));
    expect(simdeq(simdv(e, IR_I16X8SPLAT, z, z, z, garbage | 0x1234),
                  simd64(0x1234123412341234, 0x1234123412341234)));
    expect(simdeq(simdv(e, IR_I32X4SPLAT, z, z, z, garbage | 0x3f800000),
                  simd32(0x3f800000, 0x3f800000, 0x3f800000, 0x3f800000)));

    // Shuffle indexes are masked to 5 bits; swizzle zeroes from 16 up
    SimdV idx = simd8({0, 16, 31, 15, 32, 63, 1, 17, 2, 18, 3, 19, 4, 20,
                       5, 21});
    SimdV sb  = simd8({0xa0, 0xa1, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7,
                       0xa8, 0xa9, 0xaa, 0xab, 0xac, 0xad, 0xae, 0xaf});
    expect(simdeq(simdv(e, IR_I8X16SHUFFLE, a8, sb, idx),
                  simd8({0x7f, 0xa0, 0xaf, 0x90, 0x7f, 0xaf, 0x80, 0xa1,
                         0xff, 0xa2, 0x01, 0xa3, 0x00, 0xa4, 0x7f, 0xa5})));
    expect(simdeq(simdv(e, IR_I8X16SWIZZLE, sb,
                        simd8({15, 16, 0, 0xff, 0x80, 1, 2, 3,
                               4, 5, 6, 7, 8, 9, 10, 11})),
                  simd8({0xaf, 0, 0xa0, 0, 0, 0xa1, 0xa2, 0xa3,
                         0xa4, 0xa5, 0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xab})));

    // Float min and max: NaN wins, -0 < +0; pmin and pmax pick operands
    u32 nan = 0x7fc00000, snan = 0x7fa00001, nz = 0x80000000;
    SimdV fa = simd32(nan, nz, 0, 0x3f800000);
    SimdV fb = simd32(0x3f800000, 0, nz, snan);
    SimdV r  = simdv(e, IR_F32X4MIN, fa, fb);
    expect(fnan32(simdlane(r, 4, 0)) && fnan32(simdlane(r, 4, 3)));
    expect(simdlane(r, 4, 1)==nz && simdlane(r, 4, 2)==nz);
    r = simdv(e, IR_F32X4MAX, fa, fb);
    expect(fnan32(simdlane(r, 4, 0)) && fnan32(simdlane(r, 4, 3)));
    expect(simdlane(r, 4, 1)==0 && simdlane(r, 4, 2)==0);
    expect(simdeq(simdv(e, IR_F32X4PMIN, fa, fb), simd32(nan, nz, 0, 0x3f800000)));
    expect(simdeq(simdv(e, IR_F32X4PMAX, fa, fb), simd32(nan, nz, 0, 0x3f800000)));
    expect(simdeq(simdv(e, IR_F64X2PMIN, simd64(0x4000000000000000, 0),
                        simd64(0x3ff0000000000000, 0x8000000000000000)),
                  simd64(0x3ff0000000000000, 0)));
    expect(simdeq(simdv(e, IR_F32X4NEG, fa), simd32(0xffc00000, 0, nz, 0xbf800000)));
    expect(simdeq(simdv(e, IR_F64X2ABS, simd64(0xfff8000000000001, 0x8000000000000000)),
                  simd64(0x7ff8000000000001, 0)));
    expect(simdeq(simdv(e, IR_F32X4EQ, fa, fa), simd32(0, ~0u, ~0u, ~0u)));
    expect(simdeq(simdv(e, IR_F32X4NE, fa, fb), simd32(~0u, 0, 0, ~0u)));
    expect(simdeq(simdv(e, IR_F64X2LT, simd64(0xfff0000000000000, 0x7ff8000000000000),
                        simd64(0, 0)),
                  simd64(~(u64)0, 0)));

    // nearest rounds ties to even; ceil of -0.5 is -0
    expect(simdeq(simdv(e, IR_F32X4NEAREST,
                        simd32(0x3f000000, 0x3fc00000, 0x40200000, 0xc0200000)),
                  simd32(0, 0x40000000, 0x40000000, 0xc0000000)));
    expect(simdeq(simdv(e, IR_F32X4CEIL, simd32(0xbf000000, 0x3f000000, nz, 0x7f800000)),
                  simd32(nz, 0x3f800000, nz, 0x7f800000)));
    expect(simdeq(simdv(e, IR_F64X2FLOOR, simd64(0xbfe0000000000000, 0x3fe0000000000000)),
                  simd64(0xbff0000000000000, 0)));
    expect(simdeq(simdv(e, IR_F64X2SQRT, simd64(0x4010000000000000, (u64)1<<63)),
                  simd64(0x4000000000000000, (u64)1<<63)));
    expect(fnan64(simdlane(simdv(e, IR_F64X2SQRT, simd64(0xbff0000000000000, 0)), 8, 0)));

    // trunc_sat: NaN is 0, out of range clamps; the f64 forms zero the
    // high lanes
    expect(simdeq(simdv(e, IR_I32X4TRUNCSATF32X4S,
                        simd32(nan, 0x4f000000, 0xcf000001, 0xbfc00000)),
                  simd32(0, 0x7fffffff, 0x80000000, 0xffffffff)));
    expect(simdeq(simdv(e, IR_I32X4TRUNCSATF32X4U,
                        simd32(0xbf7fffff, 0x4f800000, 0x4f7fffff, 0xff800000)),
                  simd32(0, 0xffffffff, 0xffffff00, 0)));
    expect(simdeq(simdv(e, IR_I32X4TRUNCSATF64X2SZERO,
                        simd64(0x41dfffffffc00000, 0xc1e0000000200000)),
                  simd32(0x7fffffff, 0x80000000, 0, 0)));
    expect(simdeq(simdv(e, IR_I32X4TRUNCSATF64X2UZERO,
                        simd64(0x41efffffffe00000, 0x7ff8000000000000)),
                  simd32(0xffffffff, 0, 0, 0)));

    // Conversions
    expect(simdeq(simdv(e, IR_F32X4CONVERTI32X4U,
                        simd32(0xffffffff, 0x80000000, 1, 0x01000001)),
                  simd32(0x4f800000, 0x4f000000, 0x3f800000, 0x4b800000)));
    expect(simdeq(simdv(e, IR_F32X4CONVERTI32X4S,
                        simd32(0xffffffff, 0x80000000, 1, 0x01000003)),
                  simd32(0xbf800000, 0xcf000000, 0x3f800000, 0x4b800002)));
    expect(simdeq(simdv(e, IR_F64X2CONVERTLOWI32X4U, simd32(0xffffffff, 0, 9, 9)),
                  simd64(0x41efffffffe00000, 0)));
    expect(simdeq(simdv(e, IR_F64X2CONVERTLOWI32X4S, simd32(0xffffffff, 0, 9, 9)),
                  simd64(0xbff0000000000000, 0)));
    expect(simdeq(simdv(e, IR_F32X4DEMOTEF64X2ZERO,
                        simd64(0x3ff0000000000000, 0x7ff0000000000000)),
                  simd32(0x3f800000, 0x7f800000, 0, 0)));
    r = simdv(e, IR_F64X2PROMOTELOWF32X4, simd32(snan, 0xbf800000, 1, 1));
    expect(fnan64(simdlane(r, 8, 0)) && (simdlane(r, 8, 0) & 0x0008000000000000));
    expect(simdlane(r, 8, 1) == 0xbff0000000000000);
    expect(simdeq(simdv(e, IR_CANONF32X4, simd32(0xffc00001, snan, nz, 1)),
                  simd32(nan, nan, nz, 1)));
    expect(simdeq(simdv(e, IR_CANONF64X2, simd64(0xfff0000000000001, 5)),
                  simd64(0x7ff8000000000000, 5)));
}


// Memory

// Link one memory op: DAI or SAI with ri, LANEMEM with r and w.lo.
static void simdmemop(MrEnv *e, i32 op, u16 d, u16 a, u16 b, u16 lane,
                      u32 offset)
{
    Cell *ip = mrop(e, op);
    if (irinfo[op].format == FMT_LANEMEM) {
        ip[1].r    = {d, a, b, lane};
        ip[2].w.lo = offset;
    } else {
        ip[1].ri.d = d;
        ip[1].ri.a = a;
        ip[1].ri.i = (i32)offset;
    }
}

static void unit_simd_mem(MrEnv *e)
{
    u8 *m = mrmembuf;
    i32 size = 1<<16;

    // Every load form, at an unaligned address
    struct { i32 op; SimdV want; } loads[] = {
        {IR_V128LOAD,      simd8({0x80, 0x81, 0x82, 0x83, 0x84, 0x85,
                                  0x86, 0x87, 0x08, 0x09, 0x0a, 0x0b,
                                  0x0c, 0x0d, 0x0e, 0x0f})},
        {IR_V128LOAD8X8S,  simd16(0xff80, 0xff81, 0xff82, 0xff83, 0xff84,
                                  0xff85, 0xff86, 0xff87)},
        {IR_V128LOAD8X8U,  simd16(0x80, 0x81, 0x82, 0x83, 0x84, 0x85,
                                  0x86, 0x87)},
        {IR_V128LOAD16X4S, simd32(0xffff8180, 0xffff8382, 0xffff8584,
                                  0xffff8786)},
        {IR_V128LOAD16X4U, simd32(0x8180, 0x8382, 0x8584, 0x8786)},
        {IR_V128LOAD32X2S, simd64(0xffffffff83828180, 0xffffffff87868584)},
        {IR_V128LOAD32X2U, simd64(0x83828180, 0x87868584)},
        {IR_V128LOAD8SPLAT,  simd64(0x8080808080808080, 0x8080808080808080)},
        {IR_V128LOAD16SPLAT, simd64(0x8180818081808180, 0x8180818081808180)},
        {IR_V128LOAD32SPLAT, simd64(0x8382818083828180, 0x8382818083828180)},
        {IR_V128LOAD64SPLAT, simd64(0x8786858483828180, 0x8786858483828180)},
        {IR_V128LOAD32ZERO,  simd64(0x83828180, 0)},
        {IR_V128LOAD64ZERO,  simd64(0x8786858483828180, 0)},
    };
    for (i32 k = 0; k < countof(loads); k++) {
        mrreset(e);
        for (i32 i = 0; i < 16; i++) {
            m[301+i] = (u8)(i<8 ? 0x80+i : i);
        }
        e->stack[0] = 0xffffffff00000100;   // address 256, dirty upper half
        simdmemop(e, loads[k].op, 2, 0, 0, 0, 45);
        expect(mrgo(e) == SWASHM_OK);
        SimdV got = {{e->stack[2], e->stack[3]}};
        expect(simdeq(got, loads[k].want));
        expect(e->stack[4] == 0xdeadbeef);
    }

    // v128.store writes the image as is
    mrreset(e);
    e->stack[0] = 7;
    SimdV img = simd64(0x0706050403020100, 0x0f0e0d0c0b0a0908);
    e->stack[2] = img.s[0];
    e->stack[3] = img.s[1];
    simdmemop(e, IR_V128STORE, 2, 0, 0, 0, 3);
    expect(mrgo(e) == SWASHM_OK);
    for (i32 i = 0; i < 16; i++) {
        expect(m[10+i] == i);
    }
    expect(m[9]==0 && m[26]==0);

    // Bounds: each form's last in-bounds address, then one past, which
    // traps with nothing written; an offset past 2^32 does not wrap
    struct { i32 op; i32 n; } widths[] = {
        {IR_V128LOAD, 16},       {IR_V128LOAD8X8S, 8},   {IR_V128LOAD32X2U, 8},
        {IR_V128LOAD8SPLAT, 1},  {IR_V128LOAD16SPLAT, 2}, {IR_V128LOAD32SPLAT, 4},
        {IR_V128LOAD64SPLAT, 8}, {IR_V128LOAD32ZERO, 4},  {IR_V128LOAD64ZERO, 8},
        {IR_V128STORE, 16},
        {IR_V128LOAD8LANE, 1},   {IR_V128LOAD16LANE, 2},  {IR_V128LOAD32LANE, 4},
        {IR_V128LOAD64LANE, 8},  {IR_V128STORE8LANE, 1},  {IR_V128STORE16LANE, 2},
        {IR_V128STORE32LANE, 4}, {IR_V128STORE64LANE, 8},
        {IR_V128LOAD8X4S, 4},    {IR_V128LOAD8X4U, 4},
    };
    for (i32 k = 0; k < countof(widths); k++) {
        i32 op = widths[k].op;
        i32 n  = widths[k].n;
        mrreset(e);
        e->stack[0] = (u64)(size - n - 10);
        e->stack[2] = 0x1111111111111111;
        e->stack[3] = 0x2222222222222222;
        e->stack[4] = 0x3333333333333333;
        e->stack[5] = 0x4444444444444444;
        simdmemop(e, op, 2, 0, 4, 0, 10);
        expect(mrgo(e) == SWASHM_OK);

        mrreset(e);
        e->stack[0] = (u64)(size - n - 10);
        simdmemop(e, op, 2, 0, 4, 0, 11);
        expect(mrgo(e) == SWASHM_TRAP);
        expect(e->x.trap == SWASHM_TRAP_MEMORY);
        expect(e->x.r.ip == e->ir);
        expect(e->stack[2] == 0xdeadbeef);
        expect(m[size-1] == 0);

        mrreset(e);
        e->stack[0] = 0xffffffff;
        simdmemop(e, op, 2, 0, 4, 0, 0xffffffff);
        expect(mrgo(e) == SWASHM_TRAP);
        expect(e->x.trap == SWASHM_TRAP_MEMORY);

        mrreset(e);
        e->stack[0] = 1;            // 1 + 0xffffffff is 2^32, not 0
        simdmemop(e, op, 2, 0, 4, 0, 0xffffffff);
        expect(mrgo(e) == SWASHM_TRAP);
    }

    // Lane loads replace one lane of r.b; lane stores store one lane.
    // Lane indexes are masked to the shape's count.
    struct { i32 load, store, n, lane; } lanes[] = {
        {IR_V128LOAD8LANE,  IR_V128STORE8LANE,  1, 13},
        {IR_V128LOAD8LANE,  IR_V128STORE8LANE,  1, 16+3},
        {IR_V128LOAD16LANE, IR_V128STORE16LANE, 2, 7},
        {IR_V128LOAD16LANE, IR_V128STORE16LANE, 2, 8+2},
        {IR_V128LOAD32LANE, IR_V128STORE32LANE, 4, 1},
        {IR_V128LOAD32LANE, IR_V128STORE32LANE, 4, 0xffff},
        {IR_V128LOAD64LANE, IR_V128STORE64LANE, 8, 1},
        {IR_V128LOAD64LANE, IR_V128STORE64LANE, 8, 2},
    };
    SimdV base = simd8({0xa0, 0xa1, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7,
                        0xa8, 0xa9, 0xaa, 0xab, 0xac, 0xad, 0xae, 0xaf});
    for (i32 k = 0; k < countof(lanes); k++) {
        i32 n = lanes[k].n;
        i32 l = lanes[k].lane & (16/n - 1);
        mrreset(e);
        for (i32 i = 0; i < 8; i++) {
            m[1000+i] = (u8)(0x50 + i);
        }
        e->stack[0] = 990;
        e->stack[4] = base.s[0];
        e->stack[5] = base.s[1];
        simdmemop(e, lanes[k].load, 6, 0, 4, (u16)lanes[k].lane, 10);
        simdmemop(e, lanes[k].store, 0, 0, 4, (u16)lanes[k].lane, 2000);
        expect(mrgo(e) == SWASHM_OK);
        SimdV want = base;
        for (i32 i = 0; i < n; i++) {
            simdput(&want, 1, n*l + i, (u64)(0x50 + i));
        }
        SimdV got = {{e->stack[6], e->stack[7]}};
        expect(simdeq(got, want));
        expect(e->stack[4]==base.s[0] && e->stack[5]==base.s[1]);
        for (i32 i = 0; i < n; i++) {
            expect(m[2990+i] == 0xa0 + n*l + i);
        }
        expect(m[2989]==0 && m[2990+n]==0);
        expect(e->stack[0] == 990);
    }

    // In place: a lane load over its own v128 operand
    mrreset(e);
    m[40] = 0x99;
    e->stack[0] = 40;
    e->stack[4] = base.s[0];
    e->stack[5] = base.s[1];
    simdmemop(e, IR_V128LOAD8LANE, 4, 0, 4, 15, 0);
    expect(mrgo(e) == SWASHM_OK);
    expect(e->stack[4]==base.s[0] && simdlane(SimdV{{0, e->stack[5]}}, 1, 15)==0x99);
}

// The superinstructions (irops_simd.inc) against the plain ops they
// replace: shifts by an immediate, the extend pair, K ops with their
// constant in cells 2-3 (r.b unused), and A loads, whose address wraps
// at 2^32 before the bounds check.
static void unit_simd_fused(MrEnv *e)
{
    u64 rng = 0x9e3779b97f4a7c15;
    struct { i32 plain, fused; } shifts[] = {
        {IR_I8X16SHL,  IR_I8X16SHLI},  {IR_I8X16SHRS, IR_I8X16SHRSI},
        {IR_I8X16SHRU, IR_I8X16SHRUI}, {IR_I16X8SHL,  IR_I16X8SHLI},
        {IR_I16X8SHRS, IR_I16X8SHRSI}, {IR_I16X8SHRU, IR_I16X8SHRUI},
        {IR_I32X4SHL,  IR_I32X4SHLI},  {IR_I32X4SHRS, IR_I32X4SHRSI},
        {IR_I32X4SHRU, IR_I32X4SHRUI}, {IR_I64X2SHL,  IR_I64X2SHLI},
        {IR_I64X2SHRS, IR_I64X2SHRSI}, {IR_I64X2SHRU, IR_I64X2SHRUI},
    };
    for (i32 k = 0; k < countof(shifts); k++) {
        expect(irinfo[shifts[k].fused].format == FMT_DABI);
        for (i32 t = 0; t < 200; t++) {
            SimdV a = simdrand(&rng, 1);
            u32   n = (u32)simdrng(&rng);
            n = t<70 ? (u32)t : n;              // every count, then any
            SimdV want = simdv(e, shifts[k].plain, a, {}, {}, n);
            SimdV got  = simdv(e, shifts[k].fused, a, {}, {}, 0, n&63);
            expect(simdeq(want, got));
        }
    }

    struct { i32 plain, fused; } konst[] = {
        {IR_V128AND,  IR_V128ANDK},  {IR_V128OR,   IR_V128ORK},
        {IR_V128XOR,  IR_V128XORK},  {IR_I8X16ADD, IR_I8X16ADDK},
        {IR_I16X8ADD, IR_I16X8ADDK}, {IR_I32X4ADD, IR_I32X4ADDK},
        {IR_I64X2ADD, IR_I64X2ADDK}, {IR_I16X8MUL, IR_I16X8MULK},
        {IR_I32X4MUL, IR_I32X4MULK},
    };
    for (i32 k = 0; k < countof(konst); k++) {
        expect(irinfo[konst[k].fused].format == FMT_SHUF);
        for (i32 t = 0; t < 200; t++) {
            i32   n = 1 << (simdrng(&rng) % 4);
            SimdV a = simdrand(&rng, n);
            SimdV b = simdrand(&rng, n);
            SimdV want = simdv(e, konst[k].plain, a, b);
            SimdV got  = simdv(e, konst[k].fused, a, {}, b);  // b in cells 2-3
            expect(simdeq(want, got));
        }
    }

    for (i32 t = 0; t < 200; t++) {
        SimdV a = simdrand(&rng, 1);
        expect(simdeq(simdv(e, IR_I32X4EXTENDLOWI8X16U, a),
            simdv(e, IR_I32X4EXTENDLOWI16X8U,
                  simdv(e, IR_I16X8EXTENDLOWI8X16U, a))));
        expect(simdeq(simdv(e, IR_I32X4EXTENDLOWI8X16S, a),
            simdv(e, IR_I32X4EXTENDLOWI16X8S,
                  simdv(e, IR_I16X8EXTENDLOWI8X16S, a))));
    }
    expect(simdeq(simdv(e, IR_I32X4EXTENDLOWI8X16S,
                        simd32(0x7f80ff01, 0x11111111, 0, 0)),
                  simd32(1, 0xffffffff, 0xffffff80, 0x7f)));

    // V128LOAD8X4S and U: v128.load32_zero, then the pair
    for (i32 t = 0; t < 64; t++) {
        mrreset(e);
        for (i32 i = 0; i < 16; i++) {
            mrmembuf[100+i] = (u8)simdrng(&rng);
        }
        e->stack[0] = 100 + (u64)(t % 12);
        simdmemop(e, IR_V128LOAD32ZERO, 2, 0, 0, 0, 0);
        simdmemop(e, IR_V128LOAD8X4S, 4, 0, 0, 0, 0);
        simdmemop(e, IR_V128LOAD8X4U, 6, 0, 0, 0, 0);
        expect(mrgo(e) == SWASHM_OK);
        SimdV z = {{e->stack[2], e->stack[3]}};
        SimdV s = {{e->stack[4], e->stack[5]}};
        SimdV u = {{e->stack[6], e->stack[7]}};
        expect(simdeq(s, simdv(e, IR_I32X4EXTENDLOWI8X16S, z)));
        expect(simdeq(u, simdv(e, IR_I32X4EXTENDLOWI8X16U, z)));
    }

    u8 *m = mrmembuf;
    i32 size = 1<<16;
    struct { i32 plain, fused, n; } loads[] = {
        {IR_V128LOAD,        IR_V128LOADA,        16},
        {IR_V128LOAD8X8S,    IR_V128LOAD8X8SA,    8},
        {IR_V128LOAD8X8U,    IR_V128LOAD8X8UA,    8},
        {IR_V128LOAD16X4S,   IR_V128LOAD16X4SA,   8},
        {IR_V128LOAD16X4U,   IR_V128LOAD16X4UA,   8},
        {IR_V128LOAD32X2S,   IR_V128LOAD32X2SA,   8},
        {IR_V128LOAD32X2U,   IR_V128LOAD32X2UA,   8},
        {IR_V128LOAD8SPLAT,  IR_V128LOAD8SPLATA,  1},
        {IR_V128LOAD16SPLAT, IR_V128LOAD16SPLATA, 2},
        {IR_V128LOAD32SPLAT, IR_V128LOAD32SPLATA, 4},
        {IR_V128LOAD64SPLAT, IR_V128LOAD64SPLATA, 8},
        {IR_V128LOAD32ZERO,  IR_V128LOAD32ZEROA,  4},
        {IR_V128LOAD64ZERO,  IR_V128LOAD64ZEROA,  8},
        {IR_V128LOAD8X4S,    IR_V128LOAD8X4SA,    4},
        {IR_V128LOAD8X4U,    IR_V128LOAD8X4UA,    4},
    };
    for (i32 k = 0; k < countof(loads); k++) {
        i32 n = loads[k].n;
        expect(irinfo[loads[k].fused].format == FMT_DAI);
        expect(irinfo[loads[k].fused].flags == irinfo[loads[k].plain].flags);
        // the address and k in 32 bits: a dirty upper half, a negative k,
        // and a sum that wraps past 2^32 into bounds
        struct { u64 a; u32 k, ea; } cases[] = {
            {0xabcdef0000000100, 45,         301},
            {0x0000000000000400, 0xffffff01, 769},
            {0x00000000fffffff0, 0x110,      256},
            {0, (u32)(size - n), (u32)(size - n)},
        };
        for (i32 c = 0; c < countof(cases); c++) {
            mrreset(e);
            for (i32 i = 0; i < size; i++) {
                m[i] = (u8)(i*13 + 5);
            }
            e->stack[0] = cases[c].ea;
            simdmemop(e, loads[k].plain, 2, 0, 0, 0, 0);
            expect(mrgo(e) == SWASHM_OK);
            SimdV want = {{e->stack[2], e->stack[3]}};

            mrreset(e);
            for (i32 i = 0; i < size; i++) {
                m[i] = (u8)(i*13 + 5);
            }
            e->stack[0] = cases[c].a;
            simdmemop(e, loads[k].fused, 2, 0, 0, 0, cases[c].k);
            expect(mrgo(e) == SWASHM_OK);
            SimdV got = {{e->stack[2], e->stack[3]}};
            expect(simdeq(want, got));
            expect(e->stack[4] == 0xdeadbeef);
        }

        // one past the end traps with nothing written, wrapped or not
        u64 past[][2] = {
            {(u64)(size - n), 1},
            {0xffffffff, (u32)(size - n + 2)},
            {0, 0xffffffff},
        };
        for (i32 c = 0; c < countof(past); c++) {
            mrreset(e);
            e->stack[0] = past[c][0];
            simdmemop(e, loads[k].fused, 2, 0, 0, 0, (u32)past[c][1]);
            expect(mrgo(e) == SWASHM_TRAP);
            expect(e->x.trap == SWASHM_TRAP_MEMORY);
            expect(e->x.r.ip == e->ir);
            expect(e->stack[2] == 0xdeadbeef);
        }
    }
}


// Relaxed SIMD (3.0, M8, §11.5)

// round(round(x*y) + z), negating x first for nmadd: the product goes
// through a volatile, so even this file, compiled after end.inc has
// popped the contraction guards, rounds it before the add
static u32 refmadd32(u32 a, u32 b, u32 c, b32 neg)
{
    f32 x = bitsf(a);
    volatile f32 p = (neg ? -x : x) * bitsf(b);
    return fbits(p + bitsf(c));
}

static u64 refmadd64(u64 a, u64 b, u64 c, b32 neg)
{
    f64 x = bitsd(a);
    volatile f64 p = (neg ? -x : x) * bitsd(b);
    return dbits(p + bitsd(c));
}

// The i16x8 dot product's lane i before wrapping: a and b signed, the
// pair's exact sum (the reference interpreter's; simdput wraps it to
// the lane, and the add form sums two of them exactly)
static i64 refdot(SimdV a, SimdV b, i32 i)
{
    return simdlanes(a, 1, 2*i)  *simdlanes(b, 1, 2*i) +
           simdlanes(a, 1, 2*i+1)*simdlanes(b, 1, 2*i+1);
}

// The relaxed ops, each (param v128 v128 v128) (result v128) from its
// parameters in order: "a" f32x4.relaxed_madd, "b" nmadd, "c" and "d"
// f64x2's, "e" i16x8.relaxed_dot_i8x16_i7x16_s (of a and b), "f" the
// i32x4 add form; then results set into an operand's local, which the
// sequence reads after its first step: "g" f32x4 nmadd into c's, "h"
// f64x2 madd into a's, "i" the add form into c's, "j" the dot product
// into b's, "k" the dot product of a and a into a's; "l" the dot
// product of the dot product of a and b, and c.
static u8 unit_simdrelaxedwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x08, 0x01, 0x60,
    0x03, 0x7b, 0x7b, 0x7b, 0x01, 0x7b, 0x03, 0x0d, 0x0c, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x07, 0x31, 0x0c,
    0x01, 0x61, 0x00, 0x00, 0x01, 0x62, 0x00, 0x01, 0x01, 0x63, 0x00, 0x02,
    0x01, 0x64, 0x00, 0x03, 0x01, 0x65, 0x00, 0x04, 0x01, 0x66, 0x00, 0x05,
    0x01, 0x67, 0x00, 0x06, 0x01, 0x68, 0x00, 0x07, 0x01, 0x69, 0x00, 0x08,
    0x01, 0x6a, 0x00, 0x09, 0x01, 0x6b, 0x00, 0x0a, 0x01, 0x6c, 0x00, 0x0b,
    0x0a, 0xa2, 0x01, 0x0c, 0x0b, 0x00, 0x20, 0x00, 0x20, 0x01, 0x20, 0x02,
    0xfd, 0x85, 0x02, 0x0b, 0x0b, 0x00, 0x20, 0x00, 0x20, 0x01, 0x20, 0x02,
    0xfd, 0x86, 0x02, 0x0b, 0x0b, 0x00, 0x20, 0x00, 0x20, 0x01, 0x20, 0x02,
    0xfd, 0x87, 0x02, 0x0b, 0x0b, 0x00, 0x20, 0x00, 0x20, 0x01, 0x20, 0x02,
    0xfd, 0x88, 0x02, 0x0b, 0x09, 0x00, 0x20, 0x00, 0x20, 0x01, 0xfd, 0x92,
    0x02, 0x0b, 0x0b, 0x00, 0x20, 0x00, 0x20, 0x01, 0x20, 0x02, 0xfd, 0x93,
    0x02, 0x0b, 0x0f, 0x00, 0x20, 0x00, 0x20, 0x01, 0x20, 0x02, 0xfd, 0x86,
    0x02, 0x21, 0x02, 0x20, 0x02, 0x0b, 0x0f, 0x00, 0x20, 0x00, 0x20, 0x01,
    0x20, 0x02, 0xfd, 0x87, 0x02, 0x21, 0x00, 0x20, 0x00, 0x0b, 0x0f, 0x00,
    0x20, 0x00, 0x20, 0x01, 0x20, 0x02, 0xfd, 0x93, 0x02, 0x21, 0x02, 0x20,
    0x02, 0x0b, 0x0d, 0x00, 0x20, 0x00, 0x20, 0x01, 0xfd, 0x92, 0x02, 0x21,
    0x01, 0x20, 0x01, 0x0b, 0x0d, 0x00, 0x20, 0x00, 0x20, 0x00, 0xfd, 0x92,
    0x02, 0x21, 0x00, 0x20, 0x00, 0x0b, 0x0e, 0x00, 0x20, 0x00, 0x20, 0x01,
    0xfd, 0x92, 0x02, 0x20, 0x02, 0xfd, 0x92, 0x02, 0x0b,
};

struct SimdRelaxed {
    swashm_Exec     *x[2];
    swashm_Instance *inst[2];               // optimized, plain
};

// Load and instantiate the module in both translations.
static b32 simdrelaxedinit(SimdRelaxed *r)
{
    for (i32 p = 0; p < 2; p++) {
        swashm_Test t = {};
        t.plain = p;
        swashm_testset(&t);
        swashm_Module *m = storeload(unit_simdrelaxedwasm,
                                     countof(unit_simdrelaxedwasm));
        swashm_testset(0);
        swashm_ExecConfig cfg = {};
        cfg.stack  = 64<<10;
        cfg.frames = 64;
        swashm_Arena  region = storeregion(1<<20);
        swashm_Store *s      = swashm_newstore(&region, 0);
        r->x[p] = s ? swashm_newexec(s, &cfg) : 0;
        if (!m || !r->x[p]) {
            expect(0);
            return 0;
        }
        swashm_Result res = swashm_instantiate(r->x[p], m, 0, 0);
        expect(res.status == SWASHM_OK);
        if (res.status != SWASHM_OK) {
            return 0;
        }
        r->inst[p] = res.instance;
    }
    return 1;
}

// Call export name on a, b, c in both translations, which must agree to
// the bit (NaN payloads included, §6.12), and return the result.
static SimdV simdrelaxed(SimdRelaxed *r, char const *name, SimdV a, SimdV b,
                         SimdV c = {})
{
    SimdV v[2] = {};
    for (i32 p = 0; p < 2; p++) {
        u64 slots[6] = {a.s[0], a.s[1], b.s[0], b.s[1], c.s[0], c.s[1]};
        swashm_Func  *f   = swashm_export(r->inst[p], cstr(name)).as.func;
        swashm_Result res = swashm_callraw(r->x[p], f, slots, 6);
        expect(res.status == SWASHM_OK);
        v[p].s[0] = slots[0];
        v[p].s[1] = slots[1];
    }
    expect(simdeq(v[0], v[1]));
    return v[0];
}

// madd and nmadd unfused, on inputs whose fused result differs; the
// dot products with a and b signed, wrapping, against the definitions
// on random lanes and edges; NaNs through madd by the mul and add rules
// (§7.8); the sequences also with their result set into an operand's
// local.
static void unit_simd_relaxed()
{
    static SimdRelaxed relax;
    SimdRelaxed       *rx = &relax;
    if (!simdrelaxedinit(rx)) {
        return;
    }

    // x*y rounds to 1 (1 - 2^-26 in f32, 1 - 2^-60 in f64), so x*y - 1
    // is 0 unfused and -2^-26 fused; max*2 overflows to inf unfused,
    // where fused max*2 - max is max; and the newer testsuite's case
    // that rounding the exact f64 sum to f32 gets wrong.
    SimdV x32 = simd32(0x3f800400, 0x7f7fffff, 0x3ff40a3e, 0x40000000);
    SimdV y32 = simd32(0x3f7ff800, 0x40000000, 0x3fe158e1, 0x40400000);
    SimdV z32 = simd32(0xbf800000, 0xff7fffff, 0xafa0fbff, 0x40800000);
    SimdV m32 = simd32(0x00000000, 0x7f800000, 0x4056d1bb, 0x41200000);
    expect(simdeq(simdrelaxed(rx, "a", x32, y32, z32), m32));
    SimdV w32 = simd32(0x3f800000, 0x7f7fffff, 0x2fa0fbff, 0x40800000);
    w32 = simdrelaxed(rx, "b", x32, y32, w32);
    expect(simdlane(w32, 4, 0)==0 && simdlane(w32, 4, 1)==0xff800000);
    expect(simdlane(w32, 4, 3) == 0xc0000000);
    SimdV x64 = simd64(0x3ff0000000400000, 0x7fefffffffffffff);
    SimdV y64 = simd64(0x3fefffffff800000, 0x4000000000000000);
    SimdV z64 = simd64(0xbff0000000000000, 0xffefffffffffffff);
    SimdV m64 = simd64(0, 0x7ff0000000000000);
    expect(simdeq(simdrelaxed(rx, "c", x64, y64, z64), m64));
    SimdV o64 = simd64(0x3ff0000000000000, 0x7fefffffffffffff);
    SimdV p64 = simd64(0, 0xfff0000000000000);
    expect(simdeq(simdrelaxed(rx, "d", x64, y64, o64), p64));

    // NaNs: a's over b's in the product, the product's over c's, and
    // nmadd's negation flips a's sign; the f64 lanes likewise
    SimdV na = simd32(0x7fe00001, 0x3f800000, 0x7fe00001, 0x3f800000);
    SimdV nb = simd32(0x7fd00002, 0x3f800000, 0x3f800000, 0x7fd00002);
    SimdV nc = simd32(0x7fc00003, 0x7fc00003, 0x7fc00003, 0x3f800000);
    expect(simdeq(simdrelaxed(rx, "a", na, nb, nc),
                  simd32(0x7fe00001, 0x7fc00003, 0x7fe00001, 0x7fd00002)));
    expect(simdeq(simdrelaxed(rx, "b", na, nb, nc),
                  simd32(0xffe00001, 0x7fc00003, 0xffe00001, 0x7fd00002)));
    SimdV da = simd64(0x7ff8000000000011, 0x3ff0000000000000);
    SimdV db = simd64(0x7ffc000000000001, 0x3ff0000000000000);
    SimdV dc = simd64(0x7ff8000000000003, 0x7ff8000000000003);
    expect(simdeq(simdrelaxed(rx, "c", da, db, dc),
                  simd64(0x7ff8000000000011, 0x7ff8000000000003)));
    expect(simdeq(simdrelaxed(rx, "d", da, db, dc),
                  simd64(0xfff8000000000011, 0x7ff8000000000003)));

    // A quiet NaN then a signaling one, b after a and c after the
    // product: the earlier NaN, but AArch64 returns the later signaling
    // one quieted (§7.8, unit_numeric's sfirst). Pinned on AArch64 and
    // x86-64 SSE; other hosts may return either.
#if defined(__aarch64__)
    i32 sfirst = 0;
#elif defined(__SSE2_MATH__) && !defined(__i386__)
    i32 sfirst = 1;
#else
    i32 sfirst = -1;
#endif
    {
        SimdV sa = simd32(0x7fc00001, 0x3f800000, 0x7fc00001, 0x3f800000);
        SimdV sb = simd32(0x7fa00000, 0x7fc00001, 0x7fa00000, 0x7fc00001);
        SimdV sc = simd32(0, 0x7fa00000, 0, 0x7fa00000);
        u64   later = 0x7fe00000;
        SimdV m = simdrelaxed(rx, "a", sa, sb, sc);
        SimdV n = simdrelaxed(rx, "b", sa, sb, sc);
        u32   first[2][4] = {
            {0x7fc00001, 0x7fc00001, 0x7fc00001, 0x7fc00001},
            {0xffc00001, 0x7fc00001, 0xffc00001, 0x7fc00001},
        };
        for (i32 i = 0; i < 4; i++) {
            u64 rm = simdlane(m, 4, i), rn = simdlane(n, 4, i);
            expect(sfirst!=0  || (rm==later && rn==later));
            expect(sfirst!=1  || (rm==first[0][i] && rn==first[1][i]));
            expect(rm==later || rm==first[0][i]);
            expect(rn==later || rn==first[1][i]);
        }
        SimdV ta = simd64(0x7ff8000000000001, 0x3ff0000000000000);
        SimdV tb = simd64(0x7ff4000000000000, 0x7ff8000000000001);
        SimdV tc = simd64(0, 0x7ff4000000000000);
        u64   tlater = 0x7ffc000000000000;
        SimdV p = simdrelaxed(rx, "c", ta, tb, tc);
        SimdV q = simdrelaxed(rx, "d", ta, tb, tc);
        u64   tfirst[2][2] = {
            {0x7ff8000000000001, 0x7ff8000000000001},
            {0xfff8000000000001, 0x7ff8000000000001},
        };
        for (i32 i = 0; i < 2; i++) {
            u64 rp = simdlane(p, 8, i), rq = simdlane(q, 8, i);
            expect(sfirst!=0  || (rp==tlater && rq==tlater));
            expect(sfirst!=1  || (rp==tfirst[0][i] && rq==tfirst[1][i]));
            expect(rp==tlater || rp==tfirst[0][i]);
            expect(rq==tlater || rq==tfirst[1][i]);
        }
    }

    // The dot product's corners: -128 * -128 twice, 32768, the one pair
    // sum past i16, wraps to -32768; 127 * -128 and -128 * 127 twice are
    // -32512; b = 0x81 is -127, not 129; then mixed signs and both
    // extremes. The add form sums the pairs exactly (lane 0 is 32768 -
    // 32512 + 1, not -32768 - 32512 + 1), and c's lanes wrap both ways
    SimdV da8 = simd8({0x80,0x80, 0x7f,0x7f, 0x80,0x80, 0x80,0x7f,
                       0x01,0xff, 0x80,0x80, 0x7f,0x7f, 0x80,0x80});
    SimdV db8 = simd8({0x80,0x80, 0x80,0x80, 0x7f,0x7f, 0x81,0x81,
                       0xff,0x01, 0x81,0x81, 0x7f,0x7f, 0xff,0x80});
    SimdV dot = simd16(0x8000, 0x8100, 0x8100, 0x007f,
                       0xfffe, 0x7f00, 0x7e02, 0x4080);
    expect(simdeq(simdrelaxed(rx, "e", da8, db8), dot));
    expect(simdeq(simdrelaxed(rx, "j", da8, db8), dot));
    SimdV c4 = simd32(1, 0x80000000, 0x7fffffff, 0xffffffff);
    expect(simdeq(simdrelaxed(rx, "f", da8, db8, c4),
                  simd32(0x101, 0x7fff817f, 0x80007efd, 0x0000be81)));
    // All -128: each i16 lane wraps to -32768, and each add form lane is
    // 65536 + c, past INT32_MAX and from INT32_MIN
    SimdV m8 = simd8({0x80,0x80, 0x80,0x80, 0x80,0x80, 0x80,0x80,
                      0x80,0x80, 0x80,0x80, 0x80,0x80, 0x80,0x80});
    SimdV m16 = simd16(0x8000, 0x8000, 0x8000, 0x8000,
                       0x8000, 0x8000, 0x8000, 0x8000);
    expect(simdeq(simdrelaxed(rx, "e", m8, m8), m16));
    expect(simdeq(simdrelaxed(rx, "k", m8, m8), m16));
    SimdV mc = simd32(0, 0x7fffffff, 0x80000000, 0xffff0000);
    expect(simdeq(simdrelaxed(rx, "f", m8, m8, mc),
                  simd32(0x10000, 0x8000ffff, 0x80010000, 0)));
    expect(simdeq(simdrelaxed(rx, "i", m8, m8, mc),
                  simd32(0x10000, 0x8000ffff, 0x80010000, 0)));

    u64 rng = 0xd1342543de82ef95;
    for (i32 t = 0; t < 2000; t++) {
        SimdV a = simdrand(&rng, t%2 ? 4 : 1);
        SimdV b = simdrand(&rng, t%2 ? 4 : 1);
        SimdV c = simdrand(&rng, t%2 ? 4 : 2);
        for (i32 neg = 0; neg < 2; neg++) {
            SimdRef want = {};
            want.anynan  = 1;
            want.rn      = 4;
            for (i32 i = 0; i < 4; i++) {
                u32 r = refmadd32((u32)simdlane(a, 4, i),
                                  (u32)simdlane(b, 4, i),
                                  (u32)simdlane(c, 4, i), neg);
                simdput(&want.v, 4, i, r);
            }
            SimdV v = simdrelaxed(rx, neg ? "b" : "a", a, b, c);
            expect(simdmatch(want, v));
            if (neg) {
                expect(simdeq(simdrelaxed(rx, "g", a, b, c), v));
            }

            want.rn = 8;
            for (i32 i = 0; i < 2; i++) {
                u64 r = refmadd64(simdlane(a, 8, i), simdlane(b, 8, i),
                                  simdlane(c, 8, i), neg);
                simdput(&want.v, 8, i, r);
            }
            v = simdrelaxed(rx, neg ? "d" : "c", a, b, c);
            expect(simdmatch(want, v));
            if (!neg) {
                expect(simdeq(simdrelaxed(rx, "h", a, b, c), v));
            }
        }

        SimdV d = {};
        SimdV s = {};
        for (i32 i = 0; i < 8; i++) {
            simdput(&d, 2, i, (u64)refdot(a, b, i));
        }
        for (i32 i = 0; i < 4; i++) {
            u64 r = (u64)(refdot(a, b, 2*i) + refdot(a, b, 2*i+1)) +
                    simdlane(c, 4, i);
            simdput(&s, 4, i, r);
        }
        expect(simdeq(simdrelaxed(rx, "e", a, b), d));
        expect(simdeq(simdrelaxed(rx, "j", a, b), d));
        expect(simdeq(simdrelaxed(rx, "f", a, b, c), s));
        expect(simdeq(simdrelaxed(rx, "i", a, b, c), s));
        SimdV aa = {};
        SimdV dd = {};
        for (i32 i = 0; i < 8; i++) {
            simdput(&aa, 2, i, (u64)refdot(a, a, i));
            simdput(&dd, 2, i, (u64)refdot(d, c, i));
        }
        expect(simdeq(simdrelaxed(rx, "k", a, a), aa));
        expect(simdeq(simdrelaxed(rx, "l", a, b, c), dd));
    }
}

static void unit_simd()
{
    static MrEnv env;
    expect(run(0, &env.labels) == 0);
    unit_simd_swap();
    unit_simd_vectors(&env);
    unit_simd_ref(&env);
    unit_simd_mem(&env);
    unit_simd_subnormal(&env);
    unit_simd_nanorder(&env);
    unit_simd_exact(&env);
    unit_simd_fused(&env);
    unit_simd_relaxed();
}
