// smith_gc.cpp: smith's GC (M11, §11.8)
//
// Included by smith.cpp after smith_exn.cpp. With SMITH_GC in
// Module.features (the lead byte's bit 7: smith.cpp's genmodule, with
// SMITH_LEADBITS 8 and SMITH_M11 = SMITH_GC), a module may use 3.0's
// garbage collection:
//   - struct and array types, 1 to MAXGC of them, in one explicit rec
//     group after every function type (gengctypes): fields of every
//     storage type, packed i8 and i16, v128 with SIMD, the abstract
//     references and (ref null $g) of any type in the group, itself
//     included, funcref and externref, mutable or not; declared
//     subtypes extending an open struct type's fields or repeating an
//     open array type's element, sub and sub final;
//   - the abstract types anyref, eqref, i31ref, structref and arrayref
//     wherever a type goes (valtype: params, results, locals, globals,
//     block types, tables, segments), and (ref null $g) in locals and
//     fields: function types never name a GC type, since they come
//     first in the type section and may only refer back, so no block
//     type or signature does either, and the harness meets only
//     abstract GC types (but with RECFUNCS: smith_rec.cpp, which also
//     puts exnrefs in fields);
//   - globals of the abstract types initialized by constant expressions
//     that allocate (struct.new_default, array.new_default, ref.i31),
//     and tables and element segments of them, whose items allocate too
//     (eagerly, at instantiation);
//   - M12: stores into old objects, the write barrier's subject: an
//     object read from a GC global or a GC table's element at a
//     constant index (which instantiation or an earlier call filled, so
//     likely promoted since), tested for a concrete type, then within
//     an if, cast and written by struct.set, array.set, array.fill or
//     array.copy, mostly in a reference field and mostly with a fresh
//     allocation (genold); and a fresh allocation stored into a GC
//     global or a GC table's element (gencontainer);
//   - every 0xFB instruction and ref.eq: allocation of every form
//     (struct.new, struct.new_default, array.new, array.new_default,
//     array.new_fixed, array.new_data, array.new_elem), wherever an
//     expression of a type it fits is asked for, so loops allocate and
//     collections happen; field and element reads and writes, the bulk
//     array operations (fill, copy, init_data, init_elem), array.len;
//     ref.test and ref.cast against every heap type, which pass or
//     fail (a failing cast traps); br_on_cast and br_on_cast_fail, each
//     to a block of its own around it, br_on_cast's target abstract or
//     concrete; now and then an access's object a typed select, with a
//     local operand after it, so that it reaches the access in acc
//     (genobjacc); ref.i31, i31.get_s and
//     i31.get_u; any.convert_extern and extern.convert_any;
//   - a reader (genfold): one more defined function, its own last,
//     "f<n>", of type [anyref] -> [i64], which folds a value into an
//     i64: -1 for null, an i31's value, a struct's or array's type and
//     fields (an array's length and first element), -2 for anything
//     else (an internalized host reference). Of a reference it takes
//     whether it is null, and throws an exnref, to catch it at once: one
//     whose exception was freed traps. fuzz_gc compares results through
//     it, since object words differ between heaps that collected at
//     other times.
// smith tracks types as smith_core does, exactly for what it asks for:
// an allocation or cast yields a subtype of the type asked for, which
// validation allows. A concrete GC type, T_GCREF + g, is never a block
// type (genexpr leaves out its structured forms), and is encoded
// through gcbase, the group's first type index, set as the type section
// is written.
//
// Fuel (§11.8): every GC instruction costs 1, br_on_cast and
// br_on_cast_fail end a region as br_if does (smith.cpp's endsregion);
// allocations and the bulk array operations also pay bytes / 32, and
// collections their work / 8, which the twin does not model: its count
// is at most the fuel used (fuzz_gc's oracle), and the reader's code
// has no regions at all.
//
// A GC module imports nothing from the peer (genmodule drops
// SMITH_PEER), whose module loads without SWASHM_F_GC: a store takes
// modules of one kind. Without SMITH_GC nothing here consumes input or
// emits anything, so every older module is unchanged byte for byte
// (corpusdigest checks the corpus digest). M12's stores change GC
// modules (gengc's choices), so fuzz/corpus.digest was re-recorded
// then. Owner: M11 tests; the old-object stores, M12 tests.
//
// This is free and unencumbered software released into the public domain.

// The value type of a storage type: packed fields read as i32
static u8 unpacked(u8 t)
{
    return t==T_I8 || t==T_I16 ? (u8)T_I32 : t;
}

static b32 ispacked(u8 t)
{
    return t==T_I8 || t==T_I16;
}

// Encode a GC heap type: an abstract one's code, or a type index
static void putgcheap(Buf *b, u8 t)
{
    if (isgcconcrete(t)) {
        putsleb(b, gcbase + gcidx(t));
    } else {
        putbyte(b, t);
    }
}

// Whether GC type a is b or declares b as an ancestor
static b32 gcsub(Module *m, i32 a, i32 b)
{
    for (i32 n = 0; a>=0 && n<=MAXGC; n++) {
        if (a == b) {
            return 1;
        }
        a = m->gctypes[a].super - 1;
    }
    return 0;
}

// Whether a value of heap type a (a GC code, T_I31REF for i31) is one
// of heap type b, whatever their nullability
static b32 heapsub(Module *m, u8 a, u8 b)
{
    a = nullableof(a);
    b = nullableof(b);
    if (a == b || b == T_ANYREF) {
        return 1;
    } else if (b == T_EQREF) {
        return a != T_ANYREF;
    } else if (b==T_STRUCTREF || b==T_ARRAYREF) {
        b32 array = b == T_ARRAYREF;
        return a==b || (isgcconcrete(a) && m->gctypes[gcidx(a)].array==array);
    } else if (isgcconcrete(a) && isgcconcrete(b)) {
        return gcsub(m, gcidx(a), gcidx(b));
    }
    return 0;
}

// Whether a field's storage type t is one an expression of type want
// may read
static b32 fieldfits(Module *m, u8 t, u8 want)
{
    if (isgc(t) && isgc(want)) {
        return !nonnull(want) && heapsub(m, t, want);
    }
    return unpacked(t) == want;
}

// An abstract GC type, nullable
static u8 gcabstract(Src *s)
{
    static u8 types[] = {
        T_ANYREF, T_ANYREF, T_EQREF, T_I31REF, T_STRUCTREF, T_ARRAYREF,
    };
    return types[choose(s, countof(types))];
}

// valtype's GC choice: an abstract GC type
static u8 gcvaltype(Module *, Src *s)
{
    return gcabstract(s);
}

// A local's type: now and then a concrete GC type instead of t
static u8 gclocaltype(Module *m, Src *s, u8 t)
{
    if ((m->features & SMITH_GC) && m->ngc && chance(s, 15)) {
        return (u8)(T_GCREF + choose(s, m->ngc));
    }
    return t;
}

// A field's storage type
static u8 gcfieldtype(Module *m, Src *s)
{
    static u8 types[] = {
        T_I32, T_I64, T_F32, T_F64, T_I8, T_I16, T_I32, T_I8,
        T_ANYREF, T_EQREF, T_I31REF, T_STRUCTREF, T_ARRAYREF,
        T_FUNCREF, T_EXTERNREF, T_V128,
    };
    if (m->nrec && chance(s, 20)) {     // RECFUNCS: genrecfuncs' to come
        return (u8)(T_REFNULL | (m->recbase + choose(s, m->nrec)));
    }
    if (m->nrec && (m->features & SMITH_EXCEPTIONS) && choose(s, 5)==1) {
        return T_EXNREF;
    }
    if (chance(s, 25)) {
        return (u8)(T_GCREF + choose(s, m->ngc));
    }
    return types[choose(s, countof(types) - !m->simd)];
}

// The GC types, after the function types (see the header).
static void gengctypes(Module *m, Src *s)
{
    m->ngc = 1 + choose(s, MAXGC);
    for (i32 i = 0; i < m->ngc; i++) {
        GcType *t = m->gctypes + i;
        i32 super = -1;
        if (i && chance(s, 40)) {
            i32 j = choose(s, i);
            super = m->gctypes[j].open ? j : -1;
        }
        t->open = chance(s, 50);
        if (super >= 0) {
            *t       = m->gctypes[super];
            t->super = super + 1;
            t->open  = chance(s, 50);
            if (!t->array) {
                i32 more = choose(s, MAXGCFIELDS - t->nf + 1);
                for (i32 k = 0; k < more; k++) {
                    t->f[t->nf]   = gcfieldtype(m, s);
                    t->mut[t->nf] = chance(s, 60);
                    t->nf++;
                }
            }
            continue;
        }
        t->array = chance(s, 40);
        if ((m->features & SMITH_SHAPES) && i==m->ngc-1 && burntype(m)<0) {
            t->array  = 1;          // smith_shape.cpp's genshapeentry
            t->nf     = 1;
            t->f[0]   = T_I64;
            t->mut[0] = 1;
            continue;
        }
        t->nf    = t->array ? 1 : choose(s, MAXGCFIELDS+1);
        for (i32 k = 0; k < t->nf; k++) {
            t->f[k]   = gcfieldtype(m, s);
            t->mut[k] = t->array ? chance(s, 80) : chance(s, 60);
        }
    }
}

// The GC types, in their rec group
static void putgctypes(Buf *b, Module *m)
{
    for (i32 i = 0; i < m->ngc; i++) {
        GcType *t = m->gctypes + i;
        if (t->super || t->open) {
            putbyte(b, t->open ? 0x50 : 0x4f);
            putuleb(b, t->super ? 1 : 0);
            if (t->super) putuleb(b, (u64)(gcbase + t->super - 1));
        }
        putbyte(b, t->array ? 0x5e : 0x5f);
        if (!t->array) {
            putuleb(b, (u64)t->nf);
        }
        for (i32 k = 0; k < t->nf; k++) {
            putvaltype(b, t->f[k]);     // packed codes are their own
            putbyte(b, t->mut[k] ? 1 : 0);
        }
    }
}

// A global's or element item's constant expression of GC type t
// (GcInit): ref.i31, struct.new_default or array.new_default of a type
// that fits, always one for a (ref $g), or else 0 for ref.null.
static i64 gcinit(Module *m, Src *s, u8 t)
{
    i32 cand[MAXGC];
    i32 n = 0;
    for (i32 i = 0; i < m->ngc; i++) {
        if (heapsub(m, (u8)(T_GCREF + i), t)) cand[n++] = i;
    }
    b32 i31 = t==T_ANYREF || t==T_EQREF || t==T_I31REF;
    switch (nonnull(t) ? 1 : choose(s, 4)) {
    case 1: case 2:
        if (n) {
            i32 h = cand[choose(s, n)];
            return GI_NEW | h<<8 | (i64)choose(s, 8)<<16;
        }
        break;
    case 3:
        if (i31) {
            return GI_I31 | (i64)takebits(s, 2)<<16;
        }
        break;
    }
    return 0;
}

static void putgcinit(Buf *b, Module *m, u8 t, i64 k)
{
    i32 h = (i32)(k>>8 & 0xff);
    switch (k & 0xff) {
    case GI_NEW:
        if (m->gctypes[h].array) {
            putbyte(b, 0x41);
            putsleb(b, (i32)(k >> 16));
            putbyte(b, 0xfb);
            putuleb(b, 7);
        } else {
            putbyte(b, 0xfb);
            putuleb(b, 1);
        }
        putuleb(b, (u64)(gcbase + h));
        break;
    case GI_I31:
        putbyte(b, 0x41);
        putsleb(b, (i32)(k >> 16));
        putbyte(b, 0xfb);
        putuleb(b, 28);
        break;
    default:
        putbyte(b, 0xd0);
        putheaptype(b, t);
    }
    putbyte(b, 0x0b);
}

// With GC, a table's or passive segment's type: sometimes an abstract
// GC type in place of t, an externref
static u8 gctabletype(Module *m, Src *s, u8 t)
{
    if ((m->features & SMITH_GC) && t==T_EXTERNREF && chance(s, 50)) {
        return gcabstract(s);
    }
    return t;
}

// A GC global's initializer, an allocation now and then
static void gcglobalinit(Module *m, Src *s, Global *g)
{
    i64 k = gcinit(m, s, g->type);
    g->initop = k ? (i32)OP_GCINIT : 0xd0;
    g->initk  = k ? k : g->type;
}

// A segment's items when its type is GC: constant expressions, each an
// allocation, an i31 or null.
static void gcelemitems(Module *m, Src *s, Elem *e)
{
    e->exprs = 1;
    for (i32 k = 0; k < e->n; k++) {
        i64 v = gcinit(m, s, e->type);
        e->gcitems[k] = v;
        e->items[k]   = v ? 0 : -1;
    }
}


// Function bodies

static void genlen(Gen *g, i32 d, b32 big);     // smith_core.cpp
static void genindex(Gen *g, i32 d);

// An array index, small most of the time
static void gcindex(Gen *g, i32 d)
{
    genindex(g, d);
}

// An array length: small, now and then large, rarely anything at all
static void gclength(Gen *g, i32 d)
{
    genlen(g, d, chance(g->s, 20));
}

static void genobj(Gen *g, i32 h, i32 d);

// A new object's field or element of type t
static void gcfieldval(Gen *g, u8 t, i32 d)
{
    if (g->m->nrec && t==T_EXNREF) {
        genrecexn(g, d);                // smith_rec.cpp
    } else {
        genexpr(g, t, d);
    }
}

// Allocate an object of GC type h, leaving t, a type it fits.
static void genalloc(Gen *g, i32 h, u8 t, i32 d)
{
    Module *m  = g->m;
    GcType *ty = m->gctypes + h;
    if (!ty->array) {
        if (chance(g->s, 30)) {
            emit(g, 0xfb01, h);
        } else {
            for (i32 k = 0; k < ty->nf; k++) {
                gcfieldval(g, unpacked(ty->f[k]), d-1);
            }
            emit(g, 0xfb00, h);
            for (i32 k = ty->nf-1; k >= 0; k--) {
                pop(g, unpacked(ty->f[k]));
            }
        }
        push(g, t);
        return;
    }

    u8  et = ty->f[0];
    u8  vt = unpacked(et);
    i32 cand[MAXELEMS];
    i32 ncand = 0;
    for (i32 i = 0; i < m->nelems; i++) {
        if (m->elems[i].type == et) cand[ncand++] = i;
    }
    b32 numeric = !isref(vt);
    switch (choose(g->s, 6)) {
    case 0:
        gcfieldval(g, vt, d-1);
        gclength(g, d);
        emit(g, 0xfb06, h);
        pop(g, T_I32);
        pop(g, vt);
        break;
    case 1: {
        i32 n = choose(g->s, 5);
        for (i32 i = 0; i < n; i++) {
            gcfieldval(g, vt, d-1);
        }
        emit(g, 0xfb08, h, n);
        for (i32 i = 0; i < n; i++) {
            pop(g, vt);
        }
    } break;
    case 2:
        if (numeric && m->ndatas) {
            genindex(g, d);
            gclength(g, d);
            emit(g, 0xfb09, h, choose(g->s, m->ndatas));
            pop(g, T_I32);
            pop(g, T_I32);
            break;
        }
        [[fallthrough]];
    case 3:
        if (ncand) {
            genindex(g, d);
            genlen(g, d, 0);
            emit(g, 0xfb0a, h, cand[choose(g->s, ncand)]);
            pop(g, T_I32);
            pop(g, T_I32);
            break;
        }
        [[fallthrough]];
    default:
        gclength(g, d);
        emit(g, 0xfb07, h);
        pop(g, T_I32);
    }
    push(g, t);
}

// An expression of (ref null $h), an allocation more often than not,
// for an operand that a null would only trap
static void genobj(Gen *g, i32 h, i32 d)
{
    u8 t = (u8)(T_GCREF + h);
    if (g->m->nrec && d>0 && chance(g->s, 25)) {
        genexpr(g, nonnullof(t), d-1);  // RECFUNCS: (ref $h) will do
        pop(g, nonnullof(t));
        push(g, t);
    } else if (d>0 && g->left>0 && g->sp<MAXSTACK-32 && chance(g->s, 60)) {
        genalloc(g, h, t, d);
    } else {
        genexpr(g, t, d-1);
    }
}

// An access's object, then its operand of type t, a local, or false
// with nothing emitted. The object is a typed select of two, an ACCPUT
// op whose result the translator leaves in acc, and local.get needs no
// instruction, so the access takes its _AA form (irops_gcacc.inc); a
// constant would take an instruction of its own.
static b32 genobjacc(Gen *g, i32 h, u8 t, i32 d)
{
    i32 l = chance(g->s, 25) ? picklocal(g, t) : -1;
    if (l<0 || d<=0 || g->sp>=MAXSTACK-32) {
        return 0;
    }
    u8 ot = (u8)(T_GCREF + h);
    genobj(g, h, d-1);
    genobj(g, h, d-1);
    genexpr(g, T_I32, d-1);
    emit(g, 0x1c, ot);
    pop(g, T_I32);
    pop(g, ot);
    emit(g, 0x20, l);
    push(g, t);
    return 1;
}

// Pick a GC type for which ok holds, or -1
static i32 pickgc(Gen *g, b32 (*ok)(Module *, i32, u8), u8 t)
{
    Module *m = g->m;
    i32     n = 0;
    for (i32 i = 0; i < m->ngc; i++) {
        n += ok(m, i, t);
    }
    if (!n) {
        return -1;
    }
    i32 k = choose(g->s, n);
    for (i32 i = 0; i < m->ngc; i++) {
        if (ok(m, i, t) && !k--) return i;
    }
    return -1;
}

static b32 fitsalloc(Module *m, i32 h, u8 t)
{
    return heapsub(m, (u8)(T_GCREF + h), t);
}

// A field of struct type h (or array h's element, as field 0) that an
// expression of type t may read, or -1; *fp the field
struct GcField {
    i32 h;
    i32 f;
};

static GcField pickfield(Gen *g, u8 t, b32 array, b32 mut)
{
    Module *m = g->m;
    i32     n = 0;
    for (i32 i = 0; i < m->ngc; i++) {
        GcType *ty = m->gctypes + i;
        for (i32 k = 0; ty->array==array && k < ty->nf; k++) {
            n += (!t || fieldfits(m, ty->f[k], t)) && (!mut || ty->mut[k]);
        }
    }
    GcField r = {-1, -1};
    if (!n) {
        return r;
    }
    i32 c = choose(g->s, n);
    for (i32 i = 0; i < m->ngc; i++) {
        GcType *ty = m->gctypes + i;
        for (i32 k = 0; ty->array==array && k < ty->nf; k++) {
            if ((!t || fieldfits(m, ty->f[k], t)) && (!mut || ty->mut[k]) &&
                !c--) {
                r.h = i;
                r.f = k;
                return r;
            }
        }
    }
    return r;
}

// A field or element read yielding t (pushed as t), or false
static b32 genread(Gen *g, u8 t, i32 d)
{
    b32     array = chance(g->s, 40);
    GcField fd    = pickfield(g, t, array, 0);
    if (fd.h < 0) {
        array = !array;
        fd    = pickfield(g, t, array, 0);
    }
    if (fd.h < 0) {
        return 0;
    }
    u8 st  = g->m->gctypes[fd.h].f[fd.f];
    i32 op = array ? 0xfb0b : 0xfb02;
    if (ispacked(st)) {
        op += 1 + chance(g->s, 50);     // get_s or get_u
    }
    if (array) {
        if (!genobjacc(g, fd.h, T_I32, d)) {
            genobj(g, fd.h, d);
            gcindex(g, d);
        }
        emit(g, op, fd.h);
        pop(g, T_I32);
    } else {
        genobj(g, fd.h, d);
        emit(g, op, fd.h, fd.f);
    }
    pop(g, (u8)(T_GCREF + fd.h));
    push(g, t);
    return 1;
}

// A heap type to test or cast against: abstract or concrete, in the any
// hierarchy, none included
static u8 pickheap(Gen *g)
{
    static u8 abs[] = {
        T_ANYREF, T_EQREF, T_I31REF, T_STRUCTREF, T_ARRAYREF, T_NULLREF,
    };
    Module *m = g->m;
    if (m->ngc && chance(g->s, 60)) {
        return (u8)(T_GCREF + choose(g->s, m->ngc));
    }
    return abs[choose(g->s, countof(abs))];
}

// ref.cast null to t from an anyref expression, and now and then, or for
// a non-null t, the non-null form (a null traps then)
static void gencast(Gen *g, u8 t, i32 d)
{
    genexpr(g, T_ANYREF, d-1);
    emit(g, nonnull(t) || chance(g->s, 20) ? 0xfb16 : 0xfb17, t);
    pop(g, T_ANYREF);
    push(g, t);
}

// A block of type t around br_on_cast (or, for anyref, maybe
// br_on_cast_fail) to it: the cast value, or what falls through
// dropped and another t made instead. br_on_cast may cast to a concrete
// subtype of t instead, which the label takes too (IR_BRONCASTT).
static void genbrcast(Gen *g, u8 t, i32 d)
{
    Type bt = {};
    bt.nr   = 1;
    bt.r[0] = t;
    b32 fail = t==T_ANYREF && chance(g->s, 50);
    u8  to   = fail ? pickheap(g) : t;
    if (!fail && g->m->ngc && chance(g->s, 30)) {
        i32 h = pickgc(g, fitsalloc, t);
        to = h<0 ? t : (u8)(T_GCREF + h);
    }
    openframe(g, K_BLOCK, bt, 0);
    genexpr(g, T_ANYREF, d-1);
    Ins *in = emit(g, fail ? 0xfb19 : 0xfb18, 0, T_ANYREF, to);
    in->mem = nonnull(t) ? 1 : 3;   // from nullable, to nullable
    top(g)->targeted = 1;
    putmark(g, newmark(g, 1));
    emit(g, 0x1a);
    pop(g, T_ANYREF);
    genexpr(g, t, d-1);
    closeframe(g);
}

// An expression of GC type t
static void gengcref(Gen *g, u8 t, i32 d)
{
    Module *m = g->m;
    switch (choose(g->s, 8)) {
    case 0: case 1: case 2: {
        i32 h = pickgc(g, fitsalloc, t);
        if (h >= 0) {
            genalloc(g, h, t, d);
            return;
        }
    } break;
    case 3:
        if (t==T_ANYREF || t==T_EQREF || t==T_I31REF) {
            genexpr(g, T_I32, d-1);
            emit(g, 0xfb1c);
            pop(g, T_I32);
            push(g, t);
            return;
        }
        break;
    case 4:
        if (t != T_ANYREF) {
            gencast(g, t, d);
            return;
        }
        genexpr(g, T_EXTERNREF, d-1);
        emit(g, 0xfb1a);
        pop(g, T_EXTERNREF);
        push(g, t);
        return;
    case 5:
        if (genread(g, t, d)) {
            return;
        }
        break;
    case 6: {
        Type bt = {};
        bt.nr   = 1;
        bt.r[0] = t;
        b32 ok  = isgcabstract(t) || (m->nrec && addtype(m, bt)>=0);
        if (ok && g->nctl<MAXDEPTH-1) {
            genbrcast(g, t, d);
            return;
        }
    } break;
    }
    (void)m;
    genleaf(g, t);
}

// An expression of a number type or externref from GC operations
static void gengcval(Gen *g, u8 t, i32 d)
{
    if (t == T_EXTERNREF) {
        genexpr(g, T_ANYREF, d-1);
        emit(g, 0xfb1b);
        pop(g, T_ANYREF);
        push(g, t);
        return;
    }
    if (t==T_I32 && chance(g->s, 60)) {
        switch (choose(g->s, 6)) {
        case 0:
            genexpr(g, T_EQREF, d-1);
            genexpr(g, T_EQREF, d-1);
            emit(g, 0xd3);
            pop(g, T_EQREF);
            pop(g, T_EQREF);
            break;
        case 1: {
            u8 ht = pickheap(g);
            genexpr(g, T_ANYREF, d-1);
            emit(g, chance(g->s, 50) ? 0xfb14 : 0xfb15, ht);
            pop(g, T_ANYREF);
        } break;
        case 2: {
            i32 h = pickgc(g, fitsalloc, T_ARRAYREF);
            if (h >= 0 && chance(g->s, 70)) {
                genobj(g, h, d);
                emit(g, 0xfb0f);
                pop(g, (u8)(T_GCREF + h));
            } else {
                genexpr(g, T_ARRAYREF, d-1);
                emit(g, 0xfb0f);
                pop(g, T_ARRAYREF);
            }
        } break;
        case 3: {
            genexpr(g, T_I31REF, d-1);
            emit(g, chance(g->s, 50) ? 0xfb1d : 0xfb1e);
            pop(g, T_I31REF);
        } break;
        case 4: {
            u8 rt = gcabstract(g->s);
            genexpr(g, rt, d-1);
            emit(g, 0xd1, rt);
            pop(g, rt);
        } break;
        default:
            if (genread(g, t, d)) {
                return;
            }
            genleaf(g, t);
            return;
        }
        push(g, T_I32);
        return;
    }
    if (!genread(g, t, d)) {
        genleaf(g, t);
    }
}

// genexpr's GC option for type t
static void gengcexpr(Gen *g, u8 t, i32 d)
{
    if (isgc(t)) {
        gengcref(g, t, d);
    } else {
        gengcval(g, t, d);
    }
}

// Whether genexpr may take its GC option for t
static b32 gcexprok(Module *m, u8 t)
{
    if (!(m->features & SMITH_GC)) {
        return 0;
    }
    return isgc(t) || t==T_EXTERNREF || t==T_I32 ||
           (m->ngc && (t==T_I64 || t==T_F32 || t==T_F64 || t==T_V128)) ||
           (m->nrec && t==T_EXNREF);
}

// Where genold finds an object that is probably old (M12): a GC global,
// or a GC table's element at a constant index below its minimum size
struct OldSrc {
    i32 global;                     // the global, or -1
    i32 table;                      // else the table
    u32 index;
};

static b32 pickold(Gen *g, OldSrc *o)
{
    Module *m = g->m;
    i32     n = 0;
    for (i32 i = 0; i < m->nusergl; i++) {
        n += isgc(m->globals[i].type);
    }
    i32 nt = 0;
    for (i32 i = 0; i < m->ntables; i++) {
        nt += isgc(m->tables[i].type) && m->tables[i].min;
    }
    if (!n && !nt) {
        return 0;
    }
    i32 k = choose(g->s, n + nt);
    o->global = -1;
    for (i32 i = 0; i < m->nusergl; i++) {
        if (isgc(m->globals[i].type) && !k--) {
            o->global = i;
            return 1;
        }
    }
    for (i32 i = 0; i < m->ntables; i++) {
        Table *t = m->tables + i;
        if (isgc(t->type) && t->min && !k--) {
            o->table = i;
            o->index = (u32)choose(g->s, t->min<4 ? (i32)t->min : 4);
            return 1;
        }
    }
    return 0;
}

// Push the old source's reference (an any-hierarchy type)
static void putold(Gen *g, OldSrc *o)
{
    if (o->global >= 0) {
        emit(g, 0x23, o->global);
        return;
    }
    emit(g, tableat(g->m, o->table)==T_I64 ? 0x42 : 0x41, 0, 0, o->index);
    emit(g, 0x25, o->table);
}

// A store into an object that is probably old (M12): the source tested
// for GC type h, then, when it is one, within an if, cast and written:
// a field (struct.set), or an element, a range (array.fill) or a range
// from another array (array.copy, whose source is often fresh), each
// value mostly a fresh allocation. False if the module has no source.
static b32 genold(Gen *g, i32 d)
{
    Module *m = g->m;
    OldSrc  o = {};
    if (g->nctl>=MAXDEPTH-1 || g->sp>=MAXSTACK-32 || !pickold(g, &o)) {
        return 0;
    }
    b32     array = chance(g->s, 50);
    GcField fd    = pickfield(g, chance(g->s, 80) ? T_ANYREF : T_EXTERNREF,
                              array, 1);
    if (fd.h < 0) {
        fd = pickfield(g, 0, array, 1);
    }
    if (fd.h < 0) {
        return 0;
    }
    u8 ot = (u8)(T_GCREF + fd.h);
    u8 vt = unpacked(m->gctypes[fd.h].f[fd.f]);
    putold(g, &o);
    emit(g, 0xfb14, ot);
    push(g, T_I32);
    openframe(g, K_IF, Type{}, 0);
    putold(g, &o);
    emit(g, 0xfb16, ot);
    push(g, ot);
    if (!array) {
        genexpr(g, vt, d-1);
        emit(g, 0xfb05, fd.h, fd.f);
        pop(g, vt);
        pop(g, ot);
    } else {
        gcindex(g, d);
        switch (choose(g->s, 3)) {
        case 0:
            genexpr(g, vt, d-1);
            emit(g, 0xfb0e, fd.h);
            g->sp -= 3;
            break;
        case 1:
            genexpr(g, vt, d-1);
            genlen(g, d, 0);
            emit(g, 0xfb10, fd.h);
            g->sp -= 4;
            break;
        default:
            genobj(g, fd.h, d);
            gcindex(g, d);
            genlen(g, d, 0);
            emit(g, 0xfb11, fd.h, fd.h);
            g->sp -= 5;
        }
    }
    closeframe(g);
    return 1;
}

// An allocation of a GC type that fits t, else any expression of t
static void genfresh(Gen *g, u8 t, i32 d)
{
    i32 h = pickgc(g, fitsalloc, t);
    if (h >= 0) {
        genalloc(g, h, t, d);
    } else {
        gengcref(g, t, d);
    }
}

// A fresh allocation stored into a GC global or a GC table's element
// (M12: a remembered global or table), or false
static b32 gencontainer(Gen *g, i32 d)
{
    Module *m  = g->m;
    b32     gl = chance(g->s, 50);
    i32     n  = 0;
    for (i32 i = 0; gl && i < m->nusergl; i++) {
        n += isgc(m->globals[i].type) && m->globals[i].mut;
    }
    for (i32 i = 0; !gl && i < m->ntables; i++) {
        n += isgc(m->tables[i].type);
    }
    if (!n || g->sp>=MAXSTACK-32) {
        return 0;
    }
    i32 k = choose(g->s, n);
    if (gl) {
        for (i32 i = 0; i < m->nusergl; i++) {
            Global *x = m->globals + i;
            if (isgc(x->type) && x->mut && !k--) {
                genfresh(g, x->type, d);
                emit(g, 0x24, i);
                pop(g, x->type);
                return 1;
            }
        }
        return 0;
    }
    for (i32 i = 0; i < m->ntables; i++) {
        Table *t = m->tables + i;
        if (isgc(t->type) && !k--) {
            u8 at = tindex(g, i, d);
            genfresh(g, t->type, d);
            emit(g, 0x26, i);
            pop(g, t->type);
            pop(g, at);
            return 1;
        }
    }
    return 0;
}

// A statement on GC objects: a field or element write, or a bulk array
// operation; M12: a store into a probably old object, global or table
static void gengc(Gen *g, i32 d)
{
    Module *m = g->m;
    if (!m->ngc) {
        return;
    }
    switch (choose(g->s, 9)) {
    case 6: case 7:
        genold(g, d);
        return;
    case 8:
        gencontainer(g, d);
        return;
    case 0: {                       // struct.set
        GcField fd = pickfield(g, 0, 0, 1);
        if (fd.h < 0) {
            return;
        }
        u8 vt = unpacked(m->gctypes[fd.h].f[fd.f]);
        if (!genobjacc(g, fd.h, vt, d)) {
            genobj(g, fd.h, d);
            genexpr(g, vt, d-1);
        }
        emit(g, 0xfb05, fd.h, fd.f);
        pop(g, vt);
        pop(g, (u8)(T_GCREF + fd.h));
    } return;
    case 1: {                       // array.set
        GcField fd = pickfield(g, 0, 1, 1);
        if (fd.h < 0) {
            return;
        }
        u8 vt = unpacked(m->gctypes[fd.h].f[0]);
        genobj(g, fd.h, d);
        gcindex(g, d);
        genexpr(g, vt, d-1);
        emit(g, 0xfb0e, fd.h);
        g->sp -= 3;
    } return;
    case 2: {                       // array.fill
        GcField fd = pickfield(g, 0, 1, 1);
        if (fd.h < 0) {
            return;
        }
        u8 vt = unpacked(m->gctypes[fd.h].f[0]);
        genobj(g, fd.h, d);
        gcindex(g, d);
        genexpr(g, vt, d-1);
        genlen(g, d, 0);
        emit(g, 0xfb10, fd.h);
        g->sp -= 4;
    } return;
    case 3: {                       // array.copy, within one type
        GcField fd = pickfield(g, 0, 1, 1);
        if (fd.h < 0) {
            return;
        }
        genobj(g, fd.h, d);
        gcindex(g, d);
        genobj(g, fd.h, d);
        gcindex(g, d);
        genlen(g, d, 0);
        emit(g, 0xfb11, fd.h, fd.h);
        g->sp -= 5;
    } return;
    case 4: {                       // array.init_data
        GcField fd = pickfield(g, 0, 1, 1);
        if (fd.h<0 || !m->ndatas || isref(unpacked(m->gctypes[fd.h].f[0]))) {
            return;
        }
        genobj(g, fd.h, d);
        gcindex(g, d);
        genindex(g, d);
        genlen(g, d, 0);
        emit(g, 0xfb12, fd.h, choose(g->s, m->ndatas));
        g->sp -= 4;
    } return;
    default: {                      // array.init_elem
        GcField fd = pickfield(g, 0, 1, 1);
        if (fd.h < 0) {
            return;
        }
        u8  et = m->gctypes[fd.h].f[0];
        i32 cand[MAXELEMS];
        i32 n = 0;
        for (i32 i = 0; i < m->nelems; i++) {
            if (m->elems[i].type == et) cand[n++] = i;
        }
        if (!n) {
            return;
        }
        genobj(g, fd.h, d);
        gcindex(g, d);
        genindex(g, d);
        genlen(g, d, 0);
        emit(g, 0xfb13, fd.h, cand[choose(g->s, n)]);
        g->sp -= 4;
    } return;
    }
}


// The reader (see the header)

static Ins *foldemit(Func *f, i32 op, i32 a = 0, i32 b = 0, i64 k = 0)
{
    affirm(f->len < MAXINS);
    Ins *r = f->code + f->len++;
    r->op  = op;
    r->a   = a;
    r->b   = b;
    r->k   = k;
    return r;
}

// Push the field's (or element 0's) value of the object in local 0,
// of type $h
static void foldget(Func *f, Module *m, i32 h, i32 k)
{
    GcType *ty = m->gctypes + h;
    u8      st = ty->f[k];
    foldemit(f, 0x20, 0);
    foldemit(f, 0xfb16, T_GCREF + h);
    if (ty->array) {
        foldemit(f, 0x41, 0, 0, 0);
        foldemit(f, ispacked(st) ? 0xfb0d : 0xfb0b, h);
    } else {
        foldemit(f, ispacked(st) ? 0xfb04 : 0xfb02, h, k);
    }
}

// The same as an i64. An exnref is 0 for null, else 1 if it can be
// thrown:
//     block $x (result i64)
//       block $live
//         the exnref  ref.is_null
//         if  i64.const 0  br $x  end
//         try_table (catch_all $live)  the exnref  throw_ref  end
//         unreachable
//       end
//       i64.const 1
//     end
static void foldfield(Func *f, Module *m, i32 h, i32 k)
{
    u8 st = m->gctypes[h].f[k];
    if (st == T_EXNREF) {
        foldemit(f, 0x02, 0, 0, (i64)T_I64 - 0x80);
        foldemit(f, 0x02, 0, 0, -64);
        foldget(f, m, h, k);
        foldemit(f, 0xd1, st);
        foldemit(f, 0x04, 0, 0, -64);
        foldemit(f, 0x42, 0, 0, 0);
        foldemit(f, 0x0c, 2);
        foldemit(f, 0x0b);
        f->nlabels   = 3;               // one clause, every such field's
        f->labels[0] = CL_CATCHALL;
        foldemit(f, 0x1f, 1, 0, -64);
        foldget(f, m, h, k);
        foldemit(f, 0x0a);
        foldemit(f, 0x0b);
        foldemit(f, 0x00);
        foldemit(f, 0x0b);
        foldemit(f, 0x42, 0, 0, 1);
        foldemit(f, 0x0b);
        return;
    }
    foldget(f, m, h, k);
    switch (st) {
    case T_I8: case T_I16: case T_I32: foldemit(f, 0xad);  break;
    case T_I64:                        break;
    case T_F32: foldemit(f, 0xbc); foldemit(f, 0xad);  break;
    case T_F64: foldemit(f, 0xbd);  break;
    case T_V128:
        foldemit(f, 0x1a);
        foldemit(f, 0x42, 0, 0, 0x128);
        break;
    default:                        // a reference: whether null
        foldemit(f, 0xd1, st);
        foldemit(f, 0xad);
    }
}

// The reader function, the module's last defined function, when its
// type fits in the type table.
static void genfold(Module *m, Arena *a)
{
    Type t = {};
    t.np   = 1;
    t.p[0] = T_ANYREF;
    t.nr   = 1;
    t.r[0] = T_I64;
    i32 type = addtype(m, t);
    if (type<0 || m->nfuncs==MAXFUNCS) {
        return;
    }
    Func *f = m->funcs + m->nfuncs;
    f->type      = type;
    f->code      = alloc<Ins>(a, MAXINS);
    f->labels    = alloc<i32>(a, 3);
    f->active    = alloc<u8>(a, 1);

    foldemit(f, 0x20, 0);           // null: -1
    foldemit(f, 0xd1, T_ANYREF);
    foldemit(f, 0x04, 0, 0, -64);
    foldemit(f, 0x42, 0, 0, -1);
    foldemit(f, 0x0f);
    foldemit(f, 0x0b);
    foldemit(f, 0x20, 0);           // i31: its value
    foldemit(f, 0xfb14, T_I31REF);
    foldemit(f, 0x04, 0, 0, -64);
    foldemit(f, 0x20, 0);
    foldemit(f, 0xfb16, T_I31REF);
    foldemit(f, 0xfb1d);
    foldemit(f, 0xac);
    foldemit(f, 0x0f);
    foldemit(f, 0x0b);
    for (i32 h = m->ngc-1; h >= 0; h--) {   // subtypes before supertypes
        GcType *ty = m->gctypes + h;
        foldemit(f, 0x20, 0);
        foldemit(f, 0xfb14, T_GCREF + h);
        foldemit(f, 0x04, 0, 0, -64);
        foldemit(f, 0x42, 0, 0, (i64)(h + 1) << 40);
        if (ty->array) {
            foldemit(f, 0x20, 0);
            foldemit(f, 0xfb16, T_GCREF + h);
            foldemit(f, 0xfb0f);
            foldemit(f, 0xad);
            foldemit(f, 0x7c);
            foldemit(f, 0x42, 0, 0, 31);
            foldemit(f, 0x7e);
            foldemit(f, 0x20, 0);
            foldemit(f, 0xfb16, T_GCREF + h);
            foldemit(f, 0xfb0f);
            foldemit(f, 0x04, 0, 0, (i64)T_I64 - 0x80);
            foldfield(f, m, h, 0);
            foldemit(f, 0x05);
            foldemit(f, 0x42, 0, 0, 0);
            foldemit(f, 0x0b);
            foldemit(f, 0x7c);
        }
        for (i32 k = 0; !ty->array && k < ty->nf; k++) {
            foldemit(f, 0x42, 0, 0, 31);
            foldemit(f, 0x7e);
            foldfield(f, m, h, k);
            foldemit(f, 0x7c);
        }
        foldemit(f, 0x0f);
        foldemit(f, 0x0b);
    }
    foldemit(f, 0x42, 0, 0, -2);    // anything else
    foldemit(f, 0x0b);
    f->live = f->len;
    m->fold = 1 + m->nfuncs++;
}


// Encoding

// The 0xFB instructions, a: a GC type or heap type code, b: a field,
// segment or second type, k: br_on_cast's target heap type, mem its
// flags.
static void putgc(Buf *b, Ins *in)
{
    i32 sub = in->op - 0xfb00;
    putbyte(b, 0xfb);
    putuleb(b, (u64)sub);
    switch (sub) {
    case 0: case 1: case 6: case 7: case 11: case 12: case 13: case 14:
    case 16:
        putuleb(b, (u64)(gcbase + in->a));
        break;
    case 2: case 3: case 4: case 5: case 8: case 9: case 10: case 18:
    case 19:
        putuleb(b, (u64)(gcbase + in->a));
        putuleb(b, (u64)in->b);
        break;
    case 17:
        putuleb(b, (u64)(gcbase + in->a));
        putuleb(b, (u64)(gcbase + in->b));
        break;
    case 20: case 21: case 22: case 23:
        putgcheap(b, (u8)in->a);
        break;
    case 24: case 25:
        putbyte(b, in->mem);
        putuleb(b, (u64)in->a);
        putgcheap(b, (u8)in->b);
        putgcheap(b, (u8)in->k);
        break;
    }
}

// Whether the module uses GC: types, or any GC value or instruction
static b32 usesgc(Module *m)
{
    if (m->ngc) {
        return 1;
    }
    for (i32 i = 0; i < m->nglobals; i++) {
        if (isgc(m->globals[i].type)) return 1;
    }
    for (i32 i = 0; i < m->ntables; i++) {
        if (isgc(m->tables[i].type)) return 1;
    }
    for (i32 i = 0; i < m->nelems; i++) {
        if (isgc(m->elems[i].type)) return 1;
    }
    for (i32 i = 0; i < m->ntypes; i++) {
        Type *t = m->types + i;
        for (i32 k = 0; k < t->np; k++) {
            if (isgc(t->p[k])) return 1;
        }
        for (i32 k = 0; k < t->nr; k++) {
            if (isgc(t->r[k])) return 1;
        }
    }
    for (i32 f = 0; f < m->nfuncs; f++) {
        Func *fn = m->funcs + f;
        for (i32 k = 0; k < fn->nlocals; k++) {
            if (isgc(fn->locals[k])) return 1;
        }
        for (i32 k = 0; k < fn->len; k++) {
            i32 op = fn->code[k].op;
            if ((op>=0xfb00 && op<0xfc00) || op==0xd3) return 1;
        }
    }
    return 0;
}


// The census (smith.cpp's, -u): every 0xFB instruction and ref.eq in
// code that runs, but the reader's, br_on_cast to a concrete type among
// them (IR_BRONCASTT), genold's stores into probably old objects (M12:
// a global.get or table.get, ref.test, if), and the modules with
// declared GC
// subtypes, GC globals that allocate, GC tables and GC segments with
// allocating items; with config.recurse, where no body runs, the
// module items (from GC_SUBS) alone.
enum {
    GC_NOPS = 31, GC_REFEQ = GC_NOPS, GC_BRCASTT, GC_OLD, GC_SUBS, GC_GLOBALS,
    GC_TABLES, GC_ELEMS, NGCCENSUS,
};

[[maybe_unused]]
static char const *gccensusname(i32 i)
{
    static char const *names[NGCCENSUS] = {
        "struct.new", "struct.new_default", "struct.get", "struct.get_s",
        "struct.get_u", "struct.set", "array.new", "array.new_default",
        "array.new_fixed", "array.new_data", "array.new_elem", "array.get",
        "array.get_s", "array.get_u", "array.set", "array.len",
        "array.fill", "array.copy", "array.init_data", "array.init_elem",
        "ref.test", "ref.test null", "ref.cast", "ref.cast null",
        "br_on_cast", "br_on_cast_fail", "any.convert_extern",
        "extern.convert_any", "ref.i31", "i31.get_s", "i31.get_u",
        "ref.eq", "br_on_cast to a concrete type",
        "stores into probably old objects", "modules with GC subtypes",
        "modules with allocating GC globals", "modules with GC tables",
        "modules with allocating GC segments",
    };
    return names[i];
}

[[maybe_unused]]
static void gccensus(Module *m, i64 *c)
{
    b32 has[NGCCENSUS] = {};
    for (i32 f = 0; f < m->nfuncs; f++) {
        Func *fn = m->funcs + f;
        if (m->fold == f+1) {
            continue;               // the reader's code is fixed
        }
        for (i32 k = 0; k < fn->live; k++) {
            i32 op = fn->code[k].op;
            if (op>=0xfb00 && op<0xfb00+GC_NOPS) {
                c[op - 0xfb00]++;
            }
            c[GC_REFEQ]   += op == 0xd3;
            c[GC_BRCASTT] += op==0xfb18 && isgcconcrete((u8)fn->code[k].k);
            c[GC_OLD]     += op==0xfb14 && k>0 && k+1<fn->live &&
                             (fn->code[k-1].op==0x23 ||
                              fn->code[k-1].op==0x25) &&
                             fn->code[k+1].op==0x04;
        }
    }
    for (i32 i = 0; i < m->ngc; i++) {
        has[GC_SUBS] |= !!m->gctypes[i].super;
    }
    for (i32 i = 0; i < m->nusergl; i++) {
        has[GC_GLOBALS] |= m->globals[i].initop == OP_GCINIT;
    }
    for (i32 i = 0; i < m->ntables; i++) {
        has[GC_TABLES] |= isgc(m->tables[i].type);
    }
    for (i32 i = 0; i < m->nelems; i++) {
        for (i32 k = 0; isgc(m->elems[i].type) && k < m->elems[i].n; k++) {
            has[GC_ELEMS] |= m->elems[i].gcitems[k] != 0;
        }
    }
    for (i32 i = GC_SUBS; i < NGCCENSUS; i++) {
        c[i] += has[i];
    }
}
