// valid_simd.cpp: validation of the 0xFD prefix (§5.4, §6.9)
//
// One instruction per call, after its u32 opcode, checked in the
// reference interpreter's order: the immediates decode (MALFORMED), then
// vmemarg checks the memory and the alignment, then the lane indexes
// ("invalid lane index"), then vbegin the operand types, an address
// having its memory's type (§11.4), then, for the relaxed dot
// products, the frame limit (simdscratch). v128.const calls xconst;
// every other row calls xsimd, whose imm points into the input at the
// lane byte or the 16 shuffle bytes. A row's IMM, not its CLASS, says
// how to decode it. Owner: M1 simdv; M7 memv adds memory indexes and
// address types; M8 relaxed the dot products' frame check.
//
// This is free and unencumbered software released into the public domain.

// The bound on an immediate's lane indexes, or 0 if it has none.
static i32 simdlanes(u8 imm)
{
    switch (imm) {
    case IMM_SHUFFLE:                   return 32;
    case IMM_LANE16: case IMM_MEMLANE0: return 16;
    case IMM_LANE8:  case IMM_MEMLANE1: return 8;
    case IMM_LANE4:  case IMM_MEMLANE2: return 4;
    case IMM_LANE2:  case IMM_MEMLANE3: return 2;
    }
    return 0;
}

// Whether the row's translation takes frame slots past the pushes: the
// relaxed dot products' two scratch v128s just above the operands
// (xsimdseq, §11.5). Like a push, they're checked against
// SWASHM_MAXFRAME live or not, so the verdict doesn't depend on
// reachability.
static b32 simdscratch(i32 wop)
{
    return wop==WOP_I16X8RELAXEDDOTI8X16I7X16S ||
           wop==WOP_I32X4RELAXEDDOTI8X16I7X16ADDS;
}

// Whether a memarg decodes, as vmemarg reads it, but no lane byte
// follows it. The reference decodes the whole instruction before it
// checks the memory, so then the missing byte is the error, not the
// memory or the alignment.
static b32 simdnolane(Xlat *x, Reader *r)
{
    Err    e        = {};
    Reader s        = *r;
    u32    features = x->m->features;
    s.err = &e;
    u32 flags = readu32(&s);
    b32 multi = features & SWASHM_F_MULTIMEMORY;
    b32 ok    = flags < (multi ? 0x80u : 32u);
    if (ok && multi && (flags & 0x40)) {
        readu32(&s);
    }
    if (features & SWASHM_F_MEMORY64) {
        readu64(&s);
    } else {
        readu32(&s);
    }
    return !e.status && ok && s.beg==s.end;
}

static void validsimd(Xlat *x, Reader *r, u32 code)
{
    i32 wop = wasmoprow(0xfd, code);
    if (wop<0 || !(wasmops[wop].feature & x->m->features)) {
        failat(r, r->base+x->at, SWASHM_MALFORMED, "illegal opcode");
        return;
    }

    WasmOp op    = wasmops[wop];
    i32    lanes = simdlanes(op.imm);
    i32    nimm  = 0;               // immediate bytes at imm
    u8    *imm   = 0;
    Memarg ma    = {};
    switch (op.imm) {
    case IMM_NONE:
        break;
    case IMM_V128: case IMM_SHUFFLE:
        nimm = 16;
        imm  = readbytes(r, nimm);
        break;
    case IMM_LANE16: case IMM_LANE8: case IMM_LANE4: case IMM_LANE2:
        nimm = 1;
        imm  = readbytes(r, nimm);
        break;
    case IMM_MEMARG0: case IMM_MEMARG1: case IMM_MEMARG2:
    case IMM_MEMARG3: case IMM_MEMARG4:
        ma = vmemarg(x, r, op.imm - IMM_MEMARG0);
        break;
    case IMM_MEMLANE0: case IMM_MEMLANE1: case IMM_MEMLANE2:
    case IMM_MEMLANE3:
        if (simdnolane(x, r)) {
            r->beg = r->end;
            readbyte(r);                    // the reader's end error
            return;
        }
        ma   = vmemarg(x, r, op.imm - IMM_MEMLANE0);
        nimm = 1;
        imm  = readbytes(r, nimm);
        break;
    default:
        affirm(0);
    }
    if (x->err->status) {
        return;
    }

    for (i32 i = 0; i < nimm && lanes; i++) {
        if (imm[i] >= lanes) {
            failat(x->err, x->at, SWASHM_INVALID, "invalid lane index");
            return;
        }
    }

    if (wop == WOP_V128CONST) {
        u64 lo = 0;
        u64 hi = 0;
        for (i32 i = 7; i >= 0; i--) {
            lo = lo<<8 | imm[i];
            hi = hi<<8 | imm[i+8];
        }
        if (vbegin(x, wop)) {
            xconst(x, VT_V128, lo, hi);
        }
    } else {
        b32 live = vbegin(x, wop);
        if (!x->err->status && simdscratch(wop) &&
            x->top+4>SWASHM_MAXFRAME) {
            live = vframelimit(x);
        }
        if (live) {
            xsimd(x, op.irop, lanes ? imm : 0, ma.mem, ma.offset);
        }
    }
    vdone(x, wop);
}
