// h_simd.inc: v128 handlers; one line each, bodies in simd.cpp
//
// Included by run() in interp.cpp. Handlers use run()'s registers, its
// scratch variables and its macros only, and follow §7.7: each calls
// one simd.cpp helper with slot pointers (§7.9), which reads every
// operand before writing the destination, so run() keeps no v128 in its
// own frame at any optimization level (simd.cpp's CHEAP helpers inline
// only where a v128 fits a register, and VINLINE's -O0 macros, below,
// only on hosts where it does). A v128 operand is two slots from
// its field; VD, VA, VB and VC point at them, and in SWASHM_TEST builds
// check the second slot against the frame, which covers the first.
// Scalar operands and results go through OA, OB and OD as everywhere:
// lane extracts write a zero-extended 64-bit slot (I12).
//
// Memory ops form the effective address as h_mem.inc does (§6.8): the
// u32 address plus the u32 offset in u64, which cannot overflow, checked
// against memsize for the access's width before any pointer is formed.
// DAI and SAI ops take the offset from ri.i, LANEMEM ops from cell 2's
// w.lo; a lane op's width is its lane's, an extending load reads 8
// bytes. Lane indexes (r.c) and shuffle indexes (cells 2-3) arrive
// unchecked, as their formats say, and the helpers mask them. Owner: M3
// simd.
//
// This is free and unencumbered software released into the public domain.

#define VD  (&SLOT(ip[1].r.d + 1) - 1)
#define VA  (&SLOT(ip[1].r.a + 1) - 1)
#define VB  (&SLOT(ip[1].r.b + 1) - 1)
#define VC  (&SLOT(ip[1].r.c + 1) - 1)
#define VK  (&ip[2].k)                  // a K op's constant b

// t0 = the effective address of an n-byte access; trap if out of bounds.
// In 64-bit -O0 builds the check comes first, as for MEMADDR (h_mem.inc).
#if O0INLINE
#  define VMEM(n)                                                           \
    if (memout((u64)(u32)OA + (u32)ip[1].ri.i, n, memsize))                 \
        TRAP(SWASHM_TRAP_MEMORY);                                           \
    t0 = (u64)(u32)OA + (u32)ip[1].ri.i
#  define VMEMA(n)                                                          \
    if (memout((u64)(u32)(OA + (u32)ip[1].ri.i), n, memsize))              \
        TRAP(SWASHM_TRAP_MEMORY);                                           \
    t0 = (u32)(OA + (u32)ip[1].ri.i)
#  define VLANE(n)                                                          \
    if (memout((u64)(u32)OA + ip[2].w.lo, n, memsize))                      \
        TRAP(SWASHM_TRAP_MEMORY);                                           \
    t0 = (u64)(u32)OA + ip[2].w.lo
#else
#  define VMEM(n)                                                           \
    t0 = (u32)OA;                                                           \
    t1 = (u32)ip[1].ri.i;                                                   \
    t0 += t1;                                                               \
    if (memout(t0, n, memsize)) TRAP(SWASHM_TRAP_MEMORY)
#  define VMEMA(n)                                                          \
    t0 = (u32)(OA + (u32)ip[1].ri.i);                                       \
    if (memout(t0, n, memsize)) TRAP(SWASHM_TRAP_MEMORY)
#  define VLANE(n)                                                          \
    t0 = (u32)OA;                                                           \
    t1 = ip[2].w.lo;                                                        \
    t0 += t1;                                                               \
    if (memout(t0, n, memsize)) TRAP(SWASHM_TRAP_MEMORY)
#endif

// -O0 (§7.7, §10.2). Each helper call above costs the simd kernel more
// than its vector work: the call, the helper's frame, its arguments
// spilled and reloaded, the v128 copied in and out of locals. So in
// 64-bit -O0 builds on little-endian x86-64 and AArch64, where a v128
// is a register, VINLINE, macros of the hot helpers' names stand in for
// them here, each one statement over the slots and memory with no
// locals: an unaligned may_alias vector lvalue per operand (V8 to VF64),
// the same lane arithmetic as simd.cpp's, the destination written last
// (rule 3). AArch64 has instructions for some of them: tbl and tbx, min,
// max, rounding and truncation, as in simd.cpp, and saturation. Those are
// asm, whose output is the destination itself. The other helpers stay
// calls, and optimized builds never see any of this.
#if O0INLINE && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__ && \
    (defined(__x86_64__) || defined(__aarch64__))
#  define VINLINE 1
#  define VTYPE(t, s) t __attribute((vector_size(s), aligned(1), may_alias))
    typedef VTYPE(u8,  16) V8;
    typedef VTYPE(i8,  16) VI8;
    typedef VTYPE(u16, 16) V16;
    typedef VTYPE(i16, 16) VI16;
    typedef VTYPE(u32, 16) V32;
    typedef VTYPE(i32, 16) VI32;
    typedef VTYPE(u64, 16) V64;
    typedef VTYPE(i64, 16) VI64;
    typedef VTYPE(f32, 16) VF32;
    typedef VTYPE(f64, 16) VF64;
    typedef VTYPE(u8,  8)  V8x8;    // the narrow sources of the widenings
    typedef VTYPE(i8,  8)  VI8x8;
    typedef VTYPE(u16, 8)  V16x4;
    typedef VTYPE(i16, 8)  VI16x4;
    typedef VTYPE(u32, 8)  V32x2;
    typedef VTYPE(i32, 8)  VI32x2;
    typedef VTYPE(u8,  4)  V8x4;
    typedef VTYPE(i8,  4)  VI8x4;
#  undef VTYPE
#  define VV(T, p)    (*(T *)(p))
#  define VSET(T, d, e) (void)(VV(T, d) = (e))
#  define VCVT(e, T)  __builtin_convertvector(e, T)
#  define VLO8(T, a)  __builtin_shufflevector(VV(T, a), VV(T, a),           \
                                              0, 1, 2, 3, 4, 5, 6, 7)
#  define VHI8(T, a)  __builtin_shufflevector(VV(T, a), VV(T, a),           \
                                              8, 9, 10, 11, 12, 13, 14, 15)
#  define VLO4(T, a)  __builtin_shufflevector(VV(T, a), VV(T, a), 0, 1, 2, 3)
#  define VHI4(T, a)  __builtin_shufflevector(VV(T, a), VV(T, a), 4, 5, 6, 7)
#  define VSAT8U(a)   VCVT((VV(VI16, a) & ~(VV(VI16, a) >> 15)) |          \
                           (VV(VI16, a) > 255), V8x8)
// Memory
#  define v128load(d, p)        VSET(V8, d, VV(V8, p))
#  define v128store(p, v)       VSET(V8, p, VV(V8, v))
#  define v128load8x8s(d, p)    VSET(V16, d, (V16)VCVT(VV(VI8x8, p), VI16))
#  define v128load8x8u(d, p)    VSET(V16, d, VCVT(VV(V8x8, p), V16))
#  define v128load16x4s(d, p)   VSET(V32, d, (V32)VCVT(VV(VI16x4, p), VI32))
#  define v128load16x4u(d, p)   VSET(V32, d, VCVT(VV(V16x4, p), V32))
#  define v128load32x2s(d, p)   VSET(V64, d, (V64)VCVT(VV(VI32x2, p), VI64))
#  define v128load32x2u(d, p)   VSET(V64, d, VCVT(VV(V32x2, p), V64))
#  define v128load8x4s(d, p)    VSET(V32, d, (V32)VCVT(VV(VI8x4, p), VI32))
#  define v128load8x4u(d, p)    VSET(V32, d, VCVT(VV(V8x4, p), V32))
#  define v128load8splat(d, p)  VSET(V8,  d, (V8){}  + *(p))
#  define v128load16splat(d, p) VSET(V16, d, (V16){} + *(U16u *)(p))
#  define v128load32splat(d, p) VSET(V32, d, (V32){} + *(U32u *)(p))
#  define v128load64splat(d, p) VSET(V64, d, (V64){} + *(U64u *)(p))
#  define v128load32zero(d, p)  VSET(V32, d, ((V32){*(U32u *)(p)}))
#  define v128load64zero(d, p)  VSET(V64, d, ((V64){*(U64u *)(p)}))
#  define v128store8lane(p, v, k)  (void)(*(p) = ((u8 *)(v))[(k) & 15])
#  define v128store16lane(p, v, k) (void)(*(U16u *)(p) = ((U16u *)(v))[(k) & 7])
#  define v128store32lane(p, v, k) (void)(*(U32u *)(p) = ((U32u *)(v))[(k) & 3])
#  define v128store64lane(p, v, k) (void)(*(U64u *)(p) = ((U64u *)(v))[(k) & 1])
// Shuffles and splats
#  if defined(__aarch64__)
#    define i8x16shuffle(d, a, b, idx)                                      \
        __asm__ ("tbl %0.16b, {%1.16b}, %3.16b\n\t"                         \
                 "tbx %0.16b, {%2.16b}, %4.16b"                             \
                 : "=&w"(VV(V8, d))                                         \
                 : "w"(VV(V8, a)), "w"(VV(V8, b)),                          \
                   "w"(VV(V8, idx) & 31), "w"((VV(V8, idx) & 31) - 16))
#    define i8x16swizzle(d, a, b)                                           \
        __asm__ ("tbl %0.16b, {%1.16b}, %2.16b"                             \
                 : "=w"(VV(V8, d)) : "w"(VV(V8, a)), "w"(VV(V8, b)))
#  endif
#  define i8x16splat(d, x)      VSET(V8,  d, (V8){}  + (u8)(x))
#  define i16x8splat(d, x)      VSET(V16, d, (V16){} + (u16)(x))
#  define i32x4splat(d, x)      VSET(V32, d, (V32){} + (u32)(x))
#  define i64x2splat(d, x)      VSET(V64, d, (V64){} + (u64)(x))
#  define VLANE32(k)            (V32)((V32){0, 1, 2, 3} == (u32)((k) & 3))
#  define i32x4replacelane(d, a, x, k)                                      \
    VSET(V32, d, (VV(V32, a) & ~VLANE32(k)) | ((u32)(x) & VLANE32(k)))
// Bitwise
#  define v128not(d, a)         VSET(V8, d, ~VV(V8, a))
#  define v128and(d, a, b)      VSET(V8, d, VV(V8, a) & VV(V8, b))
#  define v128andnot(d, a, b)   VSET(V8, d, VV(V8, a) & ~VV(V8, b))
#  define v128or(d, a, b)       VSET(V8, d, VV(V8, a) | VV(V8, b))
#  define v128xor(d, a, b)      VSET(V8, d, VV(V8, a) ^ VV(V8, b))
// Integer lanes: unsigned arithmetic, signed views by cast, counts masked
#  define i8x16add(d, a, b)     VSET(V8,  d, VV(V8,  a) + VV(V8,  b))
#  define i8x16sub(d, a, b)     VSET(V8,  d, VV(V8,  a) - VV(V8,  b))
#  define i16x8add(d, a, b)     VSET(V16, d, VV(V16, a) + VV(V16, b))
#  define i16x8sub(d, a, b)     VSET(V16, d, VV(V16, a) - VV(V16, b))
#  define i16x8mul(d, a, b)     VSET(V16, d, VV(V16, a) * VV(V16, b))
#  define i32x4add(d, a, b)     VSET(V32, d, VV(V32, a) + VV(V32, b))
#  define i32x4sub(d, a, b)     VSET(V32, d, VV(V32, a) - VV(V32, b))
#  define i32x4mul(d, a, b)     VSET(V32, d, VV(V32, a) * VV(V32, b))
#  define i64x2add(d, a, b)     VSET(V64, d, VV(V64, a) + VV(V64, b))
#  define i64x2sub(d, a, b)     VSET(V64, d, VV(V64, a) - VV(V64, b))
#  define i16x8abs(d, a)        VSET(V16, d, (VV(V16, a) ^                  \
                                    (V16)(VV(VI16, a) >> 15)) -             \
                                    (V16)(VV(VI16, a) >> 15))
#  define i32x4abs(d, a)        VSET(V32, d, (VV(V32, a) ^                  \
                                    (V32)(VV(VI32, a) >> 31)) -             \
                                    (V32)(VV(VI32, a) >> 31))
#  define i8x16shl(d, a, n)     VSET(V8,  d, VV(V8,  a) << (i32)((n) & 7))
#  define i8x16shru(d, a, n)    VSET(V8,  d, VV(V8,  a) >> (i32)((n) & 7))
#  define i8x16shrs(d, a, n)    VSET(V8,  d, (V8)(VV(VI8, a) >>             \
                                                  (i32)((n) & 7)))
#  define i16x8shl(d, a, n)     VSET(V16, d, VV(V16, a) << (i32)((n) & 15))
#  define i16x8shru(d, a, n)    VSET(V16, d, VV(V16, a) >> (i32)((n) & 15))
#  define i16x8shrs(d, a, n)    VSET(V16, d, (V16)(VV(VI16, a) >>           \
                                                   (i32)((n) & 15)))
#  define i32x4shl(d, a, n)     VSET(V32, d, VV(V32, a) << (i32)((n) & 31))
#  define i32x4shru(d, a, n)    VSET(V32, d, VV(V32, a) >> (i32)((n) & 31))
#  define i32x4shrs(d, a, n)    VSET(V32, d, (V32)(VV(VI32, a) >>           \
                                                   (i32)((n) & 31)))
#  define i64x2shl(d, a, n)     VSET(V64, d, VV(V64, a) << (i32)((n) & 63))
#  define i64x2shru(d, a, n)    VSET(V64, d, VV(V64, a) >> (i32)((n) & 63))
// Narrowing: each operand's negative lanes to 0 by their spread sign,
// lanes past 255 to all ones by their compare's mask, truncated (VSAT8U),
// then a's lanes and b's. Not one 32-byte vector of both: mingw GCC
// spilled its temporaries, 624 B more frame.
#  define i8x16narrowi16x8u(d, a, b)                                        \
    VSET(V8, d, __builtin_shufflevector(VSAT8U(a), VSAT8U(b),               \
                                        0, 1, 2, 3, 4, 5, 6, 7,             \
                                        8, 9, 10, 11, 12, 13, 14, 15))
// Widening: half a shape's lanes, converted
#  define i16x8extendlowi8x16s(d, a)  VSET(V16, d, (V16)VCVT(VLO8(VI8, a), VI16))
#  define i16x8extendhighi8x16s(d, a) VSET(V16, d, (V16)VCVT(VHI8(VI8, a), VI16))
#  define i16x8extendlowi8x16u(d, a)  VSET(V16, d, VCVT(VLO8(V8, a), V16))
#  define i16x8extendhighi8x16u(d, a) VSET(V16, d, VCVT(VHI8(V8, a), V16))
#  define i32x4extendlowi16x8s(d, a)  VSET(V32, d, (V32)VCVT(VLO4(VI16, a), VI32))
#  define i32x4extendhighi16x8s(d, a) VSET(V32, d, (V32)VCVT(VHI4(VI16, a), VI32))
#  define i32x4extendlowi16x8u(d, a)  VSET(V32, d, VCVT(VLO4(V16, a), V32))
#  define i32x4extendhighi16x8u(d, a) VSET(V32, d, VCVT(VHI4(V16, a), V32))
#  define i32x4extendlowi8x16s(d, a)  VSET(V32, d, (V32)VCVT(VLO4(VI8, a), VI32))
#  define i32x4extendlowi8x16u(d, a)  VSET(V32, d, VCVT(VLO4(V8, a), V32))
// Float lanes: one IEEE vector operation, as simd.cpp's CHEAP helpers
// (F32LANES is 0 on these hosts), add and mul through its VFOP, one asm
// instruction with a first, so a's NaN wins as at -O2 (§7.8)
#  define f32x4add(d, a, b)     VFOP(VV(VF32, d), add, 32,                 \
                                     VV(VF32, a), VV(VF32, b))
#  define f32x4sub(d, a, b)     VSET(VF32, d, VV(VF32, a) - VV(VF32, b))
#  define f32x4mul(d, a, b)     VFOP(VV(VF32, d), mul, 32,                 \
                                     VV(VF32, a), VV(VF32, b))
#  define f64x2add(d, a, b)     VFOP(VV(VF64, d), add, 64,                 \
                                     VV(VF64, a), VV(VF64, b))
#  define f64x2sub(d, a, b)     VSET(VF64, d, VV(VF64, a) - VV(VF64, b))
#  define f64x2mul(d, a, b)     VFOP(VV(VF64, d), mul, 64,                 \
                                     VV(VF64, a), VV(VF64, b))
// One AArch64 instruction each, two for narrowing, for the bits that the
// helpers give
#  if defined(__aarch64__)
#    define VA64(op, w, d, a)                                               \
        __asm__ (op " %0." w ", %1." w : "=w"(VV(V8, d)) : "w"(VV(V8, a)))
#    define VA64B(op, w, d, a, b)                                           \
        __asm__ (op " %0." w ", %1." w ", %2." w                            \
                 : "=w"(VV(V8, d)) : "w"(VV(V8, a)), "w"(VV(V8, b)))
#    define i8x16addsats(d, a, b)     VA64B("sqadd", "16b", d, a, b)
#    define i8x16subsats(d, a, b)     VA64B("sqsub", "16b", d, a, b)
#    define f32x4min(d, a, b)         VA64B("fmin", "4s", d, a, b)
#    define f32x4max(d, a, b)         VA64B("fmax", "4s", d, a, b)
#    define f32x4floor(d, a)          VA64("frintm", "4s", d, a)
#    define f32x4nearest(d, a)        VA64("frintn", "4s", d, a)
#    define i32x4truncsatf32x4s(d, a) VA64("fcvtzs", "4s", d, a)
#    define i16x8narrowi32x4s(d, a, b)                                      \
        __asm__ ("sqxtn %0.4h, %1.4s\n\t"                                   \
                 "sqxtn2 %0.8h, %2.4s"                                      \
                 : "=&w"(VV(V8, d)) : "w"(VV(V8, a)), "w"(VV(V8, b)))
#  endif
#else
#  define VINLINE 0
#endif

L_V128LOAD:
    VMEM(16);
    v128load(VD, mem + (uptr)t0);
    NEXT(2);
L_V128LOAD8X8S:
    VMEM(8);
    v128load8x8s(VD, mem + (uptr)t0);
    NEXT(2);
L_V128LOAD8X8U:
    VMEM(8);
    v128load8x8u(VD, mem + (uptr)t0);
    NEXT(2);
L_V128LOAD16X4S:
    VMEM(8);
    v128load16x4s(VD, mem + (uptr)t0);
    NEXT(2);
L_V128LOAD16X4U:
    VMEM(8);
    v128load16x4u(VD, mem + (uptr)t0);
    NEXT(2);
L_V128LOAD32X2S:
    VMEM(8);
    v128load32x2s(VD, mem + (uptr)t0);
    NEXT(2);
L_V128LOAD32X2U:
    VMEM(8);
    v128load32x2u(VD, mem + (uptr)t0);
    NEXT(2);
L_V128LOAD8SPLAT:
    VMEM(1);
    v128load8splat(VD, mem + (uptr)t0);
    NEXT(2);
L_V128LOAD16SPLAT:
    VMEM(2);
    v128load16splat(VD, mem + (uptr)t0);
    NEXT(2);
L_V128LOAD32SPLAT:
    VMEM(4);
    v128load32splat(VD, mem + (uptr)t0);
    NEXT(2);
L_V128LOAD64SPLAT:
    VMEM(8);
    v128load64splat(VD, mem + (uptr)t0);
    NEXT(2);
L_V128STORE:
    VMEM(16);
    v128store(mem + (uptr)t0, VD);
    NEXT(2);
L_I8X16SHUFFLE:               i8x16shuffle(VD, VA, VB, (u8 *)(ip + 2)); NEXT(4);
L_I8X16SWIZZLE:               i8x16swizzle(VD, VA, VB);              NEXT(2);
L_I8X16SPLAT:                 i8x16splat(VD, OA);                    NEXT(2);
L_I16X8SPLAT:                 i16x8splat(VD, OA);                    NEXT(2);
L_I32X4SPLAT:                 i32x4splat(VD, OA);                    NEXT(2);
L_I64X2SPLAT:                 i64x2splat(VD, OA);                    NEXT(2);
L_I8X16EXTRACTLANES:          OD = i8x16extractlanes(VA, ip[1].r.c); NEXT(2);
L_I8X16EXTRACTLANEU:          OD = i8x16extractlaneu(VA, ip[1].r.c); NEXT(2);
L_I8X16REPLACELANE:           i8x16replacelane(VD, VA, OB, ip[1].r.c); NEXT(2);
L_I16X8EXTRACTLANES:          OD = i16x8extractlanes(VA, ip[1].r.c); NEXT(2);
L_I16X8EXTRACTLANEU:          OD = i16x8extractlaneu(VA, ip[1].r.c); NEXT(2);
L_I16X8REPLACELANE:           i16x8replacelane(VD, VA, OB, ip[1].r.c); NEXT(2);
L_I32X4EXTRACTLANE:           OD = i32x4extractlane(VA, ip[1].r.c);  NEXT(2);
L_I32X4REPLACELANE:           i32x4replacelane(VD, VA, OB, ip[1].r.c); NEXT(2);
L_I64X2EXTRACTLANE:           OD = i64x2extractlane(VA, ip[1].r.c);  NEXT(2);
L_I64X2REPLACELANE:           i64x2replacelane(VD, VA, OB, ip[1].r.c); NEXT(2);
L_I8X16EQ:                    i8x16eq(VD, VA, VB);                   NEXT(2);
L_I8X16NE:                    i8x16ne(VD, VA, VB);                   NEXT(2);
L_I8X16LTS:                   i8x16lts(VD, VA, VB);                  NEXT(2);
L_I8X16LTU:                   i8x16ltu(VD, VA, VB);                  NEXT(2);
L_I8X16GTS:                   i8x16gts(VD, VA, VB);                  NEXT(2);
L_I8X16GTU:                   i8x16gtu(VD, VA, VB);                  NEXT(2);
L_I8X16LES:                   i8x16les(VD, VA, VB);                  NEXT(2);
L_I8X16LEU:                   i8x16leu(VD, VA, VB);                  NEXT(2);
L_I8X16GES:                   i8x16ges(VD, VA, VB);                  NEXT(2);
L_I8X16GEU:                   i8x16geu(VD, VA, VB);                  NEXT(2);
L_I16X8EQ:                    i16x8eq(VD, VA, VB);                   NEXT(2);
L_I16X8NE:                    i16x8ne(VD, VA, VB);                   NEXT(2);
L_I16X8LTS:                   i16x8lts(VD, VA, VB);                  NEXT(2);
L_I16X8LTU:                   i16x8ltu(VD, VA, VB);                  NEXT(2);
L_I16X8GTS:                   i16x8gts(VD, VA, VB);                  NEXT(2);
L_I16X8GTU:                   i16x8gtu(VD, VA, VB);                  NEXT(2);
L_I16X8LES:                   i16x8les(VD, VA, VB);                  NEXT(2);
L_I16X8LEU:                   i16x8leu(VD, VA, VB);                  NEXT(2);
L_I16X8GES:                   i16x8ges(VD, VA, VB);                  NEXT(2);
L_I16X8GEU:                   i16x8geu(VD, VA, VB);                  NEXT(2);
L_I32X4EQ:                    i32x4eq(VD, VA, VB);                   NEXT(2);
L_I32X4NE:                    i32x4ne(VD, VA, VB);                   NEXT(2);
L_I32X4LTS:                   i32x4lts(VD, VA, VB);                  NEXT(2);
L_I32X4LTU:                   i32x4ltu(VD, VA, VB);                  NEXT(2);
L_I32X4GTS:                   i32x4gts(VD, VA, VB);                  NEXT(2);
L_I32X4GTU:                   i32x4gtu(VD, VA, VB);                  NEXT(2);
L_I32X4LES:                   i32x4les(VD, VA, VB);                  NEXT(2);
L_I32X4LEU:                   i32x4leu(VD, VA, VB);                  NEXT(2);
L_I32X4GES:                   i32x4ges(VD, VA, VB);                  NEXT(2);
L_I32X4GEU:                   i32x4geu(VD, VA, VB);                  NEXT(2);
L_F32X4EQ:                    f32x4eq(VD, VA, VB);                   NEXT(2);
L_F32X4NE:                    f32x4ne(VD, VA, VB);                   NEXT(2);
L_F32X4LT:                    f32x4lt(VD, VA, VB);                   NEXT(2);
L_F32X4GT:                    f32x4gt(VD, VA, VB);                   NEXT(2);
L_F32X4LE:                    f32x4le(VD, VA, VB);                   NEXT(2);
L_F32X4GE:                    f32x4ge(VD, VA, VB);                   NEXT(2);
L_F64X2EQ:                    f64x2eq(VD, VA, VB);                   NEXT(2);
L_F64X2NE:                    f64x2ne(VD, VA, VB);                   NEXT(2);
L_F64X2LT:                    f64x2lt(VD, VA, VB);                   NEXT(2);
L_F64X2GT:                    f64x2gt(VD, VA, VB);                   NEXT(2);
L_F64X2LE:                    f64x2le(VD, VA, VB);                   NEXT(2);
L_F64X2GE:                    f64x2ge(VD, VA, VB);                   NEXT(2);
L_V128NOT:                    v128not(VD, VA);                       NEXT(2);
L_V128AND:                    v128and(VD, VA, VB);                   NEXT(2);
L_V128ANDNOT:                 v128andnot(VD, VA, VB);                NEXT(2);
L_V128OR:                     v128or(VD, VA, VB);                    NEXT(2);
L_V128XOR:                    v128xor(VD, VA, VB);                   NEXT(2);
L_V128BITSELECT:              v128bitselect(VD, VA, VB, VC);         NEXT(2);
L_V128ANYTRUE:                OD = v128anytrue(VA);                  NEXT(2);
L_V128LOAD8LANE:
    VLANE(1);
    v128load8lane(VD, VB, mem + (uptr)t0, ip[1].r.c);
    NEXT(3);
L_V128LOAD16LANE:
    VLANE(2);
    v128load16lane(VD, VB, mem + (uptr)t0, ip[1].r.c);
    NEXT(3);
L_V128LOAD32LANE:
    VLANE(4);
    v128load32lane(VD, VB, mem + (uptr)t0, ip[1].r.c);
    NEXT(3);
L_V128LOAD64LANE:
    VLANE(8);
    v128load64lane(VD, VB, mem + (uptr)t0, ip[1].r.c);
    NEXT(3);
L_V128STORE8LANE:
    VLANE(1);
    v128store8lane(mem + (uptr)t0, VB, ip[1].r.c);
    NEXT(3);
L_V128STORE16LANE:
    VLANE(2);
    v128store16lane(mem + (uptr)t0, VB, ip[1].r.c);
    NEXT(3);
L_V128STORE32LANE:
    VLANE(4);
    v128store32lane(mem + (uptr)t0, VB, ip[1].r.c);
    NEXT(3);
L_V128STORE64LANE:
    VLANE(8);
    v128store64lane(mem + (uptr)t0, VB, ip[1].r.c);
    NEXT(3);
L_V128LOAD32ZERO:
    VMEM(4);
    v128load32zero(VD, mem + (uptr)t0);
    NEXT(2);
L_V128LOAD64ZERO:
    VMEM(8);
    v128load64zero(VD, mem + (uptr)t0);
    NEXT(2);
L_F32X4DEMOTEF64X2ZERO:       f32x4demotef64x2zero(VD, VA);          NEXT(2);
L_F64X2PROMOTELOWF32X4:       f64x2promotelowf32x4(VD, VA);          NEXT(2);
L_I8X16ABS:                   i8x16abs(VD, VA);                      NEXT(2);
L_I8X16NEG:                   i8x16neg(VD, VA);                      NEXT(2);
L_I8X16POPCNT:                i8x16popcnt(VD, VA);                   NEXT(2);
L_I8X16ALLTRUE:               OD = i8x16alltrue(VA);                 NEXT(2);
L_I8X16BITMASK:               OD = i8x16bitmask(VA);                 NEXT(2);
L_I8X16NARROWI16X8S:          i8x16narrowi16x8s(VD, VA, VB);         NEXT(2);
L_I8X16NARROWI16X8U:          i8x16narrowi16x8u(VD, VA, VB);         NEXT(2);
L_F32X4CEIL:                  f32x4ceil(VD, VA);                     NEXT(2);
L_F32X4FLOOR:                 f32x4floor(VD, VA);                    NEXT(2);
L_F32X4TRUNC:                 f32x4trunc(VD, VA);                    NEXT(2);
L_F32X4NEAREST:               f32x4nearest(VD, VA);                  NEXT(2);
L_I8X16SHL:                   i8x16shl(VD, VA, OB);                  NEXT(2);
L_I8X16SHRS:                  i8x16shrs(VD, VA, OB);                 NEXT(2);
L_I8X16SHRU:                  i8x16shru(VD, VA, OB);                 NEXT(2);
L_I8X16ADD:                   i8x16add(VD, VA, VB);                  NEXT(2);
L_I8X16ADDSATS:               i8x16addsats(VD, VA, VB);              NEXT(2);
L_I8X16ADDSATU:               i8x16addsatu(VD, VA, VB);              NEXT(2);
L_I8X16SUB:                   i8x16sub(VD, VA, VB);                  NEXT(2);
L_I8X16SUBSATS:               i8x16subsats(VD, VA, VB);              NEXT(2);
L_I8X16SUBSATU:               i8x16subsatu(VD, VA, VB);              NEXT(2);
L_F64X2CEIL:                  f64x2ceil(VD, VA);                     NEXT(2);
L_F64X2FLOOR:                 f64x2floor(VD, VA);                    NEXT(2);
L_I8X16MINS:                  i8x16mins(VD, VA, VB);                 NEXT(2);
L_I8X16MINU:                  i8x16minu(VD, VA, VB);                 NEXT(2);
L_I8X16MAXS:                  i8x16maxs(VD, VA, VB);                 NEXT(2);
L_I8X16MAXU:                  i8x16maxu(VD, VA, VB);                 NEXT(2);
L_F64X2TRUNC:                 f64x2trunc(VD, VA);                    NEXT(2);
L_I8X16AVGRU:                 i8x16avgru(VD, VA, VB);                NEXT(2);
L_I16X8EXTADDPAIRWISEI8X16S:  i16x8extaddpairwisei8x16s(VD, VA);     NEXT(2);
L_I16X8EXTADDPAIRWISEI8X16U:  i16x8extaddpairwisei8x16u(VD, VA);     NEXT(2);
L_I32X4EXTADDPAIRWISEI16X8S:  i32x4extaddpairwisei16x8s(VD, VA);     NEXT(2);
L_I32X4EXTADDPAIRWISEI16X8U:  i32x4extaddpairwisei16x8u(VD, VA);     NEXT(2);
L_I16X8ABS:                   i16x8abs(VD, VA);                      NEXT(2);
L_I16X8NEG:                   i16x8neg(VD, VA);                      NEXT(2);
L_I16X8Q15MULRSATS:           i16x8q15mulrsats(VD, VA, VB);          NEXT(2);
L_I16X8ALLTRUE:               OD = i16x8alltrue(VA);                 NEXT(2);
L_I16X8BITMASK:               OD = i16x8bitmask(VA);                 NEXT(2);
L_I16X8NARROWI32X4S:          i16x8narrowi32x4s(VD, VA, VB);         NEXT(2);
L_I16X8NARROWI32X4U:          i16x8narrowi32x4u(VD, VA, VB);         NEXT(2);
L_I16X8EXTENDLOWI8X16S:       i16x8extendlowi8x16s(VD, VA);          NEXT(2);
L_I16X8EXTENDHIGHI8X16S:      i16x8extendhighi8x16s(VD, VA);         NEXT(2);
L_I16X8EXTENDLOWI8X16U:       i16x8extendlowi8x16u(VD, VA);          NEXT(2);
L_I16X8EXTENDHIGHI8X16U:      i16x8extendhighi8x16u(VD, VA);         NEXT(2);
L_I16X8SHL:                   i16x8shl(VD, VA, OB);                  NEXT(2);
L_I16X8SHRS:                  i16x8shrs(VD, VA, OB);                 NEXT(2);
L_I16X8SHRU:                  i16x8shru(VD, VA, OB);                 NEXT(2);
L_I16X8ADD:                   i16x8add(VD, VA, VB);                  NEXT(2);
L_I16X8ADDSATS:               i16x8addsats(VD, VA, VB);              NEXT(2);
L_I16X8ADDSATU:               i16x8addsatu(VD, VA, VB);              NEXT(2);
L_I16X8SUB:                   i16x8sub(VD, VA, VB);                  NEXT(2);
L_I16X8SUBSATS:               i16x8subsats(VD, VA, VB);              NEXT(2);
L_I16X8SUBSATU:               i16x8subsatu(VD, VA, VB);              NEXT(2);
L_F64X2NEAREST:               f64x2nearest(VD, VA);                  NEXT(2);
L_I16X8MUL:                   i16x8mul(VD, VA, VB);                  NEXT(2);
L_I16X8MINS:                  i16x8mins(VD, VA, VB);                 NEXT(2);
L_I16X8MINU:                  i16x8minu(VD, VA, VB);                 NEXT(2);
L_I16X8MAXS:                  i16x8maxs(VD, VA, VB);                 NEXT(2);
L_I16X8MAXU:                  i16x8maxu(VD, VA, VB);                 NEXT(2);
L_I16X8AVGRU:                 i16x8avgru(VD, VA, VB);                NEXT(2);
L_I16X8EXTMULLOWI8X16S:       i16x8extmullowi8x16s(VD, VA, VB);      NEXT(2);
L_I16X8EXTMULHIGHI8X16S:      i16x8extmulhighi8x16s(VD, VA, VB);     NEXT(2);
L_I16X8EXTMULLOWI8X16U:       i16x8extmullowi8x16u(VD, VA, VB);      NEXT(2);
L_I16X8EXTMULHIGHI8X16U:      i16x8extmulhighi8x16u(VD, VA, VB);     NEXT(2);
L_I32X4ABS:                   i32x4abs(VD, VA);                      NEXT(2);
L_I32X4NEG:                   i32x4neg(VD, VA);                      NEXT(2);
L_I32X4ALLTRUE:               OD = i32x4alltrue(VA);                 NEXT(2);
L_I32X4BITMASK:               OD = i32x4bitmask(VA);                 NEXT(2);
L_I32X4EXTENDLOWI16X8S:       i32x4extendlowi16x8s(VD, VA);          NEXT(2);
L_I32X4EXTENDHIGHI16X8S:      i32x4extendhighi16x8s(VD, VA);         NEXT(2);
L_I32X4EXTENDLOWI16X8U:       i32x4extendlowi16x8u(VD, VA);          NEXT(2);
L_I32X4EXTENDHIGHI16X8U:      i32x4extendhighi16x8u(VD, VA);         NEXT(2);
L_I32X4SHL:                   i32x4shl(VD, VA, OB);                  NEXT(2);
L_I32X4SHRS:                  i32x4shrs(VD, VA, OB);                 NEXT(2);
L_I32X4SHRU:                  i32x4shru(VD, VA, OB);                 NEXT(2);
L_I32X4ADD:                   i32x4add(VD, VA, VB);                  NEXT(2);
L_I32X4SUB:                   i32x4sub(VD, VA, VB);                  NEXT(2);
L_I32X4MUL:                   i32x4mul(VD, VA, VB);                  NEXT(2);
L_I32X4MINS:                  i32x4mins(VD, VA, VB);                 NEXT(2);
L_I32X4MINU:                  i32x4minu(VD, VA, VB);                 NEXT(2);
L_I32X4MAXS:                  i32x4maxs(VD, VA, VB);                 NEXT(2);
L_I32X4MAXU:                  i32x4maxu(VD, VA, VB);                 NEXT(2);
L_I32X4DOTI16X8S:             i32x4doti16x8s(VD, VA, VB);            NEXT(2);
L_I32X4EXTMULLOWI16X8S:       i32x4extmullowi16x8s(VD, VA, VB);      NEXT(2);
L_I32X4EXTMULHIGHI16X8S:      i32x4extmulhighi16x8s(VD, VA, VB);     NEXT(2);
L_I32X4EXTMULLOWI16X8U:       i32x4extmullowi16x8u(VD, VA, VB);      NEXT(2);
L_I32X4EXTMULHIGHI16X8U:      i32x4extmulhighi16x8u(VD, VA, VB);     NEXT(2);
L_I64X2ABS:                   i64x2abs(VD, VA);                      NEXT(2);
L_I64X2NEG:                   i64x2neg(VD, VA);                      NEXT(2);
L_I64X2ALLTRUE:               OD = i64x2alltrue(VA);                 NEXT(2);
L_I64X2BITMASK:               OD = i64x2bitmask(VA);                 NEXT(2);
L_I64X2EXTENDLOWI32X4S:       i64x2extendlowi32x4s(VD, VA);          NEXT(2);
L_I64X2EXTENDHIGHI32X4S:      i64x2extendhighi32x4s(VD, VA);         NEXT(2);
L_I64X2EXTENDLOWI32X4U:       i64x2extendlowi32x4u(VD, VA);          NEXT(2);
L_I64X2EXTENDHIGHI32X4U:      i64x2extendhighi32x4u(VD, VA);         NEXT(2);
L_I64X2SHL:                   i64x2shl(VD, VA, OB);                  NEXT(2);
L_I64X2SHRS:                  i64x2shrs(VD, VA, OB);                 NEXT(2);
L_I64X2SHRU:                  i64x2shru(VD, VA, OB);                 NEXT(2);
L_I64X2ADD:                   i64x2add(VD, VA, VB);                  NEXT(2);
L_I64X2SUB:                   i64x2sub(VD, VA, VB);                  NEXT(2);
L_I64X2MUL:                   i64x2mul(VD, VA, VB);                  NEXT(2);
L_I64X2EQ:                    i64x2eq(VD, VA, VB);                   NEXT(2);
L_I64X2NE:                    i64x2ne(VD, VA, VB);                   NEXT(2);
L_I64X2LTS:                   i64x2lts(VD, VA, VB);                  NEXT(2);
L_I64X2GTS:                   i64x2gts(VD, VA, VB);                  NEXT(2);
L_I64X2LES:                   i64x2les(VD, VA, VB);                  NEXT(2);
L_I64X2GES:                   i64x2ges(VD, VA, VB);                  NEXT(2);
L_I64X2EXTMULLOWI32X4S:       i64x2extmullowi32x4s(VD, VA, VB);      NEXT(2);
L_I64X2EXTMULHIGHI32X4S:      i64x2extmulhighi32x4s(VD, VA, VB);     NEXT(2);
L_I64X2EXTMULLOWI32X4U:       i64x2extmullowi32x4u(VD, VA, VB);      NEXT(2);
L_I64X2EXTMULHIGHI32X4U:      i64x2extmulhighi32x4u(VD, VA, VB);     NEXT(2);
L_F32X4ABS:                   f32x4abs(VD, VA);                      NEXT(2);
L_F32X4NEG:                   f32x4neg(VD, VA);                      NEXT(2);
L_F32X4SQRT:                  f32x4sqrt(VD, VA);                     NEXT(2);
L_F32X4ADD:                   f32x4add(VD, VA, VB);                  NEXT(2);
L_F32X4SUB:                   f32x4sub(VD, VA, VB);                  NEXT(2);
L_F32X4MUL:                   f32x4mul(VD, VA, VB);                  NEXT(2);
L_F32X4DIV:                   f32x4div(VD, VA, VB);                  NEXT(2);
L_F32X4MIN:                   f32x4min(VD, VA, VB);                  NEXT(2);
L_F32X4MAX:                   f32x4max(VD, VA, VB);                  NEXT(2);
L_F32X4PMIN:                  f32x4pmin(VD, VA, VB);                 NEXT(2);
L_F32X4PMAX:                  f32x4pmax(VD, VA, VB);                 NEXT(2);
L_F64X2ABS:                   f64x2abs(VD, VA);                      NEXT(2);
L_F64X2NEG:                   f64x2neg(VD, VA);                      NEXT(2);
L_F64X2SQRT:                  f64x2sqrt(VD, VA);                     NEXT(2);
L_F64X2ADD:                   f64x2add(VD, VA, VB);                  NEXT(2);
L_F64X2SUB:                   f64x2sub(VD, VA, VB);                  NEXT(2);
L_F64X2MUL:                   f64x2mul(VD, VA, VB);                  NEXT(2);
L_F64X2DIV:                   f64x2div(VD, VA, VB);                  NEXT(2);
L_F64X2MIN:                   f64x2min(VD, VA, VB);                  NEXT(2);
L_F64X2MAX:                   f64x2max(VD, VA, VB);                  NEXT(2);
L_F64X2PMIN:                  f64x2pmin(VD, VA, VB);                 NEXT(2);
L_F64X2PMAX:                  f64x2pmax(VD, VA, VB);                 NEXT(2);
L_I32X4TRUNCSATF32X4S:        i32x4truncsatf32x4s(VD, VA);           NEXT(2);
L_I32X4TRUNCSATF32X4U:        i32x4truncsatf32x4u(VD, VA);           NEXT(2);
L_F32X4CONVERTI32X4S:         f32x4converti32x4s(VD, VA);            NEXT(2);
L_F32X4CONVERTI32X4U:         f32x4converti32x4u(VD, VA);            NEXT(2);
L_I32X4TRUNCSATF64X2SZERO:    i32x4truncsatf64x2szero(VD, VA);       NEXT(2);
L_I32X4TRUNCSATF64X2UZERO:    i32x4truncsatf64x2uzero(VD, VA);       NEXT(2);
L_F64X2CONVERTLOWI32X4S:      f64x2convertlowi32x4s(VD, VA);         NEXT(2);
L_F64X2CONVERTLOWI32X4U:      f64x2convertlowi32x4u(VD, VA);         NEXT(2);
L_CANONF32X4:                 canonf32x4(VD, VA);                    NEXT(2);
L_CANONF64X2:                 canonf64x2(VD, VA);                    NEXT(2);

// Superinstructions (irops_simd.inc): the plain ops' helpers, but for
// the extend pair and its load. Shifts take the count from r.c, A loads add k to the
// address in 32 bits, K ops read operand b from cells 2-3.
L_I8X16SHLI:                  i8x16shl(VD, VA, ip[1].r.c);           NEXT(2);
L_I8X16SHRSI:                 i8x16shrs(VD, VA, ip[1].r.c);          NEXT(2);
L_I8X16SHRUI:                 i8x16shru(VD, VA, ip[1].r.c);          NEXT(2);
L_I16X8SHLI:                  i16x8shl(VD, VA, ip[1].r.c);           NEXT(2);
L_I16X8SHRSI:                 i16x8shrs(VD, VA, ip[1].r.c);          NEXT(2);
L_I16X8SHRUI:                 i16x8shru(VD, VA, ip[1].r.c);          NEXT(2);
L_I32X4SHLI:                  i32x4shl(VD, VA, ip[1].r.c);           NEXT(2);
L_I32X4SHRSI:                 i32x4shrs(VD, VA, ip[1].r.c);          NEXT(2);
L_I32X4SHRUI:                 i32x4shru(VD, VA, ip[1].r.c);          NEXT(2);
L_I64X2SHLI:                  i64x2shl(VD, VA, ip[1].r.c);           NEXT(2);
L_I64X2SHRSI:                 i64x2shrs(VD, VA, ip[1].r.c);          NEXT(2);
L_I64X2SHRUI:                 i64x2shru(VD, VA, ip[1].r.c);          NEXT(2);
L_V128LOADA:
    VMEMA(16);
    v128load(VD, mem + (uptr)t0);
    NEXT(2);
L_V128LOAD8X8SA:
    VMEMA(8);
    v128load8x8s(VD, mem + (uptr)t0);
    NEXT(2);
L_V128LOAD8X8UA:
    VMEMA(8);
    v128load8x8u(VD, mem + (uptr)t0);
    NEXT(2);
L_V128LOAD16X4SA:
    VMEMA(8);
    v128load16x4s(VD, mem + (uptr)t0);
    NEXT(2);
L_V128LOAD16X4UA:
    VMEMA(8);
    v128load16x4u(VD, mem + (uptr)t0);
    NEXT(2);
L_V128LOAD32X2SA:
    VMEMA(8);
    v128load32x2s(VD, mem + (uptr)t0);
    NEXT(2);
L_V128LOAD32X2UA:
    VMEMA(8);
    v128load32x2u(VD, mem + (uptr)t0);
    NEXT(2);
L_V128LOAD8SPLATA:
    VMEMA(1);
    v128load8splat(VD, mem + (uptr)t0);
    NEXT(2);
L_V128LOAD16SPLATA:
    VMEMA(2);
    v128load16splat(VD, mem + (uptr)t0);
    NEXT(2);
L_V128LOAD32SPLATA:
    VMEMA(4);
    v128load32splat(VD, mem + (uptr)t0);
    NEXT(2);
L_V128LOAD64SPLATA:
    VMEMA(8);
    v128load64splat(VD, mem + (uptr)t0);
    NEXT(2);
L_V128LOAD32ZEROA:
    VMEMA(4);
    v128load32zero(VD, mem + (uptr)t0);
    NEXT(2);
L_V128LOAD64ZEROA:
    VMEMA(8);
    v128load64zero(VD, mem + (uptr)t0);
    NEXT(2);
L_V128LOAD8X4S:
    VMEM(4);
    v128load8x4s(VD, mem + (uptr)t0);
    NEXT(2);
L_V128LOAD8X4U:
    VMEM(4);
    v128load8x4u(VD, mem + (uptr)t0);
    NEXT(2);
L_V128LOAD8X4SA:
    VMEMA(4);
    v128load8x4s(VD, mem + (uptr)t0);
    NEXT(2);
L_V128LOAD8X4UA:
    VMEMA(4);
    v128load8x4u(VD, mem + (uptr)t0);
    NEXT(2);
L_I32X4EXTENDLOWI8X16S:       i32x4extendlowi8x16s(VD, VA);          NEXT(2);
L_I32X4EXTENDLOWI8X16U:       i32x4extendlowi8x16u(VD, VA);          NEXT(2);
L_V128ANDK:                   v128and(VD, VA, VK);                   NEXT(4);
L_V128ORK:                    v128or(VD, VA, VK);                    NEXT(4);
L_V128XORK:                   v128xor(VD, VA, VK);                   NEXT(4);
L_I8X16ADDK:                  i8x16add(VD, VA, VK);                  NEXT(4);
L_I16X8ADDK:                  i16x8add(VD, VA, VK);                  NEXT(4);
L_I32X4ADDK:                  i32x4add(VD, VA, VK);                  NEXT(4);
L_I64X2ADDK:                  i64x2add(VD, VA, VK);                  NEXT(4);
L_I16X8MULK:                  i16x8mul(VD, VA, VK);                  NEXT(4);
L_I32X4MULK:                  i32x4mul(VD, VA, VK);                  NEXT(4);

#undef VD
#undef VA
#undef VB
#undef VC
#undef VK
#undef VMEM
#undef VMEMA
#undef VLANE
#if VINLINE
#  undef VV
#  undef VSET
#  undef VCVT
#  undef VLO8
#  undef VHI8
#  undef VLO4
#  undef VHI4
#  undef VSAT8U
#  undef v128load
#  undef v128store
#  undef v128load8x8s
#  undef v128load8x8u
#  undef v128load16x4s
#  undef v128load16x4u
#  undef v128load32x2s
#  undef v128load32x2u
#  undef v128load8x4s
#  undef v128load8x4u
#  undef v128load8splat
#  undef v128load16splat
#  undef v128load32splat
#  undef v128load64splat
#  undef v128load32zero
#  undef v128load64zero
#  undef v128store8lane
#  undef v128store16lane
#  undef v128store32lane
#  undef v128store64lane
#  undef i8x16shuffle
#  undef i8x16swizzle
#  undef i8x16splat
#  undef i16x8splat
#  undef i32x4splat
#  undef i64x2splat
#  undef VLANE32
#  undef i32x4replacelane
#  undef v128not
#  undef v128and
#  undef v128andnot
#  undef v128or
#  undef v128xor
#  undef i8x16add
#  undef i8x16sub
#  undef i16x8add
#  undef i16x8sub
#  undef i16x8mul
#  undef i32x4add
#  undef i32x4sub
#  undef i32x4mul
#  undef i64x2add
#  undef i64x2sub
#  undef i16x8abs
#  undef i32x4abs
#  undef i8x16shl
#  undef i8x16shru
#  undef i8x16shrs
#  undef i16x8shl
#  undef i16x8shru
#  undef i16x8shrs
#  undef i32x4shl
#  undef i32x4shru
#  undef i32x4shrs
#  undef i64x2shl
#  undef i64x2shru
#  undef i8x16narrowi16x8u
#  undef i16x8extendlowi8x16s
#  undef i16x8extendhighi8x16s
#  undef i16x8extendlowi8x16u
#  undef i16x8extendhighi8x16u
#  undef i32x4extendlowi16x8s
#  undef i32x4extendhighi16x8s
#  undef i32x4extendlowi16x8u
#  undef i32x4extendhighi16x8u
#  undef i32x4extendlowi8x16s
#  undef i32x4extendlowi8x16u
#  undef f32x4add
#  undef f32x4sub
#  undef f32x4mul
#  undef f64x2add
#  undef f64x2sub
#  undef f64x2mul
#  undef VA64
#  undef VA64B
#  undef i8x16addsats
#  undef i8x16subsats
#  undef f32x4min
#  undef f32x4max
#  undef f32x4floor
#  undef f32x4nearest
#  undef i32x4truncsatf32x4s
#  undef i16x8narrowi32x4s
#endif
#undef VINLINE
#undef VFOP
#undef VFOP32
#undef VFOP64
#undef VFOP_add
#undef VFOP_mul
