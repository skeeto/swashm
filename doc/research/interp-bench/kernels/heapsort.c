#include "common.h"
#define N 100000
static u32 v[N];
static void sift(u32 *a, i32 start, i32 end)
{
    i32 root = start;
    while (2*root + 1 <= end) {
        i32 child = 2*root + 1, sw = root;
        if (a[sw] < a[child]) sw = child;
        if (child + 1 <= end && a[sw] < a[child+1]) sw = child + 1;
        if (sw == root) return;
        u32 t = a[root]; a[root] = a[sw]; a[sw] = t; root = sw;
    }
}
EXPORT u32 run(i32 n)
{
    u32 chk = 0;
    for (i32 r = 0; r < n; r++) {
        for (i32 i = 0; i < N; i++) v[i] = rng();
        for (i32 s = (N-2)/2; s >= 0; s--) sift(v, s, N-1);
        for (i32 e = N-1; e > 0; e--) { u32 t = v[e]; v[e] = v[0]; v[0] = t; sift(v, 0, e-1); }
        chk += v[r % N] ^ v[N/2];
    }
    return chk;
}
