// gc_listseq (M11, design §11.8's benchmarks): the native reference for
// gc_listseq.wat and its linear-memory twin gc_listseq_lin.wat. A list
// of L nodes linked in allocation order, walked n times, each pass
// hashing every node's value in order.
//
// This is free and unencumbered software released into the public domain.
#include "common.h"

enum { L = 10000 };

struct Node {
    u32          val;
    struct Node *next;
};

static struct Node nodes[L];

EXPORT u32 run(i32 n)
{
    for (i32 i = 0; i < L; i++) {
        nodes[i].val  = (u32)i * 0x9e3779b1u;
        nodes[i].next = i+1<L ? &nodes[i+1] : 0;
    }
    u32 acc = 0;
    for (i32 k = 0; k < n; k++) {
        u32 s = 0;
        for (struct Node *p = nodes; p; p = p->next) {
            s = s*31 + (p->val ^ (u32)k);
        }
        acc = acc*31 + s;
    }
    return acc;
}
