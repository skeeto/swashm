// unit_memref.inc: unit tests for the memory, table, reference, global,
// select and copy handlers (h_mem.inc, h_ref.inc) and bulk.cpp
//
// Included by unit.cpp, which provides expect and has included the whole
// unity build. Each test hand-links a few instructions, ends them with
// EXIT, and runs them from run() on a hand-built instance: one memory of
// one page (max two), a funcref table and an externref table, globals,
// passive and active segments. Growth and funcword come from store.cpp,
// and the checks expect its answers exactly: a grow within the limits
// succeeds and a function word is accepted. Owner: M2 memref.
//
// This is free and unencumbered software released into the public domain.

struct MrEnv {
    void *const    *labels;
    Cell            ir[64];
    i32             len;
    u64             stack[32];
    Frame           recs[2];
    swashm_Store    store;
    swashm_Memory   mem;
    swashm_Table    tabs[2];        // funcref, externref
    swashm_Table   *tablep[2];
    u64             elems0[8];
    u64             elems1[8];
    swashm_Global   globals[3];     // i64, v128, funcref (immutable)
    swashm_Global  *globalp[3];
    swashm_Func    *funcs[2];
    swashm_Func    *freg[2];            // the store's funcs (funcword)
    DataSeg         datas[3];       // passive "hello", active, passive 70
    u8              data2[70];
    ElemSeg         segs[3];        // passive funcref, active, passive
    ElemItem        items[4];       //   externref
    u8              datadropped[1];
    u8              elemdropped[1];
    swashm_Module   m;
    Code            code;
    swashm_Instance inst;
    swashm_Exec     x;
};

alignas(16) static u8   mrmembuf[1<<16];
alignas(16) static byte mrregion[1<<19];

static void mrreset(MrEnv *e)
{
    void *const *labels = e->labels;
    *e = MrEnv{};
    e->labels = labels;
    #ifdef SWASHM_ASAN
    // A grow in the last test abandoned (poisoned) blocks in these
    __asan_unpoison_memory_region(mrmembuf, sizeof(mrmembuf));
    __asan_unpoison_memory_region(mrregion, sizeof(mrregion));
    #endif
    for (i32 i = 0; i < countof(e->stack); i++) {
        e->stack[i] = 0xdeadbeef;
    }
    for (i32 i = 0; i < countof(mrmembuf); i++) {
        mrmembuf[i] = 0;
    }

    swashm_Store *s = &e->store;
    s->magic           = M_STORE;
    s->region          = Arena{mrregion, mrregion + countof(mrregion)};
    s->lo              = (uptr)mrregion;
    s->span            = (uptr)countof(mrregion);
    s->conf.mempages   = 65536;
    s->conf.tableelems = 10000000;

    e->mem.magic = M_MEM;
    e->mem.flags = SWASHM_HASMAX;
    e->mem.base  = mrmembuf;
    e->mem.size  = 1<<16;
    e->mem.cap   = 1<<16;
    e->mem.max   = 2<<16;
    e->mem.lim   = Limits{1, 2, SWASHM_HASMAX};
    e->mem.store = s;

    for (i32 i = 0; i < 2; i++) {
        swashm_Table *t = e->tabs + i;
        t->magic = M_TABLE;
        t->flags = SWASHM_HASMAX;
        t->size  = 4;
        t->cap   = 8;
        t->store = s;
        e->tablep[i] = t;
    }
    e->tabs[0].elems = e->elems0;
    e->tabs[0].max   = 8;
    e->tabs[0].type  = VT_FUNCREF;
    e->tabs[0].lim   = Limits{4, 8, SWASHM_HASMAX};
    e->tabs[1].elems = e->elems1;
    e->tabs[1].max   = 4;
    e->tabs[1].type  = VT_EXTERNREF;
    e->tabs[1].lim   = Limits{4, 4, SWASHM_HASMAX};
    e->tabs[0].flags |= (u32)RF_FUNC << TABLE_FAMSHIFT;     // as tableinit
    e->tabs[1].flags |= (u32)RF_EXTERN << TABLE_FAMSHIFT;

    for (i32 i = 0; i < 2; i++) {       // in the region, as funcword wants
        swashm_Func *f = make<swashm_Func>(&s->region);
        f->magic = M_FUNC;
        f->store = s;
        f->inst  = &e->inst;
        f->id    = (u32)i;
        e->funcs[i] = f;
        e->freg[i]  = f;
    }
    s->funcs    = e->freg;              // registered, as funcadd does
    s->nfuncs   = 2;
    s->capfuncs = 2;

    ValType gtypes[3] = {VT_I64, VT_V128, VT_FUNCREF};
    for (i32 i = 0; i < 3; i++) {
        e->globals[i].magic = M_GLOBAL;
        e->globals[i].type  = gtypes[i];
        e->globals[i].mut   = i < 2;
        e->globals[i].store = s;
        e->globalp[i] = e->globals + i;
    }
    e->globals[2].val[0] = (u64)(uptr)e->funcs[0];

    for (i32 i = 0; i < countof(e->data2); i++) {
        e->data2[i] = (u8)(i + 1);
    }
    e->datas[0].mode  = SEG_PASSIVE;
    e->datas[0].bytes = cstr("hello");
    e->datas[1].mode  = SEG_ACTIVE;
    e->datas[1].bytes = cstr("active");
    e->datas[2].mode  = SEG_PASSIVE;
    e->datas[2].bytes = swashm_Str{e->data2, countof(e->data2)};

    e->items[0] = ElemItem{ITEM_FUNC, 1};
    e->items[1] = ElemItem{ITEM_NULL, 0};
    e->items[2] = ElemItem{ITEM_FUNC, 0};
    e->items[3] = ElemItem{ITEM_GLOBAL, 2};
    e->segs[0].mode  = SEG_PASSIVE;
    e->segs[0].type  = VT_FUNCREF;
    e->segs[0].count = 4;
    e->segs[0].items = e->items;
    e->segs[1].mode  = SEG_ACTIVE;
    e->segs[1].type  = VT_FUNCREF;
    e->segs[1].count = 4;
    e->segs[1].items = e->items;
    e->segs[2].mode  = SEG_PASSIVE;
    e->segs[2].type  = VT_EXTERNREF;
    e->segs[2].count = 1;
    e->segs[2].items = e->items + 1;    // the null item

    e->code.ir         = e->ir;
    e->code.frameslots = (u16)countof(e->stack);
    e->m.magic        = M_MODULE;
    e->m.nfuncs       = 2;
    e->m.nfuncimports = 1;
    e->m.codes        = &e->code;
    e->m.ntables      = 2;
    e->m.nmems        = 1;
    e->m.nglobals     = 3;
    e->m.ndatas       = 3;
    e->m.datas        = e->datas;
    e->m.nelems       = 3;
    e->m.elems        = e->segs;

    swashm_Instance *inst = &e->inst;
    inst->magic       = M_INSTANCE;
    inst->module      = &e->m;
    inst->store       = s;
    inst->funcs       = e->funcs;
    inst->tables      = e->tablep;
    inst->mem0        = &e->mem;
    inst->globals     = e->globalp;
    inst->datadropped = e->datadropped;
    inst->elemdropped = e->elemdropped;

    swashm_Exec *x = &e->x;
    x->magic    = M_EXEC;
    x->store    = s;
    x->stack    = e->stack;
    x->stackend = e->stack + countof(e->stack);
    x->recs     = e->recs;
    x->recend   = e->recs + countof(e->recs);
    x->fuel     = 1000;
    x->slice    = 1000;
}

// Append an instruction of op's format, zeroed but for its handler.
static Cell *mrop(MrEnv *e, i32 op)
{
    Cell *c = e->ir + e->len;
    i32   n = irformats[irinfo[op].format].cells;
    for (i32 i = 0; i < n; i++) {
        c[i].k = 0;           // all 8 bytes: Cell{} may clear only h
    }
    c->h = e->labels[op];
    e->len += n;
    return c;
}

// DAI, SAI, DX: ri.d, ri.a, ri.i
static Cell *mrri(MrEnv *e, i32 op, u16 d, u16 a, i32 i)
{
    Cell *c = mrop(e, op);
    c[1].ri.d = d;
    c[1].ri.a = a;
    c[1].ri.i = i;
    return c;
}

// BULK: r.d, r.a, r.b, r.c; w.lo, w.hi
static Cell *mrbulk(MrEnv *e, i32 op, u16 d, u16 a, u16 b, u16 c_,
                    u32 lo, u32 hi)
{
    Cell *c = mrop(e, op);
    c[1].r = {d, a, b, c_};
    c[2].w = {lo, hi};
    return c;
}

// Start the IR over.
static void mrclear(MrEnv *e)
{
    e->len = 0;
}

// End the IR with EXIT and run it from its first cell.
static i32 mrgo(MrEnv *e)
{
    mrop(e, IR_EXIT);                   // the next instruction replaces it
    e->code.len = e->len;
    e->len -= 1;
    swashm_Exec *x = &e->x;
    x->r.ip   = e->ir;
    x->r.fp   = e->stack;
    x->r.rec  = e->recs;
    x->r.inst = &e->inst;
    return run(x, 0);
}

// Resume after a stop, from the saved registers.
static i32 mrresume(MrEnv *e)
{
    return run(&e->x, 0);
}

static void unit_memref_mem(MrEnv *e)
{
    swashm_Exec *x = &e->x;
    u8          *m = mrmembuf;

    // Stores are little-endian, unaligned, and loads read them back
    mrreset(e);
    e->stack[0] = 101;
    e->stack[1] = 0x1122334455667788;
    e->stack[2] = 0xffffffff00000003;   // a dirty upper half is ignored
    mrri(e, IR_I32STORE, 1, 0, 4);
    mrri(e, IR_I64STORE, 1, 2, 200);
    mrri(e, IR_I32LOAD, 3, 0, 4);
    mrri(e, IR_I64LOAD, 4, 2, 200);
    mrri(e, IR_I32LOAD16U, 5, 0, 5);
    mrri(e, IR_I32LOAD8U, 6, 0, 7);
    expect(mrgo(e) == SWASHM_OK);
    expect(m[105]==0x88 && m[106]==0x77 && m[107]==0x66 && m[108]==0x55);
    expect(m[104]==0 && m[109]==0);
    expect(m[203]==0x88 && m[210]==0x11 && m[202]==0 && m[211]==0);
    expect(e->stack[3] == 0x55667788);
    expect(e->stack[4] == 0x1122334455667788);
    expect(e->stack[5] == 0x6677);
    expect(e->stack[6] == 0x55);
    expect(x->fuel == 1000);
    expect(x->r.ip == e->ir + e->len);

    // Sign and zero extension, at every width
    mrreset(e);
    m[0] = 0x80;  m[1] = 0xff;  m[2] = 0x00;  m[3] = 0x80;
    m[4] = 0x7f;
    e->stack[0] = 0;
    mrri(e, IR_I32LOAD8S,  1, 0, 0);
    mrri(e, IR_I32LOAD8U,  2, 0, 0);
    mrri(e, IR_I64LOAD8S,  3, 0, 0);
    mrri(e, IR_I32LOAD16S, 4, 0, 0);
    mrri(e, IR_I64LOAD16S, 5, 0, 0);
    mrri(e, IR_I32LOAD16U, 6, 0, 0);
    mrri(e, IR_I64LOAD32S, 7, 0, 0);
    mrri(e, IR_I32LOAD,    8, 0, 0);
    mrri(e, IR_I64LOAD32S, 9, 0, 1);
    mrri(e, IR_I32LOAD8S, 10, 0, 4);
    expect(mrgo(e) == SWASHM_OK);
    expect(e->stack[1] == 0xffffff80);
    expect(e->stack[2] == 0x80);
    expect(e->stack[3] == 0xffffffffffffff80);
    expect(e->stack[4] == 0xffffff80);
    expect(e->stack[5] == 0xffffffffffffff80);
    expect(e->stack[6] == 0xff80);
    expect(e->stack[7] == 0xffffffff8000ff80);
    expect(e->stack[8] == 0x8000ff80);
    expect(e->stack[9] == 0x7f8000ff);
    expect(e->stack[10] == 0x7f);

    // Narrow stores keep the low bits
    mrreset(e);
    e->stack[0] = 50;
    e->stack[1] = 0x123456789a;
    mrri(e, IR_I32STORE8,  1, 0, 0);
    mrri(e, IR_I32STORE16, 1, 0, 2);
    expect(mrgo(e) == SWASHM_OK);
    expect(m[50]==0x9a && m[51]==0 && m[52]==0x9a && m[53]==0x78);
    expect(m[54] == 0);

    // The last bytes are in bounds; one past traps, at the instruction,
    // with nothing written
    struct { i32 op; u32 n; } widths[] = {
        {IR_I32STORE8, 1}, {IR_I32STORE16, 2}, {IR_I32STORE, 4},
        {IR_I64STORE, 8},
    };
    for (i32 w = 0; w < countof(widths); w++) {
        mrreset(e);
        e->stack[0] = (1<<16) - widths[w].n;
        e->stack[1] = ~0ull;
        e->stack[2] = e->stack[0] + 1;
        e->stack[3] = 0;
        mrri(e, widths[w].op, 1, 0, 0);
        Cell *bad = mrri(e, widths[w].op, 3, 2, 0);
        expect(mrgo(e) == SWASHM_TRAP);
        expect(x->trap == SWASHM_TRAP_MEMORY);
        expect(x->r.ip == bad);
        expect(m[(1<<16) - widths[w].n - 1] == 0);
        expect(m[(1<<16) - 1] == 0xff);
    }
    i32 loads[] = {
        IR_I32LOAD, IR_I64LOAD, IR_I32LOAD8S, IR_I32LOAD8U, IR_I32LOAD16S,
        IR_I32LOAD16U, IR_I64LOAD8S, IR_I64LOAD16S, IR_I64LOAD32S,
    };
    u32 loadn[] = {4, 8, 1, 1, 2, 2, 1, 2, 4};
    for (i32 i = 0; i < countof(loads); i++) {
        mrreset(e);
        e->stack[0] = 0;
        mrri(e, loads[i], 1, 0, (i32)((1<<16) - loadn[i]));
        expect(mrgo(e) == SWASHM_OK);
        mrclear(e);
        Cell *bad = mrri(e, loads[i], 1, 0, (i32)((1<<16) - loadn[i] + 1));
        e->stack[1] = 7;
        expect(mrgo(e) == SWASHM_TRAP);
        expect(x->trap==SWASHM_TRAP_MEMORY && x->r.ip==bad);
        expect(e->stack[1] == 7);
    }

    // An effective address past 2^32 never wraps: offset 0xffffffff with
    // address 1, and address 0xffffffff with offset 1
    mrreset(e);
    e->stack[0] = 1;
    mrri(e, IR_I32LOAD8U, 1, 0, -1);
    expect(mrgo(e)==SWASHM_TRAP && x->trap==SWASHM_TRAP_MEMORY);
    mrreset(e);
    e->stack[0] = 0xffffffff;
    mrri(e, IR_I32LOAD8U, 1, 0, 1);
    expect(mrgo(e)==SWASHM_TRAP && x->trap==SWASHM_TRAP_MEMORY);
    mrreset(e);
    e->stack[0] = 0;
    mrri(e, IR_I32LOAD8U, 1, 0, -1);
    expect(mrgo(e)==SWASHM_TRAP && x->trap==SWASHM_TRAP_MEMORY);

    // A memory of size zero (the empty memory's shape) traps every access
    mrreset(e);
    e->mem.size = 0;
    e->stack[0] = 0;
    mrri(e, IR_I32LOAD8U, 1, 0, 0);
    expect(mrgo(e)==SWASHM_TRAP && x->trap==SWASHM_TRAP_MEMORY);
}

static void unit_memref_grow(MrEnv *e)
{
    swashm_Exec *x = &e->x;

    // memory.size reads the register; growing by 0 succeeds and is free
    mrreset(e);
    e->stack[0] = 0;
    mrri(e, IR_MEMSIZE, 1, 0, 0);
    mrri(e, IR_MEMGROW, 2, 0, 0);
    expect(mrgo(e) == SWASHM_OK);
    expect(e->stack[1]==1 && e->stack[2]==1 && x->fuel==1000);

    // Past the maximum: -1, and no charge
    mrreset(e);
    e->stack[0] = 2;
    mrri(e, IR_MEMGROW, 1, 0, 0);
    expect(mrgo(e) == SWASHM_OK);
    expect(e->stack[1]==0xffffffff && x->fuel==1000);
    expect(e->mem.size == 1<<16);
    mrreset(e);
    e->stack[0] = 0xffffffff;
    mrri(e, IR_MEMGROW, 1, 0, 0);
    expect(mrgo(e)==SWASHM_OK && e->stack[1]==0xffffffff && x->fuel==1000);

    // Past the store's cap, or the i32 type's 65536 pages: likewise
    mrreset(e);
    e->store.conf.mempages = 1;
    e->stack[0] = 1;
    mrri(e, IR_MEMGROW, 1, 0, 0);
    expect(mrgo(e)==SWASHM_OK && e->stack[1]==0xffffffff && x->fuel==1000);
    mrreset(e);
    e->mem.max = 1ull << 40;
    e->stack[0] = 65536;
    mrri(e, IR_MEMGROW, 1, 0, 0);
    expect(mrgo(e)==SWASHM_OK && e->stack[1]==0xffffffff && x->fuel==1000);

    // Within the limits: 2048 per page, charged whether or not memgrow
    // finds room, then the pair reloads, as memory.size shows
    mrreset(e);
    mrmembuf[100] = 42;
    e->stack[0] = 1;
    e->stack[3] = 100;
    e->stack[4] = 65536 + 100;
    e->x.fuel = 5000;
    mrri(e, IR_MEMGROW, 1, 0, 0);
    mrri(e, IR_MEMSIZE, 2, 0, 0);
    mrri(e, IR_I32LOAD8U, 5, 3, 0);
    expect(mrgo(e) == SWASHM_OK);
    expect(x->fuel == 5000-2048);
    expect(e->stack[1] == 1);
    expect(e->stack[2] == 2);
    expect(e->mem.size == 2<<16);
    expect(e->stack[5] == 42);      // the old bytes moved with it
    mrclear(e);
    mrri(e, IR_I32LOAD8U, 6, 4, 0);     // the new page is zero
    expect(mrgo(e)==SWASHM_OK && e->stack[6]==0);

    // Short of fuel: a stop at the grow, with nothing changed, and a
    // resume pays the charge whole and grows
    mrreset(e);
    e->stack[0] = 1;
    x->fuel = 100;
    Cell *grow = mrri(e, IR_MEMGROW, 1, 0, 0);
    expect(mrgo(e) == SWASHM_OUTOFFUEL);
    expect(x->need==2048 && x->fuel==100 && x->r.ip==grow);
    expect(e->stack[1]==0xdeadbeef && e->mem.size==1<<16);
    x->fuel = 3000;
    expect(mrresume(e) == SWASHM_OK);
    expect(x->fuel == 3000-2048);
    expect(e->stack[1]==1 && e->mem.size==2<<16);
}

static void unit_memref_bulk(MrEnv *e)
{
    swashm_Exec *x = &e->x;
    u8          *m = mrmembuf;

    // memory.fill: the low byte of the value, n/32 fuel
    mrreset(e);
    e->stack[0] = 10;
    e->stack[1] = 0x1aa;
    e->stack[2] = 0x100000000 | 100;    // n is the low half
    mrbulk(e, IR_MEMFILL, 0, 0, 1, 2, 0, 0);
    expect(mrgo(e) == SWASHM_OK);
    expect(m[9]==0 && m[10]==0xaa && m[109]==0xaa && m[110]==0);
    expect(x->fuel == 1000-3);

    // Bounds: n = 0 at the end succeeds, past it traps; a straddling
    // fill writes nothing
    u64 fills[][3] = {          // d, n, traps
        {1<<16, 0, 0}, {(1<<16) + 1, 0, 1}, {65500, 100, 1},
        {0xffffffff, 2, 1}, {0, 1<<16, 0}, {1, 1<<16, 1},
    };
    for (i32 i = 0; i < countof(fills); i++) {
        mrreset(e);
        e->stack[0] = fills[i][0];
        e->stack[1] = 0xcc;
        e->stack[2] = fills[i][1];
        x->fuel     = 5000;
        Cell *fill = mrbulk(e, IR_MEMFILL, 0, 0, 1, 2, 0, 0);
        i32 status = mrgo(e);
        if (fills[i][2]) {
            expect(status==SWASHM_TRAP && x->trap==SWASHM_TRAP_MEMORY);
            expect(x->r.ip==fill && x->fuel==5000);
            expect(m[65500]==0 && m[65535]==0 && m[1]==0);
        } else {
            expect(status == SWASHM_OK);
            expect(x->fuel == (i64)(5000 - fills[i][1]/32));
        }
    }

    // Short of fuel: a stop with nothing written, then a resume fills
    mrreset(e);
    e->stack[0] = 0;
    e->stack[1] = 7;
    e->stack[2] = 100;
    x->fuel = 2;
    Cell *fill = mrbulk(e, IR_MEMFILL, 0, 0, 1, 2, 0, 0);
    expect(mrgo(e) == SWASHM_OUTOFFUEL);
    expect(x->need==3 && x->fuel==2 && x->r.ip==fill && m[0]==0);
    x->fuel = 10;
    expect(mrresume(e) == SWASHM_OK);
    expect(x->fuel==7 && m[0]==7 && m[99]==7 && m[100]==0);

    // memory.copy is memmove, forward and backward
    mrreset(e);
    for (i32 i = 0; i < 16; i++) {
        m[100+i] = (u8)(i + 1);
    }
    e->stack[0] = 104;
    e->stack[1] = 100;
    e->stack[2] = 8;
    e->stack[3] = 200;
    mrbulk(e, IR_MEMCOPY, 0, 0, 1, 2, 0, 0);     // up, overlapping
    expect(mrgo(e) == SWASHM_OK);
    expect(m[103]==4 && m[104]==1 && m[111]==8 && m[112]==13);
    mrclear(e);
    mrbulk(e, IR_MEMCOPY, 0, 1, 0, 2, 0, 0);     // and back down
    expect(mrgo(e) == SWASHM_OK);
    expect(m[100]==1 && m[107]==8 && m[108]==5 && m[111]==8);
    mrclear(e);
    e->stack[2] = 64;
    mrbulk(e, IR_MEMCOPY, 0, 3, 1, 2, 0, 0);
    expect(mrgo(e) == SWASHM_OK);
    expect(m[200]==1 && m[207]==8 && x->fuel==1000-2);

    u64 copies[][4] = {         // d, s, n, traps
        {1<<16, 0, 0, 0}, {0, 1<<16, 0, 0}, {(1<<16) + 1, 0, 0, 1},
        {0, (1<<16) + 1, 0, 1}, {65530, 0, 7, 1}, {0, 65530, 7, 1},
        {0xffffffff, 0, 1, 1}, {0, 0xffffffff, 1, 1},
    };
    for (i32 i = 0; i < countof(copies); i++) {
        mrreset(e);
        m[0] = 9;
        m[65530] = 7;
        e->stack[0] = copies[i][0];
        e->stack[1] = copies[i][1];
        e->stack[2] = copies[i][2];
        mrbulk(e, IR_MEMCOPY, 0, 0, 1, 2, 0, 0);
        i32 status = mrgo(e);
        if (copies[i][3]) {
            expect(status==SWASHM_TRAP && x->trap==SWASHM_TRAP_MEMORY);
            expect(m[0]==9 && m[65530]==7);
        } else {
            expect(status == SWASHM_OK);
        }
    }

    // memory.init from a passive segment
    mrreset(e);
    e->stack[0] = 300;
    e->stack[1] = 1;
    e->stack[2] = 3;
    mrbulk(e, IR_MEMINIT, 0, 0, 1, 2, 0, 0);
    expect(mrgo(e) == SWASHM_OK);
    expect(m[299]==0 && m[300]=='e' && m[302]=='l' && m[303]==0);
    mrclear(e);
    e->stack[2] = 70;
    e->stack[1] = 0;
    mrbulk(e, IR_MEMINIT, 0, 0, 1, 2, 2, 0);
    expect(mrgo(e) == SWASHM_OK);
    expect(m[300]==1 && m[369]==70 && m[370]==0 && x->fuel==1000-2);

    u64 inits[][5] = {          // data, d, s, n, traps
        {0, 0, 3, 3, 1}, {0, 0, 5, 0, 0}, {0, 0, 6, 0, 1},
        {0, 65535, 0, 2, 1}, {0, 1<<16, 0, 0, 0}, {0, (1<<16) + 1, 0, 0, 1},
        {0, 0, 0xffffffff, 1, 1}, {0, 0, 0, 5, 0},
        {1, 0, 0, 1, 1}, {1, 0, 0, 0, 0}, {1, 0, 1, 0, 1}, // active: dropped
    };
    for (i32 i = 0; i < countof(inits); i++) {
        mrreset(e);
        e->stack[0] = inits[i][1];
        e->stack[1] = inits[i][2];
        e->stack[2] = inits[i][3];
        Cell *init = mrbulk(e, IR_MEMINIT, 0, 0, 1, 2, (u32)inits[i][0], 0);
        i32 status = mrgo(e);
        if (inits[i][4]) {
            expect(status==SWASHM_TRAP && x->trap==SWASHM_TRAP_MEMORY);
            expect(x->r.ip==init && m[0]==0 && m[65535]==0);
        } else {
            expect(status == SWASHM_OK);
        }
    }

    // data.drop empties a segment, twice over; segments around it stay
    mrreset(e);
    mrri(e, IR_DATADROP, 0, 0, 0);
    mrri(e, IR_DATADROP, 0, 0, 0);
    expect(mrgo(e) == SWASHM_OK);
    expect(e->datadropped[0] == 1);
    mrclear(e);
    e->stack[0] = 0;
    e->stack[1] = 0;
    e->stack[2] = 0;
    e->stack[3] = 1;
    mrbulk(e, IR_MEMINIT, 0, 0, 1, 2, 0, 0);      // n = 0: fine
    mrbulk(e, IR_MEMINIT, 0, 0, 1, 3, 2, 0);      // another segment
    expect(mrgo(e)==SWASHM_OK && m[0]==1);
    mrclear(e);
    mrbulk(e, IR_MEMINIT, 0, 0, 1, 3, 0, 0);      // n = 1: traps
    expect(mrgo(e)==SWASHM_TRAP && x->trap==SWASHM_TRAP_MEMORY);
}

static void unit_memref_table(MrEnv *e)
{
    swashm_Exec *x  = &e->x;
    u64          f0 = (u64)(uptr)e->funcs[0];
    u64          f1 = (u64)(uptr)e->funcs[1];

    // table.get and table.set in bounds, in an externref table, whose
    // words are never checked
    mrreset(e);
    e->stack[0] = 2;
    e->stack[1] = 0x1236;
    e->stack[2] = 0xffffffff00000002;
    mrri(e, IR_TABLESET, 1, 0, 1);
    mrri(e, IR_TABLEGET, 3, 2, 1);
    mrri(e, IR_TABLESIZE, 4, 0, 1);
    mrri(e, IR_TABLESIZE, 5, 0, 0);
    expect(mrgo(e) == SWASHM_OK);
    expect(e->elems1[2]==0x1236 && e->stack[3]==0x1236);
    expect(e->stack[4]==4 && e->stack[5]==4);

    // Out of bounds, unsigned: TRAP_TABLE, nothing written
    u64 idx[] = {4, 0xffffffff, 8};
    for (i32 i = 0; i < countof(idx); i++) {
        mrreset(e);
        e->stack[0] = idx[i];
        e->stack[1] = 0x1236;
        Cell *set = mrri(e, IR_TABLESET, 1, 0, 1);
        expect(mrgo(e) == SWASHM_TRAP);
        expect(x->trap==SWASHM_TRAP_TABLE && x->r.ip==set);
        expect(e->elems1[4] == 0);
        mrclear(e);
        e->stack[2] = 77;
        mrri(e, IR_TABLEGET, 2, 0, 0);
        expect(mrgo(e)==SWASHM_TRAP && x->trap==SWASHM_TRAP_TABLE);
        expect(e->stack[2] == 77);
    }

    // A funcref table takes null and checked words only: a word that is
    // no function in this store is a broken invariant
    u64 bad[] = {0x1234, 0x1236, (u64)(uptr)&e->x, f0 + 8, ~0ull};
    for (i32 i = 0; i < countof(bad); i++) {
        mrreset(e);
        e->elems0[1] = f1;
        e->stack[0] = 1;
        e->stack[1] = bad[i];
        mrri(e, IR_TABLESET, 1, 0, 0);
        expect(mrgo(e)==SWASHM_TRAP && x->trap==SWASHM_TRAP_INTERNAL);
        expect(e->elems0[1] == f1);
    }
    mrreset(e);
    e->elems0[1] = f1;
    e->stack[0] = 1;
    e->stack[1] = 0;
    mrri(e, IR_TABLESET, 1, 0, 0);
    expect(mrgo(e)==SWASHM_OK && e->elems0[1]==0);
    mrclear(e);
    e->stack[1] = f0;
    mrri(e, IR_TABLESET, 1, 0, 0);
    expect(funcword(&e->store, f0));
    i32 status = mrgo(e);
    expect(status==SWASHM_OK && e->elems0[1]==f0);

    // table.grow: refused past the maximum, the store's cap or 2^32 - 1,
    // with no charge
    struct { i32 t; u64 n, max, cap; } refused[] = {
        {1, 1, 4, 10000000}, {0, 5, 8, 10000000}, {0, 1, 8, 4},
        {1, 0xffffffff, ~0ull, ~0ull}, {1, 0xfffffffc, ~0ull, ~0ull},
    };
    for (i32 i = 0; i < countof(refused); i++) {
        mrreset(e);
        e->tabs[refused[i].t].max  = refused[i].max;
        e->store.conf.tableelems   = refused[i].cap;
        e->stack[0] = 0;
        e->stack[1] = refused[i].n;
        mrbulk(e, IR_TABLEGROW, 2, 0, 1, 0, (u32)refused[i].t, 0);
        expect(mrgo(e) == SWASHM_OK);
        expect(e->stack[2]==0xffffffff && x->fuel==1000);
        expect(e->tabs[refused[i].t].size == 4);
    }

    // By 0: the size, free. Within the limits: n/4, the old size, and
    // table.size sees the new one
    mrreset(e);
    e->stack[0] = 0;
    e->stack[1] = 0;
    mrbulk(e, IR_TABLEGROW, 2, 0, 1, 0, 1, 0);
    expect(mrgo(e) == SWASHM_OK);
    expect(e->stack[2]==4 && x->fuel==1000);
    mrreset(e);
    e->stack[0] = 0;
    e->stack[1] = 4;
    mrbulk(e, IR_TABLEGROW, 2, 0, 1, 0, 0, 0);
    mrri(e, IR_TABLESIZE, 3, 0, 0);
    expect(mrgo(e) == SWASHM_OK);
    expect(x->fuel == 1000-1);
    expect(e->stack[2]==4 && e->stack[3]==8 && e->tabs[0].size==8);

    // A bad init word for a funcref table is caught even when the grow
    // would be refused; an externref table takes any word
    mrreset(e);
    e->stack[0] = 0x1234;
    e->stack[1] = 100;
    mrbulk(e, IR_TABLEGROW, 2, 0, 1, 0, 0, 0);
    expect(mrgo(e)==SWASHM_TRAP && x->trap==SWASHM_TRAP_INTERNAL);
    mrreset(e);
    e->stack[0] = 0x1236;
    e->stack[1] = 0;
    mrbulk(e, IR_TABLEGROW, 2, 0, 1, 0, 1, 0);
    expect(mrgo(e)==SWASHM_OK && e->stack[2]==4);

    // Short of fuel: a stop, the table untouched
    mrreset(e);
    e->stack[0] = 0;
    e->stack[1] = 4;
    x->fuel = 0;
    Cell *grow = mrbulk(e, IR_TABLEGROW, 2, 0, 1, 0, 0, 0);
    expect(mrgo(e) == SWASHM_OUTOFFUEL);
    expect(x->need==1 && x->r.ip==grow && e->tabs[0].size==4);
    expect(e->stack[2] == 0xdeadbeef);

    // table.fill
    mrreset(e);
    e->stack[0] = 1;
    e->stack[1] = 0x22;
    e->stack[2] = 2;
    mrbulk(e, IR_TABLEFILL, 0, 0, 1, 2, 1, 0);
    expect(mrgo(e) == SWASHM_OK);
    expect(e->elems1[0]==0 && e->elems1[1]==0x22 && e->elems1[2]==0x22);
    expect(e->elems1[3]==0 && x->fuel==1000);
    u64 tfills[][3] = {         // i, n, traps
        {4, 0, 0}, {5, 0, 1}, {3, 2, 1}, {0, 4, 0}, {0xffffffff, 1, 1},
    };
    for (i32 i = 0; i < countof(tfills); i++) {
        mrreset(e);
        e->stack[0] = tfills[i][0];
        e->stack[1] = 0x22;
        e->stack[2] = tfills[i][1];
        mrbulk(e, IR_TABLEFILL, 0, 0, 1, 2, 1, 0);
        status = mrgo(e);
        if (tfills[i][2]) {
            expect(status==SWASHM_TRAP && x->trap==SWASHM_TRAP_TABLE);
            expect(e->elems1[3] == 0);
        } else {
            expect(status==SWASHM_OK && x->fuel==(i64)(1000-tfills[i][1]/4));
        }
    }
    mrreset(e);
    e->stack[0] = 0;
    e->stack[1] = 0x1234;
    e->stack[2] = 2;
    mrbulk(e, IR_TABLEFILL, 0, 0, 1, 2, 0, 0);
    expect(mrgo(e)==SWASHM_TRAP && x->trap==SWASHM_TRAP_INTERNAL);
    expect(e->elems0[0] == 0);
    mrreset(e);
    e->elems0[3] = f1;
    e->stack[0] = 2;
    e->stack[1] = 0;
    e->stack[2] = 2;
    mrbulk(e, IR_TABLEFILL, 0, 0, 1, 2, 0, 0);
    expect(mrgo(e)==SWASHM_OK && e->elems0[3]==0);

    // table.copy is memmove within a table, and checks both tables
    mrreset(e);
    for (i32 i = 0; i < 4; i++) {
        e->elems1[i] = (u64)(4*i + 2);
    }
    e->stack[0] = 1;
    e->stack[1] = 0;
    e->stack[2] = 3;
    mrbulk(e, IR_TABLECOPY, 0, 0, 1, 2, 1, 1);
    expect(mrgo(e) == SWASHM_OK);
    expect(e->elems1[0]==2 && e->elems1[1]==2 && e->elems1[2]==6);
    expect(e->elems1[3] == 10);
    mrclear(e);
    mrbulk(e, IR_TABLECOPY, 0, 1, 0, 2, 1, 1);
    expect(mrgo(e) == SWASHM_OK);
    expect(e->elems1[0]==2 && e->elems1[1]==6 && e->elems1[2]==10);
    expect(e->elems1[3] == 10);
    mrclear(e);
    mrbulk(e, IR_TABLECOPY, 0, 0, 1, 2, 0, 1);   // extern into func
    expect(mrgo(e)==SWASHM_TRAP && x->trap==SWASHM_TRAP_INTERNAL);
    expect(e->elems0[1] == 0);
    u64 tcopies[][3] = {        // d, s, n: all trap
        {5, 0, 0}, {0, 5, 0}, {3, 0, 2}, {0, 3, 2}, {0, 0xffffffff, 1},
    };
    for (i32 i = 0; i < countof(tcopies); i++) {
        mrreset(e);
        e->elems1[0] = 2;
        e->stack[0] = tcopies[i][0];
        e->stack[1] = tcopies[i][1];
        e->stack[2] = tcopies[i][2];
        mrbulk(e, IR_TABLECOPY, 0, 0, 1, 2, 1, 1);
        expect(mrgo(e)==SWASHM_TRAP && x->trap==SWASHM_TRAP_TABLE);
        expect(e->elems1[3] == 0);
    }
    mrreset(e);
    e->elems0[0] = f0;
    e->stack[0] = 1;
    e->stack[1] = 0;
    e->stack[2] = 0;
    mrbulk(e, IR_TABLECOPY, 0, 0, 1, 2, 0, 0);
    expect(mrgo(e) == SWASHM_OK);
    mrclear(e);
    e->stack[2] = 1;
    mrbulk(e, IR_TABLECOPY, 0, 0, 1, 2, 0, 0);
    expect(mrgo(e)==SWASHM_OK && e->elems0[1]==f0);

    // table.init evaluates items lazily: functions of this instance, null
    mrreset(e);
    e->elems0[3] = 99;
    e->stack[0] = 0;
    e->stack[1] = 0;
    e->stack[2] = 3;
    mrbulk(e, IR_TABLEINIT, 0, 0, 1, 2, 0, 0);
    expect(mrgo(e) == SWASHM_OK);
    expect(e->elems0[0]==f1 && e->elems0[1]==0 && e->elems0[2]==f0);
    expect(e->elems0[3]==99 && x->fuel==1000);

    // A global item is the global's word, a checked one in a funcref
    // table
    mrclear(e);
    e->stack[0] = 3;
    e->stack[1] = 3;
    e->stack[2] = 1;
    e->globals[2].val[0] = 0;
    mrbulk(e, IR_TABLEINIT, 0, 0, 1, 2, 0, 0);
    expect(mrgo(e)==SWASHM_OK && e->elems0[3]==0);
    e->globals[2].val[0] = f0;
    status = mrgo(e);
    expect(status==SWASHM_OK && e->elems0[3]==f0);
    e->globals[2].val[0] = 0x1234;
    expect(mrgo(e)==SWASHM_TRAP && x->trap==SWASHM_TRAP_INTERNAL);

    // Bounds on both sides, n/4, families, dropped and active segments
    u64 tinits[][6] = {         // seg, table, d, s, n, trap
        {0, 0, 0, 0, 4, 0}, {0, 0, 4, 4, 0, 0}, {0, 0, 5, 0, 0, SWASHM_TRAP_TABLE},
        {0, 0, 0, 5, 0, SWASHM_TRAP_TABLE}, {0, 0, 2, 0, 3, SWASHM_TRAP_TABLE},
        {0, 0, 0, 2, 3, SWASHM_TRAP_TABLE}, {0, 0, 0, 0xffffffff, 1, SWASHM_TRAP_TABLE},
        {1, 0, 0, 0, 1, SWASHM_TRAP_TABLE}, {1, 0, 0, 0, 0, 0},
        {2, 1, 3, 0, 1, 0}, {2, 0, 0, 0, 0, SWASHM_TRAP_INTERNAL},
        {0, 1, 0, 0, 0, SWASHM_TRAP_INTERNAL},
    };
    for (i32 i = 0; i < countof(tinits); i++) {
        mrreset(e);
        e->globals[2].val[0] = 0;
        e->elems1[3] = 5;
        e->stack[0] = tinits[i][2];
        e->stack[1] = tinits[i][3];
        e->stack[2] = tinits[i][4];
        Cell *init = mrbulk(e, IR_TABLEINIT, 0, 0, 1, 2, (u32)tinits[i][0],
                            (u32)tinits[i][1]);
        status = mrgo(e);
        if (tinits[i][5]) {
            expect(status==SWASHM_TRAP && x->trap==(i32)tinits[i][5]);
            expect(x->r.ip==init && e->elems0[0]==0 && e->elems0[3]==0);
        } else {
            expect(status==SWASHM_OK && x->fuel==(i64)(1000-tinits[i][4]/4));
        }
    }
    expect(e->elems1[3] == 5);          // the last case: no partial write
    mrreset(e);
    e->elems1[3] = 5;
    e->stack[0] = 3;
    e->stack[1] = 0;
    e->stack[2] = 1;
    mrbulk(e, IR_TABLEINIT, 0, 0, 1, 2, 2, 1);
    expect(mrgo(e)==SWASHM_OK && e->elems1[3]==0);

    // elem.drop
    mrreset(e);
    mrri(e, IR_ELEMDROP, 0, 0, 2);
    mrri(e, IR_ELEMDROP, 0, 0, 2);
    expect(mrgo(e)==SWASHM_OK && e->elemdropped[0]==4);
    mrclear(e);
    e->stack[0] = 0;
    e->stack[1] = 0;
    e->stack[2] = 1;
    e->stack[3] = 0;
    mrbulk(e, IR_TABLEINIT, 0, 0, 1, 3, 2, 1);
    mrbulk(e, IR_TABLEINIT, 0, 0, 1, 2, 0, 0);
    expect(mrgo(e) == SWASHM_OK);
    mrclear(e);
    mrbulk(e, IR_TABLEINIT, 0, 0, 1, 2, 2, 1);
    expect(mrgo(e)==SWASHM_TRAP && x->trap==SWASHM_TRAP_TABLE);

    // ref.func
    mrreset(e);
    mrri(e, IR_REFFUNC, 0, 0, 1);
    mrri(e, IR_REFFUNC, 1, 0, 0);
    expect(mrgo(e)==SWASHM_OK && e->stack[0]==f1 && e->stack[1]==f0);
}

static void unit_memref_misc(MrEnv *e)
{
    swashm_Exec *x = &e->x;

    // Globals, scalar and v128
    mrreset(e);
    e->globals[0].val[0] = 0x123456789;
    e->stack[1] = 0xabcdef;
    e->stack[2] = 0x1111;
    e->stack[3] = 0x2222;
    mrri(e, IR_GLOBALGET, 0, 0, 0);
    mrri(e, IR_GLOBALSET, 1, 0, 0);
    mrri(e, IR_GLOBALSETV, 2, 0, 1);
    mrri(e, IR_GLOBALGETV, 5, 0, 1);
    mrri(e, IR_GLOBALGET, 4, 0, 2);
    expect(mrgo(e) == SWASHM_OK);
    expect(e->stack[0] == 0x123456789);
    expect(e->globals[0].val[0] == 0xabcdef);
    expect(e->globals[1].val[0]==0x1111 && e->globals[1].val[1]==0x2222);
    expect(e->stack[5]==0x1111 && e->stack[6]==0x2222);
    expect(e->stack[4] == (u64)(uptr)e->funcs[0]);
    expect(e->stack[7] == 0xdeadbeef);

    // select reads only the condition's low half
    mrreset(e);
    e->stack[0] = 10;
    e->stack[1] = 20;
    e->stack[2] = 0x100000000;
    e->stack[3] = 1;
    Cell *sel = mrop(e, IR_SELECT);
    sel[1].r = {4, 0, 1, 2};
    sel = mrop(e, IR_SELECT);
    sel[1].r = {5, 0, 1, 3};
    sel = mrop(e, IR_SELECT);
    sel[1].r = {0, 0, 1, 3};                // in place
    expect(mrgo(e) == SWASHM_OK);
    expect(e->stack[4]==20 && e->stack[5]==10 && e->stack[0]==10);

    // select of v128s: both halves, in place too
    mrreset(e);
    e->stack[0] = 1;  e->stack[1] = 2;
    e->stack[2] = 3;  e->stack[3] = 4;
    e->stack[4] = 0;  e->stack[5] = 7;
    sel = mrop(e, IR_SELECTV);
    sel[1].r = {6, 0, 2, 4};
    sel = mrop(e, IR_SELECTV);
    sel[1].r = {8, 0, 2, 5};
    sel = mrop(e, IR_SELECTV);
    sel[1].r = {0, 2, 0, 5};
    expect(mrgo(e) == SWASHM_OK);
    expect(e->stack[6]==3 && e->stack[7]==4);
    expect(e->stack[8]==1 && e->stack[9]==2);
    expect(e->stack[0]==3 && e->stack[1]==4);

    // Constants: CONST32 zero-extends; CONSTV copies the image as is
    mrreset(e);
    Cell *k = mrri(e, IR_CONST32, 0, 0, -2);
    k = mrop(e, IR_CONST64);
    k[1].r.d = 1;
    k[2].k   = 0x8000000000000001;
    k = mrop(e, IR_CONSTV);
    k[1].r.d = 2;
    k[2].k   = 0x0706050403020100;
    k[3].k   = 0x0f0e0d0c0b0a0908;
    expect(mrgo(e) == SWASHM_OK);
    expect(e->stack[0] == 0xfffffffe);
    expect(e->stack[1] == 0x8000000000000001);
    expect(e->stack[2]==0x0706050403020100 && e->stack[3]==0x0f0e0d0c0b0a0908);
    expect(e->stack[4] == 0xdeadbeef);

    // COPY, and MOVE as memmove both ways
    mrreset(e);
    for (i32 i = 0; i < 8; i++) {
        e->stack[i] = (u64)(i + 1);
    }
    Cell *mv = mrop(e, IR_COPY);
    mv[1].r = {10, 3, 0, 0};
    mv = mrop(e, IR_MOVE);
    mv[1].r = {2, 0, 4, 0};                 // up, overlapping
    expect(mrgo(e) == SWASHM_OK);
    expect(e->stack[10] == 4);
    expect(e->stack[1]==2 && e->stack[2]==1 && e->stack[5]==4);
    expect(e->stack[6] == 7);
    mrclear(e);
    mv = mrop(e, IR_MOVE);
    mv[1].r = {0, 2, 4, 0};                 // down
    mv = mrop(e, IR_MOVE);
    mv[1].r = {20, 0, 0, 0};                // n = 0
    expect(mrgo(e) == SWASHM_OK);
    expect(e->stack[0]==1 && e->stack[3]==4 && e->stack[4]==3);
    expect(e->stack[20] == 0xdeadbeef);
    expect(x->fuel == 1000);
}

static void unit_memref_helpers()
{
    // Little-endian on every host
    u8 b[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    expect(load16(b) == 0x0201);
    expect(load32(b+1) == 0x05040302);
    expect(load64(b) == 0x0807060504030201);
    store16(b, 0xaabb);
    expect(b[0]==0xbb && b[1]==0xaa && b[2]==3);
    store32(b+3, 0x11223344);
    expect(b[3]==0x44 && b[6]==0x11 && b[7]==8);
    store64(b, 0x0102030405060708);
    expect(b[0]==8 && b[7]==1);

    // Families: a ValType's or a canonical type's low byte
    expect(reffamily(VT_FUNCREF) == RF_FUNC);
    expect(reffamily(HT_NOFUNC) == RF_FUNC);
    expect(reffamily(VT_CONCRETE | 5u<<VT_INDEX) == RF_FUNC);
    expect(reffamily((u64)7<<CV_INDEX | VT_CONCRETE) == RF_FUNC);
    expect(reffamily(VT_EXTERNREF)==RF_EXTERN && reffamily(HT_NOEXTERN)==RF_EXTERN);
    expect(reffamily(VT_EXNREF)==RF_EXN && reffamily(HT_NOEXN)==RF_EXN);
    expect(reffamily(HT_ANY)==RF_ANY && reffamily(HT_NONE)==RF_ANY);
    expect(reffamily(VT_I32) == RF_NONE);

    u8 bits[2] = {};
    segdrop(bits, 9);
    expect(bits[0]==0 && bits[1]==2);
    expect(segdropped(bits, 9) && !segdropped(bits, 8));
}

// I32LOAD8UBRTABLE (§6.13), hand-linked before its BRTABLE: in-range
// and default edges, the value left in its slot, a trapping load that
// writes nothing, a stop at the table that resumes from the slot even
// when memory changed meanwhile, and a jump straight to the table.
static Cell *mrbrtable(MrEnv *e)
{
    mrclear(e);
    mrri(e, IR_I32LOAD8UBRTABLE, 5, 3, 1);   // stack[3] + 1
    Cell *t = e->ir + e->len;
    e->len += 3 + 3;                        // k = 2: 0, 1, the default
    for (i32 i = 0; i < 6; i++) {
        t[i].k = 0;
    }
    t[0].h    = e->labels[IR_BRTABLE];
    t[1].r.a  = 5;
    t[2].w.lo = 2;
    i32   at[3];
    Cell *br[2];
    for (i32 k = 0; k < 3; k++) {           // arm k: stack[7] = 100*(k+1)
        at[k] = e->len;
        mrri(e, IR_CONST32, 7, 0, 100*(k+1));
        if (k < 2) {
            br[k] = mrop(e, IR_BR);         // to the end, mrgo's EXIT
        }
    }
    for (i32 k = 0; k < 2; k++) {
        br[k][1].br.disp = (i32)(e->ir + e->len - (br[k] + 1));
    }
    for (i32 k = 0; k < 3; k++) {
        t[3+k].br.disp = (i32)(at[k] - (t+3+k - e->ir));
        t[3+k].br.cost = (u16)(k + 1);
    }
    return t;
}

static void unit_memref_brtable(MrEnv *e)
{
    swashm_Exec *x = &e->x;
    for (i32 v = 0; v < 5; v++) {
        mrreset(e);
        mrbrtable(e);
        mrmembuf[101] = (u8)v;
        e->stack[3]   = 100;
        expect(mrgo(e) == SWASHM_OK);
        i32 k = v<2 ? v : 2;
        expect(e->stack[5]==(u64)v && e->stack[7]==(u64)(100*(k+1)));
        expect(x->fuel == 1000-(k+1));
    }

    // The table reads (u32) of the slot: a byte is never out of range
    // here, so the 255 edge takes the default
    mrreset(e);
    mrbrtable(e);
    mrmembuf[101] = 255;
    e->stack[3]   = 100;
    expect(mrgo(e)==SWASHM_OK && e->stack[5]==255 && e->stack[7]==300);

    // Out of bounds: a trap at the load, before the table, writing nothing
    mrreset(e);
    mrbrtable(e);
    e->stack[3] = 65535;
    expect(mrgo(e) == SWASHM_TRAP);
    expect(x->trap==SWASHM_TRAP_MEMORY && x->r.ip==e->ir);
    expect(e->stack[5]==0xdeadbeef && e->stack[7]==0xdeadbeef);
    expect(x->fuel == 1000);

    // A stop at the table: the load is done and in its slot, so the host
    // may rewrite the byte, and the resume still takes the loaded arm
    mrreset(e);
    Cell *t = mrbrtable(e);
    mrmembuf[101] = 1;
    e->stack[3]   = 100;
    x->fuel       = 1;
    expect(mrgo(e) == SWASHM_OUTOFFUEL);
    expect(x->r.ip==t && x->need==2 && x->fuel==1);
    expect(e->stack[5]==1 && e->stack[7]==0xdeadbeef);
    mrmembuf[101] = 0;
    x->fuel = 10;
    expect(mrresume(e) == SWASHM_OK);
    expect(e->stack[7]==200 && x->fuel==8);

    // A jump to the table itself reads its slot
    mrreset(e);
    t = mrbrtable(e);
    mrop(e, IR_EXIT);
    e->code.len = e->len;
    e->stack[5] = 0;
    x->r.ip   = t;
    x->r.fp   = e->stack;
    x->r.rec  = e->recs;
    x->r.inst = &e->inst;
    expect(run(x, 0)==SWASHM_OK && e->stack[7]==100 && x->fuel==999);
}

// COPYCOPY (§6.13), hand-linked: the cells of COPYs, all but the last
// labeled as the pair they begin, run from cell 2*from.
static i32 mrcopies(MrEnv *e, i32 n, u16 (*c)[2], i32 from)
{
    mrreset(e);
    for (i32 i = 0; i < 16; i++) {
        e->stack[i] = 0x1111111111111111 * (u64)i;
    }
    for (i32 i = 0; i < n; i++) {
        Cell *ip = mrop(e, i<n-1 ? IR_COPYCOPY : IR_COPY);
        ip[1].r = {c[i][0], c[i][1], 0, 0};
    }
    Cell *exit = mrop(e, IR_EXIT);
    e->code.len = e->len;
    swashm_Exec *x = &e->x;
    x->r.ip   = e->ir + 2*from;
    x->r.fp   = e->stack;
    x->r.rec  = e->recs;
    x->r.inst = &e->inst;
    i32 status = run(x, 0);
    expect(x->r.ip==exit && x->fuel==1000);
    return status;
}

static void unit_memref_copycopy(MrEnv *e)
{
    u64 k = 0x1111111111111111;

    // Each copy reads what the one before it wrote: in a pair, from one
    // pair to the next, and with one left over
    u16 chain[][2] = {{8, 3}, {9, 8}, {10, 9}, {11, 10}, {12, 11}};
    for (i32 n = 2; n <= 5; n++) {
        expect(mrcopies(e, n, chain, 0) == SWASHM_OK);
        for (i32 i = 0; i < 5; i++) {
            expect(e->stack[8+i] == k*(u64)(i<n ? 3 : 8+i));
        }
    }

    // A jump to a pair's second COPY runs it and not the first, whether
    // it is the last or begins a pair itself
    expect(mrcopies(e, 2, chain, 1) == SWASHM_OK);
    expect(e->stack[8]==8*k && e->stack[9]==8*k && e->stack[10]==10*k);
    expect(mrcopies(e, 4, chain, 1) == SWASHM_OK);
    expect(e->stack[8]==8*k && e->stack[9]==8*k && e->stack[10]==8*k);
    expect(e->stack[11]==8*k && e->stack[12]==12*k);

    // Each other's slots: no swap, as the second reads after the first
    // wrote. Through a third slot, a swap
    u16 both[][2] = {{1, 2}, {2, 1}};
    expect(mrcopies(e, 2, both, 0) == SWASHM_OK);
    expect(e->stack[1]==2*k && e->stack[2]==2*k);
    u16 swap[][2] = {{9, 1}, {1, 2}, {2, 9}};
    expect(mrcopies(e, 3, swap, 0) == SWASHM_OK);
    expect(e->stack[1]==2*k && e->stack[2]==k && e->stack[9]==k);

    // Up and down one slot, and one slot twice
    u16 up[][2] = {{4, 3}, {3, 2}};
    expect(mrcopies(e, 2, up, 0) == SWASHM_OK);
    expect(e->stack[4]==3*k && e->stack[3]==2*k);
    u16 same[][2] = {{4, 3}, {4, 5}};
    expect(mrcopies(e, 2, same, 0) == SWASHM_OK);
    expect(e->stack[4]==5*k && e->stack[5]==5*k && e->stack[3]==3*k);

    // The halves of a v128, which the next instruction reads whole, byte
    // by byte, since a slot has its bytes in Wasm's order on any host
    mrreset(e);
    e->stack[0] = 0xffffffffffffffff;
    e->stack[1] = 0x0123456789abcdef;
    mrop(e, IR_COPYCOPY)[1].r = {6, 0, 0, 0};
    mrop(e, IR_COPY)[1].r     = {7, 1, 0, 0};
    mrop(e, IR_I8X16ADD)[1].r = {8, 6, 6, 0};
    expect(mrgo(e) == SWASHM_OK);
    expect(e->stack[6]==e->stack[0] && e->stack[7]==e->stack[1]);
    expect(e->stack[8]==0xfefefefefefefefe && e->stack[9]==0x02468ace12569ade);
}

static void unit_memref()
{
    static MrEnv env;

    // One name, one function: the table.init evaluator is tableinitseg,
    // apart from store.cpp's tableinit, so neither is overloaded (taking
    // an overloaded name's address without a target type won't compile)
    expect(&tableinit != 0);
    expect(&tableinitseg != 0);

    expect(run(0, &env.labels) == 0);
    unit_memref_helpers();
    unit_memref_mem(&env);
    unit_memref_grow(&env);
    unit_memref_bulk(&env);
    unit_memref_table(&env);
    unit_memref_misc(&env);
    unit_memref_brtable(&env);
    unit_memref_copycopy(&env);
}
