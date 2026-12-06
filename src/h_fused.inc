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
#define SH32    ((u32)OA << (ip[1].r.c & 31))
#define SHRS32  (u32)((i32)OA >> (ip[1].r.c & 31))
#define SHRU32  ((u32)OA >> (ip[1].r.c & 31))
#define ROTL32  ((u32)OA<<(ip[1].r.c & 31) | (u32)OA>>(-(u32)ip[1].r.c & 31))
#define SH64    (OA << (ip[1].r.c & 63))
#define SHRS64  (u64)((i64)OA >> (ip[1].r.c & 63))
#define SHRU64  (OA >> (ip[1].r.c & 63))
#define ROTL64  (OA<<(ip[1].r.c & 63) | OA>>(-(u32)ip[1].r.c & 63))

L_I32ADDSHLI:   OD = (u32)OB + SH32;     NEXT(2);
L_I32ADDSHRSI:  OD = (u32)OB + SHRS32;   NEXT(2);
L_I32ADDSHRUI:  OD = (u32)OB + SHRU32;   NEXT(2);
L_I32ADDROTLI:  OD = (u32)OB + ROTL32;   NEXT(2);
L_I32ANDSHLI:   OD = (u32)OB & SH32;     NEXT(2);
L_I32ANDSHRSI:  OD = (u32)OB & SHRS32;   NEXT(2);
L_I32ANDSHRUI:  OD = (u32)OB & SHRU32;   NEXT(2);
L_I32ANDROTLI:  OD = (u32)OB & ROTL32;   NEXT(2);
L_I32ORSHLI:    OD = (u32)OB | SH32;     NEXT(2);
L_I32ORSHRSI:   OD = (u32)OB | SHRS32;   NEXT(2);
L_I32ORSHRUI:   OD = (u32)OB | SHRU32;   NEXT(2);
L_I32ORROTLI:   OD = (u32)OB | ROTL32;   NEXT(2);
L_I32XORSHLI:   OD = (u32)OB ^ SH32;     NEXT(2);
L_I32XORSHRSI:  OD = (u32)OB ^ SHRS32;   NEXT(2);
L_I32XORSHRUI:  OD = (u32)OB ^ SHRU32;   NEXT(2);
L_I32XORROTLI:  OD = (u32)OB ^ ROTL32;   NEXT(2);
L_I64ADDSHLI:   OD = OB + SH64;          NEXT(2);
L_I64ADDSHRSI:  OD = OB + SHRS64;        NEXT(2);
L_I64ADDSHRUI:  OD = OB + SHRU64;        NEXT(2);
L_I64ADDROTLI:  OD = OB + ROTL64;        NEXT(2);
L_I64ANDSHLI:   OD = OB & SH64;          NEXT(2);
L_I64ANDSHRSI:  OD = OB & SHRS64;        NEXT(2);
L_I64ANDSHRUI:  OD = OB & SHRU64;        NEXT(2);
L_I64ANDROTLI:  OD = OB & ROTL64;        NEXT(2);
L_I64ORSHLI:    OD = OB | SH64;          NEXT(2);
L_I64ORSHRSI:   OD = OB | SHRS64;        NEXT(2);
L_I64ORSHRUI:   OD = OB | SHRU64;        NEXT(2);
L_I64ORROTLI:   OD = OB | ROTL64;        NEXT(2);
L_I64XORSHLI:   OD = OB ^ SH64;          NEXT(2);
L_I64XORSHRSI:  OD = OB ^ SHRS64;        NEXT(2);
L_I64XORSHRUI:  OD = OB ^ SHRU64;        NEXT(2);
L_I64XORROTLI:  OD = OB ^ ROTL64;        NEXT(2);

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
// Like MEMADDR (h_mem.inc), each takes one 64-bit operation at most.
#define ADDRA(n)                                                            \
    t0 = (u32)((u32)OA + (u32)ip[1].ri.i);                                  \
    if (memout(t0, n, memsize)) TRAP(SWASHM_TRAP_MEMORY)
#define ADDRX(n)                                                            \
    t0 = (u32)((u32)OA << (ip[1].r.b & 31));                                \
    t1 = ip[2].w.lo;                                                        \
    t0 += t1;                                                               \
    if (memout(t0, n, memsize)) TRAP(SWASHM_TRAP_MEMORY)

L_I32LOADA:     ADDRA(4);  OD = load32(mem + (uptr)t0);                 NEXT(2);
L_I64LOADA:     ADDRA(8);  OD = load64(mem + (uptr)t0);                 NEXT(2);
L_I32LOAD8SA:   ADDRA(1);  OD = (u32)(i32)(i8)mem[(uptr)t0];            NEXT(2);
L_I32LOAD8UA:   ADDRA(1);  OD = mem[(uptr)t0];                          NEXT(2);
L_I32LOAD16SA:  ADDRA(2);  OD = (u32)(i32)(i16)load16(mem + (uptr)t0);  NEXT(2);
L_I32LOAD16UA:  ADDRA(2);  OD = load16(mem + (uptr)t0);                 NEXT(2);
L_I64LOAD8SA:   ADDRA(1);  OD = (u64)(i64)(i8)mem[(uptr)t0];            NEXT(2);
L_I64LOAD16SA:  ADDRA(2);  OD = (u64)(i64)(i16)load16(mem + (uptr)t0);  NEXT(2);
L_I64LOAD32SA:  ADDRA(4);  OD = (u64)(i64)(i32)load32(mem + (uptr)t0);  NEXT(2);
L_I32STOREA:    ADDRA(4);  store32(mem + (uptr)t0, (u32)OD);            NEXT(2);
L_I64STOREA:    ADDRA(8);  store64(mem + (uptr)t0, OD);                 NEXT(2);
L_I32STORE8A:   ADDRA(1);  mem[(uptr)t0] = (u8)OD;                      NEXT(2);
L_I32STORE16A:  ADDRA(2);  store16(mem + (uptr)t0, (u16)OD);            NEXT(2);
L_I32LOADX:     ADDRX(4);  OD = load32(mem + (uptr)t0);                 NEXT(3);
L_I64LOADX:     ADDRX(8);  OD = load64(mem + (uptr)t0);                 NEXT(3);
L_I32LOAD8SX:   ADDRX(1);  OD = (u32)(i32)(i8)mem[(uptr)t0];            NEXT(3);
L_I32LOAD8UX:   ADDRX(1);  OD = mem[(uptr)t0];                          NEXT(3);
L_I32LOAD16SX:  ADDRX(2);  OD = (u32)(i32)(i16)load16(mem + (uptr)t0);  NEXT(3);
L_I32LOAD16UX:  ADDRX(2);  OD = load16(mem + (uptr)t0);                 NEXT(3);
L_I64LOAD8SX:   ADDRX(1);  OD = (u64)(i64)(i8)mem[(uptr)t0];            NEXT(3);
L_I64LOAD16SX:  ADDRX(2);  OD = (u64)(i64)(i16)load16(mem + (uptr)t0);  NEXT(3);
L_I64LOAD32SX:  ADDRX(4);  OD = (u64)(i64)(i32)load32(mem + (uptr)t0);  NEXT(3);
L_I32STOREX:    ADDRX(4);  store32(mem + (uptr)t0, (u32)OD);            NEXT(3);
L_I64STOREX:    ADDRX(8);  store64(mem + (uptr)t0, OD);                 NEXT(3);
L_I32STORE8X:   ADDRX(1);  mem[(uptr)t0] = (u8)OD;                      NEXT(3);
L_I32STORE16X:  ADDRX(2);  store16(mem + (uptr)t0, (u16)OD);            NEXT(3);

#undef ADDRA
#undef ADDRX

// f64 chains, each step rounded: t0 is a op1 b
L_F64ADDADD:    t0 = f64add(OA, OB);  OD = f64add(t0, OC);  NEXT(2);
L_F64ADDSUB:    t0 = f64add(OA, OB);  OD = f64sub(t0, OC);  NEXT(2);
L_F64ADDMUL:    t0 = f64add(OA, OB);  OD = f64mul(t0, OC);  NEXT(2);
L_F64SUBADD:    t0 = f64sub(OA, OB);  OD = f64add(t0, OC);  NEXT(2);
L_F64SUBSUB:    t0 = f64sub(OA, OB);  OD = f64sub(t0, OC);  NEXT(2);
L_F64SUBMUL:    t0 = f64sub(OA, OB);  OD = f64mul(t0, OC);  NEXT(2);
L_F64MULADD:    t0 = f64mul(OA, OB);  OD = f64add(t0, OC);  NEXT(2);
L_F64MULSUB:    t0 = f64mul(OA, OB);  OD = f64sub(t0, OC);  NEXT(2);
L_F64MULMUL:    t0 = f64mul(OA, OB);  OD = f64mul(t0, OC);  NEXT(2);
L_F64ADDADDR:   t0 = f64add(OA, OB);  OD = f64add(OC, t0);  NEXT(2);
L_F64ADDSUBR:   t0 = f64add(OA, OB);  OD = f64sub(OC, t0);  NEXT(2);
L_F64ADDMULR:   t0 = f64add(OA, OB);  OD = f64mul(OC, t0);  NEXT(2);
L_F64SUBADDR:   t0 = f64sub(OA, OB);  OD = f64add(OC, t0);  NEXT(2);
L_F64SUBSUBR:   t0 = f64sub(OA, OB);  OD = f64sub(OC, t0);  NEXT(2);
L_F64SUBMULR:   t0 = f64sub(OA, OB);  OD = f64mul(OC, t0);  NEXT(2);
L_F64MULADDR:   t0 = f64mul(OA, OB);  OD = f64add(OC, t0);  NEXT(2);
L_F64MULSUBR:   t0 = f64mul(OA, OB);  OD = f64sub(OC, t0);  NEXT(2);
L_F64MULMULR:   t0 = f64mul(OA, OB);  OD = f64mul(OC, t0);  NEXT(2);
