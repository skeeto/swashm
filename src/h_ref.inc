// h_ref.inc: table, reference, global, select and copy handlers
//
// Included by run() in interp.cpp. Handlers use run()'s registers, its
// scratch variables and its macros only, and follow §7.7. A label left
// at `goto unimplemented` traps with SWASHM_TRAP_INTERNAL. Owner: M2
// memref, whose helpers for the bulk ops go in bulk.cpp.
//
// Tables hold only checked words (§4.7), so CALLI follows them unchecked
// in tables the verifier knows are funcref tables (XK_FTABLE). To keep
// it so: TABLESET, TABLEFILL and TABLEGROW check words with funcword when
// the table's element type is in the func family; TABLECOPY and
// TABLEINIT compare the element type families (func, extern, exn) of
// their two sides and trap SWASHM_TRAP_INTERNAL on a mismatch, which only
// a translator bug can cause. TABLEGROW checks the limits, charges, then
// calls tablegrow, as MEMGROW does.
//
// This is free and unencumbered software released into the public domain.

L_TABLEGET: goto unimplemented;
L_TABLESET: goto unimplemented;
L_TABLESIZE: goto unimplemented;
L_TABLEGROW: goto unimplemented;
L_TABLEFILL: goto unimplemented;
L_TABLECOPY: goto unimplemented;
L_TABLEINIT: goto unimplemented;
L_ELEMDROP: goto unimplemented;
L_REFFUNC: goto unimplemented;
L_GLOBALGET: goto unimplemented;
L_GLOBALSET: goto unimplemented;
L_GLOBALGETV: goto unimplemented;
L_GLOBALSETV: goto unimplemented;
L_SELECT: goto unimplemented;
L_SELECTV: goto unimplemented;
L_CONST32: goto unimplemented;
L_CONST64: goto unimplemented;
L_CONSTV: goto unimplemented;
L_COPY: goto unimplemented;
L_MOVE: goto unimplemented;
