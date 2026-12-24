// smith_exn.cpp: smith's exception handling (M10, §11.7)
//
// Included by smith.cpp after smith_refs.cpp. With SMITH_EXCEPTIONS in
// Module.features (the lead byte's bit 6: smith.cpp's genmodule), a
// module may declare tags and use throw, throw_ref and try_table with
// every clause kind, exnref values in locals, params, results, globals
// and tables, and imported and exported tags; without it nothing here
// runs or chooses, so every older module stays byte for byte what it
// was. The entry points:
//   gentags      after genrectypes in genmodule: 1 to MAXTAGS tags of
//                no more than 3 params, the first ones maybe imported
//                from "host": "tag" is the harness's tag, of type
//                [i32], and "tag0" and "tag1" one tag per name (an
//                import of a name again takes its first type), whose
//                params are no concrete references (hostvaltype)
//   genexnhosts  after the peers: the host functions on exceptions
//                (smith.cpp's exnhostspecs: throw, rethrow, newexn)
//   puttags      the tag section (id 13), between the memory and global
//                sections; puttagimports and puttagexports, the tags'
//                imports (kind 4) and exports ("tag0"..)
//   genexn       a statement (smith_core.cpp's genstmt offers it under
//                the bit only): a handler, throw, throw_ref, or a value
//                from a caught exception dropped
//   genexnexpr   an expression of any type t (genexpr's X_EXN, under the
//                bit only): block (result t) around a try_table whose
//                clause lands a t there, catch of a tag of params [t],
//                or for exnref catch_all_ref or catch_ref of a tag of no
//                params; the body ends in a throw, of the clause's tag
//                more often than not
// A handler is the usual shape, with any clause kind landing on $h and
// further clauses, in any order, on enclosing labels whose types match:
//     block $o
//       block $h (result payload)
//         try_table bt (clauses...)  params  body  [throw]  end
//         br $o                    ; or $h's results from expressions
//       end
//       the payload: throw_ref, local.set or global.set of its exnref,
//       statements, the rest dropped
//     end
// No clause lands on a loop: a landing would skip the loop's counter.
// smith.cpp's other parts: T_EXNREF in valtype and isref, exnref tables
// (externref ones, half the time) and their segments of nulls, ref.is_null
// of an exnref, the tag imports and exports, and the twin: try_table is
// free, throw and throw_ref end a region (a landing starts one after its
// label's end, as for a branch), and before each throw and throw_ref
// the twin adds 1 to its "throws" global, exported, for modules with
// tags. A throw's charge (§11.7) beyond the landing's region is the
// twin's to tolerate: equal fuel with no throw, at least the count with
// one (fuzz_run, fuzz_eh).
// The harness's side (smith.cpp's SWASHM_H part): the tags and exception
// hosts at setup, Result.exn's tag and arguments in Outcome, exnref
// values by nullness alone, hostreenter passing a nested call's
// exception on, and unpool for the sliced runs.
// Owner: M10 tests.
//
// This is free and unencumbered software released into the public domain.

enum { CL_CATCH, CL_CATCHREF, CL_CATCHALL, CL_CATCHALLREF, NCLAUSEKINDS };

enum { MAXCLAUSES = 4 };

struct Clause {
    i32 kind;                       // CL_*
    i32 tag;
    i32 depth;                      // label, from outside the try_table
};


// Tags

static Type *tagtype(Module *m, i32 x)
{
    return m->types + m->tags[x].type;
}

// A valtype for an imported tag's params, which the harness builds with
// swashm_newfunctype: that cannot name a module's own types, so a
// concrete (ref null? $t) becomes funcref or (ref func), consuming the
// same input as valtype.
static u8 hostvaltype(Module *m, Src *s)
{
    u8 t = valtype(m, s);
    if (isconcrete(t)) {
        t = nonnull(t) ? (u8)T_FUNCNN : (u8)T_FUNCREF;
    }
    return t;
}

static void gentags(Module *m, Src *s)
{
    i32 n   = 1 + choose(s, MAXTAGS);
    i32 imp = m->cfg.diff ? 0 : choose(s, n+1);
    for (i32 i = 0; i < n; i++) {
        Tag tg = {};
        tg.import = -1;
        if (i < imp) {
            tg.import = chance(s, 40) ? 0 : 1 + choose(s, 2);
        }
        i32 same = -1;
        for (i32 j = 0; j<m->ntags && tg.import>=0; j++) {
            same = m->tags[j].import==tg.import ? j : same;
        }
        if (same >= 0) {
            tg.type = m->tags[same].type;   // one tag per name
        } else {
            Type t = {};
            if (tg.import == 0) {
                t.np   = 1;
                t.p[0] = T_I32;
            } else {
                t.np = choose(s, 4);
                for (i32 k = 0; k < t.np; k++) {
                    t.p[k] = hostvaltype(m, s);
                }
            }
            tg.type = addtype(m, t);
            if (tg.type < 0) {
                break;              // the type table is full
            }
        }
        m->tags[m->ntags++] = tg;
        m->ntagimp += tg.import >= 0;
    }
}

static void genexnhosts(Module *m, Src *s)
{
    for (i32 i = 0; i < NXHOSTS; i++) {
        if (chance(s, 40)) {
            addimport(m, XHBASE + i);
        }
    }
}

static void puttags(Module *m, Buf *out)
{
    i32 n = m->ntags - m->ntagimp;
    if (n <= 0) {
        return;
    }
    u8  tmp[64];
    Buf sec = {tmp, 0, countof(tmp)};
    putuleb(&sec, (u64)n);
    for (i32 i = m->ntagimp; i < m->ntags; i++) {
        putbyte(&sec, 0);           // attribute: exception
        putuleb(&sec, (u64)typeindex(m->tags[i].type));
    }
    putsection(out, 13, &sec);
}

static void puttagimports(Buf *sec, Module *m)
{
    for (i32 i = 0; i < m->ntagimp; i++) {
        Tag *tg = m->tags + i;
        putname(sec, "host", -1);
        putname(sec, "tag", tg->import - 1);    // "tag", "tag0", "tag1"
        putbyte(sec, 4);
        putbyte(sec, 0);
        putuleb(sec, (u64)typeindex(tg->type));
    }
}

static void puttagexports(Buf *sec, Module *m)
{
    for (i32 i = 0; i < m->ntags; i++) {
        putname(sec, "tag", i);
        putbyte(sec, 4);
        putuleb(sec, (u64)i);
    }
}

static void putblocktype(Buf *, i64);     // smith.cpp

// try_table: its block type, then its clauses from the labels pool
static void puttrytable(Buf *b, Func *f, Ins *in)
{
    putbyte(b, 0x1f);
    putblocktype(b, in->k);
    putuleb(b, (u64)in->a);
    for (i32 i = 0; i < in->a; i++) {
        i32 *c = f->labels + in->b + 3*i;
        putbyte(b, c[0]);
        if (c[0]==CL_CATCH || c[0]==CL_CATCHREF) {
            putuleb(b, (u32)c[1]);
        }
        putuleb(b, (u32)c[2]);
    }
}


// Bodies

// The values a clause lands with, as a block type's results; false
// when they don't fit one.
static b32 payload(Module *m, Clause *c, Type *out)
{
    Type  r  = {};
    Type *tt = tagtype(m, c->tag);
    switch (c->kind) {
    case CL_CATCH: case CL_CATCHREF:
        if (tt->np + (c->kind==CL_CATCHREF) > MAXRESULTS) {
            return 0;
        }
        r.nr = tt->np;
        __builtin_memcpy(r.r, tt->p, (uz)tt->np);
        break;
    }
    if (c->kind==CL_CATCHREF || c->kind==CL_CATCHALLREF) {
        r.r[r.nr++] = T_EXNREF;
    }
    *out = r;
    return 1;
}

// Whether the block type needs a type index, and got one.
static b32 blocktypeok(Module *m, Type *bt)
{
    b32 index = bt->np || bt->nr>1 || (bt->nr==1 && needsindex(bt->r[0]));
    return !index || addtype(m, *bt)>=0;
}

// Whether the clause may land on the label at depth, counted from
// outside the try_table about to open.
static b32 fits(Gen *g, Clause *c)
{
    Frame *fr = g->ctl + g->nctl-1-c->depth;
    Type   p  = {};
    if (fr->kind==K_LOOP || !payload(g->m, c, &p)) {
        return 0;
    }
    Types ts = labeltypes(fr);
    return sameseq(ts.t, ts.n, p.r, p.nr);
}

// Open a try_table of block type bt, its params on the stack, with the
// clauses: a block, its op patched, the clauses in the labels pool.
static void opentry(Gen *g, Type bt, Clause *cl, i32 n)
{
    Func *f  = g->f;
    i32   at = f->nlabels;
    if (f->nlabels+3*n > MAXLABELS) {
        n = 0;                      // a plain try_table then
    }
    for (i32 i = 0; i < n; i++) {
        f->labels[f->nlabels++] = cl[i].kind;
        f->labels[f->nlabels++] = cl[i].tag;
        f->labels[f->nlabels++] = cl[i].depth;
        g->ctl[g->nctl-1-cl[i].depth].targeted = 1;
    }
    openframe(g, K_BLOCK, bt, 0);
    Ins *in = f->code + f->len-1;   // the block
    affirm(in->op == 0x02);
    in->op = 0x1f;
    in->a  = n;
    in->b  = at;
}

// throw of tag x, its arguments from expressions
static void genthrowof(Gen *g, i32 x, i32 d)
{
    Type *tt = tagtype(g->m, x);
    genargs(g, tt, d);
    emit(g, 0x08, x);
    popargs(g, tt);
    terminate(g);
}

// The try_table's body: statements, then maybe a throw, of tag x three
// times in four.
static void gentrybody(Gen *g, i32 x, i32 max, i32 d)
{
    Frame *fr = top(g);
    i32    n  = choose(g->s, max+1);
    for (i32 i = 0; i<n && !fr->dead && g->left>0; i++) {
        genstmt(g, d);
    }
    if (!fr->dead && chance(g->s, 75)) {
        x = chance(g->s, 75) ? x : choose(g->s, g->m->ntags);
        genthrowof(g, x, d);
    }
    if (!fr->dead) {
        fixup(g);
    }
}

static void genexnexpr(Gen *g, u8 t, i32 d)
{
    Module *m = g->m;
    Clause  cand[2*MAXTAGS + 1];
    i32     n = 0;
    for (i32 x = 0; x < m->ntags; x++) {
        Type *tt = tagtype(m, x);
        if (tt->np==1 && tt->p[0]==t) {
            cand[n++] = Clause{CL_CATCH, x, 0};
        } else if (!tt->np && t==T_EXNREF) {
            cand[n++] = Clause{CL_CATCHREF, x, 0};
        }
    }
    if (t == T_EXNREF) {
        cand[n++] = Clause{CL_CATCHALLREF, 0, 0};
    }
    Type bt = {};
    bt.nr   = 1;
    bt.r[0] = t;
    if (!n || !blocktypeok(m, &bt)) {
        genleaf(g, t);
        return;
    }

    openframe(g, K_BLOCK, bt, 0);
    Clause cl[2];
    i32    ncl = 1 + chance(g->s, 25);
    for (i32 i = 0; i < ncl; i++) {
        cl[i] = cand[choose(g->s, n)];
    }
    opentry(g, Type{}, cl, ncl);
    gentrybody(g, cl[0].tag, d>2 ? 4 : 2, d-1);
    closeframe(g);
    fixup(g);                       // reached through the try's label
    closeframe(g);
}

// A handler (see the header)
static void genhandler(Gen *g, i32 d)
{
    Module *m = g->m;
    Src    *s = g->s;
    Clause  c = {};
    c.kind = choose(s, NCLAUSEKINDS);
    c.tag  = choose(s, m->ntags);
    Type h = {};
    if (!payload(m, &c, &h) || !blocktypeok(m, &h)) {
        c.kind = CL_CATCHALL;
        h      = Type{};
    }

    openframe(g, K_BLOCK, Type{}, 0);   // $o
    openframe(g, K_BLOCK, h, 0);        // $h
    Type bt = genbt(g);
    for (i32 i = 0; i < bt.np; i++) {
        genexpr(g, bt.p[i], d-1);
    }
    Clause cl[MAXCLAUSES];
    i32    n = chance(s, 8) ? 0 : 1;
    cl[0] = c;
    for (i32 i = choose(s, MAXCLAUSES); i > 0; i--) {
        Clause e = {};
        e.kind  = choose(s, NCLAUSEKINDS);
        e.tag   = choose(s, m->ntags);
        e.depth = choose(s, g->nctl);
        if (n && fits(g, &e)) {
            i32 at = choose(s, n+1);    // first match wins: any order
            for (i32 k = n; k > at; k--) {
                cl[k] = cl[k-1];
            }
            cl[at] = e;
            n++;
        }
    }
    opentry(g, bt, cl, n);
    gentrybody(g, c.tag, d>2 ? 6 : 3, d-1);
    closeframe(g);                      // the try_table

    if (chance(s, 70)) {
        emit(g, 0x0c, 1);               // br $o: nothing was caught
        g->ctl[g->nctl-2].targeted = 1;
        terminate(g);
    } else {
        fixup(g);
    }
    closeframe(g);                      // $h

    if (h.nr && h.r[h.nr-1]==T_EXNREF) {
        i32 l  = picklocal(g, T_EXNREF);
        i32 gl = pickglobal(g, T_EXNREF, 1);
        switch (choose(s, 4)) {
        case 0:
            emit(g, 0x0a);              // rethrow
            pop(g, T_EXNREF);
            terminate(g);
            break;
        case 1:
            if (l >= 0) {
                emit(g, 0x21, l);
                pop(g, T_EXNREF);
            }
            break;
        case 2:
            if (gl >= 0) {
                emit(g, 0x24, gl);
                pop(g, T_EXNREF);
            }
            break;
        }
    }
    genbody(g, d-1, 3);                 // the payload, or the rest dropped
    closeframe(g);                      // $o
}

static void genexn(Gen *g, i32 d)
{
    Module *m = g->m;
    i32     k = choose(g->s, 10);
    if (k<6 && (g->nctl>=MAXDEPTH-3 || d<=0)) {
        k = 6;
    } else if (k==9 && g->nctl>=MAXDEPTH-2) {
        k = 6;
    }
    switch (k) {
    default:
        genhandler(g, d);
        break;
    case 6: case 7:
        genthrowof(g, choose(g->s, m->ntags), d);
        break;
    case 8:
        genexpr(g, T_EXNREF, d-1);
        emit(g, 0x0a);
        pop(g, T_EXNREF);
        terminate(g);
        break;
    case 9: {
        u8 t = valtype(m, g->s);
        genexnexpr(g, t, d);
        emit(g, 0x1a);
        pop(g, t);
    } break;
    }
}


// With config.recurse (fuzz_stack), a prologue that throws from depth
// (smith_tail.cpp's altprologue, PRO_THROW), so that a throw unwinds a
// deep stack, a unit for every frame passed and clause examined
// (§11.7), under fuzz_stack's slicing:
//     if (entries >= K) throw x (zeros)
//     block $l (result x' params)
//       try_table (catch x' $l)      ; when there is another tag x'
//         call f (zeros)  drop...
//       end
//       unreachable
//     end
//     unreachable                    ; a landing: another prologue's x'
// K is 1 to 2^14 entries, so the throw comes before the stack runs out
// or after. Each frame's clause examines x and passes it on, so x ends
// the export's call uncaught, after K frames; recursion before K stays
// unconditional, as for the other prologues.
static void exnprologue(Gen *g, i32 index)
{
    static i32 depths[] = {1, 2, 8, 64, 512, 4096, 1<<14};
    Module *m = g->m;
    Src    *s = g->s;
    i32     x = choose(s, m->ntags);
    i32     k = depths[choose(s, countof(depths))];
    Type   *xt = tagtype(m, x);
    emit(g, 0x23, m->special);
    emit(g, 0x41, 0, 0, k);
    emit(g, 0x4f);                  // i32.ge_u
    push(g, T_I32);
    openframe(g, K_IF, Type{}, 0);
    for (i32 i = 0; i < xt->np; i++) {
        genzero(g, xt->p[i]);
    }
    emit(g, 0x08, x);
    popargs(g, xt);
    terminate(g);
    closeframe(g);

    i32    callee = choose(s, m->nfuncs);
    Type  *ft     = functype(m, m->nhosts + callee);
    Clause c      = {CL_CATCH, (x + 1 + choose(s, m->ntags)) % m->ntags, 0};
    Type   bt     = {};
    b32    clause = c.tag!=x && payload(m, &c, &bt) && blocktypeok(m, &bt);
    if (clause) {
        openframe(g, K_BLOCK, bt, 0);
        opentry(g, Type{}, &c, 1);
    }
    for (i32 i = 0; i < ft->np; i++) {
        genzero(g, ft->p[i]);
    }
    emit(g, 0x10, m->nhosts + callee);
    popargs(g, ft);
    for (i32 i = 0; i < ft->nr; i++) {
        emit(g, 0x1a);
    }
    if (clause) {
        closeframe(g);              // the try_table
        emit(g, 0x00);
        terminate(g);
        closeframe(g);              // $l: a landing
        emit(g, 0x00);
        terminate(g);
    }
    m->pcallee[index] = callee;
    m->ptail[index]   = 0;
    m->pkind[index]   = PRO_THROW;
}

// The census (smith.cpp's -v): instructions in code that may run
// (Func.live), each clause kind, and modules with each kind of exnref
// home, tag import and exception host. With config.recurse only the
// module items count (exncensusmodule): no body runs.
enum {
    XC_THROW, XC_THROWREF, XC_TRYTABLE, XC_CATCH, XC_CATCHREF, XC_CATCHALL,
    XC_CATCHALLREF, XC_ISNULL, XC_MODULE, XC_LOCALS = XC_MODULE, XC_GLOBALS,
    XC_TABLES, XC_PARAMS, XC_TAGDEF, XC_HOSTTAG, XC_NAMEDTAG, XC_XHTHROW,
    XC_XHRETHROW, XC_XHNEWEXN, NEXNCENSUS,
};

[[maybe_unused]]
static char const *exncensusname(i32 i)
{
    static char const *names[NEXNCENSUS] = {
        "throw", "throw_ref", "try_table", "catch clauses",
        "catch_ref clauses", "catch_all clauses", "catch_all_ref clauses",
        "ref.is_null of exnref", "modules with exnref locals",
        "modules with exnref globals", "modules with exnref tables",
        "modules with exnref params", "modules with defined tags",
        "modules importing the host's tag", "modules importing tag<k>",
        "modules importing host throw", "modules importing host rethrow",
        "modules importing host newexn",
    };
    return names[i];
}

[[maybe_unused]]
static b32 exncensusmodule(i32 i)
{
    return i>=XC_MODULE && i!=XC_LOCALS;
}

[[maybe_unused]]
static void exncensus(Module *m, i64 *c)
{
    b32 has[NEXNCENSUS] = {};
    for (i32 f = 0; f < m->nfuncs; f++) {
        Func *fn = m->funcs + f;
        for (i32 k = 0; k < fn->live; k++) {
            Ins *in = fn->code + k;
            c[XC_THROW]    += in->op == 0x08;
            c[XC_THROWREF] += in->op == 0x0a;
            c[XC_ISNULL]   += in->op==0xd1 && in->a==T_EXNREF;
            if (in->op == 0x1f) {
                c[XC_TRYTABLE]++;
                for (i32 j = 0; j < in->a; j++) {
                    c[XC_CATCH + fn->labels[in->b + 3*j]]++;
                }
            }
        }
        for (i32 k = 0; k < fn->nuser; k++) {
            has[XC_LOCALS] |= fn->locals[k] == T_EXNREF;
        }
    }
    for (i32 i = 0; i < m->nusergl; i++) {
        has[XC_GLOBALS] |= m->globals[i].type == T_EXNREF;
    }
    for (i32 i = 0; i < m->ntables; i++) {
        has[XC_TABLES] |= m->tables[i].type == T_EXNREF;
    }
    for (i32 i = 0; i < m->nfuncs; i++) {
        Type *t = m->types + m->funcs[i].type;
        for (i32 k = 0; k < t->np; k++) {
            has[XC_PARAMS] |= t->p[k] == T_EXNREF;
        }
    }
    for (i32 i = 0; i < m->ntags; i++) {
        i32 imp = m->tags[i].import;
        has[imp<0 ? XC_TAGDEF : imp ? XC_NAMEDTAG : XC_HOSTTAG] = 1;
    }
    for (i32 i = 0; i < m->nhosts; i++) {
        i32 h = m->hosts[i] - XHBASE;
        if (h>=0 && h<NXHOSTS) {
            has[XC_XHTHROW + h] = 1;
        }
    }
    for (i32 i = XC_MODULE; i < NEXNCENSUS; i++) {
        c[i] += has[i];
    }
}

// Which of throw, throw_ref and try_table appear in code that may run
// (Func.live), a bit each (corpusdigest's exnopnames).
static u32 liveexnops(Module *m)
{
    u32 r = 0;
    for (i32 f = 0; f < m->nfuncs; f++) {
        Func *fn = m->funcs + f;
        for (i32 k = 0; k < fn->live; k++) {
            i32 op = fn->code[k].op;
            r |= (u32)(op==0x08) | (u32)(op==0x0a)<<1 | (u32)(op==0x1f)<<2;
        }
    }
    return r;
}
