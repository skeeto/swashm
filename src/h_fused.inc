// h_fused.inc: superinstruction handlers (§6.10)
//
// Included by run() in interp.cpp. Handlers use run()'s registers, its
// scratch variables and its macros only, and follow §7.7. Each computes
// exactly what its two plain ops compute in sequence, minus the write of
// the dead temp between them; irops_fused.inc gives the semantics. The
// branches decide, then charge, then jump, like BRC (h_ctl.inc). The
// memory forms form the u64 effective address in t0 and check it before
// any pointer, like MEMADDR (h_mem.inc). Owner: M5 fused, pulled into M2
// by the G-perf work (§17).
//
// This is free and unencumbered software released into the public domain.

// Branch when cond holds: BRC and BRCI's cell 2, or BRCK's cell 3
#define BRIF2(cond)                                                         \
    if (cond) {                                                             \
        CHARGE(ip[2].br.cost);                                              \
        JUMP(ip + 2);                                                       \
    }                                                                       \
    CHARGE(ip[1].r.c);                                                      \
    NEXT(3)
#define BRIF3(cond)                                                         \
    if (cond) {                                                             \
        CHARGE(ip[3].br.cost);                                              \
        JUMP(ip + 3);                                                       \
    }                                                                       \
    CHARGE(ip[1].r.c);                                                      \
    NEXT(4)

#define FA32    (u32)OA
#define FB32    (u32)OB
#define FK32    (u32)ip[2].k

L_BRF32EQ:   BRIF2( f32eq(FA32, FB32));
L_BRF32NE:   BRIF2( f32ne(FA32, FB32));
L_BRF32LT:   BRIF2( f32lt(FA32, FB32));
L_BRF32GT:   BRIF2( f32gt(FA32, FB32));
L_BRF32LE:   BRIF2( f32le(FA32, FB32));
L_BRF32GE:   BRIF2( f32ge(FA32, FB32));
L_BRF32NLT:  BRIF2(!f32lt(FA32, FB32));
L_BRF32NGT:  BRIF2(!f32gt(FA32, FB32));
L_BRF32NLE:  BRIF2(!f32le(FA32, FB32));
L_BRF32NGE:  BRIF2(!f32ge(FA32, FB32));
L_BRF64EQ:   BRIF2( f64eq(OA, OB));
L_BRF64NE:   BRIF2( f64ne(OA, OB));
L_BRF64LT:   BRIF2( f64lt(OA, OB));
L_BRF64GT:   BRIF2( f64gt(OA, OB));
L_BRF64LE:   BRIF2( f64le(OA, OB));
L_BRF64GE:   BRIF2( f64ge(OA, OB));
L_BRF64NLT:  BRIF2(!f64lt(OA, OB));
L_BRF64NGT:  BRIF2(!f64gt(OA, OB));
L_BRF64NLE:  BRIF2(!f64le(OA, OB));
L_BRF64NGE:  BRIF2(!f64ge(OA, OB));
L_BRF32EQK:  BRIF3( f32eq(FA32, FK32));
L_BRF32NEK:  BRIF3( f32ne(FA32, FK32));
L_BRF32LTK:  BRIF3( f32lt(FA32, FK32));
L_BRF32GTK:  BRIF3( f32gt(FA32, FK32));
L_BRF32LEK:  BRIF3( f32le(FA32, FK32));
L_BRF32GEK:  BRIF3( f32ge(FA32, FK32));
L_BRF32NLTK: BRIF3(!f32lt(FA32, FK32));
L_BRF32NGTK: BRIF3(!f32gt(FA32, FK32));
L_BRF32NLEK: BRIF3(!f32le(FA32, FK32));
L_BRF32NGEK: BRIF3(!f32ge(FA32, FK32));
L_BRF64EQK:  BRIF3( f64eq(OA, ip[2].k));
L_BRF64NEK:  BRIF3( f64ne(OA, ip[2].k));
L_BRF64LTK:  BRIF3( f64lt(OA, ip[2].k));
L_BRF64GTK:  BRIF3( f64gt(OA, ip[2].k));
L_BRF64LEK:  BRIF3( f64le(OA, ip[2].k));
L_BRF64GEK:  BRIF3( f64ge(OA, ip[2].k));
L_BRF64NLTK: BRIF3(!f64lt(OA, ip[2].k));
L_BRF64NGTK: BRIF3(!f64gt(OA, ip[2].k));
L_BRF64NLEK: BRIF3(!f64le(OA, ip[2].k));
L_BRF64NGEK: BRIF3(!f64ge(OA, ip[2].k));

L_BREQIW:    BRIF3((u32)OA == FK32);
L_BRNEIW:    BRIF3((u32)OA != FK32);
L_BRLTSIW:   BRIF3((i32)OA <  (i32)FK32);
L_BRLTUIW:   BRIF3((u32)OA <  FK32);
L_BRGTSIW:   BRIF3((i32)OA >  (i32)FK32);
L_BRGTUIW:   BRIF3((u32)OA >  FK32);
L_BRLESIW:   BRIF3((i32)OA <= (i32)FK32);
L_BRLEUIW:   BRIF3((u32)OA <= FK32);
L_BRGESIW:   BRIF3((i32)OA >= (i32)FK32);
L_BRGEUIW:   BRIF3((u32)OA >= FK32);

// The add, then the branch: decide on t0, charge, then write d
L_BRADDNEI:
    t0 = (u32)((u32)OA + ip[2].w.lo);
    if ((u32)t0 != (u32)(i16)ip[1].r.b) {
        CHARGE(ip[3].br.cost);
        OD = t0;
        JUMP(ip + 3);
    }
    CHARGE(ip[1].r.c);
    OD = t0;
    NEXT(4);
L_BRADDNE:
    t0 = (u32)((u32)OA + ip[2].w.lo);
    if ((u32)t0 != (u32)OB) {
        CHARGE(ip[3].br.cost);
        OD = t0;
        JUMP(ip + 3);
    }
    CHARGE(ip[1].r.c);
    OD = t0;
    NEXT(4);

#undef FA32
#undef FB32
#undef FK32
#undef BRIF2
#undef BRIF3

// Shift then ALU: d = b op (a shift c). The rotates are done in t0.
#define SH32(a)    ((u32)(a) << (ip[1].r.c & 31))
#define SHRS32(a)  (u32)((i32)(a) >> (ip[1].r.c & 31))
#define SHRU32(a)  ((u32)(a) >> (ip[1].r.c & 31))
#define ROTL32(a)  ((u32)(a)<<(ip[1].r.c & 31) | (u32)(a)>>(-(u32)ip[1].r.c & 31))
#define SH64(a)    ((a) << (ip[1].r.c & 63))
#define SHRS64(a)  (u64)((i64)(a) >> (ip[1].r.c & 63))
#define SHRU64(a)  ((a) >> (ip[1].r.c & 63))
#define ROTL64(a)  ((a)<<(ip[1].r.c & 63) | (a)>>(-(u32)ip[1].r.c & 63))

L_I32ADDSHLI:   PUT((u32)OB + SH32(OA));                PUTNEXT(2);
L_I32ADDSHRSI:  OD = (u32)OB + SHRS32(OA);              NEXT(2);
L_I32ADDSHRUI:  OD = (u32)OB + SHRU32(OA);              NEXT(2);
L_I32ADDROTLI:  OD = (u32)OB + ROTL32(OA);              NEXT(2);
L_I32ANDSHLI:   OD = (u32)OB & SH32(OA);                NEXT(2);
L_I32ANDSHRSI:  OD = (u32)OB & SHRS32(OA);              NEXT(2);
L_I32ANDSHRUI:  OD = (u32)OB & SHRU32(OA);              NEXT(2);
L_I32ANDROTLI:  OD = (u32)OB & ROTL32(OA);              NEXT(2);
L_I32ORSHLI:    OD = (u32)OB | SH32(OA);                NEXT(2);
L_I32ORSHRSI:   OD = (u32)OB | SHRS32(OA);              NEXT(2);
L_I32ORSHRUI:   OD = (u32)OB | SHRU32(OA);              NEXT(2);
L_I32ORROTLI:   OD = (u32)OB | ROTL32(OA);              NEXT(2);
L_I32XORSHLI:   PUT((u32)OB ^ SH32(OA));                PUTNEXT(2);
L_I32XORSHRSI:  OD = (u32)OB ^ SHRS32(OA);              NEXT(2);
L_I32XORSHRUI:  PUT((u32)OB ^ SHRU32(OA));              PUTNEXT(2);
L_I32XORROTLI:  PUT((u32)OB ^ ROTL32(OA));              PUTNEXT(2);
L_I64ADDSHLI:   OD = OB + SH64(OA);                     NEXT(2);
L_I64ADDSHRSI:  OD = OB + SHRS64(OA);                   NEXT(2);
L_I64ADDSHRUI:  OD = OB + SHRU64(OA);                   NEXT(2);
L_I64ADDROTLI:  OD = OB + ROTL64(OA);                   NEXT(2);
L_I64ANDSHLI:   OD = OB & SH64(OA);                     NEXT(2);
L_I64ANDSHRSI:  OD = OB & SHRS64(OA);                   NEXT(2);
L_I64ANDSHRUI:  OD = OB & SHRU64(OA);                   NEXT(2);
L_I64ANDROTLI:  OD = OB & ROTL64(OA);                   NEXT(2);
L_I64ORSHLI:    OD = OB | SH64(OA);                     NEXT(2);
L_I64ORSHRSI:   OD = OB | SHRS64(OA);                   NEXT(2);
L_I64ORSHRUI:   OD = OB | SHRU64(OA);                   NEXT(2);
L_I64ORROTLI:   OD = OB | ROTL64(OA);                   NEXT(2);
L_I64XORSHLI:   OD = OB ^ SH64(OA);                     NEXT(2);
L_I64XORSHRSI:  OD = OB ^ SHRS64(OA);                   NEXT(2);
L_I64XORSHRUI:  OD = OB ^ SHRU64(OA);                   NEXT(2);
L_I64XORROTLI:  OD = OB ^ ROTL64(OA);                   NEXT(2);

// Acc variants (irops_acc.inc): AA reads r.a from acc, AB r.b, and so on
L_I32ADDSHLI_AA:   PUT((u32)OB + SH32(AA));                PUTNEXT(2);
L_I32ADDSHLI_AB:   PUT((u32)AB + SH32(OA));                PUTNEXT(2);
L_I32XORSHLI_AA:   PUT((u32)OB ^ SH32(AA));                PUTNEXT(2);
L_I32XORSHLI_AB:   PUT((u32)AB ^ SH32(OA));                PUTNEXT(2);
L_I32XORSHRUI_AA:  PUT((u32)OB ^ SHRU32(AA));              PUTNEXT(2);
L_I32XORSHRUI_AB:  PUT((u32)AB ^ SHRU32(OA));              PUTNEXT(2);
L_I32XORROTLI_AA:  PUT((u32)OB ^ ROTL32(AA));              PUTNEXT(2);
L_I32XORROTLI_AB:  PUT((u32)AB ^ ROTL32(OA));              PUTNEXT(2);

#undef SH32
#undef SHRS32
#undef SHRU32
#undef ROTL32
#undef SH64
#undef SHRS64
#undef SHRU64
#undef ROTL64

// Address fusion. A: t0 = (u32)(a + k), no offset. X: t0 = (u32)(a <<
// r.b) + cell 2's offset, below 2^33. Then the n-byte access check.
// Like MEMADDR (h_mem.inc), each takes one 64-bit operation at most, and
// in 64-bit -O0 builds checks before it writes t0.
#if O0INLINE
#  define ADDRA(a, n)                                                       \
    if (memout((u64)(u32)((u32)(a) + (u32)ip[1].ri.i), n, memsize))        \
        TRAP(SWASHM_TRAP_MEMORY);                                           \
    t0 = (u32)((u32)(a) + (u32)ip[1].ri.i)
#  define ADDRX(a, n)                                                       \
    if (memout((u64)((u32)(a) << (ip[1].r.b & 31)) + ip[2].w.lo, n,        \
               memsize))                                                    \
        TRAP(SWASHM_TRAP_MEMORY);                                           \
    t0 = (u64)((u32)(a) << (ip[1].r.b & 31)) + ip[2].w.lo
#else
#  define ADDRA(a, n)                                                       \
    t0 = (u32)((u32)(a) + (u32)ip[1].ri.i);                                 \
    if (memout(t0, n, memsize)) TRAP(SWASHM_TRAP_MEMORY)
#  define ADDRX(a, n)                                                       \
    t0 = (u32)((u32)(a) << (ip[1].r.b & 31));                               \
    t1 = ip[2].w.lo;                                                        \
    t0 += t1;                                                               \
    if (memout(t0, n, memsize)) TRAP(SWASHM_TRAP_MEMORY)
#endif

L_I32LOADA:     ADDRA(OA, 4);  PUT(load32(mem + (uptr)t0));                 PUTNEXT(2);
L_I64LOADA:     ADDRA(OA, 8);  PUT(load64(mem + (uptr)t0));                 PUTNEXT(2);
L_I32LOAD8SA:   ADDRA(OA, 1);  OD = (u32)(i32)(i8)mem[(uptr)t0];            NEXT(2);
L_I32LOAD8UA:   ADDRA(OA, 1);  OD = mem[(uptr)t0];                          NEXT(2);
L_I32LOAD16SA:  ADDRA(OA, 2);  OD = (u32)(i32)(i16)load16(mem + (uptr)t0);  NEXT(2);
L_I32LOAD16UA:  ADDRA(OA, 2);  OD = load16(mem + (uptr)t0);                 NEXT(2);
L_I64LOAD8SA:   ADDRA(OA, 1);  OD = (u64)(i64)(i8)mem[(uptr)t0];            NEXT(2);
L_I64LOAD16SA:  ADDRA(OA, 2);  OD = (u64)(i64)(i16)load16(mem + (uptr)t0);  NEXT(2);
L_I64LOAD32SA:  ADDRA(OA, 4);  OD = (u64)(i64)(i32)load32(mem + (uptr)t0);  NEXT(2);
L_I32STOREA:    ADDRA(OA, 4);  store32(mem + (uptr)t0, (u32)OD);            NEXT(2);
L_I64STOREA:    ADDRA(OA, 8);  store64(mem + (uptr)t0, OD);                 NEXT(2);
L_I32STORE8A:   ADDRA(OA, 1);  mem[(uptr)t0] = (u8)OD;                      NEXT(2);
L_I32STORE16A:  ADDRA(OA, 2);  store16(mem + (uptr)t0, (u16)OD);            NEXT(2);
L_I32LOADX:     ADDRX(OA, 4);  PUT(load32(mem + (uptr)t0));                 PUTNEXT(3);
L_I64LOADX:     ADDRX(OA, 8);  OD = load64(mem + (uptr)t0);                 NEXT(3);
L_I32LOAD8SX:   ADDRX(OA, 1);  OD = (u32)(i32)(i8)mem[(uptr)t0];            NEXT(3);
L_I32LOAD8UX:   ADDRX(OA, 1);  OD = mem[(uptr)t0];                          NEXT(3);
L_I32LOAD16SX:  ADDRX(OA, 2);  OD = (u32)(i32)(i16)load16(mem + (uptr)t0);  NEXT(3);
L_I32LOAD16UX:  ADDRX(OA, 2);  OD = load16(mem + (uptr)t0);                 NEXT(3);
L_I64LOAD8SX:   ADDRX(OA, 1);  OD = (u64)(i64)(i8)mem[(uptr)t0];            NEXT(3);
L_I64LOAD16SX:  ADDRX(OA, 2);  OD = (u64)(i64)(i16)load16(mem + (uptr)t0);  NEXT(3);
L_I64LOAD32SX:  ADDRX(OA, 4);  OD = (u64)(i64)(i32)load32(mem + (uptr)t0);  NEXT(3);
L_I32STOREX:    ADDRX(OA, 4);  store32(mem + (uptr)t0, (u32)OD);            NEXT(3);
L_I64STOREX:    ADDRX(OA, 8);  store64(mem + (uptr)t0, OD);                 NEXT(3);
L_I32STORE8X:   ADDRX(OA, 1);  mem[(uptr)t0] = (u8)OD;                      NEXT(3);
L_I32STORE16X:  ADDRX(OA, 2);  store16(mem + (uptr)t0, (u16)OD);            NEXT(3);

// Acc variants (irops_acc.inc): AA reads r.a from acc, AB r.b, and so on
L_I32LOADA_AA:  ADDRA(AA, 4);  PUT(load32(mem + (uptr)t0));              PUTNEXT(2);
L_I64LOADA_AA:  ADDRA(AA, 8);  PUT(load64(mem + (uptr)t0));              PUTNEXT(2);
L_I32LOADX_AA:  ADDRX(AA, 4);  PUT(load32(mem + (uptr)t0));              PUTNEXT(3);

#undef ADDRA
#undef ADDRX

// f64 chains, each step rounded: t0 is a op1 b
L_F64ADDADD:    t0 = f64add(OA, OB);  OD = f64add(t0, OC);              NEXT(2);
L_F64ADDSUB:    t0 = f64add(OA, OB);  OD = f64sub(t0, OC);              NEXT(2);
L_F64ADDMUL:    t0 = f64add(OA, OB);  OD = f64mul(t0, OC);              NEXT(2);
L_F64SUBADD:    t0 = f64sub(OA, OB);  OD = f64add(t0, OC);              NEXT(2);
L_F64SUBSUB:    t0 = f64sub(OA, OB);  OD = f64sub(t0, OC);              NEXT(2);
L_F64SUBMUL:    t0 = f64sub(OA, OB);  OD = f64mul(t0, OC);              NEXT(2);
L_F64MULADD:    t0 = f64mul(OA, OB);  OD = f64add(t0, OC);              NEXT(2);
L_F64MULSUB:    t0 = f64mul(OA, OB);  OD = f64sub(t0, OC);              NEXT(2);
L_F64MULMUL:    t0 = f64mul(OA, OB);  OD = f64mul(t0, OC);              NEXT(2);
L_F64ADDADDR:   t0 = f64add(OA, OB);  OD = f64add(OC, t0);              NEXT(2);
L_F64ADDSUBR:   t0 = f64add(OA, OB);  OD = f64sub(OC, t0);              NEXT(2);
L_F64ADDMULR:   t0 = f64add(OA, OB);  OD = f64mul(OC, t0);              NEXT(2);
L_F64SUBADDR:   t0 = f64sub(OA, OB);  OD = f64add(OC, t0);              NEXT(2);
L_F64SUBSUBR:   t0 = f64sub(OA, OB);  OD = f64sub(OC, t0);              NEXT(2);
L_F64SUBMULR:   t0 = f64sub(OA, OB);  OD = f64mul(OC, t0);              NEXT(2);
L_F64MULADDR:   t0 = f64mul(OA, OB);  PUT(f64add(OC, t0));              PUTNEXT(2);
L_F64MULSUBR:   t0 = f64mul(OA, OB);  PUT(f64sub(OC, t0));              PUTNEXT(2);
L_F64MULMULR:   t0 = f64mul(OA, OB);  OD = f64mul(OC, t0);              NEXT(2);

// Acc variants (irops_acc.inc): AA reads r.a from acc, AB r.b, and so on
L_F64MULADDR_AA:  t0 = f64mul(AA, OB);  PUT(f64add(OC, t0));              PUTNEXT(2);
L_F64MULADDR_AB:  t0 = f64mul(OA, AB);  PUT(f64add(OC, t0));              PUTNEXT(2);
L_F64MULADDR_AC:  t0 = f64mul(OA, OB);  PUT(f64add(AC, t0));              PUTNEXT(2);
L_F64MULSUBR_AA:  t0 = f64mul(AA, OB);  PUT(f64sub(OC, t0));              PUTNEXT(2);
L_F64MULSUBR_AB:  t0 = f64mul(OA, AB);  PUT(f64sub(OC, t0));              PUTNEXT(2);
L_F64MULSUBR_AC:  t0 = f64mul(OA, OB);  PUT(f64sub(AC, t0));              PUTNEXT(2);

// COPY then br: charge, then copy
L_BRCOPY:
    CHARGE(ip[2].br.cost);
    OD = OA;
    JUMP(ip + 2);

// Two i64 stores of one value, at ea + 8 then at ea: one check of the
// 16 bytes fails exactly when the first store's would, so a trap writes
// nothing. t1 holds the value across the stores, which may alias it.
// Placement is measured: with GCC off AArch64 its acc variant is in
// h_mem.inc, by I64STORE_AD, since here the layout it moved cost sha256
// 12% on biron's i9-12900; with clang there it cost vm 5% on the Mac,
// and with GCC on the Mac hostcall 15% or more. In 64-bit -O0 builds
// the check comes before t0, as in MEMADDR (h_mem.inc).
#if O0INLINE
#  define STORE2ADDR                                                        \
    if (memout((u64)(u32)OA + (u32)ip[1].ri.i, 16, memsize))                \
        TRAP(SWASHM_TRAP_MEMORY);                                           \
    t0 = (u64)(u32)OA + (u32)ip[1].ri.i
#else
#  define STORE2ADDR                                                        \
    t0 = (u32)OA;                                                           \
    t1 = (u32)ip[1].ri.i;                                                   \
    t0 += t1;                                                               \
    if (memout(t0, 16, memsize)) TRAP(SWASHM_TRAP_MEMORY)
#endif
L_I64STORE2:
    STORE2ADDR;
    t1 = OD;
    store64(mem + (uptr)t0 + 8, t1);
    store64(mem + (uptr)t0, t1);
    NEXT(2);
#if defined(__clang__) || defined(__aarch64__)
L_I64STORE2_AD:
    STORE2ADDR;
    t1 = AD;
    store64(mem + (uptr)t0 + 8, t1);
    store64(mem + (uptr)t0, t1);
    NEXT(2);
#endif
#undef STORE2ADDR
