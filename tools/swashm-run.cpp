// swashm-run: run an export of a WebAssembly module, with fuel and limits
//
// $ c++ -std=c++20 -O2 -fno-exceptions -fno-rtti -I. -o swashm-run
//       tools/swashm-run.cpp libswashm.a
// (CMake builds it under SWASHM_TOOLS.)
//
// Usage: swashm-run [options] FILE.wasm [EXPORT [ARG]...]
//
//   -f N   fuel for the whole run, start function included (unlimited);
//          0 stops before the first step
//   -p N   cap on any memory, in 64 KiB pages, at least 1 (swashm's
//          default)
//   -s N   value stack bytes, at least 8 (1 MiB)
//   -R N   store region, MiB (64 with the hook, else 1024; 256 on
//          32-bit hosts)
//   -H     memories from a reserve-and-commit hook, which never moves
//          them (the default on 64-bit hosts)
//   -r     memories in the store region instead (the default on 32-bit
//          hosts)
//   -l     list the module's imports and exports, then exit
//
// Without EXPORT the module is only instantiated, which runs its start
// function. Arguments are parsed by the export's parameter types:
// integers in decimal (signed or unsigned) or 0x hex; floats in decimal
// or as 0x bits; v128 as 0x and 32 hex digits, most significant first;
// references as null where nullable, or for extern references a payload
// integer. Each result prints on its own line, as its type and value:
// floats with their bits, so "f32 1.5 0x3fc00000"; function references
// as func or null, so "(ref null $0) func"; GC references as null,
// struct, array or i31 and its value, so "anyref i31 -5"; host
// references as their payload, but in an anyref one of 2^30 or more only
// as extern. Types print as -l lists them, concrete indexes relative to
// the module.
//
// Imports from the module "host" are provided:
//   print: [i32 ptr, i32 len] -> []   write caller memory 0 to stdout
//   print_i32, print_i64, print_f32, print_f64: [x] -> []
//   fuel:  [] -> [i64]                the remaining fuel
//   trap:  [i32 ptr, i32 len] -> []   trap with that message
// Any other import is a link error.
//
// A trap, a stop or a failure prints its status and message on stderr,
// then the backtrace, innermost first, with each Wasm frame's function
// index, name (from the name section) and byte offset in FILE. Ctrl-C
// interrupts a running export the same way (swashm_interrupt, from a
// signal handler or the console's handler thread).
//
// Exit status: 0 on success, 1 for a module that fails to load, link,
// instantiate or run, 2 for usage and I/O errors.
//
// The program doubles as an embedding example (doc/embedding.md): it
// uses only swashm.h, sizes its arenas from swashm_load's public
// bounds, links host functions through a linker, and on 64-bit hosts
// gives linear memory a fixed base with the reserve-and-commit hook.
// The core is portable; the POSIX and Win32 platform layers at the end
// supply files, output, float conversion, memory and the hook.
//
// This is free and unencumbered software released into the public domain.
#include "../swashm.h"

using u8   = unsigned char;
using b32  = decltype(0);
using i32  = decltype(0);
using u32  = decltype(0u);
using i64  = decltype(0ll);
using u64  = decltype(0ull);
using iz   = decltype((u8 *)0 - (u8 *)0);
using uz   = decltype(sizeof(0));
using byte = decltype('0');

#define assert(c)   while (!(c)) __builtin_trap()
#define countof(a)  (iz)(sizeof(a) / sizeof(*(a)))

template<typename T>
void *operator new(uz, T *p) noexcept { return p; }

struct Arena {
    byte *beg = {};
    byte *end = {};
};

[[noreturn]] static void os_oom();

template<typename T>
static T *alloc(Arena *a, iz count = 1)
{
    iz size = sizeof(T);
    iz pad  = -(uz)a->beg & (alignof(T) - 1);
    if (count<0 || count>=(a->end - a->beg - pad)/size) {
        os_oom();
    }
    T *r = (T *)(a->beg + pad);
    a->beg += pad + count*size;
    for (iz i = 0; i < count; i++) {
        new (r+i) T();
    }
    return r;
}

static void copybytes(void *dst, void *src, iz len)
{
    if (len) __builtin_memcpy(dst, src, (uz)len);
}

struct Str {
    union {
        u8         *data = 0;
        char const *cdata;
    };
    iz len = 0;

    Str() = default;

    constexpr Str(u8 *data, iz len) : data{data}, len{len} {}

    template<iz N>
    constexpr Str(char const (&s)[N]) : cdata{s}, len{N-1} {}

    u8 &operator[](iz i)
    {
        assert(i>=0 && i<len);
        return data[i];
    }

    bool operator==(Str s)
    {
        return len==s.len && (!len || !__builtin_memcmp(data, s.data, (uz)len));
    }
};

static Str cuthead(Str s, iz n)
{
    assert(n>=0 && n<=s.len);
    s.data += n;
    s.len  -= n;
    return s;
}

static Str fromswashm(swashm_Str s)
{
    return {s.data, s.len};
}

static swashm_Str toswashm(Str s)
{
    return {s.data, s.len};
}


// Platform API

struct Float {
    u64 bits;
    b32 ok;
};

struct Args {
    Str *args;
    i32  nargs;
};

// Platform layers implement these, at the end of this file.
static Args  os_args(Arena *, i32 argc, char **argv);  // UTF-8
static Str   os_read(Arena scratch, Str path);  // whole file, or null data
static b32   os_write(i32 fd, Str);             // 1 stdout, 2 stderr
static byte *os_alloc(iz len);                  // zeroed, or 0
static Str   os_fmtfloat(Arena *, u64 bits, b32 f32);  // round-trip text
static Float os_parsefloat(Arena, Str, b32 f32);        // decimal text
static void  os_oninterrupt(swashm_Exec *);     // Ctrl-C: swashm_interrupt
static void *os_memhook(void *ctx, void *ptr, iz old, iz size, iz max);


// Output: appending, with a sticky error, flushed to a descriptor

struct Buf {
    u8 *data;
    iz  len;
    iz  cap;
    i32 fd;
    b32 err;
};

static Buf *newbuf(Arena *a, i32 fd, iz cap)
{
    Buf *b  = alloc<Buf>(a);
    b->data = alloc<u8>(a, cap);
    b->cap  = cap;
    b->fd   = fd;
    return b;
}

static void flush(Buf *b)
{
    if (!b->err && b->len) {
        b->err = !os_write(b->fd, {b->data, b->len});
    }
    b->len = 0;
}

static void print(Buf *b, Str s)
{
    for (iz off = 0; !b->err && off<s.len;) {
        iz avail = b->cap - b->len;
        iz n     = avail<s.len-off ? avail : s.len-off;
        copybytes(b->data+b->len, s.data+off, n);
        b->len += n;
        off    += n;
        if (b->len == b->cap) {
            flush(b);
        }
    }
}

static void printu64(Buf *b, u64 x)
{
    u8  tmp[24];
    u8 *end = tmp + countof(tmp);
    u8 *p   = end;
    do {
        *--p = (u8)('0' + x%10);
    } while (x /= 10);
    print(b, {p, end - p});
}

static void printi64(Buf *b, i64 x)
{
    if (x < 0) {
        print(b, "-");
    }
    printu64(b, x<0 ? -(u64)x : (u64)x);
}

static void printhex(Buf *b, u64 x, i32 digits)
{
    u8 tmp[16];
    for (i32 i = digits-1; i >= 0; i--) {
        tmp[i] = (u8)"0123456789abcdef"[x & 15];
        x >>= 4;
    }
    print(b, "0x");
    print(b, {tmp, digits});
}

// A string from a module as text, its control and non-ASCII bytes
// escaped, so that it can't move the cursor or add lines of its own,
// and between quotes its quotes too.
static void printescaped(Buf *b, Str s, b32 quoted)
{
    for (iz i = 0; i < s.len; i++) {
        u8 c = s[i];
        if (c=='\\' || (quoted && c=='"')) {
            u8 e[2] = {'\\', c};
            print(b, {e, 2});
        } else if (c<0x20 || c>=0x7f) {
            u8 e[4] = {'\\', 'x', (u8)"0123456789abcdef"[c>>4],
                       (u8)"0123456789abcdef"[c&15]};
            print(b, {e, 4});
        } else {
            print(b, {&c, 1});
        }
    }
}

static void printquoted(Buf *b, Str s)
{
    print(b, "\"");
    printescaped(b, s, 1);
    print(b, "\"");
}


// Values

// The value of digit c in base, or -1 if it isn't one.
static i32 digitval(u8 c, i32 base)
{
    i32 v = -1;
    if (c>='0' && c<='9') {
        v = c - '0';
    } else if (base==16 && (c|0x20)>='a' && (c|0x20)<='f') {
        v = (c|0x20) - 'a' + 10;
    }
    return v<base ? v : -1;
}

struct Int {
    u64 bits;
    b32 ok;
};

// An integer of the given width: decimal, signed or unsigned, or 0x hex.
static Int parseint(Str s, i32 bits)
{
    Int r   = {};
    b32 neg = s.len && s[0]=='-';
    s = cuthead(s, neg);
    i32 base = 10;
    if (s.len>2 && s[0]=='0' && (s[1]|0x20)=='x') {
        base = 16;
        s    = cuthead(s, 2);
    }
    u64 max = bits==64 ? ~(u64)0 : ((u64)1<<bits) - 1;
    u64 v   = 0;
    for (iz i = 0; i < s.len; i++) {
        i32 d = digitval(s[i], base);
        if (d<0 || v>(max - (u64)d)/(u64)base) {
            return r;
        }
        v = v*(u64)base + (u64)d;
    }
    if (!s.len || (neg && v>(max>>1)+1)) {
        return r;
    }
    r.bits = (neg ? -v : v) & max;
    r.ok   = 1;
    return r;
}

// A reference type's heap type as printtype writes it, a concrete one
// as "$" before its index; a null Str for any other type.
static Str heapname(swashm_Type t)
{
    if (t & SWASHM_CONCRETE) {
        return "$";
    }
    switch (t & ~(swashm_Type)SWASHM_NONNULL) {
    case SWASHM_FUNCREF:       return "func";
    case SWASHM_EXTERNREF:     return "extern";
    case SWASHM_EXNREF:        return "exn";
    case SWASHM_NULLFUNCREF:   return "nofunc";
    case SWASHM_NULLEXTERNREF: return "noextern";
    case SWASHM_NULLEXNREF:    return "noexn";
    case SWASHM_ANYREF:        return "any";
    case SWASHM_EQREF:         return "eq";
    case SWASHM_I31REF:        return "i31";
    case SWASHM_STRUCTREF:     return "struct";
    case SWASHM_ARRAYREF:      return "array";
    case SWASHM_NULLREF:       return "none";
    }
    return {};
}

// An argument of type t, or type 0 if it doesn't parse: references as
// null where t is nullable, an extern reference also as its payload.
static swashm_Val parsearg(Arena scratch, Str s, swashm_Type t)
{
    swashm_Val v = {};
    v.type = t;
    b32 hex = s.len>2 && s[0]=='0' && (s[1]|0x20)=='x';
    switch (t) {
    case SWASHM_I32: {
        Int n = parseint(s, 32);
        v.as.i32 = (i32)(u32)n.bits;
        v.type   = n.ok ? t : 0;
    } break;
    case SWASHM_I64: {
        Int n = parseint(s, 64);
        v.as.i64 = (i64)n.bits;
        v.type   = n.ok ? t : 0;
    } break;
    case SWASHM_F32:
    case SWASHM_F64: {
        b32   f32 = t == SWASHM_F32;
        Float f   = {};
        if (hex) {
            Int n  = parseint(s, f32 ? 32 : 64);
            f.bits = n.bits;
            f.ok   = n.ok;
        } else {
            f = os_parsefloat(scratch, s, f32);
        }
        v.as.f64 = f.bits;
        if (f32) {
            v.as.f32 = (u32)f.bits;
        }
        v.type = f.ok ? t : 0;
    } break;
    case SWASHM_V128: {
        if (!hex || s.len!=34) {
            v.type = 0;
            break;
        }
        for (i32 i = 0; i < 16; i++) {      // most significant first
            i32 hi = digitval(s[2+2*i], 16);
            i32 lo = digitval(s[3+2*i], 16);
            if (hi<0 || lo<0) {
                v.type = 0;
                break;
            }
            v.as.v128.bytes[15-i] = (u8)(hi<<4 | lo);
        }
    } break;
    default:
        v.type = 0;
        if (!heapname(t).data) {
            break;
        } else if (s == Str("null")) {
            v.type = t&SWASHM_NONNULL ? 0 : t;
        } else if ((t & ~(swashm_Type)SWASHM_NONNULL) == SWASHM_EXTERNREF) {
            Int n = parseint(s, 62);
            v.as.ref = swashm_externref(n.bits);
            v.type   = n.ok ? t : 0;
        }
    }
    return v;
}

// A value type as the text format writes it, with the shorthands for
// nullable abstract references. A concrete index is whatever t holds:
// module-relative from module introspection (-l, the export's
// signature), store-relative elsewhere (swashm.h).
static void printtype(Buf *b, swashm_Type t)
{
    switch (t) {
    case SWASHM_I32:           print(b, "i32");            return;
    case SWASHM_I64:           print(b, "i64");            return;
    case SWASHM_F32:           print(b, "f32");            return;
    case SWASHM_F64:           print(b, "f64");            return;
    case SWASHM_V128:          print(b, "v128");           return;
    case SWASHM_FUNCREF:       print(b, "funcref");        return;
    case SWASHM_EXTERNREF:     print(b, "externref");      return;
    case SWASHM_EXNREF:        print(b, "exnref");         return;
    case SWASHM_NULLFUNCREF:   print(b, "nullfuncref");    return;
    case SWASHM_NULLEXTERNREF: print(b, "nullexternref");  return;
    case SWASHM_NULLEXNREF:    print(b, "nullexnref");     return;
    case SWASHM_ANYREF:        print(b, "anyref");         return;
    case SWASHM_EQREF:         print(b, "eqref");          return;
    case SWASHM_I31REF:        print(b, "i31ref");         return;
    case SWASHM_STRUCTREF:     print(b, "structref");      return;
    case SWASHM_ARRAYREF:      print(b, "arrayref");       return;
    case SWASHM_NULLREF:       print(b, "nullref");        return;
    }
    Str heap = heapname(t);
    if (!heap.data) {
        print(b, "type");
        printhex(b, t, 16);
        return;
    }
    print(b, t&SWASHM_NONNULL ? Str("(ref ") : "(ref null ");
    print(b, heap);
    if (t & SWASHM_CONCRETE) {
        printu64(b, t>>32);
    }
    print(b, ")");
}

// What a value came from: its store, and its module, whose types say
// whether a concrete reference is a function's. Null for host functions'
// numeric arguments.
struct Origin {
    swashm_Store  *store;
    swashm_Module *module;
};

// A reference value: func or null for function references (never the
// host's pointer, which varies from run to run), a host reference's
// payload, and what a GC reference names. An externref may hold a GC
// value, and an anyref a host reference.
static void printref(Buf *b, Origin o, swashm_Type shown, swashm_Val v)
{
    swashm_Type heap = v.type & ~(swashm_Type)SWASHM_NONNULL;
    b32 func = heap==SWASHM_FUNCREF || heap==SWASHM_NULLFUNCREF;
    if (v.type & SWASHM_CONCRETE) {
        swashm_Size idx = (swashm_Size)(shown >> 32);
        func = swashm_moduletype(o.module, idx).kind == SWASHM_DEF_FUNC;
    }
    if (func) {
        print(b, v.as.func ? Str("func") : "null");
    } else if (!v.as.ref) {
        print(b, "null");
    } else if (heap==SWASHM_EXNREF || heap==SWASHM_NULLEXNREF) {
        print(b, "exn");
    } else if ((v.as.ref & 3) == 2) {
        printu64(b, swashm_externpayload(v.as.ref));
    } else {
        switch (swashm_gckind(o.store, v.as.ref)) {
        case SWASHM_GC_STRUCT: print(b, "struct");      break;
        case SWASHM_GC_ARRAY:  print(b, "array");       break;
        case SWASHM_GC_HOST:   print(b, "extern");      break;
        case SWASHM_GC_I31:
            print(b, "i31 ");
            printi64(b, swashm_i31value(v.as.ref, 1));
        }
    }
}

// A value, its type printed as shown: the declared type, which a
// result's type equals exactly but with a module-relative index.
static void printval(Buf *b, Arena scratch, Origin o, swashm_Type shown,
                     swashm_Val v)
{
    printtype(b, shown);
    print(b, " ");
    switch (v.type) {
    case SWASHM_I32:
        printi64(b, v.as.i32);
        break;
    case SWASHM_I64:
        printi64(b, v.as.i64);
        break;
    case SWASHM_F32:
        print(b, os_fmtfloat(&scratch, v.as.f32, 1));
        print(b, " ");
        printhex(b, v.as.f32, 8);
        break;
    case SWASHM_F64:
        print(b, os_fmtfloat(&scratch, v.as.f64, 0));
        print(b, " ");
        printhex(b, v.as.f64, 16);
        break;
    case SWASHM_V128: {
        u8 tmp[32];
        for (i32 i = 0; i < 16; i++) {
            u8 c = v.as.v128.bytes[15-i];
            tmp[2*i+0] = (u8)"0123456789abcdef"[c>>4];
            tmp[2*i+1] = (u8)"0123456789abcdef"[c&15];
        }
        print(b, "0x");
        print(b, {tmp, 32});
    } break;
    default:
        if (heapname(v.type).data) {
            printref(b, o, shown, v);
        } else {
            printhex(b, v.as.i64, 16);
        }
    }
    print(b, "\n");
}

static void printsig(Buf *b, swashm_Signature sig)
{
    print(b, "[");
    for (i32 i = 0; i < sig.nparams; i++) {
        if (i) print(b, " ");
        printtype(b, sig.params[i]);
    }
    print(b, "] -> [");
    for (i32 i = 0; i < sig.nresults; i++) {
        if (i) print(b, " ");
        printtype(b, sig.results[i]);
    }
    print(b, "]");
}

static void printextern(Buf *b, swashm_ExternType t)
{
    switch (t.kind) {
    case SWASHM_EXTERN_FUNC:
        print(b, "func ");
        printsig(b, t.sig);
        return;
    case SWASHM_EXTERN_TABLE:
        print(b, "table ");
        printtype(b, t.type);
        print(b, " ");
        break;
    case SWASHM_EXTERN_MEMORY:
        print(b, "memory ");
        break;
    case SWASHM_EXTERN_GLOBAL:
        print(b, t.flags&SWASHM_MUTABLE ? Str("global mut ") : "global ");
        printtype(b, t.type);
        return;
    case SWASHM_EXTERN_TAG:
        print(b, "tag ");
        printsig(b, t.sig);
        return;
    }
    if (t.flags & SWASHM_ADDR64) {
        print(b, "i64 ");
    }
    printu64(b, t.min);
    if (t.flags & SWASHM_HASMAX) {
        print(b, " ");
        printu64(b, t.max);
    }
}


// The "host" module

struct Host {
    Buf  *out;
    Arena scratch;
};

// The bytes [ptr, ptr+len) of the caller's memory 0, or null data.
static Str callermem(swashm_Call *c)
{
    u32        ptr = (u32)c->slots[0];
    u32        len = (u32)c->slots[1];
    swashm_Str mem = swashm_membytes(swashm_memoryof(c->caller, 0));
    if ((u64)ptr+len > (u64)mem.len) {
        return {};
    }
    return {mem.data+ptr, (iz)len};
}

static i32 hostprint(swashm_Call *c)
{
    Host *h = (Host *)c->user;
    Str   s = callermem(c);
    if (!s.data) {
        return swashm_trap(c, swashm_str("out of bounds memory access"));
    }
    print(h->out, s);
    return SWASHM_OK;
}

static i32 hostprintval(swashm_Call *c)
{
    Host      *h = (Host *)c->user;
    swashm_Val v = {};
    v.type = swashm_signature(c->type).params[0];
    switch (v.type) {
    case SWASHM_I32: v.as.i32 = (i32)(u32)c->slots[0];  break;
    case SWASHM_F32: v.as.f32 = (u32)c->slots[0];       break;
    default:         v.as.f64 = c->slots[0];            // i64 too
    }
    printval(h->out, h->scratch, {}, v.type, v);
    return SWASHM_OK;
}

static i32 hostfuel(swashm_Call *c)
{
    c->slots[0] = (u64)swashm_fuel(c->exec);
    return SWASHM_OK;
}

static i32 hosttrap(swashm_Call *c)
{
    Str s = callermem(c);
    if (!s.data) {
        return swashm_trap(c, swashm_str("out of bounds memory access"));
    }
    return swashm_trap(c, toswashm(s));
}

// Define the host module's functions in a linker. Returns a status.
static i32 definehost(swashm_Linker *l, swashm_Store *s, Host *h)
{
    static swashm_Type i32s[2] = {SWASHM_I32, SWASHM_I32};
    static swashm_Type i64t[1] = {SWASHM_I64};
    static swashm_Type f32t[1] = {SWASHM_F32};
    static swashm_Type f64t[1] = {SWASHM_F64};
    struct {
        Str              name;
        swashm_HostFunc  fn;
        swashm_Type     *params;
        i32              np;
        swashm_Type     *results;
        i32              nr;
    } defs[] = {
        {"print",     hostprint,    i32s, 2, 0,    0},
        {"print_i32", hostprintval, i32s, 1, 0,    0},
        {"print_i64", hostprintval, i64t, 1, 0,    0},
        {"print_f32", hostprintval, f32t, 1, 0,    0},
        {"print_f64", hostprintval, f64t, 1, 0,    0},
        {"fuel",      hostfuel,     0,    0, i64t, 1},
        {"trap",      hosttrap,     i32s, 2, 0,    0},
    };
    for (iz i = 0; i < countof(defs); i++) {
        swashm_FuncType *t = swashm_newfunctype(s, defs[i].params, defs[i].np,
                                                defs[i].results, defs[i].nr);
        swashm_Extern e = {};
        e.kind    = SWASHM_EXTERN_FUNC;
        e.as.func = t ? swashm_newfunc(s, t, defs[i].fn, h) : 0;
        if (!e.as.func) {
            return SWASHM_OOM;
        }
        i32 st = swashm_define(l, swashm_str("host"), toswashm(defs[i].name),
                               e);
        if (st) {
            return st;
        }
    }
    return SWASHM_OK;
}


// The program

struct Options {
    i64 fuel;
    u64 pages;
    iz  stack;
    iz  region;                     // bytes
    b32 hook;
    b32 list;
    Str path;
    Str name;                       // the export, or null data
    Str *args;
    i32 nargs;
};

static void usage(Buf *err)
{
    print(err,
        "usage: swashm-run [-f FUEL] [-p PAGES] [-s STACK] [-R MIB] [-H|-r]\n"
        "                  [-l] FILE.wasm [EXPORT [ARG]...]\n"
        "  -f N   fuel limit (unlimited)\n"
        "  -p N   memory cap in 64 KiB pages, at least 1\n"
        "  -s N   value stack bytes, at least 8 (1 MiB)\n"
        "  -R N   store region in MiB\n"
        "  -H     memories from a reserve-and-commit hook (64-bit default)\n"
        "  -r     memories in the store region (32-bit default)\n"
        "  -l     list imports and exports\n");
    flush(err);
}

struct Parsed {
    Options opt;
    b32     ok;
};

static Parsed parseargs(Str *argv, i32 argc, Buf *err)
{
    Parsed r = {};
    r.opt.fuel = SWASHM_FUELMAX;
    r.opt.hook = sizeof(void *) == 8;
    i32 i = 1;
    for (; i < argc; i++) {
        Str a = argv[i];
        if (a == Str("--")) {
            i++;
            break;
        } else if (a.len<2 || a[0]!='-') {
            break;
        } else if (a==Str("-H") || a==Str("-r") || a==Str("-l")) {
            r.opt.hook = a==Str("-H") ? 1 : a==Str("-r") ? 0 : r.opt.hook;
            r.opt.list = r.opt.list || a==Str("-l");
            continue;
        } else if (a==Str("-h") || a==Str("--help")) {
            usage(err);
            return r;
        }
        // Values are never negative; fuel above the maximum is the
        // maximum, as swashm_setfuel clamps it
        Str v = i+1<argc ? argv[i+1] : Str{};
        Int n = v.len && v[0]!='-' ? parseint(v, 63) : Int{};
        if (!n.ok || (n.bits>>62 && a!=Str("-f"))) {
            usage(err);
            return r;
        } else if (a == Str("-f")) {
            r.opt.fuel = (i64)n.bits;
        } else if (a == Str("-p")) {
            r.opt.pages = n.bits;
            if (!n.bits) {              // to swashm, 0 is its default
                usage(err);
                return r;
            }
        } else if (a == Str("-s")) {
            r.opt.stack = (iz)n.bits;
            if ((u64)r.opt.stack!=n.bits || n.bits<8) {
                usage(err);
                return r;
            }
        } else if (a == Str("-R")) {
            if (!n.bits || n.bits > ((u64)-1>>1)/2 >> 20 ||
                (u64)(iz)(n.bits<<20) != n.bits<<20) {
                usage(err);
                return r;
            }
            r.opt.region = (iz)(n.bits << 20);
        } else {
            usage(err);
            return r;
        }
        i++;
    }
    if (i >= argc) {
        usage(err);
        return r;
    }
    r.opt.path  = argv[i++];
    r.opt.name  = i<argc ? argv[i++] : Str{};
    r.opt.args  = argv + i;
    r.opt.nargs = argc - i;
    if (!r.opt.region) {
        iz mib = r.opt.hook ? 64 : sizeof(void *)==8 ? 1024 : 256;
        r.opt.region = mib << 20;
    }
    r.ok = 1;
    return r;
}

// swashm_load's bounds: perm per input byte plus a constant, scratch per
// byte of the largest function body (here: of the input) plus another.
// Returns 0 when the input is too large to size them on this host.
static iz loadbound(iz len, iz perbyte, iz fixed)
{
    iz max = (iz)((uz)-1 >> 1);
    if (len > (max - fixed)/perbyte) {
        return 0;
    }
    return len*perbyte + fixed;
}

static void printfailure(Buf *err, Str what, swashm_Result r)
{
    print(err, "swashm-run: ");
    print(err, what);
    print(err, fromswashm(swashm_statusname(r.status)));
    if (r.message.len && !(fromswashm(r.message) ==
                           fromswashm(swashm_statusname(r.status)))) {
        print(err, ": ");
        printescaped(err, fromswashm(r.message), 0);    // or host.trap's
    }
    if (r.status == SWASHM_OUTOFFUEL) {
        print(err, " (the next step needs ");
        printi64(err, r.need);
        print(err, ")");
    }
    print(err, "\n");
}

static void printbacktrace(Buf *err, swashm_Exec *x)
{
    swashm_Frame frames[32];
    swashm_Size  n = swashm_backtrace(x, frames, countof(frames));
    for (iz i = 0; i < n && i < countof(frames); i++) {
        swashm_Frame *f = frames + i;
        print(err, "  #");
        printu64(err, (u64)i);
        if (f->funcidx < 0) {
            print(err, " host function\n");
            continue;
        }
        print(err, " func ");
        printu64(err, (u64)f->funcidx);
        if (f->name.len) {
            print(err, " ");
            printquoted(err, fromswashm(f->name));
        }
        if (f->offset >= 0) {
            i32 digits = 1;
            for (u64 v = (u64)f->offset >> 4; v; v >>= 4) {
                digits++;
            }
            print(err, " at offset ");
            printhex(err, (u64)f->offset, digits);
        }
        print(err, "\n");
    }
    if (n > countof(frames)) {
        print(err, "  ... ");
        printi64(err, n - countof(frames));
        print(err, " more\n");
    }
}

// The end of a run, once Wasm may have run: its output comes first.
static i32 leave(Buf *out, Buf *err, swashm_Store *s, i32 status)
{
    flush(out);
    flush(err);
    swashm_release(s);
    return status ? status : out->err ? 2 : 0;
}

static i32 run(Arena a, Str *argv, i32 argc)
{
    Buf *out = newbuf(&a, 1, 1<<12);
    Buf *err = newbuf(&a, 2, 1<<12);
    Parsed p = parseargs(argv, argc, err);
    if (!p.ok) {
        return 2;
    }
    Options opt = p.opt;

    Str wasm = os_read(a, opt.path);
    if (!wasm.data) {
        print(err, "swashm-run: cannot read ");
        printquoted(err, opt.path);
        print(err, "\n");
        flush(err);
        return 2;
    }

    // Arenas for loading, sized from the public bounds (swashm.h)
    iz    permlen    = loadbound(wasm.len, SWASHM_LOAD_PERM_PER_BYTE,
                                 SWASHM_LOAD_PERM_FIXED);
    iz    scratchlen = loadbound(wasm.len, SWASHM_LOAD_SCRATCH_PER_BYTE,
                                 SWASHM_LOAD_SCRATCH_FIXED);
    byte *permmem    = permlen    ? os_alloc(permlen)    : 0;
    byte *scratchmem = scratchlen ? os_alloc(scratchlen) : 0;
    byte *regionmem  = os_alloc(opt.region);
    if (!permmem || !scratchmem || !regionmem) {
        print(err, "swashm-run: out of memory\n");
        flush(err);
        return 2;
    }
    swashm_Arena perm    = {permmem, permmem + permlen};
    swashm_Arena scratch = {scratchmem, scratchmem + scratchlen};
    swashm_LoadConfig lc = {};
    lc.flags = SWASHM_LOAD_NAMES;           // for backtraces
    swashm_Load ld = swashm_load(&perm, scratch, toswashm(wasm), &lc);
    if (!ld.module) {
        print(err, "swashm-run: ");
        print(err, opt.path);
        print(err, ": ");
        print(err, fromswashm(swashm_statusname(ld.status)));
        print(err, " at offset ");
        printi64(err, ld.offset);
        print(err, ": ");
        print(err, fromswashm(ld.message));
        print(err, "\n");
        flush(err);
        return 1;
    }
    swashm_Module *m = ld.module;

    if (opt.list) {
        for (iz i = 0; i < swashm_importcount(m); i++) {
            swashm_Port port = swashm_importinfo(m, i);
            print(out, "import ");
            printquoted(out, fromswashm(port.module));
            print(out, " ");
            printquoted(out, fromswashm(port.name));
            print(out, " ");
            printextern(out, port.type);
            print(out, "\n");
        }
        for (iz i = 0; i < swashm_exportcount(m); i++) {
            swashm_Port port = swashm_exportinfo(m, i);
            print(out, "export ");
            printquoted(out, fromswashm(port.name));
            print(out, " ");
            printextern(out, port.type);
            print(out, "\n");
        }
        flush(out);
        return out->err ? 2 : 0;
    }

    // The store, an exec, and the host module through a linker
    swashm_Arena  region = {regionmem, regionmem + opt.region};
    swashm_Config conf   = {};
    conf.mempages = opt.pages;
    if (opt.hook) {
        conf.alloc = os_memhook;
    }
    swashm_Store     *s  = swashm_newstore(&region, &conf);
    swashm_ExecConfig ec = {};
    ec.stack = opt.stack;
    swashm_Exec      *x  = s ? swashm_newexec(s, &ec) : 0;
    swashm_Linker    *l  = x ? swashm_newlinker(s) : 0;

    // The host functions' scratch is a block of its own: a copy of a
    // would overlap the imports, arguments and results allocated next
    iz    hostscratch = 1<<12;
    Host *h           = alloc<Host>(&a);
    h->out         = out;
    h->scratch.beg = alloc<byte>(&a, hostscratch);
    h->scratch.end = h->scratch.beg + hostscratch;
    if (s && !x) {
        print(err, "swashm-run: store region too small for the stack "
                   "(-R, -s)\n");
        flush(err);
        return 2;
    } else if (!l || definehost(l, s, h)) {
        print(err, "swashm-run: store region too small (-R)\n");
        flush(err);
        return 2;
    }
    swashm_setfuel(x, opt.fuel);
    os_oninterrupt(x);

    iz             nimports = swashm_importcount(m);
    swashm_Extern *imports  = alloc<swashm_Extern>(&a, nimports);
    swashm_Result  r = swashm_resolve(l, m, imports, nimports);
    if (r.status == SWASHM_OK) {
        r = swashm_instantiate(x, m, imports, nimports);
    }
    if (r.status == SWASHM_LINKERR) {
        swashm_Port port = swashm_importinfo(m, r.import);
        print(err, "swashm-run: import ");
        printquoted(err, fromswashm(port.module));
        print(err, " ");
        printquoted(err, fromswashm(port.name));
        print(err, ": ");
        print(err, fromswashm(r.message));
        print(err, "\n");
    } else if (r.status) {
        printfailure(err, "start: ", r);
        printbacktrace(err, x);
    }
    if (r.status || !opt.name.data) {
        return leave(out, err, s, r.status ? 1 : 0);
    }

    // The export and its arguments
    swashm_Func *f = 0;
    swashm_Extern e = swashm_export(r.instance, toswashm(opt.name));
    if (e.kind == SWASHM_EXTERN_FUNC) {
        f = e.as.func;
    }
    if (!f) {
        print(err, "swashm-run: no exported function ");
        printquoted(err, opt.name);
        print(err, "\n");
        return leave(out, err, s, 2);
    }
    // Its types as -l lists them, module-relative, for messages and
    // results; the store's for the call
    swashm_Signature sig  = swashm_signature(swashm_functypeof(f));
    swashm_Signature msig = sig;
    for (iz i = 0; i < swashm_exportcount(m); i++) {
        swashm_Port port = swashm_exportinfo(m, i);
        if (port.type.kind==SWASHM_EXTERN_FUNC &&
            fromswashm(port.name)==opt.name) {
            msig = port.type.sig;
            break;
        }
    }
    if (opt.nargs != sig.nparams) {
        print(err, "swashm-run: ");
        printquoted(err, opt.name);
        print(err, " takes ");
        printsig(err, msig);
        print(err, "\n");
        return leave(out, err, s, 2);
    }
    swashm_Val *args    = alloc<swashm_Val>(&a, sig.nparams);
    swashm_Val *results = alloc<swashm_Val>(&a, sig.nresults);
    for (i32 i = 0; i < sig.nparams; i++) {
        args[i] = parsearg(a, opt.args[i], sig.params[i]);
        if (!args[i].type) {
            print(err, "swashm-run: argument ");
            printquoted(err, opt.args[i]);
            print(err, " is not ");
            printtype(err, msig.params[i]);
            print(err, "\n");
            return leave(out, err, s, 2);
        }
    }

    r = swashm_call(x, f, args, sig.nparams, results, sig.nresults);
    if (r.status == SWASHM_OK) {
        for (i32 i = 0; i < sig.nresults; i++) {
            printval(out, a, {s, m}, msig.results[i], results[i]);
        }
    } else {
        printfailure(err, "", r);
        printbacktrace(err, x);
        if (r.resumable) {
            swashm_abandon(x);
        }
    }
    return leave(out, err, s, r.status ? 1 : 0);
}


// Platform layers. The memory hook is design §3.5's recipe, which
// doc/embedding.md explains: reserve the memory's whole max (at most
// 256 MiB on 32-bit hosts; on 64-bit ones an i32 memory's max is at
// most 4 GiB, and the 8 GiB cap is for i64 memories), commit min, commit
// growth in place, release it all. The reservation is a function of max
// alone, so growth and release recompute it.

static uz hookreserve(iz max)
{
    uz cap = sizeof(void *)==8 ? (uz)1<<33 : (uz)1<<28;
    uz r   = (uz)max<cap ? (uz)max : cap;
    return r ? r : 1;               // a size-0 max still needs a block
}

static swashm_Exec *interruptexec;  // for the Ctrl-C handler

#if _WIN32
#include <stdio.h>                  // snprintf, the CRT's
#include <stdlib.h>                 // strtod, strtof

using c16 = char16_t;

enum : u32 {
    CP_UTF8_         = 65001,
    MEM_COMMIT_      = 0x1000,
    MEM_RESERVE_     = 0x2000,
    MEM_RELEASE_     = 0x8000,
    PAGE_NOACCESS_   = 1,
    PAGE_READWRITE_  = 4,
    GENERIC_READ_    = 0x80000000u,
    OPEN_EXISTING_   = 3,
    FILE_SHARE_ALL_  = 7,
    STD_OUTPUT_      = (u32)-11,
    STD_ERROR_       = (u32)-12,
    CTRL_C_          = 0,
};

#define W32(r, p) extern "C" __declspec(dllimport) r __stdcall p noexcept
W32(b32,    CloseHandle(uz));
W32(c16 **, CommandLineToArgvW(c16 *, i32 *));     // shell32
W32(uz,     CreateFileW(c16 *, u32, u32, uz, u32, u32, uz));
W32(void,   ExitProcess[[noreturn]](u32));
W32(c16 *,  GetCommandLineW());
W32(b32,    GetFileSizeEx(uz, i64 *));
W32(u32,    GetFullPathNameW(c16 *, u32, c16 *, c16 **));
W32(uz,     GetStdHandle(u32));
W32(i32,    MultiByteToWideChar(u32, u32, char const *, i32, c16 *, i32));
W32(b32,    ReadFile(uz, u8 *, u32, u32 *, uz));
W32(b32,    SetConsoleCtrlHandler(b32 (__stdcall *)(u32), b32));
W32(void *, VirtualAlloc(void *, uz, u32, u32));
W32(b32,    VirtualFree(void *, uz, u32));
W32(b32,    WriteFile(uz, u8 *, u32, u32 *, uz));
W32(i32,    WideCharToMultiByte(u32, u32, c16 *, i32, char *, i32, uz, uz));

static byte *os_alloc(iz len)
{
    return (byte *)VirtualAlloc(0, (uz)len, MEM_COMMIT_|MEM_RESERVE_,
                                PAGE_READWRITE_);
}

// The arguments as UTF-8, from the wide command line: the CRT's argv
// is in the ANSI code page, which can't hold every name.
static Args os_args(Arena *a, i32, char **)
{
    Args  r    = {};
    c16 **wide = CommandLineToArgvW(GetCommandLineW(), &r.nargs);
    if (!wide) {
        os_oom();
    }
    r.args = alloc<Str>(a, r.nargs);
    for (i32 i = 0; i < r.nargs; i++) {
        i32   len = WideCharToMultiByte(CP_UTF8_, 0, wide[i], -1, 0, 0, 0, 0);
        char *s   = alloc<char>(a, len>0 ? len : 1);
        len = WideCharToMultiByte(CP_UTF8_, 0, wide[i], -1, s, len, 0, 0);
        r.args[i] = {(u8 *)s, len>0 ? len-1 : 0};   // less the terminator
    }
    return r;
}

// A UTF-8 path as an absolute, extended-length wide path, \\?\ and
// all, so MAX_PATH doesn't apply; the plain conversion if the system
// rejects it, for CreateFileW to fail on. Null for no path.
static c16 *widepath(Arena *a, Str path)
{
    if (path.len > 0x7fff) {
        return 0;
    }
    c16 *rel = alloc<c16>(a, path.len+1);
    i32  n   = MultiByteToWideChar(CP_UTF8_, 0, path.cdata, (i32)path.len,
                                   rel, (i32)path.len);
    if (!n) {
        return 0;
    }
    rel[n] = 0;

    u32  cap  = 0x8000;                 // the longest path
    c16 *full = alloc<c16>(a, cap + 8);
    c16 *p    = full + 8;               // room for the prefix before it
    u32  len  = GetFullPathNameW(rel, cap, p, 0);
    if (!len || len>=cap) {
        return rel;
    } else if (len>=4 && p[0]=='\\' && p[1]=='\\' &&
               (p[2]=='?' || p[2]=='.') && p[3]=='\\') {
        return p;                       // already extended, or a device
    }
    b32 unc = len>=2 && p[0]=='\\' && p[1]=='\\';
    c16 prefix[] = {'\\', '\\', '?', '\\', 'U', 'N', 'C'};
    p -= unc ? 6 : 4;                   // \\host\share: \\?\UNC\host\share
    for (i32 i = 0; i < (unc ? 7 : 4); i++) {
        p[i] = prefix[i];
    }
    return p;
}

static Str os_read(Arena scratch, Str path)
{
    Str  r    = {};
    c16 *name = widepath(&scratch, path);
    if (!name) {
        return r;
    }
    uz  h = CreateFileW(name, GENERIC_READ_, FILE_SHARE_ALL_, 0,
                        OPEN_EXISTING_, 0, 0);
    i64 size;
    if (h == (uz)-1) {
        return r;
    } else if (!GetFileSizeEx(h, &size) || (u64)size>(uz)-1>>2) {
        CloseHandle(h);
        return r;
    }
    r.data = (u8 *)os_alloc((iz)size + 1);
    while (r.data && r.len<size) {
        u32 want = size-r.len < 1<<30 ? (u32)(size - r.len) : 1u<<30;
        u32 got  = 0;
        if (!ReadFile(h, r.data+r.len, want, &got, 0) || !got) {
            r.data = 0;
            break;
        }
        r.len += got;
    }
    CloseHandle(h);
    return r.data ? r : Str{};
}

static b32 os_write(i32 fd, Str s)
{
    uz h = GetStdHandle(fd==1 ? STD_OUTPUT_ : STD_ERROR_);
    for (iz off = 0; off < s.len;) {
        u32 want = s.len-off < 1<<30 ? (u32)(s.len - off) : 1u<<30;
        u32 got  = 0;
        if (!WriteFile(h, s.data+off, want, &got, 0)) {
            return 0;
        }
        off += got;
    }
    return 1;
}

[[noreturn]] static void os_oom()
{
    os_write(2, "swashm-run: out of memory\n");
    ExitProcess(2);
}

// The console runs this on a thread of its own: swashm_interrupt is
// the one call another thread may make.
static b32 __stdcall onctrl(u32 event)
{
    static i32 count;
    if (event!=CTRL_C_ || !interruptexec || count++) {
        return 0;                   // the second Ctrl-C terminates
    }
    swashm_interrupt(interruptexec);
    return 1;
}

static void os_oninterrupt(swashm_Exec *x)
{
    interruptexec = x;
    SetConsoleCtrlHandler(onctrl, 1);
}

static void *os_memhook(void *, void *ptr, iz old, iz size, iz max)
{
    uz reserve = hookreserve(max);
    if (!ptr) {
        if ((uz)size > reserve) {
            return 0;
        }
        byte *p = (byte *)VirtualAlloc(0, reserve, MEM_RESERVE_,
                                       PAGE_NOACCESS_);
        if (p && size && !VirtualAlloc(p, (uz)size, MEM_COMMIT_,
                                       PAGE_READWRITE_)) {
            VirtualFree(p, 0, MEM_RELEASE_);
            return 0;
        }
        return p;
    } else if (!size) {
        VirtualFree(ptr, 0, MEM_RELEASE_);
        return 0;
    }
    if ((uz)size>reserve || !VirtualAlloc((byte *)ptr+old, (uz)(size-old),
                                          MEM_COMMIT_, PAGE_READWRITE_)) {
        return 0;
    }
    return ptr;
}

#else  // POSIX
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>                  // snprintf
#include <stdlib.h>                 // strtod, strtof
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

static byte *os_alloc(iz len)
{
    void *p = mmap(0, (uz)len, PROT_READ|PROT_WRITE, MAP_PRIVATE|MAP_ANON,
                   -1, 0);
    return p==MAP_FAILED ? 0 : (byte *)p;
}

static Args os_args(Arena *a, i32 argc, char **argv)
{
    Args r  = {};
    r.args  = alloc<Str>(a, argc);
    r.nargs = argc;
    for (i32 i = 0; i < argc; i++) {
        r.args[i].data = (u8 *)argv[i];
        while (r.args[i].data[r.args[i].len]) r.args[i].len++;
    }
    return r;
}

static Str os_read(Arena scratch, Str path)
{
    Str   r    = {};
    char *name = alloc<char>(&scratch, path.len+1);
    copybytes(name, path.data, path.len);
    i32 fd = open(name, O_RDONLY);
    if (fd < 0) {
        return r;
    }
    struct stat st;
    if (fstat(fd, &st) || !S_ISREG(st.st_mode) ||
        (u64)st.st_size > (uz)-1>>2) {
        close(fd);
        return r;
    }
    iz size = (iz)st.st_size;
    r.data  = (u8 *)os_alloc(size + 1);
    while (r.data && r.len<size) {
        iz n = read(fd, r.data+r.len, (uz)(size - r.len));
        if (n<0 && errno==EINTR) {
            continue;
        } else if (n <= 0) {
            r.data = 0;
            break;
        }
        r.len += n;
    }
    close(fd);
    return r.data ? r : Str{};
}

static b32 os_write(i32 fd, Str s)
{
    for (iz off = 0; off < s.len;) {
        iz n = write(fd, s.data+off, (uz)(s.len - off));
        if (n < 0) {
            if (errno == EINTR) continue;
            return 0;
        }
        off += n;
    }
    return 1;
}

[[noreturn]] static void os_oom()
{
    os_write(2, "swashm-run: out of memory\n");
    _exit(2);
}

// swashm_interrupt is a lock-free atomic store, so a signal handler may
// call it. SA_RESETHAND: the second Ctrl-C terminates.
static void onsigint(i32)
{
    if (interruptexec) {
        swashm_interrupt(interruptexec);
    }
}

static void os_oninterrupt(swashm_Exec *x)
{
    interruptexec = x;
    struct sigaction sa = {};
    sa.sa_handler = onsigint;
    sa.sa_flags   = SA_RESETHAND;
    sigaction(SIGINT, &sa, 0);
}

static void *os_memhook(void *, void *ptr, iz old, iz size, iz max)
{
    uz reserve = hookreserve(max);
    if (!ptr) {
        if ((uz)size > reserve) {
            return 0;
        }
        i32 flags = MAP_PRIVATE | MAP_ANON;
        #ifdef MAP_NORESERVE
        flags |= MAP_NORESERVE;
        #endif
        void *p = mmap(0, reserve, PROT_NONE, flags, -1, 0);
        if (p == MAP_FAILED) {
            return 0;
        } else if (size && mprotect(p, (uz)size, PROT_READ|PROT_WRITE)) {
            munmap(p, reserve);
            return 0;
        }
        return p;
    } else if (!size) {
        munmap(ptr, reserve);
        return 0;
    }
    if ((uz)size>reserve || mprotect((byte *)ptr+old, (uz)(size - old),
                                     PROT_READ|PROT_WRITE)) {
        return 0;
    }
    return ptr;
}
#endif

// Both layers have a C library for decimal floats, which the core
// leaves alone: shortest round-trip text isn't worth writing here.
static Str os_fmtfloat(Arena *a, u64 bits, b32 f32)
{
    char *buf = alloc<char>(a, 48);
    i32   len;
    if (f32) {
        u32   b = (u32)bits;
        float f;
        __builtin_memcpy(&f, &b, 4);
        len = snprintf(buf, 48, "%.9g", (double)f);
    } else {
        double d;
        __builtin_memcpy(&d, &bits, 8);
        len = snprintf(buf, 48, "%.17g", d);
    }
    return {(u8 *)buf, len<0 ? 0 : len<48 ? len : 47};
}

static Float os_parsefloat(Arena scratch, Str s, b32 f32)
{
    Float r   = {};
    char *buf = alloc<char>(&scratch, s.len+1);
    copybytes(buf, s.data, s.len);
    char *end = 0;
    if (f32) {
        float f = strtof(buf, &end);
        u32   b;
        __builtin_memcpy(&b, &f, 4);
        r.bits = b;
    } else {
        double d = strtod(buf, &end);
        __builtin_memcpy(&r.bits, &d, 8);
    }
    r.ok = s.len && end==buf+s.len;
    return r;
}

int main(int argc, char **argv)
{
    iz    cap = (iz)1 << 24;        // the core's own small allocations
    byte *mem = os_alloc(cap);
    if (!mem) {
        os_oom();
    }
    Arena a    = {mem, mem+cap};
    Args  args = os_args(&a, argc, argv);
    return run(a, args.args, args.nargs);
}
