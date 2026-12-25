// unit_verify.inc: unit tests for verify.cpp: every verifier rule, each
// with a corrupted IR that must be rejected (§9.3)
//
// Included by unit.cpp, which provides expect and has included the whole
// unity build. Functions are hand-built IR in a hand-built module. Every
// verdict is checked twice, against verify and against the independent
// slow checker (fuzz/slowverify.cpp), which must agree; a random mutation
// loop at the end compares the two on thousands more. Also irlen,
// linkcode's variants, and the disassembler on §6.11's examples.
// Owner: M2 verify; M6 tail adds the tail calls, M7 memx the M and 64
// forms, M9 refx the reference ops, M10 exnfront THROW, THROWREF and the
// exception tables (unit_verify_exn).
//
// This is free and unencumbered software released into the public domain.

#include "../fuzz/slowverify.cpp"

// The module: function 0 imported, 1 the function under test (type 0
// unless changed), 2-5 defined with codes; tables of every element
// type the FTABLE rule tells apart; one memory, two globals, two
// element segments, one data segment.
struct UvMod {
    swashm_Module m;
    DefType       types[16];        // 10 to 15: GC types (uvgc)
    ValType       vals[10][8];
    FieldType     fields[6][2];
    CodeGc        gc;
    u32           functypes[6];
    TableDef      tables[6];
    Code          codes[5];
    u32           tagtypes[5];
};

static UvMod uvmod;

static void uvtype(i32 i, char const *sig)
{
    DefType *d = uvmod.types + i;
    *d = DefType{};
    d->kind = DT_FUNC;
    d->vals = uvmod.vals[i];
    i32 n = 0;
    b32 results = 0;
    for (; *sig; sig++) {
        ValType t = VT_BOT;
        switch (*sig) {
        case ':': results = 1;  continue;
        case 'i': t = VT_I32;   break;
        case 'I': t = VT_I64;   break;
        case 'f': t = VT_F32;   break;
        case 'v': t = VT_V128;  break;
        }
        d->vals[n++] = t;
        if (results) {
            d->nresults++;
        } else {
            d->nparams++;
        }
    }
}

static void uvinit()
{
    uvmod = UvMod{};
    uvtype(0, ":");
    uvtype(1, "i:i");
    uvtype(2, "iI:f");
    uvtype(3, "vvv:i");             // P = 6
    uvtype(4, ":iiiiiii");          // R = 7
    uvtype(5, "i:");
    uvtype(6, ":");
    uvmod.types[6].kind = DT_STRUCT;
    uvtype(7, "ii:i");              // §6.11 (a) and (b)
    uvtype(8, "v:v");
    uvtype(9, "i:i");

    swashm_Module *m = &uvmod.m;
    m->ntypes       = 10;
    m->types        = uvmod.types;
    u32 functypes[] = {1, 0, 3, 4, 1, 2};
    for (i32 i = 0; i < 6; i++) {
        uvmod.functypes[i] = functypes[i];
    }
    m->functypes    = uvmod.functypes;
    m->nfuncs       = 6;
    m->nfuncimports = 1;
    m->codes        = uvmod.codes;
    for (i32 i = 0; i < 5; i++) {
        uvmod.codes[i].funcidx = (u32)i + 1;    // each at its own place
    }
    uvmod.codes[1].zcount = 0;      // function 2: CALLZ0
    uvmod.codes[2].zcount = 3;      // function 3: CALLZ4
    uvmod.codes[3].zcount = 4;      // function 4: CALLZ4
    uvmod.codes[4].zcount = 9;      // function 5: CALL

    ValType tables[] = {
        VT_FUNCREF,
        VT_EXTERNREF,
        HT_NOFUNC | VT_NULLABLE,
        VT_CONCRETE | VT_NULLABLE | 1u<<VT_INDEX,   // a function type
        VT_CONCRETE | VT_NULLABLE | 6u<<VT_INDEX,   // not a function type
        VT_CONCRETE | 99u<<VT_INDEX,                // no such type
    };
    for (i32 i = 0; i < 6; i++) {
        uvmod.tables[i].type = tables[i];
    }
    m->tables   = uvmod.tables;
    m->ntables  = 6;
    m->nmems    = 1;
    m->nglobals = 2;
    m->nelems   = 2;
    m->ndatas   = 1;
}

struct UvFn {                       // a function under construction
    Cell ir[8192];
    i32  len;
    u8   map[16384];
    b32  ownmap;                    // keep map as set, don't rebuild it
    Code code;
};

static UvFn uvfn;
alignas(16) static byte uvscratch[1<<20];

// Start function 1 afresh: type 0, frame slots, four locals to zero,
// entry cost 1.
static UvFn *uvbegin(i32 frame)
{
    UvFn *f = &uvfn;
    f->len    = 0;
    f->ownmap = 0;
    f->code   = Code{};
    f->code.ir         = f->ir;
    f->code.frameslots = (u16)frame;
    f->code.zcount     = 4;
    f->code.cost       = 1;
    f->code.funcidx    = 1;
    f->code.typeidx    = 0;
    f->code.gc         = uvmod.m.features&SWASHM_F_GC ? &uvmod.gc : 0;
    return f;
}

// A GC field of kind k at offset off (M11).
static FieldType uvfield(u8 k, u32 off)
{
    FieldType f = {};
    f.kind = k;
    f.mut  = 1;
    f.off  = off;
    return f;
}

// Make uvmod a GC module, or a plain one again. As a GC module it has
// six more types: 10 struct {i32, i64} (24 bytes), 11 struct {i32, i32}
// (16), 12 array i8, 13 array v128, 14 array i64 at depth 1, not final,
// 15 struct {v128} (24).
static void uvgc(b32 on)
{
    swashm_Module *m = &uvmod.m;
    m->features  = on ? SWASHM_F_GC : 0;
    m->ntypes    = on ? 16 : 10;
    m->gcrecords = on;
    if (!on) {
        return;
    }
    struct { u8 kind, k0, k1; u32 size; i32 n; } spec[] = {
        {DT_STRUCT, GK_I32,  GK_I64, 24, 2},
        {DT_STRUCT, GK_I32,  GK_I32, 16, 2},
        {DT_ARRAY,  GK_I8,   0,       1, 1},
        {DT_ARRAY,  GK_V128, 0,      16, 1},
        {DT_ARRAY,  GK_I64,  0,       8, 1},
        {DT_STRUCT, GK_V128, 0,      24, 1},
    };
    for (i32 i = 0; i < 6; i++) {
        DefType *d = uvmod.types + 10 + i;
        *d = DefType{};
        d->kind    = spec[i].kind;
        d->final   = 1;
        d->size    = spec[i].size;
        d->nparams = spec[i].n;
        d->super   = -1;
        d->fields  = uvmod.fields[i];
        uvmod.fields[i][0] = uvfield(spec[i].k0, 8);
        uvmod.fields[i][1] = uvfield(spec[i].k1, spec[i].k0==GK_I32 &&
                                                 spec[i].k1==GK_I64 ? 16 : 12);
    }
    uvmod.types[14].depth = 1;
    uvmod.types[14].final = 0;
    uvmod.gc = CodeGc{};
}

// Append an instruction of op's format, zeroed; BRTAB with k entries
// before the default.
static Cell *uvemitk(UvFn *f, i32 op, i32 k)
{
    i32 cells = irformats[irinfo[op].format].cells;
    if (irinfo[op].format == FMT_BRTAB) {
        cells += k + 1;
    }
    Cell *ip = f->ir + f->len;
    for (i32 i = 0; i < cells; i++) {
        ip[i].k = 0;          // all 8 bytes: Cell{} may clear only h
    }
    ip[0].op = (u64)op;
    if (irinfo[op].format == FMT_BRTAB) {
        ip[2].w.lo = (u32)k;
    }
    f->len += cells;
    return ip;
}

static Cell *uvemit(UvFn *f, i32 op)
{
    return uvemitk(f, op, 0);
}

// Point branch cell br at cell target.
static void uvto(UvFn *f, Cell *br, i32 target)
{
    br->br.disp = target - (i32)(br - f->ir);
}

// One unsigned LEB128.
static i32 uvleb(u8 *p, u64 v)
{
    i32 n = 0;
    do {
        u8 b = v & 0x7f;
        v >>= 7;
        p[n++] = (u8)(b | (v ? 0x80 : 0));
    } while (v);
    return n;
}

// Set the length, and build the offset map every TRAPS, CHARGES, CALLS
// and SUSPENDS instruction needs.
static void uvseal(UvFn *f)
{
    f->code.len = f->len;
    i32 n    = 0;
    i32 prev = 0;
    for (i32 i = 0; i < f->len;) {
        i32 len = irlen(f->ir+i, f->len-i);
        if (!len) {
            break;                  // malformed: leave the map as it is
        }
        if (irinfo[f->ir[i].op].flags & (TRAPS|PAUSES)) {
            n += uvleb(f->map+n, (u64)(i - prev));
            n += uvleb(f->map+n, 7);
            prev = i;
        }
        i += len;
    }
    f->code.offmap  = n ? f->map : 0;
    f->code.noffmap = n;
}

// Verify f with both checkers, which must agree; returns the verdict.
// Unless f keeps its own map, the length and map are rebuilt first.
static b32 uvrun(UvFn *f)
{
    if (!f->ownmap) {
        uvseal(f);
    }
    Arena a = {uvscratch, uvscratch + countof(uvscratch)};
    b32 fast = verify(&uvmod.m, &f->code, a);
    b32 slow = slowverify(&uvmod.m, &f->code, a);
    expect(fast == slow);
    return fast;
}

// uvrun with f's Code placed in the module, as code k, which must be
// function k + 1's place: the module's Code is restored after.
static b32 uvrunat(UvFn *f, i32 k)
{
    if (!f->ownmap) {
        uvseal(f);
    }
    Code  keep = uvmod.codes[k];
    Code *c    = uvmod.codes + k;
    *c = f->code;
    Arena a = {uvscratch, uvscratch + countof(uvscratch)};
    b32 fast = verify(&uvmod.m, c, a);
    b32 slow = slowverify(&uvmod.m, c, a);
    expect(fast == slow);
    *c = keep;
    return fast;
}

// A function of one instruction, then RETP, branches landing on RETP.
static Cell *uvone(i32 op, i32 k = 0)
{
    UvFn *f  = uvbegin(16);
    Cell *ip = uvemitk(f, op, k);
    i32   at = f->len;
    uvemit(f, IR_RETP);
    i32 len = irlen(ip, f->len - (i32)(ip - f->ir));
    for (i32 j = irformats[irinfo[op].format].branch; j && j<len; j++) {
        uvto(f, ip+j, at);
    }
    return ip;
}

#define UVOK   expect(uvrun(&uvfn))
#define UVBAD  expect(!uvrun(&uvfn))

static void unit_verify_code()
{
    UvFn *f = uvbegin(16);
    uvemit(f, IR_RETP);
    UVOK;
    f->ownmap = 1;
    Code good = f->code;
    f->code.len = 0;                            UVBAD; f->code = good;
    f->code.frameslots = 3;                     UVBAD; f->code = good;
    f->code.frameslots = 4;                     UVOK;  f->code = good;
    f->code.zfrom = 12;  f->code.zcount = 0;    UVOK;  f->code = good;
    f->code.zfrom = 13;  f->code.zcount = 0;    UVBAD; f->code = good;
    f->code.zcount = 16;                        UVOK;  f->code = good;
    f->code.zcount = 17;                        UVBAD; f->code = good;
    f->code.zfrom = 2;   f->code.zcount = 14;   UVOK;  f->code = good;
    f->code.zfrom = 2;   f->code.zcount = 15;   UVBAD; f->code = good;
    f->code.cost = 0x7fffffff;                  UVOK;  f->code = good;
    f->code.cost = 0x80000000;                  UVBAD; f->code = good;
    f->code.cost = 0xffffffff;                  UVBAD; f->code = good;
    f->code.cost = 0;                           UVOK;  f->code = good;
    f->code.funcidx = 0;                        UVBAD; f->code = good;
    f->code.funcidx = 6;                        UVBAD; f->code = good;
    f->code.funcidx = 0xffffffff;               UVBAD; f->code = good;
    f->code.typeidx = 1;                        UVBAD; f->code = good;
    f->code.pslots = 1;                         UVBAD; f->code = good;
    f->code.rslots = 1;                         UVBAD; f->code = good;
    f->code.ncatches = 1;                       UVBAD; f->code = good;
    f->code.nclauses = 1;                       UVBAD; f->code = good;
    f->code.nrefmaps = 1;                       UVBAD; f->code = good;
    f->code.nreflocals = 1;                     UVBAD; f->code = good;

    // Its type decides pslots and rslots: function 4, (i32) -> (i32)
    f->code.funcidx = 4;
    f->code.typeidx = 1;                        UVBAD;
    f->code.pslots = f->code.rslots = 1;        UVOK;
    uvmod.functypes[4] = 6;                     // not a function type
    f->code.typeidx = 6;                        UVBAD;
    uvmod.functypes[4] = 99;
    f->code.typeidx = 99;                       UVBAD;
    uvmod.functypes[4] = 1;
    f->code = good;
    // v128 parameters count twice: function 2, P = 6, R = 1
    f->code.funcidx = 2;
    f->code.typeidx = 3;
    f->code.pslots  = 6;
    f->code.rslots  = 1;                        UVOK;
    f->code.frameslots = 5;                     UVBAD;  // P > frame
    f->code.pslots = 3;                         UVBAD;
    f->code = good;

    expect(!verify(0, &f->code, Arena{}));
    f->ir[0].op = IR_COUNT;                     UVBAD;
    f->ir[0].op = (u64)1<<40;                   UVBAD;
    f->ir[0].op = ~(u64)0;                      UVBAD;
    f->ir[0].op = IR_ENTER;                     UVBAD;  // STUB ops
    f->ir[0].op = IR_EXIT;                      UVBAD;
    f->ir[0].op = IR_RETP;                      UVOK;
    f->code.ir = 0;                             UVBAD;

    // Terminators: the last instruction never falls through
    f = uvbegin(16);
    Cell *ip = uvemit(f, IR_I32ADD);            UVBAD;
    uvemit(f, IR_RETP);                         UVOK;
    ip = uvemit(f, IR_BRZ);
    uvto(f, ip+2, 0);
    ip[2].br.cost = 1;                          UVBAD;  // falls off the end
    f = uvbegin(16);
    ip = uvemit(f, IR_TRAP);
    ip[1].w.lo = SWASHM_TRAP_UNREACHABLE;       UVOK;
    f = uvbegin(16);
    ip = uvemit(f, IR_BR);
    uvto(f, ip+1, 0);
    ip[1].br.cost = 1;                          UVOK;   // an infinite loop
    f = uvbegin(16);
    uvemit(f, IR_RETP);
    uvemit(f, IR_I32EQZ);                       UVBAD;

    // An instruction past the end
    f = uvbegin(16);
    uvemit(f, IR_RETP);
    uvemit(f, IR_CONST64);
    f->len--;                                   UVBAD;
    f->len--;                                   UVBAD;
}

static void unit_verify_slots()
{
    // A: RET1's r.a; r.d, r.b, r.c unused
    Cell *ip = uvone(IR_RET1);
    ip[1].r.a = 15;                             UVOK;
    ip[1].r.a = 16;                             UVBAD;
    ip[1].r.a = 0xffff;                         UVBAD;
    ip[1].r.a = 3;
    ip[1].r.d = 1;                              UVBAD;
    ip[1].r.d = 0;  ip[1].r.b = 1;              UVBAD;
    ip[1].r.b = 0;  ip[1].r.c = 1;              UVBAD;

    // DA, DAB, DABC, by width
    ip = uvone(IR_I32EQZ);
    ip[1].r = {15, 15, 0, 0};                   UVOK;
    ip[1].r = {16, 0, 0, 0};                    UVBAD;
    ip[1].r = {0, 16, 0, 0};                    UVBAD;
    ip[1].r = {0, 0, 1, 0};                     UVBAD;
    ip[1].r = {0, 0, 0, 1};                     UVBAD;
    ip = uvone(IR_I32ADD);
    ip[1].r = {15, 14, 13, 0};                  UVOK;
    ip[1].r = {15, 14, 16, 0};                  UVBAD;
    ip[1].r = {15, 14, 13, 1};                  UVBAD;
    ip = uvone(IR_V128BITSELECT);
    ip[1].r = {14, 14, 14, 14};                 UVOK;
    ip[1].r = {15, 14, 14, 14};                 UVBAD;
    ip[1].r = {14, 14, 14, 15};                 UVBAD;

    // DAI and SAI: two slots, the imm32 anything
    ip = uvone(IR_I32ADDI);
    ip[1].ri = {15, 15, -1};                    UVOK;
    ip[1].ri = {15, 15, (i32)0x80000000};       UVOK;
    ip[1].ri = {16, 15, 1};                     UVBAD;
    ip[1].ri = {15, 16, 1};                     UVBAD;
    ip = uvone(IR_I32LOAD);
    ip[1].ri = {15, 15, -1};                    UVOK;
    ip = uvone(IR_I32STORE);
    ip[1].ri = {15, 15, 0x7fffffff};            UVOK;
    ip[1].ri = {16, 15, 0};                     UVBAD;
    ip = uvone(IR_I64STORE2);                   // the run-time check
    ip[1].ri = {15, 15, -1};                    UVOK;   //   covers ea + 16
    ip[1].ri = {16, 15, 0};                     UVBAD;
    ip[1].ri = {15, 16, 0};                     UVBAD;
    ip = uvone(IR_V128STORE);
    ip[1].ri = {14, 15, 0};                     UVOK;
    ip[1].ri = {15, 15, 0};                     UVBAD;
    ip = uvone(IR_V128LOAD);
    ip[1].ri = {14, 15, 0};                     UVOK;
    ip[1].ri = {14, 16, 0};                     UVBAD;

    // DI: ri.a unused; DK and DAK: cell 2 anything; DV: two slots
    ip = uvone(IR_CONST32);
    ip[1].ri = {15, 0, -7};                     UVOK;
    ip[1].ri = {15, 1, -7};                     UVBAD;
    ip[1].ri = {16, 0, -7};                     UVBAD;
    ip = uvone(IR_CONST64);
    ip[1].r = {15, 0, 0, 0};
    ip[2].k = ~(u64)0;                          UVOK;
    ip[1].r = {15, 1, 0, 0};                    UVBAD;
    ip[1].r = {15, 0, 0, 1};                    UVBAD;
    ip = uvone(IR_F32ADDK);
    ip[1].r = {15, 15, 0, 0};
    ip[2].k = 0x7fc00001;                       UVOK;
    ip[1].r = {15, 16, 0, 0};                   UVBAD;
    ip[1].r = {15, 15, 1, 0};                   UVBAD;
    ip = uvone(IR_CONSTV);
    ip[1].r.d = 14;
    ip[2].k = ip[3].k = ~(u64)0;                UVOK;
    ip[1].r.d = 15;                             UVBAD;

    // MOVE: two spans of n
    ip = uvone(IR_MOVE);
    ip[1].r = {0, 0, 16, 0};                    UVOK;
    ip[1].r = {0, 0, 17, 0};                    UVBAD;
    ip[1].r = {8, 4, 8, 0};                     UVOK;
    ip[1].r = {9, 4, 8, 0};                     UVBAD;
    ip[1].r = {4, 9, 8, 0};                     UVBAD;
    ip[1].r = {16, 16, 0, 0};                   UVOK;   // empty spans
    ip[1].r = {17, 0, 0, 0};                    UVBAD;
    ip[1].r = {4, 4, 4, 1};                     UVBAD;
    ip[1].r = {0xffff, 0, 0xffff, 0};           UVBAD;

    // RETN: a span of n from r.a
    ip = uvone(IR_RETN);
    ip[1].r = {0, 10, 6, 0};                    UVOK;
    ip[1].r = {0, 10, 7, 0};                    UVBAD;
    ip[1].r = {1, 10, 6, 0};                    UVBAD;
    ip[1].r = {0, 10, 6, 1};                    UVBAD;

    // SEL, and the SIMD formats
    ip = uvone(IR_SELECT);
    ip[1].r = {15, 15, 15, 15};                 UVOK;
    ip[1].r = {15, 15, 15, 16};                 UVBAD;
    ip = uvone(IR_SELECTV);
    ip[1].r = {14, 14, 14, 15};                 UVOK;
    ip[1].r = {14, 15, 14, 15};                 UVBAD;
    ip = uvone(IR_I8X16SPLAT);
    ip[1].r = {14, 15, 0, 0};                   UVOK;
    ip[1].r = {15, 15, 0, 0};                   UVBAD;
    ip[1].r = {14, 15, 1, 0};                   UVBAD;
    ip = uvone(IR_V128ANYTRUE);
    ip[1].r = {15, 14, 0, 0};                   UVOK;
    ip[1].r = {15, 15, 0, 0};                   UVBAD;
    ip[1].r = {15, 14, 0, 1};                   UVBAD;
    ip = uvone(IR_I8X16SHL);
    ip[1].r = {14, 14, 15, 0};                  UVOK;
    ip[1].r = {14, 14, 16, 0};                  UVBAD;
    ip[1].r = {14, 14, 15, 1};                  UVBAD;
    ip = uvone(IR_I8X16EXTRACTLANES);
    ip[1].r = {15, 14, 0, 0xffff};              UVOK;   // lanes are masked
    ip[1].r = {15, 15, 0, 3};                   UVBAD;
    ip[1].r = {15, 14, 1, 3};                   UVBAD;
    ip = uvone(IR_I8X16REPLACELANE);
    ip[1].r = {14, 14, 15, 99};                 UVOK;
    ip[1].r = {14, 14, 16, 99};                 UVBAD;
    ip = uvone(IR_I8X16SHUFFLE);
    ip[1].r = {14, 14, 14, 0};
    ip[2].k = ip[3].k = ~(u64)0;                UVOK;
    ip[1].r = {14, 14, 14, 1};                  UVBAD;
    ip[1].r = {14, 15, 14, 0};                  UVBAD;
    ip = uvone(IR_V128LOAD8LANE);
    ip[1].r = {14, 15, 14, 77};
    ip[2].w.lo = 0xffffffff;                    UVOK;
    ip[2].w.hi = 1;                             UVBAD;
    ip[2].w.hi = 0;
    ip[1].r = {14, 16, 14, 77};                 UVBAD;
    ip[1].r = {14, 15, 15, 77};                 UVBAD;
    ip = uvone(IR_V128STORE8LANE);              // r.d unused, so 0
    ip[1].r = {0, 15, 14, 0};                   UVOK;
}

static void unit_verify_indexes()
{
    // DX: one index of the op's kind in ri.i
    Cell *ip = uvone(IR_GLOBALGET);
    ip[1].ri = {15, 0, 1};                      UVOK;
    ip[1].ri = {15, 0, 2};                      UVBAD;
    ip[1].ri = {15, 0, -1};                     UVBAD;
    ip[1].ri = {16, 0, 0};                      UVBAD;
    ip = uvone(IR_GLOBALGETV);
    ip[1].ri = {14, 0, 0};                      UVOK;
    ip[1].ri = {15, 0, 0};                      UVBAD;
    ip = uvone(IR_MEMSIZE);
    ip[1].ri = {3, 0, 0};                       UVOK;
    ip[1].ri = {3, 0, 1};                       UVBAD;
    ip = uvone(IR_DATADROP);
    ip[1].ri = {0, 0, 0};                       UVOK;
    ip[1].ri = {0, 0, 1};                       UVBAD;
    ip = uvone(IR_ELEMDROP);
    ip[1].ri = {0, 0, 1};                       UVOK;
    ip[1].ri = {0, 0, 2};                       UVBAD;
    ip = uvone(IR_REFFUNC);
    ip[1].ri = {2, 0, 5};                       UVOK;
    ip[1].ri = {2, 0, 6};                       UVBAD;
    ip = uvone(IR_TABLEGET);
    ip[1].ri = {2, 15, 5};                      UVOK;
    ip[1].ri = {2, 16, 5};                      UVBAD;
    ip[1].ri = {2, 15, 6};                      UVBAD;

    // BULK: X1 in w.lo, X2 in w.hi, 0 where the op has none; r.d only
    // for producers
    ip = uvone(IR_MEMFILL);
    ip[1].r = {0, 15, 15, 15};                  UVOK;
    ip[2].w.hi = 1;                             UVBAD;
    ip[2].w.hi = 0;  ip[2].w.lo = 1;            UVBAD;
    ip[2].w.lo = 0;  ip[1].r.d = 1;             UVBAD;
    ip[1].r = {0, 15, 16, 15};                  UVBAD;
    ip = uvone(IR_MEMINIT);
    ip[2].w = {0, 0};                           UVOK;
    ip[2].w = {1, 0};                           UVBAD;
    ip[2].w = {0, 1};                           UVBAD;
    ip = uvone(IR_MEMCOPY);
    ip[2].w = {0, 0};                           UVOK;
    ip[2].w = {0, 1};                           UVBAD;
    ip = uvone(IR_TABLEGROW);
    ip[1].r = {15, 14, 13, 0};
    ip[2].w = {5, 0};                           UVOK;
    ip[2].w = {6, 0};                           UVBAD;
    ip[2].w = {5, 1};                           UVBAD;
    ip = uvone(IR_TABLECOPY);
    ip[2].w = {5, 4};                           UVOK;   // any element type
    ip[2].w = {5, 6};                           UVBAD;
    ip = uvone(IR_TABLEINIT);
    ip[2].w = {1, 5};                           UVOK;
    ip[2].w = {2, 5};                           UVBAD;

    // TRAP: a code; FUEL: a cost in [0, 2^31)
    ip = uvone(IR_TRAP);
    ip[1].w = {SWASHM_TRAP_UNREACHABLE, 0};     UVOK;
    ip[1].w = {SWASHM_TRAP_INTERNAL, 0};        UVOK;
    ip[1].w = {0, 0};                           UVBAD;
    ip[1].w = {SWASHM_TRAP_INTERNAL+1, 0};      UVBAD;
    ip[1].w = {SWASHM_TRAP_UNREACHABLE, 1};     UVBAD;
    ip = uvone(IR_FUEL);
    ip[1].w = {1, 0};                           UVOK;
    ip[1].w = {0x7fffffff, 0};                  UVOK;
    ip[1].w = {0, 0};                           UVOK;
    ip[1].w = {0x80000000, 0};                  UVBAD;
    ip[1].w = {0xffffffff, 0};                  UVBAD;
    ip[1].w = {1, 1};                           UVBAD;

    // PROBE (M14): only in a debug module, a site below its count, an
    // operand top within the frame
    ModuleDebug g = {};
    g.nprobes = 3;
    ip = uvone(IR_PROBE);
    i32 frame = uvfn.code.frameslots;
    ip[1].w = {2, 0};                           UVBAD;  // not debug
    uvmod.m.debug = &g;
    ip[1].w = {2, 0};                           UVOK;
    ip[1].w = {0, (u32)frame};                  UVOK;
    ip[1].w = {3, 0};                           UVBAD;
    ip[1].w = {0xffffffff, 0};                  UVBAD;
    ip[1].w = {0, (u32)frame+1};                UVBAD;
    g.nprobes = 0;
    ip[1].w = {0, 0};                           UVBAD;
    uvmod.m.debug = 0;
}

static void unit_verify_calls()
{
    // CALL: a code index; base + max(P, R) in the frame, P and R from
    // the callee's type; calls need an entry cost
    Cell *ip = uvone(IR_CALL);
    ip[1].r.d  = 10;
    ip[2].w.lo = 1;                             UVOK;   // function 2, P = 6
    ip[1].r.d  = 11;                            UVBAD;
    ip[1].r.d  = 9;
    ip[2].w.lo = 2;                             UVOK;   // function 3, R = 7
    ip[1].r.d  = 10;                            UVBAD;
    ip[2].w.lo = 4;                             UVOK;   // function 5
    ip[2].w.lo = 5;                             UVBAD;  // no code 5
    ip[2].w.lo = 0xffffffff;                    UVBAD;
    ip[1].r.d  = 0;  ip[2].w.lo = 0;            UVOK;   // itself
    ip[2].w.hi = 1;                             UVBAD;
    ip[2].w.hi = 0;  ip[1].r.a = 1;             UVBAD;
    ip[1].r.a  = 0;  uvfn.code.cost = 0;        UVBAD;
    uvfn.code.cost = 1;
    ip[0].op = IR_CALLZ0;                       UVOK;
    ip[0].op = IR_CALLZ4;                       UVOK;
    ip[2].w.lo = 1;
    uvmod.functypes[2] = 99;                    UVBAD;  // a bad module
    uvmod.functypes[2] = 3;                     UVOK;

    // CALLX: a function index in ri.i
    ip = uvone(IR_CALLX);
    ip[1].ri = {15, 0, 0};                      UVOK;   // the import, 1:1
    ip[1].ri = {16, 0, 0};                      UVBAD;
    ip[1].ri = {10, 0, 2};                      UVOK;
    ip[1].ri = {11, 0, 2};                      UVBAD;
    ip[1].ri = {0, 0, 6};                       UVBAD;
    ip[1].ri = {0, 0, -1};                      UVBAD;
    ip[1].ri = {0, 1, 0};                       UVBAD;  // ri.a unused

    // CALLI: a function type, a table of function references
    ip = uvone(IR_CALLI);
    ip[1].r = {15, 15, 0, 0};
    ip[2].w = {1, 0};                           UVOK;
    ip[2].w = {1, 1};                           UVBAD;  // externref
    ip[2].w = {1, 2};                           UVOK;   // nullfuncref
    ip[2].w = {1, 3};                           UVOK;   // (ref null $1)
    ip[2].w = {1, 4};                           UVBAD;  // a struct type
    ip[2].w = {1, 5};                           UVBAD;  // no such type
    ip[2].w = {1, 6};                           UVBAD;
    ip[2].w = {6, 0};                           UVBAD;  // not a function
    ip[2].w = {10, 0};                          UVBAD;
    ip[2].w = {3, 0};                           UVBAD;  // P = 6 at 15
    ip[1].r = {10, 15, 0, 0};                   UVOK;
    ip[1].r = {10, 16, 0, 0};                   UVBAD;
    ip[1].r = {10, 15, 1, 0};                   UVBAD;
    ip[1].r = {10, 15, 0, 0};
    uvfn.code.cost = 0;                         UVBAD;
}

static void unit_verify_branches()
{
    // BR: a target at an instruction start, in the function
    UvFn *f  = uvbegin(16);
    Cell *br = uvemit(f, IR_BR);                // 0
    uvemit(f, IR_CONST64);                      // 2
    uvemit(f, IR_RETP);                         // 5
    uvto(f, br+1, 5);                           UVOK;
    uvto(f, br+1, 2);                           UVOK;
    uvto(f, br+1, 3);                           UVBAD;  // inside CONST64
    uvto(f, br+1, 4);                           UVBAD;
    uvto(f, br+1, 6);                           UVBAD;  // past the end
    uvto(f, br+1, -1);                          UVBAD;
    br[1].br.disp = 0x7fffffff;                 UVBAD;
    br[1].br.disp = (i32)0x80000000;            UVBAD;
    uvto(f, br+1, 0);                           UVBAD;  // backward, free
    br[1].br.cost = 1;                          UVOK;
    br[1].br.cost = 0xffff;                     UVOK;
    br[1].br.x    = 1;                          UVBAD;
    br[1].br.x    = 0;
    uvto(f, br+1, 5);
    br[1].br.cost = 0;                          UVOK;   // forward, free

    // Conditional: backward to an earlier start, or to itself
    f = uvbegin(16);
    uvemit(f, IR_CONST64);                      // 0
    Cell *bz = uvemit(f, IR_BRZ);               // 3
    uvemit(f, IR_RETP);                         // 6
    uvto(f, bz+2, 0);                           UVBAD;
    bz[2].br.cost = 1;                          UVOK;
    uvto(f, bz+2, 1);                           UVBAD;
    uvto(f, bz+2, 3);                           UVOK;   // to itself
    bz[2].br.cost = 0;                          UVBAD;
    bz[2].br.cost = 1;
    bz[1].r.a = 16;                             UVBAD;
    bz[1].r.a = 15;                             UVOK;
    bz[1].r.d = 1;                              UVBAD;
    bz[1].r.d = 0;   bz[1].r.c = 0xffff;        UVOK;   // fall cost
    bz[1].r.b = 15;                             UVOK;   // r.b: a slot
    bz[1].r.b = 16;                             UVBAD;
    bz[1].r.b = 0;   bz[2].br.x = 3;            UVBAD;

    Cell *ip = uvone(IR_BREQ);
    ip[1].r = {0, 15, 15, 9};                   UVOK;
    ip[1].r = {0, 15, 16, 9};                   UVBAD;
    ip = uvone(IR_BRLTSI);
    ip[1].r = {0, 15, 0xffff, 9};               UVOK;   // imm16
    ip[1].r = {0, 16, 0xffff, 9};               UVBAD;
    ip[1].r = {1, 15, 0xffff, 9};               UVBAD;

    // BRM: spans; BRCM: spans, a condition slot, a u32 fall cost
    ip = uvone(IR_BRM);
    ip[1].r = {8, 0, 8, 0};                     UVOK;
    ip[1].r = {9, 0, 8, 0};                     UVBAD;
    ip[1].r = {8, 0, 8, 1};                     UVBAD;
    // BRCOPY: two slots, r.b and r.c zero, a branch cell with x zero
    ip = uvone(IR_BRCOPY);
    ip[1].r = {15, 15, 0, 0};                   UVOK;
    ip[1].r = {16, 0, 0, 0};                    UVBAD;
    ip[1].r = {0, 16, 0, 0};                    UVBAD;
    ip[1].r = {0, 0, 1, 0};                     UVBAD;
    ip[1].r = {0, 0, 0, 1};                     UVBAD;
    ip[1].r = {0, 0, 0, 0};
    ip[2].br.x = 1;                             UVBAD;
    ip[2].br.x = 0;  ip[2].br.disp = 2;         UVBAD;  // into nothing
    ip = uvone(IR_BRCM);
    ip[1].r = {8, 0, 8, 15};
    ip[2].w = {0x7fffffff, 0};                  UVOK;
    ip[2].w = {0x80000000, 0};                  UVBAD;
    ip[2].w = {0, 1};                           UVBAD;
    ip[2].w = {0, 0};                           UVOK;
    ip[1].r = {8, 0, 8, 16};                    UVBAD;
    ip[1].r = {8, 9, 8, 0};                     UVBAD;
    ip[1].r = {8, 0, 8, 0};
    ip[3].br.x = 1;                             UVBAD;

    // BRTABLE: k + 1 branch cells, each x a span of r.c slots
    ip = uvone(IR_BRTABLE, 2);                  // cells 0-5, RETP at 6
    ip[1].r = {0, 15, 12, 4};
    ip[3].br.x = 12;  ip[4].br.x = 0;  ip[5].br.x = 5;
    UVOK;
    ip[4].br.x = 13;                            UVBAD;
    ip[4].br.x = 0;   ip[1].r.b = 13;           UVBAD;
    ip[1].r.b = 12;   ip[1].r.a = 16;           UVBAD;
    ip[1].r.a = 15;   ip[1].r.d = 1;            UVBAD;
    ip[1].r.d = 0;    ip[2].w.hi = 1;           UVBAD;
    ip[2].w.hi = 0;   uvto(&uvfn, ip+4, 2);     UVBAD;  // the count cell
    uvto(&uvfn, ip+4, 0);                       UVBAD;  // backward, free
    ip[4].br.cost = 1;                          UVOK;
    ip[2].w.lo = 3;                             UVBAD;  // RETP as an entry
    ip[2].w.lo = 0xffffffff;                    UVBAD;
    ip[2].w.lo = 0x7ffffffe;                    UVBAD;
    ip[2].w.lo = 2;
    ip[1].r.c = 0;
    ip[3].br.x = ip[4].br.x = ip[5].br.x = 16;  UVOK;   // empty spans
    ip = uvone(IR_BRTABLE, 0);                  // only the default
    UVOK;
}

static void unit_verify_offmap()
{
    // A pair at every TRAPS, CHARGES and CALLS instruction
    UvFn *f = uvbegin(16);
    uvemit(f, IR_I32ADD);                       // 0: no pair needed
    Cell *dv = uvemit(f, IR_I32DIVS);           // 2: TRAPS
    Cell *fu = uvemit(f, IR_FUEL);              // 4: CHARGES
    fu[1].w.lo = 1;
    uvemit(f, IR_RETP);                         // 6
    (void)dv;
    UVOK;
    f->ownmap = 1;
    u8 cases[][24] = {                          // length, then bytes
        {4, 2, 7, 2, 7},                        // as uvseal builds it
        {6, 0, 0, 2, 0, 2, 0},                  // an extra pair at 0
        {6, 2, 0, 2, 0, 1, 0},                  // an extra at 5
        {6, 2, 0, 0, 0, 2, 0},                  // a duplicate at 2
        {5, 0x82, 0x00, 7, 2, 7},               // an overlong delta
        {13, 2, 0xff, 0xff, 0xff, 0xff, 0xff,   // a 10-byte offset
         0xff, 0xff, 0xff, 0xff, 0x01, 2, 7},
        {6, 2, 7, 2, 7, 2, 7},                  // an extra at 6 = len-1
        {7, 2, 7, 2, 0x87, 0x01, 0, 0},         // a two-byte offset
    };
    for (i32 i = 0; i < countof(cases); i++) {
        f->code.offmap  = cases[i] + 1;
        f->code.noffmap = cases[i][0];
        UVOK;
    }
    u8 bad[][24] = {
        {2, 2, 7},                              // FUEL missing
        {2, 4, 7},                              // DIVS missing
        {4, 3, 7, 1, 7},                        // at 3, not 2
        {4, 2, 7, 2, 0x87},                     // truncated
        {5, 2, 7, 2, 7, 3},                     // a trailing half pair
        {6, 2, 7, 2, 7, 9, 7},                  // a pair past the end
        {6, 2, 7, 2, 7, 3, 7},                  // a pair at 7 = len
        {14, 2, 0xff, 0xff, 0xff, 0xff, 0xff,   // an 11-byte offset
         0xff, 0xff, 0xff, 0xff, 0x81, 0x01, 2, 7},
        {13, 0xff, 0xff, 0xff, 0xff, 0xff,      // a 2^63 delta
         0xff, 0xff, 0xff, 0xff, 0x7f, 7, 2, 7},
        {12, 0x82, 0x80, 0x80, 0x80, 0x80,      // 2 + 2^35
         0x01, 7, 2, 7, 0, 0, 0},
        {8, 2, 7, 2, 7, 9, 7, 0, 7},            // a good pair after a bad
        {17, 2, 7, 2, 7, 0x80, 0x80, 0x80,      // after an 11-byte delta
         0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0, 0, 7},
        {4, 2, 0x80, 2, 7},                     // offset runs into a pair
    };
    for (i32 i = 0; i < countof(bad); i++) {
        f->code.offmap  = bad[i] + 1;
        f->code.noffmap = bad[i][0];
        UVBAD;
    }
    f->code.offmap  = 0;
    f->code.noffmap = 4;                        UVBAD;
    f->code.offmap  = cases[0] + 1;
    f->code.noffmap = -1;                       UVBAD;

    // No instruction needs a pair: none, or any well-formed ones
    f = uvbegin(16);
    uvemit(f, IR_RETP);
    uvseal(f);
    f->ownmap = 1;
    f->code.offmap  = 0;
    f->code.noffmap = 0;                        UVOK;
    f->code.offmap  = cases[1] + 1;
    f->code.noffmap = 2;                        UVOK;
}

// Functions longer than the stack bitmap: the same verdicts with any
// scratch that holds the bitmap, and rejected with less (xfinish reports
// OOM before that can happen).
static void unit_verify_windows()
{
    // A loop over 3000 cells, branches across 2048 both ways
    UvFn *f = uvbegin(16);
    for (i32 i = 0; i < 1000; i++) {
        Cell *ip = uvemit(f, i%3 ? IR_I32ADD : IR_CONST64);
        ip[1].r.d = 1;
    }
    i32   mid = f->len;
    Cell *bz  = uvemit(f, IR_BRZ);
    for (i32 i = 0; i < 1000; i++) {
        uvemit(f, i%2 ? IR_I32EQZ : IR_CONSTV);
    }
    Cell *br = uvemit(f, IR_BR);
    i32   end = f->len;
    uvemit(f, IR_RETP);
    uvto(f, bz+2, end);
    uvto(f, br+1, 0);
    br[1].br.cost = 1;
    expect(f->len > 3*VF_SMALL/2);
    uvseal(f);

    Arena none = {};
    Arena some = {uvscratch, uvscratch + countof(uvscratch)};
    Arena tiny = {uvscratch, uvscratch + vfneed(f->len)};
    Arena less = {uvscratch, uvscratch + 16*((f->len+63)/64) - 1};
    expect(verify(&uvmod.m, &f->code, some));
    expect(verify(&uvmod.m, &f->code, tiny));
    expect(!verify(&uvmod.m, &f->code, less));
    expect(!verify(&uvmod.m, &f->code, none));
    expect(slowverify(&uvmod.m, &f->code, some));

    // Scratch just big enough for both bitmaps, or a little short, at
    // every alignment of its end: accepted when they fit at the back,
    // with vfneed always enough, and nothing written below scratch.beg
    iz words = (f->len + 63)/64;
    for (iz size = 16*words-16; size <= vfneed(f->len)+16; size++) {
        for (iz skew = 0; skew < 8; skew++) {
            byte *beg = uvscratch + 64 + skew;
            xset(uvscratch, 0x5a, 64+skew);
            Arena edge = {beg, beg + size};
            uptr  end  = (uptr)edge.end & ~(uptr)7;
            b32   fits = (iz)(end - (uptr)beg) >= 16*words;
            expect(verify(&uvmod.m, &f->code, edge) == fits);
            expect(fits || size<vfneed(f->len));
            b32 kept = 1;
            for (iz k = 0; k < 64+skew; k++) {
                kept &= uvscratch[k] == 0x5a;
            }
            expect(kept);
        }
    }

    i32 targets[] = {mid, end, 1, mid-1, VF_SMALL, VF_SMALL+1, end+1};
    for (i32 k = 0; k < countof(targets); k++) {
        i32 t = targets[k];
        b32 start = t==mid || t==end || t==0;
        for (i32 i = 0; i < mid; i += irlen(f->ir+i, f->len-i)) {
            start |= i == t;
        }
        for (i32 i = mid+3; i < end; i += irlen(f->ir+i, f->len-i)) {
            start |= i == t;
        }
        uvto(f, bz+2, t);
        bz[2].br.cost = 1;
        b32 want = start && t<f->len;
        expect(verify(&uvmod.m, &f->code, some) == want);
        expect(verify(&uvmod.m, &f->code, tiny) == want);
        expect(slowverify(&uvmod.m, &f->code, some) == want);
    }
}

// A long flat body loaded with too little scratch for verify's bitmap
// fails with SWASHM_OOM, never slowly: verify once fell back to stack
// windows, each a pass over the whole IR, quadratic in the body.
alignas(16) static u8   uvbigwasm[1<<18];
alignas(16) static byte uvbigperm[1<<24];

static swashm_Load uvbigload(iz wasmlen, iz nscratch)
{
    swashm_Arena perm = {uvbigperm, uvbigperm + countof(uvbigperm)};
    swashm_Arena scr  = {uvscratch, uvscratch + nscratch};
    return swashm_load(&perm, scr, swashm_Str{uvbigwasm, wasmlen}, 0);
}

static void unit_verify_bigbody()
{
    // (func (local i32) {local.get 0 local.get 0 i32.add local.set 0}*)
    i32  reps = 30000;
    iz   blen = 3 + 7*(iz)reps + 1;     // locals, code, end
    u8  *p    = uvbigwasm;
    u8   head[] = {0,'a','s','m', 1,0,0,0, 1,4,1,0x60,0,0, 3,2,1,0, 10};
    xcpy(p, head, countof(head));
    p += countof(head);
    iz   lens[] = {1 + 3 + blen, blen}; // section, then body, 3-byte LEBs
    for (i32 k = 0; k < 2; k++) {
        *p++ = (u8)((lens[k]&0x7f) | 0x80);
        *p++ = (u8)(((lens[k]>>7)&0x7f) | 0x80);
        *p++ = (u8)(lens[k]>>14);
        if (!k) {
            *p++ = 1;                   // one body
        }
    }
    *p++ = 1;  *p++ = 1;  *p++ = 0x7f;
    for (i32 i = 0; i < reps; i++) {
        u8 rep[] = {0x20,0, 0x20,0, 0x6a, 0x21,0};
        xcpy(p, rep, countof(rep));
        p += countof(rep);
    }
    *p++ = 0x0b;
    iz wasmlen = p - uvbigwasm;
    expect(wasmlen <= countof(uvbigwasm));

    swashm_Load r = uvbigload(wasmlen, countof(uvscratch));
    expect(r.status == SWASHM_OK);
    i32 n    = r.module->codes[0].len;
    iz  need = vfneed(n);
    expect(n > VF_SMALL);

    // Some scratch above the bitmap's suffices, and less is OOM
    b32 ok = 0;
    for (iz s = need; !ok && s<countof(uvscratch); s += 64) {
        r  = uvbigload(wasmlen, s);
        ok = r.status == SWASHM_OK;
        expect(ok || r.status==SWASHM_OOM);
    }
    expect(ok);
    iz less[] = {need-1, need/2, 4096, 64};
    for (i32 k = 0; k < countof(less); k++) {
        r = uvbigload(wasmlen, less[k]);
        expect(r.status == SWASHM_OOM);
    }
}

// A function's IR may end exactly at the end of the caller's perm arena,
// as it does here, where nothing follows it, and verify reads no cell
// past it: it once read cell 1 of every op, 1-cell ones too, so past
// the last, a RETP. The arena ends at the end of a static array, which
// AddressSanitizer guards, and starts as late as still loads.
alignas(16) static byte uvtightperm[1<<14];

static void unit_verify_tightperm()
{
    static u8 wasm[] = {    // (module (func (export "f")))
        0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x04, 0x01,
        0x60, 0x00, 0x00, 0x03, 0x02, 0x01, 0x00, 0x07, 0x05, 0x01, 0x01,
        0x66, 0x00, 0x00, 0x0a, 0x04, 0x01, 0x02, 0x00, 0x0b,
    };
    byte *end = uvtightperm + countof(uvtightperm);
    b32   ok  = 0;
    for (iz n = 1; !ok && n<=countof(uvtightperm); n++) {
        swashm_Arena perm = {end - n, end};
        swashm_Arena scr  = {uvscratch, uvscratch + countof(uvscratch)};
        swashm_Load  r    = swashm_load(&perm, scr,
                                        swashm_Str{wasm, countof(wasm)}, 0);
        ok = r.status == SWASHM_OK;
        expect(ok || r.status==SWASHM_OOM);
        if (ok) {
            Code *c = r.module->codes;
            expect((byte *)(c->ir + c->len) == end);
        }
    }
    expect(ok);
}

static void unit_verify_irlen()
{
    Cell ir[8] = {};
    ir[0].op = IR_RETP;
    expect(irlen(ir, 0) == 0);
    expect(irlen(ir, 1) == 1);
    expect(irlen(ir, 8) == 1);
    ir[0].op = IR_CONST64;
    expect(irlen(ir, 2) == 0);
    expect(irlen(ir, 3) == 3);
    ir[0].op = IR_CONSTV;
    expect(irlen(ir, 3)==0 && irlen(ir, 4)==4);
    ir[0].op = IR_COUNT;
    expect(irlen(ir, 8) == 0);
    ir[0].op = (u64)IR_RETP | (u64)1<<32;
    expect(irlen(ir, 8) == 0);
    ir[0].op   = IR_BRTABLE;
    ir[2].w.lo = 0;
    expect(irlen(ir, 2)==0 && irlen(ir, 3)==0 && irlen(ir, 4)==4);
    ir[2].w.lo = 4;
    expect(irlen(ir, 7)==0 && irlen(ir, 8)==8);
    ir[2].w.lo = 0xffffffff;
    expect(irlen(ir, 8) == 0);
    expect(irlen(ir, 0x7fffffff) == 0);
    ir[2].w.lo = 0x7ffffffb;
    expect(irlen(ir, 0x7fffffff) == 0x7fffffff);
    for (i32 op = 0; op < IR_COUNT; op++) {
        ir[0].op   = (u64)op;
        ir[2].w.lo = 1;
        i32 want = irformats[irinfo[op].format].cells;
        want += irinfo[op].format==FMT_BRTAB ? 2 : 0;
        expect(irlen(ir, 8) == want);
    }
}

static void unit_verify_link()
{
    // Labels from run(), which may share addresses while handlers are
    // stubs, then distinct stand-ins, so the disassembler can tell them
    // apart
    static byte   fake[IR_COUNT];
    static void  *fakelabels[IR_COUNT];
    void *const  *real = 0;
    run(0, &real);
    for (i32 op = 0; op < IR_COUNT; op++) {
        fakelabels[op] = fake + op;
    }

    for (i32 pass = 0; pass < 2; pass++) {
        void *const *labels = pass ? fakelabels : real;

        // Calls to codes with 0, 3, 4 and 9 locals to zero, the last
        // emitted as a variant the linker picks again, and the rest
        UvFn *f = uvbegin(16);
        Cell *calls[5];
        for (i32 i = 0; i < 5; i++) {
            calls[i] = uvemit(f, i==4 ? IR_CALLZ0 : IR_CALL);
            calls[i][2].w.lo = (u32)(i<4 ? i+1 : 4);
        }
        Cell *k = uvemit(f, IR_CONST64);
        k[2].k  = 0x1234;
        uvemit(f, IR_RETP);
        expect(uvrun(f));
        linkcode(&uvmod.m, &f->code, labels, 0);
        i32 want[] = {IR_CALLZ0, IR_CALLZ4, IR_CALLZ4, IR_CALL, IR_CALL};
        for (i32 i = 0; i < 5; i++) {
            expect(calls[i][0].h == labels[want[i]]);
            expect(calls[i][2].p == uvmod.codes + (i<4 ? i+1 : 4));
        }
        expect(k[0].h==labels[IR_CONST64] && k[2].k==0x1234);
        expect(f->ir[f->len-1].h == labels[IR_RETP]);
        if (!pass) {
            continue;
        }

        // The disassembler reads linked IR through the labels
        Arena a = {uvscratch, uvscratch + countof(uvscratch)};
        swashm_Str s = disasm(&a, &uvmod.m, &f->code, labels);
        expect(streq(s, cstr(
            " 0  CALLZ0  base s0, $2\n"
            " 3  CALLZ4  base s0, $3\n"
            " 6  CALLZ4  base s0, $4\n"
            " 9  CALL    base s0, $5\n"
            "12  CALL    base s0, $5\n"
            "15  CONST64 s0, 0x0000000000001234\n"
            "18  RETP\n")));
    }

    // The LINKED ops (§6.13). An I32LOAD8U before a BRTABLE indexed by its
    // r.d links to I32LOAD8UBRTABLE, the table keeping its own label;
    // not in plain mode, nor for another index slot. Input IR holding it
    // fails both checkers.
    for (i32 mode = 0; mode < 3; mode++) {
        UvFn *f  = uvbegin(16);
        Cell *ld = uvemit(f, IR_I32LOAD8U);
        ld[1].ri = {5, 3, 7};
        Cell *bt = uvemitk(f, IR_BRTABLE, 1);
        bt[1].r  = {0, (u16)(mode==2 ? 6 : 5), 0, 0};
        i32   at = f->len;
        uvemit(f, IR_RETP);
        uvto(f, bt+3, at);
        uvto(f, bt+4, at);
        expect(uvrun(f));
        linkcode(&uvmod.m, &f->code, fakelabels, mode==1);
        i32 want = mode ? IR_I32LOAD8U : IR_I32LOAD8UBRTABLE;
        expect(ld[0].h==fakelabels[want] && bt[0].h==fakelabels[IR_BRTABLE]);
        expect(ld[1].ri.d==5 && ld[1].ri.a==3 && ld[1].ri.i==7);
        if (!mode) {
            Arena a = {uvscratch, uvscratch + countof(uvscratch)};
            swashm_Str s = disasm(&a, &uvmod.m, &f->code, fakelabels);
            expect(streq(s, cstr(
                " 0  I32LOAD8UBRTABLE s5, s3, 7\n"
                " 2  BRTABLE idx s5, src s0, n 0\n"
                " 4    count 1\n"
                " 5    → 7   dst s0  fuel 0\n"
                " 6    → 7   dst s0  fuel 0\n"
                " 7  RETP\n")));
        }
    }
    UvFn *f  = uvbegin(16);
    Cell *ld = uvemit(f, IR_I32LOAD8U);
    ld[1].ri = {5, 3, 7};
    Cell *bt = uvemitk(f, IR_BRTABLE, 0);
    bt[1].r  = {0, 5, 0, 0};
    uvemit(f, IR_RETP);
    uvto(f, bt+3, f->len-1);                    UVOK;
    ld[0].op = IR_I32LOAD8UBRTABLE;             UVBAD;

    // COPYCOPY, the other one: each COPY before a COPY links, and
    // the last of a run, or one before another op, stays. The cells are
    // unchanged, so a branch to a pair's second COPY finds that COPY, or
    // the pair it begins itself. None in plain mode, and input IR holding
    // it fails both checkers.
    for (i32 plain = 0; plain < 2; plain++) {
        f = uvbegin(16);
        Cell *cp[5];
        for (i32 i = 0; i < 5; i++) {
            if (i == 3) {
                uvemit(f, IR_I32EQZ)[1].r = {4, 3, 0, 0};
            }
            cp[i] = uvemit(f, IR_COPY);
            cp[i][1].r = {(u16)(i<3 ? i+1 : 5), (u16)(i<3 ? i : 4), 0, 0};
        }
        for (i32 i = 1; i < 3; i++) {
            Cell *br = uvemit(f, IR_BRNZ);
            br[1].r = {0, 5, 0, 0};
            br[2].br.cost = 1;
            uvto(f, br+2, 2*i);
        }
        uvemit(f, IR_RETP);
        expect(uvrun(f));
        cp[0][0].op = IR_COPYCOPY;              UVBAD;
        cp[0][0].op = IR_COPY;
        linkcode(&uvmod.m, &f->code, fakelabels, plain);
        for (i32 i = 0; i < 5; i++) {
            i32 want = !plain && (i<2 || i==3) ? IR_COPYCOPY : IR_COPY;
            expect(cp[i][0].h == fakelabels[want]);
        }
        Arena a = {uvscratch, uvscratch + countof(uvscratch)};
        swashm_Str s = disasm(&a, &uvmod.m, &f->code, fakelabels);
        expect(plain || streq(s, cstr(
            " 0  COPYCOPY s1, s0\n"
            " 2  COPYCOPY s2, s1\n"
            " 4  COPY    s3, s2\n"
            " 6  I32EQZ  s4, s3\n"
            " 8  COPYCOPY s5, s4\n"
            "10  COPY    s5, s4\n"
            "12  BRNZ    s5                    fuel 1/0   → 2\n"
            "15  BRNZ    s5                    fuel 1/0   → 4\n"
            "18  RETP\n")));
    }
}

// §6.11's examples, disassembled from the IR the text shows.
static void unit_verify_disasm()
{
    // (a) the loop summing an array: (i32 i32) -> i32, locals at s2, s3
    UvFn *f = uvbegin(6);
    f->code.funcidx = 1;
    f->code.typeidx = 7;
    uvmod.functypes[1] = 7;
    f->code.pslots = 2;
    f->code.rslots = 1;
    f->code.zfrom  = 2;
    f->code.zcount = 2;
    f->code.cost   = 3;
    Cell *ip = uvemit(f, IR_BRZ);
    ip[1].r = {0, 1, 0, 16};
    ip[2].br.cost = 1;
    uvto(f, ip+2, 14);
    ip = uvemit(f, IR_I32LOAD);
    ip[1].ri = {4, 0, 0};
    ip = uvemit(f, IR_I32ADD);
    ip[1].r = {2, 4, 2, 0};
    ip = uvemit(f, IR_I32ADDI);
    ip[1].ri = {0, 0, 4};
    ip = uvemit(f, IR_I32ADDI);
    ip[1].ri = {3, 3, 1};
    ip = uvemit(f, IR_BRNE);
    ip[1].r = {0, 3, 1, 1};
    ip[2].br.cost = 16;
    uvto(f, ip+2, 3);
    ip = uvemit(f, IR_RET1);
    ip[1].r.a = 2;
    expect(uvrun(f));
    Arena a = {uvscratch, uvscratch + countof(uvscratch)};
    swashm_Str s = disasm(&a, &uvmod.m, &f->code, 0);
    expect(streq(s, cstr(
        " 0  BRZ     s1                    fuel 1/16  → 14\n"
        " 3  I32LOAD s4, [s0 + 0]\n"
        " 5  I32ADD  s2, s4, s2\n"
        " 7  I32ADDI s0, s0, 4\n"
        " 9  I32ADDI s3, s3, 1\n"
        "11  BRNE    s3, s1                fuel 16/1  → 3\n"
        "14  RET1    s2\n")));

    // (b) br_table carrying a value
    f = uvbegin(4);
    f->code.typeidx = 7;
    f->code.pslots  = 2;
    f->code.rslots  = 1;
    f->code.zfrom   = 0;
    f->code.zcount  = 0;
    f->code.cost    = 4;
    ip = uvemitk(f, IR_BRTABLE, 2);
    ip[1].r = {0, 0, 1, 1};
    i32 to[] = {6, 8, 6};
    for (i32 j = 0; j < 3; j++) {
        uvto(f, ip+3+j, to[j]);
        ip[3+j].br.x    = (u16)(to[j]==6 ? 3 : 2);
        ip[3+j].br.cost = (u16)(to[j]==6 ? 1 : 0);
    }
    ip = uvemit(f, IR_I32ADDI);
    ip[1].ri = {2, 3, 100};
    ip = uvemit(f, IR_RET1);
    ip[1].r.a = 2;
    expect(uvrun(f));
    s = disasm(&a, &uvmod.m, &f->code, 0);
    expect(streq(s, cstr(
        " 0  BRTABLE idx s0, src s1, n 1\n"
        " 2    count 2\n"
        " 3    → 6   dst s3  fuel 1\n"
        " 4    → 8   dst s2  fuel 0\n"
        " 5    → 6   dst s3  fuel 1\n"
        " 6  I32ADDI s2, s3, 100\n"
        " 8  RET1    s2\n")));
    uvmod.functypes[1] = 0;

    // Every other format, and what isn't an op
    f = uvbegin(16);
    ip = uvemit(f, IR_I32STORE);   ip[1].ri = {5, 6, 8};
    ip = uvemit(f, IR_CONST32);    ip[1].ri = {5, 0, -3};
    ip = uvemit(f, IR_GLOBALSET);  ip[1].ri = {5, 0, 1};
    ip = uvemit(f, IR_MOVE);       ip[1].r  = {1, 2, 3, 0};
    ip = uvemit(f, IR_CALLI);      ip[1].r  = {4, 7, 0, 0};
    ip[2].w = {1, 2};
    ip = uvemit(f, IR_MEMINIT);    ip[1].r  = {0, 1, 2, 3};
    ip = uvemit(f, IR_BRLTSI);     ip[1].r  = {0, 4, 0xfffe, 2};
    ip[2].br.cost = 5;
    uvto(f, ip+2, 0);
    ip = uvemit(f, IR_FUEL);       ip[1].w  = {9, 0};
    ip = uvemit(f, IR_RETN);       ip[1].r  = {0, 4, 2, 0};
    expect(uvrun(f));
    s = disasm(&a, &uvmod.m, &f->code, 0);
    expect(streq(s, cstr(
        " 0  I32STORE [s6 + 8], s5\n"
        " 2  CONST32 s5, -3\n"
        " 4  GLOBALSET s5, s0, global 1\n"
        " 6  MOVE    s1, s2, n 3\n"
        " 8  CALLI   base s4, s7, type 1, table 2\n"
        "11  MEMINIT s0, s1, s2, s3, data 0, mem 0\n"
        "14  BRLTSI  s4, -2                fuel 5/2   → 0\n"
        "17  FUEL    9\n"
        "19  RETN    s4, n 2\n")));
    f->ir[2].op = IR_COUNT;
    s = disasm(&a, &uvmod.m, &f->code, 0);
    expect(streq(s, cstr(" 0  I32STORE [s6 + 8], s5\n 2  ?\n")));
}

// Acc variants (§6.10): each follows an ACCPUT op whose r.d is the field
// it reads from acc, and no branch lands on it, nor the entry. The GC
// variants (irops_gcacc.inc) are checked here in a GC module, like the
// GC ops, and counted (67).
static void unit_verify_acc()
{
    i32 nvariants = 0;
    for (i32 op = 0; op < IR_COUNT; op++) {
        i32 k = accfield(irinfo[op].flags);
        if (k < 0) {
            continue;
        }
        nvariants++;
        uvgc(op >= IR_GCFIRST);         // GC variants: a GC module only
        i32 fe = irinfo[op].format==FMT_AX ? 0 : 8;     // struct: ri.i
        UvFn *f  = uvbegin(16);
        Cell *bz = uvemit(f, IR_BRZ);
        Cell *p  = uvemit(f, IR_I32ADD);
        p[1].r = {5, 1, 2, 0};
        Cell *v  = uvemit(f, op);
        if (op >= IR_GCFIRST) {
            v[1].ri.i = fe;
        }
        u16  *fv[] = {&v[1].r.d, &v[1].r.a, &v[1].r.b, &v[1].r.c};
        *fv[k] = 5;
        i32 end = f->len;
        uvemit(f, IR_RETP);
        uvto(f, bz+2, end);                     UVOK;
        uvto(f, bz+2, (i32)(p - f->ir));        UVOK;
        uvto(f, bz+2, (i32)(v - f->ir));        UVBAD;  // lands on it
        uvto(f, bz+2, end);
        p[1].r.d = 6;                           UVBAD;  // another slot
        p[1].r.d = 5;
        *fv[k] = 4;                             UVBAD;
        *fv[k] = 5;
        p[0].op = IR_I32SUB;                    UVBAD;  // not ACCPUT
        p[0].op = IR_CALLX;
        p[1].r = {5, 0, 0, 0};                  UVBAD;  // a call returns
        p[0].op = IR_I32XOR;
        p[1].r = {5, 1, 2, 0};                  UVOK;

        // the op just before: an ACCPUT op earlier does not count
        f = uvbegin(16);
        Cell *q = uvemit(f, IR_I32ADD);
        q[1].r = {5, 1, 2, 0};
        p = uvemit(f, IR_I32SUB);
        p[1].r = {6, 1, 2, 0};
        v = uvemit(f, op);
        if (op >= IR_GCFIRST) {
            v[1].ri.i = fe;
        }
        u16 *gv[] = {&v[1].r.d, &v[1].r.a, &v[1].r.b, &v[1].r.c};
        *gv[k] = 5;
        uvemit(f, IR_RETP);                     UVBAD;
        p[0].op = IR_CALLX;
        p[1].r = {5, 0, 0, 0};                  UVBAD;
        p[0].op = IR_I32XOR;
        p[1].r = {6, 1, 2, 0};                  UVBAD;
        p[1].r.d = 5;                           UVOK;

        // the entry
        f = uvbegin(16);
        v = uvemit(f, op);
        if (op >= IR_GCFIRST) {
            v[1].ri.i = fe;
        }
        uvemit(f, IR_RETP);                     UVBAD;
        if (op >= IR_GCFIRST) {                 // its base op: valid,
            v[0].op = (u64)accops.base[op];     UVOK;   // but only in
            uvgc(0);                                    //   a GC module
            f->code.gc = 0;                     UVBAD;
        }
    }
    uvgc(0);
    expect(nvariants == 67);

    // A chain: a variant is ACCPUT too
    UvFn *f = uvbegin(16);
    Cell *ip = uvemit(f, IR_I32XOR);
    ip[1].r = {1, 2, 3, 0};
    ip = uvemit(f, IR_I32ADD_AA);
    ip[1].r = {4, 1, 2, 0};
    ip = uvemit(f, IR_I32STORE_AD);
    ip[1].ri = {4, 0, 8};
    uvemit(f, IR_RETP);                         UVOK;
    ip[1].ri.d = 1;                             UVBAD;  // the xor's
    ip[0].op = IR_I32STORE_AA;
    ip[1].ri = {0, 4, 8};                       UVOK;
}

// Random corruptions of valid functions: both checkers must agree on
// every one, whatever it is.
static void unit_verify_mutations()
{
    u64 rng = 0x9e3779b97f4a7c15;
    i32 accepted = 0;
    for (i32 round = 0; round < 3000; round++) {
        UvFn *f = uvbegin(12);
        Cell *bz = uvemit(f, IR_BRZ);
        bz[1].r.a = 3;
        Cell *ld = uvemit(f, IR_I32LOAD);
        ld[1].ri = {4, 0, 8};
        Cell *call = uvemit(f, IR_CALLI);
        call[1].r = {5, 4, 0, 0};
        call[2].w = {1, 0};
        Cell *bt = uvemitk(f, IR_BRTABLE, 2);
        bt[1].r = {0, 4, 5, 1};
        Cell *mv = uvemit(f, IR_MOVE);
        mv[1].r = {6, 5, 2, 0};
        Cell *br = uvemit(f, IR_BR);
        i32 end = f->len;
        uvemit(f, IR_RETP);
        uvto(f, bz+2, end);
        for (i32 j = 3; j < 6; j++) {
            uvto(f, bt+j, (i32)(mv - f->ir));
            bt[j].br.x = 9;
        }
        uvto(f, br+1, 0);
        br[1].br.cost = 2;
        uvseal(f);
        f->ownmap = round & 1;      // half keep the map as it was

        i32 nmut = 1 + (i32)(rng>>62);
        for (i32 k = 0; k < nmut; k++) {
            rng = rng*0x3243f6a8885a308d + 1;
            u64 r    = rng >> 16;
            i32 cell = (i32)(r % (u64)f->len);
            switch (r>>40 & 7) {
            case 0:  f->ir[cell].k ^= (u64)1 << (r>>32 & 63);       break;
            case 1:  f->ir[cell].r.d = (u16)(r>>24);                break;
            case 2:  f->ir[cell].r.c = (u16)(r>>20 & 15);           break;
            case 3:  f->ir[cell].op  = (r>>24) % (IR_COUNT + 2);    break;
            case 4:  f->ir[cell].br.disp += (i32)(r>>24 & 7) - 3;   break;
            case 5:  f->code.frameslots = (u16)(r>>24 & 15);        break;
            case 6:  f->len = f->code.len -= (i32)(r>>24 & 3);      break;
            case 7:  f->map[r>>24 & 7] ^= (u8)(1 << (r>>28 & 7));   break;
            }
        }
        accepted += uvrun(f);
    }
    expect(accepted > 0);
    expect(accepted < 3000);
}

// The fixture zeroes whole cells: Cell{} value-initialises only h, and
// 32-bit clang then stores only its four bytes, leaving stale fields from
// the previous instruction in the high half (r.b, r.c, w.hi, ri.i).
static void unit_verify_fixture()
{
    UvFn *f = uvbegin(16);
    xset(f->ir, 0xff, sizeof(f->ir));
    i32   ops[] = {IR_BRTABLE, IR_CONSTV, IR_I64STORE2};
    for (i32 n = 0; n < countof(ops); n++) {
        Cell *ip    = uvemitk(f, ops[n], 3);
        i32   cells = (i32)(f->ir + f->len - ip);
        expect(cells > 1);
        expect(ip[0].op == (u64)ops[n]);
        for (i32 i = 1; i < cells; i++) {
            if (ops[n]==IR_BRTABLE && i==2) {
                expect(ip[i].w.lo == 3);
                expect(ip[i].w.hi == 0);
            } else {
                expect(ip[i].k == 0);
            }
        }
    }
}

// Function 1 afresh as [i32] -> [i32], which uvmod.functypes[1] must
// say: frame slots, one parameter.
static UvFn *uvbegin1(i32 frame)
{
    UvFn *f = uvbegin(frame);
    f->code.typeidx = 1;
    f->code.pslots  = 1;
    f->code.rslots  = 1;
    f->code.zfrom   = 1;
    return f;
}

// Tail calls (§11.1): TCALL* are calls for I10; the callee's result
// slots are the function's; TCALLX and TCALLI are followed by RETN of
// those slots at their base; the linker gives TCALL its Code.
static void unit_verify_tail()
{
    // [] -> []: TCALL to itself, the only instruction
    UvFn *f  = uvbegin(16);
    Cell *ip = uvemit(f, IR_TCALL);             UVOK;
    f->code.cost = 0;                           UVBAD;  // I10
    f->code.cost = 1;
    ip[2].w.lo = 1;                             UVBAD;  // R = 1, not 0
    ip[2].w.lo = 5;                             UVBAD;
    ip[2].w.lo = 0;  ip[1].r.d = 16;            UVOK;   // P = R = 0
    ip[1].r.d  = 17;                            UVBAD;
    ip[1].r.d  = 0;  ip[1].r.a = 1;             UVBAD;
    ip[1].r.a  = 0;  ip[2].w.hi = 1;            UVBAD;

    // [i32] -> [i32]
    uvmod.functypes[1] = 1;
    f  = uvbegin1(16);
    ip = uvemit(f, IR_TCALL);                   UVOK;   // itself
    ip[2].w.lo = 3;                             UVOK;   // function 4
    ip[2].w.lo = 1;  ip[1].r.d = 10;            UVOK;   // P = 6, R = 1
    ip[1].r.d  = 11;                            UVBAD;
    ip[2].w.lo = 2;  ip[1].r.d = 0;             UVBAD;  // R = 7
    ip[2].w.lo = 4;                             UVOK;   // f32: one slot

    // TCALLX, then RETN base, R
    f  = uvbegin1(16);
    ip = uvemit(f, IR_TCALLX);
    ip[1].ri = {5, 0, 0};                       // the import, [i32] -> [i32]
    Cell *rt = uvemit(f, IR_RETN);
    rt[1].r  = {0, 5, 1, 0};                    UVOK;
    rt[1].r.a = 4;                              UVBAD;  // not the base
    rt[1].r.a = 5;  rt[1].r.b = 2;              UVBAD;  // not R
    rt[1].r.b = 0;                              UVBAD;
    rt[1].r.b = 1;
    ip[1].ri.i = 1;                             UVOK;   // itself
    ip[1].ri.i = 2;                             UVOK;   // P = 6, R = 1
    ip[1].ri.i = 3;                             UVBAD;  // R = 7
    ip[1].ri.i = 5;                             UVOK;   // f32
    ip[1].ri.i = 0;
    rt[0].op = IR_RETP;  rt[1].r = {};          UVBAD;
    rt[0].op = IR_RET1;  rt[1].r = {0, 5, 0, 0}; UVBAD;
    rt[0].op = IR_RETN;  rt[1].r = {0, 5, 1, 0}; UVOK;
    f->code.cost = 0;                           UVBAD;  // I10
    f->code.cost = 1;
    f->len -= 2;                                UVBAD;  // TCALLX last
    f->len += 2;
    uvemit(f, IR_RETP);                         UVOK;   // dead after RETN
    f  = uvbegin1(16);
    ip = uvemit(f, IR_TCALLX);
    ip[1].ri = {5, 0, 0};
    uvemit(f, IR_RETP);
    uvemit(f, IR_RETN)[1].r = {0, 5, 1, 0};     UVBAD;  // not right after

    // TCALLI, then RETN base, R
    f  = uvbegin1(16);
    ip = uvemit(f, IR_TCALLI);
    ip[1].r = {5, 4, 0, 0};
    ip[2].w = {1, 0};
    rt = uvemit(f, IR_RETN);
    rt[1].r = {0, 5, 1, 0};                     UVOK;
    rt[1].r.a = 6;                              UVBAD;
    rt[1].r.a = 5;
    ip[2].w = {4, 0};                           UVBAD;  // R = 7
    ip[2].w = {3, 0};                           UVOK;   // P = 6, R = 1
    ip[1].r.d = 11;  rt[1].r.a = 11;            UVBAD;  // past the frame
    ip[2].w = {1, 0};                           UVOK;
    ip[2].w = {2, 0};                           UVOK;   // f32
    ip[2].w = {2, 1};                           UVBAD;  // externref
    ip[2].w = {0, 0};                           UVBAD;  // R = 0

    // In the module, a Code sits at its own function's place: TCALL
    // takes the callee's pslots from m->codes[k], which must be function
    // nfuncimports + k's. A function 2 Code, P = 6, in function 1's place
    // made a TCALL to code 0 at base 10 pass, then copy six slots from
    // fp+10 of a 16-slot frame.
    f = uvbegin1(16);
    uvemit(f, IR_TCALL)[1].r.d = 15;            // to code 0, P = R = 1
    expect(uvrun(f) && uvrunat(f, 0));
    expect(!uvrunat(f, 1) && !uvrunat(f, 3));
    f->code.funcidx = 4;                        // [i32] -> [i32] too
    expect(uvrun(f) && uvrunat(f, 3));
    expect(!uvrunat(f, 0));
    f = uvbegin(16);
    f->code.funcidx = 2;
    f->code.typeidx = 3;
    f->code.pslots  = 6;
    f->code.rslots  = 1;
    f->code.zfrom   = 6;
    uvemit(f, IR_RET1);
    expect(uvrun(f) && uvrunat(f, 1));
    expect(!uvrunat(f, 0));

    // acc across a tail call: an acc variant right after an ACCPUT op
    // passes, but not with a TCALL* between them, though after TCALL it
    // is dead code (§6.10: "a call among them")
    for (i32 op = IR_TCALL; op <= IR_TCALLI+1; op++) {
        f  = uvbegin1(16);
        ip = uvemit(f, IR_I32ADD);
        ip[1].r = {2, 0, 0, 0};
        if (op == IR_TCALL) {
            uvemit(f, IR_TCALL);
        } else if (op == IR_TCALLX) {
            uvemit(f, IR_TCALLX)[1].ri = {5, 0, 0};
            uvemit(f, IR_RETN)[1].r = {0, 5, 1, 0};
        } else if (op == IR_TCALLI) {
            Cell *t = uvemit(f, IR_TCALLI);
            t[1].r = {5, 4, 0, 0};
            t[2].w = {1, 0};
            uvemit(f, IR_RETN)[1].r = {0, 5, 1, 0};
        }
        uvemit(f, IR_I32ADD_AA)[1].r = {3, 2, 0, 0};
        uvemit(f, IR_RETP);
        expect(uvrun(f) == (op > IR_TCALLI));   // last: no call between
    }

    // Only RETN follows TCALLX and TCALLI, whatever another op's fields:
    // here r.a and r.b hold the base and R
    i32 others[] = {IR_I32ADD, IR_I32SUB, IR_I64ADD, IR_I32XOR};
    for (i32 i = 0; i < countof(others); i++) {
        for (i32 op = IR_TCALLX; op <= IR_TCALLI; op++) {
            f  = uvbegin1(16);
            ip = uvemit(f, op);
            if (op == IR_TCALLX) {
                ip[1].ri = {5, 0, 0};
            } else {
                ip[1].r = {5, 4, 0, 0};
                ip[2].w = {1, 0};
            }
            Cell *rt = uvemit(f, IR_RETN);
            rt[1].r = {0, 5, 1, 0};
            uvemit(f, IR_RETP);                 UVOK;
            rt[0].op = (u64)others[i];          UVBAD;
        }
    }

    // The linker: TCALL's code index becomes the Code
    f  = uvbegin1(16);
    ip = uvemit(f, IR_TCALL);
    ip[2].w.lo = 3;
    expect(uvrun(f));
    void *const *labels = 0;
    run(0, &labels);
    linkcode(&uvmod.m, &f->code, labels, 0);
    expect(ip[0].h==labels[IR_TCALL] && ip[2].p==uvmod.codes+3);

    // Random corruptions of a function with both shapes: both checkers
    // agree on every one
    u64 rng = 0x2545f4914f6cdd1d;
    i32 accepted = 0;
    for (i32 round = 0; round < 2000; round++) {
        f = uvbegin1(12);
        Cell *bz = uvemit(f, IR_BRZ);
        ip = uvemit(f, IR_TCALLX);
        ip[1].ri = {3, 0, 0};
        uvemit(f, IR_RETN)[1].r = {0, 3, 1, 0};
        i32 at = f->len;
        ip = uvemit(f, IR_TCALLI);
        ip[1].r = {3, 0, 0, 0};
        ip[2].w = {1, 0};
        uvemit(f, IR_RETN)[1].r = {0, 3, 1, 0};
        uvto(f, bz+2, at);
        uvseal(f);
        i32 nmut = 1 + (i32)(rng>>63);
        for (i32 k = 0; k < nmut; k++) {
            rng = rng*0x3243f6a8885a308d + 1;
            u64 r    = rng >> 16;
            i32 cell = (i32)(r % (u64)f->len);
            switch (r>>40 & 3) {
            case 0:  f->ir[cell].r.a  = (u16)(r>>24 & 7);           break;
            case 1:  f->ir[cell].r.b  = (u16)(r>>24 & 3);           break;
            case 2:  f->ir[cell].op   = (u64)IR_TCALL + (r>>24)%7;  break;
            case 3:  f->ir[cell].w.lo = (u32)(r>>24 & 7);           break;
            }
        }
        accepted += uvrun(f);
    }
    uvmod.functypes[1] = 0;
    expect(accepted>0 && accepted<2000);
}

// M7 (§11.4): MEMX and LANEMEMX name a memory in cell 3's w.lo, w.hi 0,
// and take any u64 offset in cell 2; the M and 64 ops in DX and BULK
// are checked as their 2.0 ops; CALLI64 and TCALLI64 as CALLI and
// TCALLI, TCALLI64 followed by RETN base, R.
static void unit_verify_memx()
{
    uvmod.m.nmems = 2;
    Cell *ip = uvone(IR_I32LOADM);
    ip[1].r = {15, 15, 0, 0};
    ip[2].k = ~(u64)0;
    ip[3].w = {1, 0};                           UVOK;
    ip[3].w = {2, 0};                           UVBAD;  // no memory 2
    ip[3].w = {1, 1};                           UVBAD;
    ip[3].w = {0, 0};                           UVOK;
    ip[2].k = 0;                                UVOK;
    ip[1].r = {16, 15, 0, 0};                   UVBAD;
    ip[1].r = {15, 16, 0, 0};                   UVBAD;
    ip[1].r = {15, 15, 1, 0};                   UVBAD;  // unused
    ip[1].r = {15, 15, 0, 1};                   UVBAD;
    ip = uvone(IR_I64STOREM);
    ip[1].r = {15, 15, 0, 0};
    ip[2].k = (u64)1 << 40;
    ip[3].w = {1, 0};                           UVOK;
    uvmod.m.nmems = 1;                          UVBAD;
    uvmod.m.nmems = 0;
    ip[3].w = {0, 0};                           UVBAD;  // no memory
    uvmod.m.nmems = 2;                          UVOK;
    ip = uvone(IR_V128LOADM);
    ip[1].r = {14, 15, 0, 0};
    ip[3].w = {1, 0};                           UVOK;
    ip[1].r.d = 15;                             UVBAD;  // two slots
    ip = uvone(IR_V128STOREM);
    ip[1].r = {14, 15, 0, 0};                   UVOK;
    ip[1].r.d = 15;                             UVBAD;
    ip = uvone(IR_V128LOAD8LANEM);
    ip[1].r = {14, 15, 14, 0xffff};
    ip[2].k = 0xfffffffffffffff0u;
    ip[3].w = {1, 0};                           UVOK;
    ip[1].r.b = 15;                             UVBAD;
    ip[1].r.b = 14;  ip[1].r.a = 16;            UVBAD;
    ip[1].r.a = 15;  ip[3].w = {1, 1};          UVBAD;
    ip[3].w = {2, 0};                           UVBAD;
    ip = uvone(IR_V128STORE64LANEM);
    ip[1].r = {0, 15, 14, 1};
    ip[3].w = {1, 0};                           UVOK;
    ip[1].r.b = 15;                             UVBAD;

    // DX and BULK: as MEMSIZE ... TABLEINIT
    ip = uvone(IR_MEMSIZEM);
    ip[1].ri = {15, 0, 1};                      UVOK;
    ip[1].ri = {15, 0, 2};                      UVBAD;
    ip = uvone(IR_MEMGROWM);
    ip[1].ri = {15, 15, 1};                     UVOK;
    ip[1].ri = {15, 16, 1};                     UVBAD;
    ip[1].ri = {15, 15, -1};                    UVBAD;
    ip = uvone(IR_MEMFILLM);
    ip[1].r = {0, 15, 15, 15};
    ip[2].w = {1, 0};                           UVOK;
    ip[2].w = {2, 0};                           UVBAD;
    ip[2].w = {1, 1};                           UVBAD;
    ip[2].w = {1, 0};  ip[1].r.d = 1;           UVBAD;
    ip = uvone(IR_MEMCOPYM);
    ip[2].w = {0, 1};                           UVOK;
    ip[2].w = {1, 0};                           UVOK;
    ip[2].w = {1, 2};                           UVBAD;
    ip = uvone(IR_MEMINITM);
    ip[2].w = {0, 1};                           UVOK;
    ip[2].w = {1, 1};                           UVBAD;  // no data 1
    ip[2].w = {0, 2};                           UVBAD;
    ip = uvone(IR_TABLEGET64);
    ip[1].ri = {2, 15, 5};                      UVOK;
    ip[1].ri = {2, 15, 6};                      UVBAD;
    ip = uvone(IR_TABLESET64);
    ip[1].ri = {15, 15, 0};                     UVOK;
    ip[1].ri = {16, 15, 0};                     UVBAD;
    ip = uvone(IR_TABLEGROW64);
    ip[1].r = {15, 14, 13, 0};
    ip[2].w = {5, 0};                           UVOK;
    ip[2].w = {6, 0};                           UVBAD;
    ip = uvone(IR_TABLEFILL64);
    ip[1].r = {0, 15, 15, 15};
    ip[2].w = {4, 0};                           UVOK;
    ip[1].r.d = 1;                              UVBAD;
    ip = uvone(IR_TABLECOPY64);
    ip[2].w = {5, 4};                           UVOK;
    ip[2].w = {6, 4};                           UVBAD;
    ip = uvone(IR_TABLEINIT64);
    ip[2].w = {1, 5};                           UVOK;
    ip[2].w = {2, 5};                           UVBAD;

    // CALLI64: a function type, a table of function references
    ip = uvone(IR_CALLI64);
    ip[1].r = {15, 15, 0, 0};
    ip[2].w = {1, 0};                           UVOK;
    ip[2].w = {1, 1};                           UVBAD;  // externref
    ip[2].w = {1, 4};                           UVBAD;
    ip[2].w = {6, 0};                           UVBAD;
    ip[2].w = {3, 0};                           UVBAD;  // P = 6 at 15
    ip[2].w = {1, 0};  ip[1].r.a = 16;          UVBAD;
    ip[1].r.a = 15;  uvfn.code.cost = 0;        UVBAD;

    // TCALLI64, then RETN base, R
    uvmod.functypes[1] = 1;
    UvFn *f = uvbegin1(16);
    ip = uvemit(f, IR_TCALLI64);
    ip[1].r = {5, 4, 0, 0};
    ip[2].w = {1, 0};
    Cell *rt = uvemit(f, IR_RETN);
    rt[1].r = {0, 5, 1, 0};                     UVOK;
    rt[1].r.a = 6;                              UVBAD;  // not the base
    rt[1].r.a = 5;  rt[1].r.b = 2;              UVBAD;  // not R
    rt[1].r.b = 1;  ip[2].w = {4, 0};           UVBAD;  // R = 7
    ip[2].w = {2, 1};                           UVBAD;  // externref
    ip[2].w = {2, 0};                           UVOK;   // f32
    rt[0].op = IR_RETP;  rt[1].r = {};          UVBAD;
    rt[0].op = IR_I32ADD;  rt[1].r = {0, 5, 1, 0}; UVBAD;
    f->len -= 2;                                UVBAD;  // TCALLI64 last
    f->code.cost = 0;
    f->len += 2;
    rt[0].op = IR_RETN;                         UVBAD;  // I10
    f->code.cost = 1;                           UVOK;
    uvmod.functypes[1] = 0;
    uvmod.m.nmems = 1;
}

// M9 (§11.6): CALLR and TCALLR are CALLI's format without a table: a
// function type in cell 2's w.lo, w.hi 0, the base checked by the type,
// r.a a scalar slot; TCALLR has TCALLI's tail rules. BRNULL and
// BRNONNULL are checked as BRCM, REFASNN's r.a as RET1's.
static void unit_verify_ref()
{
    Cell *ip = uvone(IR_CALLR);
    ip[1].r = {15, 15, 0, 0};
    ip[2].w = {1, 0};                           UVOK;
    ip[2].w = {1, 1};                           UVBAD;  // no table
    ip[2].w = {1, 3};                           UVBAD;
    ip[2].w = {6, 0};                           UVBAD;  // a struct type
    ip[2].w = {10, 0};                          UVBAD;  // no such type
    ip[2].w = {3, 0};                           UVBAD;  // P = 6 at 15
    ip[1].r = {10, 15, 0, 0};                   UVOK;
    ip[1].r = {10, 16, 0, 0};                   UVBAD;  // past the frame
    ip[1].r = {10, 15, 1, 0};                   UVBAD;  // unused fields
    ip[1].r = {10, 15, 0, 1};                   UVBAD;
    ip[1].r = {10, 15, 0, 0};
    uvfn.code.cost = 0;                         UVBAD;  // I10
    uvfn.code.cost = 1;                         UVOK;
    uvfn.code.noffmap = 0;
    uvfn.code.offmap  = 0;
    uvfn.ownmap       = 1;                      UVBAD;  // no map entry
    uvfn.ownmap       = 0;

    // TCALLR: the callee's results are R, then RETN base, R
    uvmod.functypes[1] = 1;
    UvFn *f = uvbegin1(16);
    ip = uvemit(f, IR_TCALLR);
    ip[1].r = {5, 4, 0, 0};
    ip[2].w = {1, 0};
    Cell *rt = uvemit(f, IR_RETN);
    rt[1].r = {0, 5, 1, 0};                     UVOK;
    rt[1].r.a = 6;                              UVBAD;  // not the base
    rt[1].r.a = 5;  rt[1].r.b = 2;              UVBAD;  // not R
    rt[1].r.b = 1;
    ip[2].w = {4, 0};                           UVBAD;  // R = 7
    ip[2].w = {3, 0};                           UVOK;   // P = 6, R = 1
    ip[2].w = {2, 0};                           UVOK;   // f32
    ip[2].w = {0, 0};                           UVBAD;  // R = 0
    ip[2].w = {1, 1};                           UVBAD;  // no table
    ip[2].w = {1, 0};
    rt[0].op = IR_RETP;  rt[1].r = {};          UVBAD;
    rt[0].op = IR_RETN;  rt[1].r = {0, 5, 1, 0}; UVOK;
    f->code.cost = 0;                           UVBAD;  // I10
    f->code.cost = 1;
    f->len -= 2;                                UVBAD;  // TCALLR last
    f->len += 2;
    rt[0].op = IR_I32ADD;                       UVBAD;  // only RETN
    rt[0].op = IR_CALLR;                        UVBAD;  // CALLR: no tail
    f  = uvbegin1(16);
    ip = uvemit(f, IR_CALLR);
    ip[1].r = {5, 4, 0, 0};
    ip[2].w = {4, 0};                           // R = 7: not a tail call
    uvemit(f, IR_RETP);                         UVOK;
    uvmod.functypes[1] = 0;

    // BRNULL and BRNONNULL: BRCM's spans, condition and fall cost
    for (i32 op = IR_BRNULL; op <= IR_BRNONNULL; op++) {
        ip = uvone(op);
        ip[1].r = {8, 0, 8, 15};
        ip[2].w = {0x7fffffff, 0};              UVOK;
        ip[2].w = {0x80000000, 0};              UVBAD;
        ip[2].w = {0, 1};                       UVBAD;
        ip[2].w = {0, 0};                       UVOK;
        ip[1].r = {8, 0, 8, 16};                UVBAD;
        ip[1].r = {8, 9, 8, 0};                 UVBAD;
        ip[1].r = {8, 0, 8, 0};
        ip[3].br.x = 1;                         UVBAD;
        ip[3].br.x = 0;
        uvto(&uvfn, ip+3, 0);                   UVBAD;  // backward, free
        ip[3].br.cost = 1;                      UVOK;
        uvfn.code.noffmap = 0;                  // they charge: a refuel
        uvfn.code.offmap  = 0;                  //   there needs its pair
        uvfn.ownmap       = 1;                  UVBAD;  // no map entry
        uvfn.ownmap       = 0;
    }

    // REFASNN: r.a a slot, nothing else
    ip = uvone(IR_REFASNN);
    ip[1].r = {0, 15, 0, 0};                    UVOK;
    ip[1].r = {0, 16, 0, 0};                    UVBAD;
    ip[1].r = {1, 15, 0, 0};                    UVBAD;
    ip[1].r = {0, 15, 1, 0};                    UVBAD;
    ip[1].r = {0, 15, 0, 1};                    UVBAD;
    ip[1].r = {0, 15, 0, 0};
    uvfn.code.noffmap = 0;                      // it traps NULLREF
    uvfn.code.offmap  = 0;
    uvfn.ownmap       = 1;                      UVBAD;  // no map entry
    uvfn.ownmap       = 0;
}

// M10: THROW's tag and span, THROWREF's slot; then the tables: catch
// ranges and nesting, clauses, nodes, maps and their presence, and
// reflocals. Tags 0 [], 1 [i32], 2 [v128 v128 v128] (P = 6), 3 a struct;
// the array holds a fifth, a function type, so the bound alone rejects 4.
static void unit_verify_exn()
{
    u32 tagtypes[] = {0, 1, 3, 6, 0};
    for (i32 i = 0; i < 5; i++) {
        uvmod.tagtypes[i] = tagtypes[i];
    }
    uvmod.m.tagtypes = uvmod.tagtypes;
    uvmod.m.ntags    = 4;

    Cell *ip = uvone(IR_THROW);
    ip[1].ri.d = 16;                            UVOK;   // P = 0
    ip[1].ri.i = 1;                             UVBAD;
    ip[1].ri.d = 15;                            UVOK;
    ip[1].ri.i = 2;                             UVBAD;  // P = 6
    ip[1].ri.d = 10;                            UVOK;
    ip[1].ri.a = 1;                             UVBAD;
    ip[1].ri.a = 0;
    ip[1].ri.i = 3;                             UVBAD;  // a struct type
    ip[1].ri.i = 4;                             UVBAD;  // no such tag
    ip[1].ri.i = -1;                            UVBAD;
    ip[1].ri.i = 0;                             UVOK;
    uvfn.code.noffmap = 0;
    uvfn.code.offmap  = 0;
    uvfn.ownmap       = 1;                      UVBAD;  // no map entry
    uvfn.ownmap       = 0;
    ip = uvone(IR_THROWREF);
    ip[1].r = {0, 15, 0, 0};                    UVOK;
    ip[1].r = {0, 16, 0, 0};                    UVBAD;
    ip[1].r = {1, 15, 0, 0};                    UVBAD;
    ip[1].r = {0, 15, 1, 0};                    UVBAD;

    // THROW 0..2, RETP at 2: one catch_all over the THROW
    static Catch  ks[3];
    static Clause qs[3];
    UvFn *f = uvbegin(16);
    uvemit(f, IR_THROW);
    uvemit(f, IR_RETP);
    ks[0] = Catch{0, 2, -1, 0, 1};
    qs[0] = Clause{};
    qs[0].kind      = CL_CATCHALL;
    qs[0].br.br.disp = 2;
    f->code.catches  = ks;
    f->code.ncatches = 1;
    f->code.clauses  = qs;
    f->code.nclauses = 1;                       UVOK;
    Catch  k = ks[0];
    Clause q = qs[0];
    qs[0].br.br.disp = 1;                       UVBAD;  // no start
    qs[0].br.br.disp = 3;                       UVBAD;
    qs[0].br.br.disp = -1;                      UVBAD;
    qs[0].br.br.disp = 0;                       UVBAD;  // backward, free
    qs[0].br.br.cost = 1;                       UVOK;
    qs[0].br.br.disp = 1;                       UVBAD;  // no start, paid
    qs[0].br.br.disp = -1;                      UVBAD;
    qs[0].br.br.disp = 3;                       UVBAD;
    qs[0] = q;
    qs[0].kind = 4;                             UVBAD;
    qs[0].kind = CL_CATCHALL;  qs[0].tag = 1;   UVBAD;
    qs[0].kind = CL_CATCH;     qs[0].tag = 2;
    qs[0].br.br.x = 10;                         UVOK;
    qs[0].br.br.x = 11;                         UVBAD;
    qs[0].kind = CL_CATCHREF;                   UVBAD;
    qs[0].br.br.x = 10;                         UVBAD;  // the handle
    qs[0].br.br.x = 9;                          UVOK;
    qs[0].tag = 3;                              UVBAD;  // a struct type
    qs[0].tag = 4;                              UVBAD;
    qs[0] = q;
    qs[0].kind = CL_CATCHALLREF;
    qs[0].br.br.x = 15;                         UVOK;
    qs[0].br.br.x = 16;                         UVBAD;
    qs[0] = q;
    ks[0].end = 3;                              UVBAD;  // inside, free
    ks[0].end = 4;                              UVBAD;
    qs[0].br.br.cost = 1;
    ks[0].end = 3;                              UVOK;   // inside, paid
    ks[0].end = 4;                              UVBAD;  // past the end
    ks[0] = Catch{3, 2, -1, 0, 1};              UVBAD;  // start > end
    ks[0] = k;
    f->code.clauses = 0;                        UVBAD;
    f->code.clauses = qs;
    qs[0] = q;
    ks[0] = Catch{2, 2, -1, 0, 1};              UVBAD;  // lands at start
    qs[0].br.br.cost = 1;                       UVOK;
    qs[0] = q;
    ks[0] = Catch{3, 2, -1, 0, 1};              UVBAD;
    ks[0] = Catch{-1, 2, -1, 0, 1};             UVBAD;
    ks[0] = Catch{0, 2, 0, 0, 1};               UVBAD;  // its own parent
    ks[0] = Catch{0, 2, -1, 1, 1};              UVBAD;
    ks[0] = Catch{0, 2, -1, 0, 2};              UVBAD;
    ks[0] = Catch{0, 2, -1, 0, 0};              UVBAD;  // a clause left
    f->code.nclauses = 0;                       UVOK;
    f->code.nclauses = 1;
    ks[0] = k;
    qs[0].br.br.cost = 1;
    f->code.ncatches = -1;                      UVBAD;
    f->code.ncatches = 2;
    ks[1] = Catch{0, 2, 0, 1, 0};               UVOK;   // nested
    ks[1] = Catch{0, 0, 0, 1, 0};               UVOK;
    ks[1] = Catch{0, 2, -1, 1, 0};              UVBAD;  // overlaps
    ks[1] = Catch{2, 2, -1, 1, 0};              UVOK;   // a sibling
    ks[1] = Catch{2, 3, 0, 1, 0};               UVBAD;  // past its parent
    ks[0].end = 3;                              UVOK;
    ks[1] = Catch{1, 2, -1, 1, 0};              UVBAD;
    ks[0] = Catch{2, 3, -1, 0, 1};
    ks[1] = Catch{2, 3, 0, 1, 0};               UVOK;
    ks[1] = Catch{0, 3, 0, 1, 0};               UVBAD;  // before its parent
    ks[0] = k;
    ks[0].end = 3;
    f->code.ncatches = 3;
    ks[1] = Catch{0, 1, 0, 1, 0};
    ks[2] = Catch{1, 3, 0, 1, 0};               UVOK;   // closed, then
    ks[2] = Catch{0, 3, 0, 1, 0};               UVBAD;  //   not
    ks[2] = Catch{1, 2, 1, 1, 0};               UVBAD;  // closed already
    ks[0] = Catch{0, 1, -1, 0, 1};
    ks[1] = Catch{1, 1, -1, 1, 0};
    ks[2] = Catch{1, 1, 1, 1, 0};               UVOK;
    ks[2] = Catch{1, 1, 0, 1, 0};               UVBAD;  // 0 is closed
    static Catch kx[4];                     // the same after a decoy, which
    kx[0] = Catch{0, 0, 0, 0, 0};           //   a chain past -1 would find
    for (i32 i = 0; i < 3; i++) {
        kx[i+1] = ks[i];
    }
    f->code.catches = kx + 1;                   UVBAD;
    f->code.catches = ks;
    f->code.ncatches = 0;
    f->code.nclauses = 0;

    // A clause landing on an acc variant, paid: THROW 0..2, I32ADD 2..4
    // putting slot 5, its variant reading it at 4, RETP. And a clause
    // table that one entry overruns by one, read past its end without
    // the bound (an ASan build sees it).
    static Clause qend[1];
    i32 op = 0;
    for (; op<IR_COUNT && accfield(irinfo[op].flags)<0; op++) {}
    expect(op < IR_COUNT);
    f = uvbegin(16);
    uvemit(f, IR_THROW);
    Cell *p = uvemit(f, IR_I32ADD);
    p[1].r = {5, 1, 2, 0};
    Cell *v = uvemit(f, op);
    u16  *fv[] = {&v[1].r.d, &v[1].r.a, &v[1].r.b, &v[1].r.c};
    *fv[accfield(irinfo[op].flags)] = 5;
    uvemit(f, IR_RETP);
    ks[0] = Catch{0, 2, -1, 0, 1};
    qend[0] = Clause{};
    qend[0].kind       = CL_CATCHALL;
    qend[0].br.br.disp = (i32)(p - f->ir);
    qend[0].br.br.cost = 1;
    f->code.catches  = ks;
    f->code.ncatches = 1;
    f->code.clauses  = qend;
    f->code.nclauses = 1;                       UVOK;
    qend[0].br.br.disp = (i32)(v - f->ir);      UVBAD;  // on the variant
    qend[0].br.br.disp = (i32)(p - f->ir);
    ks[0].nclauses = 2;                         UVBAD;  // past the table
    f->code.ncatches = 0;
    f->code.nclauses = 0;

    // FUEL at 0, CALL at 2 (function 4, (i32) -> (i32)), RETP at 5:
    // with a node, maps at 0, 2 and the return cell 5
    static RefNode ns[2];
    static RefMap  ms[4];
    static RefSpan ls[2];
    f  = uvbegin(16);
    ip = uvemit(f, IR_FUEL);
    ip[1].w.lo = 1;
    ip = uvemit(f, IR_CALL);
    ip[1].r.d  = 5;
    ip[2].w.lo = 3;
    uvemit(f, IR_RETP);                         UVOK;
    ns[0] = RefNode{3, 1, -1};
    ms[0] = RefMap{0, -1};
    ms[1] = RefMap{2, 0};
    ms[2] = RefMap{5, 0};
    f->code.refnodes  = ns;
    f->code.nrefnodes = 1;                      UVBAD;  // no maps
    f->code.refmaps   = ms;
    f->code.nrefmaps  = 3;                      UVOK;
    f->code.nrefmaps  = 2;                      UVBAD;  // the return cell
    f->code.nrefmaps  = 3;
    f->code.nrefnodes = 0;                      UVBAD;  // maps, no nodes
    f->code.nrefmaps  = 0;                      UVOK;
    f->code.nrefnodes = 1;
    f->code.nrefmaps  = 3;
    ms[0].cell = 1;                             UVBAD;  // none at 0
    ms[0].cell = 0;
    ms[1].cell = 0;                             UVBAD;  // twice
    ms[1].cell = 1;                             UVBAD;  // none at 2
    ms[1].cell = 2;
    ms[2].cell = 6;                             UVBAD;  // past the end
    ms[2].cell = 5;
    ms[3] = RefMap{4, -1};
    ms[2].cell = 3;
    ms[3].cell = 5;
    f->code.nrefmaps = 4;                       UVOK;   // one more
    ms[3].cell = 3;                             UVBAD;
    ms[3].cell = 5;
    ms[1].top = 1;                              UVBAD;
    ms[1].top = -2;                             UVBAD;
    ms[1].top = 0;
    ns[0].slot = 15;                            UVOK;
    ns[0].slot = 16;                            UVBAD;
    ns[0].slot = 14;
    ns[0].n    = 2;                             UVOK;   // a span
    ns[0].n    = 3;                             UVBAD;  //   past the frame
    ns[0].n    = 0;                             UVBAD;  //   empty
    ns[0].n    = 1;
    ns[0].slot = 3;
    ns[0].up = 0;                               UVBAD;
    ns[0].up = -2;                              UVBAD;
    ns[0].up = -1;
    ns[1] = RefNode{4, 1, 0};
    f->code.nrefnodes = 2;
    ms[3].top = 1;                              UVOK;
    ns[1].up = 1;                               UVBAD;
    ns[1].up = 0;
    f->code.nrefnodes = -1;                     UVBAD;
    f->code.nrefnodes = 2;
    ls[0] = RefSpan{0, 1};
    ls[1] = RefSpan{15, 1};
    f->code.reflocals  = ls;
    f->code.nreflocals = 2;                     UVOK;
    ls[1].slot = 16;                            UVBAD;
    ls[1].slot = 0;                             UVBAD;  // not increasing
    ls[0].slot = 1;                             UVBAD;
    ls[0].slot = 0;  ls[1].slot = 1;            UVOK;
    ls[1].n = 15;                               UVOK;   // to the frame's end
    ls[1].n = 16;                               UVBAD;
    ls[1].n = 0;                                UVBAD;
    ls[1].n = 1;  ls[0].n = 2;                  UVBAD;  // overlapping
    ls[0].n = 1;                                UVOK;
    f->code.reflocals = 0;                      UVBAD;
    f->code.reflocals = ls;                     UVOK;
    f->code.refmaps   = 0;                      UVBAD;
    f->code.refmaps   = ms;
    f->code.refnodes  = 0;                      UVBAD;
    f->code.refnodes  = ns;                     UVOK;

    uvmod.m.tagtypes = 0;
    uvmod.m.ntags    = 0;
}

// M11: the GC ops' rules (vfgc), only in a GC module, the GC trap
// codes, and CodeGc's presence and patterns (vfcodegc); then the
// disassembler's GC formats.
static void unit_verify_gc()
{
    // Not in a plain module, nor a CodeGc
    Cell *ip = uvone(IR_STRUCTGET32);
    ip[1].ri = {0, 1, 4};                       UVBAD;
    uvgc(1);
    ip = uvone(IR_STRUCTGET32);
    ip[1].ri = {0, 1, 4};                       UVOK;
    uvmod.m.gcrecords = 0;                      UVBAD;  // a store without
    uvmod.m.gcrecords = 1;                              //   a cage (§11.8)
    ip = uvone(IR_ARRAYLEN);
    ip[1].r = {0, 1, 0, 0};
    uvmod.m.gcrecords = 0;                      UVOK;   // fe 8: the stand-in
    uvmod.m.gcrecords = 1;
    ip = uvone(IR_STRUCTGET32);
    ip[1].ri = {0, 1, 4};
    uvfn.code.gc = 0;                           UVOK;   // nothing traced
    uvgc(0);
    ip = uvone(IR_RETP);
    uvfn.code.gc = &uvmod.gc;                   UVBAD;
    uvgc(1);
    ip = uvone(IR_RETP);                        UVOK;
    uvmod.gc.nlocals = -1;                      UVBAD;
    uvmod.gc.nlocals = 0;
    uvmod.m.nrefbits = -1;                      UVBAD;
    uvmod.m.nrefbits = 0;

    // Maps without nodes: a GC Code's (its aliases of traced locals take
    // none), still at every pause point; a plain Code's never. FUEL at
    // 0, CALL at 2, RETP at 5, as unit_verify_exn's (gate r0's
    // fuzz_verify finding: slowverify rejected them all)
    {
        static RefMap ms[3];
        static i32    mw[3];
        UvFn *f = uvbegin(16);
        ip = uvemit(f, IR_FUEL);
        ip[1].w.lo = 1;
        ip = uvemit(f, IR_CALL);
        ip[1].r.d  = 5;
        ip[2].w.lo = 3;
        uvemit(f, IR_RETP);
        ms[0] = RefMap{0, -1};
        ms[1] = RefMap{2, -1};
        ms[2] = RefMap{5, -1};
        uvmod.gc.mapwasm  = mw;
        f->code.refmaps   = ms;
        f->code.nrefmaps  = 3;                  UVOK;
        f->code.nrefmaps  = 2;                  UVBAD;  // the return cell
        ms[1].cell = 1;
        f->code.nrefmaps  = 3;                  UVBAD;  // none at 2
        ms[1].cell = 2;
        mw[2] = -1;                             UVBAD;
        mw[2] = 0;
        f->code.gc = 0;                         UVBAD;  // no CodeGc
        uvgc(0);                                UVBAD;  // a plain module
        uvgc(1);
    }

    // Patterns: -1 or a run of (n+31)/32 words inside m->refbits, more
    // than one behind two more, and the tables present wherever their
    // counts say. FUEL at 0, CALL at 2, RETP at 5, a node at 3 and a span
    // at 40, each of 33 slots.
    {
        static RefNode ns[1];
        static RefMap  ms[3];
        static RefSpan ls[1];
        static i32     mw[3];
        static i32     np[1];
        static i32     sp[1];
        static u32     bits[5];
        UvFn *f = uvbegin(80);
        ip = uvemit(f, IR_FUEL);
        ip[1].w.lo = 1;
        ip = uvemit(f, IR_CALL);
        ip[1].r.d  = 5;
        ip[2].w.lo = 3;
        uvemit(f, IR_RETP);
        ns[0] = RefNode{3, 33, -1};
        ms[0] = RefMap{0, -1};
        ms[1] = RefMap{2, 0};
        ms[2] = RefMap{5, 0};
        ls[0] = RefSpan{40, 33};
        np[0] = sp[0] = -1;
        f->code.refnodes   = ns;
        f->code.nrefnodes  = 1;
        f->code.refmaps    = ms;
        f->code.nrefmaps   = 3;
        f->code.reflocals  = ls;
        f->code.nreflocals = 1;
        uvmod.gc.nodepats  = np;
        uvmod.gc.spanpats  = sp;
        uvmod.gc.mapwasm   = mw;
        uvmod.m.refbits    = bits;
        uvmod.m.nrefbits   = 5;                 UVOK;
        f->code.frameslots = 4000;              UVOK;
        ls[0] = RefSpan{40, PAT_SLOTS+1};       UVOK;   // no pattern
        uvmod.m.nrefbits   = 100;
        sp[0] = 2;                              UVBAD;  // 65 words
        ls[0].n = PAT_SLOTS;                    UVOK;
        ls[0] = RefSpan{40, 33};
        sp[0] = -1;
        uvmod.m.nrefbits   = 5;
        np[0] = 3;                              UVOK;   // words 1 to 4
        np[0] = 4;                              UVBAD;  // past nrefbits
        np[0] = 2;                              UVOK;
        np[0] = 1;                              UVBAD;  // no room in front
        np[0] = -2;                             UVBAD;
        ns[0].n = 32;
        np[0] = 4;                              UVOK;   // one word
        np[0] = 0;                              UVOK;
        ns[0].n = 33;
        np[0] = -1;
        sp[0] = 3;                              UVOK;
        sp[0] = 4;                              UVBAD;
        sp[0] = 1;                              UVBAD;
        sp[0] = -2;                             UVBAD;
        sp[0] = -1;
        uvmod.gc.nodepats = 0;                  UVBAD;
        uvmod.gc.nodepats = np;
        uvmod.gc.spanpats = 0;                  UVBAD;
        uvmod.gc.spanpats = sp;
        uvmod.gc.mapwasm  = 0;                  UVBAD;
        uvmod.gc.mapwasm  = mw;
        uvmod.m.nrefbits  = -1;                 UVBAD;  // refbits set
        uvmod.m.nrefbits  = 5;
        uvmod.m.refbits   = 0;                  UVBAD;
        uvmod.m.refbits   = bits;
        uvmod.m.nrefbits  = 0;                  UVOK;   // patterns all -1

        // No CodeGc: traced nodes and locals are fine in a plain
        // module's Code (exnref), never in a GC module's
        f->code.gc = 0;                         UVBAD;  // nodes, maps, spans
        f->code.nreflocals = 0;                 UVBAD;  // nodes and maps
        f->code.nreflocals = 1;
        f->code.nrefnodes  = 0;
        f->code.nrefmaps   = 0;                 UVBAD;  // spans only
        uvgc(0);                                UVOK;
        f->code.nrefnodes  = 1;
        f->code.nrefmaps   = 3;                 UVOK;
        uvgc(1);
        uvmod.m.refbits  = 0;
        uvmod.m.nrefbits = 0;
    }

    // TRAP: the GC codes in a GC module only
    ip = uvone(IR_TRAP);
    ip[1].w = {SWASHM_TRAP_NULLI31, 0};         UVOK;
    ip[1].w = {SWASHM_TRAP_NULLI31+1, 0};       UVBAD;
    uvgc(0);
    uvfn.code.gc = 0;                           UVBAD;
    ip[1].w = {SWASHM_TRAP_CAST, 0};            UVBAD;
    ip[1].w = {SWASHM_TRAP_INTERNAL, 0};        UVOK;
    uvgc(1);

    // Struct accesses: s <= fe <= GC_MAXSTRUCT
    ip = uvone(IR_STRUCTGET8S);
    ip[1].ri = {0, 1, 1};                       UVOK;
    ip[1].ri.i = 0;                             UVBAD;
    ip[1].ri.i = GC_MAXSTRUCT;                  UVOK;
    ip[1].ri.i = GC_MAXSTRUCT+1;                UVBAD;
    ip[1].ri.i = -1;                            UVBAD;
    ip = uvone(IR_STRUCTSETV);
    ip[1].ri = {14, 15, 16};                    UVOK;
    ip[1].ri.i = 15;                            UVBAD;
    ip[1].ri = {15, 15, 16};                    UVBAD;  // v128 at 15
    ip = uvone(IR_STRUCTGET64);
    ip[1].ri = {0, 1, 7};                       UVBAD;
    ip[1].ri.i = 8;                             UVOK;

    // M12's container barriers: DX as GLOBALSET and TABLESET, a global
    // or table in ri.i, in any GC module (a store with a cage or not)
    ip = uvone(IR_GLOBALSETREF);
    ip[1].ri = {5, 0, 1};                       UVOK;
    ip[1].ri.i = 2;                             UVBAD;  // nglobals 2
    ip[1].ri = {16, 0, 1};                      UVBAD;  // past the frame
    ip[1].ri = {5, 0, 1};
    uvmod.m.gcrecords = 0;                      UVOK;
    uvmod.m.gcrecords = 1;
    uvgc(0);
    uvfn.code.gc = 0;                           UVBAD;  // a plain module
    uvgc(1);
    ip = uvone(IR_TABLESETREF);
    ip[1].ri = {5, 6, 5};                       UVOK;
    ip[1].ri.i = 6;                             UVBAD;  // ntables 6
    ip[1].ri = {5, 16, 5};                      UVBAD;
    ip[1].ri = {5, 6, 5};
    uvgc(0);
    uvfn.code.gc = 0;                           UVBAD;
    uvgc(1);

    // Abstract casts: CK_* | CK_NULL
    ip = uvone(IR_REFTEST);
    ip[1].ri = {0, 1, CK_ARRAY|CK_NULL};        UVOK;
    ip[1].ri.i = CK_ARRAY+1;                    UVBAD;
    ip[1].ri.i = CK_NULL<<1;                    UVBAD;
    ip = uvone(IR_BRONCASTF);
    ip[1].r = {0, 1, CK_I31|CK_NULL, 0};        UVOK;
    ip[1].r.b = CK_ARRAY+1;                     UVBAD;
    ip[1].r.b = CK_TOP;                         UVOK;
    ip[2].w = {1, 0};                           UVBAD;  // no type
    ip[2].w = {0, 1};                           UVBAD;
    ip[2].w = {0, 0};
    ip[1].r.d = 1;                              UVBAD;

    // Concrete casts: the type's depth | final
    ip = uvone(IR_REFCASTTN);
    ip[1].ri = {0, 1, 10};
    ip[2].w = {GC_CASTFINAL, 0};                UVOK;
    ip[2].w = {0, 0};                           UVBAD;
    ip[2].w = {GC_CASTFINAL, 1};                UVBAD;
    ip[1].ri.i = 14;
    ip[2].w = {1, 0};                           UVOK;
    ip[2].w = {1|GC_CASTFINAL, 0};              UVBAD;
    ip[1].ri.i = 1;                             // a function type
    ip[2].w = {0, 0};                           UVOK;
    ip[1].ri.i = 16;                            UVBAD;
    uvmod.types[14].depth = SWASHM_MAXSUBDEPTH + 1;
    ip[1].ri.i = 14;
    ip[2].w = {SWASHM_MAXSUBDEPTH+1, 0};        UVBAD;
    uvmod.types[14].depth = 1;
    ip = uvone(IR_BRONCASTT);
    ip[1].r = {0, 1, 0, 2};
    ip[2].w = {14, 1};                          UVOK;
    ip[1].r.b = CK_NULL;                        UVOK;
    ip[1].r.b = CK_STRUCT;                      UVBAD;
    ip[1].r.b = 0;
    ip[2].w = {14, 0};                          UVBAD;
    ip[2].w = {16, 0};                          UVBAD;
    uvmod.types[14].depth = SWASHM_MAXSUBDEPTH;     // its own depth rule,
    ip[2].w = {14, SWASHM_MAXSUBDEPTH};         UVOK;   //   not CAST's
    uvmod.types[14].depth = SWASHM_MAXSUBDEPTH + 1;
    ip[2].w = {14, SWASHM_MAXSUBDEPTH+1};       UVBAD;
    uvmod.types[14].depth = 1;

    // Allocation: each layout immediate its type's own
    ip = uvone(IR_STRUCTNEW);
    ip[2].w = {10, 24};                         UVOK;
    ip[1].r.d = 14;                             UVOK;   // 2 fields
    ip[1].r.d = 15;                             UVBAD;
    ip[1].r.d = 0;
    ip[1].r.a = 3;                              UVBAD;
    ip[1].r.a = 0;
    ip[2].w = {10, 16};                         UVBAD;  // not its bytes
    ip[2].w = {12, 1};                          UVBAD;  // an array
    ip[2].w = {1, 0};                           UVBAD;  // a function
    ip[2].w = {16, 0};                          UVBAD;
    ip[2].w = {15, 24};                         UVOK;
    ip[1].r.d = 14;                             UVOK;   // v128: 2 slots
    ip[1].r.d = 15;                             UVBAD;
    ip[1].r.d = 0;
    ip[0].op = IR_STRUCTNEW8;                   UVBAD;  // a v128 field
    ip[2].w = {10, 24};                         UVBAD;  // an i32 field
    ip[0].op = IR_STRUCTNEW4;                   UVBAD;  // an i64 field
    ip[2].w = {11, 16};                         UVOK;
    uvmod.types[11].nparams = 0;                // an empty struct: base 1,
    uvmod.types[11].size    = 8;                //   so r.d is in the frame
    ip[0].op = IR_STRUCTNEW;
    ip[2].w = {11, 8};
    ip[1].r.d = 15;                             UVOK;
    ip[1].r.d = 16;                             UVBAD;
    uvmod.types[11].nparams = 2;
    uvmod.types[11].size    = 16;
    ip = uvone(IR_STRUCTNEWD);
    ip[1].ri = {15, 0, 11};                     UVOK;
    ip[1].ri.i = 12;                            UVBAD;
    ip[1].ri.i = 16;                            UVBAD;
    ip = uvone(IR_ARRAYNEWFIXED);
    ip[2].w = {12, 16};                         UVOK;   // n i8 slots
    ip[1].r.d = 1;                              UVBAD;
    ip[1].r.d = 0;
    ip[1].r.a = 1;                              UVBAD;  // not its log2
    ip[2].w = {13, 8};
    ip[1].r.a = 4;                              UVOK;   // 2 slots each
    ip[2].w = {13, 9};                          UVBAD;
    ip[2].w = {13, 0};
    ip[1].r.d = 15;                             UVOK;   // at least 1
    ip[2].w = {13, 0x80000000};                 UVBAD;
    ip[2].w = {10, 0};                          UVBAD;  // a struct
    ip = uvone(IR_ARRAYNEW);
    ip[1].r = {0, 1, 2, 0};
    ip[2].w = {12, 0};                          UVOK;
    ip[1].r.c = 1;                              UVBAD;
    ip[1].r.c = 3;
    ip[2].w = {14, 0};                          UVOK;
    ip[2].w = {14, 1};                          UVBAD;
    ip[2].w = {12, 0};
    ip[1].r.c = 0;
    uvmod.types[12].size = 3;                   UVBAD;  // not 1 << lg
    uvmod.types[12].size = 1;                   UVOK;
    ip[1].r.c = 4;
    ip[2].w = {13, 0};                          UVBAD;  // a v128: V
    ip[0].op = IR_ARRAYNEWV;                    UVOK;
    ip[1].r.a = 15;                             UVBAD;  // width 2
    ip[1].r.a = 1;
    ip[1].r.c = 3;
    ip[2].w = {14, 0};                          UVBAD;
    ip[0].op = IR_ARRAYNEWD;
    ip[1].r.a = 0;                              UVOK;
    ip[1].r.a = 1;                              UVBAD;
    ip[1].r.a = 0;
    ip[0].op = IR_ARRAYNEWDATA;                 UVOK;
    ip[2].w.hi = 1;                             UVBAD;  // no data 1
    ip[0].op = IR_ARRAYNEWELEM;                 UVOK;
    ip[2].w.hi = 2;                             UVBAD;
    ip[2].w = {11, 0};                          UVBAD;  // a struct

    // Bulk ops
    ip = uvone(IR_ARRAYFILL);
    ip[1].r = {0, 1, 2, 3};
    ip[2].w = {12, 0};                          UVOK;
    ip[2].w = {12, 1};                          UVBAD;
    ip[2].w = {13, 0};                          UVBAD;  // a v128: V
    ip[0].op = IR_ARRAYFILLV;                   UVOK;
    ip[1].r.d = 15;                             UVBAD;  // width 2
    ip[1].r.d = 0;
    ip[2].w = {12, 0};                          UVBAD;
    ip = uvone(IR_ARRAYCOPY);
    ip[1].r = {0, 1, 2, 3};
    ip[2].w = {14, 15};                         UVOK;
    ip[2].w = {14, 16};                         UVBAD;  // n's slot
    ip[2].w = {10, 15};                         UVBAD;
    ip = uvone(IR_ARRAYINITDATA);
    ip[1].r = {4, 1, 2, 3};
    ip[2].w = {12, 0};                          UVOK;
    ip[2].w = {12, 1};                          UVBAD;
    ip[2].w = {11, 0};                          UVBAD;
    ip[0].op = IR_ARRAYINITELEM;
    ip[2].w = {14, 1};                          UVOK;
    ip[2].w = {14, 2};                          UVBAD;

    // Slots only
    ip = uvone(IR_ARRAYGETV);
    ip[1].r = {14, 1, 2, 0};                    UVOK;
    ip[1].r.d = 15;                             UVBAD;
    ip[1].r.d = 14;
    ip[1].r.c = 1;                              UVBAD;
    ip = uvone(IR_REFEQ);
    ip[1].r = {0, 1, 15, 0};                    UVOK;
    ip[1].r.b = 16;                             UVBAD;

    // The disassembler
    UvFn *f = uvbegin(16);
    ip = uvemit(f, IR_STRUCTNEW);
    ip[2].w = {10, 24};
    ip = uvemit(f, IR_ARRAYNEWDATA);
    ip[1].r = {2, 3, 4, 0};
    ip[2].w = {12, 0};
    ip = uvemit(f, IR_REFCASTT);
    ip[1].ri = {5, 2, 14};
    ip[2].w = {1, 0};
    ip = uvemit(f, IR_ARRAYCOPY);
    ip[1].r = {0, 1, 2, 3};
    ip[2].w = {14, 9};
    ip = uvemit(f, IR_BRONCASTT);
    ip[1].r = {0, 5, CK_NULL, 2};
    ip[2].w = {10, GC_CASTFINAL};
    uvto(f, ip+3, f->len);
    uvemit(f, IR_RETP);                         UVOK;
    Arena a = {uvscratch, uvscratch + countof(uvscratch)};
    swashm_Str s = disasm(&a, &uvmod.m, &f->code, 0);
    expect(streq(s, cstr(
        " 0  STRUCTNEW base s0, type 10, bytes 24\n"
        " 3  ARRAYNEWDATA s2, s3, s4, type 12, lg 0, data 0\n"
        " 6  REFCASTT s5, s2, type 14, depth 1\n"
        " 9  ARRAYCOPY s0, s1, s2, s3, type 14, n s9\n"
        "12  BRONCASTT s5, 256, type 10, depth 0 final"
        "  fuel 0/2   → 16\n"
        "16  RETP\n")));
    uvgc(0);
}

static void unit_verify()
{
    uvinit();
    unit_verify_fixture();
    unit_verify_code();
    unit_verify_slots();
    unit_verify_indexes();
    unit_verify_calls();
    unit_verify_branches();
    unit_verify_offmap();
    unit_verify_windows();
    unit_verify_bigbody();
    unit_verify_tightperm();
    unit_verify_irlen();
    unit_verify_link();
    unit_verify_disasm();
    unit_verify_acc();
    unit_verify_mutations();
    unit_verify_tail();
    unit_verify_memx();
    unit_verify_ref();
    unit_verify_exn();
    unit_verify_gc();
}
