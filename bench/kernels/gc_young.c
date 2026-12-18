// gc_young (M12, design §11.8's benchmarks): the native reference for
// gc_young.wat and gc_young_lin.wat. A table of SLOTS references; each
// of n rounds makes a chain of four short-lived two-field nodes and
// folds their values, then makes one more node and stores it at a
// random slot, replacing the occupant, and folds the value of another
// random slot's occupant (none as 0). Here, as in the twin, nodes come
// from a pool with a free list (a replaced occupant is pushed, the next
// stored node pops it) and the four temporaries from a fixed block;
// gc_young.wat leaves them all to the collector.
//
// This is free and unencumbered software released into the public domain.
#include "common.h"

enum { SLOTS = 16384, CHAIN = 4 };

struct Node {
    u32          v;
    struct Node *next;
};

static struct Node  pool[SLOTS+1];
static struct Node  temps[CHAIN];
static struct Node *slots[SLOTS];

EXPORT u32 run(i32 n)
{
    struct Node *free = 0;
    i32          used = 0;
    u32          acc  = 0;
    for (i32 i = 0; i < n; i++) {
        struct Node *c = 0;
        for (i32 j = 0; j < CHAIN; j++) {
            temps[j].v    = (u32)(i + j);
            temps[j].next = c;
            c = &temps[j];
        }
        for (; c; c = c->next) {
            acc = acc*31 + c->v;
        }

        struct Node *o = free;
        if (o) {
            free = o->next;
        } else {
            o = &pool[used++];
        }
        o->v    = acc;
        o->next = 0;
        u32 s = rng() & (SLOTS-1);
        struct Node *old = slots[s];
        slots[s] = o;
        if (old) {
            old->next = free;
            free = old;
        }
        struct Node *q = slots[rng() & (SLOTS-1)];
        acc += q ? q->v : 0;
    }
    return acc;
}
