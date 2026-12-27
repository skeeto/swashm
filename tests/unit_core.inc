// unit_core.inc: unit tests for run()'s control handlers, host calls,
// reentry, stops and fuel exactness, on hand-linked IR (§7)
//
// Included by unit.cpp, which provides expect and has included the whole
// unity build. Owner: M2 core; M6 tail adds the tail calls, M7 memh the
// M memory ops, the 64 table ops and CALLI64, M9 refx the reference ops
// (unit_coreref).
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
    swashm_Func    *freg[CF_COUNT];     // the store's funcs (funcword)
    CanonType       types[4];
    CanonType      *tptrs[4];
    u64             tvals[4][4];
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
static constexpr u64 COREJUNK = 0x0badc0de0badc0de;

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
        if (p->top < call->exec->stackend) {
            *p->top = COREJUNK;     // as a nested call would
        }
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
    t->cvs      = t->vals;
    t->vals[0]  = a;
    t->vals[1]  = b;
    t->vals[2]  = c;
    t->store    = &core.store;
    t->supers   = core.tptrs + i;   // depth 0: its display is itself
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
        f->id    = (u32)i;
        core.fptrs[i] = f;
        core.freg[i]  = f;
    }
    s->funcs    = core.freg;            // registered, as funcadd does
    s->nfuncs   = CF_COUNT;
    s->capfuncs = CF_COUNT;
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
    core.table.flags = (u32)RF_FUNC << TABLE_FAMSHIFT;     // as tableinit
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
    // Without GC: M10's externref words (a GC module's extern words may
    // also be externalized i31 and object words)
    swashm_Module *m  = storeloadf(unit_corehostwasm,
                                   countof(unit_corehostwasm),
                                   SWASHM_F_V3 & ~SWASHM_F_GC);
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
// from the host start at that slot, whose word callhostfn puts back, so
// the rerun calls the host again, resumed. Before, a nested g(arg) wrote
// over the index: the rerun called table[1] = g (arg 1) or trapped
// UNDEFINED (arg 77). With a local.get index only plain translation
// failed.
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
        // need, swallowed, never shows under the host's own OUTOFFUEL, and
        // one passed on is a part of it, beside what h cost, here all the
        // fuel, which it took away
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
        expect(r.status==SWASHM_OUTOFFUEL && r.need==h->need+keep);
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

// A host function may write its slots and then stop (swashm.h). With
// more result slots than argument slots, a CALLI's index, or a CALLR's
// reference (M9), lies among them, at base + P, and the rerun reads it
// again: callhostfn keeps its word over a stop. Before, the rerun of
// call_ref found h's result there, trapped INTERNAL, or in a release
// build entered o, of another type, with the native pointer as its
// argument; call_indirect's went to table[1], w. The words a stop may
// leave: table[1]'s index, no function, and o.
static u8 unit_corescribblewasm[] = {   // wasm-tools parse, strip, of:
    // (type $h (func (result i64 i64)))
    // (type $o (func (param i64) (result i64 i64)))
    // (import "h" "h" (func $h (type $h)))
    // (table 2 funcref)
    // (elem (i32.const 0) func $h $w)
    // (elem declare func $h)
    // (func $w (type $h) (i64.const 98) (i64.const 99))
    // (func (export "o") (type $o) (local.get 0) (i64.const 97))
    // (func (export "r") (type $h) (call_ref $h (ref.func $h)))
    // (func (export "tr") (type $h) (return_call_ref $h (ref.func $h)))
    // (func (export "i") (type $h) (call_indirect (type $h) (i32.const 0)))
    // (func (export "ti") (type $h)
    //   (return_call_indirect (type $h) (i32.const 0)))
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x0c, 0x02, 0x60,
    0x00, 0x02, 0x7e, 0x7e, 0x60, 0x01, 0x7e, 0x02, 0x7e, 0x7e, 0x02, 0x07,
    0x01, 0x01, 0x68, 0x01, 0x68, 0x00, 0x00, 0x03, 0x07, 0x06, 0x00, 0x01,
    0x00, 0x00, 0x00, 0x00, 0x04, 0x04, 0x01, 0x70, 0x00, 0x02, 0x07, 0x17,
    0x05, 0x01, 0x6f, 0x00, 0x02, 0x01, 0x72, 0x00, 0x03, 0x02, 0x74, 0x72,
    0x00, 0x04, 0x01, 0x69, 0x00, 0x05, 0x02, 0x74, 0x69, 0x00, 0x06, 0x09,
    0x0c, 0x02, 0x00, 0x41, 0x00, 0x0b, 0x02, 0x00, 0x01, 0x03, 0x00, 0x01,
    0x00, 0x0a, 0x30, 0x06, 0x08, 0x00, 0x42, 0xe2, 0x00, 0x42, 0xe3, 0x00,
    0x0b, 0x07, 0x00, 0x20, 0x00, 0x42, 0xe1, 0x00, 0x0b, 0x06, 0x00, 0xd2,
    0x00, 0x14, 0x00, 0x0b, 0x06, 0x00, 0xd2, 0x00, 0x15, 0x00, 0x0b, 0x07,
    0x00, 0x41, 0x00, 0x11, 0x00, 0x00, 0x0b, 0x07, 0x00, 0x41, 0x00, 0x13,
    0x00, 0x00, 0x0b
};

struct CoreScribble {
    u64 word;           // what h leaves in slot 0 when it stops
    i32 status;         //   and the stop
    i32 calls;
    i32 resumed;
};
static CoreScribble corescribble;

static i32 corescribbleh(swashm_Call *call)
{
    CoreScribble *h = &corescribble;
    h->calls++;
    if (call->resumed) {
        h->resumed++;
        call->slots[0] = 7;
        call->slots[1] = 8;
        return SWASHM_OK;
    }
    call->slots[0] = h->word;
    call->slots[1] = 6;
    return h->status;
}

static void unit_corescribble()
{
    CoreScribble     *h      = &corescribble;
    swashm_Arena      region = storeregion(1<<20);
    swashm_Store     *s      = swashm_newstore(&region, 0);
    swashm_ExecConfig xc     = {};
    xc.stack  = 64<<10;     // the pool has little room left
    xc.frames = 64;
    swashm_Exec      *x      = s ? swashm_newexec(s, &xc) : 0;
    expect(x != 0);
    if (!x) {
        return;
    }
    swashm_Func  *hf  = swashm_newfunc(s, storetype(s, ":II"),
                                       corescribbleh, 0);
    swashm_Extern imp = extfunc(hf);
    for (i32 plain = 0; plain < 2; plain++) {
        testhooks.plain = plain;
        swashm_Module *m = storeload(unit_corescribblewasm,
                                     countof(unit_corescribblewasm));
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
        swashm_Instance *inst    = r.instance;
        swashm_Func     *o       = swashm_export(inst, cstr("o")).as.func;
        u64              words[] = {1, 5, (u64)(uptr)o};
        i32              stops[] = {
            SWASHM_YIELDED, SWASHM_OUTOFFUEL, SWASHM_INTERRUPTED
        };
        char const      *calls[] = {"r", "tr", "i", "ti"};
        for (i32 n = 0; n < countof(calls); n++) {
            for (i32 w = 0; w < countof(words); w++) {
                *h        = CoreScribble{};
                h->word   = words[w];
                h->status = stops[w];
                swashm_Func *f      = swashm_export(inst,
                                                    cstr(calls[n])).as.func;
                swashm_Val   out[2] = {};
                r = swashm_call(x, f, 0, 0, out, 2);
                expect(r.status==stops[w] && r.resumable);
                r = swashm_resume(x);
                expect(r.status == SWASHM_OK);
                expect(out[0].as.i64==7 && out[1].as.i64==8);
                expect(h->calls==2 && h->resumed==1);
            }
        }
    }
}

// What a stopped host function leaves in its argument slots is for its own
// rerun. If call_indirect finds another function in the table by then, that
// one gets zeros above each i32 and f32 (I12), null for a word that is no
// reference of the parameter's type (I9), and the rest as h left it
// (hostargs). The type is the call's, $f: h's own, $h, takes any function
// where $f takes only one like itself. Before, a host function found h's
// junk there, and w's optimized code added it up.
static u8 unit_coreleftwasm[] = {   // Binaryen's wasm-as of:
    // (type $f (sub (func (param i32 v128 i64 f32 i32 funcref funcref
    //                        (ref null $f) (ref null $f) externref)
    //                 (result i64))))
    // (type $h (sub $f (func (param i32 v128 i64 f32 i32 funcref funcref
    //                           funcref (ref null $f) externref)
    //                    (result i64))))
    // (import "h" "h" (func (type $h)))
    // (import "h" "see" (func (type $f)))
    // (table $t (export "t") 1 funcref)
    // (table $u (export "u") i64 1 funcref)
    // (func (export "w") (type $f)
    //   (i64.add (i64.extend_i32_u (local.get 0))
    //     (i64.add (i64.extend_i32_u (i32.reinterpret_f32 (local.get 3)))
    //       (i64.add (i64.extend_i32_u (local.get 4))
    //         (i64.extend_i32_u (i32.add (ref.is_null (local.get 5))
    //           (i32.add (ref.is_null (local.get 6))
    //             (i32.add (ref.is_null (local.get 7))
    //               (i32.add (ref.is_null (local.get 8))
    //                        (ref.is_null (local.get 9)))))))))))
    // and "c", "tc", "c64" and "tc64", of type $f too, which pass their
    // arguments on: call_indirect and return_call_indirect in $t, at the
    // last i32, 0, then in $u, at the i64, 0. Optimized code reads that
    // index from the parameter, plain code from above the arguments
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x25, 0x02, 0x50,
    0x00, 0x60, 0x0a, 0x7f, 0x7b, 0x7e, 0x7d, 0x7f, 0x70, 0x70, 0x63, 0x00,
    0x63, 0x00, 0x6f, 0x01, 0x7e, 0x50, 0x01, 0x00, 0x60, 0x0a, 0x7f, 0x7b,
    0x7e, 0x7d, 0x7f, 0x70, 0x70, 0x70, 0x63, 0x00, 0x6f, 0x01, 0x7e, 0x02,
    0x0f, 0x02, 0x01, 0x68, 0x01, 0x68, 0x00, 0x01, 0x01, 0x68, 0x03, 0x73,
    0x65, 0x65, 0x00, 0x00, 0x03, 0x06, 0x05, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x04, 0x07, 0x02, 0x70, 0x00, 0x01, 0x70, 0x04, 0x01, 0x07, 0x23, 0x07,
    0x01, 0x74, 0x01, 0x00, 0x01, 0x75, 0x01, 0x01, 0x01, 0x77, 0x00, 0x02,
    0x01, 0x63, 0x00, 0x03, 0x02, 0x74, 0x63, 0x00, 0x04, 0x03, 0x63, 0x36,
    0x34, 0x00, 0x05, 0x04, 0x74, 0x63, 0x36, 0x34, 0x00, 0x06, 0x0a, 0x95,
    0x01, 0x05, 0x23, 0x00, 0x20, 0x00, 0xad, 0x20, 0x03, 0xbc, 0xad, 0x20,
    0x04, 0xad, 0x20, 0x05, 0xd1, 0x20, 0x06, 0xd1, 0x20, 0x07, 0xd1, 0x20,
    0x08, 0xd1, 0x20, 0x09, 0xd1, 0x6a, 0x6a, 0x6a, 0x6a, 0xad, 0x7c, 0x7c,
    0x7c, 0x0b, 0x1b, 0x00, 0x20, 0x00, 0x20, 0x01, 0x20, 0x02, 0x20, 0x03,
    0x20, 0x04, 0x20, 0x05, 0x20, 0x06, 0x20, 0x07, 0x20, 0x08, 0x20, 0x09,
    0x20, 0x04, 0x11, 0x00, 0x00, 0x0b, 0x1b, 0x00, 0x20, 0x00, 0x20, 0x01,
    0x20, 0x02, 0x20, 0x03, 0x20, 0x04, 0x20, 0x05, 0x20, 0x06, 0x20, 0x07,
    0x20, 0x08, 0x20, 0x09, 0x20, 0x04, 0x13, 0x00, 0x00, 0x0b, 0x1b, 0x00,
    0x20, 0x00, 0x20, 0x01, 0x20, 0x02, 0x20, 0x03, 0x20, 0x04, 0x20, 0x05,
    0x20, 0x06, 0x20, 0x07, 0x20, 0x08, 0x20, 0x09, 0x20, 0x02, 0x11, 0x00,
    0x01, 0x0b, 0x1b, 0x00, 0x20, 0x00, 0x20, 0x01, 0x20, 0x02, 0x20, 0x03,
    0x20, 0x04, 0x20, 0x05, 0x20, 0x06, 0x20, 0x07, 0x20, 0x08, 0x20, 0x09,
    0x20, 0x02, 0x13, 0x00, 0x01, 0x0b,
};

struct CoreLeft {
    u64 left[11];       // what h leaves in its slots when it stops
    u64 seen[11];       // what the rerun's host function finds there
    i32 resumed;        //   and whether it is told so
};
static CoreLeft coreleft;

static i32 coreleftsee(swashm_Call *call)
{
    CoreLeft *h = &coreleft;
    __builtin_memcpy(h->seen, call->slots, sizeof(h->seen));
    h->resumed = call->resumed;
    return SWASHM_OK;
}

static i32 corelefth(swashm_Call *call)
{
    CoreLeft *h = &coreleft;
    if (call->resumed) {
        return coreleftsee(call);
    }
    __builtin_memcpy(call->slots, h->left, sizeof(h->left));
    return SWASHM_YIELDED;
}

static void unit_coreleft()
{
    CoreLeft         *h      = &coreleft;
    swashm_Arena      region = storeregion(1<<18);
    swashm_Store     *s      = swashm_newstore(&region, 0);
    swashm_ExecConfig xc     = {};
    xc.stack  = 64<<10;
    xc.frames = 64;
    swashm_Exec      *x      = s ? swashm_newexec(s, &xc) : 0;
    expect(x != 0);
    if (!x) {
        return;
    }
    // No $f, but its type's id is 0, and so is $f's place in its rec group:
    // hostref tells them apart (CV_REC)
    swashm_Func *o = swashm_newfunc(s, storetype(s, ""), coreleftsee, 0);
    for (i32 plain = 0; plain < 2; plain++) {
        s->gc.mode      = plain ? GCM_GC : GCM_NONE;    // callhostfn's forms
        testhooks.plain = plain;
        swashm_Module *m = storeload(unit_coreleftwasm,
                                     countof(unit_coreleftwasm));
        testhooks.plain = 0;
        expect(m != 0);
        if (!m) {
            return;
        }
        swashm_FuncType *ht    = swashm_importtype(s, m, 0);
        swashm_FuncType *t     = swashm_importtype(s, m, 1);
        swashm_Func     *hf    = swashm_newfunc(s, ht, corelefth, 0);
        swashm_Func     *see   = swashm_newfunc(s, t, coreleftsee, 0);
        swashm_Extern    imp[] = {extfunc(hf), extfunc(see)};
        swashm_Result    r     = swashm_instantiate(x, m, imp, 2);
        expect(r.status == SWASHM_OK);
        if (r.status != SWASHM_OK) {
            return;
        }
        swashm_Instance *inst    = r.instance;
        swashm_Func     *w       = swashm_export(inst, cstr("w")).as.func;
        swashm_Func     *next[]  = {hf, see, w, 0};
        char const      *calls[] = {"c", "tc", "c64", "tc64"};
        for (i32 n = 0; n < countof(calls)*countof(next); n++) {
            i32         call = (i32)(n / countof(next));
            i32         k    = (i32)(n % countof(next));
            char const *name = call<2 ? "t" : "u";
            swashm_Table *tab = swashm_export(inst, cstr(name)).as.table;
            swashm_Func  *f   = swashm_export(inst, cstr(calls[call])).as.func;
            swashm_Val v = {};
            v.type    = SWASHM_FUNCREF;
            v.as.func = hf;
            expect(swashm_tableset(tab, 0, v) == SWASHM_OK);

            *h = CoreLeft{};
            u64 want[11];       // $f's i32, v128 in two slots, i64, f32,
                                //   i32, funcref twice, (ref null $f)
                                //   twice, externref
            for (i32 i = 0; i < countof(want); i++) {
                h->left[i] = COREJUNK + (u64)i;
                want[i]    = i<1 || i>3 ? (u32)h->left[i] : h->left[i];
            }
            h->left[7] = h->left[8] = (u64)(uptr)o;     // no $f
            h->left[9] = (u64)(uptr)hf;                 // an $f, too
            want[6] = want[8] = want[10] = 0;
            want[7] = h->left[7];
            want[9] = h->left[9];
            u64 slots[11] = {};
            r = swashm_callraw(x, f, slots, countof(slots));
            expect(r.status==SWASHM_YIELDED && r.resumable);
            v.as.func = next[k];
            expect(swashm_tableset(tab, 0, v) == SWASHM_OK);
            r = swashm_resume(x);
            if (!next[k]) {
                expect(r.trap == SWASHM_TRAP_UNINITIALIZED);
                continue;
            }
            expect(r.status == SWASHM_OK);
            if (plain) {
                h->left[6] = 0;     // callhostfn<1> cleans that for h, too,
                h->left[10] = 0;    //   and has put this back (gchostback)
            }
            u64 *found = k ? want : h->left;
            if (next[k] == w) {
                expect(slots[0] == want[0] + want[4] + want[5] + 3);
            } else {
                expect(!__builtin_memcmp(h->seen, found, sizeof(want)));
                expect(slots[0]==found[0] && h->resumed==!k);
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

    // TCALLI to a host function: nested calls start at the index slot,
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
    expect(x->r.ip==ti && coreprobe.top==core.stack+3);
    expect(core.stack[1]==40 && core.stack[2]==41 && core.stack[3]==3);
    expect(run(x, 0)==SWASHM_OK && coreprobe.calls==2);
    expect(coreprobe.last.resumed && coreprobe.top==core.stack+3);
    expect(core.stack[0] == 0);
}


// M7: the M memory ops, the 64 table ops and CALLI64 (§11.4)

// Memories for the M ops: index 0 is core.mem0 (empty, in run()'s
// registers), 1 an i32 memory, 2 an i64 memory, 3 core.mem0's object again
// with a page (memory 0 imported twice), each with a page and room for a
// second, and max 2 pages but for 3's 3 pages, mempages 2.
static u8             corememb[3][2*65536];
static swashm_Memory  corememx[2];
static swashm_Memory *corememp[4];

// Refill the memories' bytes with their patterns.
static void corememfill()
{
    for (i32 i = 0; i < 3; i++) {
        for (i32 k = 0; k < countof(corememb[i]); k++) {
            corememb[i][k] = (u8)(k*7 + i);
        }
    }
}

static void corememreset(void *const *labels)
{
    corereset(labels);
    for (i32 i = 0; i < 2; i++) {
        swashm_Memory *m = corememx + i;
        *m = swashm_Memory{};
        m->magic = M_MEM;
        m->flags = i ? SWASHM_ADDR64 : 0;
        m->base  = corememb[i];
        m->size  = 65536;
        m->cap   = 2*65536;
        m->max   = 2*65536;
        m->store = &core.store;
    }
    core.mem0.base  = corememb[2];
    core.mem0.size  = 65536;
    core.mem0.cap   = 2*65536;
    core.mem0.max   = 3*65536;
    core.mem0.store = &core.store;
    core.store.conf.mempages = 2;
    corememp[0] = &core.mem0;
    corememp[1] = corememx + 0;
    corememp[2] = corememx + 1;
    corememp[3] = &core.mem0;
    core.inst.mems = corememp;
    corememfill();
    core.x.fuel = 1<<20;
}

// One MEMX or LANEMEMX op of code 0, then RETN of its value: r.d 2, r.a 0
// (the address), r.b 4 (a lane op's v128), r.c lane.
static Cell *corememop(i32 op, u64 off, u32 mem, i32 nret)
{
    corecode(3, 2, 8, 3, 0, 1);
    Cell *c = coreop(op, 4);
    c[1].r.d  = 2;
    c[1].r.a  = 0;
    c[1].r.b  = 4;
    c[1].r.c  = 1;
    c[2].k    = off;
    c[3].w.lo = mem;
    coreretn(2, nret);
    return c;
}

static void unit_corememx(void *const *labels)
{
    swashm_Exec *x = &core.x;

    // Loads: memory 1 reads 32 address bits, memory 2 all 64; the sum
    // with the offset may not wrap, and the access must fit the size
    struct {
        i32 op; u32 mem; u64 addr, off; i32 status; u64 want;
    } ls[] = {
        {IR_I32LOADM,     1, 0x10, 0, SWASHM_OK, 0},
        {IR_I32LOADM,     1, 0x100000010, 0, SWASHM_OK, 0},
        {IR_I32LOADM,     2, 0x100000010, 0, SWASHM_TRAP, 0},
        {IR_I64LOADM,     2, 65536-8, 0, SWASHM_OK, 0},
        {IR_I64LOADM,     2, 65536-7, 0, SWASHM_TRAP, 0},
        {IR_I64LOADM,     2, 0, 65536-8, SWASHM_OK, 0},
        {IR_I64LOADM,     2, 8, 65536-15, SWASHM_TRAP, 0},
        {IR_I32LOAD8UM,   2, 0, 1ull<<32, SWASHM_TRAP, 0},
        {IR_I32LOAD8UM,   2, 1ull<<32, 0, SWASHM_TRAP, 0},
        {IR_I32LOAD8UM,   2, ~0ull, 1, SWASHM_TRAP, 0},
        {IR_I32LOAD8UM,   2, 1, ~0ull, SWASHM_TRAP, 0},
        {IR_I32LOAD8UM,   2, ~0ull, 0, SWASHM_TRAP, 0},
        {IR_I32LOAD8UM,   1, ~0ull, 0, SWASHM_TRAP, 0},
        {IR_I32LOAD8UM,   1, 0xffff0000ffffull, 0, SWASHM_OK, 0},
        {IR_I32LOAD8SM,   3, 3, 0, SWASHM_OK, 0},
        {IR_I32LOAD16SM,  1, 9, 4, SWASHM_OK, 0},
        {IR_I32LOAD16UM,  2, 9, 4, SWASHM_OK, 0},
        {IR_I64LOAD8SM,   2, 17, 0, SWASHM_OK, 0},
        {IR_I64LOAD16SM,  2, 17, 0, SWASHM_OK, 0},
        {IR_I64LOAD32SM,  2, 65536-4, 0, SWASHM_OK, 0},
        {IR_I64LOAD32SM,  0, 0, 0, SWASHM_TRAP, 0},
    };
    for (i32 k = 0; k < countof(ls); k++) {
        corememreset(labels);
        if (ls[k].mem == 0) {
            core.mem0.size = 0;
        }
        Cell *op = corememop(ls[k].op, ls[k].off, ls[k].mem, 1);
        i32 status = corerun(0, ls[k].addr, 0, 0);
        expect(status == ls[k].status);
        if (status != SWASHM_OK) {
            expect(x->trap==SWASHM_TRAP_MEMORY && x->r.ip==op);
            continue;
        }
        u8 *m = corememp[ls[k].mem]->base;
        u64 a = corememp[ls[k].mem]->flags&SWASHM_ADDR64 ? ls[k].addr
                                                         : (u32)ls[k].addr;
        u8 *p = m + a + ls[k].off;
        u64 v = 0;
        switch (ls[k].op) {
        case IR_I32LOADM:    v = load32(p);                     break;
        case IR_I64LOADM:    v = load64(p);                     break;
        case IR_I32LOAD8SM:  v = (u32)(i32)(i8)p[0];            break;
        case IR_I32LOAD8UM:  v = p[0];                          break;
        case IR_I32LOAD16SM: v = (u32)(i32)(i16)load16(p);      break;
        case IR_I32LOAD16UM: v = load16(p);                     break;
        case IR_I64LOAD8SM:  v = (u64)(i64)(i8)p[0];            break;
        case IR_I64LOAD16SM: v = (u64)(i64)(i16)load16(p);      break;
        case IR_I64LOAD32SM: v = (u64)(i64)(i32)load32(p);      break;
        }
        expect(core.stack[0] == v);
    }

    // Stores write only their bytes, at the effective address, and a
    // trapping store writes nothing
    struct { i32 op; i32 n; } ss[] = {
        {IR_I32STOREM, 4}, {IR_I64STOREM, 8}, {IR_I32STORE8M, 1},
        {IR_I32STORE16M, 2},
    };
    for (i32 k = 0; k < countof(ss); k++) {
        for (u32 mem = 1; mem <= 2; mem++) {
            corememreset(labels);
            corecode(3, 1, 8, 3, 0, 1);
            Cell *op = coreop(ss[k].op, 4);
            op[1].r.d  = 1;
            op[1].r.a  = 0;
            op[2].k    = 3;
            op[3].w.lo = mem;
            coreop(IR_RETP, 1);
            u8 *b = corememp[mem]->base;
            u8  before[32];
            xcpy(before, b + 0xfff0, 32);
            expect(corerun(0, 0xffed, 0x0102030405060708, 0) == SWASHM_OK);
            for (i32 i = 0; i < 32; i++) {
                b32 in = i>=0 && i<ss[k].n;
                expect(b[0xfff0+i] == (in ? (u8)(0x08 - i) : before[i]));
            }
            u64 addr = 65536 - (u64)ss[k].n - 3;   // the last that fits
            if (mem == 1) {
                addr |= 0xabcd00000000;     // i32: the low 32 bits
            }
            expect(corerun(0, addr, 0, 0) == SWASHM_OK);
            corememreset(labels);
            corecode(3, 1, 8, 3, 0, 1);
            op = coreop(ss[k].op, 4);
            op[1].r.d  = 1;
            op[2].k    = 3;
            op[3].w.lo = mem;
            coreop(IR_RETP, 1);
            xcpy(before, b + 65536-16, 16);
            expect(corerun(0, addr+1, ~0ull, 0) == SWASHM_TRAP);
            expect(x->trap==SWASHM_TRAP_MEMORY && x->r.ip==op);
            expect(!__builtin_memcmp(before, b + 65536-16, 16));
        }
    }

    // v128: loads, a store, and lane ops, on the i64 memory past 2^32
    static u8 zero8[8];
    corememreset(labels);
    corememop(IR_V128LOADM, 0x100000000, 2, 2);
    expect(corerun(0, 0, 0, 0)==SWASHM_TRAP && x->trap==SWASHM_TRAP_MEMORY);
    corememreset(labels);
    corememop(IR_V128LOADM, 65536-16-5, 2, 2);
    expect(corerun(0, 5, 0, 0) == SWASHM_OK);
    expect(!__builtin_memcmp(core.stack, corememb[1]+65536-16, 16));
    corememreset(labels);
    corememop(IR_V128LOAD64SPLATM, 0, 1, 2);
    expect(corerun(0, 0x700000008, 0, 0) == SWASHM_OK);
    expect(!__builtin_memcmp(core.stack, corememb[0]+8, 8));
    expect(core.stack[1]==core.stack[0]);
    corememreset(labels);
    corememop(IR_V128LOAD32ZEROM, 0, 2, 2);
    expect(corerun(0, 65536-4, 0, 0)==SWASHM_OK && core.stack[1]==0);
    expect(!__builtin_memcmp(core.stack, corememb[1]+65536-4, 4));
    expect(!__builtin_memcmp((u8 *)core.stack+4, zero8, 4));
    corememreset(labels);
    corememop(IR_V128LOAD8X8SM, 0, 2, 2);
    expect(corerun(0, 65536-7, 0, 0) == SWASHM_TRAP);
    corememreset(labels);
    corememop(IR_V128LOAD32LANEM, 4, 2, 2);
    // v128 slots hold the lanes' bytes in memory order (simd.cpp), so
    // the vectors here are byte images, the same on any host
    u8 lanev[16] = {1,2,3,4,5,6,7,8, 9,10,11,12,13,14,15,16};
    __builtin_memcpy(core.stack+4, lanev, 16);
    expect(corerun(0, 65536-8, 0, 0) == SWASHM_OK);
    __builtin_memcpy(lanev+4, corememb[1]+65532, 4);
    expect(!__builtin_memcmp(core.stack, lanev, 16));
    corememreset(labels);
    corememop(IR_V128LOAD32LANEM, 5, 2, 2);
    expect(corerun(0, 65536-8, 0, 0) == SWASHM_TRAP);
    corememreset(labels);
    corecode(3, 1, 8, 3, 0, 1);
    Cell *vs = coreop(IR_V128STORE16LANEM, 4);
    vs[1].r.a  = 0;
    vs[1].r.b  = 4;
    vs[1].r.c  = 13;                        // masked: lane 5, high half
    vs[2].k    = 0x10;
    vs[3].w.lo = 1;
    coreop(IR_RETP, 1);
    u8 lane5[16] = {0,0,0,0,0,0,0,0, 0,0,0xef,0xbe,0,0,0,0};
    __builtin_memcpy(core.stack+4, lane5, 16);
    expect(corerun(0, 0xff00000000, 0, 0) == SWASHM_OK);
    expect(load16(corememb[0]+0x10) == 0xbeef);
    corememreset(labels);
    corecode(3, 1, 8, 3, 0, 1);
    vs = coreop(IR_V128STOREM, 4);
    vs[1].r.d  = 4;
    vs[1].r.a  = 0;
    vs[3].w.lo = 2;
    coreop(IR_RETP, 1);
    u8 seq[16] = {1,2,3,4,5,6,7,8, 9,10,11,12,13,14,15,16};
    __builtin_memcpy(core.stack+4, seq, 16);
    expect(corerun(0, 65536-16, 0, 0) == SWASHM_OK);
    expect(corememb[1][65535]==0x10 && corememb[1][65520]==0x01);
    expect(corerun(0, 65536-15, 0, 0) == SWASHM_TRAP);

    // memory.size and memory.grow: the result in the address type, -1
    // as all ones or 0xffffffff, refusals uncharged, the max, mempages
    // and the type's pages checked without wrapping
    struct {
        u32 mem; u64 n; u64 want; u64 size; i64 fuel;
    } gs[] = {
        {1, 1, 1, 2, 2048+1},
        {1, 0x100000001, 1, 2, 2048+1},     // i32: 32 bits of n
        {2, 1, 1, 2, 2048+1},
        {2, 0, 1, 1, 1},
        {1, 2, 0xffffffff, 1, 1},
        {2, 2, ~0ull, 1, 1},
        {2, 0x100000001, ~0ull, 1, 1},
        {2, ~0ull, ~0ull, 1, 1},
        {2, 1ull<<48, ~0ull, 1, 1},
        {1, 0xffffffff, 0xffffffff, 1, 1},
        {3, 2, 0xffffffff, 1, 1},           // mempages 2, max 3
        {3, 1, 1, 2, 2048+1},
    };
    for (i32 k = 0; k < countof(gs); k++) {
        corememreset(labels);
        corecode(1, 2, 4, 1, 0, 1);
        Cell *g = coreop(IR_MEMGROWM, 2);
        g[1].ri.d = 1;
        g[1].ri.a = 0;
        g[1].ri.i = (i32)gs[k].mem;
        Cell *sz = coreop(IR_MEMSIZEM, 2);
        sz[1].ri.d = 2;
        sz[1].ri.i = (i32)gs[k].mem;
        Cell *s0 = coreop(IR_MEMSIZE, 2);   // memory 0 from the registers
        s0[1].ri.d = 3;
        coreretn(1, 3);
        swashm_Memory *m = corememp[gs[k].mem];
        u8 *last = m->base + 65536;
        expect(corerun(0, gs[k].n, 0, 0) == SWASHM_OK);
        expect(core.stack[0] == gs[k].want);
        expect(core.stack[1]==gs[k].size && m->size==gs[k].size*65536);
        expect(core.stack[2] == (gs[k].mem==3 ? gs[k].size : 1));
        expect(x->fuel == (1<<20) - gs[k].fuel);
        if (gs[k].size == 2) {
            expect(last[0]==0 && last[65535]==0);    // zeroed
        }
    }

    // memory.fill: d and n by the type, bounds before any write
    corememreset(labels);
    corecode(3, 0, 4, 3, 0, 1);
    Cell *fl = coreop(IR_MEMFILLM, 3);
    fl[1].r.a  = 0;
    fl[1].r.b  = 1;
    fl[1].r.c  = 2;
    fl[2].w.lo = 2;
    coreop(IR_RETP, 1);
    expect(corerun(0, 65536-64, 0x1ab, 64) == SWASHM_OK);
    expect(corememb[1][65536-65]!=0xab && corememb[1][65536-64]==0xab);
    expect(corememb[1][65535]==0xab && x->fuel==(1<<20)-1-2);
    expect(corerun(0, 65536-63, 0xcd, 64) == SWASHM_TRAP);
    expect(x->trap==SWASHM_TRAP_MEMORY && corememb[1][65535]==0xab);
    expect(corerun(0, 0x100000000, 0xcd, 0) == SWASHM_TRAP);
    expect(corerun(0, 65536, 0xcd, 0) == SWASHM_OK);
    expect(corerun(0, 65536, 0xcd, 1ull<<32) == SWASHM_TRAP);
    expect(corememb[1][65535] == 0xab);
    fl[2].w.lo = 1;                         // i32: 32 bits of d and n
    expect(corerun(0, 0x300000010, 0xee, 0x100000002) == SWASHM_OK);
    expect(corememb[0][0x10]==0xee && corememb[0][0x11]==0xee);
    expect(corememb[0][0x12] != 0xee);

    // memory.copy: across memories and address types, n by the narrower
    // type, memmove semantics within one memory
    corememreset(labels);
    corecode(3, 0, 4, 3, 0, 1);
    Cell *cp = coreop(IR_MEMCOPYM, 3);
    cp[1].r.a  = 0;
    cp[1].r.b  = 1;
    cp[1].r.c  = 2;
    cp[2].w.lo = 1;                         // i32 dst
    cp[2].w.hi = 2;                         // i64 src
    coreop(IR_RETP, 1);
    expect(corerun(0, 0x500000020, 65536-4, 0x100000004) == SWASHM_OK);
    expect(load32(corememb[0]+0x20) == load32(corememb[1]+65532));
    expect(corerun(0, 0x20, 1ull<<32, 4) == SWASHM_TRAP);
    expect(x->trap == SWASHM_TRAP_MEMORY);
    cp[2].w.lo = 2;                         // both i64: n is u64
    corememfill();
    expect(corerun(0, 0, 0, 0x100000004) == SWASHM_TRAP);
    x->fuel = 1<<20;
    expect(corerun(0, 1, 0, 64) == SWASHM_OK);
    expect(corememb[1][1]==(u8)(0*7+1) && corememb[1][64]==(u8)(63*7+1));
    expect(x->fuel == (1<<20)-1-2);
    corememfill();
    expect(corerun(0, 0, 1, 64) == SWASHM_OK);
    expect(corememb[1][0]==(u8)(1*7+1) && corememb[1][63]==(u8)(64*7+1));
    expect(corerun(0, 65536, 0, 1) == SWASHM_TRAP);
    expect(corerun(0, 65536, 65536, 0) == SWASHM_OK);
    expect(corerun(0, 0, 65537, 0) == SWASHM_TRAP);
    cp[2].w.lo = 3;                         // memory 0's object
    cp[2].w.hi = 1;
    expect(corerun(0, 65536-8, 0, 8) == SWASHM_OK);
    expect(load64(corememb[2]+65536-8) == load64(corememb[0]));

    // memory.init: s and n are 32 bits, d by the memory's type
    corememreset(labels);
    DataSeg seg = {};
    u8 segbytes[] = {1, 2, 3, 4, 5};
    u8 dropped[1] = {};
    seg.mode  = SEG_PASSIVE;
    seg.bytes = swashm_Str{segbytes, countof(segbytes)};
    core.mod.datas  = &seg;
    core.mod.ndatas = 1;
    core.inst.datadropped = dropped;
    corecode(3, 0, 4, 3, 0, 1);
    Cell *in = coreop(IR_MEMINITM, 3);
    in[1].r.a  = 0;
    in[1].r.b  = 1;
    in[1].r.c  = 2;
    in[2].w.lo = 0;
    in[2].w.hi = 2;
    coreop(IR_RETP, 1);
    expect(corerun(0, 65536-3, 0x100000002, 0x100000003) == SWASHM_OK);
    expect(!__builtin_memcmp(corememb[1]+65533, segbytes+2, 3));
    expect(corerun(0, 65536-2, 2, 3) == SWASHM_TRAP);
    expect(corerun(0, 0x100000000, 0, 0) == SWASHM_TRAP);
    expect(corerun(0, 0, 3, 3) == SWASHM_TRAP);
    dropped[0] = 1;
    expect(corerun(0, 0, 0, 1) == SWASHM_TRAP);
    expect(corerun(0, 65536, 0, 0) == SWASHM_OK);
    core.mod.datas  = 0;
    core.mod.ndatas = 0;
}

// core with its functions inside the store's span, so that funcword
// takes their words, and table 0 with i64 indexes.
static void coretablereset(void *const *labels)
{
    corereset(labels);
    core.store.lo    = (uptr)&core;
    core.store.span  = sizeof(core);
    core.store.region.beg = (byte *)(&core + 1);   // all allocated
    core.table.flags = SWASHM_ADDR64 | (u32)RF_FUNC << TABLE_FAMSHIFT;
}

// The 64 table ops and CALLI64: full 64-bit indexes, out of bounds at
// 2^32 and beyond, where the 2.0 forms read 32 bits.
static void unit_coretable64(void *const *labels)
{
    swashm_Exec *x = &core.x;

    // table.get and table.set
    struct { i32 op; u64 i; i32 status; } gs[] = {
        {IR_TABLEGET,   0x100000001, SWASHM_OK},
        {IR_TABLEGET64, 0x100000001, SWASHM_TRAP},
        {IR_TABLEGET64, 3, SWASHM_OK},
        {IR_TABLEGET64, 4, SWASHM_TRAP},
        {IR_TABLEGET64, ~0ull, SWASHM_TRAP},
        {IR_TABLESET64, 3, SWASHM_OK},
        {IR_TABLESET64, 1ull<<32, SWASHM_TRAP},
    };
    for (i32 k = 0; k < countof(gs); k++) {
        coretablereset(labels);
        core.elems[1] = core.elems[3] = (u64)(uptr)(core.funcs + 1);
        corecode(2, 1, 4, 2, 0, 1);
        Cell *op = coreop(gs[k].op, 2);
        op[1].ri.d = 1;
        op[1].ri.a = 0;
        coreret1(1);
        i32 status = corerun(0, gs[k].i, 0, 0);
        expect(status == gs[k].status);
        if (status != SWASHM_OK) {
            expect(x->trap==SWASHM_TRAP_TABLE && x->r.ip==op);
        } else if (gs[k].op == IR_TABLESET64) {
            expect(core.elems[3] == 0);
        } else {
            expect(core.stack[0] == core.elems[(u32)gs[k].i]);
        }
    }

    // table.grow: n is u64, -1 all ones, refusals uncharged
    struct { u64 n; u64 want; u64 size; i64 fuel; } ws[] = {
        {1, 2, 3, 1+0},
        {4, 2, 6, 1+1},
        {5, ~0ull, 2, 1},
        {0x100000001, ~0ull, 2, 1},
        {~0ull, ~0ull, 2, 1},
        {0, 2, 2, 1},
    };
    for (i32 k = 0; k < countof(ws); k++) {
        coretablereset(labels);
        u64 elems[8] = {};
        core.table.elems = elems;
        core.table.size  = 2;
        core.table.cap   = 8;
        core.table.max   = 6;
        core.store.conf.tableelems = 100;
        x->fuel = 100;
        corecode(2, 1, 4, 2, 0, 1);
        Cell *op = coreop(IR_TABLEGROW64, 3);
        op[1].r.d  = 2;
        op[1].r.a  = 1;
        op[1].r.b  = 0;
        op[2].w.lo = 0;
        coreret1(2);
        u64 w = (u64)(uptr)(core.funcs + 2);
        expect(corerun(0, ws[k].n, w, 0) == SWASHM_OK);
        expect(core.stack[0]==ws[k].want && core.table.size==ws[k].size);
        expect(x->fuel == 100 - ws[k].fuel);
        expect(elems[ws[k].size-1] == (ws[k].size>2 ? w : 0));
    }

    // table.fill, table.copy and table.init with i64 indexes; copy's n is
    // 32 bits when either table is i32
    coretablereset(labels);
    swashm_Table  t32 = core.table;
    u64           e32[4] = {};
    swashm_Table *tabs[2] = {&core.table, &t32};
    t32.elems = e32;
    t32.flags = (u32)RF_FUNC << TABLE_FAMSHIFT;   // i32 addresses
    core.inst.tables = tabs;
    u64 w = (u64)(uptr)(core.funcs + 3);
    corecode(3, 0, 4, 3, 0, 1);
    Cell *fl = coreop(IR_TABLEFILL64, 3);
    fl[1].r.a = 0;
    fl[1].r.b = 1;
    fl[1].r.c = 2;
    coreop(IR_RETP, 1);
    expect(corerun(0, 2, w, 2)==SWASHM_OK && core.elems[3]==w);
    expect(core.elems[1] == 0);
    expect(corerun(0, 0x100000000, w, 1) == SWASHM_TRAP);
    expect(x->trap == SWASHM_TRAP_TABLE);
    expect(corerun(0, 0, w, 0x100000000) == SWASHM_TRAP);
    expect(corerun(0, 4, w, 0) == SWASHM_OK);
    expect(corerun(0, 5, w, 0)==SWASHM_TRAP && !core.elems[0]);

    coretablereset(labels);
    core.inst.tables = tabs;
    core.elems[0] = w;
    corecode(3, 0, 4, 3, 0, 1);
    Cell *cp = coreop(IR_TABLECOPY64, 3);
    cp[1].r.a  = 0;
    cp[1].r.b  = 1;
    cp[1].r.c  = 2;
    cp[2].w.lo = 1;                         // i32 dst: d and n 32 bits
    cp[2].w.hi = 0;                         // i64 src: s 64
    coreop(IR_RETP, 1);
    expect(corerun(0, 0x100000003, 0, 0x100000001) == SWASHM_OK);
    expect(e32[3] == w);
    expect(corerun(0, 0, 0x100000000, 1) == SWASHM_TRAP);
    expect(x->trap == SWASHM_TRAP_TABLE);
    cp[2].w.lo = 0;                         // both i64: n is u64
    cp[2].w.hi = 0;
    expect(corerun(0, 0, 0, 0x100000000) == SWASHM_TRAP);
    x->fuel = 1000;
    expect(corerun(0, 1, 0, 3)==SWASHM_OK && core.elems[1]==w);
    expect(x->fuel == 1000-1-0);

    coretablereset(labels);
    ElemSeg  es = {};
    ElemItem items[2] = {{ITEM_FUNC, 4}, {ITEM_NULL, 0}};
    u8       dropped[1] = {};
    es.mode  = SEG_PASSIVE;
    es.type  = HT_FUNC;
    es.count = 2;
    es.items = items;
    core.mod.elems  = &es;
    core.mod.nelems = 1;
    core.inst.elemdropped = dropped;
    core.elems[3] = w;
    corecode(3, 0, 4, 3, 0, 1);
    Cell *ti = coreop(IR_TABLEINIT64, 3);
    ti[1].r.a = 0;
    ti[1].r.b = 1;
    ti[1].r.c = 2;
    coreop(IR_RETP, 1);
    expect(corerun(0, 2, 0x100000000, 0x100000002) == SWASHM_OK);
    expect(core.elems[2]==(u64)(uptr)core.fptrs[4] && !core.elems[3]);
    expect(corerun(0, 0x100000002, 0, 1) == SWASHM_TRAP);
    expect(x->trap == SWASHM_TRAP_TABLE);
    expect(corerun(0, 3, 0, 2) == SWASHM_TRAP);
    expect(corerun(0, 4, 2, 0) == SWASHM_OK);
    expect(corerun(0, 4, 3, 0) == SWASHM_TRAP);
    core.mod.elems  = 0;
    core.mod.nelems = 0;

    // CALLI64: bounds over all 64 bits, then as CALLI
    struct { u64 idx; i32 status, trap; u64 result; } cs[] = {
        {0, SWASHM_OK, 0, 8},
        {(1ull<<32), SWASHM_TRAP, SWASHM_TRAP_UNDEFINED, 0},
        {1, SWASHM_TRAP, SWASHM_TRAP_UNINITIALIZED, 0},
        {2, SWASHM_OK, 0, 6},
        {3, SWASHM_TRAP, SWASHM_TRAP_SIGNATURE, 0},
        {4, SWASHM_TRAP, SWASHM_TRAP_UNDEFINED, 0},
        {~0ull, SWASHM_TRAP, SWASHM_TRAP_UNDEFINED, 0},
    };
    for (i32 tail = 0; tail < 2; tail++) {
        for (i32 k = 0; k < countof(cs); k++) {
            coretablereset(labels);
            corecode(2, 1, 6, 2, 0, 1);
            Cell *ci = coreop(tail ? IR_TCALLI64 : IR_CALLI64, 3);
            ci[1].r.d  = 1;
            ci[1].r.a  = 0;
            if (tail) {
                coreretn(1, 1);
            } else {
                coreret1(1);
            }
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
            }
        }
    }

    // A host callee through CALLI64 and TCALLI64: nested calls start at
    // the index slot, which a rerun after a stop reads again, all 64
    // bits of it (callhostfn, resumecheck)
    for (i32 tail = 0; tail < 2; tail++) {
        coretablereset(labels);
        x->calli64  = labels[IR_CALLI64];
        x->tcalli64 = labels[IR_TCALLI64];
        corecode(4, 1, 8, 4, 0, 1);
        Cell *ci = coreop(tail ? IR_TCALLI64 : IR_CALLI64, 3);
        ci[1].r.d  = 1;
        ci[1].r.a  = 3;
        ci[2].w.lo = 1;
        coreretn(1, 1);
        core.elems[3] = (u64)(uptr)(core.funcs + CF_PROBE);
        core.funcs[CF_PROBE].type = core.types + 1;
        coreprobe.yields = 1;
        core.stack[3] = 3;
        expect(corerun(0, 0, 40, 41) == SWASHM_YIELDED);
        expect(x->r.ip==ci && coreprobe.top==core.stack+3);
        expect(core.stack[1]==40 && core.stack[2]==41 && core.stack[3]==3);
        resumecheck(x);
        expect(x->resumehost == core.funcs+CF_PROBE);
        core.stack[3] = 0x100000003;        // a 2.0 read would find it
        resumecheck(x);
        expect(!x->resumehost && !x->resumeip);
        core.stack[3] = 3;
        expect(run(x, 0)==SWASHM_OK && coreprobe.calls==2);
        expect(!coreprobe.last.resumed && coreprobe.top==core.stack+3);
    }

    // callhostfn tests the index slot before the labels: a CALLX at base
    // 0 to a () -> () host function passes the slot test (its r.a is 0,
    // so fp + 1 is past its base), but it has no index, so what a nested
    // call leaves there stays
    coretablereset(labels);
    x->calli64  = labels[IR_CALLI64];
    x->tcalli64 = labels[IR_TCALLI64];
    coretype(2, 0, 0, 0, 0, 0);
    core.funcs[CF_PROBE].type = core.types + 2;
    corecode(1, 1, 4, 1, 0, 1);
    corecallx(0, CF_PROBE);
    coreret1(0);
    coreprobe.yields = 1;
    expect(corerun(0, 7, 0, 0) == SWASHM_YIELDED);
    expect(coreprobe.top==core.stack && core.stack[0]==COREJUNK);
    expect(run(x, 0)==SWASHM_OK && coreprobe.calls==2);
}

// M9: typed function references (§11.6)

// CALLR and TCALLR at base 1 of a (ref i32) -> (i32) function, its
// reference in slot 0, then RET1 or RETN.
static Cell *corecallr(i32 op)
{
    corecode(2, 1, 6, 2, 0, 1);
    Cell *c = coreop(op, 3);
    c[1].r.d  = 1;
    c[1].r.a  = 0;
    c[2].w.lo = 0;
    if (op == IR_CALLR) {
        coreret1(1);
    } else {
        coreretn(1, 1);
    }
    corecode(1, 1, 5, 1, 0, 2);             // code 1: inc, Wasm
    corecallx(0, CF_INC);
    coreop(IR_RETP, 1);
    return c;
}

// call_ref and return_call_ref: null traps NULLFUNC, a word that is no
// function of this store traps INTERNAL (§4.7), and a function is
// entered as CALLX does, Wasm or host. A callee of another type traps
// INTERNAL: TCALLR's check is in every build (h_ctl.inc), CALLR's in
// test builds only, standing in for validation. The host
// path keeps the reference's word over a stop (callhostfn), and
// resumecheck drops a resume mark once the slot changes. br_on_null and
// br_on_non_null test all 64 bits and charge as br_if does;
// ref.as_non_null traps NULLREF. call_indirect passes a declared
// subtype of its type (canonsub), and nothing else.
static void unit_coreref(void *const *labels)
{
    swashm_Exec *x = &core.x;
    for (i32 tail = 0; tail < 2; tail++) {
        i32 op = tail ? IR_TCALLR : IR_CALLR;
        struct { i32 ref; u64 word; i32 status, trap; u64 result; } cs[] = {
            {1,  0, SWASHM_OK,   0, 8},                     // Wasm
            {2,  0, SWASHM_OK,   0, 6},                     // host
            {0,  0, SWASHM_TRAP, SWASHM_TRAP_NULLFUNC, 0},
            {-1, 4, SWASHM_TRAP, SWASHM_TRAP_INTERNAL, 0},  // misaligned
            {-1, 0, SWASHM_TRAP, SWASHM_TRAP_INTERNAL, 0},  // the stack
            {-1, 1, SWASHM_TRAP, SWASHM_TRAP_INTERNAL, 0},  // high bits
            {-1, 2, SWASHM_TRAP, SWASHM_TRAP_INTERNAL, 0},  // elsewhere
            {3,  0, SWASHM_TRAP, SWASHM_TRAP_INTERNAL, 0},  // other store
            {4,  0, SWASHM_TRAP, SWASHM_TRAP_INTERNAL, 0},  // mistyped
            {5,  0, SWASHM_OK,   0, 8},                     // a subtype
            {6,  0, SWASHM_TRAP, SWASHM_TRAP_INTERNAL, 0},  // same sig
        };
        for (i32 k = 0; k < countof(cs); k++) {
            CanonType *sub[2] = {core.types + 0, core.types + 3};
            corereset(labels);
            core.store.lo   = (uptr)&core;
            core.store.span = sizeof(core);
            core.store.region.beg = (byte *)(&core + 1);   // all allocated
            Cell *cr = corecallr(op);
            u64   w  = 0;
            switch (cs[k].ref) {
            case 1: w = (u64)(uptr)(core.funcs + 1);        break;
            case 2: w = (u64)(uptr)(core.funcs + CF_DEC);   break;
            case 3: w = (u64)(uptr)(core.funcs + 2);   // not this
                    core.funcs[2].store = 0;           //   store's
                    core.freg[2] = 0;                       break;
            case 4: w = (u64)(uptr)(core.funcs + CF_PROBE); break;
            case 5:                                 // type 3, of type 0's
            case 6: coretype(3, 1, 1, VT_I32, VT_I32, 0);   // signature,
                    if (cs[k].ref == 5) {           //   a declared subtype
                        core.types[3].depth  = 1;   //   of 0 or not
                        core.types[3].supers = sub;
                    }
                    core.funcs[1].type = core.types + 3;
                    w = (u64)(uptr)(core.funcs + 1);        break;
            }
            switch (cs[k].word) {
            case 4: w = (u64)(uptr)(core.funcs + 1) + 4;   break;
            case 0: w = cs[k].ref<0 ? (u64)(uptr)core.stack : w;  break;
            case 1: w = (u64)(uptr)(core.funcs + 1) | (u64)1<<63;  break;
            case 2: w = (u64)(uptr)(&core + 1) + 64;        break;
            }
            i32 status = corerun(0, w, 7, 0);
            expect(status == cs[k].status);
            if (status == SWASHM_OK) {
                expect(core.stack[0] == cs[k].result);
                expect(x->fuel == 1000 - 1 - (cs[k].result==8 ? 2 : 0));
                expect(x->r.rec == core.recs);
            } else {
                expect(x->trap==cs[k].trap && x->r.ip==cr && x->fuel==999);
                expect(core.stack[0]==w && core.stack[1]==7);
            }
        }

        // A host callee: nested calls start right after the arguments, at
        // the reference slot, which a rerun reads again; resumecheck
        // keeps the mark while the slot holds the host function. Without
        // the label, callhostfn would not keep its word
        for (i32 label = 0; label < 2; label++) {
            for (i32 moved = 0; moved < 2; moved++) {
                corereset(labels);
                core.store.lo   = (uptr)&core;
                core.store.span = sizeof(core);
                core.store.region.beg = (byte *)(&core + 1);   // all allocated
                x->callr  = label ? labels[IR_CALLR] : 0;
                x->tcallr = label ? labels[IR_TCALLR] : 0;
                corecode(4, 1, 8, 4, 0, 1);
                Cell *cr = coreop(op, 3);
                cr[1].r.d  = 1;
                cr[1].r.a  = 3;
                cr[2].w.lo = 1;             // probe's type
                if (tail) {
                    coreretn(1, 1);
                } else {
                    coreret1(1);
                }
                corecode(1, 1, 5, 1, 0, 2);
                corecallx(0, CF_INC);
                coreop(IR_RETP, 1);
                core.funcs[CF_PROBE].type = core.types + 1;
                coreprobe.yields = 1;
                core.stack[3] = (u64)(uptr)(core.funcs + CF_PROBE);
                expect(corerun(0, 0, 40, 41) == SWASHM_YIELDED);
                expect(x->r.ip==cr && x->fuel==999);
                expect(coreprobe.top == core.stack+3);
                expect((core.stack[3]==COREJUNK) == !label);
                expect(x->resumeip==cr);
                expect(x->resumehost==core.funcs+CF_PROBE);
                if (!label) {
                    continue;
                }
                if (moved) {                // now a call of Wasm inc(40),
                    core.stack[3] = (u64)(uptr)(core.funcs + 1);
                    core.funcs[1].type = core.types + 1;    // well typed
                }
                resumecheck(x);
                expect((x->resumeip==0)==moved && (x->resumehost==0)==moved);
                u64 fw = (u64)(uptr)(core.funcs + 1);   // probe's result
                coreprobe.result = fw;
                expect(run(x, 0) == SWASHM_OK);
                expect(core.stack[0] == (moved ? 41u : fw));
                expect(coreprobe.calls == 2-moved);
                expect(moved || coreprobe.last.resumed);
                expect(x->r.rec == core.recs);
            }
        }
    }

    // br_on_null, br_on_non_null: values move only on the taken edge,
    // which charges its branch cell; the fall charges cell 2's w.lo
    u64 words[] = {0, 1, (u64)1<<32, (u64)1<<63, ~(u64)0};
    for (i32 nn = 0; nn < 2; nn++) {
        for (i32 k = 0; k < countof(words); k++) {
            corereset(labels);
            corecode(2, 1, 6, 2, 0, 1);
            Cell *b = coreop(nn ? IR_BRNONNULL : IR_BRNULL, 4);
            b[1].r = {0, 1, 1, 0};          // ref in 0, the value in 1
            b[2].w.lo = 2;
            Cell *k99 = coreop(IR_CONST32, 2);
            k99[1].ri.d = 0;
            k99[1].ri.i = 99;
            coreret1(0);
            corebr(b+3, coreret1(0), 3);
            b32 taken = !words[k] == !nn;
            expect(corerun(0, words[k], 7, 0) == SWASHM_OK);
            expect(core.stack[0] == (taken ? 7u : 99u));
            expect(x->fuel == 1000 - 1 - (taken ? 3 : 2));

            // A stop at either charge moves nothing, and reruns
            corereset(labels);
            corecode(2, 1, 6, 2, 0, 1);
            b = coreop(nn ? IR_BRNONNULL : IR_BRNULL, 4);
            b[1].r = {0, 1, 1, 0};
            b[2].w.lo = 2;
            coreop(IR_CONST32, 2)[1].ri.i = 99;
            coreret1(0);
            corebr(b+3, coreret1(0), 3);
            x->fuel = 2;
            expect(corerun(0, words[k], 7, 0) == SWASHM_OUTOFFUEL);
            expect(x->r.ip==b && x->fuel==1 && x->need==(taken ? 3 : 2));
            expect(core.stack[0]==words[k] && core.stack[1]==7);
            x->fuel = 3;
            expect(run(x, 0) == SWASHM_OK);
            expect(core.stack[0] == (taken ? 7u : 99u));
            expect(x->fuel == (taken ? 0 : 1));
        }
    }

    // ref.as_non_null: the word stays as it is, but null traps
    for (i32 k = 0; k < countof(words); k++) {
        corereset(labels);
        corecode(1, 1, 5, 1, 0, 1);
        Cell *r = coreop(IR_REFASNN, 2);
        r[1].r.a = 0;
        coreret1(0);
        i32 status = corerun(0, words[k], 0, 0);
        expect(status == (words[k] ? SWASHM_OK : SWASHM_TRAP));
        expect(core.stack[0]==words[k] && x->fuel==999);
        expect(words[k] || (x->trap==SWASHM_TRAP_NULLREF && x->r.ip==r));
    }

    // call_indirect: type 3 is a declared subtype of type 0, the same
    // signature, so a function of type 3 passes for 0, but not one of
    // type 0 for 3, nor probe's (type 1, depth 0) for 0
    i32 ops[] = {IR_CALLI, IR_TCALLI, IR_CALLI64, IR_TCALLI64};
    for (i32 i = 0; i < countof(ops); i++) {
        for (i32 k = 0; k < 4; k++) {
            corereset(labels);
            coretype(3, 1, 1, VT_I32, VT_I32, 0);
            CanonType *sub[2] = {core.types + 0, core.types + 3};
            core.types[3].depth  = 1;
            core.types[3].supers = sub;
            core.funcs[1].type   = core.types + (k==3 ? 0 : 3);
            corecode(2, 1, 6, 2, 0, 1);
            Cell *ci = coreop(ops[i], 3);
            ci[1].r.d  = 1;
            ci[1].r.a  = 0;
            ci[2].w.lo = k==3 ? 3 : 0;
            if (ops[i]==IR_TCALLI || ops[i]==IR_TCALLI64) {
                coreretn(1, 1);
            } else {
                coreret1(1);
            }
            corecode(1, 1, 5, 1, 0, 2);
            corecallx(0, CF_INC);
            coreop(IR_RETP, 1);
            core.elems[0] = (u64)(uptr)(core.funcs + 1);
            core.elems[1] = (u64)(uptr)(core.funcs + CF_PROBE);
            core.elems[2] = (u64)(uptr)(core.funcs + 1);
            core.funcs[CF_PROBE].type = core.types + 1;
            u64 idx[] = {0, 1, 2, 0};
            i32 status = corerun(0, idx[k], 7, 0);
            if (k==0 || k==2) {
                expect(status==SWASHM_OK && core.stack[0]==8);
                expect(x->fuel == 1000 - 3);
            } else {
                expect(status == SWASHM_TRAP);
                expect(x->trap==SWASHM_TRAP_SIGNATURE && x->r.ip==ci);
                expect(coreprobe.calls == 0);
            }
        }
    }

    // callhostfn bounds a host callee's span by the value stack: release
    // CALLR trusts its type, so only a translator bug could hand probe
    // more slots than the frame holds, which must trap INTERNAL rather
    // than give probe slots past the stack. CALLX at base 1, the span
    // from the stack's end, filling it and one past.
    for (i32 past = 0; past < 2; past++) {
        corereset(labels);
        i32 span = countof(core.stack) - 1 + past;
        core.types[1].pslots = span;
        corecode(1, 1, 3, 1, 0, 1);
        Cell *c = corecallx(1, CF_PROBE);
        coreret1(1);
        i32 status = corerun(0, 0, 0, 0);
        if (past) {
            expect(status==SWASHM_TRAP && x->trap==SWASHM_TRAP_INTERNAL);
            expect(x->r.ip==c && coreprobe.calls==0);
        } else {
            expect(status==SWASHM_OK && coreprobe.calls==1);
            expect(coreprobe.last.slots==core.stack+1);
        }
    }
}

// refuel consumes an interrupt, so it also clears the fuel host throws
// charged since that interrupt was found (x->intwait): otherwise the
// next interrupt ends a call at its first host throw, not resumable,
// though host throws had charged nothing since (M10 G-fuzz fix gf1).
// Built on unit_exn.inc's harness, included before this file.
static void unit_coreintwait()
{
    eureset();
    swashm_Exec *x    = eu.x;
    i32          host = euhostfunc(euhost);
    i32 fv = eufunc(EU_TII, 4, 1);      // an uncaught host throw
    Cell *ip = euop(IR_CALLX, 2);    ip[1].ri.d = 2;  ip[1].ri.i = host;
    ip = euop(IR_TRAP, 2);           ip[1].w.lo = SWASHM_TRAP_UNREACHABLE;
    i32 fw = eufunc(EU_TII, 4, 1);      // calls that, then charges
    ip = euop(IR_CALLX, 2);          ip[1].ri.d = 2;  ip[1].ri.i = host;
    ip = euop(IR_FUEL, 2);           ip[1].w.lo = 1;
    ip = euop(IR_RET1, 2);           ip[1].r.a = 0;

    i64 slice = x->slice;
    x->slice  = 1;
    x->fuel   = 1000;

    // In a nested call the host throws with an interrupt pending: under a
    // slice, so the call ends with the exception, the interrupt pending
    // until a charge consumes it, resumable, and starts the count over. So
    // the next one's first host throw doesn't end its call, either
    for (i32 i = 0; i < 2; i++) {
        eu.mode   = 9;
        eu.nested = fv;
        expect(eucall(fw, 5) == SWASHM_INTERRUPTED);
        expect(eu.nested==SWASHM_EXCEPTION && !x->interrupt);
        expect(eu.intwait>0 && x->intwait==0);
        swashm_Result rr = swashm_resume(x);
        expect(rr.status==SWASHM_OK && x->stack[0]==5);
    }

    x->slice = slice;
}

// M11: a fake cage for the GC handlers. Module types: 0 struct A
// {i64, i64} (24 bytes, depth 0, not final), 1 struct B {i64, i64, i32}
// (32, depth 1, A's subtype), 2 array i32, 3 array i64, 4 struct {i8,
// i16, i32, v128} (32), 5 a function type, 0 (no record). The table:
// A at 16, B at 32, the arrays at 48 and 56, 4 at 64.
struct CoreGc {
    alignas(16) u8 cage[GC_PAD + 8192 + 16384]; // + gcreserve's room
    u32         tab[128 + GC_TABSLACK];
    u32         recs[6];
    DefType     types[6];
    FieldType   fields[5][4];
};
static CoreGc coregcst;

static void coregcrec(u32 r, u32 kind, u32 depth, u32 size, u32 count,
                      u32 super)
{
    u32 *t = coregcst.tab + r;
    t[GT_INFO]  = GR_START | kind | depth<<8;
    t[GT_SIZE]  = size;
    t[GT_COUNT] = count;
    if (depth) {
        t[GT_DISPLAY] = super;
    }
    t[GT_DISPLAY+depth] = r;
}

static FieldType coregcfield(u8 kind, u32 off)
{
    FieldType f = {};
    f.kind = kind;
    f.mut  = 1;
    f.off  = off;
    return f;
}

static void coregcreset(void *const *labels)
{
    corereset(labels);
    CoreGc *g = &coregcst;
    *g = CoreGc{};
    coregcrec(16, GR_STRUCT, 0, 24, 2, 0);
    coregcrec(32, GR_STRUCT, 1, 32, 3, 16);
    coregcrec(48, GR_ARRAY,  0, 4, GK_I32, 0);
    coregcrec(56, GR_ARRAY,  0, 8, GK_I64, 0);
    coregcrec(64, GR_STRUCT, 0, 32, 4, 0);
    for (i32 i = 0; i < 5; i++) {
        g->types[i].kind    = i==2 || i==3 ? DT_ARRAY : DT_STRUCT;
        g->types[i].fields  = g->fields[i];
        g->types[i].super   = -1;
    }
    u32 recs[] = {16, 32, 48, 56, 64, 0};
    for (i32 i = 0; i < 6; i++) {
        g->recs[i] = recs[i];
    }
    g->types[0].size = 24;  g->types[0].nparams = 2;
    g->types[1].size = 32;  g->types[1].nparams = 3;  g->types[1].depth = 1;
    g->types[2].size = 4;   g->types[2].nparams = 1;
    g->types[3].size = 8;   g->types[3].nparams = 1;
    g->types[4].size = 32;  g->types[4].nparams = 4;
    g->types[5].kind = DT_FUNC;
    g->fields[0][0] = coregcfield(GK_I64, 8);
    g->fields[0][1] = coregcfield(GK_I64, 16);
    g->fields[1][0] = coregcfield(GK_I64, 8);
    g->fields[1][1] = coregcfield(GK_I64, 16);
    g->fields[1][2] = coregcfield(GK_I32, 24);
    g->fields[2][0] = coregcfield(GK_I32, 0);
    g->fields[3][0] = coregcfield(GK_I64, 0);
    g->fields[4][0] = coregcfield(GK_I8,  8);
    g->fields[4][1] = coregcfield(GK_I16, 10);
    g->fields[4][2] = coregcfield(GK_I32, 12);
    g->fields[4][3] = coregcfield(GK_V128, 16);
    core.mod.types  = g->types;
    core.mod.ntypes = 6;
    core.inst.gcrecs = g->recs;

    swashm_Exec *x = &core.x;
    x->gc.top     = g->cage + sizeof(g->cage);
    x->gc.ext     = GC_PAD;
    x->gc.limit   = sizeof(g->cage);
    x->gc.old     = GC_PAD;
    core.store.gc.claim = x->gc.limit;      // M12: the reserve's place
    x->gc.tab     = g->tab;
    x->gc.tabmask = 127;
    x->fuel       = 1000;
}

// Code 0: params in slots 0-2, one op of n cells, then RET1 of slot r.
static Cell *coregcop(i32 op, i32 n, i32 r)
{
    corecode(3, 1, 12, 3, 0, 1);
    Cell *c = coreop(op, n);
    coreret1(r);
    return c;
}

// The handlers of h_gc.inc on a fake cage: allocation, the cage checks
// and their traps, accesses, i31, casts, the conversions, bulk ops.
static void unit_coregc(void *const *labels)
{
    swashm_Exec *x   = &core.x;
    CoreGc      *g   = &coregcst;
    u8         *&top = x->gc.top;

    // STRUCTNEW8: the bump, the header, the fields, the word
    coregcreset(labels);
    Cell *c = coregcop(IR_STRUCTNEW8, 3, 0);
    c[2].w = {0, 24};
    expect(corerun(0, 0x2222222222222222, 7, 0) == SWASHM_OK);
    u64 w = core.stack[0];
    expect(w == GC_PAD+24 && x->gc.ext == GC_PAD+24);
    expect(*(u32 *)(top - w) == 16);
    expect(GC_HEADER==4 || *(u32 *)(top - w + 4) == 0);
    expect(*(GcField64 *)(top - w + GC_HEADER) == 0x2222222222222222);
    expect(*(GcField64 *)(top - w + GC_HEADER + 8) == 7);
    expect(x->fuel == 1000-1);

    // STRUCTGET: the field's end in ri.i
    struct { i32 op; i32 fe; u64 want; } gs[] = {
        {IR_STRUCTGET64,  GC_HEADER+8,  0x2222222222222222},
        {IR_STRUCTGET64,  GC_HEADER+16, 7},
        {IR_STRUCTGET32,  GC_HEADER+4,  0x22222222},
        {IR_STRUCTGET8S,  GC_HEADER+1,  0x22},
        {IR_STRUCTGET16S, GC_HEADER+8,  0x2222},
        {IR_STRUCTGET16U, GC_HEADER+2,  0x2222},
    };
    for (i32 k = 0; k < countof(gs); k++) {
        u8 save[24];
        xcpy(save, top - w, 24);
        coregcreset(labels);
        xcpy(top - w, save, 24);
        x->gc.ext = w;
        c = coregcop(gs[k].op, 2, 1);
        c[1].ri = {1, 0, gs[k].fe};
        expect(corerun(0, w, 0, 0) == SWASHM_OK);
        expect(core.stack[0] == gs[k].want);
        if (gs[k].op == IR_STRUCTGET64) {
            // null; a word too small for the field; past the cage
            u64 bad[] = {0, 8, w+8};
            i32 trap[] = {SWASHM_TRAP_NULLSTRUCT, SWASHM_TRAP_INTERNAL,
                          SWASHM_TRAP_INTERNAL};
            for (i32 j = 0; j < 3; j++) {
                x->fuel = 1000;
                expect(corerun(0, bad[j], 0, 0) == SWASHM_TRAP);
                expect(x->trap == trap[j]);
            }
        }
    }
    coregcreset(labels);                        // sign extension
    *(u8 *)(top - GC_PAD - 32 + 9) = 0x80;
    *(GcField16 *)(top - GC_PAD - 32 + 10) = 0x8001;
    x->gc.ext = GC_PAD + 32;
    c = coregcop(IR_STRUCTGET8S, 2, 1);
    c[1].ri = {1, 0, 10};
    expect(corerun(0, GC_PAD+32, 0, 0) == SWASHM_OK);
    expect(core.stack[0] == 0xffffff80);
    coregcreset(labels);
    x->gc.ext = GC_PAD + 32;
    *(GcField16 *)(top - GC_PAD - 32 + 10) = 0x8001;
    c = coregcop(IR_STRUCTGET16S, 2, 1);
    c[1].ri = {1, 0, 12};
    expect(corerun(0, GC_PAD+32, 0, 0) == SWASHM_OK);
    expect(core.stack[0] == 0xffff8001);

    // STRUCTNEW, the generic form: packed fields and a v128 from slots
    coregcreset(labels);
    corecode(3, 1, 12, 3, 0, 1);
    c = coreop(IR_STRUCTNEW, 3);
    c[1].r.d = 4;
    c[2].w   = {4, 32};
    coreret1(4);
    core.stack[4] = 0x1ff;
    core.stack[5] = 0x12345;
    core.stack[6] = 0xdeadbeefcafe;
    core.stack[7] = 0x0102030405060708;
    core.stack[8] = 0x1112131415161718;
    // corerun overwrites stack[0..2] only
    expect(corerun(0, 0, 0, 0) == SWASHM_OK);
    w = core.stack[0];
    expect(w == GC_PAD+32 && *(u32 *)(top - w) == 64);
    expect(*(top - w + 8) == 0xff);
    expect(*(u16 *)(top - w + 10) == 0x2345);
    expect(*(u32 *)(top - w + 12) == 0xbeefcafe);
    expect(*(u64 *)(top - w + 16) == 0x0102030405060708);
    expect(*(u64 *)(top - w + 24) == 0x1112131415161718);

    // Arrays: ARRAYNEW splats, ARRAYGET checks the index, then ARRAYLEN
    coregcreset(labels);
    c = coregcop(IR_ARRAYNEW, 3, 2);
    c[1].r = {2, 0, 1, 2};
    c[2].w = {2, 0};
    expect(corerun(0, 0xabcd, 3, 0) == SWASHM_OK);
    w = core.stack[0];
    expect(w == GC_PAD+((GC_ARRAYHEADER+12+GC_GRAIN-1) & -GC_GRAIN));
    expect(*(u32 *)(top - w) == 48);
    expect(*(u32 *)(top - w + 4) == 3);
    expect(*(u32 *)(top - w + 8) == 0xabcd && *(u32 *)(top - w + 16) == 0xabcd);
    for (i32 i = 0; i < 5; i++) {
        u64 save = x->gc.ext;
        coregcreset(labels);
        x->gc.ext = save;
        *(u32 *)(top - w)     = 48;
        *(u32 *)(top - w + 4) = 3;
        *(u32 *)(top - w + 16) = 0x5555;
        c = coregcop(IR_ARRAYGET32, 2, 2);
        c[1].r = {2, 0, 1, 0};
        u64 arr = i==3 ? 0 : i==4 ? 16 : w;
        *(u32 *)(top - 16 + 4) = 100;           // a forged length
        i32 st = corerun(0, arr, i==4 ? 5 : (u64)i, 0);
        if (i < 3) {
            expect(st == SWASHM_OK);
            expect(core.stack[0] == (i==2 ? 0x5555u : 0u));
        } else if (i == 3) {
            expect(st==SWASHM_TRAP && x->trap==SWASHM_TRAP_NULLARRAY);
        } else {
            expect(st==SWASHM_TRAP && x->trap==SWASHM_TRAP_INTERNAL);
        }
    }
    coregcreset(labels);
    x->gc.ext = w;
    *(u32 *)(top - w + 4) = 3;
    c = coregcop(IR_ARRAYSET32, 2, 0);
    c[1].r = {2, 0, 1, 0};
    expect(corerun(0, w, 3, 9) == SWASHM_TRAP);
    expect(x->trap == SWASHM_TRAP_ARRAY);
    coregcreset(labels);
    x->gc.ext = w;
    *(u32 *)(top - w + 4) = 3;
    c = coregcop(IR_ARRAYLEN, 2, 1);
    c[1].r = {1, 0, 0, 0};
    expect(corerun(0, w, 0, 0) == SWASHM_OK && core.stack[0] == 3);

    // ARRAYNEWD charges bytes / 32 and the debt, once
    coregcreset(labels);
    x->debt = 5;
    c = coregcop(IR_ARRAYNEWD, 3, 2);
    c[1].r = {2, 0, 1, 3};
    c[2].w = {3, 0};
    expect(corerun(0, 0, 64, 0) == SWASHM_OK);
    expect(x->fuel == 1000-1-(8+512)/32-5 && x->debt == 0);
    expect(core.stack[0] == GC_PAD+520 && *(u32 *)(top - GC_PAD - 520) == 56);

    // Past the limit: run()'s collecting exit, gcalloc's status, and
    // nothing written. The store's region ends at the claim, its reserve
    // in the fake cage, with no room to grow: gcalloc collects (nothing
    // is live), then fails
    coregcreset(labels);
    x->gc.limit = GC_PAD + 16;
    core.store.gc.claim = x->gc.limit;
    Arena saved = core.store.region;
    core.store.region.end = gcclaimend(x->gc.top, x->gc.limit);
    core.store.region.beg = core.store.region.end;
    expect(core.store.region.end >= (byte *)coregcst.cage);
    c = coregcop(IR_STRUCTNEW8, 3, 0);
    c[2].w = {0, 24};
    expect(corerun(0, 1, 2, 0) == SWASHM_OOM);
    expect(x->gc.ext == GC_PAD && x->fuel == 1000-1);
    core.store.region = saved;
    #ifdef SWASHM_ASAN
    __asan_unpoison_memory_region(g->cage, sizeof(g->cage));   // gcclaim's
    #endif

    // i31
    struct { i32 op; u64 a; i32 st; u64 want; } is[] = {
        {IR_REFI31,  0xffffffff, SWASHM_OK, 0xffffffff},
        {IR_REFI31,  0x40000001, SWASHM_OK, 0x80000003},
        {IR_I31GETS, 0xffffffff, SWASHM_OK, 0xffffffff},
        {IR_I31GETU, 0xffffffff, SWASHM_OK, 0x7fffffff},
        {IR_I31GETS, 0x7ffffffd, SWASHM_OK, 0x3ffffffe},
        {IR_I31GETS, 0, SWASHM_TRAP, 0},
        {IR_I31GETU, 0, SWASHM_TRAP, 0},
    };
    for (i32 k = 0; k < countof(is); k++) {
        coregcreset(labels);
        c = coregcop(is[k].op, 2, 1);
        c[1].r = {1, 0, 0, 0};
        expect(corerun(0, is[k].a, 0, 0) == is[k].st);
        if (is[k].st == SWASHM_OK) {
            expect(core.stack[0] == is[k].want);
        } else {
            expect(x->trap == SWASHM_TRAP_NULLI31);
        }
    }

    // Casts: an A object and a B object, A's subtype
    struct { i32 op; i32 kind; u32 rec; u32 imm; u32 dfin; u64 want; } cs[] = {
        {IR_REFTEST,  0, 16, CK_STRUCT, 0, 1},
        {IR_REFTEST,  0, 16, CK_ARRAY,  0, 0},
        {IR_REFTEST,  0, 48, CK_ARRAY,  0, 1},
        {IR_REFTEST,  0, 16, CK_EQ,     0, 1},
        {IR_REFTEST,  0, GC_BOXREC, CK_EQ, 0, 0},
        {IR_REFTEST,  0, GC_BOXREC, CK_TOP, 0, 1},
        {IR_REFTEST,  1, 0, CK_I31,     0, 1},      // an i31
        {IR_REFTEST,  1, 0, CK_STRUCT,  0, 0},
        {IR_REFTEST,  2, 0, CK_STRUCT,  0, 0},      // null
        {IR_REFTEST,  2, 0, CK_STRUCT|CK_NULL, 0, 1},
        {IR_REFTESTT, 0, 16, 0, 0, 1},              // A as A
        {IR_REFTESTT, 0, 32, 0, 0, 1},              // B as A
        {IR_REFTESTT, 0, 16, 1, 1, 0},              // A as B
        {IR_REFTESTT, 0, 32, 1, 1, 1},
        {IR_REFTESTT, 0, 48, 0, 0, 0},
        {IR_REFTESTT, 0, 32, 0, GC_CASTFINAL, 0},   // final: no subtypes
        {IR_REFTESTT, 2, 0, 0, 0, 0},
        {IR_REFTESTTN, 2, 0, 0, 0, 1},
        {IR_REFTESTT, 1, 0, 0, 0, 0},
    };
    for (i32 k = 0; k < countof(cs); k++) {
        coregcreset(labels);
        x->gc.ext = GC_PAD + 32;
        u64 obj = GC_PAD + 32;
        *(u32 *)(top - obj) = cs[k].rec;
        u64 arg = cs[k].kind==0 ? obj : cs[k].kind==1 ? 0x2b : 0;
        b32 t   = cs[k].op != IR_REFTEST;
        c = coregcop(cs[k].op, t ? 3 : 2, 1);
        c[1].ri = {1, 0, (i32)cs[k].imm};
        if (t) {
            c[2].w = {cs[k].dfin, 0};
        }
        expect(corerun(0, arg, 0, 0) == SWASHM_OK);
        expect(core.stack[0] == cs[k].want);

        // REFCAST: the word, or CAST
        coregcreset(labels);
        x->gc.ext = obj;
        *(u32 *)(top - obj) = cs[k].rec;
        c = coregcop(cs[k].op==IR_REFTEST ? IR_REFCAST :
                     cs[k].op==IR_REFTESTT ? IR_REFCASTT : IR_REFCASTTN,
                     t ? 3 : 2, 1);
        c[1].ri = {1, 0, (i32)cs[k].imm};
        if (t) {
            c[2].w = {cs[k].dfin, 0};
        }
        i32 st = corerun(0, arg, 0, 0);
        if (cs[k].want) {
            expect(st==SWASHM_OK && core.stack[0]==arg);
        } else {
            expect(st==SWASHM_TRAP && x->trap==SWASHM_TRAP_CAST);
        }
    }
    coregcreset(labels);                        // a word past the cage
    c = coregcop(IR_REFTEST, 2, 1);
    c[1].ri = {1, 0, CK_STRUCT};
    expect(corerun(0, GC_PAD+64, 0, 0) == SWASHM_TRAP);
    expect(x->trap == SWASHM_TRAP_INTERNAL);

    // BRONCAST(F)(T): taken and fall edges with their costs
    for (i32 k = 0; k < 8; k++) {
        coregcreset(labels);
        x->gc.ext = GC_PAD + 32;
        *(u32 *)(top - GC_PAD - 32) = 32;
        i32 ops[] = {IR_BRONCAST, IR_BRONCASTF, IR_BRONCASTT, IR_BRONCASTFT};
        i32 op = ops[k>>1];
        b32 tf = op==IR_BRONCASTT || op==IR_BRONCASTFT;
        b32 fl = op==IR_BRONCASTF || op==IR_BRONCASTFT;
        corecode(3, 1, 12, 3, 0, 1);
        c = coreop(op, 4);
        c[1].r = {0, 0, (u16)(tf ? 0u : (u32)CK_STRUCT), 7};
        c[2].w = {0, 0};                        // T: type 0 (A), depth 0
        Cell *fall = coreret1(1);
        Cell *to   = coreret1(2);
        corebr(c+3, to, 20);
        (void)fall;
        u64 arg = k&1 ? 0x2b : GC_PAD+32;       // passes, or an i31
        expect(corerun(0, arg, 11, 22) == SWASHM_OK);
        b32 taken = (k&1) == fl;
        expect(core.stack[0] == (taken ? 22u : 11u));
        expect(x->fuel == 1000-1-(taken ? 20 : 7));
    }

    // The conversions: small words kept, large ones boxed and back
    u64 hw[] = {0, 6, 0xfffffffe, 0x123456786};
    for (i32 k = 0; k < countof(hw); k++) {
        coregcreset(labels);
        corecode(3, 1, 12, 3, 0, 1);
        c = coreop(IR_ANYCONVERT, 2);
        c[1].r = {1, 0, 0, 0};
        c = coreop(IR_EXTCONVERT, 2);
        c[1].r = {2, 1, 0, 0};
        coreret1(2);
        expect(corerun(0, hw[k], 0, 0) == SWASHM_OK);
        expect(core.stack[0] == hw[k]);
        expect(x->gc.ext == GC_PAD + (hw[k]>>32 ? GC_HEADER+8 : 0));
    }

    // Bulk: ARRAYFILL, then ARRAYCOPY overlapping; ranges trap ARRAY
    coregcreset(labels);
    w = GC_PAD + 8 + 8*8;
    x->gc.ext = w;
    *(u32 *)(top - w)     = 56;
    *(u32 *)(top - w + 4) = 8;
    corecode(3, 1, 12, 3, 0, 1);
    c = coreop(IR_ARRAYFILL, 3);
    c[1].r = {4, 0, 5, 6};                      // value, array, i, n
    c[2].w = {3, 0};
    c = coreop(IR_ARRAYCOPY, 3);
    c[1].r = {0, 7, 0, 5};                      // dst, d, src, s
    c[2].w = {3, 8};                            // n at slot 8
    coreret1(4);
    core.stack[4] = 0x77;
    core.stack[5] = 2;
    core.stack[6] = 3;
    core.stack[7] = 0;
    core.stack[8] = 4;
    expect(corerun(0, w, 0, 0) == SWASHM_OK);
    u64 *e = (u64 *)(top - w + 8);
    expect(e[0]==0x77 && e[1]==0x77 && e[2]==0x77 && e[3]==0);
    expect(e[4]==0x77 && e[5]==0 && e[6]==0 && e[7]==0);
    coregcreset(labels);
    x->gc.ext = w;
    *(u32 *)(top - w)     = 56;
    *(u32 *)(top - w + 4) = 8;
    c = coregcop(IR_ARRAYFILL, 3, 0);
    c[1].r = {1, 0, 1, 2};
    c[2].w = {3, 0};
    expect(corerun(0, w, 6, 3) == SWASHM_TRAP);
    expect(x->trap == SWASHM_TRAP_ARRAY);
    expect(corerun(0, 0, 0, 0) == SWASHM_TRAP);
    expect(x->trap == SWASHM_TRAP_NULLARRAY);

    // A forged length: a header claiming more elements than the object
    // holds passes the range, so the element-end checks alone keep the
    // bulk ops below the cage's top. Array F at word 16, its elements
    // from top-8, claims 100 i64s; H, honest, at w holds 8. Each op on 2
    // of F's elements traps INTERNAL before it charges its bytes or
    // writes: fuel 1000-1, as after STRUCTNEW8 above.
    for (i32 k = 0; k < 6; k++) {
        coregcreset(labels);
        w = GC_PAD + 8 + 8*8;
        x->gc.ext = w;
        *(u32 *)(top - w)      = 56;
        *(u32 *)(top - w + 4)  = 8;
        *(u32 *)(top - 16)     = 56;
        *(u32 *)(top - 16 + 4) = 100;
        *(u64 *)(top - 8)      = 0x5a5a5a5a5a5a5a5a;
        u32 tab0 = g->tab[0];
        DataSeg  ds = {};
        ElemSeg  es = {};
        ElemItem items[4] = {};
        u8       segbytes[32] = {};
        u8       dropped[1] = {};
        ds.mode  = SEG_PASSIVE;
        ds.bytes = swashm_Str{segbytes, countof(segbytes)};
        es.mode  = SEG_PASSIVE;
        es.type  = HT_FUNC;
        es.count = countof(items);
        es.items = items;
        core.mod.datas  = &ds;
        core.mod.ndatas = 1;
        core.mod.elems  = &es;
        core.mod.nelems = 1;
        core.inst.datadropped = dropped;
        core.inst.elemdropped = dropped;
        corecode(3, 1, 12, 3, 0, 1);
        core.stack[4] = 0x77;
        core.stack[5] = 0;                      // i, s
        core.stack[6] = 2;                      // n
        switch (k) {
        case 0: case 1:                         // ARRAYFILL(V)
            c = coreop(k ? IR_ARRAYFILLV : IR_ARRAYFILL, 3);
            c[1].r = {4, 0, 5, 6};
            c[2].w = {3, 0};
            break;
        case 2: case 3:                         // ARRAYCOPY: F dst, F src
            c = coreop(IR_ARRAYCOPY, 3);
            c[1].r = {(u16)(k==2 ? 0 : 1), 5, (u16)(k==2 ? 1 : 0), 5};
            c[2].w = {3, 6};
            break;
        case 4: case 5:                         // ARRAYINITDATA, ELEM
            c = coreop(k==4 ? IR_ARRAYINITDATA : IR_ARRAYINITELEM, 3);
            c[1].r = {0, 5, 5, 6};
            c[2].w = {3, 0};
            break;
        }
        coreret1(4);
        expect(corerun(0, 16, w, 0) == SWASHM_TRAP);
        expect(x->trap == SWASHM_TRAP_INTERNAL);
        expect(x->fuel == 1000-1);
        expect(*(u64 *)(top - 8) == 0x5a5a5a5a5a5a5a5a);
        expect(g->tab[0] == tab0);
        u64 *he = (u64 *)(top - w + 8);
        expect(he[0]==0 && he[1]==0);
        core.mod.datas  = 0;
        core.mod.ndatas = 0;
        core.mod.elems  = 0;
        core.mod.nelems = 0;
    }

    // array.get_s of i8 and i16: the slot's upper half zero (I12)
    for (i32 k = 0; k < 2; k++) {
        coregcreset(labels);
        w = GC_PAD + 16;
        x->gc.ext = w;
        *(u32 *)(top - w)     = 48;
        *(u32 *)(top - w + 4) = 4;
        if (k) {                                // fields in host order
            *(GcField16 *)(top - w + 8 + 2) = 0x8001;
        } else {
            *(top - w + 8 + 3) = 0x80;
        }
        c = coregcop(k ? IR_ARRAYGET16S : IR_ARRAYGET8S, 2, 2);
        c[1].r = {2, 0, 1, 0};
        expect(corerun(0, w, k ? 1 : 3, 0x1234) == SWASHM_OK);
        expect(core.stack[0] == (k ? 0xffff8001u : 0xffffff80u));
    }

    // A non-null array word outside the cage traps INTERNAL, not
    // NULLARRAY: past ext though below limit (GCHEAD, gcarraybad)
    for (i32 k = 0; k < 3; k++) {
        coregcreset(labels);
        i32 ops[] = {IR_ARRAYLEN, IR_ARRAYGET32, IR_ARRAYGET8S};
        c = coregcop(ops[k], 2, k ? 2 : 1);
        c[1].r = {(u16)(k ? 2 : 1), 0, 1, 0};
        expect(corerun(0, GC_PAD+64, 0, 0) == SWASHM_TRAP);
        expect(x->trap == SWASHM_TRAP_INTERNAL);
    }

    // extern.convert_any of a word past the cage traps INTERNAL
    coregcreset(labels);
    c = coregcop(IR_EXTCONVERT, 2, 1);
    c[1].r = {1, 0, 0, 0};
    expect(corerun(0, GC_PAD+64, 0, 0) == SWASHM_TRAP);
    expect(x->trap == SWASHM_TRAP_INTERNAL);

    // Concrete casts of words no object names, against A (type 0):
    // misaligned, with A's record where its header would be (GCHIT's
    // alignment term); past the cage (GCHIT's and gccast's cage checks);
    // internalized host words, small and large (gccast's host branch);
    // and A as B with a stale display slot past A's depth (gccast's
    // depth guard)
    struct { u64 w; u32 type; u32 dfin; i32 want; } ws[] = {
        {GC_PAD+32-GC_GRAIN/2, 0, 0, 0},  // at grain 4: a host word
        {GC_PAD+64,   0, 0, -1},
        {6,           0, 0, 0},
        {0x123456788, 0, 0, 0},
        {GC_PAD+32,   1, 1, 0},
    };
    for (i32 k = 0; k < countof(ws); k++) {
        for (i32 j = 0; j < 3; j++) {
            coregcreset(labels);
            x->gc.ext = GC_PAD + 32;
            *(u32 *)(top - GC_PAD - 32)     = 16;
            *(u32 *)(top - GC_PAD - 32 + 4) = 16;   // the misaligned's
            g->tab[16 + GT_DISPLAY + 1] = 32;       // stale, past depth 0
            if (j < 2) {
                c = coregcop(j ? IR_REFCASTT : IR_REFTESTT, 3, 1);
                c[1].ri = {1, 0, (i32)ws[k].type};
                c[2].w  = {ws[k].dfin, 0};
                i32 st = corerun(0, ws[k].w, 0, 0);
                if (ws[k].want < 0) {
                    expect(st==SWASHM_TRAP && x->trap==SWASHM_TRAP_INTERNAL);
                } else if (j == 0) {
                    expect(st==SWASHM_OK && core.stack[0]==0);
                } else {
                    expect(st==SWASHM_TRAP && x->trap==SWASHM_TRAP_CAST);
                }
                continue;
            }
            corecode(3, 1, 12, 3, 0, 1);            // BRONCASTT: falls
            c = coreop(IR_BRONCASTT, 4);
            c[1].r = {0, 0, 0, 7};
            c[2].w = {ws[k].type, ws[k].dfin};
            coreret1(1);
            Cell *to = coreret1(2);
            corebr(c+3, to, 20);
            i32 st = corerun(0, ws[k].w, 11, 22);
            if (ws[k].want < 0) {
                expect(st==SWASHM_TRAP && x->trap==SWASHM_TRAP_INTERNAL);
            } else {
                expect(st==SWASHM_OK && core.stack[0]==11);
            }
        }
    }
    (void)g;
}

static void unit_core()
{
    // run() starts where interp.cpp aligns it, which x86-64 GCC's
    // handler placement depends on (256 bytes there, M9 fix refx w1)
    expect(!((uptr)run & (RUNALIGN - 1)));
    #if !defined(__clang__) && defined(__x86_64__)
    expect(RUNALIGN == 256);
    #endif

    void *const *labels = 0;
    run(0, &labels);

    // Optimized AArch64 GCC builds start the handlers on 32-byte
    // boundaries (CMakeLists.txt's SWASHM_BASEFLAGS), on which the M4's
    // vm kernel depends (M9 fix refx w3). Without the flags about one in
    // eight lands there; a few cold ones may stay off.
    #if defined(__aarch64__) && !defined(__clang__) && \
        defined(__OPTIMIZE__) && !defined(SWASHM_CHECKED)
    {
        i32 aligned = 0;
        for (i32 i = 0; i < IR_COUNT; i++) {
            aligned += !((uptr)labels[i] & 31);
        }
        expect(aligned >= IR_COUNT - IR_COUNT/10);
    }
    #endif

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
    unit_corescribble();
    unit_coreleft();
    unit_corememx(labels);
    unit_coretable64(labels);
    unit_coreref(labels);
    unit_coreintwait();
    unit_coregc(labels);
}
