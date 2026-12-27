// interp.cpp: the interpreter: run(), its registers, macros and exits
//
// One function, run(), executes linked IR by computed goto (§7.1). Its
// handlers live in the h_*.inc fragments, one owner each, and use only
// the registers, scratch variables and macros defined here: that
// vocabulary is frozen (§12.1). Handlers that charge fuel decide, then
// charge, then write, so a refuel can rerun them from the start.
//
// Entry. invoke (api.cpp) points x->r at the exec stub, [ENTER][EXIT],
// with x->r.target the callee and x->r.fp its arguments; a resume calls
// run() again on the registers a stop left. Either way run() starts with
// an empty fuel register, so its first charge refuels, which is where
// interrupts and stops happen.
//
// Exits. EXIT returns SWASHM_OK; trap, exhausted, refuel's stops and
// hoststatus fold the fuel register into x->fuel, sync the registers
// into x->r, and return a status. The caller of run() unwinds: on
// anything but a resumable stop it resets x->r.rec and x->r.top to the
// activation's base. unimplemented is a reserved exit that traps with
// SWASHM_TRAP_INTERNAL; no handler reaches it since M3, and it is kept
// (§17) for future feature-gated ops.
//
// Host calls (§7.4) leave through hostcall with ip still at the call
// instruction, so a stop reruns the call on resume. callhost runs the
// host function; a host function may call back into this exec, which
// runs a nested run() activation above x->r.top and x->r.rec, and
// leaves x->r as it found it.
//
// SWASHM_TEST builds check every slot operand against the current
// frame's size (§7.7 rule 7): tframe is the running function's
// frameslots, from its Code at every call and from codeat after every
// return and at entry, or unchecked where no Code holds ip (the stub,
// hand-built tests). NEXT, JUMP, calls and returns also call the chaos
// hook (§9.5) when a test sets one: it scribbles on the current frame's
// slots between instructions, which the handlers must survive (§4.7).
//
// This is free and unencumbered software released into the public domain.

#ifdef SWASHM_TEST
// The chaos hook: hand the current frame's slots to the test. Frames are
// found by ip; the exec stub and host functions have none.
[[gnu::noinline]]
static void testchaos(swashm_Instance *inst, Cell *ip, u64 *fp)
{
    Code *c = codeat(inst->module, ip);
    if (c) {
        testhooks.chaos(testhooks.chaosctx, fp, c->frameslots);
    }
}

// The frame size slot operands are checked against: the frameslots of
// the Code holding ip, or no limit outside module code.
[[gnu::noinline]]
static i32 testframe(swashm_Instance *inst, Cell *ip)
{
    Code *c = codeat(inst->module, ip);
    return c ? c->frameslots : 0x10000;
}

// A checked slot operand. A call, not an inline conditional: clang -O0
// gives every conditional's value a stack slot of its own, which made
// the test library's run() frame 41 KB, past Windows' 1 MiB main stack
// at 24 reentries (tests/wast/host.wast). Here only a value live across
// a check takes one: 11 KB, gated by gate-frames-test-O0.
[[gnu::noinline]]
static u64 *testslot(u64 *fp, iz s, i32 n)
{
    if (s<0 || s>=n) {
        __builtin_trap();
    }
    return fp + s;
}
#endif

// The fuel left after paying c, for CHARGE. At -O2 it inlines to the
// subtraction; at -O0 the call keeps the difference out of run()'s frame
// (§7.7): GCC on ppc32 and armhf gives every 64-bit result its own slot.
static i64 fuelleft(i64 fuel, i64 c)
{
    return fuel - c;
}

// Whether the next PROBE is to stop: swashm_debugpause, or an abort. Out
// of run() for its frame too: at -O0 the builtin takes a slot there, and
// that one slot made clang on AArch64 reach every local through an
// address it reloads first, which cost all of run() 1.6 times the cycles.
static i32 dbgpaused(swashm_Exec *x)
{
    return __atomic_load_n(&x->dbgpause, __ATOMIC_RELAXED);
}

// Does an n-byte access at ea run past size? Likewise out of line at -O0,
// where clang on ppc32 spills a 64-bit compare's blocks (§7.7).
static b32 memout(u64 ea, u64 n, u64 size)
{
    return ea + n > size;
}

// -O0 (§7.7; §10.2: within 5x of -O2). Unoptimized, every helper call
// is a real call with a frame of its own, and the hot ones (the bounds
// compare, the fuel subtraction, little-endian loads and stores, float
// arithmetic) cost the kernels more than the handlers around them. So in
// 64-bit -O0 builds, O0INLINE, run() defines macros over those helpers'
// names (below its registers), each one expression with no locals and
// the same bits: the float operations are one asm instruction where FOP
// uses one, so operand order holds, through run()'s scratch tf. There
// PUT also skips acc, and NEXT and JUMP dispatch on their own (DISPATCH).
// 32-bit hosts keep the calls and acc, which keep their -O0 frames under
// the gate, and hosts where FOPASM is 0 keep the float calls. Optimized
// builds never see any of this.
#if !defined(__OPTIMIZE__) && __SIZEOF_POINTER__ == 8
#  define O0INLINE 1
typedef u16 U16u __attribute((aligned(1), may_alias));  // unaligned
typedef u32 U32u __attribute((aligned(1), may_alias));
typedef u64 U64u __attribute((aligned(1), may_alias));
#  if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
#    define O0LE16(v) __builtin_bswap16(v)
#    define O0LE32(v) __builtin_bswap32(v)
#    define O0LE64(v) __builtin_bswap64(v)
#  else
#    define O0LE16(v) (v)
#    define O0LE32(v) (v)
#    define O0LE64(v) (v)
#  endif
#  if defined(__aarch64__)
#    define O0FOP(op, w, a, b)                                              \
        ({ __asm__("f" #op " %" #w "0, %" #w "1, %" #w "2"                  \
                   : "=w"(tf) : "w"(a), "w"(b)); tf; })
#    define O0FOP32(op, a, b) (u32)O0FOP(op, s, (u32)(a), (u32)(b))
#    define O0FOP64(op, a, b) O0FOP(op, d, (u64)(a), (u64)(b))
#  elif defined(__SSE2_MATH__) && defined(__AVX__)
#    define O0FOP(op, a, b)                                                 \
        ({ __asm__("v" #op " {%2, %1, %0|%0, %1, %2}"                       \
                   : "=x"(tf) : "x"(a), "x"(b)); tf; })
#    define O0FOP32(op, a, b) (u32)O0FOP(op##ss, (u32)(a), (u32)(b))
#    define O0FOP64(op, a, b) O0FOP(op##sd, (u64)(a), (u64)(b))
#  elif defined(__SSE2_MATH__)
#    define O0FOP(op, a, b)                                                 \
        ({ __asm__(#op " {%2, %0|%0, %2}"                                   \
                   : "=x"(tf) : "0"(a), "x"(b)); tf; })
#    define O0FOP32(op, a, b) (u32)O0FOP(op##ss, (u32)(a), (u32)(b))
#    define O0FOP64(op, a, b) O0FOP(op##sd, (u64)(a), (u64)(b))
#  endif
#else
#  define O0INLINE 0
#endif

// The M7 memory and table ops, out of line (§11.4 "Handlers"): every
// MEMX and LANEMEMX access, MEMSIZEM, MEMGROWM, MEMFILLM, MEMCOPYM,
// MEMINITM and the TABLE*64 family. run() gives each a two-instruction
// entry that puts its op in t0 and joins one shared block, which calls
// memxop: under GCC, run()'s layout of the 2.0 handlers moves with every
// block it holds (§17, M7), so the new ops keep as little of run() as
// they can. Same semantics, traps and fuel as the handlers they replace:
// checks, then the charge, compare-first, then the writes, so a refuel
// reruns the op from the start.
//
// Returns the fuel register after the charge, >= 0, and run() steps ip
// past the op; or, negative, the trap code negated (-1 to -63), or -64
// less the charge that failed, for run() to refuel and rerun the op.
// Nothing is written on either failure. One i64, as callhost returns:
// run()'s side stays a call that passes the fuel register and takes it
// back, with no struct in its frame.
[[gnu::noinline, gnu::cold]]
static i64 memxop(swashm_Instance *inst, Cell *ip, u64 *fp, i64 fuel, i32 op)
{
    #ifdef SWASHM_TEST
    i32 frame = testframe(inst, ip);        // slot checks (§7.7 rule 7)
    #  define XS(s) (*testslot(fp, (s), frame))
    #else
    #  define XS(s) fp[s]
    #endif
    #define XA      XS(ip[1].r.a)
    #define XB      XS(ip[1].r.b)
    #define XC      XS(ip[1].r.c)
    #define XD      XS(ip[1].r.d)
    #define XVD     (&XS(ip[1].r.d + 1) - 1)    // v128 operands: two slots
    #define XVB     (&XS(ip[1].r.b + 1) - 1)
    #define XLANE   ip[1].r.c
    #define XTRAP(k)    return -(i64)(k)
    #ifndef SWASHM_BENCH_NOFUEL
    #  define XCHARGE(n)                                                    \
        do { if ((i64)(n) > fuel) return -64 - (i64)(n);                   \
             fuel -= (i64)(n); } while (0)
    #else
    #  define XCHARGE(n)  (void)(n)
    #endif

    swashm_Memory *m   = 0;
    swashm_Table  *tab = 0;
    u8            *p   = 0;
    u64            n   = 0;
    u64            t0  = 0;
    u64            t1  = 0;
    switch (op) {
    case IR_I32LOADM:   case IR_I32LOAD8SM:  case IR_I32LOAD8UM:
    case IR_I32LOAD16SM:case IR_I32LOAD16UM: case IR_I64LOADM:
    case IR_I64LOAD8SM: case IR_I64LOAD16SM: case IR_I64LOAD32SM:
    case IR_I32STOREM:  case IR_I64STOREM:   case IR_I32STORE8M:
    case IR_I32STORE16M:
    case IR_V128LOADM:       case IR_V128LOAD8X8SM:   case IR_V128LOAD8X8UM:
    case IR_V128LOAD16X4SM:  case IR_V128LOAD16X4UM:  case IR_V128LOAD32X2SM:
    case IR_V128LOAD32X2UM:  case IR_V128LOAD8SPLATM: case IR_V128LOAD16SPLATM:
    case IR_V128LOAD32SPLATM:case IR_V128LOAD64SPLATM:case IR_V128LOAD32ZEROM:
    case IR_V128LOAD64ZEROM: case IR_V128STOREM:
    case IR_V128LOAD8LANEM:  case IR_V128LOAD16LANEM: case IR_V128LOAD32LANEM:
    case IR_V128LOAD64LANEM: case IR_V128STORE8LANEM: case IR_V128STORE16LANEM:
    case IR_V128STORE32LANEM:case IR_V128STORE64LANEM:
        switch (op) {
        case IR_I32LOAD8SM:  case IR_I32LOAD8UM:  case IR_I64LOAD8SM:
        case IR_I32STORE8M:  case IR_V128LOAD8SPLATM:
        case IR_V128LOAD8LANEM: case IR_V128STORE8LANEM:
            n = 1;
            break;
        case IR_I32LOAD16SM: case IR_I32LOAD16UM: case IR_I64LOAD16SM:
        case IR_I32STORE16M: case IR_V128LOAD16SPLATM:
        case IR_V128LOAD16LANEM: case IR_V128STORE16LANEM:
            n = 2;
            break;
        case IR_I32LOADM:    case IR_I64LOAD32SM: case IR_I32STOREM:
        case IR_V128LOAD32SPLATM: case IR_V128LOAD32ZEROM:
        case IR_V128LOAD32LANEM:  case IR_V128STORE32LANEM:
            n = 4;
            break;
        case IR_V128LOADM:   case IR_V128STOREM:
            n = 16;
            break;
        default:
            n = 8;
        }
        p = memxea(inst, ip, XA, n);        // bulk.cpp: the §11.4 check
        if (!p) XTRAP(SWASHM_TRAP_MEMORY);
        switch (op) {
        case IR_I32LOADM:    XD = load32(p);                        break;
        case IR_I64LOADM:    XD = load64(p);                        break;
        case IR_I32LOAD8SM:  XD = (u32)(i32)(i8)p[0];               break;
        case IR_I32LOAD8UM:  XD = p[0];                             break;
        case IR_I32LOAD16SM: XD = (u32)(i32)(i16)load16(p);         break;
        case IR_I32LOAD16UM: XD = load16(p);                        break;
        case IR_I64LOAD8SM:  XD = (u64)(i64)(i8)p[0];               break;
        case IR_I64LOAD16SM: XD = (u64)(i64)(i16)load16(p);         break;
        case IR_I64LOAD32SM: XD = (u64)(i64)(i32)load32(p);         break;
        case IR_I32STOREM:   store32(p, (u32)XD);                   break;
        case IR_I64STOREM:   store64(p, XD);                        break;
        case IR_I32STORE8M:  p[0] = (u8)XD;                         break;
        case IR_I32STORE16M: store16(p, (u16)XD);                   break;
        case IR_V128LOADM:        v128load(XVD, p);                 break;
        case IR_V128LOAD8X8SM:    v128load8x8s(XVD, p);             break;
        case IR_V128LOAD8X8UM:    v128load8x8u(XVD, p);             break;
        case IR_V128LOAD16X4SM:   v128load16x4s(XVD, p);            break;
        case IR_V128LOAD16X4UM:   v128load16x4u(XVD, p);            break;
        case IR_V128LOAD32X2SM:   v128load32x2s(XVD, p);            break;
        case IR_V128LOAD32X2UM:   v128load32x2u(XVD, p);            break;
        case IR_V128LOAD8SPLATM:  v128load8splat(XVD, p);           break;
        case IR_V128LOAD16SPLATM: v128load16splat(XVD, p);          break;
        case IR_V128LOAD32SPLATM: v128load32splat(XVD, p);          break;
        case IR_V128LOAD64SPLATM: v128load64splat(XVD, p);          break;
        case IR_V128LOAD32ZEROM:  v128load32zero(XVD, p);           break;
        case IR_V128LOAD64ZEROM:  v128load64zero(XVD, p);           break;
        case IR_V128STOREM:       v128store(p, XVD);                break;
        case IR_V128LOAD8LANEM:   v128load8lane(XVD, XVB, p, XLANE);    break;
        case IR_V128LOAD16LANEM:  v128load16lane(XVD, XVB, p, XLANE);   break;
        case IR_V128LOAD32LANEM:  v128load32lane(XVD, XVB, p, XLANE);   break;
        case IR_V128LOAD64LANEM:  v128load64lane(XVD, XVB, p, XLANE);   break;
        case IR_V128STORE8LANEM:  v128store8lane(p, XVB, XLANE);        break;
        case IR_V128STORE16LANEM: v128store16lane(p, XVB, XLANE);       break;
        case IR_V128STORE32LANEM: v128store32lane(p, XVB, XLANE);       break;
        case IR_V128STORE64LANEM: v128store64lane(p, XVB, XLANE);       break;
        }
        break;

    case IR_MEMSIZEM:                       // ri.d pages; ri.i memory
        XD = inst->mems[ip[1].ri.i]->size >> 16;
        break;
    case IR_MEMGROWM:                       // ri.d old pages or -1, ri.a n;
        m  = inst->mems[ip[1].ri.i];        //   ri.i memory
        t0 = memgrowpages(m, XA);
        if (t0 != ~(u64)0) {                // all ones: refused, no charge
            XCHARGE(t0 * 2048);             // t0 < 2^48
        }
        XD = memgrowx(inst->store, m, t0);  // run() reloads mem, memsize
        break;
    case IR_MEMFILLM:                       // r.a d, r.b value, r.c n;
        m  = inst->mems[ip[2].w.lo];        //   w.lo memory
        t1 = memx(m, XC);
        if (memxout(m, XA, t1)) XTRAP(SWASHM_TRAP_MEMORY);
        XCHARGE(t1 / 32);
        xset(memxp(m, XA), (u8)XB, (iz)t1);
        break;
    case IR_MEMCOPYM:                       // r.a d, r.b s, r.c n;
        m  = inst->mems[ip[2].w.lo];        //   w.lo dst, w.hi src
        t1 = memxlen(m, inst->mems[ip[2].w.hi], XC);
        if (memxout(m, XA, t1) || memxout(inst->mems[ip[2].w.hi], XB, t1)) {
            XTRAP(SWASHM_TRAP_MEMORY);
        }
        XCHARGE(t1 / 32);
        xmov(memxp(m, XA), memxp(inst->mems[ip[2].w.hi], XB), (iz)t1);
        break;
    case IR_MEMINITM:                       // r.a d, r.b s, r.c n;
        m  = inst->mems[ip[2].w.hi];        //   w.lo data, w.hi memory
        t0 = (u32)XB;
        t1 = (u32)XC;
        if (t0+t1 > datalen(inst, ip[2].w.lo) || memxout(m, XA, t1)) {
            XTRAP(SWASHM_TRAP_MEMORY);
        }
        XCHARGE(t1 / 32);
        xcpy(memxp(m, XA),
             inst->module->datas[ip[2].w.lo].bytes.data + (uptr)t0, (iz)t1);
        break;

    // The 64 forms: a table never holds 2^32 or more elements
    // (store.cpp), so an i64 index or length of 2^32 or more is out of
    // bounds, with the trap its 2.0 form gives one past the end; below
    // that, each is its 2.0 handler (h_ref.inc), checks in its order.
    case IR_TABLEGET64:                     // ri.d value, ri.a i; ri.i table
        tab = inst->tables[ip[1].ri.i];
        t0  = XA;
        if (t0 >= tab->size) XTRAP(SWASHM_TRAP_TABLE);
        XD = tab->elems[(uptr)t0];
        break;
    case IR_TABLESET64:                     // ri.d value, ri.a i; ri.i table
        tab = inst->tables[ip[1].ri.i];
        t0  = XA;
        if (t0 >= tab->size) XTRAP(SWASHM_TRAP_TABLE);
        if (badref(inst->store, tab, XD)) XTRAP(SWASHM_TRAP_INTERNAL);
        tab->elems[(uptr)t0] = XD;
        if (gcisyoung(&inst->store->gc, XD)) {  // M12: the barrier
            gcremember(inst->store, 0, tab);
        }
        break;
    case IR_TABLEGROW64:                    // r.d old size or -1, r.a init,
        tab = inst->tables[ip[2].w.lo];     //   r.b n; w.lo table
        if (badref(inst->store, tab, XA)) XTRAP(SWASHM_TRAP_INTERNAL);
        t0 = XB;
        t1 = tab->size;                     // below 2^32, and max too
        if (t0 > 0xffffffff - t1 || t1+t0 > inst->store->conf.tableelems ||
            t0 > tab->max - t1) {
            XD = ~(u64)0;                   // refused: no charge
            break;
        }
        XCHARGE(t0 / 4);
        if (t0) {
            t1 = (u64)tablegrow(inst->store, tab, t0, XA);
        }
        XD = t1;                            // -1 stays all ones
        break;
    case IR_TABLEFILL64:                    // r.a i, r.b value, r.c n;
        tab = inst->tables[ip[2].w.lo];     //   w.lo table
        t0  = XA;
        t1  = XC;
        if (t0 > tab->size || t1 > tab->size - t0) {
            XTRAP(SWASHM_TRAP_TABLE);
        }
        if (badref(inst->store, tab, XB)) XTRAP(SWASHM_TRAP_INTERNAL);
        XCHARGE(t1 / 4);
        tablefill(tab, t0, XB, t1);
        break;
    case IR_TABLECOPY64:                    // r.a d, r.b s, r.c n;
        tab = inst->tables[ip[2].w.lo];     //   w.lo dst, w.hi src
        t1  = tabxlen(tab, inst->tables[ip[2].w.hi], XC);
        if (tabx(tab, XA) > 0xffffffff || t1 > 0xffffffff ||
            tabx(inst->tables[ip[2].w.hi], XB) > 0xffffffff) {
            XTRAP(SWASHM_TRAP_TABLE);       // d, s by their own types
        }
        if (tabfam(tab) != tabfam(inst->tables[ip[2].w.hi])) {
            XTRAP(SWASHM_TRAP_INTERNAL);
        }
        t0 = (u32)XA;                       // then TABLECOPY's own reads
        n  = (u32)XB;
        t1 = (u32)XC;
        if (t0+t1 > tab->size || n+t1 > inst->tables[ip[2].w.hi]->size) {
            XTRAP(SWASHM_TRAP_TABLE);
        }
        XCHARGE(t1 / 4);
        tablecopy(tab, t0, inst->tables[ip[2].w.hi], n, t1);
        break;
    case IR_TABLEINIT64:                    // r.a d, r.b s, r.c n;
        tab = inst->tables[ip[2].w.hi];     //   w.lo elem, w.hi table
        if (XA > 0xffffffff) XTRAP(SWASHM_TRAP_TABLE);
        if (tabfam(tab) != segfam(inst, inst->module->elems+ip[2].w.lo)) {
            XTRAP(SWASHM_TRAP_INTERNAL);
        }
        t0 = (u32)XB;
        t1 = (u32)XC;
        if (t0+t1 > elemlen(inst, ip[2].w.lo) || XA + t1 > tab->size) {
            XTRAP(SWASHM_TRAP_TABLE);
        }
        XCHARGE(t1 / 4);
        if (!tableinitseg(inst, tab, XA, inst->module->elems+ip[2].w.lo,
                          t0, t1)) {
            XTRAP(SWASHM_TRAP_INTERNAL);
        }
        break;
    default:
        XTRAP(SWASHM_TRAP_INTERNAL);        // not an outlined op
    }
    return fuel;

    #undef XS
    #undef XA
    #undef XB
    #undef XC
    #undef XD
    #undef XVD
    #undef XVB
    #undef XLANE
    #undef XTRAP
    #undef XCHARGE
}

// GC objects (M11, §11.8). The handlers (h_gc.inc) and these helpers
// reach a field only after its word passed the cage check, so every
// pointer below lies in [top - ext, top). Fields are in host byte order
// at their offsets, and accessed through these unaligned may_alias
// types: a forged word may be misaligned, and the cage is u8 region
// memory. Data segments are little-endian, so array.new_data and
// array.init_data swap on big-endian hosts (gcdata).
typedef u16 GcField16 __attribute((aligned(1), may_alias));
typedef u32 GcField32 __attribute((aligned(1), may_alias));
typedef u64 GcField64 __attribute((aligned(1), may_alias));

// The cage checks and the allocation's arithmetic out of line, for
// 32-bit -O0 builds only (GCO0CALL, h_gc.inc), whose 64-bit compares
// and temporaries each took frame space in run(): with them inline the
// handlers grew its frame from 3040 to 6032 B on ppc32 (clang) and from
// 7248 to 9808 B on armhf (GCC), past the -O0 gates (§7.7); with these,
// 3280 and 8048 B. The integrated handlers grew armhf's to 8384 B (gate
// round r0); the array sizes, the segment range checks and the cast
// operands out of line (gcarraybytes, gcsrcout, gccastO0) took it to
// 8040 B, ppc32 clang to 3216 B. The checks answer with a 32-bit
// pointer, for run()'s pointer scratch e. Optimized and 64-bit -O0
// builds work inline, as h_gc.inc's macros spell out the same
// arithmetic. Like every GC helper they take x, never &x->gc: that
// address, computed once in run(), was a value clang x86-64 kept in a
// register throughout, putting fp on the stack (dispatch gate: 1626
// stack operands against 263).
#if !defined(__OPTIMIZE__) && __SIZEOF_POINTER__ == 4
#  define GCO0CALL 1

// The end of a struct field ending at fe in the object w names, or 0 if
// it fails the check (null, a forged word).
[[gnu::noinline]]
static u8 *gcfieldend(swashm_Exec *x, u32 w, u32 fe)
{
    u64 u = (u64)w - fe;
    return u > x->gc.ext - fe ? 0 : x->gc.top - u;
}

// Element i of s bytes of the array w names, or: 0 if the header fails
// the check, 1 if i is past the length, 2 if the element is not inside
// the object (a forged header).
[[gnu::noinline]]
static u8 *gcelemat(swashm_Exec *x, u32 w, u32 i, u32 s)
{
    u64 u = (u64)w - GC_ARRAYHEADER;
    if (u > x->gc.ext - GC_ARRAYHEADER) {
        return 0;
    }
    if (i >= *(GcField32 *)(x->gc.top - w + 4)) {
        return (u8 *)1;
    }
    if (((u64)i + 1)*s > u) {
        return (u8 *)2;
    }
    return x->gc.top - u + (u64)i*s;
}

// The header of the array w names, or 0 if it fails the check.
[[gnu::noinline]]
static u8 *gcheadat(swashm_Exec *x, u32 w)
{
    u64 u = (u64)w - GC_ARRAYHEADER;
    return u > x->gc.ext - GC_ARRAYHEADER ? 0 : x->gc.top - w;
}

// Would b more bytes pass the limit?
[[gnu::noinline]]
static b32 gcfull(swashm_Exec *x, u64 b)
{
    return x->gc.ext + b > x->gc.limit;
}

// An allocation's charge: b bytes' fuel and the debt.
[[gnu::noinline]]
static i64 gccost(swashm_Exec *x, u64 b)
{
    #ifndef SWASHM_BENCH_NOFUEL
    return (i64)(b / GC_BYTEFUEL) + x->debt;
    #else
    return (void)x, (i64)(b / GC_BYTEFUEL);
    #endif
}

// The bump: the new object's word.
[[gnu::noinline]]
static u64 gcbump(swashm_Exec *x, u64 b)
{
    return x->gc.ext += b;
}

// An array's bytes, and whether a source range passes a segment's
// length: h_gc.inc's GCARRAYBYTES and GCSRCOUT.
[[gnu::noinline]]
static u64 gcarraybytes(u32 n, i32 lg)
{
    u64 b = ((u64)n << lg) + GC_ARRAYHEADER;
    return (b + GC_GRAIN - 1) & ~(u64)(GC_GRAIN - 1);
}

[[gnu::noinline]]
static b32 gcsrcout(u32 s, u32 n, i32 lg, u64 len)
{
    return (u64)s + ((u64)n << lg) > len;
}

// The barrier's tests (M12): is v a young word (gcisyoung by the
// exec's boundary), does w name an old object? h_gc.inc's GCYOUNG32,
// GCYOUNG64 and GCOLD.
[[gnu::noinline]]
static b32 gcyoungO0(swashm_Exec *x, u64 v)
{
    return !(v & (GC_GRAIN-1)) && v>x->gc.old && v<=0xffffffffu;
}

[[gnu::noinline]]
static b32 gcoldO0(swashm_Exec *x, u32 w)
{
    return w <= x->gc.old;
}
#else
#  define GCO0CALL 0
#endif

// Store a slot's value in a field of storage kind k at p, the slot
// pair for a v128: the field's low bytes, a packed field's low bits.
static void gcput(u8 *p, i32 k, u64 *slot)
{
    switch (k) {
    case GK_I8:     p[0] = (u8)slot[0];                         break;
    case GK_I16:    *(GcField16 *)p = (u16)slot[0];             break;
    case GK_I32:
    case GK_ANY:    *(GcField32 *)p = (u32)slot[0];             break;
    case GK_V128:   *(GcField64 *)(p + 8) = slot[1];  [[fallthrough]];
    default:        *(GcField64 *)p = slot[0];
    }
}

// struct.new's generic form (STRUCTNEW): struct type d's fields from
// their slots, in order, into the object at p, of d->size bytes. d is
// the module's type, whose slot span the verifier checked (§6.13).
[[gnu::noinline]]
static void gcfields(u8 *p, DefType *d, u64 *slots)
{
    for (i32 i = 0; i < d->nparams; i++) {
        STEPS(1);
        FieldType f = d->fields[i];
        if (f.off + gksizes[f.kind] <= d->size) {   // as the layout says
            gcput(p + f.off, f.kind, slots);
        }
        slots += f.kind==GK_V128 ? 2 : 1;
    }
}

// STRUCTNEW4 and STRUCTNEW8: n fields of 4 or 8 bytes at p, from the n
// slots at slots. Written in the handler, each may_alias store made the
// compiler reload x->gc.top and the slot base for the next field.
// Inlined, the loops' vector forms cost run() registers (x86-64 clang:
// 343 stack-pointer operands to 1429, gate-dispatch-x64).
[[gnu::noinline]]
static void gcfields4(u8 *p, u64 *slots, i32 n)
{
    for (i32 i = 0; i < n; i++) {
        STEPS(1);
        *(GcField32 *)(p + 4*i) = (u32)slots[i];
    }
}

[[gnu::noinline]]
static void gcfields8(u8 *p, u64 *slots, i32 n)
{
    for (i32 i = 0; i < n; i++) {
        STEPS(1);
        *(GcField64 *)(p + 8*i) = slots[i];
    }
}

// The storage kind gcput uses for an array element of 1 << lg bytes,
// lg at most 4: exactly that many bytes.
static constexpr u8 gclgkinds[8] = {GK_I8, GK_I16, GK_I32, GK_I64, GK_V128};

// array.new and array.fill: n elements of 1 << lg bytes from p, each
// the value in slot v (v and the next for a v128 element).
[[gnu::noinline]]
static void gcsplat(u8 *p, u64 n, i32 lg, u64 *v)
{
    if (lg == 0) {
        xset(p, (u8)v[0], (iz)n);
        return;
    }

    // 16 bytes of elements in the host's byte order, stored whole, then
    // halves of it for the rest. One element at a time, with gcput's
    // switch in the loop, is what compilers leave as it is
    u64 lo = v[0];
    switch (lg) {
    case 1: lo = (u16)lo * 0x0001000100010001u; break;
    case 2: lo = (u32)lo * 0x0000000100000001u; break;
    }
    u64 hi  = lg==4 ? v[1] : lo;
    u64 len = n << lg;
    u64 i   = 0;
    STEPS(len/32);
    for (; len-i >= 16; i += 16) {
        xcpy(p+i, &lo, 8);
        xcpy(p+i+8, &hi, 8);
    }
    if (len-i >= 8) {
        gcput(p+i, GK_I64, &lo);
        i += 8;
    }
    if (len-i >= 4) {
        gcput(p+i, GK_I32, &lo);
        i += 4;
    }
    if (len-i >= 2) {
        gcput(p+i, GK_I16, &lo);
    }
}

// array.new_fixed: n elements of 1 << lg bytes from p, from n values in
// slots (two each for a v128).
[[gnu::noinline]]
static void gcslots(u8 *p, u64 *slots, u64 n, i32 lg)
{
    for (u64 i = 0; i < n; i++) {
        STEPS(1);
        gcput(p + (i<<lg), gclgkinds[lg&7], slots + (lg==4 ? 2*i : i));
    }
}

// array.new_data and array.init_data: n elements of 1 << lg bytes from
// the little-endian bytes at src, into host order. A v128 is copied as
// it is: a v128 slot pair holds the little-endian image of the vector
// on every host (simd.cpp), and gcput stores the pair as it is.
[[gnu::noinline]]
static void gcdata(u8 *p, u8 *src, u64 n, i32 lg)
{
    xcpy(p, src, (iz)(n << lg));
    #if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    i32 w = lg>3 ? 0 : lg;                  // bytes per swapped unit, log2
    for (u64 i = 0; w && i < n<<lg>>w; i++) {
        STEPS(1);
        u8 *q = p + (i<<w);
        switch (w) {
        case 1: *(GcField16 *)q = __builtin_bswap16(*(GcField16 *)q); break;
        case 2: *(GcField32 *)q = __builtin_bswap32(*(GcField32 *)q); break;
        case 3: *(GcField64 *)q = __builtin_bswap64(*(GcField64 *)q); break;
        }
    }
    #endif
}

// array.new_elem and array.init_elem: n words of element segment seg
// from item s, as elements of 1 << lg bytes from p (4 for the any
// hierarchy, 8 otherwise). An eager segment's words are in
// inst->elemwords; a lazy one's items are evaluated as table.init's are
// (§8.3). Returns 0 for an item it cannot evaluate, which only a broken
// invariant gives (an ITEM_EXPR item in a lazy segment), having written
// the elements before it.
[[gnu::noinline]]
static b32 gcelems(swashm_Instance *inst, u32 seg, u64 s, u64 n, u8 *p,
                   i32 lg)
{
    u64 *words = inst->elemwords ? inst->elemwords[seg] : 0;
    for (u64 k = 0; k < n; k++) {
        STEPS(1);
        u64 w[2] = {};
        if (words) {
            w[0] = words[s+k];
        } else {
            ElemItem item = inst->module->elems[seg].items[s+k];
            switch (item.op) {
            case ITEM_NULL:     break;
            case ITEM_FUNC:   w[0] = (u64)(uptr)inst->funcs[item.index]; break;
            case ITEM_GLOBAL: w[0] = inst->globals[item.index]->val[0];  break;
            default:            return 0;
            }
        }
        gcput(p + (k<<lg), gclgkinds[lg&7], w);
    }
    return 1;
}

// An abstract cast (REFTEST, REFCAST, BRONCAST, BRONCASTF): does word w
// pass class k, CK_* | CK_NULL (§11.8's table)? 1 or 0, or -1 for a
// word that looks like an object but fails the cage check: a broken
// invariant. A header's record is masked, so a forged one gives a wrong
// answer and no read outside the table.
[[gnu::noinline]]
static i32 gctest(swashm_Exec *x, u64 w, u32 k)
{
    GcView *g = &x->gc;
    if (!w) {
        return k>>8 & 1;                    // CK_NULL
    }
    switch (k & 0xff) {
    case CK_TOP:    return 1;
    case CK_I31:    return w & 1;
    case CK_EQ:
    case CK_STRUCT:
    case CK_ARRAY:  break;
    default:        return 0;               // CK_BOTTOM
    }
    if (w & 1) {
        return (k & 0xff) == CK_EQ;         // an i31
    }
    if ((w & (GC_GRAIN-1)) || w>0xffffffff) {
        return 0;                           // a host word
    }
    u64 u = w - GC_HEADER;                  // the record only
    if (u > g->ext - GC_HEADER) {
        return -1;
    }
    u32 r = *(GcField32 *)(g->top - w) & GC_TYPEMASK;
    if ((k & 0xff) == CK_EQ) {
        return r != GC_BOXREC;
    }
    u32 kind = g->tab[(r & g->tabmask) + GT_INFO] & 0x7f;
    return kind == ((k & 0xff)==CK_STRUCT ? GR_STRUCT : GR_ARRAY);
}

// A concrete cast (REFTESTT(N), REFCASTT(N), BRONCASTT, BRONCASTFT):
// does w have module type t, or a declared subtype? tk packs t (low 32
// bits) and dfin | GC_CASTNULL above it, four arguments in all, which
// Win64 passes in registers: dfin is the target's depth | GC_CASTFINAL,
// the IR's, which the verifier checked against t (at most
// SWASHM_MAXSUBDEPTH), and GC_CASTNULL admits null. A function type has
// no record: a funcref word, checked as CALLR checks it, by canonsub.
// 1 or 0, or -1 for a broken invariant, as gctest.
enum : u32 { GC_CASTNULL = 1<<9 };
static_assert(GC_CASTNULL == (u32)CK_NULL<<1, "BRONCASTT's r.b << 1");
static_assert(GC_CASTNULL > (GC_CASTFINAL | 0xff));
[[gnu::noinline]]
static i32 gccast(swashm_Instance *inst, swashm_Exec *x, u64 w, u64 tk)
{
    GcView *g    = &x->gc;
    u32     t    = (u32)tk;
    u32     dfin = (u32)(tk >> 32);
    if (!w) {
        return !!(dfin & GC_CASTNULL);
    }
    u32 rt = inst->gcrecs[t];
    if (!rt) {
        if (!funcword(inst->store, w)) {
            return -1;
        }
        CanonType *ft = ((swashm_Func *)(uptr)w)->type;
        return ft==inst->types[t] || canonsub(ft, inst->types[t]);
    }
    if ((w & (GC_GRAIN-1)) || w>0xffffffff) {
        return 0;                           // an i31, a host word
    }
    u64 u = w - GC_HEADER;                  // the record only
    if (u > g->ext - GC_HEADER) {
        return -1;
    }
    u32 r = *(GcField32 *)(g->top - w) & GC_TYPEMASK;
    if (r == rt) {
        return 1;
    }
    if (dfin & GC_CASTFINAL) {
        return 0;
    }
    u32 *rec = g->tab + (r & g->tabmask);
    u32  d   = dfin & 0xff;
    return d<=(rec[GT_INFO]>>8 & 0xff) && rec[GT_DISPLAY+d]==rt;
}

#if GCO0CALL
// gccast with t and dfin apart, h_gc.inc's GCCAST in 32-bit -O0 builds,
// whose packing in run() took frame (above).
[[gnu::noinline]]
static i32 gccastO0(swashm_Instance *inst, swashm_Exec *x, u64 w, u32 t,
                    u32 dfin)
{
    return gccast(inst, x, w, t | (u64)dfin<<32);
}
#endif

// M12's barrier for the bulk ops (§11.8), gcxop's. gcxyoung counts the
// young words (gcisyoungin) among n stored words from p, each 1 << lg
// bytes (4, an any word, or 8, an extern word or an eager segment's
// span word, any truncated to its 32 bits), counting no further once
// past room. gcxlog appends to the store buffer, as gcbarrier does, an
// entry for every element of n from p (1 << lg bytes each, kind
// GC_SBEXTERN or 0) holding a young word, with no previous-word test:
// the count made room for them, cap the buffer's (0 in stress mode 3).
// An append reaching the soft limit lowers both limits to ext, so the
// next allocation runs a minor; a full buffer, which only a broken
// count would meet, sets sbover and lowers them too.
[[gnu::noinline]]
static i64 gcxyoung(GcView *g, u8 *p, u64 n, i32 lg, b32 any, i64 room)
{
    i64 k = 0;
    for (u64 j = 0; j<n && k<=room; j++) {
        STEPS(1);
        u64 w = lg==2 ? *(GcField32 *)(p + 4*j) : *(GcField64 *)(p + 8*j);
        k += gcisyoungin(g, any ? (u32)w : w);
    }
    return k;
}

// Does any of the n words from p, each 1 << lg bytes, pass gcisyoungin?
// gcxlog's pre-scan: branchless, a loop per width, the bounds in
// registers, so that it vectorizes. An old array's bulk store rarely
// holds a young word, but while anything is young every one must be
// tested: gc_refs's 256-word array.copy into an old array, beside a
// young garbage array, ran 1.06x master's time on the M4 (clang) with
// each word tested in gcxlog's loop, 12 instructions a word, 2 here.
static b32 gcxanyyoung(GcView *g, u8 *p, u64 n, i32 lg)
{
    u64 lo   = g->old + 1;
    u64 span = g->ext - g->old;             // ext > old (gcxop's bar)
    u32 hit  = 0;                           // some lo <= w < lo + span
    STEPS((n<<lg)/32);                      // it vectorizes
    if (lg == 2) {                          // ext <= GC_MAXEXT: 32 bits
        u32 lo32   = (u32)lo;
        u32 span32 = (u32)span;
        for (u64 j = 0; j < n; j++) {
            u32 w = *(GcField32 *)(p + 4*j);
            hit |= (u32)(w-lo32 < span32) & (u32)!(w & (GC_GRAIN-1));
        }
    } else {
        for (u64 j = 0; j < n; j++) {
            u64 w = *(GcField64 *)(p + 8*j);
            hit |= (u32)(w-lo < span) & (u32)!(w & (GC_GRAIN-1));
        }
    }
    return hit;
}

[[gnu::noinline]]
static void gcxlog(swashm_Exec *x, u8 *p, u64 n, i32 lg, u32 kind, i64 cap)
{
    GcView *g    = &x->gc;
    GcHeap *h    = &x->store->gc;
    u8     *sb   = g->top - GC_PAD;
    i32     nsb  = h->nsb;
    if (!gcxanyyoung(g, p, n, lg)) {
        return;                             // nothing to log
    }
    for (u64 j = 0; j < n; j++) {
        STEPS(1);
        u8 *q = p + (j<<lg);
        u64 w;                              // no ?: here: its value has
        if (lg == 2) {                      //   GcField64's alignment, and
            w = *(GcField32 *)q;            //   GCC 14 for AArch64 breaks
        } else {                            //   on passing that at -Og
            w = *(GcField64 *)q;
        }
        if (!gcisyoungin(g, w)) {
            continue;
        } else if (h->nsb == GC_SBCAP) {
            h->sbover = 1;
            h->nsbover++;
            break;
        }
        *(GcField32 *)(sb + 4*(uz)h->nsb++) = (u32)(g->top - q) | kind;
    }
    h->sbmax = h->sbmax>h->nsb ? h->sbmax : h->nsb;
    i64 soft = cap==GC_SBCAP ? (i64)GC_SBSOFT : 0;
    if (h->sbover || (h->nsb>nsb && h->nsb>=soft)) {
        g->limit       = g->ext;
        h->view.limit  = g->ext;
    }
}

// The bulk array ops, out of line as memxop's (above), with its
// protocol: the fuel register after the charge; or a trap code negated;
// or -64 less the charge that failed, for run() to refuel and rerun the
// op; or GCX_COLLECT (M12), for run() to collect, gcalloc(x, 0), and
// rerun the op. Each checks the array (NULLARRAY for null, INTERNAL for
// a word outside the cage), then its ranges (ARRAY, then the segment's:
// MEMORY for data, TABLE for elements), then that the elements lie
// inside the object as the header claims them (INTERNAL), all with the
// element size of the op's static type, then tests the charge, n x
// size / 32 and x->debt (a bulk op's own minor puts its work there,
// which nothing else would pay before the call returns). Then M12's
// barrier, for reference elements stored into an old array while
// anything is young and the buffer has not overflowed: only when the
// stores could overflow the buffer, it counts the young words they
// store (gcisyoungin, stopping past the room left), and if they would,
// moves the charge into the debt, unpaid, and asks for a minor, after
// which old == ext and the rerun counts nothing. (But if the call stops
// before it can pay, and another exec or the host allocates before the
// resume, the rerun may count again, and ask for another.) Otherwise it
// pays the charge and the debt, clearing it, writes (§11.8), and logs
// every destination slot then holding a young word. Nothing is written
// on a failure.
enum : i64 { GCX_COLLECT = -0x7fffffffffffffff - 1 };
[[gnu::noinline]]
static i64 gcxop(swashm_Instance *inst, swashm_Exec *x, Cell *ip, u64 *fp,
                 i64 fuel, i32 op)
{
    GcView *g = &x->gc;
    #ifdef SWASHM_TEST
    i32 frame = testframe(inst, ip);        // slot checks (§7.7 rule 7)
    i64 cap   = testhooks.gcstress==3 ? 0 : GC_SBCAP;
    #  define XS(s) (*testslot(fp, (s), frame))
    #else
    i64 cap   = GC_SBCAP;
    #  define XS(s) fp[s]
    #endif
    #define XTRAP(k)    return -(i64)(k)
    // The array word w's offset past its header, u = w - GC_ARRAYHEADER,
    // checked
    #define XARRAY(u, w)                                                    \
        u = (u64)(u32)(w) - GC_ARRAYHEADER;                                 \
        if (u > g->ext - GC_ARRAYHEADER) {                                  \
            XTRAP((u32)(w) ? SWASHM_TRAP_INTERNAL : SWASHM_TRAP_NULLARRAY); \
        }
    #define XLEN(u)     (u64)*(GcField32 *)(g->top - (u) - GC_ARRAYHEADER + 4)
    #define XELEM(u, i) (g->top - (u) + ((i)<<lg))

    DefType *d    = inst->module->types + ip[2].w.lo;  // the static type
    i32      lg   = __builtin_ctz(d->size | 16);    // at most 4
    i32      kind = d->fields[0].kind;
    u64      u    = 0, v = 0;
    u64      i    = 0, s = 0, n = 0;
    switch (op) {
    case IR_ARRAYFILL:                      // r.d value, r.a array, r.b i,
    case IR_ARRAYFILLV:                     //   r.c n
        XARRAY(u, XS(ip[1].r.a));
        i = (u32)XS(ip[1].r.b);
        n = (u32)XS(ip[1].r.c);
        if (i+n > XLEN(u)) XTRAP(SWASHM_TRAP_ARRAY);
        if ((i+n)<<lg > u) XTRAP(SWASHM_TRAP_INTERNAL);
        (void)XS(ip[1].r.d + (op==IR_ARRAYFILLV));  // checked slots
        break;
    case IR_ARRAYCOPY:                      // r.d dst, r.a d, r.b src,
        XARRAY(u, XS(ip[1].r.d));           //   r.c s; w.hi n's slot
        XARRAY(v, XS(ip[1].r.b));
        i = (u32)XS(ip[1].r.a);
        s = (u32)XS(ip[1].r.c);
        n = (u32)XS(ip[2].w.hi);
        if (i+n > XLEN(u) || s+n > XLEN(v)) XTRAP(SWASHM_TRAP_ARRAY);
        if ((i+n)<<lg > u || (s+n)<<lg > v) XTRAP(SWASHM_TRAP_INTERNAL);
        break;
    case IR_ARRAYINITDATA:                  // r.d array, r.a d, r.b s,
    case IR_ARRAYINITELEM:                  //   r.c n; w.hi the segment
        XARRAY(u, XS(ip[1].r.d));
        i = (u32)XS(ip[1].r.a);
        s = (u32)XS(ip[1].r.b);
        n = (u32)XS(ip[1].r.c);
        if (i+n > XLEN(u)) XTRAP(SWASHM_TRAP_ARRAY);
        if (op == IR_ARRAYINITDATA) {
            if (s + (n<<lg) > datalen(inst, ip[2].w.hi)) {
                XTRAP(SWASHM_TRAP_MEMORY);
            }
        } else if (s+n > elemlen(inst, ip[2].w.hi)) {
            XTRAP(SWASHM_TRAP_TABLE);
        }
        if ((i+n)<<lg > u) XTRAP(SWASHM_TRAP_INTERNAL);
        break;
    default:
        XTRAP(SWASHM_TRAP_INTERNAL);        // not an outlined op
    }

    i64 cost = (i64)((n<<lg) / 32);
    #ifndef SWASHM_BENCH_NOFUEL
    if (cost+x->debt > fuel) {
        return -64 - (cost + x->debt);
    }
    #endif

    // The barrier (above): u + GC_ARRAYHEADER is the destination's word
    GcHeap *h   = &x->store->gc;
    b32     any = kind == GK_ANY;
    b32     bar = (any || kind==GK_EXTERN) && op!=IR_ARRAYINITDATA &&
                  u+GC_ARRAYHEADER<=g->old && g->ext>g->old && !h->sbover;
    if (bar && h->nsb+(i64)n>cap) {
        i64 room = cap>h->nsb ? cap - h->nsb : 0;
        i64 k    = 0;
        if (op == IR_ARRAYCOPY) {
            k = gcxyoung(g, XELEM(v, s), n, lg, any, room);
        } else if (op != IR_ARRAYINITELEM) {
            k = gcisyoungin(g, any ? (u32)XS(ip[1].r.d) : XS(ip[1].r.d));
            k = k ? (i64)n : 0;
        } else if (inst->elemwords && inst->elemwords[ip[2].w.hi]) {
            k = gcxyoung(g, (u8 *)(inst->elemwords[ip[2].w.hi] + s), n, 3,
                         any, room);
        }                                   // a lazy segment: no words
        if (k > room) {
            x->debt += cost;                // the rerun pays it
            STEPADD(debt, cost);
            return GCX_COLLECT;
        }
    }
    #ifndef SWASHM_BENCH_NOFUEL
    fuel    -= cost + x->debt;
    STEPADD(debt, -x->debt);
    x->debt  = 0;
    #endif

    switch (op) {
    case IR_ARRAYFILL:
    case IR_ARRAYFILLV:
        gcsplat(XELEM(u, i), n, lg, fp + ip[1].r.d);
        break;
    case IR_ARRAYCOPY:
        xmov(XELEM(u, i), XELEM(v, s), (iz)(n<<lg));
        break;
    case IR_ARRAYINITDATA:
        gcdata(XELEM(u, i), inst->module->datas[ip[2].w.hi].bytes.data
                            + (uptr)s, n, lg);
        break;
    case IR_ARRAYINITELEM:
        if (!gcelems(inst, ip[2].w.hi, s, n, XELEM(u, i), lg)) {
            XTRAP(SWASHM_TRAP_INTERNAL);
        }
        break;
    }
    if (bar) {
        gcxlog(x, XELEM(u, i), n, lg, any ? 0 : GC_SBEXTERN, cap);
    }
    return fuel;

    #undef XS
    #undef XTRAP
    #undef XARRAY
    #undef XLEN
    #undef XELEM
}

// GCC's SLP vectorizer would pair the loads of x->r at entry with
// SYNC's stores, then keep ip, fp, rec and inst in vector registers, and
// the shuffles grow the shared dispatch block past what GCC unfactors:
// every handler ends in one indirect branch (2 left of 26 with GCC 16 on
// aarch64). swashm.cpp's unity pragma turns it off for the whole build,
// not an attribute on run(): GCC never inlines across a mismatch of
// optimize attributes, and the pragma gives every function one, so
// run() called every float op, compare and load helper.

// GCC at -O0 loads ip and fp from the frame for every operand, about
// half of each handler's instructions: sha256 ran 6.3x slower than -O2.
// On AArch64 GCC -O0 builds, O0REG, run()'s ip and fp are global
// register variables instead, which GCC keeps in x19 and x20 and
// reserves for the rest of the unity build, so nothing after this point
// uses them for anything else. Code before it, and outside the build,
// saves them as callee-saved registers. run() saves the caller's values
// on entry and restores them at every return, since the code after this
// point no longer saves them: run() is the only function that writes
// them. Local register variables would not do, since GCC is free to
// allocate the same register to temporaries. clang supports neither.
#if O0INLINE && defined(__aarch64__) && !defined(__clang__)
#  define O0REG 1
register Cell *ip asm("x19");
register u64  *fp asm("x20");
#else
#  define O0REG 0
#endif

// run() starts on a 64-byte boundary, so its handlers' placement in
// cache lines and fetch blocks is its own code's, not that of whatever
// the unity build puts before it. M6 grew the code before it, which
// moved run() by 2512 B in mingw GCC's object (16 mod 64): unaligned,
// fib on biron ran 1.06x master's, aligned 1.01x, and master itself ran
// as fast aligned as unaligned (§10.3, §17). x86-64 GCC aligns it to
// 256 bytes: M9's HostCall (callhostfn) moved an instruction-identical
// run() from 0 to 128 mod 256, and biron's heapsort ran 1.11x master's
// there, 0.98x at 0 mod 256, 512, 2048 or 4096 (M9 fix refx w1).
#if !defined(__clang__) && defined(__x86_64__)
#  define RUNALIGN 256
#else
#  define RUNALIGN 64
#endif
//
// RUNPIN(k), at the head of a cold handler, puts the code after it at k
// mod 64 within run() (clang on arm64, optimized; elsewhere nothing), so
// that the handlers after it, up to the next pin, keep their placement
// in cache lines and fetch blocks whatever the code before them does.
// M12 changed no 2.0 handler, but the register allocator's choices in
// CALL and the bulk and table ops moved the rest by -16, -100 and -252
// bytes: vm, whose hot handlers sit in all three stretches (BRTABLE,
// I32ADDI, I32LOAD8UBRTABLE, the stores, BRCOPY, I32ADDSHLI), retired
// the same instructions as master's but ran 1.12-1.14x its cycles on the
// M4 (M12 gate r0). Three pins, at EXIT, DATADROP and TABLEINIT, put
// every one back at master's offset mod 64: vm 1.00x (M12 fix interp
// v1). Each costs a taken branch where it runs and up to 64 + k bytes.
// After a change that moves code ahead of a pin's stretch, compare the
// handlers' offsets (the label table) with master's and retune its k.
//
// The compiler must not take the asm for shorter than it is, or it keeps
// a tbz (32 KiB of range) that the padding puts out of its target's
// reach, and assembly fails: "fixup value out of range" (Apple clang 21
// at -Og with UBSan). Clang counts 4 bytes per statement and k for a
// .space with a literal k, not for a .skip, so 14 empty statements
// count for the .p2align's padding, up to 60 bytes.
#if defined(__clang__) && defined(__aarch64__) && defined(__OPTIMIZE__)
#  define RUNPAD7   "\t.p2align 0\n\t.p2align 0\n\t.p2align 0\n\t.p2align 0\n" \
                    "\t.p2align 0\n\t.p2align 0\n\t.p2align 0\n"
#  define RUNPIN(k) __asm__ volatile ("b 1f\n\t.p2align 6\n" RUNPAD7 RUNPAD7 \
                                      "\t.space " #k "\n1:")
#else
#  define RUNPIN(k) (void)0
#endif
[[gnu::noinline, gnu::used, gnu::aligned(RUNALIGN)]]
static i32 run(swashm_Exec *x, void *const **labels)
{
    static void *const table[] = {
        #define IR(name, ...) &&L_##name,
        #include "irops.inc"
        #undef IR
    };
    if (!x) {
        *labels = table;
        return 0;
    }

    #if O0REG
    Cell            *o0ipsave = ip;     // the caller's x19 and x20
    u64             *o0fpsave = fp;
    #  define O0RESTORE do { ip = o0ipsave; fp = o0fpsave; } while (0)
    ip = x->r.ip;
    fp = x->r.fp;
    #else
    #  define O0RESTORE do {} while (0)
    Cell            *ip      = x->r.ip;     // registers
    u64             *fp      = x->r.fp;
    #endif
    Frame           *rec     = x->r.rec;
    #if defined(__x86_64__)
    u64             *volatile stackend = x->stackend; // h_tail.inc
    #  define STACKEND stackend
    #else
    #  define STACKEND x->stackend
    #endif
    swashm_Instance *inst    = x->r.inst;
    u8              *mem     = inst->mem0->base;
    u64              memsize = inst->mem0->size;
    i64              fuel    = 0;           // the slice: the first charge
    i64              pending = 0;           // the charge that failed
    u64              acc     = 0;           // the last ACCPUT op's result
    i64              left;                  // CHARGE's fuel after paying
    // CHARGE evaluates its cost once and tests the sign of what is left.
    // At -O0 each 64-bit temporary takes its own stack slot, and on
    // 32-bit targets a 64-bit compare its own blocks and spills: with n
    // evaluated thrice and compared, run()'s -O0 frame on ppc32 was 5216
    // B (GCC 15) and 5648 B (clang), past the 3840 B gate (§9.4). The
    // subtraction goes through fuelleft() for GCC's sake, likewise.

    u64              t0, t1;                // handler scratch (§7.7)
    Code            *c;
    swashm_Func     *f;
    swashm_Table    *tab;
    Cell            *e;
    i32              status;
    (void)mem; (void)memsize;               // until the memory handlers
    #if O0INLINE
    (void)acc;                              // unused at -O0, below
    (void)fuelleft; (void)memout;           // replaced by macros, below
    (void)load16;   (void)load32;   (void)load64;
    (void)store16;  (void)store32;  (void)store64;
    #endif
    #ifdef O0FOP32
    u64              tf;                    // -O0's float results, below
    (void)f32add;   (void)f32sub;   (void)f32mul;   (void)f32div;
    (void)f64add;   (void)f64sub;   (void)f64mul;   (void)f64div;
    #endif

    #ifdef SWASHM_TEST
    i32 tframe = testframe(inst, ip);       // slot checks (§7.7 rule 7)
    #  define TESTFRAME(n)      tframe = (n)
    #  define SLOT(s)           (*testslot(fp, (iz)(s), tframe))
    #  define SPANCHECK(s, n)   if ((s) + (n) > tframe) __builtin_trap()
    #  define CHAOS             if (testhooks.chaos) testchaos(inst, ip, fp)
    #else
    #  define TESTFRAME(n)      (void)0
    #  define SLOT(s)           fp[s]
    #  define SPANCHECK(s, n)   (void)0
    #  define CHAOS             (void)0
    #endif

    #define OA        SLOT(ip[1].r.a)       // slot operands
    #define OB        SLOT(ip[1].r.b)
    #define OC        SLOT(ip[1].r.c)
    #define OD        SLOT(ip[1].r.d)
    // An acc variant's operand from acc (irops_acc.inc), which the
    // previous instruction wrote along with slot s. SWASHM_TEST builds
    // check that they agree, except where a chaos hook scribbles on the
    // slots between instructions. On 32-bit hosts the variants read the
    // slot, so acc is dead and takes no registers. So do 64-bit -O0
    // builds (O0INLINE), where acc would cost a store and a load per
    // ACCPUT op.
    #if __SIZEOF_POINTER__ == 4 || O0INLINE
    #  define ACCGET(s) SLOT(s)
    #elif defined(SWASHM_TEST)
    #  define ACCGET(s) (acc==SLOT(s) || testhooks.chaos                  \
                             ? acc : (__builtin_trap(), 0))
    #else
    #  define ACCGET(s) acc
    #endif
    #define AA        ACCGET(ip[1].r.a)
    #define AB        ACCGET(ip[1].r.b)
    #define AC        ACCGET(ip[1].r.c)
    #define AD        ACCGET(ip[1].r.d)
    // acc is live only from an ACCPUT op to the next instruction, but
    // every indirect branch reaches every variant, so the compiler keeps
    // it live through every handler, and across their calls. On arm64,
    // with its 10 callee-saved registers, clang then spilled acc, mem or
    // memsize to the stack in the hot handlers (§6.10). ACCKILL tells it
    // acc holds nothing: an empty asm that "writes" it. NEXT and JUMP,
    // the host call and the entry and return paths end with it; an
    // ACCPUT op ends with PUTNEXT instead. FUELPIN keeps CHARGE from
    // carrying the old and new fuel apart across a call, which took one
    // more register. In 64-bit -O0 builds acc is unused, and ACCKILL
    // would cost a store at every dispatch: there it is empty.
    #if defined(__clang__) && __SIZEOF_POINTER__ == 8 && !O0INLINE
    #  define ACCKILL   __asm__("" : "=r"(acc))
    #else
    #  define ACCKILL   (void)0
    #endif
    #if defined(__clang__) && __SIZEOF_POINTER__ == 8
    #  define FUELPIN   __asm__("" : "+r"(fuel))
    #else
    #  define FUELPIN   (void)0
    #endif
    // An ACCPUT op's result e: to acc, then to slot r.d. GCC on x86-64
    // otherwise loads r.d after computing e, and the late store address
    // cost sieve 12% on biron's i9-12900; ACCPIN makes it load r.d first.
    // In 64-bit -O0 builds (O0INLINE), where the variants read the slot, it
    // goes to the slot alone; 32-bit GCC -O0 would give each e a 64-bit
    // temporary of its own, 384 B in all on ppc32, where acc holds it.
    #if defined(__x86_64__) && !defined(__clang__)
    #  define ACCPIN(v) __asm__("" : "+r"(v))
    #else
    #  define ACCPIN(v) (void)0
    #endif
    #if O0INLINE
    #  define PUT(e)    (void)(SLOT(ip[1].r.d) = (e))
    #else
    #  define PUT(e)    do { t1 = ip[1].r.d;  ACCPIN(t1);  acc = (e);       \
                             SLOT((iz)t1) = acc; } while (0)
    #endif
    // The -O0 stand-ins for helpers (O0INLINE, above).
    #if O0INLINE
    #  define fuelleft(f, c)      ((f) - (c))
    #  define memout(ea, n, size) ((ea) + (n) > (size))
    #  define load16(p)           (u32)O0LE16(*(U16u *)(p))
    #  define load32(p)           (u32)O0LE32(*(U32u *)(p))
    #  define load64(p)           (u64)O0LE64(*(U64u *)(p))
    #  define store16(p, v)       (void)(*(U16u *)(p) = O0LE16((u16)(v)))
    #  define store32(p, v)       (void)(*(U32u *)(p) = O0LE32((u32)(v)))
    #  define store64(p, v)       (void)(*(U64u *)(p) = O0LE64((u64)(v)))
    #  ifdef O0FOP32
    #    define f32add(a, b)      O0FOP32(add, a, b)
    #    define f32sub(a, b)      O0FOP32(sub, a, b)
    #    define f32mul(a, b)      O0FOP32(mul, a, b)
    #    define f32div(a, b)      O0FOP32(div, a, b)
    #    define f64add(a, b)      O0FOP64(add, a, b)
    #    define f64sub(a, b)      O0FOP64(sub, a, b)
    #    define f64mul(a, b)      O0FOP64(mul, a, b)
    #    define f64div(a, b)      O0FOP64(div, a, b)
    #  endif
    #endif
    // Dispatch. Both compilers merge all of run()'s goto *ip->h into one
    // indirect branch, which optimized builds duplicate back into each
    // handler (§9.4's dispatch gate) and -O0 builds do not. One branch
    // for every handler predicts poorly: with it fib ran 1.8x and sha256
    // 1.5x slower at -O0 (clang, M4; GCC gains less). So at -O0 on
    // AArch64 each NEXT and JUMP is its own br. That is sound only
    // because -O0 keeps every variable in the frame between statements,
    // so no label expects a value in a register; optimized builds never
    // do it. Calls, returns and the exits keep goto *ip->h, which also
    // keeps every label a target of the merged branch.
    #if O0INLINE && defined(__aarch64__)
    #  define DISPATCH  do { __asm__ volatile ("br %0" : : "r"(ip->h));    \
                             __builtin_unreachable(); } while (0)
    #else
    #  define DISPATCH  goto *ip->h
    #endif
    #define PUTNEXT(n) do { ip += (n); CHAOS; DISPATCH; } while (0)
    #define NEXT(n)   do { ACCKILL; PUTNEXT(n); } while (0)
    #define JUMP(b)   do { ip = (b) + (b)->br.disp; ACCKILL; CHAOS;       \
                           DISPATCH; } while (0)
    #ifndef SWASHM_BENCH_NOFUEL
    #define CHARGE(n) do { pending = (i64)(n);                            \
                           left = fuelleft(fuel, pending);                \
                           if (left < 0) goto refuel;                     \
                           fuel = left;  FUELPIN; } while (0)
    #else
    // Benchmark-only (§10.2): no charges, to measure what they cost. Not
    // a feature: fuel limits, slices and interrupts are ignored.
    #define CHARGE(n) do { (void)(n); (void)left; (void)fuelleft;         \
                           if (0) goto refuel; } while (0)
    #endif
    #define TRAP(k)   do { x->trap = (k); goto trap; } while (0)
    #define SYNC      do { x->r.ip = ip; x->r.fp = fp; x->r.rec = rec; \
                           x->r.inst = inst; } while (0)

    goto *ip->h;

    #include "h_ctl.inc"
    #include "h_int.inc"
    #include "h_float.inc"
    #include "h_mem.inc"
    #include "h_tail.inc"
    #include "h_ref.inc"
    #include "h_simd.inc"
    #include "h_fused.inc"
    #include "h_exn.inc"
    #include "h_gc.inc"
    #if MEMXLATE == 2           // x86-64 GCC's M entries (h_mem.inc)
    MEMXENTRIES
    #endif
    #if COPYPLACE == 1          // AArch64 GCC's COPYCOPY (h_ref.inc)
    COPYCOPYENTRY
    #endif
    #undef COPYCOPYENTRY
    #undef COPYPLACE
    #undef MEMXENTRIES
    #undef MEMXLATE

  hostcall:                     // f: host function, e: return ip
                                // (h_tail.inc's tailhost: a copy)
    SYNC;                       // ip stays at the call: a stop reruns it
    t0      = (u64)callhost(x, f, fp + ip[1].r.d, fuel);  // non-inlined
    mem     = inst->mem0->base; // the host may have grown memory 0
    memsize = inst->mem0->size; //   (fixes safe's stale memsize)
    if ((i64)t0 < 0) goto hoststatus;
    fuel = (i64)t0;             // the next slice
    ip = e;
    ACCKILL;
    goto *ip->h;
  hoststatus:                   // callhost's ~status, register folded:
    fuel          = 0;          //   a trap traps; a stop stops at the
    status        = (i32)~t0;   //   call, to rerun it on resume, told it
    x->resumehost = f;          //   was resumed; anything else (from a
    x->resumeip   = ip;         //   nested call) ends the activation.
    if (status == SWASHM_TRAP) {//   Backtraces show f (§7.6)
        goto trap;
    } else if (status == SWASHM_EXCEPTION) {
        t0 = UW_HOST;           // 3.0: rethrow x->exn at the call
        goto unwinding;
    }
    goto stop;
  unwinding:                    // t0: UW_*; ip at the throw or host call
    SYNC;                       // (M10, §11.7): unwind searches, makes
    x->fuel += fuel;            //   room, charges from x->fuel, commits
    fuel   = 0;                 //   only if caught; the next charge
    status = unwind(x, (i32)t0);//   refuels
    if (status != SWASHM_OK) {  // x->r at the throw, fuel folded
        O0RESTORE;
        return status;
    }
    x->resumehost = 0;          // caught at a host call: no rerun marker
    x->resumeip   = 0;
    ip      = x->r.ip;          // the landing's frame
    fp      = x->r.fp;
    rec     = x->r.rec;
    if (x->r.inst != inst) {    // as RETURN: same instance, same memory
        inst    = x->r.inst;    //   (hostcall reloaded the pair, and a
        mem     = inst->mem0->base; // throw never grows memory)
        memsize = inst->mem0->size;
    }
    TESTFRAME(testframe(inst, ip));
    ACCKILL;
    CHAOS;
    goto *ip->h;
  collecting:                   // t0: an allocation's bytes, which pass
    SYNC;                       //   x->gc.limit, or 0 for a bulk op's
                                //   minor (M12); ip at the op
    x->fuel += fuel;            //   (M11, §11.8): gcalloc collects or
    fuel   = 0;                 //   grows the cage, leaving and entering
    status = gcalloc(x, t0);    //   the view, and adds its work to the
    if (status != SWASHM_OK) {  //   debt, which the rerun op pays with
        O0RESTORE;              //   its charge; the frame stays put.
        return status;          //   SWASHM_OOM ends the call, x->r at
    }                           //   the op, the fuel folded
    ACCKILL;
    goto *ip->h;
  unimplemented: __attribute((unused)); // reserved: no handler jumps
    TRAP(SWASHM_TRAP_INTERNAL);         //   here since M3 (§17)

  refuel:                       // ip: the charging instruction; nothing written
    t0 = (u64)(x->fuel + fuel);             // the total: at most 2^62
    if (__atomic_load_n(&x->interrupt, __ATOMIC_RELAXED)) {
        __atomic_store_n(&x->interrupt, 0, __ATOMIC_RELAXED);
        x->intwait = 0;            // 3.0: the next interrupt starts afresh
        x->fuel = (i64)t0;
        status  = SWASHM_INTERRUPTED;
        goto stop;
    }
    if ((i64)t0 < pending) {
        x->fuel = (i64)t0;
        x->need = pending;
        status  = SWASHM_OUTOFFUEL;
        goto stop;
    }
    t1 = (u64)(pending > x->slice ? pending : x->slice);
    t1 = t1 < t0 ? t1 : t0;
    x->fuel = (i64)(t0 - t1);
    fuel    = (i64)t1;
    goto *ip->h;                // run the charging handler again
  stop:                         // the fuel is already folded
    SYNC;
    O0RESTORE;
    return status;
  trap:
    SYNC;
    x->fuel += fuel;
    O0RESTORE;
    return SWASHM_TRAP;
  exhausted:
    SYNC;
    x->fuel += fuel;
    O0RESTORE;
    return SWASHM_EXHAUSTED;

    #include "h_debug.inc"

    #undef OA
    #undef OB
    #undef OC
    #undef OD
    #undef ACCGET
    #undef AA
    #undef AB
    #undef AC
    #undef AD
    #undef ACCKILL
    #undef DISPATCH
    #undef PUTNEXT
    #undef PUT
    #undef ACCPIN
    #undef FUELPIN
    #undef CHAOS
    #undef NEXT
    #undef JUMP
    #undef CHARGE
    #undef TRAP
    #undef SYNC
    #undef ENTERWASM
    #undef RETURN
    #undef TESTFRAME
    #undef SLOT
    #undef SPANCHECK
    #undef PUSHFRAME
    #undef ZEROSLOTS
    #undef ZEROFOUR
    #undef ZEROANY
    #undef ENTERCODE
    #undef STACKEND
    #undef MOVESLOTS
    #if O0INLINE
    #  undef fuelleft
    #  undef memout
    #  undef load16
    #  undef load32
    #  undef load64
    #  undef store16
    #  undef store32
    #  undef store64
    #  undef f32add
    #  undef f32sub
    #  undef f32mul
    #  undef f32div
    #  undef f64add
    #  undef f64sub
    #  undef f64mul
    #  undef f64div
    #endif
    #undef O0RESTORE
}

// Record a static trap message for a host trap.
static void hostmsg(swashm_Exec *x, swashm_Str s)
{
    x->msglen = (u16)s.len;
    xcpy(x->msg, s.data, s.len);
}

// The host function running on x failed by itself, with st. If a nested
// call of its had failed with the same status, callhostfn would take st
// for that failure passed on, and the snapshot for st's (§7.6): drop it.
// Between calls (swashm_newarray) nothing is to pass on, and the exec's
// last snapshot stays.
static i32 hostfailed(swashm_Exec *x, i32 st)
{
    if (x->state==EXEC_RUNNING && x->stopstatus==st) {
        x->stopdepth = 0;
    }
    return st;
}

// swashm_throw's x->trap for a bad word (M10), its message recorded: the
// host function traps, SWASHM_TRAP_HOST, if it returns the BADCALL it
// got. A code of its own, since a nested call that ended so left
// SWASHM_TRAP_HOST and the same message, and any other BADCALL passes on.
enum : i32 { TRAP_BADTHROW = -1 };

// May a host function return word w for a result of canonical type cv,
// value of its type t? Null needs a nullable type. Function references
// must be valid funcref words of this store (§4.7), a concrete (ref $u)
// a function of $u or a declared subtype (M9), and externrefs words in
// the externref encoding, as at every other API entry: low bits 10, or
// in a GC store an externalized GC word (extern.convert_any, M11), which
// other stores refuse; exnrefs are live exceptions of the store's heap,
// as exnget finds them (M10). No word is a bottom type's. cvword
// decides, once a reference into t's own rec group (CV_REC, a type the
// host took from a module) has its id: the group's ids are contiguous
// from its first type's. hostargs asks the same of a call's arguments.
static b32 hostref(swashm_Store *s, CanonType *t, u64 cv, u64 w)
{
    if ((cv & CV_REC) && (cv & 0xff)==VT_CONCRETE) {
        u64 id = t->group->id + (cv >> CV_INDEX);
        cv = (cv & 0xffffffff & ~(u64)CV_REC) | id<<CV_INDEX;
    }
    return cvword(s, cv, w);
}

// Zero-extend an i32 or f32 in its slot (I12): a host result, or an
// argument that a stopped host function left (hostargs). The empty asm
// makes the load the whole 8-byte slot, as the host function just
// stored it. Otherwise clang 23 and GCC 16 load only its low half, a
// load narrower than that store, which the M4 forwards slowly: clang's
// hostcall kernel ran 1.02-1.07x master, whose clang happened to load
// all 8 bytes, with the same instructions otherwise (M9 fix embed r3).
// With it, the round-3 gate measured clang's hostcall at 1.00-1.04x
// master (master against itself 0.98-1.03x; the fixer's 0.91-0.97x was
// at load ~10), GCC's 0.89-0.95x, and on x86-64 (biron), where it adds
// one instruction, 0.99x.
static void hostzext(u64 *slot)
{
    u64 v = *slot;
    asm ("" : "+r"(v));
    *slot = (u32)v;
}

// callhostfn's result check from result i, at slot, on: the first
// reference result and all after it. Out of line, and reached by a call
// in tail position, so that callhostfn's own loop, which only
// zero-extends numbers, holds nothing across a call and keeps master's
// registers. With a reference check, or a call to one, in that loop,
// clang saved four more callee-saved registers on every host call and
// the M4's hostcall kernel ran 1.03-1.09x master (M9 gate 1), and GCC
// two more (biron's hostcall 1.17-1.19x, M9 gate 0).
[[gnu::noinline]]
static i32 hostresults(swashm_Exec *x, CanonType *t, u64 *args,
                       i32 i, i32 slot)
{
    for (; i < t->nresults; i++) {
        STEPADD(host, 1);           // its function, so its results
        u64 cv   = t->vals[t->nparams+i];
        u32 code = (u32)(cv & 0xff);
        if (code==VT_I32 || code==VT_F32) {
            hostzext(args + slot);
        } else if (!hostref(x->store, t, cv, args[slot])) {
            x->trap      = SWASHM_TRAP_HOST;
            x->stopdepth = 0;       // it returned OK: no nested failure's
            hostmsg(x, cstr("host function returned an invalid "
                            "reference"));
            return SWASHM_TRAP;
        }
        slot += code==VT_V128 ? 2 : 1;
    }
    return SWASHM_OK;
}

// callhostfn's gcleave and gcenter (M11, §11.8), cut to what changes.
// While run() runs, only ext moves in x->gc (the handlers' bump; gcalloc
// and unwind leave and enter on their own), so leaving publishes ext
// alone. While the host runs, the store's view may change: ext by a
// nested exec's allocations or a collection, limit by a claim, top only
// at the cage's first claim (ext then goes from GC_NOCAGE to at least
// GC_PAD), tab by new types (a fresh table whenever tabmask grows;
// records added in place keep it), old by a collection (M12: a minor
// can leave ext where it was). So when ext, limit, old and tab are
// unchanged, the whole view is, and entering copies nothing. The full
// copies both ways cost hostcall 1.18x master's time on the M4 (clang),
// 1.12x on biron (GCC). Forced inline: with callhostfn's two forms
// (callhost, callhostgc) GCC called gchostenter out of line from both,
// with registers spilled around the call (fix heap w1).
//
// The plain form (GC 0) skips old, 4 instructions a call, hostcall's
// +1.9% over master (M12 review). It serves a store that was not GCM_GC
// when the call began, and such a store has never held an object (only
// a GC module's code and instantiation allocate, and the mode never
// goes back), so its old equals its ext: GC_NOCAGE, or GC_PAD from
// gcinit on. If the host makes it GCM_GC, every later collection sets
// old to the ext it leaves, at least GC_PAD, and ext only grows after
// that, so an old other than x's comes with an ext other than x's. That
// holds while x->gc is the view x had at the call; a nested call on x
// would make it a later view of a GCM_GC store, so api.cpp's enter
// spoils x->gc.ext when a nested activation ends, and this enters.
// The old term stays inside the test, not in a local: at -O0 GCC kept
// such a local's 0 on the stack in the plain form, a store, a load and
// an OR a call, and hostcall's -O0 time went 1.13-1.15x master's on the
// M4 (cycles, at equal -O2; M12 gate v1). Inline, the constant folds
// and the plain form's -O0 code is master's (M12 fix interp w1).
static void gchostleave(swashm_Exec *x)
{
    x->store->gc.view.ext = x->gc.ext;
}

template<b32 GC>
[[gnu::always_inline]]
static inline void gchostenter(swashm_Exec *x)
{
    GcView *v = &x->store->gc.view;
    GcView *g = &x->gc;
    if ((v->ext ^ g->ext) | (v->limit ^ g->limit) |
        (GC ? v->old ^ g->old : 0) | ((uptr)v->tab ^ (uptr)g->tab)) {
        gcenter(x);
    }
}

// The call, and the word callhostfn keeps over a stop beside it in
// memory, so that nothing more lives in registers across the host
// function: in them, GCC's hostcall ran 1.34x on the M4. Likewise the
// exception heap's pin count (M10), restored when the host returns.
struct HostCall {
    swashm_Call call;
    u64        *keep;
    u64         kept;
    u64        *saved;          // M11: the arguments' copy, or 0
    i32         npins;
};

// M11 (§11.8): a host function's argument words, copied to saved, just
// above its slots, where nested calls don't reach, before it runs, in a
// GC store (GCM_GC; gc.cpp tells an ENTER activation that began before
// the store's first instantiation, without a copy, by its top). The
// collector leaves the slots of a call in progress alone, since the
// host writes results there, and updates the copy instead, by the param
// types (gc.cpp's gcvisitregs). A stop puts the copy's traced words
// back, so the rerun reads its arguments as they are now, not as the
// words they were before a nested call collected. The others stay as the
// host function left them, for its own rerun.
[[gnu::noinline]]
static void gchostback(swashm_Store *s, CanonType *t, u64 *args, u64 *saved)
{
    for (i32 i = 0, k = 0; i < t->nparams; i++) {
        STEPS(1);
        u64 cv = t->cvs[i];
        if (cvgctraced(s, cv)) {
            args[k] = saved[k];
        }
        k += (cv & 0xff)==VT_V128 ? 2 : 1;
    }
}

// The end of callhostfn for a host function that returned status, not OK:
// puts back what a rerun reads, sets need for a stop, and returns what
// callhostfn does. Out of line, since beside the code for OK it cost GCC
// registers there: it spilled x and three more around the host function,
// and biron's hostcall ran 1.12x 0.5.0's time, with this and had's store
// in callhost 1.05x (§10.3).
template<b32 GC>
[[gnu::noinline]]
static i32 callhostfell(swashm_Exec *x, CanonType *t, u64 *args, HostCall *hc,
                        i32 status)
{
    if (GC && hc->saved) {
        gchostback(x->store, t, args, hc->saved);
    }
    if (hc->keep) {
        *hc->keep = hc->kept;   // last: the copy may start at its slot
    }
    if (status != x->stopstatus) {
        x->stopdepth = 0;       // f failed alone (callhostfn)
    }
    // need is what the stopped step costs: if the total covers it, it
    // came from a nested stop f swallowed, and f stopped on its own.
    // Else a resume, which only the bottom activation has, first runs f
    // up to that step again, so need is what f has cost so far, too. With
    // that much, f gets past the step if it does the same again. What f
    // brings or takes itself (swashm_setfuel) counts for or against its
    // cost, though need is never less than the step's: that is right if f
    // puts its own fuel back after a budget and has all that it takes off
    // (design §7.5)
    if (status == SWASHM_OUTOFFUEL) {
        i64 cost = (i64)(x->had - (u64)x->fuel);
        if (x->fuel>=x->need && !x->owed) {
            x->need = 0;
        } else if (x->depth==1 && cost>0) {
            x->need = satfuel(x->need, cost);
        }
    }
    if (x->store->exns.allocated > EXN_MINTHRESH) {
        exnhostret(x, t, args, status);         // pays apart from need
    }
    switch (status) {
    case SWASHM_TRAP:           // swashm_trap's, or a nested call's
        if (!x->trap || x->trap==TRAP_BADTHROW) {
            x->trap = SWASHM_TRAP_HOST;
        }
        return SWASHM_TRAP;
    case SWASHM_EXCEPTION:      // 3.0: swashm_throw's, or a nested call's
        if (x->exn && x->exnpend) {
            return status;
        }
        break;
    case SWASHM_BADCALL:        // swashm_throw's traps (M10); other
        if (x->trap == TRAP_BADTHROW) {         //   misuse passes on
            x->trap = SWASHM_TRAP_HOST;
            return SWASHM_TRAP;
        }
        return status;
    case SWASHM_MALFORMED:
    case SWASHM_INVALID:
    case SWASHM_LIMIT:
    case SWASHM_OOM:
    case SWASHM_LINKERR:
    case SWASHM_EXHAUSTED:
    case SWASHM_OUTOFFUEL:
    case SWASHM_INTERRUPTED:
    case SWASHM_YIELDED:
        return status;
    }
    x->trap = SWASHM_TRAP_HOST;
    hostmsg(x, cstr("host function returned an invalid status"));
    return SWASHM_TRAP;
}

// A host function call from run() (§7.4): x->r is synced and the fuel
// folded, args points at the arguments on the value stack, and the
// results come back in the same slots. Nested calls start above them.
// While f runs, x->r.target is f, so a nested call records the host
// function it returns to (invoke, §7.6); x->r.target is restored after.
// Returns SWASHM_OK, with i32 and f32 results zero-extended (I12: "upper
// bits ignored out"); SWASHM_TRAP with x->trap set; a stop (YIELDED,
// OUTOFFUEL, INTERRUPTED), which run() turns into a stop at the call; or
// any other status, which a nested call may pass through, and which ends
// the activation; EXCEPTION only while one is pending in x->exn
// (swashm_throw's, or an uncaught nested call's), which run() rethrows
// at the call (M10). A value that is not a status is SWASHM_TRAP_HOST
// "host function returned an invalid status", and a bad reference
// result likewise traps, as does BADCALL from a swashm_throw of a bad
// word, which set up the trap. The exceptions f made (swashm_newexn) are
// pinned while it runs, and the pins go when it returns, however it
// returns, when the heap collects if they passed the threshold
// (exnhostret); returning OK also ends the life of a pending exception.
template<b32 GC>
static i32 callhostfn(swashm_Exec *x, swashm_Func *f, u64 *args)
{
    CanonType *t = f->type;
    if (!f->fn || !t) {         // not a host function made by the API
        x->trap = SWASHM_TRAP_INTERNAL;
        return SWASHM_TRAP;
    }
    swashm_Store *s = x->store;
    i32 nslots = t->pslots>t->rslots ? t->pslots : t->rslots;
    // The caller's frame holds the verified span of the call's type.
    // CALLR trusts its type outside test builds (h_ctl.inc), so a
    // translator bug could hand a host function of another type a span
    // past the value stack: bound it here, where a Wasm callee has I5.
    if (x->stackend-args < nslots) {
        x->trap = SWASHM_TRAP_INTERNAL;
        return SWASHM_TRAP;
    }
    u64 *top   = args + nslots;
    Cell *ip   = x->r.ip;
    // A stop reruns the call, which reads its callee again: CALLI's and
    // TCALLI's index, the i64 table forms' (M7), CALLR's and TCALLR's
    // reference (M9). Plain code has that in the slot after the arguments,
    // at base + P. Optimized code may read a local instead, so were nested
    // calls to start past the slot read, they would have more room in one
    // than in the other. So they start at the same place whatever is read,
    // over that slot, and so does the arguments' copy. With more result
    // slots than argument slots, the host may write a result there, too.
    // Nothing else reads the slot during a call, as a Wasm callee's frame
    // covers it as well: keep its word, restored on any failure, so that
    // the rerun finds the same callee.
    // The slot is compared before the labels: a CALLX has r.a 0, so it
    // passes only at base 0, and any other host call through CALLX skips
    // the label loads. The four labels tested first, where master tested
    // two, cost the hostcall kernel 4-6% on the M4 under both compilers
    // (§10.3; memh, M7 round 3).
    HostCall hc;
    hc.keep = 0;                // hc.call is filled in below
    uptr index = (uptr)x->r.fp + ((uptr)ip[1].r.a + 1)*sizeof(u64);
    if (index > (uptr)args) {
        if (ip->h==x->calli || ip->h==x->tcalli ||
            ip->h==x->calli64 || ip->h==x->tcalli64 ||
            ip->h==x->callr || ip->h==x->tcallr) {
            hc.keep = x->r.fp + ip[1].r.a;
            hc.kept = *hc.keep;
        }
    }
    if (GC && t->funcparams) {  // a field read through a stale GC word
        funcclean(s, t->sig, t->nparams, args);     // only in GC stores
    }
    if (GC) {                   // only a GC store's form keeps saved
        hc.saved = 0;
        if (t->pslots) {
            if (x->stackend-top < t->pslots) {
                x->stopdepth = 0;   // not one an earlier host call swallowed
                return SWASHM_EXHAUSTED;
            }
            hc.saved = top;
            xcpy(top, args, t->pslots*(iz)sizeof(u64));
            top += t->pslots;
        }
    }
    x->r.top = top;

    hc.call.exec     = x;
    hc.call.caller   = x->r.inst==&s->hostinst ? 0 : x->r.inst;
    hc.call.func     = f;
    hc.call.type     = (swashm_FuncType *)t;
    hc.call.user     = f->user;
    hc.call.slots    = args;
    hc.call.nparams  = t->pslots;
    hc.call.nresults = t->rslots;
    hc.call.resumed  = x->resumehost==f && x->resumeip==x->r.ip;
    x->resumehost = 0;
    x->resumeip   = 0;
    x->trap       = 0;          // so a bare SWASHM_TRAP is told apart
    x->msglen     = 0;
    x->why        = 0;          //   and a bare LINKERR or LIMIT
    x->need       = 0;          //   and a bare SWASHM_OUTOFFUEL

    // A nested call that fails takes a fresh stop snapshot, and one that
    // succeeds drops it. If f passes the failure on, returning the same
    // status, the snapshot stays, as where its failure came from. If f
    // fails alone, with another status (it swallowed a trap, then
    // yields), or with the same one by itself (hostfailed), stopdepth 0
    // has enter() take one at the call (§7.6).
    i32 stopdepth = x->stopdepth;
    x->stopdepth  = 0;
    swashm_Func *target = x->r.target;
    x->r.target = f;
    hc.npins = s->exns.npins;
    // M11: the host's nested execs see the cage, and this one sees what
    // they did to it, on every status (§11.8). Outside a GC store no
    // Wasm code has bumped ext (only GC instructions allocate), so the
    // store's ext is already this exec's and leaving is a no-op: the
    // plain form skips it, biron's hostcall 0.162 s to 0.158 (fix heap
    // w1). Entering stays: a nested instantiation may claim the cage,
    // register types or make the store GCM_GC.
    if (GC) {
        gchostleave(x);
    }
    STEPLEAVE;
    i32 status = f->fn(&hc.call);
    STEPENTER;
    gchostenter<GC>(x);
    s->exns.npins = hc.npins;
    x->r.target = target;
    if (status != SWASHM_OK) {
        return callhostfell<GC>(x, t, args, &hc, status);
    }
    // Most calls have none to put back: with no look at it then, hostcall's
    // median on the M4 (GCC) is 0.56 s, not 0.79.
    if (stopdepth && !x->stopdepth) {
        x->stopdepth = stopdepth;
    }
    if (s->exns.allocated > EXN_MINTHRESH) {    // every threshold's floor
        exnhostret(x, t, args, status);
    }
    x->exn = 0;
    for (i32 i = 0, slot = 0; i < t->nresults; i++) {
        STEPADD(host, 1);       // its function, so its results
        u64 cv   = t->vals[t->nparams+i];
        u32 code = (u32)(cv & 0xff);
        if (vtisref(code)) {
            return hostresults(x, t, args, i, slot);
        } else if (code==VT_I32 || code==VT_F32) {
            hostzext(args + slot);
        }
        slot += code==VT_V128 ? 2 : 1;
    }
    return SWASHM_OK;
}

// Make what a stopped host function left in args, the arguments of a call
// of type t, fit for another callee: zeros above each i32 and f32 (I12),
// and null for a word that is no reference of its type (I9). The
// function's own type won't do for t: a declared subtype of the call's
// may have wider parameters (M9).
static void hostargs(swashm_Store *s, CanonType *t, u64 *args)
{
    for (i32 i = 0, slot = 0; i < t->nparams; i++) {
        STEPS(1);
        u64 cv   = t->vals[i];
        u32 code = (u32)(cv & 0xff);
        if (code==VT_I32 || code==VT_F32) {
            hostzext(args + slot);
        } else if (!hostref(s, t, cv, args[slot])) {
            args[slot] = 0;
        }
        slot += code==VT_V128 ? 2 : 1;
    }
}

// The resume marker belongs to the rerun of the stopped call alone. A
// rerun CALLI or TCALLI reads its callee from the table again, which the
// host may have changed while suspended: if it no longer finds the
// marked host function, the rerun goes elsewhere and never reaches
// callhostfn, and the marker would outlive it, telling a later fresh
// call at the same instruction it was resumed (§7.4). swashm_resume
// drops it here, before run() reruns the call, so no handler pays, and
// makes the arguments fit for the other callee (hostargs). A rerun CALLR
// or TCALLR (M9) reads its reference slot again, whose word callhostfn
// put back: it must still hold the function.
static void resumecheck(swashm_Exec *x)
{
    Cell        *ip = x->resumeip;
    swashm_Func *f  = x->resumehost;
    if (!ip) {
        return;
    }
    if (ip != x->r.ip) {
        f = 0;                  // not the stop's call: stale
    } else if (ip->h==x->calli || ip->h==x->tcalli ||
               ip->h==x->calli64 || ip->h==x->tcalli64) {
        swashm_Table *tab = x->r.inst->tables[ip[2].w.hi];
        u64           i   = x->r.fp[ip[1].r.a];
        if (ip->h==x->calli || ip->h==x->tcalli) {
            i = (u32)i;         // the i64 table forms (M7) read all 64
        }
        if (i>=tab->size || (swashm_Func *)(uptr)tab->elems[(uz)i]!=f) {
            hostargs(x->store, x->r.inst->types[ip[2].w.lo],
                     x->r.fp + ip[1].r.d);
            f = 0;
        }
    } else if (ip->h==x->callr || ip->h==x->tcallr) {
        if (x->r.fp[ip[1].r.a] != (u64)(uptr)f) {
            f = 0;
        }
    }
    if (!f) {
        x->resumehost = 0;
        x->resumeip   = 0;
    }
}

// callhostfn with run()'s fuel register (§7.4): folds it into x->fuel,
// so the host sees the whole total, and on success returns the next
// slice for the register, as refuel would take it at the next charge;
// on failure ~status, negative, and the register stays folded.
// Otherwise that charge would always fail into refuel and run its
// handler twice (E9, E17: a tenth of bench/hostcall). It stays exact:
// whatever the host did through the API (swashm_setfuel, swashm_charge,
// nested calls, which fold their own registers back) left the new total
// in x->fuel, read only after the call, and moving part of it into the
// register keeps the sum. A slice smaller than the next charge still
// refuels there, as refuel takes max(pending, slice). With an interrupt
// pending the register stays empty, so the next charge refuels and stops
// there; one raised by another thread after this load waits for a
// refuel, within a slice (swashm.h). The fold and the refill live here,
// so that run()'s side stays one call that passes the register and
// takes it back: E19's inline refill changed run()'s registers and
// layout, and biron's fib and the M4's vm ran 5% slower. One i64, not
// a struct, which Win64 returns through memory: with one, biron's
// hostcall ran 3% slower even as its fuel cost fell.
//
// Two forms (fix heap w1): callhostgc serves a GC store (GCM_GC), its
// callhostfn<1> with the argument copy and its restore (gchostback),
// and callhost every other store. callhost passes a GC store's calls
// on in tail position, first after the fuel, once f is a host function
// made by the API (callhostfn checks that before it reads the store;
// without the test here GCC's -O2 hostcall ran 1.18x on the M4, fix
// heap w2). With the copy's branches inline, every store's host calls
// paid for them: hostcall 1.14-1.21x master's time on the M4 (clang)
// and 1.29x on biron (GCC), M11 gate v1; with the GC call from the
// middle of callhostfn<0>, or from here without the expect, GCC spilled
// three more registers around the host function, biron 1.16x. The mode
// is read once, before the call: a host function whose nested
// instantiation first makes the store GCM_GC returns through the plain
// form, without a copy (gc.cpp's gcvisitregs tells it by its top).
// Each form spells out the fold and the refill (HOSTREFILL) rather than
// sharing a template, so that at -O0 the plain form is one call deep,
// as master's callhost was, with no parameter copies (§7.7, fix heap
// w2): the shared callhostt cost -O0 hostcall 1.22x master's time on
// the M4 (clang), this form 1.10x, the rest gchostenter's test.
#ifndef SWASHM_BENCH_NOFUEL
#define HOSTREFILL(x, r)                                                \
    if (!__atomic_load_n(&(x)->interrupt, __ATOMIC_RELAXED)) {          \
        r = (x)->slice<(x)->fuel ? (x)->slice : (x)->fuel;              \
        (x)->fuel -= r;                                                 \
    }
#else
#define HOSTREFILL(x, r)
#endif

[[gnu::noinline]]
static i64 callhostgc(swashm_Exec *x, swashm_Func *f, u64 *args)
{
    i32 status = callhostfn<1>(x, f, args);
    if (status != SWASHM_OK) {
        return ~(i64)status;
    }
    i64 r = 0;
    HOSTREFILL(x, r)
    return r;
}

// Before f is called x must have paid what it owes for collections
// (x->owed, runpay in api.cpp), which takes the next fuel. f may set that
// itself, as a budget for a nested call, and this one would pay for what
// others did before f, but only in small grants. So the call stops before
// f, as at a charge, and the resume pays first. This is so for f's rerun
// after a stop, too, whether Wasm called f or the host (the stub's ENTER).
// Not if f is what a host function calls itself, a nested activation's
// ENTER: that is a part of its caller's work, runs no Wasm and is free,
// and nothing could resume it.
static b32 hostowes(swashm_Exec *x)
{
    return __builtin_expect(!x->fuel, 0) && x->owed &&  // no fuel if it owes
           (x->r.ip!=x->stub || x->depth==1);
}

// f's call when hostowes: it stops, unless a debug hook pays. callhost
// leaves by a tail call, since a test of a status in callhostfn, never
// taken, cost the hostcall kernel 5-9% on the M4 (clang).
[[gnu::noinline]]
static i64 hostowed(swashm_Exec *x, swashm_Func *f, u64 *args)
{
    i32 status = x->dbghook ? dbgfuel(x, 0) : SWASHM_OUTOFFUEL;
    if (status == SWASHM_OK) {
        return callhost(x, f, args, 0);
    }
    x->uncalled  = x->resumehost!=f || x->resumeip!=x->r.ip;
    x->need      = 0;           // but for x->owed
    return ~(i64)status;
}

[[gnu::noinline]]
static i64 callhost(swashm_Exec *x, swashm_Func *f, u64 *args, i64 fuel)
{
    fuel   += x->fuel;
    x->fuel = fuel;
    x->had  = (u64)fuel;        // here, from its register
    if (hostowes(x)) {
        return hostowed(x, f, args);
    }
    if (f->fn && f->type &&
        __builtin_expect(x->store->gc.mode==GCM_GC, 0)) {
        return callhostgc(x, f, args);
    }
    i32 status = callhostfn<0>(x, f, args);
    if (status != SWASHM_OK) {
        return ~(i64)status;
    }
    i64 r = 0;
    HOSTREFILL(x, r)
    return r;
}
#undef HOSTREFILL

// A tail call's frame (§11.1): move the callee's P arguments from src
// down to fp, where src >= fp, so a forward copy is overlap-safe, then
// zero its locals. Out of line, so that the tail-call handlers keep no
// value live across a call, which on arm64 cost clang registers in every
// handler (§6.10, the dispatch gate's spill count). The empty asm keeps
// the loops from becoming memmove or memset calls, as in zeroslots().
// Base 0, src == fp, has the arguments in place (§6.4 rule 8): nothing
// moves, but the locals are still zeroed.
[[gnu::noinline]]
static void tailentry(u64 *fp, u64 *src, Code *c)
{
    if (src != fp) {
        for (i32 i = 0; i < c->pslots; i++) {
            STEPS(1);
            fp[i] = src[i];
            asm ("" : "+r"(fp));
        }
    }
    u64 *p = fp + c->zfrom;
    for (i32 i = 0; i < c->zcount; i++) {
        STEPS(1);
        p[i] = 0;
        asm ("" : "+r"(p));
    }
}

// Zero n slots at function entry. The empty asm makes p opaque on every
// iteration, so neither compiler turns the loop into memset or bzero:
// the library calls no libc function on this path (§12.3).
[[gnu::noinline]]
static void zeroslots(u64 *p, i32 n)
{
    for (i32 i = 0; i < n; i++) {
        STEPS(1);
        p[i] = 0;
        asm ("" : "+r"(p));
    }
}
