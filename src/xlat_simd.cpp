// xlat_simd.cpp: translation of the 0xFD prefix (§6.9)
//
// The xsimd hook, timed like xsimple (defs.cpp), for every 0xFD
// instruction but v128.const, which xconst emits at once as CONSTV. The
// row's SIG gives the operand count and the result's width; its IR op's
// format alone places the operands, deepest first (irops_simd.inc):
//
//   DA, DAB, DABC   r.d; r.a, r.b, r.c (bitselect's mask is r.c)
//   SPLAT, TEST     r.d; r.a
//   SHIFT           r.d; r.a the v128, r.b the i32 count
//   LANEGET         r.d the scalar; r.a the v128; r.c the lane
//   LANESET         r.d; r.a the v128, r.b the scalar; r.c the lane
//   SHUF            r.d; r.a, r.b; cells 2-3 the 16 lane bytes, in order
//   DAI             loads: ri.d; ri.a the address; ri.i the u32 offset
//   SAI             v128.store: ri.d the value; ri.a the address; ri.i
//   LANEMEM         r.d the loaded v128, 0 for a store; r.a the address,
//                   r.b the v128; r.c the lane; cell 2 w.lo the offset
//   MEMX            as DAI or SAI (r.d, r.a), the M forms of any memory
//                   but memory 0 with i32 addresses (irpick, §11.4):
//                   cell 2 k the u64 offset, cell 3 w.lo the memory
//   LANEMEMX        as LANEMEM, cells 2-3 as MEMX
//
// Operands are read where they are (xread): an alias reads its local's
// slots, and a pending scalar constant is materialized into its home
// slot. The result goes to the deepest operand's home slot, and as the
// last producer a local.set may retarget it onto a local (§6.4).
// Optimized translation also emits irops_simd.inc's superinstructions
// (§6.10): a shift by a pending constant takes it as an immediate, and
// the last instruction, when it produced the operand, fuses by in-place
// rewrite: i32.add k into an A load (offset 0), i16x8 extend_low into
// the i32x4 one, v128.const operand b into an integer K op; the extend
// pair after a v128.load32_zero instead drops its first half and
// rewrites the load. Plain mode emits none. Each Wasm instruction is
// ticked once in both modes, fused or not (§6.6, §6.12). Under
// SWASHM_LOAD_CANONNAN the float ops of §7.8 are followed by CANONF32X4
// or CANONF64X2 in place.
//
// The IR bound (§6.12): an 0xFD instruction takes at least 2 input
// bytes, so 64 bytes of IR. The most it emits is 32: a SHUF (18 input
// bytes), or an op and its CANON. A lane memory op is 24 bytes for at
// least 5 input bytes. A relaxed sequence takes at least 3 input bytes
// (codes 256-275), 96 bytes of IR: madd and nmadd emit at most 64, three
// ops and a CANON, and the i16x8 dot product 96, but the add form 144,
// which xfinish's check allows as t->over (§6.12, §11.5). Materialized
// operands are charged to their pushes, as in xlat.cpp.
//
// Translator-dead code needs no test of its own: xtick counts nothing
// there, xemit writes to the sink, and no operand is an alias.
//
// Relaxed SIMD (3.0, §11.5): its wasmops rows name 2.0 IR ops for 14
// of its 20 instructions, placed as any other. The other six name
// IR_NONE, and xsimdseq emits each as a sequence of 2.0 ops (§11.5):
// madd, nmadd and both dot products. So run() holds no relaxed block,
// and its layout of the 2.0 handlers is master's (§17, M8 gate round 2).
//
// Owner: M3 simdx; M7 memx adds the M forms; M8 relaxed the relaxed
// sequences.
//
// This is free and unencumbered software released into the public domain.

// The CANON op following irop under SWASHM_LOAD_CANONNAN, or -1: the
// ops that may make a NaN, not abs, neg, pmin, pmax or conversions from
// integers (§7.8). Relaxed madd and nmadd canonicalize like add, their
// last op, and the other relaxed float ops are 2.0's (§11.5).
static i32 xsimdcanon(i32 irop)
{
    switch (irop) {
    case IR_F32X4ADD:   case IR_F32X4SUB:   case IR_F32X4MUL:
    case IR_F32X4DIV:   case IR_F32X4MIN:   case IR_F32X4MAX:
    case IR_F32X4SQRT:  case IR_F32X4CEIL:  case IR_F32X4FLOOR:
    case IR_F32X4TRUNC: case IR_F32X4NEAREST:
    case IR_F32X4DEMOTEF64X2ZERO:
        return IR_CANONF32X4;
    case IR_F64X2ADD:   case IR_F64X2SUB:   case IR_F64X2MUL:
    case IR_F64X2DIV:   case IR_F64X2MIN:   case IR_F64X2MAX:
    case IR_F64X2SQRT:  case IR_F64X2CEIL:  case IR_F64X2FLOOR:
    case IR_F64X2TRUNC: case IR_F64X2NEAREST:
    case IR_F64X2PROMOTELOWF32X4:
        return IR_CANONF64X2;
    }
    return -1;
}

// NaN canonicalization (§7.8): after float op irop, its result at home
// again, in place.
static void xsimdcanonat(Xlat *x, i32 irop, u16 home)
{
    i32 canon = xsimdcanon(irop);
    if (canon>=0 && (x->m->flags & SWASHM_LOAD_CANONNAN)) {
        Cell *c = xemit(x, canon);
        c[1].r.d = home;
        c[1].r.a = home;
    }
}

// The superinstruction (irops_simd.inc) for irop: the shift by a
// constant, the A load, the extend pair's second half, or the K op. -1
// if it has none.
static i32 xsimdfused(i32 irop)
{
    switch (irop) {
    case IR_I8X16SHL:       return IR_I8X16SHLI;
    case IR_I8X16SHRS:      return IR_I8X16SHRSI;
    case IR_I8X16SHRU:      return IR_I8X16SHRUI;
    case IR_I16X8SHL:       return IR_I16X8SHLI;
    case IR_I16X8SHRS:      return IR_I16X8SHRSI;
    case IR_I16X8SHRU:      return IR_I16X8SHRUI;
    case IR_I32X4SHL:       return IR_I32X4SHLI;
    case IR_I32X4SHRS:      return IR_I32X4SHRSI;
    case IR_I32X4SHRU:      return IR_I32X4SHRUI;
    case IR_I64X2SHL:       return IR_I64X2SHLI;
    case IR_I64X2SHRS:      return IR_I64X2SHRSI;
    case IR_I64X2SHRU:      return IR_I64X2SHRUI;
    case IR_V128LOAD:       return IR_V128LOADA;
    case IR_V128LOAD8X8S:   return IR_V128LOAD8X8SA;
    case IR_V128LOAD8X8U:   return IR_V128LOAD8X8UA;
    case IR_V128LOAD16X4S:  return IR_V128LOAD16X4SA;
    case IR_V128LOAD16X4U:  return IR_V128LOAD16X4UA;
    case IR_V128LOAD32X2S:  return IR_V128LOAD32X2SA;
    case IR_V128LOAD32X2U:  return IR_V128LOAD32X2UA;
    case IR_V128LOAD8SPLAT: return IR_V128LOAD8SPLATA;
    case IR_V128LOAD16SPLAT:return IR_V128LOAD16SPLATA;
    case IR_V128LOAD32SPLAT:return IR_V128LOAD32SPLATA;
    case IR_V128LOAD64SPLAT:return IR_V128LOAD64SPLATA;
    case IR_V128LOAD32ZERO: return IR_V128LOAD32ZEROA;
    case IR_V128LOAD64ZERO: return IR_V128LOAD64ZEROA;
    case IR_I32X4EXTENDLOWI16X8S: return IR_I32X4EXTENDLOWI8X16S;
    case IR_I32X4EXTENDLOWI16X8U: return IR_I32X4EXTENDLOWI8X16U;
    case IR_V128AND:        return IR_V128ANDK;
    case IR_V128OR:         return IR_V128ORK;
    case IR_V128XOR:        return IR_V128XORK;
    case IR_I8X16ADD:       return IR_I8X16ADDK;
    case IR_I16X8ADD:       return IR_I16X8ADDK;
    case IR_I32X4ADD:       return IR_I32X4ADDK;
    case IR_I64X2ADD:       return IR_I64X2ADDK;
    case IR_I16X8MUL:       return IR_I16X8MULK;
    case IR_I32X4MUL:       return IR_I32X4MULK;
    }
    return -1;
}

// The extend pair's second half irop, when the instruction before the
// last, its first half, is a v128.load32_zero (or A form) producing the
// first half's operand in place: drop the first half, and rewrite the
// load into V128LOAD8X4S or U (or A form), which writes home. The load
// keeps its offset map entry, and stays the retarget candidate.
static b32 xsimdload8x4(Xlat *x, i32 irop, u16 home)
{
    Xstate *t = x->t;
    if (t->prev<0 || t->prev+2!=t->cand) {
        return 0;
    }
    Cell *l    = t->ir + t->prev;
    Cell *c    = t->ir + t->cand;
    i32   lop  = (i32)l[0].op;
    b32   sign = irop == IR_I32X4EXTENDLOWI16X8S;
    i32   fop  = -1;
    if (lop == IR_V128LOAD32ZERO) {
        fop = sign ? IR_V128LOAD8X4S : IR_V128LOAD8X4U;
    } else if (lop == IR_V128LOAD32ZEROA) {
        fop = sign ? IR_V128LOAD8X4SA : IR_V128LOAD8X4UA;
    }
    if (fop<0 || l[1].ri.d!=c[1].r.a || c[1].r.a!=c[1].r.d) {
        return 0;
    }
    x->perm->beg = (byte *)c;               // drop the first half
    l[0].op   = (u64)fop;
    l[1].ri.d = home;                       // ri.a and ri.i stay
    t->cand = t->prev;
    t->last = t->prev;
    t->prev = -1;
    return 1;
}

// Fuse the last instruction, the producer of a temp operand of irop,
// into fused op fop (§6.10, irops_simd.inc), which writes home; s holds
// the operands' slots. An i32.add k with offset 0 into an A load, which
// gets the load's offset map entry; an i16x8 extend_low into the i32x4
// one of the same sign; a v128.const operand b into a K op. Returns
// whether it did; the instruction stays the retarget candidate.
static b32 xsimdfuse(Xlat *x, i32 irop, i32 fop, u16 home, u16 *s,
                     u64 offset)
{
    Xstate *t = x->t;
    if (fop<0 || !xcandlen(x)) {
        return 0;
    }
    Cell    *c   = t->ir + t->cand;
    i32      cop = (i32)c[0].op;
    u8       f   = irinfo[irop].format;
    Operand *e   = xopd(x, 0);                  // a, or b for a K op
    if (e->kind!=E_TEMP || e->slot!=c[1].r.d) {
        return 0;
    }
    b32 ext = (irop==IR_I32X4EXTENDLOWI16X8S && cop==IR_I16X8EXTENDLOWI8X16S) ||
              (irop==IR_I32X4EXTENDLOWI16X8U && cop==IR_I16X8EXTENDLOWI8X16U);
    if (f==FMT_DAI && cop==IR_I32ADDI && !offset) {
        c[0].op   = (u64)fop;
        c[1].ri.d = home;                       // ri.a and the add's k stay
        xmapadd(x, t->cand);
    } else if (f==FMT_DA && ext && xsimdload8x4(x, irop, home)) {
        // the pair and the v128.load32_zero before it: one load
    } else if (f==FMT_DA && ext) {
        c[0].op  = (u64)fop;
        c[1].r.d = home;                        // r.a stays
    } else if (f==FMT_DAB && cop==IR_CONSTV) {
        c[0].op  = (u64)fop;
        c[1].r.d = home;                        // cells 2-3 stay
        c[1].r.a = s[0];
    } else {
        return 0;
    }
    return 1;
}

// One step of a relaxed sequence: op, a DA or DAB, from a (and b) into
// d.
static void xsimdstep(Xlat *x, i32 op, u16 d, u16 a, u16 b)
{
    Cell *c = xemit(x, op);
    c[1].r.d = d;
    c[1].r.a = a;
    c[1].r.b = b;
}

// The relaxed instructions whose rows name IR_NONE (§11.5), as
// sequences of 2.0 ops through the deepest operand's home slot h. madd
// and nmadd, of three operands a, b, c:
//
//   madd       MUL h = a*b;  ADD h = h + c
//   nmadd      NEG h = -a;   MUL h = h*b;  ADD h = h + c
//
// Each step is one handler that rounds its result into a slot, so madd
// is unfused by construction, wherever the compiler's contraction might
// reach (§7.8), and nmadd's negation is exact, so it rounds -(a*b) once
// and the sum once. NaNs follow the ops' rules in turn: a's over b's,
// then the product's over c's (AArch64: unless only the later one is
// signaling, §7.8).
//
// The dot products, a and b signed, as the reference interpreter
// computes them (§11.5), through one scratch v128 t above the operands
// (the frame's top). Both begin with each pair's exact sum:
//
//   t = i16x8.extmul_low_s a, b;   t = i32x4.extadd_pairwise_s t
//   h = i16x8.extmul_high_s a, b;  h = i32x4.extadd_pairwise_s h
//
// Each i16 product fits (-128*-128 = 16384 at most), so each i32 lane
// is a pair's sum, in [-32512, 32768]. The i16x8 form keeps each lane's
// low half, the sum wrapped to i16 (-128*-128 twice is -32768):
//
//   h = i8x16.shuffle t, h  (bytes 0 1 4 5 ... 28 29)
//
// The add form wants each four products' exact sum, plus c, wrapping in
// i32. The negated pair sums, in [-32768, 32512], fit i16, so they
// narrow exactly, and a pairwise sum of them is the negated quad's:
//
//   t = i32x4.neg t;  h = i32x4.neg h;  h = i16x8.narrow_s t, h
//   h = i32x4.extadd_pairwise_s h;      h = i32x4.sub c, h
//
// Two shuffles deinterleaving t and h, then two adds, would do too: a
// step fewer, faster on AArch64, where a shuffle is tbl and tbx, but
// slower where it is a byte loop (x86), and a second scratch v128.
//
// Writing h early is safe: only a's value can be there, and a is read
// by no later step; b and c are read where they are, an alias's local
// or their own home slots above h, never h or t. The last step writes
// h, as one op would, so a local.set may retarget it, or its CANON
// under SWASHM_LOAD_CANONNAN, and no superinstruction fuses any step:
// they are emitted as here in both modes. One Wasm instruction, ticked
// once (§6.6). The dots' scratch slots extend the frame past the
// pushes, so the validator checks them against SWASHM_MAXFRAME live or
// not, as it checks pushes (simdscratch in valid_simd.cpp). The i16x8
// form's IR is §6.12's 96 bytes for a 3-byte instruction; the add
// form's passes it, 144 bytes, and the excess counts in t->over.
static void xsimdseq(Xlat *x)
{
    b32 dot  = x->wop==WOP_I16X8RELAXEDDOTI8X16I7X16S ||
               x->wop==WOP_I32X4RELAXEDDOTI8X16I7X16ADDS;
    i32 npop = x->wop==WOP_I16X8RELAXEDDOTI8X16I7X16S ? 2 : 3;
    i32 top  = x->top;
    affirm(!dot || top+2<=SWASHM_MAXFRAME);     // valid_simd.cpp checked
    xpeak(x, top);
    xtick(x);
    i32 at   = xhere(x);
    u16 home = x->opd[x->nopd-npop].slot;
    u16 a    = xread(x, npop-1);
    u16 b    = xread(x, npop-2);
    u16 c    = npop==3 ? xread(x, 0) : 0;
    u16 t    = (u16)top;
    i32 add  = IR_NONE;                     // the last step, reading c
    switch (x->wop) {
    case WOP_F32X4RELAXEDNMADD:
        xsimdstep(x, IR_F32X4NEG, home, a, 0);
        a = home;
        [[fallthrough]];
    case WOP_F32X4RELAXEDMADD:
        xsimdstep(x, IR_F32X4MUL, home, a, b);
        add = IR_F32X4ADD;
        break;
    case WOP_F64X2RELAXEDNMADD:
        xsimdstep(x, IR_F64X2NEG, home, a, 0);
        a = home;
        [[fallthrough]];
    case WOP_F64X2RELAXEDMADD:
        xsimdstep(x, IR_F64X2MUL, home, a, b);
        add = IR_F64X2ADD;
        break;
    case WOP_I16X8RELAXEDDOTI8X16I7X16S:
    case WOP_I32X4RELAXEDDOTI8X16I7X16ADDS:
        xsimdstep(x, IR_I16X8EXTMULLOWI8X16S,      t,    a,    b);
        xsimdstep(x, IR_I32X4EXTADDPAIRWISEI16X8S, t,    t,    0);
        xsimdstep(x, IR_I16X8EXTMULHIGHI8X16S,     home, a,    b);
        xsimdstep(x, IR_I32X4EXTADDPAIRWISEI16X8S, home, home, 0);
        if (npop == 2) {
            static u8 const low[16] = {             // each i32's low i16
                0, 1, 4, 5, 8, 9, 12, 13, 16, 17, 20, 21, 24, 25, 28, 29,
            };
            Cell *s = xemit(x, IR_I8X16SHUFFLE);
            s[1].r.d = home;
            s[1].r.a = t;
            s[1].r.b = home;
            for (i32 i = 0; i < 16; i++) {      // bytes, as xsimd's SHUF
                ((u8 *)(s+2))[i] = low[i];
            }
        } else {
            xsimdstep(x, IR_I32X4NEG,                  t,    t,    0);
            xsimdstep(x, IR_I32X4NEG,                  home, home, 0);
            xsimdstep(x, IR_I16X8NARROWI32X4S,         home, t,    home);
            xsimdstep(x, IR_I32X4EXTADDPAIRWISEI16X8S, home, home, 0);
            xsimdstep(x, IR_I32X4SUB,                  home, c,    home);
        }
        break;
    default:
        affirm(0);
    }
    if (add != IR_NONE) {
        xsimdstep(x, add, home, home, c);
    }
    for (i32 k = 0; k < npop; k++) {
        xrelease(x, x->opd + x->nopd - 1 - k);
    }
    xpeak(x, dot ? top+2 : home+2);
    i32 bytes = 8*(xhere(x) - at);
    x->t->over += bytes>96 ? bytes-96 : 0;
    xsimdcanonat(x, add, home);
}

// imm: the lane byte or the 16 shuffle bytes, else 0. memidx, offset:
// a memory op's memarg.
static void xsimd(Xlat *x, i32 irop, u8 *imm, u32 memidx, u64 offset)
{
    if (irop == IR_NONE) {                  // a relaxed sequence
        xsimdseq(x);
        return;
    }
    char const *sig  = wasmops[x->wop].sig;
    i32         npop = 0;
    for (; sig[npop] != ':'; npop++) {}
    char        r    = sig[npop+1];
    i32         rw   = r=='v' ? 2 : r ? 1 : 0;      // the result's slots
    if (irmemx(irop) != IR_NONE) {          // a memory access
        irop = offset>0xffffffffu ? irmemx(irop)
                                  : irpick(x->m, irop, memidx, 0);
    }
    IrInfo      info = irinfo[irop];
    u8          f    = info.format;
    affirm(npop>=1 && npop<=3 && info.width==2);

    xpeak(x, x->top);
    xtick(x);

    Operand *deep = x->opd + x->nopd - npop;
    u16      home = deep->slot;
    i32      fop  = x->plain ? -1 : xsimdfused(irop);
    if (f==FMT_SHIFT && fop>=0 && xopd(x, 0)->kind==E_CONST) {
        u16   a = xread(x, 1);              // a constant count: no slot
        Cell *c = xemit(x, fop);
        c[1].r.d = home;
        c[1].r.a = a;
        c[1].r.c = (u16)(xopd(x, 0)->imm & 63);
        xrelease(x, deep);
        xpeak(x, home + 2);
        return;
    }

    u16 s[3] = {};
    for (i32 k = 0; k < npop; k++) {
        s[k] = xread(x, npop-1-k);
    }
    if (xsimdfuse(x, irop, fop, home, s, offset)) {
        for (i32 k = 0; k < npop; k++) {
            xrelease(x, x->opd + x->nopd - 1 - k);
        }
        xpeak(x, home + rw);
        xsimdcanonat(x, irop, home);
        return;
    }
    Cell *c = xemit(x, irop);
    switch (f) {
    case FMT_DAI:
        c[1].ri.d = home;
        c[1].ri.a = s[0];
        c[1].ri.i = (i32)(u32)offset;
        break;
    case FMT_SAI:
        c[1].ri.d = s[1];
        c[1].ri.a = s[0];
        c[1].ri.i = (i32)(u32)offset;
        break;
    case FMT_LANEMEM:
    case FMT_LANEMEMX:
        affirm(imm);
        c[1].r.d  = info.flags&PRODUCES ? home : 0;
        c[1].r.a  = s[0];
        c[1].r.b  = s[1];
        c[1].r.c  = imm[0];
        if (f == FMT_LANEMEM) {
            c[2].w.lo = (u32)offset;
        } else {
            c[2].k    = offset;
            c[3].w.lo = memidx;
        }
        break;
    case FMT_MEMX:                          // a load's r.b is 0
        c[1].r.d  = info.flags&PRODUCES ? home : s[1];
        c[1].r.a  = s[0];
        c[2].k    = offset;
        c[3].w.lo = memidx;
        break;
    case FMT_LANEGET: case FMT_LANESET:
        affirm(imm);
        c[1].r.d = home;
        c[1].r.a = s[0];
        c[1].r.b = s[1];
        c[1].r.c = imm[0];
        break;
    case FMT_SHUF:
        affirm(imm);
        c[1].r.d = home;
        c[1].r.a = s[0];
        c[1].r.b = s[1];
        for (i32 i = 0; i < 16; i++) {      // bytes, the same on any host
            ((u8 *)(c+2))[i] = imm[i];
        }
        break;
    case FMT_DA:    case FMT_DAB:  case FMT_DABC:
    case FMT_SPLAT: case FMT_TEST: case FMT_SHIFT:
        c[1].r.d = home;
        c[1].r.a = s[0];
        c[1].r.b = s[1];
        c[1].r.c = s[2];
        break;
    default:
        affirm(0);
    }
    for (i32 k = 0; k < npop; k++) {
        xrelease(x, x->opd + x->nopd - 1 - k);
    }
    xpeak(x, home + rw);
    xsimdcanonat(x, irop, home);
}
