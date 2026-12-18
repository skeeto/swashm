// gc_tree (M11, design §11.8's benchmarks): the native reference for
// gc_tree.wat and gc_tree_lin.wat. A long-lived tree of depth LONG,
// then n rounds each building a tree of depth 4 to 11, counting its
// nodes and dropping it; the long-lived tree is counted at the end.
// Here nodes come from a pool, reset after each round, as the twin's
// arena is; gc_tree.wat leaves them to the collector.
//
// This is free and unencumbered software released into the public domain.
#include "common.h"

enum { LONG = 12, MAXNODES = 1<<14 };

struct T {
    struct T *l, *r;
};

static struct T pool[MAXNODES];
static i32      top;

static struct T *build(i32 d)
{
    struct T *l = 0, *r = 0;
    if (d > 0) {
        l = build(d-1);
        r = build(d-1);
    }
    struct T *t = &pool[top++];
    t->l = l;
    t->r = r;
    return t;
}

static u32 count(struct T *t)
{
    return t->l ? 1 + count(t->l) + count(t->r) : 1;
}

EXPORT u32 run(i32 n)
{
    struct T *keep = build(LONG);
    i32       base = top;
    u32       acc  = 0;
    for (i32 i = 0; i < n; i++) {
        struct T *t = build(4 + (i & 7));
        acc = acc*31 + count(t) + (u32)i;
        top = base;
    }
    return acc*31 + count(keep);
}
