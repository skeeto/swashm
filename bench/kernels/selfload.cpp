// selfload (design §10.1): swashm in Wasm, loading a module. The library,
// all of it, built for wasm32, decodes, validates, translates, verifies
// and links the module embedded here, n times over. Where the other
// kernels are small loops, this is a large program with a flat profile.
//
// The module is wasi/tests/files.wasm, a C program with wasi-libc from
// clang -O2, 127 functions in 50 KB, like what a host loads in practice.
// Another would do as well: with a Rust program (0.1 MB) or a Go one
// (2.5 MB) in its place, no IR op's share of the dispatches changes by
// more than 0.4 points.
//
// The checksum takes in every translated function's length, frame, charge
// and offset map, but no pointer or handler's label, so that wasm32 and a
// 64-bit native build agree. A load that fails traps.
//
// selfload.wasm is a snapshot: it needn't follow src/. To take another,
// run bench/run.py --build-kernels selfload. The checksum then changes
// with the translator's output, and times before and after don't compare.
//
// It takes a compiler with #embed: clang 19 or GCC 15.
//
// This is free and unencumbered software released into the public domain.
#include "../../src/swashm.cpp"

#if defined(__wasm__)
#  define EXPORT __attribute__((export_name("run")))
#else
#  define EXPORT
#endif

static unsigned char const module[] = {
#embed "../../wasi/tests/files.wasm"
};

// swashm_load's bounds (swashm.h), for no function body above 16 KiB
alignas(16) static char perm[SWASHM_LOAD_PERM_PER_BYTE*sizeof(module) +
                             SWASHM_LOAD_PERM_FIXED];
alignas(16) static char scratch[SWASHM_LOAD_SCRATCH_PER_BYTE*(1<<14) +
                                SWASHM_LOAD_SCRATCH_FIXED];

EXPORT unsigned run(int n)
{
    unsigned sum = 0;
    for (int i = 0; i < n; i++) {
        swashm_Arena  p = {perm, perm+sizeof(perm)};
        swashm_Arena  s = {scratch, scratch+sizeof(scratch)};
        swashm_Str    w = {(unsigned char *)module, sizeof(module)};
        swashm_Module *m = swashm_load(&p, s, w, 0).module;
        if (!m) {
            __builtin_trap();
        }
        for (int f = 0; f < m->nfuncs-m->nfuncimports; f++) {
            swashm_internal::Code *c = m->codes + f;
            sum = sum*31 + (unsigned)c->len;
            sum = sum*31 + c->frameslots;
            sum = sum*31 + c->cost;
            for (int j = 0; j < c->noffmap; j++) {
                sum = sum*31 + c->offmap[j];
            }
        }
    }
    return sum;
}
