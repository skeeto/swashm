// verify.cpp: the IR verifier, the linker, the disassembler (§6.13)
//
// The verifier is the trusted half of translation: it reads only the IR,
// the format table, the Code fields and the module's counts and types,
// and shares no code with the translator. What it accepts, run() can
// execute without touching memory outside the frame, the function or the
// module's objects, and with fuel paid on every cycle (I1-I4, I10).
//
// Readings of the contract (defs.cpp) that the format table leaves open:
// - A field whose role is '.' holds 0, unless the format overlays it:
//   ri.i over r.b and r.c (DAI, SAI, DI, DX, CALLX), w or a branch cell
//   over all of cell 1 (FUEL, TRAP, BR). A word of cell 2 that holds no
//   index, count, cost or offset holds 0 too, as does every branch
//   cell's x but BRTAB's, and BULK's r.d when the op produces nothing.
// - MEMX and LANEMEMX (M7): cell 2 is any u64 offset, since memxea
//   (bulk.cpp, called from interp.cpp's memxop) adds it to the address
//   without wrapping; cell 3's w.lo is a memory, its w.hi 0. The M
//   ops in DX and BULK, and the 64 table ops, are checked as their 2.0
//   ops are, by their formats and flags.
// - u32 costs (FUEL, BRCM's fall, Code.cost) stay below 2^31, so no
//   handler's arithmetic on them can overflow or turn negative.
// - Code.offmap is noffmap bytes of pairs, each two unsigned LEB128s of
//   at most 10 bytes: the cell's delta from the previous pair's (from 0
//   for the first), then the byte offset's, which verify only skips.
//   Cells never decrease and stay below len. Every TRAPS, CHARGES and
//   CALLS instruction has a pair at its first cell; other pairs are
//   allowed.
// - An acc variant (ACCD, ACCA, ACCB, ACCC) follows an ACCPUT op whose
//   r.d is the field it reads from acc, and is no branch target. Not
//   the entry either, and no call returns to it, since nothing comes
//   before the entry and no call is ACCPUT.
// - A tail call's callee (TCALL, TCALLX, TCALLI, TCALLI64, TCALLR) has
//   this function's result slots, R: run() moves P arguments to
//   fp[0..P) of this frame, and the callee returns to this function's
//   caller. TCALLX, TCALLI, TCALLI64 and TCALLR are followed by RETN
//   base, R, which a host callee returns to (§11.1).
//   TCALL* are calls for I10: a self tail call pays its entry cost.
// - References (M9, §11.6): CALLR and TCALLR are CALLI's format with no
//   table, so cell 2's w.hi is 0, r.a a scalar slot (the reference,
//   whose word the handler checks, §4.7) and the base checked by cell
//   2's type; BRNULL and BRNONNULL are BRCM's, REFASNN's r.a RET1's.
//   The formats and flags say all of it: no op needs a rule of its own
//   but TCALLR's tail-call rules.
// - The Code's pslots and rslots equal its type's slot counts, its
//   funcidx is a defined function's whose type is typeidx, and zfrom + 4
//   <= frameslots, for CALLZ4's four stores.
// - Exceptions (M10, §11.7): Catch ranges lie in [0, len], each its
//   parent's (an earlier entry) or within it, after every entry since
//   that the range follows, in clause order: entry i's clauses come
//   right after entry i-1's. A clause's kind is CL_*, its tag a tag's
//   for the catch kinds and 0 for the others, its landing an
//   instruction start, costing at least 1 at or before the range's
//   start or inside it, and x plus its values (the tag's parameter
//   slots, plus 1 for the handle) within the frame. THROW's 't' is a
//   'b', the span its tag type's parameter slots. Nodes' spans (n >= 1)
//   lie in the frame and up names an earlier node or -1; maps have cells
//   increasing below len and tops naming a node or -1; reflocals' spans
//   (n >= 1) ascend, disjoint, within the frame. A Code without nodes
//   has no maps, unless it has a CodeGc (M11: aliases of traced locals
//   take no node); one with nodes or maps has a map at every CHARGES or
//   CALLS instruction's start and every non-TERMINATOR CALLS
//   instruction's return cell.
// - GC (M11, §11.8, vfgc): every op from IR_GCFIRST only in a GC module
//   (gcmodule), whose cage the handlers' check relies on (I13), and
//   there TRAP may carry the GC trap codes too. A struct access's ri.i
//   is its field's end fe, with s <= fe <= GC_MAXSTRUCT, s the op's
//   bytes (vfgcsize). An abstract cast's class (REFTEST, REFCAST in
//   ri.i, BRONCAST(F) in r.b) is a CK_* with or without CK_NULL, and
//   BRONCAST(F)'s cell 2 is 0. Every other op that names a type has it
//   in ri.i (DI, CAST) or cell 2's w.lo: a struct type for STRUCTNEW*,
//   any type for the casts, an array type for the rest; and the IR's
//   layout immediates are that type's own: STRUCTNEW*'s bytes its size,
//   STRUCTNEW4 and 8 only when every field has that size, r.a 0;
//   ARRAYNEWFIXED's r.a and ANEW's r.c the element size's log2, a power
//   of two, the V ops exactly the v128 elements (ARRAYNEW, ARRAYNEWV,
//   ARRAYFILL, ARRAYFILLV), ARRAYNEWD's r.a 0; a CAST's w.lo and a
//   T BRCAST's w.hi the depth | GC_CASTFINAL, depth at most
//   SWASHM_MAXSUBDEPTH, the T BRCAST's r.b 0 or CK_NULL. NEWS's base
//   span is the struct's field slots (two for a v128) or n x the
//   element's, at least 1; ACOPY's w.hi a slot (n); ANEW's and BULK's
//   w.hi the op's X2, or 0 for none, AFILL's and CAST's 0. Ops in DA,
//   DAB and AX have nothing beyond their slots: each handler checks
//   with the size it moves. A GC module's Code has a CodeGc, whose
//   arrays parallel its nodes, reflocal spans and maps: each pattern -1
//   or the start of a bitmap of its span's n bits within m->refbits, at
//   most PAT_SLOTS, with room in front of one longer than a word,
//   nlocals and every mapwasm non-negative (vfcodegc), unless it has no
//   nodes, maps or spans; other modules' Codes have none. M12's
//   GLOBALSETREF and TABLESETREF are DX as GLOBALSET and TABLESET, ri.i
//   a global or table, in any GC module: a barrier on a global or table
//   of another type only remembers what gcremember ignores. The set
//   barriers and the bulk ops' change no format and need no rule: their
//   slot words come from the checked access, and gc.cpp checks every
//   store buffer entry as a slot word again.
// - Probes (M14, §7.10): a PROBE only in a debug module (m->debug),
//   whose instances' marks its handler indexes with w.lo, so w.lo is
//   below m->debug->nprobes, and w.hi, the operand top the stack view
//   cross-checks, at most frameslots.
// - A Code in m->codes sits at its own function's place: CALL and TCALL
//   name code k, checked against function nfuncimports + k's type, and
//   run() takes the callee's slot counts from m->codes[k]. A tail call
//   moves pslots arguments out of the caller's frame, so a Code with
//   another function's fields there would read past it.
//
// verify's bitmaps of instruction starts and branch targets, one bit
// per cell each, are on the stack for up to VF_SMALL cells, else at the
// back of scratch, carved without a failpoint, so an injected OOM never
// fails verification. vfneed(len) bytes of scratch always hold them. If
// scratch is shorter verify returns 0: its caller (xfinish) checks the
// space first and reports SWASHM_OOM instead, so a failure is always a
// bug. Work is linear in len.
//
// This is free and unencumbered software released into the public domain.


// The verifier

enum : i32 {
    VF_MAXCOST = 0x7fffffff,        // u32 costs stay below 2^31
    VF_SMALL   = 2048,              // cells whose bitmaps fit the stack
};

struct VfSlots {                    // a function type's slot counts
    i32 p, r;
    b32 ok;                         // 0 if not a function type
};

// The slots taken by type t's parameters and its results.
static VfSlots vfslots(swashm_Module *m, u64 t)
{
    VfSlots r = {};
    if (t>=(u64)m->ntypes || m->types[t].kind!=DT_FUNC) {
        return r;
    }
    DefType *d  = m->types + t;
    i32      np = d->nparams;
    for (i32 i = 0; i < np+d->nresults; i++) {  // one loop: calls are hot
        i32 w = vtwidth(d->vals[i]);
        r.p += i<np ? w : 0;
        r.r += i<np ? 0 : w;
    }
    r.ok = 1;
    return r;
}

struct Vf {                         // one function's pass 1
    swashm_Module *m;
    Code          *c;
    u64           *tgt;             // branch targets in [0, hi)
    i32            hi;
    u64            type;            // vfcallspan's memo: the last type
    i32            span;            //   asked for and its answer
};

// What a call base needs above it: max(P, R) of type t, or -1.
static i32 vfcallspan(Vf *v, u64 t)
{
    if (t != v->type) {
        VfSlots s = vfslots(v->m, t);
        v->type = t;
        v->span = !s.ok ? -1 : s.p>s.r ? s.p : s.r;
    }
    return v->span;
}

static_assert(IR_TCALLX==IR_TCALL+1 && IR_TCALLI==IR_TCALL+2 &&
              IR_TCALLI64==IR_TCALL+4 && IR_TCALLR==IR_TCALL+6,
              "tail calls");

// The callee type of tail call ip, whose index vfinsn has checked: the
// function's, or TCALLI's, TCALLI64's or TCALLR's cell 2 w.lo.
static u64 vftailtype(swashm_Module *m, Cell *ip)
{
    switch (ip->op) {
    case IR_TCALL:  return m->functypes[m->nfuncimports + ip[2].w.lo];
    case IR_TCALLX: return m->functypes[ip[1].ri.i];
    }
    return ip[2].w.lo;
}

// Whether i is a valid index of kind k. A table for CALLI or CALLI64
// (XK_FTABLE) must also hold function references, whose words they
// follow.
static b32 vfindex(swashm_Module *m, i32 k, u32 i)
{
    i64 count = -1;
    switch (k) {
    case XK_FUNC:   count = m->nfuncs;                      break;
    case XK_CODE:   count = m->nfuncs - m->nfuncimports;    break;
    case XK_TYPE:   count = m->ntypes;                      break;
    case XK_TABLE:
    case XK_FTABLE: count = m->ntables;                     break;
    case XK_MEM:    count = m->nmems;                       break;
    case XK_GLOBAL: count = m->nglobals;                    break;
    case XK_ELEM:   count = m->nelems;                      break;
    case XK_DATA:   count = m->ndatas;                      break;
    case XK_TAG:    count = m->ntags;                       break;
    }
    if ((i64)i >= count) {
        return 0;
    }
    if (k == XK_FTABLE) {
        ValType t    = m->tables[i].type;
        u32     code = t & 0xff;
        if (code == VT_CONCRETE) {
            u32 ti = (u32)vtindex(t);
            return ti<(u32)m->ntypes && m->types[ti].kind==DT_FUNC;
        }
        return code==HT_FUNC || code==HT_NOFUNC;
    }
    return 1;
}

// An index word of kind k: valid, or 0 when the op has none.
static b32 vfword(swashm_Module *m, i32 k, u32 i)
{
    return k ? vfindex(m, k, i) : i==0;
}

enum : i32 {                        // classes of the roles letters
    VR_ZERO, VR_V, VR_S, VR_D, VR_N, VR_B, VR_ANY, VR_BAD,
};

// The class of a roles letter, branch-free: (r*9>>3) & 15 is a perfect
// hash of the ten letters, and the letter in its slot confirms a match.
static constexpr i32 vfrole(char r)
{
    i32 h = (u8)r*9>>3 & 15;
    return "dst.v?i??l?n??bc"[h]==r ? (i32)(0x6577476776710523u>>4*h & 15)
                                    : VR_BAD;
}

enum : u32 {
    VP_N       = 4*4,               // bits 16-18: the 'n' field, 4 if none
    VP_SPECIAL = 1u<<19,            // more to check than cell 1 and x == 0
    VP_CELLS   = 20,                // bits 20-22: the format's cells
    VP_BRANCH  = 23,                // bits 23-24: its first branch cell
};

#define VF_BIT(f)   ((u64)1 << FMT_##f)
static_assert(FMT_COUNT <= 64);

// A format's checks, packed: cell 1's four field classes, 4 bits each,
// fields the format overlays counted VR_ANY; where its span length is;
// whether it needs vfinsn's per-format cases; its cells and its first
// branch cell, so that verify reads one word per instruction.
static constexpr u32 vfpack(i32 f)
{
    u64 bit  = (u64)1 << f;
    u64 none = VF_BIT(N) | VF_BIT(BR) | VF_BIT(FUEL) | VF_BIT(TRAP) |
               VF_BIT(PROBE);
    u64 two  = VF_BIT(DAI) | VF_BIT(SAI) | VF_BIT(DI) | VF_BIT(DX) |
               VF_BIT(CALLX) | VF_BIT(THROW) | VF_BIT(CAST);
    u64 more = VF_BIT(N) | VF_BIT(FUEL) | VF_BIT(TRAP) | VF_BIT(DX) |
               VF_BIT(CALLX) | VF_BIT(CALL) | VF_BIT(CALLI) |
               VF_BIT(BULK) | VF_BIT(BRCM) | VF_BIT(BRTAB) |
               VF_BIT(LANEMEM) | VF_BIT(DASI) | VF_BIT(BRAI) |
               VF_BIT(BRAS) | VF_BIT(MEMX) | VF_BIT(LANEMEMX) |
               VF_BIT(THROW) | VF_BIT(PROBE);
    i32 nf = bit&none ? 0 : bit&two ? 2 : 4;    // fields roles describe
    u32 r  = (bit&more ? (u32)VP_SPECIAL : 0u) |
             (u32)irformats[f].cells<<VP_CELLS |
             (u32)irformats[f].branch<<VP_BRANCH;
    i32 n  = 4;
    for (i32 k = 0; k < 4; k++) {
        i32 cls = k<nf ? vfrole(irformats[f].roles[k]) : VR_ANY;
        if ((f==FMT_NEWS && k==1) || (f==FMT_ANEW && k==3)) {
            cls = VR_ANY;                       // a log2, which vfgc checks
        }
        r |= (u32)cls << 4*k;
        n  = cls==VR_N ? k : n;
    }
    return r | (u32)n<<VP_N;
}
#undef VF_BIT

struct VfPacks {
    u32 pk[FMT_COUNT];
};

static constexpr VfPacks vfmkpacks()
{
    VfPacks r = {};
    for (i32 f = 0; f < FMT_COUNT; f++) {
        r.pk[f] = vfpack(f);
    }
    return r;
}

static constexpr VfPacks vfpacks{vfmkpacks()};    // vfpack's, by format

// Whether every format's cells and branch cell fit their bits.
static constexpr b32 vfpacksok()
{
    for (i32 f = 0; f < FMT_COUNT; f++) {
        u32 pk = vfpacks.pk[f];
        if ((pk>>VP_CELLS & 7)!=irformats[f].cells ||
            (pk>>VP_BRANCH & 3)!=irformats[f].branch) {
            return 0;
        }
    }
    return 1;
}
static_assert(vfpacksok());

// A GC struct access's bytes, which its field end covers, else 0.
static i32 vfgcsize(i32 op)
{
    switch (op) {
    case IR_STRUCTGET8S:  case IR_STRUCTGET8U:  case IR_STRUCTSET8:  return 1;
    case IR_STRUCTGET16S: case IR_STRUCTGET16U: case IR_STRUCTSET16: return 2;
    case IR_STRUCTGET32:  case IR_STRUCTSET32:  case IR_STRUCTSETREF: return 4;
    case IR_STRUCTGET64:  case IR_STRUCTSET64:  case IR_STRUCTSETEXT: return 8;
    case IR_STRUCTGETV:   case IR_STRUCTSETV:                        return 16;
    }
    return 0;
}

// A GC op's immediates past cell 1's slots, per the header; base: NEWS's span
static b32 vfgc(Vf *v, Cell *ip, i32 *base)
{
    swashm_Module *m  = v->m;
    i32            op = accops.base[ip->op];
    i32            f  = irinfo[op].format;
    i32            s  = vfgcsize(op);
    u32            k  = f==FMT_BRCAST ? ip[1].r.b : (u32)ip[1].ri.i;
    u32            x2 = irinfo[op].flags>>20 & 15;
    if (!gcmodule(m) || s || op>IR_BRONCASTFT) {    // fe in [s, MAXSTRUCT]; DX
        return gcmodule(m) && (s ? m->gcrecords && k-s <= (u32)GC_MAXSTRUCT-s
                                 : vfindex(m, irinfo[op].flags>>16 & 15, k));
    } else if (op==IR_REFTEST || op==IR_REFCAST || op==IR_BRONCAST ||
               op==IR_BRONCASTF) {
        return !(k & ~(CK_NULL|0xff)) && (k&0xff)<=CK_ARRAY &&
               (f!=FMT_BRCAST || !(ip[2].w.lo|ip[2].w.hi));
    } else if (f==FMT_DA || f==FMT_DAB || f==FMT_AX) {
        return 1;
    }
    u32 t = f==FMT_DI || f==FMT_CAST ? (u32)ip[1].ri.i : ip[2].w.lo;
    if (t >= (u32)m->ntypes) {
        return 0;
    }
    DefType *d    = m->types + t;
    u32      dfin = d->depth | (d->final ? GC_CASTFINAL : 0);
    u32      lg   = (u32)__builtin_ctz(d->size | 32);
    b32      ok   = op<=IR_STRUCTNEWD ? d->kind==DT_STRUCT
                                      : d->kind==DT_ARRAY && d->size==1u<<lg;
    switch (f) {
    case FMT_CAST:
        return d->depth<=SWASHM_MAXSUBDEPTH && ip[2].w.lo==dfin &&
               !ip[2].w.hi;
    case FMT_BRCAST:
        return d->depth<=SWASHM_MAXSUBDEPTH && ip[2].w.hi==dfin &&
               !(k & ~CK_NULL);
    case FMT_NEWS:
        if (op == IR_ARRAYNEWFIXED) {
            i64 n = (i64)ip[2].w.hi << (lg==4);
            *base = n>0xffff ? 0x10000 : n ? (i32)n : 1;
            return ok && ip[1].r.a==lg;
        }
        ok &= !ip[1].r.a && ip[2].w.hi==d->size;
        *base = 0;
        for (i32 i = 0; ok && i < d->nparams; i++) {
            u8 z = gksizes[d->fields[i].kind];
            ok &= op==IR_STRUCTNEW || z==(op==IR_STRUCTNEW4 ? 4 : 8);
            *base += z==16 ? 2 : 1;
        }
        *base += !*base;
        return ok;
    case FMT_ANEW:
        return ok && ip[1].r.c==lg && vfword(m, x2, ip[2].w.hi) &&
               (op!=IR_ARRAYNEW || lg<4) && (op!=IR_ARRAYNEWV || lg==4) &&
               (op!=IR_ARRAYNEWD || !ip[1].r.a);
    case FMT_AFILL:
        return ok && (op==IR_ARRAYFILLV)==(lg==4) && !ip[2].w.hi;
    case FMT_ACOPY:
        return ok && ip[2].w.hi<(u32)v->c->frameslots;
    case FMT_BULK:
        return ok && vfword(m, x2, ip[2].w.hi);
    }
    return ok;                              // STRUCTNEWD (DI)
}

// Check the instruction at cell i, len cells, against its format: slots
// and spans in the frame, indexes, costs, zeros in unused fields, and
// branch cells landing in the function, backward ones costing at least
// 1. Each target below v->hi is marked in v->tgt, for the caller to
// check against the instruction starts. pk is the format's vfpack.
static b32 vfinsn(Vf *v, i32 i, i32 len, u32 pk)
{
    swashm_Module *m     = v->m;
    Code          *c     = v->c;
    Cell          *ip    = c->ir + i;
    IrInfo         info  = irinfo[ip->op];
    i32            f     = info.format;
    i32            frame = c->frameslots;
    i32            x     = info.flags>>16 & 0xff;   // X1 | X2<<4
    i32            base  = -1;      // what a 'b' field needs above it
    b32            ok    = !x;

    // Indexes (X1 in ri.i, cell 2's w.lo or MEMX's cell 3 w.lo, X2 in
    // cell 2's w.hi) and the layouts beyond cell 1's four u16 fields
    if (ip->op >= (u64)IR_GCFIRST) {
        ok = vfgc(v, ip, &base);
    } else if (pk & VP_SPECIAL) {
        switch (f) {
        case FMT_N:
            return ok;
        case FMT_FUEL:
            ok &= ip[1].w.lo-1u<(u32)VF_MAXCOST && !ip[1].w.hi;
            break;
        case FMT_TRAP:
            ok &= ip[1].w.lo>=SWASHM_TRAP_UNREACHABLE && !ip[1].w.hi &&
                  ip[1].w.lo<=(gcmodule(m) ? SWASHM_TRAP_NULLI31
                                           : SWASHM_TRAP_INTERNAL);
            break;
        case FMT_PROBE:             // M14: run() indexes the sites by w.lo
            ok &= m->debug && ip[1].w.lo<(u32)m->debug->nprobes &&
                  ip[1].w.hi<=(u32)frame;
            break;
        case FMT_DX:
            ok = x && x<16 && vfindex(m, x, (u32)ip[1].ri.i);
            break;
        case FMT_CALLX:
            ok   = x==XK_FUNC && vfindex(m, x, (u32)ip[1].ri.i);
            base = ok ? vfcallspan(v, m->functypes[ip[1].ri.i]) : -1;
            break;
        case FMT_THROW: {
            ok = x==XK_TAG && vfindex(m, x, (u32)ip[1].ri.i);
            VfSlots s = vfslots(m, ok ? m->tagtypes[ip[1].ri.i] : ~0ull);
            base = s.ok ? s.p : -1;
        } break;
        case FMT_CALL:
            ok   = x==XK_CODE && !ip[2].w.hi &&     // vfindex, inline
                   ip[2].w.lo < (i64)m->nfuncs-m->nfuncimports;
            base = ok ? vfcallspan(v, m->functypes[m->nfuncimports +
                                                   ip[2].w.lo]) : -1;
            break;
        case FMT_CALLI:
            ok   = (x&15)==XK_TYPE && vfindex(m, XK_TYPE, ip[2].w.lo) &&
                   vfword(m, x>>4, ip[2].w.hi);
            base = ok ? vfcallspan(v, ip[2].w.lo) : -1;
            break;
        case FMT_BULK:
            ok = vfword(m, x&15, ip[2].w.lo) &&
                 vfword(m, x>>4, ip[2].w.hi) &&
                 ((info.flags & PRODUCES) || !ip[1].r.d);
            break;
        case FMT_BRCM:
            ok &= ip[2].w.lo<=(u32)VF_MAXCOST && !ip[2].w.hi;
            break;
        case FMT_BRTAB:
        case FMT_LANEMEM:
        case FMT_DASI:
        case FMT_BRAI:
        case FMT_BRAS:
            ok &= !ip[2].w.hi;
            break;
        case FMT_MEMX:
        case FMT_LANEMEMX:
            ok = x==XK_MEM && vfindex(m, x, ip[3].w.lo) && !ip[3].w.hi;
            break;
        }
    }

    // Cell 1 by roles, branch-free: each field against its class's
    // limit; n is the span length of the 'd' fields
    Cell c1 = ip[1];
    u64  w  = c1.r.d | (u64)c1.r.a<<16 | (u64)c1.r.b<<32 | (u64)c1.r.c<<48;
    u32  ni = pk>>VP_N & 7;                     // 4: none, so n = 0
    i32  n  = (i32)(w>>(16*ni & 63) & (ni<4 ? 0xffff : 0));
    i32  lim[8] = {
        0, frame-info.width, frame-1, frame-n, frame,
        base<0 ? -1 : frame-base, 0xffff, -1,
    };
    ok &= c1.r.d <= lim[pk     & 7];
    ok &= c1.r.a <= lim[pk>>4  & 7];
    ok &= c1.r.b <= lim[pk>>8  & 7];
    ok &= c1.r.c <= lim[pk>>12 & 7];

    // Branch cells: BRTAB's x is a span of n slots, every other x is 0
    for (i32 j = pk>>VP_BRANCH & 3; j && j<len; j++) {
        Cell b = ip[j];
        i64  t = (i64)i + j + b.br.disp;
        ok &= t>=0 && t<c->len && (t>i+j || b.br.cost>=1);
        ok &= f==FMT_BRTAB ? b.br.x<=frame-n : b.br.x==0;
        if (ok && t<v->hi) {
            v->tgt[t>>6] |= (u64)1 << (t&63);
        }
    }
    return ok;
}

struct VfMap {                      // a cursor over Code.offmap
    u8 *beg, *end;
    i64 cell;                       // the current pair's, -1 before any
    i64 from;                       // the next delta's base: cell, or 0
    b32 bad;                        // malformed: no more pairs, beg = end
};

// One unsigned LEB128 of at most 10 bytes, -1 if malformed or truncated.
// Values past 2^62 saturate, which no valid cell reaches.
static i64 vfleb(VfMap *p)
{
    u64 r = 0;
    for (i32 shift = 0; shift < 70; shift += 7) {
        if (p->beg == p->end) {
            return -1;
        }
        u8 b = *p->beg++;
        if (shift < 62) {
            r |= (u64)(b & 0x7f) << shift;
        } else if (b & 0x7f) {
            r = (u64)1 << 62;
        }
        if (!(b & 0x80)) {
            return r<((u64)1<<62) ? (i64)r : (i64)1<<62;
        }
    }
    return -1;
}

// Advance to the next pair, below n. Returns 0 at the end or on a
// malformed pair, which also marks the map bad.
static b32 vfnext(VfMap *p, i32 n)
{
    i64 delta = -1;
    if (p->end-p->beg>=2 && !((p->beg[0]|p->beg[1]) & 0x80)) {
        delta   = p->beg[0];            // the usual one-byte pair
        p->beg += 2;
    } else if (p->beg == p->end) {
        return 0;                       // the end, or bad
    } else if ((delta = vfleb(p))>=0 && vfleb(p)<0) {
        delta = -1;
    }
    if ((u64)delta >= (u64)(n - p->from)) {    // from < n, so delta < 0 too
        p->bad = 1;
        p->beg = p->end;
        return 0;
    }
    p->cell = p->from += delta;
    return 1;
}

// Whether the map has a pair at cell i, the cells asked for increasing.
static b32 vfmapped(VfMap *p, i32 i, i32 n)
{
    while (p->cell < i) {
        if (!vfnext(p, n)) {
            return 0;
        }
    }
    return p->cell == i;
}

// Whether every marked target in w cells is a marked start.
static b32 vfcover(u64 *starts, u64 *tgt, i32 w)
{
    u64 stray = 0;
    for (i32 k = 0; k < (w+63)/64; k++) {
        stray |= tgt[k] & ~starts[k];
    }
    return !stray;
}

// The bytes of scratch that always hold verify's two bitmaps for n
// cells, at any alignment of scratch.end.
static iz vfneed(i32 n)
{
    return 16*(((iz)n + 63)/64) + 7;
}

// 3.0's tables (§11.7, the readings above), but the maps' presence,
// which pass 1 checks. Clause landings are marked in v->tgt.
static b32 vfexn(Vf *v)
{
    swashm_Module *m = v->m;
    Code          *c = v->c;
    i32 n = c->len, frame = c->frameslots, j = 0;
    if ((c->ncatches|c->nclauses|c->nrefmaps|c->nrefnodes|c->nreflocals)<0 ||
        (c->ncatches && !c->catches) || (c->nclauses && !c->clauses) ||
        (c->nrefmaps && !c->refmaps) || (c->nrefnodes && !c->refnodes) ||
        (c->nreflocals && !c->reflocals) ||
        (c->nrefmaps && !c->nrefnodes && !c->gc)) {
        return 0;
    }
    for (i32 i = 0; i < c->ncatches; i++) {
        Catch *k = c->catches + i;
        i32    p = k->parent;
        if (p<-1 || p>=i || k->start<0 || k->start>k->end || k->end>n ||
            (p>=0 && (k->start<c->catches[p].start ||
                      k->end>c->catches[p].end))) {
            return 0;
        }
        for (i32 q = i-1; q != p; q = c->catches[q].parent) {
            if (q<0 || c->catches[q].end>k->start) {
                return 0;                   // p is no open entry
            }
        }
        if (k->clause!=j || k->nclauses<0 || k->nclauses>c->nclauses-j) {
            return 0;
        }
        for (i32 e = j + k->nclauses; j < e; j++) {
            Clause *q    = c->clauses + j;
            i64     t    = q->br.br.disp;
            i32     span = q->kind==CL_CATCHREF || q->kind==CL_CATCHALLREF;
            if (q->kind < CL_CATCHALL) {
                b32     ok = vfindex(m, XK_TAG, q->tag);
                VfSlots s  = vfslots(m, ok ? m->tagtypes[q->tag] : ~0ull);
                span = s.ok ? span + s.p : frame + 1;
            } else if (q->kind>CL_CATCHALLREF || q->tag) {
                return 0;
            }
            if (t<0 || t>=n || q->br.br.x>frame-span ||
                (!q->br.br.cost && (t<=k->start || t<k->end))) {
                return 0;
            }
            v->tgt[t>>6] |= (u64)1 << (t&63);
        }
    }
    b32 ok = j == c->nclauses;
    for (i32 i = 0; i < c->nrefnodes; i++) {
        RefNode *r = c->refnodes + i;
        ok &= r->n>=1 && r->slot<=frame-r->n && r->up>=-1 && r->up<i;
    }
    for (i32 i = 0; i < c->nrefmaps; i++) {
        RefMap *p = c->refmaps + i;
        ok &= p->cell>=(i ? p[-1].cell+1 : 0) && p->cell<n &&
              p->top>=-1 && p->top<c->nrefnodes;
    }
    for (i32 i = 0; i < c->nreflocals; i++) {
        RefSpan *r = c->reflocals + i;
        ok &= r->n>=1 && r->slot<=frame-r->n &&
              (!i || r[-1].slot+r[-1].n<=r->slot);
    }
    return ok;
}

// A GC module's exact maps (M11, §11.8), as the header says.
static b32 vfcodegc(swashm_Module *m, Code *c)
{
    CodeGc *g = c->gc;
    if (!gcmodule(m) || !g) {
        return !g && !(gcmodule(m) && (c->nrefnodes|c->nrefmaps|c->nreflocals));
    }
    b32 ok = g->nlocals>=0 && m->nrefbits>=0 && (!m->nrefbits || m->refbits)
             && (!c->nrefnodes || g->nodepats) && (!c->nrefmaps || g->mapwasm)
             && (!c->nreflocals || g->spanpats);
    for (i32 i = 0; ok && i < c->nrefnodes+c->nreflocals; i++) {
        b32 node = i < c->nrefnodes;
        i64 p = node ? g->nodepats[i] : g->spanpats[i-c->nrefnodes];
        i64 n = node ? c->refnodes[i].n : c->reflocals[i-c->nrefnodes].n;
        ok &= p==-1 || (p>=(n>32 ? PAT_FRONT : 0) && n<=PAT_SLOTS &&
                        p+(n+31)/32<=m->nrefbits);
    }
    for (i32 i = 0; ok && i < c->nrefmaps; i++) {
        ok &= g->mapwasm[i] >= 0;
    }
    return ok;
}

// Check the invariants run() relies on, for one function, before linking.
static b32 verify(swashm_Module *m, Code *c, Arena scratch)
{
    i32 n     = c->len;
    i32 frame = c->frameslots;
    if (!m || n<1 || !c->ir || c->zfrom>frame-4 ||
        c->zcount>frame-c->zfrom || c->cost>VF_MAXCOST) {
        return 0;
    }
    if (c->funcidx<(u32)m->nfuncimports || c->funcidx>=(u32)m->nfuncs ||
        m->functypes[c->funcidx]!=c->typeidx) {
        return 0;
    }
    uptr at    = (uptr)c;
    uptr first = (uptr)m->codes;
    uptr place = first + (c->funcidx - (u32)m->nfuncimports)*sizeof(Code);
    if (at>=first && at<first+(uptr)(m->nfuncs-m->nfuncimports)*sizeof(Code)
        && at!=place) {
        return 0;                           // another function's place
    }
    VfSlots s = vfslots(m, c->typeidx);
    if (!s.ok || s.p!=c->pslots || s.r!=c->rslots || s.p>frame ||
        s.r>frame || c->noffmap<0 || (c->noffmap && !c->offmap)) {
        return 0;
    }

    // Bitmaps of instruction starts and of branch targets. Not makeback,
    // whose failpoint an OOM test may trip: xfinish has checked that
    // scratch holds them.
    u64  small[2*VF_SMALL/64];
    u64 *starts = small;
    iz   words  = ((iz)n + 63)/64;
    if (n > VF_SMALL) {
        uptr end = (uptr)scratch.end & ~(uptr)7;
        if (end<(uptr)scratch.beg || (iz)(end-(uptr)scratch.beg)<16*words) {
            return 0;                           // xfinish reports OOM
        }
        starts = (u64 *)(end - (uptr)(16*words));   // at the back, as
    }                                               //   makeback would
    u64 *tgt = starts + words;
    if (words == 1) {
        starts[0] = tgt[0] = 0;
    } else {
        xset(starts, 0, 16*words);
    }

    // Pass 1: decode, check fields and the offset map, mark starts
    VfMap   map   = {c->offmap, c->offmap+c->noffmap, -1, 0, 0};
    b32     calls = 0;
    i32     last  = 0;
    i32     put   = -1;                 // the ACCPUT op just before, its r.d
    i32     ret   = -1;                 // TCALLX/I/I64/R just before: base
    Vf      v     = {m, c, tgt, n, ~(u64)0, -1};
    RefMap *rm    = c->refmaps;         // the next map, if maps are needed
    b32     wait  = 0;                  // a call returns here: a map
    if (!vfexn(&v) || !vfcodegc(m, c)) {
        return 0;
    }
    for (i32 i = 0, len; i < n; i += len) {
        Cell *ip = c->ir + i;
        if (ip->op >= (u64)IR_COUNT) {
            return 0;
        }
        u32 flags = irinfo[ip->op].flags;
        i32 f     = irinfo[ip->op].format;
        u32 pk    = vfpacks.pk[f];
        len = pk>>VP_CELLS & 7;
        if (len > n-i) {
            return 0;
        }
        if (f == FMT_BRTAB) {
            i64 full = len + (i64)ip[2].w.lo + 1;
            if (full > n-i) {
                return 0;
            }
            len = (i32)full;
        }
        if ((flags & (STUB|LINKED)) || !vfinsn(&v, i, len, pk)) {
            return 0;
        }
        if ((flags & (TRAPS|PAUSES)) && !vfmapped(&map, i, n)) {
            return 0;
        }
        if ((c->nrefnodes|c->nrefmaps) && (flags&PAUSES || wait)) {
            while (rm<c->refmaps+c->nrefmaps && rm->cell<i) {
                rm++;
            }
            if (rm==c->refmaps+c->nrefmaps || rm->cell!=i) {
                return 0;
            }
        }
        wait = (flags & CALLS) && !(flags & TERMINATOR);
        // A tail call: the callee's results are this function's, and a
        // TCALLX, TCALLI, TCALLI64 or TCALLR is followed by RETN base, R
        // for a host callee
        if (ret>=0 && (ip->op!=IR_RETN || ip[1].r.a!=ret ||
                       ip[1].r.b!=c->rslots)) {
            return 0;
        }
        ret = -1;
        if (ip->op-(u64)IR_TCALL<3 || ip->op==IR_TCALLI64 ||
            ip->op==IR_TCALLR) {
            if (vfslots(m, vftailtype(m, ip)).r != c->rslots) {
                return 0;
            }
            ret = ip->op==IR_TCALL ? -1 : ip[1].r.d;
        }
        // An acc variant reads the slot the op just before wrote, and
        // left in acc: it is no start, so no branch lands on it, and
        // neither does a call return, nor the entry. Its fields are read
        // only then: a 1-cell op has no cell 1, and the last one's would
        // lie past the IR, maybe past the caller's arena.
        i32 k = accfield(flags);
        if (k >= 0) {
            i32 fd[4] = {ip[1].r.d, ip[1].r.a, ip[1].r.b, ip[1].r.c};
            if (put != fd[k&3]) {
                return 0;
            }
        }
        put    = flags&ACCPUT ? ip[1].r.d : -1;
        calls |= (flags & CALLS) != 0;
        last   = i;
        starts[i>>6] |= (u64)(k<0) << (i&63);
    }
    while (vfnext(&map, n)) {}              // the rest must be well formed
    if (map.bad || !(irinfo[c->ir[last].op].flags & TERMINATOR)) {
        return 0;
    }
    if (calls && c->cost<1) {
        return 0;                           // every recursion pays
    }

    // Every target is an instruction start
    return vfcover(starts, tgt, n);
}

// An instruction's length in cells, 0 if malformed or past avail. Reads
// unlinked IR: cell 0's op number, and BRTAB's count in cell 2.
static i32 irlen(Cell *ir, i32 avail)
{
    if (avail<1 || ir->op>=(u64)IR_COUNT) {
        return 0;
    }
    i32 f   = irinfo[ir->op].format;
    i64 len = irformats[f].cells;
    if (len > avail) {
        return 0;
    }
    if (f == FMT_BRTAB) {
        len += (i64)ir[2].w.lo + 1;
    }
    return len>avail ? 0 : (i32)len;
}


// The linker

// Rewrite op numbers to handler labels and CALL and TCALL code indexes
// to Code *, and pick call variants by the callee's locals (§6.7), and
// unless plain the LINKED ops (§6.13), from the unlinked op after. Runs
// on verified IR once every body is translated, so it cannot fail.
static void linkcode(swashm_Module *m, Code *c, void *const *labels,
                     b32 plain)
{
    i32  ncodes = m->nfuncs - m->nfuncimports;
    uptr at     = (uptr)c;
    uptr first  = (uptr)m->codes;
    if (c->ir && at>first && at<first+(uptr)ncodes*sizeof(Code) &&
        c[-1].ir) {
        affirm((uptr)c[-1].ir < (uptr)c->ir);  // codeat's binary search
    }
    for (i32 i = 0, len; i < c->len; i += len) {
        Cell *ip = c->ir + i;
        i32   op = (i32)ip->op;
        len = irlen(ip, c->len-i);
        affirm(len);
        if (op==IR_CALL || op==IR_CALLZ0 || op==IR_CALLZ4) {
            Code *callee = m->codes + ip[2].w.lo;
            op = callee->zcount==0 ? IR_CALLZ0 :
                 callee->zcount<=4 ? IR_CALLZ4 : IR_CALL;
            ip[2]   = Cell{};
            ip[2].p = callee;
        } else if (op == IR_TCALL) {
            Code *callee = m->codes + ip[2].w.lo;
            affirm(callee->funcidx == (u32)m->nfuncimports + ip[2].w.lo);
            ip[2]   = Cell{};
            ip[2].p = callee;
        } else if (op==IR_I32LOAD8U && !plain && len<c->len-i &&
                   ip[len].op==IR_BRTABLE && ip[len+1].r.a==ip[1].ri.d) {
            op = IR_I32LOAD8UBRTABLE;       // a verified BRTABLE: 3+ cells
        } else if (op==IR_COPY && !plain && len<c->len-i &&
                   ip[len].op==IR_COPY) {
            op = IR_COPYCOPY;
        }
        ip[0]   = Cell{};
        ip[0].h = labels[op];
    }
}


// The disassembler (§6.13), for tests and fuzzers

#ifdef SWASHM_TEST
struct DisBuf {
    u8 *buf;
    iz  len, cap;
    iz  line;                       // where the current line starts
    b32 err;                        // sticky: out of room
};

static void disbyte(DisBuf *b, u8 c)
{
    if (b->len == b->cap) {
        b->err = 1;
        return;
    }
    b->buf[b->len++] = c;
}

static void disstr(DisBuf *b, char const *s)
{
    for (; *s; s++) {
        disbyte(b, (u8)*s);
    }
}

static void disnum(DisBuf *b, i64 v)
{
    u8  tmp[24];
    i32 n = 0;
    u64 u = v<0 ? -(u64)v : (u64)v;
    do {
        tmp[n++] = (u8)('0' + u%10);
    } while (u /= 10);
    if (v < 0) {
        disbyte(b, '-');
    }
    while (n) {
        disbyte(b, tmp[--n]);
    }
}

static void dishex(DisBuf *b, u64 v, i32 digits)
{
    for (i32 i = digits-1; i >= 0; i--) {
        disbyte(b, (u8)"0123456789abcdef"[v>>(4*i) & 15]);
    }
}

// Pad the current line with spaces to column col.
static void discol(DisBuf *b, iz col)
{
    while (b->len-b->line < col && !b->err) {
        disbyte(b, ' ');
    }
}

// End the line, without the padding of an operand list left empty.
static void disnewline(DisBuf *b)
{
    while (b->len>b->line && b->buf[b->len-1]==' ') {
        b->len--;
    }
    disbyte(b, '\n');
    b->line = b->len;
}

// A cell index, right-aligned in two columns as in §6.11.
static void discell(DisBuf *b, i64 i)
{
    if (i < 10) {
        disbyte(b, ' ');
    }
    disnum(b, i);
}

// The op in cell 0, linked or not: the label it holds, else its op
// number. -1 if neither. Ops sharing a handler resolve to the first.
static i32 disop(Cell *ip, void *const *labels)
{
    for (i32 op = 0; labels && op < IR_COUNT; op++) {
        if (ip->h == labels[op]) {
            return op;
        }
    }
    return ip->op<(u64)IR_COUNT ? (i32)ip->op : -1;
}

static char const *disxname(i32 kind)
{
    switch (kind) {
    case XK_FUNC:   return "func ";
    case XK_CODE:   return "code ";
    case XK_TYPE:   return "type ";
    case XK_TABLE:
    case XK_FTABLE: return "table ";
    case XK_MEM:    return "mem ";
    case XK_GLOBAL: return "global ";
    case XK_ELEM:   return "elem ";
    case XK_DATA:   return "data ";
    case XK_TAG:    return "tag ";
    }
    return "? ";
}

// A function as $name from the name section, else $index.
static void disfunc(DisBuf *b, swashm_Module *m, i64 func)
{
    disbyte(b, '$');
    if (m && m->funcnames && func>=0 && func<m->nfuncs &&
        m->funcnames[func].len) {
        swashm_Str s = m->funcnames[func];
        for (iz i = 0; i < s.len; i++) {
            disbyte(b, s.data[i]);
        }
    } else {
        disnum(b, func);
    }
}

// Whether op is a memory access, whose DAI/SAI immediate is an offset.
static b32 dismemop(i32 op)
{
    for (i32 w = 0; w < WOP_COUNT; w++) {
        if (wasmops[w].irop==op && wasmops[w].cls==WC_MEMORY) {
            return 1;
        }
    }
    return 0;
}

// A memory access's offset: in decimal, or in hex from 2^63 (MEMX).
static void disoffset(DisBuf *b, u64 off)
{
    if (off >> 63) {
        disstr(b, "0x");
        dishex(b, off, 16);
    } else {
        disnum(b, (i64)off);
    }
}

static void dissep(DisBuf *b, b32 *first)
{
    if (!*first) {
        disstr(b, ", ");
    }
    *first = 0;
}

// The fuel and target of a single branch cell, after padding.
static void disbranch(DisBuf *b, Cell *ip, i32 j, b32 hasfall, u32 fall,
                      i64 at)
{
    discol(b, 34);
    iz start = b->len;
    iz col   = start - b->line;         // past 34 after a long operand list
    disstr(b, "fuel ");
    disnum(b, ip[j].br.cost);
    if (hasfall) {
        disbyte(b, '/');
        disnum(b, fall);
    }
    discol(b, col + (b->len - start > 10 ? b->len - start + 1 : 11));
    disstr(b, "→ ");
    disnum(b, at + j + ip[j].br.disp);
}

// A GC op's immediates (M11, §11.8): its type, then its layout's
// numbers by name, then any segment or n slot.
static void disgc(DisBuf *b, Cell *ip, i32 op, b32 *first)
{
    i32 f  = irinfo[op].format;
    u32 t  = f==FMT_CAST ? (u32)ip[1].ri.i : ip[2].w.lo;
    u32 df = f==FMT_CAST ? ip[2].w.lo : ip[2].w.hi;
    if (f!=FMT_BRCAST || irx1(irinfo[op].flags)) {
        dissep(b, first);
        disstr(b, "type ");
        disnum(b, t);
    }
    if (f==FMT_CAST || (f==FMT_BRCAST && irx1(irinfo[op].flags))) {
        disstr(b, ", depth ");
        disnum(b, df & 0xff);
        disstr(b, df & GC_CASTFINAL ? " final" : "");
    } else if (op == IR_ARRAYNEWFIXED) {
        disstr(b, ", n ");
        disnum(b, ip[2].w.hi);
        disstr(b, ", lg ");
        disnum(b, ip[1].r.a);
    } else if (f == FMT_NEWS) {
        disstr(b, ", bytes ");
        disnum(b, ip[2].w.hi);
    } else if (f == FMT_ANEW) {
        disstr(b, ", lg ");
        disnum(b, ip[1].r.c);
    } else if (f == FMT_ACOPY) {
        disstr(b, ", n s");
        disnum(b, ip[2].w.hi);
    }
    if (irx2(irinfo[op].flags)) {
        disstr(b, ", ");
        disstr(b, disxname(irx2(irinfo[op].flags)));
        disnum(b, ip[2].w.hi);
    }
}

// One instruction at cell i of len cells, on one line or more (BRTAB).
static void disinsn(DisBuf *b, swashm_Module *m, Code *c, i32 i, i32 op,
                    b32 linked)
{
    Cell        *ip    = c->ir + i;
    IrInfo       info  = irinfo[op];
    i32          f     = info.format;
    IrFormatInfo fmt   = irformats[f];
    b32          first = 1;
    b32          memx  = f==FMT_MEMX || f==FMT_LANEMEMX;
    b32          mem   = f==FMT_LANEMEM || memx || dismemop(op);
    b32          store = f==FMT_SAI ||
                         (f==FMT_MEMX && !(info.flags & PRODUCES));
    u64          off   = f==FMT_LANEMEM ? ip[2].w.lo :
                         memx           ? ip[2].k    : (u32)ip[1].ri.i;
    i32          v[4]  = {ip[1].r.d, ip[1].r.a, ip[1].r.b, ip[1].r.c};

    discell(b, i);
    disstr(b, "  ");
    disstr(b, irnames[op]);
    disbyte(b, ' ');
    discol(b, 12);

    i32 nf = 4;
    switch (f) {
    case FMT_N: case FMT_BR: case FMT_FUEL: case FMT_TRAP: case FMT_PROBE:
        nf = 0;
        break;
    case FMT_DAI: case FMT_SAI: case FMT_DI: case FMT_DX: case FMT_CALLX:
    case FMT_CAST:
        nf = 2;
        break;
    case FMT_NEWS:                      // M11: r.a a log2, shown below
        nf = 1;
        break;
    case FMT_ANEW:                      //   r.c likewise
        nf = 3;
        break;
    case FMT_BRC:
        if (op==IR_BRZ || op==IR_BRNZ || op==IR_BRZ64 || op==IR_BRNZ64) {
            nf = v[2] ? 3 : 2;          // r.b unused, shown if not 0
        }
        break;
    case FMT_BRTAB:
        disstr(b, "idx s");
        disnum(b, v[1]);
        disstr(b, ", src s");
        disnum(b, v[2]);
        disstr(b, ", n ");
        disnum(b, v[3]);
        nf    = 1;                      // r.d, unused, shown if not 0
        first = 0;
        break;
    }
    if (mem && store) {
        disstr(b, "[s");
        disnum(b, v[1]);
        disstr(b, " + ");
        disoffset(b, off);
        disstr(b, "], s");
        disnum(b, v[0]);
        nf    = 0;
        first = 0;
    }
    for (i32 k = 0; k < nf; k++) {
        char role = fmt.roles[k];
        if (role=='c' || (role=='.' && !v[k])) {
            continue;                   // an unused field shows if not 0
        }
        dissep(b, &first);
        if (mem && k==1) {
            disstr(b, "[s");
            disnum(b, v[k]);
            disstr(b, " + ");
            disoffset(b, off);
            disbyte(b, ']');
            continue;
        }
        switch (role) {
        case 'b': disstr(b, "base s"); disnum(b, v[k]); break;
        case 'n': disstr(b, "n ");     disnum(b, v[k]); break;
        case 'i': disnum(b, (i16)v[k]);                 break;
        case 'l': disnum(b, v[k]);                      break;
        case '.': disbyte(b, '!');     disnum(b, v[k]); break;
        default:  disbyte(b, 's');     disnum(b, v[k]); break;
        }
    }

    switch (f) {
    case FMT_DAI:
    case FMT_SAI:
        if (!mem) {
            dissep(b, &first);
            disnum(b, ip[1].ri.i);
        }
        break;
    case FMT_DASI:
        dissep(b, &first);
        disstr(b, "+ ");
        disnum(b, ip[2].w.lo);
        break;
    case FMT_DI:
        dissep(b, &first);
        disnum(b, ip[1].ri.i);
        break;
    case FMT_DK:
    case FMT_DAK:
        dissep(b, &first);
        disstr(b, "0x");
        dishex(b, ip[2].k, 16);
        break;
    case FMT_DV:
    case FMT_SHUF:
        dissep(b, &first);
        disstr(b, "0x");
        dishex(b, ip[3].k, 16);
        dishex(b, ip[2].k, 16);
        break;
    case FMT_DX:
        dissep(b, &first);
        disstr(b, disxname(irx1(info.flags)));
        disnum(b, ip[1].ri.i);
        break;
    case FMT_CALLX:
        dissep(b, &first);
        disfunc(b, m, ip[1].ri.i);
        break;
    case FMT_CALL:
        dissep(b, &first);
        if (linked) {
            disfunc(b, m, m->nfuncimports + ((Code *)ip[2].p - m->codes));
        } else {
            disfunc(b, m, (i64)m->nfuncimports + ip[2].w.lo);
        }
        break;
    case FMT_CALLI:
    case FMT_BULK:
        if (irx1(info.flags)) {
            dissep(b, &first);
            disstr(b, disxname(irx1(info.flags)));
            disnum(b, ip[2].w.lo);
        }
        if (irx2(info.flags)) {
            dissep(b, &first);
            disstr(b, disxname(irx2(info.flags)));
            disnum(b, ip[2].w.hi);
        }
        break;
    case FMT_LANEMEM:
        break;
    case FMT_NEWS:                      // M11 (§11.8)
    case FMT_ANEW:
    case FMT_AFILL:
    case FMT_ACOPY:
    case FMT_CAST:
    case FMT_BRCAST:
        disgc(b, ip, op, &first);
        if (f == FMT_BRCAST) {
            disstr(b, "  ");                    // past column 34
            disbranch(b, ip, 3, 1, ip[1].r.c, i);
        }
        break;
    case FMT_MEMX:
    case FMT_LANEMEMX:
        dissep(b, &first);
        disstr(b, "mem ");
        disnum(b, ip[3].w.lo);
        if (ip[3].w.hi) {
            disstr(b, " !");
            disnum(b, ip[3].w.hi);
        }
        break;
    case FMT_FUEL:
    case FMT_TRAP:
        disnum(b, ip[1].w.lo);
        break;
    case FMT_PROBE:
        disstr(b, "site ");
        disnum(b, ip[1].w.lo);
        disstr(b, ", top s");
        disnum(b, ip[1].w.hi);
        break;
    case FMT_BR:
        disbranch(b, ip, 1, 0, 0, i);
        break;
    case FMT_BRC:
    case FMT_BRCI:
        disbranch(b, ip, 2, 1, ip[1].r.c, i);
        break;
    case FMT_BRAI:
    case FMT_BRAS:
        dissep(b, &first);
        disnum(b, (i32)ip[2].w.lo);
        disbranch(b, ip, 3, 1, ip[1].r.c, i);
        break;
    case FMT_BRCK:
        dissep(b, &first);
        disstr(b, "0x");
        dishex(b, ip[2].k, 16);
        disbranch(b, ip, 3, 1, ip[1].r.c, i);
        break;
    case FMT_BRM:
    case FMT_BRDA:
        disbranch(b, ip, 2, 0, 0, i);
        break;
    case FMT_BRCM:
        disbranch(b, ip, 3, 1, ip[2].w.lo, i);
        break;
    case FMT_BRTAB:
        disnewline(b);
        discell(b, i+2);
        disstr(b, "    count ");
        disnum(b, ip[2].w.lo);
        for (i64 j = 3; j < 4 + (i64)ip[2].w.lo; j++) {
            disnewline(b);
            discell(b, i+j);
            disstr(b, "    → ");
            iz col = b->len - b->line;
            disnum(b, i + j + ip[j].br.disp);
            iz w = b->len - b->line - col;
            discol(b, col + (w<4 ? 4 : w+1));
            disstr(b, "dst s");
            disnum(b, ip[j].br.x);
            disstr(b, "  fuel ");
            disnum(b, ip[j].br.cost);
        }
        break;
    }
    disnewline(b);
}

// Disassemble c's IR, linked or not, one instruction per line in §6.11's
// notation, into a string allocated in perm: the cell, the op, its
// operands, and for branches "fuel taken/fall" and the target cell.
// Linked IR is read through labels, from run(0, &labels); 0 reads op
// numbers only. A cell that is not an op ends the listing with "?".
// Returns an empty string if perm can't hold the text.
[[maybe_unused]]
static swashm_Str disasm(Arena *perm, swashm_Module *m, Code *c,
                         void *const *labels)
{
    swashm_Str r = {};
    DisBuf     b = {};
    b.cap = 96*((iz)c->len + 1);
    b.buf = (u8 *)makebytes(perm, b.cap, 1);
    if (!b.buf) {
        return r;
    }
    for (i32 i = 0, len; i < c->len && !b.err; i += len) {
        Cell *ip     = c->ir + i;
        i32   op     = disop(ip, labels);
        b32   linked = op>=0 && labels && ip->h==labels[op];
        len = 0;
        if (op >= 0) {
            i64 cells = irformats[irinfo[op].format].cells;
            if (irinfo[op].format==FMT_BRTAB && cells<=c->len-i) {
                cells += (i64)ip[2].w.lo + 1;
            }
            len = cells<=c->len-i ? (i32)cells : 0;
        }
        if (!len) {
            discell(&b, i);
            disstr(&b, "  ?");
            disnewline(&b);
            break;
        }
        disinsn(&b, m, c, i, op, linked);
    }
    if (b.err) {
        perm->beg = (byte *)b.buf;
        return r;
    }
    perm->beg = (byte *)b.buf + b.len;      // give back the unused room
    r.data = b.buf;
    r.len  = b.len;
    return r;
}
#endif
