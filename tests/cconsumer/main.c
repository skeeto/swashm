// main.c: a C program on swashm: load, instantiate and call a module
//
// The module is (func (export "add") (param i32 i32) (result i32)), and
// add(2, 3) must return 5. Until loading works (M1) and code runs (M2),
// SWASHM_LIMIT "not implemented" at any step, or the stubs' null store
// and exec, counts as a pass: the test is then about linking a C
// program with the C driver.
//
// This is free and unencumbered software released into the public domain.
#include <stdio.h>
#include "swashm.h"

static unsigned char addwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00,     // header
    0x01, 0x07, 0x01, 0x60, 0x02, 0x7f, 0x7f, 0x01, 0x7f,   // type
    0x03, 0x02, 0x01, 0x00,                             // function
    0x07, 0x07, 0x01, 0x03, 0x61, 0x64, 0x64, 0x00, 0x00,   // export
    0x0a, 0x09, 0x01, 0x07, 0x00, 0x20, 0x00, 0x20, 0x01, 0x6a, 0x0b,  // code
};

static char permmem[1<<20];
static char storemem[1<<23];

// Is this outcome an unimplemented step, which passes until M2?
static int pending(int status, swashm_Str message)
{
    swashm_Str want = swashm_str("not implemented");
    if (status != SWASHM_LIMIT || message.len != want.len) {
        return 0;
    }
    for (swashm_Size i = 0; i < want.len; i++) {
        if (message.data[i] != want.data[i]) {
            return 0;
        }
    }
    swashm_Str name = swashm_statusname(status);
    printf("cconsumer: %.*s: not implemented yet\n",
           (int)name.len, (char *)name.data);
    return 1;
}

int main(void)
{
    swashm_Arena perm    = {permmem, permmem + sizeof(permmem)};
    swashm_Arena scratch = {0, 0};
    swashm_Str   wasm    = {addwasm, (swashm_Size)sizeof(addwasm)};
    swashm_Load  ld      = swashm_load(&perm, scratch, wasm, 0);
    if (!ld.module) {
        if (pending(ld.status, ld.message)) {
            return perm.beg != permmem;     // perm must be untouched
        }
        printf("cconsumer: load: %.*s\n", (int)ld.message.len, ld.message.data);
        return 1;
    }

    swashm_Arena  region = {storemem, storemem + sizeof(storemem)};
    swashm_Store *store  = swashm_newstore(&region, 0);
    swashm_Exec  *exec   = store ? swashm_newexec(store, 0) : 0;
    if (!exec) {
        // The M0 stubs return null; from M2 on this is a failure
        printf("cconsumer: no store or exec: not implemented yet\n");
        return 0;
    }
    swashm_Result r = swashm_instantiate(exec, ld.module, 0, 0);
    if (r.status) {
        if (pending(r.status, r.message)) {
            return 0;
        }
        printf("cconsumer: instantiate: %.*s\n",
               (int)r.message.len, r.message.data);
        return 1;
    }

    swashm_Func *add  = swashm_export(r.instance, swashm_str("add")).as.func;
    swashm_Val   args[2];
    swashm_Val   result;
    args[0].type   = SWASHM_I32;
    args[0].as.i32 = 2;
    args[1].type   = SWASHM_I32;
    args[1].as.i32 = 3;
    r = swashm_call(exec, add, args, 2, &result, 1);
    if (r.status) {
        if (pending(r.status, r.message)) {
            return 0;
        }
        printf("cconsumer: call: %.*s\n", (int)r.message.len, r.message.data);
        return 1;
    }
    printf("cconsumer: add(2, 3) = %d\n", result.as.i32);
    return result.as.i32 != 5;
}
