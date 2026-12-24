// irops_ref.inc: IR ops for tables, references, globals, select, copies
//
// Rows IR(NAME, FORMAT, WIDTH, FLAGS); irops.inc explains the columns
// and the names. Owner: M2 memref, then M7 memh (the rows from M7's
// contract, §11.4), then M9 refx (REFASNN, from M9's contract, §11.6).
//
// The 64 rows (M7) serve tables with i64 addresses, which irpick in
// defs.cpp picks; the 2.0 rows keep their (u32) reads for i32 tables,
// and TABLESIZE serves both. "By the type" below means the table
// object's SWASHM_ADDR64. A table never holds 2^32 or more elements,
// whatever conf.tableelems says (store.cpp refuses more, M7), so an i64
// index or length of 2^32 or more is out of bounds wherever an i32 one
// would be.
//   TABLEGET64, TABLESET64   as TABLEGET and TABLESET, ri.a read as u64
//   TABLEGROW64              r.d old size or -1 as all ones (i64), r.a
//                            init, r.b n (u64); w.lo table
//   TABLEFILL64              r.a i, r.b value, r.c n, i and n u64
//   TABLECOPY64              any table.copy with an i64 side: r.a d by
//                            the dst's type, r.b s by the src's, r.c n
//                            as u64 only if both are i64 (the narrower
//                            type); w.lo dst, w.hi src
//   TABLEINIT64              r.a d (u64), r.b s and r.c n (u32); w.lo
//                            elem, w.hi table
// Each charges as its 2.0 row does (n/4), after the same checks.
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
IR(SELECT,     SEL,  1, PRODUCES|ACCPUT)                 // r.c != 0 ? r.a : r.b
IR(SELECTV,    SEL,  2, PRODUCES)
IR(CONST32,    DI,   1, PRODUCES)                        // ri.i, zero-extended
IR(CONST64,    DK,   1, PRODUCES)
IR(CONSTV,     DV,   2, PRODUCES)                        // also v128.const
IR(COPY,       DA,   1, PRODUCES)
IR(MOVE,       MOVE, 1, PRODUCES)                        // r.b slots from r.a to r.d, memmove

// Linked only (LINKED, §6.13): linkcode's pick for a COPY whose next
// instruction is a COPY. Its cells are the first's: it copies r.a to r.d,
// then runs that second COPY, which may read the slot just written
IR(COPYCOPY,   DA,   1, PRODUCES|LINKED)

// M7: the 64 forms, as the header says
IR(TABLEGET64,  DX,   1, PRODUCES|TRAPS|X1TABLE)
IR(TABLESET64,  DX,   1, TRAPS|X1TABLE)
IR(TABLEGROW64, BULK, 1, PRODUCES|CHARGES|TRAPS|X1TABLE)
IR(TABLEFILL64, BULK, 1, CHARGES|TRAPS|X1TABLE)
IR(TABLECOPY64, BULK, 1, CHARGES|TRAPS|X1TABLE|X2TABLE)
IR(TABLEINIT64, BULK, 1, CHARGES|TRAPS|X1ELEM|X2TABLE)

// M9: ref.as_non_null. r.a the reference, which stays where it is: the
// result keeps the operand's location, as a reinterpretation does. Null
// traps SWASHM_TRAP_NULLREF
IR(REFASNN,     A,    1, TRAPS)
