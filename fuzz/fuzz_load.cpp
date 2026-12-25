// fuzz_load.cpp: fuzz swashm_load (§9.5)
//
// Input: any bytes, as a binary module; inputs over 1 MiB are ignored.
// A hash of the input picks the feature mask (everything, 2.0, 2.0
// without SIMD, or MVP), the load flags, DEBUG among them, and, for a
// quarter of inputs, padding (M16): small custom sections, a few named
// "name", inserted after the header and after each section that parses,
// so that the perm bound's custom bytes add up; the padded module is
// then the input. Each input loads three ways:
//   A  separate arenas: perm twice its §5.5 bound (DEBUG's with DEBUG);
//      scratch exactly its bound (SCRATCH_PER_BYTE, or with DEBUG
//      SCRATCH_PER_BYTE_DEBUG, per byte of the largest body plus
//      SCRATCH_FIXED), filled with a pattern, as is a guard zone below it
//   B  one shared arena exactly at the shared bound, empty scratch
//   C  as B, with BORROW, NAMES, CUSTOM, CANONNAN and DEBUG flipped, its
//      arena at the bound of its flags
// Oracles, each a trap after a message on stderr:
//   - no crash or sanitizer report: the input is a block of exactly its
//     size, and must be unchanged afterwards;
//   - a load status: OK, MALFORMED, INVALID or LIMIT, never OOM, since
//     every arena holds its bound; a module exactly when OK; the offset
//     within the input; a failure with a message, and never the
//     verifier's "internal error";
//   - *perm unchanged after a failure, its end after any load, and a
//     success within the perm bound: PERM_PER_BYTE, or with DEBUG
//     PERM_PER_BYTE_DEBUG, per byte, but PERM_PER_CUSTOM_BYTE per byte
//     of custom sections not named "name", their ids and sizes included
//     (M16), plus PERM_FIXED;
//   - the scratch peak within its bound: the deepest byte A overwrote,
//     found by scanning for the pattern, lies in the scratch arena;
//   - swashm_testwork after A: the budget 16 x bytes + 2^20, and the
//     work used within it, but for LIMIT "module too complex";
//   - B and C repeat A's status, function, offset, message and work, so
//     DEBUG changes no verdict, at the budget's limit or below;
//   - after a success, A's and C's functions, one of the two for
//     debugging, have frames of the same size, cost the same to enter and
//     have as many reference locals (swashm_testframes);
//   - after a success, imports, exports and custom sections have valid
//     UTF-8 names, and swashm_exportindex finds each export.
// M0's stub (LIMIT "not implemented") skips the work checks. A
// libFuzzer target, or main_fuzz.cpp's AFL++ loop and replayer
// (fuzz/CMakeLists.txt, and swashm-replay-load in tests/CMakeLists.txt).
// Seeds: the suites' .wasm files. Owner: M1 runner.
//
// This is free and unencumbered software released into the public domain.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../swashm.h"
#include "../swashm_test.h"

using u8  = unsigned char;
using b32 = decltype(0);
using i32 = decltype(0);
using u32 = decltype(0u);
using i64 = decltype(0ll);
using u64 = decltype(0ull);
using iz  = decltype((u8 *)0 - (u8 *)0);
using uz  = decltype(sizeof(0));

#define countof(a)  (iz)(sizeof(a) / sizeof(*(a)))
#define S(s)        swashm_str(s)

enum : i64 {
    MAXLEN = 1<<20,
    GUARD  = 1<<16,                 // pattern below the scratch arena
};

enum : u8 {
    PATTERN = 0xa5,
};

static void say(swashm_Str s)
{
    fwrite(s.data, 1, (uz)s.len, stderr);
}

static void saynum(i64 v)
{
    u8  buf[32];
    u8 *end = buf + countof(buf);
    u8 *p   = end;
    i64 t   = v<0 ? v : -v;
    do {
        *--p = (u8)('0' - t%10);
    } while (t /= 10);
    if (v < 0) {
        *--p = '-';
    }
    say(swashm_Str{p, end-p});
}

static void check(b32 ok, swashm_Str what)
{
    if (!ok) {
        say(S("fuzz_load: "));
        say(what);
        say(S("\n"));
        __builtin_trap();
    }
}

static void checkuse(i64 used, i64 bound, swashm_Str what)
{
    if (used > bound) {
        say(S("fuzz_load: "));
        say(what);
        say(S(": "));
        saynum(used);
        say(S(" bytes, bound "));
        saynum(bound);
        say(S("\n"));
        __builtin_trap();
    }
}

static b32 startswith(swashm_Str s, swashm_Str prefix)
{
    return s.len>=prefix.len &&
           (!prefix.len || !memcmp(s.data, prefix.data, (uz)prefix.len));
}

static b32 samestr(swashm_Str a, swashm_Str b)
{
    return a.len==b.len && (!a.len || !memcmp(a.data, b.data, (uz)a.len));
}

// Whether s is well-formed UTF-8 (RFC 3629).
static b32 utf8ok(swashm_Str s)
{
    for (iz i = 0; i < s.len;) {
        u8 c  = s.data[i++];
        iz n  = c<0x80 ? 0 : c<0xc2 ? -1 : c<0xe0 ? 1 : c<0xf0 ? 2
              : c<0xf5 ? 3 : -1;
        u8 lo = c==0xe0 ? 0xa0 : c==0xf0 ? 0x90 : 0x80;
        u8 hi = c==0xed ? 0x9f : c==0xf4 ? 0x8f : 0xbf;
        if (n<0 || n>s.len-i) {
            return 0;
        }
        for (iz k = 0; k < n; k++, lo = 0x80, hi = 0xbf) {
            u8 b = s.data[i++];
            if (b<lo || b>hi) {
                return 0;
            }
        }
    }
    return 1;
}

struct Leb {
    u32 value;
    iz  len;                        // 0 when malformed
};

static Leb readleb(u8 *s, iz len, iz i)
{
    Leb r = {};
    for (i32 shift = 0; shift<35 && i<len; shift += 7) {
        u8 b = s[i++];
        r.value |= (u32)(b & 0x7f) << shift;
        r.len++;
        if (!(b & 0x80)) {
            return shift<28 || b<0x10 ? r : Leb{};
        }
    }
    return {};
}

// The largest function body, as declared and cut at the end of its
// section, as in tests/spectest.cpp: the scratch bound counts it.
static iz largestbody(u8 *w, iz len)
{
    iz max = 0;
    for (iz i = 8; i < len;) {
        u8  id   = w[i++];
        Leb size = readleb(w, len, i);
        if (!size.len) {
            break;
        }
        i += size.len;
        iz end = (i64)size.value<len-i ? i+(iz)size.value : len;
        if (id == 10) {
            Leb count = readleb(w, len, i);
            iz  at    = i + count.len;
            for (u32 n = 0; count.len && n<count.value && at<end; n++) {
                Leb body = readleb(w, len, at);
                if (!body.len) {
                    break;
                }
                at += body.len;
                iz bodylen = (i64)body.value<end-at ? (iz)body.value : end-at;
                max = bodylen>max ? bodylen : max;
                at += bodylen;
            }
        }
        i = end;
    }
    return max;
}

// The bytes of custom sections not named "name", each with its id and
// size, as the perm bound counts them (M16), up to a section that
// doesn't parse, which no successful load has.
static iz custombytes(u8 *w, iz len)
{
    iz n = 0;
    for (iz i = 8; i < len;) {
        iz  at   = i;
        u8  id   = w[i++];
        Leb size = readleb(w, len, i);
        if (!size.len || (i64)size.value>len-i-size.len) {
            break;
        }
        i += size.len;
        iz end = i + (iz)size.value;
        if (id == 0) {
            Leb name = readleb(w, end, i);
            b32 isname = name.len && name.value==4 &&
                         end-i-name.len>=4 &&
                         !memcmp(w+i+name.len, "name", 4);
            n += isname ? 0 : end-at;
        }
        i = end;
    }
    return n;
}

static u32 padrand(u64 *rng)
{
    *rng = *rng*0x9e3779b97f4a7c15u + 0x632be59bd9b4e019u;
    return (u32)(*rng >> 32);
}

// Append a run of small custom sections to dst at n, within cap: most
// runs short, some long; most sections 3 to 6 bytes, the smallest
// possible 3 (an empty name, no payload), and one in 32 named "name".
static iz putcustoms(u8 *dst, iz n, iz cap, u64 *rng)
{
    u32 r     = padrand(rng);
    u32 count = r%4 ? (r>>2)%8 : (r>>2)%256;
    for (u32 k = 0; k < count; k++) {
        u32 s       = padrand(rng);
        u32 namelen = s%4 ? 0 : (s>>2) % 4;
        u32 paylen  = (s>>4)%4 ? 0 : (s>>6) % 8;
        b32 isname  = (s>>9)%32 == 0;
        namelen = isname ? 4 : namelen;
        u32 size = 1 + namelen + paylen;
        if (n+2+(iz)size > cap) {
            break;
        }
        dst[n++] = 0;
        dst[n++] = (u8)size;
        dst[n++] = (u8)namelen;
        for (u32 i = 0; i < namelen; i++) {
            dst[n++] = isname ? (u8)"name"[i] : (u8)('a' + padrand(rng)%26);
        }
        for (u32 i = 0; i < paylen; i++) {
            dst[n++] = (u8)padrand(rng);
        }
    }
    return n;
}

// The input padded with custom sections (putcustoms) after its header
// and after each section that parses, the rest copied as is, into dst,
// at most cap bytes; its length.
static iz pad(u8 *dst, iz cap, u8 *w, iz len, u64 seed)
{
    u64 rng = seed;
    iz  n   = len<8 ? len : 8;
    memcpy(dst, w, (uz)n);
    for (iz i = n; i <= len;) {
        n = putcustoms(dst, n, cap, &rng);
        if (i == len) {
            break;
        }
        Leb size = readleb(w, len, i+1);
        b32 ok   = size.len && (i64)size.value<=len-i-1-size.len;
        iz  end  = ok ? i+1+size.len+(iz)size.value : len;
        if (end-i > cap-n) {
            break;
        }
        memcpy(dst+n, w+i, (uz)(end-i));
        n += end - i;
        i  = end;
        if (!ok) {
            break;                  // the rest, unparsed
        }
    }
    return n;
}

// Blocks kept between inputs, grown to the largest need so far. The
// scratch block holds PATTERN wherever no load is running.
struct Block {
    char *data;
    iz    cap;
};

static Block permblock;
static Block scratchblock;
static Block sharedblock;
static u8    patternchunk[1<<12];
static u8    padded[MAXLEN];

static char *reserve(Block *b, iz need, b32 fill)
{
    if (b->cap < need) {
        free(b->data);
        b->data = (char *)malloc((uz)need);
        check(!!b->data, S("out of memory"));
        b->cap  = need;
        if (fill) {
            memset(b->data, PATTERN, (uz)need);
        }
    }
    return b->data;
}

// The first byte at or after p that no longer holds PATTERN, or end.
static char *firstdirty(char *p, char *end)
{
    iz chunk = countof(patternchunk);
    while (end-p>=chunk && !memcmp(p, patternchunk, (uz)chunk)) {
        p += chunk;
    }
    for (; p<end && (u8)*p==PATTERN; p++) {}
    return p;
}

static b32 stubbed(swashm_Load ld)
{
    return ld.status==SWASHM_LIMIT &&
           startswith(ld.message, S("not implemented"));
}

static void checkload(swashm_Load ld, iz len, swashm_Arena *perm,
                      swashm_Arena before, i64 permbound)
{
    i32 s = ld.status;
    check(s!=SWASHM_OOM, S("OOM, though every arena holds its bound"));
    check(s==SWASHM_OK || s==SWASHM_MALFORMED || s==SWASHM_INVALID ||
          s==SWASHM_LIMIT, S("not a load status"));
    check(!ld.module == (s != SWASHM_OK), S("a module exactly on OK"));
    check(ld.offset>=0 && ld.offset<=len, S("offset outside the input"));
    check(ld.func >= -1, S("function index below -1"));
    check(ld.message.len>=0 && (ld.message.data || !ld.message.len),
          S("bad message"));
    check(!startswith(ld.message, S("internal error")), S("internal error"));
    check(perm->end == before.end, S("the end of *perm moved"));
    if (s == SWASHM_OK) {
        checkuse(perm->beg - before.beg, permbound, S("perm beyond its bound"));
    } else {
        check(ld.message.len > 0, S("a failure without a message"));
        check(perm->beg == before.beg, S("a failure changed *perm"));
    }
}

static b32 sameload(swashm_Load a, swashm_Load b)
{
    return a.status==b.status && a.func==b.func && a.offset==b.offset &&
           samestr(a.message, b.message);
}

static void checkport(swashm_Port p, b32 isimport)
{
    check(utf8ok(p.name), S("a name is not UTF-8"));
    check(isimport ? utf8ok(p.module) : !p.module.len, S("bad module name"));
    check(p.type.kind>=SWASHM_EXTERN_FUNC && p.type.kind<=SWASHM_EXTERN_TAG,
          S("bad extern kind"));
}

static void checkmodule(swashm_Module *m)
{
    swashm_Size n = swashm_importcount(m);
    check(n >= 0, S("negative import count"));
    for (swashm_Size i = 0; i < n; i++) {
        checkport(swashm_importinfo(m, i), 1);
    }
    n = swashm_exportcount(m);
    check(n >= 0, S("negative export count"));
    for (swashm_Size i = 0; i < n; i++) {
        swashm_Port p = swashm_exportinfo(m, i);
        checkport(p, 0);
        check(swashm_exportindex(m, p.name) == i, S("exportindex disagrees"));
    }
    n = swashm_customcount(m);
    check(n >= 0, S("negative custom section count"));
    for (swashm_Size i = 0; i < n; i++) {
        check(utf8ok(swashm_customat(m, i).name), S("custom name not UTF-8"));
    }
}

extern "C" int LLVMFuzzerTestOneInput(u8 const *data, uz size)
{
    if (size > (uz)MAXLEN) {
        return 0;
    }
    iz  len = (iz)size;
    u64 h   = 0x100;
    for (iz i = 0; i < len; i++) {
        h ^= data[i];
        h *= 1111111111111111111u;
    }
    u8 const *src = data;
    if ((h>>54 & 3) == 0) {         // M16: padded with custom sections
        len = pad(padded, MAXLEN, (u8 *)data, len, h);
        src = padded;
    }
    u8 *input = (u8 *)malloc(len ? (uz)len : 1);   // exactly its size
    check(!!input, S("out of memory"));
    if (len) memcpy(input, src, (uz)len);
    swashm_Str wasm = {input, len};

    static u32 masks[] = {
        0, SWASHM_F_V2, SWASHM_F_MVP|SWASHM_F_POSTMVP, SWASHM_F_MVP,
    };
    swashm_LoadConfig conf = {};
    conf.features = masks[h>>62];
    conf.flags    = (u32)(h>>57 & 31);
    u32 flip      = SWASHM_LOAD_BORROW | SWASHM_LOAD_NAMES |
                    SWASHM_LOAD_CUSTOM | SWASHM_LOAD_CANONNAN |
                    SWASHM_LOAD_DEBUG;

    iz perbyte      = conf.flags&SWASHM_LOAD_DEBUG ?
                      SWASHM_LOAD_PERM_PER_BYTE_DEBUG :
                      SWASHM_LOAD_PERM_PER_BYTE;
    iz perbytec     = (conf.flags^flip)&SWASHM_LOAD_DEBUG ?
                      SWASHM_LOAD_PERM_PER_BYTE_DEBUG :
                      SWASHM_LOAD_PERM_PER_BYTE;
    iz custom       = custombytes(input, len);
    iz permbound    = perbyte*(len - custom) +
                      SWASHM_LOAD_PERM_PER_CUSTOM_BYTE*custom +
                      SWASHM_LOAD_PERM_FIXED;
    iz permboundc   = perbytec*(len - custom) +
                      SWASHM_LOAD_PERM_PER_CUSTOM_BYTE*custom +
                      SWASHM_LOAD_PERM_FIXED;
    iz scratchper   = conf.flags&SWASHM_LOAD_DEBUG ?
                      SWASHM_LOAD_SCRATCH_PER_BYTE_DEBUG :
                      SWASHM_LOAD_SCRATCH_PER_BYTE;
    iz scratchperc  = (conf.flags^flip)&SWASHM_LOAD_DEBUG ?
                      SWASHM_LOAD_SCRATCH_PER_BYTE_DEBUG :
                      SWASHM_LOAD_SCRATCH_PER_BYTE;
    iz permarena    = 2*(perbyte*len + SWASHM_LOAD_PERM_FIXED);
    iz scratchbound = scratchper*largestbody(input, len) +
                      SWASHM_LOAD_SCRATCH_FIXED;
    iz sharedfixed  = SWASHM_LOAD_SCRATCH_FIXED + SWASHM_LOAD_PERM_FIXED;
    iz sharedbound  = (perbyte+scratchper)*len + sharedfixed;
    iz sharedboundc = (perbytec+scratchperc)*len + sharedfixed;
    if (!patternchunk[0]) {
        memset(patternchunk, PATTERN, sizeof(patternchunk));
    }

    // A: separate arenas, scratch at the top of the patterned block
    char        *pb      = reserve(&permblock, permarena, 0);
    swashm_Arena perm    = {pb, pb + permarena};
    swashm_Arena before  = perm;
    reserve(&scratchblock, scratchbound + GUARD, 1);
    char        *top     = scratchblock.data + scratchblock.cap;
    swashm_Arena scratch = {top - scratchbound, top};
    swashm_Load  a       = swashm_load(&perm, scratch, wasm, &conf);
    swashm_TestWork work = swashm_testwork();
    char *dirty = firstdirty(scratch.beg - GUARD, top);
    checkuse(top-dirty, scratchbound, S("scratch beyond its bound"));
    memset(dirty, PATTERN, (uz)(top - dirty));
    checkload(a, len, &perm, before, permbound);
    if (!stubbed(a)) {
        check(work.budget == 16*(i64)len + (1<<20),
              S("work budget not 16 x bytes + 2^20"));
        check(work.used>=0 && (work.used<=work.budget ||
              (a.status==SWASHM_LIMIT &&
               startswith(a.message, S("module too complex")))),
              S("work beyond the budget"));
    }
    if (a.module) {
        checkmodule(a.module);
    }

    // B: one shared arena at its bound
    iz           cap    = sharedbound>sharedboundc ? sharedbound
                                                   : sharedboundc;
    char        *sb     = reserve(&sharedblock, cap, 0);
    swashm_Arena shared = {sb, sb + sharedbound};
    before = shared;
    swashm_Load     b     = swashm_load(&shared, swashm_Arena{}, wasm, &conf);
    swashm_TestWork workb = swashm_testwork();
    checkload(b, len, &shared, before, permbound);
    check(sameload(a, b), S("a shared arena changed the outcome"));
    check(work.used==workb.used && work.budget==workb.budget,
          S("a shared arena changed the work"));

    // C: the flags that must not change the outcome, flipped
    conf.flags ^= flip;
    shared = {sb, sb + sharedboundc};
    before = shared;
    swashm_Load     c     = swashm_load(&shared, swashm_Arena{}, wasm, &conf);
    swashm_TestWork workc = swashm_testwork();
    checkload(c, len, &shared, before, permboundc);
    check(sameload(a, c), S("the load flags changed the outcome"));
    check(work.used == workc.used, S("the load flags changed the work"));
    if (c.module) {
        checkmodule(c.module);
        check(swashm_testframes(a.module) == swashm_testframes(c.module),
              S("the load flags changed a frame or its cost"));
    }

    check(!len || !memcmp(input, src, (uz)len), S("the input changed"));
    free(input);
    return 0;
}
