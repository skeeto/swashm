// unit_simdv.inc: unit tests for valid_simd.cpp: 0xFD immediates, lane
// indexes, memargs and operand types (§5.4, §9.3)
//
// Included by unit.cpp, which provides expect and has included the whole
// unity build, after unit_valid.inc, whose module fixture (VT), body
// runner and VCASE macros these tests share. Every row is checked from
// its SIG and a table of its immediates kept here: valid at its largest
// immediates, then one bad immediate or operand at a time, then in
// unreachable code. Many cases are the spec suite's, named by file and
// line. Like unit_valid, they need a real reader. A failing VCASE here
// prints unit_valid.inc's name with this file's line. Owner: M1 simdv;
// M8 relaxed adds the relaxed rows.
//
// This is free and unencumbered software released into the public domain.

struct SB {                     // a body under construction
    u8  b[512];
    i32 len;
    i32 at;                     // offset of the latest instruction
};

static void unit_sbyte(SB *s, u32 v)
{
    s->b[s->len++] = (u8)v;
}

static void unit_su32(SB *s, u32 v)
{
    for (; v >= 0x80; v >>= 7) {
        unit_sbyte(s, (v & 0x7f) | 0x80);
    }
    unit_sbyte(s, v);
}

// An instruction pushing one operand of SIG letter c.
static void unit_spush(SB *s, char c)
{
    s->at = s->len;
    i32 n = 0;
    switch (c) {
    case 'i': unit_sbyte(s, 0x41);  n = 1;                    break;
    case 'I': unit_sbyte(s, 0x42);  n = 1;                    break;
    case 'f': unit_sbyte(s, 0x43);  n = 4;                    break;
    case 'F': unit_sbyte(s, 0x44);  n = 8;                    break;
    case 'v': unit_sbyte(s, 0xfd);  unit_sbyte(s, 12);  n = 16;  break;
    }
    for (i32 i = 0; i < n; i++) {
        unit_sbyte(s, 0);
    }
}

// The 0xFD row wop with the immediates it takes: a memarg of alignment
// exponent align and offset 0, then lane (every lane of a shuffle, each
// byte of v128.const).
static void unit_sop(SB *s, i32 wop, u32 align, u32 lane)
{
    WasmOp op = wasmops[wop];
    s->at = s->len;
    unit_sbyte(s, 0xfd);
    unit_su32(s, op.code);
    switch (op.imm) {
    case IMM_V128: case IMM_SHUFFLE:
        for (i32 i = 0; i < 16; i++) {
            unit_sbyte(s, lane);
        }
        break;
    case IMM_LANE16: case IMM_LANE8: case IMM_LANE4: case IMM_LANE2:
        unit_sbyte(s, lane);
        break;
    case IMM_MEMARG0: case IMM_MEMARG1: case IMM_MEMARG2:
    case IMM_MEMARG3: case IMM_MEMARG4:
        unit_su32(s, align);
        unit_sbyte(s, 0);
        break;
    case IMM_MEMLANE0: case IMM_MEMLANE1: case IMM_MEMLANE2:
    case IMM_MEMLANE3:
        unit_su32(s, align);
        unit_sbyte(s, 0);
        unit_sbyte(s, lane);
        break;
    }
}

static SB unit_sstart()
{
    SB s = {};
    unit_sbyte(&s, 0x00);               // no locals
    return s;
}

// Validate s, expecting status, the message unless 0, and the offset
// unless -1. Reports the row on failure.
static b32 unit_scase(VT *t, i32 line, i32 wop, SB *s, i32 status,
                      char const *msg, iz at)
{
    xcpy(unit_vbody, s->b, s->len);
    Err e  = unit_vgo(t, s->len, s->len);
    b32 ok = e.status==status && (!msg || streq(e.message, cstr(msg))) &&
             (at<0 || e.offset==at);
    if (!ok) {
        fprintf(stderr, "unit_simdv.inc:%d: %s: got %d @%lld \"%.*s\"\n",
                line, wop<0 ? "-" : wasmops[wop].text, e.status,
                (long long)e.offset, (int)e.message.len,
                (char *)e.message.data);
    }
    expect(ok);
    return ok;
}

#define SOK(t, w, s)            unit_scase(t, __LINE__, w, s, SWASHM_OK, 0, -1)
#define SBAD(t, w, s, msg, at)  \
    unit_scase(t, __LINE__, w, s, SWASHM_INVALID, msg, at)
#define SMAL(t, w, s, msg, at)  \
    unit_scase(t, __LINE__, w, s, SWASHM_MALFORMED, msg, at)


// Every row

struct SImm {                   // a row's immediates, as the spec states
    i32 wop;
    i32 align;                  // natural alignment exponent
    i32 lanes;                  // lane indexes below this
};

static SImm const unit_simms[] = {
    {WOP_V128LOAD,          4,  0}, {WOP_V128LOAD8X8S,      3,  0},
    {WOP_V128LOAD8X8U,      3,  0}, {WOP_V128LOAD16X4S,     3,  0},
    {WOP_V128LOAD16X4U,     3,  0}, {WOP_V128LOAD32X2S,     3,  0},
    {WOP_V128LOAD32X2U,     3,  0}, {WOP_V128LOAD8SPLAT,    0,  0},
    {WOP_V128LOAD16SPLAT,   1,  0}, {WOP_V128LOAD32SPLAT,   2,  0},
    {WOP_V128LOAD64SPLAT,   3,  0}, {WOP_V128STORE,         4,  0},
    {WOP_V128LOAD32ZERO,    2,  0}, {WOP_V128LOAD64ZERO,    3,  0},
    {WOP_V128LOAD8LANE,     0, 16}, {WOP_V128LOAD16LANE,    1,  8},
    {WOP_V128LOAD32LANE,    2,  4}, {WOP_V128LOAD64LANE,    3,  2},
    {WOP_V128STORE8LANE,    0, 16}, {WOP_V128STORE16LANE,   1,  8},
    {WOP_V128STORE32LANE,   2,  4}, {WOP_V128STORE64LANE,   3,  2},
    {WOP_I8X16SHUFFLE,     -1, 32},
    {WOP_I8X16EXTRACTLANES, -1, 16}, {WOP_I8X16EXTRACTLANEU, -1, 16},
    {WOP_I8X16REPLACELANE,  -1, 16},
    {WOP_I16X8EXTRACTLANES, -1,  8}, {WOP_I16X8EXTRACTLANEU, -1,  8},
    {WOP_I16X8REPLACELANE,  -1,  8},
    {WOP_I32X4EXTRACTLANE,  -1,  4}, {WOP_I32X4REPLACELANE,  -1,  4},
    {WOP_F32X4EXTRACTLANE,  -1,  4}, {WOP_F32X4REPLACELANE,  -1,  4},
    {WOP_I64X2EXTRACTLANE,  -1,  2}, {WOP_I64X2REPLACELANE,  -1,  2},
    {WOP_F64X2EXTRACTLANE,  -1,  2}, {WOP_F64X2REPLACELANE,  -1,  2},
};

static SImm unit_simm(i32 wop)
{
    for (i32 i = 0; i < countof(unit_simms); i++) {
        if (unit_simms[i].wop == wop) {
            return unit_simms[i];
        }
    }
    SImm r = {wop, -1, 0};
    return r;
}

static char unit_swrong(char c)
{
    switch (c) {
    case 'v': return 'i';
    case 'i': return 'I';
    case 'I': return 'i';
    case 'f': return 'F';
    case 'F': return 'f';
    }
    return 0;
}

static i32 unit_swidth(char c)
{
    return c=='v' ? 2 : 1;
}

// A body: the operands in ps[0, n) (letter 0 skips one), the row, and a
// drop per result.
static SB unit_sbody(i32 wop, char *ps, i32 n, i32 nr, u32 align, u32 lane)
{
    SB s = unit_sstart();
    for (i32 i = 0; i < n; i++) {
        if (ps[i]) {
            unit_spush(&s, ps[i]);
        }
    }
    unit_sop(&s, wop, align, lane);
    i32 at = s.at;
    for (i32 i = 0; i < nr; i++) {
        unit_sbyte(&s, 0x1a);
    }
    unit_sbyte(&s, 0x0b);
    s.at = at;
    return s;
}

static void unit_srow(VT *t, i32 wop)
{
    WasmOp      op  = wasmops[wop];
    SImm        imm = unit_simm(wop);
    char        ps[4] = {};
    i32         np  = 0;
    i32         nr  = 0;
    i32         top = 0;
    char const *p   = op.sig;
    for (; *p != ':'; p++) {
        top += unit_swidth(*p);
        ps[np++] = *p;
    }
    nr = *++p ? 1 : 0;
    u32 align = imm.align<0 ? 0 : (u32)imm.align;
    u32 lane  = imm.lanes ? (u32)imm.lanes-1 : 0;

    // Valid at the largest immediates, the hook after the operands'
    SB s = unit_sbody(wop, ps, np, nr, align, lane);
    if (SOK(t, wop, &s)) {
        Vtrace *tr = t->v.trace;
        expect(t->v.nhooks == np + nr + 4);
        expect(tr[1+np].wop==wop && tr[1+np].nopd==np && tr[1+np].top==top);
        expect(tr[2+np].wop == (nr ? WOP_DROP : WOP_END));
    }

    // The smallest
    if (imm.align>0 || imm.lanes) {
        s = unit_sbody(wop, ps, np, nr, 0, 0);
        SOK(t, wop, &s);
    }

    // Each immediate past its bound
    if (imm.align >= 0) {
        s = unit_sbody(wop, ps, np, nr, align+1, lane);
        SBAD(t, wop, &s, "alignment must not be larger than natural", s.at);
        s = unit_sbody(wop, ps, np, nr, 31, lane);
        SBAD(t, wop, &s, "alignment must not be larger than natural", s.at);
        s = unit_sbody(wop, ps, np, nr, 32, lane);
        SMAL(t, wop, &s, "malformed memop flags", s.at+1+(op.code<128 ? 1 : 2));
    }
    if (imm.lanes) {
        s = unit_sbody(wop, ps, np, nr, align, (u32)imm.lanes);
        SBAD(t, wop, &s, "invalid lane index", s.at);
        s = unit_sbody(wop, ps, np, nr, align, 255);
        SBAD(t, wop, &s, "invalid lane index", s.at);
    }

    // Each operand of the wrong type, then one missing
    for (i32 k = 0; k < np; k++) {
        char qs[4] = {};
        __builtin_memcpy(qs, ps, sizeof(qs));
        qs[k] = unit_swrong(ps[k]);
        s = unit_sbody(wop, qs, np, nr, align, lane);
        SBAD(t, wop, &s, "type mismatch", s.at);
    }
    if (np) {
        char qs[4] = {};
        __builtin_memcpy(qs, ps, sizeof(qs));
        qs[0] = 0;
        s = unit_sbody(wop, qs, np, nr, align, lane);
        SBAD(t, wop, &s, "type mismatch", s.at);
    }

    // Unreachable: operands may be missing, a known one must still fit,
    // the immediates are still checked, and no hook runs
    s = unit_sstart();
    unit_sbyte(&s, 0x00);
    unit_sop(&s, wop, align, lane);
    for (i32 i = 0; i < nr; i++) {
        unit_sbyte(&s, 0x1a);
    }
    unit_sbyte(&s, 0x0b);
    if (SOK(t, wop, &s)) {
        VTRACE(t, -1, WOP_UNREACHABLE, WOP_END, -2);
    }
    if (np) {
        s = unit_sstart();
        unit_sbyte(&s, 0x00);
        unit_spush(&s, ps[np-1]);
        unit_sop(&s, wop, align, lane);
        for (i32 i = 0; i < nr; i++) {
            unit_sbyte(&s, 0x1a);
        }
        unit_sbyte(&s, 0x0b);
        if (SOK(t, wop, &s)) {
            VTRACE(t, -1, WOP_UNREACHABLE, WOP_END, -2);
        }
        s.len = 2;
        unit_spush(&s, unit_swrong(ps[np-1]));
        unit_sop(&s, wop, align, lane);
        unit_sbyte(&s, 0x0b);
        SBAD(t, wop, &s, "type mismatch", s.at);
    }
    if (imm.lanes) {
        s = unit_sstart();
        unit_sbyte(&s, 0x00);
        unit_sop(&s, wop, align, (u32)imm.lanes);
        unit_sbyte(&s, 0x0b);
        SBAD(t, wop, &s, "invalid lane index", s.at);
    }

    // No memory: checked first of the validation, unreachable or not
    if (imm.align >= 0) {
        t->m.nmems = 0;
        s = unit_sbody(wop, ps, np, nr, align, lane);
        SBAD(t, wop, &s, "unknown memory 0", s.at);
        s = unit_sbody(wop, ps, np, nr, align+1, imm.lanes ? 255 : 0);
        SBAD(t, wop, &s, "unknown memory 0", s.at);
        s = unit_sstart();
        unit_sbyte(&s, 0x00);
        unit_sop(&s, wop, align, lane);
        unit_sbyte(&s, 0x0b);
        SBAD(t, wop, &s, "unknown memory 0", s.at);
        t->m.nmems = 1;
    }
}

// Every row, a relaxed one (3.0, M8) with its bit, and without it the
// verdict of 2.0, whose 0xFD prefix has no such opcode.
static void unit_srows(VT *t)
{
    i32 n       = 0;
    i32 relaxed = 0;
    for (i32 w = 0; w < WOP_COUNT; w++) {
        WasmOp op = wasmops[w];
        if (op.prefix!=0xfd || op.feature==SWASHM_F_RELAXEDSIMD) {
            continue;
        }
        expect(op.feature == SWASHM_F_SIMD);
        unit_srow(t, w);
        n++;
    }
    expect(n == 236);
    for (i32 w = 0; w < WOP_COUNT; w++) {
        WasmOp op = wasmops[w];
        if (op.feature != SWASHM_F_RELAXEDSIMD) {
            continue;
        }
        expect(op.prefix==0xfd && op.code==256u+(u32)relaxed);
        relaxed++;
        t->m.features = SWASHM_F_V2 | SWASHM_F_RELAXEDSIMD;
        unit_srow(t, w);
        t->m.features = SWASHM_F_V2;
        SB s = unit_sstart();
        unit_sop(&s, w, 0, 0);
        unit_sbyte(&s, 0x0b);
        SMAL(t, w, &s, "illegal opcode", 1);
        t->m.features = SWASHM_F_V3;            // the 3.0 bits but this one
        t->m.features &= ~(u32)SWASHM_F_RELAXEDSIMD;
        SMAL(t, w, &s, "illegal opcode", 1);
        t->m.features = SWASHM_F_V2;
    }
    expect(relaxed == 20);
    for (i32 i = 0; i < countof(unit_simms); i++) {
        WasmOp op = wasmops[unit_simms[i].wop];
        if (unit_simms[i].align >= 0) {     // the rows agree
            expect(op.imm-IMM_MEMARG0==unit_simms[i].align ||
                   op.imm-IMM_MEMLANE0==unit_simms[i].align);
        }
    }
}


// Opcodes

static void unit_sopcodes(VT *t)
{
    // Every code below 300 without a row, and a few beyond
    u32 extra[] = {0x10000+12, 0x7fffffff, 0xffffffff};
    for (u32 c = 0; c < 300+countof(extra); c++) {
        u32 code = c<300 ? c : extra[c-300];
        if (wasmoprow(0xfd, code) >= 0) {
            continue;
        }
        SB s = unit_sstart();
        unit_sbyte(&s, 0xfd);
        unit_su32(&s, code);
        unit_sbyte(&s, 0x0b);
        SMAL(t, -1, &s, "illegal opcode", 1);
    }

    // The opcode is a u32 LEB: padding is fine, more is not
    SB s = unit_sstart();
    unit_sbyte(&s, 0xfd);
    u8 padded[] = {0x8c,0x80,0x80,0x80,0x00};   // v128.const
    for (i32 i = 0; i < countof(padded); i++) {
        unit_sbyte(&s, padded[i]);
    }
    for (i32 i = 0; i < 16; i++) {
        unit_sbyte(&s, 0);
    }
    unit_sbyte(&s, 0x1a);
    unit_sbyte(&s, 0x0b);
    if (SOK(t, WOP_V128CONST, &s)) {
        VTRACE(t, -1, WOP_V128CONST, WOP_DROP, WOP_END, -2);
    }
    VMAL(t, "integer representation too long",
         0x00, 0xfd,0x8c,0x80,0x80,0x80,0x80,0x00, 0x0b);
    VMAL(t, "integer too large", 0x00, 0xfd,0x8c,0x80,0x80,0x80,0x10, 0x0b);
    VOK(t, 0x00, 0x41,0x00, 0xfd,0x8f,0x80,0x00, 0x1a, 0x0b);  // i8x16.splat

    // Truncated in the opcode or an immediate, even where validation
    // would fail
    VMAL(t, 0, 0x00, 0xfd);
    VMAL(t, 0, 0x00, 0xfd,0x80);
    VMAL(t, 0, 0x00, 0xfd,0x0c, 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0);
    VMAL(t, 0, 0x00, 0xfd,0x0d, 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0);
    VMAL(t, 0, 0x00, 0xfd,0x0d, 32,0,0,0,0,0,0,0,0,0,0,0,0,0,0);
    VMAL(t, 0, 0x00, 0xfd,0x15);
    VMAL(t, 0, 0x00, 0xfd,0x00, 0x04);
    VMAL(t, 0, 0x00, 0xfd,0x00, 0x04,0x80);
    VMAL(t, 0, 0x00, 0xfd,0x54, 0x00,0x00);
    t->m.nmems = 0;
    VMAL(t, 0, 0x00, 0xfd,0x54, 0x00,0x00);          // not unknown memory
    VMAL(t, 0, 0x00, 0xfd,0x54, 0x05,0x00);          // nor alignment
    VMAL(t, "malformed memop flags", 0x00, 0xfd,0x54, 0x20,0x00, 0x00, 0x0b);
    VMAL(t, "malformed memop flags", 0x00, 0xfd,0x54, 0x20);
    t->m.nmems = 1;

    // Without the SIMD feature, 0xFD is no prefix
    t->m.features = SWASHM_F_MVP | SWASHM_F_POSTMVP;
    VMAL(t, "illegal opcode", 0x00, 0x41,0x00, 0xfd,0x0f, 0x1a, 0x0b);
    t->m.features = SWASHM_F_V2;
}


// The order of checks within one instruction

static void unit_sorder(VT *t)
{
    // v128.load8_lane: memory, then alignment, then lane, then types
    t->m.nmems = 0;
    VBAD(t, "unknown memory 0", 0x00, 0xfd,0x54, 0x01,0x00, 16, 0x0b);
    t->m.nmems = 1;
    VBAD(t, "alignment must not be larger than natural",
         0x00, 0xfd,0x54, 0x01,0x00, 16, 0x0b);
    VBAD(t, "invalid lane index", 0x00, 0xfd,0x54, 0x00,0x00, 16, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0xfd,0x54, 0x00,0x00, 15, 0x0b);

    // A shuffle's lanes before its operands, any one of them
    VBAD(t, "invalid lane index", 0x00, 0xfd,0x0d,
         0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,32, 0x0b);
    VBAD(t, "invalid lane index", 0x00, 0xfd,0x0d,
         255,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15, 0x0b);
    VOK(t, 0x00, 0xfd,0x0c, 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
                 0xfd,0x0c, 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
                 0xfd,0x0d, 31,0,30,1,29,2,28,3,16,15,17,14,18,13,0,31,
                 0x1a, 0x0b);

    // The first error wins: a bad lane after a type error is not seen
    VBAD(t, "type mismatch", 0x00, 0x41,0x00, 0xfd,0x4d, 0xfd,0x15,16,
         0x0b);

    // Offsets: the instruction's first byte for validation, the bad
    // byte for decoding
    SB s = unit_sstart();
    unit_spush(&s, 'i');
    unit_sop(&s, WOP_I8X16EXTRACTLANES, 0, 0);
    unit_sbyte(&s, 0x0b);
    SBAD(t, WOP_I8X16EXTRACTLANES, &s, "type mismatch", 3);
    VCASE(t, SWASHM_MALFORMED, "malformed memop flags",
          0x00, 0x41,0x00, 0xfd,0x00, 0xa0,0x00, 0x00, 0x1a, 0x0b);
    expect(t->ld.err.offset == 6);
}


// Operand slots: a v128 takes two

static void unit_sslots(VT *t)
{
    // (param v128) (result v128): stackbase 2
    t->functypes[1] = 5;
    u8 body[] = {0x00,
                 0x20,0x00,                         // local.get 0
                 0xfd,0x1b,0x03,                    // i32x4.extract_lane 3
                 0xfd,0x0f,                         // i8x16.splat
                 0xfd,0x0c, 1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,
                 0xfd,0x0d, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,
                 0x41,0x05, 0xfd,0x6b,              // i8x16.shl
                 0x41,0x00, 0xfd,0x55,0x00,0x00,0x07,   // v128.load16_lane
                 0x0b};
    xcpy(unit_vbody, body, countof(body));
    unit_vgo(t, 0, 0);                  // just to set up the arenas
    Loader *ld = &t->ld;
    *ld = Loader{};
    ld->m        = &t->m;
    ld->perm     = &t->perm;
    ld->scratch  = &t->scratch;
    ld->base     = unit_vbody;
    ld->len      = countof(body);
    ld->work     = 1<<20;
    ld->refs     = t->refs;
    ld->datacount = 2;
    byte  *mark = t->scratch.end;
    Reader r    = {unit_vbody, unit_vbody+countof(body), unit_vbody, &ld->err};
    Xlat   x    = {};
    Vstate v    = {};
    expect(vstart(&x, ld, 1, &r, &t->code, &v));
    expect(x.stackbase==2 && x.top==2);

    vstep(&x, &r);                      // local.get 0
    expect(x.nopd==1 && x.top==4);
    vstep(&x, &r);                      // i32x4.extract_lane
    expect(x.wop == WOP_I32X4EXTRACTLANE);
    expect(x.nopd==1 && x.top==3 && x.opd[0].type==VT_I32);
    expect(x.opd[0].slot==2 && x.opd[0].kind==E_TEMP);
    vstep(&x, &r);                      // i8x16.splat
    expect(x.nopd==1 && x.top==4 && x.opd[0].type==VT_V128);
    vstep(&x, &r);                      // v128.const
    expect(x.wop == WOP_V128CONST);
    expect(x.nopd==2 && x.top==6 && x.opd[1].type==VT_V128);
    expect(x.opd[1].slot==4 && x.opd[1].kind==E_TEMP);
    vstep(&x, &r);                      // i8x16.shuffle
    expect(x.wop == WOP_I8X16SHUFFLE);
    expect(x.nopd==1 && x.top==4 && x.opd[0].slot==2);
    vstep(&x, &r);                      // i32.const 5
    expect(x.nopd==2 && x.top==5 && x.opd[1].slot==4);
    vstep(&x, &r);                      // i8x16.shl
    expect(x.nopd==1 && x.top==4 && x.opd[0].type==VT_V128);
    vstep(&x, &r);                      // i32.const 0, on top
    vstep(&x, &r);                      // load16_lane wants the v128 on top
    expect(ld->err.status==SWASHM_INVALID && x.nopd==2);
    expect(streq(ld->err.message, cstr("type mismatch")));
    expect(ld->err.offset == countof(body)-6);
    t->scratch.end = mark;
    t->functypes[1] = 0;

    // The hooks see the operands in place: i8x16.replace_lane's two
    // entries at slots 0 and 2, top 3
    VOK(t, 0x00, 0xfd,0x0c, 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
           0x41,0x07, 0xfd,0x17,0x0f, 0x1a, 0x0b);
    Vtrace *tr = t->v.trace;
    expect(t->v.nhooks == 7);
    expect(tr[3].wop==WOP_I8X16REPLACELANE && tr[3].nopd==2 && tr[3].top==3);
    expect(tr[4].wop==WOP_DROP && tr[4].nopd==1 && tr[4].top==2);
}

// A v128 result past the frame bound, from a row that pops less than it
// pushes: (param v128) (result v128), k copies of the param, then
// i8x16.splat of an i32.
static void unit_sframe(VT *t)
{
    t->functypes[1] = 5;
    for (i32 k = 32765; k <= 32766; k++) {
        i32 n = 0;
        unit_vbody[n++] = 0x00;
        for (i32 i = 0; i < k; i++) {
            unit_vbody[n++] = 0x20;
            unit_vbody[n++] = 0x00;
        }
        unit_vbody[n++] = 0x41;
        unit_vbody[n++] = 0x00;
        i32 at = n;
        unit_vbody[n++] = 0xfd;
        unit_vbody[n++] = 0x0f;
        for (i32 i = 0; i < k; i++) {
            unit_vbody[n++] = 0x1a;
        }
        unit_vbody[n++] = 0x0b;
        t->scratchcap = 96*n + (4<<20);
        Err e = unit_vgo(t, n, n);
        if (k == 32765) {
            expect(e.status == SWASHM_OK);  // top 65,534
        } else {
            expect(e.status==SWASHM_LIMIT && e.offset==at);
            expect(streq(e.message, cstr("function frame too large")));
        }
    }
    t->scratchcap   = 16<<20;
    t->functypes[1] = 0;
}


// Cases from the spec suite (ref/spec-2.0/test/core/simd), as wast2json
// encodes them

#define V0 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0
#define VCONST 0xfd,0x0c, V0

static void unit_sspec(VT *t)
{
    // simd_lane.wast
    t->functypes[1] = 6;                                // (result i32)
    VBAD(t, "invalid lane index", 0x00, VCONST, 0xfd,0x15,16, 0x0b);  // 432
    VBAD(t, "invalid lane index", 0x00, VCONST, 0xfd,0x16,255, 0x0b); // 435
    VBAD(t, "invalid lane index", 0x00, VCONST, 0xfd,0x18,8, 0x0b);   // 463
    VBAD(t, "invalid lane index", 0x00, VCONST, 0xfd,0x1b,4, 0x0b);   // 465
    VBAD(t, "type mismatch", 0x00, 0x41,0x00, 0xfd,0x15,0, 0x0b);     // 477
    VBAD(t, "type mismatch", 0x00, 0x42,0x00, 0xfd,0x16,0, 0x0b);     // 478
    VBAD(t, "type mismatch", 0x00, 0xfd,0x15,0, 0x0b);                // 909
    VOK(t, 0x00, VCONST, 0xfd,0x15,15, 0x0b);
    t->functypes[1] = 8;                                // (result v128)
    VBAD(t, "invalid lane index",                                     // 444
         0x00, VCONST, 0x41,0x01, 0xfd,0x17,16, 0x0b);
    VBAD(t, "invalid lane index",                                     // 456
         0x00, VCONST, 0x42,0x01, 0xfd,0x1e,2, 0x0b);
    VBAD(t, "type mismatch",                                          // 483
         0x00, 0x41,0x00, 0x41,0x01, 0xfd,0x17,0, 0x0b);
    VBAD(t, "type mismatch",                                          // 494
         0x00, VCONST, 0x43,0,0,0x80,0x3f, 0xfd,0x17,0, 0x0b);
    VBAD(t, "type mismatch",                                          // 500
         0x00, VCONST, 0x42,0x01, 0xfd,0x22,0, 0x0b);
    VBAD(t, "type mismatch", 0x00, 0x41,0x01, VCONST, 0xfd,0x0e, 0x0b);   // 503
    VBAD(t, "type mismatch", 0x00, VCONST, 0x41,0x02, 0xfd,0x0e, 0x0b);   // 505
    VBAD(t, "type mismatch",                                          // 507
         0x00, 0x43,0,0,0x40,0x40, VCONST,
         0xfd,0x0d, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15, 0x0b);
    VBAD(t, "invalid lane index",                                     // 529
         0x00, VCONST, VCONST,
         0xfd,0x0d, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,255, 0x0b);
    VBAD(t, "type mismatch", 0x00, VCONST, 0xfd,0x17,0, 0x0b);        // 1061

    // simd_align.wast: alignment before the missing result (57)
    t->functypes[1] = 0;
    VBAD(t, "alignment must not be larger than natural",              // 53
         0x00, 0x41,0x00, 0xfd,0x00,0x05,0x00, 0x1a, 0x0b);
    VBAD(t, "alignment must not be larger than natural",              // 57
         0x00, 0x41,0x00, VCONST, 0xfd,0x0b,0x05,0x00, 0x0b);
    t->functypes[1] = 8;
    VBAD(t, "alignment must not be larger than natural",              // 61
         0x00, 0x41,0x00, 0xfd,0x01,0x04,0x00, 0x0b);
    VBAD(t, "alignment must not be larger than natural",              // 85
         0x00, 0x41,0x00, 0xfd,0x07,0x01,0x00, 0x0b);
    VBAD(t, "alignment must not be larger than natural",              // 97
         0x00, 0x41,0x00, 0xfd,0x0a,0x04,0x00, 0x0b);
    VOK(t, 0x00, 0x41,0x00, 0xfd,0x0a,0x03,0x00, 0x0b);

    // simd_load8_lane.wast and simd_store64_lane.wast: (param v128)
    // (result v128)
    t->functypes[1] = 5;
    VBAD(t, "type mismatch",                                          // 283
         0x00, 0x20,0x00, 0x41,0x00, 0xfd,0x54,0x00,0x00,0, 0x0b);
    VBAD(t, "invalid lane index",                                     // 289
         0x00, 0x41,0x00, 0x20,0x00, 0xfd,0x54,0x00,0x00,16, 0x0b);
    VBAD(t, "alignment must not be larger than natural",              // 295
         0x00, 0x41,0x00, 0x20,0x00, 0xfd,0x54,0x01,0x00,0, 0x0b);
    VOK(t, 0x00, 0x41,0x00, 0x20,0x00, 0xfd,0x54,0x00,0x00,15, 0x0b);
    VBAD(t, "type mismatch",                                          // 115
         0x00, 0x20,0x00, 0x41,0x00, 0xfd,0x5b,0x03,0x00,0, 0x0b);
    VBAD(t, "invalid lane index",                                     // 121
         0x00, 0x41,0x00, 0x20,0x00, 0xfd,0x5b,0x03,0x00,2, 0x0b);
    VBAD(t, "alignment must not be larger than natural",              // 127
         0x00, 0x41,0x00, 0x20,0x00, 0xfd,0x5b,0x04,0x00,0, 0x0b);
    VBAD(t, "type mismatch",            // the store leaves no result
         0x00, 0x41,0x00, 0x20,0x00, 0xfd,0x5b,0x03,0x00,1, 0x0b);
    t->functypes[1] = 0;
}

#undef VCONST
#undef V0

static void unit_simdv()
{
    static VT fixture;
    VT *t = &fixture;
    unit_vinit(t);

    if (!unit_vreader()) {
        // M0's stub reader fails the body at its first read
        VCASE(t, SWASHM_LIMIT, "not implemented", 0x00, 0xfd,0x0e, 0x0b);
        return;
    }
    unit_srows(t);
    unit_sopcodes(t);
    unit_sorder(t);
    unit_sslots(t);
    unit_sframe(t);
    unit_sspec(t);
}
