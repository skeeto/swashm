// spectest.cpp: the spec test runner (§9.2), on the public API
//
// Runs the JSON scripts that wabt's wast2json makes from the spec
// suite's .wast files (TE §2) against swashm, through swashm.h alone,
// plus swashm_test.h in the test build (swashm-spectest-test, linked to
// swashm-testlib). Each file starts from nothing: a fresh store, exec,
// linker and spectest module (§8.5); one run may take many files.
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
//   --strict-text     a load or link error whose message does not start
//                     with the expected text fails the command (else
//                     it warns)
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
//   --fuel N          fuel for each action and for each instantiation's
//                     start function (2^34)
//   --line N          stop before the first command after line N
//   --expect-commands N, --expect-passed N
//                     after the last file, fail (exit 1) unless the
//                     total commands, or the total passed, equal N; the
//                     M2 gate is 27,416 for spec2's 90 files outside
//                     simd/ (tests/CMakeLists.txt: spec2-count, -total)
//   --self-test       check the runner's own parsing, value matching,
//                     trap texts and host modules, then exit
//   -v                print every command's outcome, the fuel each
//                     action used, and the spectest print* calls
//   --chunk Q, --reenter, --alloc, --digest
//                     modes not implemented yet: every file exits 77
//
// Commands (TE §3.2). A module is loaded, its imports resolved through
// the file's linker (swashm_resolve), and instantiated; a failed one
// poisons the current instance, so later commands that address it fail
// without running. A module definition (3.0) is only loaded. register
// defines a ready instance's exports under a name, and is not counted
// unless it fails. Every action gets --fuel; a YIELDED stop (the swashm
// module's yield) is resumed, any other resumable stop abandoned.
// assert_return compares bits, with NaN patterns per lane and wabt's
// reference spellings (TE §2.5, §7); assert_trap needs a trap whose
// code matches the text's (TE §3.4: "out of bounds" takes either bounds
// code) or whose message starts with the text; assert_exhaustion needs
// EXHAUSTED. In assert_trap or assert_exhaustion the text "out of
// fuel", which the spec never uses, expects OUTOFFUEL instead, so that
// swashm's scripts can check fuel exactly. assert_unlinkable needs
// LINKERR from resolve or instantiate, and assert_uninstantiable a trap
// that leaves the instance failed; link messages are checked like load
// messages. assert_exception passes on EXCEPTION; a 2.0 run skips it.
//
// Host modules, defined in each file's linker:
//   spectest  print, print_i32, print_i64, print_f32, print_f64,
//             print_i32_f32, print_f64_f64 (printing only with -v);
//             global_i32 and global_i64 (666), global_f32 (0x4426a666)
//             and global_f64 (0x4084d4cccccccccd), immutable; table
//             (funcref, 10 to 20) and memory (1 to 2 pages), one each
//             per file; under 3.0 also table64 if swashm makes one
//   swashm    fuel: [] -> [i64], the exec's remaining fuel
//             yield: [] -> [], YIELDED once, then OK when resumed
//             trap: [i32 addr, i32 len] -> [], a host trap whose
//               message is those bytes of the caller's memory 0, or
//               "host trap" if they are out of range
//             reenter: [funcref, i32] -> [i32], calls the function, of
//               type [i32] -> [i32], through a nested swashm_call; a
//               trap passes on as a host trap with its message, any
//               other status as itself
//
// Output, all on standard output (usage errors go to standard error):
//
//   SRC:LINE: CMD: OUTCOME[: DETAIL]
//       A command's outcome: always for failed, swap and text, with -v
//       for every command. SRC is the JSON's source_filename (else the
//       JSON path), LINE the command's line, CMD its type, quoted if
//       unknown, and OUTCOME one of:
//         passed    -v only; an action adds ": fuel N", what it used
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
//       Values print as TYPE:BITS in hex, a v128 as v128:LANE[...], and
//       strings in DETAIL quoted, with \" \\ and \xNN escapes.
//
//   FILE: summary: module P/T instance P/T action P/T assert_return P/T
//   assert_trap P/T assert_exhaustion P/T assert_exception P/T
//   assert_malformed P/T assert_invalid P/T assert_unlinkable P/T
//   assert_uninstantiable P/T failed N swaps N text N skipped N
//   commands C
//       One line, fields always in this order, for each file that ran.
//       FILE is the JSON path as given. For each command type, T were
//       run and P passed; summed over the types, T plus the failed
//       register commands is P + failed + swaps. text counts message
//       mismatches, which are in P, or in failed under --strict-text.
//       skipped counts the commands not run: text modules, types not
//       run, unknown types and value types, and those --load skips.
//       commands is the sum of T plus the --load skips: the commands
//       the file asks to run, the same in every mode (register never
//       counts). Split at the last ": summary: ".
//
//   FILE: census: loads N work P% line L perm P% line L scratch P% line L
//   overbound N
//       --census, per file that ran: the number of loads measured, then
//       the maximum of each percentage and the line of the load that
//       reached it (0 for none), and the number of overbound loads.
//
//   FILE: skipped: REASON      the file is unrunnable: it exits 77
//   FILE: error: REASON        it can't be read or parsed: it exits 2
//   FILE: setup failed: WHAT   the store or a host module could not be
//                              made: counted under failed
//
//   total: files F ran R unrunnable U errors E module P/T ...
//   commands C passed P
//       After the last file, when there were several or an --expect
//       option: the files given, those that ran, that exited 77 and that
//       exited 2, then the summary's fields from module P/T to commands
//       C summed over the files that ran, and the sum of every P.
//
//   total: expected N commands|passed, got M
//       An --expect option that did not hold.
//
// Exit status: 0 when every file passed (skips allowed); 1 if a command
// failed, under --strict-swaps one swapped, under --census a load was
// overbound, or an --expect option did not hold; 77 if every file was
// unrunnable (a swashm_skip stub, a feature features.inc says is
// missing, or a mode not implemented); 2 for a usage, I/O or JSON
// error. Several files take the worst, in the order 2, 1, 0, 77, except
// that an --expect option that did not hold fails even a run in which
// every file was unrunnable. A file whose store cannot be made (from
// M2 on, never a skip) fails, as do its commands.
//
// Owner: M1 runner, then M2 runner.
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
    i32 fd;                         // negative: discard (--self-test)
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
    if (!o->err && o->len && o->fd>=0) {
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

static void printhex(Output *o, u64 x)
{
    u8  buf[18];
    u8 *end = buf + countof(buf);
    u8 *beg = end;
    do {
        *--beg = hexdigits[x&15];
    } while (x >>= 4);
    *--beg = 'x';
    *--beg = '0';
    print(o, span(beg, end));
}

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


// Matching results (TE §2.5, §3.3, §3.4)

static b32 iscanonnan(u64 bits, i32 width)
{
    return width==32 ? (bits & 0x7fffffff) == 0x7fc00000
                     : (bits & 0x7fffffffffffffff) == 0x7ff8000000000000;
}

static b32 isarithnan(u64 bits, i32 width)
{
    return width==32 ? (bits & 0x7fc00000) == 0x7fc00000
                     : (bits & 0x7ff8000000000000) == 0x7ff8000000000000;
}

// Do the float bits got, of width 32 or 64, match the pattern, or else
// want exactly? Both are zero-extended to 64 bits.
static b32 matchfloat(u8 pat, u64 want, u64 got, i32 width)
{
    switch (pat) {
    case PAT_CANON: return iscanonnan(got, width);
    case PAT_ARITH: return isarithnan(got, width);
    }
    return want == got;
}

// Lane i of a v128, width bytes wide, as an integer.
static u64 lanebits(swashm_V128 *v, i32 width, i32 i)
{
    u64 r = 0;
    for (i32 k = width-1; k >= 0; k--) {
        r = r<<8 | v->bytes[i*width+k];
    }
    return r;
}

enum : i32 {
    FAM_NONE,                       // not a reference type
    FAM_FUNC,
    FAM_EXTERN,
    FAM_EXN,
    FAM_ANY,                        // GC's hierarchy, reserved
};

// The hierarchy of a reference type, or FAM_NONE.
static i32 reffamily(swashm_Type t)
{
    if (t & SWASHM_CONCRETE) {
        return FAM_FUNC;            // only function types before GC
    }
    switch (t & 0xff) {
    case SWASHM_FUNCREF:
    case SWASHM_NULLFUNCREF:   return FAM_FUNC;
    case SWASHM_EXTERNREF:
    case SWASHM_NULLEXTERNREF: return FAM_EXTERN;
    case SWASHM_EXNREF:
    case SWASHM_NULLEXNREF:    return FAM_EXN;
    case SWASHM_ANYREF:
    case SWASHM_EQREF:
    case SWASHM_I31REF:
    case SWASHM_STRUCTREF:
    case SWASHM_ARRAYREF:
    case SWASHM_NULLREF:       return FAM_ANY;
    }
    return FAM_NONE;
}

// Does a result match an expected value? Numbers need the same type and
// bits, or a NaN of the pattern, per lane in a v128. A reference needs
// the same hierarchy, so that a concrete result type (3.0) matches
// "funcref", and SWASHM_NULLREF, the other converters' "refnull",
// matches a null of any hierarchy (TE §2.5, §7).
static b32 matchval(Val *want, swashm_Val got)
{
    i32 wfam = reffamily(want->type);
    if (wfam) {
        i32 gfam = reffamily(got.type);
        if (!gfam || (want->type!=SWASHM_NULLREF && gfam!=wfam)) {
            return 0;
        }
        b32 null = gfam==FAM_FUNC ? !got.as.func : !got.as.ref;
        switch (want->ref) {
        case REF_NULL:    return null;
        case REF_NONNULL: return !null;
        case REF_HOST:    return gfam==FAM_EXTERN && got.as.ref==want->as.ref;
        }
        return 0;
    }

    if (got.type != want->type) {
        return 0;
    }
    switch (want->type) {
    case SWASHM_I32:
    case SWASHM_F32:
        return matchfloat(want->pat[0], want->as.f32, got.as.f32, 32);
    case SWASHM_I64:
    case SWASHM_F64:
        return matchfloat(want->pat[0], want->as.f64, got.as.f64, 64);
    case SWASHM_V128: {
        i32 width = lanebytes[want->lane];
        for (i32 i = 0; i < 16/width; i++) {
            u64 w = lanebits(&want->as.v128, width, i);
            u64 g = lanebits(&got.as.v128, width, i);
            if (!matchfloat(want->pat[i], w, g, 8*width)) {
                return 0;
            }
        }
        return 1;
    }
    }
    return 0;
}

static Str tname(swashm_Type t)
{
    if (t & SWASHM_CONCRETE) {
        return "ref";
    }
    switch (t & 0xff) {
    case SWASHM_I32:           return "i32";
    case SWASHM_I64:           return "i64";
    case SWASHM_F32:           return "f32";
    case SWASHM_F64:           return "f64";
    case SWASHM_V128:          return "v128";
    case SWASHM_FUNCREF:       return "funcref";
    case SWASHM_EXTERNREF:     return "externref";
    case SWASHM_EXNREF:        return "exnref";
    case SWASHM_NULLFUNCREF:   return "nullfuncref";
    case SWASHM_NULLEXTERNREF: return "nullexternref";
    case SWASHM_NULLEXNREF:    return "nullexnref";
    case SWASHM_NULLREF:       return "nullref";
    }
    return "type?";
}

// A v128 as v128:LANE[...], each lane in hex or its NaN pattern.
static void printv128(Output *o, swashm_V128 *v, u8 lane, u8 *pat)
{
    i32 width = lanebytes[lane];
    print(o, "v128:");
    print(o, lanenames[lane]);
    print(o, "[");
    for (i32 i = 0; i < 16/width; i++) {
        if (i) {
            print(o, " ");
        }
        u8 p = pat ? pat[i] : (u8)PAT_EXACT;
        if (p == PAT_CANON) {
            print(o, "nan:canonical");
        } else if (p == PAT_ARITH) {
            print(o, "nan:arithmetic");
        } else {
            printhex(o, lanebits(v, width, i));
        }
    }
    print(o, "]");
}

static void printwant(Output *o, Val *v)
{
    if (v->type == SWASHM_V128) {
        printv128(o, &v->as.v128, v->lane, v->pat);
        return;
    }
    print(o, tname(v->type));
    print(o, ":");
    if (reffamily(v->type)) {
        switch (v->ref) {
        case REF_NULL:    print(o, "null");    break;
        case REF_NONNULL: print(o, "nonnull"); break;
        default:          print(o, (i64)swashm_externpayload(v->as.ref));
        }
        return;
    }
    switch (v->pat[0]) {
    case PAT_CANON: print(o, "nan:canonical");  return;
    case PAT_ARITH: print(o, "nan:arithmetic"); return;
    }
    b32 is32 = v->type==SWASHM_I32 || v->type==SWASHM_F32;
    printhex(o, is32 ? v->as.f32 : v->as.f64);
}

// A result, a v128 shown in the expected value's lanes.
static void printgot(Output *o, swashm_Val g, u8 lane)
{
    if (g.type == SWASHM_V128) {
        printv128(o, &g.as.v128, lane, 0);
        return;
    }
    print(o, tname(g.type));
    print(o, ":");
    i32 fam = reffamily(g.type);
    if (fam == FAM_FUNC) {
        print(o, g.as.func ? Str{"nonnull"} : Str{"null"});
    } else if (fam && !g.as.ref) {
        print(o, "null");
    } else if (fam==FAM_EXTERN && (g.as.ref&3)==2) {
        print(o, (i64)swashm_externpayload(g.as.ref));
    } else if (g.type==SWASHM_I32 || g.type==SWASHM_F32) {
        printhex(o, g.as.f32);
    } else {
        printhex(o, g.as.f64);
    }
}

struct TrapText {
    Str text;
    i32 code;
};

static TrapText traptexts[] = {
    {"unreachable",                   SWASHM_TRAP_UNREACHABLE},
    {"out of bounds memory access",   SWASHM_TRAP_MEMORY},
    {"out of bounds table access",    SWASHM_TRAP_TABLE},
    {"undefined element",             SWASHM_TRAP_UNDEFINED},
    {"uninitialized element",         SWASHM_TRAP_UNINITIALIZED},
    {"indirect call type mismatch",   SWASHM_TRAP_SIGNATURE},
    {"integer divide by zero",        SWASHM_TRAP_DIVZERO},
    {"integer overflow",              SWASHM_TRAP_OVERFLOW},
    {"invalid conversion to integer", SWASHM_TRAP_CONVERSION},
    {"null function reference",       SWASHM_TRAP_NULLFUNC},
    {"null reference",                SWASHM_TRAP_NULLREF},
    {"null exception reference",      SWASHM_TRAP_NULLEXN},
};

// Does a result trap as the expected text says (TE §3.4)? Either the
// trap's code is the text's, the text read as a prefix since the
// reference appends details ("uninitialized element 2"), and "out of
// bounds" taking either bounds code; or the trap's message starts with
// the text, which covers host traps, and traps that reenter passes on.
static b32 trapmatches(swashm_Result r, Str text)
{
    if (r.status != SWASHM_TRAP) {
        return 0;
    } else if (startswith(fromswashm(r.message), text)) {
        return 1;
    } else if (text == "out of bounds") {
        return r.trap==SWASHM_TRAP_MEMORY || r.trap==SWASHM_TRAP_TABLE;
    }
    for (iz i = 0; i < countof(traptexts); i++) {
        if (startswith(text, traptexts[i].text)) {
            return r.trap == traptexts[i].code;
        }
    }
    return 0;
}

// The text "out of fuel" in assert_trap or assert_exhaustion expects
// OUTOFFUEL: swashm's own scripts check fuel this way.
static b32 wantsfuelout(Str text)
{
    return startswith(text, "out of fuel");
}

static void printresult(Output *o, swashm_Result r)
{
    print(o, fromswashm(swashm_statusname(r.status)));
    switch (r.status) {
    case SWASHM_TRAP:
        print(o, " ");
        printq(o, fromswashm(r.message));
        print(o, " (code ");
        print(o, (i64)r.trap);
        print(o, ")");
        return;
    case SWASHM_OUTOFFUEL:
        print(o, " (need ");
        print(o, (i64)r.need);
        print(o, ")");
        return;
    case SWASHM_LINKERR:
        print(o, " ");
        printq(o, fromswashm(r.message));
        print(o, " (import ");
        print(o, (i64)r.import);
        print(o, ")");
        return;
    }
    if (r.message.len > 0) {
        print(o, " ");
        printq(o, fromswashm(r.message));
    }
}


// Running files

struct Counts {
    i64 passed[CMD_NKINDS];
    i64 total[CMD_NKINDS];
    i64 failed;
    i64 swaps;
    i64 text;
    i64 skipped;
    i64 notrun;                     // in skipped: what --load skips
};

static void addcounts(Counts *dst, Counts *src)
{
    for (i32 k = 0; k < CMD_NKINDS; k++) {
        dst->passed[k] += src->passed[k];
        dst->total[k]  += src->total[k];
    }
    dst->failed  += src->failed;
    dst->swaps   += src->swaps;
    dst->text    += src->text;
    dst->skipped += src->skipped;
    dst->notrun  += src->notrun;
}

// The commands asked to run, the same whatever the mode.
static i64 commands(Counts *n)
{
    i64 r = n->notrun;
    for (i32 k = 0; k < CMD_NKINDS; k++) {
        r += n->total[k];
    }
    return r;
}

static i64 allpassed(Counts *n)
{
    i64 r = 0;
    for (i32 k = 0; k < CMD_NKINDS; k++) {
        r += n->passed[k];
    }
    return r;
}

struct Runner {
    Os     *os;
    Output *out;
    Arena   perm;                   // each file's state, from the start
    Arena   scratch;                // each command's temporaries
    Arena   region;                 // each file's store region
    i32     level;                  // 20 or 30
    b32     load;
    b32     stricttext;
    b32     strictswaps;
    b32     census;
    i64     censuswork;             // census: work limit, percent
    b32     plain;
    b32     canon;
    b32     verbose;
    i64     fuel;
    i64     line;                   // stop after this line, or 0
    Str     mode;                   // an unimplemented mode, or null
    Counts  total;                  // summed over the files that ran
};

struct Census {
    i64 used;                       // the largest used/bound so far
    i64 bound;
    i64 line;
};

// An instance made by a module or instance command.
struct Inst {
    swashm_Instance *inst;          // ready, or null if it failed
    Str              why;           // when it failed: for later commands
};

struct File {
    Runner *r;
    Output *out;
    Arena  *perm;                   // kept modules, names and instances
    Str     path;                   // the JSON file
    Str     dir;                    // its directory, with separator
    Str     src;                    // source_filename, or path
    u32     features;               // swashm_LoadConfig.features
    Counts  n;
    i64     loads;                  // census
    i64     overbound;              // census: loads over a limit
    Census  work;
    Census  permuse;
    Census  scratchuse;
    swashm_Store         *store;    // null under --load
    swashm_Exec          *exec;     // null unless the store is complete
    swashm_Linker        *linker;
    Map<swashm_Module *> *defs;     // modules by $id
    swashm_Module        *lastdef;  // the latest, for an unnamed instance
    Map<Inst *>          *insts;    // instances by $id
    Inst                 *current;  // the latest instance, or null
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
    f->n.passed[c->kind]++;
    f->n.total[c->kind]++;
    if (f->r->verbose) {
        print(report(f, c, "passed"), "\n");
    }
}

// An action passed: with -v, also the fuel it used.
static void passedfuel(File *f, Cmd *c, i64 fuel)
{
    f->n.passed[c->kind]++;
    f->n.total[c->kind]++;
    if (f->r->verbose) {
        Output *o = report(f, c, "passed");
        print(o, ": fuel ");
        print(o, fuel);
        print(o, "\n");
    }
}

// A failure, counted under its type, except register, which only
// counts as failed.
static Output *failed(File *f, Cmd *c)
{
    if (c->kind<CMD_NKINDS && c->kind!=CMD_REGISTER) {
        f->n.total[c->kind]++;
    }
    f->n.failed++;
    return report(f, c, "failed");
}

static void skipped(File *f, Cmd *c, Str why, Str what, b32 warn)
{
    f->n.skipped++;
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

// A command --load does not run, which the file still asks to run.
static void notrun(File *f, Cmd *c)
{
    f->n.notrun++;
    skipped(f, c, "not run with --load", {}, 0);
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


// Host modules (§8.5, §9.2)

// A value from host function slots, advancing *i past it.
static swashm_Val slotval(swashm_Type t, u64 *slots, i32 *i)
{
    swashm_Val v = {};
    v.type = t;
    if (t == SWASHM_V128) {
        __builtin_memcpy(v.as.v128.bytes, slots+*i, 16);
        *i += 2;
        return v;
    } else if (t==SWASHM_I32 || t==SWASHM_F32) {
        v.as.f32 = (u32)slots[*i];
    } else if (t==SWASHM_I64 || t==SWASHM_F64) {
        v.as.f64 = slots[*i];
    } else if (reffamily(t) == FAM_FUNC) {
        v.as.func = (swashm_Func *)(uz)slots[*i];
    } else {
        v.as.ref = slots[*i];
    }
    *i += 1;
    return v;
}

// spectest's print functions: with -v, one line of the arguments.
static i32 hostprint(swashm_Call *call)
{
    File *f = (File *)call->user;
    if (!f->r->verbose) {
        return SWASHM_OK;
    }
    swashm_Signature sig = swashm_signature(call->type);
    Output *o = f->out;
    print(o, f->src);
    print(o, ": spectest print:");
    i32 slot = 0;
    for (i32 i = 0; i < sig.nparams; i++) {
        i32 need = sig.params[i]==SWASHM_V128 ? 2 : 1;
        if (need > call->nparams-slot) {
            break;
        }
        print(o, " ");
        printgot(o, slotval(sig.params[i], call->slots, &slot), LANE_I32);
    }
    print(o, "\n");
    return SWASHM_OK;
}

// swashm.fuel: [] -> [i64], the exec's remaining fuel.
static i32 hostfuel(swashm_Call *call)
{
    call->slots[0] = (u64)swashm_fuel(call->exec);
    return SWASHM_OK;
}

// swashm.yield: [] -> [], a yield, then success once resumed.
static i32 hostyield(swashm_Call *call)
{
    return call->resumed ? SWASHM_OK : SWASHM_YIELDED;
}

// swashm.trap: [i32 addr, i32 len] -> [], a host trap with the message
// in the caller's memory 0, or "host trap".
static i32 hosttrap(swashm_Call *call)
{
    u64 addr = (u32)call->slots[0];
    u64 len  = (u32)call->slots[1];
    Str msg  = "host trap";
    if (call->caller) {
        swashm_Str mem = swashm_membytes(swashm_memoryof(call->caller, 0));
        if (mem.data && addr<=(u64)mem.len && len<=(u64)mem.len-addr) {
            msg = {mem.data+addr, (iz)len};
        }
    }
    return swashm_trap(call, toswashm(msg));
}

// swashm.reenter: [funcref, i32] -> [i32], a nested call of an
// [i32] -> [i32] function on the same exec. A trap passes on as a host
// trap with its message, any other status as itself (§7.4, §7.6).
static i32 hostreenter(swashm_Call *call)
{
    swashm_Func *fn = (swashm_Func *)(uz)call->slots[0];
    if (!fn) {
        return swashm_trap(call, swashm_str("null function reference"));
    }
    swashm_Val arg = {};
    arg.type   = SWASHM_I32;
    arg.as.i32 = (i32)call->slots[1];
    swashm_Val res = {};
    swashm_Result r = swashm_call(call->exec, fn, &arg, 1, &res, 1);
    switch (r.status) {
    case SWASHM_OK:
        call->slots[0] = (u32)res.as.i32;
        return SWASHM_OK;
    case SWASHM_TRAP:
        return swashm_trap(call, r.message);
    }
    return r.status;
}

struct HostFunc {
    Str             module;
    Str             name;
    swashm_HostFunc fn;
    i32             nparams;
    i32             nresults;
    swashm_Type     params[2];
    swashm_Type     results[1];
};

static HostFunc hostfuncs[] = {
    {"spectest", "print",         hostprint, 0, 0, {}, {}},
    {"spectest", "print_i32",     hostprint, 1, 0, {SWASHM_I32}, {}},
    {"spectest", "print_i64",     hostprint, 1, 0, {SWASHM_I64}, {}},
    {"spectest", "print_f32",     hostprint, 1, 0, {SWASHM_F32}, {}},
    {"spectest", "print_f64",     hostprint, 1, 0, {SWASHM_F64}, {}},
    {"spectest", "print_i32_f32", hostprint, 2, 0, {SWASHM_I32, SWASHM_F32}, {}},
    {"spectest", "print_f64_f64", hostprint, 2, 0, {SWASHM_F64, SWASHM_F64}, {}},
    {"swashm",   "fuel",          hostfuel,  0, 1, {}, {SWASHM_I64}},
    {"swashm",   "yield",         hostyield, 0, 0, {}, {}},
    {"swashm",   "trap",          hosttrap,  2, 0, {SWASHM_I32, SWASHM_I32}, {}},
    {"swashm",   "reenter",       hostreenter,
                                  2, 1, {SWASHM_FUNCREF, SWASHM_I32},
                                  {SWASHM_I32}},
};

struct HostGlobal {
    Str         name;
    swashm_Type type;
    u64         bits;
};

static HostGlobal spectestglobals[] = {
    {"global_i32", SWASHM_I32, 666},
    {"global_i64", SWASHM_I64, 666},
    {"global_f32", SWASHM_F32, 0x4426a666},
    {"global_f64", SWASHM_F64, 0x4084d4cccccccccd},
};
static_assert(__builtin_bit_cast(u32, 666.6f) == 0x4426a666, "global_f32");
static_assert(__builtin_bit_cast(u64, 666.6) == 0x4084d4cccccccccd,
              "global_f64");

enum : i32 {
    SPECTEST_TABLEMIN = 10,         // elements
    SPECTEST_TABLEMAX = 20,
    SPECTEST_MEMMIN   = 1,          // pages
    SPECTEST_MEMMAX   = 2,
};

enum : i32 {
    SETUP_OK,
    SETUP_FAILED,
};

struct Setup {
    i32 status;
    Str what;                       // unless SETUP_OK: what failed
};

static b32 definehost(File *f, Str module, Str name, swashm_Extern e)
{
    return e.as.ptr && swashm_define(f->linker, toswashm(module),
                                     toswashm(name), e)==SWASHM_OK;
}

// Make the file's store in the runner's region, its exec and linker,
// and define the spectest and swashm host modules. The exec is set
// only when everything worked, and every command needing one fails
// without it.
static Setup setupstore(File *f)
{
    Setup        r      = {};
    swashm_Arena region = {f->r->region.beg, f->r->region.end};
    swashm_Store *s     = 0;
    if (region.beg < region.end) {
        s = swashm_newstore(&region, 0);
    }
    r.status = SETUP_FAILED;
    if (!s) {
        r.what = "swashm_newstore returned 0";
        return r;
    }
    f->store  = s;
    f->linker = swashm_newlinker(s);
    swashm_Exec *x = swashm_newexec(s, 0);
    if (!f->linker || !x) {
        r.what = "swashm_newexec or swashm_newlinker returned 0";
        return r;
    }

    for (iz i = 0; i < countof(hostfuncs); i++) {
        HostFunc        *h = hostfuncs + i;
        swashm_FuncType *t = swashm_newfunctype(s, h->params, h->nparams,
                                                h->results, h->nresults);
        swashm_Extern e = {};
        e.kind    = SWASHM_EXTERN_FUNC;
        e.as.func = t ? swashm_newfunc(s, t, h->fn, f) : 0;
        if (!definehost(f, h->module, h->name, e)) {
            r.what = h->name;
            return r;
        }
    }

    for (iz i = 0; i < countof(spectestglobals); i++) {
        HostGlobal *g = spectestglobals + i;
        swashm_ExternType gt = {};
        gt.kind = SWASHM_EXTERN_GLOBAL;
        gt.type = g->type;
        swashm_Val init = {};
        init.type = g->type;
        if (g->type==SWASHM_I32 || g->type==SWASHM_F32) {
            init.as.f32 = (u32)g->bits;
        } else {
            init.as.f64 = g->bits;
        }
        swashm_Extern e = {};
        e.kind      = SWASHM_EXTERN_GLOBAL;
        e.as.global = swashm_newglobal(s, &gt, init);
        if (!definehost(f, "spectest", g->name, e)) {
            r.what = g->name;
            return r;
        }
    }

    swashm_ExternType tt = {};
    tt.kind  = SWASHM_EXTERN_TABLE;
    tt.flags = SWASHM_HASMAX;
    tt.type  = SWASHM_FUNCREF;
    tt.min   = SPECTEST_TABLEMIN;
    tt.max   = SPECTEST_TABLEMAX;
    swashm_Val null = {};
    null.type = SWASHM_FUNCREF;
    swashm_Extern e = {};
    e.kind     = SWASHM_EXTERN_TABLE;
    e.as.table = swashm_newtable(s, &tt, null);
    if (!definehost(f, "spectest", "table", e)) {
        r.what = "table";
        return r;
    }
    if (f->r->level == 30) {        // only once swashm has table64 (M7)
        tt.flags  |= SWASHM_ADDR64;
        e.as.table = swashm_newtable(s, &tt, null);
        if (e.as.table && !definehost(f, "spectest", "table64", e)) {
            r.what = "table64";
            return r;
        }
    }

    swashm_ExternType mt = {};
    mt.kind  = SWASHM_EXTERN_MEMORY;
    mt.flags = SWASHM_HASMAX;
    mt.min   = SPECTEST_MEMMIN;
    mt.max   = SPECTEST_MEMMAX;
    e = {};
    e.kind      = SWASHM_EXTERN_MEMORY;
    e.as.memory = swashm_newmemory(s, &mt);
    if (!definehost(f, "spectest", "memory", e)) {
        r.what = "memory";
        return r;
    }

    f->exec  = x;
    r.status = SETUP_OK;
    r.what   = {};
    return r;
}


// Instances and actions

enum : i32 {
    MAXYIELDS = 1000,               // resumes per command
};

// Finish a call or instantiation: resume after the swashm module's
// yields, and abandon any other resumable stop, so that the exec is
// idle for the next command. The message is copied into a first, since
// a host's trap text lives only until the exec runs again.
static swashm_Result settle(File *f, swashm_Result r, Arena *a)
{
    swashm_Instance *inst = r.instance;
    for (i32 n = 0; r.status==SWASHM_YIELDED && r.resumable && n<MAXYIELDS;
         n++) {
        r    = swashm_resume(f->exec);
        inst = r.instance ? r.instance : inst;
    }
    r.instance = inst;
    r.message  = toswashm(concat(a, fromswashm(r.message), {}));
    if (r.resumable) {
        swashm_abandon(f->exec);
    }
    return r;
}

// Resolve m's imports through the file's linker and instantiate it on
// the exec, the start function getting an action's fuel.
static swashm_Result makeinstance(File *f, swashm_Module *m, Arena *a)
{
    iz             n       = swashm_importcount(m);
    swashm_Extern *imports = alloc<swashm_Extern>(a, n);
    swashm_Result  r       = swashm_resolve(f->linker, m, imports, n);
    if (r.status != SWASHM_OK) {
        return r;
    }
    swashm_setfuel(f->exec, f->r->fuel);
    r = swashm_instantiate(f->exec, m, imports, n);
    return settle(f, r, a);
}

static void bindinst(File *f, Str name, Inst *in)
{
    if (name.data) {
        *upsert(&f->insts, name, f->perm) = in;
    }
    f->current = in;
}

// A failed instance: later commands that address it fail with why.
static void poison(File *f, Str name, Str why)
{
    Inst *in = alloc<Inst>(f->perm);
    in->why  = why;
    bindinst(f, name, in);
}

static b32 needexec(File *f, Cmd *c)
{
    if (f->exec) {
        return 1;
    }
    print(failed(f, c), ": no exec: the store could not be made\n");
    return 0;
}

// Instantiate m for a module or instance command, and bind the
// instance, or the poison of its failure, to name and as current.
static void instantiatecmd(File *f, Cmd *c, swashm_Module *m, Str name,
                           Arena *a)
{
    if (!needexec(f, c)) {
        poison(f, name, "no exec");
        return;
    }
    swashm_Result r = makeinstance(f, m, a);
    if (r.status != SWASHM_OK) {
        Output *o = failed(f, c);
        print(o, ": instantiation: ");
        printresult(o, r);
        print(o, "\n");
        poison(f, name, "the module failed to instantiate");
        return;
    } else if (!r.instance || swashm_instancestate(r.instance)!=SWASHM_READY) {
        print(failed(f, c), ": instantiation: ok, but no ready instance\n");
        poison(f, name, "the module failed to instantiate");
        return;
    }
    Inst *in = alloc<Inst>(f->perm);
    in->inst = r.instance;
    bindinst(f, name, in);
    passed(f, c);
}

// The outcome of an action.
struct Outcome {
    swashm_Result r;
    swashm_Val   *results;
    i32           nresults;
    i64           fuel;             // what an invoke used
    Str           error;            // if it could not run: why
    Str           what;             // and about what, or null
};

static Outcome act(File *f, Cmd *c, Arena *a)
{
    Outcome o  = {};
    Action *ac = &c->action;
    Inst   *in = f->current;
    if (ac->module.data) {
        Inst **p = upsert(&f->insts, ac->module, 0);
        in = p ? *p : 0;
        if (!in) {
            o.error = "unknown module";
            o.what  = ac->module;
            return o;
        }
    } else if (!in) {
        o.error = "no module instance";
        return o;
    }
    if (!in->inst) {
        o.error = in->why;
        return o;
    } else if (!f->exec) {
        o.error = "no exec";
        return o;
    }

    swashm_Extern e = swashm_export(in->inst, toswashm(ac->field));
    if (ac->get) {
        if (e.kind != SWASHM_EXTERN_GLOBAL) {
            o.error = "no global exported as";
            o.what  = ac->field;
            return o;
        }
        o.results    = alloc<swashm_Val>(a);
        o.results[0] = swashm_globalget(e.as.global);
        o.nresults   = 1;
        return o;
    } else if (e.kind != SWASHM_EXTERN_FUNC) {
        o.error = "no function exported as";
        o.what  = ac->field;
        return o;
    }

    swashm_Signature sig  = swashm_signature(swashm_functypeof(e.as.func));
    swashm_Val      *args = alloc<swashm_Val>(a, ac->nargs);
    for (iz i = 0; i < ac->nargs; i++) {
        Val *v = ac->args + i;
        args[i].type = v->type;
        args[i].as   = v->as;
        // A null takes the parameter's type, whatever its spelling
        if (v->ref==REF_NULL && i<sig.nparams && reffamily(sig.params[i])) {
            args[i].type = sig.params[i];
        }
    }
    o.nresults = sig.nresults>0 ? sig.nresults : 0;
    o.results  = alloc<swashm_Val>(a, o.nresults);
    swashm_setfuel(f->exec, f->r->fuel);
    swashm_Result r = swashm_call(f->exec, e.as.func, args, (i32)ac->nargs,
                                  o.results, o.nresults);
    o.r    = settle(f, r, a);
    o.fuel = f->r->fuel - swashm_fuel(f->exec);
    return o;
}

// Report an action that could not run. Returns 1 if it ran.
static b32 acted(File *f, Cmd *c, Outcome *o)
{
    if (!o->error.data) {
        return 1;
    }
    Output *out = failed(f, c);
    print(out, ": ");
    print(out, o->error);
    if (o->what.data) {
        print(out, " ");
        printq(out, o->what);
    }
    print(out, "\n");
    return 0;
}

static void printresults(Output *o, Cmd *c, Outcome *oc)
{
    print(o, "(");
    for (i32 i = 0; i < oc->nresults; i++) {
        if (i) {
            print(o, " ");
        }
        u8 lane = LANE_I32;
        if (c->nexpected) {
            lane = c->expected[i<c->nexpected ? i : 0].lane;
        }
        printgot(o, oc->results[i], lane);
    }
    print(o, ")");
}

static void printwants(Output *o, Cmd *c)
{
    print(o, c->either ? Str{"one of ("} : Str{"("});
    for (iz i = 0; i < c->nexpected; i++) {
        if (i) {
            print(o, " ");
        }
        printwant(o, c->expected+i);
    }
    print(o, ")");
}


// Commands

static void runmodule(File *f, Cmd *c, Arena tmp)
{
    if (c->istext) {
        skipped(f, c, "text module", {}, 0);
        return;
    }
    Loaded ld = loadwasm(f, c, f->perm, &tmp);
    b32    ok = loaded(f, c, &ld);
    if (ok && ld.ld.status!=SWASHM_OK) {
        Output *o = failed(f, c);
        print(o, ": ");
        printload(o, ld.ld);
        print(o, "\n");
        ok = 0;
    }
    if (!ok) {
        if (!c->isdef && !f->r->load) {
            poison(f, c->name, "the module failed to load");
        }
        return;
    }

    // As in 3.0's reference, a module is a definition and an instance,
    // each named in its own namespace
    swashm_Module *m = ld.ld.module;
    if (c->name.data) {
        *upsert(&f->defs, c->name, f->perm) = m;
    }
    f->lastdef = m;
    if (c->isdef || f->r->load) {
        passed(f, c);
        return;
    }
    instantiatecmd(f, c, m, c->name, &tmp);
}

static void runinstance(File *f, Cmd *c, Arena tmp)
{
    swashm_Module *m = f->lastdef;
    if (c->definition.data) {
        swashm_Module **p = upsert(&f->defs, c->definition, 0);
        m = p ? *p : 0;
    }
    if (!m) {
        Output *o = failed(f, c);
        print(o, ": unknown module definition");
        if (c->definition.data) {
            print(o, " ");
            printq(o, c->definition);
        }
        print(o, "\n");
        if (!f->r->load) {
            poison(f, c->instance, "its module definition is unknown");
        }
        return;
    } else if (f->r->load) {
        notrun(f, c);
        return;
    }
    instantiatecmd(f, c, m, c->instance, &tmp);
}

// Not a test: counted only when it fails.
static void runregister(File *f, Cmd *c)
{
    if (f->r->load) {
        return;
    }
    Inst *in = f->current;
    if (c->name.data) {
        Inst **p = upsert(&f->insts, c->name, 0);
        in = p ? *p : 0;
    }
    Output *o = 0;
    if (!in) {
        o = failed(f, c);
        print(o, ": unknown module");
        if (c->name.data) {
            print(o, " ");
            printq(o, c->name);
        }
    } else if (!in->inst) {
        o = failed(f, c);
        print(o, ": ");
        print(o, in->why);
    } else {
        i32 s = swashm_defineinstance(f->linker, toswashm(c->as), in->inst);
        if (s != SWASHM_OK) {
            o = failed(f, c);
            print(o, ": ");
            print(o, fromswashm(swashm_statusname(s)));
        } else if (f->r->verbose) {
            o = report(f, c, "passed");
        }
    }
    if (o) {
        print(o, "\n");
    }
}

static void runaction(File *f, Cmd *c, Arena tmp)
{
    Outcome o = act(f, c, &tmp);
    if (!acted(f, c, &o)) {
        return;
    } else if (o.r.status == SWASHM_OK) {
        passedfuel(f, c, o.fuel);
        return;
    }
    Output *out = failed(f, c);
    print(out, ": got ");
    printresult(out, o.r);
    print(out, "\n");
}

static void runreturn(File *f, Cmd *c, Arena tmp)
{
    Outcome o = act(f, c, &tmp);
    if (!acted(f, c, &o)) {
        return;
    }
    b32 ok = o.r.status == SWASHM_OK;
    if (ok && c->either) {
        b32 any = 0;
        for (iz i = 0; o.nresults==1 && i<c->nexpected; i++) {
            any |= matchval(c->expected+i, o.results[0]);
        }
        ok = any;
    } else if (ok) {
        ok = o.nresults == c->nexpected;
        for (iz i = 0; ok && i<c->nexpected; i++) {
            ok = matchval(c->expected+i, o.results[i]);
        }
    }
    if (ok) {
        passedfuel(f, c, o.fuel);
        return;
    }
    Output *out = failed(f, c);
    print(out, ": got ");
    if (o.r.status != SWASHM_OK) {
        printresult(out, o.r);
    } else {
        printresults(out, c, &o);
    }
    print(out, ", want ");
    printwants(out, c);
    print(out, "\n");
}

// assert_trap (want TRAP) and assert_exhaustion (want EXHAUSTED); the
// text "out of fuel" wants OUTOFFUEL instead.
static void runtrap(File *f, Cmd *c, Arena tmp, i32 want)
{
    Outcome o = act(f, c, &tmp);
    if (!acted(f, c, &o)) {
        return;
    }
    b32 fuelout = wantsfuelout(c->text);
    b32 ok      = 0;
    if (fuelout) {
        ok = o.r.status == SWASHM_OUTOFFUEL;
    } else if (want == SWASHM_TRAP) {
        ok = trapmatches(o.r, c->text);
    } else {
        ok = o.r.status == want;
    }
    if (ok) {
        passed(f, c);
        return;
    }
    Output *out = failed(f, c);
    print(out, ": got ");
    if (o.r.status == SWASHM_OK) {
        print(out, "results ");
        printresults(out, c, &o);
    } else {
        printresult(out, o.r);
    }
    if (fuelout) {
        print(out, ", want out of fuel\n");
        return;
    }
    print(out, want==SWASHM_TRAP ? Str{", want trap "} : Str{", want "});
    printq(out, c->text);
    print(out, "\n");
}

static void runexception(File *f, Cmd *c, Arena tmp)
{
    Outcome o = act(f, c, &tmp);
    if (!acted(f, c, &o)) {
        return;
    } else if (o.r.status == SWASHM_EXCEPTION) {
        passed(f, c);
        return;
    }
    Output *out = failed(f, c);
    print(out, ": got ");
    printresult(out, o.r);
    print(out, ", want an uncaught exception\n");
}

// The right category of error: passed if its message starts with the
// expected text, else a text mismatch, counted under text and passed,
// or failed under --strict-text. Returns the open report line of a
// mismatch, for the caller to finish with ": got X, want TEXT\n", or 0.
static Output *categorymatch(File *f, Cmd *c, Str message)
{
    if (startswith(message, c->text)) {
        passed(f, c);
        return 0;
    }
    f->n.text++;
    f->n.total[c->kind]++;
    if (f->r->stricttext) {
        f->n.failed++;
    } else {
        f->n.passed[c->kind]++;
    }
    return report(f, c, "text");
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
        Output *o = categorymatch(f, c, fromswashm(ld.ld.message));
        if (o) {
            print(o, ": got ");
            printload(o, ld.ld);
            print(o, ", want ");
            printq(o, c->text);
            print(o, "\n");
        }
        return;
    }

    Output *o = 0;
    if (got==SWASHM_MALFORMED || got==SWASHM_INVALID) {
        f->n.total[c->kind]++;
        f->n.swaps++;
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

// Load the module of an assert_unlinkable or assert_uninstantiable into
// the file's arena, where a failed instance may still need it. Returns
// null after reporting a failure.
static swashm_Module *loadforlink(File *f, Cmd *c, Arena *tmp, Str want)
{
    Loaded ld = loadwasm(f, c, f->perm, tmp);
    if (!loaded(f, c, &ld)) {
        return 0;
    } else if (ld.ld.status != SWASHM_OK) {
        Output *o = failed(f, c);
        print(o, ": got ");
        printload(o, ld.ld);
        print(o, ", want ");
        print(o, want);
        print(o, " ");
        printq(o, c->text);
        print(o, "\n");
        return 0;
    }
    return needexec(f, c) ? ld.ld.module : 0;
}

static void rununlinkable(File *f, Cmd *c, Arena tmp)
{
    if (c->istext) {
        skipped(f, c, "text module", {}, 0);
        return;
    } else if (f->r->load) {
        notrun(f, c);
        return;
    }
    swashm_Module *m = loadforlink(f, c, &tmp, "link error");
    if (!m) {
        return;
    }
    swashm_Result r = makeinstance(f, m, &tmp);
    Output       *o = 0;
    if (r.status == SWASHM_LINKERR) {
        o = categorymatch(f, c, fromswashm(r.message));
    } else {
        o = failed(f, c);
    }
    if (o) {
        print(o, ": got ");
        printresult(o, r);
        print(o, ", want link error ");
        printq(o, c->text);
        print(o, "\n");
    }
}

static void rununinstantiable(File *f, Cmd *c, Arena tmp)
{
    if (c->istext) {
        skipped(f, c, "text module", {}, 0);
        return;
    } else if (f->r->load) {
        notrun(f, c);
        return;
    }
    swashm_Module *m = loadforlink(f, c, &tmp, "trap");
    if (!m) {
        return;
    }
    swashm_Result r = makeinstance(f, m, &tmp);
    b32 isfailed = r.instance &&
                   swashm_instancestate(r.instance)==SWASHM_FAILED;
    if (trapmatches(r, c->text) && isfailed) {
        passed(f, c);
        return;
    }
    Output *o = failed(f, c);
    print(o, ": got ");
    printresult(o, r);
    if (r.status==SWASHM_TRAP && !isfailed) {
        print(o, ", the instance not failed");
    }
    print(o, ", want trap ");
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
    } else if (c->unsupported.data) {
        skipped(f, c, "unsupported value type", c->unsupported, 1);
        return;
    }

    switch (c->kind) {
    case CMD_MODULE:         runmodule(f, c, tmp);                    return;
    case CMD_INSTANCE:       runinstance(f, c, tmp);                  return;
    case CMD_REGISTER:       runregister(f, c);                       return;
    case CMD_MALFORMED:      runreject(f, c, tmp, SWASHM_MALFORMED);  return;
    case CMD_INVALID:        runreject(f, c, tmp, SWASHM_INVALID);    return;
    case CMD_UNLINKABLE:     rununlinkable(f, c, tmp);                return;
    case CMD_UNINSTANTIABLE: rununinstantiable(f, c, tmp);            return;
    case CMD_EXCEPTION:
        if (f->r->level == 20) {
            skipped(f, c, "assert_exception in a 2.0 run", {}, 0);
            return;
        }
        break;
    }
    if (f->r->load) {
        notrun(f, c);
        return;
    }
    switch (c->kind) {
    case CMD_ACTION:     runaction(f, c, tmp);                   return;
    case CMD_RETURN:     runreturn(f, c, tmp);                   return;
    case CMD_TRAP:       runtrap(f, c, tmp, SWASHM_TRAP);        return;
    case CMD_EXHAUSTION: runtrap(f, c, tmp, SWASHM_EXHAUSTED);   return;
    case CMD_EXCEPTION:  runexception(f, c, tmp);                return;
    }
}

// From module P/T to commands C, as in summary and total lines.
static void printcounts(Output *o, Counts *n)
{
    for (i32 k = 0; k < CMD_NKINDS; k++) {
        if (k != CMD_REGISTER) {
            print(o, " ");
            print(o, cmdnames[k]);
            print(o, " ");
            print(o, n->passed[k]);
            print(o, "/");
            print(o, n->total[k]);
        }
    }
    print(o, " failed ");
    print(o, n->failed);
    print(o, " swaps ");
    print(o, n->swaps);
    print(o, " text ");
    print(o, n->text);
    print(o, " skipped ");
    print(o, n->skipped);
    print(o, " commands ");
    print(o, commands(n));
}

static void summary(File *f)
{
    Output *o = f->out;
    print(o, f->path);
    print(o, ": summary:");
    printcounts(o, &f->n);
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
// keeps using for its state. A file that runs adds its counts to the
// runner's total.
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
    Json *cmds = jsonget(jr.root, "commands");
    if (!cmds || cmds->type!=JSON_ARRAY) {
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
    if (!r->load) {
        // From M2 on a store always works: no store is a failure, never
        // a skip, and each command needing one fails too.
        Setup s = setupstore(&f);
        if (s.status == SETUP_FAILED) {
            print(o, path);
            print(o, ": setup failed: ");
            print(o, s.what);
            print(o, "\n");
            f.n.failed++;
        }
    }

    for (Json *j = cmds->child; j; j = j->next) {
        Arena tmp = r->scratch;
        Cmd   c   = parsecmd(&tmp, j);
        if (r->line && c.line>r->line) {
            break;
        }
        runcmd(&f, &c, tmp);
    }

    summary(&f);
    addcounts(&r->total, &f.n);
    return f.n.failed || f.overbound || (r->strictswaps && f.n.swaps) ? 1 : 0;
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


// Self-test (--self-test): the runner's own logic, apart from the
// library where it can be, and with it where execution exists.

struct Checks {
    Output *o;
    i64     run;
    i64     failed;
};

static void check(Checks *k, b32 ok, Str what)
{
    k->run++;
    if (!ok) {
        k->failed++;
        print(k->o, "selftest: failed: ");
        print(k->o, what);
        print(k->o, "\n");
    }
}

// One command parsed from JSON text.
static Cmd testcmd(Arena *a, Str json)
{
    JsonResult jr = jsonparse(a, json);
    if (!jr.root) {
        Cmd c  = {};
        c.kind = CMD_UNKNOWN;
        c.bad  = "selftest: bad JSON";
        return c;
    }
    return parsecmd(a, jr.root);
}

static swashm_Val testval(swashm_Type t, u64 bits)
{
    swashm_Val v = {};
    v.type = t;
    if (t==SWASHM_I32 || t==SWASHM_F32) {
        v.as.f32 = (u32)bits;
    } else if (reffamily(t)) {
        v.as.ref = bits;
    } else {
        v.as.f64 = bits;
    }
    return v;
}

static swashm_Val testv128(u32 a, u32 b, u32 c, u32 d)
{
    swashm_Val v = {};
    v.type = SWASHM_V128;
    u32 lanes[] = {a, b, c, d};
    for (i32 i = 0; i < 16; i++) {
        v.as.v128.bytes[i] = (u8)(lanes[i/4] >> (8*(i%4)));
    }
    return v;
}

struct NanCase {
    u64 bits;
    i32 width;
    b32 canon;
    b32 arith;
};

static void testvalues(Checks *k, Arena a)
{
    check(k, parsebits("4294967295", 32).ok, "parsebits: u32 max");
    check(k, !parsebits("4294967296", 32).ok, "parsebits: u32 overflow");
    U64 m1 = parsebits("-1", 32);
    check(k, m1.ok && m1.value==0xffffffff, "parsebits: -1 wraps");
    U64 mn = parsebits("-2147483648", 32);
    check(k, mn.ok && mn.value==0x80000000, "parsebits: i32 min");
    U64 u = parsebits("18446744073709551615", 64);
    check(k, u.ok && u.value==~(u64)0, "parsebits: u64 max");
    check(k, !parsebits("18446744073709551616", 64).ok,
          "parsebits: u64 overflow");
    check(k, !parsebits("", 32).ok && !parsebits("-", 32).ok &&
             !parsebits("1x", 32).ok && !parsebits(" 1", 32).ok,
          "parsebits: junk");

    static NanCase nans[] = {
        {0x7fc00000, 32, 1, 1},
        {0xffc00000, 32, 1, 1},
        {0x7fc00001, 32, 0, 1},
        {0xffe00000, 32, 0, 1},
        {0x7fa00000, 32, 0, 0},     // signaling
        {0x7f800000, 32, 0, 0},     // infinity
        {0x3f800000, 32, 0, 0},
        {0x7ff8000000000000, 64, 1, 1},
        {0xfff8000000000000, 64, 1, 1},
        {0x7ff8000000000001, 64, 0, 1},
        {0x7ff4000000000000, 64, 0, 0},
        {0x7ff0000000000000, 64, 0, 0},
        {0x000000007fc00000, 64, 0, 0},
    };
    for (iz i = 0; i < countof(nans); i++) {
        NanCase *n = nans + i;
        check(k, iscanonnan(n->bits, n->width)==n->canon,
              "nan:canonical classification");
        check(k, isarithnan(n->bits, n->width)==n->arith,
              "nan:arithmetic classification");
        check(k, matchfloat(PAT_EXACT, n->bits, n->bits, n->width),
              "exact bits match");
    }

    Cmd c = testcmd(&a,
        "{\"type\":\"assert_return\",\"line\":7,\"action\":{"
        "\"type\":\"invoke\",\"module\":\"$M\",\"field\":\"f\\u0000g\","
        "\"args\":["
        "{\"type\":\"i32\",\"value\":\"-1\"},"
        "{\"type\":\"externref\",\"value\":\"0\"},"
        "{\"type\":\"funcref\",\"value\":\"null\"},"
        "{\"type\":\"v128\",\"lane_type\":\"i16\",\"value\":"
        "[\"1\",\"2\",\"3\",\"4\",\"5\",\"6\",\"7\",\"65535\"]},"
        "{\"type\":\"f64\",\"value\":\"9221120237041090561\"}]},"
        "\"expected\":["
        "{\"type\":\"f32\",\"value\":\"nan:canonical\"},"
        "{\"type\":\"f64\",\"value\":\"nan:arithmetic\"},"
        "{\"type\":\"funcref\",\"value\":\"0\"},"
        "{\"type\":\"externref\",\"value\":\"null\"},"
        "{\"type\":\"v128\",\"lane_type\":\"f32\",\"value\":"
        "[\"nan:canonical\",\"1065353216\",\"nan:arithmetic\",\"0\"]},"
        "{\"type\":\"externref\",\"value\":\"0\"},"
        "{\"type\":\"i64\",\"value\":\"18446744073709551615\"}]}");
    check(k, !c.bad.data && !c.unsupported.data && c.kind==CMD_RETURN &&
             c.line==7, "parse assert_return");
    check(k, c.action.module=="$M" && c.action.field==Str{"f\0g"},
          "action module and field, with NUL");
    check(k, c.action.nargs==5 && c.nexpected==7, "argument counts");
    if (c.action.nargs==5 && c.nexpected==7) {
        Val *x = c.action.args;
        check(k, x[0].type==SWASHM_I32 && x[0].as.f32==0xffffffff,
              "i32 argument");
        check(k, x[1].type==SWASHM_EXTERNREF && x[1].ref==REF_HOST &&
                 x[1].as.ref==swashm_externref(0), "externref 0 argument");
        check(k, x[2].type==SWASHM_FUNCREF && x[2].ref==REF_NULL &&
                 !x[2].as.func, "funcref null argument");
        check(k, x[3].type==SWASHM_V128 && x[3].lane==LANE_I16 &&
                 x[3].as.v128.bytes[0]==1 && x[3].as.v128.bytes[1]==0 &&
                 x[3].as.v128.bytes[12]==7 && x[3].as.v128.bytes[14]==0xff &&
                 x[3].as.v128.bytes[15]==0xff, "v128 i16 argument");
        check(k, x[4].as.f64==0x7ff8000000000001, "f64 NaN argument bits");

        Val *w = c.expected;
        i32  dummy;
        swashm_Val fn = {};
        fn.type    = SWASHM_FUNCREF;
        fn.as.func = (swashm_Func *)(void *)&dummy;
        check(k, matchval(w+0, testval(SWASHM_F32, 0xffc00000)),
              "nan:canonical matches -nan");
        check(k, !matchval(w+0, testval(SWASHM_F32, 0x7fc00001)),
              "nan:canonical rejects a payload");
        check(k, !matchval(w+0, testval(SWASHM_F64, 0x7ff8000000000000)),
              "nan:canonical rejects another type");
        check(k, matchval(w+1, testval(SWASHM_F64, 0xfff8000000000001)),
              "nan:arithmetic matches a quiet payload");
        check(k, !matchval(w+1, testval(SWASHM_F64, 0x7ff0000000000001)),
              "nan:arithmetic rejects a signaling NaN");
        check(k, matchval(w+2, fn), "funcref 0 matches any function");
        check(k, !matchval(w+2, testval(SWASHM_FUNCREF, 0)),
              "funcref 0 rejects null");
        check(k, !matchval(w+2, testval(SWASHM_EXTERNREF,
                                        swashm_externref(1))),
              "funcref 0 rejects an externref");
        check(k, matchval(w+3, testval(SWASHM_EXTERNREF, 0)),
              "externref null matches null");
        check(k, !matchval(w+3, testval(SWASHM_EXTERNREF,
                                        swashm_externref(0))),
              "externref null rejects payload 0");
        check(k, matchval(w+4, testv128(0xffc00000, 0x3f800000,
                                        0x7fc00123, 0)),
              "v128 lanes with NaN patterns");
        check(k, !matchval(w+4, testv128(0x7fc00000, 0x3f800000,
                                         0x7fc00000, 0x80000000)),
              "v128 lanes: -0 is not 0");
        check(k, !matchval(w+4, testv128(0x7fa00000, 0x3f800000,
                                         0x7fc00000, 0)),
              "v128 lanes: signaling is not canonical");
        check(k, matchval(w+5, testval(SWASHM_EXTERNREF,
                                       swashm_externref(0))),
              "externref 0 matches payload 0");
        check(k, !matchval(w+5, testval(SWASHM_EXTERNREF, 0)),
              "externref 0 rejects null");
        check(k, matchval(w+6, testval(SWASHM_I64, ~(u64)0)), "i64 bits");
        check(k, !matchval(w+6, testval(SWASHM_F64, ~(u64)0)),
              "i64 rejects f64");
    }

    c = testcmd(&a,
        "{\"type\":\"assert_return\",\"line\":1,\"action\":{"
        "\"type\":\"invoke\",\"field\":\"f\",\"args\":[]},\"expected\":["
        "{\"type\":\"refnull\"},{\"type\":\"nullexternref\"},"
        "{\"type\":\"funcref\"}]}");
    check(k, !c.bad.data && c.nexpected==3, "parse null spellings");
    if (c.nexpected == 3) {
        i32 dummy;
        swashm_Val fn = {};
        fn.type    = SWASHM_FUNCREF;
        fn.as.func = (swashm_Func *)(void *)&dummy;
        Val *w = c.expected;
        check(k, matchval(w+0, testval(SWASHM_FUNCREF, 0)) &&
                 matchval(w+0, testval(SWASHM_EXTERNREF, 0)),
              "refnull matches any null");
        check(k, !matchval(w+0, testval(SWASHM_I32, 0)) &&
                 !matchval(w+0, fn), "refnull rejects others");
        check(k, matchval(w+1, testval(SWASHM_EXTERNREF, 0)) &&
                 !matchval(w+1, testval(SWASHM_FUNCREF, 0)),
              "nullexternref is an extern null");
        check(k, matchval(w+2, fn) && !matchval(w+2, testval(SWASHM_FUNCREF, 0)),
              "a value-less funcref is any non-null");
    }

    c = testcmd(&a,
        "{\"type\":\"action\",\"line\":1,\"action\":{\"type\":\"invoke\","
        "\"field\":\"f\",\"args\":[{\"type\":\"f32\","
        "\"value\":\"nan:canonical\"}]},\"expected\":[]}");
    check(k, c.bad.data != 0, "a NaN pattern argument is bad");
    c = testcmd(&a,
        "{\"type\":\"action\",\"line\":1,\"action\":{\"type\":\"invoke\","
        "\"field\":\"f\",\"args\":[{\"type\":\"funcref\","
        "\"value\":\"0\"}]},\"expected\":[]}");
    check(k, c.unsupported.data != 0, "a funcref argument is unsupported");
    c = testcmd(&a,
        "{\"type\":\"action\",\"line\":1,\"action\":{\"type\":\"invoke\","
        "\"field\":\"f\",\"args\":[{\"type\":\"v128\",\"lane_type\":\"i64\","
        "\"value\":[\"1\"]}]},\"expected\":[]}");
    check(k, c.bad.data != 0, "a short v128 is bad");
    c = testcmd(&a,
        "{\"type\":\"action\",\"line\":1,\"action\":{\"type\":\"invoke\","
        "\"field\":\"f\",\"args\":[{\"type\":\"i32\","
        "\"value\":\"4294967296\"}]},\"expected\":[]}");
    check(k, c.bad.data != 0, "an i32 out of range is bad");
    c = testcmd(&a,
        "{\"type\":\"action\",\"line\":1,\"action\":{\"type\":\"invoke\","
        "\"field\":\"f\",\"args\":[{\"type\":\"anyref\","
        "\"value\":\"null\"}]},\"expected\":[]}");
    check(k, !c.bad.data && c.unsupported=="anyref",
          "an unknown value type is unsupported");
}

static void testcommands(Checks *k, Arena a)
{
    Cmd c = testcmd(&a,
        "{\"type\":\"register\",\"line\":3,\"name\":\"$M\",\"as\":\"reg\"}");
    check(k, c.kind==CMD_REGISTER && c.name=="$M" && c.as=="reg",
          "parse register");
    c = testcmd(&a, "{\"type\":\"register\",\"line\":3}");
    check(k, c.kind==CMD_REGISTER && c.bad.data, "register needs as");
    c = testcmd(&a,
        "{\"type\":\"module\",\"name\":\"$D\",\"line\":4,"
        "\"filename\":\"x.0.wasm\",\"definition\":\"true\"}");
    check(k, c.kind==CMD_MODULE && c.isdef && c.name=="$D" &&
             !c.istext && c.filename=="x.0.wasm", "parse module definition");
    c = testcmd(&a,
        "{\"type\":\"instance\",\"line\":5,\"instance\":\"$I\","
        "\"definition\":\"$D\"}");
    check(k, c.kind==CMD_INSTANCE && c.instance=="$I" &&
             c.definition=="$D", "parse instance");
    c = testcmd(&a,
        "{\"type\":\"assert_trap\",\"line\":6,\"action\":{\"type\":"
        "\"invoke\",\"field\":\"f\",\"args\":[]},\"text\":\"unreachable\","
        "\"expected\":[]}");
    check(k, c.kind==CMD_TRAP && c.text=="unreachable" &&
             c.action.field=="f", "parse assert_trap");
    c = testcmd(&a,
        "{\"type\":\"assert_return\",\"line\":8,\"action\":{\"type\":"
        "\"get\",\"module\":\"$G\",\"field\":\"g\"},\"expected\":["
        "{\"type\":\"i32\",\"value\":\"1\"}]}");
    check(k, c.kind==CMD_RETURN && c.action.get && c.action.module=="$G",
          "parse get");
    c = testcmd(&a,
        "{\"type\":\"assert_return\",\"line\":9,\"action\":{\"type\":"
        "\"invoke\",\"field\":\"f\",\"args\":[]},\"either\":["
        "{\"type\":\"i32\",\"value\":\"1\"},"
        "{\"type\":\"i32\",\"value\":\"2\"}]}");
    check(k, c.kind==CMD_RETURN && c.either && c.nexpected==2,
          "parse either");
    c = testcmd(&a,
        "{\"type\":\"assert_exception\",\"line\":10,\"action\":{\"type\":"
        "\"invoke\",\"field\":\"f\",\"args\":[]},\"expected\":[]}");
    check(k, c.kind==CMD_EXCEPTION && !c.bad.data, "parse assert_exception");
    c = testcmd(&a,
        "{\"type\":\"assert_invalid\",\"line\":11,\"filename\":\"x.1.wat\","
        "\"text\":\"t\",\"module_type\":\"text\"}");
    check(k, c.kind==CMD_INVALID && c.istext, "parse a text module");
    c = testcmd(&a,
        "{\"type\":\"assert_unlinkable\",\"line\":12,\"filename\":"
        "\"x.2.wasm\",\"text\":\"unknown import\",\"module_type\":"
        "\"binary\"}");
    check(k, c.kind==CMD_UNLINKABLE && !c.istext && c.text=="unknown import",
          "parse assert_unlinkable");
    c = testcmd(&a,
        "{\"type\":\"assert_return_canonical_nan\",\"line\":13}");
    check(k, c.kind==CMD_UNKNOWN && !c.bad.data, "unknown command type");
}

static void testtraps(Checks *k)
{
    swashm_Result r = {};
    r.status  = SWASHM_TRAP;
    r.trap    = SWASHM_TRAP_UNINITIALIZED;
    r.message = swashm_str("uninitialized element");
    check(k, trapmatches(r, "uninitialized element 2"),
          "trap: the text's detail");
    check(k, !trapmatches(r, "undefined element"), "trap: another text");
    r.trap    = SWASHM_TRAP_TABLE;
    r.message = swashm_str("out of bounds table access");
    check(k, trapmatches(r, "out of bounds"), "trap: out of bounds, table");
    check(k, !trapmatches(r, "out of bounds memory access"),
          "trap: table is not memory");
    r.trap    = SWASHM_TRAP_MEMORY;
    r.message = swashm_str("");
    check(k, trapmatches(r, "out of bounds"), "trap: out of bounds, memory");
    check(k, trapmatches(r, "out of bounds memory access"),
          "trap: by code alone");
    r.trap = SWASHM_TRAP_DIVZERO;
    check(k, trapmatches(r, "integer divide by zero") &&
             !trapmatches(r, "integer overflow"), "trap: codes differ");
    r.trap    = SWASHM_TRAP_HOST;
    r.message = swashm_str("custom host trap");
    check(k, trapmatches(r, "custom host trap"), "trap: a host message");
    check(k, !trapmatches(r, "unreachable"), "trap: a host trap's code");
    r.message = swashm_str("unreachable");
    check(k, trapmatches(r, "unreachable"), "trap: passed on by a host");
    r.trap    = SWASHM_TRAP_NULLEXN;
    r.message = swashm_str("");
    check(k, !trapmatches(r, "null reference"), "trap: null reference");
    r.status = SWASHM_EXHAUSTED;
    r.trap   = 0;
    check(k, !trapmatches(r, "call stack exhausted"), "trap: not a trap");
    check(k, wantsfuelout("out of fuel") &&
             !wantsfuelout("call stack exhausted"), "out of fuel text");
}

// A module of spectest's memory, table and global_i32, and swashm's
// fuel, exporting each as mem, tab, g and fuel.
static u8 hostmodule[] = {
    0, 'a', 's', 'm', 1, 0, 0, 0,
    1, 5, 1, 0x60, 0, 1, 0x7e,                      // type: [] -> [i64]
    2, 0x4c, 4,                                     // import: 4
    8, 's', 'p', 'e', 'c', 't', 'e', 's', 't',
    6, 'm', 'e', 'm', 'o', 'r', 'y', 2, 0, 1,       // (memory 1)
    8, 's', 'p', 'e', 'c', 't', 'e', 's', 't',
    5, 't', 'a', 'b', 'l', 'e', 1, 0x70, 0, 10,     // (table 10 funcref)
    8, 's', 'p', 'e', 'c', 't', 'e', 's', 't',
    10, 'g', 'l', 'o', 'b', 'a', 'l', '_', 'i', '3', '2',
    3, 0x7f, 0,                                     // (global i32)
    6, 's', 'w', 'a', 's', 'h', 'm',
    4, 'f', 'u', 'e', 'l', 0, 0,                    // (func (type 0))
    7, 0x18, 4,                                     // export: 4
    3, 'm', 'e', 'm', 2, 0,
    3, 't', 'a', 'b', 1, 0,
    1, 'g', 3, 0,
    4, 'f', 'u', 'e', 'l', 0, 0,
};

// Imports spectest's memory as a function: incompatible.
static u8 kindmodule[] = {
    0, 'a', 's', 'm', 1, 0, 0, 0,
    1, 4, 1, 0x60, 0, 0,                            // type: [] -> []
    2, 0x13, 1,
    8, 's', 'p', 'e', 'c', 't', 'e', 's', 't',
    6, 'm', 'e', 'm', 'o', 'r', 'y', 0, 0,
};

// Imports a name spectest doesn't have: unknown.
static u8 unknownmodule[] = {
    0, 'a', 's', 'm', 1, 0, 0, 0,
    1, 4, 1, 0x60, 0, 0,
    2, 0x11, 1,
    8, 's', 'p', 'e', 'c', 't', 'e', 's', 't',
    4, 'n', 'o', 'p', 'e', 0, 0,
};

static swashm_Module *testload(Arena *perm, Arena scratch, u8 *b, iz len)
{
    swashm_Arena p = {perm->beg, perm->end};
    swashm_Arena s = {scratch.beg, scratch.end};
    swashm_Load ld = swashm_load(&p, s, {b, len}, 0);
    perm->beg = p.beg;
    return ld.module;
}

// The host modules, through the library, when it makes a store.
static void testhosts(Checks *k, Runner *sr, Arena a)
{
    // Modules first: their arena must outlive the store
    iz    quarter = (a.end - a.beg)/4;
    Arena scratch = {a.end-quarter, a.end};
    a.end = scratch.beg;
    swashm_Module *hm = testload(&a, scratch, hostmodule,
                                 countof(hostmodule));
    swashm_Module *km = testload(&a, scratch, kindmodule,
                                 countof(kindmodule));
    swashm_Module *um = testload(&a, scratch, unknownmodule,
                                 countof(unknownmodule));
    check(k, hm && km && um, "selftest modules load");
    if (!hm || !km || !um) {
        return;
    }

    Runner xr = *sr;
    iz half   = (a.end - a.beg)/2;
    xr.region = {a.end-half, a.end};
    a.end     = xr.region.beg;
    File f    = {};
    f.r       = &xr;
    f.out     = sr->out;
    f.perm    = &a;
    f.src     = "selftest";
    Setup s   = setupstore(&f);
    check(k, s.status == SETUP_OK, "setupstore");
    if (s.status != SETUP_OK) {
        return;
    }

    swashm_Result r = makeinstance(&f, hm, &scratch);
    check(k, r.status==SWASHM_OK && r.instance, "instantiate on spectest");
    if (r.status != SWASHM_OK) {
        return;
    }
    swashm_ExternType mt = swashm_externtype(
        swashm_export(r.instance, swashm_str("mem")));
    check(k, mt.kind==SWASHM_EXTERN_MEMORY && mt.min==SPECTEST_MEMMIN &&
             mt.max==SPECTEST_MEMMAX && (mt.flags & SWASHM_HASMAX),
          "spectest memory is 1 to 2 pages");
    swashm_ExternType tt = swashm_externtype(
        swashm_export(r.instance, swashm_str("tab")));
    check(k, tt.kind==SWASHM_EXTERN_TABLE && tt.min==SPECTEST_TABLEMIN &&
             tt.max==SPECTEST_TABLEMAX && (tt.flags & SWASHM_HASMAX) &&
             (tt.type & 0xff)==SWASHM_FUNCREF,
          "spectest table is funcref 10 to 20");
    swashm_Extern g = swashm_export(r.instance, swashm_str("g"));
    swashm_Val    v = {};
    if (g.kind == SWASHM_EXTERN_GLOBAL) {
        v = swashm_globalget(g.as.global);
    }
    check(k, v.type==SWASHM_I32 && v.as.i32==666, "spectest global_i32");

    swashm_Extern fu = swashm_export(r.instance, swashm_str("fuel"));
    swashm_Val    res = {};
    swashm_setfuel(f.exec, 1000);
    r = {};
    r.status = SWASHM_BADCALL;
    if (fu.kind == SWASHM_EXTERN_FUNC) {
        r = swashm_call(f.exec, fu.as.func, 0, 0, &res, 1);
    }
    check(k, r.status==SWASHM_OK && res.type==SWASHM_I64 &&
             res.as.i64>0 && res.as.i64<=1000, "swashm fuel");

    r = makeinstance(&f, km, &scratch);
    check(k, r.status==SWASHM_LINKERR &&
             startswith(fromswashm(r.message), "incompatible import type"),
          "the linker ignores the import's kind");
    r = makeinstance(&f, um, &scratch);
    check(k, r.status==SWASHM_LINKERR &&
             startswith(fromswashm(r.message), "unknown import"),
          "unknown spectest names");
}

// The worse of two exit statuses, in the order 2, 1, 0, 77.
[[maybe_unused]] static i32 worse(i32 a, i32 b)
{
    i32 ra = a==2 ? 3 : a==1 ? 2 : a==0 ? 1 : 0;
    i32 rb = b==2 ? 3 : b==1 ? 2 : b==0 ? 1 : 0;
    return ra>=rb ? a : b;
}

// The run's status after its --expect options: one that did not hold
// fails the run even when every file was unrunnable (77), so a run that
// skipped everything cannot pass a count gate.
[[maybe_unused]] static i32 expectstatus(i32 status, b32 held)
{
    return held ? status : worse(status, 1);
}

// A script whose commands all fail cleanly without an exec: no module
// file, no store.
static Str noexecscript =
    "{\"source_filename\":\"selftest.wast\",\"commands\":[\n"
    "{\"type\":\"module\",\"line\":1,"
    "\"filename\":\"swashm-selftest-missing.0.wasm\"},\n"
    "{\"type\":\"action\",\"line\":2,\"action\":{\"type\":\"invoke\","
    "\"field\":\"f\",\"args\":[]},\"expected\":[]},\n"
    "{\"type\":\"assert_return\",\"line\":3,\"action\":{\"type\":"
    "\"invoke\",\"module\":\"$M\",\"field\":\"f\",\"args\":[]},"
    "\"expected\":[]},\n"
    "{\"type\":\"register\",\"line\":4,\"as\":\"m\"},\n"
    "{\"type\":\"assert_trap\",\"line\":5,\"action\":{\"type\":"
    "\"invoke\",\"field\":\"f\",\"args\":[]},\"text\":\"unreachable\","
    "\"expected\":[]},\n"
    "{\"type\":\"assert_exhaustion\",\"line\":6,\"action\":{\"type\":"
    "\"invoke\",\"field\":\"f\",\"args\":[]},\"text\":"
    "\"call stack exhausted\",\"expected\":[]},\n"
    "{\"type\":\"assert_exception\",\"line\":7,\"action\":{\"type\":"
    "\"invoke\",\"field\":\"f\",\"args\":[]},\"expected\":[]},\n"
    "{\"type\":\"instance\",\"line\":8,\"instance\":\"$I\","
    "\"definition\":\"$D\"},\n"
    "{\"type\":\"assert_return\",\"line\":9,\"action\":{\"type\":"
    "\"get\",\"field\":\"g\"},\"expected\":[{\"type\":\"i32\","
    "\"value\":\"1\"}]},\n"
    "{\"type\":\"module\",\"line\":10,\"filename\":\"x.1.wat\","
    "\"module_type\":\"text\"},\n"
    "{\"type\":\"assert_unlinkable\",\"line\":11,\"filename\":"
    "\"x.2.wat\",\"text\":\"unknown import\",\"module_type\":\"text\"},\n"
    "{\"type\":\"bogus\",\"line\":12},\n"
    "{\"type\":\"assert_malformed\",\"line\":13,\"filename\":"
    "\"swashm-selftest-missing.3.wasm\",\"text\":\"x\","
    "\"module_type\":\"binary\"},\n"
    "{\"type\":\"assert_uninstantiable\",\"line\":14,\"filename\":"
    "\"swashm-selftest-missing.4.wasm\",\"text\":\"unreachable\","
    "\"module_type\":\"binary\"}\n"
    "]}\n";

// No store is a failure, never a skip (exit 77): the setup counts one
// failure, and every command needing an exec fails too.
static void testnoexec(Checks *k, Runner *sr)
{
    Runner r = *sr;
    r.region  = {};
    r.total   = {};
    i32 status = runjson(&r, "selftest.json", noexecscript, r.perm);
    check(k, status == 1, "no-exec script fails");
    check(k, r.total.failed == 11, "no-exec script: setup and 10 failed");
    check(k, r.total.skipped == 4, "no-exec script: 4 skipped");
    check(k, commands(&r.total) == 9, "no-exec script: 9 commands");
    check(k, allpassed(&r.total) == 0, "no-exec script: none passed");

    r.load  = 1;
    r.total = {};
    status  = runjson(&r, "selftest.json", noexecscript, r.perm);
    check(k, status == 1, "no-exec script fails under --load");
    check(k, commands(&r.total) == 9, "--load counts the same commands");
    check(k, r.total.notrun == 6, "--load skips 6 commands");
    check(k, r.total.failed == 3, "--load: 3 failed");
}

[[maybe_unused]] static i32 selftest(Runner *r, Arena a)
{
    Checks k = {};
    k.o = r->out;

    // Command output goes nowhere
    Runner sr  = *r;
    sr.out     = newoutput(&a, r->os, -1);
    sr.level   = 20;
    sr.fuel    = 1000;
    iz eighth  = (a.end - a.beg)/8;
    sr.scratch = {a.end-eighth, a.end};
    sr.perm    = {a.end-2*eighth, a.end-eighth};
    a.end      = sr.perm.beg;

    testvalues(&k, sr.scratch);
    testcommands(&k, sr.scratch);
    testtraps(&k);

    i32 nspectest = 0;
    for (iz i = 0; i < countof(hostfuncs); i++) {
        nspectest += hostfuncs[i].module == "spectest";
    }
    check(&k, nspectest == 7, "spectest has 7 print functions");
    check(&k, countof(spectestglobals)==4 && spectestglobals[0].bits==666 &&
              spectestglobals[1].bits==666, "spectest globals");

    testnoexec(&k, &sr);
    check(&k, expectstatus(77, 0) == 1, "--expect fails an unrunnable run");
    check(&k, expectstatus(77, 1) == 77, "--expect held: still unrunnable");
    check(&k, expectstatus(0, 0) == 1, "--expect fails a passing run");
    check(&k, expectstatus(2, 0) == 2, "--expect keeps an error");
    testhosts(&k, &sr, a);

    print(k.o, "selftest: ");
    print(k.o, k.run);
    print(k.o, " checks, ");
    print(k.o, k.failed);
    print(k.o, " failed\n");
    flush(k.o);
    return k.failed || k.o->err ? 1 : 0;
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
"  --fuel N         fuel per action and start function (2^34)\n"
"  --line N         stop before the first command after line N\n"
"  --expect-commands N, --expect-passed N\n"
"                   fail unless the totals over every file equal N\n"
"  --self-test      check the runner itself\n"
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

// An --expect option: 1 if it held (or was absent).
static b32 expected(Output *o, i64 want, i64 got, Str what)
{
    if (want<0 || want==got) {
        return 1;
    }
    print(o, "total: expected ");
    print(o, want);
    print(o, " ");
    print(o, what);
    print(o, ", got ");
    print(o, got);
    print(o, "\n");
    return 0;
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
    i64  expectcommands = -1;
    i64  expectpassed   = -1;
    b32  self   = 0;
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
                   a=="--census-work" || a=="--expect-commands" ||
                   a=="--expect-passed") {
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
            } else if (a == "--expect-commands") {
                expectcommands = n;
            } else if (a == "--expect-passed") {
                expectpassed = n;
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
        } else if (a == "--self-test") {
            self = 1;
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
    if (self) {
        return selftest(&r, mem);
    } else if (!nfiles) {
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

    // An eighth for each command's temporaries, including the load's
    // scratch arena; half for each file's store region; the rest for
    // each file's JSON, tree and modules. Pages stay untouched until
    // used, and the region, at the top, starts page-aligned.
    iz eighth = (mem.end - mem.beg)/8 & -(iz)4096;
    r.scratch = {mem.end-eighth, mem.end};
    r.region  = {mem.end-5*eighth, mem.end-eighth};
    r.perm    = {mem.beg, mem.end-5*eighth};

    i32 status     = 77;
    i64 ran        = 0;
    i64 unrunnable = 0;
    i64 errors     = 0;
    for (i32 i = 0; i < nfiles; i++) {
        i32 s = runfile(&r, files[i]);
        ran        += s==0 || s==1;
        unrunnable += s==77;
        errors     += s==2;
        status      = worse(status, s);
        flush(out);
    }

    if (nfiles>1 || expectcommands>=0 || expectpassed>=0) {
        print(out, "total: files ");
        print(out, (i64)nfiles);
        print(out, " ran ");
        print(out, ran);
        print(out, " unrunnable ");
        print(out, unrunnable);
        print(out, " errors ");
        print(out, errors);
        printcounts(out, &r.total);
        print(out, " passed ");
        print(out, allpassed(&r.total));
        print(out, "\n");
    }
    b32 held = expected(out, expectcommands, commands(&r.total), "commands");
    held    &= expected(out, expectpassed, allpassed(&r.total), "passed");
    status   = expectstatus(status, held);
    flush(out);
    return out->err ? 2 : status;
}
