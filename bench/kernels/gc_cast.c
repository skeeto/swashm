// gc_cast (M11, design §11.8's benchmarks): the native reference for
// gc_cast.wat and gc_cast_lin.wat. L values, each a circle, rectangle,
// square, triangle or small integer (an i31 in gc_cast.wat), made from
// rng; n passes dispatch on each value's kind, as gc_cast.wat's
// br_on_cast chain does (square before rectangle, its supertype), and
// mix a kind-specific result and the shape's id into the checksum.
//
// This is free and unencumbered software released into the public domain.
#include "common.h"

enum { L = 1024 };
enum { CIRCLE, RECT, SQUARE, TRI, INT };

struct V {
    u32 kind, id, a, b, c;
};

static struct V vals[L];

EXPORT u32 run(i32 n)
{
    for (i32 i = 0; i < L; i++) {
        struct V *v = &vals[i];
        v->kind = rng() % 5;
        v->id   = (u32)i;
        v->a    = rng() % 100;
        v->b    = v->kind==SQUARE ? v->a : rng() % 100;
        v->c    = rng() % 100;
    }
    u32 acc = 0;
    for (i32 k = 0; k < n; k++) {
        for (i32 i = 0; i < L; i++) {
            struct V *v = &vals[i];
            u32 r;
            switch (v->kind) {
            case CIRCLE: r = v->a*v->a*3 + v->id;           break;
            case SQUARE: r = v->a*v->a + v->id;             break;
            case RECT:   r = v->a*v->b + v->id;             break;
            case TRI:    r = v->a + v->b + v->c + v->id;    break;
            default:     r = v->a ^ (u32)k;                 break;
            }
            acc = acc*31 + r;
        }
    }
    return acc;
}
