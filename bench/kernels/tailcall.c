// tailcall (M6, design §10.1): mutual recursion through return_call.
// Collatz trajectories of 1..n, each step a tail call between four
// functions of one signature: step dispatches on the value to even or
// odd, which tail call step again, and at 1 to next, which starts the
// next trajectory or returns the checksum. Built for wasm32 with
// -mtail-call, every one of those calls is a return_call (musttail, and
// noinline so that none folds into a loop), two per Collatz step plus
// two, about 230 per trajectory at the benchmark's n = 200000 (65 at
// the smoke n = 100): the frame is reused, never grown. Natively the
// calls are jumps.
//
// This is free and unencumbered software released into the public domain.
#include "common.h"

#define TAIL __attribute__((musttail))
#define STEP __attribute__((noinline)) static u32

STEP step(u64 x, u32 i, u32 n, u32 acc);

STEP next(u64 x, u32 i, u32 n, u32 acc)
{
    if (i == n) {
        return acc ^ (u32)x;
    }
    i++;
    TAIL return step(i, i, n, acc*31 + i);
}

STEP even(u64 x, u32 i, u32 n, u32 acc)
{
    TAIL return step(x >> 1, i, n, acc + (u32)x);
}

STEP odd(u64 x, u32 i, u32 n, u32 acc)
{
    TAIL return step(3*x + 1, i, n, acc ^ (u32)(x >> 3));
}

STEP step(u64 x, u32 i, u32 n, u32 acc)
{
    acc = acc*0x9e3779b1u + 1;
    if (x == 1) {
        TAIL return next(x, i, n, acc);
    } else if (x & 1) {
        TAIL return odd(x, i, n, acc);
    }
    TAIL return even(x, i, n, acc);
}

EXPORT u32 run(i32 n)
{
    return next(0, 0, (u32)n, 0);
}
