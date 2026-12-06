// Freestanding benchmark kernels: no libc, one exported entry point
// "run(n)" returning a checksum. Build for Wasm with:
//   wasm32-clang -O2 -nostdlib -Wl,--no-entry -o X.wasm X.c
// and natively with a driver (native.c) for reference timings.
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
