// irops_ref.inc: IR ops for tables, references, globals, select, copies
//
// Rows IR(NAME, FORMAT, WIDTH, FLAGS); irops.inc explains the columns
// and the names. Owner: M2 memref.
//
// This is free and unencumbered software released into the public domain.
//  name        format width flags
IR(TABLEGET,   DX,   1, PRODUCES|TRAPS|X1TABLE)          // ri.d value, ri.a index
IR(TABLESET,   DX,   1, TRAPS|X1TABLE)                   // ri.d value (a source), ri.a index
IR(TABLESIZE,  DX,   1, PRODUCES|X1TABLE)
IR(TABLEGROW,  BULK, 1, PRODUCES|CHARGES|TRAPS|X1TABLE)  // r.d old size or -1, r.a init, r.b n
IR(TABLEFILL,  BULK, 1, CHARGES|TRAPS|X1TABLE)           // r.a i, r.b value, r.c n
IR(TABLECOPY,  BULK, 1, CHARGES|TRAPS|X1TABLE|X2TABLE)   // r.a d, r.b s, r.c n; w.lo dst, w.hi src
IR(TABLEINIT,  BULK, 1, CHARGES|TRAPS|X1ELEM|X2TABLE)    // r.a d, r.b s, r.c n
IR(ELEMDROP,   DX,   1, X1ELEM)
IR(REFFUNC,    DX,   1, PRODUCES|X1FUNC)
IR(GLOBALGET,  DX,   1, PRODUCES|X1GLOBAL)
IR(GLOBALSET,  DX,   1, X1GLOBAL)                        // ri.d value (a source)
IR(GLOBALGETV, DX,   2, PRODUCES|X1GLOBAL)
IR(GLOBALSETV, DX,   2, X1GLOBAL)
IR(SELECT,     SEL,  1, PRODUCES)                        // r.c != 0 ? r.a : r.b
IR(SELECTV,    SEL,  2, PRODUCES)
IR(CONST32,    DI,   1, PRODUCES)                        // ri.i, zero-extended
IR(CONST64,    DK,   1, PRODUCES)
IR(CONSTV,     DV,   2, PRODUCES)                        // also v128.const
IR(COPY,       DA,   1, PRODUCES)
IR(MOVE,       MOVE, 1, PRODUCES)                        // r.b slots from r.a to r.d, memmove
