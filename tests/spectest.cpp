// spectest.cpp: the spec test runner (§9.2), on the public API
//
// Runs the JSON scripts that wabt's wast2json makes from the spec
// suite's .wast files (TE §2) against swashm, through swashm.h alone,
// plus swashm_test.h in the test build (swashm-spectest-test, linked to
// swashm-testlib). Each file starts from nothing; one run may take many.
// A platform layer includes this file and supplies the platform API:
// main_posix.cpp, main_win32.cpp, and fuzz/fuzz_json.cpp.
//
// Usage: swashm-spectest [options] file.json...
//
//   --level 2.0|3.0   the suite's level (2.0): the feature mask loads
//                     use, and the rows of features.inc that apply
//   --load            decode and validate only (M1): load the module
//                     commands, run assert_malformed and assert_invalid,
//                     and skip every other command; an assert_invalid
//                     module that wabt encoded without its data count
//                     section loads again with one (adddatacount)
//   --strict-text     a load error whose message does not start with
//                     the expected text fails the command (else warns)
//   --strict-swaps    a MALFORMED/INVALID swap fails the file (else it
//                     warns: the M1 policy)
//   --census          test build only: each load's work, perm and
//                     scratch use against §5.5's bounds, and per file
//                     the maximum of each; a load over a bound (perm
//                     after a success, scratch always) or over 25% of
//                     its work budget (§5.5's census) fails the file
//   --census-work P   the census's work limit, P% of the budget (25)
//   --plain           test build only: plain translation (§6.12)
//   --canon           load with SWASHM_LOAD_CANONNAN
//   --fuel N          fuel per action (2^34), for execution
//   --line N          stop before the first command after line N
//   -v                print every command's outcome
//   --chunk Q, --reenter, --alloc, --digest
//                     modes not implemented yet: every file exits 77
//
// Output, all on standard output (usage errors go to standard error):
//
//   SRC:LINE: CMD: OUTCOME[: DETAIL]
//       A command's outcome: always for failed, swap and text, with -v
//       for every command. SRC is the JSON's source_filename (else the
//       JSON path), LINE the command's line, CMD its type, quoted if
//       unknown, and OUTCOME one of:
//         passed    -v only
//         failed    counted under failed
//         swap      MALFORMED where INVALID was expected or the reverse:
//                   counted under swaps, never passed
//         text      the right category, but the message does not start
//                   with the expected text: counted under text, and
//                   passed, or failed under --strict-text
//         skipped   not run: with -v, or always as a warning for an
//                   unknown command type or value type
//         census    --census: "work U/B P% perm U/B P% scratch U/B P%",
//                   the use, bound and percentage of each; perm is "-"
//                   for a failed load, and the scratch bound counts the
//                   largest function body
//         overbound --census: the same, for a load over a bound or
//                   over the work limit: counted under overbound, apart
//                   from the command's own outcome
//       Strings in DETAIL are quoted, with \" \\ and \xNN escapes.
//
//   FILE: summary: module P/T instance P/T action P/T assert_return P/T
//   assert_trap P/T assert_exhaustion P/T assert_exception P/T
//   assert_malformed P/T assert_invalid P/T assert_unlinkable P/T
//   assert_uninstantiable P/T failed N swaps N text N skipped N
//       One line, fields always in this order, for each file that ran.
//       FILE is the JSON path as given. For each command type, T were
//       run and P passed; summed over the types, T = P + failed + swaps.
//       text counts message mismatches, which are in P, or in failed
//       under --strict-text. skipped counts the commands not run: text
//       modules, types not run, unknown types and value types. register
//       is never counted. Split at the last ": summary: ".
//
//   FILE: census: loads N work P% line L perm P% line L scratch P% line L
//   overbound N
//       --census, per file that ran: the number of loads measured, then
//       the maximum of each percentage and the line of the load that
//       reached it (0 for none), and the number of overbound loads.
//
//   FILE: skipped: REASON      the file is unrunnable: it exits 77
//   FILE: error: REASON        it can't be read or parsed: it exits 2
//
// Exit status: 0 when every file passed (skips allowed); 1 if a command
// failed, under --strict-swaps one swapped, or under --census a load
// was overbound; 77 if every file was
// unrunnable (a swashm_skip stub, a feature features.inc says is
// missing, a mode not implemented, or swashm_load still the M0 stub,
// which a probe of the empty module detects); 2 for a usage, I/O or JSON
// error. Several files take the worst, in the order 2, 1, 0, 77.
//
// Owner: M1 runner.
//
// This is free and unencumbered software released into the public domain.
#include "../swashm.h"
#ifdef SWASHM_TEST
#  include "../swashm_test.h"
#endif

using u8   = unsigned char;
using b32  = decltype(0);
using i32  = decltype(0);
using u32  = decltype(0u);
using i64  = decltype(0ll);
using u64  = decltype(0ull);
using iz   = decltype((u8 *)0 - (u8 *)0);
using uz   = decltype(sizeof(0));
using byte = decltype('0');

#define assert(c)   while (!(c)) __builtin_trap()
#define countof(a)  (iz)(sizeof(a) / sizeof(*(a)))

template<typename T>
void *operator new(uz, T *p) noexcept { return p; }

struct Arena {
    byte *beg = {};
    byte *end = {};
};

// Provided by the platform layer: report out-of-memory and exit with
// status 2 (fuzz_json unwinds instead).
[[noreturn]] static void os_oom();

template<typename T>
static T *alloc(Arena *a, iz count = 1)
{
    iz size = sizeof(T);
    iz pad  = -(uz)a->beg & (alignof(T) - 1);
    if (count<0 || count>=(a->end - a->beg - pad)/size) {
        os_oom();
    }
    T *r = (T *)(a->beg + pad);
    a->beg += pad + count*size;
    for (iz i = 0; i < count; i++) {
        new (r+i) T();
    }
    return r;
}

// Like alloc<u8>, but does not zero the memory.
static u8 *allocbytes(Arena *a, iz count)
{
    if (count<0 || count>a->end-a->beg) {
        os_oom();
    }
    u8 *r = (u8 *)a->beg;
    a->beg += count;
    return r;
}

static void copybytes(void *dst, void *src, iz len)
{
    if (len) __builtin_memcpy(dst, src, (uz)len);
}

struct Str {
    union {
        u8         *data = 0;
        char const *cdata;
    };
    iz len = 0;

    Str() = default;

    constexpr Str(u8 *data, iz len) : data{data}, len{len} {}

    template<iz N>
    constexpr Str(char const (&s)[N]) : cdata{s}, len{N-1} {}

    u8 &operator[](iz i)
    {
        assert(i>=0 && i<len);
        return data[i];
    }

    bool operator==(Str s)
    {
        return len==s.len && (!len || !__builtin_memcmp(data, s.data, (uz)len));
    }
};

static Str span(u8 *beg, u8 *end)
{
    return {beg, end - beg};
}

static Str takehead(Str s, iz n)
{
    assert(n>=0 && n<=s.len);
    s.len = n;
    return s;
}

static Str cuthead(Str s, iz n)
{
    assert(n>=0 && n<=s.len);
    s.data += n;
    s.len  -= n;
    return s;
}

static b32 startswith(Str s, Str prefix)
{
    return s.len>=prefix.len && takehead(s, prefix.len)==prefix;
}

static b32 endswith(Str s, Str suffix)
{
    return s.len>=suffix.len && cuthead(s, s.len-suffix.len)==suffix;
}

static Str concat(Arena *a, Str head, Str tail)
{
    Str r  = {};
    r.data = allocbytes(a, head.len+tail.len);
    copybytes(r.data, head.data, head.len);
    copybytes(r.data+head.len, tail.data, tail.len);
    r.len  = head.len + tail.len;
    return r;
}

static u64 hash(Str s)
{
    u64 h = 0x100;
    for (iz i = 0; i < s.len; i++) {
        h ^= s[i];
        h *= 1111111111111111111u;
    }
    return h;
}

static Str fromswashm(swashm_Str s)
{
    return {s.data, s.len};
}

static swashm_Str toswashm(Str s)
{
    return {s.data, s.len};
}

// Hash trie keyed by strings. With a null arena, lookup only.
template<typename V>
struct Map {
    Map *child[4];
    Str  key;
    V    val;
};

template<typename V>
static V *upsert(Map<V> **m, Str key, Arena *a)
{
    for (u64 h = hash(key); *m; h <<= 2) {
        if ((*m)->key == key) {
            return &(*m)->val;
        }
        m = &(*m)->child[h>>62];
    }
    if (!a) {
        return 0;
    }
    *m = alloc<Map<V>>(a);
    (*m)->key = key;
    return &(*m)->val;
}


// Platform API: main_posix.cpp, main_win32.cpp, fuzz/fuzz_json.cpp.
// Paths are UTF-8.

struct Os;

// Read a whole regular file into the arena, or return a null Str.
static Str os_read(Os *, Arena *, Str path);

// Write all of s to fd 1 (stdout) or 2 (stderr). Returns 0 on error.
static b32 os_write(Os *, i32 fd, Str s);


// Output: buffered, with a sticky error flag

struct Output {
    Os *os;
    i32 fd;
    i32 len;
    b32 err;
    u8  buf[1<<14];
};

static Output *newoutput(Arena *a, Os *os, i32 fd)
{
    Output *o = alloc<Output>(a);
    o->os = os;
    o->fd = fd;
    return o;
}

static void flush(Output *o)
{
    if (!o->err && o->len) {
        o->err = !os_write(o->os, o->fd, {o->buf, o->len});
    }
    o->len = 0;
}

static void print(Output *o, Str s)
{
    for (iz off = 0; !o->err && off<s.len;) {
        i32 avail = (i32)countof(o->buf) - o->len;
        i32 count = s.len-off<avail ? (i32)(s.len-off) : avail;
        copybytes(o->buf+o->len, s.data+off, count);
        off    += count;
        o->len += count;
        if (o->len == countof(o->buf)) {
            flush(o);
        }
    }
}

static void print(Output *o, i64 x)
{
    u8  buf[32];
    u8 *end = buf + countof(buf);
    u8 *beg = end;
    i64 t   = x<0 ? x : -x;         // negative covers the full range
    do {
        *--beg = (u8)('0' - t%10);
    } while (t /= 10);
    if (x < 0) {
        *--beg = '-';
    }
    print(o, span(beg, end));
}

static u8 hexdigits[] = "0123456789abcdef";

// A string in double quotes, escaping '"', '\\' and every byte outside
// printable ASCII, so names with NUL or invalid UTF-8 print safely.
static void printq(Output *o, Str s)
{
    print(o, "\"");
    for (iz i = 0; i < s.len; i++) {
        u8 c = s[i];
        if (c=='"' || c=='\\') {
            u8 e[] = {'\\', c};
            print(o, {e, countof(e)});
        } else if (c<0x20 || c>0x7e) {
            u8 e[] = {'\\', 'x', hexdigits[c>>4], hexdigits[c&15]};
            print(o, {e, countof(e)});
        } else {
            print(o, {&c, 1});
        }
    }
    print(o, "\"");
}

// num/den as a percentage with two decimals, or "-" without a bound.
static void printpct(Output *o, i64 num, i64 den)
{
    if (den <= 0) {
        print(o, "-");
        return;
    }
    i64 hundredths = (num*10000 + den/2) / den;
    print(o, hundredths/100);
    print(o, ".");
    if (hundredths%100 < 10) {
        print(o, "0");
    }
    print(o, hundredths%100);
    print(o, "%");
}


#include "json.cpp"


// Feature needs per file (features.inc)

struct SpecNeed {
    i32 level;                      // 20 or 30
    Str path;                       // "", "dir/", "stem" or "dir/stem"
    u32 needs;                      // SWASHM_F_*
};

#include "features.inc"

static Str featurenames[] = {
    "mvp", "postmvp", "simd", "tailcall", "extconst", "multimemory",
    "memory64", "relaxedsimd", "funcrefs", "exceptions", "gc",
};

// The file's path in its suite, as features.inc names it: the stem of
// the JSON path, after its parent directory if that is one of the
// level's "dir/" rows. Either separator works.
static Str suitepath(Arena *a, Str path, i32 level)
{
    iz end = path.len - (endswith(path, ".json") ? 5 : 0);
    iz sep = -1;
    iz up  = -1;
    for (iz i = 0; i < end; i++) {
        if (path[i]=='/' || path[i]=='\\') {
            up  = sep;
            sep = i;
        }
    }
    Str stem = span(path.data+sep+1, path.data+end);
    if (sep > 0) {
        Str dir = concat(a, span(path.data+up+1, path.data+sep), "/");
        for (iz i = 0; i < countof(specneeds); i++) {
            if (specneeds[i].level==level && specneeds[i].path==dir) {
                return concat(a, dir, stem);
            }
        }
    }
    return stem;
}

static u32 fileneeds(Str spath, i32 level)
{
    u32 needs = 0;
    for (iz i = 0; i < countof(specneeds); i++) {
        Str p = specneeds[i].path;
        b32 isdir = p.len && p[p.len-1]=='/';
        if (specneeds[i].level==level &&
                (!p.len || p==spath || (isdir && startswith(spath, p)))) {
            needs |= specneeds[i].needs;
        }
    }
    return needs;
}


// Commands and values (TE §2.3, §2.4)

enum : i32 {
    CMD_MODULE,
    CMD_INSTANCE,
    CMD_REGISTER,
    CMD_ACTION,
    CMD_RETURN,
    CMD_TRAP,
    CMD_EXHAUSTION,
    CMD_EXCEPTION,
    CMD_MALFORMED,
    CMD_INVALID,
    CMD_UNLINKABLE,
    CMD_UNINSTANTIABLE,
    CMD_NKINDS,
    CMD_UNKNOWN = CMD_NKINDS,
};

static Str cmdnames[CMD_NKINDS] = {
    "module", "instance", "register", "action", "assert_return",
    "assert_trap", "assert_exhaustion", "assert_exception",
    "assert_malformed", "assert_invalid", "assert_unlinkable",
    "assert_uninstantiable",
};

enum : u8 {
    PAT_EXACT,                      // bit equality
    PAT_CANON,                      // nan:canonical
    PAT_ARITH,                      // nan:arithmetic
};

enum : u8 {
    REF_HOST,                       // an externref, as.ref its word
    REF_NULL,                       // null; for SWASHM_NULLREF any null
    REF_NONNULL,                    // expected only: any non-null
};

enum : u8 {
    LANE_I8, LANE_I16, LANE_I32, LANE_I64, LANE_F32, LANE_F64, LANE_N,
};

static Str lanenames[LANE_N]  = {"i8", "i16", "i32", "i64", "f32", "f64"};
static i32 lanebytes[LANE_N]  = {1, 2, 4, 8, 4, 8};

// A value from the JSON, as bits. An expected float, or float lane, may
// be a NaN pattern instead of bits.
struct Val {
    swashm_Type  type;              // SWASHM_I32 ... SWASHM_NULLEXNREF
    swashm_Value as;
    u8           lane;              // v128: LANE_*
    u8           ref;               // references: REF_*
    u8           pat[16];           // floats: pat[0]; v128: per lane
};

struct Action {
    b32  get;                       // read a global, else invoke
    Str  module;                    // instance $id, null for current
    Str  field;                     // export name
    Val *args;
    iz   nargs;
};

struct Cmd {
    i32    kind;                    // CMD_*
    Str    type;                    // as written
    i64    line;
    Str    name;                    // module, register: $id, or null
    Str    filename;                // modules, in the JSON's directory
    Str    text;                    // assertions: the expected message
    Str    as;                      // register
    Str    instance;                // instance: the new instance's $id
    Str    definition;              // instance: the definition's $id
    b32    isdef;                   // module definition: load only
    b32    istext;                  // a text module, never run
    Action action;
    Val   *expected;                // assert_return
    iz     nexpected;
    b32    either;                  // expected lists alternatives
    Str    bad;                     // malformed command: why
    Str    badwhat;                 // and about what, or null
    Str    unsupported;             // an unsupported value type
};

static void badcmd(Cmd *c, Str why, Str what)
{
    if (!c->bad.data) {
        c->bad     = why;
        c->badwhat = what;
    }
}

// A string member, or null. Missing and required, or present but not a
// string, marks the command malformed.
static Str getstr(Cmd *c, Json *obj, Str key, b32 required)
{
    Json *j = jsonget(obj, key);
    if (!j) {
        if (required) {
            badcmd(c, "missing field", key);
        }
        return {};
    } else if (j->type != JSON_STRING) {
        badcmd(c, "field is not a string:", key);
        return {};
    }
    return j->str;
}

struct U64 {
    u64 value;
    b32 ok;
};

// An unsigned decimal of at most width bits, as wabt writes integers
// and float bits. A leading '-' wraps modulo 2^width, for converters
// that write signed decimals.
static U64 parsebits(Str s, i32 width)
{
    U64 r   = {};
    b32 neg = s.len && s[0]=='-';
    u64 max = width==64 ? ~(u64)0 : ((u64)1<<width) - 1;
    u64 v   = 0;
    if (neg == s.len) {
        return r;
    }
    for (iz i = neg; i < s.len; i++) {
        if (s[i]<'0' || s[i]>'9') {
            return r;
        }
        u32 d = s[i] - '0';
        if (v > (max - d)/10) {
            return r;
        }
        v = v*10 + d;
    }
    r.value = (neg ? 0-v : v) & max;
    r.ok    = 1;
    return r;
}

// A NaN pattern, where expect allows one, or PAT_EXACT.
static u8 nanpattern(Str s, b32 expect)
{
    if (expect && s=="nan:canonical") {
        return PAT_CANON;
    } else if (expect && s=="nan:arithmetic") {
        return PAT_ARITH;
    }
    return PAT_EXACT;
}

// A value object. In expected values (expect), floats may be NaN
// patterns and references "any non-null". wabt's spellings come first,
// then other converters' (TE §7). An unknown type marks the command
// unsupported, which skips it.
static Val parseval(Cmd *c, Json *j, b32 expect)
{
    Val v = {};
    if (!j || j->type!=JSON_OBJECT) {
        badcmd(c, "value is not an object", {});
        return v;
    }
    Json *t = jsonget(j, "type");
    if (!t || t->type!=JSON_STRING) {
        badcmd(c, "value without a type", {});
        return v;
    }
    Str   type  = t->str;
    Json *value = jsonget(j, "value");
    Str   s     = value && value->type==JSON_STRING ? value->str : Str{};

    if (type=="i32" || type=="i64" || type=="f32" || type=="f64") {
        b32 is64 = type[1] == '6';
        b32 isf  = type[0] == 'f';
        v.type = isf ? (is64 ? SWASHM_F64 : SWASHM_F32)
                     : (is64 ? SWASHM_I64 : SWASHM_I32);
        if (!s.data) {
            badcmd(c, "value without a string value:", type);
            return v;
        }
        v.pat[0] = isf ? nanpattern(s, expect) : (u8)PAT_EXACT;
        if (v.pat[0]) {
            return v;
        }
        U64 b = parsebits(s, is64 ? 64 : 32);
        if (!b.ok) {
            badcmd(c, "bad value:", s);
        } else if (is64) {
            v.as.f64 = b.value;     // the same bits as i64
        } else {
            v.as.f32 = (u32)b.value;
        }
        return v;

    } else if (type == "v128") {
        v.type  = SWASHM_V128;
        Str lt  = getstr(c, j, "lane_type", 1);
        i32 lane = -1;
        for (i32 i = 0; i < LANE_N; i++) {
            if (lt == lanenames[i]) {
                lane = i;
            }
        }
        if (lane < 0) {
            badcmd(c, "bad v128 lane_type:", lt);
            return v;
        }
        v.lane = (u8)lane;
        i32 width = lanebytes[lane];
        if (!value || value->type!=JSON_ARRAY || value->len!=16/width) {
            badcmd(c, "v128 value needs a lane array of length", {});
            return v;
        }
        i32 i = 0;
        for (Json *e = value->child; e; e = e->next, i++) {
            if (e->type != JSON_STRING) {
                badcmd(c, "v128 lane is not a string", {});
                return v;
            }
            v.pat[i] = lane>=LANE_F32 ? nanpattern(e->str, expect)
                                      : (u8)PAT_EXACT;
            if (v.pat[i]) {
                continue;
            }
            U64 b = parsebits(e->str, 8*width);
            if (!b.ok) {
                badcmd(c, "bad v128 lane:", e->str);
                return v;
            }
            for (i32 k = 0; k < width; k++) {
                v.as.v128.bytes[i*width+k] = (u8)(b.value >> (8*k));
            }
        }
        return v;

    } else if (type=="externref" || type=="funcref" || type=="exnref") {
        v.type = type[0]=='e' && type[1]=='x' && type[2]=='t'
                    ? SWASHM_EXTERNREF
                    : type[0]=='f' ? SWASHM_FUNCREF : SWASHM_EXNREF;
        if (value && !s.data) {
            badcmd(c, "reference value is not a string:", type);
        } else if (s == "null") {
            v.ref = REF_NULL;
        } else if (!value) {
            v.ref = REF_NONNULL;    // other converters: any non-null
            if (!expect) {
                badcmd(c, "argument without a value:", type);
            }
        } else if (!parsebits(s, 64).ok) {
            badcmd(c, "bad reference value:", s);
        } else if (v.type == SWASHM_EXTERNREF) {
            u64 payload = parsebits(s, 64).value;
            if (payload >> 62) {
                c->unsupported = "externref beyond 2^62";
            }
            v.ref    = REF_HOST;
            v.as.ref = swashm_externref(payload);
        } else if (expect) {
            v.ref = REF_NONNULL;    // wabt's (ref.func): any non-null
        } else {
            c->unsupported = type;  // no script can name a function
        }
        return v;

    } else if (type=="refnull" || type=="nullref") {
        v.type = SWASHM_NULLREF;    // any null
        v.ref  = REF_NULL;
        return v;
    } else if (type == "nullfuncref") {
        v.type = SWASHM_NULLFUNCREF;
        v.ref  = REF_NULL;
        return v;
    } else if (type == "nullexternref") {
        v.type = SWASHM_NULLEXTERNREF;
        v.ref  = REF_NULL;
        return v;
    } else if (type == "nullexnref") {
        v.type = SWASHM_NULLEXNREF;
        v.ref  = REF_NULL;
        return v;
    }

    if (!c->unsupported.data) {
        c->unsupported = type;
    }
    return v;
}

static Val *parsevals(Cmd *c, Arena *a, Json *list, b32 expect)
{
    Val *r = alloc<Val>(a, list->len);
    iz   i = 0;
    for (Json *e = list->child; e; e = e->next) {
        r[i++] = parseval(c, e, expect);
    }
    return r;
}

static Action parseaction(Cmd *c, Arena *a, Json *j)
{
    Action r = {};
    if (!j || j->type!=JSON_OBJECT) {
        badcmd(c, "missing or bad field", "action");
        return r;
    }
    Str type = getstr(c, j, "type", 1);
    r.get    = type == "get";
    if (type.data && !r.get && !(type=="invoke")) {
        if (!c->unsupported.data) {
            c->unsupported = type;
        }
    }
    r.module = getstr(c, j, "module", 0);
    r.field  = getstr(c, j, "field", 1);
    Json *args = jsonget(j, "args");
    if (args && args->type!=JSON_ARRAY) {
        badcmd(c, "field is not an array:", "args");
    } else if (args && !r.get) {
        r.args  = parsevals(c, a, args, 0);
        r.nargs = args->len;
    }
    return r;
}

// Read a command's fields by its type. Unknown types keep CMD_UNKNOWN,
// a malformed command gets bad, and an unknown value type unsupported.
static Cmd parsecmd(Arena *a, Json *j)
{
    Cmd c  = {};
    c.kind = CMD_UNKNOWN;
    if (j->type != JSON_OBJECT) {
        badcmd(&c, "command is not an object", {});
        return c;
    }
    Json *line = jsonget(j, "line");
    if (line && (line->type!=JSON_NUMBER || !line->isint || line->num<0)) {
        badcmd(&c, "bad field", "line");
    } else if (line) {
        c.line = line->num;
    }
    c.type = getstr(&c, j, "type", 1);
    for (i32 k = 0; k < CMD_NKINDS; k++) {
        if (c.type == cmdnames[k]) {
            c.kind = k;
        }
    }

    switch (c.kind) {
    case CMD_MODULE: {
        c.name     = getstr(&c, j, "name", 0);
        c.filename = getstr(&c, j, "filename", 1);
        Json *def  = jsonget(j, "definition");
        if (def && (def->type==JSON_TRUE ||
                    (def->type==JSON_STRING && def->str=="true"))) {
            c.isdef = 1;
        } else if (def && def->type!=JSON_FALSE &&
                   !(def->type==JSON_STRING && def->str=="false")) {
            badcmd(&c, "bad field", "definition");
        }
        Str mt   = getstr(&c, j, "module_type", 0);
        c.istext = mt.data ? mt=="text" : endswith(c.filename, ".wat");
    } break;

    case CMD_INSTANCE:
        c.instance   = getstr(&c, j, "instance", 0);
        c.definition = getstr(&c, j, "definition", 0);
        break;

    case CMD_REGISTER:
        c.name = getstr(&c, j, "name", 0);
        c.as   = getstr(&c, j, "as", 1);
        break;

    case CMD_ACTION:
    case CMD_EXCEPTION:             // "expected" holds types only
        c.action = parseaction(&c, a, jsonget(j, "action"));
        break;

    case CMD_TRAP:
    case CMD_EXHAUSTION:
        c.action = parseaction(&c, a, jsonget(j, "action"));
        c.text   = getstr(&c, j, "text", 1);
        break;

    case CMD_RETURN: {
        c.action = parseaction(&c, a, jsonget(j, "action"));
        Json *expected = jsonget(j, "expected");
        Json *either   = jsonget(j, "either");
        Json *list     = expected ? expected : either;
        if (!list || list->type!=JSON_ARRAY) {
            badcmd(&c, "missing or bad field", "expected");
        } else {
            c.either    = !expected;
            c.expected  = parsevals(&c, a, list, 1);
            c.nexpected = list->len;
        }
    } break;

    case CMD_MALFORMED:
    case CMD_INVALID:
    case CMD_UNLINKABLE:
    case CMD_UNINSTANTIABLE: {
        c.filename = getstr(&c, j, "filename", 1);
        c.text     = getstr(&c, j, "text", 1);
        Str mt     = getstr(&c, j, "module_type", 0);
        if (mt.data && !(mt=="binary") && !(mt=="text")) {
            badcmd(&c, "bad module_type:", mt);
        }
        c.istext = mt.data ? mt=="text" : endswith(c.filename, ".wat");
    } break;
    }
    return c;
}


// Running files

struct Runner {
    Os     *os;
    Output *out;
    Arena   perm;                   // each file's state, from the start
    Arena   scratch;                // each command's temporaries
    i32     level;                  // 20 or 30
    b32     load;
    b32     stricttext;
    b32     strictswaps;
    b32     census;
    i64     censuswork;             // census: work limit, percent
    b32     plain;
    b32     canon;
    b32     verbose;
    b32     noprobe;                // fuzz_json: trust swashm_load
    i64     fuel;
    i64     line;                   // stop after this line, or 0
    Str     mode;                   // an unimplemented mode, or null
};

struct Census {
    i64 used;                       // the largest used/bound so far
    i64 bound;
    i64 line;
};

struct File {
    Runner *r;
    Output *out;
    Arena  *perm;                   // kept modules and names
    Str     path;                   // the JSON file
    Str     dir;                    // its directory, with separator
    Str     src;                    // source_filename, or path
    u32     features;               // swashm_LoadConfig.features
    i64     passed[CMD_NKINDS];
    i64     total[CMD_NKINDS];
    i64     failed;
    i64     swaps;
    i64     text;
    i64     skipped;
    i64     loads;                  // census
    i64     overbound;              // census: loads over a limit
    Census  work;
    Census  permuse;
    Census  scratchuse;
    Map<swashm_Module *> *modules;  // by $id
    swashm_Module        *current;
};

// Start a command's outcome line, "SRC:LINE: CMD: OUTCOME", for the
// caller to finish with an optional ": DETAIL" and a newline.
static Output *report(File *f, Cmd *c, Str outcome)
{
    Output *o = f->out;
    print(o, f->src);
    print(o, ":");
    print(o, c->line);
    print(o, ": ");
    if (c->kind < CMD_NKINDS) {
        print(o, cmdnames[c->kind]);
    } else {
        printq(o, c->type);
    }
    print(o, ": ");
    print(o, outcome);
    return o;
}

static void passed(File *f, Cmd *c)
{
    f->passed[c->kind]++;
    f->total[c->kind]++;
    if (f->r->verbose) {
        print(report(f, c, "passed"), "\n");
    }
}

static Output *failed(File *f, Cmd *c)
{
    if (c->kind < CMD_NKINDS) {
        f->total[c->kind]++;
    }
    f->failed++;
    return report(f, c, "failed");
}

static void skipped(File *f, Cmd *c, Str why, Str what, b32 warn)
{
    f->skipped++;
    if (warn || f->r->verbose) {
        Output *o = report(f, c, "skipped");
        print(o, ": ");
        print(o, why);
        if (what.data) {
            print(o, " ");
            printq(o, what);
        }
        print(o, "\n");
    }
}

// A load's outcome: status name, message, offset and function.
static void printload(Output *o, swashm_Load ld)
{
    print(o, fromswashm(swashm_statusname(ld.status)));
    print(o, " ");
    printq(o, fromswashm(ld.message));
    print(o, " at offset ");
    print(o, (i64)ld.offset);
    if (ld.func >= 0) {
        print(o, " in func ");
        print(o, (i64)ld.func);
    }
}

struct Leb {
    u32 value;
    iz  len;                        // 0 when malformed
};

static Leb readleb(Str s, iz i)
{
    Leb r = {};
    for (i32 shift = 0; shift<35 && i<s.len; shift += 7) {
        u8 b = s[i++];
        r.value |= (u32)(b & 0x7f) << shift;
        r.len++;
        if (!(b & 0x80)) {
            return shift<28 || b<0x10 ? r : Leb{};
        }
    }
    return {};
}

// The largest function body of a binary module, as declared and cut at
// the end of its section, for the scratch bound of §5.5. The walk stops
// where the module stops making sense, as a decoder must.
static iz largestbody(Str w)
{
    iz max = 0;
    for (iz i = 8; i < w.len;) {
        u8  id   = w[i++];
        Leb size = readleb(w, i);
        if (!size.len) {
            break;
        }
        i += size.len;
        iz end = (i64)size.value<w.len-i ? i+(iz)size.value : w.len;
        if (id == 10) {
            Leb count = readleb(w, i);
            iz  at    = i + count.len;
            for (u32 n = 0; count.len && n<count.value && at<end; n++) {
                Leb body = readleb(w, at);
                if (!body.len) {
                    break;
                }
                at += body.len;
                iz len = (i64)body.value<end-at ? (iz)body.value : end-at;
                max = len>max ? len : max;
                at += len;
            }
        }
        i = end;
    }
    return max;
}

// wabt's encoding of a module with no data segments whose code uses a
// data index (data.drop, memory.init) leaves out the data count
// section, which the 2.0 binary format requires for those instructions,
// so its bytes are malformed where the spec suite, written in text,
// expects a validation error: memory_init.wast:190 and :227. The
// reference encoder (encode.ml: data_count_section) writes the section
// whenever a data index is used. Returns w with that section, count 0,
// inserted before the code section, or a null Str unless w has a code
// section and neither a data count nor a data section, or w's sections
// stop making sense. Only assert_invalid uses this (runreject).
static Str adddatacount(Arena *a, Str w)
{
    iz code = 0;
    for (iz i = 8; i < w.len;) {
        iz  start = i;
        u8  id    = w[i++];
        Leb size  = readleb(w, i);
        if (!size.len || (i64)size.value>w.len-i-size.len) {
            return {};
        } else if (id==11 || id==12) {
            return {};
        } else if (id==10 && !code) {
            code = start;
        }
        i += size.len + (iz)size.value;
    }
    if (!code) {
        return {};
    }
    static u8 datacount[] = {12, 1, 0};
    Str head = concat(a, takehead(w, code), {datacount, countof(datacount)});
    return concat(a, head, cuthead(w, code));
}

enum : u8 {
    PATTERN = 0xa5,                 // census: untouched scratch bytes
};

#ifdef SWASHM_TEST
// The first byte at or after p that no longer holds PATTERN, or end.
static byte *firstdirty(byte *p, byte *end)
{
    for (; p<end && ((uz)p & 7); p++) {
        if ((u8)*p != PATTERN) {
            return p;
        }
    }
    for (; end-p >= 8; p += 8) {
        u64 w;
        __builtin_memcpy(&w, p, 8);
        if (w != 0xa5a5a5a5a5a5a5a5) {
            break;
        }
    }
    for (; p<end && (u8)*p==PATTERN; p++) {}
    return p;
}

static void censusmax(Census *c, i64 used, i64 bound, i64 line)
{
    if (bound>0 && (!c->bound || used*c->bound > c->used*bound)) {
        c->used  = used;
        c->bound = bound;
        c->line  = line;
    }
}

static void printuse(Output *o, Str what, i64 used, i64 bound)
{
    print(o, " ");
    print(o, what);
    print(o, " ");
    print(o, used);
    print(o, "/");
    print(o, bound);
    print(o, " ");
    printpct(o, used, bound);
}
#endif

struct Loaded {
    swashm_Load ld;
    Str         path;
    Str         wasm;               // null if unreadable
    b32         toobig;             // beyond the runner's arenas
};

// Load the command's module into *perm, with temporaries in tmp, at the
// file's features. Under --census the scratch arena is twice its bound,
// filled with PATTERN, so that its peak shows as the deepest byte the
// load overwrote.
static Loaded loadbytes(File *f, Cmd *c, Arena *perm, Arena *tmp, Loaded r)
{
    (void)c;                        // census only
    i64 len          = r.wasm.len;
    i64 permbound    = SWASHM_LOAD_PERM_PER_BYTE*len + SWASHM_LOAD_PERM_FIXED;
    i64 scratchbound = SWASHM_LOAD_SCRATCH_PER_BYTE*(i64)largestbody(r.wasm) + SWASHM_LOAD_SCRATCH_FIXED;
    i64 scratchneed  = f->r->census ? 2*scratchbound : scratchbound;
    if (permbound>perm->end-perm->beg || scratchneed>tmp->end-tmp->beg) {
        r.toobig = 1;
        return r;
    }

    swashm_LoadConfig conf = {};
    conf.features = f->features;
    conf.flags    = f->r->canon ? SWASHM_LOAD_CANONNAN : 0;
    swashm_Arena p = {perm->beg, perm->end};
    swashm_Arena s = {tmp->beg, tmp->end};
    if (f->r->census) {
        s.beg = tmp->end - (iz)scratchneed;
        __builtin_memset(s.beg, PATTERN, (uz)scratchneed);
    }
    r.ld = swashm_load(&p, s, toswashm(r.wasm), &conf);

    #ifdef SWASHM_TEST
    if (f->r->census) {
        swashm_TestWork work = swashm_testwork();
        i64 scratchused = s.end - firstdirty(s.beg, s.end);
        i64 permused    = p.beg - perm->beg;
        b32 ok          = r.ld.status == SWASHM_OK;
        f->loads++;
        censusmax(&f->work, work.used, work.budget, c->line);
        censusmax(&f->scratchuse, scratchused, scratchbound, c->line);
        if (ok) {
            censusmax(&f->permuse, permused, permbound, c->line);
        }
        b32 over = scratchused>scratchbound || (ok && permused>permbound) ||
                   100*work.used > f->r->censuswork*work.budget;
        f->overbound += over;
        Output *o = report(f, c, over ? Str{"overbound"} : Str{"census"});
        print(o, ":");
        printuse(o, "work", work.used, work.budget);
        if (ok) {
            printuse(o, "perm", permused, permbound);
        } else {
            print(o, " perm -");
        }
        printuse(o, "scratch", scratchused, scratchbound);
        print(o, "\n");
    }
    #endif

    if (r.ld.status == SWASHM_OK) {
        perm->beg = p.beg;
        perm->end = p.end;
    }
    return r;
}

static Loaded loadwasm(File *f, Cmd *c, Arena *perm, Arena *tmp)
{
    Loaded r = {};
    r.path = concat(tmp, f->dir, c->filename);
    r.wasm = os_read(f->r->os, tmp, r.path);
    return r.wasm.data ? loadbytes(f, c, perm, tmp, r) : r;
}

// Report a load that could not happen. Returns 1 if it did happen.
static b32 loaded(File *f, Cmd *c, Loaded *ld)
{
    if (!ld->wasm.data) {
        Output *o = failed(f, c);
        print(o, ": cannot read ");
        printq(o, ld->path);
        print(o, "\n");
        return 0;
    } else if (ld->toobig) {
        Output *o = failed(f, c);
        print(o, ": module too large for the runner's arenas: ");
        printq(o, ld->path);
        print(o, "\n");
        return 0;
    }
    return 1;
}

static void runmodule(File *f, Cmd *c, Arena tmp)
{
    if (c->istext) {
        skipped(f, c, "text module", {}, 0);
        return;
    }
    Loaded ld = loadwasm(f, c, f->perm, &tmp);
    if (!loaded(f, c, &ld)) {
        return;
    } else if (ld.ld.status != SWASHM_OK) {
        Output *o = failed(f, c);
        print(o, ": ");
        printload(o, ld.ld);
        print(o, "\n");
        return;
    }
    if (c->name.data) {
        *upsert(&f->modules, c->name, f->perm) = ld.ld.module;
    }
    if (!c->isdef) {
        f->current = ld.ld.module;
    }
    passed(f, c);
}

// assert_malformed or assert_invalid with a binary module: the load must
// fail with status want, and its message should start with the text.
static void runreject(File *f, Cmd *c, Arena tmp, i32 want)
{
    if (c->istext) {
        skipped(f, c, "text module", {}, 0);
        return;
    }
    Arena perm = *f->perm;          // discarded, even on success
    Loaded ld  = loadwasm(f, c, &perm, &tmp);
    if (!loaded(f, c, &ld)) {
        return;
    }
    // A wabt artifact (adddatacount): load the bytes the reference
    // encoder would have made, so offsets then count its 3 extra bytes.
    Str dcreq = "data count section required";
    if (want==SWASHM_INVALID && ld.ld.status==SWASHM_MALFORMED &&
        startswith(fromswashm(ld.ld.message), dcreq)) {
        Loaded retry = {};
        retry.path = ld.path;
        retry.wasm = adddatacount(&tmp, ld.wasm);
        if (retry.wasm.data) {
            perm = *f->perm;
            ld   = loadbytes(f, c, &perm, &tmp, retry);
            if (!loaded(f, c, &ld)) {
                return;
            }
        }
    }
    i32 got      = ld.ld.status;
    Str wantname = want==SWASHM_MALFORMED ? Str{"malformed"} : Str{"invalid"};

    if (got == want) {
        if (startswith(fromswashm(ld.ld.message), c->text)) {
            passed(f, c);
            return;
        }
        f->text++;
        f->total[c->kind]++;
        if (f->r->stricttext) {
            f->failed++;
        } else {
            f->passed[c->kind]++;
        }
        Output *o = report(f, c, "text");
        print(o, ": got ");
        printload(o, ld.ld);
        print(o, ", want ");
        printq(o, c->text);
        print(o, "\n");
        return;
    }

    Output *o = 0;
    if (got==SWASHM_MALFORMED || got==SWASHM_INVALID) {
        f->total[c->kind]++;
        f->swaps++;
        o = report(f, c, "swap");
    } else {
        o = failed(f, c);           // accepted, LIMIT or OOM (§0.4)
    }
    if (got == SWASHM_OK) {
        print(o, ": module loaded");
    } else {
        print(o, ": got ");
        printload(o, ld.ld);
    }
    print(o, ", want ");
    print(o, wantname);
    print(o, " ");
    printq(o, c->text);
    print(o, "\n");
}

static void runcmd(File *f, Cmd *c, Arena tmp)
{
    if (c->bad.data) {
        Output *o = failed(f, c);
        print(o, ": bad command: ");
        print(o, c->bad);
        if (c->badwhat.data) {
            print(o, " ");
            printq(o, c->badwhat);
        }
        print(o, "\n");
        return;
    } else if (c->kind == CMD_UNKNOWN) {
        skipped(f, c, "unknown command type", {}, 1);
        return;
    } else if (c->kind == CMD_REGISTER) {
        return;                     // not a test; nothing to register yet
    } else if (c->unsupported.data) {
        skipped(f, c, "unsupported value type", c->unsupported, 1);
        return;
    }

    switch (c->kind) {
    case CMD_MODULE:
        runmodule(f, c, tmp);
        return;
    case CMD_MALFORMED:
        runreject(f, c, tmp, SWASHM_MALFORMED);
        return;
    case CMD_INVALID:
        runreject(f, c, tmp, SWASHM_INVALID);
        return;
    }
    if (f->r->load) {
        skipped(f, c, "not run with --load", {}, 0);
    } else {
        skipped(f, c, "execution not implemented", {}, 0);
    }
}

static u8 emptymodule[] = {0, 'a', 's', 'm', 1, 0, 0, 0};

// Whether swashm_load is still M0's stub, which says "not implemented"
// even for the empty module.
static b32 loadstubbed(Runner *r, u32 features)
{
    Arena t    = r->scratch;
    iz    half = (t.end - t.beg)/2;
    swashm_Arena p = {t.beg, t.beg+half};
    swashm_Arena s = {t.beg+half, t.end};
    swashm_LoadConfig conf = {};
    conf.features = features;
    Str wasm = {emptymodule, countof(emptymodule)};
    swashm_Load ld = swashm_load(&p, s, toswashm(wasm), &conf);
    return ld.status==SWASHM_LIMIT &&
           startswith(fromswashm(ld.message), "not implemented");
}

static void summary(File *f)
{
    Output *o = f->out;
    print(o, f->path);
    print(o, ": summary:");
    for (i32 k = 0; k < CMD_NKINDS; k++) {
        if (k != CMD_REGISTER) {
            print(o, " ");
            print(o, cmdnames[k]);
            print(o, " ");
            print(o, f->passed[k]);
            print(o, "/");
            print(o, f->total[k]);
        }
    }
    print(o, " failed ");
    print(o, f->failed);
    print(o, " swaps ");
    print(o, f->swaps);
    print(o, " text ");
    print(o, f->text);
    print(o, " skipped ");
    print(o, f->skipped);
    print(o, "\n");

    if (f->r->census) {
        Census *c[]     = {&f->work, &f->permuse, &f->scratchuse};
        Str     names[] = {"work", "perm", "scratch"};
        print(o, f->path);
        print(o, ": census: loads ");
        print(o, f->loads);
        for (i32 i = 0; i < countof(c); i++) {
            print(o, " ");
            print(o, names[i]);
            print(o, " ");
            printpct(o, c[i]->used, c[i]->bound);
            print(o, " line ");
            print(o, c[i]->line);
        }
        print(o, " overbound ");
        print(o, f->overbound);
        print(o, "\n");
    }
}

static i32 fileskipped(Output *o, Str path, Str why, Str what)
{
    print(o, path);
    print(o, ": skipped: ");
    print(o, why);
    print(o, what);
    print(o, "\n");
    return 77;
}

static i32 fileerror(Output *o, Str path, Str why, Str what)
{
    print(o, path);
    print(o, ": error: ");
    print(o, why);
    print(o, what);
    print(o, "\n");
    return 2;
}

// Run one JSON script, its text already read into perm, which the file
// keeps using for its state.
static i32 runjson(Runner *r, Str path, Str json, Arena perm)
{
    Output    *o  = r->out;
    JsonResult jr = jsonparse(&perm, json);
    if (!jr.root) {
        print(o, path);
        print(o, ": error: JSON: ");
        print(o, jr.error);
        print(o, " at byte ");
        print(o, (i64)jr.offset);
        print(o, "\n");
        return 2;
    } else if (jr.root->type != JSON_OBJECT) {
        return fileerror(o, path, "JSON: not an object", "");
    }

    Json *skip = jsonget(jr.root, "swashm_skip");
    if (skip) {
        Str why = skip->type==JSON_STRING ? skip->str : Str{"swashm_skip"};
        return fileskipped(o, path, why, "");
    }
    Json *commands = jsonget(jr.root, "commands");
    if (!commands || commands->type!=JSON_ARRAY) {
        return fileerror(o, path, "JSON: no \"commands\" array", "");
    } else if (r->mode.data) {
        return fileskipped(o, path, r->mode, " is not implemented");
    }

    File f = {};
    f.r    = r;
    f.out  = o;
    f.perm = &perm;
    f.path = path;
    f.src  = path;
    Json *src = jsonget(jr.root, "source_filename");
    if (src && src->type==JSON_STRING) {
        f.src = src->str;
    }
    iz dirlen = path.len;
    for (; dirlen>0 && path[dirlen-1]!='/' && path[dirlen-1]!='\\'; dirlen--) {}
    f.dir = takehead(path, dirlen);

    u32 levelmask = r->level==30 ? SWASHM_F_V3 : SWASHM_F_V2;
    u32 works     = r->load ? SPEC_LOADS : SPEC_RUNS;
    f.features    = (levelmask & SPEC_LOADS) | SWASHM_F_MVP;
    u32 missing   = fileneeds(suitepath(&perm, path, r->level), r->level);
    missing      &= ~works;
    if (missing) {
        print(o, path);
        print(o, ": skipped: needs features not implemented yet:");
        for (i32 i = 0; i < countof(featurenames); i++) {
            if (missing>>i & 1) {
                print(o, " ");
                print(o, featurenames[i]);
            }
        }
        print(o, "\n");
        return 77;
    }
    if (!r->noprobe && loadstubbed(r, f.features)) {
        return fileskipped(o, path, "swashm_load is not implemented", "");
    }

    for (Json *j = commands->child; j; j = j->next) {
        Arena tmp = r->scratch;
        Cmd   c   = parsecmd(&tmp, j);
        if (r->line && c.line>r->line) {
            break;
        }
        runcmd(&f, &c, tmp);
    }

    summary(&f);
    return f.failed || f.overbound || (r->strictswaps && f.swaps) ? 1 : 0;
}

[[maybe_unused]] static i32 runfile(Runner *r, Str path)
{
    Arena perm = r->perm;
    Str   json = os_read(r->os, &perm, path);
    if (!json.data) {
        return fileerror(r->out, path, "cannot read the file", "");
    }
    return runjson(r, path, json, perm);
}


// Options and the entry point

static Str usagetext =
"usage: swashm-spectest [options] file.json...\n"
"  --level 2.0|3.0  suite level (2.0)\n"
"  --load           decode and validate only: module, assert_malformed,\n"
"                   assert_invalid\n"
"  --strict-text    message mismatches fail\n"
"  --strict-swaps   MALFORMED/INVALID swaps fail\n"
"  --census         work, perm and scratch use per load (test build);\n"
"                   a load over a bound fails\n"
"  --census-work P  the census's work limit, P% of the budget (25)\n"
"  --plain          plain translation (test build)\n"
"  --canon          load with SWASHM_LOAD_CANONNAN\n"
"  --fuel N         fuel per action (2^34)\n"
"  --line N         stop before the first command after line N\n"
"  -v               print every command\n"
"  --chunk Q, --reenter, --alloc, --digest: not implemented (exit 77)\n";

// A non-negative decimal option value, or -1.
[[maybe_unused]] static i64 parsecount(Str s)
{
    U64 v = parsebits(s, 63);
    return v.ok && s.len && s[0]!='-' ? (i64)v.value : -1;
}

[[maybe_unused]] static i32 usage(Output *o, Str why, Str what)
{
    print(o, "swashm-spectest: ");
    print(o, why);
    if (what.data) {
        print(o, " ");
        printq(o, what);
    }
    print(o, "\n");
    print(o, usagetext);
    flush(o);
    return 2;
}

// The worse of two exit statuses, in the order 2, 1, 0, 77.
[[maybe_unused]] static i32 worse(i32 a, i32 b)
{
    i32 ra = a==2 ? 3 : a==1 ? 2 : a==0 ? 1 : 0;
    i32 rb = b==2 ? 3 : b==1 ? 2 : b==0 ? 1 : 0;
    return ra>=rb ? a : b;
}

[[maybe_unused]]
static i32 spectest(Os *os, Arena mem, Str *args, i32 nargs)
{
    Output *out = newoutput(&mem, os, 1);
    Output *err = newoutput(&mem, os, 2);

    Runner r     = {};
    r.os         = os;
    r.out        = out;
    r.level      = 20;
    r.fuel       = (i64)1 << 34;
    r.censuswork = 25;
    Str *files  = alloc<Str>(&mem, nargs);
    i32  nfiles = 0;
    b32  dashes = 0;
    for (i32 i = 1; i < nargs; i++) {
        Str a     = args[i];
        Str value = i+1<nargs ? args[i+1] : Str{};
        if (dashes || !a.len || a[0]!='-') {
            files[nfiles++] = a;
        } else if (a == "--") {
            dashes = 1;
        } else if (a == "--level") {
            if (value == "2.0") {
                r.level = 20;
            } else if (value == "3.0") {
                r.level = 30;
            } else {
                return usage(err, "--level needs 2.0 or 3.0, not", value);
            }
            i++;
        } else if (a=="--fuel" || a=="--line" || a=="--chunk" ||
                   a=="--census-work") {
            i64 n = parsecount(value);
            if (n<0 || (a=="--chunk" && !n) ||
                (a=="--census-work" && n>100)) {
                return usage(err, "bad value for", a);
            }
            if (a == "--fuel") {
                r.fuel = n;
            } else if (a == "--line") {
                r.line = n;
            } else if (a == "--census-work") {
                r.censuswork = n;
            } else {
                r.mode = a;
            }
            i++;
        } else if (a=="--reenter" || a=="--alloc" || a=="--digest") {
            r.mode = a;
        } else if (a == "--load") {
            r.load = 1;
        } else if (a == "--strict-text") {
            r.stricttext = 1;
        } else if (a == "--strict-swaps") {
            r.strictswaps = 1;
        } else if (a == "--census") {
            r.census = 1;
        } else if (a == "--plain") {
            r.plain = 1;
        } else if (a == "--canon") {
            r.canon = 1;
        } else if (a == "-v") {
            r.verbose = 1;
        } else if (a=="-h" || a=="--help") {
            print(out, usagetext);
            flush(out);
            return out->err ? 2 : 0;
        } else {
            return usage(err, "unknown option", a);
        }
    }
    if (!nfiles) {
        return usage(err, "no JSON files", {});
    }

    #ifdef SWASHM_TEST
    swashm_Test hooks = {};
    hooks.plain = r.plain;
    swashm_testset(&hooks);
    #else
    if (r.census || r.plain) {
        return usage(err, "--census and --plain need swashm-spectest-test",
                     {});
    }
    #endif

    // A quarter for each command's temporaries, including the load's
    // scratch arena; the rest for each file's JSON, tree and modules.
    iz quarter = (mem.end - mem.beg)/4;
    r.scratch  = {mem.end-quarter, mem.end};
    r.perm     = {mem.beg, mem.end-quarter};

    i32 status = 77;
    for (i32 i = 0; i < nfiles; i++) {
        status = worse(status, runfile(&r, files[i]));
        flush(out);
    }
    return out->err ? 2 : status;
}
