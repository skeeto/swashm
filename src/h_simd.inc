// h_simd.inc: v128 handlers; one line each, bodies in simd.cpp
//
// Included by run() in interp.cpp. Handlers use run()'s registers, its
// scratch variables and its macros only, and follow §7.7: each calls
// one simd.cpp helper with slot pointers (§7.9), which reads every
// operand before writing the destination, so run() keeps no v128 in its
// own frame at any optimization level (simd.cpp's CHEAP helpers inline
// only where a v128 fits a register). A v128 operand is two slots from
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

// t0 = the effective address of an n-byte access; trap if out of bounds
#define VMEM(n)                                                             \
    t0 = (u32)OA;                                                           \
    t1 = (u32)ip[1].ri.i;                                                   \
    t0 += t1;                                                               \
    if (memout(t0, n, memsize)) TRAP(SWASHM_TRAP_MEMORY)
#define VMEMA(n)                                                            \
    t0 = (u32)(OA + (u32)ip[1].ri.i);                                       \
    if (memout(t0, n, memsize)) TRAP(SWASHM_TRAP_MEMORY)
#define VLANE(n)                                                            \
    t0 = (u32)OA;                                                           \
    t1 = ip[2].w.lo;                                                        \
    t0 += t1;                                                               \
    if (memout(t0, n, memsize)) TRAP(SWASHM_TRAP_MEMORY)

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
