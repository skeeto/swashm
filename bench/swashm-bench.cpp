// swashm-bench: load, instantiate and run one benchmark kernel (§10.1)
//
// Usage: swashm-bench [options] KERNEL.wasm N
//
// Loads the module, instantiates it in a fresh store, calls its export
// run(N), an (i32) -> i32 function, and prints the checksum it returns
// with the time of each phase. Through swashm.h alone, plus swashm_test.h
// in swashm-bench-test (linked to swashm-testlib) for --plain. A kernel
// may import one function, env.hostfn, (i32) -> i32: the hostcall
// kernel's host side, x*0x9e3779b1 + 0x7f4a7c15 modulo 2^32, the same
// function as bench/wasm3host.c and the native build compute.
//
//   --fuel F     fuel for each call (default SWASHM_FUELMAX, unlimited)
//   --slice S    the exec's fuel slice (swashm_ExecConfig.slice)
//   --plain      test build only: plain translation (§6.12)
//   --debug      load with SWASHM_LOAD_DEBUG (M14, §7.10), no hook
//   --reps R     call R times, each in a fresh store and instance, and
//                report the best (1)
//   --func NAME  the export to call (run)
//   --expect C   fail unless the checksum is C, compared modulo 2^32
//   --pin CPU    Windows only: pin the process to one logical processor
//   --region B   the store region in bytes (256 MiB, or what is left
//                of the process arena after load's arenas if less)
//   --gcyoung B  the store's young generation in bytes
//                (swashm_Config.gcyoung, M12; master rejects it); in
//                swashm-bench-test also a "gc:" line after the run:
//                the best repetition's collections, minors, store
//                buffer overflows and the buffer's high-water mark
//   --loads L    load exactly L times instead of for about 20 ms; run.py
//                times its kernels with --loads 1, as wasm3 loads once
//   --load-only  load only, for load throughput: no N, no instance, and
//                only the module and load lines
//   --skip-internal
//                exit 77, CTest's skip, if the call stops on
//                SWASHM_TRAP_INTERNAL or the load is MALFORMED: for the
//                smoke CTest of a kernel whose instructions translate to
//                that trap, or don't decode, until their milestone lands
//                (simd until M3's simd and simdx, tailcall until M6's
//                tail)
//
// Output, on standard output, one "key: value" line each:
//
//   module:   PATH (BYTES bytes)
//   load:     SECONDS s (RATE MB/s, mean of K loads)
//   instance: SECONDS s
//   run:      SECONDS s (best of R)
//
// with nine decimals for load and instance, six for run.
//   fuel:     UNITS (consumed by the best call)
//   checksum: C (unsigned)
//
// A module of a few hundred bytes loads in microseconds, so load repeats
// for about 20 ms (at most 10,000 times) and reports the mean; a 10 MB
// module (bench's big.wasm) loads once. --loads fixes the count instead,
// so that a kernel's process time holds a single load like wasm3's.
// Arenas follow swashm_load's bounds, scratch by the module's largest
// function body. Times are CPU time of the process on POSIX, and wall
// time (QueryPerformanceCounter) on Windows, where CPU time has only
// scheduler-tick resolution.
//
// Exit status: 0 on success; 1 if loading, instantiation or the call
// fails, or the checksum differs from --expect; 2 for a usage or I/O
// error. A store region too small for swashm_newstore (--region) is a
// failure, 1. 77 with --skip-internal, as above.
//
// bench/CMakeLists.txt builds swashm-bench on swashm::swashm and, with
// SWASHM_TESTS, swashm-bench-test on swashm-testlib. bench/run.py is the
// harness. Owner: M2 bench, then M5 bench.
//
// This is free and unencumbered software released into the public domain.
#include "../swashm.h"
#ifdef SWASHM_TEST
#  include "../swashm_test.h"
#endif

using u8   = unsigned char;
using b32  = decltype(0);
using i32  = decltype(0);
using u32  = decltype(0u);
using i64  = decltype(0ll);
using u64  = decltype(0ull);
using f64  = decltype(0.0);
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

// Like alloc<u8>, but does not zero the memory.
static u8 *allocbytes(Arena *a, iz count)
{
    if (count<0 || count>a->end-a->beg) {
        os_oom();
    }
    u8 *r = (u8 *)a->beg;
    a->beg += count;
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

static Str span(u8 *beg, u8 *end)
{
    return {beg, end - beg};
}

static Str fromswashm(swashm_Str s)
{
    return {s.data, s.len};
}

static swashm_Str toswashm(Str s)
{
    return {s.data, s.len};
}


// Platform API: at the bottom of this file. Paths are UTF-8.

struct Os;

// Read a whole regular file into the arena, or return a null Str.
static Str  os_read(Os *, Arena *, Str path);

// Write all of s to fd 1 (stdout) or 2 (stderr). Returns 0 on error.
static b32  os_write(Os *, i32 fd, Str s);

// A clock in nanoseconds: process CPU time where it is precise.
static i64  os_now(Os *);

// Pin the process to one logical processor. Returns 0 if unsupported
// or refused.
static b32  os_pin(Os *, i32 cpu);


// Output: buffered, with a sticky error flag

struct Output {
    Os *os;
    i32 fd;
    i32 len;
    b32 err;
    u8  buf[1<<12];
};

static Output *newoutput(Arena *a, Os *os, i32 fd)
{
    Output *o = alloc<Output>(a);
    o->os = os;
    o->fd = fd;
    return o;
}

static void flush(Output *o)
{
    if (!o->err && o->len) {
        o->err = !os_write(o->os, o->fd, {o->buf, o->len});
    }
    o->len = 0;
}

static void print(Output *o, Str s)
{
    for (iz off = 0; !o->err && off<s.len;) {
        i32 avail = (i32)countof(o->buf) - o->len;
        i32 count = s.len-off<avail ? (i32)(s.len-off) : avail;
        copybytes(o->buf+o->len, s.data+off, count);
        off    += count;
        o->len += count;
        if (o->len == countof(o->buf)) {
            flush(o);
        }
    }
}

static void print(Output *o, i64 x)
{
    u8  buf[32];
    u8 *end = buf + countof(buf);
    u8 *beg = end;
    i64 t   = x<0 ? x : -x;         // negative covers the full range
    do {
        *--beg = (u8)('0' - t%10);
    } while (t /= 10);
    if (x < 0) {
        *--beg = '-';
    }
    print(o, span(beg, end));
}

// A non-negative quantity in fixed point: units/scale with the decimals
// that scale (a power of ten) implies.
static void printfixed(Output *o, i64 units, i64 scale)
{
    print(o, units/scale);
    print(o, ".");
    for (i64 d = scale/10; d; d /= 10) {
        u8 c = (u8)('0' + units/d%10);
        print(o, {&c, 1});
    }
}

// Nanoseconds as seconds with six decimals.
static void printsecs(Output *o, i64 ns)
{
    printfixed(o, (ns + 500)/1000, 1000000);
}


// Arguments

// Parse a decimal integer, optionally negative, into [lo, hi]. Returns
// ok=0 for anything else, so out-of-range values never wrap.
struct ParsedInt {
    i64 value;
    b32 ok;
};

static ParsedInt parseint(Str s, i64 lo, i64 hi)
{
    ParsedInt r = {};
    b32 neg = s.len && s[0]=='-';
    iz  i   = neg;
    if (i == s.len) {
        return r;
    }
    i64 min = -0x7fffffffffffffffll - 1;
    i64 v   = 0;                    // accumulated negatively
    for (; i < s.len; i++) {
        i32 d = s[i] - '0';
        if (d<0 || d>9 || v<(min + d)/10) {
            return r;
        }
        v = v*10 - d;
    }
    if (!neg && v==min) {
        return r;
    }
    v = neg ? v : -v;
    if (v<lo || v>hi) {
        return r;
    }
    r.value = v;
    r.ok    = 1;
    return r;
}

struct Config {
    Str path;
    Str func;
    i32 n;
    i64 fuel;                       // -1 for the default
    i64 slice;                      // 0 for the default
    i32 reps;
    i32 loads;                      // 0 for about 20 ms of loads
    i32 pin;                        // -1 for none
    iz  region;                     // 0 for the default
    i64 gcyoung;                    // 0 for the default
    i64 expect;                     // -1 for none
    b32 plain;
    b32 debug;
    b32 loadonly;
    b32 skipinternal;
    b32 ok;
};

static void usage(Output *e)
{
    print(e,
        "usage: swashm-bench [options] KERNEL.wasm N\n"
        "  --fuel F     fuel for each call (unlimited)\n"
        "  --slice S    the exec's fuel slice (library default)\n"
        "  --plain      plain translation (swashm-bench-test only)\n"
        "  --debug      load for debugging (SWASHM_LOAD_DEBUG)\n"
        "  --reps R     best of R calls, each in a fresh store (1)\n"
        "  --func NAME  the (i32) -> i32 export to call (run)\n"
        "  --expect C   fail unless the checksum is C, modulo 2^32\n"
        "  --pin CPU    pin to one logical processor (Windows only)\n"
        "  --region B   store region bytes (min(256 MiB, what is left))\n"
        "  --gcyoung B  the store's young generation bytes (M12)\n"
        "  --loads L    load exactly L times (default: about 20 ms of loads)\n"
        "  --load-only  load only: swashm-bench --load-only FILE.wasm\n"
        "  --skip-internal  exit 77 on an internal trap or a MALFORMED load\n"
        "               (pending features)\n");
}

static Config parseargs(Output *e, Str *args, i32 nargs)
{
    Config r = {};
    r.func   = "run";
    r.fuel   = -1;
    r.reps   = 1;
    r.pin    = -1;
    r.expect = -1;

    Str pos[2] = {};
    i32 npos   = 0;
    for (i32 i = 1; i < nargs; i++) {
        Str a = args[i];
        b32 hasval = i+1 < nargs;
        if (a == "--plain") {
            r.plain = 1;
        } else if (a == "--debug") {
            r.debug = 1;
        } else if (a == "--load-only") {
            r.loadonly = 1;
        } else if (a == "--skip-internal") {
            r.skipinternal = 1;
        } else if (a=="--fuel" && hasval) {
            ParsedInt v = parseint(args[++i], 0, SWASHM_FUELMAX);
            if (!v.ok) {
                print(e, "swashm-bench: --fuel: expected 0 to 2^62\n");
                return r;
            }
            r.fuel = v.value;
        } else if (a=="--slice" && hasval) {
            ParsedInt v = parseint(args[++i], 1, SWASHM_FUELMAX);
            if (!v.ok) {
                print(e, "swashm-bench: --slice: expected 1 to 2^62\n");
                return r;
            }
            r.slice = v.value;
        } else if (a=="--reps" && hasval) {
            ParsedInt v = parseint(args[++i], 1, 1000000);
            if (!v.ok) {
                print(e, "swashm-bench: --reps: expected 1 to 10^6\n");
                return r;
            }
            r.reps = (i32)v.value;
        } else if (a=="--loads" && hasval) {
            ParsedInt v = parseint(args[++i], 1, 10000);
            if (!v.ok) {
                print(e, "swashm-bench: --loads: expected 1 to 10^4\n");
                return r;
            }
            r.loads = (i32)v.value;
        } else if (a=="--func" && hasval) {
            r.func = args[++i];
        } else if (a=="--expect" && hasval) {
            ParsedInt v = parseint(args[++i], -0x80000000ll, 0xffffffffll);
            if (!v.ok) {
                print(e, "swashm-bench: --expect: expected a 32-bit "
                         "integer\n");
                return r;
            }
            r.expect = (i64)(u32)v.value;
        } else if (a=="--pin" && hasval) {
            ParsedInt v = parseint(args[++i], 0, 63);
            if (!v.ok) {
                print(e, "swashm-bench: --pin: expected 0 to 63\n");
                return r;
            }
            r.pin = (i32)v.value;
        } else if (a=="--gcyoung" && hasval) {
            ParsedInt v = parseint(args[++i], 1, (i64)1<<32);
            if (!v.ok) {
                print(e, "swashm-bench: --gcyoung: expected 1 to 2^32\n");
                return r;
            }
            r.gcyoung = v.value;
        } else if (a=="--region" && hasval) {
            ParsedInt v = parseint(args[++i], 1, (iz)1<<28);
            if (!v.ok) {
                print(e, "swashm-bench: --region: expected 1 to 2^28\n");
                return r;
            }
            r.region = (iz)v.value;
        } else if (a.len && a[0]=='-' && !(a.len>1 && a[1]>='0' && a[1]<='9')) {
            print(e, "swashm-bench: unknown option or missing value: ");
            print(e, a);
            print(e, "\n");
            usage(e);
            return r;
        } else if (npos < countof(pos)) {
            pos[npos++] = a;
        } else {
            usage(e);
            return r;
        }
    }
    if (npos != 2-r.loadonly) {
        usage(e);
        return r;
    }
    r.path = pos[0];
    if (r.loadonly) {
        r.ok = 1;
        return r;
    }
    ParsedInt n = parseint(pos[1], -0x80000000ll, 0x7fffffffll);
    if (!n.ok) {
        print(e, "swashm-bench: N: expected a 32-bit signed integer\n");
        return r;
    }
    r.n  = (i32)n.value;
    r.ok = 1;
    return r;
}


// The benchmark

enum : i32 {
    EXIT_OK      = 0,
    EXIT_FAIL    = 1,
    EXIT_USAGE   = 2,
    EXIT_SKIP    = 77,              // CTest's SKIP_RETURN_CODE
};

// "swashm-bench: WHAT: STATUS[: MESSAGE]" on standard error.
static void printfail(Output *e, Str what, i32 status, swashm_Str message)
{
    print(e, "swashm-bench: ");
    print(e, what);
    print(e, ": ");
    print(e, fromswashm(swashm_statusname(status)));
    if (message.len) {
        print(e, ": ");
        print(e, fromswashm(message));
    }
    print(e, "\n");
}

// Whether the module's export is a function of type (i32) -> i32.
static b32 checkexport(Output *e, swashm_Module *m, Str name)
{
    swashm_Size i = swashm_exportindex(m, toswashm(name));
    if (i < 0) {
        print(e, "swashm-bench: no export named ");
        print(e, name);
        print(e, "\n");
        return 0;
    }
    swashm_ExternType t = swashm_exportinfo(m, i).type;
    if (t.kind!=SWASHM_EXTERN_FUNC || t.sig.nparams!=1 ||
            t.sig.nresults!=1 || t.sig.params[0]!=SWASHM_I32 ||
            t.sig.results[0]!=SWASHM_I32) {
        print(e, "swashm-bench: ");
        print(e, name);
        print(e, " is not an (i32) -> i32 function\n");
        return 0;
    }
    return 1;
}

// Whether the module imports nothing, or just env.hostfn, (i32) -> i32.
static b32 checkimports(Output *e, swashm_Module *m)
{
    swashm_Size n = swashm_importcount(m);
    if (!n) {
        return 1;
    }
    swashm_Port       p = swashm_importinfo(m, 0);
    swashm_ExternType t = p.type;
    if (n>1 || !(fromswashm(p.module)=="env") ||
            !(fromswashm(p.name)=="hostfn") ||
            t.kind!=SWASHM_EXTERN_FUNC || t.sig.nparams!=1 ||
            t.sig.nresults!=1 || t.sig.params[0]!=SWASHM_I32 ||
            t.sig.results[0]!=SWASHM_I32) {
        print(e, "swashm-bench: a kernel may import only env.hostfn, "
                 "(i32) -> i32\n");
        return 0;
    }
    return 1;
}

// The hostcall kernel's host function (above).
static int hostfn(swashm_Call *c)
{
    u32 x = (u32)c->slots[0];
    c->slots[0] = x*0x9e3779b1u + 0x7f4a7c15u;
    return SWASHM_OK;
}

// env.hostfn in the store, or a null extern on OOM.
static swashm_Extern newhostfn(swashm_Store *s)
{
    swashm_Extern    r  = {};
    swashm_Type      i  = SWASHM_I32;
    swashm_FuncType *ft = swashm_newfunctype(s, &i, 1, &i, 1);
    r.as.func = ft ? swashm_newfunc(s, ft, hostfn, 0) : 0;
    r.kind    = r.as.func ? SWASHM_EXTERN_FUNC : 0;
    return r;
}

struct Rep {
    i64 tinst;                      // nanoseconds
    i64 trun;
    i64 fuel;                       // consumed by the call
    u32 checksum;
    i32 exit;                       // EXIT_OK, or how to exit
    i64 gc[4];                      // test build: collections, minors,
                                    //   overflows, the buffer's most
};

// One repetition: a store in region, an exec, an instance and one call.
// Every repetition reuses the same region.
static Rep onerep(Os *os, Output *e, Config *c, swashm_Module *m,
                  Arena region)
{
    Rep r  = {};
    r.exit = EXIT_FAIL;

    swashm_Arena  sr = {region.beg, region.end};
    swashm_Config sc = {};
    sc.gcyoung = (unsigned long long)c->gcyoung;
    swashm_Store *s  = swashm_newstore(&sr, c->gcyoung ? &sc : 0);
    if (!s) {
        print(e, "swashm-bench: no store: the store region is too small\n");
        return r;
    }
    swashm_ExecConfig ec = {};
    ec.slice = c->slice;
    swashm_Exec *x = swashm_newexec(s, &ec);
    if (!x) {
        print(e, "swashm-bench: no exec: the store region is too small\n");
        return r;
    }

    swashm_Size   nimports = swashm_importcount(m);
    swashm_Extern imports[1] = {};
    if (nimports) {
        imports[0] = newhostfn(s);
        if (!imports[0].kind) {
            print(e, "swashm-bench: no host function: the store region is "
                     "too small\n");
            return r;
        }
    }

    i64 t0 = os_now(os);
    swashm_Result res = swashm_instantiate(x, m, imports, nimports);
    i64 t1 = os_now(os);
    if (res.status) {
        printfail(e, "instantiate", res.status, res.message);
        return r;
    }
    swashm_Extern f = swashm_export(res.instance, toswashm(c->func));
    if (f.kind != SWASHM_EXTERN_FUNC) {
        print(e, "swashm-bench: the instance has no function export ");
        print(e, c->func);
        print(e, "\n");
        return r;
    }

    swashm_setfuel(x, c->fuel<0 ? SWASHM_FUELMAX : c->fuel);
    i64        fuel0 = swashm_fuel(x);
    swashm_Val arg   = {SWASHM_I32, {.i32 = c->n}};
    swashm_Val ret   = {};
    i64 t2 = os_now(os);
    res = swashm_call(x, f.as.func, &arg, 1, &ret, 1);
    i64 t3 = os_now(os);
    if (res.status) {
        printfail(e, "run", res.status, res.message);
        if (c->skipinternal && res.status==SWASHM_TRAP &&
                res.trap==SWASHM_TRAP_INTERNAL) {
            print(e, "swashm-bench: skipped: the kernel needs a feature "
                     "this build does not execute yet\n");
            r.exit = EXIT_SKIP;
        }
        if (res.status == SWASHM_OUTOFFUEL) {
            print(e, "swashm-bench: the stopped step needs ");
            print(e, res.need);
            print(e, " fuel\n");
        }
        return r;
    }
    if (ret.type != SWASHM_I32) {
        print(e, "swashm-bench: run returned a value that is not an i32\n");
        return r;
    }

    r.tinst    = t1 - t0;
    r.trun     = t3 - t2;
    r.fuel     = fuel0 - swashm_fuel(x);
    r.checksum = (u32)ret.as.i32;
    r.exit     = EXIT_OK;
#ifdef SWASHM_TEST
    swashm_TestGc gc = swashm_testgc(s);    // after timing: it collects
    r.gc[0] = gc.collections - (gc.collections>0);
    r.gc[1] = gc.minors;
    r.gc[2] = gc.overflows;
    r.gc[3] = gc.sbmax;
#endif
    return r;
}

// The module and load lines.
static void printload(Output *o, Config *c, Str wasm, i64 tload, i64 loads)
{
    i64 permean = tload / loads;
    print(o, "module:   ");
    print(o, c->path);
    print(o, " (");
    print(o, (i64)wasm.len);
    print(o, " bytes)\nload:     ");
    printfixed(o, permean, 1000000000);
    print(o, " s (");
    // MB/s = bytes / (ns/1e9) / 1e6 = bytes*1000/ns, with one decimal
    i64 rate = permean ? (i64)((f64)wasm.len*10000.0/(f64)permean + 0.5) : 0;
    printfixed(o, rate, 10);
    print(o, " MB/s, mean of ");
    print(o, loads);
    print(o, " loads)\n");
}

// A cursor over a module's bytes, for largestbody.
struct Reader {
    Str s;
    iz  off;
    b32 err;
};

// A u32 LEB128, or 0 with err set.
static u64 readleb(Reader *r)
{
    u64 v = 0;
    for (i32 shift = 0; shift<35 && r->off<r->s.len; shift += 7) {
        u8 b = r->s[r->off++];
        v |= (u64)(b & 0x7f) << shift;
        if (!(b & 0x80)) return v;
    }
    r->err = 1;
    return 0;
}

// The size of the largest function body, for swashm_load's scratch
// bound, or the module's size when it is malformed (the bound still
// holds, since no body is larger).
static iz largestbody(Str w)
{
    Reader r   = {w, 8, w.len<8};
    iz     max = 0;
    while (!r.err && r.off<w.len) {
        u8  id   = w[r.off++];
        u64 size = readleb(&r);
        if (r.err || size>(u64)(w.len - r.off)) {
            return w.len;
        }
        iz end = r.off + (iz)size;
        for (u64 n = id==10 ? readleb(&r) : 0; !r.err && n; n--) {
            u64 len = readleb(&r);
            if (r.err || len>(u64)(end - r.off)) {
                return w.len;
            }
            max    = (iz)len>max ? (iz)len : max;
            r.off += (iz)len;
        }
        r.off = end;
    }
    return r.err ? w.len : max;
}

static i32 bench(Os *os, Arena a, Str *args, i32 nargs)
{
    Output *o = newoutput(&a, os, 1);
    Output *e = newoutput(&a, os, 2);

    Config c = parseargs(e, args, nargs);
    if (!c.ok) {
        flush(e);
        return EXIT_USAGE;
    }

#ifdef SWASHM_TEST
    swashm_Test hooks = {};
    hooks.plain = c.plain;
    swashm_testset(&hooks);
#else
    if (c.plain) {
        print(e, "swashm-bench: --plain needs swashm-bench-test\n");
        flush(e);
        return EXIT_USAGE;
    }
#endif

    if (c.pin>=0 && !os_pin(os, c.pin)) {
        print(e, "swashm-bench: --pin: cannot pin to that processor\n");
        flush(e);
        return EXIT_USAGE;
    }

    Str wasm = os_read(os, &a, c.path);
    if (!wasm.data) {
        print(e, "swashm-bench: cannot read ");
        print(e, c.path);
        print(e, "\n");
        flush(e);
        return EXIT_USAGE;
    }

    // Arenas: perm and scratch by swashm_load's bounds (swashm.h), with
    // scratch by the largest body; then the store region from the rest,
    // at most 256 MiB, since the kernels need a few MiB of linear memory
    // and the exec 1.4 MiB. Checked before the arithmetic.
    iz body    = largestbody(wasm);
    iz perbyte = c.debug ? SWASHM_LOAD_PERM_PER_BYTE_DEBUG :
                           SWASHM_LOAD_PERM_PER_BYTE;
    iz scratchper = c.debug ? SWASHM_LOAD_SCRATCH_PER_BYTE_DEBUG :
                              SWASHM_LOAD_SCRATCH_PER_BYTE;
    if (wasm.len > (a.end - a.beg)/perbyte ||
            body > (a.end - a.beg)/scratchper) {
        os_oom();
    }
    iz    permcap = wasm.len*perbyte + SWASHM_LOAD_PERM_FIXED;
    byte *permmem = (byte *)allocbytes(&a, permcap);

    iz    scratchcap = body*scratchper + SWASHM_LOAD_SCRATCH_FIXED;
    scratchcap = scratchcap<a.end-a.beg ? scratchcap : a.end-a.beg;
    byte *scratchmem = (byte *)allocbytes(&a, scratchcap);

    iz    avail   = a.end - a.beg;
    iz    regcap  = avail<(iz)1<<28 ? avail : (iz)1<<28;
    regcap = c.region && c.region<regcap ? c.region : regcap;
    Arena region  = {};
    region.beg    = (byte *)allocbytes(&a, regcap);
    region.end    = region.beg + regcap;

    // Load repeatedly into the same perm, keeping the last module: for
    // about 20 ms, or exactly --loads times.
    swashm_Module *m     = 0;
    i64            loads = 0;
    i64            t0    = os_now(os);
    i64            tload = 0;
    do {
        swashm_Arena perm    = {permmem, permmem+permcap};
        swashm_Arena scratch = {scratchmem, scratchmem+scratchcap};
        swashm_LoadConfig conf = {};
        conf.flags = c.debug ? (unsigned)SWASHM_LOAD_DEBUG : 0u;
        swashm_Load  ld      = swashm_load(&perm, scratch, toswashm(wasm),
                                           &conf);
        tload = os_now(os) - t0;
        if (!ld.module) {
            print(e, "swashm-bench: load: ");
            print(e, fromswashm(swashm_statusname(ld.status)));
            print(e, " at offset ");
            print(e, (i64)ld.offset);
            print(e, ": ");
            print(e, fromswashm(ld.message));
            print(e, "\n");
            if (c.skipinternal && ld.status==SWASHM_MALFORMED) {
                print(e, "swashm-bench: skipped: the kernel needs a "
                         "feature this build does not decode yet\n");
                flush(e);
                return EXIT_SKIP;
            }
            flush(e);
            return EXIT_FAIL;
        }
        m = ld.module;
        loads++;
    } while (c.loads ? loads<c.loads : tload<20000000 && loads<10000);

    if (c.loadonly) {
        printload(o, &c, wasm, tload, loads);
        flush(o);
        return o->err ? EXIT_USAGE : EXIT_OK;
    }
    if (!checkimports(e, m) || !checkexport(e, m, c.func)) {
        flush(e);
        return EXIT_FAIL;
    }

    Rep best = {};
    for (i32 i = 0; i < c.reps; i++) {
        Rep r = onerep(os, e, &c, m, region);
        if (r.exit) {
            flush(e);
            return r.exit;
        }
        if (i && r.checksum!=best.checksum) {
            print(e, "swashm-bench: the checksum changed between runs\n");
            flush(e);
            return EXIT_FAIL;
        }
        if (!i || r.trun<best.trun) {
            best = r;
        }
    }

    printload(o, &c, wasm, tload, loads);
    print(o, "instance: ");
    printfixed(o, best.tinst, 1000000000);
    print(o, " s\nrun:      ");
    printsecs(o, best.trun);
    print(o, " s (best of ");
    print(o, (i64)c.reps);
    print(o, ")\nfuel:     ");
    print(o, best.fuel);
    print(o, "\nchecksum: ");
    print(o, (i64)best.checksum);
    print(o, "\n");
#ifdef SWASHM_TEST
    if (c.gcyoung) {
        print(o, "gc:       ");
        for (i32 i = 0; i < 4; i++) {
            if (i) {
                print(o, " ");
            }
            print(o, best.gc[i]);
        }
        print(o, " (collections minors overflows sbmax)\n");
    }
#endif
    flush(o);
    i32 status = o->err ? EXIT_USAGE : EXIT_OK;

    if (c.expect>=0 && (i64)best.checksum!=c.expect) {
        print(e, "swashm-bench: checksum ");
        print(e, (i64)best.checksum);
        print(e, ", expected ");
        print(e, c.expect);
        print(e, "\n");
        status = EXIT_FAIL;
    }
    flush(e);
    return status;
}


#if defined(_WIN32)
// Platform layer: Win32, through hand-declared kernel32 functions. The
// C runtime supplies main() and its ANSI argv; memory is one committed
// VirtualAlloc block, 1 GiB on 64-bit hosts and 256 MiB on 32-bit.

enum : i32 {
    FILE_ATTRIBUTE_NORMAL = 0x80,
    FILE_SHARE_ALL        = 7,
    FILE_TYPE_DISK        = 1,
    GENERIC_READ          = (i32)0x80000000,
    MEM_COMMIT            = 0x1000,
    MEM_RESERVE           = 0x2000,
    OPEN_EXISTING         = 3,
    PAGE_READWRITE        = 4,
};

enum : uz {
    INVALID_HANDLE_VALUE = (uz)-1,
};

#define W32(r, p) extern "C" __declspec(dllimport) r __stdcall p noexcept
W32(b32,    CloseHandle(uz));
W32(uz,     CreateFileA(char *, i32, i32, uz, i32, i32, uz));
W32(void,   ExitProcess[[noreturn]](i32));
W32(uz,     GetCurrentProcess());
W32(b32,    GetFileSizeEx(uz, i64 *));
W32(i32,    GetFileType(uz));
W32(uz,     GetStdHandle(i32));
W32(b32,    QueryPerformanceCounter(i64 *));
W32(b32,    QueryPerformanceFrequency(i64 *));
W32(b32,    ReadFile(uz, u8 *, i32, i32 *, uz));
W32(b32,    SetProcessAffinityMask(uz, uz));
W32(byte *, VirtualAlloc(uz, iz, i32, i32));
W32(b32,    WriteFile(uz, u8 *, i32, i32 *, uz));

struct Os {
    i64 freq;
};

static i32 chunk(iz len)            // bound a single ReadFile/WriteFile
{
    i32 max = 1<<21;
    return len<max ? (i32)len : max;
}

static b32 writeall(uz h, Str s)
{
    for (iz off = 0; off < s.len;) {
        i32 len = chunk(s.len - off);
        if (!WriteFile(h, s.data+off, len, &len, 0) || !len) {
            return 0;
        }
        off += len;
    }
    return 1;
}

static Str os_read(Os *, Arena *a, Str path)
{
    Arena tmp = *a;
    char *cpath = alloc<char>(&tmp, path.len+1);
    copybytes(cpath, path.data, path.len);
    uz h = CreateFileA(cpath, GENERIC_READ, FILE_SHARE_ALL, 0,
                       OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0);
    if (h == INVALID_HANDLE_VALUE) {
        return {};
    }
    i64 size = 0;
    if (GetFileType(h)!=FILE_TYPE_DISK || !GetFileSizeEx(h, &size)) {
        CloseHandle(h);
        return {};
    }
    if (size > a->end - a->beg) {
        os_oom();
    }
    Str r  = {};
    r.data = allocbytes(a, (iz)size);
    while (r.len < size) {
        i32 len = chunk((iz)size - r.len);
        if (!ReadFile(h, r.data+r.len, len, &len, 0) || !len) {
            CloseHandle(h);
            return {};
        }
        r.len += len;
    }
    CloseHandle(h);
    return r;
}

static b32 os_write(Os *, i32 fd, Str s)
{
    return writeall(GetStdHandle(-10 - fd), s);
}

static i64 os_now(Os *os)
{
    i64 t = 0;
    QueryPerformanceCounter(&t);
    // Split to avoid overflow: whole seconds, then the remainder.
    return t/os->freq*1000000000 + t%os->freq*1000000000/os->freq;
}

static b32 os_pin(Os *, i32 cpu)
{
    if (cpu >= (i32)sizeof(uz)*8) {
        return 0;
    }
    return SetProcessAffinityMask(GetCurrentProcess(), (uz)1<<cpu);
}

[[noreturn]] static void os_oom()
{
    writeall(GetStdHandle(-12), "swashm-bench: out of memory\n");
    ExitProcess(2);
}

int main(int argc, char **argv)
{
    iz    cap = sizeof(void *)==8 ? (iz)1<<30 : (iz)1<<28;
    byte *mem = VirtualAlloc(0, cap, MEM_COMMIT|MEM_RESERVE, PAGE_READWRITE);
    if (!mem) {
        writeall(GetStdHandle(-12), "swashm-bench: cannot reserve memory\n");
        return 2;
    }
    Arena a = {mem, mem+cap};

    Str *args = alloc<Str>(&a, argc);
    for (i32 i = 0; i < argc; i++) {
        args[i].data = (u8 *)argv[i];
        while (args[i].data[args[i].len]) args[i].len++;
    }

    Os os = {};
    QueryPerformanceFrequency(&os.freq);
    return bench(&os, a, args, argc);
}


#else
// Platform layer: POSIX (macOS, Linux). Memory is one lazily committed
// mmap block: 1 GiB on 64-bit hosts, 256 MiB on 32-bit.
#include <errno.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

struct Os {};

static Str os_read(Os *, Arena *a, Str path)
{
    Arena tmp = *a;
    char *cpath = alloc<char>(&tmp, path.len+1);
    copybytes(cpath, path.data, path.len);
    i32 fd = open(cpath, O_RDONLY);
    if (fd < 0) {
        return {};
    }
    struct stat st;
    if (fstat(fd, &st) || !S_ISREG(st.st_mode)) {
        close(fd);
        return {};
    }
    if (st.st_size > a->end - a->beg) {
        os_oom();
    }
    Str r  = {};
    r.data = allocbytes(a, (iz)st.st_size);
    while (r.len < st.st_size) {
        iz n = read(fd, r.data+r.len, (uz)(st.st_size - r.len));
        if (n<0 && errno==EINTR) {
            continue;
        } else if (n <= 0) {
            close(fd);
            return {};
        }
        r.len += n;
    }
    close(fd);
    return r;
}

static b32 writeall(i32 fd, Str s)
{
    for (iz off = 0; off < s.len;) {
        iz n = write(fd, s.data+off, (uz)(s.len-off));
        if (n < 0) {
            if (errno == EINTR) continue;
            return 0;
        }
        off += n;
    }
    return 1;
}

static b32 os_write(Os *, i32 fd, Str s)
{
    return writeall(fd, s);
}

static i64 os_now(Os *)
{
    struct timespec ts = {};
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts);
    return (i64)ts.tv_sec*1000000000 + ts.tv_nsec;
}

static b32 os_pin(Os *, i32)
{
    return 0;                       // Linux: run under taskset instead
}

[[noreturn]] static void os_oom()
{
    writeall(2, "swashm-bench: out of memory\n");
    _exit(2);
}

int main(int argc, char **argv)
{
    iz    cap = sizeof(void *)==8 ? (iz)1<<30 : (iz)1<<28;
    byte *mem = (byte *)mmap(0, (uz)cap, PROT_READ|PROT_WRITE,
                             MAP_PRIVATE|MAP_ANON, -1, 0);
    if (mem == MAP_FAILED) {
        writeall(2, "swashm-bench: cannot reserve memory\n");
        return 2;
    }
    Arena a = {mem, mem+cap};

    Str *args = alloc<Str>(&a, argc);
    for (i32 i = 0; i < argc; i++) {
        args[i].data = (u8 *)argv[i];
        while (args[i].data[args[i].len]) args[i].len++;
    }

    Os os;
    return bench(&os, a, args, argc);
}
#endif
