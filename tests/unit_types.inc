// unit_types.inc: unit tests for types.cpp: canonicalization, rec groups,
// the display, the registry budget (§9.3); from M9, 3.0's type decoders,
// the type section's rec groups and sub types under FUNCREFS, and
// canonical subtyping (cvsub, cvcheck); from M11, GC's struct and array
// types, layouts, patterns and the store's type table; the word hash
// (base.cpp) and the registry's chains of one hash
//
// Included by unit.cpp, which provides expect and has included the whole
// unity build, after unit_reader.inc, whose loading helpers it uses. The
// registry is tested on a hand-built swashm_Store over a provided arena.
// Owner: M1 reader; M9 types adds 3.0.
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

    // Each of 19 copies of a rec group of 99 ()->() is compared with the
    // first at a unit of work per type, though no value is compared. So
    // past the cost of an empty type section, 20 copies take at least
    // that much more than 20 times one
    static i32 const copies[3] = {0, 1, 20};
    i64 used[3] = {};
    for (i32 j = 0; j < 3; j++) {
        n = 0;
        many[n++] = (char)copies[j];
        for (i32 g = 0; g < copies[j]; g++) {
            many[n++] = 0x4e;
            many[n++] = 99;
            for (i32 i = 0; i < 99; i++) {
                many[n++] = 0x60;
                many[n++] = 0;
                many[n++] = 0;
            }
        }
        r = unitmod(0, 0, 1, many, (i32)n, -1);
        expect(unitverdict(r, SWASHM_OK, ""));
        used[j] = swashm_testwork().used;
    }
    expect(r.module && r.module->types[19*99].canon==0);
    expect(used[2]-used[0] - 20*(used[1]-used[0]) >= 19*99);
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

// Register group g of m as plan() and build() do: canonfind, the map
// filled for what it found, then canonadd.
static CanonType *planadd(swashm_Store *s, swashm_Module *m, i32 g,
                          CanonType **map)
{
    i64        budget = 1<<30;
    CanonType *c      = canonfind(s, m, g, map, &budget);
    for (i32 k = 0; c && k<m->types[g].ngroup; k++) {
        map[g+k] = s->byid[c->id+(u32)k];
    }
    return canonadd(s, m, g, map);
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
    swashm_Type bad[3] = {
        SWASHM_ANYREF | (swashm_Type)1<<32, SWASHM_EQREF | 0x400, 0,
    };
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
    expect(canonfind(s, m, 0, 0, &budget)==h && budget<100 && budget>90);
    expect(!canonfind(s, m, 1, 0, &budget));
    expect(canonfind(s, m, 2, 0, &budget) == h);
    budget = 0;
    expect(!canonfind(s, m, 0, 0, &budget));

    // canonbytes bounds what canonadd takes, every group counted new
    iz         need = canonbytes(s, m);
    byte      *beg  = s->region.beg;
    CanonType *map[4] = {};
    for (i32 g = 0; g < m->ntypes; g += m->types[g].ngroup) {
        expect(planadd(s, m, g, map) == map[g]);
    }
    expect(s->region.beg-beg <= need && need>0);
    expect(map[0]==h && map[2]==h && map[1]!=h && map[3]!=map[1]);
    expect(s->ntypes == 3);
    expect(map[3]->pslots==3 && map[3]->sig[0]==SWASHM_V128);
    expect(map[3]->vals[1] == VT_FUNCREF);
    budget = 100;
    expect(canonfind(s, m, 1, 0, &budget)==map[1]);
    expect(canonfind(s, m, 3, 0, &budget)==map[3]);

    // Adding again finds them: nothing new
    beg = s->region.beg;
    CanonType *again[4] = {};
    for (i32 g = 0; g < m->ntypes; g++) {
        planadd(s, m, g, again);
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
        planadd(s2, m, g, map2);
    }
    expect(s2->region.beg-beg <= need);
    expect(s2->ntypes==3 && map2[0]==map2[2] && map2[0]->id==0);
    expect(canonbytes(0, m)>0 && !canonbytes(s2, 0));

    // A module type and a host type of one signature are one CanonType
    swashm_Type v[2] = {SWASHM_V128, SWASHM_FUNCREF};
    expect(canonhost(s2, v, 2, 0, 0) == map2[3]);
}

// SipHash-1-3 over words (base.cpp) against vectors from a separate
// implementation of the published algorithm, itself checked against the
// paper's vectors and CPython's siphash13: k of the words that hold the
// bytes 0, 1, 2, ... in little-endian order, under each seed, alone and
// then with SipHash's length block, which makes it SipHash-1-3 with key
// (seed, 0) over those bytes. Then the three hashes built on it, which
// start at 0x100, 0x200 and 0x300: typehash's and canonhash's words for
// (i32)->i32 are 1, 0x100, 0, 1 | 1<<32, 0x7f, 0x7f, and linkhash's for
// "env" "f" are 3, 0x656e76, 1, 0x66. The key of a module of that type
// starts at 0x400, and its words are 128 bits of typehash's.
static void unit_wordhash()
{
    static u64 const seeds[4] = {0x100, 0x200, 0x300, ~0ull};
    static i32 const ks[5]    = {0, 1, 2, 3, 8};
    static u64 const plain[4][5] = {
        {0xd6ab7ac378ea4d7au, 0x3d24035c39933f33u, 0x77284e8d1eb9dbbfu,
         0xf5db7a8f4a095cbau, 0x781753cf0a09b0c7u},
        {0x633e11f673ee5ac4u, 0xb1b0e8d69910ddbeu, 0x609edbb8c21baf5au,
         0xd4752dda07011df5u, 0x09f2ddc06b98867cu},
        {0x078609221d2fc8dbu, 0x6ce8a0b9e67e894fu, 0x0521e211ed8435d5u,
         0xc3863f8b8fb29842u, 0x1fb20032d2091a39u},
        {0xf08b7a64fcd7d12eu, 0x1aca867ebeadfc29u, 0x8c8708be091b4de4u,
         0xead4acabe458669cu, 0x3a3bf37053564527u},
    };
    static u64 const sip[4][5] = {
        {0xaff621d8eb0b00d9u, 0x35b5228e9f79e615u, 0xbafaa0145e89c8c7u,
         0x5838f874ff660507u, 0x74e121820944e59eu},
        {0xf1486e7ed760c351u, 0x8421619c9238ec9cu, 0x3050b28edaf93d35u,
         0x286adf9de4ae074bu, 0xbba7a03ff72224cbu},
        {0x834bec7260dc7093u, 0x875ae0d237743e30u, 0x569ffc2a0b1fe6bcu,
         0x636f07c048831a5fu, 0xa67335172125eec7u},
        {0xfc6fcc9f426fa39cu, 0xa78131c11dcd1660u, 0xc13efd861d3eb0cau,
         0x43c336a04de09235u, 0xb4ebf8313adf41c0u},
    };
    for (i32 s = 0; s < 4; s++) {
        for (i32 j = 0; j < 5; j++) {
            WordHash h = hashinit(seeds[s]);
            for (i32 i = 0; i < ks[j]; i++) {
                u64 w = 0;
                for (i32 b = 7; b >= 0; b--) {
                    w = w<<8 | (u64)(8*i + b);
                }
                hashword(&h, w);
            }
            WordHash full = h;
            hashword(&full, (u64)(8*ks[j] & 0xff) << 56);
            expect(hashdone(&h) == plain[s][j]);
            expect(hashdone(&full) == sip[s][j]);
        }
    }

    swashm_Load r = MOD(SEC(1, "\x01\x60\x01\x7f\x01\x7f"));
    expect(unitverdict(r, SWASHM_OK, ""));
    if (r.module) {
        CanonForm f = canonmodule(r.module, 0, 0);
        WordHash  h = hashinit(0x400);
        expect(typehash(r.module, 0, &h) == 0xfe17362472409c2cu);
        expect(canonhash(&f).hash == 0x362a030c7d61510fu);
        expect(r.module->typekey[0] == 0x3dac6ff26ff9249eu);
        expect(r.module->typekey[1] == 0xd197903d1846b8ffu);
        expect(hashdone(&h) == r.module->typekey[0]);
    }
    expect(linkhash(cstr("env"), cstr("f")) == 0xa897194fcae0b357u);
    expect(linkhash(cstr(""), cstr("0123456789")) == 0x909d62c2fce0f8c3u);
}

// The registry's chains of groups of one hash, which real collisions no
// longer make, so the hash is chosen here: each group found again at a
// unit per group visited and canonequal's unit per type and per value
// compared, a budget that runs out inside the chain, the empty slot at
// its end, a new group placed second, and the longest way to a chain:
// 32 groups whose hashes share ever longer prefixes with its hash.
static void unit_registrychain()
{
    // ()->(), (i32)->(), (i64)->(), (i32)->(i32), ()->(f32), (f64)->()
    static u64 vals[6][2] = {
        {}, {VT_I32}, {VT_I64}, {VT_I32, VT_I32}, {VT_F32}, {VT_F64},
    };
    static i32 const np[6] = {0, 1, 1, 1, 0, 1};
    static i32 const nr[6] = {0, 0, 0, 1, 1, 0};
    DefType   d[6] = {};
    CanonForm f[6] = {};
    for (i32 i = 0; i < 6; i++) {
        d[i].kind     = DT_FUNC;
        d[i].final    = 1;
        d[i].ngroup   = 1;
        d[i].super    = -1;
        d[i].nparams  = np[i];
        d[i].nresults = nr[i];
        f[i].n    = 1;
        f[i].host = d + i;
        f[i].vals = vals[i];
    }

    alignas(16) static byte mem[1<<16];
    swashm_Store *s    = unitstore(mem, countof(mem));
    u64           hash = 0x9e3779b97f4a7c15u;
    CanonType    *c[5] = {};
    for (i32 i = 0; i < 4; i++) {
        i64         budget = 100;
        CanonType **slot   = canonslot(s, f+i, hash, &budget);
        expect(slot && !*slot);
        c[i] = canonnew(s, f+i, hash, slot);
    }
    expect(s->registry==c[0] && c[0]->same==c[1] && c[1]->same==c[2]);
    expect(c[2]->same==c[3] && !c[3]->same && !c[1]->child[0]);
    static i64 const cost[4] = {2, 5, 8, 10};
    for (i32 i = 0; i < 4; i++) {
        i64         budget = 100;
        CanonType **slot   = canonslot(s, f+i, hash, &budget);
        expect(slot && *slot==c[i] && budget==100-cost[i]);
    }
    i64 budget = 7;                         // c[3]'s type is the eighth
    expect(!canonslot(s, f+3, hash, &budget) && budget<0);
    budget = 100;
    expect(canonslot(s, f+5, hash, &budget) == &c[3]->same);

    CanonType **at = canonplace(s, hash);
    expect(at == &c[0]->same);
    c[4] = canonnew(s, f+4, hash, at);
    expect(c[0]->same==c[4] && c[4]->same==c[1]);
    budget = 100;
    expect(canonslot(s, f+4, hash, &budget)==at && budget==100-5);

    // Group k's hash differs from the chain's in digit k, the bits 63-2k
    // and 62-2k, so it lies at depth k, and the chain's head at 32
    alignas(16) static byte mem2[1<<16];
    swashm_Store *t = unitstore(mem2, countof(mem2));
    for (i32 k = 0; k < 32; k++) {
        u64         h    = hash ^ (u64)1<<(62 - 2*k);
        CanonType **slot = 0;
        budget = 100;
        slot   = canonslot(t, f, h, &budget);
        expect(slot && !*slot && budget==100-k);
        canonnew(t, f, h, slot);
    }
    budget = 100;
    CanonType *head = canonnew(t, f+1, hash, canonslot(t, f+1, hash, &budget));
    expect(budget==100-32 && canonplace(t, hash)==&head->same);
    budget = 100;
    expect(*canonslot(t, f+1, hash, &budget)==head && budget==100-35);
}

// 0.5.0's canonhash, whose step (h ^ w) * 1111111111111111111 a module
// could steer.
static u64 unit_oldcanonhash(CanonForm *f)
{
    u64 const m = 1111111111111111111u;
    u64       h = (0x200 ^ (u64)f->n) * m;
    for (i32 k = 0; k < f->n; k++) {
        DefType *d = canondef(f, k);
        h = (h ^ (d->kind | (u64)d->final<<8)) * m;
        h = (h ^ canonsuperof(f, k)) * m;
        h = (h ^ ((u32)d->nparams | (u64)(u32)d->nresults<<32)) * m;
        for (i32 i = 0; i < d->nparams+d->nresults; i++) {
            h = (h ^ canonval(f, k, i)) * m;
        }
    }
    return h;
}

static i32 unit_colhost(swashm_Call *c)
{
    c->slots[0] = 0;
    return SWASHM_OK;
}

// A (ref null $id) param, a type index as an s33 under 8192.
static void unit_colref(UnitMod *b, i32 id)
{
    umbyte(b, 0x63);
    if (id < 64) {
        umbyte(b, (u32)id);
    } else {
        umbyte(b, (u32)(id & 0x7f) | 0x80);
        umbyte(b, (u32)id >> 7);
    }
}

// 2,048 function types that had (i32)->i32's hash under 0.5.0, from
// constants found offline by meet in the middle. In a store whose ids 0
// to 1023 are a rec group of 1,024 ()->(), each type's first 12 params,
// with no type index, give the low half of that hash (only the words'
// low halves feed it), each of 11 blocks of three (ref null $id) takes
// either of two id triples that reach one state, and 4 more refs reach
// the high half. 0.5.0 kept them in one path of its trie, which its
// canonadd walked unbudgeted for each, and every lookup of (i32)->i32
// then walked it: 64 of them in a small module spent its budget (LIMIT
// "module too complex"), as did a second instance of the same module.
// Now the hashes are apart, lookups cost a few units, and both
// instantiate.
static void unit_collisions()
{
    static char const flat[] =      // i32 (ref func) f64 f64 (ref extern)
        "\x7f\x64\x70\x7c\x7c\x64\x6f\x70\x70\x70\x70\x7e\x64\x70\x7f";
    static i32 const blocks[11][6] = {
        {23, 18, 0, 64, 0, 15},   {3, 54, 0, 80, 0, 1},
        {49, 54, 0, 64, 0, 1},    {17, 18, 0, 64, 0, 3},
        {19, 10, 0, 64, 8, 1},    {51, 118, 0, 64, 0, 1},
        {31, 30, 0, 64, 0, 3},    {51, 50, 0, 64, 0, 1},
        {17, 18, 0, 64, 0, 3},    {17, 246, 0, 64, 0, 1},
        {17, 254, 0, 64, 0, 1},
    };
    static i32 const ends[4] = {259, 586, 84, 272};

    static u8 wasm[512<<10];
    UnitMod b = {wasm, 0, countof(wasm), 0};
    for (i32 i = 0; i < 8; i++) {
        umbyte(&b, (u8)WASMHDR[i]);
    }
    umbegin(&b, 1);
    umu32(&b, 1 + 2048);
    umbyte(&b, 0x4e);
    umu32(&b, 1024);
    for (i32 i = 0; i < 1024; i++) {
        umbyte(&b, 0x60);
        umbyte(&b, 0);
        umbyte(&b, 0);
    }
    for (i32 i = 0; i < 2048; i++) {
        umbyte(&b, 0x60);
        umu32(&b, 12 + 3*11 + 4);
        for (i32 k = 0; k < countof(flat)-1; k++) {
            umbyte(&b, (u8)flat[k]);
        }
        for (i32 j = 0; j < 11; j++) {
            i32 const *ids = blocks[j] + 3*(i>>j & 1);
            for (i32 k = 0; k < 3; k++) {
                unit_colref(&b, ids[k]);
            }
        }
        for (i32 k = 0; k < 4; k++) {
            unit_colref(&b, ends[k]);
        }
        umbyte(&b, 0);
    }
    umend(&b);
    expect(b.len < b.cap);

    swashm_LoadConfig lc   = {SWASHM_F_V2 | SWASHM_F_FUNCREFS, 0};
    swashm_Arena      perm = {unitperm, unitperm + countof(unitperm)};
    swashm_Load       r    = swashm_load(&perm, swashm_Arena{},
                                         swashm_Str{wasm, b.len}, &lc);
    expect(r.status == SWASHM_OK);
    swashm_Module *m = r.module;

    // 64 types (i32)->i32 and an import of that type
    static u8 small[512];
    UnitMod   sb = {small, 0, countof(small), 0};
    for (i32 i = 0; i < 8; i++) {
        umbyte(&sb, (u8)WASMHDR[i]);
    }
    umbegin(&sb, 1);
    umu32(&sb, 64);
    for (i32 i = 0; i < 64; i++) {
        for (i32 k = 0; k < 5; k++) {
            umbyte(&sb, (u8)"\x60\x01\x7f\x01\x7f"[k]);
        }
    }
    umend(&sb);
    umbegin(&sb, 2);
    for (i32 k = 0; k < 9; k++) {
        umbyte(&sb, (u8)"\x01\x03" "env" "\x01" "f\x00\x00"[k]);
    }
    umend(&sb);
    expect(sb.len < sb.cap);
    alignas(16) static byte smallperm[1<<16];
    swashm_Arena sp = {smallperm, smallperm + countof(smallperm)};
    swashm_Load  sr = swashm_load(&sp, swashm_Arena{},
                                  swashm_Str{small, sb.len}, &lc);
    expect(sr.status == SWASHM_OK);
    if (!m || !sr.module) {
        return;
    }

    alignas(64) static byte mem[8<<20];
    swashm_Arena  region = {mem, mem + countof(mem)};
    swashm_Store *s      = swashm_newstore(&region, 0);
    swashm_Exec  *x      = swashm_newexec(s, 0);
    swashm_teststeps();
    swashm_Result res    = swashm_instantiate(x, m, 0, 0);
    expect(res.status == SWASHM_OK);
    if (!res.instance) {
        return;
    }
    expect(swashm_teststeps().types < 4*b.len);     // 0.5.0: 38 million
    CanonType **map  = res.instance->types;
    CanonForm   form = canonmodule(sr.module, 0, 0);
    u64         want = unit_oldcanonhash(&form);
    b32         old  = map[0]->id==0 && map[1023]->id==1023;
    for (i32 g = 1024; g < 1024+2048; g++) {
        form = canonmodule(m, g, map);
        old &= unit_oldcanonhash(&form) == want;
    }
    expect(old);

    swashm_Type      ti32 = SWASHM_I32;
    swashm_FuncType *ft   = swashm_newfunctype(s, &ti32, 1, &ti32, 1);
    expect(ft != 0);
    i64 budget = 100;
    expect(canonfind(s, sr.module, 0, 0, &budget) == (CanonType *)ft);
    swashm_Extern imp = {};
    imp.kind    = SWASHM_EXTERN_FUNC;
    imp.as.func = swashm_newfunc(s, ft, unit_colhost, 0);
    res = swashm_instantiate(x, sr.module, &imp, 1);
    expect(res.status == SWASHM_OK);
    res = swashm_instantiate(x, m, 0, 0);
    expect(res.status == SWASHM_OK);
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
    expect(cvcheck(0, SWASHM_EXNREF) == VT_EXNREF && !cvcheck(0, 0));
    expect(cvcheck(0, SWASHM_NULLEXNREF|SWASHM_NONNULL) == HT_NOEXN);
    expect(cvcheck(0, SWASHM_FUNCREF | SWASHM_NONNULL) == HT_FUNC);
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

// 3.0's readers: valtype, reftype, heaptype (M9).
static void unit_readers()
{
    UnitIn      u;
    u32         f3    = SWASHM_F_V2 | SWASHM_F_FUNCREFS;
    u32         fexn  = f3 | SWASHM_F_EXCEPTIONS;
    char const *rlong = "integer representation too long";
    char const *eof   = "unexpected end of section or function";
    char const *mref  = "malformed reference type";
    char const *mheap = "malformed heap type";
    char const *gc    = "unsupported feature: gc";
    ValType     nn    = 0;              // non-null: no VT_NULLABLE

    // Number and vector types, then the shorthands
    expect(readvaltype(UNITIN(&u, "\x7f"), f3)==VT_I32 && u.r.beg==u.r.end);
    expect(readvaltype(UNITIN(&u, "\x7c"), f3) == VT_F64);
    expect(readvaltype(UNITIN(&u, "\x7b"), f3) == VT_V128);
    readvaltype(UNITIN(&u, "\x7b"), SWASHM_F_MVP | SWASHM_F_POSTMVP |
                                    SWASHM_F_FUNCREFS);
    expect(uniterr(&u, SWASHM_MALFORMED, 0, mref));
    expect(readvaltype(UNITIN(&u, "\x70"), f3) == VT_FUNCREF);
    expect(readvaltype(UNITIN(&u, "\x6f"), f3) == VT_EXTERNREF);
    expect(readvaltype(UNITIN(&u, "\x73"), f3) == (HT_NOFUNC|VT_NULLABLE));
    expect(readvaltype(UNITIN(&u, "\x72"), f3) == (HT_NOEXTERN|VT_NULLABLE));
    readvaltype(UNITIN(&u, "\x69"), f3);
    expect(uniterr(&u, SWASHM_MALFORMED, 0, mref));
    expect(readvaltype(UNITIN(&u, "\x69"), fexn) == VT_EXNREF);
    expect(readvaltype(UNITIN(&u, "\x74"), fexn) == (HT_NOEXN|VT_NULLABLE));
    readvaltype(UNITIN(&u, "\x7a"), f3);
    expect(uniterr(&u, SWASHM_MALFORMED, 0, mref));
    readvaltype(UNITIN(&u, "\x40"), f3);
    expect(uniterr(&u, SWASHM_MALFORMED, 0, mref));
    readvaltype(UNITIN(&u, "\xff\x7f"), f3);
    expect(uniterr(&u, SWASHM_MALFORMED, 1, rlong));
    readvaltype(UNITIN(&u, ""), f3);
    expect(uniterr(&u, SWASHM_MALFORMED, 0, eof));

    // (ref ht) and (ref null ht)
    expect(readvaltype(UNITIN(&u, "\x64\x70"), f3) == (HT_FUNC|nn));
    expect(readvaltype(UNITIN(&u, "\x63\x70"), f3) == VT_FUNCREF);
    expect(readreftype(UNITIN(&u, "\x64\x6f"), f3) == HT_EXTERN);
    expect(readreftype(UNITIN(&u, "\x63\x72"), f3) ==
           (HT_NOEXTERN|VT_NULLABLE));
    expect(readreftype(UNITIN(&u, "\x64\x05"), f3) == vtref(5, 0));
    expect(readreftype(UNITIN(&u, "\x63\x05"), f3) == vtref(5, 1));
    expect(vtref(5, 1) == (VT_CONCRETE | VT_NULLABLE | 5u<<VT_INDEX));
    expect(vtref(VT_MAXINDEX+1, 0) == vtref(VT_MAXINDEX, 0));
    expect(readreftype(UNITIN(&u, "\x64\x80\x01"), f3) == vtref(128, 0));
    expect(readreftype(UNITIN(&u, "\x64\x85\x80\x80\x80\x00"), f3) ==
           vtref(5, 0) && u.r.beg==u.r.end);    // padded
    expect(readreftype(UNITIN(&u, "\x64\x00"), f3) == vtref(0, 0));
    ValType big = readreftype(UNITIN(&u, "\x64\xff\xff\xff\xff\x07"), f3);
    expect(big==vtref(VT_MAXINDEX, 0) && vtindex(big)==VT_MAXINDEX);

    // An index of 2^31 and up is negative as an i32, and a bad s33
    // falls back to the s7 codes, whose error is reported
    readreftype(UNITIN(&u, "\x64\x80\x80\x80\x80\x08"), f3);
    expect(uniterr(&u, SWASHM_MALFORMED, 2, rlong));
    readreftype(UNITIN(&u, "\x64\x80\x80\x80\x80\x10"), f3);
    expect(uniterr(&u, SWASHM_MALFORMED, 2, rlong));
    readreftype(UNITIN(&u, "\x64\x7a"), f3);
    expect(uniterr(&u, SWASHM_MALFORMED, 1, mheap));
    readreftype(UNITIN(&u, "\x63\x40"), f3);
    expect(uniterr(&u, SWASHM_MALFORMED, 1, mheap));
    readreftype(UNITIN(&u, "\x64\x69"), f3);
    expect(uniterr(&u, SWASHM_MALFORMED, 1, mheap));
    expect(readreftype(UNITIN(&u, "\x64\x69"), fexn) == HT_EXN);
    readreftype(UNITIN(&u, "\x63"), f3);
    expect(uniterr(&u, SWASHM_MALFORMED, 1, eof));
    readreftype(UNITIN(&u, "\x7f"), f3);       // a reftype isn't a number
    expect(uniterr(&u, SWASHM_MALFORMED, 0, mref));

    // GC's heap types decode, then are LIMIT
    readvaltype(UNITIN(&u, "\x6e"), f3);
    expect(uniterr(&u, SWASHM_LIMIT, 0, gc));
    readreftype(UNITIN(&u, "\x64\x6b"), f3);
    expect(uniterr(&u, SWASHM_LIMIT, 1, gc));
    readheaptype(UNITIN(&u, "\x71"), f3);
    expect(uniterr(&u, SWASHM_LIMIT, 0, gc));

    // Heap types are (ref null ht)
    expect(readheaptype(UNITIN(&u, "\x70"), f3) == VT_FUNCREF);
    expect(readheaptype(UNITIN(&u, "\x73"), f3) == (HT_NOFUNC|VT_NULLABLE));
    expect(readheaptype(UNITIN(&u, "\x07"), f3) == vtref(7, 1));
    readheaptype(UNITIN(&u, "\x7f"), f3);
    expect(uniterr(&u, SWASHM_MALFORMED, 0, mheap));
    readheaptype(UNITIN(&u, "\x64"), f3);
    expect(uniterr(&u, SWASHM_MALFORMED, 0, mheap));

    // Without FUNCREFS (M10's EXCEPTIONS alone): no prefixes, no bottom
    // types, no indexes
    u32 f2 = SWASHM_F_V2 | SWASHM_F_EXCEPTIONS;
    readreftype(UNITIN(&u, "\x64\x70"), f2);
    expect(uniterr(&u, SWASHM_MALFORMED, 0, mref));
    readreftype(UNITIN(&u, "\x73"), f2);
    expect(uniterr(&u, SWASHM_MALFORMED, 0, mref));
    readheaptype(UNITIN(&u, "\x00"), f2);
    expect(uniterr(&u, SWASHM_MALFORMED, 0, mheap));
    expect(readreftype(UNITIN(&u, "\x69"), f2) == VT_EXNREF);

    // After an error, zeros and the reader ended
    Reader *r = UNITIN(&u, "\x00\x70\x7f");
    readbytes(r, 9);
    r->beg = u.bytes + 1;
    expect(!readheaptype(r, f3) && r->beg==r->end);
    r->beg = u.bytes + 1;
    expect(!readreftype(r, f3) && r->beg==r->end);
    r->beg = u.bytes + 2;
    expect(!readvaltype(r, f3) && r->beg==r->end);
}

#define F3        (SWASHM_F_V2 | SWASHM_F_TAILCALL | SWASHM_F_EXTCONST | \
                   SWASHM_F_FUNCREFS)
#define MOD3(...) unitmod(F3, 0, __VA_ARGS__, -1)

// Concrete a <: b by walking a's declared supertypes, as vtconcrete
// did before its displays: the oracle for them.
static b32 unit_subwalk(swashm_Module *m, i32 a, i32 b)
{
    for (i32 n = 0; a>=0 && n<=SWASHM_MAXSUBDEPTH; n++) {
        if (m->types[a].canon == m->types[b].canon) {
            return 1;
        }
        a = m->types[a].super;
    }
    return 0;
}

// Module subtyping by the display, O(1) however deep the chain, so the
// work budget bounds load time (§5.5): a chain at the depth limit, an
// equivalent copy of its top, a sibling, a final leaf, a supertype in
// its own rec group, and a sub type matched through the display, all
// against the walk.
static void unit_subdisplay()
{
    static u8 sec[1024];
    iz n = 0;
    sec[n++] = 72;                                  // groups
    for (i32 i = 0; i <= SWASHM_MAXSUBDEPTH; i++) {  // 0 .. 63: the chain
        sec[n++] = 0x50;
        if (i) {
            sec[n++] = 1;
            sec[n++] = (u8)(i - 1);
        } else {
            sec[n++] = 0;
        }
        sec[n++] = 0x60;
        sec[n++] = 0;
        sec[n++] = 0;
    }
    static u8 const tail[] = {
        0x50, 0x00, 0x60, 0x00, 0x00,               // 64: as 0
        0x50, 0x01, 64, 0x60, 0x00, 0x00,           // 65 <: 64: as 1
        0x50, 0x01, 1, 0x60, 0x00, 0x00,            // 66 <: 1: as 2
        0x4f, 0x01, 62, 0x60, 0x00, 0x00,           // 67 <: 62, final
        0x4e, 0x02,
          0x50, 0x01, 5, 0x60, 0x00, 0x00,          // 68 <: 5
          0x50, 0x01, 68, 0x60, 0x00, 0x00,         // 69 <: 68, in group
        0x50, 0x01, 69, 0x60, 0x00, 0x00,           // 70 <: 69
        0x50, 0x00, 0x60, 0x01, 0x64, 63, 0x00,     // 71: (ref 63)->()
        0x50, 0x01, 71, 0x60, 0x01, 0x64, 0, 0x00,  // 72 <: 71: (ref 0)->()
    };
    for (iz i = 0; i < countof(tail); i++) {
        sec[n++] = tail[i];
    }
    swashm_Load r = unitmod(F3, 0, 1, sec, (i32)n, -1);
    expect(unitverdict(r, SWASHM_OK, ""));
    swashm_Module *m = r.module;
    if (!m) {
        return;
    }
    DefType *t = m->types;
    expect(m->ntypes == 73);
    expect(t[63].depth==63 && t[67].depth==63 && t[65].depth==1);
    expect(t[68].depth==6 && t[69].depth==7 && t[70].depth==8);
    expect(t[64].canon==t[0].canon && t[65].canon==t[1].canon);
    expect(t[66].canon==t[2].canon && t[67].canon!=t[63].canon);
    expect(t[62].supers && t[62].supers[0]==0 && t[62].supers[62]==62);
    expect(!t[63].supers && !t[67].supers && !t[72].supers);
    for (i32 a = 0; a < m->ntypes; a++) {
        expect(vtshown(m, t+a));
        for (i32 b = 0; b < m->ntypes; b++) {
            b32 want = unit_subwalk(m, a, b);
            expect(vtsub(m, vtref((u32)a, 0), vtref((u32)b, 1)) == want);
        }
    }
    expect(vtsub(m, vtref(63, 0), vtref(64, 0)));
    expect(vtsub(m, vtref(70, 0), vtref(4, 0)));
    expect(vtsub(m, vtref(66, 0), vtref(65, 0)));
    expect(!vtsub(m, vtref(65, 0), vtref(66, 0)));
    expect(!vtsub(m, vtref(4, 0), vtref(70, 0)));
}

// The type section under FUNCREFS: rec groups, sub types, their
// validation (M9).
static void unit_rectypes()
{

    // A group of two types naming each other, then a plain one
    swashm_Load r = MOD3(SEC(1, "\x02"
        "\x4e\x02"
          "\x60\x01\x64\x01\x00"         // 0: (ref 1)->()
          "\x60\x01\x63\x00\x00"         // 1: (ref null 0)->()
        "\x60\x00\x00"));                // 2: ()->()
    expect(unitverdict(r, SWASHM_OK, ""));
    if (r.module) {
        DefType *t = r.module->types;
        expect(r.module->ntypes == 3);
        expect(t[0].group==0 && t[0].ngroup==2 && t[1].group==0);
        expect(t[1].ngroup==2 && t[2].group==2 && t[2].ngroup==1);
        expect(t[0].final && t[1].final && t[0].super==-1);
        expect(t[0].vals[0]==vtref(1, 0) && t[1].vals[0]==vtref(0, 1));
        expect(t[0].canon==0 && t[1].canon==1 && t[2].canon==2);
        swashm_Type c = (u64)VT_CONCRETE | SWASHM_CONCRETE;
        expect(t[0].sig[0] == (c | SWASHM_NONNULL | 1ull<<32));  // module's
        swashm_Signature sg = swashm_modulesig(r.module, 1);
        expect(sg.nparams==1 && sg.params[0]==c);
    }

    // Iso-recursive equivalence: a self-referencing group equals another
    // one, but not a type naming the first from outside
    r = MOD3(SEC(1, "\x04"
        "\x4e\x01\x60\x01\x64\x00\x00"     // 0: rec (ref 0)->()
        "\x4e\x01\x60\x01\x64\x01\x00"     // 1: rec (ref 1)->(), as 0
        "\x60\x01\x64\x00\x00"             // 2: (ref 0)->(), outside
        "\x60\x01\x64\x01\x00"));          // 3: (ref 1)->(), as 2
    expect(unitverdict(r, SWASHM_OK, ""));
    if (r.module) {
        DefType *t = r.module->types;
        expect(t[1].canon==t[0].canon && t[2].canon!=t[0].canon);
        expect(t[3].canon == t[2].canon);   // 0 and 1 are one type
        expect(vtsub(r.module, vtref(1, 0), vtref(0, 0)));
        expect(vtsub(r.module, vtref(3, 0), vtref(2, 1)));
        expect(!vtsub(r.module, vtref(2, 0), vtref(0, 0)));
    }
    // ... and groups differ by size, order and finality
    r = MOD3(SEC(1, "\x03"
        "\x4e\x02\x60\x00\x00\x60\x00\x01\x7f"   // 0, 1
        "\x4e\x02\x60\x00\x01\x7f\x60\x00\x00"   // 2, 3: swapped
        "\x4e\x02\x60\x00\x00\x60\x00\x01\x7f"));// 4, 5: as 0, 1
    expect(unitverdict(r, SWASHM_OK, ""));
    if (r.module) {
        DefType *t = r.module->types;
        expect(t[2].canon!=t[1].canon && t[3].canon!=t[0].canon);
        expect(t[4].canon==t[0].canon && t[5].canon==t[1].canon);
    }
    r = MOD3(SEC(1, "\x03" "\x60\x00\x00" "\x4f\x00\x60\x00\x00"
                     "\x50\x00\x60\x00\x00"));
    expect(unitverdict(r, SWASHM_OK, ""));
    if (r.module) {
        DefType *t = r.module->types;
        expect(t[1].canon==t[0].canon && t[2].canon!=t[0].canon);
        expect(t[1].final && !t[2].final && t[2].super==-1);
    }

    // Declared supertypes: non-final, earlier, matched
    r = MOD3(SEC(1, "\x06"
        "\x50\x00\x60\x00\x01\x70"             // 0: () -> funcref
        "\x50\x01\x00\x60\x00\x01\x64\x70"     // 1 <: 0: () -> (ref func)
        "\x4f\x01\x01\x60\x00\x01\x64\x01"     // 2 <: 1: () -> (ref 1)
        "\x50\x00\x60\x01\x64\x70\x00"         // 3: (ref func) -> ()
        "\x50\x01\x03\x60\x01\x70\x00"         // 4 <: 3: funcref -> ()
        "\x60\x00\x01\x70"));                  // 5: as 0, but final
    expect(unitverdict(r, SWASHM_OK, ""));
    if (r.module) {
        swashm_Module *m = r.module;
        DefType       *t = m->types;
        expect(t[1].super==0 && !t[1].final && t[2].super==1 && t[2].final);
        expect(vtsub(m, vtref(2, 0), vtref(0, 0)));
        expect(vtsub(m, vtref(2, 0), vtref(1, 1)));
        expect(!vtsub(m, vtref(0, 0), vtref(1, 0)));
        expect(!vtsub(m, vtref(5, 0), vtref(0, 0)));
        expect(!vtsub(m, vtref(1, 0), vtref(5, 0)));
        expect(vtsub(m, vtref(4, 0), vtref(3, 0)) && vtsub(m, vtref(4, 0),
                                                        HT_FUNC));
        expect(t[5].canon != t[0].canon);
    }
    INV(MOD3(SEC(1, "\x02" "\x60\x00\x00" "\x50\x01\x00\x60\x00\x00")),
        "sub type 1 has final super type 0");
    INV(MOD3(SEC(1, "\x02" "\x4f\x00\x60\x00\x00"
                     "\x4f\x01\x00\x60\x00\x00")),
        "sub type 1 has final super type 0");
    INV(MOD3(SEC(1, "\x02" "\x50\x00\x60\x01\x7f\x00"
                     "\x50\x01\x00\x60\x01\x7e\x00")),
        "sub type 1 does not match super type 0");
    INV(MOD3(SEC(1, "\x02" "\x50\x00\x60\x00\x01\x64\x70"
                     "\x50\x01\x00\x60\x00\x01\x70")),
        "sub type 1 does not match super type 0");      // results covary
    INV(MOD3(SEC(1, "\x02" "\x50\x00\x60\x01\x70\x00"
                     "\x50\x01\x00\x60\x01\x64\x70\x00")),
        "sub type 1 does not match super type 0");      // params contravary
    INV(MOD3(SEC(1, "\x02" "\x50\x00\x60\x00\x00"
                     "\x50\x01\x00\x60\x01\x7f\x00")),
        "sub type 1 does not match super type 0");      // arity
    INV(MOD3(SEC(1, "\x01" "\x4e\x02" "\x50\x01\x01\x60\x00\x00"
                             "\x50\x00\x60\x00\x00")),
        "forward use of type 1 in sub type definition");
    INV(MOD3(SEC(1, "\x01" "\x50\x01\x00\x60\x00\x00")),
        "forward use of type 0 in sub type definition");
    INV(MOD3(SEC(1, "\x01" "\x50\x01\x05\x60\x00\x00")),
        "unknown type 5");
    INV(MOD3(SEC(1, "\x01" "\x60\x01\x64\x03\x00")), "unknown type 3");
    INV(MOD3(SEC(1, "\x02" "\x60\x01\x64\x01\x00" "\x60\x00\x00")),
        "unknown type 1");                          // the next group's
    INV(MOD3(SEC(1, "\x01" "\x60\x00\x01\x63\x80\x80\x04")),
        "unknown type");                            // 65536: no number
    // A group's unknown types come before its supertypes' errors, and an
    // earlier group's errors before a later one's
    INV(MOD3(SEC(1, "\x01" "\x4e\x02" "\x50\x01\x01\x60\x00\x00"
                             "\x60\x01\x64\x09\x00")),
        "unknown type 9");
    INV(MOD3(SEC(1, "\x02" "\x60\x00\x00" "\x50\x01\x00\x60\x00\x00"),
             SEC(2, "\x01\x01" "m" "\x01" "f" "\x00\x07")),
        "sub type 1 has final super type 0");      // types before imports

    // Indexes of ten and more have no number in the message
    static u8 ten[64];
    iz        n = 0;
    ten[n++] = 12;
    for (i32 i = 0; i < 11; i++) {
        ten[n++] = 0x60;
        ten[n++] = 0;
        ten[n++] = 0;
    }
    ten[n++] = 0x50;
    ten[n++] = 1;
    ten[n++] = 10;
    ten[n++] = 0x60;
    ten[n++] = 0;
    ten[n++] = 0;
    INV(unitmod(F3, 0, 1, ten, (i32)n, -1), "sub type");

    // Decoding: GC's composite types, many supertypes, bad bytes
    LIM(MOD3(SEC(1, "\x01\x5f\x00")), "unsupported feature: gc");
    LIM(MOD3(SEC(1, "\x01\x4e\x01\x5e\x7f\x00")),
        "unsupported feature: gc");
    LIM(MOD3(SEC(1, "\x01\x60\x01\x6d\x00")), "unsupported feature: gc");
    LIM(MOD3(SEC(1, "\x03\x50\x00\x60\x00\x00\x50\x00\x60\x00\x00"
                     "\x50\x02\x00\x01\x60\x00\x00")),
        "too many supertypes");
    MAL(MOD3(SEC(1, "\x01\x61\x00\x00")), "malformed definition type");
    MAL(MOD3(SEC(1, "\x01\x4e\x01\x50\x00\x40")),
        "malformed definition type");
    MAL(MOD3(SEC(1, "\x01\xe0\x7f\x00\x00")),
        "integer representation too long");
    MAL(MOD3(SEC(1, "\x01\x50\x01\x80\x80\x80\x80\x08\x60\x00\x00")),
        "malformed type index");
    // A function import's type is 3.0's typeuse too, as a tag's; 2.0
    // reads a plain var, so there an index from 2^31 is only unknown
    MAL(MOD3(SEC(1, "\x01\x60\x00\x00"),
             SEC(2, "\x01\x01m\x01" "f\x00\x80\x80\x80\x80\x08")),
        "malformed type index");
    MAL(MODX(0, 0, SEC(1, "\x01\x60\x00\x00"),
             SEC(2, "\x01\x01m\x01" "f\x00\x80\x80\x80\x80\x08")),
        "malformed type index");
    INV(MODX(SWASHM_F_V2, 0, SEC(1, "\x01\x60\x00\x00"),
             SEC(2, "\x01\x01m\x01" "f\x00\x80\x80\x80\x80\x08")),
        "unknown type");
    INV(MOD3(SEC(1, "\x01\x60\x00\x00"),
             SEC(2, "\x01\x01m\x01" "f\x00\xff\xff\xff\xff\x07")),
        "unknown type");
    MAL(MOD3(SEC(1, "\x01\x4e\x05\x60\x00\x00")), "length out of bounds");
    MAL(MOD3(SEC(1, "\x01\x50\x09\x60\x00\x00")), "length out of bounds");
    MAL(MOD3(SEC(1, "\x01\x60\x01\x64\x7a\x00")), "malformed heap type");
    MAL(MOD3(SEC(1, "\x02\x4e\x02\x60\x00\x00")),
        "unexpected end of section or function");
    MAL(MOD3(SEC(1, "\x01\x4e\x01\x60\x00\x00\x00")),
        "section size mismatch");
    MAL(MODX(SWASHM_F_V2, 0, SEC(1, "\x01\x4e\x01\x60\x00\x00")),
        "malformed function type");             // 2.0: no rec groups
    MAL(MODX(SWASHM_F_V2, 0, SEC(1, "\x01\x60\x01\x64\x70\x00")),
        "malformed reference type");
    r = MOD3(SEC(1, "\x03\x4e\x00\x4e\x00\x60\x00\x00"));  // empty groups
    expect(unitverdict(r, SWASHM_OK, "") && r.module->ntypes==1);
    expect(r.module && r.module->types[0].group==0);

    // The display's bound: a chain of SWASHM_MAXSUBDEPTH supertypes
    static u8 chain[1024];
    for (i32 len = SWASHM_MAXSUBDEPTH; len <= SWASHM_MAXSUBDEPTH+1; len++) {
        n = 0;
        chain[n++] = (u8)(len + 1);
        chain[n++] = 0x50;
        chain[n++] = 0;
        chain[n++] = 0x60;
        chain[n++] = 0;
        chain[n++] = 0;
        for (i32 i = 1; i <= len; i++) {
            chain[n++] = 0x50;
            chain[n++] = 1;
            chain[n++] = (u8)(i - 1);
            chain[n++] = 0x60;
            chain[n++] = 0;
            chain[n++] = 0;
        }
        r = unitmod(F3, 0, 1, chain, (i32)n, -1);
        if (len == SWASHM_MAXSUBDEPTH) {
            expect(unitverdict(r, SWASHM_OK, ""));
            expect(r.module && vtsub(r.module, vtref((u32)len, 0),
                                                vtref(0, 0)));
        } else {
            LIM(r, "subtype depth too large");
        }
    }

    unit_subdisplay();
}

// The canonical registry with rec groups and declared supertypes, and
// cvsub, cvcheck between modules and hosts (M9).
static void unit_cvsub()
{
    alignas(16) static byte mem[1<<16];
    swashm_Store *s = unitstore(mem, countof(mem));
    swashm_Type   empty = 0;
    CanonType    *h     = canonhost(s, &empty, 0, 0, 0);    // ()->(), final

    swashm_Load r = MOD3(SEC(1, "\x04"                // groups
        "\x50\x00\x60\x01\x64\x73\x00"           // 0: sub (ref nofunc)->()
        "\x4e\x02"
          "\x50\x01\x00\x60\x01\x64\x02\x00"    // 1 <: 0: (ref 2)->()
          "\x60\x01\x64\x01\x00"                 // 2: (ref 1)->()
        "\x60\x00\x00"                           // 3: ()->(), the host's
        "\x4f\x01\x01\x60\x01\x64\x02\x00"));   // 4 <: 1, final
    expect(unitverdict(r, SWASHM_OK, ""));
    swashm_Module *m = r.module;
    if (!m) {
        return;
    }
    iz         need = canonbytes(s, m);
    byte      *beg  = s->region.beg;
    CanonType *map[5] = {};
    for (i32 g = 0; g < m->ntypes; g += m->types[g].ngroup) {
        planadd(s, m, g, map);
    }
    expect(s->region.beg-beg <= need);
    expect(map[3]==h && map[0]!=h && s->ntypes==5);
    expect(map[1]->group==map[1] && map[2]->group==map[1]);
    expect(map[2]->ingroup==1 && map[1]->depth==1 && map[4]->depth==2);
    expect(map[1]->supers[0]==map[0] && map[4]->supers[1]==map[1]);
    swashm_Type pc = (u64)VT_CONCRETE | SWASHM_CONCRETE;
    expect(map[1]->vals[0] == ((u64)VT_CONCRETE | CV_REC | 1ull<<CV_INDEX));
    expect(map[1]->cvs[0] == (VT_CONCRETE | (u64)map[2]->id<<CV_INDEX));
    expect(map[1]->sig[0] == (pc | SWASHM_NONNULL | (u64)map[2]->id<<32));
    expect(map[4]->vals[0] == (VT_CONCRETE | (u64)map[2]->id<<CV_INDEX));
    expect(canonsub(map[4], map[0]) && canonsub(map[4], map[1]));
    expect(canonsub(map[1], map[1]) && !canonsub(map[0], map[1]));
    expect(!canonsub(map[2], map[1]) && !canonsub(map[3], map[0]));

    // Another module's equal groups are the same canonical types
    alignas(16) static byte perm2[1<<16];
    swashm_Arena      p2   = {perm2, perm2 + countof(perm2)};
    swashm_LoadConfig conf = {F3, 0};
    swashm_Load       r2   = swashm_load(&p2, swashm_Arena{},
                                         swashm_Str{unitbuf, unitlen}, &conf);
    expect(r2.module != 0);
    if (r2.module) {
        i64 budget = 1000;
        expect(canonfind(s, r2.module, 0, 0, &budget) == map[0]);
        expect(!canonfind(s, r2.module, 1, 0, &budget));  // names 0: no map
        CanonType *found[5] = {map[0]};     // instantiate's phase 1
        expect(canonfind(s, r2.module, 1, found, &budget) == map[1]);
        found[1] = map[1];
        found[2] = map[2];
        expect(canonfind(s, r2.module, 4, found, &budget) == map[4]);
        beg = s->region.beg;
        CanonType *map2[5] = {};
        for (i32 g = 0; g < 5; g += r2.module->types[g].ngroup) {
            planadd(s, r2.module, g, map2);
        }
        expect(s->region.beg==beg && s->ntypes==5);
        for (i32 i = 0; i < 5; i++) {
            expect(map2[i] == map[i]);
        }
    }

    // cvsub: by the display, nullability, the abstract hierarchy
    u64 c0 = VT_CONCRETE | (u64)map[0]->id<<CV_INDEX;
    u64 c1 = VT_CONCRETE | (u64)map[1]->id<<CV_INDEX;
    u64 c3 = VT_CONCRETE | (u64)map[3]->id<<CV_INDEX;
    u64 c4 = VT_CONCRETE | (u64)map[4]->id<<CV_INDEX;
    u64 nl = VT_NULLABLE;
    expect(cvsub(s, c4, c0) && cvsub(s, c4, c1|nl) && cvsub(s, c1, c1));
    expect(!cvsub(s, c0, c4) && !cvsub(s, c1|nl, c1) && !cvsub(s, c3, c0));
    expect(cvsub(s, c0, HT_FUNC) && cvsub(s, c0|nl, VT_FUNCREF));
    expect(!cvsub(s, c0|nl, HT_FUNC) && !cvsub(s, c0, VT_EXTERNREF));
    expect(!cvsub(s, HT_FUNC, c0) && !cvsub(s, VT_FUNCREF, VT_EXTERNREF));
    expect(cvsub(s, HT_NOFUNC|nl, c0|nl) && !cvsub(s, HT_NOFUNC|nl, c0));
    expect(cvsub(s, HT_NOFUNC, c0) && !cvsub(s, HT_NOEXTERN, c0));
    expect(cvsub(s, HT_NOEXTERN|nl, VT_EXTERNREF));
    expect(cvsub(s, HT_FUNC, VT_FUNCREF) && !cvsub(s, VT_FUNCREF, HT_FUNC));
    expect(cvsub(s, VT_I32, VT_I32) && !cvsub(s, VT_I32, VT_I64));
    expect(!cvsub(s, VT_I32, VT_FUNCREF) && !cvsub(s, VT_FUNCREF, VT_V128));
    u64 gone = VT_CONCRETE | (u64)99<<CV_INDEX;     // no such id
    expect(cvsub(s, gone, gone) && !cvsub(s, gone, c0) && !cvsub(s, c0, gone));
    expect(!cvsub(s, gone, HT_FUNC) && !cvsub(s, HT_NOFUNC, gone));
    expect(!cvsub(0, c4, c0) && cvsub(0, c0, c0));

    // cvcheck: 3.0's host types, cvpublic their inverse
    swashm_Type tf  = SWASHM_FUNCREF | SWASHM_NONNULL;
    swashm_Type t4  = pc | (u64)map[4]->id<<32;
    swashm_Type t4n = t4 | SWASHM_NONNULL;
    expect(cvcheck(s, tf) == HT_FUNC);
    expect(cvcheck(s, SWASHM_EXTERNREF|SWASHM_NONNULL) == HT_EXTERN);
    expect(cvcheck(s, SWASHM_NULLFUNCREF) == (HT_NOFUNC|VT_NULLABLE));
    expect(cvcheck(s, SWASHM_NULLEXTERNREF|SWASHM_NONNULL) == HT_NOEXTERN);
    expect(cvcheck(s, t4) == (c4|nl) && cvcheck(s, t4n) == c4);
    expect(cvpublic(cvcheck(s, t4)) == t4 && cvpublic(c4) == t4n);
    expect(cvpublic(cvcheck(s, tf)) == tf);
    expect(!cvcheck(s, pc | 5ull<<32));
    expect(!cvcheck(0, t4) && !cvcheck(s, t4 & ~(u64)SWASHM_CONCRETE));
    expect(!cvcheck(s, pc | 99ull<<32));
    expect(!cvcheck(s, SWASHM_FUNCREF | SWASHM_CONCRETE));
    expect(!cvcheck(s, SWASHM_FUNCREF | (u64)1<<32));
    expect(!cvcheck(s, SWASHM_I32 | SWASHM_NONNULL));
    expect(!cvcheck(s, SWASHM_EXNREF | (u64)1<<32));          // M10
    expect(cvcheck(s, SWASHM_ANYREF) == (HT_ANY|VT_NULLABLE));  // M11
    expect(cvcheck(s, SWASHM_NULLREF|SWASHM_NONNULL) == HT_NONE);
    expect(!cvcheck(s, SWASHM_I31REF | (u64)1<<32));
    expect(!cvcheck(s, SWASHM_FUNCREF | 0x400));

    // A host type naming a module's: interned, found again
    CanonType *ht = canonhost(s, &t4n, 1, 0, 0);
    expect(ht && ht->vals[0]==c4 && ht->sig[0]==t4n);
    expect(canonhost(s, &t4n, 1, 0, 0) == ht);
}

// GC's types (M11, §11.8), loaded through the test hook until GC joins
// the implemented mask: struct and array decoding, layouts, subtyping
// with field variance, canonicalization, "non-function type", the
// function types' patterns, and the walker's 0xFB decoding. Layouts
// are checked at both granules: M11's 8 (8-byte header, fields at their
// size's alignment) and M12's 4 (4-byte header, nothing past 0 mod 4).
static_assert(GC_HEADER == GC_GRAIN, "the layout cases' two layouts");
enum : i32 { G4 = GC_GRAIN == 4 };
#define FG        (F3 | SWASHM_F_EXCEPTIONS | SWASHM_F_GC)
#define MODG(...) unitmod(FG, 0, __VA_ARGS__, -1)

static void unit_gcdecode()
{
    // Every storage kind, packed in order at its size's alignment
    swashm_Load r = MODG(SEC(1, "\x07"
        "\x5f\x09\x78\x01\x7f\x00\x77\x00\x7e\x01\x6e\x00\x6f\x00"
            "\x70\x00\x7b\x00\x69\x01"      // 0: i8 i32 i16 i64 any ext
                                            //    func v128 exn
        "\x5e\x78\x01"                      // 1: (array (mut i8))
        "\x5f\x00"                          // 2: (struct)
        "\x5e\x64\x02\x00"                  // 3: (array (ref 2))
        "\x60\x00\x00"                      // 4: () -> ()
        "\x5e\x63\x04\x00"                  // 5: (array (ref null 4))
        "\x5f\x02\x64\x06\x01\x7d\x00"));   // 6: (ref 6) f32: itself
    expect(unitverdict(r, SWASHM_OK, ""));
    if (r.module) {
        swashm_Module *m = r.module;
        DefType       *t = m->types;
        expect(m->features & SWASHM_F_GC);
        expect(t[0].kind==DT_STRUCT && t[0].nparams==9 && !t[0].nresults);
        static u32 const offs[2][9] = {
            {8, 12, 16, 24, 32, 40, 48, 56, 72},
            {4,  8, 12, 16, 24, 28, 36, 44, 60},
        };
        static u8  const kinds[9] = {GK_I8, GK_I32, GK_I16, GK_I64, GK_ANY,
                                     GK_EXTERN, GK_FUNC, GK_V128, GK_EXN};
        for (i32 i = 0; i < 9; i++) {
            expect(t[0].fields[i].off == offs[G4][i]);
            expect(t[0].fields[i].kind == kinds[i]);
        }
        expect(t[0].size == (G4 ? 68u : 80u));
        expect(t[0].fields[0].type==ST_I8 && t[0].fields[0].mut);
        expect(t[0].fields[2].type==ST_I16 && !t[0].fields[2].mut);
        expect(t[0].fields[4].type == (HT_ANY | VT_NULLABLE));
        expect(t[1].kind==DT_ARRAY && t[1].nparams==1 && t[1].size==1);
        expect(t[1].fields[0].kind==GK_I8 && !t[1].fields[0].off);
        expect(t[2].kind==DT_STRUCT && !t[2].nparams);
        expect(t[2].size == (u32)GC_HEADER);
        expect(t[3].size==4 && t[3].fields[0].kind==GK_ANY);
        expect(t[5].size==8 && t[5].fields[0].kind==GK_FUNC);
        expect(t[6].size==(G4 ? 12u : 16u) && t[6].fields[0].kind==GK_ANY);
        expect(t[6].fields[0].off == (u32)GC_HEADER);
        expect(t[6].fields[1].off == (G4 ? 8u : 12u));
        expect(!t[0].vals && !t[0].sig);

        // Subtyping in the any hierarchy
        expect(vtsub(m, vtref(0, 0), HT_STRUCT) && vtsub(m, vtref(1, 0), HT_EQ));
        expect(vtsub(m, vtref(1, 0), HT_ARRAY) && !vtsub(m, vtref(1, 0), HT_STRUCT));
        expect(!vtsub(m, vtref(4, 0), HT_ANY) && !vtsub(m, vtref(0, 0), HT_FUNC));
        expect(vtsub(m, HT_NONE, vtref(3, 0)) && !vtsub(m, HT_NOFUNC, vtref(3, 0)));
        expect(!vtsub(m, vtref(0, 0), vtref(2, 0)));

        // Patterns: no function type here traces anything
        expect(m->typepats && !m->nrefbits);
        for (i32 i = 0; i < 7; i++) {
            expect(m->typepats[2*i]==-1 && m->typepats[2*i+1]==-1);
        }
    }

    // Packed fields: i8 anywhere, i16 even, the rest to the granule;
    // sizes round up to it, and a subtype keeps its prefix's offsets
    r = MODG(SEC(1, "\x03"
        "\x50\x00\x5f\x05\x78\x00\x77\x00\x78\x00\x7e\x00\x78\x00"
                                            // 0: sub i8 i16 i8 i64 i8
        "\x50\x01\x00\x5f\x06\x78\x00\x77\x00\x78\x00\x7e\x00\x78\x00"
            "\x77\x00"                      // 1 <: 0: + i16
        "\x5f\x01\x78\x00"));               // 2: (struct i8)
    expect(unitverdict(r, SWASHM_OK, ""));
    if (r.module) {
        DefType *t = r.module->types;
        static u32 const offs[2][6] = {
            {8, 10, 12, 16, 24, 26},
            {4,  6,  8, 12, 20, 22},
        };
        for (i32 i = 0; i < 6; i++) {
            expect(i==5 || t[0].fields[i].off==offs[G4][i]);
            expect(t[1].fields[i].off == offs[G4][i]);
        }
        expect(t[0].size==(G4 ? 24u : 32u) && t[1].size==(G4 ? 24u : 32u));
        expect(t[2].size==(G4 ? 8u : 16u) && t[2].fields[0].off==(u32)GC_HEADER);
        for (i32 i = 0; i < 3; i++) {
            expect(t[i].size%GC_GRAIN == 0);
        }
    }

    // Canonicalization: equal groups share, mutability and packing count
    r = MODG(SEC(1, "\x06"
        "\x5f\x01\x7f\x01"                  // 0: (struct (mut i32))
        "\x5f\x01\x7f\x00"                  // 1: (struct i32)
        "\x5f\x01\x7f\x01"                  // 2: as 0
        "\x5f\x01\x78\x01"                  // 3: (struct (mut i8))
        "\x5e\x7f\x01"                      // 4: (array (mut i32))
        "\x4e\x01\x5f\x01\x63\x05\x01"));   // 5: rec (struct (mut (ref null 5)))
    expect(unitverdict(r, SWASHM_OK, ""));
    if (r.module) {
        DefType *t = r.module->types;
        expect(t[2].canon==0 && t[1].canon==1 && t[3].canon==3);
        expect(t[4].canon==4 && t[5].canon==5);
        expect(vtsub(r.module, vtref(2, 0), vtref(0, 0)));
        expect(!vtsub(r.module, vtref(1, 0), vtref(0, 0)));
    }

    // Declared supertypes: width and depth, mutable fields invariant
    r = MODG(SEC(1, "\x06"
        "\x50\x00\x5f\x01\x63\x6e\x00"      // 0: sub (struct anyref)
        "\x50\x01\x00\x5f\x02\x63\x6d\x00\x7e\x01"
                                            // 1 <: 0: eqref, (mut i64)
        "\x50\x00\x5e\x63\x6e\x00"          // 2: sub (array anyref)
        "\x4f\x01\x02\x5e\x64\x6b\x00"      // 3 <: 2: (ref struct), final
        "\x50\x00\x5f\x01\x63\x6e\x01"      // 4: sub (struct (mut anyref))
        "\x50\x01\x04\x5f\x01\x63\x6e\x01"));   // 5 <: 4: the same
    expect(unitverdict(r, SWASHM_OK, ""));
    if (r.module) {
        swashm_Module *m = r.module;
        DefType       *t = m->types;
        expect(t[1].super==0 && t[1].depth==1 && t[3].depth==1);
        expect(t[1].fields[0].off == t[0].fields[0].off);
        expect(t[1].size == (G4 ? 16u : 24u));
        expect(t[1].fields[1].off == (G4 ? 8u : 16u));
        expect(vtsub(m, vtref(1, 0), vtref(0, 1)) && !vtsub(m, vtref(0, 0),
                                                           vtref(1, 0)));
        expect(vtsub(m, vtref(3, 0), vtref(2, 0)) && vtsub(m, vtref(5, 0),
                                                          vtref(4, 0)));
        expect(vtsub(m, vtref(1, 0), HT_STRUCT) && !vtsub(m, vtref(3, 0),
                                                         HT_STRUCT));
    }
    INV(MODG(SEC(1, "\x02" "\x50\x00\x5f\x01\x63\x6e\x01"
                     "\x50\x01\x00\x5f\x01\x63\x6d\x01")),
        "sub type 1 does not match super type 0");  // mutable: invariant
    INV(MODG(SEC(1, "\x02" "\x50\x00\x5f\x01\x63\x6d\x00"
                     "\x50\x01\x00\x5f\x01\x63\x6e\x00")),
        "sub type 1 does not match super type 0");  // a supertype field
    INV(MODG(SEC(1, "\x02" "\x50\x00\x5f\x01\x7f\x00"
                     "\x50\x01\x00\x5f\x01\x7f\x01")),
        "sub type 1 does not match super type 0");  // mutability differs
    INV(MODG(SEC(1, "\x02" "\x50\x00\x5f\x02\x7f\x00\x7f\x00"
                     "\x50\x01\x00\x5f\x01\x7f\x00")),
        "sub type 1 does not match super type 0");  // fewer fields
    INV(MODG(SEC(1, "\x02" "\x50\x00\x5f\x01\x78\x00"
                     "\x50\x01\x00\x5f\x01\x7f\x00")),
        "sub type 1 does not match super type 0");  // packed vs i32
    INV(MODG(SEC(1, "\x02" "\x50\x00\x5e\x7f\x00"
                     "\x50\x01\x00\x5f\x01\x7f\x00")),
        "sub type 1 does not match super type 0");  // array vs struct
    INV(MODG(SEC(1, "\x02" "\x50\x00\x60\x00\x00"
                     "\x50\x01\x00\x5f\x00")),
        "sub type 1 does not match super type 0");  // func vs struct
    INV(MODG(SEC(1, "\x02" "\x5f\x00" "\x50\x01\x00\x5f\x00")),
        "sub type 1 has final super type 0");
    INV(MODG(SEC(1, "\x01" "\x5f\x01\x64\x03\x00")), "unknown type 3");
    INV(MODG(SEC(1, "\x01" "\x5e\x63\x01\x00")), "unknown type 1");

    // Decoding errors
    MAL(MODG(SEC(1, "\x01\x5f\x01\x40\x00")), "malformed storage type");
    MAL(MODG(SEC(1, "\x01\x5e\x63\x7a\x00")), "malformed storage type");
    MAL(MODG(SEC(1, "\x01\x5f\x01\x80\x00")),
        "integer representation too long");
    MAL(MODG(SEC(1, "\x01\x5f\x01\x7f\x02")), "malformed mutability");
    MAL(MODG(SEC(1, "\x01\x5f\x05\x7f\x00")), "length out of bounds");
    MAL(MODG(SEC(1, "\x01\x5e\x7f")),
        "unexpected end of section or function");
    // Without GC, struct and array types stay LIMIT
    LIM(MOD3(SEC(1, "\x01\x5f\x00")), "unsupported feature: gc");

    // Function types need function types
    INV(MODG(SEC(1, "\x01\x5f\x00"), SEC(3, "\x01\x00"),
             SEC(10, "\x01\x02\x00\x0b")),
        "non-function type 0");
    INV(MODG(SEC(1, "\x01\x5f\x00"), SEC(2, "\x01\x01m\x01" "f\x00\x00")),
        "non-function type 0");
    INV(MODG(SEC(1, "\x01\x5e\x7f\x00"), SEC(13, "\x01\x00\x00")),
        "non-function type 0");
    INV(MODG(SEC(1, "\x01\x5e\x7f\x00"),
             SEC(2, "\x01\x01m\x01" "t\x04\x00\x00")),
        "non-function type 0");

    // Patterns of function types: slots of traced types
    r = MODG(SEC(1, "\x04"
        "\x5f\x00"                          // 0: (struct)
        "\x60\x05\x7f\x6e\x7b\x6f\x63\x00\x01\x6c"
                                            // 1: (i32 any v128 extern
                                            //    (ref null 0)) -> i31
        "\x60\x05\x7f\x6e\x7b\x6f\x63\x00\x01\x6c"   // 2: as 1
        "\x60\x02\x70\x63\x03\x01\x69"));   // 3: (funcref (ref null 3))
                                            //    -> exnref
    expect(unitverdict(r, SWASHM_OK, ""));
    if (r.module) {
        swashm_Module *m = r.module;
        i32           *p = m->typepats;
        expect(m->nrefbits==2 && p[2]==0 && p[3]==-1);
        expect(m->refbits[0] == 0x32);      // slots 1, 4 and 5
        expect(p[0]==-1 && p[1]==-1 && p[4]==p[2] && p[5]==-1);
        expect(p[6]==-1 && p[7]==1 && m->refbits[1]==1);
    }

    // Past 32 slots, two words in front say which words have a bit
    r = MODG(SEC(1, "\x02"
        "\x60\x13\x6e\x7b\x7b\x7b\x7b\x7b\x7b\x7b\x7b\x7b\x7b\x7b\x7b"
            "\x7b\x7b\x7b\x7b\x7b\x6f"    // 0: (any v128 x17 extern)
            "\x12\x7b\x7b\x7b\x7b\x7b\x7b\x7b\x7b\x7b\x7b\x7b\x7b\x7b"
            "\x7b\x7b\x7b\x7b\x6e"        //    -> (v128 x17 any)
        "\x60\x01\x6e\x00"));            // 1: (any) -> ()
    expect(unitverdict(r, SWASHM_OK, ""));
    if (r.module) {
        swashm_Module *m = r.module;
        i32           *p = m->typepats;
        u32           *b = m->refbits;
        expect(m->nrefbits==9 && p[0]==2 && p[1]==6 && p[2]==8 && p[3]==-1);
        expect(b[0]==3 && !b[1] && b[2]==1 && b[3]==8);     // slots 0, 35
        expect(b[4]==2 && !b[5] && !b[6] && b[7]==4 && b[8]==1);    // 34
    }

    // The constant walker decodes 0xFB and asks consttype (M11 valid);
    // non-constant GC instructions and bad flags as ever
    r = MODG(SEC(1, "\x01\x5f\x00"),
             SEC(6, "\x01\x63\x00\x00\xfb\x01\x00\x0b"));
    expect(unitverdict(r, SWASHM_OK, ""));
    INV(MODG(SEC(1, "\x01\x5f\x01\x7f\x00"),
             SEC(6, "\x01\x7f\x00\xd0\x00\xfb\x02\x00\x00\x0b")),
        "constant expression required");
    MAL(MODG(SEC(6, "\x01\x7f\x00\xd0\x6e\xfb\x18\x04\x00\x6e\x6e\x0b")),
        "malformed br_on_cast flags");
    MAL(MODG(SEC(6, "\x01\x7f\x00\xfb\x1f\x0b")), "illegal opcode");
    LIM(MOD3(SEC(6, "\x01\x7f\x00\xfb\x1c\x0b")), "unsupported feature: gc");
    // array.new_data needs the data count section, as memory.init
    // (skimmed, behind an unknown function type)
    MAL(MODG(SEC(1, "\x02\x5e\x7f\x00\x60\x00\x00"), SEC(3, "\x01\x05"),
             SEC(10, "\x01\x0a\x00\x41\x00\x41\x00\xfb\x09\x00\x00\x0b")),
        "data count section required");

    // GC brings FUNCREFS, only when GC is implemented
    r = MODX(SWASHM_F_V2 | SWASHM_F_GC, 0, SEC(1, "\x01\x5f\x00"));
    expect(unitverdict(r, SWASHM_OK, ""));
    expect(r.module && (r.module->features & SWASHM_F_FUNCREFS));
}

// patnext and patlen find by a pattern's words, without a loop, what one
// over its slots finds: from every slot, for lengths around its words'
// ends and others, in patterns of up to 63 words, most of them zero
static void unit_patterns()
{
    static swashm_Module m;
    static ValType vals[1000];
    static u32     bits[1 + PAT_FRONT + 63];
    static u8      traced[2000];
    static i32     next[2001];
    m = swashm_Module{};
    m.features = SWASHM_F_V2 | SWASHM_F_FUNCREFS | SWASHM_F_GC;
    m.refbits  = bits;
    u64 rng = 1;
    auto rand = [&rng](i32 n) {
        rng = rng*0x5851f42d4c957f2dull + 0x14057b7ef767814full;
        return (i32)((rng>>33) % (u64)n);
    };
    i32 bad  = 0;
    i32 most = 0;
    for (i32 round = 0; round < 100; round++) {
        i32 n     = round ? 1 + rand(1000) : 1000;
        i32 rare  = 1 + rand(round%2 ? 4 : 500);
        i32 slots = 0;
        for (i32 i = 0; i < n; i++) {
            b32 ref = i==n-1 || !rand(rare);
            vals[i] = ref ? HT_ANY | VT_NULLABLE : rand(8) ? VT_V128 : VT_I32;
            traced[slots++] = (u8)ref;
            if (vals[i] == VT_V128) {
                traced[slots++] = 0;
            }
        }
        i32 words = typebits(&m, vals, n, 0);
        i32 front = slots>32 ? PAT_FRONT : 0;
        most = words>most ? words : most;
        bad += words != front + (slots + 31)/32;
        bad += typebits(&m, vals, n, bits+1) != words;
        for (i32 k = 0; k < 40; k++) {
            i32 len = 32*(1 + rand(slots/32 + 1)) - 1 + rand(3);
            len = k%2 && len<=slots ? len : 1 + rand(slots);
            i32 last = 0;
            next[len] = len;
            for (i32 j = len-1; j >= 0; j--) {
                next[j] = traced[j] ? j : next[j+1];
                last    = traced[j] && !last ? j+1 : last;
            }
            bad += patlen(&m, 1+front, len) != last;
            for (i32 j = 0; j <= len; j++) {
                bad += patnext(&m, 1+front, j, len) != next[j];
            }
        }
    }
    expect(!bad && most>60);
    expect(patnext(&m, -1, 7, 9)==7 && patnext(&m, -1, 9, 9)==9);
    expect(patlen(&m, -1, 9) == 9);
}

// A function type lists the slots of its traced parameters in its cvs, the
// exnrefs' first (canontraced), as many as it counts, and they are what a
// look at each parameter finds. The cvs are what they were but for that
static void unit_paramslots()
{
    static swashm_Type sig[2*SWASHM_MAXPARAMS];
    static u8 kind[2*SWASHM_MAXPARAMS];         // by slot: 1 traced, 2 exn
    alignas(64) static byte mem[8<<20];
    swashm_Arena  region = {mem, mem + countof(mem)};
    swashm_Store *s      = swashm_newstore(&region, 0);
    swashm_Type   some[] = {
        SWASHM_I32, SWASHM_V128, SWASHM_FUNCREF, SWASHM_I31REF,
        SWASHM_NULLEXTERNREF, SWASHM_ANYREF, SWASHM_EXTERNREF, SWASHM_EQREF,
        SWASHM_STRUCTREF|SWASHM_NONNULL, SWASHM_EXNREF, SWASHM_EXNREF,
    };
    u64 rng = 1;
    auto rand = [&rng](i32 n) {
        rng = rng*0x5851f42d4c957f2dull + 0x14057b7ef767814full;
        return (i32)((rng>>33) % (u64)n);
    };
    i32 bad  = 0;
    i32 both = 0;
    for (i32 round = 0; round < 300; round++) {
        i32 np    = round ? rand(rand(2) ? 9 : SWASHM_MAXPARAMS+1)
                          : SWASHM_MAXPARAMS;
        i32 nr    = rand(9);
        i32 few   = rand(3) ? countof(some) : 5 + rand(2);
        i32 count[3] = {};
        xset(kind, 0, sizeof(kind));
        for (i32 i = 0, k = 0; i < np+nr; i++) {
            i32 j = round ? rand(few) : i%2 ? 1 : countof(some)-1;
            sig[i] = some[j];
            if (i < np) {
                kind[k] = (u8)(j>=9 ? 2 : j>=5);
                count[kind[k]]++;
                k += sig[i]==SWASHM_V128 ? 2 : 1;
            }
        }
        CanonType *t = canonhost(s, sig, np, sig+np, nr);
        if (!t) {
            bad++;
            break;
        }
        bad  += t->pexns!=count[2] || t->ptraced!=count[1]+count[2];
        both += count[1] && count[2];
        for (i32 j = 0; j < t->ptraced; j++) {
            i32 slot = cvslot(t->cvs[j]);
            bad += kind[slot] != (j<t->pexns ? 2 : 1);
            kind[slot] = 0;                     // each once
        }
        for (i32 i = 0; i < np+nr; i++) {
            u64 cv = t->cvs[i];
            cvsetslot(&cv, 0);
            bad += cv!=t->vals[i] || cvpublic(t->cvs[i])!=sig[i];
        }
    }
    expect(!bad && both>50);
}

// Struct field limits: SWASHM_MAXFIELDS fields, GC_MAXSTRUCT bytes.
static void unit_gclimits()
{
    static u8 big[3*SWASHM_MAXFIELDS + 64];
    for (i32 n = 4095; n <= 4096; n++) {    // v128: GC_HEADER + 16n bytes
        iz k = 0;
        big[k++] = 1;
        big[k++] = 0x5f;
        big[k++] = (u8)(0x80 | (n & 0x7f));
        big[k++] = (u8)(n >> 7);
        for (i32 i = 0; i < n; i++) {
            big[k++] = 0x7b;
            big[k++] = 0;
        }
        swashm_Load r = unitmod(FG, 0, 1, big, (i32)k, -1);
        if (n == 4095) {
            expect(unitverdict(r, SWASHM_OK, ""));
            expect(r.module && r.module->types[0].size==GC_HEADER+16*4095);
        } else {
            LIM(r, "struct type too large");
        }
    }
    for (i32 n = SWASHM_MAXFIELDS; n <= SWASHM_MAXFIELDS+1; n++) {
        iz k = 0;
        big[k++] = 1;
        big[k++] = 0x5f;
        big[k++] = (u8)(0x80 | (n & 0x7f));
        big[k++] = (u8)(n >> 7);
        for (i32 i = 0; i < n; i++) {
            big[k++] = 0x78;                // i8: 10,000 bytes fit
            big[k++] = 0;
        }
        swashm_Load r = unitmod(FG, 0, 1, big, (i32)k, -1);
        if (n == SWASHM_MAXFIELDS) {
            expect(unitverdict(r, SWASHM_OK, ""));
        } else {
            LIM(r, "too many fields");
        }
    }
}

// Records in the store's type table (§11.8), sized by canonbytes and
// canonbound, through growth.
static void unit_gcrecords()
{
    alignas(16) static byte mem[1<<20];
    swashm_Store *s = unitstore(mem, countof(mem));

    swashm_Load r = MODG(SEC(1, "\x05"
        "\x50\x00\x5f\x02\x63\x6e\x01\x7f\x00"  // 0: sub (mut anyref) i32
        "\x4f\x01\x00\x5f\x03\x63\x6e\x01\x7f\x00\x69\x00"
                                            // 1 <: 0, final: + exnref
        "\x5e\x6f\x01"                      // 2: (array (mut externref))
        "\x5e\x7e\x00"                      // 3: (array i64)
        "\x60\x00\x00"));                   // 4: () -> ()
    expect(unitverdict(r, SWASHM_OK, ""));
    swashm_Module *m = r.module;
    if (!m) {
        return;
    }
    iz         need = canonbytes(s, m);
    byte      *beg  = s->region.beg;
    CanonType *map[5] = {};
    for (i32 g = 0; g < m->ntypes; g += m->types[g].ngroup) {
        planadd(s, m, g, map);
    }
    expect(s->region.beg-beg <= need && need<=canonbound(m));
    GcHeap *h   = &s->gc;
    u32    *tab = h->view.tab;
    expect(tab && h->captab==64 && h->view.tabmask==63 && h->exnfields);
    for (i32 i = h->captab; i < h->captab+GC_TABSLACK; i++) {
        expect(!tab[i]);
    }
    u32 *box = tab + GC_BOXREC;
    expect(box[GT_INFO] == ((u32)GR_START | GR_BOX | 1u<<7));
    expect(box[GT_SIZE] == GC_HEADER+8u);
    expect(box[GT_SIZE] == (G4 ? 12u : 16u));
    expect(box[GT_DISPLAY] == GC_BOXREC);
    expect(box[GT_DISPLAY+1] == ((u32)GC_HEADER<<4 | GK_I64));
    for (i32 i = 0; i < GC_BOXREC; i++) {
        expect(!tab[i]);
    }

    u32 r0 = map[0]->gcrec;
    u32 r1 = map[1]->gcrec;
    u32 r2 = map[2]->gcrec;
    u32 r3 = map[3]->gcrec;
    expect(r0==GC_FIRSTREC && !map[4]->gcrec);
    u32 *p  = tab + r0;
    u32  ho = GC_HEADER;            // anyref at ho, i32 at ho+4, exnref at
    u32  xo = G4 ? 12 : 16;         //   xo, sizes 12 and 20, or 16 and 24
    expect(p[GT_INFO]==((u32)GR_START | GR_STRUCT) && p[GT_SIZE]==ho+8);
    expect(p[GT_COUNT]==2 && p[GT_NTRACED]==1 && p[GT_DISPLAY]==r0);
    expect(p[GT_DISPLAY+1]==(ho<<4 | GK_ANY));
    expect(p[GT_DISPLAY+2]==((ho+4)<<4 | GK_I32));
    expect(p[GT_DISPLAY+3]==(ho<<4 | GK_ANY));
    expect(p[GT_DISPLAY+4]==map[0]->id && r1==r0+GT_DISPLAY+5);
    p = tab + r1;
    expect(p[GT_INFO] == ((u32)GR_START | GR_STRUCT | 1u<<7 | 1u<<8));
    expect(p[GT_SIZE] == (G4 ? 20u : 24u));
    expect(p[GT_COUNT]==3 && p[GT_NTRACED]==2);
    expect(p[GT_DISPLAY]==r0 && p[GT_DISPLAY+1]==r1);
    expect(p[GT_DISPLAY+4]==(xo<<4 | GK_EXN));
    expect(p[GT_DISPLAY+5]==(ho<<4 | GK_ANY));
    expect(p[GT_DISPLAY+6]==(xo<<4 | GK_EXN));
    expect(p[GT_DISPLAY+7]==map[1]->id && r2==r1+GT_DISPLAY+8);
    p = tab + r2;
    expect(p[GT_INFO] == ((u32)GR_START | GR_ARRAY | 1u<<7 | GR_MUT));
    expect(p[GT_SIZE] == 8);
    expect(p[GT_COUNT]==GK_EXTERN && p[GT_NTRACED]==1);
    expect(p[GT_DISPLAY] == r2);
    expect(p[GT_DISPLAY+1] == ((u32)GC_ARRAYHEADER<<4 | GK_EXTERN));
    expect(p[GT_DISPLAY+2]==map[2]->id && r3==r2+GT_DISPLAY+3);
    p = tab + r3;
    expect(p[GT_COUNT]==GK_I64 && !p[GT_NTRACED]);
    expect(p[GT_INFO] == ((u32)GR_START | GR_ARRAY | 1u<<7));  // immutable:
                                                    //   no GR_MUT
    expect(p[GT_DISPLAY+1]==map[3]->id && (i32)h->ntab==(i32)r3+GT_DISPLAY+2);
    expect(map[1]->vals[2] == VT_EXNREF);
    expect(map[0]->vals[0] == (u64)(HT_ANY | VT_NULLABLE | CV_MUT));
    expect(map[1]->depth==1 && map[1]->supers[0]==map[0]);

    // Again: nothing new. canontab is a no-op once there is a table
    beg = s->region.beg;
    CanonType *again[5] = {};
    for (i32 g = 0; g < m->ntypes; g++) {
        planadd(s, m, g, again);
    }
    canontab(s);
    expect(s->region.beg==beg && h->view.tab==tab && again[1]==map[1]);

    // Growth: 40 distinct structs of 4 traced fields, 15 words each
    static u8 many[1 + 40*16 + 8];
    iz n = 0;
    many[n++] = 40;
    for (i32 i = 0; i < 40; i++) {
        many[n++] = 0x5f;
        many[n++] = 5;
        for (i32 k = 0; k < 4; k++) {
            many[n++] = 0x63;
            many[n++] = 0x6e;
            many[n++] = (u8)(i>>k & 1);
        }
        many[n++] = (u8)(0x7f - i/16);  // a fifth, untraced field
        many[n++] = 0;
    }
    r = unitmod(FG, 0, 1, many, (i32)n, -1);
    expect(unitverdict(r, SWASHM_OK, ""));
    if (r.module) {
        m = r.module;
        need = canonbytes(s, m);
        beg  = s->region.beg;
        CanonType *big[40] = {};
        for (i32 g = 0; g < m->ntypes; g++) {
            planadd(s, m, g, big);
        }
        expect(s->region.beg-beg <= need && need<=canonbound(m));
        expect(h->captab==1024 && h->view.tabmask==1023);
        expect(h->view.tab[GC_BOXREC+(i32)GT_DISPLAY] == GC_BOXREC);
        expect(h->view.tab[map[1]->gcrec+GT_DISPLAY] == r0);
        b32 ok = 1;
        for (i32 i = 0; i < 40; i++) {
            u32 *q = h->view.tab + big[i]->gcrec;
            ok &= q[GT_NTRACED]==4 && q[GT_DISPLAY]==big[i]->gcrec;
        }
        expect(ok);
        for (i32 i = h->captab; i < h->captab+GC_TABSLACK; i++) {
            expect(!h->view.tab[i]);
        }
    }

    // A fresh store: canontab alone makes the box's table, and a GC
    // module without struct types still counts it
    alignas(16) static byte mem2[1<<16];
    swashm_Store *s2 = unitstore(mem2, countof(mem2));
    r = MODG(SEC(1, "\x01\x60\x00\x00"));
    if (r.module) {
        need = canonbytes(s2, r.module);
        beg  = s2->region.beg;
        canontab(s2);
        expect(s2->region.beg-beg<=need && need<=canonbound(r.module));
        expect(s2->gc.captab==64 && s2->gc.ntab==GC_FIRSTREC);
        expect(s2->gc.view.tab[GC_BOXREC+(i32)GT_INFO] ==
               ((u32)GR_START | GR_BOX | 1u<<7));
    }
    r = MOD3(SEC(1, "\x01\x60\x00\x00"));
    expect(r.module && !canontabbytes(0, r.module));
}

// The type of an object's record (gccanon, for swashm_gcget and gcinfo)
// comes from the record: a store holds 1,200 function types, which have
// none, and a struct, its subtype and an array far apart among them, and
// no type but the one is looked at. Every other place in the table, the
// box's record too, names none, whatever word after it is a type's id.
static void unit_gccanon()
{
    enum { N = 1200 };
    static u8 buf[8 + 4 + 2 + 9*(N + 3)];
    UnitMod   b  = {buf, 0, countof(buf), 0};
    i32       at[3];                        // the GC types' indexes
    i32       n  = 0;
    for (i32 i = 0; i < 8; i++) {
        umbyte(&b, (u8)WASMHDR[i]);
    }
    umbegin(&b, 1);
    umu32(&b, N + 3);
    for (i32 i = 0; i < N+3; i++) {
        if (i==500 || i==900) {
            // (sub (struct (field anyref) (field i32))), then a final
            // subtype of it with an exnref more
            at[n] = i;
            umbyte(&b, n ? 0x4f : 0x50);
            umbyte(&b, (u32)n);
            if (n) {
                umu32(&b, (u32)at[0]);
            }
            umbyte(&b, 0x5f);
            umbyte(&b, (u32)(2 + n));
            umbyte(&b, 0x6e);
            umbyte(&b, 0);
            umbyte(&b, 0x7f);
            umbyte(&b, 0);
            if (n++) {
                umbyte(&b, 0x69);
                umbyte(&b, 0);
            }
        } else if (i == N+2) {              // (array (mut externref))
            at[n++] = i;
            umbyte(&b, 0x5e);
            umbyte(&b, 0x6f);
            umbyte(&b, 1);
        } else {                            // a function of its own
            umbyte(&b, 0x60);
            umbyte(&b, 6);
            for (i32 k = 0; k < 6; k++) {
                umbyte(&b, (u32)(0x7f - (i>>(2*k) & 3)));
            }
            umbyte(&b, 0);
        }
    }
    umend(&b);
    expect(b.len<b.cap && n==3);
    swashm_Load r = unitload((char *)buf, b.len);
    expect(unitverdict(r, SWASHM_OK, ""));
    alignas(64) static byte mem[4<<20];
    swashm_Arena   region = {mem, mem + countof(mem)};
    swashm_Store  *s      = swashm_newstore(&region, 0);
    swashm_Module *m      = r.module;
    swashm_Type    last   = m ? swashm_storetype(s, m, N+2, 0) : 0;
    expect(last != 0);
    if (!last) {
        return;
    }
    static CanonType *types[N+3];
    expect(s->ntypes == N+3);
    xcpy(types, s->byid, sizeof(types));
    u32 *tab = s->gc.view.tab;
    b32  ids = 1;
    for (i32 k = 0; k < 3; k++) {
        CanonType *t = types[at[k]];
        i32        w = GT_DISPLAY + t->depth + 1 + (t->kind==DT_STRUCT ?
                       t->nparams : 0) + (i32)tab[t->gcrec+GT_NTRACED];
        ids &= t->depth==(k==1) && tab[t->gcrec+w]==(u32)at[k];
    }
    expect(ids);
    for (i32 k = 0; ids && k<3; k++) {
        CanonType *t = types[at[k]];
        xset(s->byid, 0, sizeof(types));
        s->byid[at[k]] = t;
        expect(gccanon(s, t->gcrec) == t);
        xcpy(s->byid, types, sizeof(types));
    }
    i32 found = 0;
    b32 ok    = 1;
    for (i32 rec = 0; ids && rec<s->gc.ntab; rec++) {
        CanonType *c = gccanon(s, (u32)rec);
        found += c != 0;
        ok    &= !c || c->gcrec==(u32)rec;
        for (i32 w = rec+GT_DISPLAY+1; !c && w<s->gc.ntab; w++) {
            u32 keep = tab[w];
            tab[w] = types[at[0]]->id;
            ok    &= !gccanon(s, (u32)rec);
            tab[w] = keep;
        }
    }
    expect(ok && found==3);
}

// A header names a record only by its first cell (GR_START), though a
// module's types can make another one look like it. A struct's i32 fields
// at 4, 8, 12 and on are the words 66, 130, 194 and on. Behind another of
// some 358 fields, the second one's cell is 386, and reads as an array's
// GT_INFO at depth 0, whose display would then hold the sixth one's word:
// 386. An object with that header is none to the collector, which leaves
// a word that names it alone, nor to the host's readers.
static void unit_gcstart()
{
    alignas(64) static byte mem[1<<20];
    static u8 types[1024];
    i32 looks = 0;
    for (i32 n = 350; n < 366; n++) {
        i32 nfields[] = {n, 8};
        iz  len       = 0;
        types[len++] = 3;
        for (i32 t = 0; t < 2; t++) {
            types[len++] = 0x5f;
            types[len++] = (u8)(0x80 | (nfields[t] & 0x7f));
            types[len++] = (u8)(nfields[t] >> 7);
            for (i32 i = 0; i < nfields[t]; i++) {
                types[len++] = 0x7f;
                types[len++] = 0;
            }
        }
        types[len++] = 0x5e;                    // (array (mut i32))
        types[len++] = 0x7f;
        types[len++] = 1;
        swashm_Load r = unitmod(FG, 0, 1, types, (i32)len, -1);
        expect(unitverdict(r, SWASHM_OK, ""));
        swashm_Arena  region = {mem, mem + countof(mem)};
        swashm_Store *s      = swashm_newstore(&region, 0);
        CanonType    *map[3] = {};
        for (i32 t = 0; r.module && t<3; t++) {
            planadd(s, r.module, t, map);
        }
        if (!map[2] || !gcinit(s)) {
            expect(0);
            return;
        }

        // Every cell as the header of an object in an array's elements
        GcHeap *g    = &s->gc;
        u32    *tab  = g->view.tab;
        u32     ntab = (u32)g->ntab;
        u32     fake = 0;
        b32     ok   = 1;
        u64     w    = gcnew(s, map[2]->gcrec, 1024) - GC_ARRAYHEADER;
        for (u32 rec = 0; rec < ntab+4; rec++) {
            b32 start = rec == (u32)GC_BOXREC;
            for (i32 t = 0; t < 3; t++) {
                start |= rec == map[t]->gcrec;
            }
            GcRec c;
            GcObj o;
            gcstore32(g->view.top - w, rec);
            ok &= !gcrecord(g, rec, &c) == !start;
            ok &= !gcobject(g, w, &o) == !start;
            ok &= (swashm_gckind(s, w) >= 0) == start;
            u32 own = rec + GT_DISPLAY + (tab[rec]>>8 & 0xff);
            if (!start && rec && own<ntab && tab[own]==rec) {
                fake = rec;
                looks++;
            }
        }
        expect(ok);
        if (fake) {
            gcstore32(g->view.top - w, fake);
            i32 root = gchold(s, w);
            expect(!swashm_testgc(s).livebytes && gcheld(s, root)==w);
        }
    }
    expect(looks);
}

// GR_MUT in GT_INFO (M13, swashm_arrayview): set for an array of mutable
// elements, packed, numeric or reference, final or not, a subtype's
// too; never for an immutable array or a struct, mutable fields or not
static void unit_gcmut()
{
    alignas(16) static byte mem[1<<16];
    swashm_Store *s = unitstore(mem, countof(mem));
    swashm_Load r = MODG(SEC(1, "\x07"
        "\x5e\x78\x01"                      // 0: (array (mut i8))
        "\x5e\x77\x00"                      // 1: (array i16)
        "\x5f\x02\x7f\x01\x7e\x01"          // 2: (struct (mut i32) (mut i64))
        "\x50\x00\x5e\x7c\x01"              // 3: (sub (array (mut f64)))
        "\x4f\x01\x03\x5e\x7c\x01"          // 4: (sub final 3 (array (mut f64)))
        "\x5e\x63\x6e\x01"                  // 5: (array (mut anyref))
        "\x5f\x00"));                       // 6: (struct)
    expect(unitverdict(r, SWASHM_OK, ""));
    swashm_Module *m = r.module;
    if (!m) {
        return;
    }
    CanonType *map[7] = {};
    for (i32 g = 0; g < m->ntypes; g += m->types[g].ngroup) {
        planadd(s, m, g, map);
    }
    u32 *tab = s->gc.view.tab;
    u32  fin = 1u<<7;
    u32  want[7] = {
        GR_ARRAY | fin | GR_MUT,
        GR_ARRAY | fin,
        GR_STRUCT | fin,
        (u32)GR_ARRAY | GR_MUT,
        GR_ARRAY | fin | 1u<<8 | GR_MUT,
        GR_ARRAY | fin | GR_MUT,
        GR_STRUCT | fin,
    };
    expect(tab != 0);
    for (i32 i = 0; tab && i < 7; i++) {
        expect(map[i] && map[i]->gcrec);
        expect(tab[map[i]->gcrec+GT_INFO] == (GR_START | want[i]));
    }
    if (tab) {
        expect(tab[map[0]->gcrec+GT_COUNT]==GK_I8 &&
               tab[map[0]->gcrec+GT_SIZE]==1);
        expect(tab[map[1]->gcrec+GT_COUNT]==GK_I16 &&
               tab[map[1]->gcrec+GT_SIZE]==2);
        expect(!(tab[GC_BOXREC+(i32)GT_INFO] & GR_MUT));
        GcRec c;                            // the bit leaves kind and depth
        expect(gcrecord(&s->gc, map[4]->gcrec, &c));
        expect(c.kind==GR_ARRAY && c.depth==1);
    }
}

static void unit_gctypes()
{
    unit_gcdecode();
    unit_patterns();
    unit_paramslots();
    unit_gclimits();
    unit_gcrecords();
    unit_gccanon();
    unit_gcstart();
    unit_gcmut();
}

static void unit_types()
{
    unit_vtsub();
    unit_typecanon();
    unit_registry();
    unit_canonmodule();
    unit_wordhash();
    unit_registrychain();
    unit_collisions();
    unit_cv();
    unit_readers();
    unit_rectypes();
    unit_cvsub();
    unit_gctypes();
}
