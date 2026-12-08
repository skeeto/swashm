// irops_fused.inc: IR ops for superinstructions (§6.10)
//
// Rows IR(NAME, FORMAT, WIDTH, FLAGS); irops.inc explains the columns
// and the names. Every op here replaces two plain ones, the producer of
// a temp and its one consumer, by the in-place rewrite of the producer
// (§6.4 rule 5, §6.10), so plain mode never emits one. Owner: M5 fused;
// pulled into M2 by the G-perf work (§17).
//
// Float compare+branch (§6.10 row 8): BRF32<rel> and BRF64<rel> compare
// two slots (BRC), the K forms a slot against cell 2's k (BRCK), and
// branch when the relation holds. The N relations are negations, taken
// when the relation does not hold, NaN included: NLT is !(a < b), never
// a >= b. eq and ne negate each other exactly. The order eq ne lt gt le
// ge nlt ngt nle nge is xlat.cpp's.
//
// i32 compare against an imm32 + branch: BR<rel>IW, like BR<rel>I but
// with the immediate in cell 2's k (BRCK), its low 32 bits, for those
// that don't fit the imm16.
//
// i32.add k then a branch on its result: BRADDNEI is d = a + k, then
// branch when d != the imm16 r.b (BRAI), so also br_if on d itself, imm
// 0; BRADDNE compares d with slot r.b (BRAS), which is never d. k is
// cell 2's w.lo. The add writes d after the charge, so a refuel reruns
// it whole; both edges see d written.
//
// Shift then ALU, for integers: I32<op><shift>I is d = b op (a shift c),
// r.c the count (DABI), for the commutative op of add, and, or, xor and
// the shifts shl, shr_s, shr_u, rotl; rotr k is rotl -k.
//
// Address fusion (§6.10 row 7): a load or store whose address is the
// temp the last instruction produced. <mem>A, after i32.add k, with
// memarg offset 0: the address is (u32)(a + k), k in ri.i (DAI, SAI). The
// add wraps at 2^32, so k never joins the offset (§6.8). <mem>X, after
// i32.shl k: the address is (u32)(a << k) plus the u32 offset (DASI).
//
// f64 chains: F64<op1><op2> is d = (a op1 b) op2 c, and the R form d = c
// op2 (a op1 b), for op1 and op2 of add, sub and mul, each rounded on
// its own: there is no contraction (§1.3), and operands keep their order,
// which decides which NaN payload propagates.
//
// A COPY then an unconditional br that moves nothing: BRCOPY is r.d =
// r.a, then the branch (BRDA), local.set before a back edge. COPY is
// free, so it charges what BR does, then copies. It is near the end: in
// the middle of the list, the handler layout it moved cost GCC more than
// the fusion saved.
//
// Two i64 stores of one value slot off one address slot, the second
// 8 bytes below the first, as clang lowers a small memset: I64STORE2
// stores r.d at ea + 8, then at ea, ea the address plus ri.i, the
// second store's offset. One check of ea + 16 covers both, and fails
// exactly when the first store's check does, which writes nothing and
// takes the first store's offset map entry. Last, after BRCOPY; under
// GCC off AArch64 the handler of its acc variant, I64STORE2_AD, is in
// h_mem.inc by I64STORE_AD's instead (h_fused.inc says why).
//
// This is free and unencumbered software released into the public domain.
//  name          format width flags
IR(BRF32EQ,      BRC,  1, BRANCH|CHARGES)
IR(BRF32NE,      BRC,  1, BRANCH|CHARGES)
IR(BRF32LT,      BRC,  1, BRANCH|CHARGES)
IR(BRF32GT,      BRC,  1, BRANCH|CHARGES)
IR(BRF32LE,      BRC,  1, BRANCH|CHARGES)
IR(BRF32GE,      BRC,  1, BRANCH|CHARGES)
IR(BRF32NLT,     BRC,  1, BRANCH|CHARGES)
IR(BRF32NGT,     BRC,  1, BRANCH|CHARGES)
IR(BRF32NLE,     BRC,  1, BRANCH|CHARGES)
IR(BRF32NGE,     BRC,  1, BRANCH|CHARGES)
IR(BRF64EQ,      BRC,  1, BRANCH|CHARGES)
IR(BRF64NE,      BRC,  1, BRANCH|CHARGES)
IR(BRF64LT,      BRC,  1, BRANCH|CHARGES)
IR(BRF64GT,      BRC,  1, BRANCH|CHARGES)
IR(BRF64LE,      BRC,  1, BRANCH|CHARGES)
IR(BRF64GE,      BRC,  1, BRANCH|CHARGES)
IR(BRF64NLT,     BRC,  1, BRANCH|CHARGES)
IR(BRF64NGT,     BRC,  1, BRANCH|CHARGES)
IR(BRF64NLE,     BRC,  1, BRANCH|CHARGES)
IR(BRF64NGE,     BRC,  1, BRANCH|CHARGES)
IR(BRF32EQK,     BRCK, 1, BRANCH|CHARGES)
IR(BRF32NEK,     BRCK, 1, BRANCH|CHARGES)
IR(BRF32LTK,     BRCK, 1, BRANCH|CHARGES)
IR(BRF32GTK,     BRCK, 1, BRANCH|CHARGES)
IR(BRF32LEK,     BRCK, 1, BRANCH|CHARGES)
IR(BRF32GEK,     BRCK, 1, BRANCH|CHARGES)
IR(BRF32NLTK,    BRCK, 1, BRANCH|CHARGES)
IR(BRF32NGTK,    BRCK, 1, BRANCH|CHARGES)
IR(BRF32NLEK,    BRCK, 1, BRANCH|CHARGES)
IR(BRF32NGEK,    BRCK, 1, BRANCH|CHARGES)
IR(BRF64EQK,     BRCK, 1, BRANCH|CHARGES)
IR(BRF64NEK,     BRCK, 1, BRANCH|CHARGES)
IR(BRF64LTK,     BRCK, 1, BRANCH|CHARGES)
IR(BRF64GTK,     BRCK, 1, BRANCH|CHARGES)
IR(BRF64LEK,     BRCK, 1, BRANCH|CHARGES)
IR(BRF64GEK,     BRCK, 1, BRANCH|CHARGES)
IR(BRF64NLTK,    BRCK, 1, BRANCH|CHARGES)
IR(BRF64NGTK,    BRCK, 1, BRANCH|CHARGES)
IR(BRF64NLEK,    BRCK, 1, BRANCH|CHARGES)
IR(BRF64NGEK,    BRCK, 1, BRANCH|CHARGES)
IR(BREQIW,       BRCK, 1, BRANCH|CHARGES)
IR(BRNEIW,       BRCK, 1, BRANCH|CHARGES)
IR(BRLTSIW,      BRCK, 1, BRANCH|CHARGES)
IR(BRLTUIW,      BRCK, 1, BRANCH|CHARGES)
IR(BRGTSIW,      BRCK, 1, BRANCH|CHARGES)
IR(BRGTUIW,      BRCK, 1, BRANCH|CHARGES)
IR(BRLESIW,      BRCK, 1, BRANCH|CHARGES)
IR(BRLEUIW,      BRCK, 1, BRANCH|CHARGES)
IR(BRGESIW,      BRCK, 1, BRANCH|CHARGES)
IR(BRGEUIW,      BRCK, 1, BRANCH|CHARGES)
IR(BRADDNEI,     BRAI, 1, BRANCH|CHARGES)
IR(BRADDNE,      BRAS, 1, BRANCH|CHARGES)
IR(I32ADDSHLI,   DABI, 1, PRODUCES|ACCPUT)
IR(I32ADDSHRSI,  DABI, 1, PRODUCES)
IR(I32ADDSHRUI,  DABI, 1, PRODUCES)
IR(I32ADDROTLI,  DABI, 1, PRODUCES)
IR(I32ANDSHLI,   DABI, 1, PRODUCES)
IR(I32ANDSHRSI,  DABI, 1, PRODUCES)
IR(I32ANDSHRUI,  DABI, 1, PRODUCES)
IR(I32ANDROTLI,  DABI, 1, PRODUCES)
IR(I32ORSHLI,    DABI, 1, PRODUCES)
IR(I32ORSHRSI,   DABI, 1, PRODUCES)
IR(I32ORSHRUI,   DABI, 1, PRODUCES)
IR(I32ORROTLI,   DABI, 1, PRODUCES)
IR(I32XORSHLI,   DABI, 1, PRODUCES|ACCPUT)
IR(I32XORSHRSI,  DABI, 1, PRODUCES)
IR(I32XORSHRUI,  DABI, 1, PRODUCES|ACCPUT)
IR(I32XORROTLI,  DABI, 1, PRODUCES|ACCPUT)
IR(I64ADDSHLI,   DABI, 1, PRODUCES)
IR(I64ADDSHRSI,  DABI, 1, PRODUCES)
IR(I64ADDSHRUI,  DABI, 1, PRODUCES)
IR(I64ADDROTLI,  DABI, 1, PRODUCES)
IR(I64ANDSHLI,   DABI, 1, PRODUCES)
IR(I64ANDSHRSI,  DABI, 1, PRODUCES)
IR(I64ANDSHRUI,  DABI, 1, PRODUCES)
IR(I64ANDROTLI,  DABI, 1, PRODUCES)
IR(I64ORSHLI,    DABI, 1, PRODUCES)
IR(I64ORSHRSI,   DABI, 1, PRODUCES)
IR(I64ORSHRUI,   DABI, 1, PRODUCES)
IR(I64ORROTLI,   DABI, 1, PRODUCES)
IR(I64XORSHLI,   DABI, 1, PRODUCES)
IR(I64XORSHRSI,  DABI, 1, PRODUCES)
IR(I64XORSHRUI,  DABI, 1, PRODUCES)
IR(I64XORROTLI,  DABI, 1, PRODUCES)
IR(I32LOADA,     DAI,  1, PRODUCES|TRAPS|ACCPUT)
IR(I64LOADA,     DAI,  1, PRODUCES|TRAPS|ACCPUT)
IR(I32LOAD8SA,   DAI,  1, PRODUCES|TRAPS)
IR(I32LOAD8UA,   DAI,  1, PRODUCES|TRAPS)
IR(I32LOAD16SA,  DAI,  1, PRODUCES|TRAPS)
IR(I32LOAD16UA,  DAI,  1, PRODUCES|TRAPS)
IR(I64LOAD8SA,   DAI,  1, PRODUCES|TRAPS)
IR(I64LOAD16SA,  DAI,  1, PRODUCES|TRAPS)
IR(I64LOAD32SA,  DAI,  1, PRODUCES|TRAPS)
IR(I32STOREA,    SAI,  1, TRAPS)
IR(I64STOREA,    SAI,  1, TRAPS)
IR(I32STORE8A,   SAI,  1, TRAPS)
IR(I32STORE16A,  SAI,  1, TRAPS)
IR(I32LOADX,     DASI, 1, PRODUCES|TRAPS|ACCPUT)
IR(I64LOADX,     DASI, 1, PRODUCES|TRAPS)
IR(I32LOAD8SX,   DASI, 1, PRODUCES|TRAPS)
IR(I32LOAD8UX,   DASI, 1, PRODUCES|TRAPS)
IR(I32LOAD16SX,  DASI, 1, PRODUCES|TRAPS)
IR(I32LOAD16UX,  DASI, 1, PRODUCES|TRAPS)
IR(I64LOAD8SX,   DASI, 1, PRODUCES|TRAPS)
IR(I64LOAD16SX,  DASI, 1, PRODUCES|TRAPS)
IR(I64LOAD32SX,  DASI, 1, PRODUCES|TRAPS)
IR(I32STOREX,    DASI, 1, TRAPS)
IR(I64STOREX,    DASI, 1, TRAPS)
IR(I32STORE8X,   DASI, 1, TRAPS)
IR(I32STORE16X,  DASI, 1, TRAPS)
IR(F64ADDADD,    DABC, 1, PRODUCES)
IR(F64ADDSUB,    DABC, 1, PRODUCES)
IR(F64ADDMUL,    DABC, 1, PRODUCES)
IR(F64SUBADD,    DABC, 1, PRODUCES)
IR(F64SUBSUB,    DABC, 1, PRODUCES)
IR(F64SUBMUL,    DABC, 1, PRODUCES)
IR(F64MULADD,    DABC, 1, PRODUCES)
IR(F64MULSUB,    DABC, 1, PRODUCES)
IR(F64MULMUL,    DABC, 1, PRODUCES)
IR(F64ADDADDR,   DABC, 1, PRODUCES)
IR(F64ADDSUBR,   DABC, 1, PRODUCES)
IR(F64ADDMULR,   DABC, 1, PRODUCES)
IR(F64SUBADDR,   DABC, 1, PRODUCES)
IR(F64SUBSUBR,   DABC, 1, PRODUCES)
IR(F64SUBMULR,   DABC, 1, PRODUCES)
IR(F64MULADDR,   DABC, 1, PRODUCES|ACCPUT)
IR(F64MULSUBR,   DABC, 1, PRODUCES|ACCPUT)
IR(F64MULMULR,   DABC, 1, PRODUCES)
IR(BRCOPY,       BRDA, 1, BRANCH|CHARGES|TERMINATOR)
IR(I64STORE2,    SAI,  1, TRAPS)
