// base.cpp: foundation: types, assertions, arena allocation, strings,
// hashing, sort
//
// The guarded block is the house base. A host that includes swashm.cpp
// into its own unity build defines SWASHM_HOSTBASE and provides those
// names itself, at global scope, where lookup from swashm_internal
// finds them (§1.3). Nothing else here uses a name from the house base:
// allocation is make/makeback/makebytes, which return null on failure
// instead of calling a host's os_oom, and strings are swashm_Str.
//
// This is free and unencumbered software released into the public domain.

#ifndef SWASHM_HOSTBASE
using u8   = unsigned char;
using b32  = decltype(0);
using i32  = decltype(0);
using u32  = decltype(0u);
using i64  = decltype(0ll);
using u64  = decltype(0ull);
using iz   = decltype((u8 *)0 - (u8 *)0);
using uz   = decltype(sizeof(0));
using byte = decltype('0');
struct Arena { byte *beg = {}; byte *end = {}; };
}   // global, as operator new must be; a template, not a type for -Wodr
template<typename T> void *operator new(swashm_internal::uz, T *p) noexcept
{
    return p;
}
namespace swashm_internal {
#endif
using i8   = signed char;           // in the namespace, so no guard:
using u16  = unsigned short;        // a HOSTBASE host's own are shadowed
using i16  = short;
using f32  = float;
using f64  = double;
using uptr = decltype((uz)0);

// affirm traps in test builds and in SWASHM_CHECKED builds (CMake's
// Debug). The design calls the latter SWASHM_TRAP, which is also the
// public status constant: defining it as a macro breaks swashm.h.
#ifndef affirm
#  define SWASHM_AFFIRM 1
#  if defined(SWASHM_TEST) || defined(SWASHM_CHECKED)
#    define affirm(c)  while (!(c)) __builtin_trap()
#  else
#    define affirm(c)  while (!(c)) __builtin_unreachable()
#  endif
#endif
#define harden(c)    while (!(c)) __builtin_trap()
#define countof(a)   (iz)(sizeof(a) / sizeof(*(a)))


// Allocation

// Test hooks (swashm_test.h). In SWASHM_TEST builds, and only there,
// the library keeps static state: the hooks, the latest load's work, the
// steps counted (below), and the OOM injection countdown (§9.5), where a
// positive count makes the allocation that brings it to zero fail, once.
#ifdef SWASHM_TEST
static swashm_Test      testhooks;
static swashm_TestWork  testwork;   // set by loadmodule at every load
static swashm_TestSteps teststeps;
static i64              stepmark;   // STEPLEAVE's: teststeps.steps then
static i32              failcountdown;

static b32 failpoint()
{
    return failcountdown>0 && !--failcountdown;
}

}   // namespace swashm_internal
void swashm_testset(swashm_Test *t)
{
    using namespace swashm_internal;
    testhooks = t ? *t : swashm_Test{};
    failcountdown = testhooks.failafter;
}

swashm_TestWork swashm_testwork()
{
    using namespace swashm_internal;
    return testwork;
}

swashm_TestSteps swashm_teststeps()
{
    using namespace swashm_internal;
    swashm_TestSteps r = teststeps;
    r.host   += r.steps - stepmark;     // since STEPLEAVE
    r.steps   = stepmark;
    teststeps = {};
    stepmark  = 0;
    return r;
}
namespace swashm_internal {
#else
static b32 failpoint()
{
    return 0;
}
#endif

// Steps (§9.5, swashm_test.h). What code outside the handlers does for a
// running program has to be paid in fuel, and a charge that is missing
// shows in no result. So SWASHM_TEST builds count that work where it is
// done, for the runner and the fuzzers to hold against the fuel: STEPS(1)
// goes first in every loop that a program can make longer, STEPS(len/32)
// with bytes moved or cleared in one call. It goes there whoever pays,
// and never beside a charge instead: a loop nobody thought of charging
// for is what it is there to find. Binary searches go without, and loops
// over a constant count or over a module's parts, whose bytes count.
//
// STEPENTER and STEPLEAVE are where Wasm starts and stops running: what
// comes between a LEAVE and the next ENTER is the host's. STEPMARK and
// STEPMOVE set apart what comes between them, in another field of
// swashm_TestSteps.
#ifdef SWASHM_TEST
#  define STEPADD(field, n)     (void)(teststeps.field += (i64)(n))
#  define STEPMARK(k)           i64 k = teststeps.steps
#  define STEPMOVE(k, field)                                                \
    do { teststeps.field += teststeps.steps - (k);                          \
         teststeps.steps  = (k); } while (0)
#  define STEPENTER             STEPMOVE(stepmark, host)
#  define STEPLEAVE             (void)(stepmark = teststeps.steps)
#else
#  define STEPADD(field, n)     (void)0
#  define STEPMARK(k)           (void)0
#  define STEPMOVE(k, field)    (void)0
#  define STEPENTER             (void)0
#  define STEPLEAVE             (void)0
#endif
#define STEPS(n)                STEPADD(steps, n)

// Front allocation, zeroed, for objects that live as long as the arena.
// Returns null instead of aborting; the caller reports SWASHM_OOM.
template<typename T>
static T *make(Arena *a, iz count = 1)
{
    iz size  = sizeof(T);
    iz pad   = -(uptr)a->beg & (alignof(T) - 1);
    iz avail = a->end - a->beg;
    if (count<0 || pad>avail || count>(avail - pad)/size || failpoint()) {
        return 0;                   // pad is checked first: a zero count
    }                               // must not move beg past end
    T *r = (T *)(a->beg + pad);
    affirm(r || !count);            // no arena holds address zero; GCC's
    a->beg += pad + count*size;     // -Warray-bounds needs telling
    STEPS(count*size/32);
    for (iz i = 0; i < count; i++) {
        new (r+i) T();              // becomes memset for trivial types
    }
    return r;
}

// Back allocation, zeroed, for temporary work. Released by restoring
// a->end to a value saved before.
template<typename T>
static T *makeback(Arena *a, iz count = 1)
{
    iz size  = sizeof(T);
    iz avail = a->end - a->beg;
    if (count<0 || count>avail/size || failpoint()) {
        return 0;
    }
    iz off = avail - count*size;                // offsets, never stray pointers
    off -= (uptr)(a->beg + off) & (alignof(T) - 1);
    if (off < 0) {
        return 0;
    }
    a->end = a->beg + off;
    T *r = (T *)a->end;
    affirm(r || !count);                        // as in make
    STEPS(count*size/32);
    for (iz i = 0; i < count; i++) {
        new (r+i) T();
    }
    return r;
}

// Uninitialized front allocation, for linear memory and IR. The
// alignment is a power of two. Returns null on failure.
[[maybe_unused]] static byte *makebytes(Arena *a, iz len, iz align)
{
    iz pad   = -(uptr)a->beg & (uptr)(align - 1);
    iz avail = a->end - a->beg;
    if (len<0 || pad>avail || len>avail-pad || failpoint()) {
        return 0;
    }
    byte *r = a->beg + pad;
    a->beg += pad + len;
    return r;
}

// The mem* builtins, skipping zero lengths: a null pointer with length
// zero is undefined behavior in the libc functions they may become.
[[maybe_unused]] static void xcpy(void *dst, void *src, iz len)
{
    STEPS(len/32);
    if (len) __builtin_memcpy(dst, src, (uz)len);
}

[[maybe_unused]] static void xmov(void *dst, void *src, iz len)
{
    STEPS(len/32);
    if (len) __builtin_memmove(dst, src, (uz)len);
}

[[maybe_unused]] static void xset(void *dst, i32 c, iz len)
{
    STEPS(len/32);
    if (len) __builtin_memset(dst, c, (uz)len);
}


// Saturating sizes, for bounds that no region could hold (§3.8)

// a + b, saturating at all ones: several memory64 memories can sum past
// 2^64 bytes (M7), and a saturated plan always fails the sizing check.
[[maybe_unused]] static u64 satadd(u64 a, u64 b)
{
    return b>~a ? ~(u64)0 : a+b;
}

[[maybe_unused]] static u64 satmul(u64 a, u64 b)
{
    return a && b>~(u64)0/a ? ~(u64)0 : a*b;
}

// A u64 size as an iz, saturated at the largest: no region holds that.
[[maybe_unused]] static iz satsize(u64 n)
{
    u64 max = (uz)-1 >> 1;
    return (iz)(n<max ? n : max);
}


// a + b, neither negative, saturating at the most an i64 holds: what a
// step needs may be all of that (swashm_charge).
[[maybe_unused]] static i64 satfuel(i64 a, i64 b)
{
    i64 max = 0x7fffffffffffffff;
    return b>max-a ? max : a+b;
}


// Strings: swashm_Str, never the house Str

// A null-terminated string, such as a static message, as a swashm_Str.
[[maybe_unused]] static swashm_Str cstr(char const *s)
{
    swashm_Str r = {(u8 *)s, 0};
    if (s) {
        for (; s[r.len]; r.len++) {}
    }
    return r;
}

[[maybe_unused]] static b32 streq(swashm_Str a, swashm_Str b)
{
    if (a.len != b.len) {
        return 0;
    }
    for (iz i = 0; i < a.len; i++) {
        if (a.data[i] != b.data[i]) {
            return 0;
        }
    }
    return 1;
}

// Byte-wise order, for sorting and binary search: negative, 0 or positive.
[[maybe_unused]] static i32 strorder(swashm_Str a, swashm_Str b)
{
    iz len = a.len<b.len ? a.len : b.len;
    for (iz i = 0; i < len; i++) {
        i32 d = a.data[i] - b.data[i];
        if (d) {
            return d;
        }
    }
    return a.len<b.len ? -1 : a.len>b.len;
}


// Hashing

// SipHash-1-3 with key (seed, 0) over 64-bit words, for the hash tries
// that keep what modules give them: the registry's and the linker's
// (§4.3). Its state is too wide for a module to steer, so k inputs of
// one hash take about 2^(64(k-1)/k) tries to find. Whole words need no
// padding, so SipHash's last block, the byte length, is left out; each
// stream starts with a count, so no two inputs make one stream.
struct WordHash {
    u64 a, b, c, d;
};

static u64 rotl64(u64 x, i32 n)
{
    return x<<n | x>>(64 - n);
}

static void hashround(WordHash *h)
{
    h->a += h->b;  h->b = rotl64(h->b, 13) ^ h->a;  h->a = rotl64(h->a, 32);
    h->c += h->d;  h->d = rotl64(h->d, 16) ^ h->c;
    h->a += h->d;  h->d = rotl64(h->d, 21) ^ h->a;
    h->c += h->b;  h->b = rotl64(h->b, 17) ^ h->c;  h->c = rotl64(h->c, 32);
}

[[maybe_unused]] static WordHash hashinit(u64 seed)
{
    return {seed ^ 0x736f6d6570736575u, 0x646f72616e646f6du,
            seed ^ 0x6c7967656e657261u, 0x7465646279746573u};
}

[[maybe_unused]] static void hashword(WordHash *h, u64 w)
{
    h->d ^= w;
    hashround(h);
    h->a ^= w;
}

[[maybe_unused]] static u64 hashdone(WordHash *h)
{
    h->c ^= 0xff;
    hashround(h);
    hashround(h);
    hashround(h);
    return h->a ^ h->b ^ h->c ^ h->d;
}

// After hashdone, 64 bits more, for a hash that stands for its input: two
// inputs of one 64-bit hash take about 2^32 tries to find, of one of 128
// bits 2^64.
[[maybe_unused]] static u64 hashmore(WordHash *h)
{
    h->b ^= 0xdd;                   // from SipHash's 128-bit form
    return hashdone(h);
}


// Sorting

// Stable bottom-up merge sort of n elements, where before(x, y) means *x
// goes strictly before *y. The scratch array tmp holds n elements, and
// the result ends up in a. Returns the number of comparisons, which
// callers charge to a work budget (§5.5). Elements are copied as bytes.
template<typename T>
static iz msort(T *a, T *tmp, iz n, b32 (*before)(T *, T *))
{
    iz work = 0;
    T *src  = a;
    T *dst  = tmp;
    for (iz w = 1; w < n; w *= 2) {
        for (iz lo = 0; lo < n; lo += 2*w) {
            iz mid = n-lo > w   ? lo + w   : n;
            iz hi  = n-lo > 2*w ? lo + 2*w : n;
            iz i = lo, j = mid, k = lo;
            while (i<mid && j<hi) {
                work++;
                dst[k++] = before(src+j, src+i) ? src[j++] : src[i++];
            }
            while (i < mid) dst[k++] = src[i++];
            while (j < hi)  dst[k++] = src[j++];
        }
        T *t = src;
        src  = dst;
        dst  = t;
    }
    if (src != a) {
        xcpy(a, src, n*(iz)sizeof(T));
    }
    return work;
}
