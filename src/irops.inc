// irops.inc: the IR op X-list (§6.2), one row per op, in fragments
//
// A row is IR(NAME, FORMAT, WIDTH, FLAGS):
//   NAME    the op: IR_NAME in defs.cpp's IrOp enum, L_NAME its handler
//           label in run()
//   FORMAT  the cell layout: FMT_FORMAT in defs.cpp's format table, which
//           also says which fields are slots, spans, costs or immediates
//   WIDTH   slots per value field (the format's 'v' roles): 1, or 2 for
//           a v128; scalar ('s') fields are always one slot
//   FLAGS   0, or an | of PRODUCES, TRAPS, CHARGES, BRANCH, TERMINATOR,
//           CALLS, STUB, ACCPUT, ACC<field>, LINKED, and the kinds of
//           the index immediates, X1<kind> and X2<kind> (defs.cpp)
//
// Names. An op that implements one Wasm instruction takes its mnemonic,
// uppercased, with '.' and '_' removed: i32.add is I32ADD, and
// i32.trunc_sat_f32_s is I32TRUNCSATF32S. Suffixes mark variants:
//   ...I    the right operand is an imm32 (DAI): I32ADDI, I64LTSI
//   ...K    the right operand is a float's imm64 bits (DAK): F64MULK
//   ...V    the v128 form of a width-1 op: GLOBALGETV, SELECTV. COPY
//           and RET1 have none: a v128 copies with MOVE and returns with
//           RETN, n = 2
//   ...M    the out-of-line memory-index form (M7, §11.4) of a load,
//           store, lane, size, grow or bulk op, for any memory but 0 or
//           for memory 0 with i64 addresses: I32LOADM, MEMSIZEM
//   ...64   on TABLE* and CALLI/TCALLI, the i64-table form, reading a
//           full 64-bit index (M7): TABLEGET64, CALLI64. Unlike the 64
//           of BR<relation>64, which means i64 operands
// Compare+branch ops are BR<relation>[64][I]: BRLTS compares two i32
// slots, BRLTS64 two i64 slots, and BRLTSI and BRLTS64I a slot against
// the imm16 in r.b (sign-extended). BRZ, BRNZ, BRZ64 and BRNZ64 test one
// slot against zero. Float compare+branch ops are BRF32<rel> and
// BRF64<rel>, K against a constant, with N<rel> the NaN-correct
// negations; BR<rel>IW compares with an imm32. Other superinstructions
// (irops_fused.inc) join their two ops' names: I32XORSHLI, F64MULADD (R:
// the temp on the right), BRADDNEI, and the address forms <mem>A (after
// an i32.add k) and <mem>X (after an i32.shl k): I32LOAD8UA, I64LOADX.
// The acc variants (irops_acc.inc) add _A and the field read from acc,
// one of A, B, C and D: I32ADD_AB, I32STORE_AD.
// A LINKED op, the linker's pick (§6.13), joins its two ops' names:
// I32LOAD8UBRTABLE, COPYCOPY.
// There is no SUBI: x - k is ADDI with -k. Ops with
// no single Wasm counterpart have descriptive names: MEMSIZE, MEMGROW,
// MEMFILL, MEMCOPY, MEMINIT, DATADROP, TABLE*, CONST32, CONST64, CONSTV,
// COPY, MOVE, FUEL, ENTER, EXIT, CANON*, and the call variants.
//
// One op serves several Wasm instructions when their bits agree, and the
// wasmops rows name the op each one uses:
//   I32WRAPI64     also i64.extend_i32_u (both zero-extend the low half),
//                  where the translator emits either (xsimple)
//   I32LOAD        also f32.load and i64.load32_u
//   I64LOAD        also f64.load
//   I32LOAD8U      also i64.load8_u; likewise I32LOAD16U
//   I32STORE       also f32.store and i64.store32
//   I64STORE       also f64.store
//   I32STORE8      also i64.store8; likewise I32STORE16
//   I64EQZ         also ref.is_null (null is the word 0)
//   CONSTV         also v128.const, once materialized
//   I32X4SPLAT     also f32x4.splat; I64X2SPLAT also f64x2.splat
//   I32X4EXTRACTLANE, I32X4REPLACELANE, I64X2EXTRACTLANE and
//   I64X2REPLACELANE also their f32x4 and f64x2 forms
// Reinterpretations need no op at all: their wasmops rows say IR_RETYPE.
//
// Each fragment has one owner per milestone (§12). Adding a row means
// adding its handler L_NAME to one of run()'s h_*.inc, or the label
// table in run() fails to compile: usually the matching one, but the acc
// ops are in h_int.inc, the tail calls (TCALLI64 too) in h_tail.inc,
// CALLI64 and TABLE*64 in h_ref.inc, M9's five entries where h_ctl.inc's
// REFPLACE expands them (h_ctl.inc or h_ref.inc), the M entries are
// h_mem.inc's MEMXENTRIES, expanded where MEMXLATE says (§11.4), and
// M10's THROW and THROWREF are h_exn.inc's (irops_exn.inc), M11's GC
// ops and their acc variants h_gc.inc's (irops_gc.inc, irops_gcacc.inc,
// last). The order of rows is the op numbering, which nothing outside
// one build depends on.
//
// This is free and unencumbered software released into the public domain.
#include "irops_ctl.inc"
#include "irops_int.inc"
#include "irops_float.inc"
#include "irops_mem.inc"
#include "irops_ref.inc"
#include "irops_simd.inc"
#include "irops_fused.inc"
#define ACC(op, f, format, flags) IR(op##_A##f, format, 1, flags|ACC##f)
#include "irops_acc.inc"
#undef ACC
#include "irops_exn.inc"
#include "irops_gc.inc"
#define ACC(op, f, format, flags) IR(op##_A##f, format, 1, flags|ACC##f)
#include "irops_gcacc.inc"
#undef ACC
