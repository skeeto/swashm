// throw (M10, design §10.1): the native reference for throw.wat, the
// kernel itself (C has no Wasm exceptions). The same checksum, each
// landing's payload mixed in as throw.wat's loops do, without throwing;
// built only natively, with native.c, for kernels.txt's checksums.
//
// This is free and unencumbered software released into the public domain.
#include "common.h"

EXPORT u32 run(i32 n)
{
    u32 acc = 0;
    for (i32 i = 0; i < n; i++) {
        u32 a = (u32)i & 1 ? (u32)i*3 : (u32)i;     // catch $e, or not
        acc = acc*31 + a;
        acc = acc*31 + ((u32)i ^ 7);                // catch_ref $f
    }
    return acc;
}
