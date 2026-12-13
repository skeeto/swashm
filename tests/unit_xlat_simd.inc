// unit_xlat_simd.inc: unit tests for xlat_simd.cpp: the 0xFD hook's IR
// for every row and cell by cell per format, aliases through v128
// locals, retargeting, NaN canonicalization, fuel, the IR bound, and
// plain against optimized translation (§6.9, §6.12, §9.3)
//
// Included by unit.cpp after unit_xlat.inc, whose module builder and
// checks it uses: XT, XFUNC, unit_xload, unit_xcheck (structure, slots
// in the frame, an offset map entry at exactly each TRAPS op). As
// unit_xlat.inc runs its bodies on unit_xexec, bodies here run on
// unit_xsexec, a small interpreter over unlinked IR that knows the ops
// used here and charges fuel as run() does (§6.6). It is an oracle for
// the translator alone, independent of linking and of simd.cpp's
// helpers, and it works on the little-endian image byte by byte, so a
// wrong lane order shows on any host. The linked v128 handlers are
// tested through run() by unit_simd.inc, and translated bodies end to
// end by the spec suite's simd/*.wast.
// Owner: M3 simdx; M8 relaxed adds the relaxed rows.
//
// This is free and unencumbered software released into the public domain.

struct XSRun {                  // one unit_xsexec run
    u64 fuel;
    i64 steps;
    u8  mem[128];
    u64 stack[64];
};

struct XSRes {
    i32 status;
    u64 fuel;
    u64 vals[4];
    u8  mem[128];
};

static XSRun unit_xsr;

static u32 unit_xsrd32(u8 *p)
{
    return (u32)p[0] | (u32)p[1]<<8 | (u32)p[2]<<16 | (u32)p[3]<<24;
}

static void unit_xswr32(u8 *p, u32 v)
{
    for (i32 i = 0; i < 4; i++) {
        p[i] = (u8)(v >> 8*i);
    }
}

// Two slots holding the image of an i32x4 (a, b, c, d).
static void unit_xsv(u64 *slots, u32 a, u32 b, u32 c, u32 d)
{
    u8 v[16];
    unit_xswr32(v+0, a);
    unit_xswr32(v+4, b);
    unit_xswr32(v+8, c);
    unit_xswr32(v+12, d);
    xcpy(slots, v, 16);
}

// Lane i of the i32x4 image in two slots.
static u32 unit_xslane(u64 *slots, i32 i)
{
    u8 v[16];
    xcpy(v, slots, 16);
    return unit_xsrd32(v + 4*i);
}

// The image at slot s, if it lies in c's frame, else zeros: a field
// overlaid by an immediate may name any slot.
static void unit_xsget(u8 *v, Code *c, u64 *fp, u16 s)
{
    xset(v, 0, 16);
    if (s+2 <= c->frameslots) {
        xcpy(v, fp+s, 16);
    }
}

// Run c with its frame at fp. Returns 0, a trap code, or UNIT_XBAD for
// an op it doesn't know.
static i32 unit_xsexec(Code *c, u64 *fp)
{
    XSRun *r = &unit_xsr;
    r->fuel += c->cost;
    for (i32 i = 0; i < c->zcount; i++) {
        fp[c->zfrom+i] = 0;
    }
    for (i32 i = 0;;) {
        i32 n = unit_xlen(c, i);
        if (!n || ++r->steps>(1<<22)) {
            return UNIT_XBAD;
        }
        Cell *ip = c->ir + i;
        i32   op = (i32)ip[0].op;
        Cell  c1 = ip[1];
        u16   d  = c1.r.d;
        u8    va[16], vb[16], vc[16], vr[16];
        unit_xsget(va, c, fp, c1.r.a);
        unit_xsget(vb, c, fp, c1.r.b);
        unit_xsget(vc, c, fp, c1.r.c);
        xset(vr, 0, 16);
        u64 ea = 0;
        i32 to = -1;                        // a taken branch's cell
        switch (op) {
        case IR_COPY:    fp[d] = fp[c1.r.a];                        break;
        case IR_MOVE:    xmov(fp+d, fp+c1.r.a, c1.r.b*8);           break;
        case IR_CONST32: fp[c1.ri.d] = (u32)c1.ri.i;                break;
        case IR_CONST64: fp[d] = ip[2].k;                           break;
        case IR_CONSTV:  xcpy(fp+d, ip+2, 16);                      break;
        case IR_I32ADD:  fp[d] = (u32)(fp[c1.r.a] + fp[c1.r.b]);    break;
        case IR_I32EQZ:  fp[d] = !(u32)fp[c1.r.a];                  break;
        case IR_I32X4ADD:
            for (i32 k = 0; k < 16; k += 4) {
                unit_xswr32(vr+k, unit_xsrd32(va+k) + unit_xsrd32(vb+k));
            }
            xcpy(fp+d, vr, 16);
            break;
        case IR_I32X4SHL:
            for (i32 k = 0; k < 16; k += 4) {
                unit_xswr32(vr+k, unit_xsrd32(va+k) << (fp[c1.r.b] & 31));
            }
            xcpy(fp+d, vr, 16);
            break;
        case IR_I32ADDI: fp[d] = (u32)(fp[c1.ri.a] + (u32)c1.ri.i);  break;
        case IR_I32X4ADDK:
            for (i32 k = 0; k < 16; k += 4) {
                unit_xswr32(vr+k, unit_xsrd32(va+k) +
                                  unit_xsrd32((u8 *)(ip+2) + k));
            }
            xcpy(fp+d, vr, 16);
            break;
        case IR_I32X4SHLI:
            for (i32 k = 0; k < 16; k += 4) {
                unit_xswr32(vr+k, unit_xsrd32(va+k) << (c1.r.c & 31));
            }
            xcpy(fp+d, vr, 16);
            break;
        case IR_I16X8EXTENDLOWI8X16U:
            for (i32 k = 0; k < 8; k++) {
                vr[2*k] = va[k];
            }
            xcpy(fp+d, vr, 16);
            break;
        case IR_I32X4EXTENDLOWI16X8U:
            for (i32 k = 0; k < 4; k++) {
                vr[4*k]   = va[2*k];
                vr[4*k+1] = va[2*k+1];
            }
            xcpy(fp+d, vr, 16);
            break;
        case IR_I32X4EXTENDLOWI8X16U:
            for (i32 k = 0; k < 4; k++) {
                vr[4*k] = va[k];
            }
            xcpy(fp+d, vr, 16);
            break;
        case IR_I16X8EXTENDLOWI8X16S:
            for (i32 k = 0; k < 8; k++) {
                vr[2*k]   = va[k];
                vr[2*k+1] = va[k]&0x80 ? 0xff : 0;
            }
            xcpy(fp+d, vr, 16);
            break;
        case IR_I32X4EXTENDLOWI16X8S:
            for (i32 k = 0; k < 4; k++) {
                vr[4*k]   = va[2*k];
                vr[4*k+1] = va[2*k+1];
                vr[4*k+2] = vr[4*k+3] = va[2*k+1]&0x80 ? 0xff : 0;
            }
            xcpy(fp+d, vr, 16);
            break;
        case IR_I32X4EXTENDLOWI8X16S:
            for (i32 k = 0; k < 4; k++) {
                vr[4*k] = va[k];
                vr[4*k+1] = vr[4*k+2] = vr[4*k+3] = va[k]&0x80 ? 0xff : 0;
            }
            xcpy(fp+d, vr, 16);
            break;
        case IR_I32X4SPLAT:
            for (i32 k = 0; k < 16; k += 4) {
                unit_xswr32(vr+k, (u32)fp[c1.r.a]);
            }
            xcpy(fp+d, vr, 16);
            break;
        case IR_I32X4EXTRACTLANE:
            fp[d] = unit_xsrd32(va + 4*(c1.r.c & 3));
            break;
        case IR_I32X4REPLACELANE:
            xcpy(vr, va, 16);
            unit_xswr32(vr + 4*(c1.r.c & 3), (u32)fp[c1.r.b]);
            xcpy(fp+d, vr, 16);
            break;
        case IR_I8X16SHUFFLE:
            for (i32 k = 0; k < 16; k++) {
                i32 s = ((u8 *)(ip+2))[k] & 31;
                vr[k] = s<16 ? va[s] : vb[s-16];
            }
            xcpy(fp+d, vr, 16);
            break;
        case IR_V128NOT:
            for (i32 k = 0; k < 16; k++) {
                vr[k] = (u8)~va[k];
            }
            xcpy(fp+d, vr, 16);
            break;
        case IR_V128BITSELECT:
            for (i32 k = 0; k < 16; k++) {
                vr[k] = (u8)((va[k] & vc[k]) | (vb[k] & ~vc[k]));
            }
            xcpy(fp+d, vr, 16);
            break;
        case IR_V128ANYTRUE:
            fp[d] = 0;
            for (i32 k = 0; k < 16; k++) {
                fp[d] |= va[k] != 0;
            }
            break;
        case IR_V128LOAD:
            ea = (u64)(u32)fp[c1.ri.a] + (u32)c1.ri.i;
            if (ea+16 > sizeof(r->mem)) return SWASHM_TRAP_MEMORY;
            xcpy(fp+c1.ri.d, r->mem+ea, 16);
            break;
        case IR_V128LOADA:
            ea = (u32)(fp[c1.ri.a] + (u32)c1.ri.i);
            if (ea+16 > sizeof(r->mem)) return SWASHM_TRAP_MEMORY;
            xcpy(fp+c1.ri.d, r->mem+ea, 16);
            break;
        case IR_V128LOAD32ZERO:
        case IR_V128LOAD32ZEROA:
        case IR_V128LOAD8X4U:
        case IR_V128LOAD8X4UA:
            ea = op==IR_V128LOAD32ZEROA || op==IR_V128LOAD8X4UA
               ? (u32)(fp[c1.ri.a] + (u32)c1.ri.i)
               : (u64)(u32)fp[c1.ri.a] + (u32)c1.ri.i;
            if (ea+4 > sizeof(r->mem)) return SWASHM_TRAP_MEMORY;
            for (i32 k = 0; k < 4; k++) {
                b32 wide = op==IR_V128LOAD8X4U || op==IR_V128LOAD8X4UA;
                vr[wide ? 4*k : k] = r->mem[ea+k];
            }
            xcpy(fp+c1.ri.d, vr, 16);
            break;
        case IR_V128STORE:
            ea = (u64)(u32)fp[c1.ri.a] + (u32)c1.ri.i;
            if (ea+16 > sizeof(r->mem)) return SWASHM_TRAP_MEMORY;
            xcpy(r->mem+ea, fp+c1.ri.d, 16);
            break;
        case IR_V128LOAD32LANE:
            ea = (u64)(u32)fp[c1.r.a] + ip[2].w.lo;
            if (ea+4 > sizeof(r->mem)) return SWASHM_TRAP_MEMORY;
            xcpy(vr, vb, 16);
            xcpy(vr + 4*(c1.r.c & 3), r->mem+ea, 4);
            xcpy(fp+d, vr, 16);
            break;
        case IR_V128STORE8LANE:
            ea = (u64)(u32)fp[c1.r.a] + ip[2].w.lo;
            if (ea+1 > sizeof(r->mem)) return SWASHM_TRAP_MEMORY;
            r->mem[ea] = vb[c1.r.c & 15];
            break;
        case IR_FUEL:   r->fuel += c1.w.lo;                         break;
        case IR_TRAP:   return (i32)c1.w.lo;
        case IR_BR:     to = 1;                                     break;
        case IR_BRCOPY: fp[c1.r.d] = fp[c1.r.a];  to = 2;            break;
        case IR_BRZ:    to = !(u32)fp[c1.r.a] ? 2 : -1;             break;
        case IR_BRNZ:   to =  (u32)fp[c1.r.a] ? 2 : -1;             break;
        case IR_RETP:   return 0;
        case IR_RET1:   fp[0] = fp[c1.r.a];                 return 0;
        case IR_RETN:   xmov(fp, fp+c1.r.a, c1.r.b*8);      return 0;
        default:        return UNIT_XBAD;
        }
        if (op==IR_BRZ || op==IR_BRNZ) {
            r->fuel += to>0 ? ip[to].br.cost : c1.r.c;
        } else if (op == IR_BR) {
            r->fuel += ip[1].br.cost;
        } else if (op == IR_BRCOPY) {
            r->fuel += ip[2].br.cost;
        }
        i = to>0 ? i + to + ip[to].br.disp : i + n;
    }
}

// Load function 1 of x in mode plain, check its Code, and run it on
// args (slots).
static XSRes unit_xsrun(XT *x, b32 plain, u64 *args, i32 nargs)
{
    XSRes res = {};
    x->plain = plain;
    Err e = unit_xload(x);
    expect(unit_xok(e));
    if (!unit_xok(e)) {
        fprintf(stderr, "unit_xlat_simd: %d \"%.*s\" at %d\n", e.status,
                (int)e.message.len, (char *)e.message.data, (int)e.offset);
        res.status = UNIT_XBAD;
        return res;
    }
    expect(unit_xcheck(x->codes + 1));
    XSRun *r = &unit_xsr;
    r->fuel  = 0;
    r->steps = 0;
    xset(r->stack, 0xa5, sizeof(r->stack));
    for (i32 i = 0; i < nargs; i++) {
        r->stack[i] = args[i];
    }
    for (i32 i = 0; i < (i32)sizeof(r->mem); i++) {
        r->mem[i] = (u8)(i*7 + 1);
    }
    res.status = unit_xsexec(x->codes + 1, r->stack);
    res.fuel   = r->fuel;
    xcpy(res.vals, r->stack, sizeof(res.vals));
    xcpy(res.mem, r->mem, sizeof(res.mem));
    return res;
}

// Run in both modes: the same status, nres result slots, memory and
// fuel (§6.12), which is want_fuel, and the status want. Returns the
// optimized run.
static XSRes unit_xsboth(XT *x, u64 *args, i32 nargs, i32 nres, i32 want,
                         u64 want_fuel)
{
    XSRes p  = unit_xsrun(x, 1, args, nargs);
    XSRes o  = unit_xsrun(x, 0, args, nargs);
    b32   ok = p.status==want && o.status==want && p.fuel==o.fuel &&
               o.fuel==want_fuel;
    for (i32 i = 0; !want && i<nres; i++) {
        ok &= p.vals[i] == o.vals[i];
    }
    ok &= unit_xbytes(p.mem, countof(p.mem), o.mem, countof(o.mem));
    if (!ok) {
        fprintf(stderr, "unit_xsboth: status %d/%d fuel %llu/%llu (%llu)\n",
                p.status, o.status, (unsigned long long)p.fuel,
                (unsigned long long)o.fuel, (unsigned long long)want_fuel);
    }
    expect(ok);
    return o;
}

static b32 unit_xsdai(Cell *c, i32 op, u16 d, u16 a, i32 imm)
{
    return c[0].op==(u64)op && c[1].ri.d==d && c[1].ri.a==a && c[1].ri.i==imm;
}

// The lane count of an immediate kind, 0 for none.
static i32 unit_xslanes(u8 imm)
{
    switch (imm) {
    case IMM_LANE16: case IMM_MEMLANE0: return 16;
    case IMM_LANE8:  case IMM_MEMLANE1: return 8;
    case IMM_LANE4:  case IMM_MEMLANE2: return 4;
    case IMM_LANE2:  case IMM_MEMLANE3: return 2;
    }
    return 0;
}

// Every 0xFD row but v128.const and the six relaxed sequences
// (unit_xsrelaxed), translated in both modes from a body
// that gets its operands from parameters and drops its result: the
// row's format agrees with its signature, the instruction's fields are
// where the format puts them (aliases read the parameters' slots, plain
// mode copies to the home slots), one unit of fuel per instruction,
// and a CANON after exactly the listed float ops.
static void unit_xsrows()
{
    XT *x = &unit_xt;
    static u8 body[64];
    i32 rows = 0;
    i32 seqs = 0;
    for (i32 w = 0; w < WOP_COUNT; w++) {
        WasmOp op = wasmops[w];
        if (op.prefix!=0xfd || w==WOP_V128CONST) {
            continue;
        }
        rows++;
        if (op.irop == IR_NONE) {           // a sequence: unit_xsrelaxed
            expect(op.feature == SWASHM_F_RELAXEDSIMD);
            seqs++;
            continue;
        }
        IrInfo info = irinfo[op.irop];
        u8     f    = info.format;
        i32    np   = 0;
        for (; op.sig[np] != ':'; np++) {}
        char   res  = op.sig[np+1];
        i32    want = -1;                   // operands the format takes
        switch (f) {
        case FMT_DA: case FMT_SPLAT: case FMT_TEST: case FMT_LANEGET:
        case FMT_DAI:
            want = 1;
            break;
        case FMT_DAB: case FMT_SHIFT: case FMT_LANESET: case FMT_SHUF:
        case FMT_SAI: case FMT_LANEMEM:
            want = 2;
            break;
        case FMT_DABC:
            want = 3;
            break;
        }
        expect(np==want && info.width==2);
        b32 scalar = f==FMT_TEST || f==FMT_LANEGET;
        b32 none   = f==FMT_SAI || (f==FMT_LANEMEM && !(info.flags&PRODUCES));
        expect(scalar ? res && res!='v' : none ? !res : res=='v');
        b32 mem = f==FMT_DAI || f==FMT_SAI || f==FMT_LANEMEM;
        expect(!mem == !(info.flags & TRAPS));
        if (np != want) {
            continue;
        }

        // params: the operands; results: none
        char sig[8] = {};
        u16  slot[3] = {};
        i32  pslots = 0;
        for (i32 k = 0; k < np; k++) {
            sig[k]  = op.sig[k];
            slot[k] = (u16)pslots;
            pslots += op.sig[k]=='v' ? 2 : 1;
        }
        sig[np] = ':';
        unit_xinit(x);
        unit_vtype(&x->t, 0, sig);
        x->t.m.features |= op.feature;      // relaxed SIMD's (M8) too

        i32 len   = 0;
        i32 lanes = unit_xslanes(op.imm);
        body[len++] = 0x00;
        for (i32 k = 0; k < np; k++) {
            body[len++] = 0x20;
            body[len++] = (u8)k;
        }
        body[len++] = 0xfd;
        body[len++] = (u8)(op.code | (op.code>=0x80 ? 0x80 : 0));
        if (op.code >= 0x80) {
            body[len++] = (u8)(op.code >> 7);
        }
        if (mem) {
            body[len++] = 0x00;             // align 1
            body[len++] = 0x05;             // offset 5
        }
        if (lanes) {
            body[len++] = (u8)(lanes - 1);
        }
        if (op.imm == IMM_SHUFFLE) {
            for (i32 i = 0; i < 16; i++) {
                body[len++] = (u8)(31 - 2*i);
            }
        }
        if (res) {
            body[len++] = 0x1a;             // drop
        }
        body[len++] = 0x0b;
        x->bodies[1] = body;
        x->lens[1]   = len;

        for (i32 m = 0; m < 4; m++) {
            b32 plain = m & 1;
            b32 canon = m >> 1;
            x->plain = plain;
            x->t.m.flags = canon ? SWASHM_LOAD_CANONNAN : 0;
            Err e = unit_xload(x);
            expect(unit_xok(e));
            if (!unit_xok(e)) {
                fprintf(stderr, "unit_xsrows: %s\n", op.text);
                continue;
            }
            Code *c = x->codes + 1;
            expect(unit_xcheck(c));
            expect(c->cost == (u32)(np + 1 + (res ? 1 : 0)));
            expect(unit_xcount(c, op.irop) == 1);
            i32 nc = unit_xcount(c, IR_CANONF32X4) +
                     unit_xcount(c, IR_CANONF64X2);
            expect(nc == (canon && xsimdcanon(op.irop)>=0));

            i32 at = 0;
            for (; at<c->len && c->ir[at].op!=(u64)op.irop;) {
                at += unit_xlen(c, at);
            }
            if (at >= c->len) {
                continue;
            }
            u16 s[3] = {};
            u16 home = (u16)pslots;         // the first operand's slot
            for (i32 k = 0; k < np; k++) {
                s[k] = plain ? (u16)(home + slot[k]) : slot[k];
            }
            Cell *p  = c->ir + at;
            b32   ok = 1;
            switch (f) {
            case FMT_DAI:
                ok = unit_xsdai(p, op.irop, home, s[0], 5);
                break;
            case FMT_SAI:
                ok = unit_xsdai(p, op.irop, s[1], s[0], 5);
                break;
            case FMT_LANEMEM:
                ok = unit_xcell(p, op.irop, res ? home : 0, s[0], s[1],
                                (u16)(lanes - 1));
                ok &= p[2].w.lo==5 && p[2].w.hi==0;
                break;
            case FMT_LANEGET: case FMT_LANESET:
                ok = unit_xcell(p, op.irop, home, s[0], s[1],
                                (u16)(lanes - 1));
                break;
            case FMT_SHUF:
                ok = unit_xcell(p, op.irop, home, s[0], s[1], 0);
                for (i32 i = 0; i < 16; i++) {
                    ok &= ((u8 *)(p+2))[i] == 31 - 2*i;
                }
                break;
            default:
                ok = unit_xcell(p, op.irop, home, s[0], s[1], s[2]);
            }
            if (nc) {
                Cell *q = p + unit_xlen(c, at);
                ok &= q[1].r.d==home && q[1].r.a==home;
            }
            expect(ok);
            if (!ok) {
                fprintf(stderr, "unit_xsrows: %s, plain %d\n", op.text,
                        plain);
                        }
        }
    }
    expect(rows == 255);                    // 2.0's 235, relaxed SIMD's 20
    expect(seqs == 6);                      // madd, nmadd, both dots
    x->t.m.flags = 0;
}

// The formats cell by cell, in bodies mixing them, with the offset map
// of the memory ops.
static void unit_xsformats()
{
    XT *x = &unit_xt;

    // DABC, DA, DAB, SHUF; the shuffle feeds the end, so it writes slot 0
    unit_xinit(x);
    unit_vtype(&x->t, 0, "vvv:v");
    XFUNC(x, 1,
        0x00,
        0x20, 0x00, 0x20, 0x01, 0x20, 0x02,
        0xfd, 0x52,                             // v128.bitselect
        0xfd, 0x4d,                             // v128.not
        0x20, 0x01, 0xfd, 0x0e,                 // local.get 1 i8x16.swizzle
        0x20, 0x00, 0xfd, 0x0d,                 // local.get 0 i8x16.shuffle
        0, 17, 2, 19, 4, 21, 6, 23, 8, 25, 10, 27, 12, 29, 14, 31,
        0x0b);
    x->plain = 0;
    expect(unit_xok(unit_xload(x)));
    Code *c  = x->codes + 1;
    Cell *ir = c->ir;
    expect(c->len==11 && c->cost==9 && c->frameslots==12);
    expect(unit_xcell(ir+0, IR_V128BITSELECT, 6, 0, 2, 4));
    expect(unit_xcell(ir+2, IR_V128NOT, 6, 6, 0, 0));
    expect(unit_xcell(ir+4, IR_I8X16SWIZZLE, 6, 6, 2, 0));
    expect(unit_xcell(ir+6, IR_I8X16SHUFFLE, 0, 6, 0, 0));
    u8 lanes[16] = {0, 17, 2, 19, 4, 21, 6, 23, 8, 25, 10, 27, 12, 29, 14, 31};
    expect(unit_xbytes((u8 *)(ir+8), 16, lanes, 16));
    expect(ir[10].op == IR_RETP);
    expect(!c->noffmap);

    // SPLAT, SHIFT, LANESET, DAB, LANEGET, TEST
    unit_xinit(x);
    unit_vtype(&x->t, 0, "vi:i");
    XFUNC(x, 1,
        0x00,
        0x20, 0x01, 0xfd, 0x11,                 // local.get 1 i32x4.splat
        0x20, 0x01, 0xfd, 0xab, 0x01,           // local.get 1 i32x4.shl
        0x20, 0x01, 0xfd, 0x1c, 0x02,           // i32x4.replace_lane 2
        0x20, 0x00, 0xfd, 0xae, 0x01,           // local.get 0 i32x4.add
        0xfd, 0x1b, 0x03,                       // i32x4.extract_lane 3
        0x20, 0x00, 0xfd, 0x53,                 // local.get 0 v128.any_true
        0x6a,                                   // i32.add
        0x0b);
    expect(unit_xok(unit_xload(x)));
    ir = c->ir;
    expect(c->len==15 && c->cost==12 && c->frameslots==7);
    expect(unit_xcell(ir+0, IR_I32X4SPLAT, 3, 2, 0, 0));
    expect(unit_xcell(ir+2, IR_I32X4SHL, 3, 3, 2, 0));
    expect(unit_xcell(ir+4, IR_I32X4REPLACELANE, 3, 3, 2, 2));
    expect(unit_xcell(ir+6, IR_I32X4ADD, 3, 3, 0, 0));
    expect(unit_xcell(ir+8, IR_I32X4EXTRACTLANE, 3, 3, 0, 3));
    expect(unit_xcell(ir+10, IR_V128ANYTRUE, 4, 0, 0, 0));
    expect(unit_xcell(ir+12, IR_I32ADD, 0, 3, 4, 0));
    expect(ir[14].op == IR_RETP);
    u64 a[3];
    unit_xsv(a, 1, 2, 3, 4);
    a[2] = 3;
    // (3<<3 = 24; lane 2 = 3) + v = (25, 26, 6, 28); lane 3 + any_true
    XSRes o = unit_xsboth(x, a, 3, 1, 0, 12);
    expect(o.vals[0] == 29);

    // DAI, SAI, LANEMEM: the operands where they are, the offsets in
    // ri.i or cell 2, and an offset map entry at each
    unit_xinit(x);
    unit_vtype(&x->t, 0, "iv:v");
    XFUNC(x, 1,
        0x00,
        0x20, 0x00, 0xfd, 0x00, 0x04, 0x10,     // v128.load offset=16
        0x20, 0x00, 0x20, 0x01,
        0xfd, 0x0b, 0x04, 0x20,                 // v128.store offset=32
        0x20, 0x00, 0xfd, 0x5c, 0x02, 0x04,     // v128.load32_zero offset=4
        0x1a,                                   // drop
        0x20, 0x00, 0x20, 0x01,
        0xfd, 0x5b, 0x03, 0x08, 0x01,           // v128.store64_lane 8 1
        0x20, 0x00, 0x20, 0x01,
        0xfd, 0x55, 0x01, 0x02, 0x07,           // v128.load16_lane 2 7
        0xfd, 0xae, 0x01,                       // i32x4.add
        0x0b);
    expect(unit_xok(unit_xload(x)));
    ir = c->ir;
    expect(c->len==15 && c->cost==15 && c->frameslots==8);
    expect(unit_xsdai(ir+0, IR_V128LOAD, 3, 0, 16));
    expect(unit_xsdai(ir+2, IR_V128STORE, 1, 0, 32));
    expect(unit_xsdai(ir+4, IR_V128LOAD32ZERO, 5, 0, 4));
    expect(unit_xcell(ir+6, IR_V128STORE64LANE, 0, 0, 1, 1));
    expect(ir[8].w.lo==8 && ir[8].w.hi==0);
    expect(unit_xcell(ir+9, IR_V128LOAD16LANE, 5, 0, 1, 7));
    expect(ir[11].w.lo==2 && ir[11].w.hi==0);
    expect(unit_xcell(ir+12, IR_I32X4ADD, 0, 3, 5, 0));
    expect(ir[14].op == IR_RETP);
    u8 map[] = {0, 3, 2, 8, 2, 6, 2, 9, 3, 9};
    expect(unit_xbytes(c->offmap, c->noffmap, map, countof(map)));
    expect(unit_xcheck(c));

    // Plain: the same instructions, the operands copied home first
    x->plain = 1;
    expect(unit_xok(unit_xload(x)));
    expect(c->cost == 15);
    expect(unit_xcheck(c));
    ir = c->ir;
    expect(c->len == 32);
    expect(unit_xcount(c, IR_COPY)==5 && unit_xcount(c, IR_MOVE)==3);
    expect(unit_xsdai(ir+2, IR_V128LOAD, 3, 3, 16));
    expect(unit_xsdai(ir+8, IR_V128STORE, 6, 5, 32));
    expect(unit_xcell(ir+18, IR_V128STORE64LANE, 0, 5, 6, 1));
    expect(unit_xcell(ir+25, IR_V128LOAD16LANE, 5, 5, 6, 7));
    expect(unit_xcell(ir+30, IR_RETN, 0, 3, 2, 0));
}

// Aliases through v128 locals: a write to a local sends its aliases
// home first, retargeting writes a producer's result straight into a
// local, a v128.const too, and aliases go home at control entries.
static void unit_xsalias()
{
    XT *x = &unit_xt;
    unit_xinit(x);
    unit_vtype(&x->t, 0, "vv:v");
    XFUNC(x, 1,
        0x01, 0x01, 0x7b,                       // (local $t v128)
        0x20, 0x00,                             // local.get 0: an alias
        0x20, 0x01, 0x21, 0x00,                 // local.set 0 (local 1)
        0x20, 0x00, 0xfd, 0xae, 0x01,           // local.get 0 i32x4.add
        0x21, 0x02,                             // local.set $t: retargeted
        0x20, 0x02,
        0x0b);
    x->plain = 0;
    expect(unit_xok(unit_xload(x)));
    Code *c  = x->codes + 1;
    Cell *ir = c->ir;
    expect(c->len==8 && c->cost==7);
    expect(unit_xcell(ir+0, IR_MOVE, 6, 0, 2, 0));  // the old local 0
    expect(unit_xcell(ir+2, IR_MOVE, 0, 2, 2, 0));
    expect(unit_xcell(ir+4, IR_I32X4ADD, 4, 6, 0, 0));
    expect(unit_xcell(ir+6, IR_RETN, 0, 4, 2, 0));
    u64 a[4];
    unit_xsv(a+0, 1, 2, 3, 4);
    unit_xsv(a+2, 10, 20, 30, 40);
    XSRes o = unit_xsboth(x, a, 4, 2, 0, 7);
    for (i32 i = 0; i < 4; i++) {
        expect(unit_xslane(o.vals, i) == 11*(u32)(i + 1));
    }

    // CONSTV is a producer too: retargeted into the local, and the
    // second, operand b of the add, fuses into it (I32X4ADDK)
    unit_xinit(x);
    unit_vtype(&x->t, 0, "v:v");
    XFUNC(x, 1,
        0x01, 0x01, 0x7b,                       // (local $k v128)
        0xfd, 0x0c, 5,0,0,0, 6,0,0,0, 7,0,0,0, 8,0,0,0,
        0x21, 0x01,                             // local.set $k
        0x20, 0x00,
        0xfd, 0x0c, 1,0,0,0, 1,0,0,0, 1,0,0,0, 1,0,0,0,
        0xfd, 0xae, 0x01,                       // i32x4.add
        0x20, 0x01, 0xfd, 0xae, 0x01,           // local.get $k i32x4.add
        0x0b);
    expect(unit_xok(unit_xload(x)));
    ir = c->ir;
    expect(c->len==11 && c->cost==7);
    expect(ir[0].op==IR_CONSTV && ir[1].r.d==2);
    expect(unit_xslane((u64 *)(ir+2), 3) == 8);
    expect(unit_xcell(ir+4, IR_I32X4ADDK, 4, 0, 0, 0));
    expect(unit_xslane((u64 *)(ir+6), 3) == 1);
    expect(unit_xcell(ir+8, IR_I32X4ADD, 0, 4, 2, 0));
    expect(ir[10].op == IR_RETP);
    unit_xsv(a, 100, 200, 300, 400);
    o = unit_xsboth(x, a, 2, 2, 0, 7);
    for (i32 i = 0; i < 4; i++) {
        expect(unit_xslane(o.vals, i) == 100*(u32)(i + 1) + 6 + (u32)i);
    }

    // An alias on the stack goes home at block entry, before the block
    // writes its local
    unit_xinit(x);
    unit_vtype(&x->t, 0, "v:v");
    XFUNC(x, 1,
        0x00,
        0x20, 0x00,                             // local.get 0
        0x02, 0x40,                             // block
        0x20, 0x00, 0x20, 0x00,
        0xfd, 0xae, 0x01, 0x21, 0x00,           //   local 0 += local 0
        0x0b,                                   // end
        0x20, 0x00, 0xfd, 0xae, 0x01,           // local.get 0 i32x4.add
        0x0b);
    expect(unit_xok(unit_xload(x)));
    ir = c->ir;
    expect(c->len==7 && c->cost==7);
    expect(unit_xcell(ir+0, IR_MOVE, 2, 0, 2, 0));
    expect(unit_xcell(ir+2, IR_I32X4ADD, 0, 0, 0, 0));
    expect(unit_xcell(ir+4, IR_I32X4ADD, 0, 2, 0, 0));
    expect(ir[6].op == IR_RETP);
    unit_xsv(a, 1, 2, 3, 0x80000000);
    o = unit_xsboth(x, a, 2, 2, 0, 7);
    expect(unit_xslane(o.vals, 1)==6 && unit_xslane(o.vals, 3)==0x80000000);
}

// SWASHM_LOAD_CANONNAN: a CANON in place after each float op that may
// make a NaN, none after abs, neg or pmin; local.set retargets the CANON.
static void unit_xscanon()
{
    XT *x = &unit_xt;
    unit_xinit(x);
    unit_vtype(&x->t, 0, "vv:v");
    XFUNC(x, 1,
        0x00,
        0x20, 0x00, 0x20, 0x01, 0xfd, 0xe4, 0x01,   // f32x4.add
        0xfd, 0xe1, 0x01,                           // f32x4.neg
        0x20, 0x01, 0xfd, 0xea, 0x01,               // f32x4.pmin
        0xfd, 0x5f,                                 // f64x2.promote_low
        0x21, 0x00,                                 // local.set 0
        0x20, 0x00,
        0x0b);
    x->t.m.flags = SWASHM_LOAD_CANONNAN;
    x->plain = 0;
    expect(unit_xok(unit_xload(x)));
    Code *c  = x->codes + 1;
    Cell *ir = c->ir;
    expect(c->len==13 && c->cost==9);
    expect(unit_xcell(ir+0, IR_F32X4ADD, 4, 0, 2, 0));
    expect(unit_xcell(ir+2, IR_CANONF32X4, 4, 4, 0, 0));
    expect(unit_xcell(ir+4, IR_F32X4NEG, 4, 4, 0, 0));
    expect(unit_xcell(ir+6, IR_F32X4PMIN, 4, 4, 2, 0));
    expect(unit_xcell(ir+8, IR_F64X2PROMOTELOWF32X4, 4, 4, 0, 0));
    expect(unit_xcell(ir+10, IR_CANONF64X2, 0, 4, 0, 0));
    expect(ir[12].op == IR_RETP);
    expect(unit_xcheck(c));
    x->plain = 1;
    expect(unit_xok(unit_xload(x)));
    expect(c->cost == 9);
    expect(unit_xcount(c, IR_CANONF32X4) == 1);
    expect(unit_xcount(c, IR_CANONF64X2) == 1);
    x->t.m.flags = 0;
    x->plain = 0;
    expect(unit_xok(unit_xload(x)));
    expect(unit_xcount(c, IR_CANONF32X4) == 0);
    expect(unit_xcount(c, IR_CANONF64X2) == 0);
    expect(c->len == 9);
}

// Fuel: a loop of SIMD ops costs one unit per Wasm instruction in both
// modes; memory ops and their traps; SIMD in translator-dead code emits
// and charges nothing.
static void unit_xsfuel()
{
    XT *x = &unit_xt;
    unit_xinit(x);
    unit_vtype(&x->t, 0, "v:i");
    XFUNC(x, 1,
        0x00,
        0x03, 0x40,                             // loop
        0x20, 0x00, 0x41, 0x7f, 0xfd, 0x11,     //   v + splat(-1)
        0xfd, 0xae, 0x01,
        0x22, 0x00,                             //   local.tee 0
        0xfd, 0x1b, 0x00,                       //   i32x4.extract_lane 0
        0x0d, 0x00,                             //   br_if 0
        0x0b,                                   // end
        0x20, 0x00, 0xfd, 0x1b, 0x01,           // lane 1
        0x0b);
    for (u32 n = 1; n < 5; n++) {
        u64 a[2];
        unit_xsv(a, n, 100, 0, 0);
        XSRes o = unit_xsboth(x, a, 2, 1, 0, 7*n + 2);
        expect(o.vals[0] == 100 - n);
    }

    // Lane loads and stores, and a trap past the memory's end
    unit_xinit(x);
    unit_vtype(&x->t, 0, "i:i");
    XFUNC(x, 1,
        0x01, 0x01, 0x7b,                       // (local $v v128)
        0x20, 0x00, 0xfd, 0x00, 0x04, 0x04,     // v128.load offset=4
        0x21, 0x01,
        0x20, 0x00, 0x20, 0x01,
        0xfd, 0x0b, 0x04, 0x20,                 // v128.store offset=32
        0x20, 0x00, 0x20, 0x01,
        0xfd, 0x56, 0x02, 0x08, 0x02,           // v128.load32_lane 8 2
        0x21, 0x01,
        0x20, 0x00, 0x20, 0x01,
        0xfd, 0x58, 0x00, 0x32, 0x0d,           // v128.store8_lane 50 13
        0x20, 0x01, 0xfd, 0x1b, 0x02,           // i32x4.extract_lane 2
        0x0b);
    u64   a[1] = {3};
    XSRes o    = unit_xsboth(x, a, 1, 1, 0, 15);
    expect(o.vals[0] == unit_xsrd32(unit_xsr.mem + 3 + 8));
    expect(o.mem[53] == (u8)((3 + 4 + 13)*7 + 1));  // lane 13 of the load
    expect(o.mem[35] == (u8)((3 + 4)*7 + 1));
    a[0] = 100;
    unit_xsboth(x, a, 1, 0, SWASHM_TRAP_MEMORY, 15);

    // Translator-dead: after a block whose end no branch reaches
    unit_xinit(x);
    unit_vtype(&x->t, 0, "i:");
    XFUNC(x, 1,
        0x00,
        0x02, 0x40, 0x00, 0x0b,                 // block unreachable end
        0x20, 0x00, 0xfd, 0x11,                 // local.get 0 i32x4.splat
        0xfd, 0x0c, 1,0,0,0, 2,0,0,0, 3,0,0,0, 4,0,0,0,
        0xfd, 0xae, 0x01, 0xfd, 0x53,           // i32x4.add v128.any_true
        0x1a,
        0x0b);
    x->plain = 0;
    expect(unit_xok(unit_xload(x)));
    Code *c = x->codes + 1;
    expect(c->len==2 && c->cost==1 && c->ir[0].op==IR_TRAP);
    unit_xsboth(x, a, 1, 0, SWASHM_TRAP_UNREACHABLE, 1);
}

// The IR bound, 32 bytes per body byte plus 64 (§6.12), which xfinish
// also asserts in test builds: the densest SIMD bodies, an op and its
// CANON per 2 input bytes, shuffles of v128 locals in plain mode, a
// chain split by FUEL with exact fuel across the split, and the relaxed
// dot_add's allowed excess.
static void unit_xsbound()
{
    XT *x = &unit_xt;
    static u8 body[160000];
    unit_xinit(x);
    unit_vtype(&x->t, 0, "v:v");
    i32 len = 0;
    body[len++] = 0x00;
    body[len++] = 0x20;
    body[len++] = 0x00;
    for (i32 i = 0; i < 1000; i++) {
        body[len++] = 0xfd;
        body[len++] = 0x67;                 // f32x4.ceil, then a CANON
    }
    body[len++] = 0x0b;
    x->bodies[1] = body;
    x->lens[1]   = len;
    x->t.m.flags = SWASHM_LOAD_CANONNAN;
    for (i32 p = 0; p < 2; p++) {
        x->plain = p;
        expect(unit_xok(unit_xload(x)));
        Code *c = x->codes + 1;
        expect(unit_xcheck(c));
        expect(c->cost == 1001);
        expect(unit_xcount(c, IR_CANONF32X4) == 1000);
        expect((i64)c->len*8 <= 32*(i64)len + 64);
    }
    x->t.m.flags = 0;

    // Shuffles with a local: each 20 input bytes, in plain mode a MOVE
    // and a SHUF, 48 bytes; the result runs on both translations
    unit_xinit(x);
    unit_vtype(&x->t, 0, "vv:v");
    len = 0;
    body[len++] = 0x00;
    body[len++] = 0x20;
    body[len++] = 0x00;
    for (i32 i = 0; i < 500; i++) {
        body[len++] = 0x20;
        body[len++] = 0x01;
        body[len++] = 0xfd;
        body[len++] = 0x0d;
        for (i32 k = 0; k < 16; k++) {
            body[len++] = (u8)((k + 1) & 31);
        }
    }
    body[len++] = 0x0b;
    x->bodies[1] = body;
    x->lens[1]   = len;
    u64 a[4];
    unit_xsv(a+0, 0x03020100, 0x07060504, 0x0b0a0908, 0x0f0e0d0c);
    unit_xsv(a+2, 0x13121110, 0x17161514, 0x1b1a1918, 0x1f1e1d1c);
    XSRes o = unit_xsboth(x, a, 4, 2, 0, 1001);
    // each shuffle moves the first operand's bytes down by one, filling
    // from the second's byte 0: after 500, bytes 0-15 are 16s
    expect(unit_xslane(o.vals, 0) == 0x10101010);
    expect(unit_xslane(o.vals, 3) == 0x10101010);
    for (i32 p = 0; p < 2; p++) {
        x->plain = p;
        expect(unit_xok(unit_xload(x)));
        expect((i64)x->codes[1].len*8 <= 32*(i64)len + 64);
    }

    // 70,000 v128.nots pass the u16 chain: one FUEL split, and the fuel
    // is still one unit per instruction
    unit_xinit(x);
    unit_vtype(&x->t, 0, "v:v");
    len = 0;
    body[len++] = 0x00;
    body[len++] = 0x20;
    body[len++] = 0x00;
    for (i32 i = 0; i < 70000; i++) {
        body[len++] = 0xfd;
        body[len++] = 0x4d;
    }
    body[len++] = 0x0b;
    x->bodies[1] = body;
    x->lens[1]   = len;
    unit_xsv(a, 1, 2, 3, 4);
    o = unit_xsboth(x, a, 2, 2, 0, 70001);
    expect(unit_xslane(o.vals, 0)==1 && unit_xslane(o.vals, 3)==4);
    for (i32 p = 0; p < 2; p++) {
        x->plain = p;
        expect(unit_xok(unit_xload(x)));
        expect(unit_xcount(x->codes + 1, IR_FUEL) == 1);
    }

    // The relaxed dot_add (§11.5) exceeds 32 bytes per byte, 144 for 3,
    // and the i16x8 dot product, 96, doesn't, on operands that cost
    // nothing more, a call's 1000 results; xfinish allows the excess
    // (t->over)
    for (i32 add = 0; add < 2; add++) {
        unit_xinit(x);
        x->t.m.features |= SWASHM_F_RELAXEDSIMD;
        unit_vtype(&x->t, 0, ":v");
        len = 0;
        body[len++] = 0x00;
        body[len++] = 0x10;                 // call 4: [] -> [1000 x v128]
        body[len++] = 0x04;
        i32 n = add ? 499 : 999;
        for (i32 i = 0; i < n+add; i++) {
            body[len++] = 0xfd;
            body[len++] = add && i<n ? 0x93 : 0x92;
            body[len++] = 0x02;
        }
        body[len++] = 0x0b;
        x->bodies[1] = body;
        x->lens[1]   = len;
        for (i32 p = 0; p < 2; p++) {
            x->plain = p;
            expect(unit_xok(unit_xload(x)));
            Code *c = x->codes + 1;
            expect(unit_xcheck(c));
            expect(c->cost == (u32)(1 + n + add));
            expect(((i64)c->len*8 > 32*(i64)len + 64) == add);
            expect(unit_xcount(c, IR_I8X16SHUFFLE) == (add ? 1 : n));
            expect(unit_xcount(c, IR_I16X8NARROWI32X4S) == add*n);
            expect(unit_xcount(c, IR_I32X4SUB) == add*n);
        }
    }
}

// Superinstructions (irops_simd.inc), optimized only: a shift by a
// constant, a K op from a v128.const operand b, an A load from i32.add
// k with offset 0, which gets the offset map entry, and the extend pair;
// none when the operand isn't the last producer's temp, or with an
// offset. Plain mode emits the plain ops, with the same results and
// fuel, also when the address wraps and traps.
static void unit_xsfused()
{
    XT *x = &unit_xt;
    unit_xinit(x);
    unit_vtype(&x->t, 0, "vi:v");
    XFUNC(x, 1,
        0x00,
        0x20, 0x00, 0x41, 0x03, 0xfd, 0xab, 0x01,       // shl 3
        0xfd, 0x0c, 1,0,0,0, 2,0,0,0, 3,0,0,0, 4,0,0,0,
        0xfd, 0xae, 0x01,                               // i32x4.add
        0x20, 0x01, 0x41, 0x08, 0x6a,                   // local.get 1 + 8
        0xfd, 0x5c, 0x02, 0x00,                         // v128.load32_zero
        0xfd, 0x89, 0x01,                               // i16x8.extend_low_u
        0xfd, 0xa9, 0x01,                               // i32x4.extend_low_u
        0xfd, 0xae, 0x01,                               // i32x4.add
        0x20, 0x01, 0x41, 0x7c, 0x6a,                   // local.get 1 + -4
        0xfd, 0x00, 0x04, 0x00,                         // v128.load
        0xfd, 0xae, 0x01,                               // i32x4.add
        0x0b);
    x->plain = 0;
    expect(unit_xok(unit_xload(x)));
    Code *c  = x->codes + 1;
    Cell *ir = c->ir;
    expect(c->len==15 && c->cost==17);
    expect(unit_xcell(ir+0, IR_I32X4SHLI, 3, 0, 0, 3));
    expect(unit_xcell(ir+2, IR_I32X4ADDK, 3, 3, 0, 0));
    expect(unit_xslane((u64 *)(ir+4), 3) == 4);
    expect(unit_xsdai(ir+6, IR_V128LOAD8X4UA, 5, 2, 8));
    expect(unit_xcell(ir+8, IR_I32X4ADD, 3, 3, 5, 0));
    expect(unit_xsdai(ir+10, IR_V128LOADA, 5, 2, -4));
    expect(unit_xcell(ir+12, IR_I32X4ADD, 0, 3, 5, 0));
    expect(ir[14].op == IR_RETP);
    u8 map[] = {6, 34, 4, 18};              // the loads' cells and offsets
    expect(unit_xbytes(c->offmap, c->noffmap, map, countof(map)));
    expect(unit_xcheck(c));

    x->plain = 1;
    expect(unit_xok(unit_xload(x)));
    for (i32 op = IR_I8X16SHLI; op <= IR_I32X4MULK; op++) {
        expect(!unit_xcount(c, op));
    }
    expect(unit_xcount(c, IR_I32X4SHL) == 1);
    expect(unit_xcount(c, IR_I32X4EXTENDLOWI16X8U) == 1);
    expect(unit_xcount(c, IR_V128LOAD32ZERO) == 1);

    // (1, 2, 3, 4)<<3 + (1, 2, 3, 4), plus memory's bytes at a + 8
    // widened, plus its words at a - 4
    for (u32 a = 4; a < 112; a += 9) {
        u64 args[3];
        unit_xsv(args, 1, 2, 3, 4);
        args[2] = a | 0xffffffff00000000;   // dirty upper half
        XSRes o = unit_xsboth(x, args, 3, 2, 0, 17);
        for (i32 i = 0; i < 4; i++) {
            u32 want = 9*(u32)(i + 1) + (u8)((a+8+i)*7 + 1);
            want += (u32)(u8)((a-4+4*i)*7 + 1)         |
                    (u32)(u8)((a-4+4*i+1)*7 + 1) << 8  |
                    (u32)(u8)((a-4+4*i+2)*7 + 1) << 16 |
                    (u32)(u8)((a-4+4*i+3)*7 + 1) << 24;
            expect(unit_xslane(o.vals, i) == want);
        }
    }

    // a - 4 wraps past 2^32: a trap in both modes, not a load at 2^32-2
    u64 args[3] = {};
    args[2] = 2;
    unit_xsboth(x, args, 3, 2, SWASHM_TRAP_MEMORY, 17);

    // The extend pair alone, and after a v128.load32_zero with an
    // offset: one V128LOAD8X4U
    unit_xinit(x);
    unit_vtype(&x->t, 0, "vi:v");
    XFUNC(x, 1,
        0x00,
        0x20, 0x00,
        0xfd, 0x87, 0x01, 0xfd, 0xa7, 0x01,             // the signed pair
        0x20, 0x01, 0xfd, 0x5c, 0x02, 0x04,             // load32_zero offset=4
        0xfd, 0x89, 0x01, 0xfd, 0xa9, 0x01,             // the unsigned pair
        0xfd, 0xae, 0x01,                               // i32x4.add
        0x0b);
    x->plain = 0;
    expect(unit_xok(unit_xload(x)));
    ir = c->ir;
    expect(c->len==7 && c->cost==8);
    expect(unit_xcell(ir+0, IR_I32X4EXTENDLOWI8X16S, 3, 0, 0, 0));
    expect(unit_xsdai(ir+2, IR_V128LOAD8X4U, 5, 2, 4));
    expect(unit_xcell(ir+4, IR_I32X4ADD, 0, 3, 5, 0));
    expect(ir[6].op == IR_RETP);
    u8 map2[] = {2, 11};
    expect(unit_xbytes(c->offmap, c->noffmap, map2, countof(map2)));
    for (u32 a = 0; a < 124; a += 31) {
        u64 args[3];
        unit_xsv(args, 0x807f01ff, 2, 0x80, 0xffffffff);
        args[2] = a;
        XSRes o = unit_xsboth(x, args, 3, 2, a+8>128 ? SWASHM_TRAP_MEMORY : 0, 8);
        if (a+8 <= 128) {
            u32 want[4] = {0xffffffff, 1, 0x7f, 0xffffff80};
            for (i32 i = 0; i < 4; i++) {
                want[i] += (u8)((a+4+i)*7 + 1);
                expect(unit_xslane(o.vals, i) == want[i]);
            }
        }
    }

    // A load teed into a local doesn't join the pair, which fuses
    unit_xinit(x);
    unit_vtype(&x->t, 0, "i:v");
    XFUNC(x, 1,
        0x01, 0x01, 0x7b,                               // (local v128)
        0x20, 0x00, 0xfd, 0x5c, 0x02, 0x00,             // load32_zero
        0x22, 0x01,                                     // local.tee 1
        0xfd, 0x89, 0x01, 0xfd, 0xa9, 0x01,             // the unsigned pair
        0x0b);
    expect(unit_xok(unit_xload(x)));
    ir = c->ir;
    expect(c->len==6);
    expect(unit_xsdai(ir+0, IR_V128LOAD32ZERO, 1, 0, 0));
    expect(unit_xcell(ir+2, IR_I32X4EXTENDLOWI8X16U, 3, 1, 0, 0));
    expect(unit_xcell(ir+4, IR_RETN, 0, 3, 2, 0));
    args[0] = 40;
    XSRes o = unit_xsboth(x, args, 1, 2, 0, 5);
    expect(unit_xslane(o.vals, 3) == (u8)(43*7 + 1));

    // No fusion: an offset, the constant on the left, an aliased count
    unit_xinit(x);
    unit_vtype(&x->t, 0, "iv:v");
    XFUNC(x, 1,
        0x00,
        0x20, 0x00, 0x41, 0x08, 0x6a,                   // local.get 0 + 8
        0xfd, 0x00, 0x04, 0x04,                         // v128.load offset=4
        0xfd, 0x0c, 1,0,0,0, 1,0,0,0, 1,0,0,0, 1,0,0,0,
        0x20, 0x01, 0xfd, 0xae, 0x01,                   // local.get 1 add
        0xfd, 0xae, 0x01,                               // i32x4.add
        0x20, 0x00, 0xfd, 0xab, 0x01,                   // local.get 0 shl
        0x0b);
    x->plain = 0;
    expect(unit_xok(unit_xload(x)));
    ir = c->ir;
    expect(c->len==15 && c->cost==10);
    expect(unit_xsdai(ir+0, IR_I32ADDI, 3, 0, 8));
    expect(unit_xsdai(ir+2, IR_V128LOAD, 3, 3, 4));
    expect(ir[4].op==IR_CONSTV && ir[5].r.d==5);
    expect(unit_xcell(ir+8, IR_I32X4ADD, 5, 5, 1, 0));
    expect(unit_xcell(ir+10, IR_I32X4ADD, 3, 3, 5, 0));
    expect(unit_xcell(ir+12, IR_I32X4SHL, 0, 3, 0, 0));
    expect(ir[14].op == IR_RETP);
    expect(unit_xcheck(c));

    // A float op takes no K form (irops_simd.inc), and gets its CANON
    unit_xinit(x);
    unit_vtype(&x->t, 0, "v:v");
    XFUNC(x, 1,
        0x00,
        0x20, 0x00,
        0xfd, 0x0c, 0,0,0x80,0x3e, 0,0,0x80,0x3e, 0,0,0x80,0x3e, 0,0,0x80,0x3e,
        0xfd, 0xe6, 0x01,                               // f32x4.mul
        0x0b);
    x->t.m.flags = SWASHM_LOAD_CANONNAN;
    expect(unit_xok(unit_xload(x)));
    ir = c->ir;
    expect(c->len==9 && c->cost==3);
    expect(ir[0].op==IR_CONSTV && ir[1].r.d==4);
    expect(unit_xcell(ir+4, IR_F32X4MUL, 2, 0, 4, 0));
    expect(unit_xcell(ir+6, IR_CANONF32X4, 0, 2, 0, 0));
    expect(ir[8].op == IR_RETP);
    x->t.m.flags = 0;
}

// The relaxed sequences (§11.5): madd as MUL and ADD, nmadd as NEG, MUL
// and ADD, each through the deepest operand's home slot, with b and c
// read where they are; the dot products as a signed extmul and an
// extadd_pairwise per half, the low into the scratch slot t above the
// operands, the high into home; then the i16x8 form's shuffle of each
// i32 lane's low half (its bytes checked too), the add form's NEG of
// each, the narrowing, EXTADDPAIRWISE, and SUB from c. One unit of fuel
// each, as in plain mode; the CANON after madd's ADD alone; the return
// or a local.set retargets the last step, even onto a local the
// sequence reads after its first step; the frame covers t.
static void unit_xsrelaxed()
{
    XT *x = &unit_xt;
    enum { A = 0x7000, B, C, H, T, D };     // stand-ins for the slots
    struct {
        u8  code;                           // the u32 after 0xfd: code+256
        i32 npop;
        i32 n;
        struct { i32 op; u16 d, a, b; } step[9];
        i32 canon;
    } seqs[] = {
        {261-256, 3, 2, {{IR_F32X4MUL, D, A, B},
                         {IR_F32X4ADD, D, H, C}}, IR_CANONF32X4},
        {262-256, 3, 3, {{IR_F32X4NEG, H, A, 0},
                         {IR_F32X4MUL, H, H, B},
                         {IR_F32X4ADD, D, H, C}}, IR_CANONF32X4},
        {263-256, 3, 2, {{IR_F64X2MUL, D, A, B},
                         {IR_F64X2ADD, D, H, C}}, IR_CANONF64X2},
        {264-256, 3, 3, {{IR_F64X2NEG, H, A, 0},
                         {IR_F64X2MUL, H, H, B},
                         {IR_F64X2ADD, D, H, C}}, IR_CANONF64X2},
        {274-256, 2, 5, {{IR_I16X8EXTMULLOWI8X16S,      T, A, B},
                         {IR_I32X4EXTADDPAIRWISEI16X8S, T, T, 0},
                         {IR_I16X8EXTMULHIGHI8X16S,     H, A, B},
                         {IR_I32X4EXTADDPAIRWISEI16X8S, H, H, 0},
                         {IR_I8X16SHUFFLE,              D, T, H}}, -1},
        {275-256, 3, 9, {{IR_I16X8EXTMULLOWI8X16S,      T, A, B},
                         {IR_I32X4EXTADDPAIRWISEI16X8S, T, T, 0},
                         {IR_I16X8EXTMULHIGHI8X16S,     H, A, B},
                         {IR_I32X4EXTADDPAIRWISEI16X8S, H, H, 0},
                         {IR_I32X4NEG,                  T, T, 0},
                         {IR_I32X4NEG,                  H, H, 0},
                         {IR_I16X8NARROWI32X4S,         H, T, H},
                         {IR_I32X4EXTADDPAIRWISEI16X8S, H, H, 0},
                         {IR_I32X4SUB,                  D, C, H}}, -1},
    };
    for (i32 i = 0; i < countof(seqs); i++) {
        i32 npop = seqs[i].npop;
        i32 n    = seqs[i].n;
        for (i32 m = 0; m < 8; m++) {
            b32 plain = m & 1;
            b32 canon = m>>1 & 1;
            b32 set   = m >> 2;             // the result set into local 2
            static u8 body[16];
            i32 len = 0;
            body[len++] = 0x00;
            for (i32 k = 0; k < npop; k++) {
                body[len++] = 0x20;
                body[len++] = (u8)k;
            }
            body[len++] = 0xfd;
            body[len++] = (u8)(0x80 | seqs[i].code);
            body[len++] = 0x02;
            if (set) {
                body[len++] = 0x21;         // local.set 2 local.get 2
                body[len++] = 0x02;
                body[len++] = 0x20;
                body[len++] = 0x02;
            }
            body[len++] = 0x0b;
            unit_xinit(x);
            unit_vtype(&x->t, 0, "vvv:v");
            x->t.m.features |= SWASHM_F_RELAXEDSIMD;
            x->bodies[1] = body;
            x->lens[1]   = len;
            x->plain     = plain;
            x->t.m.flags = canon ? SWASHM_LOAD_CANONNAN : 0;
            Err e = unit_xload(x);
            expect(unit_xok(e));
            if (!unit_xok(e)) {
                continue;
            }
            Code *c  = x->codes + 1;
            Cell *ir = c->ir;
            expect(unit_xcheck(c));
            expect(c->cost == (u32)(npop + 1 + (set ? 2 : 0)));
            i32 top = 6 + 2*npop;
            i32 dot = seqs[i].code >= 274-256;
            expect(c->frameslots == (dot ? top+2 : 12));

            // Optimized, the operands are the parameters' slots; plain,
            // their home slots after the MOVEs
            i32 at  = plain ? 2*npop : 0;
            b32 cn  = canon && seqs[i].canon>=0;
            u16 h   = 6;
            u16 d   = plain ? h : set ? 4 : 0;  // retargeted: local 2, or
                                                // slot 0 to return there
            u16 map[] = {
                (u16)(plain ? 6 : 0), (u16)(plain ? 8 : 2),
                (u16)(plain ? 10 : 4), h, (u16)top,
                cn ? h : d,                     // the last step's
            };
            for (i32 k = 0; k < n; k++) {
                u16 f[3] = {seqs[i].step[k].d, seqs[i].step[k].a,
                            seqs[i].step[k].b};
                for (i32 j = 0; j < 3; j++) {
                    f[j] = f[j]>=A ? map[f[j] - A] : f[j];
                }
                if (k<n-1 && f[0]==map[D-A]) {
                    f[0] = h;               // only the last is retargeted
                }
                i32 op = seqs[i].step[k].op;
                expect(unit_xcell(ir+at, op, f[0], f[1], f[2], 0));
                if (op == IR_I8X16SHUFFLE) {
                    u8 *idx = (u8 *)(ir + at + 2);
                    for (i32 j = 0; j < 16; j++) {
                        expect(idx[j] == (j>>1)*4 + (j&1));
                    }
                    at += 2;
                }
                at += 2;
            }
            if (cn) {
                expect(unit_xcell(ir+at, seqs[i].canon, d, h, 0, 0));
                at += 2;
            }
            expect(unit_xcount(c, IR_CANONF32X4) +
                   unit_xcount(c, IR_CANONF64X2) == cn);
            for (i32 k = IR_I8X16SHLI; k <= IR_I32X4MULK; k++) {
                expect(!unit_xcount(c, k));
            }
            i32 tail = plain ? 2 + (set ? 4 : 0) : set ? 2 : 1;
            expect(c->len == at + tail);        // MOVEs, RETN or RETP
        }
    }
    x->t.m.flags = 0;
}

// The dot products' scratch slots are frame slots past the pushes: with
// the operands' top at 65,533 they fit, at 65,534 the load fails as a
// push past SWASHM_MAXFRAME would, at the instruction, live or not
// (after unreachable, where no hook runs). madd and nmadd write only
// their home slot, so they take no slot past the pushes and load at
// any top up to 65,535.
static void unit_xsrelaxedframe()
{
    XT *x = &unit_xt;
    static struct {
        u8  code;                           // after 0xfd, then 0x02
        i32 npop;
        i32 extra;                          // slots past the pushes
    } const ops[] = {
        {0x92, 2, 2},                       // i16x8 dot
        {0x93, 3, 2},                       // i32x4 dot_add
        {0x85, 3, 0},                       // f32x4.relaxed_madd
        {0x86, 3, 0},                       // f32x4.relaxed_nmadd
        {0x87, 3, 0},                       // f64x2.relaxed_madd
        {0x88, 3, 0},                       // f64x2.relaxed_nmadd
    };
    static i32 const tops[] = {65531, 65533, 65534, 65535};
    for (i32 i = 0; i < countof(ops); i++) {
        for (i32 j = 0; j < countof(tops); j++) {
            for (i32 dead = 0; dead < 2; dead++) {
                // locals pad the frame: past the parameters' 4 slots,
                // v128 locals and an i32 one where the count is odd
                i32 npop = ops[i].npop;
                i32 top  = tops[j];
                i32 pad  = top - 2*npop - 4;
                i32 nv   = pad >> 1;
                static u8 body[32];
                i32 len = 0;
                body[len++] = (u8)(1 + (pad & 1));  // local entries
                body[len++] = (u8)(0x80 | (nv & 0x7f));
                body[len++] = (u8)(0x80 | (nv>>7 & 0x7f));
                body[len++] = (u8)(nv >> 14);
                body[len++] = 0x7b;                 // v128
                if (pad & 1) {
                    body[len++] = 0x01;
                    body[len++] = 0x7f;             // i32
                }
                if (dead) {
                    body[len++] = 0x00;             // unreachable
                }
                for (i32 k = 0; k < npop; k++) {
                    body[len++] = 0x20;
                    body[len++] = (u8)(k & 1);
                }
                i32 at = len;
                body[len++] = 0xfd;
                body[len++] = ops[i].code;
                body[len++] = 0x02;
                body[len++] = 0x0b;
                unit_xinit(x);
                unit_vtype(&x->t, 0, "vv:v");
                x->t.m.features |= SWASHM_F_RELAXEDSIMD;
                x->bodies[1] = body;
                x->lens[1]   = len;
                x->plain     = 0;
                Err e = unit_xload(x);
                if (top+ops[i].extra <= SWASHM_MAXFRAME) {
                    expect(unit_xok(e));
                    expect(unit_xok(e) && (dead ||
                           x->codes[1].frameslots==top+ops[i].extra));
                } else {
                    expect(e.status == SWASHM_LIMIT);
                    expect(e.offset == at);
                    expect(streq(e.message,
                                 cstr("function frame too large")));
                }
            }
        }
    }
}

static void unit_xlatsimd()
{
    unit_xsrows();
    unit_xsformats();
    unit_xsalias();
    unit_xscanon();
    unit_xsfuel();
    unit_xsbound();
    unit_xsfused();
    unit_xsrelaxed();
    unit_xsrelaxedframe();
}
