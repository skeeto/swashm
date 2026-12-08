// h_ctl.inc: control handlers: branches, calls, returns, fuel, traps
//
// Included by run() in interp.cpp. Handlers use run()'s registers, its
// scratch variables and its macros only, and follow §7.7. Owner: M2 core.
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
        CHARGE(ip[3].br.cost);
        MOVESLOTS(ip[1].r.d, ip[1].r.a, ip[1].r.b);
        JUMP(ip + 3);
    }
    CHARGE(ip[2].w.lo);
    NEXT(4);

L_BRTABLE:                                  // r.a index, r.b src, r.c n;
    t0 = (u32)OA;                           //   cell 2 w.lo k; k+1 branch
    t1 = ip[2].w.lo;                        //   cells, the default last,
    e  = ip + 3 + (iz)(t0<t1 ? t0 : t1);    //   each x its dst
    CHARGE(e->br.cost);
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
    if (f->type != inst->types[ip[2].w.lo]) TRAP(SWASHM_TRAP_SIGNATURE);
    if (f->host) {
        e = ip + 3;
        goto hostcall;
    }
    ENTERWASM(ip + 3, ZEROANY);

L_RETP:                                     // results already in fp[0..R)
    RETURN;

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
    SYNC;
    x->fuel += fuel;
    O0RESTORE;                              // O0REG (interp.cpp)
    return SWASHM_OK;

L_FUEL:                                     // w.lo cost
    CHARGE(ip[1].w.lo);
    NEXT(2);

L_TRAP:                                     // w.lo trap code
    TRAP((i32)ip[1].w.lo);
