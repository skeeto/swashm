// listing.cpp: a module's code as text, for swashm-wasi --dap, and for any
// other debugger that includes wasi.cpp
//
// A listing is a module's functions, imported ones first, an instruction a
// line, indented by its nesting, with the names of the name section. Beside
// the text are each instruction's offset in the binary, as swashm.h's calls
// for debugging take and give it, its length, line and function. To make
// one of a module loaded from wasm with SWASHM_LOAD_DEBUG, and with
// SWASHM_LOAD_NAMES for the functions' names:
//
//   OpMap   *map = newopmap(&a);
//   Names   *nm  = newnames(&a, module, wasm);
//   Listing *l   = newlisting(module, map, wasm, title, nm);
//
// The names refer to wasm and to the module, the listing to neither.
// disasm gives one instruction's text. What a few bytes could make long is
// cut short, names (SHOWMAX), signatures (SIGMAX) and the indent
// (INDENTMAX), so a listing is linear in its module. An import's two names
// and the lists of br_table and try_table are whole.
//
// Included by wasi.cpp, for its types, arenas and strings, before dap.cpp.
//
// This is free and unencumbered software released into the public domain.


// Text growing in one arena

enum : i32 {
    JSON_MAXDEPTH = 64,             // nested arrays and objects
};

struct Out {
    u8    *data;
    iz     len;
    iz     cap;
    Arena *a;                       // to grow in, or 0: fixed
    b32    measure;                 // only count len, writing nothing
    b32    full;                    // it couldn't grow: the rest dropped

    // JSON in it, as dap.cpp writes
    i32    depth;
    b32    key;                     // a key precedes the next value
    u8     comma[JSON_MAXDEPTH];    // a value precedes, at each depth
};

static Out *newout(Arena *a, iz cap)
{
    Out *o  = alloc<Out>(a);
    o->a    = a;
    o->cap  = cap;
    o->data = alloc<u8>(a, cap);
    return o;
}

// Append s. Grows by doubling, in place while it's the arena's last
// allocation, and to what's left there before giving up: full, and
// writing nothing more. A measuring Out counts, up to a cap.
static void put(Out *o, Str s)
{
    if (o->measure) {
        iz max = (iz)((uz)-1 >> 2);
        o->len = s.len>max-o->len ? max : o->len+s.len;
        return;
    } else if (o->full) {
        return;
    } else if (s.len > o->cap-o->len) {
        iz need = o->len + s.len;
        iz cap  = o->cap ? o->cap : 1;
        while (cap < need) {
            cap = cap>(iz)((uz)-1 >> 2) ? need : cap*2;
        }
        Arena *a = o->a;
        if (!a) {
            o->full = 1;
            return;
        } else if ((byte *)(o->data+o->cap) == a->beg) {
            iz room = a->end - a->beg;
            iz more = cap-o->cap<room ? cap-o->cap : need-o->cap;
            if (more >= room) {     // alloc's rule: room to spare
                o->full = 1;
                return;
            }
            alloc<u8>(a, more);     // contiguous: u8 needs no padding
            o->cap += more;
        } else if (fits<u8>(a, cap)) {
            u8 *data = alloc<u8>(a, cap);
            copybytes(data, o->data, o->len);
            o->data = data;
            o->cap  = cap;
        } else {
            o->full = 1;
            return;
        }
    }
    copybytes(o->data+o->len, s.data, s.len);
    o->len += s.len;
}

static void putbyte(Out *o, u8 c)
{
    put(o, {&c, 1});
}

static void putu64(Out *o, u64 x)
{
    u8  tmp[24];
    u8 *end = tmp + countof(tmp);
    u8 *p   = end;
    do {
        *--p = (u8)('0' + x%10);
    } while (x /= 10);
    put(o, {p, end - p});
}

static void puti64(Out *o, i64 x)
{
    if (x < 0) {
        putbyte(o, '-');
    }
    putu64(o, x<0 ? -(u64)x : (u64)x);
}

// 0x and digits hex digits, at least, more if x needs them
static void puthex(Out *o, u64 x, i32 digits)
{
    u8  tmp[16];
    i32 n = 0;
    do {
        tmp[n++] = (u8)"0123456789abcdef"[x & 15];
        x >>= 4;
    } while (x || n<digits);
    put(o, "0x");
    while (n) {
        putbyte(o, tmp[--n]);
    }
}

static Str outstr(Out *o)
{
    return {o->data, o->len};
}

// Length of the well-formed UTF-8 sequence at s[i] (RFC 3629: shortest
// form, no surrogates, at most U+10FFFF), or 0.
static iz utf8seq(Str s, iz i)
{
    u8 c  = s[i];
    iz n  = 0;
    u8 lo = 0x80;                   // range of the second byte
    u8 hi = 0xbf;
    if (c < 0x80) {
        return 1;
    } else if (c>=0xc2 && c<=0xdf) {
        n = 2;
    } else if (c == 0xe0) {
        n = 3; lo = 0xa0;
    } else if (c>=0xe1 && c<=0xef) {
        n = 3; hi = c==0xed ? 0x9f : 0xbf;
    } else if (c == 0xf0) {
        n = 4; lo = 0x90;
    } else if (c>=0xf1 && c<=0xf3) {
        n = 4;
    } else if (c == 0xf4) {
        n = 4; hi = 0x8f;
    } else {
        return 0;
    }
    if (n > s.len-i) {
        return 0;
    }
    for (iz k = 1; k < n; k++) {
        u8 b = s[i+k];
        if (b<lo || b>hi) {
            return 0;
        }
        lo = 0x80;
        hi = 0xbf;
    }
    return n;
}

// A JSON string's body: invalid UTF-8 as U+FFFD, controls escaped
static void putesc(Out *o, Str s)
{
    for (iz i = 0; i < s.len;) {
        u8 c = s[i];
        iz n = utf8seq(s, i);
        if (!n) {
            put(o, "\xef\xbf\xbd");
            i++;
        } else if (c=='"' || c=='\\') {
            putbyte(o, '\\');
            putbyte(o, c);
            i++;
        } else if (c == '\n') {
            put(o, "\\n");
            i++;
        } else if (c == '\t') {
            put(o, "\\t");
            i++;
        } else if (c == '\r') {
            put(o, "\\r");
            i++;
        } else if (c < 0x20 || c == 0x7f) {
            put(o, "\\u00");
            putbyte(o, (u8)"0123456789abcdef"[c>>4]);
            putbyte(o, (u8)"0123456789abcdef"[c&15]);
            i++;
        } else {
            put(o, {s.data+i, n});
            i += n;
        }
    }
}


// Floats as decimal text, for display only: 9 significant digits for
// f32, 15 for f64, shortest of them and of exponent form. The platform
// layers have no C library to lean on, and every layer must print the
// same; values carry their exact bits beside. A NaN shows its payload, as
// the text format writes it, unless it's the canonical one. Returns
// whether the text is known to read back as the same bits: for f32, whose
// digits are enough, always.
static b32 putfloat(Out *o, u64 bits, b32 f32)
{
    i32 digits = f32 ? 9 : 15;
    i32 frac   = f32 ? 23 : 52;     // the fraction's bits
    u64 max    = f32 ? 0xff : 0x7ff;
    b32 neg    = bits >> (f32 ? 31 : 63) & 1;
    u64 exp    = bits >> frac & max;
    u64 mant   = bits & (((u64)1<<frac) - 1);
    if (exp == max) {
        put(o, neg ? Str("-") : Str(""));
        put(o, mant ? Str("nan") : Str("inf"));
        if (mant && mant!=(u64)1<<(frac-1)) {
            putbyte(o, ':');
            puthex(o, mant, 1);
        }
        return 1;
    }
    double x;
    if (f32) {
        u32   b = (u32)bits & 0x7fffffff;
        float f;
        __builtin_memcpy(&f, &b, 4);
        x = (double)f;
    } else {
        u64 b = bits & ~((u64)1 << 63);
        __builtin_memcpy(&x, &b, 8);
    }
    if (neg) {
        putbyte(o, '-');
    }
    if (x == 0) {
        putbyte(o, '0');
        return 1;
    }

    // Scale into [1, 10), then take the digits and round the last
    double value = x;
    i32    e10   = 0;
    while (x >= 1e16) { x /= 1e16; e10 += 16; }
    while (x >= 10)   { x /= 10;   e10 += 1;  }
    while (x < 1e-16) { x *= 1e16; e10 -= 16; }
    while (x < 1)     { x *= 10;   e10 -= 1;  }
    u8 d[20];
    for (i32 i = 0; i <= digits; i++) {
        i32 v = (i32)x;
        v     = v>9 ? 9 : v;
        d[i]  = (u8)v;
        x     = (x - v) * 10;
    }
    if (d[digits] >= 5) {
        i32 i = digits - 1;
        for (; i>=0 && d[i]==9; i--) {
            d[i] = 0;
        }
        if (i < 0) {
            d[0] = 1;
            e10++;
        } else {
            d[i]++;
        }
    }
    i32 n = digits;
    while (n>1 && !d[n-1]) {
        n--;
    }

    // Read it back where that takes one rounding: the digits as an integer
    // and powers of ten up to 1e22 are exact
    b32 same = f32;
    i32 k    = e10 - (n - 1);
    if (k>=-22 && k<=22) {
        u64    m = 0;
        double p = 1;
        for (i32 i = 0; i < n; i++) {
            m = m*10 + d[i];
        }
        for (i32 i = k<0 ? -k : k; i > 0; i--) {
            p *= 10;
        }
        same |= (k<0 ? (double)m/p : (double)m*p) == value;
    }

    if (e10>=-5 && e10<digits) {
        if (e10 < 0) {
            put(o, "0.");
            for (i32 i = -1; i > e10; i--) {
                putbyte(o, '0');
            }
            for (i32 i = 0; i < n; i++) {
                putbyte(o, (u8)('0' + d[i]));
            }
        } else {
            for (i32 i = 0; i <= e10; i++) {
                putbyte(o, (u8)('0' + (i<n ? d[i] : 0)));
            }
            if (n > e10+1) {
                putbyte(o, '.');
                for (i32 i = e10+1; i < n; i++) {
                    putbyte(o, (u8)('0' + d[i]));
                }
            }
        }
        return same;
    }
    putbyte(o, (u8)('0' + d[0]));
    if (n > 1) {
        putbyte(o, '.');
        for (i32 i = 1; i < n; i++) {
            putbyte(o, (u8)('0' + d[i]));
        }
    }
    putbyte(o, 'e');
    putbyte(o, e10<0 ? '-' : '+');
    putu64(o, (u64)(e10<0 ? -e10 : e10));
    return same;
}


// The listing: the module's code as text, a line per instruction, with
// the validator's own opcode table (src/wasmops.inc) as its data

enum : u8 {                         // immediates, as src/defs.cpp's IMM_*
    DI_NONE, DI_BLOCKTYPE, DI_LABEL, DI_BRTABLE, DI_FUNC, DI_TYPE,
    DI_CALLI, DI_SELECTT, DI_LOCAL, DI_GLOBAL, DI_TABLE,
    DI_MEMARG0, DI_MEMARG1, DI_MEMARG2, DI_MEMARG3, DI_MEMARG4,
    DI_MEMIDX, DI_I32, DI_I64, DI_F32, DI_F64, DI_REFTYPE, DI_MEMINIT,
    DI_DATA, DI_MEMCOPY, DI_MEMFILL, DI_TABLEINIT, DI_ELEM, DI_TABLECOPY,
    DI_V128, DI_SHUFFLE, DI_LANE16, DI_LANE8, DI_LANE4, DI_LANE2,
    DI_MEMLANE0, DI_MEMLANE1, DI_MEMLANE2, DI_MEMLANE3, DI_TAG,
    DI_TRYTABLE, DI_FIELD, DI_TYPENUM, DI_TYPEDATA, DI_TYPEELEM,
    DI_TYPETYPE, DI_HEAPTYPE, DI_BRCAST,
};

struct OpRow {
    u8          prefix;
    u32         code;
    Str         text;               // sized here: a loop would be strlen
    u8          imm;
};

static OpRow const oprows[] = {
#define WASMOP(NAME, PREFIX, CODE, TEXT, IMM, SIG, FEATURE, IROP, IMMOP, \
               CLASS) {PREFIX, CODE, TEXT, DI_##IMM},
#include "../src/wasmops.inc"
#undef WASMOP
};

enum : u32 {
    OPMAP = 512,                    // codes below this per prefix: all
};

// An index into oprows for each prefix (none, 0xfb, 0xfc, 0xfd) and code
// below OPMAP, plus 1; 0 for none.
struct OpMap {
    u16 rows[4][OPMAP];
};

static i32 prefixslot(u8 prefix)
{
    switch (prefix) {
    case 0:    return 0;
    case 0xfb: return 1;
    case 0xfc: return 2;
    case 0xfd: return 3;
    }
    return -1;
}

static OpMap *newopmap(Arena *a)
{
    OpMap *m = alloc<OpMap>(a);
    for (iz i = 0; i < countof(oprows); i++) {
        i32 s = prefixslot(oprows[i].prefix);
        if (s>=0 && oprows[i].code<OPMAP) {
            m->rows[s][oprows[i].code] = (u16)(i + 1);
        }
    }
    return m;
}

struct Rd {
    Str s;
    iz  at;
    b32 bad;
};

static u8 rdbyte(Rd *r)
{
    if (r->at >= r->s.len) {
        r->bad = 1;
        return 0;
    }
    return r->s[r->at++];
}

static u64 rduleb(Rd *r)
{
    u64 v = 0;
    for (i32 shift = 0; shift < 70; shift += 7) {
        u8 b = rdbyte(r);
        if (shift < 64) {
            v |= (u64)(b & 0x7f) << shift;
        }
        if (!(b & 0x80)) {
            return v;
        }
    }
    r->bad = 1;
    return 0;
}

static i64 rdsleb(Rd *r)
{
    u64 v     = 0;
    i32 shift = 0;
    u8  b     = 0;
    do {
        b = rdbyte(r);
        if (shift < 64) {
            v |= (u64)(b & 0x7f) << shift;
        }
        shift += 7;
    } while (b&0x80 && shift<70);
    if (shift<64 && b&0x40) {
        v |= ~(u64)0 << shift;
    }
    return (i64)v;
}

// An abstract heap type's name by its code, or null data.
static Str heapname(u8 code)
{
    switch (code) {
    case 0x70: return "func";
    case 0x6f: return "extern";
    case 0x69: return "exn";
    case 0x6e: return "any";
    case 0x6d: return "eq";
    case 0x6c: return "i31";
    case 0x6b: return "struct";
    case 0x6a: return "array";
    case 0x71: return "none";
    case 0x72: return "noextern";
    case 0x73: return "nofunc";
    case 0x74: return "noexn";
    }
    return {};
}

static void putheap(Out *o, i64 ht)
{
    Str name = ht<0 ? heapname((u8)(ht & 0x7f)) : Str{};
    if (name.data) {
        put(o, name);
    } else {
        puti64(o, ht);
    }
}

// A nullable reference to the heap type of this code, by its short name:
// the bottom types' are not made from theirs.
static void putnullable(Out *o, u8 code)
{
    Str name = heapname(code);
    switch (code) {
    case 0x71: put(o, "nullref");       return;
    case 0x72: put(o, "nullexternref"); return;
    case 0x73: put(o, "nullfuncref");   return;
    case 0x74: put(o, "nullexnref");    return;
    }
    put(o, name.data ? name       : Str("?"));
    put(o, name.data ? Str("ref") : Str(""));
}

// A binary value type: a code, or 0x63/0x64 and a heap type.
static void putvaltype(Out *o, Rd *r)
{
    u8 b = rdbyte(r);
    switch (b) {
    case 0x7f: put(o, "i32");  return;
    case 0x7e: put(o, "i64");  return;
    case 0x7d: put(o, "f32");  return;
    case 0x7c: put(o, "f64");  return;
    case 0x7b: put(o, "v128"); return;
    case 0x63:
    case 0x64:
        put(o, b==0x63 ? Str("(ref null ") : Str("(ref "));
        putheap(o, rdsleb(r));
        putbyte(o, ')');
        return;
    }
    putnullable(o, b);
}

static void putblocktype(Out *o, Rd *r)
{
    if (r->at >= r->s.len) {
        r->bad = 1;
        return;
    }
    u8 b = r->s[r->at];
    if (b == 0x40) {
        r->at++;
    } else if (!(b&0x80) && b&0x40) {
        put(o, " (result ");
        putvaltype(o, r);
        putbyte(o, ')');
    } else {
        put(o, " (type ");
        puti64(o, rdsleb(r));
        putbyte(o, ')');
    }
}

// A type of the API's (swashm_Type)
static void puttype(Out *o, swashm_Type t)
{
    b32 nonnull = !!(t & SWASHM_NONNULL);
    if (t & SWASHM_CONCRETE) {
        put(o, nonnull ? Str("(ref ") : Str("(ref null "));
        putu64(o, t >> 32);
        putbyte(o, ')');
        return;
    }
    u8 code = (u8)t;
    switch (code) {
    case SWASHM_I32:  put(o, "i32");  return;
    case SWASHM_I64:  put(o, "i64");  return;
    case SWASHM_F32:  put(o, "f32");  return;
    case SWASHM_F64:  put(o, "f64");  return;
    case SWASHM_V128: put(o, "v128"); return;
    }
    if (nonnull) {
        put(o, "(ref ");
        putheap(o, (i64)code - 0x80);
        putbyte(o, ')');
    } else {
        putnullable(o, code);
    }
}

enum : iz {
    SIGMAX = 1<<7,                  // bytes of parameters shown, and of
};                                  //   results, then "..."

// A signature's parameters or results, cut short: an import takes a few
// bytes of a module, and its type, shared, may have a thousand of each.
static void puttypes(Out *o, Str what, swashm_Type *types, i32 n)
{
    iz end = o->len + SIGMAX;
    for (i32 i = 0; i < n; i++) {
        if (o->len > end) {
            put(o, " ...");
            break;
        }
        put(o, i ? Str(" ") : what);
        puttype(o, types[i]);
    }
    put(o, n ? Str(")") : Str(""));
}

static void putsig(Out *o, swashm_Signature sig)
{
    puttypes(o, " (param ",  sig.params,  sig.nparams);
    puttypes(o, " (result ", sig.results, sig.nresults);
}

static void putmemarg(Out *o, Rd *r, u32 natural)
{
    u32 align = (u32)rduleb(r);
    u64 mem   = 0;
    if (align & 0x40) {             // multiple memories: an index follows
        align &= ~0x40u;
        mem    = rduleb(r);
    }
    u64 offset = rduleb(r);
    if (mem) {
        putbyte(o, ' ');
        putu64(o, mem);
    }
    if (offset) {
        put(o, " offset=");
        putu64(o, offset);
    }
    if (align != natural) {
        put(o, " align=");
        putu64(o, align<32 ? (u64)1<<align : 0);
    }
}

// Names from the name section, beyond the API's function names
struct NameMap {                    // ascending indexes, as the section's
    u32 *idx;
    Str *name;
    i64  n;
};

struct Names {
    Str     *funcs;                 // by function index, or empty
    Str     *shows;                 //   and as shown: showname's
    iz       nfuncs;
    iz       nimports;              // functions imported, first
    NameMap *locals;                // by function index
    NameMap  globals;
};

static Str namein(NameMap *m, u32 idx)
{
    for (i64 lo = 0, hi = m->n; lo < hi;) {
        i64 mid = lo + (hi - lo)/2;
        if (m->idx[mid] == idx) {
            return m->name[mid];
        } else if (m->idx[mid] < idx) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return {};
}

enum : iz {
    SHOWMAX   = 1<<8,               // a name's bytes shown, then "..."
    INDENTMAX = 32,                 // the listing's nesting shown
};

// A name as shown: controls as ?, and cut at SHOWMAX bytes, on a UTF-8
// boundary, with "...". The name itself when it needs neither.
static Str showname(Arena *a, Str s)
{
    iz cut = s.len;
    if (cut > SHOWMAX) {
        for (cut = SHOWMAX; cut && (s[cut]&0xc0)==0x80; cut--) {}
    }
    b32 clean = cut == s.len;
    for (iz i = 0; clean && i<s.len; i++) {
        clean = s[i]>=0x20 && s[i]!=0x7f;
    }
    if (clean) {
        return s;
    }
    Str r = {alloc<u8>(a, cut+3), cut};
    for (iz i = 0; i < cut; i++) {
        r[i] = s[i]<0x20 || s[i]==0x7f ? '?' : s[i];
    }
    if (cut < s.len) {
        copybytes(r.data+cut, (u8 *)"...", 3);
        r.len += 3;
    }
    return r;
}

static Str rdname(Rd *r)
{
    u64 len = rduleb(r);
    if (r->bad || len>(u64)(r->s.len-r->at)) {
        r->bad = 1;
        return {};
    }
    Str s = {r->s.data+r->at, (iz)len};
    r->at += (iz)len;
    return s;
}

static NameMap rdnamemap(Arena *a, Rd *r)
{
    NameMap m = {};
    u64     n = rduleb(r);
    if (r->bad || n>(u64)(r->s.len-r->at)) {
        r->bad = 1;
        return m;
    }
    m.idx  = alloc<u32>(a, (iz)n);
    m.name = alloc<Str>(a, (iz)n);
    for (; m.n<(i64)n && !r->bad; m.n++) {
        m.idx[m.n]  = (u32)rduleb(r);
        m.name[m.n] = showname(a, rdname(r));
    }
    m.n -= r->bad;
    return m;
}

// Local and global names from the name section of wasm, if any.
static void parsenames(Arena *a, Str wasm, Names *nm)
{
    nm->locals = alloc<NameMap>(a, nm->nfuncs);
    Rd r = {wasm, 8, 0};
    while (!r.bad && r.at<wasm.len) {
        u8  id   = rdbyte(&r);
        u64 size = rduleb(&r);
        if (r.bad || size>(u64)(wasm.len-r.at)) {
            return;
        }
        Rd  sec  = {{wasm.data, r.at+(iz)size}, r.at, 0};
        r.at    += (iz)size;
        if (id!=0 || !(rdname(&sec) == Str("name"))) {
            continue;
        }
        while (!sec.bad && sec.at<sec.s.len) {
            u8  sub = rdbyte(&sec);
            u64 len = rduleb(&sec);
            if (sec.bad || len>(u64)(sec.s.len-sec.at)) {
                return;
            }
            Rd body = {{sec.s.data, sec.at+(iz)len}, sec.at, 0};
            sec.at += (iz)len;
            if (sub == 2) {         // locals: a name map per function
                u64 n = rduleb(&body);
                for (u64 i = 0; i<n && !body.bad; i++) {
                    u64     f = rduleb(&body);
                    NameMap m = rdnamemap(a, &body);
                    if (f < (u64)nm->nfuncs) {
                        nm->locals[f] = m;
                    }
                }
            } else if (sub == 7) {  // globals
                nm->globals = rdnamemap(a, &body);
            }
        }
        return;
    }
}

// $name, or the index
static void putref(Out *o, Str name, u64 idx)
{
    if (name.len) {
        putbyte(o, '$');
        put(o, name);
    } else {
        putu64(o, idx);
    }
}

struct Shape {
    iz  len;                        // bytes, 0 if it didn't decode
    i32 nest;                       // 1 opens a block, 2 else, 3 end
};

// Text of the instruction at code[at], appended to o.
static Shape disasm(Out *o, OpMap *map, Names *nm, iz func, Str code,
                    iz at)
{
    Shape sh = {};
    Rd  r     = {code, at, 0};
    u8  first = rdbyte(&r);
    i32 slot  = prefixslot(first);
    u32 op    = first;
    if (slot > 0) {
        u64 v = rduleb(&r);
        op    = v<OPMAP ? (u32)v : OPMAP;
    } else {
        slot = 0;
    }
    i32 row = op<OPMAP ? map->rows[slot][op] - 1 : -1;
    if (r.bad || row<0) {
        put(o, "??");
        return sh;
    }
    OpRow *p = (OpRow *)oprows + row;
    Str text = p->text;
    put(o, text);
    if (!slot) {
        switch (op) {
        case 0x02: case 0x03: case 0x04: case 0x1f: sh.nest = 1; break;
        case 0x05:                                   sh.nest = 2; break;
        case 0x0b:                                   sh.nest = 3; break;
        }
    }

    switch (p->imm) {
    case DI_NONE:
        break;
    case DI_BLOCKTYPE:
        putblocktype(o, &r);
        break;
    case DI_TRYTABLE: {
        putblocktype(o, &r);
        u64 n = rduleb(&r);
        for (u64 i = 0; i<n && !r.bad; i++) {
            u8 kind = rdbyte(&r);
            put(o, kind==0 ? Str(" (catch ")     :
                   kind==1 ? Str(" (catch_ref ") :
                   kind==2 ? Str(" (catch_all ") : Str(" (catch_all_ref "));
            if (kind < 2) {
                putu64(o, rduleb(&r));
                putbyte(o, ' ');
            }
            putu64(o, rduleb(&r));
            putbyte(o, ')');
        }
    } break;
    case DI_BRTABLE: {
        u64 n = rduleb(&r);
        for (u64 i = 0; i<=n && !r.bad; i++) {
            putbyte(o, ' ');
            putu64(o, rduleb(&r));
        }
    } break;
    case DI_FUNC: {
        u64 f = rduleb(&r);
        putbyte(o, ' ');
        putref(o, f<(u64)nm->nfuncs ? nm->shows[f] : Str{}, f);
    } break;
    case DI_CALLI: {                // the table first, as in the text
        u64 type  = rduleb(&r);
        u64 table = rduleb(&r);
        if (table) {
            putbyte(o, ' ');
            putu64(o, table);
        }
        put(o, " (type ");
        putu64(o, type);
        putbyte(o, ')');
    } break;
    case DI_SELECTT: {
        u64 n = rduleb(&r);
        put(o, " (result");
        for (u64 i = 0; i<n && !r.bad; i++) {
            putbyte(o, ' ');
            putvaltype(o, &r);
        }
        putbyte(o, ')');
    } break;
    case DI_LOCAL: {
        u64 i = rduleb(&r);
        putbyte(o, ' ');
        putref(o, func>=0 && func<nm->nfuncs ?
                  namein(nm->locals+func, (u32)i) : Str{}, i);
    } break;
    case DI_GLOBAL: {
        u64 i = rduleb(&r);
        putbyte(o, ' ');
        putref(o, namein(&nm->globals, (u32)i), i);
    } break;
    case DI_LABEL: case DI_TYPE: case DI_TABLE:
    case DI_MEMIDX: case DI_DATA: case DI_ELEM:
    case DI_MEMFILL: case DI_TAG:
        putbyte(o, ' ');
        putu64(o, rduleb(&r));
        break;
    case DI_MEMINIT:
    case DI_TABLEINIT: {            // the memory or table first, likewise
        u64 segment = rduleb(&r);
        putbyte(o, ' ');
        putu64(o, rduleb(&r));
        putbyte(o, ' ');
        putu64(o, segment);
    } break;
    case DI_MEMCOPY: case DI_TABLECOPY: case DI_FIELD: case DI_TYPENUM:
    case DI_TYPEDATA: case DI_TYPEELEM: case DI_TYPETYPE:
        putbyte(o, ' ');
        putu64(o, rduleb(&r));
        putbyte(o, ' ');
        putu64(o, rduleb(&r));
        break;
    case DI_MEMARG0: case DI_MEMARG1: case DI_MEMARG2: case DI_MEMARG3:
    case DI_MEMARG4:
        putmemarg(o, &r, (u32)(p->imm - DI_MEMARG0));
        break;
    case DI_MEMLANE0: case DI_MEMLANE1: case DI_MEMLANE2: case DI_MEMLANE3:
        putmemarg(o, &r, (u32)(p->imm - DI_MEMLANE0));
        putbyte(o, ' ');
        putu64(o, rdbyte(&r));
        break;
    case DI_LANE16: case DI_LANE8: case DI_LANE4: case DI_LANE2:
        putbyte(o, ' ');
        putu64(o, rdbyte(&r));
        break;
    case DI_I32:
    case DI_I64:
        putbyte(o, ' ');
        puti64(o, rdsleb(&r));
        break;
    case DI_F32:
    case DI_F64: {
        i32 n    = p->imm==DI_F32 ? 4 : 8;
        u64 bits = 0;
        for (i32 i = 0; i < n; i++) {
            bits |= (u64)rdbyte(&r) << 8*i;
        }
        putbyte(o, ' ');
        if (!putfloat(o, bits, n==4)) {
            put(o, " (;");
            puthex(o, bits, 16);
            put(o, ";)");
        }
    } break;
    case DI_V128:
        put(o, " i32x4");
        for (i32 i = 0; i < 4; i++) {
            u32 lane = 0;
            for (i32 k = 0; k < 4; k++) {
                lane |= (u32)rdbyte(&r) << 8*k;
            }
            putbyte(o, ' ');
            puthex(o, lane, 8);
        }
        break;
    case DI_SHUFFLE:
        for (i32 i = 0; i < 16; i++) {
            putbyte(o, ' ');
            putu64(o, rdbyte(&r));
        }
        break;
    case DI_REFTYPE:
        putbyte(o, ' ');
        putheap(o, rdsleb(&r));
        break;
    case DI_HEAPTYPE:               // two opcodes of one name: the odd
        put(o, op&1 ? Str(" (ref null ") : Str(" (ref "));  // takes null
        putheap(o, rdsleb(&r));
        putbyte(o, ')');
        break;
    case DI_BRCAST: {
        u8 flags = rdbyte(&r);
        putbyte(o, ' ');
        putu64(o, rduleb(&r));
        for (i32 i = 0; i < 2; i++) {
            put(o, flags>>i & 1 ? Str(" (ref null ") : Str(" (ref "));
            putheap(o, rdsleb(&r));
            putbyte(o, ')');
        }
    } break;
    }
    if (!r.bad) {
        sh.len = r.at - at;
    }
    return sh;
}

struct Listing {
    Str *lines;                     // the text of each line
    iz   nlines;
    iz  *ioff;                      // each instruction, in order: offset,
    iz  *iline;                     //   line index (from 0), byte length
    iz  *ilen;                      //   and function
    i32 *ifunc;
    iz   ninsts;
    Str  text;                      // the whole
    iz   size;                      // the block this begins, for os_free
};

// The names for the listing: each function's by index, the name
// section's (defined), or the import's field name, or empty; locals'
// and globals' from the name section of the module's bytes, wasm. They
// take up to about 50 bytes of the arena for each byte of wasm.
static Names *newnames(Arena *a, swashm_Module *m, Str wasm)
{
    iz ni = 0;
    for (iz i = 0; i < swashm_importcount(m); i++) {
        ni += swashm_importinfo(m, i).type.kind == SWASHM_EXTERN_FUNC;
    }
    iz n = ni;
    while (swashm_debugfunc(m, (i32)n).funcidx >= 0) {
        n++;
    }
    Str *names = alloc<Str>(a, n);
    iz   f     = 0;
    for (iz i = 0; i < swashm_importcount(m); i++) {
        swashm_Port port = swashm_importinfo(m, i);
        if (port.type.kind == SWASHM_EXTERN_FUNC) {
            names[f++] = fromswashm(port.name);
        }
    }
    for (; f < n; f++) {
        names[f] = fromswashm(swashm_debugfunc(m, (i32)f).name);
    }
    Str *shows = alloc<Str>(a, n);
    for (f = 0; f < n; f++) {
        shows[f] = showname(a, names[f]);
    }
    Names *nm    = alloc<Names>(a);
    nm->funcs    = names;
    nm->shows    = shows;
    nm->nfuncs   = n;
    nm->nimports = ni;
    parsenames(a, wasm, nm);
    return nm;
}

// The listing's lines as it's written: each, as it ends, in lines when
// set, counted in n either way.
struct Lines {
    Out *t;
    Str *lines;
    iz   n;
    iz   start;
};

static void endline(Lines *ls, b32 last)
{
    if (ls->lines) {
        Out *t = ls->t;
        ls->lines[ls->n] = {t->data+ls->start, t->len-ls->start};
    }
    ls->n++;
    if (!last) {
        putbyte(ls->t, '\n');
        ls->start = ls->t->len;
    }
}

// Write the listing of m, whose binary is code, with title in a comment on
// its first line, and fill l's arrays if l. Its instructions, counted.
static iz writelisting(Lines *ls, Listing *l, OpMap *map, swashm_Module *m,
                       Str code, Str title, Names *nm)
{
    Out *t = ls->t;
    put(t, ";; ");
    put(t, title);
    for (iz i = 0, f = 0; i < swashm_importcount(m); i++) {
        swashm_Port port = swashm_importinfo(m, i);
        if (port.type.kind != SWASHM_EXTERN_FUNC) {
            continue;
        }
        endline(ls, 0);
        put(t, "(import \"");
        putesc(t, fromswashm(port.module));
        put(t, "\" \"");
        putesc(t, fromswashm(port.name));
        put(t, "\" (func");
        if (nm->shows[f].len) {
            put(t, " $");
            put(t, nm->shows[f]);
        }
        put(t, " (;");
        putu64(t, (u64)f++);
        put(t, ";)");
        putsig(t, port.type.sig);
        put(t, "))");
    }

    iz k = 0;
    for (iz f = nm->nimports; f < nm->nfuncs; f++) {
        swashm_DebugFunc df = swashm_debugfunc(m, (i32)f);
        endline(ls, 0);             // a blank line between functions
        endline(ls, 0);
        put(t, "(func");
        if (nm->shows[f].len) {
            put(t, " $");
            put(t, nm->shows[f]);
        }
        put(t, " (;");
        putu64(t, (u64)f);
        put(t, ";)");
        putsig(t, swashm_modulesig(m, df.typeidx));

        i32 depth = 0;
        for (iz at = df.start; at < df.body+df.size;) {
            Out   probe = {};       // its shape first, for the indent
            probe.measure = 1;
            Shape sh = disasm(&probe, map, nm, f, code, at);
            if (!sh.len) {
                break;
            }
            endline(ls, 0);
            i32 indent = depth<(i32)INDENTMAX ? depth : (i32)INDENTMAX;
            for (i32 i = indent + 1 - (sh.nest>=2); i > 0; i--) {
                put(t, "  ");       // bounded: nesting is quadratic
            }
            disasm(t, map, nm, f, code, at);
            depth += sh.nest==1 ? 1 : sh.nest==3 ? -1 : 0;
            depth  = depth<0 ? 0 : depth;
            if (l) {
                l->ioff[k]  = at;
                l->iline[k] = ls->n;
                l->ilen[k]  = sh.len;
                l->ifunc[k] = (i32)f;
            }
            k++;
            at += sh.len;
        }
        putbyte(t, ')');
    }
    endline(ls, 1);
    return k;
}

// The listing of m, whose binary is code, with title, a line of text, in a
// comment on its first line: measured, then written into a block of its
// own, os_alloc's. Null if that block isn't to be had, or for 64 MiB of
// text or more on a 32-bit host.
static Listing *newlisting(swashm_Module *m, OpMap *map, Str code, Str title,
                           Names *nm)
{
    Out measure = {};
    measure.measure = 1;
    Lines ls = {};
    ls.t = &measure;
    iz ninsts = writelisting(&ls, 0, map, m, code, title, nm);
    iz nlines = ls.n;
    iz len    = measure.len;

    iz max  = (iz)((uz)-1 >> 2);
    iz each = (iz)(sizeof(Str) + 3*sizeof(iz) + sizeof(i32));
    if (len>=max/16 || nlines>max/2/each) {
        return 0;                   // --dap escapes it at 6 bytes a byte
    }
    iz    size = (iz)sizeof(Listing) + (iz)sizeof(Out) + nlines*each +
                 len + 256;
    byte *mem  = os_alloc(size);
    if (!mem) {
        return 0;
    }
    Arena    a = {mem, mem+size};
    Listing *l = alloc<Listing>(&a);
    l->size    = size;
    l->lines   = alloc<Str>(&a, nlines);
    l->ioff    = alloc<iz>(&a, ninsts);
    l->iline   = alloc<iz>(&a, ninsts);
    l->ilen    = alloc<iz>(&a, ninsts);
    l->ifunc   = alloc<i32>(&a, ninsts);
    ls       = {};
    ls.t     = newout(&a, len);
    ls.t->a  = 0;                   // exactly its size: it never grows
    ls.lines = l->lines;
    l->ninsts = writelisting(&ls, l, map, m, code, title, nm);
    l->nlines = ls.n;
    l->text   = outstr(ls.t);
    assert(!ls.t->full && l->ninsts==ninsts && l->nlines==nlines);
    return l;
}

// The instruction at or after offset, or ninsts.
static iz instat(Listing *l, iz offset)
{
    iz lo = 0;
    iz hi = l->ninsts;
    while (lo < hi) {
        iz mid = lo + (hi - lo)/2;
        if (l->ioff[mid] < offset) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo;
}

// The line index of the instruction at offset, or -1.
static iz lineof(Listing *l, iz offset)
{
    iz i = instat(l, offset);
    return i<l->ninsts && l->ioff[i]==offset ? l->iline[i] : -1;
}
