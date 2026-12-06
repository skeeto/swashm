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
// The store's registry is a 4-ary hash trie of rec groups (§4.3). A
// group's CanonTypes are contiguous with contiguous ids, and its first
// type is the trie node. canonfind, canonadd and canonhost hash and
// compare one canonical form (CanonForm), so a host type and a module's
// singleton final group of the same signature are one CanonType, and
// call_indirect and import matching compare pointers. canonadd takes
// space without failpoint(), since instantiate sized it with canonbytes
// and checked it in one comparison (§8.1). canonfind resolves no outside
// reference, having no map: such groups are reported absent, and
// canonadd, which has the map, finds them if they are there (3.0, M9).
// Owner: M1 reader, then M9 types.
//
// This is free and unencumbered software released into the public domain.


// Subtyping (§4.1)

// The kind of module type a concrete type names, or -1.
static i32 vtkind(swashm_Module *m, ValType t)
{
    i32 i = vtindex(t);
    return m && i<m->ntypes ? m->types[i].kind : -1;
}

// Concrete a <: b: equal canons, or b up a's declared supertypes (3.0).
static b32 vtconcrete(swashm_Module *m, ValType a, ValType b)
{
    i32 i = vtindex(a);
    i32 j = vtindex(b);
    if (!m || i>=m->ntypes || j>=m->ntypes) {
        return i == j;
    }
    i32 want = m->types[j].canon;
    for (i32 n = 0; i>=0 && i<m->ntypes && n<=SWASHM_MAXSUBDEPTH; n++) {
        if (m->types[i].canon == want) {
            return 1;
        }
        i = m->types[i].super;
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
        i32 kind = vtkind(m, a);
        switch (hb) {
        case HT_FUNC:   return kind == DT_FUNC;
        case HT_ANY:
        case HT_EQ:     return kind==DT_STRUCT || kind==DT_ARRAY;
        case HT_STRUCT: return kind == DT_STRUCT;
        case HT_ARRAY:  return kind == DT_ARRAY;
        }
        return 0;
    } else if (hb == VT_CONCRETE) {
        i32 kind = vtkind(m, b);
        return (ha==HT_NOFUNC && kind==DT_FUNC) ||
               (ha==HT_NONE   && (kind==DT_STRUCT || kind==DT_ARRAY));
    }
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

// A host's type in a store: in M1 the 2.0 types alone, since 3.0's
// references wait for their milestones (M9, M10).
static u64 cvcheck(swashm_Store *, swashm_Type t)
{
    switch (t) {
    case SWASHM_I32:
    case SWASHM_I64:
    case SWASHM_F32:
    case SWASHM_F64:
    case SWASHM_V128:      return t;
    case SWASHM_FUNCREF:   return VT_FUNCREF;
    case SWASHM_EXTERNREF: return VT_EXTERNREF;
    }
    return 0;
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

static u64 typemix(u64 h, u64 w)
{
    return (h ^ w) * 1111111111111111111u;
}

// A value type as the reference reads one: a 1-byte s7, so a byte with
// its top bit set is "integer representation too long", and an unknown
// type is the last alternative's error (BV §1.5).
static ValType typeval(Loader *ld, Reader *r)
{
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

// A function type's two result types, after its 0x60. Its vals are
// contiguous, params then results, since nothing else takes perm while
// they are read.
static void typefunc(Loader *ld, Reader *r, DefType *t)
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
        if (n) {
            vals = make<ValType>(ld->perm, n);
            if (!vals) {
                fail(&ld->err, SWASHM_OOM, "out of memory");
                return;
            }
        }
        if (!part) {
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
    if (n && !r->err->status) {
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

static u64 typehash(swashm_Module *m, i32 g)
{
    i32 n = m->types[g].ngroup;
    u64 h = typemix(0x100, (u64)n);
    for (i32 k = 0; k < n; k++) {
        DefType *t = m->types + g + k;
        h = typemix(h, t->kind | (u64)t->final<<8);
        h = typemix(h, typesuper(m, g, t->super));
        h = typemix(h, (u32)t->nparams | (u64)(u32)t->nresults<<32);
        for (i32 i = 0; i < t->nparams+t->nresults; i++) {
            h = typemix(h, typeform(m, g, t->vals[i]));
        }
    }
    return h;
}

// Are the groups at a and b equivalent? Charges a work unit per value.
static b32 typeequal(Loader *ld, i32 a, i32 b)
{
    swashm_Module *m = ld->m;
    i32 n = m->types[a].ngroup;
    if (m->types[b].ngroup != n) {
        return 0;
    }
    for (i32 k = 0; k < n; k++) {
        DefType *x = m->types + a + k;
        DefType *y = m->types + b + k;
        if (x->kind!=y->kind || x->final!=y->final ||
            x->nparams!=y->nparams || x->nresults!=y->nresults ||
            typesuper(m, a, x->super)!=typesuper(m, b, y->super)) {
            return 0;
        }
        for (i32 i = 0; i < x->nparams+x->nresults; i++) {
            ld->work--;
            if (typeform(m, a, x->vals[i]) != typeform(m, b, y->vals[i])) {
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
// one's indexes. The trie is transient at perm's front.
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
    i32 root = 0;
    for (i32 g = 0; g < n; g += m->types[g].ngroup) {
        u64  h     = typehash(m, g);
        i32 *slot  = &root;
        i32  found = -1;
        nodes[g].hash = h;
        for (u64 key = h; *slot; key <<= 2) {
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
        if (found < 0) {
            *slot = g + 1;
        }
        if (ld->work < 0) {
            fail(&ld->err, SWASHM_LIMIT, "module too complex");
            break;
        }
    }
#ifdef SWASHM_TEST
    // The peak: perm's bound (§5.5), measured from the Module, which is
    // perm's first allocation
    affirm(ld->perm->beg - (byte *)m <= (iz)SWASHM_LOAD_PERM_PER_BYTE*ld->len + SWASHM_LOAD_PERM_FIXED);
#endif
    ld->perm->beg = mark;
    return !ld->err.status;
}

// The type section's contents, from r, which may run past the section
// as the reference's stream does: m->types gets every function type, a
// singleton final group each in 2.0, with vals and sig, then canons.
static i32 typegroups(Loader *ld, Reader *r)
{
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
        typefunc(ld, r, t);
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
// an outside one by the canonical id, or 0 if there is no map for it.
static u64 canonval(CanonForm *f, i32 k, i32 i)
{
    if (!f->m) {
        return f->vals[i];
    }
    ValType t   = f->m->types[f->g+k].vals[i];
    u64     low = cvlow(t);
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
    u64       h = typemix(0x200, (u64)f->n);
    for (i32 k = 0; k < f->n; k++) {
        DefType *d = canondef(f, k);
        u64      s = canonsuperof(f, k);
        if (s == ~0ull) {
            return r;
        }
        h = typemix(h, d->kind | (u64)d->final<<8);
        h = typemix(h, s);
        h = typemix(h, (u32)d->nparams | (u64)(u32)d->nresults<<32);
        for (i32 i = 0; i < d->nparams+d->nresults; i++) {
            u64 cv = canonval(f, k, i);
            if (!cv) {
                return r;
            }
            h = typemix(h, cv);
        }
    }
    r.hash = h;
    r.ok   = 1;
    return r;
}

// Is the registered group led by c the form? Its members are byid[c->id
// + k] while their group is c, which also finds its size. Charges a unit
// per value compared.
static b32 canonequal(swashm_Store *s, CanonType *c, CanonForm *f,
                      i64 *budget)
{
    for (i32 k = 0;; k++) {
        u32  id   = c->id + (u32)k;
        b32  more = id<(u32)s->ntypes && s->byid[id]->group==c;
        if (k == f->n) {
            return !more;
        } else if (!more) {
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
            *budget -= 1;
            if (t->vals[i] != canonval(f, k, i)) {
                return 0;
            }
        }
    }
}

// The registry slot of the form: its group if registered, else the empty
// child where it would go. A unit per probe from *budget; 0 once spent.
static CanonType **canonslot(swashm_Store *s, CanonForm *f, u64 hash,
                             i64 *budget)
{
    CanonType **slot = &s->registry;
    for (u64 key = hash; *slot; key <<= 2) {
        if (--*budget < 0) {
            return 0;
        }
        CanonType *c = *slot;
        if (c->hash==hash && canonequal(s, c, f, budget)) {
            return slot;
        } else if (*budget < 0) {
            return 0;
        }
        slot = c->child + (key>>62);
    }
    return slot;
}

static CanonType *canonfind(swashm_Store *s, swashm_Module *m, i32 group,
                            i64 *budget)
{
    CanonForm f = canonmodule(m, group, 0);
    CanonHash h = canonhash(&f);
    if (!h.ok) {
        return 0;
    }
    CanonType **slot = canonslot(s, &f, h.hash, budget);
    return slot ? *slot : 0;
}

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

// Byte sizes of what canonnew takes, each with alignment slack.
static iz canonsize(i32 ntypes, i32 nvals, i32 displays)
{
    return ntypes*((iz)sizeof(CanonType) + 8) +
           displays*(iz)sizeof(CanonType *) + ntypes*8 +
           2*nvals*(iz)sizeof(u64) + 2*ntypes*8;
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

static iz canonbytes(swashm_Store *s, swashm_Module *m)
{
    if (!m) {
        return 0;
    }
    iz bytes = 0;
    for (i32 i = 0; i < m->ntypes; i++) {
        DefType *t = m->types + i;
        i32 displays = t->super<0 ? 1 : SWASHM_MAXSUBDEPTH+1;
        bytes += canonsize(1, t->nparams+t->nresults, displays);
    }
    i32 ntypes = s ? s->ntypes   : 0;
    i32 cap    = s ? s->captypes : 0;
    return bytes + canongrowth(ntypes, cap, m->ntypes);
}

// Register the form's group at slot, the empty child canonslot found,
// with ids from s->ntypes. The space is there.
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
        t->sig  = (swashm_Type *)canontake(a, nv*(iz)sizeof(swashm_Type));
        for (i32 i = 0; i < nv; i++) {
            u64 cv = canonval(f, k, i);
            t->vals[i] = cv;
            if (cv & CV_REC) {              // in the group: its id
                cv = (cv & ~(u64)CV_REC & 0xffffffff) |
                     (u64)(first + (u32)(cv>>CV_INDEX))<<CV_INDEX;
            }
            t->sig[i] = cvpublic(cv);
            i32 width = vtwidth((u32)cv);
            if (i < t->nparams) {
                t->pslots += width;
            } else {
                t->rslots += width;
            }
        }
        s->byid[first+(u32)k] = t;
    }
    s->ntypes += n;
    *slot = c;
    return c;
}

static CanonType *canonadd(swashm_Store *s, swashm_Module *m, i32 group,
                           CanonType **map)
{
    CanonForm f = canonmodule(m, group, map);
    CanonHash h = canonhash(&f);
    affirm(h.ok);
    i64         budget = 0x7fffffffffffffff;    // canonfind charged it
    CanonType **slot   = canonslot(s, &f, h.hash, &budget);
    CanonType  *c      = *slot;
    if (!c) {
        c = canonnew(s, &f, h.hash, slot);  // else an equal group is in
    }
    for (i32 k = 0; k < f.n; k++) {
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
