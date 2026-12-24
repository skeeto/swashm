// h_ref.inc: table, reference, global, select and copy handlers
//
// Included by run() in interp.cpp. Handlers use run()'s registers, its
// scratch variables and its macros only, and follow §7.7. Owner: M2
// memref, whose helpers for the bulk ops go in bulk.cpp.
//
// Tables hold only checked words (§4.7), so CALLI follows them unchecked
// in tables the verifier knows are funcref tables (XK_FTABLE). To keep
// it so: TABLESET, TABLEFILL and TABLEGROW check words with funcword when
// the table's element type is in the func family (badref); TABLECOPY and
// TABLEINIT compare the element type families (func, extern, exn, any)
// of their two sides and trap SWASHM_TRAP_INTERNAL on a mismatch, which
// only a translator bug can cause. A table's family is in its flags
// (tabfam, M11), where a concrete struct or array type's is any's, and
// a segment's comes from its module's type (segfam). TABLEGROW checks
// the limits, charges, then calls tablegrow, as MEMGROW does. Handlers
// read t->elems and t->size on each access, since growth moves them
// (§3.6). Bulk ops check bounds, charge, then write, as in h_mem.inc.
//
// M7 (§11.4) adds the entries to the out-of-line M ops and their shared
// block memx before COPY (but in AArch64 GCC builds, h_mem.inc), and the
// 64 forms and CALLI64 after MOVE (owner: M7 memh). Most of M9's
// entries (h_ctl.inc) expand here, where REFPLACE says (owner: M9 refx).
//
// Globals are fixed cells: val[0], and val[1] for a v128, whose two slots
// and two words hold the same 16-byte little-endian image. ref.null is
// CONST64 0 (or the translator's pending constant) and ref.is_null is
// I64EQZ, so neither has a handler here.
//
// This is free and unencumbered software released into the public domain.

// COPYCOPY, linked only (§6.13): a COPY, then the COPY after it, which
// may read the slot just written, so its source is read after that write
// (I11). Where run() expands it is a layout choice, as REFPLACE's are
// (h_ctl.inc): before TABLESET, but under AArch64 GCC after h_gc.inc
// (interp.cpp), since before TABLESET Go programs ran at 1.02x on the M4.
// With it at the end x86-64 GCC's heapsort ran at 1.06x on the i9.
#if defined(__aarch64__) && !defined(__clang__)
#  define COPYPLACE 1
#else
#  define COPYPLACE 0
#endif
#define COPYCOPYENTRY                                                       \
L_COPYCOPY:                                                                 \
    OD = OA;                                                                \
    ip += 2;                                                                \
    CHAOS;                                                                  \
    OD = OA;                                                                \
    NEXT(2);

L_TABLEGET:                                 // ri.d value, ri.a i; ri.i table
    tab = inst->tables[ip[1].ri.i];
    t0  = (u32)OA;
    if (t0 >= tab->size) TRAP(SWASHM_TRAP_TABLE);
    OD = tab->elems[(uptr)t0];
    NEXT(2);
#if COPYPLACE == 0
COPYCOPYENTRY
#endif
L_TABLESET:                                 // ri.d value, ri.a i; ri.i table
    tab = inst->tables[ip[1].ri.i];
    t0  = (u32)OA;
    if (t0 >= tab->size) TRAP(SWASHM_TRAP_TABLE);
    if (badref(inst->store, tab, OD)) TRAP(SWASHM_TRAP_INTERNAL);
    tab->elems[(uptr)t0] = OD;
    NEXT(2);

#if REFPLACE == 0                           // M9 (h_ctl.inc)
REFSUBENTRIES
#endif

L_TABLESIZE:                                // ri.d size; ri.i table
    OD = (u32)inst->tables[ip[1].ri.i]->size;
    NEXT(2);
L_TABLEGROW:                                // r.d old size or -1, r.a init,
    tab = inst->tables[ip[2].w.lo];         //   r.b n; w.lo table
    if (badref(inst->store, tab, OA)) TRAP(SWASHM_TRAP_INTERNAL);
    t0 = (u32)OB;
    t1 = tab->size;
    if (t1+t0 > 0xffffffff || t1+t0 > inst->store->conf.tableelems ||
        t0 > tab->max - t1) {
        OD = 0xffffffff;                    // refused: no charge
        NEXT(3);
    }
    CHARGE((i64)(t0 / 4));
    if (t0) {
        t1 = (u64)tablegrow(inst->store, tab, t0, OA);
    }
    OD = (u32)t1;                           // -1 becomes 0xffffffff
    NEXT(3);
#if REFPLACE == 0
REFCALLENTRIES
#endif

L_TABLEFILL:                                // r.a i, r.b value, r.c n;
    tab = inst->tables[ip[2].w.lo];         //   w.lo table
    t0  = (u32)OA;
    t1  = (u32)OC;
    if (t0 + t1 > tab->size) TRAP(SWASHM_TRAP_TABLE);
    if (badref(inst->store, tab, OB)) TRAP(SWASHM_TRAP_INTERNAL);
    CHARGE((i64)(t1 / 4));
    tablefill(tab, t0, OB, t1);
    NEXT(3);

L_TABLECOPY:                                // r.a d, r.b s, r.c n;
    tab = inst->tables[ip[2].w.lo];         //   w.lo dst, w.hi src
    if (tabfam(tab) != tabfam(inst->tables[ip[2].w.hi])) {
        TRAP(SWASHM_TRAP_INTERNAL);
    }
    t0 = (u32)OA;
    t1 = (u32)OC;
    if (t0+t1 > tab->size ||
        (u64)(u32)OB + t1 > inst->tables[ip[2].w.hi]->size) {
        TRAP(SWASHM_TRAP_TABLE);
    }
    CHARGE((i64)(t1 / 4));
    tablecopy(tab, t0, inst->tables[ip[2].w.hi], (u32)OB, t1);
    NEXT(3);
L_TABLEINIT:                                // r.a d, r.b s, r.c n;
    RUNPIN(36);                          // M12 (interp.cpp)
    tab = inst->tables[ip[2].w.hi];         //   w.lo elem, w.hi table
    if (tabfam(tab) != segfam(inst, inst->module->elems+ip[2].w.lo)) {
        TRAP(SWASHM_TRAP_INTERNAL);
    }
    t0 = (u32)OB;
    t1 = (u32)OC;
    if (t0+t1 > elemlen(inst, ip[2].w.lo) || (u64)(u32)OA + t1 > tab->size) {
        TRAP(SWASHM_TRAP_TABLE);
    }
    CHARGE((i64)(t1 / 4));
    if (!tableinitseg(inst, tab, (u32)OA, inst->module->elems+ip[2].w.lo,
                      t0, t1)) {
        TRAP(SWASHM_TRAP_INTERNAL);
    }
    NEXT(3);
#if REFPLACE == 1                           // M9 (h_ctl.inc)
REFSUBENTRIES
REFCALLENTRIES
REFBRENTRIES
REFASNNENTRY
#endif

L_ELEMDROP:                                 // ri.i elem
    segdrop(inst->elemdropped, (u32)ip[1].ri.i);   // M11: the drop bit
    NEXT(2);                                // also unroots an eager span
L_REFFUNC:                                  // ri.d; ri.i function
    OD = (u64)(uptr)inst->funcs[ip[1].ri.i];
    NEXT(2);

L_GLOBALGET:                                // ri.d; ri.i global
    OD = inst->globals[ip[1].ri.i]->val[0];
    NEXT(2);
L_GLOBALSET:                                // ri.d value; ri.i global
    inst->globals[ip[1].ri.i]->val[0] = OD;
    NEXT(2);
L_GLOBALGETV:
    fp[ip[1].ri.d]   = inst->globals[ip[1].ri.i]->val[0];
    fp[ip[1].ri.d+1] = inst->globals[ip[1].ri.i]->val[1];
    NEXT(2);
L_GLOBALSETV:
    inst->globals[ip[1].ri.i]->val[0] = fp[ip[1].ri.d];
    inst->globals[ip[1].ri.i]->val[1] = fp[ip[1].ri.d+1];
    NEXT(2);

L_SELECT:                                   // r.c != 0 ? r.a : r.b
    if ((u32)OC) { PUT(OA); PUTNEXT(2); }   // a branch, not a csel: the
    PUT(OB);                                // condition predicts well
    PUTNEXT(2);
L_SELECT_AC:                                // the condition from acc
    if ((u32)AC) { PUT(OA); PUTNEXT(2); }
    PUT(OB);
    PUTNEXT(2);
L_SELECTV:                                  // both halves read, then written
    if ((u32)OC) {
        t0 = OA;
        t1 = fp[ip[1].r.a+1];
        OD = t0;
        fp[ip[1].r.d+1] = t1;
        NEXT(2);
    }
    t0 = OB;
    t1 = fp[ip[1].r.b+1];
    OD = t0;
    fp[ip[1].r.d+1] = t1;
    NEXT(2);

L_CONST32:                                  // ri.i, zero-extended
    OD = (u32)ip[1].ri.i;
    NEXT(2);
L_CONST64:                                  // cell 2: k
    OD = ip[2].k;
    NEXT(3);
#if REFPLACE == 0
REFBRENTRIES
#endif

L_CONSTV:                                   // cells 2-3: the LE image
    SPANCHECK(ip[1].r.d, 2);                // whole: the next op loads it so
    __builtin_memcpy(fp + ip[1].r.d, ip + 2, 16);
    NEXT(4);

// The M entries and memx (h_mem.inc's MEMXENTRIES) sit here, between
// CONSTV and COPY, in every build but GCC's: AArch64 GCC's are in
// h_mem.inc, x86-64 GCC's after h_fused.inc (interp.cpp).
#if MEMXLATE == 1
MEMXENTRIES
#endif

L_COPY:
    OD = OA;
    NEXT(2);

L_MOVE:                                     // r.b slots from r.a to r.d
    xmov(fp + ip[1].r.d, fp + ip[1].r.a, ip[1].r.b*(iz)sizeof(u64));
    NEXT(2);


// The 64 forms (M7, §11.4): tables with i64 indexes, whose index, d and
// n are u64. Each joins memx (above), which runs it out of line in
// interp.cpp's memxop: the 2.0 form's checks in its order after the
// high bits, so the 2.0 handlers above keep their code and their one
// entry each.

L_TABLEGET64:       t0 = IR_TABLEGET64;         goto memx;
L_TABLESET64:       t0 = IR_TABLESET64;         goto memx;
L_TABLEGROW64:      t0 = IR_TABLEGROW64;        goto memx;
L_TABLEFILL64:      t0 = IR_TABLEFILL64;        goto memx;
L_TABLECOPY64:      t0 = IR_TABLECOPY64;        goto memx;
L_TABLEINIT64:      t0 = IR_TABLEINIT64;        goto memx;

// call_indirect on an i64 table: CALLI (h_ctl.inc) for an index below
// 2^32, and "undefined element" for any other. callhostfn keeps its
// index slot above nested calls, and resumecheck reads it, as for CALLI.
L_CALLI64:                                  // r.d base, r.a index slot;
    if (OA > 0xffffffff) TRAP(SWASHM_TRAP_UNDEFINED);  // cell 2 as CALLI's
    goto L_CALLI;

#undef REFPLACE
#undef REFCALLRTYPED
#undef REFSUBENTRIES
#undef REFCALLENTRIES
#undef REFBRENTRIES
#undef REFASNNENTRY
