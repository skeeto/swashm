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
#endif

// The fuel left after paying c, for CHARGE. At -O2 it inlines to the
// subtraction; at -O0 the call keeps the difference out of run()'s frame
// (§7.7): GCC on ppc32 and armhf gives every 64-bit result its own slot.
static i64 fuelleft(i64 fuel, i64 c)
{
    return fuel - c;
}

// Does an n-byte access at ea run past size? Likewise out of line at -O0,
// where clang on ppc32 spills a 64-bit compare's blocks (§7.7).
static b32 memout(u64 ea, u64 n, u64 size)
{
    return ea + n > size;
}

// GCC's SLP vectorizer would pair the loads of x->r at entry with
// SYNC's stores, then keep ip, fp, rec and inst in vector registers, and
// the shuffles grow the shared dispatch block past what GCC unfactors:
// every handler ends in one indirect branch (2 left of 26 with GCC 16 on
// aarch64). swashm.cpp's unity pragma turns it off for the whole build,
// not an attribute on run(): GCC never inlines across a mismatch of
// optimize attributes, and the pragma gives every function one, so
// run() called every float op, compare and load helper.

[[gnu::noinline, gnu::used]]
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

    Cell            *ip      = x->r.ip;     // registers
    u64             *fp      = x->r.fp;
    Frame           *rec     = x->r.rec;
    swashm_Instance *inst    = x->r.inst;
    u8              *mem     = inst->mem0->base;
    u64              memsize = inst->mem0->size;
    i64              fuel    = 0;           // the slice: the first charge
    i64              pending = 0;           // the charge that failed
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

    #ifdef SWASHM_TEST
    i32 tframe = testframe(inst, ip);       // slot checks (§7.7 rule 7)
    #  define TESTFRAME(n)      tframe = (n)
    #  define SLOT(s)           fp[(s) < tframe ? (s) : (__builtin_trap(), 0)]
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
    #define NEXT(n)   do { ip += (n); CHAOS; goto *ip->h; } while (0)
    #define JUMP(b)   do { ip = (b) + (b)->br.disp; CHAOS; goto *ip->h; } \
                      while (0)
    #define CHARGE(n) do { pending = (i64)(n);                            \
                           left = fuelleft(fuel, pending);                \
                           if (left < 0) goto refuel;                     \
                           fuel = left; } while (0)
    #define TRAP(k)   do { x->trap = (k); goto trap; } while (0)
    #define SYNC      do { x->r.ip = ip; x->r.fp = fp; x->r.rec = rec; \
                           x->r.inst = inst; } while (0)

    goto *ip->h;

    #include "h_ctl.inc"
    #include "h_int.inc"
    #include "h_float.inc"
    #include "h_mem.inc"
    #include "h_ref.inc"
    #include "h_simd.inc"
    #include "h_fused.inc"

  hostcall:                     // f: host function, e: return ip
    SYNC;                       // ip stays at the call: a stop reruns it
    x->fuel += fuel;            // the host sees the whole total,
    fuel = 0;                   //   and the next charge refills
    status  = callhost(x, f, fp + ip[1].r.d);   // non-inlined
    mem     = inst->mem0->base; // the host may have grown memory 0
    memsize = inst->mem0->size; //   (fixes safe's stale memsize)
    if (status != SWASHM_OK) goto hoststatus;
    ip = e;
    goto *ip->h;
  hoststatus:                   // callhost mapped status: a trap traps;
    x->resumehost = f;          //   a stop stops at the call, to rerun
    x->resumeip   = ip;         //   it on resume, told it was resumed;
    if (status == SWASHM_TRAP) {//   anything else (from a nested call)
        goto trap;              //   ends the activation. Backtraces
    }                           //   show f (§7.6)
    goto stop;                  // EXCEPTION (3.0) rethrows here at M10
  unimplemented: __attribute((unused)); // reserved: no handler jumps
    TRAP(SWASHM_TRAP_INTERNAL);         //   here since M3 (§17)

  refuel:                       // ip: the charging instruction; nothing written
    t0 = (u64)(x->fuel + fuel);             // the total: at most 2^62
    if (__atomic_load_n(&x->interrupt, __ATOMIC_RELAXED)) {
        __atomic_store_n(&x->interrupt, 0, __ATOMIC_RELAXED);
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
    return status;
  trap:
    SYNC;
    x->fuel += fuel;
    return SWASHM_TRAP;
  exhausted:
    SYNC;
    x->fuel += fuel;
    return SWASHM_EXHAUSTED;

    #undef OA
    #undef OB
    #undef OC
    #undef OD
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
    #undef MOVESLOTS
}

// Record a static trap message for a host trap.
static void hostmsg(swashm_Exec *x, swashm_Str s)
{
    x->msglen = (i32)s.len;
    xcpy(x->msg, s.data, s.len);
}

// May a host function return word w for a result of canonical type cv?
// Null needs a nullable type. Function references must be valid funcref
// words of this store (§4.7), and externrefs words in the externref
// encoding, as at every other API entry: low bits 10, the others being
// reserved for GC references. No word is a bottom type's, nor yet an
// exnref's (M10). 3.0 adds the subtype check of concrete function
// references (M9) and exnref handles (M10).
static b32 hostref(swashm_Store *s, u64 cv, u64 w)
{
    u32 code = (u32)(cv & 0xff);
    if (!vtisref(code)) {
        return 1;
    }
    if (!w) {
        return (cv & VT_NULLABLE) != 0;
    }
    switch (code) {
    case HT_FUNC:
    case VT_CONCRETE: return funcword(s, w);
    case HT_EXTERN:   return (w & 3) == 2;
    }
    return 0;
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
// the activation (EXCEPTION only while one is pending). A value that is
// not a status is SWASHM_TRAP_HOST "host function returned an invalid
// status", and a bad reference result likewise traps.
[[gnu::noinline]]
static i32 callhost(swashm_Exec *x, swashm_Func *f, u64 *args)
{
    CanonType *t = f->type;
    if (!f->fn || !t) {         // not a host function made by the API
        x->trap = SWASHM_TRAP_INTERNAL;
        return SWASHM_TRAP;
    }
    swashm_Store *s = x->store;
    i32 nslots = t->pslots>t->rslots ? t->pslots : t->rslots;
    x->r.top = args + nslots;

    swashm_Call call = {};
    call.exec     = x;
    call.caller   = x->r.inst==&s->hostinst ? 0 : x->r.inst;
    call.func     = f;
    call.type     = (swashm_FuncType *)t;
    call.user     = f->user;
    call.slots    = args;
    call.nparams  = t->pslots;
    call.nresults = t->rslots;
    call.resumed  = x->resumehost==f && x->resumeip==x->r.ip;
    x->resumehost = 0;
    x->resumeip   = 0;
    x->trap       = 0;          // so a bare SWASHM_TRAP is told apart
    x->msglen     = 0;

    // A nested call that fails takes a fresh stop snapshot, and one that
    // succeeds drops it. If f passes the failure on, returning the same
    // status, the snapshot stays, as where its failure came from. If f
    // fails alone, or with another status (it swallowed a trap, then
    // yields), stopdepth 0 has enter() take one at the call (§7.6).
    i32 stopdepth = x->stopdepth;
    x->stopdepth  = 0;
    swashm_Func *target = x->r.target;
    x->r.target = f;
    i32 status = f->fn(&call);
    x->r.target = target;
    if (status==SWASHM_OK && !x->stopdepth) {
        x->stopdepth = stopdepth;
    } else if (status!=SWASHM_OK && status!=x->stopstatus) {
        x->stopdepth = 0;
    }
    switch (status) {
    case SWASHM_OK:
        for (i32 i = 0, slot = 0; i < t->nresults; i++) {
            u64 cv   = t->vals[t->nparams+i];
            u32 code = (u32)(cv & 0xff);
            if (code==VT_I32 || code==VT_F32) {
                args[slot] = (u32)args[slot];
            } else if (!hostref(s, cv, args[slot])) {
                x->trap = SWASHM_TRAP_HOST;
                hostmsg(x, cstr("host function returned an invalid "
                                "reference"));
                return SWASHM_TRAP;
            }
            slot += code==VT_V128 ? 2 : 1;
        }
        return SWASHM_OK;
    case SWASHM_TRAP:           // swashm_trap's, or a nested call's
        if (!x->trap) {
            x->trap = SWASHM_TRAP_HOST;
        }
        return SWASHM_TRAP;
    case SWASHM_EXCEPTION:      // 3.0: swashm_throw's, or a nested call's
        if (x->exn) {
            return status;
        }
        break;
    case SWASHM_MALFORMED:
    case SWASHM_INVALID:
    case SWASHM_LIMIT:
    case SWASHM_OOM:
    case SWASHM_LINKERR:
    case SWASHM_EXHAUSTED:
    case SWASHM_OUTOFFUEL:
    case SWASHM_INTERRUPTED:
    case SWASHM_YIELDED:
    case SWASHM_BADCALL:
        return status;
    }
    x->trap = SWASHM_TRAP_HOST;
    hostmsg(x, cstr("host function returned an invalid status"));
    return SWASHM_TRAP;
}

// Zero n slots at function entry. The empty asm makes p opaque on every
// iteration, so neither compiler turns the loop into memset or bzero:
// the library calls no libc function on this path (§12.3).
[[gnu::noinline]]
static void zeroslots(u64 *p, i32 n)
{
    for (i32 i = 0; i < n; i++) {
        p[i] = 0;
        asm ("" : "+r"(p));
    }
}
