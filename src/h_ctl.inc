// h_ctl.inc: control handlers: branches, calls, returns, fuel, traps
//
// Included by run() in interp.cpp. Handlers use run()'s registers, its
// scratch variables and its macros only, and follow §7.7. Owner: M2 core,
// then M9 refx: the M9 entries, whose CALLR, BRNULL and BRNONNULL join
// CALLI's and BRCM's blocks (§11.6).
//
// Every handler that charges decides first (conditions, table lookups,
// stack checks), then charges, then writes (moves, records, zeroing), so
// a refuel or a stop reruns it whole (§7.1). A taken edge charges its
// branch cell's cost, a fall-through its fall cost (§6.6).
//
// Value moves (BRM, BRCM, BRTABLE, RETN) have memmove semantics. A single
// slot, the common case, moves inline; longer spans go through xmov.
//
// The entry paths (§6.7, §7.3). PUSHFRAME checks the value stack and the
// frame records, both before the charge, so exhaustion never looks like a
// fuel stop and a stop leaves nothing written. It reads the call base
// from cell 1's r.d (ri.d for CALLX). Zeroing comes in three kinds:
// ZEROSLOTS, the generic helper; ZEROFOUR, four unconditional stores,
// safe since every frame has zfrom + 4 <= frameslots (the Code contract,
// which verify must check, since the stack check covers only frameslots);
// and ZEROANY, which picks between them by zcount for the callees known
// only at run time. ENTERWASM expects f, the callee, and expands its own
// indirect branch at each call kind; ENTER uses the generic zeroing, so
// it touches exactly the declared locals.
//
// This is free and unencumbered software released into the public domain.

#define PUSHFRAME(cont)                                                     \
    if (x->stackend - fp - ip[1].r.d < c->frameslots) goto exhausted;       \
    if (rec == x->recend) goto exhausted;                                   \
    CHARGE(c->cost);                                                        \
    rec->ret = (cont);  rec->fp = fp;  rec->inst = inst;  rec++;            \
    fp += ip[1].r.d

#define ZEROSLOTS   zeroslots(fp + c->zfrom, c->zcount)
#define ZEROFOUR    fp[c->zfrom]   = 0;  fp[c->zfrom+1] = 0;                 \
                    fp[c->zfrom+2] = 0;  fp[c->zfrom+3] = 0
#define ZEROANY     if (c->zcount > 4) { ZEROSLOTS; } else { ZEROFOUR; }

// ip is set before the zeroing, and the instance switched, so that no
// handler value but the fuel lives across zeroslots() (§6.10 8f).
#define ENTERCODE(zero)                                                     \
    ip = c->ir;                                                             \
    zero;                                                                   \
    TESTFRAME(c->frameslots);                                               \
    ACCKILL;                                                                \
    CHAOS;                                                                  \
    goto *ip->h

#define ENTERWASM(cont, zero)                                               \
    c = f->code;                                                            \
    PUSHFRAME(cont);                                                        \
    if (f->inst != inst) {                  /* switch: reload the pair */   \
        inst    = f->inst;                                                  \
        mem     = inst->mem0->base;                                         \
        memsize = inst->mem0->size;                                         \
    }                                                                       \
    ENTERCODE(zero)

#define RETURN                                                              \
    harden(rec > x->recs);                                                  \
    rec--;                                                                  \
    ip = rec->ret;                                                          \
    fp = rec->fp;                                                           \
    if (rec->inst != inst) {                                                \
        inst    = rec->inst;                                                \
        mem     = inst->mem0->base;                                         \
        memsize = inst->mem0->size;                                         \
    }                                                                       \
    TESTFRAME(testframe(inst, ip));                                         \
    ACCKILL;                                                                \
    CHAOS;                                                                  \
    goto *ip->h

// Move n slots from src to dst within the frame, memmove semantics.
#define MOVESLOTS(dst, src, n)                                              \
    SPANCHECK(dst, n);                                                      \
    SPANCHECK(src, n);                                                      \
    if ((n) == 1) {                                                         \
        fp[dst] = fp[src];                                                  \
    } else {                                                                \
        xmov(fp + (dst), fp + (src), (iz)(n)*8);                            \
    }

// Typed function references (M9, §11.6). Each of the five ops is an
// entry that does its own part, the tests, and joins the 2.0 handler
// that does the rest: CALLR CALLI's callee, TCALLR TCALLI's (h_tail.inc),
// BRNULL and BRNONNULL BRCM's edges; and call_indirect's subtype test,
// off CALLI's and TCALLI's code, joins them back too. The four groups
// below are expanded where REFPLACE says, a layout choice and not a
// semantic one, as memx's entries are (h_mem.inc): GCC reorders all of
// run() for any block added, and 2.0's kernels follow their hot
// handlers' placement. As whole handlers, where M9's contract and refx
// first had them, GCC 16's vm and matmul ran 1.04-1.10x master on the
// M4, and fib 1.12x, sha256 1.08x and tailcall 1.09x on the i9.
//
// On x86-64 the cost follows the 64-byte lines the hot handlers span,
// weighted by how often each runs: sha256 ran 1.08x-1.17x on the i9 in
// nine placements that spanned 14-33% more lines than master's. Its
// four places (REFPLACE 0: REFASNN after RETP, then in h_ref.inc the
// subtype test after TABLESET, the call entries after TABLEGROW and the
// branches after CONST32), picked by that count over 54 single places
// and 150 random splits of mingw GCC 16 objects, span no more than
// master's for any kernel, and on the i9 every 2.0 kernel then ran
// within 2% of master. AArch64 GCC follows no such count. There
// CMakeLists.txt starts each handler on a 32-byte boundary, for vm (see
// there), and the four groups go together before ELEMDROP (REFPLACE 1),
// the M4's best for matmul of 48 single places so aligned: 1.00x master,
// where refx r1's places ran 1.05x. Each was judged with ASLR off at
// eight load addresses 16 KiB apart, since which addresses run fast
// moves the M4's vm by up to 8%, more than a placement does. clang
// takes the x86-64 places, within 3% (M9 fix refx r1 and w3, §17).
#if defined(__aarch64__) && !defined(__clang__)
#  define REFPLACE 1
#else
#  define REFPLACE 0
#endif

// CALLR's callee checks its own frame where it lies (I5; callhostfn
// bounds a host function's slots by the stack), so only test builds
// check its type, standing in for validation in fuzz_verify, whose IR
// has no slot types
#ifdef SWASHM_TEST
#  define REFCALLRTYPED 1
#else
#  define REFCALLRTYPED 0
#endif

// call_indirect's mismatch: only a declared subtype passes (canonsub),
// so 2.0's handlers keep their one compare, with these as its target
#define REFSUBENTRIES                                                       \
  callisub:                                                                 \
    if (!canonsub(f->type, inst->types[ip[2].w.lo])) {                      \
        TRAP(SWASHM_TRAP_SIGNATURE);                                        \
    }                                                                       \
    goto callijoin;                                                         \
  tcallisub:                                                                \
    if (!canonsub(f->type, inst->types[ip[2].w.lo])) {                      \
        TRAP(SWASHM_TRAP_SIGNATURE);                                        \
    }                                                                       \
    goto tcallijoin;

// call_ref and return_call_ref: null traps NULLFUNC, then the word is
// checked as a funcref from a slot (§4.7), the two sharing one copy of
// the checks (t1 says which). TCALLR checks the callee's type in every
// build, as TCALLI does: tailentry copies the callee's P argument slots
// from the base, which the verifier bounds by cell 2's type, so a callee
// of another type, a translator bug since validation rules it out, could
// read past the caller's frame. r.d base, r.a the reference; cell 2 w.lo
// the type, w.hi 0; TCALLR is followed by RETN base, R.
#define REFCALLENTRIES                                                      \
L_CALLR:                                                                    \
    t1 = 0;                                                                 \
    goto callref;                                                           \
L_TCALLR:                                                                   \
    t1 = 1;                                                                 \
  callref:                                                                  \
    if (!OA) TRAP(SWASHM_TRAP_NULLFUNC);                                    \
    if (!funcword(inst->store, OA)) TRAP(SWASHM_TRAP_INTERNAL);             \
    f = (swashm_Func *)(uptr)OA;            /* a checked word */            \
    if (!t1 && !REFCALLRTYPED) goto callijoin;                              \
    if (f->type != inst->types[ip[2].w.lo] &&                               \
        !canonsub(f->type, inst->types[ip[2].w.lo])) {                      \
        TRAP(SWASHM_TRAP_INTERNAL);                                         \
    }                                                                       \
    if (!t1) goto callijoin;                                                \
    goto tcallijoin;

// br_on_null and br_on_non_null with values to move: BRCM's format and
// edges, on a test of all 64 bits of r.c (null is the word 0)
#define REFBRENTRIES                                                        \
L_BRNULL:                                                                   \
    if (OC) goto brcmfall;                                                  \
    goto brcmtaken;                                                         \
L_BRNONNULL:                                                                \
    if (OC) goto brcmtaken;                                                 \
    goto brcmfall;

// ref.as_non_null: r.a stays in place, as the result, so only null does
// anything
#define REFASNNENTRY                                                        \
L_REFASNN:                                                                  \
    if (!OA) TRAP(SWASHM_TRAP_NULLREF);                                     \
    NEXT(2);


// Branches

L_BR:                                       // branch cell 1
    CHARGE(ip[1].br.cost);
    JUMP(ip + 1);

L_BRZ:                                      // r.a i32; r.c fall; cell 2
    if (!(u32)OA) {
        CHARGE(ip[2].br.cost);
        JUMP(ip + 2);
    }
    CHARGE(ip[1].r.c);
    NEXT(3);

L_BRNZ:
    if ((u32)OA) {
        CHARGE(ip[2].br.cost);
        JUMP(ip + 2);
    }
    CHARGE(ip[1].r.c);
    NEXT(3);

L_BRZ64:
    if (!OA) {
        CHARGE(ip[2].br.cost);
        JUMP(ip + 2);
    }
    CHARGE(ip[1].r.c);
    NEXT(3);

L_BRNZ64:
    if (OA) {
        CHARGE(ip[2].br.cost);
        JUMP(ip + 2);
    }
    CHARGE(ip[1].r.c);
    NEXT(3);

L_BRM:                                      // r.d dst, r.a src, r.b n; cell 2
    CHARGE(ip[2].br.cost);
    MOVESLOTS(ip[1].r.d, ip[1].r.a, ip[1].r.b);
    JUMP(ip + 2);

L_BRCM:                                     // r.c cond; cell 2 w.lo fall; cell 3
    if ((u32)OC) {
      brcmtaken:                            // BRNULL's and BRNONNULL's
        CHARGE(ip[3].br.cost);              //   edges too (REFBRENTRIES)
        MOVESLOTS(ip[1].r.d, ip[1].r.a, ip[1].r.b);
        JUMP(ip + 3);
    }
  brcmfall:
    CHARGE(ip[2].w.lo);
    NEXT(4);

L_BRTABLE:                                  // r.a index, r.b src, r.c n;
    t0 = (u32)OA;                           //   cell 2 w.lo k; k+1 branch
brtable:                                    //   cells, the default last,
    t1 = ip[2].w.lo;                        //   each x its dst. brtable is
    e  = ip + 3 + (iz)(t0<t1 ? t0 : t1);    //   I32LOAD8UBRTABLE's way in,
    CHARGE(e->br.cost);                     //   t0 the index (h_mem.inc)
    if (ip[1].r.c) {
        MOVESLOTS(e->br.x, ip[1].r.b, ip[1].r.c);
    }
    JUMP(e);


// Calls and returns

L_CALL:                                     // r.d base; cell 2: Code *
    c = (Code *)ip[2].p;
    PUSHFRAME(ip + 3);
    ENTERCODE(ZEROSLOTS);                   // same instance: no reload

L_CALLZ0:                                   // callee zcount == 0
    c = (Code *)ip[2].p;
    PUSHFRAME(ip + 3);
    ENTERCODE((void)0);

L_CALLZ4:                                   // callee zcount <= 4
    c = (Code *)ip[2].p;
    PUSHFRAME(ip + 3);
    ENTERCODE(ZEROFOUR);

L_CALLX:                                    // ri.d base, ri.i function index
    f = inst->funcs[ip[1].ri.i];
    if (f->host) {
        e = ip + 2;
        goto hostcall;
    }
    ENTERWASM(ip + 2, ZEROANY);

L_CALLI:                                    // r.d base, r.a index slot;
    tab = inst->tables[ip[2].w.hi];         //   cell 2 w.lo type, w.hi table
    t0  = (u32)OA;
    if (t0 >= tab->size) TRAP(SWASHM_TRAP_UNDEFINED);
    f = (swashm_Func *)(uptr)tab->elems[(uz)t0];    // checked words
    if (!f) TRAP(SWASHM_TRAP_UNINITIALIZED);
    if (f->type != inst->types[ip[2].w.lo]) goto callisub;
  callijoin:                                // REFSUBENTRIES and CALLR join
    if (f->host) {
        e = ip + 3;
        goto hostcall;
    }
    ENTERWASM(ip + 3, ZEROANY);

L_RETP:                                     // results already in fp[0..R)
    RETURN;

#if REFPLACE == 0
REFASNNENTRY
#endif

L_RET1:                                     // r.a
    fp[0] = OA;
    RETURN;

L_RETN:                                     // r.a src, r.b n
    MOVESLOTS(0, ip[1].r.a, ip[1].r.b);
    RETURN;


// The exec stub, fuel and traps

L_ENTER:                                    // the stub: [ENTER r.d=0][EXIT]
    f = x->r.target;
    if (f->host) {
        e = ip + 2;
        goto hostcall;
    }
    ENTERWASM(ip + 2, ZEROSLOTS);

L_EXIT:
    RUNPIN(20);                          // M12 (interp.cpp)
    SYNC;
    x->fuel += fuel;
    O0RESTORE;                              // O0REG (interp.cpp)
    return SWASHM_OK;

L_FUEL:                                     // w.lo cost
    CHARGE(ip[1].w.lo);
    NEXT(2);

L_TRAP:                                     // w.lo trap code
    TRAP((i32)ip[1].w.lo);
