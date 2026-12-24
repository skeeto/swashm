// SIMD as programs write it by hand (design §10.1), with ops that the
// vectorized loops of simd.c lack or hardly use: the core of a video
// deblocking filter (saturating bytes), float pixels to bytes (min, max,
// nearest, saturating truncation, narrowing), points through a matrix and
// their extent (splats, vectors made a lane at a time), and value noise
// (floor). In Wasm these ops are intrinsics, natively GNU C that agrees
// with them on this kernel's values: no operand is a NaN or out of range,
// and no -0 meets a 0. The rest is GNU C in both, and the source fixes the
// order of the float arithmetic, so every host gets the same checksum.
//
// This is free and unencumbered software released into the public domain.
#include "common.h"
#define W 256
#define H 40
#define N 512
#define P 64
typedef signed char i8;
typedef float f32;
typedef i8  i8x16 __attribute__((vector_size(16)));
typedef u8  u8x16 __attribute__((vector_size(16)));
typedef i32 i32x4 __attribute__((vector_size(16)));
typedef u32 u32x4 __attribute__((vector_size(16)));
typedef f32 f32x4 __attribute__((vector_size(16)));

#if defined(__wasm_simd128__)
#include <wasm_simd128.h>
#define OP1(t, name, op) \
    static t name(f32x4 a) { return (t)wasm_##op((v128_t)a); }
#define OP2(t, name, op) \
    static t name(t a, t b) { return (t)wasm_##op((v128_t)a, (v128_t)b); }
OP2(i8x16, vadds,    i8x16_add_sat)
OP2(i8x16, vsubs,    i8x16_sub_sat)
OP2(f32x4, vmin,     f32x4_min)
OP2(f32x4, vmax,     f32x4_max)
OP1(f32x4, vfloor,   f32x4_floor)
OP1(f32x4, vnearest, f32x4_nearest)
OP1(i32x4, vtrunc,   i32x4_trunc_sat_f32x4)
static u8x16 vpack(i32x4 *v)
{
    v128_t *a = (v128_t *)v;
    return (u8x16)wasm_u8x16_narrow_i16x8(
        wasm_i16x8_narrow_i32x4(a[0], a[1]),
        wasm_i16x8_narrow_i32x4(a[2], a[3]));
}
#else
static i32x4 pick(i32x4 m, i32x4 a, i32x4 b) { return (a & m) | (b & ~m); }
static i8x16 vsat(i8x16 a, i8x16 r, i8x16 over)
{
    i8x16 m = over >> 7;
    return (((a >> 7) ^ 127) & m) | (r & ~m);
}
static i8x16 vadds(i8x16 a, i8x16 b)
{
    i8x16 r = (i8x16)((u8x16)a + (u8x16)b);
    return vsat(a, r, ~(a ^ b) & (a ^ r));
}
static i8x16 vsubs(i8x16 a, i8x16 b)
{
    i8x16 r = (i8x16)((u8x16)a - (u8x16)b);
    return vsat(a, r, (a ^ b) & (a ^ r));
}
static f32x4 vmin(f32x4 a, f32x4 b)
{
    return (f32x4)pick(a < b, (i32x4)a, (i32x4)b);
}
static f32x4 vmax(f32x4 a, f32x4 b)
{
    return (f32x4)pick(a > b, (i32x4)a, (i32x4)b);
}
static i32x4 vtrunc(f32x4 a) { return __builtin_convertvector(a, i32x4); }
static f32x4 vfloor(f32x4 a)
{
    f32x4 t = __builtin_convertvector(vtrunc(a), f32x4);
    return t + __builtin_convertvector(t > a, f32x4);
}
static f32x4 vnearest(f32x4 a) { return a + 0x1.8p23f - 0x1.8p23f; }
static u8x16 vpack(i32x4 *v)
{
    u8x16 r;
    for (i32 i = 0; i < 16; i++) r[i] = (u8)v[i/4][i%4];
    return r;
}
#endif

static i8x16 img[H][W/16];
static u8x16 bytes[N/16];
static f32x4 px[N/4];
static f32 xs[P], ys[P], zs[P];
static f32 frand(void) { return (f32)(i32)(rng() & 0xffff) * (1.0f/65536); }

static void deblock(void)       // the edges between blocks of 8 rows
{
    i8x16 z = {0};
    for (i32 y = 8; y < H; y += 8) for (i32 x = 0; x < W/16; x++) {
        i8x16 p1 = img[y-2][x], p0 = img[y-1][x];
        i8x16 q0 = img[y][x],   q1 = img[y+1][x];
        i8x16 d = vsubs(q0, p0);
        i8x16 a = vadds(vadds(vadds(vsubs(p1, q1), d), d), d);
        img[y-1][x] = vadds(p0, vadds(a, z + 3) >> 3);
        img[y][x]   = vsubs(q0, vadds(a, z + 4) >> 3);
    }
}

static void pixels(f32 gain)
{
    f32x4 z = {0};
    for (i32 i = 0; i < N/16; i++) {
        i32x4 v[4];
        for (i32 j = 0; j < 4; j++) {
            f32x4 p = px[4*i+j]*gain - 0.25f;
            v[j] = vtrunc(vnearest(vmin(vmax(p, z), z + 1.0f) * 255.0f));
        }
        bytes[i] = vpack(v);
    }
}

static f32x4 points(f32x4 *m)   // the extent of them and their images
{
    f32x4 lo = m[3], hi = m[3];
    for (i32 i = 0; i < P; i++) {
        f32x4 p = {xs[i], ys[i], zs[i], 1.0f};
        f32x4 q = m[0]*xs[i] + m[1]*ys[i] + m[2]*zs[i] + m[3];
        lo = vmin(lo, vmin(p, q));
        hi = vmax(hi, vmax(p, q));
    }
    return hi - lo;
}

static f32x4 hash(i32x4 i)      // 0 to 65535
{
    u32x4 h = (u32x4)i * 0x9e3779b1u;
    h = (h ^ h >> 15) & 0xffff;
    return __builtin_convertvector((i32x4)h, f32x4);
}

static f32x4 noise(f32 at)
{
    f32x4 sum = {0};
    f32x4 x   = {at, at + 0.3f, at + 0.6f, at + 0.9f};
    for (i32 i = 0; i < 32; i++) {
        f32x4 f = vfloor(x);
        f32x4 t = x - f;
        f32x4 a = hash(vtrunc(f));
        f32x4 b = hash(vtrunc(f) + 1);
        sum = sum + a + (b - a)*(t*t*(3.0f - 2.0f*t));
        x = x + 1.2f;
    }
    return sum;
}

EXPORT u32 run(i32 n)
{
    for (i32 y = 0; y < H; y++) for (i32 x = 0; x < W; x++)
        img[y][x/16][x%16] = (i8)rng();
    for (i32 i = 0; i < N; i++) px[i/4][i%4] = frand()*2;
    for (i32 i = 0; i < P; i++) {
        xs[i] = frand();
        ys[i] = frand();
        zs[i] = frand();
    }
    u32 chk = 0;
    for (i32 r = 0; r < n; r++) {
        f32   g    = frand() + 0.5f;
        f32x4 m[4] = {
            {g, 0.5f, 0.25f, 0}, {-0.5f, g, 0, 0}, {0, -0.25f, g, 0},
            {1, 2, 3, 1},
        };
        deblock();
        pixels(g);
        u32   y = rng() % H;
        u32   x = rng() % W;
        i32x4 c = (i32x4)points(m) ^ (i32x4)noise(g*100) ^
                  (i32x4)img[y][x/16] ^ (i32x4)bytes[x/16];
        chk = chk*31 + (u32)(c[0] ^ c[1] ^ c[2] ^ c[3]);
        img[y][x/16][x%16] = (i8)rng();
        px[x/4][x%4] = g;
        xs[y] = g;
    }
    return chk;
}
