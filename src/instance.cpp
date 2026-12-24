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
// M11 (§11.8, embed): a store's first instantiation fixes its mode, GC
// or plain (GcHeap.mode), and a module of the other kind is BADCALL in
// phase 1. A GC module's instance gets the store's cage if the module
// has records (m->gcrecords: gcinit, after phase 2 has given plan()'s
// back borrow back, sized with the rest; else the first allocation
// makes it), its type records (gcrecs), and rooted words for every
// element segment of a traced type but the declarative ones (elemwords,
// a GcSpan each, evaluated once in phase 4 before any active segment is
// applied, as the spec's instantiation evaluates every segment first).
// Constant expressions allocate GC objects with gcnew, which never
// collects, so every word on the initializer stack stays valid; a GC
// allocation that finds no room traps the instantiation in phase 3 or 4
// (TRAP_HOST "out of memory in an initializer", the instance FAILED),
// so that OOM keeps meaning nothing was created. Globals and tables of
// a GC-traced type other than exnref are the GC heap's roots for life
// (gcroot), in every store, sized with the rest (gcrootbytes).
//
// This is free and unencumbered software released into the public domain.

struct Plan {
    swashm_Result r;            // phase 1's failure, status 0 if none
    u16           why;          //   WHY_*, for LINKERR and LIMIT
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
        STEPS(1);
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

// Is a global or table of module type t one of the GC heap's roots
// (M11)? store.cpp's gcrooted, for a module's own: GC-traced, but not
// an exnref, which the exception heap roots.
static b32 vtgcrooted(swashm_Module *m, ValType t)
{
    return vtgctraced(m, t) && !vttraced(t);
}

// Does segment i of m get eager, rooted words (M11)? A segment of a
// GC-traced element type in a GC module, but a declarative one, which
// phase 4 drops at once; and one of i31 or none references with an
// ITEM_EXPR item (ref.i31), which only an eager segment can evaluate.
// Its words are never objects, which the collector skips.
static b32 eagerseg(swashm_Module *m, i32 i)
{
    ElemSeg *e    = m->elems + i;
    u32      heap = e->type & 0xff;
    return gcmodule(m) && e->mode!=SEG_DECLARATIVE &&
           (vtgctraced(m, e->type) ||
            (e->exprs && (heap==HT_I31 || heap==HT_NONE)));
}

// How many of a module's own globals and tables hold exnrefs (M10), the
// exception heap's roots, and how many are the GC heap's roots, with
// its eager segments (M11).
struct Traced {
    i32 nglobals;
    i32 ntables;
    i32 gcglobals;
    i32 gctables;
    i32 gcspans;
};

static Traced tracedof(swashm_Module *m)
{
    Traced r = {};
    for (i32 i = m->nglobalimports; i < m->nglobals; i++) {
        r.nglobals  += vttraced(m->globals[i].type);
        r.gcglobals += vtgcrooted(m, m->globals[i].type);
    }
    for (i32 i = m->ntableimports; i < m->ntables; i++) {
        r.ntables  += vttraced(m->tables[i].type);
        r.gctables += vtgcrooted(m, m->tables[i].type);
    }
    for (i32 i = 0; i < m->nelems; i++) {
        r.gcspans += eagerseg(m, i);
    }
    return r;
}

// The region the cage takes at a store's first instantiation of a
// module with records (gcinit): its pad and the pad's reserve, with a
// word of slack for aligning the cage's top.
static u64 gcinitbytes()
{
    return GC_PAD + gcreserve(GC_PAD) + 8;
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
    if (m->debug) {
        b = satadd(b, sizeof_(m->debug->nprobes, 1));     // M14: marks
    }
    for (i32 i = m->ntableimports; i < m->ntables; i++) {
        b = satadd(b, sizeof_(m->tables[i].lim.min, sizeof(u64)));
    }
    if (!hooked) {
        for (i32 i = m->nmemimports; i < m->nmems; i++) {
            b = satadd(b, sizeof_(m->mems[i].min, PAGE));
        }
    }
    if (gcmodule(m)) {                      // M11: records, eager words
        b = satadd(b, sizeof_(m->ntypes, sizeof(u32)));
        b = satadd(b, sizeof_(m->nelems, sizeof(u64 *)));
        b = satadd(b, sizeof_(m->nelems, sizeof(i32)));
        for (i32 i = 0; i < m->nelems; i++) {
            if (eagerseg(m, i)) {
                b = satadd(b, sizeof_((u64)m->elems[i].count, sizeof(u64)));
            }
        }
    }
    return b;
}

// An upper bound of the region bytes phase 2 takes, the hooked bases
// excepted (§8.1): planfixed, the traced lists' growth, the types, and
// for a store's first module with records the cage's pad (M11), which
// gcinit takes from the back once phase 2 is done.
static u64 planbytes(swashm_Store *s, swashm_Module *m)
{
    u64    b  = planfixed(m, s->conf.alloc != 0);
    Traced tr = tracedof(m);
    if (tr.nglobals || tr.ntables) {
        b = satadd(b, (u64)exnrootbytes(s, tr.nglobals, tr.ntables));
    }
    if (tr.gcglobals || tr.gctables || tr.gcspans) {
        b = satadd(b, (u64)gcrootbytes(s, tr.gcglobals, tr.gctables,
                                       tr.gcspans));
    }
    if (m->gcrecords && !gccaged(&s->gc) && !s->conf.gcalloc) {
        b = satadd(b, gcinitbytes());   // a hooked cage takes no region
    }
    b = satadd(b, funcgrowbytes(s, m->nfuncs - m->nfuncimports));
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
    b = satadd(b, (u64)gcrootbound(tr.gcglobals, tr.gctables, tr.gcspans));
    b = satadd(b, sizeof_(m->nfuncs - m->nfuncimports,
                          4*sizeof(swashm_Func *)));    // funcs' growth
    if (m->gcrecords) {
        b = satadd(b, gcinitbytes());
    }
    b = satadd(b, sizeof_(m->ntypes, sizeof(CanonType *)));
    if (hooked) {
        b = satadd(b, sizeof_(m->nmems - m->nmemimports, sizeof(u8 *)));
    }
    return satsize(b);
}

// Does a store of config c take m's own memories and tables, by plan's
// SWASHM_LIMIT checks of their initial sizes? For swashm_instancebytes
// and registertype.
static b32 instancefits(swashm_Module *m, swashm_Config *c)
{
    return m->mostpages<=c->mempages && m->mostelems<=c->tableelems &&
           m->mostelems<=0xffffffff;
}

static Plan planrefuse(Plan p, u16 why)
{
    p.r   = whyrefused(why);
    p.why = why;
    return p;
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
    i32 mode = gcmodeof(m);                 // M11: one kind per store
    if (mode && s->gc.mode && s->gc.mode!=mode) {
        p.r = badcall();
        return p;
    }

    // The module's types, as the store has them so far
    Arena *a = &s->region;
    p.map = makeback<CanonType *>(a, m->ntypes);
    if (!p.map) {
        p.r = outcome(SWASHM_OOM);
        return p;
    }
    STEPMARK(steps);
    i64 budget = typebudget(m);
    for (i32 g = 0; g < m->ntypes; g = groupend(m, g)) {
        CanonType *c = canonfind(s, m, g, p.map, &budget);
        if (budget < 0) {
            STEPMOVE(steps, types);
            return planrefuse(p, WHY_COMPLEX);
        }
        for (i32 k = 0; c && g+k<groupend(m, g); k++) {
            p.map[g+k] = s->byid[c->id+(u32)k];
        }
    }
    STEPMOVE(steps, types);

    for (iz i = 0; i < n; i++) {
        Import       *imp = m->imports + i;
        swashm_Extern e   = imports[i];
        b32           ok  = e.kind==imp->kind &&
                            importmatch(s, m, imp, e, p.map);
        if (!ok) {
            p = planrefuse(p, e.kind ? WHY_MISMATCH : WHY_UNKNOWN);
            p.r.import = i;
            return p;
        }
    }

    for (i32 i = m->nmemimports; i < m->nmems; i++) {   // instancefits
        if (m->mems[i].min > s->conf.mempages) {
            return planrefuse(p, WHY_MEMORY);
        } else if (m->mems[i].min > (u64)maxsize()/PAGE) {
            p.r = outcome(SWASHM_OOM);
            return p;
        }
    }
    for (i32 i = m->ntableimports; i < m->ntables; i++) {
        u64 min = m->tables[i].lim.min;     // never 2^32 (§11.4)
        if (min>s->conf.tableelems || min>0xffffffff) {
            return planrefuse(p, WHY_TABLE);
        }
    }
    if (x->stackend-x->r.top < m->constdepth) {
        return planrefuse(p, WHY_STACK);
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

// The slot of m's TypeMap in s: the map, or the null child where it
// would go.
static TypeMap **typemapslot(swashm_Store *s, swashm_Module *m)
{
    WordHash h = hashinit(0x500);
    hashword(&h, (uptr)m);
    hashword(&h, m->typekey[0]);
    TypeMap **t = &s->typemaps;
    for (u64 key = hashdone(&h); *t; key <<= 2) {
        if ((*t)->module==(uptr)m && (*t)->key[0]==m->typekey[0] &&
            (*t)->key[1]==m->typekey[1]) {
            break;
        }
        t = (*t)->child + (key>>62);
    }
    return t;
}

// The header and the map of a TypeMap fit in what one instancebound of
// the module counts for an instance's (planfixed).
static_assert(sizeof(TypeMap) <= sizeof(swashm_Instance));

// Register m's rec groups through typeidx's in s, as instantiating m
// would (plan's lookups and budget, build's additions and GC mode), for
// swashm_storetype and swashm_importtype, and return typeidx's type: 0
// on OOM, for a GC mode the store can't take, a module whose memories or
// tables exceed the config's limits, or past the lookup budget
// (LIMIT's "module too complex"), nothing registered then. A module's
// first call takes its TypeMap, for good, even if s has all of its types.
// Each later one goes on from the last group that the calls registered,
// so together they cost what one for the last type would, and one with
// nothing to register takes nothing. Sized exactly, unlike plan's
// canonbytes: a dry run of the lookups counts only the groups new to s (a
// group that uses a new one is new itself), so each type takes its space
// once, and all of one module's calls fit in one swashm_instancebytes of
// it: canonbound's share, and an instance's own and its type map's.
static CanonType *registertype(swashm_Store *s, swashm_Module *m, i32 typeidx)
{
    i32 mode = gcmodeof(m);
    if ((mode && s->gc.mode && s->gc.mode!=mode) ||
        !instancefits(m, &s->conf)) {
        return 0;                   // no instance could follow
    }

    // The first call's TypeMap: nothing links to it until the end, so a
    // refusal gives its space back
    Arena    *a    = &s->region;
    byte     *mark = a->beg;
    TypeMap **slot = typemapslot(s, m);
    TypeMap  *t    = *slot ? *slot : make<TypeMap>(a);
    if (!*slot) {
        CanonType **types = t ? make<CanonType *>(a, m->ntypes) : 0;
        if (!types) {
            a->beg = mark;
            return 0;
        }
        t->module = (uptr)m;
        t->key[0] = m->typekey[0];
        t->key[1] = m->typekey[1];
        t->types  = types;
        t->budget = typebudget(m);
    }

    CanonType **map    = t->types;
    i64         budget = t->budget;
    i32         last   = m->types[typeidx].group;
    i64         nnew   = 0;
    i64         words  = 0;
    u64         need   = 0;
    for (i32 g = t->done; g <= last; g = groupend(m, g)) {
        CanonType *c = canonfind(s, m, g, map, &budget);
        if (budget < 0) {
            a->beg = mark;
            return 0;
        }
        for (i32 k = 0; g+k < groupend(m, g); k++) {
            DefType *d = m->types + g + k;
            if (c) {
                map[g+k] = s->byid[c->id+(u32)k];
                continue;
            }
            i32 depth = d->super<0 ? 0 : SWASHM_MAXSUBDEPTH;
            nnew++;
            need += (u64)canonsize(1, d->nparams+d->nresults, depth+1);
            words += d->kind==DT_FUNC ? 0 : canonrecwords(d, depth);
        }
    }
    need += (u64)canongrowth(s->ntypes, s->captypes, nnew) +
            canontabfor(s, words, gcmodule(m));
    if (!canontabfits(s, words) ||
        (need && (need>(u64)(a->end - a->beg) || failpoint()))) {
        a->beg = mark;
        return 0;
    }
    for (; t->done <= last; t->done = groupend(m, t->done)) {
        canonadd(s, m, t->done, map);   // found or new, the map filled
    }
    t->budget = budget;
    *slot     = t;
    if (gcmodule(m)) {
        canontab(s);                // the box's record, at least
    }
    if (mode) {
        s->gc.mode = mode;
    }
    return map[typeidx];
}

// The slot of inst's foreign type of this id: its entry's, or the empty
// child where it would go. Two ids part within 32 steps.
static i32 *foreignslot(swashm_Instance *inst, u32 id)
{
    i32 *slot = &inst->foreignroot;
    for (u32 key = id; *slot; key >>= 1) {
        ForeignType *f = inst->foreign + *slot - 1;
        if (inst->types[f->index]->id == id) {
            break;
        }
        slot = f->child + (key & 1);
    }
    return slot;
}

// The first index of store type c in inst's module, if c tells where to
// look: a module's types that no other module and no host registered
// first are where CanonType.index says, in each of its instances. Else -1.
static i32 typehint(swashm_Instance *inst, CanonType *c)
{
    swashm_Module *m = inst->module;
    i32            i = c->index;
    return i>=0 && i<m->ntypes && inst->types[i]==c ? m->types[i].canon : -1;
}

// The first index of store type c in inst's module, or -1, without a
// write or a search of the module: for swashm_moduletypeof.
static i32 typeindex(swashm_Instance *inst, CanonType *c)
{
    i32 i = typehint(inst, c);
    if (i < 0) {
        i32 f = *foreignslot(inst, c->id);
        i = f ? inst->foreign[f-1].index : -1;
    }
    return i;
}

// build has room for a ForeignType in what canonbytes counted for
// registering that type: the store had it already.
static_assert(sizeof(ForeignType) < sizeof(CanonType));

// Phase 2, after the sizing check and the hook: register the types and
// build the instance and its objects. Nothing here can fail.
static swashm_Instance *build(swashm_Store *s, swashm_Module *m,
                              swashm_Extern *imports, Plan *p)
{
    Arena *a = &s->region;
    STEPMARK(steps);
    for (i32 g = 0; g < m->ntypes; g = groupend(m, g)) {
        canonadd(s, m, g, p->map);
    }
    STEPMOVE(steps, types);
    if (gcmodule(m)) {
        canontab(s);                        // the box's record, at least
    }
    if (gcmodeof(m)) {
        s->gc.mode = gcmodeof(m);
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
    if (m->debug) {
        inst->dbgsites = take<u8>(a, m->debug->nprobes);  // M14
    }
    for (i32 i = 0; i < m->ntypes; i++) {
        inst->types[i] = p->map[i];
    }

    // The types that typehint misses, for typeindex
    i32 nforeign = 0;
    for (i32 i = 0; i < m->ntypes; i++) {
        nforeign += m->types[i].canon==i && typehint(inst, inst->types[i])<0;
    }
    inst->foreign = nforeign ? take<ForeignType>(a, nforeign) : 0;
    for (i32 i = 0, n = 0; n < nforeign; i++) {
        if (m->types[i].canon==i && typehint(inst, inst->types[i])<0) {
            inst->foreign[n].index = i;
            *foreignslot(inst, inst->types[i]->id) = ++n;
        }
    }

    if (gcmodule(m)) {
        inst->gcrecs = take<u32>(a, m->ntypes);
        for (i32 i = 0; i < m->ntypes; i++) {
            inst->gcrecs[i] = p->map[i]->gcrec;     // 0: a function type
        }
        inst->elemwords = take<u64 *>(a, m->nelems);
        inst->elemspans = take<i32>(a, m->nelems);
        for (i32 i = 0; i < m->nelems; i++) {
            inst->elemspans[i] = -1;
            if (eagerseg(m, i)) {
                i32  n = m->elems[i].count;
                u64 *w = take<u64>(a, n);
                inst->elemwords[i] = w;
                inst->elemspans[i] = s->gc.nspans;
                b32 ok = gcspan(s, w, n, inst->elemdropped, i); // sized
                affirm(ok);
            }
        }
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

    b32 fok = funcreserve(s, m->nfuncs - nf, 0);    // sized: cannot fail
    affirm(fok);
    swashm_Func *funcs = take<swashm_Func>(a, m->nfuncs - nf);
    for (i32 i = nf; i < m->nfuncs; i++) {
        swashm_Func *f = funcs + (i - nf);
        f->magic = M_FUNC;
        f->type  = inst->types[m->functypes[i]];
        f->store = s;
        f->inst  = inst;
        f->code  = m->codes + (i - nf);
        funcadd(s, f);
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
        } else if (vtgcrooted(m, d->type)) {
            b32 ok = gcroot(s, 0, t);
            affirm(ok);
        }
    }

    swashm_Memory *mems = take<swashm_Memory>(a, m->nmems - nm);
    for (i32 i = nm; i < m->nmems; i++) {
        inst->mems[i] = mems + (i - nm);    // the pages come last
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
        } else if (vtgcrooted(m, m->globals[i].type)) {
            b32 ok = gcroot(s, g, 0);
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

    // The pages last: the last memory's are then the region's newest
    // block, which memgrow extends in place
    for (i32 i = nm; i < m->nmems; i++) {
        if (p->bases) {
            meminit(s, inst->mems[i], m->mems[i], p->bases[i-nm], 1);
        } else {
            u8 *base = takebytes(a, m->mems[i].min*PAGE, 1);
            meminit(s, inst->mems[i], m->mems[i], base, 0);
        }
    }
    return inst;
}


// Constant expressions (§4.4)

enum : i32 { INIT_OOM = -1 };   // a GC allocation found no room (M11)

// The slots a value of storage kind k takes: a v128 two, others one.
static iz gkslots(u8 k)
{
    return k==GK_V128 ? 2 : 1;
}

// Store the value in slots v as a field of storage kind k at p: packed
// integers truncated, any-hierarchy words in 32 bits, a v128 as its
// slots' image, every other kind 8 bytes (§11.8), each in the host's
// byte order, as the handlers read and write them.
static void gcput(u8 *p, u8 k, u64 *v)
{
    switch (k) {
    case GK_I8: {
        u8 b = (u8)v[0];
        xcpy(p, &b, 1);
    } break;
    case GK_I16: {
        u16 h = (u16)v[0];
        xcpy(p, &h, 2);
    } break;
    case GK_I32:
    case GK_ANY: {
        u32 w = (u32)v[0];
        xcpy(p, &w, 4);
    } break;
    case GK_V128:
        xcpy(p, v, 16);
        break;
    default:
        xcpy(p, v, 8);
    }
}

// The box's record (GC_BOXREC): is w, of the any hierarchy, a box, an
// object holding a host externref of 2^30 or more (§11.8), its 8-byte
// word after the header? Words in constant expressions are
// the store's own, but checked anyway.
static b32 gcisbox(swashm_Store *s, u64 w)
{
    GcView *v = &s->gc.view;
    if (!w || w&(GC_GRAIN-1) || w<GC_PAD+GC_HEADER+8 || w>v->ext) {
        return 0;
    }
    GcHeader h = {};
    xcpy(&h, v->top - w, sizeof(h));
    return (h.type & GC_TYPEMASK) == GC_BOXREC;
}

// One GC instruction of a constant expression (M11, §11.8), after its
// 0xFB prefix, on sp[0..n) with cap slots: struct.new, struct.new
// _default, array.new, array.new_default, array.new_fixed, ref.i31,
// any.convert_extern and extern.convert_any. Returns the new n, 0 when
// evaluation stops (a bad index or cap, never in a validated module),
// or INIT_OOM. Objects come from gcnew, which never collects, so the
// words below on the stack stay valid; fields are written over its
// zeros.
static iz evalgc(swashm_Instance *inst, Reader *r, u64 *sp, iz n, iz cap)
{
    swashm_Module *m  = inst->module;
    swashm_Store  *s  = inst->store;
    u32            op = readu32(r);
    if (op==0x1a || op==0x1b || op==0x1c) {
        if (n < 1) return 0;
        u64 w = sp[n-1];
        switch (op) {
        case 0x1a:                          // any.convert_extern
            if (w >= (u64)1<<32) {          // too wide: boxed
                u32 b = gcnew(s, GC_BOXREC, 0);
                if (!b) return INIT_OOM;
                xcpy(s->gc.view.top - b + GC_HEADER, &w, 8);
                w = b;
            }
            break;
        case 0x1b:                          // extern.convert_any
            if (gcisbox(s, w)) {
                xcpy(&w, s->gc.view.top - w + GC_HEADER, 8);
            }
            break;
        case 0x1c:                          // ref.i31
            w = (u32)w<<1 | 1;
            break;
        }
        sp[n-1] = w;
        return n;
    }

    u32 t = readu32(r);
    if (r->err->status || t>=(u32)m->ntypes || !inst->gcrecs[t]) {
        return 0;
    }
    DefType *d   = m->types + t;
    u32      rec = inst->gcrecs[t];
    switch (op) {
    case 0x00:                              // struct.new
    case 0x01: {                            // struct.new_default
        if (d->kind != DT_STRUCT) return 0;
        iz need = 0;
        for (i32 i = 0; op==0x00 && i<d->nparams; i++) {
            STEPS(1);
            need += gkslots(d->fields[i].kind);
        }
        if (n<need || cap-(n-need)<1) return 0;
        u32 w = gcnew(s, rec, 0);
        if (!w) return INIT_OOM;
        u64 *v = sp + n - need;
        for (i32 i = 0; op==0x00 && i<d->nparams; i++) {
            STEPS(1);
            FieldType *f = d->fields + i;
            gcput(s->gc.view.top - w + f->off, f->kind, v);
            v += gkslots(f->kind);
        }
        n -= need;
        sp[n++] = w;
        return n;
    }
    case 0x06:                              // array.new
    case 0x07:                              // array.new_default
    case 0x08: {                            // array.new_fixed
        if (d->kind!=DT_ARRAY || d->nparams!=1) return 0;
        u8  k    = d->fields[0].kind;
        iz  es   = gksizes[k];
        iz  vs   = gkslots(k);
        u32 len  = 0;
        iz  need = 0;                       // value slots popped
        if (op == 0x08) {
            len  = readu32(r);
            if (r->err->status || len>(u64)n/(u64)vs) return 0;
            need = (iz)len * vs;
        } else {
            if (n < 1+(op==0x06 ? vs : 0)) return 0;
            len  = (u32)sp[--n];
            need = op==0x06 ? vs : 0;
        }
        if (cap-(n-need) < 1) return 0;
        u32 w = gcnew(s, rec, len);
        if (!w) return INIT_OOM;
        u8  *p = s->gc.view.top - w + GC_ARRAYHEADER;
        u64 *v = sp + n - need;
        for (u32 i = 0; op!=0x07 && i<len; i++) {
            STEPS(1);
            gcput(p + (iz)i*es, k, op==0x06 ? v : v+(iz)i*vs);
        }
        n -= need;
        sp[n++] = w;
        return n;
    }
    }
    return 0;
}

// Evaluate a validated constant expression on the slots at sp, at most
// cap of them: the value is left in sp[0], and sp[1] for a v128. Returns
// the slots the value takes, or 0 if evaluation stopped rather than pass
// cap or follow a bad index. Integer arithmetic (3.0 extended constants)
// wraps, so nothing traps. A GC module's expressions may allocate
// (evalgc), which returns INIT_OOM when the region has no room.
static iz evalconst(swashm_Instance *inst, ConstExpr e, u64 *sp, iz cap)
{
    swashm_Module *m   = inst->module;
    Err            err = {};
    Reader         r   = {e.beg, e.beg+e.len, e.beg, &err};
    iz             n   = 0;
    while (!err.status && r.beg<r.end) {
        STEPS(1);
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
        case 0xfb:                          // GC (M11)
            if (!gcmodule(m)) return 0;
            n = evalgc(inst, &r, sp, n, cap);
            if (n <= 0) return n;
            break;
        default:
            return 0;
        }
    }
    return 0;
}

// The word an element segment item stands for (§8.3), but ITEM_EXPR's
// (evalitem).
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

// Item k of segment e evaluated, for an eager segment (M11): ITEM_EXPR
// through evalconst, which may allocate, the others as itemword. ok is
// 0 when an allocation found no room.
struct ItemWord {
    u64 w;
    b32 ok;
};

static ItemWord evalitem(swashm_Instance *inst, ElemSeg *e, i32 k, u64 *sp,
                         iz cap)
{
    ItemWord r  = {};
    ElemItem it = e->items[k];
    r.ok = 1;
    if (it.op != ITEM_EXPR) {
        r.w = itemword(inst, it);
    } else if (it.index < (u32)e->count) {
        iz n = evalconst(inst, e->exprs[it.index], sp, cap);
        r.ok = n != INIT_OOM;
        r.w  = n>0 ? sp[0] : 0;
    }
    return r;
}


// Phases 3 and 4

// Phase 3: the globals, in order, each seeing those before it (with
// EXTCONST or GC; else only the imported ones). Then the table initializers
// (3.0), which validation lets see only the imported globals. Neither
// traps: phase 1 checked that m->constdepth slots fit above x->r.top.
// An initializer is evaluated once for all of its table's elements, as
// the spec's instantiation does: for a GC initializer (M11) every
// element names the one object, and the passive segments rely on it
// for function references (§8.3, §11.6). Returns 0, or INIT_OOM when a
// GC allocation found no room, the rest left zero.
static i32 initglobals(swashm_Exec *x, swashm_Instance *inst)
{
    swashm_Module *m   = inst->module;
    u64           *sp  = x->r.top;
    iz             cap = x->stackend - sp;
    for (i32 i = m->nglobalimports; i < m->nglobals; i++) {
        STEPS(1);
        swashm_Global *g = inst->globals[i];
        iz             k = evalconst(inst, m->globals[i].init, sp, cap);
        if (k == INIT_OOM) {
            return INIT_OOM;
        }
        g->val[0] = k>=1 ? sp[0] : 0;
        g->val[1] = k>=2 ? sp[1] : 0;
        if (gcisyoung(&inst->store->gc, g->val[0])) {
            gcremember(inst->store, g, 0);      // M12: the barrier
        }
    }
    for (i32 i = m->ntableimports; i < m->ntables; i++) {
        STEPS(1);
        TableDef *d = m->tables + i;
        if (d->init.len) {
            swashm_Table *t = inst->tables[i];
            iz            k = evalconst(inst, d->init, sp, cap);
            if (k == INIT_OOM) {
                return INIT_OOM;
            }
            u64 w = k ? sp[0] : 0;
            for (u64 j = 0; j < t->size; j++) {
                STEPS(1);
                t->elems[j] = w;
            }
            if (t->size && gcisyoung(&inst->store->gc, w)) {
                gcremember(inst->store, 0, t);  // M12: the barrier
            }
        }
    }
    return 0;
}

// Phase 4's segments: a GC module's eager segments evaluated, each item
// once, in order (M11); then the active element segments in order, then
// the declarative ones are dropped, then the active data segments, each
// into its own table or memory (M7: any of them), its offset of that
// one's address type, u64 for i64. An applied eager segment's span
// drops with it (its drop bit, gcspan). Returns a trap code, INIT_OOM, or 0, with
// everything before a trap written.
static i32 applysegments(swashm_Exec *x, swashm_Instance *inst)
{
    swashm_Module *m   = inst->module;
    u64           *sp  = x->r.top;
    iz             cap = x->stackend - sp;
    for (i32 i = 0; inst->elemwords && i<m->nelems; i++) {
        STEPS(1);
        u64 *words = inst->elemwords[i];
        for (i32 k = 0; words && k<m->elems[i].count; k++) {
            STEPS(1);
            ItemWord w = evalitem(inst, m->elems+i, k, sp, cap);
            if (!w.ok) {
                return INIT_OOM;
            }
            words[k] = w.w;
        }
    }

    for (i32 i = 0; i < m->nelems; i++) {
        STEPS(1);
        ElemSeg *e     = m->elems + i;
        u64     *words = inst->elemwords ? inst->elemwords[i] : 0;
        if (e->mode != SEG_ACTIVE) {
            continue;
        }
        u64 off = evalconst(inst, e->offset, sp, cap) ? sp[0] : 0;
        off = tableaddr(m, e->table)==VT_I64 ? off : (u32)off;
        swashm_Table *t   = inst->tables[e->table];
        if ((u64)e->count > t->size || off > t->size-(u64)e->count) {
            return SWASHM_TRAP_TABLE;
        }
        b32 young = 0;
        for (i32 k = 0; k < e->count; k++) {
            STEPS(1);
            u64 w = words ? words[k] : itemword(inst, e->items[k]);
            t->elems[off+(u64)k] = w;
            young |= gcisyoung(&inst->store->gc, w);
        }
        if (young) {                            // M12: the barrier, for an
            gcremember(inst->store, 0, t);      //   imported table
        }
        dropbit(inst->elemdropped, i);          // unroots its span too
    }
    for (i32 i = 0; i < m->nelems; i++) {
        STEPS(1);
        if (m->elems[i].mode == SEG_DECLARATIVE) {
            dropbit(inst->elemdropped, i);
        }
    }

    for (i32 i = 0; i < m->ndatas; i++) {
        STEPS(1);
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
// startmsg is the trap's message, empty for a status that stays.
static swashm_Str startmsg(i32 st)
{
    switch (st) {
    case SWASHM_OOM:
        return swashm_str("out of memory in the start function");
    case SWASHM_MALFORMED:
    case SWASHM_INVALID:
    case SWASHM_LIMIT:
    case SWASHM_LINKERR:
    case SWASHM_BADCALL:
        return swashm_str("host function passed on a status in a start "
                          "function");
    }
    return swashm_Str{};
}

static i32 startstatus(swashm_Exec *x, i32 st)
{
    swashm_Str msg = startmsg(st);
    if (!msg.len) {
        return st;
    }
    x->trap       = SWASHM_TRAP_HOST;
    x->why        = 0;
    x->stopstatus = SWASHM_TRAP;        // so a host passing it on keeps it
    hostmsg(x, msg);
    return SWASHM_TRAP;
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
    i32              depth = x->startdepth;
    x->starting   = inst;
    x->startdepth = x->depth + 1;
    i32 st = startstatus(x, invoke(x, inst->funcs[m->start], x->r.top));
    swashm_Result r = runresult(x, st);
    r.instance = inst;
    if (x->state != EXEC_SUSPENDED) {
        x->starting   = outer;
        x->startdepth = depth;
        inst->state   = st==SWASHM_OK ? SWASHM_READY : SWASHM_FAILED;
    }
    return r;
}

// How far the front of s's region and its GC heap reach, summed: what
// this grows by was taken (§9.5's took).
[[maybe_unused]] static i64 instancetaken(swashm_Store *s)
{
    return (i64)(uptr)s->region.beg + (i64)s->gc.view.ext;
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
    STEPMARK(steps);                        // no fuel pays for this (§9.5)
    Plan p = plan(x, m, imports, n);        // phase 1: read-only
    STEPMOVE(steps, init);
    if (p.r.status) {
        a->end = end;
        if (p.r.status != SWASHM_BADCALL) {     // misuse changes nothing
            refused(x, p.r.status);
            x->why = p.why;             // a host may pass it on
        }
        return p.r;
    }

    // Phase 2: one check decides OOM, then the hook, then the objects
    u64 avail = (u64)(a->end - a->beg);
    if (p.bytes>avail || failpoint()) {
        a->end = end;
        return outcome(refused(x, SWASHM_OOM));
    }
    for (i32 i = m->nmemimports; p.bases && i < m->nmems; i++) {
        p.bases[i-m->nmemimports] = hooknew(s, m->mems[i]);
        if (!p.bases[i-m->nmemimports]) {
            for (i32 k = m->nmemimports; k < i; k++) {
                hookfree(s, p.bases[k-m->nmemimports], m->mems[k]);
            }
            a->end = end;
            return outcome(refused(x, SWASHM_OOM));
        }
    }
    if (m->gcrecords && s->conf.gcalloc && !gcinit(s)) {
        // A hooked cage, made before anything changes: its hook may refuse
        for (i32 k = m->nmemimports; p.bases && k < m->nmems; k++) {
            hookfree(s, p.bases[k-m->nmemimports], m->mems[k]);
        }
        a->end = end;
        return outcome(refused(x, SWASHM_OOM));
    }
    STEPADD(took, -instancetaken(s));
    swashm_Instance *inst = build(s, m, imports, &p);
    a->end = end;
    if (m->gcrecords) {                     // M11: the back borrow closed
        b32 ok = gcinit(s);                 // sized, or hooked: can't fail
        affirm(ok);
    }

    forget(x);                              // a trap has no frames
    i32 trap = initglobals(x, inst);        // phase 3: only GC's OOM
    if (!trap) {
        trap = applysegments(x, inst);      // phase 4: visible
    }
    STEPMOVE(steps, init);
    STEPADD(took, instancetaken(s));
    if (trap) {
        inst->state = SWASHM_FAILED;
        x->trap     = trap;                 // a host may pass it on
        if (trap == INIT_OOM) {
            x->trap = SWASHM_TRAP_HOST;
            hostmsg(x, cstr("out of memory in an initializer"));
        }
        swashm_Result r = runresult(x, SWASHM_TRAP);
        r.instance = inst;
        return r;
    }
    return runstart(x, inst);
}
