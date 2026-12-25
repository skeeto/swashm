// simd.cpp: v128 lane helpers and big-endian swaps (§7.9)
//
// Bodies for the h_simd.inc handlers, one per IR op, named after it in
// lowercase (I8X16ADDSATS is i8x16addsats). Handlers pass v128 operands
// as slot pointers, d the destination, and scalars by value. Every
// helper reads all of its operands before it writes d, so d may be any
// of them.
//
// Representation. Slots and linear memory hold the v128's little-endian
// image: lane k of an n-byte shape is bytes n*k .. n*k+n-1, low byte
// first. Helpers move the image with __builtin_memcpy of constant sizes,
// which every compiler expands inline, into GCC/Clang vector types, and
// never dereference a vector pointer into slots or memory. Big-endian
// hosts reverse the bytes of each lane on the way in and out (ld16,
// st16 and friends); SIMDBE is a constant, so both paths compile on every
// host and the swap is free on little-endian ones. Bitwise operations,
// shuffles, lane reads, stores, and whole and zero-extending loads work
// on the image's bytes and never swap; lane inserts, splats and the other
// loads do. The unit tests run the swap helpers directly.
//
// No undefined behavior in lanes: arithmetic is on unsigned lanes, which
// vectors never promote to int; signed views are vector casts; shift
// counts are masked to the lane width; products of promoted 16-bit lanes
// are formed in u32. Float lanes give the bits that numeric.cpp's scalar
// helpers do, NaNs included, and no float-to-int conversion runs
// unchecked. sqrt (and its softsqrt policy) and the conversions go one
// lane at a time through those helpers. So do min, max, rounding and the
// f32 saturating truncations, but where the host has instructions that
// come to the same (FMINMAX, FROUND, FMAP). add, sub, mul, div and the
// compares are vector operations, one IEEE operation per lane as the
// scalar helpers' are, except f32 lanes on AArch32 with NEON (F32LANES):
// its Advanced SIMD unit flushes subnormals to zero whatever FPSCR says
// and makes default NaNs, and clang (not GCC) puts f32 vector operations
// there. Those go one lane at a time through the scalar helpers, which
// stay on VFP, as do f64 lanes.
//
// Out of line. Most helpers a handler calls are OUTLINE (noinline), so
// run() holds a call and none of their vector code. The helpers' v128
// temporaries and constants stay in their own frames: inlined, they
// spilled into run()'s frame on targets without a vector unit (ppc32
// GCC 15 -O2: 528 B, over the 512 B gate), and their splat constants,
// rematerialized in the shared dispatch block, pushed it past mingw GCC
// 16's max-goto-duplication-insns, which collapsed dispatch to one
// indirect branch on PE x86-64 and pe-i386 (§9.4). The CHEAP ones, a
// memory copy or a few vector instructions with no constant, inline
// into their handlers in optimized builds for x86 SSE2 and AArch64,
// where they need no frame and leave dispatch alone (gate-dispatch-pe64
// and -pe32 check mingw GCC); elsewhere and at -O0 they are OUTLINE
// too. The primitives below (ld8, st32, bsel, ...) inline into the
// helpers.
//
// Relaxed SIMD (§11.5, 3.0) reuses these and adds none: its translator
// rows map each relaxed op to a 2.0 IR op or a sequence of them
// (xlat_simd.cpp). Owner: M3 simd.
//
// This is free and unencumbered software released into the public domain.

// GCC warns that a vector passed or returned by value has no stable ABI
// on targets without a vector unit (ppc32, i686 without SSE in
// registers). Every function here is static, so no ABI is involved.
#if !defined(__clang__)
#  pragma GCC diagnostic push
#  pragma GCC diagnostic ignored "-Wpsabi"
#endif

using u8x16 = u8  __attribute((vector_size(16)));
using i8x16 = i8  __attribute((vector_size(16)));
using u16x8 = u16 __attribute((vector_size(16)));
using i16x8 = i16 __attribute((vector_size(16)));
using u32x4 = u32 __attribute((vector_size(16)));
using i32x4 = i32 __attribute((vector_size(16)));
using u64x2 = u64 __attribute((vector_size(16)));
using i64x2 = i64 __attribute((vector_size(16)));
using f32x4 = f32 __attribute((vector_size(16)));
using f64x2 = f64 __attribute((vector_size(16)));

// clang on PowerPC with AltiVec (ppc64, ppc64le) warns at every vector
// compare that its result, a lane mask of "vector bool" type, will become
// what -faltivec-src-compat=xl gives, one scalar bool. Every compare here
// wants the mask, which is what clang gives today, so the warning is off
// in this file, and should the default change, these asserts fail the
// build rather than let a mask become a splatted bool.
#if defined(__clang__) && defined(__ALTIVEC__)
#  pragma clang diagnostic push
#  pragma clang diagnostic ignored "-Wdeprecated-altivec-src-compat"
static_assert(sizeof(u8x16{} == u8x16{}) == 16, "vector compare is a mask");
static_assert(sizeof(u16x8{} == u16x8{}) == 16, "vector compare is a mask");
static_assert(sizeof(u32x4{} == u32x4{}) == 16, "vector compare is a mask");
static_assert(sizeof(u64x2{} == u64x2{}) == 16, "vector compare is a mask");
static_assert(sizeof(f32x4{} == f32x4{}) == 16, "vector compare is a mask");
static_assert(sizeof(f64x2{} == f64x2{}) == 16, "vector compare is a mask");
#endif

enum : b32 { SIMDBE = __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__ };

// f32 arithmetic, compares, min, max, pmin and pmax go lane by lane
// through out-of-line scalar helpers (lf32add and friends): AArch32 NEON
// is not IEEE (see the header). Like SIMDBE, both paths compile on every
// host, and the unit tests run the lane path everywhere.
#if defined(__arm__) && defined(__ARM_NEON)
enum : b32 { F32LANES = 1 };
#else
enum : b32 { F32LANES = 0 };
#endif

// Whether helpers use AArch64's vector instructions in asm. Little-endian
// hosts only: on big-endian ones clang hands asm a vector with its bytes
// in memory order, so with those of each lane reversed, where GCC hands
// it the lanes (cross-beasm checks that no build there has such asm).
#if defined(__aarch64__) && __BYTE_ORDER__==__ORDER_LITTLE_ENDIAN__
#  define SIMDA64 1
#else
#  define SIMDA64 0
#endif

// A helper h_simd.inc calls: kept out of run() (see the header). GCC's
// noclone keeps its parameters what they are, where IPA-SRA would have
// run() load the byte for a helper that reads one.
#if defined(__clang__)
#  define OUTLINE [[gnu::noinline]] static
#else
#  define OUTLINE [[gnu::noinline, gnu::noclone]] static
#endif

// A cheap helper: a scalar memory copy, or a few vector instructions
// with no constant to materialize, on a target with a vector unit (x86
// SSE2, AArch64). Optimized builds there inline it into its handler;
// elsewhere, and at -O0, it stays OUTLINE.
#if defined(__OPTIMIZE__) && (defined(__SSE2__) || defined(__aarch64__))
#  define CHEAP [[gnu::always_inline]] static inline
#else
#  define CHEAP OUTLINE
#endif


// The image

// At -O0 each primitive below is a call, several per helper, which cost
// the simd kernel more than the helpers' own work. So there, on
// little-endian hosts, macros of the same names stand in for them in the
// helpers that follow them, with the same copies, and the functions stay
// for the unit tests.
#if !defined(__OPTIMIZE__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
#  define SIMDO0 1
#  pragma GCC diagnostic push
#  pragma GCC diagnostic ignored "-Wunused-function"
#else
#  define SIMDO0 0
#endif

// Reverse the bytes of each lane: little-endian image to native lanes
// and back on a big-endian host.
static u16x8 swap16(u16x8 v)
{
    return v<<8 | v>>8;
}

static u32x4 swap32(u32x4 v)
{
    u8x16 b = (u8x16)v;
    b = __builtin_shufflevector(b, b, 3, 2, 1, 0, 7, 6, 5, 4,
                                11, 10, 9, 8, 15, 14, 13, 12);
    return (u32x4)b;
}

static u64x2 swap64(u64x2 v)
{
    u8x16 b = (u8x16)v;
    b = __builtin_shufflevector(b, b, 7, 6, 5, 4, 3, 2, 1, 0,
                                15, 14, 13, 12, 11, 10, 9, 8);
    return (u64x2)b;
}

static u8x16 ld8(u64 *p)
{
    u8x16 v;
    __builtin_memcpy(&v, p, 16);
    return v;
}

static u16x8 ld16(u64 *p)
{
    u16x8 v;
    __builtin_memcpy(&v, p, 16);
    return SIMDBE ? swap16(v) : v;
}

static u32x4 ld32(u64 *p)
{
    u32x4 v;
    __builtin_memcpy(&v, p, 16);
    return SIMDBE ? swap32(v) : v;
}

static u64x2 ld64(u64 *p)
{
    u64x2 v;
    __builtin_memcpy(&v, p, 16);
    return SIMDBE ? swap64(v) : v;
}

static void st8(u64 *p, u8x16 v)
{
    __builtin_memcpy(p, &v, 16);
}

static void st16(u64 *p, u16x8 v)
{
    v = SIMDBE ? swap16(v) : v;
    __builtin_memcpy(p, &v, 16);
}

static void st32(u64 *p, u32x4 v)
{
    v = SIMDBE ? swap32(v) : v;
    __builtin_memcpy(p, &v, 16);
}

static void st64(u64 *p, u64x2 v)
{
    v = SIMDBE ? swap64(v) : v;
    __builtin_memcpy(p, &v, 16);
}

static f32x4 ldf32(u64 *p)          { return (f32x4)ld32(p); }
static f64x2 ldf64(u64 *p)          { return (f64x2)ld64(p); }
static void  stf32(u64 *p, f32x4 v) { st32(p, (u32x4)v); }
static void  stf64(u64 *p, f64x2 v) { st64(p, (u64x2)v); }

#if SIMDO0
#  define SIMDLD(T, p)    ({ T o0v; __builtin_memcpy(&o0v, (p), 16); o0v; })
#  define SIMDST(T, p, v) ({ T o0v = (T)(v); __builtin_memcpy((p), &o0v, 16); })
#  define ld8(p)          SIMDLD(u8x16, p)
#  define ld16(p)         SIMDLD(u16x8, p)
#  define ld32(p)         SIMDLD(u32x4, p)
#  define ld64(p)         SIMDLD(u64x2, p)
#  define st8(p, v)       SIMDST(u8x16, p, v)
#  define st16(p, v)      SIMDST(u16x8, p, v)
#  define st32(p, v)      SIMDST(u32x4, p, v)
#  define st64(p, v)      SIMDST(u64x2, p, v)
#  define ldf32(p)        SIMDLD(f32x4, p)
#  define ldf64(p)        SIMDLD(f64x2, p)
#  define stf32(p, v)     SIMDST(f32x4, p, v)
#  define stf64(p, v)     SIMDST(f64x2, p, v)
#endif


static u32 load16(u8 *);            // bulk.cpp: little-endian, unaligned
static u32 load32(u8 *);
static u64 load64(u8 *);

// Copy an n-byte lane, n a power of two up to 8, with constant-size
// copies only, so no path becomes a memcpy call.
static void copylane(u8 *dst, u8 *src, i32 n)
{
    switch (n) {
    case 1: dst[0] = src[0];                break;
    case 2: __builtin_memcpy(dst, src, 2);  break;
    case 4: __builtin_memcpy(dst, src, 4);  break;
    case 8: __builtin_memcpy(dst, src, 8);  break;
    }
}

// Bitwise select: a where m is set, else b.
static u8x16 bsel(u8x16 m, u8x16 a, u8x16 b)
{
    return (a & m) | (b & ~m);
}

static u8  sat8s(i32 x)  { return (u8)(x<-128 ? -128 : x>127 ? 127 : x); }
static u8  sat8u(i32 x)  { return (u8)(x<0 ? 0 : x>255 ? 255 : x); }
static u16 sat16u(i32 x) { return (u16)(x<0 ? 0 : x>65535 ? 65535 : x); }
static u16 sat16s(i32 x)
{
    return (u16)(x<-32768 ? -32768 : x>32767 ? 32767 : x);
}

#if SIMDO0
// Called per lane, so at -O0 likewise macros; x is a lane read.
#  define sat8s(x)  (u8)((i32)(x)<-128 ? -128 : (i32)(x)>127 ? 127 : (i32)(x))
#  define sat8u(x)  (u8)((i32)(x)<0 ? 0 : (i32)(x)>255 ? 255 : (i32)(x))
#  define sat16u(x) (u16)((i32)(x)<0 ? 0 : (i32)(x)>65535 ? 65535 : (i32)(x))
#  define sat16s(x) (u16)((i32)(x)<-32768 ? -32768 :                       \
                          (i32)(x)>32767 ? 32767 : (i32)(x))
#endif


// Memory: p is in bounds, checked by the handler (h_simd.inc)

CHEAP void v128load(u64 *d, u8 *p)
{
    __builtin_memcpy(d, p, 16);
}

CHEAP void v128store(u8 *p, u64 *v)
{
    __builtin_memcpy(p, v, 16);
}

// Extending loads: 8 bytes, the low half of an image of n-bit lanes, seen
// as v, signed or unsigned, each converted to a w-bit lane of u
#define LOADEXT(name, n, v, w, u, ...)                                  \
    OUTLINE void name(u64 *d, u8 *p)                                    \
    {                                                                   \
        u64 b[2] = {};                                                  \
        __builtin_memcpy(b, p, 8);                                      \
        v x = (v)ld##n(b);                                              \
        st##w(d, __builtin_convertvector(                               \
            __builtin_shufflevector(x, x, __VA_ARGS__), u));            \
    }
LOADEXT(v128load8x8s,  8,  i8x16, 16, u16x8, 0, 1, 2, 3, 4, 5, 6, 7)
LOADEXT(v128load8x8u,  8,  u8x16, 16, u16x8, 0, 1, 2, 3, 4, 5, 6, 7)
LOADEXT(v128load16x4s, 16, i16x8, 32, u32x4, 0, 1, 2, 3)
LOADEXT(v128load16x4u, 16, u16x8, 32, u32x4, 0, 1, 2, 3)
LOADEXT(v128load32x2s, 32, i32x4, 64, u64x2, 0, 1)
LOADEXT(v128load32x2u, 32, u32x4, 64, u64x2, 0, 1)
#undef LOADEXT

// Splatting loads: every lane a copy of the bytes at p, one lane's
OUTLINE void v128load8splat(u64 *d, u8 *p)
{
    st8(d, (u8x16){} + p[0]);
}

OUTLINE void v128load16splat(u64 *d, u8 *p)
{
    st16(d, (u16x8){} + (u16)load16(p));
}

OUTLINE void v128load32splat(u64 *d, u8 *p)
{
    st32(d, (u32x4){} + load32(p));
}

OUTLINE void v128load64splat(u64 *d, u8 *p)
{
    st64(d, (u64x2){} + load64(p));
}

// Zero-extending loads: n bytes into lane 0, zeros above
static void loadzero(u64 *d, u8 *p, i32 n)
{
    u8 b[16] = {};
    copylane(b, p, n);
    __builtin_memcpy(d, b, 16);
}

CHEAP void v128load32zero(u64 *d, u8 *p) { loadzero(d, p, 4); }
CHEAP void v128load64zero(u64 *d, u8 *p) { loadzero(d, p, 8); }

// setlaneW: d = v with lane k, W bits, replaced by x's low W bits, k
// masked to the lane count (LANEMEM, LANESET). A select, not a store of
// the lane into a copy: a load of 16 bytes just written in parts can't be
// forwarded from the stores and waits for them, 20 cycles or so on x86.
// So v is read in halves, too, as CONSTV and the zero-extending loads
// write it (GCC does so; clang merges the two).
#define SETLANE(w, V, ...)                                              \
    static void setlane##w(u64 *d, u64 *v, u64 x, i32 k)                \
    {                                                                   \
        u64x2 h  = {v[0], v[1]};                                        \
        V     at = (V)((V){__VA_ARGS__} == (u##w)(k & (128/w - 1)));    \
        st##w(d, (ld##w((u64 *)&h) & ~at) | ((u##w)x & at));            \
    }
SETLANE(8,  u8x16, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15)
SETLANE(16, u16x8, 0, 1, 2, 3, 4, 5, 6, 7)
SETLANE(32, u32x4, 0, 1, 2, 3)
SETLANE(64, u64x2, 0, 1)
#undef SETLANE

// Lane loads replace lane k of v with the bytes at p; lane stores store
// lane k of v, masked alike.
static void storelane(u8 *p, u64 *v, i32 n, i32 k)
{
    copylane(p, (u8 *)v + n*(k & (16/n - 1)), n);
}

OUTLINE void v128load8lane(u64 *d, u64 *v, u8 *p, i32 k)
{
    setlane8(d, v, p[0], k);
}

OUTLINE void v128load16lane(u64 *d, u64 *v, u8 *p, i32 k)
{
    setlane16(d, v, load16(p), k);
}

OUTLINE void v128load32lane(u64 *d, u64 *v, u8 *p, i32 k)
{
    setlane32(d, v, load32(p), k);
}

OUTLINE void v128load64lane(u64 *d, u64 *v, u8 *p, i32 k)
{
    setlane64(d, v, load64(p), k);
}

CHEAP void v128store8lane(u8 *p, u64 *v, i32 k)  { storelane(p, v, 1, k); }
CHEAP void v128store16lane(u8 *p, u64 *v, i32 k) { storelane(p, v, 2, k); }
CHEAP void v128store32lane(u8 *p, u64 *v, i32 k) { storelane(p, v, 4, k); }
CHEAP void v128store64lane(u8 *p, u64 *v, i32 k) { storelane(p, v, 8, k); }


// Shuffles, splats and lanes

// idx: SHUF's cells 2-3 as 16 bytes in memory order, byte i the index
// of result lane i in the 32 bytes a then b, masked to 5 bits.
//
// AArch64 has the byte table lookups the two ops are: tbl gives 0 for an
// index past its table, and tbx leaves that byte alone, so a then b is
// tbl on a, then tbx on b with the indexes less 16 (wrapping below 0, out
// of range). x86 with SSSE3 has pshufb, which gives 0 for an index of 128
// or more and else the byte that its low 4 bits name. Adding 0x70 takes
// 16 to 143 past 127, and the or keeps the rest there. Elsewhere, byte by
// byte.
#if SIMDA64
static u8x16 tbl(u8x16 t, u8x16 x)
{
    u8x16 r;
    asm ("tbl %0.16b, {%1.16b}, %2.16b" : "=w"(r) : "w"(t), "w"(x));
    return r;
}

static u8x16 tbx(u8x16 r, u8x16 t, u8x16 x)
{
    asm ("tbx %0.16b, {%1.16b}, %2.16b" : "+w"(r) : "w"(t), "w"(x));
    return r;
}
#elif defined(__SSSE3__)
static u8x16 pshufb(u8x16 t, u8x16 x)
{
    using c8x16 = char __attribute((vector_size(16)));
    return (u8x16)__builtin_ia32_pshufb128((c8x16)t, (c8x16)x);
}
#else
// The bytes of t at x's indexes, which the caller has made valid: with a
// condition per lane clang takes 317 cycles on x86. All lanes in one
// expression, since GCC leaves a loop over them one, through memory.
static u8x16 pick(u8 *t, u8x16 x)
{
    u8 k[16];
    __builtin_memcpy(k, &x, 16);
    return (u8x16){
        t[k[0]],  t[k[1]],  t[k[2]],  t[k[3]],
        t[k[4]],  t[k[5]],  t[k[6]],  t[k[7]],
        t[k[8]],  t[k[9]],  t[k[10]], t[k[11]],
        t[k[12]], t[k[13]], t[k[14]], t[k[15]],
    };
}
#endif

OUTLINE void i8x16shuffle(u64 *d, u64 *a, u64 *b, u8 *idx)
{
    u8x16 x;
    __builtin_memcpy(&x, idx, 16);
    x &= 31;
    #if SIMDA64
    st8(d, tbx(tbl(ld8(a), x), ld8(b), x - 16));
    #elif defined(__SSSE3__)
    st8(d, pshufb(ld8(a), x + 0x70) | pshufb(ld8(b), x - 16));
    #else
    u8 s[32];
    __builtin_memcpy(s,    a, 16);
    __builtin_memcpy(s+16, b, 16);
    st8(d, pick(s, x));
    #endif
}

OUTLINE void i8x16swizzle(u64 *d, u64 *a, u64 *b)
{
    #if SIMDA64
    st8(d, tbl(ld8(a), ld8(b)));
    #elif defined(__SSSE3__)
    u8x16 x = ld8(b);
    st8(d, pshufb(ld8(a), (x + 0x70) | x));
    #else
    u8 s[16];
    __builtin_memcpy(s, a, 16);
    u8x16 x = ld8(b);
    st8(d, pick(s, x & 15) & (u8x16)(x < 16));
    #endif
}

// Splats: the scalar's low bits into every lane. I32X4SPLAT and
// I64X2SPLAT also serve f32x4.splat and f64x2.splat, the same bits.
OUTLINE void i8x16splat(u64 *d, u64 x) { st8(d,  (u8x16){} + (u8)x);  }
OUTLINE void i16x8splat(u64 *d, u64 x) { st16(d, (u16x8){} + (u16)x); }
OUTLINE void i32x4splat(u64 *d, u64 x) { st32(d, (u32x4){} + (u32)x); }
OUTLINE void i64x2splat(u64 *d, u64 x) { st64(d, (u64x2){} + x);      }

// Lane k of n bytes, k masked to the lane count (LANEGET), as slot bits:
// a sign-extended lane is an i32, zero-extended to 64 bits (I12). GCC
// makes a loop of 4 and 8 bytes, but load32 and load64 here would change
// run(): it keeps the result's slot in a register that these functions
// don't touch (-fipa-ra).
static u64 lane(u64 *a, i32 n, i32 k)
{
    u8 *p = (u8 *)a + n*(k & (16/n - 1));
    u64 r = 0;
    for (i32 i = n-1; i >= 0; i--) {
        r = r<<8 | p[i];
    }
    return r;
}

OUTLINE u64 i8x16extractlanes(u64 *a, i32 k)
{
    return (u32)(i32)(i8)lane(a, 1, k);
}

OUTLINE u64 i8x16extractlaneu(u64 *a, i32 k)
{
    return lane(a, 1, k);
}

OUTLINE u64 i16x8extractlanes(u64 *a, i32 k)
{
    return (u32)(i32)(i16)lane(a, 2, k);
}

OUTLINE u64 i16x8extractlaneu(u64 *a, i32 k)
{
    return lane(a, 2, k);
}

OUTLINE u64 i32x4extractlane(u64 *a, i32 k)  // also f32x4.extract_lane
{
    return lane(a, 4, k);
}

OUTLINE u64 i64x2extractlane(u64 *a, i32 k)  // also f64x2.extract_lane
{
    return lane(a, 8, k);
}

OUTLINE void i8x16replacelane(u64 *d, u64 *a, u64 x, i32 k)
{
    setlane8(d, a, x, k);
}

OUTLINE void i16x8replacelane(u64 *d, u64 *a, u64 x, i32 k)
{
    setlane16(d, a, x, k);
}

OUTLINE void i32x4replacelane(u64 *d, u64 *a, u64 x, i32 k)
{
    setlane32(d, a, x, k);
}

OUTLINE void i64x2replacelane(u64 *d, u64 *a, u64 x, i32 k)
{
    setlane64(d, a, x, k);
}


// Bitwise and tests

CHEAP void v128not(u64 *d, u64 *a)
{
    st8(d, ~ld8(a));
}

CHEAP void v128and(u64 *d, u64 *a, u64 *b)
{
    st8(d, ld8(a) & ld8(b));
}

CHEAP void v128andnot(u64 *d, u64 *a, u64 *b)
{
    st8(d, ld8(a) & ~ld8(b));
}

CHEAP void v128or(u64 *d, u64 *a, u64 *b)
{
    st8(d, ld8(a) | ld8(b));
}

CHEAP void v128xor(u64 *d, u64 *a, u64 *b)
{
    st8(d, ld8(a) ^ ld8(b));
}

OUTLINE void v128bitselect(u64 *d, u64 *a, u64 *b, u64 *c)
{
    st8(d, bsel(ld8(c), ld8(a), ld8(b)));
}

OUTLINE u32 v128anytrue(u64 *a)
{
    return (a[0] | a[1]) != 0;
}

OUTLINE u32 i8x16alltrue(u64 *a)
{
    u8x16 v = ld8(a);
    u32   r = 1;
    for (i32 i = 0; i < 16; i++) {
        r &= v[i] != 0;
    }
    return r;
}

OUTLINE u32 i16x8alltrue(u64 *a)
{
    u16x8 v = ld16(a);
    u32   r = 1;
    for (i32 i = 0; i < 8; i++) {
        r &= v[i] != 0;
    }
    return r;
}

OUTLINE u32 i32x4alltrue(u64 *a)
{
    u32x4 v = ld32(a);
    return v[0] && v[1] && v[2] && v[3];
}

OUTLINE u32 i64x2alltrue(u64 *a)
{
    return a[0] && a[1];            // a lane is 0 in either byte order
}

OUTLINE u32 i8x16bitmask(u64 *a)
{
    u8x16 v = ld8(a);
    u32   r = 0;
    for (i32 i = 0; i < 16; i++) {
        r |= (u32)(v[i] >> 7) << i;
    }
    return r;
}

OUTLINE u32 i16x8bitmask(u64 *a)
{
    u16x8 v = ld16(a);
    u32   r = 0;
    for (i32 i = 0; i < 8; i++) {
        r |= (u32)(v[i] >> 15) << i;
    }
    return r;
}

OUTLINE u32 i32x4bitmask(u64 *a)
{
    u32x4 v = ld32(a);
    return v[0]>>31 | v[1]>>31<<1 | v[2]>>31<<2 | v[3]>>31<<3;
}

OUTLINE u32 i64x2bitmask(u64 *a)
{
    u64x2 v = ld64(a);
    return (u32)(v[0]>>63 | v[1]>>63<<1);
}


// A scalar numeric.cpp helper per lane, unary or binary
static void map32(u64 *d, u64 *a, u32 (*f)(u32))
{
    u32x4 v = ld32(a);
    for (i32 i = 0; i < 4; i++) {
        v[i] = f(v[i]);
    }
    st32(d, v);
}

static void map64(u64 *d, u64 *a, u64 (*f)(u64))
{
    u64x2 v = ld64(a);
    for (i32 i = 0; i < 2; i++) {
        v[i] = f(v[i]);
    }
    st64(d, v);
}

static void zip32(u64 *d, u64 *a, u64 *b, u32 (*f)(u32, u32))
{
    u32x4 x = ld32(a);
    u32x4 y = ld32(b);
    for (i32 i = 0; i < 4; i++) {
        x[i] = f(x[i], y[i]);
    }
    st32(d, x);
}

[[maybe_unused]]
static void zip64(u64 *d, u64 *a, u64 *b, u64 (*f)(u64, u64))
{
    u64x2 x = ld64(a);
    u64x2 y = ld64(b);
    for (i32 i = 0; i < 2; i++) {
        x[i] = f(x[i], y[i]);
    }
    st64(d, x);
}

// F32LANES helpers: one f32 lane through a scalar helper, out of line.
// Inlined, four lanes are SLP-vectorized back onto NEON: clang 23 does
// so for the compares at -O2 and for add, sub and mul at -O3.
#define LANEOP(f)                                       \
    [[gnu::noinline, maybe_unused]]                     \
    static u32 l##f(u32 a, u32 b)                       \
    {                                                   \
        return f(a, b);                                 \
    }
#define LANECMP(f)                                      \
    [[gnu::noinline]] static u32 l##f(u32 a, u32 b)     \
    {                                                   \
        return -(u32)f(a, b);                           \
    }
LANEOP(f32add)  LANEOP(f32sub)  LANEOP(f32mul)  LANEOP(f32div)
LANEOP(f32min)  LANEOP(f32max)
LANECMP(f32eq)  LANECMP(f32ne)  LANECMP(f32lt)
LANECMP(f32gt)  LANECMP(f32le)  LANECMP(f32ge)
#undef LANECMP
#undef LANEOP


// Integer compares: all ones where true. ICMP(name, w, v, s, op)
// compares w-bit lanes, unsigned vector type v, viewed as type s.
#define ICMP(name, w, v, s, op)                     \
    OUTLINE void name(u64 *d, u64 *a, u64 *b)       \
    {                                               \
        st##w(d, (v)((s)ld##w(a) op (s)ld##w(b)));  \
    }
ICMP(i8x16eq,   8,  u8x16, u8x16, ==)
ICMP(i8x16ne,   8,  u8x16, u8x16, !=)
ICMP(i8x16lts,  8,  u8x16, i8x16, <)
ICMP(i8x16ltu,  8,  u8x16, u8x16, <)
ICMP(i8x16gts,  8,  u8x16, i8x16, >)
ICMP(i8x16gtu,  8,  u8x16, u8x16, >)
ICMP(i8x16les,  8,  u8x16, i8x16, <=)
ICMP(i8x16leu,  8,  u8x16, u8x16, <=)
ICMP(i8x16ges,  8,  u8x16, i8x16, >=)
ICMP(i8x16geu,  8,  u8x16, u8x16, >=)

ICMP(i16x8eq,   16, u16x8, u16x8, ==)
ICMP(i16x8ne,   16, u16x8, u16x8, !=)
ICMP(i16x8lts,  16, u16x8, i16x8, <)
ICMP(i16x8ltu,  16, u16x8, u16x8, <)
ICMP(i16x8gts,  16, u16x8, i16x8, >)
ICMP(i16x8gtu,  16, u16x8, u16x8, >)
ICMP(i16x8les,  16, u16x8, i16x8, <=)
ICMP(i16x8leu,  16, u16x8, u16x8, <=)
ICMP(i16x8ges,  16, u16x8, i16x8, >=)
ICMP(i16x8geu,  16, u16x8, u16x8, >=)

ICMP(i32x4eq,   32, u32x4, u32x4, ==)
ICMP(i32x4ne,   32, u32x4, u32x4, !=)
ICMP(i32x4lts,  32, u32x4, i32x4, <)
ICMP(i32x4ltu,  32, u32x4, u32x4, <)
ICMP(i32x4gts,  32, u32x4, i32x4, >)
ICMP(i32x4gtu,  32, u32x4, u32x4, >)
ICMP(i32x4les,  32, u32x4, i32x4, <=)
ICMP(i32x4leu,  32, u32x4, u32x4, <=)
ICMP(i32x4ges,  32, u32x4, i32x4, >=)
ICMP(i32x4geu,  32, u32x4, u32x4, >=)

ICMP(i64x2eq,   64, u64x2, u64x2, ==)
ICMP(i64x2ne,   64, u64x2, u64x2, !=)
ICMP(i64x2lts,  64, u64x2, i64x2, <)
ICMP(i64x2gts,  64, u64x2, i64x2, >)
ICMP(i64x2les,  64, u64x2, i64x2, <=)
ICMP(i64x2ges,  64, u64x2, i64x2, >=)
#undef ICMP


// Float compares: IEEE, so a NaN lane is unequal and unordered
#define FCMP32(name, f, op)                             \
    OUTLINE void name(u64 *d, u64 *a, u64 *b)           \
    {                                                   \
        if (F32LANES) {                                 \
            zip32(d, a, b, l##f);                       \
        } else {                                        \
            st32(d, (u32x4)(ldf32(a) op ldf32(b)));     \
        }                                               \
    }
FCMP32(f32x4eq, f32eq, ==)
FCMP32(f32x4ne, f32ne, !=)
FCMP32(f32x4lt, f32lt, <)
FCMP32(f32x4gt, f32gt, >)
FCMP32(f32x4le, f32le, <=)
FCMP32(f32x4ge, f32ge, >=)
#undef FCMP32

#define FCMP64(name, op)                                \
    OUTLINE void name(u64 *d, u64 *a, u64 *b)           \
    {                                                   \
        st64(d, (u64x2)(ldf64(a) op ldf64(b)));         \
    }
FCMP64(f64x2eq, ==)
FCMP64(f64x2ne, !=)
FCMP64(f64x2lt, <)
FCMP64(f64x2gt, >)
FCMP64(f64x2le, <=)
FCMP64(f64x2ge, >=)
#undef FCMP64


// Integer lane arithmetic

CHEAP void i8x16add(u64 *d, u64 *a, u64 *b) { st8(d, ld8(a) + ld8(b)); }
CHEAP void i8x16sub(u64 *d, u64 *a, u64 *b) { st8(d, ld8(a) - ld8(b)); }
CHEAP void i16x8add(u64 *d, u64 *a, u64 *b) { st16(d, ld16(a) + ld16(b)); }
CHEAP void i16x8sub(u64 *d, u64 *a, u64 *b) { st16(d, ld16(a) - ld16(b)); }
CHEAP void i16x8mul(u64 *d, u64 *a, u64 *b) { st16(d, ld16(a) * ld16(b)); }
CHEAP void i32x4add(u64 *d, u64 *a, u64 *b) { st32(d, ld32(a) + ld32(b)); }
CHEAP void i32x4sub(u64 *d, u64 *a, u64 *b) { st32(d, ld32(a) - ld32(b)); }
OUTLINE void i32x4mul(u64 *d, u64 *a, u64 *b) { st32(d, ld32(a) * ld32(b)); }
CHEAP void i64x2add(u64 *d, u64 *a, u64 *b) { st64(d, ld64(a) + ld64(b)); }
CHEAP void i64x2sub(u64 *d, u64 *a, u64 *b) { st64(d, ld64(a) - ld64(b)); }
OUTLINE void i64x2mul(u64 *d, u64 *a, u64 *b) { st64(d, ld64(a) * ld64(b)); }

OUTLINE void i8x16neg(u64 *d, u64 *a) { st8(d, -ld8(a)); }
OUTLINE void i16x8neg(u64 *d, u64 *a) { st16(d, -ld16(a)); }
OUTLINE void i32x4neg(u64 *d, u64 *a) { st32(d, -ld32(a)); }
OUTLINE void i64x2neg(u64 *d, u64 *a) { st64(d, -ld64(a)); }

// abs: (v ^ m) - m with m the sign spread over the lane; the minimum
// stays itself, as the spec says
OUTLINE void i8x16abs(u64 *d, u64 *a)
{
    u8x16 v = ld8(a);
    u8x16 m = (u8x16)((i8x16)v >> 7);
    st8(d, (v ^ m) - m);
}

CHEAP void i16x8abs(u64 *d, u64 *a)
{
    u16x8 v = ld16(a);
    u16x8 m = (u16x8)((i16x8)v >> 15);
    st16(d, (v ^ m) - m);
}

CHEAP void i32x4abs(u64 *d, u64 *a)
{
    u32x4 v = ld32(a);
    u32x4 m = (u32x4)((i32x4)v >> 31);
    st32(d, (v ^ m) - m);
}

OUTLINE void i64x2abs(u64 *d, u64 *a)
{
    u64x2 v = ld64(a);
    u64x2 m = (u64x2)((i64x2)v >> 63);
    st64(d, (v ^ m) - m);
}

OUTLINE void i8x16popcnt(u64 *d, u64 *a)
{
    u8x16 v = ld8(a);
    v = v - (v>>1 & 0x55);
    v = (v & 0x33) + (v>>2 & 0x33);
    st8(d, (v + (v>>4)) & 0x0f);
}

// Saturating add and sub: unsigned by the carry or borrow mask, signed
// bytes by the overflow mask, signed 16-bit lanes by clamping the exact
// int sum
OUTLINE void i8x16addsatu(u64 *d, u64 *a, u64 *b)
{
    u8x16 x = ld8(a);
    u8x16 r = x + ld8(b);
    st8(d, r | (u8x16)(r < x));
}

OUTLINE void i8x16subsatu(u64 *d, u64 *a, u64 *b)
{
    u8x16 x = ld8(a);
    u8x16 y = ld8(b);
    st8(d, (x - y) & (u8x16)(x >= y));
}

OUTLINE void i16x8addsatu(u64 *d, u64 *a, u64 *b)
{
    u16x8 x = ld16(a);
    u16x8 r = x + ld16(b);
    st16(d, r | (u16x8)(r < x));
}

OUTLINE void i16x8subsatu(u64 *d, u64 *a, u64 *b)
{
    u16x8 x = ld16(a);
    u16x8 y = ld16(b);
    st16(d, (x - y) & (u16x8)(x >= y));
}

// The saturated sum or difference: r, the wrapped one, but the limit of
// x's sign in the lanes that overflowed, those where over is negative.
// (Clang leaves a loop of 16 clamps scalar.)
static u8x16 satsel(u8x16 x, u8x16 r, u8x16 over)
{
    u8x16 limit = (x >> 7) + 0x7f;
    return bsel((u8x16)((i8x16)over < 0), limit, r);
}

OUTLINE void i8x16addsats(u64 *d, u64 *a, u64 *b)
{
    u8x16 x = ld8(a);
    u8x16 y = ld8(b);
    u8x16 r = x + y;
    st8(d, satsel(x, r, ~(x ^ y) & (x ^ r)));
}

OUTLINE void i8x16subsats(u64 *d, u64 *a, u64 *b)
{
    u8x16 x = ld8(a);
    u8x16 y = ld8(b);
    u8x16 r = x - y;
    st8(d, satsel(x, r, (x ^ y) & (x ^ r)));
}

OUTLINE void i16x8addsats(u64 *d, u64 *a, u64 *b)
{
    i16x8 x = (i16x8)ld16(a);
    i16x8 y = (i16x8)ld16(b);
    u16x8 r = {};
    for (i32 i = 0; i < 8; i++) {
        r[i] = sat16s(x[i] + y[i]);
    }
    st16(d, r);
}

OUTLINE void i16x8subsats(u64 *d, u64 *a, u64 *b)
{
    i16x8 x = (i16x8)ld16(a);
    i16x8 y = (i16x8)ld16(b);
    u16x8 r = {};
    for (i32 i = 0; i < 8; i++) {
        r[i] = sat16s(x[i] - y[i]);
    }
    st16(d, r);
}

// min and max by a compare mask
OUTLINE void i8x16mins(u64 *d, u64 *a, u64 *b)
{
    u8x16 x = ld8(a);
    u8x16 y = ld8(b);
    st8(d, bsel((u8x16)((i8x16)x < (i8x16)y), x, y));
}

OUTLINE void i8x16minu(u64 *d, u64 *a, u64 *b)
{
    u8x16 x = ld8(a);
    u8x16 y = ld8(b);
    st8(d, bsel((u8x16)(x < y), x, y));
}

OUTLINE void i8x16maxs(u64 *d, u64 *a, u64 *b)
{
    u8x16 x = ld8(a);
    u8x16 y = ld8(b);
    st8(d, bsel((u8x16)((i8x16)x > (i8x16)y), x, y));
}

OUTLINE void i8x16maxu(u64 *d, u64 *a, u64 *b)
{
    u8x16 x = ld8(a);
    u8x16 y = ld8(b);
    st8(d, bsel((u8x16)(x > y), x, y));
}

OUTLINE void i16x8mins(u64 *d, u64 *a, u64 *b)
{
    u16x8 x = ld16(a);
    u16x8 y = ld16(b);
    u8x16 m = (u8x16)((i16x8)x < (i16x8)y);
    st16(d, (u16x8)bsel(m, (u8x16)x, (u8x16)y));
}

OUTLINE void i16x8minu(u64 *d, u64 *a, u64 *b)
{
    u16x8 x = ld16(a);
    u16x8 y = ld16(b);
    st16(d, (u16x8)bsel((u8x16)(x < y), (u8x16)x, (u8x16)y));
}

OUTLINE void i16x8maxs(u64 *d, u64 *a, u64 *b)
{
    u16x8 x = ld16(a);
    u16x8 y = ld16(b);
    u8x16 m = (u8x16)((i16x8)x > (i16x8)y);
    st16(d, (u16x8)bsel(m, (u8x16)x, (u8x16)y));
}

OUTLINE void i16x8maxu(u64 *d, u64 *a, u64 *b)
{
    u16x8 x = ld16(a);
    u16x8 y = ld16(b);
    st16(d, (u16x8)bsel((u8x16)(x > y), (u8x16)x, (u8x16)y));
}

OUTLINE void i32x4mins(u64 *d, u64 *a, u64 *b)
{
    u32x4 x = ld32(a);
    u32x4 y = ld32(b);
    u8x16 m = (u8x16)((i32x4)x < (i32x4)y);
    st32(d, (u32x4)bsel(m, (u8x16)x, (u8x16)y));
}

OUTLINE void i32x4minu(u64 *d, u64 *a, u64 *b)
{
    u32x4 x = ld32(a);
    u32x4 y = ld32(b);
    st32(d, (u32x4)bsel((u8x16)(x < y), (u8x16)x, (u8x16)y));
}

OUTLINE void i32x4maxs(u64 *d, u64 *a, u64 *b)
{
    u32x4 x = ld32(a);
    u32x4 y = ld32(b);
    u8x16 m = (u8x16)((i32x4)x > (i32x4)y);
    st32(d, (u32x4)bsel(m, (u8x16)x, (u8x16)y));
}

OUTLINE void i32x4maxu(u64 *d, u64 *a, u64 *b)
{
    u32x4 x = ld32(a);
    u32x4 y = ld32(b);
    st32(d, (u32x4)bsel((u8x16)(x > y), (u8x16)x, (u8x16)y));
}

// avgr_u: (x + y + 1) >> 1 without the carry out
OUTLINE void i8x16avgru(u64 *d, u64 *a, u64 *b)
{
    u8x16 x = ld8(a);
    u8x16 y = ld8(b);
    st8(d, (x | y) - ((x ^ y) >> 1));
}

OUTLINE void i16x8avgru(u64 *d, u64 *a, u64 *b)
{
    u16x8 x = ld16(a);
    u16x8 y = ld16(b);
    st16(d, (x | y) - ((x ^ y) >> 1));
}

// (x*y + 2^14) >> 15, saturated: only -32768 * -32768 overflows
OUTLINE void i16x8q15mulrsats(u64 *d, u64 *a, u64 *b)
{
    i16x8 x = (i16x8)ld16(a);
    i16x8 y = (i16x8)ld16(b);
    u16x8 r = {};
    for (i32 i = 0; i < 8; i++) {
        r[i] = sat16s((x[i]*y[i] + 0x4000) >> 15);
    }
    st16(d, r);
}

// Products of 16-bit lane pairs, summed: (-32768)^2 * 2 wraps to -2^31
OUTLINE void i32x4doti16x8s(u64 *d, u64 *a, u64 *b)
{
    i16x8 x = (i16x8)ld16(a);
    i16x8 y = (i16x8)ld16(b);
    u32x4 r = {};
    for (i32 i = 0; i < 4; i++) {
        r[i] = (u32)(x[2*i]*y[2*i]) + (u32)(x[2*i+1]*y[2*i+1]);
    }
    st32(d, r);
}


// Shifts: the count modulo the lane width

OUTLINE void i8x16shl(u64 *d, u64 *a, u64 n)
{
    st8(d, ld8(a) << (i32)(n & 7));
}

OUTLINE void i8x16shru(u64 *d, u64 *a, u64 n)
{
    st8(d, ld8(a) >> (i32)(n & 7));
}

OUTLINE void i8x16shrs(u64 *d, u64 *a, u64 n)
{
    st8(d, (u8x16)((i8x16)ld8(a) >> (i32)(n & 7)));
}

CHEAP void i16x8shl(u64 *d, u64 *a, u64 n)
{
    st16(d, ld16(a) << (i32)(n & 15));
}

CHEAP void i16x8shru(u64 *d, u64 *a, u64 n)
{
    st16(d, ld16(a) >> (i32)(n & 15));
}

CHEAP void i16x8shrs(u64 *d, u64 *a, u64 n)
{
    st16(d, (u16x8)((i16x8)ld16(a) >> (i32)(n & 15)));
}

CHEAP void i32x4shl(u64 *d, u64 *a, u64 n)
{
    st32(d, ld32(a) << (i32)(n & 31));
}

CHEAP void i32x4shru(u64 *d, u64 *a, u64 n)
{
    st32(d, ld32(a) >> (i32)(n & 31));
}

CHEAP void i32x4shrs(u64 *d, u64 *a, u64 n)
{
    st32(d, (u32x4)((i32x4)ld32(a) >> (i32)(n & 31)));
}

CHEAP void i64x2shl(u64 *d, u64 *a, u64 n)
{
    st64(d, ld64(a) << (i32)(n & 63));
}

CHEAP void i64x2shru(u64 *d, u64 *a, u64 n)
{
    st64(d, ld64(a) >> (i32)(n & 63));
}

OUTLINE void i64x2shrs(u64 *d, u64 *a, u64 n)
{
    st64(d, (u64x2)((i64x2)ld64(a) >> (i32)(n & 63)));
}


// Narrowing, widening and pairwise sums

OUTLINE void i8x16narrowi16x8s(u64 *d, u64 *a, u64 *b)
{
    i16x8 x = (i16x8)ld16(a);
    i16x8 y = (i16x8)ld16(b);
    u8x16 r = {};
    for (i32 i = 0; i < 8; i++) {
        r[i]   = sat8s(x[i]);
        r[i+8] = sat8s(y[i]);
    }
    st8(d, r);
}

OUTLINE void i8x16narrowi16x8u(u64 *d, u64 *a, u64 *b)
{
    i16x8 x = (i16x8)ld16(a);
    i16x8 y = (i16x8)ld16(b);
    u8x16 r = {};
    for (i32 i = 0; i < 8; i++) {
        r[i]   = sat8u(x[i]);
        r[i+8] = sat8u(y[i]);
    }
    st8(d, r);
}

OUTLINE void i16x8narrowi32x4s(u64 *d, u64 *a, u64 *b)
{
    i32x4 x = (i32x4)ld32(a);
    i32x4 y = (i32x4)ld32(b);
    u16x8 r = {};
    for (i32 i = 0; i < 4; i++) {
        r[i]   = sat16s(x[i]);
        r[i+4] = sat16s(y[i]);
    }
    st16(d, r);
}

OUTLINE void i16x8narrowi32x4u(u64 *d, u64 *a, u64 *b)
{
    i32x4 x = (i32x4)ld32(a);
    i32x4 y = (i32x4)ld32(b);
    u16x8 r = {};
    for (i32 i = 0; i < 4; i++) {
        r[i]   = sat16u(x[i]);
        r[i+4] = sat16u(y[i]);
    }
    st16(d, r);
}

// The lanes of half h (0 low, 1 high), widened
#if SIMDO0
// At -O0 each lane of the loop below costs a whole vector load and
// store, so there a shuffle and an integer conversion instead.
using u8x8 = u8 __attribute((vector_size(8)));
using i8x8 = i8 __attribute((vector_size(8)));
static u16x8 widen8(u64 *a, i32 h, b32 sign)
{
    u8x16 v = ld8(a);
    u8x8  x = h ? __builtin_shufflevector(v, v, 8, 9, 10, 11, 12, 13, 14, 15)
                : __builtin_shufflevector(v, v, 0, 1, 2, 3, 4, 5, 6, 7);
    return sign ? (u16x8)__builtin_convertvector((i8x8)x, i16x8)
                : __builtin_convertvector(x, u16x8);
}
#else
static u16x8 widen8(u64 *a, i32 h, b32 sign)
{
    u8x16 v = ld8(a);
    u16x8 r = {};
    for (i32 i = 0; i < 8; i++) {
        u8 x = v[8*h+i];
        r[i] = sign ? (u16)(i8)x : x;
    }
    return r;
}
#endif

static u32x4 widen16(u64 *a, i32 h, b32 sign)
{
    u16x8 v = ld16(a);
    u32x4 r = {};
    for (i32 i = 0; i < 4; i++) {
        u16 x = v[4*h+i];
        r[i] = sign ? (u32)(i16)x : x;
    }
    return r;
}

static u64x2 widen32(u64 *a, i32 h, b32 sign)
{
    u32x4 v = ld32(a);
    u64x2 r = {};
    for (i32 i = 0; i < 2; i++) {
        u32 x = v[2*h+i];
        r[i] = sign ? (u64)(i32)x : x;
    }
    return r;
}

#define EXTEND(attr, name, st, widen, h, s) \
    attr void name(u64 *d, u64 *a) { st(d, widen(a, h, s)); }
EXTEND(CHEAP,   i16x8extendlowi8x16s,  st16, widen8,  0, 1)
EXTEND(CHEAP,   i16x8extendhighi8x16s, st16, widen8,  1, 1)
EXTEND(CHEAP,   i16x8extendlowi8x16u,  st16, widen8,  0, 0)
EXTEND(CHEAP,   i16x8extendhighi8x16u, st16, widen8,  1, 0)
EXTEND(CHEAP,   i32x4extendlowi16x8s,  st32, widen16, 0, 1)
EXTEND(CHEAP,   i32x4extendhighi16x8s, st32, widen16, 1, 1)
EXTEND(CHEAP,   i32x4extendlowi16x8u,  st32, widen16, 0, 0)
EXTEND(CHEAP,   i32x4extendhighi16x8u, st32, widen16, 1, 0)
EXTEND(OUTLINE, i64x2extendlowi32x4s,  st64, widen32, 0, 1)
EXTEND(OUTLINE, i64x2extendhighi32x4s, st64, widen32, 1, 1)
EXTEND(OUTLINE, i64x2extendlowi32x4u,  st64, widen32, 0, 0)
EXTEND(OUTLINE, i64x2extendhighi32x4u, st64, widen32, 1, 0)
#undef EXTEND

// The fused extend pair (irops_simd.inc): lanes 0-3, 8 to 32 bits
#if SIMDO0
using u8x4o = u8 __attribute((vector_size(4)));    // as widen8's, -O0
using i8x4o = i8 __attribute((vector_size(4)));
static u32x4 widen8x4(u64 *a, b32 sign)
{
    u8x16 v = ld8(a);
    u8x4o x = __builtin_shufflevector(v, v, 0, 1, 2, 3);
    return sign ? (u32x4)__builtin_convertvector((i8x4o)x, i32x4)
                : __builtin_convertvector(x, u32x4);
}
#else
static u32x4 widen8x4(u64 *a, b32 sign)
{
    u8x16 v = ld8(a);
    u32x4 r = {};
    for (i32 i = 0; i < 4; i++) {
        u8 x = v[i];
        r[i] = sign ? (u32)(i8)x : x;
    }
    return r;
}
#endif

CHEAP void i32x4extendlowi8x16s(u64 *d, u64 *a) { st32(d, widen8x4(a, 1)); }
CHEAP void i32x4extendlowi8x16u(u64 *d, u64 *a) { st32(d, widen8x4(a, 0)); }

// v128.load32_zero and the pair: the 4 bytes at p widened to 32 bits
using u8x4 = u8 __attribute((vector_size(4)));
using i8x4 = i8 __attribute((vector_size(4)));

CHEAP void v128load8x4s(u64 *d, u8 *p)
{
    i8x4 v;
    __builtin_memcpy(&v, p, 4);
    st32(d, (u32x4)__builtin_convertvector(v, i32x4));
}

CHEAP void v128load8x4u(u64 *d, u8 *p)
{
    u8x4 v;
    __builtin_memcpy(&v, p, 4);
    st32(d, __builtin_convertvector(v, u32x4));
}

// Extended multiplies: the widened halves multiply exactly in the
// wider unsigned lanes, which wrap where a signed product would not
// fit, giving its two's complement bits
static void extmul8(u64 *d, u64 *a, u64 *b, i32 h, b32 sign)
{
    st16(d, widen8(a, h, sign) * widen8(b, h, sign));
}

static void extmul16(u64 *d, u64 *a, u64 *b, i32 h, b32 sign)
{
    st32(d, widen16(a, h, sign) * widen16(b, h, sign));
}

static void extmul32(u64 *d, u64 *a, u64 *b, i32 h, b32 sign)
{
    st64(d, widen32(a, h, sign) * widen32(b, h, sign));
}

#define EXTMUL(name, extmul, h, s) \
    OUTLINE void name(u64 *d, u64 *a, u64 *b) { extmul(d, a, b, h, s); }
EXTMUL(i16x8extmullowi8x16s,  extmul8,  0, 1)
EXTMUL(i16x8extmulhighi8x16s, extmul8,  1, 1)
EXTMUL(i16x8extmullowi8x16u,  extmul8,  0, 0)
EXTMUL(i16x8extmulhighi8x16u, extmul8,  1, 0)
EXTMUL(i32x4extmullowi16x8s,  extmul16, 0, 1)
EXTMUL(i32x4extmulhighi16x8s, extmul16, 1, 1)
EXTMUL(i32x4extmullowi16x8u,  extmul16, 0, 0)
EXTMUL(i32x4extmulhighi16x8u, extmul16, 1, 0)
EXTMUL(i64x2extmullowi32x4s,  extmul32, 0, 1)
EXTMUL(i64x2extmulhighi32x4s, extmul32, 1, 1)
EXTMUL(i64x2extmullowi32x4u,  extmul32, 0, 0)
EXTMUL(i64x2extmulhighi32x4u, extmul32, 1, 0)
#undef EXTMUL

static void extadd8(u64 *d, u64 *a, b32 sign)
{
    u8x16 v = ld8(a);
    u16x8 r = {};
    for (i32 i = 0; i < 8; i++) {
        u8 x = v[2*i];
        u8 y = v[2*i+1];
        r[i] = sign ? (u16)((i8)x + (i8)y) : (u16)(x + y);
    }
    st16(d, r);
}

static void extadd16(u64 *d, u64 *a, b32 sign)
{
    u16x8 v = ld16(a);
    u32x4 r = {};
    for (i32 i = 0; i < 4; i++) {
        u16 x = v[2*i];
        u16 y = v[2*i+1];
        r[i] = sign ? (u32)((i16)x + (i16)y) : (u32)x + y;
    }
    st32(d, r);
}

OUTLINE void i16x8extaddpairwisei8x16s(u64 *d, u64 *a) { extadd8(d, a, 1); }
OUTLINE void i16x8extaddpairwisei8x16u(u64 *d, u64 *a) { extadd8(d, a, 0); }
OUTLINE void i32x4extaddpairwisei16x8s(u64 *d, u64 *a) { extadd16(d, a, 1); }
OUTLINE void i32x4extaddpairwisei16x8u(u64 *d, u64 *a) { extadd16(d, a, 0); }


// Float lane arithmetic

OUTLINE void f32x4abs(u64 *d, u64 *a) { st32(d, ld32(a) & (u32)F32ABS); }
OUTLINE void f32x4neg(u64 *d, u64 *a) { st32(d, ld32(a) ^ (u32)F32SIGN); }
OUTLINE void f64x2abs(u64 *d, u64 *a) { st64(d, ld64(a) & (u64)F64ABS); }
OUTLINE void f64x2neg(u64 *d, u64 *a) { st64(d, ld64(a) ^ (u64)F64SIGN); }

// add and mul with a's NaN when both operands are NaNs, as the scalar
// FOP (numeric.cpp, §7.8): compilers treat a vector add or multiply as
// commutative, and GCC at -O0 on x86-64 put b first, which the hardware
// returns. VFOP(r, op, w, x, y) sets r = x op y for op add or mul, w-bit
// lanes: one asm instruction on AArch64 and x86 SSE2, the order fixed,
// so h_simd.inc's -O0 forms use it too, but where AArch64 is big-endian
// (see SIMDA64) FOP for each lane, for the same NaNs; elsewhere x op y
// with y replaced by x in the lanes where x is a NaN, which either order
// then gives. Those instructions do min and max too (FMINMAX, below).
#if SIMDA64
#  define VFOP(r, op, w, x, y)                                          \
    __asm__("f" #op " %0." VFOP##w ", %1." VFOP##w ", %2." VFOP##w      \
            : "=w"(r) : "w"(x), "w"(y))
#  define VFOP32 "4s"
#  define VFOP64 "2d"
#elif defined(__aarch64__)
#  define VFOP(r, op, w, x, y)                                          \
    do {                                                                \
        __typeof__(r) vfop_y = y;                                       \
        r = x;                                                          \
        for (i32 vfop_i = 0; vfop_i < 128/w; vfop_i++) {                \
            f##w vfop_z;                                                \
            FOP(vfop_z, op, r[vfop_i], vfop_y[vfop_i]);                 \
            r[vfop_i] = vfop_z;                                         \
        }                                                               \
    } while (0)
#elif defined(__SSE2__) && defined(__AVX__)
#  define VFOP(r, op, w, x, y)                                          \
    __asm__("v" #op VFOP##w " {%2, %1, %0|%0, %1, %2}"                  \
            : "=x"(r) : "x"(x), "x"(y))
#  define VFOP32 "ps"
#  define VFOP64 "pd"
#  define VFOPV  "v"
#elif defined(__SSE2__)
#  define VFOP(r, op, w, x, y)                                          \
    __asm__(#op VFOP##w " {%2, %0|%0, %2}" : "=x"(r) : "0"(x), "x"(y))
#  define VFOP32 "ps"
#  define VFOP64 "pd"
#  define VFOPV  ""
#else
#  define VFOP(r, op, w, x, y)                                          \
    do {                                                                \
        __typeof__(x) vfop_x = x;                                       \
        r = VFOP_##op(vfop_x, vfop_x!=vfop_x ? vfop_x : (y));           \
    } while (0)
#  define VFOP_add(x, y) ((x) + (y))
#  define VFOP_mul(x, y) ((x) * (y))
#endif

CHEAP void f64x2add(u64 *d, u64 *a, u64 *b)
{
    f64x2 r;
    VFOP(r, add, 64, ldf64(a), ldf64(b));
    stf64(d, r);
}

CHEAP void f64x2sub(u64 *d, u64 *a, u64 *b) { stf64(d, ldf64(a) - ldf64(b)); }

CHEAP void f64x2mul(u64 *d, u64 *a, u64 *b)
{
    f64x2 r;
    VFOP(r, mul, 64, ldf64(a), ldf64(b));
    stf64(d, r);
}

OUTLINE void f64x2div(u64 *d, u64 *a, u64 *b) { stf64(d, ldf64(a) / ldf64(b)); }

#define FARITH32(attr, name, f, op)                     \
    attr void name(u64 *d, u64 *a, u64 *b)              \
    {                                                   \
        if (F32LANES) {                                 \
            zip32(d, a, b, l##f);                       \
        } else {                                        \
            stf32(d, ldf32(a) op ldf32(b));             \
        }                                               \
    }
#define FPIN32(name, f, op)                             \
    CHEAP void name(u64 *d, u64 *a, u64 *b)             \
    {                                                   \
        if (F32LANES) {                                 \
            zip32(d, a, b, l##f);                       \
        } else {                                        \
            f32x4 r;                                    \
            VFOP(r, op, 32, ldf32(a), ldf32(b));        \
            stf32(d, r);                                \
        }                                               \
    }
FPIN32(f32x4add, f32add, add)
FARITH32(CHEAP,   f32x4sub, f32sub, -)
FPIN32(f32x4mul, f32mul, mul)
FARITH32(OUTLINE, f32x4div, f32div, /)
#undef FPIN32
#undef FARITH32

OUTLINE void f32x4sqrt(u64 *d, u64 *a)    { map32(d, a, f32sqrt);    }
OUTLINE void f64x2sqrt(u64 *d, u64 *a)    { map64(d, a, f64sqrt);    }
OUTLINE void canonf32x4(u64 *d, u64 *a)   { map32(d, a, f32canon);   }
OUTLINE void canonf64x2(u64 *d, u64 *a)   { map64(d, a, f64canon);   }

// FMAP defines the helper that applies a scalar one, f, to every lane: by
// a64, an AArch64 instruction with the same results, or a lane at a time.
// FROUND does so for rounding, which SSE4.1 has as well (mode is 8, for
// no inexact exception, plus the direction). In asm, because a compiler's
// own floor may return a signaling NaN as it is: these quiet it, and
// don't look at the rounding mode, as numeric.cpp's code does.
#if SIMDA64
#  define FMAP(name, w, v, f, a64)                                      \
    OUTLINE void name(u64 *d, u64 *a)                                   \
    {                                                                   \
        v r;                                                            \
        __asm__(a64 " %0." VFOP##w ", %1." VFOP##w                      \
                : "=w"(r) : "w"(ld##w(a)));                             \
        st##w(d, r);                                                    \
    }
#else
#  define FMAP(name, w, v, f, a64)                                      \
    OUTLINE void name(u64 *d, u64 *a) { map##w(d, a, f); }
#endif
#if defined(__SSE4_1__)
#  define FROUND(name, w, v, f, a64, mode)                              \
    OUTLINE void name(u64 *d, u64 *a)                                   \
    {                                                                   \
        v r;                                                            \
        __asm__(VFOPV "round" VFOP##w                                   \
                " {$" mode ", %1, %0|%0, %1, " mode "}"                 \
                : "=x"(r) : "x"(ld##w(a)));                             \
        st##w(d, r);                                                    \
    }
#else
#  define FROUND(name, w, v, f, a64, mode)  FMAP(name, w, v, f, a64)
#endif
FROUND(f32x4ceil,    32, u32x4, f32ceil,    "frintp", "10")
FROUND(f32x4floor,   32, u32x4, f32floor,   "frintm", "9")
FROUND(f32x4trunc,   32, u32x4, f32trunc,   "frintz", "11")
FROUND(f32x4nearest, 32, u32x4, f32nearest, "frintn", "8")
FROUND(f64x2ceil,    64, u64x2, f64ceil,    "frintp", "10")
FROUND(f64x2floor,   64, u64x2, f64floor,   "frintm", "9")
FROUND(f64x2trunc,   64, u64x2, f64trunc,   "frintz", "11")
FROUND(f64x2nearest, 64, u64x2, f64nearest, "frintn", "8")
#undef FROUND
#undef VFOPV

// min and max. AArch64 has them: a NaN gives what add does, and -0 is
// less than 0. x86's give y unless x is less (or greater), so both ways
// round they differ only for ±0, whose bits combine to the right one, and
// for a NaN, which gives the sum instead, as in numeric.cpp. (No float
// vector goes through a function or ?: here, where clang's
// -fno-honor-nans would let it lose a NaN.) Elsewhere a lane at a time,
// by f: VFOP is a vector add there, which on AArch32 may return another
// of two NaNs than FOP.
#if SIMDA64
#  define FMINMAX(name, w, v, op, bits, f)                              \
    OUTLINE void name(u64 *d, u64 *a, u64 *b)                           \
    {                                                                   \
        u8x16 r;                                                        \
        VFOP(r, op, w, ld8(a), ld8(b));                                 \
        st8(d, r);                                                      \
    }
#elif defined(__SSE2__)
#  define FMINMAX(name, w, v, op, bits, f)                              \
    OUTLINE void name(u64 *d, u64 *a, u64 *b)                           \
    {                                                                   \
        v x = (v)ld##w(a);                                              \
        v y = (v)ld##w(b);                                              \
        v r, t, sum;                                                    \
        VFOP(r, op, w, x, y);                                           \
        VFOP(t, op, w, y, x);                                           \
        VFOP(sum, add, w, x, y);                                        \
        u8x16 nan = (u8x16)((x != x) | (y != y));                       \
        st8(d, bsel(nan, (u8x16)sum, (u8x16)r bits (u8x16)t));          \
    }
#else
#  define FMINMAX(name, w, v, op, bits, f)                              \
    OUTLINE void name(u64 *d, u64 *a, u64 *b) { zip##w(d, a, b, f); }
#endif
FMINMAX(f32x4min, 32, f32x4, min, |, F32LANES ? lf32min : f32min)
FMINMAX(f32x4max, 32, f32x4, max, &, F32LANES ? lf32max : f32max)
FMINMAX(f64x2min, 64, f64x2, min, |, f64min)
FMINMAX(f64x2max, 64, f64x2, max, &, f64max)
#undef FMINMAX

// pmin is b < a ? b : a, pmax a < b ? b : a: a NaN compares false, so
// the result is then a, bit for bit
OUTLINE void f32x4pmin(u64 *d, u64 *a, u64 *b)
{
    u32x4 x = ld32(a);
    u32x4 y = ld32(b);
    if (F32LANES) {
        for (i32 i = 0; i < 4; i++) {
            x[i] = lf32lt(y[i], x[i]) ? y[i] : x[i];
        }
        st32(d, x);
        return;
    }
    u8x16 m = (u8x16)((f32x4)y < (f32x4)x);
    st32(d, (u32x4)bsel(m, (u8x16)y, (u8x16)x));
}

OUTLINE void f32x4pmax(u64 *d, u64 *a, u64 *b)
{
    u32x4 x = ld32(a);
    u32x4 y = ld32(b);
    if (F32LANES) {
        for (i32 i = 0; i < 4; i++) {
            x[i] = lf32lt(x[i], y[i]) ? y[i] : x[i];
        }
        st32(d, x);
        return;
    }
    u8x16 m = (u8x16)((f32x4)x < (f32x4)y);
    st32(d, (u32x4)bsel(m, (u8x16)y, (u8x16)x));
}

OUTLINE void f64x2pmin(u64 *d, u64 *a, u64 *b)
{
    u64x2 x = ld64(a);
    u64x2 y = ld64(b);
    u8x16 m = (u8x16)((f64x2)y < (f64x2)x);
    st64(d, (u64x2)bsel(m, (u8x16)y, (u8x16)x));
}

OUTLINE void f64x2pmax(u64 *d, u64 *a, u64 *b)
{
    u64x2 x = ld64(a);
    u64x2 y = ld64(b);
    u8x16 m = (u8x16)((f64x2)x < (f64x2)y);
    st64(d, (u64x2)bsel(m, (u8x16)y, (u8x16)x));
}


// Conversions, each lane by its scalar instruction's helper or (FMAP) to
// the same result: the truncations clamp on the bits before converting,
// NaN gives 0

[[maybe_unused]] static u32 f32tos32(u32 x)
{
    return (u32)f32truncsat(x, CV_S32);
}

[[maybe_unused]] static u32 f32tou32(u32 x)
{
    return (u32)f32truncsat(x, CV_U32);
}

FMAP(i32x4truncsatf32x4s, 32, u32x4, f32tos32, "fcvtzs")
FMAP(i32x4truncsatf32x4u, 32, u32x4, f32tou32, "fcvtzu")
#undef FMAP

OUTLINE void f32x4converti32x4s(u64 *d, u64 *a) { map32(d, a, f32convs32); }
OUTLINE void f32x4converti32x4u(u64 *d, u64 *a) { map32(d, a, f32convu32); }

// The two f64 lanes into lanes 0 and 1, zeros above
OUTLINE void i32x4truncsatf64x2szero(u64 *d, u64 *a)
{
    u64x2 v = ld64(a);
    u32x4 r = {};
    r[0] = (u32)f64truncsat(v[0], CV_S32);
    r[1] = (u32)f64truncsat(v[1], CV_S32);
    st32(d, r);
}

OUTLINE void i32x4truncsatf64x2uzero(u64 *d, u64 *a)
{
    u64x2 v = ld64(a);
    u32x4 r = {};
    r[0] = (u32)f64truncsat(v[0], CV_U32);
    r[1] = (u32)f64truncsat(v[1], CV_U32);
    st32(d, r);
}

OUTLINE void f32x4demotef64x2zero(u64 *d, u64 *a)
{
    u64x2 v = ld64(a);
    u32x4 r = {};
    r[0] = f32demote(v[0]);
    r[1] = f32demote(v[1]);
    st32(d, r);
}

// Lanes 0 and 1 widened to the two f64 lanes
OUTLINE void f64x2convertlowi32x4s(u64 *d, u64 *a)
{
    u32x4 v = ld32(a);
    u64x2 r = {f64convs32(v[0]), f64convs32(v[1])};
    st64(d, r);
}

OUTLINE void f64x2convertlowi32x4u(u64 *d, u64 *a)
{
    u32x4 v = ld32(a);
    u64x2 r = {f64convu32(v[0]), f64convu32(v[1])};
    st64(d, r);
}

OUTLINE void f64x2promotelowf32x4(u64 *d, u64 *a)
{
    u32x4 v = ld32(a);
    u64x2 r = {f64promote(v[0]), f64promote(v[1])};
    st64(d, r);
}

#if !defined(__clang__)
#  pragma GCC diagnostic pop
#endif
#if defined(__clang__) && defined(__ALTIVEC__)
#  pragma clang diagnostic pop
#endif

#undef OUTLINE
#if SIMDO0
#  pragma GCC diagnostic pop
#  undef sat8s
#  undef sat8u
#  undef sat16u
#  undef sat16s
#  undef SIMDLD
#  undef SIMDST
#  undef ld8
#  undef ld16
#  undef ld32
#  undef ld64
#  undef st8
#  undef st16
#  undef st32
#  undef st64
#  undef ldf32
#  undef ldf64
#  undef stf32
#  undef stf64
#endif
#undef SIMDO0
