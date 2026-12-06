#include "common.h"
static u8 flags[1 << 20];
EXPORT u32 run(i32 n)
{
    u32 total = 0;
    for (i32 r = 0; r < n; r++) {
        u32 lim = sizeof(flags), count = 0;
        for (u32 i = 0; i < lim; i++) flags[i] = 1;
        for (u32 i = 2; i < lim; i++) {
            if (flags[i]) { count++; for (u32 j = i + i; j < lim; j += i) flags[j] = 0; }
        }
        total += count;
    }
    return total;
}
