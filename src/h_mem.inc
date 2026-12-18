// h_mem.inc: memory handlers
//
// Included by run() in interp.cpp. Handlers use run()'s registers, its
// scratch variables and its macros only, and follow §7.7. Owner: M2
// memref, whose helpers for the bulk ops go in bulk.cpp.
//
// Memory 0 lives in the mem and memsize registers (§7.2). A load or store
// forms its effective address in t0 as u64, the u32 address plus the u32
// offset in ri.i, which cannot overflow (ea < 2^33), and checks it
// against memsize before it forms a pointer (§6.8). Bulk ops check every
// bound, then charge their dynamic part (§6.6), then write: a trap
// writes nothing, and a refuel reruns them from the start (§7.5).
//
// MEMGROW checks the limits first, then charges, then calls memgrow,
// which only allocates (§6.6): a grow that the limits refuse costs only
// the instruction. Any grow, failed or not, reloads the pair (§17).
//
// M7 (§11.4) adds the M forms: every access to a memory other than
// memory 0, or to an i64 memory 0, reads the memory from inst->mems and
// its address, offset and lengths as u64 where the memory is i64
// (bulk.cpp's memx), and its checks, charges and writes come in the
// order of its 2.0 form, with the same traps. They run out of line, in
// interp.cpp's memxop, from one shared block, memx, whose entries sit
// below or in h_ref.inc as MEMXLATE says (§17, M7). Owner: M7 memh.
//
// This is free and unencumbered software released into the public domain.

// t0 = the effective address of an n-byte access at address a; trap if
// out of bounds. One 64-bit operation, and memout's compare, keep -O0
// frames small (§7.7). In 64-bit -O0 builds (O0INLINE, interp.cpp) the
// check takes the address as an expression and t0 is written after it:
// clang's -O0 code branched on t0 just stored and reloaded, which on the
// M4 cost nbody 40%, and the address forms below and in h_simd.inc
// follow suit.
#if O0INLINE
#  define MEMADDR(a, n)                                                     \
    if (memout((u64)(u32)(a) + (u32)ip[1].ri.i, n, memsize))                \
        TRAP(SWASHM_TRAP_MEMORY);                                           \
    t0 = (u64)(u32)(a) + (u32)ip[1].ri.i
#else
#  define MEMADDR(a, n)                                                     \
    t0 = (u32)(a);                                                          \
    t1 = (u32)ip[1].ri.i;                                                   \
    t0 += t1;                                                               \
    if (memout(t0, n, memsize)) TRAP(SWASHM_TRAP_MEMORY)
#endif

L_I32LOAD:                                  // also f32.load, i64.load32_u
    MEMADDR(OA, 4);
    PUT(load32(mem + (uptr)t0));
    PUTNEXT(2);
L_I64LOAD:                                  // also f64.load
    MEMADDR(OA, 8);
    PUT(load64(mem + (uptr)t0));
    PUTNEXT(2);
L_I32LOAD8S:
    MEMADDR(OA, 1);
    OD = (u32)(i32)(i8)mem[(uptr)t0];
    NEXT(2);
L_I32LOAD8U:                                // also i64.load8_u
    MEMADDR(OA, 1);
    PUT(mem[(uptr)t0]);
    PUTNEXT(2);
L_I32LOAD16S:
    MEMADDR(OA, 2);
    OD = (u32)(i32)(i16)load16(mem + (uptr)t0);
    NEXT(2);
L_I32LOAD16U:                               // also i64.load16_u
    MEMADDR(OA, 2);
    OD = load16(mem + (uptr)t0);
    NEXT(2);
L_I64LOAD8S:
    MEMADDR(OA, 1);
    OD = (u64)(i64)(i8)mem[(uptr)t0];
    NEXT(2);
L_I64LOAD16S:
    MEMADDR(OA, 2);
    OD = (u64)(i64)(i16)load16(mem + (uptr)t0);
    NEXT(2);
L_I64LOAD32S:
    MEMADDR(OA, 4);
    OD = (u64)(i64)(i32)load32(mem + (uptr)t0);
    NEXT(2);

L_I32STORE:                                 // also f32.store, i64.store32
    MEMADDR(OA, 4);
    store32(mem + (uptr)t0, (u32)OD);
    NEXT(2);
L_I64STORE:                                 // also f64.store
    MEMADDR(OA, 8);
    store64(mem + (uptr)t0, OD);
    NEXT(2);
L_I32STORE8:                                // also i64.store8
    MEMADDR(OA, 1);
    mem[(uptr)t0] = (u8)OD;
    NEXT(2);
L_I32STORE16:                               // also i64.store16
    MEMADDR(OA, 2);
    store16(mem + (uptr)t0, (u16)OD);
    NEXT(2);

L_MEMSIZE:                                  // ri.d pages
    OD = memsize >> 16;
    NEXT(2);
L_MEMGROW:                                  // ri.d old pages or -1, ri.a n
    t0 = (u32)OA;
    t1 = inst->mem0->size >> 16;            // the object's, for the limits
    if (t1+t0 > 65536 || t1+t0 > inst->store->conf.mempages ||
        t0 > (inst->mem0->max - inst->mem0->size) >> 16) {
        OD = 0xffffffff;                    // refused: no charge
        NEXT(2);
    }
    CHARGE((i64)(t0 * 2048));               // at most 2^27
    if (t0) {
        t1 = (u64)memgrow(inst->store, inst->mem0, t0);
    }
    mem     = inst->mem0->base;             // always, failed or not (§17)
    memsize = inst->mem0->size;
    OD = (u32)t1;                           // -1 becomes 0xffffffff
    NEXT(2);

L_MEMFILL:                                  // r.a d, r.b value, r.c n
    t0 = (u32)OA;
    t1 = (u32)OC;
    if (t0 + t1 > memsize) TRAP(SWASHM_TRAP_MEMORY);
    CHARGE((i64)(t1 / 32));
    xset(mem + (uptr)t0, (u8)OB, (iz)t1);
    NEXT(3);
L_MEMCOPY:                                  // r.a d, r.b s, r.c n
    t0 = (u32)OA;
    t1 = (u32)OC;
    if (t0+t1 > memsize || (u64)(u32)OB + t1 > memsize) {
        TRAP(SWASHM_TRAP_MEMORY);
    }
    CHARGE((i64)(t1 / 32));
    xmov(mem + (uptr)t0, mem + (uptr)(u32)OB, (iz)t1);
    NEXT(3);
L_MEMINIT:                                  // r.a d, r.b s, r.c n; w.lo data
    t0 = (u32)OB;
    t1 = (u32)OC;
    if (t0+t1 > datalen(inst, ip[2].w.lo) || (u64)(u32)OA + t1 > memsize) {
        TRAP(SWASHM_TRAP_MEMORY);
    }
    CHARGE((i64)(t1 / 32));
    xcpy(mem + (uptr)(u32)OA,
         inst->module->datas[ip[2].w.lo].bytes.data + (uptr)t0, (iz)t1);
    NEXT(3);
L_DATADROP:                                 // ri.i data
    RUNPIN(40);                          // M12 (interp.cpp)
    segdrop(inst->datadropped, (u32)ip[1].ri.i);
    NEXT(2);

// Linked only (§6.13): I32LOAD8U, then the BRTABLE after it, entered past
// its index read with the value. The value is also in the slot, so a
// refuel at the table, or a jump to it, reads the slot, never memory.
L_I32LOAD8UBRTABLE:                         // ri.d, ri.a, ri.i: I32LOAD8U's
    MEMADDR(OA, 1);
    PUT(mem[(uptr)t0]);
    ip += 2;
    CHAOS;
    t0 = (u32)AA;                           // the BRTABLE's r.a is our r.d
    goto brtable;

// Acc variants (irops_acc.inc): AA reads r.a from acc, AD the stored value;
// I64STORE2_AD is h_fused.inc's I64STORE2 reading acc, here for GCC's
// layout of run() off AArch64; clang's and AArch64 GCC's keep it there
L_I32LOAD_AA:    MEMADDR(AA, 4);  PUT(load32(mem + (uptr)t0));              PUTNEXT(2);
L_I64LOAD_AA:    MEMADDR(AA, 8);  PUT(load64(mem + (uptr)t0));              PUTNEXT(2);
L_I32LOAD8U_AA:  MEMADDR(AA, 1);  PUT(mem[(uptr)t0]);                       PUTNEXT(2);
L_I32STORE_AA:   MEMADDR(AA, 4);  store32(mem + (uptr)t0, (u32)OD);         NEXT(2);
L_I32STORE_AD:   MEMADDR(OA, 4);  store32(mem + (uptr)t0, (u32)AD);         NEXT(2);
L_I64STORE_AA:   MEMADDR(AA, 8);  store64(mem + (uptr)t0, OD);              NEXT(2);
L_I64STORE_AD:   MEMADDR(OA, 8);  store64(mem + (uptr)t0, AD);              NEXT(2);
#if !defined(__clang__) && !defined(__aarch64__)
L_I64STORE2_AD:  MEMADDR(OA, 16); t1 = AD;  store64(mem + (uptr)t0 + 8, t1);
                 store64(mem + (uptr)t0, t1);                               NEXT(2);
#endif
L_I32STORE8_AA:  MEMADDR(AA, 1);  mem[(uptr)t0] = (u8)OD;                   NEXT(2);
L_I32STORE8_AD:  MEMADDR(OA, 1);  mem[(uptr)t0] = (u8)AD;                   NEXT(2);

#undef MEMADDR

// The M forms (M7, §11.4): any memory but memory 0, or an i64 memory 0.
// None runs in run(): each label puts its op in t0 and joins memx, which
// calls interp.cpp's memxop, out of line and cold, for the whole op
// (checks, charge, writes), so run() holds two instructions per op and
// one shared block. memx refuels or traps as memxop says, and reloads
// mem and memsize from inst->mem0 after every M op, since MEMGROWM may
// grow memory 0 imported twice (§17). memxop returns the fuel register
// after the charge; or the trap code negated, which memx traps with; or
// -64 less the charge that failed, which memx refuels for, rerunning the
// op. The TABLE*64 family (h_ref.inc) joins it too.
//
// Where these sit is a layout choice, not a semantic one: under GCC
// every block run() holds moves the placement of its 2.0 handlers, whose
// code it leaves alone (§17, M7). MEMXENTRIES holds them, and MEMXLATE
// says where run() expands it. AArch64 GCC: here, after the 2.0 memory
// handlers, round 6's place, where the M4's vm kernel ran 1.015x-1.074x
// master's over three sessions, against 1.07x-1.11x in h_ref.inc (M7
// round 8). x86-64 GCC: at the end of run()'s handlers, after
// h_fused.inc (interp.cpp), where biron's nbody, 1.02x-1.05x master's
// in h_ref.inc, ran 1.01x (M7 round 9). Every other build: in h_ref.inc,
// between CONSTV and COPY, where mingw GCC on biron put every 2.0 kernel
// within 2.5% of master and here sha256 ran 1.12x (M7 round 7). Each
// build compiles exactly the code of the round that chose its place.
#if !defined(__clang__) && defined(__aarch64__)
#  define MEMXLATE 0
#elif !defined(__clang__) && defined(__x86_64__)
#  define MEMXLATE 2
#else
#  define MEMXLATE 1
#endif

#define MEMXENTRIES \
L_I32LOADM:         t0 = IR_I32LOADM;           goto memx;                  \
L_I64LOADM:         t0 = IR_I64LOADM;           goto memx;                  \
L_I32LOAD8SM:       t0 = IR_I32LOAD8SM;         goto memx;                  \
L_I32LOAD8UM:       t0 = IR_I32LOAD8UM;         goto memx;                  \
L_I32LOAD16SM:      t0 = IR_I32LOAD16SM;        goto memx;                  \
L_I32LOAD16UM:      t0 = IR_I32LOAD16UM;        goto memx;                  \
L_I64LOAD8SM:       t0 = IR_I64LOAD8SM;         goto memx;                  \
L_I64LOAD16SM:      t0 = IR_I64LOAD16SM;        goto memx;                  \
L_I64LOAD32SM:      t0 = IR_I64LOAD32SM;        goto memx;                  \
L_I32STOREM:        t0 = IR_I32STOREM;          goto memx;                  \
L_I64STOREM:        t0 = IR_I64STOREM;          goto memx;                  \
L_I32STORE8M:       t0 = IR_I32STORE8M;         goto memx;                  \
L_I32STORE16M:      t0 = IR_I32STORE16M;        goto memx;                  \
L_V128LOADM:        t0 = IR_V128LOADM;          goto memx;                  \
L_V128LOAD8X8SM:    t0 = IR_V128LOAD8X8SM;      goto memx;                  \
L_V128LOAD8X8UM:    t0 = IR_V128LOAD8X8UM;      goto memx;                  \
L_V128LOAD16X4SM:   t0 = IR_V128LOAD16X4SM;     goto memx;                  \
L_V128LOAD16X4UM:   t0 = IR_V128LOAD16X4UM;     goto memx;                  \
L_V128LOAD32X2SM:   t0 = IR_V128LOAD32X2SM;     goto memx;                  \
L_V128LOAD32X2UM:   t0 = IR_V128LOAD32X2UM;     goto memx;                  \
L_V128LOAD8SPLATM:  t0 = IR_V128LOAD8SPLATM;    goto memx;                  \
L_V128LOAD16SPLATM: t0 = IR_V128LOAD16SPLATM;   goto memx;                  \
L_V128LOAD32SPLATM: t0 = IR_V128LOAD32SPLATM;   goto memx;                  \
L_V128LOAD64SPLATM: t0 = IR_V128LOAD64SPLATM;   goto memx;                  \
L_V128LOAD32ZEROM:  t0 = IR_V128LOAD32ZEROM;    goto memx;                  \
L_V128LOAD64ZEROM:  t0 = IR_V128LOAD64ZEROM;    goto memx;                  \
L_V128STOREM:       t0 = IR_V128STOREM;         goto memx;                  \
L_V128LOAD8LANEM:   t0 = IR_V128LOAD8LANEM;     goto memx;                  \
L_V128LOAD16LANEM:  t0 = IR_V128LOAD16LANEM;    goto memx;                  \
L_V128LOAD32LANEM:  t0 = IR_V128LOAD32LANEM;    goto memx;                  \
L_V128LOAD64LANEM:  t0 = IR_V128LOAD64LANEM;    goto memx;                  \
L_V128STORE8LANEM:  t0 = IR_V128STORE8LANEM;    goto memx;                  \
L_V128STORE16LANEM: t0 = IR_V128STORE16LANEM;   goto memx;                  \
L_V128STORE32LANEM: t0 = IR_V128STORE32LANEM;   goto memx;                  \
L_V128STORE64LANEM: t0 = IR_V128STORE64LANEM;   goto memx;                  \
L_MEMSIZEM:         t0 = IR_MEMSIZEM;           goto memx;                  \
L_MEMGROWM:         t0 = IR_MEMGROWM;           goto memx;                  \
L_MEMFILLM:         t0 = IR_MEMFILLM;           goto memx;                  \
L_MEMCOPYM:         t0 = IR_MEMCOPYM;           goto memx;                  \
L_MEMINITM:         t0 = IR_MEMINITM;           goto memx;                  \
                                                                            \
  memx:                                                                     \
    t1 = (u64)memxop(inst, ip, fp, fuel, (i32)t0);                          \
    mem     = inst->mem0->base;                                             \
    memsize = inst->mem0->size;                                             \
    if ((i64)t1 < 0) goto memxfail;                                         \
    fuel = (i64)t1;                                                         \
    FUELPIN;                                                                \
    ip += irformats[irinfo[t0].format].cells;                               \
    ACCKILL;                                                                \
    CHAOS;                                                                  \
    DISPATCH;                                                               \
  memxfail:                                                                 \
    if ((i64)t1 > -64) TRAP((i32)-(i64)t1);                                 \
    pending = -64 - (i64)t1;                                                \
    goto refuel;

#if !MEMXLATE
MEMXENTRIES
#endif
