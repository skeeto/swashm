// a loop calling an imported host function: call overhead into and out
// of the host (design §10.1). The host's side, env.hostfn, is supplied by
// swashm-bench, by bench/wasm3host.c for wasm3, and by hostfn() below for
// the native build; all three compute the same function.
#include "common.h"
#if defined(__wasm__)
__attribute__((import_module("env"), import_name("hostfn")))
u32 hostfn(u32);
#else
__attribute__((noinline)) static u32 hostfn(u32 x)
{
    return x*0x9e3779b1u + 0x7f4a7c15u;
}
#endif
EXPORT u32 run(i32 n)
{
    u32 chk = 0;
    for (i32 i = 0; i < n; i++) {
        chk = hostfn(chk ^ (u32)i);
    }
    return chk;
}
