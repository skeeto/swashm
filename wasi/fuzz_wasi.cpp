// fuzz_wasi: random WASI calls on swashm-wasi's in-memory platform
//
// Built under SWASHM_WASI and SWASHM_FUZZ, with libFuzzer or
// fuzz/main_fuzz.cpp, ASan and UBSan. Each input is a sequence of
// operations on a fresh fixture (main_test.cpp): writes into guest
// memory, and calls of the 46 functions with arguments the input picks,
// often names from a dictionary of paths in guest memory: escapes,
// symlinks, loops, slashes. An input of odd length has a directory and
// files for standard streams, in the place of pipes, and one of length 4
// or 6 mod 8 a Stdio's. The platform traps on any violation of its side of
// the API, a sanitizer on any memory error, and here: an errno out of
// range, bytes in files that a call didn't pay for, or a handle still open
// once every descriptor is closed.
//
// This is free and unencumbered software released into the public domain.
#define WASI_FUZZ 1
#include "main_test.cpp"

#include <stdlib.h>

static Str dictionary[] = {
    "file", "dir", "dir/sub", "dir/sub/deep", "link", "dirlink",
    "dirlink/sub", "dir/uplink", "escape", "dir/escape/secret", "abs",
    "loop", "loopa", "self/self/file", "dangling", "empty", "..",
    "../outside", "dir/../..", ".", "new", "new/", "dir/", "file/",
    "x/y", "/", "ro/file", "dir/../file", "self/..", "nothing", "dir/empty",
    "many",
};

enum {
    DICT = 0x8000,                  // where the dictionary lives
};

struct Input {
    u8 const *data;
    iz        len;
};

static u64 take(Input *in, i32 bytes)
{
    u64 r = 0;
    for (i32 i = 0; i<bytes && in->len; i++) {
        r |= (u64)*in->data++ << 8*i;
        in->len--;
    }
    return r;
}

extern "C" int LLVMFuzzerTestOneInput(u8 const *data, uz size)
{
    (void)run;                      // the unit tests' to exercise,
    (void)rundap;                   //   and fuzz_dap's
    static byte *heap;
    static u32   offsets[countof(dictionary)];
    iz           cap = (iz)1 << 26;
    if (!heap) {
        heap = (byte *)malloc((uz)cap);
    }
    // Exactly MEMLEN bytes, so that a sanitizer sees any overrun
    u8 *mem = (u8 *)calloc(1, MEMLEN);

    Arena    a = {heap, heap+cap};
    Fixture *t = newfixture(&a, mem, (iz)1<<18);
    Term     term = {};
    term.os = t->os;
    if (size & 5) {
        Mount   mounts[] = {{"/mount", "/", 0}, {"/ro", "/ro", 1}};
        Options o        = {};
        o.mounts  = mounts;
        o.nmounts = countof(mounts);
        if (size & 1) {
            filestreams(t, &o);
        } else {
            t->w->stdio = {termio, &term};
            restart(t, &o);
        }
    }
    u32 p = DICT;
    for (iz i = 0; i < countof(dictionary); i++) {
        offsets[i] = p;
        copybytes(mem+p, dictionary[i].data, dictionary[i].len);
        p += (u32)dictionary[i].len + 1;
    }
    for (u32 i = 0; i < 8; i++) {   // iovecs, where small arguments point
        st32(mem+8*i+0, DICT);
        st32(mem+8*i+4, i*i);
    }

    Input in = {data, (iz)size};
    for (i32 ops = 0; in.len && ops<256 && !t->w->exited; ops++) {
        u8 op = (u8)take(&in, 1);
        if (op < 0x20) {
            // Write up to 64 bytes of the input into guest memory
            u32 at  = (u32)take(&in, 2);
            iz  len = (iz)take(&in, 1) & 63;
            len = len<in.len ? len : in.len;
            len = len<(iz)(MEMLEN-at) ? len : (iz)(MEMLEN-at);
            copybytes(mem+at, (void *)in.data, len);
            in.data += len;
            in.len  -= len;
            continue;
        }

        Import *imp = wasifuncs + op%countof(wasifuncs);
        u64     args[16] = {};
        for (iz i = 0; i < imp->params.len;) {
            u8 sel = (u8)take(&in, 1);
            if (sel < 0x40) {
                args[i++] = sel;    // small: descriptors, flags, sizes
            } else if (sel < 0x80) {
                // A dictionary name as pointer and length
                iz k = sel % countof(dictionary);
                args[i++] = offsets[k];
                if (i < imp->params.len) {
                    args[i++] = (u64)dictionary[k].len;
                }
            } else if (sel < 0xc0) {
                args[i++] = take(&in, 4);
            } else {
                args[i] = take(&in, imp->params[i]=='I' ? 8 : 4);
                i++;
            }
        }
        // What a Stdio waits for, by op too: text or the end, now or later,
        // unless the wait is stopped. A handle is then ready some turns
        // later
        i32 way = op % 5;
        term.in       = way&2 ? Str("typed\n") : Str{};
        term.typedat  = t->os->clock + (way&1 ? 25*MS : 0);
        term.readat   = t->os->clock + 25*MS;
        term.stops    = way == 4;
        if (t->w->stdio.io) {
            t->os->readyat = (u64)addsat((i64)t->os->clock, way&1 ? 35*MS : 0);
        }
        t->w->spent   = 0;
        t->os->wrote  = 0;
        i32 e = imp->fn(t->w, t->m, t->w->scratch, args);
        if (e<0 || e>E_NOTCAPABLE || t->os->wrote>t->w->spent) {
            __builtin_trap();
        }
    }

    closeall(t);
    free(mem);
    return 0;
}
