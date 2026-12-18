// gc_refs (M11, design §11.8's benchmarks; review P10): the native
// reference for gc_refs.wat and gc_refs_lin.wat. M nodes and an array
// of references to them; each of n rounds relinks RELINK random nodes
// to random others (struct.set into old objects), swaps SWAPS random
// pairs of the array (array.set) and copies a random CHUNK of it over
// another (array.copy, overlapping as memmove), then follows FOLLOW
// links from one entry, mixing values into the checksum. A baseline
// for M12's write barrier.
//
// This is free and unencumbered software released into the public domain.
#include "common.h"

enum { M = 4096, RELINK = 64, SWAPS = 64, CHUNK = 256, FOLLOW = 16 };

struct N {
    u32       val;
    struct N *next;
};

static struct N  nodes[M];
static struct N *arr[M];

EXPORT u32 run(i32 n)
{
    for (i32 i = 0; i < M; i++) {
        nodes[i].val  = (u32)i * 0x9e3779b1u;
        nodes[i].next = 0;
        arr[i]        = &nodes[i];
    }
    u32 acc = 0;
    for (i32 k = 0; k < n; k++) {
        for (i32 t = 0; t < RELINK; t++) {
            u32 j = rng() % M;
            u32 i = rng() % M;
            arr[j]->next = arr[i];
        }
        for (i32 t = 0; t < SWAPS; t++) {
            u32 j = rng() % M;
            u32 i = rng() % M;
            struct N *x = arr[j];
            arr[j] = arr[i];
            arr[i] = x;
        }
        u32 src = rng() % (M - CHUNK);
        u32 dst = rng() % (M - CHUNK);
        if (dst <= src) {
            for (u32 i = 0; i < CHUNK; i++) arr[dst+i] = arr[src+i];
        } else {
            for (u32 i = CHUNK; i-- > 0;)   arr[dst+i] = arr[src+i];
        }
        struct N *p = arr[(u32)k % M];
        for (i32 t = 0; t<FOLLOW && p; t++) {
            acc = acc*31 + p->val;
            p = p->next;
        }
    }
    return acc;
}
