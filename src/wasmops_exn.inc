// wasmops_exn.inc: Wasm opcodes: exception handling (M10, §11.7)
//
// Rows WASMOP(NAME, PREFIX, CODE, TEXT, IMM, SIG, FEATURE, IROP, IMMOP,
// CLASS); wasmops.inc explains the columns. Their FEATURE is EXCEPTIONS
// and their CLASS EXN: valid.cpp hands them to validexn (valid_exn.cpp),
// which decodes TAG (a tag index) and TRYTABLE (a block type, then
// vec(catch)) itself; module.cpp's walker decodes them too, and counts
// try_table as a block opener. Owner: M10 exnfront (the rows from M10's
// contract). Legacy exception handling (try 0x06, catch 0x07, rethrow
// 0x09, delegate 0x18, catch_all 0x19) is not supported (§0.1): those
// stay "illegal opcode".
//
// This is free and unencumbered software released into the public domain.
//     name          prefix code  text             imm        sig  feature     irop      immop class
WASMOP(THROW,        0,     0x08, "throw",         TAG,       "",  EXCEPTIONS, THROW,    NONE, EXN)
WASMOP(THROWREF,     0,     0x0a, "throw_ref",     NONE,      "",  EXCEPTIONS, THROWREF, NONE, EXN)
WASMOP(TRYTABLE,     0,     0x1f, "try_table",     TRYTABLE,  "",  EXCEPTIONS, NONE,     NONE, EXN)
