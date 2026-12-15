// instance.cpp: linking, instantiation, segments, start (§8)
//
// instantiate runs in four phases (§8.1). Phase 1 checks everything
// that can fail without a trace: the arguments (BADCALL), the module's
// types in the store's registry (LIMIT "module too complex"), the
// imports in order (LINKERR), the store's caps and the initializer
// stack (LIMIT). Phase 2 sizes every byte it will take, decides OOM in
// one comparison, asks the hook for memories, registers the types and
// builds the objects, none of which can fail by then. Phase 3 evaluates
// the globals; phase 4 applies the active segments, which may trap and
// leave the instance FAILED with its writes in place, then runs the
// start function through invoke like any call.
//
// Temporary work (the type map, the hooked bases) borrows the region's
// back and gives it back before returning; the front is never rewound.
// Dropped segments are one bit each, segment i at bit i&7 of byte i>>3.
// Owner: M2 embed.
//
// M9 (§11.6, embed): imports match by subtyping where 3.0 allows it
// (importmatch, §8.2), and a table initializer fills every element of
// its own table, which is how a non-nullable table starts out non-null.
//
// M10 (§11.7, embed): a tag is an object, its own identity, which
// imports share; a tag import matches a tag of the identical canonical
// type. A module's own exnref globals and tables are registered with
// the exception heap as roots for life (exnroot), in phase 2, sized
// with the rest (exnrootbytes); imported ones were registered by their
// maker.
//
// This is free and unencumbered software released into the public domain.

struct Plan {
    swashm_Result r;            // phase 1's failure, status 0 if none
    CanonType   **map;          // per module type index: phase 1's lookups,
                                //   then the registered types
    u8          **bases;        // per own memory: its hooked block
    u64           bytes;        // an upper bound of phase 2's region use
};

static i32 groupend(swashm_Module *m, i32 g)
{
    return g + m->types[g].ngroup;
}

// Phase 1's lookup budget (§4.3): 16 per byte of the type section, which
// the module does not keep, so its types stand in for it, plus 2^16.
static i64 typebudget(swashm_Module *m)
{
    i64 bytes = 0;
    for (i32 i = 0; i < m->ntypes; i++) {
        bytes += 3 + m->types[i].nparams + m->types[i].nresults;
    }
    return 16*bytes + (1<<16);
}

// Does canonical value type cv match a module's ValType t: equal, the
// same type, or with sub a subtype of it (cvsub, M9)? A concrete type
// phase 1 did not find equals no provided type, and a concrete type
// below it would have registered it as a supertype, but the abstract
// bottom of its hierarchy (nofunc) is below it without registering
// anything: with sub, that alone may match, by its kind in m.
static b32 cvmatch(swashm_Store *s, swashm_Module *m, ValType t,
                   CanonType **map, u64 cv, b32 sub)
{
    if ((t & 0xff)==VT_CONCRETE && !map[vtindex(t)]) {
        if (!sub || ((cv & VT_NULLABLE) && !(t & VT_NULLABLE))) {
            return 0;
        }
        return htbelow((u32)cv & 0xff, vtkind(m, t));
    }
    u64 want = cvfromvt(t, map);
    return sub ? cvsub(s, cv, want) : cv==want;
}

// Do an object's current size and declared max match an import's
// limits (§8.2)?
static b32 limitsmatch(u64 size, Limits have, Limits want)
{
    if ((have.flags^want.flags) & SWASHM_ADDR64) {
        return 0;
    } else if (size < want.min) {
        return 0;
    } else if (!(want.flags & SWASHM_HASMAX)) {
        return 1;
    }
    return have.flags&SWASHM_HASMAX && have.max<=want.max;
}

// Does extern e of store s match import imp of m (§8.2)? The kinds are
// equal. Canonical types are unique in a store, so equal types are the
// same pointer or word. From M9 a function may have a declared subtype
// of the import's type (canonsub), and an immutable global a subtype of
// its value type (cvsub); a mutable global's and a table's element type
// must be equal, as reads and writes both reach them. Every 2.0 type
// has depth 0 and no subtypes but itself, so 2.0's identity is kept.
static b32 importmatch(swashm_Store *s, swashm_Module *m, Import *imp,
                       swashm_Extern e, CanonType **map)
{
    switch (imp->kind) {
    case SWASHM_EXTERN_FUNC: {
        CanonType *want = map[imp->index];
        return want && canonsub(e.as.func->type, want);
    }
    case SWASHM_EXTERN_TABLE: {
        TableDef     *d = m->tables + imp->index;
        swashm_Table *t = e.as.table;
        return cvmatch(s, m, d->type, map, t->type, 0) &&
               limitsmatch(t->size, t->lim, d->lim);
    }
    case SWASHM_EXTERN_MEMORY: {
        swashm_Memory *mem = e.as.memory;
        return limitsmatch(mem->size/PAGE, mem->lim, m->mems[imp->index]);
    }
    case SWASHM_EXTERN_GLOBAL: {
        GlobalDef     *d = m->globals + imp->index;
        swashm_Global *g = e.as.global;
        return !d->mut==!g->mut && cvmatch(s, m, d->type, map, g->type,
                                             !d->mut);
    }
    case SWASHM_EXTERN_TAG:
        return map[imp->index] && e.as.tag->type==map[imp->index];
    }
    return 0;
}

// Bytes for n objects of size each, with alignment slack, saturating.
static u64 sizeof_(u64 n, u64 size)
{
    return satadd(satmul(n, size), 16);
}

// How many of a module's own globals and tables hold exnrefs (M10), the
// exception heap's roots.
struct Traced {
    i32 nglobals;
    i32 ntables;
};

static Traced tracedof(swashm_Module *m)
{
    Traced r = {};
    for (i32 i = m->nglobalimports; i < m->nglobals; i++) {
        r.nglobals += vttraced(m->globals[i].type);
    }
    for (i32 i = m->ntableimports; i < m->ntables; i++) {
        r.ntables += vttraced(m->tables[i].type);
    }
    return r;
}

// The store-independent part of planbytes: every object phase 2 builds,
// with its memories' pages unless hooked.
static u64 planfixed(swashm_Module *m, b32 hooked)
{
    i32 ownfuncs  = m->nfuncs   - m->nfuncimports;
    i32 owntables = m->ntables  - m->ntableimports;
    i32 ownmems   = m->nmems    - m->nmemimports;
    i32 ownglobs  = m->nglobals - m->nglobalimports;
    i32 owntags   = m->ntags    - m->ntagimports;
    u64 b = 0;
    b = satadd(b, sizeof_(1,           sizeof(swashm_Instance)));
    b = satadd(b, sizeof_(m->ntypes,   sizeof(CanonType *)));
    b = satadd(b, sizeof_(m->nfuncs,   sizeof(swashm_Func *)));
    b = satadd(b, sizeof_(ownfuncs,    sizeof(swashm_Func)));
    b = satadd(b, sizeof_(m->ntables,  sizeof(swashm_Table *)));
    b = satadd(b, sizeof_(owntables,   sizeof(swashm_Table)));
    b = satadd(b, sizeof_(m->nmems,    sizeof(swashm_Memory *)));
    b = satadd(b, sizeof_(ownmems,     sizeof(swashm_Memory)));
    b = satadd(b, sizeof_(m->nglobals, sizeof(swashm_Global *)));
    b = satadd(b, sizeof_(ownglobs,    sizeof(swashm_Global)));
    b = satadd(b, sizeof_(m->ntags,    sizeof(swashm_Tag *)));
    b = satadd(b, sizeof_(owntags,     sizeof(swashm_Tag)));
    b = satadd(b, sizeof_((u64)(m->nelems + 7)/8, 1));
    b = satadd(b, sizeof_((u64)(m->ndatas + 7)/8, 1));
    for (i32 i = m->ntableimports; i < m->ntables; i++) {
        b = satadd(b, sizeof_(m->tables[i].lim.min, sizeof(u64)));
    }
    if (!hooked) {
        for (i32 i = m->nmemimports; i < m->nmems; i++) {
            b = satadd(b, sizeof_(m->mems[i].min, PAGE));
        }
    }
    return b;
}

// An upper bound of the region bytes phase 2 takes, the hooked bases
// excepted (§8.1): planfixed, the traced lists' growth, and the types.
static u64 planbytes(swashm_Store *s, swashm_Module *m)
{
    u64    b  = planfixed(m, s->conf.alloc != 0);
    Traced tr = tracedof(m);
    if (tr.nglobals || tr.ntables) {
        b = satadd(b, (u64)exnrootbytes(s, tr.nglobals, tr.ntables));
    }
    return satadd(b, (u64)canonbytes(s, m));
}

// A store-independent upper bound of one instantiation's region bytes
// (§3.8, swashm_instancebytes): planbytes with the store's shared lists
// amortized (canonbound, exnrootbound), plus what plan borrows at the
// back, the type map and, hooked, the bases. Summed with swashm_storebytes
// and the other bounds, it covers every sizing check's need too.
static iz instancebound(swashm_Module *m, b32 hooked)
{
    Traced tr = tracedof(m);
    u64    b  = planfixed(m, hooked);
    b = satadd(b, (u64)canonbound(m));
    b = satadd(b, (u64)exnrootbound(tr.nglobals, tr.ntables));
    b = satadd(b, sizeof_(m->ntypes, sizeof(CanonType *)));
    if (hooked) {
        b = satadd(b, sizeof_(m->nmems - m->nmemimports, sizeof(u8 *)));
    }
    return satsize(b);
}

// Does a store of config c take m's own memories and tables, by plan's
// SWASHM_LIMIT checks of their initial sizes? For swashm_instancebytes.
static b32 instancefits(swashm_Module *m, swashm_Config *c)
{
    for (i32 i = m->nmemimports; i < m->nmems; i++) {
        if (m->mems[i].min > c->mempages) {
            return 0;
        }
    }
    for (i32 i = m->ntableimports; i < m->ntables; i++) {
        u64 min = m->tables[i].lim.min;
        if (min>c->tableelems || min>0xffffffff) {
            return 0;
        }
    }
    return 1;
}

// Phase 1: every check that needs no change, and the temporary arrays
// at the region's back, which the caller releases.
static Plan plan(swashm_Exec *x, swashm_Module *m, swashm_Extern *imports,
                 iz n)
{
    Plan p = {};
    if (!isexec(x) || x->state==EXEC_SUSPENDED || !isstore(x->store) ||
        !m || m->magic!=M_MODULE || n!=m->nimports || (n && !imports)) {
        p.r = badcall();
        return p;
    }
    swashm_Store *s = x->store;
    for (iz i = 0; i < n; i++) {
        if (imports[i].kind && !externok(s, imports[i])) {
            p.r = badcall();
            return p;
        }
    }

    // The module's types, as the store has them so far
    Arena *a = &s->region;
    p.map = makeback<CanonType *>(a, m->ntypes);
    if (!p.map) {
        p.r = outcome(SWASHM_OOM);
        return p;
    }
    i64 budget = typebudget(m);
    for (i32 g = 0; g < m->ntypes; g = groupend(m, g)) {
        CanonType *c = canonfind(s, m, g, p.map, &budget);
        if (budget < 0) {
            p.r = outcome(SWASHM_LIMIT, swashm_str("module too complex"));
            return p;
        }
        for (i32 k = 0; c && g+k<groupend(m, g); k++) {
            p.map[g+k] = s->byid[c->id+(u32)k];
        }
    }

    for (iz i = 0; i < n; i++) {
        Import       *imp = m->imports + i;
        swashm_Extern e   = imports[i];
        swashm_Str    msg = {};
        if (!e.kind) {
            msg = swashm_str("unknown import");
        } else if (e.kind!=imp->kind || !importmatch(s, m, imp, e, p.map)) {
            msg = swashm_str("incompatible import type");
        }
        if (msg.data) {
            p.r = outcome(SWASHM_LINKERR, msg);
            p.r.import = i;
            return p;
        }
    }

    for (i32 i = m->nmemimports; i < m->nmems; i++) {   // instancefits
        if (m->mems[i].min > s->conf.mempages) {
            p.r = outcome(SWASHM_LIMIT,
                          swashm_str("memory size exceeds the store's limit"));
            return p;
        } else if (m->mems[i].min > (u64)maxsize()/PAGE) {
            p.r = outcome(SWASHM_OOM);
            return p;
        }
    }
    for (i32 i = m->ntableimports; i < m->ntables; i++) {
        u64 min = m->tables[i].lim.min;     // never 2^32 (§11.4)
        if (min>s->conf.tableelems || min>0xffffffff) {
            p.r = outcome(SWASHM_LIMIT,
                          swashm_str("table size exceeds the store's limit"));
            return p;
        }
    }
    if (x->stackend-x->r.top < m->constdepth) {
        p.r = outcome(SWASHM_LIMIT,
                      swashm_str("exec stack too small for initializers"));
        return p;
    }

    i32 ownmems = m->nmems - m->nmemimports;
    if (s->conf.alloc) {
        p.bases = makeback<u8 *>(a, ownmems);
        if (!p.bases) {
            p.r = outcome(SWASHM_OOM);
            return p;
        }
    }
    p.bytes = planbytes(s, m);
    return p;
}

// Phase 2, after the sizing check and the hook: register the types and
// build the instance and its objects. Nothing here can fail.
static swashm_Instance *build(swashm_Store *s, swashm_Module *m,
                              swashm_Extern *imports, Plan *p)
{
    Arena *a = &s->region;
    for (i32 g = 0; g < m->ntypes; g = groupend(m, g)) {
        canonadd(s, m, g, p->map);
    }

    swashm_Instance *inst = take<swashm_Instance>(a, 1);
    inst->magic   = M_INSTANCE;
    inst->state   = SWASHM_INITIALIZING;
    inst->module  = m;
    inst->store   = s;
    inst->types   = take<CanonType *>(a, m->ntypes);
    inst->funcs   = take<swashm_Func *>(a, m->nfuncs);
    inst->tables  = take<swashm_Table *>(a, m->ntables);
    inst->mems    = take<swashm_Memory *>(a, m->nmems);
    inst->globals = take<swashm_Global *>(a, m->nglobals);
    inst->tags    = take<swashm_Tag *>(a, m->ntags);
    inst->elemdropped = take<u8>(a, (m->nelems + 7)/8);
    inst->datadropped = take<u8>(a, (m->ndatas + 7)/8);
    for (i32 i = 0; i < m->ntypes; i++) {
        inst->types[i] = p->map[i];
    }

    i32 nf = 0, nt = 0, nm = 0, ng = 0, ntag = 0;
    for (i32 i = 0; i < m->nimports; i++) {
        swashm_Extern e = imports[i];
        switch (e.kind) {
        case SWASHM_EXTERN_FUNC:   inst->funcs[nf++]   = e.as.func;    break;
        case SWASHM_EXTERN_TABLE:  inst->tables[nt++]  = e.as.table;   break;
        case SWASHM_EXTERN_MEMORY: inst->mems[nm++]    = e.as.memory;  break;
        case SWASHM_EXTERN_GLOBAL: inst->globals[ng++] = e.as.global;  break;
        case SWASHM_EXTERN_TAG:    inst->tags[ntag++]  = e.as.tag;     break;
        }
    }
    affirm(nf==m->nfuncimports && nt==m->ntableimports &&
           nm==m->nmemimports && ng==m->nglobalimports &&
           ntag==m->ntagimports);

    swashm_Func *funcs = take<swashm_Func>(a, m->nfuncs - nf);
    for (i32 i = nf; i < m->nfuncs; i++) {
        swashm_Func *f = funcs + (i - nf);
        f->magic = M_FUNC;
        f->type  = inst->types[m->functypes[i]];
        f->store = s;
        f->inst  = inst;
        f->code  = m->codes + (i - nf);
        inst->funcs[i] = f;
    }

    swashm_Table *tables = take<swashm_Table>(a, m->ntables - nt);
    for (i32 i = nt; i < m->ntables; i++) {
        TableDef     *d = m->tables + i;
        swashm_Table *t = tables + (i - nt);
        u64          *e = take<u64>(a, (iz)d->lim.min);
        tableinit(s, t, cvfromvt(d->type, inst->types), d->lim, e, 0);
        inst->tables[i] = t;
        if (vttraced(d->type)) {
            b32 ok = exnroot(s, 0, t);      // sized: cannot fail
            affirm(ok);
        }
    }

    swashm_Memory *mems = take<swashm_Memory>(a, m->nmems - nm);
    for (i32 i = nm; i < m->nmems; i++) {
        swashm_Memory *mem = mems + (i - nm);
        if (p->bases) {
            meminit(s, mem, m->mems[i], p->bases[i-nm], 1);
        } else {
            u8 *base = takebytes(a, m->mems[i].min*PAGE, 1);
            meminit(s, mem, m->mems[i], base, 0);
        }
        inst->mems[i] = mem;
    }
    inst->mem0 = m->nmems ? inst->mems[0] : &s->empty;

    swashm_Global *globals = take<swashm_Global>(a, m->nglobals - ng);
    for (i32 i = ng; i < m->nglobals; i++) {
        swashm_Global *g = globals + (i - ng);
        g->type  = cvfromvt(m->globals[i].type, inst->types);
        g->mut   = m->globals[i].mut;
        g->magic = M_GLOBAL;
        g->store = s;
        inst->globals[i] = g;
        if (vttraced(m->globals[i].type)) {
            b32 ok = exnroot(s, g, 0);      // sized: cannot fail
            affirm(ok);
        }
    }

    swashm_Tag *tags = take<swashm_Tag>(a, m->ntags - ntag);
    for (i32 i = ntag; i < m->ntags; i++) {
        swashm_Tag *t = tags + (i - ntag);
        t->magic = M_TAG;
        t->type  = inst->types[m->tagtypes[i]];
        t->store = s;
        inst->tags[i] = t;
    }
    return inst;
}


// Constant expressions (§4.4)

// Evaluate a validated constant expression on the slots at sp, at most
// cap of them: the value is left in sp[0], and sp[1] for a v128. Returns
// the slots the value takes, or 0 if evaluation stopped rather than pass
// cap or follow a bad index. Integer arithmetic (3.0 extended constants)
// wraps, so nothing traps.
static iz evalconst(swashm_Instance *inst, ConstExpr e, u64 *sp, iz cap)
{
    swashm_Module *m   = inst->module;
    Err            err = {};
    Reader         r   = {e.beg, e.beg+e.len, e.beg, &err};
    iz             n   = 0;
    while (!err.status && r.beg<r.end) {
        u8 op   = readbyte(&r);
        iz room = cap - n;
        u64 v   = 0;
        switch (op) {
        case 0x0b:                          // end
            return n;
        case 0x41:                          // i32.const
        case 0x42:                          // i64.const
            if (room < 1) return 0;
            sp[n++] = op==0x41 ? (u32)reads32(&r) : (u64)reads64(&r);
            break;
        case 0x43:                          // f32.const
        case 0x44: {                        // f64.const
            i32 len = op==0x43 ? 4 : 8;
            u8 *b   = readbytes(&r, len);
            if (room<1 || !b) return 0;
            for (i32 i = len-1; i >= 0; i--) {
                v = v<<8 | b[i];
            }
            sp[n++] = v;
        } break;
        case 0xd0:                          // ref.null
            reads33(&r);
            if (room < 1) return 0;
            sp[n++] = 0;
            break;
        case 0xd2: {                        // ref.func
            u32 i = readu32(&r);
            if (room<1 || i>=(u32)m->nfuncs) return 0;
            sp[n++] = (u64)(uptr)inst->funcs[i];
        } break;
        case 0x23: {                        // global.get
            u32 i = readu32(&r);
            if (i >= (u32)m->nglobals) return 0;
            swashm_Global *g = inst->globals[i];
            b32 wide = (g->type & 0xff) == VT_V128;
            if (room < 1+wide) return 0;
            sp[n++] = g->val[0];
            if (wide) {
                sp[n++] = g->val[1];
            }
        } break;
        case 0x6a: case 0x6b: case 0x6c:    // i32.add, sub, mul
        case 0x7c: case 0x7d: case 0x7e: {  // i64.add, sub, mul
            if (n < 2) return 0;
            u64 a = sp[n-2];
            u64 b = sp[n-1];
            switch (op) {
            case 0x6a: case 0x7c: v = a + b;  break;
            case 0x6b: case 0x7d: v = a - b;  break;
            default:              v = a * b;  break;
            }
            sp[n-2] = op<0x7c ? (u32)v : v;
            n--;
        } break;
        case 0xfd: {                        // v128.const
            u8 *b = readu32(&r)==12 ? readbytes(&r, 16) : 0;
            if (room<2 || !b) return 0;
            xcpy(sp+n, b, 16);              // the LE image, as in slots
            n += 2;
        } break;
        default:
            return 0;
        }
    }
    return 0;
}

// The word an element segment item stands for (§8.3).
static u64 itemword(swashm_Instance *inst, ElemItem it)
{
    swashm_Module *m = inst->module;
    switch (it.op) {
    case ITEM_FUNC:
        return it.index<(u32)m->nfuncs ? (u64)(uptr)inst->funcs[it.index] : 0;
    case ITEM_GLOBAL:
        return it.index<(u32)m->nglobals ? inst->globals[it.index]->val[0] : 0;
    }
    return 0;
}

static void dropbit(u8 *bits, i32 i)
{
    bits[i>>3] |= (u8)(1 << (i&7));
}


// Phases 3 and 4

// Phase 3: the globals, in order, each seeing those before it (with
// EXTCONST; else only the imported ones). Then the table initializers
// (3.0), which validation lets see only the imported globals. Neither
// can fail: phase 1 checked that m->constdepth slots fit above x->r.top.
// An initializer is evaluated once for all of its table's elements:
// that equals evaluating it per element (§11.6), as the passive segments
// rely on (§8.3), since a constant expression reads only immutable
// globals and ref.func always yields the same function. GC's allocating
// initializers will need one evaluation each (§11.8).
static void initglobals(swashm_Exec *x, swashm_Instance *inst)
{
    swashm_Module *m   = inst->module;
    u64           *sp  = x->r.top;
    iz             cap = x->stackend - sp;
    for (i32 i = m->nglobalimports; i < m->nglobals; i++) {
        swashm_Global *g = inst->globals[i];
        iz             k = evalconst(inst, m->globals[i].init, sp, cap);
        g->val[0] = k>=1 ? sp[0] : 0;
        g->val[1] = k>=2 ? sp[1] : 0;
    }
    for (i32 i = m->ntableimports; i < m->ntables; i++) {
        TableDef *d = m->tables + i;
        if (d->init.len) {
            swashm_Table *t = inst->tables[i];
            u64           w = evalconst(inst, d->init, sp, cap) ? sp[0] : 0;
            for (u64 k = 0; k < t->size; k++) {
                t->elems[k] = w;
            }
        }
    }
}

// Phase 4's segments: the active element segments in order, then the
// declarative ones are dropped, then the active data segments, each
// into its own table or memory (M7: any of them), its offset of that
// one's address type, u64 for i64. Returns a trap code, or 0, with
// everything before a trap written.
static i32 applysegments(swashm_Exec *x, swashm_Instance *inst)
{
    swashm_Module *m   = inst->module;
    u64           *sp  = x->r.top;
    iz             cap = x->stackend - sp;
    for (i32 i = 0; i < m->nelems; i++) {
        ElemSeg *e = m->elems + i;
        if (e->mode != SEG_ACTIVE) {
            continue;
        }
        u64 off = evalconst(inst, e->offset, sp, cap) ? sp[0] : 0;
        off = tableaddr(m, e->table)==VT_I64 ? off : (u32)off;
        swashm_Table *t   = inst->tables[e->table];
        if ((u64)e->count > t->size || off > t->size-(u64)e->count) {
            return SWASHM_TRAP_TABLE;
        }
        for (i32 k = 0; k < e->count; k++) {
            t->elems[off+(u64)k] = itemword(inst, e->items[k]);
        }
        dropbit(inst->elemdropped, i);
    }
    for (i32 i = 0; i < m->nelems; i++) {
        if (m->elems[i].mode == SEG_DECLARATIVE) {
            dropbit(inst->elemdropped, i);
        }
    }

    for (i32 i = 0; i < m->ndatas; i++) {
        DataSeg *d = m->datas + i;
        if (d->mode != SEG_ACTIVE) {
            continue;
        }
        u64 off = evalconst(inst, d->offset, sp, cap) ? sp[0] : 0;
        off = memaddr(m, d->memory)==VT_I64 ? off : (u32)off;
        u64            len = (u64)d->bytes.len;
        swashm_Memory *mem = inst->mems[d->memory];
        if (len>mem->size || off>mem->size-len) {
            return SWASHM_TRAP_MEMORY;
        }
        xcpy(mem->base+off, d->bytes.data, (iz)len);
        dropbit(inst->datadropped, i);
    }
    return 0;
}

// A status that ended the start function, as instantiate may report it.
// A host function may pass on any status of a nested call (§7.4), but
// LINKERR, OOM and LIMIT mean nothing was created, and the others are
// no outcome of instantiation: the start failed, so they become a host
// trap. OOM, a throw with no room for its exception or a host passing it
// on, says so (§8.4). Also for swashm_resume of a start function.
static i32 startstatus(swashm_Exec *x, i32 st)
{
    switch (st) {
    case SWASHM_MALFORMED:
    case SWASHM_INVALID:
    case SWASHM_LIMIT:
    case SWASHM_OOM:
    case SWASHM_LINKERR:
    case SWASHM_BADCALL:
        x->trap       = SWASHM_TRAP_HOST;
        x->stopstatus = SWASHM_TRAP;    // so a host passing it on keeps it
        hostmsg(x, st==SWASHM_OOM
                   ? cstr("out of memory in the start function")
                   : cstr("host function passed on a status in a start "
                          "function"));
        return SWASHM_TRAP;
    }
    return st;
}

// Phase 4's start function, called through the exec's stub like any
// call with no arguments. A resumable stop leaves the instance
// INITIALIZING in x->starting for swashm_resume or swashm_abandon.
static swashm_Result runstart(swashm_Exec *x, swashm_Instance *inst)
{
    swashm_Module *m = inst->module;
    if (m->start < 0) {
        inst->state = SWASHM_READY;
        swashm_Result r = outcome(SWASHM_OK);
        r.message  = swashm_Str{};
        r.instance = inst;
        return r;
    }
    swashm_Instance *outer = x->starting;
    x->starting = inst;
    i32 st = startstatus(x, invoke(x, inst->funcs[m->start], x->r.top));
    swashm_Result r = runresult(x, st);
    r.instance = inst;
    if (x->state != EXEC_SUSPENDED) {
        x->starting = outer;
        inst->state = st==SWASHM_OK ? SWASHM_READY : SWASHM_FAILED;
    }
    return r;
}

static swashm_Result instantiate(swashm_Exec *x, swashm_Module *m,
                                 swashm_Extern *imports, iz n)
{
    if (!isexec(x) || !isstore(x->store)) {
        return badcall();
    }
    swashm_Store *s   = x->store;
    Arena        *a   = &s->region;
    byte         *end = a->end;             // plan borrows the back
    Plan p = plan(x, m, imports, n);        // phase 1: read-only
    if (p.r.status) {
        a->end = end;
        return p.r;
    }

    // Phase 2: one check decides OOM, then the hook, then the objects
    u64 avail = (u64)(a->end - a->beg);
    if (p.bytes>avail || failpoint()) {
        a->end = end;
        return outcome(SWASHM_OOM);
    }
    for (i32 i = m->nmemimports; p.bases && i < m->nmems; i++) {
        p.bases[i-m->nmemimports] = hooknew(s, m->mems[i]);
        if (!p.bases[i-m->nmemimports]) {
            for (i32 k = m->nmemimports; k < i; k++) {
                hookfree(s, p.bases[k-m->nmemimports], m->mems[k]);
            }
            a->end = end;
            return outcome(SWASHM_OOM);
        }
    }
    swashm_Instance *inst = build(s, m, imports, &p);
    a->end = end;

    initglobals(x, inst);                   // phase 3: cannot trap
    i32 trap = applysegments(x, inst);      // phase 4: visible effects
    if (trap) {
        x->stopdepth = 0;                   // no frames: an empty backtrace
        inst->state  = SWASHM_FAILED;
        swashm_Result r = outcome(SWASHM_TRAP, trapmsg(trap));
        r.trap     = trap;
        r.instance = inst;
        return r;
    }
    return runstart(x, inst);
}
