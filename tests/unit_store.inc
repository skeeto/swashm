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
// M10 embed the exception boundary (unit_storem10).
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

static byte  unit_storepool[96<<20];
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

static swashm_Module *storeload(u8 *wasm, iz len)
{
    if (!unit_storepermarena.beg) {
        unit_storepermarena.beg = unit_storeperm;
        unit_storepermarena.end = unit_storeperm + countof(unit_storeperm);
    }
    swashm_Arena p  = {unit_storepermarena.beg, unit_storepermarena.end};
    swashm_Load  ld = swashm_load(&p, swashm_Arena{}, swashm_Str{wasm, len}, 0);
    expect(ld.module != 0);
    unit_storepermarena.beg = p.beg;
    return ld.module;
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
    swashm_Val fv = fromslots(ta, &wb);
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
// 4 stop with OUTOFFUEL marked noresume, as unwind's unpayable rethrow at
// a host call; 5 yield, unless resumed. Every mode takes three pins
// first, as swashm_newexn would.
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
    case 4:
        x->noresume = 1;
        x->fuel     = 0;
        x->need     = 1;
        return SWASHM_OUTOFFUEL;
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

    // An unpayable rethrow at a host call ends the call even in the
    // bottom activation: not resumable, and the mark goes
    unit_m10mode = 4;
    r = swashm_call(x, fv, 0, 0, 0, 0);
    expect(r.status==SWASHM_OUTOFFUEL && !r.resumable && r.need==1);
    expect(x->state==EXEC_IDLE && !x->noresume);
    expect(s->exns.npins == npins);
    expect(swashm_resume(x).status == SWASHM_BADCALL);
    swashm_setfuel(x, SWASHM_FUELMAX);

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

static void unit_store()
{
    unit_storenew();
    unit_storemem();
    unit_storehook();
    unit_storetable();
    unit_storerefs();
    unit_storelink();
    unit_storeinit();
    unit_storeoom();
    unit_storecall();
    unit_storev128();
    unit_storeextconst();
    unit_storem7();
    unit_storem7hook();
    unit_storem9();
    unit_storem10();
}

#undef LOADW
