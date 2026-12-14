// valid_exn.cpp: validation of exception handling (M10, §11.7)
//
// validexn: throw, throw_ref and try_table, after the opcode byte, under
// EXCEPTIONS (the WC_EXN rows of wasmops_exn.inc), in the reference
// interpreter's order: immediates (MALFORMED), then the tag and label
// indexes, then the clauses' and operands' types. It calls xtry and
// xthrow (xlat_exn.cpp) with the timing defs.cpp states. Owner: M10
// exnfront.
//
// try_table checks its clauses as valid.ml's check_catch, each in order
// against the context outside it: the tag ("unknown tag"), the label
// ("unknown label"), then the values the clause delivers, the tag's
// parameters and for the _ref kinds a (ref exn), against the label's
// types. Then its params, as a block's (vopen). Work (§5.5): one unit
// per clause, plus one per value it checks.
//
// This is free and unencumbered software released into the public domain.

// The tag type's parameters, after the tag index is checked.
static DefType *vtagtype(Xlat *x, u32 tag)
{
    return x->m->types + x->m->tagtypes[tag];
}

// Whether a clause of kind delivering tag's values (none for the
// catch_all kinds) may branch to label t: as many values as its types,
// each a subtype.
static b32 vclause(Xlat *x, u8 kind, u32 tag, Ctl *t)
{
    Vlabel   lb  = vlabel(x, t);
    ValType *ps  = 0;
    i32      np  = 0;
    b32      ref = kind==CL_CATCHREF || kind==CL_CATCHALLREF;
    if (kind==CL_CATCH || kind==CL_CATCHREF) {
        DefType *d = vtagtype(x, tag);
        ps = d->vals;
        np = d->nparams;
    }
    x->v->extra += 1 + np + ref;
    if (lb.n != np+ref) {
        return vmismatch(x);
    }
    for (i32 i = 0; i < np; i++) {
        if (!vsub(x, ps[i], lb.types[i])) {
            return vmismatch(x);
        }
    }
    if (ref && !vsub(x, (ValType)HT_EXN, lb.types[np])) {
        return vmismatch(x);                // (ref exn), not null
    }
    return 1;
}

// try_table: a block type, then vec(catch), decoded whole before any is
// checked, then each clause in order, then the params.
static void vtry(Xlat *x, Reader *r, i32 wop)
{
    Ctl c = {};
    c.op    = CTL_TRY;
    c.inits = x->v->inits.nundo;
    if (!vblocktype(x, r, &c)) {
        return;
    }
    u8 *at = r->beg;
    u32 n  = readu32(r);
    if (!x->err->status && n>(uz)vleft(x, r)) {
        failat(r, at, SWASHM_MALFORMED, "length out of bounds");
    }
    Reader clauses = *r;
    for (u32 i = 0; i<n && !x->err->status; i++) {
        u8 *kat  = r->beg;
        u32 kind = readbyte(r);
        if (!x->err->status && kind>CL_CATCHALLREF) {
            failat(r, kat, SWASHM_MALFORMED, "malformed catch clause");
        }
        if (kind < CL_CATCHALL) {
            readu32(r);                     // the tag
        }
        readu32(r);                         // the label
    }
    if (x->err->status) {
        return;
    }

    // The hook's clauses, when it may run: the frame will be live
    Ctl       *parent = vframe(x);
    TryClause *tc     = 0;
    if (n && !parent->unreachable && !parent->dead) {
        tc = makeback<TryClause>(x->scratch, n);
        if (!tc) {
            voom(x);
            return;
        }
    }
    for (u32 i = 0; i < n; i++) {
        u8  kind = readbyte(&clauses);
        u32 tag  = kind<CL_CATCHALL ? readu32(&clauses) : 0;
        u32 l    = readu32(&clauses);
        if (kind<CL_CATCHALL && tag>=(u32)x->m->ntags) {
            vunknown(x, UK_TAG, tag);
            return;
        }
        Ctl *t = vtarget(x, l);
        if (!t || !vclause(x, kind, tag, t)) {
            return;
        }
        if (tc) {
            tc[i].kind   = kind;
            tc[i].tag    = tag;
            tc[i].target = (i32)(t - x->ctl);
        }
    }

    if (vopen(x, c) && vhook(x, wop)) {
        xtry(x, vframe(x), tc, (i32)n);
    }
}

static void validexn(Xlat *x, Reader *r, i32 wop)
{
    if (wop == WOP_TRYTABLE) {
        vtry(x, r, wop);
        return;
    }

    u32 tag = 0;
    if (wop == WOP_THROW) {
        tag = readu32(r);
        if (x->err->status) {
            return;
        } else if (tag >= (u32)x->m->ntags) {
            vunknown(x, UK_TAG, tag);
            return;
        }
        DefType *d = vtagtype(x, tag);
        if (!vcheck(x, d->vals, d->nparams, 0)) {
            return;
        }
    } else {
        affirm(wop == WOP_THROWREF);
        ValType exn = VT_EXNREF;
        if (!vcheck(x, &exn, 1, 0)) {
            return;
        }
    }
    if (vhook(x, wop)) {
        xthrow(x, wop, tag);
    }
    vunreachable(x);
}
