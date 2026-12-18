// wasmops_gc.inc: Wasm opcodes: GC (M11, §11.8)
//
// Rows WASMOP(NAME, PREFIX, CODE, TEXT, IMM, SIG, FEATURE, IROP, IMMOP,
// CLASS); wasmops.inc explains the columns. Every 0xFB opcode of 3.0
// and ref.eq (0xD3). Their FEATURE is GC and their CLASS GC: valid.cpp
// hands them to validgc (valid_gc.cpp), which decodes the immediates
// itself; module.cpp's walker decodes them too (the IMM kinds below,
// defs.cpp). IROP is NONE: the hooks (xgc, xcast, xbrcast) pick the IR.
// Without GC in the mask, 0xFB and ref.eq keep 3.0's SWASHM_LIMIT
// "unsupported feature: gc" under FUNCREFS and "illegal opcode" under
// 2.0 (§5.6), checked before any row is looked up. Owner: M11 valid.
//
// This is free and unencumbered software released into the public domain.
//     name            prefix code  text                  imm        sig feature irop  immop class
WASMOP(REFEQ,          0,     0xd3, "ref.eq",             NONE,      "", GC,     NONE, NONE, GC)
WASMOP(STRUCTNEW,      0xfb,  0x00, "struct.new",         TYPE,      "", GC,     NONE, NONE, GC)
WASMOP(STRUCTNEWDEFAULT, 0xfb, 0x01, "struct.new_default", TYPE,     "", GC,     NONE, NONE, GC)
WASMOP(STRUCTGET,      0xfb,  0x02, "struct.get",         FIELD,     "", GC,     NONE, NONE, GC)
WASMOP(STRUCTGETS,     0xfb,  0x03, "struct.get_s",       FIELD,     "", GC,     NONE, NONE, GC)
WASMOP(STRUCTGETU,     0xfb,  0x04, "struct.get_u",       FIELD,     "", GC,     NONE, NONE, GC)
WASMOP(STRUCTSET,      0xfb,  0x05, "struct.set",         FIELD,     "", GC,     NONE, NONE, GC)
WASMOP(ARRAYNEW,       0xfb,  0x06, "array.new",          TYPE,      "", GC,     NONE, NONE, GC)
WASMOP(ARRAYNEWDEFAULT, 0xfb, 0x07, "array.new_default",  TYPE,      "", GC,     NONE, NONE, GC)
WASMOP(ARRAYNEWFIXED,  0xfb,  0x08, "array.new_fixed",    TYPENUM,   "", GC,     NONE, NONE, GC)
WASMOP(ARRAYNEWDATA,   0xfb,  0x09, "array.new_data",     TYPEDATA,  "", GC,     NONE, NONE, GC)
WASMOP(ARRAYNEWELEM,   0xfb,  0x0a, "array.new_elem",     TYPEELEM,  "", GC,     NONE, NONE, GC)
WASMOP(ARRAYGET,       0xfb,  0x0b, "array.get",          TYPE,      "", GC,     NONE, NONE, GC)
WASMOP(ARRAYGETS,      0xfb,  0x0c, "array.get_s",        TYPE,      "", GC,     NONE, NONE, GC)
WASMOP(ARRAYGETU,      0xfb,  0x0d, "array.get_u",        TYPE,      "", GC,     NONE, NONE, GC)
WASMOP(ARRAYSET,       0xfb,  0x0e, "array.set",          TYPE,      "", GC,     NONE, NONE, GC)
WASMOP(ARRAYLEN,       0xfb,  0x0f, "array.len",          NONE,      "", GC,     NONE, NONE, GC)
WASMOP(ARRAYFILL,      0xfb,  0x10, "array.fill",         TYPE,      "", GC,     NONE, NONE, GC)
WASMOP(ARRAYCOPY,      0xfb,  0x11, "array.copy",         TYPETYPE,  "", GC,     NONE, NONE, GC)
WASMOP(ARRAYINITDATA,  0xfb,  0x12, "array.init_data",    TYPEDATA,  "", GC,     NONE, NONE, GC)
WASMOP(ARRAYINITELEM,  0xfb,  0x13, "array.init_elem",    TYPEELEM,  "", GC,     NONE, NONE, GC)
WASMOP(REFTEST,        0xfb,  0x14, "ref.test",           HEAPTYPE,  "", GC,     NONE, NONE, GC)
WASMOP(REFTESTNULL,    0xfb,  0x15, "ref.test",           HEAPTYPE,  "", GC,     NONE, NONE, GC)
WASMOP(REFCAST,        0xfb,  0x16, "ref.cast",           HEAPTYPE,  "", GC,     NONE, NONE, GC)
WASMOP(REFCASTNULL,    0xfb,  0x17, "ref.cast",           HEAPTYPE,  "", GC,     NONE, NONE, GC)
WASMOP(BRONCAST,       0xfb,  0x18, "br_on_cast",         BRCAST,    "", GC,     NONE, NONE, GC)
WASMOP(BRONCASTFAIL,   0xfb,  0x19, "br_on_cast_fail",    BRCAST,    "", GC,     NONE, NONE, GC)
WASMOP(ANYCONVERTEXTERN, 0xfb, 0x1a, "any.convert_extern", NONE,     "", GC,     NONE, NONE, GC)
WASMOP(EXTERNCONVERTANY, 0xfb, 0x1b, "extern.convert_any", NONE,     "", GC,     NONE, NONE, GC)
WASMOP(REFI31,         0xfb,  0x1c, "ref.i31",            NONE,      "", GC,     NONE, NONE, GC)
WASMOP(I31GETS,        0xfb,  0x1d, "i31.get_s",          NONE,      "", GC,     NONE, NONE, GC)
WASMOP(I31GETU,        0xfb,  0x1e, "i31.get_u",          NONE,      "", GC,     NONE, NONE, GC)
