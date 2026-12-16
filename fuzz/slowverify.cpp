// slowverify.cpp: an independent, slow IR checker, verify's oracle (§9.5)
//
// slowverify(m, c, scratch) answers what verify (src/verify.cpp) answers,
// written again from defs.cpp's format comments with nothing shared but
// the tables there (irinfo, irformats' cell and branch counts, the
// flags). It does not read the roles strings: each format's fields are
// spelled out below, so a wrong roles string disagrees too. It favors
// plainness over speed: an array of instruction starts, binary searches,
// the offset map decoded whole. Readings of the contract are verify's,
// listed in its header comment.
//
// Included after the unity build (src/swashm.cpp with SWASHM_TEST), by
// fuzz/fuzz_verify.cpp and tests/unit_verify.inc. Scratch must hold 8
// bytes per cell plus 8 per offset map byte; it traps otherwise, since
// that is the harness's mistake. Owner: M2 verify; M6 tail adds the tail
// call rules, M7 memx MEMX, LANEMEMX and TCALLI64, M9 refx TCALLR (CALLR,
// BRNULL, BRNONNULL and REFASNN need nothing but their formats), M10
// exnfront THROW and the exception tables (slowexn).
//
// This is free and unencumbered software released into the public domain.

// Traps in every build: a failure is the harness's or the oracle's bug.
#define slowassert(c)  while (!(c)) __builtin_trap()

struct SlowState {
    swashm_Module *m;
    Code          *c;
    i32            frame;
    i32           *starts;          // instruction starts, increasing
    i32            nstarts;
};

// An instruction's cell count, or 0 if it doesn't fit in avail cells.
static i64 slowlen(Cell *ip, i64 avail)
{
    if (avail < 1) {
        return 0;
    }
    u64 op = ip[0].op;
    if (op >= (u64)IR_COUNT) {
        return 0;
    }
    i64 cells = 0;
    switch (irinfo[op].format) {
    case FMT_N:                                         cells = 1; break;
    case FMT_DK: case FMT_DAK: case FMT_BRC: case FMT_BRCI:
    case FMT_BRM: case FMT_BRDA: case FMT_CALL: case FMT_CALLI:
    case FMT_BULK: case FMT_LANEMEM: case FMT_DASI:     cells = 3; break;
    case FMT_DV: case FMT_BRCM: case FMT_SHUF:
    case FMT_BRCK: case FMT_BRAI: case FMT_BRAS:        cells = 4; break;
    case FMT_MEMX: case FMT_LANEMEMX:                   cells = 4; break;
    case FMT_BRTAB:
        if (avail < 3) {
            return 0;
        }
        cells = 3 + 1 + (i64)ip[2].w.lo;
        break;
    default:                                            cells = 2; break;
    }
    slowassert(irinfo[op].format==FMT_BRTAB ||
           cells==irformats[irinfo[op].format].cells);
    return cells<=avail ? cells : 0;
}

// Slot counts of a function type: params in p, results in r.
struct SlowType { b32 ok; i64 p, r; };

static SlowType slowtype(swashm_Module *m, i64 t)
{
    SlowType r = {};
    if (t<0 || t>=m->ntypes) {
        return r;
    }
    DefType *d = &m->types[t];
    if (d->kind != DT_FUNC) {
        return r;
    }
    for (i32 i = 0; i < d->nparams + d->nresults; i++) {
        i64 w = (d->vals[i] & 0xff)==VT_V128 ? 2 : 1;
        if (i < d->nparams) {
            r.p += w;
        } else {
            r.r += w;
        }
    }
    r.ok = 1;
    return r;
}

static i64 slowmax(i64 a, i64 b)
{
    return a>b ? a : b;
}

// Index i of kind k.
static b32 slowindex(swashm_Module *m, i32 k, i64 i)
{
    if (i < 0) {
        return 0;
    }
    switch (k) {
    case XK_FUNC:   return i < m->nfuncs;
    case XK_CODE:   return i < (i64)m->nfuncs - m->nfuncimports;
    case XK_TYPE:   return i < m->ntypes;
    case XK_TABLE:  return i < m->ntables;
    case XK_MEM:    return i < m->nmems;
    case XK_GLOBAL: return i < m->nglobals;
    case XK_ELEM:   return i < m->nelems;
    case XK_DATA:   return i < m->ndatas;
    case XK_TAG:    return i < m->ntags;
    case XK_FTABLE:
        if (i >= m->ntables) {
            return 0;
        }
        ValType t = m->tables[i].type;
        switch (t & 0xff) {
        case HT_FUNC:
        case HT_NOFUNC:
            return 1;
        case VT_CONCRETE:
            return slowtype(m, (i64)(t >> VT_INDEX)).ok;
        }
        return 0;
    }
    return 0;
}

// Slot checks: one value of w slots, one scalar, a span of n.
static b32 slowval(SlowState *s, i64 slot, i64 w)
{
    return slot + w <= s->frame;
}

static b32 slowspan(SlowState *s, i64 slot, i64 n)
{
    return slot + n <= s->frame;
}

// Whether cell t is an instruction start.
static b32 slowisstart(SlowState *s, i64 t)
{
    i32 lo = 0;
    i32 hi = s->nstarts - 1;
    while (lo <= hi) {
        i32 mid = (lo + hi) / 2;
        if (s->starts[mid] == t) {
            return 1;
        } else if (s->starts[mid] < t) {
            lo = mid + 1;
        } else {
            hi = mid - 1;
        }
    }
    return 0;
}

// Whether op reads an operand from acc: an acc variant (irops_acc.inc).
static b32 slowaccop(u64 op)
{
    u32 fl = irinfo[op].flags;
    return (fl&ACCD) || (fl&ACCA) || (fl&ACCB) || (fl&ACCC);
}

// A branch cell at cell j: lands on a start that is no acc variant, pays
// when backward, and x is 0 unless dst says it is a span of n slots.
static b32 slowbranch(SlowState *s, i64 j, b32 dst, i64 n)
{
    Cell b = s->c->ir[j];
    i64  t = j + b.br.disp;
    if (!slowisstart(s, t) || slowaccop(s->c->ir[t].op)) {
        return 0;
    }
    if (t<=j && b.br.cost==0) {
        return 0;
    }
    return dst ? slowspan(s, b.br.x, n) : b.br.x==0;
}

// One instruction at cell at, len cells.
static b32 slowinsn(SlowState *s, i64 at, i64 len)
{
    swashm_Module *m  = s->m;
    Cell          *ip = s->c->ir + at;
    IrInfo         in = irinfo[ip[0].op];
    i64            w  = in.width;
    i32            x1 = irx1(in.flags);
    i32            x2 = irx2(in.flags);
    i64 d = ip[1].r.d, a = ip[1].r.a, b = ip[1].r.b, cc = ip[1].r.c;
    i64 lo = ip[2 < len ? 2 : 0].w.lo;
    i64 hi = ip[2 < len ? 2 : 0].w.hi;
    i64 imm = ip[1].ri.i;
    b32 mx  = in.format==FMT_MEMX || in.format==FMT_LANEMEMX;

    if (in.flags & (STUB|LINKED)) {
        return 0;
    }
    // Which formats may carry indexes, and where: MEMX and LANEMEMX
    // name a memory in cell 3, whose w.hi is 0, and cell 2 is any offset
    b32 xri = in.format==FMT_DX || in.format==FMT_CALLX ||
              in.format==FMT_THROW;
    b32 xw  = in.format==FMT_CALL || in.format==FMT_CALLI ||
              in.format==FMT_BULK;
    if ((x1 && !xri && !xw && !mx) || (x2 && !xw) || (xri && (!x1 || x2))) {
        return 0;
    }
    if (mx && (x1!=XK_MEM || x2 || !slowindex(m, x1, ip[3].w.lo) ||
               ip[3].w.hi!=0)) {
        return 0;
    }
    if (xri && !slowindex(m, x1, (u32)imm)) {
        return 0;
    }
    if (xw) {
        if (x1 ? !slowindex(m, x1, lo) : lo!=0) return 0;
        if (x2 ? !slowindex(m, x2, hi) : hi!=0) return 0;
    }

    switch (in.format) {
    case FMT_N:
        return 1;
    case FMT_A:
        return d==0 && slowval(s, a, w) && b==0 && cc==0;
    case FMT_D:
        return 0;                       // ENTER only, a STUB
    case FMT_DA:
        return slowval(s, d, w) && slowval(s, a, w) && b==0 && cc==0;
    case FMT_DAB:
        return slowval(s, d, w) && slowval(s, a, w) && slowval(s, b, w) &&
               cc==0;
    case FMT_DABC:
        return slowval(s, d, w) && slowval(s, a, w) && slowval(s, b, w) &&
               slowval(s, cc, w);
    case FMT_DAI:
    case FMT_SAI:
    case FMT_DX:
        return slowval(s, d, w) && slowval(s, a, 1);
    case FMT_DI:
        return slowval(s, d, w) && a==0;
    case FMT_DK:
    case FMT_DV:
        return slowval(s, d, w) && a==0 && b==0 && cc==0;
    case FMT_DAK:
        return slowval(s, d, w) && slowval(s, a, w) && b==0 && cc==0;
    case FMT_MOVE:
        return slowspan(s, d, b) && slowspan(s, a, b) && cc==0;
    case FMT_BR:
        return slowbranch(s, at+1, 0, 0);
    case FMT_BRC:
        return d==0 && slowval(s, a, 1) && slowval(s, b, 1) &&
               slowbranch(s, at+2, 0, 0);
    case FMT_BRCI:
        return d==0 && slowval(s, a, 1) && slowbranch(s, at+2, 0, 0);
    case FMT_BRAI:                      // r.b imm16; lo the add's imm32
        return slowval(s, d, 1) && slowval(s, a, 1) && hi==0 &&
               slowbranch(s, at+3, 0, 0);
    case FMT_BRAS:
        return slowval(s, d, 1) && slowval(s, a, 1) && slowval(s, b, 1) &&
               hi==0 && slowbranch(s, at+3, 0, 0);
    case FMT_BRCK:                      // cell 2: any k
        return d==0 && slowval(s, a, 1) && b==0 && slowbranch(s, at+3, 0, 0);
    case FMT_BRM:
        return slowspan(s, d, b) && slowspan(s, a, b) && cc==0 &&
               slowbranch(s, at+2, 0, 0);
    case FMT_BRDA:
        return slowval(s, d, w) && slowval(s, a, w) && b==0 && cc==0 &&
               slowbranch(s, at+2, 0, 0);
    case FMT_BRCM:
        return slowspan(s, d, b) && slowspan(s, a, b) && slowval(s, cc, 1)
               && lo<=0x7fffffff && hi==0 && slowbranch(s, at+3, 0, 0);
    case FMT_BRTAB:
        if (d!=0 || !slowval(s, a, 1) || !slowspan(s, b, cc) || hi!=0) {
            return 0;
        }
        for (i64 j = 3; j < len; j++) {
            if (!slowbranch(s, at+j, 1, cc)) {
                return 0;
            }
        }
        return 1;
    case FMT_CALL: {
        if (x1 != XK_CODE) return 0;
        SlowType t = slowtype(m, m->functypes[m->nfuncimports + lo]);
        return t.ok && slowspan(s, d, slowmax(t.p, t.r)) && a==0 && b==0 &&
               cc==0;
    }
    case FMT_CALLX: {
        if (x1 != XK_FUNC) return 0;
        SlowType t = slowtype(m, m->functypes[imm]);
        return t.ok && slowspan(s, d, slowmax(t.p, t.r)) && a==0;
    }
    case FMT_CALLI: {
        if (x1 != XK_TYPE) return 0;
        SlowType t = slowtype(m, lo);
        return t.ok && slowspan(s, d, slowmax(t.p, t.r)) &&
               slowval(s, a, 1) && b==0 && cc==0;
    }
    case FMT_RETN:
        return d==0 && slowspan(s, a, b) && cc==0;
    case FMT_FUEL:
        return ip[1].w.lo>=1 && ip[1].w.lo<=0x7fffffff && ip[1].w.hi==0;
    case FMT_BULK:
        if (!(in.flags & PRODUCES) && d!=0) return 0;
        return slowval(s, d, 1) && slowval(s, a, 1) && slowval(s, b, 1) &&
               slowval(s, cc, 1);
    case FMT_TRAP:
        return ip[1].w.lo>=SWASHM_TRAP_UNREACHABLE &&
               ip[1].w.lo<=SWASHM_TRAP_INTERNAL && ip[1].w.hi==0;
    case FMT_SEL:
        return slowval(s, d, w) && slowval(s, a, w) && slowval(s, b, w) &&
               slowval(s, cc, 1);
    case FMT_SPLAT:
        return slowval(s, d, w) && slowval(s, a, 1) && b==0 && cc==0;
    case FMT_TEST:
        return slowval(s, d, 1) && slowval(s, a, w) && b==0 && cc==0;
    case FMT_SHIFT:
        return slowval(s, d, w) && slowval(s, a, w) && slowval(s, b, 1) &&
               cc==0;
    case FMT_LANEGET:
        return slowval(s, d, 1) && slowval(s, a, w) && b==0;
    case FMT_LANESET:
        return slowval(s, d, w) && slowval(s, a, w) && slowval(s, b, 1);
    case FMT_SHUF:
        return slowval(s, d, w) && slowval(s, a, w) && slowval(s, b, w) &&
               cc==0;
    case FMT_LANEMEM:
        return slowval(s, d, w) && slowval(s, a, 1) && slowval(s, b, w) &&
               hi==0;
    case FMT_MEMX:                      // d the loaded or stored value
        return slowval(s, d, w) && slowval(s, a, 1) && b==0 && cc==0;
    case FMT_LANEMEMX:
        return slowval(s, d, w) && slowval(s, a, 1) && slowval(s, b, w);
    case FMT_DABI:                      // r.c a count, masked
        return slowval(s, d, w) && slowval(s, a, w) && slowval(s, b, w);
    case FMT_DASI:                      // r.b a count, masked; lo offset
        return slowval(s, d, w) && slowval(s, a, 1) && cc==0 && hi==0;
    case FMT_THROW: {                   // d the payload's base, imm a tag
        if (x1 != XK_TAG) return 0;
        SlowType t = slowtype(m, m->tagtypes[imm]);
        return t.ok && slowspan(s, d, t.p) && a==0;
    }
    }
    return 0;                           // a format this checker doesn't know
}

// Decode the offset map's cells into an array, or return count -1 if it
// is malformed: each pair two LEB128s of at most 10 bytes, cells from
// deltas, all below len.
struct SlowMap { i64 *cells; i64 count; };

static SlowMap slowmap(Code *c, Arena *scratch)
{
    SlowMap r = {};
    r.cells = makeback<i64>(scratch, (iz)c->noffmap + 1);
    slowassert(r.cells);
    u8 *p   = c->offmap;
    u8 *end = c->offmap + c->noffmap;
    i64 cell = 0;
    while (p < end) {
        u64 vals[2] = {};
        for (i32 k = 0; k < 2; k++) {
            i32 nbytes = 0;
            for (;;) {
                if (p==end || nbytes==10) {
                    r.count = -1;
                    return r;
                }
                u8 byte = *p++;
                if (nbytes < 9) {
                    vals[k] |= (u64)(byte & 0x7f) << (7*nbytes);
                } else if (byte & 0x7f) {
                    vals[k] = ~(u64)0;
                }
                nbytes++;
                if (!(byte & 0x80)) {
                    break;
                }
            }
        }
        if (vals[0] >= (u64)c->len) {
            r.count = -1;
            return r;
        }
        cell += (i64)vals[0];
        if (cell >= c->len) {
            r.count = -1;
            return r;
        }
        r.cells[r.count++] = cell;
    }
    return r;
}

static b32 slowhas(SlowMap map, i64 cell)
{
    for (i64 lo = 0, hi = map.count; lo < hi;) {
        i64 mid = lo + (hi - lo)/2;
        if (map.cells[mid] < cell) {
            lo = mid + 1;
        } else if (map.cells[mid] > cell) {
            hi = mid;
        } else {
            return 1;
        }
    }
    return 0;
}

// The tail call rules at instruction k, if it is one (§11.1): the
// callee's result slots are the function's, and TCALLX, TCALLI, TCALLI64
// and TCALLR are followed by RETN base, R. Its indexes are already
// checked.
static b32 slowtail(SlowState *s, i32 k)
{
    swashm_Module *m  = s->m;
    Code          *c  = s->c;
    Cell          *ip = c->ir + s->starts[k];
    u64            ty = 0;
    switch (ip[0].op) {
    case IR_TCALL:  ty = m->functypes[m->nfuncimports + ip[2].w.lo];  break;
    case IR_TCALLX: ty = m->functypes[ip[1].ri.i];                    break;
    case IR_TCALLI: ty = ip[2].w.lo;                                  break;
    case IR_TCALLI64: ty = ip[2].w.lo;                                break;
    case IR_TCALLR: ty = ip[2].w.lo;                                  break;
    default:        return 1;
    }
    SlowType t = slowtype(m, (i64)ty);
    if (!t.ok || t.r!=c->rslots) {
        return 0;
    }
    if (ip[0].op == IR_TCALL) {
        return 1;
    }
    if (k+1 >= s->nstarts) {
        return 0;
    }
    Cell *next = c->ir + s->starts[k+1];
    return next[0].op==IR_RETN && next[1].r.a==ip[1].r.d &&
           next[1].r.b==c->rslots;
}

// Whether the RefMap at cell exists, by a scan.
static b32 slowrefmap(Code *c, i64 cell)
{
    for (i32 i = 0; i < c->nrefmaps; i++) {
        if (c->refmaps[i].cell == cell) {
            return 1;
        }
    }
    return 0;
}

// The exception tables (M10, §11.7), by verify's readings, pairwise.
static b32 slowexn(SlowState *s)
{
    swashm_Module *m = s->m;
    Code          *c = s->c;
    if (c->ncatches<0 || c->nclauses<0 || c->nrefmaps<0 ||
        c->nrefnodes<0 || c->nreflocals<0) {
        return 0;
    }
    if ((c->ncatches && !c->catches) || (c->nclauses && !c->clauses) ||
        (c->nrefmaps && !c->refmaps) || (c->nrefnodes && !c->refnodes) ||
        (c->nreflocals && !c->reflocals)) {
        return 0;
    }
    if (!c->nrefnodes && c->nrefmaps) {
        return 0;
    }
    i64 next = 0;                       // the next entry's first clause
    for (i32 i = 0; i < c->ncatches; i++) {
        Catch *k = c->catches + i;
        if (k->start<0 || k->end<k->start || k->end>c->len ||
            k->parent<-1 || k->parent>=i) {
            return 0;
        }
        // Every earlier entry is an ancestor, holding it, or ends before
        for (i32 j = 0; j < i; j++) {
            b32 anc = 0;
            for (i32 p = k->parent; p >= 0; p = c->catches[p].parent) {
                anc |= p == j;
            }
            Catch *o = c->catches + j;
            if (anc ? o->start>k->start || o->end<k->end
                    : o->end>k->start) {
                return 0;
            }
        }
        // and every entry between its parent and it descends from the
        // parent: try_table order, which the above alone misses for an
        // empty range at its parent's end, after a sibling of the parent
        for (i32 j = k->parent + 1; j < i; j++) {
            i32 p = c->catches[j].parent;
            for (; p > k->parent; p = c->catches[p].parent) {}
            if (p != k->parent) {
                return 0;
            }
        }
        if (k->clause!=next || k->nclauses<0 ||
            (i64)k->clause+k->nclauses > c->nclauses) {
            return 0;
        }
        for (i64 q = next; q < next+k->nclauses; q++) {
            Clause *cl = c->clauses + q;
            i64     n  = 0;
            if (cl->kind==CL_CATCH || cl->kind==CL_CATCHREF) {
                if (!slowindex(m, XK_TAG, cl->tag)) {
                    return 0;
                }
                SlowType t = slowtype(m, m->tagtypes[cl->tag]);
                if (!t.ok) {
                    return 0;
                }
                n = t.p + (cl->kind == CL_CATCHREF);
            } else if (cl->kind==CL_CATCHALL || cl->kind==CL_CATCHALLREF) {
                if (cl->tag) {
                    return 0;
                }
                n = cl->kind == CL_CATCHALLREF;
            } else {
                return 0;
            }
            i64 t = cl->br.br.disp;
            if (!slowisstart(s, t) || slowaccop(c->ir[t].op) ||
                !slowspan(s, cl->br.br.x, n)) {
                return 0;
            }
            if ((t<=k->start || t<k->end) && cl->br.br.cost==0) {
                return 0;
            }
        }
        next += k->nclauses;
    }
    if (next != c->nclauses) {
        return 0;
    }
    for (i32 i = 0; i < c->nrefnodes; i++) {
        RefNode *n = c->refnodes + i;
        if (n->n<1 || !slowval(s, n->slot, n->n) || n->up<-1 ||
            n->up>=i) {
            return 0;
        }
    }
    for (i32 i = 0; i < c->nrefmaps; i++) {
        RefMap *p = c->refmaps + i;
        if (p->cell<0 || p->cell>=c->len || p->top<-1 ||
            p->top>=c->nrefnodes || (i && p[-1].cell>=p->cell)) {
            return 0;
        }
    }
    for (i32 i = 0; i < c->nreflocals; i++) {
        RefSpan *r = c->reflocals + i;
        if (r->n<1 || !slowval(s, r->slot, r->n) ||
            (i && (i64)r[-1].slot+r[-1].n>r->slot)) {
            return 0;
        }
    }
    if (!c->nrefnodes) {
        return 1;
    }
    for (i32 k = 0; k < s->nstarts; k++) {  // the pause points' maps
        u32 fl = irinfo[c->ir[s->starts[k]].op].flags;
        u32 pf = k ? irinfo[c->ir[s->starts[k-1]].op].flags : 0;
        b32 ret = (pf & CALLS) && !(pf & TERMINATOR);
        if (((fl & CHARGES) || (fl & CALLS) || ret) &&
            !slowrefmap(c, s->starts[k])) {
            return 0;
        }
    }
    return 1;
}

// The oracle: whether verify should accept c.
static b32 slowverify(swashm_Module *m, Code *c, Arena scratch)
{
    if (!m || !c->ir || c->len<=0) {
        return 0;
    }
    i64 frame = c->frameslots;
    if ((i64)c->zfrom + 4 > frame || (i64)c->zfrom + c->zcount > frame) {
        return 0;
    }
    if (c->cost > 0x7fffffffu) {
        return 0;
    }
    i64 fi = c->funcidx;
    if (fi<m->nfuncimports || fi>=m->nfuncs || m->functypes[fi]!=c->typeidx) {
        return 0;
    }
    for (i64 k = 0; k < m->nfuncs-m->nfuncimports; k++) {
        if (c==m->codes+k && k!=fi-m->nfuncimports) {
            return 0;               // in m->codes, at another's place
        }
    }
    SlowType t = slowtype(m, c->typeidx);
    if (!t.ok || t.p!=c->pslots || t.r!=c->rslots || t.p>frame || t.r>frame) {
        return 0;
    }
    if (c->noffmap<0 || (c->noffmap>0 && !c->offmap)) {
        return 0;
    }

    SlowState s = {};
    s.m      = m;
    s.c      = c;
    s.frame  = (i32)frame;
    s.starts = makeback<i32>(&scratch, c->len);
    slowassert(s.starts);
    for (i64 i = 0; i < c->len;) {
        i64 len = slowlen(c->ir + i, c->len - i);
        if (!len) {
            return 0;
        }
        s.starts[s.nstarts++] = (i32)i;
        i += len;
    }
    Cell *lastip = c->ir + s.starts[s.nstarts-1];
    if (!(irinfo[lastip->op].flags & TERMINATOR)) {
        return 0;
    }

    SlowMap map = slowmap(c, &scratch);
    if (map.count < 0) {
        return 0;
    }
    for (i32 k = 0; k < map.count-1; k++) {
        slowassert(map.cells[k] <= map.cells[k+1]);
    }

    b32 calls = 0;
    for (i32 k = 0; k < s.nstarts; k++) {
        i64 at  = s.starts[k];
        i64 end = k+1<s.nstarts ? s.starts[k+1] : c->len;
        u32 fl  = irinfo[c->ir[at].op].flags;
        if (!slowinsn(&s, at, end - at)) {
            return 0;
        }
        if ((fl & TRAPS) || (fl & CHARGES) || (fl & CALLS)) {
            if (!slowhas(map, at)) {
                return 0;
            }
        }
        if (fl & CALLS) {
            calls = 1;
        }
        if (!slowtail(&s, k)) {
            return 0;
        }
        if (slowaccop(c->ir[at].op)) {
            // the instruction before wrote the field's slot and acc
            if (k == 0) {
                return 0;
            }
            Cell *p    = c->ir + s.starts[k-1];
            Cell *q    = c->ir + at;
            u16   want = 0;
            if      (fl & ACCD) want = q[1].r.d;
            else if (fl & ACCA) want = q[1].r.a;
            else if (fl & ACCB) want = q[1].r.b;
            else                want = q[1].r.c;
            if (!(irinfo[p->op].flags & ACCPUT) || p[1].r.d!=want) {
                return 0;
            }
        }
    }
    return (!calls || c->cost>=1) && slowexn(&s);
}
