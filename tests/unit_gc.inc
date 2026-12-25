// unit_gc.inc: unit tests for the GC heap (M11, §11.8): the cage and its
// claim, allocation, the collector's phases, forwarding, roots, the
// fuel of collections, stress mode and the heap verifier (§9.3), and
// callhostfn's view exchange (unit_gchostview, M11 interp)
//
// Included by unit.cpp, which provides expect and has included the whole
// unity build. Owner: M11 heap. The contract's own checks first pin the
// layout constants every agent shares.
//
// The heap is tested below the validator, the translator and the GC
// handlers: a real store with a hand-built type table (records as
// types.cpp lays them out, §11.8), objects made by gcnew or by the
// handlers' bump done by hand after gcalloc, and for frames unit_exn's
// hand-linked IR with exact maps written out (CodeGc).
//
// This is free and unencumbered software released into the public domain.

// gu's layouts, by GC_HEADER and GC_GRAIN (§11.8's footprint, M12),
// as types.cpp lays them out: a node {next any, val i32, ext extern},
// its subtype + {more any}, a struct of one exnref, and the box.
static constexpr u64 GU_NEXT = GC_HEADER;
static constexpr u64 GU_VAL  = GC_HEADER + 4;
static constexpr u64 GU_EXT  = GC_HEADER + 8;
static constexpr u64 GU_MORE = GC_HEADER + 16;
static constexpr u64 GU_NODE = GC_HEADER + 16;          // 24, or 20
static constexpr u64 GU_SUB  = (GC_HEADER + 20 + GC_GRAIN-1) & ~(GC_GRAIN-1);
static constexpr u64 GU_EXN  = GC_HEADER;
static constexpr u64 GU_EXS  = GC_HEADER + 8;
static constexpr u64 GU_BOX  = GC_HEADER + 8;
static constexpr u64 GU_ELEM = GC_ARRAYHEADER;

struct GcUnit {
    swashm_Arena region;            // reused by every gureset
    swashm_Store *s;
    u32           node;             // GU_NODE bytes
    u32           sub;              // node's subtype, GU_SUB bytes
    u32           aref;             // array of anyref
    u32           ai64;             // array of i64
    u32           ai8;              // array of i8
    u32           exs;              // {e exnref}
    u64           rng;

    // the host functions'
    i32           mode;
    u64           word;
    u64           seen[4];
    swashm_TestGc collected;
};
static GcUnit gu;

static u64 gurand(u64 n)
{
    gu.rng = gu.rng*0x5851f42d4c957f2dull + 0x14057b7ef767814full;
    u64 r = gu.rng >> 31;
    return n ? r%n : r;
}

static u32 gurecord(swashm_Store *s, u32 kind, u32 *supers, u32 depth,
                    u32 size, u32 count, u32 *fields, u32 *traced,
                    u32 ntraced)
{
    GcHeap *g = &s->gc;
    u32     r = (u32)g->ntab;
    u32    *t = g->view.tab + r;
    t[GT_INFO]    = GR_START | kind | depth<<8;
    t[GT_SIZE]    = size;
    t[GT_COUNT]   = count;
    t[GT_NTRACED] = ntraced;
    for (u32 d = 0; d < depth; d++) {
        t[GT_DISPLAY+d] = supers[d];
    }
    t[GT_DISPLAY+depth] = r;
    u32 k = GT_DISPLAY + depth + 1;
    for (u32 i = 0; kind!=GR_ARRAY && i<count; i++) {
        t[k++] = fields[i];
    }
    for (u32 i = 0; kind!=GR_ARRAY && i<ntraced; i++) {
        t[k++] = traced[i];
    }
    g->ntab = (i32)(r + k);
    return r;
}

// The type table of s, as types.cpp would register it: the box at
// GC_BOXREC, then gu's types from GC_FIRSTREC.
static void gutable(swashm_Store *s)
{
    GcHeap *g   = &s->gc;
    i32     cap = 256;
    u32    *tab = make<u32>(&s->region, cap + GC_TABSLACK);
    if (!tab) {
        __builtin_trap();
    }
    g->view.tab     = tab;
    g->view.tabmask = (u32)cap - 1;
    g->captab       = cap;
    g->ntab         = GC_BOXREC;
    u32 boxf[] = {GC_HEADER<<4 | GK_I64};
    expect(gurecord(s, GR_BOX, 0, 0, GU_BOX, 1, boxf, 0, 0) == GC_BOXREC);
    g->ntab = GC_FIRSTREC;

    u32 nodef[] = {GU_NEXT<<4|GK_ANY, GU_VAL<<4|GK_I32, GU_EXT<<4|GK_EXTERN};
    u32 nodet[] = {GU_NEXT<<4|GK_ANY, GU_EXT<<4|GK_EXTERN};
    gu.node = gurecord(s, GR_STRUCT, 0, 0, GU_NODE, 3, nodef, nodet, 2);
    u32 subf[] = {GU_NEXT<<4|GK_ANY, GU_VAL<<4|GK_I32, GU_EXT<<4|GK_EXTERN,
                  GU_MORE<<4|GK_ANY};
    u32 subt[] = {GU_NEXT<<4|GK_ANY, GU_EXT<<4|GK_EXTERN, GU_MORE<<4|GK_ANY};
    u32 subs[] = {gu.node};
    gu.sub  = gurecord(s, GR_STRUCT, subs, 1, GU_SUB, 4, subf, subt, 3);
    gu.aref = gurecord(s, GR_ARRAY, 0, 0, 4, GK_ANY, 0, 0, 1);
    gu.ai64 = gurecord(s, GR_ARRAY, 0, 0, 8, GK_I64, 0, 0, 0);
    gu.ai8  = gurecord(s, GR_ARRAY, 0, 0, 1, GK_I8, 0, 0, 0);
    u32 exsf[] = {GU_EXN<<4 | GK_EXN};
    gu.exs  = gurecord(s, GR_STRUCT | 1<<7, 0, 0, GU_EXS, 1, exsf, exsf, 1);
}

// A fresh store in gu's region with a cage and the table.
static swashm_Store *gureset(iz len = 4<<20)
{
    if (!gu.region.beg) {
        gu.region = storeregion(8<<20);
    }
    swashm_Arena region = gu.region;
    region.end = region.beg + len;
    gu.s = swashm_newstore(&region, 0);
    if (!gu.s) {
        __builtin_trap();
    }
    gutable(gu.s);
    expect(gcinit(gu.s));
    return gu.s;
}

static u8 *guat(swashm_Store *s, u64 w, u64 off)
{
    return s->gc.view.top - w + off;
}

static u32 guget32(swashm_Store *s, u64 w, u64 off)
{
    return gcload32(guat(s, w, off));
}

static void guset32(swashm_Store *s, u64 w, u64 off, u32 v)
{
    gcstore32(guat(s, w, off), v);
}

static u64 guget64(swashm_Store *s, u64 w, u64 off)
{
    return gcload64(guat(s, w, off));
}

static void guset64(swashm_Store *s, u64 w, u64 off, u64 v)
{
    gcstore64(guat(s, w, off), v);
}

// A node of value v whose next is w.
static u64 gunode(swashm_Store *s, u32 v, u64 next)
{
    u64 n = gcnew(s, gu.node, 0);
    if (n) {
        guset32(s, n, GU_NEXT, (u32)next);
        guset32(s, n, GU_VAL, v);
    }
    return n;
}

// The handlers' bump, done by hand on x->gc: gcalloc first when the
// object won't fit below limit. Returns the word or 0 (SWASHM_OOM).
static u64 gubump(swashm_Exec *x, u32 rec, u32 len, u64 b)
{
    if (x->gc.ext+b>x->gc.limit && gcalloc(x, b)!=SWASHM_OK) {
        return 0;
    }
    expect(x->gc.ext+b <= x->gc.limit);
    u64 e = x->gc.ext + b;
    u8 *p = x->gc.top - e;
    gcstore32(p, rec);
    xset(p+4, 0, (iz)(b - 4));
    if ((x->gc.tab[rec+GT_INFO] & 0x7f) == GR_ARRAY) {
        gcstore32(p+4, len);
    }
    x->gc.ext = e;
    return e;
}


// Constants, the claim's arithmetic, the cage's creation
static void unit_gcclaim()
{
    for (u64 avail = 0; avail < 300000; avail += avail<20000 ? 1 : 7) {
        u64 l = gcroomfor(avail);
        expect(l%8 == 0);
        expect(!l || l+gcreserve(l)<=avail);
        expect(l+8+gcreserve(l+8) > avail);
    }
    expect(gcroomfor((u64)1<<40) + gcreserve(gcroomfor((u64)1<<40)) <=
           (u64)1<<40);

    // swashm_gcbytes' arithmetic (§3.8)
    expect(gcbound(-1, 0, 0)==-1 && gcbound(0, -1, 0)==-1);
    expect(gcbound(0, 0, -1) == -1);
    u64 e0 = GC_PAD + GC_MINTHRESH + GC_YOUNG;  // M12: + the nursery
    expect(gcbound(0, 0, 0) == (iz)(e0 + gcreserve(e0)));
    u64 e1 = GC_PAD + 200002 + 6 + GC_YOUNG;    // rounded up to 8
    expect(gcbound(100001, 0, 0) == (iz)(e1 + gcreserve(e1)));
    u64 e2 = GC_PAD + 1000 + 8*100000 + GC_YOUNG;
    expect(gcbound(1000, 0, 100000) ==      // and the host's list of roots
           (iz)(e2 + gcreserve(e2)) + 100000*4*(iz)sizeof(u64));
    u64 e3 = GC_PAD + GC_MINTHRESH + 8;         // young 1: a granule, 8
    expect(gcbound(0, 1, 0) == (iz)(e3 + gcreserve(e3)));
    u64 e4 = GC_PAD + GC_MINTHRESH + (1<<20);
    expect(gcbound(0, 1<<20, 0) == (iz)(e4 + gcreserve(e4)));
    expect(gcbound((i64)1<<62, 0, (i64)1<<62) == satsize((u64)-1));
    expect(swashm_gcbytes(0, 0, 0) == gcbound(0, 0, 0));

    // gcinit: the pad and its reserve below the region's end, the claim's
    // equation; a second call does nothing
    swashm_Arena region = storeregion(1<<20);
    region.end -= 3;                    // an unaligned end
    swashm_Store *s = swashm_newstore(&region, 0);
    expect(s && !gccaged(&s->gc) && gcverify(s));     // the stand-in
    byte *end = s->region.end;
    expect(gcinit(s));
    u8 *top = s->gc.view.top;
    expect((uptr)top%8==0 && (byte *)top<=end && end-(byte *)top<8);
    expect(s->gc.view.ext==GC_PAD && s->gc.view.limit==GC_PAD);
    expect(s->region.end == gcclaimend(top, GC_PAD));
    expect(gcinit(s) && s->gc.view.top==top);
    expect(gcverify(s));
    expect(!gcnew(s, gu.node, 0));      // no table: no record
    expect(swashm_testgc(s).verified && s->gc.view.ext==GC_PAD);

    // Not enough region: nothing changes
    swashm_Arena small = storeregion(64<<10);
    swashm_Store *t = swashm_newstore(&small, 0);
    byte *tend = t->region.end;
    expect(t && !gcinit(t) && !gccaged(&t->gc) && t->region.end==tend);
    expect(!swashm_testgc(t).work && gcverify(t));
}

// Objects, host roots, a list compacted in place
static void unit_gccompact()
{
    swashm_Store *s = gureset();
    GcHeap       *g = &s->gc;

    // A list of 100 nodes, the newest first, with garbage between
    u64 head = 0;
    for (u32 i = 0; i < 100; i++) {
        expect(gunode(s, 1000+i, 0));           // garbage
        head = gunode(s, i, head);
        expect(head);
    }
    u64 ext = g->view.ext;
    expect(ext == GC_PAD + 200*GU_NODE);
    expect(head == ext - 0);                    // the newest is at ext
    expect(guget32(s, head, 0) == gu.node);
    i32 root = gchold(s, head);
    expect(root == 1 && gcheld(s, root)==head);
    expect(gcverify(s));

    swashm_TestGc c = swashm_testgc(s);
    expect(c.verified && c.collections==1);
    expect(c.livebytes==100*GU_NODE && c.extent==GC_PAD+100*GU_NODE);
    expect(g->live==100*GU_NODE && g->threshold==GC_MINTHRESH);
    expect(g->view.old == g->view.ext);
    expect(s->region.end == gcclaimend(g->view.top, g->claim));
    expect(g->claim == GC_PAD + 100*GU_NODE + GC_MINTHRESH + GC_YOUNG);
    expect(g->view.limit == GC_PAD + 100*GU_NODE + GC_YOUNG);
    u64 w = gcheld(s, root);
    expect(w == GC_PAD + 100*GU_NODE);          // still the newest
    for (i32 i = 99; i >= 0; i--) {
        expect(w && guget32(s, w, GU_VAL)==(u32)i);
        w = guget32(s, w, GU_NEXT);
    }
    expect(!w);

    // Again: nothing moves
    u64 before = gcheld(s, root);
    c = swashm_testgc(s);
    expect(c.verified && gcheld(s, root)==before && c.livebytes==100*GU_NODE);

    // The host's roots: a free entry is odd and reused first
    i32 r2 = gchold(s, 0);
    i32 r3 = gchold(s, swashm_i31(7));
    expect(r2==2 && r3==3 && gcheld(s, 3)==swashm_i31(7));
    gcdrop(s, r2);
    expect(g->roots[1]&1 && g->freeroot==1 && !gcheld(s, r2));
    expect(gchold(s, 5) == 2 && g->freeroot==-1);
    gcdrop(s, 3);
    gcdrop(s, 2);
    expect(gchold(s, 0)==2 && gchold(s, 0)==3 && gchold(s, 0)==4);
    expect(!gcheld(s, 0) && !gcheld(s, 99));
    gcdrop(s, 99);                              // ignored
    gcdrop(s, 1);
    c = swashm_testgc(s);
    expect(c.verified && c.livebytes==0 && c.extent==GC_PAD);
    expect(g->view.limit == GC_PAD + GC_YOUNG);
    expect(g->claim == GC_PAD + GC_MINTHRESH + GC_YOUNG);

    // The traced globals, tables and spans hold objects too, and an
    // externalized word in an extern field is updated
    u64 a = gunode(s, 1, 0);
    u64 b = gunode(s, 2, 0);
    expect(gunode(s, 3, 0));                    // garbage
    u64 d = gunode(s, 4, 0);
    u64 e = gunode(s, 5, 0);
    guset64(s, a, GU_EXT, b);                   // a.ext = b, externalized
    swashm_Global *gl = make<swashm_Global>(&s->region);
    swashm_Table  *tb = make<swashm_Table>(&s->region);
    u64 *elems = make<u64>(&s->region, 3);
    u64 *span  = make<u64>(&s->region, 2);
    expect(gl && tb && elems && span);
    gl->val[0] = a;
    tb->elems  = elems;
    tb->size   = 3;
    elems[0]   = d;
    elems[1]   = swashm_i31(-1);
    elems[2]   = (u64)1<<40 | 2;                // a host externref
    span[0]    = e;
    span[1]    = e;
    expect(gcroot(s, gl, 0) && gcroot(s, 0, tb) && gcspan(s, span, 2, 0, 0));
    expect(g->nglobals==1 && g->ntables==1 && g->nspans==1);
    c = swashm_testgc(s);
    expect(c.verified && c.livebytes==4*GU_NODE);
    expect(gl->val[0] == GC_PAD+GU_NODE);
    expect(guget64(s, gl->val[0], GU_EXT) == GC_PAD+2*GU_NODE);
    expect(guget32(s, GC_PAD+2*GU_NODE, GU_VAL) == 2);
    expect(elems[0]==GC_PAD+3*GU_NODE && guget32(s, elems[0], GU_VAL)==4);
    expect(elems[1]==swashm_i31(-1) && elems[2]==((u64)1<<40 | 2));
    expect(span[0]==GC_PAD+4*GU_NODE && span[1]==span[0]);
    span[0] = span[1] = 0;
    gl->val[0] = elems[0] = 0;
    c = swashm_testgc(s);
    expect(c.verified && !c.livebytes);
}

// The mark stack's overflow, and the finger rule: an array newer than
// GC_STACK nodes, each of which has a field, so each is pushed behind the
// finger, or spilled; and an old node, spilled, pointing at a newer one
// than the pass went through. unit_gcspill has what the overflow costs
static void unit_gcoverflow()
{
    swashm_Store *s = gureset(8<<20);
    i32 n = 3*GC_STACK;
    u64 *nodes = make<u64>(&s->region, n);
    expect(nodes);
    for (i32 i = 0; i < n; i++) {
        nodes[i] = gunode(s, (u32)i, i ? nodes[i-1] : 0);
        expect(nodes[i] && gunode(s, 0, 0));    // and garbage
    }
    u64 arr = gcnew(s, gu.aref, (u32)n);
    expect(arr);
    for (i32 i = 0; i < n; i++) {
        guset32(s, arr, GU_ELEM+4*(u64)i, (u32)nodes[n-1-i]);
    }
    // an old node pointing forward, at a new one only it reaches, and
    // that at another
    u64 end = gunode(s, 78, 0);
    u64 fwd = gunode(s, 77, end);
    expect(end && fwd);
    guset32(s, nodes[0], GU_NEXT, (u32)fwd);
    i32 root = gchold(s, arr);
    swashm_TestGc c = swashm_testgc(s);
    expect(c.verified);
    expect(c.livebytes == (long long)(n*GU_NODE + 2*GU_NODE +
                                      gcround(GU_ELEM + 4*(u64)n)));
    u64 a = gcheld(s, root);
    expect(a == (u64)c.extent - 2*GU_NODE);     // these are newer still
    for (i32 i = 0; i < n; i++) {
        u64 w = guget32(s, a, GU_ELEM+4*(u64)i);
        expect(guget32(s, w, GU_VAL) == (u32)(n-1-i));
        u64 next = guget32(s, w, GU_NEXT);
        if (i == n-1) {
            expect(guget32(s, next, GU_VAL) == 77);
            next = guget32(s, next, GU_NEXT);
            expect(next && guget32(s, next, GU_VAL)==78);
        } else {
            expect(guget32(s, next, GU_VAL) == (u32)(n-2-i));
        }
    }
    gcdrop(s, root);
    expect(!swashm_testgc(s).livebytes);

    // Two spills into one bitmap word, that of three nodes in a row, each
    // of a node that alone names another: the first while the pass is
    // there, at the third node, whose array fills the stack; the second
    // when it is at a newer such array
    s     = gureset(8<<20);
    nodes = make<u64>(&s->region, GC_STACK);
    u64 only[2]  = {gunode(s, 100, 0), gunode(s, 101, 0)};
    u64 three[3] = {};
    u64 full[2]  = {};
    for (i32 k = 0; k < 2; k++) {
        for (i32 i = 0; i < GC_STACK; i++) {
            nodes[i] = gunode(s, (u32)i, 0);
        }
        full[k] = gcnew(s, gu.aref, GC_STACK+1);
        for (i32 i = 0; i < GC_STACK; i++) {
            guset32(s, full[k], GU_ELEM+4*(u64)i, (u32)nodes[i]);
        }
        for (i32 i = 0; k==0 && i<3; i++) {
            three[i] = gunode(s, (u32)i, i<2 ? only[i] : full[0]);
        }
        guset32(s, full[k], GU_ELEM+4*GC_STACK, (u32)three[k]);
    }
    expect((three[0]-GC_PAD-1)/GC_UNIT == (three[2]-GC_PAD-1)/GC_UNIT);
    expect(gchold(s, three[2])==1 && gchold(s, full[1])==2);
    u64 ext = s->gc.view.ext;
    c = swashm_testgc(s);
    expect(c.verified && c.extent==(long long)ext);
    for (i32 k = 0; k < 2; k++) {
        a = k ? gcheld(s, 2) : guget32(s, gcheld(s, 1), GU_NEXT);
        u64 one = guget32(s, a, GU_ELEM+4*GC_STACK);
        expect(guget32(s, one, GU_VAL) == (u32)k);
        expect(guget32(s, guget32(s, one, GU_NEXT), GU_VAL) == (u32)(100+k));
    }
}

// Random heaps of every kind, against a model: what is reachable
// survives with its contents and identity, nothing else does. Each heap
// is made twice, the second time for a mark in stress mode, whose stack
// has a few entries: as much work
struct GuObj {
    u32 rec, len;
    u64 b;
    u64 w;                          // before the collection
    u64 neww;                       // after, 0 until reached
};

static u64 guobjsize(u32 rec, u32 len)
{
    if (rec == gu.node) {
        return GU_NODE;
    } else if (rec == gu.sub) {
        return GU_SUB;
    } else if (rec == gu.aref) {
        return gcround(GU_ELEM + 4*(u64)len);
    } else if (rec == gu.ai64) {
        return gcround(GU_ELEM + 8*(u64)len);
    }
    return gcround(GU_ELEM + (u64)len);
}

// A random traced word: null, i31, host, or one of n objects
static u64 guword(GuObj *objs, i32 n, b32 ext)
{
    switch (gurand(8)) {
    case 0:  return 0;
    case 1:  return swashm_i31((i32)gurand(0));
    case 2:  return ext ? (gurand(0)<<34 | 2) : (gurand(1<<30)<<2 | 2);
    }
    return n ? objs[gurand((u64)n)].w : 0;
}

static i32 gufind(GuObj *objs, i32 n, u64 w)
{
    for (i32 i = 0; i < n; i++) {
        if (objs[i].w == w) {
            return i;
        }
    }
    return -1;
}

static void unit_gcrandom()
{
    enum { MAXOBJ = 200, MAXLEN = 24 };
    static GuObj objs[MAXOBJ];
    static u64   expect64[MAXOBJ][MAXLEN + 4];  // the fields, as written
    static i32   stack[MAXOBJ*(MAXLEN + 4) + 64];
    i64 work = 0;
    for (u64 run = 2; run <= 601; run++) {
        gu.rng = run/2;
        b32 small = run & 1;
        swashm_Store *s = gureset();
        i32 n = (i32)gurand(MAXOBJ) + 1;
        for (i32 i = 0; i < n; i++) {
            u32 recs[] = {gu.node, gu.sub, gu.aref, gu.ai64, gu.ai8};
            u32 rec = recs[gurand(5)];
            u32 len = rec==gu.node || rec==gu.sub ? 0 : (u32)gurand(MAXLEN);
            objs[i] = GuObj{rec, len, guobjsize(rec, len), 0, 0};
            objs[i].w = gcnew(s, rec, len);
            expect(objs[i].w == s->gc.view.ext);
        }
        // fields: references to anything, data an object's index
        for (i32 i = 0; i < n; i++) {
            GuObj *o = objs + i;
            u64   *f = expect64[i];
            if (o->rec==gu.node || o->rec==gu.sub) {
                f[0] = guword(objs, n, 0);
                f[1] = (u64)i;
                f[2] = guword(objs, n, 1);
                guset32(s, o->w, GU_NEXT, (u32)f[0]);
                guset32(s, o->w, GU_VAL, (u32)f[1]);
                guset64(s, o->w, GU_EXT, f[2]);
                if (o->rec == gu.sub) {
                    f[3] = guword(objs, n, 0);
                    guset32(s, o->w, GU_MORE, (u32)f[3]);
                }
            } else {
                for (u32 k = 0; k < o->len; k++) {
                    if (o->rec == gu.aref) {
                        f[k] = guword(objs, n, 0);
                        guset32(s, o->w, GU_ELEM+4*k, (u32)f[k]);
                    } else if (o->rec == gu.ai64) {
                        f[k] = (u64)i<<32 | k;
                        guset64(s, o->w, GU_ELEM+8*k, f[k]);
                    } else {
                        f[k] = (u8)(i + k);
                        *guat(s, o->w, GU_ELEM+k) = (u8)f[k];
                    }
                }
            }
        }
        i32 nroots = (i32)gurand(4);
        u64 rootw[4];
        for (i32 k = 0; k < nroots; k++) {
            rootw[k] = guword(objs, n, 1);
            expect(gchold(s, rootw[k]) == k+1);
        }
        expect(gcverify(s));

        swashm_Test t = {};
        t.gcstress = small ? GS_MAJOR : GS_NONE;
        swashm_testset(&t);
        swashm_TestGc c = swashm_testgc(s);
        swashm_testset(0);
        expect(c.verified && (!small || c.work==work));
        work = c.work;

        // Walk the model from the roots, matching the heap
        i32 sp   = 0;
        u64 live = 0;
        for (i32 k = 0; k < nroots; k++) {
            i32 j = gufind(objs, n, rootw[k]);
            if (j < 0) {
                expect(gcheld(s, k+1) == rootw[k]);
                continue;
            }
            if (!objs[j].neww) {
                objs[j].neww = gcheld(s, k+1);
                live += objs[j].b;
                stack[sp++] = j;
            }
            expect(objs[j].neww == gcheld(s, k+1));
        }
        while (sp) {
            i32    j = stack[--sp];
            GuObj *o = objs + j;
            u64   *f = expect64[j];
            u64    w = o->neww;
            b32 isstruct = o->rec==gu.node || o->rec==gu.sub;
            expect(guget32(s, w, 0)==o->rec);
            expect(isstruct || guget32(s, w, 4)==o->len);
            u64 got[MAXLEN + 4];
            i32 nf = 0;
            b32 isref[MAXLEN + 4] = {};
            if (isstruct) {
                got[0] = guget32(s, w, GU_NEXT);
                got[1] = guget32(s, w, GU_VAL);
                got[2] = guget64(s, w, GU_EXT);
                isref[0] = isref[2] = 1;
                nf = 3;
                if (o->rec == gu.sub) {
                    got[3]   = guget32(s, w, GU_MORE);
                    isref[3] = 1;
                    nf = 4;
                }
            } else {
                for (u32 k = 0; k < o->len; k++) {
                    if (o->rec == gu.aref) {
                        got[k]   = guget32(s, w, GU_ELEM+4*k);
                        isref[k] = 1;
                    } else if (o->rec == gu.ai64) {
                        got[k] = guget64(s, w, GU_ELEM+8*k);
                    } else {
                        got[k] = *guat(s, w, GU_ELEM+k);
                    }
                }
                nf = (i32)o->len;
            }
            for (i32 k = 0; k < nf; k++) {
                i32 t = isref[k] ? gufind(objs, n, f[k]) : -1;
                if (t < 0) {
                    expect(got[k] == f[k]);
                    continue;
                }
                if (!objs[t].neww) {
                    objs[t].neww = got[k];
                    live += objs[t].b;
                    stack[sp++] = t;
                }
                expect(objs[t].neww == got[k]);
            }
        }
        expect(c.livebytes == (long long)live);
        expect(c.extent == (long long)(GC_PAD + live));
        // distinct objects at distinct words, packed below the pad
        u64 sum = 0;
        for (i32 i = 0; i < n; i++) {
            for (i32 k = 0; objs[i].neww && k < i; k++) {
                expect(objs[k].neww != objs[i].neww);
            }
            sum += objs[i].neww ? objs[i].b : 0;
        }
        expect(sum == live);

        // A second collection moves nothing
        u64 held[4];
        for (i32 k = 0; k < nroots; k++) {
            held[k] = gcheld(s, k+1);
        }
        c = swashm_testgc(s);
        expect(c.verified && c.livebytes==(long long)live);
        for (i32 k = 0; k < nroots; k++) {
            expect(gcheld(s, k+1) == held[k]);
        }
    }
}

// Hostile heaps (§11.8's candidates): headers, lengths, fields and roots
// scribbled, then collections, which must write nothing outside the
// cage, its reserve and the roots: the region's free front is checked,
// and the sanitizers do the rest
static void unit_gchostile()
{
    static byte front[2<<20];
    for (u64 seed = 1; seed <= 400; seed++) {
        gu.rng = seed*7919;
        swashm_Store *s = gureset(2<<20);
        GcHeap       *g = &s->gc;
        u64 words[64];
        i32 n = (i32)gurand(60) + 1;
        for (i32 i = 0; i < n; i++) {
            u32 recs[] = {gu.node, gu.sub, gu.aref, gu.ai64, gu.ai8};
            u32 rec = recs[gurand(5)];
            words[i] = gcnew(s, rec, (u32)gurand(40));
            expect(words[i]);
        }
        u64 ext = g->view.ext;
        // scribble: words in the cage, headers among them (not the pad)
        i32 nscrib = (i32)gurand(20);
        for (i32 k = 0; k < nscrib; k++) {
            u64 at = GC_PAD + 4 + 4*gurand((ext - GC_PAD)/4);
            u32 v  = 0;
            switch (gurand(8)) {
            case 0: v = 0;                                      break;
            case 1: v = 0xffffffffu;                            break;
            case 2: v = (u32)gurand(0);                         break;
            case 3: v = gu.aref;                                break;
            case 4: v = (u32)words[gurand((u64)n)];             break;
            case 5: v = (u32)(GC_PAD + GC_GRAIN*gurand(ext/GC_GRAIN)); break;
            case 6: v = gu.node | 7u<<28;                       break;
            case 7: v = (u32)g->ntab + (u32)gurand(4);          break;
            }
            gcstore32(g->view.top - at, v);
        }
        // a forged header mid-object: a valid record in an i64 array
        u64 fake = gcnew(s, gu.ai64, 8);
        expect(fake);
        guset32(s, fake, 16, gu.node);
        guset32(s, fake, 20, 0);
        ext = g->view.ext;
        // roots: real words, mid-object words, junk
        for (i32 k = 0; k < 8; k++) {
            u64 r = 0;
            switch (gurand(5)) {
            case 0: r = words[gurand((u64)n)];          break;
            case 1: r = fake - 8;                       break;
            case 2: r = GC_PAD + GC_GRAIN*gurand(ext/GC_GRAIN + 4); break;
            case 3: r = gurand(0);                      break;
            case 4: r = 8*gurand(1<<20);                break;
            }
            expect(gchold(s, r));
        }
        byte *beg = s->region.beg;
        u8 pad[64];
        xcpy(pad, g->view.top - sizeof(pad), sizeof(pad));
        for (i32 k = 0; k < 3; k++) {
            // below the reserves of the claims before and after (the
            // collection's, and the verifier's)
            iz len = s->region.end - beg;
            expect(len <= countof(front));
            xcpy(front, beg, len);
            swashm_testgc(s);               // verified or not
            len = s->region.end-beg<len ? s->region.end-beg : len;
            expect(!__builtin_memcmp(front, beg, (uz)len));
            expect(!__builtin_memcmp(pad, g->view.top-sizeof(pad),
                                     sizeof(pad)));
            expect(g->view.ext>=(u64)GC_PAD && g->view.ext<=ext);
            expect(s->region.end == gcclaimend(g->view.top, g->claim));
            expect(s->region.beg == beg);
        }
    }

    // Specific cases: a size-0 header, a huge length, an out-of-range
    // record, a stale mid-object root: none is an object
    swashm_Store *s = gureset();
    u64 a = gcnew(s, gu.ai64, 4);
    u64 b = gcnew(s, gu.aref, 2);
    u64 c = gcnew(s, gu.node, 0);
    GcObj o;
    expect(gcobject(&s->gc, a, &o) && o.b==40 && o.len==4);
    guset32(s, b, 4, 0xffffffffu);
    expect(!gcobject(&s->gc, b, &o));       // huge length
    guset32(s, c, 0, 0);
    expect(!gcobject(&s->gc, c, &o));       // no record
    guset32(s, c, 0, (u32)s->gc.ntab);
    expect(!gcobject(&s->gc, c, &o));       // past the table
    guset32(s, c, 0, gu.node + 1);
    expect(!gcobject(&s->gc, c, &o));       // not a record start
    guset32(s, c, 0, GC_BOXREC - 1);
    expect(!gcobject(&s->gc, c, &o));
    expect(!gcobject(&s->gc, a - 8, &o));   // mid-object: zeros
    expect(!gcobject(&s->gc, a + 4, &o) && !gcobject(&s->gc, 0, &o));
    expect(!gcobject(&s->gc, s->gc.view.ext + 8, &o));
    expect(!gcobject(&s->gc, GC_PAD, &o));
    expect(!gcverify(s));
    guset32(s, c, 0, gu.node);
    guset32(s, b, 4, 2);
    expect(gcverify(s));
    swashm_testgc(s);
    expect(!s->gc.live);
}

// Allocation in a loop through gcalloc, as the handlers do: a bounded
// live set in constant region, collections paid as debt, the claim
// within swashm_gcbytes; then running out, and recovering
static void unit_gcloops()
{
    swashm_Store *s = gureset(2<<20);
    GcHeap       *g = &s->gc;
    swashm_ExecConfig xc = {};
    xc.stack  = 64<<10;
    xc.frames = 64;
    swashm_Exec *x = swashm_newexec(s, &xc);
    expect(x);
    gcenter(x);
    enum { K = 64 };
    i32 roots[K];
    for (i32 k = 0; k < K; k++) {
        roots[k] = gchold(s, 0);
    }
    byte *beg = s->region.beg;
    byte *lowest = s->region.end;
    i64   ncollect = 0;
    for (i32 i = 0; i < 200000; i++) {
        u64 w = gubump(x, gu.node, 0, GU_NODE);
        expect(w);
        gcstore32(x->gc.top - w + GU_VAL, (u32)i);
        g->roots[i%K] = w;                      // a rooted window
        lowest = s->region.end<lowest ? s->region.end : lowest;
        if (g->ncollect != ncollect) {
            ncollect = g->ncollect;
            expect(x->debt > 0);
            x->debt = 0;
        }
    }
    gcleave(x);
    // M12: minors, each of a nursery's bytes, and the majors' trigger
    expect(g->nminor > (i64)(200000*GU_NODE/GC_YOUNG) - 2);
    expect(g->ncollect >= g->nminor && s->region.beg==beg);
    // the claim stayed within the bound for its live set and root words
    u8 *top = g->view.top;
    expect((byte *)top-lowest <= swashm_gcbytes(K*GU_NODE, 0, K));
    expect(swashm_testgc(s).verified && g->live==K*GU_NODE);
    for (i32 k = 0; k < K; k++) {
        u64 w = gcheld(s, roots[k]);
        expect(guget32(s, w, 0)==gu.node && guget32(s, w, GU_VAL)>=200000-K);
        expect(guget32(s, w, GU_VAL)%K == (u32)k);
    }

    // Front allocation stays below the claim: take all of it, bump to
    // limit, and the front is intact
    gcenter(x);
    byte *f   = s->region.beg;
    iz    len = s->region.end - f;
    expect(makebytes(&s->region, len, 1) == f && !makebytes(&s->region, 1, 1));
    xset(f, 0x5a, len);
    while (x->gc.ext+GU_NODE <= x->gc.limit) {
        expect(gubump(x, gu.node, 0, GU_NODE));
    }
    gcleave(x);
    for (iz i = 0; i < len; i++) {
        if (f[i] != 0x5a) {
            expect(0);
            break;
        }
    }
    expect(gcverify(s));

    // Out of region: OOM after a forced collection, the store usable
    gcenter(x);
    for (i32 k = 0; k < K; k++) {
        g->roots[k] = 0;
    }
    i32 big = gchold(s, 0);
    expect(!big);                       // the front is full: no root
    x->debt = 0;
    i32 st  = SWASHM_OK;
    for (i32 i = 0; i < 1000000; i++) {
        u64 w = gubump(x, gu.node, 0, GU_NODE);
        if (!w) {
            st = SWASHM_OOM;
            break;
        }
        gcstore32(x->gc.top - w + GU_NEXT, (u32)g->roots[0]);   // moved
        g->roots[0] = w;                // the chain keeps everything
    }
    expect(st==SWASHM_OOM && x->debt>0);    // runpay's
    x->debt = 0;
    gcleave(x);
    expect(gcverify(s));
    g->roots[0] = 0;
    gcenter(x);
    expect(gubump(x, gu.node, 0, GU_NODE));     // a collection frees it
    gcleave(x);
    expect(gcverify(s) && g->live==0);
    expect(gcalloc(x, GC_MAXEXT) == SWASHM_OOM);
    swashm_testgc(s);

    // gcnew claims exactly its object, or refuses with nothing changed
    u64 ext   = g->view.ext;
    byte *end = s->region.end;
    for (u64 w; (w = gcnew(s, gu.ai64, 1000));) {
        expect(w==g->view.ext && g->view.limit>=g->view.ext);
        ext = g->view.ext;
        end = s->region.end;
    }
    expect(g->view.ext==ext && s->region.end==end && gcverify(s));
}

// Stress mode: every allocation collects, the claim is exactly the
// extent, and the verifier runs around each collection
static void unit_gcstress()
{
    swashm_Store *s = gureset(2<<20);
    GcHeap       *g = &s->gc;
    swashm_ExecConfig xc = {};
    xc.stack  = 64<<10;
    xc.frames = 64;
    swashm_Exec *x = swashm_newexec(s, &xc);
    swashm_Test  t = {};
    t.gcstress = 1;
    swashm_testset(&t);
    gcenter(x);
    i32 root = gchold(s, 0);
    u64 head = 0;
    for (u32 i = 0; i < 300; i++) {
        i64 n = g->ncollect;
        u64 w = gubump(x, i%2 ? gu.node : gu.sub, 0, i%2 ? GU_NODE : GU_SUB);
        expect(w && g->ncollect==n+1 && x->gc.ext==x->gc.limit);
        head = gcheld(s, root);
        gcstore32(x->gc.top - w + GU_NEXT, (u32)head);
        gcstore32(x->gc.top - w + GU_VAL, i);
        if (i%3) {
            g->roots[root-1] = w;
        }
    }
    gcleave(x);
    swashm_TestGc c = swashm_testgc(s);
    expect(c.verified && g->view.limit==g->view.ext);
    u32 count = 0;
    for (u64 w = gcheld(s, root); w; w = guget32(s, w, GU_NEXT)) {
        expect(guget32(s, w, GU_VAL)%3 != 0);
        count++;
    }
    expect(count == 200);
    swashm_testset(0);

    // The verifier catches corruption
    u64 w = gcheld(s, root);
    guset32(s, w, GU_NEXT, 4);              // inside the pad
    expect(!gcverify(s));
    guset32(s, w, GU_NEXT, (u32)w + 8);     // no object there
    expect(!gcverify(s));
    guset32(s, w, GU_NEXT, 0);
    expect(gcverify(s));
    guset32(s, w, 0, gu.sub);               // a wrong size: the walk
    expect(!gcverify(s));                   //   misses ext
    guset32(s, w, 0, gu.node);
    expect(gcverify(s));
    g->view.top[-1] = 1;                    // the pad
    expect(!gcverify(s));
    g->view.top[-1] = 0;
    g->view.tab[g->captab] = 1;             // the table's slack
    expect(!gcverify(s));
    g->view.tab[g->captab] = 0;
    s->region.end -= 8;                     // the claim
    expect(!gcverify(s));
    s->region.end += 8;
    expect(gcverify(s));
}

// Generations (M12, §11.8)

// A store of v into the slot at off of the object w, with the barrier as
// the handlers do it: logged when v is young, w old and the slot's
// previous word not young.
static void gustore(swashm_Exec *x, u64 w, u64 off, u64 v, b32 ext)
{
    GcHeap *g    = &x->store->gc;
    u8     *p    = x->gc.top - w + off;
    u64     prev = ext ? gcload64(p) : gcload32(p);
    if (ext) {
        gcstore64(p, v);
    } else {
        gcstore32(p, (u32)v);
    }
    if (gcisyoung(g, v) && w<=x->gc.old && !gcisyoung(g, prev)) {
        gcbarrier(x, (u32)(w - off) | (ext ? GC_SBEXTERN : 0));
    }
}

// A minor through run()'s collecting exit, as a bulk op requests it
// (stress mode 1: a major). Returns the debt it added.
static i64 guminor(swashm_Exec *x)
{
    i64 n = x->store->gc.nminor;
    i64 d = x->debt;
    expect(gcalloc(x, 0) == SWASHM_OK);
    expect(x->store->gc.nminor==n+1 || gcstressmode()==GS_MAJOR);
    return x->debt - d;
}

// A fresh store with an exec, entered.
static swashm_Exec *guexec(iz len = 4<<20)
{
    swashm_Store *s = gureset(len);
    swashm_ExecConfig xc = {};
    xc.stack  = 64<<10;
    xc.frames = 64;
    swashm_Exec *x = swashm_newexec(s, &xc);
    expect(x);
    gcenter(x);
    return x;
}

static u64 gubumpnode(swashm_Exec *x, u32 v, u64 next)
{
    u64 w = gubump(x, gu.node, 0, GU_NODE);
    expect(w);
    gcstore32(x->gc.top - w + GU_NEXT, (u32)next);
    gcstore32(x->gc.top - w + GU_VAL, v);
    return w;
}

// The value of the node a slot of w names.
static u32 guvalat(swashm_Exec *x, u64 w, u64 off)
{
    u64 n = gcload32(x->gc.top - w + off);
    return n ? gcload32(x->gc.top - n + GU_VAL) : 0;
}

// Stress mode 2's verification (M12 gate v1's fuzz_gc timeouts): the
// whole heap at one minor in 1 + (ext - GC_PAD)/GC_STRESSWALK, so the
// garbage each minor promotes up to the trigger no longer makes every
// minor walk it twice; the young part's headers at the others, which
// still catch a bad header or a boundary off an object.
static void unit_gcstressyoung()
{
    swashm_Exec  *x = guexec();
    swashm_Store *s = x->store;
    GcHeap       *g = &s->gc;
    swashm_Test   t = {};
    t.gcstress = GS_MINOR;
    swashm_testset(&t);

    // A list grown at its head, every node promoted by the next minor
    i32 root = gchold(s, 0);
    i64 m0   = g->nminor;
    i64 c0   = g->ncollect;
    i64 n    = 0;
    while (x->gc.ext < GC_PAD + 32*1024) {
        u64 w = gubump(x, gu.node, 0, GU_NODE);
        expect(w);
        gcstore32(x->gc.top - w + GU_NEXT, (u32)gcheld(s, root));
        gcstore32(x->gc.top - w + GU_VAL, (u32)n++);
        g->roots[root-1] = w;
    }
    gcleave(x);
    expect(g->nminor-m0==n && g->ncollect-c0==n);   // no major
    expect(g->view.old+GU_NODE == g->view.ext);     // the last, young

    u64 k = 1 + (g->view.ext - GC_PAD)/GC_STRESSWALK;
    expect(k > 1);
    i64 saved = g->nminor;
    i64 full  = 0;
    for (i64 i = 0; i < 1000; i++) {
        g->nminor = i;
        full += gcstressfull(g);
    }
    g->nminor = saved;
    expect(full == (i64)((1000 + k - 1)/k));

    // The young walk: a bad header, a boundary inside an object
    u64 w   = g->view.ext;
    u32 rec = gcload32(g->view.top - w);
    expect(gcverifyyoung(s, g->view.old));
    gcstore32(g->view.top - w, rec + 1);
    expect(!gcverifyyoung(s, g->view.old));
    gcstore32(g->view.top - w, rec);
    expect(gcverifyyoung(s, g->view.old));
    expect(!gcverifyyoung(s, g->view.old + GC_GRAIN));
    expect(!gcverifyyoung(s, g->view.ext + GC_GRAIN));
    expect(gcverifyyoung(s, g->view.ext));

    swashm_testset(0);
    expect(gcverify(s));
}

// How many of x's next n allocations, all of garbage, run a major? Each
// runs a collection.
static i64 gumajors(swashm_Exec *x, i64 n)
{
    GcHeap *g  = &x->store->gc;
    i64     c0 = g->ncollect;
    i64     m0 = g->nminor;
    for (i64 i = 0; i < n; i++) {
        gubumpnode(x, 0, 0);
    }
    expect(g->ncollect == c0+n);
    return n - (g->nminor - m0);
}

// Stress mode 1's choice (gcstressmajor): a major at every allocation
// until they have kept GC_STRESSKEPT objects, then as many as the
// collections pay for, but one at the first from each pair of cells
static void unit_gcstressmajor()
{
    swashm_Exec  *x = guexec();
    swashm_Store *s = x->store;
    GcHeap       *g = &s->gc;
    swashm_Test   t = {};
    t.gcstress = GS_MAJOR;
    swashm_testset(&t);

    // A list of n nodes, each of which has a major before it
    i64 n    = 3*GC_STRESSEACH;
    i32 root = gchold(s, 0);
    for (i64 i = 0; i < n; i++) {
        g->roots[root-1] = gubumpnode(x, 0, gcheld(s, root));
    }
    expect(!g->nminor && g->stresskept==n*(n-1)/2);
    expect(gumajors(x, 100) == 100);

    // They have used it up: a cell's first, then every third
    Regs  r         = x->r;
    Cell  cells[80] = {};
    x->r.ip       = cells;
    g->stresskept = GC_STRESSKEPT + GC_STRESSEACH*(g->ncollect + 1);
    expect(gumajors(x, 1) == 1);
    i64 some = gumajors(x, 300);
    expect(some>=98 && some<=100);

    // With no more live than a collection pays for, every one again
    g->roots[root-1] = 0;
    for (i64 i = 0; i < GC_STRESSEACH; i++) {
        g->roots[root-1] = gubumpnode(x, 0, gcheld(s, root));
    }
    expect(gumajors(x, 300) == 300);

    // Nothing left to pay with: a cell's first, a return cell's first
    // under it, and no more once the table is full
    g->stresskept = (i64)1<<40;
    expect(gumajors(x, 10) == 0);
    x->r.rec = x->recs + 1;
    for (i32 i = 1; i < countof(cells); i++) {
        x->r.ip        = cells + i/2;
        x->recs[0].ret = cells + i%2;
        expect(gumajors(x, 2) == (i < countof(g->stresscells)));
    }
    x->r = r;
    gcleave(x);
    swashm_testset(0);
    expect(gcverify(s));
}

// Minors: promotion, the store buffer's slots, a slot logged twice
// (forwarding is not idempotent), the buffer's soft limit and overflow,
// and the old-object walk that replaces it
static void unit_gcminor()
{
    swashm_Exec  *x = guexec();
    swashm_Store *s = x->store;
    GcHeap       *g = &s->gc;

    // Promotion: everything young survives in place, and is old after
    i32 root = gchold(s, 0);
    u64 head = 0;
    for (u32 i = 0; i < 10; i++) {
        head = gubumpnode(x, i, head);
    }
    g->roots[root-1] = head;
    expect(x->gc.old==GC_PAD && x->gc.ext==GC_PAD+10*GU_NODE);
    expect(guminor(x) > 0);
    expect(x->gc.old==x->gc.ext && x->gc.ext==GC_PAD+10*GU_NODE);
    expect(g->roots[root-1]==head && g->nminor==1 && g->ncollect==1);
    expect(x->gc.limit == x->gc.old+GC_YOUNG);
    gcleave(x);
    expect(gcverify(s));
    gcenter(x);
    u64 o = head;                           // an old node, its next old

    // An old slot logged twice: young, null, then young again; dead
    // young garbage first, so each survivor moves by one node and a
    // second forwarding would land on another survivor
    expect(gubumpnode(x, 100, 0));          // garbage
    u64 l1 = gubumpnode(x, 101, 0);         // rooted
    u64 y1 = gubumpnode(x, 102, 0);         // dies
    u64 y2 = gubumpnode(x, 103, 0);
    i32 r1 = gchold(s, l1);
    gustore(x, o, GU_NEXT, y1, 0);
    expect(g->nsb == 1);
    gustore(x, o, GU_NEXT, y1, 0);          // young over young: no entry
    gustore(x, o, GU_NEXT, swashm_i31(5), 0);
    gustore(x, o, GU_NEXT, 0, 0);
    expect(g->nsb == 1);
    gustore(x, o, GU_NEXT, y2, 0);
    expect(g->nsb == 2);
    gustore(x, o, GU_EXT, y2, 1);           // an extern slot, externalized
    expect(g->nsb==3 && gcload32(gcsbentry(g, 2))==(u32)(o-GU_EXT)+1);
    gcleave(x);
    expect(gcverify(s));
    gcenter(x);
    u64 base = x->gc.old;
    guminor(x);
    expect(gcheld(s, r1) == base+GU_NODE);
    expect(gcload32(x->gc.top - o + GU_NEXT) == base+2*GU_NODE);
    expect(guvalat(x, o, GU_NEXT) == 103);
    expect(gcload64(x->gc.top - o + GU_EXT) == base+2*GU_NODE);
    expect(!g->nsb && x->gc.old==x->gc.ext && x->gc.ext==base+2*GU_NODE);
    for (i32 i = 0; i < 3; i++) {
        expect(!gcload32(gcsbscratch(g, i)));   // the scratch is zero
    }
    gcdrop(s, r1);
    gcleave(x);
    expect(gcverify(s));
    gcenter(x);

    // An array.copy over a logged slot, as gcxop logs it, with a dead
    // young object below the live ones: every destination slot holding
    // a young word logged again, without the previous-word test; with
    // and without sbover
    for (i32 over = 0; over < 2; over++) {
        u64 arr = gubump(x, gu.aref, 8, gcround(GU_ELEM + 4*8));
        i32 ra  = gchold(s, arr);
        guminor(x);
        arr = gcheld(s, ra);
        expect(gubumpnode(x, 200, 0));      // dies
        u64 a = gubumpnode(x, 201, 0);
        u64 b = gubumpnode(x, 202, 0);
        gustore(x, arr, GU_ELEM+4*0, a, 0);
        gustore(x, arr, GU_ELEM+4*1, b, 0);
        expect(g->nsb == 2);
        u8 *e = x->gc.top - arr + GU_ELEM;  // copy [0, 2) to [1, 3)
        xmov(e + 4, e, 8);
        for (u64 i = 1; i < 3; i++) {
            if (gcisyoungin(&x->gc, gcload32(e + 4*i))) {
                gcbarrier(x, (u32)(arr - GU_ELEM - 4*i));
            }
        }
        expect(g->nsb == 4);                // slot 1 twice
        if (over) {
            g->sbover = 1;
        }
        gcleave(x);
        expect(gcverify(s));
        gcenter(x);
        guminor(x);
        expect(guvalat(x, arr, GU_ELEM+0) == 201);
        expect(guvalat(x, arr, GU_ELEM+4) == 201);
        expect(guvalat(x, arr, GU_ELEM+8) == 202);
        expect(gcload32(x->gc.top - arr + GU_ELEM+4) == arr+GU_NODE);
        gcleave(x);
        expect(gcverify(s));
        gcenter(x);
        gcdrop(s, ra);
    }

    // The soft limit, then overflow: distinct slots of an old array
    enum { N = GC_SBCAP + 8 };
    u64 big = gubump(x, gu.aref, N, gcround(GU_ELEM + 4*(u64)N));
    i32 rb  = gchold(s, big);
    guminor(x);
    big = gcheld(s, rb);
    i64 over0 = g->nsbover;
    u64 y = gubumpnode(x, 300, 0);
    u64 limit = x->gc.limit;
    for (i32 i = 0; i < N; i++) {
        gustore(x, big, GU_ELEM+4*(u64)i, y, 0);
        if (i < GC_SBSOFT-1) {
            expect(x->gc.limit == limit);
        } else if (i < GC_SBCAP) {
            expect(g->nsb==i+1 && !g->sbover);
            expect(x->gc.limit==x->gc.ext && g->view.limit==x->gc.ext);
        } else {
            expect(g->nsb==GC_SBCAP && g->sbover && g->nsbover==over0+1);
        }
    }
    expect(g->sbmax == GC_SBCAP);
    expect(gubump(x, gu.node, 0, GU_NODE));     // the limit: a minor
    expect(!g->sbover && !g->nsb && x->gc.limit>x->gc.ext);
    for (i32 i = 0; i < N; i++) {
        if (guvalat(x, big, GU_ELEM+4*(u64)i) != 300) {
            expect(0);
            break;
        }
    }
    gcleave(x);
    swashm_TestGc c = swashm_testgcminor(s);
    expect(c.verified && c.overflows==over0+1 && c.sbmax==GC_SBCAP);
    expect(c.minors == g->nminor);
    expect(c.livebytes == c.extent-GC_PAD);     // all held, all old
    gcdrop(s, rb);
    gcdrop(s, root);
    c = swashm_testgc(s);
    expect(c.verified && !c.livebytes);

    // swashm_testgcminor's livebytes after a major then a promoting
    // minor: every object held, all old (extent - GC_PAD), not the
    // major's figure (review SDO-4)
    gcenter(x);
    head = 0;
    for (u32 i = 0; i < 10; i++) {
        head = gubumpnode(x, i, head);
    }
    root = gchold(s, head);
    gcleave(x);
    c = swashm_testgc(s);
    expect(c.verified && c.livebytes==10*GU_NODE);
    gcenter(x);
    head = gcheld(s, root);
    for (u32 i = 0; i < 50; i++) {
        head = gubumpnode(x, i, head);
    }
    g->roots[root-1] = head;
    gcleave(x);
    c = swashm_testgcminor(s);
    expect(c.verified && c.livebytes==60*GU_NODE);
    expect(c.livebytes == c.extent-GC_PAD);
    gcdrop(s, root);
    c = swashm_testgc(s);
    expect(c.verified && !c.livebytes);
}

// gcxlog's pre-scan (interp.cpp's gcxanyyoung, M12 fix interp v1): it
// agrees with gcisyoungin word by word, at both widths and at the
// edges of the young range, and a bulk store into an old array that
// holds no young word logs nothing while the nursery is not empty
// (gc_refs), one that holds one logs exactly its slot
static void unit_gcxlog()
{
    for (i32 top = 0; top < 2; top++) {     // the cage's start, its end
        GcView v = {};
        v.old = top ? GC_MAXEXT - 256 : GC_PAD + 64;
        v.ext = top ? GC_MAXEXT       : GC_PAD + 256;
        u64 edge[] = {
            0, 1, 2, v.old-GC_GRAIN, v.old, v.old+1, v.old+2,
            v.old+GC_GRAIN, v.ext-GC_GRAIN, v.ext-1, v.ext, v.ext+1,
            v.ext+GC_GRAIN, swashm_i31(5), (u64)1<<32 | (v.old+GC_GRAIN),
            (u64)1<<32 | v.ext, 0xffffffffu, ~(u64)0,
        };
        u64 words[40];
        u8  buf[8*40];
        for (i32 t = 0; t < 4000; t++) {
            i32 lg = 2 + (i32)gurand(2);
            u64 n  = gurand(countof(words) + 1);
            b32 want = 0;
            for (u64 j = 0; j < n; j++) {
                u64 w = gurand(4) ? edge[gurand(countof(edge))]
                                  : v.old - 64 + gurand(320);
                words[j] = lg==2 ? (u32)w : w;
                if (lg == 2) {
                    gcstore32(buf + 4*j, (u32)w);
                } else {
                    gcstore64(buf + 8*j, w);
                }
                want |= gcisyoungin(&v, words[j]);
            }
            if (gcxanyyoung(&v, buf, n, lg) != want) {
                expect(0);
                break;
            }
        }
    }

    swashm_Exec  *x = guexec();
    swashm_Store *s = x->store;
    GcHeap       *g = &s->gc;
    enum { N = 256 };
    u64 arr = gubump(x, gu.aref, N, gcround(GU_ELEM + 4*(u64)N));
    u64 old = gubumpnode(x, 1, 0);
    i32 ra  = gchold(s, arr);
    i32 ro  = gchold(s, old);
    guminor(x);
    expect(gubumpnode(x, 2, 0));            // garbage
    u64 y = gubumpnode(x, 3, 0);            // young, the last allocation
    arr = gcheld(s, ra);                    // stress mode may have moved
    old = gcheld(s, ro);                    //   both
    u8 *e = x->gc.top - arr + GU_ELEM;
    for (u64 i = 0; i < N; i++) {           // old words, i31s, nulls
        gcstore32(e + 4*i, (u32)(i%3==0 ? old : i%3==1 ? swashm_i31(7) : 0));
    }
    gcstore32(e + 4*(N-1), (u32)(y - 2));   // misaligned: not an object
    expect(x->gc.ext>x->gc.old && !g->nsb);
    gcxlog(x, e, N, 2, 0, GC_SBCAP);
    expect(!g->nsb);
    gcstore32(e + 4*(N-1), (u32)y);
    gcxlog(x, e, N, 2, 0, GC_SBCAP);
    expect(g->nsb == 1);
    expect(gcload32(gcsbentry(g, 0)) == (u32)(arr - GU_ELEM - 4*(N-1)));
    guminor(x);
    arr = gcheld(s, ra);
    expect(guvalat(x, arr, GU_ELEM + 4*(N-1)) == 3);
    expect(guvalat(x, arr, GU_ELEM) == 1);
    gcdrop(s, ro);
    gcdrop(s, ra);
    gcleave(x);
    expect(gcverify(s));
}

// The remembered set beyond the buffer (§11.8): globals and tables by
// flag and list, young spans, exception payloads; gcverify's barrier
// invariant on each, and on an old object's fields, which are in the
// buffer; the lists' growth with their registries, and a failed second
// allocation in gcroot
static void unit_gcremembered()
{
    swashm_Exec  *x = guexec();
    swashm_Store *s = x->store;
    GcHeap       *g = &s->gc;
    u64 anyref = HT_ANY | VT_NULLABLE;

    enum { NG = 40 };
    swashm_Global *gls[NG];
    swashm_Table  *tbs[NG];
    for (i32 i = 0; i < NG; i++) {
        gls[i] = make<swashm_Global>(&s->region);
        tbs[i] = make<swashm_Table>(&s->region);
        expect(gls[i] && tbs[i]);
        gls[i]->type  = anyref;
        gls[i]->store = s;
        tbs[i]->type  = anyref;
        tbs[i]->store = s;
        tbs[i]->size  = 2;
        tbs[i]->elems = make<u64>(&s->region, 2);
        expect(tbs[i]->elems);
        expect(gcroot(s, gls[i], 0) && gcroot(s, 0, tbs[i]));
        expect(gls[i]->remembered && tbs[i]->flags&TABLE_REMEMBERED);
    }
    expect(g->nremglobals==NG && g->nremtables==NG);
    expect(g->capremglobals==g->capglobals && g->capglobals>=NG);
    expect(g->capremtables==g->captables && g->captables>=NG);
    gcleave(x);
    expect(gcverify(s));
    gcenter(x);
    guminor(x);
    expect(!g->nremglobals && !g->nremtables);
    expect(!gls[0]->remembered && !(tbs[0]->flags & TABLE_REMEMBERED));

    // A young word in an old object's field, stored without the barrier,
    // needs the field's entry, and as the kind that it is, unless the
    // buffer has overflowed
    i32 ro = gchold(s, gubumpnode(x, 1, 0));
    guminor(x);
    u64 o = gcheld(s, ro);
    u64 y = gubumpnode(x, 2, 0);
    gcleave(x);
    expect(gcverify(s) && !g->nsb);
    for (u32 ext = 0; ext < 2; ext++) {
        u64 off   = ext ? GU_EXT : GU_NEXT;
        u32 entry = (u32)(o - off) | (ext ? GC_SBEXTERN : 0);
        if (ext) {
            guset64(s, o, off, y);
        } else {
            guset32(s, o, off, (u32)y);
        }
        expect(!gcverify(s));
        g->nsb = 1;
        gcstore32(gcsbentry(g, 0), entry ^ GC_SBEXTERN);
        expect(!gcverify(s));
        gcstore32(gcsbentry(g, 0), entry);
        expect(gcverify(s));
        g->nsb    = 0;
        g->sbover = 1;
        expect(gcverify(s));
        g->sbover = 0;
        guset64(s, o, GU_EXT, 0);
        guset32(s, o, GU_NEXT, 0);
        expect(gcverify(s));
    }
    gcdrop(s, ro);
    gcenter(x);
    guminor(x);

    // A young word in a global or table needs remembering
    expect(gubumpnode(x, 1, 0));            // dies
    u64 a = gubumpnode(x, 2, 0);
    gls[3]->val[0] = a;
    gcleave(x);
    expect(!gcverify(s));
    gcremember(s, gls[3], 0);
    gcremember(s, gls[3], 0);               // once
    expect(g->nremglobals==1 && gcverify(s));
    tbs[5]->elems[1] = a;
    expect(!gcverify(s));
    gcremember(s, 0, tbs[5]);
    expect(g->nremtables==1 && gcverify(s));
    gcremember(0, gls[4], 0);               // ignored
    swashm_Global other = {};
    other.type = HT_I31 | VT_NULLABLE;      // not rooted: ignored
    gcremember(s, &other, 0);
    expect(!other.remembered && g->nremglobals==1);

    // A span made since the last collection is young; a payload too
    u64 b = gcnew(s, gu.node, 0);
    guset32(s, b, GU_VAL, 3);
    u64 *span = make<u64>(&s->region, 1);
    expect(span && gcspan(s, span, 1, 0, 0));
    span[0] = b;
    static CanonType  type;
    static u64        vals[1] = {HT_ANY | VT_NULLABLE};
    static CanonType *self;
    static swashm_Tag tag;
    type.magic = M_TYPE;  type.kind = DT_FUNC;  type.nparams = 1;
    type.pslots = 1;  type.vals = type.cvs = vals;  type.store = s;
    self = &type;  type.supers = &self;
    tag.magic = M_TAG;  tag.type = &type;  tag.store = s;
    u64 d = gcnew(s, gu.node, 0);
    guset32(s, d, GU_VAL, 4);
    u64 pay[1] = {d};
    u64 e = exnnew(s, &tag, pay);
    expect(e && g->exnyoung && exnpin(s, e));
    expect(gcverify(s));
    g->exnyoung = 0;
    expect(!gcverify(s));
    g->exnyoung = 1;
    g->youngspans = g->nspans;
    expect(!gcverify(s));
    g->youngspans = g->nspans - 1;
    expect(gcverify(s));

    gcenter(x);
    guminor(x);
    gcleave(x);
    expect(guget32(s, gls[3]->val[0], GU_VAL) == 2);
    expect(tbs[5]->elems[1] == gls[3]->val[0]);
    expect(guget32(s, span[0], GU_VAL) == 3);
    u64 *p = exnpayload(exnget(&s->exns, e));
    expect(guget32(s, p[0], GU_VAL) == 4);
    expect(!g->exnyoung && g->youngspans==g->nspans && gcverify(s));
    expect(!gls[3]->remembered && !(tbs[5]->flags & TABLE_REMEMBERED));

    // gcverify: the lists and the boundary
    g->remglobals[0] = gls[7];              // listed, not flagged
    g->nremglobals   = 1;
    expect(!gcverify(s));
    gls[7]->remembered = 1;
    expect(gcverify(s));
    g->nremglobals = 0;                     // flagged, not listed
    expect(!gcverify(s));
    gls[7]->remembered = 0;
    expect(gcverify(s));
    u64 n1 = gcnew(s, gu.node, 0);
    expect(n1 && gcnew(s, gu.node, 0));
    g->view.old = n1 - GC_GRAIN;            // not an object's edge
    expect(!gcverify(s));
    g->view.old = n1;
    expect(gcverify(s));

    // gcroot: a failed second allocation changes nothing
    swashm_Store *t = gureset();
    swashm_Global *gl = make<swashm_Global>(&t->region);
    gl->type  = anyref;
    gl->store = t;
    for (i32 i = 0; i < 16; i++) {
        expect(gcroot(t, gl, 0));
    }
    GcHeap h   = t->gc;
    byte  *beg = t->region.beg;
    byte  *end = t->region.end;
    iz     pad = -(uptr)beg & 15;
    t->region.end = beg + pad + 32*(iz)sizeof(swashm_Global *) + 16;
    expect(!gcroot(t, gl, 0));
    expect(t->region.beg==beg && t->gc.nglobals==h.nglobals);
    expect(t->gc.capglobals==h.capglobals && t->gc.globals==h.globals);
    expect(t->gc.remglobals==h.remglobals);
    t->region.end = end;
    expect(gcroot(t, gl, 0) && t->gc.capremglobals==32);
    expect(gcrootbytes(t, 17, 0, 0) == 2*(64*(iz)sizeof(swashm_Global *)+15));
}

// The most steps that one of work, an eighth of a unit, pays for, which
// SWASHM_STEPFUEL allows (§9.5): 4, for a reference in a frame that has
// none beside it. A collection goes through the frame's spans, and
// through the references in each, to mark and again to rewrite. A table
// of one word takes as many, and one more to forget it if it was written,
// or made, since the last collection. But it is work of its own, besides
// its word, and so is a segment
static void unit_gcsteps()
{
    enum { N = 3000 };
    i64 most = SWASHM_STEPFUEL / (i64)GC_WORKFUEL;
    eureset();
    swashm_Store *s = eu.s;
    s->gc.mode = GCM_GC;            // as a GC module's instantiation sets
    gutable(s);
    expect(gcinit(s));
    static RefSpan spans[N];
    static i32     pats[N];
    static CodeGc  cg;
    for (i32 i = 0; i < N; i++) {
        spans[i] = RefSpan{(u16)(2*i), 1};
        pats[i]  = -1;
    }
    cg = CodeGc{0, pats, 0, N};
    i32 f = eufunc(EU_T0, 2*N, 1);
    euop(IR_FUEL, 2)[1].w.lo = 1;
    euop(IR_RETP, 1);
    Code *c = eucode(f);
    c->reflocals  = spans;
    c->nreflocals = N;
    c->gc         = &cg;
    eu.x->fuel = 1;
    expect(eucall(f) == SWASHM_OUTOFFUEL);
    for (i32 i = 0; i < 2*N; i++) {
        eu.x->r.fp[i] = 0;
    }
    eu.x->r.fp[0] = gunode(s, 1, 0);            // young, so rewritten
    swashm_teststeps();
    i64 work  = gcminorrun(s);
    i64 steps = swashm_teststeps().host;        // no Wasm runs
    expect(work>=N && steps>=most*N && steps<=most*work);
    swashm_abandon(eu.x);

    s = gureset();
    static swashm_Table tabs[N];
    static u64          words[2*N];
    for (i32 i = 0; i < N; i++) {
        tabs[i] = {};
        tabs[i].magic = M_TABLE;
        tabs[i].type  = HT_ANY | VT_NULLABLE;
        tabs[i].store = s;
        tabs[i].elems = words + i;
        tabs[i].size  = 1;
        expect(gcroot(s, 0, tabs+i));
    }
    swashm_teststeps();
    work  = gcminorrun(s);
    steps = swashm_teststeps().host;
    expect(work>=2*N && steps>=5*N && steps<=most*work);

    for (i32 i = 0; i < N; i++) {
        expect(gcspan(s, words+N+i, 1, 0, 0));
    }
    swashm_teststeps();
    work  = gcrun(s);
    steps = swashm_teststeps().host;
    expect(work>=2*2*N && steps>=4*2*N && steps<=most*work);
}

// A major collection's work (§11.8), term by term, for what the heap may
// hold in the 256 bytes of a bitmap word, or not: an array of 4 words'
// bytes; 64 of 16 bytes in their place; and these with garbage between
static void unit_gcwork()
{
    i64 work[3];
    for (i32 k = 0; k < 3; k++) {
        swashm_Store *s = gureset();
        for (i32 i = 0; i < (k ? 64 : 1); i++) {
            u64 w = k ? gcnew(s, gu.ai64, 1) : gcnew(s, gu.ai8, 1016);
            expect(w && gchold(s, w));
            expect(k<2 || gcnew(s, gu.ai64, 1));
        }
        work[k] = gcrun(s);
        expect(s->gc.live == 1024);
    }
    // Words to clear; roots; objects marked; words gone through to trace,
    // to expand, with the objects' in them, and to count; words left to
    // find a run's end, an object in it and the next run; runs; granules
    // moved
    expect(work[0] == 4 +  1 +  1 + 4 + 4+ 4 + 4 + 4+3+0 +  1 + 0);
    expect(work[1] == 4 + 64 + 64 + 4 + 4+64 + 4 + 4+0+0 +  1 + 0);
    expect(work[2] == 8 + 64 + 64 + 8 + 8+64 + 8 + 0+8+8 + 64 + 63*4);
}

// What a collection goes through to find its roots is work, whether or
// not there is one in it: each exec, table and segment, one without
// words or dropped too. It is no root, which would raise the threshold.
// unit_gcframes has a host call's parameters. And a field that a mark
// goes past is work, an exnref too, though it is the other heap's
static void unit_gcwalked()
{
    enum { X = 100, N = 9000 };
    static_assert(N*(i64)GC_ROOTWORDS > (i64)GC_MINTHRESH);
    swashm_Store *s = gureset(8<<20);
    GcHeap       *g = &s->gc;
    i64 major = swashm_testgc(s).work;
    i64 minor = swashm_testgcminor(s).work;

    swashm_ExecConfig xc = {};
    xc.stack  = 64;
    xc.frames = 1;
    for (i32 i = 0; i < X; i++) {
        expect(swashm_newexec(s, &xc));
    }
    major += X;
    minor += X;
    expect(swashm_testgc(s).work == major);
    expect(swashm_testgcminor(s).work == minor);

    // New tables and segments are a minor's too, but only the first's
    static swashm_Table tabs[N];
    static u8           dropped[N/8+1];
    u64 *words = make<u64>(&s->region, 2);
    expect(words);
    for (i32 i = 0; i < N; i++) {
        tabs[i] = {};
        tabs[i].magic = M_TABLE;
        tabs[i].type  = HT_ANY | VT_NULLABLE;
        tabs[i].store = s;
        expect(gcroot(s, 0, tabs+i));
        expect(gcspan(s, words, 0, 0, 0));          // no words
        expect(gcspan(s, words, 2, dropped, i));    // two, dropped below
        dropped[i>>3] |= (u8)(1<<(i&7));
    }
    expect(swashm_testgcminor(s).work == minor+3*N);
    expect(swashm_testgcminor(s).work == minor);
    expect(swashm_testgc(s).work == major+3*N);
    expect(g->threshold == (u64)GC_MINTHRESH);
    dropped[0] = 0;                                 // 8 segments back
    expect(swashm_testgc(s).work == major+3*N+8*2);

    // A box is as large as a struct of one exnref, and has none
    static_assert(GU_BOX == GU_EXS);
    i64 work[2] = {};
    for (i32 k = 0; k < 2; k++) {
        i32 r = gchold(s, gcnew(s, k ? gu.exs : (u32)GC_BOXREC, 0));
        expect(gcheld(s, r));
        work[k] = swashm_testgc(s).work;
        gcdrop(s, r);
        swashm_testgc(s);                           // or the next one moves
    }
    expect(work[1] == work[0]+2);                   // to mark, to rewrite
}

// The triggers (§11.8): run()'s exit with the nursery full, the bump
// stop within old + Y and the claim within T + Y; old growing by
// promotion until it passes T, then a major; a bulk op's request (size
// 0) always a minor, after which nothing is young by the running exec's
// view, so a rerun cannot collect again
static void unit_gctriggers()
{
    swashm_Exec  *x = guexec(8<<20);
    swashm_Store *s = x->store;
    GcHeap       *g = &s->gc;
    enum { K = 4096 };
    i32 roots[K];
    for (i32 k = 0; k < K; k++) {
        roots[k] = gchold(s, 0);
    }
    i64 majors = 0;
    for (i32 i = 0; i < 100000; i++) {
        i64 n = g->ncollect, m = g->nminor;
        u64 w = gubumpnode(x, (u32)i, 0);
        g->roots[roots[i%K]-1] = w;
        u64 t = gctrigger(g);
        expect(x->gc.limit <= x->gc.old+GC_YOUNG);
        expect(g->claim <= t+GC_YOUNG && x->gc.limit<=g->claim);
        expect(x->gc.old <= t+GC_YOUNG);
        majors += g->ncollect - n - (g->nminor - m);
    }
    expect(majors>0 && g->nminor>majors);
    gcleave(x);
    expect(gcverify(s));
    gcenter(x);

    x->debt = 0;
    expect(gubumpnode(x, 1, 0));
    expect(guminor(x) > 0);
    for (u64 w = GC_PAD; w <= x->gc.ext+64; w += GC_GRAIN) {
        if (gcisyoungin(&x->gc, w)) {
            expect(0);
            break;
        }
    }
    gcleave(x);
}

// Random programs against a model, in every stress mode: allocation,
// stores through the barrier into old and young objects, host roots
// set and cleared, minors and majors at the triggers and on request.
// Objects carry their identity (a node's val, an array's first element
// as an i31), so the heap reached from the roots must match the model
// after every collection: minors and majors keep the same graph.
struct GuGen {
    u32 rec, len;
    u64 f[6];                       // fields: an id + 1, or a word | 1<<62
};

static u64 guid(swashm_Exec *x, u64 w)
{
    u32 rec = gcload32(x->gc.top - w);
    if (rec == gu.aref) {
        return (u64)swashm_i31value(gcload32(x->gc.top - w + GU_ELEM), 0);
    }
    return gcload32(x->gc.top - w + GU_VAL);
}

static u64 gufieldoff(GuGen *o, i32 k)
{
    if (o->rec == gu.aref) {
        return GU_ELEM + 4*(u64)(k + 1);
    }
    return k==0 ? GU_NEXT : k==1 ? GU_EXT : GU_MORE;
}

static void unit_gcgen()
{
    enum { MAXN = 4000, R = 16 };
    static GuGen objs[MAXN];
    static u64   seen[MAXN];
    static i32   stack[MAXN];
    for (i32 mode = 0; mode <= 3; mode++) {
        for (u64 seed = 1; seed <= (mode ? 6u : 30u); seed++) {
            gu.rng = seed*31 + (u64)mode;
            swashm_Exec  *x = guexec(2<<20);
            swashm_Store *s = x->store;
            GcHeap       *g = &s->gc;
            swashm_Test   t = {};
            t.gcstress = mode;
            swashm_testset(&t);
            i32 roots[R];
            u64 model[R] = {};              // id + 1, or 0
            for (i32 r = 0; r < R; r++) {
                roots[r] = gchold(s, 0);
            }
            i32 n = 0;
            i32 steps = mode ? 600 : 4000;
            for (i32 step = 0; step < steps; step++) {
                u64 op = gurand(16);
                if (op<6 && n<MAXN) {           // allocate, root it
                    b32 arr = gurand(3) == 0;
                    u32 len = arr ? (u32)gurand(6) + 1 : 0;
                    u32 rec = arr ? gu.aref : gurand(2) ? gu.node : gu.sub;
                    u64 b   = arr ? gcround(GU_ELEM + 4*(u64)len)
                                  : rec==gu.node ? GU_NODE : GU_SUB;
                    u64 w   = gubump(x, rec, len, b);
                    expect(w);
                    GuGen *o = objs + n;
                    *o = GuGen{rec, len, {}};
                    if (arr) {
                        gcstore32(x->gc.top - w + GU_ELEM, (u32)swashm_i31(n));
                    } else {
                        gcstore32(x->gc.top - w + GU_VAL, (u32)n);
                    }
                    i32 r = (i32)gurand(R);
                    g->roots[roots[r]-1] = w;
                    model[r] = (u64)n + 1;
                    n++;
                } else if (op < 13) {           // a store through a root
                    i32 a = (i32)gurand(R), b = (i32)gurand(R);
                    if (!model[a]) {
                        continue;
                    }
                    GuGen *o  = objs + model[a] - 1;
                    i32    nf = o->rec==gu.aref ? (i32)o->len - 1
                                                : o->rec==gu.node ? 2 : 3;
                    if (nf <= 0) {
                        continue;
                    }
                    i32 k   = (i32)gurand((u64)nf);
                    u64 off = gufieldoff(o, k);
                    b32 ext = o->rec!=gu.aref && k==1;
                    u64 v   = 0, mv = 0;
                    switch (gurand(4)) {
                    case 0: break;
                    case 1: v = swashm_i31(7);  mv = v | (u64)1<<62;  break;
                    default:
                        v  = g->roots[roots[b]-1];
                        mv = model[b];
                    }
                    gustore(x, g->roots[roots[a]-1], off, v, ext);
                    o->f[k] = mv;
                } else if (op == 13) {
                    i32 r = (i32)gurand(R);
                    g->roots[roots[r]-1] = 0;
                    model[r] = 0;
                } else if (op == 14) {
                    guminor(x);
                } else {
                    gcleave(x);
                    swashm_testgc(s);
                    gcenter(x);
                }
                if (step%97 && step!=steps-1) {
                    continue;
                }
                // Check the heap against the model from the roots
                gcleave(x);
                expect(gcverify(s));
                gcenter(x);
                xset(seen, 0, (iz)sizeof(seen));
                i32 sp = 0;
                for (i32 r = 0; r < R; r++) {
                    u64 w = g->roots[roots[r]-1];
                    expect(model[r] ? w && guid(x, w)==model[r]-1 : !w);
                    if (model[r] && !seen[model[r]-1]) {
                        seen[model[r]-1] = w;
                        stack[sp++] = (i32)model[r] - 1;
                    }
                }
                while (sp) {
                    i32    j  = stack[--sp];
                    GuGen *o  = objs + j;
                    u64    w  = seen[j];
                    i32    nf = o->rec==gu.aref ? (i32)o->len - 1
                                                : o->rec==gu.node ? 2 : 3;
                    for (i32 k = 0; k < nf; k++) {
                        u64 off = gufieldoff(o, k);
                        b32 ext = o->rec!=gu.aref && k==1;
                        u8 *p   = x->gc.top - w + off;
                        u64 v   = ext ? gcload64(p) : gcload32(p);
                        u64 mv  = o->f[k];
                        if (!mv) {
                            expect(!v);
                        } else if (mv >> 62) {
                            expect(v == (mv & ~((u64)1<<62)));
                        } else {
                            expect(v && guid(x, v)==mv-1);
                            if (!seen[mv-1]) {
                                seen[mv-1] = v;
                                stack[sp++] = (i32)mv - 1;
                            } else {
                                expect(seen[mv-1] == v);
                            }
                        }
                    }
                }
            }
            swashm_testset(0);
            gcleave(x);
            for (i32 r = 0; r < R; r++) {
                g->roots[roots[r]-1] = 0;
            }
            expect(swashm_testgc(s).livebytes == 0);
            if (mode == 3) {
                expect(g->nsbover > 0);
            }
        }
    }
}

// Hostile minors: a heap, its boundary, the store buffer and sbover
// scribbled, then minors, which must write nothing outside the cage,
// its reserve and the roots: the region's front and the whole pad (the
// buffer read only, the scratch zero again) are checked
static void unit_gchostileminor()
{
    static byte front[2<<20];
    static u8   pad[GC_PAD];
    for (u64 seed = 1; seed <= 300; seed++) {
        gu.rng = seed*104729;
        swashm_Store *s = gureset(2<<20);
        GcHeap       *g = &s->gc;
        u64 words[64];
        i32 n = (i32)gurand(60) + 2;
        for (i32 i = 0; i < n; i++) {
            u32 recs[] = {gu.node, gu.sub, gu.aref, gu.ai64, gu.ai8};
            u32 rec = recs[gurand(5)];
            words[i] = gcnew(s, rec, (u32)gurand(40));
            expect(words[i]);
        }
        u64 ext = g->view.ext;
        u64 ng  = (ext - GC_PAD)/GC_GRAIN;
        g->view.old = gurand(2) ? words[gurand((u64)n)]     // an edge
                                : GC_PAD + GC_GRAIN*gurand(ng);
        for (i32 k = (i32)gurand(20); k > 0; k--) {
            u64 at = GC_PAD + 4 + 4*gurand((ext - GC_PAD)/4);
            u32 v  = 0;
            switch (gurand(6)) {
            case 0: v = 0xffffffffu;                            break;
            case 1: v = (u32)gurand(0);                         break;
            case 2: v = gu.aref;                                break;
            case 3: v = (u32)words[gurand((u64)n)];             break;
            case 4: v = (u32)(GC_PAD + GC_GRAIN*gurand(ext/GC_GRAIN)); break;
            case 5: v = (u32)g->ntab + (u32)gurand(4);          break;
            }
            gcstore32(g->view.top - at, v);
        }
        g->nsb = (i32)gurand(GC_SBCAP + 1);
        for (i32 i = 0; i < g->nsb; i++) {
            u32 e = 0;
            switch (gurand(5)) {
            case 0: e = (u32)gurand(0);                         break;
            case 1: e = (u32)(GC_PAD + 4*gurand(ext/4 + 8));    break;
            case 2: e = (u32)(words[gurand((u64)n)] - 4*gurand(8)); break;
            case 3: e = (u32)(g->view.old - 4*gurand(4)) | 1;   break;
            case 4: e = (u32)gurand(GC_PAD + 8);                break;
            }
            gcstore32(gcsbentry(g, i), e);
        }
        g->sbover   = gurand(4) == 0;
        g->exnyoung = (b32)gurand(2);
        for (i32 k = 0; k < 8; k++) {
            u64 r = 0;
            switch (gurand(4)) {
            case 0: r = words[gurand((u64)n)];              break;
            case 1: r = GC_PAD + GC_GRAIN*gurand(ext/GC_GRAIN + 4); break;
            case 2: r = gurand(0);                          break;
            case 3: r = 4*gurand(1<<20);                    break;
            }
            expect(gchold(s, r));
        }
        byte *beg = s->region.beg;
        u8   *top = g->view.top;
        xcpy(pad, top - GC_PAD, GC_PAD);
        for (i32 k = 0; k < 2; k++) {
            iz len = s->region.end - beg;
            expect(len <= countof(front));
            xcpy(front, beg, len);
            swashm_testgcminor(s);          // verified or not
            len = s->region.end-beg<len ? s->region.end-beg : len;
            expect(!__builtin_memcmp(front, beg, (uz)len));
            if (!k) {
                expect(!__builtin_memcmp(pad, top - GC_PAD, GC_PAD));
            }
            expect(g->view.ext>=(u64)GC_PAD && g->view.ext<=ext);
            expect(g->view.old==g->view.ext && !g->nsb && !g->sbover);
            expect(s->region.end == gcclaimend(top, g->claim));
            expect(s->region.beg == beg);
        }
    }
}


// gcword: words by canonical type, for cvword
static void unit_gcword()
{
    swashm_Store *s = gureset();
    u64 n   = gcnew(s, gu.node, 0);
    u64 sb  = gcnew(s, gu.sub, 0);
    u64 arr = gcnew(s, gu.aref, 3);
    u64 box = gcnew(s, GC_BOXREC, 0);
    u64 i31 = swashm_i31(5);
    u64 any = HT_ANY | VT_NULLABLE;
    expect(gcword(s, any, 0) && !gcword(s, HT_ANY, 0));
    expect(gcword(s, any, n) && gcword(s, any, box) && gcword(s, any, i31));
    expect(gcword(s, any, 6) && !gcword(s, any, (u64)1<<40 | 2));
    expect(!gcword(s, any, n+8) && !gcword(s, any, 4));
    expect(gcword(s, HT_EQ, n) && gcword(s, HT_EQ, i31));
    expect(!gcword(s, HT_EQ, box) && !gcword(s, HT_EQ, 6));
    expect(gcword(s, HT_I31, i31) && !gcword(s, HT_I31, n));
    expect(gcword(s, HT_STRUCT, sb) && !gcword(s, HT_STRUCT, arr));
    expect(gcword(s, HT_ARRAY, arr) && !gcword(s, HT_ARRAY, n));
    expect(gcword(s, HT_EXTERN, (u64)1<<40 | 2) && gcword(s, HT_EXTERN, n));
    expect(gcword(s, HT_EXTERN, i31) && !gcword(s, HT_EXTERN, (u64)1<<40));
    expect(!gcword(s, HT_NONE, n) && !gcword(s, HT_NOEXTERN, 6));
    expect(gcword(s, HT_NONE | VT_NULLABLE, 0));
}

// Frames (§11.8): exact maps, and a call in progress clipped at its
// base. A Wasm function with an anyref local calls a host function with
// an anyref argument, which writes a word-like i64 result over it and
// collects, the argument kept by callhostfn's copy, which is updated;
// another calls a Wasm callee whose i64 local overlaps its
// anyref result slot, and that callee's host function collects. A copy
// with a traced value is gone through whole, and pays for all of it
static i32 guhost(swashm_Call *call)
{
    swashm_Exec *x = call->exec;
    switch (gu.mode) {
    case 1:
        call->slots[0] = gu.word;
        gu.collected = swashm_testgc(gu.s);
        gu.seen[0] = x->r.fp[0];
        gu.seen[1] = x->r.fp[2];
        gu.seen[2] = x->r.top[-1];      // the argument's copy
        break;
    case 2:
        gu.collected = swashm_testgc(gu.s);
        gu.seen[0] = x->r.fp[-2];       // the caller's local
        gu.seen[1] = x->r.fp[0];        // the callee's i64 local
        break;
    case 3:
        return SWASHM_YIELDED;
    case 4:
        gu.collected = swashm_testgc(gu.s);
        break;
    }
    return SWASHM_OK;
}

static void unit_gcframes()
{
    eureset();
    swashm_Store *s = eu.s;
    s->gc.mode = GCM_GC;            // as a GC module's instantiation sets
    gu.s = s;
    gutable(s);
    expect(gcinit(s));

    static CanonType types[2];
    static u64       vals[2][4] = {{HT_ANY | VT_NULLABLE, VT_I64}, {0}};
    static swashm_Type sigs[2][4];
    static CanonType *self[2];
    for (i32 i = 0; i < 2; i++) {
        CanonType *t = types + i;
        t->magic  = M_TYPE;
        t->kind   = DT_FUNC;
        t->vals   = vals[i];
        t->cvs    = vals[i];
        t->sig    = sigs[i];
        t->store  = s;
        self[i]   = t;
        t->supers = self + i;
    }
    types[0].nparams = types[0].nresults = 1;   // (anyref) -> (i64)
    types[0].pslots  = types[0].rslots   = 1;
    types[0].ptraced = 1;

    i32 host = euhostfunc(guhost);
    eu.funcs[host].type = types + 0;
    i32 host2 = euhostfunc(guhost);             // () -> ()

    static CodeGc  cg[3];
    static RefSpan spans[2];
    static RefNode nodes[2];
    static RefMap  maps[2];
    static i32     pats[4] = {-1, -1, -1, -1};
    static i32     wasm[2] = {1, 1};

    // f: local 0 = A, slot 2 = B, the host call at base 2
    i32   f  = eufunc(EU_T0, 8, 1);
    Cell *ip = euop(IR_CONST32, 2);  ip[1].ri.d = 0;
    Cell *ka = ip;
    ip = euop(IR_CONST32, 2);        ip[1].ri.d = 2;
    Cell *kb = ip;
    ip = euop(IR_CALLX, 2);          ip[1].ri.d = 2;  ip[1].ri.i = host;
    euop(IR_RETP, 1);
    Code *cf = eucode(f);
    spans[0] = RefSpan{0, 1};
    nodes[0] = RefNode{2, 1, -1};
    maps[0]  = RefMap{4, 0};
    cg[0]    = CodeGc{pats, pats, wasm, 1};
    cf->reflocals = spans;      cf->nreflocals = 1;
    cf->refnodes  = nodes;      cf->nrefnodes  = 1;
    cf->refmaps   = maps;       cf->nrefmaps   = 1;
    cf->gc        = cg;

    // g: () -> (anyref), an i64 local 0, calls host2 at base 1
    i32 g = eufunc(EU_T0, 4, 1);
    ip = euop(IR_CONST32, 2);        ip[1].ri.d = 0;
    Cell *kc = ip;
    ip = euop(IR_CONST32, 2);        ip[1].ri.d = 2;  ip[1].ri.i = 0;
    ip = euop(IR_CALLX, 2);          ip[1].ri.d = 1;  ip[1].ri.i = host2;
    ip = euop(IR_RET1, 2);           ip[1].r.a = 2;
    Code *cgc = eucode(g);
    cgc->rslots = 1;
    cg[1] = CodeGc{pats, pats, wasm, 0};
    cgc->gc = cg + 1;

    // h: local 0 = A, calls g at base 2, its anyref result in slot 2
    i32 h = eufunc(EU_T0, 8, 1);
    ip = euop(IR_CONST32, 2);        ip[1].ri.d = 0;
    Cell *kd = ip;
    ip = euop(IR_CALL, 3);           ip[1].r.d = 2;   ip[2].p = cgc;
    euop(IR_RETP, 1);
    Code *ch = eucode(h);
    spans[1] = RefSpan{0, 1};
    nodes[1] = RefNode{2, 1, -1};
    maps[1]  = RefMap{5, 0};                    // the return cell
    cg[2]    = CodeGc{pats+2, pats+2, wasm+1, 1};
    ch->reflocals = spans + 1;  ch->nreflocals = 1;
    ch->refnodes  = nodes + 1;  ch->nrefnodes  = 1;
    ch->refmaps   = maps + 1;   ch->nrefmaps   = 1;
    ch->gc        = cg + 2;

    for (i32 mode = 1; mode <= 2; mode++) {
        swashm_testgc(s);
        u64 garbage = gunode(s, 9, 0);
        u64 wa = gunode(s, 1, 0);
        u64 wb = gunode(s, 2, 0);
        u64 wc = gunode(s, 3, 0);
        expect(garbage && wa && wb && wc);
        i32 rc = gchold(s, wc);
        ka[1].ri.i = kd[1].ri.i = (i32)wa;
        kb[1].ri.i = (i32)wb;
        kc[1].ri.i = (i32)wc;
        gu.mode = mode;
        gu.word = wc;                   // the host's i64 result
        eu.x->fuel = 1000;
        expect(eucall(mode==1 ? f : h) == SWASHM_OK);
        expect(gu.collected.verified);
        u64 na = gu.seen[0];
        expect(na==wa-GU_NODE && guget32(s, na, GU_VAL)==1);    // moved
        expect(gu.seen[1] == wc);       // clipped: not rewritten
        if (mode == 1) {                // the copy keeps B, moved
            expect(gu.seen[2] == wb-GU_NODE);
            expect(gcheld(s, rc) == wc-GU_NODE);
        } else {
            expect(gcheld(s, rc) == wc-2*GU_NODE);
        }
        gcdrop(s, rc);
    }
    gu.mode = 0;

    // A host function that yields suspends the exec at its call, no
    // longer in progress: the frame traces its whole map there, the
    // argument included, as its own
    swashm_testgc(s);
    u64 wa = gunode(s, 1, 0);
    expect(gunode(s, 9, 0));
    u64 wb = gunode(s, 2, 0);
    ka[1].ri.i = (i32)wa;
    kb[1].ri.i = (i32)wb;
    gu.mode    = 3;
    eu.x->fuel = 1000;
    expect(eucall(f) == SWASHM_YIELDED);
    expect(eu.x->state==EXEC_SUSPENDED && eu.x->r.ip==cf->ir+4);
    expect(swashm_testgc(s).verified);
    expect(eu.x->r.fp[0]==wa && eu.x->r.fp[2]==wb-GU_NODE);  // wa oldest
    expect(guget32(s, eu.x->r.fp[2], GU_VAL) == 2);
    swashm_abandon(eu.x);
    expect(swashm_testgc(s).livebytes == 0);

    // f's host function with one parameter, then with two i64s more, and
    // with those and no reference, whose copy needs no look. The frame's
    // own work stays, and so does the heap. If the host calls it instead,
    // the i64s are free, or a trampoline would cost a program more
    gu.mode = 4;
    ka[1].ri.i = kb[1].ri.i = 0;
    i64 work[3] = {};
    i64 enter[3] = {};
    for (i32 k = 0; k < 3; k++) {
        types[0].nparams = types[0].pslots = k ? 3 : 1;
        types[0].ptraced = k<2;
        vals[0][0] = k<2 ? HT_ANY | VT_NULLABLE : VT_I64;
        for (i32 i = 1; i < 4; i++) {
            vals[0][i] = VT_I64;
        }
        eu.x->fuel = 1000;
        expect(eucall(f) == SWASHM_OK);
        work[k] = gu.collected.work;
        expect(eucall(host) == SWASHM_OK);
        enter[k] = gu.collected.work;
    }
    expect(work[1]==work[0]+2 && work[2]<work[0]);
    expect(enter[1]==enter[0] && enter[2]==enter[0]-1);

    // Nor are they paid for once such a call has stopped (§9.5), however
    // the collector gets past them
    gu.mode = 3;
    for (i32 k = 0; k < 3; k++) {
        types[0].nparams = types[0].pslots = k ? 3 : 1;
        types[0].ptraced = k<2;
        vals[0][0] = k<2 ? HT_ANY | VT_NULLABLE : VT_I64;
        i64 major = swashm_testgc(s).work;
        i64 minor = swashm_testgcminor(s).work;
        expect(eucall(host) == SWASHM_YIELDED);
        expect(eu.x->state==EXEC_SUSPENDED && eu.x->r.ip==eu.x->stub);
        expect(swashm_testgc(s).work == major+types[0].ptraced);
        expect(swashm_testgcminor(s).work == minor+types[0].ptraced);
        swashm_abandon(eu.x);
    }
    gu.mode = 0;
}

// Collections of all three kinds while a host function of many parameters
// runs, or has yielded, with no frame yet: the traced parameters alone are
// steps, but the work is as without a list of them (CV_SLOT), and each has
// its object moved and its exception kept
struct GuParams {
    b32 yields;
    i64 work;                   // the three collections'
    i64 steps;
};
static GuParams gup;

static void guparamcollect(swashm_Store *s)
{
    i64 before = teststeps.steps;
    gup.work   = gccollect(s) + 1000*gcminor(s) + 1000000*collect(s);
    gup.steps  = teststeps.steps - before;
}

static i32 guparamhost(swashm_Call *call)
{
    if (gup.yields) {
        return SWASHM_YIELDED;
    }
    guparamcollect(call->exec->store);
    return SWASHM_OK;
}

static void unit_gcparams()
{
    static swashm_Type types[SWASHM_MAXPARAMS];
    static swashm_Val  args[SWASHM_MAXPARAMS];
    i64 work[2][2]  = {};
    i64 steps[2][2] = {};
    for (i32 k = 0; k < 4; k++) {
        b32 wide = k & 1;
        gup = GuParams{};
        gup.yields = k>>1;
        eureset();
        swashm_Store *s = eu.s;
        s->gc.mode = GCM_GC;
        gutable(s);
        expect(gcinit(s));

        // Three of each, all there are or far apart
        i32 n = wide ? SWASHM_MAXPARAMS : 6;
        for (i32 i = 0; i < n; i++) {
            types[i] = i%3 ? SWASHM_I64 : SWASHM_V128;
        }
        for (i32 i = 0; i < 6; i++) {
            types[wide ? 199*i + 1 : i] = i%2 ? SWASHM_ANYREF : SWASHM_EXNREF;
        }
        swashm_FuncType *t = swashm_newfunctype(s, types, n, 0, 0);
        swashm_Func     *f = swashm_newfunc(s, t, guparamhost, 0);
        expect(f);
        i32 want = gup.yields ? SWASHM_YIELDED : SWASHM_OK;

        // Null or not, a GC collection counts all six, and one of
        // exceptions the three exnrefs
        for (i32 i = 0; i < n; i++) {
            args[i] = swashm_Val{};
            args[i].type = types[i];
        }
        guparamcollect(s);
        i64 idle = gup.work;
        gup.work = 0;
        expect(swashm_call(eu.x, f, args, n, 0, 0).status == want);
        if (gup.yields) {
            guparamcollect(s);
            swashm_abandon(eu.x);
        }
        expect(gup.work == idle + 6 + 1000*6 + 1000000*3);

        expect(gunode(s, 0, 0));                    // garbage: others move
        u64 any = 0;
        u64 exn = 0;
        for (i32 i = 0; i < n; i++) {
            if (types[i] == SWASHM_ANYREF) {
                any = args[i].as.ref = gunode(s, (u32)i, 0);
            } else if (types[i] == SWASHM_EXNREF) {
                exn = args[i].as.ref = exnnew(s, eu.tags+EU_TAG0, 0);
            }
        }
        expect(any && exn);
        expect(swashm_call(eu.x, f, args, n, 0, 0).status == want);
        if (gup.yields) {
            guparamcollect(s);
            u64 *slot = eu.x->r.fp;
            i32  bad  = 0;
            for (i32 i = 0; i < n; i++) {
                if (types[i] == SWASHM_ANYREF) {
                    bad += *slot != args[i].as.ref-GU_NODE;
                    bad += guget32(s, *slot, GU_VAL) != (u32)i;
                } else if (types[i] == SWASHM_EXNREF) {
                    bad += !exnget(&s->exns, *slot);
                }
                slot += types[i]==SWASHM_V128 ? 2 : 1;
            }
            expect(!bad);
        }
        expect(gcverify(s));
        work[gup.yields][wide]  = gup.work;
        steps[gup.yields][wide] = gup.steps;
    }
    for (i32 k = 0; k < 2; k++) {
        expect(work[k][0] == work[k][1]);
        expect(steps[k][0]==steps[k][1] && steps[k][0]>0);
    }
}

// callhostfn's view exchange (gchostleave, gchostenter): a host function
// that changes one field of the store's view (ext, limit, tab, or
// nothing), and the next host call of the same activation, which finds
// the exec's view equal to the store's, field by field, then restores
// the store's; the exec takes that back too, and gives it at the end.
// M12 (fix interp v1): old alone, after a nested call on the same exec,
// whose end spoils the exec's view (api.cpp's enter), so that the plain
// form, which skips old, enters; and old alone without one, which the
// GC form takes and the plain form, by its argument, does not.
struct GuView {
    i32          field;         // 0 none, 1 ext, 2 limit, 3 tab, 4 old
    i32          step;          //   after a nested call, 5 old alone
    b32          same;
    b32          sameold;
    GcView       saved;
    swashm_Func *nested;
};
static GuView guv;

static i32 gunested(swashm_Call *)
{
    return SWASHM_OK;
}

static i32 guview(swashm_Call *call)
{
    static u32 other[8];
    swashm_Exec *x = call->exec;
    GcView      *v = &x->store->gc.view;
    if (guv.step++ == 0) {
        guv.saved = *v;
        switch (guv.field) {
        case 1: v->ext   += 8;      break;
        case 2: v->limit += 8;      break;
        case 3: v->tab    = other;  break;
        case 4:
        case 5: v->old   -= 8;      break;
        }
    } else {
        GcView *g = &x->gc;
        guv.same = g->top==v->top && g->ext==v->ext && g->limit==v->limit &&
                   g->tab==v->tab && g->tabmask==v->tabmask;
        guv.sameold = g->old == v->old;
        *v = guv.saved;
    }
    if (guv.field == 4) {
        expect(!swashm_call(x, guv.nested, 0, 0, 0, 0).status);
        expect(!x->gc.ext);
    }
    return SWASHM_OK;
}

static void unit_gchostview()
{
    eureset();
    swashm_Store *s = eu.s;
    gutable(s);
    expect(gcinit(s));

    i32 host = euhostfunc(guview);
    i32 f    = eufunc(EU_T0, 4, 1);
    Cell *ip = euop(IR_CALLX, 2);  ip[1].ri.d = 0;  ip[1].ri.i = host;
    ip = euop(IR_CALLX, 2);        ip[1].ri.d = 0;  ip[1].ri.i = host;
    euop(IR_RETP, 1);

    swashm_Func *nested = swashm_newfunc(
        s, swashm_newfunctype(s, 0, 0, 0, 0), gunested, 0
    );
    for (i32 mode = 0; mode < 2; mode++) {  // the plain form, the GC form
        s->gc.mode = mode ? GCM_GC : GCM_NONE;
        for (i32 field = 0; field < 6; field++) {
            GcView before = s->gc.view;
            guv = GuView{};
            guv.field  = field;
            guv.nested = nested;
            eu.x->fuel = 1000;
            expect(eucall(f) == SWASHM_OK);
            expect(guv.step==2 && guv.same);
            expect(guv.sameold == (mode || field!=5));
            GcView *v = &s->gc.view;
            expect(v->top==before.top && v->ext==before.ext &&
                   v->limit==before.limit && v->tab==before.tab &&
                   v->tabmask==before.tabmask && v->old==before.old);
        }
    }
    s->gc.mode = GCM_NONE;
}

// A tag of s for exceptions of one anyref.
static swashm_Tag *gutag(swashm_Store *s)
{
    static CanonType  type;
    static u64        vals[1] = {HT_ANY | VT_NULLABLE};
    static CanonType *self;
    static swashm_Tag tag;
    type.magic   = M_TYPE;
    type.kind    = DT_FUNC;
    type.nparams = 1;
    type.pslots  = 1;
    type.vals    = vals;
    type.cvs     = vals;
    type.store   = s;
    self         = &type;
    type.supers  = &self;
    tag.magic    = M_TAG;
    tag.type     = &type;
    tag.store    = s;
    return &tag;
}

// The exception heap and the GC heap trace into each other (§11.8): a
// payload's object lives while its exception does, an exnref field
// keeps its exception, and a cycle through both dies
static void unit_gcexn()
{
    swashm_Store *s   = gureset();
    GcHeap       *g   = &s->gc;
    swashm_Tag   *tag = gutag(s);
    g->exnfields = 1;

    // The cycle: E's payload holds O, O's field holds E
    expect(gunode(s, 0, 0));                    // garbage, so O moves
    u64 o = gcnew(s, gu.exs, 0);
    u64 pay[1] = {o};
    u64 e = exnnew(s, tag, pay);
    expect(o && e);
    guset64(s, o, GU_EXN, e);
    expect(swashm_testgc(s).livebytes == GU_EXS);   // the payload's a root
    o = o - GU_NODE;
    expect(exnpayload(exnget(&s->exns, e))[0] == o);
    expect(guget64(s, o, GU_EXN) == e);
    swashm_TestExn c = swashm_testcollect(s);
    expect(c.live==0 && !exnget(&s->exns, e));
    expect(swashm_testgc(s).livebytes == 0);

    // Rooted at O: E lives through the exnref field, then dies with O
    o = gcnew(s, gu.exs, 0);
    pay[0] = o;
    e = exnnew(s, tag, pay);
    guset64(s, o, GU_EXN, e);
    i32 r = gchold(s, o);
    c = swashm_testcollect(s);
    expect(c.live==1 && exnget(&s->exns, e));
    expect(swashm_testgc(s).livebytes == GU_EXS);
    gcdrop(s, r);
    c = swashm_testcollect(s);
    expect(c.live==0 && swashm_testgc(s).livebytes==0);

    // Pinned E: O lives as its payload, moves, and the payload follows
    expect(gunode(s, 0, 0));
    o = gcnew(s, gu.exs, 0);
    pay[0] = o;
    e = exnnew(s, tag, pay);
    expect(exnpin(s, e));
    c = swashm_testcollect(s);
    expect(c.live == 1);
    expect(swashm_testgc(s).livebytes == GU_EXS);
    expect(exnpayload(exnget(&s->exns, e))[0] == o-GU_NODE);

    // Without exnref fields in the store, no joint mark
    g->exnfields = 0;
    s->exns.npins = 0;
    o = gcnew(s, gu.exs, 0);
    pay[0] = o;
    u64 e2 = exnnew(s, tag, pay);
    guset64(s, o, GU_EXN, e2);
    r = gchold(s, o);
    c = swashm_testcollect(s);
    expect(!exnget(&s->exns, e2) && !exnget(&s->exns, e));
    gcdrop(s, r);
    expect(swashm_testgc(s).verified);
}

// Arrays that each fill the mark stack before they name the next, and a
// node beside the other arrays', so that its bitmap word is listed for
// each; the last names exnrefs whose payloads fill the stack in a joint
// mark. Every reference is to an older object, then to a newer one, in the
// same heap back to front, for which nothing is pushed. Every kind of mark
// has as much work for both, and takes no more steps than that pays for
static void unit_gcspill()
{
    enum { C = 6, F = GC_STACK, E = F + 100, X = C + E, N = X+2 + C*(F+1) };
    static u64 w[N];                // by age, or the opposite
    i64 most = SWASHM_STEPFUEL / (i64)GC_WORKFUEL;
    u64 sum  = (u64)(X + C*F)*GU_NODE +
               C*gcround(GU_ELEM + 4*(u64)(F + 2)) +
               gcround(GU_ELEM + 8*(u64)E);
    u32 fill = (u32)(2*GC_UNIT - GU_ELEM - sum%GC_UNIT);
    for (i32 mark = 0; mark < 3; mark++) {
        i64 work[2] = {};
        for (i32 newer = 0; newer < 2; newer++) {
            swashm_Store *s   = gureset();
            swashm_Tag   *tag = gutag(s);
            u32 axs = gurecord(s, GR_ARRAY, 0, 0, 8, GK_EXN, 0, 0, 1);
            s->gc.exnfields = 1;
            expect(gcnew(s, gu.ai8, GC_UNIT-GU_ELEM));  // garbage: all move
            for (i32 k = 0; k < N; k++) {
                i32 i = newer ? N-1-k : k;
                i32 a = i - X - 1;
                w[i] = i==X   ? gcnew(s, axs, E) :
                       i==N-1 ? gcnew(s, gu.ai8, fill) :
                       a>=0 && a%(F+1)==F ? gcnew(s, gu.aref, F + 2) :
                                gunode(s, (u32)i, 0);
                expect(w[i]);
            }
            for (i32 i = 0; i < E; i++) {
                u64 e = exnnew(s, tag, w+C+i);
                expect(e);
                guset64(s, w[X], GU_ELEM + 8*(u64)i, e);
            }
            i32 last = X;
            for (i32 c = 0; c < C; c++) {
                i32 a = last + F + 1;
                for (i32 i = 0; i < F; i++) {
                    guset32(s, w[a], GU_ELEM + 4*(u64)i, (u32)w[a-F+i]);
                }
                guset32(s, w[a], GU_ELEM + 4*F, (u32)w[last]);
                guset32(s, w[a], GU_ELEM + 4*(F+1), (u32)w[c]);
                last = a;
            }
            i32 root = gchold(s, w[last]);
            expect(gchold(s, w[N-1]) && gcverify(s));

            swashm_teststeps();
            work[newer] = mark==0 ? gcminorrun(s) : mark==1 ? gcrun(s) :
                                                swashm_testcollect(s).work;
            i64 steps = swashm_teststeps().host;
            expect(work[newer]>4*N && steps<=most*work[newer]);
            expect(gcverify(s));
            if (mark == 2) {
                swashm_testgc(s);                       // now they move
            }
            expect(s->gc.view.ext == GC_PAD + sum + GU_ELEM + fill);
            u64 a = gcheld(s, root);
            expect(a == w[last]-GC_UNIT);
            for (i32 c = C-1; c >= 0; c--) {
                for (i32 i = 0; i < F; i++) {
                    u64 o = guget32(s, a, GU_ELEM + 4*(u64)i);
                    expect(guget32(s, o, GU_VAL) == (u32)(last-F+i));
                }
                u64 o = guget32(s, a, GU_ELEM + 4*(F+1));
                expect(guget32(s, o, GU_VAL) == (u32)c);
                a     = guget32(s, a, GU_ELEM + 4*F);
                last -= F + 1;
            }
            for (i32 i = 0; i < E; i++) {
                Exn *e = exnget(&s->exns, guget64(s, a, GU_ELEM + 8*(u64)i));
                expect(e && guget32(s, exnpayload(e)[0], GU_VAL)==(u32)(C+i));
            }
        }
        expect(work[0] == work[1]);
    }
}

// Root work in Wasm terms (§11.8), through real modules: plain and
// optimized translation pay the same fuel for every collection, which a
// frame's root word more or less changes, normally and in stress mode.
// From wasm-tools, the module (abridged):
//   $f (n) -> (ref null $s): a list of n nodes, left in $keep
//   $r (n, d) -> (ref null $s): at depth d, $f's list; else
//     (local.set $p (global.get $base)) (call $r n d-1) (drop)
//     (local.get $p) (struct.new_default $s) (drop) (drop)
//     (global.get $keep)
//   $a (p (ref null $s), n, d) -> i32:
//     (local.get $p) (call $step n d) (struct.get $s 0)
//   $step (n, d): (call $a $base n d-1) if d, else (call $f n); dropped
//   "ret" (k) and "alias" (k): k calls of $r 64 32, or $a $base 64 32
// In optimized $r the alias leaves no node and emits nothing, so
// struct.new_default would start at the call's return cell, and its map,
// which counts as many, take the place of the call's: it gets a cell of
// its own (xrefsplit), as a plain COPY gives it. A waiting frame's k comes
// from its callee's type, not from node slots past its call's base. In
// optimized $a the alias is the only traced value: maps and no nodes,
// which both collectors must still find.
static u8 guroots[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x27, 0x06, 0x5f,
    0x02, 0x7f, 0x01, 0x63, 0x00, 0x01, 0x60, 0x01, 0x7f, 0x01, 0x63, 0x00,
    0x60, 0x02, 0x7f, 0x7f, 0x01, 0x63, 0x00, 0x60, 0x03, 0x63, 0x00, 0x7f,
    0x7f, 0x01, 0x7f, 0x60, 0x02, 0x7f, 0x7f, 0x00, 0x60, 0x01, 0x7f, 0x01,
    0x7f, 0x03, 0x07, 0x06, 0x01, 0x02, 0x03, 0x04, 0x05, 0x05, 0x06, 0x0d,
    0x02, 0x63, 0x00, 0x01, 0xd0, 0x00, 0x0b, 0x63, 0x00, 0x01, 0xd0, 0x00,
    0x0b, 0x07, 0x0f, 0x02, 0x03, 0x72, 0x65, 0x74, 0x00, 0x04, 0x05, 0x61,
    0x6c, 0x69, 0x61, 0x73, 0x00, 0x05, 0x0a, 0xc7, 0x01, 0x06, 0x1d, 0x00,
    0xd0, 0x00, 0x24, 0x00, 0x03, 0x40, 0x20, 0x00, 0x23, 0x00, 0xfb, 0x00,
    0x00, 0x24, 0x00, 0x20, 0x00, 0x41, 0x01, 0x6b, 0x22, 0x00, 0x0d, 0x00,
    0x0b, 0x23, 0x00, 0x0b, 0x27, 0x01, 0x01, 0x63, 0x00, 0x20, 0x01, 0x45,
    0x04, 0x40, 0x20, 0x00, 0x10, 0x00, 0x0f, 0x0b, 0x23, 0x01, 0x21, 0x02,
    0x20, 0x00, 0x20, 0x01, 0x41, 0x01, 0x6b, 0x10, 0x01, 0x1a, 0x20, 0x02,
    0xfb, 0x01, 0x00, 0x1a, 0x1a, 0x23, 0x00, 0x0b, 0x0e, 0x00, 0x20, 0x00,
    0x20, 0x01, 0x20, 0x02, 0x10, 0x03, 0xfb, 0x02, 0x00, 0x00, 0x0b, 0x19,
    0x00, 0x20, 0x01, 0x04, 0x40, 0x23, 0x01, 0x20, 0x00, 0x20, 0x01, 0x41,
    0x01, 0x6b, 0x10, 0x02, 0x1a, 0x05, 0x20, 0x00, 0x10, 0x00, 0x1a, 0x0b,
    0x0b, 0x2c, 0x01, 0x01, 0x7f, 0x41, 0x03, 0xd0, 0x00, 0xfb, 0x00, 0x00,
    0x24, 0x01, 0x03, 0x40, 0x20, 0x01, 0x41, 0xc0, 0x00, 0x41, 0x20, 0x10,
    0x01, 0xd4, 0xfb, 0x02, 0x00, 0x00, 0x6a, 0x21, 0x01, 0x20, 0x00, 0x41,
    0x01, 0x6b, 0x22, 0x00, 0x0d, 0x00, 0x0b, 0x20, 0x01, 0x0b, 0x29, 0x01,
    0x01, 0x7f, 0x41, 0x03, 0xd0, 0x00, 0xfb, 0x00, 0x00, 0x24, 0x01, 0x03,
    0x40, 0x20, 0x01, 0x23, 0x01, 0x41, 0xc0, 0x00, 0x41, 0x20, 0x10, 0x02,
    0x6a, 0x21, 0x01, 0x20, 0x00, 0x41, 0x01, 0x6b, 0x22, 0x00, 0x0d, 0x00,
    0x0b, 0x20, 0x01, 0x0b, 0x00, 0x78, 0x04, 0x6e, 0x61, 0x6d, 0x65, 0x01,
    0x10, 0x04, 0x00, 0x01, 0x66, 0x01, 0x01, 0x72, 0x02, 0x01, 0x61, 0x03,
    0x04, 0x73, 0x74, 0x65, 0x70, 0x02, 0x38, 0x06, 0x00, 0x01, 0x00, 0x01,
    0x6e, 0x01, 0x03, 0x00, 0x01, 0x6e, 0x01, 0x01, 0x64, 0x02, 0x01, 0x70,
    0x02, 0x03, 0x00, 0x01, 0x70, 0x01, 0x01, 0x6e, 0x02, 0x01, 0x64, 0x03,
    0x02, 0x00, 0x01, 0x6e, 0x01, 0x01, 0x64, 0x04, 0x02, 0x00, 0x01, 0x6b,
    0x01, 0x03, 0x61, 0x63, 0x63, 0x05, 0x02, 0x00, 0x01, 0x6b, 0x01, 0x03,
    0x61, 0x63, 0x63, 0x03, 0x10, 0x03, 0x00, 0x01, 0x00, 0x01, 0x6c, 0x04,
    0x01, 0x00, 0x01, 0x6c, 0x05, 0x01, 0x00, 0x01, 0x6c, 0x04, 0x04, 0x01,
    0x00, 0x01, 0x73, 0x07, 0x0d, 0x02, 0x00, 0x04, 0x6b, 0x65, 0x65, 0x70,
    0x01, 0x04, 0x62, 0x61, 0x73, 0x65,
};

static i64 guwasm(swashm_Module *m, char const *name, i32 k, i32 *out)
{
    swashm_Arena  region = gu.region;
    swashm_Store *s      = swashm_newstore(&region, 0);
    swashm_Exec  *x      = swashm_newexec(s, 0);
    expect(s && x);
    swashm_setfuel(x, (long long)1<<40);
    swashm_Result r = swashm_instantiate(x, m, 0, 0);
    expect(r.status == SWASHM_OK);
    swashm_Str   n = {(u8 *)name, (iz)__builtin_strlen(name)};
    swashm_Func *f = swashm_export(r.instance, n).as.func;
    swashm_Val   a = {};
    swashm_Val   v = {};
    a.type   = SWASHM_I32;
    a.as.i32 = k;
    i64 fuel = swashm_fuel(x);
    r = swashm_call(x, f, &a, 1, &v, 1);
    expect(r.status == SWASHM_OK);
    expect(s->gc.ncollect > 0);
    *out = v.as.i32;
    return fuel - swashm_fuel(x);
}

static void unit_gcwasmroots()
{
    gureset();                      // gu.region
    swashm_Module *mods[2];
    for (i32 plain = 0; plain < 2; plain++) {
        testhooks.plain = plain;
        mods[plain] = storeload(guroots, countof(guroots));
        testhooks.plain = 0;
    }
    char const *names[] = {"ret", "alias"};
    for (i32 stress = 0; stress < 2; stress++) {
        for (i32 i = 0; i < countof(names); i++) {
            i32 k = stress ? 20 : 600;
            i32 res[2];
            i64 fuel[2];
            for (i32 plain = 0; plain < 2; plain++) {
                testhooks.gcstress = stress;
                fuel[plain] = guwasm(mods[plain], names[i], k, res + plain);
                testhooks.gcstress = 0;
            }
            expect(res[0]==res[1] && res[0]==(i ? 3*k : k));
            expect(fuel[0] == fuel[1]);
        }
    }
}

// A recursion runs out of stack at the same depth, for the same fuel, in
// every translation, though its br_on_cast's lone value moves, by a
// scratch slot above it, only where it is still in its local: in
// optimized code (xbrcast, §6.3). That slot is the frame's last. From
// wasm-tools:
//   (type $s (struct))
//   (func $cast (export "cast") (param $n i32)
//     (local $x anyref) (local i32 i32 i32 i32 i32 i32 i32)
//     (i32.const 1) (i32.const 2) (i32.const 3) (i32.const 4)
//     (block $l (result anyref)
//       (br_on_cast $l anyref i31ref (local.get $x)))
//     (drop) (drop) (drop) (drop) (drop)
//     (if (local.get $n)
//       (then (call $cast (i32.sub (local.get $n) (i32.const 1))))))
//   "fail" (n): the same with br_on_cast_fail to (ref $s)
// Each call takes 9 slots, so a slot more or less in the frame shows for
// one size of the stack in 9, and for the default one at 14,562 calls.
static u8 gucastframe[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x07, 0x02, 0x5f,
    0x00, 0x60, 0x01, 0x7f, 0x00, 0x03, 0x03, 0x02, 0x01, 0x01, 0x07, 0x0f,
    0x02, 0x04, 0x63, 0x61, 0x73, 0x74, 0x00, 0x00, 0x04, 0x66, 0x61, 0x69,
    0x6c, 0x00, 0x01, 0x0a, 0x57, 0x02, 0x2a, 0x02, 0x01, 0x6e, 0x07, 0x7f,
    0x41, 0x01, 0x41, 0x02, 0x41, 0x03, 0x41, 0x04, 0x02, 0x6e, 0x20, 0x01,
    0xfb, 0x18, 0x03, 0x00, 0x6e, 0x6c, 0x0b, 0x1a, 0x1a, 0x1a, 0x1a, 0x1a,
    0x20, 0x00, 0x04, 0x40, 0x20, 0x00, 0x41, 0x01, 0x6b, 0x10, 0x00, 0x0b,
    0x0b, 0x2a, 0x02, 0x01, 0x6e, 0x07, 0x7f, 0x41, 0x01, 0x41, 0x02, 0x41,
    0x03, 0x41, 0x04, 0x02, 0x6e, 0x20, 0x01, 0xfb, 0x19, 0x01, 0x00, 0x6e,
    0x00, 0x0b, 0x1a, 0x1a, 0x1a, 0x1a, 0x1a, 0x20, 0x00, 0x04, 0x40, 0x20,
    0x00, 0x41, 0x01, 0x6b, 0x10, 0x01, 0x0b, 0x0b,
};

static void unit_gccastframe()
{
    gureset();                      // gu.region
    swashm_Module *mods[3];         // optimized, plain, for debugging
    for (i32 m = 0; m < 3; m++) {
        testhooks.plain = m == 1;
        mods[m] = storeloadf(gucastframe, countof(gucastframe), 0,
                             m==2 ? SWASHM_LOAD_DEBUG : 0);
        testhooks.plain = 0;
        expect(swashm_testframes(mods[m]) == swashm_testframes(mods[0]));
    }
    for (i32 i = 0; i < 2*(9+3); i++) {
        i32 status[3];
        i64 fuel[3];
        for (i32 m = 0; m < 3; m++) {
            swashm_Arena      region = gu.region;
            swashm_Store     *s      = swashm_newstore(&region, 0);
            swashm_ExecConfig conf   = {};
            conf.stack = i/2<9 ? 4096 + i/2*8 : 0;
            swashm_Exec  *x = swashm_newexec(s, &conf);
            swashm_Result r = swashm_instantiate(x, mods[m], 0, 0);
            expect(r.status == SWASHM_OK);
            swashm_Val n = {};
            n.type   = SWASHM_I32;
            n.as.i32 = i/2<9 ? 1000 : 14561 + i/2-9;
            swashm_setfuel(x, 1<<30);
            r = swashm_call(x, swashm_exportat(r.instance, i%2).as.func,
                            &n, 1, 0, 0);
            status[m] = r.status;
            fuel[m]   = swashm_fuel(x);
        }
        expect(status[0] == (i/2==9 ? SWASHM_OK : SWASHM_EXHAUSTED));
        expect(status[1]==status[0] && status[2]==status[0]);
        expect(fuel[1]==fuel[0] && fuel[2]==fuel[0]);
    }
}

// A host function that stops after a nested call collected is rerun
// with its arguments as they are now (§11.8): callhostfn keeps a copy
// the collector updates, and a stop puts it back. The host function
// (anyref) -> (anyref) runs "garbage" on a second exec, which moves its
// argument's object, and yields; rerun, it returns its argument, which
// "call" casts and reads. The argument comes from a Wasm call site, a
// fresh object or an old one, then from the host directly (an ENTER
// activation), and the frame is traced, suspended, by its whole map.
// From wasm-tools:
//   (type $s (struct (field i32)))
//   (import "env" "h" (func $h (param anyref) (result anyref)))
//   "mk" (i32) -> anyref: (struct.new $s)
//   "garbage" (n): n objects dropped
//   "call" (anyref) -> i32: (struct.get $s 0 (ref.cast (call $h)))
//   "call2" (i32) -> i32: the same of (call $h (struct.new $s))
//   "get" (anyref) -> i32: (struct.get $s 0 (ref.cast))
static u8 gustop[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x1d, 0x06, 0x5f,
    0x01, 0x7f, 0x00, 0x60, 0x01, 0x6e, 0x01, 0x6e, 0x60, 0x01, 0x7f, 0x01,
    0x6e, 0x60, 0x01, 0x7f, 0x00, 0x60, 0x01, 0x6e, 0x01, 0x7f, 0x60, 0x01,
    0x7f, 0x01, 0x7f, 0x02, 0x09, 0x01, 0x03, 0x65, 0x6e, 0x76, 0x01, 0x68,
    0x00, 0x01, 0x03, 0x06, 0x05, 0x02, 0x03, 0x04, 0x05, 0x04, 0x07, 0x25,
    0x05, 0x02, 0x6d, 0x6b, 0x00, 0x01, 0x07, 0x67, 0x61, 0x72, 0x62, 0x61,
    0x67, 0x65, 0x00, 0x02, 0x04, 0x63, 0x61, 0x6c, 0x6c, 0x00, 0x03, 0x05,
    0x63, 0x61, 0x6c, 0x6c, 0x32, 0x00, 0x04, 0x03, 0x67, 0x65, 0x74, 0x00,
    0x05, 0x0a, 0x4b, 0x05, 0x07, 0x00, 0x20, 0x00, 0xfb, 0x00, 0x00, 0x0b,
    0x16, 0x00, 0x03, 0x40, 0x20, 0x00, 0xfb, 0x00, 0x00, 0x1a, 0x20, 0x00,
    0x41, 0x01, 0x6b, 0x21, 0x00, 0x20, 0x00, 0x0d, 0x00, 0x0b, 0x0b, 0x0d,
    0x00, 0x20, 0x00, 0x10, 0x00, 0xfb, 0x16, 0x00, 0xfb, 0x02, 0x00, 0x00,
    0x0b, 0x10, 0x00, 0x20, 0x00, 0xfb, 0x00, 0x00, 0x10, 0x00, 0xfb, 0x16,
    0x00, 0xfb, 0x02, 0x00, 0x00, 0x0b, 0x0b, 0x00, 0x20, 0x00, 0xfb, 0x16,
    0x00, 0xfb, 0x02, 0x00, 0x00, 0x0b, 0x00, 0x19, 0x04, 0x6e, 0x61, 0x6d,
    0x65, 0x01, 0x04, 0x01, 0x00, 0x01, 0x68, 0x03, 0x06, 0x01, 0x02, 0x01,
    0x00, 0x01, 0x6c, 0x04, 0x04, 0x01, 0x00, 0x01, 0x73,
};

static swashm_Func *guexport(swashm_Instance *inst, char const *name)
{
    swashm_Str n = {(u8 *)name, (iz)__builtin_strlen(name)};
    return swashm_export(inst, n).as.func;
}

static swashm_Val guval(swashm_Type t, u64 w)
{
    swashm_Val v = {};
    v.type   = t;
    v.as.ref = w;
    if (t == SWASHM_I32) {
        v.as.i32 = (i32)w;
    }
    return v;
}

struct GuStop {
    swashm_Exec     *x2;
    swashm_Instance *inst;
    i32              calls;
    i64              collected;
};
static GuStop gs;

static i32 gustophost(swashm_Call *call)
{
    gs.calls++;
    if (!call->resumed) {
        swashm_Val    n = guval(SWASHM_I32, 40000);
        i64           c = gs.x2->store->gc.ncollect;
        swashm_Result r = swashm_call(gs.x2, guexport(gs.inst, "garbage"),
                                      &n, 1, 0, 0);
        expect(r.status == SWASHM_OK);
        gs.collected += gs.x2->store->gc.ncollect - c;
        return SWASHM_YIELDED;
    }
    return SWASHM_OK;               // the argument is the result
}

static void unit_gcstop()
{
    gureset();
    swashm_Module *m      = storeload(gustop, countof(gustop));
    swashm_Arena   region = gu.region;
    swashm_Store  *s      = swashm_newstore(&region, 0);
    swashm_Exec   *x      = swashm_newexec(s, 0);
    gs = GuStop{};
    gs.x2 = swashm_newexec(s, 0);
    swashm_Type   any = SWASHM_ANYREF;
    swashm_Func  *h   = swashm_newfunc(s, swashm_newfunctype(s, &any, 1,
                                                             &any, 1),
                                       gustophost, 0);
    swashm_Extern imp = {};
    imp.kind    = SWASHM_EXTERN_FUNC;
    imp.as.func = h;
    swashm_Result r = swashm_instantiate(x, m, &imp, 1);
    expect(r.status == SWASHM_OK);
    gs.inst = r.instance;

    for (i32 variant = 0; variant < 3; variant++) {
        swashm_Val n = guval(SWASHM_I32, 5000);
        swashm_Val v = {};
        expect(!swashm_call(x, guexport(gs.inst, "garbage"),
                            &n, 1, 0, 0).status);   // older garbage
        i64 c = gs.collected;
        i32 want = 42 + variant;
        n = guval(SWASHM_I32, (u64)want);
        if (variant == 1) {
            r = swashm_call(x, guexport(gs.inst, "call2"), &n, 1, &v, 1);
        } else {
            expect(!swashm_call(x, guexport(gs.inst, "mk"),
                                &n, 1, &v, 1).status);
            swashm_Val a = guval(SWASHM_ANYREF, v.as.ref);
            swashm_Func *f = variant ? h : guexport(gs.inst, "call");
            swashm_Type  t = variant ? SWASHM_ANYREF : SWASHM_I32;
            v = guval(t, 0);
            r = swashm_call(x, f, &a, 1, &v, 1);
        }
        expect(r.status==SWASHM_YIELDED && gs.collected>c);
        expect(swashm_testgc(s).verified);  // suspended: its whole map
        r = swashm_resume(x);
        expect(r.status == SWASHM_OK);
        if (variant == 2) {             // h's result, read by Wasm
            swashm_Val a = v;
            expect(!swashm_call(x, guexport(gs.inst, "get"),
                                &a, 1, &v, 1).status);
        }
        expect(v.as.i32 == want);
    }
    expect(gs.calls == 6);
}

// callhostfn's two forms (§11.8, fix heap w1): a GC store's host calls
// keep the argument copy above their slots, so nested calls start P
// slots higher, and every other store's do not, which keeps the copy's
// cost out of their host calls (G-perf hostcall). The host function
// (anyref) -> (anyref), with one slot either way, records where nested
// calls would start, called directly and, in the GC store, from Wasm.
// The plain form skips gchostleave: a host function of a fresh store
// that instantiates the GC module and allocates on a second exec, the
// store now GCM_GC, leaves the cage to the store as it grew, and its
// exec takes it, so the store keeps its view when the call ends; the
// next call takes the GC form.
struct GuForm {
    iz               top;
    swashm_Module   *m;
    swashm_Exec     *x2;
    swashm_Func     *h;
    swashm_Instance *inst;
};
static GuForm gf;

static i32 guformhost(swashm_Call *call)
{
    gf.top = call->exec->r.top - call->slots;
    if (gf.m) {                     // the flip: once
        swashm_Extern imp = {};
        imp.kind    = SWASHM_EXTERN_FUNC;
        imp.as.func = gf.h;
        swashm_Result r = swashm_instantiate(gf.x2, gf.m, &imp, 1);
        expect(r.status == SWASHM_OK);
        gf.inst = r.instance;
        gf.m    = 0;
        swashm_Val n = guval(SWASHM_I32, 100);
        expect(!swashm_call(gf.x2, guexport(gf.inst, "garbage"),
                            &n, 1, 0, 0).status);
    }
    return SWASHM_OK;
}

static void unit_gchostform()
{
    for (i32 gc = 0; gc < 3; gc++) {        // plain, GC, the flip
        gureset();
        swashm_Arena  region = gu.region;
        swashm_Store *s      = swashm_newstore(&region, 0);
        swashm_Exec  *x      = swashm_newexec(s, 0);
        swashm_Type   any    = SWASHM_ANYREF;
        swashm_Func  *h      = swashm_newfunc(
            s, swashm_newfunctype(s, &any, 1, &any, 1), guformhost, 0
        );
        swashm_Instance *inst = 0;
        gf = GuForm{};
        if (gc == 2) {
            gf.m  = storeload(gustop, countof(gustop));
            gf.x2 = swashm_newexec(s, 0);
            gf.h  = h;
        } else if (gc) {
            swashm_Module *m   = storeload(gustop, countof(gustop));
            swashm_Extern  imp = {};
            imp.kind    = SWASHM_EXTERN_FUNC;
            imp.as.func = h;
            swashm_Result r = swashm_instantiate(x, m, &imp, 1);
            expect(r.status == SWASHM_OK);
            inst = r.instance;
        }
        expect((s->gc.mode == GCM_GC) == (gc == 1));

        swashm_Val a = guval(SWASHM_ANYREF, 0);
        swashm_Val v = guval(SWASHM_ANYREF, 1);
        expect(!swashm_call(x, h, &a, 1, &v, 1).status);
        expect(gf.top==1+(gc==1) && v.as.ref==0);

        if (gc == 2) {
            GcView *g = &x->gc;
            GcView *w = &s->gc.view;
            expect(s->gc.mode==GCM_GC && w->ext>GC_PAD);
            expect(g->top==w->top && g->ext==w->ext &&
                   g->limit==w->limit && g->tab==w->tab);
            expect(swashm_testgc(s).verified);
            expect(!swashm_call(x, h, &a, 1, &v, 1).status);
            expect(gf.top == 2);
            inst = gf.inst;
        }
        if (gc) {
            swashm_Val n = guval(SWASHM_I32, 7);
            expect(!swashm_call(x, guexport(inst, "mk"),
                                &n, 1, &a, 1).status);
            a = guval(SWASHM_ANYREF, a.as.ref);
            v = guval(SWASHM_I32, 0);
            gf.top = 0;
            expect(!swashm_call(x, guexport(inst, "call"),
                                &a, 1, &v, 1).status);
            expect(gf.top==2 && v.as.i32==7);
        }
    }
}

// The plain host-call form's calls from Wasm have no argument copy
// (fix heap w2). A GC module with no GC op leaves the store GCM_NONE;
// its call_indirect and return_call_indirect to a host function
// (anyref) -> i32 at table index 256 put the index word just above the
// call's slot, where the GC form's copy would start. The host function
// makes the store GCM_GC (gustop on a second exec) and allocates, and
// the collector must not read the index word 256, not an object's, as
// the anyref argument: the heap verifies inside the host function and
// after it, in stress mode, whose per-collection check traps otherwise.
static u8 guplain[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x0a, 0x02, 0x60,
    0x01, 0x6e, 0x01, 0x7f, 0x60, 0x00, 0x01, 0x7f, 0x02, 0x09, 0x01, 0x03,
    0x65, 0x6e, 0x76, 0x01, 0x68, 0x00, 0x00, 0x03, 0x03, 0x02, 0x01, 0x01,
    0x04, 0x05, 0x01, 0x70, 0x00, 0xac, 0x02, 0x07, 0x0c, 0x02, 0x02, 0x67,
    0x6f, 0x00, 0x01, 0x03, 0x74, 0x67, 0x6f, 0x00, 0x02, 0x09, 0x08, 0x01,
    0x00, 0x41, 0x80, 0x02, 0x0b, 0x01, 0x00, 0x0a, 0x17, 0x02, 0x0a, 0x00,
    0xd0, 0x6e, 0x41, 0x80, 0x02, 0x11, 0x00, 0x00, 0x0b, 0x0a, 0x00, 0xd0,
    0x6e, 0x41, 0x80, 0x02, 0x13, 0x00, 0x00, 0x0b,
};

struct GuPlain {
    swashm_Exec *x2;
    swashm_Func *h;
    i64          collected;
    b32          verified;
};
static GuPlain gp;

static i32 guplainhost(swashm_Call *call)
{
    swashm_Store *s   = call->exec->store;
    swashm_Extern imp = {};
    imp.kind    = SWASHM_EXTERN_FUNC;
    imp.as.func = gp.h;
    swashm_Module *m = storeload(gustop, countof(gustop));
    swashm_Result  r = swashm_instantiate(gp.x2, m, &imp, 1);
    expect(r.status==SWASHM_OK && s->gc.mode==GCM_GC);
    i64        c = s->gc.ncollect;
    swashm_Val n = guval(SWASHM_I32, 40000);
    expect(!swashm_call(gp.x2, guexport(r.instance, "garbage"),
                        &n, 1, 0, 0).status);
    gp.collected = s->gc.ncollect - c;
    gp.verified  = swashm_testgc(s).verified;
    call->slots[0] = 7;
    return SWASHM_OK;
}

static void unit_gchostplain()
{
    for (i32 stress = 0; stress < 2; stress++) {
        for (i32 tail = 0; tail < 2; tail++) {
            gureset();
            swashm_Arena  region = gu.region;
            swashm_Store *s      = swashm_newstore(&region, 0);
            swashm_Exec  *x      = swashm_newexec(s, 0);
            swashm_Type   any    = SWASHM_ANYREF;
            swashm_Type   i32t   = SWASHM_I32;
            gp = GuPlain{};
            gp.x2 = swashm_newexec(s, 0);
            gp.h  = swashm_newfunc(
                s, swashm_newfunctype(s, &any, 1, &any, 1), guformhost, 0
            );
            gf = GuForm{};
            swashm_Func  *h   = swashm_newfunc(
                s, swashm_newfunctype(s, &any, 1, &i32t, 1), guplainhost, 0
            );
            swashm_Module *m   = storeload(guplain, countof(guplain));
            swashm_Extern  imp = {};
            imp.kind    = SWASHM_EXTERN_FUNC;
            imp.as.func = h;
            swashm_Result r = swashm_instantiate(x, m, &imp, 1);
            expect(r.status==SWASHM_OK && s->gc.mode==GCM_NONE);

            testhooks.gcstress = stress;
            swashm_Val v = guval(SWASHM_I32, 0);
            r = swashm_call(x, guexport(r.instance, tail ? "tgo" : "go"),
                            0, 0, &v, 1);
            testhooks.gcstress = 0;
            expect(r.status==SWASHM_OK && v.as.i32==7);
            expect(gp.collected>0 && gp.verified);
            expect(swashm_testgc(s).verified);
        }
    }
}

// The hooked cage (swashm_Config.gcalloc, M13)

// A gcalloc hook over a static buffer: the reservation at offset into
// buf, every byte of buf outside the committed tail filled with GU_FILL,
// commits zeroed and checked for 64 KiB steps, refused past limit (when
// set) or entirely (refuse), the release counted. The store's magic
// must read as clear while the hook runs (gchookcall).
enum : u8 { GU_FILL = 0xa5 };
struct GuHook {
    alignas(64) byte buf[(4<<20) + 64];
    swashm_Store *store;
    byte         *block;
    iz            len;
    iz            committed;
    iz            offset;       // the block's offset in buf
    iz            limit;        // refuse commits past it, 0 for none
    i32           refuse;       // refuse the reservation
    i32           reserves;     // reservation calls, refused or not
    i32           commits;      // commits made
    i32           refusals;
    i32           frees;
    i32           badstep;      // a commit off the 64 KiB steps
    i32           livestore;    // calls that saw the store's magic
};
static GuHook guhook;

static void *guhookfn(void *ctx, void *ptr, iz old, iz size, iz max)
{
    GuHook *h = (GuHook *)ctx;
    expect(h == &guhook);
    h->livestore += h->store && isstore(h->store);
    if (!ptr) {
        expect(!old && size>0 && size<=max && !h->block);
        h->reserves++;
        if (h->refuse || max>countof(h->buf)-h->offset) {
            h->refusals++;
            return 0;
        }
        byte *b = h->buf + h->offset;
        xset(h->buf, GU_FILL, countof(h->buf));
        xset(b + (max - size), 0, size);
        h->block     = b;
        h->len       = max;
        h->committed = size;
        h->badstep  += size%0x10000 && size!=max;
        return b;
    }
    expect(ptr==h->block && max==h->len && old==h->committed);
    if (!size) {
        h->frees++;
        h->block = 0;
        return 0;
    }
    expect(size>old && size<=max);
    h->badstep += size%0x10000 && size!=max;
    if (h->limit && size>h->limit) {
        h->refusals++;
        return 0;
    }
    xset(h->block + (max - size), 0, size - old);
    h->committed = size;
    h->commits++;
    return ptr;
}

// Is every byte of the buffer outside the committed tail still GU_FILL?
static b32 guuntouched()
{
    GuHook *h  = &guhook;
    iz      hi = h->block ? h->offset + h->len - h->committed : 0;
    for (iz i = 0; i < hi; i++) {
        if ((u8)h->buf[i] != GU_FILL) {
            return 0;
        }
    }
    for (iz i = h->block ? h->offset + h->len : 0; i < countof(h->buf); i++) {
        if ((u8)h->buf[i] != GU_FILL) {
            return 0;
        }
    }
    return 1;
}

// A fresh hooked store in gu's region with the table, no cage yet.
static swashm_Store *guhooked(u64 gcmax, iz offset = 0)
{
    GuHook *h = &guhook;
    h->store     = 0;
    h->block     = 0;
    h->len       = h->committed = 0;
    h->offset    = offset;
    h->limit     = 0;
    h->refuse    = 0;
    h->reserves  = h->commits = h->refusals = h->frees = 0;
    h->badstep   = h->livestore = 0;
    if (!gu.region.beg) {
        gu.region = storeregion(8<<20);
    }
    swashm_Arena region = gu.region;
    region.end = region.beg + (1<<20);
    swashm_Config c = {};
    c.gcalloc    = guhookfn;
    c.gcallocctx = h;
    c.gcmax      = gcmax;
    gu.s = swashm_newstore(&region, &c);
    if (!gu.s) {
        __builtin_trap();
    }
    h->store = gu.s;
    gutable(gu.s);
    return gu.s;
}

// The list root holds, made by gulistpush: n nodes, values n-1 down to 0.
static b32 gulist(swashm_Store *s, i32 root, u32 n)
{
    u64 w = gcheld(s, root);
    for (u32 i = n; i-- > 0;) {
        if (!w || w>s->gc.view.ext || guget32(s, w, GU_VAL)!=i) {
            return 0;
        }
        w = guget32(s, w, GU_NEXT);
    }
    return !w;
}

// Push a node of value v on root's list through the handlers' bump, the
// head read after it (the bump may collect). 0 on OOM.
static u64 gulistpush(swashm_Exec *x, i32 root, u32 v)
{
    swashm_Store *s = x->store;
    u64 w = gubump(x, gu.node, 0, GU_NODE);
    if (w) {
        gcstore32(x->gc.top - w + GU_NEXT, (u32)gcheld(s, root));
        gcstore32(x->gc.top - w + GU_VAL, v);
        s->gc.roots[root-1] = w;
    }
    return w;
}

// The first cage (gcinithooked): the reservation's size and layout, top
// at the block's end, the region untouched; refusal and the failpoint
// change nothing; swashm_release frees the block, once, and only when
// there is one
static void unit_gchookinit()
{
    GuHook *h = &guhook;

    // gcmaxext: the hooked default is the address space's share
    expect(gcmaxext(0, 0) == GC_MAXEXT);
    expect(gcmaxext(0, 1) == (sizeof(void *)<8 ? (u64)1<<30 : GC_MAXEXT));
    expect(gcmaxext(1<<20, 1)==1<<20 && gcmaxext(1<<20, 0)==1<<20);
    expect(gcmaxext(5, 1) == GC_PAD);

    swashm_Store *s = guhooked(1<<20, 3);      // an unaligned block
    GcHeap       *g = &s->gc;
    byte *beg = s->region.beg;
    byte *end = s->region.end;
    expect(g->max==1<<20 && !g->block && !gccaged(g) && !h->reserves);

    // Refused: nothing changes, and gcnew fails through gcinit
    h->refuse = 1;
    expect(!gcinit(s));
    expect(h->reserves==1 && h->refusals==1 && !g->block && !gccaged(g));
    expect(s->region.beg==beg && s->region.end==end);
    expect(!gcnew(s, gu.node, 0) && h->reserves==2 && !gccaged(g));
    h->refuse = 0;

    // The failpoint: no hook call
    swashm_Test t = {};
    t.failafter = 1;
    swashm_testset(&t);
    expect(!gcinit(s));
    swashm_testset(0);
    expect(h->reserves==2 && !g->block && !gccaged(g) && gcverify(s));

    expect(gcinit(s));
    u64 cap   = gccap(g);
    u64 len   = cap + gcreserve(cap) + 8;
    u64 first = (8 + GC_PAD + gcreserve(GC_PAD) + 0xffff) & ~(u64)0xffff;
    expect(cap==1<<20 && first==2<<16);
    expect(h->reserves==3 && !h->commits && !h->badstep && !h->livestore);
    expect(g->block==h->buf+3 && g->blocklen==len && h->len==(iz)len);
    expect(g->committed==first && h->committed==(iz)first);
    u8 *top = g->view.top;
    expect((uptr)top%8==0 && (byte *)top<=g->block+len);
    expect(g->block+len-(byte *)top < 8);
    expect(g->view.ext==GC_PAD && g->view.limit==GC_PAD);
    expect(g->view.old==GC_PAD && g->claim==GC_PAD);
    expect(g->threshold == GC_MINTHRESH);
    expect(s->region.beg==beg && s->region.end==end);    // region unused
    expect(gcneed(g, g->claim) <= g->committed);
    expect(gcroom(s) == cap);                   // the block's, not region's
    u64 cr = gccommitroom(s);
    expect(cr%8==0 && cr>=GC_PAD && cr<cap);
    expect(gcneed(g, cr)<=g->committed && gcneed(g, cr+8)>g->committed);
    b32 zero = 1;
    for (u64 i = 1; i <= GC_PAD; i++) {
        zero &= !top[-(iz)i];
    }
    expect(zero && guuntouched());
    expect(gcverify(s) && swashm_testgc(s).verified);
    expect(gcinit(s) && h->reserves==3 && g->view.top==top);

    // An object, then the release: the hook once, size 0
    expect(gunode(s, 1, 0) && guuntouched());
    swashm_release(s);
    expect(h->frees==1 && !h->block && !g->block && !h->livestore);

    // Without a cage the release calls nothing
    s = guhooked(1<<20);
    swashm_release(s);
    expect(!h->reserves && !h->frees);

    // A gcmax past the buffer: the hook refuses the reservation
    s = guhooked(8<<20);
    expect(!gcinit(s) && h->reserves==1 && !gccaged(&s->gc));
    swashm_release(s);
    expect(!h->frees);
}

// Growth through gcnew: commits in 64 KiB steps, never past blocklen,
// always covering the claim and its reserve, nothing below the committed
// tail touched; at the cap gcnew fails; a major then keeps the list
static void unit_gchookgrow()
{
    GuHook       *h = &guhook;
    swashm_Store *s = guhooked(2<<20);
    GcHeap       *g = &s->gc;
    byte *end = s->region.end;
    expect(gcinit(s));
    i32 root  = gchold(s, 0);
    u64 last  = g->committed;
    i32 steps = 0;
    u32 n     = 0;
    b32 ok    = 1;
    for (;;) {
        u64 w = gcnew(s, gu.ai64, (u32)gurand(3000));     // garbage
        if (!w) {
            break;
        }
        u64 v = gcnew(s, gu.node, 0);
        if (!v) {
            break;
        }
        guset32(s, v, GU_NEXT, (u32)gcheld(s, root));
        guset32(s, v, GU_VAL, n++);
        g->roots[root-1] = v;
        if (g->committed != last) {
            ok &= g->committed>last;
            ok &= g->committed%0x10000==0 || g->committed==g->blocklen;
            last = g->committed;
            steps++;
        }
        ok &= g->committed<=g->blocklen && h->committed==(iz)g->committed;
        ok &= gcneed(g, g->claim) <= g->committed;
        ok &= gcverifyview(s);
    }
    expect(ok);
    while (gcnew(s, gu.node, 0)) {}             // fill to the cap
    expect(g->view.ext+GU_NODE > gccap(g));
    expect(g->view.ext<=gccap(g) && g->claim<=gccap(g));
    expect(steps>=20 && !h->badstep && h->commits>=steps);
    expect(h->committed == (iz)g->committed);
    last = g->committed;
    expect(g->committed<=g->blocklen && gcneed(g, g->claim)<=g->committed);
    expect(s->region.end == end);
    expect(guuntouched() && gcverify(s));

    // A major: the list survives, compacted; the commit never shrinks
    swashm_TestGc c = swashm_testgc(s);
    expect(c.verified && c.livebytes==(i64)n*(i64)GU_NODE);
    expect(gulist(s, root, n) && g->committed==last);
    expect(s->region.end==end && guuntouched());
    gcdrop(s, root);
    c = swashm_testgc(s);
    expect(c.verified && !c.livebytes && g->view.ext==GC_PAD);
    i32 calls = h->reserves + h->commits + h->refusals;
    expect(gunode(s, 1, 0) && h->reserves+h->commits+h->refusals==calls);
    swashm_release(s);
    expect(h->frees==1 && !h->livestore);
}

// A hook that refuses growth: gcnew fails at the committed room, and
// gclimits retries within it (its affirm), with or without the object
// fitting; failpoints in gcnew and gccommit; and through gcalloc, an
// exec's allocations end in OOM, the heap still sound
static void unit_gchookrefuse()
{
    GuHook       *h = &guhook;
    swashm_Store *s = guhooked(2<<20);
    GcHeap       *g = &s->gc;
    byte *end = s->region.end;
    expect(gcinit(s));
    u64 c0 = g->committed;
    h->limit = h->committed;                    // no growth at all
    i32 n = 0;
    while (gcnew(s, gu.node, 0)) {
        n++;
    }
    u64 cr = gccommitroom(s);
    expect(n>1000 && h->refusals==1 && g->committed==c0);
    expect(((g->view.ext + GU_NODE + 7) & ~(u64)7) > cr);
    expect(g->claim<=cr && gcneed(g, g->claim)<=g->committed);
    expect(gcverifyview(s) && guuntouched());

    // gclimits: the first try needs a commit, refused, then the room
    // (no least claim: size 0 needs none past the room)
    expect(gclimits(s, 0));                     // fits within the room
    expect(h->refusals==2 && g->claim<=cr && g->view.limit>=g->view.ext);
    expect(gcverifyview(s));
    expect(!gclimits(s, 64<<10));               // needs growth: refused
    expect(h->refusals==4);                     //   twice: least claim too
    expect(g->claim<=cr && g->claim>=g->view.ext);
    expect(gcverifyview(s) && g->committed==c0);
    expect(!gclimits(s, GC_MAXEXT) && gcverifyview(s));
    expect(!gclimits(s, GC_MAXEXT+8) && gcverifyview(s));
    expect(s->region.end==end && guuntouched());

    // A major frees the garbage: gclimits fits again within the room
    swashm_TestGc c = swashm_testgc(s);
    expect(c.verified && g->view.ext==GC_PAD && g->committed==c0);
    expect(gclimits(s, 8<<10) && g->view.limit>=GC_PAD+(8<<10));
    expect(gcverifyview(s));

    // Failpoints: gcnew's own (1), then gccommit's (2), neither calling
    // the hook nor changing anything; then the growth itself
    h->limit = 0;
    u32 big = (u32)((gccommitroom(s) - g->view.ext)/8 + 1000);
    u64 ext = g->view.ext;
    u64 cl  = g->claim;
    for (i32 k = 1; k <= 2; k++) {
        swashm_Test t = {};
        t.failafter = k;
        swashm_testset(&t);
        i32 calls = h->commits + h->refusals;
        expect(!gcnew(s, gu.ai64, big));
        swashm_testset(0);
        expect(h->commits+h->refusals==calls && g->committed==c0);
        expect(g->view.ext==ext && g->claim==cl && gcverifyview(s));
    }
    // gccommit's failpoint on gclimits' first try: the least claim's
    // retry commits, once
    i32 commits = h->commits;
    swashm_Test t = {};
    t.failafter = 1;
    swashm_testset(&t);
    expect(gclimits(s, (u64)big*8) && h->commits==commits+1);
    swashm_testset(0);
    expect(g->view.limit>=ext+(u64)big*8 && gcverifyview(s));
    expect(gcnew(s, gu.ai64, big));
    expect(g->committed>c0 && g->committed%0x10000==0);
    expect(gcneed(g, g->claim)<=g->committed && gcverify(s));
    expect(!h->badstep && !h->livestore && guuntouched());
    swashm_release(s);
    expect(h->frees == 1);

    // Through gcalloc: the first cage there, then a live list up to the
    // hook's limit, OOM without a trap, the heap verified
    s = guhooked(2<<20);
    g = &s->gc;
    swashm_ExecConfig xc = {};
    xc.stack  = 64<<10;
    xc.frames = 64;
    swashm_Exec *x = swashm_newexec(s, &xc);
    expect(x != 0);
    if (!x) {
        return;
    }
    gcenter(x);
    h->limit  = 4<<16;
    i32 root  = gchold(s, 0);
    u32 nodes = 0;
    while (gulistpush(x, root, nodes)) {
        nodes++;
    }
    expect(nodes>1000 && h->reserves==1 && h->refusals>0);
    expect(x->gc.ext<=x->gc.limit && gcalloc(x, GU_NODE)==SWASHM_OOM);
    gcleave(x);
    expect(g->committed==(u64)h->committed && g->committed<=4<<16);
    // gclimits' least claim takes the room the hook still grants, past
    // the first commit, up to its cap (at the first 128 KiB, 2041 nodes)
    expect(g->committed==4<<16 && nodes>4000);
    expect(gcneed(g, g->claim) <= g->committed);
    expect(gcverify(s) && gulist(s, root, nodes) && guuntouched());
    c = swashm_testgc(s);
    expect(c.verified && c.livebytes==(i64)nodes*(i64)GU_NODE);
    gcdrop(s, root);
    expect(swashm_testgc(s).verified);
    gcenter(x);
    expect(gulistpush(x, gchold(s, 0), 0));     // room again
    gcleave(x);
    expect(!h->badstep && !h->livestore && guuntouched());
    swashm_release(s);
    expect(h->frees == 1);
}

// Collections in a hooked cage: minors and majors through gcalloc with
// a live list and garbage, explicit minors, the stress modes (which
// verify the heap at their collections); the region never moves and
// the cage never writes below its committed tail
static void unit_gchookcollect()
{
    GuHook *h = &guhook;
    for (i32 mode = 0; mode < 3; mode++) {
        swashm_Store *s = guhooked(2<<20);
        GcHeap       *g = &s->gc;
        byte *beg = s->region.beg;
        byte *end = s->region.end;
        swashm_ExecConfig xc = {};
        xc.stack  = 64<<10;
        xc.frames = 64;
        swashm_Exec *x = swashm_newexec(s, &xc);
        expect(x != 0);
        if (!x) {
            return;
        }
        swashm_Test t = {};
        t.gcstress = mode==1 ? GS_MAJOR : mode==2 ? GS_MINOR : GS_NONE;
        swashm_testset(&t);
        gcenter(x);
        i32 root  = gchold(s, 0);
        beg = s->region.beg;                    // after the exec and root
        u32 n     = 0;
        // Stress modes collect at every bump: mostly live nodes there,
        // so that the live list outgrows the first commit
        i32 total = mode ? 4000 : 60000;
        for (i32 i = 0; i < total; i++) {
            if (mode && i%3) {
                expect(gulistpush(x, root, n));
                n++;
            } else if (i%3) {
                u32 l = (u32)gurand(64);
                expect(gubump(x, gu.ai64, l, gcround(GU_ELEM + 8*(u64)l)));
            } else if (i%5 == 0) {
                expect(gulistpush(x, root, n));
                n++;
            } else {
                expect(gubumpnode(x, 7, 0));    // garbage
            }
            if (i%997 == 0) {
                guminor(x);
            }
        }
        gcleave(x);
        swashm_testset(0);
        expect(g->ncollect>2 && (mode==GS_MAJOR || g->nminor>1));
        if (!mode) {
            expect(g->ncollect > g->nminor);    // majors ran too
        }
        expect(gcverify(s) && gulist(s, root, n));
        expect(s->region.beg==beg && s->region.end==end);
        expect(gcneed(g, g->claim)<=g->committed && guuntouched());
        swashm_TestGc c = swashm_testgcminor(s);
        expect(c.verified && gulist(s, root, n));
        c = swashm_testgc(s);
        expect(c.verified && c.livebytes==(i64)n*(i64)GU_NODE);
        expect(gulist(s, root, n) && s->region.end==end);
        expect(h->commits>0 && g->committed>(u64)(2<<16));     // grew
        expect(!h->badstep && !h->livestore && guuntouched());
        swashm_release(s);
        expect(h->frees == 1);
    }
}

// GR_MUT (bit 16 of GT_INFO) is for swashm_arrayview alone: with it set
// on every record, struct, array and box alike, every reader of the
// word behaves as before (gcrecord, both gcobjects, gcobjectt through a
// collection, gcword, swashm_gckind, gctest, gccast's depth), and
// swashm_arrayview reports it as mut
static void unit_gcmutbit()
{
    swashm_Exec  *x = guexec();
    swashm_Store *s = x->store;
    GcHeap       *g = &s->gc;
    u64 w[6];
    w[0] = gubumpnode(x, 7, 0);
    w[1] = gubump(x, gu.sub, 0, GU_SUB);
    w[2] = gubump(x, gu.aref, 2, gcround(GU_ELEM + 8));
    w[3] = gubump(x, gu.ai64, 3, gcround(GU_ELEM + 24));
    w[4] = gubump(x, gu.ai8, 5, gcround(GU_ELEM + 5));
    gcleave(x);
    w[5] = gcnew(s, GC_BOXREC, 0);
    gcstore32(guat(s, w[2], GU_ELEM), (u32)w[0]);
    gcstore64(guat(s, w[3], GU_ELEM+16), 0x1122334455667788ull);
    u32 recs[]  = {gu.node, gu.sub, gu.aref, gu.ai64, gu.ai8, GC_BOXREC};
    u32 kinds[] = {GR_STRUCT, GR_STRUCT, GR_ARRAY, GR_ARRAY, GR_ARRAY,
                   GR_BOX};
    i32 gck[]   = {SWASHM_GC_STRUCT, SWASHM_GC_STRUCT, SWASHM_GC_ARRAY,
                   SWASHM_GC_ARRAY, SWASHM_GC_ARRAY, SWASHM_GC_HOST};
    i32 roots[6];
    for (i32 i = 0; i < 6; i++) {
        expect(w[i]);
        roots[i] = gchold(s, w[i]);
    }
    u32 info[6];
    for (i32 i = 0; i < 6; i++) {
        info[i] = g->view.tab[recs[i]+GT_INFO];
        expect(!(info[i] & GR_MUT));
    }
    swashm_Instance inst{};
    u32 gcrecs[] = {gu.node};
    inst.gcrecs = gcrecs;

    for (u32 bit = 0; bit <= GR_MUT; bit += GR_MUT) {
        for (i32 i = 0; i < 6; i++) {
            g->view.tab[recs[i]+GT_INFO] = info[i] | bit;
        }
        for (i32 i = 0; i < 6; i++) {
            w[i] = gcheld(s, roots[i]);
            GcRec r;
            expect(gcrecord(g, recs[i], &r) && r.kind==kinds[i]);
            expect(r.depth == (recs[i]==gu.sub ? 1u : 0u));
            GcObj o;
            expect(gcobject(g, w[i], &o) && o.rec.r==recs[i]);
            GcObj ot;
            gcobjectt(g, w[i], &ot);            // hardens against gcobject
            expect(ot.b == o.b);
            expect(gcobject(s, w[i]) == recs[i]);   // api.cpp's
            expect(swashm_gckind(s, w[i]) == gck[i]);
        }
        expect(gcword(s, HT_STRUCT, w[1]) && !gcword(s, HT_STRUCT, w[3]));
        expect(gcword(s, HT_ARRAY, w[4]) && !gcword(s, HT_ARRAY, w[0]));
        expect(!gcword(s, HT_EQ, w[5]) && gcword(s, HT_EQ, w[2]));
        gcenter(x);
        expect(gctest(x, w[0], CK_STRUCT)==1 && gctest(x, w[2], CK_ARRAY)==1);
        expect(gctest(x, w[3], CK_STRUCT)==0 && gctest(x, w[1], CK_ARRAY)==0);
        expect(gctest(x, w[5], CK_EQ) == 0);
        expect(gccast(&inst, x, w[1], 0) == 1);     // sub <: node, depth 0
        expect(gccast(&inst, x, w[0], 0) == 1);
        expect(gccast(&inst, x, w[3], 0) == 0);
        gcleave(x);
        swashm_ArrayView v = swashm_arrayview(s, w[3]);
        expect(v.data==guat(s, w[3], GU_ELEM) && v.len==3 && v.size==8);
        expect(v.mut == !!bit);
        u64 e2 = 0;
        xcpy(&e2, (byte *)v.data + 16, 8);
        expect(e2 == 0x1122334455667788ull);
        v = swashm_arrayview(s, w[4]);
        expect(v.data && v.len==5 && v.size==1 && v.mut==!!bit);
        expect(!swashm_arrayview(s, w[2]).data);    // references
        expect(!swashm_arrayview(s, w[0]).data);    // a struct
        expect(!swashm_arrayview(s, w[5]).data);    // a box
        swashm_TestGc c = swashm_testgc(s);         // gcobjectt, gcrecord
        expect(c.verified && gcverify(s));
        expect(guvalat(x, gcheld(s, roots[2]), GU_ELEM) == 7);
        u64 n = gcnew(s, gu.ai8, 3);                // and gcnew's read
        expect(n && swashm_arrayview(s, n).len==3);
    }
    for (i32 i = 0; i < 6; i++) {
        g->view.tab[recs[i]+GT_INFO] = info[i];
        gcdrop(s, roots[i]);
    }
    expect(swashm_testgc(s).verified);
}

// array.new's and array.fill's elements, n of each size at both
// alignments an array may have: each is the value gcput stores for one,
// the bits above a packed element ignored, and nothing else is written.
static void unit_gcsplat()
{
    enum { GUARD = 16, MAXN = 40, LEN = 2*GUARD + 16*MAXN + 8 };
    u64 v[2] = {0x8182838485868788u, 0x9192939495969798u};
    alignas(16) static u8 got[LEN];
    alignas(16) static u8 want[LEN];
    for (i32 lg = 0; lg <= 4; lg++) {
        for (i32 n = 0; n <= MAXN; n++) {
            for (i32 off = GUARD; off <= GUARD+4; off += 4) {   // GC_GRAIN
                xset(got, 0xee, LEN);
                xset(want, 0xee, LEN);
                gcsplat(got+off, (u64)n, lg, v);
                for (i32 i = 0; i < n; i++) {
                    gcput(want + off + (i<<lg), gclgkinds[lg], v);
                }
                expect(!__builtin_memcmp(got, want, LEN));
            }
        }
    }
}

static void unit_gc()
{
    // The cage's constants (§11.8)
    expect(sizeof(GcArrayHeader) == GC_ARRAYHEADER && sizeof(GcHeader) == 4);
    expect(GC_MAXSTRUCT<=GC_PAD && GC_PAD%8==0);
    expect(GC_MAXEXT%8==0 && GC_MAXEXT<=0xffffffffu);
    expect(countof(gksizes) == GK_EXN+1);
    expect(gksizes[GK_ANY]==4 && gksizes[GK_EXTERN]==8);
    expect(gcreserve(0) == 0);
    expect(gcreserve(64*GC_GRAIN) == 20 + 4*GC_STACK);
    expect(GC_TABSLACK == (i32)GT_DISPLAY+SWASHM_MAXSUBDEPTH+1);
    expect(SWASHM_MAXSUBDEPTH < GC_CASTFINAL);
    expect(GC_BOXREC>=(i32)GT_DISPLAY+1);
    expect(GC_FIRSTREC>=GC_BOXREC+(i32)GT_DISPLAY+2);

    // The GC ops follow every other op, their acc variants last
    expect((i32)IR_GCFIRST == (i32)IR_STRUCTNEW);
    expect((i32)IR_STRUCTSET32_AD == IR_COUNT-1);
    expect((i32)IR_COUNT-(i32)IR_GCFIRST == 70);   // M12: + 2
    expect(irinfo[IR_BRONCAST].format == FMT_BRCAST);
    expect(irinfo[IR_REFCASTT].format == FMT_CAST);
    expect(accops.var[IR_STRUCTGET32][1] == IR_STRUCTGET32_AA);
    expect(accops.base[IR_ARRAYGET64_AB] == IR_ARRAYGET64);
    expect(wasmoprow(0xfb, 0x1e) == WOP_I31GETU);
    expect(wasmoprow(0, 0xd3) == WOP_REFEQ);

    // i31 words (swashm.h)
    expect(swashm_i31(-1) == 0xffffffffu);
    expect(swashm_i31value(swashm_i31(-5), 1) == -5);
    expect(swashm_i31value(swashm_i31(-1), 0) == 0x7fffffff);

    unit_gcclaim();
    unit_gccompact();
    unit_gcoverflow();
    unit_gcrandom();
    unit_gchostile();
    unit_gcloops();
    unit_gcstress();
    unit_gcstressyoung();
    unit_gcstressmajor();
    unit_gcminor();
    unit_gcxlog();
    unit_gcremembered();
    unit_gcsteps();
    unit_gcwork();
    unit_gcwalked();
    unit_gctriggers();
    unit_gcgen();
    unit_gchostileminor();
    unit_gcword();
    unit_gcframes();
    unit_gcparams();
    unit_gchostview();
    unit_gcexn();
    unit_gcspill();
    unit_gcwasmroots();
    unit_gccastframe();
    unit_gcstop();
    unit_gchostform();
    unit_gchostplain();
    unit_gchookinit();
    unit_gchookgrow();
    unit_gchookrefuse();
    unit_gchookcollect();
    unit_gcmutbit();
    unit_gcsplat();
}
