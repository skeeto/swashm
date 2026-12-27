// defs.cpp: internal structs, tables and cross-file prototypes
//
// The frozen interface between the files, and so between the agents that
// own them (§12.1): every struct of §4-§7 and §11.7, the tables generated
// from the X-lists, and a prototype for every function one file calls in
// another. Changes go through the lead. Public object types are defined
// under their public names (swashm_Module); internal ones have short
// names. Fields marked 3.0 are reserved until their milestone.
//
// Cross-file functions are declared [[maybe_unused]]: stubs and partial
// implementations come and go between milestones, and a declared
// function never trips -Wunused-function.
//
// This is free and unencumbered software released into the public domain.

struct Catch;
struct Clause;
struct Code;
struct Ctl;
struct Loader;
struct RefMap;
struct RefNode;
struct Vstate;                  // the validator's own state, in valid.cpp
struct Xlat;
struct Xstate;                  // the translator's own state, in xlat.cpp


// Value types (§4.1)

// A value type as the module states it. The low byte is the binary
// code, so numeric types are small constants.
//   bits 0-7    code: 0x7f i32 ... 0x7b v128; abstract heap types
//               0x69-0x74; VT_CONCRETE; VT_BOT, the validator's unknown
//   bit 8       VT_NULLABLE, for references
//   bits 12-31  module type index when VT_CONCRETE (20 bits hold the
//               1,000,000-type limit)
typedef u32 ValType;

enum : u32 {
    VT_BOT       = 0x00,
    VT_CONCRETE  = 0x01,
    VT_I32       = 0x7f,  VT_I64 = 0x7e,  VT_F32 = 0x7d,  VT_F64 = 0x7c,
    VT_V128      = 0x7b,
    HT_FUNC      = 0x70,  HT_EXTERN   = 0x6f,  HT_EXN      = 0x69,
    HT_NOFUNC    = 0x73,  HT_NOEXTERN = 0x72,  HT_NOEXN    = 0x74,
    HT_ANY       = 0x6e,  HT_EQ       = 0x6d,  HT_I31      = 0x6c,
    HT_STRUCT    = 0x6b,  HT_ARRAY    = 0x6a,  HT_NONE     = 0x71,
    VT_NULLABLE  = 1u<<8,
    VT_FUNCREF   = HT_FUNC   | VT_NULLABLE,
    VT_EXTERNREF = HT_EXTERN | VT_NULLABLE,
    VT_EXNREF    = HT_EXN    | VT_NULLABLE,
    VT_INDEX     = 12,          // shift of a concrete type's index
};

// Slots a value takes: two for a v128, one for everything else.
[[maybe_unused]] static i32 vtwidth(ValType t)
{
    return (t & 0xff) == VT_V128 ? 2 : 1;
}

// A reference type, abstract or concrete, nullable or not.
[[maybe_unused]] static b32 vtisref(ValType t)
{
    u32 code = t & 0xff;
    return code==VT_CONCRETE || (code>=HT_EXN && code<=HT_NOEXN);
}

// The module type index of a concrete reference type.
[[maybe_unused]] static i32 vtindex(ValType t)
{
    return (i32)(t >> VT_INDEX);
}

// Typed function references (M9, §11.6). VT_MAXINDEX is the largest
// index a ValType holds: a decoder clamps a larger one to it, which is
// "unknown type" wherever it is checked, since no module has that many
// types, and the messages name no index past 9 (valid.cpp, module.cpp).
enum : u32 { VT_MAXINDEX = (1u<<(32 - VT_INDEX)) - 1 };
static_assert(SWASHM_MAXTYPES < VT_MAXINDEX, "type indexes fit a ValType");

// (ref $index), or (ref null $index) when nullable. ref.func's type,
// call_ref's operand and a concrete heap type's ValType.
[[maybe_unused]] static ValType vtref(u32 index, b32 nullable)
{
    index = index<VT_MAXINDEX ? index : (u32)VT_MAXINDEX;
    return VT_CONCRETE | index<<VT_INDEX | (nullable ? (u32)VT_NULLABLE : 0);
}

// Does a local of type t start out valid, as zero bits? A number, a
// vector or a nullable reference does; a non-nullable reference must be
// set before it is read (local_init, Ctl.inits).
[[maybe_unused]] static b32 vtdefaultable(ValType t)
{
    return !vtisref(t) || (t & VT_NULLABLE);
}

// Is a value of type t traced (M10, §11.7): an exnref or (ref exn),
// whose word is an exception heap handle the collector must see? Only
// the exn hierarchy is: noexn holds nothing but null. For the
// translator's traced locals and temps (Code.reflocals, refnodes), the
// verifier, and with cvtraced the collector (payloads by tag type) and
// the store's traced globals and tables (exnroot).
[[maybe_unused]] static b32 vttraced(ValType t)
{
    return (t & 0xff) == HT_EXN;
}

// GC (M11, §11.8). A field's storage type is a ValType or a packed
// type, its binary code (ST_I8, ST_I16). Its storage kind says how many
// bytes the field takes in an object and how the collectors see it:
// numbers (i32 and f32 GK_I32, i64 and f64 GK_I64), any-hierarchy words
// (GK_ANY: 4 bytes, traced), extern-hierarchy words (GK_EXTERN: 8
// bytes, traced, any 3.0 externref word or an externalized any word),
// funcrefs (GK_FUNC: 8 bytes, never traced: functions live as long as
// the store) and exnref handles (GK_EXN: 8 bytes, the exception heap's,
// cross-traced). Fields are packed in order, each at its size's
// alignment (GC_GRAIN at most), from GC_HEADER: prefix-stable, so a
// declared subtype's prefix lies at its supertype's offsets.
enum : u32 { ST_I8 = 0x78, ST_I16 = 0x77 };

enum : u8 {
    GK_I8, GK_I16, GK_I32, GK_I64, GK_V128, GK_ANY, GK_EXTERN, GK_FUNC,
    GK_EXN,
};

[[maybe_unused]] static constexpr u8 gksizes[] = {1, 2, 4, 8, 16, 4, 8, 8, 8};

// Abstract cast classes (§11.8): REFTEST's and REFCAST's ri.i,
// BRONCAST's r.b. CK_TOP passes any non-null word of the operand's
// hierarchy (any, func, extern, exn), CK_BOTTOM none (none, nofunc,
// noextern, noexn); CK_NULL, or'ed in, passes null too.
enum : u32 {
    CK_TOP, CK_BOTTOM, CK_EQ, CK_I31, CK_STRUCT, CK_ARRAY,
    CK_NULL = 1u<<8,
};


// Cells and IR ops (§6.1, §6.2)

union Cell {                    // 8 bytes on every host
    void *h;                    // linked: the handler's label address
    u64   op;                   // unlinked: the IR op number
    struct { u16 d, a, b, c; } r;           // slots; d is the destination
    struct { u16 d, a; i32 i; } ri;         // two slots and an imm32
    struct { i32 disp; u16 x, cost; } br;   // target: this cell + disp
    struct { u32 lo, hi; } w;               // indexes, counts, wide costs
    u64   k;                    // a 64-bit immediate, f32/f64 bits included
    void *p;                    // a pointer after linking, e.g. Code *
};
static_assert(sizeof(Cell) == 8);

// Cell 0 of an instruction is its handler: an op number until linking,
// then a label address. On 32-bit hosts a pointer fills the cell's first
// four bytes and is read and written only through h and p; once a cell
// holds a pointer, op and k are never read from it.

enum IrOp : i32 {
    #define IR(name, ...) IR_##name,
    #include "irops.inc"
    #undef IR
    IR_COUNT,
    IR_NONE   = -1,             // wasmops rows: no IR op, or the hook picks
    IR_RETYPE = -2,             // wasmops rows: a reinterpretation, no IR
};

// The first GC op (irops_gc.inc, M11): every op from it on is GC's.
// verify() (vfgc) and fuzz/slowverify.cpp (slowgc) accept them only in
// a GC module (I13).
enum : i32 { IR_GCFIRST = IR_STRUCTNEW };

// IR formats (§6.1, extended). cells counts cell 0; BRTAB is 3 fixed
// cells, then cell 2's w.lo + 1 branch cells. branch is the first branch
// cell, 0 for none. roles says what cell 1's r.d, r.a, r.b and r.c hold,
// which is what the verifier checks:
//   .  nothing a slot check applies to (unused, or overlaid by ri.i/w)
//   v  a value slot: the op's WIDTH slots from it lie in the frame
//   s  a scalar slot: one slot in the frame
//   d  the first slot of a span whose length is the n field
//   n  a span length
//   b  a call base: base + max(P, R) lies in the frame, where P and R
//      are the callee's parameter and result slots, from its type: for
//      CALL m->types[m->functypes[m->nfuncimports + code index]], since
//      a forward callee's Code is not filled in yet; for CALLX the
//      function's type; for CALLI cell 2's type
//   c  a cost, u16
//   i  an imm16, sign-extended to the compared width, for unsigned
//      relations too; in DABI and DASI a shift or rotate count, which
//      the handler masks to the operand width
//   l  a lane index, which the handler masks to the shape's lane count
//   t  a throw base (M10, §11.7): base + P lies in the frame, P being
//      the parameter slots of the tag's type, m->types[m->tagtypes[X1]]
// A field an op doesn't use holds 0, which passes any of these checks,
// since every frame has at least 4 slots (§6.7): DATADROP's ri.d and
// ri.a, MEMSIZE's ri.a, BRZ's r.b, BULK's r.d for ops that produce
// nothing, a lane store's r.d. Each BRTAB branch cell's x is a 'd' span
// of r.c slots, checked like r.b's. Immediates beyond cell 1 are listed
// per format. Index immediates (X1, X2) are bounded by the module's
// count of the kind the op's flags name. X1 is ri.i, or cell 2's w.lo,
// or in MEMX and LANEMEMX cell 3's w.lo; X2 is cell 2's w.hi.
//
// MEMX and LANEMEMX (M7, §6.8, §11.4) are the accesses that don't take
// the 2.0 fast path: any memory but memory 0 with i32 addresses. Cell 2
// is the offset, any u64 (below 2^32 for an i32 memory, by validation),
// and cell 3's w.lo the memory index; cell 3's w.hi is 0. The address
// slot r.a is read as u64 for an i64 memory and as (u32) for an i32 one,
// the memory object's SWASHM_ADDR64 saying which (import matching makes
// it the validator's type). The effective address is formed with
// __builtin_add_overflow and checked against the memory's size, from
// inst->mems[k] on every access, before any pointer is formed.
#define SWASHM_FORMATS                                                      \
    F(N,       1, 0, "....")    /* nothing */                               \
    F(A,       2, 0, ".v..")    /* RET1 */                                  \
    F(D,       2, 0, "b...")    /* ENTER only: r.d = 0, the stub's base */  \
    F(DA,      2, 0, "vv..")                                                \
    F(DAB,     2, 0, "vvv.")                                                \
    F(DABC,    2, 0, "vvvv")                                                \
    F(DAI,     2, 0, "vs..")    /* ri.i imm32: ALU operand, or offset */    \
    F(SAI,     2, 0, "vs..")    /* ri.d the stored value, ri.a address,  */ \
                                /*   ri.i offset */                         \
    F(DI,      2, 0, "v...")    /* ri.i imm32 */                            \
    F(DK,      3, 0, "v...")    /* cell 2: k imm64 */                       \
    F(DAK,     3, 0, "vv..")    /* cell 2: k imm64 */                       \
    F(DV,      4, 0, "v...")    /* cells 2-3: 16 bytes, LE image */         \
    F(DX,      2, 0, "vs..")    /* ri.i index (X1) */                       \
    F(MOVE,    2, 0, "ddn.")    /* r.d dst, r.a src, r.b n */               \
    F(BR,      2, 1, "....")                                                \
    F(BRC,     3, 2, ".ssc")    /* r.a, r.b slots; r.c fall cost */         \
    F(BRCI,    3, 2, ".sic")    /* r.a slot, r.b imm16; r.c fall cost */    \
    F(BRCK,    4, 3, ".s.c")    /* r.a slot, r.c fall cost; cell 2: k   */  \
                                /*   imm64, the compared bits           */  \
    F(BRAI,    4, 3, "vsic")    /* r.d = r.a + cell 2's w.lo, then     */   \
                                /*   compared with the imm16 r.b; r.c  */   \
                                /*   fall cost; cell 2: w.hi 0         */   \
    F(BRAS,    4, 3, "vssc")    /* likewise, compared with slot r.b    */   \
    F(BRM,     3, 2, "ddn.")    /* r.d dst, r.a src, r.b n */               \
    F(BRDA,    3, 2, "vv..")    /* r.d = r.a, then the branch cell */       \
    F(BRCM,    4, 3, "ddns")    /* r.c cond; cell 2: w.lo fall cost */      \
    F(BRTAB,   3, 3, ".sdn")    /* r.a index, r.b src, r.c n; cell 2: */    \
                                /*   w.lo = k; k+1 branch cells, the    */  \
                                /*   last the default, each x its dst   */  \
    F(CALL,    3, 0, "b...")    /* cell 2: w.lo code index (X1), then  */   \
                                /*   p = Code * once linked */              \
    F(CALLX,   2, 0, "b...")    /* ri.i function index (X1) */              \
    F(CALLI,   3, 0, "bs..")    /* r.a index slot; cell 2: w.lo type    */  \
                                /*   (X1), w.hi table (X2) */               \
    F(RETN,    2, 0, ".dn.")    /* r.a src, r.b n */                        \
    F(FUEL,    2, 0, "....")    /* w.lo cost */                             \
    F(BULK,    3, 0, "ssss")    /* r.d result (PRODUCES ops); cell 2:   */  \
                                /*   w.lo (X1), w.hi (X2) */                \
    F(TRAP,    2, 0, "....")    /* w.lo trap code */                        \
    F(PROBE,   2, 0, "....")    /* M14: w.lo site, w.hi operand top */      \
    F(SEL,     2, 0, "vvvs")    /* r.c the i32 condition */                 \
    F(DABI,    2, 0, "vvvi")    /* r.c imm16: a shift or rotate count  */   \
    F(DASI,    3, 0, "vsi.")    /* r.d loaded or stored value, r.a     */   \
                                /*   index, r.b shift count; cell 2:    */  \
                                /*   w.lo offset, w.hi 0                */  \
    F(SPLAT,   2, 0, "vs..")                                                \
    F(TEST,    2, 0, "sv..")    /* an i32 result from a v128 */             \
    F(SHIFT,   2, 0, "vvs.")    /* r.b the i32 count */                     \
    F(LANEGET, 2, 0, "sv.l")                                                \
    F(LANESET, 2, 0, "vvsl")                                                \
    F(SHUF,    4, 0, "vvv.")    /* cells 2-3: 16 lane indexes, masked */    \
    F(LANEMEM, 3, 0, "vsvl")    /* r.d loaded v128, r.a address, r.b   */   \
                                /*   v128 in, r.c lane; cell 2: w.lo    */  \
                                /*   offset, w.hi 0 */                      \
    F(MEMX,    4, 0, "vs..")    /* r.d loaded or stored value, r.a     */   \
                                /*   address; cell 2: k offset; cell 3: */  \
                                /*   w.lo memory (X1), w.hi 0 */            \
    F(LANEMEMX, 4, 0, "vsvl")   /* LANEMEM's cell 1; cells 2-3 as MEMX */ \
    F(THROW,   2, 0, "t...")    /* ri.d the payload's base, ri.i the    */  \
                                /*   tag (X1); M10, §11.7 */                \
    F(NEWS,    3, 0, "b...")    /* r.d the values' base and the result; */  \
                                /*   r.a ARRAYNEWFIXED's element size's */  \
                                /*   log2, else 0; cell 2: w.lo type    */  \
                                /*   (X1), w.hi STRUCTNEW*'s object     */  \
                                /*   bytes or ARRAYNEWFIXED's count     */  \
                                /*   (M11, §11.8: the base span is the  */  \
                                /*   values' slots, irops_gc.inc)       */  \
    F(ANEW,    3, 0, "svs.")    /* r.d result, r.a value or offset, r.b */  \
                                /*   length, r.c the element size's     */  \
                                /*   log2; cell 2: w.lo type (X1),      */  \
                                /*   w.hi segment (X2) or 0 */              \
    F(AX,      2, 0, "vss.")    /* r.d value, r.a array, r.b index */       \
    F(AFILL,   3, 0, "vsss")    /* r.d value, r.a array, r.b i, r.c n;  */  \
                                /*   cell 2: w.lo type (X1), w.hi 0 */      \
    F(ACOPY,   3, 0, "ssss")    /* r.d dst, r.a d, r.b src, r.c s;      */  \
                                /*   cell 2: w.lo dst's type (X1),      */  \
                                /*   w.hi n's slot */                       \
    F(CAST,    3, 0, "vs..")    /* ri.d result, ri.a ref, ri.i type     */  \
                                /*   (X1); cell 2: w.lo the target's    */  \
                                /*   depth | GC_CASTFINAL, w.hi 0 */        \
    F(BRCAST,  4, 3, ".sic")    /* r.a ref, r.b CK_ class, r.c fall     */  \
                                /*   cost; cell 2: w.lo type (X1) or 0, */  \
                                /*   w.hi the target's depth |          */  \
                                /*   GC_CASTFINAL or 0; cell 3 the      */  \
                                /*   branch */

enum IrFormat : u8 {
    #define F(name, ...) FMT_##name,
    SWASHM_FORMATS
    #undef F
    FMT_COUNT
};

struct IrFormatInfo {
    u8   cells;
    u8   branch;
    char roles[5];
};

[[maybe_unused]] static constexpr IrFormatInfo irformats[] = {
    #define F(name, cells, branch, roles) {cells, branch, roles},
    SWASHM_FORMATS
    #undef F
};
static_assert(countof(irformats) == FMT_COUNT);
#undef SWASHM_FORMATS

// Index immediate kinds, for X1 and X2. Each is bounded by the module's
// count, imports included. XK_FTABLE is a table whose declared element
// type, m->tables[i].type, is a function reference type: CALLI follows
// its words unchecked (§4.7), so import matching (§8.2) is in the TCB.
// XK_DATA is bounded by m->ndatas, which module.cpp sets from the data
// count section before the code section, so verify can check bodies.
enum : u8 {
    XK_NONE, XK_FUNC, XK_CODE, XK_TYPE, XK_TABLE, XK_FTABLE, XK_MEM,
    XK_GLOBAL, XK_ELEM, XK_DATA, XK_TAG,
};

// The FLAGS column of irops.inc.
enum : u32 {
    PRODUCES    = 1u<<0,        // writes r.d (ri.d), which retargeting and
                                //   fusion may rewrite (§6.4)
    TRAPS       = 1u<<1,        // may trap. TRAPS, CHARGES and CALLS ops
                                //   get offset map entries (§6.14): every
                                //   trap and stop is at one of them
    CHARGES     = 1u<<2,        // charges fuel: it decides, charges, then
                                //   writes, so a refuel reruns it whole
    BRANCH      = 1u<<3,        // has branch cells
    TERMINATOR  = 1u<<4,        // never falls through
    CALLS       = 1u<<5,        // a call: an offset map entry, and its
                                //   function's entry cost must be >= 1
    STUB        = 1u<<6,        // only in the exec stub, never module code
    ACCPUT      = 1u<<7,        // a width-1 producer that never charges and
                                //   also leaves its result in run()'s acc
    ACCD        = 1u<<8,        // an acc variant (§6.10): reads field d, a,
    ACCA        = 1u<<9,        //   b or c from acc, which the instruction
    ACCB        = 1u<<10,       //   just before (ACCPUT) wrote along with
    ACCC        = 1u<<11,       //   that slot; never a branch target
    LINKED      = 1u<<12,       // only linkcode's pick, never in input IR,
                                //   which verify() rejects (§6.13)
    SUSPENDS    = 1u<<13,       // a debug stop may suspend the exec here
                                //   (PROBE, M16): a pause point, as a
                                //   charge or call is
    PAUSES      = CHARGES|CALLS|SUSPENDS,   // pause points: offset map
                                //   entries, and reference maps (§11.7)
    X1FUNC   = XK_FUNC<<16,   X1CODE   = XK_CODE<<16,   X1TYPE = XK_TYPE<<16,
    X1TABLE  = XK_TABLE<<16,  X1FTABLE = XK_FTABLE<<16, X1MEM  = XK_MEM<<16,
    X1GLOBAL = XK_GLOBAL<<16, X1ELEM   = XK_ELEM<<16,   X1DATA = XK_DATA<<16,
    X1TAG    = XK_TAG<<16,
    X2FUNC   = XK_FUNC<<20,   X2CODE   = XK_CODE<<20,   X2TYPE = XK_TYPE<<20,
    X2TABLE  = XK_TABLE<<20,  X2FTABLE = XK_FTABLE<<20, X2MEM  = XK_MEM<<20,
    X2GLOBAL = XK_GLOBAL<<20, X2ELEM   = XK_ELEM<<20,   X2DATA = XK_DATA<<20,
    X2TAG    = XK_TAG<<20,
};
static_assert(XK_TAG < 16, "index kinds are 4-bit fields");

// The kinds of an op's first index (ri.i, or cell 2's w.lo) and second
// index (cell 2's w.hi), XK_NONE if it has none.
[[maybe_unused]] static i32 irx1(u32 flags)
{
    return flags>>16 & 15;
}

[[maybe_unused]] static i32 irx2(u32 flags)
{
    return flags>>20 & 15;
}

struct IrInfo {
    u8  format;                 // FMT_*
    u8  width;                  // slots per 'v' field: 1, or 2 for v128
    u32 flags;
};

[[maybe_unused]] static constexpr IrInfo irinfo[] = {
    #define IR(name, format, width, flags) {FMT_##format, width, flags},
    #include "irops.inc"
    #undef IR
};
static_assert(countof(irinfo) == IR_COUNT);

// The field an acc variant reads from acc: 0 d, 1 a, 2 b, 3 c, as cell
// 1 orders them, or -1 for any other op.
[[maybe_unused]] static constexpr i32 accfield(u32 flags)
{
    u32 f = flags>>8 & 15;
    return f ? __builtin_ctz(f) : -1;
}

// The acc variants (irops_acc.inc): of each op, the variant reading
// each field from acc, or 0 for none; and of each op, its base, itself
// unless a variant. The translator picks them (§6.10).
struct AccOps {
    i16 var[IR_COUNT][4];
    i16 base[IR_COUNT];
};

static constexpr AccOps mkaccops()
{
    AccOps r = {};
    for (i32 i = 0; i < IR_COUNT; i++) {
        r.base[i] = (i16)i;
    }
    #define ACC(op, f, ...)                                                 \
        r.var[IR_##op][accfield(ACC##f)] = IR_##op##_A##f;                  \
        r.base[IR_##op##_A##f]           = IR_##op;
    #include "irops_acc.inc"
    #include "irops_gcacc.inc"
    #undef ACC
    return r;
}

[[maybe_unused]] static constexpr AccOps accops{mkaccops()};

// Each variant has its base's format and flags, plus its field's flag,
// and its base is width 1 and never charges.
static constexpr b32 accsound()
{
    for (i32 i = 0; i < IR_COUNT; i++) {
        i32     b = accops.base[i];
        IrInfo  v = irinfo[i];
        IrInfo  o = irinfo[b];
        u32     f = v.flags & (ACCD|ACCA|ACCB|ACCC);
        if (b==i ? f!=0 : (v.format!=o.format || v.width!=1 ||
                           v.flags!=(o.flags|f) || (o.flags&CHARGES) ||
                           __builtin_popcount(f)!=1)) {
            return 0;
        }
        if ((v.flags&ACCPUT) && (v.width!=1 || !(v.flags&PRODUCES) ||
                                 (v.flags&CHARGES))) {
            return 0;
        }
    }
    return 1;
}
static_assert(accsound(), "irops_acc.inc disagrees with its bases");

#ifdef SWASHM_TEST
[[maybe_unused]] static char const *const irnames[] = {   // the disassembler's
    #define IR(name, ...) #name,
    #include "irops.inc"
    #undef IR
};
static_assert(countof(irnames) == IR_COUNT);
#endif


// Wasm opcodes (§5.4)

enum : u8 {                     // how an opcode's immediates decode
    IMM_NONE,
    IMM_BLOCKTYPE,              // s33 block type
    IMM_LABEL,                  // label index
    IMM_BRTABLE,                // vec(label) label
    IMM_FUNC,                   // function index
    IMM_TYPE,                   // type index (call_ref, return_call_ref)
    IMM_CALLI,                  // type index, table index
    IMM_SELECTT,                // vec(valtype), exactly one
    IMM_LOCAL, IMM_GLOBAL, IMM_TABLE,
    IMM_MEMARG0, IMM_MEMARG1, IMM_MEMARG2, IMM_MEMARG3, IMM_MEMARG4,
    IMM_MEMIDX,                 // memory.size, memory.grow: 0x00 in 2.0
    IMM_I32, IMM_I64,           // s32, s64 LEB128
    IMM_F32, IMM_F64,           // 4 or 8 raw bytes, LE
    IMM_REFTYPE,                // ref.null's heap type
    IMM_MEMINIT,                // data index, memory (0x00 in 2.0)
    IMM_DATA,                   // data index
    IMM_MEMCOPY,                // memory, memory (0x00 0x00 in 2.0)
    IMM_MEMFILL,                // memory (0x00 in 2.0)
    IMM_TABLEINIT,              // element index, table index
    IMM_ELEM,                   // element index
    IMM_TABLECOPY,              // table index, table index
    IMM_V128,                   // 16 raw bytes
    IMM_SHUFFLE,                // 16 lane bytes, each below 32
    IMM_LANE16, IMM_LANE8, IMM_LANE4, IMM_LANE2,    // a lane byte below N
    IMM_MEMLANE0, IMM_MEMLANE1, IMM_MEMLANE2, IMM_MEMLANE3, // memarg, lane
    IMM_TAG,                    // tag index (throw; M10)
    IMM_TRYTABLE,               // block type, vec(catch) (try_table; M10)
    IMM_FIELD,                  // type index, field index (struct.get; M11)
    IMM_TYPENUM,                // type index, u32 count (array.new_fixed)
    IMM_TYPEDATA,               // type index, data index (array.*_data)
    IMM_TYPEELEM,               // type index, element index (array.*_elem)
    IMM_TYPETYPE,               // type index, type index (array.copy)
    IMM_HEAPTYPE,               // heap type, s33 (ref.test, ref.cast)
    IMM_BRCAST,                 // flags byte (bits 0-1 only), label, heap
                                //   type, heap type (br_on_cast*)
};

enum : u8 {                     // which code validates an opcode (§5.4)
    WC_SIMPLE,                  // fixed SIG: xsimple, or xsimd under 0xFD
    WC_CONST,                   // xconst
    WC_CONTROL,                 // unreachable, block ... return
    WC_CALL,                    // call, call_indirect: xcall
    WC_PARAM,                   // drop, select: xsimple
    WC_LOCAL,                   // xlocal
    WC_GLOBAL,                  // xglobal
    WC_MEMORY,                  // memarg loads and stores: xmem (xsimd under
                                //   0xFD); memory.size and grow: xmisc
    WC_TABLE,                   // table.get ... table.fill: xmisc
    WC_BULK,                    // init, copy, fill, drop: xmisc
    WC_REF,                     // ref.null, ref.is_null, ref.func
    WC_LANE,                    // 0xFD lane immediates: xsimd
    WC_EXN,                     // throw, throw_ref, try_table: validexn
                                //   (valid_exn.cpp, M10)
    WC_GC,                      // 0xFB and ref.eq: validgc (valid_gc.cpp,
};                              //   M11)

struct WasmOp {
    char const *text;           // the mnemonic
    char const *sig;            // "params:results" (wasmops.inc), or ""
    u32         code;           // the opcode after the prefix
    u32         feature;        // SWASHM_F_*
    i16         irop;           // IR_*, IR_NONE or IR_RETYPE
    i16         immop;          // the constant-operand variant, or IR_NONE
    u8          prefix;         // 0, 0xfb, 0xfc or 0xfd
    u8          imm;            // IMM_*
    u8          cls;            // WC_*
};

enum WasmOpIndex : i32 {
    #define WASMOP(name, ...) WOP_##name,
    #include "wasmops.inc"
    #undef WASMOP
    WOP_COUNT
};

[[maybe_unused]] static WasmOp const wasmops[] = {
    #define WASMOP(name, prefix, code, text, imm, sig, feat, irop, immop, cls) \
        {text, sig, code, SWASHM_F_##feat, IR_##irop, IR_##immop,             \
         prefix, IMM_##imm, WC_##cls},
    #include "wasmops.inc"
    #undef WASMOP
};
static_assert(countof(wasmops) == WOP_COUNT);

// The wasmops row of an opcode, or -1 for none. The prefix is 0 for a
// one-byte opcode.
[[maybe_unused]] static i32 wasmoprow(u32 prefix, u32 code)
{
    if (code > 0xffff) {
        return -1;
    }
    switch (prefix<<16 | code) {
    #define WASMOP(name, p, c, ...) case (u32)(p)<<16 | (c): return WOP_##name;
    #include "wasmops.inc"
    #undef WASMOP
    }
    return -1;
}


// Errors and the reader (§5.1, §5.2)

struct Err {                    // a load's first error, sticky
    i32        status;          // SWASHM_OK until the first failure
    i32        func;            // the loader keeps the index of the body
                                //   being validated here, -1 elsewhere; it
                                //   stays as it was at the first failure
    iz         offset;          // byte offset in the input, -1 if none
    swashm_Str message;         // static, worded like the reference's
};

struct Reader {                 // a bounded view of the input
    u8  *beg, *end;
    u8  *base;                  // start of the module, for offsets
    Err *err;                   // sticky: only the first error is kept
};


// Modules and code (§4.2, §4.4, §11.7)

enum : u8 { DT_FUNC, DT_STRUCT, DT_ARRAY };     // STRUCT, ARRAY: GC (M11)

// A struct field or an array's element (M11, §11.8): its storage type
// (a ValType, or ST_I8 or ST_I16), mutability, storage kind (GK_*) and,
// for a struct field, its byte offset in the object, header included
// (an array's element is 0: elements start at GC_ARRAYHEADER). The type
// decoder fills all four.
struct FieldType {
    ValType type;
    u8      mut;
    u8      kind;
    u32     off;
};

struct DefType {                // a type section entry
    u8           kind;
    u8           final;         // every 2.0 type is final
    u8           depth;         // declared supertypes above it, when they
                                //   are in supers (3.0, below)
    i32          group;         // index of its rec group's first type
    i32          ngroup;        // types in that group
    i32          super;         // declared supertype index, -1 if none (3.0)
    i32          canon;         // module-canonical id: equal iff equivalent
    i32          nparams;       // DT_STRUCT: fields; DT_ARRAY: 1
    i32          nresults;      // 0 but for DT_FUNC
    u32          size;          // DT_STRUCT: object bytes, header and
                                //   padding included, a multiple of 8, at
                                //   most GC_MAXSTRUCT; DT_ARRAY: the
                                //   element's bytes (gksizes); else 0
    ValType     *vals;          // params, then results; DT_FUNC only
    swashm_Type *sig;           // the same in the public encoding, concrete
                                //   indexes module-relative: the arrays of
                                //   swashm_modulesig, importinfo, exportinfo
    i32         *supers;        // the display of a declared supertype:
                                //   supers[d] its ancestor at depth d,
                                //   itself at depth, for O(1) subtyping in
                                //   the module (§4.3); 0 for other types
    FieldType   *fields;        // DT_STRUCT, DT_ARRAY: nparams entries
};

struct Limits    { u64 min, max; u32 flags; };      // SWASHM_HASMAX, ADDR64
struct ConstExpr { u8 *beg; i32 len; i32 depth; };  // validated; peak slots
struct Import    { swashm_Str module, name; u8 kind; u32 index; };
                                // kind: SWASHM_EXTERN_*; index: the type
                                //   index (functions, tags), or the entry in
                                //   tables, mems or globals of the module
struct TableDef  { ValType type; Limits lim; ConstExpr init; };
                                // init: len 0 when absent (null elements)
struct GlobalDef { ValType type; b32 mut; ConstExpr init; };
                                // init: len 0 for an imported global
struct Export    { swashm_Str name; u8 kind; u32 index; };  // SWASHM_EXTERN_*

// An element item's form. ITEM_EXPR (M11, GC modules) is any other
// constant expression, exprs[index] of its segment, such as struct.new:
// GC instances evaluate a segment of a traced element type once, at
// instantiation, into rooted words (§11.8), and the others lazily.
enum : u8 { ITEM_NULL, ITEM_FUNC, ITEM_GLOBAL, ITEM_EXPR };
struct ElemItem  { u8 op; u32 index; };             // every 2.0/3.0 item form
enum : u8 { SEG_ACTIVE, SEG_PASSIVE, SEG_DECLARATIVE };
struct ElemSeg   { u8 mode; ValType type; u32 table; ConstExpr offset;
                   i32 count; ElemItem *items; ConstExpr *exprs; };
struct DataSeg   { u8 mode; u32 memory; ConstExpr offset; swashm_Str bytes; };

// Exception handling tables (M10, §11.7's contract). The translator
// (xlat_exn.cpp) builds them in scratch and copies them to perm with the
// offset map; the verifier checks them; unwind and collect (exn.cpp)
// read them. A function without try_table has no catches and clauses,
// and one that never holds a traced temp no refmaps and refnodes.
//
// Catches are in the order their try_tables open, so start never
// decreases, and a parent comes before its children. Ranges nest
// properly: a child lies within its parent, siblings don't overlap, and
// an empty range (a try_table whose body emitted nothing) is allowed.
// The innermost entry holding cell k is found by catchat: the last entry
// with start <= k, then parent links until one has k < end.
struct Catch {                  // 3.0: one try_table, the IR it covers
    i32  start, end;            // cells [start, end)
    i32  parent;                // enclosing try_table's entry, -1 if none
    i32  clause, nclauses;      // its clauses in Code.clauses, in order
};

enum : u8 { CL_CATCH, CL_CATCHREF, CL_CATCHALL, CL_CATCHALLREF };

// A clause's br is a branch cell outside the IR, patched by its label
// like any branch (§6.5, §6.6): disp is the landing's cell index from
// the start of the IR (origin 0, Patch.origin 0), x the label's base
// slot, where the values land, and cost the landing's charge. The
// values: CL_CATCH the tag's parameters from x; CL_CATCHREF those, then
// the handle; CL_CATCHALL none; CL_CATCHALLREF the handle at x. tag is
// 0 for the catch_all kinds.
struct Clause {                 // 3.0
    u8   kind;                  // CL_*
    u32  tag;                   // tag index, for CL_CATCH and CL_CATCHREF
    Cell br;                    // a branch cell outside the IR: disp is the
};                              //   landing's cell index (origin 0), x the
                                //   label's base slot, then the cost

// Reference maps. Traced temps form a persistent stack of RefNodes, each
// a span of n >= 1 slots from slot and the node below it (up, -1 at the
// bottom). A RefMap says that a frame paused at cell holds the traced
// temps of the chain from top (-1: none). Maps are sorted by cell, one
// per cell at most. A Code with refnodes has a map at every pause point:
// the start of each CHARGES or CALLS instruction (a stop, a throw, a host
// call in progress), and each CALLS instruction's return cell, the cell
// after it, where a caller waits (its map includes the call's traced
// results). A Code without refnodes has no maps (but in a GC module,
// below, whose aliases have no nodes), and its frames' traced slots are
// its reflocals alone. Traced locals (params included) are
// scanned at every pause point, whatever the map. refmapat finds the map
// at a cell.
//
// Spans keep the tables within §5.5's perm row: a node per traced push,
// or a slot per traced local, would be O(arity) or O(locals) per input
// byte. So a span may cover untraced slots too: those words are scanned
// conservatively, which, every candidate going through exnget, can only
// keep an object alive longer (§11.7, as a return cell's map does).
// Nodes: the translator extends its newest node until a map names it,
// and a node may be the top of maps at cells it left and came back to,
// when a push replaced it with the same span over the same node.
// Reflocals: one span covers every traced param, then a span per run of
// traced declared locals, ascending and disjoint.
struct RefNode { u16 slot, n; i32 up; };
struct RefMap  { i32 cell; i32 top; };
struct RefSpan { u16 slot, n; };

// GC modules' maps (M11, §11.8): a moving collector rewrites the words
// it is shown, so in a module loaded with SWASHM_F_GC every map is
// exact. The same nodes, maps and spans then hold only traced slots
// (vtgctraced: the exn, any and extern hierarchies' traced types),
// each node and span with a pattern: -1 when every slot of it is
// traced, else the index in m->refbits of the first u32 of a bitmap of
// its n slots, bit k (word k / 32, bit k % 32) set when slot + k is
// traced. A call's results and a function's params take their type's
// pattern (m->typepats), so a node per traced value is never needed.
// What lies between a pattern's traced slots must cost a collection
// nothing, since no fuel pays for it, how it lies being the
// translation's. So a bitmap of more than one word has PAT_FRONT more in
// front of it, a u64 in two halves, low first, whose bit i says that
// word i has a bit set: patnext finds the next traced slot at once. And
// every node and span ends with a traced slot, so has one.
// Each map also counts the traced values on the Wasm operand stack at
// its cell, whatever their representation (a temp, a local's alias, a
// pending constant), and nlocals the function's traced locals, params
// included: root work is counted in these Wasm-level terms (one word
// each), the same in plain and optimized translations (§6.12). The
// arrays parallel refnodes, refmaps and reflocals; Code.gc is 0 in a
// module without GC, whose maps keep M10's conservative meaning.
enum : i32 {
    PAT_FRONT = 2,
    PAT_SLOTS = 64*32,          // a pattern's at most, with a bit in the
};                              //   u64 for each word
static_assert(2*SWASHM_MAXPARAMS<=PAT_SLOTS && 2*SWASHM_MAXRESULTS<=PAT_SLOTS,
              "the words of a signature's pattern have a bit each in front");
struct CodeGc {
    i32 *nodepats;              // per refnodes entry
    i32 *spanpats;              // per reflocals entry
    i32 *mapwasm;               // per refmaps entry: traced Wasm values
    i32  nlocals;               // traced locals, params included
};

// A place in a function's offset map to read on from (§6.14): after the
// pair that ends at byte pos, for cell and module offset at. There is one
// for each MAPSTEP bytes of the map, in order, just in front of it, so
// that a backtrace reads no more than those for a frame.
struct MapMark { i32 pos, cell; u32 at; };
enum : i32 { MAPSTEP = 4096 };

struct Code {                   // one translated function, shared by instances
    Cell    *ir;                // linked IR
    i32      len;               // cells
    u32      cost;              // entry chain cost + zeroing, paid by each call
    u16      pslots, rslots;    // parameter and result slots
    u16      frameslots;        // the whole frame (§6.3), >= zfrom + 4
    u16      zfrom, zcount;     // declared locals to zero at entry
    u32      typeidx, funcidx;
    u8      *offmap;            // delta-LEB (cell, byte offset) pairs at
    i32      noffmap;           //   every TRAPS, CHARGES and CALLS op
    Catch   *catches;   i32 ncatches;   // 3.0 (§11.7): try_table ranges
    Clause  *clauses;   i32 nclauses;
    RefMap  *refmaps;   i32 nrefmaps;   // 3.0 (§11.7): sorted by cell
    RefNode *refnodes;  i32 nrefnodes;  //   traced-temp stacks maps point into
    RefSpan *reflocals; i32 nreflocals; //   traced params and locals, spans
                                        //   ascending, always scanned
    CodeGc  *gc;                        // M11: GC modules only (above)
};

static MapMark *mapmarks(Code *c)       // [noffmap/MAPSTEP]
{
    return (MapMark *)(void *)c->offmap - c->noffmap/MAPSTEP;
}

// A debug module's function's declared locals, for the views: its runs of
// one type but the empty ones, of which a body may have millions, and
// how many locals they are in all.
struct LocalRun { ValType type; i32 n; };
struct DebugLocals {
    LocalRun *runs;
    i32       nruns;
    i32       n;
};

// SWASHM_LOAD_DEBUG (M14): where the probes are. Each live instruction
// has one PROBE, numbered in translation order, so by module offset: its
// site. A function's sites are first[i] up to first[i+1], i the defined
// function's index, and its body is bytes[body[i], body[i]+size[i]), from
// its locals to its end, its first instruction at start[i]. bytes is the
// whole input, borrowed under SWASHM_LOAD_BORROW, else a copy; code the
// code section's payload offset, its entries' count first, or -1 (M16).
struct ModuleDebug {
    i32  nprobes;
    u32 *offsets;               // per site: its instruction's byte offset
    u32 *cells;                 // per site: its PROBE's cell in its Code
    i32 *first;                 // [ndefined+1]
    u32 *body, *size, *start;   // [ndefined]
    DebugLocals *locals;        // [ndefined]
    u8  *bytes;
    iz   len;
    iz   code;
};

struct ModuleObj {
    u32         magic;          // M_MODULE
    u32         features;       // normalized SWASHM_F_* mask
    u32         flags;          // SWASHM_LOAD_*
    i32         ntypes;     DefType   *types;
    i32         nimports;   Import    *imports;
    i32         nfuncs,     nfuncimports;     u32       *functypes;
    Code       *codes;                        // [nfuncs - nfuncimports]
    u32        *codeidx;    i32 codeshift;    // codeat's index of codes by
                                               //   blocks of their IR, or 0
    i32         ntables,    ntableimports;    TableDef  *tables;
    i32         nmems,      nmemimports;      Limits    *mems;
    i32         nglobals,   nglobalimports;   GlobalDef *globals;
    i32         ntags,      ntagimports;      u32       *tagtypes;
    i32         nexports;   Export    *exports;    // module order
    i32        *byname;                            // export indexes by name
    i32         nelems;     ElemSeg   *elems;
    i32         ndatas;     DataSeg   *datas;     // ndatas: from the data
                                                   //   count section, set
                                                   //   before the code
    i32         start;                             // -1 if none
    i32         constdepth;                        // peak slots, any ConstExpr
    swashm_Str *funcnames;                         // SWASHM_LOAD_NAMES
    i32         ncustoms;   swashm_Custom *customs;
    u32        *refbits;    i32 nrefbits;         // M11, GC modules only
    i32        *typepats;                         //   (§11.8): CodeGc's
                                                   //   patterns; per type,
                                                   //   its params' and its
                                                   //   results' (2i, 2i+1),
                                                   //   -1 none traced
    b32         gcrecords;                         // M11: a struct or array
                                                   //   type: instantiation
                                                   //   makes the cage, and
                                                   //   the verifier admits
                                                   //   struct field ops
    ModuleDebug *debug;                            // M14: or 0
    b32         gcops;                             // M11: a GC instruction
                                                   //   (0xfb prefix), in
                                                   //   code or a constant
                                                   //   expression
    u64         typekey[2];                        // a hash of the types, for
                                                   //   a store's TypeMap
    u64         mostpages,  mostelems;             // the largest initial size
                                                   //   of its own memories,
                                                   //   tables (instancefits)
};

// Is m translated for GC (M11, §11.8): exact maps, traced extern and
// any hierarchies? Exactly the modules loaded with SWASHM_F_GC.
[[maybe_unused]] static b32 gcmodule(ModuleObj *m)
{
    return !!(m->features & SWASHM_F_GC);
}

// swashm.h's opaque structs are global, so each completes the header's
// struct around a layout in the namespace (§1.3).
}   // namespace swashm_internal
struct swashm_Module : swashm_internal::ModuleObj {};
namespace swashm_internal {

// The Code whose IR holds ip, or 0 (the exec stub, or no module). Each
// body's IR is built at perm->beg in turn, so codes[i].ir increases with
// i (§6.14). For offsets and backtraces, and run()'s SWASHM_TEST checks,
// and once per frame of a throw or a collection, for which codeindex
// (module.cpp) cut the IR into about as many blocks of 1 << codeshift
// bytes as there are functions: codeidx[b] is how many codes start by
// the start of block b, so those that start by ip are at least that
// many, and at most codeidx[b+1].
[[maybe_unused]] static Code *codeat(swashm_Module *m, Cell *ip)
{
    if (!m) {
        return 0;
    }
    i32 lo = 0;
    i32 hi = m->nfuncs - m->nfuncimports;
    if (m->codeidx) {
        uptr first = (uptr)m->codes[0].ir;
        uptr last  = (uptr)m->codes[hi-1].ir;
        if ((uptr)ip < first) {
            return 0;
        } else if ((uptr)ip < last) {
            uptr b = ((uptr)ip - first) >> m->codeshift;
            lo = (i32)m->codeidx[b];
            hi = (i32)m->codeidx[b+1];
        } else {
            lo = hi;
        }
    }
    while (lo < hi) {                       // the first code past ip
        i32 mid = lo + (hi - lo)/2;
        if ((uptr)m->codes[mid].ir <= (uptr)ip) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    if (!lo) {
        return 0;
    }
    Code *c = m->codes + lo - 1;
    uptr off = (uptr)ip - (uptr)c->ir;
    return off < (uptr)c->len*sizeof(Cell) ? c : 0;
}


// Address types and the M7 forms (§11.4)

// The address type, VT_I32 or VT_I64, of memory k or table k of m,
// imports included: the module reads SWASHM_ADDR64 into Limits.flags,
// and import matching (§8.2) requires equal address types, so a runtime
// object's flags agree with it. For the validator (operand and result
// types, data and element segment offsets), the translator and
// instantiation. k must be in range.
[[maybe_unused]] static ValType memaddr(swashm_Module *m, u32 k)
{
    return m->mems[k].flags&SWASHM_ADDR64 ? VT_I64 : VT_I32;
}

[[maybe_unused]] static ValType tableaddr(swashm_Module *m, u32 k)
{
    return m->tables[k].lim.flags&SWASHM_ADDR64 ? VT_I64 : VT_I32;
}

// The MEMX or LANEMEMX form (the M suffix) of a 2.0 DAI, SAI or LANEMEM
// memory access op as the wasmops rows name it, or IR_NONE for any
// other op, fused and acc forms included: those exist only for the
// fast path.
[[maybe_unused]] static constexpr i32 irmemx(i32 irop)
{
    switch (irop) {
    #define M(op) case IR_##op: return IR_##op##M;
    M(I32LOAD)        M(I64LOAD)        M(I32LOAD8S)      M(I32LOAD8U)
    M(I32LOAD16S)     M(I32LOAD16U)     M(I64LOAD8S)      M(I64LOAD16S)
    M(I64LOAD32S)     M(I32STORE)       M(I64STORE)       M(I32STORE8)
    M(I32STORE16)     M(V128LOAD)       M(V128LOAD8X8S)   M(V128LOAD8X8U)
    M(V128LOAD16X4S)  M(V128LOAD16X4U)  M(V128LOAD32X2S)  M(V128LOAD32X2U)
    M(V128LOAD8SPLAT) M(V128LOAD16SPLAT) M(V128LOAD32SPLAT)
    M(V128LOAD64SPLAT) M(V128LOAD32ZERO) M(V128LOAD64ZERO) M(V128STORE)
    M(V128LOAD8LANE)  M(V128LOAD16LANE) M(V128LOAD32LANE) M(V128LOAD64LANE)
    M(V128STORE8LANE) M(V128STORE16LANE) M(V128STORE32LANE)
    M(V128STORE64LANE)
    #undef M
    }
    return IR_NONE;
}

// Each M form has its base's width and flags, but for ACCPUT, plus
// X1MEM, and MEMX for DAI and SAI, LANEMEMX for LANEMEM.
static constexpr b32 irmemxsound()
{
    for (i32 i = 0; i < IR_COUNT; i++) {
        i32 x = irmemx(i);
        if (x == IR_NONE) {
            continue;
        }
        IrInfo b = irinfo[i];
        IrInfo v = irinfo[x];
        u8     f = b.format==FMT_LANEMEM ? FMT_LANEMEMX : FMT_MEMX;
        if ((b.format!=FMT_DAI && b.format!=FMT_SAI &&
             b.format!=FMT_LANEMEM) || v.format!=f || v.width!=b.width ||
            v.flags!=((b.flags & ~ACCPUT) | X1MEM)) {
            return 0;
        }
    }
    return 1;
}
static_assert(irmemxsound(), "irops_mem.inc's M rows disagree with irmemx");

// The op the translator emits for irop, a memory, table or indirect
// call op as the hooks receive it, given the hook's index arguments:
//   xmem, xsimd     a the memory
//   xmisc           a and b as they are passed (memory.init: data,
//                     memory; memory.copy and table.copy: dst, src;
//                     table.init: elem, table; the rest: the index, 0)
//   xcall           IR_CALLI for call_indirect, IR_TCALLI for
//                     return_call_indirect, a the table
// Memory 0 with i32 addresses keeps the 2.0 ops on run()'s registers;
// any other memory takes the M form (memory.copy: unless both are
// memory 0 with i32 addresses). MEMSIZE serves memory 0 of either type.
// A table with i64 addresses takes the 64 form (table.copy: if either
// is); TABLESIZE serves both, its size zero-extended being the i64
// result too. Any other op comes back unchanged. Indexes must be in
// range.
[[maybe_unused]] static i32 irpick(swashm_Module *m, i32 irop, u32 a, u32 b)
{
    b32 fast = !a && m->nmems && memaddr(m, 0)==VT_I32;
    switch (irop) {
    case IR_MEMSIZE:    return a ? IR_MEMSIZEM : irop;
    case IR_MEMGROW:    return fast ? irop : IR_MEMGROWM;
    case IR_MEMFILL:    return fast ? irop : IR_MEMFILLM;
    case IR_MEMCOPY:    return fast && !b ? irop : IR_MEMCOPYM;
    case IR_MEMINIT:    return !b && memaddr(m, 0)==VT_I32 ? irop
                                                           : IR_MEMINITM;
    case IR_TABLEGET:   return tableaddr(m, a)==VT_I64 ? IR_TABLEGET64  : irop;
    case IR_TABLESET:   return tableaddr(m, a)==VT_I64 ? IR_TABLESET64  : irop;
    case IR_TABLEGROW:  return tableaddr(m, a)==VT_I64 ? IR_TABLEGROW64 : irop;
    case IR_TABLEFILL:  return tableaddr(m, a)==VT_I64 ? IR_TABLEFILL64 : irop;
    case IR_TABLEINIT:  return tableaddr(m, b)==VT_I64 ? IR_TABLEINIT64 : irop;
    case IR_TABLECOPY:  return (tableaddr(m, a)==VT_I64 ||
                                tableaddr(m, b)==VT_I64) ? IR_TABLECOPY64
                                                         : irop;
    case IR_CALLI:      return tableaddr(m, a)==VT_I64 ? IR_CALLI64  : irop;
    case IR_TCALLI:     return tableaddr(m, a)==VT_I64 ? IR_TCALLI64 : irop;
    }
    i32 x = irmemx(irop);
    return x==IR_NONE || fast ? irop : x;
}


// Stores, execs and runtime objects (§4.3, §4.5, §4.6, §11.7)

enum : u32 {                    // object magic: "s" and three letters, LE
    M_MODULE   = 0x444f4d73,    // "sMOD"
    M_STORE    = 0x4f545373,    // "sSTO"
    M_EXEC     = 0x45584573,    // "sEXE"
    M_INSTANCE = 0x534e4973,    // "sINS"
    M_FUNC     = 0x4e554673,    // "sFUN"
    M_TABLE    = 0x42415473,    // "sTAB"
    M_MEM      = 0x4d454d73,    // "sMEM"
    M_GLOBAL   = 0x4f4c4773,    // "sGLO"
    M_TAG      = 0x47415473,    // "sTAG"
    M_TYPE     = 0x50595473,    // "sTYP"
    M_LINKER   = 0x4b4e4c73,    // "sLNK"
    M_DEBUGLOCK = 0x4b4c4473,   // "sDLK": a store's while a debug hook
                                //   runs (M16), for its pure readers
};

// A canonical value type (§4.3) is a u64, in CanonType.vals and the
// type fields of swashm_Table and swashm_Global:
//   bits 0-8    the ValType's code and VT_NULLABLE (not the public
//               SWASHM_NONNULL polarity)
//   bit 9       CV_REC: the index is a position in the rec group (only
//               inside CanonType.vals)
//   bits 32-63  for a concrete reference, the referenced type's
//               canonical id, or with CV_REC its position in the group
//   bit 10      CV_MUT: a mutable field (M11: only in the vals of a
//               struct or array type, whose low byte may also be a
//               packed storage type, ST_I8 or ST_I16)
//   bits 11-31  CV_SLOT: only in a function type's cvs, whose jth has the
//               slot of its jth traced parameter there (canontraced),
//               whatever type it is itself: the collectors go through
//               those alone, and the list takes no memory, since more of
//               it for a type would leave a nearly full region less, and
//               a program there might then pay other fuel
// It never mixes with swashm_Type, whose bit 9 is SWASHM_CONCRETE:
// convert with cvpublic, cvcheck and cvfromvt (types.cpp).
enum : u32 { CV_REC = 1u<<9, CV_MUT = 1u<<10, CV_SLOT = 11, CV_INDEX = 32 };

struct CanonType {              // one canonical defined type, per store
    u32           magic;        // M_TYPE
    u32           id;           // store-relative: the public concrete index
    u8            kind;         // DT_FUNC, DT_STRUCT, DT_ARRAY (M11)
    u8            final;
    u16           depth;        // length of its supertype chain
    CanonType   **supers;       // supers[d] is the ancestor at depth d:
                                //   the display for O(1) subtype checks
    CanonType    *group;        // first type of its rec group
    i32           ingroup;      // position within the group
    i32           nparams, nresults;    // DT_STRUCT, DT_ARRAY: the
                                        //   fields, 1 for an array; 0
    i32           pslots, rslots;   // slot counts, v128 counted twice
    i16           ptraced;      // DT_FUNC: GC-traced params, whose slots
    i16           pexns;        //   the cvs list (CV_SLOT): first those
                                //   of the pexns that are exnrefs
    i32           rtraced;      // DT_FUNC: GC-traced results
    i32           index;        // its type index in the module that
                                //   registered it, -1 for a host's type:
                                //   where typeindex looks first
    u64          *vals;         // canonical value types, params then
                                //   results; the fields' storage types
                                //   with CV_MUT for DT_STRUCT, DT_ARRAY.
                                //   A reference into the group is by
                                //   position (CV_REC): compared, never
                                //   resolved
    u64          *cvs;          // the same as types of the store, for
                                //   cvgctraced and the like: the
                                //   group's own by id, no CV_MUT, and a
                                //   function's traced slots (CV_SLOT)
    swashm_Type  *sig;          // the same in the public encoding, ids
                                //   store-relative: swashm_signature's
    u64           hash;         // of the whole rec group
    CanonType    *child[4];     // registry hash trie
    CanonType    *same;         // the next group of the same hash
    swashm_Store *store;
    u32           gcrec;        // M11: DT_STRUCT, DT_ARRAY: its record's
                                //   offset in the store's type table
                                //   (GcHeap.tab, §11.8); 0 for DT_FUNC
    b32           funcparams;   // DT_FUNC: a parameter may hold a function
                                //   word (callhostfn<1> checks them)
};

// Is a, or one of its declared supertypes, b (§4.3)? The display test,
// O(1): b's depth indexes a's ancestors, a's own entry last. For the
// call_indirect handlers' slow path after a failed f->type == want (M9:
// only a non-final want can pass it), import matching (§8.2) and host
// references (cvword). Every 2.0 type has depth 0.
[[maybe_unused]] static b32 canonsub(CanonType *a, CanonType *b)
{
    return a->depth>=b->depth && a->supers[b->depth]==b;
}

// vttraced for a canonical value type (M10): exnref or (ref exn).
[[maybe_unused]] static b32 cvtraced(u64 cv)
{
    return (cv & 0xff) == HT_EXN;
}

// The slot that a cv lists (CV_SLOT), and its change.
[[maybe_unused]] static i32 cvslot(u64 cv)
{
    return (i32)((u32)cv >> CV_SLOT);
}

[[maybe_unused]] static void cvsetslot(u64 *cv, i32 slot)
{
    u64 mask = (1ull<<CV_INDEX) - (1ull<<CV_SLOT);
    *cv = (*cv & ~mask) | (u64)slot<<CV_SLOT;
}

struct Frame {                  // one per active Wasm call: 24 B, 12 on 32-bit
    Cell            *ret;       // where the caller continues
    u64             *fp;        // the caller's frame
    swashm_Instance *inst;      // the caller's instance
};

enum : i32 { EXEC_IDLE, EXEC_RUNNING, EXEC_SUSPENDED };

struct Regs {                   // an activation's saved state
    Cell            *ip;
    u64             *fp;
    Frame           *rec;
    swashm_Instance *inst;
    u64             *top;       // first free slot, where a nested call starts
    swashm_Func     *target;    // ENTER's callee; callhost's f while it runs
    swashm_Val      *results;   // the call's result arrays, for resume
    u64             *rawslots;
    i32              nresults;
};

struct Activation {             // one nested run() activation
    Regs             outer;     // the outer activation at its host call
    swashm_Func     *host;      // the host function in between
    u64              had;       //   and its ExecObj.had
    u64              kept;      // 3.0: an exnref word, no part of this
                                //   activation (ExecObj.nkept)
};

// The exception heap (M10, §11.7). Objects live in EXN_BLOCK-byte
// blocks taken from the store region, one size class per block. An
// object of n payload slots takes EXN_HEADER + 8n bytes, its size, in
// the smallest class holding that (exnclass): sizes, classes, the
// collection trigger and the fuel are the same on every host. The
// handle of the object in slot i with generation g is
// g << 32 | i << 2 | 3 (exnhandle, §4.7), i at most EXN_MAXSLOT; every
// word goes through exnget before anything follows it. Freeing an
// object increments its slot's generation; a slot whose generation
// would wrap past 2^32 - 1 is retired, never reused.
//
// Fuel (§6.6, §16 question 6): a new object costs size / EXN_BYTEFUEL,
// a collection work / EXN_WORKFUEL, rounded down, as debt (x->debt) that
// the throw which caused it pays with the rest of its charge. Work
// counts words examined: root slots, table elements, the payload values
// of live objects, objects and slots swept; and, which are no root words
// below, tables, exceptions that swashm_throw displaced (ExecObj.nkept),
// and EXN_WORKFUEL per frame.
//
// The trigger: an allocation of a class of b bytes first collects when
// allocated + b would pass threshold. After a collection, allocated is
// 0 and threshold max(EXN_MINTHRESH, live, EXN_ROOTWORDS x the root
// words it scanned), live being the class bytes of the objects it kept.
// A zero threshold, a new store's, means EXN_MINTHRESH. A forced
// collection runs when the region has no block left, which only then
// depends on the host. swashm_newexn never collects (exnnew), but its
// objects count in allocated, so every throw that makes no object
// collects when allocated has passed threshold, paying it likewise:
// otherwise host-made exceptions thrown and dropped would never be
// collected.
enum : i32 {
    EXN_BLOCK     = 16384,      // bytes per block
    EXN_HEADER    = 16,         // an object's header; payload slots follow
    EXN_NCLASS    = 20,         // size classes, exnclasses
    EXN_MINTHRESH = 65536,      // the threshold's floor, in bytes
    EXN_ROOTWORDS = 8,          // threshold >= this x root words scanned
    EXN_BYTEFUEL  = 32,         // an object costs size / this
    EXN_WORKFUEL  = 8,          // a collection costs work / this
    EXN_MAXSLOT   = (1<<30) - 1,    // the largest handle index
};

[[maybe_unused]] static constexpr i32 exnclasses[EXN_NCLASS] = {
    16, 32, 48, 64, 96, 128, 192, 256, 384, 512, 768, 1024, 1536,
    2048, 3072, 4096, 6144, 8192, 12288, 16384,
};
static_assert(exnclasses[EXN_NCLASS-1] == EXN_BLOCK);
static_assert(EXN_HEADER + 16*SWASHM_MAXPARAMS <= EXN_BLOCK,
              "the largest exception fits a block");

// The size class of an object of size bytes, or -1 past EXN_BLOCK.
[[maybe_unused]] static i32 exnclass(iz size)
{
    for (i32 i = 0; i < EXN_NCLASS; i++) {
        if (size <= exnclasses[i]) {
            return i;
        }
    }
    return -1;
}

struct Exn {                    // 3.0: an exception object: a 16-byte header
    swashm_Tag *tag;            //   on every host (32-bit hosts pad it),
    u32         slot;           //   then nslots payload slots at offset 16;
    u32         nslots;         //   slot: its handle's index
};
static_assert(sizeof(Exn) <= EXN_HEADER);

// An object's payload: nslots slots, the tag's parameters in the call
// slot encoding (v128 in two).
[[maybe_unused]] static u64 *exnpayload(Exn *o)
{
    return (u64 *)((u8 *)o + EXN_HEADER);
}

struct ExnSlot {                // 3.0: what a handle index names
    u32  gen;                   // handles must carry this generation
    i32  next;                  // the next free slot, when free
    Exn *obj;                   // 0 when free or retired
};

struct ExnMark;                 // exn.cpp: a collection's mark state

struct ExnHeap {                // 3.0: the store's exception heap (§11.7)
    ExnSlot        *slots;   i32 nslots, capslots;  i32 freeslot;
    u32            *mark;           // per slot: 0 unmarked; else marked, and
                                    //   the link of an intrusive gray stack
    u8            **blocks;  i32 nblocks, capblocks;
    u8             *class_;         // per block: size class + 1, 0 = empty
    i32            *empty;   i32 nempty;           // reusable empty blocks
    Exn            *free[EXN_NCLASS];              // per size class
    i64             allocated;      // class bytes since the last collection
    i64             threshold;      // collect when allocated would pass it
    i64             live;           // class bytes the last collection kept
    i64             ncollect;       // collections so far (swashm_testcollect)
    swashm_Global **globals; i32 nglobals, capglobals;  // traced, store-wide
    swashm_Table  **tables;  i32 ntables,  captables;
    u64            *pins;    i32 npins,    cappins;     // host-made
    ExnMark        *joint;          // M11: exncollect's mark during a joint
                                    //   mark with the GC heap (gcexntrace,
                                    //   exnmarkword, gcexnmark), else 0
};

// The handle of slot index's object at generation gen.
[[maybe_unused]] static u64 exnhandle(u32 gen, i32 index)
{
    return (u64)gen<<32 | (u64)(u32)index<<2 | 3;
}

// The live exception a word names, or 0 for null, stale or forged words
// (§11.7). Every use of an exnref word goes through it: handlers, the
// collector's candidates, the API.
[[maybe_unused]] static Exn *exnget(ExnHeap *h, u64 w)
{
    u32 i = (u32)w >> 2;
    if ((w & 3) != 3 || i >= (u32)h->nslots) {
        return 0;
    }
    return h->slots[i].gen==(u32)(w >> 32) ? h->slots[i].obj : 0;
}

// Where a throw lands, as unwind's search found it (exn.cpp), or how far
// the search has come: once done, the landing frame's registers, its
// Code and the matching clause (0: uncaught); until then the next frame
// to search. work is what the search still owes: a unit for each frame
// passed, each clause examined, and each try_table looked at that has no
// clauses or that catchat stepped over.
struct ExnLanding {
    i64              work;
    Frame           *rec;
    u64             *fp;
    swashm_Instance *inst;
    Code            *code;
    Clause          *clause;
    Cell            *ip;        // the next frame's: the throw, or a caller's
    b32              back;      //   return cell, its call the cell before
    b32              skip;      // pass it unsearched: a tail call left it
    b32              done;
};

// The GC heap (M11, §11.8; generational since M12). A store's GC
// objects live in one cage at the back of its region: [top - ext, top),
// top fixed at the region's end, the cage growing down and shrinking
// after a major collection. The handlers bump ext up to limit without
// calling gc.cpp, so the cage claims the region through GcHeap.claim, at
// or above limit: the region's end is kept at top - claim -
// gcreserve(claim), and every function that moves claim moves the end
// with it, affirming first that no back borrow is open (back borrows
// go below the end; no GC allocation or claim change while one is
// open). Front allocations in the same run (memory.grow, table.grow,
// exceptions, API objects) so never take bytes the bump writes. An
// object is named by the word w = top - its address: GC_GRAIN-aligned,
// at least GC_PAD + its size, at most ext. The cage's first GC_PAD bytes
// below top hold no object (the store buffer lives in them, M12), so
// every handler's check, (u64)w - fe <= ext - fe, has fe <= GC_MAXSTRUCT
// <= GC_PAD <= ext and fails for null.
// A store has no cage until it needs one (gcinit): the instantiation of
// a module with a struct or array type (ModuleObj.gcrecords), else the
// first allocation (gcalloc, gcnew: a box). Until then its view is the
// stand-in (gcnocage): top the end of GcHeap.nocage, ext = limit = old =
// GC_NOCAGE, so that the checks a module without records can reach, fe
// at most GC_NOCAGE (array headers and elements, the casts, a box's
// test; the verifier admits struct field ops only in a module with
// records), stay within those zero bytes, and every allocation passes
// limit to the slow path, which makes the cage.
// Words in any-hierarchy slots and fields are 32 bits (§4.7): 0 null,
// bit 0 set an i31 ((v << 1 | 1), low bits 10 an internalized host
// externref (p << 2 | 2, p < 2^30; larger ones are boxed), low bits 00
// (and 0 mod GC_GRAIN) an object. Extern-hierarchy words are 64 bits:
// 3.0's host words, or an externalized any word as it is. So a collector
// rewrites a traced word exactly when it is nonzero, below 2^32 and 0
// mod GC_GRAIN, which no host externref and no exnref handle (low bits
// 11) is.
//
// Generations (M12, §11.8). Address order is age order, so the boundary
// GcView.old splits the cage: an object is old when its word is at most
// old, young when above it (old < w <= ext); old == ext after every
// collection, minor or major, so then nothing is young. A minor
// collection marks and slides only the young part, from every root
// (frames, host roots, host-call copies) plus the remembered set: the
// store buffer (slots of old objects that received a young word, in the
// pad), the remembered globals and tables, the spans registered since
// the last minor, and every exception's payload when one made since
// holds a young word. Survivors slide up against old and become old. A
// major collection is M11's whole collection. A word w is young for the
// barriers when gcisyoung: w > old, below 2^32 and 0 mod GC_GRAIN.
//
// An object starts with GcHeader: its type, the offset of its record in
// the store's type table (bits 0-27; bits 28-31 GC_FLAGS, reserved, 0:
// M12 dedups by the slot's old word instead, §11.8). An array's
// header is followed by its length (GcArrayHeader); its elements start
// at GC_ARRAYHEADER, each of its element size. A struct's fields follow
// the header at their DefType offsets, from GC_HEADER. Sizes round up
// to GC_GRAIN. GC_HEADER and GC_GRAIN are 4 (§11.8's footprint; M11's
// 8 retired at M12's flip), and every use names them, never a literal.
//
// The type table (GcHeap.tab) holds a record per canonical struct or
// array type, u32 words at offset r: GT_INFO, the kind (GR_*), final
// (bit 7), depth (bits 8-15, at most SWASHM_MAXSUBDEPTH), an array's
// mutability (GR_MUT, bit 16, for swashm_arrayview only) and GR_START
// (bit 31), which no other word of the table reaches; GT_SIZE,
// a struct's object bytes or an array's element bytes; GT_COUNT, a
// struct's field count or an array element's GK_ kind; GT_NTRACED, its
// traced fields' count; then GT_DISPLAY, depth + 1 record offsets, its
// ancestors' and its own last; then a struct's fields and the traced
// fields (GK_ANY, GK_EXTERN, GK_EXN), each off << 4 | kind; then the
// type's id, which only the host's readers use (gccanon). A cast to
// the record at offset t of depth d (the IR carries d and the final bit,
// GC_CASTFINAL) passes on r == t, fails otherwise for a final target,
// else tests d <= depth(r) && tab[r + GT_DISPLAY + d] == t. Offset 0 is
// no record; the box, a struct of one untraced 8-byte host word at
// GC_HEADER that casts to nothing but any, is at GC_BOXREC; types start
// at GC_FIRSTREC.
//
// A header's record offset is untrusted (a stale host word, a map bug,
// fuzz_chaos): the table's capacity is a power of two with GC_TABSLACK
// zero words past it, and handlers index tab[(r & tabmask) + k], k at
// most GT_DISPLAY + SWASHM_MAXSUBDEPTH, so no read leaves the table.
// gc.cpp and the host's readers (gckind) check a record start exactly
// instead: r below ntab, and GR_START in tab[r].
enum : i32 {
    GC_HEADER     = 4,          // a struct's header, GcHeader: its first
                                //   field's offset
    GC_ARRAYHEADER = 8,         // an array's GcArrayHeader, its length
                                //   at byte 4: its elements' offset
    GC_GRAIN      = 4,          // object alignment and size unit, and the
                                //   collector's granule (a bitmap bit)
    GC_PAD        = 65536,      // the cage's object-free bytes below top
    GC_NOCAGE     = 16,         // the stand-in's bytes (GcHeap.nocage)
    GC_MAXSTRUCT  = GC_PAD,     // a struct object's bytes at most (LIMIT)
    GC_MINTHRESH  = 65536,      // the major trigger's floor, in bytes
    GC_ROOTWORDS  = 8,          // threshold >= this x root words
    GC_BYTEFUEL   = 32,         // an object costs its bytes / this
    GC_WORKFUEL   = 8,          // a collection costs its work / this
    GC_STACK      = 4096,       // mark stack entries (u32 words); a full
                                //   one spills into the bitmap (gctrace)
    GC_BOXREC     = 8,          // the box's record (above)
    GC_FIRSTREC   = 16,         // the first type's record
    GC_TYPEMASK   = (1<<28) - 1,
    GC_TABSLACK   = 4 + SWASHM_MAXSUBDEPTH + 1,   // zero words past captab
    GC_CASTFINAL  = 1<<8,       // a cast's depth immediate: target final
    GC_YOUNG      = 1<<18,      // M12: the default nursery, 256 KiB of
                                //   young objects between minors
    GC_SBCAP      = 8192,       // M12: store buffer entries (u32), at
                                //   top - GC_PAD, inside the pad; the
                                //   next 4 x GC_SBCAP bytes the minor's
                                //   scratch, zero between minors
    GC_SBSOFT     = GC_SBCAP/4*3,   // M12: a barrier bringing nsb to this
                                //   lowers limit (the next allocation
                                //   runs a minor) without sbover
    GC_SBEXTERN   = 1,          // M12: a store buffer entry's kind bit:
                                //   an 8-byte extern slot, else a 4-byte
                                //   any slot
};
enum : u32 { GR_STRUCT = 1, GR_ARRAY = 2, GR_BOX = 3 };
enum : u32 { GR_MUT = 1u<<16 };     // in GT_INFO: an array's elements are
                                    //   mutable (swashm_arrayview)
enum : u32 { GR_START = 1u<<31 };   // in GT_INFO: a record starts here
enum : i32 { GT_INFO, GT_SIZE, GT_COUNT, GT_NTRACED, GT_DISPLAY };
static_assert(((u32)GC_MAXSTRUCT<<4 | 15)<GR_START &&
              (u32)GC_TYPEMASK<GR_START, "GR_START is GT_INFO's alone");
static_assert(GC_MAXSTRUCT <= GC_PAD, "every field check is sound");
static_assert(GC_NOCAGE >= 2*GC_ARRAYHEADER && GC_NOCAGE < GC_PAD);
static_assert(GC_TABSLACK == GT_DISPLAY + SWASHM_MAXSUBDEPTH + 1);
static_assert(SWASHM_MAXSUBDEPTH < GC_CASTFINAL);
static_assert(GC_HEADER%GC_GRAIN == 0 && GC_ARRAYHEADER%GC_GRAIN == 0);
static_assert(GC_GRAIN == 4, "M11's 8 retired at M12's flip");
static_assert(8*GC_SBCAP <= GC_PAD, "the buffer and its scratch fit");
static_assert(GC_YOUNG%GC_GRAIN == 0);

// The largest extent: words are 32 bits.
[[maybe_unused]] static constexpr u64 GC_MAXEXT = 0xfffffff8u;

struct GcHeader {               // every object's first word
    u32 type;                   // record offset | GC_FLAGS << 28
};

struct GcArrayHeader {          // an array's first two words
    u32 type;                   // as GcHeader's
    u32 len;                    // its length
};

// What the handlers read, from the exec (x->gc) on every access: the
// spike's cage-exec form (§13). The store's copy (GcHeap.view) is the
// cage's state whenever no exec runs Wasm code; an exec that does holds
// it in x->gc, from gcenter (run()'s entry, api.cpp's invoke and
// resume, and in callhostfn first thing after the host function
// returns, on every status) to gcleave (run()'s return, and before each
// host call), so that a store's other execs, which run only inside host
// functions or between calls, see every change. ext only grows in Wasm
// code, by the bump, never past limit, which the claim already gave the
// cage; old changes only in gc.cpp (a collection), and limit only there
// and in gcbarrier's overflow, which lowers both copies to ext; gc.cpp
// changes either copy only with both in step. GC_PAD <= old <= ext <=
// limit <= GcHeap.claim once caged (the stand-in: all GC_NOCAGE).
struct GcView {
    u8  *top;                   // a word w names top - w; before gcinit
                                //   the stand-in's (gcnocage)
    u64  ext;                   // bytes in the cage, GC_PAD included
    u64  limit;                 // ext may grow to this without gcalloc:
                                //   min(old + GcHeap.young, the claim),
                                //   at least a pending allocation's need
                                //   when that fits (M12; M11: the claim)
    u64  old;                   // M12: the boundary; words <= old are old
                                //   objects, words in (old, ext] young
    u32 *tab;                   // the type table; moves only when a type
                                //   registers (an API call)
    u32  tabmask;               // captab - 1: handlers index a header's
                                //   record as tab[(r & tabmask) + k]
};

// A store's mode (M11): the first instantiation of a module that needs
// one fixes it (gcmodeof). A module needing the other is SWASHM_BADCALL:
// a non-GC module's frames hold extern words its maps don't trace
// exactly, so it may not share a store with one that makes objects.
enum : i32 { GCM_NONE, GCM_PLAIN, GCM_GC };

// The store mode m needs (§11.8): GCM_GC for a GC module that can make
// objects or externalized words, with a struct or array type or a GC
// instruction; GCM_PLAIN for a module loaded without SWASHM_F_GC, whose
// maps are not exact; GCM_NONE, either, for a GC module with neither,
// such as a 2.0 module loaded with features 0: its maps are exact and
// it makes no GC word, so it fits both, and fixes no mode (§2.5).
[[maybe_unused]] static i32 gcmodeof(ModuleObj *m)
{
    if (!gcmodule(m)) {
        return GCM_PLAIN;
    }
    return m->gcrecords || m->gcops ? GCM_GC : GCM_NONE;
}

struct GcSpan {                 // rooted words outside the cage: an eager
    u64 *words;                 //   element segment's (instance.cpp)
    u8  *dropped;               // its instance's elemdropped, or 0: the
    i64  n;                     //   collector skips the span once bit seg
    i32  seg;                   //   is set, so elem.drop stays one store
};

struct GcHeap {                 // the store's GC heap (M11, §11.8)
    GcView          view;       // see GcView
    i32             mode;       // GCM_*
    u64             max;        // the cage's extent at most: conf.gcmax,
                                //   else GC_MAXEXT, 8-aligned
    u64             claim;      // M12: the cage's claim on the region, at
                                //   or above view.limit: the region's
                                //   end is top - claim - gcreserve(claim)
                                //   (M11's view.limit, which the
                                //   contract's gc.cpp keeps equal); with
                                //   a gcalloc hook, on its block instead
    byte           *block;      // the gcalloc hook's block, 0 without
                                //   one: top sits at its end, and the
    u64             blocklen;   //   committed bytes below the end cover
    u64             committed;  //   the claim and its reserve
    u64             young;      // M12: the nursery's bytes, conf.gcyoung
                                //   or GC_YOUNG (gcyoungof)
    u64             live;       // object bytes the last major kept
    u64             threshold;  // a major collection runs when old -
                                //   GC_PAD - live passes it: max(
                                //   GC_MINTHRESH, live, GC_ROOTWORDS x
                                //   root words), set by majors only
    i64             ncollect;   // collections so far, minors included
    i64             nminor;     // M12: minor collections so far
    i32             ntab, captab;   // type table words; captab a power
                                    //   of two, GC_TABSLACK zeros past it
    b32             exnfields;  // a record has a GK_EXN field: exception
                                //   collections cross-trace (§11.8)
    swashm_Global **globals; i32 nglobals, capglobals;  // traced, store-wide
    swashm_Table  **tables;  i32 ntables,  captables;
    GcSpan         *spans;   i32 nspans,   capspans;
    u64            *roots;   i32 nroots,   caproots;    // the host's
    i32             freeroot;   // swashm_root's free list, -1 none: a
                                //   free entry holds 1<<63 | (next + 1)
                                //   << 2 | 3, odd and past 2^32, so no
                                //   collector touches it (gc.cpp)
    // M12's remembered set (§11.8), emptied by every collection:
    i32             nsb;        // store buffer entries in use, at most
                                //   GC_SBCAP: u32 slot words at top -
                                //   GC_PAD, each | GC_SBEXTERN for an
                                //   extern slot (gcbarrier)
    b32             sbover;     // a barrier found the buffer full: the
                                //   next minor scans every old object
                                //   and ignores the buffer's entries
    i32             sbmax;      // nsb's high-water mark, for life
    i64             nsbover;    // times sbover was set, for life
    swashm_Global **remglobals; i32 nremglobals, capremglobals;
    swashm_Table  **remtables;  i32 nremtables,  capremtables;
                                // their own capacities: gcroot grows
                                //   each list with its registry, both
                                //   allocated before either commits
    i32             youngspans; // spans[youngspans..nspans) registered
                                //   since the last collection
    b32             exnyoung;   // an exception made since the last
                                //   collection holds a young word
    u64             nocage[GC_NOCAGE/8];    // the stand-in: zero for life
    #ifdef SWASHM_TEST
    i64             stresskept;         // gcstressmajor's: the objects
                                        //   that majors kept, for life,
    Cell           *stresscells[64][2]; //   and the cells that got one,
                                        //   each with its caller's
    #endif
};

// Make g's view the stand-in for a store without a cage (above), in
// swashm_newstore. Does g have its cage (gcinit)?
[[maybe_unused]] static void gcnocage(GcHeap *g)
{
    g->view.top   = (u8 *)(g->nocage + GC_NOCAGE/8);
    g->view.ext   = GC_NOCAGE;
    g->view.limit = GC_NOCAGE;
    g->view.old   = GC_NOCAGE;
    g->claim      = GC_NOCAGE;
}

[[maybe_unused]] static b32 gccaged(GcHeap *g)
{
    return g->view.ext >= (u64)GC_PAD;
}

// Region bytes the collector borrows below the cage's claim for an
// extent ext (§11.8): the start and mark bitmaps, one bit per granule
// (GC_GRAIN bytes) each, a u32 prefix count per bitmap word, which
// links the mark's spill list until it is a count, and the mark stack. 0
// for an unused cage. The region's end is top - claim - gcreserve(claim).
// With M12's 4-byte granule, 20 bytes per 256.
[[maybe_unused]] static u64 gcreserve(u64 ext)
{
    u64 words = (ext + 64*GC_GRAIN - 1) / (64*GC_GRAIN);
    return ext ? 20*words + 4*(u64)GC_STACK : 0;
}

// M12: is w a young object's word for the barriers and the remembered
// set (§11.8)? Above the boundary, below 2^32, 0 mod GC_GRAIN: no
// upper bound, since a store's copy of ext lags the running exec's,
// and a word past ext is no object (a minor's candidate check drops it).
// For a 32-bit any word or a 64-bit extern or table word alike.
[[maybe_unused]] static b32 gcisyoung(GcHeap *g, u64 w)
{
    return w>g->view.old && w<=0xffffffffu && !(w & (GC_GRAIN-1));
}

// M12: is w a young object's word by the running exec's view, bounded
// by ext: what the bulk ops count and log (gcxop), so that a forged or
// stale word past ext never counts, and after the op's own minor (old
// == ext) nothing does. The single-store barrier may use gcisyoung, a
// superset: an entry for a word past ext only costs its entry.
[[maybe_unused]] static b32 gcisyoungin(GcView *g, u64 w)
{
    return w>g->old && w<=g->ext && !(w & (GC_GRAIN-1));
}

// M12: the nursery's bytes for a store configured with gcyoung: 0 for
// GC_YOUNG, else gcyoung rounded up to GC_GRAIN, at most GC_MAXEXT.
[[maybe_unused]] static u64 gcyoungof(u64 gcyoung)
{
    if (!gcyoung) {
        return GC_YOUNG;
    }
    return gcyoung>GC_MAXEXT ? GC_MAXEXT
                             : (gcyoung + GC_GRAIN - 1) & ~(u64)(GC_GRAIN-1);
}

enum : u32 { MEM_HOOKED = 1u<<8 };  // swashm_Memory.flags: from the hook
enum : u32 { TABLE_REMEMBERED = 1u<<16 };  // swashm_Table.flags (M12):
                                    //   in GcHeap.remtables until the
                                    //   next collection (gcremember)
enum : u32 { TABLE_FAMSHIFT = 8 };  // swashm_Table.flags: the element
                                    //   type's family (tablefam, M11)

struct MemoryObj {
    u32              magic;     // M_MEM
    u32              flags;     // SWASHM_ADDR64, SWASHM_HASMAX, MEM_HOOKED
    u8              *base;      // never null: a size-0 memory has a sentinel
    u64              size;      // bytes, a multiple of 64 KiB; never shrinks
    u64              cap;       // bytes allocated or committed
    u64              max;       // bytes: min(declared max, type limit,
                                //   mempages)
    Limits           lim;       // declared limits, for import matching
    swashm_Store    *store;
    swashm_Memory   *next;      // hooked list
};

struct TableObj {
    u32              magic;     // M_TABLE
    u32              flags;     // SWASHM_ADDR64, SWASHM_HASMAX
    u64             *elems;     // reference words; moves on growth
    u64              size, cap, max;
    u64              type;      // canonical element type
    Limits           lim;
    swashm_Store    *store;
};

struct GlobalObj {
    u64              val[2];    // v128 uses both
    u64              type;      // canonical value type
    b32              mut;
    u32              magic;     // M_GLOBAL
    swashm_Store    *store;
    b32              remembered;    // M12: in GcHeap.remglobals until the
};                                  //   next collection (gcremember)

struct TagObj {                 // the object is the identity; imports share it
    u32              magic;     // M_TAG
    CanonType       *type;
    swashm_Store    *store;
};

struct alignas(8) FuncObj {     // 8-aligned on every host: funcword checks
    u32              magic;     // M_FUNC
    b32              host;
    CanonType       *type;
    swashm_Store    *store;
    swashm_Instance *inst;      // Wasm: the owning instance
    Code            *code;      // Wasm: shared code
    swashm_HostFunc  fn;        // host
    void            *user;      // host
    u32              id;        // its index in the store's funcs (funcword),
};                              //   last, so run()'s offsets stay M15's

// A type of an instance's module that the store had already, registered
// from another module at another index, or by the host (typeindex). The
// others need no such entry. A binary trie by the type's id, from its
// low bit.
struct ForeignType {
    i32 index;                  // the type's first index in the module
    i32 child[2];               // entries + 1, 0 for none
};

struct InstanceObj {
    u32              magic;     // M_INSTANCE
    i32              state;     // SWASHM_READY, INITIALIZING, FAILED
    swashm_Module   *module;
    swashm_Store    *store;
    CanonType      **types;     // per module type index
    swashm_Func    **funcs;     // every function index, imports included
    swashm_Table   **tables;
    swashm_Memory  **mems;
    swashm_Memory   *mem0;      // mems[0], or &store->empty
    swashm_Global  **globals;
    swashm_Tag     **tags;
    u8              *elemdropped;   // one bit per segment
    u8              *datadropped;
    u32             *gcrecs;    // M11, GC modules: per module type, its
                                //   record offset (GcHeap.tab), 0 for a
                                //   function type; 0 in other modules
    u64            **elemwords; // M11, GC modules: per segment, its eager
                                //   words (rooted, GcSpan), or 0 (lazy)
    i32             *elemspans; // M11, GC modules: per segment, its span's
                                //   index in GcHeap.spans, or -1 (lazy)
    u8              *dbgsites;  // M14, debug modules: per site, its marks
                                //   (SWASHM_MARK_*); PROBE reads them
    ForeignType     *foreign;   // for swashm_moduletypeof (typeindex): 0
    i32              foreignroot;   //   without any; its first, + 1
};

// Why an instantiation was refused with LINKERR or LIMIT, for its message
// (whyrefused), which a host function that passes the status on keeps
// (ExecObj.why, §7.6).
enum : u16 {
    WHY_NONE, WHY_UNKNOWN, WHY_MISMATCH, WHY_COMPLEX, WHY_MEMORY, WHY_TABLE,
    WHY_STACK,
};

struct ExecObj {
    u32              magic;     // M_EXEC
    i32              state;     // EXEC_*
    swashm_Store    *store;
    GcView           gc;        // M11: the cage, while this exec runs
                                //   Wasm code (GcView); x->debt also
                                //   carries a GC collection's fuel. At
                                //   the head, so top, ext and limit are
                                //   within one ldp's immediate reach
    u64             *stack, *stackend;  // value stack
    Frame           *recs, *recend;     // frame records, separate from slots
    Activation      *acts;      // conf.reentry entries: acts[0..depth)
    i32              depth;     // run() activations on this exec
    i64              fuel;      // the reserve; outside run() all the fuel
    i64              slice;
    i64              need;      // the last stop's, but for owed
    i32              interrupt; // set by swashm_interrupt, atomically
    Regs             r;         // valid when suspended, stopped, or in a
                                //   host call
    Cell             stub[3];   // ENTER (2 cells), EXIT: under every
                                //   activation
    void            *calli;     // run()'s CALLI label (callhostfn)
    void            *tcalli;    // run()'s TCALLI label (callhostfn)
    void            *calli64;   // run()'s CALLI64 and TCALLI64 labels
    void            *tcalli64;  //   (M7): their index likewise
    void            *callr;     // run()'s CALLR and TCALLR labels (M9):
    void            *tcallr;    //   the reference in r.a likewise
    // swashm_Call.resumed: hoststatus records the host function whose
    // status ended or stopped the activation, and its call instruction.
    // The next callhost reports resumed if both match, then clears them,
    // as do invoke, a nested activation's end and swashm_abandon. enter
    // reads it first, for the backtrace's host frame.
    swashm_Func     *resumehost;
    Cell            *resumeip;
    swashm_Instance *starting;  // instance whose start function runs here
    i32              trap;      // these three in 8 bytes, which each host
    u16              msglen;    //   call clears in one store
    u16              why;       // WHY_*
    u8               msg[256];  // a host trap's text
    Regs             stop;      // backtrace snapshot of the last trap or stop
    i32              stopdepth;
    i32              stopstatus;    // the status the snapshot was taken for
    u64              exn;       // 3.0: exception in flight or uncaught, a
                                //   root: swashm_throw's, a nested call's
                                //   uncaught, Result.exn. Cleared by a
                                //   call or resume (invoke, resume, but
                                //   for rethrow), a host function
                                //   returning OK (callhostfn) and a
                                //   catch (unwind)
    i64              debt;      // 3.0: collection fuel not yet charged
                                //   (work / EXN_WORKFUEL), paid by the
                                //   charge of the op that caused it, or
                                //   as far as the fuel goes when that
                                //   doesn't go on (runpay), the rest kept
                                //   only over a resumable stop, or owed
    b32              rethrow;   // 3.0: suspended in the throw of a host
                                //   function that has returned: a resume
                                //   goes on throwing exn (runpay)
    b32              exnpend;   // 3.0: a host function's bare EXCEPTION
                                //   throws exn: swashm_throw set it, or
                                //   the last nested call or instantiation
                                //   ended with it. If that ended
                                //   otherwise, exn is a root only (§7.6)
    // 3.0: unwind's search as far as it came, kept over a resumable stop
    // at the throw at landip (its frame at landfp and landrec), so that
    // the resume searches no frame again; landip 0 when none. execreset
    // clears it, with the debt that stop kept
    ExnLanding       landing;
    Cell            *landip;
    u64             *landfp;
    Frame           *landrec;
    i32              gcdeep;    // M11: the deepest frame, an index into
                                //   recs, in which the mark now running or
                                //   last run met a word of the part that
                                //   its collection moves
    b32              noroom;    // 3.0: stopped to pay x->debt, for which
                                //   there was too little fuel, though the
                                //   call has failed: no room (runpay)
    i64              intwait;   // 3.0: what host throws in nested calls
                                //   cost since unwind found an interrupt
                                //   pending; whatever consumes it clears
                                //   this
    // M14 (debug.cpp): the debug hook and the probes' state. A PROBE
    // stops if its site is marked SWASHM_MARK_BREAK, if dbgpause is set,
    // or if run()'s rec is at or below dbgbound and the site has every
    // mark in dbgwant: dbgbound 0 is no step, UINTPTR_MAX any frame
    swashm_DebugHook dbghook;
    void            *dbgctx;
    uptr             dbgbound;
    i32              dbgwant;
    i32              dbgpause;  // swashm_debugpause's, atomically
    b32              dbgabort;  // the hook aborted: every call ends
    b32              dbgfueled; // the hook declined a dbgfuel out of
                                //   dbgrun, for that: it's reported
    b32              dbgpast;   // M16: suspended by the hook at the
                                //   PROBE at r.ip: resume runs on after it
    b32              uncalled;  // 3.0: x owes, so callhost stopped before
                                //   a host function that hadn't run yet:
                                //   runpay drops hoststatus's resumehost
    swashm_DebugEvent *dbgev;   // the hook's event while it runs, else 0
    u64             *dbgpay;    //   THROW: the payload's slots
    swashm_Exec     *next;      // the store's list
    // 3.0: a Result.exn is good until the exec runs again (swashm.h), so
    // swashm_throw, putting another exception in exn, keeps it as a root
    // in acts[0..nkept).kept, which holds while exn isn't 0. An
    // activation ends with one at most, so there is room
    i32              nkept;
    b32              exnthrown; // exn is swashm_throw's, no Result.exn
    Regs             thrown;    // rethrow: stop, for stopdepth throwndepth,
    i32              throwndepth;   // as a nested call that ended with exn
                                    //   left it; 0 if none did
    i32              startdepth;    // depth in the activation that runs
                                    //   starting's start function
    i64              owed;      // 3.0: what nested calls that are over
                                //   couldn't pay of their debt (runpay),
                                //   nor Wasm of a collection where a host
                                //   function returned (exnhostret), until
                                //   the outermost call ends. While
                                //   the exec runs, 0 if there is any fuel
                                //   (payowed), and no host function is
                                //   called until it is 0 (hostowes)
    u64              had;       // the fuel there would be if the host
                                //   function now running had cost nothing
                                //   yet, mod 2^64: what there was at its
                                //   call, what the debug hook has brought
                                //   since, and what its nested calls owe.
                                //   For need (callhostfell)
};

}   // namespace swashm_internal
struct swashm_Memory   : swashm_internal::MemoryObj {};
struct swashm_Table    : swashm_internal::TableObj {};
struct swashm_Global   : swashm_internal::GlobalObj {};
struct swashm_Tag      : swashm_internal::TagObj {};
struct swashm_Func     : swashm_internal::FuncObj {};
struct swashm_Instance : swashm_internal::InstanceObj {};
struct swashm_Exec     : swashm_internal::ExecObj {};
namespace swashm_internal {
static_assert(alignof(swashm_Func) >= 8);

// The types of a module that swashm_storetype and swashm_importtype have
// registered in a store (registertype, M13). A host calls them once per
// import, so the store keeps how far they came, and each type is looked
// up once, however many calls want it. The module may be discarded and
// another one loaded in its place, so its address, which nothing
// follows, names it only together with its typekey: 128 bits, since a
// map taken for another module's would be read and written out of bounds.
struct TypeMap {
    uptr        module;         // its address
    u64         key[2];         //   and typekey
    TypeMap    *child[4];       // StoreObj.typemaps, a hash trie by both
    CanonType **types;          // per module type index, as inst->types
    i32         done;           // types registered, whole groups
    i64         budget;         // for the lookups of the rest (typebudget)
};

struct StoreObj {
    u32             magic;      // M_STORE
    Arena           region;     // objects from the front, temporary work
                                //   from the back
    uptr            lo, span;   // region bounds at creation, to check
                                //   references
    swashm_Config   conf;       // with defaults filled in
    CanonType      *registry;   // canonical rec groups (trie root)
    CanonType     **byid;       // public type index → CanonType
    i32             ntypes, captypes;
    i32             depth;      // run() activations on the native stack
    swashm_Memory   empty;      // memory 0 of instances without one
    swashm_Instance hostinst;   // x->r.inst while a host function runs at
                                //   depth 0: magic, store, mem0 = &empty,
                                //   no module; callhost reports caller 0
    swashm_Memory  *hooked;     // memories from the hook, for release
    swashm_Exec    *execs;
    ExnHeap         exns;       // 3.0 (§11.7)
    GcHeap          gc;         // M11 (§11.8)
    swashm_Func   **funcs;      // every function made, by FuncObj.id: the
    i32             nfuncs, capfuncs;   // membership funcword trusts; last,
                                        //   so run()'s offsets stay M15's
    TypeMap        *typemaps;   // the modules registertype has seen
};

}   // namespace swashm_internal
struct swashm_Store : swashm_internal::StoreObj {};
namespace swashm_internal {

// The cage's state passes between a store and the exec running Wasm in
// it (GcView, M11): gcenter where run() starts or continues (api.cpp's
// enter, and interp.cpp's callhostfn after a host function returns),
// gcleave where it stops (enter after run() returns, callhostfn before
// a host function runs). gc.cpp and exn.cpp functions that run() calls
// with x (gcalloc, unwind) gcleave first and gcenter last. Both are a
// few copies, unconditional, but callhostfn cuts them to what changes
// (interp.cpp's gchostleave and gchostenter, §11.8).
[[maybe_unused]] static void gcenter(swashm_Exec *x)
{
    x->gc = x->store->gc.view;
}

[[maybe_unused]] static void gcleave(swashm_Exec *x)
{
    x->store->gc.view = x->gc;
}

struct LinkEntry {              // one (module, name) definition: a hash trie
    swashm_Str     module;      //   keyed by both names (M2 may revise)
    swashm_Str     name;
    swashm_Extern  ext;
    LinkEntry     *child[4];
};

struct LinkerObj {
    u32            magic;       // M_LINKER
    swashm_Store  *store;
    LinkEntry     *root;
};

}   // namespace swashm_internal
struct swashm_Linker : swashm_internal::LinkerObj {};
namespace swashm_internal {


// Loading and translation (§3.2, §5.4, §6.4, §6.5)

struct Loader {                 // one swashm_load
    swashm_Module *m;           // the module, built in *perm
    Arena         *perm;        // the caller's: everything the module keeps,
                                //   and the IR, built in place (§3.2)
    Arena         *scratch;     // temporary work, from its back: the
                                //   caller's scratch, or perm when empty;
                                //   restored after every body
    Err            err;         // the first error
    u8            *base;        // the input
    iz             len;
    i64            work;        // validation budget left (§5.5), from 16 ×
                                //   len + 2^20: LIMIT "module too complex"
                                //   once negative; checked per instruction.
                                //   Test builds record its use in testwork
    u32            features;    // normalized SWASHM_F_* mask
    u32            flags;       // SWASHM_LOAD_*
    b32            plain;       // plain translation (§6.12): test builds
                                //   take it from testhooks.plain
    u8            *refs;        // C.refs, one bit per function (§5.3); 0
                                //   when re-validating: all of them, as
                                //   scratch has no room for a bit each
    i32            datacount;   // the data count section's count, or -1;
                                //   m->ndatas takes it at once (XK_DATA)
    void *const   *labels;      // run()'s label table, for linkcode
    ModuleDebug   *debug;       // M14: m->debug while loading, which the
                                //   translator fills; 0 when re-validating
};

enum : u8 { E_TEMP, E_LOCAL, E_CONST };

struct Operand {                // one operand stack entry
    ValType type;               // validator: the entry's type
    u8      kind;               // translator: E_TEMP (in its home slot),
                                //   E_LOCAL (an alias) or E_CONST (pending)
    u8      low;                // translator: an i32.wrap_i64 not emitted:
                                //   the slot's upper half isn't zero yet
    u16     slot;               // validator: home slot, stackbase plus the
                                //   widths of the entries below it
    u16     local;              // E_LOCAL: the aliased local's slot
    u16     above;              //   and the local's next aliases up and
    u16     below;              //   down the stack, index + 1, 0 for none
    u64     imm;                // E_CONST: the slot bits (i32 and f32
                                //   zero-extended); a v128 constant's is a
                                //   handle the translator gives meaning to
};

// Patches and Sites linked into a chain must not move until they are
// filled, so the translator keeps them out of the growable stacks.

struct Patch {                  // a forward branch to bind
    Cell  *br;
    i32    origin;              // disp = target - origin: the branch cell's
    Patch *next;                //   own index, or 0 for a catch clause
};

// The field a Site fills once its chain's cost is known (§6.6):
//   SITE_BR    cell->br.cost, a branch cell's
//   SITE_FALL  cell->r.c, the fall cost in cell 1 of BRC, BRCI, BRCK,
//              BRAI and BRAS
//   SITE_FUEL  cell->w.lo: a FUEL's cell 1, or BRCM's cell 2 (its fall
//              cost, a u32)
//   SITE_CODE  the Code's cost, the entry chain; cell is unused
enum : u8 { SITE_BR, SITE_FALL, SITE_FUEL, SITE_CODE };

struct Site {                   // a fuel field waiting for a chain's cost
    Cell *cell;
    u8    which;                // SITE_*
    u32   base;                 // the cost accumulator when it opened
    Site *next;                 // the label's next pending site
};

struct Label {
    i32    pos;                 // cell index once bound, else -1
    Patch *patches;             // forward displacements to fill
    Site  *sites;               // forward edges' costs to fill (§6.6)
    u32    base;                // accumulator at binding
    u32    chain;               // the chain cost from here, once closed
    b32    closed;
};

enum : u8 { CTL_FUNC, CTL_BLOCK, CTL_LOOP, CTL_IF, CTL_ELSE, CTL_TRY };
enum : u8 { BT_EMPTY, BT_VAL, BT_TYPE };

// A control frame: the validator's, but for xframe. It stays small since
// a frame costs only two input bytes (`block 0x40`) and §5.5 bounds
// scratch per input byte. Heights and slots fit a u16 by the frame bound
// (see the hook contract).
struct Ctl {
    u8   op;                    // CTL_*
    u8   unreachable;           // operand stack is polymorphic
    u8   dead;                  // at push: entered while the parent was
                                //   unreachable or dead; xblock may also
                                //   set it. No hook runs inside
    u8   bt;                    // block type: BT_EMPTY none; BT_VAL one
                                //   result, of ValType `type`; BT_TYPE the
                                //   params and results of m->types[type]
    u16  height;                // operand entries below the frame's params
    u16  base;                  // home slot of entry `height`: the first
                                //   param or result (for an `if` without
                                //   params, the condition's slot)
    u16  nparams, nresults;     // ctl[0]: BT_TYPE, the function's type,
                                //   nparams 0 (its params are locals)
    u32  type;                  // BT_VAL: a ValType; BT_TYPE: a type index
    u32  stamp;                 // br_table: last instruction that checked it
    i32  inits;                 // M9: LocalInits.nundo at the push
    i32  xframe;                // translator: index of its own state for
                                //   the frame (label, if-site and 3.0
                                //   Catch entry), 0 for none yet
};
static_assert(sizeof(Ctl) <= 32);
static_assert(SWASHM_MAXPARAMS<=65535 && SWASHM_MAXRESULTS<=65535,
              "Ctl counts are u16");

// Non-defaultable locals (M9, §11.6): the validator's, a Vstate member
// (valid.cpp). set has one bit per local, on once the local holds a
// value: from the start for parameters and defaultable locals
// (vtdefaultable), else at a local.set or local.tee. A local whose bit
// turns on is appended to undo. Each frame records undo's length at its
// push (Ctl.inits); its else and its end clear the bits of the entries
// above that mark and truncate undo to it, since an initialization
// inside a block does not outlive it. Each set and each undo is O(1),
// and undo holds at most one entry per local.set or local.tee. local.get
// of a local whose bit is off is INVALID "uninitialized local". Both
// arrays live in scratch with the stacks; nothing else reads them.
struct LocalInits {
    u32 *set;                   // (nlocals + 31)/32 words
    i32 *undo;                  // local indexes, in the order set
    i32  nundo, capundo;
};

struct Xlat {                   // one function body, validator and translator
    Loader        *ld;
    swashm_Module *m;
    Err           *err;         // &ld->err
    Arena         *perm;        // ld->perm: the IR grows at perm->beg
    Arena         *scratch;     // ld->scratch: stacks and working state
    Code          *code;        // the function being translated

    // Set by the validator; the translator reads them, and may rewrite
    // only the location fields of opd entries and the xframe of ctl
    // entries (and dead, in xblock). Growth may move both stacks between
    // hooks.
    Operand       *opd;   i32 nopd, capopd;     // operand stack
    Ctl           *ctl;   i32 nctl, capctl;     // control stack, ctl[0] the
                                                //   function's frame
    ValType       *locals;      // parameters, then declared locals
    i32            nlocals;
    i32            stackbase;   // first operand slot: after the parameter
                                //   and local slots
    i32            top;         // home slot of the next push
    i32            wop;         // the instruction's WOP_ row
    i32            at;          // byte offset of its first byte in the input
    Operand        out;         // a hook's result location (see below)
    b32            plain;       // ld->plain

    // The translator's
    Cell           sink[8];     // emission target once perm is full (§3.4)
    Xstate        *t;           // the translator's own state
    Vstate        *v;           // the validator's own state
};


// Cross-file prototypes (§12.3). Functions not declared here are private
// to their file. Each lives in the file its comment names.

// reader.cpp: every reader records its first error in *r->err and then
// returns zeros, so callers check once per instruction or item. fail and
// failat record the first error only: at r->beg, at `at`, at a byte
// offset into the input, or for a bare Err at offset -1. Given a Reader
// they set r->beg = r->end so every loop ends. They return 0, so a
// reader can `return fail(...)`.
[[maybe_unused]] static i32 fail(Reader *, i32 status, char const *msg);
[[maybe_unused]] static i32 failat(Reader *, u8 *at, i32 status,
                                   char const *msg);
[[maybe_unused]] static i32 fail(Err *, i32 status, char const *msg);
[[maybe_unused]] static i32 failat(Err *, iz offset, i32 status,
                                   char const *msg);
[[maybe_unused]] static u32        readu32(Reader *);
[[maybe_unused]] static i32        reads32(Reader *);
[[maybe_unused]] static i64        reads33(Reader *);      // block types
[[maybe_unused]] static i64        reads64(Reader *);
[[maybe_unused]] static u64        readu64(Reader *);
[[maybe_unused]] static u8         readbyte(Reader *);
[[maybe_unused]] static u8        *readbytes(Reader *, i32 len);   // 0 if short
[[maybe_unused]] static Reader     readsub(Reader *, u32 len);     // bounded
[[maybe_unused]] static swashm_Str readname(Reader *);         // strict UTF-8

// types.cpp (M1 reader; M9 types adds concrete types). typegroups reads
// the type section (§4.2), filling each DefType's vals and sig, and
// returns 1, or 0 on error. canonfind is read-only, 0 if absent, its
// outside references resolved through map (the earlier groups' canons,
// 0 where unknown; map may be 0).
// canonbytes bounds the region bytes canonadd takes for all of a
// module's groups, each counted as new: the CanonTypes, displays, vals,
// sig, byid growth and alignment. canonadd runs after that sizing (§8.1)
// and cannot fail; it takes the map as canonfind's lookups of the group
// and of every earlier one left it, and registers only what they did not
// find, without looking again. canonhost interns a host type as a
// singleton final group, found exactly as canonfind finds a module's; it
// returns 0, with nothing changed, for a bad type, a full region, or
// 2^16 probes spent.
// Canonical value types (CV_*) convert: cvpublic to swashm_Type with
// store-relative ids, from one without CV_REC; cvcheck from a host's
// swashm_Type, 0 if it is not valid in the store; cvfromvt from a
// module's ValType, through inst->types.
// canonbound and canonhostbytes are the store-independent bounds of the
// region sizing functions (§3.8): canonbytes' per-type space with
// byid's growth amortized at 4 entries per type, for a module's types
// and for one host type of nvals values (with what canonhost borrows).
[[maybe_unused]] static b32 vtsub(swashm_Module *, ValType a, ValType b);
[[maybe_unused]] static i32 typegroups(Loader *, Reader *);
[[maybe_unused]] static CanonType *canonfind(swashm_Store *, swashm_Module *,
                                             i32 group,
                                             CanonType **map, i64 *budget);
[[maybe_unused]] static iz canonbytes(swashm_Store *, swashm_Module *);
[[maybe_unused]] static iz canonbound(swashm_Module *);
[[maybe_unused]] static iz canonhostbytes(i32 nvals);
[[maybe_unused]] static CanonType *canonadd(swashm_Store *, swashm_Module *,
                                            i32 group, CanonType **map);
[[maybe_unused]] static CanonType *canonhost(swashm_Store *,
                                             swashm_Type *params, i32 np,
                                             swashm_Type *results, i32 nr);
[[maybe_unused]] static swashm_Type cvpublic(u64 cv);
[[maybe_unused]] static u64         cvform(swashm_Type);
[[maybe_unused]] static u64         cvcheck(swashm_Store *, swashm_Type);
[[maybe_unused]] static u64         cvfromvt(ValType, CanonType **types);

// types.cpp, M9 (§11.6). readvaltype, readreftype and readheaptype
// decode 3.0's valtype, reftype and heaptype (BV §1.5) as the
// reference's decode.ml does, s7 and s33 included, for every reader of a
// type under FUNCREFS: types.cpp's type section; module.cpp's imports,
// tables, globals, element segments and constant expressions;
// valid.cpp's locals, block types, select t and ref.null. A heap type
// comes back as (ref null ht). An error is MALFORMED with the
// reference's message, recorded in *r->err, and returns 0. A concrete
// type's index is not checked (each caller reports "unknown type" in its
// own phase); one past VT_MAXINDEX is clamped to it. exn and noexn need
// EXCEPTIONS in features; GC heap types (any, eq, i31, struct, array,
// none) are LIMIT "unsupported feature: gc" (§5.6) in the readers
// themselves, without GC in features. Without FUNCREFS, callers keep
// their own 2.0 readers, whose messages differ by context, so 2.0's
// verdicts and messages stay exactly as they are (§11). In types,
// cvcheck accepts from M9 a reference with SWASHM_NONNULL, and
// SWASHM_CONCRETE with an id below s->ntypes naming a function type.
// cvsub is subtyping of canonical value types in store s: equal codes
// and ids, VT_NULLABLE only where b has it, the abstract hierarchy as in
// vtsub, and concrete function types by canonsub (s->byid). For import
// matching of an immutable global's type (§8.2). Table element types
// and mutable globals compare canonical types for equality, the same
// as cvsub both ways since canonical types are unique in a store, and
// host values go through cvword and canonsub.
[[maybe_unused]] static ValType readvaltype(Reader *, u32 features);
[[maybe_unused]] static ValType readreftype(Reader *, u32 features);
[[maybe_unused]] static ValType readheaptype(Reader *, u32 features);
[[maybe_unused]] static b32     cvsub(swashm_Store *, u64 a, u64 b);

// module.cpp: the whole of swashm_load past argument checks: on failure
// *perm is unchanged. It sets m->ndatas from the data count section,
// before the code section; runs the FP canary; and calls linkcode for
// every Code after the code section. In SWASHM_TEST builds it takes
// Loader.plain from testhooks.plain and records every load's work in
// testwork (swashm_test.h).
[[maybe_unused]]
static swashm_Load loadmodule(Arena *perm, Arena scratch, swashm_Str wasm,
                              swashm_LoadConfig);

// valid.cpp: one code section entry, after its size: decodes the locals,
// then validates and translates the body through the hooks below.
// Errors are in ld->err.
[[maybe_unused]] static void validfunc(Loader *, i32 funcidx, Reader *body,
                                       Code *);
// vstackat (M14, debug.cpp's swashm_debugstack) validates and translates
// a body again, into a throwaway Code, up to the instruction at offset
// at, and returns the operand stack there, n entries in *ld->perm, top
// the next push's slot; 0 if the body fails or ends first.
[[maybe_unused]] static Operand *vstackat(Loader *, i32 funcidx,
                                          Reader *body, i32 at, i32 *n,
                                          i32 *top);

// valid.cpp → valid_simd.cpp. vbegin checks a fixed-signature row's
// operand types against the stack top (recording a type error), and sets
// x->wop, x->at and x->out for a hook; it returns whether a hook may run.
// vdone then pops the row's operands and pushes its result, located at
// x->out. vmemarg reads a memarg whose alignment exponent may be at most
// maxalign, and checks the memory.
struct Memarg { u64 offset; u32 mem; };
[[maybe_unused]] static b32    vbegin(Xlat *, i32 wop);
[[maybe_unused]] static void   vdone(Xlat *, i32 wop);
[[maybe_unused]] static Memarg vmemarg(Xlat *, Reader *, i32 maxalign);

// valid_simd.cpp: one 0xFD instruction, after its u32 opcode; valid.cpp
// calls it only when SWASHM_F_SIMD is enabled.
[[maybe_unused]] static void validsimd(Xlat *, Reader *, u32 code);

// valid.cpp → xlat.cpp: the translator hooks, revised by the lead's
// review (§12.3, §17): the validator owns types, the translator owns
// locations. M0's null translator obeys this contract, so M1 validates
// against it unchanged.
//
// Ownership
// - The validator owns the operand and control stacks in Xlat. It checks
//   types, pops operands, pushes results, and sets every entry's type and
//   home slot (slot = depth, §6.3), in unreachable code too.
// - The translator owns locations: Operand.kind, local, above, below and
//   imm, and Ctl.xframe, which indexes the translator's own state for the
//   frame (label, if-site, Catch entry); xblock may also set its
//   frame's dead. At any hook it may rewrite the location of any entry,
//   for example when it materializes aliases, but never a type, a slot
//   or a stack height.
// - The frame bound: the validator records LIMIT "function frame too
//   large" when a push would take top past SWASHM_MAXFRAME, live or not,
//   so every slot, base and height fits a u16; likewise for the scratch
//   slots above top that an instruction's translation may take, taken or
//   not (the dot products, br_on_cast), so that the verdict is the same
//   however it's translated. The translator checks what else it adds
//   beyond the pushes the same way: frame padding (xbegin) and a catch's
//   values (xpeak).
//
// When hooks run
// - Only in live code: no error is pending, the innermost frame is
//   neither unreachable nor dead, and the instruction passed every check
//   (immediates, indexes, labels, operand types). In unreachable or dead
//   code no hook runs, and every entry the validator pushes is E_TEMP.
// - Exceptions: xelse and xend run whenever their frame is not dead, even
//   when it became unreachable, since its label may still be a target.
//   They must not read operands then (ctl->unreachable). xbegin runs once
//   before the body, and xfinish once after it unless an error is set.
// - Exactly one hook per instruction in live code, so the translator
//   counts fuel per hook (§6.6): block, loop, else, end and try_table are
//   free; every other instruction costs 1, `if` included.
// - Hooks may run in code the translator knows is dead though the
//   validator does not (after a label no edge reaches). It emits nothing
//   there; E_TEMP results are always acceptable.
//
// Timing
// - Before each hook the validator sets x->wop, x->at, and x->out to
//   {kind E_TEMP, local 0, imm 0}.
// - A hook runs after the instruction's operand types are checked and
//   before the validator pops them, so its operands are the top entries,
//   where it reads their locations. The validator then pops them and
//   pushes the results with their types and home slots.
// - A single result takes its location from x->out: E_TEMP when the
//   translator emitted code writing the home slot, E_LOCAL with out.local
//   for an alias, E_CONST with out.imm for a pending constant. The
//   validator copies kind, local and imm. Results of calls and blocks,
//   and multiple results, are always E_TEMP.
// - A local's aliases are linked (xrefpush), so a hook releases each one
//   that its instruction pops (xrelease), but for an operand that it
//   leaves as the result, x->out its location: the push, which takes the
//   operand's place, releases that.
//
// Which hook each instruction calls
//   nop                    xsimple(x, IR_NONE, 0, 0, VT_BOT)
//   drop                   xsimple(x, IR_NONE, 1, 0, VT_BOT)
//   select, select t       xsimple(x, IR_SELECT, or IR_SELECTV for v128,
//                            3, 1, t); SELECT is ACCPUT, and SELECT_AC
//                            reads r.c from acc after a producer of it
//                            (§6.10 row 8f)
//   SIMPLE rows            xsimple(x, row irop, npop, npush, result type,
//                            VT_BOT when none); IR_RETYPE for the
//                            reinterpretations, whose result may keep the
//                            operand's location
//   ref.is_null            xsimple(x, IR_I64EQZ, 1, 1, VT_I32)
//   ref.as_non_null (M9)   xsimple(x, IR_REFASNN, 1, 1, the operand's type
//                            made non-null): the translator emits REFASNN
//                            on the operand, and the result may keep the
//                            operand's location, as IR_RETYPE's does
//   *.const                xconst(x, type, lo, hi): lo the slot bits (i32
//                            and f32 zero-extended); a v128's 16 LE bytes
//                            are lo (bytes 0-7) and hi (8-15)
//   ref.null               xconst(x, reference type, 0, 0)
//   local.get, set, tee    xlocal(x, WOP_LOCALGET/SET/TEE, index); tee's
//                            result may be E_LOCAL or E_TEMP; a zero
//                            constant set to a declared local before the
//                            first cell, at the top level, emits nothing
//                            (entry zeroed it, §6.4 rule 7)
//   global.get, set        xglobal(x, WOP_GLOBALGET/SET, index)
//   memarg loads, stores   xmem(x, row irop, memidx, offset)
//   memory.size, grow      xmisc(x, IR_MEMSIZE or IR_MEMGROW, memidx, 0)
//   table.get ... fill     xmisc(x, row irop, table, 0)
//   memory.init            xmisc(x, IR_MEMINIT, data, memidx)
//   memory.copy            xmisc(x, IR_MEMCOPY, dst memidx, src memidx)
//   memory.fill            xmisc(x, IR_MEMFILL, memidx, 0)
//   table.init             xmisc(x, IR_TABLEINIT, elem, table)
//   table.copy             xmisc(x, IR_TABLECOPY, dst table, src table)
//   data.drop, elem.drop   xmisc(x, IR_DATADROP or IR_ELEMDROP, index, 0)
//   ref.func               xmisc(x, IR_REFFUNC, funcidx, 0); under
//                            FUNCREFS its result is (ref $t), t the
//                            function's type (vtref), else funcref
//   unreachable            xmisc(x, IR_TRAP, SWASHM_TRAP_UNREACHABLE, 0),
//                            then the frame becomes unreachable
//   call                   xcall(x, WOP_CALL, funcidx, 0): the arguments
//                            on top; results E_TEMP from the first
//                            argument's slot
//   call_indirect          xcall(x, WOP_CALLINDIRECT, typeidx, table): the
//                            arguments, then the i32 index on top
//   return_call, return_call_indirect (3.0)
//                          xcall(x, WOP_RETURNCALL or
//                            WOP_RETURNCALLINDIRECT, ...) as call and
//                            call_indirect; then the frame becomes
//                            unreachable. A TCALL whose arguments are
//                            the aliases of locals 0, 1, ... in order
//                            names base 0 and copies none (§6.4 rule 8)
//   call_ref, return_call_ref (M9)
//                          xcall(x, WOP_CALLREF or WOP_RETURNCALLREF,
//                            typeidx, 0): the arguments, then the
//                            (ref null $t) on top; results as call's;
//                            return_call_ref then makes the frame
//                            unreachable
//   block, loop, if        xblock(x, ctl), below
//   else                   xelse(x, ctl), below
//   end                    xend(x, ctl), below
//   br, br_if              xbr(x, WOP_BR or WOP_BRIF, target)
//   br_on_null, br_on_non_null (M9)
//                          xbr(x, WOP_BRONNULL or WOP_BRONNONNULL, target)
//   br_table               xbrtable(x, targets, n)
//   return                 xreturn(x)
//   try_table (M10)        xtry(x, ctl, clauses, n), below, instead of
//                            xblock; its end is xend's, ctl->op CTL_TRY
//   throw (M10)            xthrow(x, WOP_THROW, tag): the tag's params on
//                            top; then the frame becomes unreachable
//   throw_ref (M10)        xthrow(x, WOP_THROWREF, 0): the exnref on top;
//                            then the frame becomes unreachable
//   0xFD, but v128.const   xsimd(x, row irop, imm, memidx, offset), as
//                            xsimple: imm points at the lane byte or the
//                            16 shuffle bytes, else 0
//
// Control
// - block, loop, if: the validator checks the params (and the i32
//   condition of `if`), retypes the params in place to the block type's
//   params, keeping their locations, and pushes the Ctl: zeroed, then op,
//   bt, type, nparams, nresults, height (the entries below the params),
//   base (the home slot of entry height: the first param's, or for an
//   `if` without params the condition's), and dead (the parent is
//   unreachable or dead). Unless dead it calls xblock, with the condition
//   of `if` still on top; then it pops the condition. For CTL_IF the
//   translator must leave every param E_TEMP, since the else arm
//   restarts from the params as temps.
// - else: the validator checks the results against the stack, calls
//   xelse unless the frame is dead (the results on top when reachable),
//   pops down to the height, pushes the params as E_TEMP in their home
//   slots, and sets op = CTL_ELSE and unreachable = 0.
// - end: the validator checks the results, calls xend unless the frame is
//   dead (the results on top when reachable), pops the results and the
//   Ctl, and pushes the results as E_TEMP from base. An IF frame without
//   else needs params = results; its false edge carries the params at
//   base. The function's final end calls xend on ctl[0], CTL_FUNC.
// - br: xbr with the label's values on top (a loop's params, else the
//   results); then the frame becomes unreachable.
// - br_if: xbr with the condition on top, the values below; then the
//   validator pops the condition. The values stay, retyped to the label's
//   types, keeping their locations.
// - br_on_null (M9): xbr with the reference on top, the label's values
//   below it; the branch is taken on null. Then the validator retypes
//   the values to the label's types and the reference to its non-null
//   type, all in place, keeping their locations: the fall-through.
// - br_on_non_null (M9): xbr with the reference on top, which is also
//   the label's last value (the label ends in a non-null reference);
//   the branch is taken on non-null. Then the validator pops the
//   reference and retypes the values below it to the label's other
//   types, in place.
// - br_table: xbrtable with targets[0 .. n), the default last, repeats
//   allowed, and the i32 index on top; then the frame becomes unreachable.
// - return: xreturn with the function's results on top; then unreachable.
// - Pointers into the stacks (Ctl *, targets, x->opd, x->ctl) are valid
//   only during the hook: identify frames by index (ctl - x->ctl).
// - The validator zeroes each Ctl at push; the translator sets xframe in
//   xblock when it keeps state for the frame. Dead frames have no xblock,
//   and no hook sees them.
// - Before xbegin the validator sets x->code, c->funcidx, c->typeidx,
//   x->locals, x->nlocals, x->stackbase, x->top and x->at (the body's
//   first byte), and pushes ctl[0]: CTL_FUNC, BT_TYPE with the function's
//   type index, nparams 0, the function's nresults, height 0 and base
//   stackbase. xbegin sets the Code's slot fields (pslots, rslots, zfrom,
//   zcount) and ctl[0]'s xframe.
// - xfinish runs after the final end, unless an error is set: it
//   verifies the IR and finishes the Code (ir, len, cost, frameslots,
//   offmap). Linking waits until every body is done, since call variants
//   depend on callees' locals: module.cpp then calls linkcode per Code.
//
// Errors and budgets
// - Hooks never fail: they record errors with failat(x->err, x->at, ...),
//   which keeps only the first, and return. The validator checks x->err
//   once per instruction.
// - The translator charges nothing to x->ld->work (§5.5), which the
//   validator checks after every instruction: the pushes of the entries
//   that it scans have paid. What it does depends on x->plain, and no
//   verdict may.
// - x->plain selects plain translation (§6.12).
// - In 3.0, xbr also serves the br_on_* family (br_on_null and
//   br_on_non_null from M9); try_table has its own hook, xtry, and
//   throw and throw_ref xthrow (M10, valid_exn.cpp below).
[[maybe_unused]] static void xbegin(Xlat *, Code *, DefType *,
                                    ValType *locals, i32 nlocals);
[[maybe_unused]] static void xsimple(Xlat *, i32 irop, i32 npop, i32 npush,
                                     ValType result);
[[maybe_unused]] static void xlocal(Xlat *, i32 wasmop, u32 index);
[[maybe_unused]] static void xglobal(Xlat *, i32 wasmop, u32 index);
[[maybe_unused]] static void xconst(Xlat *, ValType, u64 lo, u64 hi);
[[maybe_unused]] static void xblock(Xlat *, Ctl *);
[[maybe_unused]] static void xelse(Xlat *, Ctl *);
[[maybe_unused]] static void xend(Xlat *, Ctl *);
[[maybe_unused]] static void xbr(Xlat *, i32 wasmop, Ctl *target);
[[maybe_unused]] static void xbrtable(Xlat *, Ctl **targets, i32 n);
[[maybe_unused]] static void xreturn(Xlat *);
[[maybe_unused]] static void xcall(Xlat *, i32 wasmop, u32 index, u32 table);
[[maybe_unused]] static void xmem(Xlat *, i32 irop, u32 memidx, u64 offset);
[[maybe_unused]] static void xmisc(Xlat *, i32 irop, u32 a, u32 b);
[[maybe_unused]] static void xfinish(Xlat *);

// xlat_simd.cpp: the hook for every 0xFD instruction but v128.const.
[[maybe_unused]] static void xsimd(Xlat *, i32 irop, u8 *imm, u32 memidx,
                                   u64 offset);

// valid.cpp → valid_exn.cpp (M10, §11.7): throw, throw_ref and
// try_table, after the opcode byte, under EXCEPTIONS (wasmops rows of
// class WC_EXN). It decodes the immediates, checks them and the operand
// types, and calls the hooks below, with the timing above.
//
// try_table: the validator decodes the block type and the clauses,
// resolving each clause's label in the context outside the try_table
// (as the spec does: label 0 is the try_table's parent), checks each
// clause's values against its label's types (the tag's params, then for
// the _ref kinds (ref exn)), then pushes the Ctl as for a block, op
// CTL_TRY, and unless the frame is dead calls xtry with the clauses in
// order, each target as an index into x->ctl. clauses lives in scratch
// and is valid during the hook only. xtry may emit the materialization a
// block's entry needs, opens the frame's label, and records the Catch
// entry, its start the cell after anything it emitted, and the clauses'
// branch cells, linked into their labels' patch chains (Patch.origin 0).
// xend on a CTL_TRY frame closes the entry's range at the end of the
// body's IR, before anything xend emits for the frame's own label.
// throw and throw_ref: xthrow emits THROW base, tag, its payload
// materialized from base like call arguments, or THROWREF src.
struct TryClause {
    u8  kind;                   // CL_*
    u32 tag;                    // CL_CATCH, CL_CATCHREF: the tag index
    i32 target;                 // the label's frame: an index into x->ctl
};
[[maybe_unused]] static void validexn(Xlat *, Reader *, i32 wop);
[[maybe_unused]] static void xtry(Xlat *, Ctl *, TryClause *clauses, i32 n);
[[maybe_unused]] static void xthrow(Xlat *, i32 wasmop, u32 tag);

// xlat.cpp → xlat_simd.cpp: the translator internals xsimd uses (M2 xlat
// writes them, M3 simdx calls them). xtick counts one non-free
// instruction (§6.6); xsimd, being the hook, calls it once. xread
// returns the slot to read operand k from (0 the top), materializing a
// pending constant into its home slot, v128 handles included; an alias
// reads its local. xemit appends an instruction of irop's format, its
// cells zeroed but cell 0, and returns cell 0, handling a full perm (the
// sink), the offset map and the retarget candidate. xsimd writes a
// single result to its home slot, the deepest popped operand's or x->top
// if it pops none, and leaves x->out E_TEMP.
[[maybe_unused]] static void  xtick(Xlat *);
[[maybe_unused]] static u16   xread(Xlat *, i32 k);
[[maybe_unused]] static Cell *xemit(Xlat *, i32 irop);

// Also for xsimd (M3 simdx, additive): xrelease drops operand e's alias,
// if it is one, once the instruction consuming it is emitted, since the
// validator pops it after the hook; xpeak records that the IR touches
// the slots below n, for frameslots, LIMIT past SWASHM_MAXFRAME: xsimd
// calls it with x->top before reading, then with its result's end.
[[maybe_unused]] static void  xrelease(Xlat *, Operand *e);
[[maybe_unused]] static void  xpeak(Xlat *, i32 n);

// verify.cpp: verify checks one function before linking (§6.13); irlen
// is an instruction's length in cells, 0 if malformed or past avail;
// linkcode rewrites op numbers to labels[op], CALL code indexes to
// Code *, and picks call variants (CALLZ0, CALLZ4) by the callee and,
// unless plain (§6.12), the LINKED ops: I32LOAD8UBRTABLE for an
// I32LOAD8U followed by a BRTABLE indexed by its r.d, and COPYCOPY for a
// COPY followed by a COPY. The first runs its load, then the BRTABLE
// after it on the loaded value, which also stays in r.d: a jump to the
// BRTABLE, or a refuel there, reads the slot. COPYCOPY runs both COPYs,
// in order.
[[maybe_unused]] static b32  verify(swashm_Module *, Code *, Arena scratch);
[[maybe_unused]] static i32  irlen(Cell *, i32 avail);
[[maybe_unused]] static void linkcode(swashm_Module *, Code *,
                                      void *const *labels, b32 plain);

// numeric.cpp: the FP contraction canary (§7.8): nonzero if a*b + c
// fused in the helpers the handlers use.
[[maybe_unused]] static b32  fpcontracts();

// interp.cpp. run() must stay one out-of-line function, emitted even
// before anything calls it: the frame and dispatch gates read it.
// callhost runs a host function for run(), with x->r synced: caller is
// 0 when inst is &store->hostinst, and resumed comes from x->resumehost
// and x->resumeip. It takes run()'s fuel register and folds it into
// x->fuel for the host. It returns the register's next slice, >= 0, if
// f returned SWASHM_OK, else ~status, < 0, with the register folded.
[[gnu::noinline, gnu::used]]
static i32  run(swashm_Exec *, void *const **labels);  // §7.1
[[gnu::noinline]]
static i64  callhost(swashm_Exec *, swashm_Func *, u64 *args, i64 fuel);
[[gnu::noinline]]
static void zeroslots(u64 *, i32 n);    // never a libc call (§6.7)

// debug.cpp (M14): the debug hook's events, out of line and cold, with
// x->r synced, none of them in run(). dbgrun follows run() in enter for
// an exec with a hook, or a PROBE's stop, DBG_PROBE (h_debug.inc): it
// serves the stops and failures run() returned, the probes, fuel stops
// and faults, and runs on while the hook lets it, returning the status
// to settle. dbgfuel serves what x->fuel can't pay outside run(), a throw
// (unwind) or what x owes before a host call (hostowed): OK once the
// hook brought need and what x owes, else OUTOFFUEL. dbgthrow
// precedes an exception's unwinding. Both return SWASHM_OK to go on, else
// SWASHM_INTERRUPTED: an abort (dbgabort), the call to end.
// dbgsettle settles x's debug state as activation d ends (enter).
// dbgoffset: the offset of a debug module's instruction holding a cell
// of c, by binary search of its sites, for swashm_backtrace (M16: the
// probes' entries made the offset map's linear decode longer).
enum : i32 { DBG_PROBE = 1000 };    // run()'s status for a PROBE's stop
[[gnu::noinline]] static i32  dbgrun(swashm_Exec *, i32 status);
[[gnu::noinline]] static i32  dbgfuel(swashm_Exec *, i64 need);
[[gnu::noinline]] static i32  dbgthrow(swashm_Exec *, swashm_Tag *,
                                       u64 *payload, b32 caught);
[[maybe_unused]] static void dbgsettle(swashm_Exec *, i32 d);
[[maybe_unused]] static iz   dbgoffset(swashm_Module *, Code *, i64 cell);
[[gnu::noinline]]
static void tailentry(u64 *, u64 *, Code *);    // nor this (§11.1);
                                                // src == fp moves nothing

// store.cpp: memgrow and tablegrow return the old size, or -1. They only
// allocate, repeating the limit check as a backstop, and never charge:
// the MEMGROW and TABLEGROW handlers check the limits (the maximum, the
// conf caps) first, then charge (§6.6), then call them. funcword says
// whether w is a valid funcref word, null or a function s made (§4.7:
// by its registration, never by its bytes). cvword says whether w is a
// valid word of canonical type cv in s (M9): null only where nullable,
// a funcref word of a function whose type is a subtype of a concrete cv
// (canonsub), an externref in its encoding, and from M10 an exnref or
// (ref exn) word that exnget accepts in s's heap (noexn: null only); for
// callhostfn's results and a stopped call's arguments (interp.cpp's
// hostref), and for the API's values. funcclean nulls the function words
// of n values of types sig in slots that funcword rejects, for the raw
// paths to the host.
[[maybe_unused]] static i64 memgrow(swashm_Store *, swashm_Memory *, u64 pages);
[[maybe_unused]] static i64 tablegrow(swashm_Store *, swashm_Table *, u64 n,
                                      u64 init);
[[maybe_unused]] static b32 funcword(swashm_Store *, u64 w);
[[maybe_unused]] static b32 cvword(swashm_Store *, u64 cv, u64 w);
[[maybe_unused]] static void funcclean(swashm_Store *, swashm_Type *sig,
                                       i32 n, u64 *slots);

// instance.cpp
[[maybe_unused]]
static swashm_Result instantiate(swashm_Exec *, swashm_Module *,
                                 swashm_Extern *imports, iz nimports);
// instancebound: a store-independent upper bound of one instantiation's
// region bytes (§3.8): planbytes with the store's shared lists amortized
// and plan's back temporaries; never below planbytes plus them, summed
// with swashm_storebytes and every earlier bound in the store.
// instancefits: whether a store of that config takes the module's own
// memories and tables at their initial sizes (plan's SWASHM_LIMIT).
[[maybe_unused]] static iz instancebound(swashm_Module *, b32 hooked);
[[maybe_unused]] static b32 instancefits(swashm_Module *, swashm_Config *);

// api.cpp: the one way into run() from the host side. x->r.inst starts
// as f->inst for a Wasm function, &store->hostinst for a host function.
[[maybe_unused]] static i32  invoke(swashm_Exec *, swashm_Func *, u64 *args);

// exn.cpp (M10, §11.7): the exception heap, the throw routine and the
// collector. exnget, exnclass, exnhandle and exnpayload are above, with
// the heap.
//
// unwind is the one throw routine: run() reaches it at its unwinding
// exit for THROW (UW_THROW: the payload at fp + ri.d, the tag
// inst->tags[ri.i]), THROWREF (UW_THROWREF: the word at fp[r.a]) and a
// host function's SWASHM_EXCEPTION (UW_HOST: the word in x->exn), with
// x->r synced, ip at the throwing instruction or the host call, and
// run()'s fuel register folded into x->fuel. It searches, paying as it
// goes, makes room, charges and commits, in that order (§11.7), and only
// the commit changes program state. A host call made by a tail call (the
// label at x->r.ip is TCALLX's, TCALLI's, TCALLI64's or TCALLR's, from
// run(0, &labels)) searches from the caller's frame. It returns:
//   SWASHM_OK          caught: x->r.ip, fp, rec and inst are the
//                      landing's, the clause's values written, x->exn 0;
//                      run() reloads its registers and the memory pair
//                      from them and dispatches
//   SWASHM_EXCEPTION   uncaught: x->exn holds the handle, the call's
//                      Result.exn
//   SWASHM_OUTOFFUEL   the search so far, or the landing's charge, can't
//                      be paid: what there was has gone to the search,
//                      x->need is what is still unpaid, and nothing else
//                      changed. The landing's charge is paid whole or
//                      not at all, so x->fuel may have some of it
//   SWASHM_INTERRUPTED an interrupt was pending, before the search or
//                      between two of its frames: those searched paid,
//                      and nothing else changed. For UW_HOST in a nested
//                      activation only once host throws charged a slice
//                      (x->intwait) since it was found, this one's
//                      search so far included
//   SWASHM_TRAP        x->trap: NULLEXN for a null throw_ref, INTERNAL
//                      for a word exnget rejects
//   SWASHM_OOM         no room for an object, even after collecting
// For every status but OK, x->r is as run() synced it, at the throw.
// The charge is taken from x->fuel directly, as a refill. A resumable
// stop (OUTOFFUEL or INTERRUPTED in the bottom activation) keeps the
// search as far as it came (x->landing), and the rerun goes on from
// there: run()'s, or for UW_HOST, which sets x->rethrow, runpay's. Any
// other outcome drops it. x->debt may be left with any status but OK, for
// runpay (api.cpp).
//
// exnnew makes an object of tag t holding t's parameter slots from
// payload, already checked, and returns its handle, or 0 when the heap
// has no room without collecting: it never collects, so no word the
// host holds is invalidated (swashm_newexn). collect runs a whole
// collection of s's heap from its exact roots and returns its work
// (unwind adds work / EXN_WORKFUEL to the throwing exec's debt). Every
// frame of every exec in s must be at a pause point: true inside unwind
// and inside any host function. exnpin appends a host-made handle to
// the pins, which are roots; callhostfn saves the pin count before a
// host function runs and restores it after. exnroot registers a traced
// global or table (exactly one of g and t nonzero) as a store-wide root
// for life: store.cpp's swashm_newglobal and swashm_newtable, and
// instance.cpp for a module's own traced globals and tables (imported
// ones were registered by their maker). exnpin and exnroot return 0 on
// a full region, changing nothing; exnrootbytes is the region space
// exnroot needs for ng more globals and nt more tables, for
// instantiate's one-shot sizing (§8.1), after which they cannot fail.
// exnrootbound is exnrootbytes' store-independent bound, amortized at 4
// entries per global and table (§3.8). exnbound bounds the region a
// heap takes over the store's life, for swashm_exnbytes: -1 for a bad
// argument. exnsettle collects, charging nothing, when allocated has
// passed the threshold; api.cpp's invoke calls it at an outermost call
// of a Wasm function with nothing running in the store, the call's
// arguments typed by t. exnhostret collects where a host function
// called from Wasm returns with status (interp.cpp's callhostfn), its
// results at args, typed by t, roots when status is OK, and has the exec
// pay.
// catchat is the innermost Catch of c holding cell, or 0, adding the
// closed ones it passes to *passed; refmapat the map of c at cell, or 0
// (§11.7's tables, above). swashm_testcollect (swashm_test.h) is
// exn.cpp's too.
enum : i32 { UW_THROW, UW_THROWREF, UW_HOST };
[[maybe_unused]] static i32     unwind(swashm_Exec *, i32 how);
[[maybe_unused]] static u64     exnnew(swashm_Store *, swashm_Tag *,
                                       u64 *payload);
[[maybe_unused]] static i64     collect(swashm_Store *);
[[maybe_unused]] static b32     exnpin(swashm_Store *, u64 w);
[[maybe_unused]] static b32     exnroot(swashm_Store *, swashm_Global *g,
                                        swashm_Table *t);
[[maybe_unused]] static iz      exnrootbytes(swashm_Store *, i32 ng, i32 nt);
[[maybe_unused]] static iz      exnrootbound(i32 ng, i32 nt);
[[maybe_unused]] static iz      exnbound(i64 live, i32 slots, i64 roots);
[[maybe_unused]] static void    exnsettle(swashm_Store *, CanonType *t,
                                          u64 *args);
[[maybe_unused]] static void    exnhostret(swashm_Exec *, CanonType *t,
                                           u64 *args, i32 status);
[[maybe_unused]] static Catch  *catchat(Code *, i32 cell, i64 *passed);
[[maybe_unused]] static RefMap *refmapat(Code *, i32 cell);

// exn.cpp → gc.cpp and back (M11, §11.8): an exception collection in a
// store whose type table has a GK_EXN field (GcHeap.exnfields) runs one
// joint mark to a fixpoint. After marking its own roots it calls
// gcexntrace: a mark of the GC heap (in the GC reserve, no compaction,
// §11.8's candidate rules) from the GC roots EXCLUDING exception
// payloads, calling exnmarkword on every exnref field of a marked
// object, returning its work, which exncollect adds to its own, once
// both heaps' worklists are empty. exnmarkword marks the exception a
// word names, if exnget accepts it, and traces it as exncollect's own
// roots are: its exnref payload slots likewise, its GC-traced payload
// slots through gcexnmark, which marks into the same GC mark. Every
// marked exception's GC payload words go through gcexnmark, so a cycle
// through both heaps that nothing reaches dies.
[[maybe_unused]] static void exnmarkword(swashm_Store *, u64 w);

// GC (M11, §11.8). The contract's text there governs where it is more
// exact.
//
// types.cpp. vtgctraced: is a value of type t traced in a GC module
// (gcmodule)? exnref and (ref exn), and any, eq, struct, array, extern
// and a concrete struct or array type, nullable or not; not i31, none,
// noextern, noexn, func, nofunc or a concrete function type. For the
// translator's exact maps (CodeGc), the verifier and m->typepats.
// cvgctraced likewise for a canonical value type in s, for the
// collectors (exception payloads by tag type, globals, tables) and the
// registration of globals and tables (gcroot). Of a CanonType it takes
// one of the cvs, never of the vals: a position names no type of s, and
// a value taken for untraced keeps its old word when its object moves.
// vtbarrier (M12): may a value of type t be a young object's word, so
// that a store of it into an object, a global or a table needs the write
// barrier? vtgctraced's types but exn's; the translator picks the
// barrier forms by it.
[[maybe_unused]] static b32 vtgctraced(swashm_Module *, ValType t);
[[maybe_unused]] static b32 cvgctraced(swashm_Store *, u64 cv);
[[maybe_unused]] static b32 vtbarrier(swashm_Module *, ValType t);

// types.cpp. canontab makes s's type table (GcHeap.tab) with the box's
// record at GC_BOXREC if it has none, and is a no-op once it has: every
// GC instantiation calls it in phase 2, beside gcinit, since a GC module
// without struct and array types makes no record but may box an
// externref. canonbytes (so plan's sizing) and canonbound count it for
// every GC module (M11 types' contract change).
[[maybe_unused]] static void canontab(swashm_Store *);

// valid.cpp → valid_gc.cpp: every GC opcode (WC_GC: 0xFB and ref.eq),
// after the opcode, under GC. validgc decodes the immediates, checks
// them and the operand types with valid.ml's messages, and calls the
// hooks below with the timing above. module.cpp → valid_gc.cpp:
// consttype types one top-level instruction of a constant expression
// of a GC module, row with immediates x and y as module.cpp's walker
// decoded them (y: array.new_fixed's count, else 0), on stack[0..*n),
// cap entries at most: it returns 0 having popped and pushed, or the
// message of the instruction's type error. module.cpp keeps constness
// and the errors' order, and uses consttype for every row of a GC
// module's constant expressions, its own typing elsewhere.
[[maybe_unused]] static void validgc(Xlat *, Reader *, i32 wop);
[[maybe_unused]] static char const *consttype(swashm_Module *, i32 row,
                                              u64 x, u64 y, ValType *stack,
                                              i32 *n, i32 cap);

// valid_gc.cpp → xlat_gc.cpp: the GC hooks. xgc serves every GC
// instruction but the casts, a its type index (0 for none), b its
// second immediate: a field index, array.new_fixed's count, a data or
// element segment, array.copy's source type, else 0. xcast serves
// ref.test and ref.cast (wop, from the 0xFB rows), from the operand's
// type to the target. xbrcast serves br_on_cast and br_on_cast_fail,
// target the label's frame, as xbr's; the branch carries to, the fall
// through from minus to, as valid.ml types them.
[[maybe_unused]] static void xgc(Xlat *, i32 wop, u32 a, u32 b);
[[maybe_unused]] static void xcast(Xlat *, i32 wop, ValType from,
                                   ValType to);
[[maybe_unused]] static void xbrcast(Xlat *, i32 wop, Ctl *target,
                                     ValType from, ValType to);

// gc.cpp: the GC heap.
//
// gcinit gives s its cage, replacing the stand-in (gcnocage): the
// GC_PAD bytes below top and their reserve, GC_PAD + gcreserve(GC_PAD)
// region bytes, with ext = limit = GC_PAD. instance.cpp runs it at the
// first instantiation of a module with records (m->gcrecords), which
// instancebound and planbytes count, after phase 2's a->end = end
// (plan()'s back borrow closed) and before initglobals; gcalloc and
// gcnew run it at a store's first allocation otherwise. It returns 0 on
// a full region, changing nothing; once done it does nothing and
// returns 1.
//
// gcalloc is run()'s slow path (its collecting exit), reached when ext +
// size passes limit (always, before the cage: it makes it first, or
// fails SWASHM_OOM), or with size 0 from a bulk op (M12). M11: collect
// first if the trigger would pass, then raise limit (and the claim, the
// region's end) as far as the trigger, the region, gcmax and GC_MAXEXT
// allow, at least to ext + size when that fits; else collect once and
// retry. M12 (§11.8): a minor collection when anything is young, then
// a major one when old passes the trigger; the claim as far as the
// trigger + young, limit as far as old + young within it, each at least
// ext + size when that fits; else a major collection (if this call ran
// none) and a retry. It adds the work / GC_WORKFUEL to x->debt. Then
// the handler reruns, and its charge pays the object's bytes and (its
// debt path) the debt before it writes. It returns SWASHM_OK, or
// SWASHM_OOM when size does not fit even after a collection, which ends
// the call, once runpay (api.cpp) has the debt paid, and leaves the
// store usable. x->r is synced, every frame of every exec in s is at a
// pause point, and x->gc is the cage's state (gcleave and gcenter
// inside).
//
// gcnew makes an object outside run(): for constant expressions and
// eager element segments (instance.cpp). rec its record, len an array's
// length; the header written, every byte after it zero. It never
// collects, so every word the caller holds stays valid; its bytes count
// toward the trigger, and it claims exactly what its object needs (and
// the cage first, gcinit, if s has none). It returns the word, or 0
// when the region has no room. gccollect runs a
// whole collection from the exact roots (the slots of a call in
// progress excluded, a host call's argument copy, which callhostfn
// keeps above its slots in a GC store, included, §11.8), every
// candidate checked, with
// every frame at a pause point and every exec's view left (gcleave), and
// returns its work: the swashm_testgc hook and gcalloc's.
//
// gcroot registers a global or table whose type cvgctraced accepts
// (exactly one of g and t) as a store-wide root for life, at creation:
// store.cpp's swashm_newglobal and swashm_newtable, and instance.cpp for
// a module's own; from M12 it also reserves its entry in remglobals or
// remtables and remembers it (gcremember), since its initial words may
// be young. gcspan registers an eager segment's words likewise
// (instance.cpp), unrooted once segment seg's bit in dropped is set
// (elem.drop, or applied as active: no handler work, §10.3), dropped 0
// for never; a minor collection visits the spans registered since the
// last collection (GcHeap.youngspans). Both return 0 on a full region,
// changing nothing; gcrootbytes is the region they need for ng more
// globals, nt more tables and ns more spans (M12: their remembered
// lists' room included), for instantiate's sizing, and gcrootbound its
// store-independent bound, amortized at 4 entries each (§3.8).
// gcbound is swashm_gcbytes' arithmetic (M12: young the nursery, 0 for
// GC_YOUNG, as swashm_Config.gcyoung), -1 for a bad argument.
//
// gcword is cvword's GC part (store.cpp): whether w is a word of
// canonical type cv in s, for a cv cvgctraced accepts or i31: null only
// where nullable, an i31 where cv admits one, an object whose header is
// a record of a subtype of cv within the cage, a host externref or an
// externalized word for the extern hierarchy. gchold, gcheld and gcdrop
// are the host's roots (api.cpp's swashm_root, swashm_rootget and
// swashm_unroot): gchold returns a root, >= 1, or 0 on a full region.
// gcexnmark marks a payload's GC word into gcexntrace's mark (above).
// gcverify walks the heap and checks every object, record, traced word
// and root (stress mode, swashm_testgc, unit_gc.inc), returning 0 on
// the first violation; from M12 also the generations: the boundary on
// an object edge, and every young word in an old object's traced field,
// a traced global, table element, span word or exception payload slot
// covered by the remembered set (§11.8).
//
// M12 (§11.8's generations). gcalloc runs a minor collection when it
// is reached with anything young (ext > old), and a major one, M11's
// whole collection, when old then passes the trigger (GC_PAD + live +
// threshold), or when the allocation still does not fit, after a
// collection of the exceptions, if any, whose payloads are its roots,
// dead or not (gcmajor: more work, in the same debt); gcalloc(x, 0)
// is a bulk op's request for a minor (gcxop: its barrier entries would
// not fit the store buffer). gcminor is a minor collection alone, with
// gccollect's preconditions, returning its work (swashm_testgcminor);
// both kinds leave old == ext and the remembered set empty. The store
// buffer may name a slot more than once (complete, not duplicate-free),
// so the minor updates its slots in two phases: every entry's new word
// computed from the slots' original contents into the scratch after
// the buffer, then written; with sbover it ignores the entries, since
// its walk of the old objects visits every slot once (§11.8).
// gcbarrier is the write barrier's slow path, run() calling it (inline
// or through interp.cpp) once a store of word v into a slot of the
// object w found v young (gcisyoung), w old (w <= old) and the slot's
// previous word not young: entry is the slot's word, top - its address,
// | GC_SBEXTERN for an 8-byte extern slot. It appends entry to the
// store buffer, or, when it is full, sets GcHeap.sbover (the next minor
// scans every old object) and lowers x->gc.limit and the store's
// view.limit to x->gc.ext, so the next allocation collects; an append
// that brings nsb to GC_SBSOFT lowers both limits too, without sbover.
// Never collects, so a store is no pause point. gcremember remembers
// exactly one of g, a traced global, and t, a traced table, until the
// next collection, once (its flag), when gcrooted accepts its type (the
// predicate gcroot registered it by; anything else, and s == 0, it
// ignores); the callers decide when: a store of a young word
// (GLOBALSETREF, TABLESETREF, the table helpers, the API's setters), a
// table.copy from a remembered table, a table.init while anything is
// young. It never fails: gcroot reserved the lists' room at
// registration (capremglobals, capremtables), which it affirms.
[[maybe_unused]] static i64  gcminor(swashm_Store *);
[[maybe_unused]] static void gcbarrier(swashm_Exec *, u32 entry);
[[maybe_unused]] static void gcremember(swashm_Store *, swashm_Global *g,
                                        swashm_Table *t);
[[maybe_unused]] static b32  gcinit(swashm_Store *);
[[maybe_unused]] static i32  gcalloc(swashm_Exec *, u64 size);
[[maybe_unused]] static u32  gcnew(swashm_Store *, u32 rec, u32 len);
[[maybe_unused]] static i64  gccollect(swashm_Store *);
[[maybe_unused]] static b32  gcroot(swashm_Store *, swashm_Global *g,
                                    swashm_Table *t);
[[maybe_unused]] static b32  gcspan(swashm_Store *, u64 *words, i64 n,
                                    u8 *dropped, i32 seg);
[[maybe_unused]] static iz   gcrootbytes(swashm_Store *, i32 ng, i32 nt,
                                         i32 ns);
[[maybe_unused]] static iz   gcrootbound(i32 ng, i32 nt, i32 ns);
[[maybe_unused]] static iz   gcbound(i64 live, i64 young, i64 roots);
[[maybe_unused]] static b32  gcword(swashm_Store *, u64 cv, u64 w);
[[maybe_unused]] static i32  gchold(swashm_Store *, u64 w);
[[maybe_unused]] static u64  gcheld(swashm_Store *, i32 root);
[[maybe_unused]] static void gcdrop(swashm_Store *, i32 root);
[[maybe_unused]] static i64  gcexntrace(swashm_Store *);
[[maybe_unused]] static void gcexnmark(swashm_Store *, u64 w);
[[maybe_unused]] static b32  gcverify(swashm_Store *);
