// valid_gc.cpp: validation of GC instructions and constant forms (M11,
// §11.8)
//
// validgc: every 0xFB opcode and ref.eq, after the opcode, under GC (the
// WC_GC rows of wasmops_gc.inc), in the reference interpreter's order:
// immediates (MALFORMED: "malformed br_on_cast flags", a heap type's
// errors), then the type, field, label, data and element indexes, then
// the operand types, with valid.ml's messages ("non-structure type N",
// "non-array type N", "unknown field N", "field is immutable", "field
// is packed", "field is unpacked", "array is immutable", "array is
// packed", "array is unpacked", "array type is not defaultable", "field
// type is not defaultable", "array type is not numeric or vector",
// "array types do not match", "type mismatch on cast" and the general
// ones). It calls xgc, xcast and xbrcast (xlat_gc.cpp) with the timing
// defs.cpp states. consttype types the GC modules' constant expressions
// for module.cpp. Owner: M11 valid.
//
// A packed field (i8, i16) is an i32 on the stack. The data segment
// forms need the data count section, as memory.init does (MALFORMED,
// before the indexes; module.cpp's skimbody must agree). array.new_fixed
// takes at most SWASHM_MAXFIELDS operands: past that, LIMIT "too many
// array elements" when the frame's operands could all be there, as in
// constant expressions (§11.8, §14), else the type error: the frame
// holds that many, or it is unreachable and the entries it does hold
// type-check. Work (§5.5): as any instruction's, one unit per operand
// checked or pushed beyond two, so a struct.new or new_fixed of n values
// costs O(n), and a struct.new_default of n fields too.
//
// This is free and unencumbered software released into the public domain.

// The value a field of storage type st holds on the stack.
static ValType vunpack(ValType st)
{
    return st==ST_I8 || st==ST_I16 ? (ValType)VT_I32 : st;
}

static b32 vpacked(ValType st)
{
    return st==ST_I8 || st==ST_I16;
}

// Type index a as a struct or array type (kind), or 0 with "unknown
// type" or "non-structure type" / "non-array type" recorded.
static DefType *vgctype(Xlat *x, u32 a, u8 kind)
{
    if (a >= (u32)x->m->ntypes) {
        vunknown(x, UK_TYPE, a);
        return 0;
    }
    DefType *d = x->m->types + a;
    if (d->kind != kind) {
        vunknown(x, kind==DT_STRUCT ? UK_NONSTRUCT : UK_NONARRAY, a);
        return 0;
    }
    return d;
}

// The top of a reference type's hierarchy as (ref null top): the
// reference's top_of_heaptype, for ref.test's and ref.cast's operand.
static ValType vgctop(Xlat *x, ValType t)
{
    u32 top = HT_ANY;
    switch (t & 0xff) {
    case VT_CONCRETE:
        if (x->m->types[vtindex(t)].kind == DT_FUNC) {
            top = HT_FUNC;
        }
        break;
    case HT_FUNC: case HT_NOFUNC:     top = HT_FUNC;    break;
    case HT_EXTERN: case HT_NOEXTERN: top = HT_EXTERN;  break;
    case HT_EXN: case HT_NOEXN:       top = HT_EXN;     break;
    }
    return top | VT_NULLABLE;
}

// The reference's diff_reftype: rt1 less what a cast to rt2 takes away,
// its null when rt2 is nullable.
static ValType vgcdiff(ValType rt1, ValType rt2)
{
    return rt2&VT_NULLABLE ? rt1 & ~(u32)VT_NULLABLE : rt1;
}

// Check n operands, the unpacked types of fields f[0], f[stride], ...,
// deepest first, against the top of the stack.
static b32 vgcfields(Xlat *x, FieldType *f, i32 stride, i32 n)
{
    for (i32 i = 0; i < n; i++) {
        ValType t = vunpack(f[i*stride].type);
        if (!vcheck(x, &t, 1, n-1-i)) {
            return 0;
        }
    }
    return 1;
}

// After an instruction's n operands are checked: the frame bound, the
// hook, then pop them and push its result (none when push is 0).
static void vgcdone(Xlat *x, i32 wop, u32 a, u32 b, i32 n, ValType push)
{
    i32 npush = push ? 1 : 0;
    if (!vroom(x, n, &push, npush)) {
        return;
    }
    if (vhook(x, wop)) {
        xgc(x, wop, a, b);
    }
    if (x->err->status) {
        return;
    }
    vdrop(x, n);
    if (npush) {
        vpushout(x, push);
    }
}

// An instruction of operand types ts[0..n), deepest first.
static void vgcop(Xlat *x, i32 wop, u32 a, u32 b, ValType *ts, i32 n,
                  ValType push)
{
    if (vcheck(x, ts, n, 0)) {
        vgcdone(x, wop, a, b, n, push);
    }
}

// any.convert_extern, extern.convert_any: the reference peeks for the
// operand's nullability, which the result keeps; a missing operand is
// non-null, as its (ref bot).
static void vgcconvert(Xlat *x, i32 wop)
{
    b32 internalize = wop == WOP_ANYCONVERTEXTERN;
    x->v->moved++;
    ValType t = vtypeat(x, 0);
    if (t && !vrefish(t)) {
        vmismatch(x);
        return;
    }
    u32     null = t && t!=VBOTREF ? t & VT_NULLABLE : 0;
    ValType from = (internalize ? HT_EXTERN : HT_ANY) | null;
    ValType to   = (internalize ? HT_ANY : HT_EXTERN) | null;
    vgcop(x, wop, 0, 0, &from, 1, to);
}

// ref.test, ref.cast: the target's heap type is checked, the operand is
// any reference of its hierarchy.
static void vgccast(Xlat *x, i32 wop, ValType to)
{
    if (!vtypeok(x, to)) {
        return;
    }
    ValType top = vgctop(x, to);
    ValType res = wop==WOP_REFCAST || wop==WOP_REFCASTNULL ? to : VT_I32;
    if (!vcheck(x, &top, 1, 0) || !vroom(x, 1, &res, 1)) {
        return;
    }
    if (vhook(x, wop)) {
        xcast(x, wop, vtypeat(x, 0), to);
    }
    if (x->err->status) {
        return;
    }
    vdrop(x, 1);
    vpushout(x, res);
}

// br_on_cast, br_on_cast_fail l rt1 rt2: [ts rt1] -> [ts rt1'], the
// label's types ending in what the branch carries, rt2 for br_on_cast
// and rt1 minus rt2 for br_on_cast_fail; the fall-through has the other.
// The entries are retyped in place, as br_on_null's. The translation may
// take a scratch slot just above them (xbrcast), and in fewer cases with
// SWASHM_LOAD_DEBUG than without. So it counts in every frame, and here
// against SWASHM_MAXFRAME, taken or not, live or not, and neither the
// verdict nor a recursion's depth depends on that.
static void vgcbrcast(Xlat *x, i32 wop, u32 l, ValType from, ValType to)
{
    if (!vtypeok(x, from) || !vtypeok(x, to)) {
        return;
    }
    if (!vsub(x, to, from)) {
        vinvalid(x, "type mismatch on cast");
        return;
    }
    Ctl *t = vtarget(x, l);
    if (!t) {
        return;
    }
    b32     fail  = wop == WOP_BRONCASTFAIL;
    ValType diff  = vgcdiff(from, to);
    ValType carry = fail ? diff : to;
    ValType fall  = fail ? to : diff;
    Vlabel  lb    = vlabel(x, t);
    if (!lb.n || !vsub(x, carry, lb.types[lb.n-1])) {
        vmismatch(x);
        return;
    }
    if (!vcheck(x, &from, 1, 0) || !vcheck(x, lb.types, lb.n-1, 1)) {
        return;
    }
    if (x->top+1 > SWASHM_MAXFRAME) {
        vframelimit(x);
        return;
    }
    if (vhook(x, wop)) {
        xbrcast(x, wop, t, from, to);
    }
    if (!x->err->status) {
        vrelabel(x, lb.types, lb.n-1, fall);
    }
}

// The struct.* rows: type a, field b where there is one.
static void vgcstruct(Xlat *x, i32 wop, u32 a, u32 b)
{
    DefType *d = vgctype(x, a, DT_STRUCT);
    if (!d) {
        return;
    }
    ValType ref = vtref(a, 1);
    if (wop == WOP_STRUCTNEW) {
        if (vgcfields(x, d->fields, 1, d->nparams)) {
            vgcdone(x, wop, a, 0, d->nparams, vtref(a, 0));
        }
        return;
    } else if (wop == WOP_STRUCTNEWDEFAULT) {
        for (i32 i = 0; i < d->nparams; i++) {
            if (!vtdefaultable(vunpack(d->fields[i].type))) {
                vinvalid(x, "field type is not defaultable");
                return;
            }
        }
        x->v->extra += d->nparams;
        vgcdone(x, wop, a, 0, 0, vtref(a, 0));
        return;
    }

    if (b >= (u32)d->nparams) {
        vunknown(x, UK_FIELD, b);
        return;
    }
    FieldType *f = d->fields + b;
    ValType    t = vunpack(f->type);
    if (wop == WOP_STRUCTSET) {
        if (!f->mut) {
            vinvalid(x, "field is immutable");
            return;
        }
        ValType ts[] = {ref, t};
        vgcop(x, wop, a, b, ts, 2, 0);
        return;
    }
    if (wop==WOP_STRUCTGET && vpacked(f->type)) {
        vinvalid(x, "field is packed");
        return;
    } else if (wop!=WOP_STRUCTGET && !vpacked(f->type)) {
        vinvalid(x, "field is unpacked");
        return;
    }
    vgcop(x, wop, a, b, &ref, 1, t);
}

// Data segment b, whose array must hold numbers or vectors.
static b32 vgcdata(Xlat *x, u32 b, ValType t)
{
    if (b >= (u32)x->m->ndatas) {
        return vunknown(x, UK_DATA, b);
    }
    return !vtisref(t) || vinvalid(x, "array type is not numeric or vector");
}

// Element segment b, whose type must fit the array's elements: "type
// mismatch".
static b32 vgcelem(Xlat *x, u32 b, ValType t)
{
    if (b >= (u32)x->m->nelems) {
        return vunknown(x, UK_ELEM, b);
    }
    return vtsub(x->m, x->m->elems[b].type, t) || vmismatch(x);
}

// The array.* rows but array.len: type a, then b a count, a segment or
// array.copy's source type.
static void vgcarray(Xlat *x, i32 wop, u32 a, u32 b)
{
    if ((wop==WOP_ARRAYNEWDATA || wop==WOP_ARRAYINITDATA) && !vneeddata(x)) {
        return;                         // a decoding error, so first
    }
    DefType *d = vgctype(x, a, DT_ARRAY);
    if (!d) {
        return;
    }
    FieldType *f   = d->fields;
    ValType    t   = vunpack(f->type);
    ValType    ref = vtref(a, 1);
    ValType    res = vtref(a, 0);
    switch (wop) {
    case WOP_ARRAYNEW: {
        ValType ts[] = {t, VT_I32};
        vgcop(x, wop, a, 0, ts, 2, res);
        return;
    }
    case WOP_ARRAYNEWDEFAULT: {
        if (!vtdefaultable(t)) {
            vinvalid(x, "array type is not defaultable");
            return;
        }
        ValType n = VT_I32;
        vgcop(x, wop, a, 0, &n, 1, res);
        return;
    }
    case WOP_ARRAYNEWFIXED:
        if (b > SWASHM_MAXFIELDS) {
            // Never a loop over b: only the entries the frame holds
            i32 avail = vavail(x);
            if ((u32)avail<b && !vframe(x)->unreachable) {
                vmismatch(x);           // the deepest operand is missing
            } else if ((u32)avail>=b || vgcfields(x, f, 0, avail)) {
                failat(x->err, x->at, SWASHM_LIMIT,
                       "too many array elements");
            }
            return;
        }
        if (vgcfields(x, f, 0, (i32)b)) {
            vgcdone(x, wop, a, b, (i32)b, res);
        }
        return;
    case WOP_ARRAYNEWDATA: {
        if (!vgcdata(x, b, t)) {
            return;
        }
        ValType ts[] = {VT_I32, VT_I32};
        vgcop(x, wop, a, b, ts, 2, res);
        return;
    }
    case WOP_ARRAYNEWELEM: {
        if (!vgcelem(x, b, t)) {
            return;
        }
        ValType ts[] = {VT_I32, VT_I32};
        vgcop(x, wop, a, b, ts, 2, res);
        return;
    }
    case WOP_ARRAYGET:
    case WOP_ARRAYGETS:
    case WOP_ARRAYGETU: {
        if (wop==WOP_ARRAYGET && vpacked(f->type)) {
            vinvalid(x, "array is packed");
            return;
        } else if (wop!=WOP_ARRAYGET && !vpacked(f->type)) {
            vinvalid(x, "array is unpacked");
            return;
        }
        ValType ts[] = {ref, VT_I32};
        vgcop(x, wop, a, 0, ts, 2, t);
        return;
    }
    }

    // The rest write the array, array.copy's source type checked first
    DefType *s = wop==WOP_ARRAYCOPY ? vgctype(x, b, DT_ARRAY) : d;
    if (!s) {
        return;
    } else if (!f->mut) {
        vinvalid(x, "array is immutable");
        return;
    }
    switch (wop) {
    case WOP_ARRAYSET: {
        ValType ts[] = {ref, VT_I32, t};
        vgcop(x, wop, a, 0, ts, 3, 0);
        return;
    }
    case WOP_ARRAYFILL: {
        ValType ts[] = {ref, VT_I32, t, VT_I32};
        vgcop(x, wop, a, 0, ts, 4, 0);
        return;
    }
    case WOP_ARRAYCOPY: {
        if (!vtsub(x->m, s->fields->type, f->type)) {
            vinvalid(x, "array types do not match");
            return;
        }
        ValType ts[] = {ref, VT_I32, vtref(b, 1), VT_I32, VT_I32};
        vgcop(x, wop, a, b, ts, 5, 0);
        return;
    }
    case WOP_ARRAYINITDATA:
    case WOP_ARRAYINITELEM: {
        b32 ok = wop==WOP_ARRAYINITDATA ? vgcdata(x, b, t)
                                         : vgcelem(x, b, t);
        if (!ok) {
            return;
        }
        ValType ts[] = {ref, VT_I32, VT_I32, VT_I32};
        vgcop(x, wop, a, b, ts, 4, 0);
        return;
    }
    }
    affirm(0);
}

static void validgc(Xlat *x, Reader *r, i32 wop)
{
    u32     features = x->m->features;
    u32     a        = 0;
    u32     b        = 0;
    ValType from     = 0;
    ValType to       = 0;
    switch (wasmops[wop].imm) {
    case IMM_NONE:
        break;
    case IMM_TYPE:
        a = readu32(r);
        break;
    case IMM_FIELD:
    case IMM_TYPENUM:
    case IMM_TYPEDATA:
    case IMM_TYPEELEM:
    case IMM_TYPETYPE:
        a = readu32(r);
        b = readu32(r);
        break;
    case IMM_HEAPTYPE:
        to = readheaptype(r, features);
        if (wop==WOP_REFTEST || wop==WOP_REFCAST) {
            to &= ~(u32)VT_NULLABLE;
        }
        break;
    case IMM_BRCAST: {
        u8 flags = readbyte(r);
        if (!x->err->status && (flags & 0xfc)) {
            // At the opcode's start plus 2, as the reference
            failat(r, r->base + x->at + 2, SWASHM_MALFORMED,
                   "malformed br_on_cast flags");
            return;
        }
        a    = readu32(r);              // the label
        from = readheaptype(r, features);
        to   = readheaptype(r, features);
        from = flags&1 ? from : from & ~(u32)VT_NULLABLE;
        to   = flags&2 ? to   : to   & ~(u32)VT_NULLABLE;
        break;
    }
    default:
        affirm(0);
    }
    if (x->err->status) {
        return;
    }

    switch (wop) {
    case WOP_STRUCTNEW:
    case WOP_STRUCTNEWDEFAULT:
    case WOP_STRUCTGET:
    case WOP_STRUCTGETS:
    case WOP_STRUCTGETU:
    case WOP_STRUCTSET:
        vgcstruct(x, wop, a, b);
        return;
    case WOP_ARRAYNEW:
    case WOP_ARRAYNEWDEFAULT:
    case WOP_ARRAYNEWFIXED:
    case WOP_ARRAYNEWDATA:
    case WOP_ARRAYNEWELEM:
    case WOP_ARRAYGET:
    case WOP_ARRAYGETS:
    case WOP_ARRAYGETU:
    case WOP_ARRAYSET:
    case WOP_ARRAYFILL:
    case WOP_ARRAYCOPY:
    case WOP_ARRAYINITDATA:
    case WOP_ARRAYINITELEM:
        vgcarray(x, wop, a, b);
        return;
    case WOP_ARRAYLEN: {
        ValType t = HT_ARRAY | VT_NULLABLE;
        vgcop(x, wop, 0, 0, &t, 1, VT_I32);
        return;
    }
    case WOP_REFEQ: {
        ValType ts[] = {HT_EQ | VT_NULLABLE, HT_EQ | VT_NULLABLE};
        vgcop(x, wop, 0, 0, ts, 2, VT_I32);
        return;
    }
    case WOP_REFI31: {
        ValType t = VT_I32;
        vgcop(x, wop, 0, 0, &t, 1, HT_I31);
        return;
    }
    case WOP_I31GETS:
    case WOP_I31GETU: {
        ValType t = HT_I31 | VT_NULLABLE;
        vgcop(x, wop, 0, 0, &t, 1, VT_I32);
        return;
    }
    case WOP_ANYCONVERTEXTERN:
    case WOP_EXTERNCONVERTANY:
        vgcconvert(x, wop);
        return;
    case WOP_REFTEST:
    case WOP_REFTESTNULL:
    case WOP_REFCAST:
    case WOP_REFCASTNULL:
        vgccast(x, wop, to);
        return;
    case WOP_BRONCAST:
    case WOP_BRONCASTFAIL:
        vgcbrcast(x, wop, a, from, to);
        return;
    }
    affirm(0);
}


// Constant expressions (§11.8)

// The message naming index i of kind k (vunknowns).
static char const *vgcmsg(i32 k, u64 i)
{
    return vunknowns[k][i<10 ? i+1 : 0];
}

// Pop n values of the types f[0], f[stride], ... unpacked, deepest
// first, from a constant expression's stack; 0 on a mismatch.
static b32 vgcpop(swashm_Module *m, ValType *stack, i32 *top, FieldType *f,
                  i32 stride, i64 n)
{
    if (n > *top) {
        return 0;
    }
    i32 base = *top - (i32)n;
    for (i32 i = 0; i < n; i++) {
        if (!vtsub(m, stack[base+i], vunpack(f[i*stride].type))) {
            return 0;
        }
    }
    *top = base;
    return 1;
}

static char const *consttype(swashm_Module *m, i32 row, u64 x, u64 y,
                             ValType *stack, i32 *n, i32 cap)
{
    char const *mismatch = "type mismatch";
    ValType     push     = 0;
    ValType     binop    = 0;
    DefType    *d        = 0;
    switch (row) {
    case WOP_I32CONST:  push = VT_I32;   break;
    case WOP_I64CONST:  push = VT_I64;   break;
    case WOP_F32CONST:  push = VT_F32;   break;
    case WOP_F64CONST:  push = VT_F64;   break;
    case WOP_V128CONST: push = VT_V128;  break;
    case WOP_REFNULL:
        push = (ValType)x;
        if ((push & 0xff)==VT_CONCRETE && vtindex(push)>=m->ntypes) {
            return vgcmsg(UK_TYPE, (u64)vtindex(push));
        }
        break;
    case WOP_REFFUNC:
        if (x >= (u64)m->nfuncs) {
            return vgcmsg(UK_FUNC, x);
        }
        push = vtref(m->functypes[x], 0);
        break;
    case WOP_GLOBALGET:
        if (x >= (u64)m->nglobals) {
            return vgcmsg(UK_GLOBAL, x);
        }
        push = m->globals[x].type;
        break;
    case WOP_I32ADD: case WOP_I32SUB: case WOP_I32MUL:
        binop = VT_I32;
        break;
    case WOP_I64ADD: case WOP_I64SUB: case WOP_I64MUL:
        binop = VT_I64;
        break;

    case WOP_STRUCTNEW:
    case WOP_STRUCTNEWDEFAULT:
    case WOP_ARRAYNEW:
    case WOP_ARRAYNEWDEFAULT:
    case WOP_ARRAYNEWFIXED: {
        b32 isstruct = row==WOP_STRUCTNEW || row==WOP_STRUCTNEWDEFAULT;
        if (x >= (u64)m->ntypes) {
            return vgcmsg(UK_TYPE, x);
        }
        d = m->types + x;
        if (d->kind != (isstruct ? DT_STRUCT : DT_ARRAY)) {
            return vgcmsg(isstruct ? UK_NONSTRUCT : UK_NONARRAY, x);
        }
        push = vtref((u32)x, 0);
        break;
    }
    case WOP_REFI31:
        push = HT_I31;
        break;
    case WOP_ANYCONVERTEXTERN:
    case WOP_EXTERNCONVERTANY: {
        b32     internalize = row == WOP_ANYCONVERTEXTERN;
        ValType t           = *n ? stack[*n-1] : VT_BOT;
        if (!vtisref(t)) {
            return mismatch;
        }
        u32 null = t & VT_NULLABLE;
        if (!vtsub(m, t, (internalize ? HT_EXTERN : HT_ANY) | null)) {
            return mismatch;
        }
        stack[*n-1] = (internalize ? HT_ANY : HT_EXTERN) | null;
        return 0;
    }
    default:
        return "constant expression required";
    }

    // Operands
    if (binop) {
        if (*n<2 || stack[*n-1]!=binop || stack[*n-2]!=binop) {
            return mismatch;
        }
        *n -= 1;
        return 0;
    }
    FieldType num = {VT_I32, 0, GK_I32, 0};
    switch (row) {
    case WOP_STRUCTNEW:
        if (!vgcpop(m, stack, n, d->fields, 1, d->nparams)) {
            return mismatch;
        }
        break;
    case WOP_STRUCTNEWDEFAULT:
        for (i32 i = 0; i < d->nparams; i++) {
            if (!vtdefaultable(vunpack(d->fields[i].type))) {
                return "field type is not defaultable";
            }
        }
        break;
    case WOP_ARRAYNEW:
        if (*n<1 || stack[*n-1]!=VT_I32) {
            return mismatch;
        }
        *n -= 1;                        // the length
        if (!vgcpop(m, stack, n, d->fields, 0, 1)) {
            *n += 1;
            return mismatch;
        }
        break;
    case WOP_ARRAYNEWDEFAULT:
        if (!vtdefaultable(vunpack(d->fields->type))) {
            return "array type is not defaultable";
        } else if (!vgcpop(m, stack, n, &num, 0, 1)) {
            return mismatch;
        }
        break;
    case WOP_ARRAYNEWFIXED:
        if (!vgcpop(m, stack, n, d->fields, 0, (i64)y)) {
            return mismatch;
        }
        break;
    case WOP_REFI31:
        if (!vgcpop(m, stack, n, &num, 0, 1)) {
            return mismatch;
        }
        break;
    }
    affirm(*n < cap);
    stack[(*n)++] = push;
    return 0;
}
