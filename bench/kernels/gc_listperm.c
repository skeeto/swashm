// gc_listperm (M11, design §11.8's benchmarks): the native reference
// for gc_listperm.wat and gc_listperm_lin.wat. L nodes allocated in
// order, then linked in a shuffled order (Fisher-Yates on rng), so that
// each of the n walks jumps about the heap.
//
// This is free and unencumbered software released into the public domain.
#include "common.h"

enum { L = 10000 };

struct Node {
    u32          val;
    struct Node *next;
};

static struct Node  nodes[L];
static struct Node *order[L];

EXPORT u32 run(i32 n)
{
    for (i32 i = 0; i < L; i++) {
        nodes[i].val = (u32)i * 0x9e3779b1u;
        order[i]     = &nodes[i];
    }
    for (i32 i = L-1; i > 0; i--) {
        u32 j = rng() % (u32)(i+1);
        struct Node *t = order[i];
        order[i] = order[j];
        order[j] = t;
    }
    for (i32 i = 0; i < L; i++) {
        order[i]->next = i+1<L ? order[i+1] : 0;
    }
    u32 acc = 0;
    for (i32 k = 0; k < n; k++) {
        u32 s = 0;
        for (struct Node *p = order[0]; p; p = p->next) {
            s = s*31 + (p->val ^ (u32)k);
        }
        acc = acc*31 + s;
    }
    return acc;
}
