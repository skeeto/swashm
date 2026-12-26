// smith.cpp: valid Wasm 2.0 modules, and their fuel twins, from bytes (§9.5)
//
// smith(arena, bytes, config) turns any input into a module that
// validates under the 2.0 feature set, plus the 3.0 features that
// config.features allows, and into its instrumented twin. Each input
// byte is a choice, and an exhausted input chooses 0, which always means
// the smallest option: fewer items, a leaf instead of an expression, the
// end of a block. With config.features (SMITH_*, M6: tail calls and
// extended constants, and the peer; M7: multi-memory and memory64; M8:
// relaxed SIMD; M9: typed function references; M10: exceptions,
// smith_exn.cpp), the first choice is which of them the module may use,
// 0 for none, M6's in its low two bits, M7's in the next two, M8's in
// the fifth, M9's in the sixth, M10's in the seventh and M11's GC
// (smith_gc.cpp) in the eighth; a byte before it, when there is one
// (SMITH_LEADMORE), has smith's own later features: function types that
// name the GC types (smith_rec.cpp), code that the translator turns
// into little or nothing (smith_shape.cpp), and i32s that come from
// i64s with something in the upper half (smith_wrap.cpp). The next
// choice (the first without) is whether it may use SIMD
// (smith_simd.cpp). Without a feature, every later choice means what it
// meant before the feature, so a 0 byte in front of an older input gives
// that input's module: 2.0 generation is unchanged with config.features
// 0 (bigwasm, the 2.0 census), and in front of every regress input of
// the smith targets, one 0 byte for SIMD (M3) and one for 3.0 (M6),
// whose bits 2-3 M7 cleared where they were set, and bits 4-7 M8
// (SMITH_LEADBITS). The module:
//   - imports host functions from "host" (unless config.diff): trap,
//     yield, reenter, grow, charge, mix and refs, implemented by the host
//     side below on swashm.h; with tail calls and SMITH_PEER, Wasm
//     functions from "peer", the harness's peer instance; with M7,
//     memories from "host" too (smith_mem.cpp), which the harness makes;
//   - defines 1-10 functions, 0-3 tables, 0-1 memory, globals, element
//     and data segments of every mode, and maybe a start function; with
//     M7, up to four memories, i64 memories and tables among them, and
//     segments into any of them (smith_mem.cpp);
//   - builds every body on a type stack, so the module validates: typed
//     expressions, blocks of any block type, br, br_if, br_table,
//     return, calls direct and indirect, memory, table, bulk and
//     reference instructions (smith_core.cpp), and with SIMD, v128
//     values everywhere a type goes and every 2.0 SIMD instruction
//     (smith_simd.cpp), with relaxed SIMD its 20 instructions too (but
//     under config.diff only the 14 that alias 2.0's), with tail calls
//     return_call and
//     return_call_indirect (smith_tail.cpp), with M7 naming memories and
//     taking i64 addresses and table indexes (smith_mem.cpp), and with
//     M9 typed function references: (ref $t) and (ref func) values,
//     rec groups and declared subtypes, typed and non-null tables,
//     non-null locals, call_ref, return_call_ref, br_on_null,
//     br_on_non_null and ref.as_non_null (smith_refs.cpp), and with
//     M10 exceptions: tags defined and imported, throw, throw_ref,
//     try_table with every clause kind, exnref values everywhere a type
//     goes, exnref tables, and the exception hosts (smith_exn.cpp);
//   - with extended constants (EXTCONST), global initializers and
//     segment offsets of i32 and i64 add, sub and mul over constants
//     and global.get, global initializers of any type that read an
//     earlier immutable global, and element items that read one (never
//     with config.diff: wabt 1.0.42 reads only imported globals there);
//     each value is computed here, so offsets stay where they were;
//   - bounds every loop: a loop's back edges are br_ifs guarded by its
//     own counter local, which only the guard writes; a call budget
//     global ("budget", reset by the harness before each call) bounds
//     the call tree; with config.recurse instead, every function first
//     calls another, recursing until the stack runs out, and counts its
//     entries in "entries" (with tail calls, maybe through a table, the
//     peer, or to a host function that traps: smith_tail.cpp);
//   - with config.diff, for comparison with other engines: no imports,
//     every memory and table with a max (so growth limits agree), a
//     smaller call budget (so their stacks suffice), and the NaN of
//     every float operation whose NaN payload the specification leaves
//     open made canonical (so results and memory agree bit for bit),
//     per lane for SIMD (keeping a non-arithmetic NaN, which no engine
//     may produce there, as it is);
//   - with config.wasm3 too, for fuzz_diff against wasm3, around its
//     bugs: no br_if out of a block or if with more than one result
//     (when not taken, wasm3 loses the first value); no block, loop or
//     if of two or more params (given local.gets, wasm3 overwrites the
//     result of a block around it); the NaN of every f32 abs, neg,
//     copysign and select, and of every block, loop and if expression
//     of type f32, made canonical, and no statement block with an f32
//     result alone (wasm3 quiets a signaling NaN there); SIMD in half
//     the modules rather than three quarters, since wasm3 has none
//     (Smith.simd tells);
//   - exports everything: functions "f0".. (defined functions only),
//     globals "g0".., tables "t0"..; "mem" (with M7 "mem", "mem1"..);
//     "budget" or "entries".
// The twin is the same module plus one global, exported as "count",
// and one i32 local per function (and with MEMORY64 an i64 one). At
// the start of every region (§6.6)
// it adds the region's cost k to count:
//     global.set $count (i64.add (global.get $count) (i64.const k))
// where k counts the original non-free instructions of the region (the
// entry region also the locals zeroing, zcount/4, where zcount counts
// slots: two per v128 local) and n/4 for the n slots of values that a
// branch, a return, a tail call or the function's end carries
// (regioncosts), computed from the Wasm structure alone:
// regions end at if, br_if, br, br_table, return, unreachable, else and
// the tail calls, and start at function entry, after if, br_if and else,
// at a loop's start when some branch targets it, and after the end of a
// block or if when some branch targets it. Before each bulk
// operation and each grow, the twin adds the dynamic charge from the
// operand on the stack: n/32 for memory.fill, copy and init; n/4 for
// table.fill, copy and init; 2048 per page for memory.grow and n/4 for
// table.grow when the new size is within the limit (the declared max,
// the type's limit, and SMITH_MEMPAGES or SMITH_TABLEELEMS, which the
// harness configures), of any memory or table and either address type
// (smith_mem.cpp's putdyn64 for i64 operands). For a completed call, the
// change in count, plus the host's swashm_charge totals, equals the fuel
// the call consumed.
//
// The harness (below the generator) instantiates smith modules on
// swashm, with the host functions, the peer instance (smith_tail.cpp's
// peer module, instantiated first in the same store for a module that
// imports from "peer"; for the twin, the peer's twin, whose count
// twincount adds), a side exec for reentry, and helpers
// the fuzz targets share: calling every export with arguments from a
// stream, recording outcomes, hashing memories, globals and tables.
// Every result the harness gets checks against §2.2: never BADCALL, and
// resumable exactly for a stop in an exec's bottom activation (checktop
// at the top level, hostreenter for reentrant calls), also in a host
// function's throw (§11.7).
// The host functions check that nothing is above the i32s and f32s in
// the slots of their arguments (maybecollect), and leave something above
// those that they return, which swashm ignores.
//
// Built alone, smith writes modules for checking with other tools:
//   $ c++ -std=c++20 -DSMITH_MAIN -o smith fuzz/smith.cpp
//   $ ./smith [-t] [-r] [-d] [-3] [-x|...|-g] <input >module.wasm  one
//   $ ./smith [-r] [-d] [-3] [-x|...|-g] -n 5000 DIR  DIR/N.wasm, N.twin.wasm
//   $ ./smith [-r] [-d] [-3] [-x|...|-g] -c 8 1500  each SIMD opcode 8+ times
//   $ ./smith [-t] -p >peer.wasm                the peer, or its twin
//   $ flags="--disable-exceptions --disable-tail-call --disable-memory64"
//   $ flags="$flags --disable-multi-memory --disable-extended-const"
//   $ flags="$flags --disable-relaxed-simd"
//   $ for f in DIR/*.wasm; do wasm-validate $flags $f || echo $f; done
// where -t writes the twin, -r, -d and -3 select config.recurse,
// config.diff and config.wasm3, -x config.features SMITH_M6 (each module
// then validates with the two 3.0 flags left out: wabt enables tail
// calls and extended constants by default, and rejects only global.get
// of a defined global in an initializer, which config.diff avoids), -n
// makes N modules from pseudo-random inputs, and -c counts the SIMD
// opcodes in the same N modules (the smith-census tests), failing when
// any appears fewer than MIN times; with -x also the tail calls and the
// modules with extended constants (smith-census-m6). -y adds M7's
// features, SMITH_M7 (validate with --disable-memory64 and
// --disable-multi-memory left out too), and its census items
// (smith_mem.cpp's memcensus; smith-census-m7). -z adds M8's, relaxed
// SIMD (validate without --disable-relaxed-simd), whose opcodes the
// census then counts too (smith-census-m8). -w adds M9's too, SMITH_M9,
// whose modules wabt does not validate: check them with wasm-tools
// validate --features all instead, and its census items
// (smith-census-m9). -v adds M10's, SMITH_M10 (wasm-tools too), and
// smith_exn.cpp's census items (smith-census-m10), -u M11's, SMITH_M11,
// and smith_gc.cpp's (smith-census-m11), and -g SMITH_MORE's, and
// smith_rec.cpp's, smith_shape.cpp's and smith_wrap.cpp's
// (smith-census-more).
//
// The targets on smith's modules, each documented in its own header:
//   fuzz_run     plain, optimized and twin agree; fuel matches the twin
//   fuzz_resume  sliced fuel, yields and interrupts change nothing
//   fuzz_stack   exhaustion is deterministic, fuel to it exact
//   fuzz_oom     allocation failures and small arenas fail cleanly
//   fuzz_chaos   scribbled frame slots never break the sandbox
//   fuzz_diff    swashm, wasm3 and wabt's interpreter agree
//   fuzz_eh      exceptions: plain, optimized and sliced agree; the heap
//                keeps no more than the roots reach (M10)
//   fuzz_gc      GC: those, stressed, debug-loaded and more agree, and
//                the heap verifies (M11)
// Configure with -DSWASHM_FUZZ=ON (fuzz_diff's engines: SWASHM_FUZZ_WASM3
// with SWASHM_WASM3_INCLUDE and SWASHM_WASM3_LIB, SWASHM_FUZZ_WABT), then
// run a target on a corpus directory of its own:
//   $ cmake -B build/fuzz -DSWASHM_FUZZ=ON && cmake --build build/fuzz
//   $ mkdir -p corpus/fuzz_run
//   $ build/fuzz/fuzz/fuzz_run -max_len=8192 corpus/fuzz_run
// Seeds are any bytes, so an empty corpus is a fine start (fuzz_oom also
// takes the suites' .wasm files behind a leading odd byte). Without
// libFuzzer (GCC), fuzz/main_fuzz.cpp replays files and directories, and
// AFL++ drives the same binaries. With wabt in fuzz_diff, run under
// ASAN_OPTIONS=detect_container_overflow=0.
// Owner: M2 smith; SIMD (smith_simd.cpp), M3 smith; tail calls
// (smith_tail.cpp) and extended constants, M6 smith; multi-memory and
// memory64 (smith_mem.cpp), M7 smith; relaxed SIMD, M8 relaxed; typed
// function references (smith_refs.cpp), M9 tests; exceptions
// (smith_exn.cpp), M10 tests; GC (smith_gc.cpp), M11 tests; function
// types that name GC's (smith_rec.cpp), the shapes (smith_shape.cpp) and
// the wraps (smith_wrap.cpp), the review of 2026-12-23.
//
// This is free and unencumbered software released into the public domain.

using u8  = unsigned char;
using b32 = decltype(0);
using i32 = decltype(0);
using u32 = decltype(0u);
using i64 = decltype(0ll);
using u64 = decltype(0ull);
using iz  = decltype((u8 *)0 - (u8 *)0);
using uz  = decltype(sizeof(0));

#define countof(a)  (iz)(sizeof(a) / sizeof(*(a)))
#define affirm(c)   while (!(c)) __builtin_trap()

enum : u8 {
    T_I32       = 0x7f,
    T_I64       = 0x7e,
    T_F32       = 0x7d,
    T_F64       = 0x7c,
    T_V128      = 0x7b,
    T_FUNCREF   = 0x70,
    T_EXTERNREF = 0x6f,
    T_EXNREF    = 0x69,             // exnref (EXCEPTIONS, smith_exn.cpp)
    T_FUNCNN    = 0x40,             // (ref func), and with the index t
    T_REF       = 0x80,             //   below 64, T_REF | t (ref $t) and
    T_REFNULL   = 0xc0,             //   T_REFNULL | t (ref null $t), M9
    T_ANYREF    = 0x6e,             // GC (smith_gc.cpp): the abstract
    T_EQREF     = 0x6d,             //   types, nullable, by their codes,
    T_I31REF    = 0x6c,
    T_STRUCTREF = 0x6b,
    T_ARRAYREF  = 0x6a,
    T_NULLREF   = 0x71,             //   none as a heap type alone,
    T_GCREF     = 0x41,             //   T_GCREF + g (ref null $g) of the
    T_I8        = 0x78,             //   g-th GC type, and the packed
    T_I16       = 0x77,             //   storage types
    T_GCNN      = 0x49,             //   T_GCNN + g (ref $g), RECFUNCS
    T_NULLEXTERN = 0x72,            // the other bottom types, SHAPES
    T_NULLFUNC  = 0x73,             //   (smith_shape.cpp), and nullref,
    T_NULLEXN   = 0x74,             //   T_NULLREF, as a value type too
};

enum {
    MAXGC       = 8,                // GC types, with GC
    MAXGCFIELDS = 5,                //   and fields in a struct type
};

// A typed reference type (smith_refs.cpp)
static b32 istyped(u8 t)
{
    return t==T_FUNCNN || t>=T_REF;
}

// GC reference types (smith_gc.cpp): abstract, or (ref null $g), or
// with RECFUNCS (ref $g) (smith_rec.cpp)
static b32 isgcabstract(u8 t)
{
    return t>=T_ARRAYREF && t<=T_ANYREF;
}

static b32 isgcnn(u8 t)
{
    return t>=T_GCNN && t<T_GCNN+(i32)MAXGC;
}

static b32 isgcconcrete(u8 t)
{
    return (t>=T_GCREF && t<T_GCREF+(i32)MAXGC) || isgcnn(t);
}

static b32 isgc(u8 t)
{
    return isgcabstract(t) || isgcconcrete(t);
}

// A concrete one's GC type
static i32 gcidx(u8 t)
{
    return isgcnn(t) ? t - T_GCNN : t - T_GCREF;
}

// A bottom type (SHAPES): nullref, nullexternref, nullfuncref, nullexnref
static b32 isnulltype(u8 t)
{
    return t>=T_NULLREF && t<=T_NULLEXN;
}

// Whether a block of the one result t needs a type index: a reference to
// a concrete type or (ref func), whose encoding is no single byte
static b32 needsindex(u8 t)
{
    return istyped(t) || isgcconcrete(t);
}

// The GC group's first type index, as encode writes the type section:
// (ref null $g) is encoded through it
static i32 gcbase;

enum : i64 {
    SMITH_MEMPAGES   = 64,          // the harness's swashm_Config.mempages
    SMITH_TABLEELEMS = 4096,        //   and tableelems
    SMITH_BUDGET     = 512,         // function entries per call
    DIFF_BUDGET      = 48,          //   with config.diff
};

enum {
    MAXPARAMS  = 5,
    MAXRESULTS = 4,
    MAXTYPES   = 40,
    MAXFUNCS   = 10,                // defined functions
    MAXGLOBALS = 10,                // the module's own, before budget
    MAXTABLES  = 3,
    MAXELEMS   = 5,
    MAXELEMLEN = 8,
    MAXDATAS   = 4,
    MAXDATALEN = 32,
    MAXLOCALS  = 10,                // declared, besides the counters
    MAXLOOPS   = 3,                 // counted loops open at once
    MAXDEPTH   = 12,                // control frames
    MAXSTACK   = 256,
    MAXINS     = 4096,              // per function, pseudo-ops included
    MAXLABELS  = 1024,              // br_table entries per function
    MAXBUDGET  = 1200,              // instructions generated per function
    MAXOUT     = 1<<20,             // encoded module bytes
    MAXVPOOL   = 16*MAXINS,         // v128.const and shuffle bytes
};

// The type section's index of the i-th of Module.types: where encode puts
// it (smith_rec.cpp's settypeindex), or for bench/bigwasm.cpp, which
// writes types and renumbers them itself, i.
static i32 typeindexes[MAXTYPES];
static b32 hastypeindexes;

static i32 typeindex(i32 i)
{
    return hastypeindexes ? typeindexes[i] : i;
}

// Pseudo-ops in the instruction lists, and the 0xfd prefix.
enum {
    OP_MARK = -1,                   // a region may start here: a = mark id
    OP_DYN  = -2,                   // the twin's dynamic charge: a = DYN_*
    OP_SIMD = 0x10000,              // OP_SIMD + sub (smith_simd.cpp)
    OP_GCINIT = 0x1fb,              // Global.initop: a GC constant
};                                  //   expression (smith_gc.cpp)

// A GC constant expression's kind, the low byte of its code (gcinit)
enum { GI_NEW = 1, GI_I31 = 2 };

enum {
    DYN_BULK,                       // n/32, n on top
    DYN_TABLE,                      // n/4, n on top
    DYN_MEMGROW,                    // 2048 per page within k pages
    DYN_TABGROW,                    // n/4 within k elements of table b
    DYN_BULK64,                     // the four with an i64 n on top and
    DYN_TABLE64,                    //   an i64 size (MEMORY64); the grows'
    DYN_MEMGROW64,                  //   b is the memory or table, k the
    DYN_TABGROW64,                  //   limit (smith_mem.cpp's putdyn64)
};

// The 3.0 features smith may use (SmithConfig.features), with swashm.h's
// SWASHM_F_* values; PEER is smith's own: imports from the harness's
// peer instance, Wasm functions that tail call (smith_tail.cpp).
// MULTIMEMORY and MEMORY64 (M7) are smith_mem.cpp's, RELAXEDSIMD (M8)
// smith_simd.cpp's, FUNCREFS (M9) smith_refs.cpp's. The last ones are
// no features of Wasm's but of smith's own (SMITH_LEADMORE).
enum : u32 {
    SMITH_TAILCALL    = 1u<<3,
    SMITH_EXTCONST    = 1u<<4,
    SMITH_MULTIMEMORY = 1u<<5,
    SMITH_MEMORY64    = 1u<<6,
    SMITH_RELAXEDSIMD = 1u<<7,
    SMITH_FUNCREFS    = 1u<<8,
    SMITH_EXCEPTIONS  = 1u<<9,
    SMITH_GC          = 1u<<10,
    SMITH_PEER        = 1u<<16,
    SMITH_RECFUNCS    = 1u<<17,     // smith_rec.cpp, implies GC, FUNCREFS
    SMITH_SHAPES      = 1u<<18,     // smith_shape.cpp
    SMITH_WRAPS       = 1u<<19,     // smith_wrap.cpp
    SMITH_M6          = SMITH_TAILCALL | SMITH_EXTCONST | SMITH_PEER,
    SMITH_M7          = SMITH_MULTIMEMORY | SMITH_MEMORY64,
    SMITH_M8          = SMITH_RELAXEDSIMD,
    SMITH_M9          = SMITH_FUNCREFS,
    SMITH_M10         = SMITH_EXCEPTIONS,
    SMITH_M11         = SMITH_GC,
    SMITH_MORE        = SMITH_RECFUNCS | SMITH_SHAPES | SMITH_WRAPS,
};                                  //   SMITH_LEADMORE's

// The low bits of smith's 3.0 lead byte that mean anything (genmodule):
// M6's two, M7's two, M8's one, M9's one, M10's one (bit 6) and M11's
// one (bit 7), the whole byte. Later features have a byte before it: one
// of SMITH_LEADMORE to SMITH_LEADMORE + 7, which no input made before
// them starts with, has their bits in its low three (RECFUNCS, SHAPES,
// WRAPS), and then comes the lead byte proper, any value. So older inputs
// make the modules they made, and one of them behind SMITH_LEADMORE makes
// its own too. The low SMITH_MOREBITS of the three mean anything. While
// that was fewer, the others were reserved, and clear in fuzz/regress
// (corpusdigest -l), so that its inputs still made the same modules when
// a feature claimed one. Now the next feature needs another byte.
enum {
    SMITH_LEADBITS = 8,
    SMITH_LEADMORE = 0xf0,
    SMITH_MOREBITS = 3,
};

static b32 leadsmore(i32 k)
{
    return (k & ~7) == SMITH_LEADMORE;
}

enum {
    MAXCOPS = 15,                   // a constant expression's operations
    MAXMEMS = 4,                    // with M7, imported ones included
    MAXTAGS = 4,                    // with M10, imported ones included
    MAXSHAPES = 14,                 // smith_shape.cpp's census
    MAXWRAPS  = 21,                 // smith_wrap.cpp's
};


// Memory

struct Arena {
    u8 *beg;
    u8 *end;
};

// Zeroed allocation. smith bounds every size, so running out is a bug.
template<typename T>
static T *alloc(Arena *a, iz count = 1)
{
    iz size = (iz)sizeof(T);
    iz pad  = (iz)(-(uz)a->beg & (alignof(T) - 1));
    affirm(count>=0 && count<(a->end - a->beg - pad)/size);
    T *r = (T *)(a->beg + pad);
    a->beg += pad + count*size;
    __builtin_memset(r, 0, (uz)(count*size));
    return r;
}

struct Buf {
    u8 *data;
    iz  len;
    iz  cap;
};

static Buf newbuf(Arena *a, iz cap)
{
    Buf b  = {};
    b.data = alloc<u8>(a, cap);
    b.cap  = cap;
    return b;
}

static void putbyte(Buf *b, i64 c)
{
    affirm(b->len < b->cap);
    b->data[b->len++] = (u8)c;
}

static void putbytes(Buf *b, u8 *p, iz len)
{
    affirm(len <= b->cap - b->len);
    if (len) __builtin_memcpy(b->data+b->len, p, (uz)len);
    b->len += len;
}

static void putuleb(Buf *b, u64 v)
{
    do {
        u8 c = v & 0x7f;
        v >>= 7;
        putbyte(b, c | (v ? 0x80 : 0));
    } while (v);
}

static void putsleb(Buf *b, i64 v)
{
    for (;;) {
        u8  c = v & 0x7f;
        v >>= 7;                    // arithmetic
        if ((!v && !(c&0x40)) || (v==-1 && (c&0x40))) {
            putbyte(b, c);
            return;
        }
        putbyte(b, c | 0x80);
    }
}

// A name: the prefix, then the decimal index unless it is negative.
static void putname(Buf *b, char const *prefix, i32 index)
{
    u8  tmp[32];
    i32 len = 0;
    for (; prefix[len]; len++) {
        tmp[len] = (u8)prefix[len];
    }
    if (index >= 0) {
        u8  digits[12];
        i32 n = 0;
        do {
            digits[n++] = (u8)('0' + index%10);
        } while (index /= 10);
        while (n) {
            tmp[len++] = digits[--n];
        }
    }
    putuleb(b, (u64)len);
    putbytes(b, tmp, len);
}

// Append a section: id, size, contents.
static void putsection(Buf *out, i32 id, Buf *sec)
{
    putbyte(out, id);
    putuleb(out, (u64)sec->len);
    putbytes(out, sec->data, sec->len);
    sec->len = 0;
}


// Choices

struct Src {
    u8 *data;
    iz  len;
    iz  used;
};

// A choice in [0, n), n <= 65536, from one or two input bytes; 0 once
// the input is exhausted.
static i32 choose(Src *s, i32 n)
{
    if (n <= 1) {
        return 0;
    }
    u32 v = 0;
    for (i32 i = n>256 ? 2 : 1; i > 0; i--) {
        v = v<<8 | (s->used<s->len ? s->data[s->used++] : 0);
    }
    return (i32)(v % (u32)n);
}

// True with about pct percent probability; false once exhausted.
static b32 chance(Src *s, i32 pct)
{
    return choose(s, 100) >= 100-pct;
}

static u64 takebits(Src *s, i32 nbytes)
{
    u64 v = 0;
    for (i32 i = 0; i < nbytes; i++) {
        v = v<<8 | (u64)(s->used<s->len ? s->data[s->used++] : 0);
    }
    return v;
}


// The module model

struct Type {
    u8  p[MAXPARAMS];
    u8  r[MAXRESULTS];
    i32 np;
    i32 nr;
    i32 decl;                       // a block type's: 1 + the declared
};                                  //   type it names (RECFUNCS), or 0

// How a type is declared (FUNCREFS, smith_refs.cpp); all 0 for a plain
// func type, which is final and its own rec group.
struct Decl {
    i32 super;                      // 1 + the declared supertype, or 0
    b32 open;                       // sub without final
    i32 rec;                        // an explicit rec group: its size at
                                    //   its first type, -1 at the others
    i32 place;                      // PL_*: where in the type section
};

// A function type is written before the GC group, but with RECFUNCS some
// are in it, and those that name its types, or its function types, after
enum { PL_BEFORE, PL_GROUP, PL_AFTER };

struct Ins {
    i32 op;                         // a byte, 0xfc00|sub, or OP_*
    i32 a;
    i32 b;
    i32 mem;                        // a memarg's: 0 for memory 0 unnamed,
    i64 k;                          //   else 1 + the index it names (M7)
};

struct Func {
    i32  type;
    u8   locals[MAXLOCALS+MAXLOOPS+3];  // declared, then the counters,
    i32  nlocals;                       //   then diff's NaN scratch
    i32  nuser;                         // declared before the counters
    Ins *code;
    i32  len;
    i32 *labels;                    // br_table entries
    i32  nlabels;
    u8  *active;                    // per mark: a region starts there
    i32  nmarks;
    u8  *vpool;                     // v128.const and shuffle bytes
    i32  nvpool;
    b32  vscratch;                  // diff's v128 NaN scratch is used
    i32  live;                      // the code that may run: len, or
                                    //   the prologue's (config.recurse)
    i32  entry;                     // entrysets: 0 none, 1 zeros, 2 a
};                                  //   nonzero first too

// An extended constant expression (3.0): consts, global.get and the
// i32 and i64 add, sub and mul, in order; empty for the 2.0 forms.
struct Cop {
    i32 op;                         // 0x41, 0x42, 0x23 or the arithmetic
    i64 k;                          // the constant or the global
};

struct Cexpr {
    Cop ops[MAXCOPS];
    i32 n;
};

struct Global {
    u8    type;
    b32   mut;
    i32   initop;                   // 0x41-0x44, 0xd0 or 0xd2
    i64   initk;                    //   (an expression's value)
    u8    v128[16];                 // T_V128's v128.const
    Cexpr expr;                     // with EXTCONST, the encoded form
};

struct Table {
    u8  type;
    b32 hasmax;
    u32 min;
    u32 max;
    b32 addr64;                     // table64 (MEMORY64)
    i32 initf;                      // 1 + the defined function of its
};                                  //   initializer (FUNCREFS), or 0

// With M7, a memory (smith_mem.cpp); without, hasmem and the rest of
// Module's memory fields describe the one memory.
struct Mem {
    b32 addr64;                     // memory64
    b32 hasmax;
    u64 min;
    u64 max;
    b32 imported;                   // from "host" as "mem<name>", before
    i32 name;                       //   the defined ones; a name twice
};                                  //   imports one memory twice

enum { SEG_ACTIVE, SEG_PASSIVE, SEG_DECLARATIVE };

struct Elem {
    i32   mode;
    i32   table;
    u32   offset;
    u8    type;
    b32   exprs;                    // expressions rather than indexes
    i32   n;
    i32   items[MAXELEMLEN];        // function indexes, -1 for ref.null,
                                    //   -2-g for global.get g (EXTCONST)
    Cexpr off;                      // the offset's, with EXTCONST
    i64   gcitems[MAXELEMLEN];      // GC: gcinit's codes, 0 for null
};

struct Data {
    i32   mode;
    u64   offset;
    i32   len;
    u8    bytes[MAXDATALEN];
    Cexpr off;
    i32   memory;                   // active, with M7: the memory, and
    b32   named;                    //   whether flag 2 names it
};

struct SmithConfig {
    b32 diff;                       // for other engines (above)
    b32 recurse;                    // unbounded recursion, "entries"
    b32 wasm3;                      // around wasm3's bugs (above)
    u32 features;                   // SMITH_*: 3.0 allowed; 0 for 2.0
};

// The host functions a module may import from "host".
struct HostSpec {
    char const *name;
    u8          p[MAXPARAMS];
    i32         np;
    u8          r[MAXRESULTS];
    i32         nr;
};

enum { H_TRAP, H_YIELD, H_REENTER, H_GROW, H_CHARGE, H_MIX, H_REFS, NHOSTS };

static HostSpec hostspecs[NHOSTS] = {
    {"trap",    {T_I32},                     1, {},                       0},
    {"yield",   {},                          0, {},                       0},
    {"reenter", {T_I32},                     1, {T_I32},                  1},
    {"grow",    {T_I32},                     1, {T_I32},                  1},
    {"charge",  {T_I32},                     1, {},                       0},
    {"mix",     {T_I64, T_F64, T_F32, T_I32}, 4, {T_F64, T_I32, T_I64},    3},
    {"refs",    {T_EXTERNREF, T_FUNCREF},    2, {T_FUNCREF, T_EXTERNREF}, 2},
};

// With PEER, the Wasm functions a module may import from "peer", the
// harness's peer instance: smith_tail.cpp's peer module, by export name.
// genpeers picks among the first NPEERS; P_BOUNCE serves config.recurse
// alone, the prologue's way through the peer (smith_tail.cpp).
enum { P_COUNT, P_EVEN, P_IND, P_MEM, P_VALS, NPEERS, P_BOUNCE = NPEERS };

static HostSpec peerspecs[NPEERS+1] = {
    {"f0", {T_I32},                     1, {T_I32},                     1},
    {"f1", {T_I64},                     1, {T_I64},                     1},
    {"f3", {T_I32, T_I32},              2, {T_I32},                     1},
    {"f5", {T_I32, T_I32},              2, {T_I32},                     1},
    {"f6", {T_FUNCREF, T_EXTERNREF, T_V128, T_F64}, 4,
           {T_V128, T_EXTERNREF, T_FUNCREF, T_F64}, 4},
    {"f7", {T_FUNCREF},                 1, {},                          0},
};

// With EXCEPTIONS, the host functions on exceptions a module may import
// from "host" (smith_exn.cpp), after the peers in the catalog, so that
// the 2.0 hosts' choices stay as they were: throw (an exception of the
// harness's tag, "host" "tag" of type [i32], when the argument is odd),
// rethrow (swashm_throw of the word, null or not) and newexn (a new
// exception of that tag, made by the host).
enum { XH_THROW, XH_RETHROW, XH_NEWEXN, NXHOSTS };
enum { XHBASE = (i32)NHOSTS + NPEERS + 1 };

static HostSpec exnhostspecs[NXHOSTS] = {
    {"throw",   {T_I32},    1, {},         0},
    {"rethrow", {T_EXNREF}, 1, {},         0},
    {"newexn",  {T_I32},    1, {T_EXNREF}, 1},
};

// With RECFUNCS, host functions of the GC group's function types
// (smith_rec.cpp), after the exception hosts in the catalog: each returns
// its arguments, and may collect and yield first. A module imports them
// at any type of the group whose results are its parameters, so the
// spec's are none.
enum { NECHOS = 2 };
enum { EHBASE = (i32)XHBASE + NXHOSTS };

static HostSpec echospecs[NECHOS] = {
    {"echo0", {}, 0, {}, 0},
    {"echo1", {}, 0, {}, 0},
};

// Function imports (hosts, then peers), one more, with M7 up to MAXMEMS
// memory imports (smith_mem.cpp), and with M10 the exception hosts and
// up to MAXTAGS tag imports (smith_exn.cpp's gentags), and the echoes
enum {
    MAXIMPORTS = (i32)NHOSTS + NPEERS + 1 + MAXMEMS + NXHOSTS + MAXTAGS +
                 NECHOS,
};

// With config.recurse, the ways a prologue calls (smith_tail.cpp's
// altprologue): directly, through a table, through the peer, to a host
// function that traps, with FUNCREFS through call_ref, or with
// EXCEPTIONS a call that throws from a depth (smith_exn.cpp).
enum { PRO_DIRECT, PRO_INDIRECT, PRO_PEER, PRO_HOST, PRO_REF, PRO_THROW };

// An import's spec by its catalog index: the hosts, then the peers.
static HostSpec *importspec(i32 i)
{
    if (i >= EHBASE) {
        return echospecs + (i - EHBASE);
    } else if (i >= XHBASE) {
        return exnhostspecs + (i - XHBASE);
    }
    return i<NHOSTS ? hostspecs+i : peerspecs+(i - NHOSTS);
}

// Whether the catalog index is a peer's
static b32 ispeer(i32 i)
{
    return i>=NHOSTS && i<XHBASE;
}

// With EXCEPTIONS, a tag (smith_exn.cpp): its type, of no results, and
// how it comes: defined, or imported from "host" as "tag" (the
// harness's, of type [i32]) or "tag<k>" (one tag per name).
struct Tag {
    i32 type;
    i32 import;                     // -1 defined, 0 "tag", 1+k "tag<k>"
};

// With GC, a struct or array type (smith_gc.cpp): its fields' storage
// types (an array's element as its one field) and mutability, and its
// declaration, as Decl's.
struct GcType {
    b32 array;
    i32 nf;
    u8  f[MAXGCFIELDS];
    b32 mut[MAXGCFIELDS];
    i32 super;                      // 1 + the declared supertype, or 0
    b32 open;                       // sub without final
};

struct Module {
    SmithConfig cfg;
    b32         simd;               // v128 and SIMD instructions allowed
    u32         features;           // SMITH_*, the 3.0 ones allowed
    Type        types[MAXTYPES];
    Decl        decls[MAXTYPES];
    i32         ntypes;
    i32         ndecl;              // FUNCREFS: types declared up front
    i32         hosts[MAXIMPORTS];  // catalog index (importspec), in
    i32         hosttype[MAXIMPORTS];   // import order: hosts, then peers
    i32         nhosts;             // imports, peers included
    i32         pcallee[MAXFUNCS];  // config.recurse: the prologue's
    b32         ptail[MAXFUNCS];    //   callee (-1 for a host), whether
    i32         pkind[MAXFUNCS];    //   a tail call, and which way (PRO_*)
    Func        funcs[MAXFUNCS];
    i32         nfuncs;
    i32         ntyped;             // those whose type is chosen
    Global      globals[MAXGLOBALS+1];
    i32         nglobals;           // budget or entries included
    i32         nusergl;            // the module's own globals
    i32         special;            // budget or entries global index
    Table       tables[MAXTABLES];
    i32         ntables;
    b32         hasmem;
    b32         memhasmax;
    u32         memmin;
    u32         memmax;
    Mem         mems[MAXMEMS];      // with M7 (smith_mem.cpp): memory 0
    i32         nmems;              //   as above when hasmem, then more
    i32         nmemimp;            // the imported ones, first
    Elem        elems[MAXELEMS];
    i32         nelems;
    Data        datas[MAXDATAS];
    i32         ndatas;
    i32         start;              // function index, or -1
    Tag         tags[MAXTAGS];      // with EXCEPTIONS (smith_exn.cpp):
    i32         ntags;              //   the imported ones first
    i32         ntagimp;
    GcType      gctypes[MAXGC];     // with GC (smith_gc.cpp)
    i32         ngc;
    i32         fold;               //   1 + the reader function, or 0
    i32         recbase;            // with RECFUNCS (smith_rec.cpp): the
    i32         nrec;               //   first function type of the GC
    i32         nlater;             //   group, how many, then how many
                                    //   declared after it
    b32         recfirst;           // they come first in the group
    i32         shapes[MAXSHAPES];  // with SHAPES, how often each was made
    i32         wraps[MAXWRAPS];    // with WRAPS too
};

static b32 sametype(Type *a, Type *b)
{
    if (a->np!=b->np || a->nr!=b->nr) {
        return 0;
    }
    for (i32 i = 0; i < a->np; i++) {
        if (a->p[i] != b->p[i]) return 0;
    }
    for (i32 i = 0; i < a->nr; i++) {
        if (a->r[i] != b->r[i]) return 0;
    }
    return 1;
}

static b32 plaindecl(Decl *d)
{
    return !d->super && !d->open && !d->rec && d->place!=PL_GROUP;
}

static i32 placeof(Module *, Type *);   // smith_rec.cpp

// The index of the type, added if new, or -1 when the table is full.
// A type declared otherwise than plainly (FUNCREFS) is a type apart.
static i32 addtype(Module *m, Type t)
{
    for (i32 i = 0; i < m->ntypes; i++) {
        if (plaindecl(m->decls+i) && sametype(m->types+i, &t)) return i;
    }
    if (m->ntypes == MAXTYPES) {
        return -1;
    }
    t.decl = 0;
    m->types[m->ntypes]       = t;
    m->decls[m->ntypes].place = placeof(m, &t);
    return m->ntypes++;
}

static Type *functype(Module *m, i32 funcidx)
{
    if (funcidx < m->nhosts) {
        return m->types + m->hosttype[funcidx];
    }
    return m->types + m->funcs[funcidx - m->nhosts].type;
}

static i32 nallfuncs(Module *m)
{
    return m->nhosts + m->nfuncs;
}

static u8 refvaltype(Module *, Src *);  // smith_refs.cpp
static u8 gcvaltype(Module *, Src *);   // smith_gc.cpp
static u8 recvaltype(Module *, Src *);  // smith_rec.cpp
static u8 nulltype(Module *, Src *);    // smith_shape.cpp

// Numbers twice as likely as references, and v128 when SIMD is allowed,
// as often as a number (its 236 opcodes share the one type); without
// SIMD, the same choice as before. With FUNCREFS, first whether to
// make it a typed reference instead, and with GC first whether to make
// it an abstract GC type. With RECFUNCS, before all of those, whether to
// name one of the GC types, once they exist, and with SHAPES before that
// whether to make it a bottom type.
static u8 valtype(Module *m, Src *s)
{
    if ((m->features & SMITH_SHAPES) && chance(s, 8)) {
        u8 t = nulltype(m, s);
        if (t) {
            return t;
        }
    }
    if ((m->features & SMITH_RECFUNCS) && m->nrec && chance(s, 12)) {
        return recvaltype(m, s);
    }
    if ((m->features & SMITH_GC) && chance(s, 12)) {
        return gcvaltype(m, s);
    }
    if ((m->features & SMITH_EXCEPTIONS) && chance(s, 8)) {
        return T_EXNREF;
    }
    if ((m->features & SMITH_FUNCREFS) && chance(s, 20)) {
        return refvaltype(m, s);
    }
    static u8 types[] = {
        T_I32, T_I64, T_F32, T_F64, T_FUNCREF, T_EXTERNREF,
        T_I32, T_I64, T_F32, T_F64, T_V128, T_V128,
    };
    return types[choose(s, countof(types) - 2*!m->simd)];
}

// The slots a local of type t takes in a frame.
static i32 slots(u8 t)
{
    return t==T_V128 ? 2 : 1;
}

static b32 isref(u8 t)
{
    return t==T_FUNCREF || t==T_EXTERNREF || t==T_EXNREF || istyped(t) ||
           isgc(t) || isnulltype(t);
}

static u64 memcap(Module *m)
{
    u64 max = m->memhasmax ? m->memmax : 65536;
    return max<(u64)SMITH_MEMPAGES ? max : (u64)SMITH_MEMPAGES;
}

static u64 tablecap(Table *t)
{
    u64 max = t->hasmax ? t->max : 0xffffffffu;
    return max<(u64)SMITH_TABLEELEMS ? max : (u64)SMITH_TABLEELEMS;
}

static void addimport(Module *m, i32 catalog)
{
    HostSpec *h = importspec(catalog);
    Type      t = {};
    t.np = h->np;
    t.nr = h->nr;
    __builtin_memcpy(t.p, h->p, sizeof(t.p));
    __builtin_memcpy(t.r, h->r, sizeof(t.r));
    m->hosts[m->nhosts]    = catalog;
    m->hosttype[m->nhosts] = addtype(m, t);
    m->nhosts++;
}

#include "smith_core.cpp"
#include "smith_simd.cpp"
#include "smith_tail.cpp"
#include "smith_mem.cpp"
#include "smith_refs.cpp"
#include "smith_exn.cpp"
#include "smith_gc.cpp"
#include "smith_rec.cpp"
#include "smith_shape.cpp"
#include "smith_wrap.cpp"


// Extended constant expressions (EXTCONST)

static i64 wrapto(u8 t, i64 v)
{
    return t==T_I32 ? (i64)(i32)(u32)v : v;
}

static void putcop(Cexpr *e, i32 op, i64 k)
{
    affirm(e->n < MAXCOPS);
    e->ops[e->n].op = op;
    e->ops[e->n].k  = k;
    e->n++;
}

// Whether global j is one an expression of type t may read: immutable,
// of the type, and before lim. With config.diff none is: wabt 1.0.42
// lets initializers read only imported globals, and smith has none.
static b32 readable(Module *m, i32 j, u8 t, i32 lim)
{
    Global *gl = m->globals + j;
    return !m->cfg.diff && j<lim && j<m->nusergl && !gl->mut && gl->type==t;
}

static i32 pickreadable(Module *m, Src *s, u8 t, i32 lim)
{
    i32 n = 0;
    for (i32 j = 0; j < m->nusergl; j++) {
        n += readable(m, j, t, lim);
    }
    if (!n) {
        return -1;
    }
    i32 k = choose(s, n);
    for (i32 j = 0; j < m->nusergl; j++) {
        if (readable(m, j, t, lim) && !k--) return j;
    }
    return -1;
}

// Append a random i32 or i64 expression of at most 2^(d+1)-1 operations,
// reading globals before lim; return its value, wrapped as it evaluates.
static i64 gencexpr(Module *m, Src *s, Cexpr *e, u8 t, i32 lim, i32 d)
{
    static i32 ops[2][3] = {{0x6a, 0x6b, 0x6c}, {0x7c, 0x7d, 0x7e}};
    if (d<=0 || chance(s, 35)) {
        i32 j = chance(s, 40) ? pickreadable(m, s, t, lim) : -1;
        if (j >= 0) {
            putcop(e, 0x23, j);
            return m->globals[j].initk;
        }
        i64 k = 0;
        switch (choose(s, 3)) {
        case 0:  k = choose(s, 256);                            break;
        case 1:  k = (i64)takebits(s, 4);                       break;
        default: k = (i64)takebits(s, t==T_I32 ? 4 : 8);
        }
        k = wrapto(t, k);
        putcop(e, t==T_I32 ? 0x41 : 0x42, k);
        return k;
    }
    i32 which = choose(s, 3);
    u64 a     = (u64)gencexpr(m, s, e, t, lim, d-1);
    u64 b     = (u64)gencexpr(m, s, e, t, lim, d-1);
    putcop(e, ops[t==T_I64][which], 0);
    switch (which) {
    case 0:  return wrapto(t, (i64)(a + b));
    case 1:  return wrapto(t, (i64)(a - b));
    }
    return wrapto(t, (i64)(a * b));
}

// A segment offset of the given value and type, i32 or (MEMORY64) i64:
// an expression over every immutable global, then the difference added.
static void genoffset(Module *m, Src *s, Cexpr *e, u8 t, u64 offset)
{
    i64 v = gencexpr(m, s, e, t, m->nusergl, 1 + choose(s, 2));
    putcop(e, t==T_I32 ? 0x41 : 0x42, wrapto(t, (i64)(offset - (u64)v)));
    putcop(e, t==T_I32 ? 0x6a : 0x7c, 0);
}

// With EXTCONST, maybe replace global i's initializer: an expression
// for i32 and i64, else a global.get of an earlier global of its type,
// whose value it takes.
static void genextinit(Module *m, Src *s, i32 i)
{
    Global *g = m->globals + i;
    if (!(m->features & SMITH_EXTCONST) || !chance(s, 40)) {
        return;
    }
    if (g->type==T_I32 || g->type==T_I64) {
        g->initop = g->type==T_I32 ? 0x41 : 0x42;
        g->initk  = gencexpr(m, s, &g->expr, g->type, i, 1 + choose(s, 3));
        return;
    }
    i32 j = pickreadable(m, s, g->type, i);
    if (j >= 0) {
        Global *src = m->globals + j;
        g->initop = src->initop;
        g->initk  = src->initk;
        __builtin_memcpy(g->v128, src->v128, 16);
        putcop(&g->expr, 0x23, j);
    }
}

static void putcexpr(Buf *b, Cexpr *e)
{
    for (i32 i = 0; i < e->n; i++) {
        Cop *c = e->ops + i;
        putbyte(b, c->op);
        switch (c->op) {
        case 0x41: putsleb(b, (i32)c->k);  break;
        case 0x42: putsleb(b, c->k);       break;
        case 0x23: putuleb(b, (u64)c->k);  break;
        }
    }
    putbyte(b, 0x0b);
}


// Module generation

static Type randtype(Module *m, Src *s, i32 maxp, i32 maxr)
{
    Type t = {};
    t.np = choose(s, maxp+1);
    for (i32 i = 0; i < t.np; i++) {
        t.p[i] = valtype(m, s);
    }
    t.nr = choose(s, maxr+1);
    for (i32 i = 0; i < t.nr; i++) {
        t.r[i] = valtype(m, s);
    }
    return t;
}

static void genconstinit(Src *s, Module *m, Global *g)
{
    if (istyped(g->type)) {
        genrefinit(s, m, g);
        return;
    } else if (isgc(g->type)) {
        gcglobalinit(m, s, g);      // smith_gc.cpp
        return;
    }
    switch (g->type) {
    case T_I32: g->initop = 0x41; g->initk = (i32)takebits(s, 4);  break;
    case T_I64: g->initop = 0x42; g->initk = (i64)takebits(s, 8);  break;
    case T_F32: g->initop = 0x43; g->initk = (i64)takebits(s, 4);  break;
    case T_F64: g->initop = 0x44; g->initk = (i64)takebits(s, 8);  break;
    case T_V128: genvbytes(s, g->v128);                            break;
    case T_FUNCREF:
        if (chance(s, 50)) {
            g->initop = 0xd2;
            g->initk  = choose(s, nallfuncs(m));
            break;
        }
        g->initop = 0xd0;
        g->initk  = T_FUNCREF;
        break;
    default:
        g->initop = 0xd0;
        g->initk  = g->type;
    }
}

static void genmodule(Module *m, Src *s, Arena *a)
{
    if (m->cfg.features) {
        // The first choice with any 3.0 feature configured: which the
        // module may use, 0 for none, so that a 0 byte in front of an
        // older input gives that input's module. Its low two bits pick
        // M6's, the next two M7's, the next M8's, the next M9's and the
        // next M10's, so that without M7 to M10 configured the byte
        // means what it meant before them; and the top bit M11's
        // (SMITH_LEADBITS). A GC module imports nothing from the peer,
        // whose module loads without SWASHM_F_GC: a store takes modules
        // of one kind (§11.8).
        static u32 sets[] = {
            0, SMITH_TAILCALL, SMITH_EXTCONST,
            SMITH_TAILCALL|SMITH_EXTCONST,
            SMITH_MULTIMEMORY, SMITH_MULTIMEMORY|SMITH_TAILCALL,
            SMITH_MULTIMEMORY|SMITH_EXTCONST,
            SMITH_MULTIMEMORY|SMITH_TAILCALL|SMITH_EXTCONST,
            SMITH_MEMORY64, SMITH_MEMORY64|SMITH_TAILCALL,
            SMITH_MEMORY64|SMITH_EXTCONST,
            SMITH_MEMORY64|SMITH_TAILCALL|SMITH_EXTCONST,
            SMITH_M7, SMITH_M7|SMITH_TAILCALL, SMITH_M7|SMITH_EXTCONST,
            SMITH_M7|SMITH_TAILCALL|SMITH_EXTCONST,
        };
        static_assert(16*countof(sets) == 1<<SMITH_LEADBITS);
        i32 k    = choose(s, 1<<SMITH_LEADBITS);
        i32 more = 0;
        if (leadsmore(k)) {
            more = k & 7;
            k    = choose(s, 1<<SMITH_LEADBITS);
        }
        m->features  = sets[k % countof(sets)];
        m->features |= k & countof(sets)   ? (u32)SMITH_M8 : 0;
        m->features |= k & 2*countof(sets) ? (u32)SMITH_M9 : 0;
        m->features |= k & 4*countof(sets) ? (u32)SMITH_M10 : 0;
        m->features |= k & 8*countof(sets) ? (u32)SMITH_M11 : 0;
        if (m->features & SMITH_TAILCALL) {
            m->features |= SMITH_PEER;
        }
        if ((more & 1) && (m->cfg.features & SMITH_RECFUNCS)) {
            m->features |= SMITH_RECFUNCS | SMITH_GC | SMITH_FUNCREFS;
        }
        m->features |= more&2 ? (u32)SMITH_SHAPES : 0;
        m->features |= more&4 ? (u32)SMITH_WRAPS : 0;
        m->features &= m->cfg.features;
        if (m->features & SMITH_M11) {
            m->features &= ~(u32)SMITH_PEER;
        }
    }
    m->simd = chance(s, m->cfg.wasm3 ? 50 : 75);
    genrectypes(m, s);              // with FUNCREFS, types up front
    if (m->features & SMITH_EXCEPTIONS) {
        gentags(m, s);              // smith_exn.cpp
    }
    if (m->features & SMITH_GC) {
        genrecbase(m, s);           // smith_rec.cpp, with RECFUNCS, whose
        gengctypes(m, s);           //   types the fields may name;
        genrecfuncs(m, s);          //   smith_gc.cpp
    }

    if (!m->cfg.diff) {
        for (i32 i = 0; i < NHOSTS; i++) {
            if (chance(s, 45)) {
                addimport(m, i);
            }
        }
        if (m->features & SMITH_PEER) {
            genpeers(m, s);
        }
        if (m->features & SMITH_EXCEPTIONS) {
            genexnhosts(m, s);      // smith_exn.cpp
        }
        genechos(m, s);             // with RECFUNCS, smith_rec.cpp
    }

    m->hasmem = !chance(s, 10);
    if (m->hasmem) {
        m->memmin    = chance(s, 10) ? 0 : 1 + (u32)choose(s, 3);
        m->memhasmax = m->cfg.diff || chance(s, 50);
        m->memmax    = m->memmin + (u32)choose(s, 5);
    }
    genmems(m, s);                  // with M7, more of them, and imports

    m->ntables = choose(s, MAXTABLES+1);
    for (i32 i = 0; i < m->ntables; i++) {
        Table *t  = m->tables + i;
        t->type   = chance(s, 30) ? T_EXTERNREF : T_FUNCREF;
        if (t->type==T_EXTERNREF && (m->features & SMITH_EXCEPTIONS) &&
            chance(s, 50)) {
            t->type = T_EXNREF;     // smith_exn.cpp
        }
        t->type   = gctabletype(m, s, t->type);     // smith_gc.cpp
        t->min    = (u32)choose(s, 17);
        t->hasmax = m->cfg.diff || chance(s, 50);
        t->max    = t->min + (u32)choose(s, 9);
        if (m->cfg.diff && !t->max) {
            t->max = 1;             // wasm3 reads a max of 0 as none
        }
    }
    gentable64(m, s);               // with MEMORY64, some are table64

    m->nfuncs = 1 + choose(s, MAXFUNCS - !!(m->features & SMITH_GC));
    for (i32 i = 0; i < m->nfuncs; i++) {
        i32 type = pickrec(m, s);   // with RECFUNCS, maybe of the group
        if (type < 0) {
            type = pickdecl(m, s);  // with FUNCREFS, maybe a declared one
        }
        if (type < 0) {
            Type t = randtype(m, s, MAXPARAMS, MAXRESULTS);
            t = shapetype(m, s, t); // with SHAPES, smith_shape.cpp
            if (m->features & SMITH_TAILCALL) {
                t = tailtype(m, s, t, i);
            }
            t = wraptype(m, s, t, i);   // with WRAPS, smith_wrap.cpp
            type = addtype(m, t);
        }
        m->funcs[i].type = type<0 ? 0 : type;
        m->ntyped = i + 1;
    }
    retypetables(m, s);             // with FUNCREFS, typed tables

    m->nusergl = choose(s, MAXGLOBALS+1);
    b32 sum = m->nrec || (m->features & (SMITH_SHAPES|SMITH_WRAPS));
    m->nusergl += sum && !m->nusergl;
    for (i32 i = 0; i < m->nusergl; i++) {
        Global *g = m->globals + i;
        g->type = valtype(m, s);
        g->mut  = chance(s, 60);
        if (sum && !i) {            // genrecread's sum (smith_rec.cpp)
            g->type = T_I64;
            g->mut  = 1;
        }
        genconstinit(s, m, g);
        genextinit(m, s, i);
    }
    m->special = m->nusergl;
    m->globals[m->special].type   = T_I32;
    m->globals[m->special].mut    = 1;
    m->globals[m->special].initop = 0x41;
    m->globals[m->special].initk  = m->cfg.recurse ? 0
                                  : m->cfg.diff ? (i64)DIFF_BUDGET
                                  : (i64)SMITH_BUDGET;
    m->nglobals = m->nusergl + 1;

    m->nelems = choose(s, MAXELEMS+1);
    for (i32 i = 0; i < m->nelems; i++) {
        Elem *e = m->elems + i;
        e->mode = choose(s, 3);
        if (e->mode==SEG_ACTIVE && !m->ntables) {
            e->mode = SEG_PASSIVE;
        }
        if (e->mode == SEG_ACTIVE) {
            e->table = choose(s, m->ntables);
            e->type  = m->tables[e->table].type;
        } else {
            e->type  = chance(s, 30) ? T_EXTERNREF : T_FUNCREF;
            if (e->type==T_EXTERNREF && (m->features & SMITH_EXCEPTIONS) &&
                chance(s, 50)) {
                e->type = T_EXNREF;
            }
            e->type = gctabletype(m, s, e->type);
        }
        b32 nulls = e->type==T_EXTERNREF || e->type==T_EXNREF;
        e->exprs = nulls || chance(s, 40);
        e->n     = choose(s, MAXELEMLEN+1);
        if (e->mode == SEG_ACTIVE) {
            u32 min = m->tables[e->table].min;
            e->n      = (u32)e->n<=min ? e->n : (i32)min;
            e->offset = (u32)choose(s, (i32)(min - (u32)e->n) + 1);
            if ((m->features & SMITH_EXTCONST) && chance(s, 50)) {
                genoffset(m, s, &e->off, tableat(m, e->table), e->offset);
            }
        }
        for (i32 k = 0; k < e->n; k++) {
            b32 null = nulls || (e->exprs && chance(s, 25));
            e->items[k] = null ? -1 : choose(s, nallfuncs(m));
            if (e->exprs && (m->features & SMITH_EXTCONST) && chance(s, 20)) {
                i32 j = pickreadable(m, s, e->type, m->nusergl);
                e->items[k] = j<0 ? e->items[k] : -2 - j;
            }
        }
        if (isgc(e->type)) {
            gcelemitems(m, s, e);   // smith_gc.cpp
        }
    }

    fixelems(m, s);                 // into typed tables (FUNCREFS)

    // With M7, genmdatas below instead
    m->ndatas = m->hasmem && !(m->features & SMITH_M7) ?
                choose(s, MAXDATAS+1) : 0;
    for (i32 i = 0; i < m->ndatas; i++) {
        Data *d  = m->datas + i;
        d->mode  = chance(s, 50) ? SEG_PASSIVE : SEG_ACTIVE;
        d->len   = choose(s, MAXDATALEN+1);
        for (i32 k = 0; k < d->len; k++) {
            d->bytes[k] = (u8)takebits(s, 1);
        }
        if (d->mode == SEG_ACTIVE) {
            i64 room = (i64)m->memmin*65536;
            d->len    = d->len<=room ? d->len : (i32)room;
            room     -= d->len;
            d->offset = (u32)choose(s, (i32)(room<65535 ? room : 65535) + 1);
            if ((m->features & SMITH_EXTCONST) && chance(s, 50)) {
                genoffset(m, s, &d->off, T_I32, d->offset);
            }
        }
    }
    genmdatas(m, s);

    m->start = -1;
    if (chance(s, 20)) {
        i32 i = choose(s, m->nfuncs);
        Type *t = m->types + m->funcs[i].type;
        if (!t->np && !t->nr) {
            m->start = m->nhosts + i;
        }
    }

    for (i32 i = 0; i < m->nfuncs; i++) {
        Func *f = m->funcs + i;
        i32 nuser = choose(s, MAXLOCALS+1);
        for (i32 k = 0; k < nuser; k++) {
            u8 t = gclocaltype(m, s, valtype(m, s));
            t = shapelocal(m, s, t, k ? f->locals[k-1] : (u8)0);
            f->locals[k] = wraplocal(m, s, t);
        }
        for (i32 k = 0; k < MAXLOOPS; k++) {
            f->locals[nuser+k] = T_I32;
        }
        f->nuser   = nuser;
        f->nlocals = nuser + MAXLOOPS;
        if (m->cfg.diff) {
            f->locals[f->nlocals++] = T_F32;
            f->locals[f->nlocals++] = T_F64;
        }
        f->code    = alloc<Ins>(a, MAXINS);
        f->labels  = alloc<i32>(a, MAXLABELS);
        f->active  = alloc<u8>(a, MAXINS);
        f->vpool   = m->simd ? alloc<u8>(a, MAXVPOOL) : 0;
        genfunc(m, s, i);
        if (f->vscratch) {
            f->locals[f->nlocals++] = T_V128;   // after diff's f32, f64
        }
    }
    if (m->features & SMITH_GC) {
        genfold(m, a);              // smith_gc.cpp, the reader
    }
}


// Encoding

// Limits: flags bit 0 for a max, bit 2 for 64-bit addresses (M7).
static void putlimits(Buf *b, i32 flags, u64 min, u64 max)
{
    putbyte(b, flags);
    putuleb(b, min);
    if (flags & 1) putuleb(b, max);
}

static void putblocktype(Buf *b, i64 k)
{
    putsleb(b, k<0 ? k : typeindex((i32)k));
}

static void putconst(Buf *b, i32 op, i64 k)
{
    putbyte(b, op);
    switch (op) {
    case 0x41: putsleb(b, (i32)k);  break;
    case 0x42: putsleb(b, k);       break;
    case 0x43:
        for (i32 i = 0; i < 4; i++) putbyte(b, (u64)k >> (8*i) & 0xff);
        break;
    case 0x44:
        for (i32 i = 0; i < 8; i++) putbyte(b, (u64)k >> (8*i) & 0xff);
        break;
    }
}

// Encode one instruction, pseudo-ops excluded.
static void putins(Buf *b, Func *f, Ins *in)
{
    i32 op = in->op;
    if (op >= OP_SIMD) {
        putsimd(b, f, in);
        return;
    } else if (op>=0xfb00 && op<0xfc00) {
        putgc(b, in);               // smith_gc.cpp
        return;
    } else if (op >= 0xfc00) {
        i32 sub = op - 0xfc00;
        putbyte(b, 0xfc);
        putuleb(b, (u64)sub);
        switch (sub) {      // a memory index is 0 but with M7
        case  8: putuleb(b, (u32)in->a); putuleb(b, (u32)in->b); break;
        case  9: putuleb(b, (u32)in->a);                     break;
        case 10: putuleb(b, (u32)in->a); putuleb(b, (u32)in->b); break;
        case 11: putuleb(b, (u32)in->a);                     break;
        case 12: putuleb(b, (u32)in->a); putuleb(b, (u32)in->b); break;
        case 13: putuleb(b, (u32)in->a);                     break;
        case 14: putuleb(b, (u32)in->a); putuleb(b, (u32)in->b); break;
        case 15: case 16: case 17: putuleb(b, (u32)in->a);   break;
        }
        return;
    }
    switch (op) {
    case 0x02: case 0x03: case 0x04:
        putbyte(b, op);
        putblocktype(b, in->k);
        return;
    case 0x0c: case 0x0d: case 0x10: case 0x12: case 0x20: case 0x21:
    case 0x22: case 0x23: case 0x24: case 0x25: case 0x26: case 0xd2:
    case 0xd5: case 0xd6:           // FUNCREFS
        putbyte(b, op);
        putuleb(b, (u32)in->a);
        return;
    case 0x14: case 0x15:           // likewise, a type
        putbyte(b, op);
        putuleb(b, (u32)typeindex(in->a));
        return;
    case 0x0e:
        putbyte(b, op);
        putuleb(b, (u32)in->a);
        for (i32 i = 0; i <= in->a; i++) {
            putuleb(b, (u32)f->labels[in->k + i]);
        }
        return;
    case 0x11: case 0x13:
        putbyte(b, op);
        putuleb(b, (u32)typeindex(in->a));
        putuleb(b, (u32)in->b);
        return;
    case 0x1c:
        putbyte(b, op);
        putbyte(b, 1);
        putvaltype(b, (u8)in->a);
        return;
    case 0x08:                      // throw (EXCEPTIONS)
        putbyte(b, op);
        putuleb(b, (u32)in->a);
        return;
    case 0x1f:                      // try_table (smith_exn.cpp)
        puttrytable(b, f, in);
        return;
    case 0x3f: case 0x40:
        putbyte(b, op);
        putuleb(b, (u32)in->a);     // the memory, 0 but with M7
        return;
    case 0x41: case 0x42: case 0x43: case 0x44:
        putconst(b, op, in->k);
        return;
    case 0xd0:
        putbyte(b, op);
        putheaptype(b, (u8)in->a);
        return;
    }
    if (op>=0x28 && op<=0x3e) {
        putbyte(b, op);
        putmemarg(b, in);
        return;
    }
    putbyte(b, op);
}

// Whether the instruction costs fuel: every one but block, loop, else,
// end, try_table (which emits no IR, §11.7) and the pseudo-ops (§6.6).
static b32 nonfree(i32 op)
{
    return op>=0 && op!=0x02 && op!=0x03 && op!=0x05 && op!=0x0b &&
           op!=0x1f;
}

// Whether the instruction ends a region (§6.6): with FUNCREFS also
// return_call_ref, br_on_null and br_on_non_null (§11.6), with
// EXCEPTIONS throw and throw_ref (§11.7), and with GC br_on_cast and
// br_on_cast_fail (§11.8). A catch clause's landing starts one after
// its label's end, as a branch's does.
static b32 endsregion(i32 op)
{
    switch (op) {
    case 0x00: case 0x04: case 0x05: case 0x0c: case 0x0d: case 0x0e:
    case 0x0f: case 0x12: case 0x13: case 0x15: case 0xd5: case 0xd6:
    case 0x08: case 0x0a: case 0xfb18: case 0xfb19:
        return 1;
    }
    return 0;
}

static i32 seqslots(u8 *t, i32 n)
{
    i32 r = 0;
    for (i32 i = 0; i < n; i++) {
        r += slots(t[i]);
    }
    return r;
}

// The slots that the label of a block, loop, if or try_table takes
static i32 labelslots(Module *m, Ins *in)
{
    if (in->k >= 0) {
        Type *t = m->types + in->k;
        return in->op==0x03 ? seqslots(t->p, t->np) : seqslots(t->r, t->nr);
    } else if (in->op==0x03 || in->k==-64) {
        return 0;
    }
    return slots((u8)(in->k + 0x80));
}

// The cost of the region starting at each active mark: its non-free
// instructions up to the end of the region or the next active mark, and
// a unit for every 4 slots of the values that each carries: to a
// branch's label, taken or not; a function's results, at a return or at
// its end; a tail call's parameters or results, whichever are more.
static i64 *regioncosts(Module *m, Func *f, Arena *a)
{
    i64  *cost = alloc<i64>(a, f->nmarks + 1);
    i32   open = -1;
    Type *ft   = m->types + f->type;
    i32   ctl[MAXDEPTH+1];                  // the slots each label takes
    i32   nctl = 0;
    ctl[nctl++] = seqslots(ft->r, ft->nr);
    for (i32 i = 0; i < f->len; i++) {
        Ins  *in    = f->code + i;
        i32   moved = 0;
        Type *t     = 0;
        switch (in->op) {
        case OP_MARK:
            if (f->active[in->a]) {
                open = in->a;
            }
            break;
        case 0x02: case 0x03: case 0x04: case 0x1f:
            affirm(nctl < countof(ctl));
            ctl[nctl++] = labelslots(m, in);
            break;
        case 0x0b:
            moved = --nctl ? 0 : ctl[0];
            break;
        case 0x0c: case 0x0d: case 0xd5: case 0xd6: case 0xfb18: case 0xfb19:
            moved = ctl[nctl-1-in->a];
            break;
        case 0x0e:
            moved = ctl[nctl-1-f->labels[in->k+in->a]];
            break;
        case 0x0f:
            moved = ctl[0];
            break;
        case 0x12: case 0x13: case 0x15:
            t     = in->op==0x12 ? functype(m, in->a) : m->types + in->a;
            moved = seqslots(t->p, t->np);
            if (moved < seqslots(t->r, t->nr)) {
                moved = seqslots(t->r, t->nr);
            }
            break;
        }
        if (open >= 0) {
            cost[open] += nonfree(in->op) + moved/4;
        }
        if (nonfree(in->op) && endsregion(in->op)) {
            open = -1;
        }
    }
    affirm(!nctl);
    return cost;
}

static void putcount(Buf *b, i32 count, i64 k)
{
    putbyte(b, 0x23);  putuleb(b, (u32)count);
    putconst(b, 0x42, k);
    putbyte(b, 0x7c);                           // i64.add
    putbyte(b, 0x24);  putuleb(b, (u32)count);
}

// The twin's code for a dynamic charge, with n on top of the stack and
// the temporary local tmp: count += charge(n), leaving n in place.
static void putdyn(Buf *b, Ins *in, i32 count, i32 tmp)
{
    putbyte(b, 0x21);  putuleb(b, (u32)tmp);    // local.set tmp
    putbyte(b, 0x23);  putuleb(b, (u32)count);
    putbyte(b, 0x20);  putuleb(b, (u32)tmp);
    putbyte(b, 0xad);                           // i64.extend_i32_u
    switch (in->a) {
    case DYN_BULK:
        putconst(b, 0x42, 5);
        putbyte(b, 0x88);                       // i64.shr_u
        break;
    case DYN_TABLE:
        putconst(b, 0x42, 2);
        putbyte(b, 0x88);
        break;
    case DYN_MEMGROW:
    case DYN_TABGROW:
        if (in->a == DYN_MEMGROW) {
            putconst(b, 0x42, 11);
            putbyte(b, 0x86);                   // i64.shl: 2048 per page
            putconst(b, 0x42, 0);
            putbyte(b, 0x3f);  putuleb(b, (u32)in->b);  // memory.size
        } else {
            putconst(b, 0x42, 2);
            putbyte(b, 0x88);
            putconst(b, 0x42, 0);
            putbyte(b, 0xfc);  putuleb(b, 16);  putuleb(b, (u32)in->b);
        }
        putbyte(b, 0xad);
        putbyte(b, 0x20);  putuleb(b, (u32)tmp);
        putbyte(b, 0xad);
        putbyte(b, 0x7c);                       // size + n
        putconst(b, 0x42, in->k);
        putbyte(b, 0x58);                       // i64.le_u
        putbyte(b, 0x1b);                       // select
        break;
    }
    putbyte(b, 0x7c);
    putbyte(b, 0x24);  putuleb(b, (u32)count);
    putbyte(b, 0x20);  putuleb(b, (u32)tmp);
}

static void putbody(Buf *out, Module *m, Func *f, b32 twin, Arena scratch)
{
    Buf body = newbuf(&scratch, MAXOUT/2);

    // Locals, in runs of one type; the twin's temporaries last: an i32,
    // and with MEMORY64 an i64, for the dynamic charges
    b32 wide = twin && (m->features & SMITH_MEMORY64);
    i32 runs = 0;
    for (i32 i = 0; i < f->nlocals; i++) {
        runs += !i || f->locals[i]!=f->locals[i-1];
    }
    putuleb(&body, (u64)(runs + (twin ? 1 : 0) + wide));
    for (i32 i = 0; i < f->nlocals;) {
        i32 n = 1;
        for (; i+n<f->nlocals && f->locals[i+n]==f->locals[i]; n++) {}
        putuleb(&body, (u64)n);
        putvaltype(&body, f->locals[i]);
        i += n;
    }
    Type *t     = m->types + f->type;
    i32   tmp   = t->np + f->nlocals;
    i32   count = m->nglobals;
    if (twin) {
        putuleb(&body, 1);
        putbyte(&body, T_I32);
    }
    if (wide) {
        putuleb(&body, 1);          // the i64 one, after the i32
        putbyte(&body, T_I64);
    }

    i32 zcount = 0;
    for (i32 i = 0; i < f->nlocals; i++) {
        zcount += slots(f->locals[i]);
    }
    i64 *cost = twin ? regioncosts(m, f, &scratch) : 0;
    for (i32 i = 0; i < f->len; i++) {
        Ins *in = f->code + i;
        if (in->op == OP_MARK) {
            if (twin && f->active[in->a]) {
                i64 k = cost[in->a];
                if (!in->a) {
                    k += zcount / 4;            // locals zeroing, at entry
                }
                putcount(&body, count, k);
            }
        } else if (in->op == OP_DYN) {
            if (twin && in->a>=DYN_BULK64) {
                putdyn64(&body, in, count, tmp + 1);
            } else if (twin) {
                putdyn(&body, in, count, tmp);
            }
        } else {
            if (twin && (in->op==0x08 || in->op==0x0a)) {
                putcount(&body, count+1, 1);    // "throws" (EXCEPTIONS)
            }
            putins(&body, f, in);
        }
    }
    putuleb(out, (u64)body.len);
    putbytes(out, body.data, body.len);
}

static void putinit(Buf *b, i32 op, i64 k)
{
    if (op == 0xd0) {
        putbyte(b, 0xd0);
        putheaptype(b, (u8)k);
    } else if (op == 0xd2) {
        putbyte(b, 0xd2);
        putuleb(b, (u64)k);
    } else {
        putconst(b, op, k);
    }
    putbyte(b, 0x0b);
}

// The entries of the type section for m's function types in one place,
// a rec group each, explicit or of one type (FUNCREFS), or in the GC
// group none of its own
static void putfunctypes(Buf *b, Module *m, i32 place)
{
    for (i32 i = 0; i < m->ntypes; i++) {
        Type *t = m->types + i;
        Decl *e = m->decls + i;
        if (e->place != place) {
            continue;
        }
        if (e->rec > 0) {
            putbyte(b, 0x4e);
            putuleb(b, (u64)e->rec);
        }
        if (e->super || e->open) {
            putbyte(b, e->open ? 0x50 : 0x4f);
            putuleb(b, e->super ? 1 : 0);
            if (e->super) putuleb(b, (u64)typeindex(e->super-1));
        }
        putbyte(b, 0x60);
        putuleb(b, (u64)t->np);
        for (i32 k = 0; k < t->np; k++) putvaltype(b, t->p[k]);
        putuleb(b, (u64)t->nr);
        for (i32 k = 0; k < t->nr; k++) putvaltype(b, t->r[k]);
    }
}

static iz encode(u8 *dst, Module *m, b32 twin, Arena scratch)
{
    Buf out = {dst, 0, MAXOUT};
    Buf sec = newbuf(&scratch, MAXOUT);
    static u8 header[] = {0, 'a', 's', 'm', 1, 0, 0, 0};
    putbytes(&out, header, countof(header));

    // One entry per rec group: those before GC's, GC's (smith_gc.cpp),
    // and those after it (smith_rec.cpp)
    i32 ngroups = m->ngc > 0;
    for (i32 i = 0; i < m->ntypes; i++) {
        ngroups += m->decls[i].rec>=0 && m->decls[i].place!=PL_GROUP;
    }
    settypeindex(m);
    putuleb(&sec, (u64)ngroups);
    putfunctypes(&sec, m, PL_BEFORE);
    if (m->ngc) {
        putbyte(&sec, 0x4e);
        putuleb(&sec, (u64)(m->ngc + m->nrec));
        if (m->recfirst) putfunctypes(&sec, m, PL_GROUP);
        putgctypes(&sec, m);
        if (!m->recfirst) putfunctypes(&sec, m, PL_GROUP);
    }
    putfunctypes(&sec, m, PL_AFTER);
    putsection(&out, 1, &sec);

    if (m->nhosts || m->nmemimp || m->ntagimp) {
        putuleb(&sec, (u64)(m->nhosts + m->nmemimp + m->ntagimp));
        for (i32 i = 0; i < m->nhosts; i++) {
            putname(&sec, ispeer(m->hosts[i]) ? "peer" : "host", -1);
            putname(&sec, importspec(m->hosts[i])->name, -1);
            putbyte(&sec, 0);
            putuleb(&sec, (u64)typeindex(m->hosttype[i]));
        }
        putmemimports(&sec, m);
        puttagimports(&sec, m);     // smith_exn.cpp
        putsection(&out, 2, &sec);
    }

    putuleb(&sec, (u64)m->nfuncs);
    for (i32 i = 0; i < m->nfuncs; i++) {
        putuleb(&sec, (u64)typeindex(m->funcs[i].type));
    }
    putsection(&out, 3, &sec);

    if (m->ntables) {
        putuleb(&sec, (u64)m->ntables);
        for (i32 i = 0; i < m->ntables; i++) {
            Table *t = m->tables + i;
            if (t->initf) {
                putbyte(&sec, 0x40);  // with an initializer (FUNCREFS)
                putbyte(&sec, 0x00);
            }
            putvaltype(&sec, t->type);
            putlimits(&sec, t->hasmax | t->addr64<<2, t->min, t->max);
            if (t->initf) {
                putinit(&sec, 0xd2, m->nhosts + t->initf - 1);
            }
        }
        putsection(&out, 4, &sec);
    }

    if (m->features & SMITH_M7) {
        if (putmemsec(&sec, m)) {
            putsection(&out, 5, &sec);
        }
    } else if (m->hasmem) {
        putuleb(&sec, 1);
        putlimits(&sec, m->memhasmax, m->memmin, m->memmax);
        putsection(&out, 5, &sec);
    }
    if (m->features & SMITH_EXCEPTIONS) {
        puttags(m, &out);           // id 13, smith_exn.cpp
    }

    b32 throws = twin && m->ntags;  // the twin's "throws" (EXCEPTIONS)
    putuleb(&sec, (u64)(m->nglobals + (twin ? 1 : 0) + throws));
    for (i32 i = 0; i < m->nglobals; i++) {
        Global *g = m->globals + i;
        putvaltype(&sec, g->type);
        putbyte(&sec, g->mut ? 1 : 0);
        if (g->expr.n) {
            putcexpr(&sec, &g->expr);
        } else if (g->type == T_V128) {
            putvinit(&sec, g->v128);
        } else if (g->initop == OP_GCINIT) {
            putgcinit(&sec, m, g->type, g->initk);
        } else {
            putinit(&sec, g->initop, g->initk);
        }
    }
    for (i32 i = 0; i < twin+throws; i++) {
        putbyte(&sec, T_I64);
        putbyte(&sec, 1);
        putinit(&sec, 0x42, 0);
    }
    putsection(&out, 6, &sec);

    i32 nmems    = m->features&SMITH_M7 ? m->nmems : m->hasmem;
    i32 nexports = m->nfuncs + m->nglobals + m->ntables + nmems + twin +
                   throws + m->ntags;
    putuleb(&sec, (u64)nexports);
    for (i32 i = 0; i < m->nfuncs; i++) {
        putname(&sec, "f", i);
        putbyte(&sec, 0);
        putuleb(&sec, (u64)(m->nhosts + i));
    }
    for (i32 i = 0; i < m->nglobals; i++) {
        if (i == m->special) {
            putname(&sec, m->cfg.recurse ? "entries" : "budget", -1);
        } else {
            putname(&sec, "g", i);
        }
        putbyte(&sec, 3);
        putuleb(&sec, (u64)i);
    }
    for (i32 i = 0; i < m->ntables; i++) {
        putname(&sec, "t", i);
        putbyte(&sec, 1);
        putuleb(&sec, (u64)i);
    }
    for (i32 i = 0; i < nmems; i++) {
        putname(&sec, "mem", i ? i : -1);       // "mem", "mem1", ...
        putbyte(&sec, 2);
        putuleb(&sec, (u64)i);
    }
    if (twin) {
        putname(&sec, "count", -1);
        putbyte(&sec, 3);
        putuleb(&sec, (u64)m->nglobals);
    }
    if (throws) {
        putname(&sec, "throws", -1);
        putbyte(&sec, 3);
        putuleb(&sec, (u64)m->nglobals + 1);
    }
    puttagexports(&sec, m);         // smith_exn.cpp
    putsection(&out, 7, &sec);

    if (m->start >= 0) {
        putuleb(&sec, (u64)m->start);
        putsection(&out, 8, &sec);
    }

    if (m->nelems) {
        putuleb(&sec, (u64)m->nelems);
        for (i32 i = 0; i < m->nelems; i++) {
            Elem *e = m->elems + i;
            // flags: bit 0 passive or declarative, bit 1 explicit table
            // (active) or declarative, bit 2 expressions
            // (table 0 is implicit only for funcref)
            b32 named = e->table || e->type!=T_FUNCREF;
            i32 flags     = e->exprs ? 4 : 0;
            switch (e->mode) {
            case SEG_ACTIVE:      flags |= named ? 2 : 0;  break;
            case SEG_PASSIVE:     flags |= 1;                 break;
            case SEG_DECLARATIVE: flags |= 3;                 break;
            }
            putbyte(&sec, flags);
            if (e->mode == SEG_ACTIVE) {
                if (named) putuleb(&sec, (u64)e->table);
                if (e->off.n) {
                    putcexpr(&sec, &e->off);
                } else {
                    u8 t = tableat(m, e->table);
                    putinit(&sec, t==T_I32 ? 0x41 : 0x42, e->offset);
                }
            }
            if (e->mode!=SEG_ACTIVE || named) {
                if (e->exprs) {
                    putvaltype(&sec, e->type);
                } else {
                    putbyte(&sec, 0);               // elemkind 0
                }
            }
            putuleb(&sec, (u64)e->n);
            for (i32 k = 0; k < e->n; k++) {
                if (isgc(e->type)) {
                    putgcinit(&sec, m, e->type, e->gcitems[k]);
                } else if (!e->exprs) {
                    putuleb(&sec, (u64)e->items[k]);
                } else if (e->items[k] < -1) {
                    putbyte(&sec, 0x23);
                    putuleb(&sec, (u64)(-2 - e->items[k]));
                    putbyte(&sec, 0x0b);
                } else if (e->items[k] < 0) {
                    putinit(&sec, 0xd0, e->type);
                } else {
                    putinit(&sec, 0xd2, e->items[k]);
                }
            }
        }
        putsection(&out, 9, &sec);
    }

    if (m->ndatas) {
        putuleb(&sec, (u64)m->ndatas);
        putsection(&out, 12, &sec);
    }

    putuleb(&sec, (u64)m->nfuncs);
    for (i32 i = 0; i < m->nfuncs; i++) {
        putbody(&sec, m, m->funcs+i, twin, scratch);
    }
    putsection(&out, 10, &sec);

    if (m->ndatas) {
        putuleb(&sec, (u64)m->ndatas);
        for (i32 i = 0; i < m->ndatas; i++) {
            Data *d = m->datas + i;
            putbyte(&sec, d->mode==SEG_PASSIVE ? 1 : d->named ? 2 : 0);
            if (d->named) {
                putuleb(&sec, (u64)d->memory);
            }
            if (d->off.n) {
                putcexpr(&sec, &d->off);
            } else if (d->mode != SEG_PASSIVE) {
                u8 t = dataat(m, d);
                putinit(&sec, t==T_I32 ? 0x41 : 0x42, (i64)d->offset);
            }
            putuleb(&sec, (u64)d->len);
            putbytes(&sec, d->bytes, d->len);
        }
        putsection(&out, 11, &sec);
    }
    return out.len;
}


// The interface

struct Smith {
    u8 *wasm;
    iz  len;
    u8 *twin;
    iz  twinlen;
    iz  used;                       // input bytes consumed
    b32 simd;                       // the module uses v128 or SIMD
    u32 features;                   // SMITH_*: the 3.0 ones it uses
    u32 tailonly;                   // config.recurse: see tailonly()
    u32 refops;                     // FUNCREFS: see liverefops()
    u32 exnops;                     // EXCEPTIONS: see liveexnops()
    i32 fold;                       // GC: the reader, a defined
};                                  //   function's index, or -1

// The 3.0 features the module uses: SMITH_TAILCALL for any tail call,
// SMITH_EXTCONST for any extended constant expression, SMITH_PEER for
// any import from the peer, M7's (usesmems), and SMITH_RELAXEDSIMD for
// any relaxed SIMD instruction.
static u32 usesfeatures(Module *m)
{
    u32 r = usesmems(m);
    for (i32 i = 0; i < m->nhosts; i++) {
        r |= ispeer(m->hosts[i]) ? (u32)SMITH_PEER : 0;
    }
    r |= m->ntags ? (u32)SMITH_EXCEPTIONS : 0;  // a tag needs the feature
    for (i32 i = 0; i < m->nfuncs; i++) {
        Func *f = m->funcs + i;
        for (i32 k = 0; k < f->len; k++) {
            i32 op = f->code[k].op;
            r |= op==0x12 || op==0x13 ? (u32)SMITH_TAILCALL : 0;
            r |= op>=OP_SIMD+256 ? (u32)SMITH_RELAXEDSIMD : 0;
        }
    }
    for (i32 i = 0; i < m->nglobals; i++) {
        r |= m->globals[i].expr.n ? (u32)SMITH_EXTCONST : 0;
    }
    for (i32 i = 0; i < m->nelems; i++) {
        Elem *e = m->elems + i;
        r |= e->off.n ? (u32)SMITH_EXTCONST : 0;
        for (i32 k = 0; k < e->n; k++) {
            r |= e->items[k]<-1 ? (u32)SMITH_EXTCONST : 0;
        }
    }
    for (i32 i = 0; i < m->ndatas; i++) {
        r |= m->datas[i].off.n ? (u32)SMITH_EXTCONST : 0;
    }
    r |= usesrefs(m) ? (u32)SMITH_FUNCREFS : 0;
    r |= usesgc(m) ? (u32)SMITH_GC : 0;
    r |= m->nrec ? (u32)SMITH_RECFUNCS : 0;
    for (i32 i = 0; i < MAXSHAPES; i++) {
        r |= m->shapes[i] ? (u32)SMITH_SHAPES : 0;
    }
    for (i32 i = 0; i < MAXWRAPS; i++) {
        r |= m->wraps[i] ? (u32)SMITH_WRAPS : 0;
    }
    return r;
}

// The input bytes that chose the 3.0 features (genmodule), one, or two
// with SMITH_LEADMORE, or 0 and none: the harness's streams skip them
// (newstream).
[[maybe_unused]]
static u8 *smithlead;
[[maybe_unused]]
static iz  smithnlead;

// The bits of the byte before the lead byte that the latest smith call's
// target has the features for: the mutator's, below
[[maybe_unused]]
static i32 smithmore;

// How many of them lead an input for a target configured with any
[[maybe_unused]]
static iz leadbytes(u8 *data, iz len)
{
    iz n = len && leadsmore(data[0]) ? 2 : 1;
    return n<len ? n : len;
}

// The arena needs about 5 MiB per call; results live there.
static Smith smith(Arena *a, u8 *data, iz len, SmithConfig cfg)
{
    Smith   r = {};
    Src     s = {data, len, 0};
    Module *m = alloc<Module>(a);
    m->cfg = cfg;
    genmodule(m, &s, a);
    smithlead  = cfg.features && len ? data : 0;
    smithnlead = smithlead ? leadbytes(data, len) : 0;
    static_assert(SMITH_SHAPES == 2*SMITH_RECFUNCS);
    static_assert(SMITH_WRAPS == 4*SMITH_RECFUNCS);
    smithmore  = (i32)((cfg.features & SMITH_MORE) / SMITH_RECFUNCS);
    r.used     = s.used;
    r.simd     = usessimd(m);
    r.features = usesfeatures(m);
    r.tailonly = tailonly(m);
    r.refops   = liverefops(m);
    r.exnops   = liveexnops(m);
    r.fold     = m->fold - 1;
    r.wasm     = alloc<u8>(a, MAXOUT);
    r.len      = encode(r.wasm, m, 0, *a);
    r.twin     = alloc<u8>(a, MAXOUT);
    r.twinlen  = encode(r.twin, m, 1, *a);
    return r;
}


#ifdef SWASHM_H
// The harness: smith modules on swashm, for the fuzz targets. Included
// when swashm.h was, along with libc's stdio.h, stdlib.h and string.h.

enum : i64 {
    REGION    = 48<<20,             // store region bytes
    CALLFUEL  = 1<<20,              // fuel per export call
    SIDEFUEL  = 1<<20,              // the side exec's fuel per call
    TWINSCALE = 8,                  // the twin's fuel, relative
    MAXCALLS  = 16,                 // export calls per input
    MAXEXPORTS = MAXFUNCS + MAXGLOBALS + MAXTABLES + 4 + MAXMEMS-1 +
                 MAXTAGS + 1,       // M7: mem1, mem2, mem3; M10: the
                                    //   tags and the twin's "throws"
};

static char const *fuzzname    = "smith";
static i32         budgetvalue = SMITH_BUDGET;     // the reset value

[[maybe_unused]]
static void check(b32 ok, char const *what)
{
    if (!ok) {
        fprintf(stderr, "%s: %s\n", fuzzname, what);
        __builtin_trap();
    }
}

[[maybe_unused]]
static b32 samestr(swashm_Str a, char const *s)
{
    iz len = (iz)strlen(s);
    return a.len==len && (!len || !memcmp(a.data, s, (uz)len));
}

// Whether each i32 and f32 of the types has zeros in the upper half of its
// slot, as swashm.h says of a host function's arguments and of what
// swashm_callraw returns
[[maybe_unused]]
static b32 cleanslots(swashm_Type const *types, i32 n, u64 *slots)
{
    for (i32 i = 0, k = 0; i < n; i++) {
        if ((types[i]==SWASHM_I32 || types[i]==SWASHM_F32) && slots[k]>>32) {
            return 0;
        }
        k += types[i]==SWASHM_V128 ? 2 : 1;
    }
    return 1;
}

[[maybe_unused]]
static u64 mix64(u64 h, u64 v)
{
    h ^= v;
    h *= 1111111111111111111u;
    return h ^ h>>31;
}

// The harness's own choices: the input smith left over, then a PRNG
// seeded from all of the input but smith's 3.0 choice (smithlead, when
// the latest smith call made one) and the first byte besides, smith's
// SIMD choice in most targets, so that an input from before SIMD or
// 3.0, behind 0 bytes, makes the same choices as it did then, and so
// does one behind SMITH_LEADMORE.
struct Stream {
    u8 *data;
    iz  len;
    u64 rng;
};

[[maybe_unused]]
static Stream newstream(u8 *data, iz len, iz used)
{
    Stream s     = {};
    b32    first = 1;
    s.rng = 0x100;
    for (iz i = 0; i < len; i++) {
        if (data+i>=smithlead && data+i<smithlead+smithnlead) {
            continue;
        } else if (first) {
            first = 0;
            continue;
        }
        s.rng = mix64(s.rng, data[i]);
    }
    s.data = data + used;
    s.len  = len - used;
    return s;
}

// libFuzzer's mutator for the targets with any of SMITH_MORE: its own,
// but one time in eight it then sets which of them the input asks for,
// with SMITH_LEADMORE's byte put before it if it has none. Left to
// chance, they were in 1% of what a campaign from an empty corpus kept,
// and a 32nd is all that a random first byte gives them. With a mutator
// like this libFuzzer drops its length control, under which inputs of
// such a campaign stayed at 8 bytes for tens of thousands of runs. The
// other targets keep it.
#if defined(SWASHM_LIBFUZZER) && defined(SMITH_MUTATOR)
extern "C" uz LLVMFuzzerMutate(u8 *data, uz len, uz max);

extern "C" uz LLVMFuzzerCustomMutator(u8 *data, uz len, uz max, unsigned seed)
{
    len = LLVMFuzzerMutate(data, len, max);
    if (!smithmore || !len || seed%8) {
        return len;
    }
    i32 bits = (i32)(seed>>8) & smithmore;
    if (!leadsmore(data[0])) {
        if (len == max) {
            return len;
        }
        memmove(data+1, data, len);
        len++;
    }
    data[0] = (u8)(SMITH_LEADMORE | (bits ? bits : smithmore));
    return len;
}
#endif

[[maybe_unused]]
static u64 drawbits(Stream *s, i32 nbytes)
{
    u64 v = 0;
    for (i32 i = 0; i < nbytes; i++) {
        u8 b = 0;
        if (s->len) {
            b = *s->data++;
            s->len--;
        } else {
            s->rng = s->rng*0x3243f6a8885a308d + 1111111111111111111u;
            b = (u8)(s->rng >> 56);
        }
        v = v<<8 | b;
    }
    return v;
}

[[maybe_unused]]
static i32 below(Stream *s, i32 n)
{
    return n<=1 ? 0 : (i32)(drawbits(s, n>256 ? 2 : 1) % (u32)n);
}


// Host functions

// M13: a GC cage hook's state (swashm_Config.gcalloc; cagehook below):
// one reservation at a time from buf, reserved once per process, whose
// uncommitted bytes hold CAGEFILL (and under ASan are poisoned), so a
// touch below the committed part shows at the next commit or release.
struct Cage {
    u8 *buf;                        // CAGEBYTES, mapped on first use
    u8 *block;                      // the live reservation, or 0
    iz  len;                        //   its bytes (max)
    iz  committed;                  //   from its end
    iz  limit;                      // refuse commits past this, 0 none
    b32 refuse;                     // refuse the reservation
    i32 reserves, releases;
};

// M13: a module's array type for swashm_newarray, and an array the host
// made, kept rooted for the harness to check (fuzz_gc's hostarrays)
struct ArrayType {
    swashm_Type     type;           // swashm_storetype's, non-null
    swashm_TypeInfo info;           // swashm_moduletype's
    i32             gc;             // smith's GC index: the reader's
};

struct HostArray {
    i32 root;                       // swashm_root's
    i32 type;                       // into Host.atypes
    i64 len;
    u64 seed;                       // its elements' pattern, if mutable
};

enum { HOSTKEPT = 4 };              // host arrays kept rooted per run
enum { NDROPSIZES = 8 };            // dropexns's

struct Host {
    swashm_Store *store;
    swashm_Tag   *tag;              // "host" "tag", [i32], once imported
    i64           throws;           // host functions that threw (M10)
    swashm_Exec *main;
    swashm_Exec *side;              // reentry target unless sameexec
    b32          sameexec;
    b32          yields;            // yield stops at depth 0
    i32          depth;             // reentrant calls in progress
    i64          charged;           // fuel the host charged
    i64          sidefuel;          // fuel the side exec consumed
    i64          sidescale;         // the run's side fuel per SIDEFUEL
    i32          sidedepth;         // side exec calls in progress
    b32          nestedstop;        // a nested call stopped
    swashm_TestSteps steps;         // since startsteps, as far as read
    i64          dropped;           //   of its debt, what the side exec's
                                    //   calls ended without paying
    Stream      *interrupts;        // nonzero: interrupt main at random
    Stream      *throwints;         //   also as throw throws (fuzz_eh)
    i32          collect;           // collect on entry every collect-th
                                    //   call, 0 never: see maybecollect
    i64          collected;         //   collections made so far
    i64          entries;           //   host calls counted for it
    i32          gc;                //   with the GC heap's too (M11):
                                    //   1 verified (fuzz_gc), 2 not
                                    //   (fuzz_chaos's scribbled heaps)
    i64          live;              //   live bytes those have found
    b32          scribbled;         // slots hold anything (fuzz_chaos)
    u64          held[2];           // main's, side's x->exn, maybe: see
                                    //   holds
    ArrayType    atypes[MAXGC];     // M13: with RunConfig.hostarrays, the
    i32          natypes;           //   module's array types, which
                                    //   hostrefs and the harness make
    HostArray    kept[HOSTKEPT];    //   arrays made, rooted, a ring
    i64          made;              //   of the latest made so far
    i64          newexns;           // newexn's calls so far, and dropping's
    i64          refcalls;          //   hostrefs entries, not resumed
    b32          oom;               //   newarray ran out of room
    Cage        *cage;              //   the gcalloc hook's, or 0
    u8          *lo, *hi;           //   the store's region
    i32         *give;              // RECFUNCS: roots whose words calls
    i32          ngive;             //   may pass for GC params (gcarg)
    u64          drops;             // drop exceptions, as this says: see
                                    //   dropexns; 0 never
    i64          dropcalls;         //   calls armed so far
    i32          dropat;            //   which host function to return in
                                    //   this one drops, from 1, or 0,
    i32          dropto;            //   and dropexns's room then
    swashm_Tag  *droptags[NDROPSIZES];
};

// The steps that checksteps judges: start over, and read on. The library
// counts for all execs together, so hostreenter has to read in between to
// tell the side's from the main exec's.
[[maybe_unused]]
static void startsteps(Host *h)
{
    swashm_teststeps();
    h->steps   = {};
    h->dropped = 0;
}

[[maybe_unused]]
static void readsteps(Host *h)
{
    swashm_TestSteps s = swashm_teststeps();
    h->steps.steps  += s.steps;
    h->steps.debt   += s.debt;
    h->steps.refill += s.refill;
}

// Note w as the exception x may still hold in x->exn (swashm.h: until
// it runs again), 0 when it holds none. x->exn changes only as a call
// starts on x (cleared), a host function's swashm_throw on x returns
// SWASHM_EXCEPTION, or Wasm on x throws past a host call or the exec's
// bottom, which the harness sees as a reentrant call's SWASHM_EXCEPTION
// (the outermost call's is its Result.exn). A catch clears it unseen,
// and swashm_abandon may, where a host function's throw had stopped,
// so a noted word is only one the exec may hold: fuzz_eh's heapcheck
// counts it, and its arguments, as maybe live, never as reachable.
[[maybe_unused]]
static void holds(Host *h, swashm_Exec *x, u64 w)
{
    if (x == h->main) {
        h->held[0] = w;
    } else if (x == h->side) {
        h->held[1] = w;
    }
}

// With Host.collect (fuzz_eh's, fuzz_chaos's choice), a host function
// first collects its store's exception heap (swashm_testcollect, which
// charges nothing), while the Wasm frames below it are live, so that
// collection scans their reference maps, the host call's pinned
// arguments and any exec's x->exn: roots no collection between calls
// sees. A collection walks every frame, so a target may have only
// every Host.collect-th call collect, the first included, and even
// then, with fuel for hundreds of thousands of host calls and stacks
// thousands of frames deep, an input could cost billions of frame scans
// that nothing pays for (fuzz_chaos's slow units). So with Host.collect
// above 1, of the k-th such call, only the first COLLECTS and then each
// k a power of two collect: under COLLECTS + 64 collections per run.
// With 1 (fuzz_eh's), the first EVERY calls collect, so that ordinary
// runs check every host call's frame roots, and then each k a power of
// two: smith's call budget does not keep the stack shallow (recursion
// thousands of frames deep made slow units of 19-60 s at region's g2
// and the speed review's G-fuzz). Resumed calls don't count, so a run
// that stops in the host function collects when one that doesn't does
// (nothing ran in between). With Host.gc (M11), each such collection
// collects the GC heap as well (swashm_testgc). A heap that grows by
// kilobytes a call to megabytes makes them slow, and no fuel pays for
// that either: 1,024 took a minute, and 64 MiB of live bytes 10 s. So
// once a run's collections have found HOSTLIVE live bytes, in both heaps
// together, it makes no more. Of 8,776 inputs that a campaign of fuzz_gc
// kept, 26 get there. The live bytes are what the roots reach, alike in
// every run that a target compares, so the schedule is too; what the
// collector counts as its work also depends on the garbage it finds.
//
// Every host function of smith's calls this before it writes a result, so
// the arguments' slots are looked at here too.
[[maybe_unused]]
static void maybecollect(swashm_Call *c)
{
    enum { COLLECTS = 64, EVERY = 1024, HOSTLIVE = 1<<20 };
    Host *h = (Host *)c->user;
    swashm_Signature sig = swashm_signature(c->type);
    check(h->scribbled || cleanslots(sig.params, sig.nparams, c->slots),
          "a host function's i32 or f32 has something above it");
    if (h->collect && !c->resumed && !(h->entries++ % h->collect)) {
        i64 k = (h->entries - 1) / h->collect;
        i64 n = h->collect==1 ? EVERY : COLLECTS;
        if (h->live<HOSTLIVE && (k<n || !(k & (k-1)))) {
            h->live += swashm_testcollect(h->store).livebytes;
            if (h->gc) {
                swashm_TestGc t = swashm_testgc(h->store);
                check(h->gc==2 || t.verified, "the GC heap failed to verify");
                h->live += t.livebytes;
            }
            h->collected++;
        }
    }
}

// Make exceptions that nothing keeps, of DROPFULL bytes less room, where
// the exception heap collects once a throw passes that (EXN_MINTHRESH, the
// least threshold). What smith's modules throw themselves seldom gets
// there, and hardly ever within one call, which it takes if the harness
// collects after each. swashm_newexn checks and copies every value, so
// these are of the fewest v128s that take their size class, which is what
// counts (exnclasses): 16 bytes more than the one before. A store without
// room gets fewer.
enum { DROPFULL = 1<<16, DROPUNIT = 32, DROPMOST = 512 };

struct DropSize {
    i32 bytes;
    i32 values;
};
static DropSize dropsizes[NDROPSIZES] = {
    {12288, DROPMOST}, {4096, 192}, {3072, 128}, {768, 32}, {512, 24},
    {192, 8}, {128, 6}, {DROPUNIT, 1},
};

[[maybe_unused]]
static void dropexns(Host *h, i32 room)
{
    static swashm_Type types[DROPMOST];
    static swashm_Val  zeros[DROPMOST];
    for (i32 i = 0; !types[DROPMOST-1] && i<DROPMOST; i++) {
        types[i]      = SWASHM_V128;
        zeros[i].type = SWASHM_V128;
    }
    i32 left = DROPFULL - room;
    for (i32 k = 0; k < NDROPSIZES; k++) {
        i32          n = dropsizes[k].values;
        swashm_Tag **t = h->droptags + k;
        for (; left >= dropsizes[k].bytes; left -= dropsizes[k].bytes) {
            if (!*t) {
                swashm_FuncType *ft = swashm_newfunctype(h->store, types, n,
                                                         0, 0);
                *t = ft ? swashm_newtag(h->store, ft) : 0;
            }
            if (!*t || !swashm_newexn(h->store, *t, zeros, n)) {
                return;
            }
        }
    }
}

// With Host.drops, before the first call and one in eight after it: the
// heap collected, so that nothing counts toward the next collection yet,
// then all but full, so that the first exceptions that the calls
// allocate, until something else collects, do it at a throw; or past
// full, for the collection at the call's entry (§3.8). Charges nothing.
[[maybe_unused]]
static void dropfirst(Host *h)
{
    if (h->drops) {
        u64 bits  = mix64(h->drops, (u64)h->dropcalls);
        h->dropat = bits&3 ? 0 : 1 + (i32)(bits>>2 & 3);
        h->dropto = bits>>4 & 1 ? -DROPUNIT : 0;
        if (!h->dropcalls++ || !(bits>>5 & 7)) {
            static i32 rooms[] = {-DROPUNIT, 0, 0, 0, 0, DROPUNIT,
                                  2*DROPUNIT, 3*DROPUNIT};
            swashm_testcollect(h->store);
            dropexns(h, rooms[bits>>8 & 7]);
        }
    }
}

[[maybe_unused]]
static void maybeinterrupt(Host *h)
{
    if (h->interrupts && !below(h->interrupts, 4)) {
        swashm_interrupt(h->main);
    }
}

[[maybe_unused]]
static int hosttrap(swashm_Call *c)
{
    maybecollect(c);
    maybeinterrupt((Host *)c->user);
    if (c->slots[0] & 1) {
        return swashm_trap(c, swashm_str("host trap"));
    }
    return SWASHM_OK;
}

[[maybe_unused]]
static int hostyield(swashm_Call *c)
{
    maybecollect(c);
    Host *h = (Host *)c->user;
    maybeinterrupt(h);
    return h->yields && !h->depth && !c->resumed ? SWASHM_YIELDED : SWASHM_OK;
}

[[maybe_unused]]
static b32 isstop(i32 status)
{
    return status==SWASHM_OUTOFFUEL || status==SWASHM_INTERRUPTED ||
           status==SWASHM_YIELDED;
}

// An exnref's type, nullable or not: its words are compared by
// nullness alone, since heaps may differ in their handles.
static b32 isexnval(swashm_Type t)
{
    return (t & 0xff) == SWASHM_EXNREF;
}

// A GC value's type (M11): an abstract one of the any hierarchy, the
// only GC types smith puts in signatures, globals and tables without
// RECFUNCS (smith_gc.cpp; isgcconc, below, has the others). With
// externref, whose words may hold an externalized GC value, its words are
// compared by gcwordkey.
static b32 isgcval(swashm_Type t)
{
    u32 c = (u32)(t & 0xff);
    return !(t & SWASHM_CONCRETE) &&
           ((c>=SWASHM_ARRAYREF && c<=SWASHM_ANYREF) || c==SWASHM_NULLREF);
}

// Whether t, relative to the store of inst, is (ref $t) or (ref null $t)
// of a struct or array type of inst's module
[[maybe_unused]]
static b32 isgcconc(swashm_Instance *inst, swashm_Type t)
{
    swashm_Size i = t&SWASHM_CONCRETE ? swashm_moduletypeof(inst, t) : -1;
    return i>=0 && swashm_moduletype(swashm_moduleof(inst), i).kind !=
                   SWASHM_DEF_FUNC;
}

// A GC or externref word as a key: null, an i31 and a host reference
// as themselves, an object as 8, since heaps that collected at other
// times give one object other words (fuzz_gc compares objects through
// smith_gc.cpp's reader). A host's externref is never an object word,
// so this changes nothing for older targets.
static u64 gcwordkey(u64 w)
{
    return !w || (w & 1) || (w & 3)==2 ? w : 8;
}

// A v128 as one word: both halves of its image, mixed.
[[maybe_unused]]
static u64 v128key(swashm_V128 v)
{
    u64 lo, hi;
    memcpy(&lo, v.bytes, 8);
    memcpy(&hi, v.bytes+8, 8);
    return mix64(mix64(0x128, lo), hi);
}

// A function reference's type: funcref, or with FUNCREFS (ref func),
// (ref $t) or (ref null $t), whose words are functions all the same; or
// with RECFUNCS a GC type's too, for the caller to have told apart.
static b32 isfuncval(swashm_Type t)
{
    return (t & 0xff)==SWASHM_FUNCREF || (t & SWASHM_CONCRETE);
}

// Whether word w, a GC value of the store of inst, may be passed as type
// t of that store: by its kind, or its type's declared supertypes
[[maybe_unused]]
static b32 gcfits(Host *h, swashm_Instance *inst, swashm_Type t, u64 w)
{
    swashm_GcInfo g = swashm_gcinfo(h->store, w);
    if (t & SWASHM_CONCRETE) {
        swashm_Module *m    = swashm_moduleof(inst);
        swashm_Size    want = swashm_moduletypeof(inst, t);
        swashm_Size    i    = g.type ? swashm_moduletypeof(inst, g.type) : -1;
        for (; i>=0 && i!=want; i = swashm_moduletype(m, i).super) {}
        return i >= 0;
    }
    switch (t & 0xff) {
    case SWASHM_ANYREF:    return 1;
    case SWASHM_EQREF:     return g.kind != SWASHM_GC_HOST;
    case SWASHM_I31REF:    return g.kind == SWASHM_GC_I31;
    case SWASHM_STRUCTREF: return g.kind == SWASHM_GC_STRUCT;
    case SWASHM_ARRAYREF:  return g.kind == SWASHM_GC_ARRAY;
    }
    return 0;
}

// RECFUNCS: an argument of GC type t of the store of inst, one of the
// words the host may give or of the arrays it keeps (M13) that fits, the
// first from the pick-th on; null if t allows that for a low pick, or if
// none fits, which for a (ref $g) means no call. They are roots, so the
// same objects in every run that a target compares, and with them a call
// stopped at its entry has arguments for the collector to find by the
// function's type.
[[maybe_unused]]
static u64 gcarg(Host *h, swashm_Instance *inst, swashm_Type t, i32 pick)
{
    i32 n    = h->ngive + HOSTKEPT;
    b32 null = pick<=1 && !(t & SWASHM_NONNULL);
    for (i32 k = 0; !null && k<n; k++) {
        i32 i    = (pick + k) % n;
        i32 root = i<h->ngive ? h->give[i] : h->kept[i-h->ngive].root;
        u64 w    = root ? swashm_rootget(h->store, root) : 0;
        if (w && gcfits(h, inst, t, w)) {
            return w;
        }
    }
    return 0;
}

// An exported function of the instance whose reference has type t
// (store-relative), the first at export index from or after, cyclically;
// null for a nullable t when from is negative, or when none has it.
// smith gives every non-null (ref $t) param a function of type $t,
// and exports every function, so a non-null one always finds one.
static swashm_Func *funcarg(swashm_Instance *inst, swashm_Type t, i64 from)
{
    b32 nullable = !(t & SWASHM_NONNULL);
    if (from<0 && nullable) {
        return 0;
    }
    swashm_Size ne    = swashm_exportcount(swashm_moduleof(inst));
    swashm_Size first = from<0 ? 0 : (swashm_Size)from;
    for (swashm_Size k = 0; k < ne; k++) {
        swashm_Extern e = swashm_exportat(inst, (first + k) % ne);
        if (e.kind != SWASHM_EXTERN_FUNC) {
            continue;
        } else if (!(t & SWASHM_CONCRETE)) {
            return e.as.func;
        }
        swashm_FuncType *ft = swashm_functypeof(e.as.func);
        if (swashm_reftype(ft, nullable) == t) {
            return e.as.func;
        }
    }
    return 0;
}

[[maybe_unused]]
static u64 valbits(swashm_Val v)
{
    if (isfuncval(v.type)) {
        return !!v.as.func;
    } else if (isexnval(v.type)) {
        return !!v.as.ref;
    } else if (isgcval(v.type) || (v.type & 0xff)==SWASHM_EXTERNREF) {
        return gcwordkey(v.as.ref);
    }
    switch (v.type) {
    case SWASHM_I32: case SWASHM_F32: return (u32)v.as.i32;
    case SWASHM_V128:                 return v128key(v.as.v128);
    case SWASHM_FUNCREF:              return !!v.as.func;
    }
    return (u64)v.as.i64;
}

// hostreenter's result when it makes no call
[[maybe_unused]]
static int nocall(swashm_Call *c)
{
    c->slots[0] = 0xffffffff;
    return SWASHM_OK;
}

// Call the export picked by the argument, on the side exec or the
// caller's, with arguments made from it; return a hash of the results.
// §2.2: a stop suspends an exec only in its bottom activation, so the
// stop is resumable exactly when this is the side's outermost call (no
// side call already in progress beneath it); on the caller's exec, or
// nested on the side, it is not. A resumable stop is resumed from here,
// with more fuel, up to RESUMES times when a bit of the argument says
// so (swashm_resume while the caller's exec runs, §2.2). Any other
// stop on the side becomes a trap, the side abandoned first when
// suspended, or every later reentry on it would be BADCALL; other
// failures pass through, a stop on the caller's exec too, so the argument
// stays in its slot until the call has completed (swashm_Call).
[[maybe_unused]]
static int hostreenter(swashm_Call *c)
{
    maybecollect(c);
    enum { RESUMES = 2, REFUEL = SIDEFUEL/4 };
    Host *h   = (Host *)c->user;
    u32   arg = (u32)c->slots[0];
    swashm_Instance *inst = c->caller;
    if (!inst || swashm_instancestate(inst)!=SWASHM_READY) {
        return nocall(c);
    }
    swashm_Module *m  = swashm_moduleof(inst);
    swashm_Size    ne = swashm_exportcount(m);
    i32            nf = 0;
    for (swashm_Size i = 0; i < ne; i++) {
        nf += swashm_exportinfo(m, i).type.kind == SWASHM_EXTERN_FUNC;
    }
    if (!nf) {
        return nocall(c);
    }
    i32 k = (i32)(arg % (u32)nf);
    swashm_Func *f = 0;
    for (swashm_Size i = 0; i<ne && !f; i++) {
        if (swashm_exportinfo(m, i).type.kind==SWASHM_EXTERN_FUNC && !k--) {
            f = swashm_exportat(inst, i).as.func;
        }
    }
    swashm_Signature sig = swashm_signature(swashm_functypeof(f));
    swashm_Val args[MAXPARAMS]    = {};
    swashm_Val results[MAXRESULTS] = {};
    for (i32 i = 0; i < sig.nparams; i++) {
        swashm_Type t = sig.params[i];
        args[i].type = t;
        if (isgcconc(inst, t) || (h->give && isgcval(t))) {
            args[i].as.ref = gcarg(h, inst, t, (i32)(arg >> 4*i & 7));
            if (!args[i].as.ref && (t & SWASHM_NONNULL)) {
                return nocall(c);           // RECFUNCS: nothing to pass
            }
        } else if (isfuncval(t)) {          // null unless non-null
            args[i].as.func = funcarg(inst, t, -1);
        }
        switch (t) {
        case SWASHM_I32: case SWASHM_F32:
            args[i].as.i32 = (i32)(arg + (u32)i);
            break;
        case SWASHM_I64: case SWASHM_F64:
            args[i].as.i64 = (i64)(arg * 0x9e3779b97f4a7c15u);
            break;
        }
    }
    // Bits of the argument, the same in every run a target compares:
    // whether to resume the side's stop, and whether to starve the
    // side's outermost call of fuel so that it stops at all (SIDEFUEL
    // is seldom spent). Starving is 1 in 4: any side stop ends
    // fuzz_run's twin tracking for the rest of the input. Fuel held back returns after the call, and
    // every amount scales with the run's side fuel, so the twin, with
    // TWINSCALE times as much, stops no sooner than its original.
    swashm_Exec *x       = h->sameexec ? c->exec : h->side;
    b32          outer   = x==h->side && !h->sidedepth;
    u32          bits    = arg * 0x9e3779b9u;
    b32          resume  = bits >> 31;
    b32          starve  = outer && (bits>>29 & 3)==3;
    i64          scale   = h->sidescale>1 ? h->sidescale : 1;
    i64          given   = swashm_fuel(x);
    i64          held    = 0;
    b32          stopped = 0;
    if (starve) {
        i64 cap = scale * (i64)(bits>>16 & 1023);
        held  = given>cap ? given-cap : 0;
        given -= held;
        swashm_setfuel(x, given);
    }
    readsteps(h);
    i64 debt = h->steps.debt;
    h->depth++;
    h->sidedepth += x == h->side;
    holds(h, x, 0);                         // a call clears x->exn
    swashm_Result r = swashm_call(x, f, args, sig.nparams,
                                  results, sig.nresults);
    for (i32 n = 0;; n++) {
        check(r.status>=SWASHM_OK && r.status<SWASHM_BADCALL,
              "a reentrant call's status is unknown or BADCALL");
        check(r.resumable == (isstop(r.status) && outer),
              "a reentrant stop's resumability breaks §2.2");
        stopped |= isstop(r.status);
        if (r.status == SWASHM_EXCEPTION) {
            holds(h, x, r.exn);
        }
        if (!r.resumable || !resume || n==RESUMES) {
            break;
        }
        i64 fuel = swashm_fuel(x);
        swashm_setfuel(x, fuel + scale*REFUEL);
        given += swashm_fuel(x) - fuel;
        r = swashm_resume(x);
    }
    h->depth--;
    h->sidedepth -= x == h->side;
    if (outer) {                            // the outermost counts all
        h->sidefuel += given - swashm_fuel(x);
        readsteps(h);
        if (!swashm_fuel(x)) {      // what it still owes, nobody pays (§7.5)
            h->dropped += h->steps.debt - debt;
        }
        swashm_setfuel(x, swashm_fuel(x) + held);
    }
    h->nestedstop |= stopped;
    if (isstop(r.status) && x==h->side) {
        if (outer) {
            swashm_abandon(x);  // the side's outermost call suspended it
        }
        return swashm_trap(c, swashm_str("nested stop"));
    }
    if (r.status == SWASHM_EXCEPTION) {
        // Rethrown at the call site (§11.7): pending on this exec
        // already, or passed on from the side's
        h->throws++;
        if (x == c->exec) {
            return SWASHM_EXCEPTION;
        }
        i32 s = swashm_throw(c, r.exn);
        if (s == SWASHM_EXCEPTION) {
            holds(h, c->exec, r.exn);
        }
        return s;
    }
    if (r.status != SWASHM_OK) {
        h->oom |= r.status == SWASHM_OOM;   // M13: H's small cage
        return r.status;
    }
    u64 hash = 0x100;
    for (i32 i = 0; i < sig.nresults; i++) {
        hash = mix64(hash, valbits(results[i]));
    }
    c->slots[0] = hash;             // an i32: what is above it is ignored
    return SWASHM_OK;
}

[[maybe_unused]]
static int hostgrow(swashm_Call *c)
{
    maybecollect(c);
    maybeinterrupt((Host *)c->user);
    swashm_Memory *mem = c->caller ? swashm_memoryof(c->caller, 0) : 0;
    i64 r = mem ? swashm_memgrow(mem, c->slots[0] & 3) : -1;
    c->slots[0] = (u64)r;           // an i32, as hostreenter's
    return SWASHM_OK;
}

[[maybe_unused]]
static int hostcharge(swashm_Call *c)
{
    maybecollect(c);
    Host *h = (Host *)c->user;
    maybeinterrupt(h);
    i64 n = (i64)(c->slots[0] & 255);
    i32 s = swashm_charge(c, n);
    if (s == SWASHM_OK) {
        h->charged += n;
    }
    return s;
}

[[maybe_unused]]
static int hostmix(swashm_Call *c)
{
    maybecollect(c);
    u64 a  = c->slots[0];
    u64 b  = c->slots[1];
    u32 f  = (u32)c->slots[2];
    u32 i  = (u32)c->slots[3];
    c->slots[0] = b + a;
    c->slots[1] = ~a<<32 | (f ^ i); // an i32, as hostreenter's
    c->slots[2] = a + i;
    return SWASHM_OK;
}

// M13: host arrays (swashm_newarray, swashm_arrayview), with
// RunConfig.hostarrays. The bytes of an array element of storage type
// elem, a number's or a v128's; 0 for a reference, which has no view.
[[maybe_unused]]
static i32 elemsize(swashm_Type elem)
{
    switch (elem) {
    case SWASHM_I8:                   return 1;
    case SWASHM_I16:                  return 2;
    case SWASHM_I32: case SWASHM_F32: return 4;
    case SWASHM_I64: case SWASHM_F64: return 8;
    case SWASHM_V128:                 return 16;
    }
    return 0;
}

// swashm_newarray's fuel for len elements of size bytes: the array's
// bytes, a header of 8 and its elements rounded up to 4, / 32.
[[maybe_unused]]
static i64 arraycost(i64 len, i64 size)
{
    return ((8 + len*size + 3) & ~(i64)3) / 32;
}

// A mutable host array's byte i, by its seed
[[maybe_unused]]
static u8 arraybyte(u64 seed, i64 i)
{
    return (u8)(mix64(seed, (u64)i) >> 56);
}

// A view of word w in h's store, if any: a numeric array's, inside the
// store, its region or the hook's committed cage, and of an array word.
[[maybe_unused]]
static void checkview(Host *h, swashm_ArrayView v, u64 w)
{
    if (!v.data) {
        check(!v.len && !v.size && !v.mut, "an empty array view isn't zero");
        return;
    }
    check(v.size==1 || v.size==2 || v.size==4 || v.size==8 || v.size==16,
          "an array view's element size");
    check(v.len>=0 && (u64)v.len<=0xffffffff, "an array view's length");
    u8  *p  = (u8 *)v.data;
    u8  *e  = p + (iz)v.len*v.size;
    b32  in = p>=h->lo && e<=h->hi;
    Cage *g = h->cage;
    if (g && g->block) {
        in |= p>=g->block+g->len-g->committed && e<=g->block+g->len;
    }
    check(in, "an array view outside its store's memory");
    check(swashm_gckind(h->store, w) == SWASHM_GC_ARRAY,
          "an array view of no array");
}

// Make an array of h's array type t, len elements, on call c (a host
// function's, or one with only exec set between calls): OK with its word
// in *word, its view checked (zeroed, then filled from seed when
// mutable), and kept rooted in h's ring; or the status, which changed
// nothing (OOM noted in h->oom), BADCALL for a non-null reference
// element and len above 0, as documented.
[[maybe_unused]]
static i32 hostarray(Host *h, swashm_Call *c, i32 t, i64 len, u64 seed,
                     u64 *word)
{
    ArrayType    *at   = h->atypes + t;
    swashm_Type   elem = at->info.elem;
    i32           size = elemsize(elem);
    i64           fuel = swashm_fuel(c->exec);
    swashm_Object o    = swashm_newarray(c, at->type, (swashm_Size)len);
                                        // callers' len < 33
    if (!size && (elem & SWASHM_NONNULL) && len) {
        check(o.status==SWASHM_BADCALL && !o.word,
              "newarray made non-null references");
        return o.status;
    }
    check(o.status==SWASHM_OK || o.status==SWASHM_OUTOFFUEL ||
          o.status==SWASHM_OOM, "newarray's status");
    if (o.status != SWASHM_OK) {
        check(!o.word && swashm_fuel(c->exec)==fuel,
              "a failed newarray changed something");
        h->oom |= o.status == SWASHM_OOM;
        return o.status;
    }
    i64 used = fuel - swashm_fuel(c->exec);
    check(size ? used==arraycost(len, size) :
                 used==arraycost(len, 4) || used==arraycost(len, 8),
          "newarray's fuel");
    swashm_ArrayView v = swashm_arrayview(h->store, o.word);
    checkview(h, v, o.word);
    if (!size) {
        check(!v.data, "a view of a reference array");
    } else {
        check(v.data && v.len==len && v.size==size && v.mut==at->info.mut,
              "a new array's view");
        u8 *p = (u8 *)v.data;
        for (i64 i = 0; i < len*size; i++) {
            check(!p[i], "a new array isn't zero");
        }
        for (i64 i = 0; v.mut && i < len*size; i++) {
            p[i] = arraybyte(seed, i);
        }
    }
    i32 root = swashm_root(h->store, o.word);
    check(root >= 1, "a new array cannot be rooted");
    HostArray *k = h->kept + h->made%HOSTKEPT;
    if (k->root) {
        swashm_unroot(h->store, k->root);
    }
    *k = HostArray{root, t, len, seed};
    h->made++;
    *word = o.word;
    return SWASHM_OK;
}

// A host function's argument words stay valid only until its store
// collects (doc/embedding.md), and maybecollect may collect, so the
// externref, which may be an externalized GC word, is rooted across it
// (M12 gate v1's fuzz_gc finding: the stale word made the result check
// trap, except where stress mode left the object in place). Only with
// Host.gc does maybecollect move objects, and only then is the word
// rooted, so that other targets' stores take no root array. M13: with
// host arrays, the externref, when an array, is viewed, and half the
// calls (by the count of calls, alike in every run) return a new array
// of the module's types instead, made after the collection: OUTOFFUEL
// from newarray stops the call (rerun on resume, slots untouched), and
// OOM traps.
[[maybe_unused]]
static int hostrefs(swashm_Call *c)
{
    Host *h = (Host *)c->user;
    i32   r = h->gc ? swashm_root(h->store, c->slots[0]) : 0;   // 0: none
    maybecollect(c);
    u64 ext = c->slots[0];
    if (r) {
        ext = swashm_rootget(h->store, r);
        swashm_unroot(h->store, r);
    }
    if (h->natypes) {
        checkview(h, swashm_arrayview(h->store, ext), ext);
        i64 k    = c->resumed ? h->refcalls-1 : h->refcalls++;
        u64 bits = mix64(0x13, (u64)k);
        if (bits & 1) {
            i32 t = (i32)((bits >> 8) % (u64)h->natypes);
            i64 n = (i64)((bits >> 16) % 33);
            u64 w = 0;
            i32 s = hostarray(h, c, t, n, bits, &w);
            if (s == SWASHM_OUTOFFUEL) {
                return s;
            } else if (s == SWASHM_OOM) {
                return swashm_trap(c, swashm_str("host array: no room"));
            }
            ext = s==SWASHM_OK ? w : ext;
        }
    }
    c->slots[0] = c->slots[1];
    c->slots[1] = ext;
    return SWASHM_OK;
}

// Host function F, which with Host.drops, in one call in four, drops
// exceptions once as it returns, at the first that returns a GC,
// exception or typed reference if no other did before: the heap then
// collects as Wasm gets the results or what F threw (§3.8), for which the
// Wasm pays, or at a throw later. Not where F stops, for it runs again,
// and only runs that stop would pay.
template<swashm_HostFunc F>
static int dropping(swashm_Call *c)
{
    int   s = F(c);
    Host *h = (Host *)c->user;
    if (h->dropat && (s==SWASHM_OK || s==SWASHM_EXCEPTION)) {
        swashm_Signature sig = swashm_signature(c->type);
        h->dropat--;
        for (i32 i = 0; s==SWASHM_OK && i<sig.nresults; i++) {
            swashm_Type t = sig.results[i];
            if (isexnval(t) || isgcval(t) || (t & SWASHM_CONCRETE)) {
                h->dropat = 0;
            }
        }
        if (h->dropat) {
            return s;
        }
        h->newexns++;
        dropexns(h, h->dropto);
    }
    return s;
}

static swashm_HostFunc hostfuncs[NHOSTS] = {
    dropping<hosttrap>, dropping<hostyield>, dropping<hostreenter>,
    dropping<hostgrow>, dropping<hostcharge>, dropping<hostmix>,
    dropping<hostrefs>,
};

// The exception hosts (exnhostspecs). throw: an exception of the
// harness's tag with the argument when it is odd. rethrow: the word,
// as it is, so that null or stale is BADCALL, which traps.
// newexn: a new exception of the harness's tag, 0 if none fits.
[[maybe_unused]]
static int hostexnthrow(swashm_Call *c)
{
    maybecollect(c);
    Host *h = (Host *)c->user;
    if (!(c->slots[0] & 1)) {
        return SWASHM_OK;
    }
    swashm_Val v = {SWASHM_I32, {}};
    v.as.i32 = (i32)c->slots[0];
    u64 e = swashm_newexn(h->store, h->tag, &v, 1);
    if (!e) {
        return swashm_trap(c, swashm_str("host throw: no room"));
    }
    h->throws++;
    if (h->throwints && !below(h->throwints, 2)) {
        swashm_interrupt(h->main);  // §11.7's interrupt at a host throw
    }
    i32 s = swashm_throw(c, e);
    if (s == SWASHM_EXCEPTION) {
        holds(h, c->exec, e);
    }
    return s;
}

[[maybe_unused]]
static int hostexnrethrow(swashm_Call *c)
{
    Host *h = (Host *)c->user;
    // Its argument is a root while it runs: live before maybecollect's
    // collection, live after (forged ones, fuzz_chaos's, too)
    b32 live = !!swashm_exntag(h->store, c->slots[0]);
    maybecollect(c);
    check(!live || swashm_exntag(h->store, c->slots[0]),
          "a host function's exnref argument collected");
    i32 s = swashm_throw(c, c->slots[0]);
    h->throws += s == SWASHM_EXCEPTION;
    if (s == SWASHM_EXCEPTION) {
        holds(h, c->exec, c->slots[0]);
    }
    return s;                       // fuzz_chaos forges words: no check
}

[[maybe_unused]]
static int hostexnnew(swashm_Call *c)
{
    maybecollect(c);
    Host *h = (Host *)c->user;
    h->newexns++;
    swashm_Val v = {SWASHM_I32, {}};
    v.as.i32 = (i32)c->slots[0];
    c->slots[0] = swashm_newexn(h->store, h->tag, &v, 1);
    return SWASHM_OK;
}

static swashm_HostFunc exnhostfuncs[NXHOSTS] = {
    dropping<hostexnthrow>, dropping<hostexnrethrow>, dropping<hostexnnew>,
};

// The echoes (echospecs, RECFUNCS), whose results are their arguments,
// so the slots as they are. They collect like any host function, and as
// for hostrefs, that moves what the arguments name: rooted across it,
// they go back as they are now. But one that yields after it leaves its
// slots alone, as a host function that stops must (swashm_Call), stale
// words and all. What the rerun finds there, and returns, is then swashm's
// own doing: the copy it keeps of a call's arguments, which the collector
// updates by the function's type.
[[maybe_unused]]
static int hostecho(swashm_Call *c)
{
    Host            *h   = (Host *)c->user;
    swashm_Signature sig = swashm_signature(c->type);
    i32              roots[2*MAXPARAMS] = {};
    for (i32 i = 0, k = 0; i<sig.nparams && h->gc && !c->resumed; i++) {
        swashm_Type t = sig.params[i];
        if (isgcval(t) || isgcconc(c->caller, t) ||
            (t & 0xff)==SWASHM_EXTERNREF) {
            roots[k] = swashm_root(h->store, c->slots[k]);
            check(roots[k] >= 1, "an echo's argument cannot be rooted");
        }
        k += t==SWASHM_V128 ? 2 : 1;
    }
    maybecollect(c);
    maybeinterrupt(h);
    b32 yield = h->yields && !h->depth && !c->resumed;
    for (i32 k = 0; k < countof(roots); k++) {
        if (roots[k]) {
            if (!yield) {
                c->slots[k] = swashm_rootget(h->store, roots[k]);
            }
            swashm_unroot(h->store, roots[k]);
        }
    }
    return yield ? SWASHM_YIELDED : SWASHM_OK;
}


// Runs

struct Run {
    swashm_Store    *store;
    swashm_Exec     *x;
    swashm_Exec     *side;
    swashm_Instance *inst;
    swashm_Module   *module;
    swashm_Result    init;          // instantiate's
    Host             host;
    swashm_Func     *imports[MAXIMPORTS];
    swashm_Extern    externs[MAXIMPORTS];   // every import, as passed
    i32              nimports;
    swashm_Instance *peer;          // the peer's, for imports from "peer"
    swashm_Func     *funcs[MAXEXPORTS];     // by export index, or 0
    i64              initfuel;      // consumed by instantiate
};

enum { SETUP_OK, SETUP_FAIL };

// RunConfig.drops for an input whose module has features: for one in rate
// with exceptions, by an FNV-1a hash of its bytes, which consumes nothing
// from the harness's stream.
[[maybe_unused]]
static u64 dropsof(u8 const *p, iz len, u32 features, u32 rate)
{
    u64 h = 0xcbf29ce484222325;
    for (iz i = 0; i < len; i++) {
        h = (h ^ p[i]) * 0x100000001b3;
    }
    h = mix64(h, 0x64726f70);
    return features&SMITH_EXCEPTIONS && !(h%rate) ? h : 0;
}

// The harness's tag, of type [i32], made on first use; 0 if no room.
static swashm_Tag *hosttag(Run *r);

struct RunConfig {
    swashm_ExecConfig exec;
    swashm_ExecConfig side;         // the side exec's, zero for defaults
    b32               sameexec;
    b32               yields;
    i64               fuel;         // for the start function
    i64               sidefuel;
    i64               region;       // bytes, or REGION
    i32               collect;      // Host.collect: see maybecollect
    i32               gc;           // Host.gc (M11)
    b32               scribbled;    // Host.scribbled
    u64               gcyoung;      // swashm_Config.gcyoung (M12), or 0
    u64               gcmax;        // swashm_Config.gcmax (M13), or 0
    Cage             *cage;         // the gcalloc hook's (M13), or 0
    b32               hostarrays;   // M13: register the module's array
                                    //   types (swashm_storetype), host
                                    //   functions of swashm_importtype,
                                    //   and hostrefs makes arrays
    b32               plaintypes;   // RECFUNCS: imports get a plain type
                                    //   unless theirs names the module's
                                    //   (needsimport)
    u64               drops;        // Host.drops: see dropsof
    swashm_DebugHook  debughook;    // M14: both execs', before anything
    void             *debugctx;     //   runs, or 0
    b32               debugpause;   //   and the main exec paused at once
};

// The oracle of unpaid work (§9.5): since startsteps (arm's, setup's) r's
// code used fuel, main and side, and the library did no more for it than
// that can pay for, but for what throws had to do again after collections
// that charged nobody, and for what is never paid. An exec owes something
// only if it has used all there was: the main one now, the side each time
// that its outermost call ended (dropped).
[[maybe_unused]]
static void checksteps(Run *r, i64 fuel)
{
    readsteps(&r->host);
    swashm_TestSteps s = r->host.steps;
    i64 dropped = r->host.dropped;
    i64 debt    = s.debt - dropped;
    b32 spent   = !swashm_fuel(r->x);
    i64 pays    = fuel + dropped + (spent ? debt : 0);
    if (s.steps > SWASHM_STEPFUEL*pays + s.refill + SWASHM_STEPBASE ||
        (!spent && debt>0)) {
        fprintf(stderr, "%s: unpaid work: %lld steps for %lld fuel, %lld "
                "debt, %lld dropped, %lld refill\n", fuzzname, s.steps,
                (long long)fuel, (long long)debt, (long long)dropped,
                s.refill);
        __builtin_trap();
    }
}

static void *cagehook(void *, void *, swashm_Size, swashm_Size, swashm_Size);

[[maybe_unused]]
static void findfuncs(Run *r)
{
    swashm_Size ne = swashm_exportcount(r->module);
    for (swashm_Size i = 0; i<ne && i<MAXEXPORTS; i++) {
        swashm_Extern e = swashm_exportat(r->inst, i);
        r->funcs[i] = e.kind==SWASHM_EXTERN_FUNC ? e.as.func : 0;
    }
}

// The peer's module (smith_tail.cpp), or its twin, loaded on first use
// with the test hooks as they are: a target that injects allocation
// failures (fuzz_oom) leaves PEER out of its configuration.
static swashm_Module *peermodule(b32 twin)
{
    static swashm_Module *mods[2];
    static u8 *volatile   mem;      // still reachable at exit, as smith's
    if (!mods[twin]) {
        iz cap = 16<<20;
        mem = (u8 *)malloc((uz)cap);
        check(!!mem, "out of memory");
        Arena   a    = {mem, mem+cap};
        Module *pm   = alloc<Module>(&a);
        genpeer(pm, &a);
        u8     *wasm = alloc<u8>(&a, MAXOUT);
        iz      len  = encode(wasm, pm, twin, a);
        a.beg = wasm + len;         // the rest for the module
        swashm_Arena      perm = {(char *)a.beg, (char *)a.end};
        swashm_LoadConfig conf = {};
        conf.features = SWASHM_F_V2 | SWASHM_F_TAILCALL;
        swashm_Load ld = swashm_load(&perm, swashm_Arena{}, {wasm, len}, &conf);
        check(!!ld.module, "the peer module was rejected");
        mods[twin] = ld.module;
    }
    return mods[twin];
}

// Instantiate the peer for module m's imports, the twin's peer for the
// twin (which exports "count"); 0 when it didn't fit.
static swashm_Instance *instantiatepeer(Run *r, swashm_Module *m)
{
    b32 twin = swashm_exportindex(m, swashm_str("count")) >= 0;
    swashm_Result res = swashm_instantiate(r->x, peermodule(twin), 0, 0);
    check(res.status==SWASHM_OK || res.status==SWASHM_OOM,
          "the peer failed to instantiate");
    return res.status==SWASHM_OK ? res.instance : 0;
}

// M13, RunConfig.hostarrays: register the module's array types in r's
// store ahead of instantiation (swashm_storetype, which instantiation
// then finds), for newarray: smith puts its GC types one after another,
// so a type's GC index, the reader's (smith_gc.cpp's genfold), counts
// from the first of them. 0 on OOM.
static b32 registerarrays(Run *r)
{
    Host *h     = &r->host;
    i32   first = -1;
    for (swashm_Size t = 0;; t++) {
        swashm_TypeInfo ti = swashm_moduletype(r->module, t);
        check(ti.kind>=0 && ti.kind<=SWASHM_DEF_ARRAY, "a type's kind");
        if (!ti.kind) {
            break;
        } else if (ti.kind == SWASHM_DEF_FUNC) {
            check(!ti.mut && !ti.elem && !ti.nfields,
                  "a function type's info");
            check(swashm_modulesig(r->module, t).nparams >= 0, "a signature");
            continue;
        }
        first = first<0 ? (i32)t : first;
        if (ti.kind == SWASHM_DEF_STRUCT) {
            check(!ti.mut && !ti.elem && ti.nfields>=0 &&
                  ti.nfields<=MAXGCFIELDS, "a struct type's info");
            continue;
        }
        check(ti.elem && !ti.nfields && (ti.mut==0 || ti.mut==1),
              "an array type's info");
        check(h->natypes < MAXGC, "too many array types");
        swashm_Type st = swashm_storetype(r->store, r->module, t, 0);
        if (!st) {
            return 0;
        }
        check((st & SWASHM_CONCRETE) && (st & SWASHM_NONNULL),
              "storetype isn't (ref $t)");
        check(swashm_storetype(r->store, r->module, t, 1) ==
              (st & ~(swashm_Type)SWASHM_NONNULL), "storetype's nullable");
        ArrayType *at = h->atypes + h->natypes++;
        at->type = st;
        at->info = ti;
        at->gc   = (i32)t - first;
    }
    return 1;
}

// Function or tag import i's type in r's store (swashm_importtype), whose
// signature is the import's, but for its concrete types, relative to the
// store rather than the module: with RunConfig.hostarrays (M13), and
// with RECFUNCS for a type swashm_newfunctype can't make (needsimport).
static swashm_FuncType *importtype(Run *r, swashm_Size i)
{
    swashm_FuncType *ft = swashm_importtype(r->store, r->module, i);
    if (ft) {
        swashm_Signature a = swashm_signature(ft);
        swashm_Signature b = swashm_importinfo(r->module, i).type.sig;
        check(a.nparams==b.nparams && a.nresults==b.nresults,
              "importtype's arity");
        for (i32 k = 0; k < a.nparams+a.nresults; k++) {
            swashm_Type x = k<a.nparams ? a.params[k] : a.results[k-a.nparams];
            swashm_Type y = k<a.nparams ? b.params[k] : b.results[k-a.nparams];
            check(x==y || ((x & SWASHM_CONCRETE) && (y & SWASHM_CONCRETE)),
                  "importtype's signature");
        }
    }
    return ft;
}

// Whether swashm_newfunctype can't make function or tag import i's type
// (swashm_moduletype): with RECFUNCS that may name the module's types, and
// it may be in a rec group with others, open or a declared subtype, though
// its signature names none. With named, only the first counts, and the
// module may fail to link.
static b32 needsimport(Run *r, swashm_Size i, b32 named)
{
    swashm_Port      p = swashm_importinfo(r->module, i);
    swashm_Signature s = p.type.sig;
    swashm_TypeInfo  t = swashm_moduletype(r->module, p.typeidx);
    b32              n = !named && (!t.final || t.ngroup!=1 || t.super>=0);
    for (i32 k = 0; k < s.nparams+s.nresults; k++) {
        n |= !!((k<s.nparams ? s.params[k] : s.results[k-s.nparams]) &
                SWASHM_CONCRETE);
    }
    return n;
}

// An instantiation that found no room in a constant expression (GC,
// §11.8) or in the start function: phase 4 had written by then, so the
// instance failed, with a trap instead of OOM (swashm_instantiate).
[[maybe_unused]]
static b32 initoom(swashm_Result r)
{
    return r.status==SWASHM_TRAP && r.trap==SWASHM_TRAP_HOST &&
           (samestr(r.message, "out of memory in an initializer") ||
            samestr(r.message, "out of memory in the start function"));
}

// Set up a store in the block and instantiate the module, the start
// function under rc->fuel. SETUP_FAIL means a store, exec or host
// function didn't fit (or an injected allocation failed): with the full
// REGION and no injection, only an exec configuration can fail.
[[maybe_unused]]
static i32 setup(Run *r, u8 *block, swashm_Module *m, RunConfig *rc)
{
    *r = {};
    r->module = m;
    iz size = (iz)(rc->region ? rc->region : REGION);
    swashm_Arena  region = {(char *)block, (char *)block + size};
    swashm_Config conf   = {};
    conf.mempages   = SMITH_MEMPAGES;
    conf.tableelems = SMITH_TABLEELEMS;
    conf.gcyoung    = rc->gcyoung;
    conf.gcmax      = rc->gcmax;
    if (rc->cage) {
        check(!rc->cage->block, "a cage still reserved");
        conf.gcalloc    = cagehook;
        conf.gcallocctx = rc->cage;
    }
    r->store = swashm_newstore(&region, &conf);
    if (!r->store) {
        return SETUP_FAIL;
    }
    r->x    = swashm_newexec(r->store, &rc->exec);
    r->side = swashm_newexec(r->store, &rc->side);
    if (!r->x || !r->side) {
        return SETUP_FAIL;
    }
    if (rc->debughook) {
        swashm_debughook(r->x, rc->debughook, rc->debugctx);
        swashm_debughook(r->side, rc->debughook, rc->debugctx);
    }
    if (rc->debugpause) {
        swashm_debugpause(r->x);
    }
    r->host.store     = r->store;
    r->host.main      = r->x;
    r->host.side      = r->side;
    r->host.sameexec  = rc->sameexec;
    r->host.yields    = rc->yields;
    r->host.sidescale = rc->sidefuel / SIDEFUEL;
    r->host.collect   = rc->collect;
    r->host.gc        = rc->gc;
    r->host.scribbled = rc->scribbled;
    r->host.drops     = rc->drops;
    r->host.cage      = rc->cage;
    r->host.lo        = block;
    r->host.hi        = block + size;
    if (rc->hostarrays && !registerarrays(r)) {
        return SETUP_FAIL;
    }

    swashm_Extern imports[MAXIMPORTS] = {};
    swashm_Size   n = swashm_importcount(m);
    check(n <= MAXIMPORTS, "too many imports");
    for (swashm_Size i = 0; i < n; i++) {
        swashm_Port p = swashm_importinfo(m, i);
        if (samestr(p.module, "peer")) {
            if (!r->peer && !(r->peer = instantiatepeer(r, m))) {
                return SETUP_FAIL;
            }
            imports[i] = swashm_export(r->peer, p.name);
            check(imports[i].kind==SWASHM_EXTERN_FUNC, "unknown peer import");
            r->imports[i] = imports[i].as.func;
            continue;
        } else if (p.type.kind == SWASHM_EXTERN_MEMORY) {
            // smith_mem.cpp's "mem<k>": an earlier import of the name
            // is the same memory, else a new one of the import's type
            for (swashm_Size j = 0; j<i && !imports[i].kind; j++) {
                swashm_Str q = swashm_importinfo(m, j).name;
                if (imports[j].kind==SWASHM_EXTERN_MEMORY &&
                    q.len==p.name.len && !memcmp(q.data, p.name.data,
                                                 (uz)q.len)) {
                    imports[i] = imports[j];
                }
            }
            if (!imports[i].kind) {
                imports[i].kind      = SWASHM_EXTERN_MEMORY;
                imports[i].as.memory = swashm_newmemory(r->store, &p.type);
                if (!imports[i].as.memory) {
                    return SETUP_FAIL;
                }
            }
            continue;
        } else if (p.type.kind == SWASHM_EXTERN_TAG) {
            // smith_exn.cpp's: "tag" is the harness's, and another name
            // imports one tag per name, of the first import's type
            for (swashm_Size j = 0; j<i && !imports[i].kind; j++) {
                swashm_Str q = swashm_importinfo(m, j).name;
                if (imports[j].kind==SWASHM_EXTERN_TAG &&
                    q.len==p.name.len && !memcmp(q.data, p.name.data,
                                                 (uz)q.len)) {
                    imports[i] = imports[j];
                }
            }
            if (!imports[i].kind) {
                swashm_Signature s  = p.type.sig;
                swashm_FuncType *ft = 0;
                swashm_Tag      *t  = 0;
                if (samestr(p.name, "tag")) {
                    t = hosttag(r);
                } else {
                    ft = needsimport(r, i, rc->plaintypes) ? importtype(r, i) :
                         swashm_newfunctype(r->store, s.params, s.nparams,
                                            0, 0);
                    t  = ft ? swashm_newtag(r->store, ft) : 0;
                }
                if (!t) {
                    return SETUP_FAIL;
                }
                imports[i].kind   = SWASHM_EXTERN_TAG;
                imports[i].as.tag = t;
            }
            continue;
        }
        swashm_HostFunc fn = 0;
        for (i32 h = 0; h<NHOSTS && !fn; h++) {
            fn = samestr(p.name, hostspecs[h].name) ? hostfuncs[h] : 0;
        }
        for (i32 h = 0; h<NXHOSTS && !fn; h++) {      // M10
            if (samestr(p.name, exnhostspecs[h].name)) {
                fn = exnhostfuncs[h];
                if (!hosttag(r)) {
                    return SETUP_FAIL;
                }
            }
        }
        for (i32 h = 0; h<NECHOS && !fn; h++) {
            fn = samestr(p.name, echospecs[h].name) ? dropping<hostecho> : 0;
        }
        check(fn && p.type.kind==SWASHM_EXTERN_FUNC, "unknown import");
        swashm_Signature s  = p.type.sig;
        swashm_FuncType *ft = rc->hostarrays ||
                              needsimport(r, i, rc->plaintypes) ?
                              importtype(r, i) :
                              swashm_newfunctype(r->store, s.params, s.nparams,
                                                 s.results, s.nresults);
        swashm_Func *f = ft ? swashm_newfunc(r->store, ft, fn, &r->host) : 0;
        if (!f) {
            return SETUP_FAIL;
        }
        imports[i].kind    = SWASHM_EXTERN_FUNC;
        imports[i].as.func = f;
        r->imports[i]      = f;
    }
    r->nimports = (i32)n;
    for (swashm_Size i = 0; i < n; i++) {
        r->externs[i] = imports[i];
    }

    swashm_setfuel(r->x, rc->fuel);
    swashm_setfuel(r->side, rc->sidefuel);
    startsteps(&r->host);
    r->init = swashm_instantiate(r->x, m, imports, n);
    r->inst = r->init.instance;
    checksteps(r, rc->fuel - swashm_fuel(r->x) + r->host.sidefuel);
    check(rc->plaintypes || r->init.status!=SWASHM_LINKERR,
          "the module doesn't link");
    return SETUP_OK;
}

static swashm_Tag *hosttag(Run *r)
{
    if (!r->host.tag) {
        swashm_Type      t  = SWASHM_I32;
        swashm_FuncType *ft = swashm_newfunctype(r->store, &t, 1, 0, 0);
        r->host.tag = ft ? swashm_newtag(r->store, ft) : 0;
    }
    return r->host.tag;
}

// Finish setup once instantiate is done, resumed or not: the exports.
[[maybe_unused]]
static void ready(Run *r)
{
    if (r->inst && swashm_instancestate(r->inst)==SWASHM_READY) {
        findfuncs(r);
    }
}

// A function's identity across runs: -1 for null, its export index,
// 1000 + its import index, or -2 when unknown.
[[maybe_unused]]
static i64 funcid(Run *r, swashm_Func *f)
{
    if (!f) {
        return -1;
    }
    for (i32 i = 0; i < MAXEXPORTS; i++) {
        if (r->funcs[i] == f) return i;
    }
    for (i32 i = 0; i < r->nimports; i++) {
        if (r->imports[i] == f) return 1000 + i;
    }
    return -2;
}

[[maybe_unused]]
static u64 valkey(Run *r, swashm_Val v)
{
    if (isgcconc(r->inst, v.type)) {
        return gcwordkey(v.as.ref);
    } else if (isfuncval(v.type)) {
        return (u64)funcid(r, v.as.func);
    } else if (isexnval(v.type)) {
        return !!v.as.ref;
    } else if (isgcval(v.type) || (v.type & 0xff)==SWASHM_EXTERNREF) {
        return gcwordkey(v.as.ref);
    }
    switch (v.type) {
    case SWASHM_I32: case SWASHM_F32: return (u32)v.as.i32;
    case SWASHM_V128:                 return v128key(v.as.v128);
    case SWASHM_FUNCREF:              return (u64)funcid(r, v.as.func);
    }
    return (u64)v.as.i64;
}

// A tag's identity across runs: its index among the tag exports (the
// twin's extra exports, "count" and "throws", shift export indexes),
// 1000 for the harness's, or -2 when unknown.
[[maybe_unused]]
static i64 tagid(Run *r, swashm_Tag *t)
{
    if (t && t==r->host.tag) {
        return 1000;
    }
    swashm_Size ne = swashm_exportcount(r->module);
    for (swashm_Size i = 0, k = 0; i < ne; i++) {
        swashm_Extern e = swashm_exportat(r->inst, i);
        if (e.kind != SWASHM_EXTERN_TAG) {
            continue;
        } else if (e.as.tag == t) {
            return (i64)k;
        }
        k++;
    }
    return -2;
}

// Export indexes of the module's functions, in export order.
struct Exports {
    i32              index[MAXEXPORTS];
    swashm_Signature sig[MAXEXPORTS];
    i32              n;
    i32              budget;        // export index, or -1
    i32              entries;
    i32              count;         // the twin's
    i32              throws;        //   with tags (M10)
    i32              mem;
};

[[maybe_unused]]
static Exports exportsof(swashm_Module *m)
{
    Exports e = {};
    e.budget = e.entries = e.count = e.throws = e.mem = -1;
    swashm_Size ne = swashm_exportcount(m);
    for (swashm_Size i = 0; i<ne && i<MAXEXPORTS; i++) {
        swashm_Port p = swashm_exportinfo(m, i);
        if (p.type.kind == SWASHM_EXTERN_FUNC) {
            e.sig[e.n]     = p.type.sig;
            e.index[e.n++] = (i32)i;
        } else if (samestr(p.name, "budget")) {
            e.budget = (i32)i;
        } else if (samestr(p.name, "entries")) {
            e.entries = (i32)i;
        } else if (samestr(p.name, "count")) {
            e.count = (i32)i;
        } else if (samestr(p.name, "throws")) {
            e.throws = (i32)i;
        } else if (samestr(p.name, "mem")) {
            e.mem = (i32)i;
        }
    }
    return e;
}

// Arguments for one call, with funcrefs as export indexes so that each
// run resolves its own.
struct Args {
    swashm_Val v[MAXPARAMS];
    i32        ref[MAXPARAMS];      // funcref: export index, or -1
    i32        pick[MAXPARAMS];     // gcarg's
    i32        n;
    i32        func;                // into Exports
};

[[maybe_unused]]
static Args genargs(Stream *s, Exports *e)
{
    static u32 i32s[] = {0, 1, 0xffffffff, 0x80000000, 0x7fffffff, 2, 100};
    static u64 f64s[] = {
        0, 0x8000000000000000, 0x7ff8000000000000, 0x7ff4000000000001,
        0xfff8000000000123, 0x7ff0000000000000, 0x3ff0000000000000,
    };
    static u32 f32s[] = {
        0, 0x80000000, 0x7fc00000, 0x7fa00001, 0xffc00123, 0x7f800000,
        0x3f800000,
    };
    Args a = {};
    a.func = below(s, e->n);
    swashm_Signature sig = e->sig[a.func];
    a.n = sig.nparams<MAXPARAMS ? sig.nparams : MAXPARAMS;
    for (i32 i = 0; i < a.n; i++) {
        swashm_Val *v = a.v + i;
        i32         k = below(s, 10);
        v->type   = sig.params[i];
        a.ref[i]  = -1;
        a.pick[i] = k;
        if (v->type!=SWASHM_FUNCREF && isfuncval(v->type)) {
            i32 j = below(s, e->n + 1) - 1;     // FUNCREFS: as funcref
            a.ref[i] = j<0 ? -1 : e->index[j];
            continue;
        }
        switch (v->type) {
        case SWASHM_I32:
            v->as.i32 = (i32)(k<7 ? i32s[k] : (u32)drawbits(s, 4));
            break;
        case SWASHM_I64:
            v->as.i64 = k<7 ? (i64)(i32)i32s[k] : (i64)drawbits(s, 8);
            break;
        case SWASHM_F32:
            v->as.f32 = k<7 ? f32s[k] : (u32)drawbits(s, 4);
            break;
        case SWASHM_F64:
            v->as.f64 = k<7 ? f64s[k] : drawbits(s, 8);
            break;
        case SWASHM_V128:           // lanes: f32 edges, i32 edges, any
            for (i32 l = 0; l < 4; l++) {
                i32 j = below(s, 16);
                u32 w = j<7 ? f32s[j] : j<14 ? i32s[j-7] : (u32)drawbits(s, 4);
                for (i32 b = 0; b < 4; b++) {
                    v->as.v128.bytes[4*l+b] = (u8)(w >> (8*b));
                }
            }
            break;
        case SWASHM_FUNCREF: {
            i32 j = below(s, e->n + 1) - 1;
            a.ref[i] = j<0 ? -1 : e->index[j];
        } break;
        case SWASHM_EXTERNREF:
            v->as.ref = k<3 ? 0 : swashm_externref(k);
            break;
        }
    }
    return a;
}

struct Outcome {
    i32 status;
    i32 trap;
    i32 resumable;
    i64 need;
    i64 fuel;                       // remaining
    u64 results[MAXRESULTS];        // EXCEPTION: the arguments (M10)
    i32 nresults;
    i64 exntag;                     // EXCEPTION: tagid's
};

[[maybe_unused]]
static b32 sameoutcome(Outcome *a, Outcome *b)
{
    if (a->status!=b->status || a->trap!=b->trap ||
        a->resumable!=b->resumable || a->need!=b->need ||
        a->nresults!=b->nresults || a->exntag!=b->exntag) {
        return 0;
    }
    for (i32 i = 0; i < a->nresults; i++) {
        if (a->results[i] != b->results[i]) return 0;
    }
    return 1;
}

[[maybe_unused]]
static void sayoutcome(char const *name, Outcome *o)
{
    fprintf(stderr, "  %s: status %d trap %d resumable %d need %lld"
            " fuel %lld tag %lld results", name, o->status, o->trap,
            o->resumable, (long long)o->need, (long long)o->fuel,
            (long long)o->exntag);
    for (i32 i = 0; i < o->nresults; i++) {
        fprintf(stderr, " %llx", (unsigned long long)o->results[i]);
    }
    fputs("\n", stderr);
}

// Prepare a run for a call: the budget back to full, the side exec's
// fuel, the main exec's fuel, the exceptions to drop.
[[maybe_unused]]
static void arm(Run *r, Exports *e, i64 fuel, i64 sidefuel)
{
    startsteps(&r->host);
    if (e->budget >= 0) {
        swashm_Val v = {SWASHM_I32, {}};
        v.as.i32 = budgetvalue;
        swashm_Global *g = swashm_exportat(r->inst, e->budget).as.global;
        check(swashm_globalset(g, v) == SWASHM_OK, "cannot reset budget");
    }
    if (e->entries >= 0) {
        swashm_Val v = {SWASHM_I32, {}};
        swashm_Global *g = swashm_exportat(r->inst, e->entries).as.global;
        check(swashm_globalset(g, v) == SWASHM_OK, "cannot reset entries");
    }
    swashm_setfuel(r->side, sidefuel);
    swashm_setfuel(r->x, fuel);
    r->host.nestedstop = 0;
    dropfirst(&r->host);
}

// Whether there is an object to pass for each (ref $g) param (RECFUNCS):
// without, the call can't be made
[[maybe_unused]]
static b32 canstart(Run *r, Exports *e, Args *a)
{
    swashm_Func     *f   = r->funcs[e->index[a->func]];
    swashm_Signature sig = swashm_signature(swashm_functypeof(f));
    b32              ok  = 1;
    for (i32 i = 0; i < a->n; i++) {
        swashm_Type t = sig.params[i];
        ok &= !isgcconc(r->inst, t) || !(t & SWASHM_NONNULL) ||
              gcarg(&r->host, r->inst, t, a->pick[i]);
    }
    return ok;
}

// Start a call; results land in res when it completes, now or later.
// A typed reference argument (FUNCREFS) takes the store-relative type of
// the function's own signature, and a function of that type, or a GC
// value (RECFUNCS).
[[maybe_unused]]
static swashm_Result startcall(Run *r, Exports *e, Args *a, swashm_Val *res)
{
    swashm_Func *f = r->funcs[e->index[a->func]];
    check(!!f, "an exported function is missing");
    swashm_Val args[MAXPARAMS];
    for (i32 i = 0; i < a->n; i++) {
        args[i] = a->v[i];
        swashm_Type t = swashm_signature(swashm_functypeof(f)).params[i];
        if (args[i].type == SWASHM_FUNCREF) {
            args[i].as.func = a->ref[i]<0 ? 0 : r->funcs[a->ref[i]];
        } else if (isgcconc(r->inst, t) || (r->host.give && isgcval(t))) {
            args[i].type   = t;
            args[i].as.ref = gcarg(&r->host, r->inst, t, a->pick[i]);
        } else if (isfuncval(args[i].type)) {
            args[i].type    = t;
            args[i].as.func = funcarg(r->inst, t, a->ref[i]);
        }
    }
    swashm_Signature sig = e->sig[a->func];
    holds(&r->host, r->x, 0);       // a call clears x->exn
    return swashm_call(r->x, f, args, a->n, res, sig.nresults);
}

// Check the result of a call, resume or instantiation the harness made
// at the top level, correctly: a known status, never BADCALL (which
// only misuse earns, such as a call on an exec left suspended), and
// resumable exactly for a stop, since a stop at the top level is in the
// exec's bottom activation (§2.2).
[[maybe_unused]]
static void checktop(swashm_Result res)
{
    check(res.status>=SWASHM_OK && res.status<SWASHM_BADCALL,
          "a top-level status is unknown or BADCALL");
    check(res.resumable == isstop(res.status),
          "a top-level stop isn't resumable, or a non-stop is");
}

[[maybe_unused]]
static Outcome outcome(Run *r, swashm_Result res, swashm_Val *vals, i32 n)
{
    checktop(res);
    check(res.status!=SWASHM_TRAP || res.trap!=SWASHM_TRAP_INTERNAL,
          "a trap for a broken invariant of swashm's own");
    Outcome o   = {};
    o.status    = res.status;
    o.trap      = res.trap;
    o.resumable = res.resumable;
    o.need      = res.need;
    o.fuel      = swashm_fuel(r->x);
    if (res.status == SWASHM_OK) {
        o.nresults = n;
        for (i32 i = 0; i < n; i++) {
            o.results[i] = valkey(r, vals[i]);
        }
    } else if (res.status == SWASHM_EXCEPTION) {
        // The uncaught exception, live until the exec runs again: its
        // tag and its arguments (§11.7)
        swashm_Tag *tag = swashm_exntag(r->store, res.exn);
        check(!!tag, "Result.exn names no live exception");
        o.exntag = tagid(r, tag);
        swashm_Val args[MAXPARAMS] = {};
        i32 na = swashm_exnargs(r->store, res.exn, args, MAXPARAMS);
        check(na>=0 && na<=MAXRESULTS, "an uncaught exception's arguments");
        o.nresults = na;
        for (i32 i = 0; i < na; i++) {
            o.results[i] = valkey(r, args[i]);
        }
    }
    return o;
}

// What r's main exec owed as its call or instantiation ended with o, for a
// collection where a host function returned. The call doesn't stop for that
// and nobody pays it (§7.5), so in slices it can have cost that much less.
[[maybe_unused]]
static i64 unpaid(Run *r, Outcome *o)
{
    if (isstop(o->status) || o->fuel) {
        return 0;
    }
    readsteps(&r->host);
    return r->host.steps.debt - r->host.dropped;
}

// A global's value as a key, or 0 for none.
[[maybe_unused]]
static u64 globalkey(Run *r, swashm_Size i)
{
    swashm_Extern e = swashm_exportat(r->inst, i);
    if (e.kind != SWASHM_EXTERN_GLOBAL) {
        return 0;
    }
    return valkey(r, swashm_globalget(e.as.global));
}

// The observable state: memory, globals and tables, hashed.
[[maybe_unused]]
static u64 statehash(Run *r)
{
    u64 h = mix64(0x100, (u64)swashm_instancestate(r->inst));
    swashm_Size ne = swashm_exportcount(r->module);
    for (swashm_Size i = 0; i < ne; i++) {
        swashm_Port   p = swashm_exportinfo(r->module, i);
        swashm_Extern e = swashm_exportat(r->inst, i);
        if (samestr(p.name, "count") || samestr(p.name, "throws")) {
            continue;               // the twin's alone
        }
        switch (e.kind) {
        case SWASHM_EXTERN_GLOBAL:
            h = mix64(h, globalkey(r, i));
            break;
        case SWASHM_EXTERN_MEMORY: {
            swashm_Str b = swashm_membytes(e.as.memory);
            h = mix64(h, (u64)b.len);
            for (iz k = 0; k < b.len; k += 8) {
                u64 w = 0;
                memcpy(&w, b.data+k, (uz)(b.len-k<8 ? b.len-k : 8));
                h = mix64(h, w);
            }
        } break;
        case SWASHM_EXTERN_TABLE: {
            u64 size = swashm_tablesize(e.as.table);
            h = mix64(h, size);
            for (u64 k = 0; k<size && k<SMITH_TABLEELEMS; k++) {
                h = mix64(h, valkey(r, swashm_tableget(e.as.table, k)));
            }
        } break;
        }
    }
    return h;
}

// Region blocks, kept between inputs and zeroed for each: every input's
// stores start on zeroed memory, as in a fresh process, so an input's
// outcome never depends on the inputs before it. A store made where an
// earlier one was sits at the same address, and its words would reach
// the earlier store's stale objects: M11 gate v1's fuzz_chaos crash, a
// scribbled funcref naming a stale function of an earlier input, which
// did not reproduce alone. Stale objects within one input remain, as
// that input's own sequence makes them. Slots 0-3 are REGION bytes
// (regionblock), slot 4 any size (fuzz_api's PREGION), slots 5 and 6
// others (fuzz_gc's H, M13, and D). On POSIX a scrub maps fresh pages
// over the block, which costs only the pages the input touched (a memset
// of every block cost chaos and gc replays 23% and 40%); elsewhere it is
// a memset. ASan builds unpoison it, as a new store would: the last store
// poisoned its abandoned blocks and its GC cage's free part, and the
// shadow outlives the pages.
#if defined(__SANITIZE_ADDRESS__)
#  define SMITH_ASAN 1
#elif defined(__has_feature)
#  if __has_feature(address_sanitizer)
#    define SMITH_ASAN 1
#  endif
#endif
#ifdef SMITH_ASAN
extern "C" void __asan_unpoison_memory_region(void const volatile *, uz);
extern "C" void __asan_poison_memory_region(void const volatile *, uz);
#endif

#if defined(__unix__) || defined(__APPLE__)
#include <sys/mman.h>
static u8 *freshpages(u8 *p, iz size)
{
    i32 prot  = PROT_READ | PROT_WRITE;
    i32 flags = MAP_PRIVATE | MAP_ANON | (p ? MAP_FIXED : 0);
    void *r = mmap(p, (uz)size, prot, flags, -1, 0);
    check(r!=MAP_FAILED && (!p || r==p), "out of memory");
    return (u8 *)r;
}
#else
static u8 *freshpages(u8 *p, iz size)
{
    if (!p) {
        p = (u8 *)calloc((uz)size, 1);
        check(!!p, "out of memory");
    } else {
        memset(p, 0, (uz)size);
    }
    return p;
}
#endif

struct Blocks {
    u8 *data[7];
    iz  size[7];
    i64 seen[7];                    // the input that last used it
    i64 input;                      // inputs started (inputarena)
};
static Blocks regionblocks;

[[maybe_unused]]
static u8 *sizedblock(i32 i, iz size)
{
    if (!regionblocks.data[i]) {
        regionblocks.data[i] = freshpages(0, size);
        regionblocks.size[i] = size;
    }
    check(regionblocks.size[i] == size, "block size changed");
    if (regionblocks.seen[i] != regionblocks.input) {
        // An input's first look: zeroed at both ends, where every store
        // puts its own header and its GC cage, so an unscrubbed block
        // fails any replay of two inputs (fuzz-regress)
        u8 *p = regionblocks.data[i];
        u8  z = 0;
        for (iz k = 0; k < 4096; k++) {
            z |= p[k] | p[size-1-k];
        }
        check(!z, "a region block not scrubbed");
    }
    regionblocks.seen[i] = regionblocks.input;
    return regionblocks.data[i];
}

// M13: the GC cage hook (swashm_Config.gcalloc, Cage), on one buffer of
// CAGEBYTES per Cage, mapped once per process. It checks every request
// against the shape swashm.h documents (one reservation, commits growing
// from the block's end, old the committed bytes, max the block's), fills
// what it hasn't committed with CAGEFILL, poisoned under ASan, and finds
// the fill intact as it commits and as the store releases: the library
// never touched the uncommitted part. Committed bytes read as zero.
enum : i64 { CAGEBYTES = 16<<20 };
enum : u8  { CAGEFILL = 0xa5 };

static void cagepoison(u8 *p, iz n, b32 on)
{
    #ifdef SMITH_ASAN
    if (on) {
        __asan_poison_memory_region(p, (uz)n);
    } else {
        __asan_unpoison_memory_region(p, (uz)n);
    }
    #else
    (void)p;
    (void)n;
    (void)on;
    #endif
}

static void cagefilled(u8 *p, iz n)
{
    cagepoison(p, n, 0);
    for (iz i = 0; i < n; i++) {
        check(p[i] == CAGEFILL, "the GC cage touched uncommitted bytes");
    }
}

static void *cagehook(void *ctx, void *ptr, swashm_Size old,
                      swashm_Size size, swashm_Size max)
{
    Cage *g = (Cage *)ctx;
    if (!g->buf) {
        g->buf = freshpages(0, CAGEBYTES);
    }
    if (!ptr) {
        check(!g->block && !old && size>0 && size<=max,
              "cage: a bad reservation");
        if (g->refuse || max>CAGEBYTES) {
            return 0;
        }
        cagepoison(g->buf, CAGEBYTES, 0);
        memset(g->buf, CAGEFILL, (uz)(max - size));
        memset(g->buf + (max - size), 0, (uz)size);
        cagepoison(g->buf, max - size, 1);
        g->block     = g->buf;
        g->len       = max;
        g->committed = size;
        g->reserves++;
        return g->block;
    }
    check(ptr==g->block && max==g->len && old==g->committed,
          "cage: a request for another block");
    if (!size) {
        cagefilled(g->block, g->len - g->committed);
        cagepoison(g->buf, CAGEBYTES, 0);
        g->block = 0;
        g->releases++;
        return 0;
    }
    check(size>old && size<=max, "cage: a bad commit");
    if (g->limit && size>g->limit) {
        return 0;
    }
    u8 *p = g->block + (max - size);
    cagefilled(p, size - old);
    memset(p, 0, (uz)(size - old));
    g->committed = size;
    return ptr;
}

// A REGION block; up to four.
[[maybe_unused]]
static u8 *regionblock(i32 i)
{
    return sizedblock(i, REGION);
}

// Zero the blocks the last input used, and start the next (inputarena).
[[maybe_unused]]
static void scrubblocks()
{
    Blocks *b = &regionblocks;
    for (i32 i = 0; i < countof(b->data); i++) {
        if (b->data[i] && b->seen[i]==b->input) {
            #ifdef SMITH_ASAN
            __asan_unpoison_memory_region(b->data[i], (uz)b->size[i]);
            #endif
            freshpages(b->data[i], b->size[i]);
        }
    }
    b->input++;
}

// The arena for smith and the loads, reset for each input, which also
// scrubs the region blocks: every smith harness calls it first.
[[maybe_unused]]
static Arena inputarena()
{
    scrubblocks();
    static u8 *mem;
    iz cap = 96<<20;
    if (!mem) {
        mem = (u8 *)malloc((uz)cap);
        check(!!mem, "out of memory");
    }
    return Arena{mem, mem+cap};
}

// Load a smith module, plainly or not; smith's modules always load, with
// 2.0 and the 3.0 features smith knows, and extra (fuzz_gc's
// SWASHM_F_GC, M11).
[[maybe_unused]]
static swashm_Module *loadsmithf(Arena *a, u8 *wasm, iz len, b32 plain,
                                 u32 extra, u32 flags = 0)
{
    swashm_Test t = {};
    t.plain = plain;
    swashm_testset(&t);
    iz                cap  = 16<<20;
    u8               *mem  = alloc<u8>(a, cap);
    swashm_Arena      perm = {(char *)mem, (char *)mem + cap};
    swashm_LoadConfig conf = {};
    conf.features = SWASHM_F_V2 | SWASHM_F_TAILCALL | SWASHM_F_EXTCONST |
                    SWASHM_F_MULTIMEMORY | SWASHM_F_MEMORY64 |
                    SWASHM_F_RELAXEDSIMD | SWASHM_F_FUNCREFS |
                    SWASHM_F_EXCEPTIONS | extra;
    conf.flags    = flags;          // fuzz_run's D: SWASHM_LOAD_DEBUG
    swashm_Load ld = swashm_load(&perm, swashm_Arena{}, {wasm, len}, &conf);
    swashm_testset(0);
    if (!ld.module) {
        fprintf(stderr, "%s: smith module rejected: status %d, offset "
                "%lld: %.*s\n", fuzzname, ld.status, (long long)ld.offset,
                (int)ld.message.len, (char *)ld.message.data);
        __builtin_trap();
    }
    return ld.module;
}

[[maybe_unused]]
static swashm_Module *loadsmith(Arena *a, u8 *wasm, iz len, b32 plain)
{
    return loadsmithf(a, wasm, len, plain, 0);
}

// Resume yields until the call or instantiation ends otherwise.
[[maybe_unused]]
static swashm_Result settle(Run *r, swashm_Result res)
{
    checktop(res);
    while (res.status==SWASHM_YIELDED && res.resumable) {
        res = swashm_resume(r->x);
        checktop(res);
    }
    return res;
}

// What a run collects at its stops, whose stopped frames, or arguments
// of a call stopped at entry, are then roots: nothing; its exception
// heap (M10); or its GC heap, verified after, by a major collection,
// after one of the exceptions as in gcmajor, by a minor one, or by each
// of the three in turn. Stress mode collects at allocations alone, so it
// never reads the map of a cell where only a charge or a debug site
// pauses. Returns what it cost: the collector's work, and a unit for
// each frame and for 8 live bytes, which the verifier goes through.
enum { SC_NONE, SC_EXN, SC_MAJOR, SC_MINOR, SC_TURNS };

[[maybe_unused]]
static i64 stopcollect(Run *r, i32 how, i32 *turn)
{
    i64 cost = swashm_backtrace(r->x, 0, 0);
    if (how == SC_TURNS) {
        how = SC_EXN + (*turn)++%3;
    }
    if (how != SC_MINOR) {
        cost += swashm_testcollect(r->store).work;
    }
    if (how == SC_EXN) {
        return cost;
    }
    swashm_TestGc t = how==SC_MAJOR ? swashm_testgc(r->store)
                                    : swashm_testgcminor(r->store);
    check(!!t.verified, "the GC heap failed to verify at a stop");
    return cost + t.work + t.livebytes/8;
}

// Fuel handed out in pieces, with interrupts: the sliced side of the
// resume oracles. given counts the fuel set so far, of budget. With
// fine, a call starts on none, and up to fine of its OUTOFFUEL stops,
// BURST after each piece, get just what the stopped step needs, so that
// it stops at BURST charges in a row, wherever the pieces, whose sizes
// are random, have taken it. Those stops draw nothing from s. With
// collect, an input's stops collect until they have cost STOPWORK in
// all: most cost under 100,000 units, but one with a deep stack and many
// small pieces took 46 s.
enum { FINE = 96, BURST = 32, STOPWORK = 1<<22 };
struct Slicer {
    Stream *s;
    i64     budget;
    i64     given;
    i64     last;                   // the fuel after the latest setfuel
    i32     interruptpct;
    i32     collect;                // SC_*: at every stop
    i32     turn;                   //   for SC_TURNS
    i64     spent;                  //   what those have cost
    i32     fine;                   // such stops per call, 0 or FINE,
    i32     left;                   //   those left in this call, and
    i32     burst;                  //   in a row
};

[[maybe_unused]]
static i64 chunk(Stream *s)
{
    switch (below(s, 6)) {
    case 0:  return 1 + below(s, 4);
    case 1:  return 1 + below(s, 64);
    case 2:  return 1 + below(s, 4096);
    case 3:  return 1 + (i64)(drawbits(s, 3) & 0xfffff);
    case 4:  return 1<<16;
    }
    return 1<<20;
}

[[maybe_unused]]
static void startslices(Slicer *sl, Run *r)
{
    sl->given = chunk(sl->s);
    sl->given = sl->given<sl->budget ? sl->given : sl->budget;
    sl->left  = sl->fine;
    sl->burst = BURST;
    if (sl->fine) {
        sl->given = 0;
    }
    sl->last  = sl->given;
    swashm_setfuel(r->x, sl->given);
    if (below(sl->s, 100) < sl->interruptpct) {
        swashm_interrupt(r->x);
    }
}

// Drive a sliced call or instantiation to its end: refuel OUTOFFUEL
// stops in pieces until the budget is spent, resume the other stops.
// Checks that fuel never increases and that a stop could not pay.
[[maybe_unused]]
static swashm_Result drive(Slicer *sl, Run *r, swashm_Result res)
{
    b32 again = 0;                  // the last stop was for fuel too
    checktop(res);
    while (res.resumable) {
        i64 fuel = swashm_fuel(r->x);
        b32 same = again && fuel==sl->last;
        b32 step = 0;
        again = res.status == SWASHM_OUTOFFUEL;
        check(fuel <= sl->last, "fuel increased");
        if (res.status == SWASHM_OUTOFFUEL) {
            check(res.need>0 && fuel<res.need, "a stop that fuel could pay");
            if (sl->given == sl->budget) {
                break;
            }
            step = sl->left>0 && sl->burst>0;
            sl->left  -= step;
            sl->burst  = step ? sl->burst-1 : (i32)BURST;
            i64 g = step ? res.need-fuel : chunk(sl->s);
            g = g<sl->budget-sl->given ? g : sl->budget-sl->given;
            sl->given += g;
            sl->last   = fuel + g;
            swashm_setfuel(r->x, sl->last);
        } else {
            check(res.status==SWASHM_INTERRUPTED ||
                  res.status==SWASHM_YIELDED, "a resumable non-stop");
        }
        if (!step && below(sl->s, 100)<sl->interruptpct) {
            swashm_interrupt(r->x);
        }
        if (sl->collect && sl->spent<STOPWORK && !(same && again)) {
            // Once a step: an allocation that has to collect does it
            // again after each of these, for more debt than the grant
            sl->spent += stopcollect(r, sl->collect, &sl->turn);
        }
        res = swashm_resume(r->x);
        checktop(res);
    }
    check(swashm_fuel(r->x) <= sl->last, "fuel increased");
    return res;
}

// The twin's throws (M10), 0 without tags.
[[maybe_unused]]
static u64 twinthrows(Run *r, Exports *e)
{
    return e->throws<0 ? 0 : globalkey(r, e->throws);
}

// The twin's count, its peer's added.
[[maybe_unused]]
static u64 twincount(Run *r, Exports *e)
{
    u64 n = e->count<0 ? 0 : globalkey(r, e->count);
    if (r->peer) {
        swashm_Extern c = swashm_export(r->peer, swashm_str("count"));
        if (c.kind == SWASHM_EXTERN_GLOBAL) {
            n += valkey(r, swashm_globalget(c.as.global));
        }
    }
    return n;
}
#endif


#ifdef SMITH_MAIN
// Standalone: write modules for other tools to check.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void writefile(char const *path, u8 *p, iz len)
{
    FILE *f = fopen(path, "wb");
    if (!f || fwrite(p, 1, (uz)len, f)!=(uz)len || fclose(f)) {
        fprintf(stderr, "smith: cannot write %s\n", path);
        exit(1);
    }
}

// Input i of the pseudo-random ones that -n and -c take. With -g, three
// in four have the byte for SMITH_MORE, which chance would give to one in
// 32.
static void randinput(u64 *rng, SmithConfig cfg, i32 i, u8 *in, iz len)
{
    for (iz k = 0; k < len; k++) {
        *rng = *rng*0x3243f6a8885a308d + 1;
        in[k] = (u8)(*rng >> 56);
    }
    if ((cfg.features & SMITH_MORE) && i%4) {
        in[0] = (u8)(SMITH_LEADMORE | (in[0] & 7));
    }
}

// The census (-c): how often each SIMD opcode appears in the modules,
// before encoding, and functions with entry sets (entrysets: zeros, and
// a nonzero first); reports and fails on every one below min. With 3.0
// features (-x), also return_call, return_call_indirect, and modules
// with extended constants, with peer imports, and (-r) prologues with
// a tail call, and calling through a table, the peer and a host. With
// M7's (-y), also smith_mem.cpp's memcensus items. With M8's (-z),
// also the relaxed SIMD opcodes (vallowed's). With M9's (-w),
// also smith_refs.cpp's instructions in code that runs (Func.live:
// with -r, the prologues'), modules with declared subtypes, explicit
// rec groups, non-null locals and non-null tables, and (-r) prologues
// calling through call_ref; and never a peer prologue passing a
// function of a declared type. With M10's (-v), also smith_exn.cpp's
// exncensus items, with M11's (-u) smith_gc.cpp's gccensus items, and
// with SMITH_MORE's (-g) smith_rec.cpp's reccensus items, and
// smith_shape.cpp's and smith_wrap.cpp's (Module.shapes, Module.wraps).
static i32 census(Arena perm, SmithConfig cfg, i32 n, i32 min)
{
    i64 m10[NEXNCENSUS] = {};
    i64 m11[NGCCENSUS] = {};
    i64 mrec[NRECCENSUS] = {};
    i64 shapes[MAXSHAPES] = {};
    i64 wraps[MAXWRAPS] = {};
    static i64 counts[276];
    static i64 m7[NMEMCENSUS];
    i64 m9[10] = {};                // 0x14 0x15 0xd4 0xd5 0xd6, modules,
                                    //   ref prologues
    i64 m6[8] = {};                 // 0x12, 0x13, ext, peer, prologues
    i64 badpeer = 0;                // peer prologues, callee not plain
    i64 entry[2] = {};              // entrysets: zeros, a nonzero first
    u64 rng = 1;
    for (i32 i = 0; i < n; i++) {
        Arena a   = perm;
        iz    len = 64 + (i32)(i % 4096);
        u8   *in  = alloc<u8>(&a, len);
        randinput(&rng, cfg, i, in, len);
        Src     s = {in, len, 0};
        Module *m = alloc<Module>(&a);
        m->cfg = cfg;
        genmodule(m, &s, &a);
        for (i32 f = 0; f < m->nfuncs; f++) {
            for (i32 k = 0; k < m->funcs[f].len; k++) {
                i32 op = m->funcs[f].code[k].op;
                if (op>=OP_SIMD && op<OP_SIMD+276) counts[op-OP_SIMD]++;
                m6[0] += op == 0x12;
                m6[1] += op == 0x13;
                if (k < m->funcs[f].live) {
                    m9[0] += op == 0x14;
                    m9[1] += op == 0x15;
                    m9[2] += op == 0xd4;
                    m9[3] += op == 0xd5;
                    m9[4] += op == 0xd6;
                }
            }
            entry[0] += m->funcs[f].entry >= 1;
            entry[1] += m->funcs[f].entry == 2;
            m6[4] += m->ptail[f];
            m6[5] += m->pkind[f] == PRO_INDIRECT;
            m6[6] += m->pkind[f] == PRO_PEER;
            m6[7] += m->pkind[f] == PRO_HOST;
            m9[9] += m->pkind[f] == PRO_REF;
            if (m->pkind[f] == PRO_PEER) {
                Decl *d = m->decls + m->funcs[m->pcallee[f]].type;
                badpeer += !plaindecl(d);
            }
        }
        u32 used = usesfeatures(m);
        m6[2] += !!(used & SMITH_EXTCONST);
        m6[3] += !!(used & SMITH_PEER);
        memcensus(m, m7);
        b32 sub = 0, rec = 0, loc = 0, tab = 0;
        for (i32 t = 0; t < m->ntypes; t++) {
            sub |= !!m->decls[t].super;
            rec |= m->decls[t].rec > 0;
        }
        for (i32 f = 0; f < m->nfuncs; f++) {
            for (i32 k = 0; k < m->funcs[f].nuser; k++) {
                loc |= nonnull(m->funcs[f].locals[k]);
            }
        }
        for (i32 t = 0; t < m->ntables; t++) {
            tab |= !!m->tables[t].initf;
        }
        m9[5] += sub;
        m9[6] += rec;
        m9[7] += loc;
        m9[8] += tab;
        exncensus(m, m10);
        gccensus(m, m11);
        reccensus(m, mrec);
        for (i32 k = 0; k < MAXSHAPES; k++) {
            shapes[k] += m->shapes[k];
        }
        for (i32 k = 0; k < MAXWRAPS; k++) {
            wraps[k] += m->wraps[k];
        }
    }
    i32 low = 0;
    static char const *whatentry[] = {
        "entry zero sets", "entry sets with a nonzero first",
    };
    for (i32 i = 0; i < countof(entry); i++) {
        if (entry[i] < min) {
            printf("smith: %s appear %lld times, below %d\n",
                   whatentry[i], (long long)entry[i], min);
            low++;
        }
    }
    static char const *what[] = {
        "return_call", "return_call_indirect", "extended constants",
        "peer imports", "tail call prologues", "indirect prologues",
        "peer prologues", "host prologues",
    };
    for (i32 i = 0; cfg.features && i < countof(m6); i++) {
        if (m6[i]<min && (i<4 || cfg.recurse) && (i!=3 || !cfg.diff)) {
            printf("smith: %s appear %lld times, below %d\n", what[i],
                   (long long)m6[i], min);
            low++;
        }
    }
    if (badpeer) {
        // The peer's f7 calls through (type (func)), final and alone in
        // its group: a declared type is not it, nor a subtype of it
        printf("smith: %lld peer prologues pass a function of a declared"
               " type\n", (long long)badpeer);
        low++;
    }
    for (i32 i = 0; (cfg.features & SMITH_M7) && i < NMEMCENSUS; i++) {
        MemCensus c = memcensusitem(cfg, i);
        if (c.what && m7[i]<min) {
            printf("smith: %s", c.what);
            if (c.op >= 0) {
                printf(" 0x%x", c.op);
            }
            printf(" appear %lld times, below %d\n", (long long)m7[i], min);
            low++;
        }
    }
    static char const *what9[] = {
        "call_ref", "return_call_ref", "ref.as_non_null", "br_on_null",
        "br_on_non_null", "declared subtypes", "explicit rec groups",
        "non-null locals", "non-null tables", "ref prologues",
    };
    for (i32 i = 0; (cfg.features & SMITH_M9) && i < countof(m9); i++) {
        if (m9[i]<min && (i<9 || cfg.recurse)) {
            printf("smith: %s appear %lld times, below %d\n", what9[i],
                   (long long)m9[i], min);
            low++;
        }
    }
    for (i32 i = 0; (cfg.features & SMITH_M10) && i < NEXNCENSUS; i++) {
        if (m10[i]<min && (!cfg.recurse || exncensusmodule(i))) {
            printf("smith: %s appear %lld times, below %d\n",
                   exncensusname(i), (long long)m10[i], min);
            low++;
        }
    }
    for (i32 i = 0; (cfg.features & SMITH_M11) && i < NGCCENSUS; i++) {
        if (m11[i]<min && (!cfg.recurse || i>=GC_SUBS)) {
            printf("smith: %s appear %lld times, below %d\n",
                   gccensusname(i), (long long)m11[i], min);
            low++;
        }
    }
    for (i32 i = 0; (cfg.features & SMITH_RECFUNCS) && i < NRECCENSUS; i++) {
        if (mrec[i]<min && (!cfg.recurse || i>=RC_FUNCFIELD)) {
            printf("smith: %s appear %lld times, below %d\n",
                   reccensusname(i), (long long)mrec[i], min);
            low++;
        }
    }
    for (i32 i = 0; (cfg.features & SMITH_SHAPES) && i < MAXSHAPES; i++) {
        if (shapes[i] < min) {
            printf("smith: %s appear %lld times, below %d\n",
                   shapecensusname(i), (long long)shapes[i], min);
            low++;
        }
    }
    for (i32 i = 0; (cfg.features & SMITH_WRAPS) && i < MAXWRAPS; i++) {
        if (wraps[i] < min) {
            printf("smith: %s appear %lld times, below %d\n",
                   wrapcensusname(i), (long long)wraps[i], min);
            low++;
        }
    }
    Module *cm = alloc<Module>(&perm);  // vallowed's view of cfg
    cm->cfg      = cfg;
    cm->features = cfg.features;
    for (i32 i = 0; i < countof(vops); i++) {
        if (!vallowed(cm, vops+i)) {
            continue;
        }
        for (i32 sub = vops[i].first; sub <= vops[i].last; sub++) {
            if (counts[sub] < min) {
                printf("smith: 0xfd %d appears %lld times, below %d\n", sub,
                       (long long)counts[sub], min);
                low++;
            }
        }
    }
    return low ? 1 : 0;
}

int main(int argc, char **argv)
{
    SmithConfig cfg  = {};
    b32         twin = 0;
    i32         n    = 0;
    i32         min  = -1;
    char       *dir  = 0;
    b32         peer = 0;
    for (i32 i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-t")) {
            twin = 1;
        } else if (!strcmp(argv[i], "-x")) {
            cfg.features = SMITH_M6;
        } else if (!strcmp(argv[i], "-y")) {
            cfg.features = SMITH_M6 | SMITH_M7;
        } else if (!strcmp(argv[i], "-z")) {
            cfg.features = SMITH_M6 | SMITH_M7 | SMITH_M8;
        } else if (!strcmp(argv[i], "-w")) {
            cfg.features = SMITH_M6 | SMITH_M7 | SMITH_M8 | SMITH_M9;
        } else if (!strcmp(argv[i], "-v")) {
            cfg.features = SMITH_M6 | SMITH_M7 | SMITH_M8 | SMITH_M9 |
                           SMITH_M10;
        } else if (!strcmp(argv[i], "-u")) {
            cfg.features = SMITH_M6 | SMITH_M7 | SMITH_M8 | SMITH_M9 |
                           SMITH_M10 | SMITH_M11;
        } else if (!strcmp(argv[i], "-g")) {
            cfg.features = SMITH_M6 | SMITH_M7 | SMITH_M8 | SMITH_M9 |
                           SMITH_M10 | SMITH_M11 | SMITH_MORE;
        } else if (!strcmp(argv[i], "-p")) {
            peer = 1;
        } else if (!strcmp(argv[i], "-r")) {
            cfg.recurse = 1;
        } else if (!strcmp(argv[i], "-d")) {
            cfg.diff = 1;
        } else if (!strcmp(argv[i], "-3")) {
            cfg.wasm3 = 1;
        } else if (!strcmp(argv[i], "-n") && i+2 < argc) {
            n   = atoi(argv[++i]);
            dir = argv[++i];
        } else if (!strcmp(argv[i], "-c") && i+2 < argc) {
            min = atoi(argv[++i]);
            n   = atoi(argv[++i]);
        } else {
            fprintf(stderr, "usage: smith [-t] [-r] [-d] [-3] "
                    "[-x | -y | -z | -w | -v | -u | -g] "
                    "[-p | -n N DIR | -c MIN N]\n");
            return 1;
        }
    }

    // Static and volatile: still reachable at exit, so LeakSanitizer
    // stays quiet. Without volatile, clang drops the never-read store.
    static u8 *volatile mem;
    iz    cap  = 64<<20;
    mem        = (u8 *)malloc((uz)cap);
    Arena perm = {mem, mem+cap};
    if (min >= 0) {
        return census(perm, cfg, n, min);
    }
    if (peer) {
        Module *pm  = alloc<Module>(&perm);
        genpeer(pm, &perm);
        u8     *out = alloc<u8>(&perm, MAXOUT);
        iz      len = encode(out, pm, twin, perm);
        fwrite(out, 1, (uz)len, stdout);
        return fflush(stdout) || ferror(stdout);
    }
    if (!dir) {
        static u8 input[1<<20];
        iz len = (iz)fread(input, 1, sizeof(input), stdin);
        Smith r = smith(&perm, input, len, cfg);
        fwrite(twin ? r.twin : r.wasm, 1, (uz)(twin ? r.twinlen : r.len),
               stdout);
        return fflush(stdout) || ferror(stdout);
    }

    u64 rng = 1;
    for (i32 i = 0; i < n; i++) {
        Arena a   = perm;
        iz    len = 64 + (i32)(i % 4096);
        u8   *in  = alloc<u8>(&a, len);
        randinput(&rng, cfg, i, in, len);
        Smith r = smith(&a, in, len, cfg);
        char  path[4096];
        snprintf(path, sizeof(path), "%s/%d.wasm", dir, i);
        writefile(path, r.wasm, r.len);
        snprintf(path, sizeof(path), "%s/%d.twin.wasm", dir, i);
        writefile(path, r.twin, r.twinlen);
    }
    return 0;
}
#endif
