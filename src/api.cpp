// api.cpp: the extern "C" functions of swashm.h: argument checks, results
//
// Each public function checks its arguments (§2.1: magic words, the
// owning store, counts, types, the exec's state, reference words), then
// calls into the files that do the work. store.cpp holds the store,
// exec and object constructors; this file the calls, the linker, object
// access and backtraces. Misuse is SWASHM_BADCALL, or 0, -1 or a zero
// kind or type where a function returns no status.
//
// invoke is the one way into run() from the host side (§12.3). A call
// writes its arguments at x->r.top and runs an activation from the
// exec's stub (§7.3). From a host function the call is nested: the
// outer activation's registers go to x->acts and come back when the
// nested one ends, whatever its outcome (§7.4). Only a stop in the
// bottom activation suspends the exec, for swashm_resume; every other
// outcome discards the activation's frames by restoring the registers.
// The exec's stop snapshot, for backtraces, is taken at every outcome
// but OK, except that a host function passing on the status of its last
// nested call, which failed, keeps the nested call's (§7.6), and dropped
// by a call or instantiation that fails before it runs (refused). Calls
// into a store from its swashm_Alloc hook are misuse (store.cpp's
// hookcall).
// Owners: M1 reader (loading and module introspection), M2 embed (the
// rest); M10 embed the exception functions, tags in introspection, and
// x->exn's and x->rethrow's rules in invoke, enter and swashm_resume;
// M11 embed the GC functions and the cage's view in enter.
//
// This is free and unencumbered software released into the public domain.

static b32 isstop(i32 st)
{
    return st==SWASHM_OUTOFFUEL || st==SWASHM_INTERRUPTED ||
           st==SWASHM_YIELDED || st==SWASHM_DEBUGSTOP;
}

// run(), and what x then still owes for collections (x->debt). The op
// that needed one pays for it with its own charge, but only if it goes
// on: not when there is no room even so, too little fuel, or an interrupt
// pending. Wasm may go on all the same, though, since a host function can
// swallow the status of a call that it made, on this exec or another, and
// have it made again, each time with a whole collection. So the debt is
// paid here, whatever the status and whoever made the call, as far as the
// fuel goes. Past that a stop keeps it for its resume, but nothing resumes
// a nested call, and Wasm may go on below it with fuel that the host
// brings later. So what a nested call can't pay, the exec owes (x->owed):
// the next fuel goes there first (payowed). It owes a collection where a
// host function returns too, from the start (exnhostret). The outermost
// call's end drops what is owed then, since no other call ought to pay it.
// Before that no host function is called while x owes (hostowes).
//
// One that finds no room has nothing to resume, yet it may have to stop
// too: if it paid only what one of several small grants has left, fuel
// would depend on the grants. So in the bottom activation, where a stop
// can be resumed, it is out of fuel first, with x->noroom set. Then a
// resume doesn't run anything, but pays the rest and gets the
// SWASHM_OOM.
//
// Nor does a resume rerun a host function whose throw stopped (x->rethrow,
// unwind). The throw goes on first, and run() from where it lands.
static i32 runpay(swashm_Exec *x)
{
    i32 st = SWASHM_OK;
    if (__builtin_expect(x->noroom | x->rethrow, 0)) {
        x->rethrow = 0;
        st = x->noroom ? SWASHM_OOM : unwind(x, UW_HOST);
        if (st == SWASHM_OK) {
            x->resumehost = 0;              // as run()'s unwinding exit
            x->resumeip   = 0;
        }
    }
    if (st == SWASHM_OK) {
        st = run(x, 0);
    }
    if (x->uncalled) {                      // as at a charge: no host
        x->uncalled   = 0;                  //   function ran, so none is
        x->resumehost = 0;                  //   innermost, nor told that
        x->resumeip   = 0;                  //   it is resumed
    }
    if (st==SWASHM_OK || !x->debt) {
        return st;
    }
    if (x->depth > 1) {
        x->need -= x->debt;                 // a part of it, if st has one
        x->owed += x->debt;
        addhad(x, x->debt);
        x->debt  = 0;
        payowed(x);
        return st;
    }
    i64 n = x->debt<x->fuel ? x->debt : x->fuel;
    x->fuel -= n;
    x->debt -= n;
    STEPADD(debt, -n);
    x->noroom = 0;
    if (st == SWASHM_OUTOFFUEL) {
        x->need -= n;                       // the debt is a part of it
    } else if (st==SWASHM_OOM && x->debt) {
        x->noroom = 1;
        x->need   = x->debt;
        st        = SWASHM_OUTOFFUEL;
    }
    return st;
}

// Run activation d of x from x->r, then settle it. A stop in the bottom
// activation suspends the exec with x->r as run() left it. Anything else
// ends the activation: back to the outer activation's registers, or to
// the idle base, which discards the frames.
//
// The stop snapshot: when a host function's status ends the activation
// (hoststatus sets x->resumehost), the snapshot's target is that host
// function, the innermost frame. If it passed on the status of its last
// nested call, which failed, callhost left that call's deeper snapshot,
// which stays: the stack the failure came from (§7.6). Not when st is
// another status: a nested call's exception, passed on, whose rethrow at
// the call the fuel can't pay or an interrupt stops. Any activation that
// ends OK drops the snapshot, so a failure a host function swallowed
// never shows under a later one, and so do the host function's own
// failures (hostfailed) and calls that never ran (refused), whose status
// may be the swallowed one's. A nested activation's stop can never be
// resumed, so its resume marker goes with it. A host function's throw that
// stops in the bottom activation (x->rethrow) goes on when resumed, and if
// nothing catches the exception, the snapshot is again where it came from:
// until then x->thrown keeps a nested call's.
//
// The GC cage's state (M11, GcView) is the exec's while run() runs:
// gcenter copies the store's in, since a collection, growth or new type
// may have changed it since this exec last ran, and gcleave copies it
// back for the store's other execs and the host.
static i32 enter(swashm_Exec *x, i32 d)
{
    swashm_Store *s = x->store;
    STEPENTER;
    x->state = EXEC_RUNNING;
    x->depth = d + 1;
    s->depth++;
    gcenter(x);
    i32 st = runpay(x);
    if (x->dbghook || st==DBG_PROBE) {
        st = dbgrun(x, st);         // M14: events out of run()
    }
    if (x->dbgabort) {
        // M14: an abort a host function swallowed, and no charge or site
        // since its return that would have ended this activation
        st = SWASHM_INTERRUPTED;
    }
    gcleave(x);
    s->depth--;
    swashm_Func *from = x->resumehost;
    if (st!=SWASHM_OK && (!from || x->stopdepth<=d+1 ||
                          x->stopstatus!=st)) {
        if (x->rethrow) {
            b32 nested = x->stopdepth>1 && x->stopstatus==SWASHM_EXCEPTION;
            x->thrown      = x->stop;
            x->throwndepth = nested ? x->stopdepth : 0;
        }
        x->stop        = x->r;
        x->stop.target = from ? from : x->r.target;
        x->stopdepth   = d + 1;
        x->stopstatus  = st;
    }
    if (st == SWASHM_OK) {
        x->stopdepth = 0;           // a nested failure some host swallowed
    }
    if (st != SWASHM_TRAP) {        // and its trap, need, reason or
        x->trap   = 0;              //   exception, which a bare status from
        x->msglen = 0;              //   the host function that made this
    }                               //   call would pass on
    if (st != SWASHM_OUTOFFUEL) {
        x->need = 0;
    }
    if (x->why && whyrefused(x->why).status!=st) {
        x->why = 0;
    }
    x->exnpend = st == SWASHM_EXCEPTION;    // x->exn stays, as in forget
    if (!d && isstop(st) && !x->dbgabort) {
        x->state = EXEC_SUSPENDED;
        x->depth = 0;
    } else if (d) {
        x->r          = x->acts[d-1].outer;
        x->had        = x->acts[d-1].had;
        x->gc.ext     = 0;          // M12: no view: callhostfn enters
        x->depth      = d;
        x->resumehost = 0;
        x->resumeip   = 0;
    } else {
        execreset(x);
        x->state = EXEC_IDLE;
    }
    if (x->state!=EXEC_SUSPENDED || st!=SWASHM_DEBUGSTOP) {
        x->dbgpast = 0;             // only a debug stop resumes past a site
    }
    if (x->dbgabort | x->dbgbound) {
        dbgsettle(x, d);
    }
    STEPLEAVE;
    return st;
}

// Call f on x with arguments in args, which also receives the results
// (the swashm_Call slot encoding). args is x->r.top, with room for the
// arguments and results. x->r.inst starts as f->inst, or for a host
// function &store->hostinst. Running again ends the life of the last
// uncaught exception (x->exn, swashm_Result.exn; M10). An outermost call
// of a Wasm function, nothing running in the store, first collects the
// exceptions the host made and dropped once they pass the threshold
// (exnsettle, §3.8). Not of a host function: no Wasm runs, and the
// host's words live until it does (swashm.h).
static i32 invoke(swashm_Exec *x, swashm_Func *f, u64 *args)
{
    swashm_Store *s = x->store;
    if (s->depth >= s->conf.reentry) {
        return refused(x, SWASHM_EXHAUSTED);
    }
    i32 d = x->depth;
    if (d) {
        x->acts[d-1].outer = x->r;
        x->acts[d-1].host  = x->r.target;   // callhost's f (§7.4)
        x->acts[d-1].had   = x->had;
    }
    x->r.ip       = x->stub;
    x->r.fp       = args;
    x->r.inst     = f->host ? &s->hostinst : f->inst;
    x->r.top      = args;
    x->r.target   = f;
    x->r.results  = 0;
    x->r.rawslots = 0;
    x->r.nresults = 0;
    x->resumehost = 0;
    x->resumeip   = 0;
    x->trap       = 0;
    x->msglen     = 0;
    x->why        = 0;
    x->need       = 0;
    x->exn        = 0;
    x->stopdepth  = 0;              // the last failure is this call's
    if (!d && !s->depth && !f->host) {
        exnsettle(s, f->type, args);
    }
    return enter(x, d);
}


// Status and traps

}   // namespace swashm_internal
swashm_Str swashm_statusname(int status)
{
    using namespace swashm_internal;
    switch (status) {
    case SWASHM_OK:          return swashm_str("ok");
    case SWASHM_MALFORMED:   return swashm_str("malformed module");
    case SWASHM_INVALID:     return swashm_str("invalid module");
    case SWASHM_LIMIT:       return swashm_str("implementation limit");
    case SWASHM_OOM:         return swashm_str("out of memory");
    case SWASHM_LINKERR:     return swashm_str("link error");
    case SWASHM_TRAP:        return swashm_str("trap");
    case SWASHM_EXCEPTION:   return swashm_str("uncaught exception");
    case SWASHM_EXHAUSTED:   return swashm_str("call stack exhausted");
    case SWASHM_OUTOFFUEL:   return swashm_str("out of fuel");
    case SWASHM_INTERRUPTED: return swashm_str("interrupted");
    case SWASHM_YIELDED:     return swashm_str("yielded");
    case SWASHM_DEBUGSTOP:   return swashm_str("debug stop");
    case SWASHM_BADCALL:     return swashm_str("bad call");
    }
    return swashm_str("unknown status");
}


// Loading (M1 reader)

swashm_Load swashm_load(swashm_Arena *perm, swashm_Arena scratch,
                        swashm_Str wasm, swashm_LoadConfig *config)
{
    using namespace swashm_internal;
    swashm_LoadConfig conf = {};
    if (config) {
        conf = *config;
    }
    Arena p = {};                   // a null or inverted perm is empty
    if (perm && perm->beg && perm->beg<=perm->end) {
        p = Arena{perm->beg, perm->end};
    }
    Arena s = {};                   // likewise scratch, which then comes
    if (scratch.beg && scratch.beg<scratch.end) {   // from perm's back
        s = Arena{scratch.beg, scratch.end};
    }
    if (wasm.len<0 || (!wasm.data && wasm.len)) {
        wasm = swashm_Str{};        // no input: "unexpected end"
    }
    swashm_Load r = loadmodule(&p, s, wasm, conf);
    if (perm && r.status==SWASHM_OK) {
        perm->beg = p.beg;          // so a failed load leaves *perm as it
    }                               //   was by construction
    return r;
}
namespace swashm_internal {


// Module introspection (M1 reader)

static b32 ismodule(swashm_Module *m)
{
    return m && m->magic==M_MODULE;
}

// A module's value type in the public encoding, concrete indexes
// module-relative.
static swashm_Type porttype(ValType t)
{
    return cvpublic((u64)vtindex(t)<<CV_INDEX | (t & (0xff | VT_NULLABLE)));
}

// A function type's signature, lent from its DefType.
static swashm_Signature typesig(swashm_Module *m, u64 typeidx)
{
    swashm_Signature s = {};
    if (typeidx < (u64)m->ntypes && m->types[typeidx].kind==DT_FUNC) {
        DefType *t = m->types + typeidx;
        s.nparams  = t->nparams;
        s.nresults = t->nresults;
        s.params   = t->nparams  ? t->sig : 0;
        s.results  = t->nresults ? t->sig+t->nparams : 0;
    }
    return s;
}

// The type of an extern of the module: for a function or a tag (M10)
// its type index, otherwise its index among the tables, memories or
// globals.
static swashm_ExternType externof(swashm_Module *m, i32 kind, u32 index)
{
    swashm_ExternType t = {};
    t.kind = kind;
    switch (kind) {
    case SWASHM_EXTERN_FUNC:
    case SWASHM_EXTERN_TAG:
        t.sig = typesig(m, index);
        break;
    case SWASHM_EXTERN_TABLE: {
        TableDef *tab = m->tables + index;
        t.type  = porttype(tab->type);
        t.flags = (i32)(tab->lim.flags & (SWASHM_HASMAX | SWASHM_ADDR64));
        t.min   = tab->lim.min;
        t.max   = tab->lim.max;
    } break;
    case SWASHM_EXTERN_MEMORY: {
        Limits *lim = m->mems + index;
        t.flags = (i32)(lim->flags & (SWASHM_HASMAX | SWASHM_ADDR64));
        t.min   = lim->min;
        t.max   = lim->max;
    } break;
    case SWASHM_EXTERN_GLOBAL: {
        GlobalDef *g = m->globals + index;
        t.type  = porttype(g->type);
        t.flags = g->mut ? SWASHM_MUTABLE : 0;
    } break;
    }
    return t;
}

// A port's type index: a function's or tag's, else -1.
static swashm_Size porttypeidx(i32 kind, u32 index)
{
    b32 typed = kind==SWASHM_EXTERN_FUNC || kind==SWASHM_EXTERN_TAG;
    return typed ? (swashm_Size)index : -1;
}

}   // namespace swashm_internal
swashm_Size swashm_importcount(swashm_Module *m)
{
    using namespace swashm_internal;
    return ismodule(m) ? m->nimports : 0;
}

swashm_Port swashm_importinfo(swashm_Module *m, swashm_Size i)
{
    using namespace swashm_internal;
    swashm_Port p = {};
    if (ismodule(m) && i>=0 && i<m->nimports) {
        Import *imp = m->imports + i;
        p.module  = imp->module;
        p.name    = imp->name;
        p.type    = externof(m, imp->kind, imp->index);
        p.typeidx = porttypeidx(imp->kind, imp->index);
    }
    return p;
}

swashm_Size swashm_exportcount(swashm_Module *m)
{
    using namespace swashm_internal;
    return ismodule(m) ? m->nexports : 0;
}

swashm_Port swashm_exportinfo(swashm_Module *m, swashm_Size i)
{
    using namespace swashm_internal;
    swashm_Port p = {};
    if (ismodule(m) && i>=0 && i<m->nexports) {
        Export *e = m->exports + i;
        u32     x = e->index;
        switch (e->kind) {
        case SWASHM_EXTERN_FUNC: x = m->functypes[x];  break;
        case SWASHM_EXTERN_TAG:  x = m->tagtypes[x];   break;
        }
        p.name    = e->name;
        p.type    = externof(m, e->kind, x);
        p.typeidx = porttypeidx(e->kind, x);
    }
    return p;
}

swashm_Size swashm_exportindex(swashm_Module *m, swashm_Str name)
{
    using namespace swashm_internal;
    if (!ismodule(m) || name.len<0 || (!name.data && name.len)) {
        return -1;
    }
    i32 lo = 0;
    i32 hi = m->nexports;
    while (lo < hi) {
        i32 mid = lo + (hi - lo)/2;
        i32 x   = m->byname[mid];
        i32 c   = strorder(m->exports[x].name, name);
        if (!c) {
            return x;
        } else if (c < 0) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return -1;
}

swashm_Signature swashm_modulesig(swashm_Module *m, swashm_Size typeidx)
{
    using namespace swashm_internal;
    if (!ismodule(m) || typeidx<0) {
        return swashm_Signature{};
    }
    return typesig(m, (u64)typeidx);
}

swashm_TypeInfo swashm_moduletype(swashm_Module *m, swashm_Size typeidx)
{
    using namespace swashm_internal;
    swashm_TypeInfo r = {};
    if (!ismodule(m) || typeidx<0 || typeidx>=(swashm_Size)m->ntypes) {
        return r;
    }
    DefType *d = m->types + typeidx;
    r.final  = d->final;
    r.ngroup = d->ngroup;
    r.super  = d->super;
    switch (d->kind) {
    case DT_FUNC:
        r.kind = SWASHM_DEF_FUNC;
        break;
    case DT_STRUCT:
        r.kind    = SWASHM_DEF_STRUCT;
        r.nfields = d->nparams;
        break;
    case DT_ARRAY:
        r.kind = SWASHM_DEF_ARRAY;
        r.mut  = d->fields[0].mut;
        r.elem = porttype(d->fields[0].type);   // packed codes pass as is
        break;
    }
    return r;
}

swashm_Type swashm_storetype(swashm_Store *s, swashm_Module *m,
                             swashm_Size typeidx, int nullable)
{
    using namespace swashm_internal;
    if (!isstore(s) || !m || m->magic!=M_MODULE || typeidx<0 ||
        typeidx>=(swashm_Size)m->ntypes) {
        return 0;
    }
    CanonType *t = registertype(s, m, (i32)typeidx);
    if (!t) {
        return 0;
    }
    u64 cv = VT_CONCRETE | (u64)t->id<<CV_INDEX;
    return cvpublic(nullable ? cv|VT_NULLABLE : cv);
}

swashm_Type swashm_instancetype(swashm_Instance *inst, swashm_Size typeidx,
                                int nullable)
{
    using namespace swashm_internal;
    if (!isinstance(inst) || typeidx<0 ||
        typeidx>=(swashm_Size)inst->module->ntypes) {
        return 0;
    }
    u64 cv = VT_CONCRETE | (u64)inst->types[typeidx]->id<<CV_INDEX;
    return cvpublic(nullable ? cv|VT_NULLABLE : cv);
}

swashm_FuncType *swashm_importtype(swashm_Store *s, swashm_Module *m,
                                   swashm_Size i)
{
    using namespace swashm_internal;
    if (!isstore(s) || !m || m->magic!=M_MODULE || i<0 ||
        i>=(swashm_Size)m->nimports) {
        return 0;
    }
    Import *imp = m->imports + i;
    if (imp->kind!=SWASHM_EXTERN_FUNC && imp->kind!=SWASHM_EXTERN_TAG) {
        return 0;
    }
    return (swashm_FuncType *)registertype(s, m, (i32)imp->index);
}

swashm_Size swashm_customcount(swashm_Module *m)
{
    using namespace swashm_internal;
    return ismodule(m) ? m->ncustoms : 0;
}

swashm_Custom swashm_customat(swashm_Module *m, swashm_Size i)
{
    using namespace swashm_internal;
    if (!ismodule(m) || i<0 || i>=m->ncustoms) {
        return swashm_Custom{};
    }
    return m->customs[i];
}


// Instantiation and linking (M2 embed)

swashm_Result swashm_instantiate(swashm_Exec *x, swashm_Module *m,
                                 swashm_Extern *imports, swashm_Size n)
{
    using namespace swashm_internal;
    return instantiate(x, m, imports, n);
}

swashm_Size swashm_instancebytes(swashm_Module *m, swashm_Config *config)
{
    using namespace swashm_internal;
    StoreConf sc = storeconf(config);
    if (!m || m->magic!=M_MODULE || !sc.ok || !instancefits(m, &sc.c)) {
        return -1;
    }
    return instancebound(m, sc.c.alloc != 0);
}
namespace swashm_internal {

static b32 islinker(swashm_Linker *l)
{
    return l && l->magic==M_LINKER && isstore(l->store);
}

static void hashstr(WordHash *h, swashm_Str s)
{
    hashword(h, (u64)s.len);
    u64 w = 0;
    for (iz i = 0; i < s.len; i++) {
        w = w<<8 | s.data[i];
        if ((i&7)==7 || i==s.len-1) {
            hashword(h, w);
            w = 0;
        }
    }
}

static u64 linkhash(swashm_Str module, swashm_Str name)
{
    WordHash h = hashinit(0x300);
    hashstr(&h, module);
    hashstr(&h, name);
    return hashdone(&h);
}

// The trie slot of (module, name): its entry, or the null child where
// it would go.
static LinkEntry **linkslot(swashm_Linker *l, swashm_Str module,
                            swashm_Str name)
{
    LinkEntry **e = &l->root;
    for (u64 h = linkhash(module, name); *e; h <<= 2) {
        if (streq((*e)->module, module) && streq((*e)->name, name)) {
            return e;
        }
        e = (*e)->child + (h>>62);
    }
    return e;
}

}   // namespace swashm_internal
swashm_Linker *swashm_newlinker(swashm_Store *s)
{
    using namespace swashm_internal;
    if (!isstore(s)) {
        return 0;
    }
    swashm_Linker *l = make<swashm_Linker>(&s->region);
    if (l) {
        l->magic = M_LINKER;
        l->store = s;
    }
    return l;
}

// newlinker, then swashm_define's entry and copied names per new name
// (§3.8): store.cpp's objbytes, as for the other constructors.
swashm_Size swashm_linkerbytes(swashm_Size entries, swashm_Size namebytes)
{
    using namespace swashm_internal;
    if (entries<0 || namebytes<0) {
        return -1;
    }
    u64 r = objbytes(1, sizeof(swashm_Linker), alignof(swashm_Linker));
    r = satadd(r, satmul((u64)entries, objbytes(1, sizeof(LinkEntry),
                                                alignof(LinkEntry))));
    return satsize(satadd(r, (u64)namebytes));
}

int swashm_define(swashm_Linker *l, swashm_Str module, swashm_Str name,
                  swashm_Extern e)
{
    using namespace swashm_internal;
    if (!islinker(l) || !strok(module) || !strok(name) ||
        !externok(l->store, e)) {
        return SWASHM_BADCALL;
    }
    LinkEntry **slot = linkslot(l, module, name);
    if (*slot) {
        (*slot)->ext = e;
        return SWASHM_OK;
    }

    Arena     *a    = &l->store->region;      // nothing links in until
    byte      *mark = a->beg;                 //   the end, so a failure
    LinkEntry *n    = make<LinkEntry>(a);     //   gives the space back
    Clone      mod  = n ? clone(a, module) : Clone{};
    Clone      nam  = mod.ok ? clone(a, name) : Clone{};
    if (!nam.ok) {
        a->beg = mark;
        return SWASHM_OOM;
    }
    n->module = mod.s;
    n->name   = nam.s;
    n->ext    = e;
    *slot = n;
    return SWASHM_OK;
}
namespace swashm_internal {

// Export i of an instance as an extern.
static swashm_Extern exportext(swashm_Instance *inst, iz i)
{
    Export       *x = inst->module->exports + i;
    swashm_Extern e = {};
    e.kind = x->kind;
    switch (x->kind) {
    case SWASHM_EXTERN_FUNC:   e.as.func   = inst->funcs[x->index];    break;
    case SWASHM_EXTERN_TABLE:  e.as.table  = inst->tables[x->index];   break;
    case SWASHM_EXTERN_MEMORY: e.as.memory = inst->mems[x->index];     break;
    case SWASHM_EXTERN_GLOBAL: e.as.global = inst->globals[x->index];  break;
    case SWASHM_EXTERN_TAG:    e.as.tag    = inst->tags[x->index];     break;
    default:                   e.kind      = 0;
    }
    return e;
}

}   // namespace swashm_internal
int swashm_defineinstance(swashm_Linker *l, swashm_Str module,
                          swashm_Instance *inst)
{
    using namespace swashm_internal;
    if (!islinker(l) || !strok(module) || !isinstance(inst) ||
        inst->store!=l->store || inst->state!=SWASHM_READY) {
        return SWASHM_BADCALL;
    }
    swashm_Module *m = inst->module;
    for (i32 i = 0; i < m->nexports; i++) {
        i32 st = swashm_define(l, module, m->exports[i].name,
                               exportext(inst, i));
        if (st) {
            return st;
        }
    }
    return SWASHM_OK;
}

swashm_Result swashm_resolve(swashm_Linker *l, swashm_Module *m,
                             swashm_Extern *imports, swashm_Size cap)
{
    using namespace swashm_internal;
    if (!islinker(l) || !ismodule(m) || cap<m->nimports ||
        (m->nimports && !imports)) {
        return badcall();
    }
    swashm_Result r = outcome(SWASHM_OK);
    r.message = swashm_Str{};
    for (i32 i = 0; i < m->nimports; i++) {
        Import     *imp  = m->imports + i;
        LinkEntry **slot = linkslot(l, imp->module, imp->name);
        imports[i] = *slot ? (*slot)->ext : swashm_Extern{};
        if (!*slot && !r.status) {
            r = outcome(SWASHM_LINKERR, swashm_str("unknown import"));
            r.import = i;
        }
    }
    return r;
}

int swashm_instancestate(swashm_Instance *inst)
{
    using namespace swashm_internal;
    return isinstance(inst) ? inst->state : SWASHM_FAILED;
}

swashm_Module *swashm_moduleof(swashm_Instance *inst)
{
    using namespace swashm_internal;
    return isinstance(inst) ? inst->module : 0;
}


// Exports and object access (M2 embed)

swashm_Extern swashm_export(swashm_Instance *inst, swashm_Str name)
{
    using namespace swashm_internal;
    if (!isinstance(inst) || inst->state!=SWASHM_READY) {
        return swashm_Extern{};
    }
    iz i = swashm_exportindex(inst->module, name);
    return i<0 ? swashm_Extern{} : exportext(inst, i);
}

swashm_Extern swashm_exportat(swashm_Instance *inst, swashm_Size i)
{
    using namespace swashm_internal;
    if (!isinstance(inst) || inst->state!=SWASHM_READY ||
        i<0 || i>=inst->module->nexports) {
        return swashm_Extern{};
    }
    return exportext(inst, i);
}

// build makes every memory, table and global before any phase can fail,
// so a failed or suspended instance has them all.
swashm_Memory *swashm_memoryof(swashm_Instance *inst, int index)
{
    using namespace swashm_internal;
    if (!isinstance(inst) || index<0 || index>=inst->module->nmems) {
        return 0;
    }
    return inst->mems[index];
}

swashm_Table *swashm_tableof(swashm_Instance *inst, int index)
{
    using namespace swashm_internal;
    if (!isinstance(inst) || index<0 || index>=inst->module->ntables) {
        return 0;
    }
    return inst->tables[index];
}

swashm_ExternType swashm_externtype(swashm_Extern e)
{
    using namespace swashm_internal;
    swashm_ExternType t = {};
    if (!externok(0, e)) {
        return t;
    }
    t.kind = e.kind;
    switch (e.kind) {
    case SWASHM_EXTERN_FUNC:
        t.sig = swashm_signature((swashm_FuncType *)e.as.func->type);
        break;
    case SWASHM_EXTERN_TABLE: {
        swashm_Table *tab = e.as.table;
        t.type  = cvpublic(tab->type);
        t.flags = (i32)(tab->flags & (SWASHM_HASMAX | SWASHM_ADDR64));
        t.min   = tab->size;
        t.max   = tab->lim.max;
    } break;
    case SWASHM_EXTERN_MEMORY: {
        swashm_Memory *m = e.as.memory;
        t.flags = (i32)(m->flags & (SWASHM_HASMAX | SWASHM_ADDR64));
        t.min   = m->size / PAGE;
        t.max   = m->lim.max;
    } break;
    case SWASHM_EXTERN_GLOBAL:
        t.type  = cvpublic(e.as.global->type);
        t.flags = e.as.global->mut ? SWASHM_MUTABLE : 0;
        break;
    case SWASHM_EXTERN_TAG:
        t.sig = swashm_signature((swashm_FuncType *)e.as.tag->type);
        break;
    }
    return t;
}

swashm_FuncType *swashm_functypeof(swashm_Func *f)
{
    using namespace swashm_internal;
    return isfunc(f, 0) ? (swashm_FuncType *)f->type : 0;
}

swashm_Str swashm_membytes(swashm_Memory *m)
{
    using namespace swashm_internal;
    if (!ismemory(m, 0)) {
        return swashm_Str{};
    }
    return swashm_Str{m->base, (iz)m->size};
}

long long swashm_memgrow(swashm_Memory *m, unsigned long long pages)
{
    using namespace swashm_internal;
    if (!ismemory(m, 0) || !isstore(m->store)) {
        return -1;
    }
    return memgrow(m->store, m, pages);
}

swashm_Val swashm_globalget(swashm_Global *g)
{
    using namespace swashm_internal;
    if (!isglobal(g, 0)) {
        return swashm_Val{};
    }
    return fromslots(g->store, cvpublic(g->type), g->val);
}

int swashm_globalset(swashm_Global *g, swashm_Val v)
{
    using namespace swashm_internal;
    u64 val[2] = {};
    if (!isglobal(g, 0) || !g->mut ||
        !toslots(g->store, cvpublic(g->type), v, val)) {
        return SWASHM_BADCALL;
    }
    g->val[0] = val[0];
    g->val[1] = val[1];
    if (gcisyoung(&g->store->gc, val[0])) {     // M12: the barrier
        gcremember(g->store, g, 0);
    }
    return SWASHM_OK;
}

unsigned long long swashm_tablesize(swashm_Table *t)
{
    using namespace swashm_internal;
    return istable(t, 0) ? t->size : 0;
}

swashm_Val swashm_tableget(swashm_Table *t, unsigned long long i)
{
    using namespace swashm_internal;
    if (!istable(t, 0) || i>=t->size) {
        return swashm_Val{};
    }
    return fromslots(t->store, cvpublic(t->type), t->elems+i);
}

int swashm_tableset(swashm_Table *t, unsigned long long i, swashm_Val v)
{
    using namespace swashm_internal;
    if (!istable(t, 0) || i>=t->size) {
        return SWASHM_BADCALL;
    }
    RefWord w = refword(t->store, cvpublic(t->type), v);
    if (!w.ok) {
        return SWASHM_BADCALL;
    }
    t->elems[i] = w.word;
    if (gcisyoung(&t->store->gc, w.word)) {     // M12: the barrier
        gcremember(t->store, 0, t);
    }
    return SWASHM_OK;
}

long long swashm_tablegrow(swashm_Table *t, unsigned long long n,
                           swashm_Val init)
{
    using namespace swashm_internal;
    if (!istable(t, 0) || !isstore(t->store)) {
        return -1;
    }
    RefWord w = refword(t->store, cvpublic(t->type), init);
    if (!w.ok) {
        return -1;
    }
    return tablegrow(t->store, t, n, w.word);
}
namespace swashm_internal {


// Calls (M2 embed)

// Slots a call of type t needs at the top of the stack.
static i32 callslots(CanonType *t)
{
    return t->pslots>t->rslots ? t->pslots : t->rslots;
}

// Results of type t from slots into an array of values.
static void putresults(CanonType *t, u64 *slots, swashm_Val *results)
{
    for (i32 i = 0; i < t->nresults; i++) {
        swashm_Type rt = t->sig[t->nparams+i];
        results[i] = fromslots(t->store, rt, slots);
        slots += typewidth(rt);
    }
}

// Results of type t from the stack's slots to a raw call's.
static void rawresults(CanonType *t, u64 *from, u64 *to)
{
    for (i32 i = 0; i < t->nresults; i++) {
        swashm_Type rt = t->sig[t->nparams+i];
        if (rt == SWASHM_V128) {
            *to++ = *from++;
        } else if (typeisref(rt)) {
            funcclean(t->store, &rt, 1, from);
        }
        *to++ = *from++;
    }
}

}   // namespace swashm_internal
swashm_Result swashm_call(swashm_Exec *x, swashm_Func *f,
                          swashm_Val *args, int nargs,
                          swashm_Val *results, int nresults)
{
    using namespace swashm_internal;
    if (!isexec(x) || !isstore(x->store) || x->state==EXEC_SUSPENDED ||
        !isfunc(f, x->store)) {
        return badcall();
    }
    CanonType *t = f->type;
    if (nargs!=t->nparams || nresults!=t->nresults ||
        (nargs && !args) || (nresults && !results)) {
        return badcall();
    }
    swashm_Store *s    = x->store;
    u64          *base = x->r.top;
    if (x->stackend-base < callslots(t)) {
        return outcome(refused(x, SWASHM_EXHAUSTED));
    }
    u64 *slot = base;
    for (i32 i = 0; i < nargs; i++) {
        if (!toslots(s, t->sig[i], args[i], slot)) {
            return badcall();
        }
        slot += typewidth(t->sig[i]);
    }

    i32 st = invoke(x, f, base);
    if (st == SWASHM_OK) {
        putresults(t, base, results);
    } else if (x->state == EXEC_SUSPENDED) {
        x->r.results  = results;            // for swashm_resume
        x->r.nresults = nresults;
    }
    return runresult(x, st);
}

swashm_Result swashm_callraw(swashm_Exec *x, swashm_Func *f,
                             unsigned long long *slots, int nslots)
{
    using namespace swashm_internal;
    if (!isexec(x) || !isstore(x->store) || x->state==EXEC_SUSPENDED ||
        !isfunc(f, x->store)) {
        return badcall();
    }
    CanonType *t    = f->type;
    i32        need = callslots(t);
    if (nslots<need || (need && !slots)) {
        return badcall();
    }
    swashm_Store *s    = x->store;
    u64          *base = x->r.top;
    if (x->stackend-base < need) {
        return outcome(refused(x, SWASHM_EXHAUSTED));
    }

    // One pass, as this is the call for hot paths. slots may be a host
    // function's own, which end below base
    u64 *from = slots;
    u64 *to   = base;
    for (i32 i = 0; i < t->nparams; i++) {
        swashm_Type v = t->sig[i];
        u64         w = *from++;
        if (v==SWASHM_I32 || v==SWASHM_F32) {
            w = (u32)w;                     // "upper bits ignored" (I12)
        } else if (v == SWASHM_V128) {
            *to++ = w;
            w     = *from++;
        } else if (!slotok(s, v, w)) {
            return badcall();
        }
        *to++ = w;
    }
    i32 st = invoke(x, f, base);
    if (st == SWASHM_OK) {
        rawresults(t, base, slots);
    } else if (x->state == EXEC_SUSPENDED) {
        x->r.rawslots = slots;              // for swashm_resume
        x->r.nresults = t->nresults;
    }
    return runresult(x, st);
}

swashm_Result swashm_resume(swashm_Exec *x)
{
    using namespace swashm_internal;
    if (!isexec(x) || !isstore(x->store) || x->state!=EXEC_SUSPENDED) {
        return badcall();
    }
    swashm_Store *s = x->store;
    if (s->depth >= s->conf.reentry) {
        return outcome(SWASHM_EXHAUSTED);   // still suspended, its stop
                                            //   and backtrace as they were
    }
    if (x->dbgpast) {                       // M16: past the PROBE it
        x->r.ip   += 2;                     //   suspended at
        x->dbgpast = 0;
    }
    CanonType  *t       = x->r.target->type;
    swashm_Val *results = x->r.results;
    u64        *raw     = x->r.rawslots;
    x->trap      = 0;
    x->msglen    = 0;
    x->why       = 0;
    x->need      = 0;
    x->stopdepth = 0;
    if (x->rethrow) {                       // still in flight, and the
        x->stop       = x->thrown;          //   host function isn't rerun
        x->stopdepth  = x->throwndepth;
        x->stopstatus = SWASHM_EXCEPTION;
    } else {
        x->exn = 0;
        resumecheck(x);
    }
    payowed(x);

    i32 st = enter(x, 0);
    if (x->starting) {
        st = startstatus(x, st);
    }
    if (st == SWASHM_OK) {      // the bottom frame is the stack's base
        if (results) {
            putresults(t, x->stack, results);
        }
        if (raw) {
            rawresults(t, x->stack, raw);
        }
    }
    swashm_Result r = runresult(x, st);
    swashm_Instance *inst = x->starting;
    if (inst) {
        r.instance = inst;
        if (x->state != EXEC_SUSPENDED) {
            inst->state = st==SWASHM_OK ? SWASHM_READY : SWASHM_FAILED;
            x->starting = 0;
        }
    }
    return r;
}

void swashm_abandon(swashm_Exec *x)
{
    using namespace swashm_internal;
    if (!isexec(x) || !isstore(x->store) || x->state!=EXEC_SUSPENDED) {
        return;
    }
    if (x->rethrow && x->exnthrown && !x->nkept) {
        x->exn = 0;                 // no call's Result.exn
    }
    execreset(x);
    x->state      = EXEC_IDLE;
    x->resumehost = 0;
    x->resumeip   = 0;
    x->dbgbound   = 0;              // the step dies with the call (M14)
    x->dbgwant    = 0;
    x->dbgpast    = 0;
    if (x->starting) {
        x->starting->state = SWASHM_FAILED;
        x->starting = 0;
    }
}


// Exceptions, 3.0 (M10 embed, §11.7)
//
// Every word from the host goes through exnget in its store's heap
// before anything follows it, so a stale or forged word is rejected.
// Words carry no store identity: another store's word is checked like
// any other, so at worst it names a live exception of this store.
// swashm_newexn never collects, so making one invalidates no word the
// host holds; inside a host function (s->depth > 0) it pins the new
// exception, and callhostfn drops the pins when that function returns.

unsigned long long swashm_newexn(swashm_Store *s, swashm_Tag *tag,
                                 swashm_Val *args, int nargs)
{
    using namespace swashm_internal;
    if (!isstore(s) || !istag(tag, s) || nargs<0 || (nargs && !args)) {
        return 0;
    }
    CanonType *t = tag->type;
    if (nargs != t->nparams) {
        return 0;
    }

    // The payload in the call slot encoding, its references checked;
    // a large one briefly at the region's back
    u64    local[32];
    Arena *a       = &s->region;
    byte  *end     = a->end;
    u64   *payload = local;
    if (t->pslots > countof(local)) {
        payload = makeback<u64>(a, t->pslots);
        if (!payload) {
            return 0;
        }
    }
    u64 *slot = payload;
    for (i32 i = 0; i < nargs; i++) {
        if (!toslots(s, t->sig[i], args[i], slot)) {
            a->end = end;
            return 0;
        }
        slot += typewidth(t->sig[i]);
    }
    u64 w = exnnew(s, tag, payload);
    a->end = end;
    if (!w || (s->depth>0 && !exnpin(s, w))) {
        return 0;                   // unpinned, it is garbage
    }
    return w;
}

int swashm_throw(swashm_Call *call, unsigned long long exn)
{
    using namespace swashm_internal;
    if (!call || !isexec(call->exec) || !isstore(call->exec->store)) {
        return SWASHM_BADCALL;
    }
    swashm_Exec *x = call->exec;
    if (!exnget(&x->store->exns, exn)) {
        swashm_trap(call, swashm_str("host function threw an invalid "
                                     "exception"));
        x->trap = TRAP_BADTHROW;    // returned, BADCALL traps (callhostfn)
        return hostfailed(x, SWASHM_BADCALL);
    }
    if (x->exn != exn) {            // else the nested call's, passed on
        hostfailed(x, SWASHM_EXCEPTION);
        if (!x->exn) {
            x->nkept = 0;           // x ran since
        } else if (!x->exnthrown) {
            affirm(x->nkept < x->store->conf.reentry);
            x->acts[x->nkept++].kept = x->exn;  // still a call's result
        }
        x->exnthrown = 1;
    }
    x->exn     = exn;               // a root until it is thrown, caught,
    x->exnpend = 1;                 //   or the exec runs again
    return SWASHM_EXCEPTION;
}

swashm_Tag *swashm_exntag(swashm_Store *s, unsigned long long exn)
{
    using namespace swashm_internal;
    Exn *o = isreadable(s) ? exnget(&s->exns, exn) : 0;
    return o ? o->tag : 0;
}

int swashm_exnargs(swashm_Store *s, unsigned long long exn,
                   swashm_Val *args, int n)
{
    using namespace swashm_internal;
    Exn *o = isreadable(s) ? exnget(&s->exns, exn) : 0;
    if (!o || n<0 || (n && !args)) {
        return -1;
    }
    CanonType *t    = o->tag->type;
    u64       *slot = exnpayload(o);
    for (i32 i = 0; i < t->nparams && i < n; i++) {
        args[i] = fromslots(s, t->sig[i], slot);
        slot += typewidth(t->sig[i]);
    }
    return t->nparams;
}

swashm_Size swashm_exnbytes(swashm_Size live, int slots, swashm_Size roots)
{
    using namespace swashm_internal;
    return exnbound(live, slots, roots);
}
namespace swashm_internal {


// GC (M11 embed, §11.8)
//
// The host sees GC words, opaque, and roots. Outside run() the store's
// view (GcHeap.view) is the cage's state, so these read it: the host
// runs only between calls or inside a host function, after callhostfn's
// gcleave. A word is checked as §11.8's candidates are, its record
// exactly, never trusted: a stale or forged word is a non-object (-1),
// or names some object of the store, as swashm.h says.

// The record of the object w names in s's cage, or 0 when w names none:
// nonzero, below 2^32 and 0 mod GC_GRAIN, inside the cage's extent, its
// header naming a record start of the table (GR_START), and its size,
// from the record and an array's length, at least a header and fitting
// between the word and the pad.
// An array's length is read only once the word leaves room for its
// GcArrayHeader (M12: a struct's header, GC_HEADER, may be shorter).
static u32 gcobject(swashm_Store *s, u64 w)
{
    GcView *v = &s->gc.view;
    if (!w || w>=(u64)1<<32 || w&(GC_GRAIN-1) || !v->top || !v->tab ||
        w<GC_PAD+GC_HEADER || w>v->ext) {
        return 0;
    }
    GcHeader h = {};
    xcpy(&h, v->top - w, sizeof(h));
    u64  r    = h.type & GC_TYPEMASK;
    u64  ntab = s->gc.ntab>0 ? (u64)s->gc.ntab : 0;
    u32 *tab  = v->tab;
    u32  info = r<ntab ? tab[r+GT_INFO] : 0;
    if (!(info & GR_START)) {
        return 0;
    }
    u64 size = 0;
    switch (info & 0x7f) {
    case GR_STRUCT:
    case GR_BOX:
        size = tab[r+GT_SIZE];
        break;
    case GR_ARRAY: {
        if (w < GC_PAD+GC_ARRAYHEADER) {
            return 0;
        }
        GcArrayHeader a = {};
        xcpy(&a, v->top - w, sizeof(a));
        size = GC_ARRAYHEADER + a.len*(u64)tab[r+GT_SIZE];
        break;
    }
    default:
        return 0;
    }
    size = (size + GC_GRAIN - 1) & ~(u64)(GC_GRAIN - 1);
    return size>=GC_HEADER && size<=w-GC_PAD ? (u32)r : 0;
}

}   // namespace swashm_internal
swashm_ArrayView swashm_arrayview(swashm_Store *s, unsigned long long word)
{
    using namespace swashm_internal;
    swashm_ArrayView r = {};
    u32 rec = isreadable(s) ? gcobject(s, word) : 0;
    if (!rec) {
        return r;
    }
    u32 *tab  = s->gc.view.tab;
    u32  info = tab[rec+GT_INFO];
    u32  kind = tab[rec+GT_COUNT];
    if ((info & 0x7f)!=GR_ARRAY || kind>GK_V128) {
        return r;                   // a struct, or references
    }
    u8 *p = s->gc.view.top - (uz)word;
    GcArrayHeader a = {};
    xcpy(&a, p, sizeof(a));
    r.data = p + GC_ARRAYHEADER;
    r.len  = a.len;
    r.size = (int)tab[rec+GT_SIZE];
    r.mut  = (info&GR_MUT) && s->magic==M_STORE;     // a hook observes
    return r;
}

swashm_Object swashm_newarray(swashm_Call *call, swashm_Type type,
                              swashm_Size len)
{
    using namespace swashm_internal;
    swashm_Object r = {};
    r.status = SWASHM_BADCALL;
    if (!call || !isexec(call->exec) || !isstore(call->exec->store)) {
        return r;
    }
    swashm_Exec  *x = call->exec;
    swashm_Store *s = x->store;
    CanonType    *t = cvtype(s, cvform(type));
    if (s->gc.mode!=GCM_GC || !t || t->kind!=DT_ARRAY || len<0) {
        return r;
    }
    u64 elem = t->vals[0];
    if (len && vtisref((ValType)(elem & 0xff)) && !(elem & VT_NULLABLE)) {
        return r;                   // no default element
    }
    u64 size = s->gc.view.tab ? s->gc.view.tab[t->gcrec+GT_SIZE] : 0;
    if (!size || (u64)len>0xffffffffu ||
        (u64)len>(GC_MAXEXT-GC_ARRAYHEADER)/size) {
        r.status = hostfailed(x, SWASHM_OOM);
        return r;
    }
    u64 fuel = ((GC_ARRAYHEADER + (u64)len*size + GC_GRAIN - 1) &
                ~(u64)(GC_GRAIN - 1)) / GC_BYTEFUEL;
    if ((i64)fuel > x->fuel) {
        x->need  = (i64)fuel;
        r.status = hostfailed(x, SWASHM_OUTOFFUEL);
        return r;
    }
    u32 w = gcnew(s, t->gcrec, (u32)len);
    if (!w) {
        r.status = hostfailed(x, SWASHM_OOM);
        return r;
    }
    x->fuel -= (i64)fuel;
    r.word   = w;
    r.status = SWASHM_OK;
    return r;
}

int swashm_root(swashm_Store *s, unsigned long long word)
{
    using namespace swashm_internal;
    if (!isstore(s) || swashm_gckind(s, word)<0) {
        return 0;
    }
    return gchold(s, word);
}

unsigned long long swashm_rootget(swashm_Store *s, int root)
{
    using namespace swashm_internal;
    return isreadable(s) ? gcheld(s, root) : 0;
}

void swashm_unroot(swashm_Store *s, int root)
{
    using namespace swashm_internal;
    if (isstore(s)) {
        gcdrop(s, root);
    }
}

int swashm_gckind(swashm_Store *s, unsigned long long word)
{
    using namespace swashm_internal;
    if (!isreadable(s)) {
        return -1;
    } else if (!word) {
        return SWASHM_GC_NULL;
    } else if (word<0x100000000u && word&1) {
        return SWASHM_GC_I31;
    } else if ((word&3) == 2) {
        return SWASHM_GC_HOST;
    }
    u32 r = gcobject(s, word);
    if (!r) {
        return -1;
    }
    switch (s->gc.view.tab[r+GT_INFO] & 0x7f) {
    case GR_STRUCT: return SWASHM_GC_STRUCT;
    case GR_ARRAY:  return SWASHM_GC_ARRAY;
    }
    return SWASHM_GC_HOST;      // a box: an internalized host externref
}

namespace swashm_internal {

// The canonical type of record rec in s's type table, or 0 (the box,
// or no record): the id at the record's end names it, if the type names
// rec back. The box's record has no id.
static CanonType *gccanon(swashm_Store *s, u32 rec)
{
    u32 *p    = s->gc.view.tab + rec;
    u32  info = p[GT_INFO];
    u64  at   = (u64)rec + GT_DISPLAY + (info>>8 & 0xff) + 1 + p[GT_NTRACED];
    if ((info & 0x7f) == GR_STRUCT) {
        at += p[GT_COUNT];
    }
    u32        id = at<(u64)s->gc.ntab ? s->gc.view.tab[at] : ~0u;
    CanonType *c  = id<(u32)s->ntypes ? s->byid[id] : 0;
    return rec && c && c->gcrec==rec ? c : 0;
}

}   // namespace swashm_internal
swashm_GcInfo swashm_gcinfo(swashm_Store *s, unsigned long long word)
{
    using namespace swashm_internal;
    swashm_GcInfo r = {};
    r.kind = swashm_gckind(s, word);
    if (r.kind!=SWASHM_GC_STRUCT && r.kind!=SWASHM_GC_ARRAY) {
        return r;
    }
    u32        rec = gcobject(s, word);
    CanonType *c   = gccanon(s, rec);
    if (!c) {
        r.kind = -1;
        return r;
    }
    r.type = cvpublic(VT_CONCRETE | (u64)c->id<<CV_INDEX);
    if (r.kind == SWASHM_GC_ARRAY) {
        GcArrayHeader a = {};
        xcpy(&a, s->gc.view.top - (uz)word, sizeof(a));
        r.len = a.len;
    } else {
        r.len = c->nparams;
    }
    return r;
}

swashm_Val swashm_gcget(swashm_Store *s, unsigned long long word,
                        swashm_Size i)
{
    using namespace swashm_internal;
    swashm_Val v   = {};
    u32        rec = isreadable(s) ? gcobject(s, word) : 0;
    CanonType *c   = rec ? gccanon(s, rec) : 0;
    if (!c || i<0) {
        return v;
    }
    u32 *tab  = s->gc.view.tab;
    u8  *p    = s->gc.view.top - (uz)word;
    u32  info = tab[rec+GT_INFO];
    u64  off  = 0;
    u32  kind = 0;
    swashm_Type t = 0;
    if ((info & 0x7f) == GR_ARRAY) {
        GcArrayHeader a = {};
        xcpy(&a, p, sizeof(a));
        if (i >= (swashm_Size)a.len) {
            return v;
        }
        kind = tab[rec+GT_COUNT];
        off  = GC_ARRAYHEADER + (u64)i*tab[rec+GT_SIZE];
        t    = c->sig[0];
    } else {
        if (i >= c->nparams) {
            return v;
        }
        u32 f = tab[rec + GT_DISPLAY + (info>>8 & 0xff) + 1 + (u32)i];
        kind = f & 0xf;
        off  = f >> 4;
        t    = c->sig[i];
        if (kind>GK_EXN || off+gksizes[kind]>tab[rec+GT_SIZE]) {
            return v;               // as the layout says (gcfields)
        }
    }
    u64 slot[2] = {};
    switch (kind) {
    case GK_I8:  { u8  b = 0;  xcpy(&b, p+off, 1);  slot[0] = b;  break; }
    case GK_I16: { u16 b = 0;  xcpy(&b, p+off, 2);  slot[0] = b;  break; }
    case GK_I32:
    case GK_ANY: { u32 b = 0;  xcpy(&b, p+off, 4);  slot[0] = b;  break; }
    case GK_V128: xcpy(slot, p+off, 16);                          break;
    default:      xcpy(slot, p+off, 8);
    }
    if (t==SWASHM_I8 || t==SWASHM_I16) {
        t = SWASHM_I32;
    }
    return fromslots(s, t, slot);
}

swashm_Field swashm_typefield(swashm_Store *s, swashm_Type type,
                              swashm_Size i)
{
    using namespace swashm_internal;
    swashm_Field r = {};
    CanonType   *c = isreadable(s) ? cvtype(s, cvform(type)) : 0;
    if (c && c->kind!=DT_FUNC && i>=0 && i<c->nparams) {
        r.type = c->sig[i];
        r.mut  = !!(c->vals[i] & CV_MUT);
    }
    return r;
}

swashm_Field swashm_modulefield(swashm_Module *m, swashm_Size typeidx,
                                swashm_Size i)
{
    using namespace swashm_internal;
    swashm_Field r = {};
    if (!ismodule(m) || typeidx<0 || typeidx>=(swashm_Size)m->ntypes) {
        return r;
    }
    DefType *d = m->types + typeidx;
    if (d->kind!=DT_FUNC && i>=0 && i<d->nparams) {
        r.type = porttype(d->fields[i].type);   // packed codes pass as is
        r.mut  = d->fields[i].mut;
    }
    return r;
}

swashm_Size swashm_moduletypeof(swashm_Instance *inst, swashm_Type t)
{
    using namespace swashm_internal;
    CanonType *c = isinstance(inst) ? cvtype(inst->store, cvform(t)) : 0;
    return c ? typeindex(inst, c) : -1;
}

unsigned long long swashm_i31(int v)
{
    return (unsigned long long)((unsigned)v<<1 | 1);
}

int swashm_i31value(unsigned long long word, int issigned)
{
    unsigned v = (unsigned)word >> 1;
    return issigned ? (int)(v<<1) >> 1 : (int)v;
}

swashm_Size swashm_gcbytes(swashm_Size live, swashm_Size young,
                           swashm_Size roots)
{
    using namespace swashm_internal;
    return gcbound(live, young, roots);
}
namespace swashm_internal {


// Diagnostics (M2 embed)

struct Trace {
    swashm_Frame *frames;
    iz            cap;
    iz            n;
};

static void traceput(Trace *t, swashm_Frame f)
{
    if (t->n < t->cap) {
        t->frames[t->n] = f;
    }
    t->n++;
}

static void tracehost(Trace *t, swashm_Func *f)
{
    swashm_Frame fr = {};
    fr.func    = f;
    fr.funcidx = -1;
    fr.offset  = -1;
    traceput(t, fr);
}

// The byte offset of the instruction holding cell index `cell` of c:
// the last offset map entry at or before it, or -1. The map is pairs of
// unsigned LEB128 deltas, (cell, byte offset), noffmap bytes in all, read
// from the last mark at or before the cell.
static iz offsetat(Code *c, i64 cell)
{
    i32 n = c->noffmap/MAPSTEP;
    while (n && mapmarks(c)[n-1].cell>cell) {
        STEPS(1);
        n--;
    }
    MapMark m    = n ? mapmarks(c)[n-1] : MapMark{};
    Err     err  = {};
    Reader  r    = {c->offmap+m.pos, c->offmap+c->noffmap, c->offmap, &err};
    i64     at   = m.cell;
    i64     off  = m.at;
    iz      best = n ? (iz)off : -1;
    while (r.beg < r.end) {
        STEPS(1);
        at  += readdelta(&r);
        off += readdelta(&r);
        if (err.status || at>cell) {
            break;
        }
        best = (iz)off;
    }
    return best;
}

// The frame of the Wasm function of inst holding ip, or, with ret set,
// the call instruction just before ip, or with entry set, of the function
// whose code starts at ip, before any of its instructions has run (offset
// -1). Returns 0 if ip is in no function of inst's module. A
// debug module's offsets come from its sites (dbgoffset): a stop at a
// PROBE (M14) is at the instruction after it.
static b32 tracewasm(Trace *t, swashm_Instance *inst, Cell *ip, b32 ret,
                     b32 entry)
{
    Cell          *at = ret ? ip-1 : ip;
    swashm_Module *m  = inst ? inst->module : 0;
    Code          *c  = codeat(m, at);
    if (!c) {
        return 0;
    } else if (t->n >= t->cap) {   // counted only: no offset to decode
        t->n++;
        return 1;
    }
    u32          i  = c->funcidx;
    swashm_Frame fr = {};
    fr.func     = i<(u32)m->nfuncs ? inst->funcs[i] : 0;
    fr.instance = inst;
    fr.funcidx  = (i32)i;
    fr.offset   = entry    ? -1 :
                  m->debug ? dbgoffset(m, c, at - c->ir) :
                             offsetat(c, at - c->ir);
    if (m->funcnames && i<(u32)m->nfuncs) {
        fr.name = m->funcnames[i];
    }
    traceput(t, fr);
    return 1;
}

}   // namespace swashm_internal
swashm_Size swashm_backtrace(swashm_Exec *x, swashm_Frame *frames,
                             swashm_Size cap)
{
    using namespace swashm_internal;
    if (!isexec(x) || cap<0 || (cap && !frames)) {
        return 0;
    }
    Trace t = {frames, cap, 0};
    Regs  r = x->stop;
    for (i32 k = x->stopdepth; k > 0;) {
        // The host function whose status ended the innermost activation,
        // called from the stub or from Wasm; then the activation's
        // innermost frame, then its records down to the one its ENTER
        // pushed, which returns to the stub's EXIT
        // A stop or failure at the stub's ENTER, before the callee's first
        // instruction (its entry can't be paid, an interrupt request was
        // pending), shows the callee, where the resume continues, with
        // offset -1: no instruction of it has run
        if (k==x->stopdepth && r.target && r.target->host) {
            tracehost(&t, r.target);
        } else if (r.ip==x->stub && r.target && r.target->code) {
            tracewasm(&t, r.target->inst, r.target->code->ir, 0, 1);
        }
        if (r.ip != x->stub) {
            tracewasm(&t, r.inst, r.ip, 0, 0);
            for (Frame *rec = r.rec; rec > x->recs;) {
                rec--;
                if (rec->ret == x->stub+2) {
                    break;
                }
                tracewasm(&t, rec->inst, rec->ret, 1, 0);
            }
        }

        // The host function below, and the outer activation's state
        if (--k) {
            Activation *act = x->acts + k - 1;
            if (act->host) {
                tracehost(&t, act->host);
            }
            r = act->outer;
        }
    }
    return t.n;
}
namespace swashm_internal {
