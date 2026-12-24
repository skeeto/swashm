// unit_xlat.inc: unit tests for xlat.cpp: golden IR, §6.11's examples,
// the virtual stack, control constructs, plain mode (§9.3)
//
// Included by unit.cpp, which provides expect and has included the whole
// unity build, unit_valid.inc's module builder among it. Bodies are
// hand-encoded code section entries translated through vfunc, so the
// validator drives the hooks as a load does. Three checks apply to each:
// - golden IR, compared cell by cell where a shape is fixed (§6.11);
// - unit_xcheck, a structural check of the unlinked IR: lengths, slots
//   in the frame, branch targets at instruction starts, backward costs,
//   and an offset map entry at exactly each TRAPS or PAUSES op;
// - unit_xexec, a small interpreter over unlinked IR that charges fuel
//   as run() does (§6.6), so every body runs in both modes with results
//   and fuel compared (§6.12). It knows the ops these bodies use.
// - M14: unit_xboth also translates each body for debugging (a PROBE
//   before each live instruction): with the probes left out, its IR is
//   the plain IR op for op, and it runs to the same results and fuel.
// Owner: M2 xlat; M6 tail adds the tail calls, M7 memx the M and 64
// forms, through the hooks (unit_xmhook) until the validator has them,
// and M9 refx the reference ops likewise (unit_xref); M10 exnfront the
// exception tables, translated and verified but not run (unit_xexn).
//
// This is free and unencumbered software released into the public domain.

enum { UNIT_XSTOP = -2, UNIT_XBAD = -1 };   // unit_xexec's non-trap ends

struct XT {                     // a module of up to 5 functions, translated
    VT     t;                   // unit_vinit's module
    u8    *bodies[5];           // code entries by function index, or 0
    iz     lens[5];
    Code   codes[5];
    iz     irbytes[5];          // perm each function took
    b32    plain;
    b32    debug;               // M14: plain, with probes (unit_xdebug)
    iz     permcap;             // 0 for 4 MiB
    iz     scratchcap;          // 0 for 16 MiB
    Err    err;
};

struct XRun {                   // one unit_xexec call tree
    XT  *x;
    u64  fuel;                  // charged so far
    u64  limit;                 // a charge passing it stops
    u32  maxcharge;
    i32  depth;
    i64  steps;
    u8   mem[256];
    u64  globals[4];
    u64  stack[1<<14];
};

static XT   unit_xt;
static XRun unit_xr;

// M14: the module's debug data while x->debug, sized for every body: a
// site per byte of unit_vbody at most (a 1<<16 bound once overran here,
// under GCC's layout into the next statics)
static struct {
    ModuleDebug g;
    u32         offsets[countof(unit_vbody)];
    u32         cells[countof(unit_vbody)];
    i32         first[6];
    u32         body[6], size[6], start[6];
} unit_xdbg;

static b32 unit_xok(Err e)
{
    return e.status == SWASHM_OK;
}

static void unit_xinit(XT *x)
{
    unit_vinit(&x->t);
    for (i32 i = 0; i < 5; i++) {
        x->bodies[i] = 0;
        x->lens[i]   = 0;
    }
    x->plain      = 0;
    x->debug      = 0;
    x->permcap    = 0;
    x->scratchcap = 0;
}

// Translate every function with a body, in order, into one perm. Stops
// at the first failure, which it returns.
static Err unit_xload(XT *x)
{
    VT *t = &x->t;
    iz  pc = x->permcap ? x->permcap : 4<<20;
    iz  sc = x->scratchcap ? x->scratchcap : 16<<20;
    if (pc+64+sc > countof(unit_vmem)) {
        __builtin_trap();
    }
    t->perm    = Arena{unit_vmem, unit_vmem + pc};
    t->scratch = Arena{unit_vmem + pc + 64, unit_vmem + pc + 64 + sc};
    x->err     = Err{};
    for (i32 f = 0; f < 5; f++) {
        x->codes[f]   = Code{};
        x->irbytes[f] = 0;
    }
    ModuleDebug *g = 0;
    if (x->debug) {                 // indexed by function, imports too
        g = &unit_xdbg.g;
        *g = ModuleDebug{};
        g->offsets = unit_xdbg.offsets;
        g->cells   = unit_xdbg.cells;
        g->first   = unit_xdbg.first;
        g->body    = unit_xdbg.body + t->m.nfuncimports;
        g->size    = unit_xdbg.size + t->m.nfuncimports;
        g->start   = unit_xdbg.start + t->m.nfuncimports;
    }
    t->m.debug = g;
    for (i32 f = 0; f<5 && !x->err.status; f++) {
        if (!x->bodies[f]) {
            continue;
        }
        if (x->lens[f] > countof(unit_vbody)) {
            __builtin_trap();
        }
        xcpy(unit_vbody, x->bodies[f], x->lens[f]);
        Loader *ld = &t->ld;
        *ld = Loader{};
        ld->m         = &t->m;
        ld->perm      = &t->perm;
        ld->scratch   = &t->scratch;
        ld->base      = unit_vbody;
        ld->len       = x->lens[f];
        ld->work      = 16*x->lens[f] + (1<<20);
        ld->features  = t->m.features;
        ld->refs      = t->refs;
        ld->datacount = t->datacount;
        ld->plain     = x->plain | x->debug;
        ld->debug     = g;
        t->v          = Vstate{};
        byte  *beg = t->perm.beg;
        byte  *end = t->scratch.end;
        Reader r   = {unit_vbody, unit_vbody+x->lens[f], unit_vbody, &ld->err};
        vfunc(ld, f, &r, x->codes + f, &t->v);
        expect(t->scratch.end == end);
        x->irbytes[f] = t->perm.beg - beg;
        if (!unit_xok(ld->err)) {
            x->err = ld->err;
        }
    }
    return x->err;
}

static u32 unit_xuleb(u8 **p, u8 *end)
{
    u32 v = 0;
    for (i32 shift = 0; *p<end && shift<35; shift += 7) {
        u8 b = *(*p)++;
        v |= (u32)(b & 0x7f) << shift;
        if (!(b & 0x80)) {
            break;
        }
    }
    return v;
}

// An instruction's cells, or 0 past the end or for a bad op.
static i32 unit_xlen(Code *c, i32 i)
{
    if (i<0 || i>=c->len || c->ir[i].op>=IR_COUNT) {
        return 0;
    }
    IrInfo info = irinfo[c->ir[i].op];
    i32    n    = irformats[info.format].cells;
    if (info.format==FMT_BRTAB && i+2<c->len) {
        n = 3 + (i32)c->ir[i+2].w.lo + 1;
    }
    return i+n<=c->len ? n : 0;
}

static b32 unit_xslot(Code *c, char role, u16 slot, i32 width, i32 span)
{
    switch (role) {
    case 'v': return slot+width <= c->frameslots;
    case 's': return slot+1 <= c->frameslots;
    case 'd': return slot+span <= c->frameslots;
    case 'b': return slot < c->frameslots;
    }
    return 1;
}

// The structural check of a Code's unlinked IR (see the file comment).
static b32 unit_xcheck(Code *c)
{
    static u8 starts[1<<20];
    b32 ok = c->len>0 && c->len<=countof(starts) && c->frameslots>=c->zfrom+4;
    if (!ok) {
        return 0;
    }
    xset(starts, 0, c->len);
    u8 *map    = c->offmap;
    u8 *mapend = map + c->noffmap;
    i32 mcell  = 0;
    i32 mat    = 0;
    i32 next   = -1;                        // the next map entry's cell
    if (map < mapend) {
        mcell += (i32)unit_xuleb(&map, mapend);
        mat   += (i32)unit_xuleb(&map, mapend);
        next   = mcell;
    }
    i32 last = 0;
    for (i32 i = 0; ok && i<c->len;) {
        i32 n = unit_xlen(c, i);
        if (!n) {
            return 0;
        }
        starts[i] = 1;
        last = i;
        IrInfo info = irinfo[c->ir[i].op];
        ok &= !(info.flags & STUB);
        if (info.flags & (TRAPS|PAUSES)) {
            ok &= next == i;
            next = -1;
            if (map < mapend) {
                i32 dc = (i32)unit_xuleb(&map, mapend);
                i32 da = (i32)unit_xuleb(&map, mapend);
                ok &= dc > 0;
                mcell += dc;
                mat   += da;
                next   = mcell;
            }
        } else {
            ok &= next != i;
        }
        char const *roles = irformats[info.format].roles;
        Cell        c1    = c->ir[i+1 < c->len ? i+1 : i];
        u16         f[4]  = {c1.r.d, c1.r.a, c1.r.b, c1.r.c};
        i32         span  = 0;
        for (i32 k = 0; k < 4; k++) {
            if (roles[k] == 'n') {
                span = f[k];
            }
        }
        for (i32 k = 0; n>1 && k<4; k++) {
            ok &= unit_xslot(c, roles[k], f[k], info.width, span);
        }
        if (info.format == FMT_BRTAB) {
            for (i32 b = 3; b < n; b++) {
                ok &= c->ir[i+b].br.x + c1.r.c <= c->frameslots;
            }
        }
        if (info.format == FMT_FUEL) {
            ok &= c1.w.lo>=1 && c1.w.lo<=65535;
        }
        i += n;
    }
    ok &= next==-1 && mat>=0;
    ok &= map == mapend;
    ok &= (irinfo[c->ir[last].op].flags & TERMINATOR) != 0;
    for (i32 i = 0; ok && i<c->len; i += unit_xlen(c, i)) {
        IrInfo info = irinfo[c->ir[i].op];
        i32    b    = irformats[info.format].branch;
        if (!b) {
            continue;
        }
        i32 n = unit_xlen(c, i);
        i32 e = info.format==FMT_BRTAB ? n : b+1;
        for (; b < e; b++) {
            i32 to = i + b + c->ir[i+b].br.disp;
            ok &= to>=0 && to<c->len && starts[to];
            if (to <= i) {
                ok &= c->ir[i+b].br.cost >= 1;
            }
        }
    }
    return ok;
}

// Instructions in c with op irop.
static i32 unit_xcount(Code *c, i32 irop)
{
    i32 n = 0;
    for (i32 i = 0; i<c->len && unit_xlen(c, i); i += unit_xlen(c, i)) {
        n += c->ir[i].op == (u64)irop;
    }
    return n;
}

static b32 unit_xcharge(XRun *r, u32 cost)
{
    if (cost > r->limit - r->fuel) {
        return 0;
    }
    r->fuel += cost;
    r->maxcharge = cost>r->maxcharge ? cost : r->maxcharge;
    return 1;
}

static b32 unit_xrel(i32 rel, u64 a, u64 b, b32 wide)
{
    if (!wide) {
        a = (u32)a;
        b = (u32)b;
    }
    i64 sa = wide ? (i64)a : (i64)(i32)a;
    i64 sb = wide ? (i64)b : (i64)(i32)b;
    switch (rel) {
    case 0: return a == b;
    case 1: return a != b;
    case 2: return sa < sb;
    case 3: return a < b;
    case 4: return sa > sb;
    case 5: return a > b;
    case 6: return sa <= sb;
    case 7: return a <= b;
    case 8: return sa >= sb;
    case 9: return a >= b;
    }
    return 0;
}

// Run c with its frame at fp, the callee's cost charged first, as CALL
// does. Returns 0, a trap code, UNIT_XSTOP past the limit, or UNIT_XBAD
// for an op it doesn't know or a broken invariant.
static i32 unit_xexec(XRun *r, Code *c, u64 *fp)
{
    if (r->depth>=100 || fp+c->frameslots>r->stack+countof(r->stack)) {
        return UNIT_XBAD;
    }
    if (!unit_xcharge(r, c->cost)) {
        return UNIT_XSTOP;
    }
    for (i32 i = 0; i < c->zcount; i++) {
        fp[c->zfrom+i] = 0;
    }
    Cell *ir = c->ir;
    i32   i  = 0;
    for (;;) {
        i32 n = unit_xlen(c, i);
        if (!n || ++r->steps>(1<<24)) {
            return UNIT_XBAD;
        }
        Cell *ip  = ir + i;
        i32   op  = accops.base[ip[0].op];  // an acc variant's slot holds
        Cell  c1  = ip[1];                  //   what acc does (§6.10)
        u64   a   = fp[c1.r.a];
        u64   b   = fp[c1.r.b];
        i32   imm = c1.ri.i;
        u64   wi  = (u64)(i64)imm;
        i32   to  = -1;                     // a taken branch's cell
        if (op>=IR_I32EQ && op<=IR_I32GEU) {
            fp[c1.r.d] = unit_xrel(op-IR_I32EQ, a, b, 0);
        } else if (op>=IR_I32EQI && op<=IR_I32GEUI) {
            fp[c1.r.d] = unit_xrel(op-IR_I32EQI, a, (u32)imm, 0);
        } else if (op>=IR_I64EQ && op<=IR_I64GEU) {
            fp[c1.r.d] = unit_xrel(op-IR_I64EQ, a, b, 1);
        } else if (op>=IR_I64EQI && op<=IR_I64GEUI) {
            fp[c1.r.d] = unit_xrel(op-IR_I64EQI, a, wi, 1);
        } else if (op>=IR_BREQ && op<=IR_BRGEU) {
            to = unit_xrel(op-IR_BREQ, a, b, 0) ? 2 : -1;
        } else if (op>=IR_BREQI && op<=IR_BRGEUI) {
            to = unit_xrel(op-IR_BREQI, a, (u64)(i16)c1.r.b, 0) ? 2 : -1;
        } else if (op>=IR_BREQ64 && op<=IR_BRGEU64) {
            to = unit_xrel(op-IR_BREQ64, a, b, 1) ? 2 : -1;
        } else if (op>=IR_BREQ64I && op<=IR_BRGEU64I) {
            to = unit_xrel(op-IR_BREQ64I, a, (u64)(i16)c1.r.b, 1) ? 2 : -1;
        } else if (op>=IR_BREQIW && op<=IR_BRGEUIW) {
            to = unit_xrel(op-IR_BREQIW, a, (u32)ip[2].k, 0) ? 3 : -1;
        } else if (op>=IR_I32ADDSHLI && op<=IR_I64XORROTLI) {
            b32 wide = op >= IR_I64ADDSHLI;
            i32 m    = wide ? 63 : 31;
            i32 k    = c1.r.c & m;
            u64 v    = wide ? a : (u32)a;
            u64 sh   = 0;
            switch ((op - IR_I32ADDSHLI) % 4) {
            case 0: sh = v << k;                                    break;
            case 1: sh = wide ? (u64)((i64)v >> k)
                              : (u32)((i32)(u32)v >> k);            break;
            case 2: sh = v >> k;                                    break;
            case 3: sh = k ? v<<k | v>>((m + 1) - k) : v;           break;
            }
            u64 o = fp[c1.r.b];
            u64 rr = 0;
            switch ((op - IR_I32ADDSHLI) / 4 % 4) {
            case 0: rr = o + sh;  break;
            case 1: rr = o & sh;  break;
            case 2: rr = o | sh;  break;
            case 3: rr = o ^ sh;  break;
            }
            fp[c1.r.d] = wide ? rr : (u32)rr;
        } else if (op==IR_I32LOADA || op==IR_I32STOREA ||
                   op==IR_I32LOADX || op==IR_I32STOREX) {
            b32 x  = op==IR_I32LOADX || op==IR_I32STOREX;
            u64 ea = x ? (u64)(u32)((u32)a << (c1.r.b & 31)) + ip[2].w.lo
                       : (u32)((u32)a + (u32)imm);
            if (ea+4 > sizeof(r->mem)) return SWASHM_TRAP_MEMORY;
            u32 v = (u32)fp[c1.r.d];
            if (op==IR_I32LOADA || op==IR_I32LOADX) {
                xcpy(&v, r->mem+ea, 4);
                fp[c1.r.d] = v;
            } else {
                xcpy(r->mem+ea, &v, 4);
            }
        } else if (op==IR_BRADDNEI || op==IR_BRADDNE) {
            u32 v = (u32)((u32)a + ip[2].w.lo);
            u32 o = op==IR_BRADDNE ? (u32)b : (u32)(i16)c1.r.b;
            to = v!=o ? 3 : -1;
            fp[c1.r.d] = v;
        } else {
            switch (op) {
            case IR_COPY:    fp[c1.r.d] = a;                        break;
            case IR_MOVE:    xmov(fp+c1.r.d, fp+c1.r.a, c1.r.b*8);  break;
            case IR_CONST32: fp[c1.ri.d] = (u32)imm;                break;
            case IR_CONST64: fp[c1.r.d] = ip[2].k;                  break;
            case IR_I32EQZ:  fp[c1.r.d] = !(u32)a;                  break;
            case IR_I64EQZ:  fp[c1.r.d] = !a;                       break;
            case IR_I32ADD:  fp[c1.r.d] = (u32)(a + b);             break;
            case IR_I32SUB:  fp[c1.r.d] = (u32)(a - b);             break;
            case IR_I32MUL:  fp[c1.r.d] = (u32)(a * b);             break;
            case IR_I32AND:  fp[c1.r.d] = (u32)(a & b);             break;
            case IR_I32OR:   fp[c1.r.d] = (u32)(a | b);             break;
            case IR_I32XOR:  fp[c1.r.d] = (u32)(a ^ b);             break;
            case IR_I32SHL:  fp[c1.r.d] = (u32)a << (b & 31);       break;
            case IR_I32ADDI: fp[c1.r.d] = (u32)(a + (u32)imm);      break;
            case IR_I32MULI: fp[c1.r.d] = (u32)(a * (u32)imm);      break;
            case IR_I32ANDI: fp[c1.r.d] = (u32)(a & (u32)imm);      break;
            case IR_I32ORI:  fp[c1.r.d] = (u32)(a | (u32)imm);      break;
            case IR_I32XORI: fp[c1.r.d] = (u32)(a ^ (u32)imm);      break;
            case IR_I32SHLI: fp[c1.r.d] = (u32)a << (imm & 31);     break;
            case IR_I32WRAPI64: fp[c1.r.d] = (u32)a;                break;
            case IR_I64ADD:  fp[c1.r.d] = a + b;                    break;
            case IR_I64SUB:  fp[c1.r.d] = a - b;                    break;
            case IR_I64MUL:  fp[c1.r.d] = a * b;                    break;
            case IR_I64ADDI: fp[c1.r.d] = a + wi;                   break;
            case IR_I64MULI: fp[c1.r.d] = a * wi;                   break;
            case IR_I32DIVU:
                if (!(u32)b) return SWASHM_TRAP_DIVZERO;
                fp[c1.r.d] = (u32)a / (u32)b;
                break;
            case IR_I32DIVUI:
                if (!imm) return SWASHM_TRAP_DIVZERO;
                fp[c1.r.d] = (u32)a / (u32)imm;
                break;
            case IR_SELECT:
                fp[c1.r.d] = (u32)fp[c1.r.c] ? a : b;
                break;
            case IR_GLOBALGET:
                if ((u32)imm >= countof(r->globals)) return UNIT_XBAD;
                fp[c1.ri.d] = r->globals[imm];
                break;
            case IR_GLOBALSET:
                if ((u32)imm >= countof(r->globals)) return UNIT_XBAD;
                r->globals[imm] = fp[c1.ri.d];
                break;
            case IR_I32LOAD: {
                u64 ea = (u64)(u32)fp[c1.ri.a] + (u32)imm;
                if (ea+4 > sizeof(r->mem)) return SWASHM_TRAP_MEMORY;
                u32 v = 0;
                xcpy(&v, r->mem+ea, 4);
                fp[c1.ri.d] = v;
            } break;
            case IR_I32STORE: {
                u64 ea = (u64)(u32)fp[c1.ri.a] + (u32)imm;
                if (ea+4 > sizeof(r->mem)) return SWASHM_TRAP_MEMORY;
                u32 v = (u32)fp[c1.ri.d];
                xcpy(r->mem+ea, &v, 4);
            } break;
            case IR_I64STORE: {
                u64 ea = (u64)(u32)fp[c1.ri.a] + (u32)imm;
                if (ea+8 > sizeof(r->mem)) return SWASHM_TRAP_MEMORY;
                xcpy(r->mem+ea, fp+c1.ri.d, 8);
            } break;
            case IR_I64STORE2: {            // at ea + 8, then at ea
                u64 ea = (u64)(u32)fp[c1.ri.a] + (u32)imm;
                if (ea+16 > sizeof(r->mem)) return SWASHM_TRAP_MEMORY;
                xcpy(r->mem+ea+8, fp+c1.ri.d, 8);
                xcpy(r->mem+ea, fp+c1.ri.d, 8);
            } break;
            case IR_I64LOAD: {
                u64 ea = (u64)(u32)fp[c1.ri.a] + (u32)imm;
                if (ea+8 > sizeof(r->mem)) return SWASHM_TRAP_MEMORY;
                xcpy(fp+c1.ri.d, r->mem+ea, 8);
            } break;
            case IR_FUEL:
                if (!unit_xcharge(r, c1.w.lo)) return UNIT_XSTOP;
                break;
            case IR_TRAP:
                return (i32)c1.w.lo;
            case IR_PROBE:
                break;
            case IR_BR:
                to = 1;
                break;
            case IR_BRZ:    to = !(u32)a ? 2 : -1;  break;
            case IR_BRNZ:   to =  (u32)a ? 2 : -1;  break;
            case IR_BRZ64:  to = !a      ? 2 : -1;  break;
            case IR_BRNZ64: to =  a      ? 2 : -1;  break;
            case IR_BRCOPY:
                if (!unit_xcharge(r, ip[2].br.cost)) return UNIT_XSTOP;
                fp[c1.r.d] = a;
                i += 2 + ip[2].br.disp;
                continue;
            case IR_BRM:
                if (!unit_xcharge(r, ip[2].br.cost)) return UNIT_XSTOP;
                xmov(fp+c1.r.d, fp+c1.r.a, c1.r.b*8);
                i += 2 + ip[2].br.disp;
                continue;
            case IR_BRCM:
                if ((u32)fp[c1.r.c]) {
                    if (!unit_xcharge(r, ip[3].br.cost)) return UNIT_XSTOP;
                    xmov(fp+c1.r.d, fp+c1.r.a, c1.r.b*8);
                    i += 3 + ip[3].br.disp;
                    continue;
                }
                if (!unit_xcharge(r, ip[2].w.lo)) return UNIT_XSTOP;
                break;
            case IR_BRTABLE: {
                u32   k = ip[2].w.lo;
                u32   x = (u32)a;
                Cell *e = ip + 3 + (x<k ? x : k);
                if (!unit_xcharge(r, e->br.cost)) return UNIT_XSTOP;
                xmov(fp+e->br.x, fp+c1.r.b, c1.r.c*8);
                i = (i32)(e - ir) + e->br.disp;
            } continue;
            case IR_REFFUNC:                // a reference: function + 1
                fp[c1.ri.d] = (u64)imm + 1;
                break;
            case IR_REFASNN:
                if (!a) return SWASHM_TRAP_NULLREF;
                break;
            case IR_BRNULL:
            case IR_BRNONNULL:
                if (!fp[c1.r.c] == (op==IR_BRNULL)) {
                    if (!unit_xcharge(r, ip[3].br.cost)) return UNIT_XSTOP;
                    xmov(fp+c1.r.d, fp+c1.r.a, c1.r.b*8);
                    i += 3 + ip[3].br.disp;
                    continue;
                }
                if (!unit_xcharge(r, ip[2].w.lo)) return UNIT_XSTOP;
                break;
            case IR_CALL:
            case IR_CALLR: {                // a reference is function + 1
                i32 f = (i32)ip[2].w.lo + r->x->t.m.nfuncimports;
                if (op == IR_CALLR) {
                    if (!a) return SWASHM_TRAP_NULLFUNC;
                    f = a<=5 ? (i32)a - 1 : 5;
                }
                if (f >= 5 || !r->x->codes[f].ir) return UNIT_XBAD;
                r->depth++;
                i32 s = unit_xexec(r, r->x->codes + f, fp + c1.r.d);
                r->depth--;
                if (s) return s;
            } break;
            case IR_TCALL:                  // the frame reused (§11.1)
            case IR_TCALLR: {
                i32 f = (i32)ip[2].w.lo + r->x->t.m.nfuncimports;
                if (op == IR_TCALLR) {
                    if (!a) return SWASHM_TRAP_NULLFUNC;
                    f = a<=5 ? (i32)a - 1 : 5;
                }
                if (f >= 5 || !r->x->codes[f].ir) return UNIT_XBAD;
                Code *callee = r->x->codes + f;
                if (fp+callee->frameslots > r->stack+countof(r->stack)) {
                    return UNIT_XBAD;
                }
                if (!unit_xcharge(r, callee->cost)) return UNIT_XSTOP;
                xmov(fp, fp+c1.r.d, callee->pslots*8);
                for (i32 k = 0; k < callee->zcount; k++) {
                    fp[callee->zfrom+k] = 0;
                }
                c  = callee;
                ir = c->ir;
                i  = 0;
            } continue;
            case IR_RETP:
                return 0;
            case IR_RET1:
                fp[0] = a;
                return 0;
            case IR_RETN:
                xmov(fp, fp+c1.r.a, c1.r.b*8);
                return 0;
            default:
                return UNIT_XBAD;
            }
        }
        i32 f = irinfo[op].format;
        if (f==FMT_BRC || f==FMT_BRCI || f==FMT_BRCK || f==FMT_BRAI ||
            f==FMT_BRAS) {
            u32 cost = to>0 ? ip[to].br.cost : c1.r.c;
            if (!unit_xcharge(r, cost)) {
                return UNIT_XSTOP;
            }
        } else if (op == IR_BR) {
            if (!unit_xcharge(r, ip[1].br.cost)) {
                return UNIT_XSTOP;
            }
        }
        i = to>0 ? i + to + ip[to].br.disp : i + n;
    }
}

// Call function f of the last load with args, fuel limit limit (0 for
// none). Returns unit_xexec's result; results are at r->stack[0..).
static i32 unit_xcall(XT *x, i32 f, u64 *args, i32 nargs, u64 limit)
{
    XRun *r = &unit_xr;
    r->x         = x;
    r->fuel      = 0;
    r->limit     = limit ? limit : ~0ull;
    r->maxcharge = 0;
    r->depth     = 0;
    r->steps     = 0;
    xset(r->globals, 0, sizeof(r->globals));
    xset(r->stack, 0xa5, 64*8);         // garbage where locals would be
    for (i32 i = 0; i < nargs; i++) {
        r->stack[i] = args[i];
    }
    for (i32 i = 0; i < (i32)sizeof(r->mem); i++) {
        r->mem[i] = (u8)(i*7 + 1);
    }
    return unit_xexec(r, x->codes + f, r->stack);
}

struct XRes {                   // one run's outcome
    i32 status;
    u64 fuel;
    u64 vals[8];
    u32 maxcharge;
};

// c's ops in order, but for PROBE, into up to cap of ops: their count,
// or -1 if they overflow.
static i32 unit_xops(Code *c, u16 *ops, i32 cap)
{
    i32 n = 0;
    for (i32 i = 0, len; i < c->len; i += len) {
        len = unit_xlen(c, i);
        if (!len || n==cap) {
            return -1;
        }
        if (c->ir[i].op != IR_PROBE) {
            ops[n++] = (u16)c->ir[i].op;
        }
    }
    return n;
}

// Load x in mode plain (2: for debugging), check every Code, and run f.
static XRes unit_xrun(XT *x, b32 plain, i32 f, u64 *args, i32 nargs,
                      u64 limit)
{
    XRes res = {};
    x->plain = plain == 1;
    x->debug = plain == 2;
    Err e = unit_xload(x);
    x->debug = 0;
    expect(unit_xok(e));
    if (!unit_xok(e)) {
        fprintf(stderr, "unit_xlat: %d \"%.*s\" at %d\n", e.status,
                (int)e.message.len, (char *)e.message.data, (int)e.offset);
        res.status = UNIT_XBAD;
        return res;
    }
    for (i32 i = 0; i < 5; i++) {
        if (x->bodies[i]) {
            expect(unit_xcheck(x->codes + i));
        }
    }
    res.status    = unit_xcall(x, f, args, nargs, limit);
    res.fuel      = unit_xr.fuel;
    res.maxcharge = unit_xr.maxcharge;
    xcpy(res.vals, unit_xr.stack, sizeof(res.vals));
    return res;
}

// Run f in both modes: the same status, results and fuel (§6.12), and
// the expected ones: nwant results (status 0) or the trap, and fuel
// unless want_fuel is negative. Returns the optimized run.
static XRes unit_xboth(XT *x, i32 f, u64 *args, i32 nargs, i32 status,
                       u64 *want, i32 nwant, i64 want_fuel)
{
    static u16 ops[5][1<<16];       // the plain IR's ops, PROBE left out
    static u16 dops[1<<16];
    static i32 nops[5];
    XRes p = unit_xrun(x, 1, f, args, nargs, 0);
    for (i32 k = 0; k < 5; k++) {
        nops[k] = unit_xops(x->codes+k, ops[k], countof(ops[k]));
    }
    XRes d  = unit_xrun(x, 2, f, args, nargs, 0);
    b32  ok = d.status==p.status && d.fuel==p.fuel &&
              !__builtin_memcmp(d.vals, p.vals, sizeof(d.vals));
    for (i32 k = 0; k < 5; k++) {
        i32 n = unit_xops(x->codes+k, dops, countof(dops));
        ok &= n>=0 && n==nops[k] && !__builtin_memcmp(dops, ops[k], 2*(uz)n);
        ok &= !x->bodies[k] || unit_xcount(x->codes+k, IR_PROBE)>0;
    }
    expect(ok);
    XRes o = unit_xrun(x, 0, f, args, nargs, 0);
    ok = p.status==status && o.status==status && p.fuel==o.fuel;
    for (i32 i = 0; !status && i<nwant; i++) {
        ok &= p.vals[i]==want[i] && o.vals[i]==want[i];
    }
    ok &= want_fuel<0 || o.fuel==(u64)want_fuel;
    if (!ok) {
        fprintf(stderr, "unit_xboth: status %d/%d fuel %llu/%llu (want %lld)"
                " vals %llu/%llu\n", p.status, o.status,
                (unsigned long long)p.fuel, (unsigned long long)o.fuel,
                (long long)want_fuel, (unsigned long long)p.vals[0],
                (unsigned long long)o.vals[0]);
    }
    expect(ok);
    return o;
}

// The body of function f.
#define UNIT_XCAT(a, b)  a##b
#define UNIT_XNAME(line) UNIT_XCAT(unit_xb, line)
#define XFUNC(x, f, ...)                                                \
    static u8 UNIT_XNAME(__LINE__)[] = {__VA_ARGS__};                   \
    (x)->bodies[f] = UNIT_XNAME(__LINE__);                              \
    (x)->lens[f]   = countof(UNIT_XNAME(__LINE__))

static b32 unit_xbytes(u8 *got, iz ngot, u8 *want, iz nwant)
{
    b32 ok = ngot == nwant;
    for (iz i = 0; ok && i<nwant; i++) {
        ok = got[i] == want[i];
    }
    return ok;
}

static b32 unit_xcell(Cell *c, i32 op, u16 d, u16 a, u16 b, u16 cc)
{
    return c[0].op==(u64)op && c[1].r.d==d && c[1].r.a==a && c[1].r.b==b &&
           c[1].r.c==cc;
}

static b32 unit_xbr(Cell *br, i32 at, i32 to, u16 cost)
{
    return at + br->br.disp == to && br->br.cost == cost;
}

// Debugging: print a Code.
[[maybe_unused]] static void unit_xdump(Code *c)
{
    fprintf(stderr, "len %d cost %u frame %u\n", c->len, c->cost,
            c->frameslots);
    for (i32 i = 0; i<c->len && unit_xlen(c, i); i += unit_xlen(c, i)) {
        Cell *p = c->ir + i;
        fprintf(stderr, "%3d %-12s %u %u %u %u  [%d]", i, irnames[p[0].op],
                p[1].r.d, p[1].r.a, p[1].r.b, p[1].r.c, p[1].ri.i);
        for (i32 k = 2; k < unit_xlen(c, i); k++) {
            fprintf(stderr, " (%d x%u c%u)", i+k+p[k].br.disp, p[k].br.x,
                    p[k].br.cost);
        }
        fprintf(stderr, "\n");
    }
}

// §6.11 (a): the loop summing an array, cell by cell, then run.
static void unit_xsum()
{
    XT *x = &unit_xt;
    unit_xinit(x);
    unit_vtype(&x->t, 0, "ii:i");
    XFUNC(x, 1,
        0x01, 0x02, 0x7f,               // (local $s i32) (local $i i32)
        0x02, 0x40,                     // block
        0x20, 0x01, 0x45, 0x0d, 0x00,   //   local.get $n i32.eqz br_if 0
        0x03, 0x40,                     //   loop
        0x20, 0x00, 0x28, 0x02, 0x00,   //     local.get $p i32.load
        0x20, 0x02, 0x6a, 0x21, 0x02,   //     local.get $s i32.add local.set $s
        0x20, 0x00, 0x41, 0x04, 0x6a,   //     local.get $p i32.const 4 i32.add
        0x21, 0x00,                     //     local.set $p
        0x20, 0x03, 0x41, 0x01, 0x6a,   //     local.get $i i32.const 1 i32.add
        0x22, 0x03,                     //     local.tee $i
        0x20, 0x01, 0x47, 0x0d, 0x00,   //     local.get $n i32.ne br_if 0
        0x0b,                           //   end
        0x0b,                           // end
        0x20, 0x02,                     // local.get $s
        0x0b);
    x->plain = 0;
    expect(unit_xok(unit_xload(x)));
    Code *c  = x->codes + 1;
    Cell *ir = c->ir;
    expect(c->len==15 && c->cost==3 && c->pslots==2 && c->rslots==1);
    expect(c->zfrom==2 && c->zcount==2 && c->frameslots==6);
    expect(unit_xcell(ir+0, IR_BRZ, 0, 1, 0, 16));
    expect(unit_xbr(ir+2, 2, 13, 1));
    expect(ir[3].op==IR_I32LOAD && ir[4].ri.d==4 && ir[4].ri.a==0);
    expect(ir[4].ri.i == 0);
    expect(unit_xcell(ir+5, IR_I32ADD_AA, 2, 4, 2, 0)); // s4 from acc
    expect(ir[7].op==IR_I32ADDI && ir[8].ri.d==0 && ir[8].ri.a==0);
    expect(ir[8].ri.i == 4);
    // ++i and the ne+br_if fused into BRADDNE (§6.10)
    expect(unit_xcell(ir+9, IR_BRADDNE, 3, 3, 1, 1));
    expect(ir[11].w.lo==1 && ir[11].w.hi==0);
    expect(unit_xbr(ir+12, 12, 3, 16));
    expect(unit_xcell(ir+13, IR_RET1, 0, 2, 0, 0));
    expect(unit_xcheck(c));

    // The offset map: the two branches and the load, at their br_if,
    // br_if and i32.load (the body starts at offset 0)
    u8 *m = c->offmap;
    u8 want[] = {0, 8, 3, 6, 6, 25};
    expect(unit_xbytes(m, c->noffmap, want, countof(want)));

    // Four dispatches per iteration, 3 + 16n + 1 fuel
    for (u32 n = 0; n < 4; n++) {
        u64 args[2] = {16, n};
        unit_xboth(x, 1, args, 2, 0, 0, 0, 3 + 16*n + 1);
        XRes o = unit_xrun(x, 0, 1, args, 2, 0);
        u32 sum = 0;
        for (u32 i = 0; i < n; i++) {
            u32 v = 0;
            xcpy(&v, unit_xr.mem + 16 + 4*i, 4);
            sum += v;
        }
        expect(o.status==0 && o.vals[0]==sum);
    }
}

// §6.11 (b): br_table carrying a value, and the pending constant that
// becomes an immediate on one path and dies on the other.
static void unit_xpick()
{
    XT *x = &unit_xt;
    unit_xinit(x);
    unit_vtype(&x->t, 0, "ii:i");
    XFUNC(x, 1,
        0x00,
        0x02, 0x7f,                     // block $outer (result i32)
        0x41, 0xe4, 0x00,               //   i32.const 100
        0x02, 0x7f,                     //   block $inner (result i32)
        0x20, 0x01, 0x20, 0x00,         //     local.get $x local.get $k
        0x0e, 0x02, 0x00, 0x01, 0x00,   //     br_table $inner $outer $inner
        0x0b,                           //   end
        0x6a,                           //   i32.add
        0x0b,                           // end
        0x0b);
    x->plain = 0;
    expect(unit_xok(unit_xload(x)));
    Code *c  = x->codes + 1;
    Cell *ir = c->ir;
    expect(c->len==10 && c->cost==4 && c->frameslots==6);
    expect(unit_xcell(ir+0, IR_BRTABLE, 0, 0, 1, 1) && ir[2].w.lo==2);
    expect(unit_xbr(ir+3, 3, 6, 1) && ir[3].br.x==3);
    expect(unit_xbr(ir+4, 4, 8, 0) && ir[4].br.x==2);
    expect(unit_xbr(ir+5, 5, 6, 1) && ir[5].br.x==3);
    expect(ir[6].op==IR_I32ADDI && ir[7].ri.d==2 && ir[7].ri.a==3);
    expect(ir[7].ri.i == 100);
    expect(unit_xcell(ir+8, IR_RET1, 0, 2, 0, 0));
    expect(unit_xcheck(c));

    u64 a0[2] = {0, 5};
    u64 w0[1] = {105};
    unit_xboth(x, 1, a0, 2, 0, w0, 1, 5);
    u64 a1[2] = {1, 5};
    u64 w1[1] = {5};
    unit_xboth(x, 1, a1, 2, 0, w1, 1, 4);
    u64 a2[2] = {77, 9};
    u64 w2[1] = {109};
    unit_xboth(x, 1, a2, 2, 0, w2, 1, 5);
}

// §6.11 (c): a call, arguments to their home slots, RETP retargeting.
static void unit_xsumsq()
{
    XT *x = &unit_xt;
    unit_xinit(x);
    unit_vtype(&x->t, 0, "ii:i");
    XFUNC(x, 1,
        0x00,
        0x20, 0x00, 0x10, 0x02,         // local.get $a call $sq
        0x20, 0x01, 0x10, 0x02,         // local.get $b call $sq
        0x6a,                           // i32.add
        0x0b);
    XFUNC(x, 2,
        0x00,
        0x20, 0x00, 0x20, 0x00, 0x6c,   // local.get $v local.get $v i32.mul
        0x0b);
    x->plain = 0;
    expect(unit_xok(unit_xload(x)));

    Code *sq = x->codes + 2;
    expect(sq->len==3 && sq->cost==3 && sq->pslots==1 && sq->rslots==1);
    expect(sq->frameslots == 5);            // zfrom + 4 (§6.7)
    expect(unit_xcell(sq->ir+0, IR_I32MUL, 0, 0, 0, 0));
    expect(sq->ir[2].op == IR_RETP);
    expect(!sq->noffmap);

    Code *ss = x->codes + 1;
    Cell *ir = ss->ir;
    expect(ss->len==13 && ss->cost==5 && ss->frameslots==6);
    expect(unit_xcell(ir+0, IR_COPY, 2, 0, 0, 0));
    expect(unit_xcell(ir+2, IR_CALL, 2, 0, 0, 0) && ir[4].w.lo==1);
    expect(unit_xcell(ir+5, IR_COPY, 3, 1, 0, 0));
    expect(unit_xcell(ir+7, IR_CALL, 3, 0, 0, 0) && ir[9].w.lo==1);
    expect(unit_xcell(ir+10, IR_I32ADD, 0, 2, 3, 0));
    expect(ir[12].op == IR_RETP);
    u8 want[] = {2, 3, 5, 4};               // the calls, at their call
    expect(unit_xbytes(ss->offmap, ss->noffmap, want, 4));

    u64 args[2] = {3, 4};
    u64 w[1]    = {25};
    unit_xboth(x, 1, args, 2, 0, w, 1, 11);  // 10 dispatches, 11 fuel
}

// Aliases materialize before their local changes, at control entries,
// and never across a call's frame; constants stay pending until read.
static void unit_xalias()
{
    XT *x = &unit_xt;

    // get, get, set: the first alias goes home before the set
    unit_xinit(x);
    unit_vtype(&x->t, 0, "i:i");
    XFUNC(x, 1,
        0x00,
        0x20, 0x00, 0x20, 0x00,         // local.get 0 local.get 0
        0x41, 0x05, 0x21, 0x00,         // i32.const 5 local.set 0
        0x6a,                           // i32.add: old + old
        0x20, 0x00, 0x6a,               // local.get 0 i32.add: + 5
        0x0b);
    x->plain = 0;
    expect(unit_xok(unit_xload(x)));
    Cell *ir = x->codes[1].ir;
    expect(unit_xcell(ir+0, IR_COPY, 2, 0, 0, 0));      // the top first
    expect(unit_xcell(ir+2, IR_COPY, 1, 0, 0, 0));
    expect(ir[4].op==IR_CONST32 && ir[5].ri.d==0 && ir[5].ri.i==5);
    expect(unit_xcell(ir+6, IR_I32ADD, 1, 1, 2, 0));
    expect(unit_xcell(ir+8, IR_I32ADD_AA, 0, 1, 0, 0)); // RETP, s1 from acc
    expect(ir[10].op==IR_RETP && x->codes[1].len==11);
    u64 a[1] = {10};
    u64 w[1] = {25};
    unit_xboth(x, 1, a, 1, 0, w, 1, 7);

    // tee: the result is the local; a set through an alias of itself is
    // nothing; a block entry sends aliases home
    unit_xinit(x);
    unit_vtype(&x->t, 0, "i:i");
    XFUNC(x, 1,
        0x01, 0x01, 0x7f,               // (local i32)
        0x20, 0x00, 0x41, 0x03, 0x6c,   // local.get 0 i32.const 3 i32.mul
        0x22, 0x01,                     // local.tee 1
        0x20, 0x01, 0x21, 0x01,         // local.get 1 local.set 1: nothing
        0x20, 0x01,                     // local.get 1
        0x02, 0x7f,                     // block (result i32): aliases home
        0x41, 0x07, 0x21, 0x01,         //   i32.const 7 local.set 1
        0x20, 0x01,                     //   local.get 1
        0x0b,                           // end
        0x6a, 0x6a,                     // i32.add i32.add: 3a + 3a + 7
        0x0b);
    expect(unit_xok(unit_xload(x)));
    ir = x->codes[1].ir;
    expect(ir[0].op==IR_I32MULI && ir[1].ri.d==1 && ir[1].ri.a==0);
    expect(ir[1].ri.i == 3);                // retargeted to the local by tee
    expect(unit_xcell(ir+2, IR_COPY, 3, 1, 0, 0));      // get's alias
    expect(unit_xcell(ir+4, IR_COPY, 2, 1, 0, 0));      // tee's alias
    expect(ir[6].op==IR_CONST32 && ir[7].ri.d==1 && ir[7].ri.i==7);
    expect(unit_xcell(ir+8, IR_COPY, 4, 1, 0, 0));      // block result
    u64 a2[1] = {4};
    u64 w2[1] = {31};
    unit_xboth(x, 1, a2, 1, 0, w2, 1, 12);

    // Aliases of two locals in turn, one consumed from between the
    // others, and one of a third that a reinterpretation keeps: a set
    // sends its own local's home, the top first, and no other's
    unit_xinit(x);
    unit_vtype(&x->t, 0, "iif:i");
    XFUNC(x, 1,
        0x00,
        0x20, 0x00, 0x20, 0x01,         // local.get 0 local.get 1
        0x20, 0x00, 0x20, 0x02,         // local.get 0 local.get 2
        0xbc,                           // i32.reinterpret_f32
        0x20, 0x00, 0x20, 0x00,         // local.get 0 local.get 0
        0x20, 0x01, 0x6a,               // local.get 1 i32.add
        0x43, 0x00, 0x00, 0x80, 0x3f,   // f32.const 1
        0x21, 0x02,                     // local.set 2
        0x41, 0x05, 0x21, 0x00,         // i32.const 5 local.set 0
        0x41, 0x06, 0x21, 0x01,         // i32.const 6 local.set 1
        0x6a, 0x6a, 0x6a, 0x6a, 0x6a,   // 2a + b + a + c + (a+b)
        0x0b);
    expect(unit_xok(unit_xload(x)));
    ir = x->codes[1].ir;
    expect(unit_xcell(ir+0, IR_I32ADD, 8, 0, 1, 0));
    expect(unit_xcell(ir+2, IR_COPY, 6, 2, 0, 0));
    expect(ir[4].op==IR_CONST32 && ir[5].ri.d==2 && ir[5].ri.i==0x3f800000);
    expect(unit_xcell(ir+6, IR_COPY, 7, 0, 0, 0));
    expect(unit_xcell(ir+8, IR_COPY, 5, 0, 0, 0));
    expect(unit_xcell(ir+10, IR_COPY, 3, 0, 0, 0));
    expect(ir[12].op==IR_CONST32 && ir[13].ri.d==0 && ir[13].ri.i==5);
    expect(unit_xcell(ir+14, IR_COPY, 4, 1, 0, 0));
    expect(ir[16].op==IR_CONST32 && ir[17].ri.d==1 && ir[17].ri.i==6);
    u64 a5[3] = {10, 200, 3000};
    u64 w5[1] = {4*10 + 2*200 + 3000};
    unit_xboth(x, 1, a5, 3, 0, w5, 1, 20);

    // Aliases that i32.wrap_i64 and i64.extend_i32_u take, whether these
    // emit an op or leave them as they are: sets of their locals after
    unit_xinit(x);
    unit_vtype(&x->t, 0, "Ii:i");
    XFUNC(x, 1,
        0x00,
        0x20, 0x01, 0xad,               // local.get 1 i64.extend_i32_u
        0x20, 0x00, 0xa7,               // local.get 0 i32.wrap_i64
        0x20, 0x00, 0xa7,               // local.get 0 i32.wrap_i64
        0x42, 0x05, 0x21, 0x00,         // i64.const 5 local.set 0
        0x41, 0x09, 0x21, 0x01,         // i32.const 9 local.set 1
        0x6a,                           // i32.add: 2a
        0x20, 0x00, 0xa7, 0x6a,         // + 5
        0x20, 0x01, 0x6a,               // + 9
        0xad, 0x7c, 0xa7,               // + b, as an i64
        0x0b);
    expect(unit_xok(unit_xload(x)));
    u64 a6[2] = {0x0000000300000007ull, 100};
    u64 w6[1] = {2*7 + 5 + 9 + 100};
    unit_xboth(x, 1, a6, 2, 0, w6, 1, 19);

    // A pending constant crosses a block and a call, then is an imm
    unit_xinit(x);
    unit_vtype(&x->t, 0, "i:i");
    XFUNC(x, 1,
        0x00,
        0x41, 0x2a,                     // i32.const 42: pending
        0x02, 0x40, 0x0b,               // block end
        0x20, 0x00, 0x10, 0x02,         // local.get 0 call $double
        0x6a,                           // i32.add: imm 42 after the swap
        0x0b);
    XFUNC(x, 2, 0x00, 0x20, 0x00, 0x20, 0x00, 0x6a, 0x0b);
    expect(unit_xok(unit_xload(x)));
    ir = x->codes[1].ir;
    expect(unit_xcell(ir+0, IR_COPY, 2, 0, 0, 0));
    expect(ir[2].op==IR_CALL && ir[3].r.d==2);
    expect(ir[5].op==IR_I32ADDI && ir[6].ri.d==0 && ir[6].ri.a==2);
    expect(ir[6].ri.i==42 && ir[7].op==IR_RETP);
    u64 a3[1] = {8};
    u64 w3[1] = {58};
    unit_xboth(x, 1, a3, 1, 0, w3, 1, 4+3);

    // A non-commutative op with the constant on the left materializes
    // it; sub becomes ADDI with the negated constant; i64 imm only when
    // it sign-extends; compares mirror
    unit_xinit(x);
    unit_vtype(&x->t, 0, "iI:i");
    XFUNC(x, 1,
        0x00,
        0x41, 0x0a, 0x20, 0x00, 0x6b,   // i32.const 10 local.get 0 i32.sub
        0x20, 0x00, 0x41, 0x03, 0x6b,   // local.get 0 i32.const 3 i32.sub
        0x6a,                           // i32.add: 10 - a + a - 3 = 7
        0x20, 0x01,                     // local.get 1
        0x42, 0x80, 0x80, 0x80, 0x80, 0x10, // i64.const 1<<32
        0x7c, 0xa7,                     // i64.add i32.wrap_i64
        0x6a,                           // i32.add
        0x41, 0x05, 0x20, 0x00, 0x48,   // i32.const 5 local.get 0 i32.lt_s
        0x6a,                           // i32.add: 5 < a is a > 5
        0x0b);
    expect(unit_xok(unit_xload(x)));
    Code *c = x->codes + 1;
    ir = c->ir;
    expect(ir[0].op==IR_CONST32 && ir[1].ri.d==2 && ir[1].ri.i==10);
    expect(unit_xcell(ir+2, IR_I32SUB, 2, 2, 0, 0));
    expect(ir[4].op==IR_I32ADDI && ir[5].ri.d==3 && ir[5].ri.i==-3);
    expect(unit_xcount(c, IR_I64ADD)==1 && unit_xcount(c, IR_CONST64)==1);
    expect(unit_xcount(c, IR_I32GTSI) == 1);
    u64 a4[2] = {9, 0x0000000500000001ull};
    u64 w4[1] = {7 + 1 + 1};
    unit_xboth(x, 1, a4, 2, 0, w4, 1, 16);
}

// Control constructs: if/else with values, if without else, br and
// br_if carrying values (BRM, BRCM), multi-value blocks, nested loops,
// return from inside, br_if to the function's frame, unreachable.
static void unit_xcontrol()
{
    XT *x = &unit_xt;

    // max(a, b) through if/else (result i32)
    unit_xinit(x);
    unit_vtype(&x->t, 0, "ii:i");
    XFUNC(x, 1,
        0x00,
        0x20, 0x00, 0x20, 0x01, 0x4a,   // local.get 0 local.get 1 i32.gt_s
        0x04, 0x7f,                     // if (result i32)
        0x20, 0x00,                     //   local.get 0
        0x05,                           // else
        0x20, 0x01,                     //   local.get 1
        0x0b,                           // end
        0x0b);
    x->plain = 0;
    expect(unit_xok(unit_xload(x)));
    Cell *ir = x->codes[1].ir;
    expect(unit_xcell(ir+0, IR_BRLES, 0, 0, 1, 1));    // inverted, fused
    u64 a[2] = {3, 9};
    u64 w[1] = {9};
    unit_xboth(x, 1, a, 2, 0, w, 1, 4+1);
    u64 a1[2] = {12, 9};
    u64 w1[1] = {12};
    unit_xboth(x, 1, a1, 2, 0, w1, 1, 4+1);
    u64 a2[2] = {(u32)-5, 2};
    u64 w2[1] = {2};
    unit_xboth(x, 1, a2, 2, 0, w2, 1, 4+1);

    // if without else on an alias condition; br out of a block with a
    // value (BRM); br_if with a value (BRCM)
    unit_xinit(x);
    unit_vtype(&x->t, 0, "ii:i");
    XFUNC(x, 1,
        0x01, 0x01, 0x7f,               // (local $r i32)
        0x20, 0x00,                     // local.get 0
        0x04, 0x40,                     // if
        0x41, 0xe4, 0x00, 0x21, 0x02,   //   i32.const 100 local.set 2
        0x0b,                           // end
        0x02, 0x7f,                     // block (result i32)
        0x20, 0x01,                     //   local.get 1
        0x20, 0x01, 0x45,               //   local.get 1 i32.eqz
        0x0d, 0x00,                     //   br_if 0: carries b's alias
        0x41, 0x07, 0x6c,               //   i32.const 7 i32.mul
        0x0c, 0x00,                     //   br 0
        0x0b,                           // end
        0x20, 0x02, 0x6a,               // local.get 2 i32.add
        0x0b);
    expect(unit_xok(unit_xload(x)));
    Code *c = x->codes + 1;
    expect(c->ir[0].op==IR_BRZ && c->ir[1].r.a==0);   // the local, as is
    expect(unit_xcount(c, IR_BRCM) == 1);
    u64 b0[2] = {0, 0};
    u64 v0[1] = {0};
    unit_xboth(x, 1, b0, 2, 0, v0, 1, 2 + 4 + 2);       // if, br_if taken
    u64 b1[2] = {1, 0};
    u64 v1[1] = {100};
    unit_xboth(x, 1, b1, 2, 0, v1, 1, 2 + 6 + 2);
    u64 b2[2] = {1, 6};
    u64 v2[1] = {142};
    unit_xboth(x, 1, b2, 2, 0, v2, 1, 2 + 6 + 3 + 2);

    // Multi-value: a block of type 4 (ii:ii) swaps its params through
    // locals and leaves by br, both values materialized; the function
    // returns two values with RETN
    unit_xinit(x);
    unit_vtype(&x->t, 0, "ii:ii");
    XFUNC(x, 1,
        0x01, 0x01, 0x7f,               // (local $t i32)
        0x20, 0x00, 0x20, 0x01,         // local.get 0 local.get 1
        0x02, 0x04,                     // block (type 4)
        0x21, 0x02, 0x21, 0x01,         //   local.set $t local.set 1
        0x20, 0x02, 0x20, 0x01,         //   local.get $t local.get 1
        0x0c, 0x00,                     //   br 0: b, a
        0x0b,
        0x0b);
    expect(unit_xok(unit_xload(x)));
    u64 m0[2] = {3, 4};
    u64 mw[2] = {4, 3};
    unit_xboth(x, 1, m0, 2, 0, mw, 2, 7);
    expect(unit_xcount(x->codes + 1, IR_RETN) == 1);

    // Nested loops: for i < a { for j < b { n++ } }, a return inside
    // when n reaches 1000
    unit_xinit(x);
    unit_vtype(&x->t, 0, "ii:i");
    XFUNC(x, 1,
        0x01, 0x03, 0x7f,               // (local $i $j $n i32)
        0x02, 0x40,                     // block
        0x20, 0x00, 0x45, 0x0d, 0x00,   //   a == 0: out
        0x03, 0x40,                     //   loop $outer
        0x41, 0x00, 0x21, 0x03,         //     j = 0
        0x02, 0x40,                     //     block
        0x20, 0x01, 0x45, 0x0d, 0x00,   //       b == 0: out
        0x03, 0x40,                     //       loop $inner
        0x20, 0x04, 0x41, 0x01, 0x6a,   //         n + 1
        0x22, 0x04,                     //         tee n
        0x41, 0xe8, 0x07, 0x46,         //         == 1000
        0x04, 0x40,                     //         if
        0x20, 0x04, 0x0f,               //           return n
        0x0b,
        0x20, 0x03, 0x41, 0x01, 0x6a,   //         j + 1
        0x22, 0x03, 0x20, 0x01, 0x49,   //         tee j, < b (unsigned)
        0x0d, 0x00,                     //         br_if $inner
        0x0b,
        0x0b,
        0x20, 0x02, 0x41, 0x01, 0x6a,   //     i + 1
        0x22, 0x02, 0x20, 0x00, 0x47,   //     tee i, != a
        0x0d, 0x00,                     //     br_if $outer
        0x0b,
        0x0b,
        0x20, 0x04,                     // n
        0x0b);
    expect(unit_xok(unit_xload(x)));
    for (u32 i = 0; i < 4; i++) {
        for (u32 j = 0; j < 4; j++) {
            u64 args[2] = {i, j};
            u64 want[1] = {i*j};
            // entry 3; per outer iteration 2 + 3 + 7, per inner one
            // 7 + 7; then the final local.get
            i64 fuel = 3;
            if (i) {
                fuel += (i64)i*(2 + 3 + 7) + (i64)i*j*14;
            }
            fuel += 1;
            unit_xboth(x, 1, args, 2, 0, want, 1, fuel);
        }
    }
    u64 big[2]  = {100, 100};
    u64 bigw[1] = {1000};
    unit_xboth(x, 1, big, 2, 0, bigw, 1, -1);

    // br_if and br_table to the function's frame, with a value; and
    // unreachable after both
    unit_xinit(x);
    unit_vtype(&x->t, 0, "ii:i");
    XFUNC(x, 1,
        0x00,
        0x41, 0x0b,                     // i32.const 11
        0x20, 0x00, 0x0d, 0x00,         // local.get 0 br_if 0
        0x1a,                           // drop
        0x41, 0x16,                     // i32.const 22
        0x20, 0x01,                     // local.get 1
        0x0e, 0x01, 0x01, 0x00,         // br_table 1 0: depth 1 is unknown
        0x0b);
    // depth 1 is past the function frame: the validator rejects it
    x->plain = 0;
    Err e = unit_xload(x);
    expect(e.status == SWASHM_INVALID);
    unit_xinit(x);
    unit_vtype(&x->t, 0, "ii:i");
    XFUNC(x, 1,
        0x00,
        0x41, 0x0b,                     // i32.const 11
        0x20, 0x00, 0x0d, 0x00,         // local.get 0 br_if 0
        0x1a,                           // drop
        0x41, 0x16,                     // i32.const 22
        0x20, 0x01,                     // local.get 1
        0x0e, 0x00, 0x00,               // br_table 0
        0x00,                           // unreachable (dead)
        0x0b);
    expect(unit_xok(unit_xload(x)));
    u64 f0[2] = {1, 0};
    u64 fw0[1] = {11};
    unit_xboth(x, 1, f0, 2, 0, fw0, 1, 3);
    u64 f1[2] = {0, 0};
    u64 fw1[1] = {22};
    unit_xboth(x, 1, f1, 2, 0, fw1, 1, 3 + 4);

    // unreachable traps; the code after it is dead and emits nothing
    unit_xinit(x);
    unit_vtype(&x->t, 0, "i:i");
    XFUNC(x, 1,
        0x00,
        0x20, 0x00,                     // local.get 0
        0x04, 0x7f,                     // if (result i32)
        0x00,                           //   unreachable
        0x41, 0x01, 0x6a,               //   dead: i32.const 1 i32.add
        0x02, 0x40, 0x0b,               //   dead: block end
        0x05,                           // else
        0x41, 0x02,                     //   i32.const 2
        0x0b,
        0x0b);
    expect(unit_xok(unit_xload(x)));
    c = x->codes + 1;
    expect(unit_xcount(c, IR_TRAP)==1 && unit_xcount(c, IR_I32ADDI)==0);
    expect(unit_xcount(c, IR_I32ADD) == 0);
    u64 u0[1] = {1};
    unit_xboth(x, 1, u0, 1, SWASHM_TRAP_UNREACHABLE, 0, 0, 2 + 1);
    u64 u1[1] = {0};
    u64 uw[1] = {2};
    unit_xboth(x, 1, u1, 1, 0, uw, 1, 2 + 1);
}

// br_table with no values, to a loop (backward, its chain's cost), and
// with many entries.
static void unit_xbrtable()
{
    XT *x = &unit_xt;
    unit_xinit(x);
    unit_vtype(&x->t, 0, "i:i");
    // count down a to 0 through br_table: 0 exits, else loop
    XFUNC(x, 1,
        0x01, 0x01, 0x7f,               // (local $n i32)
        0x02, 0x40,                     // block $out
        0x03, 0x40,                     //   loop $top
        0x20, 0x01, 0x41, 0x01, 0x6a,   //     n + 1
        0x21, 0x01,                     //     set n
        0x20, 0x00, 0x41, 0x01, 0x6b,   //     a - 1
        0x22, 0x00,                     //     tee a
        0x0e, 0x01, 0x01, 0x00,         //     br_table $out $top
        0x0b,
        0x0b,
        0x20, 0x01,
        0x0b);
    x->plain = 0;
    expect(unit_xok(unit_xload(x)));
    for (u32 a = 1; a < 5; a++) {
        u64 args[1] = {a};
        u64 want[1] = {a};
        unit_xboth(x, 1, args, 1, 0, want, 1, 9*(i64)a + 1);
    }

    // 300 entries: entry k returns k, the default 999
    static u8 body[4096];
    iz n = 0;
    body[n++] = 0x00;
    for (i32 i = 0; i < 301; i++) {
        body[n++] = 0x02;
        body[n++] = 0x40;
    }
    body[n++] = 0x20;
    body[n++] = 0x00;
    body[n++] = 0x0e;
    body[n++] = 0xac;                       // 300 targets
    body[n++] = 0x02;
    for (i32 i = 0; i < 300; i++) {
        body[n++] = (u8)(0x80 | (i & 0x7f));
        body[n++] = (u8)(i >> 7);
    }
    body[n++] = 0xac;                       // default: depth 300
    body[n++] = 0x02;
    for (i32 i = 0; i < 301; i++) {
        body[n++] = 0x0b;                   // end of block depth i
        if (i < 300) {
            body[n++] = 0x41;               // i32.const i
            body[n++] = (u8)(0x80 | (i & 0x7f));
            body[n++] = (u8)(i >> 7);
            body[n++] = 0x0f;               // return
        } else {
            body[n++] = 0x41;
            body[n++] = 0xe7;               // 999
            body[n++] = 0x07;
        }
    }
    body[n++] = 0x0b;
    if (n > countof(body)) {
        __builtin_trap();
    }
    unit_xinit(x);
    unit_vtype(&x->t, 0, "i:i");
    x->bodies[1] = body;
    x->lens[1]   = n;
    u32 ks[] = {0, 1, 37, 128, 255, 299, 300, 301, 0xffffffff};
    for (i32 i = 0; i < countof(ks); i++) {
        u32 k       = ks[i];
        u64 args[1] = {k};
        u64 want[1] = {k<300 ? k : 999};
        unit_xboth(x, 1, args, 1, 0, want, 1, k<300 ? 2+2 : 2+1);
    }
}

// Deep nesting within 96 B per body byte + 4 MiB, the scratch bound
// before M16 and still a 2.0 body's (§5.5: at most 80 B per byte):
// blocks, loops and ifs, a br out of all of them from the innermost.
static void unit_xdeep()
{
    XT *x = &unit_xt;
    static u8 body[200000];
    i32 depth = 30000;
    iz n = 0;
    body[n++] = 0x00;
    for (i32 i = 0; i < depth; i++) {
        switch (i % 3) {
        case 0: body[n++] = 0x02; body[n++] = 0x40; break;
        case 1: body[n++] = 0x03; body[n++] = 0x40; break;
        case 2:
            body[n++] = 0x20; body[n++] = 0x00;     // local.get 0
            body[n++] = 0x04; body[n++] = 0x40;     // if
            break;
        }
    }
    body[n++] = 0x0c;                               // br to the outermost
    body[n++] = (u8)(0x80 | ((depth-1) & 0x7f));
    body[n++] = (u8)(0x80 | (((depth-1) >> 7) & 0x7f));
    body[n++] = (u8)((depth-1) >> 14);
    for (i32 i = 0; i < depth; i++) {
        body[n++] = 0x0b;
    }
    body[n++] = 0x41;                               // i32.const 5
    body[n++] = 0x05;
    body[n++] = 0x0b;
    if (n > countof(body)) {
        __builtin_trap();
    }
    unit_xinit(x);
    unit_vtype(&x->t, 0, "i:i");
    x->bodies[1]  = body;
    x->lens[1]    = n;
    x->scratchcap = 96*n + (4<<20);
    u64 a1[1] = {1};
    u64 w1[1] = {5};
    // every if passes: depth/3 * (get + if), the br, the const
    unit_xboth(x, 1, a1, 1, 0, w1, 1, 2*(depth/3) + 1 + 1);
    u64 a0[1] = {0};
    // the first if fails: two instructions, then the const
    unit_xboth(x, 1, a0, 1, 0, w1, 1, 2 + 1);
}

// Plain mode: no aliases, pending constants, retargeting, fusion or
// imm forms, cell by cell; and NaN canonicalization after float ops.
static void unit_xplain()
{
    XT *x = &unit_xt;
    unit_xinit(x);
    unit_vtype(&x->t, 0, "i:i");
    XFUNC(x, 1,
        0x00,
        0x20, 0x00, 0x41, 0x03, 0x6a,   // local.get 0 i32.const 3 i32.add
        0x22, 0x00,                     // local.tee 0
        0x41, 0x09, 0x48,               // i32.const 9 i32.lt_s
        0x0d, 0x00,                     // br_if 0: no value for the result
        0x0b);
    // br_if 0 to the function needs an i32 result: invalid
    x->plain = 1;
    expect(unit_xload(x).status == SWASHM_INVALID);

    unit_xinit(x);
    unit_vtype(&x->t, 0, "i:i");
    XFUNC(x, 1,
        0x00,
        0x02, 0x40,                     // block
        0x20, 0x00, 0x41, 0x03, 0x6a,   //   local.get 0 i32.const 3 i32.add
        0x22, 0x00,                     //   local.tee 0
        0x41, 0x09, 0x48,               //   i32.const 9 i32.lt_s
        0x0d, 0x00,                     //   br_if 0
        0x0b,
        0x20, 0x00,                     // local.get 0
        0x0b);
    x->plain = 1;
    expect(unit_xok(unit_xload(x)));
    Cell *ir = x->codes[1].ir;
    expect(unit_xcell(ir+0, IR_COPY, 1, 0, 0, 0));
    expect(ir[2].op==IR_CONST32 && ir[3].ri.d==2 && ir[3].ri.i==3);
    expect(unit_xcell(ir+4, IR_I32ADD, 1, 1, 2, 0));
    expect(unit_xcell(ir+6, IR_COPY, 0, 1, 0, 0));     // tee: stays in s1
    expect(ir[8].op==IR_CONST32 && ir[9].ri.d==2 && ir[9].ri.i==9);
    expect(unit_xcell(ir+10, IR_I32LTS, 1, 1, 2, 0));
    expect(unit_xcell(ir+12, IR_BRNZ, 0, 1, 0, 1));
    expect(unit_xbr(ir+14, 14, 15, 1));
    expect(unit_xcell(ir+15, IR_COPY, 1, 0, 0, 0));
    expect(unit_xcell(ir+17, IR_RET1, 0, 1, 0, 0));
    u64 a[1] = {2};
    u64 w[1] = {5};
    unit_xboth(x, 1, a, 1, 0, w, 1, 8);
    u64 a1[1] = {20};
    u64 w1[1] = {23};
    unit_xboth(x, 1, a1, 1, 0, w1, 1, 8);

    // CANONNAN: each listed float op is followed by its CANON; a float
    // constant operand is a DAK immediate in optimized mode
    unit_xinit(x);
    unit_vtype(&x->t, 0, "f:f");
    XFUNC(x, 1,
        0x00,
        0x20, 0x00,                             // local.get 0
        0x43, 0x00, 0x00, 0x80, 0x3f,           // f32.const 1
        0x92,                                   // f32.add
        0x8c,                                   // f32.neg: no CANON
        0x0b);
    x->t.m.flags |= SWASHM_LOAD_CANONNAN;
    x->plain = 0;
    expect(unit_xok(unit_xload(x)));
    Code *c = x->codes + 1;
    ir = c->ir;
    expect(ir[0].op==IR_F32ADDK && ir[1].r.d==1 && ir[1].r.a==0);
    expect(ir[2].k == 0x3f800000);
    expect(unit_xcell(ir+3, IR_CANONF32, 1, 1, 0, 0));
    expect(unit_xcell(ir+5, IR_F32NEG, 0, 1, 0, 0));
    expect(ir[7].op==IR_RETP && c->len==8);
    expect(unit_xcheck(c));
    x->plain = 1;
    expect(unit_xok(unit_xload(x)));
    expect(unit_xcount(c, IR_CANONF32)==1 && unit_xcount(c, IR_F32ADD)==1);
    x->t.m.flags = 0;
    expect(unit_xok(unit_xload(x)));
    expect(unit_xcount(c, IR_CANONF32) == 0);
}

// M14: a debug translation puts a PROBE before each live instruction,
// its w.lo the site and w.hi the operand stack's top there, and records
// each site's offset and cell, and the body's first instruction. Dead
// code takes no site.
static void unit_xprobe()
{
    XT *x = &unit_xt;
    unit_xinit(x);
    unit_vtype(&x->t, 0, "i:i");
    XFUNC(x, 1,
        0x00,
        0x02, 0x40,                     // block
        0x20, 0x00, 0x41, 0x03, 0x6a,   //   local.get 0 i32.const 3 i32.add
        0x22, 0x00,                     //   local.tee 0
        0x41, 0x09, 0x48,               //   i32.const 9 i32.lt_s
        0x0d, 0x00,                     //   br_if 0
        0x0b,
        0x20, 0x00,                     // local.get 0
        0x0b);
    x->debug = 1;
    expect(unit_xok(unit_xload(x)));
    x->debug = 0;
    static u32 const at[]  = {1, 3, 5, 7, 8, 10, 12, 13, 15, 16, 18};
    static u32 const top[] = {1, 1, 2, 3, 2,  2,  3,  2,  1,  1,  2};
    Code *c = x->codes + 1;
    expect(unit_xdbg.g.nprobes == countof(at));
    expect(unit_xdbg.start[1] == 1);
    expect(c->ir[0].op == IR_PROBE);
    expect(unit_xcount(c, IR_PROBE) == countof(at));
    expect(unit_xcheck(c));
    for (i32 k = 0; k<countof(at) && k<unit_xdbg.g.nprobes; k++) {
        Cell *ip = c->ir + unit_xdbg.cells[k];
        expect(unit_xdbg.offsets[k] == at[k]);
        expect(unit_xdbg.cells[k]<(u32)c->len && ip->op==IR_PROBE);
        expect(ip[1].w.lo==(u32)k && ip[1].w.hi==top[k]);
    }
    u64 a[1] = {2};
    u64 w[1] = {5};
    unit_xboth(x, 1, a, 1, 0, w, 1, 8);

    // After unreachable, nothing: the function's end is dead too
    unit_xinit(x);
    XFUNC(x, 1,
        0x00,
        0x00,                           // unreachable
        0x41, 0x01, 0x1a,               // i32.const 1 drop
        0x0b);
    x->debug = 1;
    expect(unit_xok(unit_xload(x)));
    x->debug = 0;
    expect(unit_xdbg.g.nprobes==1 && unit_xdbg.offsets[0]==1);
    expect(unit_xcount(x->codes+1, IR_PROBE) == 1);
}

// A zero set to a declared local before anything is emitted at the top
// level emits nothing: entry zeroed it (§6.4 rule 7). Parameters, -0.0,
// a set after a write, a block or an if, and a set in a loop that starts
// at cell zero keep their CONST; plain mode keeps every one. Each body
// runs in both modes for identical results and fuel.
static void unit_xentryzero()
{
    XT *x = &unit_xt;
    unit_xinit(x);
    unit_vtype(&x->t, 0, "i:i");
    XFUNC(x, 1,
        0x03, 0x01, 0x7f, 0x01, 0x7e, 0x01, 0x7c,   // (local i32 i64 f64)
        0x41, 0x00, 0x21, 0x01,             // i32.const 0 local.set 1
        0x42, 0x00, 0x21, 0x02,             // i64.const 0 local.set 2
        0x41, 0x00, 0x21, 0x01,             // i32.const 0 local.set 1
        0x44, 0,0,0,0,0,0,0,0x80, 0x21, 0x03,   // f64.const -0 local.set 3
        0x20, 0x01,                         // local.get 1
        0x0b);
    x->plain = 0;
    expect(unit_xok(unit_xload(x)));
    Code *c  = x->codes + 1;
    Cell *ir = c->ir;
    expect(ir[0].op==IR_CONST64 && ir[1].r.d==3);
    expect(ir[2].k == 0x8000000000000000);
    expect(unit_xcell(ir+3, IR_RET1, 0, 1, 0, 0) && c->len==5);
    x->plain = 1;
    expect(unit_xok(unit_xload(x)));
    expect(unit_xcount(c, IR_CONST32)==3 && unit_xcount(c, IR_CONST64)==1);
    u64 a[1] = {7};
    u64 w[1] = {0};
    u64 one[1] = {1};
    unit_xboth(x, 1, a, 1, 0, w, 1, -1);

    // A parameter is live on entry
    unit_xinit(x);
    unit_vtype(&x->t, 0, "i:i");
    XFUNC(x, 1,
        0x00,
        0x41, 0x00, 0x21, 0x00,             // i32.const 0 local.set 0
        0x20, 0x00,                         // local.get 0
        0x0b);
    x->plain = 0;
    expect(unit_xok(unit_xload(x)));
    ir = c->ir;
    expect(ir[0].op==IR_CONST32 && ir[1].ri.d==0 && ir[1].ri.i==0);
    unit_xboth(x, 1, a, 1, 0, w, 1, -1);

    // A loop at cell zero: each iteration needs its zero
    unit_xinit(x);
    unit_vtype(&x->t, 0, "i:i");
    XFUNC(x, 1,
        0x01, 0x03, 0x7f,                   // (local i32 i32 i32)
        0x03, 0x40,                         // loop
        0x41, 0x00, 0x21, 0x01,             //   i32.const 0 local.set 1
        0x20, 0x01, 0x41, 0x07, 0x6a,       //   local.get 1 i32.const 7
        0x21, 0x01,                         //   i32.add local.set 1
        0x20, 0x03, 0x20, 0x01, 0x6a,       //   local.get 3 local.get 1
        0x21, 0x03,                         //   i32.add local.set 3
        0x20, 0x02, 0x41, 0x01, 0x6a,       //   local.get 2 i32.const 1
        0x22, 0x02,                         //   i32.add local.tee 2
        0x41, 0x03, 0x49, 0x0d, 0x00,       //   i32.const 3 i32.lt_u br_if 0
        0x0b,                               // end
        0x20, 0x03,                         // local.get 3
        0x0b);
    x->plain = 0;
    expect(unit_xok(unit_xload(x)));
    ir = c->ir;
    expect(ir[0].op==IR_CONST32 && ir[1].ri.d==1 && ir[1].ri.i==0);
    u64 w21[1] = {21};
    unit_xboth(x, 1, a, 1, 0, w21, 1, -1);

    // A tee's result is used: still nothing emitted for the zero
    unit_xinit(x);
    unit_vtype(&x->t, 0, "i:i");
    XFUNC(x, 1,
        0x01, 0x01, 0x7f,                   // (local i32)
        0x41, 0x00, 0x22, 0x01,             // i32.const 0 local.tee 1
        0x41, 0x01, 0x6a,                   // i32.const 1 i32.add
        0x20, 0x01, 0x6a,                   // local.get 1 i32.add
        0x0b);
    x->plain = 0;
    expect(unit_xok(unit_xload(x)));
    expect(!unit_xcount(c, IR_CONST32));
    unit_xboth(x, 1, a, 1, 0, one, 1, -1);

    // A nonzero, then a zero: both emitted
    unit_xinit(x);
    unit_vtype(&x->t, 0, "i:i");
    XFUNC(x, 1,
        0x01, 0x01, 0x7f,                   // (local i32)
        0x41, 0x05, 0x21, 0x01,             // i32.const 5 local.set 1
        0x41, 0x00, 0x21, 0x01,             // i32.const 0 local.set 1
        0x20, 0x01,                         // local.get 1
        0x0b);
    x->plain = 0;
    expect(unit_xok(unit_xload(x)));
    expect(unit_xcount(c, IR_CONST32) == 2);
    unit_xboth(x, 1, a, 1, 0, w, 1, -1);

    // A block, or an if, that writes the local first
    unit_xinit(x);
    unit_vtype(&x->t, 0, "i:i");
    XFUNC(x, 1,
        0x01, 0x01, 0x7f,                   // (local i32)
        0x02, 0x40,                         // block
        0x41, 0x03, 0x21, 0x01,             //   i32.const 3 local.set 1
        0x0b,                               // end
        0x41, 0x00, 0x21, 0x01,             // i32.const 0 local.set 1
        0x20, 0x01,                         // local.get 1
        0x0b);
    x->plain = 0;
    expect(unit_xok(unit_xload(x)));
    expect(unit_xcount(c, IR_CONST32) == 2);
    unit_xboth(x, 1, a, 1, 0, w, 1, -1);

    unit_xinit(x);
    unit_vtype(&x->t, 0, "i:i");
    XFUNC(x, 1,
        0x01, 0x01, 0x7f,                   // (local i32)
        0x20, 0x00, 0x04, 0x40,             // local.get 0 if
        0x41, 0x09, 0x21, 0x01,             //   i32.const 9 local.set 1
        0x0b,                               // end
        0x41, 0x00, 0x21, 0x01,             // i32.const 0 local.set 1
        0x20, 0x01,                         // local.get 1
        0x0b);
    x->plain = 0;
    expect(unit_xok(unit_xload(x)));
    expect(unit_xcount(c, IR_CONST32) == 2);
    unit_xboth(x, 1, a, 1, 0, w, 1, -1);
}

// A COPY then a br fuse into BRCOPY, which takes the br's offset map
// entry and charges what BR would; plain mode keeps COPY and BR, with
// the same fuel, and a stop at the BRCOPY writes nothing.
static void unit_xbrcopy()
{
    XT *x = &unit_xt;
    unit_xinit(x);
    unit_vtype(&x->t, 0, "ii:i");
    XFUNC(x, 1,
        0x01, 0x01, 0x7f,               // (local $t i32)
        0x02, 0x40,                     // block
        0x03, 0x40,                     //   loop
        0x20, 0x00, 0x45, 0x0d, 0x01,   //     a == 0: out          3
        0x20, 0x00, 0x41, 0x01, 0x6b,   //     a - 1
        0x21, 0x00,                     //     set a                4
        0x20, 0x01, 0x20, 0x00, 0x6a,   //     b + a
        0x21, 0x02,                     //     set t                4
        0x20, 0x02, 0x21, 0x01,         //     set b to t           2
        0x0c, 0x00,                     //     br 0                 1
        0x0b,
        0x0b,
        0x20, 0x01,                     // b                        1
        0x0b);
    x->plain = 0;
    expect(unit_xok(unit_xload(x)));
    Code *c  = x->codes + 1;
    Cell *ir = c->ir;
    expect(c->len==12 && c->cost==3);
    expect(unit_xcell(ir+0, IR_BRZ, 0, 0, 0, 11));
    expect(unit_xbr(ir+2, 2, 10, 1));
    expect(ir[3].op==IR_I32ADDI && ir[4].ri.d==0 && ir[4].ri.a==0);
    expect(unit_xcell(ir+5, IR_I32ADD_AB, 2, 1, 0, 0)); // s0 from acc
    expect(unit_xcell(ir+7, IR_BRCOPY, 1, 2, 0, 0));
    expect(unit_xbr(ir+9, 9, 0, 3) && !ir[9].br.x);
    expect(unit_xcell(ir+10, IR_RET1, 0, 1, 0, 0));
    expect(unit_xcheck(c));
    u8 want[] = {0, 10, 7, 20};             // the br_if, then the br
    expect(unit_xbytes(c->offmap, c->noffmap, want, countof(want)));

    x->plain = 1;
    expect(unit_xok(unit_xload(x)));
    expect(unit_xcount(c, IR_BRCOPY) == 0);
    expect(unit_xcount(c, IR_COPY)>=1 && unit_xcount(c, IR_BR)==1);

    for (u32 a = 0; a < 6; a++) {
        u64 args[2] = {a, 1000};
        u64 w[1]    = {1000 + a*(a - 1)/2};
        unit_xboth(x, 1, args, 2, 0, w, 1, 14*(i64)a + 4);
    }

    // A limit that stops at the BRCOPY, the last of the first iteration
    // (entry 3, fall 11, then its 3): b keeps its value, as at the BR
    u64 args[2] = {3, 1000};
    XRes p = unit_xrun(x, 1, 1, args, 2, 16);
    XRes o = unit_xrun(x, 0, 1, args, 2, 16);
    expect(p.status==UNIT_XSTOP && o.status==UNIT_XSTOP);
    expect(p.fuel==o.fuel && o.fuel==14 && unit_xr.stack[1]==1000);
    o = unit_xrun(x, 0, 1, args, 2, 46);
    expect(o.status==0 && o.fuel==46 && o.vals[0]==1003);
}

// Copies in a row, from Wasm to linked IR (§6.13): local.set's COPY
// before a loop and the one at its head link into COPYCOPY, and the
// loop's br_if still lands on the second, which keeps a label of its
// own. Plain mode links none, and a debug module has a PROBE between
// them, so a stop there finds the first done and the second to come.
static void unit_xcopycopy()
{
    XT *x = &unit_xt;
    unit_xinit(x);
    unit_vtype(&x->t, 0, "ii:i");
    XFUNC(x, 1,
        0x01, 0x02, 0x7f,               // (local $a i32) (local $b i32)
        0x20, 0x00, 0x21, 0x02,         // a = p
        0x03, 0x40,                     // loop
        0x20, 0x02, 0x21, 0x03,         //   b = a
        0x20, 0x02, 0x41, 0x03, 0x6a,
        0x21, 0x02,                     //   a = a + 3
        0x20, 0x01, 0x41, 0x7f, 0x6a,
        0x22, 0x01, 0x0d, 0x00,         //   br_if 0 (n = n - 1)
        0x0b,
        0x20, 0x03,                     // b
        0x0b);
    void *const *labels = 0;
    run(0, &labels);
    Code *c  = x->codes + 1;
    Cell *ir = c->ir;
    for (i32 mode = 0; mode < 3; mode++) {
        x->plain = mode == 1;
        x->debug = mode == 2;
        expect(unit_xok(unit_xload(x)) && unit_xcheck(c));
        ir = c->ir;
        if (mode == 2) {
            i32 at[3] = {-1, -1, -1};       // the first COPYs
            i32 n     = 0;
            for (i32 i = 0; i<c->len && n<3; i += unit_xlen(c, i)) {
                if (ir[i].op == IR_COPY) {
                    at[n++] = i;
                }
            }
            expect(n==3 && at[0]+4<=at[1] && at[1]+4<=at[2]);
            expect(ir[at[1]-2].op==IR_PROBE && ir[at[2]-2].op==IR_PROBE);
        } else if (mode == 0) {
            expect(unit_xcell(ir+0, IR_COPY, 2, 0, 0, 0));
            expect(unit_xcell(ir+2, IR_COPY, 3, 2, 0, 0));
            expect(ir[4].op==IR_I32ADDI && ir[6].op==IR_BRADDNEI);
            expect(unit_xbr(ir+9, 9, 2, 11));
        }
        linkcode(&x->t.m, c, labels, x->plain | x->debug);
        i32 pairs = 0;
        for (i32 i = 0; i+1 < c->len; i++) {
            pairs += ir[i].h == labels[IR_COPYCOPY];
        }
        expect(pairs == !mode);
        if (!mode) {
            expect(ir[0].h==labels[IR_COPYCOPY] && ir[2].h==labels[IR_COPY]);
        }
    }
    x->plain = 0;
    x->debug = 0;
    for (u32 n = 1; n < 4; n++) {
        u64 args[2] = {100, n};
        u64 w[1]    = {100 + 3*(n - 1)};
        unit_xboth(x, 1, args, 2, 0, w, 1, 3 + 11*(i64)n);
    }
}

// i64 stores of one value off one base, each 8 below the last, fuse in
// pairs into I64STORE2 at the lower offset, which keeps the first
// store's offset map entry: its one check fails just when the first
// store's does, writing nothing. The pair after an ACCPUT op reads acc.
// Plain mode keeps every store, with the same fuel.
static void unit_xstore2()
{
    XT *x = &unit_xt;
    unit_xinit(x);
    unit_vtype(&x->t, 0, "iI:I");
    unit_vtype(&x->t, 1, "iI:I");
    XFUNC(x, 1,
        0x00,
        0x20, 0x00, 0x20, 0x01, 0x37, 0x03, 0x10,   // i64.store offset=16
        0x20, 0x00, 0x20, 0x01, 0x37, 0x03, 0x08,   // i64.store offset=8
        0x20, 0x00, 0x20, 0x01, 0x37, 0x03, 0x00,   // i64.store
        0x20, 0x00, 0x29, 0x03, 0x08,               // i64.load offset=8
        0x0b);
    XFUNC(x, 2,
        0x00,
        0x20, 0x01, 0x20, 0x01, 0x7e, 0x21, 0x01,   // v = v*v
        0x20, 0x00, 0x20, 0x01, 0x37, 0x03, 0x08,   // i64.store offset=8
        0x20, 0x00, 0x20, 0x01, 0x37, 0x03, 0x00,   // i64.store
        0x20, 0x00, 0x29, 0x03, 0x00,               // i64.load
        0x0b);
    x->plain = 0;
    expect(unit_xok(unit_xload(x)));
    Code *c  = x->codes + 1;
    Cell *ir = c->ir;
    expect(ir[0].op==IR_I64STORE2 && ir[1].ri.d==1 && ir[1].ri.a==0);
    expect(ir[1].ri.i == 8);
    expect(ir[2].op==IR_I64STORE && ir[3].ri.d==1 && ir[3].ri.a==0);
    expect(ir[3].ri.i==0 && ir[4].op==IR_I64LOAD);
    expect(unit_xcount(c, IR_I64STORE2) == 1);
    u8 want[] = {0, 5, 2, 14, 2, 5};       // stores 1 and 3, the load
    expect(unit_xbytes(c->offmap, c->noffmap, want, countof(want)));
    Code *c2 = x->codes + 2;
    expect(c2->ir[0].op == IR_I64MUL);
    expect(c2->ir[2].op==IR_I64STORE2_AD && c2->ir[3].ri.i==0);

    x->plain = 1;
    expect(unit_xok(unit_xload(x)));
    expect(!unit_xcount(c, IR_I64STORE2) && unit_xcount(c, IR_I64STORE)==3);
    expect(!unit_xcount(c2, IR_I64STORE2_AD));

    u64 v = 0x1122334455667788;
    u64 a0[2] = {8, v};
    u64 w0[1] = {v};
    unit_xboth(x, 1, a0, 2, 0, w0, 1, 11);
    u64 a1[2] = {232, v};                   // the last 24 bytes
    unit_xboth(x, 1, a1, 2, 0, w0, 1, 11);
    u64 a2[2] = {233, v};                   // the first store traps
    unit_xboth(x, 1, a2, 2, SWASHM_TRAP_MEMORY, 0, 0, 11);
    b32 same = 1;
    for (i32 i = 0; i < (i32)sizeof(unit_xr.mem); i++) {
        same &= unit_xr.mem[i] == (u8)(i*7 + 1);
    }
    expect(same);
    u64 a3[2] = {0xfffffff0, v};            // no wrap to address 0
    unit_xboth(x, 1, a3, 2, SWASHM_TRAP_MEMORY, 0, 0, 11);
    u64 a4[2] = {240, 3};
    u64 w4[1] = {9};
    unit_xboth(x, 2, a4, 2, 0, w4, 1, 12);
    u64 a5[2] = {241, 3};
    unit_xboth(x, 2, a5, 2, SWASHM_TRAP_MEMORY, 0, 0, 12);
}

// Memory: loads and stores keep their offsets; a trap mid-chain. Perm:
// the IR share of a tiny function; out of perm fails with OOM.
static void unit_xmisc()
{
    XT *x = &unit_xt;
    unit_xinit(x);
    unit_vtype(&x->t, 0, "i:i");
    XFUNC(x, 1,
        0x00,
        0x20, 0x00, 0x41, 0x2a,         // local.get 0 i32.const 42
        0x36, 0x02, 0x08,               // i32.store offset=8
        0x20, 0x00, 0x28, 0x02, 0x08,   // local.get 0 i32.load offset=8
        0x0b);
    x->plain = 0;
    expect(unit_xok(unit_xload(x)));
    Cell *ir = x->codes[1].ir;
    expect(ir[0].op==IR_CONST32 && ir[1].ri.d==2 && ir[1].ri.i==42);
    expect(ir[2].op==IR_I32STORE && ir[3].ri.d==2 && ir[3].ri.a==0);
    expect(ir[3].ri.i == 8);
    expect(ir[4].op==IR_I32LOAD && ir[5].ri.d==0 && ir[5].ri.a==0);
    expect(ir[5].ri.i==8 && ir[6].op==IR_RETP);
    u64 a[1] = {100};
    u64 w[1] = {42};
    unit_xboth(x, 1, a, 1, 0, w, 1, 5);
    u64 oob[1] = {250};
    unit_xboth(x, 1, oob, 1, SWASHM_TRAP_MEMORY, 0, 0, 5);

    // The tiny function, 'n x (02 00 0b)': a type-0 body of just end.
    // Its IR is one RETP and it has no offset map.
    unit_xinit(x);
    XFUNC(x, 1, 0x00, 0x0b);
    expect(unit_xok(unit_xload(x)));
    expect(x->codes[1].len==1 && x->codes[1].ir[0].op==IR_RETP);
    expect(x->irbytes[1]==8 && !x->codes[1].noffmap);
    expect(x->codes[1].cost==0 && x->codes[1].frameslots==4);

    // Out of perm: OOM at some instruction, nothing written past perm
    unit_xinit(x);
    unit_vtype(&x->t, 0, "ii:i");
    XFUNC(x, 1,
        0x00,
        0x20, 0x00, 0x20, 0x01, 0x46,   // local.get local.get i32.eq
        0x04, 0x7f,                     // if (result i32)
        0x41, 0x01, 0x05, 0x41, 0x02,   //   1 else 2
        0x0b,
        0x0b);
    b32 fits = 0;
    for (iz cap = 4; cap < 160; cap += 4) {
        x->permcap = cap;
        x->plain   = 0;
        unit_vmem[cap] = 0x5a;
        Err e = unit_xload(x);
        expect(e.status==SWASHM_OOM || unit_xok(e));
        expect(!fits || unit_xok(e));     // more perm still fits
        fits = unit_xok(e);
        expect(unit_vmem[cap] == 0x5a);
    }
    expect(fits);
}

// A non-commutative i64 compare with a constant on the left that doesn't
// fit imm32: the mirror is undone with the swap, so the relation holds
// as written, in a value and fused into br_if and if.
static void unit_xmirror64()
{
    XT *x = &unit_xt;
    unit_xinit(x);
    unit_vtype(&x->t, 0, "I:i");        // the types of functions 1-4
    unit_vtype(&x->t, 1, "I:i");
    unit_vtype(&x->t, 10, "I:i");
    unit_vtype(&x->t, 11, "I:i");
    #define UNIT_XK 0x42, 0x80, 0x80, 0x80, 0x80, 0x10   // i64.const 1<<32
    XFUNC(x, 1, 0x00, UNIT_XK, 0x20, 0x00, 0x53, 0x0b);  // K < a
    XFUNC(x, 2, 0x00, UNIT_XK, 0x20, 0x00, 0x5a, 0x0b);  // K >=u a
    XFUNC(x, 3,
        0x00,
        0x02, 0x40,                     // block
        UNIT_XK, 0x20, 0x00, 0x53,      //   K < a
        0x0d, 0x00,                     //   br_if 0
        0x41, 0x00, 0x0f,               //   i32.const 0 return
        0x0b,
        0x41, 0x01,                     // i32.const 1
        0x0b);
    XFUNC(x, 4,
        0x00,
        UNIT_XK, 0x20, 0x00, 0x57,      // K <= a
        0x04, 0x7f,                     // if (result i32)
        0x41, 0x01, 0x05, 0x41, 0x00,   //   1 else 0
        0x0b,
        0x0b);
    #undef UNIT_XK
    expect(unit_xok(unit_xload(x)));
    for (i32 f = 1; f <= 4; f++) {
        expect(unit_xcount(x->codes + f, IR_CONST64) == 1);
    }
    u64 k = 1ull << 32;
    u64 as[] = {0, k-1, k, k+1, 2*k, ~0ull, 1ull<<63};
    for (i32 i = 0; i < countof(as); i++) {
        u64 a[1]  = {as[i]};
        u64 w1[1] = {(i64)k < (i64)as[i]};
        u64 w2[1] = {k >= as[i]};
        u64 w4[1] = {(i64)k <= (i64)as[i]};
        unit_xboth(x, 1, a, 1, 0, w1, 1, -1);
        unit_xboth(x, 2, a, 1, 0, w2, 1, -1);
        unit_xboth(x, 3, a, 1, 0, w1, 1, -1);
        unit_xboth(x, 4, a, 1, 0, w4, 1, -1);
    }
}

// xread, for xlat_simd.cpp (defs.cpp), driven through vstart and the
// hooks as the validator calls them: an alias reads its local, and a
// pending constant is materialized into its home slot once.
static void unit_xread()
{
    XT *x = &unit_xt;
    unit_xinit(x);
    unit_vtype(&x->t, 0, "i:i");
    VT *t = &x->t;
    t->perm    = Arena{unit_vmem, unit_vmem + (1<<20)};
    t->scratch = Arena{unit_vmem + (1<<20) + 64, unit_vmem + (4<<20)};
    static u8 body[] = {0x00, 0x0b};
    Loader *ld = &t->ld;
    *ld = Loader{};
    ld->m         = &t->m;
    ld->perm      = &t->perm;
    ld->scratch   = &t->scratch;
    ld->base      = body;
    ld->len       = countof(body);
    ld->work      = 1<<20;
    ld->features  = t->m.features;
    ld->refs      = t->refs;
    ld->datacount = t->datacount;
    t->v = Vstate{};
    Reader r  = {body, body+countof(body), body, &ld->err};
    Code   cd = {};
    Xlat   xl = {};
    expect(vstart(&xl, ld, 1, &r, &cd, &t->v));

    xl.wop = WOP_LOCALGET;
    xl.out = Operand{};
    xlocal(&xl, WOP_LOCALGET, 0);
    vpushout(&xl, VT_I32);
    xl.wop = WOP_I32CONST;
    xl.out = Operand{};
    xconst(&xl, VT_I32, 7, 0);
    vpushout(&xl, VT_I32);
    expect(xl.nopd==2 && xl.opd[0].kind==E_LOCAL && xl.opd[1].kind==E_CONST);

    Cell *at = (Cell *)t->perm.beg;
    expect(xread(&xl, 1) == 0);                 // local 0's slot
    expect((Cell *)t->perm.beg == at);          // nothing emitted
    u16 s = xread(&xl, 0);
    expect(s==xl.opd[1].slot && s!=0 && xl.opd[1].kind==E_TEMP);
    expect(at[0].op==IR_CONST32 && at[1].ri.d==s && at[1].ri.i==7);
    Cell *end = (Cell *)t->perm.beg;
    expect(end == at+2);
    expect(xread(&xl, 0)==s && (Cell *)t->perm.beg==end);
    expect(!ld->err.status);
}

// Whether any instruction of c reads an operand from acc.
static b32 unit_xhasacc(Code *c)
{
    for (i32 i = 0, len; i < c->len; i += len) {
        len = irlen(c->ir+i, c->len-i);
        if (!len) {
            return 1;
        }
        if (accfield(irinfo[c->ir[i].op].flags) >= 0) {
            return 1;
        }
    }
    return 0;
}

// Acc variants (§6.10, irops_acc.inc): picked when the instruction just
// before produced the operand, never in plain mode, and the fusions
// that look at a final instruction see its base op.
static void unit_xacc()
{
    XT *x = &unit_xt;

    // (a ^ b) + c: the add reads the xor from acc
    unit_xinit(x);
    unit_vtype(&x->t, 0, "iii:i");
    XFUNC(x, 1,
        0x00,
        0x20, 0x00, 0x20, 0x01, 0x73,   // local.get 0 local.get 1 i32.xor
        0x20, 0x02, 0x6a,               // local.get 2 i32.add
        0x0b);
    x->plain = 0;
    expect(unit_xok(unit_xload(x)));
    Cell *ir = x->codes[1].ir;
    expect(unit_xcell(ir+0, IR_I32XOR, 3, 0, 1, 0));
    expect(unit_xcell(ir+2, IR_I32ADD_AA, 0, 3, 2, 0));
    expect(ir[4].op==IR_RETP && x->codes[1].len==5);
    x->plain = 1;
    expect(unit_xok(unit_xload(x)));
    expect(!unit_xhasacc(x->codes + 1));
    u64 a[3] = {0x0f, 0xf0, 0xffffff01};
    u64 w[1] = {0};
    unit_xboth(x, 1, a, 3, 0, w, 1, 5);

    // eqz of a compare that read acc, then br_if: the compare still
    // fuses, inverted, into a branch on the slots
    unit_xinit(x);
    unit_vtype(&x->t, 0, "iii:i");
    XFUNC(x, 1,
        0x00,
        0x02, 0x40,                     // block
        0x20, 0x00, 0x20, 0x01, 0x73,   //   local.get 0 local.get 1 i32.xor
        0x20, 0x02, 0x49, 0x45,         //   local.get 2 i32.lt_u i32.eqz
        0x0d, 0x00,                     //   br_if 0
        0x41, 0x07, 0x0f,               //   i32.const 7 return
        0x0b,
        0x41, 0x09,                     // i32.const 9
        0x0b);
    x->plain = 0;
    expect(unit_xok(unit_xload(x)));
    ir = x->codes[1].ir;
    expect(unit_xcell(ir+0, IR_I32XOR, 3, 0, 1, 0));
    expect(ir[2].op==IR_BRGEU && ir[3].r.a==3 && ir[3].r.b==2);
    expect(!unit_xhasacc(x->codes + 1));
    u64 b1[3] = {1, 2, 4};
    u64 w1[1] = {7};
    unit_xboth(x, 1, b1, 3, 0, w1, 1, 9);
    u64 b2[3] = {1, 2, 3};
    u64 w2[1] = {9};
    unit_xboth(x, 1, b2, 3, 0, w2, 1, 8);

    // A loop counter's add, which reads acc, fuses with the tee and the
    // br_if after it into BRADDNEI, which reads the slot (§6.10 row 8e)
    unit_xinit(x);
    unit_vtype(&x->t, 0, "ii:i");
    XFUNC(x, 1,
        0x00,
        0x03, 0x40,                     // loop
        0x20, 0x00, 0x20, 0x01, 0x71,   //   local.get 0 local.get 1 i32.and
        0x41, 0x7f, 0x6a,               //   i32.const -1 i32.add
        0x22, 0x00, 0x0d, 0x00,         //   local.tee 0 br_if 0
        0x0b,
        0x20, 0x00,                     // local.get 0
        0x0b);
    x->plain = 0;
    expect(unit_xok(unit_xload(x)));
    ir = x->codes[1].ir;
    expect(unit_xcell(ir+0, IR_I32AND, 2, 0, 1, 0));
    expect(ir[2].op==IR_BRADDNEI && ir[3].r.d==0 && ir[3].r.a==2);
    expect(!unit_xhasacc(x->codes + 1));
    u64 c1[2] = {5, 0xffffffff};
    u64 w3[1] = {0};
    unit_xboth(x, 1, c1, 2, 0, w3, 1, 7*5 + 1);

    // select of a compare, then an add: the select reads its condition
    // from acc, and the add the select's result
    unit_xinit(x);
    unit_vtype(&x->t, 0, "iiii:i");
    XFUNC(x, 1,
        0x00,
        0x20, 0x00, 0x20, 0x01,         // local.get 0 local.get 1
        0x20, 0x02, 0x20, 0x03, 0x49,   // local.get 2 local.get 3 i32.lt_u
        0x1b,                           // select
        0x20, 0x03, 0x6a,               // local.get 3 i32.add
        0x0b);
    x->plain = 0;
    expect(unit_xok(unit_xload(x)));
    ir = x->codes[1].ir;
    expect(unit_xcell(ir+0, IR_I32LTU, 6, 2, 3, 0));
    expect(unit_xcell(ir+2, IR_SELECT_AC, 4, 0, 1, 6));
    expect(unit_xcell(ir+4, IR_I32ADD_AA, 0, 4, 3, 0));
    x->plain = 1;
    expect(unit_xok(unit_xload(x)));
    expect(!unit_xhasacc(x->codes + 1));
    u64 d1[4] = {10, 20, 1, 2};
    u64 w4[1] = {12};
    unit_xboth(x, 1, d1, 4, 0, w4, 1, 8);
    u64 d2[4] = {10, 20, 2, 2};
    u64 w5[1] = {22};
    unit_xboth(x, 1, d2, 4, 0, w5, 1, 8);
}

static i32 unit_xmfind(Code *, i32 irop, i32 nth);

// Tail calls (§11.1): TCALL for a function of the module, TCALLX and
// TCALLI followed by RETN base, R for a host callee; each ends its chain,
// and what follows is dead. Self and mutual tail recursion run in one
// frame with the same fuel in both modes.
static void unit_xtail()
{
    XT *x = &unit_xt;

    // sum(n, acc): 3 at entry, then 7 to recur or 1 to return
    unit_xinit(x);
    x->t.m.features |= SWASHM_F_TAILCALL;
    unit_vtype(&x->t, 0, "II:I");
    XFUNC(x, 1,
        0x00,
        0x20, 0x00, 0x50,               // local.get 0 i64.eqz
        0x04, 0x7e,                     // if (result i64)
        0x20, 0x01,                     //   local.get 1
        0x05,                           // else
        0x20, 0x00, 0x42, 0x01, 0x7d,   //   local.get 0 i64.const 1 i64.sub
        0x20, 0x01, 0x20, 0x00, 0x7c,   //   local.get 1 local.get 0 i64.add
        0x12, 0x01,                     //   return_call 1
        0x0b,                           // end
        0x0b);
    for (i32 plain = 0; plain < 2; plain++) {
        x->plain = plain;
        expect(unit_xok(unit_xload(x)));
        Code *c = x->codes + 1;
        expect(unit_xcount(c, IR_TCALL) == 1);
        for (i32 i = 0; i<c->len && unit_xlen(c, i); i += unit_xlen(c, i)) {
            if (c->ir[i].op == IR_TCALL) {
                expect(c->ir[i+1].r.d==2 && c->ir[i+2].w.lo==0);
                expect(c->ir[i+1].r.a==0 && c->ir[i+2].w.hi==0);
            }
        }
    }
    u64 a[2] = {10, 0};
    u64 w[1] = {55};
    unit_xboth(x, 1, a, 2, 0, w, 1, 10*10+4);
    u64 a2[2] = {5000, 0};
    u64 w2[1] = {12502500};
    unit_xboth(x, 1, a2, 2, 0, w2, 1, 5000*10+4);

    // even and odd, each 3 at entry, then 4 to recur or 1 to return
    unit_xinit(x);
    x->t.m.features |= SWASHM_F_TAILCALL;
    unit_vtype(&x->t, 0, "I:i");
    x->t.functypes[2] = 0;
    XFUNC(x, 1,
        0x00, 0x20, 0x00, 0x50, 0x04, 0x7f, 0x41, 0x01, 0x05,
        0x20, 0x00, 0x42, 0x01, 0x7d, 0x12, 0x02, 0x0b, 0x0b);
    XFUNC(x, 2,
        0x00, 0x20, 0x00, 0x50, 0x04, 0x7f, 0x41, 0x00, 0x05,
        0x20, 0x00, 0x42, 0x01, 0x7d, 0x12, 0x01, 0x0b, 0x0b);
    u64 e[1] = {7};
    u64 we[1] = {0};
    unit_xboth(x, 1, e, 1, 0, we, 1, 7*7+4);
    u64 e2[1] = {10000};
    u64 we2[1] = {1};
    unit_xboth(x, 1, e2, 1, 0, we2, 1, 10000*7+4);
    expect(unit_xcount(x->codes+1, IR_TCALL) == 1);
    expect(unit_xcount(x->codes+2, IR_TCALL) == 1);

    // An import: TCALLX, then RETN of the shared results at the base;
    // the rest is dead
    unit_xinit(x);
    x->t.m.features |= SWASHM_F_TAILCALL;
    x->t.functypes[1] = 2;              // [i32 i64] -> [f32], as function 0
    XFUNC(x, 1,
        0x00,
        0x20, 0x00, 0x20, 0x01,         // local.get 0 local.get 1
        0x12, 0x00,                     // return_call 0
        0x41, 0x01, 0x1a,               // i32.const 1 drop: dead
        0x0b);
    for (i32 plain = 0; plain < 2; plain++) {
        x->plain = plain;
        expect(unit_xok(unit_xload(x)));
        Code *c  = x->codes + 1;
        Cell *ir = c->ir;
        expect(c->len==8 && c->cost==3 && c->frameslots==6);
        i32   k  = plain ? 0 : 2;       // aliases go home top first
        expect(unit_xcell(ir+k, IR_COPY, 2, 0, 0, 0));
        expect(unit_xcell(ir+2-k, IR_COPY, 3, 1, 0, 0));
        expect(ir[4].op==IR_TCALLX && ir[5].ri.d==2 && ir[5].ri.i==0);
        expect(unit_xcell(ir+6, IR_RETN, 0, 2, 1, 0));
        u8 want[] = {4, 5};             // TCALLX, at return_call
        expect(unit_xbytes(c->offmap, c->noffmap, want, 2));
    }

    // return_call_indirect: TCALLI reads the index from its alias, then
    // RETN. Without params, the base is the index's home slot
    unit_xinit(x);
    x->t.m.features |= SWASHM_F_TAILCALL;
    x->t.functypes[1] = 1;              // [i32] -> [i32]
    XFUNC(x, 1,
        0x00,
        0x20, 0x00, 0x20, 0x00,         // local.get 0 local.get 0
        0x13, 0x01, 0x00,               // return_call_indirect (type 1) 0
        0x0b);
    XFUNC(x, 2,
        0x00,
        0x20, 0x00,                     // local.get 0
        0x13, 0x06, 0x00,               // return_call_indirect (type 6) 0
        0x0b);
    x->t.functypes[2] = 1;              // type 6 is [] -> [i32]
    expect(unit_xok(unit_xload(x)));
    Code *c  = x->codes + 1;
    Cell *ir = c->ir;
    expect(c->len==7 && c->cost==3);
    expect(unit_xcell(ir+0, IR_COPY, 1, 0, 0, 0));
    expect(unit_xcell(ir+2, IR_TCALLI, 1, 0, 0, 0));
    expect(ir[4].w.lo==1 && ir[4].w.hi==0);
    expect(unit_xcell(ir+5, IR_RETN, 0, 1, 1, 0));
    c  = x->codes + 2;
    ir = c->ir;
    expect(c->len==5 && c->cost==2);
    expect(unit_xcell(ir+0, IR_TCALLI, 1, 0, 0, 0));
    expect(ir[2].w.lo==6 && ir[2].w.hi==0);
    expect(unit_xcell(ir+3, IR_RETN, 0, 1, 1, 0));

    // Arguments already in place (§6.4 rule 8): local.get 0 1, in order,
    // to a function of the module is TCALL base 0 with no COPY. Plain
    // mode copies them to the home base. Each function dirties its local
    // 2, which the callee's entry must zero again: f1 adds 3 and f2 adds
    // 5, so 10 calls give 40
    unit_xinit(x);
    x->t.m.features |= SWASHM_F_TAILCALL;
    unit_vtype(&x->t, 0, "Ii:i");
    x->t.functypes[2] = 0;
    XFUNC(x, 1,
        0x01, 0x01, 0x7f,               // (local i32)
        0x20, 0x00, 0x50, 0x04, 0x7f,   // local.get 0 i64.eqz if (result i32)
        0x20, 0x01,                     //   local.get 1
        0x05,                           // else
        0x20, 0x00, 0x42, 0x01, 0x7d,   //   local.get 0 i64.const 1 i64.sub
        0x21, 0x00,                     //   local.set 0
        0x20, 0x01, 0x20, 0x02, 0x6a,   //   local.get 1 local.get 2 i32.add
        0x41, 0x03, 0x6a, 0x21, 0x01,   //   i32.const 3 i32.add local.set 1
        0x41, 0x07, 0x21, 0x02,         //   i32.const 7 local.set 2
        0x20, 0x00, 0x20, 0x01,         //   local.get 0 local.get 1
        0x12, 0x02,                     //   return_call 2
        0x0b,                           // end
        0x0b);
    XFUNC(x, 2,
        0x01, 0x01, 0x7f,
        0x20, 0x00, 0x50, 0x04, 0x7f, 0x20, 0x01, 0x05,
        0x20, 0x00, 0x42, 0x01, 0x7d, 0x21, 0x00,
        0x20, 0x01, 0x20, 0x02, 0x6a, 0x41, 0x05, 0x6a, 0x21, 0x01,
        0x41, 0x07, 0x21, 0x02,
        0x20, 0x00, 0x20, 0x01, 0x12, 0x01, 0x0b, 0x0b);
    for (i32 plain = 0; plain < 2; plain++) {
        x->plain = plain;
        expect(unit_xok(unit_xload(x)));
        for (i32 f = 1; f <= 2; f++) {
            c = x->codes + f;
            expect(unit_xcount(c, IR_TCALL) == 1);
            expect(plain || unit_xcount(c, IR_COPY)==1);   // then's result
            i32 at = unit_xmfind(c, IR_TCALL, 0);
            expect(at>=0 && c->ir[at+1].r.d==(plain ? 3 : 0));
        }
    }
    u64 m[2] = {10, 0};
    u64 wm[1] = {40};
    unit_xboth(x, 1, m, 2, 0, wm, 1, -1);
    u64 m2[2] = {0, 9};
    u64 wm2[1] = {9};
    unit_xboth(x, 1, m2, 2, 0, wm2, 1, -1);

    // Reordered or repeated aliases, or an import, are not in place
    unit_xinit(x);
    x->t.m.features |= SWASHM_F_TAILCALL;
    unit_vtype(&x->t, 0, "ii:i");
    x->t.functypes[2] = 0;
    XFUNC(x, 1,
        0x00,
        0x20, 0x01, 0x20, 0x00,         // local.get 1 local.get 0
        0x12, 0x02,                     // return_call 2
        0x0b);
    XFUNC(x, 2,
        0x00,
        0x20, 0x00, 0x20, 0x01, 0x6b,   // local.get 0 local.get 1 i32.sub
        0x0b);
    XFUNC(x, 3,
        0x00,
        0x20, 0x00, 0x20, 0x00,         // local.get 0 local.get 0
        0x12, 0x02,                     // return_call 2
        0x0b);
    x->t.functypes[3] = 0;
    x->plain = 0;
    expect(unit_xok(unit_xload(x)));
    for (i32 f = 1; f <= 3; f += 2) {
        c = x->codes + f;
        i32 at = unit_xmfind(c, IR_TCALL, 0);
        expect(at>=0 && c->ir[at+1].r.d==2);
        expect(unit_xcount(c, IR_COPY) == 2);
    }
    u64 r[2] = {7, 3};
    u64 wr[1] = {(u32)-4};
    unit_xboth(x, 1, r, 2, 0, wr, 1, -1);
    u64 wp[1] = {0};
    unit_xboth(x, 3, r, 2, 0, wp, 1, -1);
}

// M7's forms (§11.4) through the hooks. The instructions whose
// immediates or operand types need M7's validator (a memarg's memory
// index, i64 addresses and table indexes) run as vstep runs a hook:
// vhook, the hook, then the operands popped and the result pushed where
// x->out says. The rest come from the body through vstep itself.
struct XM {
    Xlat   x;
    Reader r;
    byte  *mark;                // scratch's end, restored at the end
    u8     lane;                // a lane immediate for xsimd
};

static XM unit_xm;

enum { XM_MEM, XM_SIMD, XM_MISC, XM_CALL, XM_BR, XM_SIMPLE };

// Start translating function f of x, in mode plain.
static XM *unit_xmbegin(XT *x, i32 f, b32 plain)
{
    XM *h = &unit_xm;
    VT *t = &x->t;
    iz  pc = 4<<20;
    iz  sc = 16<<20;
    t->perm     = Arena{unit_vmem, unit_vmem + pc};
    t->scratch  = Arena{unit_vmem + pc + 64, unit_vmem + pc + 64 + sc};
    x->err      = Err{};
    x->codes[f] = Code{};
    xcpy(unit_vbody, x->bodies[f], x->lens[f]);
    Loader *ld = &t->ld;
    *ld = Loader{};
    ld->m         = &t->m;
    ld->perm      = &t->perm;
    ld->scratch   = &t->scratch;
    ld->base      = unit_vbody;
    ld->len       = x->lens[f];
    ld->work      = 1<<20;
    ld->features  = t->m.features;
    ld->refs      = t->refs;
    ld->datacount = t->datacount;
    ld->plain     = plain;
    t->v          = Vstate{};
    *h = XM{};
    h->r    = Reader{unit_vbody, unit_vbody+x->lens[f], unit_vbody, &ld->err};
    h->mark = t->scratch.end;
    expect(vstart(&h->x, ld, f, &h->r, x->codes + f, &t->v));
    return h;
}

// n instructions from the body.
static void unit_xmstep(XM *h, i32 n)
{
    for (i32 i = 0; i < n; i++) {
        vstep(&h->x, &h->r);
    }
}

// One instruction of row wop through hook (XM_*): a and b its indexes
// or memarg, npop operands, a result of type push unless VT_BOT.
static void unit_xmhook(XM *h, i32 hook, i32 wop, u32 a, u64 b, i32 npop,
                        ValType push)
{
    Xlat *x    = &h->x;
    i32   irop = wasmops[wop].irop;
    if (vhook(x, wop)) {
        switch (hook) {
        case XM_MEM:
            xmem(x, irop, a, b);
            break;
        case XM_SIMD:
            xsimd(x, irop, wasmops[wop].cls==WC_LANE ? &h->lane : 0, a, b);
            break;
        case XM_MISC:
            xmisc(x, irop, a, (u32)b);
            break;
        case XM_CALL:
            xcall(x, wop, a, (u32)b);
            break;
        case XM_BR:                         // a: the label's depth
            xbr(x, wop, x->ctl + x->nctl - 1 - (i32)a);
            break;
        case XM_SIMPLE:                     // irop's result is push
            xsimple(x, irop, npop, push!=VT_BOT, push);
            break;
        }
    }
    vdrop(x, npop);
    if (push != VT_BOT) {
        vpushout(x, push);
    }
    if (wop==WOP_RETURNCALL || wop==WOP_RETURNCALLINDIRECT ||
        wop==WOP_RETURNCALLREF) {
        vunreachable(x);
    }
}

// The rest of the body, then the function's end: its error, and the
// Code checked when there is none.
static Err unit_xmend(XM *h, XT *x, i32 f)
{
    while (h->x.nctl && !h->x.err->status) {
        vstep(&h->x, &h->r);
    }
    vfinish(&h->x, &h->r);
    x->t.scratch.end = h->mark;
    Err e = x->t.ld.err;
    expect(unit_xok(e));
    if (unit_xok(e)) {
        expect(unit_xcheck(x->codes + f));
    }
    return e;
}

// The cell of c's nth instruction (from 0) with op irop, or -1.
static i32 unit_xmfind(Code *c, i32 irop, i32 nth)
{
    for (i32 i = 0; i<c->len && unit_xlen(c, i); i += unit_xlen(c, i)) {
        if (c->ir[i].op==(u64)irop && !nth--) {
            return i;
        }
    }
    return -1;
}

// Whether cell i of c is a MEMX or LANEMEMX op irop with these fields.
static b32 unit_xmx(Code *c, i32 i, i32 irop, u16 d, u16 a, u16 b, u16 cc,
                    u64 offset, u32 mem)
{
    return i>=0 && unit_xcell(c->ir+i, irop, d, a, b, cc) &&
           c->ir[i+2].k==offset && c->ir[i+3].w.lo==mem &&
           !c->ir[i+3].w.hi;
}

// Scalar loads and stores off memory 0 with i32 addresses are MEMX, with
// nothing fused; memory 0 keeps DAI, SAI and its fusions. Fuel is one
// per instruction in both modes.
static void unit_xmemxscalar()
{
    XT *x = &unit_xt;
    for (i32 mem = 0; mem < 2; mem++) {
        for (i32 plain = 0; plain < 2; plain++) {
            unit_xinit(x);
            x->t.m.nmems = 2;
            unit_vtype(&x->t, 0, "ii:i");
            XFUNC(x, 1,
                0x00,
                0x20, 0x00, 0x20, 0x01,     // local.get 0 local.get 1
                0x20, 0x00,                 // [i32.store offset=4] local.get 0
                0x0b);                      // [i32.load offset=8]
            XM *h = unit_xmbegin(x, 1, plain);
            unit_xmstep(h, 2);
            unit_xmhook(h, XM_MEM, WOP_I32STORE, (u32)mem, 4, 2, VT_BOT);
            unit_xmstep(h, 1);
            unit_xmhook(h, XM_MEM, WOP_I32LOAD, (u32)mem, 8, 1, VT_I32);
            expect(unit_xok(unit_xmend(h, x, 1)));
            Code *c = x->codes + 1;
            expect(c->cost == 5);
            if (plain) {
                expect(unit_xcount(c, mem ? IR_I32STOREM : IR_I32STORE)==1);
                expect(unit_xcount(c, mem ? IR_I32LOADM : IR_I32LOAD)==1);
                continue;
            }
            Cell *ir = c->ir;
            if (mem) {
                expect(c->len == 9);
                expect(unit_xmx(c, 0, IR_I32STOREM, 1, 0, 0, 0, 4, 1));
                expect(unit_xmx(c, 4, IR_I32LOADM, 0, 0, 0, 0, 8, 1));
                expect(ir[8].op == IR_RETP);
                expect(c->noffmap == 4);    // a map entry at each access
                expect(c->offmap[0]==0 && c->offmap[2]==4);
            } else {
                expect(c->len == 5);
                expect(ir[0].op==IR_I32STORE && ir[1].ri.d==1);
                expect(ir[1].ri.a==0 && ir[1].ri.i==4);
                expect(ir[2].op==IR_I32LOAD && ir[3].ri.d==0);
                expect(ir[3].ri.a==0 && ir[3].ri.i==8);
                expect(ir[4].op == IR_RETP);
            }
        }
    }

    // i32.add k into the address: memory 0 fuses it (I32LOADA), memory
    // 1 keeps the add, which wraps, and the offset apart
    for (i32 mem = 0; mem < 2; mem++) {
        unit_xinit(x);
        x->t.m.nmems = 2;
        unit_vtype(&x->t, 0, "i:i");
        XFUNC(x, 1, 0x00, 0x20, 0x00, 0x41, 0x04, 0x6a, 0x0b);
        XM *h = unit_xmbegin(x, 1, 0);
        unit_xmstep(h, 3);                  // local.get 0 i32.const 4 add
        unit_xmhook(h, XM_MEM, WOP_I32LOAD, (u32)mem, 0, 1, VT_I32);
        expect(unit_xok(unit_xmend(h, x, 1)));
        Code *c = x->codes + 1;
        if (mem) {
            expect(c->ir[0].op==IR_I32ADDI && c->ir[1].ri.i==4);
            expect(unit_xmx(c, 2, IR_I32LOADM, 0, 1, 0, 0, 0, 1));
        } else {
            expect(c->ir[0].op==IR_I32LOADA && c->ir[1].ri.i==4);
        }
    }

    // Memory 0 with i64 addresses: MEMX for every access, any u64
    // offset, and two i64.stores 8 bytes apart stay two (no I64STORE2)
    for (i32 plain = 0; plain < 2; plain++) {
        unit_xinit(x);
        x->t.mems[0].flags = SWASHM_ADDR64;
        unit_vtype(&x->t, 0, "I:I");
        XFUNC(x, 1,
            0x00,
            0x20, 0x00, 0x20, 0x00,         // [i64.store offset=8]
            0x20, 0x00, 0x20, 0x00,         // [i64.store offset=0]
            0x20, 0x00,                     // [i64.load offset=2^40]
            0x0b);
        XM *h = unit_xmbegin(x, 1, plain);
        unit_xmstep(h, 2);
        unit_xmhook(h, XM_MEM, WOP_I64STORE, 0, 8, 2, VT_BOT);
        unit_xmstep(h, 2);
        unit_xmhook(h, XM_MEM, WOP_I64STORE, 0, 0, 2, VT_BOT);
        unit_xmstep(h, 1);
        unit_xmhook(h, XM_MEM, WOP_I64LOAD, 0, (u64)1<<40, 1, VT_I64);
        expect(unit_xok(unit_xmend(h, x, 1)));
        Code *c = x->codes + 1;
        expect(c->cost == 8);
        expect(unit_xcount(c, IR_I64STOREM) == 2);
        expect(unit_xcount(c, IR_I64STORE2) == 0);
        if (!plain) {
            expect(c->len == 13);
            expect(unit_xmx(c, 0, IR_I64STOREM, 0, 0, 0, 0, 8, 0));
            expect(unit_xmx(c, 4, IR_I64STOREM, 0, 0, 0, 0, 0, 0));
            expect(unit_xmx(c, 8, IR_I64LOADM, 0, 0, 0, 0, (u64)1<<40, 0));
        }
    }

    // The accumulator (§6.10 row 8f): a store of an add's result reads
    // acc on memory 0 (I32STORE_AD), never in an M form
    for (i32 mem = 0; mem < 2; mem++) {
        unit_xinit(x);
        x->t.m.nmems = 2;
        unit_vtype(&x->t, 0, "ii:");
        XFUNC(x, 1, 0x00, 0x20, 0x00, 0x20, 0x00, 0x20, 0x01, 0x6a, 0x0b);
        XM *h = unit_xmbegin(x, 1, 0);
        unit_xmstep(h, 4);                  // local.get 0 (0 + 1)
        unit_xmhook(h, XM_MEM, WOP_I32STORE, (u32)mem, 0, 2, VT_BOT);
        expect(unit_xok(unit_xmend(h, x, 1)));
        Code *c = x->codes + 1;
        expect(unit_xcell(c->ir, IR_I32ADD, 3, 0, 1, 0));
        if (mem) {
            expect(unit_xmx(c, 2, IR_I32STOREM, 3, 0, 0, 0, 0, 1));
        } else {
            expect(c->ir[2].op==IR_I32STORE_AD && c->ir[3].ri.d==3);
        }
    }
}

// v128 loads, stores and lanes off the fast path: MEMX and LANEMEMX,
// the lane in r.c as LANEMEM has it.
static void unit_xmemxsimd()
{
    XT *x = &unit_xt;
    for (i32 plain = 0; plain < 2; plain++) {
        unit_xinit(x);
        x->t.m.features |= SWASHM_F_SIMD;
        x->t.m.nmems = 2;
        x->t.mems[1].flags = SWASHM_ADDR64;
        unit_vtype(&x->t, 0, "Iv:v");
        XFUNC(x, 1,
            0x00,
            0x20, 0x00, 0x20, 0x01,         // [v128.store]
            0x20, 0x00, 0x20, 0x01,         // [v128.load8_lane 5]
            0x20, 0x00,                     // [v128.load32_zero offset=3]
            0x1a,                           // drop
            0x20, 0x00, 0x20, 0x01,         // [v128.store16_lane 1]
            0x0b);
        XM *h = unit_xmbegin(x, 1, plain);
        unit_xmstep(h, 2);
        unit_xmhook(h, XM_SIMD, WOP_V128STORE, 1, 0, 2, VT_BOT);
        unit_xmstep(h, 2);
        h->lane = 5;
        unit_xmhook(h, XM_SIMD, WOP_V128LOAD8LANE, 1, (u64)1<<40, 2,
                    VT_V128);
        unit_xmstep(h, 1);
        unit_xmhook(h, XM_SIMD, WOP_V128LOAD32ZERO, 1, 3, 1, VT_V128);
        unit_xmstep(h, 3);
        h->lane = 1;
        unit_xmhook(h, XM_SIMD, WOP_V128STORE16LANE, 1, 0, 2, VT_BOT);
        expect(unit_xok(unit_xmend(h, x, 1)));
        Code *c = x->codes + 1;
        expect(c->cost == 12);
        expect(unit_xcount(c, IR_V128STOREM) == 1);
        expect(unit_xcount(c, IR_V128LOAD8LANEM) == 1);
        expect(unit_xcount(c, IR_V128LOAD32ZEROM) == 1);
        expect(unit_xcount(c, IR_V128STORE16LANEM) == 1);
        if (!plain) {
            expect(unit_xmx(c, 0, IR_V128STOREM, 1, 0, 0, 0, 0, 1));
            expect(unit_xmx(c, 4, IR_V128LOAD8LANEM, 3, 0, 1, 5,
                            (u64)1<<40, 1));
            expect(unit_xmx(c, 8, IR_V128LOAD32ZEROM, 5, 0, 0, 0, 3, 1));
            expect(unit_xmx(c, 12, IR_V128STORE16LANEM, 0, 0, 1, 1, 0, 1));
        }
    }
}

// memory.size, grow, fill, copy and init: MEMSIZE for memory 0 of
// either address type, the 2.0 ops for memory 0 with i32 addresses
// (memory.copy: both sides), else the M forms, their fields the 2.0
// ops'.
static void unit_xmemxmisc()
{
    XT *x = &unit_xt;
    for (i32 wide = 0; wide < 2; wide++) {
        for (i32 plain = 0; plain < 2; plain++) {
            unit_xinit(x);
            x->t.m.nmems = 2;
            x->t.mems[0].flags = wide ? SWASHM_ADDR64 : 0;
            unit_vtype(&x->t, 0, "I:I");
            XFUNC(x, 1,
                0x00,
                0x1a,                       // [size 0 grow 0 size 1 grow 1]
                0x20, 0x00, 0x20, 0x00, 0x20, 0x00, // [fill 1]
                0x20, 0x00, 0x20, 0x00, 0x20, 0x00, // [copy 0 1]
                0x20, 0x00, 0x20, 0x00, 0x20, 0x00, // [copy 0 0]
                0x20, 0x00, 0x20, 0x00, 0x20, 0x00, // [init 1 1]
                0x20, 0x00, 0x20, 0x00, 0x20, 0x00, // [init 1 0]
                0x1a, 0x20, 0x00,           // drop local.get 0
                0x0b);
            XM *h = unit_xmbegin(x, 1, plain);
            ValType a0 = wide ? VT_I64 : VT_I32;
            unit_xmhook(h, XM_MISC, WOP_MEMORYSIZE, 0, 0, 0, a0);
            unit_xmhook(h, XM_MISC, WOP_MEMORYGROW, 0, 0, 1, a0);
            unit_xmhook(h, XM_MISC, WOP_MEMORYSIZE, 1, 0, 0, VT_I32);
            unit_xmhook(h, XM_MISC, WOP_MEMORYGROW, 1, 0, 1, VT_I32);
            unit_xmstep(h, 4);
            unit_xmhook(h, XM_MISC, WOP_MEMORYFILL, 1, 0, 3, VT_BOT);
            unit_xmstep(h, 3);
            unit_xmhook(h, XM_MISC, WOP_MEMORYCOPY, 0, 1, 3, VT_BOT);
            unit_xmstep(h, 3);
            unit_xmhook(h, XM_MISC, WOP_MEMORYCOPY, 0, 0, 3, VT_BOT);
            unit_xmstep(h, 3);
            unit_xmhook(h, XM_MISC, WOP_MEMORYINIT, 1, 1, 3, VT_BOT);
            unit_xmstep(h, 3);
            unit_xmhook(h, XM_MISC, WOP_MEMORYINIT, 1, 0, 3, VT_BOT);
            expect(unit_xok(unit_xmend(h, x, 1)));
            Code *c = x->codes + 1;
            expect(c->cost == 4 + 1 + 5*4 + 2);
            if (plain) {
                continue;
            }
            Cell *ir = c->ir;
            i32   i  = 0;
            expect(ir[i].op==IR_MEMSIZE && ir[i+1].ri.d==1);
            expect(ir[i+1].ri.i == 0);
            i += 2;
            expect(ir[i].op==(wide ? IR_MEMGROWM : IR_MEMGROW));
            expect(ir[i+1].ri.d==1 && ir[i+1].ri.a==1 && ir[i+1].ri.i==0);
            i += 2;
            expect(ir[i].op==IR_MEMSIZEM && ir[i+1].ri.d==2);
            expect(ir[i+1].ri.a==0 && ir[i+1].ri.i==1);
            i += 2;
            expect(ir[i].op==IR_MEMGROWM && ir[i+1].ri.d==2);
            expect(ir[i+1].ri.a==2 && ir[i+1].ri.i==1);
            i += 2;
            expect(unit_xcell(ir+i, IR_MEMFILLM, 0, 0, 0, 0));
            expect(ir[i+2].w.lo==1 && ir[i+2].w.hi==0);
            i += 3;
            expect(unit_xcell(ir+i, IR_MEMCOPYM, 0, 0, 0, 0));
            expect(ir[i+2].w.lo==0 && ir[i+2].w.hi==1);
            i += 3;
            expect(ir[i].op==(wide ? IR_MEMCOPYM : IR_MEMCOPY));
            expect(ir[i+2].w.lo==0 && ir[i+2].w.hi==0);
            i += 3;
            expect(ir[i].op==IR_MEMINITM);
            expect(ir[i+2].w.lo==1 && ir[i+2].w.hi==1);
            i += 3;
            expect(ir[i].op==(wide ? IR_MEMINITM : IR_MEMINIT));
            expect(ir[i+2].w.lo==1 && ir[i+2].w.hi==0);
            i += 3;
            expect(ir[i].op==IR_RETP && c->len==i+1);
        }
    }
}

// An i64 table takes the 64 forms, but TABLESIZE; table.copy if either
// side is i64; call_indirect and return_call_indirect CALLI64 and
// TCALLI64, then RETN.
static void unit_xmemxtable()
{
    XT *x = &unit_xt;
    for (i32 plain = 0; plain < 2; plain++) {
        unit_xinit(x);
        x->t.m.features |= SWASHM_F_TAILCALL;
        x->t.tables[0].lim.flags = SWASHM_ADDR64;
        unit_vtype(&x->t, 0, "I:i");
        XFUNC(x, 1,
            0x00,
            0x20, 0x00, 0x1a,               // [table.get 0] drop
            0x20, 0x00, 0x20, 0x00,         // [table.get 0] [table.set 0]
            0x1a,                           // [table.size 0] drop
            0xd0, 0x70, 0x20, 0x00, 0x1a,   // [table.grow 0] drop
            0x20, 0x00, 0xd0, 0x70, 0x20, 0x00, // [table.fill 0]
            0x20, 0x00, 0x20, 0x00, 0x20, 0x00, // [copy 0 1]
            0x20, 0x00, 0x20, 0x00, 0x20, 0x00, // [copy 1 0]
            0x20, 0x00, 0x20, 0x00, 0x20, 0x00, // [copy 1 1]
            0x20, 0x00, 0x20, 0x00, 0x20, 0x00, // [init 0 0]
            0x20, 0x00, 0x20, 0x00, 0x20, 0x00, // [init 1 1]
            0x20, 0x00, 0x20, 0x00,         // [call_indirect 1 0] drop
            0x1a,
            0x20, 0x00, 0x20, 0x00,         // [return_call_indirect 1 0]
            0x0b);
        XM *h = unit_xmbegin(x, 1, plain);
        unit_xmstep(h, 1);
        unit_xmhook(h, XM_MISC, WOP_TABLEGET, 0, 0, 1, VT_FUNCREF);
        unit_xmstep(h, 3);
        unit_xmhook(h, XM_MISC, WOP_TABLEGET, 0, 0, 1, VT_FUNCREF);
        unit_xmhook(h, XM_MISC, WOP_TABLESET, 0, 0, 2, VT_BOT);
        unit_xmhook(h, XM_MISC, WOP_TABLESIZE, 0, 0, 0, VT_I64);
        unit_xmstep(h, 3);
        unit_xmhook(h, XM_MISC, WOP_TABLEGROW, 0, 0, 2, VT_I64);
        unit_xmstep(h, 4);
        unit_xmhook(h, XM_MISC, WOP_TABLEFILL, 0, 0, 3, VT_BOT);
        i32 copies[][2] = {{0, 1}, {1, 0}, {1, 1}};
        for (i32 k = 0; k < 3; k++) {
            unit_xmstep(h, 3);
            unit_xmhook(h, XM_MISC, WOP_TABLECOPY, (u32)copies[k][0],
                        (u32)copies[k][1], 3, VT_BOT);
        }
        unit_xmstep(h, 3);
        unit_xmhook(h, XM_MISC, WOP_TABLEINIT, 0, 0, 3, VT_BOT);
        unit_xmstep(h, 3);
        unit_xmhook(h, XM_MISC, WOP_TABLEINIT, 1, 1, 3, VT_BOT);
        unit_xmstep(h, 2);
        unit_xmhook(h, XM_CALL, WOP_CALLINDIRECT, 1, 0, 2, VT_I32);
        unit_xmstep(h, 3);
        unit_xmhook(h, XM_CALL, WOP_RETURNCALLINDIRECT, 1, 0, 2, VT_BOT);
        expect(unit_xok(unit_xmend(h, x, 1)));
        Code *c = x->codes + 1;
        expect(unit_xcount(c, IR_TABLEGET64) == 2);
        expect(unit_xcount(c, IR_TABLESET64) == 1);
        expect(unit_xcount(c, IR_TABLESIZE) == 1);
        expect(unit_xcount(c, IR_TABLEGROW64) == 1);
        expect(unit_xcount(c, IR_TABLEFILL64) == 1);
        expect(unit_xcount(c, IR_TABLECOPY64) == 2);
        expect(unit_xcount(c, IR_TABLECOPY) == 1);
        expect(unit_xcount(c, IR_TABLEINIT64) == 1);
        expect(unit_xcount(c, IR_TABLEINIT) == 1);
        expect(unit_xcount(c, IR_CALLI64) == 1);
        expect(unit_xcount(c, IR_TCALLI64) == 1);
        expect(unit_xcount(c, IR_CALLI)+unit_xcount(c, IR_TCALLI) == 0);
        i32 at = unit_xmfind(c, IR_TCALLI64, 0);
        expect(at>=0 && c->ir[at+2].w.lo==1 && c->ir[at+2].w.hi==0);
        expect(unit_xcell(c->ir+at+3, IR_RETN, 0, c->ir[at+1].r.d, 1, 0));
        expect(c->ir[unit_xmfind(c, IR_TABLECOPY, 0)+2].w.lo == 1);
        expect(c->ir[unit_xmfind(c, IR_TABLEINIT64, 0)+2].w.hi == 0);
        if (!plain) {
            i32 s = unit_xmfind(c, IR_TABLESET64, 0);
            expect(s>=0 && c->ir[s+1].ri.d==2 && c->ir[s+1].ri.a==0);
            i32 g = unit_xmfind(c, IR_TABLEGROW64, 0);
            expect(unit_xcell(c->ir+g, IR_TABLEGROW64, 1, 1, 0, 0));
        }
    }
}

static void unit_xmemx()
{
    unit_xmemxscalar();
    unit_xmemxsimd();
    unit_xmemxmisc();
    unit_xmemxtable();
}

// M9 (§11.6): call_ref, return_call_ref, br_on_null, br_on_non_null and
// ref.as_non_null through their hooks, until the validator has them. A
// reference here is a function index + 1 (unit_xexec). Each body runs
// in both modes on every case: the same status, result and fuel.

struct XRefCase {
    u64 args[3];
    i32 status;
    u64 result;
};

// Run function 1, the last translated, on each case; rec[k] keeps case
// k's fuel, which the other mode's run must match.
static void unit_xrefrun(XT *x, XRefCase *cs, i32 n, i32 nargs, u64 *rec,
                         b32 plain)
{
    for (i32 k = 0; k < n; k++) {
        i32 status = unit_xcall(x, 1, cs[k].args, nargs, 0);
        expect(status == cs[k].status);
        expect(status || unit_xr.stack[0]==cs[k].result);
        if (plain) {
            expect(unit_xr.fuel == rec[k]);
        }
        rec[k] = unit_xr.fuel;
    }
}

// call_ref: f(r, n) = n ? f(r, n-1) + 2 : 100, the arguments and the
// reference aliases of the locals (CALLR's r.a local 0), materialized
// in plain mode. return_call_ref: g(r, n, a) = n ? g(r, n-1, a+3) : a,
// TCALLR then RETN base, R.
static void unit_xrefcall()
{
    XT *x = &unit_xt;
    XRefCase cs[] = {
        {{2, 5, 0}, 0, 110},
        {{2, 0, 0}, 0, 100},
        {{0, 0, 0}, 0, 100},
        {{0, 3, 0}, SWASHM_TRAP_NULLFUNC, 0},
    };
    u64 rec[4] = {};
    for (i32 plain = 0; plain < 2; plain++) {
        unit_xinit(x);
        unit_vtype(&x->t, 0, "ri:i");
        XFUNC(x, 1,
            0x00,
            0x20, 0x01,                     // local.get 1
            0x04, 0x7f,                     // if (result i32)
            0x20, 0x00,                     //   local.get 0
            0x20, 0x01, 0x41, 0x7f, 0x6a,   //   local.get 1 i32.const -1 add
            0x20, 0x00,                     //   local.get 0 [call_ref 0]
            0x41, 0x02, 0x6a,               //   i32.const 2 i32.add
            0x05,                           // else
            0x41, 0xe4, 0x00,               //   i32.const 100
            0x0b,                           // end
            0x0b);
        XM *h = unit_xmbegin(x, 1, plain);
        unit_xmstep(h, 7);
        unit_xmhook(h, XM_CALL, WOP_CALLREF, 0, 0, 3, VT_I32);
        expect(unit_xok(unit_xmend(h, x, 1)));
        Code *c  = x->codes + 1;
        i32   at = unit_xmfind(c, IR_CALLR, 0);
        expect(at>=0 && unit_xcount(c, IR_CALLR)==1);
        expect(c->ir[at+2].w.lo==0 && c->ir[at+2].w.hi==0);
        expect(c->ir[at+1].r.d==2 && c->ir[at+1].r.a==(plain ? 4 : 0));
        unit_xrefrun(x, cs, countof(cs), 2, rec, plain);
    }

    XRefCase ts[] = {
        {{2, 4, 1}, 0, 13},
        {{2, 0, 7}, 0, 7},
        {{0, 2, 1}, SWASHM_TRAP_NULLFUNC, 0},
    };
    for (i32 plain = 0; plain < 2; plain++) {
        unit_xinit(x);
        x->t.m.features |= SWASHM_F_TAILCALL;
        unit_vtype(&x->t, 0, "rii:i");
        XFUNC(x, 1,
            0x00,
            0x20, 0x01,                     // local.get 1
            0x04, 0x40,                     // if
            0x20, 0x00,                     //   local.get 0
            0x20, 0x01, 0x41, 0x7f, 0x6a,   //   local.get 1 i32.const -1 add
            0x20, 0x02, 0x41, 0x03, 0x6a,   //   local.get 2 i32.const 3 add
            0x20, 0x00,                     //   local.get 0
            0x0b,                           //   [return_call_ref 0] end
            0x20, 0x02,                     // local.get 2
            0x0b);
        XM *h = unit_xmbegin(x, 1, plain);
        unit_xmstep(h, 10);
        unit_xmhook(h, XM_CALL, WOP_RETURNCALLREF, 0, 0, 4, VT_BOT);
        expect(unit_xok(unit_xmend(h, x, 1)));
        Code *c  = x->codes + 1;
        i32   at = unit_xmfind(c, IR_TCALLR, 0);
        expect(at>=0 && unit_xcount(c, IR_TCALLR)==1);
        expect(c->ir[at+1].r.d==3 && c->ir[at+1].r.a==(plain ? 6 : 0));
        expect(unit_xcell(c->ir+at+3, IR_RETN, 0, 3, 1, 0));
        unit_xrefrun(x, ts, countof(ts), 3, rec, plain);
    }
}

// br_on_null and br_on_non_null: BRNULL and BRNONNULL where values move,
// else BRZ64 and BRNZ64; the fall path keeps br_on_null's reference and
// the values below it in place. Plain mode copies the locals to their
// home slots, so where the optimized IR moves values it may not.
static void unit_xrefbr()
{
    XT *x = &unit_xt;
    struct {
        u8         *body;
        iz          len;
        char const *sig;
        i32         steps, wop, depth, npop, op[2];
        XRefCase    cs[2];
    } bs[5];
    static u8 b0[] = {                      // value or value + 1000
        0x00,
        0x02, 0x7f,                         // block (result i32)
        0x20, 0x01,                         //   local.get 1
        0x20, 0x00,                         //   local.get 0 [br_on_null 0]
        0x1a,                               //   drop
        0x41, 0xe8, 0x07, 0x6a,             //   i32.const 1000 i32.add
        0x0b,                               // end
        0x0b,
    };
    static u8 b1[] = {                      // 0 if null, else 1
        0x00,
        0x02, 0x40,                         // block
        0x20, 0x00,                         //   local.get 0 [br_on_null 0]
        0x1a,                               //   drop
        0x41, 0x01, 0x0f,                   //   i32.const 1 return
        0x0b,                               // end
        0x41, 0x00,                         // i32.const 0
        0x0b,
    };
    static u8 b2[] = {                      // ref.is_null, by the label
        0x00,
        0x02, 0x70,                         // block (result funcref)
        0x20, 0x00,                         //   local.get 0 [br_on_non_null 0]
        0xd0, 0x70,                         //   ref.null func
        0x0b,                               // end
        0xd1,                               // ref.is_null
        0x0b,
    };
    static u8 b3[] = {                      // value, or 9 + 1 if null
        0x00,
        0x02, 0x03,                         // block (type 3: [i32 funcref])
        0x41, 0x09,                         //   i32.const 9
        0x02, 0x40,                         //   block
        0x20, 0x01,                         //     local.get 1
        0x20, 0x00,                         //     local.get 0
        0x1a,                               //     [br_on_non_null 1] drop
        0x0b,                               //   end
        0xd0, 0x70,                         //   ref.null func
        0x0b,                               // end
        0xd1, 0x6a,                         // ref.is_null i32.add
        0x0b,
    };
    static u8 b4[] = {                      // once more after a null
        0x00,
        0x03, 0x40,                         // loop
        0x20, 0x01, 0x41, 0x01, 0x6a,       //   local.get 1 i32.const 1 add
        0x21, 0x01,                         //   local.set 1
        0x20, 0x00,                         //   local.get 0
        0xd2, 0x02, 0x21, 0x00,             //   ref.func 2 local.set 0
        0x1a,                               //   [br_on_null 0] drop
        0x0b,                               // end
        0x20, 0x01,                         // local.get 1
        0x0b,
    };
    bs[0] = {b0, countof(b0), "ri:i", 3, WOP_BRONNULL, 0, 0,
             {IR_BRNULL, IR_BRZ64}, {{{0, 5}, 0, 5}, {{2, 5}, 0, 1005}}};
    bs[1] = {b1, countof(b1), "r:i", 2, WOP_BRONNULL, 0, 0,
             {IR_BRZ64, IR_BRZ64}, {{{0}, 0, 0}, {{2}, 0, 1}}};
    bs[2] = {b2, countof(b2), "r:i", 2, WOP_BRONNONNULL, 0, 1,
             {IR_BRNONNULL, IR_BRNZ64}, {{{0}, 0, 1}, {{2}, 0, 0}}};
    bs[3] = {b3, countof(b3), "ri:i", 5, WOP_BRONNONNULL, 1, 1,
             {IR_BRNONNULL, IR_BRNONNULL},
             {{{0, 7}, 0, 10}, {{2, 7}, 0, 7}}};
    bs[4] = {b4, countof(b4), "ri:i", 8, WOP_BRONNULL, 0, 0,
             {IR_BRZ64, IR_BRZ64}, {{{0, 5}, 0, 7}, {{2, 5}, 0, 6}}};
    for (i32 b = 0; b < countof(bs); b++) {
        u64 rec[2] = {};
        for (i32 plain = 0; plain < 2; plain++) {
            unit_xinit(x);
            unit_vtype(&x->t, 0, bs[b].sig);
            unit_vtype(&x->t, 3, ":ir");
            x->bodies[1] = bs[b].body;
            x->lens[1]   = bs[b].len;
            XM *h = unit_xmbegin(x, 1, plain);
            unit_xmstep(h, bs[b].steps);
            unit_xmhook(h, XM_BR, bs[b].wop, (u32)bs[b].depth, 0,
                        bs[b].npop, VT_BOT);
            expect(unit_xok(unit_xmend(h, x, 1)));
            Code *c  = x->codes + 1;
            i32   op = bs[b].op[plain];
            i32   at = unit_xmfind(c, op, 0);
            expect(at >= 0);
            if (op==IR_BRNULL || op==IR_BRNONNULL) {
                expect(c->ir[at+1].r.b == (b==3 ? 2 : 1));
            }
            unit_xrefrun(x, bs[b].cs, 2, 2, rec, plain);
        }
    }
}

// ref.as_non_null: REFASNN on the operand where it is, a local's alias
// in the optimized IR; null traps NULLREF.
static void unit_xrefasnn()
{
    XT *x = &unit_xt;
    XRefCase cs[] = {
        {{2}, 0, 0},
        {{(u64)1<<40}, 0, 0},
        {{0}, SWASHM_TRAP_NULLREF, 0},
    };
    u64 rec[3] = {};
    for (i32 plain = 0; plain < 2; plain++) {
        unit_xinit(x);
        unit_vtype(&x->t, 0, "r:i");
        XFUNC(x, 1,
            0x00,
            0x20, 0x00,                     // local.get 0 [ref.as_non_null]
            0xd1,                           // ref.is_null
            0x0b);
        XM *h = unit_xmbegin(x, 1, plain);
        unit_xmstep(h, 1);
        unit_xmhook(h, XM_SIMPLE, WOP_REFASNONNULL, 0, 0, 1, VT_FUNCREF);
        expect(unit_xok(unit_xmend(h, x, 1)));
        Code *c  = x->codes + 1;
        i32   at = unit_xmfind(c, IR_REFASNN, 0);
        expect(at>=0 && unit_xcell(c->ir+at, IR_REFASNN, 0, (u16)plain, 0, 0));
        unit_xrefrun(x, cs, countof(cs), 1, rec, plain);
    }
}

static void unit_xref()
{
    unit_xrefcall();
    unit_xrefbr();
    unit_xrefasnn();
}

// Exception handling (M10): each body in unit_vexninit's module,
// translated in both modes, verified, and its tables inspected.
static Code *unit_xexnload(XT *x, b32 plain)
{
    x->plain = plain;
    Err e = unit_xload(x);
    expect(unit_xok(e));
    if (!unit_xok(e)) {
        fprintf(stderr, "unit_xexn: %d \"%.*s\" at %d\n", e.status,
                (int)e.message.len, (char *)e.message.data, (int)e.offset);
        return 0;
    }
    expect(unit_xcheck(x->codes + 1));
    return x->codes + 1;
}

static b32 unit_xmapis(Code *c, i32 i, i32 cell, i32 top)
{
    return i<c->nrefmaps && c->refmaps[i].cell==cell &&
           c->refmaps[i].top==top;
}

// The words a Code's maps cover, summed: what collections scan of its
// frames, which plain and optimized translations must agree on.
static i32 unit_xmapwords(Code *c)
{
    i32 n = 0;
    for (i32 i = 0; i < c->nrefmaps; i++) {
        for (i32 j = c->refmaps[i].top; j >= 0; j = c->refnodes[j].up) {
            n += c->refnodes[j].n;
        }
    }
    return n;
}

static void unit_xexn()
{
    XT *x = &unit_xt;
    i32 words[2][3] = {};
    for (b32 plain = 0; plain < 2; plain++) {
        // A caught throw: the range covers THROW, the clause lands after
        unit_xinit(x);
        unit_vexninit(&x->t);
        XFUNC(x, 1, 0x00, 0x02,0x40, 0x1f,0x40,0x01, 0x02,0x00,
              0x08,0x00, 0x0b, 0x0b, 0x0b);
        Code *c = unit_xexnload(x, plain);
        if (c) {
            expect(c->ncatches==1 && c->nclauses==1 && !c->nrefnodes &&
                   !c->nrefmaps && !c->nreflocals);
            Catch k = c->catches[0];
            expect(k.start==0 && k.end==2 && k.parent==-1 && !k.clause &&
                   k.nclauses==1);
            expect(c->ir[0].op==IR_THROW && c->ir[1].ri.d==0 &&
                   !c->ir[1].ri.i);
            Clause q = c->clauses[0];
            expect(q.kind==CL_CATCHALL && !q.tag && q.br.br.disp==2 &&
                   !q.br.br.x);
        }

        // A loop's clause is backward and costs its chain; an empty
        // range's 0 becomes 1
        unit_xinit(x);
        unit_vexninit(&x->t);
        XFUNC(x, 1, 0x00, 0x03,0x40, 0x1f,0x40,0x01, 0x02,0x00,
              0x41,0x01, 0x1a, 0x08,0x00, 0x0b, 0x0b, 0x0b);
        c = unit_xexnload(x, plain);
        if (c) {
            Clause q = c->clauses[0];
            expect(q.br.br.disp==0 && q.br.br.cost==3);
        }
        unit_xinit(x);
        unit_vexninit(&x->t);
        XFUNC(x, 1, 0x00, 0x03,0x40, 0x1f,0x40,0x01, 0x02,0x00, 0x0b,
              0x0b, 0x0b);
        c = unit_xexnload(x, plain);
        if (c) {
            Catch  k = c->catches[0];
            Clause q = c->clauses[0];
            expect(k.start==0 && k.end==0);
            expect(q.br.br.disp==0 && q.br.br.cost==1);
        }

        // Nested: the inner entry's parent, and labels outside each;
        // a catch's values at its label's base
        unit_xinit(x);
        unit_vexninit(&x->t);
        XFUNC(x, 1, 0x00, 0x41,0x07, 0x02,0x7f, 0x1f,0x40,0x01,
              0x02,0x01, 0x1f,0x40,0x01, 0x00,0x01,0x01, 0x41,0x05,
              0x08,0x01, 0x0b, 0x0b, 0x41,0x00, 0x0b, 0x1a, 0x1a, 0x0b);
        c = unit_xexnload(x, plain);
        if (c) {
            expect(c->ncatches==2 && c->nclauses==2);
            expect(c->catches[0].parent==-1 && c->catches[1].parent==0);
            expect(c->catches[1].clause==1 &&
                   c->catches[0].start<=c->catches[1].start &&
                   c->catches[1].end<=c->catches[0].end);
            Clause q = c->clauses[1];
            expect(q.kind==CL_CATCH && q.tag==1 && q.br.br.x==1);
        }

        // A try_table's params go home before its range
        unit_xinit(x);
        unit_vexninit(&x->t);
        XFUNC(x, 1, 0x01,0x01,0x7f, 0x20,0x00, 0x1f,0x07,0x00, 0x1a,
              0x0b, 0x0b);
        c = unit_xexnload(x, plain);
        if (c) {
            expect(c->ncatches==1 && c->catches[0].start==2 &&
                   c->ir[0].op==IR_COPY);
        }

        // An exnref local: copied, never aliased, then THROWREF; the
        // temp's node and the map at the throw
        unit_xinit(x);
        unit_vexninit(&x->t);
        XFUNC(x, 1, 0x01,0x01,0x69, 0x20,0x00, 0x0a, 0x0b);
        c = unit_xexnload(x, plain);
        if (c) {
            expect(c->nreflocals==1 && !c->reflocals[0].slot &&
                   c->reflocals[0].n==1);
            expect(c->ir[0].op==IR_COPY && c->ir[1].r.d==1 &&
                   !c->ir[1].r.a);
            expect(c->ir[2].op==IR_THROWREF && c->ir[3].r.a==1);
            expect(c->nrefnodes==1 && c->refnodes[0].slot==1 &&
                   c->refnodes[0].n==1 && c->refnodes[0].up==-1);
            expect(c->nrefmaps==1 && unit_xmapis(c, 0, 2, 0));
        }

        // local.tee of an exnref keeps it home; local.set may retarget
        unit_xinit(x);
        unit_vexninit(&x->t);
        XFUNC(x, 1, 0x01,0x02,0x69, 0x20,0x00, 0x22,0x01, 0x21,0x00,
              0x20,0x01, 0x0a, 0x0b);
        c = unit_xexnload(x, plain);
        if (c) {
            expect(c->nreflocals==1 && !c->reflocals[0].slot &&
                   c->reflocals[0].n==2);
            expect(unit_xcount(c, IR_THROWREF) == 1);
        }

        // The result is home whatever local.tee took: a nullexnref
        // local's alias goes there first, where plain mode has it anyway
        unit_xinit(x);
        unit_vexninit(&x->t);
        XFUNC(x, 1, 0x02, 0x01,0x74, 0x01,0x69, 0x20,0x00, 0x22,0x01,
              0x0a, 0x0b);
        c = unit_xexnload(x, plain);
        if (c) {
            expect(c->ir[0].op==IR_COPY && c->ir[1].r.d==2 &&
                   !c->ir[1].r.a);
            expect(c->ir[2].op==IR_COPY && c->ir[3].r.d==1 &&
                   c->ir[3].r.a==2);
            expect(c->ir[4].op==IR_THROWREF && c->ir[5].r.a==2);
            expect(c->nrefnodes==1 && c->refnodes[0].slot==2 &&
                   c->refnodes[0].n==1);
            expect(c->nrefmaps==1 && unit_xmapis(c, 0, 4, 0));
        }

        // Calls returning exnrefs: maps at each call's start and return
        // cell, the earlier ones empty, filled in at the first node
        unit_xinit(x);
        unit_vexninit(&x->t);
        x->t.functypes[1] = 26;
        x->t.functypes[2] = 26;
        XFUNC(x, 1, 0x00, 0x10,0x02, 0x10,0x02, 0x1a, 0x0b);
        c = unit_xexnload(x, plain);
        if (c) {
            expect(c->ir[0].op==IR_CALL && c->ir[3].op==IR_CALL);
            expect(c->nrefnodes==2 && c->refnodes[1].up==0);
            expect(c->nrefmaps==3 && unit_xmapis(c, 0, 0, -1) &&
                   unit_xmapis(c, 1, 3, 0) && unit_xmapis(c, 2, 6, 1));
        }
        unit_xinit(x);
        unit_vexninit(&x->t);
        x->t.functypes[2] = 26;
        XFUNC(x, 1, 0x00, 0x41,0x00, 0x04,0x40, 0x0b, 0x10,0x02, 0x1a,
              0x10,0x02, 0x1a, 0x0b);
        c = unit_xexnload(x, plain);
        if (c) {                        // a map at every pause point;
            expect(c->nrefnodes == 1);  //   the second result repeats
                                        //   the first's node, reused
            for (i32 i = 0, m = 0; i < c->len; i += unit_xlen(c, i)) {
                u32 f = irinfo[c->ir[i].op].flags;
                if (f & PAUSES) {
                    for (; m<c->nrefmaps && c->refmaps[m].cell<i; m++) {}
                    expect(m<c->nrefmaps && c->refmaps[m].cell==i);
                }
            }
        }

        // Reflocals are spans (§5.5): one over every traced param, a
        // gap among them included, then runs of traced declared locals
        unit_xinit(x);
        unit_vexninit(&x->t);
        unit_vtype(&x->t, 0, "xix:");
        XFUNC(x, 1, 0x03, 0x01,0x69, 0x01,0x7f, 0x02,0x69, 0x0b);
        c = unit_xexnload(x, plain);
        if (c) {
            expect(c->nreflocals == 2);
            expect(c->reflocals[0].slot==0 && c->reflocals[0].n==4);
            expect(c->reflocals[1].slot==5 && c->reflocals[1].n==2);
        }

        // A call's traced results are one node, spanning an untraced
        // one; a pop into a node a map names shrinks a copy, and the
        // next call, whose map has fewer than the return cell's, gets
        // another cell; its results start a node over the copy
        unit_xinit(x);
        unit_vexninit(&x->t);
        unit_vtype(&x->t, 26, ":xixx");
        x->t.functypes[2] = 26;
        XFUNC(x, 1, 0x00, 0x10,0x02, 0x1a, 0x1a, 0x10,0x02, 0x1a, 0x1a,
              0x1a, 0x1a, 0x1a, 0x1a, 0x0b);
        c = unit_xexnload(x, plain);
        if (c) {
            expect(c->ir[0].op==IR_CALL && c->ir[3].op==IR_COPY &&
                   c->ir[5].op==IR_CALL);
            expect(c->nrefnodes == 3);
            RefNode *n = c->refnodes;
            expect(n[0].slot==0 && n[0].n==4 && n[0].up==-1);
            expect(n[1].slot==0 && n[1].n==2 && n[1].up==-1);
            expect(n[2].slot==2 && n[2].n==4 && n[2].up==1);
            expect(c->nrefmaps==4 && unit_xmapis(c, 0, 0, -1) &&
                   unit_xmapis(c, 1, 3, 0) && unit_xmapis(c, 2, 5, 1) &&
                   unit_xmapis(c, 3, 8, 2));
        }

        // ref.null exn gets a node, in both modes alike (M10 fix round
        // v1: plain's temp had one and optimized's pending constant
        // none, so collection fuel differed)
        unit_xinit(x);
        unit_vexninit(&x->t);
        XFUNC(x, 1, 0x00, 0xd0,0x69, 0x0a, 0x0b);
        c = unit_xexnload(x, plain);
        if (c) {
            expect(c->nrefnodes==1 && !c->refnodes[0].slot &&
                   c->refnodes[0].n==1);
            expect(c->nrefmaps==1 && !c->refmaps[0].top);
            words[plain][0] = unit_xmapwords(c);
        }

        // A loop's traced param gets a node as it opens, whatever it
        // entered as, nullexnref or ref.null exn over an i32: its label's
        // edges and landings write it with no push to follow (VX-1)
        unit_xinit(x);
        unit_vexninit(&x->t);
        XFUNC(x, 1, 0x00, 0xd0,0x74, 0x03,0x18, 0x0a, 0x0b, 0x0b);
        c = unit_xexnload(x, plain);
        if (c) {
            expect(c->nrefnodes==1 && !c->refnodes[0].slot &&
                   c->refnodes[0].n==1);
            expect(c->nrefmaps==1 && !c->refmaps[0].top);
            words[plain][1] = unit_xmapwords(c);
        }
        unit_xinit(x);
        unit_vexninit(&x->t);
        XFUNC(x, 1, 0x00, 0x41,0x00, 0xd0,0x69, 0x03,0x18, 0x0a, 0x0b,
              0x1a, 0x0b);
        c = unit_xexnload(x, plain);
        if (c) {
            i32 i = 0;
            while (i<c->len && c->ir[i].op!=IR_THROWREF) {
                i += unit_xlen(c, i);
            }
            i32 m = 0;
            for (; m<c->nrefmaps && c->refmaps[m].cell!=i; m++) {}
            expect(m < c->nrefmaps);
            i32 top = m<c->nrefmaps ? c->refmaps[m].top : -1;
            expect(top>=0 && c->refnodes[top].slot==1 &&
                   c->refnodes[top].n==1);
            words[plain][2] = unit_xmapwords(c);
        }
    }
    for (i32 i = 0; i < 3; i++) {
        expect(words[0][i] == words[1][i]);
    }
    unit_xinit(x);
}

// What a collection counts at cell, by c's map there: -1 without one.
static i32 unit_xmapcount(Code *c, i32 cell)
{
    for (i32 i = 0; i < c->nrefmaps; i++) {
        if (c->refmaps[i].cell == cell) {
            i32 n = 0;
            for (i32 j = c->refmaps[i].top; j >= 0; j = c->refnodes[j].up) {
                n += c->refnodes[j].n;
            }
            return c->gc ? c->gc->mapwasm[i] : n;
        }
    }
    return -1;
}

// The same at every pause point of c in IR order, into w: each CHARGES
// or CALLS op's start, and each call's return cell. Returns how many.
static i32 unit_xmapcounts(Code *c, i32 *w, i32 cap)
{
    i32 n = 0;
    for (i32 i = 0; i<c->len && unit_xlen(c, i) && n+2<=cap;
         i += unit_xlen(c, i)) {
        u32 flags = irinfo[c->ir[i].op].flags;
        if (flags & (CHARGES|CALLS)) {
            w[n++] = unit_xmapcount(c, i);
        }
        if ((flags & CALLS) && !(flags & TERMINATOR)) {
            w[n++] = unit_xmapcount(c, i + unit_xlen(c, i));
        }
    }
    return n;
}

// An exnref waits below a call and is dropped after it. The return
// cell's map must count it, for a collection while the callee runs,
// whatever the next instruction puts there: each body goes on with one
// that charges, or that fuses into an op before it, in the optimized
// translation at the return cell (xrefsplit, xrefclash). Both
// translations count the same at every pause point, with GC and without.
static void unit_xexnret()
{
    static u8 const next[][10] = {      // after its length
        {4, 0x20,0x00, 0x0d,0x00},                  // br_if on a local
        {7, 0x20,0x00, 0x20,0x01, 0x48, 0x0d,0x00}, // a compare fuses
        {8, 0x20,0x00, 0x20,0x01, 0x48, 0x45,       // under an eqz
            0x0d,0x00},
        {9, 0x20,0x00, 0x41,0x7f, 0x6a, 0x22,0x00,  // BRADDNEI: an add
            0x0d,0x00},
        {9, 0x02,0x40, 0x20,0x00, 0x21,0x01,        // BRCOPY: a copy
            0x0c,0x00, 0x0b},
        {2, 0x10,0x02},                             // a call
        {2, 0x08,0x00},                             // a throw
    };
    XT *x = &unit_xt;
    for (i32 i = 0; i < 2*countof(next); i++) {
        u8 const *s = next[i/2];
        i32 w[2][16];
        i32 n[2] = {};
        for (b32 plain = 0; plain < 2; plain++) {
            unit_xinit(x);
            unit_vexninit(&x->t);
            x->t.m.features |= i&1 ? SWASHM_F_GC : 0;
            x->t.functypes[1] = 0;
            x->t.functypes[2] = 0;
            u8  body[32] = {0x01,0x02,0x7f, 0xd0,0x69, 0x10,0x02, 0x1a};
            i32 len      = 8;
            for (i32 k = 1; k <= s[0]; k++) {
                body[len++] = s[k];
            }
            body[len++] = 0x0b;
            x->bodies[1] = body;
            x->lens[1]   = len;
            Code *c = unit_xexnload(x, plain);
            if (c) {
                i32 at = unit_xmfind(c, IR_CALL, 0);
                expect(!c->gc == !(i&1));
                expect(at>=0 && unit_xmapcount(c, at+unit_xlen(c, at))==1);
                n[plain] = unit_xmapcounts(c, w[plain], countof(w[0]));
            }
        }
        expect(n[0]>=3 && n[0]==n[1]);
        for (i32 k = 0; k<n[0] && k<n[1]; k++) {
            expect(w[0][k] == w[1][k]);
        }
    }
    unit_xinit(x);
}

// The traced tables' amplified shapes within §5.5's perm row, loaded at
// exactly the documented perm and scratch: many traced locals from one
// local entry, a call's many traced results pushed again and again,
// and a type of alternating traced params shared by many functions, the
// latter two with untraced values between (the gate's M10 r0 repros).
enum { UX_LOCALS, UX_RESULTS, UX_PARAMS };

static UnitMod unit_xexnshape(i32 shape, i32 n, i32 k)
{
    UnitMod b = {};
    b.buf = unitbuf;
    b.cap = countof(unitbuf);
    for (i32 i = 0; i < 8; i++) {
        umbyte(&b, (u8)WASMHDR[i]);
    }
    switch (shape) {
    case UX_LOCALS: {
        umvec(&b, 1, 1, "\x60\x00\x00", 3);
        umvec(&b, 3, 1, "\x00", 1);
        umbegin(&b, 10);
        umbyte(&b, 1);
        iz at = b.len;
        umbyte(&b, 0);              // body size, patched
        umbyte(&b, 1);
        umu32(&b, (u32)n);
        umbyte(&b, 0x69);
        umbyte(&b, 0x0b);
        b.buf[at] = (u8)(b.len - at - 1);
        umend(&b);
    } break;
    case UX_RESULTS:                // f: () -> r^n, g: r^n -> r^n, h: f's
        umbegin(&b, 1);
        umbyte(&b, 2);
        for (i32 t = 0; t < 2; t++) {
            umbyte(&b, 0x60);
            umu32(&b, (u32)(t ? n : 0));
            for (i32 i = 0; t && i < n; i++) {
                umbyte(&b, i%2 ? 0x7f : 0x69);
            }
            umu32(&b, (u32)n);
            for (i32 i = 0; i < n; i++) {
                umbyte(&b, i%2 ? 0x7f : 0x69);
            }
        }
        umend(&b);
        umvec(&b, 3, 3, "\x00", 1);
        b.buf[b.len-2] = 1;         // f, g, h: types 0, 1, 0
        umbegin(&b, 10);
        umbyte(&b, 3);
        for (i32 i = 0; i < 2; i++) {
            umbyte(&b, 3);
            umbyte(&b, 0);
            umbyte(&b, 0x00);
            umbyte(&b, 0x0b);
        }
        umu32(&b, (u32)(4 + 2*k));
        umbyte(&b, 0);
        umbyte(&b, 0x10);
        umbyte(&b, 0);
        for (i32 i = 0; i < k; i++) {
            umbyte(&b, 0x10);
            umbyte(&b, 1);
        }
        umbyte(&b, 0x0b);
        umend(&b);
        break;
    case UX_PARAMS:                 // k functions of (exnref i32)^n -> ()
        umbegin(&b, 1);
        umbyte(&b, 1);
        umbyte(&b, 0x60);
        umu32(&b, (u32)(2*n));
        for (i32 i = 0; i < n; i++) {
            umbyte(&b, 0x69);
            umbyte(&b, 0x7f);
        }
        umbyte(&b, 0);
        umend(&b);
        umbegin(&b, 3);
        umu32(&b, (u32)k);
        for (i32 i = 0; i < k; i++) {
            umbyte(&b, 0);
        }
        umend(&b);
        umvec(&b, 10, k, "\x02\x00\x0b", 3);
        break;
    }
    return b;
}

static void unit_xexnperm()
{
    struct { i32 shape, n, k; } cases[] = {
        {UX_LOCALS,  40000, 0},
        {UX_LOCALS,  SWASHM_MAXLOCALS, 0},
        {UX_RESULTS, 1000,  100},
        {UX_PARAMS,  250,   1000},
    };
    for (i32 i = 0; i < countof(cases); i++) {
        UnitMod b = unit_xexnshape(cases[i].shape, cases[i].n, cases[i].k);
        expect(b.len < b.cap);
        iz pcap = SWASHM_LOAD_PERM_PER_BYTE*b.len + SWASHM_LOAD_PERM_FIXED;
        iz scap = SWASHM_LOAD_SCRATCH_PER_BYTE*b.len +
                  SWASHM_LOAD_SCRATCH_FIXED;
        expect(pcap+scap <= countof(unit_vmem));
        swashm_Arena      perm    = {unit_vmem, unit_vmem+pcap};
        swashm_Arena      scratch = {unit_vmem+pcap, unit_vmem+pcap+scap};
        swashm_LoadConfig conf    = {SWASHM_F_V3, 0};
        swashm_Load r = swashm_load(&perm, scratch,
                                    swashm_Str{b.buf, b.len}, &conf);
        expect(unitverdict(r, SWASHM_OK, ""));
        if (r.status) {
            fprintf(stderr, "unit_xexnperm: case %d, %d \"%.*s\"\n",
                    (int)i, r.status, (int)r.message.len,
                    (char *)r.message.data);
        }
        if (r.module) {
            Code *c = r.module->codes + (cases[i].shape==UX_RESULTS ? 2 : 0);
            switch (cases[i].shape) {
            case UX_LOCALS:
                expect(c->nreflocals==1 && c->reflocals[0].n==cases[i].n);
                break;
            case UX_RESULTS:
                expect(c->nrefnodes <= 2*(cases[i].k + 1));
                break;
            case UX_PARAMS:
                expect(c->nreflocals==1 && !c->reflocals[0].slot &&
                       c->reflocals[0].n==2*cases[i].n-1);
                break;
            }
        }
    }
}

// codeat for every cell of a module's IR, those between two functions'
// and around them all too, with and without codeindex's table, functions
// of about one size or one much longer than the rest.
static void unit_codeindex()
{
    static i32 const nfuncs[] = {1, 2, 7, 8, 9, 100, 1000};
    for (i32 i = 0; i < 2*countof(nfuncs); i++) {
        i32     n = nfuncs[i/2];
        UnitMod b = {};
        b.buf = unitbuf;
        b.cap = countof(unitbuf);
        for (i32 k = 0; k < 8; k++) {
            umbyte(&b, (u8)WASMHDR[k]);
        }
        umvec(&b, 1, 1, "\x60\x01\x7f\x00", 4);
        umvec(&b, 3, n, "\x00", 1);
        umbegin(&b, 10);
        umu32(&b, (u32)n);
        for (i32 f = 0; f < n; f++) {
            i32 k = i&1 && f==n/2 ? 3000 : f*7%11;
            umu32(&b, (u32)(2 + 4*k));
            umbyte(&b, 0);
            for (; k; k--) {                // local.get 0  i32.eqz  drop
                umbyte(&b, 0x20);
                umbyte(&b, 0x00);
                umbyte(&b, 0x45);
                umbyte(&b, 0x1a);
            }
            umbyte(&b, 0x0b);
        }
        umend(&b);
        expect(b.len < b.cap);

        swashm_Arena perm = {unit_vmem, unit_vmem+countof(unit_vmem)};
        swashm_Load  r    = swashm_load(&perm, swashm_Arena{},
                                        swashm_Str{b.buf, b.len}, 0);
        expect(unitverdict(r, SWASHM_OK, ""));
        if (!r.module) {
            return;
        }
        Code *c   = r.module->codes;
        i32   at  = -1;
        i32   bad = 0;
        expect(!r.module->codeidx == (n < 8));
        for (Cell *ip = c->ir-8; ip < c[n-1].ir+c[n-1].len+8; ip++) {
            at += at+1<n && c[at+1].ir==ip;
            Code *want = at>=0 && ip<c[at].ir+c[at].len ? c+at : 0;
            bad += codeat(r.module, ip) != want;
        }
        expect(at==n-1 && !bad);
    }
}

// offsetat for every cell of a function, against the map read from its
// start, and the marks it reads on from (§6.14): maps with no mark, with
// the last at their very end, and with several, some pairs longer so that
// they lie across a step's end. A lookup may take a round for each mark
// and one for each pair between two, whatever the map's length.
static void unit_offmarks()
{
    static struct {
        i32 sites, wide;        // each wide-th site is far from the last
    } const cases[] = {
        {1, 0}, {MAPSTEP/2-1, 0}, {MAPSTEP/2, 0}, {MAPSTEP/2+1, 0},
        {MAPSTEP, 0}, {3*MAPSTEP, 5}, {3*MAPSTEP, 7},
    };
    for (i32 i = 0; i < countof(cases); i++) {
        i32     sites = cases[i].sites;
        i32     wide  = cases[i].wide;
        UnitMod b     = {};
        b.buf = unitbuf;
        b.cap = countof(unitbuf);
        for (i32 k = 0; k < 8; k++) {
            umbyte(&b, (u8)WASMHDR[k]);
        }
        umvec(&b, 1, 1, "\x60\x01\x7f\x00", 4);
        umvec(&b, 3, 1, "\x00", 1);
        umbegin(&b, 10);
        umbyte(&b, 1);
        iz size = b.len;
        for (i32 k = 0; k < 5; k++) {
            umbyte(&b, 0);
        }
        umbyte(&b, 0);
        for (i32 k = 0; k < sites; k++) {
            if (wide && k%wide==wide-1) {
                for (i32 n = 0; n < 123; n++) { // 128 bytes on: 0x80 0x01
                    umbyte(&b, 0x01);           // nop: bytes, no cells
                }
                for (i32 n = 0; k&1 && n<70; n++) {
                    umbyte(&b, 0x41);           // i32.const n
                    umbyte(&b, (u32)n%64);
                    umbyte(&b, 0x21);           // local.set 0
                    umbyte(&b, 0x00);
                }
            }
            umbyte(&b, 0x20);                   // local.get 0
            umbyte(&b, 0x00);
            umbyte(&b, 0xb2);                   // f32.convert_i32_s
            umbyte(&b, 0xa8);                   // i32.trunc_f32_s: traps
            umbyte(&b, 0x1a);                   // drop
        }
        umbyte(&b, 0x0b);
        umsize(&b, size, (u32)(b.len - size - 5));
        umend(&b);
        expect(b.len < b.cap);

        swashm_Arena perm = {unit_vmem, unit_vmem+countof(unit_vmem)};
        swashm_Load  r    = swashm_load(&perm, swashm_Arena{},
                                        swashm_Str{b.buf, b.len}, 0);
        expect(unitverdict(r, SWASHM_OK, ""));
        if (!r.module) {
            return;
        }
        Code *c     = r.module->codes;
        i32   marks = c->noffmap/MAPSTEP;
        expect(wide ? marks>=6 : c->noffmap==2*sites);

        u8 *map  = c->offmap;
        u8 *end  = map + c->noffmap;
        i32 next = (i32)unit_xuleb(&map, end);  // the pair read last, and
        i32 off  = (i32)unit_xuleb(&map, end);  //   what it ends
        i32 want = -1;
        i32 seen = 0;
        i32 bad  = 0;
        i64 most = 0;
        for (i32 cell = 0; cell < c->len; cell++) {
            while (next>=0 && next<=cell) {
                i32 pos = (i32)(map - c->offmap);
                if (seen<marks && pos>=(seen + 1)*MAPSTEP) {
                    MapMark m = mapmarks(c)[seen++];
                    bad += m.pos!=pos || m.cell!=next || m.at!=(u32)off;
                }
                want = off;
                if (map == end) {
                    next = -1;
                } else {
                    next += (i32)unit_xuleb(&map, end);
                    off  += (i32)unit_xuleb(&map, end);
                }
            }
            swashm_teststeps();
            bad += offsetat(c, cell) != want;
            i64 steps = swashm_teststeps().host;        // no Wasm runs
            most = steps>most ? steps : most;
        }
        expect(!bad && seen==marks && next<0);
        expect(most>0 && most<=MAPSTEP/2+marks+1);
    }
}

// GC modules (M11, §11.8): exact maps, through the validator with
// externref values, which a GC module traces, and the GC ops through
// their hooks, whose IR is inspected unfinished until the verifier
// knows the ops (M11 interp) and the validator decodes them (M11 valid).
static u32 unit_xgcbits[64];
static i32 unit_xgcpats[2*28];

// A type's params' or results' pattern, as types.cpp builds m->typepats:
// bit k for slot k from the first value's, -1 for none traced.
static i32 unit_xgcpat(VT *t, i32 *nbits, ValType *vals, i32 n)
{
    u32 bits = 0;
    for (i32 i = 0, slot = 0; i < n; i++) {
        if (vtgctraced(&t->m, vals[i])) {
            bits |= 1u << slot;
        }
        slot += vtwidth(vals[i]);
    }
    if (!bits) {
        return -1;
    }
    unit_xgcbits[*nbits] = bits;
    return (*nbits)++;
}

// unit_vinit's module as a GC module: function 1 "eie:e" (traced params
// with a gap), 2 "e:eie" (likewise results); struct 12 {i8 mut, i32, (ref
// null any) mut, i64}, final; struct 13 {i32, (ref null any)}, depth 1,
// not final; struct 14 {i64, externref}; array 15 of i16, mut; array 16
// of (ref null any); M12's struct 17 {i31ref mut, externref mut} and
// array 18 of i31ref, mut. Fields sit at hand-picked offsets from
// GC_HEADER (UNIT_XH), and the expected field
// ends follow them.
enum { UNIT_XH = GC_HEADER };
static void unit_xgcinit(XT *x)
{
    unit_xinit(x);
    VT *t = &x->t;
    unit_vtype(t, 0, "eie:e");
    unit_vtype(t, 1, "e:eie");
    enum { H = UNIT_XH };
    static FieldType f12[] = {
        {ST_I8, 1, GK_I8, H}, {VT_I32, 0, GK_I32, H+4},
        {HT_ANY|VT_NULLABLE, 1, GK_ANY, H+8}, {VT_I64, 0, GK_I64, H+16},
    };
    static FieldType f13[] = {
        {VT_I32, 0, GK_I32, H}, {HT_ANY|VT_NULLABLE, 0, GK_ANY, H+4},
    };
    static FieldType f14[] = {
        {VT_I64, 0, GK_I64, H}, {VT_EXTERNREF, 0, GK_EXTERN, H+8},
    };
    static FieldType f15[] = {{ST_I16, 1, GK_I16, 0}};
    static FieldType f16[] = {{HT_ANY|VT_NULLABLE, 1, GK_ANY, 0}};
    static FieldType f17[] = {
        {HT_I31|VT_NULLABLE, 1, GK_ANY, H}, {VT_EXTERNREF, 1, GK_EXTERN, H+4},
    };
    static FieldType f18[] = {{HT_I31|VT_NULLABLE, 1, GK_ANY, 0}};
    struct { FieldType *f; i32 n; u8 kind; u32 size; } gc[] = {
        {f12, 4, DT_STRUCT, H+24}, {f13, 2, DT_STRUCT, H+8},
        {f14, 2, DT_STRUCT, H+16}, {f15, 1, DT_ARRAY, 2},
        {f16, 1, DT_ARRAY, 4},     {f17, 2, DT_STRUCT, H+12},
        {f18, 1, DT_ARRAY, 4},
    };
    for (i32 i = 0; i < countof(gc); i++) {
        DefType *d = t->types + 12 + i;
        *d = DefType{};
        d->kind    = gc[i].kind;
        d->final   = 1;
        d->super   = -1;
        d->canon   = 12 + i;
        d->nparams = gc[i].n;
        d->size    = gc[i].size;
        d->fields  = gc[i].f;
    }
    t->types[13].final = 0;
    t->types[13].depth = 1;
    t->m.ntypes   = 19;
    t->m.features = SWASHM_F_V2 | SWASHM_F_FUNCREFS | SWASHM_F_GC;
    i32 nbits = 0;
    for (i32 i = 0; i < t->m.ntypes; i++) {
        DefType *d = t->types + i;
        unit_xgcpats[2*i]   = -1;
        unit_xgcpats[2*i+1] = -1;
        if (d->kind == DT_FUNC) {
            unit_xgcpats[2*i]   = unit_xgcpat(t, &nbits, d->vals, d->nparams);
            unit_xgcpats[2*i+1] = unit_xgcpat(t, &nbits, d->vals+d->nparams,
                                              d->nresults);
        }
    }
    t->m.refbits  = unit_xgcbits;
    t->m.nrefbits = nbits;
    t->m.typepats = unit_xgcpats;
}

// The index of c's map at cell, or -1.
static i32 unit_xgcmap(Code *c, i32 cell)
{
    for (i32 i = 0; i < c->nrefmaps; i++) {
        if (c->refmaps[i].cell == cell) {
            return i;
        }
    }
    return -1;
}

// The Wasm-level root work of c's pause points in IR order, into w: each
// CHARGES or CALLS op's map's count, and a call's return cell's minus
// the callee's traced results (§11.8). Plain and optimized translations
// must agree. Also checks that every map's nodes are sorted, disjoint,
// their patterns inside m->refbits and their last slot traced. Returns
// the count.
static i32 unit_xgcwork(XT *x, Code *c, i32 *w, i32 cap)
{
    swashm_Module *m = &x->t.m;
    expect(c->gc != 0);
    if (!c->gc) {
        return 0;
    }
    i32 n = 0;
    for (i32 i = 0; i<c->len && unit_xlen(c, i) && n+2<=cap;
         i += unit_xlen(c, i)) {
        Cell  *p     = c->ir + i;
        u32    flags = irinfo[p[0].op].flags;
        if (flags & (CHARGES|CALLS)) {
            i32 k = unit_xgcmap(c, i);
            w[n++] = k<0 ? 0 : c->gc->mapwasm[k];
        }
        if ((flags & CALLS) && !(flags & TERMINATOR) &&
            p[0].op==(u64)IR_CALL) {
            DefType *d = m->types + m->functypes[p[2].w.lo + 1];
            i32      r = 0;
            for (i32 j = 0; j < d->nresults; j++) {
                r += vtgctraced(m, d->vals[d->nparams+j]);
            }
            i32 k = unit_xgcmap(c, i + unit_xlen(c, i));
            w[n++] = (k<0 ? 0 : c->gc->mapwasm[k]) - r;
        }
    }
    for (i32 i = 0; i < c->nrefmaps; i++) {
        i32 hi = 1<<16;
        for (i32 j = c->refmaps[i].top; j >= 0; j = c->refnodes[j].up) {
            RefNode r   = c->refnodes[j];
            i32     pat = c->gc->nodepats[j];
            expect(r.n>=1 && r.slot+r.n<=hi);
            expect(pat<0 || pat+(r.n+31)/32<=m->nrefbits);
            expect(patlen(m, pat, r.n) == r.n);
            hi = r.slot;
        }
    }
    return n;
}

// Translate x's function 1 in both modes, last in mode last, whose Code
// it returns (one perm serves both); the root work must agree.
static Code *unit_xgcboth(XT *x, b32 last)
{
    i32 w[2][64];
    i32 n[2] = {};
    for (b32 plain = 0; plain < 2; plain++) {
        x->plain = plain ^ !last;
        Err e = unit_xload(x);
        expect(unit_xok(e));
        if (!unit_xok(e)) {
            fprintf(stderr, "unit_xgc: %d \"%.*s\" at %d\n", e.status,
                    (int)e.message.len, (char *)e.message.data,
                    (int)e.offset);
            return 0;
        }
        expect(unit_xcheck(x->codes + 1));
        n[plain] = unit_xgcwork(x, x->codes+1, w[plain], 64);
    }
    expect(n[0] == n[1]);
    for (i32 i = 0; i<n[0] && i<n[1]; i++) {
        expect(w[0][i] == w[1][i]);
    }
    return x->codes + 1;
}

static void unit_xgcmaps()
{
    XT   *x = &unit_xt;
    Code *k = 0;

    // The params' span takes the type's pattern, the call's results one
    // node with theirs. local.get 1 after the drops emits nothing, so
    // the BRNZ on it would start at the return cell: a COPY separates
    // them, keeping the return cell's count (2) apart from the branch's
    // (1). Plain mode's COPY of local 1 does the same.
    unit_xgcinit(x);
    XFUNC(x, 1, 0x00,
          0x20,0x00, 0x10,0x02,         // local.get 0  call 2: [e i e]
          0x1a, 0x1a,                   // drop drop
          0x20,0x01, 0x0d,0x00,         // local.get 1  br_if 0
          0x0b);
    for (b32 plain = 0; plain < 2; plain++) {
        if ((k = unit_xgcboth(x, plain))) {
            expect(k->gc->nlocals == 2);
            expect(k->nreflocals==1 && !k->reflocals[0].slot &&
                   k->reflocals[0].n==3 &&
                   k->gc->spanpats[0]==unit_xgcpats[0]);
            i32 call = unit_xmfind(k, IR_CALL, 0);
            i32 ret  = call + unit_xlen(k, call);
            i32 m    = unit_xgcmap(k, ret);
            expect(call>=0 && m>=0 && k->gc->mapwasm[m]==2);
            expect(k->ir[ret].op == (u64)IR_COPY);
            expect(plain || (!k->ir[ret+1].r.d && !k->ir[ret+1].r.a));
            if (m >= 0) {
                RefNode r = k->refnodes[k->refmaps[m].top];
                expect(r.slot==3 && r.n==3);
                expect(k->gc->nodepats[k->refmaps[m].top]==unit_xgcpats[3]);
            }
            i32 br = unit_xmfind(k, IR_BRNZ, 0);
            i32 b  = unit_xgcmap(k, br);
            expect(br>ret && b>=0 && k->gc->mapwasm[b]==1);
        }
    }

    // Aliases of traced locals have no nodes; the call's argument, one,
    // takes them all home, and the nodes stay in slot order: 3, then 5
    // and 6 as one. The untraced alias of local 1 stays one.
    unit_xgcinit(x);
    XFUNC(x, 1, 0x00,
          0x20,0x00, 0x20,0x01, 0x20,0x02,  // local.get 0 1 2
          0x20,0x00, 0x10,0x02,             // local.get 0  call 2
          0x1a, 0x1a, 0x1a, 0x1a, 0x1a,     // drop x5
          0x0b);
    if ((k = unit_xgcboth(x, 0))) {
        i32 call = unit_xmfind(k, IR_CALL, 0);
        i32 m    = unit_xgcmap(k, call);
        expect(m>=0 && k->gc->mapwasm[m]==3);
        expect(unit_xcount(k, IR_COPY) == 3);
        if (m >= 0) {
            i32 top = k->refmaps[m].top;
            expect(top >= 0);
            if (top >= 0) {
                RefNode r = k->refnodes[top];
                expect(r.slot==5 && r.n==2 && k->gc->nodepats[top]<0);
                expect(r.up>=0 && k->refnodes[r.up].slot==3 &&
                       k->refnodes[r.up].n==1);
            }
        }
        i32 r = unit_xgcmap(k, call + unit_xlen(k, call));
        expect(r>=0 && k->gc->mapwasm[r]==4);
    }

    // Results [i e i e] of which some are dropped: the node ends with the
    // last reference left, and is gone with the first, though an i32 of
    // it stays
    unit_xgcinit(x);
    {
        VT *t = &x->t;
        unit_vtype(t, 1, "e:ieie");
        i32 nbits = t->m.nrefbits;
        unit_xgcpats[3] = unit_xgcpat(t, &nbits, t->types[1].vals + 1, 4);
        t->m.nrefbits   = nbits;
    }
    XFUNC(x, 1, 0x00,
          0x20,0x00, 0x10,0x02,             // local.get 0  call 2
          0x1a,                             // drop: [i e i]
          0x20,0x01, 0x04,0x40, 0x0b,       // local.get 1  if end
          0x1a, 0x1a,                       // drop drop: [i]
          0x20,0x01, 0x04,0x40, 0x0b,       // local.get 1  if end
          0x1a, 0x20,0x00, 0x0b);           // drop  local.get 0
    for (b32 plain = 0; plain < 2; plain++) {
        if ((k = unit_xgcboth(x, plain))) {
            i32 a = unit_xgcmap(k, unit_xmfind(k, IR_BRZ, 0));
            i32 b = unit_xgcmap(k, unit_xmfind(k, IR_BRZ, 1));
            expect(a>=0 && k->gc->mapwasm[a]==1 && k->refmaps[a].top>=0);
            if (a>=0 && k->refmaps[a].top>=0) {
                i32     top = k->refmaps[a].top;
                RefNode r   = k->refnodes[top];
                expect(r.slot==3 && r.n==2 && r.up==-1);
                expect(k->gc->nodepats[top] == unit_xgcpats[3]);
            }
            expect(b>=0 && !k->gc->mapwasm[b] && k->refmaps[b].top==-1);
        }
    }

    // A loop's params, traced at 3 and 5 with an i32 between: one node
    // with the block type's pattern from the first param.
    unit_xgcinit(x);
    XFUNC(x, 1, 0x00,
          0x20,0x00, 0x20,0x01, 0x20,0x02,  // local.get 0 1 2
          0x03,0x00,                        // loop (type 0)
          0x1a, 0x1a, 0x0b,                 //   drop drop end
          0x0b);
    for (b32 plain = 0; plain < 2; plain++) {
        if ((k = unit_xgcboth(x, plain))) {
            b32 ok = 0;
            for (i32 i = 0; i < k->nrefnodes; i++) {
                RefNode r = k->refnodes[i];
                ok |= r.slot==3 && r.n==3 &&
                      k->gc->nodepats[i]==unit_xgcpats[0];
            }
            expect(ok);
        }
    }

    // Only an alias of a traced local: maps without nodes, each counting
    // it, which plain mode's copy gets a node for
    unit_xgcinit(x);
    XFUNC(x, 1, 0x00, 0x20,0x00, 0x20,0x01, 0x0d,0x00, 0x0b);
    if ((k = unit_xgcboth(x, 0))) {
        i32 br = unit_xmfind(k, IR_BRCM, 0);    // local 0 to slot 3
        i32 m  = unit_xgcmap(k, br);
        expect(!k->nrefnodes && k->nrefmaps==1);
        expect(m>=0 && k->gc->mapwasm[m]==1 && k->refmaps[m].top==-1);
    }

    // Without GC, the same body keeps M10's maps: externref is untraced
    unit_xgcinit(x);
    x->t.m.features = SWASHM_F_V2 | SWASHM_F_FUNCREFS;
    XFUNC(x, 1, 0x00,
          0x20,0x00, 0x10,0x02, 0x1a, 0x1a, 0x20,0x01, 0x0d,0x00, 0x0b);
    x->plain = 0;
    expect(unit_xok(unit_xload(x)));
    expect(!x->codes[1].gc && !x->codes[1].nrefmaps &&
           !x->codes[1].nreflocals);
    expect(unit_xcount(x->codes+1, IR_COPY) == 1);
}

// The GC ops through their hooks, on unit_xgcinit's types, function 1's
// locals standing in for references. Each case is one hook after the
// body's first instructions; the IR is read unfinished.
enum { XG_GC, XG_CAST, XG_BRCAST, XG_GLOBAL, XG_TABLE };

struct XGCase {
    i32     hook;               // XG_*
    i32     wop;
    u32     a, b;               // xgc's immediates; XG_GLOBAL's and
                                //   XG_TABLE's index in a
    ValType from, to;           // xcast's and xbrcast's
    i32     npop;
    ValType push;               // VT_BOT for none
};

static u64     unit_xgcimm;        // unit_xgcop's result's imm
static ValType unit_xgcretype;     // if nonzero, the top operand's type
                                   //   for the hook (M12's elision)

// Run body f's first nstep instructions, then hook h, in mode plain:
// returns the hook's first cell, or 0, its result's kind in *kind.
static Cell *unit_xgcop(XT *x, i32 nstep, XGCase h, b32 plain, u8 *kind)
{
    XM   *m = unit_xmbegin(x, 1, plain);
    Xlat *v = &m->x;
    unit_xmstep(m, nstep);
    i32   at = xhere(v);
    if (unit_xgcretype && v->nopd) {
        v->opd[v->nopd-1].type = unit_xgcretype;
    }
    if (vhook(v, h.wop)) {
        switch (h.hook) {
        case XG_GC:
            xgc(v, h.wop, h.a, h.b);
            break;
        case XG_CAST:
            xcast(v, h.wop, h.from, h.to);
            break;
        case XG_BRCAST:
            xbrcast(v, h.wop, v->ctl + v->nctl - 1, h.from, h.to);
            break;
        case XG_GLOBAL:
            xglobal(v, h.wop, h.a);
            break;
        case XG_TABLE:
            xmisc(v, IR_TABLESET, h.a, 0);
            break;
        }
    }
    *kind = v->out.kind;
    unit_xgcimm = v->out.imm;
    vdrop(v, h.npop);
    if (h.push != VT_BOT) {
        vpushout(v, h.push);
    }
    Cell *c = v->err->status ? 0 : v->t->ir + at;
    x->t.scratch.end = m->mark;
    return c;
}

static void unit_xgcops()
{
    XT  *x = &unit_xt;
    u8   kind;
    Cell *c;
    ValType any = HT_ANY | VT_NULLABLE;
    ValType s13 = vtref(13, 0);
    unit_xgcinit(x);
    XFUNC(x, 1, 0x00,
          0x20,0x00, 0x20,0x01, 0x20,0x02,  // local.get 0 1 2
          0x41,0x05,                        // i32.const 5
          0x1a, 0x1a, 0x1a, 0x1a, 0x0b);

    for (b32 plain = 0; plain < 2; plain++) {
        // struct.get of field 1, i32 at H+4: fe H+8, the ref read where
        // it is (local 0's alias) or from its copy at 3
        u16 r0 = plain ? 3 : 0;
        c = unit_xgcop(x, 1, {XG_GC, WOP_STRUCTGET, 12, 1, 0, 0, 1, VT_I32},
                       plain, &kind);
        expect(c && c[0].op==(u64)IR_STRUCTGET32 && c[1].ri.d==3 &&
               c[1].ri.a==r0 && c[1].ri.i==UNIT_XH+8);

        c = unit_xgcop(x, 1, {XG_GC, WOP_STRUCTGETS, 12, 0, 0, 0, 1, VT_I32},
                       plain, &kind);
        expect(c && c[0].op==(u64)IR_STRUCTGET8S && c[1].ri.i==UNIT_XH+1);

        // struct.set of field 2, any at H+8: REF, fe H+12; value local
        // 2, an externref, which vtbarrier accepts
        c = unit_xgcop(x, 3, {XG_GC, WOP_STRUCTSET, 12, 2, 0, 0, 2, VT_BOT},
                       plain, &kind);
        expect(c && c[0].op==(u64)IR_STRUCTSETREF && c[1].ri.i==UNIT_XH+12 &&
               c[1].ri.d==(plain ? 5 : 2) && c[1].ri.a==(plain ? 4 : 1));

        // struct.new: all 4 bytes, all 8, mixed: base 4, the bytes
        c = unit_xgcop(x, 3, {XG_GC, WOP_STRUCTNEW, 13, 0, 0, 0, 2, s13},
                       plain, &kind);
        for (; c && c[0].op==(u64)IR_COPY; c += 2) {}   // the fields
        expect(c && c[0].op==(u64)IR_STRUCTNEW4 && c[1].r.d==4 &&
               c[2].w.lo==13 && c[2].w.hi==UNIT_XH+8);
        c = unit_xgcop(x, 3, {XG_GC, WOP_STRUCTNEW, 14, 0, 0, 0, 2, s13},
                       plain, &kind);
        for (; c && c[0].op==(u64)IR_COPY; c += 2) {}
        expect(c && c[0].op==(u64)IR_STRUCTNEW8 && c[2].w.hi==UNIT_XH+16);
        c = unit_xgcop(x, 0, {XG_GC, WOP_STRUCTNEWDEFAULT, 12, 0, 0, 0, 0,
                              s13}, plain, &kind);
        expect(c && c[0].op==(u64)IR_STRUCTNEWD && c[1].ri.d==3 &&
               c[1].ri.i==12);

        // array.new_fixed 15 3: log2 1, n 3, base 3
        c = unit_xgcop(x, 3, {XG_GC, WOP_ARRAYNEWFIXED, 15, 3, 0, 0, 3,
                              s13}, plain, &kind);
        for (; c && c[0].op==(u64)IR_COPY; c += 2) {}
        expect(c && c[0].op==(u64)IR_ARRAYNEWFIXED && c[1].r.d==3 &&
               c[1].r.a==1 && c[2].w.lo==15 && c[2].w.hi==3);

        // array.new 16 of local 0 (an alias, read in place), length 5
        c = unit_xgcop(x, 4, {XG_GC, WOP_ARRAYNEW, 16, 0, 0, 0, 2, s13},
                       plain, &kind);
        for (; c && (c[0].op==(u64)IR_COPY || c[0].op==(u64)IR_CONST32);
             c += 2) {}
        expect(c && c[0].op==(u64)IR_ARRAYNEW && c[1].r.c==2 &&
               c[1].r.d==5 && c[1].r.b==6 && c[2].w.lo==16);

        // array.get_u 15 and array.set 15: AX
        c = unit_xgcop(x, 2, {XG_GC, WOP_ARRAYGETU, 15, 0, 0, 0, 2, VT_I32},
                       plain, &kind);
        for (; c && c[0].op==(u64)IR_COPY; c += 2) {}
        expect(c && c[0].op==(u64)IR_ARRAYGET16U && c[1].r.d==3);
        c = unit_xgcop(x, 3, {XG_GC, WOP_ARRAYSET, 16, 0, 0, 0, 3, VT_BOT},
                       plain, &kind);
        for (; c && c[0].op==(u64)IR_COPY; c += 2) {}
        expect(c && c[0].op==(u64)IR_ARRAYSETREF);

        // casts: concrete, final or not, and abstract
        c = unit_xgcop(x, 1, {XG_CAST, WOP_REFCAST, 0, 0, VT_EXTERNREF, s13,
                              1, s13}, plain, &kind);
        for (; c && c[0].op==(u64)IR_COPY; c += 2) {}
        expect(c && c[0].op==(u64)IR_REFCASTT && c[1].ri.i==13 &&
               c[2].w.lo==1);
        c = unit_xgcop(x, 1, {XG_CAST, WOP_REFTESTNULL, 0, 0, VT_EXTERNREF,
                              vtref(12, 1), 1, VT_I32}, plain, &kind);
        for (; c && c[0].op==(u64)IR_COPY; c += 2) {}
        expect(c && c[0].op==(u64)IR_REFTESTTN &&
               c[2].w.lo==(u32)GC_CASTFINAL);
        c = unit_xgcop(x, 1, {XG_CAST, WOP_REFTEST, 0, 0, any,
                              HT_STRUCT, 1, VT_I32}, plain, &kind);
        for (; c && c[0].op==(u64)IR_COPY; c += 2) {}
        expect(c && c[0].op==(u64)IR_REFTEST && c[1].ri.i==(i32)CK_STRUCT);

        // elided: a (ref 13) to (ref null 13) or eq is the word where it
        // is, or 1; a nullable one to non-null a null test
        c = unit_xgcop(x, 1, {XG_CAST, WOP_REFCASTNULL, 0, 0, s13,
                              vtref(13, 1), 1, vtref(13, 1)}, plain, &kind);
        expect(c && kind==(plain ? E_TEMP : E_LOCAL) &&
               c[0].op!=(u64)IR_REFCASTT);
        c = unit_xgcop(x, 1, {XG_CAST, WOP_REFTEST, 0, 0, s13, HT_EQ, 1,
                              VT_I32}, plain, &kind);
        expect(c && kind==(plain ? E_TEMP : E_CONST));
        expect(!plain || (c[0].op==(u64)IR_CONST32 && c[1].ri.i==1));
        c = unit_xgcop(x, 1, {XG_CAST, WOP_REFCAST, 0, 0, vtref(13, 1),
                              s13, 1, s13}, plain, &kind);
        for (; c && c[0].op==(u64)IR_COPY; c += 2) {}
        expect(c && c[0].op==(u64)IR_REFCAST && c[1].ri.i==(i32)CK_TOP);

        // ref.i31 of a constant: pending, (5 << 1) | 1
        c = unit_xgcop(x, 4, {XG_GC, WOP_REFI31, 0, 0, 0, 0, 1, HT_I31},
                       plain, &kind);
        expect(c && kind==(plain ? E_TEMP : E_CONST));
        expect(plain || unit_xgcimm==11);
        expect(!plain || (c && c[0].op==(u64)IR_REFI31 && c[1].r.d==6 &&
                          c[1].r.a==6));
    }
}

// br_on_cast to a block's label: with the reference where the label
// wants it, BRONCASTT; from an alias, a REFTESTT into the slot above
// the stack and BRCM, or BRNULL for br_on_cast_fail.
static void unit_xgcbr()
{
    XT  *x = &unit_xt;
    u8   kind;
    Cell *c;
    unit_xgcinit(x);
    XFUNC(x, 1, 0x00,
          0x02,0x6f, 0x20,0x00,             // block (result externref)
          0x0b,                             //   local.get 0
          0x0b);
    for (b32 plain = 0; plain < 2; plain++) {
        for (b32 fail = 0; fail < 2; fail++) {
            i32 wop = fail ? WOP_BRONCASTFAIL : WOP_BRONCAST;
            c = unit_xgcop(x, 2, {XG_BRCAST, wop, 0, 0, VT_EXTERNREF,
                                  vtref(13, 0), 0, VT_BOT}, plain, &kind);
            if (plain) {
                for (; c && c[0].op==(u64)IR_COPY; c += 2) {}
                expect(c && c[0].op==(u64)(fail ? IR_BRONCASTFT
                                                : IR_BRONCASTT) &&
                       c[1].r.a==3 && !c[1].r.b && c[2].w.lo==13 &&
                       c[2].w.hi==1);
            } else {
                expect(c && c[0].op==(u64)IR_REFTESTT && c[1].ri.d==4 &&
                       !c[1].ri.a && c[1].ri.i==13);
                c = c ? c+3 : 0;
                expect(c && c[0].op==(u64)(fail ? IR_BRNULL : IR_BRCM) &&
                       c[1].r.d==3 && !c[1].r.a && c[1].r.b==1 &&
                       c[1].r.c==4);
            }
        }
    }
}

// M12's write barrier forms (§11.8): REF and EXT only where vtbarrier
// accepts both the field's type and the value's validated type, else the
// plain stores; GLOBALSETREF and TABLESETREF for a global or an i32
// table whose type it accepts, in GC modules only. Plain and optimized
// translation pick alike.
static void unit_xgcbarrier()
{
    XT  *x = &unit_xt;
    u8   kind;
    Cell *c;
    ValType nullany = HT_NONE | VT_NULLABLE;
    ValType nullext = HT_NOEXTERN | VT_NULLABLE;
    ValType i31     = HT_I31;
    ValType s13     = vtref(13, 0);
    unit_xgcinit(x);
    XFUNC(x, 1, 0x00,
          0x20,0x00, 0x20,0x01, 0x20,0x02,  // local.get 0 1 2
          0x41,0x05,                        // i32.const 5
          0x1a, 0x1a, 0x1a, 0x1a, 0x0b);

    // struct.set and array.set, the value retyped (0: local 2's
    // externref, which any word's test accepts like any traced type)
    struct {
        i32     wop;
        u32     a, b;
        ValType value;
        i32     op;
        i32     fe;             // a struct field's end, else 0
    } sets[] = {
        {WOP_STRUCTSET, 12, 2, 0,       IR_STRUCTSETREF, UNIT_XH+12},
        {WOP_STRUCTSET, 12, 2, s13,     IR_STRUCTSETREF, UNIT_XH+12},
        {WOP_STRUCTSET, 12, 2, i31,     IR_STRUCTSET32,  UNIT_XH+12},
        {WOP_STRUCTSET, 12, 2, nullany, IR_STRUCTSET32,  UNIT_XH+12},
        {WOP_STRUCTSET, 17, 0, s13,     IR_STRUCTSET32,  UNIT_XH+4},
        {WOP_STRUCTSET, 17, 1, 0,       IR_STRUCTSETEXT, UNIT_XH+12},
        {WOP_STRUCTSET, 17, 1, nullext, IR_STRUCTSET64,  UNIT_XH+12},
        {WOP_ARRAYSET,  16, 0, s13,     IR_ARRAYSETREF,  0},
        {WOP_ARRAYSET,  16, 0, i31,     IR_ARRAYSET32,   0},
        {WOP_ARRAYSET,  16, 0, nullany, IR_ARRAYSET32,   0},
        {WOP_ARRAYSET,  18, 0, 0,       IR_ARRAYSET32,   0},
    };
    for (b32 plain = 0; plain < 2; plain++) {
        for (i32 i = 0; i < countof(sets); i++) {
            b32 array = sets[i].wop == WOP_ARRAYSET;
            unit_xgcretype = sets[i].value;
            c = unit_xgcop(x, 3, {XG_GC, sets[i].wop, sets[i].a, sets[i].b,
                                  0, 0, array ? 3 : 2, VT_BOT}, plain, &kind);
            unit_xgcretype = 0;
            for (; c && c[0].op==(u64)IR_COPY; c += 2) {}
            expect(c && c[0].op==(u64)sets[i].op);
            expect(!c || array || c[1].ri.i==sets[i].fe);
        }
    }

    // global.set: global 1 retyped mutable anyref, then funcref (global
    // 2), exnref and i31ref; without GC the 2.0 op
    struct {
        ValType type;
        u32     features;
        i32     op;
    } globals[] = {
        {HT_ANY|VT_NULLABLE, SWASHM_F_GC, IR_GLOBALSETREF},
        {VT_EXTERNREF,       SWASHM_F_GC, IR_GLOBALSETREF},
        {s13,                SWASHM_F_GC, IR_GLOBALSETREF},
        {VT_FUNCREF,         SWASHM_F_GC, IR_GLOBALSET},
        {HT_EXN|VT_NULLABLE, SWASHM_F_GC, IR_GLOBALSET},
        {HT_I31|VT_NULLABLE, SWASHM_F_GC, IR_GLOBALSET},
        {VT_I64,             SWASHM_F_GC, IR_GLOBALSET},
        {VT_EXTERNREF,       0,           IR_GLOBALSET},
    };
    u32 features = x->t.m.features;
    for (b32 plain = 0; plain < 2; plain++) {
        for (i32 i = 0; i < countof(globals); i++) {
            x->t.globals[1].type = globals[i].type;
            x->t.m.features = globals[i].features ? features
                                                  : features & ~SWASHM_F_GC;
            c = unit_xgcop(x, 1, {XG_GLOBAL, WOP_GLOBALSET, 1, 0, 0, 0, 1,
                                  VT_BOT}, plain, &kind);
            for (; c && c[0].op==(u64)IR_COPY; c += 2) {}
            expect(c && c[0].op==(u64)globals[i].op && c[1].ri.i==1 &&
                   c[1].ri.d==(plain ? 3 : 0));
        }
    }
    x->t.globals[1].type = VT_I64;
    x->t.m.features      = features;

    // table.set of table 1 (externref): TABLESETREF, TABLESET's fields;
    // table 0 (funcref), table 1 with i64 addresses or without GC, the
    // ops they had
    struct {
        u32 table, flags, features;
        i32 op;
    } tables[] = {
        {1, 0,             SWASHM_F_GC, IR_TABLESETREF},
        {0, 0,             SWASHM_F_GC, IR_TABLESET},
        {1, SWASHM_ADDR64, SWASHM_F_GC, IR_TABLESET64},
        {1, 0,             0,           IR_TABLESET},
    };
    for (b32 plain = 0; plain < 2; plain++) {
        for (i32 i = 0; i < countof(tables); i++) {
            u32 t = tables[i].table;
            x->t.tables[t].lim.flags = tables[i].flags;
            x->t.m.features = tables[i].features ? features
                                                 : features & ~SWASHM_F_GC;
            c = unit_xgcop(x, 3, {XG_TABLE, WOP_TABLESET, t, 0, 0, 0, 2,
                                  VT_BOT}, plain, &kind);
            x->t.tables[t].lim.flags = 0;
            for (; c && c[0].op==(u64)IR_COPY; c += 2) {}
            expect(c && c[0].op==(u64)tables[i].op && c[1].ri.i==(i32)t);
            expect(!c || c[1].ri.d==(plain ? 5 : 2));
            expect(!c || c[1].ri.a==(plain ? 4 : 1));
        }
    }
    x->t.m.features = features;
}

static void unit_xgc()
{
    unit_xgcmaps();
    unit_xgcops();
    unit_xgcbr();
    unit_xgcbarrier();
}

static void unit_xlat()
{
    unit_xsum();
    unit_xpick();
    unit_xsumsq();
    unit_xalias();
    unit_xcontrol();
    unit_xbrtable();
    unit_xdeep();
    unit_xplain();
    unit_xprobe();
    unit_xentryzero();
    unit_xbrcopy();
    unit_xcopycopy();
    unit_xstore2();
    unit_xmisc();
    unit_xmirror64();
    unit_xread();
    unit_xacc();
    unit_xtail();
    unit_xmemx();
    unit_xref();
    if (unit_vreaders()) {
        unit_xexn();
        unit_xexnret();
        unit_xexnperm();
        unit_codeindex();
        unit_offmarks();
        unit_xgc();
    }
}
