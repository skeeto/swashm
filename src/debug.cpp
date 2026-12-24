// debug.cpp: the debug hook's events, the live stack and its views (M14)
//
// A module loaded with SWASHM_LOAD_DEBUG translates plain (§6.12), so
// every operand stack entry and local lives in its own slot at each
// instruction boundary, with a PROBE before each live instruction
// (xlat.cpp's xprobe). Its ModuleDebug (defs.cpp) maps the probes, its
// sites, to instruction offsets and cells; each instance has a byte of
// marks per site, which PROBE reads (h_debug.inc).
//
// Events. run() calls nothing here, so its registers stay as they were:
// a PROBE's slow path stops it with DBG_PROBE (h_debug.inc), and enter
// (api.cpp) hands that status, and every status of an exec with a hook,
// to dbgrun, which raises the event from the stopped registers and runs
// run() again: past the PROBE, with the charge refilled, or not at all
// for a fault. unwind (exn.cpp) calls dbgthrow once per throw, when its
// search is done, and dbgfuel whenever the fuel can't pay the throw,
// also during the search, so before dbgthrow. Each runs the hook with
// x->r synced and the fuel folded, and with the store locked, as
// store.cpp's hookcall locks it for a swashm_Alloc hook: its magic word
// cleared, so a call into it from the hook is misuse, BADCALL or 0.
// Nothing in the hook allocates, so no collection moves a word the
// views read.
//
// Abort. A hook's ABORT sets dbgabort, the pause and the interrupt: every
// site and every refill then ends the activation running, INTERRUPTED
// with noresume, and dbgsettle re-arms the interrupt as each nested
// activation ends; enter (api.cpp) makes the status of any activation
// that ends while dbgabort is set INTERRUPTED, for one that reached no
// site or charge, so the host function between cannot swallow it. The
// outermost one's end clears it all, and enter never suspends an
// aborted call.
//
// Views. The walk lists the live stack as swashm_backtrace lists a stop's
// (api.cpp), from x->r and x->depth, with each frame's slots and, for
// callers, where their callee's frame starts, below which their operand
// stack lies. Offsets of debug frames come from the sites: the last
// PROBE at or before the frame's cell is its instruction's, since each
// instruction's cells follow its PROBE.
//
// Owner: M14 debug.
//
// This is free and unencumbered software released into the public domain.


// Events

static i32 dbgaborted(swashm_Exec *x)
{
    x->noresume = 1;
    return SWASHM_INTERRUPTED;
}

static void dbgarm(swashm_Exec *x)
{
    __atomic_store_n(&x->dbgpause, 1, __ATOMIC_RELAXED);
    __atomic_store_n(&x->interrupt, 1, __ATOMIC_RELAXED);
}

// Run the hook on e, the store locked for its readers, with the exec's
// GC view, which run() advances, the store's: the hook allocates
// nothing, so the view comes back unchanged. payload: THROW's values.
// Whether SUSPEND stops is decided before the hook runs: it may write
// the event (M16's review: a forced stop in a nested activation).
static i32 dbgcall(swashm_Exec *x, swashm_DebugEvent *e, u64 *payload)
{
    swashm_Store *s   = x->store;
    b32           can = e->suspendable;
    #ifdef SWASHM_TEST
    affirm(x->gc.ext>=s->gc.view.ext && x->gc.tab==s->gc.view.tab &&
           x->gc.top==s->gc.view.top && x->gc.old==s->gc.view.old);
    #endif
    e->exec   = x;
    x->dbgev  = e;
    x->dbgpay = payload;
    u32 lock  = s->magic;
    i64 net   = x->fuel - x->owed;
    gcleave(x);
    s->magic  = M_DEBUGLOCK;
    STEPLEAVE;
    i32 r = x->dbghook(x->dbgctx, e);
    STEPENTER;
    s->magic  = lock;
    gcenter(x);
    addhad(x, x->fuel - x->owed - net);     // what it brought
    x->dbgev  = 0;
    x->dbgpay = 0;
    if (r == SWASHM_DEBUG_SUSPEND) {
        return can ? SWASHM_DEBUGSTOP : SWASHM_OK;
    } else if (r == SWASHM_DEBUG_CONTINUE) {
        return SWASHM_OK;
    }
    x->dbgabort = 1;
    dbgarm(x);
    return dbgaborted(x);
}

// A PROBE that took its slow path: its site's marks decide the event,
// which clears the step and the pause.
static i32 dbgprobe(swashm_Exec *x)
{
    if (x->dbgabort) {
        return dbgaborted(x);
    }
    Cell *ip    = x->r.ip;
    i32   marks = x->r.inst->dbgsites[ip[1].w.lo];
    b32   step  = (uptr)x->r.rec<=x->dbgbound &&
                  (marks & x->dbgwant)==x->dbgwant;
    swashm_DebugEvent e = {};
    e.event = marks&SWASHM_MARK_BREAK ? SWASHM_EV_BREAK :
              step                    ? SWASHM_EV_STEP  :
                                        SWASHM_EV_PAUSE;
    e.marks = marks;
    e.suspendable = x->depth==1 && x->store->depth==1;
    x->dbgbound = 0;
    x->dbgwant  = 0;
    __atomic_store_n(&x->dbgpause, 0, __ATOMIC_RELAXED);
    return x->dbghook ? dbgcall(x, &e, 0) : SWASHM_OK;
}

static i32 dbgfuel(swashm_Exec *x, i64 need)
{
    if (x->dbgabort) {
        return dbgaborted(x);
    }
    swashm_DebugEvent e = {};
    e.event = SWASHM_EV_OUTOFFUEL;
    e.need  = need + x->owed;
    i32 r = dbgcall(x, &e, 0);
    if (r != SWASHM_OK) {
        return r;
    }
    if (x->owed || x->fuel<need) {
        x->dbgfueled = 1;
        return SWASHM_OUTOFFUEL;
    }
    return SWASHM_OK;
}

static i32 dbgthrow(swashm_Exec *x, swashm_Tag *tag, u64 *payload,
                    b32 caught)
{
    if (x->dbgabort) {
        return dbgaborted(x);
    }
    swashm_DebugEvent e = {};
    e.event  = SWASHM_EV_THROW;
    e.tag    = tag;
    e.caught = caught;
    return dbgcall(x, &e, payload);
}

// A host function's status at its call (hoststatus): its own stop, or
// a trap. One that a failed nested call left, its snapshot deeper
// (enter), is that call's fault, already reported.
static b32 dbgathost(swashm_Exec *x)
{
    return x->resumehost && x->resumeip==x->r.ip;
}

static void dbgfault(swashm_Exec *x, i32 status)
{
    if (x->dbgabort || (dbgathost(x) && x->stopdepth>x->depth)) {
        return;
    }
    swashm_DebugEvent e = {};
    e.event  = SWASHM_EV_FAULT;
    e.status = status;
    if (status == SWASHM_TRAP) {
        e.trap = x->trap;
        if (e.trap == SWASHM_TRAP_HOST) {   // else a swallowed one's text
            e.message = swashm_Str{x->msg, x->msglen};
        }
    }
    dbgcall(x, &e, 0);              // this call fails anyway; an abort
                                    //   ends the outer ones too
}

// A host function's status that ends a start function, of which
// startstatus makes a trap (instance.cpp) once the frames are gone.
static void dbgstart(swashm_Exec *x, i32 status)
{
    if (x->dbgabort) {
        return;
    }
    swashm_DebugEvent e = {};
    e.event   = SWASHM_EV_FAULT;
    e.status  = SWASHM_TRAP;
    e.trap    = SWASHM_TRAP_HOST;
    e.message = startmsg(status);
    dbgcall(x, &e, 0);
}

static i32 dbgrun(swashm_Exec *x, i32 status)
{
    for (;;) {
        b32 fueled   = x->dbgfueled;
        x->dbgfueled = 0;
        switch (status) {
        case DBG_PROBE:
            status = dbgprobe(x);
            if (status == SWASHM_DEBUGSTOP) {
                x->dbgpast = 1;     // M16: suspended at the PROBE, for
                return status;      //   swashm_backtrace's offset
            } else if (status != SWASHM_OK) {
                return status;      // an abort: not resumable
            }
            x->r.ip += 2;           // the instruction after it
            break;
        case SWASHM_OUTOFFUEL:      // a charge's, run() rerunning it, or
                                    //   a debt's (runpay)
            if (fueled || dbgathost(x) || !x->dbghook) {
                return status;      // told, or the host's own stop
            }
            status = dbgfuel(x, x->need);
            x->dbgfueled = 0;
            if (status != SWASHM_OK) {
                return status;
            }
            break;
        case SWASHM_TRAP:
        case SWASHM_EXHAUSTED:
        case SWASHM_OOM:
            if (x->dbghook) {
                dbgfault(x, status);
            }
            return status;
        case SWASHM_MALFORMED:
        case SWASHM_INVALID:
        case SWASHM_LIMIT:
        case SWASHM_LINKERR:
        case SWASHM_BADCALL:
            if (x->dbghook && x->starting && x->depth==x->startdepth) {
                dbgstart(x, status);
            }
            return status;
        default:
            return status;
        }
        status = runpay(x);
    }
}

// After activation d of x ends (enter): an abort passes outward through
// the host function below; the outermost call's end, unless suspended,
// clears the abort and the step.
static void dbgsettle(swashm_Exec *x, i32 d)
{
    if (d) {
        if (x->dbgabort) {
            dbgarm(x);
        }
    } else if (x->state != EXEC_SUSPENDED) {
        if (x->dbgabort) {
            x->dbgabort = 0;
            __atomic_store_n(&x->dbgpause, 0, __ATOMIC_RELAXED);
            __atomic_store_n(&x->interrupt, 0, __ATOMIC_RELAXED);
        }
        x->dbgbound = 0;
        x->dbgwant  = 0;
    }
}


// Sites

// The site at byte offset at, or -1.
static i32 dbgsiteat(ModuleDebug *g, iz at)
{
    i32 lo = 0;
    i32 hi = g->nprobes;
    while (lo < hi) {                       // the first site at or past at
        i32 mid = lo + (hi - lo)/2;
        if ((iz)g->offsets[mid] < at) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo<g->nprobes && (iz)g->offsets[lo]==at ? lo : -1;
}

// The offset of c's instruction holding cell index `cell`: its last site
// at or before cell, or -1. A PROBE's cell gives its own site.
static iz dbgoffset(swashm_Module *m, Code *c, i64 cell)
{
    ModuleDebug *g  = m->debug;
    i32          ci = (i32)(c - m->codes);
    i32          lo = g->first[ci];
    i32          hi = g->first[ci+1];
    while (lo < hi) {                       // the first site past cell
        i32 mid = lo + (hi - lo)/2;
        if ((i64)g->cells[mid] <= cell) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo>g->first[ci] ? (iz)g->offsets[lo-1] : -1;
}

// Is ip, of a debug module's code, a PROBE?
static b32 dbgisprobe(Cell *ip)
{
    void *const *labels = 0;
    run(0, &labels);
    return ip->h == labels[IR_PROBE];
}


// The live stack

struct DbgFrame {
    swashm_Func     *host;      // a host function's frame, else 0
    swashm_Instance *inst;      // a Wasm frame's
    Code            *code;      //   its code, 0 if not entered (the stub)
    Cell            *at;        //   a cell of its instruction
    u64             *fp;
    iz               above;     //   its callee's frame, as a slot offset
                                //   from fp; -1 if none (innermost)
};

struct DbgWalk {
    DbgFrame          *frames;  // frames skip up to skip+cap, if any
    swashm_DebugFrame *pub;     //   or, if not 0, as swashm_debugframes
    iz                 cap;
    iz                 skip;
    iz                 n;       // frames walked
    b32                stop;    // once those are filled
};

static void dbgpublic(DbgFrame *, swashm_DebugFrame *);

static b32 dbgput(DbgWalk *w, DbgFrame f)
{
    iz i = w->n++ - w->skip;
    if (i>=0 && i<w->cap) {
        if (w->pub) {
            dbgpublic(&f, w->pub+i);
        } else {
            w->frames[i] = f;
        }
    }
    return w->stop && w->n-w->skip>=w->cap;     // skip may be any index
}

static b32 dbgputhost(DbgWalk *w, swashm_Func *f)
{
    DbgFrame d = {};
    d.host  = f;
    d.above = -1;
    return dbgput(w, d);
}

// A Wasm frame at cell at of inst's code, or of its stub entry (code 0).
static b32 dbgputwasm(DbgWalk *w, swashm_Instance *inst, Cell *at, u64 *fp,
                      iz above, b32 stub)
{
    DbgFrame d = {};
    d.inst  = inst;
    d.code  = stub ? 0 : codeat(inst ? inst->module : 0, at);
    d.at    = at;
    d.fp    = fp;
    d.above = above;
    if (!stub && !d.code) {
        return 0;                           // no frame: as tracewasm
    }
    return dbgput(w, d);
}

// The slot offset from fp of the call base of a call instruction at ip,
// the host callee's arguments: CALL, CALLX and CALLI keep it in r.d.
static iz dbgbase(Cell *ip)
{
    return ip[1].r.d;
}

// Walk x's live stack, innermost first, as swashm_backtrace walks a
// stop's, into w, each frame with where its callee's slots begin. A host
// function's status at its call, a trap or a throw, puts it innermost.
static void dbgwalk(swashm_Exec *x, DbgWalk *w)
{
    Regs r     = x->r;
    iz   above = -1;
    i32  depth = x->state==EXEC_SUSPENDED ? 1 : x->depth;
    if (x->resumehost && x->resumeip==r.ip) {
        if (dbgputhost(w, x->resumehost)) {
            return;
        }
        above = r.ip==x->stub ? -1 : dbgbase(r.ip);
    }
    for (i32 k = depth; k > 0;) {
        if (r.ip != x->stub) {
            if (dbgputwasm(w, r.inst, r.ip, r.fp, above, 0)) {
                return;
            }

            // Its callers have a record each, above the one that the
            // activation's ENTER pushed: those before the frames asked
            // for are only counted
            u64   *callee = r.fp;
            Frame *rec    = r.rec;
            Frame *low    = k>1 ? x->acts[k-2].outer.rec : x->recs;
            iz     pass   = w->skip - w->n;
            pass = pass<rec-low-1 ? pass : rec-low-1;
            if (pass > 0) {
                w->n  += pass;
                rec   -= pass;
                callee = rec->fp;
            }
            for (; rec > x->recs;) {
                rec--;
                if (rec->ret == x->stub+2) {
                    break;
                }
                if (dbgputwasm(w, rec->inst, rec->ret-1, rec->fp,
                               callee-rec->fp, 0)) {
                    return;
                }
                callee = rec->fp;
            }
        } else if (r.target && r.target->code) {    // not entered yet
            if (dbgputwasm(w, r.target->inst, r.target->code->ir, 0, -1, 1)) {
                return;
            }
        }
        if (--k) {
            Activation *act = x->acts + k - 1;
            if (act->host && dbgputhost(w, act->host)) {
                return;
            }
            r     = act->outer;
            above = r.ip==x->stub ? -1 : dbgbase(r.ip);
        }
    }
}

// May the views read x's stack: inside its hook, or suspended at a
// stop (M16), its bottom activation's registers as the stop left them.
static b32 dbgcanview(swashm_Exec *x)
{
    return x->dbgev || x->state==EXEC_SUSPENDED;
}

// Frame k of x's live stack, inside the hook or suspended; ok 0 if none.
struct DbgAt {
    DbgFrame f;
    b32      ok;
};

static DbgAt dbgframe(swashm_Exec *x, iz k)
{
    DbgAt r = {};
    if (!isexec(x) || !dbgcanview(x) || k<0) {
        return r;
    }
    DbgWalk w = {&r.f, 0, 1, k, 0, 1};
    dbgwalk(x, &w);
    r.ok = w.n > k;
    return r;
}

// A debug frame's module, or 0 for a host frame, one not entered, or one
// of a module without SWASHM_LOAD_DEBUG.
static swashm_Module *dbgmodule(DbgFrame *f)
{
    swashm_Module *m = f->code ? f->inst->module : 0;
    return m && m->debug ? m : 0;
}

// The instruction offset of a Wasm frame, as for swashm_Frame.
static iz dbgframeoffset(DbgFrame *f)
{
    if (!f->code) {
        return -1;
    }
    swashm_Module *m    = f->inst->module;
    i64            cell = f->at - f->code->ir;
    return m->debug ? dbgoffset(m, f->code, cell) : offsetat(f->code, cell);
}

// A value of a debug frame's slots: its module's type t, through the
// instance's canonical types.
static swashm_Val dbgval(swashm_Instance *inst, ValType t, u64 *slots)
{
    swashm_Type pt = cvpublic(cvfromvt(t, inst->types));
    return fromslots(inst->store, pt, slots);
}

// A frame as swashm_debugframes lists it.
static void dbgpublic(DbgFrame *f, swashm_DebugFrame *d)
{
    *d = swashm_DebugFrame{};
    d->nlocals = -1;
    if (f->host) {
        d->frame.func    = f->host;
        d->frame.funcidx = -1;
        d->frame.offset  = -1;
        return;
    }
    swashm_Module *m = f->inst->module;
    Code          *c = f->code ? f->code : codeat(m, f->at);
    i32            i = c ? (i32)c->funcidx : -1;
    d->frame.func     = i>=0 ? f->inst->funcs[i] : 0;
    d->frame.instance = f->inst;
    d->frame.funcidx  = i;
    d->frame.offset   = dbgframeoffset(f);
    if (m->funcnames && i>=0) {
        d->frame.name = m->funcnames[i];
    }
    d->debug = m->debug != 0;
    if (dbgmodule(f)) {
        d->nlocals = m->types[m->functypes[i]].nparams +
                     m->debug->locals[i-m->nfuncimports].n;
    }
}

}   // namespace swashm_internal


// The API

void swashm_debughook(swashm_Exec *x, swashm_DebugHook hook, void *ctx)
{
    using namespace swashm_internal;
    if (isexec(x)) {
        x->dbghook = hook;
        x->dbgctx  = hook ? ctx : 0;
        if (!x->dbgev) {
            x->dbgfueled = 0;       // a decline the last hook left
        }
    }
}

void swashm_debugpause(swashm_Exec *x)
{
    using namespace swashm_internal;
    if (isexec(x)) {
        __atomic_store_n(&x->dbgpause, 1, __ATOMIC_RELAXED);
    }
}

int swashm_debugmark(swashm_Instance *inst, swashm_Size offset, int marks)
{
    using namespace swashm_internal;
    if (!isinstance(inst) || !inst->module->debug || marks<-1 || marks>255) {
        return -1;
    }
    i32 site = dbgsiteat(inst->module->debug, offset);
    if (site < 0) {
        return -1;
    }
    i32 old = inst->dbgsites[site];
    if (marks >= 0) {
        inst->dbgsites[site] = (u8)marks;
    }
    return old;
}

int swashm_debugstep(swashm_Exec *x, int how, int want)
{
    using namespace swashm_internal;
    if (!isexec(x) || how<SWASHM_STEP_NONE || how>SWASHM_STEP_OUT ||
        want<0 || want>255 || (how>SWASHM_STEP_INTO && !dbgcanview(x))) {
        return SWASHM_BADCALL;
    }
    // The bounds by frame 0 of the views (dbgwalk): a Wasm frame's own
    // record, or below it; a host function innermost returns to the Wasm
    // frame at r.rec; a callee not entered yet gets the record after it
    uptr rec  = (uptr)x->r.rec;
    uptr over = rec;
    uptr out  = rec - sizeof(Frame);
    if (x->resumehost && x->resumeip==x->r.ip) {
        out = rec;
    } else if (x->r.ip == x->stub) {
        over = rec + sizeof(Frame);
        out  = rec;
    }
    switch (how) {
    case SWASHM_STEP_NONE: x->dbgbound = 0;         break;
    case SWASHM_STEP_INTO: x->dbgbound = ~(uptr)0;  break;
    case SWASHM_STEP_OVER: x->dbgbound = over;      break;
    case SWASHM_STEP_OUT:  x->dbgbound = out;       break;
    }
    x->dbgwant = how ? want : 0;
    return SWASHM_OK;
}

swashm_DebugInfo swashm_debuginfo(swashm_Module *m)
{
    using namespace swashm_internal;
    swashm_DebugInfo r = {};
    r.code      = -1;
    r.startfunc = -1;
    if (ismodule(m) && m->debug) {
        r.debug        = 1;
        r.nsites       = m->debug->nprobes;
        r.bytes        = swashm_Str{m->debug->bytes, m->debug->len};
        r.code         = m->debug->code;
        r.nfuncs       = m->nfuncs;
        r.nfuncimports = m->nfuncimports;
        r.startfunc    = m->start;
    }
    return r;
}

swashm_Size swashm_debugsite(swashm_Module *m, swashm_Size offset)
{
    using namespace swashm_internal;
    if (!ismodule(m) || !m->debug) {
        return -1;
    }
    ModuleDebug *g  = m->debug;
    i32          lo = 0;
    i32          hi = g->nprobes;
    while (lo < hi) {                       // the first site at or past it
        i32 mid = lo + (hi - lo)/2;
        if ((iz)g->offsets[mid] < offset) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo<g->nprobes ? (swashm_Size)g->offsets[lo] : -1;
}

swashm_DebugFunc swashm_debugfunc(swashm_Module *m, int funcidx)
{
    using namespace swashm_internal;
    swashm_DebugFunc r = {};
    r.funcidx = -1;
    if (!ismodule(m) || !m->debug || funcidx<m->nfuncimports ||
        funcidx>=m->nfuncs) {
        return r;
    }
    ModuleDebug *g = m->debug;
    i32          i = funcidx - m->nfuncimports;
    u32          t = m->functypes[funcidx];
    r.funcidx = funcidx;
    r.typeidx = (i32)t;
    r.name    = m->funcnames ? m->funcnames[funcidx] : swashm_Str{};
    r.body    = g->body[i];
    r.size    = g->size[i];
    r.start   = g->start[i];
    r.nparams = m->types[t].nparams;
    r.nlocals = r.nparams + g->locals[i].n;
    return r;
}

swashm_DebugFunc swashm_debugfuncat(swashm_Module *m, swashm_Size offset)
{
    using namespace swashm_internal;
    swashm_DebugFunc none = {};
    none.funcidx = -1;
    if (!ismodule(m) || !m->debug || m->debug->code<0) {
        return none;
    }
    ModuleDebug *g = m->debug;
    i32          n = m->nfuncs - m->nfuncimports;
    i32          lo = 0;
    i32          hi = n;
    while (lo < hi) {                       // the first entry ending past it
        i32 mid = lo + (hi - lo)/2;
        if ((iz)g->body[mid] + (iz)g->size[mid] <= offset) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    if (lo == n) {
        return none;
    }
    iz from = g->code;                      // the first entry's count too
    if (lo) {
        from = (iz)g->body[lo-1] + (iz)g->size[lo-1];
    }
    return offset>=from ? swashm_debugfunc(m, m->nfuncimports+lo) : none;
}

swashm_Frame swashm_funcinfo(swashm_Func *f)
{
    using namespace swashm_internal;
    swashm_Frame r = {};
    r.funcidx = -1;
    r.offset  = -1;
    if (!isfunc(f, 0)) {
        return r;
    }
    r.func = f;
    if (!f->host && f->code) {
        swashm_Module *m = f->inst->module;
        i32            i = (i32)f->code->funcidx;
        r.instance = f->inst;
        r.funcidx  = i;
        if (m->funcnames && i<m->nfuncs) {
            r.name = m->funcnames[i];
        }
    }
    return r;
}

swashm_Size swashm_debugframes(swashm_Exec *x, swashm_DebugFrame *frames,
                               swashm_Size cap)
{
    using namespace swashm_internal;
    if (!isexec(x) || !dbgcanview(x) || cap<0 || (cap && !frames)) {
        return 0;
    }
    DbgWalk w = {0, frames, cap, 0, 0, 0};
    dbgwalk(x, &w);
    return w.n;
}

swashm_Size swashm_debuglocals(swashm_Exec *x, swashm_Size frame,
                               swashm_Val *vals, swashm_Size cap)
{
    using namespace swashm_internal;
    DbgAt a = dbgframe(x, frame);
    swashm_Module *m = a.ok ? dbgmodule(&a.f) : 0;
    if (!m || cap<0 || (cap && !vals)) {
        return -1;
    }
    swashm_Instance *inst = a.f.inst;
    i32      i    = (i32)a.f.code->funcidx - m->nfuncimports;
    DefType *t    = m->types + a.f.code->typeidx;
    iz       n    = 0;
    i32      slot = 0;
    for (i32 k = 0; k < t->nparams; k++, n++) {
        if (n < cap) {
            vals[n] = dbgval(inst, t->vals[k], a.f.fp+slot);
        }
        slot += vtwidth(t->vals[k]);
    }
    DebugLocals l = m->debug->locals[i];
    for (i32 k = 0; k<l.nruns && n<cap; k++) {
        for (i32 j = 0; j<l.runs[k].n && n<cap; j++) {
            vals[n++] = dbgval(inst, l.runs[k].type, a.f.fp+slot);
            slot += vtwidth(l.runs[k].type);
        }
    }
    return t->nparams + l.n;
}

swashm_Size swashm_debugstack(swashm_Exec *x, swashm_Size frame,
                              swashm_Val *vals, swashm_Size cap,
                              swashm_Arena scratch)
{
    using namespace swashm_internal;
    DbgAt a = dbgframe(x, frame);
    swashm_Module *m = a.ok ? dbgmodule(&a.f) : 0;
    if (!m || cap<0 || (cap && !vals) || !scratch.beg ||
        scratch.beg>scratch.end) {
        return -1;
    }
    iz at = dbgframeoffset(&a.f);
    if (at < 0) {
        return -1;
    }

    // Validate the body again, permissively, up to the instruction
    ModuleDebug *g  = m->debug;
    i32          fi = (i32)a.f.code->funcidx;
    i32          i  = fi - m->nfuncimports;
    Arena        ar = {scratch.beg, scratch.end};
    Loader       ld = {};
    ld.m         = m;
    ld.perm      = &ar;
    ld.scratch   = &ar;
    ld.err.func  = -1;
    ld.base      = g->bytes;
    ld.len       = g->len;
    ld.work      = (i64)1 << 62;
    ld.features  = m->features;
    ld.flags     = m->flags;
    ld.plain     = 1;
    ld.datacount = m->ndatas;           // declared, as it validated, like
                                        //   ref.func's functions (refs 0)
    Reader   body = {g->bytes+g->body[i], g->bytes+g->body[i]+g->size[i],
                     g->bytes, &ld.err};
    i32      n    = 0;
    i32      top  = 0;
    Operand *opd  = vstackat(&ld, fi, &body, (i32)at, &n, &top);
    if (!opd) {
        return -1;
    }
    Cell *ip = a.f.at;
    if (a.f.above<0 && dbgisprobe(ip) && ip[1].w.hi!=(u32)top) {
        #ifdef SWASHM_TEST
        affirm(0);
        #endif
        return -1;                          // the probe disagrees
    }

    // A caller's entries lie below its callee's frame
    swashm_Instance *inst = a.f.inst;
    iz               cnt  = 0;
    for (i32 k = 0; k < n; k++) {
        iz end = (iz)opd[k].slot + vtwidth(opd[k].type);
        if (a.f.above>=0 && end>a.f.above) {
            break;
        }
        if (cnt < cap) {
            vals[cnt] = dbgval(inst, opd[k].type, a.f.fp+opd[k].slot);
        }
        cnt++;
    }
    return cnt;
}

swashm_Size swashm_debugpayload(swashm_Exec *x, swashm_Val *vals,
                                swashm_Size cap)
{
    using namespace swashm_internal;
    if (!isexec(x) || !x->dbgev || x->dbgev->event!=SWASHM_EV_THROW ||
        cap<0 || (cap && !vals)) {
        return -1;
    }
    CanonType *t    = x->dbgev->tag->type;
    u64       *slot = x->dbgpay;
    for (i32 k = 0; k < t->nparams; k++) {
        if (k < cap) {
            vals[k] = fromslots(t->store, t->sig[k], slot);
        }
        slot += typewidth(t->sig[k]);
    }
    return t->nparams;
}

swashm_Global *swashm_globalof(swashm_Instance *inst, int index)
{
    using namespace swashm_internal;
    if (!isinstance(inst) || index<0 || index>=inst->module->nglobals) {
        return 0;
    }
    return inst->globals[index];
}

swashm_Func *swashm_funcof(swashm_Instance *inst, int index)
{
    using namespace swashm_internal;
    if (!isinstance(inst) || index<0 || index>=inst->module->nfuncs) {
        return 0;
    }
    return inst->funcs[index];
}
namespace swashm_internal {
