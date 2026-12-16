// host.cpp: a C++ program whose own types share names with swashm's
// internal ones (the odr CTest, §17)
//
// Arena, Patch, Code, Reader, Err, Label, Frame, Site and Loader are
// swashm type names; each here is a different type. Linked with swashm
// under LTO, the build fails with -Wodr if any swashm type with one of
// these names has external linkage at global scope. The program then
// loads, instantiates and calls a module: add(2, 3) must return 5, on
// memory from this file's Arena.
//
// This is free and unencumbered software released into the public domain.
#include "swashm.h"

struct Arena  { char *beg; char *end; int commits; };
struct Patch  { int line; char const *text; Patch *next; };
struct Code   { short op; short width; };
struct Reader { Arena *arena; long long offset; };
struct Err    { int code; };
struct Label  { char const *name; int depth; Label *outer; };
struct Frame  { double x, y, z; };
struct Site   { Code code; Site *next; };
struct Loader { Reader in; Err err; Patch *patches; };

static char *alloc(Arena *a, long long len)
{
    if (len > a->end - a->beg) {
        __builtin_trap();
    }
    char *r = a->beg;
    a->beg += len;
    a->commits++;
    return r;
}

static Patch *addpatch(Arena *a, Loader *ld, int line)
{
    Patch *p = (Patch *)alloc(a, sizeof(Patch));
    *p = {line, "", ld->patches};
    ld->patches = p;
    return p;
}

static Site *site(Arena *a, Label *l, Frame *f)
{
    Site *s = (Site *)alloc(a, sizeof(Site));
    s->code = {(short)l->depth, (short)f->x};
    s->next = 0;
    return s;
}

static unsigned char addwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00,     // header
    0x01, 0x07, 0x01, 0x60, 0x02, 0x7f, 0x7f, 0x01, 0x7f,   // type
    0x03, 0x02, 0x01, 0x00,                             // function
    0x07, 0x07, 0x01, 0x03, 0x61, 0x64, 0x64, 0x00, 0x00,   // export
    0x0a, 0x09, 0x01, 0x07, 0x00, 0x20, 0x00, 0x20, 0x01, 0x6a, 0x0b,  // code
};

static char mem[1<<24];

int main()
{
    Arena  a  = {mem, mem + sizeof(mem), 0};
    Loader ld = {{&a, 0}, {0}, 0};
    addpatch(&a, &ld, 1);
    Label  l  = {"top", 1, 0};
    Frame  f  = {2, 3, 4};
    Site  *s  = site(&a, &l, &f);
    if (!ld.patches || s->code.op!=1 || s->code.width!=2) {
        return 1;
    }

    long long    permlen = 1<<20;
    swashm_Arena perm    = {alloc(&a, permlen), 0};
    perm.end = perm.beg + permlen;
    swashm_Str   wasm    = {addwasm, (swashm_Size)sizeof(addwasm)};
    swashm_Load  load    = swashm_load(&perm, swashm_Arena{}, wasm, 0);
    if (!load.module) {
        return 2;
    }

    long long     regionlen = 1<<23;
    swashm_Arena  region    = {alloc(&a, regionlen), 0};
    region.end = region.beg + regionlen;
    swashm_Store *store = swashm_newstore(&region, 0);
    swashm_Exec  *exec  = store ? swashm_newexec(store, 0) : 0;
    if (!exec) {
        return 3;
    }
    swashm_Result r = swashm_instantiate(exec, load.module, 0, 0);
    if (r.status) {
        return 4;
    }

    swashm_Func *add = swashm_export(r.instance, swashm_str("add")).as.func;
    swashm_Val   args[2] = {};
    swashm_Val   result  = {};
    args[0].type   = SWASHM_I32;
    args[0].as.i32 = 2;
    args[1].type   = SWASHM_I32;
    args[1].as.i32 = 3;
    r = swashm_call(exec, add, args, 2, &result, 1);
    if (r.status || result.as.i32!=5 || a.commits!=4) {
        return 5;
    }
    swashm_release(store);
    return 0;
}
