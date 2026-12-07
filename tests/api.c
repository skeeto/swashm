// api.c: a C test of swashm.h: stores, host objects, linking,
// instantiation, segments, globals, tables, the memory hook, calls,
// v128 through host function slots and raw calls
//
// Built as C with the C driver against the library, through swashm.h
// alone. The modules come from wat2wasm with the 2.0 flags. The
// execution tests (test_exec) need the translator, the linker and the
// interpreter; -DSWASHM_API_EXEC=0 leaves them out, for a library whose
// M2 parts have not all landed.
//
// This is free and unencumbered software released into the public domain.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "swashm.h"

#ifndef SWASHM_API_EXEC
#  define SWASHM_API_EXEC 1
#endif

static unsigned char importswasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x06, 0x01, 0x60,
    0x01, 0x7f, 0x01, 0x7f, 0x02, 0x30, 0x05, 0x03, 0x65, 0x6e, 0x76, 0x01,
    0x66, 0x00, 0x00, 0x03, 0x65, 0x6e, 0x76, 0x01, 0x74, 0x01, 0x70, 0x00,
    0x02, 0x03, 0x65, 0x6e, 0x76, 0x01, 0x6d, 0x02, 0x01, 0x01, 0x02, 0x03,
    0x65, 0x6e, 0x76, 0x01, 0x67, 0x03, 0x7f, 0x00, 0x03, 0x65, 0x6e, 0x76,
    0x02, 0x6d, 0x67, 0x03, 0x7e, 0x01, 0x03, 0x02, 0x01, 0x00, 0x07, 0x19,
    0x05, 0x05, 0x63, 0x61, 0x6c, 0x6c, 0x66, 0x00, 0x01, 0x01, 0x66, 0x00,
    0x00, 0x01, 0x74, 0x01, 0x00, 0x01, 0x6d, 0x02, 0x00, 0x01, 0x67, 0x03,
    0x00, 0x0a, 0x08, 0x01, 0x06, 0x00, 0x20, 0x00, 0x10, 0x00, 0x0b,
};

static unsigned char globalswasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x05, 0x01, 0x60,
    0x00, 0x01, 0x7f, 0x02, 0x0a, 0x01, 0x03, 0x65, 0x6e, 0x76, 0x01, 0x67,
    0x03, 0x7f, 0x00, 0x03, 0x02, 0x01, 0x00, 0x06, 0x43, 0x08, 0x7f, 0x00,
    0x41, 0x2a, 0x0b, 0x7e, 0x01, 0x42, 0x7f, 0x0b, 0x7d, 0x00, 0x43, 0x00,
    0x00, 0xc0, 0x3f, 0x0b, 0x7c, 0x00, 0x44, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x02, 0xc0, 0x0b, 0x70, 0x00, 0xd2, 0x00, 0x0b, 0x6f, 0x01, 0xd0,
    0x6f, 0x0b, 0x7f, 0x00, 0x23, 0x00, 0x0b, 0x7b, 0x00, 0xfd, 0x0c, 0x01,
    0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x04,
    0x00, 0x00, 0x00, 0x0b, 0x07, 0x39, 0x09, 0x03, 0x69, 0x33, 0x32, 0x03,
    0x01, 0x03, 0x69, 0x36, 0x34, 0x03, 0x02, 0x03, 0x66, 0x33, 0x32, 0x03,
    0x03, 0x03, 0x66, 0x36, 0x34, 0x03, 0x04, 0x04, 0x66, 0x72, 0x65, 0x66,
    0x03, 0x05, 0x04, 0x65, 0x72, 0x65, 0x66, 0x03, 0x06, 0x04, 0x63, 0x6f,
    0x70, 0x79, 0x03, 0x07, 0x04, 0x76, 0x31, 0x32, 0x38, 0x03, 0x08, 0x01,
    0x68, 0x00, 0x00, 0x0a, 0x06, 0x01, 0x04, 0x00, 0x41, 0x07, 0x0b,
};

static unsigned char segmentswasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x05, 0x01, 0x60,
    0x00, 0x01, 0x7f, 0x03, 0x03, 0x02, 0x00, 0x00, 0x04, 0x04, 0x01, 0x70,
    0x00, 0x04, 0x05, 0x03, 0x01, 0x00, 0x01, 0x07, 0x11, 0x04, 0x01, 0x74,
    0x01, 0x00, 0x01, 0x6d, 0x02, 0x00, 0x01, 0x61, 0x00, 0x00, 0x01, 0x62,
    0x00, 0x01, 0x09, 0x10, 0x03, 0x00, 0x41, 0x01, 0x0b, 0x02, 0x00, 0x01,
    0x01, 0x00, 0x01, 0x00, 0x03, 0x00, 0x01, 0x01, 0x0a, 0x0b, 0x02, 0x04,
    0x00, 0x41, 0x01, 0x0b, 0x04, 0x00, 0x41, 0x02, 0x0b, 0x0b, 0x14, 0x02,
    0x00, 0x41, 0x08, 0x0b, 0x05, 0x68, 0x65, 0x6c, 0x6c, 0x6f, 0x01, 0x07,
    0x70, 0x61, 0x73, 0x73, 0x69, 0x76, 0x65,
};

static unsigned char elemoobwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x04, 0x01, 0x60,
    0x00, 0x00, 0x02, 0x14, 0x02, 0x03, 0x65, 0x6e, 0x76, 0x01, 0x74, 0x01,
    0x70, 0x00, 0x03, 0x03, 0x65, 0x6e, 0x76, 0x01, 0x6d, 0x02, 0x00, 0x01,
    0x03, 0x02, 0x01, 0x00, 0x07, 0x05, 0x01, 0x01, 0x66, 0x00, 0x00, 0x09,
    0x0e, 0x02, 0x00, 0x41, 0x00, 0x0b, 0x01, 0x00, 0x00, 0x41, 0x02, 0x0b,
    0x02, 0x00, 0x00, 0x0a, 0x04, 0x01, 0x02, 0x00, 0x0b, 0x0b, 0x07, 0x01,
    0x00, 0x41, 0x00, 0x0b, 0x01, 0x78,
};

static unsigned char dataoobwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x02, 0x0a, 0x01, 0x03,
    0x65, 0x6e, 0x76, 0x01, 0x6d, 0x02, 0x00, 0x01, 0x0b, 0x12, 0x02, 0x00,
    0x41, 0x00, 0x0b, 0x02, 0x61, 0x62, 0x00, 0x41, 0xff, 0xff, 0x03, 0x0b,
    0x03, 0x78, 0x79, 0x7a,
};

static unsigned char addwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x0f, 0x03, 0x60,
    0x02, 0x7f, 0x7f, 0x01, 0x7f, 0x60, 0x01, 0x7f, 0x01, 0x7f, 0x60, 0x00,
    0x00, 0x03, 0x07, 0x06, 0x00, 0x01, 0x02, 0x02, 0x02, 0x01, 0x05, 0x03,
    0x01, 0x00, 0x01, 0x07, 0x2c, 0x07, 0x03, 0x61, 0x64, 0x64, 0x00, 0x00,
    0x03, 0x66, 0x69, 0x62, 0x00, 0x01, 0x04, 0x6c, 0x6f, 0x6f, 0x70, 0x00,
    0x02, 0x04, 0x74, 0x72, 0x61, 0x70, 0x00, 0x03, 0x03, 0x72, 0x65, 0x63,
    0x00, 0x04, 0x01, 0x6d, 0x02, 0x00, 0x04, 0x67, 0x72, 0x6f, 0x77, 0x00,
    0x05, 0x0a, 0x3e, 0x06, 0x07, 0x00, 0x20, 0x00, 0x20, 0x01, 0x6a, 0x0b,
    0x1c, 0x00, 0x20, 0x00, 0x41, 0x02, 0x49, 0x04, 0x7f, 0x20, 0x00, 0x05,
    0x20, 0x00, 0x41, 0x01, 0x6b, 0x10, 0x01, 0x20, 0x00, 0x41, 0x02, 0x6b,
    0x10, 0x01, 0x6a, 0x0b, 0x0b, 0x07, 0x00, 0x03, 0x40, 0x0c, 0x00, 0x0b,
    0x0b, 0x03, 0x00, 0x00, 0x0b, 0x04, 0x00, 0x10, 0x04, 0x0b, 0x06, 0x00,
    0x20, 0x00, 0x40, 0x00, 0x0b,
};

static unsigned char startwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x04, 0x01, 0x60,
    0x00, 0x00, 0x03, 0x02, 0x01, 0x00, 0x05, 0x03, 0x01, 0x00, 0x01, 0x07,
    0x05, 0x01, 0x01, 0x6d, 0x02, 0x00, 0x08, 0x01, 0x00, 0x0a, 0x0c, 0x01,
    0x0a, 0x00, 0x41, 0x03, 0x41, 0xe3, 0x00, 0x3a, 0x00, 0x00, 0x0b,
};

static unsigned char hoststartwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x04, 0x01, 0x60,
    0x00, 0x00, 0x02, 0x09, 0x01, 0x03, 0x65, 0x6e, 0x76, 0x01, 0x68, 0x00,
    0x00, 0x05, 0x03, 0x01, 0x00, 0x01, 0x07, 0x05, 0x01, 0x01, 0x6d, 0x02,
    0x00, 0x08, 0x01, 0x00,
};

static unsigned char hostwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x0d, 0x03, 0x60,
    0x01, 0x7f, 0x01, 0x7f, 0x60, 0x00, 0x00, 0x60, 0x00, 0x01, 0x7f, 0x02,
    0x11, 0x02, 0x03, 0x65, 0x6e, 0x76, 0x01, 0x68, 0x00, 0x00, 0x03, 0x65,
    0x6e, 0x76, 0x01, 0x79, 0x00, 0x01, 0x03, 0x04, 0x03, 0x00, 0x02, 0x01,
    0x05, 0x03, 0x01, 0x00, 0x01, 0x07, 0x1c, 0x04, 0x01, 0x6d, 0x02, 0x00,
    0x05, 0x63, 0x61, 0x6c, 0x6c, 0x68, 0x00, 0x02, 0x05, 0x63, 0x61, 0x6c,
    0x6c, 0x79, 0x00, 0x03, 0x04, 0x74, 0x72, 0x61, 0x70, 0x00, 0x04, 0x0a,
    0x13, 0x03, 0x06, 0x00, 0x20, 0x00, 0x10, 0x00, 0x0b, 0x06, 0x00, 0x10,
    0x01, 0x41, 0x05, 0x0b, 0x03, 0x00, 0x00, 0x0b,
};

static unsigned char limitswasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x04, 0x04, 0x01, 0x70,
    0x00, 0x05, 0x05, 0x03, 0x01, 0x00, 0x02,
};

static unsigned char reexportwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x07, 0x01, 0x60,
    0x02, 0x7f, 0x7f, 0x01, 0x7f, 0x02, 0x10, 0x02, 0x01, 0x61, 0x03, 0x61,
    0x64, 0x64, 0x00, 0x00, 0x01, 0x61, 0x01, 0x6d, 0x02, 0x00, 0x01, 0x07,
    0x08, 0x01, 0x04, 0x61, 0x64, 0x64, 0x32, 0x00, 0x00,
};

// nestwasm, from wat2wasm with the 2.0 flags:
//   (module
//     (import "env" "f" (func $f (param i32) (result i32)))
//     (import "env" "y" (func $y))
//     (memory (export "m") 1)
//     (table (export "t") 1 funcref)
//     (func $g (export "g") (param i32) (result i32)
//       local.get 0
//       if
//         local.get 0 call $f drop
//       end
//       call $y
//       i32.const 7)
//     (func $t2 (export "t2") (param i32) (result i32)
//       local.get 0 i32.const 0 i32.div_s)
//     (func (export "callf") (param i32) (result i32)
//       local.get 0 call $f)
//     (func $grow (param i32) (result i32)
//       local.get 0 memory.grow)
//     (func (export "deep") (param i32 i32) (result i32)
//       i32.const 1 call $grow drop
//       local.get 0 local.get 1 i32.add))
static unsigned char nestwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x0f, 0x03, 0x60,
    0x01, 0x7f, 0x01, 0x7f, 0x60, 0x00, 0x00, 0x60, 0x02, 0x7f, 0x7f, 0x01,
    0x7f, 0x02, 0x11, 0x02, 0x03, 0x65, 0x6e, 0x76, 0x01, 0x66, 0x00, 0x00,
    0x03, 0x65, 0x6e, 0x76, 0x01, 0x79, 0x00, 0x01, 0x03, 0x06, 0x05, 0x00,
    0x00, 0x00, 0x00, 0x02, 0x04, 0x04, 0x01, 0x70, 0x00, 0x01, 0x05, 0x03,
    0x01, 0x00, 0x01, 0x07, 0x21, 0x06, 0x01, 0x6d, 0x02, 0x00, 0x01, 0x74,
    0x01, 0x00, 0x01, 0x67, 0x00, 0x02, 0x02, 0x74, 0x32, 0x00, 0x03, 0x05,
    0x63, 0x61, 0x6c, 0x6c, 0x66, 0x00, 0x04, 0x04, 0x64, 0x65, 0x65, 0x70,
    0x00, 0x06, 0x0a, 0x35, 0x05, 0x10, 0x00, 0x20, 0x00, 0x04, 0x40, 0x20,
    0x00, 0x10, 0x00, 0x1a, 0x0b, 0x10, 0x01, 0x41, 0x07, 0x0b, 0x07, 0x00,
    0x20, 0x00, 0x41, 0x00, 0x6d, 0x0b, 0x06, 0x00, 0x20, 0x00, 0x10, 0x00,
    0x0b, 0x06, 0x00, 0x20, 0x00, 0x40, 0x00, 0x0b, 0x0c, 0x00, 0x41, 0x01,
    0x10, 0x05, 0x1a, 0x20, 0x00, 0x20, 0x01, 0x6a, 0x0b,
};

// v128wasm, from wat2wasm with the 2.0 flags:
//   (module
//     (import "env" "h" (func $h (param v128 i32 v128) (result i32 v128)))
//     (func (export "f") (param v128 i32 v128) (result v128 i32)
//       (local $r v128) (local $i i32)
//       local.get 0 local.get 1 local.get 2 call $h
//       local.set $r local.set $i
//       local.get $r local.get 0 i32x4.add
//       local.get $i i32.const 1 i32.add)
//     (func (export "g") (param v128 v128) (result v128)
//       local.get 0 local.get 1 i8x16.add))
static unsigned char v128wasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x17, 0x03, 0x60,
    0x03, 0x7b, 0x7f, 0x7b, 0x02, 0x7f, 0x7b, 0x60, 0x03, 0x7b, 0x7f, 0x7b,
    0x02, 0x7b, 0x7f, 0x60, 0x02, 0x7b, 0x7b, 0x01, 0x7b, 0x02, 0x09, 0x01,
    0x03, 0x65, 0x6e, 0x76, 0x01, 0x68, 0x00, 0x00, 0x03, 0x03, 0x02, 0x01,
    0x02, 0x07, 0x09, 0x02, 0x01, 0x66, 0x00, 0x01, 0x01, 0x67, 0x00, 0x02,
    0x0a, 0x29, 0x02, 0x1e, 0x02, 0x01, 0x7b, 0x01, 0x7f, 0x20, 0x00, 0x20,
    0x01, 0x20, 0x02, 0x10, 0x00, 0x21, 0x03, 0x21, 0x04, 0x20, 0x03, 0x20,
    0x00, 0xfd, 0xae, 0x01, 0x20, 0x04, 0x41, 0x01, 0x6a, 0x0b, 0x08, 0x00,
    0x20, 0x00, 0x20, 0x01, 0xfd, 0x6e, 0x0b,
};

// Two custom sections, "a" holding "xy" and "b" empty, and nothing else
static unsigned char customwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x00, 0x04, 0x01, 0x61,
    0x78, 0x79, 0x00, 0x02, 0x01, 0x62,
};


static int checks;
static int failures;

#define EXPECT(c)                                                           \
    do {                                                                    \
        checks++;                                                           \
        if (!(c)) {                                                         \
            failures++;                                                     \
            fprintf(stderr, "%s:%d: EXPECT(%s)\n", __FILE__, __LINE__, #c); \
        }                                                                   \
    } while (0)

#define COUNT(a)  ((swashm_Size)(sizeof(a) / sizeof(*(a))))

static char permmem[1<<21];
static char poolmem[48<<20];
static swashm_Size poolused;

static swashm_Arena region(swashm_Size len)
{
    swashm_Arena r;
    if (len > (swashm_Size)sizeof(poolmem) - poolused) {
        fprintf(stderr, "api: pool exhausted\n");
        exit(2);
    }
    r.beg = poolmem + poolused;
    r.end = r.beg + len;
    poolused += len;
    return r;
}

static swashm_Arena perm = {permmem, permmem + sizeof(permmem)};

static swashm_Module *load(unsigned char *wasm, swashm_Size len)
{
    swashm_Arena scratch = {0, 0};
    swashm_Str   input   = {wasm, len};
    swashm_Load  ld      = swashm_load(&perm, scratch, input, 0);
    EXPECT(ld.module != 0);
    if (!ld.module) {
        fprintf(stderr, "api: load: %.*s\n", (int)ld.message.len,
                (char *)ld.message.data);
    }
    return ld.module;
}

#define LOAD(w) load(w, COUNT(w))

static int streq(swashm_Str a, char const *b)
{
    size_t len = strlen(b);
    return a.len==(swashm_Size)len && (!len || !memcmp(a.data, b, len));
}

static swashm_Str S(char const *s)
{
    swashm_Str r;
    r.data = (unsigned char *)s;
    r.len  = (swashm_Size)strlen(s);
    return r;
}

static swashm_Val i32v(int v)
{
    swashm_Val r;
    memset(&r, 0, sizeof(r));
    r.type   = SWASHM_I32;
    r.as.i32 = v;
    return r;
}

static swashm_Val typed(swashm_Type t)
{
    swashm_Val r;
    memset(&r, 0, sizeof(r));
    r.type = t;
    return r;
}

static swashm_ExternType limits(int kind, swashm_Type type,
                                unsigned long long min,
                                unsigned long long max, int flags)
{
    swashm_ExternType t;
    memset(&t, 0, sizeof(t));
    t.kind  = kind;
    t.type  = type;
    t.min   = min;
    t.max   = max;
    t.flags = flags;
    return t;
}

static swashm_Extern ext(int kind, void *p)
{
    swashm_Extern e;
    e.kind   = kind;
    e.as.ptr = p;
    return e;
}

static swashm_Func *exportfunc(swashm_Instance *inst, char const *name)
{
    swashm_Extern e = swashm_export(inst, S(name));
    EXPECT(e.kind == SWASHM_EXTERN_FUNC);
    return e.as.func;
}

static int nopcalls;

static int nop(swashm_Call *call)
{
    (void)call;
    nopcalls++;
    return SWASHM_OK;
}


// Stores, execs, fuel, types

static void test_store(void)
{
    swashm_Arena  tiny  = region(32);
    swashm_Arena  keep  = tiny;
    EXPECT(!swashm_newstore(&tiny, 0));
    EXPECT(tiny.beg==keep.beg && tiny.end==keep.end);
    EXPECT(!swashm_newstore(0, 0));

    swashm_Arena  r = region(4<<20);
    swashm_Store *s = swashm_newstore(&r, 0);
    EXPECT(s && r.beg==r.end);
    swashm_Exec  *x = swashm_newexec(s, 0);
    EXPECT(x != 0);
    EXPECT(swashm_fuel(x) == SWASHM_FUELMAX);
    swashm_setfuel(x, -1);
    EXPECT(swashm_fuel(x) == 0);
    swashm_setfuel(x, 0x7fffffffffffffffLL);
    EXPECT(swashm_fuel(x) == SWASHM_FUELMAX);
    swashm_ExecConfig big;
    memset(&big, 0, sizeof(big));
    big.stack = 16<<20;
    EXPECT(!swashm_newexec(s, &big));

    swashm_Type p[2] = {SWASHM_I32, SWASHM_F64};
    swashm_Type q[1] = {SWASHM_EXTERNREF};
    swashm_FuncType *t  = swashm_newfunctype(s, p, 2, q, 1);
    swashm_FuncType *t2 = swashm_newfunctype(s, p, 2, q, 1);
    EXPECT(t && t==t2);
    swashm_Signature sig = swashm_signature(t);
    EXPECT(sig.nparams==2 && sig.nresults==1 && sig.params[1]==SWASHM_F64);
    EXPECT(sig.results[0] == SWASHM_EXTERNREF);
    swashm_Func *f = swashm_newfunc(s, t, nop, 0);
    EXPECT(f && swashm_functypeof(f)==t);
    swashm_Extern fe = ext(SWASHM_EXTERN_FUNC, f);
    swashm_ExternType et = swashm_externtype(fe);
    EXPECT(et.kind==SWASHM_EXTERN_FUNC && et.sig.nparams==2);

    // Misuse is refused, not followed
    EXPECT(swashm_call(x, 0, 0, 0, 0, 0).status == SWASHM_BADCALL);
    EXPECT(swashm_call(0, f, 0, 0, 0, 0).status == SWASHM_BADCALL);
    swashm_Val args[2] = {i32v(1), typed(SWASHM_F64)};
    swashm_Val res;
    EXPECT(swashm_call(x, f, args, 1, &res, 1).status == SWASHM_BADCALL);
    args[1].type = SWASHM_F32;
    EXPECT(swashm_call(x, f, args, 2, &res, 1).status == SWASHM_BADCALL);
    EXPECT(swashm_resume(x).status == SWASHM_BADCALL);
    swashm_abandon(x);
    EXPECT(swashm_instancestate(0) == SWASHM_FAILED);
    EXPECT(!swashm_moduleof(0) && !swashm_memoryof(0, 0));
    EXPECT(swashm_backtrace(x, 0, 0) == 0);
    EXPECT(streq(swashm_statusname(SWASHM_LINKERR), "link error"));
    EXPECT(nopcalls == 0);

    // The execution tests' modules load, and their imports read back
    swashm_Module *hm = LOAD(hostwasm);
    swashm_Module *sm = LOAD(startwasm);
    swashm_Module *hs = LOAD(hoststartwasm);
    if (hm && sm && hs) {
        EXPECT(swashm_importcount(hm) == 2);
        EXPECT(swashm_importcount(sm) == 0);
        swashm_Port h = swashm_importinfo(hs, 0);
        EXPECT(streq(h.module, "env") && streq(h.name, "h"));
        EXPECT(h.type.kind==SWASHM_EXTERN_FUNC && h.type.sig.nparams==0);

        // An import count that differs from the module's is misuse
        swashm_Result res = swashm_instantiate(x, hs, 0, 0);
        EXPECT(res.status==SWASHM_BADCALL && !res.instance);
    }
}


// Host objects, the linker, imports

static void test_link(void)
{
    swashm_Arena   r = region(4<<20);
    swashm_Store  *s = swashm_newstore(&r, 0);
    swashm_Exec   *x = swashm_newexec(s, 0);
    swashm_Module *m = LOAD(importswasm);
    if (!s || !x || !m) {
        return;
    }
    EXPECT(swashm_importcount(m) == 5);

    swashm_Type i32 = SWASHM_I32;
    swashm_Func *f = swashm_newfunc(s, swashm_newfunctype(s, &i32, 1, &i32, 1),
                                    nop, 0);
    swashm_ExternType tt = limits(SWASHM_EXTERN_TABLE, SWASHM_FUNCREF,
                                  10, 20, SWASHM_HASMAX);
    swashm_Table *t = swashm_newtable(s, &tt, typed(SWASHM_FUNCREF));
    swashm_ExternType mt = limits(SWASHM_EXTERN_MEMORY, 0, 1, 2,
                                  SWASHM_HASMAX);
    swashm_Memory *mem = swashm_newmemory(s, &mt);
    swashm_ExternType gt = limits(SWASHM_EXTERN_GLOBAL, SWASHM_I32, 0, 0, 0);
    swashm_Global *g = swashm_newglobal(s, &gt, i32v(666));
    swashm_ExternType mgt = limits(SWASHM_EXTERN_GLOBAL, SWASHM_I64, 0, 0,
                                   SWASHM_MUTABLE);
    swashm_Global *mg = swashm_newglobal(s, &mgt, typed(SWASHM_I64));
    EXPECT(f && t && mem && g && mg);

    swashm_Linker *l = swashm_newlinker(s);
    swashm_Str env = S("env");
    EXPECT(swashm_define(l, env, S("f"), ext(SWASHM_EXTERN_FUNC, f)) == 0);
    EXPECT(swashm_define(l, env, S("t"), ext(SWASHM_EXTERN_TABLE, t)) == 0);
    EXPECT(swashm_define(l, env, S("m"), ext(SWASHM_EXTERN_MEMORY, mem)) == 0);
    EXPECT(swashm_define(l, env, S("g"), ext(SWASHM_EXTERN_GLOBAL, g)) == 0);

    swashm_Extern imports[5];
    swashm_Result res = swashm_resolve(l, m, imports, 5);
    EXPECT(res.status==SWASHM_LINKERR && res.import==4);
    EXPECT(streq(res.message, "unknown import"));
    res = swashm_instantiate(x, m, imports, 5);
    EXPECT(res.status==SWASHM_LINKERR && res.import==4 && !res.instance);
    EXPECT(streq(res.message, "unknown import"));

    // The linker ignores kinds: a mismatch is instantiate's
    EXPECT(swashm_define(l, env, S("mg"), ext(SWASHM_EXTERN_GLOBAL, g)) == 0);
    res = swashm_resolve(l, m, imports, 5);
    EXPECT(res.status == SWASHM_OK);
    res = swashm_instantiate(x, m, imports, 5);
    EXPECT(res.status==SWASHM_LINKERR && res.import==4);
    EXPECT(streq(res.message, "incompatible import type"));
    EXPECT(swashm_define(l, env, S("mg"), ext(SWASHM_EXTERN_GLOBAL, mg)) == 0);
    swashm_resolve(l, m, imports, 5);
    res = swashm_instantiate(x, m, imports, 5);
    EXPECT(res.status==SWASHM_OK && res.instance);
    swashm_Instance *inst = res.instance;
    if (!inst) {
        return;
    }
    EXPECT(swashm_instancestate(inst)==SWASHM_READY);
    EXPECT(swashm_moduleof(inst) == m);
    EXPECT(swashm_export(inst, S("f")).as.func == f);
    EXPECT(swashm_export(inst, S("t")).as.table == t);
    EXPECT(swashm_export(inst, S("m")).as.memory == mem);
    EXPECT(swashm_export(inst, S("g")).as.global == g);
    EXPECT(swashm_memoryof(inst, 0) == mem);
    EXPECT(!swashm_export(inst, S("x")).kind);

    // Current sizes count: a memory of 0 pages links once it grows
    swashm_ExternType m0 = limits(SWASHM_EXTERN_MEMORY, 0, 0, 2,
                                  SWASHM_HASMAX);
    swashm_Memory *small = swashm_newmemory(s, &m0);
    imports[2] = ext(SWASHM_EXTERN_MEMORY, small);
    res = swashm_instantiate(x, m, imports, 5);
    EXPECT(res.status==SWASHM_LINKERR && res.import==2);
    EXPECT(swashm_memgrow(small, 1) == 0);
    EXPECT(swashm_memgrow(small, 2) == -1);
    res = swashm_instantiate(x, m, imports, 5);
    EXPECT(res.status == SWASHM_OK);
    swashm_ExternType st = swashm_externtype(ext(SWASHM_EXTERN_MEMORY, small));
    EXPECT(st.min==1 && st.max==2 && st.flags==SWASHM_HASMAX);

    // A registered instance serves later imports
    EXPECT(swashm_defineinstance(l, S("test"), inst) == SWASHM_OK);
    EXPECT(swashm_define(l, S("test"), S("x"), ext(9, f)) == SWASHM_BADCALL);
    swashm_Module *add = LOAD(addwasm);
    swashm_Result  ra  = swashm_instantiate(x, add, 0, 0);
    EXPECT(ra.status == SWASHM_OK);
    EXPECT(swashm_defineinstance(l, S("a"), ra.instance) == SWASHM_OK);
    swashm_Module *re = LOAD(reexportwasm);
    swashm_Extern  reimp[2];
    res = swashm_resolve(l, re, reimp, 2);
    EXPECT(res.status == SWASHM_OK);
    res = swashm_instantiate(x, re, reimp, 2);
    EXPECT(res.status == SWASHM_OK);
    if (res.instance) {
        EXPECT(swashm_export(res.instance, S("add2")).as.func ==
               swashm_export(ra.instance, S("add")).as.func);
    }
    EXPECT(swashm_resolve(l, re, reimp, 1).status == SWASHM_BADCALL);
}


// Initializers and segments

static void test_init(void)
{
    swashm_Arena   r = region(4<<20);
    swashm_Store  *s = swashm_newstore(&r, 0);
    swashm_Exec   *x = swashm_newexec(s, 0);
    if (!s || !x) {
        return;
    }

    swashm_Module *gm = LOAD(globalswasm);
    swashm_ExternType gt = limits(SWASHM_EXTERN_GLOBAL, SWASHM_I32, 0, 0, 0);
    swashm_Extern gimp = ext(SWASHM_EXTERN_GLOBAL,
                             swashm_newglobal(s, &gt, i32v(666)));
    swashm_Result res = swashm_instantiate(x, gm, &gimp, 1);
    EXPECT(res.status == SWASHM_OK);
    if (res.instance) {
        swashm_Instance *inst = res.instance;
        swashm_Val v = swashm_globalget(swashm_export(inst, S("i32")).as.global);
        EXPECT(v.type==SWASHM_I32 && v.as.i32==42);
        v = swashm_globalget(swashm_export(inst, S("copy")).as.global);
        EXPECT(v.as.i32 == 666);
        v = swashm_globalget(swashm_export(inst, S("f64")).as.global);
        EXPECT(v.type==SWASHM_F64 && v.as.f64==0xc002000000000000ull);
        v = swashm_globalget(swashm_export(inst, S("fref")).as.global);
        EXPECT(v.type==SWASHM_FUNCREF && v.as.func==exportfunc(inst, "h"));
        swashm_Global *i64 = swashm_export(inst, S("i64")).as.global;
        swashm_Val nv = typed(SWASHM_I64);
        nv.as.i64 = 5;
        EXPECT(swashm_globalset(i64, nv) == SWASHM_OK);
        EXPECT(swashm_globalget(i64).as.i64 == 5);
        EXPECT(swashm_globalset(i64, i32v(5)) == SWASHM_BADCALL);
        swashm_Global *i32 = swashm_export(inst, S("i32")).as.global;
        EXPECT(swashm_globalset(i32, i32v(1)) == SWASHM_BADCALL);
        swashm_ExternType et = swashm_externtype(ext(SWASHM_EXTERN_GLOBAL, i64));
        EXPECT(et.type==SWASHM_I64 && et.flags==SWASHM_MUTABLE);
        v = swashm_globalget(swashm_export(inst, S("v128")).as.global);
        EXPECT(v.type==SWASHM_V128 && v.as.v128.bytes[8]==3);
    }

    swashm_Module *sm = LOAD(segmentswasm);
    res = swashm_instantiate(x, sm, 0, 0);
    EXPECT(res.status == SWASHM_OK);
    if (res.instance) {
        swashm_Instance *inst = res.instance;
        swashm_Table *t = swashm_export(inst, S("t")).as.table;
        EXPECT(swashm_tablesize(t) == 4);
        EXPECT(!swashm_tableget(t, 0).as.func);
        EXPECT(swashm_tableget(t, 1).as.func == exportfunc(inst, "a"));
        EXPECT(swashm_tableget(t, 2).as.func == exportfunc(inst, "b"));
        EXPECT(!swashm_tableget(t, 4).type);
        swashm_Str b = swashm_membytes(swashm_export(inst, S("m")).as.memory);
        EXPECT(b.len==65536 && !memcmp(b.data+8, "hello", 5));
        EXPECT(swashm_tablegrow(t, 2, typed(SWASHM_FUNCREF)) == 4);
        EXPECT(swashm_tablesize(t) == 6);
        swashm_Val fv = typed(SWASHM_FUNCREF);
        fv.as.func = exportfunc(inst, "a");
        EXPECT(swashm_tableset(t, 5, fv) == SWASHM_OK);
        EXPECT(swashm_tableget(t, 5).as.func == fv.as.func);
    }

    // Out of bounds segments trap, and earlier writes stay
    swashm_Module *eo = LOAD(elemoobwasm);
    swashm_ExternType tt = limits(SWASHM_EXTERN_TABLE, SWASHM_FUNCREF, 3, 0, 0);
    swashm_Table *t = swashm_newtable(s, &tt, typed(SWASHM_FUNCREF));
    swashm_ExternType mt = limits(SWASHM_EXTERN_MEMORY, 0, 1, 0, 0);
    swashm_Memory *mem = swashm_newmemory(s, &mt);
    swashm_Extern eimp[2] = {
        ext(SWASHM_EXTERN_TABLE, t), ext(SWASHM_EXTERN_MEMORY, mem)
    };
    res = swashm_instantiate(x, eo, eimp, 2);
    EXPECT(res.status==SWASHM_TRAP && res.trap==SWASHM_TRAP_TABLE);
    EXPECT(streq(res.message, "out of bounds table access"));
    EXPECT(res.instance && swashm_instancestate(res.instance)==SWASHM_FAILED);
    EXPECT(swashm_tableget(t, 0).as.func != 0);
    EXPECT(!swashm_tableget(t, 2).as.func);
    EXPECT(!swashm_export(res.instance, S("f")).kind);
    EXPECT(!swashm_membytes(mem).data[0]);

    swashm_Module *dm = LOAD(dataoobwasm);
    swashm_Extern dimp = ext(SWASHM_EXTERN_MEMORY, mem);
    res = swashm_instantiate(x, dm, &dimp, 1);
    EXPECT(res.status==SWASHM_TRAP && res.trap==SWASHM_TRAP_MEMORY);
    EXPECT(streq(res.message, "out of bounds memory access"));
    EXPECT(!memcmp(swashm_membytes(mem).data, "ab", 2));

    // The store's caps
    swashm_Module *lm = LOAD(limitswasm);
    swashm_Arena   rl = region(2<<20);
    swashm_Config  cl;
    memset(&cl, 0, sizeof(cl));
    cl.mempages = 1;
    swashm_Store  *sl = swashm_newstore(&rl, &cl);
    swashm_ExecConfig ec;
    memset(&ec, 0, sizeof(ec));
    ec.stack = 4096;
    swashm_Exec   *xl = swashm_newexec(sl, &ec);
    res = swashm_instantiate(xl, lm, 0, 0);
    EXPECT(res.status==SWASHM_LIMIT && !res.instance);
}


// The linear memory hook

static char hookbuf[1<<18];
static int  hookfrees;

static void *hook(void *ctx, void *ptr, swashm_Size old, swashm_Size size,
                  swashm_Size max)
{
    (void)ctx;
    (void)max;
    if (!ptr) {
        if (size > (swashm_Size)sizeof(hookbuf)) {
            return 0;
        }
        memset(hookbuf, 0, (size_t)size);
        return hookbuf;
    } else if (!size) {
        hookfrees++;
        return 0;
    } else if (size > (swashm_Size)sizeof(hookbuf)) {
        return 0;
    }
    memset(hookbuf+old, 0, (size_t)(size - old));
    return ptr;
}

static void test_hook(void)
{
    swashm_Arena  r = region(1<<20);
    swashm_Config c;
    memset(&c, 0, sizeof(c));
    c.alloc = hook;
    swashm_Store *s = swashm_newstore(&r, &c);
    swashm_ExternType mt = limits(SWASHM_EXTERN_MEMORY, 0, 1, 8,
                                  SWASHM_HASMAX);
    swashm_Memory *m = swashm_newmemory(s, &mt);
    EXPECT(m && swashm_membytes(m).data==(unsigned char *)hookbuf);
    EXPECT(swashm_memgrow(m, 2) == 1);
    EXPECT(swashm_membytes(m).data == (unsigned char *)hookbuf);
    EXPECT(swashm_membytes(m).len == 3*65536);
    EXPECT(swashm_memgrow(m, 2) == -1);     // the hook refuses
    EXPECT(swashm_membytes(m).len == 3*65536);
    swashm_release(s);
    EXPECT(hookfrees == 1);
}


#if SWASHM_API_EXEC
// Execution: needs the translator, the linker and the interpreter (M2)

static int hostmode;
static int yieldcalls;
static int yieldresumed;
static swashm_Func *nestedadd;

static int doubler(swashm_Call *call)
{
    swashm_Memory *mem = swashm_memoryof(call->caller, 0);
    EXPECT(mem!=0 || !call->caller);       // no caller: called directly
    EXPECT(call->nparams==1 && call->nresults==1);
    if (mem) {
        swashm_membytes(mem).data[10] = 77;
    }
    int v = (int)(unsigned)call->slots[0];
    switch (hostmode) {
    case 1: {                               // a reentrant call
        swashm_Val args[2] = {i32v(v), i32v(100)};
        swashm_Val res;
        swashm_Result r = swashm_call(call->exec, nestedadd, args, 2, &res, 1);
        EXPECT(r.status == SWASHM_OK);
        v = res.as.i32;
    } break;
    case 2:
        return swashm_trap(call, S("host says no"));
    default:
        v *= 2;
    }
    call->slots[0] = (unsigned)v;
    return SWASHM_OK;
}

static int yielder(swashm_Call *call)
{
    yieldcalls++;
    if (!call->resumed) {
        return SWASHM_YIELDED;
    }
    yieldresumed++;
    return SWASHM_OK;
}

static void test_exec(void)
{
    swashm_Arena   r = region(8<<20);
    swashm_Store  *s = swashm_newstore(&r, 0);
    swashm_Exec   *x = swashm_newexec(s, 0);
    swashm_Module *m = LOAD(addwasm);
    swashm_Result  res = swashm_instantiate(x, m, 0, 0);
    EXPECT(res.status == SWASHM_OK);
    swashm_Instance *inst = res.instance;
    if (!inst) {
        return;
    }

    swashm_Val args[2] = {i32v(2), i32v(3)};
    swashm_Val out;
    res = swashm_call(x, exportfunc(inst, "add"), args, 2, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.type==SWASHM_I32 && out.as.i32==5);

    long long before = swashm_fuel(x);
    args[0] = i32v(20);
    res = swashm_call(x, exportfunc(inst, "fib"), args, 1, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.i32==6765);
    EXPECT(swashm_fuel(x) < before);

    unsigned long long slots[2] = {40, 2};
    res = swashm_callraw(x, exportfunc(inst, "add"), slots, 2);
    EXPECT(res.status==SWASHM_OK && slots[0]==42);

    // Fuel stops are resumable; abandoning drops the call
    swashm_Func *loop = exportfunc(inst, "loop");
    swashm_setfuel(x, 1000);
    res = swashm_call(x, loop, 0, 0, 0, 0);
    EXPECT(res.status==SWASHM_OUTOFFUEL && res.resumable && res.need>0);
    EXPECT(swashm_call(x, loop, 0, 0, 0, 0).status == SWASHM_BADCALL);
    swashm_setfuel(x, 1000);
    res = swashm_resume(x);
    EXPECT(res.status==SWASHM_OUTOFFUEL && res.resumable);
    swashm_abandon(x);
    EXPECT(swashm_resume(x).status == SWASHM_BADCALL);
    swashm_setfuel(x, SWASHM_FUELMAX);
    swashm_interrupt(x);
    res = swashm_call(x, loop, 0, 0, 0, 0);
    EXPECT(res.status==SWASHM_INTERRUPTED && res.resumable);
    swashm_abandon(x);

    // Traps, exhaustion, backtraces
    res = swashm_call(x, exportfunc(inst, "trap"), 0, 0, 0, 0);
    EXPECT(res.status==SWASHM_TRAP && res.trap==SWASHM_TRAP_UNREACHABLE);
    EXPECT(streq(res.message, "unreachable"));
    swashm_Frame frames[4];
    EXPECT(swashm_backtrace(x, frames, 4) == 1);
    EXPECT(frames[0].funcidx==3 && frames[0].instance==inst);
    res = swashm_call(x, exportfunc(inst, "rec"), 0, 0, 0, 0);
    EXPECT(res.status == SWASHM_EXHAUSTED);
    EXPECT(streq(res.message, "call stack exhausted"));
    EXPECT(swashm_backtrace(x, frames, 4) > 4);

    // memory.grow
    args[0] = i32v(2);
    res = swashm_call(x, exportfunc(inst, "grow"), args, 1, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.i32==1);
    swashm_Memory *mem = swashm_export(inst, S("m")).as.memory;
    EXPECT(swashm_membytes(mem).len == 3*65536);

    // Host functions: arguments in place, the caller's memory, traps,
    // yields, reentrant calls
    swashm_Type i32 = SWASHM_I32;
    swashm_FuncType *ii = swashm_newfunctype(s, &i32, 1, &i32, 1);
    swashm_FuncType *vv = swashm_newfunctype(s, 0, 0, 0, 0);
    swashm_Extern himp[2] = {
        ext(SWASHM_EXTERN_FUNC, swashm_newfunc(s, ii, doubler, 0)),
        ext(SWASHM_EXTERN_FUNC, swashm_newfunc(s, vv, yielder, 0))
    };
    swashm_Module *hm = LOAD(hostwasm);
    res = swashm_instantiate(x, hm, himp, 2);
    EXPECT(res.status == SWASHM_OK);
    swashm_Instance *hi = res.instance;
    if (!hi) {
        return;
    }
    nestedadd = exportfunc(inst, "add");
    args[0] = i32v(21);
    res = swashm_call(x, exportfunc(hi, "callh"), args, 1, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.i32==42);
    EXPECT(swashm_membytes(swashm_export(hi, S("m")).as.memory).data[10] == 77);
    hostmode = 1;
    res = swashm_call(x, exportfunc(hi, "callh"), args, 1, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.i32==121);
    hostmode = 2;
    res = swashm_call(x, exportfunc(hi, "callh"), args, 1, &out, 1);
    EXPECT(res.status==SWASHM_TRAP && res.trap==SWASHM_TRAP_HOST);
    EXPECT(streq(res.message, "host says no"));
    hostmode = 0;
    res = swashm_call(x, exportfunc(hi, "cally"), 0, 0, &out, 1);
    EXPECT(res.status==SWASHM_YIELDED && res.resumable && yieldcalls==1);
    res = swashm_resume(x);
    EXPECT(res.status==SWASHM_OK && out.as.i32==5);
    EXPECT(yieldcalls==2 && yieldresumed==1);
    res = swashm_call(x, himp[0].as.func, args, 1, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.i32==42);

    // Start functions
    swashm_Module *sm = LOAD(startwasm);
    res = swashm_instantiate(x, sm, 0, 0);
    EXPECT(res.status == SWASHM_OK);
    if (res.instance) {
        swashm_Memory *sm0 = swashm_export(res.instance, S("m")).as.memory;
        EXPECT(swashm_membytes(sm0).data[3] == 99);
    }
    swashm_Module *hs = LOAD(hoststartwasm);
    swashm_Extern  nopimp = ext(SWASHM_EXTERN_FUNC, swashm_newfunc(s, vv, nop, 0));
    nopcalls = 0;
    res = swashm_instantiate(x, hs, &nopimp, 1);
    EXPECT(res.status==SWASHM_OK && nopcalls==1);
}


// v128 through host function slots and the raw interface: two slots
// per v128 holding its 16-byte little-endian image, in either byte
// order of the host

static int v128calls;
static int v128bad;

// (v128 i32 v128) -> (i32 v128): arguments a, i, b in slots 0-1, 2,
// 3-4; results i*10 in slot 0 and a+b bytewise in slots 1-2
static int v128host(swashm_Call *call)
{
    unsigned char a[16], b[16], r[16];
    v128calls++;
    if (call->nparams!=5 || call->nresults!=3) {
        v128bad++;
        return SWASHM_OK;
    }
    memcpy(a, call->slots+0, 16);
    unsigned i = (unsigned)call->slots[2];
    memcpy(b, call->slots+3, 16);
    for (int k = 0; k < 16; k++) {
        v128bad += a[k]!=k || b[k]!=100+k;
        r[k] = (unsigned char)(a[k] + b[k]);
    }
    v128bad += i != 7;
    call->slots[0] = i * 10;
    memcpy(call->slots+1, r, 16);
    return SWASHM_OK;
}

static void test_v128(void)
{
    swashm_Arena   r = region(4<<20);
    swashm_Store  *s = swashm_newstore(&r, 0);
    swashm_Exec   *x = swashm_newexec(s, 0);
    swashm_Type    p[3] = {SWASHM_V128, SWASHM_I32, SWASHM_V128};
    swashm_Type    q[2] = {SWASHM_I32, SWASHM_V128};
    swashm_Func   *h = swashm_newfunc(s, swashm_newfunctype(s, p, 3, q, 2),
                                      v128host, 0);
    swashm_Extern  himp = ext(SWASHM_EXTERN_FUNC, h);
    swashm_Module *m = LOAD(v128wasm);
    swashm_Result  res = swashm_instantiate(x, m, &himp, 1);
    EXPECT(res.status == SWASHM_OK);
    swashm_Instance *inst = res.instance;
    if (!inst) {
        return;
    }

    swashm_Val args[3] = {typed(SWASHM_V128), i32v(7), typed(SWASHM_V128)};
    for (int k = 0; k < 16; k++) {
        args[0].as.v128.bytes[k] = (unsigned char)k;
        args[2].as.v128.bytes[k] = (unsigned char)(100 + k);
    }

    // Wasm to host and back: f returns (a+b) + a as i32x4, with no
    // carries between bytes, and i*10 + 1
    swashm_Val out[2];
    memset(out, 0, sizeof(out));
    res = swashm_call(x, exportfunc(inst, "f"), args, 3, out, 2);
    EXPECT(res.status == SWASHM_OK);
    EXPECT(v128calls==1 && !v128bad);
    EXPECT(out[0].type==SWASHM_V128 && out[1].type==SWASHM_I32);
    EXPECT(out[1].as.i32 == 71);
    int ok = 1;
    for (int k = 0; k < 16; k++) {
        ok &= out[0].as.v128.bytes[k] == 100 + 3*k;
    }
    EXPECT(ok);

    // The host function called directly, through Vals and raw slots
    memset(out, 0, sizeof(out));
    res = swashm_call(x, h, args, 3, out, 2);
    EXPECT(res.status==SWASHM_OK && v128calls==2 && !v128bad);
    EXPECT(out[0].type==SWASHM_I32 && out[0].as.i32==70);
    EXPECT(out[1].type == SWASHM_V128);
    ok = 1;
    for (int k = 0; k < 16; k++) {
        ok &= out[1].as.v128.bytes[k] == 100 + 2*k;
    }
    EXPECT(ok);

    unsigned long long slots[5];
    memcpy(slots+0, args[0].as.v128.bytes, 16);
    slots[2] = 7;
    memcpy(slots+3, args[2].as.v128.bytes, 16);
    EXPECT(swashm_callraw(x, h, slots, 4).status == SWASHM_BADCALL);
    EXPECT(v128calls == 2);
    res = swashm_callraw(x, h, slots, 5);
    EXPECT(res.status==SWASHM_OK && v128calls==3 && !v128bad);
    EXPECT((unsigned)slots[0] == 70);
    unsigned char bytes[16];
    memcpy(bytes, slots+1, 16);
    ok = 1;
    for (int k = 0; k < 16; k++) {
        ok &= bytes[k] == 100 + 2*k;
    }
    EXPECT(ok);

    // Raw calls into Wasm: g's four argument slots and two result slots
    swashm_Func *g = exportfunc(inst, "g");
    memcpy(slots+0, args[0].as.v128.bytes, 16);
    memcpy(slots+2, args[2].as.v128.bytes, 16);
    EXPECT(swashm_callraw(x, g, slots, 3).status == SWASHM_BADCALL);
    res = swashm_callraw(x, g, slots, 4);
    EXPECT(res.status == SWASHM_OK);
    memcpy(bytes, slots, 16);
    ok = 1;
    for (int k = 0; k < 16; k++) {
        ok &= bytes[k] == 100 + 2*k;
    }
    EXPECT(ok);

    // f raw: five argument slots, three result slots, through the host
    memcpy(slots+0, args[0].as.v128.bytes, 16);
    slots[2] = 7;
    memcpy(slots+3, args[2].as.v128.bytes, 16);
    res = swashm_callraw(x, exportfunc(inst, "f"), slots, 5);
    EXPECT(res.status==SWASHM_OK && v128calls==4 && !v128bad);
    memcpy(bytes, slots, 16);
    ok = 1;
    for (int k = 0; k < 16; k++) {
        ok &= bytes[k] == 100 + 3*k;
    }
    EXPECT(ok && (unsigned)slots[2]==71);
}


// Nested calls whose failure the host ignores, passes on, or follows
// with its own; backtraces through host functions; calls into a store
// from its memory hook; stale reference words

static int           nestmode;
static swashm_Func  *nestg;
static swashm_Func  *nestt2;
static swashm_Func  *nestcallf;
static int           nestystatus;
static int           nestycalls;
static int           nestyresumed;
static swashm_Frame  nestfr[8];
static swashm_Size   nestn;

static int nestf(swashm_Call *call)
{
    swashm_Val    arg = i32v(nestmode==0 ? 0 : 5);
    swashm_Val    res;
    swashm_Result r;
    switch (nestmode) {
    case 0:                                 // g(0) yields, unresumable:
        r = swashm_call(call->exec, nestg, &arg, 1, &res, 1);
        nestystatus = r.status;             //   ignored
        EXPECT(!r.resumable);
        return SWASHM_OK;
    case 1:                                 // a nested trap, passed on
        r = swashm_call(call->exec, nestt2, &arg, 1, &res, 1);
        nestn = swashm_backtrace(call->exec, nestfr, 8);
        return r.status;
    case 2:                                 // a nested trap, swallowed
        r = swashm_call(call->exec, nestt2, &arg, 1, &res, 1);
        EXPECT(r.status == SWASHM_TRAP);
        return SWASHM_OK;
    case 3:
        return swashm_trap(call, S("nest says no"));
    case 4:
        return call->resumed ? SWASHM_OK : SWASHM_YIELDED;
    case 5:                                 // recursion to the reentry cap
        r = swashm_call(call->exec, nestcallf, &arg, 1, &res, 1);
        return r.status;
    }
    return SWASHM_OK;
}

static int nesty(swashm_Call *call)
{
    nestycalls++;
    if (!call->resumed) {
        return SWASHM_YIELDED;
    }
    nestyresumed++;
    return SWASHM_OK;
}

static swashm_Instance *nestinst(swashm_Store *s, swashm_Exec *x,
                                 swashm_Func **hf)
{
    swashm_Type      i32 = SWASHM_I32;
    swashm_FuncType *ii  = swashm_newfunctype(s, &i32, 1, &i32, 1);
    swashm_FuncType *vv  = swashm_newfunctype(s, 0, 0, 0, 0);
    swashm_Extern    imp[2];
    *hf    = swashm_newfunc(s, ii, nestf, 0);
    imp[0] = ext(SWASHM_EXTERN_FUNC, *hf);
    imp[1] = ext(SWASHM_EXTERN_FUNC, swashm_newfunc(s, vv, nesty, 0));
    swashm_Result res = swashm_instantiate(x, LOAD(nestwasm), imp, 2);
    EXPECT(res.status == SWASHM_OK);
    if (res.instance) {
        nestg     = exportfunc(res.instance, "g");
        nestt2    = exportfunc(res.instance, "t2");
        nestcallf = exportfunc(res.instance, "callf");
    }
    return res.instance;
}

static void test_nest(void)
{
    swashm_Arena   r  = region(4<<20);
    swashm_Config  c;
    memset(&c, 0, sizeof(c));
    c.reentry = 3;
    swashm_Store  *s  = swashm_newstore(&r, &c);
    swashm_Exec   *x  = swashm_newexec(s, 0);
    swashm_Func   *hf = 0;
    swashm_Instance *inst = nestinst(s, x, &hf);
    if (!inst) {
        return;
    }
    swashm_Val    arg = i32v(1);
    swashm_Val    out;
    swashm_Frame  fr[8];
    swashm_Result res;

    // A nested stop the host ignores is no resume: the outer call of y
    // yields afresh, resumable, and only its rerun is resumed
    nestmode = 0;
    res = swashm_call(x, nestg, &arg, 1, &out, 1);
    EXPECT(nestystatus == SWASHM_YIELDED);
    EXPECT(res.status==SWASHM_YIELDED && res.resumable);
    EXPECT(nestycalls==2 && nestyresumed==0);
    res = swashm_resume(x);
    EXPECT(res.status==SWASHM_OK && out.as.i32==7);
    EXPECT(nestycalls==3 && nestyresumed==1);

    // A nested trap passed on keeps the stack it came from, innermost
    // first, the same from inside the host and after: t2, the host
    // function, callf
    nestmode = 1;
    res = swashm_call(x, nestcallf, &arg, 1, &out, 1);
    EXPECT(res.status==SWASHM_TRAP && res.trap==SWASHM_TRAP_DIVZERO);
    EXPECT(swashm_backtrace(x, fr, 8) == 3);
    EXPECT(fr[0].funcidx==3 && fr[0].instance==inst && fr[0].func==nestt2);
    EXPECT(fr[1].funcidx==-1 && fr[1].offset==-1 && !fr[1].instance);
    EXPECT(fr[1].func == hf);
    EXPECT(fr[2].funcidx==4 && fr[2].func==nestcallf);
    EXPECT(nestn==3 && nestfr[0].funcidx==3 && nestfr[1].func==hf);
    EXPECT(nestfr[2].offset == fr[2].offset);

    // A host function that traps or stops by itself is the innermost
    // frame, whether called from Wasm or directly; a swallowed nested
    // trap leaves nothing behind
    nestmode = 2;
    res = swashm_call(x, nestcallf, &arg, 1, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.i32==1);
    nestmode = 3;
    res = swashm_call(x, nestcallf, &arg, 1, &out, 1);
    EXPECT(res.status==SWASHM_TRAP && res.trap==SWASHM_TRAP_HOST);
    EXPECT(streq(res.message, "nest says no"));
    EXPECT(swashm_backtrace(x, fr, 8) == 2);
    EXPECT(fr[0].func==hf && fr[0].funcidx==-1 && !fr[0].instance);
    EXPECT(fr[1].func==nestcallf && fr[1].funcidx==4);
    res = swashm_call(x, hf, &arg, 1, &out, 1);
    EXPECT(res.status==SWASHM_TRAP && res.trap==SWASHM_TRAP_HOST);
    EXPECT(swashm_backtrace(x, fr, 8)==1 && fr[0].func==hf);
    nestmode = 4;
    res = swashm_call(x, nestcallf, &arg, 1, &out, 1);
    EXPECT(res.status==SWASHM_YIELDED && res.resumable);
    EXPECT(swashm_backtrace(x, fr, 8) == 2);
    EXPECT(fr[0].func==hf && fr[1].func==nestcallf);
    res = swashm_resume(x);
    EXPECT(res.status==SWASHM_OK && out.as.i32==1);

    // Each activation passes the reentry cap's EXHAUSTED on: every
    // level shows, host and caller, the deepest first
    nestmode = 5;
    res = swashm_call(x, nestcallf, &arg, 1, &out, 1);
    EXPECT(res.status == SWASHM_EXHAUSTED);
    EXPECT(swashm_backtrace(x, fr, 8) == 6);
    EXPECT(fr[0].func==hf && fr[1].func==nestcallf);
    EXPECT(fr[4].func==hf && fr[5].func==nestcallf);
    nestmode = 0;
}

static swashm_Store  *reenterstore;
static swashm_Exec   *reenterexec;
static swashm_Func   *reenterfunc;
static swashm_Memory *reentermem;
static swashm_Module *reentermod;
static int            reenterhooks;

// The memory hook, calling into its own store: every call is misuse
static void *reenterhook(void *ctx, void *ptr, swashm_Size old,
                         swashm_Size size, swashm_Size max)
{
    swashm_Store *s = reenterstore;
    if (s && size) {
        swashm_Type       i32 = SWASHM_I32;
        swashm_ExternType mt  = limits(SWASHM_EXTERN_MEMORY, 0, 1, 0, 0);
        swashm_Result     res;
        reenterhooks++;
        EXPECT(!swashm_newfunctype(s, &i32, 1, &i32, 1));
        EXPECT(!swashm_newexec(s, 0));
        EXPECT(!swashm_newmemory(s, &mt));
        EXPECT(!swashm_newlinker(s));
        res = swashm_call(reenterexec, reenterfunc, 0, 0, 0, 0);
        EXPECT(res.status == SWASHM_BADCALL);
        res = swashm_instantiate(reenterexec, reentermod, 0, 0);
        EXPECT(res.status==SWASHM_BADCALL && !res.instance);
        if (reentermem) {
            EXPECT(swashm_memgrow(reentermem, 1) == -1);
        }
    }
    return hook(ctx, ptr, old, size, max);
}

static void test_reenter(void)
{
    swashm_Arena  r = region(4<<20);
    swashm_Config c;
    memset(&c, 0, sizeof(c));
    c.alloc = reenterhook;
    swashm_Store    *s  = swashm_newstore(&r, &c);
    swashm_FuncType *vv = swashm_newfunctype(s, 0, 0, 0, 0);
    swashm_Func     *hf = 0;
    reenterexec  = swashm_newexec(s, 0);
    reenterfunc  = swashm_newfunc(s, vv, nop, 0);
    reentermod   = LOAD(startwasm);
    reenterstore = s;
    nopcalls     = 0;

    // instantiate's own memory comes from the hook, into planned space
    swashm_Instance *inst = nestinst(s, reenterexec, &hf);
    EXPECT(reenterhooks == 1);
    if (!inst) {
        return;
    }

    // memory.grow's hook runs with run()'s registers unsynced
    reentermem = swashm_export(inst, S("m")).as.memory;
    swashm_Val args[2] = {i32v(1000), i32v(234)};
    swashm_Val out;
    swashm_Result res = swashm_call(reenterexec, exportfunc(inst, "deep"),
                                    args, 2, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.i32==1234);
    EXPECT(reenterhooks==2 && nopcalls==0);
    EXPECT(swashm_membytes(reentermem).len == 2*65536);
    reenterstore = 0;
    reentermem   = 0;
    swashm_release(s);
}

// Reference words into a memory block growth abandoned, which ASan
// builds poison, are no functions: BADCALL, never a read of the block
static void test_stale(void)
{
    swashm_Arena   r  = region(4<<20);
    swashm_Store  *s  = swashm_newstore(&r, 0);
    swashm_Exec   *x  = swashm_newexec(s, 0);
    swashm_Func   *hf = 0;
    swashm_Instance *inst = nestinst(s, x, &hf);
    if (!inst) {
        return;
    }
    swashm_Memory *m   = swashm_export(inst, S("m")).as.memory;
    swashm_Table  *t   = swashm_export(inst, S("t")).as.table;
    unsigned char *old = swashm_membytes(m).data;
    swashm_FuncType *vv = swashm_newfunctype(s, 0, 0, 0, 0);
    EXPECT(swashm_newfunc(s, vv, nop, 0) != 0);  // the memory is not newest
    EXPECT(swashm_memgrow(m, 1) == 1);
    EXPECT(swashm_membytes(m).data != old);      // so it moved

    swashm_Val v = typed(SWASHM_FUNCREF);
    for (int i = 0; i < 4; i++) {
        v.as.func = (swashm_Func *)(void *)(old + 64*i);
        EXPECT(swashm_tableset(t, 0, v) == SWASHM_BADCALL);
        EXPECT(swashm_tablegrow(t, 1, v) == -1);
    }
    EXPECT(swashm_tablesize(t) == 1);
    v.as.func = hf;
    EXPECT(swashm_tableset(t, 0, v) == SWASHM_OK);
    EXPECT(swashm_tableget(t, 0).as.func == hf);
}

// Module introspection, custom sections, concrete reference types,
// host fuel, externref words, and the 3.0 exception stubs

static int chargecalls;

static int charger(swashm_Call *call)
{
    chargecalls++;
    EXPECT(swashm_charge(call, -1) == SWASHM_BADCALL);
    EXPECT(swashm_charge(0, 1) == SWASHM_BADCALL);
    EXPECT(swashm_charge(call, 0) == SWASHM_OK);
    return swashm_charge(call, 1000);
}

static void test_misc(void)
{
    swashm_Module *m = LOAD(nestwasm);
    if (!m) {
        return;
    }
    EXPECT(swashm_exportcount(m) == 6);
    EXPECT(swashm_exportcount(0) == 0);
    swashm_Port p = swashm_exportinfo(m, 2);
    EXPECT(streq(p.name, "g") && !p.module.len);
    EXPECT(p.type.kind == SWASHM_EXTERN_FUNC);
    EXPECT(p.type.sig.nparams==1 && p.type.sig.nresults==1);
    EXPECT(p.type.sig.params[0]==SWASHM_I32);
    EXPECT(p.type.sig.results[0]==SWASHM_I32);
    p = swashm_exportinfo(m, 0);
    EXPECT(streq(p.name, "m") && p.type.kind==SWASHM_EXTERN_MEMORY);
    EXPECT(p.type.min==1 && !(p.type.flags & SWASHM_HASMAX));
    p = swashm_exportinfo(m, 1);
    EXPECT(p.type.kind==SWASHM_EXTERN_TABLE && p.type.type==SWASHM_FUNCREF);
    EXPECT(swashm_exportinfo(m, 6).type.kind == 0);
    EXPECT(swashm_exportinfo(m, -1).type.kind == 0);
    EXPECT(swashm_exportinfo(0, 0).type.kind == 0);
    EXPECT(swashm_exportindex(m, S("callf")) == 4);
    EXPECT(swashm_exportindex(m, S("deep")) == 5);
    EXPECT(swashm_exportindex(m, S("call")) == -1);
    EXPECT(swashm_exportindex(0, S("g")) == -1);

    swashm_Signature sig = swashm_modulesig(m, 2);
    EXPECT(sig.nparams==2 && sig.nresults==1);
    EXPECT(sig.params[0]==SWASHM_I32 && sig.params[1]==SWASHM_I32);
    sig = swashm_modulesig(m, 1);
    EXPECT(sig.nparams==0 && sig.nresults==0);
    sig = swashm_modulesig(m, 3);
    EXPECT(!sig.params && !sig.results && !sig.nparams && !sig.nresults);
    EXPECT(swashm_modulesig(m, -1).nparams == 0);
    EXPECT(swashm_modulesig(0, 0).nparams == 0);

    // Custom sections only with SWASHM_LOAD_CUSTOM
    swashm_Arena scratch = {0, 0};
    swashm_Str   input   = {customwasm, COUNT(customwasm)};
    swashm_LoadConfig lc;
    memset(&lc, 0, sizeof(lc));
    lc.flags = SWASHM_LOAD_CUSTOM;
    swashm_Load  ld      = swashm_load(&perm, scratch, input, &lc);
    EXPECT(ld.module && swashm_customcount(ld.module)==2);
    swashm_Custom cs = swashm_customat(ld.module, 0);
    EXPECT(streq(cs.name, "a") && cs.data.len==2 && cs.data.data[1]=='y');
    cs = swashm_customat(ld.module, 1);
    EXPECT(streq(cs.name, "b") && !cs.data.len);
    EXPECT(!swashm_customat(ld.module, 2).name.len);
    EXPECT(!swashm_customat(ld.module, -1).name.len);
    ld = swashm_load(&perm, scratch, input, 0);
    EXPECT(ld.module && swashm_customcount(ld.module)==0);
    EXPECT(swashm_customcount(m)==0 && swashm_customcount(0)==0);
    EXPECT(!swashm_customat(0, 0).name.len);

    swashm_Arena   r = region(4<<20);
    swashm_Store  *s = swashm_newstore(&r, 0);
    swashm_Exec   *x = swashm_newexec(s, 0);
    swashm_Type    i32 = SWASHM_I32;
    swashm_FuncType *ii = swashm_newfunctype(s, &i32, 1, &i32, 1);
    swashm_FuncType *vv = swashm_newfunctype(s, 0, 0, 0, 0);
    swashm_Type    rt  = swashm_reftype(ii, 1);
    EXPECT((rt & SWASHM_CONCRETE) && !(rt & SWASHM_NONNULL));
    EXPECT(swashm_reftype(ii, 0) == (rt | SWASHM_NONNULL));
    EXPECT(swashm_reftype(vv, 1)>>32 != rt>>32);
    EXPECT(swashm_reftype(0, 1) == 0);

    // Host fuel: an OUTOFFUEL that consumed nothing, then the rerun
    swashm_Func  *cf = swashm_newfunc(s, vv, charger, 0);
    swashm_setfuel(x, 100);
    swashm_Result res = swashm_call(x, cf, 0, 0, 0, 0);
    EXPECT(res.status==SWASHM_OUTOFFUEL && res.resumable);
    EXPECT(res.need==1000 && swashm_fuel(x)==100 && chargecalls==1);
    swashm_setfuel(x, 1500);
    res = swashm_resume(x);
    EXPECT(res.status==SWASHM_OK && chargecalls==2);
    EXPECT(swashm_fuel(x) == 500);
    swashm_setfuel(x, SWASHM_FUELMAX);

    // externref words round trip and are checked
    static int payload;
    swashm_ExternType tt = limits(SWASHM_EXTERN_TABLE, SWASHM_EXTERNREF,
                                  2, 0, 0);
    swashm_Table *t = swashm_newtable(s, &tt, typed(SWASHM_EXTERNREF));
    swashm_Val    v = typed(SWASHM_EXTERNREF);
    v.as.ref = swashm_externref((size_t)&payload);
    EXPECT((v.as.ref & 3) == 2);
    EXPECT(swashm_tableset(t, 1, v) == SWASHM_OK);
    v = swashm_tableget(t, 1);
    EXPECT(v.type == SWASHM_EXTERNREF);
    EXPECT(swashm_externpayload(v.as.ref) == (size_t)&payload);
    v.as.ref = swashm_externref(0);
    EXPECT(v.as.ref && !swashm_externpayload(v.as.ref));
    EXPECT(swashm_tableset(t, 0, v) == SWASHM_OK);
    v.as.ref = 5;
    EXPECT(swashm_tableset(t, 0, v) == SWASHM_BADCALL);

    // Tags exist at M2; exceptions are stubs until M10
    swashm_Tag *tag = swashm_newtag(s, vv);
    EXPECT(tag && swashm_newtag(s, vv)!=tag);
    EXPECT(!swashm_newtag(s, ii) && !swashm_newtag(0, vv));
    EXPECT(swashm_newexn(s, tag, 0, 0) == 0);
    EXPECT(swashm_throw(0, 0) == SWASHM_BADCALL);
    EXPECT(swashm_exntag(s, 0) == 0);
    EXPECT(swashm_exnargs(s, 0, 0, 0) == -1);
}
#endif

int main(void)
{
    test_store();
    test_link();
    test_init();
    test_hook();
    #if SWASHM_API_EXEC
    test_exec();
    test_v128();
    test_nest();
    test_reenter();
    test_stale();
    test_misc();
    #endif
    printf("api: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
