// irops_acc.inc: IR ops reading an operand from the accumulator (§6.10)
//
// Rows ACC(OP, FIELD, FORMAT, FLAGS), each the IR op OP_A<FIELD>
// (irops.inc): OP's format and flags, plus ACC<FIELD>, which defs.cpp
// checks. The variant does what OP does, but reads cell 1's field FIELD
// (A, B, C, or D for a store's value) from run()'s acc register
// instead of its slot.
//
// acc is write-through: an ACCPUT op, a width-1 producer that never
// charges, writes its result to acc as well as to its slot. When the
// instruction just before a variant is an ACCPUT op whose destination
// is the variant's FIELD, with no label bound between them, the slot and
// acc hold the same bits, so either read is exact. The translator picks
// the variant then, under §6.4 rule 5's conditions, and never in plain
// mode. The verifier checks the same: the previous instruction is an
// ACCPUT op writing that slot, and the variant is no branch target,
// call return or function entry. A variant never charges, so a refuel
// never reruns one with acc from elsewhere.
//
// On 32-bit hosts acc would take two registers: there the variants read
// their slot after all, acc is dead, and the compiler drops it (§7.2).
//
// The ops are the 36 hottest consumers of the kernels' profiles, without
// SELECT (its fusion is §10.3's queue item 2), and I64STORE2, whose
// first store memops feeds from acc. Owner: M5 fused. Last, SELECT_AC
// (speed review 2026-12-15): heapsort's selects follow the compare
// that makes their condition. It keeps SELECT's branch.
//
// This is free and unencumbered software released into the public domain.
//  op            field format flags
ACC(I32LTU,      A, DAB,  PRODUCES|ACCPUT)
ACC(I32LTU,      B, DAB,  PRODUCES|ACCPUT)
ACC(I32ADD,      A, DAB,  PRODUCES|ACCPUT)
ACC(I32ADD,      B, DAB,  PRODUCES|ACCPUT)
ACC(I32MUL,      A, DAB,  PRODUCES|ACCPUT)
ACC(I32MUL,      B, DAB,  PRODUCES|ACCPUT)
ACC(I32AND,      A, DAB,  PRODUCES|ACCPUT)
ACC(I32AND,      B, DAB,  PRODUCES|ACCPUT)
ACC(I32XOR,      A, DAB,  PRODUCES|ACCPUT)
ACC(I32XOR,      B, DAB,  PRODUCES|ACCPUT)
ACC(I32ADDI,     A, DAI,  PRODUCES|ACCPUT)
ACC(I32ANDI,     A, DAI,  PRODUCES|ACCPUT)
ACC(I32ORI,      A, DAI,  PRODUCES|ACCPUT)
ACC(I32SHLI,     A, DAI,  PRODUCES|ACCPUT)
ACC(I32SHRUI,    A, DAI,  PRODUCES|ACCPUT)
ACC(I32ROTLI,    A, DAI,  PRODUCES|ACCPUT)
ACC(I64MUL,      A, DAB,  PRODUCES|ACCPUT)
ACC(I64MUL,      B, DAB,  PRODUCES|ACCPUT)
ACC(I64ANDI,     A, DAI,  PRODUCES|ACCPUT)
ACC(I64ROTLI,    A, DAI,  PRODUCES|ACCPUT)
ACC(F64SQRT,     A, DA,   PRODUCES|ACCPUT)
ACC(F64ADD,      A, DAB,  PRODUCES|ACCPUT)
ACC(F64ADD,      B, DAB,  PRODUCES|ACCPUT)
ACC(F64SUB,      A, DAB,  PRODUCES|ACCPUT)
ACC(F64SUB,      B, DAB,  PRODUCES|ACCPUT)
ACC(F64MUL,      A, DAB,  PRODUCES|ACCPUT)
ACC(F64MUL,      B, DAB,  PRODUCES|ACCPUT)
ACC(F64DIV,      A, DAB,  PRODUCES|ACCPUT)
ACC(F64DIV,      B, DAB,  PRODUCES|ACCPUT)
ACC(F64ADDK,     A, DAK,  PRODUCES|ACCPUT)
ACC(F64MULK,     A, DAK,  PRODUCES|ACCPUT)
ACC(I32LOAD,     A, DAI,  PRODUCES|TRAPS|ACCPUT)
ACC(I64LOAD,     A, DAI,  PRODUCES|TRAPS|ACCPUT)
ACC(I32LOAD8U,   A, DAI,  PRODUCES|TRAPS|ACCPUT)
ACC(I32STORE,    A, SAI,  TRAPS)
ACC(I32STORE,    D, SAI,  TRAPS)
ACC(I64STORE,    A, SAI,  TRAPS)
ACC(I64STORE,    D, SAI,  TRAPS)
ACC(I32STORE8,   A, SAI,  TRAPS)
ACC(I32STORE8,   D, SAI,  TRAPS)
ACC(I32ADDSHLI,  A, DABI, PRODUCES|ACCPUT)
ACC(I32ADDSHLI,  B, DABI, PRODUCES|ACCPUT)
ACC(I32XORSHLI,  A, DABI, PRODUCES|ACCPUT)
ACC(I32XORSHLI,  B, DABI, PRODUCES|ACCPUT)
ACC(I32XORSHRUI, A, DABI, PRODUCES|ACCPUT)
ACC(I32XORSHRUI, B, DABI, PRODUCES|ACCPUT)
ACC(I32XORROTLI, A, DABI, PRODUCES|ACCPUT)
ACC(I32XORROTLI, B, DABI, PRODUCES|ACCPUT)
ACC(I32LOADA,    A, DAI,  PRODUCES|TRAPS|ACCPUT)
ACC(I64LOADA,    A, DAI,  PRODUCES|TRAPS|ACCPUT)
ACC(I32LOADX,    A, DASI, PRODUCES|TRAPS|ACCPUT)
ACC(F64MULADDR,  A, DABC, PRODUCES|ACCPUT)
ACC(F64MULADDR,  B, DABC, PRODUCES|ACCPUT)
ACC(F64MULADDR,  C, DABC, PRODUCES|ACCPUT)
ACC(F64MULSUBR,  A, DABC, PRODUCES|ACCPUT)
ACC(F64MULSUBR,  B, DABC, PRODUCES|ACCPUT)
ACC(F64MULSUBR,  C, DABC, PRODUCES|ACCPUT)
ACC(I64STORE2,   D, SAI,  TRAPS)
ACC(SELECT,      C, SEL,  PRODUCES|ACCPUT)
