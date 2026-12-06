#include "common.h"
#define N 160
static f64 a[N][N], b[N][N], c[N][N];
EXPORT u32 run(i32 n)
{
    for (i32 i = 0; i < N; i++) for (i32 j = 0; j < N; j++) { a[i][j] = (i*j % 7) * 0.5; b[i][j] = (i+j) % 5 + 0.25; }
    f64 sum = 0;
    for (i32 r = 0; r < n; r++) {
        for (i32 i = 0; i < N; i++) for (i32 j = 0; j < N; j++) {
            f64 s = 0;
            for (i32 k = 0; k < N; k++) s += a[i][k] * b[k][j];
            c[i][j] = s;
        }
        sum += c[r % N][(r * 7) % N];
    }
    return (u32)(i64)sum;
}
