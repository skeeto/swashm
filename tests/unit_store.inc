// unit_store.inc: unit tests for store.cpp, instance.cpp and api.cpp:
// stores and execs, growth, abandoned blocks, the hook contract,
// reference checks, instantiation, the linker, calls and stops (§9.3)
//
// Included by unit.cpp, which provides expect and has included the whole
// unity build. The modules come from wat2wasm with the 2.0 flags. Code
// can't run before the translator and the linker exist (M2 xlat and
// verify), so the call tests overwrite the start of a function's IR with
// linked EXIT or TRAP cells (storepatch): that exercises invoke, stops,
// resume, nesting and the start function on run()'s M0 handlers alone.
// Owner: M2 embed; M7 memh adds the i64 memories, tables and offsets;
// M9 embed the concrete reference types, subtyped imports and cvword;
// M10 embed the exception boundary (unit_storem10); M11 embed the GC
// boundary (unit_storem11).
//
// This is free and unencumbered software released into the public domain.

static u8 wimports[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x06, 0x01, 0x60,
    0x01, 0x7f, 0x01, 0x7f, 0x02, 0x30, 0x05, 0x03, 0x65, 0x6e, 0x76, 0x01,
    0x66, 0x00, 0x00, 0x03, 0x65, 0x6e, 0x76, 0x01, 0x74, 0x01, 0x70, 0x00,
    0x02, 0x03, 0x65, 0x6e, 0x76, 0x01, 0x6d, 0x02, 0x01, 0x01, 0x02, 0x03,
    0x65, 0x6e, 0x76, 0x01, 0x67, 0x03, 0x7f, 0x00, 0x03, 0x65, 0x6e, 0x76,
    0x02, 0x6d, 0x67, 0x03, 0x7e, 0x01, 0x03, 0x02, 0x01, 0x00, 0x07, 0x19,
    0x05, 0x05, 0x63, 0x61, 0x6c, 0x6c, 0x66, 0x00, 0x01, 0x01, 0x66, 0x00,
    0x00, 0x01, 0x74, 0x01, 0x00, 0x01, 0x6d, 0x02, 0x00, 0x01, 0x67, 0x03,
    0x00, 0x0a, 0x08, 0x01, 0x06, 0x00, 0x20, 0x00, 0x10, 0x00, 0x0b,
};

static u8 wglobals[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x05, 0x01, 0x60,
    0x00, 0x01, 0x7f, 0x02, 0x0a, 0x01, 0x03, 0x65, 0x6e, 0x76, 0x01, 0x67,
    0x03, 0x7f, 0x00, 0x03, 0x02, 0x01, 0x00, 0x06, 0x43, 0x08, 0x7f, 0x00,
    0x41, 0x2a, 0x0b, 0x7e, 0x01, 0x42, 0x7f, 0x0b, 0x7d, 0x00, 0x43, 0x00,
    0x00, 0xc0, 0x3f, 0x0b, 0x7c, 0x00, 0x44, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x02, 0xc0, 0x0b, 0x70, 0x00, 0xd2, 0x00, 0x0b, 0x6f, 0x01, 0xd0,
    0x6f, 0x0b, 0x7f, 0x00, 0x23, 0x00, 0x0b, 0x7b, 0x00, 0xfd, 0x0c, 0x01,
    0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x04,
    0x00, 0x00, 0x00, 0x0b, 0x07, 0x39, 0x09, 0x03, 0x69, 0x33, 0x32, 0x03,
    0x01, 0x03, 0x69, 0x36, 0x34, 0x03, 0x02, 0x03, 0x66, 0x33, 0x32, 0x03,
    0x03, 0x03, 0x66, 0x36, 0x34, 0x03, 0x04, 0x04, 0x66, 0x72, 0x65, 0x66,
    0x03, 0x05, 0x04, 0x65, 0x72, 0x65, 0x66, 0x03, 0x06, 0x04, 0x63, 0x6f,
    0x70, 0x79, 0x03, 0x07, 0x04, 0x76, 0x31, 0x32, 0x38, 0x03, 0x08, 0x01,
    0x68, 0x00, 0x00, 0x0a, 0x06, 0x01, 0x04, 0x00, 0x41, 0x07, 0x0b,
};

static u8 wsegments[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x05, 0x01, 0x60,
    0x00, 0x01, 0x7f, 0x03, 0x03, 0x02, 0x00, 0x00, 0x04, 0x04, 0x01, 0x70,
    0x00, 0x04, 0x05, 0x03, 0x01, 0x00, 0x01, 0x07, 0x11, 0x04, 0x01, 0x74,
    0x01, 0x00, 0x01, 0x6d, 0x02, 0x00, 0x01, 0x61, 0x00, 0x00, 0x01, 0x62,
    0x00, 0x01, 0x09, 0x10, 0x03, 0x00, 0x41, 0x01, 0x0b, 0x02, 0x00, 0x01,
    0x01, 0x00, 0x01, 0x00, 0x03, 0x00, 0x01, 0x01, 0x0a, 0x0b, 0x02, 0x04,
    0x00, 0x41, 0x01, 0x0b, 0x04, 0x00, 0x41, 0x02, 0x0b, 0x0b, 0x14, 0x02,
    0x00, 0x41, 0x08, 0x0b, 0x05, 0x68, 0x65, 0x6c, 0x6c, 0x6f, 0x01, 0x07,
    0x70, 0x61, 0x73, 0x73, 0x69, 0x76, 0x65,
};

static u8 welemoob[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x04, 0x01, 0x60,
    0x00, 0x00, 0x02, 0x14, 0x02, 0x03, 0x65, 0x6e, 0x76, 0x01, 0x74, 0x01,
    0x70, 0x00, 0x03, 0x03, 0x65, 0x6e, 0x76, 0x01, 0x6d, 0x02, 0x00, 0x01,
    0x03, 0x02, 0x01, 0x00, 0x07, 0x05, 0x01, 0x01, 0x66, 0x00, 0x00, 0x09,
    0x0e, 0x02, 0x00, 0x41, 0x00, 0x0b, 0x01, 0x00, 0x00, 0x41, 0x02, 0x0b,
    0x02, 0x00, 0x00, 0x0a, 0x04, 0x01, 0x02, 0x00, 0x0b, 0x0b, 0x07, 0x01,
    0x00, 0x41, 0x00, 0x0b, 0x01, 0x78,
};

static u8 wdataoob[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x02, 0x0a, 0x01, 0x03,
    0x65, 0x6e, 0x76, 0x01, 0x6d, 0x02, 0x00, 0x01, 0x0b, 0x12, 0x02, 0x00,
    0x41, 0x00, 0x0b, 0x02, 0x61, 0x62, 0x00, 0x41, 0xff, 0xff, 0x03, 0x0b,
    0x03, 0x78, 0x79, 0x7a,
};

static u8 wadd[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x0f, 0x03, 0x60,
    0x02, 0x7f, 0x7f, 0x01, 0x7f, 0x60, 0x01, 0x7f, 0x01, 0x7f, 0x60, 0x00,
    0x00, 0x03, 0x07, 0x06, 0x00, 0x01, 0x02, 0x02, 0x02, 0x01, 0x05, 0x03,
    0x01, 0x00, 0x01, 0x07, 0x2c, 0x07, 0x03, 0x61, 0x64, 0x64, 0x00, 0x00,
    0x03, 0x66, 0x69, 0x62, 0x00, 0x01, 0x04, 0x6c, 0x6f, 0x6f, 0x70, 0x00,
    0x02, 0x04, 0x74, 0x72, 0x61, 0x70, 0x00, 0x03, 0x03, 0x72, 0x65, 0x63,
    0x00, 0x04, 0x01, 0x6d, 0x02, 0x00, 0x04, 0x67, 0x72, 0x6f, 0x77, 0x00,
    0x05, 0x0a, 0x3e, 0x06, 0x07, 0x00, 0x20, 0x00, 0x20, 0x01, 0x6a, 0x0b,
    0x1c, 0x00, 0x20, 0x00, 0x41, 0x02, 0x49, 0x04, 0x7f, 0x20, 0x00, 0x05,
    0x20, 0x00, 0x41, 0x01, 0x6b, 0x10, 0x01, 0x20, 0x00, 0x41, 0x02, 0x6b,
    0x10, 0x01, 0x6a, 0x0b, 0x0b, 0x07, 0x00, 0x03, 0x40, 0x0c, 0x00, 0x0b,
    0x0b, 0x03, 0x00, 0x00, 0x0b, 0x04, 0x00, 0x10, 0x04, 0x0b, 0x06, 0x00,
    0x20, 0x00, 0x40, 0x00, 0x0b,
};

static u8 wstart[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x04, 0x01, 0x60,
    0x00, 0x00, 0x03, 0x02, 0x01, 0x00, 0x05, 0x03, 0x01, 0x00, 0x01, 0x07,
    0x05, 0x01, 0x01, 0x6d, 0x02, 0x00, 0x08, 0x01, 0x00, 0x0a, 0x0c, 0x01,
    0x0a, 0x00, 0x41, 0x03, 0x41, 0xe3, 0x00, 0x3a, 0x00, 0x00, 0x0b,
};

static u8 whoststart[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x04, 0x01, 0x60,
    0x00, 0x00, 0x02, 0x09, 0x01, 0x03, 0x65, 0x6e, 0x76, 0x01, 0x68, 0x00,
    0x00, 0x05, 0x03, 0x01, 0x00, 0x01, 0x07, 0x05, 0x01, 0x01, 0x6d, 0x02,
    0x00, 0x08, 0x01, 0x00,
};

static u8 whost[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x0d, 0x03, 0x60,
    0x01, 0x7f, 0x01, 0x7f, 0x60, 0x00, 0x00, 0x60, 0x00, 0x01, 0x7f, 0x02,
    0x11, 0x02, 0x03, 0x65, 0x6e, 0x76, 0x01, 0x68, 0x00, 0x00, 0x03, 0x65,
    0x6e, 0x76, 0x01, 0x79, 0x00, 0x01, 0x03, 0x04, 0x03, 0x00, 0x02, 0x01,
    0x05, 0x03, 0x01, 0x00, 0x01, 0x07, 0x1c, 0x04, 0x01, 0x6d, 0x02, 0x00,
    0x05, 0x63, 0x61, 0x6c, 0x6c, 0x68, 0x00, 0x02, 0x05, 0x63, 0x61, 0x6c,
    0x6c, 0x79, 0x00, 0x03, 0x04, 0x74, 0x72, 0x61, 0x70, 0x00, 0x04, 0x0a,
    0x13, 0x03, 0x06, 0x00, 0x20, 0x00, 0x10, 0x00, 0x0b, 0x06, 0x00, 0x10,
    0x01, 0x41, 0x05, 0x0b, 0x03, 0x00, 0x00, 0x0b,
};

static u8 wlimits[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x04, 0x04, 0x01, 0x70,
    0x00, 0x05, 0x05, 0x03, 0x01, 0x00, 0x02,
};

static u8 wreexport[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x07, 0x01, 0x60,
    0x02, 0x7f, 0x7f, 0x01, 0x7f, 0x02, 0x10, 0x02, 0x01, 0x61, 0x03, 0x61,
    0x64, 0x64, 0x00, 0x00, 0x01, 0x61, 0x01, 0x6d, 0x02, 0x00, 0x01, 0x07,
    0x08, 0x01, 0x04, 0x61, 0x64, 0x64, 0x32, 0x00, 0x00,
};



// Extended constants (§11.2): an imported global env.g, then own globals
// (g + 1) * 3, 0 - 1 as i64, and the first minus 5; a table initialized
// with ref.func 0; a data segment at the last global plus 2.
static u8 wextconst[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x04, 0x01, 0x60,
    0x00, 0x00, 0x02, 0x0a, 0x01, 0x03, 0x65, 0x6e, 0x76, 0x01, 0x67, 0x03,
    0x7f, 0x00, 0x03, 0x02, 0x01, 0x00, 0x04, 0x09, 0x01, 0x40, 0x00, 0x70,
    0x00, 0x02, 0xd2, 0x00, 0x0b, 0x05, 0x03, 0x01, 0x00, 0x01, 0x06, 0x1c,
    0x03, 0x7f, 0x00, 0x23, 0x00, 0x41, 0x01, 0x6a, 0x41, 0x03, 0x6c, 0x0b,
    0x7e, 0x00, 0x42, 0x00, 0x42, 0x01, 0x7d, 0x0b, 0x7f, 0x00, 0x23, 0x01,
    0x41, 0x05, 0x6b, 0x0b, 0x0a, 0x04, 0x01, 0x02, 0x00, 0x0b, 0x0b, 0x0a,
    0x01, 0x00, 0x23, 0x03, 0x41, 0x02, 0x6a, 0x0b, 0x01, 0xaa,
};

// Regions and modules for the tests: regions from one static pool,
// modules loaded into one perm. The pool is never reused: M8's and M9's
// tests together take 65 MiB of it in a Debug build (M9 merge of
// master), so it has room to grow.

static byte  unit_storepool[100<<20];
static iz    unit_storeused;
static byte  unit_storeperm[2<<20];
static Arena unit_storepermarena;

static swashm_Arena storeregion(iz len)
{
    if (len > countof(unit_storepool) - unit_storeused) {
        __builtin_trap();
    }
    swashm_Arena r = {};
    r.beg = (char *)unit_storepool + unit_storeused;
    r.end = r.beg + len;
    unit_storeused += len;
    return r;
}

// Load with features f, 0 for everything implemented (GC included).
static swashm_Module *storeloadf(u8 *wasm, iz len, u32 f, u32 flags = 0)
{
    if (!unit_storepermarena.beg) {
        unit_storepermarena.beg = unit_storeperm;
        unit_storepermarena.end = unit_storeperm + countof(unit_storeperm);
    }
    swashm_LoadConfig conf = {};
    conf.features = f;
    conf.flags    = flags;
    swashm_Arena p  = {unit_storepermarena.beg, unit_storepermarena.end};
    swashm_Load  ld = swashm_load(&p, swashm_Arena{}, swashm_Str{wasm, len},
                                  &conf);
    expect(ld.module != 0);
    unit_storepermarena.beg = p.beg;
    return ld.module;
}

static swashm_Module *storeload(u8 *wasm, iz len)
{
    return storeloadf(wasm, len, 0);
}

#define LOADW(w) storeload(w, countof(w))

static swashm_ExternType memtype(u64 min, u64 max, b32 hasmax)
{
    swashm_ExternType t = {};
    t.kind  = SWASHM_EXTERN_MEMORY;
    t.flags = hasmax ? SWASHM_HASMAX : 0;
    t.min   = min;
    t.max   = max;
    return t;
}

static swashm_ExternType tabletype(swashm_Type type, u64 min, u64 max,
                                   b32 hasmax)
{
    swashm_ExternType t = memtype(min, max, hasmax);
    t.kind = SWASHM_EXTERN_TABLE;
    t.type = type;
    return t;
}

static swashm_ExternType globaltype(swashm_Type type, b32 mut)
{
    swashm_ExternType t = {};
    t.kind  = SWASHM_EXTERN_GLOBAL;
    t.type  = type;
    t.flags = mut ? SWASHM_MUTABLE : 0;
    return t;
}

static swashm_Val vali32(i32 v)
{
    swashm_Val r = {};
    r.type   = SWASHM_I32;
    r.as.i32 = v;
    return r;
}

static swashm_Val valtyped(swashm_Type t)
{
    swashm_Val r = {};
    r.type = t;
    return r;
}

static swashm_Extern extfunc(swashm_Func *f)
{
    swashm_Extern e = {};
    e.kind    = SWASHM_EXTERN_FUNC;
    e.as.func = f;
    return e;
}

static swashm_Extern exttable(swashm_Table *t)
{
    swashm_Extern e = {};
    e.kind     = SWASHM_EXTERN_TABLE;
    e.as.table = t;
    return e;
}

static swashm_Extern extmemory(swashm_Memory *m)
{
    swashm_Extern e = {};
    e.kind      = SWASHM_EXTERN_MEMORY;
    e.as.memory = m;
    return e;
}

static swashm_Extern extglobal(swashm_Global *g)
{
    swashm_Extern e = {};
    e.kind      = SWASHM_EXTERN_GLOBAL;
    e.as.global = g;
    return e;
}

static i32 unit_hostcalls;

static int unit_hostnop(swashm_Call *)
{
    unit_hostcalls++;
    return SWASHM_OK;
}

// A host function type from one-letter codes: i I f F v, ':' between
// the params and results.
static swashm_FuncType *storetype(swashm_Store *s, char const *sig)
{
    swashm_Type p[8];
    swashm_Type r[8];
    i32 np = 0, nr = 0;
    b32 results = 0;
    for (; *sig; sig++) {
        swashm_Type t = 0;
        switch (*sig) {
        case ':': results = 1;  continue;
        case 'i': t = SWASHM_I32;      break;
        case 'I': t = SWASHM_I64;      break;
        case 'f': t = SWASHM_F32;      break;
        case 'F': t = SWASHM_F64;      break;
        case 'v': t = SWASHM_V128;     break;
        case 'r': t = SWASHM_FUNCREF;  break;
        case 'x': t = SWASHM_EXNREF;   break;   // M10
        case 'X': t = SWASHM_EXNREF | SWASHM_NONNULL;  break;
        case 'n': t = SWASHM_NULLEXNREF;  break;
        }
        if (results) {
            r[nr++] = t;
        } else {
            p[np++] = t;
        }
    }
    return swashm_newfunctype(s, p, np, r, nr);
}

// Overwrite the start of a Code's IR with linked cells, for running it
// before the translator and the linker exist: EXIT returns from run()
// with the arguments in place as results; TRAP traps.
static void storepatch(Code *c, i32 op, u32 arg, u32 cost)
{
    void *const *labels = 0;
    run(0, &labels);
    c->ir[0].h    = labels[op];
    c->ir[1].w.lo = arg;
    c->cost       = cost;
    c->zcount     = 0;
    c->noffmap    = 0;          // the patched cells have no offsets
}


// Stores, execs, fuel

static void unit_storenew()
{
    // Too small: nothing changes
    swashm_Arena tiny = storeregion(64);
    swashm_Arena keep = tiny;
    expect(!swashm_newstore(&tiny, 0));
    expect(tiny.beg==keep.beg && tiny.end==keep.end);
    swashm_Arena bad = {keep.end, keep.beg};
    expect(!swashm_newstore(&bad, 0));
    swashm_Config neg = {};
    neg.reentry = -1;
    swashm_Arena r0 = storeregion(1<<16);
    expect(!swashm_newstore(&r0, &neg));

    // Defaults, the empty memory and the host instance
    swashm_Arena  region = storeregion(4<<20);
    char         *lo     = region.beg;
    swashm_Store *s      = swashm_newstore(&region, 0);
    expect(s && region.beg==region.end);
    if (!s) {
        return;
    }
    expect(s->lo==(uptr)lo && s->span==(uptr)(4<<20));
    expect(s->conf.mempages == SWASHM_DEFMEMPAGES);
    expect(s->conf.tableelems == SWASHM_DEFTABLEELEMS);
    expect(s->conf.reentry == SWASHM_DEFREENTRY);
    expect(s->empty.magic==M_MEM && s->empty.base && !s->empty.size);
    expect(!s->empty.max && s->empty.store==s);
    expect(s->hostinst.magic==M_INSTANCE && s->hostinst.mem0==&s->empty);
    expect(!s->hostinst.module && s->hostinst.store==s);
    expect(!swashm_memoryof(&s->hostinst, 0));

    // An exec with the defaults
    swashm_Exec *x = swashm_newexec(s, 0);
    expect(x != 0);
    if (!x) {
        return;
    }
    void *const *labels = 0;
    run(0, &labels);
    expect(x->stackend-x->stack == SWASHM_DEFSTACK/8);
    expect(x->recend-x->recs == SWASHM_DEFFRAMES);
    expect(x->fuel==SWASHM_FUELMAX && x->slice==SWASHM_DEFSLICE);
    expect(x->stub[0].h==labels[IR_ENTER] && x->stub[2].h==labels[IR_EXIT]);
    expect(x->stub[1].r.d == 0);
    expect(x->state==EXEC_IDLE && !x->depth && x->r.top==x->stack);
    expect(x->r.ip==x->stub && x->r.inst==&s->hostinst);
    expect(s->execs == x);

    // Fuel clamps; an interrupt is a flag
    swashm_setfuel(x, -5);
    expect(swashm_fuel(x) == 0);
    swashm_setfuel(x, 0x7fffffffffffffffLL);
    expect(swashm_fuel(x) == SWASHM_FUELMAX);
    swashm_setfuel(x, 1234);
    expect(swashm_fuel(x) == 1234);
    swashm_interrupt(x);
    expect(x->interrupt == 1);
    x->interrupt = 0;
    swashm_setfuel(0, 1);
    expect(swashm_fuel(0) == 0);

    // A second exec that doesn't fit leaves the region as it was
    byte *beg = s->region.beg;
    swashm_ExecConfig big = {};
    big.stack = 8<<20;
    expect(!swashm_newexec(s, &big));
    expect(s->region.beg == beg);
    swashm_ExecConfig negc = {};
    negc.frames = -1;
    expect(!swashm_newexec(s, &negc));
    expect(!swashm_newexec(0, 0));

    // Function types are interned; signatures and reference types
    swashm_FuncType *t1 = storetype(s, "iI:f");
    swashm_FuncType *t2 = storetype(s, "iI:f");
    swashm_FuncType *t3 = storetype(s, "i:");
    expect(t1 && t1==t2 && t3 && t3!=t1);
    swashm_Signature sig = swashm_signature(t1);
    expect(sig.nparams==2 && sig.nresults==1);
    expect(sig.params[0]==SWASHM_I32 && sig.params[1]==SWASHM_I64);
    expect(sig.results[0] == SWASHM_F32);
    swashm_Type rt = swashm_reftype(t1, 1);
    expect(rt & SWASHM_CONCRETE && !(rt & SWASHM_NONNULL));
    expect((rt>>32) == ((CanonType *)t1)->id);
    expect(swashm_reftype(t1, 0) & SWASHM_NONNULL);
    expect(!swashm_signature(0).nparams && !swashm_reftype(0, 1));
    swashm_Type badt = 0x55;
    expect(!swashm_newfunctype(s, &badt, 1, 0, 0));

    // Host functions and tags
    swashm_Func *f = swashm_newfunc(s, t1, unit_hostnop, &unit_hostcalls);
    expect(f && f->host && f->type==(CanonType *)t1 && f->store==s);
    expect(swashm_functypeof(f) == t1);
    expect(!swashm_newfunc(s, t1, 0, 0));
    expect(!swashm_newfunc(s, 0, unit_hostnop, 0));
    expect(swashm_newtag(s, t3) && !swashm_newtag(s, t1));
}

// Memories in the region: growth in place, in a new block, failures.
static void unit_storemem()
{
    swashm_Arena  region = storeregion(1<<20);
    swashm_Config conf   = {};
    conf.mempages = 6;
    swashm_Store *s = swashm_newstore(&region, &conf);
    expect(s != 0);
    if (!s) {
        return;
    }

    swashm_ExternType mt = memtype(1, 4, 1);
    swashm_Memory *m = swashm_newmemory(s, &mt);
    expect(m && m->size==PAGE && m->cap==PAGE && m->max==4*PAGE);
    if (!m) {
        return;
    }
    expect(!((uptr)m->base & 15));
    m->base[100] = 7;
    u8 *base = m->base;

    // The newest block grows in place, and new pages read zero
    expect(swashm_memgrow(m, 1) == 1);
    expect(m->base==base && m->size==2*PAGE && m->cap==2*PAGE);
    expect(m->base[PAGE] == 0 && m->base[100] == 7);

    // Once something follows it, a new block of double the capacity,
    // capped by the max; the old block stays intact
    swashm_ExternType gt = globaltype(SWASHM_I32, 0);
    expect(swashm_newglobal(s, &gt, vali32(1)) != 0);
    expect(swashm_memgrow(m, 1) == 2);
    expect(m->base!=base && m->size==3*PAGE && m->cap==4*PAGE);
    expect(m->base[100] == 7);
    #ifndef SWASHM_ASAN
    expect(base[100] == 7);                 // abandoned: ASan poisons it
    #endif
    expect(m->base[2*PAGE] == 0);
    m->base[3*PAGE] = 9;                    // capacity past the size
    expect(swashm_memgrow(m, 1) == 3);      // within the capacity: zeroed
    expect(m->base[3*PAGE] == 0 && m->size==4*PAGE);
    expect(swashm_memgrow(m, 1) == -1);     // the declared max
    expect(swashm_memgrow(m, 0) == 4);
    swashm_Str bytes = swashm_membytes(m);
    expect(bytes.data==m->base && bytes.len==(iz)(4*PAGE));

    // The store's cap stands in for a missing max
    swashm_ExternType nomax = memtype(0, 0, 0);
    swashm_Memory *m2 = swashm_newmemory(s, &nomax);
    expect(m2 && m2->base && !m2->size && m2->max==6*PAGE);
    if (m2) {
        expect(swashm_memgrow(m2, 7) == -1);
        expect(m2->size == 0);
        expect(swashm_memgrow(m2, 1) == 0);
        expect(m2->size==PAGE && m2->base[PAGE-1]==0);
    }

    // Too big for what is left of the region: -1, nothing changed
    swashm_Arena  small = storeregion(100<<10);
    swashm_Store *ss    = swashm_newstore(&small, 0);
    swashm_Memory *m3   = swashm_newmemory(ss, &nomax);
    expect(m3 != 0);
    if (m3) {
        byte *beg = ss->region.beg;
        expect(swashm_memgrow(m3, 2) == -1);
        expect(!m3->size && ss->region.beg==beg);
        expect(swashm_memgrow(m3, 1)==0 && m3->size==PAGE);
    }

    // Bad types and caps
    swashm_ExternType t = memtype(2, 1, 1);
    expect(!swashm_newmemory(s, &t));
    t = memtype(7, 0, 0);
    expect(!swashm_newmemory(s, &t));
    t = memtype(1, 70000, 1);
    expect(!swashm_newmemory(s, &t));
    t = memtype(1, 2, 1);
    t.flags |= 1<<2;                        // no such flag
    expect(!swashm_newmemory(s, &t));
    expect(!swashm_newmemory(s, 0) && !swashm_newmemory(0, &mt));
    expect(swashm_memgrow(0, 1) == -1);

    // The type reports the current size
    swashm_ExternType et = swashm_externtype(extmemory(m));
    expect(et.kind==SWASHM_EXTERN_MEMORY && et.min==4 && et.max==4);
    expect(et.flags == SWASHM_HASMAX);
}

// A fake swashm_Alloc: one reservation in a static buffer at a time.
struct FakeHook {
    byte  buf[4<<16];
    i32   reserved;
    i32   frees;
    i32   refuse;
    iz    committed;
};
static FakeHook unit_fakehook;

static void *fakealloc(void *ctx, void *ptr, iz old, iz size, iz max)
{
    FakeHook *h = (FakeHook *)ctx;
    if (!ptr) {
        if (h->refuse || h->reserved || size>countof(h->buf) || size>max) {
            return 0;
        }
        h->reserved  = 1;
        h->committed = size;
        xset(h->buf, 0, size);
        return h->buf;
    } else if (!size) {
        expect(ptr == h->buf);
        h->reserved = 0;
        h->frees++;
        return 0;
    }
    expect(ptr==h->buf && old==h->committed && size>old && size<=max);
    if (size > countof(h->buf)) {
        return 0;
    }
    xset(h->buf+old, 0, size-old);
    h->committed = size;
    return ptr;
}

static void unit_storehook()
{
    FakeHook     *h      = &unit_fakehook;
    swashm_Arena  region = storeregion(4<<20);
    swashm_Config conf   = {};
    conf.alloc    = fakealloc;
    conf.allocctx = h;
    swashm_Store *s = swashm_newstore(&region, &conf);
    expect(s != 0);
    if (!s) {
        return;
    }

    swashm_ExternType mt = memtype(1, 2, 1);
    swashm_Memory *m = swashm_newmemory(s, &mt);
    expect(m && m->base==(u8 *)h->buf && m->flags&MEM_HOOKED);
    expect(s->hooked==m && h->committed==(iz)PAGE);
    expect(swashm_memgrow(m, 1)==1 && m->base==(u8 *)h->buf);
    expect(h->committed==(iz)(2*PAGE) && m->size==2*PAGE);
    expect(swashm_memgrow(m, 1) == -1);

    // A refusal is 0, with nothing taken from the region
    byte *beg = s->region.beg;
    expect(!swashm_newmemory(s, &mt));      // the fake holds one
    expect(s->region.beg == beg);

    // Instantiation asks the hook too, and a refusal is OOM, unchanged
    swashm_Module *add = LOADW(wadd);
    swashm_Exec   *x   = swashm_newexec(s, 0);
    beg = s->region.beg;
    i32 ntypes = s->ntypes;
    swashm_Result r = swashm_instantiate(x, add, 0, 0);
    expect(r.status==SWASHM_OOM && r.import==-1 && !r.instance);
    expect(s->region.beg==beg && s->ntypes==ntypes);

    swashm_release(s);
    expect(h->frees==1 && !h->reserved && !s->hooked);
    expect(!swashm_newexec(s, 0));          // released: unusable

    // Now the hook has room: the instance's memory is hooked
    swashm_Arena  region2 = storeregion(4<<20);
    swashm_Store *s2      = swashm_newstore(&region2, &conf);
    swashm_Exec  *x2      = swashm_newexec(s2, 0);
    r = swashm_instantiate(x2, add, 0, 0);
    expect(r.status==SWASHM_OK && r.instance);
    if (r.instance) {
        swashm_Memory *im = r.instance->mems[0];
        expect(im->flags&MEM_HOOKED && im->base==(u8 *)h->buf);
        u64 cap = SWASHM_DEFMEMPAGES<SWASHM_MAXPAGES32 ?    // 32-bit hosts
                  SWASHM_DEFMEMPAGES : SWASHM_MAXPAGES32;   //   cap lower
        expect(im->max == cap*PAGE);                        // no declared max
    }
    swashm_release(s2);
    expect(h->frees == 2);
}

static void unit_storetable()
{
    swashm_Arena  region = storeregion(1<<20);
    swashm_Config conf   = {};
    conf.tableelems = 100;
    swashm_Store *s = swashm_newstore(&region, &conf);
    swashm_FuncType *ft = storetype(s, ":");
    swashm_Func     *f  = swashm_newfunc(s, ft, unit_hostnop, 0);

    swashm_Val fv = valtyped(SWASHM_FUNCREF);
    fv.as.func = f;
    swashm_ExternType tt = tabletype(SWASHM_FUNCREF, 2, 10, 1);
    swashm_Table *t = swashm_newtable(s, &tt, fv);
    expect(t && t->size==2 && t->max==10 && t->type==VT_FUNCREF);
    if (!t) {
        return;
    }
    expect(t->elems[0]==(u64)(uptr)f && t->elems[1]==(u64)(uptr)f);
    u64 *elems = t->elems;
    expect(!((uptr)elems & 7));     // even where alignof(u64) is 4

    // In place, then a new block, then the max
    expect(swashm_tablegrow(t, 1, valtyped(SWASHM_FUNCREF)) == 2);
    expect(t->elems==elems && t->size==3 && !t->elems[2]);
    swashm_ExternType gt = globaltype(SWASHM_I32, 0);
    swashm_newglobal(s, &gt, vali32(0));
    expect(tablegrow(s, t, 2, (u64)(uptr)f) == 3);
    expect(t->elems!=elems && t->size==5 && t->cap==6);
    expect(t->elems[0]==(u64)(uptr)f && t->elems[4]==(u64)(uptr)f);
    #ifndef SWASHM_ASAN
    expect(elems[0] == (u64)(uptr)f);       // abandoned, intact
    #endif
    expect(swashm_tablegrow(t, 6, fv) == -1);
    expect(swashm_tablegrow(t, 5, fv) == 5 && t->size==10);
    expect(swashm_tablesize(t) == 10);

    // Access, checked
    swashm_Val v = swashm_tableget(t, 9);
    expect(v.type==SWASHM_FUNCREF && v.as.func==f);
    expect(!swashm_tableget(t, 10).type);
    expect(swashm_tableset(t, 0, valtyped(SWASHM_FUNCREF)) == SWASHM_OK);
    expect(!t->elems[0]);
    expect(swashm_tableset(t, 10, fv) == SWASHM_BADCALL);
    expect(swashm_tableset(t, 0, vali32(1)) == SWASHM_BADCALL);
    swashm_Val ext = valtyped(SWASHM_EXTERNREF);
    ext.as.ref = swashm_externref(5);
    expect(swashm_tableset(t, 0, ext) == SWASHM_BADCALL);

    // A forged funcref is refused
    swashm_Func fake = *f;                  // right magic, outside region
    swashm_Val  forged = fv;
    forged.as.func = &fake;
    expect(swashm_tableset(t, 0, forged) == SWASHM_BADCALL);
    forged.as.func = (swashm_Func *)((byte *)f + 8);
    expect(swashm_tableset(t, 0, forged) == SWASHM_BADCALL);
    forged.as.func = (swashm_Func *)((byte *)f + 4);
    expect(swashm_tableset(t, 0, forged) == SWASHM_BADCALL);

    // externref tables take tagged words
    swashm_ExternType et = tabletype(SWASHM_EXTERNREF, 1, 0, 0);
    swashm_Table *te = swashm_newtable(s, &et, ext);
    expect(te && te->elems[0]==swashm_externref(5) && te->max==100);
    swashm_Val untagged = ext;
    untagged.as.ref = 4;
    expect(te && swashm_tableset(te, 0, untagged)==SWASHM_BADCALL);
    expect(!swashm_newtable(s, &et, fv));

    // Bad types and caps
    swashm_ExternType bt = tabletype(SWASHM_I32, 1, 0, 0);
    expect(!swashm_newtable(s, &bt, vali32(0)));
    bt = tabletype(SWASHM_FUNCREF, 101, 0, 0);
    expect(!swashm_newtable(s, &bt, valtyped(SWASHM_FUNCREF)));
    bt = tabletype(SWASHM_FUNCREF, 3, 2, 1);
    expect(!swashm_newtable(s, &bt, valtyped(SWASHM_FUNCREF)));

    swashm_ExternType xt = swashm_externtype(exttable(t));
    expect(xt.kind==SWASHM_EXTERN_TABLE && xt.type==SWASHM_FUNCREF);
    expect(xt.min==10 && xt.max==10 && xt.flags==SWASHM_HASMAX);
}

static void unit_storerefs()
{
    swashm_Arena  r1 = storeregion(1<<18);
    swashm_Arena  r2 = storeregion(1<<18);
    swashm_Store *s1 = swashm_newstore(&r1, 0);
    swashm_Store *s2 = swashm_newstore(&r2, 0);
    swashm_Func  *f1 = swashm_newfunc(s1, storetype(s1, ":"), unit_hostnop, 0);
    swashm_Func  *f2 = swashm_newfunc(s2, storetype(s2, ":"), unit_hostnop, 0);
    expect(f1 && f2);
    if (!f1 || !f2) {
        return;
    }
    expect(funcword(s1, 0));
    expect(funcword(s1, (u64)(uptr)f1));
    expect(!funcword(s1, (u64)(uptr)f2));
    expect(!funcword(s1, (u64)(uptr)f1 + 8));
    expect(!funcword(s1, (u64)(uptr)f1 + 1));
    expect(!funcword(s1, (u64)s1->lo + s1->span));
    expect(!funcword(s1, (u64)s1->lo + s1->span - 8));
    expect(!funcword(s1, (u64)(uptr)f1 | 1ull<<63));
    swashm_ExternType gt = globaltype(SWASHM_FUNCREF, 1);
    swashm_Val v = valtyped(SWASHM_FUNCREF);
    v.as.func = f2;
    expect(!swashm_newglobal(s1, &gt, v));
    v.as.func = f1;
    swashm_Global *g = swashm_newglobal(s1, &gt, v);
    expect(g && g->val[0]==(u64)(uptr)f1 && g->mut);

    // Globals: typed access, mutability
    expect(swashm_globalget(g).as.func == f1);
    v.as.func = f2;
    expect(swashm_globalset(g, v) == SWASHM_BADCALL);
    v.as.func = 0;
    expect(swashm_globalset(g, v)==SWASHM_OK && !g->val[0]);
    swashm_ExternType it = globaltype(SWASHM_I64, 0);
    swashm_Val iv = valtyped(SWASHM_I64);
    iv.as.i64 = -3;
    swashm_Global *gi = swashm_newglobal(s1, &it, iv);
    expect(gi && swashm_globalget(gi).as.i64==-3);
    expect(swashm_globalset(gi, iv) == SWASHM_BADCALL);
    expect(!swashm_newglobal(s1, &it, vali32(1)));
    swashm_ExternType vt = globaltype(SWASHM_V128, 1);
    swashm_Val vv = valtyped(SWASHM_V128);
    for (i32 i = 0; i < 16; i++) {
        vv.as.v128.bytes[i] = (u8)i;
    }
    swashm_Global *gv = swashm_newglobal(s1, &vt, vv);
    expect(gv && swashm_globalget(gv).as.v128.bytes[15]==15);
    swashm_ExternType xt = swashm_externtype(extglobal(gi));
    expect(xt.kind==SWASHM_EXTERN_GLOBAL && xt.type==SWASHM_I64 && !xt.flags);
    xt = swashm_externtype(extglobal(g));
    expect(xt.type==SWASHM_FUNCREF && xt.flags==SWASHM_MUTABLE);
    xt = swashm_externtype(extfunc(f1));
    expect(xt.kind==SWASHM_EXTERN_FUNC && !xt.sig.nparams && !xt.sig.nresults);
    expect(!swashm_externtype(swashm_Extern{}).kind);
}

// Functions left in a region by an earlier store at the same address
// match funcword's magic and store checks, and their type pointers lead
// into whatever the new store put there (M11 gate round v1, fuzz_chaos):
// funcword takes words below the allocated front alone, and every block
// taken there is zeroed, a grown table's spare tail and an exception
// heap block included.
static b32 unit_stalein(swashm_Func **old, i32 n, void *beg, iz len)
{
    b32 some = 0;
    for (i32 i = 0; i < n; i++) {
        uptr p = (uptr)old[i];
        some |= p>=(uptr)beg && p+sizeof(swashm_Func)<=(uptr)beg+(uz)len;
    }
    return some;
}

static void unit_storestale()
{
    enum { NOLD = 160 };
    swashm_Arena  r  = storeregion(4<<20);
    swashm_Arena  r1 = r;
    swashm_Store *s1 = swashm_newstore(&r1, 0);
    swashm_FuncType *ft1 = storetype(s1, "r:");
    swashm_Func  *old[NOLD];
    for (i32 i = 0; i < NOLD; i++) {
        old[i] = swashm_newfunc(s1, ft1, unit_hostnop, 0);
        expect(old[i] != 0);
    }

    swashm_Arena  r2 = r;
    swashm_Store *s2 = swashm_newstore(&r2, 0);
    swashm_FuncType *ft2 = storetype(s2, "r:");
    swashm_Func  *f  = swashm_newfunc(s2, ft2, unit_hostnop, 0);
    expect(s2==s1 && f);
    if (s2!=s1 || !f) {
        return;
    }
    expect(funcword(s2, (u64)(uptr)f));
    for (i32 i = 0; i < NOLD; i++) {
        expect(funcword(s2, (u64)(uptr)old[i]) == (old[i]==f));
    }
    swashm_ExternType gt = globaltype(SWASHM_FUNCREF, 1);
    swashm_Val a = valtyped(SWASHM_FUNCREF);
    a.as.func = old[NOLD-1];
    expect(!swashm_newglobal(s2, &gt, a));

    // A table regrown into a new block past another object: its spare
    // tail, now below the front, holds no stale function
    swashm_ExternType tt = tabletype(SWASHM_FUNCREF, 64, 1024, 1);
    swashm_Table *t = swashm_newtable(s2, &tt, valtyped(SWASHM_FUNCREF));
    expect(t && swashm_newfunc(s2, ft2, unit_hostnop, 0));
    expect(t && swashm_tablegrow(t, 1, valtyped(SWASHM_FUNCREF))==64);
    if (t) {
        iz spare = (iz)(t->cap - t->size)*8;
        expect(unit_stalein(old, NOLD, t->elems+t->size, spare));
    }
    for (i32 i = 0; i < NOLD; i++) {
        expect(funcword(s2, (u64)(uptr)old[i]) == (old[i]==f));
    }

    // An exception heap block, mostly unwritten by one small exception
    swashm_Tag *tag = swashm_newtag(s2, storetype(s2, "i:"));
    swashm_Val  v   = vali32(1);
    expect(tag && swashm_newexn(s2, tag, &v, 1));
    expect(s2->exns.nblocks == 1);
    if (s2->exns.nblocks == 1) {
        expect(unit_stalein(old, NOLD, s2->exns.blocks[0], EXN_BLOCK));
    }
    for (i32 i = 0; i < NOLD; i++) {
        expect(funcword(s2, (u64)(uptr)old[i]) == (old[i]==f));
    }

    // At the API, as a call's argument
    swashm_Exec *x2 = swashm_newexec(s2, 0);
    expect(x2 != 0);
    if (x2) {
        expect(swashm_call(x2, f, &a, 1, 0, 0).status == SWASHM_BADCALL);
        a.as.func = f;
        expect(swashm_call(x2, f, &a, 1, 0, 0).status == SWASHM_OK);
    }
}


// Instantiation

static void unit_storelink()
{
    swashm_Arena   region = storeregion(4<<20);
    swashm_Store  *s      = swashm_newstore(&region, 0);
    swashm_Exec   *x      = swashm_newexec(s, 0);
    swashm_Module *m      = LOADW(wimports);
    if (!s || !x || !m) {
        return;
    }
    swashm_Func *f = swashm_newfunc(s, storetype(s, "i:i"), unit_hostnop, 0);
    swashm_ExternType tt = tabletype(SWASHM_FUNCREF, 2, 0, 0);
    swashm_Table *t = swashm_newtable(s, &tt, valtyped(SWASHM_FUNCREF));
    swashm_ExternType mt = memtype(1, 2, 1);
    swashm_Memory *mem = swashm_newmemory(s, &mt);
    swashm_ExternType gt = globaltype(SWASHM_I32, 0);
    swashm_Global *g = swashm_newglobal(s, &gt, vali32(666));
    swashm_ExternType mgt = globaltype(SWASHM_I64, 1);
    swashm_Global *mg = swashm_newglobal(s, &mgt, valtyped(SWASHM_I64));
    swashm_Extern imports[5] = {
        extfunc(f), exttable(t), extmemory(mem), extglobal(g), extglobal(mg)
    };

    // Each failure is LINKERR at its import, with nothing changed
    struct {
        i32           index;
        swashm_Extern ext;
        char const   *msg;
    } cases[16] = {};
    i32 ncases = 0;
    swashm_Func *fbad = swashm_newfunc(s, storetype(s, "I:i"), unit_hostnop, 0);
    swashm_ExternType t1 = tabletype(SWASHM_FUNCREF, 1, 0, 0);
    swashm_ExternType t2 = tabletype(SWASHM_EXTERNREF, 2, 0, 0);
    swashm_ExternType m1 = memtype(1, 0, 0);
    swashm_ExternType m2 = memtype(1, 3, 1);
    swashm_ExternType m3 = memtype(0, 2, 1);
    swashm_ExternType g1 = globaltype(SWASHM_I64, 0);
    swashm_ExternType g2 = globaltype(SWASHM_I32, 1);
    swashm_ExternType g3 = globaltype(SWASHM_I64, 0);
    swashm_Val i64v = valtyped(SWASHM_I64);
    swashm_Extern xt1 = exttable(swashm_newtable(s, &t1,
                                                 valtyped(SWASHM_FUNCREF)));
    swashm_Extern xt2 = exttable(swashm_newtable(s, &t2,
                                                 valtyped(SWASHM_EXTERNREF)));
    swashm_Extern xm1 = extmemory(swashm_newmemory(s, &m1));
    swashm_Extern xm2 = extmemory(swashm_newmemory(s, &m2));
    swashm_Extern xm3 = extmemory(swashm_newmemory(s, &m3));
    swashm_Extern xg1 = extglobal(swashm_newglobal(s, &g1, i64v));
    swashm_Extern xg2 = extglobal(swashm_newglobal(s, &g2, vali32(0)));
    swashm_Extern xg3 = extglobal(swashm_newglobal(s, &g3, i64v));
    char const   *bad = "incompatible import type";
    cases[ncases++] = {2, swashm_Extern{}, "unknown import"};
    cases[ncases++] = {0, extmemory(mem), bad};
    cases[ncases++] = {0, extfunc(fbad),  bad};
    cases[ncases++] = {1, xt1,            bad};
    cases[ncases++] = {1, xt2,            bad};
    cases[ncases++] = {2, xm1,            bad};
    cases[ncases++] = {2, xm2,            bad};
    cases[ncases++] = {2, xm3,            bad};
    cases[ncases++] = {3, xg1,            bad};
    cases[ncases++] = {3, xg2,            bad};
    cases[ncases++] = {4, xg3,            bad};
    cases[ncases++] = {4, extfunc(f),     bad};
    for (i32 c = 0; c < ncases; c++) {
        swashm_Extern trial[5];
        for (i32 i = 0; i < 5; i++) {
            trial[i] = imports[i];
        }
        trial[cases[c].index] = cases[c].ext;
        byte *beg = s->region.beg;
        byte *end = s->region.end;
        i32   nt  = s->ntypes;
        swashm_Result r = swashm_instantiate(x, m, trial, 5);
        expect(r.status == SWASHM_LINKERR);
        expect(r.import == cases[c].index);
        expect(streq(r.message, cstr(cases[c].msg)));
        expect(!r.instance);
        expect(s->region.beg==beg && s->region.end==end && s->ntypes==nt);
    }

    // Misuse
    expect(swashm_instantiate(x, m, imports, 4).status == SWASHM_BADCALL);
    expect(swashm_instantiate(x, m, 0, 5).status == SWASHM_BADCALL);
    expect(swashm_instantiate(x, 0, 0, 0).status == SWASHM_BADCALL);
    swashm_Arena  r2 = storeregion(1<<18);
    swashm_Store *s2 = swashm_newstore(&r2, 0);
    swashm_Func  *fo = swashm_newfunc(s2, storetype(s2, "i:i"),
                                      unit_hostnop, 0);
    swashm_Extern other[5] = {
        extfunc(fo), exttable(t), extmemory(mem), extglobal(g), extglobal(mg)
    };
    expect(swashm_instantiate(x, m, other, 5).status == SWASHM_BADCALL);
    swashm_Extern badkind[5] = {
        extfunc(f), exttable(t), extmemory(mem), extglobal(g), extglobal(mg)
    };
    badkind[0].kind = 9;
    expect(swashm_instantiate(x, m, badkind, 5).status == SWASHM_BADCALL);

    // Success: imports are the provided objects themselves
    swashm_Result r = swashm_instantiate(x, m, imports, 5);
    expect(r.status==SWASHM_OK && r.instance && r.import==-1);
    swashm_Instance *inst = r.instance;
    if (!inst) {
        return;
    }
    expect(swashm_instancestate(inst)==SWASHM_READY);
    expect(swashm_moduleof(inst) == m);
    expect(inst->funcs[0]==f && inst->tables[0]==t && inst->mems[0]==mem);
    expect(inst->mem0==mem && inst->globals[0]==g && inst->globals[1]==mg);
    expect(inst->funcs[1]->inst==inst && inst->funcs[1]->code==m->codes);
    expect(inst->funcs[1]->type == (CanonType *)storetype(s, "i:i"));
    expect(swashm_export(inst, swashm_str("f")).as.func == f);
    expect(swashm_export(inst, swashm_str("t")).as.table == t);
    expect(swashm_export(inst, swashm_str("m")).as.memory == mem);
    expect(swashm_export(inst, swashm_str("g")).as.global == g);
    expect(swashm_export(inst, swashm_str("callf")).kind == SWASHM_EXTERN_FUNC);
    expect(!swashm_export(inst, swashm_str("nope")).kind);
    expect(swashm_exportat(inst, 0).kind == SWASHM_EXTERN_FUNC);
    expect(!swashm_exportat(inst, 5).kind && !swashm_exportat(inst, -1).kind);
    expect(swashm_memoryof(inst, 0)==mem && !swashm_memoryof(inst, 1));

    // A grown memory links where its first size didn't
    swashm_ExternType m0 = memtype(0, 2, 1);
    swashm_Memory *grown = swashm_newmemory(s, &m0);
    imports[2] = extmemory(grown);
    expect(swashm_instantiate(x, m, imports, 5).import == 2);
    expect(swashm_memgrow(grown, 1) == 0);
    expect(swashm_instantiate(x, m, imports, 5).status == SWASHM_OK);

    // The linker: resolve by name, ignoring kinds
    swashm_Linker *l = swashm_newlinker(s);
    expect(l != 0);
    if (!l) {
        return;
    }
    swashm_Str env = swashm_str("env");
    expect(swashm_define(l, env, swashm_str("f"), extfunc(f)) == SWASHM_OK);
    expect(swashm_define(l, env, swashm_str("t"), exttable(t)) == SWASHM_OK);
    expect(swashm_define(l, env, swashm_str("m"), extfunc(f)) == SWASHM_OK);
    expect(swashm_define(l, env, swashm_str("g"), extglobal(g)) == SWASHM_OK);
    swashm_Str xn = swashm_str("x");
    expect(swashm_define(l, env, xn, extfunc(fo)) == SWASHM_BADCALL);
    expect(swashm_define(l, env, xn, swashm_Extern{}) == SWASHM_BADCALL);
    swashm_Extern got[5] = {};
    r = swashm_resolve(l, m, got, 5);
    expect(r.status==SWASHM_LINKERR && r.import==4);
    expect(streq(r.message, cstr("unknown import")));
    expect(got[0].as.func==f && got[1].as.table==t && !got[4].kind);
    expect(swashm_resolve(l, m, got, 4).status == SWASHM_BADCALL);
    expect(swashm_define(l, env, swashm_str("mg"), extglobal(mg)) == SWASHM_OK);
    r = swashm_resolve(l, m, got, 5);
    expect(r.status==SWASHM_OK && got[4].as.global==mg);
    r = swashm_instantiate(x, m, got, 5);   // "m" is a function
    expect(r.status==SWASHM_LINKERR && r.import==2);
    expect(streq(r.message, cstr("incompatible import type")));
    expect(swashm_define(l, env, swashm_str("m"), extmemory(mem)) == SWASHM_OK);
    swashm_resolve(l, m, got, 5);
    expect(got[2].as.memory == mem);
    r = swashm_instantiate(x, m, got, 5);
    expect(r.status == SWASHM_OK);

    // Registering an instance's exports
    expect(swashm_defineinstance(l, swashm_str("i"), r.instance) == SWASHM_OK);
    swashm_Module *re = LOADW(wreexport);
    swashm_Extern  reimports[2] = {};
    expect(swashm_resolve(l, re, reimports, 2).import == 0);
    swashm_Module *add = LOADW(wadd);
    swashm_Result  ra  = swashm_instantiate(x, add, 0, 0);
    expect(ra.status == SWASHM_OK);
    expect(swashm_defineinstance(l, swashm_str("a"), ra.instance) == SWASHM_OK);
    r = swashm_resolve(l, re, reimports, 2);
    expect(r.status == SWASHM_OK);
    swashm_Extern radd = swashm_export(ra.instance, swashm_str("add"));
    expect(reimports[0].as.func == radd.as.func);
    r = swashm_instantiate(x, re, reimports, 2);
    expect(r.status == SWASHM_OK);
    if (r.instance) {
        expect(swashm_export(r.instance, swashm_str("add2")).as.func ==
               reimports[0].as.func);
    }
}

// Entries on the longest path from e down the linker's trie.
static i32 unit_linkdepth(LinkEntry *e)
{
    i32 depth = 0;
    for (i32 i = 0; e && i < 4; i++) {
        i32 d = unit_linkdepth(e->child[i]);
        depth = d>depth ? d : depth;
    }
    return e ? depth+1 : 0;
}

// 1,024 names that had one linkhash under "env" in 0.5.0, whose step
// (h ^ byte) * 1111111111111111111 export names could steer: each takes
// one of the two 10-byte blocks of each pair, and a pair's blocks reach
// one state (found offline by lattice reduction). 0.5.0 kept them in one
// path of the linker's trie, which each definition walked. Now each is
// found again, and no path is longer than 33 entries, as many as
// distinct hashes allow.
static void unit_linkcollide()
{
    static char const blocks[10][2][11] = {
        {":^jY.)~3%b", "VU|](V5uwG"}, {"vd,r:I=$$=", "rxrN-c2#z4"},
        {"FUd<'Ma/AM", "T=(0)J,djG"}, {"D=:n~K508J", "@)`*O-81jM"},
        {"srs=a1o[}C", "<&!>,;cx7o"}, {"|gfm7)=(#r", "PrL-[JtlUW"},
        {"=lgMV&$;RS", "-l@iXo4]<]"}, {"*fQ2RY32J]", "4rU*$|@y5W"},
        {"iMC>]`#.JT", "w%[67-TaqZ"}, {"H~gz%%J&,E", "du{4mH#nlb"},
    };
    alignas(64) static byte mem[2<<20];
    swashm_Arena   region = {mem, mem + countof(mem)};
    swashm_Store  *s      = swashm_newstore(&region, 0);
    swashm_Linker *l      = swashm_newlinker(s);
    expect(l != 0);
    if (!l) {
        return;
    }

    swashm_Str env = swashm_str("env");
    u64 const  m   = 1111111111111111111u;
    u64        h0  = 0x100;
    for (iz i = 0; i < env.len; i++) {
        h0 = (h0 ^ env.data[i]) * m;
    }
    h0 = (h0 ^ (u64)env.len) * m;

    static u8             names[1024][100];
    static swashm_Global *globals[1024];
    swashm_ExternType     gt   = globaltype(SWASHM_I32, 0);
    u64                   want = 0;
    b32                   old  = 1;
    b32                   ok   = 1;
    for (i32 i = 0; i < 1024; i++) {
        u64 h = h0;
        for (i32 k = 0; k < 100; k++) {
            names[i][k] = (u8)blocks[k/10][i>>(k/10) & 1][k%10];
            h = (h ^ names[i][k]) * m;
        }
        want = i ? want : h;
        old &= h == want;
        globals[i] = swashm_newglobal(s, &gt, vali32(i));
        swashm_Str name = {names[i], 100};
        ok &= swashm_define(l, env, name, extglobal(globals[i])) == 0;
    }
    expect(old && ok);
    b32 found = 1;
    for (i32 i = 0; i < 1024; i++) {
        swashm_Str  name = {names[i], 100};
        LinkEntry **e    = linkslot(l, env, name);
        found &= *e && (*e)->ext.as.global==globals[i];
    }
    expect(found);
    expect(unit_linkdepth(l->root) <= 33);
}

// A module of ngroups rec groups, for the two tests below, with an import
// of every function type, in order: in turn a function type of its own,
// told apart by i and seed; a group of three that name one another and
// the type before the group; the first one again, so that it has its
// canon; a struct that names the type before it; and one array type.
static swashm_Module *unit_mapmod(swashm_Arena perm, i32 ngroups, i32 seed)
{
    static u8 buf[1<<16];
    UnitMod   b = {buf, 0, countof(buf), 0};
    for (i32 i = 0; i < 8; i++) {
        umbyte(&b, (u8)WASMHDR[i]);
    }
    static i32 func[4096];
    i32        nfunc = 0;
    i32        ntype = 0;
    umbegin(&b, 1);
    umu32(&b, (u32)ngroups);
    for (i32 i = 0; i < ngroups; i++) {
        i32 own = i%5==2 ? i-2 : i;
        switch (i % 5) {
        case 0:
        case 2:
            func[nfunc++] = ntype++;
            umbyte(&b, 0x60);
            umbyte(&b, 7);
            for (i32 k = 0; k < 6; k++) {
                umbyte(&b, (u32)(0x7f - (own>>(2*k) & 3)));
            }
            umbyte(&b, (u32)(0x7f - seed));
            umbyte(&b, 0);
            break;
        case 1:
            umbyte(&b, 0x4e);
            umbyte(&b, 3);
            umbyte(&b, 0x60);               // (func (param (ref null +1)))
            umbyte(&b, 1);
            unit_colref(&b, ntype+1);
            umbyte(&b, 0);
            umbyte(&b, 0x5f);               // (struct (field (ref null +0)))
            umbyte(&b, 1);
            unit_colref(&b, ntype);
            umbyte(&b, 0);
            umbyte(&b, 0x60);               // (func (param (ref null -1)))
            umbyte(&b, 1);
            unit_colref(&b, ntype-1);
            umbyte(&b, 0);
            func[nfunc++] = ntype;
            func[nfunc++] = ntype + 2;
            ntype += 3;
            break;
        case 3:
            umbyte(&b, 0x5f);
            umbyte(&b, 2);
            unit_colref(&b, ntype-1);
            umbyte(&b, 1);
            umbyte(&b, 0x7e);
            umbyte(&b, 0);
            ntype++;
            break;
        case 4:
            umbyte(&b, 0x5e);
            umbyte(&b, 0x77);
            umbyte(&b, 1);
            ntype++;
            break;
        }
    }
    umend(&b);
    umbegin(&b, 2);
    umu32(&b, (u32)nfunc);
    for (i32 i = 0; i < nfunc; i++) {
        umbyte(&b, 0);
        umbyte(&b, 0);
        umbyte(&b, 0);
        umu32(&b, (u32)func[i]);
    }
    umend(&b);
    expect(b.len<b.cap && ntype<=countof(func));
    swashm_Load r = swashm_load(&perm, swashm_Arena{},
                                swashm_Str{buf, b.len}, 0);
    expect(r.status == SWASHM_OK);
    return r.module;
}

// A host asks for every import's type (embedding.md's newimport), in any
// order, of two modules in turn. Each of their groups is looked up once:
// one looked up again would not be found, since its types' final bits are
// flipped once it is registered, and would be registered anew. Nor does
// any call but a module's first go through all of its types, tables,
// memories or imports: their counts are huge meanwhile, so a walk would
// run off their end. All of it fits in one swashm_instancebytes of each
// module, and with the bits back the modules' own lookups find those very
// types. At last the host makes a function of each, and both modules take
// theirs, in as much as the sizing functions say.
static void unit_typeonce()
{
    alignas(16) static byte perms[2][6<<20];
    alignas(64) static byte mem[4<<20];
    static CanonType    *map[2048];
    static swashm_Extern got[2][1024];
    for (i32 order = 0; order < 4; order++) {
        swashm_ExecConfig xc = {};
        xc.stack  = 1<<12;
        xc.frames = 1;
        swashm_Module *m[2]   = {};
        i32            end[2] = {};
        b32            whole  = order == 3;
        swashm_Size    need   = swashm_storebytes() +
                                (whole ? swashm_execbytes(&xc, 0) : 0);
        for (i32 w = 0; w < 2; w++) {
            swashm_Arena perm = {perms[w], perms[w] + countof(perms[w])};
            m[w] = unit_mapmod(perm, 1000, w);
            if (!m[w]) {
                return;
            }
            need += (whole ? 2 : 1)*swashm_instancebytes(m[w], 0);
            for (i32 i = 0; whole && i<m[w]->nimports; i++) {
                swashm_ExternType t = swashm_importinfo(m[w], i).type;
                need += swashm_externbytes(&t, 0);
            }
        }
        i32 n = m[0]->nimports;
        expect(need<=countof(mem) && n==800 && m[0]->ntypes<=countof(map));
        swashm_Arena  region = {mem, mem + need};
        swashm_Store *s      = swashm_newstore(&region, 0);
        swashm_Exec  *x      = whole ? swashm_newexec(s, &xc) : 0;
        b32           ok     = !x == !whole;
        for (i32 i = 0; i < 2*n; i++) {
            i32 k = order==0 ? i : order==1 ? 2*n-1-i : (i32)(i*997ll%(2*n));
            i32 w = k & 1;
            swashm_Module full = *m[w];
            if (*typemapslot(s, m[w])) {
                m[w]->ntypes = m[w]->ntables  = 0x7fffffff;
                m[w]->nmems  = m[w]->nimports = 0x7fffffff;
            }
            swashm_FuncType *t = swashm_importtype(s, m[w], k/2);
            swashm_Extern   *e = got[w] + k/2;
            *m[w]     = full;
            e->kind   = SWASHM_EXTERN_FUNC;
            e->as.ptr = t;
            if (whole) {
                e->as.func = swashm_newfunc(s, t, unit_colhost, 0);
            }
            ok &= t && e->as.ptr;
            DefType *d = m[w]->types + m[w]->imports[k/2].index;
            for (; end[w] < d->group+d->ngroup; end[w]++) {
                m[w]->types[end[w]].final ^= 1;
            }
        }
        i32 want = -1;                  // they share the array type
        for (i32 w = 0; w < 2; w++) {
            for (i32 i = 0; i < end[w]; i++) {
                m[w]->types[i].final ^= 1;
                want += m[w]->types[i].canon == i;
            }
        }
        expect(ok && s->ntypes==want);
        for (i32 w = 0; w<2 && s->ntypes==want; w++) {
            if (whole) {
                swashm_Result r = swashm_instantiate(x, m[w], got[w], n);
                expect(r.status == SWASHM_OK);
                continue;
            }
            xset(map, 0, countof(map)*(iz)sizeof(*map));
            for (i32 g = 0; g < end[w]; g = groupend(m[w], g)) {
                planadd(s, m[w], g, map);
            }
            b32 same = s->ntypes == want;
            for (i32 i = 0; i < n; i++) {
                same &= got[w][i].as.ptr == map[m[w]->imports[i].index];
            }
            expect(same);
        }
    }
}

// What a store keeps of a module's types (TypeMap): made by the first
// call that registers one, extended by a call for a later one and left
// alone by any other, which takes nothing and can't fail, while a call
// refused for want of room, at each of its allocations, in the region or
// in the type table, or of budget changes nothing.
static void unit_typemap()
{
    alignas(16) static byte perm[6<<20];
    alignas(64) static byte mem[1<<20];
    swashm_Arena   pa = {perm, perm + countof(perm)};
    swashm_Module *m  = unit_mapmod(pa, 40, 0);
    if (!m) {
        return;
    }
    expect(m->ntypes==56 && m->types[50].group==50);

    swashm_Arena  region = {mem, mem + countof(mem)};
    swashm_Store *s      = swashm_newstore(&region, 0);
    byte         *beg    = s->region.beg;
    swashm_Test   hooks  = {};
    i64           budget = 0;
    i32 const     steps[4] = {1, 20, 3, 50};    // the types asked for
    for (i32 k = 0; k < 4; k++) {
        TypeMap *t    = s->typemaps;
        i32      done = t ? t->done : 0;
        i32      last = m->types[steps[k]].group + m->types[steps[k]].ngroup;
        i32      n    = 1;
        for (;; n++) {                          // the nth allocation fails
            i32 ntypes = s->ntypes;
            beg = s->region.beg;
            hooks.failafter = n;
            swashm_testset(&hooks);
            swashm_Type st = swashm_storetype(s, m, steps[k], 0);
            i32 left = failcountdown;
            swashm_testset(0);
            if (st) {
                expect(left == 1);
                break;
            }
            expect(!left && s->region.beg==beg && s->ntypes==ntypes);
            expect(s->typemaps==t && (!t || t->done==done));
            expect(!t || t->budget==budget);
        }
        expect(n == (k==0 ? 4 : k==2 ? 1 : 2));     // header, map, types
        t = s->typemaps;
        expect(t && t->done==(last>done ? last : done));
        expect(t->module==(uptr)m && *typemapslot(s, m)==t);
        expect(!k || (last>done ? t->budget<budget : t->budget==budget));
        expect((s->region.beg==beg) == (last<=done));
        budget = t->budget;
        beg    = s->region.beg;
        for (i32 i = 0; i < t->done; i++) {         // all there, for free
            swashm_Type st = swashm_storetype(s, m, i, 1);
            expect(st == cvpublic(VT_CONCRETE | VT_NULLABLE |
                                  (u64)t->types[i]->id<<CV_INDEX));
        }
        expect(s->region.beg==beg && t->budget==budget);
    }

    // No room: every region too small for a call leaves the store as it
    // was, a first call or a later one
    TypeMap *t = s->typemaps;
    for (i32 k = 0; k < 2; k++) {
        region = swashm_Arena{mem, mem + countof(mem)};
        s      = swashm_newstore(&region, 0);
        if (k) {
            expect(swashm_storetype(s, m, 0, 0));
        }
        t   = s->typemaps;
        beg = s->region.beg;
        byte *end = s->region.end;
        iz    n   = 0;
        for (;; n += 8) {
            i32 ntypes = s->ntypes;
            s->region.end = beg + n;
            swashm_Type st = swashm_storetype(s, m, 50, 0);
            s->region.end = end;
            if (st) {
                break;
            }
            b32 same = s->region.beg==beg && s->ntypes==ntypes &&
                       s->typemaps==t && !s->gc.mode==!k;
            if (!same) {
                expect(same);
                break;
            }
        }
        expect(n>0 && s->region.beg-beg<=n && s->typemaps->done==53);
        expect(n <= instancebound(m, 0));
    }

    // No budget: the same, until there is some
    t = s->typemaps;
    budget    = t->budget;
    t->budget = 0;
    beg       = s->region.beg;
    expect(!swashm_storetype(s, m, 55, 0) && s->region.beg==beg);
    expect(t->done==53 && t->budget==0 && s->typemaps==t);
    expect(swashm_storetype(s, m, 50, 0) != 0);
    t->budget = budget;

    // The type table a word short for the last struct's record, however
    // large the region: the same
    i32   ntab  = s->gc.ntab;
    byte *end   = s->region.end;
    i32   words = (i32)canonrecwords(m->types+54, 0);
    s->gc.ntab    = GC_TYPEMASK + 1 - (words - 1);
    s->region.end = beg + ((uz)-1 >> 2);
    expect(canontabfits(s, words-1) && !canontabfits(s, words));
    expect(!swashm_storetype(s, m, 55, 0) && s->region.beg==beg);
    s->gc.ntab    = ntab;
    s->region.end = end;
    expect(t->done==53 && t->budget==budget && s->typemaps==t);
    expect(swashm_storetype(s, m, 55, 0) && t->done==56);

    // All of a module's lookups together stay within instantiation's
    // budget, at most 33 units a group and one per type and value (§4.3)
    i64 most = 0;
    for (i32 i = 0; i < m->ntypes; i++) {
        DefType *d = m->types + i;
        most += (d->group==i ? 33 : 0) + 1 + d->nparams + d->nresults;
    }
    expect(typebudget(m)-t->budget <= most);

    // A module that no instance could follow, by its own memories and
    // tables alone: an import of 9 pages, memories of 2, 7 and 1, an
    // import of 90 elements, tables of 5, 30 and 4, and a type
    swashm_Load fr = unitmod(0, 0, 1, "\x01\x60\x00\x00", 4,
                             2, "\x02\x00\x00\x02\x00\x09"
                                "\x00\x00\x01\x70\x00\x5a", 12,
                             4, "\x03\x70\x00\x05\x70\x00\x1e"
                                "\x70\x00\x04", 10,
                             5, "\x03\x00\x02\x00\x07\x00\x01", 7, -1);
    expect(unitverdict(fr, SWASHM_OK, ""));
    static i32 const caps[4][3] = {{7, 30, 1}, {6, 30, 0}, {7, 29, 0}, {}};
    for (i32 i = 0; fr.module && i<4; i++) {
        s->conf.mempages   = (u64)caps[i][0];
        s->conf.tableelems = (u64)caps[i][1];
        expect(!swashm_storetype(s, fr.module, 0, 0) == !caps[i][2]);
    }

    // Another module in the first one's place is not taken for it, one
    // that goes on after the same types neither, for which its map is too
    // short, and one of the same types may as well be the same
    swashm_Type      ti = SWASHM_I64;
    swashm_FuncType *f0 = swashm_importtype(s, m, 0);
    expect(swashm_signature(f0).params[6] == SWASHM_I32);
    expect(unit_mapmod(pa, 40, 1) == m);
    swashm_FuncType *f1 = swashm_importtype(s, m, 0);
    expect(f1 && f1!=f0 && swashm_signature(f1).params[6]==ti);
    expect(unit_mapmod(pa, 45, 0) == m);
    f1 = swashm_importtype(s, m, m->nimports-1);
    TypeMap *longer = *typemapslot(s, m);
    expect(longer && longer!=t && longer->done==61);
    expect(f1 && longer->types[60]==(CanonType *)f1 && !longer->types[61]);
    expect(swashm_importtype(s, m, 0) == f0);
    expect(s->typemaps==t && t->done==56);
    beg = s->region.beg;
    expect(unit_mapmod(pa, 40, 0) == m);
    expect(swashm_importtype(s, m, 0)==f0 && s->region.beg==beg);

    // Many modules, as far as the trie goes: made-up ones, all of these
    // types, each with a map of its own, found again
    static swashm_Module many[300];
    region = swashm_Arena{mem, mem + countof(mem)};
    s      = swashm_newstore(&region, 0);
    b32 ok = 1;
    for (i32 i = 0; i < countof(many); i++) {
        many[i]  = *m;
        many[i].typekey[0] += (u64)(i/3);
        ok &= swashm_storetype(s, many+i, 0, 0) != 0;
    }
    beg = s->region.beg;
    for (i32 i = 0; i < countof(many); i++) {
        TypeMap *c = *typemapslot(s, many+i);
        ok &= c && c->module==(uptr)(many+i) && c->done==1;
        ok &= swashm_storetype(s, many+i, 0, 0) != 0;
    }
    expect(ok && s->ntypes==1 && s->region.beg==beg);
    for (i32 i = 0; i < 128; i++) {         // every bit of a key counts
        many[0].typekey[i/64] ^= (u64)1 << i%64;
        ok &= !*typemapslot(s, many);
        many[0].typekey[i/64] ^= (u64)1 << i%64;
    }
    expect(ok && *typemapslot(s, many));
}

// Two function types of one typehash, found by a search of some 2^32
// tries: type z has 32 params, by z's digits in base 4. A host may take
// each from a module of its own, one loaded in the other's place in one
// store's life, so a module's key has to tell more than that hash does.
// In one module they aren't merged either.
static void unit_typetwins()
{
    static u64 const twins[2] = {0x149d15ee65a3a7eau, 0x20b7e7e0cdf78cdcu};
    char secs[3][1 + 2*35] = {"\x01", "\x01", "\x02"};
    for (i32 k = 0; k < 2; k++) {
        char type[35] = {0x60, 32};
        for (i32 i = 0; i < 32; i++) {
            type[2+i] = (char)(0x7f - (twins[k]>>(2*i) & 3));
        }
        xcpy(secs[k]+1,      type, 35);
        xcpy(secs[2]+1+35*k, type, 35);
    }

    alignas(16) static byte mem[1<<16];
    swashm_Store  *s       = unitstore(mem, countof(mem));
    swashm_Module *m[2]    = {};
    CanonType     *c[2]    = {};
    u64            hash[2] = {};
    for (i32 k = 0; k < 2; k++) {
        m[k] = unitmod(0, 0, 1, secs[k], 1+35, -1).module;
        c[k] = m[k] ? registertype(s, m[k], 0) : 0;
        expect(c[k] && c[k]->nparams==32);
        if (!c[k]) {
            return;
        }
        WordHash rest = {};
        hash[k] = typehash(m[k], 0, &rest);
        b32 own = 1;
        for (i32 i = 0; i < 32; i++) {
            own &= c[k]->vals[i] == 0x7f - (twins[k]>>(2*i) & 3);
        }
        expect(own);
    }
    expect(m[0]==m[1] && hash[0]==hash[1] && s->ntypes==2);

    swashm_Module *both = unitmod(0, 0, 1, secs[2], 1+2*35, -1).module;
    expect(both && both->types[1].canon==1);
    expect(both && registertype(s, both, 1)==c[1]);
    expect(both && registertype(s, both, 0)==c[0] && s->ntypes==2);
}

// A module of nothing but n function types, type i the one that number
// from + i*step stands for, all different, and then the first three of
// them again.
static swashm_Module *unit_nummod(swashm_Arena perm, i32 n, i32 from,
                                  i32 step)
{
    static u8 buf[1<<15];
    UnitMod   b = {buf, 0, countof(buf), 0};
    for (i32 i = 0; i < 8; i++) {
        umbyte(&b, (u8)WASMHDR[i]);
    }
    umbegin(&b, 1);
    umu32(&b, (u32)(n + 3));
    for (i32 i = 0; i < n+3; i++) {
        i32 num = from + i%n*step;
        umbyte(&b, 0x60);
        umbyte(&b, 6);
        for (i32 k = 0; k < 6; k++) {
            umbyte(&b, (u32)(0x7f - (num>>(2*k) & 3)));
        }
        umbyte(&b, 0);
    }
    umend(&b);
    expect(b.len < b.cap);
    swashm_Load r = swashm_load(&perm, swashm_Arena{},
                                swashm_Str{buf, b.len}, 0);
    expect(r.status == SWASHM_OK);
    return r.module;
}

// Instances in one store for the two tests below: of a module of 1,000
// types, twice; of one that has half of those, in the opposite order,
// among types of its own; of the first module loaded again; and of one of
// 100 of its types, numbers 100 to 199, whose last three are its first
// ones again, at the indexes that they have in the first module. The host
// registered three of the types before.
struct UnitTypeOf {
    swashm_Store    *s;
    swashm_Instance *inst[5];
    i64              room[5];   // the region that each left of its plan
};

static UnitTypeOf unit_typeofstore()
{
    enum { PERM = 6<<20 };
    alignas(16) static byte perm[4*PERM];
    alignas(64) static byte mem[4<<20];
    static i32 const mods[4][3] = {
        {1000, 0, 1}, {1000, 1500, -1}, {1000, 0, 1}, {100, 100, 1},
    };
    swashm_Module *l[4] = {};
    for (i32 i = 0; i < 4; i++) {
        swashm_Arena a = {perm + i*PERM, perm + (i+1)*PERM};
        l[i] = unit_nummod(a, mods[i][0], mods[i][1], mods[i][2]);
    }
    swashm_Module *m[5] = {l[0], l[0], l[1], l[2], l[3]};
    swashm_Arena region = {mem, mem + countof(mem)};
    UnitTypeOf   r      = {};
    r.s = swashm_newstore(&region, 0);
    static i32 const nums[3] = {3, 700, 1200};
    for (i32 i = 0; i < 3; i++) {
        swashm_Type p[6];
        for (i32 k = 0; k < 6; k++) {
            p[k] = (swashm_Type)(0x7f - (nums[i]>>(2*k) & 3));
        }
        expect(swashm_newfunctype(r.s, p, 6, 0, 0) != 0);
    }
    swashm_Exec *x = swashm_newexec(r.s, 0);
    for (i32 i = 0; i < 5; i++) {
        u64           plan = m[i] ? planbytes(r.s, m[i]) : 0;
        byte         *beg  = r.s->region.beg;
        swashm_Result res  = swashm_instantiate(x, m[i], 0, 0);
        expect(res.status == SWASHM_OK);
        r.inst[i] = res.instance;
        r.room[i] = (i64)plan - (i64)(r.s->region.beg - beg);
    }
    return r;
}

// swashm_moduletypeof gives a type's first index, as a search from index
// 0 would, or -1, but searches nothing: a type put at index 0 too, where
// it isn't, is still found at its own.
static void unit_moduletypeof()
{
    UnitTypeOf u = unit_typeofstore();
    for (i32 k = 0; k<5 && u.inst[k]; k++) {
        swashm_Instance *inst  = u.inst[k];
        static i32       first[2048];
        for (i32 id = 0; id < u.s->ntypes; id++) {
            first[id] = -1;
        }
        for (i32 i = inst->module->ntypes-1; i >= 0; i--) {
            first[inst->types[i]->id] = i;
        }
        CanonType *zero    = inst->types[0];
        b32        ok      = 1;
        b32        decoyed = 1;
        i32        n       = 0;
        for (i32 id = 0; id < u.s->ntypes; id++) {
            swashm_Type t = cvpublic(VT_CONCRETE | (u64)id<<CV_INDEX);
            ok &= swashm_moduletypeof(inst, t) == first[id];
            ok &= swashm_moduletypeof(inst, t & ~(swashm_Type)SWASHM_NONNULL)
                  == first[id];
            if (first[id] > 0) {
                n++;
                inst->types[0] = u.s->byid[id];
                decoyed &= swashm_moduletypeof(inst, t) == first[id];
                inst->types[0] = zero;
            }
        }
        expect(ok && u.s->ntypes==1501);
        expect(decoyed && n==(k==4 ? 99 : 999));
        expect(k!=4 || inst->types[0]->index==100);     // it's there too
        expect(swashm_moduletypeof(inst, SWASHM_FUNCREF) == -1);
        expect(swashm_moduletypeof(inst, cvpublic(VT_CONCRETE |
                                   (u64)u.s->ntypes<<CV_INDEX)) == -1);
    }
}

// What an instance keeps for that: only the types that the store had
// from the host, or from another module at another index, in space that
// its plan had for registering them, each at most 32 steps into the
// trie, also when their ids share their low bits: one module more has 14
// types of the first one's, 64 apart.
static void unit_foreign()
{
    enum { PERM = 6<<20 };
    alignas(16) static byte perm[PERM];
    UnitTypeOf       u    = unit_typeofstore();
    swashm_Module   *m    = unit_nummod(swashm_Arena{perm, perm+PERM}, 14,
                                        896, -64);
    swashm_Exec     *x    = swashm_newexec(u.s, 0);
    swashm_Instance *last = swashm_instantiate(x, m, 0, 0).instance;
    static i32 const want[6]  = {2, 2, 499, 2, 97, 14};
    static i32 const least[6] = {0, 0, 8, 0, 6, 6};     // the longest path
    static i32 const most[6]  = {1, 1, 12, 1, 9, 12};
    for (i32 k = 0; k < 6; k++) {
        swashm_Instance *inst = k<5 ? u.inst[k] : last;
        expect(inst != 0);
        if (!inst) {
            return;
        }
        i32 n     = 0;
        i32 depth = 0;
        b32 ok    = 1;
        for (i32 i = 0; i < inst->module->ntypes; i++) {
            CanonType *c = inst->types[i];
            if (inst->module->types[i].canon != i) {
                continue;
            } else if (typehint(inst, c) >= 0) {
                ok &= typehint(inst, c)==i && !*foreignslot(inst, c->id);
                continue;
            }
            n++;
            i32 steps = 0;
            i32 e     = inst->foreignroot;
            for (u32 key = c->id; e && inst->foreign[e-1].index!=i;) {
                e = inst->foreign[e-1].child[key & 1];
                key >>= 1;
                steps++;
            }
            ok   &= e != 0;
            depth = steps>depth ? steps : depth;
        }
        expect(ok && n==want[k] && depth>=least[k] && depth<=most[k]);
        expect(k==5 || u.room[k]>=0);
    }

    // It only reads, so it works while a debug hook has the store
    CanonType *c = u.inst[2]->types[999];
    expect(typehint(u.inst[2], c) < 0);
    u.s->magic = M_DEBUGLOCK;
    expect(swashm_moduletypeof(u.inst[2], cvpublic(VT_CONCRETE |
                               (u64)c->id<<CV_INDEX)) == 999);
    u.s->magic = M_STORE;
}

// A module to debug: f(d) declares 10 locals in 6 runs, among 705 that
// are empty, sets some of them, and calls f(d-1), to trap at 0; then a
// function without runs, and one with only an empty one.
static swashm_Module *unit_runsmod()
{
    static char const *const sets =
        "\x20\x00\x41\xe4\x00\x6a\x21\x02"      // local 2 = d + 100
        "\x42\x7b\x21\x03"                      // local 3 = -5
        "\xfd\x0c\x01\x02\x03\x04\x05\x06\x07\x08"
        "\x09\x0a\x0b\x0c\x0d\x0e\x0f\x10\x21\x06"
        "\x20\x00\x21\x0a"                      // local 10 = d
        "\x20\x00\x45\x04\x40\x00\x0b"
        "\x20\x00\x41\x01\x6b\x10\x00\x0b";     // f(d - 1)
    static u8 bodybuf[1<<11];
    UnitMod   c = {bodybuf, 0, countof(bodybuf), 0};
    umu32(&c, 6 + 705);
    for (i32 i = 0; i < 300; i++) {
        umbyte(&c, 0);
        umbyte(&c, VT_I32);
    }
    umbyte(&c, 2);                              // locals 1 and 2
    umbyte(&c, VT_I32);
    for (i32 i = 0; i < 300; i++) {
        umbyte(&c, 0);
        umbyte(&c, i%3==0 ? (u32)VT_I64 : i%3==1 ? (u32)VT_V128
                                                 : (u32)HT_EXTERN);
    }
    umbyte(&c, 1);                              // 3
    umbyte(&c, VT_I64);
    umbyte(&c, 3);                              // 4 to 6
    umbyte(&c, VT_V128);
    for (i32 i = 0; i < 5; i++) {
        umbyte(&c, 0);
        umbyte(&c, VT_F32);
    }
    umbyte(&c, 2);                              // 7 and 8
    umbyte(&c, HT_EXTERN);
    umbyte(&c, 1);                              // 9, a (ref null 0)
    umbyte(&c, 0x63);
    umbyte(&c, 0);
    umbyte(&c, 1);                              // 10
    umbyte(&c, VT_I32);
    for (i32 i = 0; i < 100; i++) {
        umbyte(&c, 0);
        umbyte(&c, VT_I64);
    }
    for (i32 i = 0; i < 8+4+20+4+7+8; i++) {
        umbyte(&c, (u8)sets[i]);
    }

    static u8 buf[1<<12];
    UnitMod   b = {buf, 0, countof(buf), 0};
    for (i32 i = 0; i < 8; i++) {
        umbyte(&b, (u8)WASMHDR[i]);
    }
    umvec(&b, 1, 1, "\x60\x01\x7f\x00", 4);
    umvec(&b, 3, 3, "\x00", 1);
    umvec(&b, 7, 1, "\x01" "f\x00\x00", 4);
    umbegin(&b, 10);
    umu32(&b, 3);
    umu32(&b, (u32)c.len);
    for (iz i = 0; i < c.len; i++) {
        umbyte(&b, bodybuf[i]);
    }
    for (i32 i = 0; i < 8; i++) {
        umbyte(&b, (u8)"\x02\x00\x0b\x04\x01\x00\x7f\x0b"[i]);
    }
    umend(&b);
    expect(c.len<c.cap && b.len<b.cap);
    swashm_LoadConfig conf = {0, SWASHM_LOAD_DEBUG};
    swashm_Arena      perm = {unitperm, unitperm + countof(unitperm)};
    swashm_Load       r    = swashm_load(&perm, swashm_Arena{},
                                         swashm_Str{buf, b.len}, &conf);
    expect(unitverdict(r, SWASHM_OK, ""));
    return r.module;
}

// At the trap, 5 frames of f: how many locals each has, and their types
// and values, all of them or as many as there is room for.
static i32 unit_runshook(void *ctx, swashm_DebugEvent *e)
{
    swashm_Instance  *inst = *(swashm_Instance **)ctx;
    swashm_Module    *m    = inst->module;
    swashm_DebugFrame f[8] = {};
    expect(e->event==SWASHM_EV_FAULT);
    expect(swashm_debugframes(e->exec, f, 8) == 5);
    swashm_Type want[11] = {
        SWASHM_I32, SWASHM_I32, SWASHM_I32, SWASHM_I64, SWASHM_V128,
        SWASHM_V128, SWASHM_V128, SWASHM_EXTERNREF, SWASHM_EXTERNREF,
        swashm_instancetype(inst, 0, 1), SWASHM_I32,
    };
    for (i32 k = 0; k < 5; k++) {
        expect(f[k].debug && f[k].frame.funcidx==0 && f[k].nlocals==11);
        for (i32 cap = 0; cap < 13; cap++) {
            swashm_Val v[13] = {};
            expect(swashm_debuglocals(e->exec, k, v, cap) == 11);
            b32 ok = 1;
            for (i32 i = 0; i < 13; i++) {
                ok &= v[i].type == (i<cap && i<11 ? want[i] : 0);
            }
            expect(ok);
            if (cap >= 11) {
                expect(v[0].as.i32==k && !v[1].as.i32);
                expect(v[2].as.i32==100+k && v[3].as.i64==-5);
                expect(v[4].as.v128.bytes[0]==0 && !v[7].as.ref);
                expect(v[6].as.v128.bytes[0]==1 &&
                       v[6].as.v128.bytes[15]==16);
                expect(!v[8].as.ref && !v[9].as.func && v[10].as.i32==k);
            }
        }
    }
    static i32 const nlocals[3] = {11, 1, 1};
    for (i32 i = 0; i < 3; i++) {
        expect(swashm_debugfunc(m, i).nlocals == nlocals[i]);
    }
    return SWASHM_DEBUG_CONTINUE;
}

// The debug views know a function's locals without decoding its
// declarations, which here are gone by then: a body may have millions of
// empty runs, and a stack thousands of its frames.
static void unit_debugruns()
{
    swashm_Module *m = unit_runsmod();
    if (!m) {
        return;
    }
    alignas(64) static byte mem[1<<16];
    swashm_ExecConfig xc = {};
    xc.stack  = 1<<13;
    xc.frames = 16;
    swashm_Arena     region = {mem, mem + countof(mem)};
    swashm_Store    *s      = swashm_newstore(&region, 0);
    swashm_Exec     *x      = swashm_newexec(s, &xc);
    swashm_Instance *inst   = swashm_instantiate(x, m, 0, 0).instance;
    expect(inst != 0);
    if (!inst) {
        return;
    }
    u8 *decls   = m->debug->bytes + m->debug->body[0];
    u8  keep[2] = {decls[0], decls[1]};
    expect(keep[0]==((711 & 0x7f) | 0x80) && keep[1]==711>>7);
    decls[0] = 0x80;                // no runs, in as many bytes
    decls[1] = 0x00;
    swashm_debughook(x, unit_runshook, &inst);
    swashm_Val    v = vali32(4);
    swashm_Result r = swashm_call(x, swashm_export(inst, cstr("f")).as.func,
                                  &v, 1, 0, 0);
    expect(r.status==SWASHM_TRAP && r.trap==SWASHM_TRAP_UNREACHABLE);
    decls[0] = keep[0];
    decls[1] = keep[1];
}

// What a debug load keeps for that, and that the functions which cost the
// most per byte stay within its bound: tiny ones with a traced parameter,
// hence reference maps, and names kept.
static void unit_debuglocals()
{
    swashm_Module *m = unit_runsmod();
    if (!m) {
        return;
    }
    static LocalRun const want[6] = {
        {VT_I32, 2}, {VT_I64, 1}, {VT_V128, 3}, {VT_EXTERNREF, 2},
        {VT_CONCRETE | (u32)VT_NULLABLE, 1}, {VT_I32, 1},
    };
    DebugLocals *l = m->debug->locals;
    expect(l[0].n==10 && l[0].nruns==6);
    for (i32 k = 0; k<6 && k<l[0].nruns; k++) {
        expect(l[0].runs[k].type==want[k].type && l[0].runs[k].n==want[k].n);
    }
    for (i32 i = 1; i < 3; i++) {
        expect(!l[i].n && !l[i].nruns && !l[i].runs);
    }

    static char const *const bodies[4] = {
        "\x02\x00\x0b", "\x04\x01\x01\x7f\x0b", "\x04\x01\x01\x6f\x0b",
        "\x04\x01\x00\x7f\x0b",
    };
    for (i32 i = 0; i < 4; i++) {
        UnitMod b = {unitbuf, 0, countof(unitbuf), 0};
        for (i32 k = 0; k < 8; k++) {
            umbyte(&b, (u8)WASMHDR[k]);
        }
        umvec(&b, 1, 1, "\x60\x01\x6f\x00", 4);
        umvec(&b, 3, 40000, "\x00", 1);
        umvec(&b, 10, 40000, bodies[i], bodies[i][0]+1);
        umbegin(&b, 0);
        for (i32 k = 0; k < 10; k++) {
            umbyte(&b, (u8)"\x04name\x01\x03\x01\x00\x00"[k]);
        }
        umend(&b);
        expect(b.len < b.cap);
        swashm_LoadConfig conf = {0, SWASHM_LOAD_DEBUG | SWASHM_LOAD_NAMES};
        swashm_Arena      perm = {unitperm, unitperm + countof(unitperm)};
        swashm_Load       r    = swashm_load(&perm, swashm_Arena{},
                                             swashm_Str{b.buf, b.len}, &conf);
        expect(unitverdict(r, SWASHM_OK, ""));
        iz used = perm.beg - unitperm;
        expect(r.module && r.module->funcnames);
        expect(used <= 80*b.len + SWASHM_LOAD_PERM_FIXED);
        expect(80 < SWASHM_LOAD_PERM_PER_BYTE_DEBUG);
    }
}

// A debug view of one frame (dbgframe) finds it as the walk through all
// of them does, in three activations of 41 frames each, the outer two in
// a host call, but doesn't look at the callers that it passes: their
// return addresses are gone while it looks for one in the innermost
// activation.
static i32 unit_walkhost(swashm_Call *c)
{
    swashm_Val   v = vali32(40);
    swashm_Func *f = *(swashm_Func **)c->user;
    return c->exec->depth<3 ? swashm_call(c->exec, f, &v, 1, 0, 0).status
                            : swashm_trap(c, cstr("deep"));
}

static i32 unit_walkhook(void *ctx, swashm_DebugEvent *e)
{
    static DbgFrame all[200];
    swashm_Exec    *x = e->exec;
    DbgWalk         w = {all, 0, countof(all), 0, 0, 0};
    dbgwalk(x, &w);
    expect(w.n == 3*(41 + 1));
    b32 same   = 1;
    b32 direct = 1;
    for (iz k = 0; k < w.n; k++) {
        DbgAt     a    = dbgframe(x, k);
        DbgFrame *want = all + k;
        b32       ok   = a.ok && a.f.host==want->host &&
                         a.f.inst==want->inst && a.f.code==want->code &&
                         a.f.at==want->at && a.f.fp==want->fp &&
                         a.f.above==want->above;
        same &= ok;

        // Frame 0 is the host function, 1 the innermost of Wasm's, and
        // those after it, up to 41, have a record each, from the top
        Frame *top = x->r.rec;
        if (k>2 && k<42) {
            Frame keep[41];
            iz    n = k - 2;
            xcpy(keep, top-n, n*(iz)sizeof(*top));
            for (iz i = 1; i <= n; i++) {
                top[-i].ret = 0;
            }
            a       = dbgframe(x, k);
            direct &= a.ok && a.f.at==want->at && a.f.fp==want->fp &&
                      a.f.above==want->above && a.f.code==want->code;
            xcpy(top-n, keep, n*(iz)sizeof(*top));
        }
    }
    expect(same);
    expect(direct);
    DbgAt none = dbgframe(x, w.n);
    expect(!none.ok);
    *(i32 *)ctx += 1;
    return SWASHM_DEBUG_CONTINUE;
}

static void unit_debugwalk()
{
    // (import "" "" (func (param i32)))
    // (func (export "f") (param i32)
    //   (if (local.get 0)
    //     (then (call 1 (i32.sub (local.get 0) (i32.const 1))))
    //     (else (call 0 (i32.const 0)))))
    swashm_Load r = unitmod(0, SWASHM_LOAD_DEBUG,
        1, "\x01\x60\x01\x7f\x00", 5,
        2, "\x01\x00\x00\x00\x00", 5,
        3, "\x01\x00", 2,
        7, "\x01\x01" "f\x00\x01", 5,
        10, "\x01\x13\x00\x20\x00\x04\x40\x20\x00\x41\x01\x6b\x10\x01\x05"
            "\x41\x00\x10\x00\x0b\x0b", 21, -1);
    expect(unitverdict(r, SWASHM_OK, ""));
    if (!r.module) {
        return;
    }
    alignas(64) static byte mem[1<<16];
    swashm_ExecConfig xc = {};
    xc.stack  = 1<<14;
    xc.frames = 200;
    swashm_Arena     region = {mem, mem + countof(mem)};
    swashm_Store    *s      = swashm_newstore(&region, 0);
    swashm_Exec     *x      = swashm_newexec(s, &xc);
    swashm_Type      p      = SWASHM_I32;
    swashm_Func     *f      = 0;
    swashm_Extern    host   = {};
    host.kind    = SWASHM_EXTERN_FUNC;
    host.as.func = swashm_newfunc(s, swashm_newfunctype(s, &p, 1, 0, 0),
                                  unit_walkhost, &f);
    swashm_Instance *inst = swashm_instantiate(x, r.module, &host, 1).instance;
    expect(inst != 0);
    if (!inst) {
        return;
    }
    f = swashm_export(inst, cstr("f")).as.func;
    i32 hooked = 0;
    swashm_debughook(x, unit_walkhook, &hooked);
    swashm_Val    v   = vali32(40);
    swashm_Result res = swashm_call(x, f, &v, 1, 0, 0);
    expect(res.status==SWASHM_TRAP && streq(res.message, cstr("deep")));
    expect(hooked == 1);
}

static void unit_storeinit()
{
    swashm_Arena   region = storeregion(4<<20);
    swashm_Store  *s      = swashm_newstore(&region, 0);
    swashm_Exec   *x      = swashm_newexec(s, 0);
    if (!s || !x) {
        return;
    }

    // Globals: every constant form, and an imported global's value
    swashm_Module *gm = LOADW(wglobals);
    swashm_ExternType gt = globaltype(SWASHM_I32, 0);
    swashm_Extern gimp = extglobal(swashm_newglobal(s, &gt, vali32(666)));
    swashm_Result r = swashm_instantiate(x, gm, &gimp, 1);
    expect(r.status == SWASHM_OK);
    swashm_Instance *inst = r.instance;
    if (inst) {
        swashm_Extern gi = swashm_export(inst, swashm_str("i32"));
        swashm_Val    v  = swashm_globalget(gi.as.global);
        expect(v.type==SWASHM_I32 && v.as.i32==42);
        v = swashm_globalget(swashm_export(inst, swashm_str("i64")).as.global);
        expect(v.type==SWASHM_I64 && v.as.i64==-1);
        v = swashm_globalget(swashm_export(inst, swashm_str("f32")).as.global);
        expect(v.type==SWASHM_F32 && v.as.f32==0x3fc00000);
        v = swashm_globalget(swashm_export(inst, swashm_str("f64")).as.global);
        expect(v.type==SWASHM_F64 && v.as.f64==0xc002000000000000ull);
        v = swashm_globalget(swashm_export(inst, swashm_str("fref")).as.global);
        expect(v.type==SWASHM_FUNCREF);
        expect(v.as.func==swashm_export(inst, swashm_str("h")).as.func);
        v = swashm_globalget(swashm_export(inst, swashm_str("eref")).as.global);
        expect(v.type==SWASHM_EXTERNREF && !v.as.ref);
        v = swashm_globalget(swashm_export(inst, swashm_str("copy")).as.global);
        expect(v.as.i32 == 666);
        v = swashm_globalget(swashm_export(inst, swashm_str("v128")).as.global);
        expect(v.type==SWASHM_V128);
        expect(v.as.v128.bytes[0]==1 && v.as.v128.bytes[4]==2);
        expect(v.as.v128.bytes[12]==4 && v.as.v128.bytes[13]==0);
        swashm_Global *e = swashm_export(inst, swashm_str("eref")).as.global;
        swashm_Val ev = valtyped(SWASHM_EXTERNREF);
        ev.as.ref = swashm_externref(0);
        expect(swashm_globalset(e, ev)==SWASHM_OK && e->val[0]==2);
    }

    // Too small an exec stack for the initializers: LIMIT
    swashm_ExecConfig small = {};
    small.stack = 8;
    swashm_Exec *xs = swashm_newexec(s, &small);
    r = swashm_instantiate(xs, gm, &gimp, 1);
    expect(r.status == SWASHM_LIMIT);
    expect(streq(r.message, cstr("exec stack too small for initializers")));

    // Segments: elements, data, dropped bits
    swashm_Module *sm = LOADW(wsegments);
    r = swashm_instantiate(x, sm, 0, 0);
    expect(r.status == SWASHM_OK);
    inst = r.instance;
    if (inst) {
        swashm_Table *t = swashm_export(inst, swashm_str("t")).as.table;
        swashm_Func  *a = swashm_export(inst, swashm_str("a")).as.func;
        swashm_Func  *b = swashm_export(inst, swashm_str("b")).as.func;
        expect(!t->elems[0] && !t->elems[3]);
        expect(t->elems[1]==(u64)(uptr)a && t->elems[2]==(u64)(uptr)b);
        swashm_Extern mx    = swashm_export(inst, swashm_str("m"));
        swashm_Str    bytes = swashm_membytes(mx.as.memory);
        expect(bytes.len==(iz)PAGE && !bytes.data[7] && bytes.data[8]=='h');
        expect(bytes.data[12]=='o' && !bytes.data[13]);
        expect(inst->elemdropped[0] == 5);  // active and declarative
        expect(inst->datadropped[0] == 1);
        expect(inst->mem0 == inst->mems[0]);
    }

    // An element segment out of bounds: FAILED, earlier writes stay,
    // no data written
    swashm_Module *eo = LOADW(welemoob);
    swashm_ExternType tt = tabletype(SWASHM_FUNCREF, 3, 0, 0);
    swashm_Table *t = swashm_newtable(s, &tt, valtyped(SWASHM_FUNCREF));
    swashm_ExternType mt = memtype(1, 0, 0);
    swashm_Memory *mem = swashm_newmemory(s, &mt);
    swashm_Extern eimp[2] = {exttable(t), extmemory(mem)};
    r = swashm_instantiate(x, eo, eimp, 2);
    expect(r.status==SWASHM_TRAP && r.trap==SWASHM_TRAP_TABLE);
    expect(streq(r.message, cstr("out of bounds table access")));
    expect(r.instance && swashm_instancestate(r.instance)==SWASHM_FAILED);
    if (r.instance) {
        expect(t->elems[0] == (u64)(uptr)r.instance->funcs[0]);
        expect(!t->elems[2] && !mem->base[0]);
        expect(!swashm_export(r.instance, swashm_str("f")).kind);
        expect(swashm_memoryof(r.instance, 0) == mem);
    }

    // A data segment out of bounds: the earlier one stays
    swashm_Module *dm = LOADW(wdataoob);
    swashm_Extern dimp = extmemory(mem);
    r = swashm_instantiate(x, dm, &dimp, 1);
    expect(r.status==SWASHM_TRAP && r.trap==SWASHM_TRAP_MEMORY);
    expect(streq(r.message, cstr("out of bounds memory access")));
    expect(mem->base[0]=='a' && mem->base[1]=='b' && !mem->base[65535]);
    expect(swashm_instancestate(r.instance) == SWASHM_FAILED);

    // An instance without a memory has the empty one
    swashm_Result rg = swashm_instantiate(x, gm, &gimp, 1);
    expect(rg.instance && rg.instance->mem0==&s->empty);

    // The store's caps
    swashm_Module *lm = LOADW(wlimits);
    swashm_Arena  rl = storeregion(4<<20);
    swashm_Config cl = {};
    cl.mempages = 1;
    swashm_Store *sl = swashm_newstore(&rl, &cl);
    swashm_Exec  *xl = swashm_newexec(sl, 0);
    r = swashm_instantiate(xl, lm, 0, 0);
    expect(r.status == SWASHM_LIMIT);
    expect(streq(r.message, cstr("memory size exceeds the store's limit")));
    swashm_Arena  rl2 = storeregion(4<<20);
    cl.mempages   = 0;
    cl.tableelems = 4;
    swashm_Store *sl2 = swashm_newstore(&rl2, &cl);
    swashm_Exec  *xl2 = swashm_newexec(sl2, 0);
    r = swashm_instantiate(xl2, lm, 0, 0);
    expect(r.status == SWASHM_LIMIT);
    expect(streq(r.message, cstr("table size exceeds the store's limit")));
}

// Out of memory: one comparison decides, and nothing changes. OOM
// injection fails each fallible step in turn.
static void unit_storeoom()
{
    swashm_Module    *add  = LOADW(wadd);
    swashm_Arena      reg  = storeregion(160<<10);
    swashm_Store     *s    = swashm_newstore(&reg, 0);
    swashm_ExecConfig ec   = {};
    ec.stack  = 4096;
    ec.frames = 16;
    swashm_Exec      *x    = swashm_newexec(s, &ec);
    swashm_ExternType mt   = memtype(1, 0, 0);
    expect(swashm_newmemory(s, &mt) && swashm_newmemory(s, &mt));
    byte *beg = s->region.beg;
    byte *end = s->region.end;
    i32   nt  = s->ntypes;
    swashm_Result r = swashm_instantiate(x, add, 0, 0);
    expect(r.status==SWASHM_OOM && !r.instance);
    expect(s->region.beg==beg && s->region.end==end && s->ntypes==nt);

    swashm_Arena  reg2 = storeregion(4<<20);
    swashm_Store *s2   = swashm_newstore(&reg2, 0);
    swashm_Exec  *x2   = swashm_newexec(s2, 0);
    swashm_Module *gm  = LOADW(wglobals);
    swashm_ExternType gt = globaltype(SWASHM_I32, 0);
    swashm_Extern gimp = extglobal(swashm_newglobal(s2, &gt, vali32(1)));
    i32 n = 1;
    for (; n < 20; n++) {
        swashm_Test hooks = {};
        hooks.failafter = n;
        beg = s2->region.beg;
        end = s2->region.end;
        nt  = s2->ntypes;
        swashm_testset(&hooks);
        r = swashm_instantiate(x2, gm, &gimp, 1);
        swashm_testset(0);
        if (r.status == SWASHM_OK) {
            break;
        }
        expect(r.status==SWASHM_OOM && !r.instance);
        expect(s2->region.beg==beg && s2->region.end==end);
        expect(s2->ntypes == nt);
    }
    expect(n>1 && n<20);
}


// Calls, stops, nesting, on patched IR

static void unit_storecall()
{
    swashm_Arena   region = storeregion(4<<20);
    swashm_Store  *s      = swashm_newstore(&region, 0);
    swashm_Exec   *x      = swashm_newexec(s, 0);
    swashm_Module *m      = LOADW(wadd);
    if (!s || !x || !m) {
        return;
    }
    storepatch(m->codes+0, IR_EXIT, 0, 3);  // add: results = arguments
    storepatch(m->codes+3, IR_TRAP, SWASHM_TRAP_UNREACHABLE, 1);
    swashm_Result r = swashm_instantiate(x, m, 0, 0);
    expect(r.status == SWASHM_OK);
    swashm_Instance *inst = r.instance;
    if (!inst) {
        return;
    }
    swashm_Func *add  = swashm_export(inst, swashm_str("add")).as.func;
    swashm_Func *trap = swashm_export(inst, swashm_str("trap")).as.func;
    swashm_Val   args[2] = {vali32(2), vali32(3)};
    swashm_Val   res = {};

    // A completed call: results, fuel, an idle exec at its base
    swashm_setfuel(x, 10);
    r = swashm_call(x, add, args, 2, &res, 1);
    expect(r.status==SWASHM_OK && !r.message.len && r.import==-1);
    expect(res.type==SWASHM_I32 && res.as.i32==2);
    expect(swashm_fuel(x) == 7);
    expect(x->state==EXEC_IDLE && x->r.top==x->stack && x->r.rec==x->recs);
    expect(s->depth==0 && x->depth==0);

    // Misuse
    expect(swashm_call(x, add, args, 1, &res, 1).status == SWASHM_BADCALL);
    expect(swashm_call(x, add, args, 2, &res, 0).status == SWASHM_BADCALL);
    swashm_Val wrong[2] = {vali32(1), valtyped(SWASHM_I64)};
    expect(swashm_call(x, add, wrong, 2, &res, 1).status == SWASHM_BADCALL);
    expect(swashm_call(0, add, args, 2, &res, 1).status == SWASHM_BADCALL);
    expect(swashm_call(x, 0, args, 2, &res, 1).status == SWASHM_BADCALL);

    // Out of fuel at entry: suspended, resumable, need; then resumed
    swashm_setfuel(x, 2);
    res = {};
    r = swashm_call(x, add, args, 2, &res, 1);
    expect(r.status==SWASHM_OUTOFFUEL && r.resumable && r.need==3);
    expect(x->state==EXEC_SUSPENDED && swashm_fuel(x)==2);
    expect(swashm_call(x, add, args, 2, &res, 1).status == SWASHM_BADCALL);
    expect(swashm_instantiate(x, m, 0, 0).status == SWASHM_BADCALL);
    r = swashm_resume(x);
    expect(r.status==SWASHM_OUTOFFUEL && r.resumable);
    swashm_setfuel(x, 10);
    r = swashm_resume(x);
    expect(r.status==SWASHM_OK && res.as.i32==2 && swashm_fuel(x)==7);
    expect(x->state == EXEC_IDLE);
    expect(swashm_resume(x).status == SWASHM_BADCALL);

    // The raw interface, also across a stop
    u64 slots[2] = {20, 30};
    r = swashm_callraw(x, add, slots, 2);
    expect(r.status==SWASHM_OK && slots[0]==20);
    expect(swashm_callraw(x, add, slots, 1).status == SWASHM_BADCALL);
    swashm_setfuel(x, 0);
    slots[0] = 21;
    r = swashm_callraw(x, add, slots, 2);
    expect(r.status==SWASHM_OUTOFFUEL && r.resumable);
    slots[0] = 0;
    swashm_setfuel(x, 3);
    r = swashm_resume(x);
    expect(r.status==SWASHM_OK && slots[0]==21 && !swashm_fuel(x));

    // An interrupt stops at the next refuel and is cleared
    swashm_setfuel(x, 100);
    swashm_interrupt(x);
    r = swashm_call(x, add, args, 2, &res, 1);
    expect(r.status==SWASHM_INTERRUPTED && r.resumable && !x->interrupt);
    r = swashm_resume(x);
    expect(r.status == SWASHM_OK);

    // Abandoning a stopped call
    swashm_setfuel(x, 0);
    r = swashm_call(x, add, args, 2, &res, 1);
    expect(r.status == SWASHM_OUTOFFUEL);
    swashm_abandon(x);
    expect(x->state==EXEC_IDLE && x->r.top==x->stack);
    expect(swashm_resume(x).status == SWASHM_BADCALL);
    swashm_setfuel(x, 100);

    // A trap: its code and message, the frames gone, a backtrace
    r = swashm_call(x, trap, 0, 0, 0, 0);
    expect(r.status==SWASHM_TRAP && r.trap==SWASHM_TRAP_UNREACHABLE);
    expect(streq(r.message, cstr("unreachable")) && !r.resumable);
    expect(x->state==EXEC_IDLE && x->r.rec==x->recs);
    swashm_Frame frames[4] = {};
    expect(swashm_backtrace(x, frames, 4) == 1);
    expect(frames[0].func==trap && frames[0].instance==inst);
    expect(frames[0].funcidx==3 && frames[0].offset==-1);
    expect(swashm_backtrace(x, frames, 0) == 1);

    // Exhaustion: a frame larger than the stack
    swashm_ExecConfig small = {};
    small.stack = 16;
    swashm_Exec *xs = swashm_newexec(s, &small);
    r = swashm_call(xs, add, args, 2, &res, 1);
    expect(r.status==SWASHM_EXHAUSTED && !r.resumable);
    expect(streq(r.message, cstr("call stack exhausted")));
    small.stack = 8;
    swashm_Exec *xt = swashm_newexec(s, &small);
    r = swashm_call(xt, add, args, 2, &res, 1);  // no room for arguments
    expect(r.status == SWASHM_EXHAUSTED);

    // The store's reentry depth
    s->depth = s->conf.reentry;
    r = swashm_call(x, add, args, 2, &res, 1);
    expect(r.status==SWASHM_EXHAUSTED && x->state==EXEC_IDLE);
    s->depth = 0;

    // A nested call, as from a host function called from the stub:
    // the outer registers come back whatever the outcome
    swashm_Func *hf = swashm_newfunc(s, storetype(s, ":"), unit_hostnop, 0);
    Regs outer = {};
    outer.ip     = x->stub;
    outer.fp     = x->stack;
    outer.rec    = x->recs;
    outer.inst   = &s->hostinst;
    outer.top    = x->stack + 4;
    outer.target = hf;
    x->r     = outer;
    x->state = EXEC_RUNNING;
    x->depth = 1;
    s->depth = 1;
    r = swashm_call(x, add, args, 2, &res, 1);
    expect(r.status==SWASHM_OK && res.as.i32==2);
    expect(x->state==EXEC_RUNNING && x->depth==1 && s->depth==1);
    expect(x->r.top==outer.top && x->r.ip==outer.ip && x->r.target==hf);
    expect(x->stack[4] == 2);              // the nested frame's base
    expect(x->acts[0].host == hf);
    swashm_setfuel(x, 0);
    r = swashm_call(x, add, args, 2, &res, 1);
    expect(r.status==SWASHM_OUTOFFUEL && !r.resumable);
    expect(x->state==EXEC_RUNNING && x->r.top==outer.top && x->depth==1);
    swashm_setfuel(x, 100);
    r = swashm_call(x, trap, 0, 0, 0, 0);
    expect(r.status==SWASHM_TRAP && x->r.rec==outer.rec);
    expect(swashm_backtrace(x, frames, 4) == 2);
    expect(frames[0].func==trap && frames[1].func==hf);
    expect(frames[1].funcidx==-1 && !frames[1].instance);
    x->depth = 0;
    s->depth = 0;
    x->state = EXEC_IDLE;
    execreset(x);

    // A start function runs at instantiation, through the stub
    swashm_setfuel(x, 100);
    swashm_Module *sm = LOADW(wstart);
    storepatch(sm->codes+0, IR_EXIT, 0, 1);
    r = swashm_instantiate(x, sm, 0, 0);
    expect(r.status==SWASHM_OK && r.instance);
    expect(swashm_instancestate(r.instance) == SWASHM_READY);
    expect(swashm_fuel(x) == 99);

    // A stopped start leaves the instance initializing until resumed
    swashm_setfuel(x, 0);
    r = swashm_instantiate(x, sm, 0, 0);
    expect(r.status==SWASHM_OUTOFFUEL && r.resumable && r.instance);
    swashm_Instance *si = r.instance;
    expect(swashm_instancestate(si)==SWASHM_INITIALIZING);
    expect(x->starting==si && !swashm_export(si, swashm_str("m")).kind);
    expect(swashm_memoryof(si, 0) != 0);
    swashm_setfuel(x, 5);
    r = swashm_resume(x);
    expect(r.status==SWASHM_OK && r.instance==si && !x->starting);
    expect(swashm_instancestate(si)==SWASHM_READY);
    expect(swashm_export(si, swashm_str("m")).kind == SWASHM_EXTERN_MEMORY);

    // or abandoned, which fails it
    swashm_setfuel(x, 0);
    r = swashm_instantiate(x, sm, 0, 0);
    swashm_abandon(x);
    expect(swashm_instancestate(r.instance)==SWASHM_FAILED && !x->starting);

    // A trapping start fails the instance
    swashm_setfuel(x, 100);
    storepatch(sm->codes+0, IR_TRAP, SWASHM_TRAP_UNREACHABLE, 1);
    r = swashm_instantiate(x, sm, 0, 0);
    expect(r.status==SWASHM_TRAP && r.trap==SWASHM_TRAP_UNREACHABLE);
    expect(r.instance && swashm_instancestate(r.instance)==SWASHM_FAILED);
    expect(x->state==EXEC_IDLE && !x->starting);

    // A host function as start, through callhost
    swashm_Module *hm  = LOADW(whoststart);
    swashm_Extern  him = extfunc(hf);
    unit_hostcalls = 0;
    r = swashm_instantiate(x, hm, &him, 1);
    expect(r.status==SWASHM_OK && unit_hostcalls==1);
    expect(r.instance && swashm_instancestate(r.instance)==SWASHM_READY);

    // Host imports match by canonical type, in import order
    swashm_Module *hw = LOADW(whost);
    swashm_Func   *ii = swashm_newfunc(s, storetype(s, "i:i"), unit_hostnop, 0);
    swashm_Extern  hims[2] = {extfunc(hf), extfunc(hf)};
    r = swashm_instantiate(x, hw, hims, 2);
    expect(r.status==SWASHM_LINKERR && r.import==0 && !r.instance);
    expect(streq(r.message, cstr("incompatible import type")));
    hims[0] = extfunc(ii);
    r = swashm_instantiate(x, hw, hims, 2);
    expect(r.status==SWASHM_OK && r.instance);
    expect(swashm_instancestate(r.instance) == SWASHM_READY);
    expect(r.instance->funcs[0]==ii && r.instance->funcs[1]==hf);

    // Host-side trap text and fuel, through a swashm_Call
    swashm_Call call = {};
    call.exec = x;
    expect(swashm_trap(&call, swashm_str("boom")) == SWASHM_TRAP);
    expect(x->trap==SWASHM_TRAP_HOST && x->msglen==4);
    swashm_Result tr = runresult(x, SWASHM_TRAP);
    expect(tr.trap==SWASHM_TRAP_HOST && streq(tr.message, cstr("boom")));
    swashm_setfuel(x, 10);
    expect(swashm_charge(&call, 4)==SWASHM_OK && swashm_fuel(x)==6);
    expect(swashm_charge(&call, 7)==SWASHM_OUTOFFUEL && x->need==7);
    expect(swashm_fuel(x)==6 && swashm_charge(&call, -1)==SWASHM_BADCALL);
    static u8 longmsg[300];
    expect(swashm_trap(&call, swashm_Str{longmsg, 300}) == SWASHM_TRAP);
    expect(x->msglen == 255);
}

// v128 through host function slots: two slots per v128 holding its
// 16-byte little-endian image, in either byte order of the host

static i32 unit_v128bad;

// (v128 i32 v128) -> (i32 v128): a, i, b in slots 0-1, 2, 3-4; results
// i+1 in slot 0 and b-a bytewise in slots 1-2
static int unit_hostv128(swashm_Call *call)
{
    unit_hostcalls++;
    if (call->nparams!=5 || call->nresults!=3) {
        unit_v128bad++;
        return SWASHM_OK;
    }
    u8 a[16], b[16], d[16];
    __builtin_memcpy(a, call->slots+0, 16);
    u32 i = (u32)call->slots[2];
    __builtin_memcpy(b, call->slots+3, 16);
    for (i32 k = 0; k < 16; k++) {
        unit_v128bad += a[k]!=k+1 || b[k]!=0xf0+k;
        d[k] = (u8)(b[k] - a[k]);
    }
    call->slots[0] = i + 1;
    __builtin_memcpy(call->slots+1, d, 16);
    return SWASHM_OK;
}

static void unit_storev128()
{
    swashm_Arena   region = storeregion(1<<20);
    swashm_Store  *s      = swashm_newstore(&region, 0);
    swashm_Exec   *x      = swashm_newexec(s, 0);
    if (!s || !x) {
        return;
    }
    swashm_Func *h = swashm_newfunc(s, storetype(s, "viv:iv"),
                                    unit_hostv128, 0);
    expect(h != 0);

    swashm_Val args[3] = {valtyped(SWASHM_V128), vali32(41),
                          valtyped(SWASHM_V128)};
    for (i32 k = 0; k < 16; k++) {
        args[0].as.v128.bytes[k] = (u8)(k + 1);
        args[2].as.v128.bytes[k] = (u8)(0xf0 + k);
    }
    swashm_Val out[2] = {};
    unit_hostcalls = unit_v128bad = 0;
    swashm_Result r = swashm_call(x, h, args, 3, out, 2);
    expect(r.status==SWASHM_OK && unit_hostcalls==1 && !unit_v128bad);
    expect(out[0].type==SWASHM_I32 && out[0].as.i32==42);
    expect(out[1].type == SWASHM_V128);
    b32 ok = 1;
    for (i32 k = 0; k < 16; k++) {
        ok &= out[1].as.v128.bytes[k] == 0xef;
    }
    expect(ok);

    // The raw interface: max(5, 3) slots, no fewer
    u64 slots[5] = {};
    __builtin_memcpy(slots+0, args[0].as.v128.bytes, 16);
    slots[2] = 9;
    __builtin_memcpy(slots+3, args[2].as.v128.bytes, 16);
    expect(swashm_callraw(x, h, slots, 4).status == SWASHM_BADCALL);
    expect(unit_hostcalls == 1);
    r = swashm_callraw(x, h, slots, 5);
    expect(r.status==SWASHM_OK && unit_hostcalls==2 && !unit_v128bad);
    expect(slots[0] == 10);
    u8 d[16];
    __builtin_memcpy(d, slots+1, 16);
    ok = 1;
    for (i32 k = 0; k < 16; k++) {
        ok &= d[k] == 0xef;
    }
    expect(ok);
}

// Extended constants at instantiation (§8.1 phase 3): wrapping, own
// globals, table initializers, offsets, and initializers 100k deep on
// the exec's slots, which must hold m->constdepth of them.
static void unit_storeextconst()
{
    swashm_Arena   region = storeregion(4<<20);
    swashm_Store  *s      = swashm_newstore(&region, 0);
    swashm_Exec   *x      = swashm_newexec(s, 0);
    swashm_Module *m      = LOADW(wextconst);
    if (!s || !x || !m) {
        return;
    }
    swashm_ExternType gt  = globaltype(SWASHM_I32, 0);
    swashm_Global    *g   = swashm_newglobal(s, &gt, vali32(10));
    swashm_Extern     imp = extglobal(g);
    swashm_Result     r   = swashm_instantiate(x, m, &imp, 1);
    expect(r.status == SWASHM_OK);
    swashm_Instance *inst = r.instance;
    if (inst) {
        expect(inst->globals[1]->val[0] == 33);
        expect(inst->globals[2]->val[0] == ~(u64)0);
        expect(inst->globals[3]->val[0] == 28);
        swashm_Table *t = inst->tables[0];
        expect(t->size == 2);
        expect(t->elems[0] == (u64)(uptr)inst->funcs[0]);
        expect(t->elems[1] == (u64)(uptr)inst->funcs[0]);
        expect(inst->mems[0]->base[30]==0xaa && !inst->mems[0]->base[29]);
    }

    // 100k values deep: the default exec holds them, a small one is LIMIT
    UnitMod     b  = unit_vconstmod(100000, 1);
    swashm_Load ld = unitload((char *)b.buf, b.len);
    if (!ld.module) {
        return;
    }
    r = swashm_instantiate(x, ld.module, 0, 0);
    expect(r.status == SWASHM_OK);
    expect(r.instance && r.instance->globals[0]->val[0]==100000);
    swashm_ExecConfig small = {};
    small.stack = 8*100000 - 8;
    swashm_Exec *xs = swashm_newexec(s, &small);
    r = swashm_instantiate(xs, ld.module, 0, 0);
    expect(r.status == SWASHM_LIMIT);
    expect(streq(r.message, cstr("exec stack too small for initializers")));

    // 100k operations long, wrapping
    b  = unit_vconstmod(100000, 0);
    ld = unitload((char *)b.buf, b.len);
    if (!ld.module) {
        return;
    }
    u32 want = 1;
    for (i32 i = 0; i < 100000; i++) {
        want *= 3;
    }
    r = swashm_instantiate(xs, ld.module, 0, 0);
    expect(r.status == SWASHM_OK);
    expect(r.instance && r.instance->globals[0]->val[0]==want);

    // A valid module of about 400 KB reaches the default stack (§8.1,
    // phase 1 item 5): its exact capacity in slots instantiates, one
    // more is LIMIT
    i32 full = (i32)(SWASHM_DEFSTACK / (iz)sizeof(u64));
    expect(full == 131072);
    b  = unit_vconstmod(full, 1);
    ld = unitload((char *)b.buf, b.len);
    if (!ld.module) {
        return;
    }
    expect(b.len < 400000);
    r = swashm_instantiate(x, ld.module, 0, 0);
    expect(r.status == SWASHM_OK);
    expect(r.instance && r.instance->globals[0]->val[0]==(u64)full);
    b  = unit_vconstmod(full+1, 1);
    ld = unitload((char *)b.buf, b.len);
    if (!ld.module) {
        return;
    }
    expect(b.len < 400000);
    r = swashm_instantiate(x, ld.module, 0, 0);
    expect(r.status == SWASHM_LIMIT);
    expect(streq(r.message, cstr("exec stack too small for initializers")));
}


// M7: i64 memories and tables through the API, the caps that keep sizes
// from wrapping, and instantiation with i64 segment offsets (§11.4). A
// 2.0 module stands in for a memory64 one, its limits and offsets
// patched, which is what module.cpp gives instantiation for one.

// A constant expression of i64.const v.
static ConstExpr storeconst64(u8 *buf, i64 v)
{
    i32 n = 0;
    buf[n++] = 0x42;
    for (b32 more = 1; more;) {
        u8 b = (u8)(v & 0x7f);
        v >>= 7;
        more = !((v==0 && !(b&0x40)) || (v==-1 && (b&0x40)));
        buf[n++] = (u8)(b | (more ? 0x80 : 0));
    }
    buf[n++] = 0x0b;
    ConstExpr e = {};
    e.beg   = buf;
    e.len   = n;
    e.depth = 1;
    return e;
}

static void unit_storem7()
{
    swashm_Arena      region = storeregion(1<<20);
    swashm_Config     conf   = {};
    swashm_ExecConfig xc     = {};
    conf.mempages   = 6;
    conf.tableelems = 100;
    xc.stack        = 4096;
    xc.frames       = 16;
    swashm_Store *s = swashm_newstore(&region, &conf);
    swashm_Exec  *x = swashm_newexec(s, &xc);
    expect(s && x);
    if (!s || !x) {
        return;
    }
    expect(x->calli64 && x->calli64!=x->calli);     // for callhostfn
    expect(x->tcalli64 && x->tcalli64!=x->tcalli);

    // i64 memories: 2^48 pages for the type, mempages for the store, the
    // result and the type report ADDR64
    swashm_ExternType mt = memtype(1, 3, 1);
    mt.flags |= SWASHM_ADDR64;
    swashm_Memory *m = swashm_newmemory(s, &mt);
    expect(m && m->flags==(SWASHM_HASMAX|SWASHM_ADDR64) && m->max==3*PAGE);
    if (m) {
        expect(swashm_memgrow(m, 2)==1 && m->size==3*PAGE);
        expect(swashm_memgrow(m, 1) == -1);
        swashm_ExternType et = swashm_externtype(extmemory(m));
        expect(et.flags==(SWASHM_HASMAX|SWASHM_ADDR64) && et.min==3);
    }
    mt = memtype(1, 70000, 1);
    expect(!swashm_newmemory(s, &mt));      // i32: 2^16 pages
    mt.flags |= SWASHM_ADDR64;
    m = swashm_newmemory(s, &mt);
    expect(m && m->max==6*PAGE);            // mempages
    mt = memtype(1, (1ull<<48)+1, 1);
    mt.flags |= SWASHM_ADDR64;
    expect(!swashm_newmemory(s, &mt));
    mt = memtype(1, 1ull<<48, 1);
    mt.flags |= SWASHM_ADDR64;
    expect(swashm_newmemory(s, &mt) != 0);
    mt = memtype(7, 0, 0);
    mt.flags |= SWASHM_ADDR64;
    expect(!swashm_newmemory(s, &mt));      // past mempages
    mt.flags = 1<<2;
    expect(!swashm_newmemory(s, &mt));

    // A byte max never wraps, whatever mempages says
    swashm_Store big = *s;
    big.conf.mempages = ~0ull;
    Limits lim = {0, 0, SWASHM_ADDR64};
    expect(memmax(&big, lim) == ((1ull<<48) - 1)*PAGE);
    lim.flags |= SWASHM_HASMAX;
    lim.max    = 1ull<<48;
    expect(memmax(&big, lim) == ((1ull<<48) - 1)*PAGE);
    lim.max    = 5;
    expect(memmax(&big, lim) == 5*PAGE);
    lim = Limits{0, 0, 0};
    expect(memmax(&big, lim) == 65536*PAGE);

    // i64 tables: any u64 max, but never 2^32 elements
    swashm_ExternType tt = tabletype(SWASHM_FUNCREF, 2, 1ull<<40, 1);
    expect(!swashm_newtable(s, &tt, valtyped(SWASHM_FUNCREF)));
    tt.flags |= SWASHM_ADDR64;
    swashm_Table *t = swashm_newtable(s, &tt, valtyped(SWASHM_FUNCREF));
    expect(t && t->max==100 && (t->flags & SWASHM_ADDR64));
    if (t) {
        swashm_ExternType et = swashm_externtype(exttable(t));
        expect(et.flags==(SWASHM_HASMAX|SWASHM_ADDR64) && et.max==1ull<<40);
    }
    tt = tabletype(SWASHM_FUNCREF, 1ull<<32, 0, 0);
    tt.flags |= SWASHM_ADDR64;
    expect(!swashm_newtable(s, &tt, valtyped(SWASHM_FUNCREF)));
    big.conf.tableelems = ~0ull;
    lim = Limits{0, 0, SWASHM_ADDR64};
    expect(tablemax(&big, lim) == 0xffffffff);
    lim = Limits{0, 1ull<<40, SWASHM_ADDR64|SWASHM_HASMAX};
    expect(tablemax(&big, lim) == 0xffffffff);

    // Instantiation: a table of 2^32 elements is refused whatever the cap
    swashm_Module *lm = LOADW(wlimits);
    lm->tables[0].lim.min = 1ull<<32;
    swashm_Arena  rl = storeregion(64<<10);
    swashm_Config cl = {};
    cl.tableelems = ~0ull;
    swashm_Store *sl = swashm_newstore(&rl, &cl);
    swashm_Exec  *xl = swashm_newexec(sl, &xc);
    swashm_Result r  = swashm_instantiate(xl, lm, 0, 0);
    expect(r.status == SWASHM_LIMIT);
    expect(streq(r.message, cstr("table size exceeds the store's limit")));

    // Data segments into an i64 memory take u64 offsets: 2^32 is out of
    // bounds, where a 32-bit read would find 0; address types must match
    u8 c1[16], c2[16];
    swashm_Module *dm = LOADW(wdataoob);
    dm->mems[0].flags |= SWASHM_ADDR64;
    dm->datas[0].offset = storeconst64(c1, 1);
    dm->datas[1].offset = storeconst64(c2, 1ll<<32);
    mt = memtype(1, 0, 0);
    swashm_Memory *m32 = swashm_newmemory(s, &mt);
    mt.flags |= SWASHM_ADDR64;
    swashm_Memory *m64 = swashm_newmemory(s, &mt);
    swashm_Extern imp = extmemory(m32);
    r = swashm_instantiate(x, dm, &imp, 1);
    expect(r.status == SWASHM_LINKERR);
    imp = extmemory(m64);
    r = swashm_instantiate(x, dm, &imp, 1);
    expect(r.status==SWASHM_TRAP && r.trap==SWASHM_TRAP_MEMORY);
    expect(m64 && m64->base[1]=='a' && m64->base[2]=='b' && !m64->base[0]);
    dm->datas[1].offset = storeconst64(c2, 65533);
    r = swashm_instantiate(x, dm, &imp, 1);
    expect(r.status == SWASHM_OK);
    expect(m64 && m64->base[65533]=='x' && m64->base[65535]=='z');
    dm->datas[1].offset = storeconst64(c2, -1);
    r = swashm_instantiate(x, dm, &imp, 1);
    expect(r.status==SWASHM_TRAP && r.trap==SWASHM_TRAP_MEMORY);

    // Element segments into an i64 table likewise
    swashm_Module *eo = LOADW(welemoob);
    eo->tables[0].lim.flags |= SWASHM_ADDR64;
    eo->elems[1].offset = storeconst64(c2, (1ll<<32) + 1);
    eo->elems[0].offset = storeconst64(c1, 0);
    tt = tabletype(SWASHM_FUNCREF, 3, 0, 0);
    tt.flags |= SWASHM_ADDR64;
    swashm_Table *t64 = swashm_newtable(s, &tt, valtyped(SWASHM_FUNCREF));
    swashm_Extern eimp[2] = {exttable(t64), extmemory(m32)};
    r = swashm_instantiate(x, eo, eimp, 2);
    expect(r.status==SWASHM_TRAP && r.trap==SWASHM_TRAP_TABLE);
    expect(t64 && t64->elems[0] && !t64->elems[1]);
    eo->elems[1].offset = storeconst64(c2, 1);
    r = swashm_instantiate(x, eo, eimp, 2);
    expect(r.status == SWASHM_OK);
    expect(t64 && t64->elems[1] && t64->elems[2]);
    eimp[0] = exttable(t);                  // i64, but 2 elements of 3
    r = swashm_instantiate(x, eo, eimp, 2);
    expect(r.status == SWASHM_LINKERR);
}

// M7: hooks and instantiation with huge memory64 limits. A hook sees
// only sizes that fit an iz, a max of whole pages, and size <= max, even
// when mempages leaves the type's 2^48 pages as the only cap; a grow
// past an iz fails as -1 instead. A strict hook counts any other call.
struct StrictHook {
    byte buf[2<<16];
    i32  calls;
    i32  bad;
    iz   lastmax;
};
static StrictHook unit_stricthook;

static void *stricthook(void *ctx, void *ptr, iz old, iz size, iz max)
{
    StrictHook *h = (StrictHook *)ctx;
    h->calls++;
    h->lastmax = max;
    if (old<0 || size<0 || max<0 || size>max || old>max ||
        old%(iz)PAGE || size%(iz)PAGE || max%(iz)PAGE) {
        h->bad++;
    }
    if ((ptr && !size) || size>countof(h->buf)) {  // a signed check, as
        return 0;                                  //   the contract allows
    }
    return ptr ? ptr : h->buf;
}

// Three own i64 memories of 2^47-1, 2^47-1 and 2 pages: their bytes sum
// to 2^64 + 2^17, past a u64.
static u8 wmemwrap[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x05, 0x13, 0x03, 0x04,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x1f, 0x04, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0x1f, 0x04, 0x02,
};

static void unit_storem7hook()
{
    StrictHook   *h      = &unit_stricthook;
    swashm_Arena  region = storeregion(256<<10);
    swashm_Config conf   = {};
    conf.mempages = ~0ull;
    conf.alloc    = stricthook;
    conf.allocctx = h;
    swashm_Store *s = swashm_newstore(&region, &conf);
    expect(s != 0);
    if (!s) {
        return;
    }
    iz top = (iz)((u64)maxsize()/PAGE*PAGE);

    swashm_ExternType mt = memtype(0, 0, 0);
    mt.flags |= SWASHM_ADDR64;
    swashm_Memory *m = swashm_newmemory(s, &mt);
    expect(m && h->calls==1 && h->lastmax==top);
    if (m) {
        expect(swashm_memgrow(m, 1ull<<47) == -1);  // 2^63 bytes
        expect(swashm_memgrow(m, (u64)top/PAGE + 1) == -1);
        expect(swashm_memgrow(m, 1)==0 && m->size==PAGE);
        expect(swashm_memgrow(m, (u64)top/PAGE) == -1);
        expect(swashm_memgrow(m, 2) == -1);         // the hook's refusal
        expect(m->size == PAGE);
        swashm_Str b = swashm_membytes(m);
        expect(b.len == (iz)PAGE);
    }
    swashm_release(s);
    expect(h->calls==4 && h->lastmax==top);
    expect(!h->bad);

    // The plan saturates instead of wrapping, so instantiation is OOM
    // with nothing taken, never a sizing check that passes
    swashm_Module *mm = LOADW(wmemwrap);
    expect(mm && mm->nmems==3);
    swashm_Arena      rw = storeregion(256<<10);
    swashm_Config     cw = {};
    swashm_ExecConfig xc = {};
    cw.mempages = ~0ull;
    xc.stack    = 4096;
    xc.frames   = 16;
    swashm_Store *sw = swashm_newstore(&rw, &cw);
    swashm_Exec  *xw = swashm_newexec(sw, &xc);
    expect(sw && xw);
    if (!mm || !sw || !xw) {
        return;
    }
    expect(planbytes(sw, mm) == ~(u64)0);
    byte *beg = sw->region.beg;
    byte *end = sw->region.end;
    swashm_Result r = swashm_instantiate(xw, mm, 0, 0);
    expect(r.status == SWASHM_OOM);
    expect(sw->region.beg==beg && sw->region.end==end);
}


// M9 (§11.6): typed function references at the store's boundary

// Register a function type of the given values in s as a module's
// (sub final? $super (func ...)) is: a host-form singleton group whose
// declared supertype comes through the map, non-final unless final.
// Values may hold CV_REC, a reference into the group itself.
static CanonType *storesub(swashm_Store *s, CanonType *super, b32 final,
                           u64 *vals, i32 nparams, i32 nresults)
{
    CanonType *map[2] = {0, super};
    DefType    d      = {};
    d.kind     = DT_FUNC;
    d.final    = (u8)final;
    d.ngroup   = 1;
    d.super    = super ? 1 : -1;
    d.nparams  = nparams;
    d.nresults = nresults;
    CanonForm f = {};
    f.n    = 1;
    f.host = &d;
    f.vals = vals;
    f.map  = map;
    u64         h      = canonhash(&f).hash;
    i64         budget = 1<<16;
    CanonType **slot   = canonslot(s, &f, h, &budget);
    return *slot ? *slot : canonnew(s, &f, h, slot);
}

static u64 storecv(CanonType *t, b32 nullable)
{
    return VT_CONCRETE | (u64)t->id<<CV_INDEX |
           (nullable ? (u64)VT_NULLABLE : 0);
}

// The words unit_hostm9res returns, one per result slot.
static u64 unit_m9res[6];

static int unit_hostm9res(swashm_Call *call)
{
    unit_hostcalls++;
    for (i32 i = 0; i < call->nresults; i++) {
        call->slots[i] = unit_m9res[i];
    }
    return SWASHM_OK;
}

// callhostfn's result check through a call (M9 fix embed r2): its own
// loop zero-extends numbers up to the first reference result, then
// hands the rest, from that result and slot on, to hostresults, which
// checks the references, concrete ones by subtyping, and zero-extends
// the numbers after them. fb's type is a subtype of a, fc's is not; fr
// returns (ref $r), a reference into its own rec group.
static void unit_storem9results(swashm_Store *s, CanonType *a,
                                swashm_Func *fb, swashm_Func *fc,
                                swashm_Func *fr)
{
    swashm_ExecConfig xc = {};          // within the store's 256 KiB
    xc.stack  = 4<<10;
    xc.frames = 16;
    swashm_Exec *x = swashm_newexec(s, &xc);
    expect(x != 0);
    if (!x) {
        return;
    }
    u64 dirty = 0xdeadbeef00000000u;
    u64 wb = (u64)(uptr)fb, wc = (u64)(uptr)fc, wr = (u64)(uptr)fr;

    // (func (result i32 v128 (ref $a) i32 f32)): slots 0, 1-2, 3, 4, 5
    u64 v1[5] = {VT_I32, VT_V128, storecv(a, 0), VT_I32, VT_F32};
    CanonType *t1 = storesub(s, 0, 1, v1, 0, 5);
    // (func (result (ref null $a) i32))
    u64 v2[2] = {storecv(a, 1), VT_I32};
    CanonType *t2 = storesub(s, 0, 1, v2, 0, 2);
    expect(t1 && t2);
    if (!t1 || !t2) {
        return;
    }
    swashm_Func *h1 = swashm_newfunc(s, (swashm_FuncType *)t1,
                                     unit_hostm9res, 0);
    swashm_Func *h2 = swashm_newfunc(s, (swashm_FuncType *)t2,
                                     unit_hostm9res, 0);
    expect(h1 && h2);
    if (!h1 || !h2) {
        return;
    }

    u64 good[6] = {dirty|1, dirty|2, dirty|3, wb, dirty|4, dirty|5};
    __builtin_memcpy(unit_m9res, good, sizeof(good));
    u64 slots[6] = {};
    swashm_Result r = swashm_callraw(x, h1, slots, 6);
    expect(r.status == SWASHM_OK);
    expect(slots[0]==1 && slots[1]==(dirty|2) && slots[2]==(dirty|3));
    expect(slots[3]==wb && slots[4]==4 && slots[5]==5);

    // No reference at all: callhostfn's own loop runs to the end,
    // zero-extending through hostzext (fix embed r3), its whole-slot
    // load. (func (result f32 v128 i64 i32 i32)): slots 0, 1-2, 3, 4, 5
    u64 vn[5] = {VT_F32, VT_V128, VT_I64, VT_I32, VT_I32};
    CanonType   *tn = storesub(s, 0, 1, vn, 0, 5);
    swashm_Func *hn = tn ? swashm_newfunc(s, (swashm_FuncType *)tn,
                                          unit_hostm9res, 0) : 0;
    expect(hn != 0);
    if (!hn) {
        return;
    }
    u64 nums[6] = {dirty|0x3f800000, dirty|2, dirty|3, dirty|4,
                   0xffffffff00000000u, dirty|0xffffffff};
    __builtin_memcpy(unit_m9res, nums, sizeof(nums));
    r = swashm_callraw(x, hn, slots, 6);
    expect(r.status == SWASHM_OK);
    expect(slots[0]==0x3f800000 && slots[1]==(dirty|2));
    expect(slots[2]==(dirty|3) && slots[3]==(dirty|4));
    expect(slots[4]==0 && slots[5]==0xffffffff);

    // a reference of another type, or null where non-nullable, traps
    u64 bad[2] = {wc, 0};
    for (i32 i = 0; i < countof(bad); i++) {
        unit_m9res[3] = bad[i];
        r = swashm_callraw(x, h1, slots, 6);
        expect(r.status==SWASHM_TRAP && r.trap==SWASHM_TRAP_HOST);
        expect(streq(r.message,
                     cstr("host function returned an invalid reference")));
    }

    // the first result a reference: null passes where nullable, and
    // the i32 after it is still zero-extended
    unit_m9res[0] = 0;
    unit_m9res[1] = dirty|7;
    r = swashm_callraw(x, h2, slots, 2);
    expect(r.status==SWASHM_OK && slots[0]==0 && slots[1]==7);
    unit_m9res[0] = wb;
    r = swashm_callraw(x, h2, slots, 2);
    expect(r.status==SWASHM_OK && slots[0]==wb && slots[1]==7);
    unit_m9res[0] = wc;
    r = swashm_callraw(x, h2, slots, 2);
    expect(r.status==SWASHM_TRAP && r.trap==SWASHM_TRAP_HOST);

    // a CV_REC result resolves to its group's id through the call too
    swashm_Func *h3 = swashm_newfunc(s, (swashm_FuncType *)fr->type,
                                     unit_hostm9res, 0);
    expect(h3 != 0);
    if (!h3) {
        return;
    }
    unit_m9res[0] = wr;
    r = swashm_callraw(x, h3, slots, 1);
    expect(r.status==SWASHM_OK && slots[0]==wr);
    unit_m9res[0] = (u64)(uptr)h3;
    r = swashm_callraw(x, h3, slots, 1);
    expect(r.status==SWASHM_OK && slots[0]==(u64)(uptr)h3);
    unit_m9res[0] = wb;
    r = swashm_callraw(x, h3, slots, 1);
    expect(r.status==SWASHM_TRAP && r.trap==SWASHM_TRAP_HOST);
}

static void unit_storem9()
{
    swashm_Arena  r1 = storeregion(1<<18);
    swashm_Arena  r2 = storeregion(1<<18);
    swashm_Store *s  = swashm_newstore(&r1, 0);
    swashm_Store *s2 = swashm_newstore(&r2, 0);
    expect(s && s2);
    if (!s || !s2) {
        return;
    }

    // a: (sub (func)); b: (sub $a (func)); c: (func), final, the host's;
    // r: (sub final (func (result (ref $r)))), a reference to itself
    CanonType *a  = storesub(s, 0, 0, 0, 0, 0);
    CanonType *b  = storesub(s, a, 0, 0, 0, 0);
    CanonType *c  = (CanonType *)storetype(s, ":");
    u64        rv = (u64)VT_CONCRETE | CV_REC;
    CanonType *r  = storesub(s, 0, 1, &rv, 0, 1);
    expect(a && b && c && r && a!=b && a!=c && b!=c);
    if (!a || !b || !c || !r) {
        return;
    }
    expect(b->depth==1 && b->supers[0]==a && !a->final && c->final);
    expect(canonsub(a, a) && canonsub(b, a) && canonsub(c, c));
    expect(!canonsub(a, b) && !canonsub(c, a) && !canonsub(b, c));
    expect(storesub(s, a, 0, 0, 0, 0) == b);            // interned
    expect(r->vals[0] & CV_REC);
    expect(r->sig[0] == swashm_reftype((swashm_FuncType *)r, 0));

    swashm_Func *fa = swashm_newfunc(s, (swashm_FuncType *)a, unit_hostnop, 0);
    swashm_Func *fb = swashm_newfunc(s, (swashm_FuncType *)b, unit_hostnop, 0);
    swashm_Func *fc = swashm_newfunc(s, (swashm_FuncType *)c, unit_hostnop, 0);
    swashm_Func *fr = swashm_newfunc(s, (swashm_FuncType *)r, unit_hostnop, 0);
    swashm_Func *fo = swashm_newfunc(s2, storetype(s2, ":"), unit_hostnop, 0);
    expect(fa && fb && fc && fr && fo);
    if (!fa || !fb || !fc || !fr || !fo) {
        return;
    }
    u64 wa = (u64)(uptr)fa, wb = (u64)(uptr)fb, wc = (u64)(uptr)fc;
    u64 wr = (u64)(uptr)fr, wo = (u64)(uptr)fo;

    // cvword: a concrete type takes its own functions and its declared
    // subtypes' (b <: a), never a structurally equal but distinct type
    // (c), another store's function, or null unless nullable
    u64 cva = storecv(a, 0);
    expect(cvword(s, cva, wa) && cvword(s, cva, wb));
    expect(!cvword(s, cva, wc) && !cvword(s, cva, wo) && !cvword(s, cva, 0));
    expect(!cvword(s, cva, wa+8) && !cvword(s, cva, swashm_externref(1)));
    expect(cvword(s, storecv(a, 1), 0) && cvword(s, storecv(a, 1), wb));
    expect(!cvword(s, storecv(b, 0), wa) && cvword(s, storecv(b, 0), wb));
    expect(!cvword(s, VT_CONCRETE | (u64)s->ntypes<<CV_INDEX, wa));
    expect(cvword(s, HT_FUNC, wc) && !cvword(s, HT_FUNC, 0));
    expect(cvword(s, VT_FUNCREF, 0) && !cvword(s, VT_FUNCREF, wo));
    expect(cvword(s, HT_NOFUNC|VT_NULLABLE, 0));
    expect(!cvword(s, HT_NOFUNC|VT_NULLABLE, wa));
    expect(cvword(s, VT_EXTERNREF, swashm_externref(7)));
    expect(!cvword(s, VT_EXTERNREF, wa) && !cvword(s, HT_EXTERN, 0));
    expect(cvword(s, VT_I64, ~0ull));

    // hostref: a result type referring into its own rec group (CV_REC)
    // resolves to the group's id before the check
    expect(hostref(s, r, rv, wr) && !hostref(s, r, rv, 0));
    expect(!hostref(s, r, rv, wa) && !hostref(s, r, rv, wc));
    expect(hostref(s, r, rv|VT_NULLABLE, 0));
    expect(!hostref(s, r, rv|VT_NULLABLE, wa));

    // hostref agrees with cvword on every type and word but CV_REC's
    u64 cvs[] = {
        VT_I32, VT_I64, VT_F32, VT_F64, VT_V128, VT_FUNCREF, HT_FUNC,
        VT_EXTERNREF, HT_EXTERN, HT_NOFUNC|VT_NULLABLE, HT_NOFUNC,
        HT_NOEXTERN|VT_NULLABLE, cva, storecv(a, 1), storecv(b, 0),
        storecv(b, 1), storecv(c, 0), VT_CONCRETE | (u64)s->ntypes<<CV_INDEX,
    };
    u64 ws[] = {
        0, wa, wb, wc, wr, wo, wa+8, swashm_externref(0),
        swashm_externref(7), 1, 3, ~0ull,
    };
    for (iz i = 0; i < countof(cvs); i++) {
        for (iz j = 0; j < countof(ws); j++) {
            expect(hostref(s, r, cvs[i], ws[j]) == cvword(s, cvs[i], ws[j]));
        }
    }

    // Import matching (§8.2): functions by declared subtyping; tables'
    // element types and mutable globals' types exactly; immutable
    // globals' by cvsub. Module type 0 is a in the map, 1 is unfound.
    CanonType    *map[2] = {a, 0};
    GlobalDef     gd[2]  = {};
    TableDef      td[1]  = {};
    swashm_Module m      = {};
    m.globals = gd;
    m.tables  = td;
    Import imp = {};
    imp.kind  = SWASHM_EXTERN_FUNC;
    expect(importmatch(s, &m, &imp, extfunc(fa), map));
    expect(importmatch(s, &m, &imp, extfunc(fb), map));
    expect(!importmatch(s, &m, &imp, extfunc(fc), map));
    map[0] = b;
    expect(!importmatch(s, &m, &imp, extfunc(fa), map));
    map[0] = a;
    imp.index = 1;
    expect(!importmatch(s, &m, &imp, extfunc(fa), map));

    swashm_ExternType tt = tabletype(SWASHM_FUNCREF, 1, 0, 0);
    swashm_Table *t = swashm_newtable(s, &tt, valtyped(SWASHM_FUNCREF));
    swashm_ExternType gt = globaltype(SWASHM_FUNCREF, 0);
    swashm_Global *g = swashm_newglobal(s, &gt, valtyped(SWASHM_FUNCREF));
    expect(t && g);
    if (!t || !g) {
        return;
    }
    imp.kind  = SWASHM_EXTERN_TABLE;
    imp.index = 0;
    td[0].type = vtref(0, 1);
    t->type = storecv(a, 1);
    expect(importmatch(s, &m, &imp, exttable(t), map));
    t->type = storecv(b, 1);
    expect(!importmatch(s, &m, &imp, exttable(t), map));
    t->type = storecv(a, 0);
    expect(!importmatch(s, &m, &imp, exttable(t), map));
    td[0].type = vtref(1, 1);
    t->type = storecv(a, 1);
    expect(!importmatch(s, &m, &imp, exttable(t), map));

    imp.kind = SWASHM_EXTERN_GLOBAL;
    gd[0].type = vtref(0, 1);
    u64 provided[] = {storecv(a, 1), storecv(a, 0), storecv(b, 0),
                      storecv(b, 1), storecv(c, 0), VT_FUNCREF};
    for (i32 i = 0; i < countof(provided); i++) {
        g->type = provided[i];
        g->mut  = 0;
        gd[0].mut = 0;
        b32 sub = cvsub(s, provided[i], storecv(a, 1));
        expect(importmatch(s, &m, &imp, extglobal(g), map) == sub);
        g->mut = gd[0].mut = 1;
        b32 eq = provided[i] == storecv(a, 1);
        expect(importmatch(s, &m, &imp, extglobal(g), map) == eq);
        gd[0].mut = 0;
        expect(!importmatch(s, &m, &imp, extglobal(g), map));
    }
    expect(!cvsub(s, storecv(c, 0), storecv(a, 1)));
    gd[0].type = vtref(1, 0);
    g->type = storecv(b, 0);
    g->mut  = 0;
    expect(!importmatch(s, &m, &imp, extglobal(g), map));

    // Values at the API (cvcheck, types): exact types, store-relative
    // indexes, words checked by cvword. Before M9 types' cvcheck takes
    // concrete and non-null types, the store refuses them all.
    swashm_Type ta  = swashm_reftype((swashm_FuncType *)a, 0);
    swashm_Type tan = swashm_reftype((swashm_FuncType *)a, 1);
    swashm_Type tb  = swashm_reftype((swashm_FuncType *)b, 0);
    swashm_Type ida = (swashm_Type)a->id<<32 | SWASHM_CONCRETE | VT_CONCRETE;
    expect(ta==(ida | SWASHM_NONNULL) && tan==ida);
    expect(!swashm_reftype(0, 0) && !swashm_reftype((swashm_FuncType *)fa, 0));
    swashm_Val va = valtyped(ta);
    va.as.func = fb;
    u64 slot[2] = {};
    if (!cvcheck(s, ta)) {
        expect(!toslots(s, ta, va, slot) && !refword(s, ta, va).ok);
        expect(!slotok(s, ta, wa));
        return;
    }
    expect(cvcheck(s, ta)==cva && cvcheck(s, tan)==storecv(a, 1));
    expect(s2->ntypes==1 && !cvcheck(s2, tb));     // ids are per store
    expect(toslots(s, ta, va, slot) && slot[0]==wb);
    va.as.func = fc;
    expect(!toslots(s, ta, va, slot));
    va.as.func = 0;
    expect(!toslots(s, ta, va, slot));
    va.type = tan;
    expect(toslots(s, tan, va, slot) && !slot[0]);
    va.type = tb;                           // a b value is not an a value:
    va.as.func = fb;                        //   types are exact
    expect(!toslots(s, ta, va, slot));
    expect(slotok(s, ta, wb) && !slotok(s, ta, 0) && !slotok(s, tb, wa));
    swashm_Val fv = fromslots(s, ta, &wb);
    expect(fv.type==ta && fv.as.func==fb);

    // Host-made tables and globals of concrete types: a non-null table
    // needs a non-null init, and growth likewise
    swashm_ExternType ct = tabletype(ta, 2, 4, 1);
    expect(!swashm_newtable(s, &ct, valtyped(ta)));
    va = valtyped(ta);
    va.as.func = fb;
    swashm_Table *ctab = swashm_newtable(s, &ct, va);
    expect(ctab && ctab->type==cva && ctab->elems[1]==wb);
    if (ctab) {
        expect(swashm_tablegrow(ctab, 1, valtyped(ta)) == -1);
        va.as.func = fa;
        expect(swashm_tablegrow(ctab, 1, va) == 2);
        expect(swashm_tableget(ctab, 2).as.func == fa);
        expect(swashm_tableget(ctab, 2).type == ta);
        va.as.func = fc;
        expect(swashm_tableset(ctab, 0, va) == SWASHM_BADCALL);
        expect(swashm_externtype(exttable(ctab)).type == ta);
    }
    swashm_ExternType cg = globaltype(tan, 1);
    swashm_Val vn = valtyped(tan);
    swashm_Global *cgl = swashm_newglobal(s, &cg, vn);
    expect(cgl && cgl->type==storecv(a, 1) && !cgl->val[0]);
    if (cgl) {
        vn.as.func = fb;
        expect(swashm_globalset(cgl, vn)==SWASHM_OK && cgl->val[0]==wb);
        vn.as.func = fo;
        expect(swashm_globalset(cgl, vn) == SWASHM_BADCALL);
        expect(swashm_globalget(cgl).as.func == fb);
        expect(swashm_globalget(cgl).type == tan);
    }
    swashm_Type nf = SWASHM_FUNCREF | SWASHM_NONNULL;
    if (cvcheck(s, nf)) {
        swashm_ExternType ng = globaltype(nf, 0);
        expect(!swashm_newglobal(s, &ng, valtyped(nf)));
        swashm_Val vc = valtyped(nf);
        vc.as.func = fc;
        expect(swashm_newglobal(s, &ng, vc) != 0);
    }

    // A host function type taking and returning (ref $a)
    swashm_FuncType *ht = swashm_newfunctype(s, &ta, 1, &ta, 1);
    expect(ht && swashm_signature(ht).params[0]==ta);

    unit_storem9results(s, a, fb, fc, fr);
}


// M10 (§11.7): exceptions at the store's boundary. These cases need no
// exception heap code beyond defs.cpp's exnget: a store's heap is built
// by hand, one live object in slot 1 at generation 5 beside a retired
// slot 0, and nothing that allocates or collects runs in that store.
// Cases that need exnnew skip while it is a stub.

struct UnitExn {
    swashm_Store *s;
    swashm_Tag   *tag;          // (i32 exnref v128)
    Exn          *obj;
    u64           w;            // its handle
};

// A store's heap holding one object of tag, payload copied in.
static UnitExn unit_fakeexn(swashm_Store *s, swashm_Tag *tag, u64 *payload)
{
    UnitExn r = {};
    r.s   = s;
    r.tag = tag;
    i32      n  = tag->type->pslots;
    ExnHeap *h  = &s->exns;
    h->slots    = make<ExnSlot>(&s->region, 2);
    h->nslots   = h->capslots = 2;
    h->freeslot = -1;
    h->slots[0].gen = 2;                    // retired: no object
    h->slots[1].gen = 5;
    r.obj = (Exn *)makebytes(&s->region, EXN_HEADER + 8*n, 8);
    r.obj->tag    = tag;
    r.obj->slot   = 1;
    r.obj->nslots = (u32)n;
    xcpy(exnpayload(r.obj), payload, 8*n);
    h->slots[1].obj = r.obj;
    r.w = exnhandle(5, 1);
    return r;
}

static i32 unit_m10mode;
static u64 unit_m10word;

// By unit_m10mode: 0 return OK, after throwing unit_m10word; 1 throw it;
// 2 return EXCEPTION with nothing pending; 3 return the word as a result;
// 5 yield, unless resumed. Every mode takes three pins first, as
// swashm_newexn would.
static int unit_hostm10(swashm_Call *call)
{
    unit_hostcalls++;
    swashm_Exec *x = call->exec;
    x->store->exns.npins += 3;
    switch (unit_m10mode) {
    case 0:
        expect(swashm_throw(call, unit_m10word) == SWASHM_EXCEPTION);
        return SWASHM_OK;
    case 1:
        return swashm_throw(call, unit_m10word);
    case 2:
        return SWASHM_EXCEPTION;
    case 3:
        call->slots[0] = unit_m10word;
        return SWASHM_OK;
    case 5:
        return call->resumed ? SWASHM_OK : SWASHM_YIELDED;
    }
    return SWASHM_OK;
}

static void unit_storem10()
{
    swashm_Arena  region = storeregion(1<<20);
    swashm_Store *s      = swashm_newstore(&region, 0);
    swashm_Arena  region2 = storeregion(1<<16);
    swashm_Store *s2      = swashm_newstore(&region2, 0);
    expect(s && s2);
    if (!s || !s2) {
        return;
    }

    // Host types of exn and noexn; tags take no results
    swashm_FuncType *tt = storetype(s, "ixv:");
    swashm_FuncType *tn = storetype(s, "n:");
    expect(tt && tn && storetype(s, ":x") && storetype(s, ":X"));
    expect(swashm_signature(tt).params[1] == SWASHM_EXNREF);
    swashm_Tag *tag  = swashm_newtag(s, tt);
    swashm_Tag *tag2 = swashm_newtag(s2, storetype(s2, "ixv:"));
    expect(tag && tag2 && tag->type==(CanonType *)tt);
    expect(!swashm_newtag(s, storetype(s, ":x")));
    expect(!swashm_newtag(s, storetype(s2, "i:")));

    u64     pay[4] = {7, 0, 0x1111, 0x2222};
    UnitExn e      = unit_fakeexn(s, tag, pay);
    u64     w      = e.w;
    e.obj->tag = tag;
    exnpayload(e.obj)[1] = w;               // an exnref argument: itself

    // cvword: live words of this heap only; noexn holds null alone
    u64 stale[] = {
        exnhandle(4, 1), exnhandle(6, 1),   // other generations
        exnhandle(2, 0),                    // a retired slot
        exnhandle(5, 2), exnhandle(5, EXN_MAXSLOT),   // past the slots
        w & ~(u64)1, w ^ 2, w + 4, (u64)(uptr)tag,
    };
    expect(cvword(s, VT_EXNREF, w) && cvword(s, HT_EXN, w));
    expect(cvword(s, VT_EXNREF, 0) && !cvword(s, HT_EXN, 0));
    for (iz i = 0; i < countof(stale); i++) {
        expect(!cvword(s, VT_EXNREF, stale[i]));
        expect(!swashm_exntag(s, stale[i]));
        expect(swashm_exnargs(s, stale[i], 0, 0) == -1);
    }
    expect(!cvword(s, HT_NOEXN | VT_NULLABLE, w));
    expect(cvword(s, HT_NOEXN | VT_NULLABLE, 0) && !cvword(s, HT_NOEXN, 0));
    expect(!cvword(s2, VT_EXNREF, w));      // another store's heap
    expect(!cvword(s, VT_FUNCREF, w) && !cvword(s, VT_EXTERNREF, w));
    expect(hostref(s, (CanonType *)tt, VT_EXNREF, w));
    expect(!hostref(s, (CanonType *)tt, HT_EXN, 0));
    expect(refok(s, SWASHM_EXNREF | SWASHM_NONNULL, w));
    expect(!refok(s, SWASHM_NULLEXNREF, w) && refok(s, SWASHM_NULLEXNREF, 0));

    // The accessors
    expect(swashm_exntag(s, w)==tag && !swashm_exntag(s, 0));
    expect(!swashm_exntag(0, w) && !swashm_exntag(s2, w));
    swashm_Val args[4] = {};
    args[1].type = SWASHM_F64;              // untouched past n
    expect(swashm_exnargs(s, w, args, 1) == 3);
    expect(args[0].type==SWASHM_I32 && args[0].as.i32==7);
    expect(args[1].type == SWASHM_F64);
    expect(swashm_exnargs(s, w, args, 4) == 3);
    expect(args[1].type==SWASHM_EXNREF && args[1].as.ref==w);
    expect(args[2].type == SWASHM_V128);
    u64 lanes[2];
    xcpy(lanes, args[2].as.v128.bytes, 16);
    expect(lanes[0]==0x1111 && lanes[1]==0x2222);
    expect(args[3].type == 0);
    expect(swashm_exnargs(s, w, 0, 0) == 3);
    expect(swashm_exnargs(s, w, 0, 1) == -1);
    expect(swashm_exnargs(s, w, args, -1) == -1);
    expect(swashm_exnargs(0, w, args, 4) == -1);

    // swashm_newexn's checks, which fail before anything is made
    byte *front = s->region.beg;
    byte *back  = s->region.end;
    swashm_Val good[3] = {args[0], args[1], args[2]};
    swashm_Val bad[3]  = {args[0], args[1], args[2]};
    expect(!swashm_newexn(0, tag, good, 3));
    expect(!swashm_newexn(s, 0, good, 3));
    expect(!swashm_newexn(s, tag2, good, 3));       // another store's tag
    expect(!swashm_newexn(s, tag, good, 2));
    expect(!swashm_newexn(s, tag, good, -1));
    expect(!swashm_newexn(s, tag, 0, 3));
    bad[1].as.ref = stale[0];
    expect(!swashm_newexn(s, tag, bad, 3));         // a stale argument
    bad[1].as.ref = w;
    bad[1].type   = SWASHM_EXTERNREF;
    expect(!swashm_newexn(s, tag, bad, 3));         // the wrong type
    expect(s->region.beg==front && s->region.end==back);
    expect(!swashm_newexn(s2, tag2, good, 3));      // w is not s2's

    // swashm_throw checks the word and sets the pending exception
    swashm_ExecConfig xc = {};
    xc.stack  = 4<<10;
    xc.frames = 16;
    swashm_Exec *x = swashm_newexec(s, &xc);
    expect(x != 0);
    if (!x) {
        return;
    }
    swashm_Call call = {};
    call.exec = x;
    expect(swashm_throw(0, w) == SWASHM_BADCALL);
    expect(swashm_throw(&call, 0) == SWASHM_BADCALL);
    expect(swashm_throw(&call, stale[0]) == SWASHM_BADCALL && !x->exn);
    expect(swashm_throw(&call, w)==SWASHM_EXCEPTION && x->exn==w);
    expect(swashm_throw(&call, stale[2]) == SWASHM_BADCALL && x->exn==w);
    x->exn = 0;

    // Host functions, called at depth 0: the pins they take go when they
    // return; OK ends a pending exception; EXCEPTION needs one
    swashm_FuncType *hv = storetype(s, ":");
    swashm_FuncType *hx = storetype(s, ":x");
    swashm_FuncType *hX = storetype(s, ":X");
    swashm_Func *fv = swashm_newfunc(s, hv, unit_hostm10, 0);
    swashm_Func *fx = swashm_newfunc(s, hx, unit_hostm10, 0);
    swashm_Func *fX = swashm_newfunc(s, hX, unit_hostm10, 0);
    expect(fv && fx && fX);
    i32 npins = s->exns.npins = 2;
    unit_m10word = w;
    unit_m10mode = 0;
    swashm_Result r = swashm_call(x, fv, 0, 0, 0, 0);
    expect(r.status==SWASHM_OK && !r.exn && !x->exn);
    expect(s->exns.npins == npins);

    unit_m10mode = 1;
    r = swashm_call(x, fv, 0, 0, 0, 0);
    expect(r.status==SWASHM_EXCEPTION && r.exn==w && x->exn==w);
    expect(s->exns.npins==npins && x->state==EXEC_IDLE && !r.resumable);
    expect(swashm_exntag(s, r.exn) == tag);

    unit_m10mode = 2;                       // the call cleared x->exn
    r = swashm_call(x, fv, 0, 0, 0, 0);
    expect(r.status==SWASHM_TRAP && r.trap==SWASHM_TRAP_HOST && !r.exn);
    expect(streq(r.message, cstr("host function returned an invalid "
                                 "status")));
    expect(s->exns.npins == npins);

    unit_m10word = stale[1];                // swashm_throw's BADCALL
    unit_m10mode = 1;
    r = swashm_call(x, fv, 0, 0, 0, 0);
    expect(r.status==SWASHM_TRAP && r.trap==SWASHM_TRAP_HOST);
    expect(streq(r.message, cstr("host function threw an invalid "
                                 "exception")));

    // Exnref results, checked like funcrefs
    swashm_Val v = {};
    unit_m10mode = 3;
    unit_m10word = w;
    r = swashm_call(x, fx, 0, 0, &v, 1);
    expect(r.status==SWASHM_OK && v.type==SWASHM_EXNREF && v.as.ref==w);
    r = swashm_call(x, fX, 0, 0, &v, 1);
    expect(r.status==SWASHM_OK && v.as.ref==w);
    unit_m10word = 0;
    r = swashm_call(x, fx, 0, 0, &v, 1);
    expect(r.status==SWASHM_OK && v.type==SWASHM_EXNREF && !v.as.ref);
    for (iz i = -1; i < countof(stale); i++) {
        unit_m10word = i<0 ? 0 : stale[i];
        r = swashm_call(x, i<0 ? fX : fx, 0, 0, &v, 1);
        expect(r.status==SWASHM_TRAP && r.trap==SWASHM_TRAP_HOST);
        expect(streq(r.message, cstr("host function returned an invalid "
                                     "reference")));
    }
    expect(s->exns.npins == npins);

    // Exnref arguments: checked at call and callraw
    swashm_FuncType *ha = storetype(s, "x:");
    swashm_Func     *fa = swashm_newfunc(s, ha, unit_hostnop, 0);
    swashm_Val       av = {};
    av.type   = SWASHM_EXNREF;
    av.as.ref = w;
    expect(swashm_call(x, fa, &av, 1, 0, 0).status == SWASHM_OK);
    av.as.ref = stale[0];
    expect(swashm_call(x, fa, &av, 1, 0, 0).status == SWASHM_BADCALL);
    u64 raw = w;
    expect(swashm_callraw(x, fa, &raw, 1).status == SWASHM_OK);
    raw = stale[3];
    expect(swashm_callraw(x, fa, &raw, 1).status == SWASHM_BADCALL);

    // A call or resume ends the life of the last uncaught exception
    x->exn = w;
    expect(swashm_call(x, fa, &av, 1, 0, 0).status==SWASHM_BADCALL &&
           x->exn==w);                      // misuse: nothing ran
    av.as.ref = 0;
    expect(swashm_call(x, fa, &av, 1, 0, 0).status==SWASHM_OK && !x->exn);
    unit_m10mode = 5;                       // a stop: resumable
    r = swashm_call(x, fv, 0, 0, 0, 0);
    expect(r.status==SWASHM_YIELDED && r.resumable);
    x->exn = w;
    r = swashm_resume(x);
    expect(r.status==SWASHM_OK && !x->exn && s->exns.npins==npins);

    // A throw that an interrupt stops is resumable, its exception still
    // pending, and abandoning the call drops that
    unit_m10word = w;
    unit_m10mode = 1;
    for (i32 i = 0; i < 2; i++) {
        i32 calls = unit_hostcalls;
        swashm_interrupt(x);
        r = swashm_call(x, fv, 0, 0, 0, 0);
        expect(r.status==SWASHM_INTERRUPTED && r.resumable && x->exn==w);
        expect(x->rethrow && s->exns.npins==npins);
        if (i) {
            swashm_abandon(x);
            expect(!x->rethrow && !x->exn);
        } else {
            r = swashm_resume(x);
            expect(r.status==SWASHM_EXCEPTION && r.exn==w && !x->rethrow);
        }
        expect(x->state==EXEC_IDLE && unit_hostcalls==calls+1);
        expect(swashm_resume(x).status == SWASHM_BADCALL);
    }

    // Without a heap, swashm_newexn makes one if exnnew does
    u64 w2 = swashm_newexn(s2, tag2, 0, 0);
    expect(!w2);                            // 3 arguments needed
    swashm_Tag *t0 = swashm_newtag(s2, storetype(s2, ":"));
    w2 = t0 ? swashm_newexn(s2, t0, 0, 0) : 0;
    if (w2) {
        expect(swashm_exntag(s2, w2)==t0 && !s2->exns.npins);
        expect(swashm_exnargs(s2, w2, 0, 0) == 0);
        swashm_Val a2[3] = {};
        a2[0] = valtyped(SWASHM_I32);
        a2[0].as.i32 = -3;
        a2[1] = valtyped(SWASHM_EXNREF);
        a2[1].as.ref = w2;
        a2[2] = valtyped(SWASHM_V128);
        a2[2].as.v128.bytes[15] = 9;
        u64 w3 = swashm_newexn(s2, tag2, a2, 3);
        swashm_Val b2[3] = {};
        expect(w3 && w3!=w2 && swashm_exnargs(s2, w3, b2, 3)==3);
        expect(b2[0].as.i32==-3 && b2[1].as.ref==w2);
        expect(b2[2].as.v128.bytes[15] == 9);
    }
}

// M11 (§11.8): the config's GC fields, the store's mode, GC words at the
// boundary, and swashm_gckind over a forged cage.
static void unit_storem11()
{
    expect(gcbound(0, 0, 0) > 0);

    // gcyoung sizes the young generation (M12: rounded up to the grain,
    // 0 for GC_YOUNG); gcmax caps the cage, 8-aligned, at least the pad,
    // at most GC_MAXEXT
    swashm_Config c = {};
    c.gcyoung = 1;
    swashm_Arena  r0 = storeregion(1<<12);
    swashm_Store *s0 = swashm_newstore(&r0, &c);
    expect(s0 && s0->gc.young==GC_GRAIN);
    expect(swashm_execbytes(0, &c) == swashm_execbytes(0, 0));
    swashm_ExternType gi = globaltype(SWASHM_I32, 0);
    expect(swashm_externbytes(&gi, &c) == swashm_externbytes(&gi, 0));
    expect(gcyoungof(0)==GC_YOUNG && gcyoungof(~(u64)0)==GC_MAXEXT);
    struct { u64 gcmax, max; } caps[] = {
        {0, GC_MAXEXT}, {1, GC_PAD}, {100007, 100000},
        {GC_MAXEXT, GC_MAXEXT}, {~(u64)0, GC_MAXEXT},
    };
    for (iz i = 0; i < countof(caps); i++) {
        c = {};
        c.gcmax = caps[i].gcmax;
        swashm_Arena  r = storeregion(1<<12);
        swashm_Store *s = swashm_newstore(&r, &c);
        expect(s && s->gc.max==caps[i].max && s->gc.freeroot==-1);
        expect(s && !s->gc.mode && !gccaged(&s->gc) && gcverify(s));
    }

    // The first instantiation of a module that needs a mode fixes it;
    // the other kind is BADCALL, changing nothing. A failed one (LINKERR)
    // fixes nothing, and nor does a GC module that uses no GC (gcmod,
    // gcmodeof: fix design v1), which fits either mode. wi31's ref.i31
    // needs the GC mode.
    static u8 wi31[] = {
        0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x04, 0x01,
        0x60, 0x00, 0x00, 0x03, 0x02, 0x01, 0x00, 0x0a, 0x09, 0x01, 0x07,
        0x00, 0x41, 0x00, 0xfb, 0x1c, 0x1a, 0x0b,
    };
    u32            nogc  = SWASHM_F_V3 & ~SWASHM_F_GC;
    swashm_Module *plain = storeloadf(wsegments, countof(wsegments), nogc);
    swashm_Module *gcmod = LOADW(wsegments);
    swashm_Module *gcuse = LOADW(wi31);
    swashm_Module *imp   = LOADW(wimports);
    if (!plain || !gcmod || !gcuse || !imp) {
        return;
    }
    expect(gcmod->features & SWASHM_F_GC);
    expect(gcmodeof(plain)==GCM_PLAIN && gcmodeof(gcmod)==GCM_NONE);
    expect(gcuse->gcops && gcmodeof(gcuse)==GCM_GC);
    swashm_ExecConfig xc = {};
    xc.stack  = 1<<14;
    xc.frames = 64;
    for (i32 k = 0; k < 2; k++) {
        swashm_Arena  r = storeregion(1<<20);
        swashm_Store *s = swashm_newstore(&r, 0);
        swashm_Exec  *x = swashm_newexec(s, &xc);
        expect(s && x);
        if (!x) {
            return;
        }
        swashm_Extern none[5] = {};
        expect(swashm_instantiate(x, imp, none, 5).status == SWASHM_LINKERR);
        expect(s->gc.mode == GCM_NONE);
        expect(swashm_instantiate(x, gcmod, 0, 0).status == SWASHM_OK);
        expect(s->gc.mode == GCM_NONE);
        if (k) {
            expect(swashm_instantiate(x, gcuse, 0, 0).status == SWASHM_OK);
            expect(s->gc.mode == GCM_GC);
        } else {
            expect(swashm_instantiate(x, plain, 0, 0).status == SWASHM_OK);
            expect(s->gc.mode == GCM_PLAIN);
        }
        expect(swashm_instantiate(x, gcmod, 0, 0).status == SWASHM_OK);
        byte *front = s->region.beg;
        byte *back  = s->region.end;
        swashm_Module *other = k ? plain : gcuse;
        expect(swashm_instantiate(x, other, 0, 0).status == SWASHM_BADCALL);
        expect(s->region.beg==front && s->region.end==back);
        expect(s->gc.mode == (k ? GCM_GC : GCM_PLAIN));
    }

    // A GC module without struct or array types still gives the store a
    // type table with the box's record, beside the cage: handlers index
    // it unchecked (gate r0's fuzz_verify finding, a null table)
    for (i32 i = 0; i < gcmod->ntypes; i++) {
        expect(gcmod->types[i].kind!=DT_STRUCT &&
               gcmod->types[i].kind!=DT_ARRAY);
    }
    {
        swashm_Arena  r = storeregion(1<<20);
        swashm_Store *s = swashm_newstore(&r, 0);
        swashm_Exec  *x = s ? swashm_newexec(s, &xc) : 0;
        expect(x && swashm_instantiate(x, gcmod, 0, 0).status==SWASHM_OK);
        expect(s && s->gc.view.top && s->gc.view.tab);
        if (s && s->gc.view.tab) {
            expect((s->gc.view.tab[(i32)GC_BOXREC+GT_INFO] & 0x7f) == GR_BOX);
        }
    }

    // GC types at the boundary: null where nullable, never a word that
    // names nothing in the cage; i31 words where the type holds them
    swashm_Arena  r = storeregion(1<<20);
    swashm_Store *s = swashm_newstore(&r, 0);
    expect(s);
    if (!s) {
        return;
    }
    swashm_Type gctypes[] = {
        SWASHM_ANYREF, SWASHM_EQREF, SWASHM_I31REF, SWASHM_STRUCTREF,
        SWASHM_ARRAYREF, SWASHM_NULLREF,
    };
    for (iz i = 0; i < countof(gctypes); i++) {
        swashm_Type t  = gctypes[i];
        swashm_Type tn = t | SWASHM_NONNULL;
        expect(cvcheck(s, t) == ((t & 0xff) | VT_NULLABLE));
        expect(cvcheck(s, tn) == (t & 0xff));
        swashm_ExternType gt = globaltype(t, 1);
        swashm_Global    *g  = swashm_newglobal(s, &gt, valtyped(t));
        expect(g && !swashm_globalget(g).as.ref);
        gt = globaltype(tn, 0);
        expect(!swashm_newglobal(s, &gt, valtyped(tn)));
        swashm_Val v = valtyped(t);
        u64 forged[] = {8, GC_PAD+8, 0x100000000u, (u64)1<<40 | 1, 4};
        for (iz k = 0; k < countof(forged); k++) {
            v.as.ref = forged[k];
            expect(swashm_globalset(g, v) == SWASHM_BADCALL);
        }
        v.as.ref = swashm_i31(-7);
        b32 i31 = t!=SWASHM_STRUCTREF && t!=SWASHM_ARRAYREF &&
                  t!=SWASHM_NULLREF;
        expect((swashm_globalset(g, v)==SWASHM_OK) == i31);
        swashm_ExternType tt = tabletype(t, 2, 0, 0);
        swashm_Table     *tb = swashm_newtable(s, &tt, valtyped(t));
        expect(tb && swashm_tablesize(tb)==2);
        expect(!swashm_tableget(tb, 1).as.ref);
    }
    swashm_Val ev = valtyped(SWASHM_EXTERNREF);
    ev.as.ref = swashm_i31(5);              // an externalized i31: not
    swashm_ExternType et = globaltype(SWASHM_EXTERNREF, 1);  // before a
    swashm_Global    *eg = swashm_newglobal(s, &et, ev);     // GC module
    expect(!eg);
    ev.as.ref = swashm_externref(1ull<<40);
    expect(swashm_newglobal(s, &et, ev));

    // enter hands the store's view to the exec and back
    swashm_Exec *x = swashm_newexec(s, &xc);
    swashm_Result ri = x ? swashm_instantiate(x, plain, 0, 0)
                         : swashm_Result{};
    swashm_Extern fe = ri.instance ? swashm_export(ri.instance, swashm_str("a"))
                                   : swashm_Extern{};
    swashm_Func  *f  = fe.kind==SWASHM_EXTERN_FUNC ? fe.as.func : 0;
    expect(f != 0);
    if (f) {
        s->gc.view.limit = 4321;            // no cage: never read
        x->gc = GcView{};
        swashm_Val res = {};
        expect(swashm_call(x, f, 0, 0, &res, 1).status == SWASHM_OK);
        expect(x->gc.limit==4321 && s->gc.view.limit==4321);
        s->gc.view.limit = GC_NOCAGE;       // the stand-in again
    }

    // swashm_gckind over a forged cage: a struct record at GC_FIRSTREC,
    // an array of i16 at GC_FIRSTREC+8, the box at GC_BOXREC, an empty
    // struct (its header alone) at GC_FIRSTREC+16; every word and size
    // in GC_GRAIN and the header sizes, so it holds at 4 and 8 (M12)
    static u8  cage[GC_PAD + 256];
    static u32 tab[64];
    GcView saved = s->gc.view;
    i32    ntab  = s->gc.ntab;
    u32 bx = GC_BOXREC, st = GC_FIRSTREC, ar = GC_FIRSTREC + 8;
    u32 em = GC_FIRSTREC + 16;
    tab[bx+GT_INFO]    = (u32)GR_START | GR_BOX;
    tab[bx+GT_SIZE]    = GC_HEADER + 8;     // a host word after its header
    tab[bx+GT_DISPLAY] = bx;
    tab[em+GT_INFO]    = (u32)GR_START | GR_STRUCT;
    tab[em+GT_SIZE]    = GC_HEADER;
    tab[em+GT_DISPLAY] = em;
    tab[st+GT_INFO]    = (u32)GR_START | GR_STRUCT;
    tab[st+GT_SIZE]    = 24;
    tab[st+GT_DISPLAY] = st;
    tab[ar+GT_INFO]    = (u32)GR_START | GR_ARRAY | 1<<8;  // depth 1,
                                            //   under the struct
    tab[ar+GT_SIZE]    = 2;
    tab[ar+GT_DISPLAY] = st;
    tab[ar+GT_DISPLAY+1] = ar;
    s->gc.view.top = cage + sizeof(cage);
    s->gc.view.ext = sizeof(cage);
    s->gc.view.tab = tab;
    s->gc.ntab     = countof(tab);
    struct { u64 w; u32 type, len; i32 kind; } objs[] = {
        {GC_PAD+24,  st,          0,   SWASHM_GC_STRUCT},
        {GC_PAD+48,  ar,          19,  SWASHM_GC_ARRAY},   // 8+38 -> 48
        {GC_PAD+64,  bx,          0,   SWASHM_GC_HOST},
        {GC_PAD+80,  ar,          37,  -1},    // 8+74 -> 88: past the pad
        {GC_PAD+104, st+1,        0,   -1},    // no record start
        {GC_PAD+112, 0,           0,   -1},    // no record
        {GC_PAD+120, 60,          0,   -1},    // display past the table
        {GC_PAD+128, ar|1u<<28,   0,   SWASHM_GC_ARRAY},   // flags ignored
        {GC_PAD+256, ar,          ~0u, -1},    // a length past the cage
    };
    for (iz i = 0; i < countof(objs); i++) {
        GcArrayHeader h = {objs[i].type, objs[i].len};
        xcpy(cage + sizeof(cage) - objs[i].w, &h, sizeof(h));
    }
    for (iz i = 0; i < countof(objs); i++) {
        expect(swashm_gckind(s, objs[i].w) == objs[i].kind);
    }
    u64 nonobj[] = {
        GC_PAD+24+4, GC_PAD+24+sizeof(cage), (u64)1<<32 | (GC_PAD+24),
        GC_PAD, 8, 0x7ffffff4,
    };
    for (iz i = 0; i < countof(nonobj); i++) {
        expect(swashm_gckind(s, nonobj[i]) == -1);
    }
    s->gc.view.ext = GC_PAD + 40;           // the array lies past ext
    expect(swashm_gckind(s, GC_PAD+24) == SWASHM_GC_STRUCT);
    expect(swashm_gckind(s, GC_PAD+48) == -1);
    expect(swashm_gckind(0, GC_PAD+24) == -1);
    expect(swashm_gckind(s, 0) == SWASHM_GC_NULL);
    expect(swashm_gckind(s, swashm_i31(1<<30)) == SWASHM_GC_I31);
    expect(swashm_gckind(s, swashm_externref(1ull<<50)) == SWASHM_GC_HOST);
    expect(!swashm_root(s, 0x7ffffff4) && !swashm_root(0, 0));
    expect(!swashm_root(s, GC_PAD+48));

    // M12: the smallest objects, at the cage's first words. An empty
    // struct is its header; an array needs GC_ARRAYHEADER, so a word
    // below it is no array, whatever its header (the length unread);
    // a box is GC_HEADER + 8 (12 bytes at M12's 4-byte header)
    s->gc.view.ext = sizeof(cage);
    u64        we = GC_PAD + GC_HEADER;
    GcHeader   he = {em};
    xcpy(cage + sizeof(cage) - we, &he, sizeof(he));
    expect(swashm_gckind(s, we) == SWASHM_GC_STRUCT);
    u64           wa = GC_PAD + GC_GRAIN;
    GcArrayHeader ha = {ar, 0};
    xcpy(cage + sizeof(cage) - wa, &ha, sizeof(ha.type));
    expect(swashm_gckind(s, wa) ==
           (GC_GRAIN<GC_ARRAYHEADER ? -1 : SWASHM_GC_ARRAY));
    u64      wb = GC_PAD + GC_HEADER + 8;
    GcHeader hb = {bx};
    xcpy(cage + sizeof(cage) - wb, &hb, sizeof(hb));
    expect(swashm_gckind(s, wb) == SWASHM_GC_HOST);
    expect(gcisbox(s, wb) && gcisbox(s, GC_PAD+64));
    expect(!gcisbox(s, wb-GC_GRAIN) && !gcisbox(s, wb+1));
    expect(!gcisbox(s, GC_PAD+24) && !gcisbox(s, 0));
    s->gc.view = saved;
    s->gc.ntab = ntab;
}

// (module (type $s (struct (field i32))) (type $a (array (ref $s)))
//   (elem $e (ref $s) (item (struct.new $s (i32.const 7)))
//                     (item (struct.new $s (i32.const 8))))
//   (elem $f funcref (ref.func $drop))
//   (func $drop (export "drop") (elem.drop $e) (elem.drop $f))
//   (func (export "len") (result i32)
//     (array.len (array.new_elem $a $e (i32.const 0) (i32.const 0)))))
static u8 welemdrop[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x10, 0x04, 0x5f,
    0x01, 0x7f, 0x00, 0x5e, 0x64, 0x00, 0x00, 0x60, 0x00, 0x00, 0x60, 0x00,
    0x01, 0x7f, 0x03, 0x03, 0x02, 0x02, 0x03, 0x07, 0x0e, 0x02, 0x04, 0x64,
    0x72, 0x6f, 0x70, 0x00, 0x00, 0x03, 0x6c, 0x65, 0x6e, 0x00, 0x01, 0x09,
    0x17, 0x02, 0x05, 0x64, 0x00, 0x02, 0x41, 0x07, 0xfb, 0x00, 0x00, 0x0b,
    0x41, 0x08, 0xfb, 0x00, 0x00, 0x0b, 0x05, 0x70, 0x01, 0xd2, 0x00, 0x0b,
    0x0a, 0x17, 0x02, 0x08, 0x00, 0xfc, 0x0d, 0x00, 0xfc, 0x0d, 0x01, 0x0b,
    0x0c, 0x00, 0x41, 0x00, 0x41, 0x00, 0xfb, 0x0a, 0x01, 0x00, 0xfb, 0x0f,
    0x0b,
};

// elem.drop unroots an eager segment's words (§11.8: the span reads
// its segment's drop bit), so a collection no longer keeps its objects
// nor counts the words as root work; a lazy segment has no span, and a
// second drop changes nothing. The handler only sets the bit: any more
// there slowed GCC's x86-64 run() (sha256 1.20x, gate r1 and v1).
static void unit_storem11drop()
{
    swashm_Module *m = LOADW(welemdrop);
    if (!m) {
        return;
    }
    expect(eagerseg(m, 0) && !eagerseg(m, 1));
    swashm_ExecConfig xc = {};
    xc.stack  = 1<<14;
    xc.frames = 64;
    swashm_Arena  r = storeregion(1<<20);
    swashm_Store *s = swashm_newstore(&r, 0);
    swashm_Exec  *x = swashm_newexec(s, &xc);
    expect(s && x);
    if (!x) {
        return;
    }
    swashm_Result res = swashm_instantiate(x, m, 0, 0);
    expect(res.status == SWASHM_OK);
    swashm_Instance *inst = res.instance;
    if (!inst) {
        return;
    }
    expect(inst->elemspans && inst->elemspans[1]==-1);
    i32 at = inst->elemspans ? inst->elemspans[0] : -1;
    expect(at>=0 && at<s->gc.nspans);
    if (at<0 || at>=s->gc.nspans) {
        return;
    }
    expect(s->gc.spans[at].words == inst->elemwords[0]);
    expect(s->gc.spans[at].n == 2);
    expect(s->gc.spans[at].dropped == inst->elemdropped);
    expect(s->gc.spans[at].seg == 0);
    i64 w0 = gccollect(s);
    expect(s->gc.live > 0);                 // the segment keeps both

    swashm_Func *drop = swashm_export(inst, swashm_str("drop")).as.func;
    swashm_Func *len  = swashm_export(inst, swashm_str("len")).as.func;
    swashm_Val   v    = {};
    swashm_setfuel(x, 1000);
    for (i32 k = 0; k < 2; k++) {
        expect(swashm_call(x, drop, 0, 0, 0, 0).status == SWASHM_OK);
        expect(segdropped(inst->elemdropped, 0));
        expect(s->gc.spans[at].n == 2);     // unchanged: the bit decides
    }
    i64 w1 = gccollect(s);
    expect(s->gc.live == 0);                // nothing roots them now
    expect(w1 < w0);                        // nor counts them as roots
    expect(swashm_call(x, len, 0, 0, &v, 1).status == SWASHM_OK);
    expect(v.type==SWASHM_I32 && v.as.i32==0);
}

// (module (type $s (struct (field (mut i32)))) (import "h" "f" (func $h))
//   (func (export "churn") (param $n i32)
//     (loop $l (drop (struct.new $s (i32.const 1)))
//       (local.set $n (i32.sub (local.get $n) (i32.const 1)))
//       (br_if $l (local.get $n))))
//   (func (export "outer") call $h (drop (struct.new $s (i32.const 1)))))
static u8 wchurn[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x0c, 0x03, 0x5f,
    0x01, 0x7f, 0x01, 0x60, 0x00, 0x00, 0x60, 0x01, 0x7f, 0x00, 0x02, 0x07,
    0x01, 0x01, 0x68, 0x01, 0x66, 0x00, 0x01, 0x03, 0x03, 0x02, 0x02, 0x01,
    0x07, 0x11, 0x02, 0x05, 0x63, 0x68, 0x75, 0x72, 0x6e, 0x00, 0x01, 0x05,
    0x6f, 0x75, 0x74, 0x65, 0x72, 0x00, 0x02, 0x0a, 0x23, 0x02, 0x16, 0x00,
    0x03, 0x40, 0x41, 0x01, 0xfb, 0x00, 0x00, 0x1a, 0x20, 0x00, 0x41, 0x01,
    0x6b, 0x21, 0x00, 0x20, 0x00, 0x0d, 0x00, 0x0b, 0x0b, 0x0a, 0x00, 0x10,
    0x00, 0x41, 0x01, 0xfb, 0x00, 0x00, 0x1a, 0x0b,
};

struct StoreChurn {
    swashm_Func *churn;
    i64          fuel;      // the nested call's fuel, 0 for no call
    i32          status;
    i64          debt;      // x->debt and x->owed after it
    i64          owed;
    b32          hook;      // a debug hook brings it a unit less than need
    i32          stops;
};
static StoreChurn storechurn;

static i32 storechurnhook(void *, swashm_DebugEvent *e)
{
    expect(e->event==SWASHM_EV_OUTOFFUEL && !swashm_fuel(e->exec));
    storechurn.stops++;
    swashm_setfuel(e->exec, e->need-1);
    return SWASHM_DEBUG_CONTINUE;
}

static i32 storechurnhost(swashm_Call *c)
{
    swashm_Exec *x = c->exec;
    if (storechurn.fuel) {
        swashm_setfuel(x, storechurn.fuel);
        swashm_Val n = {};
        n.type   = SWASHM_I32;
        n.as.i32 = 100000;
        swashm_debughook(x, storechurn.hook ? storechurnhook : 0, 0);
        swashm_Result r = swashm_call(x, storechurn.churn, &n, 1, 0, 0);
        swashm_debughook(x, 0, 0);
        storechurn.status = r.status;
        storechurn.debt   = x->debt;
        storechurn.owed   = x->owed;
        expect(r.need==x->owed && !swashm_fuel(x));
    }
    swashm_setfuel(x, 1000000);
    return SWASHM_OK;
}

// A fresh store with wchurn instantiated, h its host function, where the
// last one was.
static swashm_Instance *storechurnnew(swashm_Exec **px)
{
    static swashm_Module *m;
    static swashm_Arena   region;
    if (!m) {
        m      = LOADW(wchurn);
        region = storeregion(1<<20);
    }
    swashm_ExecConfig xc = {};
    xc.stack  = 1<<14;
    xc.frames = 64;
    swashm_Arena  r = region;
    swashm_Store *s = swashm_newstore(&r, 0);
    swashm_Exec  *x = swashm_newexec(s, &xc);
    expect(m && s && x);
    if (!m || !x) {
        return 0;
    }
    swashm_FuncType *ft  = swashm_newfunctype(s, 0, 0, 0, 0);
    swashm_Extern    imp = {};
    imp.kind    = SWASHM_EXTERN_FUNC;
    imp.as.func = swashm_newfunc(s, ft, storechurnhost, 0);
    swashm_Result res = swashm_instantiate(x, m, &imp, 1);
    expect(res.status == SWASHM_OK);
    *px = x;
    storechurn.churn = res.instance ?
        swashm_export(res.instance, swashm_str("churn")).as.func : 0;
    return res.instance;
}

// Collection debt is kept only over a resumable stop (§11.8, as M10's):
// a nested call that stops at the charge paying its own collection
// leaves no debt to the outer activation's next allocation, which pays
// its bytes and nothing more. The exec owes it (§7.5), and the fuel that
// the host function sets next pays it first.
static i64 storechurnouter(i64 fuel)
{
    swashm_Exec     *x    = 0;
    swashm_Instance *inst = storechurnnew(&x);
    if (!inst) {
        return -1;
    }
    storechurn.fuel   = fuel;
    storechurn.status = -1;
    storechurn.debt   = -1;
    swashm_Func *outer = swashm_export(inst, swashm_str("outer")).as.func;
    swashm_setfuel(x, 10);
    expect(swashm_call(x, outer, 0, 0, 0, 0).status == SWASHM_OK);
    return 1000000 - swashm_fuel(x);
}

static void unit_storem11debt()
{
    // Find the fuel at which an outermost churn stops at the charge
    // after its first collection, by resuming one unit at a time: that
    // stop is resumable and keeps the debt
    swashm_Exec     *x    = 0;
    swashm_Instance *inst = storechurnnew(&x);
    if (!inst) {
        return;
    }
    swashm_Val n = {};
    n.type   = SWASHM_I32;
    n.as.i32 = 100000;
    swashm_setfuel(x, 0);
    swashm_Result r = swashm_call(x, storechurn.churn, &n, 1, 0, 0);
    i64 given = 0;
    while (r.status==SWASHM_OUTOFFUEL && !x->debt && given<1000000) {
        swashm_setfuel(x, swashm_fuel(x) + 1);
        given++;
        r = swashm_resume(x);
    }
    expect(r.status==SWASHM_OUTOFFUEL && x->debt>0);
    swashm_abandon(x);
    expect(!x->debt);

    // The same fuel for a nested churn, whose stop is not resumable. The
    // struct costs nothing by itself, so with a unit less than the stop
    // needs, from a debug hook, only that is left to pay
    i64 base = storechurnouter(0);
    for (i32 hook = 0; hook < 2; hook++) {
        storechurn.hook  = hook;
        storechurn.stops = 0;
        i64 used = storechurnouter(given);
        expect(storechurn.status==SWASHM_OUTOFFUEL && !storechurn.debt);
        expect(hook ? storechurn.owed==1 : storechurn.owed>1);
        expect(storechurn.stops == hook);
        expect(base>=0 && used==base+storechurn.owed);
    }
    storechurn.hook = 0;
}

// (module (type $s (struct (field i32)))
//   (import "h" "t" (table $t 4 anyref))
//   (global (export "own") anyref (struct.new $s (i32.const 5)))
//   (table (export "tt") 2 anyref (struct.new $s (i32.const 6)))
//   (elem (table $t) (i32.const 1) anyref
//         (item (struct.new $s (i32.const 7))) (item (ref.i31 (i32.const 3))))
//   (func (export "make") (param i32) (result anyref)
//     (struct.new $s (local.get 0)))
//   (func (export "get") (param anyref) (result i32)
//     (struct.get $s 0 (ref.cast (ref $s) (local.get 0)))))
static u8 wbarrier[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x0f, 0x03, 0x5f,
    0x01, 0x7f, 0x00, 0x60, 0x01, 0x7f, 0x01, 0x6e, 0x60, 0x01, 0x6e, 0x01,
    0x7f, 0x02, 0x09, 0x01, 0x01, 0x68, 0x01, 0x74, 0x01, 0x6e, 0x00, 0x04,
    0x03, 0x03, 0x02, 0x01, 0x02, 0x04, 0x0c, 0x01, 0x40, 0x00, 0x6e, 0x00,
    0x02, 0x41, 0x06, 0xfb, 0x00, 0x00, 0x0b, 0x06, 0x09, 0x01, 0x6e, 0x00,
    0x41, 0x05, 0xfb, 0x00, 0x00, 0x0b, 0x07, 0x19, 0x04, 0x03, 0x6f, 0x77,
    0x6e, 0x03, 0x00, 0x02, 0x74, 0x74, 0x01, 0x01, 0x04, 0x6d, 0x61, 0x6b,
    0x65, 0x00, 0x00, 0x03, 0x67, 0x65, 0x74, 0x00, 0x01, 0x09, 0x13, 0x01,
    0x06, 0x00, 0x41, 0x01, 0x0b, 0x6e, 0x02, 0x41, 0x07, 0xfb, 0x00, 0x00,
    0x0b, 0x41, 0x03, 0xfb, 0x1c, 0x0b, 0x0a, 0x15, 0x02, 0x07, 0x00, 0x20,
    0x00, 0xfb, 0x00, 0x00, 0x0b, 0x0b, 0x00, 0x20, 0x00, 0xfb, 0x16, 0x00,
    0xfb, 0x02, 0x00, 0x00, 0x0b,
};

static b32 storeremembered(swashm_Global *g, swashm_Table *t)
{
    return g ? g->remembered : (t->flags & TABLE_REMEMBERED) != 0;
}

// The anyref word "get" reads 5 from, through the API
static i32 storem12get(swashm_Exec *x, swashm_Instance *inst, u64 w)
{
    swashm_Func *get = swashm_export(inst, swashm_str("get")).as.func;
    swashm_Val   a   = valtyped(SWASHM_ANYREF);
    swashm_Val   v   = {};
    a.as.ref = w;
    swashm_Result r = swashm_call(x, get, &a, 1, &v, 1);
    return r.status==SWASHM_OK ? v.as.i32 : -1;
}

// M12 (§11.8's write barrier, embed): every path outside Wasm code that
// stores a GC word into a global or table remembers it when the word is
// young: instantiation's own globals and tables (gcroot) and their
// initializers, an active segment into an imported table, and the API's
// setters and constructors; old, i31 and null words remember nothing,
// and every collection empties the remembered set. Then the words, held
// only by those containers, survive collections and still read.
static void unit_storem12()
{
    swashm_Module *m = LOADW(wbarrier);
    if (!m) {
        return;
    }
    swashm_ExecConfig xc = {};
    xc.stack  = 1<<14;
    xc.frames = 64;
    swashm_Config c = {};
    c.gcyoung = 4096;
    swashm_Arena  r = storeregion(1<<20);
    swashm_Store *s = swashm_newstore(&r, &c);
    swashm_Exec  *x = swashm_newexec(s, &xc);
    expect(s && x);
    if (!x) {
        return;
    }
    GcHeap *h = &s->gc;
    swashm_ExternType tt  = tabletype(SWASHM_ANYREF, 4, 0, 0);
    swashm_ExternType gt  = globaltype(SWASHM_ANYREF, 1);
    swashm_Table     *t0  = swashm_newtable(s, &tt, valtyped(SWASHM_ANYREF));
    swashm_Extern     im  = exttable(t0);
    expect(t0 && storeremembered(0, t0));   // gcroot remembers a new one
    swashm_Result     res = swashm_instantiate(x, m, &im, 1);   // the cage
    expect(res.status == SWASHM_OK && gccaged(h));
    swashm_Table     *imp = swashm_newtable(s, &tt, valtyped(SWASHM_ANYREF));
    swashm_Global    *hg  = swashm_newglobal(s, &gt, valtyped(SWASHM_ANYREF));
    expect(imp && hg && storeremembered(hg, 0));
    if (!imp || !hg) {
        return;
    }
    gccollect(s);                           // a collection forgets them
    expect(!storeremembered(hg, 0) && !storeremembered(0, imp));
    expect(!storeremembered(0, t0));
    expect(!h->nremglobals && !h->nremtables);

    im  = exttable(imp);
    res = swashm_instantiate(x, m, &im, 1);
    expect(res.status == SWASHM_OK);
    swashm_Instance *inst = res.instance;
    if (!inst) {
        return;
    }
    swashm_Global *own = swashm_export(inst, swashm_str("own")).as.global;
    swashm_Table  *ot  = swashm_export(inst, swashm_str("tt")).as.table;
    expect(own && ot);
    if (!own || !ot) {
        return;
    }
    u64 w5 = own->val[0];
    u64 w6 = ot->elems[1];
    u64 w7 = imp->elems[1];
    expect(gcisyoung(h, w5) && gcisyoung(h, w6) && gcisyoung(h, w7));
    expect(imp->elems[2] == 3*2+1);             // the i31
    expect(storeremembered(own, 0) && storeremembered(0, ot));
    expect(storeremembered(0, imp));            // the active segment
    expect(!storeremembered(hg, 0));
    expect(h->nremglobals==1 && h->nremtables==2);
    expect(gcverify(s));

    // The API's setters on young words; i31 and null remember nothing
    swashm_Func *make = swashm_export(inst, swashm_str("make")).as.func;
    swashm_Val   n5   = {};
    n5.type   = SWASHM_I32;
    n5.as.i32 = 5;
    swashm_Val   y    = {};
    gccollect(s);
    expect(!storeremembered(own, 0) && !storeremembered(0, ot));
    expect(!storeremembered(0, imp) && !h->nremtables && !h->nremglobals);
    expect(h->view.old == h->view.ext);
    w5 = own->val[0];
    expect(!gcisyoung(h, w5) && storem12get(x, inst, w5)==5);
    swashm_Val old = valtyped(SWASHM_ANYREF);
    old.as.ref = w5;
    expect(swashm_globalset(hg, old) == SWASHM_OK);
    expect(swashm_tableset(imp, 0, old) == SWASHM_OK);
    expect(!storeremembered(hg, 0) && !storeremembered(0, imp));
    swashm_Val i31 = valtyped(SWASHM_ANYREF);
    i31.as.ref = swashm_i31(9);
    expect(swashm_globalset(hg, i31) == SWASHM_OK);
    expect(swashm_tablegrow(imp, 1, i31) == 4);
    expect(!storeremembered(hg, 0) && !storeremembered(0, imp));

    expect(swashm_call(x, make, &n5, 1, &y, 1).status == SWASHM_OK);
    expect(gcisyoung(h, y.as.ref) && h->view.ext>h->view.old);
    expect(swashm_globalset(hg, y) == SWASHM_OK);
    expect(storeremembered(hg, 0) && !storeremembered(0, imp));
    expect(swashm_tableset(imp, 3, y) == SWASHM_OK);
    expect(storeremembered(0, imp));
    expect(h->nremglobals==1 && h->nremtables==1);
    expect(swashm_globalset(hg, y)==SWASHM_OK && h->nremglobals==1);
    expect(gcverify(s));

    gccollect(s);                               // tablegrow, constructors
    expect(!h->nremglobals && !h->nremtables);
    expect(swashm_call(x, make, &n5, 1, &y, 1).status == SWASHM_OK);
    expect(swashm_tablegrow(imp, 2, y) == 5);
    expect(storeremembered(0, imp) && h->nremtables==1);
    expect(swashm_tablegrow(ot, 0, y)==2 && !storeremembered(0, ot));
    swashm_Global *ng = swashm_newglobal(s, &gt, y);
    swashm_Table  *nt = swashm_newtable(s, &tt, y);
    expect(ng && nt && storeremembered(ng, 0) && storeremembered(0, nt));
    if (!ng || !nt) {
        return;
    }
    expect(gcverify(s));

    // Held by those alone, the objects survive minors and majors
    u64 words[] = {hg->val[0], imp->elems[3], imp->elems[5], ng->val[0],
                   nt->elems[3]};
    for (iz i = 0; i < countof(words); i++) {
        expect(gcisyoung(h, words[i]) == (i >= 2));     // old: the first
    }                                                   //   two, promoted
    gcminor(s);
    expect(h->view.old==h->view.ext && !h->nremglobals && !h->nremtables);
    swashm_Val big = n5;
    big.as.i32 = 50000;
    for (i32 k = 0; k < 2; k++) {
        expect(storem12get(x, inst, hg->val[0]) == 5);
        expect(storem12get(x, inst, imp->elems[3]) == 5);
        expect(storem12get(x, inst, imp->elems[5]) == 5);
        expect(storem12get(x, inst, ng->val[0]) == 5);
        expect(storem12get(x, inst, nt->elems[3]) == 5);
        expect(storem12get(x, inst, own->val[0]) == 5);
        expect(storem12get(x, inst, ot->elems[0]) == 6);
        expect(storem12get(x, inst, imp->elems[1]) == 7);
        for (i32 j = 0; j < 2048; j++) {    // 4 KiB nurseries: minors
            expect(swashm_call(x, make, &big, 1, &y, 1).status==SWASHM_OK);
        }
        gccollect(s);
    }
    expect(gcverify(s));
}

static void unit_store()
{
    unit_storenew();
    unit_storemem();
    unit_storehook();
    unit_storetable();
    unit_storerefs();
    unit_storestale();
    unit_storelink();
    unit_linkcollide();
    unit_typeonce();
    unit_typemap();
    unit_typetwins();
    unit_moduletypeof();
    unit_foreign();
    unit_debugruns();
    unit_debuglocals();
    unit_debugwalk();
    unit_storeinit();
    unit_storeoom();
    unit_storecall();
    unit_storev128();
    unit_storeextconst();
    unit_storem7();
    unit_storem7hook();
    unit_storem9();
    unit_storem10();
    unit_storem11();
    unit_storem11drop();
    unit_storem11debt();
    unit_storem12();
}

#undef LOADW
