// module.cpp: sections, imports, exports, limits, constant expressions,
// segments, names, custom sections (§5.1, §5.3)
//
// loadmodule is the whole of swashm_load past argument checks: it
// decodes every section into a swashm_Module in *perm, runs validfunc
// on each body as the code section is read, links every Code with
// linkcode once all is done, and runs the FP canary. On failure *perm is
// left unchanged. m->ndatas comes from the data count section, set
// before the code section so verify can bound data indexes; the data
// section must then match it. In SWASHM_TEST builds Loader.plain is
// testhooks.plain, and every load, failed or not, records its work in
// testwork.
//
// Decoding follows the reference's decode.ml (BV §1): one stream over
// the whole module, so a section's contents are read with a reader that
// ends at the module's end, and only then compared with the section's
// size ("section size mismatch"). Vector counts are checked against the
// bytes left in the module ("length out of bounds"), and arrays are
// sized by what the section can hold; elements beyond that, which can
// only belong to a malformed module, are read into a spare.
//
// The reference decodes the whole module before validating it, so a
// decoding error anywhere beats every validation error. Module-level
// validation errors therefore wait in pending slots, one per phase of
// the reference's check_module, and decoding goes on. A body's INVALID
// is remembered and the next body validated, in case a later one, or a
// later section, is malformed. The verdict is then: the first MALFORMED
// (or LIMIT or OOM), else the first pending error of imports (the last
// import's: they are checked right to left), function types, types,
// globals, tables, memories, element and data segments, else the first
// body's, else start, exports and the memory count. An unknown type in
// the imports or the function section leaves no body validated, since a
// body's type must exist, but each is still decoded (skimbody), as are
// the bodies of a module that can't be valid for its framing, and an
// INVALID body's bytes past its error. Owner: M1 reader; M7 memv adds
// memory64's limits, memory indexes and address types (§11.4).
//
// Under FUNCREFS (M9, §11.6) every type is read with types.cpp's 3.0
// readers; a concrete type naming no type is "unknown type" in its
// phase, and leaves the bodies only decoded, as an unknown function type
// does; typecheck validates the type section's rec groups and sub
// types; element segments of kinds 0-3 are (ref func), ref.func is
// typed (ref $t) by its function, a table without an initializer needs a
// defaultable element type; and the pending errors take 3.0's
// check_module order: types, imports left to right, functions,
// memories, tables, globals, data, elements, then the bodies, start,
// and exports with every index resolved before any name is compared.
//
// This is free and unencumbered software released into the public domain.

enum {                          // pending validation errors, in verdict order
    P_IMPORT, P_TAG, P_FUNC, P_TYPE, P_GLOBAL, P_TABLE, P_MEMORY, P_ELEM,
    P_DATA, P_EARLY,            // the bodies' errors come here
    P_START = P_EARLY, P_EXPORT, P_TABCOUNT, P_MEMCOUNT,
    P_COUNT
};

struct Pend {                   // a validation error waiting for its turn
    iz          offset;
    char const *msg;            // static; 0 for none
};

enum {                          // index kinds, for unknownmsg
    MK_TYPE, MK_FUNC, MK_TABLE, MK_MEMORY, MK_GLOBAL, MK_TAG,
    MK_NONFUNC,                 // "non-function type" (M11)
};

// The reference's "unknown <kind> <index>" messages must be static, so
// indexes below 10 have their own, as in valid.cpp, and larger ones get
// the bare prefix.
#define MNUMBERED(s) {s, s " 0", s " 1", s " 2", s " 3", s " 4", \
                      s " 5", s " 6", s " 7", s " 8", s " 9"}
static char const *const munknowns[][11] = {
    MNUMBERED("unknown type"),
    MNUMBERED("unknown function"),
    MNUMBERED("unknown table"),
    MNUMBERED("unknown memory"),
    MNUMBERED("unknown global"),
    MNUMBERED("unknown tag"),
    MNUMBERED("non-function type"),
};
#undef MNUMBERED

static char const *unknownmsg(i32 kind, u64 index)
{
    return munknowns[kind][index<10 ? index+1 : 0];
}

// check_subtype_sub's messages (FUNCREFS), likewise: "sub type x has
// final super type y" and "sub type x does not match super type y" when
// both are below 10, else "sub type"; "forward use of type y in sub type
// definition" when y is, else its prefix.
#define MDIGITS(f, x) f(x, "0"), f(x, "1"), f(x, "2"), f(x, "3"), f(x, "4"), \
                      f(x, "5"), f(x, "6"), f(x, "7"), f(x, "8"), f(x, "9")
#define MROWS(f)      {MDIGITS(f, "0")}, {MDIGITS(f, "1")}, {MDIGITS(f, "2")}, \
                      {MDIGITS(f, "3")}, {MDIGITS(f, "4")}, {MDIGITS(f, "5")}, \
                      {MDIGITS(f, "6")}, {MDIGITS(f, "7")}, {MDIGITS(f, "8")}, \
                      {MDIGITS(f, "9")}
#define MFINAL(x, y)    "sub type " x " has final super type " y
#define MMATCH(x, y)    "sub type " x " does not match super type " y
#define MFORWARD(x, y)  "forward use of type " y " in sub type definition"
enum { MS_FINAL, MS_MATCH };
static char const *const msubs[2][10][10] = {{MROWS(MFINAL)}, {MROWS(MMATCH)}};
static char const *const mforward[10] = {MDIGITS(MFORWARD, "")};
#undef MFORWARD
#undef MMATCH
#undef MFINAL
#undef MROWS
#undef MDIGITS

static char const *submsg(i32 kind, i32 x, i32 y)
{
    return x<10 && y<10 ? msubs[kind][x][y] : "sub type";
}

static char const *forwardmsg(i32 y)
{
    return y<10 ? mforward[y] : "forward use of type";
}

struct Sec {                    // a section's contents, found by the skim
    u8 *beg;
    iz  len;                    // may run past the module's end
    b32 seen;
};

struct Decode {                 // one load: the Loader, and module.cpp's own
    Loader     ld;
    Sec        secs[14];        // by section id
    i32        capcustoms;      // custom sections the skim saw
    Pend       pend[P_COUNT];
    Err        bodyerr;         // the first body's INVALID
    iz         secend;          // the current section's end offset
    b32        typeerror;       // an unknown function type: no bodies
    b32        kinds;           // allockinds has run
    i32        nimp[6];         // imports by SWASHM_EXTERN_* kind
    i32        cap[6];          // defined entries the arrays hold, by kind
    i32        ndefined;        // the function section's count
    i32        ncodes;          // the code section's count
    i32        ndatasec;        // the data section's count
    b32        hasdatacount;
    u32        datacount;
    i32        nrefs;           // bits in ld.refs
    swashm_Str namesec;         // the first "name" section's payload
    iz         code;            // M16: the code section's payload offset
    iz         custombytes;     // M16: custom sections' bytes but "name"'s,
                                //   ids and sizes included (the perm bound)
};

struct Const {                  // what constant found
    ConstExpr expr;
    Pend      err;              // its first validation error
    ElemItem  item;             // a valid one-instruction item
};


// Helpers

static u8 *inputend(Decode *d)
{
    return d->ld.base + d->ld.len;
}

// Bytes of the current section left after r's position, never negative.
static iz remaining(Decode *d, Reader *r)
{
    iz end  = d->secend<d->ld.len ? d->secend : d->ld.len;
    iz left = end - (r->beg - d->ld.base);
    return left>0 ? left : 0;
}

// Charge work units: LIMIT "module too complex" once the budget is spent.
static b32 charge(Decode *d, Reader *r, u8 *at, i64 n)
{
    d->ld.work -= n;
    if (d->ld.work < 0) {
        failat(r, at, SWASHM_LIMIT, "module too complex");
        return 0;
    }
    return 1;
}

// Zeroed perm space for n elements, 0 for none; out of memory is OOM.
template<typename T>
static T *alloc(Decode *d, iz n)
{
    if (n <= 0) {
        return 0;
    }
    T *p = make<T>(d->ld.perm, n);
    if (!p) {
        fail(&d->ld.err, SWASHM_OOM, "out of memory");
    }
    return p;
}

// Input bytes the module keeps, copied to perm. Constant expressions
// always are: instantiate decodes them again, trusting what load
// validated, and a borrowed input the host changed since could forge a
// reference.
static swashm_Str keepcopy(Decode *d, u8 *p, iz len)
{
    swashm_Str s = {(u8 *)"", 0};
    if (!len) {
        return s;
    }
    byte *copy = makebytes(d->ld.perm, len, 1);
    if (!copy) {
        fail(&d->ld.err, SWASHM_OOM, "out of memory");
        return s;
    }
    xcpy(copy, p, len);
    s.data = (u8 *)copy;
    s.len  = len;
    return s;
}

// Input bytes the module keeps: copied to perm, or borrowed.
static swashm_Str keep(Decode *d, u8 *p, iz len)
{
    if (len && d->ld.flags&SWASHM_LOAD_BORROW) {
        return swashm_Str{p, len};
    }
    return keepcopy(d, p, len);
}

// Record a pending error, the first only.
static void note(Pend *p, iz offset, char const *msg)
{
    if (!p->msg) {
        p->offset = offset;
        p->msg    = msg;
    }
}

static iz inputoff(Decode *d, u8 *at)
{
    return at - d->ld.base;
}

struct VecCount {
    u32 n;                      // the count as read
    i32 cap;                    // how many the section can hold
};

// A vector count, as the reference's len32: at most the bytes left in
// the module from the count's first byte. Its cap is how many elements
// the section can hold, each at least minsize bytes, so arrays stay
// linear in the input.
static VecCount veccount(Decode *d, Reader *r, i32 minsize)
{
    VecCount v  = {};
    u8      *at = r->beg;
    v.n = readu32(r);
    if (r->err->status) {
        return v;
    }
    if (v.n > (uz)(r->end - at)) {
        failat(r, at, SWASHM_MALFORMED, "length out of bounds");
        return v;
    }
    iz cap = remaining(d, r) / minsize;
    v.cap = (i32)((iz)v.n<cap ? (iz)v.n : cap);
    return v;
}

// LIMIT for a count beyond max, but only when the section could hold
// it: otherwise the module is malformed, which the reference reports.
static b32 overlimit(Reader *r, u8 *at, u32 n, i32 cap, i64 max,
                     char const *msg)
{
    if (n==(u32)cap && n>max) {
        failat(r, at, SWASHM_LIMIT, msg);
        return 1;
    }
    return 0;
}

static void setref(Decode *d, u32 func)
{
    if (func < (u32)d->nrefs) {
        d->ld.refs[func>>3] |= (u8)(1u << (func & 7));
    }
}


// Types, limits and immediates (BV §1.5)

// A value type as the reference reads one, as types.cpp's typeval: 2.0's
// reader, 3.0's readvaltype under FUNCREFS.
static ValType valtype(Decode *d, Reader *r)
{
    if (d->ld.features & SWASHM_F_FUNCREFS) {
        return readvaltype(r, d->ld.features);
    }
    u8 *at = r->beg;
    u32 b  = readbyte(r);
    if (r->err->status) {
        return 0;
    }
    if (b & 0x80) {
        return failat(r, at+1, SWASHM_MALFORMED,
                      "integer representation too long");
    }
    switch (b) {
    case VT_I32:
    case VT_I64:
    case VT_F32:
    case VT_F64:
        return b;
    case VT_V128:
        if (d->ld.features & SWASHM_F_SIMD) {
            return b;
        }
        break;
    case HT_FUNC:
    case HT_EXTERN:
        if (d->ld.features & SWASHM_F_POSTMVP) {
            return b | VT_NULLABLE;
        }
        break;
    }
    return failat(r, at, SWASHM_MALFORMED,
                  d->ld.features & SWASHM_F_POSTMVP ? "malformed reference type"
                                                    : "malformed value type");
}

// A reference type: funcref, or externref with reference types; 3.0's
// readreftype under FUNCREFS.
static ValType reftype(Decode *d, Reader *r)
{
    if (d->ld.features & SWASHM_F_FUNCREFS) {
        return readreftype(r, d->ld.features);
    }
    u8 *at = r->beg;
    u32 b  = readbyte(r);
    if (r->err->status) {
        return 0;
    }
    if (b & 0x80) {
        return failat(r, at+1, SWASHM_MALFORMED,
                      "integer representation too long");
    }
    if (b==HT_FUNC || (b==HT_EXTERN && (d->ld.features & SWASHM_F_POSTMVP))) {
        return b | VT_NULLABLE;
    }
    return failat(r, at, SWASHM_MALFORMED, "malformed reference type");
}

// A concrete reference type naming no type of the module (FUNCREFS): its
// "unknown type" message, else 0. One marks the module as one whose
// bodies are only decoded, as an unknown function type does, so the
// validator never meets an index past m->ntypes.
static char const *typeunknown(Decode *d, ValType t)
{
    if ((t & 0xff)!=VT_CONCRETE || vtindex(t)<d->ld.m->ntypes) {
        return 0;
    }
    d->typeerror = 1;
    return unknownmsg(MK_TYPE, (u64)vtindex(t));
}

// A type index that must name a function type, as the reference's
// func_type: "unknown type" past the types, "non-function type" for a
// struct or array type (M11), else 0.
static char const *typefuncmsg(Decode *d, u32 x)
{
    swashm_Module *m = d->ld.m;
    if (x >= (u32)m->ntypes) {
        return unknownmsg(MK_TYPE, x);
    } else if (m->types[x].kind != DT_FUNC) {
        return unknownmsg(MK_NONFUNC, x);
    }
    return 0;
}

// Limits. 2.0's flag is a u1 LEB128 and its bounds u32s, as in the
// reference; with MEMORY64 the flag is a byte holding only bit 0 (a
// maximum) and bit 2 (i64 addresses, SWASHM_ADDR64), and the bounds are
// u64s (§11.4).
static Limits limits(Decode *d, Reader *r)
{
    Limits lim  = {};
    u8    *at   = r->beg;
    u32    flag = readbyte(r);
    if (r->err->status) {
        return lim;
    } else if (d->ld.features & SWASHM_F_MEMORY64) {
        if (flag & 0xfa) {
            failat(r, at, SWASHM_MALFORMED, "malformed limits flags");
            return lim;
        }
        lim.min   = readu64(r);
        lim.flags = flag&4 ? SWASHM_ADDR64 : 0;
        if (flag & 1) {
            lim.max    = readu64(r);
            lim.flags |= SWASHM_HASMAX;
        }
        return lim;
    } else if ((flag & 0x7f) >= 2) {
        failat(r, at, SWASHM_MALFORMED, "integer too large");
        return lim;
    } else if (flag & 0x80) {
        failat(r, at+1, SWASHM_MALFORMED, "integer representation too long");
        return lim;
    }
    lim.min = readu32(r);
    if (flag) {
        lim.max   = readu32(r);
        lim.flags = SWASHM_HASMAX;
    }
    return lim;
}

// The reference's check_limits: the first message that applies, or 0.
static char const *checklimits(Limits lim, u64 range, char const *msg)
{
    if (lim.min > range) {
        return msg;
    } else if ((lim.flags & SWASHM_HASMAX) && lim.max>range) {
        return msg;
    } else if ((lim.flags & SWASHM_HASMAX) && lim.min>lim.max) {
        return "size minimum must not be greater than maximum";
    }
    return 0;
}

// A table's or memory's limits by its address type. MEMORY64 brings 3.0's
// wording, which names the type.
static char const *checktable(Decode *d, Limits lim)
{
    if (lim.flags & SWASHM_ADDR64) {
        return checklimits(lim, ~0ull,
                           "table size must be at most 2^64-1 for i64");
    }
    char const *v3 = "table size must be at most 2^32-1 for i32";
    char const *v2 = "table size must be at most 2^32-1";
    return checklimits(lim, 0xffffffff,
                       d->ld.features&SWASHM_F_MEMORY64 ? v3 : v2);
}

static char const *checkmemory(Decode *d, Limits lim)
{
    if (lim.flags & SWASHM_ADDR64) {
        return checklimits(lim, SWASHM_MAXPAGES64, "memory size must be at "
                           "most 2^48 pages (256 TiB) for i64");
    }
    char const *v3 = "memory size must be at most 2^16 pages (4 GiB) for i32";
    char const *v2 = "memory size must be at most 65536 pages (4GiB)";
    return checklimits(lim, SWASHM_MAXPAGES32,
                       d->ld.features&SWASHM_F_MEMORY64 ? v3 : v2);
}

static b32 mutability(Reader *r)
{
    u8 *at = r->beg;
    u32 b  = readbyte(r);
    if (!r->err->status && b>1) {
        failat(r, at, SWASHM_MALFORMED, "malformed mutability");
    }
    return b == 1;
}

static void zerobyte(Reader *r)
{
    u8 *at = r->beg;
    u32 b  = readbyte(r);
    if (!r->err->status && b) {
        failat(r, at, SWASHM_MALFORMED, "zero byte expected");
    }
}

// A memarg, as valid.cpp's vmemarg decodes it: 2.0's alignment exponent
// is below 32; with MULTIMEMORY it is a flags field below 0x80 whose bit
// 6 says a memory index follows, and with MEMORY64 the offset is a u64.
static void memop(Decode *d, Reader *r)
{
    u32 features = d->ld.features;
    u8 *at       = r->beg;
    u32 flags    = readu32(r);
    if (r->err->status) {
        return;
    } else if (!(features & SWASHM_F_MULTIMEMORY)) {
        if (flags >= 32) {
            failat(r, r->beg-1, SWASHM_MALFORMED, "malformed memop flags");
            return;
        }
    } else if (flags >= 0x80) {
        failat(r, at, SWASHM_MALFORMED, "malformed memop flags");
        return;
    } else if (flags & 0x40) {
        readu32(r);
    }
    if (!(features & SWASHM_F_MEMORY64)) {
        readu32(r);
        return;
    }
    // u64, read on past the body for its error as vmemarg does
    Reader all = {r->beg, inputend(d), r->base, r->err};
    readu64(&all);
    if (!r->err->status && all.beg>r->end) {
        failat(r, r->end, SWASHM_MALFORMED,
               "unexpected end of section or function");
    }
    r->beg = r->err->status ? r->end : all.beg;
}

// A memory index: 2.0's zero byte, a u32 with MULTIMEMORY.
static void memidx(Decode *d, Reader *r)
{
    if (d->ld.features & SWASHM_F_MULTIMEMORY) {
        readu32(r);
    } else {
        zerobyte(r);
    }
}

// A block type, the reference's three alternatives in turn: a type
// index (a non-negative s33, multi-value being POSTMVP; under FUNCREFS
// also non-negative as the i32 3.0's typeuse wraps it to, as valid.cpp
// reads one), 0x40, then a value type, whose error is the one reported.
static void blocktype(Decode *d, Reader *r)
{
    Err    e  = {};
    Reader t  = {r->beg, r->end, r->base, &e};
    i64    x  = reads33(&t);
    b32    v3 = d->ld.features & SWASHM_F_FUNCREFS;
    if (!e.status && x>=0 && (!v3 || x<=0x7fffffff) &&
        (d->ld.features & SWASHM_F_POSTMVP)) {
        r->beg = t.beg;
    } else if (r->beg<r->end && *r->beg==0x40) {
        r->beg++;
    } else {
        valtype(d, r);
    }
}

// A vector of value types (select t).
static void valtypes(Decode *d, Reader *r)
{
    u8 *at = r->beg;
    u32 n  = readu32(r);
    if (r->err->status) {
        return;
    }
    if (n > (uz)(r->end - at)) {
        failat(r, at, SWASHM_MALFORMED, "length out of bounds");
        return;
    }
    for (u32 i = 0; i<n && !r->err->status; i++) {
        valtype(d, r);
    }
}

// An instruction's immediates, decoded as the reference does, the
// instruction at at. Returns the first index, or a reference type, for
// the constant instructions, and in *y a second immediate (M11's).
static u64 immediates(Decode *d, Reader *r, u8 *at, u8 imm, u64 *y)
{
    switch (imm) {
    case IMM_NONE:
        return 0;
    case IMM_BLOCKTYPE:
        blocktype(d, r);
        return 0;
    case IMM_LABEL:
    case IMM_FUNC:
    case IMM_TYPE:
    case IMM_LOCAL:
    case IMM_GLOBAL:
    case IMM_TABLE:
    case IMM_DATA:
    case IMM_ELEM:
        return readu32(r);
    case IMM_BRTABLE: {
        u8 *at = r->beg;
        u32 n  = readu32(r);
        if (r->err->status) {
            return 0;
        } else if (n > (uz)(r->end - at)) {
            failat(r, at, SWASHM_MALFORMED, "length out of bounds");
            return 0;
        } else if (!charge(d, r, at, n)) {
            return 0;
        }
        for (u32 i = 0; i<n && !r->err->status; i++) {
            readu32(r);
        }
        return readu32(r);
    }
    case IMM_CALLI:
        readu32(r);
        if (d->ld.features & SWASHM_F_POSTMVP) {
            readu32(r);
        } else {
            zerobyte(r);                // 1.0's reserved byte
        }
        return 0;
    case IMM_TABLEINIT:
    case IMM_TABLECOPY:
        readu32(r);
        readu32(r);
        return 0;
    case IMM_SELECTT:
        valtypes(d, r);
        return 0;
    case IMM_MEMARG0:
    case IMM_MEMARG1:
    case IMM_MEMARG2:
    case IMM_MEMARG3:
    case IMM_MEMARG4:
        memop(d, r);
        return 0;
    case IMM_MEMIDX:
    case IMM_MEMFILL:
        memidx(d, r);
        return 0;
    case IMM_I32:
        reads32(r);
        return 0;
    case IMM_I64:
        reads64(r);
        return 0;
    case IMM_F32:
        readbytes(r, 4);
        return 0;
    case IMM_F64:
        readbytes(r, 8);
        return 0;
    case IMM_REFTYPE:                   // ref.null's heap type
        if (d->ld.features & SWASHM_F_FUNCREFS) {
            return readheaptype(r, d->ld.features);
        }
        return reftype(d, r);
    case IMM_MEMINIT:
        readu32(r);
        memidx(d, r);
        return 0;
    case IMM_MEMCOPY:
        memidx(d, r);
        memidx(d, r);
        return 0;
    case IMM_V128:
    case IMM_SHUFFLE:
        readbytes(r, 16);
        return 0;
    case IMM_LANE16:
    case IMM_LANE8:
    case IMM_LANE4:
    case IMM_LANE2:
        readbyte(r);
        return 0;
    case IMM_MEMLANE0:
    case IMM_MEMLANE1:
    case IMM_MEMLANE2:
    case IMM_MEMLANE3:
        memop(d, r);
        readbyte(r);
        return 0;
    case IMM_TAG:                       // throw (M10)
        return readu32(r);
    case IMM_TRYTABLE: {                // the block type and vec(catch),
        blocktype(d, r);                //   as decode.ml does (M10)
        u8 *at = r->beg;
        u32 n  = readu32(r);
        if (r->err->status) {
            return 0;
        } else if (n > (uz)(r->end - at)) {
            failat(r, at, SWASHM_MALFORMED, "length out of bounds");
            return 0;
        } else if (!charge(d, r, at, n)) {
            return 0;
        }
        for (u32 i = 0; i<n && !r->err->status; i++) {
            u8 *kat  = r->beg;
            u32 kind = readbyte(r);
            if (!r->err->status && kind>3) {
                failat(r, kat, SWASHM_MALFORMED, "malformed catch clause");
            }
            if (kind < 2) {
                readu32(r);             // the tag
            }
            readu32(r);                 // the label
        }
        return 0;
    }
    case IMM_FIELD:                     // GC (M11): a type and a second
    case IMM_TYPENUM:                   //   index, field or count
    case IMM_TYPEDATA:
    case IMM_TYPEELEM:
    case IMM_TYPETYPE: {
        u64 x = readu32(r);
        *y = readu32(r);
        return x;
    }
    case IMM_HEAPTYPE:
        return readheaptype(r, d->ld.features);
    case IMM_BRCAST: {                  // flags, label, two heap types
        u32 flags = readbyte(r);
        if (!r->err->status && (flags & 0xfc)) {
            // decode.ml's position: the opcode's, plus two
            failat(r, at+2, SWASHM_MALFORMED, "malformed br_on_cast flags");
            return 0;
        }
        readu32(r);
        readheaptype(r, d->ld.features);
        readheaptype(r, d->ld.features);
        return 0;
    }
    }
    affirm(0);
    return 0;
}


// Constant expressions (BV §2.5)

struct Nesting {                // per open block: may an else come?
    u64   bits;                 // the first 64 levels
    u8   *more;                 // the rest, transient at perm's front
    iz    nmore;                // bytes there
};

static b32 nestget(Nesting *n, i32 level)
{
    if (level < 64) {
        return n->bits>>level & 1;
    }
    level -= 64;
    return n->more[level>>3]>>(level & 7) & 1;
}

static b32 nestset(Decode *d, Reader *r, Nesting *n, i32 level, b32 v)
{
    if (level < 64) {
        n->bits = (n->bits & ~(1ull<<level)) | (u64)v<<level;
        return 1;
    }
    level -= 64;
    if (!n->more) {
        // Each level takes at least two bytes, an opcode and a block type
        n->nmore = (r->end - r->beg)/16 + 1;
        n->more  = (u8 *)makebytes(d->ld.perm, n->nmore, 1);
        if (!n->more) {
            fail(&d->ld.err, SWASHM_OOM, "out of memory");
            r->beg = r->end;
            return 0;
        }
    }
    affirm(level>>3 < n->nmore);
    u8 bit = (u8)(1u << (level & 7));
    n->more[level>>3] = (u8)(v ? n->more[level>>3] | bit
                               : n->more[level>>3] & ~bit);
    return 1;
}

struct Walk {                   // instructions being decoded
    Nesting nest;
    i32     depth;              // blocks open within the outermost
};

struct Instr {                  // one instruction walkstep decoded
    u8 *at;
    i32 row;                    // in wasmops, -1 for else or an end
    i32 depth;                  // blocks open around it
    u64 x;                      // what immediates returned
    u64 y;                      //   and their second immediate (M11)
    b32 last;                   // the outermost end, or an error
};

// Decode one instruction, as the reference's instr_block, block and
// end_ do, tracking which open blocks may take an else. Nesting bits
// may go at perm's front, which the caller restores.
static Instr walkstep(Decode *d, Reader *r, Walk *w)
{
    Instr in = {};
    in.at   = r->beg;
    in.row  = -1;
    in.last = 1;
    u32 op  = readbyte(r);
    if (r->err->status) {
        return in;
    }

    if (op==0x0b || op==0x05) {
        if (!w->depth) {
            if (op == 0x05) {
                failat(r, in.at, SWASHM_MALFORMED, "END opcode expected");
            }
            return in;
        } else if (op == 0x0b) {
            w->depth--;
        } else if (!nestget(&w->nest, w->depth-1)) {
            failat(r, in.at, SWASHM_MALFORMED, "END opcode expected");
            return in;
        } else {
            nestset(d, r, &w->nest, w->depth-1, 0);
        }
        in.last = 0;
        return in;
    }

    i32 row = -1;
    if ((op==0xfb || op==0xd3) &&       // 0xfb, ref.eq: §5.6, as vinstr
        (d->ld.features & SWASHM_F_FUNCREFS) &&
        !(d->ld.features & SWASHM_F_GC)) {
        failat(r, in.at, SWASHM_LIMIT, "unsupported feature: gc");
        return in;
    } else if (op==0xfc || op==0xfd || op==0xfb) {
        u32 feature = op==0xfc ? SWASHM_F_POSTMVP
                    : op==0xfd ? SWASHM_F_SIMD
                    :            SWASHM_F_GC;
        if (d->ld.features & feature) {
            u32 sub = readu32(r);
            if (r->err->status) {
                return in;
            }
            row = wasmoprow(op, sub);
            d->ld.m->gcops |= op == 0xfb;   // the store's mode (gcmodeof)
        }
    } else {
        row = wasmoprow(0, op);
    }
    if (row<0 || !(d->ld.features & wasmops[row].feature) ||
        (row==WOP_RETURNCALLREF && !(d->ld.features & SWASHM_F_TAILCALL))) {
        failat(r, in.at, SWASHM_MALFORMED, "illegal opcode");
        return in;
    }
    in.x = immediates(d, r, in.at, wasmops[row].imm, &in.y);
    if (r->err->status) {
        return in;
    }
    in.depth = w->depth;
    if ((op>=0x02 && op<=0x04) || op==0x1f) {       // try_table too (M10)
        if (!nestset(d, r, &w->nest, w->depth, op==0x04)) {
            return in;
        }
        w->depth++;
    }
    in.row  = row;
    in.last = 0;
    return in;
}

// The operand types of an extended constant expression (§11.2): two bits
// an entry, enough for its binary operators, which take two of i32 or
// i64. The entries beyond the inline ones go at perm's front, which
// constant restores, growing by doubling. Each value takes at least two
// input bytes, so the codes cost at most a quarter byte per input byte.
// Each growth abandons the buffer before it, so the garbage is about as
// much again: under half a byte per input byte in all, and less than the
// copy of the expression that constant keeps in their place.
enum { CT_I32 = 1, CT_I64 = 2, CT_OTHER = 3 };

struct ConstTypes {
    u8 *codes;                  // small, or perm's front
    iz  cap;                    // entries codes holds
    u8  small[16];
};

static i32 ctget(ConstTypes *s, iz i)
{
    return s->codes[i>>2] >> (i&3)*2 & 3;
}

// Set entry i, the new top: the bits above it in its byte are garbage.
static b32 ctset(Decode *d, Reader *r, ConstTypes *s, iz i, i32 code)
{
    if (i == s->cap) {
        iz    len  = s->cap / 4;
        byte *more = makebytes(d->ld.perm, 2*len, 1);
        if (!more) {
            fail(&d->ld.err, SWASHM_OOM, "out of memory");
            r->beg = r->end;
            return 0;
        }
        xcpy(more, s->codes, len);
        s->codes = (u8 *)more;
        s->cap   = 2 * s->cap;
    }
    i32 shift = (i32)(i&3) * 2;
    i32 keep  = s->codes[i>>2] & ((1<<shift) - 1);
    s->codes[i>>2] = (u8)(keep | code<<shift);
    return 1;
}

// A GC module's constant typing (M11): consttype's stack of value types,
// at perm's front past its inline entries, growing by doubling, and per
// entry the slots below it. Every constant instruction pushes exactly
// one value, so the entries under the new top are the old ones and the
// slots follow in O(1). Each value takes at least two input bytes, so
// with the garbage of growth at most 16 B per input byte.
struct ConstStack {
    ValType *vals;
    i32     *below;
    i32      n, cap;
    i32      peak;              // slots, at most
    ValType  smallvals[8];
    i32      smallbelow[8];
};

// Type one instruction with consttype, its error to *err. A count past
// SWASHM_MAXFIELDS for array.new_fixed is LIMIT when the stack holds
// them (else consttype's type error). A struct.new_default checks every
// field, so it costs its fields (§5.5), as in a function body.
static void consttyped(Decode *d, Reader *r, ConstStack *s, Instr *in,
                       Pend *err)
{
    if (s->n == s->cap) {
        iz       cap   = 2 * (iz)s->cap;
        ValType *vals  = make<ValType>(d->ld.perm, cap);
        i32     *below = make<i32>(d->ld.perm, cap);
        if (!vals || !below) {
            fail(&d->ld.err, SWASHM_OOM, "out of memory");
            r->beg = r->end;
            return;
        }
        xcpy(vals, s->vals, s->n*(iz)sizeof(*vals));
        xcpy(below, s->below, s->n*(iz)sizeof(*below));
        s->vals  = vals;
        s->below = below;
        s->cap   = (i32)cap;
    }
    if (in->row==WOP_ARRAYNEWFIXED && in->y>SWASHM_MAXFIELDS &&
        in->y<=(u64)s->n) {
        failat(r, in->at, SWASHM_LIMIT, "too many array elements");
        return;
    }
    swashm_Module *m = d->ld.m;
    if (in->row==WOP_STRUCTNEWDEFAULT && in->x<(u64)m->ntypes &&
        !charge(d, r, in->at, m->types[in->x].nparams)) {
        return;
    }

    i32 n0 = s->n;
    s->below[n0] = n0 ? s->below[n0-1] + vtwidth(s->vals[n0-1]) : 0;
    char const *msg = consttype(m, in->row, in->x, in->y, s->vals,
                                &s->n, s->cap);
    if (msg) {
        note(err, inputoff(d, in->at), msg);
        return;
    }
    affirm(s->n>=1 && s->n<=n0+1 && s->n<=s->cap);
    i32 slots = s->below[s->n-1] + vtwidth(s->vals[s->n-1]);
    s->peak = slots>s->peak ? slots : s->peak;
}

// A constant expression up to its end, decoded as the reference's
// instr_block and end_, then validated as its check_const: constness
// over the top-level instructions in order, against the first nglobals
// globals, then typing, which must leave exactly a want. With EXTCONST
// constness admits i32 and i64 add, sub and mul, and typing tracks the
// operand types. ConstExpr.depth is the peak of the slots the values
// take; evaluation (instance.cpp) never needs more. Under FUNCREFS
// ref.null's heap type must exist and ref.func is (ref $t), its
// function's type. In a GC module (M11) constness also admits ref.i31,
// struct.new, struct.new_default, array.new, array.new_default,
// array.new_fixed, any.convert_extern and extern.convert_any, and every
// instruction is typed by consttype (valid_gc.cpp); c.item is then
// ITEM_EXPR for any expression but a lone ref.null, ref.func or
// global.get.
static Const constant(Decode *d, Reader *r, ValType want, i32 nglobals)
{
    Const          c    = {};
    swashm_Module *m    = d->ld.m;
    byte          *mark = d->ld.perm->beg;
    u8            *beg  = r->beg;
    b32            ext  = d->ld.features & SWASHM_F_EXTCONST;
    Pend           consterr = {};
    Pend           typeerr  = {};
    i32            ninstr   = 0;
    iz             nvals    = 0;            // operand stack height
    ValType        bottom   = 0;            // the bottom value's type
    i32            slots    = 0;
    i32            peak     = 0;
    ConstTypes     types    = {};
    Walk           w        = {};
    b32            gc       = d->ld.features & SWASHM_F_GC;
    ConstStack     gcs      = {};
    b32            simple   = 0;        // a lone item form (GC)
    types.codes = types.small;
    types.cap   = 4 * countof(types.small);
    gcs.vals    = gcs.smallvals;
    gcs.below   = gcs.smallbelow;
    gcs.cap     = countof(gcs.smallvals);

    for (;;) {
        Instr in = walkstep(d, r, &w);
        if (r->err->status || !charge(d, r, in.at, 1) || in.last) {
            break;
        } else if (in.row < 0) {
            continue;                   // else, or a nested end
        }

        u8 *at  = in.at;
        i32 row = in.row;
        u64 x   = in.x;
        if (in.depth) {
            // nested: decoded only
        } else if (consterr.msg) {
            ninstr++;
        } else {
            ninstr++;
            ValType t     = 0;
            ValType binop = 0;          // an extended operator's type
            simple = row==WOP_REFNULL || row==WOP_REFFUNC ||
                     row==WOP_GLOBALGET;
            switch (row) {
            case WOP_I32CONST:  t = VT_I32;   break;
            case WOP_I64CONST:  t = VT_I64;   break;
            case WOP_F32CONST:  t = VT_F32;   break;
            case WOP_F64CONST:  t = VT_F64;   break;
            case WOP_V128CONST: t = VT_V128;  break;
            case WOP_REFNULL:
                t = (ValType)x;
                note(&typeerr, inputoff(d, at), typeunknown(d, t));
                c.item.op = ITEM_NULL;
                break;
            case WOP_REFFUNC:
                t = VT_FUNCREF;
                if (x >= (u64)m->nfuncs) {
                    note(&typeerr, inputoff(d, at),
                         unknownmsg(MK_FUNC, x));
                } else {
                    setref(d, (u32)x);
                    if (d->ld.features & SWASHM_F_FUNCREFS) {
                        t = vtref(m->functypes[x], 0);  // (ref $t)
                    }
                }
                c.item.op    = ITEM_FUNC;
                c.item.index = (u32)x;
                break;
            case WOP_GLOBALGET:
                if (x >= (u64)nglobals) {
                    note(&consterr, inputoff(d, at),
                         unknownmsg(MK_GLOBAL, x));
                } else if (m->globals[x].mut) {
                    note(&consterr, inputoff(d, at),
                         "constant expression required");
                } else {
                    t = m->globals[x].type;
                }
                c.item.op    = ITEM_GLOBAL;
                c.item.index = (u32)x;
                break;
            case WOP_I32ADD: case WOP_I32SUB: case WOP_I32MUL:
                binop = VT_I32;
                break;
            case WOP_I64ADD: case WOP_I64SUB: case WOP_I64MUL:
                binop = VT_I64;
                break;
            case WOP_REFI31:            // GC rows: only with GC (walkstep)
            case WOP_STRUCTNEW:
            case WOP_STRUCTNEWDEFAULT:
            case WOP_ARRAYNEW:
            case WOP_ARRAYNEWDEFAULT:
            case WOP_ARRAYNEWFIXED:
            case WOP_ANYCONVERTEXTERN:
            case WOP_EXTERNCONVERTANY:
                break;
            default:
                note(&consterr, inputoff(d, at),
                     "constant expression required");
            }
            if (binop && !ext) {
                binop = 0;
                note(&consterr, inputoff(d, at),
                     "constant expression required");
            }

            if (typeerr.msg || consterr.msg) {
                // typing stopped at its first error
            } else if (gc) {
                consttyped(d, r, &gcs, &in, &typeerr);
                if (d->ld.err.status) {
                    break;
                }
            } else if (binop) {
                i32 code = binop==VT_I32 ? CT_I32 : CT_I64;
                if (nvals<2 || ctget(&types, nvals-1)!=code ||
                    ctget(&types, nvals-2)!=code) {
                    note(&typeerr, inputoff(d, at), "type mismatch");
                } else {
                    nvals--;
                    slots--;
                    bottom = nvals==1 ? binop : bottom;
                }
            } else if (t) {
                i32 code = t==VT_I32 ? CT_I32 : t==VT_I64 ? CT_I64 : CT_OTHER;
                if (ext && !ctset(d, r, &types, nvals, code)) {
                    break;
                }
                bottom = nvals ? bottom : t;
                nvals++;
                slots += vtwidth(t);
                peak   = slots>peak ? slots : peak;
            }
        }
    }
    if (gc) {
        nvals  = gcs.n;
        bottom = gcs.n ? gcs.vals[0] : 0;
        peak   = gcs.peak;
    }
    d->ld.perm->beg = mark;             // the nesting bits, the types
    if (d->ld.err.status) {
        return c;
    }

    if (consterr.msg) {
        c.err = consterr;
    } else if (typeerr.msg) {
        c.err = typeerr;
    } else if (nvals!=1 || !vtsub(m, bottom, want)) {
        note(&c.err, inputoff(d, beg), "type mismatch");
    }
    if (ninstr != 1) {
        c.item = {};
    }
    if (gc && (ninstr!=1 || !simple)) {
        c.item    = {};
        c.item.op = ITEM_EXPR;
    }
    swashm_Str kept = keepcopy(d, beg, r->beg - beg);
    c.expr.beg   = kept.data;
    c.expr.len   = (i32)kept.len;
    c.expr.depth = peak;
    m->constdepth = peak>m->constdepth ? peak : m->constdepth;
    return c;
}

// The globals a constant expression may name (§11.2): 2.0's only the
// imported ones. With EXTCONST, or GC, whose proposal it is, a global's
// initializer sees those before it, own is its index among the own
// globals, a segment's offset or item (own -1) every global, and a table
// initializer (own -2), checked before the globals as in the reference,
// still the imported ones.
static i32 constglobals(Decode *d, i32 own)
{
    swashm_Module *m   = d->ld.m;
    u32            all = SWASHM_F_EXTCONST | SWASHM_F_GC;
    if (!(d->ld.features & all) || own==-2) {
        return m->nglobalimports;
    } else if (own == -1) {
        return m->nglobals;
    }
    i32 n = m->nglobals - m->nglobalimports;
    return m->nglobalimports + (own<n ? own : n);
}


// A function body decoded only, for one that can't be validated, or
// after its INVALID: the reference decodes every body before it
// validates any (§5.1). Its decoding errors are validfunc's for the
// same bytes, down to its "too many locals" and its messages for a body
// that runs out (vtruncated) or has bytes after its end (vfinish), but
// no LIMIT applies, save that of GC's things when it is left out (§5.6).
// Allocates nothing that outlives it, and scratch not at all, so a body
// beyond the scratch bound costs nothing.
static void skimbody(Decode *d, Reader *r)
{
    u8 *at    = r->beg;
    u32 nruns = readu32(r);
    if (!r->err->status && nruns>(uz)(inputend(d) - r->beg)) {
        failat(r, at, SWASHM_MALFORMED, "length out of bounds");
    }
    u64 total = 0;
    for (u32 i = 0; i<nruns && !r->err->status; i++) {
        total += readu32(r);
        valtype(d, r);
    }
    if (r->err->status) {
        return;
    } else if (total >= 1ull<<32) {
        failat(r, at, SWASHM_MALFORMED, "too many locals");
        return;
    }

    byte *mark = d->ld.perm->beg;
    Walk  w    = {};
    for (;;) {
        if (r->beg == r->end) {
            char const *msg = "END opcode expected";
            if (r->end == inputend(d)) {
                msg = "unexpected end of section or function";
            } else if (*r->end==0x0b && !w.depth) {
                msg = "section size mismatch";
            }
            failat(r, r->end, SWASHM_MALFORMED, msg);
            break;
        }
        Instr in = walkstep(d, r, &w);
        if (r->err->status || in.last) {
            break;
        } else if ((in.row==WOP_MEMORYINIT || in.row==WOP_DATADROP ||
                    in.row==WOP_ARRAYNEWDATA || in.row==WOP_ARRAYINITDATA) &&
                   d->ld.datacount<0) {
            failat(r, in.at, SWASHM_MALFORMED, "data count section required");
            break;
        }
    }
    d->ld.perm->beg = mark;             // the nesting bits
    if (!r->err->status && r->beg!=r->end) {
        failat(r, r->beg, SWASHM_MALFORMED, "section size mismatch");
    }
}


// The skim and the per-kind arrays

// A section id's place in the order: custom 0, then 1-13 (tag 6, 3.0).
static i32 sectionrank(u32 id)
{
    static u8 const ranks[14] = {0, 1, 2, 3, 4, 5, 7, 8, 9, 10, 12, 13, 11, 6};
    return id<14 ? ranks[id] : -1;
}

// The last section id: the tag section's 13 under EXCEPTIONS (M10), the
// data count's 12 with bulk memory, which is POSTMVP.
static u32 lastsecid(Decode *d)
{
    return d->ld.features&SWASHM_F_EXCEPTIONS ? 13 :
           d->ld.features&SWASHM_F_POSTMVP    ? 12 : 11;
}

// Section headers up to the first framing or order problem, which the
// decoder will find again: where each section is, for allocation.
static void skim(Decode *d)
{
    u8 *p    = d->ld.base + 8;
    u8 *end  = inputend(d);
    i32 last = 0;
    while (p < end) {
        u32 id = *p;
        if (id > lastsecid(d)) {
            return;
        }
        i32 rank = sectionrank(id);
        if (id && rank<=last) {
            return;
        }
        Err    e    = {};
        Reader r    = {p+1, end, d->ld.base, &e};
        u32    size = readu32(&r);
        if (e.status || size>(uz)(end - r.beg)) {
            return;
        }
        if (id) {
            last = rank;
            d->secs[id].beg  = r.beg;
            d->secs[id].len  = size;
            d->secs[id].seen = 1;
        } else {
            d->capcustoms++;
        }
        p = r.beg + size;
    }
}

// How many elements of at least minsize bytes a skimmed section's
// vector may hold.
static i32 veccap(Decode *d, i32 id, i32 minsize)
{
    Sec *s = d->secs + id;
    if (!s->seen) {
        return 0;
    }
    Err    e = {};
    Reader r = {s->beg, inputend(d), d->ld.base, &e};
    u32    n = readu32(&r);
    iz     end  = (s->beg - d->ld.base) + s->len;
    iz     left = (end<d->ld.len ? end : d->ld.len) - (r.beg - d->ld.base);
    if (e.status || left<=0) {
        return 0;
    }
    left /= minsize;
    return (i32)(n<(uz)left ? (iz)n : left);    // left > 0
}

// The arrays indexed by function, table, memory and global index,
// imports first, once the imports are counted: before the first section
// past the import section.
static void allockinds(Decode *d)
{
    if (d->kinds) {
        return;
    }
    d->kinds = 1;
    swashm_Module *m = d->ld.m;
    d->cap[SWASHM_EXTERN_FUNC]   = veccap(d, 3, 1);
    d->cap[SWASHM_EXTERN_TABLE]  = veccap(d, 4, 3);
    d->cap[SWASHM_EXTERN_MEMORY] = veccap(d, 5, 2);
    d->cap[SWASHM_EXTERN_GLOBAL] = veccap(d, 6, 3);
    d->cap[SWASHM_EXTERN_TAG]    = veccap(d, 13, 2);

    i32 nf = d->nimp[SWASHM_EXTERN_FUNC];
    i32 nt = d->nimp[SWASHM_EXTERN_TABLE];
    i32 nm = d->nimp[SWASHM_EXTERN_MEMORY];
    i32 ng = d->nimp[SWASHM_EXTERN_GLOBAL];
    i32 nx = d->nimp[SWASHM_EXTERN_TAG];
    m->nfuncs   = m->nfuncimports   = nf;
    m->ntables  = m->ntableimports  = nt;
    m->nmems    = m->nmemimports    = nm;
    m->nglobals = m->nglobalimports = ng;
    m->ntags    = m->ntagimports    = nx;
    m->functypes = alloc<u32>(d, nf + d->cap[SWASHM_EXTERN_FUNC]);
    m->tables    = alloc<TableDef>(d, nt + d->cap[SWASHM_EXTERN_TABLE]);
    m->mems      = alloc<Limits>(d, nm + d->cap[SWASHM_EXTERN_MEMORY]);
    m->globals   = alloc<GlobalDef>(d, ng + d->cap[SWASHM_EXTERN_GLOBAL]);
    m->tagtypes  = alloc<u32>(d, nx + d->cap[SWASHM_EXTERN_TAG]);
    d->nrefs     = nf + d->cap[SWASHM_EXTERN_FUNC];
    d->ld.refs   = alloc<u8>(d, (d->nrefs + 7)/8);
}


// Sections (BV §1.7)

// A tag type (M10): a zero byte, then a type index, 3.0's typeuse, which
// is malformed from 2^31; its error, if any, goes to p: an unknown type,
// a struct or array type (M11), or one with results, as the reference's
// check_tagtype. An error also stops the bodies, whose throws would
// read the type.
static u32 tagtype(Decode *d, Reader *r, Pend *p, iz offset)
{
    swashm_Module *m  = d->ld.m;
    u8            *at = r->beg;
    if (readbyte(r) && !r->err->status) {
        failat(r, at, SWASHM_MALFORMED, "zero byte expected");
    }
    at = r->beg;
    u32 x = readu32(r);
    if (r->err->status) {
        return 0;
    } else if (x > 0x7fffffff) {
        failat(r, at, SWASHM_MALFORMED, "malformed type index");
        return 0;
    }
    char const *msg = typefuncmsg(d, x);
    if (msg) {
        note(p, offset, msg);
    } else if (m->types[x].nresults) {
        note(p, offset, "non-empty tag result type");
    }
    d->typeerror |= p->msg != 0;
    return x;
}

// The import section, twice: pass 0 decodes, validates and counts each
// kind; pass 1, after allockinds, stores. Imports are validated right
// to left, so the last bad one's error is the one pending; under
// FUNCREFS left to right, as 3.0's check_list, so the first one's.
static void importsection(Decode *d, Reader *r, i32 pass)
{
    swashm_Module *m  = d->ld.m;
    u8            *at = r->beg;
    VecCount       vc  = veccount(d, r, 4);
    u32            n   = vc.n;
    i32            cap = vc.cap;
    if (r->err->status) {
        return;
    }
    if (!pass) {
        if (overlimit(r, at, n, cap, SWASHM_MAXIMPORTS, "too many imports")) {
            return;
        }
        m->nimports = (i32)n;
    } else {
        m->imports = alloc<Import>(d, cap);
    }

    i32 next[6] = {};               // pass 1: the next entry of each kind
    for (u32 i = 0; i < n; i++) {
        u8        *iat  = r->beg;
        swashm_Str mod  = readname(r);
        swashm_Str name = readname(r);
        u8        *kat  = r->beg;
        u32        kind = readbyte(r);
        if (r->err->status) {
            return;
        }

        Import    imp = {};
        TableDef  tab = {};
        Limits    mem = {};
        GlobalDef glo = {};
        Pend      p   = {};
        switch (kind) {
        case 0: {
            u8 *xat = r->beg;
            imp.index = readu32(r);
            if (r->err->status) {
                return;
            } else if ((d->ld.features & SWASHM_F_FUNCREFS) &&
                       imp.index > 0x7fffffff) {
                // 3.0's typeuse, as tagtype; 2.0 reads a plain var
                failat(r, xat, SWASHM_MALFORMED, "malformed type index");
                return;
            }
            note(&p, inputoff(d, xat), typefuncmsg(d, imp.index));
        } break;
        case 1:
            tab.type = reftype(d, r);
            tab.lim  = limits(d, r);
            note(&p, inputoff(d, iat), typeunknown(d, tab.type));
            note(&p, inputoff(d, iat), checktable(d, tab.lim));
            break;
        case 2:
            mem = limits(d, r);
            note(&p, inputoff(d, iat), checkmemory(d, mem));
            break;
        case 3:
            glo.type = valtype(d, r);
            glo.mut  = mutability(r);
            note(&p, inputoff(d, iat), typeunknown(d, glo.type));
            if (glo.mut && !(d->ld.features & SWASHM_F_POSTMVP)) {
                note(&p, inputoff(d, iat),
                     "mutable globals cannot be imported");
            }
            break;
        case 4:
            if (d->ld.features & SWASHM_F_EXCEPTIONS) {
                imp.index = tagtype(d, r, &p, inputoff(d, iat));
                break;
            }
            [[fallthrough]];
        default:
            failat(r, kat, SWASHM_MALFORMED, "malformed import kind");
            return;
        }
        if (r->err->status) {
            return;
        }
        imp.kind = (u8)(kind + 1);

        if (!pass) {
            d->nimp[imp.kind]++;
            if (p.msg && (d->ld.features & SWASHM_F_FUNCREFS)) {
                note(&d->pend[P_IMPORT], p.offset, p.msg);
                d->typeerror |= !kind;
            } else if (p.msg) {
                d->pend[P_IMPORT] = p;      // the last bad import's
                d->typeerror |= !kind;
            }
            if (!charge(d, r, iat, 1)) {
                return;
            }
            continue;
        }

        if ((i32)i >= cap) {
            continue;
        }
        i32 entry = next[imp.kind]++;
        switch (imp.kind) {
        case SWASHM_EXTERN_FUNC:   m->functypes[entry] = imp.index;  break;
        case SWASHM_EXTERN_TABLE:  m->tables[entry]    = tab;        break;
        case SWASHM_EXTERN_MEMORY: m->mems[entry]      = mem;        break;
        case SWASHM_EXTERN_GLOBAL: m->globals[entry]   = glo;        break;
        case SWASHM_EXTERN_TAG:    m->tagtypes[entry]  = imp.index;  break;
        }
        if (imp.kind!=SWASHM_EXTERN_FUNC && imp.kind!=SWASHM_EXTERN_TAG) {
            imp.index = (u32)entry;
        }
        imp.module = keep(d, mod.data, mod.len);
        imp.name   = keep(d, name.data, name.len);
        m->imports[i] = imp;
    }

    if (!pass && d->nimp[SWASHM_EXTERN_TABLE]>SWASHM_MAXTABLES) {
        failat(r, at, SWASHM_LIMIT, "too many tables");
    } else if (!pass && (d->ld.features & SWASHM_F_MULTIMEMORY) &&
               d->nimp[SWASHM_EXTERN_MEMORY]>SWASHM_MAXMEMORIES) {
        failat(r, at, SWASHM_LIMIT, "too many memories");
    }
}

// The tag section (M10, id 13, between memory and global).
static void tagsection(Decode *d, Reader *r)
{
    swashm_Module *m  = d->ld.m;
    u8            *at = r->beg;
    u32            n  = veccount(d, r, 2).n;
    i32 cap = d->cap[SWASHM_EXTERN_TAG];
    if (r->err->status || overlimit(r, at, n, n<=(u32)cap ? (i32)n : -1,
                                    SWASHM_MAXTAGS - m->ntagimports,
                                    "too many tags")) {
        return;
    }
    m->ntags = m->ntagimports + (i32)(n<=(u32)cap ? n : (u32)cap);
    for (u32 i = 0; i < n; i++) {
        u8 *tat = r->beg;
        u32 x   = tagtype(d, r, &d->pend[P_TAG], inputoff(d, tat));
        if (r->err->status || !charge(d, r, tat, 1)) {
            return;
        }
        if (i < (u32)cap) {
            m->tagtypes[m->ntagimports+i] = x;
        }
    }
}

static void functionsection(Decode *d, Reader *r)
{
    swashm_Module *m  = d->ld.m;
    u8            *at = r->beg;
    u32            n  = veccount(d, r, 1).n;
    i32 cap = d->cap[SWASHM_EXTERN_FUNC];
    if (r->err->status || overlimit(r, at, n, n<=(u32)cap ? (i32)n : -1,
                                    SWASHM_MAXFUNCS - m->nfuncimports,
                                    "too many functions")) {
        return;
    }
    m->nfuncs   = m->nfuncimports + (i32)(n<=(u32)cap ? n : (u32)cap);
    d->ndefined = (i32)n;
    for (u32 i = 0; i < n; i++) {
        u8 *xat = r->beg;
        u32 x   = readu32(r);
        if (r->err->status || !charge(d, r, xat, 1)) {
            return;
        }
        char const *msg = typefuncmsg(d, x);
        if (msg) {
            note(&d->pend[P_FUNC], inputoff(d, xat), msg);
            d->typeerror = 1;
        }
        if (i < (u32)cap) {
            m->functypes[m->nfuncimports+i] = x;
        }
    }
}

// Tables, with 3.0's initializers (40 00 tabletype expr) under EXTCONST
// or FUNCREFS. Under FUNCREFS a table without one is checked as if it
// had ref.null of its heap type, as the reference decodes it: an element
// type that isn't defaultable is a "type mismatch".
static void tablesection(Decode *d, Reader *r)
{
    swashm_Module *m  = d->ld.m;
    u8            *at = r->beg;
    u32            n  = veccount(d, r, 3).n;
    i32 cap = d->cap[SWASHM_EXTERN_TABLE];
    if (r->err->status || overlimit(r, at, n, n<=(u32)cap ? (i32)n : -1,
                                    SWASHM_MAXTABLES - m->ntableimports,
                                    "too many tables")) {
        return;
    }
    m->ntables = m->ntableimports + (i32)(n<=(u32)cap ? n : (u32)cap);
    for (u32 i = 0; i < n; i++) {
        u8      *tat  = r->beg;
        TableDef t    = {};
        Const    c    = {};
        u32      ext  = SWASHM_F_EXTCONST | SWASHM_F_FUNCREFS;
        b32      init = r->beg<r->end && *r->beg==0x40 &&
                        (d->ld.features & ext);
        if (init) {
            r->beg++;
            u8 *zat = r->beg;
            if (readbyte(r) && !r->err->status) {
                failat(r, zat, SWASHM_MALFORMED, "zero byte expected");
            }
        }
        t.type = reftype(d, r);
        t.lim  = limits(d, r);
        if (init && !r->err->status) {
            c = constant(d, r, t.type, constglobals(d, -2));
            t.init = c.expr;
        }
        if (init && d->ld.err.status==SWASHM_MALFORMED) {
            // The reference tries this form, and on a decoding error
            // anywhere in it decodes the plain form, which fails at the
            // 0x40 as a reference type.
            d->ld.err      = {};
            d->ld.err.func = -1;
            r->beg         = tat;
            reftype(d, r);
        }
        if (r->err->status || !charge(d, r, tat, 1)) {
            return;
        }
        char const *msg = typeunknown(d, t.type);
        msg = msg ? msg : checktable(d, t.lim);
        if (msg) {
            note(&d->pend[P_TABLE], inputoff(d, tat), msg);
        }
        if (c.err.msg) {
            note(&d->pend[P_TABLE], c.err.offset, c.err.msg);
        } else if (!init && !vtdefaultable(t.type)) {
            note(&d->pend[P_TABLE], inputoff(d, tat), "type mismatch");
        }
        if (i < (u32)cap) {
            m->tables[m->ntableimports+i] = t;
            u64 min = t.lim.min;
            m->mostelems = min>m->mostelems ? min : m->mostelems;
        }
    }
}

// Without MULTIMEMORY, more than one memory is 2.0's INVALID (endchecks),
// so the LIMIT applies only with it.
static void memorysection(Decode *d, Reader *r)
{
    swashm_Module *m  = d->ld.m;
    u8            *at = r->beg;
    u32            n  = veccount(d, r, 2).n;
    i32 cap = d->cap[SWASHM_EXTERN_MEMORY];
    if (r->err->status) {
        return;
    } else if ((d->ld.features & SWASHM_F_MULTIMEMORY) &&
               overlimit(r, at, n, n<=(u32)cap ? (i32)n : -1,
                         SWASHM_MAXMEMORIES - m->nmemimports,
                         "too many memories")) {
        return;
    }
    m->nmems = m->nmemimports + (i32)(n<=(u32)cap ? n : (u32)cap);
    for (u32 i = 0; i < n; i++) {
        u8    *mat = r->beg;
        Limits lim = limits(d, r);
        if (r->err->status || !charge(d, r, mat, 1)) {
            return;
        }
        char const *msg = checkmemory(d, lim);
        if (msg) {
            note(&d->pend[P_MEMORY], inputoff(d, mat), msg);
        }
        if (i < (u32)cap) {
            m->mems[m->nmemimports+i] = lim;
            m->mostpages = lim.min>m->mostpages ? lim.min : m->mostpages;
        }
    }
}

static void globalsection(Decode *d, Reader *r)
{
    swashm_Module *m  = d->ld.m;
    u8            *at = r->beg;
    u32            n  = veccount(d, r, 3).n;
    i32 cap = d->cap[SWASHM_EXTERN_GLOBAL];
    if (r->err->status || overlimit(r, at, n, n<=(u32)cap ? (i32)n : -1,
                                    SWASHM_MAXGLOBALS - m->nglobalimports,
                                    "too many globals")) {
        return;
    }
    m->nglobals = m->nglobalimports + (i32)(n<=(u32)cap ? n : (u32)cap);
    for (u32 i = 0; i < n; i++) {
        u8       *gat = r->beg;
        GlobalDef g   = {};
        g.type = valtype(d, r);
        g.mut  = mutability(r);
        if (r->err->status) {
            return;
        }
        Const c = constant(d, r, g.type, constglobals(d, (i32)i));
        if (r->err->status || !charge(d, r, gat, 1)) {
            return;
        }
        g.init = c.expr;
        char const *msg = typeunknown(d, g.type);
        if (msg) {
            note(&d->pend[P_GLOBAL], inputoff(d, gat), msg);
        } else if (c.err.msg) {
            note(&d->pend[P_GLOBAL], c.err.offset, c.err.msg);
        }
        if (i < (u32)cap) {
            m->globals[m->nglobalimports+i] = g;
        }
    }
}

struct ExportKey {              // export sorting, transient
    swashm_Str name;
    i32        index;
};

static b32 exportbefore(ExportKey *a, ExportKey *b)
{
    return strorder(a->name, b->name) < 0;
}

// Exports: each index must exist, then each name must be new, in module
// order, as the reference folds over them; under FUNCREFS every index
// before any name, as 3.0's check_module. byname sorts by name.
static void exportsection(Decode *d, Reader *r)
{
    swashm_Module *m  = d->ld.m;
    u8            *at = r->beg;
    VecCount       vc  = veccount(d, r, 3);
    u32            n   = vc.n;
    i32            cap = vc.cap;
    if (r->err->status ||
        overlimit(r, at, n, cap, SWASHM_MAXEXPORTS, "too many exports")) {
        return;
    }
    m->exports  = alloc<Export>(d, cap);
    m->byname   = alloc<i32>(d, cap);
    m->nexports = (i32)n;
    if (d->ld.err.status) {
        return;
    }

    i32 unknown = -1;               // the first export with a bad index
    iz  unknownat = 0;
    char const *badmsg = 0;
    for (u32 i = 0; i < n; i++) {
        u8        *eat  = r->beg;
        swashm_Str name = readname(r);
        u8        *kat  = r->beg;
        u32        kind = readbyte(r);
        u32        x    = 0;
        if (!r->err->status) {
            u32 last = d->ld.features&SWASHM_F_EXCEPTIONS ? 4 : 3;
            if (kind > last) {
                failat(r, kat, SWASHM_MALFORMED, "malformed export kind");
            }
            x = readu32(r);
        }
        if (r->err->status || !charge(d, r, eat, 1)) {
            return;
        }

        char const *msg = 0;
        switch (kind) {
        case 0:
            if (x >= (u32)m->nfuncs) {
                msg = unknownmsg(MK_FUNC, x);
            } else {
                setref(d, x);
            }
            break;
        case 1:
            msg = x>=(u32)m->ntables ? unknownmsg(MK_TABLE, x) : 0;
            break;
        case 2:
            msg = x>=(u32)m->nmems ? unknownmsg(MK_MEMORY, x) : 0;
            break;
        case 3:
            if (x >= (u32)m->nglobals) {
                msg = unknownmsg(MK_GLOBAL, x);
            } else if (m->globals[x].mut &&
                       !(d->ld.features & SWASHM_F_POSTMVP)) {
                msg = "mutable globals cannot be exported";
            }
            break;
        case 4:
            msg = x>=(u32)m->ntags ? unknownmsg(MK_TAG, x) : 0;
            break;
        }
        if (msg && unknown<0) {
            unknown    = (i32)i;
            unknownat  = inputoff(d, eat);
            badmsg     = msg;
        }
        if (i < (u32)cap) {
            Export *e = m->exports + i;
            e->name  = keep(d, name.data, name.len);
            e->kind  = (u8)(kind + 1);
            e->index = x;
        }
    }
    if (d->ld.err.status || (u32)cap!=n || !n) {
        return;                     // more than fit: a size mismatch
    }

    // Sort the names, briefly at perm's front
    byte      *mark = d->ld.perm->beg;
    ExportKey *keys = make<ExportKey>(d->ld.perm, 2*(iz)n);
    if (!keys) {
        fail(&d->ld.err, SWASHM_OOM, "out of memory");
        return;
    }
    for (u32 i = 0; i < n; i++) {
        keys[i].name  = m->exports[i].name;
        keys[i].index = (i32)i;
    }
    if (!charge(d, r, at, msort(keys, keys+n, (iz)n, exportbefore))) {
        d->ld.perm->beg = mark;
        return;
    }
    i32 dup = -1;                   // the first export with an old name
    for (u32 i = 0; i < n; i++) {
        m->byname[i] = keys[i].index;
        if (i && streq(keys[i-1].name, keys[i].name) &&
            (dup<0 || keys[i].index<dup)) {
            dup = keys[i].index;
        }
    }
#ifdef SWASHM_TEST
    affirm(d->ld.perm->beg - (byte *)m <= (iz)SWASHM_LOAD_PERM_PER_BYTE*d->ld.len + SWASHM_LOAD_PERM_FIXED);
#endif
    d->ld.perm->beg = mark;

    b32 v3 = d->ld.features & SWASHM_F_FUNCREFS;
    if (unknown>=0 && (v3 || dup<0 || unknown<=dup)) {
        note(&d->pend[P_EXPORT], unknownat, badmsg);
    } else if (dup >= 0) {
        // The export's own offset isn't kept: the section's will do
        note(&d->pend[P_EXPORT], inputoff(d, at), "duplicate export name");
    }
}

static void startsection(Decode *d, Reader *r)
{
    swashm_Module *m  = d->ld.m;
    u8            *at = r->beg;
    u32            x  = readu32(r);
    if (r->err->status) {
        return;
    }
    if (x >= (u32)m->nfuncs) {
        note(&d->pend[P_START], inputoff(d, at), unknownmsg(MK_FUNC, x));
        return;
    }
    m->start = (i32)x;
    if (!d->typeerror) {
        DefType *t = m->types + m->functypes[x];
        if (t->nparams || t->nresults) {
            note(&d->pend[P_START], inputoff(d, at),
                 "start function must not have parameters or results");
        }
    }
}

// One element segment (BV §1.8): items are checked first, then the
// table, its type and the offset, as the reference's check_elem. Under
// FUNCREFS the segment's type comes first, and kinds 0-3, a vector of
// function indexes, are (ref func). In a GC module (M11) an item that is
// no lone ref.null, ref.func or global.get is ITEM_EXPR, its expression
// in exprs at its own index, made on the first one. Wasm 1.0, without
// bulk memory, has no kinds: the number is the table's index, and kind
// 0's form follows.
static void elemsegment(Decode *d, Reader *r, ElemSeg *s, b32 kept)
{
    swashm_Module *m   = d->ld.m;
    u8            *sat = r->beg;
    u32            flag = readu32(r);
    if (r->err->status) {
        return;
    } else if (!(d->ld.features & SWASHM_F_POSTMVP)) {
        s->table = flag;
        flag     = 0;
    } else if (flag > 7) {
        failat(r, sat, SWASHM_MALFORMED, "malformed elements segment kind");
        return;
    }
    b32 exprs = flag & 4;
    s->mode = !(flag & 1) ? SEG_ACTIVE
            : (flag & 2)  ? SEG_DECLARATIVE
            :               SEG_PASSIVE;
    s->type = VT_FUNCREF;
    if (!exprs && (d->ld.features & SWASHM_F_FUNCREFS)) {
        s->type = HT_FUNC;
    }

    Pend typeerr  = {};
    Pend tableerr = {};
    Pend offseterr = {};
    if (s->mode == SEG_ACTIVE) {
        u8 *tat = s->table ? sat : r->beg;
        if (flag & 2) {
            s->table = readu32(r);
        }
        ValType addr = VT_I32;              // the offset's type
        if (!r->err->status && s->table<(u32)m->ntables) {
            addr = tableaddr(m, s->table);
        }
        Const c = constant(d, r, addr, constglobals(d, -1));
        s->offset = c.expr;
        offseterr = c.err;
        if (s->table >= (u32)m->ntables) {
            note(&tableerr, inputoff(d, tat),
                 unknownmsg(MK_TABLE, s->table));
        }
    }
    if (flag & 3) {
        if (exprs) {
            u8 *rat = r->beg;
            s->type = reftype(d, r);
            note(&typeerr, inputoff(d, rat), typeunknown(d, s->type));
        } else {
            u8 *kat = r->beg;
            u32 k   = readbyte(r);
            if (!r->err->status && k) {
                failat(r, kat, SWASHM_MALFORMED, "malformed element kind");
            }
        }
    }
    if (r->err->status) {
        return;
    }
    if (s->mode==SEG_ACTIVE && !tableerr.msg &&
        !vtsub(m, s->type, m->tables[s->table].type)) {
        note(&tableerr, inputoff(d, sat), "type mismatch");
    }

    u8 *nat = r->beg;
    VecCount vc  = veccount(d, r, 1);
    u32 n   = vc.n;
    i32 cap = vc.cap;
    if (!kept) {
        cap = 0;
    }
    if (r->err->status || overlimit(r, nat, n, n<=(u32)cap ? (i32)n : -1,
                                    SWASHM_MAXSEGITEMS,
                                    "too many element segment items")) {
        return;
    }
    s->items = alloc<ElemItem>(d, cap);
    s->count = (i32)n;
    Pend     itemerr = {};
    ElemItem spare   = {};
    for (u32 i = 0; i<n && !r->err->status; i++) {
        u8       *iat = r->beg;
        ElemItem *it  = i<(u32)cap ? s->items+i : &spare;
        if (exprs) {
            Const c = constant(d, r, s->type, constglobals(d, -1));
            if (c.err.msg) {
                note(&itemerr, c.err.offset, c.err.msg);
            }
            *it = c.item;
            if (it->op==ITEM_EXPR && it!=&spare) {
                if (!s->exprs) {
                    s->exprs = alloc<ConstExpr>(d, cap);
                    if (!s->exprs) {
                        return;
                    }
                }
                it->index   = i;
                s->exprs[i] = c.expr;
            }
        } else {
            it->op    = ITEM_FUNC;
            it->index = readu32(r);
            if (r->err->status) {
                return;
            } else if (it->index >= (u32)m->nfuncs) {
                note(&itemerr, inputoff(d, iat),
                     unknownmsg(MK_FUNC, it->index));
            } else {
                setref(d, it->index);
            }
        }
        charge(d, r, iat, 1);
    }
    if (r->err->status) {
        return;
    }

    Pend *p = typeerr.msg  ? &typeerr
            : itemerr.msg  ? &itemerr
            : tableerr.msg ? &tableerr
            :                &offseterr;
    if (p->msg) {
        note(&d->pend[P_ELEM], p->offset, p->msg);
    }
}

static void elemsection(Decode *d, Reader *r)
{
    swashm_Module *m  = d->ld.m;
    u8            *at = r->beg;
    VecCount       vc  = veccount(d, r, 3);
    u32            n   = vc.n;
    i32            cap = vc.cap;
    if (r->err->status || overlimit(r, at, n, cap, SWASHM_MAXELEMS,
                                    "too many element segments")) {
        return;
    }
    m->elems  = alloc<ElemSeg>(d, cap);
    m->nelems = (i32)n;
    ElemSeg spare;
    for (u32 i = 0; i<n && !r->err->status; i++) {
        u8      *sat = r->beg;
        b32      kept = i < (u32)cap;
        ElemSeg *s   = kept ? m->elems+i : &spare;
        *s = {};
        elemsegment(d, r, s, kept);
        charge(d, r, sat, 1);
    }
}

// The data count. No limit here: the data section's own count must
// match it, and that is held to SWASHM_MAXDATAS when the section could
// hold so many, else the module is malformed, which the reference
// reports. Until then a larger count is clamped, so the module is
// rejected whatever the bodies make of it.
static void datacountsection(Decode *d, Reader *r)
{
    u32 n = readu32(r);
    if (r->err->status) {
        return;
    }
    i32 clamped = n<SWASHM_MAXDATAS ? (i32)n : SWASHM_MAXDATAS;
    d->hasdatacount = 1;
    d->datacount    = n;
    d->ld.datacount = clamped;
    d->ld.m->ndatas = clamped;
}

// SWASHM_LOAD_DEBUG (M14): the module's ModuleDebug, its per-function
// arrays for n bodies, and room for a site per byte of the section, which
// bounds its instructions. Before the first body's IR, built in place.
static void debugbegin(Decode *d, i32 n, iz bytes)
{
    Loader      *ld = &d->ld;
    ModuleDebug *g  = alloc<ModuleDebug>(d, 1);
    if (!g) {
        return;
    }
    g->offsets = alloc<u32>(d, bytes);
    g->cells   = alloc<u32>(d, bytes);
    g->first   = alloc<i32>(d, (iz)n + 1);
    g->body    = alloc<u32>(d, n);
    g->size    = alloc<u32>(d, n);
    g->start   = alloc<u32>(d, n);
    g->locals  = alloc<DebugLocals>(d, n);
    ld->m->debug = g;
    ld->debug    = g;
}

// Defined function i's DebugLocals, from its valid body at r.
static void debugruns(Decode *d, i32 i, Reader *r)
{
    DebugLocals l    = {};
    i32         n    = (i32)readu32(r);
    Reader      runs = *r;
    for (i32 k = 0; k < n; k++) {
        i32 count = (i32)readu32(r);
        valtype(d, r);
        l.nruns += count > 0;
        l.n     += count;
    }
    l.runs = alloc<LocalRun>(d, l.nruns);
    for (i32 k = 0; l.runs && k<l.nruns;) {
        LocalRun run = {};
        run.n    = (i32)readu32(&runs);
        run.type = valtype(d, &runs);
        if (run.n) {
            l.runs[k++] = run;
        }
    }
    d->ld.debug->locals[i] = l;
}

// The code section: each entry is framed, then its body validated and
// translated in place, while the module is being decoded (§5.1). Once
// the module can't be valid whatever the bodies hold, they are only
// decoded, as the reference decodes them all first: after an unknown
// function type, past what the section holds (so past the bodies the
// function section declares, or after an entry too short to be a body),
// and from the first body that runs past the section's end. Such a body
// can't count toward the scratch bound, which is by bodies cut at the
// section's end.
static void codesection(Decode *d, Reader *r)
{
    Loader        *ld   = &d->ld;
    swashm_Module *m    = ld->m;
    u8            *end  = inputend(d);
    u8            *send = ld->base + d->secend;
    send = send<end ? send : end;
    VecCount       vc   = veccount(d, r, 3);
    u32            n    = vc.n;
    i32            cap  = vc.cap;
    if (r->err->status) {
        return;
    }
    cap = cap<d->ndefined ? cap : d->ndefined;
    m->codes  = alloc<Code>(d, cap);
    d->ncodes = (i32)n;
    if (ld->flags & SWASHM_LOAD_DEBUG) {
        debugbegin(d, cap, send - r->beg);
    }
    if (ld->err.status) {
        return;
    }

    b32 skimonly = d->typeerror;
    for (u32 i = 0; i < n; i++) {
        u8 *sat  = r->beg;
        u32 size = readu32(r);
        if (r->err->status || !charge(d, r, sat, 1)) {
            return;
        } else if (size > (uz)(end - sat)) {
            failat(r, sat, SWASHM_MALFORMED, "length out of bounds");
            return;
        }

        // The body as the reference reads it, up to the module's end
        u8    *b    = r->beg;
        iz     blen = (iz)size<end-b ? (iz)size : end-b;
        i32    func = m->nfuncimports + (i32)i;
        Reader body = {b, b+blen, ld->base, &ld->err};
        skimonly |= (iz)size > send-b;
        if (skimonly || (iz)i>=cap) {
            ld->err.func = (iz)i<d->ndefined ? func : -1;
            skimbody(d, &body);
            if (ld->err.status) {
                return;
            }
            ld->err.func = -1;
            if (blen < (iz)size) {
                failat(r, b, SWASHM_MALFORMED, "section size mismatch");
                return;
            }
            r->beg = b + blen;
            continue;
        } else if (size > SWASHM_MAXBODY) {
            failat(r, sat, SWASHM_LIMIT, "function body too large");
            return;
        }

        byte *pmark = ld->perm->beg;
        byte *smark = ld->scratch->end;
        ld->err.func = func;
        if (ld->debug) {
            ld->debug->body[i]    = (u32)(b - ld->base);
            ld->debug->size[i]    = (u32)blen;
            ld->debug->first[i]   = ld->debug->nprobes;
            ld->debug->first[i+1] = ld->debug->nprobes;
        }
        validfunc(ld, func, &body, m->codes+i);
        if (ld->debug) {
            ld->debug->first[i+1] = ld->debug->nprobes;
        }
        if (ld->debug && !ld->err.status) {
            Reader again = {b, b+blen, ld->base, &ld->err};
            debugruns(d, (i32)i, &again);
        }
        ld->scratch->end = smark;
        if (ld->err.status == SWASHM_INVALID) {
            // Malformed bytes after the INVALID one still come first
            Err    e     = ld->err;
            Reader again = {b, b+blen, ld->base, &ld->err};
            ld->err = {};
            ld->perm->beg = pmark;
            m->codes[i]   = {};
            ld->err.func  = func;
            skimbody(d, &again);
            if (ld->err.status) {
                return;
            }
            if (!d->bodyerr.status) {
                d->bodyerr = e;
            }
        } else if (ld->err.status) {
            return;
        }
        ld->err.func = -1;
        r->beg = b + blen;
    }
}

// The data segments. In Wasm 1.0 the number that starts one is its
// memory's index, as in elemsegment.
static void datasection(Decode *d, Reader *r)
{
    swashm_Module *m  = d->ld.m;
    u8            *at = r->beg;
    VecCount       vc  = veccount(d, r, 2);
    u32            n   = vc.n;
    i32            cap = vc.cap;
    if (r->err->status || overlimit(r, at, n, cap, SWASHM_MAXDATAS,
                                    "too many data segments")) {
        return;
    }
    m->datas    = alloc<DataSeg>(d, cap);
    d->ndatasec = (i32)n;
    DataSeg spare;
    for (u32 i = 0; i<n && !d->ld.err.status; i++) {
        u8      *sat  = r->beg;
        DataSeg *s    = i<(u32)cap ? m->datas+i : &spare;
        u32      flag = readu32(r);
        *s = {};
        if (r->err->status) {
            return;
        } else if (!(d->ld.features & SWASHM_F_POSTMVP)) {
            s->memory = flag;
            flag      = 0;
        } else if (flag > 2) {
            failat(r, sat, SWASHM_MALFORMED, "malformed data segment kind");
            return;
        }

        Pend err = {};
        s->mode = flag==1 ? SEG_PASSIVE : SEG_ACTIVE;
        if (s->mode == SEG_ACTIVE) {
            u8 *mat = s->memory ? sat : r->beg;
            if (flag == 2) {
                s->memory = readu32(r);
            }
            ValType addr = VT_I32;          // the offset's type
            if (!r->err->status && s->memory>=(u32)m->nmems) {
                note(&err, inputoff(d, mat),
                     unknownmsg(MK_MEMORY, s->memory));
            } else if (!r->err->status) {
                addr = memaddr(m, s->memory);
            }
            Const c = constant(d, r, addr, constglobals(d, -1));
            s->offset = c.expr;
            if (c.err.msg) {
                note(&err, c.err.offset, c.err.msg);
            }
        }

        u8 *lat = r->beg;
        u32 len = readu32(r);
        if (r->err->status) {
            return;
        } else if (len > (uz)(r->end - lat)) {
            failat(r, lat, SWASHM_MALFORMED, "length out of bounds");
            return;
        }
        u8 *bytes = readbytes(r, (i32)len);
        if (!bytes || !charge(d, r, sat, 1)) {
            return;
        }
        if (s != &spare) {
            s->bytes = keep(d, bytes, len);
        }
        if (err.msg) {
            note(&d->pend[P_DATA], err.offset, err.msg);
        }
    }
}

// A custom section: a name that must fit, then bytes the module keeps
// with SWASHM_LOAD_CUSTOM. The first "name" section is remembered.
// p is the section's id byte, for the perm bound's count.
static void customsection(Decode *d, Reader *r, u8 *p, u8 *beg, u32 size)
{
    swashm_Module *m    = d->ld.m;
    swashm_Str     name = readname(r);
    if (r->err->status) {
        return;
    }
    iz used = r->beg - beg;
    if (used>(iz)size || (iz)size>inputend(d)-beg) {
        failat(r, inputend(d), SWASHM_MALFORMED,
               "unexpected end of section or function");
        return;
    }
    swashm_Str data = {r->beg, (iz)size - used};
    r->beg = beg + size;

    if (!d->namesec.data && streq(name, cstr("name"))) {
        d->namesec = data;              // data is never null: found
    }
    if (!streq(name, cstr("name"))) {
        d->custombytes += (beg - p) + (iz)size;
    }
    if ((d->ld.flags & SWASHM_LOAD_CUSTOM) && m->ncustoms<d->capcustoms) {
        swashm_Custom *c = m->customs + m->ncustoms++;
        c->name = keep(d, name.data, name.len);
        c->data = keep(d, data.data, data.len);
    }
}

// Value i of a module type: a parameter or result, or a field's storage
// type (M11).
static ValType typevalat(DefType *t, i32 i)
{
    return t->kind==DT_FUNC ? t->vals[i] : t->fields[i].type;
}

// Does field a match field b (M11, the reference's match_fieldtype)? The
// same mutability, a's storage type a subtype of b's, and the reverse
// too for a mutable field. Packed types match only themselves, which
// vtsub's equality gives.
static b32 typefieldmatch(swashm_Module *m, FieldType *a, FieldType *b)
{
    return a->mut==b->mut && vtsub(m, a->type, b->type) &&
           (!a->mut || vtsub(m, b->type, a->type));
}

// Does sub type t match its declared supertype u? Function types match
// with parameters contravariant and results covariant, a struct has at
// least u's fields with a matching prefix, an array a matching element
// (the reference's match_comptype). A work unit per value.
static b32 typematch(Decode *d, DefType *t, DefType *u)
{
    swashm_Module *m = d->ld.m;
    if (t->kind != u->kind) {
        return 0;
    } else if (t->kind != DT_FUNC) {
        if (t->nparams < u->nparams) {
            return 0;
        }
        d->ld.work -= u->nparams;
        for (i32 i = 0; i < u->nparams; i++) {
            if (!typefieldmatch(m, t->fields+i, u->fields+i)) {
                return 0;
            }
        }
        return 1;
    } else if (t->nparams!=u->nparams || t->nresults!=u->nresults) {
        return 0;
    }
    d->ld.work -= t->nparams + t->nresults;
    for (i32 i = 0; i < t->nparams; i++) {
        if (!vtsub(m, u->vals[i], t->vals[i])) {
            return 0;
        }
    }
    for (i32 i = t->nparams; i < t->nparams+t->nresults; i++) {
        if (!vtsub(m, t->vals[i], u->vals[i])) {
            return 0;
        }
    }
    return 1;
}

// The type section's validation under FUNCREFS, once typegroups has
// decoded and canonicalized it, as the reference's check_rectype for
// each group in order: every type the group's types name, supertypes
// first, then values or fields in order, must exist by the group's end
// (check_subtype), then each
// declared supertype must come before its subtype, not be final, and be
// matched by it (check_subtype_sub). The first error is pending in
// P_TYPE, at the section's start, and leaves the bodies only decoded, as
// an unknown function type does.
static void typecheck(Decode *d, u8 *beg)
{
    swashm_Module *m  = d->ld.m;
    Pend          *p  = &d->pend[P_TYPE];
    iz             at = inputoff(d, beg);
    for (i32 g = 0; g<m->ntypes && !p->msg; g += m->types[g].ngroup) {
        i32 end = g + m->types[g].ngroup;
        for (i32 x = g; x<end && !p->msg; x++) {
            DefType *t = m->types + x;
            if (t->super >= end) {
                note(p, at, unknownmsg(MK_TYPE, (u64)t->super));
            }
            for (i32 i = 0; i<t->nparams+t->nresults && !p->msg; i++) {
                ValType v = typevalat(t, i);
                if ((v & 0xff)==VT_CONCRETE && vtindex(v)>=end) {
                    note(p, at, unknownmsg(MK_TYPE, (u64)vtindex(v)));
                }
            }
        }
        for (i32 x = g; x<end && !p->msg; x++) {
            DefType *t = m->types + x;
            i32      y = t->super;
            if (y < 0) {
                // no supertype
            } else if (y >= x) {
                note(p, at, forwardmsg(y));
            } else if (m->types[y].final) {
                note(p, at, submsg(MS_FINAL, x, y));
            } else if (!typematch(d, t, m->types+y)) {
                note(p, at, submsg(MS_MATCH, x, y));
            }
        }
    }
    d->typeerror |= p->msg != 0;
    if (d->ld.work < 0) {
        failat(&d->ld.err, at, SWASHM_LIMIT, "module too complex");
    }
}

// Every section in order, each decoded with a reader running to the
// module's end, then checked against its size.
static void sections(Decode *d)
{
    Loader *ld   = &d->ld;
    u8     *p    = ld->base + 8;
    u8     *end  = inputend(d);
    i32     last = 0;
    while (p<end && !ld->err.status) {
        u32 id = *p;
        if (id > lastsecid(d)) {
            failat(&ld->err, p - ld->base, SWASHM_MALFORMED,
                   "malformed section id");
            return;
        }
        i32 rank = sectionrank(id);
        if (id && rank<=last) {
            failat(&ld->err, p - ld->base, SWASHM_MALFORMED,
                   "unexpected content after last section");
            return;
        }
        if (id) {
            last = rank;
        }
        if (rank > sectionrank(2)) {
            allockinds(d);
        }

        Reader r    = {p+1, end, ld->base, &ld->err};
        u8    *sat  = r.beg;
        u32    size = readu32(&r);
        if (r.err->status || !charge(d, &r, p, 1)) {
            return;
        } else if (size > (uz)(end - sat)) {
            failat(&r, sat, SWASHM_MALFORMED, "length out of bounds");
            return;
        }
        u8 *beg = r.beg;
        d->secend = (beg - ld->base) + size;

        switch (id) {
        case 0:  customsection(d, &r, p, beg, size);   break;
        case 1:  typegroups(ld, &r);               break;
        case 2:  importsection(d, &r, 0);          break;
        case 3:  functionsection(d, &r);           break;
        case 4:  tablesection(d, &r);              break;
        case 5:  memorysection(d, &r);             break;
        case 6:  globalsection(d, &r);             break;
        case 7:  exportsection(d, &r);             break;
        case 8:  startsection(d, &r);              break;
        case 9:  elemsection(d, &r);               break;
        case 10: d->code = beg - ld->base;
                 codesection(d, &r);               break;
        case 11: datasection(d, &r);               break;
        case 12: datacountsection(d, &r);          break;
        case 13: tagsection(d, &r);                break;
        }
        if (ld->err.status) {
            return;
        }
        if (r.beg-beg != (iz)size) {
            failat(&r, beg, SWASHM_MALFORMED, "section size mismatch");
            return;
        }
        if (id==1 && (ld->features & SWASHM_F_FUNCREFS)) {
            typecheck(d, beg);
        } else if (id == 1) {
            swashm_Module *m = ld->m;
            for (i32 i = 0; i < m->ntypes; i++) {
                if (m->types[i].nresults>1 &&
                    !(ld->features & SWASHM_F_POSTMVP)) {
                    note(&d->pend[P_TYPE], inputoff(d, beg),
                         "invalid result arity");
                }
            }
        } else if (id == 2) {
            Reader again = {beg, end, ld->base, &ld->err};
            allockinds(d);
            importsection(d, &again, 1);
        }
        p = beg + size;
    }
}

// The function names of the first name section, for backtraces. Its
// contents never fail a load (custom.wast): parsing just stops.
static void names(Decode *d)
{
    swashm_Module *m = d->ld.m;
    Err            e = {};
    Reader         r = {d->namesec.data, d->namesec.data + d->namesec.len,
                        d->ld.base, &e};
    while (r.beg<r.end && !e.status) {
        u32    id   = readbyte(&r);
        u32    size = readu32(&r);
        Reader sub  = readsub(&r, size);
        if (e.status) {
            return;
        } else if (id != 1) {
            continue;
        }
        u8 *at = sub.beg;
        u32 n  = readu32(&sub);
        if (e.status || n>(uz)(sub.end - at) || !m->nfuncs) {
            return;
        }
        m->funcnames = alloc<swashm_Str>(d, m->nfuncs);
        for (u32 i = 0; i<n && m->funcnames; i++) {
            u32        x    = readu32(&sub);
            swashm_Str name = readname(&sub);
            if (e.status || d->ld.err.status) {
                return;
            } else if (x < (u32)m->nfuncs) {
                m->funcnames[x] = keep(d, name.data, name.len);
            }
        }
        return;
    }
}

// The magic and version, raw bytes (BV §1.6).
static void header(Decode *d)
{
    static u8 const magic[4]   = {0x00, 0x61, 0x73, 0x6d};
    static u8 const version[4] = {0x01, 0x00, 0x00, 0x00};
    Reader r = {d->ld.base, inputend(d), d->ld.base, &d->ld.err};
    u8    *p = readbytes(&r, 4);
    if (p && !streq(swashm_Str{p, 4}, swashm_Str{(u8 *)magic, 4})) {
        failat(&r, p, SWASHM_MALFORMED, "magic header not detected");
    }
    p = readbytes(&r, 4);
    if (p && !streq(swashm_Str{p, 4}, swashm_Str{(u8 *)version, 4})) {
        failat(&r, p, SWASHM_MALFORMED, "unknown binary version");
    }
}

// The reference's checks after the last section (BV §1.8, §1.9).
static void endchecks(Decode *d)
{
    Err *err = &d->ld.err;
    if (d->ndefined != d->ncodes) {
        failat(err, d->ld.len, SWASHM_MALFORMED,
               "function and code section have inconsistent lengths");
    } else if (d->hasdatacount && d->datacount!=(u32)d->ndatasec) {
        failat(err, d->ld.len, SWASHM_MALFORMED,
               "data count and data section have inconsistent lengths");
    }
    swashm_Module *m = d->ld.m;
    if (!d->hasdatacount) {
        m->ndatas = d->ndatasec;
    }
    if (m->ntables>1 && !(d->ld.features & SWASHM_F_POSTMVP)) {
        note(&d->pend[P_TABCOUNT], 0, "multiple tables are not allowed (yet)");
    }
    if (m->nmems>1 && !(d->ld.features & SWASHM_F_MULTIMEMORY)) {
        note(&d->pend[P_MEMCOUNT], 0,
             "multiple memories are not allowed (yet)");
    }
}

// The first error by the reference's order (see the top); under
// FUNCREFS by 3.0's check_module: types, imports, functions, memories,
// tables, globals, data, elements, then the bodies and the rest.
static Err verdict(Decode *d)
{
    if (d->ld.err.status) {
        return d->ld.err;
    }
    static u8 const v2[P_COUNT] = {
        P_IMPORT, P_TAG, P_FUNC, P_TYPE, P_GLOBAL, P_TABLE, P_MEMORY,
        P_ELEM, P_DATA, P_START, P_EXPORT, P_TABCOUNT, P_MEMCOUNT,
    };
    static u8 const v3[P_COUNT] = {
        P_TYPE, P_IMPORT, P_TAG, P_FUNC, P_MEMORY, P_TABLE, P_GLOBAL,
        P_DATA, P_ELEM, P_START, P_EXPORT, P_TABCOUNT, P_MEMCOUNT,
    };
    u8 const *order = d->ld.features&SWASHM_F_FUNCREFS ? v3 : v2;
    Err e = {};
    e.status = SWASHM_INVALID;
    e.func   = -1;
    for (i32 i = 0; i < P_COUNT; i++) {
        i32 k = order[i];
        if (k==P_EARLY && d->bodyerr.status) {
            return d->bodyerr;
        }
        if (d->pend[k].msg) {
            e.offset  = d->pend[k].offset;
            e.message = msgstr(d->pend[k].msg);
            return e;
        }
    }
    return Err{};
}

// Feature dependencies (§5.6), within what is implemented: 2.0, tail
// calls and extended constants (M6), multi-memory and memory64 (M7),
// relaxed SIMD (M8), typed function references (M9), exceptions (M10)
// and GC (M11), which bring typed function references.
static u32 features(u32 f)
{
    u32 implemented = SWASHM_F_V2 | SWASHM_F_TAILCALL | SWASHM_F_EXTCONST |
                      SWASHM_F_MULTIMEMORY | SWASHM_F_MEMORY64 |
                      SWASHM_F_RELAXEDSIMD | SWASHM_F_FUNCREFS |
                      SWASHM_F_EXCEPTIONS | SWASHM_F_GC;
    if (!f) {
        return implemented;
    }
    f |= SWASHM_F_MVP;
    if (f & SWASHM_F_RELAXEDSIMD) {
        f |= SWASHM_F_SIMD;
    }
    if (f & SWASHM_F_GC) {
        f |= SWASHM_F_FUNCREFS;
    }
    if (f & SWASHM_F_EXCEPTIONS) {
        f |= SWASHM_F_FUNCREFS;
    }
    if (f & (SWASHM_F_FUNCREFS | SWASHM_F_EXCEPTIONS)) {
        f |= SWASHM_F_POSTMVP;
    }
    return f & implemented;
}

// The debug module's own copy of its input, unless borrowed (M14), and
// its code section's offset (M16; none is offset 0, the header's).
static void debugfinish(swashm_Module *m, Arena *perm, swashm_Str wasm,
                        iz code, Err *e)
{
    ModuleDebug *g = m->debug;
    g->bytes = wasm.data;
    g->len   = wasm.len;
    g->code  = code ? code : -1;
    if (!(m->flags & SWASHM_LOAD_BORROW) && wasm.len) {
        g->bytes = (u8 *)makebytes(perm, wasm.len, 1);
        if (!g->bytes) {
            fail(e, SWASHM_OOM, "out of memory");
            return;
        }
        xcpy(g->bytes, wasm.data, wasm.len);
    }
}

// codeat's index: the defined functions' IR in blocks of a power of two
// bytes, the smallest that makes no more blocks than functions. Few
// functions don't need one. 0 on OOM.
static b32 codeindex(swashm_Module *m, Arena *perm)
{
    i32 n = m->nfuncs - m->nfuncimports;
    if (n < 8) {
        return 1;
    }
    uptr first = (uptr)m->codes[0].ir;
    uptr span  = (uptr)m->codes[n-1].ir - first;
    i32  shift = 0;
    for (; span>>shift >= (uptr)n; shift++) {}
    iz   blocks = (iz)(span>>shift) + 1;
    u32 *idx    = make<u32>(perm, blocks+1);
    if (!idx) {
        return 0;
    }
    i32 k = 0;
    for (iz b = 0; b <= blocks; b++) {
        for (; k<n && (uptr)m->codes[k].ir-first<=(uptr)b<<shift; k++) {}
        idx[b] = (u32)k;
    }
    m->codeidx   = idx;
    m->codeshift = shift;
    return 1;
}

static swashm_Load loadmodule(Arena *perm, Arena scratch, swashm_Str wasm,
                              swashm_LoadConfig conf)
{
    Arena   saved = *perm;
    Decode  d     = {};
    Loader *ld    = &d.ld;
    ld->perm      = perm;
    ld->scratch   = scratch.beg<scratch.end ? &scratch : perm;
    ld->err.func  = -1;
    ld->base      = wasm.data;
    ld->len       = wasm.len;
    ld->work      = 16*(i64)wasm.len + (1<<20);
    ld->features  = features(conf.features);
    ld->flags     = conf.flags;
    ld->datacount = -1;
    #ifdef SWASHM_TEST
    ld->plain     = testhooks.plain;
    #endif
    ld->plain    |= (conf.flags & SWASHM_LOAD_DEBUG) != 0;
    i64          budget = ld->work;
    void *const *labels = 0;
    run(0, &labels);
    ld->labels = labels;

    if (wasm.len > SWASHM_MAXMODULE) {
        fail(&ld->err, SWASHM_LIMIT, "module too large");
    } else {
        header(&d);
    }
    swashm_Module *m = 0;
    if (!ld->err.status) {
        m = make<swashm_Module>(perm);
        if (!m) {
            fail(&ld->err, SWASHM_OOM, "out of memory");
        }
    }
    if (!ld->err.status) {
        ld->m       = m;
        m->features = ld->features;
        m->flags    = ld->flags;
        m->start    = -1;
        skim(&d);
        if (ld->flags & SWASHM_LOAD_CUSTOM) {
            m->customs = alloc<swashm_Custom>(&d, d.capcustoms);
        }
        sections(&d);
    }
    if (!ld->err.status) {
        allockinds(&d);
        endchecks(&d);
    }
    if (!ld->err.status && (ld->flags & SWASHM_LOAD_DEBUG) && !m->debug) {
        debugbegin(&d, 0, 0);       // M14: no code section, no sites
    }

    Err e = verdict(&d);
    if (!e.status && (ld->flags & SWASHM_LOAD_NAMES) && d.namesec.data) {
        names(&d);
        e = ld->err;
    }
    if (!e.status && fpcontracts()) {
        fail(&e, SWASHM_LIMIT,
             "floating-point contraction is enabled: "
             "build with -ffp-contract=off");
    }
    if (!e.status && m->debug) {
        debugfinish(m, perm, wasm, d.code, &e);
    }
    if (!e.status && !codeindex(m, perm)) {
        fail(&e, SWASHM_OOM, "out of memory");
    }
    if (!e.status) {
        for (i32 i = 0; i < d.ndefined; i++) {
            linkcode(m, m->codes+i, ld->labels, ld->plain);
        }
        #ifdef SWASHM_TEST
        iz perbyte = m->debug ? SWASHM_LOAD_PERM_PER_BYTE_DEBUG
                              : SWASHM_LOAD_PERM_PER_BYTE;
        iz custom  = d.custombytes;
        affirm(perm->beg - (byte *)m <= perbyte*(wasm.len - custom) +
               SWASHM_LOAD_PERM_PER_CUSTOM_BYTE*custom +
               SWASHM_LOAD_PERM_FIXED);
        #endif
    }

    #ifdef SWASHM_TEST
    testwork.used   = budget - ld->work;
    testwork.budget = budget;
    #endif
    (void)budget;

    swashm_Load r = {};
    r.func = -1;
    if (e.status) {
        *perm     = saved;
        r.status  = e.status;
        r.func    = e.func;
        r.offset  = e.offset;
        r.message = e.message;
    } else {
        perm->end = saved.end;
        m->magic  = M_MODULE;
        r.module  = m;
    }
    return r;
}
