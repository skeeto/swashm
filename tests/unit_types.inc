// unit_types.inc: unit tests for types.cpp: canonicalization, rec groups,
// the display, the registry budget (§9.3)
//
// Included by unit.cpp, which provides expect and has included the whole
// unity build, after unit_reader.inc, whose loading helpers it uses. The
// registry is tested on a hand-built swashm_Store over a provided arena.
// Owner: M1 reader.
//
// This is free and unencumbered software released into the public domain.

// Subtyping without a module: abstract heap types and nullability.
static void unit_vtsub()
{
    ValType nn = 0;                         // non-null: no VT_NULLABLE
    expect(vtsub(0, VT_FUNCREF, VT_FUNCREF));
    expect(!vtsub(0, VT_FUNCREF, VT_EXTERNREF));
    expect(!vtsub(0, VT_EXTERNREF, VT_FUNCREF));
    expect(vtsub(0, HT_FUNC | nn, VT_FUNCREF));
    expect(!vtsub(0, VT_FUNCREF, HT_FUNC | nn));
    expect(vtsub(0, HT_NOFUNC | VT_NULLABLE, VT_FUNCREF));
    expect(!vtsub(0, VT_FUNCREF, HT_NOFUNC | VT_NULLABLE));
    expect(vtsub(0, HT_NOEXTERN | VT_NULLABLE, VT_EXTERNREF));
    expect(!vtsub(0, HT_NOEXTERN | VT_NULLABLE, VT_FUNCREF));
    expect(vtsub(0, HT_NOEXN | VT_NULLABLE, VT_EXNREF));
    expect(vtsub(0, HT_NONE | VT_NULLABLE, HT_ANY | VT_NULLABLE));
    expect(vtsub(0, HT_I31, HT_EQ | VT_NULLABLE));
    expect(vtsub(0, HT_STRUCT, HT_ANY));
    expect(vtsub(0, HT_ARRAY, HT_EQ));
    expect(!vtsub(0, HT_EQ, HT_I31));
    expect(!vtsub(0, HT_ANY, HT_EQ));
    expect(!vtsub(0, HT_FUNC, HT_ANY));
    expect(!vtsub(0, HT_EXTERN, HT_ANY));
    expect(vtsub(0, VT_BOT, VT_FUNCREF) && vtsub(0, VT_BOT, VT_V128));
    expect(!vtsub(0, VT_FUNCREF, VT_BOT));
    expect(!vtsub(0, VT_I32, VT_FUNCREF) && !vtsub(0, VT_FUNCREF, VT_I32));
    expect(!vtsub(0, VT_V128, VT_I64));

    // Concrete types by canon, kind and declared supertype (3.0)
    DefType types[4] = {};
    for (i32 i = 0; i < 4; i++) {
        types[i].kind   = DT_FUNC;
        types[i].final  = 1;
        types[i].group  = i;
        types[i].ngroup = 1;
        types[i].super  = -1;
        types[i].canon  = i;
    }
    types[1].canon = 0;                     // 1 is 0 again
    types[3].super = 2;                     // 3 <: 2
    types[3].final = 0;
    swashm_Module m = {};
    m.ntypes = 4;
    m.types  = types;
    ValType c0 = VT_CONCRETE | 0u<<VT_INDEX;
    ValType c1 = VT_CONCRETE | 1u<<VT_INDEX;
    ValType c2 = VT_CONCRETE | 2u<<VT_INDEX;
    ValType c3 = VT_CONCRETE | 3u<<VT_INDEX;
    expect(vtsub(&m, c0, c1) && vtsub(&m, c1, c0));
    expect(!vtsub(&m, c0, c2) && !vtsub(&m, c2, c0));
    expect(vtsub(&m, c3, c2) && !vtsub(&m, c2, c3));
    expect(vtsub(&m, c0, HT_FUNC) && vtsub(&m, c0, VT_FUNCREF));
    expect(!vtsub(&m, c0, HT_ANY) && !vtsub(&m, c0, HT_EXTERN));
    expect(vtsub(&m, HT_NOFUNC, c2) && !vtsub(&m, HT_NONE, c2));
    expect(vtsub(&m, c0 | VT_NULLABLE, c1 | VT_NULLABLE));
    expect(!vtsub(&m, c0 | VT_NULLABLE, c1));
    expect(vtsub(&m, c0, c1 | VT_NULLABLE));
    expect(!vtsub(&m, HT_FUNC, c0));
    types[0].kind = DT_STRUCT;              // reserved kinds: the GC lattice
    expect(vtsub(&m, c0, HT_EQ) && vtsub(&m, c0, HT_STRUCT));
    expect(!vtsub(&m, c0, HT_ARRAY) && !vtsub(&m, c0, HT_FUNC));
    expect(vtsub(&m, HT_NONE, c0));
    expect(vtsub(0, c2, c2) && !vtsub(0, c2, c3));  // no module: by index
}

// The type section's module-level canonicalization.
static void unit_typecanon()
{
    swashm_Load r = MOD(SEC(1, "\x05"
        "\x60\x01\x7f\x00"                  // 0: (i32)->()
        "\x60\x00\x00"                      // 1: ()->()
        "\x60\x01\x7f\x00"                  // 2: as 0
        "\x60\x01\x7e\x00"                  // 3: (i64)->()
        "\x60\x00\x00"));                   // 4: as 1
    expect(unitverdict(r, SWASHM_OK, ""));
    if (!r.module) {
        return;
    }
    DefType *t = r.module->types;
    expect(t[0].canon==0 && t[1].canon==1 && t[2].canon==0);
    expect(t[3].canon==3 && t[4].canon==1);
    ValType a = VT_CONCRETE | 0u<<VT_INDEX;
    ValType b = VT_CONCRETE | 2u<<VT_INDEX;
    ValType c = VT_CONCRETE | 3u<<VT_INDEX;
    expect(vtsub(r.module, a, b) && vtsub(r.module, b, a));
    expect(!vtsub(r.module, a, c));
    for (i32 i = 0; i < 5; i++) {
        expect(t[i].group==i && t[i].ngroup==1 && t[i].final);
    }

    // Many equal types hash and compare alike; many distinct ones don't
    static char many[1 + 3*2000 + 8];
    iz n = 0;
    many[n++] = (char)0x80 | (char)(2000 & 0x7f);
    many[n++] = (char)(2000 >> 7);
    for (i32 i = 0; i < 2000; i++) {
        many[n++] = 0x60;
        many[n++] = 0;
        many[n++] = 0;
    }
    r = unitmod(0, 0, 1, many, (i32)n, -1);
    expect(unitverdict(r, SWASHM_OK, ""));
    b32 same = 1;
    for (i32 i = 0; r.module && i < 2000; i++) {
        same &= r.module->types[i].canon == 0;
    }
    expect(same);

    // Distinct: (t^k)->() for k from 1, values of four types
    n = 0;
    many[n++] = (char)(100 & 0x7f);
    for (i32 i = 0; i < 100; i++) {
        many[n++] = 0x60;
        many[n++] = (char)(i/4 + 1);
        for (i32 k = 0; k < i/4+1; k++) {
            many[n++] = (char)(0x7f - i%4);
        }
        many[n++] = 0;
    }
    r = unitmod(0, 0, 1, many, (i32)n, -1);
    expect(unitverdict(r, SWASHM_OK, ""));
    b32 distinct = 1;
    for (i32 i = 0; r.module && i < 100; i++) {
        distinct &= r.module->types[i].canon == i;
    }
    expect(distinct);
}

// A store around a provided region, as M2 will build them.
static swashm_Store *unitstore(byte *mem, iz len)
{
    swashm_Store *s = (swashm_Store *)mem;
    *s = swashm_Store{};
    s->magic  = M_STORE;
    s->region = Arena{mem + sizeof(*s), mem + len};
    s->lo     = (uptr)mem;
    s->span   = (uptr)len;
    return s;
}

static void unit_registry()
{
    alignas(16) static byte mem[1<<16];
    swashm_Store *s = unitstore(mem, countof(mem));

    // Host types: interned, so equal signatures are one CanonType
    swashm_Type i32s[3] = {SWASHM_I32, SWASHM_I32, SWASHM_V128};
    swashm_Type i64s[1] = {SWASHM_I64};
    CanonType  *a = canonhost(s, i32s, 1, i64s, 1);
    expect(a && a->magic==M_TYPE && a->id==0 && a->store==s);
    expect(a->nparams==1 && a->nresults==1 && a->kind==DT_FUNC && a->final);
    expect(a->vals[0]==VT_I32 && a->vals[1]==VT_I64);
    expect(a->sig[0]==SWASHM_I32 && a->sig[1]==SWASHM_I64);
    expect(a->group==a && a->ingroup==0 && a->depth==0 && a->supers[0]==a);
    expect(a->pslots==1 && a->rslots==1);
    byte *front = s->region.beg;
    expect(canonhost(s, i32s, 1, i64s, 1) == a);
    expect(s->region.beg==front && s->ntypes==1);
    CanonType *b = canonhost(s, i32s, 3, 0, 0);
    expect(b && b!=a && b->id==1 && b->pslots==4 && !b->rslots);
    expect(s->byid[0]==a && s->byid[1]==b);
    CanonType *c = canonhost(s, 0, 0, 0, 0);
    expect(c && c->id==2 && !c->nparams && !c->nresults);
    expect(canonhost(s, 0, 0, 0, 0) == c);
    swashm_Type refs[2] = {SWASHM_FUNCREF, SWASHM_EXTERNREF};
    CanonType *d = canonhost(s, refs, 2, refs, 1);
    expect(d && d->vals[0]==VT_FUNCREF && d->vals[1]==VT_EXTERNREF);
    expect(d->sig[0]==SWASHM_FUNCREF && d->sig[1]==SWASHM_EXTERNREF);

    // Bad types change nothing
    front = s->region.beg;
    byte *back = s->region.end;
    swashm_Type bad[3] = {SWASHM_ANYREF, SWASHM_FUNCREF|SWASHM_NONNULL, 0};
    for (i32 i = 0; i < 3; i++) {
        expect(!canonhost(s, bad+i, 1, 0, 0));
        expect(!canonhost(s, 0, 0, bad+i, 1));
    }
    expect(!canonhost(s, 0, 1, 0, 0) && !canonhost(s, i32s, -1, 0, 0));
    expect(!canonhost(s, 0, SWASHM_MAXPARAMS+1, 0, 0));
    expect(!canonhost(0, i32s, 1, 0, 0));
    swashm_Store fake = {};
    expect(!canonhost(&fake, i32s, 1, 0, 0));
    expect(s->region.beg==front && s->region.end==back && s->ntypes==4);

    // byid grows by doubling past 16, ids stay contiguous
    static swashm_Type many[40];
    for (i32 i = 0; i < 40; i++) {
        many[i] = SWASHM_F32;
    }
    for (i32 n = 4; n < 40; n++) {
        CanonType *t = canonhost(s, many, n, 0, 0);
        expect(t && t->nparams==n);
    }
    expect(s->ntypes==40 && s->captypes==64);
    b32 ids = 1;
    for (i32 i = 0; i < s->ntypes; i++) {
        ids &= s->byid[i]->id == (u32)i;
    }
    expect(ids && s->byid[0]==a && s->byid[1]==b);
    expect(canonhost(s, many, 39, 0, 0) == s->byid[39]);

    // OOM injection and a full region refuse, changing nothing
    front = s->region.beg;
    swashm_Test hooks = {};
    hooks.failafter = 2;            // the temporary values, then the commit
    swashm_testset(&hooks);
    expect(!canonhost(s, i64s, 1, i64s, 1));
    swashm_testset(0);
    expect(s->region.beg==front && s->region.end==back && s->ntypes==40);
    Arena saved = s->region;
    s->region.end = s->region.beg + 64;
    expect(!canonhost(s, i64s, 1, i64s, 1));
    expect(s->ntypes==40 && s->region.beg==front);
    s->region = saved;
    expect(canonhost(s, i64s, 1, i64s, 1) && s->ntypes==41);
}

// A module's groups in a store: canonfind, canonbytes, canonadd.
static void unit_canonmodule()
{
    alignas(16) static byte mem[1<<16];
    swashm_Store *s = unitstore(mem, countof(mem));
    swashm_Type   ti32 = SWASHM_I32;
    swashm_Type   ti64 = SWASHM_I64;
    CanonType    *h    = canonhost(s, &ti32, 1, &ti64, 1);

    swashm_Load r = MOD(SEC(1, "\x04"
        "\x60\x01\x7f\x01\x7e"              // 0: (i32)->(i64), the host's
        "\x60\x00\x00"                      // 1: ()->()
        "\x60\x01\x7f\x01\x7e"              // 2: as 0
        "\x60\x02\x7b\x70\x00"));           // 3: (v128 funcref)->()
    expect(unitverdict(r, SWASHM_OK, ""));
    swashm_Module *m = r.module;
    if (!m) {
        return;
    }
    i64 budget = 100;
    expect(canonfind(s, m, 0, &budget)==h && budget<100 && budget>90);
    expect(!canonfind(s, m, 1, &budget));
    expect(canonfind(s, m, 2, &budget) == h);
    budget = 0;
    expect(!canonfind(s, m, 0, &budget));

    // canonbytes bounds what canonadd takes, every group counted new
    iz         need = canonbytes(s, m);
    byte      *beg  = s->region.beg;
    CanonType *map[4] = {};
    for (i32 g = 0; g < m->ntypes; g += m->types[g].ngroup) {
        expect(canonadd(s, m, g, map) == map[g]);
    }
    expect(s->region.beg-beg <= need && need>0);
    expect(map[0]==h && map[2]==h && map[1]!=h && map[3]!=map[1]);
    expect(s->ntypes == 3);
    expect(map[3]->pslots==3 && map[3]->sig[0]==SWASHM_V128);
    expect(map[3]->vals[1] == VT_FUNCREF);
    budget = 100;
    expect(canonfind(s, m, 1, &budget)==map[1]);
    expect(canonfind(s, m, 3, &budget)==map[3]);

    // Adding again finds them: nothing new
    beg = s->region.beg;
    CanonType *again[4] = {};
    for (i32 g = 0; g < m->ntypes; g++) {
        canonadd(s, m, g, again);
    }
    expect(s->region.beg==beg && s->ntypes==3);
    expect(again[1]==map[1] && again[3]==map[3]);

    // A fresh store: canonbytes counts byid's first allocation too
    alignas(16) static byte mem2[1<<16];
    swashm_Store *s2 = unitstore(mem2, countof(mem2));
    need = canonbytes(s2, m);
    beg  = s2->region.beg;
    CanonType *map2[4] = {};
    for (i32 g = 0; g < m->ntypes; g++) {
        canonadd(s2, m, g, map2);
    }
    expect(s2->region.beg-beg <= need);
    expect(s2->ntypes==3 && map2[0]==map2[2] && map2[0]->id==0);
    expect(canonbytes(0, m)>0 && !canonbytes(s2, 0));

    // A module type and a host type of one signature are one CanonType
    swashm_Type v[2] = {SWASHM_V128, SWASHM_FUNCREF};
    expect(canonhost(s2, v, 2, 0, 0) == map2[3]);
}

// Canonical value types and the public encoding.
static void unit_cv()
{
    expect(cvpublic(VT_I64) == SWASHM_I64);
    expect(cvpublic(VT_V128) == SWASHM_V128);
    expect(cvpublic(VT_FUNCREF) == SWASHM_FUNCREF);
    expect(cvpublic(VT_EXTERNREF) == SWASHM_EXTERNREF);
    expect(cvpublic(HT_FUNC) == (SWASHM_FUNCREF | SWASHM_NONNULL));
    expect(cvpublic(HT_NOEXN | VT_NULLABLE) == SWASHM_NULLEXNREF);
    u64 concrete = VT_CONCRETE | (u64)5<<CV_INDEX;
    expect(cvpublic(concrete) ==
           ((u64)VT_CONCRETE | SWASHM_NONNULL | SWASHM_CONCRETE | 5ull<<32));
    expect(cvpublic(concrete | VT_NULLABLE) ==
           ((u64)VT_CONCRETE | SWASHM_CONCRETE | 5ull<<32));

    expect(cvcheck(0, SWASHM_F64) == VT_F64);
    expect(cvcheck(0, SWASHM_V128) == VT_V128);
    expect(cvcheck(0, SWASHM_FUNCREF) == VT_FUNCREF);
    expect(cvcheck(0, SWASHM_EXTERNREF) == VT_EXTERNREF);
    expect(!cvcheck(0, SWASHM_EXNREF) && !cvcheck(0, 0));
    expect(!cvcheck(0, SWASHM_FUNCREF | SWASHM_NONNULL));
    expect(!cvcheck(0, SWASHM_CONCRETE | 1));
    expect(!cvcheck(0, (u64)1<<40 | SWASHM_I32));

    // cvpublic undoes cvcheck
    swashm_Type ts[] = {SWASHM_I32, SWASHM_I64, SWASHM_F32, SWASHM_F64,
                        SWASHM_V128, SWASHM_FUNCREF, SWASHM_EXTERNREF};
    for (i32 i = 0; i < countof(ts); i++) {
        expect(cvpublic(cvcheck(0, ts[i])) == ts[i]);
    }

    CanonType  t7 = {};
    t7.id = 7;
    CanonType *types[2] = {0, &t7};
    expect(cvfromvt(VT_F32, types) == VT_F32);
    expect(cvfromvt(VT_EXTERNREF, types) == VT_EXTERNREF);
    expect(cvfromvt(VT_CONCRETE | VT_NULLABLE | 1u<<VT_INDEX, types) ==
           (VT_CONCRETE | VT_NULLABLE | (u64)7<<CV_INDEX));
    expect(cvfromvt(VT_CONCRETE | 1u<<VT_INDEX, types) ==
           (VT_CONCRETE | (u64)7<<CV_INDEX));
}

static void unit_types()
{
    unit_vtsub();
    unit_typecanon();
    unit_registry();
    unit_canonmodule();
    unit_cv();
}
