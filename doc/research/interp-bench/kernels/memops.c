// bulk-memory heavy: memcpy/memset lowered to memory.copy / memory.fill
#include "common.h"
static u8 src[1 << 16], dst[1 << 16];
EXPORT u32 run(i32 n)
{
    for (u32 i = 0; i < sizeof(src); i++) src[i] = (u8)rng();
    u32 chk = 0;
    for (i32 r = 0; r < n; r++) {
        u32 len = 1 + (rng() & 4095), so = rng() & 0x7fff, dof = rng() & 0x7fff;
        __builtin_memcpy(dst + dof, src + so, len);
        __builtin_memset(dst + ((dof + len) & 0x7fff), (int)r, 64);
        chk += dst[(dof + len/2) & 0xffff];
    }
    return chk;
}
