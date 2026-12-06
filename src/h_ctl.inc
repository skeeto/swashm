// h_ctl.inc: control handlers: branches, calls, returns, fuel, traps
//
// Included by run() in interp.cpp. Handlers use run()'s registers, its
// scratch variables and its macros only, and follow §7.7. A label left
// at `goto unimplemented` traps with SWASHM_TRAP_INTERNAL. Owner: M2 core.
//
// ENTERWASM and RETURN are the shared entry and return paths (§7.3).
// ENTERWASM expects f, the callee, and expands its own indirect branch
// at each call kind; it reads the call base from cell 1's r.d.
//
// This is free and unencumbered software released into the public domain.

#define ENTERWASM(cont)                                                     \
    c = f->code;                                                            \
    if (x->stackend - fp - ip[1].r.d < c->frameslots) goto exhausted;       \
    if (rec == x->recend) goto exhausted;                                   \
    CHARGE(c->cost);                                                        \
    rec->ret = (cont);  rec->fp = fp;  rec->inst = inst;  rec++;            \
    fp += ip[1].r.d;                                                        \
    zeroslots(fp + c->zfrom, c->zcount);                                    \
    if (f->inst != inst) {                  /* switch: reload the pair */   \
        inst    = f->inst;                                                  \
        mem     = inst->mem0->base;                                         \
        memsize = inst->mem0->size;                                         \
    }                                                                       \
    ip = c->ir;                                                             \
    goto *ip->h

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
    goto *ip->h

L_BR: goto unimplemented;
L_BRZ: goto unimplemented;
L_BRNZ: goto unimplemented;
L_BRZ64: goto unimplemented;
L_BRNZ64: goto unimplemented;
L_BRM: goto unimplemented;
L_BRCM: goto unimplemented;
L_BRTABLE: goto unimplemented;
L_CALL: goto unimplemented;
L_CALLZ0: goto unimplemented;
L_CALLZ4: goto unimplemented;
L_CALLX: goto unimplemented;
L_CALLI: goto unimplemented;
L_RETP: goto unimplemented;
L_RET1: goto unimplemented;
L_RETN: goto unimplemented;

L_ENTER:                                    // the stub: [ENTER r.d=0][EXIT]
    f = x->r.target;
    if (f->host) { e = ip + 2; goto hostcall; }
    ENTERWASM(ip + 2);
L_EXIT:
    SYNC;
    x->fuel += fuel;
    return SWASHM_OK;
L_FUEL: goto unimplemented;
L_TRAP:
    TRAP((i32)ip[1].w.lo);
