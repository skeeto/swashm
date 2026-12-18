// gc_aos (M11, design §11.8's benchmarks): the native reference for
// gc_aos.wat and gc_aos_lin.wat. An array of L references to records
// of a position, a velocity and a hit count, stepped n times: each
// step moves every record and reverses it at the walls, counting hits.
// Every value is a multiple of 0.25, so the sums are exact.
//
// This is free and unencumbered software released into the public domain.
#include "common.h"

enum { L = 1000 };

struct P {
    f64 x, v;
    u32 hits;
};

static struct P  recs[L];
static struct P *ptrs[L];

EXPORT u32 run(i32 n)
{
    for (i32 i = 0; i < L; i++) {
        ptrs[i] = &recs[i];
        recs[i].x    = (f64)(rng() % 1000);
        recs[i].v    = (f64)((i32)(rng() % 21) - 10) * 0.25;
        recs[i].hits = 0;
    }
    for (i32 k = 0; k < n; k++) {
        for (i32 i = 0; i < L; i++) {
            struct P *p = ptrs[i];
            f64 x = p->x + p->v;
            if (x < 0.0 || x > 1000.0) {
                p->v = -p->v;
                p->hits++;
            }
            p->x = x;
        }
    }
    u32 acc = 0;
    for (i32 i = 0; i < L; i++) {
        acc = acc*31 + ptrs[i]->hits*7 + (u32)(i32)ptrs[i]->x;
    }
    return acc;
}
