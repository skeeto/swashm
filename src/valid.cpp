// valid.cpp: the per-function loop: decode and validate each
// instruction, then call its translator hook (§5.4, §5.5)
//
// The validator owns the operand and control stacks in Xlat, types and
// home slots included, and calls the hooks with the timing defs.cpp
// states. Each instruction is checked in the reference interpreter's
// order: its immediates decode first (MALFORMED), then its context:
// indexes, labels, alignment (INVALID), then its operand types ("type
// mismatch"). Messages are the reference's; one that names an index has
// a static copy per index below 10, and the bare text beyond.
//
// Work (§5.5): each instruction charges one unit, plus one per operand
// it checks or pushes beyond two, plus a br_table's targets and labels,
// and the budget is checked after every instruction. The stacks grow by
// doubling from the back of scratch, which is restored after the body.
//
// Typed function references (M9, FUNCREFS, §11.6): types decode with
// types.cpp's 3.0 readers, every type equality is subtyping (vsub), and
// non-defaultable locals are tracked in Vstate.inits, a bit per local
// and an undo log restored at each else and end. In unreachable code
// ref.as_non_null and br_on_null push the reference's (ref bot), VBOTREF
// here, a subtype of every reference type and of nothing else. Without
// the bit every reader, verdict and message is 2.0's.
// GC (M11, §11.8): under GC the GC heap types are types, 0xFB and
// ref.eq go to validgc (valid_gc.cpp), and a type index that must name a
// function type may name a struct or array type ("non-function type").
// Owner: M1 valid; M6 tail adds the tail calls; M7 memv memory indexes
// and address types (§11.4); M9 valid typed references; M11 valid GC.
//
// This is free and unencumbered software released into the public domain.

#ifdef SWASHM_TEST
struct Vtrace {                 // one hook as unit_valid sees it
    i32 wop;                    // x->wop, -1 for xbegin, -2 for xfinish
    i32 nopd, top, nctl;        // the stacks when it ran
};
#endif

struct Vstate {
    i64    moved;               // the instruction's operands checked and
                                //   results pushed, for the work budget
    i64    extra;               // its other work: br_table targets, labels
    u32    ninstr;              // instructions so far: br_table's stamps
    ValType addr;               // the instruction's memory's address type,
                                //   from vmemarg, for vbegin and vdone
    LocalInits inits;           // M9: set is 0 without non-defaultable locals
#ifdef SWASHM_TEST
    i32    nhooks;              // hooks run, xbegin and xfinish included
    Vtrace trace[32];           // the first of them
#endif
};

// A fixed signature, from a wasmops row's SIG or built by hand.
struct Vsig {
    i32     npop, npush;
    ValType pop[3];             // deepest first
    ValType push;               // VT_BOT when npush is 0
};

enum {                          // index kinds, for the messages below
    UK_TYPE, UK_FUNC, UK_TABLE, UK_MEMORY, UK_GLOBAL, UK_ELEM, UK_DATA,
    UK_LOCAL, UK_LABEL, UK_REF, UK_TAG,
    UK_NONFUNC, UK_NONSTRUCT, UK_NONARRAY, UK_FIELD,    // GC (M11)
};

#define VNUMBERED(s) {s, s " 0", s " 1", s " 2", s " 3", s " 4", \
                      s " 5", s " 6", s " 7", s " 8", s " 9"}
static char const *const vunknowns[][11] = {
    VNUMBERED("unknown type"),
    VNUMBERED("unknown function"),
    VNUMBERED("unknown table"),
    VNUMBERED("unknown memory"),
    VNUMBERED("unknown global"),
    VNUMBERED("unknown elem segment"),
    VNUMBERED("unknown data segment"),
    VNUMBERED("unknown local"),
    VNUMBERED("unknown label"),
    VNUMBERED("undeclared function reference"),
    VNUMBERED("unknown tag"),
    VNUMBERED("non-function type"),
    VNUMBERED("non-structure type"),
    VNUMBERED("non-array type"),
    VNUMBERED("unknown field"),
};
#undef VNUMBERED


// The reference's (ref bot), its peek_ref of a missing operand made
// non-null: a code no decoder produces, only in unreachable frames, so
// no hook sees it.
enum : u32 { VBOTREF = 0x02 };


// Errors

static b32 vinvalid(Xlat *x, char const *msg)
{
    failat(x->err, x->at, SWASHM_INVALID, msg);
    return 0;
}

static b32 vmismatch(Xlat *x)
{
    return vinvalid(x, "type mismatch");
}

static b32 vunknown(Xlat *x, i32 kind, u64 index)
{
    return vinvalid(x, vunknowns[kind][index<10 ? index+1 : 0]);
}

static b32 vgclimit(Xlat *x)
{
    failat(x->err, x->at, SWASHM_LIMIT, "unsupported feature: gc");
    return 0;
}

static b32 vframelimit(Xlat *x)
{
    failat(x->err, x->at, SWASHM_LIMIT, "function frame too large");
    return 0;
}

static b32 voom(Xlat *x)
{
    fail(x->err, SWASHM_OOM, "out of memory");
    return 0;
}

// A byte that is not a value or reference type. The reference decodes
// it as a signed LEB first, so a continuation bit is a long encoding.
// The message without reference types is 1.0's, as module.cpp's valtype.
static void vbadtype(Xlat *x, Reader *r, u8 *at)
{
    if (*at & 0x80) {
        failat(r, at+1, SWASHM_MALFORMED, "integer representation too long");
    } else {
        failat(r, at, SWASHM_MALFORMED,
               x->m->features & SWASHM_F_POSTMVP ? "malformed reference type"
                                                 : "malformed value type");
    }
}

// Bytes left in the whole module after r->beg, which bounds a vector's
// count as the reference bounds it ("length out of bounds").
static iz vleft(Xlat *x, Reader *r)
{
    return x->ld->base + x->ld->len - r->beg;
}


// Types (§4.1, §11.6)

// a <: b: vtsub, plus VBOTREF below every reference type.
static b32 vsub(Xlat *x, ValType a, ValType b)
{
    if (a == VBOTREF) {
        return b==VBOTREF || vtisref(b);
    }
    return vtsub(x->m, a, b);
}

// A reference type as an operand: a module's, or VBOTREF.
static b32 vrefish(ValType t)
{
    return vtisref(t) || t==VBOTREF;
}

// The non-null form of a reference operand of type t, VBOTREF when t is
// unknown (VT_BOT) or bottom.
static ValType vnonnull(ValType t)
{
    return t==VT_BOT || t==VBOTREF ? (ValType)VBOTREF : t & ~(u32)VT_NULLABLE;
}

// A decoded 3.0 type as the reference's check_valtype sees it: a
// concrete index must name a type, and GC's abstract heap types are
// LIMIT under FUNCREFS without GC (§5.6), where every module type is a
// function type, since struct and array types are LIMIT in the type
// section.
static b32 vtypeok(Xlat *x, ValType t)
{
    switch (t & 0xff) {
    case VT_CONCRETE: {
        u32 i = (u32)vtindex(t);
        return i<(u32)x->m->ntypes || vunknown(x, UK_TYPE, i);
    }
    case HT_ANY: case HT_EQ: case HT_I31: case HT_STRUCT: case HT_ARRAY:
    case HT_NONE:
        return (x->m->features & SWASHM_F_GC) || vgclimit(x);
    }
    return 1;
}

// Type index i, known to exist, as the reference's func_type: under GC
// it may name a struct or array type (M11).
static b32 vfunctype(Xlat *x, u32 i)
{
    return x->m->types[i].kind==DT_FUNC || vunknown(x, UK_NONFUNC, i);
}


// Non-defaultable locals (§11.6): Vstate.inits

// Does local i hold a value?
static b32 vlocalset(Xlat *x, u32 i)
{
    u32 *set = x->v->inits.set;
    return !set || set[i>>5]>>(i&31) & 1;
}

// local.set or local.tee of local i. The log holds each local at most
// once, since only an unset local enters it, so its capacity, the count
// of non-defaultable locals, always suffices.
static void vinitlocal(Xlat *x, u32 i)
{
    LocalInits *li = &x->v->inits;
    if (vlocalset(x, i)) {
        return;
    }
    affirm(li->nundo < li->capundo);
    li->set[i>>5] |= 1u << (i&31);
    li->undo[li->nundo++] = (i32)i;
}

// Forget the initializations since the log had length mark, at an else
// or an end: they don't outlive their block.
static void vuninit(Xlat *x, i32 mark)
{
    LocalInits *li = &x->v->inits;
    while (li->nundo > mark) {
        i32 i = li->undo[--li->nundo];
        li->set[i>>5] &= ~(1u << (i&31));
    }
}


// The stacks

static Ctl *vframe(Xlat *x)
{
    return x->ctl + x->nctl - 1;
}

// Operand entries above the innermost frame's height.
static i32 vavail(Xlat *x)
{
    return x->nopd - vframe(x)->height;
}

static b32 vgrowopd(Xlat *x)
{
    if (x->nopd < x->capopd) {
        return 1;
    }
    i32 cap = x->capopd ? 2*x->capopd : 64;
    Operand *opd = makeback<Operand>(x->scratch, cap);
    if (!opd) {
        return voom(x);
    }
    xcpy(opd, x->opd, x->nopd*(iz)sizeof(*opd));
    x->opd    = opd;
    x->capopd = cap;
    return 1;
}

static b32 vpushctl(Xlat *x, Ctl *c)
{
    if (x->nctl == x->capctl) {
        i32  cap = x->capctl ? 2*x->capctl : 16;
        Ctl *ctl = makeback<Ctl>(x->scratch, cap);
        if (!ctl) {
            return voom(x);
        }
        xcpy(ctl, x->ctl, x->nctl*(iz)sizeof(*ctl));
        x->ctl    = ctl;
        x->capctl = cap;
    }
    x->ctl[x->nctl++] = *c;
    return 1;
}

// Push an entry of type t, E_TEMP in its home slot. Records LIMIT when
// the frame would pass SWASHM_MAXFRAME slots, live code or not.
static Operand *vpushe(Xlat *x, ValType t)
{
    i32 top = x->top + vtwidth(t);
    if (top > SWASHM_MAXFRAME) {
        vframelimit(x);
        return 0;
    }
    if (!vgrowopd(x)) {
        return 0;
    }
    Operand *e = x->opd + x->nopd++;
    if (e->kind == E_LOCAL) {
        xrelease(x, e);         // an operand that its hook left as the result
    }
    *e = Operand{};
    e->type = t;
    e->slot = (u16)x->top;
    x->top  = top;
    x->v->moved++;
    return e;
}

// Each push tells the translator, which tracks traced temps (M10).
static void xrefpush(Xlat *, Operand *);    // xlat_exn.cpp

static b32 vpush(Xlat *x, ValType t)
{
    Operand *e = vpushe(x, t);
    if (e && x->t) {
        xrefpush(x, e);
    }
    return e != 0;
}

// Push a hook's single result, located where the hook left x->out.
static void vpushout(Xlat *x, ValType t)
{
    Operand *e = vpushe(x, t);
    if (e) {
        e->kind  = x->out.kind;
        e->local = x->out.local;
        e->imm   = x->out.imm;
        e->low   = x->out.low;
        if (x->t) {
            xrefpush(x, e);
        }
    }
}

// Pop n entries, or in unreachable code as many as the frame has.
static void vdrop(Xlat *x, i32 n)
{
    i32 avail = vavail(x);
    n = n<avail ? n : avail;
    if (n > 0) {
        x->nopd -= n;
        x->top   = x->opd[x->nopd].slot;
    }
}

// Check n types, deepest first, against the entries that lie skip below
// the top, without popping them. A missing entry is VT_BOT in unreachable
// code and a type mismatch otherwise. Returns 0 on a mismatch.
static b32 vcheck(Xlat *x, ValType *ts, i32 n, i32 skip)
{
    Ctl *c     = vframe(x);
    i32  avail = x->nopd - c->height;
    x->v->moved += n;
    for (i32 i = 0; i < n; i++) {
        i32 depth = skip + n - 1 - i;
        if (depth < avail) {
            if (!vsub(x, x->opd[x->nopd-1-depth].type, ts[i])) {
                return vmismatch(x);
            }
        } else if (!c->unreachable) {
            return vmismatch(x);
        }
    }
    return 1;
}

// A frame's end: the entries above its height must be exactly ts.
static b32 vcheckexact(Xlat *x, ValType *ts, i32 n)
{
    return vcheck(x, ts, n, 0) && (vavail(x)<=n || vmismatch(x));
}

// Whether the top n entries exist, as they always do in unreachable code.
static b32 vhas(Xlat *x, i32 n)
{
    return vavail(x)>=n || vframe(x)->unreachable || vmismatch(x);
}

// The type of the entry depth below the top, VT_BOT if there is none.
static ValType vtypeat(Xlat *x, i32 depth)
{
    return depth<vavail(x) ? x->opd[x->nopd-1-depth].type : VT_BOT;
}

// Check that popping npop entries and pushing n of types ts keeps the
// frame within SWASHM_MAXFRAME, so no hook sees a result that won't fit.
static b32 vroom(Xlat *x, i32 npop, ValType *ts, i32 n)
{
    i32 avail = vavail(x);
    npop = npop<avail ? npop : avail;
    i32 top = npop>0 ? x->opd[x->nopd-npop].slot : x->top;
    for (i32 i = 0; i < n; i++) {
        top += vtwidth(ts[i]);
    }
    return top<=SWASHM_MAXFRAME || vframelimit(x);
}

// The innermost frame becomes unreachable: its operands go, and its
// stack turns polymorphic.
static void vunreachable(Xlat *x)
{
    Ctl *c = vframe(x);
    x->nopd = c->height;
    x->top  = c->base;
    c->unreachable = 1;
}


// Frames and their types

// A frame's parameter types: only BT_TYPE blocks have any, since the
// function's frame counts its parameters as locals.
static ValType *vparams(Xlat *x, Ctl *c)
{
    return c->bt==BT_TYPE ? x->m->types[c->type].vals : 0;
}

// A frame's result types. For BT_VAL this points into the Ctl.
static ValType *vresults(Xlat *x, Ctl *c)
{
    switch (c->bt) {
    case BT_VAL:
        return &c->type;
    case BT_TYPE: {
        DefType *d = x->m->types + c->type;
        return d->vals + d->nparams;
    }
    }
    return 0;
}

struct Vlabel { ValType *types; i32 n; };

// The types a branch to c carries: a loop's params, else its results.
static Vlabel vlabel(Xlat *x, Ctl *c)
{
    Vlabel l = {};
    if (c->op == CTL_LOOP) {
        l.types = vparams(x, c);
        l.n     = c->nparams;
    } else {
        l.types = vresults(x, c);
        l.n     = c->nresults;
    }
    return l;
}

static i32 vslots(ValType *ts, i32 n)
{
    i32 r = 0;
    for (i32 i = 0; i < n; i++) {
        r += vtwidth(ts[i]);
    }
    return r;
}


// Hooks

#ifdef SWASHM_TEST
static void vtrace(Xlat *x, i32 wop)
{
    Vstate *v = x->v;
    if (v->nhooks < countof(v->trace)) {
        Vtrace *t = v->trace + v->nhooks;
        t->wop  = wop;
        t->nopd = x->nopd;
        t->top  = x->top;
        t->nctl = x->nctl;
    }
    v->nhooks++;
}
#else
static void vtrace(Xlat *, i32) {}
#endif

// Set up x->wop and x->out for a hook, then say whether it may run: no
// error is pending, and the innermost frame is neither unreachable nor
// dead.
static b32 vhook(Xlat *x, i32 wop)
{
    x->wop = wop;
    x->out = Operand{};
    Ctl *c = vframe(x);
    if (x->err->status || c->unreachable || c->dead) {
        return 0;
    }
    vtrace(x, wop);
    return 1;
}

// The same for xelse and xend, which run in unreachable frames too.
static b32 vhookctl(Xlat *x, i32 wop, Ctl *c)
{
    x->wop = wop;
    x->out = Operand{};
    if (x->err->status || c->dead) {
        return 0;
    }
    vtrace(x, wop);
    return 1;
}

static ValType vsigtype(char c)
{
    switch (c) {
    case 'i': return VT_I32;
    case 'I': return VT_I64;
    case 'f': return VT_F32;
    case 'F': return VT_F64;
    case 'v': return VT_V128;
    }
    affirm(0);
    return VT_BOT;
}

// A row's fixed signature. Rows without one (SIG "") have code of their
// own and never come here.
static Vsig vsig(i32 wop)
{
    Vsig        s = {};
    char const *p = wasmops[wop].sig;
    affirm(*p);
    for (; *p != ':'; p++) {
        affirm(s.npop < countof(s.pop));
        s.pop[s.npop++] = vsigtype(*p);
    }
    for (p++; *p; p++) {
        affirm(!s.npush);
        s.push  = vsigtype(*p);
        s.npush = 1;
    }
    return s;
}

// A row's signature, for a memarg row with the address type of the
// memory vmemarg read in place of the row's i32.
static Vsig vsigof(Xlat *x, i32 wop)
{
    Vsig s   = vsig(wop);
    u8   imm = wasmops[wop].imm;
    if ((imm>=IMM_MEMARG0 && imm<=IMM_MEMARG4) ||
        (imm>=IMM_MEMLANE0 && imm<=IMM_MEMLANE3)) {
        s.pop[0] = x->v->addr;
    }
    return s;
}

static b32 vbeginsig(Xlat *x, i32 wop, Vsig *s)
{
    if (x->err->status) {
        return 0;
    }
    if (!vcheck(x, s->pop, s->npop, 0) ||
        !vroom(x, s->npop, &s->push, s->npush)) {
        x->wop = wop;
        x->out = Operand{};
        return 0;
    }
    return vhook(x, wop);
}

static void vdonesig(Xlat *x, Vsig *s)
{
    if (x->err->status) {
        return;
    }
    vdrop(x, s->npop);
    if (s->npush) {
        vpushout(x, s->push);
    }
}

// For valid_simd.cpp and the fixed-signature rows here: check the row's
// operand types against the stack top, and that its result fits the
// frame, recording the first error; set x->wop and x->out. Returns
// whether its hook may run (live code, no error). x->at is the
// instruction's first byte, set by validfunc.
static b32 vbegin(Xlat *x, i32 wop)
{
    Vsig s = vsigof(x, wop);
    return vbeginsig(x, wop, &s);
}

// Then pop the row's operands (as many as exist, in unreachable code)
// and push its result, located at x->out. Nothing if an error is set.
static void vdone(Xlat *x, i32 wop)
{
    Vsig s = vsigof(x, wop);
    vdonesig(x, &s);
}

// A memarg's u64 offset (MEMORY64). The reference reads one stream over
// the module, and 3.0's binary-leb128 has bodies sized for 2.0's u32
// offsets, so an offset that runs past the body is read on into what
// follows for its error, as there. One that ends past the body is the
// end of the body, as before.
static u64 voffset64(Xlat *x, Reader *r)
{
    Reader all = {r->beg, x->ld->base + x->ld->len, r->base, r->err};
    u64    v   = readu64(&all);
    if (!r->err->status && all.beg>r->end) {
        failat(r, r->end, SWASHM_MALFORMED,
               "unexpected end of section or function");
    }
    if (r->err->status) {
        r->beg = r->end;
        return 0;
    }
    r->beg = all.beg;
    return v;
}

// For valid_simd.cpp and the loads and stores here: read a memarg whose
// alignment exponent may be at most maxalign, and check it. Decoding
// fails first: "malformed memop flags" for 2.0's exponent of 32 or more,
// or with MULTIMEMORY for flags of 0x80 or more, whose bit 6 says a
// memory index follows; with MEMORY64 the offset is a u64 (§11.4). Then,
// as the reference's check_memop, the memory, the alignment, and an i32
// memory's offset below 2^32. Records the memory's address type for
// vbegin. Returns zeros once any error is set.
static Memarg vmemarg(Xlat *x, Reader *r, i32 maxalign)
{
    u32 features = x->m->features;
    u8 *at       = r->beg;
    u32 flags    = readu32(r);
    u32 mem      = 0;
    if (r->err->status) {
        return Memarg{};
    } else if (!(features & SWASHM_F_MULTIMEMORY)) {
        if (flags >= 32) {
            failat(r, r->beg-1, SWASHM_MALFORMED, "malformed memop flags");
            return Memarg{};
        }
    } else if (flags >= 0x80) {
        failat(r, at, SWASHM_MALFORMED, "malformed memop flags");
        return Memarg{};
    } else if (flags & 0x40) {
        mem = readu32(r);
    }
    u64 offset = 0;
    if (features & SWASHM_F_MEMORY64) {
        offset = voffset64(x, r);
    } else {
        offset = readu32(r);
    }
    if (r->err->status) {
        return Memarg{};
    }
    if (mem >= (u32)x->m->nmems) {
        vunknown(x, UK_MEMORY, mem);
        return Memarg{};
    }
    if ((i32)(flags & 0x3f) > maxalign) {
        vinvalid(x, "alignment must not be larger than natural");
        return Memarg{};
    }
    ValType addr = memaddr(x->m, mem);
    if (addr==VT_I32 && offset>0xffffffff) {
        // The reference checks memory 0's type here, the memory64
        // proposal's rule from before multi-memory; this is the memory's
        vinvalid(x, "offset out of range");
        return Memarg{};
    }
    x->v->addr = addr;
    Memarg ma = {};
    ma.offset = offset;
    ma.mem    = mem;
    return ma;
}


// Immediates

// A value type byte, or VT_BOT if it is none under the enabled features.
static ValType vvaltypeof(Xlat *x, u32 b)
{
    u32 f = x->m->features;
    switch (b) {
    case VT_I32: case VT_I64: case VT_F32: case VT_F64:
        return b;
    case VT_V128:
        return f&SWASHM_F_SIMD ? b : VT_BOT;
    case HT_FUNC: case HT_EXTERN:
        return f&SWASHM_F_POSTMVP ? b|VT_NULLABLE : VT_BOT;
    }
    return VT_BOT;
}

// A value type: under FUNCREFS 3.0's, through types.cpp's reader, which
// the caller checks with vtypeok; else 2.0's byte. VT_BOT on error.
static ValType vvaltype(Xlat *x, Reader *r)
{
    if (x->m->features & SWASHM_F_FUNCREFS) {
        return readvaltype(r, x->m->features);
    }
    u8     *at = r->beg;
    ValType t  = vvaltypeof(x, readbyte(r));
    if (!t && !r->err->status) {
        vbadtype(x, r, at);
    }
    return t;
}

// A block type into c: bt, type, nparams and nresults. The reference
// tries an s33 type index, then 0x40, then a value type, and reports the
// last one's error.
static b32 vblocktype(Xlat *x, Reader *r, Ctl *c)
{
    u8 *at = r->beg;
    if (at == r->end) {
        readbyte(r);                        // the reader's end error
        return 0;
    }
    if (*at == 0x40) {
        r->beg++;
        c->bt = BT_EMPTY;
        return 1;
    }
    u32     features = x->m->features;
    b32     v3       = !!(features & SWASHM_F_FUNCREFS);
    ValType t        = v3 ? VT_BOT : vvaltypeof(x, *at);
    if (t) {
        r->beg++;
        c->bt       = BT_VAL;
        c->type     = t;
        c->nresults = 1;
        return 1;
    }
    Err    e = {};
    Reader s = *r;
    s.err = &e;
    i64 idx = reads33(&s);
    if (e.status || idx<0 || idx>0x7fffffff ||
        !(features & SWASHM_F_POSTMVP)) {
        // multi-value is POSTMVP; the reference wraps the s33 to an i32,
        // so an index of 2^31 and up is negative to it, hence malformed
        if (!v3) {
            vbadtype(x, r, at);
            return 0;
        }
        t = readvaltype(r, features);       // 3.0: its error, if any
        if (!t || !vtypeok(x, t)) {
            return 0;
        }
        c->bt       = BT_VAL;
        c->type     = t;
        c->nresults = 1;
        return 1;
    }
    r->beg = s.beg;
    if (idx >= x->m->ntypes) {
        return vunknown(x, UK_TYPE, (u64)idx);
    } else if (!vfunctype(x, (u32)idx)) {
        return 0;
    }
    DefType *d = x->m->types + idx;
    c->bt       = BT_TYPE;
    c->type     = (u32)idx;
    c->nparams  = (u16)d->nparams;
    c->nresults = (u16)d->nresults;
    return 1;
}

// A reserved byte that must be zero.
static void vzero(Reader *r)
{
    u8 *at = r->beg;
    if (readbyte(r)) {
        failat(r, at, SWASHM_MALFORMED, "zero byte expected");
    }
}

// A memory index: 2.0's zero byte, a u32 with MULTIMEMORY.
static u32 vmemidx(Xlat *x, Reader *r)
{
    if (x->m->features & SWASHM_F_MULTIMEMORY) {
        return readu32(r);
    }
    vzero(r);
    return 0;
}

// The narrower of two address types, for copies' lengths.
static ValType vnarrow(ValType a, ValType b)
{
    return a==VT_I32 ? a : b;
}

// Little-endian bytes, as a float constant's bits; 0 after a short read.
static u64 vbits(u8 *p, i32 n)
{
    u64 v = 0;
    for (i32 i = n-1; p && i>=0; i--) {
        v = v<<8 | p[i];
    }
    return v;
}


// Instructions other than control

static void vsimple(Xlat *x, i32 wop)
{
    Vsig s = vsig(wop);
    if (vbeginsig(x, wop, &s)) {
        xsimple(x, wasmops[wop].irop, s.npop, s.npush,
                s.npush ? s.push : VT_BOT);
    }
    vdonesig(x, &s);
}

static void vconst(Xlat *x, Reader *r, i32 wop)
{
    ValType t  = VT_BOT;
    u64     lo = 0;
    switch (wop) {
    case WOP_I32CONST: t = VT_I32;  lo = (u32)reads32(r);           break;
    case WOP_I64CONST: t = VT_I64;  lo = (u64)reads64(r);           break;
    case WOP_F32CONST: t = VT_F32;  lo = vbits(readbytes(r, 4), 4); break;
    case WOP_F64CONST: t = VT_F64;  lo = vbits(readbytes(r, 8), 8); break;
    default:           affirm(0);
    }
    if (x->err->status || !vroom(x, 0, &t, 1)) {
        return;
    }
    if (vhook(x, wop)) {
        xconst(x, t, lo, 0);
    }
    vpushout(x, t);
}

// drop, select, select t
static void vparam(Xlat *x, Reader *r, i32 wop)
{
    if (wop == WOP_DROP) {
        x->v->moved++;
        if (!vhas(x, 1)) {
            return;
        }
        if (vhook(x, wop)) {
            xsimple(x, IR_NONE, 1, 0, VT_BOT);
        }
        vdrop(x, 1);
        return;
    }

    ValType t = VT_BOT;
    if (wop == WOP_SELECTT) {
        u8 *at = r->beg;
        u32 n  = readu32(r);
        if (!x->err->status && n>(uz)vleft(x, r)) {
            failat(r, at, SWASHM_MALFORMED, "length out of bounds");
        }
        for (u32 i = 0; i<n && !x->err->status; i++) {
            ValType u = vvaltype(x, r);
            t = i ? t : u;
        }
        if (x->err->status) {
            return;
        }
        if (n != 1) {
            vinvalid(x, "invalid result arity");
            return;
        }
        if (!vtypeok(x, t)) {
            return;
        }
        ValType ts[3] = {t, t, VT_I32};
        if (!vcheck(x, ts, 3, 0)) {
            return;
        }

    } else {
        // Untyped: numeric or vector operands of one type, where VT_BOT
        // matches anything, as the reference peeks at them
        ValType cond = VT_I32;
        if (!vcheck(x, &cond, 1, 0) || !vhas(x, 3)) {
            return;
        }
        x->v->moved += 2;
        t = vtypeat(x, 1);
        ValType u = vtypeat(x, 2);
        if (t && vrefish(t)) {
            vmismatch(x);
            return;
        }
        if (t && u && t!=u) {
            vmismatch(x);
            return;
        }
        t = t ? t : u;
    }

    if (!vroom(x, 3, &t, 1)) {
        return;
    }
    if (vhook(x, wop)) {
        xsimple(x, vtwidth(t)==2 ? IR_SELECTV : IR_SELECT, 3, 1, t);
    }
    vdrop(x, 3);
    vpushout(x, t);
}

static void vlocal(Xlat *x, Reader *r, i32 wop)
{
    u32 i = readu32(r);
    if (x->err->status) {
        return;
    }
    if (i >= (u32)x->nlocals) {
        vunknown(x, UK_LOCAL, i);
        return;
    }
    if (wop==WOP_LOCALGET && !vlocalset(x, i)) {
        vinvalid(x, "uninitialized local");
        return;
    }
    Vsig s = {};
    if (wop != WOP_LOCALGET) {
        s.pop[s.npop++] = x->locals[i];
    }
    if (wop != WOP_LOCALSET) {
        s.push  = x->locals[i];
        s.npush = 1;
    }
    if (vbeginsig(x, wop, &s)) {
        xlocal(x, wop, i);
    }
    vdonesig(x, &s);
    if (wop!=WOP_LOCALGET && !x->err->status) {
        vinitlocal(x, i);                   // reachable or not, as 3.0
    }
}

static void vglobal(Xlat *x, Reader *r, i32 wop)
{
    u32 i = readu32(r);
    if (x->err->status) {
        return;
    }
    if (i >= (u32)x->m->nglobals) {
        vunknown(x, UK_GLOBAL, i);
        return;
    }
    GlobalDef *g = x->m->globals + i;
    Vsig       s = {};
    if (wop == WOP_GLOBALGET) {
        s.push  = g->type;
        s.npush = 1;
    } else if (!g->mut) {
        // The 3.0 reference renamed 2.0's message (valid.ml)
        b32 v3 = !!(x->m->features & ~(u32)SWASHM_F_V2);
        vinvalid(x, v3 ? "immutable global" : "global is immutable");
        return;
    } else {
        s.pop[s.npop++] = g->type;
    }
    if (vbeginsig(x, wop, &s)) {
        xglobal(x, wop, i);
    }
    vdonesig(x, &s);
}

// Loads and stores, memory.size and memory.grow: addresses, sizes and
// deltas have the memory's address type.
static void vmemory(Xlat *x, Reader *r, i32 wop)
{
    WasmOp op = wasmops[wop];
    Memarg ma = {};
    if (op.imm == IMM_MEMIDX) {
        ma.mem = vmemidx(x, r);
        if (!x->err->status && ma.mem>=(u32)x->m->nmems) {
            vunknown(x, UK_MEMORY, ma.mem);
        }
    } else {
        ma = vmemarg(x, r, op.imm - IMM_MEMARG0);
    }
    if (x->err->status) {
        return;
    }
    Vsig s = vsigof(x, wop);
    if (op.imm == IMM_MEMIDX) {
        ValType addr = memaddr(x->m, ma.mem);
        s.pop[0] = addr;                    // memory.grow's delta
        s.push   = addr;
    }
    if (vbeginsig(x, wop, &s)) {
        if (op.imm == IMM_MEMIDX) {
            xmisc(x, op.irop, ma.mem, 0);
        } else {
            xmem(x, op.irop, ma.mem, ma.offset);
        }
    }
    vdonesig(x, &s);
}

// table.get, set, size, grow, fill
static void vtable(Xlat *x, Reader *r, i32 wop)
{
    u32 i = readu32(r);
    if (x->err->status) {
        return;
    }
    if (i >= (u32)x->m->ntables) {
        vunknown(x, UK_TABLE, i);
        return;
    }
    ValType t = x->m->tables[i].type;
    ValType a = tableaddr(x->m, i);         // indexes, sizes and counts
    Vsig    s = {};
    switch (wop) {
    case WOP_TABLEGET:
        s = Vsig{1, 1, {a}, t};
        break;
    case WOP_TABLESET:
        s = Vsig{2, 0, {a, t}, VT_BOT};
        break;
    case WOP_TABLESIZE:
        s = Vsig{0, 1, {}, a};
        break;
    case WOP_TABLEGROW:
        s = Vsig{2, 1, {t, a}, a};
        break;
    case WOP_TABLEFILL:
        s = Vsig{3, 0, {a, t, a}, VT_BOT};
        break;
    default:
        affirm(0);
    }
    if (vbeginsig(x, wop, &s)) {
        xmisc(x, wasmops[wop].irop, i, 0);
    }
    vdonesig(x, &s);
}

static b32 vneeddata(Xlat *x)
{
    if (x->ld->datacount < 0) {
        failat(x->err, x->at, SWASHM_MALFORMED, "data count section required");
        return 0;
    }
    return 1;
}

// memory.init, data.drop, memory.copy, memory.fill, table.init,
// elem.drop, table.copy: xmisc(irop, a, b). Destinations have their
// memory's or table's address type, as memory.fill's length does; a
// copy's length has the narrower of the two, and an init's source and
// length are i32s.
static void vbulk(Xlat *x, Reader *r, i32 wop)
{
    u32 a = 0;
    u32 b = 0;
    switch (wop) {
    case WOP_MEMORYINIT: a = readu32(r); b = vmemidx(x, r);     break;
    case WOP_DATADROP:   a = readu32(r);                        break;
    case WOP_MEMORYCOPY: a = vmemidx(x, r); b = vmemidx(x, r);  break;
    case WOP_MEMORYFILL: a = vmemidx(x, r);                     break;
    case WOP_TABLEINIT:  a = readu32(r); b = readu32(r);        break;
    case WOP_ELEMDROP:   a = readu32(r);                        break;
    case WOP_TABLECOPY:  a = readu32(r); b = readu32(r);        break;
    default:             affirm(0);
    }
    if (x->err->status) {
        return;
    }

    swashm_Module *m = x->m;
    Vsig           s = vsig(wop);
    switch (wop) {
    case WOP_MEMORYINIT:                    // data a, memory b
        if (!vneeddata(x)) {
            return;
        }
        if (b >= (u32)m->nmems) {
            vunknown(x, UK_MEMORY, b);
            return;
        }
        if (a >= (u32)m->ndatas) {
            vunknown(x, UK_DATA, a);
            return;
        }
        s.pop[0] = memaddr(m, b);
        break;
    case WOP_DATADROP:
        if (!vneeddata(x)) {
            return;
        }
        if (a >= (u32)m->ndatas) {
            vunknown(x, UK_DATA, a);
            return;
        }
        break;
    case WOP_MEMORYCOPY:                    // dst a, src b
        if (a >= (u32)m->nmems) {
            vunknown(x, UK_MEMORY, a);
            return;
        }
        if (b >= (u32)m->nmems) {
            vunknown(x, UK_MEMORY, b);
            return;
        }
        s.pop[0] = memaddr(m, a);
        s.pop[1] = memaddr(m, b);
        s.pop[2] = vnarrow(s.pop[0], s.pop[1]);
        break;
    case WOP_MEMORYFILL:
        if (a >= (u32)m->nmems) {
            vunknown(x, UK_MEMORY, a);
            return;
        }
        s.pop[0] = memaddr(m, a);
        s.pop[2] = s.pop[0];
        break;
    case WOP_TABLEINIT:                     // elem a, table b
        if (b >= (u32)m->ntables) {
            vunknown(x, UK_TABLE, b);
            return;
        }
        if (a >= (u32)m->nelems) {
            vunknown(x, UK_ELEM, a);
            return;
        }
        if (!vtsub(m, m->elems[a].type, m->tables[b].type)) {
            vmismatch(x);
            return;
        }
        s.pop[0] = tableaddr(m, b);
        break;
    case WOP_ELEMDROP:
        if (a >= (u32)m->nelems) {
            vunknown(x, UK_ELEM, a);
            return;
        }
        break;
    case WOP_TABLECOPY:                     // dst a, src b
        if (a >= (u32)m->ntables) {
            vunknown(x, UK_TABLE, a);
            return;
        }
        if (b >= (u32)m->ntables) {
            vunknown(x, UK_TABLE, b);
            return;
        }
        if (!vtsub(m, m->tables[b].type, m->tables[a].type)) {
            vmismatch(x);
            return;
        }
        s.pop[0] = tableaddr(m, a);
        s.pop[1] = tableaddr(m, b);
        s.pop[2] = vnarrow(s.pop[0], s.pop[1]);
        break;
    }

    if (vbeginsig(x, wop, &s)) {
        xmisc(x, wasmops[wop].irop, a, b);
    }
    vdonesig(x, &s);
}

// Is function f in C.refs? Without them the body validated before
// (vstackat), and it is.
static b32 vdeclared(Xlat *x, u32 f)
{
    u8 *refs = x->ld->refs;
    return !refs || (refs[f>>3]>>(f&7) & 1);
}

// ref.null, ref.is_null, ref.func, and ref.as_non_null (M9). Under
// FUNCREFS ref.null takes any heap type, and ref.func is (ref $t), t
// its function's type.
static void vref(Xlat *x, Reader *r, i32 wop)
{
    Vsig s = {};
    u32  f = 0;
    switch (wop) {
    case WOP_REFNULL: {
        ValType t = VT_BOT;
        if (x->m->features & SWASHM_F_FUNCREFS) {
            t = readheaptype(r, x->m->features);    // (ref null ht)
            if (x->err->status || !vtypeok(x, t)) {
                return;
            }
        } else {
            u8 *at = r->beg;
            u8  b  = readbyte(r);
            if (x->err->status) {
                return;
            }
            t = b==HT_FUNC   ? VT_FUNCREF   :
                b==HT_EXTERN ? VT_EXTERNREF : VT_BOT;
            if (!t) {
                vbadtype(x, r, at);
                return;
            }
        }
        if (!vroom(x, 0, &t, 1)) {
            return;
        }
        if (vhook(x, wop)) {
            xconst(x, t, 0, 0);
        }
        vpushout(x, t);
        return;
    }

    case WOP_REFISNULL: {
        x->v->moved++;
        if (!vhas(x, 1)) {
            return;
        }
        ValType t = vtypeat(x, 0);
        if (t && !vrefish(t)) {
            vmismatch(x);
            return;
        }
        s = Vsig{1, 1, {t}, VT_I32};
        if (!vroom(x, 1, &s.push, 1)) {
            return;
        }
        if (vhook(x, wop)) {
            xsimple(x, wasmops[wop].irop, 1, 1, VT_I32);
        }
        vdonesig(x, &s);
        return;
    }

    case WOP_REFFUNC:
        f = readu32(r);
        if (x->err->status) {
            return;
        }
        if (f >= (u32)x->m->nfuncs) {
            vunknown(x, UK_FUNC, f);
            return;
        }
        if (!vdeclared(x, f)) {
            vunknown(x, UK_REF, f);
            return;
        }
        s = Vsig{0, 1, {}, VT_FUNCREF};
        if (x->m->features & SWASHM_F_FUNCREFS) {
            s.push = vtref(x->m->functypes[f], 0);
        }
        if (vbeginsig(x, wop, &s)) {
            xmisc(x, wasmops[wop].irop, f, 0);
        }
        vdonesig(x, &s);
        return;

    case WOP_REFASNONNULL: {
        // The reference peeks: [(ref null ht)] -> [(ref ht)]
        x->v->moved++;
        if (!vhas(x, 1)) {
            return;
        }
        ValType t = vtypeat(x, 0);
        if (t && !vrefish(t)) {
            vmismatch(x);
            return;
        }
        s = Vsig{1, 1, {t}, vnonnull(t)};
        if (!vroom(x, 1, &s.push, 1)) {
            return;
        }
        if (vhook(x, wop)) {
            xsimple(x, IR_REFASNN, 1, 1, s.push);
        }
        vdonesig(x, &s);
        return;
    }
    }
    affirm(0);
}

// call, call_indirect, call_ref (M9), and the tail calls return_call,
// return_call_indirect (§11.1) and return_call_ref: the callee's results
// must match the function's, checked before its parameters as the
// reference does, and then the frame becomes unreachable. 3.0's match
// is subtyping. call_indirect's index and call_ref's (ref null $t) are
// on top of the arguments.
static void vcall(Xlat *x, Reader *r, i32 wop)
{
    swashm_Module *m        = x->m;
    i32            indirect = wop==WOP_CALLINDIRECT ||
                              wop==WOP_RETURNCALLINDIRECT;
    i32            ref      = wop==WOP_CALLREF || wop==WOP_RETURNCALLREF;
    i32            tail     = wop==WOP_RETURNCALL ||
                              wop==WOP_RETURNCALLINDIRECT ||
                              wop==WOP_RETURNCALLREF;
    u32            index    = readu32(r);
    u32            table    = 0;
    if (indirect) {
        if (m->features & SWASHM_F_POSTMVP) {
            table = readu32(r);
        } else {
            vzero(r);                       // 1.0's reserved byte
        }
    }
    if (x->err->status) {
        return;
    }

    DefType *d = 0;
    if (ref) {
        if (index >= (u32)m->ntypes) {
            vunknown(x, UK_TYPE, index);
            return;
        } else if (!vfunctype(x, index)) {
            return;
        }
        d = m->types + index;
    } else if (!indirect) {
        if (index >= (u32)m->nfuncs) {
            vunknown(x, UK_FUNC, index);
            return;
        }
        d = m->types + m->functypes[index];
    } else {
        if (table >= (u32)m->ntables) {
            vunknown(x, UK_TABLE, table);
            return;
        }
        if (index >= (u32)m->ntypes) {
            vunknown(x, UK_TYPE, index);
            return;
        } else if (!vfunctype(x, index)) {
            return;
        }
        if (!vtsub(m, m->tables[table].type, VT_FUNCREF)) {
            vmismatch(x);
            return;
        }
        d = m->types + index;
    }

    i32 np = d->nparams;
    i32 nr = d->nresults;
    if (tail) {
        ValType *want = vresults(x, x->ctl);
        if (nr != x->ctl->nresults) {
            vmismatch(x);
            return;
        }
        for (i32 i = 0; i < nr; i++) {
            if (!vsub(x, d->vals[np+i], want[i])) {
                vmismatch(x);
                return;
            }
        }
        x->v->extra += nr>2 ? nr-2 : 0;
    }

    i32     top  = indirect || ref;
    i32     npop = top + np;
    ValType cond = indirect ? tableaddr(m, table) : vtref(index, 1);
    if ((top && !vcheck(x, &cond, 1, 0)) ||
        !vcheck(x, d->vals, np, top) ||
        !vroom(x, npop, d->vals+np, nr)) {
        return;
    }
    if (vhook(x, wop)) {
        xcall(x, wop, index, table);
    }
    vdrop(x, npop);
    if (tail) {
        vunreachable(x);
        return;
    }
    for (i32 i = 0; i < nr; i++) {
        vpush(x, d->vals[np+i]);
    }
}


// Control

// Push frame c, its type read: check its params, and the i32 condition
// of an `if` above them, then retype them in place, keeping their
// locations. Returns 1 when the caller runs the hook: the parent is
// reachable and the frame was pushed. In an unreachable parent the
// params are pushed afresh instead, as E_TEMP. block, loop, if, and
// try_table (M10, valid_exn.cpp).
static b32 vopen(Xlat *x, Ctl c)
{
    ValType *ps     = vparams(x, &c);
    i32      np     = c.nparams;
    i32      isif   = c.op == CTL_IF;
    ValType  cond   = VT_I32;
    Ctl     *parent = vframe(x);
    if ((isif && !vcheck(x, &cond, 1, 0)) || !vcheck(x, ps, np, isif)) {
        return 0;
    }
    c.dead = parent->unreachable || parent->dead;
    // The frame checks below scan the results: charge for the wide ones,
    // or a dead nest of 2-byte blocks costs O(1000) each uncharged (§5.5)
    x->v->extra += c.nresults>2 ? c.nresults-2 : 0;

    if (parent->unreachable) {
        // The params may be missing: pop what there is and push them
        // afresh. Dead, so no hook runs and every entry is E_TEMP.
        vdrop(x, isif + np);
        c.height = (u16)x->nopd;
        c.base   = (u16)x->top;
        x->v->moved += np;
        if (c.base + vslots(vresults(x, &c), c.nresults) > SWASHM_MAXFRAME) {
            vframelimit(x);
            return 0;
        }
        if (vpushctl(x, &c)) {
            for (i32 i = 0; i<np && vpush(x, ps[i]); i++) {}
        }
        return 0;
    }

    // The params stay where they are, retyped to the block's
    i32 h = x->nopd - isif - np;
    c.height = (u16)h;
    c.base   = h<x->nopd ? x->opd[h].slot : (u16)x->top;
    if (c.base + vslots(vresults(x, &c), c.nresults) > SWASHM_MAXFRAME) {
        vframelimit(x);
        return 0;
    }
    for (i32 i = 0; i < np; i++) {
        x->opd[h+i].type = ps[i];
    }
    x->v->moved += np;
    return vpushctl(x, &c);
}

// block, loop, if
static void vblock(Xlat *x, Reader *r, i32 wop)
{
    Ctl c = {};
    c.op    = wop==WOP_LOOP ? CTL_LOOP : wop==WOP_IF ? CTL_IF : CTL_BLOCK;
    c.inits = x->v->inits.nundo;
    if (!vblocktype(x, r, &c) || !vopen(x, c)) {
        return;
    }
    if (vhook(x, wop)) {
        xblock(x, vframe(x));
    }
    if (c.op == CTL_IF) {
        x->nopd--;
        x->top = x->opd[x->nopd].slot;
    }
}

static void velse(Xlat *x, Reader *r, u8 *at)
{
    Ctl *c = vframe(x);
    if (c->op != CTL_IF) {
        failat(r, at, SWASHM_MALFORMED, "END opcode expected");
        return;
    }
    if (!vcheckexact(x, vresults(x, c), c->nresults)) {
        return;
    }
    if (vhookctl(x, WOP_ELSE, c)) {
        xelse(x, c);
    }
    c = vframe(x);
    x->nopd = c->height;
    x->top  = c->base;
    c->op          = CTL_ELSE;
    c->unreachable = 0;
    vuninit(x, c->inits);
    ValType *ps = vparams(x, c);
    for (i32 i = 0; i<c->nparams && vpush(x, ps[i]); i++) {}
}

static void vend(Xlat *x)
{
    Ctl     *c  = vframe(x);
    ValType *rs = vresults(x, c);
    if (!vcheckexact(x, rs, c->nresults)) {
        return;
    }
    if (c->op == CTL_IF) {
        // No else: the false edge carries the params as the results
        ValType *ps = vparams(x, c);
        b32      ok = c->nparams == c->nresults;
        for (i32 i = 0; ok && i<c->nparams; i++) {
            ok = vsub(x, ps[i], rs[i]);
        }
        if (!ok) {
            vmismatch(x);
            return;
        }
    }
    if (vhookctl(x, WOP_END, c)) {
        xend(x, c);
    }
    Ctl f = x->ctl[--x->nctl];
    x->nopd = f.height;
    x->top  = f.base;
    vuninit(x, f.inits);
    if (x->nctl) {
        rs = vresults(x, &f);
        for (i32 i = 0; i<f.nresults && vpush(x, rs[i]); i++) {}
    }
}

// The label l, or 0 with "unknown label" recorded.
static Ctl *vtarget(Xlat *x, u32 l)
{
    if (l >= (u32)x->nctl) {
        vunknown(x, UK_LABEL, l);
        return 0;
    }
    return x->ctl + x->nctl - 1 - l;
}

// The top n entries become ts, the label's types, after a conditional
// branch: retyped in place, keeping their locations, or in unreachable
// code popped (those there are) and pushed afresh. A nonzero top keeps
// one more entry above them, which becomes that type (br_on_null).
static void vrelabel(Xlat *x, ValType *ts, i32 n, ValType top)
{
    i32 k = top ? 1 : 0;
    if (vframe(x)->unreachable) {
        vdrop(x, n+k);
        for (i32 i = 0; i<n && vpush(x, ts[i]); i++) {}
        if (top) {
            vpush(x, top);
        }
    } else {
        for (i32 i = 0; i < n; i++) {
            x->opd[x->nopd-k-n+i].type = ts[i];
        }
        if (top) {
            x->opd[x->nopd-1].type = top;
        }
        x->v->moved += n;
    }
}

// br_on_null (M9): [ts (ref null ht)] -> [ts (ref ht)], taken on null.
// The reference peeks for ht, a mismatch if the top is no reference. A
// retyped entry keeps its width, so only the unreachable case's fresh
// pushes can grow the frame, and vpush checks those.
static void vbronnull(Xlat *x, Ctl *t, ValType *ts, i32 n)
{
    x->v->moved++;
    ValType ref = vtypeat(x, 0);
    if (ref && !vrefish(ref)) {
        vmismatch(x);
        return;
    }
    if (!vhas(x, 1) || !vcheck(x, ts, n, 1)) {
        return;
    }
    if (vhook(x, WOP_BRONNULL)) {
        xbr(x, WOP_BRONNULL, t);
    }
    vrelabel(x, ts, n, vnonnull(ref));
}

// br_on_non_null (M9): the label's types end in a reference (ref? ht),
// and [ts (ref null ht)] -> [ts], taken when not null, carrying it.
static void vbronnonnull(Xlat *x, Ctl *t, ValType *ts, i32 n)
{
    if (!n || !vtisref(ts[n-1])) {
        vmismatch(x);
        return;
    }
    ValType want = ts[n-1] | VT_NULLABLE;
    if (!vcheck(x, &want, 1, 0) || !vcheck(x, ts, n-1, 1)) {
        return;
    }
    if (vhook(x, WOP_BRONNONNULL)) {
        xbr(x, WOP_BRONNONNULL, t);
    }
    vdrop(x, 1);
    vrelabel(x, ts, n-1, 0);
}

static void vbr(Xlat *x, Reader *r, i32 wop)
{
    u32 l = readu32(r);
    if (x->err->status) {
        return;
    }
    Ctl *t = vtarget(x, l);
    if (!t) {
        return;
    }
    Vlabel   lb   = vlabel(x, t);
    ValType *ts   = lb.types;
    i32      n    = lb.n;
    ValType  cond = VT_I32;
    if (wop == WOP_BR) {
        if (!vcheck(x, ts, n, 0)) {
            return;
        }
        if (vhook(x, wop)) {
            xbr(x, wop, t);
        }
        vunreachable(x);
        return;
    }

    if (wop == WOP_BRONNULL) {
        vbronnull(x, t, ts, n);
        return;
    } else if (wop == WOP_BRONNONNULL) {
        vbronnonnull(x, t, ts, n);
        return;
    }

    // br_if: the values stay, retyped to the label's
    if (!vcheck(x, &cond, 1, 0) || !vcheck(x, ts, n, 1) ||
        !vroom(x, n+1, ts, n)) {
        return;
    }
    if (vhook(x, wop)) {
        xbr(x, wop, t);
    }
    vdrop(x, 1);
    vrelabel(x, ts, n, 0);
}

// br_table: check a label's types against the operands below the index,
// as the reference does, by peeking: an entry that isn't there matches,
// and the pop that follows finds it missing.
static b32 vbrlabel(Xlat *x, Ctl *t, i32 arity)
{
    Vlabel   lb    = vlabel(x, t);
    ValType *ts    = lb.types;
    i32      n     = lb.n;
    i32      avail = vavail(x);
    if (n != arity) {
        return vmismatch(x);
    }
    x->v->extra += n;
    for (i32 i = 0; i < n; i++) {
        i32 depth = n - i;
        if (depth<avail && !vsub(x, x->opd[x->nopd-1-depth].type, ts[i])) {
            return vmismatch(x);
        }
    }
    t->stamp = x->v->ninstr;
    return 1;
}

static void vbrtable(Xlat *x, Reader *r)
{
    u8 *at = r->beg;
    u32 n  = readu32(r);
    if (!x->err->status && n>(uz)vleft(x, r)) {
        failat(r, at, SWASHM_MALFORMED, "length out of bounds");
    }
    Reader labels = *r;
    u32    dflt   = 0;
    for (i64 i = 0; i<=n && !x->err->status; i++) {
        dflt = readu32(r);                  // decode them all first
    }
    if (x->err->status) {
        return;
    }
    x->v->extra += (i64)n + 1;

    // The default first, then each target in order, as the reference
    Ctl *d = vtarget(x, dflt);
    if (!d) {
        return;
    }
    i32 arity = vlabel(x, d).n;
    if (!vbrlabel(x, d, arity)) {
        return;
    }
    Ctl  *c       = vframe(x);
    Ctl **targets = 0;
    if (!c->unreachable && !c->dead) {
        targets = makeback<Ctl *>(x->scratch, (iz)n + 1);
        if (!targets) {
            voom(x);
            return;
        }
        targets[n] = d;
    }
    for (u32 i = 0; i < n; i++) {
        Ctl *t = vtarget(x, readu32(&labels));
        if (!t) {
            return;
        }
        if (t->stamp!=x->v->ninstr && !vbrlabel(x, t, arity)) {
            return;
        }
        if (targets) {
            targets[i] = t;
        }
    }

    ValType index = VT_I32;
    if (!vcheck(x, &index, 1, 0) || !vhas(x, 1+arity)) {
        return;
    }
    x->v->moved += arity;
    if (vhook(x, WOP_BRTABLE)) {
        xbrtable(x, targets, (i32)n + 1);
    }
    vunreachable(x);
}

static void vcontrol(Xlat *x, Reader *r, i32 wop, u8 *at)
{
    switch (wop) {
    case WOP_UNREACHABLE:
        if (vhook(x, wop)) {
            xmisc(x, IR_TRAP, SWASHM_TRAP_UNREACHABLE, 0);
        }
        vunreachable(x);
        return;
    case WOP_BLOCK:
    case WOP_LOOP:
    case WOP_IF:
        vblock(x, r, wop);
        return;
    case WOP_ELSE:
        velse(x, r, at);
        return;
    case WOP_END:
        vend(x);
        return;
    case WOP_BR:
    case WOP_BRIF:
    case WOP_BRONNULL:
    case WOP_BRONNONNULL:
        vbr(x, r, wop);
        return;
    case WOP_BRTABLE:
        vbrtable(x, r);
        return;
    case WOP_RETURN: {
        ValType *ts = vresults(x, x->ctl);
        if (!vcheck(x, ts, x->ctl->nresults, 0)) {
            return;
        }
        if (vhook(x, wop)) {
            xreturn(x);
        }
        vunreachable(x);
        return;
    }
    }
    affirm(0);
}


// The loop

// One instruction, at least its opcode byte present.
static void vinstr(Xlat *x, Reader *r)
{
    u8 *at       = r->beg;
    u32 features = x->m->features;
    u32 prefix   = 0;
    u32 code     = *r->beg++;
    if ((code==0xfc && (features & SWASHM_F_POSTMVP)) ||
        (code==0xfb && (features & SWASHM_F_GC))) {
        prefix = code;
        code   = readu32(r);
        if (prefix==0xfb && !x->m->gcops) {
            x->m->gcops = 1;    // the store's mode (gcmodeof); read only
        }                       //   when re-validating (M14's vstackat)
    } else if (code==0xfd && (features & SWASHM_F_SIMD)) {
        code = readu32(r);
        if (!x->err->status) {
            validsimd(x, r, code);
        }
        return;
    }
    if (x->err->status) {
        return;
    }

    i32 wop = wasmoprow(prefix, code);
    if (!prefix && (code==0xfb || code==0xd3) &&     // 0xfb, ref.eq: §5.6
        (features & SWASHM_F_FUNCREFS) && !(features & SWASHM_F_GC)) {
        failat(r, at, SWASHM_LIMIT, "unsupported feature: gc");
        return;
    }
    if (wop<0 || !(wasmops[wop].feature & features) ||
        (wop==WOP_RETURNCALLREF && !(features & SWASHM_F_TAILCALL))) {
        failat(r, at, SWASHM_MALFORMED, "illegal opcode");
        return;
    }
    switch (wasmops[wop].cls) {
    case WC_SIMPLE:  vsimple(x, wop);          return;
    case WC_CONST:   vconst(x, r, wop);        return;
    case WC_CONTROL: vcontrol(x, r, wop, at);  return;
    case WC_CALL:    vcall(x, r, wop);         return;
    case WC_PARAM:   vparam(x, r, wop);        return;
    case WC_LOCAL:   vlocal(x, r, wop);        return;
    case WC_GLOBAL:  vglobal(x, r, wop);       return;
    case WC_MEMORY:  vmemory(x, r, wop);       return;
    case WC_TABLE:   vtable(x, r, wop);        return;
    case WC_BULK:    vbulk(x, r, wop);         return;
    case WC_REF:     vref(x, r, wop);          return;
    case WC_EXN:     validexn(x, r, wop);      return;
    case WC_GC:      validgc(x, r, wop);       return;
    }
    affirm(0);
}

// The body ran out with frames open, at an instruction boundary. The
// reference reads on past the entry into what follows, so report what
// it would in the cases the suites test: the module's end, a following
// 0x0b closing the function, else a missing end.
static void vtruncated(Xlat *x, Reader *r)
{
    char const *msg = "END opcode expected";
    if (r->end == x->ld->base+x->ld->len) {
        msg = "unexpected end of section or function";
    } else if (*r->end==0x0b && x->nctl==1) {
        msg = "section size mismatch";
    }
    failat(r, r->end, SWASHM_MALFORMED, msg);
}

// Decode, validate and translate one instruction, then charge its work.
// Before it, the last one's results are on the stack: a call's return
// cell takes its reference map then (M10).
static void xrefstep(Xlat *);           // xlat_exn.cpp
static void xprobe(Xlat *);             // xlat.cpp

static void vstep(Xlat *x, Reader *r)
{
    if (r->beg == r->end) {
        vtruncated(x, r);
        return;
    }
    if (x->t) {
        xrefstep(x);
    }
    Vstate *v = x->v;
    x->at = (i32)(r->beg - r->base);
    if (x->t) {
        xprobe(x);
    }
    x->out = Operand{};
    v->ninstr++;
    v->moved = 0;
    v->extra = 0;
    v->addr  = VT_I32;
    vinstr(x, r);
    x->ld->work -= 1 + (v->moved>2 ? v->moved-2 : 0) + v->extra;
    if (x->ld->work < 0) {
        failat(x->err, x->at, SWASHM_LIMIT, "module too complex");
    }
}

// Under FUNCREFS, with any local that is not defaultable: Vstate.inits,
// every parameter and every defaultable local set.
static b32 vlocalinits(Xlat *x, i32 nparams)
{
    i32 nondefault = 0;
    for (i32 i = nparams; i < x->nlocals; i++) {
        nondefault += !vtdefaultable(x->locals[i]);
    }
    if (!nondefault) {
        return 1;
    }
    LocalInits *li = &x->v->inits;
    li->set  = makeback<u32>(x->scratch, (x->nlocals + 31)/32);
    li->undo = makeback<i32>(x->scratch, nondefault);
    if (!li->set || !li->undo) {
        return voom(x);
    }
    li->capundo = nondefault;
    for (i32 i = 0; i < x->nlocals; i++) {
        if (i<nparams || vtdefaultable(x->locals[i])) {
            li->set[i>>5] |= 1u << (i&31);
        }
    }
    return 1;
}

// The locals: a vector of (count, type) runs, summed in 64 bits, then
// expanded after the parameters into x->locals, each run's type checked
// as the reference's check_local does (3.0). Sets x->stackbase, and
// under FUNCREFS Vstate.inits.
static b32 vlocals(Xlat *x, Reader *r, DefType *type)
{
    u8 *at    = r->beg;
    u32 nruns = readu32(r);
    if (!x->err->status && nruns>(uz)vleft(x, r)) {
        failat(r, at, SWASHM_MALFORMED, "length out of bounds");
    }
    Reader runs  = *r;
    u64    total = 0;
    for (u32 i = 0; i<nruns && !x->err->status; i++) {
        total += readu32(r);
        vvaltype(x, r);
    }
    if (x->err->status) {
        return 0;
    }
    if (total >= 1ull<<32) {
        failat(r, at, SWASHM_MALFORMED, "too many locals");
        return 0;
    }
    if (type->nparams+total > SWASHM_MAXLOCALS) {
        failat(x->err, x->at, SWASHM_LIMIT, "too many locals");
        return 0;
    }

    // Expanding them is work the input doesn't bound
    i32 n = type->nparams + (i32)total;
    x->ld->work -= n;
    if (x->ld->work < 0) {
        failat(x->err, x->at, SWASHM_LIMIT, "module too complex");
        return 0;
    }
    ValType *locals = makeback<ValType>(x->scratch, n);
    if (!locals) {
        return voom(x);
    }
    xcpy(locals, type->vals, type->nparams*(iz)sizeof(*locals));
    i32 k = type->nparams;
    for (u32 i = 0; i < nruns; i++) {
        u32     count = readu32(&runs);
        ValType t     = vvaltype(x, &runs);
        if (count && !vtypeok(x, t)) {     // an empty run has no local
            return 0;
        }
        for (u32 j = 0; j < count; j++) {
            locals[k++] = t;
        }
    }
    x->locals    = locals;
    x->nlocals   = n;
    x->stackbase = vslots(locals, n);
    if (x->stackbase > SWASHM_MAXFRAME) {
        return vframelimit(x);
    }
    return !(x->m->features & SWASHM_F_FUNCREFS) ||
           vlocalinits(x, type->nparams);
}

// Set up the Xlat for a body: the locals, ctl[0], then xbegin.
static b32 vstart(Xlat *x, Loader *ld, i32 funcidx, Reader *r, Code *code,
                  Vstate *v)
{
    swashm_Module *m = ld->m;
    affirm(funcidx>=m->nfuncimports && funcidx<m->nfuncs);
    x->ld      = ld;
    x->m       = m;
    x->err     = &ld->err;
    x->perm    = ld->perm;
    x->scratch = ld->scratch;
    x->code    = code;
    x->plain   = ld->plain;
    x->v       = v;
    x->at      = (i32)(r->beg - r->base);

    u32      typeidx = m->functypes[funcidx];
    DefType *type    = m->types + typeidx;
    code->funcidx = (u32)funcidx;
    code->typeidx = typeidx;
    if (!vlocals(x, r, type)) {
        return 0;
    }

    x->at  = (i32)(r->beg - r->base);
    x->top = x->stackbase;
    if (ld->debug) {
        ld->debug->start[funcidx-m->nfuncimports] = (u32)x->at;
    }
    Ctl c = {};
    c.op       = CTL_FUNC;
    c.bt       = BT_TYPE;
    c.type     = typeidx;
    c.nresults = (u16)type->nresults;
    c.base     = (u16)x->stackbase;
    if (!vpushctl(x, &c)) {
        return 0;
    }
    vtrace(x, -1);
    xbegin(x, code, type, x->locals, x->nlocals);
    return !x->err->status;
}

// After the final end: nothing may follow it in the entry.
static void vfinish(Xlat *x, Reader *r)
{
    if (x->err->status) {
        return;
    }
    if (r->beg != r->end) {
        failat(r, r->beg, SWASHM_MALFORMED, "section size mismatch");
        return;
    }
    vtrace(x, -2);
    xfinish(x);
}

// validfunc with the validator's state supplied, for unit_valid.
static void vfunc(Loader *ld, i32 funcidx, Reader *body, Code *code,
                  Vstate *v)
{
    byte *mark = ld->scratch->end;
    Xlat  x    = {};
    if (vstart(&x, ld, funcidx, body, code, v)) {
        while (x.nctl && !x.err->status) {
            vstep(&x, body);
        }
        vfinish(&x, body);
    }
    ld->scratch->end = mark;
}

// Validate and translate one code section entry, after its size.
static void validfunc(Loader *ld, i32 funcidx, Reader *body, Code *code)
{
    Vstate v = {};
    vfunc(ld, funcidx, body, code, &v);
}

// M14: validate and translate a body again, into a throwaway Code, up to
// the instruction at byte offset at, and copy the operand stack there to
// *ld->perm: its entries' types and home slots. Returns 0 if the body
// fails first, or ends before reaching at.
static Operand *vstackat(Loader *ld, i32 funcidx, Reader *body, i32 at,
                         i32 *n, i32 *top)
{
    Vstate   v    = {};
    Xlat     x    = {};
    Code     c    = {};
    Operand *r    = 0;
    byte    *mark = ld->scratch->end;
    if (vstart(&x, ld, funcidx, body, &c, &v)) {
        while (x.nctl && !x.err->status && body->beg-body->base<at) {
            vstep(&x, body);
        }
        if (!x.err->status && x.nctl && body->beg-body->base==at) {
            r = make<Operand>(ld->perm, x.nopd>0 ? x.nopd : 1);
            if (r) {
                xcpy(r, x.opd, x.nopd*(iz)sizeof(*r));
                *n   = x.nopd;
                *top = x.top;
            }
        }
    }
    ld->scratch->end = mark;
    return r;
}
