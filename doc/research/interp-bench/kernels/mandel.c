#include "common.h"
EXPORT u32 run(i32 n)
{
    u32 total = 0;
    for (i32 y = 0; y < n; y++) {
        for (i32 x = 0; x < 400; x++) {
            f64 cr = -2.0 + 2.5 * x / 400, ci = -1.25 + 2.5 * y / n;
            f64 zr = 0, zi = 0; int it = 0;
            while (it < 256 && zr*zr + zi*zi < 4.0) { f64 t = zr*zr - zi*zi + cr; zi = 2*zr*zi + ci; zr = t; it++; }
            total += it;
        }
    }
    return total;
}
