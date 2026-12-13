// wasmops_ctl.inc: Wasm opcodes: control and calls
//
// Rows WASMOP(NAME, PREFIX, CODE, TEXT, IMM, SIG, FEATURE, IROP, IMMOP,
// CLASS); wasmops.inc explains the columns. Owner: M1 valid; M6 tail
// adds return_call and return_call_indirect; M9's contract call_ref,
// return_call_ref, br_on_null and br_on_non_null (§11.6). Their FEATURE
// is FUNCREFS; return_call_ref needs TAILCALL too, which its decoders
// check (§5.6).
//
// This is free and unencumbered software released into the public domain.
//     name          prefix code  text             imm        sig  feature irop  immop class
WASMOP(UNREACHABLE,  0,     0x00, "unreachable",   NONE,      "",  MVP,    TRAP, NONE, CONTROL)
WASMOP(NOP,          0,     0x01, "nop",           NONE,      ":", MVP,    NONE, NONE, SIMPLE)
WASMOP(BLOCK,        0,     0x02, "block",         BLOCKTYPE, "",  MVP,    NONE, NONE, CONTROL)
WASMOP(LOOP,         0,     0x03, "loop",          BLOCKTYPE, "",  MVP,    NONE, NONE, CONTROL)
WASMOP(IF,           0,     0x04, "if",            BLOCKTYPE, "",  MVP,    NONE, NONE, CONTROL)
WASMOP(ELSE,         0,     0x05, "else",          NONE,      "",  MVP,    NONE, NONE, CONTROL)
WASMOP(END,          0,     0x0b, "end",           NONE,      "",  MVP,    NONE, NONE, CONTROL)
WASMOP(BR,           0,     0x0c, "br",            LABEL,     "",  MVP,    NONE, NONE, CONTROL)
WASMOP(BRIF,         0,     0x0d, "br_if",         LABEL,     "",  MVP,    NONE, NONE, CONTROL)
WASMOP(BRTABLE,      0,     0x0e, "br_table",      BRTABLE,   "",  MVP,    NONE, NONE, CONTROL)
WASMOP(RETURN,       0,     0x0f, "return",        NONE,      "",  MVP,    NONE, NONE, CONTROL)
WASMOP(CALL,         0,     0x10, "call",          FUNC,      "",  MVP,    NONE, NONE, CALL)
WASMOP(CALLINDIRECT, 0,     0x11, "call_indirect", CALLI,     "",  MVP,    NONE, NONE, CALL)
WASMOP(RETURNCALL,   0,     0x12, "return_call",   FUNC,      "",  TAILCALL, NONE, NONE, CALL)
WASMOP(RETURNCALLINDIRECT, 0, 0x13, "return_call_indirect", CALLI, "", TAILCALL, NONE, NONE, CALL)
WASMOP(CALLREF,      0,     0x14, "call_ref",      TYPE,      "",  FUNCREFS, NONE, NONE, CALL)
WASMOP(RETURNCALLREF, 0,    0x15, "return_call_ref", TYPE,    "",  FUNCREFS, NONE, NONE, CALL)
WASMOP(BRONNULL,     0,     0xd5, "br_on_null",    LABEL,     "",  FUNCREFS, NONE, NONE, CONTROL)
WASMOP(BRONNONNULL,  0,     0xd6, "br_on_non_null", LABEL,    "",  FUNCREFS, NONE, NONE, CONTROL)
