// xlat_simd.cpp: translation of the 0xFD prefix (§6.9)
//
// The xsimd hook, timed like xsimple (defs.cpp). Until M3, each 0xFD
// instruction but v128.const translates to TRAP SWASHM_TRAP_INTERNAL,
// counted as one instruction, so a module using SIMD loads and traps
// only where it reaches one. Like unreachable, the TRAP ends the chain
// and what follows it is dead until a label binds; its operands' aliases
// go with it: the stub is xmisc's unreachable path, so it uses only the
// defs.cpp contract. Owner: M3 simdx (this M2 stub: M2 xlat).
//
// This is free and unencumbered software released into the public domain.

static void xsimd(Xlat *x, i32, u8 *, u32, u64)
{
    xmisc(x, IR_TRAP, SWASHM_TRAP_INTERNAL, 0);
}
