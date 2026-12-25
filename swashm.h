// swashm: WebAssembly interpreter library, fuel-metered and sandboxed
//
// swashm decodes, validates, translates and runs WebAssembly modules
// without a JIT. A misbehaving module can trap, run out of fuel or exhaust
// a configured limit, and it can never touch host memory outside what
// swashm was given. swashm allocates only from arenas the host hands it,
// keeps no global state, does no I/O, and needs nothing from libc but
// memcpy, memmove and memset (and bzero on Darwin, __bzero for x86), which
// compilers may emit. It implements Wasm 2.0, and Wasm 3.0 features as
// they land, each behind its own feature bit (see SWASHM_F_*). The default
// load enables every implemented feature; SWASHM_F_V2 gives 2.0 verdicts.
//
// Loading, instantiating and calling:
//
//     swashm_Load ld = swashm_load(&perm, scratch, wasm, 0);
//     if (!ld.module) fail(ld.message, ld.offset);
//     swashm_Store *s = swashm_newstore(&region, 0);    // takes all of region
//     swashm_Exec  *x = swashm_newexec(s, 0);
//     swashm_Result r = swashm_instantiate(x, ld.module, imports, nimports);
//     if (r.status) fail(r.message, 0);
//     swashm_Func  *f = swashm_export(r.instance, swashm_str("fib")).as.func;
//     swashm_Val    a = {SWASHM_I32, {.i32 = 35}};
//     swashm_Val    v;
//     r = swashm_call(x, f, &a, 1, &v, 1);             // v.as.i32 on success
//
// Objects. A module is immutable once loaded and may be shared by any
// number of stores, on any threads. A store owns one memory region and
// everything created in it: instances, functions, memories, tables,
// globals, tags, linkers and execs. An exec is an execution context: a
// value stack, call frames, fuel, and at most one suspended call. A
// store, and everything in it, is used by one thread at a time; the
// only exceptions are swashm_interrupt and swashm_debugpause.
//
// Lifetimes. A module must outlive every store that instantiated it, and
// with SWASHM_LOAD_BORROW the input bytes must outlive the module. Bytes
// changed after loading change only the borrowed data segments, names
// and custom sections, which are read from them as they are; a debug
// module's must not change at all, since its views read the code
// again. All store objects live until the host discards the region;
// nothing is freed individually. swashm_release returns memories
// obtained through a swashm_Alloc hook. Strings returned are borrowed:
// module strings live with the module, messages are static unless
// noted. A debug hook's event lives until the hook returns, and debug
// views as Debugging says.
//
// Values cross this interface as bits: f32 and f64 travel as their IEEE
// encodings, v128 as its 16-byte little-endian image on every host.
//
// Floating point environment: the calling thread must be in the default
// IEEE mode (round to nearest even, no flush to zero, no FP exception
// traps). swashm neither sets nor restores it.
//
// Host callbacks must return normally: no C++ exception or longjmp may
// pass through swashm frames.
//
// This is free and unencumbered software released into the public domain.
#ifndef SWASHM_H
#define SWASHM_H

#ifdef __cplusplus
extern "C" {
#endif

#define SWASHM_VERSION      "0.6.0"
#define SWASHM_FUELVERSION  3                       // the fuel cost schedule
#define SWASHM_FUELMAX      0x4000000000000000LL    // 2^62, "unlimited" fuel

// Signed size, as ptrdiff_t, without including a system header.
#if defined(__PTRDIFF_TYPE__)
typedef __PTRDIFF_TYPE__ swashm_Size;
#else
#  include <stddef.h>
typedef ptrdiff_t swashm_Size;
#endif

// swashm assumes 32-bit int and 64-bit long long, as on every GCC and
// Clang target it supports. This fails to compile otherwise.
typedef char swashm_Assumptions[
    sizeof(int)==4 && sizeof(long long)==8 ? 1 : -1];

// Memory the host lends: allocations take from beg upward. Temporary
// work may also borrow from end downward, and returns it before the
// call that borrowed it returns.
typedef struct {
    char *beg;
    char *end;
} swashm_Arena;

// A counted string, not null-terminated.
typedef struct {
    unsigned char *data;
    swashm_Size    len;
} swashm_Str;

// A swashm_Str for a string literal.
#ifdef __cplusplus
#  define swashm_str(s) \
    (swashm_Str{(unsigned char *)(s), (swashm_Size)(sizeof(s) - 1)})
#else
#  define swashm_str(s) \
    ((swashm_Str){(unsigned char *)(s), (swashm_Size)(sizeof(s) - 1)})
#endif

typedef struct swashm_Module   swashm_Module;    // validated and translated
typedef struct swashm_Store    swashm_Store;     // owner of runtime objects
typedef struct swashm_Exec     swashm_Exec;      // execution context
typedef struct swashm_Instance swashm_Instance;  // an instantiated module
typedef struct swashm_Func     swashm_Func;      // Wasm or host function
typedef struct swashm_FuncType swashm_FuncType;  // a store's function type
typedef struct swashm_Table    swashm_Table;
typedef struct swashm_Memory   swashm_Memory;
typedef struct swashm_Global   swashm_Global;
typedef struct swashm_Tag      swashm_Tag;       // exception tag (3.0)
typedef struct swashm_Linker   swashm_Linker;    // name-based import resolution


// Status and traps

// Status of every operation that can fail. Load reports MALFORMED,
// INVALID, LIMIT or OOM; execution reports the rest.
enum {
    SWASHM_OK,
    SWASHM_MALFORMED,       // load: not a well-formed binary
    SWASHM_INVALID,         // load: well-formed but fails validation
    SWASHM_LIMIT,           // exceeds an implementation limit, or uses a
                            //   feature that the load's config leaves out
    SWASHM_OOM,             // an arena or the swashm_Alloc hook ran out
    SWASHM_LINKERR,         // instantiate: missing or mismatched import
    SWASHM_TRAP,            // a Wasm trap, see swashm_Result.trap
    SWASHM_EXCEPTION,       // an uncaught Wasm exception (3.0)
    SWASHM_EXHAUSTED,       // value stack, frame records or reentry depth
                            //   ran out ("call stack exhausted")
    SWASHM_OUTOFFUEL,       // stopped before a step fuel can't pay for
    SWASHM_INTERRUPTED,     // stopped by swashm_interrupt
    SWASHM_YIELDED,         // stopped because a host function asked
    SWASHM_DEBUGSTOP,       // stopped because the debug hook asked
    SWASHM_BADCALL,         // API misuse: wrong store, state, count or type
};

// Trap codes, each with the reference interpreter's message.
enum {
    SWASHM_TRAP_UNREACHABLE = 1,    // "unreachable"
    SWASHM_TRAP_MEMORY,             // "out of bounds memory access"
    SWASHM_TRAP_TABLE,              // "out of bounds table access"
    SWASHM_TRAP_UNDEFINED,          // "undefined element"
    SWASHM_TRAP_UNINITIALIZED,      // "uninitialized element"
    SWASHM_TRAP_SIGNATURE,          // "indirect call type mismatch"
    SWASHM_TRAP_DIVZERO,            // "integer divide by zero"
    SWASHM_TRAP_OVERFLOW,           // "integer overflow"
    SWASHM_TRAP_CONVERSION,         // "invalid conversion to integer"
    SWASHM_TRAP_NULLFUNC,           // "null function reference" (3.0)
    SWASHM_TRAP_NULLREF,            // "null reference" (3.0)
    SWASHM_TRAP_NULLEXN,            // "null exception reference" (3.0)
    SWASHM_TRAP_HOST,               // a host function trapped: its message
    SWASHM_TRAP_INTERNAL,           // swashm caught a broken invariant of its
                                    //   own; a bug report, never unsafety
    SWASHM_TRAP_CAST,               // "cast failure" (GC)
    SWASHM_TRAP_ARRAY,              // "out of bounds array access" (GC)
    SWASHM_TRAP_NULLSTRUCT,         // "null structure reference" (GC)
    SWASHM_TRAP_NULLARRAY,          // "null array reference" (GC)
    SWASHM_TRAP_NULLI31,            // "null i31 reference" (GC)
};

// The name of a status, e.g. "out of fuel", for diagnostics.
swashm_Str swashm_statusname(int status);


// Value types and values

// A value type. For a numeric, vector or abstract reference type the
// low byte is the binary encoding's code. Reference types are nullable
// unless SWASHM_NONNULL is set, so SWASHM_FUNCREF is funcref, (ref null
// func), and SWASHM_FUNCREF | SWASHM_NONNULL is (ref func). A concrete
// reference type (3.0, SWASHM_F_FUNCREFS) is not its binary code
// (0x63/0x64 and an index): it is 0x201, SWASHM_CONCRETE with low byte
// 0x01, plus SWASHM_NONNULL for (ref $t), and a function type's index
// in the upper 32 bits, relative to the module in module introspection
// (importinfo, exportinfo, modulesig) and to the store everywhere else.
// Recognize one by (t & SWASHM_CONCRETE), and build one only with
// swashm_reftype: other bits with SWASHM_CONCRETE are not a type. A
// value's type must be its slot's declared type exactly; a (ref $t)
// holds a function whose type is $t or a declared subtype of it. With
// SWASHM_F_GC a module's concrete types may also be struct and array
// types, which the host meets in signatures and values (a word in ref)
// and gets for its own signatures from swashm_storetype.
typedef unsigned long long swashm_Type;

enum {
    SWASHM_I32           = 0x7f,
    SWASHM_I64           = 0x7e,
    SWASHM_F32           = 0x7d,
    SWASHM_F64           = 0x7c,
    SWASHM_V128          = 0x7b,
    SWASHM_FUNCREF       = 0x70,     // (ref null func)
    SWASHM_EXTERNREF     = 0x6f,     // (ref null extern)
    SWASHM_EXNREF        = 0x69,     // (ref null exn), 3.0
    SWASHM_NULLFUNCREF   = 0x73,     // (ref null nofunc), 3.0
    SWASHM_NULLEXTERNREF = 0x72,     // (ref null noextern), 3.0
    SWASHM_NULLEXNREF    = 0x74,     // (ref null noexn), 3.0
    SWASHM_ANYREF        = 0x6e,     // (ref null any), GC
    SWASHM_EQREF         = 0x6d,     // (ref null eq), GC
    SWASHM_I31REF        = 0x6c,     // (ref null i31), GC
    SWASHM_STRUCTREF     = 0x6b,     // (ref null struct), GC
    SWASHM_ARRAYREF      = 0x6a,     // (ref null array), GC
    SWASHM_NULLREF       = 0x71,     // (ref null none), GC
    SWASHM_NONNULL       = 0x100,    // flag: (ref ht), not (ref null ht)
    SWASHM_CONCRETE      = 0x200,    // flag: concrete heap type, index above
    SWASHM_I8            = 0x78,     // packed storage, GC: never a value
    SWASHM_I16           = 0x77,     //   type (swashm_TypeInfo.elem only)
};

// The 16-byte little-endian image of a v128, on every host.
typedef struct {
    unsigned char bytes[16];
} swashm_V128;

// An untagged value. Integers are sign-agnostic: i32 and i64 hold the
// bits. f32 and f64 hold IEEE encodings. A funcref, nullfuncref or
// concrete (ref null? $t) of a function type is a function or 0 in
// func, never in ref. An externref or exnref is a reference word in ref,
// 0 for null (see below), and so is any GC value (anyref, eqref, i31ref,
// structref, arrayref, nullref and concrete struct and array types).
typedef union {
    int                i32;
    long long          i64;
    unsigned           f32;
    unsigned long long f64;
    swashm_V128        v128;
    swashm_Func       *func;
    unsigned long long ref;
} swashm_Value;

// A value with its type, for the checked interfaces.
typedef struct {
    swashm_Type  type;
    swashm_Value as;
} swashm_Val;

// externref words: 0 is null, and a host payload p below 2^62 is
// (p << 2 | 2), so that payload 0 is a non-null reference. With GC an
// externref may also hold an externalized GC value (extern.convert_any):
// a word whose low two bits are not 10, opaque to the host, which
// swashm_externpayload does not decode (see "GC" below).
#define swashm_externref(p)       ((((unsigned long long)(p)) << 2) | 2)
#define swashm_externpayload(r)   (((unsigned long long)(r)) >> 2)


// Loading

// Feature bits for swashm_LoadConfig.features. Zero selects everything
// implemented; any other mask selects exactly its features plus their
// dependencies, MVP always included. With a feature off, a module that
// uses it gets the verdict the older specification gave it (usually
// SWASHM_MALFORMED), so a 2.0 mask reproduces the 2.0 test suite. With
// SWASHM_F_FUNCREFS but not SWASHM_F_GC, one that uses GC is SWASHM_LIMIT.
enum {
    SWASHM_F_MVP         = 1<<0,    // 1.0; implied by any nonzero mask
    SWASHM_F_POSTMVP     = 1<<1,    // 2.0 except SIMD: sign extension,
                                    //   saturating conversions, multi-value,
                                    //   reference types, bulk memory,
                                    //   mutable global imports
    SWASHM_F_SIMD        = 1<<2,    // 2.0 fixed-width SIMD
    SWASHM_F_TAILCALL    = 1<<3,    // 3.0 tail calls
    SWASHM_F_EXTCONST    = 1<<4,    // 3.0 extended constant expressions
    SWASHM_F_MULTIMEMORY = 1<<5,    // 3.0 multiple memories
    SWASHM_F_MEMORY64    = 1<<6,    // 3.0 64-bit memories and tables
    SWASHM_F_RELAXEDSIMD = 1<<7,    // 3.0 relaxed SIMD, deterministic;
                                    //   needs SWASHM_F_SIMD
    SWASHM_F_FUNCREFS    = 1<<8,    // 3.0 typed function references, rec
                                    //   groups and subtypes of function
                                    //   types; return_call_ref also
                                    //   needs SWASHM_F_TAILCALL
    SWASHM_F_EXCEPTIONS  = 1<<9,    // 3.0 exception handling: tags,
                                    //   throw, throw_ref, try_table,
                                    //   exnref; needs SWASHM_F_FUNCREFS
    SWASHM_F_GC          = 1<<10,   // 3.0 garbage collection: struct and
                                    //   array types, i31, casts, the any
                                    //   and eq hierarchies; needs
                                    //   SWASHM_F_FUNCREFS
    SWASHM_F_V2 = SWASHM_F_MVP | SWASHM_F_POSTMVP | SWASHM_F_SIMD,
    SWASHM_F_V3 = SWASHM_F_V2 | SWASHM_F_TAILCALL | SWASHM_F_EXTCONST |
                  SWASHM_F_MULTIMEMORY | SWASHM_F_MEMORY64 |
                  SWASHM_F_RELAXEDSIMD | SWASHM_F_FUNCREFS |
                  SWASHM_F_EXCEPTIONS | SWASHM_F_GC,
};

// Flags for swashm_LoadConfig.flags.
enum {
    SWASHM_LOAD_BORROW   = 1<<0,    // point into the input bytes instead of
                                    //   copying data segments, names and
                                    //   custom sections
    SWASHM_LOAD_NAMES    = 1<<1,    // decode the name section, for backtraces
    SWASHM_LOAD_CUSTOM   = 1<<2,    // keep custom sections (swashm_customat)
    SWASHM_LOAD_CANONNAN = 1<<3,    // deterministic floats: every NaN result
                                    //   is the canonical NaN
    SWASHM_LOAD_DEBUG    = 1<<4,    // translate for debugging: a probe before
                                    //   every instruction (see Debugging)
};

typedef struct {                    // zero fields take the defaults shown
    unsigned features;              // SWASHM_F_* (everything implemented)
    unsigned flags;                 // SWASHM_LOAD_* (none)
} swashm_LoadConfig;

// The outcome of swashm_load. On failure, message is static text worded
// like the reference interpreter's, so test runners can match prefixes.
typedef struct {
    swashm_Module *module;          // 0 on failure
    int            status;          // OK, MALFORMED, INVALID, LIMIT or OOM
    int            func;            // function index of the error, or -1
    swashm_Size    offset;          // byte offset of the error in the input
    swashm_Str     message;
} swashm_Load;

// Decode, validate and translate a binary module. The module and its
// translated code are allocated from *perm; on failure *perm is left
// exactly as it was. Temporary work comes from the end of scratch, or
// from the end of *perm when scratch is empty. Work and memory are
// linear in the input length: perm takes at most PERM_PER_BYTE bytes
// per input byte plus PERM_FIXED, and scratch at most SCRATCH_PER_BYTE
// bytes per byte of the largest function body plus SCRATCH_FIXED; with
// SWASHM_LOAD_DEBUG, PERM_PER_BYTE_DEBUG and SCRATCH_PER_BYTE_DEBUG
// instead of the per-byte rates.
// Custom sections other than "name", their ids and sizes included,
// take at most PERM_PER_CUSTOM_BYTE per byte instead, in either mode. A
// null config takes the defaults.
swashm_Load swashm_load(swashm_Arena *perm, swashm_Arena scratch,
                        swashm_Str wasm, swashm_LoadConfig *);

// swashm_load's memory bounds, for sizing arenas.
enum {
    SWASHM_LOAD_PERM_PER_BYTE    = 64,
    SWASHM_LOAD_PERM_FIXED       = 1<<16,
    SWASHM_LOAD_PERM_PER_BYTE_DEBUG = 96,
    SWASHM_LOAD_PERM_PER_CUSTOM_BYTE = 12,
    SWASHM_LOAD_SCRATCH_PER_BYTE = 160,
    SWASHM_LOAD_SCRATCH_PER_BYTE_DEBUG = 192,
    SWASHM_LOAD_SCRATCH_FIXED    = 5<<20,
};


// Module introspection

enum {
    SWASHM_EXTERN_FUNC = 1,
    SWASHM_EXTERN_TABLE,
    SWASHM_EXTERN_MEMORY,
    SWASHM_EXTERN_GLOBAL,
    SWASHM_EXTERN_TAG,              // 3.0
};

// Flags in swashm_ExternType.flags.
enum {
    SWASHM_HASMAX  = 1<<0,          // table or memory: max is present
    SWASHM_ADDR64  = 1<<1,          // table or memory: 64-bit addresses (3.0)
    SWASHM_MUTABLE = 1<<2,          // global: mutable
    SWASHM_SHARED  = 1<<3,          // memory: shared (reserved for threads)
};

// A function or tag signature. The arrays are borrowed from the module
// or store they came from. v128 counts once here, but takes two slots
// in the raw interfaces.
typedef struct {
    swashm_Type *params;
    swashm_Type *results;
    int          nparams;
    int          nresults;
} swashm_Signature;

// The type of an import, export or extern. Fields not used by the kind
// are zero.
typedef struct {
    int                kind;        // SWASHM_EXTERN_*, 0 for none
    int                flags;       // SWASHM_HASMAX, ADDR64, MUTABLE
    swashm_Type        type;        // table: element type; global: value type
    unsigned long long min;         // table: elements; memory: 64 KiB pages
    unsigned long long max;         // likewise, when SWASHM_HASMAX
    swashm_Signature   sig;         // function or tag
} swashm_ExternType;

// An import or export description.
typedef struct {
    swashm_Str        module;       // import's module name; empty for exports
    swashm_Str        name;
    swashm_ExternType type;
    swashm_Size       typeidx;      // a function's or tag's type index, for
                                    //   swashm_moduletype (3.0); else -1
} swashm_Port;

// Imports in module order, which is the order swashm_instantiate takes.
swashm_Size swashm_importcount(swashm_Module *);
swashm_Port swashm_importinfo(swashm_Module *, swashm_Size i);

// Exports in module order.
swashm_Size swashm_exportcount(swashm_Module *);
swashm_Port swashm_exportinfo(swashm_Module *, swashm_Size i);

// The index of the export with this name, or -1.
swashm_Size swashm_exportindex(swashm_Module *, swashm_Str name);

// A function type of the module by type index, for resolving concrete
// reference types (3.0) in introspection: its own concrete indexes are
// module-relative too. Empty if out of range or not a function type.
swashm_Signature swashm_modulesig(swashm_Module *, swashm_Size typeidx);

// What a module's type is, by type index (3.0), for checking imports
// and exports against the shapes a host expects: concrete indexes are
// module-relative, as in swashm_modulesig. A function type that is
// final, alone in its rec group and without a declared supertype (every
// 2.0 type) is one swashm_newfunctype can make, its concrete types
// translated with swashm_storetype; any other needs swashm_importtype.
enum {
    SWASHM_DEF_FUNC = 1,
    SWASHM_DEF_STRUCT,              // GC
    SWASHM_DEF_ARRAY,               // GC
};

typedef struct {
    int         kind;               // SWASHM_DEF_*, 0 if out of range
    int         mut;                // array: its elements are mutable
    swashm_Type elem;               // array: its element's storage type,
                                    //   a value type or SWASHM_I8/I16
    swashm_Size nfields;            // struct: its fields
    int         final;              // no subtypes may declare it
    swashm_Size ngroup;             // types in its rec group, 1 if alone
    swashm_Size super;              // its declared supertype's index, or
                                    //   -1 for none
} swashm_TypeInfo;

swashm_TypeInfo swashm_moduletype(swashm_Module *, swashm_Size typeidx);

// A custom section, kept with SWASHM_LOAD_CUSTOM.
typedef struct {
    swashm_Str name;
    swashm_Str data;
} swashm_Custom;

// Custom sections in module order; zero of them unless loaded with
// SWASHM_LOAD_CUSTOM.
swashm_Size   swashm_customcount(swashm_Module *);
swashm_Custom swashm_customat(swashm_Module *, swashm_Size i);


// Stores and execs

// Optional linear memory allocator, shaped like lua_Alloc. With ptr
// null: reserve room for max bytes, commit the first size bytes, and
// return the block, or null to refuse. With ptr set and size > old:
// commit [old, size) in place and return ptr, or null to refuse; moving
// is not allowed. With size zero: release the block. Committed bytes
// must read as zero. Memories made this way never move, so their
// swashm_membytes pointers stay valid. The hook must not call into its
// store: calls, instantiation and constructors on it are SWASHM_BADCALL
// or 0 while the hook runs.
//
// The same shape serves the GC heap's cage (swashm_Config.gcalloc),
// which grows down from the block's end: there the hook commits the
// block's last size bytes, [ptr+max-size, ptr+max-old) as it grows. The
// cage reserves gcmax and a little more for the collector (see
// swashm_gcbytes), once, when a GC module first instantiates or the
// host first makes an object, and releases it in swashm_release.
typedef void *(*swashm_Alloc)(void *ctx, void *ptr, swashm_Size old,
                              swashm_Size size, swashm_Size max);

typedef struct {                    // zero fields take the defaults shown
    unsigned long long mempages;    // cap on any memory, in pages (262144,
                                    //   or 16384 on 32-bit hosts); i32
                                    //   memories stop at 65536 anyway
    unsigned long long tableelems;  // cap on any table (10000000)
    int                reentry;     // nested runs through host functions,
                                    //   counting the outermost (32); each
                                    //   takes native stack, about 600 B at
                                    //   -O2 plus the host function's own
                                    //   frames: size it to the thread's
    swashm_Alloc       alloc;       // linear memory hook (memories live in
                                    //   the store region)
    void              *allocctx;    // passed to alloc
    unsigned long long gcyoung;     // the GC heap's young generation, in
                                    //   bytes: a minor collection runs
                                    //   each time about this much has
                                    //   been allocated since the last
                                    //   collection; 0 for 256 KiB
    unsigned long long gcmax;       // cap on the GC heap's cage, in bytes,
                                    //   0 for none (the region's room, or
                                    //   with gcalloc 4 GiB; on 32-bit
                                    //   hosts with gcalloc at most 1 GiB,
                                    //   the default); a GC allocation
                                    //   past it, even after a collection,
                                    //   is SWASHM_OOM
    swashm_Alloc       gcalloc;     // GC cage hook, as swashm_Alloc says:
                                    //   the cage then takes none of the
                                    //   store region
    void              *gcallocctx;  // passed to gcalloc
} swashm_Config;

// Create a store in *region, taking all of it: on success region is
// left empty. Returns 0, region untouched, if it is too small. A null
// config takes the defaults.
swashm_Store *swashm_newstore(swashm_Arena *region, swashm_Config *);

// Release memories and the GC cage obtained from swashm_Alloc hooks.
// The store must not be used afterwards. Needed only with a hook.
void swashm_release(swashm_Store *);

typedef struct {                    // zero fields take the defaults shown
    swashm_Size stack;              // value stack bytes (1 MiB)
    int         frames;             // call frame records (16384)
    long long   slice;              // fuel taken per refill, which bounds
                                    //   interrupt latency (2^20)
} swashm_ExecConfig;

// Create an exec with fuel SWASHM_FUELMAX. Returns 0 if the store's
// region can't hold it. A null config takes the defaults.
swashm_Exec *swashm_newexec(swashm_Store *, swashm_ExecConfig *);

// Set the exec's fuel, clamped to [0, SWASHM_FUELMAX]. A unit is about
// one Wasm instruction; the schedule is in doc/design.md and is fixed
// for each SWASHM_FUELVERSION. Fuel is not refunded: a trap, exception
// or stop forfeits what was prepaid for the code it skips. A collection
// (3.0) is paid for by the call that needed it, however that call ends.
// What a nested call can't pay for one, or for a throw's search, the exec
// owes until its outermost call ends or is abandoned, and so for one where
// a host function returns (see swashm_exnbytes). The next fuel set
// goes there first: at once if the exec is running (swashm_fuel then tells
// less), and if it is suspended, as it resumes. Until all is paid Wasm
// calls no host function, but stops with SWASHM_OUTOFFUEL before it.
void swashm_setfuel(swashm_Exec *, long long fuel);

// The exec's remaining fuel.
long long swashm_fuel(swashm_Exec *);

// Ask the exec to stop with SWASHM_INTERRUPTED at its next fuel refill,
// within about one slice of instructions. One that has begun is finished
// first: to fill, copy or grow a memory of 4 GiB can take a good part of
// a second, and a collection (3.0) in a large heap several. The
// one call that may come from another thread. Only that stop clears the
// request: one still pending at another stop, or when a call returns,
// stops a later resume or call at its first refill. A throw (3.0) counts
// as a refill, and so does each frame it searches for a handler. In a
// nested call, which can't resume, what a host function throws goes on to
// its handler first, but for about a slice of such searches at most, one
// throw's or a loop's that catches them. Anything but an exec is ignored.
void swashm_interrupt(swashm_Exec *);


// Region sizing

// Upper bounds of store region bytes, for sizing a region before
// swashm_newstore. A region of swashm_storebytes, plus swashm_execbytes
// for each exec, swashm_instancebytes for each swashm_instantiate that
// returns an instance (OK, TRAP, EXCEPTION, EXHAUSTED or a stop; one
// that returns none takes nothing), swashm_externbytes for each extern
// the host makes and swashm_linkerbytes for each linker, all with one
// config, holds all of them, made in any order: none fails with
// SWASHM_OOM for lack of region, though a swashm_Alloc hook may still
// refuse. Count all of a module's swashm_storetype and
// swashm_importtype calls, however many, as one swashm_instancebytes of
// it, besides its instantiations. The bounds hold for the sum, not
// for each step alone: the store's growing lists (its type registry,
// its functions, the exception and GC heaps' root lists) double now and
// then, and every bound pays its share ahead.
// Not counted: what code does once it runs (see "Region use" at
// swashm_call), including the exception heap (swashm_exnbytes). Each
// function is pure and cheap, and allocates nothing. A null config
// means the defaults. The result is -1 for a null or invalid argument,
// or one its constructor refuses whatever the store holds: an extern
// type the constructor rejects (a concrete reference type's index, as
// from swashm_reftype or swashm_storetype, is taken to name a function
// type of the store),
// or a module with a memory or table whose initial size exceeds the
// config's limits (SWASHM_LIMIT); refusals that depend on the imports,
// the exec or the store's contents aren't predicted. It saturates at
// the largest swashm_Size, which no region holds.

// The store itself, and one-time slack for its growing lists.
swashm_Size swashm_storebytes(void);

// An exec made with this config in a store made with that one, whose
// reentry it uses: its value stack, frame records and nested runs.
swashm_Size swashm_execbytes(swashm_ExecConfig *, swashm_Config *store);

// One instantiation of the module: the instance, its functions, its
// tables at their initial sizes, its globals and tags, segment
// bookkeeping, its types (each counted as new) and what instantiation
// borrows while it runs. Its memories count at their initial sizes,
// unless the config has a swashm_Alloc hook, which then provides them
// outside the region. The start function takes what a call takes (see
// swashm_call).
swashm_Size swashm_instancebytes(swashm_Module *, swashm_Config *);

// One extern the host makes, by kind:
//   SWASHM_EXTERN_FUNC    swashm_newfunctype and swashm_newfunc (sig)
//   SWASHM_EXTERN_TAG     swashm_newfunctype and swashm_newtag (sig)
//   SWASHM_EXTERN_TABLE   swashm_newtable, at min elements
//   SWASHM_EXTERN_GLOBAL  swashm_newglobal
//   SWASHM_EXTERN_MEMORY  swashm_newmemory, at min pages unless hooked
// A function type made for anything else, such as swashm_reftype,
// counts as a SWASHM_EXTERN_FUNC of its signature, and one shared by
// several externs counts for each.
swashm_Size swashm_externbytes(swashm_ExternType *, swashm_Config *);

// A linker with entries names defined (swashm_defineinstance defines
// each export), namebytes their module and field names' lengths summed.
// Defining a name again takes nothing.
swashm_Size swashm_linkerbytes(swashm_Size entries, swashm_Size namebytes);


// Host functions

// Intern a function type in the store. Returns 0 on OOM or a bad type.
swashm_FuncType *swashm_newfunctype(swashm_Store *,
                                    swashm_Type *params, int nparams,
                                    swashm_Type *results, int nresults);

// The parameters and results of a function type.
swashm_Signature swashm_signature(swashm_FuncType *);

// A concrete reference type to a function type (3.0): (ref $t), or
// (ref null $t) when nullable, relative to the type's store. Host
// function types, tables and globals may use it; 0 for a bad type.
swashm_Type swashm_reftype(swashm_FuncType *, int nullable);

// A concrete reference type to a module's type (3.0): (ref $t), or (ref
// null $t) when nullable, relative to the store, for host function
// types, tables and globals that take or give the module's values. It
// registers the type's rec group in the store, and every group before
// it, as instantiating the module would, so the module's own uses of
// the type are the same type. 0 on OOM, misuse, an index out of range,
// a module the store can't instantiate (its GC mode, see "GC", or a
// memory or table over the config's limits), or LIMIT's "module too
// complex". It fixes the store's mode as instantiating the module
// would, for any of its types (see "GC"). Calls for all of a module's
// types and imports, in any order, cost about one instantiation's work.
swashm_Type swashm_storetype(swashm_Store *, swashm_Module *,
                             swashm_Size typeidx, int nullable);

// The type of a module's function or tag import i (3.0), registered in
// the store as by swashm_storetype: a function or tag made with it
// matches the import exactly, even when the module declares its type in
// a rec group or as a subtype, which swashm_newfunctype can't make. 0 on
// OOM, misuse, an import that is no function or tag, or as above.
swashm_FuncType *swashm_importtype(swashm_Store *, swashm_Module *,
                                   swashm_Size i);

// A host function invocation. Arguments arrive in slots, one 64-bit
// slot per value and two per v128, and results go back in the same
// slots: the array holds max(nparams, nresults) slots. Slot encoding:
//   i32, f32   low 32 bits (upper bits zero in, ignored out)
//   i64, f64   all 64 bits
//   v128       two slots holding the 16-byte LE image: copy with memcpy
//   funcref    a swashm_Func pointer converted to an integer, or 0;
//              also nullfuncref (always 0) and concrete (ref null? $t)
//   externref  an externref word (swashm_externref), whose payload is
//              a handle from a module: check it, don't just follow it
//   exnref     an exnref word (3.0)
//   GC types   a GC word (see "GC"), valid until Wasm next runs in the
//              store unless rooted
typedef struct {
    swashm_Exec        *exec;       // reentrant calls may use this exec
    swashm_Instance    *caller;     // calling instance; 0 when the host
                                    //   called directly
    swashm_Func        *func;       // the function being called
    swashm_FuncType    *type;       // its type
    void               *user;       // the user pointer from swashm_newfunc
    unsigned long long *slots;      // arguments in, results out, in the
                                    //   same slots: write no result and
                                    //   then stop, or the rerun reads it
                                    //   as its argument
    int                 nparams;    // argument slots
    int                 nresults;   // result slots
    int                 resumed;    // nonzero when called again after this
                                    //   function returned YIELDED, OUTOFFUEL
                                    //   or INTERRUPTED and the exec resumed
} swashm_Call;

// A host function. Returns SWASHM_OK with results in the slots, or one
// of: swashm_trap's value; swashm_throw's value (3.0); SWASHM_YIELDED,
// SWASHM_OUTOFFUEL or SWASHM_INTERRUPTED to stop the exec before this
// call, which reruns it on resume (see swashm_Call.resumed); not
// SWASHM_DEBUGSTOP, which is a debug hook's (a trap). Any status
// from a nested call may be passed through: SWASHM_EXCEPTION from an
// uncaught nested call on this exec rethrows that exception at the call
// site, where Wasm may catch it; from a call on another exec, pass it on
// with swashm_throw(call, result.exn). SWASHM_LINKERR or SWASHM_LIMIT
// from a nested instantiation on this exec keeps its message.
// SWASHM_EXCEPTION with none pending, neither swashm_throw's nor the
// last nested call's, and other values become traps. An exnref result
// must be a live exception of this store, as with swashm_exntag, or the
// call traps.
typedef int (*swashm_HostFunc)(swashm_Call *);

// Create a host function. Returns 0 on OOM or a type from another store.
swashm_Func *swashm_newfunc(swashm_Store *, swashm_FuncType *,
                            swashm_HostFunc, void *user);

// Record a trap message, copied (up to 255 bytes), and return
// SWASHM_TRAP for the host function to return. The trap is the host
// function's own: to pass on that of a nested call or instantiation on
// this exec, with its trap code, message and frames in swashm_backtrace,
// return its status instead.
int swashm_trap(swashm_Call *, swashm_Str message);

// Consume fuel for host work. Returns SWASHM_OK, or consumes nothing and
// returns SWASHM_OUTOFFUEL, which the host function should return at
// once; it is called again after a refuel and resume, and pays again from
// its start (swashm_Result.need), so it should charge before doing
// anything with effects.
int swashm_charge(swashm_Call *, long long fuel);


// Host-made externs

// A memory with the type's limits (min, max, flags). Returns 0 on OOM,
// refusal by the hook, or an invalid type.
swashm_Memory *swashm_newmemory(swashm_Store *, swashm_ExternType *);

// A table with the type's element type and limits, every element init.
swashm_Table *swashm_newtable(swashm_Store *, swashm_ExternType *,
                              swashm_Val init);

// A global of the type's value type and mutability.
swashm_Global *swashm_newglobal(swashm_Store *, swashm_ExternType *,
                                swashm_Val init);

// An exception tag (3.0) with a function type of no results: the types
// of its exceptions' arguments. Each call makes a distinct tag; a tag is
// its own identity, which imports share, and catch clauses and
// swashm_exntag compare. Returns 0 on OOM, or for a type of another
// store or with results. swashm_externtype gives its signature.
swashm_Tag *swashm_newtag(swashm_Store *, swashm_FuncType *);


// Instantiation and linking

// An extern: a reference to a store object of some kind.
typedef struct {
    int kind;                       // SWASHM_EXTERN_*, 0 for none
    union {
        swashm_Func   *func;
        swashm_Table  *table;
        swashm_Memory *memory;
        swashm_Global *global;
        swashm_Tag    *tag;
        void          *ptr;
    } as;
} swashm_Extern;

// The outcome of instantiation, calls and resumes. Fields not used by
// the status are zero, except import, which is -1.
typedef struct {
    int                status;      // SWASHM_*
    int                trap;        // SWASHM_TRAP_* for SWASHM_TRAP
    int                resumable;   // a stop swashm_resume can continue
    swashm_Size        import;      // SWASHM_LINKERR: import index, else -1,
                                    //   as for a nested instantiation's
                                    //   that a host function passes on
    long long          need;        // SWASHM_OUTOFFUEL: what the exec owes
                                    //   (swashm_setfuel) and the stopped
                                    //   step needs (what a collection
                                    //   costs is known once it is done:
                                    //   then the fuel there is goes to
                                    //   that, and need has the rest, so a
                                    //   GC bulk op may stop twice, or more
                                    //   if others allocate in the store in
                                    //   between; a throw may stop often:
                                    //   in its search, with nothing left,
                                    //   for what that owes so far, then
                                    //   for its landing, which is paid
                                    //   whole or not at all). A resumable
                                    //   stop in a host function, but not
                                    //   in its throw, needs what that has
                                    //   spent, too, as it runs again from
                                    //   its start: with need it gets past
                                    //   the step if it does the same
                                    //   again (doc/embedding.md has more
                                    //   on one that sets the fuel). 0 if
                                    //   it stopped by itself, with nothing
                                    //   to pay
    swashm_Str         message;     // static, or a host's trap text that
                                    //   lives until the exec runs again
    swashm_Instance   *instance;    // instantiate: the instance, also when
                                    //   it failed or its start is suspended
    unsigned long long exn;         // SWASHM_EXCEPTION: the exception (3.0)
} swashm_Result;

// Instantiate a module in the exec's store, with imports in module
// order. Links, allocates everything, evaluates initializers, applies
// segments, then runs the start function on the exec. Outcomes:
//   OK                  instance ready
//   BADCALL             misuse, such as n not the module's import count
//   LINKERR, OOM, LIMIT nothing was created or changed
//   TRAP or EXCEPTION   a segment or the start function trapped: earlier
//                       segment writes stay, as the spec requires, and
//                       the instance is failed (no exports); so is a
//                       host function in it passing on a nested call's
//                       BADCALL, LINKERR, OOM, LIMIT or load status, and
//                       a start function out of region: OOM would mean
//                       nothing was created
//   EXHAUSTED, or a     the start function ended so, as a trap would
//   stop not resumable    (a stop in a nested call)
//   a resumable stop    the start function is suspended and the
//                       instance initializing; swashm_resume finishes it
swashm_Result swashm_instantiate(swashm_Exec *, swashm_Module *,
                                 swashm_Extern *imports, swashm_Size n);

// A linker: a map from (module name, field name) to externs.
swashm_Linker *swashm_newlinker(swashm_Store *);

// Define, or redefine, one name. Names are copied. Returns SWASHM_OK,
// SWASHM_OOM, or SWASHM_BADCALL for an extern of another store.
int swashm_define(swashm_Linker *, swashm_Str module, swashm_Str name,
                  swashm_Extern);

// Define every export of a ready instance under one module name, as the
// spec test "register" command does.
int swashm_defineinstance(swashm_Linker *, swashm_Str module,
                          swashm_Instance *);

// Fill imports[0..importcount) for a module from the linker. Returns OK,
// LINKERR with the first missing import's index ("unknown import"), or
// BADCALL when cap is too small. Types are checked by instantiate.
swashm_Result swashm_resolve(swashm_Linker *, swashm_Module *,
                             swashm_Extern *imports, swashm_Size cap);

// Instance states.
enum {
    SWASHM_READY,                   // instantiated
    SWASHM_INITIALIZING,            // start function suspended
    SWASHM_FAILED,                  // a segment or start trapped
};

// An instance's state, SWASHM_READY etc.
int swashm_instancestate(swashm_Instance *);

// The module an instance was made from.
swashm_Module *swashm_moduleof(swashm_Instance *);


// Exports and object access

// The export with this name, or kind 0 if there is none or the instance
// isn't ready.
swashm_Extern swashm_export(swashm_Instance *, swashm_Str name);

// The i-th export in module order, or kind 0.
swashm_Extern swashm_exportat(swashm_Instance *, swashm_Size i);

// An instance's memory by index, in any state, for host functions that
// work on their caller's memory. 0 if out of range.
swashm_Memory *swashm_memoryof(swashm_Instance *, int index);

// An instance's global or table by index, likewise, imports included.
swashm_Global *swashm_globalof(swashm_Instance *, int index);
swashm_Table  *swashm_tableof(swashm_Instance *, int index);

// An instance's function by index, likewise, imports included: an
// import is the function it was given (M16, for naming a funcref by the
// importer's import).
swashm_Func *swashm_funcof(swashm_Instance *, int index);

// The current type of an extern: a memory's min is its size in pages, a
// table's min its size in elements.
swashm_ExternType swashm_externtype(swashm_Extern);

// A function's canonical type.
swashm_FuncType *swashm_functypeof(swashm_Func *);

// A memory's bytes. Without a swashm_Alloc hook the base may move when
// the memory grows, so the result is valid only until Wasm next runs in
// the store or the memory grows.
swashm_Str swashm_membytes(swashm_Memory *);

// Grow a memory by pages. Returns the old size in pages, or -1 if a
// limit or the allocator refuses.
long long swashm_memgrow(swashm_Memory *, unsigned long long pages);

// A global's value, typed.
swashm_Val swashm_globalget(swashm_Global *);

// Set a mutable global. Returns SWASHM_OK, or SWASHM_BADCALL when it is
// immutable or the value's type doesn't match.
int swashm_globalset(swashm_Global *, swashm_Val);

// A table's size in elements.
unsigned long long swashm_tablesize(swashm_Table *);

// A table element, or type 0 when i is out of range.
swashm_Val swashm_tableget(swashm_Table *, unsigned long long i);

// Set a table element. Returns SWASHM_OK, or SWASHM_BADCALL when i is
// out of range or the value's type doesn't match.
int swashm_tableset(swashm_Table *, unsigned long long i, swashm_Val);

// Grow a table by n elements set to init. Returns the old size, or -1.
long long swashm_tablegrow(swashm_Table *, unsigned long long n,
                           swashm_Val init);


// Calls

// Region use. Calls take nothing from the store region for themselves.
// swashm_call, swashm_callraw, swashm_resume and swashm_abandon keep
// arguments, results, frames, host calls, stops and interrupts in the
// exec, whatever the outcome: any status, a host function's passed on
// and BADCALL from a failed check included. Region is taken only for
// what the running code asks:
//   - memory.grow of a memory without a swashm_Alloc hook, and
//     table.grow, which return -1 once the region is full;
//   - the exception heap (3.0), a high-water mark within
//     swashm_exnbytes;
//   - the GC heap (GC), within swashm_gcbytes;
//   - API calls made by host functions that take region outside a call:
//     constructors, swashm_newexn, swashm_newarray (in the GC heap),
//     swashm_root, swashm_storetype, swashm_importtype,
//     swashm_tablegrow, swashm_memgrow of a memory without a hook,
//     swashm_instantiate and linkers.
// So when code uses none of these, a store's region use stays fixed
// over any number of calls once its execs and instances exist. A throw
// that finds no room for its exception, or a GC allocation for its
// object, even after a collection, ends the call with SWASHM_OOM, not
// resumable; the exec is idle again and the store usable. The call has
// paid for the collection: when its fuel doesn't cover that, it stops
// first, with SWASHM_OUTOFFUEL and no fuel left, and gets the SWASHM_OOM
// from the resume that brings the rest. A nested call can't stop, so it
// ends at once, and leaves the rest to its exec (swashm_setfuel).

// Call a function on the exec with typed arguments, checked against its
// type, and receive typed results. From a host function this is a
// reentrant call: it nests inside the current one. On a resumable stop
// the exec is suspended, and results is filled when a later
// swashm_resume completes, so it must stay valid until then.
swashm_Result swashm_call(swashm_Exec *, swashm_Func *,
                          swashm_Val *args, int nargs,
                          swashm_Val *results, int nresults);

// As swashm_call, but with raw slots in the swashm_Call encoding:
// arguments in, results out, at least max(param, result) slots.
// References are still checked; other values are taken as bits, the
// upper ones of an i32 or f32 ignored. In a result those are zero.
swashm_Result swashm_callraw(swashm_Exec *, swashm_Func *,
                             unsigned long long *slots, int nslots);

// Continue a suspended exec. The result is the suspended call's.
swashm_Result swashm_resume(swashm_Exec *);

// Discard a suspended call, leaving the exec idle. An instance whose
// start function it was becomes failed.
void swashm_abandon(swashm_Exec *);


// Exceptions (3.0, SWASHM_F_EXCEPTIONS)

// An exception is an object of a store's exception heap, named by an
// exnref word: a value of type SWASHM_EXNREF (or with SWASHM_NONNULL,
// (ref exn)) in swashm_Value.ref, a slot, a global or a table, 0 for
// null. The heap collects exceptions nothing can reach, so the words
// the host holds are checked on every use, never followed blindly: a
// stale or forged word is rejected (0, -1 or SWASHM_BADCALL below; an
// argument, global or table value: SWASHM_BADCALL), and none can ever
// name a later exception. A word carries no store identity, so it
// means something only in the store that made it: in another store it
// is rejected or names an unrelated exception of that store (memory
// safe, but meaningless; don't mix stores). A word stays valid while
// Wasm can reach its exception (a global, a table, a live frame, an
// exception in flight), and otherwise:
//   - swashm_Result.exn: until its exec runs again (a call, a resume or
//     a start function), or a host function on it returns SWASHM_OK, or
//     throws and Wasm catches it;
//   - one swashm_newexn made inside a host function: until that host
//     function returns;
//   - any other: until Wasm next runs in the store.
// Copy what is needed (swashm_exntag, swashm_exnargs) before then.
//
// An uncaught exception ends a call with SWASHM_EXCEPTION and the
// exception in swashm_Result.exn, discarding the call's frames like a
// trap; it is never resumable. Traps are never caught.
//
// Fuel: a throw pays a unit for every frame it passes, every catch
// clause it examines, and every try_table it comes across that has no
// clauses or has ended before the throw or call in its frame; the
// landing's cost, with a unit for every 4 slots of values caught; an
// exception object's bytes / 32 when one is made (a catch_ref,
// catch_all_ref or uncaught throw); and the collections it caused, work
// / 8. Then it continues at the catch. It pays for the search as it
// goes, before each frame for those so far. When the fuel can't pay, it
// spends what it can on the search, then on the collections, and stops
// with SWASHM_OUTOFFUEL, nothing else changed, resumable as any stop:
// the resume goes on from there, and may stop again. So does what a host
// function throws, at its call: the function, which has returned, isn't
// called again.

// A new exception with a tag of this store and typed arguments, as the
// tag's type says, references checked; or 0 on OOM, misuse, or a type
// mismatch. It never collects, so it invalidates no word the host
// holds. Made inside a host function, it lives until that function
// returns.
unsigned long long swashm_newexn(swashm_Store *, swashm_Tag *,
                                 swashm_Val *args, int nargs);

// Throw an exception from a host function: stores it as the exec's
// pending exception and returns SWASHM_EXCEPTION for the host function
// to return, which throws it at the call site. Returns SWASHM_BADCALL
// for a null or stale word (see above for another store's word); a
// host function returning that traps.
int swashm_throw(swashm_Call *, unsigned long long exn);

// An exception's tag, or 0 for a null or stale word.
swashm_Tag *swashm_exntag(swashm_Store *, unsigned long long exn);

// Copy up to n of an exception's arguments, typed by its tag's type
// (an exnref argument as a word, checked like any other). Returns the
// argument count, or -1 for a null or stale word.
int swashm_exnargs(swashm_Store *, unsigned long long exn,
                   swashm_Val *args, int n);

// An upper bound of the region bytes a store's exception heap takes over
// the store's life, from:
//   live   the most exception bytes reachable at once, counting 32 + 16n
//          for an exception of n payload slots (v128 counts as two).
//          Reachable includes swashm_Result.exn until its exec runs
//          again, exceptions in flight, in frames, globals and tables,
//          and those swashm_newexn made since Wasm last ran: within one
//          host function call (with what the host makes while that call
//          is suspended), or between two outermost calls;
//   slots  the most payload slots of any tag that makes exceptions;
//   roots  the most exnref words a collection scans: one per exec, per
//          exnref global, per element of exnref tables at their largest,
//          and per exnref local or operand in live frames. Up to
//          8192 - live/32 change nothing.
// The heap takes 16 KiB blocks and small tables from the region, keeps
// them, and reuses them after collections, so its use is a high-water
// mark that grows only while live exceptions and the garbage since the
// last collection exceed what it holds. Exceptions swashm_newexn made
// and dropped are collected, once past a threshold, by a throw, where a
// host function called from Wasm returns, or at the next outermost call of
// a Wasm function. Only the last is free of fuel. Beyond the bound the
// heap grows about 40 bytes per 2^32 exceptions made, as slots whose
// generations are spent retire. -1 for a negative argument, or slots over
// twice the parameter limit (2000 by default).
swashm_Size swashm_exnbytes(swashm_Size live, int slots, swashm_Size roots);


// GC (SWASHM_F_GC)

// A GC value is a word in swashm_Value.ref, of a GC type (see the type
// codes) or, externalized, of an externref type: 0 null; an i31,
// (v << 1 | 1) for a 31-bit v (swashm_i31, swashm_i31value); an
// internalized externref (any.convert_extern); or a struct or array,
// an object of the store's GC heap. The host reads and writes numeric
// arrays' elements (swashm_arrayview) and makes arrays
// (swashm_newarray); Wasm exports do the rest. The heap moves objects
// when it collects, which only Wasm code does, at an allocation: a word
// the host holds, and an array view, stays valid until Wasm next runs
// in its store, and a rooted word for good, through its root. Words
// passed in (arguments, results of host functions, globals, tables) are
// checked against the cage and the type, but a stale word that still
// looks like an object is not caught: it may name another object of the
// store (memory safe, but meaningless). A function reference read
// through such a word is any bits, so it is checked against the
// functions the store made, never against the bytes at its address:
// one that is no such function traps where Wasm calls, casts or stores
// it in a table, and reaches the host as null, in values and raw slots
// alike. Fuel: an allocation pays its object's bytes / 32, and the
// collections it causes their work / 8, even if they make no room.
// A store's modules must all be loaded with SWASHM_F_GC, or all
// without: instantiating the other kind is SWASHM_BADCALL. The first
// module instantiated, or whose types swashm_storetype or
// swashm_importtype registers, fixes the store's mode: plain when it was
// loaded without SWASHM_F_GC, GC when its types or code make objects
// (a SWASHM_F_GC module with neither fixes nothing).

// Root a word so that it stays valid across collections, and return the
// root, >= 1; 0 on OOM or for a word that is not a GC value of s. Any
// GC word may be rooted, including null and i31 words. Roots last until
// swashm_unroot or the store's end.
int swashm_root(swashm_Store *, unsigned long long word);

// The current word of a root, or 0 for a root that is not one.
unsigned long long swashm_rootget(swashm_Store *, int root);

// Drop a root. Its number may be reused.
void swashm_unroot(swashm_Store *, int root);

// What a word is, for hosts and test runners that check results: one
// of the kinds below, or -1 for a word that is no GC value of the store
// (a word of an externref type that holds a plain host reference is
// SWASHM_GC_HOST, as is an internalized one).
enum {
    SWASHM_GC_NULL,
    SWASHM_GC_I31,
    SWASHM_GC_STRUCT,
    SWASHM_GC_ARRAY,
    SWASHM_GC_HOST,
};
int swashm_gckind(swashm_Store *, unsigned long long word);

// The i31 word of the low 31 bits of v, and an i31 word's value,
// sign-extended from 31 bits when issigned. Pure: no store involved.
unsigned long long swashm_i31(int v);
int swashm_i31value(unsigned long long word, int issigned);

// A numeric array's elements, for the host to read, and to write when
// mut: an array of i8, i16, i32, i64, f32, f64 or v128 elements, never
// of references. Elements are contiguous, size bytes apart, in the
// host's byte order (a v128 as its 16-byte little-endian image), and
// aligned only to 4 bytes: copy wider elements with memcpy. The view
// stays valid while its word does (see above); it ends when Wasm next
// runs in the store. data is 0 for a word that names no such array of
// the store, including null.
typedef struct {
    void       *data;               // the first element
    swashm_Size len;                // elements
    int         size;               // bytes per element: 1, 2, 4, 8, 16
    int         mut;                // the elements are mutable; 0 in a
                                    //   debug hook, which only reads
} swashm_ArrayView;

swashm_ArrayView swashm_arrayview(swashm_Store *, unsigned long long word);

// What a GC word names (M16, for debuggers): kind as swashm_gckind
// gives it, and for a struct or an array its exact type, non-null and
// store-relative, as swashm_storetype gives types, and its fields or
// elements; type and len 0 for the other kinds: a host reference,
// internalized or not, is opaque. For an exnref word use swashm_exntag
// and swashm_exnargs instead.
typedef struct {
    int         kind;               // SWASHM_GC_*, -1 if no GC value
    swashm_Type type;
    swashm_Size len;
} swashm_GcInfo;

swashm_GcInfo swashm_gcinfo(swashm_Store *, unsigned long long word);

// A struct's field i or an array's element i, typed by its storage
// type: a packed field zero-extended, as SWASHM_I32. Type 0 for an index
// out of range or a word that names no struct or array of the store.
swashm_Val swashm_gcget(swashm_Store *, unsigned long long word,
                        swashm_Size i);

// A field's storage type, a value type or SWASHM_I8 or SWASHM_I16, and
// mutability: field i of a struct type, or an array type's element
// (i 0). typefield takes a store-relative type, as swashm_gcinfo gives
// it, and modulefield a module's type index, its concrete types then
// module-relative, as in swashm_moduletype. Type 0 if there is none.
typedef struct {
    swashm_Type type;
    int         mut;
} swashm_Field;

swashm_Field swashm_typefield(swashm_Store *, swashm_Type, swashm_Size i);
swashm_Field swashm_modulefield(swashm_Module *, swashm_Size typeidx,
                                swashm_Size i);

// The first type index of the instance's module whose type is t, a
// store-relative concrete type, or -1: equivalent types are one type in
// a store, so they share the first one's index.
swashm_Size swashm_moduletypeof(swashm_Instance *, swashm_Type t);

// The reverse: the store-relative type of the instance's module's type
// typeidx, as swashm_storetype gives it, but only read, so it works in a
// debug hook and never runs out of memory. 0 if there is none.
swashm_Type swashm_instancetype(swashm_Instance *, swashm_Size typeidx,
                                int nullable);

// A new array of a concrete array type of the exec's store
// (swashm_storetype) with len elements, each zero (null for
// references). From a host function pass its swashm_Call; between
// calls, a swashm_Call with only exec set. It never collects, so it
// invalidates no word or view the host holds: the cage grows instead,
// up to gcmax, and Wasm's next allocation may collect. Unrooted, the
// word lasts until Wasm next runs in the store (a nested call
// included): return it, pass it, store it in a global or table, or
// root it. The exec pays fuel as Wasm's allocations do, the array's
// bytes / 32; with too little it allocates nothing and the status is
// SWASHM_OUTOFFUEL, which a host function returns to stop, so that the
// call reruns it on resume. Statuses: SWASHM_OK; SWASHM_OUTOFFUEL;
// SWASHM_OOM past gcmax or the cage's room, or a refusing gcalloc hook;
// SWASHM_BADCALL for misuse: a store not in GC mode, a type that is no
// concrete array type of the store, a negative len, or a non-nullable
// reference element with len above 0. For swashm_gcbytes, count as
// live, besides reachable objects, the arrays made since Wasm last
// allocated, each 8 bytes plus its elements, rounded up to 4.
typedef struct {
    unsigned long long word;        // the array, 0 unless SWASHM_OK
    int                status;
} swashm_Object;

swashm_Object swashm_newarray(swashm_Call *, swashm_Type type,
                              swashm_Size len);

// An upper bound of the region bytes a store's GC heap takes over the
// store's life, from:
//   live   the most object bytes reachable at once: per struct 4 bytes
//          of header plus its fields packed in order, i8 at any offset,
//          i16 at an even one, every other field (i32, f32, i64, f64,
//          v128 and every reference; the any hierarchy's take 4 bytes,
//          other references 8) at a multiple of 4; per array 8 bytes of
//          header and length plus its elements; each object rounded up
//          to 4 bytes; plus 12 per externref internalized whose payload
//          is 2^30 or more;
//   young  the store's swashm_Config.gcyoung, 0 for its default;
//   roots  the most GC and exnref words a collection scans: per root
//          held at once (swashm_root), GC global, element of GC tables
//          and eager segments, local or operand in live frames, and
//          value that a live exception carries.
// The cage takes 64 KiB once, then grows to about twice the live bytes
// (at least 64 KiB more, and 8 bytes per root word) plus the young
// generation, plus about 1/13 of it and 16 KiB for the collector. The
// store also lists the host's roots, for 32 bytes per root word here,
// since any may be one. With a gcalloc hook that list alone, 32 bytes a
// root, is in the region: the bound plus 64 KiB is then of the hook's
// committed bytes, and the hook reserves gcmax plus about 1/13 of it and
// 16 KiB. -1 for a negative argument.
swashm_Size swashm_gcbytes(swashm_Size live, swashm_Size young,
                           swashm_Size roots);


// Diagnostics

// One frame of a backtrace.
typedef struct {
    swashm_Func     *func;
    swashm_Instance *instance;      // 0 for a host function
    int              funcidx;       // index in its module, -1 for a host
    swashm_Size      offset;        // byte offset of the instruction in the
                                    //   module's binary, -1 if unknown
    swashm_Str       name;          // from the name section, or empty
} swashm_Frame;

// Fill up to cap frames of the stack at the exec's last trap, exception
// or stop, innermost first, and return the full count. A host function
// that passes on the failure of its last nested call, returning its
// status or throwing its exception on, keeps that call's frames above
// its own; one that fails by itself is the innermost. But a status it
// makes up, or gets for misuse (BADCALL), counts as passed on if that
// call ended with the same. There are none after a call or instantiation
// that succeeded, that failed before it ran anything, or whose segment
// trapped; misuse leaves the last ones. While its throw is stopped, a host
// function is the innermost, whatever it throws. Valid until the exec runs
// again.
swashm_Size swashm_backtrace(swashm_Exec *, swashm_Frame *, swashm_Size cap);


// Debugging
//
// A module loaded with SWASHM_LOAD_DEBUG runs without optimizations and
// with a probe before each live instruction: a site, which an exec may
// stop at to call its debug hook. Every instruction is live but those
// after an unconditional transfer (br, br_table, return, unreachable, a
// throw, ...) up to a label that some branch reaches. Each site has a
// byte of marks per instance (swashm_debugmark). An exec stops at a
// site that carries SWASHM_MARK_BREAK, at the sites a step asks for
// (swashm_debugstep), and at the first site after swashm_debugpause. It
// also calls the hook, in any module, when Wasm traps or exhausts the
// stack or a collection fails (FAULT; not in an instantiation's segments,
// which run no Wasm), when an exception is thrown or rethrown, before it
// unwinds (THROW), and when a charge of Wasm's or a throw's finds too
// little fuel, or a host function isn't called since the exec owes for a
// collection (OUTOFFUEL; not a host function's swashm_charge, whose
// failure is the host function's to handle). Results, fuel and every
// outcome are those of a normal load, suspended or not: debugging only
// observes, and what the host writes between calls is its own doing.
// That is, with room to spare in the region, since each instance takes
// about debuginfo's nsites bytes more of it. In one that gets full,
// memory.grow and table.grow fail earlier, collections come at other
// points, for other fuel, and SWASHM_OOM, from swashm_instantiate too,
// comes sooner.
// Modules loaded without the flag pay nothing for this.
//
// Where an exec reaches sites. A branch lands after its target's site,
// at the next one: a loop's site is reached once per entry, and its
// first inner instruction's on every iteration, so to stop on each
// iteration mark swashm_debugsite(m, offset+1), offset the loop's. A
// block's, if's or try_table's end is reached only by falling into it,
// an else only as the then arm ends, and a function's final end not
// after a return. A call returns onto the next instruction's site.
//
// The hook runs on the exec's thread, where the event happens, with every
// frame intact, nested calls included; it may take as long as it likes.
// While it runs the store is locked for reading: calls into the store
// are misuse but for the readers. What it may call: the debug views
// below, swashm_debugmark, swashm_debugstep, the readers of stored state
// (swashm_globalget, swashm_membytes, swashm_memoryof, swashm_globalof,
// swashm_tableof, swashm_funcof, swashm_funcinfo, swashm_tablesize,
// swashm_tableget, swashm_export, module introspection), of GC objects
// and exceptions (swashm_gckind, swashm_gcinfo, swashm_gcget,
// swashm_typefield, swashm_moduletypeof, swashm_instancetype,
// swashm_arrayview, read-only there with mut 0, swashm_rootget,
// swashm_exntag, swashm_exnargs), and swashm_fuel and swashm_setfuel.
// The hook observes: swashm_globalset, swashm_tableset and writes to
// memory are not for it, by this rule. A stop at a site clears the step
// and the pause, so a step lasts until the next one; the other events
// leave them, and the hook may change them. A call's step ends with it,
// if it doesn't suspend, or its abandonment.
//
// The hook returns CONTINUE, SUSPEND or ABORT. SUSPEND suspends the call
// at BREAK, STEP or PAUSE in the store's only running call: the bottom
// activation of an outermost call, with no other call running in the
// store (e.suspendable); elsewhere it acts as CONTINUE. ABORT ends the
// call: an abort is INTERRUPTED and not resumable, and once aborted the
// calls still running on the exec end too, outward to the outermost,
// each at its next site or charge, as an interrupt ends a call, or when
// it returns: a host function in between cannot swallow it. An abort
// consumes a pending interrupt request.
//
// A suspended call returns SWASHM_DEBUGSTOP, resumable, at the site:
// swashm_backtrace and the views name its instruction. swashm_resume
// runs on from that instruction, with no second event at the site and
// no fuel spent by the stop, and swashm_abandon drops it. A start
// function's stop returns from swashm_instantiate with r.instance, as
// any resumable stop does. On an exec suspended at a resumable stop
// (DEBUGSTOP, YIELDED, OUTOFFUEL or INTERRUPTED), swashm_debugframes,
// swashm_debuglocals, swashm_debugstack and swashm_debugstep's OVER and
// OUT work too, frame 0 the stopped one, and the store is not locked.
// They show the live stack: after a stop a host function passed on from
// a nested call, frame 0 is that host function, while swashm_backtrace
// also lists the nested call's frames, gone, above it.
//
// Lifetimes. The event lasts until the hook returns, and so do the
// frames the views show in the hook; on a suspended exec they stay as
// they are until it runs again. GC and exnref words in the values the
// views return last only until Wasm next runs anywhere in the store, as
// any word the host holds: read the views again then, or root them.
enum {
    SWASHM_EV_BREAK = 1,            // a site marked SWASHM_MARK_BREAK
    SWASHM_EV_STEP,                 // the site a step asked for
    SWASHM_EV_PAUSE,                // the first site after a pause
    SWASHM_EV_FAULT,                // a trap, stack exhaustion or OOM
    SWASHM_EV_THROW,                // an exception, before it unwinds
    SWASHM_EV_OUTOFFUEL,            // a charge the fuel can't pay, or a
                                    //   host call while the exec owes
};

enum {                              // a debug hook's return
    SWASHM_DEBUG_CONTINUE,
    SWASHM_DEBUG_ABORT,
    SWASHM_DEBUG_SUSPEND,           // DEBUGSTOP if e.suspendable, else CONTINUE
};

// An event, valid while the hook runs. At a site the innermost frame's
// offset is the instruction about to run; at FAULT, THROW and
// OUTOFFUEL it is the instruction that faulted, threw, charges or calls.
// At an OUTOFFUEL before a host function runs again, after a stop, that
// function is the innermost frame, and its caller's offset is the call.
typedef struct {
    swashm_Exec *exec;
    int          event;             // SWASHM_EV_*
    int          status;            // FAULT: SWASHM_TRAP, _EXHAUSTED or _OOM
    int          trap;              // FAULT, a trap: SWASHM_TRAP_*
    swashm_Str   message;           // FAULT, a host trap's text, or empty
    int          caught;            // THROW: a handler awaits it in the
                                    //   Wasm frames of this call (or nested
                                    //   call) of the exec; else it reaches
                                    //   the host
    swashm_Tag  *tag;               // THROW
    long long    need;              // OUTOFFUEL: the charge, and what the
                                    //   exec owes (swashm_setfuel)
    int          suspendable;       // SUSPEND would suspend: BREAK, STEP or
                                    //   PAUSE in the store's only call
                                    //   (the hook's writes to the event
                                    //   change nothing)
    int          marks;             // BREAK, STEP, PAUSE: the site's marks
                                    //   as the stop read them, else 0
} swashm_DebugEvent;

// At OUTOFFUEL, fuel the hook adds with swashm_setfuel pays the charge if
// it covers need, even in a nested call, where a stop could not resume;
// otherwise the call stops as usual. A throw may raise several: its
// search's before its THROW, which comes once, when the search is done
// and caught is known, and its landing's after. A FAULT is reported where
// Wasm faults or a host function traps, once: not again as its status
// passes outward through host functions, nor for a host function that
// returns the bare status of a nested call that failed in it, which
// counts as passing that one on (swashm_backtrace's rule). A status that
// a host function returns in a start function and swashm_instantiate
// makes a trap of (BADCALL, LINKERR, LIMIT or a load's) is reported as
// that trap, where the host function returns.
typedef int (*swashm_DebugHook)(void *ctx, swashm_DebugEvent *);

// Set or, with a null hook, clear the exec's debug hook. Not while the
// exec runs, but from its own hook.
void swashm_debughook(swashm_Exec *, swashm_DebugHook, void *ctx);

// Stop at the next site the exec reaches, calling the hook with PAUSE:
// at once if it runs, else in its next call or resume. Like
// swashm_interrupt, it may come from any thread.
void swashm_debugpause(swashm_Exec *);

// Marks, a byte per site and instance: the debugger's own but these.
enum {
    SWASHM_MARK_BREAK = 1<<0,       // stop here (BREAK)
    SWASHM_MARK_STMT  = 1<<1,       // a statement's start, for steps
};

// Set the marks of the site at byte offset `offset` of the instance's
// module, returning the old ones, or -1 if no site is at that offset.
// Marks -1 reads them, setting nothing.
int swashm_debugmark(swashm_Instance *, swashm_Size offset, int marks);

// Steps. A step stops (STEP) at the next site the exec reaches that has
// all of want's marks (0: any site) and lies, for INTO, in any frame;
// for OVER, no deeper than the frame the exec stopped in, frame 0 of the
// views, so not in calls made from it, nested calls through host
// functions included; for OUT, above it, in the frames it returns to.
// Depth counts Wasm frames, nested calls' included, so a frame at the
// same depth as the stopped one also qualifies for OVER: one a caller
// without sites calls after the stopped frame returns, or a host
// function's next nested call. A host function in frame 0 is at its
// caller's depth, and a callee not yet entered one deeper. A tail call
// takes the place of its caller's frame. NONE cancels. Outside the hook
// only INTO and NONE, which apply to the next call or resume, or in a
// host function to the call that is running it; but on a suspended exec
// OVER and OUT also work, from the stopped frame, for the resume.
// SWASHM_OK, or SWASHM_BADCALL.
enum {
    SWASHM_STEP_NONE,
    SWASHM_STEP_INTO,
    SWASHM_STEP_OVER,
    SWASHM_STEP_OUT,
};
int swashm_debugstep(swashm_Exec *, int how, int want);

// Whether a module is for debugging, its sites, the bytes it was loaded
// from, which offsets index, and its functions. For a module without
// SWASHM_LOAD_DEBUG, or no module, debug 0, code and startfunc -1, and
// the rest zero.
typedef struct {
    int         debug;
    swashm_Size nsites;
    swashm_Str  bytes;              // borrowed under SWASHM_LOAD_BORROW
    swashm_Size code;               // the code section's payload, its count
                                    //   of entries first (DWARF addresses
                                    //   are relative to it), or -1
    int         nfuncs;             // functions, imports included
    int         nfuncimports;       // imports: swashm_debugfunc takes the
                                    //   indexes from here to nfuncs
    int         startfunc;          // the start function, or -1
} swashm_DebugInfo;

swashm_DebugInfo swashm_debuginfo(swashm_Module *);

// The byte offset of the first site at or after offset: from 0 and then
// one past each, every site in order. -1 past the last, or for a module
// without SWASHM_LOAD_DEBUG. It may lie in a later function, when the
// rest of offset's has no site: swashm_debugfuncat's body and size
// bound a function's.
swashm_Size swashm_debugsite(swashm_Module *, swashm_Size offset);

// A defined function of a debug module: its body from its locals'
// declarations through its final end, the offset of its first
// instruction, and its parameters and locals. funcidx -1 if there is
// none, or the module is not for debugging.
typedef struct {
    int         funcidx;
    int         typeidx;            // for swashm_moduletype
    swashm_Str  name;               // from the name section, or empty
    swashm_Size body;               // its offset
    swashm_Size size;               // its bytes
    swashm_Size start;              // its first instruction's offset
    int         nparams;
    int         nlocals;            // parameters and declared locals
} swashm_DebugFunc;

swashm_DebugFunc swashm_debugfunc(swashm_Module *, int funcidx);

// The defined function whose code section entry, its size included,
// holds offset (the section's count of entries is the first one's), as
// swashm_debugfunc gives it; funcidx -1 if none.
swashm_DebugFunc swashm_debugfuncat(swashm_Module *, swashm_Size offset);

// A function's instance, index and name, as a backtrace frame gives
// them, offset -1: its defining instance's, for an import too, or a
// host function's (instance 0, funcidx -1). Name from the name section.
swashm_Frame swashm_funcinfo(swashm_Func *);

// The stack of the hook's exec or a suspended one (see Debugging),
// innermost first, as swashm_backtrace lists it, but live. Frames of
// debug modules add their locals and operand stack.
typedef struct {
    swashm_Frame frame;
    int          debug;             // its module is for debugging
    int          nlocals;           // debug: parameters and locals, else
                                    //   -1, as for a callee not entered
} swashm_DebugFrame;

// Fill up to cap frames and return the full count; 0 for an exec
// neither in its hook nor suspended.
swashm_Size swashm_debugframes(swashm_Exec *, swashm_DebugFrame *,
                               swashm_Size cap);

// A debug frame's parameters and locals, up to cap of them, and their
// count, or -1 for another frame, one not entered, or an exec neither in
// its hook nor suspended.
swashm_Size swashm_debuglocals(swashm_Exec *, swashm_Size frame,
                               swashm_Val *, swashm_Size cap);

// A debug frame's operand stack, bottom first, up to cap entries, and
// their count, or -1 for another frame, one not entered, an exec neither
// in its hook nor suspended, or if scratch can't hold the work: at most
// (SWASHM_LOAD_PERM_PER_BYTE_DEBUG + SWASHM_LOAD_SCRATCH_PER_BYTE) bytes
// per byte of the function's body, plus SWASHM_LOAD_SCRATCH_FIXED. A
// caller's are those its call leaves. Every call validates the body
// again up to the frame's instruction, some 11 to 15 ms a MB on an M4,
// so pass room for the values at once rather than ask for their count
// first.
swashm_Size swashm_debugstack(swashm_Exec *, swashm_Size frame,
                              swashm_Val *, swashm_Size cap,
                              swashm_Arena scratch);

// At THROW, the exception's values, up to cap, and their count; else -1,
// and on a suspended exec too: only in the hook.
swashm_Size swashm_debugpayload(swashm_Exec *, swashm_Val *,
                                swashm_Size cap);

#ifdef __cplusplus
}
#endif
#endif
