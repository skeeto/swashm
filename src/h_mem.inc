// h_mem.inc: memory handlers
//
// Included by run() in interp.cpp. Handlers use run()'s registers, its
// scratch variables and its macros only, and follow §7.7. A label left
// at `goto unimplemented` traps with SWASHM_TRAP_INTERNAL. Owner: M2
// memref, whose helpers for the bulk ops go in bulk.cpp.
//
// MEMGROW checks the limits first, then charges, then calls memgrow,
// which only allocates (§6.6): a grow that the limits refuse costs only
// the instruction.
//
// This is free and unencumbered software released into the public domain.

L_I32LOAD: goto unimplemented;
L_I64LOAD: goto unimplemented;
L_I32LOAD8S: goto unimplemented;
L_I32LOAD8U: goto unimplemented;
L_I32LOAD16S: goto unimplemented;
L_I32LOAD16U: goto unimplemented;
L_I64LOAD8S: goto unimplemented;
L_I64LOAD16S: goto unimplemented;
L_I64LOAD32S: goto unimplemented;
L_I32STORE: goto unimplemented;
L_I64STORE: goto unimplemented;
L_I32STORE8: goto unimplemented;
L_I32STORE16: goto unimplemented;
L_MEMSIZE: goto unimplemented;
L_MEMGROW: goto unimplemented;
L_MEMFILL: goto unimplemented;
L_MEMCOPY: goto unimplemented;
L_MEMINIT: goto unimplemented;
L_DATADROP: goto unimplemented;
