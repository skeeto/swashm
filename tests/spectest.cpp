// spectest.cpp: the spec test runner (§9.2), on the public API
//
// Runs the JSON scripts that wabt's wast2json, or wasm-tools'
// json-from-wast (M9, §9.2), makes from the spec suite's .wast files
// (TE §2) against swashm, through swashm.h alone, plus swashm_test.h in
// the test build (swashm-spectest-test, linked to swashm-testlib).
// Each file starts from nothing: a fresh store, exec, linker and
// spectest module (§8.5); one run may take many files.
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
//                     section loads again with one (adddatacount),
//                     and one whose huge alignment wabt wrote as 0
//                     loads again with 0x3f (fixalign)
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
//   --steps N         the test build holds the work of every action and
//                     instantiation to what it paid (§9.5, checksteps):
//                     at most N steps a unit of fuel here, not
//                     SWASHM_STEPFUEL (which --gcstress keeps, since it
//                     collects more). Nothing to other builds, so that a
//                     script's runner line may have it
//   --plain           test build only: plain translation (§6.12)
//   --debug           load with SWASHM_LOAD_DEBUG (M14), with a debug
//                     hook on every exec that steps into every
//                     instruction and, at each event, checks the views
//                     (debughook): a mismatch fails the file
//   --debug-every N   --debug, checking the views at every Nth event
//   --debug-suspend N --debug, but (M16) suspending the call at every
//                     Nth suspendable site (in no nested call), and
//                     checking the views there, not at other events
//                     unless --debug-every asks too: the call returns
//                     SWASHM_DEBUGSTOP, an instantiation with its
//                     instance, and settle views the suspended exec,
//                     which must show the hook's frames, locals, stack
//                     and fuel and swashm_backtrace's frames, then
//                     resumes it at once; it also views the exec at the
//                     other resumable stops, and refuses the idle one's
//                     views (dbgstopped). Any mismatch fails the file
//   --stress          test build only: GC stress mode (M11, §11.8,
//                     swashm_Test.gcstress): every GC allocation that can
//                     collect does, verified before and after; results
//                     are the same, fuel is not (a collection's debt)
//   --gcstress N      test build only (M12): stress mode N, 1 to 3: 1
//                     is --stress, a major collection at every
//                     allocation, or in a long script at as many as
//                     take linear time; 2 a minor one; 3 a minor one
//                     with every write barrier overflowing the store
//                     buffer
//   --gcmax N         swashm_Config.gcmax, the GC heap's cap (M11)
//   --gcyoung N       swashm_Config.gcyoung, the young generation's
//                     bytes (M12; 0, the default, for the library's)
//   --canon           load with SWASHM_LOAD_CANONNAN; every NaN result
//                     must then be canonical, so nan:arithmetic expects
//                     a canonical NaN too
//   --chunk Q         run every action and start function on fuel grants
//                     of max(Q, need), resuming after each OUTOFFUEL stop
//                     until the --fuel budget is spent: the results and
//                     the fuel used must be those of one grant (§7.5)
//   --gcstops N       test build only: run every action and start
//                     function as --chunk does, but on grants of just
//                     what each stopped step needs, so that it stops at
//                     every charge, and force a collection at each stop,
//                     the stopped call's frames or arguments among the
//                     roots: N 1 a major one, exceptions first, as an
//                     allocation's; 2 a minor one; 3 the exception
//                     heap's alone. --gcstress collects at allocations,
//                     so it never meets the map of a cell that only a
//                     stop pauses at. A heap that then fails to verify
//                     fails the file; results, traps and messages are
//                     judged as ever, and fuel is not the default's,
//                     since a collection moves later ones. Of stops in
//                     a row at one place it passes every other by, and
//                     more in an action with many of them over a large
//                     heap or a deep stack (stopcollect)
//   --reenter         call every action's function through a host
//                     function, a trampoline of its type, that calls it
//                     again with swashm_callraw, nested (§7.4); the
//                     nested outcome must come back as §7.4 says (a trap
//                     as a host trap with its message, any other status
//                     as itself), and is then judged as usual. In the
//                     slots of its arguments and results there must be
//                     nothing above an i32 or f32. The store allows one
//                     more reentry, the trampoline's
//   --alloc           POSIX and Win32 only: memories come from the
//                     store's swashm_Alloc hook, a reserve-and-commit
//                     hook on the platform's pages (§3.5's fixed base);
//                     the hook checks swashm's calls, and every memory
//                     must be released by swashm_release at the file's
//                     end, or the file fails
//   --digest          print each file's digest, and the run's (below)
//   --fuel N          fuel for each action and for each instantiation's
//                     start function (2^34, at most 2^62)
//   --line N          stop before the first command after line N
//   --expect-commands N, --expect-passed N
//                     after the last file, fail (exit 1) unless the
//                     total commands, or the total passed, equal N; the
//                     M2 gate is 27,416 for spec2's 90 files outside
//                     simd/ (tests/CMakeLists.txt: spec2-count, -total),
//                     the M3 gate 52,893 for all 148
//   --self-test       check the runner's own parsing, value matching,
//                     trap texts, fuel grants, digests, the alloc hook,
//                     host modules and modes, then exit
//   -v                print every command's outcome, the fuel each
//                     action used, and the spectest print* calls
//
// The modes combine. --chunk with --reenter: a nested call cannot resume
// (§2.2), so before one (the trampoline's, swashm.reenter's) the exec
// gets the whole rest of the budget, and the action runs unchunked from
// there. Every action starts in the trampoline, so with --reenter only
// start functions run chunked; the actions check that the first grant's
// rest moves to the exec before the nested call. The fuel swashm.fuel
// reports is the budget's rest, granted or not, so it reads the same in
// every mode.
//
// Commands (TE §3.2). A module is loaded, its imports resolved through
// the file's linker (swashm_resolve), and instantiated; a failed one
// poisons the current instance, so later commands that address it fail
// without running. A module definition (3.0) is only loaded. register
// defines a ready instance's exports under a name, and is not counted
// unless it fails. Every action gets --fuel; a YIELDED stop (the swashm
// module's yield) is resumed, under --chunk an OUTOFFUEL stop too while
// the budget lasts, and any other resumable stop abandoned.
// assert_return compares bits, with NaN patterns per lane and wabt's
// reference spellings (TE §2.5, §7), and GC values (M11) by their
// kind, swashm_gckind (matchval); assert_trap needs a trap whose code
// matches the text's (TE §3.4: "out of bounds" takes either bounds
// code) or whose message starts with the text; assert_exhaustion needs
// EXHAUSTED. In assert_trap or assert_exhaustion the text "out of
// fuel", which the spec never uses, expects OUTOFFUEL instead, so that
// swashm's scripts can check fuel exactly, and "out of region" (M11)
// expects SWASHM_OOM, a GC allocation past --gcmax. assert_unlinkable needs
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
//   swashm    fuel: [] -> [i64], the action's remaining fuel
//             yield: [] -> [], YIELDED once, then OK when resumed;
//               inside --reenter's trampoline, whose nested call
//               cannot resume, OK at once, as if resumed
//             trap: [i32 addr, i32 len] -> [], a host trap whose
//               message is those bytes of the caller's memory 0, or
//               "host trap" if they are out of range
//             reenter: [funcref, i32] -> [i32], calls the function, of
//               type [i32] -> [i32], through a nested swashm_call; a
//               trap passes on as a host trap with its message, any
//               other status as itself (an uncaught exception is
//               rethrown at the call site, 3.0)
//             3.0, for exceptions (tests/wast/eh/), where swashm makes
//             tags:
//             tag: a tag of type [i32], the host's own
//             throw: [i32] -> [], throws a new exception of tag with
//               the argument (swashm_newexn, swashm_throw)
//             newexn: [i32] -> [exnref], returns one, or null
//             rethrow: [exnref] -> [], throws the word's exception
//               (swashm_throw), whoever made it; for a bad word, a
//               host trap "swashm.rethrow: bad word"
//             exnarg: [exnref] -> [i32], tag's argument as the host
//               reads it, -2 for another tag, -1 for a null or stale
//               word (swashm_exnargs, swashm_exntag)
//             collect: [] -> [], a forced collection in the test build
//               (swashm_testcollect), nothing otherwise; it moves later
//               collections and their fuel, so a script calling it has
//               ";; runner digests: test" (tests/specfiles.cmake)
//             3.0 with GC (M11), where swashm makes anyref host types:
//             gc: [] -> [], a forced, verified collection of the GC
//               heap in the test build (swashm_testgc), nothing
//               otherwise; a failed verification is a host trap
//               "swashm.gc: heap verifier failed"; like collect, a
//               script calling it has ";; runner digests: test"
//             gcminor: [] -> [], the same for a minor collection, of
//               the young generation alone (swashm_testgcminor, M12),
//               a failed verification "swashm.gcminor: heap verifier
//               failed"
//             hold: [anyref] -> [i32], roots the word (swashm_root)
//             held: [i32] -> [anyref], a root's word (swashm_rootget)
//             unhold: [i32] -> [], drops a root (swashm_unroot)
//             A host's throw is a rethrow at its call site, which no
//             stop there can resume (swashm.h), so throw and rethrow
//             first give the exec the budget's rest, as before a
//             nested call: under --chunk the action runs unchunked
//             from there.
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
//         paid      test build, with -v: "steps N of MOST, types N of
//                   MOST, init N of MOST, fuel F debt D grow G", the
//                   counts of swashm_TestSteps, three with their bounds,
//                   for an action (no types or init) or an instantiation
//                   that used F
//         unpaid    test build: the same, for one over a bound: it fails
//                   the file, apart from the command's own outcome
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
//   SUITEPATH: digest: HEX commands C
//       --digest, per file that ran: its digest, 16 hex digits, and its
//       commands. SUITEPATH is the file's path in its suite, as
//       features.inc names it ("address", "simd/simd_address"), so the
//       line is the same on every host and in every build tree.
//
//   FILE: alloc: WHAT          --alloc: swashm broke the hook's contract,
//                              or left a hooked memory unreleased:
//                              counted under failed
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
//   total: digest HEX files R
//       --digest, after the last file: the run's digest over the R files
//       that ran, whatever their order.
//
// Digests (--digest), the G-det gate's measure (§9.7): one hash of
// everything a file's commands observably did, so that hosts, builds and
// modes compare by one line per file. Format 1:
//   - The hash is 64 bits: h starts at 0x100, and each byte b makes
//     h = (h ^ b) * 1111111111111111111 mod 2^64. Integers go in as 8
//     bytes, little-endian, whatever the host; a string as its length,
//     then its bytes.
//   - Each command adds, in order: 'c', its kind (CMD_*, the order of
//     cmdnames; 12 for unknown), its line, and its outcome (1 passed, 2
//     failed, 3 swap, 4 text, 5 skipped), for every command reported.
//     Each load adds 'l', status, offset, function (-1 as 2^64-1) and
//     message. Each instantiation adds 'i', status, trap, import,
//     message and the fuel its start function used. Each action adds
//     'a', then either 'e' and why it could not run, or status, trap
//     code, message, the fuel used and the result count, followed, for
//     an assert_return that returned, by each result: its type, then
//     its value as below, read as the expected value says. With
//     "either", the index of the first alternative matched (-1 for
//     none) comes before the one result, read as that alternative.
//     The file ends with 'z' and its commands.
//   - Values: i32 bits zero-extended, i64 bits. A float is 0 and its
//     bits (zero-extended), except that one whose expected value is a
//     NaN pattern hashes 3 for nan:canonical and 4 for nan:arithmetic,
//     and a NaN whose payload or sign the hardware may choose hashes
//     its class, 1 for any canonical NaN and 2 for any other quiet NaN,
//     each then 0; under --canon every float is 0 and its bits. A v128
//     hashes lane by lane, in the expected value's lane type (else as
//     16 bytes), float lanes as floats. An externref hashes its word, a
//     funcref or exnref one byte, 1 if non-null, else 0. GC (M11): an
//     any-hierarchy word hashes as an externref's, except that a GC
//     object's word, in either hierarchy, hashes as 8, whatever its
//     place in the heap; a concrete reference type's value hashes one
//     byte, 1 if non-null, whether a function or an object.
//   - The run's digest is the sum mod 2^64, over the files that ran, of
//     the hash of the bytes of SUITEPATH then the file's digest.
// The fuel used is part of every action's outcome, so a digest checks
// fuel exactly. --plain, --debug, --debug-suspend, --chunk, --reenter
// and --alloc change nothing observable, so their digests equal the
// default's; --canon's differ, and --canon --plain's equals --canon's
// (tests/CMakeLists.txt). Over time, spec2's digests in both must equal
// tests/spec2.digest and tests/spec2-canon.digest, made by this runner:
// a change in the fuel schedule, a trap message or a canonical NaN's
// bits shows there.
//
// Exit status: 0 when every file passed (skips allowed); 1 if a command
// failed, under --strict-swaps one swapped, under --census a load was
// overbound, in the test build one did unpaid work, or an --expect option
// did not hold; 77 if every file was unrunnable (a swashm_skip stub, or a
// feature features.inc says is missing); 2 for a usage, I/O or JSON
// error. Several files take the worst, in the order 2, 1, 0, 77, except
// that an --expect option that did not hold fails even a run in which
// every file was unrunnable. A file whose store cannot be made (from M2
// on, never a skip) fails, as do its commands.
//
// Owner: M1 runner, then M2 and M4 runner.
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

// Pages for --alloc, in layers that define SPECTEST_PAGES (POSIX and
// Win32, not fuzz_json). Lengths and offsets are multiples of 64 KiB.
#ifdef SPECTEST_PAGES
// Reserve len bytes of address space, inaccessible, or return 0.
static byte *os_reserve(Os *, iz len);
// Make [beg, beg+len) of a reservation readable and writable, reading
// as zero. Returns 0 if the system refuses.
static b32 os_commit(Os *, byte *beg, iz len);
// Return a whole reservation of len bytes.
static void os_unreserve(Os *, byte *base, iz len);
#endif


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
    REF_HOST,                       // a host word, as.ref: an externref,
                                    //   or an anyref's (ref.host N)
    REF_NULL,                       // null; for SWASHM_NULLREF any null
    REF_NONNULL,                    // expected only: any non-null
    REF_ANY,                        // expected only (M11), by GC kind:
    REF_EQ,                         //   (ref.any) any non-null GC value,
    REF_I31,                        //   (ref.eq) an i31, struct or array,
    REF_STRUCT,                     //   then one kind each
    REF_ARRAY,
};

enum : u8 {
    LANE_I8, LANE_I16, LANE_I32, LANE_I64, LANE_F32, LANE_F64, LANE_N,
};

static Str lanenames[LANE_N]  = {"i8", "i16", "i32", "i64", "f32", "f64"};
static i32 lanebytes[LANE_N]  = {1, 2, 4, 8, 4, 8};

// A value from the JSON, as bits. An expected float, or float lane, may
// be a NaN pattern instead of bits.
struct Val {
    swashm_Type  type;              // SWASHM_I32 ... SWASHM_NULLREF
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
// then other converters' (TE §7). wasm-tools 1.264.0 writes a null as
// the string "null", as wabt does (§9.2); a JSON null, which no tool
// here writes, is read as a null too. An unknown type marks the command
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
        if (value && value->type==JSON_NULL) {
            v.ref = REF_NULL;       // a tolerance; no converter's (§9.2)
        } else if (value && !s.data) {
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

    } else if (type=="anyref" || type=="eqref" || type=="i31ref" ||
               type=="structref" || type=="arrayref") {
        // GC (M11): wasm-tools writes (ref.null any) as anyref "null",
        // (ref.host N) as anyref "N", and (ref.any), (ref.eq), (ref.i31),
        // (ref.struct) and (ref.array) as the type alone. It also writes
        // (ref.null eq), (ref.null i31), (ref.null struct) and (ref.null
        // array) as the type alone, which this reads as the non-null
        // class: no script here may spell a null so (gc/ uses (ref.null
        // any) and (ref.null), and so does tests/wast/gc/).
        static Str     names[]   = {"anyref", "eqref", "i31ref",
                                    "structref", "arrayref"};
        static swashm_Type types[] = {SWASHM_ANYREF, SWASHM_EQREF,
                                      SWASHM_I31REF, SWASHM_STRUCTREF,
                                      SWASHM_ARRAYREF};
        static u8      classes[] = {REF_ANY, REF_EQ, REF_I31, REF_STRUCT,
                                    REF_ARRAY};
        i32 i = 0;
        for (; !(names[i] == type); i++) {}
        v.type = types[i];
        if (value && value->type==JSON_NULL) {
            v.ref = REF_NULL;
        } else if (value && !s.data) {
            badcmd(c, "reference value is not a string:", type);
        } else if (s == "null") {
            v.ref = REF_NULL;
        } else if (!value) {
            v.ref = classes[i];
            if (!expect) {
                badcmd(c, "argument without a value:", type);
            }
        } else if (i || !parsebits(s, 64).ok) {
            badcmd(c, "bad reference value:", s);   // only (ref.host N)
        } else {
            u64 payload = parsebits(s, 64).value;
            if (payload >> 30) {
                // An internalized host word holds 30 bits (§11.8): a
                // larger one is boxed, which no host can make
                c->unsupported = "anyref host value beyond 2^30";
            }
            v.ref    = REF_HOST;
            v.as.ref = swashm_externref(payload);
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

// A module command's file: filename, binary or text by module_type
// (else by its extension). wasm-tools (§9.2) gives a text module it
// could encode a binary_filename too: the binary is what the reference
// decodes, so it is a binary module.
static void modulefile(Cmd *c, Json *j)
{
    c->filename = getstr(c, j, "filename", 1);
    Str mt  = getstr(c, j, "module_type", 0);
    Str bin = getstr(c, j, "binary_filename", 0);
    if (mt.data && !(mt=="binary") && !(mt=="text")) {
        badcmd(c, "bad module_type:", mt);
    }
    c->istext = mt.data ? mt=="text" : endswith(c->filename, ".wat");
    if (c->istext && bin.data) {
        c->filename = bin;
        c->istext   = 0;
    }
}

// Read a command's fields by its type. Unknown types keep CMD_UNKNOWN,
// a malformed command gets bad, and an unknown value type unsupported.
// wasm-tools' spellings (§9.2) are wabt's commands: "module_definition"
// a module with definition set, "module_instance" an instance whose
// "module" names the definition.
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
    b32 wtdef = c.type == "module_definition";
    if (wtdef) {
        c.kind = CMD_MODULE;
    } else if (c.type == "module_instance") {
        c.kind = CMD_INSTANCE;
    }

    switch (c.kind) {
    case CMD_MODULE: {
        c.name    = getstr(&c, j, "name", 0);
        Json *def = jsonget(j, "definition");
        modulefile(&c, j);
        if (wtdef) {
            c.isdef = 1;
        } else if (def && (def->type==JSON_TRUE ||
                    (def->type==JSON_STRING && def->str=="true"))) {
            c.isdef = 1;
        } else if (def && def->type!=JSON_FALSE &&
                   !(def->type==JSON_STRING && def->str=="false")) {
            badcmd(&c, "bad field", "definition");
        }
    } break;

    case CMD_INSTANCE:
        c.instance   = getstr(&c, j, "instance", 0);
        c.definition = getstr(&c, j, "definition", 0);
        if (!c.definition.data) {
            c.definition = getstr(&c, j, "module", 0);     // wasm-tools'
        }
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
        c.either       = !expected;
        // wasm-tools' either is the one expected value, its alternatives
        // in "values"; one among several results is unsupported, as an
        // unknown value type
        Json *one = list && list->type==JSON_ARRAY && list->len==1
                  ? list->child : 0;
        Json *ot  = one && one->type==JSON_OBJECT ? jsonget(one, "type") : 0;
        if (ot && ot->type==JSON_STRING && ot->str=="either") {
            list     = jsonget(one, "values");
            c.either = 1;
        }
        if (!list || list->type!=JSON_ARRAY) {
            badcmd(&c, "missing or bad field", "expected");
        } else {
            c.expected  = parsevals(&c, a, list, 1);
            c.nexpected = list->len;
        }
    } break;

    case CMD_MALFORMED:
    case CMD_INVALID:
    case CMD_UNLINKABLE:
    case CMD_UNINSTANTIABLE: {
        modulefile(&c, j);
        c.text = getstr(&c, j, "text", 1);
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
// want exactly? Both are zero-extended to 64 bits. Under canon
// (SWASHM_LOAD_CANONNAN) every NaN result is canonical, so an arithmetic
// NaN must be one too.
static b32 matchfloat(u8 pat, u64 want, u64 got, i32 width, b32 canon)
{
    switch (pat) {
    case PAT_CANON: return iscanonnan(got, width);
    case PAT_ARITH: return canon ? iscanonnan(got, width)
                                 : isarithnan(got, width);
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
    FAM_ANY,                        // GC's hierarchy (M11)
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

// The GC kind of a word (swashm_gckind) in store s, or without a store
// (the self-test) the kinds a word shows by its bits alone, objects -1.
static i32 gckindof(swashm_Store *s, u64 w)
{
    if (s) {
        return swashm_gckind(s, w);
    } else if (!w) {
        return SWASHM_GC_NULL;
    } else if (w<0x100000000u && w&1) {
        return SWASHM_GC_I31;
    }
    return (w&3)==2 ? SWASHM_GC_HOST : -1;
}

// Does a result match an expected value? Numbers need the same type and
// bits, or a NaN of the pattern, per lane in a v128. A reference needs
// the same hierarchy, so that a concrete result type (3.0) matches
// "funcref", and SWASHM_NULLREF, the other converters' "refnull",
// matches a null of any hierarchy (TE §2.5, §7). Under canon, NaN
// patterns are as matchfloat says. GC (M11): a concrete result type may
// be a struct or array type too, a word the API returns in as.ref
// rather than a function in as.func, which a host cannot tell from the
// type; so a concrete result is the expected value's hierarchy, func
// or any, and null when its whole value is 0 (the API zeroes a value
// before setting either member). The any hierarchy's classes go by
// swashm_gckind in s: (ref.any) any non-null GC kind, (ref.eq) an i31,
// struct or array, (ref.i31), (ref.struct) and (ref.array) that kind,
// and (ref.host N) the host word N, as is (ref.extern N), which an
// externalized (ref.host N) also is.
static b32 matchval(Val *want, swashm_Val got, b32 canon = 0,
                    swashm_Store *s = 0)
{
    i32 wfam = reffamily(want->type);
    if (wfam) {
        i32 gfam = reffamily(got.type);
        b32 conc = (got.type & SWASHM_CONCRETE) != 0;
        if (conc && wfam==FAM_ANY) {
            gfam = FAM_ANY;
        }
        if (!gfam || (want->type!=SWASHM_NULLREF && gfam!=wfam)) {
            return 0;
        }
        b32 null = gfam==FAM_FUNC && !conc ? !got.as.func : !got.as.ref;
        i32 kind = gfam==FAM_ANY ? gckindof(s, got.as.ref) : -1;
        switch (want->ref) {
        case REF_NULL:    return null;
        case REF_NONNULL: return !null;
        case REF_HOST:    return (gfam==FAM_EXTERN || gfam==FAM_ANY) &&
                                 got.as.ref==want->as.ref;
        case REF_ANY:     return !null && kind>SWASHM_GC_NULL;
        case REF_EQ:      return kind==SWASHM_GC_I31 ||
                                 kind==SWASHM_GC_STRUCT ||
                                 kind==SWASHM_GC_ARRAY;
        case REF_I31:     return kind == SWASHM_GC_I31;
        case REF_STRUCT:  return kind == SWASHM_GC_STRUCT;
        case REF_ARRAY:   return kind == SWASHM_GC_ARRAY;
        }
        return 0;
    }

    if (got.type != want->type) {
        return 0;
    }
    switch (want->type) {
    case SWASHM_I32:
    case SWASHM_F32:
        return matchfloat(want->pat[0], want->as.f32, got.as.f32, 32, canon);
    case SWASHM_I64:
    case SWASHM_F64:
        return matchfloat(want->pat[0], want->as.f64, got.as.f64, 64, canon);
    case SWASHM_V128: {
        i32 width = lanebytes[want->lane];
        for (i32 i = 0; i < 16/width; i++) {
            u64 w = lanebits(&want->as.v128, width, i);
            u64 g = lanebits(&got.as.v128, width, i);
            if (!matchfloat(want->pat[i], w, g, 8*width, canon)) {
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
    case SWASHM_ANYREF:        return "anyref";
    case SWASHM_EQREF:         return "eqref";
    case SWASHM_I31REF:        return "i31ref";
    case SWASHM_STRUCTREF:     return "structref";
    case SWASHM_ARRAYREF:      return "arrayref";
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
        case REF_ANY:     print(o, "any");     break;
        case REF_EQ:      print(o, "eq");      break;
        case REF_I31:     print(o, "i31");     break;
        case REF_STRUCT:  print(o, "struct");  break;
        case REF_ARRAY:   print(o, "array");   break;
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
    if (fam==FAM_FUNC && !(g.type & SWASHM_CONCRETE)) {
        print(o, g.as.func ? Str{"nonnull"} : Str{"null"});
    } else if (fam && !g.as.ref) {
        print(o, "null");
    } else if ((fam==FAM_EXTERN || fam==FAM_ANY) && (g.as.ref&3)==2) {
        print(o, (i64)swashm_externpayload(g.as.ref));
    } else if (fam && g.as.ref<0x100000000u && g.as.ref&1) {
        print(o, "i31 ");           // GC (M11): its signed value
        print(o, (i64)swashm_i31value(g.as.ref, 1));
    } else if (fam && g.as.ref<0x100000000u && !(g.as.ref&3)) {
        print(o, "object ");        // an object's word (M11), or a
        printhex(o, g.as.ref);      //   concrete function type's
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
    {"cast failure",                  SWASHM_TRAP_CAST},
    {"out of bounds array access",    SWASHM_TRAP_ARRAY},
    {"null structure reference",      SWASHM_TRAP_NULLSTRUCT},
    {"null array reference",          SWASHM_TRAP_NULLARRAY},
    {"null i31 reference",            SWASHM_TRAP_NULLI31},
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

// The text "out of region" in assert_trap or assert_exhaustion expects
// SWASHM_OOM (M11): a GC allocation past --gcmax, which the spec never
// says. Not "out of memory", which a trap's message may start with.
static b32 wantsoom(Str text)
{
    return startswith(text, "out of region");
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


// Digests (--digest): format 1, as the header describes

enum : u64 {
    DIGEST_INIT = 0x100,
};

enum : u8 {
    DIG_CMD    = 'c',
    DIG_LOAD   = 'l',
    DIG_INST   = 'i',
    DIG_ACTION = 'a',
    DIG_ERROR  = 'e',
    DIG_END    = 'z',
};

enum : u8 {
    OUT_PASSED = 1,
    OUT_FAILED,
    OUT_SWAP,
    OUT_TEXT,
    OUT_SKIPPED,
};

enum : u8 {
    NAN_EXACT,                      // not a NaN, or a NaN hashed exactly
    NAN_CANON,                      // any canonical NaN
    NAN_QUIET,                      // any other quiet NaN
    NAN_PATTERN,                    // expected nan:canonical, then
                                    //   nan:arithmetic (PAT_* - 1)
};

static u64 digbyte(u64 h, u8 b)
{
    return (h ^ b) * 1111111111111111111u;
}

static u64 digu64(u64 h, u64 x)
{
    for (i32 i = 0; i < 8; i++) {
        h = digbyte(h, (u8)(x >> (8*i)));
    }
    return h;
}

static u64 digstr(u64 h, Str s)
{
    h = digu64(h, (u64)s.len);
    for (iz i = 0; i < s.len; i++) {
        h = digbyte(h, s[i]);
    }
    return h;
}

// The class of float bits of width 32 or 64: a NaN whose sign and
// payload the hardware may choose is hashed as its class (§9.2), unless
// exact, when CANONNAN made every NaN deterministic.
static u8 nanclass(u64 bits, i32 width, b32 exact)
{
    if (exact || !isarithnan(bits, width)) {
        return NAN_EXACT;           // signaling NaNs too: no op makes one
    }
    return iscanonnan(bits, width) ? NAN_CANON : NAN_QUIET;
}

// Float bits, or where the expected value is a NaN pattern (PAT_*),
// that pattern, which the command's outcome says they matched.
static u64 digfloat(u64 h, u64 bits, i32 width, b32 exact, u8 pat)
{
    u8 c = pat && !exact ? (u8)(NAN_PATTERN + pat - 1)
                         : nanclass(bits, width, exact);
    h = digbyte(h, c);
    return digu64(h, c==NAN_EXACT ? bits : 0);
}

// What a digest takes of an extern or any word (M11): the word, but for
// a GC object's, whose value is its place in the heap, 8, as for every
// object: stress mode, which collects at every allocation, places them
// elsewhere. An object's word is 0 mod 4 (M12's GC_GRAIN; 0 mod 8 in
// M11, so this test is M11's too): i31s set bit 0, host words end in
// 10 and exnref handles in 11. Every word before GC, null or a host
// word, is its own.
static u64 gcdigword(u64 w)
{
    return w && w<0x100000000u && !(w&3) ? 8 : w;
}

// A value, read as the expected value want (or null) says: a v128 in
// its lanes, else as bytes, and floats as digfloat says.
static u64 digval(u64 h, swashm_Val v, Val *want, b32 exact)
{
    u8  none[16] = {};
    u8 *pat      = want ? want->pat : none;
    u8  lane     = want && want->type==SWASHM_V128 ? want->lane : (u8)LANE_I8;
    h = digu64(h, v.type);
    i32 fam = reffamily(v.type);
    if (v.type & SWASHM_CONCRETE) {
        return digbyte(h, v.as.ref != 0);   // a function or GC object
    } else if (fam==FAM_EXTERN || fam==FAM_ANY) {
        return digu64(h, gcdigword(v.as.ref));
    } else if (fam == FAM_FUNC) {
        return digbyte(h, v.as.func != 0);
    } else if (fam) {
        return digbyte(h, v.as.ref != 0);
    }
    switch (v.type) {
    case SWASHM_I32: return digu64(h, v.as.f32);
    case SWASHM_I64: return digu64(h, v.as.f64);
    case SWASHM_F32: return digfloat(h, v.as.f32, 32, exact, pat[0]);
    case SWASHM_F64: return digfloat(h, v.as.f64, 64, exact, pat[0]);
    case SWASHM_V128: {
        i32 width = lanebytes[lane];
        for (i32 i = 0; i < 16/width; i++) {
            u64 bits = lanebits(&v.as.v128, width, i);
            if (lane >= LANE_F32) {
                h = digfloat(h, bits, 8*width, exact, pat[i]);
            } else {
                h = digu64(h, bits);
            }
        }
        return h;
    }
    }
    return h;
}

// What a run's digest adds for one file.
static u64 digfile(Str spath, u64 digest)
{
    u64 h = DIGEST_INIT;
    for (iz i = 0; i < spath.len; i++) {
        h = digbyte(h, spath[i]);
    }
    return digu64(h, digest);
}

static void printdigest(Output *o, u64 h)
{
    u8 buf[16];
    for (i32 i = 0; i < 16; i++) {
        buf[i] = hexdigits[h >> (60 - 4*i) & 15];
    }
    print(o, {buf, countof(buf)});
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
    b32     debug;                  // --debug, --debug-every, -suspend
    i64     dbgevery;               // --debug: check every Nth event, or 0
    i64     dbgsuspend;             // suspend at every Nth suspendable
                                    //   site, or 0
    Arena   dbgscratch;             // --debug: the views' scratch
    b32     canon;
    i64     chunk;                  // --chunk Q, or 0 for one grant
    b32     reenter;
    b32     alloc;
    b32     alloc32;                // --alloc's 32-bit reservation policy
    b32     digest;
    b32     verbose;
    i64     fuel;
    i64     line;                   // stop after this line, or 0
    i32     stress;                 // --stress (1) or --gcstress N: GC
                                    //   stress mode (M11, M12), or 0
    i64     steps;                  // the steps a unit of fuel may buy
    i64     gcmax;                  // --gcmax: swashm_Config.gcmax, or 0
    i64     gcyoung;                // --gcyoung: swashm_Config.gcyoung
    i32     gcstops;                // --gcstops N: what to collect at
                                    //   each OUTOFFUEL stop, or 0
    Counts  total;                  // summed over the files that ran
    u64     digestsum;              // the run's digest
};

enum : i32 {
    REENTRY = 32,                   // swashm_Config.reentry's default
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

// --reenter: a file's trampoline for one function type.
struct Tramp {
    Tramp           *next;
    swashm_FuncType *type;
    swashm_Func     *func;
};

// --alloc: a reservation the hook made.
struct Block {
    Block *next;
    byte  *base;
    iz     reserved;                // bytes of address space
    iz     committed;               // bytes readable and writable
    b32    released;
};

// --debug: what the views showed at one moment, the hook's or a stop's,
// frames up to a cap, frame 0's values up to a cap.
struct DbgSaw {
    swashm_DebugFrame frames[16];
    swashm_Size       nframes;      // the full count, or -1
    swashm_Size       nlocals[16];  // each frame's, as debuglocals said
    swashm_Size       nstack[16];   //   and debugstack
    swashm_Val        locals[64];   // frame 0's
    swashm_Val        stack[64];
    i64               fuel;
};

struct File {
    Runner *r;
    Output *out;
    Arena  *perm;                   // kept modules, names and instances
    Str     path;                   // the JSON file
    Str     dir;                    // its directory, with separator
    Str     src;                    // source_filename, or path
    Str     spath;                  // its path in the suite (suitepath)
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
    swashm_Tag           *tag;      // swashm.tag (3.0), or null
    Map<swashm_Module *> *defs;     // modules by $id
    swashm_Module        *lastdef;  // the latest, for an unnamed instance
    Map<Inst *>          *insts;    // instances by $id
    Inst                 *current;  // the latest instance, or null
    u64                   digest;
    i64                   stalls;   // --chunk: resumes without progress
    i64                   dbgevents;    // --debug: events seen
    i64                   dbgbad;       //   events whose views disagreed
    i64                   dbgsites;     // suspendable sites seen
    i64                   dbgstops;     //   where the call suspended
    i64                   dbgviews;     // stops and idle execs viewed
    i64                   dbgbadviews;  //   whose views were wrong
    b32                   dbgafter;     // the first event after a resume
    i32                   nested;       // nested calls running on exec
    DbgSaw                saw;          // the hook's latest views
    i64                   grants;   // --chunk: grants after the first
    i64                   gcstops;  // --gcstops: stops that collected,
    i64                   gcstopbad;    //   and those that then failed to
                                    //   verify
    i64                   stopcredit;   // units of work left to do there
    i64                   stopdepth;    // frames at the last stop, or -1 if
    swashm_Frame          stoptop;      //   it passed; and the innermost

    // The running action's (or start function's) fuel
    i64 budget;                     // --fuel
    i64 unpaid;                     // --chunk: not yet granted to the exec
    Cmd *cmd;                       // its command, or null (self-tests)
    i64  modbytes;                  // the largest module's
    i64  nunpaid;                   // commands that did unpaid work

    // --reenter
    b32           intramp;          // in the trampoline's nested call
    Tramp        *tramps;
    swashm_Func  *target;           // the trampoline's callee
    i32           ncalls;           // trampoline calls this action
    b32           dirty;            // they saw junk above an i32 or f32
    swashm_Result inner;            // the latest nested call's outcome
    Arena        *tmp;              // the action's temporaries

    // --alloc
    Block *blocks;
    i64    live;                    // blocks not yet released
    iz     reserved;                // their bytes of address space
    Str    hookerr;                 // the first broken contract, or null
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

// A command's outcome, OUT_*, into the file's digest.
static void digcmd(File *f, Cmd *c, u8 outcome)
{
    u64 h = digbyte(f->digest, DIG_CMD);
    h = digbyte(h, (u8)c->kind);
    h = digu64(h, (u64)c->line);
    f->digest = digbyte(h, outcome);
}

static void passed(File *f, Cmd *c)
{
    digcmd(f, c, OUT_PASSED);
    f->n.passed[c->kind]++;
    f->n.total[c->kind]++;
    if (f->r->verbose) {
        print(report(f, c, "passed"), "\n");
    }
}

// An action passed: with -v, also the fuel it used.
static void passedfuel(File *f, Cmd *c, i64 fuel)
{
    digcmd(f, c, OUT_PASSED);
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
    digcmd(f, c, OUT_FAILED);
    if (c->kind<CMD_NKINDS && c->kind!=CMD_REGISTER) {
        f->n.total[c->kind]++;
    }
    f->n.failed++;
    return report(f, c, "failed");
}

static void skipped(File *f, Cmd *c, Str why, Str what, b32 warn)
{
    digcmd(f, c, OUT_SKIPPED);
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

// wabt 1.0.42 encodes a memarg's alignment of 2^32 or more as flags 0,
// so align.wast:1017 (align=2^63 with an offset out of range for an i32
// memory) fails on the offset where the suite, written in text, expects
// the alignment error the reference reports first. The reference encoder
// writes the alignment's exponent. Returns w with the flags byte of the
// load or store (0x28-0x3e) at the error's offset, a 0, replaced by 0x3f
// (2^63: any exponent past natural gives the same verdict), or a null
// Str if those bytes are not such an instruction. Only assert_invalid
// uses this (runreject), and only for that expected text.
static Str fixalign(Arena *a, Str w, iz offset)
{
    if (offset<8 || offset>=w.len-1 || w[offset]<0x28 || w[offset]>0x3e ||
        w[offset+1]) {
        return {};
    }
    Str r = concat(a, w, {});
    r[offset+1] = 0x3f;
    return r;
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
    f->modbytes      = len>f->modbytes ? len : f->modbytes;
    i64 body         = largestbody(r.wasm);
    i64 perbyte      = f->r->debug ? SWASHM_LOAD_PERM_PER_BYTE_DEBUG :
                                     SWASHM_LOAD_PERM_PER_BYTE;
    i64 scratchper   = f->r->debug ? SWASHM_LOAD_SCRATCH_PER_BYTE_DEBUG :
                                     SWASHM_LOAD_SCRATCH_PER_BYTE;
    i64 permbound    = perbyte*len + SWASHM_LOAD_PERM_FIXED;
    i64 scratchbound = scratchper*body + SWASHM_LOAD_SCRATCH_FIXED;
    i64 scratchneed  = f->r->census ? 2*scratchbound : scratchbound;
    if (permbound>perm->end-perm->beg || scratchneed>tmp->end-tmp->beg) {
        r.toobig = 1;
        return r;
    }

    swashm_LoadConfig conf = {};
    conf.features = f->features;
    conf.flags    = f->r->canon ? SWASHM_LOAD_CANONNAN : 0;
    conf.flags   |= f->r->debug ? SWASHM_LOAD_DEBUG : 0;
    swashm_Arena p = {perm->beg, perm->end};
    swashm_Arena s = {tmp->beg, tmp->end};
    if (f->r->census) {
        s.beg = tmp->end - (iz)scratchneed;
        __builtin_memset(s.beg, PATTERN, (uz)scratchneed);
    }
    r.ld = swashm_load(&p, s, toswashm(r.wasm), &conf);
    u64 h = digbyte(f->digest, DIG_LOAD);
    h = digu64(h, (u64)r.ld.status);
    h = digu64(h, (u64)r.ld.offset);
    h = digu64(h, (u64)(i64)r.ld.func);
    f->digest = digstr(h, fromswashm(r.ld.message));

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


// Fuel: one budget per action or start function, granted whole, or
// under --chunk in grants of max(Q, need) (§7.5), or under --gcstops as
// each step needs. The exec holds what was granted and not used; the
// rest of the budget is unpaid.

struct Grant {
    i64 fuel;                       // the exec's new fuel
    i64 unpaid;                     // the budget still not granted
    b32 ok;                         // 0: nothing left to grant
};

// After a stop needing need, with rem left in the exec: grant max(q,
// need) more, within what is unpaid. That may be less than the step
// needs, and the exec gets it all the same, as without --chunk: a throw
// spends it on its search before it stops (§11.7), any other step
// nothing.
static Grant regrant(i64 q, i64 rem, i64 unpaid, i64 need)
{
    Grant g  = {rem, unpaid, 0};
    i64 more = need>q ? need : q;
    more     = more<unpaid ? more : unpaid;
    if (more <= 0) {
        return g;
    }
    g.fuel   = rem + more;
    g.unpaid = unpaid - more;
    g.ok     = 1;
    return g;
}

// --gcstops: units of collection work an action starts with, and earns
// at each stop (stopcollect).
enum : i64 { STOPWORK = 1<<22, STOPRATE = 16 };

// Start a budget of --fuel: all of it, or the first grant, or none.
static void meterstart(File *f)
{
    i64 q     = f->r->chunk;
    i64 first = f->r->gcstops ? 0 : q && q<f->r->fuel ? q : f->r->fuel;
    f->budget = f->r->fuel;
    f->unpaid = f->r->fuel - first;
    #ifdef SWASHM_TEST
    swashm_teststeps();             // from 0 (checksteps)
    #endif
    swashm_setfuel(f->exec, first);
    f->stopcredit = STOPWORK;
    f->stopdepth  = -1;
    if (f->r->debug) {              // from the first instruction
        swashm_debugstep(f->exec, SWASHM_STEP_INTO, 0);
    }
}

// The budget's fuel used so far.
static i64 spent(File *f)
{
    return f->budget - f->unpaid - swashm_fuel(f->exec);
}

// The budget's rest, granted or not: what one grant would have left.
static i64 fuelleft(File *f)
{
    return f->unpaid + swashm_fuel(f->exec);
}

// Grant all the rest, before a nested call, which cannot resume.
static void unpool(File *f, swashm_Exec *x)
{
    swashm_setfuel(x, swashm_fuel(x) + f->unpaid);
    f->unpaid = 0;
}

// The oracle of unpaid work, in the test build (§9.5): what the library
// did for the action or instantiation just ended, which used fuel,
// against what may pay for it. Fuel pays for all that running code does,
// and only once the budget is used up may it have done more, for which it
// owes the rest: a debt while there is fuel is unpaid work of itself.
// Nobody pays for an instantiation, of m, up to its start function: its
// type lookups have the budget of §4.3, 16 for each byte of the type
// section, here of the module, and 2^16. The rest is linear in the module
// and in what it takes of the region and the GC heap: an array.new in an
// initializer writes an i8 a step, besides clearing it.
static void checksteps(File *f, i64 fuel, swashm_Module *m)
{
    #ifdef SWASHM_TEST
    swashm_TestSteps s = swashm_teststeps();
    b32 left = fuelleft(f) > 0;
    i64 pays = fuel + (left ? 0 : s.debt);
    struct {
        Str name;
        i64 n, most;
    } c[] = {
        {": steps ", s.steps, f->r->steps*pays + s.refill + SWASHM_STEPBASE},
        {", types ", s.types, 16*f->modbytes + (1<<16)},
        {", init ",  s.init,  8*f->modbytes + 2*s.took + SWASHM_STEPBASE},
    };
    i32 n    = m ? 3 : 1;
    b32 over = left && s.debt>0;
    for (i32 i = 0; i < n; i++) {
        over |= c[i].n > c[i].most;
    }
    f->nunpaid += over;
    if (f->cmd && (over || f->r->verbose)) {
        Output *o = report(f, f->cmd, over ? Str{"unpaid"} : Str{"paid"});
        for (i32 i = 0; i < n; i++) {
            print(o, c[i].name);
            print(o, c[i].n);
            print(o, " of ");
            print(o, c[i].most);
        }
        print(o, ", fuel ");
        print(o, fuel);
        print(o, " debt ");
        print(o, (i64)s.debt);
        print(o, " grow ");
        print(o, (i64)s.grow);
        print(o, "\n");
    }
    #else
    (void)f;
    (void)fuel;
    (void)m;
    #endif
}


// Host modules (§8.5, §9.2)

// Whether every i32 and f32 in the slots of n values of these types has
// zeros above it, as swashm promises a host function of its arguments and
// swashm_callraw's caller of the results.
static b32 cleanslots(swashm_Type const *types, i32 n, u64 *slots)
{
    for (i32 i = 0, k = 0; i < n; i++) {
        swashm_Type t = types[i];
        if ((t==SWASHM_I32 || t==SWASHM_F32) && slots[k]>>32) {
            return 0;
        }
        k += t==SWASHM_V128 ? 2 : 1;
    }
    return 1;
}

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

// swashm.fuel: [] -> [i64], the action's remaining fuel. The runner's
// own exec holds part of it under --chunk; another exec, all of its own.
static i32 hostfuel(swashm_Call *call)
{
    File *f = (File *)call->user;
    i64   n = swashm_fuel(call->exec);
    if (call->exec == f->exec) {
        n = fuelleft(f);
    }
    call->slots[0] = (u64)n;
    return SWASHM_OK;
}

// swashm.yield: [] -> [], a yield, then success once resumed. Inside
// --reenter's trampoline, whose nested call can't resume, it returns OK
// at once: the yield that the default mode resumes, without the stop,
// so the action's effects and fuel are the default's.
static i32 hostyield(swashm_Call *call)
{
    File *f = (File *)call->user;
    if (call->resumed || f->intramp) {
        return SWASHM_OK;
    }
    return SWASHM_YIELDED;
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
    File        *f  = (File *)call->user;
    swashm_Func *fn = (swashm_Func *)(uz)call->slots[0];
    if (!fn) {
        return swashm_trap(call, swashm_str("null function reference"));
    }
    if (call->exec == f->exec) {
        unpool(f, call->exec);
    }
    swashm_Val arg = {};
    arg.type   = SWASHM_I32;
    arg.as.i32 = (i32)call->slots[1];
    swashm_Val res = {};
    b32 intramp = f->intramp;       // its yields are the default mode's
    f->intramp  = 0;
    f->nested++;
    swashm_Result r = swashm_call(call->exec, fn, &arg, 1, &res, 1);
    f->nested--;
    f->intramp  = intramp;
    switch (r.status) {
    case SWASHM_OK:
        call->slots[0] = (u32)res.as.i32;
        return SWASHM_OK;
    case SWASHM_TRAP:
        return swashm_trap(call, r.message);
    }
    return r.status;
}

// swashm.throw: [i32] -> [], throws a new exception of swashm.tag with
// the argument (3.0). A host's throw is a rethrow at its call site,
// which can't stop resumably (swashm.h), so before it the exec gets the
// budget's rest, as before a nested call, and under --chunk the action
// runs unchunked from there.
static i32 hostthrow(swashm_Call *call)
{
    File      *f   = (File *)call->user;
    swashm_Val arg = {};
    arg.type   = SWASHM_I32;
    arg.as.i32 = (i32)call->slots[0];
    u64 exn = f->tag ? swashm_newexn(f->store, f->tag, &arg, 1) : 0;
    if (!exn) {
        return swashm_trap(call, swashm_str("swashm.throw: no exception"));
    } else if (call->exec == f->exec) {
        unpool(f, call->exec);
    }
    return swashm_throw(call, exn);
}

// swashm.newexn: [i32] -> [exnref], a new exception of swashm.tag with
// the argument, returned (3.0); null if it could not be made.
static i32 hostnewexn(swashm_Call *call)
{
    File      *f   = (File *)call->user;
    swashm_Val arg = {};
    arg.type   = SWASHM_I32;
    arg.as.i32 = (i32)call->slots[0];
    call->slots[0] = f->tag ? swashm_newexn(f->store, f->tag, &arg, 1) : 0;
    return SWASHM_OK;
}

// swashm.rethrow: [exnref] -> [], throws the exception the word names,
// whatever made it (3.0); for a null or stale word, swashm_throw's
// BADCALL, it traps "swashm.rethrow: bad word". The budget as for
// swashm.throw.
static i32 hostrethrow(swashm_Call *call)
{
    File *f = (File *)call->user;
    if (call->exec == f->exec) {
        unpool(f, call->exec);
    }
    i32 r = swashm_throw(call, call->slots[0]);
    if (r == SWASHM_BADCALL) {
        return swashm_trap(call, swashm_str("swashm.rethrow: bad word"));
    }
    return r;
}

// swashm.exnarg: [exnref] -> [i32], what the host reads of an exception
// (3.0): the argument of one of swashm.tag, -2 for another tag, -1 for
// a null or stale word.
static i32 hostexnarg(swashm_Call *call)
{
    File      *f   = (File *)call->user;
    u64        w   = call->slots[0];
    swashm_Val arg = {};
    i32        n   = swashm_exnargs(f->store, w, &arg, 1);
    i32        r   = -1;
    if (n >= 0) {
        r = swashm_exntag(f->store, w)!=f->tag || n!=1 ? -2 : arg.as.i32;
    }
    call->slots[0] = (u32)r;
    return SWASHM_OK;
}

// swashm.collect: [] -> [], a forced collection of the store's exception
// heap in the test build (swashm_testcollect, 3.0), nothing otherwise:
// no fuel itself, but later collections' timing and work, so their
// fuel, follow it (";; runner digests: test" digests such a script on
// this build alone).
static i32 hostcollect(swashm_Call *call)
{
    #ifdef SWASHM_TEST
    File *f = (File *)call->user;
    swashm_testcollect(f->store);
    #else
    (void)call;
    #endif
    return SWASHM_OK;
}

// swashm.gc: [] -> [], a forced, verified collection of the store's GC
// heap in the test build (swashm_testgc, M11), nothing otherwise; a
// heap the verifier rejects is a host trap "swashm.gc: heap verifier
// failed". Like swashm.collect it moves later collections, so a script
// calling it has ";; runner digests: test".
static i32 hostgc(swashm_Call *call)
{
    #ifdef SWASHM_TEST
    File *f = (File *)call->user;
    if (!swashm_testgc(f->store).verified) {
        return swashm_trap(call, toswashm("swashm.gc: heap verifier failed"));
    }
    #else
    (void)call;
    #endif
    return SWASHM_OK;
}

// swashm.gcminor: [] -> [], swashm.gc for a minor collection, of the
// young generation alone (swashm_testgcminor, M12): verified, a host
// trap "swashm.gcminor: heap verifier failed" when it fails, nothing
// outside the test build.
static i32 hostgcminor(swashm_Call *call)
{
    #ifdef SWASHM_TEST
    File *f = (File *)call->user;
    if (!swashm_testgcminor(f->store).verified) {
        return swashm_trap(call,
                           toswashm("swashm.gcminor: heap verifier failed"));
    }
    #else
    (void)call;
    #endif
    return SWASHM_OK;
}

// swashm.hold: [anyref] -> [i32], a host root of the word (swashm_root,
// M11), >= 1; a host trap "swashm.hold: no root" when there is none.
static i32 hosthold(swashm_Call *call)
{
    File *f = (File *)call->user;
    i32   r = swashm_root(f->store, call->slots[0]);
    if (!r) {
        return swashm_trap(call, toswashm("swashm.hold: no root"));
    }
    call->slots[0] = (u32)r;
    return SWASHM_OK;
}

// swashm.held: [i32] -> [anyref], a root's current word (swashm_rootget),
// whatever the collections since swashm.hold moved.
static i32 hostheld(swashm_Call *call)
{
    File *f = (File *)call->user;
    call->slots[0] = swashm_rootget(f->store, (i32)call->slots[0]);
    return SWASHM_OK;
}

// swashm.unhold: [i32] -> [], drops a root (swashm_unroot).
static i32 hostunhold(swashm_Call *call)
{
    File *f = (File *)call->user;
    swashm_unroot(f->store, (i32)call->slots[0]);
    return SWASHM_OK;
}

// --reenter's trampoline, of the callee's type: calls f->target nested,
// through swashm_callraw on its own slots, records the outcome, and
// passes it on as §7.4 says. A nested stop can't resume, so the yields
// it reaches return OK at once (hostyield), and before the call the exec
// gets the whole budget (--chunk). The API's calls and the runner's other
// host functions read the low half of an i32's slot, so only this shows
// what is above the arguments and results of an action.
static i32 hosttramp(swashm_Call *call)
{
    File *f = (File *)call->user;
    f->ncalls++;
    unpool(f, call->exec);
    i32 n = call->nparams>call->nresults ? call->nparams : call->nresults;
    swashm_Signature sig = swashm_signature(call->type);
    f->dirty  |= !cleanslots(sig.params, sig.nparams, call->slots);
    f->intramp = 1;
    f->nested++;
    swashm_Result r = swashm_callraw(call->exec, f->target, call->slots, n);
    f->nested--;
    f->intramp = 0;
    r.message = toswashm(concat(f->tmp, fromswashm(r.message), {}));
    f->inner  = r;
    switch (r.status) {
    case SWASHM_OK:
        f->dirty |= !cleanslots(sig.results, sig.nresults, call->slots);
        return SWASHM_OK;
    case SWASHM_TRAP:
        return swashm_trap(call, r.message);
    }
    return r.status;
}

// The trampoline of a function's type, made once per file, or null.
static swashm_Func *trampoline(File *f, swashm_Func *fn)
{
    swashm_FuncType *t = swashm_functypeof(fn);
    for (Tramp *p = f->tramps; p; p = p->next) {
        if (p->type == t) {
            return p->func;
        }
    }
    swashm_Func *tf = t ? swashm_newfunc(f->store, t, hosttramp, f) : 0;
    if (tf) {
        Tramp *p  = alloc<Tramp>(f->perm);
        p->next   = f->tramps;
        p->type   = t;
        p->func   = tf;
        f->tramps = p;
    }
    return tf;
}

// --reenter: from the outer outcome of the trampoline, the nested call's,
// once checked that the trampoline passed it on as §7.4 says. Returns a
// null Str, or why it was not passed on.
static Str passedon(swashm_Result outer, swashm_Result inner, i32 ncalls)
{
    if (!ncalls) {
        return {};                  // refused before the trampoline ran
    } else if (inner.resumable) {
        return "--reenter: a nested call is resumable";
    } else if (inner.status == SWASHM_TRAP) {
        Str got  = fromswashm(outer.message);
        Str want = fromswashm(inner.message);
        want = takehead(want, want.len<255 ? want.len : 255);
        if (outer.status!=SWASHM_TRAP || outer.trap!=SWASHM_TRAP_HOST ||
                !(got == want)) {
            return "--reenter: a nested trap was not passed on";
        }
    } else if (outer.status != inner.status) {
        return "--reenter: a nested status was not passed on";
    }
    return {};
}

struct HostFunc {
    Str             module;
    Str             name;
    swashm_HostFunc fn;
    i32             nparams;
    i32             nresults;
    swashm_Type     params[2];
    swashm_Type     results[1];
    b32             exn;            // of exnref or anyref: left out where
};                                  //   swashm can't make its type (3.0)

static HostFunc hostfuncs[] = {
    {"spectest", "print",         hostprint, 0, 0, {}, {}, 0},
    {"spectest", "print_i32",     hostprint, 1, 0, {SWASHM_I32}, {}, 0},
    {"spectest", "print_i64",     hostprint, 1, 0, {SWASHM_I64}, {}, 0},
    {"spectest", "print_f32",     hostprint, 1, 0, {SWASHM_F32}, {}, 0},
    {"spectest", "print_f64",     hostprint, 1, 0, {SWASHM_F64}, {}, 0},
    {"spectest", "print_i32_f32", hostprint, 2, 0, {SWASHM_I32, SWASHM_F32},
                                  {}, 0},
    {"spectest", "print_f64_f64", hostprint, 2, 0, {SWASHM_F64, SWASHM_F64},
                                  {}, 0},
    {"swashm",   "fuel",          hostfuel,  0, 1, {}, {SWASHM_I64}, 0},
    {"swashm",   "yield",         hostyield, 0, 0, {}, {}, 0},
    {"swashm",   "trap",          hosttrap,  2, 0, {SWASHM_I32, SWASHM_I32},
                                  {}, 0},
    {"swashm",   "reenter",       hostreenter,
                                  2, 1, {SWASHM_FUNCREF, SWASHM_I32},
                                  {SWASHM_I32}, 0},
    {"swashm",   "throw",         hostthrow, 1, 0, {SWASHM_I32}, {}, 0},
    {"swashm",   "newexn",        hostnewexn, 1, 1, {SWASHM_I32},
                                  {SWASHM_EXNREF}, 1},
    {"swashm",   "rethrow",       hostrethrow, 1, 0, {SWASHM_EXNREF}, {}, 1},
    {"swashm",   "exnarg",        hostexnarg, 1, 1, {SWASHM_EXNREF},
                                  {SWASHM_I32}, 1},
    {"swashm",   "collect",       hostcollect, 0, 0, {}, {}, 0},
    {"swashm",   "gc",            hostgc,    0, 0, {}, {}, 0},
    {"swashm",   "gcminor",       hostgcminor, 0, 0, {}, {}, 0},
    {"swashm",   "hold",          hosthold,  1, 1, {SWASHM_ANYREF},
                                  {SWASHM_I32}, 1},
    {"swashm",   "held",          hostheld,  1, 1, {SWASHM_I32},
                                  {SWASHM_ANYREF}, 1},
    {"swashm",   "unhold",        hostunhold, 1, 0, {SWASHM_I32}, {}, 0},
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

// --alloc's memory hook (§3.5)

enum : iz {
    HOOKPAGE   = (iz)1 << 16,
    HOOKSMALL  = (iz)1 << 26,       // 32-bit: a memory's reservation cap
    HOOKBUDGET = (iz)1 << 29,       // 32-bit: a file's live reservations
    HOOKSPACE  = (iz)1 << 30,       // --alloc32: the address space left
};

#ifdef SPECTEST_PAGES
static void hookerror(File *f, Str why)
{
    if (!f->hookerr.data) {
        f->hookerr = why;
    }
}

// swashm_Alloc on the platform's pages: a memory reserves max bytes, at
// least a page, and commits as it grows. A 32-bit address space can't
// hold a file's memories at max (4 GiB each), and they all stay live
// until the file ends (simd_align.wast has 46), so there (alloc32) a
// memory reserves at most HOOKSMALL, and no more than what remains of
// the file's HOOKBUDGET, but always at least size: the first memories
// get HOOKSMALL, enough for spec2's growth, and once the budget is
// spent the rest get only what they start with. Where max won't fit, it
// reserves the largest halving that holds size, and refuses growth past
// the reservation, as a hook may: memory.grow returns -1. Every call is
// checked against the contract swashm keeps: growth of a live block,
// from its committed size, within max; release once. --alloc32 picks
// the 32-bit policy on any host, and on 64-bit hosts also refuses to
// reserve past HOOKSPACE, about what a 2 GiB address space has left
// beside the runner's arena, so the policy's failures show there too.
static void *allochook(void *ctx, void *ptr, swashm_Size old,
                       swashm_Size size, swashm_Size max)
{
    File *f  = (File *)ctx;
    Os   *os = f->r->os;
    if (!ptr) {
        if (old || size<0 || size%HOOKPAGE || max<size) {
            hookerror(f, "a bad reservation request");
            return 0;
        }
        iz    floor = size>HOOKPAGE ? size : HOOKPAGE;
        iz    want  = max>floor ? max : floor;
        if (f->r->alloc32) {
            iz room = HOOKBUDGET - f->reserved;
            room = room<HOOKSMALL ? room/HOOKPAGE*HOOKPAGE : HOOKSMALL;
            room = room>floor ? room : floor;
            want = want<room ? want : room;
        }
        byte *base  = 0;
        for (; want>=floor; want = want/2/HOOKPAGE*HOOKPAGE) {
            if (f->r->alloc32 && sizeof(void *)==8 &&
                    want>HOOKSPACE-f->reserved) {
                continue;           // as if a 32-bit host's space ran out
            }
            base = os_reserve(os, want);
            if (base) {
                break;
            }
        }
        if (!base) {
            return 0;
        } else if (size && !os_commit(os, base, size)) {
            os_unreserve(os, base, want);
            return 0;
        }
        Block *b     = alloc<Block>(f->perm);
        b->next      = f->blocks;
        b->base      = base;
        b->reserved  = want;
        b->committed = size;
        f->blocks    = b;
        f->live++;
        f->reserved += want;
        return base;
    }

    Block *b = f->blocks;
    for (; b && b->base!=(byte *)ptr; b = b->next) {}
    if (!b || b->released) {
        hookerror(f, "a call on a block the hook did not make, or released");
        return 0;
    } else if (old != b->committed) {
        hookerror(f, "an old size that is not the block's size");
        return 0;
    } else if (!size) {
        os_unreserve(os, b->base, b->reserved);
        b->released = 1;
        f->live--;
        f->reserved -= b->reserved;
        return 0;
    } else if (size<=old || size%HOOKPAGE || size>max) {
        hookerror(f, "a bad growth request");
        return 0;
    } else if (size>b->reserved || !os_commit(os, b->base+old, size-old)) {
        return 0;                   // refused: memory.grow returns -1
    }
    b->committed = size;
    return ptr;
}
#endif

static b32 definehost(File *f, Str module, Str name, swashm_Extern e)
{
    return e.as.ptr && swashm_define(f->linker, toswashm(module),
                                     toswashm(name), e)==SWASHM_OK;
}

// --debug: read x's views into v: every frame of a debug module reads
// its locals, as many as the frame says, and its operand stack (whose
// height the library checks against the probe's in a test build), and
// frame 0's values are kept. Whether the views disagreed among
// themselves.
static b32 dbgread(File *f, swashm_Exec *x, DbgSaw *v)
{
    swashm_Val junk[countof(v->locals)];
    v->nframes = swashm_debugframes(x, v->frames, countof(v->frames));
    v->fuel    = swashm_fuel(x);
    b32 bad = v->nframes < 0;
    iz  n   = v->nframes<countof(v->frames) ? v->nframes : countof(v->frames);
    for (iz i = 0; i < n; i++) {
        Arena        a       = f->r->dbgscratch;
        swashm_Arena scratch = {a.beg, a.end};
        swashm_Val  *lv      = i ? junk : v->locals;
        swashm_Val  *sv      = i ? junk : v->stack;
        swashm_Size  nl      = swashm_debuglocals(x, i, lv, countof(junk));
        swashm_Size  ns      = swashm_debugstack(x, i, sv, countof(junk),
                                                 scratch);
        v->nlocals[i] = nl;
        v->nstack[i]  = ns;
        if (v->frames[i].nlocals < 0) {
            bad |= nl!=-1 || ns!=-1;
        } else {
            bad |= nl!=v->frames[i].nlocals || ns<0 || !v->frames[i].debug;
        }
    }
    return bad;
}

// Values the views read twice from one unchanged stack: their types and
// bits (the library zeroes what a value doesn't fill).
static b32 sameval(swashm_Val a, swashm_Val b)
{
    if (a.type != b.type) {
        return 0;
    } else if (a.type == SWASHM_V128) {
        return !__builtin_memcmp(a.as.v128.bytes, b.as.v128.bytes, 16);
    }
    return a.as.ref == b.as.ref;
}

// Whether two reads of the views agree: the frames, each one's counts,
// frame 0's values, and the fuel.
static b32 dbgsame(DbgSaw *a, DbgSaw *b)
{
    if (a->nframes!=b->nframes || a->fuel!=b->fuel) {
        return 0;
    }
    iz n = a->nframes<countof(a->frames) ? a->nframes : countof(a->frames);
    for (iz i = 0; i < n; i++) {
        swashm_DebugFrame *p = a->frames + i;
        swashm_DebugFrame *q = b->frames + i;
        if (p->frame.func!=q->frame.func ||
            p->frame.instance!=q->frame.instance ||
            p->frame.funcidx!=q->frame.funcidx ||
            p->frame.offset!=q->frame.offset ||
            p->frame.name.len!=q->frame.name.len ||
            p->debug!=q->debug || p->nlocals!=q->nlocals ||
            a->nlocals[i]!=b->nlocals[i] || a->nstack[i]!=b->nstack[i]) {
            return 0;
        }
    }
    iz nl = n ? a->nlocals[0] : 0;
    iz ns = n ? a->nstack[0]  : 0;
    nl = nl<countof(a->locals) ? nl : countof(a->locals);
    ns = ns<countof(a->stack)  ? ns : countof(a->stack);
    for (iz i = 0; i < nl; i++) {
        if (!sameval(a->locals[i], b->locals[i])) {
            return 0;
        }
    }
    for (iz i = 0; i < ns; i++) {
        if (!sameval(a->stack[i], b->stack[i])) {
            return 0;
        }
    }
    return 1;
}

// --debug (M14): every exec's hook. It steps into every instruction, so
// each site is an event, and at every Nth event (--debug-every) checks
// the views, which change nothing observable: they agree among
// themselves (dbgread); frame 0, at a site, is at that site's offset,
// unmarked, as the event says; a THROW reads its payload. M16: an event
// is suspendable just at a site with no nested call running, and the
// first event after a resume from a suspension is not again the
// suspension's site with the same stack and fuel (a loop's pass pays
// fuel). --debug-suspend suspends the call at every Nth suspendable
// site, checking the views there and keeping them in f->saw, for
// settle to compare with the suspended exec's (dbgstopped). The fuel
// stays the default run's, so the digests do too.
static int debughook(void *ctx, swashm_DebugEvent *e)
{
    File        *f    = (File *)ctx;
    swashm_Exec *x    = e->exec;
    i64          ev   = f->dbgevents++;
    b32          site = e->event==SWASHM_EV_BREAK ||
                        e->event==SWASHM_EV_STEP  ||
                        e->event==SWASHM_EV_PAUSE;
    swashm_debugstep(x, SWASHM_STEP_INTO, 0);
    b32 bad = e->suspendable!=(site && !f->nested) || e->marks!=0;
    if (f->dbgafter) {
        swashm_DebugFrame fr = {};
        swashm_Size       n  = swashm_debugframes(x, &fr, 1);
        f->dbgafter = 0;
        bad |= site && n==f->saw.nframes && swashm_fuel(x)==f->saw.fuel &&
               fr.frame.offset==f->saw.frames[0].frame.offset;
    }
    i64 every   = f->r->dbgsuspend;
    b32 suspend = every && e->suspendable && !(f->dbgsites++ % every);
    b32 inspect = suspend || (f->r->dbgevery && !(ev % f->r->dbgevery));
    if (!inspect) {
        f->dbgbad += bad;
        return SWASHM_DEBUG_CONTINUE;
    }

    DbgSaw *v = &f->saw;
    bad |= dbgread(f, x, v);
    if (site) {
        swashm_Frame   fr0 = v->frames[0].frame;
        swashm_Module *m   = 0;
        if (v->nframes > 0) {
            m = swashm_moduleof(fr0.instance);
        }
        bad |= v->nframes<=0 || !v->frames[0].debug ||
               swashm_debugsite(m, fr0.offset)!=fr0.offset ||
               swashm_debugmark(fr0.instance, fr0.offset, -1)!=0;
    }
    swashm_Val  vals[64];
    swashm_Size np = swashm_debugpayload(x, vals, countof(vals));
    bad |= (e->event==SWASHM_EV_THROW) != (np>=0);
    f->dbgbad += bad;
    return suspend ? SWASHM_DEBUG_SUSPEND : SWASHM_DEBUG_CONTINUE;
}

// --debug-suspend (M16): at a resumable stop, read the views of the
// suspended exec, which must agree among themselves and with
// swashm_backtrace's frames, and refuse the payload, the hook's alone.
// The backtrace of a stop a host function passed on from a nested call
// also has that call's frames, ended, before the host function's: there
// the views are its end.
// At a DEBUGSTOP they must also be the hook's where it suspended (no
// fuel used since), and the steps that need the views must be accepted;
// the step is then into, as the hook left it. Once the call is over,
// the idle exec's views and steps must be refused (stop 0).
static void dbgstopped(File *f, swashm_Result *stop)
{
    swashm_Exec *x = f->exec;
    f->dbgviews++;
    if (!stop) {
        f->dbgafter = 0;            // the call's over: a new one's events
        swashm_DebugFrame fr = {};
        swashm_Val        v  = {};
        f->dbgbadviews += swashm_debugframes(x, &fr, 1)!=0 ||
                          swashm_debuglocals(x, 0, &v, 1)!=-1 ||
                          swashm_debugstep(x, SWASHM_STEP_OVER, 0) !=
                              SWASHM_BADCALL;
        return;
    }

    DbgSaw       now = {};
    b32          bad = dbgread(f, x, &now);
    swashm_Frame bt[countof(now.frames)];
    swashm_Size  nb = swashm_backtrace(x, bt, countof(bt));
    iz           k  = nb - now.nframes;     // the ended frames
    b32 passed = now.nframes>0 && now.frames[0].frame.funcidx<0 &&
                 stop->status!=SWASHM_DEBUGSTOP;
    bad |= nb<1 || k<0 || (k && !passed);
    for (iz i = 0; !bad && i<now.nframes && k+i<countof(bt); i++) {
        swashm_Frame *p = &now.frames[i].frame;
        swashm_Frame *q = bt + k + i;
        bad |= q->func!=p->func || q->instance!=p->instance ||
               q->funcidx!=p->funcidx || q->offset!=p->offset;
    }
    swashm_Val v = {};
    bad |= swashm_debugpayload(x, &v, 1) != -1;
    if (stop->status == SWASHM_DEBUGSTOP) {
        f->dbgstops++;
        bad |= !dbgsame(&f->saw, &now);
        bad |= swashm_debugstep(x, SWASHM_STEP_OVER, 0) != SWASHM_OK;
        bad |= swashm_debugstep(x, SWASHM_STEP_OUT,  0) != SWASHM_OK;
        swashm_debugstep(x, SWASHM_STEP_INTO, 0);
        f->dbgafter = 1;
    }
    f->dbgbadviews += bad;
}

// Make the file's store in the runner's region, its exec and linker,
// and define the spectest and swashm host modules. The exec is set
// only when everything worked, and every command needing one fails
// without it. --reenter allows one more reentry, the trampoline's, and
// --alloc sets the hook.
static Setup setupstore(File *f)
{
    Setup         r      = {};
    swashm_Arena  region = {f->r->region.beg, f->r->region.end};
    swashm_Store *s      = 0;
    swashm_Config conf   = {};
    conf.reentry = REENTRY + (f->r->reenter ? 1 : 0);
    conf.gcmax   = (u64)f->r->gcmax;
    conf.gcyoung = (u64)f->r->gcyoung;
    #ifdef SPECTEST_PAGES
    if (f->r->alloc) {
        conf.alloc    = allochook;
        conf.allocctx = f;
    }
    #endif
    if (region.beg < region.end) {
        s = swashm_newstore(&region, &conf);
    }
    r.status = SETUP_FAILED;
    if (!s) {
        r.what = "swashm_newstore returned 0";
        return r;
    }
    f->store  = s;
    f->linker = swashm_newlinker(s);
    swashm_Exec *x = swashm_newexec(s, 0);
    if (x && f->r->debug) {
        swashm_debughook(x, debughook, f);
    }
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
        if (!t && h->exn) {
            continue;               // a store without exnref (3.0), or
                                    //   anyref (GC, M11)
        } else if (!definehost(f, h->module, h->name, e)) {
            r.what = h->name;
            return r;
        }
    }

    // swashm.tag (3.0): [i32], the tag of swashm.throw's and
    // swashm.newexn's exceptions; defined where swashm makes tags
    swashm_Type      ti32 = SWASHM_I32;
    swashm_FuncType *tt0  = swashm_newfunctype(s, &ti32, 1, 0, 0);
    f->tag = tt0 ? swashm_newtag(s, tt0) : 0;
    if (f->tag) {
        swashm_Extern e = {};
        e.kind   = SWASHM_EXTERN_TAG;
        e.as.tag = f->tag;
        if (!definehost(f, "swashm", "tag", e)) {
            r.what = "tag";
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

// --gcstops: collect at a stop for fuel, while the call waits, its frames,
// or the arguments of a call stopped at entry, among the roots. What fuel
// the exec has left goes back to the budget first, so that settle's grant
// is what the step needs and no more. A collection costs what the heap and
// the stack hold, so at every stop of a long loop over either it would
// take minutes: each action has STOPWORK units to spend and gets STOPRATE
// more at each stop, a frame counting as a unit, and so 8 live bytes, for
// the verifier's walk. All but the longest scripts can pay for each. But
// of stops in a row at one place every other passes: an allocation that
// needs a collection of its own does it again after each of these, for
// more debt than the grant, so it would never end.
static void stopcollect(File *f)
{
    f->unpaid += swashm_fuel(f->exec);
    swashm_setfuel(f->exec, 0);
    #ifdef SWASHM_TEST
    swashm_Frame top = {};
    i64 depth = swashm_backtrace(f->exec, &top, 1);
    b32 again = depth==f->stopdepth && top.func==f->stoptop.func &&
                top.offset==f->stoptop.offset;
    f->stopdepth   = -1;
    f->stopcredit += STOPRATE;
    if (again || f->stopcredit<0) {
        return;
    }
    f->stopdepth = depth;
    f->stoptop   = top;
    b32 ok = 1;
    f->stopcredit -= depth;
    if (f->r->gcstops != 2) {
        f->stopcredit -= swashm_testcollect(f->store).work;
    }
    if (f->r->gcstops != 3) {
        swashm_TestGc t = f->r->gcstops==1 ? swashm_testgc(f->store)
                                           : swashm_testgcminor(f->store);
        f->stopcredit -= t.work + t.livebytes/8;
        ok = t.verified;
    }
    f->gcstops++;
    f->gcstopbad += !ok;
    #endif
}

// Finish a call or instantiation: resume after the swashm module's
// yields, under --debug-suspend at once after each DEBUGSTOP (M16),
// viewing every stop first (dbgstopped), and under --chunk after each
// OUTOFFUEL stop with another grant while the budget lasts, and abandon
// any other resumable stop, so that the exec is idle for the next
// command. A grant pays at least the stopped step, unless it is the
// budget's last and too small, so another stop that used no fuel since is
// a stall: counted, and abandoned. (M12: a bulk op that collects first
// stops again for that, but has paid what it could.) A
// DEBUGSTOP is neither: it uses no fuel, the hook's site having paid,
// and leaves no trace in the outcome, so the digest is the default's.
// The message is copied into a first, since a host's trap text lives
// only until the exec runs again.
static swashm_Result settle(File *f, swashm_Result r, Arena *a)
{
    swashm_Instance *inst   = r.instance;
    i32              yields = 0;
    i64              last   = -1;
    while (r.resumable) {
        if (f->r->dbgsuspend) {
            dbgstopped(f, &r);
        }
        if (r.status==SWASHM_DEBUGSTOP && f->r->dbgsuspend) {
            // resumed past the site: not a yield, a grant, or a stall
        } else if (r.status==SWASHM_YIELDED && yields<MAXYIELDS) {
            yields++;
        } else if (r.status==SWASHM_OUTOFFUEL &&
                   (f->r->chunk || f->r->gcstops)) {
            if (f->r->gcstops) {
                stopcollect(f);
            }
            i64 used = spent(f);
            if (used == last) {
                f->stalls++;
                break;
            }
            Grant g = regrant(f->r->chunk, swashm_fuel(f->exec), f->unpaid,
                              r.need);
            if (!g.ok) {
                break;
            }
            last = g.fuel<r.need ? -1 : used;
            swashm_setfuel(f->exec, g.fuel);
            f->unpaid = g.unpaid;
            f->grants++;
        } else {
            break;
        }
        r    = swashm_resume(f->exec);
        inst = r.instance ? r.instance : inst;
    }
    r.instance = inst;
    r.message  = toswashm(concat(a, fromswashm(r.message), {}));
    if (r.resumable) {
        swashm_abandon(f->exec);
    }
    if (f->r->dbgsuspend) {
        dbgstopped(f, 0);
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
    i64            used    = 0;
    if (r.status == SWASHM_OK) {
        meterstart(f);
        r    = swashm_instantiate(f->exec, m, imports, n);
        f->dbgbadviews += r.status==SWASHM_DEBUGSTOP && !r.instance;
        r    = settle(f, r, a);
        used = spent(f);
        checksteps(f, used, m);
    }
    u64 h = digbyte(f->digest, DIG_INST);
    h = digu64(h, (u64)r.status);
    h = digu64(h, (u64)r.trap);
    h = digu64(h, (u64)r.import);
    h = digstr(h, fromswashm(r.message));
    f->digest = digu64(h, (u64)used);
    return r;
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

static Outcome perform(File *f, Cmd *c, Arena *a)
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
        // A null takes the parameter's type, whatever its spelling, and a
        // non-null reference the non-null parameter of its heap type,
        // (ref extern) for an externref (M9: the script's value is typed
        // (ref extern), a subtype of both, but the JSON says externref)
        if (v->ref==REF_NULL && i<sig.nparams && reffamily(sig.params[i])) {
            args[i].type = sig.params[i];
        } else if (v->ref==REF_HOST && reffamily(v->type) && i<sig.nparams &&
                   sig.params[i]==(v->type | SWASHM_NONNULL)) {
            args[i].type = sig.params[i];
        }
    }
    o.nresults = sig.nresults>0 ? sig.nresults : 0;
    o.results  = alloc<swashm_Val>(a, o.nresults);
    swashm_Func *fn = e.as.func;
    if (f->r->reenter) {
        fn = trampoline(f, e.as.func);
        if (!fn) {
            o.error = "--reenter: no room for a trampoline";
            return o;
        }
        f->target = e.as.func;
        f->ncalls = 0;
        f->dirty  = 0;
        f->inner  = {};
    }
    f->tmp = a;
    meterstart(f);
    swashm_Result r = swashm_call(f->exec, fn, args, (i32)ac->nargs,
                                  o.results, o.nresults);
    o.r    = settle(f, r, a);
    o.fuel = spent(f);
    checksteps(f, o.fuel, 0);
    if (f->r->reenter) {
        o.error = passedon(o.r, f->inner, f->ncalls);
        if (f->dirty && !o.error.data) {
            o.error = "--reenter: an i32 or f32 has something above it";
        }
        o.r = f->ncalls ? f->inner : o.r;
    }
    return o;
}

// An action's outcome into the file's digest.
static void digaction(File *f, Cmd *c, Outcome *o)
{
    u64 h = digbyte(f->digest, DIG_ACTION);
    if (o->error.data) {
        h = digbyte(h, DIG_ERROR);
        f->digest = digstr(h, o->error);
        return;
    }
    h = digu64(h, (u64)o->r.status);
    h = digu64(h, (u64)o->r.trap);
    h = digstr(h, fromswashm(o->r.message));
    h = digu64(h, (u64)o->fuel);
    h = digu64(h, (u64)o->nresults);
    b32 canon = f->r->canon;
    if (c->kind==CMD_RETURN && o->r.status==SWASHM_OK && c->either) {
        i64 match = -1;             // the alternative matched, or -1
        for (iz i = 0; match<0 && o->nresults==1 && i<c->nexpected; i++) {
            match = matchval(c->expected+i, o->results[0], canon,
                             f->store) ? i : -1;
        }
        h = digu64(h, (u64)match);
        if (o->nresults == 1) {
            Val *want = match>=0 ? c->expected+match : 0;
            h = digval(h, o->results[0], want, canon);
        }
    } else if (c->kind==CMD_RETURN && o->r.status==SWASHM_OK) {
        for (i32 i = 0; i < o->nresults; i++) {
            Val *want = i<c->nexpected ? c->expected+i : 0;
            h = digval(h, o->results[i], want, canon);
        }
    }
    f->digest = h;
}

// Perform the command's action, into the digest too.
static Outcome act(File *f, Cmd *c, Arena *a)
{
    Outcome o = perform(f, c, a);
    digaction(f, c, &o);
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
            any |= matchval(c->expected+i, o.results[0], f->r->canon,
                            f->store);
        }
        ok = any;
    } else if (ok) {
        ok = o.nresults == c->nexpected;
        for (iz i = 0; ok && i<c->nexpected; i++) {
            ok = matchval(c->expected+i, o.results[i], f->r->canon,
                          f->store);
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
// text "out of fuel" wants OUTOFFUEL instead, "out of region" OOM.
static void runtrap(File *f, Cmd *c, Arena tmp, i32 want)
{
    Outcome o = act(f, c, &tmp);
    if (!acted(f, c, &o)) {
        return;
    }
    b32 fuelout = wantsfuelout(c->text);
    b32 oom     = wantsoom(c->text);
    b32 ok      = 0;
    if (fuelout) {
        ok = o.r.status == SWASHM_OUTOFFUEL;
    } else if (oom) {
        ok = o.r.status == SWASHM_OOM;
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
    if (fuelout || oom) {
        print(out, fuelout ? Str{", want out of fuel\n"}
                           : Str{", want out of region\n"});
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
//
// Two of the reference interpreter's long forms, quoted whole by asserts
// that run from M10 while every other file quotes their first words, are
// matched by those words: a type mismatch's operand types (two asserts
// in exceptions/throw) and an illegal opcode's hex byte (binary, whose
// 0xff case needs every 3.0 feature). swashm's messages stay 2.0's.
static Output *categorymatch(File *f, Cmd *c, Str message)
{
    Str mismatch = "type mismatch";
    Str longtype = "type mismatch: instruction requires ";
    Str illegal  = "illegal opcode";
    Str longop   = "illegal opcode ";
    if (startswith(message, c->text) ||
        (startswith(c->text, longtype) && message==mismatch) ||
        (startswith(c->text, longop) && message==illegal)) {
        passed(f, c);
        return 0;
    }
    digcmd(f, c, OUT_TEXT);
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
    // A wabt artifact (fixalign): likewise for a huge alignment.
    Str bigalign = "alignment must not be larger than natural";
    Str badoff   = "offset out of range";
    if (want==SWASHM_INVALID && ld.ld.status==SWASHM_INVALID &&
        startswith(c->text, bigalign) &&
        startswith(fromswashm(ld.ld.message), badoff)) {
        Loaded retry = {};
        retry.path = ld.path;
        retry.wasm = fixalign(&tmp, ld.wasm, (iz)ld.ld.offset);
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
        digcmd(f, c, OUT_SWAP);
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
    f->cmd = c;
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

    if (f->r->digest) {
        print(o, f->spath);
        print(o, ": digest: ");
        printdigest(o, f->digest);
        print(o, " commands ");
        print(o, commands(&f->n));
        print(o, "\n");
    }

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

// After a file's last command: --chunk's stalls, --debug's mismatches,
// --gcstops's failed verifications and --alloc's checks fail the file,
// and its digest ends.
static void endfile(File *f)
{
    Output *o = f->out;
    if (f->dbgbad || f->dbgbadviews || (f->r->debug && f->r->verbose)) {
        print(o, f->path);
        print(o, ": debug: ");
        print(o, f->dbgbad);
        print(o, " of ");
        print(o, f->dbgevents);
        print(o, " events had views that disagreed");
        if (f->r->dbgsuspend) {
            print(o, ", ");
            print(o, f->dbgbadviews);
            print(o, " of ");
            print(o, f->dbgviews);
            print(o, " stops and idle execs (");
            print(o, f->dbgstops);
            print(o, " suspensions)");
        }
        print(o, "\n");
        f->n.failed += f->dbgbad || f->dbgbadviews;
    }
    if (f->stalls) {
        print(o, f->path);
        print(o, ": chunk: ");
        print(o, f->stalls);
        print(o, " resumes used no fuel\n");
        f->n.failed++;
    }
    if (f->gcstopbad || (f->r->gcstops && f->r->verbose)) {
        print(o, f->path);
        print(o, ": gcstops: ");
        print(o, f->gcstopbad);
        print(o, " of ");
        print(o, f->gcstops);
        print(o, " collections at ");
        print(o, f->grants);
        print(o, " stops failed to verify\n");
        f->n.failed += f->gcstopbad != 0;
    }
    if (f->store && f->r->alloc) {
        swashm_release(f->store);
        f->store = 0;
        f->exec  = 0;
        Str why  = f->hookerr;
        if (!why.data && f->live) {
            why = "swashm_release left hooked memories unreleased";
        }
        if (why.data) {
            print(o, f->path);
            print(o, ": alloc: ");
            print(o, why);
            print(o, "\n");
            f->n.failed++;
        }
    }
    u64 h = digbyte(f->digest, DIG_END);
    f->digest = digu64(h, (u64)commands(&f->n));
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
    }

    File f   = {};
    f.r      = r;
    f.out    = o;
    f.perm   = &perm;
    f.path   = path;
    f.src    = path;
    f.digest = DIGEST_INIT;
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
    f.spath       = suitepath(&perm, path, r->level);
    u32 missing   = fileneeds(f.spath, r->level);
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
    endfile(&f);

    summary(&f);
    addcounts(&r->total, &f.n);
    r->digestsum += digfile(f.spath, f.digest);
    return f.n.failed || f.overbound || f.nunpaid ||
           (r->strictswaps && f.n.swaps) ? 1 : 0;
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

// GC's value forms (M11), as wasm-tools 1.264.0 writes them, with
// kinds the bits show (no store: matchval's objects need one).
static void testgcvalues(Checks *k, Arena a)
{
    Cmd c = testcmd(&a,
        "{\"type\":\"assert_return\",\"line\":1,\"action\":{"
        "\"type\":\"invoke\",\"field\":\"f\",\"args\":["
        "{\"type\":\"anyref\",\"value\":\"5\"},"
        "{\"type\":\"anyref\",\"value\":\"null\"}]},\"expected\":["
        "{\"type\":\"anyref\"},{\"type\":\"eqref\"},"
        "{\"type\":\"i31ref\"},{\"type\":\"structref\"},"
        "{\"type\":\"arrayref\"},{\"type\":\"anyref\",\"value\":\"7\"},"
        "{\"type\":\"anyref\",\"value\":\"null\"},{\"type\":\"nullref\"},"
        "{\"type\":\"externref\",\"value\":\"7\"}]}");
    check(k, !c.bad.data && !c.unsupported.data && c.nexpected==9 &&
             c.action.nargs==2, "parse GC values");
    if (c.nexpected==9 && c.action.nargs==2) {
        Val *x = c.action.args;
        check(k, x[0].type==SWASHM_ANYREF && x[0].ref==REF_HOST &&
                 x[0].as.ref==swashm_externref(5), "(ref.host 5) argument");
        check(k, x[1].type==SWASHM_ANYREF && x[1].ref==REF_NULL,
              "(ref.null any) argument");
        Val *w = c.expected;
        check(k, w[0].ref==REF_ANY && w[1].ref==REF_EQ &&
                 w[2].ref==REF_I31 && w[3].ref==REF_STRUCT &&
                 w[4].ref==REF_ARRAY, "the GC classes");
        swashm_Val i31  = testval(SWASHM_ANYREF, swashm_i31(-3));
        swashm_Val host = testval(SWASHM_ANYREF, swashm_externref(7));
        swashm_Val null = testval(SWASHM_ANYREF, 0);
        swashm_Val ext  = testval(SWASHM_EXTERNREF, swashm_externref(7));
        swashm_Val eqi  = testval(SWASHM_EQREF, swashm_i31(0));
        check(k, matchval(w+0, i31) && matchval(w+0, host) &&
                 !matchval(w+0, null), "(ref.any) is any non-null");
        check(k, matchval(w+1, i31) && matchval(w+1, eqi) &&
                 !matchval(w+1, host) && !matchval(w+1, null),
              "(ref.eq) takes an i31, not a host word");
        check(k, matchval(w+2, i31) && !matchval(w+2, host),
              "(ref.i31)");
        check(k, !matchval(w+3, i31) && !matchval(w+3, null) &&
                 !matchval(w+4, i31) && !matchval(w+4, host),
              "(ref.struct) and (ref.array) reject other kinds");
        check(k, matchval(w+5, host) &&
                 !matchval(w+5, testval(SWASHM_ANYREF, swashm_externref(6))) &&
                 !matchval(w+5, i31), "(ref.host 7)");
        check(k, matchval(w+6, null) && !matchval(w+6, i31) &&
                 !matchval(w+6, ext), "(ref.null any)");
        check(k, matchval(w+7, null) && matchval(w+7, testval(SWASHM_I31REF,
                                                              0)),
              "(ref.null none) matches an any null");
        check(k, matchval(w+8, ext) && !matchval(w+8, host),
              "(ref.extern 7) wants the extern hierarchy");
        check(k, !matchval(w+1, testval(SWASHM_EXTERNREF, swashm_i31(1))),
              "an externalized i31 is not an eqref");

        // A concrete result type is either hierarchy's: a struct type's
        // word, null when the whole value is 0.
        swashm_Val conc = testval(SWASHM_CONCRETE|0x01|(u64)3<<32, 0);
        check(k, matchval(w+6, conc) && matchval(w+7, conc) &&
                 !matchval(w+0, conc), "a concrete null");
        conc.as.ref = swashm_i31(1);    // only kinds without a store
        check(k, matchval(w+1, conc) && !matchval(w+6, conc),
              "a concrete non-null in the any hierarchy");
    }

    c = testcmd(&a,
        "{\"type\":\"action\",\"line\":1,\"action\":{\"type\":\"invoke\","
        "\"field\":\"f\",\"args\":[{\"type\":\"eqref\"}]},"
        "\"expected\":[]}");
    check(k, c.bad.data != 0, "a value-less eqref argument is bad");
    c = testcmd(&a,
        "{\"type\":\"action\",\"line\":1,\"action\":{\"type\":\"invoke\","
        "\"field\":\"f\",\"args\":[{\"type\":\"structref\","
        "\"value\":\"1\"}]},\"expected\":[]}");
    check(k, c.bad.data != 0, "a structref with a value is bad");
    c = testcmd(&a,
        "{\"type\":\"action\",\"line\":1,\"action\":{\"type\":\"invoke\","
        "\"field\":\"f\",\"args\":[{\"type\":\"anyref\","
        "\"value\":\"1073741824\"}]},\"expected\":[]}");
    check(k, !c.bad.data && c.unsupported.data,
          "an anyref host value of 2^30 is unsupported");
    c = testcmd(&a,
        "{\"type\":\"action\",\"line\":1,\"action\":{\"type\":\"invoke\","
        "\"field\":\"f\",\"args\":[{\"type\":\"anyref\","
        "\"value\":\"x\"}]},\"expected\":[]}");
    check(k, c.bad.data != 0, "a bad anyref value is bad");

    check(k, gcdigword(swashm_externref(3)) == swashm_externref(3) &&
             gcdigword(swashm_i31(9)) == swashm_i31(9) &&
             gcdigword(0) == 0 && gcdigword(0x10040) == 8 &&
             gcdigword(0x20000) == 8, "digest words: objects as 8");
    u64 d1 = digval(DIGEST_INIT, testval(SWASHM_ANYREF, 0x10040), 0, 0);
    u64 d2 = digval(DIGEST_INIT, testval(SWASHM_ANYREF, 0x10080), 0, 0);
    u64 d3 = digval(DIGEST_INIT, testval(SWASHM_ANYREF, swashm_i31(1)), 0, 0);
    check(k, d1==d2 && d1!=d3, "digest: objects alike, i31 apart");
    check(k, wantsoom("out of region") && !wantsoom("out of fuel") &&
             !wantsoom("out of memory"), "out of region text");
}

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
        check(k, matchfloat(PAT_EXACT, n->bits, n->bits, n->width, 0),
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
        "\"field\":\"f\",\"args\":[{\"type\":\"stringref\","
        "\"value\":\"null\"}]},\"expected\":[]}");
    check(k, !c.bad.data && c.unsupported=="stringref",
          "an unknown value type is unsupported");

    testgcvalues(k, a);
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

    // wasm-tools' spellings (M9, §9.2), as it writes them: compact
    c = testcmd(&a,
        "{\"type\":\"module_definition\",\"line\":3,\"name\":\"M\","
        "\"filename\":\"x.0.wasm\",\"module_type\":\"binary\"}");
    check(k, c.kind==CMD_MODULE && c.isdef && c.name=="M" && !c.istext &&
             c.filename=="x.0.wasm" && !c.bad.data,
          "wasm-tools: module_definition");
    c = testcmd(&a,
        "{\"type\":\"module_definition\",\"line\":8,"
        "\"filename\":\"x.5.wasm\",\"module_type\":\"binary\"}");
    check(k, c.kind==CMD_MODULE && c.isdef && !c.name.data,
          "wasm-tools: an unnamed module_definition");
    c = testcmd(&a,
        "{\"type\":\"module_instance\",\"line\":10,\"instance\":\"I1\","
        "\"module\":\"M\"}");
    check(k, c.kind==CMD_INSTANCE && c.instance=="I1" &&
             c.definition=="M" && !c.bad.data, "wasm-tools: module_instance");
    c = testcmd(&a,
        "{\"type\":\"module\",\"line\":83,\"filename\":\"x.4.wat\","
        "\"module_type\":\"text\",\"binary_filename\":\"x.4.wasm\"}");
    check(k, c.kind==CMD_MODULE && !c.isdef && !c.istext &&
             c.filename=="x.4.wasm", "wasm-tools: a text module encoded");
    c = testcmd(&a,
        "{\"type\":\"assert_invalid\",\"line\":214,\"filename\":"
        "\"x.1.wat\",\"module_type\":\"text\",\"binary_filename\":"
        "\"x.1.wasm\",\"text\":\"offset out of range\"}");
    check(k, c.kind==CMD_INVALID && !c.istext && c.filename=="x.1.wasm" &&
             c.text=="offset out of range",
          "wasm-tools: an invalid text module encoded");
    c = testcmd(&a,
        "{\"type\":\"assert_malformed\",\"line\":5,\"filename\":"
        "\"x.2.wat\",\"module_type\":\"text\",\"text\":\"unknown operator\"}");
    check(k, c.kind==CMD_MALFORMED && c.istext && c.filename=="x.2.wat",
          "wasm-tools: a text module it could not encode");
    c = testcmd(&a,
        "{\"type\":\"module\",\"line\":1,\"filename\":\"x.0.wasm\","
        "\"module_type\":\"quote\"}");
    check(k, c.bad.data != 0, "an unknown module_type is bad");
    c = testcmd(&a,
        "{\"type\":\"assert_return\",\"line\":95,\"action\":{\"type\":"
        "\"invoke\",\"field\":\"run\",\"args\":[{\"type\":\"i32\","
        "\"value\":\"3\"}]},\"expected\":[{\"type\":\"i32\","
        "\"value\":\"-9\"}]}");
    check(k, c.kind==CMD_RETURN && c.nexpected==1 && !c.bad.data &&
             c.expected[0].as.f32==0xfffffff7,
          "wasm-tools: a signed integer");
    c = testcmd(&a,
        "{\"type\":\"assert_return\",\"line\":27,\"action\":{\"type\":"
        "\"invoke\",\"field\":\"f\",\"args\":[]},\"expected\":[{\"type\":"
        "\"either\",\"values\":[{\"type\":\"i32\",\"value\":\"1\"},"
        "{\"type\":\"i32\",\"value\":\"2\"},{\"type\":\"i32\","
        "\"value\":\"3\"}]}]}");
    check(k, c.kind==CMD_RETURN && c.either && c.nexpected==3 &&
             !c.bad.data && !c.unsupported.data &&
             c.expected[2].as.f32==3, "wasm-tools: either");
    c = testcmd(&a,
        "{\"type\":\"assert_return\",\"line\":28,\"action\":{\"type\":"
        "\"invoke\",\"field\":\"f\",\"args\":[]},\"expected\":[{\"type\":"
        "\"either\",\"values\":[{\"type\":\"i32\",\"value\":\"1\"}]},"
        "{\"type\":\"i32\",\"value\":\"2\"}]}");
    check(k, c.kind==CMD_RETURN && !c.either && c.unsupported=="either",
          "wasm-tools: either among results is unsupported");
    c = testcmd(&a,
        "{\"type\":\"assert_return\",\"line\":29,\"action\":{\"type\":"
        "\"invoke\",\"field\":\"f\",\"args\":[]},\"expected\":[{\"type\":"
        "\"either\",\"values\":7}]}");
    check(k, c.bad.data != 0, "wasm-tools: either without values is bad");
    c = testcmd(&a,
        "{\"type\":\"assert_return\",\"line\":30,\"action\":{\"type\":"
        "\"invoke\",\"field\":\"f\",\"args\":[{\"type\":\"funcref\","
        "\"value\":null},{\"type\":\"externref\",\"value\":null}]},"
        "\"expected\":[{\"type\":\"funcref\",\"value\":null},"
        "{\"type\":\"funcref\"},{\"type\":\"refnull\"}]}");
    check(k, c.kind==CMD_RETURN && !c.bad.data && !c.unsupported.data &&
             c.action.nargs==2 && c.action.args[0].ref==REF_NULL &&
             c.action.args[1].ref==REF_NULL && c.nexpected==3 &&
             c.expected[0].ref==REF_NULL && c.expected[1].ref==REF_NONNULL &&
             c.expected[2].ref==REF_NULL,
          "JSON null references (a tolerance, §9.2)");
    // wasm-tools 1.264.0's own output for (ref.null func), (ref.null
    // extern), (ref.null) and (ref.null noextern), as it writes them
    c = testcmd(&a,
        "{\"type\":\"assert_return\",\"line\":4,\"action\":{\"type\":"
        "\"invoke\",\"field\":\"f\",\"args\":[{\"type\":\"funcref\","
        "\"value\":\"null\"},{\"type\":\"externref\",\"value\":\"null\"}]},"
        "\"expected\":[{\"type\":\"funcref\",\"value\":\"null\"},"
        "{\"type\":\"externref\",\"value\":\"null\"},{\"type\":\"refnull\"},"
        "{\"type\":\"nullexternref\"}]}");
    check(k, c.kind==CMD_RETURN && !c.bad.data && !c.unsupported.data &&
             c.action.nargs==2 && c.action.args[0].ref==REF_NULL &&
             c.action.args[0].type==SWASHM_FUNCREF &&
             c.action.args[1].ref==REF_NULL &&
             c.action.args[1].type==SWASHM_EXTERNREF && c.nexpected==4 &&
             c.expected[0].ref==REF_NULL && c.expected[1].ref==REF_NULL &&
             c.expected[2].ref==REF_NULL &&
             c.expected[3].type==SWASHM_NULLEXTERNREF &&
             c.expected[3].ref==REF_NULL,
          "wasm-tools: \"null\" references");
    c = testcmd(&a,
        "{\"type\":\"assert_return\",\"line\":31,\"action\":{\"type\":"
        "\"invoke\",\"field\":\"f\",\"args\":[]},\"expected\":[{\"type\":"
        "\"funcref\",\"value\":false}]}");
    check(k, c.bad.data != 0, "a reference value of false is bad");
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

struct GrantCase {
    i64 q, rem, unpaid, need;
    i64 fuel, left;                 // the grant, if ok
    b32 ok;
};

static void testgrants(Checks *k)
{
    static GrantCase cases[] = {
        {1,    0, 100,   5,   5,  95, 1},   // need over q
        {7,    2, 100,   5,   9,  93, 1},   // q over need, rem kept
        {1000, 0,  10,   5,  10,   0, 1},   // the budget's rest
        {1,    2,   2,   5,   4,   0, 1},   // its rest, short of need
        {1,    0,   0,   1,   0,   0, 0},   // nothing left
        {1,    2,   0,   5,   2,   0, 0},   // likewise
        {1,    3, 1000, 100, 103, 900, 1},  // a large step, whole
    };
    for (iz i = 0; i < countof(cases); i++) {
        GrantCase *c = cases + i;
        Grant      g = regrant(c->q, c->rem, c->unpaid, c->need);
        check(k, g.ok==c->ok && g.fuel==c->fuel && g.unpaid==c->left,
              "regrant");
    }
}

static void testdigests(Checks *k, Arena a)
{
    // Constants from an independent implementation of format 1
    check(k, digu64(DIGEST_INIT, 0x0102030405060708) == 0x8b6830c1be0c5300,
          "digest: an integer, little-endian");
    check(k, digstr(DIGEST_INIT, "abc") == 0xccd87dfe6bb27dc1,
          "digest: a string");
    check(k, digfile("address", 0x0123456789abcdef) == 0x48a386a0bb69aa34,
          "digest: a file's share of the run's");

    check(k, nanclass(0x7fc00000, 32, 0)==NAN_CANON &&
             nanclass(0xffc00000, 32, 0)==NAN_CANON &&
             nanclass(0xfff8000000000000, 64, 0)==NAN_CANON,
          "nanclass: canonical, either sign");
    check(k, nanclass(0x7fc00001, 32, 0)==NAN_QUIET &&
             nanclass(0xfff8000000000001, 64, 0)==NAN_QUIET,
          "nanclass: a quiet payload");
    check(k, nanclass(0x7fa00000, 32, 0)==NAN_EXACT &&
             nanclass(0x3f800000, 32, 0)==NAN_EXACT &&
             nanclass(0x7fc00000, 32, 1)==NAN_EXACT,
          "nanclass: signaling, numbers, and canon's exact bits");

    u64 h1 = digval(DIGEST_INIT, testval(SWASHM_F32, 0x7fc00123), 0, 0);
    u64 h2 = digval(DIGEST_INIT, testval(SWASHM_F32, 0xffc00456), 0, 0);
    u64 h3 = digval(DIGEST_INIT, testval(SWASHM_F32, 0x7fc00123), 0, 1);
    u64 h4 = digval(DIGEST_INIT, testval(SWASHM_F32, 0xffc00456), 0, 1);
    check(k, h1==h2 && h3!=h4, "digest: quiet NaNs by class, or exact");
    Val wf = {};
    wf.type = SWASHM_V128;
    wf.lane = LANE_F32;
    Val wi  = wf;
    wi.lane = LANE_I32;
    u64 v1 = digval(DIGEST_INIT, testv128(0x7fc00000, 1, 2, 3), &wf, 0);
    u64 v2 = digval(DIGEST_INIT, testv128(0xffc00000, 1, 2, 3), &wf, 0);
    u64 v3 = digval(DIGEST_INIT, testv128(0xffc00000, 1, 2, 3), &wi, 0);
    u64 v4 = digval(DIGEST_INIT, testv128(0x7fc00000, 1, 2, 4), &wf, 0);
    u64 v5 = digval(DIGEST_INIT, testv128(0x7fc00000, 1, 2, 4), 0, 0);
    check(k, v1==v2 && v2!=v3 && v1!=v4 && v4!=v5, "digest: v128 lanes");
    Val wp    = {};
    wp.type   = SWASHM_F64;
    wp.pat[0] = PAT_ARITH;
    u64 p1 = digval(DIGEST_INIT, testval(SWASHM_F64, 0x7ff8000000000000),
                    &wp, 0);
    u64 p2 = digval(DIGEST_INIT, testval(SWASHM_F64, 0xfff8000000000001),
                    &wp, 0);
    u64 p3 = digval(DIGEST_INIT, testval(SWASHM_F64, 0x7ff8000000000000),
                    0, 0);
    u64 p4 = digval(DIGEST_INIT, testval(SWASHM_F64, 0xfff8000000000001),
                    &wp, 1);
    check(k, p1==p2 && p1!=p3 && p2!=p4,
          "digest: a NaN pattern, unless --canon");
    u64 r1 = digval(DIGEST_INIT, testval(SWASHM_EXTERNREF,
                                         swashm_externref(1)), 0, 0);
    u64 r2 = digval(DIGEST_INIT, testval(SWASHM_EXTERNREF,
                                         swashm_externref(2)), 0, 0);
    check(k, r1 != r2, "digest: externref payloads");

    Output *o = newoutput(&a, 0, -1);
    printdigest(o, 0x00000000000001ff);
    check(k, Str{o->buf, o->len}=="00000000000001ff", "printdigest");
}

static void testpassedon(Checks *k)
{
    swashm_Result inner = {};
    swashm_Result outer = {};
    check(k, !passedon(outer, inner, 1).data, "passedon: OK");
    outer.status = SWASHM_BADCALL;
    check(k, !passedon(outer, inner, 0).data, "passedon: refused early");
    check(k, passedon(outer, inner, 1).data != 0, "passedon: a lost OK");

    inner.status  = SWASHM_TRAP;
    inner.trap    = SWASHM_TRAP_DIVZERO;
    inner.message = swashm_str("integer divide by zero");
    outer.status  = SWASHM_TRAP;
    outer.trap    = SWASHM_TRAP_HOST;
    outer.message = inner.message;
    check(k, !passedon(outer, inner, 1).data, "passedon: a trap");
    outer.message = swashm_str("integer divide");
    check(k, passedon(outer, inner, 1).data != 0, "passedon: a cut message");
    outer.message = inner.message;
    outer.trap    = SWASHM_TRAP_DIVZERO;
    check(k, passedon(outer, inner, 1).data != 0,
          "passedon: a trap passed on as a host trap");

    inner = {};
    inner.status    = SWASHM_OUTOFFUEL;
    outer           = inner;
    outer.resumable = 1;
    check(k, !passedon(outer, inner, 1).data, "passedon: a nested stop");
    inner.resumable = 1;
    check(k, passedon(outer, inner, 1).data != 0,
          "passedon: a nested stop is never resumable");
}

static void testcleanslots(Checks *k)
{
    u64         junk    = (u64)1 << 32;
    swashm_Type types[] = {SWASHM_I64, SWASHM_V128, SWASHM_I32, SWASHM_F32};
    u64         slots[] = {junk, junk, junk, 0xffffffff, 0x80000000};
    check(k, cleanslots(types, 0, slots), "cleanslots: none");
    check(k, cleanslots(types, 4, slots), "cleanslots: other types");
    slots[3] |= junk;
    check(k, !cleanslots(types, 4, slots), "cleanslots: an i32");
    slots[3] = 0;
    slots[4] = (u64)1 << 63;
    check(k, !cleanslots(types, 4, slots), "cleanslots: an f32");
    check(k, cleanslots(types, 3, slots), "cleanslots: past the values");
}

#ifdef SPECTEST_PAGES
// The hook's own checks, on real pages.
static void testhook(Checks *k, Runner *sr, Arena a)
{
    File f = {};
    f.r    = sr;
    f.perm = &a;
    iz   P = HOOKPAGE;
    byte *m = (byte *)allochook(&f, 0, 0, P, 4*P);
    check(k, m && f.live==1 && !f.hookerr.data, "hook: reserve");
    if (!m) {
        return;
    }
    b32 zero = 1;
    for (iz i = 0; i < P; i += 4096) {
        zero &= !m[i];
    }
    m[0] = 1;
    m[P-1] = 2;
    check(k, zero, "hook: committed pages read as zero");
    check(k, allochook(&f, m, P, 3*P, 4*P)==m && f.blocks->committed==3*P,
          "hook: grow in place");
    check(k, !m[P] && !m[3*P-1] && m[0]==1 && m[P-1]==2,
          "hook: growth keeps the contents, zeroes the rest");
    check(k, !allochook(&f, m, P, 4*P, 4*P) && f.hookerr.data,
          "hook: a stale old size breaks the contract");
    f.hookerr = {};
    check(k, !allochook(&f, m, 3*P, 5*P, 4*P) && f.hookerr.data,
          "hook: growth past max breaks the contract");
    f.hookerr = {};
    check(k, !allochook(&f, m, 3*P, 0, 4*P) && !f.live && !f.hookerr.data,
          "hook: release");
    check(k, !allochook(&f, m, 0, 0, 4*P) && f.hookerr.data,
          "hook: a released block");
    f.hookerr = {};
    byte *z = (byte *)allochook(&f, 0, 0, 0, 0);
    check(k, z && f.live==1, "hook: an empty memory gets a block");
    allochook(&f, z, 0, 0, 0);
    check(k, !f.live && !f.hookerr.data, "hook: an empty memory's release");

    // alloc32, as for simd_align.wast's 46 live memories: the first
    // eight spend the budget at HOOKSMALL each, the rest get their size.
    Runner r32 = *sr;
    r32.alloc32 = 1;
    File g = {};
    g.r    = &r32;
    g.perm = &a;
    b32 all = 1;
    for (i32 i = 0; i < 46; i++) {
        all &= !!allochook(&g, 0, 0, P, HOOKBUDGET);
    }
    check(k, all && g.live==46 && g.reserved==HOOKBUDGET+38*P,
          "hook: alloc32 keeps a file's memories within its budget");
    i32 nsmall = 0;
    for (Block *b = g.blocks; b; b = b->next) {
        nsmall += b->reserved == HOOKSMALL;
    }
    check(k, nsmall==8 && g.blocks->reserved==P,
          "hook: alloc32 reserves HOOKSMALL until the budget is spent");
    check(k, !allochook(&g, g.blocks->base, P, 2*P, HOOKBUDGET) &&
             !g.hookerr.data, "hook: alloc32 refuses growth past budget");
    for (Block *b = g.blocks; b; b = b->next) {
        allochook(&g, b->base, b->committed, 0, HOOKBUDGET);
    }
    check(k, !g.live && !g.reserved && !g.hookerr.data,
          "hook: alloc32 releases return the budget");
}
#endif

// A module importing swashm.yield, exporting loop ([i32] -> [i32],
// counting down to 0, 5 units an iteration), trap (unreachable) and
// yield2 ([i32] -> [i32], two yields, then its argument).
static u8 modesmodule[] = {
    0, 'a', 's', 'm', 1, 0, 0, 0,
    1, 9, 2, 0x60, 1, 0x7f, 1, 0x7f, 0x60, 0, 0,    // type: 2
    2, 0x10, 1,                                     // import: 1
    6, 's', 'w', 'a', 's', 'h', 'm',
    5, 'y', 'i', 'e', 'l', 'd', 0, 1,
    3, 4, 3, 0, 1, 0,                               // func: 3
    7, 0x18, 3,                                     // export: 3
    4, 'l', 'o', 'o', 'p', 0, 1,
    4, 't', 'r', 'a', 'p', 0, 2,
    6, 'y', 'i', 'e', 'l', 'd', '2', 0, 3,
    10, 0x1f, 3,                                    // code: 3
    16, 0, 0x03, 0x40, 0x20, 0, 0x41, 1, 0x6b,      // loop
        0x22, 0, 0x0d, 0, 0x0b, 0x20, 0, 0x0b,
    3, 0, 0x00, 0x0b,                               // unreachable
    8, 0, 0x10, 0, 0x10, 0, 0x20, 0, 0x0b,          // yield yield arg
};

// An action's outcome with its first result kept: the results lie in
// the arena that runmodes takes by value, which the next run reuses.
struct ModeAct {
    Outcome o;                      // results null
    i32     value;                  // the first result, else 0
};

struct ModeRun {
    ModeAct loop;
    ModeAct trap;
    ModeAct yield2;
    i64     grants;
    i64     collects;               // --gcstops's
    b32     ok;                     // setup, instance and release worked
};

// Invoke an export of the current instance as an action, with one i32
// argument unless it is "trap".
static ModeAct testact(File *f, Str field, i32 arg, Arena *a)
{
    Val *v    = alloc<Val>(a);
    v->type   = SWASHM_I32;
    v->as.i32 = arg;
    Cmd c = {};
    c.kind         = CMD_ACTION;
    c.action.field = field;
    c.action.args  = v;
    c.action.nargs = field=="trap" ? 0 : 1;
    ModeAct r = {};
    r.o         = act(f, &c, a);
    r.value     = r.o.nresults ? r.o.results[0].as.i32 : 0;
    r.o.results = 0;
    return r;
}

// The modes module's three exports, run in one store of xr's modes in
// xr's region, which then ends as a file does (endfile).
static ModeRun runmodes(Runner *xr, swashm_Module *m, Arena a)
{
    ModeRun r = {};
    File    f = {};
    f.r       = xr;
    f.out     = xr->out;
    f.perm    = &a;
    f.src     = "selftest";
    f.digest  = DIGEST_INIT;
    if (setupstore(&f).status != SETUP_OK) {
        return r;
    }
    swashm_Result in = makeinstance(&f, m, &a);
    if (in.status==SWASHM_OK && in.instance) {
        Inst *inst = alloc<Inst>(&a);
        inst->inst = in.instance;
        f.current  = inst;
        r.loop     = testact(&f, "loop", 100, &a);
        r.trap     = testact(&f, "trap", 0, &a);
        r.yield2   = testact(&f, "yield2", 8, &a);
        r.ok       = 1;
    }
    r.grants   = f.grants;
    r.collects = f.gcstops;
    endfile(&f);
    r.ok &= !f.n.failed && !f.stalls;
    return r;
}

static b32 sameoutcome(ModeAct *x, ModeAct *y)
{
    Outcome *a = &x->o;
    Outcome *b = &y->o;
    return !a->error.data && !b->error.data &&
           a->r.status==b->r.status && a->r.trap==b->r.trap &&
           a->fuel==b->fuel && a->nresults==b->nresults &&
           x->value==y->value;
}

// Each mode against the default, through the library.
static void testmodes(Checks *k, Runner *sr, Arena a)
{
    iz    quarter = (a.end - a.beg)/4;
    Arena scratch = {a.end-quarter, a.end};
    a.end = scratch.beg;
    swashm_Module *m = testload(&a, scratch, modesmodule,
                                countof(modesmodule));
    check(k, m != 0, "selftest modes module loads");
    if (!m) {
        return;
    }
    Runner xr = *sr;
    iz half   = (a.end - a.beg)/2;
    xr.region = {a.end-half, a.end};
    a.end     = xr.region.beg;
    xr.fuel   = 100000;

    ModeRun base = runmodes(&xr, m, a);
    check(k, base.ok && base.loop.o.r.status==SWASHM_OK &&
             base.loop.o.nresults==1 && !base.loop.value &&
             base.loop.o.fuel>=500, "modes: loop");
    check(k, base.trap.o.r.status==SWASHM_TRAP &&
             base.trap.o.r.trap==SWASHM_TRAP_UNREACHABLE, "modes: trap");
    check(k, base.yield2.o.r.status==SWASHM_OK &&
             base.yield2.value==8, "modes: yield2");

    i64 chunks[] = {1, 7, 1000};
    for (iz i = 0; i < countof(chunks); i++) {
        xr.chunk  = chunks[i];
        ModeRun c = runmodes(&xr, m, a);
        check(k, c.ok && sameoutcome(&c.loop, &base.loop) &&
                 sameoutcome(&c.trap, &base.trap) &&
                 sameoutcome(&c.yield2, &base.yield2),
              "modes: --chunk gives the same outcomes and fuel");
        check(k, chunks[i]>base.loop.o.fuel ? !c.grants : c.grants>=2,
              "modes: --chunk resumes");
    }
    xr.chunk = 7;
    xr.fuel  = 100;                 // out of fuel, as with one grant
    ModeRun lo = runmodes(&xr, m, a);
    xr.chunk = 0;
    ModeRun l1 = runmodes(&xr, m, a);
    check(k, lo.ok && l1.ok && lo.loop.o.r.status==SWASHM_OUTOFFUEL &&
             sameoutcome(&lo.loop, &l1.loop),
          "modes: --chunk runs out where one grant does");
    xr.fuel = 100000;

    #ifdef SWASHM_TEST
    for (i32 n = 1; n <= 3; n++) {
        xr.gcstops = n;             // no heap here, so the same fuel too
        ModeRun g  = runmodes(&xr, m, a);
        check(k, g.ok && sameoutcome(&g.loop, &base.loop) &&
                 sameoutcome(&g.trap, &base.trap) &&
                 sameoutcome(&g.yield2, &base.yield2),
              "modes: --gcstops gives the same outcomes");
        check(k, g.grants>=100 && g.collects>=g.grants/2,
              "modes: --gcstops stops at every charge and collects");
    }
    xr.gcstops = 0;
    #endif

    xr.reenter = 1;
    for (i64 q = 0; q < 2; q++) {
        xr.chunk  = q;
        ModeRun r = runmodes(&xr, m, a);
        check(k, r.ok && sameoutcome(&r.loop, &base.loop) &&
                 sameoutcome(&r.trap, &base.trap),
              "modes: --reenter gives the same outcomes and fuel");
        check(k, sameoutcome(&r.yield2, &base.yield2),
              "modes: --reenter's nested yields, the default's fuel");
        check(k, !r.grants, "modes: --reenter --chunk: an action's nested "
                            "call runs on the whole budget, never regranted");
    }
    xr.reenter = 0;
    xr.chunk   = 0;

    #ifdef SPECTEST_PAGES
    xr.alloc  = 1;
    ModeRun h = runmodes(&xr, m, a);
    check(k, h.ok && sameoutcome(&h.loop, &base.loop),
          "modes: --alloc, every memory released");
    #endif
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
    testgrants(&k);
    testdigests(&k, sr.scratch);
    testpassedon(&k);
    testcleanslots(&k);
    #ifdef SPECTEST_PAGES
    testhook(&k, &sr, sr.scratch);
    #endif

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
    testmodes(&k, &sr, a);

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
"  --steps N        the steps of work a unit of fuel may buy (test build)\n"
"  --plain          plain translation (test build)\n"
"  --debug          load for debugging; step and inspect every instruction\n"
"  --debug-every N  --debug, inspecting at every Nth event\n"
"  --debug-suspend N\n"
"                   --debug, suspending and inspecting at every Nth site\n"
"                   that may suspend, resuming at once\n"
"  --stress         GC stress mode: collect at every allocation (test build)\n"
"  --gcstress N     GC stress mode N: 1 major, 2 minor, 3 minor and every\n"
"                   store buffer overflowing (test build)\n"
"  --gcstops N      stop for fuel at every charge, and collect there: 1\n"
"                   major, 2 minor, 3 the exception heap (test build)\n"
"  --gcmax N        cap the GC heap at N bytes (swashm_Config.gcmax)\n"
"  --gcyoung N      the GC heap's young generation (swashm_Config.gcyoung)\n"
"  --canon          load with SWASHM_LOAD_CANONNAN: NaN results canonical\n"
"  --chunk Q        fuel in grants of max(Q, need), resuming until done\n"
"  --reenter        call every action through a nested host call\n"
"  --alloc          memories from a reserve-and-commit swashm_Alloc hook\n"
"  --alloc32        --alloc reserving as on 32-bit hosts: 64 MiB at most,\n"
"                   512 MiB a file, then each memory's initial size\n"
"  --digest         print a digest of every file's outcomes\n"
"  --fuel N         fuel per action and start function (2^34)\n"
"  --line N         stop before the first command after line N\n"
"  --expect-commands N, --expect-passed N\n"
"                   fail unless the totals over every file equal N\n"
"  --self-test      check the runner itself\n"
"  -v               print every command\n";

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
    #ifdef SWASHM_TEST
    r.steps      = SWASHM_STEPFUEL;
    #endif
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
                   a=="--gcstops" || a=="--census-work" ||
                   a=="--expect-commands" ||
                   a=="--expect-passed" || a=="--gcmax" ||
                   a=="--gcyoung" || a=="--gcstress" || a=="--steps" ||
                   a=="--debug-every" || a=="--debug-suspend") {
            i64 n = parsecount(value);
            if (n<0 || (a=="--chunk" && !n) ||
                (a=="--debug-every" && !n) ||
                (a=="--debug-suspend" && !n) ||
                (a=="--census-work" && n>100) ||
                ((a=="--gcstress" || a=="--gcstops") && (n<1 || n>3))) {
                return usage(err, "bad value for", a);
            }
            if (a == "--fuel") {
                r.fuel = n<SWASHM_FUELMAX ? n : SWASHM_FUELMAX;
            } else if (a == "--chunk") {
                r.chunk = n;
            } else if (a == "--line") {
                r.line = n;
            } else if (a == "--census-work") {
                r.censuswork = n;
            } else if (a == "--expect-commands") {
                expectcommands = n;
            } else if (a == "--expect-passed") {
                expectpassed = n;
            } else if (a == "--steps") {
                r.steps = n;
            } else if (a == "--gcmax") {
                r.gcmax = n;
            } else if (a == "--gcyoung") {
                r.gcyoung = n;
            } else if (a == "--gcstress") {
                r.stress = (i32)n;
            } else if (a == "--gcstops") {
                r.gcstops = (i32)n;
            } else if (a == "--debug-every") {
                r.debug    = 1;
                r.dbgevery = n;
            } else if (a == "--debug-suspend") {
                r.debug      = 1;
                r.dbgsuspend = n;
            }
            i++;
        } else if (a == "--reenter") {
            r.reenter = 1;
        } else if (a == "--alloc") {
            r.alloc = 1;
        } else if (a == "--alloc32") {
            r.alloc   = 1;
            r.alloc32 = 1;
        } else if (a == "--digest") {
            r.digest = 1;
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
        } else if (a == "--debug") {
            r.debug = 1;
        } else if (a == "--stress") {
            r.stress = 1;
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
    if (r.debug && !r.dbgevery && !r.dbgsuspend) {
        r.dbgevery = 1;             // plain --debug: every event
    }
    if (self) {
        return selftest(&r, mem);
    } else if (!nfiles) {
        return usage(err, "no JSON files", {});
    }

    #ifdef SWASHM_TEST
    swashm_Test hooks = {};
    hooks.plain    = r.plain;
    hooks.gcstress = r.stress;
    swashm_testset(&hooks);
    r.steps = r.stress ? (i64)SWASHM_STEPFUEL : r.steps;
    #else
    if (r.census || r.plain || r.stress || r.gcstops) {
        return usage(err, "--census, --plain, --stress, --gcstress and "
                     "--gcstops need swashm-spectest-test", {});
    }
    #endif
    r.alloc32 |= r.alloc && sizeof(void *)<8;
    #ifndef SPECTEST_PAGES
    if (r.alloc) {
        return usage(err, "--alloc needs a platform layer with pages", {});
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
    if (r.debug) {                  // the views' scratch, from the perm
        r.dbgscratch = {r.perm.end-eighth, r.perm.end};
        r.perm.end   = r.dbgscratch.beg;
    }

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
    if (r.digest) {
        print(out, "total: digest ");
        printdigest(out, r.digestsum);
        print(out, " files ");
        print(out, ran);
        print(out, "\n");
    }
    b32 held = expected(out, expectcommands, commands(&r.total), "commands");
    held    &= expected(out, expectpassed, allpassed(&r.total), "passed");
    status   = expectstatus(status, held);
    flush(out);
    return out->err ? 2 : status;
}
