// unit_core.inc: unit tests for run()'s control handlers, host calls,
// reentry, stops and fuel exactness, on hand-linked IR (§7)
//
// Included by unit.cpp, which provides expect and has included the whole
// unity build. Owner: M2 core; M6 tail adds the tail calls.
//
// The other handlers are still stubs here, so these programs compute
// with host functions: dec and inc add -1 and +1 to an i32 in place,
// probe records its swashm_Call and returns what the test asks, and
// reenter runs a function on its own exec, nested, as invoke will.
//
// This is free and unencumbered software released into the public domain.

// One store, two instances of one module, and an exec, all static. The
// module's codes take consecutive stretches of ir, in order, so codeat
// and the SWASHM_TEST slot checks find them. Function indexes 0-5 are
// the module's codes in inst, 6-9 host functions, 10 a code in inst2.
enum {
    CF_DEC = 6, CF_INC = 7, CF_PROBE = 8, CF_REENTER = 9, CF_OTHER = 10,
    CF_COUNT = 11,
};

struct Core {
    u64             stack[256];
    Frame           recs[16];
    Activation      acts[4];
    u8              sentinel[8];
    swashm_Memory   mem0, mem1;
    swashm_Module   mod;
    Code            codes[6];
    i32             ncodes;
    swashm_Instance inst, inst2;
    swashm_Func     funcs[CF_COUNT];
    swashm_Func    *fptrs[CF_COUNT];
    CanonType       types[3];
    CanonType      *tptrs[3];
    u64             tvals[3][4];
    swashm_Table    table;
    swashm_Table   *tables[1];
    u64             elems[4];
    swashm_Store    store;
    swashm_Exec     x;
    Cell            ir[256];
    i32             len;
};

struct CoreProbe {
    i32              calls;
    swashm_Call      last;
    swashm_Instance *callers[4];
    u64             *top;
    swashm_Func     *target;        // x->r.target during the call
    i32              ret;           // the status to return
    u64              result;        // written to slot 0 unless yielding
    i32              yields;        // return YIELDED this many times first
    b32              interrupt;     // request an interrupt while running
};

static Core          core;
static CoreProbe     coreprobe;
static void *const  *corelabels;

static i32 coredec(swashm_Call *call)
{
    call->slots[0] = (u32)(call->slots[0] - 1);
    return SWASHM_OK;
}

static i32 coreinc(swashm_Call *call)
{
    call->slots[0] = (u32)(call->slots[0] + 1);
    return SWASHM_OK;
}

static i32 coreprobefn(swashm_Call *call)
{
    CoreProbe *p = &coreprobe;
    if (p->calls < countof(p->callers)) {
        p->callers[p->calls] = call->caller;
    }
    p->calls++;
    p->last = *call;
    p->top    = call->exec->r.top;
    p->target = call->exec->r.target;
    if (p->interrupt) {
        swashm_Exec *x = call->exec;
        __atomic_store_n(&x->interrupt, 1, __ATOMIC_RELAXED);
    }
    if (p->yields > 0) {
        p->yields--;
        return SWASHM_YIELDED;
    }
    call->slots[0] = p->result;
    return p->ret;
}

// Run call->user, a Wasm function, on this exec as a nested activation,
// as invoke does: the arguments at x->r.top, the outer registers saved in
// x->acts and restored afterwards.
static i32 corereenter(swashm_Call *call)
{
    swashm_Exec *x = call->exec;
    Regs outer = x->r;
    x->acts[x->depth].outer = outer;
    x->acts[x->depth].host  = call->func;
    x->depth++;
    x->r.fp     = x->r.top;
    x->r.fp[0]  = call->slots[0];
    x->r.ip     = x->stub;
    x->r.target = (swashm_Func *)call->user;
    x->r.inst   = x->r.target->inst;
    i32 status  = run(x, 0);
    u64 result  = outer.top[0];
    x->depth--;
    x->r = outer;
    if (status != SWASHM_OK) {
        return status;
    }
    call->slots[0] = result;
    return SWASHM_OK;
}

// A function type of canonical value types, params then results.
static void coretype(i32 i, i32 np, i32 nr, u64 a, u64 b, u64 c)
{
    CanonType *t = core.types + i;
    t->magic    = M_TYPE;
    t->id       = (u32)i;
    t->kind     = DT_FUNC;
    t->nparams  = np;
    t->nresults = nr;
    t->pslots   = np;
    t->rslots   = nr;
    t->vals     = core.tvals[i];
    t->vals[0]  = a;
    t->vals[1]  = b;
    t->vals[2]  = c;
    t->store    = &core.store;
    core.tptrs[i] = t;
}

static void corereset(void *const *labels)
{
    corelabels = labels;
    core       = Core{};
    coreprobe  = CoreProbe{};
    for (i32 i = 0; i < countof(core.stack); i++) {
        core.stack[i] = 0xdeadbeef;
    }

    swashm_Store *s = &core.store;
    s->magic          = M_STORE;
    s->conf.reentry   = 4;
    s->empty.magic    = M_MEM;
    s->empty.base     = core.sentinel;
    s->hostinst.magic = M_INSTANCE;
    s->hostinst.store = s;
    s->hostinst.mem0  = &s->empty;

    core.mem0.magic = M_MEM;
    core.mem0.base  = core.sentinel;
    core.mem1       = core.mem0;
    core.mem1.size  = 65536;            // tells the two pairs apart

    coretype(0, 1, 1, VT_I32, VT_I32, 0);               // (i32) -> (i32)
    coretype(1, 2, 1, VT_I32, VT_I32, VT_FUNCREF);      // probe's
    coretype(2, 1, 1, VT_I32, VT_FUNCREF, 0);           // (i32) -> (funcref)

    core.mod.magic = M_MODULE;
    core.mod.codes = core.codes;

    swashm_Instance *insts[2] = {&core.inst, &core.inst2};
    swashm_Memory   *mems[2]  = {&core.mem0, &core.mem1};
    for (i32 i = 0; i < 2; i++) {
        insts[i]->magic  = M_INSTANCE;
        insts[i]->module = &core.mod;
        insts[i]->store  = s;
        insts[i]->types  = core.tptrs;
        insts[i]->funcs  = core.fptrs;
        insts[i]->tables = core.tables;
        insts[i]->mem0   = mems[i];
    }

    for (i32 i = 0; i < CF_COUNT; i++) {
        swashm_Func *f = core.funcs + i;
        f->magic = M_FUNC;
        f->store = s;
        f->type  = core.types;
        f->inst  = &core.inst;
        f->code  = i < countof(core.codes) ? core.codes+i : core.codes+1;
        core.fptrs[i] = f;
    }
    core.funcs[CF_OTHER].inst = &core.inst2;
    swashm_HostFunc fns[4] = {coredec, coreinc, coreprobefn, corereenter};
    for (i32 i = 0; i < 4; i++) {
        core.funcs[CF_DEC+i].host = 1;
        core.funcs[CF_DEC+i].fn   = fns[i];
        core.funcs[CF_DEC+i].code = 0;
        core.funcs[CF_DEC+i].inst = 0;
    }
    core.funcs[CF_PROBE].type = core.types + 1;
    core.funcs[CF_PROBE].user = &coreprobe;

    core.table.magic = M_TABLE;
    core.table.elems = core.elems;
    core.table.size  = countof(core.elems);
    core.table.cap   = countof(core.elems);
    core.table.type  = VT_FUNCREF;
    core.tables[0]   = &core.table;

    swashm_Exec *x = &core.x;
    x->magic     = M_EXEC;
    x->store     = s;
    x->stack     = core.stack;
    x->stackend  = core.stack + countof(core.stack);
    x->recs      = core.recs;
    x->recend    = core.recs + countof(core.recs);
    x->acts      = core.acts;
    x->fuel      = 1000;
    x->slice     = 1<<20;
    x->stub[0].h = labels[IR_ENTER];
    x->stub[2].h = labels[IR_EXIT];
}

// Start the next code, which must follow the previous one in ir.
static Code *corecode(i32 pslots, i32 rslots, i32 frameslots, i32 zfrom,
                      i32 zcount, u32 cost)
{
    Code *c = core.codes + core.ncodes++;
    c->ir         = core.ir + core.len;
    c->pslots     = (u16)pslots;
    c->rslots     = (u16)rslots;
    c->frameslots = (u16)frameslots;
    c->zfrom      = (u16)zfrom;
    c->zcount     = (u16)zcount;
    c->cost       = cost;
    core.mod.nfuncs = core.ncodes;
    return c;
}

// Append an instruction of n cells, linked, and close the current code
// around it.
static Cell *coreop(i32 op, i32 n)
{
    Cell *c = core.ir + core.len;
    core.len += n;
    c[0].h = corelabels[op];
    Code *code = core.codes + core.ncodes - 1;
    code->len = (i32)(core.ir + core.len - code->ir);
    return c;
}

static void corebr(Cell *br, Cell *to, i32 cost)
{
    br->br.disp = (i32)(to - br);
    br->br.cost = (u16)cost;
}

static Cell *corecall(i32 op, i32 base, i32 code)
{
    Cell *c = coreop(op, 3);
    c[1].r.d = (u16)base;
    c[2].p   = core.codes + code;
    return c;
}

static Cell *corecallx(i32 base, i32 func)
{
    Cell *c = coreop(IR_CALLX, 2);
    c[1].ri.d = (u16)base;
    c[1].ri.i = func;
    return c;
}

static Cell *coreret1(i32 a)
{
    Cell *c = coreop(IR_RET1, 2);
    c[1].r.a = (u16)a;
    return c;
}

static Cell *coreretn(i32 a, i32 n)
{
    Cell *c = coreop(IR_RETN, 2);
    c[1].r.a = (u16)a;
    c[1].r.b = (u16)n;
    return c;
}

// Call function f through the stub with arguments at stack[0..).
static i32 corerun(i32 f, u64 a, u64 b, u64 c)
{
    swashm_Exec *x = &core.x;
    core.stack[0] = a;
    core.stack[1] = b;
    core.stack[2] = c;
    x->r.ip     = x->stub;
    x->r.fp     = core.stack;
    x->r.top    = core.stack;
    x->r.rec    = core.recs;
    x->r.target = core.fptrs[f];
    x->r.inst   = core.fptrs[f]->host ? &core.store.hostinst
                                      : core.fptrs[f]->inst;
    return run(x, 0);
}

// Branches: costs on taken and fall edges, i32 tests truncating, moves.
static void unit_corebranch(void *const *labels)
{
    swashm_Exec *x = &core.x;

    // BR skips the trap and charges its cell
    corereset(labels);
    corecode(1, 1, 5, 1, 0, 2);
    Cell *br = coreop(IR_BR, 2);
    Cell *tr = coreop(IR_TRAP, 2);
    tr[1].w.lo = SWASHM_TRAP_UNREACHABLE;
    Cell *rt = coreret1(0);
    corebr(br+1, rt, 5);
    expect(corerun(0, 42, 0, 0) == SWASHM_OK);
    expect(core.stack[0]==42 && x->fuel==1000-2-5);
    expect(x->r.ip==x->stub+2 && x->r.rec==core.recs);

    // BRZ, BRNZ and their 64-bit forms: taken returns s2, fall s1
    i32 ops[4]   = {IR_BRZ, IR_BRNZ, IR_BRZ64, IR_BRNZ64};
    u64 conds[4] = {0, 1, 1ull<<32, 0xffffffff00000001};
    for (i32 o = 0; o < 4; o++) {
        for (i32 k = 0; k < 4; k++) {
            corereset(labels);
            corecode(3, 1, 7, 3, 0, 1);
            Cell *b = coreop(ops[o], 3);
            b[1].r.a = 0;
            b[1].r.c = 7;
            coreret1(1);
            corebr(b+2, coreret1(2), 3);
            u64 v = conds[k];
            b32 z = o<2 ? !(u32)v : !v;
            b32 taken = (o&1) ? !z : z;
            expect(corerun(0, v, 111, 222) == SWASHM_OK);
            expect(core.stack[0] == (taken ? 222u : 111u));
            expect(x->fuel == 1000 - 1 - (taken ? 3 : 7));
        }
    }

    // BRM moves a span with memmove semantics, then branches
    i32 dsts[3] = {0, 1, 0};
    i32 srcs[3] = {1, 0, 2};
    i32 ns[3]   = {2, 2, 1};
    u64 want[3][3] = {{20, 30, 30}, {10, 10, 20}, {30, 20, 30}};
    for (i32 k = 0; k < 3; k++) {
        corereset(labels);
        corecode(3, 3, 7, 3, 0, 1);
        Cell *b = coreop(IR_BRM, 3);
        b[1].r.d = (u16)dsts[k];
        b[1].r.a = (u16)srcs[k];
        b[1].r.b = (u16)ns[k];
        corebr(b+2, coreretn(0, 3), 4);
        expect(corerun(0, 10, 20, 30) == SWASHM_OK);
        expect(core.stack[0]==want[k][0] && core.stack[1]==want[k][1]);
        expect(core.stack[2]==want[k][2] && x->fuel==1000-1-4);
    }

    // BRCOPY copies one whole slot, then branches; out of fuel it stops
    // at itself, having written nothing
    corereset(labels);
    corecode(3, 1, 7, 3, 0, 1);
    Cell *bc = coreop(IR_BRCOPY, 3);
    bc[1].r.d = 2;
    bc[1].r.a = 0;
    coreret1(1);
    corebr(bc+2, coreret1(2), 5);
    expect(corerun(0, 1ull<<40 | 7, 20, 30) == SWASHM_OK);
    expect(core.stack[0]==(1ull<<40 | 7) && x->fuel==1000-1-5);
    x->fuel = 1 + 4;
    expect(corerun(0, 10, 20, 30)==SWASHM_OUTOFFUEL && x->need==5);
    expect(x->r.ip==bc && core.stack[2]==30 && x->fuel==4);

    // BRCM moves only when taken; its fall cost is a u32
    for (i32 k = 0; k < 3; k++) {
        corereset(labels);
        corecode(4, 2, 8, 4, 0, 1);
        Cell *b = coreop(IR_BRCM, 4);
        b[1].r.d  = 0;
        b[1].r.a  = 1;
        b[1].r.b  = 2;
        b[1].r.c  = 3;
        b[2].w.lo = 70000;
        corebr(b+3, coreretn(0, 2), 3);
        x->fuel = 100000;
        u64 cond = k==0 ? 0 : k==1 ? 5 : 1ull<<32;
        b32 taken = k == 1;
        core.stack[3] = cond;
        expect(corerun(0, 10, 20, 30) == SWASHM_OK);
        expect(core.stack[0]==(taken ? 20u : 10u));
        expect(core.stack[1]==(taken ? 30u : 20u));
        expect(x->fuel == 100000 - 1 - (taken ? 3 : 70000));
    }

    // BRTABLE: each entry its own dst and cost, the default past the end
    // (u32 index), and n of 0, 1 and 2 values
    for (i32 n = 0; n <= 2; n++) {
        u64 idxs[5] = {0, 1, 2, 0xffffffff, (1ull<<32) | 1};
        i32 hit[5]  = {0, 1, 2, 2, 1};
        for (i32 k = 0; k < 5; k++) {
            corereset(labels);
            corecode(3, 1, 8, 3, 0, 1);
            Cell *b = coreop(IR_BRTABLE, 3+3);
            b[1].r.a  = 0;
            b[1].r.b  = 1;
            b[1].r.c  = (u16)n;
            b[2].w.lo = 2;
            Cell *t0 = coreret1(3);
            Cell *t1 = coreret1(4);
            Cell *t2 = coreret1(6);
            corebr(b+3, t0, 1);  b[3].br.x = 3;
            corebr(b+4, t1, 2);  b[4].br.x = 4;
            corebr(b+5, t2, 3);  b[5].br.x = 6;
            core.stack[3] = core.stack[4] = core.stack[6] = 9;
            expect(corerun(0, idxs[k], 55, 66) == SWASHM_OK);
            i32 h = hit[k];
            expect(core.stack[0] == (n ? 55u : 9u));
            expect(x->fuel == 1000 - 1 - (h + 1));
            i32 dst = h==0 ? 3 : h==1 ? 4 : 6;
            if (n == 2) {
                expect(core.stack[dst+1] == 66);
            }
            i32 past = dst + n;             // the slot after the moved span
            b32 nine = past==3 || past==4 || past==6;
            expect(core.stack[past] == (nine ? 9u : 0xdeadbeef));
        }
    }

    // FUEL charges w.lo; TRAP traps with w.lo, keeping the prepaid rest
    corereset(labels);
    corecode(1, 1, 5, 1, 0, 2);
    Cell *fu = coreop(IR_FUEL, 2);
    fu[1].w.lo = 300;
    tr = coreop(IR_TRAP, 2);
    tr[1].w.lo = SWASHM_TRAP_DIVZERO;
    expect(corerun(0, 0, 0, 0) == SWASHM_TRAP);
    expect(x->trap==SWASHM_TRAP_DIVZERO && x->fuel==1000-2-300);
    expect(x->r.ip==tr && x->r.rec==core.recs+1);
    x->fuel = 299;
    expect(corerun(0, 0, 0, 0)==SWASHM_OUTOFFUEL && x->need==300);
    expect(x->r.ip==fu && x->fuel==297);
}

// The code of R(n) = n ? inc(R(dec(n))) : 0, as code 0: entry 1, fall 3,
// taken 1, so R(n) takes 4n + 2 fuel, and n + 1 frame records.
static void corerecursive(i32 callop)
{
    corecode(1, 1, 5, 1, 0, 1);
    Cell *b = coreop(IR_BRZ, 3);
    b[1].r.a = 0;
    b[1].r.c = 3;
    corecallx(0, CF_DEC);
    corecall(callop, 0, 0);
    corecallx(0, CF_INC);
    coreop(IR_RETP, 1);
    corebr(b+2, coreop(IR_RETP, 1), 1);
}

// Calls: each variant's zeroing, results, records, exhaustion.
static void unit_corecall(void *const *labels)
{
    swashm_Exec *x = &core.x;

    // Recursion through each direct call variant
    i32 callops[3] = {IR_CALL, IR_CALLZ0, IR_CALLZ4};
    for (i32 k = 0; k < 3; k++) {
        corereset(labels);
        corerecursive(callops[k]);
        expect(corerun(0, 9, 0, 0) == SWASHM_OK);
        expect(core.stack[0]==9 && x->fuel==1000-(4*9+2));
        expect(x->r.rec==core.recs && x->r.ip==x->stub+2);
    }

    // 15 deep needs 16 records, all there are; 16 deep is exhausted at
    // the 17th, before its charge, even when the fuel ran out with it
    corereset(labels);
    corerecursive(IR_CALLZ4);
    expect(corerun(0, 15, 0, 0)==SWASHM_OK && core.stack[0]==15);
    corereset(labels);
    corerecursive(IR_CALLZ4);
    expect(corerun(0, 16, 0, 0) == SWASHM_EXHAUSTED);
    expect(x->fuel==1000-16*4 && x->r.rec==x->recend);
    expect(x->r.ip == core.codes[0].ir+5);
    corereset(labels);
    corerecursive(IR_CALLZ4);
    x->fuel = 16*4;
    expect(corerun(0, 16, 0, 0)==SWASHM_EXHAUSTED && x->fuel==0);

    // The value stack: a callee frame past stackend, found before the
    // charge, at the call
    corereset(labels);
    corecode(1, 1, 5, 1, 0, 1);
    Cell *call = corecall(IR_CALLZ0, 2, 1);
    coreret1(2);
    corecode(1, 1, 5, 1, 0, 1);
    coreop(IR_RETP, 1);
    x->stackend = core.stack + 6;
    expect(corerun(0, 0, 0, 1) == SWASHM_EXHAUSTED);
    expect(x->r.ip==call && x->fuel==999 && x->r.rec==core.recs+1);
    x->stackend = core.stack + 7;
    expect(corerun(0, 0, 0, 1)==SWASHM_OK && core.stack[0]==1);

    // Zeroing: CALL and CALLX with zcount > 4 zero exactly zcount slots,
    // CALLZ4 and CALLX with zcount <= 4 four, CALLZ0 none. The callee
    // returns its locals and the slot past them; the caller passes them on.
    struct { i32 op, zcount, zeros; } zs[] = {
        {IR_CALL, 6, 6}, {IR_CALL, 0, 0}, {IR_CALLZ4, 2, 4},
        {IR_CALLZ0, 0, 0}, {IR_CALLX, 6, 6}, {IR_CALLX, 2, 4},
        {IR_CALLX, 0, 4},
    };
    for (i32 k = 0; k < countof(zs); k++) {
        i32 n = zs[k].zeros + 1;
        corereset(labels);
        corecode(0, n, 2+n+4, 0, 0, 1);
        if (zs[k].op == IR_CALLX) {
            corecallx(2, 1);
        } else {
            corecall(zs[k].op, 2, 1);
        }
        coreretn(2, n);
        corecode(0, n, n+4, 0, zs[k].zcount, 1);
        coreretn(0, n);
        expect(corerun(0, 0xdeadbeef, 0xdeadbeef, 0xdeadbeef) == SWASHM_OK);
        for (i32 i = 0; i < n-1; i++) {
            expect(core.stack[i] == 0);
        }
        expect(core.stack[n-1] == 0xdeadbeef);
        expect(x->fuel == 1000-2);
    }

    // RETN of two results with an overlapping span, RET1 of a local
    corereset(labels);
    corecode(3, 2, 7, 3, 0, 0);
    coreretn(1, 2);
    expect(corerun(0, 1, 2, 3)==SWASHM_OK);
    expect(core.stack[0]==2 && core.stack[1]==3);

    // Another instance: CALLX switches, the return switches back, and a
    // stop rerunning the call does not double charge
    corereset(labels);
    corecode(1, 1, 5, 1, 0, 1);
    corecallx(0, CF_OTHER);
    corecallx(0, CF_PROBE);
    coreop(IR_RETP, 1);
    corecode(1, 1, 5, 1, 0, 2);
    corecallx(0, CF_PROBE);
    coreop(IR_RETP, 1);
    core.funcs[CF_PROBE].type = core.types;
    coreprobe.result = 5;
    expect(corerun(0, 1, 0, 0)==SWASHM_OK && core.stack[0]==5);
    expect(coreprobe.calls == 2);
    expect(coreprobe.callers[0]==&core.inst2);
    expect(coreprobe.callers[1]==&core.inst);
    expect(x->fuel == 1000-3 && x->r.inst==&core.inst);
}

// CALLI: bounds, null, then the type, then Wasm or host.
static void unit_corecalli(void *const *labels)
{
    swashm_Exec *x = &core.x;
    struct { u64 idx; i32 status, trap; u64 result; } cs[] = {
        {0, SWASHM_OK, 0, 8},
        {(1ull<<32), SWASHM_OK, 0, 8},
        {1, SWASHM_TRAP, SWASHM_TRAP_UNINITIALIZED, 0},
        {2, SWASHM_OK, 0, 6},
        {3, SWASHM_TRAP, SWASHM_TRAP_SIGNATURE, 0},
        {4, SWASHM_TRAP, SWASHM_TRAP_UNDEFINED, 0},
        {0xffffffff, SWASHM_TRAP, SWASHM_TRAP_UNDEFINED, 0},
    };
    for (i32 k = 0; k < countof(cs); k++) {
        corereset(labels);
        corecode(2, 1, 6, 2, 0, 1);
        Cell *ci = coreop(IR_CALLI, 3);
        ci[1].r.d  = 1;
        ci[1].r.a  = 0;
        ci[2].w.lo = 0;
        ci[2].w.hi = 0;
        coreret1(1);
        corecode(1, 1, 5, 1, 0, 2);
        corecallx(0, CF_INC);
        coreop(IR_RETP, 1);
        core.elems[0] = (u64)(uptr)(core.funcs + 1);
        core.elems[1] = 0;
        core.elems[2] = (u64)(uptr)(core.funcs + CF_DEC);
        core.elems[3] = (u64)(uptr)(core.funcs + CF_PROBE);
        i32 status = corerun(0, cs[k].idx, 7, 0);
        expect(status == cs[k].status);
        if (status == SWASHM_OK) {
            expect(core.stack[0] == cs[k].result);
            expect(x->fuel == 1000 - 1 - (cs[k].result==8 ? 2 : 0));
        } else {
            expect(x->trap==cs[k].trap && x->r.ip==ci && x->fuel==999);
            expect(coreprobe.calls == 0);
        }
    }
}

// Host calls: the swashm_Call, resumed, the status mapping, results.
static void unit_corehost(void *const *labels)
{
    swashm_Exec *x = &core.x;

    // probe at base 1 of a (i32 i32) -> (i32) function; returns its slot
    #define COREPROBEPROG                                                   \
        corereset(labels);                                                  \
        corecode(2, 1, 6, 2, 0, 3);                                         \
        corecallx(1, CF_PROBE);                                             \
        coreret1(1)

    COREPROBEPROG;
    swashm_Func *pf = core.funcs + CF_PROBE;
    pf->type = core.types;
    expect(corerun(0, 0, 40, 0) == SWASHM_OK);
    expect(core.stack[0]==0 && x->fuel==997);
    swashm_Call *last = &coreprobe.last;
    expect(coreprobe.calls==1 && last->exec==x && last->caller==&core.inst);
    expect(last->func==pf && last->type==(swashm_FuncType *)core.types);
    expect(last->user==&coreprobe && last->slots==core.stack+1);
    expect(last->nparams==1 && last->nresults==1 && !last->resumed);
    expect(coreprobe.top == core.stack+2);

    // x->r.target is the host function while it runs, for invoke's
    // backtrace record, and is restored afterwards
    expect(coreprobe.target==pf && x->r.target==core.fptrs[0]);

    // An i32 result is zero-extended: "upper bits ignored out"
    COREPROBEPROG;
    pf->type = core.types;
    coreprobe.result = 0xdeadbeef00000005u;
    expect(corerun(0, 0, 40, 0)==SWASHM_OK && core.stack[0]==5);

    // Two params, a funcref result: x->r.top past the larger count; null
    // is a valid result, anything else not a funcref of this store
    COREPROBEPROG;
    expect(corerun(0, 0, 40, 0)==SWASHM_OK && coreprobe.top==core.stack+3);
    expect(last->nparams==2 && last->nresults==1);
    COREPROBEPROG;
    coreprobe.result = (u64)(uptr)pf;
    expect(corerun(0, 0, 40, 0) == SWASHM_TRAP);
    expect(x->trap == SWASHM_TRAP_HOST);
    swashm_Str msg = {x->msg, x->msglen};
    expect(streq(msg, cstr("host function returned an invalid reference")));

    // YIELDED stops at the call, charging nothing more on the rerun,
    // which is told it was resumed; the mark is then cleared
    COREPROBEPROG;
    pf->type = core.types;
    coreprobe.yields = 1;
    coreprobe.result = 77;
    expect(corerun(0, 0, 40, 0) == SWASHM_YIELDED);
    Cell *callx = core.codes[0].ir;
    expect(x->r.ip==callx && x->fuel==997 && x->r.rec==core.recs+1);
    expect(x->resumehost==pf && x->resumeip==callx);
    expect(run(x, 0)==SWASHM_OK && core.stack[0]==77 && x->fuel==997);
    expect(coreprobe.calls==2 && last->resumed);
    expect(!x->resumehost && !x->resumeip);
    expect(corerun(0, 0, 40, 0)==SWASHM_OK && !last->resumed);

    // OUTOFFUEL and INTERRUPTED from a host stop the same way
    i32 stops[2] = {SWASHM_OUTOFFUEL, SWASHM_INTERRUPTED};
    for (i32 k = 0; k < 2; k++) {
        COREPROBEPROG;
        pf->type = core.types;
        coreprobe.ret = stops[k];
        expect(corerun(0, 0, 40, 0) == stops[k]);
        expect(x->r.ip==callx && x->resumehost==pf && x->fuel==997);
        coreprobe.ret = SWASHM_OK;
        expect(run(x, 0)==SWASHM_OK && last->resumed && x->fuel==997);
    }

    // The status mapping: a bare TRAP is a host trap; every other status,
    // which a nested call may pass through, ends the activation (§7.4);
    // EXCEPTION with none pending, and a value that is not a status, are
    // an invalid status
    struct { i32 ret, status, trap; char const *msg; } ms[] = {
        {SWASHM_TRAP,      SWASHM_TRAP,      SWASHM_TRAP_HOST, ""},
        {SWASHM_EXHAUSTED, SWASHM_EXHAUSTED, 0, ""},
        {SWASHM_OOM,       SWASHM_OOM,       0, ""},
        {SWASHM_BADCALL,   SWASHM_BADCALL,   0, ""},
        {SWASHM_LIMIT,     SWASHM_LIMIT,     0, ""},
        {SWASHM_LINKERR,   SWASHM_LINKERR,   0, ""},
        {SWASHM_MALFORMED, SWASHM_MALFORMED, 0, ""},
        {SWASHM_INVALID,   SWASHM_INVALID,   0, ""},
        {SWASHM_EXCEPTION, SWASHM_TRAP,      SWASHM_TRAP_HOST,
         "host function returned an invalid status"},
        {77,               SWASHM_TRAP,      SWASHM_TRAP_HOST,
         "host function returned an invalid status"},
        {-1,               SWASHM_TRAP,      SWASHM_TRAP_HOST,
         "host function returned an invalid status"},
    };
    for (i32 k = 0; k < countof(ms); k++) {
        COREPROBEPROG;
        pf->type = core.types;
        x->trap   = SWASHM_TRAP_MEMORY;     // stale, from an earlier run
        x->msglen = 3;
        coreprobe.ret = ms[k].ret;
        expect(corerun(0, 0, 40, 0) == ms[k].status);
        expect(x->r.ip==callx && x->fuel==997 && x->resumehost==pf);
        if (ms[k].status == SWASHM_TRAP) {
            expect(x->trap == ms[k].trap);
            msg = {x->msg, x->msglen};
            expect(streq(msg, cstr(ms[k].msg)));
        }
    }

    // A host function called directly, at depth 0: caller 0, arguments
    // and results at the exec's top, then EXIT
    corereset(labels);
    pf->type = core.types;
    coreprobe.result = 31;
    expect(corerun(CF_PROBE, 4, 0, 0) == SWASHM_OK);
    expect(core.stack[0]==31 && !last->caller && last->slots==core.stack);
    expect(x->r.ip==x->stub+2 && x->r.inst==&core.store.hostinst);
    expect(x->fuel == 1000);
    coreprobe.yields = 1;
    expect(corerun(CF_PROBE, 4, 0, 0) == SWASHM_YIELDED);
    expect(x->r.ip==x->stub && x->resumeip==x->stub);
    expect(run(x, 0)==SWASHM_OK && last->resumed && core.stack[0]==31);

    // A function made without the API traps rather than calling 0
    corereset(labels);
    core.funcs[CF_PROBE].fn = 0;
    expect(corerun(CF_PROBE, 0, 0, 0) == SWASHM_TRAP);
    expect(x->trap == SWASHM_TRAP_INTERNAL);
    #undef COREPROBEPROG
}

// Interrupts, slices and stops: a stop at any charge reruns exactly, so
// feeding fuel one unit at a time costs exactly an uninterrupted run.
static void unit_corefuel(void *const *labels)
{
    swashm_Exec *x = &core.x;

    i64 slices[4] = {1, 2, 5, 1<<20};
    i32 callops[2] = {IR_CALLZ4, IR_CALL};
    for (i32 s = 0; s < countof(slices); s++) {
        for (i32 k = 0; k < 2; k++) {
            corereset(labels);
            corerecursive(callops[k]);
            x->fuel  = 0;
            x->slice = slices[s];
            i64 added = 0;
            i32 status = corerun(0, 6, 0, 0);
            for (i32 i = 0; status==SWASHM_OUTOFFUEL && i < 1000; i++) {
                expect(x->fuel < x->need);
                x->fuel++;
                added++;
                status = run(x, 0);
            }
            expect(status==SWASHM_OK && core.stack[0]==6);
            expect(added==4*6+2 && x->fuel==0);
        }
    }

    // A total that can't pay stops with need, with nothing done
    corereset(labels);
    corerecursive(IR_CALLZ4);
    x->fuel = 4*6+1;
    expect(corerun(0, 6, 0, 0)==SWASHM_OUTOFFUEL && x->need==1);
    expect(x->fuel == 0);
    x->fuel = 1;
    expect(run(x, 0)==SWASHM_OK && core.stack[0]==6 && x->fuel==0);

    // An interrupt raised while running stops at the next refuel, which
    // follows every host call, and clears the request
    corereset(labels);
    corecode(1, 1, 5, 1, 0, 1);
    corecallx(0, CF_PROBE);
    Cell *fu = coreop(IR_FUEL, 2);
    fu[1].w.lo = 2;
    coreret1(0);
    core.funcs[CF_PROBE].type = core.types;
    coreprobe.interrupt = 1;
    coreprobe.result    = 12;
    expect(corerun(0, 0, 0, 0) == SWASHM_INTERRUPTED);
    expect(x->r.ip==fu && x->fuel==999 && !x->interrupt);
    expect(!x->resumehost);
    coreprobe.interrupt = 0;
    expect(run(x, 0)==SWASHM_OK && core.stack[0]==12 && x->fuel==997);
    expect(coreprobe.calls == 1);
}

// Reentry: a host function runs Wasm on its own exec, nested above the
// outer call's arguments and records; the outer run continues.
static void unit_corereentry(void *const *labels)
{
    swashm_Exec *x = &core.x;

    // R(n) + 1 through reenter, from code 1
    corereset(labels);
    corerecursive(IR_CALLZ4);
    corecode(1, 1, 5, 1, 0, 2);
    corecallx(0, CF_REENTER);
    corecallx(0, CF_INC);
    coreop(IR_RETP, 1);
    core.funcs[CF_REENTER].user = core.funcs;
    expect(corerun(1, 5, 0, 0) == SWASHM_OK);
    expect(core.stack[0]==6 && x->fuel==1000-2-(4*5+2));
    expect(x->depth==0 && x->r.rec==core.recs);

    // A trap in the nested run reaches the outer as the host's status,
    // its code intact, at the outer call
    corereset(labels);
    corecode(1, 1, 5, 1, 0, 1);
    Cell *tr = coreop(IR_TRAP, 2);
    tr[1].w.lo = SWASHM_TRAP_UNREACHABLE;
    corecode(1, 1, 5, 1, 0, 2);
    Cell *callx = corecallx(0, CF_REENTER);
    corecallx(0, CF_INC);
    coreop(IR_RETP, 1);
    core.funcs[CF_REENTER].user = core.funcs;
    expect(corerun(1, 5, 0, 0) == SWASHM_TRAP);
    expect(x->trap==SWASHM_TRAP_UNREACHABLE && x->r.ip==callx);
    expect(x->fuel==1000-2-1 && x->r.rec==core.recs+1);

    // Nested stops end the nested run; the outer stops at its call and
    // reruns it whole, resumed
    corereset(labels);
    corerecursive(IR_CALLZ4);
    corecode(1, 1, 5, 1, 0, 2);
    callx = corecallx(0, CF_REENTER);
    corecallx(0, CF_INC);
    coreop(IR_RETP, 1);
    core.funcs[CF_REENTER].user = core.funcs;
    x->fuel = 2 + 5;
    expect(corerun(1, 5, 0, 0) == SWASHM_OUTOFFUEL);
    expect(x->r.ip==callx && x->resumeip==callx && x->fuel<x->need);
    i64 left = x->fuel;                     // what the nested run forfeits
    x->fuel += 4*5+2;
    expect(run(x, 0)==SWASHM_OK && core.stack[0]==6 && x->fuel==left);
}


// The host boundary through the API: i32/f32 slots are zero-extended on
// the way out of a host function and into callraw (I12); externref
// results need the externref encoding; a nested call's status passes
// through; a backtrace names the host function actually called, even
// after it changed the table that called it.
static u8 unit_corehostwasm[] = {   // wat2wasm of:
    // (type $v (func))
    // (import "h" "dirty"  (func $dirty  (result i32)))
    // (import "h" "dirtyf" (func $dirtyf (result f32)))
    // (import "h" "seen"   (func $seen   (param i32) (result i32)))
    // (import "h" "xref"   (func $xref   (result externref)))
    // (import "h" "a"      (func $a))
    // (import "h" "b"      (func $b))
    // (table (export "t") 2 funcref)
    // (elem (i32.const 0) $a $b)
    // (func (export "pass") (result i32) (call $seen (call $dirty)))
    // (func (export "id") (result i32) (call $dirty))
    // (func (export "fbits") (result i32)
    //   (i32.reinterpret_f32 (call $dirtyf)))
    // (func (export "param") (param i32) (result i32)
    //   (call $seen (local.get 0)))
    // (func (export "ret") (param i32) (result i32) (local.get 0))
    // (func (export "ref") (result externref) (call $xref))
    // (func (export "go") (call_indirect (type $v) (i32.const 0)))
    // (func (export "boom") unreachable)
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x15, 0x05, 0x60,
    0x00, 0x00, 0x60, 0x00, 0x01, 0x7f, 0x60, 0x00, 0x01, 0x7d, 0x60, 0x01,
    0x7f, 0x01, 0x7f, 0x60, 0x00, 0x01, 0x6f, 0x02, 0x34, 0x06, 0x01, 0x68,
    0x05, 0x64, 0x69, 0x72, 0x74, 0x79, 0x00, 0x01, 0x01, 0x68, 0x06, 0x64,
    0x69, 0x72, 0x74, 0x79, 0x66, 0x00, 0x02, 0x01, 0x68, 0x04, 0x73, 0x65,
    0x65, 0x6e, 0x00, 0x03, 0x01, 0x68, 0x04, 0x78, 0x72, 0x65, 0x66, 0x00,
    0x04, 0x01, 0x68, 0x01, 0x61, 0x00, 0x00, 0x01, 0x68, 0x01, 0x62, 0x00,
    0x00, 0x03, 0x09, 0x08, 0x01, 0x01, 0x01, 0x03, 0x03, 0x04, 0x00, 0x00,
    0x04, 0x04, 0x01, 0x70, 0x00, 0x02, 0x07, 0x39, 0x09, 0x01, 0x74, 0x01,
    0x00, 0x04, 0x70, 0x61, 0x73, 0x73, 0x00, 0x06, 0x02, 0x69, 0x64, 0x00,
    0x07, 0x05, 0x66, 0x62, 0x69, 0x74, 0x73, 0x00, 0x08, 0x05, 0x70, 0x61,
    0x72, 0x61, 0x6d, 0x00, 0x09, 0x03, 0x72, 0x65, 0x74, 0x00, 0x0a, 0x03,
    0x72, 0x65, 0x66, 0x00, 0x0b, 0x02, 0x67, 0x6f, 0x00, 0x0c, 0x04, 0x62,
    0x6f, 0x6f, 0x6d, 0x00, 0x0d, 0x09, 0x08, 0x01, 0x00, 0x41, 0x00, 0x0b,
    0x02, 0x04, 0x05, 0x0a, 0x30, 0x08, 0x06, 0x00, 0x10, 0x00, 0x10, 0x02,
    0x0b, 0x04, 0x00, 0x10, 0x00, 0x0b, 0x05, 0x00, 0x10, 0x01, 0xbc, 0x0b,
    0x06, 0x00, 0x20, 0x00, 0x10, 0x02, 0x0b, 0x04, 0x00, 0x20, 0x00, 0x0b,
    0x04, 0x00, 0x10, 0x03, 0x0b, 0x07, 0x00, 0x41, 0x00, 0x11, 0x00, 0x00,
    0x0b, 0x03, 0x00, 0x00, 0x0b,
};

struct CoreHost {
    u64              seen;          // seen's argument slot
    u64              ref;           // xref's result word
    i32              amode;         // a: 0 backtrace, 1 nested BADCALL
    swashm_Instance *inst;
    swashm_Func     *b;
    i32              nframes;
    swashm_Frame     frames[4];
    i32              nested;        // the nested call's status
};
static CoreHost corehostst;

static i32 corehostdirty(swashm_Call *call)
{
    call->slots[0] = 0xdeadbeef00000005u;
    return SWASHM_OK;
}

static i32 corehostdirtyf(swashm_Call *call)
{
    call->slots[0] = 0xdeadbeef3f800000u;   // 1.0f
    return SWASHM_OK;
}

static i32 corehostseen(swashm_Call *call)
{
    corehostst.seen = call->slots[0];
    return SWASHM_OK;                       // and returns it unchanged
}

static i32 corehostxref(swashm_Call *call)
{
    call->slots[0] = corehostst.ref;
    return SWASHM_OK;
}

static i32 corehosta(swashm_Call *call)
{
    CoreHost     *h    = &corehostst;
    swashm_Func  *boom = swashm_export(h->inst, cstr("boom")).as.func;
    swashm_Table *t    = swashm_export(h->inst, cstr("t")).as.table;
    swashm_Val    v    = {};
    v.type    = SWASHM_FUNCREF;
    v.as.func = h->b;
    expect(swashm_tableset(t, 0, v) == SWASHM_OK);
    if (h->amode == 1) {
        swashm_Val arg = {};
        arg.type = SWASHM_I32;
        h->nested = swashm_call(call->exec, boom, &arg, 1, 0, 0).status;
        return h->nested;                   // pass it through, as documented
    }
    h->nested  = swashm_call(call->exec, boom, 0, 0, 0, 0).status;
    h->nframes = (i32)swashm_backtrace(call->exec, h->frames, 4);
    return SWASHM_OK;
}

static i32 corehostb(swashm_Call *)
{
    return SWASHM_OK;
}

static void unit_corehostapi()
{
    swashm_Arena  region = storeregion(4<<20);
    swashm_Store *s      = swashm_newstore(&region, 0);
    swashm_Exec  *x      = s ? swashm_newexec(s, 0) : 0;
    expect(x != 0);
    if (!x) {
        return;
    }
    swashm_Module *m  = storeload(unit_corehostwasm,
                                  countof(unit_corehostwasm));
    swashm_Type    xr = SWASHM_EXTERNREF;
    swashm_Func   *fa = swashm_newfunc(s, storetype(s, ""), corehosta, 0);
    swashm_Func   *fb = swashm_newfunc(s, storetype(s, ""), corehostb, 0);
    swashm_Extern  imports[6] = {
        extfunc(swashm_newfunc(s, storetype(s, ":i"), corehostdirty, 0)),
        extfunc(swashm_newfunc(s, storetype(s, ":f"), corehostdirtyf, 0)),
        extfunc(swashm_newfunc(s, storetype(s, "i:i"), corehostseen, 0)),
        extfunc(swashm_newfunc(s, swashm_newfunctype(s, 0, 0, &xr, 1),
                               corehostxref, 0)),
        extfunc(fa),
        extfunc(fb),
    };
    swashm_Result r = swashm_instantiate(x, m, imports, countof(imports));
    expect(r.status == SWASHM_OK);
    if (r.status != SWASHM_OK) {
        return;
    }
    CoreHost *h = &corehostst;
    *h      = CoreHost{};
    h->inst = r.instance;
    h->b    = fb;
    #define COREEXPORT(name) swashm_export(h->inst, cstr(name)).as.func

    // A dirty i32 result reaches the next host function clean
    swashm_Val v = {};
    r = swashm_call(x, COREEXPORT("pass"), 0, 0, &v, 1);
    expect(r.status==SWASHM_OK && v.as.i32==5 && h->seen==5);

    // callraw results: moved unchanged from a dirty host result
    u64 slots[1] = {0};
    r = swashm_callraw(x, COREEXPORT("id"), slots, 1);
    expect(r.status==SWASHM_OK && slots[0]==5);
    slots[0] = 0;
    r = swashm_callraw(x, COREEXPORT("fbits"), slots, 1);
    expect(r.status==SWASHM_OK && slots[0]==0x3f800000);

    // callraw arguments: upper bits ignored, so zero in Wasm and beyond
    slots[0] = 0xdeadbeef00000007u;
    r = swashm_callraw(x, COREEXPORT("param"), slots, 1);
    expect(r.status==SWASHM_OK && h->seen==7 && slots[0]==7);
    slots[0] = 0xdeadbeef00000007u;
    r = swashm_callraw(x, COREEXPORT("ret"), slots, 1);
    expect(r.status==SWASHM_OK && slots[0]==7);

    // externref results: null or the externref encoding, else a trap
    u64 words[] = {0, swashm_externref(9), 1, 3, 4, 0xdeadbeef00000000u};
    for (i32 i = 0; i < countof(words); i++) {
        h->ref = words[i];
        v      = swashm_Val{};
        r      = swashm_call(x, COREEXPORT("ref"), 0, 0, &v, 1);
        if (i < 2) {
            expect(r.status==SWASHM_OK && v.type==SWASHM_EXTERNREF);
            expect(v.as.ref == words[i]);
        } else {
            expect(r.status==SWASHM_TRAP && r.trap==SWASHM_TRAP_HOST);
            expect(streq(r.message,
                         cstr("host function returned an invalid reference")));
        }
    }

    // The backtrace from inside a, called through table slot 0, which a
    // pointed at b before reentering: boom, then a (not b), then go
    swashm_Table *t  = swashm_export(h->inst, cstr("t")).as.table;
    swashm_Val    fv = {};
    fv.type    = SWASHM_FUNCREF;
    fv.as.func = fa;
    expect(swashm_tableset(t, 0, fv) == SWASHM_OK);
    r = swashm_call(x, COREEXPORT("go"), 0, 0, 0, 0);
    expect(r.status==SWASHM_OK && h->nested==SWASHM_TRAP);
    expect(h->nframes == 3);
    expect(h->frames[0].func == COREEXPORT("boom"));
    expect(h->frames[1].func==fa && h->frames[1].funcidx==-1);
    expect(h->frames[2].func == COREEXPORT("go"));

    // A nested call's BADCALL, passed through, ends the outer call with
    // BADCALL (§7.4), and the exec is idle and usable again
    expect(swashm_tableset(t, 0, fv) == SWASHM_OK);
    h->amode = 1;
    r = swashm_call(x, COREEXPORT("go"), 0, 0, 0, 0);
    expect(h->nested==SWASHM_BADCALL && r.status==SWASHM_BADCALL);
    expect(r.trap == 0);
    r = swashm_call(x, COREEXPORT("pass"), 0, 0, &v, 1);
    expect(r.status==SWASHM_OK && v.as.i32==5);
    #undef COREEXPORT
}

// A stop in a host function reruns its call on resume, and CALLI reads
// its table index again, from the slot above the arguments where xlat
// put it (computed, or in plain translation any operand). Nested calls
// from the host start above that slot (callhostfn), so the rerun calls
// the host again, resumed. Before, a nested g(arg) wrote over the index:
// the rerun called table[1] = g (arg 1) or trapped UNDEFINED (arg 77).
// With a local.get index only plain translation failed.
static u8 unit_corecalliwasm[] = {  // wat2wasm of:
    // (type $ii (func (param i32) (result i32)))
    // (import "h" "h" (func $h (type $ii)))
    // (table 2 funcref)
    // (elem (i32.const 0) $h $g)
    // (func $g (export "g") (param i32) (result i32)
    //   (i32.add (local.get 0) (i32.const 100)))
    // (func (export "f") (param i32 i32) (result i32)
    //   (call_indirect (type $ii) (local.get 0)
    //     (i32.and (local.get 1) (i32.const 1))))
    // (func (export "fl") (param i32 i32) (result i32)
    //   (call_indirect (type $ii) (local.get 0) (local.get 1)))
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x0c, 0x02, 0x60,
    0x01, 0x7f, 0x01, 0x7f, 0x60, 0x02, 0x7f, 0x7f, 0x01, 0x7f, 0x02, 0x07,
    0x01, 0x01, 0x68, 0x01, 0x68, 0x00, 0x00, 0x03, 0x04, 0x03, 0x00, 0x01,
    0x01, 0x04, 0x04, 0x01, 0x70, 0x00, 0x02, 0x07, 0x0e, 0x03, 0x01, 0x67,
    0x00, 0x01, 0x01, 0x66, 0x00, 0x02, 0x02, 0x66, 0x6c, 0x00, 0x03, 0x09,
    0x08, 0x01, 0x00, 0x41, 0x00, 0x0b, 0x02, 0x00, 0x01, 0x0a, 0x21, 0x03,
    0x08, 0x00, 0x20, 0x00, 0x41, 0xe4, 0x00, 0x6a, 0x0b, 0x0c, 0x00, 0x20,
    0x00, 0x20, 0x01, 0x41, 0x01, 0x71, 0x11, 0x00, 0x00, 0x0b, 0x09, 0x00,
    0x20, 0x00, 0x20, 0x01, 0x11, 0x00, 0x00, 0x0b,
};

struct CoreRerun {
    swashm_Func *g;
    i32          mode;      // 0 yield after g(arg), 1 swallow, 2 pass on
    i32          arg;       // the nested call's argument
    i32          calls;
    i32          resumed;
    i32          nested;    // the nested call's status
    i64          need;      //   and need
};
static CoreRerun corererun;

static i32 corererunh(swashm_Call *call)
{
    CoreRerun *h = &corererun;
    h->calls++;
    if (call->resumed) {
        h->resumed++;
        call->slots[0] = (u32)call->slots[0] + 1;
        return SWASHM_OK;
    }
    swashm_Val arg = {};
    swashm_Val res = {};
    arg.type   = SWASHM_I32;
    arg.as.i32 = h->arg;
    if (h->mode == 0) {
        swashm_Result r = swashm_call(call->exec, h->g, &arg, 1, &res, 1);
        h->nested = r.status;
        return SWASHM_YIELDED;
    }
    // Modes 1 and 2: g can't pay, so it stops OUTOFFUEL with a need. f
    // swallows it, restores the fuel and stops alone (1), or passes it on
    // with the fuel still short (2)
    long long keep = swashm_fuel(call->exec);
    swashm_setfuel(call->exec, 0);
    swashm_Result r = swashm_call(call->exec, h->g, &arg, 1, &res, 1);
    h->nested = r.status;
    h->need   = r.need;
    if (h->mode == 1) {
        swashm_setfuel(call->exec, keep);
    }
    return SWASHM_OUTOFFUEL;
}

static void unit_corererun()
{
    CoreRerun *h = &corererun;
    for (i32 plain = 0; plain < 2; plain++) {
        testhooks.plain = plain;
        swashm_Module *m = storeload(unit_corecalliwasm,
                                     countof(unit_corecalliwasm));
        testhooks.plain = 0;
        swashm_Arena  region = storeregion(4<<20);
        swashm_Store *s      = swashm_newstore(&region, 0);
        swashm_Exec  *x      = s ? swashm_newexec(s, 0) : 0;
        expect(m && x);
        if (!m || !x) {
            return;
        }
        swashm_Func  *hf  = swashm_newfunc(s, storetype(s, "i:i"),
                                           corererunh, 0);
        swashm_Extern imp = extfunc(hf);
        swashm_Result r   = swashm_instantiate(x, m, &imp, 1);
        expect(r.status == SWASHM_OK);
        if (r.status != SWASHM_OK) {
            return;
        }
        swashm_Instance *inst = r.instance;
        *h   = CoreRerun{};
        h->g = swashm_export(inst, cstr("g")).as.func;

        // Both index forms, after a nested g(1) and g(77)
        char const *names[] = {"f", "fl"};
        i32         args[]  = {1, 77};
        for (i32 n = 0; n < countof(names); n++) {
            for (i32 a = 0; a < countof(args); a++) {
                swashm_Func *f = swashm_export(inst, cstr(names[n])).as.func;
                swashm_Val in[2] = {};
                swashm_Val out   = {};
                in[0].type   = in[1].type = SWASHM_I32;
                in[0].as.i32 = 5;           // h(5), through table[0]
                h->mode      = 0;
                h->arg       = args[a];
                h->calls     = h->resumed = 0;
                r = swashm_call(x, f, in, 2, &out, 1);
                expect(r.status==SWASHM_YIELDED && r.resumable);
                expect(h->nested==SWASHM_OK && h->calls==1);
                r = swashm_resume(x);
                expect(r.status==SWASHM_OK && out.as.i32==6);
                expect(h->calls==2 && h->resumed==1);
            }
        }

        // need belongs to the stop it's reported with: a nested stop's
        // need, swallowed, never shows under the host's own OUTOFFUEL,
        // and one passed on keeps it
        swashm_Val in  = {};
        swashm_Val out = {};
        in.type   = SWASHM_I32;
        in.as.i32 = 5;
        h->mode   = 1;
        h->calls  = h->resumed = 0;
        r = swashm_call(x, hf, &in, 1, &out, 1);
        expect(h->nested==SWASHM_OUTOFFUEL && h->need>0);
        expect(r.status==SWASHM_OUTOFFUEL && r.resumable && r.need==0);
        r = swashm_resume(x);
        expect(r.status==SWASHM_OK && out.as.i32==6 && h->resumed==1);

        long long keep = swashm_fuel(x);
        h->mode  = 2;
        h->calls = h->resumed = 0;
        r = swashm_call(x, hf, &in, 1, &out, 1);
        expect(h->nested == SWASHM_OUTOFFUEL);
        expect(r.status==SWASHM_OUTOFFUEL && r.need==h->need);
        swashm_setfuel(x, keep);
        r = swashm_resume(x);
        expect(r.status==SWASHM_OK && out.as.i32==6 && h->resumed==1);
    }
}

// resumed marks the rerun of the stopped call, never a later fresh one
// (resumecheck). h yields at f's TCALLI (g's CALLI) after pointing
// table[0] at w (v), so the rerun calls w, which calls f again: that
// call of h at the same instruction, with argument 100, is fresh. Before,
// the marker outlived the rerun and h answered 101 for it. Mode 1 puts
// h back before yielding, and the rerun still finds it, resumed.
static u8 unit_corestalewasm[] = {  // wat2wasm of:
    // (type $ii (func (param i32) (result i32)))
    // (import "h" "h" (func $h (type $ii)))
    // (table $t (export "t") 3 funcref)
    // (elem (i32.const 0) $h $h $w)
    // (func $f (export "f") (param i32) (result i32)
    //   (return_call_indirect (type $ii) (local.get 0) (i32.const 0)))
    // (func $w (export "w") (param i32) (result i32)
    //   (table.set $t (i32.const 0) (table.get $t (i32.const 1)))
    //   (i32.add (i32.const 1000) (call $f (i32.const 100))))
    // (func $g (export "g") (param i32) (result i32)
    //   (call_indirect (type $ii) (local.get 0) (i32.const 0)))
    // (func $v (export "v") (param i32) (result i32)
    //   (table.set $t (i32.const 0) (table.get $t (i32.const 1)))
    //   (i32.add (i32.const 1000) (call $g (i32.const 100))))
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x06, 0x01, 0x60,
    0x01, 0x7f, 0x01, 0x7f, 0x02, 0x07, 0x01, 0x01, 0x68, 0x01, 0x68, 0x00,
    0x00, 0x03, 0x05, 0x04, 0x00, 0x00, 0x00, 0x00, 0x04, 0x04, 0x01, 0x70,
    0x00, 0x03, 0x07, 0x15, 0x05, 0x01, 0x74, 0x01, 0x00, 0x01, 0x66, 0x00,
    0x01, 0x01, 0x77, 0x00, 0x02, 0x01, 0x67, 0x00, 0x03, 0x01, 0x76, 0x00,
    0x04, 0x09, 0x09, 0x01, 0x00, 0x41, 0x00, 0x0b, 0x03, 0x00, 0x00, 0x02,
    0x0a, 0x3d, 0x04, 0x09, 0x00, 0x20, 0x00, 0x41, 0x00, 0x13, 0x00, 0x00,
    0x0b, 0x13, 0x00, 0x41, 0x00, 0x41, 0x01, 0x25, 0x00, 0x26, 0x00, 0x41,
    0xe8, 0x07, 0x41, 0xe4, 0x00, 0x10, 0x01, 0x6a, 0x0b, 0x09, 0x00, 0x20,
    0x00, 0x41, 0x00, 0x11, 0x00, 0x00, 0x0b, 0x13, 0x00, 0x41, 0x00, 0x41,
    0x01, 0x25, 0x00, 0x26, 0x00, 0x41, 0xe8, 0x07, 0x41, 0xe4, 0x00, 0x10,
    0x03, 0x6a, 0x0b,
};

struct CoreStale {
    swashm_Table *t;
    swashm_Func  *h;
    swashm_Func  *w;        // what table[0] holds over the stop
    i32           mode;     // 0 leave w there, 1 put h back
    i32           calls;
    i32           resumed;
};
static CoreStale corestale;

static i32 corestaleh(swashm_Call *call)
{
    CoreStale *h   = &corestale;
    u32        arg = (u32)call->slots[0];
    if (call->resumed) {
        h->resumed++;
        call->slots[0] = arg + 1;
        return SWASHM_OK;
    }
    if (h->calls++) {
        call->slots[0] = arg + 7;
        return SWASHM_OK;
    }
    swashm_Val v = {};
    v.type    = SWASHM_FUNCREF;
    v.as.func = h->w;
    expect(swashm_tableset(h->t, 0, v) == SWASHM_OK);
    if (h->mode) {
        v.as.func = h->h;
        expect(swashm_tableset(h->t, 0, v) == SWASHM_OK);
    }
    return SWASHM_YIELDED;
}

static void unit_corestale()
{
    CoreStale    *h      = &corestale;
    swashm_Arena  region = storeregion(4<<20);
    swashm_Store *s      = swashm_newstore(&region, 0);
    swashm_Exec  *x      = s ? swashm_newexec(s, 0) : 0;
    expect(x != 0);
    if (!x) {
        return;
    }
    swashm_Func  *hf  = swashm_newfunc(s, storetype(s, "i:i"), corestaleh, 0);
    swashm_Extern imp = extfunc(hf);
    for (i32 plain = 0; plain < 2; plain++) {
        testhooks.plain = plain;
        swashm_Module *m = storeload(unit_corestalewasm,
                                     countof(unit_corestalewasm));
        testhooks.plain = 0;
        expect(m != 0);
        if (!m) {
            return;
        }
        swashm_Result r = swashm_instantiate(x, m, &imp, 1);
        expect(r.status == SWASHM_OK);
        if (r.status != SWASHM_OK) {
            return;
        }
        swashm_Instance *inst = r.instance;
        char const *calls[] = {"f", "g"};   // TCALLI, CALLI
        char const *wraps[] = {"w", "v"};
        for (i32 n = 0; n < countof(calls); n++) {
            for (i32 mode = 0; mode < 2; mode++) {
                *h      = CoreStale{};
                h->t    = swashm_export(inst, cstr("t")).as.table;
                h->h    = hf;
                h->w    = swashm_export(inst, cstr(wraps[n])).as.func;
                h->mode = mode;
                swashm_Func *f   = swashm_export(inst, cstr(calls[n])).as.func;
                swashm_Val   in  = {};
                swashm_Val   out = {};
                in.type   = SWASHM_I32;
                in.as.i32 = 1;
                r = swashm_call(x, f, &in, 1, &out, 1);
                expect(r.status==SWASHM_YIELDED && r.resumable);
                r = swashm_resume(x);
                expect(r.status == SWASHM_OK);
                if (mode) {
                    expect(out.as.i32==2 && h->calls==1 && h->resumed==1);
                } else {
                    expect(out.as.i32==1107 && h->calls==2 && !h->resumed);
                }
                swashm_Val v = {};
                v.type    = SWASHM_FUNCREF;
                v.as.func = hf;
                expect(swashm_tableset(h->t, 0, v) == SWASHM_OK);
            }
        }
    }
}

// Tail calls (§11.1): the frame and its record are reused, so depth is
// unbounded; the stack check is at fp and comes before the charge, and a
// stop leaves the arguments in place; TCALLX and TCALLI switch instances,
// trap as CALLI does, and run host callees through the host path, whose
// results the following RETN returns.
static Cell *coretail(i32 op, i32 base, i32 code)
{
    Cell *c = coreop(op, 3);
    c[1].r.d = (u16)base;
    c[2].p   = core.codes + code;
    return c;
}

static void unit_coretail(void *const *labels)
{
    swashm_Exec *x = &core.x;

    // Count down by dec, a million deep in 16 records and 256 slots:
    // 1 at entry, 1 on the fall, so 2n + 1
    corereset(labels);
    corecode(1, 1, 5, 1, 0, 1);
    Cell *b = coreop(IR_BRZ, 3);
    b[1].r.a = 0;
    b[1].r.c = 1;
    corecallx(0, CF_DEC);
    coretail(IR_TCALL, 0, 0);
    corebr(b+2, coreop(IR_RETP, 1), 0);
    x->fuel = (i64)1 << 40;
    expect(corerun(0, 1000000, 0, 0) == SWASHM_OK);
    expect(core.stack[0]==0 && x->fuel==((i64)1<<40) - 2000001);
    expect(x->r.rec==core.recs && x->r.ip==x->stub+2);

    // The arguments move down over the frame base, and the callee's
    // locals are zeroed, four stores or zeroslots
    for (i32 k = 0; k < 4; k++) {
        i32 zcount = k<2 ? 2 : 6;
        corereset(labels);
        corecode(3, 1, 7, 3, 0, 1);
        coretail(IR_TCALL, 1, 1);
        corecode(2, 1, 2+zcount+4, 2, zcount, 1);
        coreretn(k&1 ? 2 : 1, 1);           // the second argument, a local
        expect(corerun(0, 10, 20, 30) == SWASHM_OK);
        expect(core.stack[0] == (k&1 ? 0u : 30u));
        expect(core.stack[1]==30 && x->fuel==1000-2);
        expect(x->r.rec == core.recs);
    }

    // The callee's frame is checked at fp, not past the base, and before
    // the charge: exhausted at the tail call with the arguments in place
    corereset(labels);
    corecode(1, 1, 5, 1, 0, 1);
    Cell *tc = coretail(IR_TCALL, 3, 1);
    corecode(1, 1, 6, 1, 0, 1);
    coreop(IR_RETP, 1);
    core.stack[3] = 77;
    x->stackend = core.stack + 6;
    expect(corerun(0, 5, 0, 0)==SWASHM_OK && core.stack[0]==77);
    corereset(labels);
    corecode(1, 1, 5, 1, 0, 1);
    tc = coretail(IR_TCALL, 3, 1);
    corecode(1, 1, 7, 1, 0, 1);
    coreop(IR_RETP, 1);
    core.stack[3] = 77;
    x->stackend = core.stack + 6;
    expect(corerun(0, 5, 0, 0) == SWASHM_EXHAUSTED);
    expect(x->r.ip==tc && x->fuel==999 && core.stack[0]==5);

    // A stop at the callee's charge moves nothing, and resumes
    corereset(labels);
    corecode(3, 1, 7, 3, 0, 1);
    tc = coretail(IR_TCALL, 1, 1);
    corecode(2, 1, 6, 2, 0, 5);
    coreretn(1, 1);
    x->fuel = 4;
    expect(corerun(0, 10, 20, 30) == SWASHM_OUTOFFUEL);
    expect(x->r.ip==tc && x->need==5 && x->fuel==3);
    expect(core.stack[0]==10 && core.stack[1]==20 && core.stack[2]==30);
    x->fuel = 5;
    expect(run(x, 0)==SWASHM_OK && core.stack[0]==30 && x->fuel==0);

    // TCALLX into another instance and back: memory.size sees each one's
    // memory, 1 page in inst2 and 0 in inst once the call returns
    corereset(labels);
    corecode(1, 2, 7, 1, 0, 1);
    corecall(IR_CALL, 1, 2);
    Cell *ms = coreop(IR_MEMSIZE, 2);
    ms[1].ri.d = 2;
    coreretn(1, 2);
    corecode(1, 1, 5, 1, 0, 1);             // CF_OTHER's code, in inst2
    ms = coreop(IR_MEMSIZE, 2);
    ms[1].ri.d = 0;
    coreop(IR_RETP, 1);
    corecode(1, 1, 5, 1, 0, 1);
    Cell *tx = coreop(IR_TCALLX, 2);
    tx[1].ri.d = 0;
    tx[1].ri.i = CF_OTHER;
    coreretn(0, 1);
    expect(corerun(0, 0, 0, 0) == SWASHM_OK);
    expect(core.stack[0]==1 && core.stack[1]==0 && x->fuel==1000-3);
    expect(x->r.inst==&core.inst && x->r.rec==core.recs);

    // TCALLX to a host: the host path, then the RETN; a yield stops at
    // the TCALLX and resumes there, told so
    corereset(labels);
    corecode(1, 1, 5, 1, 0, 1);
    tx = coreop(IR_TCALLX, 2);
    tx[1].ri.d = 0;
    tx[1].ri.i = CF_INC;
    coreretn(0, 1);
    expect(corerun(0, 41, 0, 0)==SWASHM_OK && core.stack[0]==42);
    corereset(labels);
    corecode(2, 1, 6, 2, 0, 1);
    tx = coreop(IR_TCALLX, 2);
    tx[1].ri.d = 0;
    tx[1].ri.i = CF_PROBE;
    coreretn(0, 1);
    core.funcs[CF_PROBE].type = core.types + 1;
    coreprobe.yields = 1;
    coreprobe.result = 0;
    expect(corerun(0, 3, 4, 0) == SWASHM_YIELDED);
    expect(x->r.ip==tx && core.stack[0]==3 && core.stack[1]==4);
    expect(run(x, 0)==SWASHM_OK && coreprobe.calls==2);
    expect(coreprobe.last.resumed && core.stack[0]==0 && x->fuel==999);
    expect(coreprobe.callers[1] == &core.inst);

    // TCALLI: bounds, null, then the type, then Wasm or host, as CALLI
    struct { u64 idx; i32 status, trap; u64 result; } cs[] = {
        {0, SWASHM_OK, 0, 8},
        {(1ull<<32), SWASHM_OK, 0, 8},
        {1, SWASHM_TRAP, SWASHM_TRAP_UNINITIALIZED, 0},
        {2, SWASHM_OK, 0, 6},
        {3, SWASHM_TRAP, SWASHM_TRAP_SIGNATURE, 0},
        {4, SWASHM_TRAP, SWASHM_TRAP_UNDEFINED, 0},
        {0xffffffff, SWASHM_TRAP, SWASHM_TRAP_UNDEFINED, 0},
    };
    for (i32 k = 0; k < countof(cs); k++) {
        corereset(labels);
        corecode(2, 1, 6, 2, 0, 1);
        Cell *ti = coreop(IR_TCALLI, 3);
        ti[1].r.d  = 1;
        ti[1].r.a  = 0;
        coreretn(1, 1);
        corecode(1, 1, 5, 1, 0, 2);
        corecallx(0, CF_INC);
        coreop(IR_RETP, 1);
        core.elems[0] = (u64)(uptr)(core.funcs + 1);
        core.elems[1] = 0;
        core.elems[2] = (u64)(uptr)(core.funcs + CF_DEC);
        core.elems[3] = (u64)(uptr)(core.funcs + CF_PROBE);
        i32 status = corerun(0, cs[k].idx, 7, 0);
        expect(status == cs[k].status);
        if (status == SWASHM_OK) {
            expect(core.stack[0] == cs[k].result);
            expect(x->fuel == 1000 - 1 - (cs[k].result==8 ? 2 : 0));
            expect(x->r.rec == core.recs);
        } else {
            expect(x->trap==cs[k].trap && x->r.ip==ti && x->fuel==999);
            expect(coreprobe.calls == 0);
        }
    }

    // TCALLI to a host function: nested calls start past the index slot,
    // which a rerun after a stop reads again (§7.4, callhostfn)
    corereset(labels);
    x->tcalli = labels[IR_TCALLI];
    corecode(4, 1, 8, 4, 0, 1);
    Cell *ti = coreop(IR_TCALLI, 3);
    ti[1].r.d  = 1;
    ti[1].r.a  = 3;
    ti[2].w.lo = 1;
    coreretn(1, 1);
    core.elems[3] = (u64)(uptr)(core.funcs + CF_PROBE);
    core.funcs[CF_PROBE].type = core.types + 1;
    coreprobe.yields = 1;
    core.stack[3] = 3;
    expect(corerun(0, 0, 40, 41) == SWASHM_YIELDED);
    expect(x->r.ip==ti && coreprobe.top==core.stack+4);
    expect(core.stack[1]==40 && core.stack[2]==41 && core.stack[3]==3);
    expect(run(x, 0)==SWASHM_OK && coreprobe.calls==2);
    expect(coreprobe.last.resumed && coreprobe.top==core.stack+4);
    expect(core.stack[0] == 0);
}

static void unit_core()
{
    void *const *labels = 0;
    run(0, &labels);
    unit_corebranch(labels);
    unit_corecall(labels);
    unit_corecalli(labels);
    unit_coretail(labels);
    unit_corehost(labels);
    unit_corefuel(labels);
    unit_corereentry(labels);
    unit_corehostapi();
    unit_corererun();
    unit_corestale();
}
