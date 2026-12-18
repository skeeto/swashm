// gc_alloc (M11, design §11.8's benchmarks): the native reference for
// gc_alloc.wat and gc_alloc_lin.wat. n short-lived two-field objects,
// each kept in a ring of RING for a while, each round reading one
// that is still in the ring. Here they come from a pool used round
// robin, as the twin's are; gc_alloc.wat leaves them to the collector.
//
// This is free and unencumbered software released into the public domain.
#include "common.h"

enum { RING = 16, POOL = 8192 };

struct O {
    u32 a, b;
};

static struct O  pool[POOL];
static struct O *ring[RING];

EXPORT u32 run(i32 n)
{
    u32 acc = 0;
    for (i32 i = 0; i < n; i++) {
        struct O *o = &pool[i & (POOL-1)];
        o->a = (u32)i;
        o->b = acc;
        ring[i & (RING-1)] = o;
        struct O *q = ring[(i*7) & (RING-1)];
        acc = acc*31 + o->a + (q ? q->b : 0);
    }
    return acc;
}
