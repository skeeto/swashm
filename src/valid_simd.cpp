// valid_simd.cpp: validation of the 0xFD prefix (§5.4, §6.9)
//
// One instruction per call, after its u32 opcode, through vbegin, xsimd
// and vdone for the fixed-signature rows. M0 stub: SWASHM_LIMIT "not
// implemented". Owner: M1 simdv.
//
// This is free and unencumbered software released into the public domain.

static void validsimd(Xlat *, Reader *r, u32)
{
    fail(r, SWASHM_LIMIT, "not implemented");
}
