// irops_gcacc.inc: acc variants of GC accesses (M11, §11.8, §6.10)
//
// Rows ACC(OP, FIELD, FORMAT, FLAGS), as irops_acc.inc's, whose rules
// they follow: OP_A<FIELD> reads cell 1's field FIELD from run()'s acc
// instead of its slot, picked by the translator only after the ACCPUT
// op that wrote that slot, never in plain mode, checked by the
// verifier. A list chain (p = p.next; s += p.val) forwards each loaded
// word through acc, as the spike's I32LOAD_AA did (§13 record 48).
// These never allocate, so acc never carries a reference across an
// allocation. Included after irops_gc.inc, so IR_GCFIRST still starts
// the GC range and no earlier op renumbers. Owner: M11 interp.
//
// This is free and unencumbered software released into the public domain.
//  op            field format flags
ACC(STRUCTGET32,  A, DAI,  PRODUCES|TRAPS|ACCPUT)
ACC(STRUCTGET64,  A, DAI,  PRODUCES|TRAPS|ACCPUT)
ACC(ARRAYGET32,   A, AX,   PRODUCES|TRAPS|ACCPUT)
ACC(ARRAYGET32,   B, AX,   PRODUCES|TRAPS|ACCPUT)
ACC(ARRAYGET64,   A, AX,   PRODUCES|TRAPS|ACCPUT)
ACC(ARRAYGET64,   B, AX,   PRODUCES|TRAPS|ACCPUT)
ACC(STRUCTSET32,  A, SAI,  TRAPS)
ACC(STRUCTSET32,  D, SAI,  TRAPS)
