// irops_mem.inc: IR ops for loads, stores, memory size and growth, bulk
//
// Rows IR(NAME, FORMAT, WIDTH, FLAGS); irops.inc explains the columns
// and the names. Owner: M2 memref, then M7 memh (the rows from M7's
// contract, §11.4).
//
// The 2.0 rows serve memory 0 with i32 addresses, on run()'s mem and
// memsize registers; MEMSIZE serves memory 0 of either address type.
// The M rows (M7) serve every other memory, and memory 0 when it has
// i64 addresses: each loads base, size and flags from inst->mems[k] on
// every execution, and reads an address, length or delta as u64 for an
// i64 memory, as (u32) for an i32 one, by the memory object's
// SWASHM_ADDR64. defs.cpp's irpick says which row the translator emits.
//   loads, stores   MEMX (LANEMEMX for lanes): fields as the 2.0 row's,
//                   cell 2 k the u64 offset, cell 3 w.lo the memory;
//                   trap SWASHM_TRAP_MEMORY unless addr + offset, without
//                   wrapping, plus the access size is within the size
//   MEMSIZEM        ri.d pages; ri.i memory (any but 0)
//   MEMGROWM        ri.d old pages or -1 (all ones for i64, 0xffffffff
//                   for i32), ri.a delta; ri.i memory. Checks the limits
//                   (max, the type's 2^16 or 2^48 pages, mempages)
//                   without overflow, charges 2048 per page, calls
//                   memgrow, then reloads mem and memsize from
//                   inst->mem0 always (§17), as MEMGROW does
//   MEMFILLM        r.a d, r.b value, r.c n; w.lo memory
//   MEMCOPYM        r.a d, r.b s, r.c n; w.lo dst, w.hi src memory: d
//                   by the dst's type, s by the src's, n as u64 only if
//                   both are i64 (the narrower type)
//   MEMINITM        r.a d, r.b s, r.c n; w.lo data, w.hi memory: d by
//                   the memory's type, s and n (u32) always
// Bulk ops charge n/32 after every bound check, as the 2.0 rows do, so
// both forms charge alike (§6.6).
//
// This is free and unencumbered software released into the public domain.
//  name        format width flags
IR(I32LOAD,    DAI,  1, PRODUCES|TRAPS|ACCPUT)       // also f32.load, i64.load32_u
IR(I64LOAD,    DAI,  1, PRODUCES|TRAPS|ACCPUT)       // also f64.load
IR(I32LOAD8S,  DAI,  1, PRODUCES|TRAPS)
IR(I32LOAD8U,  DAI,  1, PRODUCES|TRAPS|ACCPUT)       // also i64.load8_u
IR(I32LOAD16S, DAI,  1, PRODUCES|TRAPS)
IR(I32LOAD16U, DAI,  1, PRODUCES|TRAPS)              // also i64.load16_u
IR(I64LOAD8S,  DAI,  1, PRODUCES|TRAPS)
IR(I64LOAD16S, DAI,  1, PRODUCES|TRAPS)
IR(I64LOAD32S, DAI,  1, PRODUCES|TRAPS)
IR(I32STORE,   SAI,  1, TRAPS)                       // also f32.store, i64.store32
IR(I64STORE,   SAI,  1, TRAPS)                       // also f64.store
IR(I32STORE8,  SAI,  1, TRAPS)                       // also i64.store8
IR(I32STORE16, SAI,  1, TRAPS)                       // also i64.store16
IR(MEMSIZE,    DX,   1, PRODUCES|X1MEM)              // ri.d pages
IR(MEMGROW,    DX,   1, PRODUCES|CHARGES|X1MEM)      // ri.d old pages or -1, ri.a delta
IR(MEMFILL,    BULK, 1, CHARGES|TRAPS|X1MEM)         // r.a d, r.b value, r.c n
IR(MEMCOPY,    BULK, 1, CHARGES|TRAPS|X1MEM|X2MEM)   // r.a d, r.b s, r.c n; w.lo dst, w.hi src
IR(MEMINIT,    BULK, 1, CHARGES|TRAPS|X1DATA|X2MEM)  // r.a d, r.b s, r.c n
IR(DATADROP,   DX,   1, X1DATA)

// Linked only (LINKED, §6.13): linkcode's pick for an I32LOAD8U whose
// next instruction is a BRTABLE indexed by its r.d. Its cells are the
// load's: it loads and writes r.d, then runs that BRTABLE on the value
IR(I32LOAD8UBRTABLE, DAI, 1, PRODUCES|TRAPS|LINKED)

// M7: the M forms, as the header says; each 2.0 row's comment holds
IR(I32LOADM,          MEMX,     1, PRODUCES|TRAPS|X1MEM)
IR(I64LOADM,          MEMX,     1, PRODUCES|TRAPS|X1MEM)
IR(I32LOAD8SM,        MEMX,     1, PRODUCES|TRAPS|X1MEM)
IR(I32LOAD8UM,        MEMX,     1, PRODUCES|TRAPS|X1MEM)
IR(I32LOAD16SM,       MEMX,     1, PRODUCES|TRAPS|X1MEM)
IR(I32LOAD16UM,       MEMX,     1, PRODUCES|TRAPS|X1MEM)
IR(I64LOAD8SM,        MEMX,     1, PRODUCES|TRAPS|X1MEM)
IR(I64LOAD16SM,       MEMX,     1, PRODUCES|TRAPS|X1MEM)
IR(I64LOAD32SM,       MEMX,     1, PRODUCES|TRAPS|X1MEM)
IR(I32STOREM,         MEMX,     1, TRAPS|X1MEM)        // r.d the stored value
IR(I64STOREM,         MEMX,     1, TRAPS|X1MEM)
IR(I32STORE8M,        MEMX,     1, TRAPS|X1MEM)
IR(I32STORE16M,       MEMX,     1, TRAPS|X1MEM)
IR(V128LOADM,         MEMX,     2, PRODUCES|TRAPS|X1MEM)
IR(V128LOAD8X8SM,     MEMX,     2, PRODUCES|TRAPS|X1MEM)
IR(V128LOAD8X8UM,     MEMX,     2, PRODUCES|TRAPS|X1MEM)
IR(V128LOAD16X4SM,    MEMX,     2, PRODUCES|TRAPS|X1MEM)
IR(V128LOAD16X4UM,    MEMX,     2, PRODUCES|TRAPS|X1MEM)
IR(V128LOAD32X2SM,    MEMX,     2, PRODUCES|TRAPS|X1MEM)
IR(V128LOAD32X2UM,    MEMX,     2, PRODUCES|TRAPS|X1MEM)
IR(V128LOAD8SPLATM,   MEMX,     2, PRODUCES|TRAPS|X1MEM)
IR(V128LOAD16SPLATM,  MEMX,     2, PRODUCES|TRAPS|X1MEM)
IR(V128LOAD32SPLATM,  MEMX,     2, PRODUCES|TRAPS|X1MEM)
IR(V128LOAD64SPLATM,  MEMX,     2, PRODUCES|TRAPS|X1MEM)
IR(V128LOAD32ZEROM,   MEMX,     2, PRODUCES|TRAPS|X1MEM)
IR(V128LOAD64ZEROM,   MEMX,     2, PRODUCES|TRAPS|X1MEM)
IR(V128STOREM,        MEMX,     2, TRAPS|X1MEM)        // r.d the stored v128
IR(V128LOAD8LANEM,    LANEMEMX, 2, PRODUCES|TRAPS|X1MEM)
IR(V128LOAD16LANEM,   LANEMEMX, 2, PRODUCES|TRAPS|X1MEM)
IR(V128LOAD32LANEM,   LANEMEMX, 2, PRODUCES|TRAPS|X1MEM)
IR(V128LOAD64LANEM,   LANEMEMX, 2, PRODUCES|TRAPS|X1MEM)
IR(V128STORE8LANEM,   LANEMEMX, 2, TRAPS|X1MEM)        // r.d 0
IR(V128STORE16LANEM,  LANEMEMX, 2, TRAPS|X1MEM)
IR(V128STORE32LANEM,  LANEMEMX, 2, TRAPS|X1MEM)
IR(V128STORE64LANEM,  LANEMEMX, 2, TRAPS|X1MEM)
IR(MEMSIZEM,          DX,       1, PRODUCES|X1MEM)
IR(MEMGROWM,          DX,       1, PRODUCES|CHARGES|X1MEM)
IR(MEMFILLM,          BULK,     1, CHARGES|TRAPS|X1MEM)
IR(MEMCOPYM,          BULK,     1, CHARGES|TRAPS|X1MEM|X2MEM)
IR(MEMINITM,          BULK,     1, CHARGES|TRAPS|X1DATA|X2MEM)
