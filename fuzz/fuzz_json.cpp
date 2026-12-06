// fuzz_json.cpp: fuzz the spec runner's JSON parser and command reader
//
// Input: any bytes, as a JSON script (inputs over MAXLEN, 16 MiB, or
// 4 MiB on 32-bit hosts, are ignored: every arena size fits in iz).
// Oracles, each a trap:
//   - jsonparse (tests/json.cpp) accepts or rejects the input without a
//     crash or sanitizer report, within its documented bound of 80
//     bytes per input byte plus 128: its arena holds just that, and
//     running out traps;
//   - an accepted document survives a round trip: printed back as
//     compact JSON, never longer than the input, it parses to the same
//     tree;
//   - the runner then reads and runs every command as under --load -v,
//     with each .wasm path reading as the empty module and the output
//     discarded; running out of memory there merely ends the input.
// A libFuzzer target, or main_fuzz.cpp's AFL++ loop and replayer
// (fuzz/CMakeLists.txt, and swashm-replay-json in tests/CMakeLists.txt).
// Seeds: the converted spec scripts. Owner: M1 runner.
//
// This is free and unencumbered software released into the public domain.
#include <setjmp.h>
#include <stdlib.h>
#include "../tests/spectest.cpp"

struct Os {};

static jmp_buf oomjump;

enum : i64 {
    MAXLEN = sizeof(iz)==4 ? 1<<22 : 1<<24,
};

// The largest block, the runner's, at MAXLEN; checked in every build.
static_assert(192*MAXLEN + (9<<20) <= (i64)((uz)-1 >> 1),
              "fuzz_json's arena sizes overflow iz");

// Every module file the script names reads as the empty module.
static u8 emptymodule[] = {0, 'a', 's', 'm', 1, 0, 0, 0};

static Str os_read(Os *, Arena *a, Str path)
{
    if (!endswith(path, ".wasm")) {
        return {};
    }
    Str r = {allocbytes(a, countof(emptymodule)), countof(emptymodule)};
    copybytes(r.data, emptymodule, r.len);
    return r;
}

static b32 os_write(Os *, i32, Str)
{
    return 1;
}

[[noreturn]] static void os_oom()
{
    longjmp(oomjump, 1);
}

static byte *newblock(iz cap)
{
    byte *r = (byte *)malloc((uz)cap);
    if (!r) {
        __builtin_trap();
    }
    return r;
}

struct Buf {
    u8 *data;
    iz  len;
    iz  cap;
};

static void put(Buf *b, Str s)
{
    assert(s.len <= b->cap-b->len);
    copybytes(b->data+b->len, s.data, s.len);
    b->len += s.len;
}

// A string as JSON, each escape no longer than any input spelling of
// the same byte, so the output never outgrows the input.
static void putstring(Buf *b, Str s)
{
    put(b, "\"");
    for (iz i = 0; i < s.len; i++) {
        u8 c = s[i];
        switch (c) {
        case '"':  put(b, "\\\""); break;
        case '\\': put(b, "\\\\"); break;
        case '\b': put(b, "\\b");  break;
        case '\f': put(b, "\\f");  break;
        case '\n': put(b, "\\n");  break;
        case '\r': put(b, "\\r");  break;
        case '\t': put(b, "\\t");  break;
        default:
            if (c < 0x20) {
                u8 e[] = {'\\', 'u', '0', '0', '0', hexdigits[c&15]};
                e[4] = hexdigits[c>>4];
                put(b, {e, countof(e)});
            } else {
                put(b, {&c, 1});
            }
        }
    }
    put(b, "\"");
}

static void putjson(Buf *b, Json *j)
{
    switch (j->type) {
    case JSON_NULL:   put(b, "null");  break;
    case JSON_FALSE:  put(b, "false"); break;
    case JSON_TRUE:   put(b, "true");  break;
    case JSON_NUMBER: put(b, j->str);  break;
    case JSON_STRING: putstring(b, j->str); break;
    case JSON_ARRAY:
    case JSON_OBJECT:
        put(b, j->type==JSON_ARRAY ? Str{"["} : Str{"{"});
        for (Json *e = j->child; e; e = e->next) {
            if (e != j->child) {
                put(b, ",");
            }
            if (j->type == JSON_OBJECT) {
                putstring(b, e->key);
                put(b, ":");
            }
            putjson(b, e);
        }
        put(b, j->type==JSON_ARRAY ? Str{"]"} : Str{"}"});
        break;
    default:
        __builtin_trap();
    }
}

static b32 sametree(Json *x, Json *y)
{
    if (x->type!=y->type || !(x->key==y->key)) {
        return 0;
    }
    switch (x->type) {
    case JSON_NUMBER:
        return x->str==y->str && x->isint==y->isint && x->num==y->num;
    case JSON_STRING:
        return x->str == y->str;
    case JSON_ARRAY:
    case JSON_OBJECT:
        if (x->len != y->len) {
            return 0;
        }
        for (x = x->child, y = y->child; x || y; x = x->next, y = y->next) {
            if (!x || !y || !sametree(x, y)) {
                return 0;
            }
        }
    }
    return 1;
}

// Each setjmp sits alone in a small frame, with all the work behind a
// call that is never inlined into it, so nothing is live across the
// setjmp. Otherwise GCC -O2 (s390x, i686) warns that locals "might be
// clobbered" (-Wclobbered), and -Werror fails the build.
__attribute((noinline))
static void parseinto(JsonResult *r, Arena *a, Str src)
{
    *r = jsonparse(a, src);
}

__attribute((noinline))
static JsonResult boundedparse(Arena *a, Str src)
{
    JsonResult r = {};
    if (setjmp(oomjump)) {
        __builtin_trap();           // the parser broke its bound
    }
    parseinto(&r, a, src);
    return r;
}

__attribute((noinline))
static void runall(Runner *r, Str src)
{
    runjson(r, "fuzz.json", src, r->perm);
    flush(r->out);
}

__attribute((noinline))
static void boundedrun(Runner *r, Str src)
{
    if (!setjmp(oomjump)) {
        runall(r, src);             // running out merely ends the input
    }
}

extern "C" int LLVMFuzzerTestOneInput(u8 const *data, uz size)
{
    if (size > (uz)MAXLEN) {
        return 0;
    }
    iz len = (iz)size;

    // The input, then exactly the parser's bound
    iz    cap = len + 80*len + 128;
    byte *mem = newblock(cap);
    Arena a   = {mem, mem+cap};
    Str   src = {allocbytes(&a, len), len};
    copybytes(src.data, (void *)data, len);
    JsonResult parsed = boundedparse(&a, src);
    assert(parsed.root || (parsed.error.data && parsed.offset<=len));
    if (!parsed.root) {
        free(mem);
        return 0;
    }

    // The round trip, in a new block with the same rule
    iz    cap2 = len + 16 + 80*len + 128;
    byte *mem2 = newblock(cap2);
    Arena b    = {mem2, mem2+cap2};
    Buf   text = {allocbytes(&b, len+16), 0, len+16};
    putjson(&text, parsed.root);
    assert(text.len <= len);
    b.end = b.beg + 80*text.len + 128;
    JsonResult again = jsonparse(&b, {text.data, text.len});
    assert(again.root && sametree(parsed.root, again.root));
    free(mem2);

    // The runner, which keeps the script's arena as its file arena
    iz    permcap    = 128*len + (1<<20);
    iz    scratchcap = 64*len + (8<<20);
    byte *mem3       = newblock(permcap+scratchcap);
    Os    os;
    Runner r  = {};
    r.os      = &os;
    r.perm    = {mem3, mem3+permcap};
    r.scratch = {mem3+permcap, mem3+permcap+scratchcap};
    r.out     = newoutput(&r.perm, &os, 1);
    r.level   = 20;
    r.load    = 1;
    r.verbose = 1;
    r.fuel    = 1<<20;
    boundedrun(&r, src);
    free(mem3);
    free(mem);
    return 0;
}
