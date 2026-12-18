// wasmops.inc: the Wasm opcode X-list (§5.4, §6.2), one row per opcode
//
// A row is WASMOP(NAME, PREFIX, CODE, TEXT, IMM, SIG, FEATURE, IROP,
// IMMOP, CLASS):
//   NAME     WOP_NAME in defs.cpp's WasmOpIndex enum: the mnemonic,
//            uppercased, with '.' and '_' removed (SELECTT is the typed
//            select)
//   PREFIX   0 for a one-byte opcode, else the prefix byte (0xfb, 0xfc,
//            0xfd)
//   CODE     the opcode byte, or the u32 after the prefix
//   TEXT     the mnemonic, for messages and the disassembler
//   IMM      how its immediates decode: IMM_IMM in defs.cpp. MEMARGk is a
//            memarg whose alignment exponent may be at most k, and
//            MEMLANEk the same followed by a lane index below 16>>k
//   SIG      the operand and result types, "params:results", one letter
//            each: i i32, I i64, f f32, F f64, v v128. Empty when they are
//            not fixed (control, locals, globals, tables, references,
//            drop, select); the class's own code types those. A memory
//            or table operand typed i here is i64 for a 64-bit memory or
//            table (3.0, M7)
//   FEATURE  the SWASHM_F_ bit that enables it: MVP, POSTMVP, SIMD, or a
//            3.0 bit (TAILCALL, FUNCREFS, EXCEPTIONS, GC; RELAXEDSIMD under
//            0xFD)
//   IROP     the IR op the translator emits for it (IR_IROP), NONE when
//            its hook chooses (control, calls, locals, constants), or
//            RETYPE for a reinterpretation, which needs no IR
//   IMMOP    the variant with a constant right operand (imm32 or imm64),
//            or NONE. Integer subtraction has none: it becomes ADDI with
//            -k. Mirrored compares (k < x as x > k) are the translator's
//   CLASS    which code validates it (WC_CLASS): SIMPLE rows are checked
//            from SIG alone and call xsimple (xsimd under 0xFD); the
//            other classes have code of their own
//
// Rows are seeded from doc/research/opcodes.tsv and simd-ops.tsv. Agents
// append only to their own fragment (§12.1). The order of rows is the
// WOP_ numbering, which nothing outside one build depends on.
//
// This is free and unencumbered software released into the public domain.
#include "wasmops_core.inc"
#include "wasmops_ctl.inc"
#include "wasmops_simd.inc"
#include "wasmops_exn.inc"
#include "wasmops_gc.inc"
