// types.cpp: value types, defined types, rec groups, the canonical
// registry (§4.1-§4.3)
//
// vtsub decides subtyping with the whole abstract heap hierarchy, and
// concrete types by module-canonical id and declared supertypes.
//
// typegroups decodes the type section into DefTypes, every 2.0 type a
// singleton final rec group, then canonicalizes the module's groups:
// each is hashed with its internal references by position (CV_REC) and
// its outside references by canon, and on a hash match compared
// structurally, in a hash trie at the front of perm that it gives back.
// Equal groups share canons, so validation compares types by integer.
//
// The store's registry is a 4-ary hash trie of rec groups (§4.3), with
// the groups of one hash in a chain (same). A group's CanonTypes are
// contiguous with contiguous ids, and its first type is the trie node.
// canonfind and canonhost hash and compare one canonical form
// (CanonForm), so a host type and a module's singleton final group of
// the same signature are one CanonType, and call_indirect and import
// matching compare pointers. canonadd registers what canonfind did not
// find without looking again, and takes space without failpoint(),
// since instantiate sized it with canonbytes and checked it in one
// comparison (§8.1). canonfind and canonadd resolve outside references
// (3.0, M9) through the map of the module's earlier groups; with no map,
// or no entry, such a group is reported absent.
//
// Under FUNCREFS (M9, §11.6) the type section is 3.0's: rec groups of
// sub types, decoded with 3.0's readers, readvaltype, readreftype and
// readheaptype, which every other reader of a type uses under that bit
// too. module.cpp's typecheck then validates the groups as the
// reference's check_rectype. cvsub is the store's subtyping, cvcheck
// admits 3.0's host types. Without SWASHM_F_GC a group holds function
// types only: struct and array, and the GC heap types, are LIMIT.
//
// Under SWASHM_F_GC (M11, §11.8) typefields decodes struct and array
// types, and typelayout gives them packed, prefix-stable layouts after
// a GC_HEADER-byte header, so a subtype extends its supertype's offsets.
// typepatterns records which params and results are traced, and
// canonrecord fills the store's flat type table: per canonical type its
// kind, size, an inline display of supertype records, its fields' kinds
// and offsets and its traced fields, so a cast is a header load and a
// table load.
// Owner: M1 reader, then M9 and M11 types.
//
// This is free and unencumbered software released into the public domain.


// Subtyping (§4.1)

// The kind of module type a concrete type names, or -1.
static i32 vtkind(swashm_Module *m, ValType t)
{
    i32 i = vtindex(t);
    return m && i<m->ntypes ? m->types[i].kind : -1;
}

// Is t's chain of declared supertypes in the displays, valid as far as
// typerecs could tell? Every 2.0 type is, as a root.
static b32 vtshown(swashm_Module *m, DefType *t)
{
    return t->super<0 || (t->depth && m->types[t->super].supers);
}

// Concrete a <: b: equal canons, or b up a's declared supertypes (3.0).
// Equivalent types have equivalent supertypes, so on shown chains b's
// canon can only be the ancestor's at b's depth, an O(1) test of the
// display; other chains, in a type section already invalid, walk.
static b32 vtconcrete(swashm_Module *m, ValType a, ValType b)
{
    i32 i = vtindex(a);
    i32 j = vtindex(b);
    if (!m || i>=m->ntypes || j>=m->ntypes) {
        return i == j;
    }
    DefType *ta   = m->types + i;
    DefType *tb   = m->types + j;
    i32      want = tb->canon;
    if (ta->canon == want) {
        return 1;
    } else if (vtshown(m, ta) && vtshown(m, tb)) {
        if (ta->depth <= tb->depth) {
            return 0;
        }
        i32 up = m->types[ta->super].supers[tb->depth];
        return m->types[up].canon == want;
    }
    for (i32 n = 0; i>=0 && i<m->ntypes && n<=SWASHM_MAXSUBDEPTH; n++) {
        if (m->types[i].canon == want) {
            return 1;
        }
        i = m->types[i].super;
    }
    return 0;
}

// Is a concrete type of this kind (-1: none) a subtype of abstract hb?
static b32 htabove(i32 kind, u32 hb)
{
    switch (hb) {
    case HT_FUNC:   return kind == DT_FUNC;
    case HT_ANY:
    case HT_EQ:     return kind==DT_STRUCT || kind==DT_ARRAY;
    case HT_STRUCT: return kind == DT_STRUCT;
    case HT_ARRAY:  return kind == DT_ARRAY;
    }
    return 0;
}

// Is abstract ha a subtype of a concrete type of this kind (-1: none)?
static b32 htbelow(u32 ha, i32 kind)
{
    return (ha==HT_NOFUNC && kind==DT_FUNC) ||
           (ha==HT_NONE   && (kind==DT_STRUCT || kind==DT_ARRAY));
}

// Is abstract heap type ha a subtype of abstract hb?
static b32 htsub(u32 ha, u32 hb)
{
    if (ha == hb) {
        return 1;
    }
    switch (hb) {
    case HT_ANY:    return ha==HT_EQ || ha==HT_I31 || ha==HT_STRUCT ||
                           ha==HT_ARRAY || ha==HT_NONE;
    case HT_EQ:     return ha==HT_I31 || ha==HT_STRUCT || ha==HT_ARRAY ||
                           ha==HT_NONE;
    case HT_I31:
    case HT_STRUCT:
    case HT_ARRAY:  return ha == HT_NONE;
    case HT_FUNC:   return ha == HT_NOFUNC;
    case HT_EXTERN: return ha == HT_NOEXTERN;
    case HT_EXN:    return ha == HT_NOEXN;
    }
    return 0;
}

// Is reference a's heap type a subtype of b's?
static b32 vtheap(swashm_Module *m, ValType a, ValType b)
{
    u32 ha = a & 0xff;
    u32 hb = b & 0xff;
    if (ha==VT_CONCRETE && hb==VT_CONCRETE) {
        return vtconcrete(m, a, b);
    } else if (ha == VT_CONCRETE) {
        return htabove(vtkind(m, a), hb);
    } else if (hb == VT_CONCRETE) {
        return htbelow(ha, vtkind(m, b));
    }
    return htsub(ha, hb);
}

// Is a a subtype of b (§4.1)? VT_BOT, the validator's unknown, is a
// subtype of everything. m may be null for types without indexes.
static b32 vtsub(swashm_Module *m, ValType a, ValType b)
{
    if (a==b || a==VT_BOT) {
        return 1;
    }
    if (!vtisref(a) || !vtisref(b)) {
        return 0;
    }
    if ((a & VT_NULLABLE) && !(b & VT_NULLABLE)) {
        return 0;
    }
    return vtheap(m, a, b);
}

// Is a value of type t traced in a GC module (M11, §11.8)? The heap
// types whose values may be an object or an exception: exn, any, eq,
// struct, array, extern, and concrete struct and array types.
static b32 vtgctraced(swashm_Module *m, ValType t)
{
    switch (t & 0xff) {
    case HT_EXN:
    case HT_ANY:
    case HT_EQ:
    case HT_STRUCT:
    case HT_ARRAY:
    case HT_EXTERN:
        return 1;
    case VT_CONCRETE: {
        i32 kind = vtkind(m, t);
        return kind==DT_STRUCT || kind==DT_ARRAY;
    }
    }
    return 0;
}

// May a value of type t be a young object's word (M12, §11.8)? Those
// of vtgctraced's types but exn: a store of one into an old object, a
// traced global or table carries a write barrier; other stores, of
// i31, none, noextern, exn and function words, never need one.
static b32 vtbarrier(swashm_Module *m, ValType t)
{
    return (t & 0xff)!=HT_EXN && vtgctraced(m, t);
}


// Canonical value types (§4.3)

// The code and nullability, the bits every encoding shares.
static u64 cvlow(ValType t)
{
    return t & (0xff | VT_NULLABLE);
}

static swashm_Type cvpublic(u64 cv)
{
    affirm(!(cv & CV_REC));
    u32 code = (u32)cv & 0xff;
    if (!vtisref(code)) {
        return code;
    }
    swashm_Type t = code;
    if (!(cv & VT_NULLABLE)) {
        t |= SWASHM_NONNULL;
    }
    if (code == VT_CONCRETE) {
        t |= SWASHM_CONCRETE | (cv>>CV_INDEX)<<32;
    }
    return t;
}

// The registered type a concrete canonical value type names, or 0.
static CanonType *cvtype(swashm_Store *s, u64 cv)
{
    u64 id = cv >> CV_INDEX;
    if (!s || (cv & 0xff)!=VT_CONCRETE || (cv & CV_REC) ||
        id>=(u64)s->ntypes) {
        return 0;
    }
    return s->byid[id];
}

// vtgctraced for a canonical value type in s (M11).
static b32 cvgctraced(swashm_Store *s, u64 cv)
{
    affirm(!(cv & CV_REC));
    if ((cv & 0xff) == VT_CONCRETE) {
        CanonType *c = cvtype(s, cv);
        return c && (c->kind==DT_STRUCT || c->kind==DT_ARRAY);
    }
    return vtgctraced(0, (ValType)(cv & 0xff));
}

// A host's type in a store: the 2.0 types, and from M9 (FUNCREFS) the
// non-null references, the bottom types nofunc and noextern, and
// concrete references to the store's function types; from M10 exn and
// noexn (exnref words, checked against the store's exception heap by
// cvword); from M11 the GC types, any, eq, i31, struct, array and none,
// and concrete references to the store's struct and array types (GC
// words, checked against its cage by cvword's gcword). cvform is the
// store-free part, for the sizing functions (swashm_externbytes): a
// concrete reference's index unchecked.
static u64 cvform(swashm_Type t)
{
    switch (t) {
    case SWASHM_I32:
    case SWASHM_I64:
    case SWASHM_F32:
    case SWASHM_F64:
    case SWASHM_V128:      return t;
    }
    u64 nullable = t&SWASHM_NONNULL ? 0 : (u64)VT_NULLABLE;
    u32 low      = (u32)t & ~(u32)SWASHM_NONNULL;
    switch (low) {
    case SWASHM_FUNCREF:
    case SWASHM_EXTERNREF:
    case SWASHM_NULLFUNCREF:
    case SWASHM_NULLEXTERNREF:
    case SWASHM_EXNREF:
    case SWASHM_NULLEXNREF:
    case SWASHM_ANYREF:
    case SWASHM_EQREF:
    case SWASHM_I31REF:
    case SWASHM_STRUCTREF:
    case SWASHM_ARRAYREF:
    case SWASHM_NULLREF:
        return t>>32 ? 0 : low | nullable;
    case (u32)VT_CONCRETE | (u32)SWASHM_CONCRETE:
        return VT_CONCRETE | nullable | (t>>32)<<CV_INDEX;
    }
    return 0;
}

static u64 cvcheck(swashm_Store *s, swashm_Type t)
{
    u64 cv = cvform(t);
    if ((cv & 0xff) == VT_CONCRETE) {
        return cvtype(s, cv) ? cv : 0;     // DT_FUNC, DT_STRUCT, DT_ARRAY
    }
    return cv;
}

static u64 cvfromvt(ValType t, CanonType **types)
{
    u64 cv = cvlow(t);
    if ((t & 0xff) == VT_CONCRETE) {
        cv |= (u64)types[vtindex(t)]->id << CV_INDEX;
    }
    return cv;
}


// The type section (§4.2)

// A value type as the reference reads one: a 1-byte s7, so a byte with
// its top bit set is "integer representation too long", and an unknown
// type is the last alternative's error (BV §1.5). Under FUNCREFS, 3.0's
// readvaltype.
static ValType typeval(Loader *ld, Reader *r)
{
    if (ld->features & SWASHM_F_FUNCREFS) {
        return readvaltype(r, ld->features);
    }
    u8 *at = r->beg;
    u32 b  = readbyte(r);
    if (r->err->status) {
        return 0;
    }
    if (b & 0x80) {
        return failat(r, at+1, SWASHM_MALFORMED,
                      "integer representation too long");
    }
    switch (b) {
    case VT_I32:
    case VT_I64:
    case VT_F32:
    case VT_F64:
        return b;
    case VT_V128:
        if (ld->features & SWASHM_F_SIMD) {
            return b;
        }
        break;
    case HT_FUNC:
    case HT_EXTERN:
        if (ld->features & SWASHM_F_POSTMVP) {
            return b | VT_NULLABLE;
        }
        break;
    }
    return failat(r, at, SWASHM_MALFORMED,
                  ld->features & SWASHM_F_POSTMVP ? "malformed reference type"
                                                  : "malformed value type");
}

// A function type's two result types, after its 0x60, into t, or only
// decoded when !store. Its vals are contiguous, params then results,
// since nothing else takes perm while they are read.
static void typefunc(Loader *ld, Reader *r, DefType *t, b32 store)
{
    for (i32 part = 0; part < 2; part++) {
        u8 *at = r->beg;
        u32 n  = readu32(r);
        if (r->err->status) {
            return;
        }
        if (n > (uz)(r->end - at)) {
            failat(r, at, SWASHM_MALFORMED, "length out of bounds");
            return;
        }
        if (n > (u32)(part ? SWASHM_MAXRESULTS : SWASHM_MAXPARAMS) &&
            n <= (uz)(r->end - r->beg)) {   // else they can't all be there
            failat(r, at, SWASHM_LIMIT,
                   part ? "too many results" : "too many parameters");
            return;
        }
        ValType *vals = 0;
        if (n && store) {
            vals = make<ValType>(ld->perm, n);
            if (!vals) {
                fail(&ld->err, SWASHM_OOM, "out of memory");
                return;
            }
        }
        if (!store) {
            for (u32 i = 0; i < n; i++) {
                typeval(ld, r);
            }
            continue;
        } else if (!part) {
            t->vals    = vals;
            t->nparams = (i32)n;
        } else {
            affirm(!n || !t->vals || vals==t->vals+t->nparams);
            t->vals     = t->vals ? t->vals : vals;
            t->nresults = (i32)n;
        }
        for (u32 i = 0; i < n; i++) {
            vals[i] = typeval(ld, r);
        }
    }

    i32 n = t->nparams + t->nresults;
    if (n && store && !r->err->status) {
        t->sig = make<swashm_Type>(ld->perm, n);
        if (!t->sig) {
            fail(&ld->err, SWASHM_OOM, "out of memory");
            return;
        }
        for (i32 i = 0; i < n; i++) {
            ValType v = t->vals[i];
            t->sig[i] = cvpublic((u64)vtindex(v)<<CV_INDEX | cvlow(v));
        }
    }
}

// A storage type (M11, BV §1.5): a value type, else a packed one, the
// last alternative, whose error is reported, as the reference's either.
static ValType typestorage(Loader *ld, Reader *r)
{
    Err     e = {};
    Reader  v = *r;
    v.err = &e;
    ValType t = readvaltype(&v, ld->features);
    if (!e.status) {
        r->beg = v.beg;
        return t;
    }
    u8 *at = r->beg;
    u32 b  = readbyte(r);
    if (r->err->status) {
        return 0;
    } else if (b & 0x80) {
        return failat(r, at+1, SWASHM_MALFORMED,
                      "integer representation too long");
    } else if (b!=ST_I8 && b!=ST_I16) {
        return failat(r, at, SWASHM_MALFORMED, "malformed storage type");
    }
    return b;
}

// A field's mutability byte (M11).
static u8 typemut(Reader *r)
{
    u8 *at = r->beg;
    u32 b  = readbyte(r);
    if (!r->err->status && b>1) {
        failat(r, at, SWASHM_MALFORMED, "malformed mutability");
    }
    return b == 1;
}

// A struct's (0x5f) vector of field types or an array's (0x5e) one, into
// t, or only decoded when !store (M11, BV §1.5): each a storage type and
// its mutability. More than SWASHM_MAXFIELDS fields is LIMIT when the
// input could hold them. Kinds, offsets and size wait for the group's
// end (typelayout), where every type a field may name is known.
static void typefields(Loader *ld, Reader *r, DefType *t, b32 isstruct,
                       b32 store)
{
    u32 n = 1;
    if (isstruct) {
        u8 *at = r->beg;
        n = readu32(r);
        if (r->err->status) {
            return;
        } else if (n > (uz)(r->end - at)) {
            failat(r, at, SWASHM_MALFORMED, "length out of bounds");
            return;
        } else if (n>SWASHM_MAXFIELDS && n<=(uz)(r->end - r->beg)) {
            failat(r, at, SWASHM_LIMIT, "too many fields");
            return;
        }
    }
    FieldType *fields = 0;
    if (n && store) {
        fields = make<FieldType>(ld->perm, n);
        if (!fields) {
            fail(&ld->err, SWASHM_OOM, "out of memory");
            return;
        }
    }
    t->kind    = isstruct ? DT_STRUCT : DT_ARRAY;
    t->nparams = (i32)n;
    t->fields  = fields;
    for (u32 i = 0; i < n; i++) {
        FieldType f = {};
        f.type = typestorage(ld, r);
        f.mut  = typemut(r);
        if (r->err->status) {
            return;
        } else if (fields) {
            fields[i] = f;
        }
    }
}

// A field's storage kind (§11.8), the first ndone types decoded: a
// concrete reference is a function's or an any-hierarchy word, and one
// naming no decoded type, in a module already invalid, the latter.
static u8 typekind(DefType *types, iz ndone, ValType t)
{
    switch (t & 0xff) {
    case ST_I8:         return GK_I8;
    case ST_I16:        return GK_I16;
    case VT_I32:
    case VT_F32:        return GK_I32;
    case VT_I64:
    case VT_F64:        return GK_I64;
    case VT_V128:       return GK_V128;
    case HT_EXTERN:
    case HT_NOEXTERN:   return GK_EXTERN;
    case HT_FUNC:
    case HT_NOFUNC:     return GK_FUNC;
    case HT_EXN:
    case HT_NOEXN:      return GK_EXN;
    case VT_CONCRETE: {
        i32 j = vtindex(t);
        return j<ndone && types[j].kind==DT_FUNC ? GK_FUNC : GK_ANY;
    }
    }
    return GK_ANY;                      // any, eq, i31, struct, array, none
}

// A struct or array type's layout (§11.8): every field's kind, a struct's
// fields packed in order from GC_HEADER, each at its size's alignment,
// GC_GRAIN at most (M12's 4: i8 anywhere, i16 even, all else 0 mod 4;
// M11's 8), so a declared subtype's prefix keeps its supertype's
// offsets. Returns DefType.size: a struct's bytes rounded up to
// GC_GRAIN, at least GC_HEADER (an empty struct is its header), an
// array element's bytes (elements start at GC_ARRAYHEADER).
static u32 typelayout(DefType *types, iz ndone, DefType *t)
{
    u32 grain = GC_GRAIN;
    u32 off   = GC_HEADER;
    for (i32 i = 0; i < t->nparams; i++) {
        FieldType *f = t->fields + i;
        f->kind = typekind(types, ndone, f->type);
        u32 size = gksizes[f->kind];
        if (t->kind == DT_ARRAY) {
            f->off = 0;
            return size;
        }
        u32 align = size<grain ? size : grain;
        off    = (off + align - 1) & ~(align - 1);
        f->off = off;
        off   += size;
    }
    return (off + grain - 1) & ~(grain - 1);
}

// Value v of a type in the group at g, in the module-canonical form: an
// inside reference by position, an outside one by its canon.
static u64 typeform(swashm_Module *m, i32 g, ValType v)
{
    u64 low = cvlow(v);
    if ((v & 0xff) != VT_CONCRETE) {
        return low;
    }
    i32 j = vtindex(v);
    i32 n = m->types[g].ngroup;
    if (j>=g && j<g+n) {
        return low | CV_REC | (u64)(j - g)<<CV_INDEX;
    }
    i32 canon = j<m->ntypes ? m->types[j].canon : j;
    return low | (u64)(u32)canon<<CV_INDEX;
}

// A declared supertype in the same form, 0 for none.
static u64 typesuper(swashm_Module *m, i32 g, i32 super)
{
    if (super < 0) {
        return 0;
    }
    return 1 | typeform(m, g, VT_CONCRETE | (u32)super<<VT_INDEX);
}

// Value i of type t, in the group at g, in that form: a parameter or
// result, or a field's storage type with CV_MUT when mutable (M11).
static u64 typeat(swashm_Module *m, i32 g, DefType *t, i32 i)
{
    if (t->kind == DT_FUNC) {
        return typeform(m, g, t->vals[i]);
    }
    FieldType *f = t->fields + i;
    return typeform(m, g, f->type) | (f->mut ? (u64)CV_MUT : 0);
}

// The hash of m's group at g. *all gets 128 bits of it, for m->typekey.
static u64 typehash(swashm_Module *m, i32 g, WordHash *all)
{
    i32      n = m->types[g].ngroup;
    WordHash h = hashinit(0x100);
    hashword(&h, (u64)n);
    for (i32 k = 0; k < n; k++) {
        DefType *t = m->types + g + k;
        hashword(&h, t->kind | (u64)t->final<<8);
        hashword(&h, typesuper(m, g, t->super));
        hashword(&h, (u32)t->nparams | (u64)(u32)t->nresults<<32);
        for (i32 i = 0; i < t->nparams+t->nresults; i++) {
            hashword(&h, typeat(m, g, t, i));
        }
    }
    u64 r = hashdone(&h);
    hashword(all, r);
    hashword(all, hashmore(&h));
    return r;
}

// Are the groups at a and b equivalent? Charges a work unit per type
// and per value.
static b32 typeequal(Loader *ld, i32 a, i32 b)
{
    swashm_Module *m = ld->m;
    i32 n = m->types[a].ngroup;
    if (m->types[b].ngroup != n) {
        return 0;
    }
    for (i32 k = 0; k < n; k++) {
        if (--ld->work < 0) {
            return 0;               // typecanon reports it
        }
        DefType *x = m->types + a + k;
        DefType *y = m->types + b + k;
        if (x->kind!=y->kind || x->final!=y->final ||
            x->nparams!=y->nparams || x->nresults!=y->nresults ||
            typesuper(m, a, x->super)!=typesuper(m, b, y->super)) {
            return 0;
        }
        for (i32 i = 0; i < x->nparams+x->nresults; i++) {
            ld->work--;
            if (typeat(m, a, x, i) != typeat(m, b, y, i)) {
                return 0;
            }
        }
    }
    return 1;
}

struct TypeNode {               // the module trie: node i is group i's
    u64 hash;
    i32 child[4];               // leader index + 1, 0 for none
};

// Give each type its canon: equivalent groups share them, the first
// one's indexes. The trie is transient at perm's front. m->typekey
// hashes every group's hash, in order.
static i32 typecanon(Loader *ld)
{
    swashm_Module *m = ld->m;
    i32 n = m->ntypes;
    if (!n) {
        return 1;
    }
    byte     *mark  = ld->perm->beg;
    TypeNode *nodes = make<TypeNode>(ld->perm, n);
    if (!nodes) {
        fail(&ld->err, SWASHM_OOM, "out of memory");
        return 0;
    }
    i32      root = 0;
    WordHash all  = hashinit(0x400);
    for (i32 g = 0; g < n; g += m->types[g].ngroup) {
        u64  h     = typehash(m, g, &all);
        i32 *slot  = &root;
        i32  found = -1;
        nodes[g].hash = h;
        for (u64 key = h; *slot && ld->work>=0; key <<= 2) {
            i32 j = *slot - 1;
            ld->work--;
            if (nodes[j].hash==h && typeequal(ld, g, j)) {
                found = j;
                break;
            }
            slot = nodes[j].child + (key>>62);
        }
        for (i32 k = 0; k < m->types[g].ngroup; k++) {
            m->types[g+k].canon = found<0 ? g+k : m->types[found+k].canon;
        }
        if (ld->work < 0) {
            fail(&ld->err, SWASHM_LIMIT, "module too complex");
            break;
        }
        if (found < 0) {
            *slot = g + 1;
        }
    }
    m->typekey[0] = hashdone(&all);
    m->typekey[1] = hashmore(&all);
#ifdef SWASHM_TEST
    // The peak: perm's bound (§5.5), measured from the Module, which is
    // perm's first allocation
    affirm(ld->perm->beg - (byte *)m <=
           (iz)SWASHM_LOAD_PERM_PER_BYTE*ld->len + SWASHM_LOAD_PERM_FIXED);
#endif
    ld->perm->beg = mark;
    return !ld->err.status;
}

// One 3.0 sub type into t, or only decoded when !store (BV §1.5): sub
// (0x50) or sub final (0x4f) with its supertypes, or neither (final),
// then a composite type: a function type, or under GC (M11) a struct or
// array type, else LIMIT "unsupported feature: gc". More than one
// supertype is a future version's (valid/types.rst), so LIMIT too. A
// supertype index is clamped as a concrete type's (VT_MAXINDEX) and
// checked by module.cpp's typecheck.
static void typesub(Loader *ld, Reader *r, DefType *t, b32 store)
{
    u8 *at = r->beg;
    if (r->beg<r->end && (*r->beg==0x50 || *r->beg==0x4f)) {
        t->final = *r->beg++ == 0x4f;
        u8 *vat = r->beg;
        u32 n   = readu32(r);
        if (r->err->status) {
            return;
        } else if (n > (uz)(r->end - vat)) {
            failat(r, vat, SWASHM_MALFORMED, "length out of bounds");
            return;
        }
        for (u32 i = 0; i < n; i++) {
            u8 *xat = r->beg;
            u32 x   = readu32(r);
            if (r->err->status) {
                return;
            } else if (x > 0x7fffffff) {        // negative as the i32 it is
                failat(r, xat, SWASHM_MALFORMED, "malformed type index");
                return;
            }
            if (!i) {
                t->super = (i32)(x<VT_MAXINDEX ? x : (u32)VT_MAXINDEX);
            }
        }
        if (n > 1) {
            failat(r, at, SWASHM_LIMIT, "too many supertypes");
            return;
        }
    }

    u8 *cat = r->beg;
    u32 b   = readbyte(r);
    if (r->err->status) {
        return;
    } else if (b & 0x80) {
        failat(r, cat+1, SWASHM_MALFORMED, "integer representation too long");
    } else if (b == 0x60) {
        typefunc(ld, r, t, store);
    } else if ((b==0x5f || b==0x5e) && (ld->features & SWASHM_F_GC)) {
        typefields(ld, r, t, b==0x5f, store);
    } else if (b==0x5f || b==0x5e) {
        failat(r, cat, SWASHM_LIMIT, "unsupported feature: gc");
    } else {
        failat(r, cat, SWASHM_MALFORMED, "malformed definition type");
    }
}

// The rec groups of a 3.0 type section (BV §1.5): each a rec (0x4e) of
// sub types or a single one. With store, type k goes to types[k] while
// k < cap, else to a spare, and charges a work unit, and a supertype
// chain longer than SWASHM_MAXSUBDEPTH, through earlier types, is LIMIT;
// without, the types are only decoded. At each group's end its struct
// and array types get their layouts (M11), and one over GC_MAXSTRUCT
// bytes is LIMIT "struct type too large" at the group. Returns the types
// begun, which may include one that failed; *ngroups gets the group
// count.
static iz typerecs(Loader *ld, Reader *r, DefType *types, iz cap,
                   b32 store, u32 *ngroups)
{
    u8 *at = r->beg;
    u32 n  = readu32(r);
    if (r->err->status) {
        return 0;
    } else if (n > (uz)(r->end - at)) {
        failat(r, at, SWASHM_MALFORMED, "length out of bounds");
        return 0;
    }
    *ngroups = n;

    iz      ntypes = 0;                 // below the module's size
    DefType spare  = {};
    for (u32 i = 0; i < n; i++) {
        u8 *gat  = r->beg;
        u32 size = 1;
        if (r->beg<r->end && *r->beg==0x4e) {
            r->beg++;
            u8 *vat = r->beg;
            size = readu32(r);
            if (r->err->status) {
                return ntypes;
            } else if (size > (uz)(r->end - vat)) {
                failat(r, vat, SWASHM_MALFORMED, "length out of bounds");
                return ntypes;
            }
        }
        for (u32 k = 0; k < size; k++) {
            iz       x = ntypes++;
            DefType *t = x<cap ? types+x : &spare;
            *t = {};
            t->kind   = DT_FUNC;
            t->final  = 1;
            t->group  = (i32)(x - k);
            t->ngroup = (i32)size;
            t->super  = -1;
            t->canon  = (i32)x;

            u8 *tat = r->beg;
            typesub(ld, r, t, store);
            if (r->err->status) {
                return ntypes;
            } else if (!store) {
                continue;
            } else if (--ld->work < 0) {
                failat(r, tat, SWASHM_LIMIT, "module too complex");
                return ntypes;
            }

            // The display's bound: the chain's length, while it is valid
            i32 depth = 1;
            for (i32 j = t->super; j>=0 && j<x && x<cap;) {
                i32 up = types[j].super;
                if (up<0 || up>=j) {
                    break;
                } else if (++depth > SWASHM_MAXSUBDEPTH) {
                    failat(r, tat, SWASHM_LIMIT, "subtype depth too large");
                    return ntypes;
                } else if (--ld->work < 0) {
                    failat(r, tat, SWASHM_LIMIT, "module too complex");
                    return ntypes;
                }
                j = up;
            }

            // An earlier supertype whose own chain is shown gets its
            // display, once, and t its depth below it
            i32 y = t->super;
            if (y<0 || y>=x || x>=cap || !vtshown(ld->m, types+y)) {
                continue;
            }
            DefType *u = types + y;
            if (!u->supers) {
                u->supers = make<i32>(ld->perm, u->depth+1);
                if (!u->supers) {
                    fail(&ld->err, SWASHM_OOM, "out of memory");
                    return ntypes;
                }
                if (u->depth) {
                    i32 *up = types[u->super].supers;
                    xcpy(u->supers, up, u->depth*(iz)sizeof(*up));
                }
                u->supers[u->depth] = y;
            }
            t->depth = (u8)(u->depth + 1);
        }

        for (iz x = ntypes-size; store && x<ntypes && x<cap; x++) {
            DefType *t = types + x;
            if (t->kind == DT_FUNC) {
                continue;
            }
            t->size = typelayout(types, ntypes, t);
            if (t->size > (u32)GC_MAXSTRUCT) {
                failat(r, gat, SWASHM_LIMIT, "struct type too large");
                return ntypes;
            }
        }
    }
    return ntypes;
}

// The slot pattern of n values (M11, §11.8): at bits, the two words in
// front of a bitmap of more than one (CodeGc), then the bitmap, bit k set
// when slot k holds a traced value (vtgctraced), a v128 taking two
// untraced slots. Returns the words it fills, or with bits 0 counts
// them; 0 when no value is traced, which needs no pattern.
static i32 typebits(swashm_Module *m, ValType *vals, i32 n, u32 *bits)
{
    i32 slots  = 0;
    b32 traced = 0;
    for (i32 i = 0; i < n; i++) {
        traced |= vtgctraced(m, vals[i]);
        slots  += vtwidth(vals[i]);
    }
    if (!traced) {
        return 0;
    }
    i32 words = (slots + 31) / 32;
    i32 front = words>1 ? PAT_FRONT : 0;
    if (bits) {
        xset(bits, 0, (front + words)*(iz)sizeof(u32));
        for (i32 i = 0, k = 0; i < n; k += vtwidth(vals[i++])) {
            if (vtgctraced(m, vals[i])) {
                bits[front + (k>>5)] |= 1u << (k & 31);
                if (front) {
                    bits[k>>10] |= 1u << (k>>5 & 31);
                }
            }
        }
    }
    return front + words;
}

// The words of a pattern's bitmap that have a bit set, of one with more
// than a word (CodeGc).
static u64 patany(u32 *bits)
{
    return bits[-2] | (u64)bits[-1]<<32;
}

// The first slot at or after j that is traced among the n of a node or
// span with pattern pat, or n (j if that is past them). No loop: the
// slots before it cost a collection nothing.
static i32 patnext(swashm_Module *m, i32 pat, i32 j, i32 n)
{
    if (pat<0 || j>=n) {
        return j;
    }
    u32 *bits = m->refbits + pat;
    i32  i    = j/32;
    u32  w    = bits[i]>>(j%32);
    if (!w) {
        u64 any = 32*(i+1)<n ? patany(bits)>>i>>1 : 0;
        if (!any) {
            return n;
        }
        i += 1 + __builtin_ctzll(any);
        j  = 32*i;
        w  = j<n ? bits[i] : 0;
    }
    j = w ? j + __builtin_ctz(w) : n;
    return j<n ? j : n;
}

// How many of a node's first n slots, n at least 1, its last traced one
// among them ends: 0 if its pattern pat has none there.
static i32 patlen(swashm_Module *m, i32 pat, i32 n)
{
    if (pat < 0) {
        return n;
    }
    u32 *bits = m->refbits + pat;
    i32  i    = (n - 1)/32;
    u32  w    = bits[i]<<(31 - (n - 1)%32);     // slot n - 1 on top
    if (!w && i) {
        u64 any = patany(bits) & (((u64)1<<i) - 1);
        if (!any) {
            return 0;
        }
        i = 63 - __builtin_clzll(any);
        n = 32*(i + 1);
        w = bits[i];
    }
    return w ? n - __builtin_clz(w) : 0;
}

// A GC module's patterns (M11, §11.8): per type, m->typepats[2i] and
// [2i+1], its params' and its results' bitmap in m->refbits, -1 when
// none of them is traced (so -1 for every struct and array type). Types
// equivalent to an earlier one (canon) share its patterns. A struct or
// array type sets m->gcrecords.
static i32 typepatterns(Loader *ld)
{
    swashm_Module *m = ld->m;
    iz             n = 0;      // words, fewer than input bytes
    for (i32 i = 0; i < m->ntypes; i++) {
        DefType *t = m->types + i;
        if (t->kind==DT_FUNC && t->canon==i) {
            n += typebits(m, t->vals, t->nparams, 0);
            n += typebits(m, t->vals+t->nparams, t->nresults, 0);
        }
    }
    i32 *pats = m->ntypes ? make<i32>(ld->perm, 2*(iz)m->ntypes) : 0;
    u32 *bits = n ? make<u32>(ld->perm, n) : 0;
    if ((m->ntypes && !pats) || (n && !bits)) {
        fail(&ld->err, SWASHM_OOM, "out of memory");
        return 0;
    }
    m->typepats = pats;
    m->refbits  = bits;
    m->nrefbits = (i32)n;
    i32 used = 0;
    for (i32 i = 0; i < m->ntypes; i++) {
        DefType *t = m->types + i;
        if (t->kind != DT_FUNC) {
            pats[2*i] = pats[2*i+1] = -1;
            m->gcrecords = 1;               // the cage at instantiation
            continue;
        } else if (t->canon != i) {
            pats[2*i]   = pats[2*t->canon];
            pats[2*i+1] = pats[2*t->canon+1];
            continue;
        }
        for (i32 part = 0; part < 2; part++) {
            ValType *vals  = t->vals + (part ? t->nparams : 0);
            i32      nvals = part ? t->nresults : t->nparams;
            i32      words = typebits(m, vals, nvals, bits+used);
            i32      front = words>1 ? PAT_FRONT : 0;
            pats[2*i+part] = words ? used + front : -1;
            used += words;
        }
    }
    affirm(used == n);
    return 1;
}

// The type section under FUNCREFS. The group count doesn't say how many
// types there are, so a first pass over a copy of the reader counts
// them, with its own error, then the second decodes them into an array
// of exactly that many, and the groups get their canons, and under GC
// their patterns.
static i32 typegroups3(Loader *ld, Reader *r)
{
    swashm_Module *m       = ld->m;
    u8            *at      = r->beg;
    Err            e       = {};
    Reader         count   = *r;
    u32            ngroups = 0;
    count.err = &e;
    iz n = typerecs(ld, &count, 0, 0, 0, &ngroups);
    if (!e.status && (n>SWASHM_MAXTYPES || ngroups>SWASHM_MAXTYPES)) {
        failat(r, at, SWASHM_LIMIT, "too many types");
        return 0;
    }

    DefType *types = 0;
    if (n) {
        types = make<DefType>(ld->perm, n);
        if (!types) {
            fail(&ld->err, SWASHM_OOM, "out of memory");
            return 0;
        }
    }
    m->types  = types;
    m->ntypes = (i32)n;
    typerecs(ld, r, types, n, 1, &ngroups);
    if (r->err->status || !typecanon(ld)) {
        return 0;
    }
    return ld->features&SWASHM_F_GC ? typepatterns(ld) : 1;
}

// The type section's contents, from r, which may run past the section
// as the reference's stream does: m->types gets every function type, a
// singleton final group each in 2.0, with vals and sig, then canons.
// Under FUNCREFS, typegroups3's rec groups and sub types.
static i32 typegroups(Loader *ld, Reader *r)
{
    if (ld->features & SWASHM_F_FUNCREFS) {
        return typegroups3(ld, r);
    }
    swashm_Module *m  = ld->m;
    u8            *at = r->beg;
    u32            n  = readu32(r);
    if (r->err->status) {
        return 0;
    }
    if (n > (uz)(r->end - at)) {
        failat(r, at, SWASHM_MALFORMED, "length out of bounds");
        return 0;
    }

    // A function type takes at least 3 bytes: types past what the rest
    // of the input holds can't decode, so they are read into a spare
    iz cap = (r->end - r->beg) / 3;
    cap = (iz)n<cap ? (iz)n : cap;
    if (cap==(iz)n && n>SWASHM_MAXTYPES) {
        failat(r, at, SWASHM_LIMIT, "too many types");
        return 0;
    }
    DefType *types = 0;
    if (cap) {
        types = make<DefType>(ld->perm, cap);
        if (!types) {
            fail(&ld->err, SWASHM_OOM, "out of memory");
            return 0;
        }
    }
    m->types  = types;
    m->ntypes = (i32)n;

    DefType spare = {};
    for (u32 i = 0; i < n; i++) {
        DefType *t = (iz)i<cap ? types+i : &spare;
        *t = {};
        t->kind   = DT_FUNC;
        t->final  = 1;
        t->group  = (i32)i;
        t->ngroup = 1;
        t->super  = -1;
        t->canon  = (i32)i;

        u8 *tat  = r->beg;
        u32 form = readbyte(r);
        if (r->err->status) {
            return 0;
        } else if (form & 0x80) {
            failat(r, tat+1, SWASHM_MALFORMED,
                   "integer representation too long");
            return 0;
        } else if (form != 0x60) {
            failat(r, tat, SWASHM_MALFORMED, "malformed function type");
            return 0;
        }
        typefunc(ld, r, t, 1);
        if (r->err->status) {
            return 0;
        }
        if (--ld->work < 0) {
            failat(r, tat, SWASHM_LIMIT, "module too complex");
            return 0;
        }
    }
    affirm(cap == (iz)n);
    return typecanon(ld);
}


// The store's registry (§4.3)

// Region space taken after sizing, so it cannot fail, nor count toward
// OOM injection. Zeroed, 8-aligned.
static void *canontake(Arena *a, iz size)
{
    iz pad = -(uptr)a->beg & 7;
    affirm(size>=0 && pad<=a->end-a->beg && size<=a->end-a->beg-pad);
    byte *p = a->beg + pad;
    a->beg += pad + size;
    xset(p, 0, size);
    return p;
}

// The store's GC type table (M11, §11.8). Records are made with their
// types in canonnew, at offsets from GC_FIRSTREC: GT_INFO (GR_START,
// GR_STRUCT or GR_ARRAY, final in bit 7, depth in bits 8-15, GR_MUT),
// GT_SIZE (DefType.size: a struct's bytes, an array element's), GT_COUNT
// (a struct's fields, an array element's GK_ kind), GT_NTRACED, the
// display (each ancestor's record, its own last), then a struct's fields
// and the traced ones, each off << 4 | kind. An array whose element kind
// is traced (GK_ANY, GK_EXTERN, GK_EXN) has one traced entry, its first
// element's, GC_ARRAYHEADER << 4 | kind, and no field list. A record ends
// with its type's id (gccanon). The table is made with the box's record
// at GC_BOXREC (GC_HEADER + 8 bytes, its word at GC_HEADER), by the first
// record or canontab, and grows by doubling its power-of-two capacity,
// GC_TABSLACK zero words always past it (the handlers' masked reads). Old
// tables stay in the region: canonbytes and canonbound count every
// allocation, sized for the deepest display a declared supertype could
// give. A store past 2^28 words is LIMIT "module too complex", which
// canonfind reports at a module's first group (plan's first call), and
// registertype where it goes on.
enum { CANON_TABINIT = 64 };            // a new table's capacity, words

static b32 gktraced(u8 kind)
{
    return kind==GK_ANY || kind==GK_EXTERN || kind==GK_EXN;
}

static i32 canontraced(DefType *d)
{
    i32 n = 0;
    for (i32 i = 0; i < d->nparams; i++) {
        STEPS(1);
        n += gktraced(d->fields[i].kind);
    }
    return n;
}

// A record's words for d at a display depth.
static i64 canonrecwords(DefType *d, i64 depth)
{
    i64 n = GT_DISPLAY + depth + 1 + canontraced(d) + 1;
    return d->kind==DT_STRUCT ? n + d->nparams : n;
}

// The records' words of m's struct and array types, at most.
static i64 canontabwords(swashm_Module *m)
{
    i64 words = 0;
    for (i32 i = 0; i < m->ntypes; i++) {
        STEPS(1);
        DefType *d = m->types + i;
        if (d->kind != DT_FUNC) {
            words += canonrecwords(d, d->super<0 ? 0 : SWASHM_MAXSUBDEPTH);
        }
    }
    return words;
}

// Region bytes of one table allocation of cap words, alignment included.
static u64 canontabsize(i64 cap)
{
    return (u64)(cap + GC_TABSLACK)*sizeof(u32) + 8;
}

// The table's growth for m in s (0: a fresh store), every allocation
// counted: a GC module gets a table even without records (canontab).
// The table's growth in s for words more record words, and for a GC
// module (gc) its first allocation even with none.
static u64 canontabfor(swashm_Store *s, i64 words, b32 gc)
{
    if (!gc && !words) {
        return 0;
    }
    b32 fresh = !s || !s->gc.captab;
    i64 ntab  = fresh ? GC_FIRSTREC : s->gc.ntab;
    i64 cap   = fresh ? CANON_TABINIT : s->gc.captab;
    u64 bytes = fresh ? canontabsize(cap) : 0;
    while (ntab+words > cap) {
        cap  *= 2;
        bytes += canontabsize(cap);
    }
    return bytes;
}

static u64 canontabbytes(swashm_Store *s, swashm_Module *m)
{
    return canontabfor(s, canontabwords(m), gcmodule(m));
}

// Does s's table take n more words of records, a header naming one by
// its offset in 28 bits?
static b32 canontabfits(swashm_Store *s, i64 n)
{
    i64 ntab = s->gc.captab ? s->gc.ntab : GC_FIRSTREC;
    return ntab+n <= (i64)GC_TYPEMASK+1;
}

// canontabbytes' store-independent share (§3.8). A store's allocations
// have strictly increasing power-of-two capacities, so their words sum
// below twice the last's, which is below 4 x the words used, at least
// CANON_TABINIT; one module's records start at most 2 + bitlen(words)
// allocations, each with its slack.
static u64 canontabbound(swashm_Module *m)
{
    i64 words = canontabwords(m);
    if (!gcmodule(m) && !words) {
        return 0;
    }
    i64 n = 2;
    for (i64 w = words; w; w >>= 1) {
        n++;
    }
    return 2*canontabsize(CANON_TABINIT) + 16*(u64)(GC_FIRSTREC + words) +
           (u64)n*canontabsize(0);
}

// Room in s's table for n more words, making it with the box's record
// if it has none. The space is there (canonbytes).
static void canontabroom(swashm_Store *s, i64 n)
{
    GcHeap *h     = &s->gc;
    b32     fresh = !h->captab;
    i64     ntab  = fresh ? GC_FIRSTREC : h->ntab;
    i64     cap   = fresh ? CANON_TABINIT : h->captab;
    if (!fresh && ntab+n<=cap) {
        return;
    }
    while (ntab+n > cap) {
        cap *= 2;
    }
    affirm(ntab+n <= (i64)GC_TYPEMASK+1);
    u32 *tab = (u32 *)canontake(&s->region, (iz)(canontabsize(cap) - 8));
    if (fresh) {
        u32 *box = tab + GC_BOXREC;     // one untraced 8-byte host word
        box[GT_INFO]    = (u32)GR_START | GR_BOX | 1u<<7;
        box[GT_SIZE]    = GC_HEADER + 8;
        box[GT_COUNT]   = 1;
        box[GT_NTRACED] = 0;
        box[GT_DISPLAY] = GC_BOXREC;
        box[GT_DISPLAY+1] = (u32)GC_HEADER<<4 | GK_I64;
    } else {
        xcpy(tab, h->view.tab, h->ntab*(iz)sizeof(u32));
    }
    h->view.tab     = tab;
    h->view.tabmask = (u32)(cap - 1);
    h->captab       = (i32)cap;
    h->ntab         = (i32)ntab;
}

// The table of a store whose first GC module has no struct or array
// type, for the box (gcinit's caller): a no-op once it exists.
static void canontab(swashm_Store *s)
{
    canontabroom(s, 0);
}

// t's record, from its module type d, its ancestors' records made.
static u32 canonrecord(swashm_Store *s, CanonType *t, DefType *d)
{
    i64 words = canonrecwords(d, t->depth);
    canontabroom(s, words);
    GcHeap *h = &s->gc;
    u32     r = (u32)h->ntab;
    u32    *p = h->view.tab + r;
    i32     n = d->nparams;
    p[GT_INFO]    = (u32)GR_START |
                    (d->kind==DT_STRUCT ? GR_STRUCT : GR_ARRAY) |
                    (u32)t->final<<7 | (u32)t->depth<<8 |
                    (d->kind==DT_ARRAY && d->fields[0].mut ? (u32)GR_MUT : 0u);
    p[GT_SIZE]    = d->size;
    p[GT_COUNT]   = d->kind==DT_STRUCT ? (u32)n : d->fields[0].kind;
    p[GT_NTRACED] = (u32)canontraced(d);
    p += GT_DISPLAY;
    for (i32 k = 0; k < t->depth; k++) {
        *p++ = t->supers[k]->gcrec;
    }
    *p++ = r;
    for (i32 i = 0; d->kind==DT_STRUCT && i<n; i++) {
        STEPS(1);
        *p++ = d->fields[i].off<<4 | d->fields[i].kind;
    }
    for (i32 i = 0; i < n; i++) {
        STEPS(1);
        FieldType *f = d->fields + i;
        if (gktraced(f->kind)) {
            u32 off = d->kind==DT_STRUCT ? f->off : (u32)GC_ARRAYHEADER;
            *p++ = off<<4 | f->kind;
            h->exnfields |= f->kind == GK_EXN;
        }
    }
    *p++ = t->id;
    affirm(p == h->view.tab+r+words);
    h->ntab += (i32)words;
    return r;
}

struct CanonForm {              // a rec group to find, add or intern
    swashm_Module *m;           // a module's group m->types[g .. g+n),
    i32            g, n;        //   or 0 for a host type
    CanonType    **map;         // canonical types of the module's earlier
                                //   groups, or 0
    DefType       *host;        // a host type: counts, kind, final
    u64           *vals;        // the host type's canonical values
};

static CanonForm canonmodule(swashm_Module *m, i32 group, CanonType **map)
{
    CanonForm f = {};
    f.m   = m;
    f.g   = group;
    f.n   = m->types[group].ngroup;
    f.map = map;
    return f;
}

static DefType *canondef(CanonForm *f, i32 k)
{
    return f->m ? f->m->types+f->g+k : f->host;
}

// Value i of type k in canonical form: an inside reference by position,
// an outside one by the canonical id, or 0 if there is no map for it. A
// field's storage type has CV_MUT when the field is mutable (M11).
static u64 canonval(CanonForm *f, i32 k, i32 i)
{
    if (!f->m) {
        return f->vals[i];
    }
    DefType *d   = f->m->types + f->g + k;
    ValType  t   = 0;
    u64      low = 0;
    if (d->kind == DT_FUNC) {
        t   = d->vals[i];
        low = cvlow(t);
    } else {
        t   = d->fields[i].type;
        low = cvlow(t) | (d->fields[i].mut ? (u64)CV_MUT : 0);
    }
    if ((t & 0xff) != VT_CONCRETE) {
        return low;
    }
    i32 j = vtindex(t);
    if (j>=f->g && j<f->g+f->n) {
        return low | CV_REC | (u64)(j - f->g)<<CV_INDEX;
    }
    if (!f->map || !f->map[j]) {
        return 0;
    }
    return low | (u64)f->map[j]->id<<CV_INDEX;
}

// Type k's declared supertype in the same form: 0 for none, ~0 if there
// is no map for it.
static u64 canonsuperof(CanonForm *f, i32 k)
{
    i32 s = canondef(f, k)->super;
    if (s < 0) {
        return 0;
    } else if (s>=f->g && s<f->g+f->n) {
        return 1 | CV_REC | (u64)(s - f->g)<<CV_INDEX;
    } else if (!f->map || !f->map[s]) {
        return ~0ull;
    }
    return 1 | (u64)f->map[s]->id<<CV_INDEX;
}

// A registered type's declared supertype, in that form.
static u64 canonsuper(CanonType *t)
{
    if (!t->depth) {
        return 0;
    }
    CanonType *p = t->supers[t->depth-1];
    if (p->group == t->group) {
        return 1 | CV_REC | (u64)(u32)p->ingroup<<CV_INDEX;
    }
    return 1 | (u64)p->id<<CV_INDEX;
}

struct CanonHash {
    u64 hash;
    b32 ok;                     // every reference resolved
};

// The hash of the whole group, not ok if a reference can't be resolved.
static CanonHash canonhash(CanonForm *f)
{
    CanonHash r = {};
    WordHash  h = hashinit(0x200);
    hashword(&h, (u64)f->n);
    for (i32 k = 0; k < f->n; k++) {
        STEPS(1);
        DefType *d = canondef(f, k);
        u64      s = canonsuperof(f, k);
        if (s == ~0ull) {
            return r;
        }
        hashword(&h, d->kind | (u64)d->final<<8);
        hashword(&h, s);
        hashword(&h, (u32)d->nparams | (u64)(u32)d->nresults<<32);
        for (i32 i = 0; i < d->nparams+d->nresults; i++) {
            STEPS(1);
            u64 cv = canonval(f, k, i);
            if (!cv) {
                return r;
            }
            hashword(&h, cv);
        }
    }
    r.hash = hashdone(&h);
    r.ok   = 1;
    return r;
}

// Is the registered group led by c the form? Its members are byid[c->id
// + k] while their group is c, which also finds its size. Charges a unit
// per type and per value compared.
static b32 canonequal(swashm_Store *s, CanonType *c, CanonForm *f,
                      i64 *budget)
{
    for (i32 k = 0;; k++) {
        STEPS(1);
        u32  id   = c->id + (u32)k;
        b32  more = id<(u32)s->ntypes && s->byid[id]->group==c;
        if (k == f->n) {
            return !more;
        } else if (!more) {
            return 0;
        }
        if (--*budget < 0) {
            return 0;
        }
        CanonType *t = s->byid[id];
        DefType   *d = canondef(f, k);
        if (t->kind!=d->kind || t->final!=d->final ||
            t->nparams!=d->nparams || t->nresults!=d->nresults ||
            canonsuper(t)!=canonsuperof(f, k)) {
            return 0;
        }
        for (i32 i = 0; i < t->nparams+t->nresults; i++) {
            STEPS(1);
            *budget -= 1;
            if (t->vals[i] != canonval(f, k, i)) {
                return 0;
            }
        }
    }
}

// The registry slot of the form: its group if registered, else the empty
// slot where it would go, a child or the end of its hash's chain. A unit
// per group visited from *budget, and canonequal's; 0 once spent. Two
// hashes part within 32 digits, so a lookup passes at most 32 groups of
// other hashes, then the chain of its own, which only collisions grow.
static CanonType **canonslot(swashm_Store *s, CanonForm *f, u64 hash,
                             i64 *budget)
{
    CanonType **slot = &s->registry;
    for (u64 key = hash; *slot;) {
        STEPS(1);
        if (--*budget < 0) {
            return 0;
        }
        CanonType *c = *slot;
        if (c->hash != hash) {
            slot = c->child + (key>>62);
            key <<= 2;
        } else if (canonequal(s, c, f, budget)) {
            return slot;
        } else if (*budget < 0) {
            return 0;
        } else {
            slot = &c->same;
        }
    }
    return slot;
}

// Where a new group of this hash goes: second in its hash's chain, or
// the empty child, so 33 steps at most, with no budget to charge.
static CanonType **canonplace(swashm_Store *s, u64 hash)
{
    CanonType **slot = &s->registry;
    for (u64 key = hash; *slot; key <<= 2) {
        STEPS(1);
        if ((*slot)->hash == hash) {
            return &(*slot)->same;
        }
        slot = (*slot)->child + (key>>62);
    }
    return slot;
}

static CanonType *canonfind(swashm_Store *s, swashm_Module *m, i32 group,
                            CanonType **map, i64 *budget)
{
    if (!group && !canontabfits(s, canontabwords(m))) {
        *budget = -1;                   // LIMIT "module too complex"
        return 0;
    }
    CanonForm f = canonmodule(m, group, map);
    CanonHash h = canonhash(&f);
    if (!h.ok) {
        return 0;
    }
    CanonType **slot = canonslot(s, &f, h.hash, budget);
    return slot ? *slot : 0;
}

// Byte sizes of what canonnew takes, each with alignment slack.
static iz canonsize(i32 ntypes, i32 nvals, i32 displays)
{
    return ntypes*((iz)sizeof(CanonType) + 8) +
           displays*(iz)sizeof(CanonType *) + ntypes*8 +
           3*nvals*(iz)sizeof(u64) + 3*ntypes*8;
}

// byid's growth when n more types arrive: canonnew's doubling, every
// array it would allocate counted.
static iz canongrowth(i32 ntypes, i32 cap, i64 n)
{
    iz bytes = 0;
    for (i64 want = ntypes + n; want > cap;) {
        cap = cap ? 2*cap : 16;
        bytes += cap*(iz)sizeof(CanonType *) + 8;
    }
    return bytes;
}

// canonnew's space for every type of m, each counted as new, without
// the registry's growth.
static i64 canonsizes(swashm_Module *m)
{
    i64 bytes = 0;
    for (i32 i = 0; i < m->ntypes; i++) {
        STEPS(1);
        DefType *t = m->types + i;
        i32 displays = t->super<0 ? 1 : SWASHM_MAXSUBDEPTH+1;
        bytes += canonsize(1, t->nparams+t->nresults, displays);
    }
    return bytes;
}

static iz canonbytes(swashm_Store *s, swashm_Module *m)
{
    if (!m) {
        return 0;
    }
    i32 ntypes = s ? s->ntypes   : 0;
    i32 cap    = s ? s->captypes : 0;
    u64 grow   = (u64)canongrowth(ntypes, cap, m->ntypes);
    return satsize((u64)canonsizes(m) + grow + canontabbytes(s, m));
}

// The registry's share of a store-independent bound (§3.8): canonbytes'
// per-type space, and byid's growth amortized at 4 entries per type,
// which with swashm_storebytes' slack covers byid's whole history; the
// GC type table's likewise (canontabbound).
static iz canonbound(swashm_Module *m)
{
    u64 grow = 4*sizeof(CanonType *)*(u64)m->ntypes;
    return satsize((u64)canonsizes(m) + grow + canontabbound(m));
}

// The same for one canonhost of nvals values: its type, byid's amortized
// growth, and the values it borrows at the region's back.
static iz canonhostbytes(i32 nvals)
{
    return canonsize(1, nvals, 1) + 4*(iz)sizeof(CanonType *) +
           nvals*(iz)sizeof(u64) + 8;
}

// Count a function type's traced values, and list its traced parameters'
// slots (CV_SLOT), the exnrefs' first: one that comes after others takes
// the place of the first of them, which goes to the end.
static void canontraced(swashm_Store *s, CanonType *t)
{
    t->ptraced = t->pexns = 0;
    t->rtraced = 0;
    for (i32 i = 0, k = 0; t->kind==DT_FUNC && i<t->nparams+t->nresults; i++) {
        STEPS(1);
        u64 cv     = t->cvs[i];
        b32 traced = cvgctraced(s, cv);
        if (i >= t->nparams) {
            t->rtraced += traced;
        } else if (traced && cvtraced(cv)) {
            cvsetslot(t->cvs + t->ptraced++, cvslot(t->cvs[t->pexns]));
            cvsetslot(t->cvs + t->pexns++, k);
        } else if (traced) {
            cvsetslot(t->cvs + t->ptraced++, k);
        }
        k += (cv & 0xff)==VT_V128 ? 2 : 1;
    }
}

// Register the form's group at slot, an empty one from canonslot or one
// from canonplace, with ids from s->ntypes. The space is there.
static CanonType *canonnew(swashm_Store *s, CanonForm *f, u64 hash,
                           CanonType **slot)
{
    Arena *a = &s->region;
    i32    n = f->n;
    if (s->ntypes+n > s->captypes) {
        i32 cap = s->captypes;
        while (s->ntypes+n > cap) {
            cap = cap ? 2*cap : 16;
        }
        CanonType **byid = (CanonType **)canontake(a, cap*(iz)sizeof(*byid));
        xcpy(byid, s->byid, s->ntypes*(iz)sizeof(*byid));
        s->byid     = byid;
        s->captypes = cap;
    }

    CanonType *c     = (CanonType *)canontake(a, n*(iz)sizeof(CanonType));
    u32        first = (u32)s->ntypes;
    for (i32 k = 0; k < n; k++) {
        CanonType *t  = c + k;
        DefType   *d  = canondef(f, k);
        i32        nv = d->nparams + d->nresults;
        t->magic    = M_TYPE;
        t->id       = first + (u32)k;
        t->kind     = d->kind;
        t->final    = d->final;
        t->group    = c;
        t->ingroup  = k;
        t->index    = f->m ? f->g+k : -1;
        t->nparams  = d->nparams;
        t->nresults = d->nresults;
        t->hash     = hash;
        t->store    = s;

        // The display: the parent's, then this type (3.0 subtypes)
        CanonType *parent = 0;
        if (d->super >= 0) {
            i32 sup = d->super;
            parent = sup>=f->g && sup<f->g+n ? c+(sup - f->g) : f->map[sup];
        }
        t->depth  = parent ? (u16)(parent->depth + 1) : 0;
        t->supers = (CanonType **)canontake(a, (t->depth+1)*(iz)sizeof(c));
        if (parent) {
            xcpy(t->supers, parent->supers, t->depth*(iz)sizeof(c));
        }
        t->supers[t->depth] = t;

        t->vals = (u64 *)canontake(a, nv*(iz)sizeof(u64));
        t->cvs  = (u64 *)canontake(a, nv*(iz)sizeof(u64));
        t->sig  = (swashm_Type *)canontake(a, nv*(iz)sizeof(swashm_Type));
        for (i32 i = 0; i < nv; i++) {
            STEPS(1);
            u64 cv = canonval(f, k, i);
            t->vals[i] = cv;
            if (cv & CV_REC) {              // in the group: its id
                cv = (cv & ~(u64)CV_REC & 0xffffffff) |
                     (u64)(first + (u32)(cv>>CV_INDEX))<<CV_INDEX;
            }
            t->cvs[i] = cv & ~(u64)CV_MUT;
            t->sig[i] = cvpublic(t->cvs[i]);
            i32 width = vtwidth((u32)cv);
            u32 code  = (u32)(cv & 0xff);
            if (t->kind != DT_FUNC) {
                // fields: no slots
            } else if (i < t->nparams) {
                t->pslots += width;
                t->funcparams |= code==HT_FUNC || code==HT_NOFUNC ||
                                 code==VT_CONCRETE;
            } else {
                t->rslots += width;
            }
        }
        if (t->kind != DT_FUNC) {
            t->gcrec = canonrecord(s, t, d);
        }
        s->byid[first+(u32)k] = t;
    }
    s->ntypes += n;
    for (i32 k = 0; k < n; k++) {       // now that byid has the whole group
        canontraced(s, c + k);
    }
    c->same = *slot;
    *slot = c;
    return c;
}

// The group's types with no second lookup: the map's if canonfind found
// the group, else an earlier equal group's (its canon) if m has one,
// else registered now.
static CanonType *canonadd(swashm_Store *s, swashm_Module *m, i32 group,
                           CanonType **map)
{
    i32 n = m->types[group].ngroup;
    if (map[group]) {
        return map[group];
    } else if (m->types[group].canon != group) {
        for (i32 k = 0; k < n; k++) {
            map[group+k] = map[m->types[group+k].canon];
        }
        return map[group];
    }
    CanonForm f = canonmodule(m, group, map);
    CanonHash h = canonhash(&f);
    affirm(h.ok);
#ifdef SWASHM_TEST
    STEPMARK(steps);
    i64         budget = 1<<30;
    CanonType **found  = canonslot(s, &f, h.hash, &budget);
    affirm(found && !*found);           // canonfind looked first
    STEPMOVE(steps, host);
#endif
    CanonType *c = canonnew(s, &f, h.hash, canonplace(s, h.hash));
    for (i32 k = 0; k < n; k++) {
        map[group+k] = s->byid[c->id+(u32)k];
    }
    return c;
}

static CanonType *canonhost(swashm_Store *s, swashm_Type *params, i32 np,
                            swashm_Type *results, i32 nr)
{
    if (!s || s->magic!=M_STORE || np<0 || nr<0 ||
        np>SWASHM_MAXPARAMS || nr>SWASHM_MAXRESULTS ||
        (np && !params) || (nr && !results)) {
        return 0;
    }

    // The canonical values, briefly at the region's back
    Arena *a   = &s->region;
    byte  *end = a->end;
    i32    nv  = np + nr;
    u64   *vals = nv ? makeback<u64>(a, nv) : 0;
    if (nv && !vals) {
        return 0;
    }
    for (i32 i = 0; i < nv; i++) {
        vals[i] = cvcheck(s, i<np ? params[i] : results[i-np]);
        if (!vals[i]) {
            a->end = end;
            return 0;
        }
    }

    DefType d = {};
    d.kind     = DT_FUNC;
    d.final    = 1;
    d.ngroup   = 1;
    d.super    = -1;
    d.nparams  = np;
    d.nresults = nr;
    CanonForm f = {};
    f.n    = 1;
    f.host = &d;
    f.vals = vals;
    u64         h      = canonhash(&f).hash;
    i64         budget = 1<<16;
    CanonType **slot   = canonslot(s, &f, h, &budget);
    CanonType  *c      = slot ? *slot : 0;
    if (slot && !c) {
        iz need = canonsize(1, nv, 1) +
                  canongrowth(s->ntypes, s->captypes, 1);
        if (need<=a->end-a->beg && !failpoint()) {
            c = canonnew(s, &f, h, slot);   // the front stays below vals
        }
    }
    a->end = end;
    return c;
}


// 3.0's type decoders (M9, §11.6)

// The abstract heap type of a code byte as (ref null ht), or 0 if the
// features have none. Every code but exn and noexn is a FUNCREFS type,
// the GC ones included, which are refused once decoded (gcheap).
static ValType heapcode(u32 b, u32 features)
{
    b32 refs = features & SWASHM_F_FUNCREFS;
    switch (b) {
    case HT_FUNC:
    case HT_EXTERN:
        return features&SWASHM_F_POSTMVP ? b|VT_NULLABLE : 0;
    case HT_EXN:
    case HT_NOEXN:
        return features&SWASHM_F_EXCEPTIONS ? b|VT_NULLABLE : 0;
    case HT_NOFUNC:
    case HT_NOEXTERN:
    case HT_ANY:
    case HT_EQ:
    case HT_I31:
    case HT_STRUCT:
    case HT_ARRAY:
    case HT_NONE:
        return refs ? b|VT_NULLABLE : 0;
    }
    return 0;
}

// A decoded heap type at at, or LIMIT "unsupported feature: gc" for the
// GC hierarchy's, which swashm does not implement (§5.6).
static ValType gcheap(Reader *r, u8 *at, ValType t, u32 features)
{
    switch (t & 0xff) {
    case HT_ANY:
    case HT_EQ:
    case HT_I31:
    case HT_STRUCT:
    case HT_ARRAY:
    case HT_NONE:
        if (!(features & SWASHM_F_GC)) {
            return failat(r, at, SWASHM_LIMIT, "unsupported feature: gc");
        }
    }
    return t;
}

// The reference's heaptype: a type index, a non-negative s33 that is
// non-negative as an i32 too, else an s7 code, whose error is reported.
static ValType readheaptype(Reader *r, u32 features)
{
    if (r->err->status) {
        r->beg = r->end;
        return 0;
    }
    u8 *at = r->beg;
    if (features & SWASHM_F_FUNCREFS) {
        Err    e = {};
        Reader s = *r;
        s.err = &e;
        i64 x = reads33(&s);
        if (!e.status && x>=0 && x<=0x7fffffff) {
            r->beg = s.beg;
            return vtref((u32)x, 1);
        }
    }
    u32 b = readbyte(r);
    if (r->err->status) {
        return 0;
    } else if (b & 0x80) {
        return failat(r, at+1, SWASHM_MALFORMED,
                      "integer representation too long");
    }
    ValType t = heapcode(b, features);
    if (!t) {
        return failat(r, at, SWASHM_MALFORMED, "malformed heap type");
    }
    return gcheap(r, at, t, features);
}

// The reference's reftype: an s7 code, the shorthand for a nullable
// abstract type, or 0x64 (ref ht) or 0x63 (ref null ht).
static ValType readreftype(Reader *r, u32 features)
{
    u8 *at = r->beg;
    u32 b  = readbyte(r);
    if (r->err->status) {
        return 0;
    } else if (b & 0x80) {
        return failat(r, at+1, SWASHM_MALFORMED,
                      "integer representation too long");
    } else if ((b==0x63 || b==0x64) && (features & SWASHM_F_FUNCREFS)) {
        ValType t = readheaptype(r, features);
        return b==0x64 ? t & ~(u32)VT_NULLABLE : t;
    }
    ValType t = heapcode(b, features);
    if (!t) {
        return failat(r, at, SWASHM_MALFORMED, "malformed reference type");
    }
    return gcheap(r, at, t, features);
}

// The reference's valtype: a number type, a vector type, then a
// reference type, the last alternative, whose error is reported.
static ValType readvaltype(Reader *r, u32 features)
{
    if (!r->err->status && r->beg<r->end) {
        u32 b = *r->beg;
        switch (b) {
        case VT_I32:
        case VT_I64:
        case VT_F32:
        case VT_F64:
            r->beg++;
            return b;
        case VT_V128:
            if (features & SWASHM_F_SIMD) {
                r->beg++;
                return b;
            }
        }
    }
    return readreftype(r, features);
}

// Canonical subtyping in s (§8.2): as vtsub, with concrete types by the
// display. An id s doesn't hold matches only itself.
static b32 cvsub(swashm_Store *s, u64 a, u64 b)
{
    if (a == b) {
        return 1;
    }
    u32 ha = (u32)a & 0xff;
    u32 hb = (u32)b & 0xff;
    if (!vtisref(ha) || !vtisref(hb)) {
        return 0;
    } else if ((a & VT_NULLABLE) && !(b & VT_NULLABLE)) {
        return 0;
    }
    CanonType *ta = cvtype(s, a);
    CanonType *tb = cvtype(s, b);
    if (ha==VT_CONCRETE && hb==VT_CONCRETE) {
        return ta && tb && canonsub(ta, tb);
    } else if (ha == VT_CONCRETE) {
        return htabove(ta ? ta->kind : -1, hb);
    } else if (hb == VT_CONCRETE) {
        return htbelow(ha, tb ? tb->kind : -1);
    }
    return htsub(ha, hb);
}
