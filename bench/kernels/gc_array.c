// gc_array (M11, design §11.8's benchmarks): the native reference for
// gc_array.wat and gc_array_lin.wat. Two i32 arrays and an f64 array of
// L elements; each of n rounds fills a with the round number, updates
// it element by element, copies its upper half to b's lower half, and
// folds b into f; the checksum samples b and f each round.
//
// This is free and unencumbered software released into the public domain.
#include "common.h"

enum { L = 4096 };

static u32 a[L], b[L];
static f64 f[L];

EXPORT u32 run(i32 n)
{
    u32 acc = 0;
    for (i32 k = 0; k < n; k++) {
        for (i32 j = 0; j < L; j++) {
            a[j] = (u32)k;
        }
        for (i32 j = 0; j < L; j++) {
            a[j] = a[j]*3 + (u32)j;
        }
        for (i32 j = 0; j < L/2; j++) {
            b[j] = a[L/2 + j];
        }
        for (i32 j = 0; j < L; j++) {
            f[j] = f[j]*0.5 + (f64)(b[j] & 0xffff);
        }
        acc = acc*31 + b[k & (L-1)] + (u32)(i32)f[(k*7) & (L-1)];
    }
    return acc;
}
