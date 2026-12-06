#include "common.h"
static u32 table[256];
static u8 buf[1 << 16];
EXPORT u32 run(i32 n)
{
    for (u32 i = 0; i < 256; i++) { u32 c = i; for (int k = 0; k < 8; k++) c = c & 1 ? 0xedb88320u ^ (c >> 1) : c >> 1; table[i] = c; }
    for (u32 i = 0; i < sizeof(buf); i++) buf[i] = (u8)rng();
    u32 crc = 0;
    for (i32 r = 0; r < n; r++) {
        u32 c = ~crc;
        for (u32 i = 0; i < sizeof(buf); i++) c = table[(c ^ buf[i]) & 0xff] ^ (c >> 8);
        crc = ~c;
    }
    return crc;
}
