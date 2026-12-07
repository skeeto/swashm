// SIMD (design §10.1): i16 and f32 dot products, a 3x3 binomial blur of
// an 8-bit image with a sum of absolute differences, and a 3-tap f32
// blur, in plain C that the compiler vectorizes: clang -msimd128 for
// Wasm, NEON or SSE natively. Integer arithmetic, and float arithmetic
// in an order the source fixes (explicit lanes, no reductions to
// reassociate), so the checksum doesn't depend on the vector width.
// Each rng() call is its own statement: the order of two calls in one
// expression is unspecified.
#include "common.h"
#define L 4096
#define W 256
#define H 128
typedef short i16;
typedef float f32;
static i16 qa[L], qb[L];
static f32 fa[L], fb[L];
static u8 img[H][W], tmp[H][W];
static f32 frand(void) { return (f32)(i32)(rng() & 0xffff) * (1.0f/65536) - 0.5f; }
static u32 dot16(void)
{
    u32 s = 0;
    for (i32 i = 0; i < L; i++) s += (u32)(qa[i] * qb[i]);
    return s;
}
static f32 dotf(void)
{
    f32 s[8] = {0};
    for (i32 i = 0; i < L; i += 8)
        for (i32 j = 0; j < 8; j++) s[j] += fa[i+j] * fb[i+j];
    return ((s[0] + s[1]) + (s[2] + s[3])) + ((s[4] + s[5]) + (s[6] + s[7]));
}
static u32 blur(void)
{
    for (i32 y = 0; y < H; y++) {
        u8 *p = img[y], *q = tmp[y];
        q[0] = p[0]; q[W-1] = p[W-1];
        for (i32 x = 1; x < W-1; x++) q[x] = (u8)((p[x-1] + 2*p[x] + p[x+1] + 2) >> 2);
    }
    u32 sad = 0;
    for (i32 x = 0; x < W; x++) { img[0][x] = tmp[0][x]; img[H-1][x] = tmp[H-1][x]; }
    for (i32 y = 1; y < H-1; y++) for (i32 x = 0; x < W; x++) {
        i32 v = (tmp[y-1][x] + 2*tmp[y][x] + tmp[y+1][x] + 2) >> 2;
        i32 d = v - img[y][x];
        sad += (u32)(d < 0 ? -d : d);
        img[y][x] = (u8)v;
    }
    return sad;
}
static void fblur(f32 *dst, f32 *src)
{
    dst[0] = src[0]; dst[L-1] = src[L-1];
    for (i32 i = 1; i < L-1; i++)
        dst[i] = 0.25f*src[i-1] + 0.5f*src[i] + 0.25f*src[i+1];
}
static u32 bits(f32 f) { union { f32 f; u32 u; } v = {f}; return v.u; }
EXPORT u32 run(i32 n)
{
    for (i32 i = 0; i < L; i++) qa[i] = (i16)rng();
    for (i32 i = 0; i < L; i++) qb[i] = (i16)rng();
    for (i32 i = 0; i < L; i++) fa[i] = frand();
    for (i32 i = 0; i < L; i++) fb[i] = frand();
    for (i32 y = 0; y < H; y++) for (i32 x = 0; x < W; x++) img[y][x] = (u8)rng();
    u32 chk = 0;
    for (i32 r = 0; r < n; r++) {
        u32 d = dot16();
        f32 f = dotf();
        u32 s = blur();
        fblur(r & 1 ? fa : fb, r & 1 ? fb : fa);
        chk = chk*31 + d + bits(f) + s;
        qa[r & (L-1)] = (i16)d;
        u32 y = rng() & (H-1);
        u32 x = rng() & (W-1);
        img[y][x] = (u8)rng();
        u32 i = rng() & (L-1);
        fb[i] = frand();
    }
    return chk;
}
