// Freestanding benchmark kernels (design §10.1, IN §4.14): no libc, one
// exported entry point, run(n), returning a u32 checksum. Copied from
// doc/research/interp-bench/kernels, except simd.c (M3), simdmix.c and
// hostcall.c (M5), which imports env.hostfn, supplied by each engine's
// host side.
// bench/run.py --build-kernels builds each for Wasm 2.0 (no SIMD, no 3.0
// features) with
//   clang --target=wasm32 -mcpu=mvp -mmutable-globals -msign-ext
//         -mnontrapping-fptoint -mbulk-memory -mmultivalue
//         -mreference-types -O2 -ffp-contract=off -nostdlib -Wl,--no-entry
//         -o X.wasm X.c
// plus -msimd128 for simd.c, which the compiler vectorizes, and simdmix.c,
// written with intrinsics (2.0's SIMD, not relaxed SIMD),
// and natively, with native.c as the driver, for the checksums in
// kernels.txt. selfload.cpp, swashm itself, is C++, has its own flags and
// doesn't include this file.
//
// This is free and unencumbered software released into the public domain.
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef int i32;
typedef unsigned long long u64;
typedef long long i64;
typedef double f64;
#if defined(__wasm__)
#  define EXPORT __attribute__((export_name("run")))
#else
#  define EXPORT
#endif
static u32 rng_state = 0x12345678u;
static inline u32 rng(void) { u32 x = rng_state; x ^= x << 13; x ^= x >> 17; x ^= x << 5; return rng_state = x; }
