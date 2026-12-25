// unit_exn.inc: unit tests for exceptions (3.0): throw and catch without
// region growth, generation retirement, collection roots (§9.3)
//
// Included by unit.cpp, which provides expect and has included the whole
// unity build. Owner: M10 exnheap.
//
// The exception heap and unwind are tested below the validator and the
// API: a real store and exec (swashm_newstore, swashm_newexec), and
// around them a hand-built instance whose functions are hand-linked IR,
// with their catch tables, clauses and reference maps written out, so
// the tests need neither try_table's translation nor the M10 API. Calls
// go through invoke, as swashm_call does.
//
// This is free and unencumbered software released into the public domain.

enum {
    EU_T0,              // () -> ()
    EU_TIJ,             // (i32 i64) -> ()
    EU_TII,             // (i32) -> (i32)
    EU_TX,              // (exnref) -> ()
    EU_TJJJ,            // (i64 i64 i64) -> ()
    EU_NTYPES
};

enum {
    EU_TAG0,            // EU_T0
    EU_TAGIJ,           // EU_TIJ
    EU_TAGB,            // EU_T0 again, another identity
    EU_TAGX,            // EU_TX: an exnref in its payload
    EU_NTAGS
};

struct ExnUnit {
    swashm_Store    *s;
    swashm_Exec     *x;
    void *const     *labels;
    swashm_Module    mod;
    swashm_Instance  inst;
    Code             codes[20];
    i32              ncodes;
    swashm_Func      funcs[24];
    swashm_Func     *fptrs[24];
    i32              nfuncs;
    Cell             ir[512];
    i32              len;
    Catch            catches[32];
    i32              ncatches;
    Clause           clauses[32];
    i32              nclauses;
    CanonType        types[EU_NTYPES];
    CanonType       *tptrs[EU_NTYPES];
    u64              tvals[EU_NTYPES][4];
    swashm_Type      tsigs[EU_NTYPES][4];
    swashm_Tag       tags[EU_NTAGS];
    swashm_Tag      *tagptrs[EU_NTAGS];
    swashm_Global    global;
    swashm_Global   *gptrs[1];
    swashm_Table     table;
    swashm_Table    *tabptrs[1];
    u64              elems[16];
    RefSpan          reflocals[4];
    RefNode          refnodes[4];
    RefMap           refmaps[4];

    // the host function's
    i32              mode;
    u64              word;
    u64              seen[4];       // after its collection: words alive
    swashm_TestExn   collected;
    i32              nested;
    i64              intwait;       // the exec's after it
};
static ExnUnit eu;

static void eutype(i32 i, i32 np, i32 nr, u64 *vals)
{
    CanonType *t = eu.types + i;
    t->magic    = M_TYPE;
    t->id       = (u32)i;
    t->kind     = DT_FUNC;
    t->nparams  = np;
    t->nresults = nr;
    t->vals     = eu.tvals[i];
    t->cvs      = t->vals;
    t->sig      = eu.tsigs[i];
    t->store    = eu.s;
    t->supers   = eu.tptrs + i;
    for (i32 k = 0; k < np+nr; k++) {
        t->vals[k] = vals[k];
        t->sig[k]  = cvpublic(vals[k]);
        i32 w = vals[k]==VT_V128 ? 2 : 1;
        if (k < np) {
            t->pslots += w;
        } else {
            t->rslots += w;
        }
    }
    eu.tptrs[i] = t;
    canontraced(eu.s, t);
}

// A fresh store and exec, and around them an instance with no functions
// yet, the types and tags above, and one traced global and table, which
// are registered as roots.
static void eureset()
{
    eu = ExnUnit{};
    run(0, &eu.labels);
    swashm_Arena      region = storeregion(1<<20);
    swashm_ExecConfig xc     = {};
    xc.stack  = 64<<10;
    xc.frames = 64;
    eu.s = swashm_newstore(&region, 0);
    eu.x = eu.s ? swashm_newexec(eu.s, &xc) : 0;
    if (!eu.x) {
        __builtin_trap();
    }

    u64 v0[]   = {0};
    u64 vij[]  = {VT_I32, VT_I64};
    u64 vii[]  = {VT_I32, VT_I32};
    u64 vx[]   = {VT_EXNREF};
    u64 vjjj[] = {VT_I64, VT_I64, VT_I64};
    eutype(EU_T0,   0, 0, v0);
    eutype(EU_TIJ,  2, 0, vij);
    eutype(EU_TII,  1, 1, vii);
    eutype(EU_TX,   1, 0, vx);
    eutype(EU_TJJJ, 3, 0, vjjj);
    i32 tagtypes[EU_NTAGS] = {EU_T0, EU_TIJ, EU_T0, EU_TX};
    for (i32 i = 0; i < EU_NTAGS; i++) {
        eu.tags[i].magic = M_TAG;
        eu.tags[i].type  = eu.types + tagtypes[i];
        eu.tags[i].store = eu.s;
        eu.tagptrs[i]    = eu.tags + i;
    }

    eu.global.magic = M_GLOBAL;
    eu.global.type  = VT_EXNREF;
    eu.global.mut   = 1;
    eu.global.store = eu.s;
    eu.gptrs[0]     = &eu.global;
    eu.table.magic  = M_TABLE;
    eu.table.elems  = eu.elems;
    eu.table.size   = countof(eu.elems);
    eu.table.cap    = countof(eu.elems);
    eu.table.max    = countof(eu.elems);
    eu.table.type   = VT_EXNREF;
    eu.table.flags  = (u32)RF_EXN << TABLE_FAMSHIFT;
    eu.table.store  = eu.s;
    eu.tabptrs[0]   = &eu.table;
    expect(exnroot(eu.s, &eu.global, 0));
    expect(exnroot(eu.s, 0, &eu.table));

    eu.mod.magic     = M_MODULE;
    eu.mod.codes     = eu.codes;
    eu.inst.magic    = M_INSTANCE;
    eu.inst.state    = SWASHM_READY;
    eu.inst.module   = &eu.mod;
    eu.inst.store    = eu.s;
    eu.inst.types    = eu.tptrs;
    eu.inst.funcs    = eu.fptrs;
    eu.inst.tables   = eu.tabptrs;
    eu.inst.mem0     = &eu.s->empty;
    eu.inst.globals  = eu.gptrs;
    eu.inst.tags     = eu.tagptrs;
}

// A new Wasm function of type t, its code starting at the IR's end.
// Returns its index.
static i32 eufunc(i32 t, i32 frameslots, u32 cost)
{
    Code      *c  = eu.codes + eu.ncodes++;
    CanonType *ct = eu.types + t;
    c->ir         = eu.ir + eu.len;
    c->pslots     = (u16)ct->pslots;
    c->rslots     = (u16)ct->rslots;
    c->frameslots = (u16)frameslots;
    c->zfrom      = (u16)ct->pslots;
    c->cost       = cost;
    c->typeidx    = (u32)t;
    c->funcidx    = (u32)eu.nfuncs;
    eu.mod.nfuncs = eu.ncodes;
    swashm_Func *f = eu.funcs + eu.nfuncs;
    f->magic = M_FUNC;
    f->type  = ct;
    f->store = eu.s;
    f->inst  = &eu.inst;
    f->code  = c;
    eu.fptrs[eu.nfuncs] = f;
    return eu.nfuncs++;
}

static i32 euhostfunc(swashm_HostFunc fn)
{
    swashm_Func *f = eu.funcs + eu.nfuncs;
    f->magic = M_FUNC;
    f->host  = 1;
    f->type  = eu.types + EU_T0;
    f->store = eu.s;
    f->fn    = fn;
    eu.fptrs[eu.nfuncs] = f;
    return eu.nfuncs++;
}

static Code *eucode(i32 f)
{
    return eu.funcs[f].code;
}

// Append an instruction of n cells to the latest code, linked.
static Cell *euop(i32 op, i32 n)
{
    Cell *c = eu.ir + eu.len;
    eu.len += n;
    c[0].h = eu.labels[op];
    Code *code = eu.codes + eu.ncodes - 1;
    code->len = (i32)(eu.ir + eu.len - code->ir);
    return c;
}

// A try_table entry for c, whose entries and clauses must be added
// together, then its clauses in order.
static void eucatch(Code *c, i32 start, i32 end, i32 parent)
{
    if (!c->ncatches) {
        c->catches = eu.catches + eu.ncatches;
        c->clauses = eu.clauses + eu.nclauses;
    }
    Catch *k = c->catches + c->ncatches++;
    eu.ncatches++;
    k->start  = start;
    k->end    = end;
    k->parent = parent;
    k->clause = c->nclauses;
}

static void euclause(Code *c, u8 kind, u32 tag, i32 disp, i32 x, i32 cost)
{
    Clause *cl = c->clauses + c->nclauses++;
    eu.nclauses++;
    c->catches[c->ncatches-1].nclauses++;
    cl->kind        = kind;
    cl->tag         = tag;
    cl->br.br.disp  = disp;
    cl->br.br.x     = (u16)x;
    cl->br.br.cost  = (u16)cost;
}

// Call f with up to 3 argument slots, as swashm_call does.
static i32 eucall(i32 f, u64 a = 0, u64 b = 0, u64 c = 0)
{
    swashm_Exec *x    = eu.x;
    u64         *base = x->r.top;
    base[0] = a;
    base[1] = b;
    base[2] = c;
    return invoke(x, eu.fptrs[f], base);
}

static Exn *euget(u64 w)
{
    return exnget(&eu.s->exns, w);
}

// Make garbage objects until one takes slot i, and return its handle,
// or 0 after as many as there are slots.
static u64 euslot(u32 i)
{
    for (i32 n = 0; n <= eu.s->exns.nslots; n++) {
        u64 w = exnnew(eu.s, eu.tags+EU_TAG0, 0);
        if ((u32)w>>2 == i) {
            return w;
        }
    }
    return 0;
}

// The cells of the blocks in use, which a collection goes through.
static i64 eucells()
{
    ExnHeap *h = &eu.s->exns;
    i64      n = 0;
    for (i32 b = 0; b < h->nblocks; b++) {
        n += h->class_[b] ? EXN_BLOCK/exnclasses[h->class_[b]-1] : 0;
    }
    return n;
}

static i32 euhost(swashm_Call *call)
{
    swashm_Exec *x = call->exec;
    switch (eu.mode) {
    case 1:                             // throw eu.word, live or not
        x->exn     = eu.word;
        x->exnpend = 1;
        return SWASHM_EXCEPTION;
    case 2:                             // collect: which words survive?
        eu.collected = swashm_testcollect(eu.s);
        for (i32 i = 0; i < 4; i++) {
            eu.seen[i] = euget(eu.seen[i]) ? eu.seen[i] : 0;
        }
        return SWASHM_OK;
    case 3:                             // collect in a nested activation
        eu.mode = 2;
        eu.nested = invoke(x, eu.fptrs[eu.nested], x->r.top);
        return eu.nested;
    case 4:                             // throw with an interrupt pending
        swashm_interrupt(x);
        x->exn     = eu.word;
        x->exnpend = 1;
        return SWASHM_EXCEPTION;
    case 6:                             // raise an interrupt, return
        swashm_interrupt(x);
        return SWASHM_OK;
    case 9:                             // a nested call, swallowed, of
        eu.mode    = 7;                 //   one that calls this again
        eu.nested  = invoke(x, eu.fptrs[eu.nested], x->r.top);
        eu.intwait = x->intwait;
        return SWASHM_OK;
    case 10:                            // the same, but yields, once
        if (call->resumed) {
            eu.nested = SWASHM_OK;
            return SWASHM_OK;
        }
        eu.mode   = 7;
        eu.nested = invoke(x, eu.fptrs[eu.nested], x->r.top);
        eu.mode   = 10;
        return SWASHM_YIELDED;
    case 8:                             // a nested call, swallowed
        eu.nested = invoke(x, eu.fptrs[eu.nested], x->r.top);
        return SWASHM_OK;
    case 7:                             // a new exception, interrupt
        swashm_interrupt(x);            //   pending
        // fallthrough
    case 5: {                           // throw a new exception
        u64 w = swashm_newexn(eu.s, eu.tags+EU_TAG0, 0, 0);
        return w ? swashm_throw(call, w) : SWASHM_TRAP;
    }
    }
    return SWASHM_OK;
}


// What comes once in a store for more steps than it pays for, which
// SWASHM_STEPBASE allows any call (§9.5). The first exception of each
// class takes a block, clears it and fills it with free cells. At the
// least it pays for its throw, its search and its bytes / 32, here the
// class's smallest, and not for its values, which a host function may
// have left on the stack.
static constexpr i64 euonce()
{
    i64 r = 0;
    for (i32 k = 0; k < EXN_NCLASS; k++) {
        i64 size  = k ? exnclasses[k-1] + 8 : EXN_HEADER;
        i64 steps = EXN_BLOCK/32 + EXN_BLOCK/exnclasses[k];
        i64 paid  = SWASHM_STEPFUEL * (1 + 1 + size/EXN_BYTEFUEL);
        r += steps>paid ? steps-paid : 0;
    }
    return r;
}
static_assert(euonce() == 5950);
// The first box clears the cage's pad, if no module has a GC type
static_assert(euonce() + GC_PAD/32 <= SWASHM_STEPBASE);

// The heap alone: handles, generations, roots and the threshold
static void unit_exnheap()
{
    eureset();
    swashm_Store *s = eu.s;
    ExnHeap      *h = &s->exns;

    expect(exnclass(16)==0 && exnclass(17)==1 && exnclass(32)==1);
    expect(exnclass(EXN_HEADER + 16*SWASHM_MAXPARAMS) == EXN_NCLASS-1);
    expect(exnclass(EXN_BLOCK+1) == -1);

    // Forged words: null, other encodings, an index past the table
    expect(!euget(0) && !euget(4) && !euget(2) && !euget(exnhandle(0, 0)));

    // A new object: its handle, tag and payload; class 32 bytes
    u64 pay[2] = {7, 0x123456789};
    byte *before = s->region.beg;
    u64 a = exnnew(s, eu.tags+EU_TAGIJ, pay);
    Exn *o = euget(a);
    expect(a==exnhandle(0, 0) && o && o->tag==eu.tags+EU_TAGIJ);
    expect(o && o->nslots==2 && exnpayload(o)[0]==7);
    expect(o && exnpayload(o)[1]==0x123456789);
    expect(h->allocated==32 && h->nblocks==1 && h->nslots==1);
    expect(s->region.beg > before);
    expect(!euget(a ^ (u64)1<<32) && !euget(a+4));  // other gen, index

    // Unreachable: collected, the handle stale, the slot reused under a
    // new generation, the cell reused
    swashm_TestExn r = swashm_testcollect(s);
    expect(r.live==0 && r.livebytes==0 && r.collections==1 && r.blocks==1);
    expect(!euget(a) && h->allocated==0 && h->threshold==EXN_MINTHRESH);
    expect(h->nempty == 1);             // its block emptied

    // Room made for a class, as for a throw that then stops for fuel,
    // keeps the block from no other class: one serves whichever comes
    for (i32 k = 0; k < EXN_NCLASS; k++) {
        expect(exnroom(s, k));
    }
    expect(h->nempty==1 && h->nblocks==1);
    before = s->region.beg;
    u64 b = exnnew(s, eu.tags+EU_TAG0, 0);
    expect(b==exnhandle(1, 0) && euget(b) && !euget(a));
    expect(s->region.beg==before && h->nblocks==1 && h->allocated==16);

    // Collection work, exactly: one exec's exn, one global, one table
    // and its 16 elements; one slot and one 1,024-cell block swept
    r = swashm_testcollect(s);
    expect(r.work == 1 + 1 + 1+16 + 1 + 1024);
    expect(h->threshold == EXN_MINTHRESH);

    // Payload work counts every value, traced or not: two of (i32 i64),
    // one of (exnref); two slots and one block of 512 32-byte cells swept
    u64 pu = exnnew(s, eu.tags+EU_TAGIJ, pay);
    u64 px = exnnew(s, eu.tags+EU_TAGX, &pu);
    expect(pu && px && h->nslots==2 && h->nblocks==1);
    eu.global.val[0] = px;
    r = swashm_testcollect(s);
    expect(r.live == 2);
    expect(r.work == 1 + 1 + 1+16 + 3 + 2 + 512);
    eu.global.val[0] = 0;
    swashm_testcollect(s);

    // A call that stops for fuel before its first frame: its traced
    // parameters are work, and the others free (§9.5)
    i32 stopped[2] = {eufunc(EU_TIJ, 4, 1), eufunc(EU_TX, 4, 1)};
    i64 idle = swashm_testcollect(s).work;
    for (i32 k = 0; k < 2; k++) {
        eu.x->fuel = 0;
        expect(eucall(stopped[k]) == SWASHM_OUTOFFUEL);
        expect(eu.x->state==EXEC_SUSPENDED && eu.x->r.ip==eu.x->stub);
        expect(swashm_testcollect(s).work == idle+k);
        swashm_abandon(eu.x);
    }

    // Roots: pins, the traced global, the table, x->exn with what it
    // displaced, and objects reachable through a traced payload; garbage
    // words harmless. The displaced are work, but no root words: as such
    // they would raise the threshold
    static Activation acts[9000];
    static_assert(countof(acts)*EXN_ROOTWORDS > EXN_MINTHRESH);
    Activation *own = eu.x->acts;
    u64 c = exnnew(s, eu.tags+EU_TAG0, 0);
    u64 d = exnnew(s, eu.tags+EU_TAG0, 0);
    u64 e = exnnew(s, eu.tags+EU_TAG0, 0);
    u64 f = exnnew(s, eu.tags+EU_TAG0, 0);
    u64 g = exnnew(s, eu.tags+EU_TAGX, &f);   // holds f
    u64 kept0 = exnnew(s, eu.tags+EU_TAG0, 0);
    u64 kept1 = exnnew(s, eu.tags+EU_TAG0, 0);
    expect(c && d && e && f && g && kept0 && kept1);
    expect(exnpin(s, c));
    eu.global.val[0] = d;
    eu.elems[3]      = e;
    eu.elems[4]      = 0xdeadbeef00000003;    // forged
    eu.elems[5]      = d ^ (u64)1<<32;        // stale
    eu.x->exn        = g;
    eu.x->acts       = acts;
    eu.x->nkept      = 9000;
    acts[0].kept     = kept0;
    acts[8999].kept  = kept1;
    r = swashm_testcollect(s);
    expect(r.live==7 && r.livebytes==6*16+32);
    expect(r.work == 1+9000 + 1 + 1+16 + 1 + 1 + h->nslots + 1024 + 512);
    expect(h->threshold == EXN_MINTHRESH);
    expect(euget(c) && euget(d) && euget(e) && euget(f) && euget(g));
    expect(euget(kept0) && euget(kept1) && !euget(b));
    h->npins         = 0;
    eu.global.val[0] = 0;
    eu.elems[3]      = 0;
    eu.x->exn        = 0;
    r = swashm_testcollect(s);
    expect(r.live==0 && !euget(c) && !euget(d) && !euget(e) && !euget(f));
    expect(!euget(g) && !euget(kept0) && !euget(kept1));
    eu.x->acts       = own;
    eu.x->nkept      = 0;

    // A slot's last generation is retired: never reused, its last
    // handle stale
    eu.elems[4] = eu.elems[5] = 0;
    u64 k = exnnew(s, eu.tags+EU_TAG0, 0);
    u32 i = (u32)k >> 2;
    swashm_testcollect(s);
    h->slots[i].gen = 0xfffffffe;           // as after 2^32 - 2 frees
    u64 k2 = euslot(i);
    expect(k2 == exnhandle(0xfffffffe, (i32)i));
    swashm_testcollect(s);
    u64 k3 = euslot(i);
    expect(k3 == exnhandle(0xffffffff, (i32)i) && euget(k3));
    swashm_testcollect(s);
    expect(!euget(k3) && h->slots[i].gen==0xffffffff && !h->slots[i].obj);
    for (i32 n = 0, m = 2*h->nslots; n < m; n++) {
        u64 w = exnnew(s, eu.tags+EU_TAG0, 0);
        expect(w && (u32)w>>2!=i);
        expect(exnpin(s, w));               // keep them, so slots run out
    }
    h->npins = 0;
    swashm_testcollect(s);

    // The threshold: at least 8 per root word, and the live bytes
    eu.table.elems = 0;
    static u64 big[20000];
    eu.table.elems = big;
    eu.table.size  = countof(big);
    r = swashm_testcollect(s);
    expect(h->threshold == 8*(1 + 1 + countof(big)));
    eu.table.elems = eu.elems;
    eu.table.size  = countof(eu.elems);
    for (i32 n = 0; n < 10; n++) {
        static u64       pay2[SWASHM_MAXPARAMS*2];
        static CanonType wide;
        static u64       widevals[SWASHM_MAXPARAMS];
        static swashm_Tag widetag;
        wide = eu.types[EU_T0];
        wide.vals    = widevals;
        wide.cvs     = widevals;
        wide.nparams = SWASHM_MAXPARAMS;
        wide.pslots  = 2*SWASHM_MAXPARAMS;
        for (i32 j = 0; j < SWASHM_MAXPARAMS; j++) {
            widevals[j] = VT_V128;
        }
        widetag      = eu.tags[EU_TAG0];
        widetag.type = &wide;
        u64 w = exnnew(s, &widetag, pay2);  // the largest: one block each
        expect(w && exnpin(s, w));
    }
    r = swashm_testcollect(s);
    expect(r.live==10 && r.livebytes==10*EXN_BLOCK);
    expect(h->threshold == 10*EXN_BLOCK);
    h->npins = 0;
    swashm_testcollect(s);

    // exnrootbytes covers what exnroot takes
    static swashm_Global gs[40];
    before = s->region.beg;
    iz need = exnrootbytes(s, countof(gs), 1);
    for (i32 n = 0; n < countof(gs); n++) {
        expect(exnroot(s, gs+n, 0));
    }
    expect(exnroot(s, 0, &eu.table));
    expect(s->region.beg-before <= need && need > 0);
    expect(exnrootbytes(s, 0, 0) == 0);

    // A full region: exnnew, exnpin and exnroot fail, changing nothing
    byte *end = s->region.end;
    s->region.end = s->region.beg;
    i32 n = 0;
    for (; n<1<<20 && exnnew(s, eu.tags+EU_TAG0, 0); n++) {}
    expect(n < 1<<20);                  // the slots run out
    expect(!exnnew(s, eu.tags+EU_TAG0, 0));
    i32 npins    = h->npins;
    i32 nglobals = h->nglobals;
    h->npins = h->cappins;
    expect(!exnpin(s, 3) && h->npins==h->cappins);
    h->nglobals = h->capglobals;
    expect(!exnroot(s, gs, 0) && h->nglobals==h->capglobals);
    h->npins      = npins;
    h->nglobals   = nglobals;
    s->region.end = end;
}

// catchat on random nests, empty ranges and all: the entry covering the
// cell that opened last, and, for what the search pays, how many closed
// ones it stepped over, from the last to open before the cell outward
static void unit_exncatchat()
{
    u32 rng = 1;
    for (i32 round = 0; round < 1000; round++) {
        Catch k[24]   = {};
        i32   deep[24];                 // how many are around each
        Code  c       = {};
        i32   cell    = 0;
        i32   top     = -1;             // the innermost open one
        c.catches = k;
        while (c.ncatches<countof(k) || top>=0) {
            rng = rng*0x41c64e6d + 12345;
            switch (rng>>16 & 3) {
            case 0:
                if (c.ncatches < countof(k)) {
                    i32 i = c.ncatches++;
                    deep[i]     = top<0 ? 0 : deep[top]+1;
                    k[i].start  = cell;
                    k[i].parent = top;
                    top = i;
                }
                break;
            case 1:
                if (top >= 0) {
                    k[top].end = cell;
                    top = k[top].parent;
                }
                break;
            default:
                cell++;
            }
        }
        for (i32 at = 0; at <= cell; at++) {
            i32 last = -1;
            i32 want = -1;
            for (i32 i = 0; i < c.ncatches; i++) {
                last = k[i].start<=at ? i : last;
                want = k[i].start<=at && at<k[i].end ? i : want;
            }
            i64    passed = 100;        // added to, not set
            Catch *got    = catchat(&c, at, &passed);
            expect(got == (want<0 ? 0 : k+want));
            expect(passed-100 == (last<0 ? 0 : deep[last]+1) -
                                 (want<0 ? 0 : deep[want]+1));
        }
    }
}

// Throw and catch through hand-built IR: payloads, clause kinds, nested
// entries, frames passed, fuel, host throws, roots in frames
static void unit_exnthrow()
{
    eureset();
    swashm_Store *s = eu.s;
    swashm_Exec  *x = eu.x;
    ExnHeap      *h = &s->exns;
    i32 host = euhostfunc(euhost);

    // A: a catch in the throwing frame, behind a clause of another tag:
    // the payload lands at the label, and nothing is allocated
    i32 fa = eufunc(EU_TII, 8, 3);
    Cell *ip = euop(IR_CONST32, 2);  ip[1].ri.d = 2;  ip[1].ri.i = 42;
    ip = euop(IR_CONST32, 2);        ip[1].ri.d = 3;  ip[1].ri.i = 99;
    ip = euop(IR_THROW, 2);          ip[1].ri.d = 2;  ip[1].ri.i = EU_TAGIJ;
    ip = euop(IR_TRAP, 2);           ip[1].w.lo = SWASHM_TRAP_UNREACHABLE;
    ip = euop(IR_I32ADD, 2);         ip[1].r = {0, 4, 5, 0};  // cell 8
    euop(IR_RETP, 1);
    eucatch(eucode(fa), 4, 6, -1);
    euclause(eucode(fa), CL_CATCH, EU_TAGB, 6, 0, 9);
    euclause(eucode(fa), CL_CATCH, EU_TAGIJ, 8, 4, 2);

    byte *before = s->region.beg;
    x->fuel = 1000;
    expect(eucall(fa) == SWASHM_OK);
    expect(x->stack[0] == 141);
    expect(x->fuel == 1000 - (3 + 2 + 2));  // entry, 2 clauses, landing
    expect(h->allocated==0 && h->nblocks==0 && h->nslots==0);
    expect(s->region.beg == before);

    // Out of fuel at the throw: only the search is paid, need is the
    // landing's charge, and the resume pays the rest of the same total
    // and lands
    x->fuel = 3 + 3;
    x->stack[4] = 0xdeadbeef;
    expect(eucall(fa) == SWASHM_OUTOFFUEL);
    expect(x->state==EXEC_SUSPENDED && x->need==2 && x->fuel==1);
    expect(x->r.ip==eucode(fa)->ir+4 && x->stack[4]==0xdeadbeef);
    x->fuel += 10;
    swashm_Result rr = swashm_resume(x);
    expect(rr.status==SWASHM_OK && x->fuel==9 && x->stack[0]==141);

    // The stop keeps the search, which the resume reuses: a failed
    // attempt doesn't walk the frames again (HT5). Seen here by changing
    // the first clause to match while suspended, which only a new search
    // would see; an abandoned stop drops the kept search
    x->fuel = 3 + 3;
    expect(eucall(fa) == SWASHM_OUTOFFUEL);
    expect(x->landip==eucode(fa)->ir+4 && x->landing.done);
    expect(x->landing.work == 0);       // paid
    eucode(fa)->clauses[0].tag = EU_TAGIJ;
    expect(swashm_resume(x).status == SWASHM_OUTOFFUEL);  // kept again
    expect(x->need==2 && x->landip==eucode(fa)->ir+4);
    x->fuel += 10;
    rr = swashm_resume(x);
    expect(rr.status==SWASHM_OK && x->fuel==9 && x->stack[0]==141);
    expect(!x->landip);
    x->fuel = 3 + 3;
    expect(eucall(fa)==SWASHM_OUTOFFUEL && x->landip);
    swashm_abandon(x);
    expect(!x->landip);
    x->fuel = 1000;
    expect(eucall(fa)==SWASHM_TRAP && x->trap==SWASHM_TRAP_UNREACHABLE);
    eucode(fa)->clauses[0].tag = EU_TAGB;

    // A stop in the middle of a search keeps its place: the resume goes
    // on with the next frame, here the first caller, and searches the
    // ones before it no more. So a clause changed to match while the call
    // is suspended is found in a frame ahead, and not in one behind,
    // where the throw goes on to the caller's catch_all
    i32 fj = eufunc(EU_T0, 4, 1);
    ip = euop(IR_THROW, 2);          ip[1].ri.d = 0;  ip[1].ri.i = EU_TAG0;
    ip = euop(IR_TRAP, 2);           ip[1].w.lo = SWASHM_TRAP_UNREACHABLE;
    eucatch(eucode(fj), 0, 2, -1);
    euclause(eucode(fj), CL_CATCH, EU_TAGB, 2, 0, 0);
    i32 fk = eufunc(EU_T0, 4, 1);
    ip = euop(IR_CALL, 3);           ip[1].r.d = 0;   ip[2].p = eucode(fj);
    ip = euop(IR_TRAP, 2);           ip[1].w.lo = SWASHM_TRAP_UNREACHABLE;
    euop(IR_RETP, 1);                // cell 5
    eucatch(eucode(fk), 0, 3, -1);
    euclause(eucode(fk), CL_CATCH, EU_TAGB, 5, 0, 3);
    euclause(eucode(fk), CL_CATCHALL, 0, 5, 0, 1);
    for (i32 behind = 0; behind < 2; behind++) {
        x->fuel = 2 + 1;                // the entries, one unit of fj's 2
        expect(eucall(fk) == SWASHM_OUTOFFUEL);
        expect(x->state==EXEC_SUSPENDED && x->need==1 && x->fuel==0);
        expect(x->landip==eucode(fj)->ir && !x->landing.done);
        expect(x->landing.work==1 && x->landing.ip==eucode(fk)->ir+3);
        eucode(behind ? fj : fk)->clauses[0].tag = EU_TAG0;
        x->fuel = 10;
        expect(swashm_resume(x).status==SWASHM_OK && !x->landip);
        // the unit owed, then fk's clauses, one or both, and a landing
        expect(x->fuel == 10-1 - (behind ? 2+1 : 1+3));
        eucode(behind ? fj : fk)->clauses[0].tag = EU_TAGB;
    }

    // Debt is paid by the next throw, with the rest of its charge
    x->fuel = 1000;
    x->debt = 5;
    expect(eucall(fa) == SWASHM_OK);
    expect(x->fuel==1000-7-5 && x->debt==0);

    // C throws past its own clause to B's nested entries: the inner one
    // is tested first, then its parent's catch_ref, which needs an
    // object. B's frame is restored, and it returns normally.
    i32 fc = eufunc(EU_TII, 8, 2);
    ip = euop(IR_CONST32, 2);        ip[1].ri.d = 2;  ip[1].ri.i = 42;
    ip = euop(IR_CONST32, 2);        ip[1].ri.d = 3;  ip[1].ri.i = 99;
    ip = euop(IR_THROW, 2);          ip[1].ri.d = 2;  ip[1].ri.i = EU_TAGIJ;
    ip = euop(IR_TRAP, 2);           ip[1].w.lo = SWASHM_TRAP_UNREACHABLE;
    eucatch(eucode(fc), 0, 8, -1);
    euclause(eucode(fc), CL_CATCH, EU_TAGB, 6, 0, 0);
    i32 fb = eufunc(EU_TII, 8, 1);
    ip = euop(IR_CALL, 3);           ip[1].r.d = 2;   ip[2].p = eucode(fc);
    ip = euop(IR_TRAP, 2);           ip[1].w.lo = SWASHM_TRAP_UNREACHABLE;
    ip = euop(IR_RET1, 2);           ip[1].r.a = 4;   // cell 5
    eucatch(eucode(fb), 0, 3, -1);
    euclause(eucode(fb), CL_CATCHREF, EU_TAGIJ, 5, 4, 1);
    eucatch(eucode(fb), 0, 3, 0);
    euclause(eucode(fb), CL_CATCH, EU_TAGB, 3, 0, 0);

    x->fuel = 1000;
    expect(eucall(fb) == SWASHM_OK);
    expect(x->stack[0]==42 && x->stack[5]==99);
    Exn *o = euget(x->stack[6]);
    expect(o && o->tag==eu.tags+EU_TAGIJ && o->nslots==2);
    expect(o && exnpayload(o)[0]==42 && exnpayload(o)[1]==99);
    // entries 1 + 2, a frame passed, 3 clauses, the landing, 32 B / 32
    expect(x->fuel == 1000 - (1 + 2 + 1 + 3 + 1 + 1));
    expect(h->allocated == 32);
    expect(x->state==EXEC_IDLE && x->r.rec==x->recs && x->exn==0);

    // catch_all lands nothing; catch_all_ref the handle alone
    eucode(fb)->clauses[0].kind = CL_CATCHALL;
    x->fuel = 1000;
    expect(eucall(fb) == SWASHM_OK);
    expect(x->fuel==1000-(1+2+1+3+1) && h->allocated==32);
    eucode(fb)->clauses[0].kind = CL_CATCHALLREF;
    expect(eucall(fb) == SWASHM_OK);
    o = euget(x->stack[0]);
    expect(o && o->tag==eu.tags+EU_TAGIJ && h->allocated==64);
    eucode(fb)->clauses[0].kind = CL_CATCHREF;

    // Uncaught: EXCEPTION with the object in x->exn, every frame passed
    x->fuel = 1000;
    expect(eucall(fc) == SWASHM_EXCEPTION);
    o = euget(x->exn);
    expect(o && o->tag==eu.tags+EU_TAGIJ && exnpayload(o)[1]==99);
    expect(x->fuel == 1000 - (2 + 1 + 1 + 1));
    expect(x->state==EXEC_IDLE && x->r.rec==x->recs);
    u64 thrown = x->exn;
    x->exn = 0;

    // throw_ref: null traps NULLEXN, a stale or forged word INTERNAL,
    // and a live one keeps its identity, allocating nothing
    i32 fd = eufunc(EU_TII, 4, 1);
    ip = euop(IR_THROWREF, 2);       ip[1].r.a = 0;
    ip = euop(IR_TRAP, 2);           ip[1].w.lo = SWASHM_TRAP_UNREACHABLE;
    i32 fe = eufunc(EU_TII, 8, 1);
    ip = euop(IR_COPY, 2);           ip[1].r.d = 2;   ip[1].r.a = 0;
    ip = euop(IR_CALL, 3);           ip[1].r.d = 2;   ip[2].p = eucode(fd);
    ip = euop(IR_TRAP, 2);           ip[1].w.lo = SWASHM_TRAP_UNREACHABLE;
    ip = euop(IR_RET1, 2);           ip[1].r.a = 3;   // cell 7
    eucatch(eucode(fe), 2, 5, -1);
    euclause(eucode(fe), CL_CATCHALLREF, 0, 7, 3, 0);

    expect(eucall(fd, 0)==SWASHM_TRAP && x->trap==SWASHM_TRAP_NULLEXN);
    expect(eucall(fd, thrown ^ (u64)1<<32) == SWASHM_TRAP);
    expect(x->trap == SWASHM_TRAP_INTERNAL);
    expect(eucall(fd, 0x12345678) == SWASHM_TRAP);
    expect(x->trap == SWASHM_TRAP_INTERNAL);
    i64 allocated = h->allocated;
    x->fuel = 1000;
    expect(eucall(fd, thrown)==SWASHM_EXCEPTION && x->exn==thrown);
    expect(x->fuel == 1000 - (1 + 1));
    x->exn = 0;
    expect(eucall(fe, thrown)==SWASHM_OK && x->stack[0]==thrown);
    expect(h->allocated==allocated && x->exn==0);

    // A host function's exception, rethrown at its call: caught by the
    // calling frame
    i32 ff = eufunc(EU_TII, 8, 1);
    ip = euop(IR_CALLX, 2);          ip[1].ri.d = 2;  ip[1].ri.i = host;
    ip = euop(IR_TRAP, 2);           ip[1].w.lo = SWASHM_TRAP_UNREACHABLE;
    ip = euop(IR_RET1, 2);           ip[1].r.a = 3;   // cell 4
    eucatch(eucode(ff), 0, 2, -1);
    euclause(eucode(ff), CL_CATCHALLREF, 0, 4, 3, 2);
    eu.mode = 1;
    eu.word = thrown;
    x->fuel = 1000;
    expect(eucall(ff) == SWASHM_OK);
    expect(x->stack[0]==thrown && x->exn==0 && h->allocated==allocated);
    expect(x->fuel == 1000 - (1 + 1 + 2));
    expect(!x->resumehost && !x->resumeip);

    // ... and through a tail call, from the frame's caller: the frame
    // making the tail call was replaced, so its clause never applies
    i32 fg = eufunc(EU_TII, 8, 1);
    ip = euop(IR_TCALLX, 2);         ip[1].ri.d = 2;  ip[1].ri.i = host;
    ip = euop(IR_RETN, 2);           ip[1].r.a = 2;   ip[1].r.b = 0;
    ip = euop(IR_TRAP, 2);           ip[1].w.lo = SWASHM_TRAP_UNREACHABLE;
    eucatch(eucode(fg), 0, 2, -1);
    euclause(eucode(fg), CL_CATCHALLREF, 0, 4, 3, 0);
    i32 fh = eufunc(EU_TII, 8, 1);
    ip = euop(IR_CALL, 3);           ip[1].r.d = 2;   ip[2].p = eucode(fg);
    ip = euop(IR_TRAP, 2);           ip[1].w.lo = SWASHM_TRAP_UNREACHABLE;
    ip = euop(IR_RET1, 2);           ip[1].r.a = 3;   // cell 5
    eucatch(eucode(fh), 0, 3, -1);
    euclause(eucode(fh), CL_CATCHALLREF, 0, 5, 3, 0);
    x->fuel = 1000;
    expect(eucall(fh)==SWASHM_OK && x->stack[0]==thrown);
    expect(x->fuel == 1000 - (1 + 1 + 1 + 1)); // a frame passed, a clause

    // An interrupt that a host function raises before it throws stops at
    // the throw, the exception still a root. The resume finishes, and
    // doesn't run the function again, which would return to a trap
    i32 fi = eufunc(EU_TII, 8, 1);
    ip = euop(IR_CALLX, 2);          ip[1].ri.d = 2;  ip[1].ri.i = host;
    ip = euop(IR_TRAP, 2);           ip[1].w.lo = SWASHM_TRAP_UNREACHABLE;
    ip = euop(IR_FUEL, 2);           ip[1].w.lo = 1;  // cell 4
    ip = euop(IR_RET1, 2);           ip[1].r.a = 3;
    eucatch(eucode(fi), 0, 2, -1);
    euclause(eucode(fi), CL_CATCHALLREF, 0, 4, 3, 0);
    eu.mode = 4;
    x->fuel = 1000;
    expect(eucall(fi) == SWASHM_INTERRUPTED);
    expect(x->state==EXEC_SUSPENDED && x->r.ip==eucode(fi)->ir);
    expect(x->rethrow && x->exn==thrown && !x->interrupt && x->fuel==999);
    eu.mode = 0;
    rr = swashm_resume(x);
    expect(rr.status==SWASHM_OK && x->stack[0]==thrown);
    expect(!x->rethrow && !x->exn && !x->resumehost && !x->resumeip);
    expect(x->fuel == 1000 - (1 + 1 + 1));

    // A loop whose catch lands straight on a throw never charges, so the
    // throw looks for an interrupt itself, and stops there, resumable
    // (HT2): THROW, then THROWREF of a live exnref
    i32 fs = eufunc(EU_TX, 4, 1);
    ip = euop(IR_CALLX, 2);          ip[1].ri.d = 2;  ip[1].ri.i = host;
    ip = euop(IR_THROW, 2);          ip[1].ri.d = 2;  ip[1].ri.i = EU_TAG0;
    ip = euop(IR_TRAP, 2);           ip[1].w.lo = SWASHM_TRAP_UNREACHABLE;
    eucatch(eucode(fs), 2, 4, -1);
    euclause(eucode(fs), CL_CATCHALL, 0, 2, 0, 1);
    i32 ft = eufunc(EU_TX, 4, 1);
    ip = euop(IR_CALLX, 2);          ip[1].ri.d = 2;  ip[1].ri.i = host;
    ip = euop(IR_THROWREF, 2);       ip[1].r.a = 0;
    ip = euop(IR_TRAP, 2);           ip[1].w.lo = SWASHM_TRAP_UNREACHABLE;
    eucatch(eucode(ft), 2, 4, -1);
    euclause(eucode(ft), CL_CATCHALL, 0, 2, 0, 1);
    eu.reflocals[0] = RefSpan{0, 1};
    eucode(ft)->reflocals  = eu.reflocals;
    eucode(ft)->nreflocals = 1;
    for (i32 fn2 = fs; fn2 <= ft; fn2++) {
        eu.mode = 6;
        x->fuel = 100000;
        expect(eucall(fn2, thrown) == SWASHM_INTERRUPTED);
        expect(x->state==EXEC_SUSPENDED && x->r.ip==eucode(fn2)->ir+2);
        expect(x->fuel==100000-1 && !x->interrupt);
        x->fuel = 7;                    // resumes the loop: 3 rounds
        expect(swashm_resume(x).status == SWASHM_OUTOFFUEL);
        expect(x->fuel==0 && x->need==1);   // the 4th's search, a clause
        expect(x->r.ip == eucode(fn2)->ir+2);
        swashm_abandon(x);
    }

    // A loop of host throws does so, too, at each interrupt. In a nested
    // call, which nothing resumes, the interrupt waits for a charge, and
    // ends the call after host throws have charged a slice
    i32 fu = eufunc(EU_TII, 4, 1);
    ip = euop(IR_CALLX, 2);          ip[1].ri.d = 2;  ip[1].ri.i = host;
    ip = euop(IR_TRAP, 2);           ip[1].w.lo = SWASHM_TRAP_UNREACHABLE;
    eucatch(eucode(fu), 0, 2, -1);
    euclause(eucode(fu), CL_CATCHALL, 0, 0, 0, 1);
    eu.mode = 7;
    x->fuel = 100000;
    expect(eucall(fu) == SWASHM_INTERRUPTED);
    for (i32 i = 0; i < 10; i++) {
        expect(x->state==EXEC_SUSPENDED && x->rethrow && !x->interrupt);
        expect(x->fuel==100000-1-2*i && x->intwait==0);
        expect(swashm_resume(x).status == SWASHM_INTERRUPTED);
    }
    swashm_abandon(x);
    expect(!x->rethrow && !x->exn);
    i32 fnest = eufunc(EU_T0, 4, 1);
    ip = euop(IR_CALLX, 2);          ip[1].ri.d = 0;  ip[1].ri.i = host;
    euop(IR_RETP, 1);
    i64 slice = x->slice;
    x->slice = 1000;
    for (i32 i = 0; i < 2; i++) {
        eu.mode   = 9;
        eu.nested = fu;
        x->fuel   = 100000;
        expect(eucall(fnest)==SWASHM_OK && eu.nested==SWASHM_INTERRUPTED);
        expect(!x->interrupt && x->intwait==0 && !x->rethrow);
        expect(x->fuel == 100000-1-1-1000);     // 500 rounds of 2
    }

    // The throw that the interrupt stopped is gone with the nested call:
    // when the host function yields, it is what the resume runs
    eu.mode   = 10;
    eu.nested = fu;
    x->fuel   = 100000;
    expect(eucall(fnest)==SWASHM_YIELDED && eu.nested==SWASHM_INTERRUPTED);
    expect(x->state==EXEC_SUSPENDED && !x->rethrow);
    expect(swashm_resume(x).status==SWASHM_OK && eu.nested==SWASHM_OK);
    x->slice = slice;

    // A rethrow at a host call that fuel can't pay stops there, its
    // search paid, and the resume goes on with it, in as many steps as it
    // is given, or drops the exception with the call
    for (i32 k = 0; k < 6; k++) {
        eu.mode = 1;
        x->fuel = 1 + (k+1)%3;
        expect(eucall(ff) == SWASHM_OUTOFFUEL);
        eu.mode = 0;                    // so that a rerun would trap
        i64 rest = k%3 == 1;            // too little for the landing's 2
        expect(x->need==(k%3==2 ? 3 : 2) && x->fuel==rest);
        expect(x->state==EXEC_SUSPENDED && x->rethrow && x->exn==thrown);
        expect(x->landip==x->r.ip && x->resumehost==eu.fptrs[host]);
        if (k < 3) {
            x->fuel = 1;
            swashm_Result r1 = swashm_resume(x);
            expect(r1.status==SWASHM_OUTOFFUEL && r1.resumable);
            expect(r1.need==2 && x->fuel==(k!=2) && x->exn==thrown);
            x->fuel = r1.need;
            r1      = swashm_resume(x);
            expect(r1.status==SWASHM_OK && x->stack[0]==thrown);
            expect(!x->fuel && !x->rethrow && !x->landip && !x->exn);
        } else {
            swashm_abandon(x);
            expect(!x->rethrow && !x->landip && x->state==EXEC_IDLE);
            x->exn = 0;                 // a nested call's, for all it knows
        }
    }
    swashm_teststeps();

    // A host function that is the call's own target has no frames to
    // search, but an interrupt stops its throw, too
    eu.mode = 4;
    x->fuel = 1000;
    expect(eucall(host) == SWASHM_INTERRUPTED);
    expect(x->state==EXEC_SUSPENDED && x->r.ip==x->stub && x->rethrow);
    eu.mode = 0;
    rr = swashm_resume(x);
    expect(rr.status==SWASHM_EXCEPTION && rr.exn==thrown && x->fuel==1000);
    x->exn = 0;

    // No room for an object, even after collecting, with every object
    // reachable from the table and the region full: OOM before anything
    // changes, the search paid, and the collection
    static u64 hold[1<<16];
    swashm_testcollect(s);              // no garbage left to free
    byte *end = s->region.end;
    s->region.end = s->region.beg;
    iz nhold = 0;
    for (; nhold < countof(hold); nhold++) {
        hold[nhold] = exnnew(s, eu.tags+EU_TAGIJ, x->stack);
        if (!hold[nhold]) {
            break;
        }
    }
    expect(nhold < countof(hold));
    eu.table.elems = hold;
    eu.table.size  = (u64)nhold;
    x->fuel = 100000;
    expect(eucall(fc) == SWASHM_OOM);
    expect(x->debt==0 && x->exn==0);
    expect(x->state==EXEC_IDLE && !x->noroom);
    i64 cost = 100000 - x->fuel - 2-2;  // the entry, a clause and a frame
    expect(cost > 5*nhold/EXN_WORKFUEL);    // slot, cell, element, 2 values

    // With too little fuel for that it stops first, and a resume pays the
    // rest without running anything, in as many steps as it is given
    i64 ncollect = s->exns.ncollect;
    for (i32 abandon = 0; abandon < 2; abandon++) {
        x->fuel = 2+2 + 10;
        expect(eucall(fc) == SWASHM_OUTOFFUEL);
        expect(s->exns.ncollect==ncollect+1+abandon && !x->fuel);
        expect(x->noroom && x->debt==cost-10 && x->need==cost-10);
        x->fuel = 5;
        expect(swashm_resume(x).status == SWASHM_OUTOFFUEL);
        expect(!x->fuel && x->need==cost-15);
        x->fuel = x->need+7;
        if (abandon) {
            swashm_abandon(x);
            expect(!x->noroom && !x->debt && x->fuel==cost-15+7);
        } else {
            swashm_Result r1 = swashm_resume(x);
            expect(r1.status==SWASHM_OOM && !r1.resumable && !r1.need);
            expect(x->state==EXEC_IDLE && !x->noroom && x->fuel==7);
        }
        expect(s->exns.ncollect == ncollect+1+abandon);
    }

    // A nested call can't stop, so it takes what there is and fails. Its
    // exec owes the rest, and pays that before it goes on
    i32 swallow = euhostfunc(euhost);
    i32 fo      = eufunc(EU_T0, 4, 1);
    ip = euop(IR_CALLX, 2);         ip[1].ri.d = 0;  ip[1].ri.i = swallow;
    euop(IR_FUEL, 2)[1].w.lo = 1;
    euop(IR_RETP, 1);
    for (i32 k = 0; k < 2; k++) {
        eu.mode   = 8;                      // call fc, return OK
        eu.nested = fc;
        x->fuel   = k ? 100000 : 1+2+2 + 20;
        swashm_teststeps();
        expect(eucall(fo) == (k ? SWASHM_OK : SWASHM_OUTOFFUEL));
        expect(eu.nested==SWASHM_OOM && !x->debt && !x->noroom);
        if (k) {                            // one frame more, the caller's
            expect(x->fuel == 100000 - 1-2-2 - cost-1 - 1);
        } else {
            expect(!x->fuel && x->need==1 && x->owed==cost+1-20);
            expect(swashm_teststeps().debt == x->owed);
            x->fuel = 5;
            swashm_Result r1 = swashm_resume(x);
            expect(r1.status==SWASHM_OUTOFFUEL && !x->fuel);
            expect(x->need==1 && r1.need==1+cost+1-25);
            expect(swashm_teststeps().debt == -5);
            swashm_abandon(x);
            expect(!x->owed);
        }
    }

    // With one of them dead there is room, so what ends the nested call is
    // the charge for its own exception, a unit, and for the collection,
    // which gets all that there is. The first call's is the second's dead
    hold[0] = 0;
    i64 price = 0;
    for (i32 k = 0; k < 2; k++) {
        eu.mode   = 8;
        eu.nested = fc;
        x->fuel   = k ? 1+2+2 + 20 : 100000;
        expect(eucall(fo) == (k ? SWASHM_OUTOFFUEL : SWASHM_OK));
        expect(eu.nested == (k ? SWASHM_OUTOFFUEL : SWASHM_EXCEPTION));
        expect(s->exns.ncollect == ncollect+5+k);
        if (k) {
            expect(!x->fuel && !x->debt && x->need==1);
            expect(price == 1+2+2+20 + x->owed + 1 + 1);
            swashm_abandon(x);
        } else {
            price = 100000 - x->fuel;
            expect(price > cost);
        }
    }
    eu.mode = 0;
    for (iz n = 1; n < nhold; n++) {
        expect(euget(hold[n]) != 0);
    }
    eu.table.elems = eu.elems;
    eu.table.size  = countof(eu.elems);
    s->region.end  = end;

    // Roots in frames: traced locals (r) and the map's temps (C's copy
    // in slot 3); B in an untraced slot is freed. The caller paused at
    // a host call, then the same from a nested activation's host call,
    // where the frame is the outer activation's
    i32 fn = eufunc(EU_T0, 4, 1);
    ip = euop(IR_CALLX, 2);          ip[1].ri.d = 0;  ip[1].ri.i = host;
    euop(IR_RETP, 1);
    i32 fr = eufunc(EU_TJJJ, 8, 1);
    ip = euop(IR_COPY, 2);           ip[1].r.d = 3;   ip[1].r.a = 2;
    ip = euop(IR_CALLX, 2);          ip[1].ri.d = 4;  ip[1].ri.i = host;
    euop(IR_RETP, 1);
    Code *cr = eucode(fr);
    eu.reflocals[0] = RefSpan{0, 1};
    eu.refnodes[0]  = RefNode{3, 1, -1};
    eu.refmaps[0]   = RefMap{2, 0};
    eu.refmaps[1]   = RefMap{4, 0};
    cr->reflocals   = eu.reflocals;
    cr->nreflocals  = 1;
    cr->refnodes    = eu.refnodes;
    cr->nrefnodes   = 1;
    cr->refmaps     = eu.refmaps;
    cr->nrefmaps    = 2;
    for (i32 mode = 2; mode <= 3; mode++) {
        u64 wa = exnnew(s, eu.tags+EU_TAG0, 0);
        u64 wb = exnnew(s, eu.tags+EU_TAG0, 0);
        u64 wc = exnnew(s, eu.tags+EU_TAG0, 0);
        eu.seen[0] = wa;
        eu.seen[1] = wb;
        eu.seen[2] = wc;
        eu.seen[3] = 0;
        eu.mode    = mode;
        eu.nested  = fn;
        x->fuel    = 1000;
        i64 swept  = s->exns.nslots + eucells();
        expect(eucall(fr, wa, wb, wc) == SWASHM_OK);
        // The two roots, the others, and the frames: fr's and fn's
        expect(eu.collected.work == 2 + 1+1+1+16 + (mode-1)*EXN_WORKFUEL +
                                    swept);
        expect(eu.seen[0]==wa && eu.seen[1]==0 && eu.seen[2]==wc);
        expect(mode==2 || eu.nested==SWASHM_OK);
        swashm_testcollect(s);          // idle: all garbage
        expect(!euget(wa) && !euget(wc));
    }

    // A deep stack without an exnref: the collection pays for its frames,
    // which are no root words, so the threshold stays, and with it the
    // heap's bound (swashm_exnbytes)
    swashm_ExecConfig dc = {};
    dc.stack  = 64<<10;
    dc.frames = 2000;
    eu.x = swashm_newexec(s, &dc);
    if (!eu.x) {
        __builtin_trap();
    }
    i32 fdeep = eufunc(EU_T0, 4, 1);
    ip = euop(IR_CALL, 3);          ip[1].r.d = 2;  ip[2].p = eucode(fdeep);
    euop(IR_RETP, 1);
    swashm_testcollect(s);
    i64 idle = swashm_testcollect(s).work;
    eu.x->fuel = 1500;
    expect(eucall(fdeep) == SWASHM_OUTOFFUEL);
    swashm_TestExn deep = swashm_testcollect(s);
    expect(deep.work == idle + 1500*EXN_WORKFUEL);
    expect(s->exns.threshold == EXN_MINTHRESH);
    swashm_abandon(eu.x);
    eu.x = x;

    // Tables without an element: likewise, one of work for each
    static swashm_Table tabs[9000];
    static_assert(countof(tabs)*EXN_ROOTWORDS > EXN_MINTHRESH);
    for (i32 i = 0; i < countof(tabs); i++) {
        tabs[i]       = eu.table;
        tabs[i].elems = 0;
        tabs[i].size  = 0;
        expect(exnroot(s, 0, tabs+i));
    }
    expect(swashm_testcollect(s).work == idle+countof(tabs));
    expect(s->exns.threshold == EXN_MINTHRESH);

    // An activation stopped at ENTER: the target's arguments are roots
    i32 fq = eufunc(EU_TX, 4, 5);
    euop(IR_RETP, 1);
    u64 wd = exnnew(s, eu.tags+EU_TAG0, 0);
    x->fuel = 0;
    expect(eucall(fq, wd) == SWASHM_OUTOFFUEL);
    expect(x->state==EXEC_SUSPENDED && x->r.ip==x->stub);
    i64 held = swashm_testcollect(s).work;
    expect(euget(wd) != 0);
    swashm_abandon(x);
    expect(swashm_testcollect(s).work == held-1);
    expect(!euget(wd));
    eu.mode = 0;
}

// The leak tests (§11.7 "Why nothing leaks"): loops of throw and catch
static void unit_exnloops()
{
    eureset();
    swashm_Store *s = eu.s;
    swashm_Exec  *x = eu.x;
    ExnHeap      *h = &s->exns;

    // L: n rounds of throw, then catch (CL_CATCH) or catch_ref and drop
    // (CL_CATCHREF: the handle lands in slot 1, overwritten next round)
    i32 fl = eufunc(EU_TII, 4, 1);
    Cell *ip = euop(IR_THROW, 2);    ip[1].ri.d = 2;  ip[1].ri.i = EU_TAG0;
    ip = euop(IR_I32ADDI, 2);        ip[1].ri.d = 0;  ip[1].ri.a = 0;
    ip[1].ri.i = -1;
    ip = euop(IR_BRNZ, 3);           ip[1].r.a = 0;   ip[1].r.c = 0;
    ip[2].br.disp = -6;
    ip[2].br.cost = 1;
    euop(IR_RETP, 1);
    Code *cl = eucode(fl);
    eucatch(cl, 0, 2, -1);
    euclause(cl, CL_CATCH, EU_TAG0, 2, 1, 1);
    eu.reflocals[0] = RefSpan{1, 1};
    cl->reflocals   = eu.reflocals;
    cl->nreflocals  = 1;

    // throw plus catch allocates nothing
    byte *before = s->region.beg;
    x->fuel = SWASHM_FUELMAX;
    expect(eucall(fl, 100000) == SWASHM_OK);
    expect(x->fuel == SWASHM_FUELMAX - (1 + 3*100000 - 1));
    expect(s->region.beg==before && h->nslots==0 && h->nblocks==0);

    // catch_ref and drop: exactly one collection by the 4,097th round
    // (4,096 x 16 B fill the threshold), whose work, as debt, the throw
    // pays: roots (x->exn, slot 1, the global, 16 elements), the table,
    // the one frame, 4,096 slots and 4 blocks of 1,024 cells swept
    cl->clauses[0].kind = CL_CATCHREF;
    x->fuel = SWASHM_FUELMAX;
    expect(eucall(fl, 4097) == SWASHM_OK);
    expect(h->ncollect==1 && h->nslots==4096 && h->nblocks==4);
    i64 work = 1 + 1 + 1 + 16 + 1 + EXN_WORKFUEL + 4096 + 4*1024;
    expect(x->fuel == SWASHM_FUELMAX - (1 + 3*4097 - 1 + work/8));
    expect(x->debt == 0);

    // A collecting throw stopped for fuel keeps its debt for the resume,
    // which pays it; abandoned, the debt goes with the call (HT4)
    for (i32 abandon = 0; abandon <= 1; abandon++) {
        swashm_testcollect(s);
        x->fuel = SWASHM_FUELMAX;
        expect(eucall(fl, 4096)==SWASHM_OK && h->allocated==EXN_MINTHRESH);
        i64 ncollect = h->ncollect;
        x->fuel = 2;
        expect(eucall(fl, 1) == SWASHM_OUTOFFUEL);
        expect(h->ncollect==ncollect+1 && x->debt>0);
        expect(x->fuel==0 && x->need==1+x->debt);   // the clause paid
        if (!abandon) {
            x->fuel = x->need;
            expect(swashm_resume(x).status == SWASHM_OK);
            expect(x->fuel==0 && x->debt==0);
        } else {
            swashm_abandon(x);
            expect(x->debt == 0);
            cl->clauses[0].kind = CL_CATCH;
            x->fuel = 1000;
            expect(eucall(fl, 1)==SWASHM_OK && x->fuel==1000-3);
            cl->clauses[0].kind = CL_CATCHREF;
        }
    }
    x->fuel = SWASHM_FUELMAX;

    // 10^7 rounds run in constant memory after the warm-up
    expect(eucall(fl, 100000) == SWASHM_OK);
    before = s->region.beg;
    i64 collections = h->ncollect;
    expect(eucall(fl, 10000000) == SWASHM_OK);
    expect(s->region.beg == before);
    expect(h->ncollect-collections >= 10000000/4096);
    swashm_TestExn r = swashm_testcollect(s);
    expect(r.live==0 && r.blocks<=5);

    // M: the same, every handle escaping into the global and the table
    // (slot i & 15): bounded too, and what they hold stays alive
    i32 fm = eufunc(EU_TII, 4, 1);
    ip = euop(IR_THROW, 2);          ip[1].ri.d = 3;  ip[1].ri.i = EU_TAG0;
    ip = euop(IR_GLOBALSET, 2);      ip[1].ri.d = 1;  ip[1].ri.i = 0;
    ip = euop(IR_I32ANDI, 2);        ip[1].ri.d = 2;  ip[1].ri.a = 0;
    ip[1].ri.i = 15;
    ip = euop(IR_TABLESET, 2);       ip[1].ri.d = 1;  ip[1].ri.a = 2;
    ip[1].ri.i = 0;
    ip = euop(IR_I32ADDI, 2);        ip[1].ri.d = 0;  ip[1].ri.a = 0;
    ip[1].ri.i = -1;
    ip = euop(IR_BRNZ, 3);           ip[1].r.a = 0;   ip[1].r.c = 0;
    ip[2].br.disp = -12;
    ip[2].br.cost = 1;
    euop(IR_RETP, 1);
    Code *cm = eucode(fm);
    eucatch(cm, 0, 2, -1);
    euclause(cm, CL_CATCHREF, EU_TAG0, 2, 1, 1);
    cm->reflocals  = eu.reflocals;
    cm->nreflocals = 1;
    expect(eucall(fm, 100000) == SWASHM_OK);
    before = s->region.beg;
    expect(eucall(fm, 1000000) == SWASHM_OK);
    expect(s->region.beg == before);
    r = swashm_testcollect(s);
    expect(r.live == 16);
    expect(eu.global.val[0] == eu.elems[1]);    // the last round's, i=1
    for (i32 i = 0; i < 16; i++) {
        expect(euget(eu.elems[i]) != 0);
    }

    // H: a host function makes an exception and throws it, and the loop
    // catches it (catch_all) or keeps the handle and drops it next round
    // (catch_all_ref). swashm_newexn never collects, so its objects are
    // collected by the throws (HT1): 10^6 rounds, 16 MB of objects, run
    // in this 1 MiB region without growing after the warm-up
    i32 host = euhostfunc(euhost);
    i32 fh   = eufunc(EU_TII, 4, 1);
    ip = euop(IR_CALLX, 2);          ip[1].ri.d = 2;  ip[1].ri.i = host;
    ip = euop(IR_I32ADDI, 2);        ip[1].ri.d = 0;  ip[1].ri.a = 0;
    ip[1].ri.i = -1;
    ip = euop(IR_BRNZ, 3);           ip[1].r.a = 0;   ip[1].r.c = 0;
    ip[2].br.disp = -6;
    ip[2].br.cost = 1;
    euop(IR_RETP, 1);
    Code *ch = eucode(fh);
    eucatch(ch, 0, 2, -1);
    euclause(ch, CL_CATCHALL, 0, 2, 1, 1);
    ch->reflocals  = eu.reflocals;
    ch->nreflocals = 1;
    eu.mode = 5;
    x->fuel = SWASHM_FUELMAX;
    for (u8 kind = CL_CATCHALL; kind <= CL_CATCHALLREF; kind++) {
        ch->clauses[0].kind = kind;
        expect(eucall(fh, 100000) == SWASHM_OK);
        before = s->region.beg;
        i64 collections = h->ncollect;
        expect(eucall(fh, 1000000) == SWASHM_OK);
        expect(s->region.beg == before);
        expect(h->ncollect-collections >= 1000000/4096);
    }
    r = swashm_testcollect(s);
    expect(r.live == 16);               // the table's, as before
}

static void unit_exn()
{
    unit_exnheap();
    unit_exncatchat();
    unit_exnthrow();
    unit_exnloops();
}
