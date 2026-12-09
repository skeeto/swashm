// numeric.cpp: scalar numerics on bits: rounding, conversions, min/max,
// software sqrt (§7.8)
//
// Helpers for the integer and float handlers, which call them by value
// as u32/u64 bits, never as float or double (§7.7 rule 4): a non-inlined
// function returning a float on i686 returns through x87, which quiets
// signaling NaNs. Floats exist only inside a helper, through
// __builtin_bit_cast, for one IEEE operation at a time.
//
// Nothing here reads or changes the FP environment, which belongs to the
// host (§7.8): the rounding operators are integer code on the bits, and
// the only float operations are the IEEE basic ones, sqrt and the
// conversions, under round-to-nearest. No helper calls libm or any other
// libc function, and none has undefined behavior on any input: every
// float-to-int cast is range checked first, and every shift count is
// below its width. The recipes and their verification are EX §1.
//
// This is free and unencumbered software released into the public domain.

enum : u32 {
    F32SIGN  = 0x80000000u,
    F32ABS   = 0x7fffffffu,
    F32INF   = 0x7f800000u,
    F32QUIET = 0x00400000u,
    F32CANON = 0x7fc00000u,
    F32FRAC  = 0x007fffffu,
    F32ONE   = 0x3f800000u,
    F32HALF  = 0x3f000000u,
};

enum : u64 {
    F64SIGN  = 0x8000000000000000u,
    F64ABS   = 0x7fffffffffffffffu,
    F64INF   = 0x7ff0000000000000u,
    F64QUIET = 0x0008000000000000u,
    F64CANON = 0x7ff8000000000000u,
    F64FRAC  = 0x000fffffffffffffu,
    F64ONE   = 0x3ff0000000000000u,
    F64HALF  = 0x3fe0000000000000u,
};

// Integer targets of float-to-int truncation.
enum : i32 { CV_S32, CV_U32, CV_S64, CV_U64 };

// Rounding modes of the integral rounding operators.
enum : i32 { RD_TRUNC, RD_FLOOR, RD_CEIL, RD_NEAREST };

static b32 f32isnan(u32 x)
{
    return (x & F32ABS) > F32INF;
}

static b32 f64isnan(u64 x)
{
    return (x & F64ABS) > F64INF;
}


// Arithmetic: one IEEE operation each. NaN results follow the hardware,
// which quiets an input NaN or makes a canonical one, as the spec's NaN
// propagation rule allows (EX §1.2). Given two NaNs it returns the first
// (x86 SSE, ppc; aarch64 too unless only the second is signaling), so
// operand order decides the payload, and plain and optimized
// translations must agree on it (§6.4 rule 1). But C compilers treat a
// float add or multiply as commutative, and do swap operands: clang put
// the temp first in F64MULADDR, GCC -O2 swaps even F64ADD. On AArch64,
// x86 SSE and 32-bit ARM VFP, add and mul are therefore one asm
// instruction, whose operands the compiler cannot reorder, with a
// first. On VFP the asm also keeps a product apart from the sub after
// it: GCC -O2 merged F64MULSUB and F64MULSUBR into VNMLS and VMLS, which
// round twice, so -ffp-contract=off allows them, but pick another NaN
// payload and sign than mul then sub in plain mode. Elsewhere they
// replace b with a when a is a NaN: a NaN first operand then meets
// itself, and either order gives the same bits. That select costs a
// compare on the critical path of every add and mul (mandel 17%, §10.2),
// which is why the main targets pin the order instead.
//
// FOP(r, op, x, y) sets r = x op y, x first, for op add or mul and
// f32 or f64 operands. FOPASM says which way it went.
#if defined(__aarch64__)
enum : b32 { FOPASM = 1 };
#  define FOP(r, op, x, y)                                              \
    do {                                                                \
        if constexpr (sizeof(r) == 4) {                                 \
            asm("f" #op " %s0, %s1, %s2" : "=w"(r) : "w"(x), "w"(y));   \
        } else {                                                        \
            asm("f" #op " %d0, %d1, %d2" : "=w"(r) : "w"(x), "w"(y));   \
        }                                                               \
    } while (0)
#elif defined(__arm__) && defined(__ARM_FP) && (__ARM_FP & 8)
enum : b32 { FOPASM = 1 };
#  define FOP(r, op, x, y)                                              \
    do {                                                                \
        if constexpr (sizeof(r) == 4) {                                 \
            asm("v" #op ".f32 %0, %1, %2"                               \
                : "=t"(r) : "t"(x), "t"(y));                            \
        } else {                                                        \
            asm("v" #op ".f64 %P0, %P1, %P2"                            \
                : "=w"(r) : "w"(x), "w"(y));                            \
        }                                                               \
    } while (0)
#elif defined(__SSE2_MATH__) && defined(__AVX__)
enum : b32 { FOPASM = 1 };
#  define FOP(r, op, x, y)                                              \
    do {                                                                \
        if constexpr (sizeof(r) == 4) {                                 \
            asm("v" #op "ss {%2, %1, %0|%0, %1, %2}"                    \
                : "=x"(r) : "x"(x), "x"(y));                            \
        } else {                                                        \
            asm("v" #op "sd {%2, %1, %0|%0, %1, %2}"                    \
                : "=x"(r) : "x"(x), "x"(y));                            \
        }                                                               \
    } while (0)
#elif defined(__SSE2_MATH__)
enum : b32 { FOPASM = 1 };
#  define FOP(r, op, x, y)                                              \
    do {                                                                \
        if constexpr (sizeof(r) == 4) {                                 \
            asm(#op "ss {%2, %0|%0, %2}" : "=x"(r) : "0"(x), "x"(y));   \
        } else {                                                        \
            asm(#op "sd {%2, %0|%0, %2}" : "=x"(r) : "0"(x), "x"(y));   \
        }                                                               \
    } while (0)
#else
enum : b32 { FOPASM = 0 };
#  define FOP(r, op, x, y)                                              \
    do {                                                                \
        __typeof__(y) fop_y = x!=x ? x : y;                             \
        r = FOP_##op(x, fop_y);                                         \
    } while (0)
#  define FOP_add(x, y) ((x) + (y))
#  define FOP_mul(x, y) ((x) * (y))
#endif

static u32 f32add(u32 a, u32 b)
{
    f32 x = __builtin_bit_cast(f32, a);
    f32 y = __builtin_bit_cast(f32, b);
    f32 r;
    FOP(r, add, x, y);
    return __builtin_bit_cast(u32, r);
}

static u32 f32sub(u32 a, u32 b)
{
    f32 x = __builtin_bit_cast(f32, a);
    f32 y = __builtin_bit_cast(f32, b);
    return __builtin_bit_cast(u32, x - y);
}

static u32 f32mul(u32 a, u32 b)
{
    f32 x = __builtin_bit_cast(f32, a);
    f32 y = __builtin_bit_cast(f32, b);
    f32 r;
    FOP(r, mul, x, y);
    return __builtin_bit_cast(u32, r);
}

static u32 f32div(u32 a, u32 b)
{
    f32 x = __builtin_bit_cast(f32, a);
    f32 y = __builtin_bit_cast(f32, b);
    return __builtin_bit_cast(u32, x / y);
}

static u64 f64add(u64 a, u64 b)
{
    f64 x = __builtin_bit_cast(f64, a);
    f64 y = __builtin_bit_cast(f64, b);
    f64 r;
    FOP(r, add, x, y);
    return __builtin_bit_cast(u64, r);
}

static u64 f64sub(u64 a, u64 b)
{
    f64 x = __builtin_bit_cast(f64, a);
    f64 y = __builtin_bit_cast(f64, b);
    return __builtin_bit_cast(u64, x - y);
}

static u64 f64mul(u64 a, u64 b)
{
    f64 x = __builtin_bit_cast(f64, a);
    f64 y = __builtin_bit_cast(f64, b);
    f64 r;
    FOP(r, mul, x, y);
    return __builtin_bit_cast(u64, r);
}

static u64 f64div(u64 a, u64 b)
{
    f64 x = __builtin_bit_cast(f64, a);
    f64 y = __builtin_bit_cast(f64, b);
    return __builtin_bit_cast(u64, x / y);
}

// min and max (EX §1.2.2): a NaN operand gives the sum, a NaN by the
// propagation rule (the first of two NaNs, as above); equal operands
// differ at most as ±0, where OR picks -0 for min and AND picks +0 for
// max.
static u32 f32min(u32 a, u32 b)
{
    f32 x = __builtin_bit_cast(f32, a);
    f32 y = __builtin_bit_cast(f32, b);
    if (x!=x || y!=y) {
        return f32add(a, b);
    }
    if (x == y) {
        return a | b;
    }
    return x<y ? a : b;
}

static u32 f32max(u32 a, u32 b)
{
    f32 x = __builtin_bit_cast(f32, a);
    f32 y = __builtin_bit_cast(f32, b);
    if (x!=x || y!=y) {
        return f32add(a, b);
    }
    if (x == y) {
        return a & b;
    }
    return x>y ? a : b;
}

static u64 f64min(u64 a, u64 b)
{
    f64 x = __builtin_bit_cast(f64, a);
    f64 y = __builtin_bit_cast(f64, b);
    if (x!=x || y!=y) {
        return f64add(a, b);
    }
    if (x == y) {
        return a | b;
    }
    return x<y ? a : b;
}

static u64 f64max(u64 a, u64 b)
{
    f64 x = __builtin_bit_cast(f64, a);
    f64 y = __builtin_bit_cast(f64, b);
    if (x!=x || y!=y) {
        return f64add(a, b);
    }
    if (x == y) {
        return a & b;
    }
    return x>y ? a : b;
}

// Comparisons: C's operators on floats are exactly Wasm's (EX §1.2.5).
static b32 f32eq(u32 a, u32 b)
{
    return __builtin_bit_cast(f32, a) == __builtin_bit_cast(f32, b);
}

static b32 f32ne(u32 a, u32 b)
{
    return __builtin_bit_cast(f32, a) != __builtin_bit_cast(f32, b);
}

static b32 f32lt(u32 a, u32 b)
{
    return __builtin_bit_cast(f32, a) < __builtin_bit_cast(f32, b);
}

static b32 f32gt(u32 a, u32 b)
{
    return __builtin_bit_cast(f32, a) > __builtin_bit_cast(f32, b);
}

static b32 f32le(u32 a, u32 b)
{
    return __builtin_bit_cast(f32, a) <= __builtin_bit_cast(f32, b);
}

static b32 f32ge(u32 a, u32 b)
{
    return __builtin_bit_cast(f32, a) >= __builtin_bit_cast(f32, b);
}

static b32 f64eq(u64 a, u64 b)
{
    return __builtin_bit_cast(f64, a) == __builtin_bit_cast(f64, b);
}

static b32 f64ne(u64 a, u64 b)
{
    return __builtin_bit_cast(f64, a) != __builtin_bit_cast(f64, b);
}

static b32 f64lt(u64 a, u64 b)
{
    return __builtin_bit_cast(f64, a) < __builtin_bit_cast(f64, b);
}

static b32 f64gt(u64 a, u64 b)
{
    return __builtin_bit_cast(f64, a) > __builtin_bit_cast(f64, b);
}

static b32 f64le(u64 a, u64 b)
{
    return __builtin_bit_cast(f64, a) <= __builtin_bit_cast(f64, b);
}

static b32 f64ge(u64 a, u64 b)
{
    return __builtin_bit_cast(f64, a) >= __builtin_bit_cast(f64, b);
}

// Canonicalization for SWASHM_LOAD_CANONNAN (EX §7.7): any NaN becomes
// the positive canonical NaN, anything else passes unchanged.
static u32 f32canon(u32 x)
{
    return f32isnan(x) ? F32CANON : x;
}

static u64 f64canon(u64 x)
{
    return f64isnan(x) ? F64CANON : x;
}


// Integral rounding (EX §1.2.4), as integer code on the bits, so neither
// libm nor the dynamic rounding mode is involved. A NaN comes back
// quieted, with its payload; infinities, zeros and values already
// integral come back unchanged. Otherwise the fraction bits below the
// integer's lowest bit are cleared, and when the mode rounds the
// magnitude up, one unit of that lowest bit is added, which carries into
// the exponent exactly as the value requires (1.5 -> 2.0).
static u32 f32round(u32 x, i32 mode)
{
    u32 a = x & F32ABS;
    if (a > F32INF) {
        return x | F32QUIET;
    }
    i32 e    = (i32)(a >> 23) - 127;
    u32 sign = x & F32SIGN;
    if (e >= 23) {
        return x;                   // integral, or inf
    } else if (!a) {
        return x;                   // ±0
    } else if (e < 0) {             // 0 < |x| < 1
        switch (mode) {
        case RD_FLOOR:   return sign ? F32SIGN|F32ONE : 0;
        case RD_CEIL:    return sign ? F32SIGN : F32ONE;
        case RD_NEAREST: return a>F32HALF ? sign|F32ONE : sign;
        }
        return sign;
    }

    u32 mask = F32FRAC >> e;        // the fraction bits
    u32 frac = x & mask;
    u32 unit = mask + 1;            // the integer's lowest bit
    u32 half = unit >> 1;
    u32 r    = x & ~mask;
    b32 up   = 0;
    switch (mode) {
    case RD_FLOOR:   up = frac && sign;  break;
    case RD_CEIL:    up = frac && !sign; break;
    case RD_NEAREST: up = frac>half || (frac==half && (r & unit)); break;
    }
    return up ? r+unit : r;
}

static u64 f64round(u64 x, i32 mode)
{
    u64 a = x & F64ABS;
    if (a > F64INF) {
        return x | F64QUIET;
    }
    i32 e    = (i32)(a >> 52) - 1023;
    u64 sign = x & F64SIGN;
    if (e >= 52) {
        return x;
    } else if (!a) {
        return x;
    } else if (e < 0) {
        switch (mode) {
        case RD_FLOOR:   return sign ? F64SIGN|F64ONE : 0;
        case RD_CEIL:    return sign ? F64SIGN : F64ONE;
        case RD_NEAREST: return a>F64HALF ? sign|F64ONE : sign;
        }
        return sign;
    }

    u64 mask = F64FRAC >> e;
    u64 frac = x & mask;
    u64 unit = mask + 1;
    u64 half = unit >> 1;
    u64 r    = x & ~mask;
    b32 up   = 0;
    switch (mode) {
    case RD_FLOOR:   up = frac && sign;  break;
    case RD_CEIL:    up = frac && !sign; break;
    case RD_NEAREST: up = frac>half || (frac==half && (r & unit)); break;
    }
    return up ? r+unit : r;
}

static u32 f32ceil(u32 x)    { return f32round(x, RD_CEIL);    }
static u32 f32floor(u32 x)   { return f32round(x, RD_FLOOR);   }
static u32 f32trunc(u32 x)   { return f32round(x, RD_TRUNC);   }
static u32 f32nearest(u32 x) { return f32round(x, RD_NEAREST); }
static u64 f64ceil(u64 x)    { return f64round(x, RD_CEIL);    }
static u64 f64floor(u64 x)   { return f64round(x, RD_FLOOR);   }
static u64 f64trunc(u64 x)   { return f64round(x, RD_TRUNC);   }
static u64 f64nearest(u64 x) { return f64round(x, RD_NEAREST); }


// Square root

// The integer square root by the digit-by-digit method, consuming the
// radicand m << shift two bits at a time from bit 2*n-1 down, for n
// result bits: returns floor(sqrt(m << shift)), with the remainder in
// *rem. Requires 2*n > the radicand's top bit and n <= 62, so the
// remainder (at most 2q) and the trial value (4q + 1) fit in a u64.
static u64 isqrt(u64 m, i32 shift, i32 n, u64 *rem)
{
    u64 q = 0;
    u64 r = 0;
    for (i32 i = 2*n - 2; i >= 0; i -= 2) {
        i32 b = i - shift;          // the pair's position in m
        u64 pair = b>=0 ? m>>b & 3 : b==-1 ? (m & 1)<<1 : 0;
        r = r<<2 | pair;
        u64 t = q<<2 | 1;
        q <<= 1;
        if (r >= t) {
            r -= t;
            q |= 1;
        }
    }
    *rem = r;
    return q;
}

// Correctly rounded square roots in integer arithmetic, for targets
// without a sqrt instruction (§7.8). With x = m * 2^e, m the significand
// as an integer of 24 or 25 bits and e - 23 even,
//   sqrt(x) = sqrt(m << 23) * 2^((e - 23)/2),
// and q = isqrt(m << 23) has exactly 24 bits (f64: m of 53 or 54 bits,
// e - 52 even, m << 52, 53 bits). Adding q, leading bit included, to the
// exponent field less one builds the result. No square root lies halfway
// between two floats, so it rounds up iff the remainder exceeds q.
[[maybe_unused]] static u32 softsqrt32(u32 x)
{
    u32 a = x & F32ABS;
    if (a > F32INF) {
        return x | F32QUIET;
    } else if (!a) {
        return x;                   // sqrt(-0) = -0
    } else if (x & F32SIGN) {
        return F32CANON;            // negative, -inf included
    } else if (a == F32INF) {
        return x;
    }

    i32 e = (i32)(a >> 23);
    u64 m = a & F32FRAC;
    if (e) {
        m |= F32FRAC + 1;
        e -= 150;
    } else {                        // subnormal: normalize
        e = -149;
        for (; m < F32FRAC+1; m <<= 1, e--) {}
    }
    if (!(e & 1)) {                 // make e - 23 even
        m <<= 1;
        e--;
    }
    u64 rem = 0;
    u64 q   = isqrt(m, 23, 24, &rem);
    q += rem > q;                   // may carry to 2^24: the exponent + 1
    return ((u32)((e - 23)/2 + 149) << 23) + (u32)q;
}

[[maybe_unused]] static u64 softsqrt64(u64 x)
{
    u64 a = x & F64ABS;
    if (a > F64INF) {
        return x | F64QUIET;
    } else if (!a) {
        return x;
    } else if (x & F64SIGN) {
        return F64CANON;
    } else if (a == F64INF) {
        return x;
    }

    i32 e = (i32)(a >> 52);
    u64 m = a & F64FRAC;
    if (e) {
        m |= F64FRAC + 1;
        e -= 1075;
    } else {
        e = -1074;
        for (; m < F64FRAC+1; m <<= 1, e--) {}
    }
    if (e & 1) {                    // make e - 52 even
        m <<= 1;
        e--;
    }
    u64 rem = 0;
    u64 q   = isqrt(m, 52, 53, &rem);
    q += rem > q;
    return ((u64)((e - 52)/2 + 1074) << 52) + q;
}

static u32 f32sqrt(u32 x)
{
    #if defined(SWASHM_HWSQRT) && __has_builtin(__builtin_elementwise_sqrt)
    f32 r = __builtin_elementwise_sqrt(__builtin_bit_cast(f32, x));
    return __builtin_bit_cast(u32, r);
    #elif defined(SWASHM_HWSQRT)
    return __builtin_bit_cast(u32, __builtin_sqrtf(__builtin_bit_cast(f32, x)));
    #else
    return softsqrt32(x);
    #endif
}

static u64 f64sqrt(u64 x)
{
    #if defined(SWASHM_HWSQRT) && __has_builtin(__builtin_elementwise_sqrt)
    f64 r = __builtin_elementwise_sqrt(__builtin_bit_cast(f64, x));
    return __builtin_bit_cast(u64, r);
    #elif defined(SWASHM_HWSQRT)
    return __builtin_bit_cast(u64, __builtin_sqrt(__builtin_bit_cast(f64, x)));
    #else
    return softsqrt64(x);
    #endif
}


// Float to integer (EX §1.3.1, §1.3.2): NaN fails first, then the range.
// A value converts iff its truncation fits: lo < x < hi, where hi is
// 2^N (2^(N-1) signed) and lo is -1 unsigned, -2^(N-1) - 1 signed. Only
// f64 to s32 can tell those bounds apart; elsewhere no float lies
// strictly between -2^(N-1) - 1 and -2^(N-1), so the test is x >= -2^(N-1).

// SWASHM_TRAP_CONVERSION, SWASHM_TRAP_OVERFLOW, or 0 when x converts.
static i32 f32trunctrap(u32 x, i32 to)
{
    f32 f = __builtin_bit_cast(f32, x);
    if (f != f) {
        return SWASHM_TRAP_CONVERSION;
    }
    b32 ok = 0;
    switch (to) {
    case CV_S32: ok = f >= -0x1p31f && f < 0x1p31f; break;
    case CV_U32: ok = f > -1.0f     && f < 0x1p32f; break;
    case CV_S64: ok = f >= -0x1p63f && f < 0x1p63f; break;
    case CV_U64: ok = f > -1.0f     && f < 0x1p64f; break;
    }
    return ok ? 0 : SWASHM_TRAP_OVERFLOW;
}

static i32 f64trunctrap(u64 x, i32 to)
{
    f64 f = __builtin_bit_cast(f64, x);
    if (f != f) {
        return SWASHM_TRAP_CONVERSION;
    }
    b32 ok = 0;
    switch (to) {
    case CV_S32: ok = f > -0x1.00000002p31 && f < 0x1p31; break;
    case CV_U32: ok = f > -1.0             && f < 0x1p32; break;
    case CV_S64: ok = f >= -0x1p63         && f < 0x1p63; break;
    case CV_U64: ok = f > -1.0             && f < 0x1p64; break;
    }
    return ok ? 0 : SWASHM_TRAP_OVERFLOW;
}

// Saturating truncation, also the value of a trapping truncation that
// passed its check: NaN gives 0, and values out of range clamp. 32-bit
// results come back zero-extended, ready for a slot.
static u64 f32truncsat(u32 x, i32 to)
{
    f32 f = __builtin_bit_cast(f32, x);
    if (f != f) {
        return 0;
    }
    switch (to) {
    case CV_S32:
        if (f < -0x1p31f) return 0x80000000u;
        if (f >= 0x1p31f) return 0x7fffffffu;
        return (u32)(i32)f;
    case CV_U32:
        if (f <= -1.0f)   return 0;
        if (f >= 0x1p32f) return 0xffffffffu;
        return (u32)(i64)f;
    case CV_S64:
        if (f < -0x1p63f) return F64SIGN;
        if (f >= 0x1p63f) return F64ABS;
        return (u64)(i64)f;
    case CV_U64:
        if (f <= -1.0f)   return 0;
        if (f >= 0x1p64f) return ~(u64)0;
        if (f >= 0x1p63f) return (u64)(i64)(f - 0x1p63f) ^ F64SIGN;
        return (u64)(i64)f;
    }
    return 0;
}

static u64 f64truncsat(u64 x, i32 to)
{
    f64 f = __builtin_bit_cast(f64, x);
    if (f != f) {
        return 0;
    }
    switch (to) {
    case CV_S32:
        if (f <= -0x1.00000002p31) return 0x80000000u;
        if (f >= 0x1p31)           return 0x7fffffffu;
        return (u32)(i32)f;
    case CV_U32:
        if (f <= -1.0)             return 0;
        if (f >= 0x1p32)           return 0xffffffffu;
        return (u32)(i64)f;
    case CV_S64:
        if (f < -0x1p63)           return F64SIGN;
        if (f >= 0x1p63)           return F64ABS;
        return (u64)(i64)f;
    case CV_U64:
        if (f <= -1.0)             return 0;
        if (f >= 0x1p64)           return ~(u64)0;
        if (f >= 0x1p63)           return (u64)(i64)(f - 0x1p63) ^ F64SIGN;
        return (u64)(i64)f;
    }
    return 0;
}


// Integer to float (EX §1.3.3): one IEEE rounding of the exact integer.
// Conversions that are exact, or round once in hardware, cast directly.
// 64-bit integers wider than f64's 53 bits are first shifted with a
// sticky bit ORed into the lowest bit, which keeps the value on the same
// side of every rounding boundary, so the one rounding happens at the end.

static u32 f32convs32(u32 x)
{
    return __builtin_bit_cast(u32, (f32)(i32)x);
}

static u32 f32convu32(u32 x)
{
    return __builtin_bit_cast(u32, (f32)(i64)x);    // exact i64, one rounding
}

static u32 f32convs64(u64 x)
{
    i64 s = (i64)x;
    u64 m = s<0 ? -x : x;
    f64 d = 0;
    if (m < (u64)1<<53) {
        d = (f64)s;                                 // exact
    } else {
        d = (f64)(s>>12 | (i64)((x & 0xfff) != 0)) * 0x1p12;
    }
    return __builtin_bit_cast(u32, (f32)d);
}

static u32 f32convu64(u64 x)
{
    f64 d = 0;
    if (x < (u64)1<<53) {
        d = (f64)(i64)x;
    } else {
        d = (f64)(i64)(x>>12 | (u64)((x & 0xfff) != 0)) * 0x1p12;
    }
    return __builtin_bit_cast(u32, (f32)d);
}

static u64 f64convs32(u32 x)
{
    return __builtin_bit_cast(u64, (f64)(i32)x);
}

static u64 f64convu32(u32 x)
{
    return __builtin_bit_cast(u64, (f64)x);
}

static u64 f64convs64(u64 x)
{
    return __builtin_bit_cast(u64, (f64)(i64)x);
}

static u64 f64convu64(u64 x)
{
    if ((i64)x >= 0) {
        return __builtin_bit_cast(u64, (f64)(i64)x);
    }
    f64 d = (f64)(i64)(x>>1 | (x & 1));             // sticky, then exact * 2
    return __builtin_bit_cast(u64, d * 2.0);
}

// promote and demote (EX §1.3.4): hardware conversions, which keep a
// NaN's high payload bits, so canonical stays canonical. Demotion is a
// real rounding conversion everywhere and quiets a NaN. Promotion need
// not be: on PowerPC an f32 already sits in an FPR in double format, so
// no conversion instruction runs and lfs widens an sNaN unquieted. The
// quiet bit is therefore set explicitly, a no-op where hardware did it.
static u32 f32demote(u64 x)
{
    return __builtin_bit_cast(u32, (f32)__builtin_bit_cast(f64, x));
}

static u64 f64promote(u32 x)
{
    u64 r = __builtin_bit_cast(u64, (f64)__builtin_bit_cast(f32, x));
    return f32isnan(x) ? r|F64QUIET : r;
}


// The FP contraction canary: nonzero if a*b + c fused in the helpers the
// handlers use (§7.8). The inputs are volatile, so nothing folds at
// compile time, and chosen so that a*b rounds: a*b = 1 - 2^-60 rounds to
// 1, and unfused the sum is exactly 0, while a fused one is -2^-60
// (likewise 1 - 2^-26 in f32). Both the composed helpers, as inlined
// into handlers, and a plain expression are checked.
static b32 fpcontracts()
{
    volatile u64 x64 = 0x3ff0000000400000u;        // 1 + 2^-30
    volatile u64 y64 = 0x3fefffffff800000u;        // 1 - 2^-30
    volatile u64 z64 = F64SIGN | F64ONE;            // -1
    volatile u32 x32 = 0x3f800400u;                 // 1 + 2^-13
    volatile u32 y32 = 0x3f7ff800u;                 // 1 - 2^-13
    volatile u32 z32 = F32SIGN | F32ONE;
    u64 r64 = f64add(f64mul(x64, y64), z64);
    u32 r32 = f32add(f32mul(x32, y32), z32);
    f64 x = __builtin_bit_cast(f64, (u64)x64);
    f64 y = __builtin_bit_cast(f64, (u64)y64);
    f64 z = __builtin_bit_cast(f64, (u64)z64);
    f64 r = x*y + z;
    return r64 || r32 || __builtin_bit_cast(u64, r);
}
