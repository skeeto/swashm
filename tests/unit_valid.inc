// unit_valid.inc: unit tests for valid.cpp: every instruction class,
// control frames and unreachable code, branch typing, the work budget,
// the frame bound, error order and messages (§5.4, §5.5, §9.3)
//
// Included by unit.cpp, which provides expect and has included the whole
// unity build. Bodies are hand-encoded code section entries (the locals,
// then the expression), validated against a hand-built module through
// vfunc, validfunc with the Vstate exposed, whose test-build trace says
// which hooks ran (M0's null translator does nothing else visible). Many
// cases are the spec suite's, named by file and line. They need a real
// reader: with M0's stub only the stub's own failure is checked. Owner:
// M1 valid; M6 tail adds the tail calls; M7 memv multi-memory and
// memory64; M9 valid typed function references; M10 exnfront exception
// handling (unit_vexn), with tags and types 24-27 its own; M11 valid GC
// (unit_vgc, unit_vconstgc), with types 28-39, elem 2 and the letters
// a, A, q, j, J, s, y, #nn and %nn its own.
//
// This is free and unencumbered software released into the public domain.

alignas(16) static byte unit_vmem[24<<20];  // perm, then scratch
static u8 unit_vbody[1<<18];                // the module: a body, a tail

struct VT {                     // a module, a loader, one body's results
    swashm_Module m;
    DefType       types[40];    // 12-23 for M9's typed references, 24-27
    ValType       vals[40][8];  //   for M10's tags, 28-39 for M11's GC
    FieldType     fields[40][4];
    i32           supers[1];    // type 32's display
    u32           tagtypes[4];
    ValType       wide[1000];   // type 10: [] -> [1000 x i32];
    ValType       widev[1000];  //   type 11: [] -> [1000 x v128]
    u32           functypes[8];
    TableDef      tables[3];    // M7 cases use a third
    Limits        mems[3];      // likewise memories
    GlobalDef     globals[4];
    ElemSeg       elems[3];
    u8            refs[1];
    i32           func;         // the body's function index
    i32           datacount;
    i64           work;         // the budget, 0 for the usual
    iz            scratchcap;
    i64           used;         // work the body took
    Code          code;
    Loader        ld;
    Arena         perm, scratch;
    Vstate        v;
};

// One type from its letters, advancing *p: R and E are (ref func) and
// (ref extern), a digit d (ref null $d), and !d (ref $d). GC's (M11): a
// and A anyref and (ref any), q eqref, j and J i31ref and (ref i31), s
// structref, y arrayref, #nn (ref null $nn) and %nn (ref $nn).
static ValType unit_vletter(char const **p)
{
    char c = *(*p)++;
    switch (c) {
    case 'i': return VT_I32;
    case 'I': return VT_I64;
    case 'f': return VT_F32;
    case 'F': return VT_F64;
    case 'v': return VT_V128;
    case 'r': return VT_FUNCREF;
    case 'e': return VT_EXTERNREF;
    case 'R': return HT_FUNC;
    case 'E': return HT_EXTERN;
    case 'x': return VT_EXNREF;
    case 'X': return HT_EXN;
    case '!': return vtref((u32)(*(*p)++ - '0'), 0);
    case 'a': return HT_ANY | VT_NULLABLE;
    case 'A': return HT_ANY;
    case 'q': return HT_EQ | VT_NULLABLE;
    case 'j': return HT_I31 | VT_NULLABLE;
    case 'J': return HT_I31;
    case 's': return HT_STRUCT | VT_NULLABLE;
    case 'y': return HT_ARRAY | VT_NULLABLE;
    case '#':
    case '%': {
        u32 i = (u32)((*p)[0] - '0')*10 + (u32)((*p)[1] - '0');
        *p += 2;
        return vtref(i, c == '#');
    }
    }
    return c>='0' && c<='9' ? vtref((u32)(c - '0'), 1) : VT_BOT;
}

// Type i from "params:results" in unit_vletter's letters: final, its
// own canon, no supertype.
static void unit_vtype(VT *t, i32 i, char const *sig)
{
    DefType *d = t->types + i;
    *d = DefType{};
    d->kind  = DT_FUNC;
    d->final = 1;
    d->super = -1;
    d->canon = i;
    d->vals  = t->vals[i];
    i32 n = 0;
    while (*sig != ':') {
        d->vals[n++] = unit_vletter(&sig);
    }
    d->nparams = n;
    for (sig++; *sig;) {
        d->vals[n++] = unit_vletter(&sig);
    }
    d->nresults = n - d->nparams;
}

// The module: types 0-11; function 0 imported (type 2), 1 the body
// (type 0 unless changed), 2 (type 1), 3 (type 10), 4 (type 11); table 0
// funcref, 1 externref; one memory; global 0 const i32, 1 mut i64, 2 mut
// funcref, 3 mut v128; elem 0 funcref, 1 externref; 2 data segments;
// only function 2 declared for ref.func.
static void unit_vinit(VT *t)
{
    *t = VT{};
    unit_vtype(t, 0, ":");
    unit_vtype(t, 1, "i:i");
    unit_vtype(t, 2, "iI:f");
    unit_vtype(t, 3, ":iI");
    unit_vtype(t, 4, "ii:ii");
    unit_vtype(t, 5, "v:v");
    unit_vtype(t, 6, ":i");
    unit_vtype(t, 7, "i:");
    unit_vtype(t, 8, ":v");
    unit_vtype(t, 9, "if:I");
    for (i32 i = 0; i < 1000; i++) {
        t->wide[i]  = VT_I32;
        t->widev[i] = VT_V128;
    }
    t->types[10] = DefType{};
    t->types[10].vals     = t->wide;
    t->types[10].nresults = 1000;
    t->types[11] = DefType{};
    t->types[11].vals     = t->widev;
    t->types[11].nresults = 1000;
    for (i32 i = 10; i < 12; i++) {
        t->types[i].final = 1;
        t->types[i].super = -1;
        t->types[i].canon = i;
    }

    swashm_Module *m = &t->m;
    m->features     = SWASHM_F_V2;
    m->ntypes       = 12;
    m->types        = t->types;
    t->functypes[0] = 2;
    t->functypes[1] = 0;
    t->functypes[2] = 1;
    t->functypes[3] = 10;
    t->functypes[4] = 11;
    m->functypes    = t->functypes;
    m->nfuncs       = 5;
    m->nfuncimports = 1;
    t->tables[0].type = VT_FUNCREF;
    t->tables[1].type = VT_EXTERNREF;
    m->tables       = t->tables;
    m->ntables      = 2;
    m->mems         = t->mems;
    m->nmems        = 1;
    t->globals[0].type = VT_I32;
    t->globals[1].type = VT_I64;
    t->globals[1].mut  = 1;
    t->globals[2].type = VT_FUNCREF;
    t->globals[2].mut  = 1;
    t->globals[3].type = VT_V128;
    t->globals[3].mut  = 1;
    m->globals      = t->globals;
    m->nglobals     = 4;
    t->elems[0].type = VT_FUNCREF;
    t->elems[1].type = VT_EXTERNREF;
    m->elems        = t->elems;
    m->nelems       = 2;
    m->ndatas       = 2;
    t->refs[0]      = 1<<2;
    t->func         = 1;
    t->datacount    = 2;
    t->scratchcap   = 16<<20;
}

// Validate unit_vbody[0, len) as function t->func's entry, in a module
// of modlen bytes: the bytes past len are what follows the entry.
static Err unit_vgo(VT *t, iz len, iz modlen)
{
    t->perm    = Arena{unit_vmem, unit_vmem + (1<<20)};
    t->scratch = Arena{unit_vmem + (1<<20), unit_vmem + (1<<20) + t->scratchcap};
    t->code    = Code{};
    t->v       = Vstate{};
    Loader *ld = &t->ld;
    *ld = Loader{};
    ld->m         = &t->m;
    ld->perm      = &t->perm;
    ld->scratch   = &t->scratch;
    ld->base      = unit_vbody;
    ld->len       = modlen;
    ld->work      = t->work ? t->work : 16*modlen + (1<<20);
    ld->features  = t->m.features;
    ld->refs      = t->refs;
    ld->datacount = t->datacount;
    i64    budget = ld->work;
    byte  *end    = t->scratch.end;
    Reader r      = {unit_vbody, unit_vbody+len, unit_vbody, &ld->err};
    vfunc(ld, t->func, &r, &t->code, &t->v);
    expect(t->scratch.end == end);          // scratch restored
    t->used = budget - ld->work;
    return ld->err;
}

static b32 unit_vcase(VT *t, i32 line, i32 status, char const *msg, u8 *body,
                      iz len)
{
    xcpy(unit_vbody, body, len);
    Err e  = unit_vgo(t, len, len);
    b32 ok = e.status==status && (!msg || streq(e.message, cstr(msg)));
    if (!ok) {
        fprintf(stderr, "unit_valid.inc:%d: got %d \"%.*s\"\n", line,
                e.status, (int)e.message.len, (char *)e.message.data);
    }
    expect(ok);
    return ok;
}

// A body and its outcome: status, and the message unless 0.
#define VCASE(t, status, msg, ...)                                      \
    do {                                                                \
        u8 b_[] = {__VA_ARGS__};                                        \
        unit_vcase(t, __LINE__, status, msg, b_, countof(b_));          \
    } while (0)
#define VOK(t, ...)       VCASE(t, SWASHM_OK, 0, __VA_ARGS__)
#define VBAD(t, msg, ...) VCASE(t, SWASHM_INVALID, msg, __VA_ARGS__)
#define VMAL(t, msg, ...) VCASE(t, SWASHM_MALFORMED, msg, __VA_ARGS__)

// The hooks the last body ran, by wop: -1 xbegin, -2 xfinish.
static b32 unit_vtrace(VT *t, i32 *wops, i32 n)
{
    b32 ok = t->v.nhooks == n;
    for (i32 i = 0; ok && i<n; i++) {
        ok = t->v.trace[i].wop == wops[i];
    }
    return ok;
}

#define VTRACE(t, ...)                                                  \
    do {                                                                \
        i32 w_[] = {__VA_ARGS__};                                       \
        expect(unit_vtrace(t, w_, countof(w_)));                        \
    } while (0)

// Whether the reader is real: M0's stub fails every read.
static b32 unit_vreader()
{
    u8     b[1] = {};
    Err    e    = {};
    Reader r    = {b, b+1, b, &e};
    readu32(&r);
    return !e.status;
}

// Instruction classes, each valid, then each context check that fails.
static void unit_vclasses(VT *t)
{
    // SIMPLE, CONST, PARAM
    VOK(t, 0x00, 0x41,0x01, 0x41,0x02, 0x6a, 0x45, 0x1a,
           0x42,0x05, 0x50, 0x1a,
           0x43,0x00,0x00,0x80,0x3f, 0x8b, 0x1a,
           0x44,0,0,0,0,0,0,0xf0,0x3f, 0x9a, 0xbd, 0xa7, 0x1a,
           0x01, 0x0b);
    VOK(t, 0x00, 0x42,0x01, 0x42,0x02, 0x41,0x01, 0x1b, 0x1a,
           0xd0,0x70, 0xd0,0x70, 0x41,0x00, 0x1c,0x01,0x70, 0x1a, 0x0b);
    VOK(t, 0x00, 0x43,0,0,0,0, 0xfc,0x00, 0x41,0x01, 0xc0, 0x6a, 0x1a, 0x0b);

    // LOCAL, GLOBAL: locals 2 x i32, 1 x i64
    VOK(t, 0x02, 0x02,0x7f, 0x01,0x7e, 0x20,0x02, 0x50, 0x21,0x01,
           0x20,0x00, 0x22,0x01, 0x1a, 0x0b);
    VBAD(t, "unknown local 3", 0x02, 0x02,0x7f, 0x01,0x7e, 0x20,0x03, 0x0b);
    VBAD(t, "type mismatch", 0x01, 0x01,0x7e, 0x41,0x00, 0x21,0x00, 0x0b);
    VOK(t, 0x00, 0x23,0x00, 0x1a, 0x23,0x01, 0x24,0x01, 0x23,0x03,
           0x24,0x03, 0x0b);
    VBAD(t, "unknown global 4", 0x00, 0x23,0x04, 0x1a, 0x0b);
    VBAD(t, "global is immutable", 0x00, 0x41,0x01, 0x24,0x00, 0x0b);
    VBAD(t, "global is immutable", 0x00, 0x42,0x01, 0x24,0x00, 0x0b);
    t->m.features = SWASHM_F_V2 | SWASHM_F_EXTCONST;    // 3.0's text
    VBAD(t, "immutable global", 0x00, 0x41,0x01, 0x24,0x00, 0x0b);
    t->m.features = SWASHM_F_V2;
    VBAD(t, "type mismatch", 0x00, 0x41,0x01, 0x24,0x01, 0x0b);

    // MEMORY
    VOK(t, 0x00, 0x41,0x00, 0x28,0x02,0x00, 0x1a,
           0x41,0x00, 0x29,0x03,0x08, 0x1a,
           0x41,0x00, 0x30,0x00,0x00, 0x1a,
           0x41,0x00, 0x41,0x01, 0x36,0x02,0x80,0x80,0x04,
           0x41,0x00, 0x43,0,0,0,0, 0x38,0x00,0x00,
           0x3f,0x00, 0x40,0x00, 0x1a, 0x0b);
    VBAD(t, "alignment must not be larger than natural",
         0x00, 0x41,0x00, 0x28,0x03,0x00, 0x1a, 0x0b);
    VBAD(t, "alignment must not be larger than natural",
         0x00, 0x41,0x00, 0x2c,0x01,0x00, 0x1a, 0x0b);
    VBAD(t, "alignment must not be larger than natural",       // align 31
         0x00, 0x41,0x00, 0x28,0x1f,0x00, 0x1a, 0x0b);
    VMAL(t, "malformed memop flags", 0x00, 0x41,0x00, 0x28,0x20,0x00, 0x0b);
    VMAL(t, "zero byte expected", 0x00, 0x3f,0x01, 0x1a, 0x0b);
    VMAL(t, "zero byte expected", 0x00, 0x3f,0x80,0x00, 0x1a, 0x0b);
    VMAL(t, "zero byte expected", 0x00, 0x41,0x00, 0x40,0x01, 0x1a, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x42,0x00, 0x28,0x02,0x00, 0x1a, 0x0b);
    t->m.nmems = 0;
    VBAD(t, "unknown memory 0", 0x00, 0x41,0x00, 0x28,0x02,0x00, 0x1a, 0x0b);
    VBAD(t, "unknown memory 0", 0x00, 0x3f,0x00, 0x1a, 0x0b);
    VBAD(t, "unknown memory 0",         // the memory before the alignment
         0x00, 0x41,0x00, 0x28,0x05,0x00, 0x1a, 0x0b);
    VMAL(t, "malformed memop flags",    // decoding before the memory
         0x00, 0x41,0x00, 0x28,0x21,0x00, 0x1a, 0x0b);
    t->m.nmems = 1;

    // TABLE
    VOK(t, 0x00, 0x41,0x00, 0x25,0x00, 0x1a,
           0x41,0x00, 0xd0,0x6f, 0x26,0x01,
           0xfc,0x10,0x01, 0x1a,
           0xd0,0x70, 0x41,0x01, 0xfc,0x0f,0x00, 0x1a,
           0x41,0x00, 0xd0,0x70, 0x41,0x01, 0xfc,0x11,0x00, 0x0b);
    VBAD(t, "unknown table 2", 0x00, 0x41,0x00, 0x25,0x02, 0x1a, 0x0b);
    VBAD(t, "unknown table 2", 0x00, 0xfc,0x10,0x02, 0x1a, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x41,0x00, 0xd0,0x70, 0x26,0x01, 0x0b);

    // BULK
    VOK(t, 0x00, 0x41,0x00, 0x41,0x00, 0x41,0x00, 0xfc,0x08,0x01,0x00,
           0xfc,0x09,0x01,
           0x41,0x00, 0x41,0x00, 0x41,0x00, 0xfc,0x0a,0x00,0x00,
           0x41,0x00, 0x41,0x00, 0x41,0x00, 0xfc,0x0b,0x00,
           0x41,0x00, 0x41,0x00, 0x41,0x00, 0xfc,0x0c,0x01,0x01,
           0xfc,0x0d,0x00,
           0x41,0x00, 0x41,0x00, 0x41,0x00, 0xfc,0x0e,0x01,0x01, 0x0b);
    VBAD(t, "unknown data segment 2", 0x00, 0xfc,0x09,0x02, 0x0b);
    VBAD(t, "unknown elem segment 2", 0x00, 0xfc,0x0d,0x02, 0x0b);
    VBAD(t, "type mismatch",            // externref segment, funcref table
         0x00, 0x41,0x00, 0x41,0x00, 0x41,0x00, 0xfc,0x0c,0x01,0x00, 0x0b);
    VBAD(t, "type mismatch",
         0x00, 0x41,0x00, 0x41,0x00, 0x41,0x00, 0xfc,0x0e,0x00,0x01, 0x0b);
    VMAL(t, "zero byte expected",
         0x00, 0x41,0x00, 0x41,0x00, 0x41,0x00, 0xfc,0x0a,0x00,0x01, 0x0b);
    t->datacount = -1;
    VMAL(t, "data count section required", 0x00, 0xfc,0x09,0x00, 0x0b);
    t->m.nmems = 0;
    VMAL(t, "data count section required",      // binary.wast
         0x00, 0x41,0x00, 0x41,0x00, 0x41,0x00, 0xfc,0x08,0x00,0x00, 0x0b);
    t->datacount = 2;
    VBAD(t, "unknown memory 0",                 // memory_init.wast 227
         0x00, 0x41,0x00, 0x41,0x00, 0x41,0x00, 0xfc,0x08,0x05,0x00, 0x0b);
    t->m.nmems = 1;

    // REF
    VOK(t, 0x00, 0xd0,0x6f, 0xd1, 0x1a, 0xd2,0x02, 0xd1, 0x1a, 0x0b);
    VBAD(t, "undeclared function reference 1", 0x00, 0xd2,0x01, 0x1a, 0x0b);
    VBAD(t, "unknown function 5", 0x00, 0xd2,0x05, 0x1a, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x41,0x00, 0xd1, 0x1a, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0xd1, 0x1a, 0x0b);
    VMAL(t, "malformed reference type", 0x00, 0xd0,0x7f, 0x1a, 0x0b);
    VMAL(t, "integer representation too long", 0x00, 0xd0,0xf0, 0x1a, 0x0b);

    // CALL
    VOK(t, 0x00, 0x41,0x01, 0x42,0x02, 0x10,0x00, 0x1a,
           0x41,0x01, 0x42,0x02, 0x41,0x00, 0x11,0x02,0x00, 0x1a,
           0x41,0x01, 0x10,0x02, 0x1a, 0x0b);
    VBAD(t, "unknown function 5", 0x00, 0x10,0x05, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x42,0x02, 0x41,0x01, 0x10,0x00, 0x1a, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x41,0x00, 0x11,0x00,0x01, 0x0b);
    VBAD(t, "unknown type", 0x00, 0x41,0x00, 0x11,0x0c,0x00, 0x0b);
    VBAD(t, "unknown table 5",          // the table before the type
         0x00, 0x41,0x00, 0x11,0x0c,0x05, 0x0b);
    VBAD(t, "type mismatch",            // the index on top
         0x00, 0x41,0x01, 0x42,0x02, 0x11,0x02,0x00, 0x1a, 0x0b);

    // Unknown opcodes, and an index past the numbered messages
    VMAL(t, "illegal opcode", 0x00, 0x06, 0x0b);
    VMAL(t, "illegal opcode", 0x00, 0x27, 0x0b);
    VMAL(t, "illegal opcode", 0x00, 0xff, 0x0b);
    VMAL(t, "illegal opcode", 0x00, 0xfc,0x12, 0x0b);
    VMAL(t, "illegal opcode", 0x00, 0xfc,0x92,0x80,0x00, 0x0b);  // 18, padded
    VBAD(t, "unknown local", 0x00, 0x20,0x0a, 0x1a, 0x0b);
    VBAD(t, "unknown local 9", 0x00, 0x20,0x09, 0x1a, 0x0b);
}

// Blocks, branches and unreachable code (block, br_table, if,
// unreached-valid, unreached-invalid, select).
static void unit_vcontrol(VT *t)
{
    // Results and params: block, loop, if, else
    VOK(t, 0x00, 0x02,0x7f, 0x41,0x01, 0x0b, 0x1a, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x02,0x7f, 0x0b, 0x1a, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x02,0x7f, 0x42,0x01, 0x0b, 0x1a, 0x0b);
    VBAD(t, "type mismatch",
         0x00, 0x02,0x7f, 0x41,0x01, 0x41,0x01, 0x0b, 0x1a, 0x0b);
    VOK(t, 0x00, 0x41,0x01, 0x41,0x02, 0x02,0x04, 0x0b, 0x1a, 0x1a, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x41,0x01, 0x02,0x04, 0x0b, 0x1a, 0x1a, 0x0b);
    VOK(t, 0x00, 0x02,0x03, 0x41,0x01, 0x42,0x02, 0x0b, 0x1a, 0x1a, 0x0b);
    VOK(t, 0x00, 0x41,0x01, 0x03,0x01, 0x0c,0x00, 0x0b, 0x1a, 0x0b);
    VBAD(t, "type mismatch",            // a loop's label is its params
         0x00, 0x41,0x01, 0x03,0x01, 0x1a, 0x0c,0x00, 0x0b, 0x1a, 0x0b);
    VOK(t, 0x00, 0x41,0x01, 0x04,0x7f, 0x41,0x01, 0x05, 0x41,0x02, 0x0b,
           0x1a, 0x0b);
    VBAD(t, "type mismatch",
         0x00, 0x41,0x01, 0x04,0x7f, 0x42,0x01, 0x05, 0x41,0x02, 0x0b,
         0x1a, 0x0b);
    VBAD(t, "type mismatch",            // if.wast $type-no-else-vs-num
         0x00, 0x41,0x01, 0x04,0x7f, 0x41,0x01, 0x0b, 0x1a, 0x0b);
    VOK(t, 0x00, 0x41,0x01, 0x41,0x02, 0x41,0x01, 0x04,0x04, 0x0b,
           0x1a, 0x1a, 0x0b);            // params = results without else
    VBAD(t, "type mismatch", 0x00, 0x04,0x40, 0x0b, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x42,0x00, 0x04,0x40, 0x0b, 0x0b);
    VBAD(t, "unknown type", 0x00, 0x02,0x0c, 0x0b, 0x0b);  // 10 and up
    VOK(t, 0x00, 0x02,0x80,0x00, 0x0b, 0x0b);   // type 0, padded
    VMAL(t, "malformed reference type", 0x00, 0x02,0x50, 0x0b, 0x0b);
    VMAL(t, "integer representation too long", 0x00, 0x02,0xff,0x7f, 0x0b,
         0x0b);
    // The reference wraps an s33 type index to i32: 2^31 and up is
    // negative, so its value_type fallback fails on the first byte
    VMAL(t, "integer representation too long",
         0x00, 0x02,0x80,0x80,0x80,0x80,0x08, 0x0b, 0x0b);
    expect(t->ld.err.offset == 3);
    VMAL(t, "integer representation too long",
         0x00, 0x02,0xff,0xff,0xff,0xff,0x0f, 0x0b, 0x0b);
    expect(t->ld.err.offset == 3);
    VBAD(t, "unknown type",             // 2^31-1 is a type index
         0x00, 0x02,0xff,0xff,0xff,0xff,0x07, 0x0b, 0x0b);

    // Branches and their arity
    VOK(t, 0x00, 0x02,0x7f, 0x41,0x01, 0x0c,0x00, 0x0b, 0x1a, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x02,0x7f, 0x0c,0x00, 0x0b, 0x1a, 0x0b);
    VBAD(t, "unknown label 1", 0x00, 0x0c,0x01, 0x0b);
    VBAD(t, "unknown label 2", 0x00, 0x02,0x40, 0x0d,0x02, 0x0b, 0x0b);
    VOK(t, 0x00, 0x02,0x7f, 0x41,0x01, 0x41,0x01, 0x0d,0x00, 0x0b,
           0x1a, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x02,0x40, 0x42,0x00, 0x0d,0x00, 0x0b,
         0x0b);
    VOK(t, 0x00, 0x02,0x40, 0x41,0x00, 0x0e,0x02,0x00,0x01,0x00, 0x0b, 0x0b);
    VBAD(t, "unknown label 3",
         0x00, 0x02,0x40, 0x41,0x00, 0x0e,0x02,0x00,0x01,0x03, 0x0b, 0x0b);
    VBAD(t, "unknown label 5",          // in order: target 5 first
         0x00, 0x02,0x7f, 0x41,0x00, 0x0e,0x02,0x05,0x01,0x00, 0x0b, 0x1a,
         0x0b);
    VBAD(t, "type mismatch",            // target 1 before the unknown 5
         0x00, 0x02,0x7f, 0x41,0x01, 0x41,0x00, 0x0e,0x02,0x01,0x05,0x00,
         0x0b, 0x1a, 0x0b);
    VBAD(t, "type mismatch",            // br_table arity differs
         0x00, 0x02,0x7f, 0x02,0x40, 0x41,0x00, 0x41,0x00,
         0x0e,0x01,0x00,0x01, 0x0b, 0x0b, 0x1a, 0x0b);
    VMAL(t, 0, 0x00, 0x02,0x40, 0x41,0x00, 0x0e,0x05,0x00, 0x0b, 0x0b);
    VOK(t, 0x00, 0x41,0x01, 0x0f, 0x0b);
    t->functypes[1] = 6;
    VOK(t, 0x00, 0x41,0x01, 0x0f, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x0f, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x42,0x01, 0x0f, 0x0b);
    VOK(t, 0x00, 0x41,0x01, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x41,0x01, 0x41,0x01, 0x0b);
    t->functypes[1] = 0;

    // Unreachable code: polymorphic, but known types still clash
    VOK(t, 0x00, 0x00, 0x6a, 0x1a, 0x0b);
    VOK(t, 0x00, 0x00, 0x0b);
    VOK(t, 0x00, 0x0c,0x00, 0x6a, 0x1a, 0x0b);
    VOK(t, 0x00, 0x02,0x7f, 0x00, 0x0b, 0x1a, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x00, 0x42,0x00, 0x6a, 0x1a, 0x0b);
    VBAD(t, "type mismatch",            // unreached-invalid type-unconsumed
         0x00, 0x02,0x40, 0x00, 0x41,0x01, 0x0b, 0x0b);
    VOK(t, 0x00, 0x00, 0x1b, 0x1a, 0x0b);        // select of nothing
    VOK(t, 0x00, 0x00, 0x41,0x00, 0x1b, 0x1a, 0x0b);
    VOK(t, 0x00, 0x00, 0x42,0x00, 0x41,0x00, 0x1b, 0x50, 0x1a, 0x0b);
    t->functypes[1] = 6;
    VBAD(t, "type mismatch",            // BV 2.3: the i64 survives select
         0x00, 0x00, 0x42,0x00, 0x41,0x00, 0x1b, 0x0b);
    t->functypes[1] = 0;
    VOK(t, 0x00, 0x02,0x7f, 0x00, 0x41,0x00, 0x0d,0x00, 0x0b, 0x1a, 0x0b);
    VOK(t, 0x00, 0x00, 0x02,0x7f, 0x41,0x01, 0x0b, 0x1a, 0x0b);
    VBAD(t, "type mismatch",            // a dead block still checks
         0x00, 0x00, 0x02,0x7f, 0x0b, 0x1a, 0x0b);
    VOK(t, 0x00, 0x00, 0x02,0x04, 0x0b, 0x6a, 0x1a, 0x0b);
    VOK(t, 0x00, 0x00, 0x04,0x7f, 0x41,0x01, 0x05, 0x00, 0x0b, 0x1a, 0x0b);

    // unreached-valid meet-bottom; then the same with a known i32
    VOK(t, 0x00, 0x02,0x7c, 0x02,0x7d, 0x00, 0x41,0x01,
           0x0e,0x02,0x00,0x01,0x01, 0x0b, 0x1a,
           0x44,0,0,0,0,0,0,0,0, 0x0b, 0x1a, 0x0b);
    VBAD(t, "type mismatch",
         0x00, 0x02,0x7c, 0x02,0x7d, 0x41,0x00, 0x41,0x01,
         0x0e,0x02,0x00,0x01,0x01, 0x0b, 0x1a,
         0x44,0,0,0,0,0,0,0,0, 0x0b, 0x1a, 0x0b);
    VBAD(t, "type mismatch",            // arity differs, unreachable or not
         0x00, 0x02,0x7f, 0x02,0x40, 0x00, 0x0e,0x01,0x00,0x01, 0x0b,
         0x41,0x00, 0x0b, 0x1a, 0x0b);

    // select: numeric or vector only, typed takes exactly one type
    VBAD(t, "type mismatch",            // select.wast $type-externref-implicit
         0x00, 0xd0,0x6f, 0xd0,0x6f, 0x41,0x01, 0x1b, 0x1a, 0x0b);
    VOK(t, 0x00, 0xd0,0x6f, 0xd0,0x6f, 0x41,0x01, 0x1c,0x01,0x6f, 0x1a, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x41,0x01, 0x42,0x01, 0x41,0x01, 0x1b,
         0x1a, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x41,0x01, 0x41,0x01, 0x42,0x01, 0x1b,
         0x1a, 0x0b);
    VBAD(t, "invalid result arity",
         0x00, 0x41,0x01, 0x41,0x01, 0x41,0x01, 0x1c,0x00, 0x1a, 0x0b);
    VBAD(t, "invalid result arity",
         0x00, 0x41,0x01, 0x41,0x01, 0x41,0x01, 0x1c,0x02,0x7f,0x7f, 0x1a, 0x0b);
    VMAL(t, "malformed reference type",
         0x00, 0x41,0x01, 0x41,0x01, 0x41,0x01, 0x1c,0x02,0x7f,0x40, 0x1a, 0x0b);
}

// Structure and decoding: else and end, truncation, locals, features.
static void unit_vdecode(VT *t)
{
    VMAL(t, "END opcode expected", 0x00, 0x05, 0x0b);
    VMAL(t, "END opcode expected", 0x00, 0x02,0x40, 0x05, 0x0b, 0x0b);
    VMAL(t, "END opcode expected", 0x00, 0x41,0x01, 0x04,0x40, 0x05, 0x05,
         0x0b, 0x0b);
    VMAL(t, "section size mismatch", 0x00, 0x0b, 0x01);
    VMAL(t, "unexpected end of section or function", 0x00, 0x02,0x40, 0x0b);
    VMAL(t, 0, 0x00, 0x41);                     // the reader's own end

    // A missing end where the module goes on: the reference reads on
    u8 trunc[] = {0x00, 0x41,0x01, 0x1a, 0x0b};
    xcpy(unit_vbody, trunc, countof(trunc));
    Err e = unit_vgo(t, 4, 5);
    expect(e.status==SWASHM_MALFORMED && e.offset==4);
    expect(streq(e.message, cstr("section size mismatch")));
    unit_vbody[4] = 0x01;
    e = unit_vgo(t, 4, 5);
    expect(e.status==SWASHM_MALFORMED);
    expect(streq(e.message, cstr("END opcode expected")));
    u8 trunc2[] = {0x00, 0x02,0x40, 0x0b};      // two frames open
    xcpy(unit_vbody, trunc2, countof(trunc2));
    e = unit_vgo(t, 3, 4);
    expect(streq(e.message, cstr("END opcode expected")));

    // Locals: 2^32 or more is malformed, beyond 50,000 a limit
    VMAL(t, "too many locals",          // binary.wast
         0x02, 0xff,0xff,0xff,0xff,0x0f,0x7f, 0x02,0x7f, 0x0b);
    VMAL(t, "too many locals",
         0x04, 0x80,0x80,0x80,0x80,0x04,0x7f, 0x80,0x80,0x80,0x80,0x04,0x7e,
               0x80,0x80,0x80,0x80,0x04,0x7d, 0x80,0x80,0x80,0x80,0x04,0x7c,
         0x0b);
    VCASE(t, SWASHM_LIMIT, "too many locals", 0x01, 0xd1,0x86,0x03,0x7f, 0x0b);
    VOK(t, 0x01, 0xd0,0x86,0x03,0x7f, 0x0b);
    t->functypes[1] = 1;                // a parameter counts too
    VCASE(t, SWASHM_LIMIT, "too many locals", 0x01, 0xd0,0x86,0x03,0x7f,
          0x20,0x00, 0x0b);
    t->functypes[1] = 0;
    VMAL(t, "length out of bounds", 0x05, 0x0b);
    VMAL(t, "malformed reference type", 0x01, 0x01,0x40, 0x0b);
    VMAL(t, "integer representation too long", 0x01, 0x01,0x80, 0x0b);
    VMAL(t, 0, 0x01, 0x80,0x80,0x80,0x80,0x10,0x7f, 0x0b);
    VOK(t, 0x03, 0x00,0x7f, 0x01,0x7b, 0x02,0x70, 0x20,0x00, 0x1a, 0x0b);

    // Features: a 1.0 mask, then no SIMD
    t->m.features = SWASHM_F_MVP;
    VMAL(t, "illegal opcode", 0x00, 0x41,0x01, 0xc0, 0x1a, 0x0b);
    VMAL(t, "illegal opcode", 0x00, 0xfc,0x00, 0x0b);
    VMAL(t, "illegal opcode", 0x00, 0xd0,0x70, 0x0b);
    VMAL(t, "illegal opcode", 0x00, 0x41,0x01, 0x41,0x01, 0x41,0x01,
         0x1c,0x01,0x7f, 0x0b);
    VMAL(t, "malformed reference type", 0x00, 0x02,0x00, 0x0b, 0x0b);
    VMAL(t, "malformed reference type", 0x01, 0x01,0x70, 0x0b);
    VMAL(t, "zero byte expected", 0x00, 0x41,0x00, 0x11,0x00,0x01, 0x0b);
    VOK(t, 0x00, 0x41,0x01, 0x42,0x02, 0x41,0x00, 0x11,0x02,0x00, 0x1a, 0x0b);
    t->m.features = SWASHM_F_MVP | SWASHM_F_POSTMVP;
    VMAL(t, "illegal opcode", 0x00, 0xfd,0x0c, 0x0b);
    VMAL(t, "malformed reference type", 0x01, 0x01,0x7b, 0x0b);
    VMAL(t, "malformed reference type", 0x00, 0x02,0x7b, 0x0b, 0x0b);
    t->m.features = SWASHM_F_V2;
}

// Error offsets, and the order of checks within one instruction.
static void unit_vorder(VT *t)
{
    u8 add[] = {0x00, 0x42,0x01, 0x41,0x01, 0x6a, 0x0b};
    xcpy(unit_vbody, add, countof(add));
    Err e = unit_vgo(t, countof(add), countof(add));
    expect(e.status==SWASHM_INVALID && e.offset==5);
    u8 memop[] = {0x00, 0x41,0x00, 0x28,0x80,0x20,0x00, 0x0b};
    xcpy(unit_vbody, memop, countof(memop));
    e = unit_vgo(t, countof(memop), countof(memop));
    expect(e.status==SWASHM_MALFORMED && e.offset==5);
    u8 trail[] = {0x00, 0x0b, 0x0b};
    xcpy(unit_vbody, trail, countof(trail));
    e = unit_vgo(t, countof(trail), countof(trail));
    expect(e.status==SWASHM_MALFORMED && e.offset==2);

    // Immediates decode before any context check, and contexts before
    // operands: an empty stack doesn't matter
    VMAL(t, 0, 0x00, 0x20,0x80,0x80,0x80,0x80,0x10, 0x0b);
    VBAD(t, "unknown global 7", 0x00, 0x24,0x07, 0x0b);
    VBAD(t, "unknown table 3", 0x00, 0xfc,0x0c,0x07,0x03, 0x0b);
    VBAD(t, "unknown elem segment 7", 0x00, 0xfc,0x0c,0x07,0x00, 0x0b);
    VBAD(t, "unknown table 3", 0x00, 0xfc,0x0e,0x03,0x04, 0x0b);
    VBAD(t, "unknown table 4", 0x00, 0xfc,0x0e,0x00,0x04, 0x0b);
    VBAD(t, "unknown label 1", 0x00, 0x0d,0x01, 0x0b);
    VBAD(t, "unknown function 9", 0x00, 0x10,0x09, 0x0b);
    VMAL(t, "zero byte expected", 0x00, 0xfc,0x08,0x09,0x01, 0x0b);
}

// The work budget: one unit an instruction, more for wide ones.
static void unit_vwork(VT *t)
{
    VOK(t, 0x00, 0x41,0x01, 0x1a, 0x0b);
    expect(t->used == 3);
    VOK(t, 0x00, 0x41,0x01, 0x42,0x02, 0x10,0x00, 0x1a, 0x0b);
    expect(t->used == 6);               // the call moves 3 operands
    VOK(t, 0x00, 0x02,0x40, 0x41,0x00, 0x0e,0x02,0x00,0x00,0x00, 0x0b, 0x0b);
    expect(t->used == 8);               // br_table: 1 + 3 targets
    VOK(t, 0x01, 0x0a,0x7f, 0x0b);
    expect(t->used == 11);              // 10 locals expanded
    VOK(t, 0x00, 0x10,0x03, 0x00, 0x0b);
    expect(t->used == 1 + 998 + 1 + 1);
    VCASE(t, SWASHM_INVALID, "type mismatch",   // dead blocks scan results
          0x00, 0x00, 0x02,0x0a, 0x02,0x0a, 0x02,0x40, 0x0b, 0x0b);
    expect(t->used == 1 + 2*(1 + 998) + 1 + 1 + (1 + 998));  // 1000-wide end

    t->work = 2;
    VCASE(t, SWASHM_LIMIT, "module too complex",
          0x00, 0x41,0x01, 0x1a, 0x41,0x01, 0x1a, 0x0b);
    expect(t->ld.err.offset == 4);
    t->work = 10;
    VCASE(t, SWASHM_LIMIT, "module too complex", 0x01, 0x0b,0x7f, 0x0b);
    t->work = 0;
}

// The frame bound, and the validator's scratch within 96 B a body byte
// + 4 MiB, §5.5's bound before M16 and tighter than it now.
static void unit_vframe(VT *t)
{
    VCASE(t, SWASHM_LIMIT, "function frame too large",
          0x01, 0xe8,0x81,0x02,0x7b, 0x0b);
    VCASE(t, SWASHM_LIMIT, "function frame too large",
          0x01, 0xb8,0xf8,0x01,0x7b, 0x02,0x0b, 0x0b, 0x0b);

    // 65,535 slots of operands fit, one more doesn't
    i32 n = 0;
    unit_vbody[n++] = 0x00;
    for (i32 i = 0; i < 65535; i++) {
        unit_vbody[n++] = 0x41;
        unit_vbody[n++] = 0x00;
    }
    i32 full = n;
    for (i32 i = 0; i < 65535; i++) {
        unit_vbody[n++] = 0x1a;
    }
    unit_vbody[n++] = 0x0b;
    t->scratchcap = 96*n + (4<<20);
    Err e = unit_vgo(t, n, n);
    expect(e.status == SWASHM_OK);
    unit_vbody[full]   = 0x41;
    unit_vbody[full+1] = 0x00;
    e = unit_vgo(t, n, n);
    expect(e.status==SWASHM_LIMIT && e.offset==full);
    expect(streq(e.message, cstr("function frame too large")));

    // 1000-result calls (§5.5's 1.2 KB module) reach it from few bytes
    n = 0;
    unit_vbody[n++] = 0x00;
    for (i32 i = 0; i < 66; i++) {
        unit_vbody[n++] = 0x10;
        unit_vbody[n++] = 0x03;
    }
    unit_vbody[n++] = 0x0b;
    t->scratchcap = 96*n + (4<<20);
    e = unit_vgo(t, n, n);
    expect(e.status==SWASHM_LIMIT && e.offset==1+2*65);
    n = 0;
    unit_vbody[n++] = 0x00;
    for (i32 i = 0; i < 33; i++) {      // v128 results, half as many fit
        unit_vbody[n++] = 0x10;
        unit_vbody[n++] = 0x04;
    }
    unit_vbody[n++] = 0x0b;
    e = unit_vgo(t, n, n);
    expect(e.status==SWASHM_LIMIT && e.offset==1+2*32);

    // Deep nesting: a frame for every two bytes
    n = 0;
    unit_vbody[n++] = 0x00;
    for (i32 i = 0; i < 40000; i++) {
        unit_vbody[n++] = 0x02;
        unit_vbody[n++] = 0x40;
    }
    for (i32 i = 0; i < 40001; i++) {
        unit_vbody[n++] = 0x0b;
    }
    t->scratchcap = 96*n + (4<<20);
    e = unit_vgo(t, n, n);
    expect(e.status == SWASHM_OK);

    // Results that can't fit fail at the block, before its body
    n = 0;
    unit_vbody[n++] = 0x00;
    for (i32 i = 0; i < 65000; i++) {
        unit_vbody[n++] = 0x41;
        unit_vbody[n++] = 0x00;
    }
    i32 at = n;
    unit_vbody[n++] = 0x02;
    unit_vbody[n++] = 0x0a;
    unit_vbody[n++] = 0x00;
    unit_vbody[n++] = 0x0b;
    unit_vbody[n++] = 0x0b;
    t->scratchcap = 16<<20;
    e = unit_vgo(t, n, n);
    expect(e.status==SWASHM_LIMIT && e.offset==at);
}

// Hooks run once per live instruction, with the operands on top; xelse
// and xend run in unreachable frames, nothing in dead ones.
static void unit_vhooks(VT *t)
{
    VOK(t, 0x00, 0x0b);
    VTRACE(t, -1, WOP_END, -2);
    expect(t->code.ir!=0 && t->code.len==1);    // a lone RETP
    expect(t->code.funcidx==1 && t->code.typeidx==0);

    VOK(t, 0x00, 0x41,0x01, 0x41,0x02, 0x6a, 0x1a, 0x0b);
    VTRACE(t, -1, WOP_I32CONST, WOP_I32CONST, WOP_I32ADD, WOP_DROP, WOP_END,
           -2);
    Vtrace *tr = t->v.trace;
    expect(tr[3].nopd==2 && tr[3].top==2 && tr[4].nopd==1 && tr[5].nopd==0);

    VOK(t, 0x00, 0x00, 0x41,0x01, 0x1a, 0x0b);
    VTRACE(t, -1, WOP_UNREACHABLE, WOP_END, -2);
    VOK(t, 0x00, 0x00, 0x02,0x40, 0x41,0x01, 0x1a, 0x0b, 0x0b);
    VTRACE(t, -1, WOP_UNREACHABLE, WOP_END, -2);

    VOK(t, 0x00, 0x41,0x01, 0x04,0x40, 0x00, 0x05, 0x01, 0x0b, 0x0b);
    VTRACE(t, -1, WOP_I32CONST, WOP_IF, WOP_UNREACHABLE, WOP_ELSE, WOP_NOP,
           WOP_END, WOP_END, -2);
    expect(tr[2].nopd==1 && tr[2].nctl==2);     // xblock: frame, condition
    expect(tr[6].nctl==2 && tr[7].nctl==1);

    VOK(t, 0x00, 0x02,0x7f, 0x41,0x05, 0x41,0x01, 0x0d,0x00, 0x0b, 0x1a, 0x0b);
    VTRACE(t, -1, WOP_BLOCK, WOP_I32CONST, WOP_I32CONST, WOP_BRIF, WOP_END,
           WOP_DROP, WOP_END, -2);
    expect(tr[4].nopd == 2);                    // value and condition

    VOK(t, 0x00, 0x41,0x01, 0x42,0x02, 0x41,0x00, 0x11,0x02,0x00, 0x1a, 0x0b);
    expect(t->v.nhooks==8 && tr[4].wop==WOP_CALLINDIRECT && tr[4].nopd==3);

    VOK(t, 0x00, 0x02,0x40, 0x41,0x00, 0x0e,0x01,0x00,0x01, 0x0b, 0x0b);
    VTRACE(t, -1, WOP_BLOCK, WOP_I32CONST, WOP_BRTABLE, WOP_END, WOP_END, -2);

    VBAD(t, "type mismatch", 0x00, 0x41,0x01, 0x0b);
    VTRACE(t, -1, WOP_I32CONST);                // no xend, no xfinish
}

// Slots, heights and bases, stepping by hand; then vbegin, vdone and
// vmemarg as valid_simd.cpp calls them.
static void unit_vslots(VT *t)
{
    // (param v128) (local i32): stackbase 3
    t->functypes[1] = 5;
    u8 body[] = {0x01, 0x01,0x7f, 0x20,0x00, 0x20,0x01, 0x41,0x01,
                 0x02,0x04, 0x41,0x00, 0x04,0x40, 0x0b, 0x0b, 0x0b};
    xcpy(unit_vbody, body, countof(body));
    unit_vgo(t, 0, 0);                  // just to set up the arenas
    Loader *ld = &t->ld;
    *ld = Loader{};
    ld->m        = &t->m;
    ld->perm     = &t->perm;
    ld->scratch  = &t->scratch;
    ld->base     = unit_vbody;
    ld->len      = countof(body);
    ld->work     = 1<<20;
    ld->refs     = t->refs;
    ld->datacount = 2;
    byte  *mark = t->scratch.end;
    Reader r    = {unit_vbody, unit_vbody+countof(body), unit_vbody, &ld->err};
    Xlat   x    = {};
    Vstate v    = {};
    expect(vstart(&x, ld, 1, &r, &t->code, &v));
    expect(x.nlocals==2 && x.locals[0]==VT_V128 && x.locals[1]==VT_I32);
    expect(x.stackbase==3 && x.top==3 && x.at==3 && x.nctl==1);
    Ctl *c = x.ctl;
    expect(c->op==CTL_FUNC && c->bt==BT_TYPE && c->type==5);
    expect(c->nparams==0 && c->nresults==1 && c->height==0 && c->base==3);
    expect(!c->dead && !c->unreachable);

    vstep(&x, &r);                      // local.get 0: v128
    vstep(&x, &r);                      // local.get 1: i32
    expect(x.nopd==2 && x.top==6);
    expect(x.opd[0].type==VT_V128 && x.opd[0].slot==3);
    expect(x.opd[1].type==VT_I32 && x.opd[1].slot==5);
    expect(x.opd[1].kind == E_LOCAL);       // an alias of local 1
    vstep(&x, &r);                      // i32.const 1
    expect(x.opd[2].slot==6 && x.top==7);
    vstep(&x, &r);                      // block (type 4): two i32 params
    expect(!ld->err.status && x.nctl==2 && x.nopd==3);
    c = x.ctl + 1;
    expect(c->op==CTL_BLOCK && c->bt==BT_TYPE && c->type==4);
    expect(c->nparams==2 && c->nresults==2 && c->height==1 && c->base==5);
    vstep(&x, &r);                      // i32.const 0
    vstep(&x, &r);                      // if: pops the condition
    expect(!ld->err.status && x.nctl==3 && x.nopd==3 && x.top==7);
    c = x.ctl + 2;
    expect(c->op==CTL_IF && c->bt==BT_EMPTY && c->height==3 && c->base==7);
    vstep(&x, &r);                      // end of the if
    expect(x.nctl==2 && x.nopd==3 && x.top==7);
    vstep(&x, &r);                      // end of the block: two results
    expect(x.nctl==1 && x.nopd==3 && x.top==7);
    expect(x.opd[1].slot==5 && x.opd[2].slot==6 && x.opd[2].type==VT_I32);

    // vbegin and vdone, as for a fixed-signature 0xFD row
    x.at = 99;
    expect(vbegin(&x, WOP_I32ADD));
    expect(x.wop==WOP_I32ADD && x.out.kind==E_TEMP && x.at==99);
    x.out.kind = E_CONST;
    x.out.imm  = 42;
    vdone(&x, WOP_I32ADD);
    expect(x.nopd==2 && x.top==6 && x.opd[1].slot==5);
    expect(x.opd[1].kind==E_CONST && x.opd[1].imm==42);
    expect(!vbegin(&x, WOP_I64ADD));    // i32 operands: a type error
    expect(ld->err.status==SWASHM_INVALID && ld->err.offset==99);
    vdone(&x, WOP_I64ADD);              // nothing once an error is set
    expect(x.nopd == 2);
    ld->err = Err{};
    vunreachable(&x);
    expect(x.nopd==0 && x.top==3);
    expect(!vbegin(&x, WOP_F32ADD) && !ld->err.status);
    vdone(&x, WOP_F32ADD);              // pushes the result, E_TEMP
    expect(x.nopd==1 && x.opd[0].type==VT_F32 && x.opd[0].kind==E_TEMP);
    expect(x.top == 4);
    x.ctl->unreachable = 0;
    expect(!vbegin(&x, WOP_I32ADD) && ld->err.status==SWASHM_INVALID);
    ld->err = Err{};

    // vmemarg: alignment exponents, offsets, the memory
    u8 ma[] = {0x02, 0x90,0x01, 0x03, 0x00, 0x20, 0x00};
    Reader mr = {ma, ma+countof(ma), ma, &ld->err};
    Memarg m = vmemarg(&x, &mr, 2);
    expect(!ld->err.status && m.offset==144 && m.mem==0 && mr.beg==ma+3);
    m = vmemarg(&x, &mr, 2);
    expect(ld->err.status==SWASHM_INVALID && m.offset==0);
    expect(streq(ld->err.message,
                 cstr("alignment must not be larger than natural")));
    ld->err = Err{};
    m = vmemarg(&x, &mr, 4);
    expect(ld->err.status==SWASHM_MALFORMED && ld->err.offset==5);
    expect(streq(ld->err.message, cstr("malformed memop flags")));
    ld->err = Err{};
    t->m.nmems = 0;
    mr = Reader{ma, ma+countof(ma), ma, &ld->err};
    m = vmemarg(&x, &mr, 4);
    expect(streq(ld->err.message, cstr("unknown memory 0")));
    t->m.nmems = 1;
    ld->err = Err{};
    t->scratch.end = mark;
    t->functypes[1] = 0;
}

// Out of scratch or perm at every allocation in turn: OOM each time,
// with scratch restored, until the body fits.
static void unit_voom(VT *t)
{
    u8 body[] = {0x01, 0x01,0x7f, 0x02,0x40, 0x41,0x01, 0x0e,0x01,0x00,0x00,
                 0x0b, 0x0b};
    xcpy(unit_vbody, body, countof(body));
    i32 n = 1;
    for (; n < 32; n++) {
        swashm_Test hooks = {};
        hooks.failafter = n;
        swashm_testset(&hooks);
        Err e = unit_vgo(t, countof(body), countof(body));
        swashm_testset(0);
        if (!e.status) {
            break;
        }
        expect(e.status == SWASHM_OOM);
        expect(streq(e.message, cstr("out of memory")));
    }
    expect(n>4 && n<32);                // locals, ctl, opd, targets, IR
}

// §5.5's locals charge, through swashm_load: n functions of a shared
// (i32 x 1000)->() type, each body `02 00 0b`, cost 1000 units apiece.
static swashm_Load unit_vbigparams(i32 n)
{
    UnitMod b = {unitbuf, 0, countof(unitbuf), 0};
    for (i32 i = 0; i < 8; i++) {
        umbyte(&b, (u8)WASMHDR[i]);
    }
    umbegin(&b, 1);
    umu32(&b, 1);
    umbyte(&b, 0x60);
    umu32(&b, 1000);
    for (i32 i = 0; i < 1000; i++) {
        umbyte(&b, 0x7f);
    }
    umbyte(&b, 0);
    umend(&b);
    umvec(&b, 3, n, "\x00", 1);
    umvec(&b, 10, n, "\x02\x00\x0b", 3);
    expect(b.len < b.cap);
    return unitload((char *)b.buf, b.len);
}

static void unit_vlocalscharge()
{
    OK(unit_vbigparams(1000));
    swashm_TestWork w = swashm_testwork();
    expect(w.used >= 1000*1000);
    expect(w.used < w.budget);
    LIM(unit_vbigparams(2000), "module too complex");
    w = swashm_testwork();
    expect(w.used > w.budget);
}

// Tail calls (§11.1, return_call.wast, return_call_indirect.wast): the
// callee's results must be the function's, then the frame is
// unreachable; with SWASHM_F_TAILCALL clear, 2.0's verdict.
static void unit_vtail(VT *t)
{
    t->m.features = SWASHM_F_V2;
    VMAL(t, "illegal opcode", 0x00, 0x12,0x01, 0x0b);
    VMAL(t, "illegal opcode", 0x00, 0x41,0x00, 0x13,0x00,0x00, 0x0b);

    t->m.features = SWASHM_F_V2 | SWASHM_F_TAILCALL;
    VOK(t, 0x00, 0x12,0x01, 0x0b);                  // [] -> [], itself
    VTRACE(t, -1, WOP_RETURNCALL, WOP_END, -2);
    VOK(t, 0x00, 0x12,0x01, 0x42,0x00, 0x1a, 0x0b);  // then polymorphic
    VOK(t, 0x00, 0x02,0x7f, 0x12,0x01, 0x0b, 0x1a, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x12,0x01, 0x42,0x00, 0x0b);
    VBAD(t, "unknown function 5", 0x00, 0x12,0x05, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x41,0x01, 0x12,0x02, 0x0b);  // results
    VBAD(t, "type mismatch", 0x00, 0x41,0x00, 0x13,0x01,0x00, 0x0b);

    t->functypes[1] = 1;                            // the body: [i32] -> [i32]
    VOK(t, 0x00, 0x20,0x00, 0x12,0x02, 0x0b);
    VTRACE(t, -1, WOP_LOCALGET, WOP_RETURNCALL, WOP_END, -2);
    VOK(t, 0x00, 0x20,0x00, 0x41,0x00, 0x13,0x01,0x00, 0x0b);
    VTRACE(t, -1, WOP_LOCALGET, WOP_I32CONST, WOP_RETURNCALLINDIRECT,
           WOP_END, -2);
    expect(t->v.trace[3].nopd == 2);                // argument and index
    VBAD(t, "type mismatch", 0x00, 0x41,0x01, 0x42,0x02, 0x12,0x00, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x42,0x01, 0x12,0x02, 0x0b);  // params
    VBAD(t, "type mismatch", 0x00, 0x12,0x02, 0x0b);
    VBAD(t, "type mismatch",                        // the index on top
         0x00, 0x41,0x00, 0x42,0x00, 0x13,0x01,0x00, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x41,0x00, 0x41,0x00, 0x13,0x01,0x01, 0x0b);
    VBAD(t, "unknown type", 0x00, 0x41,0x00, 0x41,0x00, 0x13,0x0c,0x00, 0x0b);
    VBAD(t, "unknown table 5",                      // the table first
         0x00, 0x41,0x00, 0x41,0x00, 0x13,0x0c,0x05, 0x0b);
    VBAD(t, "type mismatch",                        // results before params
         0x00, 0x41,0x00, 0x13,0x03,0x00, 0x0b);
    VOK(t, 0x00, 0x00, 0x13,0x01,0x00, 0x0b);       // unreachable: no params

    t->functypes[1] = 10;                           // [] -> [1000 x i32]
    VOK(t, 0x00, 0x12,0x03, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x12,0x04, 0x0b);
    t->functypes[1] = 0;
    t->m.features = SWASHM_F_V2;
}

// Extended constant expressions (§11.2), through swashm_load: a global
// whose initializer is n values then n-1 adds (nested, peak n slots),
// or a chain of n-1 multiplications by 3 (peak 2). Built in unitbuf.
static UnitMod unit_vconstmod(i32 n, b32 nested)
{
    UnitMod b = {unitbuf, 0, countof(unitbuf), 0};
    for (i32 i = 0; i < 8; i++) {
        umbyte(&b, (u8)WASMHDR[i]);
    }
    umbegin(&b, 6);
    umu32(&b, 1);
    umbyte(&b, 0x7f);
    umbyte(&b, 0x00);
    if (nested) {
        for (i32 i = 0; i < n; i++) {
            umbyte(&b, 0x41);
            umbyte(&b, 0x01);
        }
        for (i32 i = 1; i < n; i++) {
            umbyte(&b, 0x6a);
        }
    } else {
        umbyte(&b, 0x41);
        umbyte(&b, 0x03);
        for (i32 i = 1; i < n; i++) {
            umbyte(&b, 0x41);
            umbyte(&b, 0x03);
            umbyte(&b, 0x6c);
        }
    }
    umbyte(&b, 0x0b);
    umend(&b);
    expect(b.len < b.cap);
    return b;
}

static void unit_vextconst()
{
    char const *cer = "constant expression required";
    u32         v2  = SWASHM_F_V2;
    u32         ext = SWASHM_F_V2 | SWASHM_F_EXTCONST;

    // 100k operations either way, within the work budget
    UnitMod     b = unit_vconstmod(100000, 1);
    swashm_Load r = unitload((char *)b.buf, b.len, ext);
    OK(r);
    if (r.module) {
        expect(r.module->globals[0].init.depth == 100000);
        expect(r.module->constdepth == 100000);
    }
    swashm_TestWork w = swashm_testwork();
    expect(w.used>0 && w.used<=w.budget/4);
    INV(unitload((char *)b.buf, b.len, v2), cer);
    b = unit_vconstmod(100000, 0);
    r = unitload((char *)b.buf, b.len, ext);
    OK(r);
    if (r.module) {
        expect(r.module->globals[0].init.depth == 2);
        expect(r.module->constdepth == 2);
    }
    INV(unitload((char *)b.buf, b.len, v2), cer);
    OK(unitload((char *)b.buf, b.len));     // the default has EXTCONST

    // The deepest within §5.5's separate perm and scratch bounds
    b = unit_vconstmod(40000, 1);
    iz permcap = SWASHM_LOAD_PERM_PER_BYTE*b.len + SWASHM_LOAD_PERM_FIXED;
    expect(permcap+SWASHM_LOAD_SCRATCH_FIXED <= countof(unit_vmem));
    swashm_Arena perm    = {unit_vmem, unit_vmem+permcap};
    swashm_Arena scratch = {unit_vmem+permcap,
                            unit_vmem+permcap+SWASHM_LOAD_SCRATCH_FIXED};
    swashm_LoadConfig conf = {ext, 0};
    r = swashm_load(&perm, scratch, swashm_Str{b.buf, b.len}, &conf);
    OK(r);
    expect(perm.beg - unit_vmem < 2*b.len); // the copy, little more

    // Typing over many values: the type codes beyond the inline ones
    b = unit_vconstmod(300, 1);
    b.buf[8+1+5+1+2+2*299] = 0x42;          // the last value an i64
    INV(unitload((char *)b.buf, b.len, ext), "type mismatch");
    b = unit_vconstmod(300, 1);
    b.buf[8+1+5+1+2] = 0x42;                // the first
    INV(unitload((char *)b.buf, b.len, ext), "type mismatch");
    b = unit_vconstmod(300, 1);
    b.buf[b.len-2] = 0x41;                  // the last add now i32.const
    b.buf[b.len-1] = 0x0b;                  //   11: three values left
    umbyte(&b, 0x0b);
    umend(&b);
    INV(unitload((char *)b.buf, b.len, ext), "type mismatch");

    // Out of perm at each allocation in turn, the type codes' growth
    // among them: OOM with *perm unchanged (unitload) until it fits
    b = unit_vconstmod(300, 1);
    i32 k = 1;
    for (; k < 64; k++) {
        swashm_Test hooks = {};
        hooks.failafter = k;
        swashm_testset(&hooks);
        r = unitload((char *)b.buf, b.len, ext);
        swashm_testset(0);
        if (!r.status) {
            break;
        }
        expect(r.status == SWASHM_OOM);
    }
    expect(k>3 && k<64);                // the module, the codes 3 times

    // The type codes' transient cost, just past a doubling (module.cpp,
    // ConstTypes): 16,385 values grow the codes to 4,096 bytes, leaving
    // 32+64+...+2,048 = 4,064 as garbage, about as much again. Both stay
    // under the expression's kept copy, so the load needs no perm beyond
    // what it keeps
    b = unit_vconstmod(16385, 1);
    {
        swashm_LoadConfig c   = {ext, 0};
        iz                cap = SWASHM_LOAD_SCRATCH_FIXED;
        swashm_Arena      sc  = {unit_vmem, unit_vmem+cap};
        byte             *p0  = unit_vmem + cap;
        swashm_Arena      big = {p0, unit_vmem+countof(unit_vmem)};
        r = swashm_load(&big, sc, swashm_Str{b.buf, b.len}, &c);
        OK(r);
        iz used = big.beg - p0;
        expect(4096+4064 < b.len/2);
        expect(used > b.len);               // the kept expression in it
        for (iz less = 0; less < 2; less++) {
            swashm_Arena p = {p0, p0+used-less};
            r = swashm_load(&p, sc, swashm_Str{b.buf, b.len}, &c);
            expect(less ? r.status==SWASHM_OOM : !r.status);
        }
    }

    // Each global sees the imported and earlier own globals, offsets
    // see them all, and table initializers only the imported ones
    #define G_IMP  SEC(2, "\x01\x00\x00\x03\x7f\x00")  // import i32
    OK(MODX(ext, 0, G_IMP,
            SEC(6, "\x02\x7f\x00\x23\x00\x0b\x7f\x00\x23\x01\x0b")));
    INV(MODX(v2, 0, G_IMP,
             SEC(6, "\x02\x7f\x00\x23\x00\x0b\x7f\x00\x23\x01\x0b")),
        "unknown global 1");
    INV(MODX(ext, 0, G_IMP,
             SEC(6, "\x02\x7f\x00\x23\x02\x0b\x7f\x00\x41\x00\x0b")),
        "unknown global 2");
    INV(MODX(ext, 0, SEC(2, "\x01\x00\x00\x03\x7f\x01"),  // mutable
             SEC(6, "\x01\x7f\x00\x23\x00\x0b")),
        cer);
    INV(MODX(ext, 0,
             SEC(6, "\x02\x7f\x01\x41\x00\x0b\x7f\x00\x23\x00\x0b")),
        cer);
    OK(MODX(ext, 0, D_MEMORY, SEC(6, "\x01\x7f\x00\x41\x00\x0b"),
            SEC(11, "\x01\x00\x23\x00\x0b\x00")));
    INV(MODX(v2, 0, D_MEMORY, SEC(6, "\x01\x7f\x00\x41\x00\x0b"),
             SEC(11, "\x01\x00\x23\x00\x0b\x00")),
        "unknown global 0");
    INV(MODX(ext, 0, SEC(4, "\x01\x40\x00\x70\x00\x01\x23\x00\x0b"),
             SEC(6, "\x01\x70\x00\xd0\x70\x0b")),
        "unknown global 0");
    OK(MODX(ext, 0, SEC(4, "\x01\x40\x00\x70\x00\x01\xd0\x70\x0b")));
    INV(MODX(ext, 0, SEC(4, "\x01\x40\x00\x70\x00\x01\xd0\x6f\x0b")),
        "type mismatch");
    swashm_Load mal =
        MODX(v2, 0, SEC(4, "\x01\x40\x00\x70\x00\x01\xd0\x70\x0b"));
    MAL(mal, "malformed reference type");
    expect(mal.offset == 11);
    mal = MODX(ext, 0, SEC(4, "\x01\x40\x00\x70\x00\x01\xd0\x70"));
    MAL(mal, "malformed reference type");   // the initializer runs out
    expect(mal.offset == 11);
    #undef G_IMP

    // Several errors in one module: the M6 bits keep 2.0's verdict order
    // (imports right to left, globals, tables, memories, elements, data,
    // exports one at a time). 3.0's check_module order came with typed
    // references, so it is M9's, under FUNCREFS (§11, one bit each), and
    // M9 flips every case below on purpose (design §17's open item):
    // unit_reader.inc's unit_funcrefs repeats them with 3.0's verdicts
    u32 m6 = SWASHM_F_V2 | SWASHM_F_TAILCALL | SWASHM_F_EXTCONST;
    u32 m7 = m6 | SWASHM_F_MULTIMEMORY | SWASHM_F_MEMORY64;
    char const *minmax = "size minimum must not be greater than maximum";
    u32 sets[] = {v2, m6, m7};
    for (i32 i = 0; i < countof(sets); i++) {
        INV(MODX(sets[i], 0, SEC(5, "\x01\x01\x02\x01"),
                 SEC(6, "\x01\x7f\x00\x23\x00\x0b")),
            "unknown global 0");
        INV(MODX(sets[i], 0, SEC(4, "\x01\x70\x01\x02\x01"),
                 SEC(6, "\x01\x7f\x00\x42\x00\x0b")),
            "type mismatch");
        INV(MODX(sets[i], 0, SEC(4, "\x01\x70\x01\x02\x01"),
                 SEC(5, "\x01\x01\x02\x01")),
            minmax);
        INV(MODX(sets[i], 0, SEC(4, "\x01\x70\x00\x01"), D_MEMORY,
                 SEC(9, "\x01\x00\x41\x00\x0b\x01\x07"),
                 SEC(11, "\x01\x00\x42\x00\x0b\x00")),
            "unknown function 7");
        // Imports right to left (2.0's fold_right; 3.0's check_list is
        // fold_left and says "unknown type 5")
        INV(MODX(sets[i], 0, T_EMPTY,
                 SEC(2, "\x02\x01" "m" "\x01" "a" "\x00\x05"
                        "\x01" "m" "\x01" "b" "\x00\x06")),
            "unknown type 6");
        // Exports one at a time, so a duplicate name ahead of an unknown
        // index wins (3.0 resolves every export before check_names and
        // says "unknown function")
        INV(MODX(sets[i], 0, T_EMPTY, SEC(3, "\x01\x00"),
                 SEC(7, "\x03\x01" "a" "\x00\x00\x01" "a" "\x00\x00"
                        "\x01" "b" "\x00\x63"),
                 SEC(10, "\x01\x02\x00\x0b")),
            "duplicate export name");
        INV(MODX(sets[i], 0, T_EMPTY, SEC(3, "\x01\x00"),
                 SEC(7, "\x03\x01" "b" "\x00\x63\x01" "a" "\x00\x00"
                        "\x01" "a" "\x00\x00"),
                 SEC(10, "\x01\x02\x00\x0b")),
            "unknown function");
    }
    // An extended-constant data offset's error still waits for elements'
    INV(MODX(m6, 0, SEC(4, "\x01\x70\x00\x01"), D_MEMORY,
             SEC(9, "\x01\x00\x41\x00\x0b\x01\x07"),
             SEC(11, "\x01\x00\x41\x00\x42\x00\x6a\x0b\x00")),
        "unknown function 7");
    INV(MODX(m6, 0, SEC(4, "\x01\x70\x00\x01"), D_MEMORY,
             SEC(9, "\x01\x00\x41\x00\x0b\x00"),
             SEC(11, "\x01\x00\x41\x00\x42\x00\x6a\x0b\x00")),
        "type mismatch");
}

// Multi-memory and memory64 in bodies (§11.4): memory 1 has i64
// addresses, memory 2 i32, and table 2 i64 indexes. The valid cases
// below validate and translate (the M forms, M7 memx) to SWASHM_OK.
static b32 unit_vm7ok(VT *t, i32 line, u8 *body, iz len)
{
    xcpy(unit_vbody, body, len);
    Err e  = unit_vgo(t, len, len);
    b32 ok = !e.status;
    if (!ok) {
        fprintf(stderr, "unit_valid.inc:%d: got %d \"%.*s\"\n", line,
                e.status, (int)e.message.len, (char *)e.message.data);
    }
    expect(ok);
    return ok;
}
#define VM7OK(t, ...)                                                   \
    do {                                                                \
        u8 b_[] = {__VA_ARGS__};                                        \
        unit_vm7ok(t, __LINE__, b_, countof(b_));                       \
    } while (0)

static void unit_vmem64(VT *t)
{
    char const *align = "alignment must not be larger than natural";
    char const *tm    = "type mismatch";
    unit_vinit(t);
    t->m.features      = SWASHM_F_V2 | SWASHM_F_MULTIMEMORY |
                         SWASHM_F_MEMORY64;
    t->mems[1].flags   = SWASHM_ADDR64;
    t->m.nmems         = 3;
    t->tables[2].type  = VT_FUNCREF;
    t->tables[2].lim.flags = SWASHM_ADDR64;
    t->m.ntables       = 3;

    // Memargs: bit 6 and an index, the address its memory's type
    VM7OK(t, 0x00, 0x42,0x00, 0x28,0x42,0x01,0x00, 0x1a, 0x0b);
    VM7OK(t, 0x00, 0x41,0x00, 0x28,0x42,0x02,0x00, 0x1a, 0x0b);
    VM7OK(t, 0x00, 0x41,0x00, 0x28,0x42,0x80,0x00,0x00, 0x1a, 0x0b);
    VBAD(t, tm, 0x00, 0x41,0x00, 0x28,0x42,0x01,0x00, 0x1a, 0x0b);
    VBAD(t, tm, 0x00, 0x42,0x00, 0x28,0x42,0x02,0x00, 0x1a, 0x0b);
    VBAD(t, tm, 0x00, 0x42,0x00, 0x42,0x00, 0x37,0x43,0x02,0x00, 0x0b);
    VM7OK(t, 0x00, 0x42,0x00, 0x42,0x00, 0x37,0x43,0x01,0x00, 0x0b);
    VBAD(t, "unknown memory 3",         // the memory before the alignment
         0x00, 0x41,0x00, 0x28,0x45,0x03,0x00, 0x1a, 0x0b);
    VBAD(t, align, 0x00, 0x42,0x00, 0x28,0x43,0x01,0x00, 0x1a, 0x0b);
    VBAD(t, align, 0x00, 0x41,0x00, 0x28,0x20,0x00, 0x1a, 0x0b);
    VBAD(t, align, 0x00, 0x41,0x00, 0x28,0x3f,0x00, 0x1a, 0x0b);
    VMAL(t, "malformed memop flags",
         0x00, 0x41,0x00, 0x28,0x80,0x01,0x00, 0x1a, 0x0b);
    VMAL(t, "malformed memop flags",    // align.wast: 0x100 and up too
         0x00, 0x41,0x00, 0x28,0x80,0x02,0x00, 0x1a, 0x0b);

    // u64 offsets: below 2^32 for an i32 memory, after the alignment
    VBAD(t, "offset out of range", 0x00, 0x41,0x00,
         0x28,0x02,0x80,0x80,0x80,0x80,0x10, 0x1a, 0x0b);
    VBAD(t, "offset out of range", 0x00, 0x41,0x00,
         0x28,0x42,0x02,0x80,0x80,0x80,0x80,0x10, 0x1a, 0x0b);
    VBAD(t, align, 0x00, 0x41,0x00,
         0x28,0x03,0x80,0x80,0x80,0x80,0x10, 0x1a, 0x0b);
    VM7OK(t, 0x00, 0x41,0x00, 0x28,0x02,0xff,0xff,0xff,0xff,0x0f, 0x1a,
             0x0b);
    VM7OK(t, 0x00, 0x42,0x00, 0x28,0x42,0x01,
             0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0x01, 0x1a, 0x0b);
    VMAL(t, "integer too large", 0x00, 0x42,0x00, 0x28,0x42,0x01,
         0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0x02, 0x1a, 0x0b);

    // memory.size and memory.grow: a u32 index, the memory's type
    VOK(t, 0x00, 0x3f,0x01, 0x50, 0x1a, 0x3f,0x80,0x00, 0x45, 0x1a,
           0x42,0x01, 0x40,0x01, 0x50, 0x1a, 0x41,0x01, 0x40,0x02, 0x1a,
           0x0b);
    VBAD(t, tm, 0x00, 0x3f,0x01, 0x45, 0x1a, 0x0b);
    VBAD(t, tm, 0x00, 0x41,0x01, 0x40,0x01, 0x1a, 0x0b);
    VBAD(t, "unknown memory 3", 0x00, 0x3f,0x03, 0x1a, 0x0b);

    // Bulk: the destination's type, a copy's narrower length, init's i32s
    VOK(t, 0x00, 0x42,0x00, 0x41,0x00, 0x41,0x00, 0xfc,0x0a,0x01,0x00,
           0x41,0x00, 0x42,0x00, 0x41,0x00, 0xfc,0x0a,0x00,0x01,
           0x42,0x00, 0x42,0x00, 0x42,0x00, 0xfc,0x0a,0x01,0x01,
           0x41,0x00, 0x41,0x00, 0x41,0x00, 0xfc,0x0a,0x02,0x00,
           0x42,0x00, 0x41,0x00, 0x42,0x00, 0xfc,0x0b,0x01,
           0x42,0x00, 0x41,0x00, 0x41,0x00, 0xfc,0x08,0x01,0x01, 0x0b);
    VBAD(t, tm, 0x00, 0x42,0x00, 0x41,0x00, 0x42,0x00, 0xfc,0x0a,0x01,0x00,
         0x0b);
    VBAD(t, tm, 0x00, 0x42,0x00, 0x41,0x00, 0x41,0x00, 0xfc,0x0b,0x01,
         0x0b);
    VBAD(t, tm, 0x00, 0x42,0x00, 0x42,0x00, 0x42,0x00, 0xfc,0x08,0x01,0x01,
         0x0b);
    VBAD(t, "unknown memory 3", 0x00, 0x41,0x00, 0x41,0x00, 0x41,0x00,
         0xfc,0x0a,0x03,0x04, 0x0b);
    VBAD(t, "unknown memory 4", 0x00, 0x41,0x00, 0x41,0x00, 0x41,0x00,
         0xfc,0x0a,0x00,0x04, 0x0b);
    VBAD(t, "unknown memory 3",         // the memory before the segment
         0x00, 0x41,0x00, 0x41,0x00, 0x41,0x00, 0xfc,0x08,0x05,0x03, 0x0b);

    // Table64: indexes, sizes and counts i64; copies' narrower length
    VOK(t, 0x00, 0x42,0x00, 0x25,0x02, 0x1a,
           0x42,0x00, 0xd0,0x70, 0x26,0x02,
           0xfc,0x10,0x02, 0x50, 0x1a,
           0xd0,0x70, 0x42,0x01, 0xfc,0x0f,0x02, 0x50, 0x1a,
           0x42,0x00, 0xd0,0x70, 0x42,0x01, 0xfc,0x11,0x02,
           0x42,0x00, 0x41,0x00, 0x41,0x00, 0xfc,0x0e,0x02,0x00,
           0x41,0x00, 0x42,0x00, 0x41,0x00, 0xfc,0x0e,0x00,0x02,
           0x42,0x00, 0x42,0x00, 0x42,0x00, 0xfc,0x0e,0x02,0x02,
           0x42,0x00, 0x41,0x00, 0x41,0x00, 0xfc,0x0c,0x00,0x02,
           0x42,0x00, 0x11,0x00,0x02, 0x0b);
    VBAD(t, tm, 0x00, 0x41,0x00, 0x25,0x02, 0x1a, 0x0b);
    VBAD(t, tm, 0x00, 0xfc,0x10,0x02, 0x45, 0x1a, 0x0b);
    VBAD(t, tm, 0x00, 0x42,0x00, 0x41,0x00, 0x42,0x00, 0xfc,0x0e,0x02,0x00,
         0x0b);
    VBAD(t, tm, 0x00, 0x42,0x00, 0x41,0x00, 0x42,0x00, 0xfc,0x0c,0x00,0x02,
         0x0b);
    VBAD(t, tm, 0x00, 0x41,0x00, 0x11,0x00,0x02, 0x0b);
    VBAD(t, tm, 0x00, 0x42,0x00, 0x11,0x00,0x00, 0x0b);

    // SIMD memargs decode and type alike, lanes after the memory
    VM7OK(t, 0x00, 0x42,0x00, 0xfd,0x00,0x44,0x01,0x00, 0x1a, 0x0b);
    VBAD(t, tm, 0x00, 0x41,0x00, 0xfd,0x00,0x44,0x01,0x00, 0x1a, 0x0b);
    VM7OK(t, 0x00, 0x42,0x00, 0xfd,0x0c,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
             0xfd,0x54,0x40,0x01,0x00,0x0f, 0x1a, 0x0b);
    VBAD(t, "invalid lane index", 0x00, 0x42,0x00,
         0xfd,0x0c,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
         0xfd,0x54,0x40,0x01,0x00,0x10, 0x1a, 0x0b);
    VBAD(t, "unknown memory 3", 0x00, 0x42,0x00,
         0xfd,0x0c,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
         0xfd,0x54,0x40,0x03,0x00,0x10, 0x1a, 0x0b);
    VMAL(t, "unexpected end of section or function",
         0x00, 0x42,0x00, 0xfd,0x54,0x40,0x01,0x00);

    // A u64 offset reads on past the body, as the reference's one stream
    // does (binary-leb128.wast:405 sizes the body for a u32): its error
    // is the LEB's, and only one that ends past the body is "unexpected
    // end". 2.0's u32 offset, and any other immediate, stop at the body.
    u8 cut[] = {0x00, 0x41,0x00, 0x28,0x02, 0x82,0x80,0x80,0x80,
                0x80,0x80,0x80,0x80,0x80,0x80,0x00, 0x1a, 0x0b};
    xcpy(unit_vbody, cut, countof(cut));
    Err e = unit_vgo(t, 9, countof(cut));
    expect(e.status==SWASHM_MALFORMED && e.offset==15 &&
           streq(e.message, cstr("integer representation too long")));
    cut[14] = 0x00;                     // ends at 15, past the body's 9
    xcpy(unit_vbody, cut, countof(cut));
    e = unit_vgo(t, 9, countof(cut));
    expect(e.status==SWASHM_MALFORMED && e.offset==9 &&
           streq(e.message, cstr("unexpected end of section or function")));
    t->m.features = SWASHM_F_V2;
    e = unit_vgo(t, 9, countof(cut));
    expect(e.status==SWASHM_MALFORMED && e.offset==9 &&
           streq(e.message, cstr("unexpected end of section or function")));

    // The bits apart: MULTIMEMORY's flags with u32 offsets, MEMORY64's
    // u64 offsets with 2.0's flags
    t->m.features = SWASHM_F_V2 | SWASHM_F_MULTIMEMORY;
    VBAD(t, align, 0x00, 0x41,0x00, 0x28,0x20,0x00, 0x1a, 0x0b);
    VMAL(t, "integer too large", 0x00, 0x41,0x00,
         0x28,0x02,0x80,0x80,0x80,0x80,0x10, 0x1a, 0x0b);
    t->m.features = SWASHM_F_V2 | SWASHM_F_MEMORY64;
    VMAL(t, "malformed memop flags",
         0x00, 0x41,0x00, 0x28,0x42,0x01,0x00, 0x1a, 0x0b);
    VMAL(t, "zero byte expected", 0x00, 0x3f,0x01, 0x1a, 0x0b);
    VBAD(t, "offset out of range", 0x00, 0x41,0x00,
         0x28,0x02,0x80,0x80,0x80,0x80,0x10, 0x1a, 0x0b);
    VOK(t, 0x00, 0x42,0x00, 0x25,0x02, 0x1a, 0x0b);

    // 2.0's verdicts without either
    t->m.features = SWASHM_F_V2;
    VMAL(t, "malformed memop flags",
         0x00, 0x41,0x00, 0x28,0x42,0x01,0x00, 0x1a, 0x0b);
    VMAL(t, "zero byte expected",
         0x00, 0x41,0x00, 0x41,0x00, 0x41,0x00, 0xfc,0x0a,0x01,0x00, 0x0b);
    VMAL(t, "integer too large", 0x00, 0x41,0x00,
         0x28,0x02,0x80,0x80,0x80,0x80,0x10, 0x1a, 0x0b);
    unit_vinit(t);
}

// Multi-memory and memory64 in modules: limits, counts, segments.
static void unit_vmem64mod()
{
    u32 m7  = SWASHM_F_V2 | SWASHM_F_MULTIMEMORY | SWASHM_F_MEMORY64;
    u32 v2  = SWASHM_F_V2;
    u32 mm  = SWASHM_F_V2 | SWASHM_F_MULTIMEMORY;
    u32 m64 = SWASHM_F_V2 | SWASHM_F_MEMORY64;
    char const *lf = "malformed limits flags";

    // Limits: a flags byte of bits 0 and 2, then u64 bounds
    swashm_Load r = MODX(m7, 0, SEC(5, "\x02\x04\x01\x05\x00\x02"));
    OK(r);
    expect(r.module && r.module->mems[0].flags==SWASHM_ADDR64);
    expect(r.module && r.module->mems[1].flags==(SWASHM_ADDR64|SWASHM_HASMAX));
    expect(r.module && r.module->mems[1].max==2);
    MAL(MODX(m64, 0, SEC(5, "\x01\x08\x00")), lf);
    MAL(MODX(m64, 0, SEC(5, "\x01\x02\x00")), lf);       // shared
    MAL(MODX(m64, 0, SEC(5, "\x01\x81\x00\x00\x00")), lf);
    MAL(MODX(m64, 0, SEC(4, "\x01\x70\x10\x00")), lf);
    MAL(MODX(mm, 0, SEC(5, "\x01\x04\x00")), "integer too large");
    MAL(MODX(v2, 0, SEC(5, "\x01\x04\x00")), "integer too large");
    OK(MODX(m64, 0, SEC(5, "\x01\x00\x80\x80\x80\x80\x80\x00")));
    MAL(MODX(v2, 0, SEC(5, "\x01\x00\x80\x80\x80\x80\x80\x00")),
        "integer representation too long");

    // Bounds by address type, in 3.0's words
    OK(MODX(m7, 0, SEC(5, "\x01\x04\x80\x80\x80\x80\x80\x80\x40")));
    INV(MODX(m7, 0, SEC(5, "\x01\x04\x81\x80\x80\x80\x80\x80\x40")),
        "memory size must be at most 2^48 pages (256 TiB) for i64");
    INV(MODX(m7, 0, SEC(5, "\x01\x05\x00\x81\x80\x80\x80\x80\x80\x40")),
        "memory size must be at most 2^48 pages (256 TiB) for i64");
    INV(MODX(m7, 0, SEC(5, "\x01\x00\x81\x80\x04")),
        "memory size must be at most 2^16 pages (4 GiB) for i32");
    INV(MODX(m7, 0, SEC(2, "\x01\x00\x00\x02\x01\x00\x81\x80\x04")),
        "memory size must be at most 2^16 pages (4 GiB) for i32");
    INV(MODX(m7, 0, SEC(5, "\x01\x05\x02\x01")),
        "size minimum must not be greater than maximum");
    OK(MODX(m7, 0, SEC(4, "\x01\x70\x04\x80\x80\x80\x80\x10")));
    INV(MODX(m7, 0, SEC(4, "\x01\x70\x00\x80\x80\x80\x80\x10")),
        "table size must be at most 2^32-1 for i32");
    INV(MODX(m7, 0,
             SEC(2, "\x01\x00\x00\x01\x70\x01\x00\x80\x80\x80\x80\x10")),
        "table size must be at most 2^32-1 for i32");
    r = MODX(m7, 0, SEC(2, "\x01\x00\x00\x01\x70\x04\x00"));
    OK(r);
    expect(r.module && r.module->tables[0].lim.flags==SWASHM_ADDR64);

    // Several memories, imported and defined, and their LIMIT
    OK(MODX(mm, 0, SEC(2, "\x01\x00\x00\x02\x00\x00"),
            SEC(5, "\x02\x00\x00\x00\x00"),
            SEC(7, "\x01\x01" "m" "\x02\x02")));
    INV(MODX(m64, 0, SEC(5, "\x02\x00\x00\x00\x00")),
        "multiple memories are not allowed (yet)");
    {
        static char mems[1 + 2*101];
        mems[0] = 101;
        for (i32 i = 0; i < 101; i++) {
            mems[1+2*i] = 0;
            mems[2+2*i] = 0;
        }
        LIM(unitmod(mm, 0, 5, mems, (i32)countof(mems), -1),
            "too many memories");
        INV(unitmod(v2, 0, 5, mems, (i32)countof(mems), -1),
            "multiple memories are not allowed (yet)");
        mems[0] = 100;
        OK(unitmod(mm, 0, 5, mems, (i32)countof(mems)-2, -1));
        static char imps[1 + 5*101];        // "" "" memory, min 0
        imps[0] = 101;
        for (i32 i = 0; i < 101; i++) {
            xcpy(imps+1+5*i, (void *)"\x00\x00\x02\x00\x00", 5);
        }
        LIM(unitmod(mm, 0, 2, imps, (i32)countof(imps), -1),
            "too many memories");
        INV(unitmod(v2, 0, 2, imps, (i32)countof(imps), -1),
            "multiple memories are not allowed (yet)");
    }

    // Data segments name their memory; offsets have its address type
    #define D_TWO  SEC(5, "\x02\x00\x01\x04\x01")      // i32, then i64
    OK(MODX(m7, 0, D_TWO, SEC(11, "\x02\x02\x01\x42\x00\x0b\x00"
                                  "\x00\x41\x00\x0b\x00")));
    INV(MODX(m7, 0, D_TWO, SEC(11, "\x01\x02\x01\x41\x00\x0b\x00")),
        "type mismatch");
    INV(MODX(m7, 0, D_TWO, SEC(11, "\x01\x02\x02\x42\x00\x0b\x00")),
        "unknown memory 2");
    INV(MODX(m7, 0, D_TWO, SEC(11, "\x01\x02\x02\x01\x0b\x00")),
        "unknown memory 2");            // the memory before the offset
    #undef D_TWO
    OK(MODX(m7, 0, SEC(4, "\x01\x70\x04\x01"),
            SEC(9, "\x01\x00\x42\x00\x0b\x00")));
    INV(MODX(m7, 0, SEC(4, "\x01\x70\x04\x01"),
             SEC(9, "\x01\x00\x41\x00\x0b\x00")), "type mismatch");
    OK(MODX(m7, 0, SEC(4, "\x02\x70\x00\x01\x70\x04\x01"),
            SEC(9, "\x02\x02\x01\x42\x00\x0b\x00\x00" "\x00\x41\x00\x0b\x00")));

    // Constant expressions decode the new immediates
    INV(MODX(m7, 0, SEC(6, "\x01\x7f\x00\x28\x42\x01\x00\x0b")),
        "constant expression required");
    INV(MODX(m7, 0, SEC(6, "\x01\x7f\x00\x3f\x01\x0b")),
        "constant expression required");
    INV(MODX(m7, 0, SEC(6, "\x01\x7f\x00\xfc\x0a\x01\x02\x0b")),
        "constant expression required");
    MAL(MODX(m7, 0, SEC(6, "\x01\x7f\x00\x28\x80\x01\x00\x0b")),
        "malformed memop flags");
}

// Typed function references (M9, §11.6)

// M9's fixture: unit_vinit's under FUNCREFS and TAILCALL, plus types
// 12-23 and functions 5-7 (types 15, 14 and 20), 2 and 5 declared for
// ref.func. Type 15 is a declared subtype of type 1, which is not final.
static void unit_vrefsinit(VT *t)
{
    unit_vinit(t);
    unit_vtype(t, 12, "!1:");
    unit_vtype(t, 13, "1:i");
    unit_vtype(t, 14, ":!1");
    unit_vtype(t, 15, "i:i");
    unit_vtype(t, 16, "1:!1");
    unit_vtype(t, 17, "1:1");
    unit_vtype(t, 18, ":R");
    unit_vtype(t, 19, ":r");
    unit_vtype(t, 20, ":1");
    unit_vtype(t, 21, ":i!1");
    unit_vtype(t, 22, "E:E");
    unit_vtype(t, 23, "!1:1");
    t->types[1].final  = 0;
    t->types[15].super = 1;
    t->m.ntypes        = 24;
    t->functypes[5]    = 15;
    t->functypes[6]    = 14;
    t->functypes[7]    = 20;
    t->m.nfuncs        = 8;
    t->refs[0]        |= 1<<5;
    t->m.features      = SWASHM_F_V2 | SWASHM_F_TAILCALL | SWASHM_F_FUNCREFS;
}

// Whether types.cpp's 3.0 readers are real: the M9 contract's stubs fail.
static b32 unit_vreaders()
{
    u8     b[1] = {0x7f};
    Err    e    = {};
    Reader r    = {b, b+1, b, &e};
    return readvaltype(&r, SWASHM_F_V3)==VT_I32 && !e.status;
}

// `block unreachable end`: the validator goes on live, running hooks,
// but no edge reaches the label, so the translator is dead and its hooks
// return at once. The M9 instructions' hooks run and are traced without
// depending on the translator's support for them. Blocks opened after it
// are dead (xblock), so no hook runs in them, but they are typed in
// full, as live code.
#define VDEAD 0x02,0x40, 0x00, 0x0b

// The instructions with FUNCREFS clear, then subtyping in the places
// 2.0 had equality, then each new instruction, valid and not, reachable
// and not, with the reference's (ref bot) in unreachable code.
static void unit_vfuncrefs(VT *t)
{
    unit_vinit(t);
    t->m.features = SWASHM_F_V2 | SWASHM_F_TAILCALL;
    VMAL(t, "illegal opcode", 0x00, 0x00, 0x14,0x01, 0x0b);
    VMAL(t, "illegal opcode", 0x00, 0x00, 0x15,0x01, 0x0b);
    VMAL(t, "illegal opcode", 0x00, 0x00, 0xd4, 0x0b);
    VMAL(t, "illegal opcode", 0x00, 0x00, 0xd5,0x00, 0x0b);
    VMAL(t, "illegal opcode", 0x00, 0x00, 0xd6,0x00, 0x0b);
    VMAL(t, "illegal opcode", 0x00, 0x00, 0xfb,0x00, 0x0b);
    VMAL(t, "illegal opcode", 0x00, 0x00, 0xd3, 0x0b);     // ref.eq
    unit_vrefsinit(t);
    t->m.features = SWASHM_F_V2;
    t->functypes[1] = 18;                   // (result (ref func))
    VBAD(t, "type mismatch", 0x00, 0xd2,0x02, 0x0b);    // 2.0: funcref
    t->m.features = SWASHM_F_V2 | SWASHM_F_FUNCREFS;
    VOK(t, 0x00, 0xd2,0x02, 0x0b);
    VMAL(t, "illegal opcode", 0x00, 0x00, 0x15,0x01, 0x0b);  // no TAILCALL
    VCASE(t, SWASHM_LIMIT, "unsupported feature: gc", 0x00, 0xfb,0x00, 0x0b);
    // ref.eq, GC's one opcode outside 0xfb: LIMIT, valid or not in 3.0
    VCASE(t, SWASHM_LIMIT, "unsupported feature: gc", 0x00, 0x00, 0xd3, 0x0b);
    VCASE(t, SWASHM_LIMIT, "unsupported feature: gc",
          0x00, 0xd0,0x70, 0xd0,0x70, 0xd3, 0x1a, 0x0b);

    // ref.func is (ref $t), a subtype of funcref and of its supertypes'
    unit_vrefsinit(t);
    t->functypes[1] = 14;                   // (result (ref $1))
    VOK(t, 0x00, 0xd2,0x02, 0x0b);
    VOK(t, 0x00, 0xd2,0x05, 0x0b);          // type 15 <: type 1
    VBAD(t, "type mismatch", 0x00, 0x23,0x02, 0x0b);
    t->functypes[1] = 0;
    VOK(t, 0x00, 0xd2,0x02, 0x24,0x02, 0x0b);              // global.set
    VOK(t, 0x00, 0x41,0x00, 0xd2,0x02, 0x26,0x00, 0x0b);    // table.set
    VBAD(t, "type mismatch", 0x00, 0x41,0x00, 0xd2,0x02, 0x26,0x01, 0x0b);
    t->functypes[1] = 20;                   // (result (ref null $1))
    VOK(t, 0x00, 0x10,0x06, 0x0b);          // call's results
    VOK(t, 0x00, 0x12,0x06, 0x0b);          // return_call's
    t->functypes[1] = 14;
    VBAD(t, "type mismatch", 0x00, 0x12,0x07, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x10,0x07, 0x0b);

    // Labels: br_table to (ref null $1) and (ref $1)
    t->functypes[1] = 16;                   // (ref null $1) -> (ref $1)
    VOK(t, 0x00, VDEAD, 0x02,0x14, 0x02,0x0e, 0x20,0x00, 0xd4, 0x41,0x00,
           0x0e,0x01,0x00,0x01, 0x0b, 0x0b, 0xd4, 0x0b);
    VBAD(t, "type mismatch",
         0x00, 0x02,0x14, 0x02,0x0e, 0x20,0x00, 0x41,0x00,
         0x0e,0x01,0x00,0x01, 0x0b, 0x0b, 0xd4, 0x0b);
    VBAD(t, "type mismatch",            // the label of br, br_if
         0x00, 0x02,0x0e, 0x20,0x00, 0x0c,0x00, 0x0b, 0x0b);
    VBAD(t, "type mismatch",
         0x00, 0x02,0x0e, 0x20,0x00, 0x41,0x00, 0x0d,0x00, 0x0b, 0x0b);
    VOK(t, 0x00, 0x02,0x14, 0x20,0x00, 0x41,0x00, 0x0d,0x00, 0x0b, 0x1a,
           0x00, 0x0b);

    // An if without else: its params need only be subtypes of its results
    t->functypes[1] = 23;                   // (ref $1) -> (ref null $1)
    VOK(t, 0x00, 0x20,0x00, 0x41,0x01, 0x04,0x17, 0x0b, 0x0b);
    t->functypes[1] = 17;                   // (ref null $1) -> (ref null $1)
    VBAD(t, "type mismatch",
         0x00, VDEAD, 0x20,0x00, 0x41,0x01, 0x04,0x10, 0xd4, 0x0b, 0x0b);

    // call_ref
    t->functypes[1] = 13;                   // (ref null $1) -> i32
    VOK(t, 0x00, VDEAD, 0x41,0x05, 0x20,0x00, 0x14,0x01, 0x0b);
    VTRACE(t, -1, WOP_BLOCK, WOP_UNREACHABLE, WOP_END, WOP_I32CONST,
           WOP_LOCALGET, WOP_CALLREF, WOP_END, -2);
    expect(t->v.trace[6].nopd == 2);        // the reference on top
    VOK(t, 0x00, VDEAD, 0x41,0x05, 0xd2,0x02, 0x14,0x01, 0x0b);
    VOK(t, 0x00, VDEAD, 0x41,0x05, 0xd2,0x05, 0x14,0x01, 0x0b);  // subtype
    VBAD(t, "type mismatch", 0x00, 0x41,0x05, 0xd2,0x02, 0x14,0x0f, 0x0b);
    VBAD(t, "unknown type", 0x00, 0x41,0x05, 0x20,0x00, 0x14,0x18, 0x0b);
    VBAD(t, "unknown type", 0x00, 0x00, 0x14,0x80,0x80,0x80,0x80,0x0f,
         0x0b);
    VBAD(t, "type mismatch", 0x00, 0x20,0x00, 0x41,0x05, 0x14,0x01, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x41,0x05, 0x23,0x02, 0x14,0x01, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x42,0x05, 0x20,0x00, 0x14,0x01, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x20,0x00, 0x14,0x01, 0x0b);
    VBAD(t, "type mismatch",            // the result is i32
         0x00, 0x41,0x05, 0x20,0x00, 0x14,0x01, 0x50, 0x0b);
    VOK(t, 0x00, 0x00, 0x14,0x01, 0x0b);
    VOK(t, 0x00, 0x00, 0x20,0x00, 0x14,0x01, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x00, 0x23,0x02, 0x14,0x01, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x00, 0x42,0x00, 0x20,0x00, 0x14,0x01,
         0x0b);

    // return_call_ref: results first, then polymorphic
    VOK(t, 0x00, VDEAD, 0x41,0x05, 0x20,0x00, 0x15,0x01, 0x0b);
    VTRACE(t, -1, WOP_BLOCK, WOP_UNREACHABLE, WOP_END, WOP_I32CONST,
           WOP_LOCALGET, WOP_RETURNCALLREF, WOP_END, -2);
    VOK(t, 0x00, VDEAD, 0x41,0x05, 0x20,0x00, 0x15,0x01, 0x42,0x00, 0x1a,
           0x0b);
    VBAD(t, "type mismatch",
         0x00, 0x41,0x05, 0x20,0x00, 0x15,0x01, 0x42,0x00, 0x0b);
    VOK(t, 0x00, 0x00, 0x15,0x01, 0x0b);
    VBAD(t, "unknown type", 0x00, 0x00, 0x15,0x18, 0x0b);
    t->functypes[1] = 0;
    VBAD(t, "type mismatch", 0x00, 0x41,0x05, 0xd2,0x02, 0x15,0x01, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x00, 0x15,0x01, 0x0b);

    // ref.as_non_null; unreachable, it gives (ref bot), a subtype of
    // every reference type and of nothing else (unreached-invalid 699)
    t->functypes[1] = 16;                   // (ref null $1) -> (ref $1)
    VOK(t, 0x00, VDEAD, 0x20,0x00, 0xd4, 0x0b);
    VTRACE(t, -1, WOP_BLOCK, WOP_UNREACHABLE, WOP_END, WOP_LOCALGET,
           WOP_REFASNONNULL, WOP_END, -2);
    VBAD(t, "type mismatch", 0x00, 0x20,0x00, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x41,0x00, 0xd4, 0x1a, 0x00, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0xd4, 0x1a, 0x00, 0x0b);
    VOK(t, 0x00, 0x00, 0xd4, 0x0b);
    VOK(t, 0x00, 0x00, 0xd4, 0xd4, 0x0b);
    VOK(t, 0x00, 0x00, 0xd4, 0xd1, 0x1a, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x00, 0xd4, 0x8b, 0x1a, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x00, 0xd4, 0x41,0x00, 0x1b, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x00, 0x41,0x00, 0xd4, 0x0b);
    t->functypes[1] = 14;
    VBAD(t, "type mismatch", 0x00, 0x23,0x02, 0xd4, 0x0b);
    t->functypes[1] = 18;                   // (result (ref func))
    VOK(t, 0x00, VDEAD, 0x23,0x02, 0xd4, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x23,0x02, 0x0b);

    // br_on_null: the label's values below the reference, retyped to
    // the label's, and the reference made non-null
    t->functypes[1] = 16;
    VOK(t, 0x00, VDEAD, 0x02,0x40, 0x20,0x00, 0xd5,0x00, 0x0f, 0x0b, 0x00,
           0x0b);
    VOK(t, 0x00, VDEAD, 0xd2,0x02, 0x20,0x00, 0xd5,0x00, 0x1a, 0x0b);
    VTRACE(t, -1, WOP_BLOCK, WOP_UNREACHABLE, WOP_END, WOP_REFFUNC,
           WOP_LOCALGET, WOP_BRONNULL, WOP_DROP, WOP_END, -2);
    expect(t->v.trace[6].nopd == 2);
    VBAD(t, "type mismatch",
         0x00, 0x02,0x40, 0x20,0x00, 0x0f, 0x0b, 0x00, 0x0b);
    VOK(t, 0x00, VDEAD, 0x02,0x06, 0x41,0x07, 0x20,0x00, 0xd5,0x00, 0x1a,
           0x0b, 0x1a, 0x00, 0x0b);
    VBAD(t, "type mismatch",
         0x00, 0x02,0x06, 0x42,0x07, 0x20,0x00, 0xd5,0x00, 0x1a, 0x0b, 0x1a,
         0x00, 0x0b);
    VBAD(t, "type mismatch",            // the value now has the label's type
         0x00, VDEAD, 0x02,0x14, 0xd2,0x02, 0x20,0x00, 0xd5,0x00, 0x1a, 0x0f,
         0x0b, 0x00, 0x0b);
    VOK(t, 0x00, VDEAD, 0x02,0x14, 0xd2,0x02, 0x20,0x00, 0xd5,0x00, 0x1a,
           0xd4, 0x0f, 0x0b, 0x00, 0x0b);
    VBAD(t, "type mismatch",
         0x00, 0x02,0x40, 0x41,0x00, 0xd5,0x00, 0x0b, 0x00, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x02,0x40, 0xd5,0x00, 0x0b, 0x00, 0x0b);
    VBAD(t, "unknown label 2", 0x00, 0x20,0x00, 0xd5,0x02, 0x0b);
    VOK(t, 0x00, 0x00, 0xd5,0x00, 0x1a, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x00, 0xd5,0x00, 0x0b);
    VBAD(t, "type mismatch",
         0x00, 0x02,0x40, 0x00, 0xd5,0x00, 0x8b, 0x1a, 0x0b, 0x00, 0x0b);
    VBAD(t, "type mismatch",
         0x00, 0x02,0x40, 0x00, 0x41,0x00, 0xd5,0x00, 0x0b, 0x00, 0x0b);
    t->functypes[1] = 18;                   // unreached-valid 92
    VOK(t, 0x00, 0x02,0x13, 0x00, 0xd5,0x00, 0x0f, 0x0b, 0x00, 0x0b);

    // br_on_non_null: the label ends in a reference, which carries it
    t->functypes[1] = 16;
    VOK(t, 0x00, VDEAD, 0x02,0x0e, 0x20,0x00, 0xd6,0x00, 0x00, 0x0b, 0x0b);
    VOK(t, 0x00, VDEAD, 0x20,0x00, 0xd6,0x00, 0x00, 0x0b);
    VTRACE(t, -1, WOP_BLOCK, WOP_UNREACHABLE, WOP_END, WOP_LOCALGET,
           WOP_BRONNONNULL, WOP_UNREACHABLE, WOP_END, -2);
    expect(t->v.trace[5].nopd == 1);
    VBAD(t, "type mismatch",            // no label values
         0x00, 0x02,0x40, 0x20,0x00, 0xd6,0x00, 0x0b, 0x00, 0x0b);
    VBAD(t, "type mismatch",            // no reference last
         0x00, 0x02,0x06, 0x20,0x00, 0xd6,0x00, 0x00, 0x0b, 0x1a, 0x00, 0x0b);
    VOK(t, 0x00, VDEAD, 0x02,0x14, 0x20,0x00, 0xd6,0x00, 0x00, 0x0b, 0xd4,
           0x0b);
    VBAD(t, "type mismatch",
         0x00, 0x02,0x0e, 0x23,0x02, 0xd6,0x00, 0x00, 0x0b, 0x0b);
    VBAD(t, "type mismatch",
         0x00, 0x02,0x0e, 0x41,0x00, 0xd6,0x00, 0x00, 0x0b, 0x0b);
    VOK(t, 0x00, VDEAD, 0x02,0x0e, 0xd2,0x05, 0xd6,0x00, 0x00, 0x0b, 0x0b);
    VOK(t, 0x00, VDEAD, 0x02,0x15, 0x41,0x00, 0x20,0x00, 0xd6,0x00, 0x1a,
           0x00, 0x0b, 0x0f, 0x0b);
    VBAD(t, "type mismatch",
         0x00, 0x02,0x15, 0x42,0x00, 0x20,0x00, 0xd6,0x00, 0x1a, 0x00, 0x0b,
         0x0f, 0x0b);
    VBAD(t, "type mismatch",            // the reference is gone
         0x00, 0x02,0x0e, 0x20,0x00, 0xd6,0x00, 0x1a, 0x00, 0x0b, 0x0b);
    VOK(t, 0x00, 0x02,0x0e, 0x00, 0xd6,0x00, 0x00, 0x0b, 0x0b);
    VOK(t, 0x00, 0x02,0x15, 0x00, 0xd6,0x00, 0x45, 0x00, 0x0b, 0x0f, 0x0b);
    VBAD(t, "type mismatch",
         0x00, 0x02,0x15, 0x00, 0xd6,0x00, 0x8b, 0x00, 0x0b, 0x0f, 0x0b);

    // Untyped select takes no reference
    t->functypes[1] = 17;
    VBAD(t, "type mismatch",
         0x00, 0x20,0x00, 0x20,0x00, 0x41,0x00, 0x1b, 0x0b);
    t->functypes[1] = 0;
    t->m.features = SWASHM_F_V2;
}

// The cases that decode 3.0 types with types.cpp's readers: locals,
// block types, select t and ref.null, and non-defaultable locals
// (local_init, ref).
static void unit_vtyped(VT *t)
{
    unit_vrefsinit(t);
    t->functypes[1] = 22;                   // (ref extern) -> (ref extern)
    // local 1 (ref extern)
    VOK(t, 0x01, 0x01,0x64,0x6f, 0x20,0x00, 0x21,0x01, 0x20,0x01, 0x0b);
    VBAD(t, "uninitialized local",
         0x01, 0x01,0x64,0x6f, 0x20,0x01, 0x1a, 0x20,0x00, 0x0b);
    VOK(t, 0x01, 0x01,0x64,0x6f, 0x20,0x00, 0x22,0x01, 0x1a, 0x20,0x01,
           0x0b);
    VOK(t, 0x01, 0x01,0x64,0x6f, 0x20,0x00, 0x21,0x01,
           0x02,0x40, 0x20,0x01, 0x1a, 0x0b, 0x20,0x01, 0x0b);
    VBAD(t, "uninitialized local",      // $uninit-after-end
         0x01, 0x01,0x64,0x6f, 0x02,0x40, 0x20,0x00, 0x21,0x01, 0x20,0x00,
         0x22,0x01, 0x1a, 0x0b, 0x20,0x01, 0x1a, 0x20,0x00, 0x0b);
    VBAD(t, "uninitialized local",      // $uninit-in-else
         0x01, 0x01,0x64,0x6f, 0x41,0x00, 0x04,0x40, 0x20,0x00, 0x21,0x01,
         0x05, 0x20,0x01, 0x1a, 0x0b, 0x20,0x00, 0x0b);
    VBAD(t, "uninitialized local",      // $uninit-from-if
         0x01, 0x01,0x64,0x6f, 0x41,0x00, 0x04,0x40, 0x20,0x00, 0x21,0x01,
         0x05, 0x20,0x00, 0x21,0x01, 0x0b, 0x20,0x01, 0x0b);
    VBAD(t, "uninitialized local",      // a loop's end alike
         0x01, 0x01,0x64,0x6f, 0x03,0x40, 0x20,0x00, 0x21,0x01, 0x0b,
         0x20,0x01, 0x0b);
    VOK(t, 0x01, 0x01,0x64,0x6f,        // an outer set outlives an inner end
           0x02,0x40, 0x20,0x00, 0x21,0x01, 0x02,0x40, 0x20,0x00, 0x21,0x01,
           0x0b, 0x20,0x01, 0x1a, 0x0b, 0x20,0x00, 0x0b);
    VBAD(t, "uninitialized local",
         0x01, 0x01,0x64,0x6f, 0x02,0x40, 0x02,0x40, 0x20,0x00, 0x21,0x01,
         0x0b, 0x20,0x01, 0x1a, 0x0b, 0x20,0x00, 0x0b);
    VOK(t, 0x01, 0x01,0x64,0x6f, 0x00, 0x21,0x01, 0x20,0x01, 0x0b);
    VBAD(t, "uninitialized local",      // even unreachable
         0x01, 0x01,0x64,0x6f, 0x00, 0x20,0x01, 0x0b);
    VOK(t, 0x01, 0x01,0x63,0x6f, 0x20,0x01, 0x1a, 0x20,0x00, 0x0b);
    VOK(t, 0x02, 0x28,0x7f, 0x01,0x64,0x6f,     // local 41, a second word
           0x20,0x00, 0x21,0x29, 0x20,0x29, 0x0b);
    VBAD(t, "uninitialized local",
         0x02, 0x28,0x7f, 0x01,0x64,0x6f, 0x20,0x29, 0x0b);
    VOK(t, 0x03, 0x28,0x7f, 0x01,0x64,0x6f, 0x01,0x7f,
           0x20,0x2a, 0x1a, 0x20,0x00, 0x0b);
    VOK(t, 0x01, 0x02,0x64,0x6f,        // two, set and unset alternately
           0x02,0x40, 0x20,0x00, 0x21,0x02, 0x20,0x00, 0x21,0x01, 0x0b,
           0x20,0x00, 0x21,0x01, 0x02,0x40, 0x20,0x00, 0x21,0x02, 0x0b,
           0x20,0x01, 0x0b);
    VBAD(t, "uninitialized local",
         0x01, 0x02,0x64,0x6f,
         0x20,0x00, 0x21,0x01, 0x02,0x40, 0x20,0x00, 0x21,0x02, 0x0b,
         0x20,0x02, 0x0b);
    VBAD(t, "unknown type", 0x01, 0x01,0x63,0x3f, 0x20,0x00, 0x0b);
    VCASE(t, SWASHM_LIMIT, "unsupported feature: gc",
          0x01, 0x01,0x63,0x6e, 0x20,0x00, 0x0b);
    VBAD(t, "type mismatch",            // local.set: subtyping
         0x01, 0x01,0x64,0x6f, 0x23,0x02, 0x21,0x01, 0x20,0x00, 0x0b);
    t->functypes[1] = 0;
    VOK(t, 0x01, 0x01,0x63,0x70, 0xd2,0x02, 0x21,0x00, 0x0b);

    // ref.null of any heap type
    t->functypes[1] = 17;                   // (ref null $1) -> (ref null $1)
    VOK(t, 0x00, 0xd0,0x01, 0x0b);
    VOK(t, 0x00, 0xd0,0x73, 0x0b);          // nofunc
    VBAD(t, "type mismatch", 0x00, 0xd0,0x70, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0xd0,0x6f, 0x0b);
    VBAD(t, "unknown type", 0x00, 0xd0,0x3f, 0x0b);
    VCASE(t, SWASHM_LIMIT, "unsupported feature: gc", 0x00, 0xd0,0x6e, 0x0b);
    t->functypes[1] = 13;
    VOK(t, 0x00, VDEAD, 0x41,0x05, 0xd0,0x01, 0x14,0x01, 0x0b);
    VOK(t, 0x00, VDEAD, 0x41,0x05, 0xd0,0x73, 0x14,0x01, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x41,0x05, 0xd0,0x70, 0x14,0x01, 0x0b);

    // select t of references
    t->functypes[1] = 17;
    VOK(t, 0x00, 0x20,0x00, 0xd2,0x02, 0x41,0x00, 0x1c,0x01,0x63,0x01, 0x0b);
    VOK(t, 0x00, 0x20,0x00, 0xd2,0x02, 0x41,0x00, 0x1c,0x01,0x63,0x70, 0x1a,
           0x20,0x00, 0x0b);
    VBAD(t, "type mismatch",
         0x00, 0x20,0x00, 0xd2,0x02, 0x41,0x00, 0x1c,0x01,0x64,0x01, 0x0b);
    VBAD(t, "unknown type", 0x00, 0x00, 0x1c,0x01,0x63,0x3f, 0x0b);
    VBAD(t, "invalid result arity",     // the arity before the types
         0x00, 0x00, 0x1c,0x02,0x63,0x3f,0x7f, 0x0b);
    VOK(t, 0x00, 0x00, 0x1c,0x01,0x63,0x01, 0x0b);

    // Block types: reference results; the type, then the condition
    t->functypes[1] = 16;
    VOK(t, 0x00, VDEAD, 0x02,0x64,0x01, 0x20,0x00, 0xd4, 0x0b, 0x0b);
    VBAD(t, "type mismatch",
         0x00, 0x02,0x64,0x01, 0x20,0x00, 0x0b, 0x0b);
    VBAD(t, "unknown type",             // ref.wast $block-result-invalid
         0x00, 0x02,0x64,0x3f, 0x00, 0x0b, 0x1a, 0x00, 0x0b);
    VBAD(t, "unknown type",             // ref.wast $if-invalid
         0x00, 0x04,0x64,0x3f, 0x05, 0x0b, 0x1a, 0x00, 0x0b);
    VCASE(t, SWASHM_LIMIT, "unsupported feature: gc",
          0x00, 0x02,0x63,0x6e, 0x00, 0x0b, 0x1a, 0x00, 0x0b);
    VOK(t, 0x00, 0x02,0x7f, 0x41,0x01, 0x0b, 0x1a, 0x00, 0x0b);
    VOK(t, 0x00, 0x02,0x06, 0x41,0x01, 0x0b, 0x1a, 0x00, 0x0b);
    VOK(t, 0x00, 0x02,0x40, 0x0b, 0x00, 0x0b);
    VMAL(t, 0, 0x00, 0x02,0x50, 0x0b, 0x00, 0x0b);
    t->functypes[1] = 0;
    t->m.features = SWASHM_F_V2;
}
#undef VDEAD

// Exception handling (M10): the tags 0 [], 1 [i32], 2 [exnref], 3
// [v128 i32], of types 0, 7, 24 and 25; type 26 [] -> [exnref], 27
// [i32] -> [i32 i32].
static void unit_vexninit(VT *t)
{
    unit_vrefsinit(t);
    unit_vtype(t, 24, "x:");
    unit_vtype(t, 25, "vi:");
    unit_vtype(t, 26, ":x");
    unit_vtype(t, 27, "i:ii");
    t->m.ntypes    = 28;
    t->tagtypes[0] = 0;
    t->tagtypes[1] = 7;
    t->tagtypes[2] = 24;
    t->tagtypes[3] = 25;
    t->m.tagtypes  = t->tagtypes;
    t->m.ntags     = 4;
    t->m.features |= SWASHM_F_EXCEPTIONS;
}

#define VDEADX 0x02,0x40, 0x00, 0x0b

static void unit_vexn(VT *t)
{
    // Without EXCEPTIONS, and legacy exception handling always
    unit_vrefsinit(t);
    VMAL(t, "illegal opcode", 0x00, 0x08,0x00, 0x0b);
    VMAL(t, "illegal opcode", 0x00, 0x0a, 0x0b);
    VMAL(t, "illegal opcode", 0x00, 0x1f,0x40,0x00, 0x0b, 0x0b);
    unit_vexninit(t);
    VMAL(t, "illegal opcode", 0x00, 0x06,0x40, 0x0b, 0x0b);  // try
    VMAL(t, "illegal opcode", 0x00, 0x07,0x00, 0x0b);        // catch
    VMAL(t, "illegal opcode", 0x00, 0x09,0x00, 0x0b);        // rethrow
    VMAL(t, "illegal opcode", 0x00, 0x18,0x00, 0x0b);        // delegate
    VMAL(t, "illegal opcode", 0x00, 0x19, 0x0b);             // catch_all

    // throw and throw_ref
    VOK(t, 0x00, 0x08,0x00, 0x0b);
    VTRACE(t, -1, WOP_THROW, WOP_END, -2);
    VBAD(t, "unknown tag 4", 0x00, 0x08,0x04, 0x0b);
    VBAD(t, "unknown tag", 0x00, 0x08,0x0a, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x08,0x01, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x42,0x00, 0x08,0x01, 0x0b);
    VOK(t, 0x00, 0x41,0x05, 0x08,0x01, 0x0b);
    VOK(t, 0x00, 0x41,0x05, 0x08,0x00, 0x1a, 0x0b);   // then unreachable
    VOK(t, 0x00, 0xd0,0x69, 0x08,0x02, 0x0b);
    VOK(t, 0x00, 0xfd,0x0c, 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
           0x41,0x01, 0x08,0x03, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x0a, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0xd0,0x70, 0x0a, 0x0b);
    VOK(t, 0x00, 0xd0,0x69, 0x0a, 0x0b);
    VOK(t, 0x00, 0xd0,0x74, 0x0a, 0x0b);      // noexn <: exn
    VOK(t, 0x00, 0x00, 0x0a, 0x0b);
    VTRACE(t, -1, WOP_UNREACHABLE, WOP_END, -2);
    VOK(t, 0x01,0x01,0x69, 0x20,0x00, 0x0a, 0x0b);

    // try_table: decoding first, then each clause's tag and label in
    // order, then its values, then the params
    VOK(t, 0x00, 0x1f,0x40,0x00, 0x0b, 0x0b);
    VTRACE(t, -1, WOP_TRYTABLE, WOP_END, WOP_END, -2);
    VOK(t, 0x00, 0x1f,0x40,0x01, 0x02,0x00, 0x0b, 0x0b);
    VMAL(t, "malformed catch clause", 0x00, 0x1f,0x40,0x01, 0x04,0x00,
         0x0b, 0x0b);
    VMAL(t, "malformed catch clause", 0x00, 0x1f,0x40,0x02, 0x02,0x05,
         0x07,0x00, 0x0b, 0x0b);
    VMAL(t, "length out of bounds", 0x00, 0x1f,0x40,0x7f, 0x0b, 0x0b);
    VBAD(t, "unknown tag 9", 0x00, 0x1f,0x40,0x01, 0x00,0x09,0x09,
         0x0b, 0x0b);
    VBAD(t, "unknown label 9", 0x00, 0x1f,0x40,0x01, 0x00,0x00,0x09,
         0x0b, 0x0b);
    VBAD(t, "unknown label 1", 0x00, 0x1f,0x40,0x01, 0x02,0x01,
         0x0b, 0x0b);                       // labels outside the try_table
    VBAD(t, "unknown type", 0x00, 0x1f,0x2a,0x01, 0x02,0x09,
         0x0b, 0x0b);                       // the block type first
    VBAD(t, "unknown label 9", 0x00, 0x1f,0x40,0x02, 0x00,0x00,0x00,
         0x02,0x09, 0x0b, 0x0b);            // in order
    VBAD(t, "type mismatch", 0x00, 0x1f,0x40,0x02, 0x00,0x01,0x00,
         0x02,0x09, 0x0b, 0x0b);            // values right after the label
    VBAD(t, "type mismatch", 0x00, 0x1f,0x40,0x01, 0x03,0x00,
         0x0b, 0x0b);                       // the function takes no handle
    VBAD(t, "type mismatch", 0x00, 0x1f,0x40,0x01, 0x01,0x00,0x00,
         0x0b, 0x0b);
    // block (result i32): catch 1 there, catch 0 not; (ref exn) results
    VOK(t, 0x00, 0x02,0x7f, 0x1f,0x40,0x01, 0x00,0x01,0x00, 0x0b,
           0x41,0x00, 0x0b, 0x1a, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x02,0x7f, 0x1f,0x40,0x01, 0x00,0x00,0x00,
         0x0b, 0x41,0x00, 0x0b, 0x1a, 0x0b);
    VOK(t, 0x00, 0x02,0x64,0x69, 0x1f,0x40,0x01, 0x03,0x00, 0x0b,
           0x00, 0x0b, 0x1a, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x02,0x69, 0x1f,0x40,0x01, 0x02,0x00,
         0x0b, 0xd0,0x69, 0x0b, 0x1a, 0x0b);    // catch_all carries none
    t->functypes[1] = 26;                   // [] -> [exnref]
    VOK(t, 0x00, 0x1f,0x40,0x01, 0x03,0x00, 0x0b, 0xd0,0x69, 0x0b);
    VOK(t, 0x00, 0x02,0x40, 0x1f,0x40,0x01, 0x00,0x02,0x01, 0x0b, 0x0b,
           0xd0,0x69, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x02,0x7f, 0x1f,0x40,0x01, 0x03,0x00,
         0x0b, 0x41,0x00, 0x0b, 0x1a, 0xd0,0x69, 0x0b);
    t->functypes[1] = 0;
    // loops take their params; try_table's own params and results
    VOK(t, 0x00, 0x03,0x40, 0x1f,0x40,0x01, 0x02,0x00, 0x0b, 0x0b, 0x0b);
    VOK(t, 0x00, 0x41,0x01, 0x03,0x07, 0x1f,0x40,0x01, 0x00,0x01,0x00,
           0x0b, 0x1a, 0x0b, 0x0b);
    VOK(t, 0x00, 0x41,0x01, 0x1f,0x1b,0x00, 0x41,0x02, 0x0b, 0x1a,0x1a,
           0x0b);
    VBAD(t, "type mismatch", 0x00, 0x1f,0x1b,0x00, 0x41,0x02, 0x0b,
         0x1a,0x1a, 0x0b);
    // throws caught, unreachable and dead code
    VOK(t, 0x00, 0x02,0x40, 0x1f,0x40,0x01, 0x02,0x00, 0x08,0x00, 0x0b,
           0x0b, 0x0b);
    VBAD(t, "unknown tag 7", 0x00, 0x00, 0x1f,0x40,0x01, 0x00,0x07,0x00,
         0x0b, 0x0b);
    VOK(t, 0x00, VDEADX, 0x1f,0x40,0x01, 0x02,0x00, 0x08,0x00, 0x0b, 0x0b);
    VTRACE(t, -1, WOP_BLOCK, WOP_UNREACHABLE, WOP_END, WOP_TRYTABLE,
           WOP_END, -2);
    VBAD(t, "unknown tag 7", 0x00, VDEADX, 0x08,0x07, 0x0b);
    unit_vrefsinit(t);
}
#undef VDEADX

// GC (M11): types 28-36 struct and array types, 37-39 function types
// with GC results, elem 2 of (ref null $28), on top of M10's module.
// A field's letters: + mutable, b i8, h i16, else unit_vletter's.
static void unit_vgcdef(VT *t, i32 i, u8 kind, char const *fs)
{
    DefType *d = t->types + i;
    *d = DefType{};
    d->kind   = kind;
    d->final  = 1;
    d->super  = -1;
    d->canon  = i;
    d->fields = t->fields[i];
    i32 n = 0;
    while (*fs) {
        FieldType *f = d->fields + n++;
        *f = FieldType{};
        if (*fs == '+') {
            f->mut = 1;
            fs++;
        }
        if (*fs == 'b') {
            f->type = ST_I8;
            fs++;
        } else if (*fs == 'h') {
            f->type = ST_I16;
            fs++;
        } else {
            f->type = unit_vletter(&fs);
        }
    }
    d->nparams = n;
}

static void unit_vgcinit(VT *t)
{
    unit_vexninit(t);
    unit_vgcdef(t, 28, DT_STRUCT, "+i+b#28h");
    unit_vgcdef(t, 29, DT_ARRAY,  "+i");
    unit_vgcdef(t, 30, DT_ARRAY,  "b");
    unit_vgcdef(t, 31, DT_ARRAY,  "+#28");
    unit_vgcdef(t, 32, DT_STRUCT, "");          // 35's supertype
    unit_vgcdef(t, 33, DT_STRUCT, "%28");
    unit_vgcdef(t, 34, DT_ARRAY,  "+%32");
    unit_vgcdef(t, 35, DT_STRUCT, "I");
    unit_vgcdef(t, 36, DT_ARRAY,  "+b");
    unit_vtype(t, 37, ":a");
    unit_vtype(t, 38, ":A");
    unit_vtype(t, 39, ":#28");
    t->supers[0]        = 32;
    t->types[32].final  = 0;
    t->types[32].supers = t->supers;
    t->types[35].super  = 32;
    t->types[35].depth  = 1;
    t->m.ntypes         = 40;
    for (i32 i = 28; i <= 36; i++) {    // as types.cpp lays them out
        t->types[i].size = typelayout(t->types, 40, t->types+i);
    }
    t->elems[2].type    = vtref(28, 1);
    t->m.nelems         = 3;
    t->m.features      |= SWASHM_F_GC;
    t->m.gcrecords      = 1;            // as typepatterns sets it
}

// Each 0xFB instruction and ref.eq, valid and not, in the reference's
// order of checks; the types 3.0 had with GC's.
static void unit_vgc(VT *t)
{
    unit_vgcinit(t);
    VMAL(t, "illegal opcode", 0x00, 0x00, 0xfb,0x1f, 0x0b);
    VMAL(t, "illegal opcode", 0x00, 0x00, 0xfb,0x80,0x01, 0x0b);
    VOK(t, 0x01, 0x01,0x6e, 0xd0,0x6e, 0x21,0x00, 0xd0,0x71, 0x21,0x00,
           0xd0,0x1c, 0x21,0x00, 0x0b);
    // Type indexes that must name function types
    VBAD(t, "non-function type", 0x00, 0x02,0x1c, 0x0b, 0x0b);
    VBAD(t, "non-function type", 0x00, 0x14,0x1c, 0x0b);
    VBAD(t, "non-function type", 0x00, 0x41,0x00, 0x11,0x1c,0x00, 0x0b);
    VBAD(t, "unknown type", 0x00, 0x41,0x00, 0x11,0x28,0x00, 0x0b);
    VOK(t, 0x00, 0x02,0x40, 0x0b, 0x0b);

    // struct.new and struct.new_default: packed fields take i32s
    VOK(t, 0x00, 0x41,0x01, 0x41,0x02, 0xd0,0x1c, 0x41,0x03,
           0xfb,0x00,0x1c, 0x1a, 0x0b);
    VTRACE(t, -1, WOP_I32CONST, WOP_I32CONST, WOP_REFNULL, WOP_I32CONST,
           WOP_STRUCTNEW, WOP_DROP, WOP_END, -2);
    VBAD(t, "type mismatch", 0x00, 0x41,0x01, 0x41,0x02, 0x41,0x03,
         0xfb,0x00,0x1c, 0x1a, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x41,0x01, 0x42,0x02, 0xd0,0x1c,
         0x41,0x03, 0xfb,0x00,0x1c, 0x1a, 0x0b);
    VBAD(t, "non-structure type 0", 0x00, 0xfb,0x00,0x00, 0x0b);
    VBAD(t, "non-structure type", 0x00, 0xfb,0x00,0x1d, 0x0b);
    VBAD(t, "unknown type", 0x00, 0xfb,0x00,0x28, 0x0b);
    VOK(t, 0x00, 0x00, 0xfb,0x00,0x1c, 0x1a, 0x0b);
    VTRACE(t, -1, WOP_UNREACHABLE, WOP_END, -2);
    VOK(t, 0x00, 0xfb,0x01,0x1c, 0x1a, 0xfb,0x01,0x20, 0x1a, 0x0b);
    VBAD(t, "field type is not defaultable", 0x00, 0xfb,0x01,0x21, 0x0b);
    t->functypes[1] = 39;                   // [] -> [(ref null $28)]
    VOK(t, 0x00, 0xfb,0x01,0x1c, 0x0b);
    VOK(t, 0x00, 0xd0,0x1c, 0xfb,0x02,0x1c,0x02, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0xfb,0x01,0x20, 0x0b);
    t->functypes[1] = 0;

    // struct.get(_s, _u), struct.set
    VOK(t, 0x00, 0xd0,0x1c, 0xfb,0x02,0x1c,0x00, 0x1a,
           0xd0,0x1c, 0xfb,0x04,0x1c,0x01, 0x1a,
           0xd0,0x1c, 0xfb,0x03,0x1c,0x03, 0x1a,
           0xd0,0x71, 0xfb,0x02,0x1c,0x00, 0x1a,
           0xd0,0x23, 0xfb,0x02,0x23,0x00, 0x1a, 0x0b);
    VBAD(t, "field is packed", 0x00, 0xd0,0x1c, 0xfb,0x02,0x1c,0x01, 0x1a,
         0x0b);
    VBAD(t, "field is unpacked", 0x00, 0xd0,0x1c, 0xfb,0x03,0x1c,0x00, 0x1a,
         0x0b);
    VBAD(t, "unknown field 4", 0x00, 0xd0,0x1c, 0xfb,0x02,0x1c,0x04, 0x1a,
         0x0b);
    VBAD(t, "unknown field", 0x00, 0xd0,0x1c, 0xfb,0x02,0x1c,0x0a, 0x1a,
         0x0b);
    VBAD(t, "type mismatch", 0x00, 0xd0,0x20, 0xfb,0x02,0x1c,0x00, 0x1a,
         0x0b);
    VBAD(t, "type mismatch", 0x00, 0xd0,0x6b, 0xfb,0x02,0x1c,0x00, 0x1a,
         0x0b);
    VOK(t, 0x00, 0xd0,0x1c, 0x41,0x07, 0xfb,0x05,0x1c,0x01, 0x0b);
    VBAD(t, "field is immutable", 0x00, 0xd0,0x1c, 0xd0,0x1c,
         0xfb,0x05,0x1c,0x02, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0xd0,0x1c, 0x42,0x07,
         0xfb,0x05,0x1c,0x00, 0x0b);
    VBAD(t, "unknown field 4", 0x00, 0xfb,0x05,0x1c,0x04, 0x0b);

    // array.new, _default, _fixed (at most SWASHM_MAXFIELDS operands)
    VOK(t, 0x00, 0x41,0x00, 0x41,0x05, 0xfb,0x06,0x1d, 0x1a,
           0x41,0x05, 0xfb,0x07,0x1d, 0x1a,
           0x41,0x01, 0x41,0x02, 0x41,0x03, 0xfb,0x08,0x1d,0x03, 0x1a,
           0xfb,0x08,0x1f,0x00, 0x1a,
           0xfb,0x01,0x1c, 0xfb,0x08,0x1f,0x01, 0x1a, 0x0b);
    VBAD(t, "array type is not defaultable", 0x00, 0x41,0x05,
         0xfb,0x07,0x22, 0x0b);
    VBAD(t, "non-array type", 0x00, 0x41,0x05, 0xfb,0x07,0x1c, 0x0b);
    VBAD(t, "non-array type 1", 0x00, 0x41,0x05, 0xfb,0x07,0x01, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x41,0x01, 0x41,0x02,
         0xfb,0x08,0x1d,0x03, 0x1a, 0x0b);
    // past SWASHM_MAXFIELDS: LIMIT only when the operands could all be
    // there (unit_vgclimits has the full stacks), else the type error
    VBAD(t, "type mismatch", 0x00, 0xfb,0x08,0x1d,0x91,0x4e, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x41,0x00, 0xfb,0x08,0x1d,0x91,0x4e,
         0x0b);
    VCASE(t, SWASHM_LIMIT, "too many array elements",
          0x00, 0x00, 0xfb,0x08,0x1d,0x91,0x4e, 0x0b);
    VCASE(t, SWASHM_LIMIT, "too many array elements",
          0x00, 0x00, 0x41,0x00, 0x41,0x00, 0xfb,0x08,0x1d,0x91,0x4e, 0x0b);
    VCASE(t, SWASHM_LIMIT, "too many array elements",       // u32 max
          0x00, 0x00, 0xfb,0x08,0x1d,0xff,0xff,0xff,0xff,0x0f, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x00, 0x41,0x00, 0x42,0x00,
         0xfb,0x08,0x1d,0x91,0x4e, 0x0b);
    VBAD(t, "non-array type", 0x00, 0xfb,0x08,0x1c,0x91,0x4e, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0xfb,0x08,0x1d,0x90,0x4e, 0x0b);
    VOK(t, 0x00, 0x00, 0xfb,0x08,0x1d,0x90,0x4e, 0x1a, 0x0b);

    // array.new_data, array.new_elem
    VOK(t, 0x00, 0x41,0x00, 0x41,0x04, 0xfb,0x09,0x1d,0x01, 0x1a,
           0x41,0x00, 0x41,0x04, 0xfb,0x0a,0x1f,0x02, 0x1a, 0x0b);
    VBAD(t, "unknown data segment 2", 0x00, 0xfb,0x09,0x1d,0x02, 0x0b);
    VBAD(t, "array type is not numeric or vector",
         0x00, 0xfb,0x09,0x1f,0x00, 0x0b);
    VBAD(t, "unknown elem segment 3", 0x00, 0xfb,0x0a,0x1f,0x03, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0xfb,0x0a,0x1d,0x00, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0xfb,0x0a,0x22,0x02, 0x0b);
    t->datacount = -1;
    VMAL(t, "data count section required", 0x00, 0xfb,0x09,0x28,0x00, 0x0b);
    VMAL(t, "data count section required", 0x00, 0xfb,0x12,0x1e,0x00, 0x0b);
    t->datacount = 2;

    // array.get(_s, _u), array.set, array.len
    VOK(t, 0x00, 0xd0,0x1d, 0x41,0x00, 0xfb,0x0b,0x1d, 0x1a,
           0xd0,0x1e, 0x41,0x00, 0xfb,0x0c,0x1e, 0x1a,
           0xd0,0x1e, 0x41,0x00, 0xfb,0x0d,0x1e, 0x1a,
           0xd0,0x1d, 0x41,0x00, 0x41,0x01, 0xfb,0x0e,0x1d,
           0xd0,0x1d, 0xfb,0x0f, 0x1a,
           0xd0,0x6a, 0xfb,0x0f, 0x1a, 0x0b);
    VBAD(t, "array is packed", 0x00, 0xd0,0x1e, 0x41,0x00, 0xfb,0x0b,0x1e,
         0x1a, 0x0b);
    VBAD(t, "array is unpacked", 0x00, 0xd0,0x1d, 0x41,0x00,
         0xfb,0x0c,0x1d, 0x1a, 0x0b);
    VBAD(t, "array is immutable", 0x00, 0xfb,0x0e,0x1e, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0xd0,0x1c, 0xfb,0x0f, 0x1a, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0xd0,0x1d, 0x42,0x00, 0xfb,0x0b,0x1d,
         0x1a, 0x0b);

    // array.fill, array.copy, array.init_data, array.init_elem
    VOK(t, 0x00, 0xd0,0x1d, 0x41,0x00, 0x41,0x07, 0x41,0x03, 0xfb,0x10,0x1d,
           0xd0,0x1d, 0x41,0x00, 0xd0,0x1d, 0x41,0x00, 0x41,0x03,
           0xfb,0x11,0x1d,0x1d,
           0xd0,0x24, 0x41,0x00, 0xd0,0x1e, 0x41,0x00, 0x41,0x03,
           0xfb,0x11,0x24,0x1e,
           0xd0,0x1d, 0x41,0x00, 0x41,0x00, 0x41,0x03, 0xfb,0x12,0x1d,0x00,
           0xd0,0x1f, 0x41,0x00, 0x41,0x00, 0x41,0x03, 0xfb,0x13,0x1f,0x02,
           0x0b);
    VBAD(t, "array is immutable", 0x00, 0xfb,0x10,0x1e, 0x0b);
    VBAD(t, "array is immutable", 0x00, 0xfb,0x11,0x1e,0x24, 0x0b);
    VBAD(t, "array types do not match", 0x00, 0xfb,0x11,0x24,0x1d, 0x0b);
    VBAD(t, "array types do not match", 0x00, 0xfb,0x11,0x1d,0x24, 0x0b);
    VBAD(t, "non-array type", 0x00, 0xfb,0x11,0x1e,0x1c, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0xd0,0x1d, 0x41,0x00, 0xd0,0x24,
         0x41,0x00, 0x41,0x03, 0xfb,0x11,0x1d,0x1d, 0x0b);
    VBAD(t, "array is immutable", 0x00, 0xfb,0x12,0x1e,0x09, 0x0b);
    VBAD(t, "unknown data segment 9", 0x00, 0xfb,0x12,0x1d,0x09, 0x0b);
    VBAD(t, "array type is not numeric or vector",
         0x00, 0xfb,0x12,0x1f,0x00, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0xfb,0x13,0x1d,0x02, 0x0b);
    VBAD(t, "unknown elem segment 3", 0x00, 0xfb,0x13,0x1f,0x03, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0xd0,0x1d, 0x41,0x00, 0x42,0x07,
         0x41,0x03, 0xfb,0x10,0x1d, 0x0b);

    // i31, ref.eq
    VOK(t, 0x00, 0x41,0x05, 0xfb,0x1c, 0xfb,0x1d, 0x1a,
           0xd0,0x6c, 0xfb,0x1e, 0x1a,
           0xd0,0x6d, 0xd0,0x1c, 0xd3, 0x1a, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0xd0,0x6e, 0xfb,0x1d, 0x1a, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x42,0x05, 0xfb,0x1c, 0x1a, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0xd0,0x6e, 0xd0,0x6d, 0xd3, 0x1a, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0xd0,0x70, 0xd0,0x6d, 0xd3, 0x1a, 0x0b);

    // any.convert_extern, extern.convert_any: nullability kept
    t->functypes[1] = 37;                   // [] -> [anyref]
    VOK(t, 0x00, 0xd0,0x6f, 0xfb,0x1a, 0x0b);
    VOK(t, 0x00, 0x41,0x01, 0xfb,0x1c, 0xfb,0x1b, 0xfb,0x1a, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0xd0,0x6e, 0xfb,0x1a, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x41,0x00, 0xfb,0x1a, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0xd0,0x6e, 0xfb,0x1b, 0x0b);
    t->functypes[1] = 38;                   // [] -> [(ref any)]
    VBAD(t, "type mismatch", 0x00, 0xd0,0x6f, 0xfb,0x1a, 0x0b);
    VOK(t, 0x00, 0x41,0x01, 0xfb,0x1c, 0xfb,0x1b, 0xfb,0x1a, 0x0b);
    VOK(t, 0x00, 0x00, 0xfb,0x1a, 0x0b);    // the missing operand non-null
    t->functypes[1] = 0;

    // ref.test, ref.cast: any operand of the target's hierarchy
    VOK(t, 0x00, 0xd0,0x6e, 0xfb,0x14,0x6c, 0x1a,
           0xd0,0x6e, 0xfb,0x15,0x1c, 0x1a,
           0xd0,0x70, 0xfb,0x14,0x01, 0x1a,
           0xd0,0x69, 0xfb,0x14,0x74, 0x1a,
           0xd0,0x6f, 0xfb,0x15,0x72, 0x1a, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0xd0,0x6e, 0xfb,0x14,0x70, 0x1a, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0xd0,0x70, 0xfb,0x14,0x1c, 0x1a, 0x0b);
    VBAD(t, "unknown type", 0x00, 0xd0,0x6e, 0xfb,0x14,0x3f, 0x1a, 0x0b);
    VMAL(t, "malformed heap type", 0x00, 0xd0,0x6e, 0xfb,0x14,0x7f, 0x1a,
         0x0b);
    t->functypes[1] = 39;                   // [] -> [(ref null $28)]
    VOK(t, 0x00, 0xd0,0x6e, 0xfb,0x17,0x1c, 0x0b);
    VOK(t, 0x00, 0xd0,0x6e, 0xfb,0x16,0x1c, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0xd0,0x6e, 0xfb,0x17,0x20, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0xd0,0x6e, 0xfb,0x17,0x6b, 0x0b);
    VOK(t, 0x00, 0x00, 0xfb,0x17,0x1c, 0x0b);
    t->functypes[1] = 38;                   // [] -> [(ref any)]
    VOK(t, 0x00, 0xd0,0x6e, 0xfb,0x16,0x6e, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0xd0,0x6e, 0xfb,0x17,0x6e, 0x0b);
    t->functypes[1] = 0;

    // br_on_cast: the label takes rt2, the fall-through rt1 minus rt2;
    // local 0 (ref any)
    VOK(t, 0x01, 0x01,0x64,0x6e, 0x02,0x6b, 0xd0,0x6e,
           0xfb,0x18,0x03,0x00,0x6e,0x6b, 0x21,0x00, 0xd0,0x6b, 0x0b, 0x1a,
           0x0b);
    VTRACE(t, -1, WOP_BLOCK, WOP_REFNULL, WOP_BRONCAST, WOP_LOCALSET,
           WOP_REFNULL, WOP_END, WOP_DROP, WOP_END, -2);
    VBAD(t, "type mismatch", 0x01, 0x01,0x64,0x6e, 0x02,0x6b, 0xd0,0x6e,
         0xfb,0x18,0x01,0x00,0x6e,0x6b, 0x21,0x00, 0xd0,0x6b, 0x0b, 0x1a,
         0x0b);
    VMAL(t, "malformed br_on_cast flags", 0x00, 0x02,0x6b, 0xd0,0x6e,
         0xfb,0x18,0x04,0x00,0x6e,0x6b, 0x1a, 0xd0,0x6b, 0x0b, 0x1a, 0x0b);
    VBAD(t, "type mismatch on cast", 0x00, 0x02,0x6b, 0xd0,0x6e,
         0xfb,0x18,0x03,0x00,0x6e,0x70, 0x1a, 0xd0,0x6b, 0x0b, 0x1a, 0x0b);
    VBAD(t, "type mismatch on cast", 0x00, 0x02,0x6b, 0xd0,0x6e,
         0xfb,0x18,0x02,0x00,0x6e,0x6b, 0x1a, 0xd0,0x6b, 0x0b, 0x1a, 0x0b);
    VBAD(t, "type mismatch on cast", 0x00, 0xd0,0x6e,
         0xfb,0x18,0x03,0x05,0x6e,0x70, 0x0b);
    VBAD(t, "unknown type", 0x00, 0xd0,0x6e, 0xfb,0x18,0x03,0x05,0x6e,0x3f,
         0x0b);
    VBAD(t, "unknown label 5", 0x00, 0xd0,0x6e,
         0xfb,0x18,0x03,0x05,0x6e,0x6b, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x02,0x40, 0xd0,0x6e,
         0xfb,0x18,0x03,0x00,0x6e,0x6b, 0x1a, 0x0b, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x02,0x6c, 0xd0,0x6e,
         0xfb,0x18,0x03,0x00,0x6e,0x6b, 0x1a, 0xd0,0x6c, 0x0b, 0x1a, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x02,0x6b, 0xd0,0x70,
         0xfb,0x18,0x03,0x00,0x6e,0x6b, 0x1a, 0xd0,0x6b, 0x0b, 0x1a, 0x0b);
    VOK(t, 0x00, 0x02,0x6b, 0x00, 0xfb,0x18,0x03,0x00,0x6e,0x6b, 0x1a,
           0xd0,0x6b, 0x0b, 0x1a, 0x0b);
    // values below the reference: block (type 21) [] -> [i32 (ref $1)]
    VOK(t, 0x00, 0x02,0x15, 0x41,0x01, 0xd0,0x70,
           0xfb,0x18,0x01,0x00,0x70,0x01, 0x1a, 0x1a, 0x00, 0x0b, 0x1a, 0x1a,
           0x0b);
    VBAD(t, "type mismatch", 0x00, 0x02,0x15, 0x42,0x01, 0xd0,0x70,
         0xfb,0x18,0x01,0x00,0x70,0x01, 0x1a, 0x1a, 0x00, 0x0b, 0x1a, 0x1a,
         0x0b);

    // br_on_cast_fail: the label takes rt1 minus rt2, the fall-through
    // rt2; local 0 (ref struct)
    VOK(t, 0x01, 0x01,0x64,0x6b, 0x02,0x6e, 0xd0,0x6e,
           0xfb,0x19,0x01,0x00,0x6e,0x6b, 0x21,0x00, 0xd0,0x6e, 0x0b, 0x1a,
           0x0b);
    VBAD(t, "type mismatch", 0x01, 0x01,0x64,0x6b, 0x02,0x6e, 0xd0,0x6e,
         0xfb,0x19,0x03,0x00,0x6e,0x6b, 0x21,0x00, 0xd0,0x6e, 0x0b, 0x1a,
         0x0b);
    VBAD(t, "type mismatch", 0x00, 0x02,0x64,0x6e, 0xd0,0x6e,
         0xfb,0x19,0x01,0x00,0x6e,0x6b, 0x1a, 0x00, 0x0b, 0x1a, 0x0b);
    VOK(t, 0x00, 0x02,0x64,0x6e, 0xd0,0x6e,
           0xfb,0x19,0x03,0x00,0x6e,0x6b, 0x1a, 0x00, 0x0b, 0x1a, 0x0b);

    // Their scratch slot is a frame slot past the operands, taken or not:
    // with the operands' top at 65,534 (32,766 v128 locals, 1 i32, the
    // reference) it fits, at 65,535 it doesn't, after unreachable too
    for (i32 op = 0x18; op <= 0x19; op++) {
        for (i32 dead = 0; dead < 2; dead++) {
            u8 skip = dead ? 0x00 : 0x01;       // unreachable or nop
            u8 to   = op==0x18 ? 0x6b : 0x6e;   // the label's type
            VOK(t, 0x02, 0xfe,0xff,0x01,0x7b, 0x01,0x7f, 0x02,to, skip,
                   0xd0,0x6e, 0xfb,(u8)op,0x03,0x00,0x6e,0x6b, 0x1a,
                   0xd0,to, 0x0b, 0x1a, 0x0b);
            VCASE(t, SWASHM_LIMIT, "function frame too large",
                  0x02, 0xfe,0xff,0x01,0x7b, 0x02,0x7f, 0x02,to, skip,
                  0xd0,0x6e, 0xfb,(u8)op,0x03,0x00,0x6e,0x6b, 0x1a,
                  0xd0,to, 0x0b, 0x1a, 0x0b);
            expect(t->ld.err.offset == 12);
        }
    }
    unit_vrefsinit(t);
}

// A GC module through swashm_load: type 0 (array (mut i32)), type 1
// (struct) of nfields i32s, type 2 ()->(); then either a function of
// type 2 whose body pushes nvals i32s, array.new_fixed $0 count, drops
// it and ends (nglobals 0), or nglobals globals (ref $1) initialized by
// struct.new_default $1, or one global (ref $0) of nvals i32s and
// array.new_fixed $0 count (nglobals -1). Built in unitbuf.
static swashm_Load unit_vgcmod(i32 nfields, i32 nglobals, i32 nvals,
                               u32 count)
{
    UnitMod b = {unitbuf, 0, countof(unitbuf), 0};
    for (i32 i = 0; i < 8; i++) {
        umbyte(&b, (u8)WASMHDR[i]);
    }
    umbegin(&b, 1);
    umu32(&b, 3);
    umbyte(&b, 0x5e);
    umbyte(&b, 0x7f);
    umbyte(&b, 0x01);
    umbyte(&b, 0x5f);
    umu32(&b, (u32)nfields);
    for (i32 i = 0; i < nfields; i++) {
        umbyte(&b, 0x7f);
        umbyte(&b, 0x00);
    }
    umbyte(&b, 0x60);
    umbyte(&b, 0x00);
    umbyte(&b, 0x00);
    umend(&b);

    if (nglobals > 0) {
        umvec(&b, 6, nglobals, "\x64\x01\x00\xfb\x01\x01\x0b", 7);
    } else if (nglobals < 0) {
        umbegin(&b, 6);
        umu32(&b, 1);
        umbyte(&b, 0x64);
        umbyte(&b, 0x00);
        umbyte(&b, 0x00);
        for (i32 i = 0; i < nvals; i++) {
            umbyte(&b, 0x41);
            umbyte(&b, 0x00);
        }
        umbyte(&b, 0xfb);
        umbyte(&b, 0x08);
        umbyte(&b, 0x00);
        umu32(&b, count);
        umbyte(&b, 0x0b);
        umend(&b);
    } else {
        umvec(&b, 3, 1, "\x02", 1);
        umbegin(&b, 10);
        umu32(&b, 1);
        iz at = b.len;
        b.len += 5;
        umbyte(&b, 0x00);
        for (i32 i = 0; i < nvals; i++) {
            umbyte(&b, 0x41);
            umbyte(&b, 0x00);
        }
        umbyte(&b, 0xfb);
        umbyte(&b, 0x08);
        umbyte(&b, 0x00);
        umu32(&b, count);
        umbyte(&b, 0x1a);
        umbyte(&b, 0x0b);
        umsize(&b, at, (u32)(b.len - at - 5));
        umend(&b);
    }
    expect(b.len < b.cap);
    return unitload((char *)b.buf, b.len, SWASHM_F_V3|SWASHM_F_GC);
}

// The GC constant forms' limits, through swashm_load: struct.new_default
// costs its fields in a constant expression as in a body (§5.5), and
// array.new_fixed past SWASHM_MAXFIELDS has one verdict in both.
static void unit_vgclimits()
{
    // 50 globals of a 10,000-field struct.new_default: 500k units
    OK(unit_vgcmod(10000, 50, 0, 0));
    swashm_TestWork w = swashm_testwork();
    expect(w.used>=50*10000 && w.used<=w.budget);
    // 200 cost 2M units, past 16 x ~21 kB + 2^20
    LIM(unit_vgcmod(10000, 200, 0, 0), "module too complex");
    w = swashm_testwork();
    expect(w.used > w.budget);

    OK(unit_vgcmod(1, -1, 10000, 10000));
    LIM(unit_vgcmod(1, -1, 10001, 10001), "too many array elements");
    LIM(unit_vgcmod(1, -1, 10002, 10001), "too many array elements");
    INV(unit_vgcmod(1, -1, 10000, 10001), "type mismatch");
    INV(unit_vgcmod(1, -1, 2, 0xffffffff), "type mismatch");
    OK(unit_vgcmod(1, 0, 10000, 10000));
    LIM(unit_vgcmod(1, 0, 10001, 10001), "too many array elements");
    LIM(unit_vgcmod(1, 0, 10002, 10001), "too many array elements");
    INV(unit_vgcmod(1, 0, 10000, 10001), "type mismatch");
    INV(unit_vgcmod(1, 0, 2, 0xffffffff), "type mismatch");
}

static b32 unit_vctis(char const *got, char const *want)
{
    return got && streq(cstr(got), cstr(want));
}

// consttype: a GC module's constant instructions typed one at a time,
// as module.cpp's walker calls it.
static void unit_vconstgc(VT *t)
{
    unit_vgcinit(t);
    swashm_Module *m = &t->m;
    ValType        s[8];
    i32            n = 0;

    // struct.new $28 of i32, i32, (ref null $28), i32
    expect(!consttype(m, WOP_I32CONST, 0, 0, s, &n, 8));
    expect(!consttype(m, WOP_I32CONST, 0, 0, s, &n, 8));
    expect(!consttype(m, WOP_REFNULL, vtref(28, 1), 0, s, &n, 8));
    expect(!consttype(m, WOP_I32CONST, 0, 0, s, &n, 8));
    expect(!consttype(m, WOP_STRUCTNEW, 28, 0, s, &n, 8));
    expect(n==1 && s[0]==vtref(28, 0));
    // array.new_fixed $31 of (ref $28) and (ref null $28)
    expect(!consttype(m, WOP_REFNULL, vtref(28, 1), 0, s, &n, 8));
    expect(!consttype(m, WOP_ARRAYNEWFIXED, 31, 2, s, &n, 8));
    expect(n==1 && s[0]==vtref(31, 0));
    expect(unit_vctis(consttype(m, WOP_ARRAYNEWFIXED, 31, 2, s, &n, 8),
                 "type mismatch"));
    n = 0;
    expect(!consttype(m, WOP_ARRAYNEWFIXED, 29, 0, s, &n, 8));
    expect(n==1 && s[0]==vtref(29, 0));

    // array.new, array.new_default, struct.new_default
    n = 0;
    expect(!consttype(m, WOP_I32CONST, 0, 0, s, &n, 8));
    expect(unit_vctis(consttype(m, WOP_ARRAYNEW, 29, 0, s, &n, 8),
                 "type mismatch"));
    expect(!consttype(m, WOP_I32CONST, 0, 0, s, &n, 8));
    expect(!consttype(m, WOP_ARRAYNEW, 29, 0, s, &n, 8));
    expect(n==1 && s[0]==vtref(29, 0));
    expect(unit_vctis(consttype(m, WOP_ARRAYNEW, 29, 0, s, &n, 8),
                 "type mismatch"));
    n = 0;
    expect(!consttype(m, WOP_I64CONST, 0, 0, s, &n, 8));
    expect(unit_vctis(consttype(m, WOP_ARRAYNEWDEFAULT, 29, 0, s, &n, 8),
                 "type mismatch"));
    expect(unit_vctis(consttype(m, WOP_ARRAYNEWDEFAULT, 34, 0, s, &n, 8),
                 "array type is not defaultable"));
    expect(unit_vctis(consttype(m, WOP_STRUCTNEWDEFAULT, 33, 0, s, &n, 8),
                 "field type is not defaultable"));
    n = 0;
    expect(!consttype(m, WOP_STRUCTNEWDEFAULT, 28, 0, s, &n, 8));
    expect(n==1 && s[0]==vtref(28, 0));

    // Type indexes
    expect(unit_vctis(consttype(m, WOP_STRUCTNEW, 29, 0, s, &n, 8),
                 "non-structure type"));
    expect(unit_vctis(consttype(m, WOP_STRUCTNEW, 0, 0, s, &n, 8),
                 "non-structure type 0"));
    expect(unit_vctis(consttype(m, WOP_ARRAYNEW, 28, 0, s, &n, 8),
                 "non-array type"));
    expect(unit_vctis(consttype(m, WOP_ARRAYNEW, 40, 0, s, &n, 8),
                 "unknown type"));
    expect(unit_vctis(consttype(m, WOP_REFNULL, vtref(50, 1), 0, s, &n,
                                8), "unknown type"));

    // i31 and the conversions, which keep nullability
    n = 0;
    expect(unit_vctis(consttype(m, WOP_REFI31, 0, 0, s, &n, 8),
                 "type mismatch"));
    expect(!consttype(m, WOP_I32CONST, 0, 0, s, &n, 8));
    expect(!consttype(m, WOP_REFI31, 0, 0, s, &n, 8));
    expect(n==1 && s[0]==HT_I31);
    expect(!consttype(m, WOP_EXTERNCONVERTANY, 0, 0, s, &n, 8));
    expect(n==1 && s[0]==HT_EXTERN);
    expect(!consttype(m, WOP_ANYCONVERTEXTERN, 0, 0, s, &n, 8));
    expect(n==1 && s[0]==HT_ANY);
    expect(unit_vctis(consttype(m, WOP_ANYCONVERTEXTERN, 0, 0, s, &n, 8),
                 "type mismatch"));
    expect(!consttype(m, WOP_REFNULL, VT_EXTERNREF, 0, s, &n, 8));
    expect(!consttype(m, WOP_ANYCONVERTEXTERN, 0, 0, s, &n, 8));
    expect(n==2 && s[1]==(HT_ANY | VT_NULLABLE));
    expect(!consttype(m, WOP_I32CONST, 0, 0, s, &n, 8));
    expect(unit_vctis(consttype(m, WOP_EXTERNCONVERTANY, 0, 0, s, &n, 8),
                 "type mismatch"));

    // 2.0's and 3.0's forms
    n = 0;
    expect(!consttype(m, WOP_GLOBALGET, 0, 0, s, &n, 8));
    expect(!consttype(m, WOP_I32CONST, 0, 0, s, &n, 8));
    expect(!consttype(m, WOP_I32ADD, 0, 0, s, &n, 8));
    expect(n==1 && s[0]==VT_I32);
    expect(unit_vctis(consttype(m, WOP_I64MUL, 0, 0, s, &n, 8),
                 "type mismatch"));
    expect(!consttype(m, WOP_REFFUNC, 2, 0, s, &n, 8));
    expect(n==2 && s[1]==vtref(1, 0));
    expect(unit_vctis(consttype(m, WOP_REFFUNC, 9, 0, s, &n, 8),
                 "unknown function 9"));
    expect(unit_vctis(consttype(m, WOP_GLOBALGET, 4, 0, s, &n, 8),
                 "unknown global 4"));
    expect(unit_vctis(consttype(m, WOP_LOCALGET, 0, 0, s, &n, 8),
                 "constant expression required"));
    expect(n == 2);
    unit_vinit(t);
}

static void unit_valid()
{
    static VT fixture;
    VT *t = &fixture;
    unit_vinit(t);

    if (!unit_vreader()) {
        // M0's stub reader: the body fails at its first read, and the
        // validator gives back its scratch
        VCASE(t, SWASHM_LIMIT, "not implemented", 0x00, 0x0b);
        return;
    }
    unit_vclasses(t);
    unit_vcontrol(t);
    unit_vdecode(t);
    unit_vorder(t);
    unit_vwork(t);
    unit_vlocalscharge();
    unit_vframe(t);
    unit_vinit(t);
    unit_vhooks(t);
    unit_vtail(t);
    unit_vslots(t);
    unit_voom(t);
    unit_vextconst();
    unit_vmem64(t);
    unit_vmem64mod();
    unit_vfuncrefs(t);
    if (unit_vreaders()) {
        unit_vtyped(t);
        unit_vexn(t);
        unit_vgc(t);
        unit_vconstgc(t);
        unit_vgclimits();
    }
    unit_vinit(t);
}
