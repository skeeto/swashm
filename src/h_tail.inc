// h_tail.inc: tail call handlers: TCALL, TCALLX, TCALLI, TCALLI64 (§11.1)
//
// Included by run() in interp.cpp, after h_mem.inc. Handlers use run()'s
// registers, its scratch variables and its macros only, and follow §7.7,
// as h_ctl.inc's do. Owner: M6 tail, then M9 refx, whose TCALLR (an
// entry h_ctl.inc defines) joins TCALLI's block here (§11.6).
//
// Their own file, and that place among the handlers, for §10.3: inline
// in h_ctl.inc, ahead of every hot handler, they moved all of run()'s
// code by a few hundred bytes, and the alternating A/B against master
// (best of 9 on the M4) had vm 1.09x slower with clang and 1.06x with
// GCC, GCC's hostcall 1.14x, with no handler's code changed but for
// register names. After h_fused.inc, or past run()'s exits, clang's vm
// stayed 1.04-1.06x and GCC's hostcall went to 1.4x; here every 2.0
// kernel is within a few percent on both compilers (§17, M6 fix).
//
// Two hints keep the hot handlers' registers as they were (§9.4's spill
// count). On x86-64 the stack check reads STACKEND, run()'s volatile
// copy of x->stackend, from the stack: a read of x in a handler made
// clang keep x in a register at every dispatch and reload it, with fp,
// before each charged handler's dispatch (run()'s stack-pointer operands
// 686 to 914, PE 644 to 878). Elsewhere it is x->stackend, which costs
// clang arm64 nothing. And a host callee is unlikely: the two more
// paths into hostcall, which reads x, did the same (without the hint:
// 918, PE 882).
//
// Under GCC on AArch64 those two paths go to TAILHOST, a copy of
// run()'s hostcall but for its shared hoststatus exit, not to hostcall
// itself (§10.3, M6 gate round 2). Into the shared block, the hinted
// edges made 2.0's hostcall kernel 1.35x master (best of 25 on the M4;
// median of 30 runs 1.55x): GCC moved CALLX's host path from beside
// CALLX to run()'s far end. Unhinted, it stayed beside CALLX, but vm
// went to 1.13x: that block moved all the code behind it. With the
// copy, hostcall's best is master's and its median 0.84x, and vm is
// within 3% of m6. Every other compiler and target compiles the code
// below exactly as before.
//
// This is free and unencumbered software released into the public domain.

#if defined(__clang__) || !defined(__aarch64__)
#  define TAILHOSTCOPY 0
#  define TAILHOST     hostcall
#else
#  define TAILHOSTCOPY 1
#  define TAILHOST     tailhost
#endif

// A tail call's entry to Code c: check the callee's frame at fp, then
// charge, and only then write: tailentry() moves the arguments down to
// fp[0..P) and zeroes the locals, out of line with ip already set, so
// that no handler value but the fuel lives across the call (§6.10).
#define TAILFRAME                                                           \
    if (STACKEND - fp < c->frameslots) goto exhausted;                      \
    CHARGE(c->cost);                                                        \
    SPANCHECK(ip[1].r.d, c->pslots)

#define TAILENTER                                                           \
    t0 = ip[1].r.d;                                                         \
    ip = c->ir;                                                             \
    tailentry(fp, fp + t0, c);                                              \
    TESTFRAME(c->frameslots);                                               \
    ACCKILL;                                                                \
    CHAOS;                                                                  \
    goto *ip->h

// A tail call to Wasm function f, maybe another instance's. The record
// keeps the caller's caller's instance, which its return restores.
#define TAILWASM                                                            \
    c = f->code;                                                            \
    TAILFRAME;                                                              \
    if (f->inst != inst) {                  /* switch: reload the pair */   \
        inst    = f->inst;                                                  \
        mem     = inst->mem0->base;                                         \
        memsize = inst->mem0->size;                                         \
    }                                                                       \
    TAILENTER

// The callee's frame replaces this one at fp, under the same record, so
// the callee returns to this function's caller. The stack check is the
// callee's frame at fp, and with the charge comes before anything moves:
// a stop leaves the arguments in place, and the rerun finds them. Then
// the arguments move down to fp[0..P), overlap allowed. A host callee
// replaces nothing: it runs through hostcall (TAILHOST), and returns to
// the following RETN, which passes its results on.
L_TCALL:                                    // r.d base; cell 2: Code *
    c = (Code *)ip[2].p;
    TAILFRAME;
    TAILENTER;                              // same instance: no reload

L_TCALLX:                                   // ri.d base, ri.i function index
    f = inst->funcs[ip[1].ri.i];
    if (__builtin_expect(f->host, 0)) {
        e = ip + 2;                         // RETN base, R
        goto TAILHOST;
    }
    TAILWASM;

L_TCALLI:                                   // r.d base, r.a index slot;
    tab = inst->tables[ip[2].w.hi];         //   cell 2 w.lo type, w.hi table
    t0  = (u32)OA;
    if (t0 >= tab->size) TRAP(SWASHM_TRAP_UNDEFINED);
    f = (swashm_Func *)(uptr)tab->elems[(uz)t0];    // checked words
    if (!f) TRAP(SWASHM_TRAP_UNINITIALIZED);
    if (f->type != inst->types[ip[2].w.lo]) goto tcallisub;
  tcallijoin:                               // tcallisub and TCALLR join
    if (__builtin_expect(f->host, 0)) {
        e = ip + 3;                         // RETN base, R
        goto TAILHOST;
    }
    TAILWASM;

L_TCALLI64:                                 // TCALLI on an i64 table (M7),
    if (OA > 0xffffffff) TRAP(SWASHM_TRAP_UNDEFINED);  // as CALLI64 is
    goto L_TCALLI;                          //   on CALLI (h_ref.inc)

#if TAILHOSTCOPY
  tailhost:                     // interp.cpp's hostcall, to its hoststatus
    SYNC;
    t0      = (u64)callhost(x, f, fp + ip[1].r.d, fuel);
    mem     = inst->mem0->base;
    memsize = inst->mem0->size;
    if ((i64)t0 < 0) goto hoststatus;
    fuel = (i64)t0;
    ip = e;
    ACCKILL;
    goto *ip->h;
#endif

#undef TAILFRAME
#undef TAILENTER
#undef TAILWASM
#undef TAILHOST
#undef TAILHOSTCOPY
