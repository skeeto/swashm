// wasm3host: run a kernel on wasm3 with the hostcall kernel's host side
//
// Usage: wasm3host KERNEL.wasm N
//
// Like wasm3's own CLI with "--func run", for kernels that import
// env.hostfn, (i32) -> i32, which the CLI cannot supply: loads the
// module into a runtime with the CLI's default stack (512 KiB), links
// hostfn as a raw function, calls run(N), and prints "Result: C" (C
// unsigned) on standard error, as the CLI does. hostfn is the function
// swashm-bench and hostcall.c's native build compute.
//
// bench/run.py builds it against the libm3.a of its wasm3 build:
//   $ cc -O3 -I ~/src/wasm3/source -o wasm3host wasm3host.c libm3.a -lm
//
// This is free and unencumbered software released into the public domain.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "wasm3.h"

static m3ApiRawFunction(hostfn)
{
    m3ApiReturnType(uint32_t);
    m3ApiGetArg(uint32_t, x);
    (void)runtime; (void)_ctx; (void)_mem;
    m3ApiReturn(x*0x9e3779b1u + 0x7f4a7c15u);
}

static int fail(char const *what, M3Result r)
{
    fprintf(stderr, "wasm3host: %s: %s\n", what, r ? r : "failed");
    return 1;
}

int main(int argc, char **argv)
{
    if (argc != 3) {
        fprintf(stderr, "usage: wasm3host KERNEL.wasm N\n");
        return 2;
    }

    FILE *f = fopen(argv[1], "rb");
    if (!f) {
        fprintf(stderr, "wasm3host: cannot open %s\n", argv[1]);
        return 2;
    }
    static uint8_t buf[1<<24];
    size_t len = fread(buf, 1, sizeof(buf), f);
    fclose(f);

    IM3Environment env = m3_NewEnvironment();
    IM3Runtime     rt  = env ? m3_NewRuntime(env, 512*1024, 0) : 0;
    if (!rt) {
        return fail("runtime", 0);
    }
    IM3Module m = 0;
    M3Result  r = m3_ParseModule(env, &m, buf, (uint32_t)len);
    if (r) return fail("parse", r);
    r = m3_LoadModule(rt, m);
    if (r) return fail("load", r);
    r = m3_LinkRawFunction(m, "env", "hostfn", "i(i)", &hostfn);
    if (r && r!=m3Err_functionLookupFailed) return fail("link", r);

    IM3Function run = 0;
    r = m3_FindFunction(&run, rt, "run");
    if (r) return fail("run", r);
    r = m3_CallV(run, (int32_t)atoi(argv[2]));
    if (r) return fail("call", r);
    uint32_t ret = 0;
    r = m3_GetResultsV(run, &ret);
    if (r) return fail("results", r);
    fprintf(stderr, "Result: %u\n", ret);
    return 0;
}
