// unit_reader.inc: unit tests for reader.cpp: LEB128 corner cases, error
// order and messages, UTF-8 (§9.3); and module.cpp and the loading half
// of api.cpp: sections, constant expressions, segments, the verdict
// order, custom and name sections, introspection, OOM injection and the
// perm bound on its worst shapes; from M9, module.cpp under FUNCREFS
//
// Included by unit.cpp, which provides expect and has included the whole
// unity build. Modules here have no function bodies, so the verdicts
// don't depend on the validator, except in unit_bodies, which is about
// the bodies that are decoded but not validated. Owner: M1 reader;
// M9 types adds FUNCREFS.
//
// This is free and unencumbered software released into the public domain.

// A reader over a byte string literal, with its own Err.
struct UnitIn {
    u8     bytes[64];
    Err    err;
    Reader r;
};

static Reader *unitin(UnitIn *u, char const *s, iz len)
{
    *u = {};
    xcpy(u->bytes, (void *)s, len);
    u->r = Reader{u->bytes, u->bytes+len, u->bytes, &u->err};
    return &u->r;
}
#define UNITIN(u, s)  unitin(u, s, countof(s)-1)

static b32 uniterr(UnitIn *u, i32 status, iz offset, char const *msg)
{
    return u->err.status==status && u->err.offset==offset &&
           streq(u->err.message, cstr(msg)) && u->r.beg==u->r.end;
}

static void unit_leb()
{
    UnitIn u;
    char const *large = "integer too large";
    char const *rlong = "integer representation too long";
    char const *eof   = "unexpected end of section or function";

    // u32
    expect(readu32(UNITIN(&u, "\x00"))==0 && !u.err.status);
    expect(readu32(UNITIN(&u, "\x7f"))==127 && u.r.beg==u.r.end);
    expect(readu32(UNITIN(&u, "\x80\x01"))==128);
    expect(readu32(UNITIN(&u, "\x80\x00"))==0 && !u.err.status);  // padded
    expect(readu32(UNITIN(&u, "\xff\xff\xff\xff\x0f")) == 0xffffffff);
    expect(readu32(UNITIN(&u, "\x80\x80\x80\x80\x00\x55"))==0);
    expect(!u.err.status && u.r.beg==u.bytes+5);
    readu32(UNITIN(&u, "\xff\xff\xff\xff\x1f"));
    expect(uniterr(&u, SWASHM_MALFORMED, 4, large));
    readu32(UNITIN(&u, "\x80\x80\x80\x80\x80\x00"));
    expect(uniterr(&u, SWASHM_MALFORMED, 5, rlong));
    readu32(UNITIN(&u, "\x80\x80\x80\x80\x90\x00"));  // "large" goes first
    expect(uniterr(&u, SWASHM_MALFORMED, 4, large));
    readu32(UNITIN(&u, "\x80\x80"));
    expect(uniterr(&u, SWASHM_MALFORMED, 2, eof));
    readu32(UNITIN(&u, ""));
    expect(uniterr(&u, SWASHM_MALFORMED, 0, eof));

    // s32: the fifth byte's unused bits copy the sign bit
    expect(reads32(UNITIN(&u, "\x7f")) == -1);
    expect(reads32(UNITIN(&u, "\x40")) == -64);
    expect(reads32(UNITIN(&u, "\x3f")) == 63);
    expect(reads32(UNITIN(&u, "\x80\x80\x80\x80\x78")) == (i32)0x80000000);
    expect(reads32(UNITIN(&u, "\xff\xff\xff\xff\x07")) == 0x7fffffff);
    expect(reads32(UNITIN(&u, "\xff\xff\xff\xff\x7f"))==-1 && !u.err.status);
    reads32(UNITIN(&u, "\xff\xff\xff\xff\x77"));
    expect(uniterr(&u, SWASHM_MALFORMED, 4, large));
    reads32(UNITIN(&u, "\x80\x80\x80\x80\x08"));
    expect(uniterr(&u, SWASHM_MALFORMED, 4, large));
    reads32(UNITIN(&u, "\xff\xff\xff\xff\xff\x7f"));
    expect(uniterr(&u, SWASHM_MALFORMED, 5, rlong));

    // s33: block types, an index up to 2^32 - 1
    expect(reads33(UNITIN(&u, "\x40")) == -64);
    expect(reads33(UNITIN(&u, "\xff\xff\xff\xff\x0f")) == 0xffffffff);
    expect(reads33(UNITIN(&u, "\x80\x80\x80\x80\x70")) == -(1ll<<32));
    reads33(UNITIN(&u, "\x80\x80\x80\x80\x20"));
    expect(uniterr(&u, SWASHM_MALFORMED, 4, large));

    // 64 bits
    expect(readu64(UNITIN(&u, "\xff\xff\xff\xff\xff\xff\xff\xff\xff\x01"))
           == ~0ull);
    readu64(UNITIN(&u, "\xff\xff\xff\xff\xff\xff\xff\xff\xff\x02"));
    expect(uniterr(&u, SWASHM_MALFORMED, 9, large));
    expect(reads64(UNITIN(&u, "\x80\x80\x80\x80\x80\x80\x80\x80\x80\x7f"))
           == (i64)(1ull<<63));
    expect(reads64(UNITIN(&u, "\xff\xff\xff\xff\xff\xff\xff\xff\xff\x00"))
           == 0x7fffffffffffffff);
    reads64(UNITIN(&u, "\xff\xff\xff\xff\xff\xff\xff\xff\xff\x01"));
    expect(uniterr(&u, SWASHM_MALFORMED, 9, large));
    reads64(UNITIN(&u, "\x80\x80\x80\x80\x80\x80\x80\x80\x80\x80\x00"));
    expect(uniterr(&u, SWASHM_MALFORMED, 10, rlong));

    // Every reader after an error: zeros, the reader ended
    Reader *r = UNITIN(&u, "\x01\x02\x03\x04");
    readbytes(r, 5);
    expect(uniterr(&u, SWASHM_MALFORMED, 4, eof));
    r->beg = u.bytes;
    expect(!readbyte(r) && r->beg==r->end);
    r->beg = u.bytes;
    expect(!readbytes(r, 1) && r->beg==r->end);
    r->beg = u.bytes;
    expect(!readname(r).len && r->beg==r->end);
}

static void unit_bytes()
{
    UnitIn u;
    Reader *r = UNITIN(&u, "\x01\x02\x03\x04\x05");
    expect(readbyte(r) == 1);
    u8 *p = readbytes(r, 2);
    expect(p==u.bytes+1 && r->beg==u.bytes+3);
    expect(readbytes(r, 0)==r->beg && !u.err.status);

    // readsub bounds a view and skips it
    Reader sub = readsub(r, 2);
    expect(sub.beg==u.bytes+3 && sub.end==u.bytes+5 && r->beg==r->end);
    expect(readbyte(&sub)==4 && readbyte(&sub)==5);
    readbyte(&sub);
    expect(uniterr(&u, SWASHM_MALFORMED, 5, "unexpected end of section or "
                                            "function"));

    // A view past the end: empty, and the error at the end
    r   = UNITIN(&u, "\x01\x02\x03");
    sub = readsub(r, 4);
    expect(sub.beg==sub.end && sub.end==r->end && u.err.status);
    expect(u.err.offset == 3);
    r   = UNITIN(&u, "\x01\x02\x03");
    sub = readsub(r, 3);
    expect(sub.end-sub.beg==3 && !u.err.status);
}

static void unit_names()
{
    UnitIn u;
    char const *utf8 = "malformed UTF-8 encoding";
    swashm_Str  s    = readname(UNITIN(&u, "\x03" "abc"));
    expect(s.len==3 && s.data==u.bytes+1 && !u.err.status);
    s = readname(UNITIN(&u, "\x00"));
    expect(!s.len && !u.err.status);
    s = readname(UNITIN(&u, "\x03\xe2\x8c\xa3"));     // U+2323
    expect(s.len == 3);
    s = readname(UNITIN(&u, "\x04\xf4\x8f\xbf\xbf"));     // U+10FFFF
    expect(s.len == 4);
    s = readname(UNITIN(&u, "\x03\xef\xbb\xbf"));     // a BOM is fine
    expect(s.len == 3);
    s = readname(UNITIN(&u, "\x01\x00"));             // so is NUL
    expect(s.len == 1);

    struct { char const *s; iz len; } bad[] = {
        {"\x02\xc0\x80", 3},            // overlong NUL
        {"\x02\xc1\xbf", 3},            // overlong
        {"\x03\xe0\x9f\xbf", 4},        // overlong 3-byte
        {"\x04\xf0\x8f\xbf\xbf", 5},    // overlong 4-byte
        {"\x03\xed\xa0\x80", 4},        // a surrogate
        {"\x03\xed\xbf\xbf", 4},
        {"\x04\xf4\x90\x80\x80", 5},    // past U+10FFFF
        {"\x01\x80", 2},                // a bare continuation
        {"\x01\xc2", 2},                // truncated
        {"\x02\xe2\x8c", 3},
        {"\x02\xc2\x41", 3},            // not a continuation
        {"\x01\xff", 2},
        {"\x05\xf8\x88\x80\x80\x80", 6},
    };
    for (i32 i = 0; i < countof(bad); i++) {
        s = readname(unitin(&u, bad[i].s, bad[i].len));
        expect(!s.len && uniterr(&u, SWASHM_MALFORMED, 0, utf8));
    }

    // The length is checked against the rest of the input from its own
    // first byte, as len32
    readname(UNITIN(&u, "\x02" "a"));
    expect(uniterr(&u, SWASHM_MALFORMED, 2,
                   "unexpected end of section or function"));
    readname(UNITIN(&u, "\x03" "a"));
    expect(uniterr(&u, SWASHM_MALFORMED, 0, "length out of bounds"));
    readname(UNITIN(&u, "\x82\x00" "a"));
    expect(uniterr(&u, SWASHM_MALFORMED, 3,
                   "unexpected end of section or function"));
}


// Loading

#define WASMHDR "\x00\x61\x73\x6d\x01\x00\x00\x00"

alignas(16) static byte unitperm[1<<24];
static u8 unitbuf[1<<20];

// Load a module (header included) into unitperm, checking *perm.
static swashm_Load unitload(char const *s, iz len, u32 features = 0,
                            u32 flags = 0)
{
    swashm_Arena      perm = {unitperm, unitperm + countof(unitperm)};
    swashm_LoadConfig conf = {features, flags};
    swashm_Load       r    = swashm_load(&perm, swashm_Arena{},
                                         swashm_Str{(u8 *)s, len}, &conf);
    if (r.status) {             // *perm unchanged
        expect(perm.beg==unitperm && perm.end==unitperm+countof(unitperm));
        expect(!r.module);
    } else {
        expect(r.module && perm.beg>unitperm && r.func==-1);
        expect(perm.end == unitperm+countof(unitperm));
    }
    return r;
}
#define UNITLOAD(s, ...)  unitload(s, countof(s)-1, ##__VA_ARGS__)

// Load a module from sections, each an (id, payload, length) triple of
// SEC, sized here; id -1 ends them. MOD pins the verdicts of M7's
// default features, which keep 2.0's check order; FUNCREFS (M9) has
// 3.0's, tested with MODX in unit_funcrefs.
#define UNITM7      (SWASHM_F_V2 | SWASHM_F_TAILCALL | SWASHM_F_EXTCONST | \
                     SWASHM_F_MULTIMEMORY | SWASHM_F_MEMORY64)
#define SEC(id, s)  (i32)(id), (char const *)(s), (i32)(countof(s) - 1)
#define MOD(...)    unitmod(UNITM7, 0, __VA_ARGS__, -1)
#define MODX(features, flags, ...) \
    unitmod(features, flags, __VA_ARGS__, -1)

static iz unitbuild(u8 *out, iz cap, __builtin_va_list ap)
{
    iz len = 8;
    xcpy(out, (void *)WASMHDR, 8);
    for (;;) {
        i32 id = __builtin_va_arg(ap, i32);
        if (id < 0) {
            break;
        }
        char const *p = __builtin_va_arg(ap, char const *);
        i32         n = __builtin_va_arg(ap, i32);
        if (len + 6 + n > cap) {
            break;
        }
        out[len++] = (u8)id;
        u32 v = (u32)n;
        for (; v >= 0x80; v >>= 7) {
            out[len++] = (u8)(v | 0x80);
        }
        out[len++] = (u8)v;
        xcpy(out+len, (void *)p, n);
        len += n;
    }
    return len;
}

static iz unitlen;              // the last module unitmod built

static swashm_Load unitmod(u32 features, u32 flags, ...)
{
    __builtin_va_list ap;
    __builtin_va_start(ap, flags);
    unitlen = unitbuild(unitbuf, countof(unitbuf), ap);
    __builtin_va_end(ap);
    return unitload((char *)unitbuf, unitlen, features, flags);
}

static b32 unitverdict(swashm_Load r, i32 status, char const *msg)
{
    b32 ok = r.status==status && streq(r.message, cstr(msg));
    if (!ok) {
        fprintf(stderr, "  got %d \"%.*s\"\n", r.status, (int)r.message.len,
                (char *)r.message.data);
    }
    return ok;
}
#define MAL(load, msg)  expect(unitverdict(load, SWASHM_MALFORMED, msg))
#define INV(load, msg)  expect(unitverdict(load, SWASHM_INVALID, msg))
#define LIM(load, msg)  expect(unitverdict(load, SWASHM_LIMIT, msg))
#define OK(load)        expect(unitverdict(load, SWASHM_OK, ""))

// Common sections
#define T_EMPTY   SEC(1, "\x01\x60\x00\x00")            // type 0: ()->()
#define T_I32     SEC(1, "\x02\x60\x00\x00\x60\x01\x7f\x00")  // 1: (i32)->()
#define I_FUNC    SEC(2, "\x01\x00\x00\x00\x00")        // import func type 0
#define I_FUNC2   SEC(2, "\x02\x00\x00\x00\x00\x00\x00\x00\x00")
#define D_TABLE   SEC(4, "\x01\x70\x00\x01")            // funcref, min 1
#define D_MEMORY  SEC(5, "\x01\x00\x01")                // min 1

static void unit_framing()
{
    char const *eof   = "unexpected end of section or function";
    char const *after = "unexpected content after last section";
    char const *lob   = "length out of bounds";
    char const *size  = "section size mismatch";

    swashm_Load r = UNITLOAD("");
    expect(unitverdict(r, SWASHM_MALFORMED, eof) && r.offset==0);
    MAL(UNITLOAD("\x00\x61\x73"), eof);
    MAL(UNITLOAD("\x00\x61\x73\x6d\x01\x00"), eof);
    MAL(UNITLOAD("\x00\x41\x53\x4d\x01\x00\x00\x00"),
        "magic header not detected");
    MAL(UNITLOAD("\x00\x41\x53\x4d"), "magic header not detected");
    r = UNITLOAD("\x00\x61\x73\x6d\x02\x00\x00\x00");
    expect(unitverdict(r, SWASHM_MALFORMED, "unknown binary version"));
    expect(r.offset == 4);
    OK(UNITLOAD(WASMHDR));
    OK(UNITLOAD(WASMHDR "\x00\x01\x00"));       // an empty-named custom

    // Ids, order, sizes
    r = UNITLOAD(WASMHDR "\x0d\x00", SWASHM_F_V2);  // 13: tags from M10
    expect(unitverdict(r, SWASHM_MALFORMED, "malformed section id"));
    expect(r.offset == 8);
    r = UNITLOAD(WASMHDR "\x0e\x00");
    expect(unitverdict(r, SWASHM_MALFORMED, "malformed section id"));
    expect(r.offset == 8);
    MAL(UNITLOAD(WASMHDR "\x7f\x00"), "malformed section id");
    MAL(MOD(T_EMPTY, T_EMPTY), after);
    MAL(MOD(SEC(3, "\x00"), T_EMPTY), after);
    MAL(MOD(SEC(10, "\x00"), SEC(12, "\x00")), after);
    MAL(MOD(SEC(11, "\x00"), SEC(10, "\x00")), after);
    OK(MOD(SEC(12, "\x00"), SEC(10, "\x00"), SEC(11, "\x00")));
    OK(MOD(SEC(0, "\x00"), T_EMPTY, SEC(0, "\x01" "a"), SEC(3, "\x00"),
           SEC(0, "\x00")));
    MAL(UNITLOAD(WASMHDR "\x01\x03\x00"), lob);
    MAL(UNITLOAD(WASMHDR "\x01\x02\x00"), size);    // len32 allowed it
    MAL(UNITLOAD(WASMHDR "\x01\x03\x01\x60\x00\x00"), size);
    MAL(UNITLOAD(WASMHDR "\x01\x02\x00\x00"), size);
    MAL(UNITLOAD(WASMHDR "\x01\x01\x00\x00"), eof); // a custom's size
    MAL(UNITLOAD(WASMHDR "\x01\x87\x80\x80\x80\x00\x00"), lob);
    MAL(UNITLOAD(WASMHDR "\x01\x80\x80\x80\x80\x10\x00"), "integer too large");
    OK(UNITLOAD(WASMHDR "\x01\x81\x80\x80\x80\x00\x00"));   // padded size

    // Counts that run off the end: the reference reads on past the
    // section, so the decoding's error comes first
    MAL(UNITLOAD(WASMHDR "\x01\x01\x02"), lob);
    MAL(MOD(SEC(1, "\x02\x60\x00\x00")), eof);
    MAL(UNITLOAD(WASMHDR "\x01\x04\x02\x60\x00\x00\x60\x00\x00"), size);
    MAL(MOD(SEC(1, "\x00\x60\x00\x00")), size);

    // Custom sections: the name must fit in the section
    MAL(UNITLOAD(WASMHDR "\x00\x00"), eof);
    MAL(UNITLOAD(WASMHDR "\x00\x01\x02" "ab"), eof);
    MAL(MOD(SEC(0, "\x01\x80")), "malformed UTF-8 encoding");
    MAL(UNITLOAD(WASMHDR "\x00\x05\x01" "a"), lob);
    MAL(UNITLOAD(WASMHDR "\x00\x03\x01" "a"), eof);
    OK(MOD(SEC(0, "\x01" "a" "\xff\xfe")));

    // The end checks
    MAL(MOD(T_EMPTY, SEC(3, "\x01\x00")),
        "function and code section have inconsistent lengths");
    MAL(MOD(SEC(10, "\x01\x02\x00\x0b")),
        "function and code section have inconsistent lengths");
    MAL(MOD(SEC(12, "\x01")),
        "data count and data section have inconsistent lengths");
    // Beyond SWASHM_MAXDATAS, still malformed first (no LIMIT)
    MAL(MOD(SEC(12, "\xa1\x8d\x06")),
        "data count and data section have inconsistent lengths");
    MAL(MOD(SEC(12, "\xa1\x8d\x06\x00")), size);
    MAL(MOD(D_MEMORY, SEC(12, "\x01"), SEC(11, "\x02\x01\x00\x01\x00")),
        "data count and data section have inconsistent lengths");
    r = MOD(D_MEMORY, SEC(12, "\x02"), SEC(11, "\x02\x01\x00\x01\x00"));
    expect(unitverdict(r, SWASHM_OK, "") && r.module->ndatas==2);
    r = MOD(D_MEMORY, SEC(11, "\x02\x01\x00\x01\x00"));
    expect(unitverdict(r, SWASHM_OK, "") && r.module->ndatas==2);
    OK(MOD(SEC(12, "\x00")));

    // A code entry's size is checked against the module's end, as
    // len32; whatever else is wrong with a body is the validator's
    MAL(MOD(T_EMPTY, SEC(3, "\x01\x00"), SEC(10, "\x01\x05\x00\x0b")), lob);
}

static void unit_types_section()
{
    swashm_Load r = MOD(SEC(1, "\x01\x60\x02\x7f\x7e\x01\x7d"));
    expect(unitverdict(r, SWASHM_OK, ""));
    if (r.module) {
        DefType *t = r.module->types;
        expect(t->nparams==2 && t->nresults==1 && t->kind==DT_FUNC);
        expect(t->final && t->super==-1 && t->ngroup==1 && t->group==0);
        expect(t->vals[0]==VT_I32 && t->vals[1]==VT_I64 && t->vals[2]==VT_F32);
        expect(t->sig[0]==SWASHM_I32 && t->sig[2]==SWASHM_F32);
        swashm_Signature s = swashm_modulesig(r.module, 0);
        expect(s.nparams==2 && s.nresults==1 && s.results[0]==SWASHM_F32);
    }
    MAL(MOD(SEC(1, "\x01\x61\x00\x00")), "malformed function type");
    MAL(MOD(SEC(1, "\x01\x60\x01\x7a\x00")), "malformed reference type");
    MAL(MOD(SEC(1, "\x01\x60\x01\xff\x00\x00")),
        "integer representation too long");
    MAL(MOD(SEC(1, "\x01\xe0\x7f\x00\x00")),
        "integer representation too long");
    MAL(MODX(SWASHM_F_MVP, 0, SEC(1, "\x01\x60\x01\x70\x00")),
        "malformed value type");
    MAL(MODX(SWASHM_F_MVP | SWASHM_F_POSTMVP, 0,
             SEC(1, "\x01\x60\x01\x7b\x00")), "malformed reference type");
    OK(MOD(SEC(1, "\x01\x60\x01\x7b\x00")));
    OK(MOD(SEC(1, "\x01\x60\x02\x70\x6f\x00")));
    INV(MODX(SWASHM_F_MVP, 0, SEC(1, "\x01\x60\x00\x02\x7f\x7f")),
        "invalid result arity");
    OK(MOD(SEC(1, "\x01\x60\x00\x02\x7f\x7f")));
}

static void unit_imports()
{
    // Each kind, and the types introspection reports
    swashm_Load r = MOD(T_I32,
        SEC(2, "\x04"
               "\x01" "m" "\x01" "f" "\x00\x01"
               "\x01" "m" "\x01" "t" "\x01\x70\x01\x02\x03"
               "\x01" "m" "\x01" "M" "\x02\x00\x01"
               "\x01" "m" "\x02" "gl" "\x03\x7e\x01"),
        SEC(7, "\x02" "\x01" "a" "\x00\x00" "\x01" "b" "\x03\x00"));
    expect(unitverdict(r, SWASHM_OK, ""));
    swashm_Module *m = r.module;
    if (!m) {
        return;
    }
    expect(swashm_importcount(m) == 4);
    swashm_Port p = swashm_importinfo(m, 0);
    expect(streq(p.module, cstr("m")) && streq(p.name, cstr("f")));
    expect(p.type.kind==SWASHM_EXTERN_FUNC && p.type.sig.nparams==1);
    expect(p.type.sig.params[0]==SWASHM_I32 && !p.type.sig.nresults);
    expect(!p.type.sig.results);
    p = swashm_importinfo(m, 1);
    expect(p.type.kind==SWASHM_EXTERN_TABLE && p.type.type==SWASHM_FUNCREF);
    expect(p.type.flags==SWASHM_HASMAX && p.type.min==2 && p.type.max==3);
    p = swashm_importinfo(m, 2);
    expect(p.type.kind==SWASHM_EXTERN_MEMORY && !p.type.flags);
    expect(p.type.min == 1);
    p = swashm_importinfo(m, 3);
    expect(p.type.kind==SWASHM_EXTERN_GLOBAL && p.type.type==SWASHM_I64);
    expect(p.type.flags==SWASHM_MUTABLE && streq(p.name, cstr("gl")));
    expect(!swashm_importinfo(m, 4).type.kind);
    expect(!swashm_importinfo(m, -1).type.kind);
    expect(swashm_exportcount(m) == 2);
    p = swashm_exportinfo(m, 1);
    expect(streq(p.name, cstr("b")) && !p.module.len);
    expect(p.type.kind==SWASHM_EXTERN_GLOBAL && p.type.type==SWASHM_I64);
    p = swashm_exportinfo(m, 0);
    expect(p.type.kind==SWASHM_EXTERN_FUNC && p.type.sig.nparams==1);
    expect(!swashm_exportinfo(m, 2).type.kind);
    expect(swashm_exportindex(m, cstr("a")) == 0);
    expect(swashm_exportindex(m, cstr("b")) == 1);
    expect(swashm_exportindex(m, cstr("c")) == -1);
    expect(swashm_exportindex(m, cstr("")) == -1);
    expect(m->nfuncs==1 && m->nfuncimports==1 && m->ntables==1);
    expect(m->nmems==1 && m->nglobals==1 && m->globals[0].mut);
    expect(m->imports[2].index==0 && m->imports[0].index==1);
    expect(m->functypes[0] == 1);
    expect((byte *)m->imports[0].name.data >= unitperm);    // copied

    // Borrowed names point into the input; empty ones anywhere valid
    r = MODX(0, SWASHM_LOAD_BORROW, T_I32,
             SEC(2, "\x02\x01" "m" "\x00\x00\x00\x00\x00\x00\x00"));
    expect(r.module && r.module->imports[0].module.data>=unitbuf);
    expect(r.module && r.module->imports[0].module.data<unitbuf+64);
    expect(r.module && r.module->imports[1].name.data);
    expect(r.module && !r.module->imports[1].name.len);

    MAL(MOD(SEC(2, "\x01\x00\x00\x04\x00")), "malformed import kind");
    MAL(MOD(SEC(2, "\x01\x00\x00\x80\x00")), "malformed import kind");
    MAL(MODX(SWASHM_F_V2, 0, SEC(2, "\x01\x00\x00\x02\x02\x00")),
        "integer too large");
    MAL(MODX(SWASHM_F_V2, 0, SEC(2, "\x01\x00\x00\x02\x81\x00\x00")),
        "integer representation too long");
    MAL(MOD(SEC(2, "\x01\x00\x00\x03\x7f\x02")), "malformed mutability");
    MAL(MOD(SEC(2, "\x01\x00\x00\x03\x7f\x81")), "malformed mutability");
    MAL(MOD(SEC(2, "\x01\x01\xff\x00\x00\x00")), "malformed UTF-8 encoding");
    INV(MOD(SEC(2, "\x01\x00\x00\x00\x00")), "unknown type 0");
    INV(MOD(SEC(2, "\x01\x00\x00\x02\x01\x02\x01")),
        "size minimum must not be greater than maximum");
    INV(MODX(SWASHM_F_V2, 0, SEC(2, "\x01\x00\x00\x02\x00\x81\x80\x04")),
        "memory size must be at most 65536 pages (4GiB)");
    INV(MODX(SWASHM_F_V2, 0, SEC(2, "\x01\x00\x00\x02\x01\x00\x81\x80\x04")),
        "memory size must be at most 65536 pages (4GiB)");
    OK(MOD(SEC(2, "\x01\x00\x00\x02\x01\x00\x80\x80\x04")));
    INV(MOD(SEC(2, "\x01\x00\x00\x01\x70\x01\x02\x01")),
        "size minimum must not be greater than maximum");
    INV(MODX(SWASHM_F_MVP, 0, SEC(2, "\x01\x00\x00\x03\x7f\x01")),
        "mutable globals cannot be imported");

    // Imports are checked right to left: the last bad one's error
    INV(MOD(SEC(2, "\x02\x00\x00\x00\x05" "\x00\x00\x02\x01\x02\x01")),
        "size minimum must not be greater than maximum");
    INV(MOD(SEC(2, "\x02\x00\x00\x02\x01\x02\x01" "\x00\x00\x00\x05")),
        "unknown type 5");

    // Multiple memories, after everything else
    INV(MODX(SWASHM_F_V2, 0,
             SEC(2, "\x02\x00\x00\x02\x00\x00" "\x00\x00\x02\x00\x00")),
        "multiple memories are not allowed (yet)");
    INV(MODX(SWASHM_F_V2, 0, SEC(5, "\x02\x00\x00\x00\x00")),
        "multiple memories are not allowed (yet)");
    INV(MOD(SEC(5, "\x02\x00\x00\x00\x00"), SEC(8, "\x00")),
        "unknown function 0");
}

static void unit_definitions()
{
    char const *req = "constant expression required";

    // Tables, memories
    OK(MOD(SEC(4, "\x02\x70\x00\x00\x6f\x01\x00\x00")));
    MAL(MOD(SEC(4, "\x01\x7f\x00\x00")), "malformed reference type");
    MAL(MODX(SWASHM_F_MVP, 0, SEC(4, "\x01\x6f\x00\x00")),
        "malformed reference type");
    INV(MOD(SEC(4, "\x01\x70\x01\x01\x00")),
        "size minimum must not be greater than maximum");
    INV(MODX(SWASHM_F_MVP, 0, SEC(4, "\x02\x70\x00\x00\x70\x00\x00")),
        "multiple tables are not allowed (yet)");
    OK(MOD(SEC(5, "\x01\x01\x00\x80\x80\x04")));
    INV(MODX(SWASHM_F_V2, 0, SEC(5, "\x01\x00\x81\x80\x04")),
        "memory size must be at most 65536 pages (4GiB)");
    INV(MOD(SEC(5, "\x01\x01\x02\x01")),
        "size minimum must not be greater than maximum");

    // Globals and constant expressions
    swashm_Load r = MOD(SEC(6, "\x01\x7f\x00\x41\x00\x0b"));
    expect(unitverdict(r, SWASHM_OK, ""));
    expect(r.module && r.module->globals[0].init.len==3);
    expect(r.module && r.module->globals[0].init.beg[0]==0x41);
    OK(MOD(SEC(6, "\x01\x7c\x01\x44\x00\x00\x00\x00\x00\x00\x00\x00\x0b")));
    r = MOD(SEC(6, "\x01\x7b\x00\xfd\x0c\x00\x00\x00\x00\x00\x00\x00\x00"
                   "\x00\x00\x00\x00\x00\x00\x00\x00\x0b"));
    expect(unitverdict(r, SWASHM_OK, "") && r.module->constdepth==2);
    OK(MOD(SEC(6, "\x01\x70\x00\xd0\x70\x0b")));
    OK(MOD(SEC(6, "\x01\x6f\x00\xd0\x6f\x0b")));
    OK(MOD(SEC(2, "\x01\x00\x00\x03\x7f\x00"), SEC(6, "\x01\x7f\x00\x23\x00\x0b")));
    INV(MOD(SEC(2, "\x01\x00\x00\x03\x7f\x01"), SEC(6, "\x01\x7f\x00\x23\x00\x0b")),
        req);                                       // mutable
    INV(MODX(SWASHM_F_V2, 0,
             SEC(6, "\x02\x7f\x00\x41\x00\x0b\x7f\x00\x23\x00\x0b")),
        "unknown global 0");                        // 2.0: C′ only
    INV(MOD(SEC(6, "\x01\x7f\x00\x41\x00\x01\x0b")), req);     // nop
    INV(MOD(SEC(6, "\x01\x7f\x00\x0b")), "type mismatch");     // empty
    INV(MOD(SEC(6, "\x01\x7f\x00\x41\x00\x41\x00\x0b")), "type mismatch");
    INV(MOD(SEC(6, "\x01\x7e\x00\x41\x00\x0b")), "type mismatch");
    INV(MOD(SEC(6, "\x01\x70\x00\xd0\x6f\x0b")), "type mismatch");
    INV(MOD(SEC(6, "\x01\x70\x00\xd2\x00\x0b")), "unknown function 0");
    INV(MOD(SEC(6, "\x01\x70\x00\xd2\x00\x01\x0b")), req);  // constness first
    INV(MOD(SEC(6, "\x01\x7f\x00\x41\x00\x23\x00\x0b")), "unknown global 0");
    INV(MOD(SEC(6, "\x01\x7f\x00\x02\x40\x41\x00\x0b\x0b")), req);
    MAL(MOD(SEC(6, "\x01\x7f\x00\x41\x00\x05")), "END opcode expected");
    MAL(MOD(SEC(6, "\x01\x7f\x00\x02\x40\x05\x0b\x0b\x0b")),
        "END opcode expected");
    INV(MOD(SEC(6, "\x01\x7f\x00\x04\x40\x05\x0b\x41\x00\x0b")), req);
    MAL(MOD(SEC(6, "\x01\x7f\x00\x04\x40\x05\x05\x0b\x41\x00\x0b")),
        "END opcode expected");
    MAL(MOD(SEC(6, "\x01\x7f\x00\x41\x00")),
        "unexpected end of section or function");
    MAL(MOD(SEC(6, "\x01\x7f\x00\x06\x00\x0b")), "illegal opcode");
    MAL(MOD(SEC(6, "\x01\x7f\x00\xff\x0b")), "illegal opcode");
    MAL(MOD(SEC(6, "\x01\x7f\x00\xfc\x12\x0b")), "illegal opcode");
    MAL(MOD(SEC(6, "\x01\x7f\x00\xfd\x80\x08\x0b")), "illegal opcode");
    MAL(MODX(SWASHM_F_MVP, 0, SEC(6, "\x01\x7f\x00\xc0\x41\x0b")),
        "illegal opcode");
    MAL(MODX(SWASHM_F_MVP | SWASHM_F_POSTMVP, 0,
             SEC(6, "\x01\x7f\x00\xfd\x0c\x0b")), "illegal opcode");
    MAL(MODX(SWASHM_F_V2, 0, SEC(6, "\x01\x7f\x00\x3f\x01\x0b")),
        "zero byte expected");
    MAL(MODX(SWASHM_F_V2, 0, SEC(6, "\x01\x7f\x00\xfc\x0a\x00\x01\x0b")),
        "zero byte expected");
    MAL(MODX(SWASHM_F_V2, 0, SEC(6, "\x01\x7f\x00\x28\x20\x00\x0b")),
        "malformed memop flags");
    INV(MOD(SEC(6, "\x01\x7f\x00\x28\x1f\x00\x0b")), req);
    MAL(MOD(SEC(6, "\x01\x7f\x00\x02\x60\x0b")), "malformed reference type");
    MAL(MOD(SEC(6, "\x01\x7f\x00\xd0\x7f\x0b")), "malformed reference type");
    MAL(MOD(SEC(6, "\x01\x7f\x00\x0e\x05\x00\x0b")),
        "length out of bounds");
    INV(MOD(SEC(6, "\x01\x7f\x00\x02\x7f\x0b\x0b")), req);     // valtype
    INV(MOD(SEC(6, "\x01\x7f\x00\x02\x05\x0b\x0b")), req);     // an index
    INV(MOD(SEC(6, "\x01\x7f\x00\x1c\x01\x7f\x0b")), req);     // select t
    MAL(MOD(SEC(6, "\x01\x7f\x00\x1c\x01\x60\x0b")),
        "malformed reference type");
    MAL(MOD(SEC(6, "\x01\x7f\x00\x43\x00\x00\x00")),
        "unexpected end of section or function");

    // Deep nesting goes past the first 64 levels' bits
    static char deep[320];
    iz n = 0;
    deep[n++] = 0x01;
    deep[n++] = 0x7f;
    deep[n++] = 0x00;
    for (i32 i = 0; i < 100; i++) {
        deep[n++] = 0x04;               // if, which may take an else
        deep[n++] = 0x40;
    }
    deep[n++] = 0x05;                   // the innermost's else
    for (i32 i = 0; i < 101; i++) {
        deep[n++] = 0x0b;
    }
    expect(unitverdict(unitmod(0, 0, 6, deep, (i32)n, -1),
                       SWASHM_INVALID, req));
    deep[3 + 2*99] = 0x02;              // the innermost a block: no else
    expect(unitverdict(unitmod(0, 0, 6, deep, (i32)n, -1),
                       SWASHM_MALFORMED, "END opcode expected"));

    // Exports: the index first, then the name, export by export
    INV(MOD(SEC(7, "\x01\x01" "a" "\x00\x00")), "unknown function 0");
    INV(MOD(SEC(7, "\x01\x01" "a" "\x01\x00")), "unknown table 0");
    INV(MOD(SEC(7, "\x01\x01" "a" "\x02\x00")), "unknown memory 0");
    INV(MOD(SEC(7, "\x01\x01" "a" "\x03\x00")), "unknown global 0");
    MAL(MOD(SEC(7, "\x01\x01" "a" "\x04\x00")), "malformed export kind");
    INV(MOD(D_MEMORY, SEC(7, "\x02\x01" "a" "\x02\x00" "\x01" "a" "\x02\x00")),
        "duplicate export name");
    INV(MOD(D_MEMORY, SEC(7, "\x02\x01" "a" "\x02\x00" "\x01" "a" "\x02\x01")),
        "unknown memory 1");
    INV(MOD(D_MEMORY, SEC(7, "\x03\x01" "a" "\x02\x00" "\x01" "a" "\x02\x00"
                             "\x01" "b" "\x02\x07")), "duplicate export name");
    INV(MOD(D_MEMORY, SEC(7, "\x03\x01" "b" "\x02\x07" "\x01" "a" "\x02\x00"
                             "\x01" "a" "\x02\x00")), "unknown memory 7");
    r = MOD(D_MEMORY, SEC(7, "\x03\x01" "b" "\x02\x00" "\x02" "ba" "\x02\x00"
                             "\x00\x02\x00"));
    expect(unitverdict(r, SWASHM_OK, ""));
    if (r.module) {
        expect(swashm_exportindex(r.module, cstr("ba")) == 1);
        expect(swashm_exportindex(r.module, cstr("")) == 2);
        expect(swashm_exportindex(r.module, cstr("b")) == 0);
        expect(r.module->byname[0]==2 && r.module->byname[2]==1);
    }
    INV(MODX(SWASHM_F_MVP, 0, SEC(6, "\x01\x7f\x01\x41\x00\x0b"),
             SEC(7, "\x01\x01" "g" "\x03\x00")),
        "mutable globals cannot be exported");
    OK(MOD(SEC(6, "\x01\x7f\x01\x41\x00\x0b"), SEC(7, "\x01\x01" "g" "\x03\x00")));

    // Start
    INV(MOD(SEC(8, "\x00")), "unknown function 0");
    INV(MOD(T_I32, SEC(2, "\x01\x00\x00\x00\x01"), SEC(8, "\x00")),
        "start function must not have parameters or results");
    r = MOD(T_EMPTY, I_FUNC, SEC(8, "\x00"));
    expect(unitverdict(r, SWASHM_OK, "") && r.module->start==0);
    r = MOD(T_EMPTY);
    expect(unitverdict(r, SWASHM_OK, "") && r.module->start==-1);
    INV(MOD(T_EMPTY, SEC(3, "\x01\x01"), SEC(10, "\x01\x02\x00\x0b")),
        "unknown type 1");
    INV(MOD(T_EMPTY, SEC(3, "\x01\x01"), SEC(8, "\x00"),
            SEC(10, "\x01\x02\x00\x0b")), "unknown type 1");
}

static void unit_segments()
{
    // A function to name, a table and a memory
    #define SEGS T_EMPTY, I_FUNC, D_TABLE, D_MEMORY

    // The eight element segment forms
    swashm_Load r = MOD(SEGS, SEC(9, "\x08"
        "\x00\x41\x00\x0b\x01\x00"                  // active, table 0
        "\x01\x00\x02\x00\x00"                      // passive
        "\x02\x00\x41\x00\x0b\x00\x01\x00"          // active, explicit table
        "\x03\x00\x01\x00"                          // declarative
        "\x04\x41\x00\x0b\x02\xd2\x00\x0b\xd0\x70\x0b"
        "\x05\x70\x01\xd0\x70\x0b"
        "\x06\x00\x41\x00\x0b\x70\x01\xd2\x00\x0b"
        "\x07\x70\x00"));
    expect(unitverdict(r, SWASHM_OK, ""));
    if (r.module) {
        ElemSeg *e = r.module->elems;
        expect(r.module->nelems == 8);
        expect(e[0].mode==SEG_ACTIVE && e[0].count==1 && e[0].offset.len==3);
        expect(e[0].items[0].op==ITEM_FUNC && e[0].items[0].index==0);
        expect(e[1].mode==SEG_PASSIVE && e[1].count==2);
        expect(e[2].mode==SEG_ACTIVE && e[2].table==0);
        expect(e[3].mode==SEG_DECLARATIVE && e[3].type==VT_FUNCREF);
        expect(e[4].count==2 && e[4].items[1].op==ITEM_NULL);
        expect(e[4].items[0].op==ITEM_FUNC && e[4].items[0].index==0);
        expect(e[5].mode==SEG_PASSIVE && e[7].count==0);
        expect(e[6].items[0].op==ITEM_FUNC && e[7].mode==SEG_DECLARATIVE);
        expect(r.module->constdepth == 1);
    }
    r = MOD(SEC(4, "\x01\x6f\x00\x01"), SEC(9, "\x01\x06\x00\x41\x00\x0b\x6f"
                                                "\x01\xd0\x6f\x0b"));
    expect(unitverdict(r, SWASHM_OK, ""));
    expect(r.module && r.module->elems[0].type==VT_EXTERNREF);
    MAL(MOD(SEGS, SEC(9, "\x01\x08")), "malformed elements segment kind");
    MAL(MOD(SEGS, SEC(9, "\x01\x01\x01\x00")), "malformed element kind");
    MAL(MOD(SEGS, SEC(9, "\x01\x05\x7f\x00")), "malformed reference type");
    OK(MOD(SEGS, SEC(9, "\x01\x81\x00\x00\x00")));  // a padded flag
    INV(MOD(SEGS, SEC(9, "\x01\x02\x01\x41\x00\x0b\x00\x00")),
        "unknown table 1");
    INV(MOD(SEGS, SEC(9, "\x01\x06\x00\x41\x00\x0b\x6f\x00")),
        "type mismatch");
    INV(MOD(SEGS, SEC(9, "\x01\x02\x01\x41\x00\x0b\x00\x01\x05")),
        "unknown function 5");                      // items go first
    INV(MOD(SEGS, SEC(9, "\x01\x02\x01\x42\x00\x0b\x00\x00")),
        "unknown table 1");                         // then the table
    INV(MOD(SEGS, SEC(9, "\x01\x00\x42\x00\x0b\x00")), "type mismatch");
    INV(MOD(SEGS, SEC(9, "\x01\x05\x70\x01\xd0\x6f\x0b")), "type mismatch");
    INV(MOD(SEGS, SEC(9, "\x01\x05\x70\x01\x01\x0b")),
        "constant expression required");
    INV(MOD(SEGS, SEC(9, "\x01\x01\x00\x01\x09")), "unknown function 9");
    INV(MOD(SEGS, SEC(9, "\x01\x05\x70\x01\x23\x00\x0b")), "unknown global 0");

    // To Wasm 1.0 the first number is the table's index, not a kind
    r = MODX(SWASHM_F_MVP, 0, SEGS, SEC(9, "\x01\x01\x41\x00\x0b\x00"));
    expect(unitverdict(r, SWASHM_INVALID, "unknown table 1"));
    expect(r.offset == unitlen-5);
    INV(MODX(SWASHM_F_MVP, 0, SEGS, SEC(9, "\x01\x08\x41\x00\x0b\x00")),
        "unknown table 8");
    OK(MODX(SWASHM_F_MVP, 0, SEGS, SEC(9, "\x01\x80\x00\x41\x00\x0b\x00")));
    MAL(MODX(SWASHM_F_MVP, 0, SEGS, SEC(9, "\x01\x01\x00\x00")),
        "unexpected end of section or function");   // no end in the offset

    // Data segments
    r = MODX(0, SWASHM_LOAD_BORROW, SEGS,
             SEC(11, "\x02" "\x00\x41\x00\x0b\x02" "ab" "\x01\x01" "c"));
    expect(unitverdict(r, SWASHM_OK, ""));
    if (r.module) {
        DataSeg *ds = r.module->datas;
        expect(r.module->ndatas==2 && ds[0].mode==SEG_ACTIVE);
        expect(streq(ds[0].bytes, cstr("ab")) && ds[1].mode==SEG_PASSIVE);
        expect(streq(ds[1].bytes, cstr("c")));
        expect(ds[0].bytes.data>=unitbuf && ds[0].bytes.data<unitbuf+256);
        // Constant expressions are always copied: instantiate decodes
        // them again, and changed input must not forge a reference
        expect(ds[0].offset.beg<unitbuf || ds[0].offset.beg>=unitbuf+256);
    }
    r = MOD(SEGS, SEC(11, "\x01\x02\x00\x41\x00\x0b\x02" "ab"));
    expect(unitverdict(r, SWASHM_OK, ""));
    if (r.module) {
        DataSeg *ds = r.module->datas;
        expect(ds[0].memory==0 && streq(ds[0].bytes, cstr("ab")));
        expect((byte *)ds[0].bytes.data >= unitperm);
    }
    MAL(MOD(SEGS, SEC(11, "\x01\x03\x00")), "malformed data segment kind");
    MAL(MOD(SEGS, SEC(11, "\x01\x01\x02" "a")),
        "unexpected end of section or function");
    MAL(MOD(SEGS, SEC(11, "\x01\x01\x04" "a")), "length out of bounds");
    INV(MOD(SEGS, SEC(11, "\x01\x02\x01\x41\x00\x0b\x00")), "unknown memory 1");
    INV(MOD(SEGS, SEC(11, "\x01\x02\x01\x42\x00\x0b\x00")), "unknown memory 1");
    INV(MOD(SEGS, SEC(11, "\x01\x00\x42\x00\x0b\x00")), "type mismatch");
    INV(MOD(SEC(11, "\x01\x00\x41\x00\x0b\x00")), "unknown memory 0");

    // To Wasm 1.0 it is the memory's index, which may be another one with
    // multiple memories
    r = MODX(SWASHM_F_MVP, 0, SEGS, SEC(11, "\x01\x01\x41\x00\x0b\x00"));
    expect(unitverdict(r, SWASHM_INVALID, "unknown memory 1"));
    expect(r.offset == unitlen-5);
    INV(MODX(SWASHM_F_MVP, 0, SEGS, SEC(11, "\x01\x03\x41\x00\x0b\x00")),
        "unknown memory 3");
    OK(MODX(SWASHM_F_MVP, 0, SEGS, SEC(11, "\x01\x80\x00\x41\x00\x0b\x00")));
    MAL(MODX(SWASHM_F_MVP, 0, SEGS, SEC(11, "\x01\x01\x00")),
        "unexpected end of section or function");   // no end in the offset
    r = MODX(SWASHM_F_MVP | SWASHM_F_MULTIMEMORY, 0,
             SEC(5, "\x02\x00\x01\x00\x01"),
             SEC(11, "\x01\x01\x41\x00\x0b\x02" "ab"));
    expect(unitverdict(r, SWASHM_OK, ""));
    if (r.module) {
        DataSeg *ds = r.module->datas;
        expect(ds[0].mode==SEG_ACTIVE && ds[0].memory==1);
        expect(streq(ds[0].bytes, cstr("ab")));
    }

    // "unknown <kind> <index>" as valid.ml words them, the index decimal
    // up to 9 and left off past that (messages are static)
    INV(MOD(SEGS, SEC(11, "\x01\x02\x09\x41\x00\x0b\x00")), "unknown memory 9");
    INV(MOD(SEGS, SEC(11, "\x01\x02\x0a\x41\x00\x0b\x00")), "unknown memory");
    INV(MOD(SEGS, SEC(11, "\x01\x00\x23\x01\x0b\x00")), "unknown global 1");
    INV(MOD(SEGS, SEC(9, "\x01\x04\x23\x07\x0b\x00")), "unknown global 7");
    INV(MOD(SEC(6, "\x01\x70\x00\xd2\x07\x0b")), "unknown function 7");
    INV(MOD(SEC(6, "\x01\x70\x00\xd2\x80\x01\x0b")), "unknown function");
    INV(MOD(SEC(7, "\x01\x01" "a" "\x03\x8f\x7f")), "unknown global");
    INV(MOD(SEC(8, "\x03")), "unknown function 3");

    // Verdict order: decoding errors beat every validation error, which
    // wait in the reference's order
    MAL(MOD(SEGS, SEC(9, "\x01\x02\x01\x41\x00\x0b\x00\x00"),
            SEC(11, "\x01\x03\x00")), "malformed data segment kind");
    MAL(MOD(SEC(2, "\x01\x00\x00\x00\x00"), SEC(0, "\x01\xff")),
        "malformed UTF-8 encoding");
    INV(MOD(SEGS, SEC(7, "\x01\x01" "x" "\x00\x05"),
            SEC(11, "\x01\x02\x01\x41\x00\x0b\x00")), "unknown memory 1");
    INV(MOD(SEC(2, "\x01\x00\x00\x00\x00"),
            SEC(6, "\x01\x7e\x00\x41\x00\x0b")), "unknown type 0");
    INV(MOD(SEC(4, "\x01\x70\x01\x01\x00"),
            SEC(6, "\x01\x7e\x00\x41\x00\x0b")), "type mismatch");
    INV(MOD(SEC(4, "\x01\x70\x01\x01\x00"), SEC(5, "\x01\x01\x01\x00"),
            SEC(8, "\x05")), "size minimum must not be greater than maximum");
    INV(MODX(SWASHM_F_V2, 0, SEC(5, "\x01\x00\x81\x80\x04"), SEC(8, "\x05")),
        "memory size must be at most 65536 pages (4GiB)");
    #undef SEGS
}

static void unit_customs()
{
    #define CUSTOMS SEC(0, "\x01" "a" "xy"), T_EMPTY, SEC(0, "\x01" "b")
    swashm_Load r = MOD(CUSTOMS);
    expect(r.module && !swashm_customcount(r.module));
    r = MODX(0, SWASHM_LOAD_CUSTOM, CUSTOMS);
    expect(r.module && swashm_customcount(r.module)==2);
    swashm_Custom c = swashm_customat(r.module, 0);
    expect(streq(c.name, cstr("a")) && streq(c.data, cstr("xy")));
    expect((byte *)c.data.data>=unitperm && (byte *)c.data.data<unitperm+4096);
    c = swashm_customat(r.module, 1);
    expect(streq(c.name, cstr("b")) && !c.data.len);
    expect(!swashm_customat(r.module, 2).name.data);
    expect(!swashm_customat(r.module, -1).name.data);
    expect(!swashm_customat(0, 0).name.data && !swashm_customcount(0));
    r = MODX(0, SWASHM_LOAD_CUSTOM | SWASHM_LOAD_BORROW, CUSTOMS);
    c = swashm_customat(r.module, 0);
    expect(c.data.data>=unitbuf && c.data.data<unitbuf+64);
    #undef CUSTOMS

    // Function names, of imports here; a bad name section is ignored
    #define NAMES(sub) T_EMPTY, I_FUNC2, SEC(0, "\x04" "name" sub)
    r = MODX(0, SWASHM_LOAD_NAMES,
             NAMES("\x00\x02\x01" "m" "\x01\x08\x02\x00\x01" "f" "\x01\x02"
                   "gh" "\x02\x00"));
    expect(unitverdict(r, SWASHM_OK, ""));
    if (r.module) {
        expect(r.module->funcnames);
        expect(streq(r.module->funcnames[0], cstr("f")));
        expect(streq(r.module->funcnames[1], cstr("gh")));
    }
    r = MODX(0, SWASHM_LOAD_NAMES, NAMES("\x01\x07\x01\x00\x03" "\xff" "gh"));
    expect(unitverdict(r, SWASHM_OK, ""));
    r = MODX(0, SWASHM_LOAD_NAMES, NAMES("\x01\x09\x01\x00"));
    expect(unitverdict(r, SWASHM_OK, ""));
    r = MODX(0, SWASHM_LOAD_NAMES, NAMES("\x01\x04\x01\x07\x01" "f"));
    expect(unitverdict(r, SWASHM_OK, "") && r.module->funcnames);
    expect(r.module && !r.module->funcnames[0].len);
    expect(r.module && !r.module->funcnames[1].len);
    r = MODX(0, SWASHM_LOAD_NAMES, NAMES("\x01\x04\x09\x00\x01" "f"));
    expect(unitverdict(r, SWASHM_OK, "") && !r.module->funcnames);
    r = MOD(NAMES("\x01\x04\x01\x00\x01" "f"));
    expect(r.module && !r.module->funcnames);
    #undef NAMES
}

// A module builder for the big shapes.
struct UnitMod {
    u8 *buf;
    iz  len, cap;
    iz  sec;                    // the open section's size field
};

static void umbyte(UnitMod *b, u32 v)
{
    if (b->len < b->cap) {
        b->buf[b->len++] = (u8)v;
    }
}

static void umu32(UnitMod *b, u32 v)
{
    for (; v >= 0x80; v >>= 7) {
        umbyte(b, (v & 0x7f) | 0x80);
    }
    umbyte(b, v);
}

static void umsize(UnitMod *b, iz at, u32 size)
{
    for (i32 i = 0; i < 5; i++) {
        b->buf[at+i] = (u8)((size>>(7*i) & 0x7f) | (i<4 ? 0x80 : 0));
    }
}

static void umbegin(UnitMod *b, u32 id)
{
    umbyte(b, id);
    b->sec = b->len;
    for (i32 i = 0; i < 5; i++) {
        umbyte(b, 0);           // a padded size, patched by umend
    }
}

static void umend(UnitMod *b)
{
    umsize(b, b->sec, (u32)(b->len - b->sec - 5));
}

// n of the same few bytes, in a vector section.
static void umvec(UnitMod *b, u32 id, i32 n, char const *entry, i32 len)
{
    umbegin(b, id);
    umu32(b, (u32)n);
    for (i32 i = 0; i < n; i++) {
        for (i32 k = 0; k < len; k++) {
            umbyte(b, (u8)entry[k]);
        }
    }
    umend(b);
}

// A unique ASCII name of one to three bytes for i.
static void umname(UnitMod *b, u32 i)
{
    if (i < 128) {
        umbyte(b, 1);
        umbyte(b, i);
    } else if (i < 128 + 128*128) {
        i -= 128;
        umbyte(b, 2);
        umbyte(b, i & 0x7f);
        umbyte(b, i >> 7);
    } else {
        i -= 128 + 128*128;
        umbyte(b, 3);
        umbyte(b, i & 0x7f);
        umbyte(b, i>>7 & 0x7f);
        umbyte(b, i >> 14);
    }
}

enum {
    SHAPE_TYPES, SHAPE_IMPORTS, SHAPE_EXPORTS, SHAPE_TABLES, SHAPE_GLOBALS,
    SHAPE_ELEMS, SHAPE_DATAS, SHAPE_CUSTOMS, SHAPE_NAMES, SHAPE_ITEMS,
    SHAPE_COUNT
};

// One worst shape for perm (§5.5): n of the smallest entries of a kind.
static UnitMod unitshape(i32 shape, i32 n)
{
    UnitMod b = {};
    b.buf = unitbuf;
    b.cap = countof(unitbuf);
    for (i32 i = 0; i < 8; i++) {
        umbyte(&b, (u8)WASMHDR[i]);
    }
    umvec(&b, 1, shape==SHAPE_TYPES ? n : 1, "\x60\x00\x00", 3);
    if (shape==SHAPE_IMPORTS || shape==SHAPE_EXPORTS || shape==SHAPE_NAMES) {
        umvec(&b, 2, n, "\x00\x00\x00\x00", 4);
    } else if (shape == SHAPE_ITEMS) {
        umvec(&b, 2, 1, "\x00\x00\x00\x00", 4);
    }
    switch (shape) {
    case SHAPE_TABLES:  umvec(&b, 4, n, "\x70\x00\x00", 3);          break;
    case SHAPE_GLOBALS: umvec(&b, 6, n, "\x7f\x00\x41\x00\x0b", 5);  break;
    case SHAPE_ELEMS:   umvec(&b, 9, n, "\x01\x00\x00", 3);          break;
    case SHAPE_DATAS:   umvec(&b, 11, n, "\x01\x00", 2);             break;
    case SHAPE_EXPORTS:
        umbegin(&b, 7);
        umu32(&b, (u32)n);
        for (i32 i = 0; i < n; i++) {
            umname(&b, (u32)i);
            umbyte(&b, 0);
            umbyte(&b, 0);
        }
        umend(&b);
        break;
    case SHAPE_CUSTOMS:
        for (i32 i = 0; i < n; i++) {
            umbyte(&b, 0);
            umbyte(&b, 1);
            umbyte(&b, 0);
        }
        break;
    case SHAPE_NAMES: {
        umbegin(&b, 0);
        umbyte(&b, 4);
        for (i32 i = 0; i < 4; i++) {
            umbyte(&b, (u8)"name"[i]);
        }
        umbyte(&b, 1);
        iz at = b.len;
        for (i32 i = 0; i < 5; i++) {
            umbyte(&b, 0);
        }
        umu32(&b, (u32)n);
        for (i32 i = 0; i < n; i++) {
            umu32(&b, (u32)i);
            umbyte(&b, 0);
        }
        umsize(&b, at, (u32)(b.len - at - 5));
        umend(&b);
    } break;
    case SHAPE_ITEMS:
        umbegin(&b, 9);
        umbyte(&b, 1);
        umbyte(&b, 1);
        umbyte(&b, 0);
        umu32(&b, (u32)n);
        for (i32 i = 0; i < n; i++) {
            umbyte(&b, 0);
        }
        umend(&b);
        break;
    }
    return b;
}

static void unit_permbound()
{
    u32 flags = SWASHM_LOAD_CUSTOM | SWASHM_LOAD_NAMES;
    for (i32 shape = 0; shape < SHAPE_COUNT; shape++) {
        i32           n = shape==SHAPE_TABLES ? SWASHM_MAXTABLES : 40000;
        UnitMod       b = unitshape(shape, n);
        swashm_Arena  p = {unitperm, unitperm + countof(unitperm)};
        swashm_LoadConfig conf = {0, flags};
        swashm_Load   r = swashm_load(&p, swashm_Arena{},
                                      swashm_Str{b.buf, b.len}, &conf);
        expect(b.len < b.cap);
        expect(unitverdict(r, SWASHM_OK, ""));
        iz used = p.beg - unitperm;
        expect(used <= (iz)SWASHM_LOAD_PERM_PER_BYTE*b.len + SWASHM_LOAD_PERM_FIXED);
        swashm_TestWork w = swashm_testwork();
        expect(w.used>0 && w.used<=w.budget/4);
        expect(w.budget == 16*b.len + (1<<20));
    }

    // Tables beyond the limit, where the section could hold them
    UnitMod b = unitshape(SHAPE_TABLES, SWASHM_MAXTABLES+1);
    LIM(unitload((char *)b.buf, b.len), "too many tables");

    // Too many parameters, once they could all be there
    static char params[1+1+3+1001+1];
    iz n = 0;
    params[n++] = 0x01;
    params[n++] = 0x60;
    params[n++] = (char)(0x80 | (1001 & 0x7f));
    params[n++] = (char)(1001 >> 7);
    for (i32 i = 0; i < 1001; i++) {
        params[n++] = 0x7f;
    }
    params[n++] = 0x00;
    LIM(unitmod(0, 0, 1, params, (i32)n, -1), "too many parameters");
    MAL(unitmod(0, 0, 1, params, (i32)n-2, -1),
        "unexpected end of section or function");
    params[3] = (char)(1000 >> 7);
    params[2] = (char)(0x80 | (1000 & 0x7f));
    params[n-2] = 0x01;                     // 1000 params, 1 result: i32
    params[n-1] = 0x7f;
    OK(unitmod(0, 0, 1, params, (i32)n, -1));
}

static void unit_loadoom()
{
    #define RICH \
        SEC(0, "\x01" "a" "xy"), \
        SEC(1, "\x02\x60\x00\x00\x60\x01\x7f\x00"), \
        SEC(2, "\x03" "\x01" "m" "\x01" "f" "\x00\x01" \
               "\x01" "m" "\x01" "t" "\x01\x70\x00\x01" \
               "\x00\x00" "\x03\x7f\x00"), \
        D_MEMORY, \
        SEC(6, "\x01\x7f\x00\x23\x00\x0b"), \
        SEC(7, "\x02" "\x01" "a" "\x00\x00" "\x01" "b" "\x03\x01"), \
        SEC(9, "\x02" "\x00\x41\x00\x0b\x01\x00" "\x01\x00\x01\x00"), \
        SEC(11, "\x02" "\x00\x41\x00\x0b\x01" "z" "\x01\x00"), \
        SEC(0, "\x04" "name" "\x01\x05\x01\x00\x02" "fn")
    u32 flags = SWASHM_LOAD_CUSTOM | SWASHM_LOAD_NAMES;
    OK(MODX(0, flags, RICH));
    i32 k = 1;
    for (; k < 1000; k++) {
        swashm_Test t = {};
        t.failafter = k;
        swashm_testset(&t);
        swashm_Load r = MODX(0, flags, RICH);
        swashm_testset(0);
        if (r.status == SWASHM_OK) {
            break;
        }
        expect(unitverdict(r, SWASHM_OOM, "out of memory"));
    }
    expect(k>20 && k<1000);

    // An empty export section allocates no sort keys, so every injected
    // failure is reported: OOM up to some k, then OK from there on
    b32 loaded = 0;
    for (k = 1; k < 20; k++) {
        swashm_Test t = {};
        t.failafter = k;
        swashm_testset(&t);
        swashm_Load e = MOD(SEC(7, "\x00"), SEC(11, "\x01\x01\x01\xaa"));
        swashm_testset(0);
        loaded |= e.status == SWASHM_OK;
        expect(e.status == (loaded ? SWASHM_OK : SWASHM_OOM));
    }
    expect(loaded);
    swashm_Load r = MODX(0, flags, RICH);
    expect(r.module && r.module->funcnames);
    expect(streq(r.module->funcnames[0], cstr("fn")));

    // Arguments: a missing input, a negative length, an empty perm
    iz           len = unitlen;
    swashm_Arena p   = {unitperm, unitperm + countof(unitperm)};
    r = swashm_load(&p, swashm_Arena{}, swashm_Str{0, 5}, 0);
    expect(r.status==SWASHM_MALFORMED && r.offset==0);
    r = swashm_load(&p, swashm_Arena{}, swashm_Str{unitbuf, -1}, 0);
    expect(r.status==SWASHM_MALFORMED && p.beg==unitperm);
    swashm_Arena inverted = {unitperm+8, unitperm};
    r = swashm_load(&inverted, swashm_Arena{},
                    swashm_Str{(u8 *)WASMHDR, 8}, 0);
    expect(unitverdict(r, SWASHM_OOM, "out of memory"));
    expect(inverted.beg==unitperm+8 && inverted.end==unitperm);
    swashm_Arena small = {unitperm, unitperm + 300};
    r = swashm_load(&small, swashm_Arena{}, swashm_Str{unitbuf, len}, 0);
    expect(r.status==SWASHM_OOM && small.beg==unitperm);
    expect(small.end == unitperm+300);

    // A separate scratch; the module stays in perm
    char scratch[256];
    p = {unitperm, unitperm + countof(unitperm)};
    r = swashm_load(&p, swashm_Arena{scratch, scratch+countof(scratch)},
                    swashm_Str{unitbuf, len}, 0);
    expect(r.status==SWASHM_OK && (byte *)r.module>=unitperm);
    expect(p.beg>unitperm && p.end==unitperm+countof(unitperm));

    // Introspection refuses what isn't a module
    expect(!swashm_importcount(0) && !swashm_exportcount(0));
    expect(!swashm_importinfo(0, 0).type.kind);
    expect(!swashm_exportinfo(0, 0).type.kind);
    expect(!swashm_modulesig(0, 0).nparams);
    expect(swashm_modulesig(r.module, 1).nparams == 1);
    expect(!swashm_modulesig(r.module, 2).params);
    expect(!swashm_modulesig(r.module, -1).params);
    expect(swashm_exportindex(r.module, swashm_Str{0, 3}) == -1);
    swashm_Module fake = {};
    expect(!swashm_importcount(&fake) && swashm_exportindex(&fake,
                                                            cstr("a"))==-1);
}

// Bodies that are decoded but not validated: the reference decodes
// every body before it validates anything, so their malformed bytes
// beat any INVALID.
alignas(16) static byte unitscratch[4<<20];
static u8 unitbig[800000];

static void unit_bodies()
{
    char const *size = "section size mismatch";

    // Entries past what the section holds (minsize 3) are decoded: a
    // size-0 or size-1 entry is malformed, never skipped
    MAL(UNITLOAD(WASMHDR "\x01\x04\x01\x60\x00\x00" "\x03\x03\x02\x00\x00"
                 "\x0a\x05\x02\x02\x00\x0b\x00"),
        "unexpected end of section or function");
    expect(UNITLOAD(WASMHDR "\x01\x04\x01\x60\x00\x00"
                    "\x03\x05\x04\x00\x00\x00\x00"
                    "\x0a\x09\x04\x02\x00\x0b\x02\x00\x0b\x00\x00").status
           == SWASHM_MALFORMED);
    expect(UNITLOAD(WASMHDR "\x01\x04\x01\x60\x00\x00" "\x03\x03\x02\x00\x00"
                    "\x0a\x06\x02\x02\x00\x0b\x01\x00").status
           == SWASHM_MALFORMED);
    // More entries than functions: each still decoded first
    MAL(MOD(T_EMPTY, SEC(3, "\x01\x00"),
            SEC(10, "\x02\x02\x00\x0b\x02\x00\xff")),
        "illegal opcode");

    // An unknown function type leaves bodies unvalidated, not undecoded
    swashm_Load r = UNITLOAD(WASMHDR "\x03\x02\x01\x00"
                             "\x0a\x05\x01\x03\x00\xff\x0b");
    expect(unitverdict(r, SWASHM_MALFORMED, "illegal opcode") && r.func==0);
    MAL(UNITLOAD(WASMHDR "\x03\x02\x01\x00\x0a\x06\x01\x04\x01\x01\x60\x0b"),
        "malformed reference type");
    MAL(UNITLOAD(WASMHDR "\x03\x02\x01\x00"
                 "\x0a\x0c\x01\x0a\x02\xff\xff\xff\xff\x0f\x7f\x01\x7f\x0b"),
        "too many locals");
    MAL(UNITLOAD(WASMHDR "\x03\x02\x01\x00\x0a\x05\x01\x03\x00\x0b\x0b"), size);
    MAL(UNITLOAD(WASMHDR "\x03\x02\x01\x00\x0a\x05\x01\x03\x00\x05\x0b"),
        "END opcode expected");
    INV(UNITLOAD(WASMHDR "\x03\x02\x01\x00\x0a\x04\x01\x02\x00\x0b"),
        "unknown type 0");
    INV(UNITLOAD(WASMHDR "\x03\x02\x01\x00"
                 "\x0a\x0c\x01\x0a\x02\xff\xff\xff\xff\x07\x7f\x01\x7f\x0b"),
        "unknown type 0");                  // no LIMIT on locals here
    INV(UNITLOAD(WASMHDR "\x03\x02\x01\x00"
                 "\x0a\x0b\x01\x09\x00\x02\x40\x04\x40\x05\x0b\x0b\x0b"),
        "unknown type 0");
    MAL(UNITLOAD(WASMHDR "\x03\x02\x01\x00"
                 "\x0a\x09\x01\x07\x00\x02\x40\x05\x0b\x0b\x0b"),
        "END opcode expected");             // else in a block
    MAL(UNITLOAD(WASMHDR "\x03\x02\x01\x00\x05\x03\x01\x00\x01"
                 "\x0a\x0a\x01\x08\x00\x41\x00\xfc\x09\x00\x0b"),
        "data count section required");

    // An INVALID body's later bytes are decoded too
    MAL(MOD(T_EMPTY, SEC(3, "\x01\x00"), SEC(10, "\x01\x04\x00\x1a\xff\x0b")),
        "illegal opcode");
    MAL(MOD(SEC(1, "\x01\x60\x00\x01\x7f"), SEC(3, "\x01\x00"),
            SEC(10, "\x01\x05\x00\x42\x00\x0b\x0b")), size);
    INV(MOD(T_EMPTY, SEC(3, "\x01\x00"), SEC(10, "\x01\x04\x00\x1a\x01\x0b")),
        "type mismatch");

    // A body cut short by the module's end is malformed, valid or not
    MAL(UNITLOAD(WASMHDR "\x01\x05\x01\x60\x00\x01\x7f" "\x03\x02\x01\x00"
                 "\x0a\x06\x01\x05\x00\x42\x00\x0b"), size);
    MAL(UNITLOAD(WASMHDR "\x01\x05\x01\x60\x00\x01\x7f" "\x03\x02\x01\x00"
                 "\x0a\x06\x01\x05\x00\x41\x00\x0b"), size);
    MAL(UNITLOAD(WASMHDR "\x01\x05\x01\x60\x00\x01\x7f" "\x03\x02\x01\x00"
                 "\x0a\x05\x01\x04\x00\x42\x00"),
        "unexpected end of section or function");

    // A body past its section's end is decoded only, without scratch:
    // the scratch bound counts bodies cut at the section's end, here
    // none, so 4 MiB must do for 250,000 nested blocks
    UnitMod b = {unitbig, 0, countof(unitbig), 0};
    i32     n = 250000;
    for (i32 i = 0; i < 8; i++) {
        umbyte(&b, (u8)WASMHDR[i]);
    }
    umvec(&b, 1, 1, "\x60\x00\x00", 3);
    umvec(&b, 3, 1, "\x00", 1);
    u32 blen = 1 + 3*(u32)n + 1;
    umbyte(&b, 10);
    umbyte(&b, 4);                          // the count and the body's size
    umbyte(&b, 1);
    umu32(&b, blen);
    umbyte(&b, 0);
    for (i32 i = 0; i < n; i++) {
        umbyte(&b, 0x02);
        umbyte(&b, 0x40);
    }
    for (i32 i = 0; i <= n; i++) {
        umbyte(&b, 0x0b);
    }
    expect(b.len < b.cap);
    swashm_Arena p = {unitperm, unitperm + countof(unitperm)};
    swashm_Arena s = {unitscratch, unitscratch + countof(unitscratch)};
    r = swashm_load(&p, s, swashm_Str{b.buf, b.len}, 0);
    expect(unitverdict(r, SWASHM_MALFORMED, size));
}

// module.cpp under FUNCREFS (M9): 3.0's types in imports, tables,
// globals, segments and constant expressions; table initializers; 3.0's
// check order; bodies decoded only.
static void unit_funcrefs()
{
    u32 f3  = SWASHM_F_V2 | SWASHM_F_TAILCALL | SWASHM_F_EXTCONST |
              SWASHM_F_MULTIMEMORY | SWASHM_F_MEMORY64 | SWASHM_F_FUNCREFS;
    u32 f2x = f3 & ~(u32)SWASHM_F_FUNCREFS;     // M7's: 2.0's order
    char const *mis = "type mismatch";
    char const *req = "constant expression required";

    // Imports: concrete types must exist; checked left to right
    INV(MODX(f3, 0, T_EMPTY, SEC(2, "\x01\x01" "m" "\x01" "t"
                                    "\x01\x63\x05\x00\x00")),
        "unknown type 5");
    INV(MODX(f3, 0, T_EMPTY, SEC(2, "\x01\x01" "m" "\x01" "t"
                                    "\x01\x63\x05\x01\x02\x01")),
        "unknown type 5");                  // before the limits
    INV(MODX(f3, 0, T_EMPTY, SEC(2, "\x01\x01" "m" "\x01" "g"
                                    "\x03\x64\x07\x00")),
        "unknown type 7");
    swashm_Load r = MODX(f3, 0, T_EMPTY,
        SEC(2, "\x02\x01" "m" "\x01" "g" "\x03\x64\x00\x00"
                    "\x01" "m" "\x01" "t" "\x01\x64\x70\x00\x00"));
    expect(unitverdict(r, SWASHM_OK, ""));
    if (r.module) {
        expect(r.module->globals[0].type == vtref(0, 0));
        expect(r.module->tables[0].type == HT_FUNC);
    }
    static char const two[] = "\x02\x01" "m" "\x01" "f" "\x00\x05"
                            "\x01" "m" "\x01" "g" "\x00\x06";
    INV(MODX(f3, 0, T_EMPTY, SEC(2, two)), "unknown type 5");
    INV(MODX(f2x, 0, T_EMPTY, SEC(2, two)), "unknown type 6");

    // Tables: a non-defaultable element type needs an initializer
    INV(MODX(f3, 0, SEC(4, "\x01\x64\x70\x00\x01")), mis);
    INV(MODX(f3, 0, T_EMPTY, SEC(4, "\x01\x64\x00\x00\x01")), mis);
    OK(MODX(f3, 0, T_EMPTY, SEC(4, "\x01\x63\x00\x00\x01")));
    INV(MODX(f3, 0, T_EMPTY, SEC(4, "\x01\x63\x05\x01\x02\x01")),
        "unknown type 5");
    r = MODX(f3, 0, T_EMPTY, I_FUNC,
             SEC(4, "\x01\x40\x00\x64\x00\x00\x01\xd2\x00\x0b"));
    expect(unitverdict(r, SWASHM_OK, ""));
    if (r.module) {
        TableDef *t = r.module->tables;
        expect(t->type==vtref(0, 0) && t->init.len==3 && t->init.beg[0]==0xd2);
    }
    INV(MODX(f3, 0, T_EMPTY, I_FUNC,
             SEC(4, "\x01\x40\x00\x64\x00\x00\x01\xd0\x00\x0b")), mis);
    OK(MODX(f3, 0, T_EMPTY, I_FUNC,
            SEC(4, "\x01\x40\x00\x64\x70\x00\x01\xd2\x00\x0b")));
    OK(MODX(SWASHM_F_V2 | SWASHM_F_FUNCREFS, 0, T_EMPTY, I_FUNC,
            SEC(4, "\x01\x40\x00\x64\x70\x00\x01\xd2\x00\x0b")));
    MAL(MODX(SWASHM_F_V2, 0, T_EMPTY, I_FUNC,
             SEC(4, "\x01\x40\x00\x70\x00\x01\xd2\x00\x0b")),
        "malformed reference type");
    INV(MODX(f3, 0, SEC(4, "\x01\x40\x00\x70\x00\x01\xd0\x07\x0b")),
        "unknown type 7");
    MAL(MODX(f3, 0, SEC(4, "\x01\x40\x00\x70\x00\x01\xd0\x7a\x0b")),
        "malformed reference type");        // the plain form's error
    MAL(MODX(f3, 0, SEC(4, "\x01\x64\x7a\x00\x01")),
        "malformed heap type");

    // Globals: types, ref.func typed by its function, subtyping
    INV(MODX(f3, 0, T_EMPTY, SEC(6, "\x01\x63\x03\x00\xd0\x70\x0b")),
        "unknown type 3");
    INV(MODX(f3, 0, T_EMPTY, SEC(6, "\x01\x63\x00\x00\xd0\x03\x0b")),
        "unknown type 3");
    OK(MODX(f3, 0, T_EMPTY, I_FUNC, SEC(6, "\x01\x64\x00\x00\xd2\x00\x0b")));
    OK(MODX(f3, 0, T_EMPTY, I_FUNC, SEC(6, "\x01\x64\x70\x00\xd2\x00\x0b")));
    OK(MODX(f3, 0, T_EMPTY, I_FUNC, SEC(6, "\x01\x70\x00\xd2\x00\x0b")));
    OK(MODX(f3, 0, T_EMPTY, SEC(6, "\x01\x63\x00\x00\xd0\x00\x0b")));
    OK(MODX(f3, 0, T_EMPTY, SEC(6, "\x01\x63\x00\x00\xd0\x73\x0b")));
    INV(MODX(f3, 0, T_EMPTY, SEC(6, "\x01\x64\x00\x00\xd0\x00\x0b")), mis);
    INV(MODX(f3, 0, T_EMPTY, SEC(6, "\x01\x63\x00\x00\xd0\x70\x0b")), mis);
    INV(MODX(f3, 0, T_I32, I_FUNC, SEC(6, "\x01\x64\x01\x00\xd2\x00\x0b")),
        mis);
    static char const subs[] = "\x02\x50\x00\x60\x00\x00"
                                    "\x50\x01\x00\x60\x00\x00";
    static char const imp1[] = "\x01\x01" "m" "\x01" "f" "\x00\x01";
    OK(MODX(f3, 0, SEC(1, subs), SEC(2, imp1),
            SEC(6, "\x01\x64\x00\x00\xd2\x00\x0b")));
    OK(MODX(f3, 0, SEC(1, subs), SEC(2, imp1),
            SEC(6, "\x02\x64\x01\x00\xd2\x00\x0b"
                        "\x63\x00\x00\x23\x00\x0b")));
    INV(MODX(f3, 0, SEC(1, subs), SEC(2, imp1),
             SEC(6, "\x01\x63\x01\x00\x23\x00\x0b")),
        "unknown global 0");                // 2.0's imported globals only
    INV(MODX(f3, 0, SEC(1, subs), SEC(2, "\x01\x01" "m" "\x01" "f" "\x00\x00"),
             SEC(6, "\x01\x64\x01\x00\xd2\x00\x0b")), mis);
    MAL(MODX(f3, 0, SEC(6, "\x01\x70\x00\xd0\x7a\x0b")),
        "malformed heap type");
    LIM(MODX(f3, 0, SEC(6, "\x01\x70\x00\xd0\x6e\x0b")),
        "unsupported feature: gc");
    MAL(MODX(SWASHM_F_V2 | SWASHM_F_FUNCREFS, 0,
             SEC(6, "\x01\x70\x00\x15\x00\x0b")), "illegal opcode");
    INV(MODX(f3, 0, SEC(6, "\x01\x70\x00\x15\x00\x0b")), req);
    INV(MODX(f3, 0, SEC(6, "\x01\x70\x00\x14\x00\x0b")), req);
    INV(MODX(f3, 0, SEC(6, "\x01\x70\x00\xd4\x0b")), req);
    MAL(MODX(f2x, 0, SEC(6, "\x01\x70\x00\x14\x00\x0b")), "illegal opcode");
    MAL(MODX(f2x, 0, SEC(6, "\x01\x70\x00\xd5\x00\x0b")), "illegal opcode");

    // Element segments: kinds 0-3 are (ref func), the type comes first
    static char const seg0[] = "\x01\x00\x41\x00\x0b\x01\x00";
    r = MODX(f3, 0, T_EMPTY, I_FUNC, D_TABLE, SEC(9, seg0));
    expect(unitverdict(r, SWASHM_OK, ""));
    expect(r.module && r.module->elems[0].type==HT_FUNC);
    r = MODX(f2x, 0, T_EMPTY, I_FUNC, D_TABLE, SEC(9, seg0));
    expect(r.module && r.module->elems[0].type==VT_FUNCREF);
    r = MODX(f3, 0, T_EMPTY, I_FUNC, SEC(9, "\x01\x01\x00\x01\x00"));
    expect(r.module && r.module->elems[0].type==HT_FUNC);
    r = MODX(f3, 0, T_EMPTY, I_FUNC, D_TABLE,
             SEC(9, "\x01\x04\x41\x00\x0b\x01\xd0\x70\x0b"));
    expect(r.module && r.module->elems[0].type==VT_FUNCREF);
    INV(MODX(f3, 0, T_EMPTY, I_FUNC, SEC(4, "\x01\x63\x00\x00\x01"),
             SEC(9, seg0)), mis);
    OK(MODX(f3, 0, T_EMPTY, I_FUNC, SEC(4, "\x01\x63\x00\x00\x01"),
            SEC(9, "\x01\x06\x00\x41\x00\x0b\x63\x00\x01\xd2\x00\x0b")));
    INV(MODX(f3, 0, T_EMPTY, SEC(9, "\x01\x05\x63\x09\x01\xd2\x05\x0b")),
        "unknown type 9");
    OK(MODX(f3, 0, T_EMPTY, I_FUNC,
            SEC(9, "\x01\x05\x64\x00\x01\xd2\x00\x0b")));
    INV(MODX(f3, 0, T_EMPTY, I_FUNC,
             SEC(9, "\x01\x05\x64\x00\x01\xd0\x00\x0b")), mis);
    INV(MODX(f3, 0, T_EMPTY, I_FUNC,
             SEC(9, "\x01\x05\x64\x70\x01\xd0\x70\x0b")), mis);
    OK(MODX(f3, 0, T_EMPTY, I_FUNC, SEC(9, "\x01\x05\x70\x01\xd2\x00\x0b")));

    // 3.0's order: data before elements, memories before tables before
    // globals, every export index before the names
    static char const baddata[] = "\x01\x00\x41\x00\x0b\x00";
    INV(MODX(f3, 0, T_EMPTY, I_FUNC, SEC(9, seg0), SEC(11, baddata)),
        "unknown memory 0");
    INV(MODX(f2x, 0, T_EMPTY, I_FUNC, SEC(9, seg0), SEC(11, baddata)),
        "unknown table 0");
    char const *bigmem = "memory size must be at most 2^16 pages (4 GiB) "
                         "for i32";
    char const *minmax = "size minimum must not be greater than maximum";
    INV(MODX(f3, 0, SEC(4, "\x01\x70\x01\x02\x01"),
             SEC(5, "\x01\x00\x80\x80\x08")), bigmem);
    INV(MODX(f2x, 0, SEC(4, "\x01\x70\x01\x02\x01"),
             SEC(5, "\x01\x00\x80\x80\x08")), minmax);
    INV(MODX(f3, 0, SEC(4, "\x01\x70\x01\x02\x01"),
             SEC(6, "\x01\x7f\x00\x42\x00\x0b")), minmax);
    INV(MODX(f2x, 0, SEC(4, "\x01\x70\x01\x02\x01"),
             SEC(6, "\x01\x7f\x00\x42\x00\x0b")), mis);
    static char const dupx[] = "\x03\x01" "a" "\x00\x00" "\x01" "a" "\x00\x00"
                                    "\x01" "b" "\x00\x05";
    INV(MODX(f3, 0, T_EMPTY, I_FUNC, SEC(7, dupx)), "unknown function 5");
    INV(MODX(f2x, 0, T_EMPTY, I_FUNC, SEC(7, dupx)), "duplicate export name");

    // unit_valid's unit_vextconst cases, which pin 2.0's order without
    // FUNCREFS, flipped (design §17, M6's open item)
    INV(MODX(f3, 0, SEC(5, "\x01\x01\x02\x01"),
             SEC(6, "\x01\x7f\x00\x23\x00\x0b")), minmax);
    INV(MODX(f3, 0, SEC(4, "\x01\x70\x01\x02\x01"),
             SEC(5, "\x01\x01\x02\x01")), minmax);
    INV(MODX(f3, 0, SEC(4, "\x01\x70\x00\x01"), D_MEMORY,
             SEC(9, "\x01\x00\x41\x00\x0b\x01\x07"),
             SEC(11, "\x01\x00\x42\x00\x0b\x00")), mis);
    INV(MODX(f3, 0, T_EMPTY, SEC(3, "\x01\x00"),
             SEC(7, "\x03\x01" "a" "\x00\x00\x01" "a" "\x00\x00"
                    "\x01" "b" "\x00\x63"),
             SEC(10, "\x01\x02\x00\x0b")), "unknown function");

    // Bodies only decoded, for an unknown function type, with 3.0's
    // types and instructions
    INV(MODX(f3, 0, T_EMPTY, SEC(3, "\x01\x05"), SEC(10, "\x01\x13"
        "\x01\x01\x63\x00"                  // a (ref null 0) local
        "\x02\x00\xd0\x00\xd4\xd5\x00\x14\x00\x1c\x01\x63\x00\x0b\x0b")),
        "unknown type 5");
    MAL(MODX(f3, 0, T_EMPTY, SEC(3, "\x01\x05"), SEC(10, "\x01\x13"
        "\x01\x01\x63\x00"
        "\x02\x00\xd0\x7a\xd4\xd5\x00\x14\x00\x1c\x01\x63\x00\x0b\x0b")),
        "malformed heap type");
    LIM(MODX(f3, 0, T_EMPTY, SEC(3, "\x01\x05"),
             SEC(10, "\x01\x05\x01\x01\x64\x6e\x0b")),
        "unsupported feature: gc");
    LIM(MODX(f3, 0, T_EMPTY, SEC(3, "\x01\x05"),
             SEC(10, "\x01\x07\x00\x41\x01\xfb\x1c\x1a\x0b")),
        "unsupported feature: gc");
    LIM(MODX(f3, 0, T_EMPTY, SEC(3, "\x01\x05"),
             SEC(10, "\x01\x05\x00\x00\xd3\x1a\x0b")),
        "unsupported feature: gc");
    MAL(MODX(f2x, 0, T_EMPTY, SEC(3, "\x01\x05"),
             SEC(10, "\x01\x05\x00\x00\xd3\x1a\x0b")), "illegal opcode");
    MAL(MODX(f3, 0, T_EMPTY, SEC(3, "\x01\x05"),
             SEC(10, "\x01\x09\x00\x02\x80\x80\x80\x80\x08\x0b\x0b")),
        "integer representation too long");
    INV(MODX(f3, 0, T_EMPTY, SEC(3, "\x01\x05"),
             SEC(10, "\x01\x04\x00\x15\x00\x0b")), "unknown type 5");
    MAL(MODX(SWASHM_F_V2 | SWASHM_F_FUNCREFS, 0, T_EMPTY, SEC(3, "\x01\x05"),
             SEC(10, "\x01\x04\x00\x15\x00\x0b")), "illegal opcode");
    INV(MODX(f3, 0, T_EMPTY, SEC(3, "\x01\x00"),
             SEC(4, "\x01\x63\x05\x00\x00"), SEC(10, "\x01\x02\x00\x0b")),
        "unknown type 5");

}

static void unit_reader()
{
    unit_leb();
    unit_bytes();
    unit_names();
    unit_framing();
    unit_types_section();
    unit_imports();
    unit_definitions();
    unit_segments();
    unit_customs();
    unit_permbound();
    unit_loadoom();
    unit_bodies();
    unit_funcrefs();
}
