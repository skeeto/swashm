// numeric.cpp: scalar numerics on bits: rounding, conversions, min/max,
// software sqrt (§7.8)
//
// Helpers for the integer and float handlers, which call them by value
// as u32/u64 bits, never as float or double (§7.7). M0 has only the
// contraction canary, as a stub. Owner: M2 alu.
//
// This is free and unencumbered software released into the public domain.

// The FP contraction canary: nonzero if a*b + c fused in the code the
// handlers use (§7.8). M0 stub: no float code exists yet.
static b32 fpcontracts()
{
    return 0;
}
