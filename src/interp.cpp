// interp.cpp: the interpreter: run(), its registers, macros and exits
//
// One function, run(), executes linked IR by computed goto (§7.1). Its
// handlers live in the h_*.inc fragments, one owner each, and use only
// the registers, scratch variables and macros defined here: that
// vocabulary is frozen (§12.1). Handlers that charge fuel decide, then
// charge, then write, so a refuel can rerun them from the start.
//
// Exits. EXIT returns SWASHM_OK; trap, exhausted, refuel's stops and
// hoststatus fold the fuel register into x->fuel, sync the registers
// into x->r, and return a status. unimplemented is M0's: a handler not
// written yet traps with SWASHM_TRAP_INTERNAL.
//
// In SWASHM_TEST builds NEXT and JUMP call the chaos hook (§9.5) when a
// test sets one: it scribbles on the current frame's slots between
// instructions, which the handlers must survive (§4.7).
//
// This is free and unencumbered software released into the public domain.

#ifdef SWASHM_TEST
// The chaos hook: hand the current frame's slots to the test. Frames are
// found by ip; the exec stub and host functions have none. Unused until
// handlers use NEXT and JUMP (M2), except by the unit test.
[[gnu::noinline, maybe_unused]]
static void testchaos(swashm_Instance *inst, Cell *ip, u64 *fp)
{
    Code *c = codeat(inst->module, ip);
    if (c) {
        testhooks.chaos(testhooks.chaosctx, fp, c->frameslots);
    }
}
#endif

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

    u64              t0, t1;                // handler scratch (§7.7)
    Code            *c;
    swashm_Func     *f;
    swashm_Table    *tab;
    Cell            *e;
    i32              status;
    (void)mem; (void)memsize; (void)tab;    // until M2

    // OA-OD are checked against the frame in SWASHM_TEST builds from M2,
    // which finds the current Code with codeat after each call and return.
    #define OA        fp[ip[1].r.a]         // slot operands
    #define OB        fp[ip[1].r.b]
    #define OC        fp[ip[1].r.c]
    #define OD        fp[ip[1].r.d]
    #ifdef SWASHM_TEST
    #  define CHAOS   if (testhooks.chaos) testchaos(inst, ip, fp)
    #else
    #  define CHAOS   (void)0
    #endif
    #define NEXT(n)   do { ip += (n); CHAOS; goto *ip->h; } while (0)
    #define JUMP(b)   do { ip = (b) + (b)->br.disp; CHAOS; goto *ip->h; } \
                      while (0)
    #define CHARGE(n) do { if (fuel < (n)) { pending = (n); goto refuel; } \
                           fuel -= (n); } while (0)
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
  hoststatus:                   // M0: a trap traps, anything else stops at
    if (status == SWASHM_TRAP) {//   the call. M2 core adds EXCEPTION (3.0)
        goto trap;              //   and non-status values (TRAP_HOST)
    }
    if (status==SWASHM_YIELDED || status==SWASHM_OUTOFFUEL ||
        status==SWASHM_INTERRUPTED) {
        x->resumehost = f;      // the rerun is told it was resumed
        x->resumeip   = ip;
    }
    goto stop;
  unimplemented:                // M0: a handler not written yet
    TRAP(SWASHM_TRAP_INTERNAL);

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
  stop:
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
}

// A host function call from run(): x->r is synced and the fuel folded.
// M0 stub: no host function can be created yet (swashm_newfunc returns
// 0), so reaching here is a broken invariant. M2 core implements §7.4:
// x->r.top, the swashm_Call (caller 0 for &store->hostinst; resumed from
// x->resumehost and x->resumeip, then cleared), funcref result checks,
// the status mapping.
[[gnu::noinline]]
static i32 callhost(swashm_Exec *x, swashm_Func *, u64 *)
{
    x->trap = SWASHM_TRAP_INTERNAL;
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
