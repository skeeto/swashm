// irops_mem.inc: IR ops for loads, stores, memory size and growth, bulk
//
// Rows IR(NAME, FORMAT, WIDTH, FLAGS); irops.inc explains the columns
// and the names. Owner: M2 memref.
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
