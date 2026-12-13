// fuzz_validdiff.cpp: swashm_load's verdicts against libwabt's (§9.5)
//
// Input: any bytes, as a binary module; inputs over 1 MiB are ignored.
// Each input loads twice: with swashm_load under the 2.0 feature mask,
// and with wabt's ReadBinaryIr then ValidateModule, its Features cut
// back to 2.0 (wabt 1.0.42 enables exceptions, tail calls, memory64,
// multi-memory, extended-const and relaxed SIMD by default). Oracles,
// each a trap after both verdicts on stderr:
//   - accept/reject agree: swashm OK exactly when wabt reads and
//     validates the module;
//   - the category agrees: swashm MALFORMED exactly when wabt's reader
//     fails, INVALID exactly when its validator does, except where
//     wabt's reader reports a validation error itself (wabtreadinvalid);
//   - swashm LIMIT is no verdict and skips the comparison.
// Skipped, each with its reason:
//   - known wabt deviations from the 2.0 specification (wabtwrong),
//     such as its cap on local counts;
//   - swashm INVALID where wabt's malformation lies later inside a body
//     swashm decoded: §5.1's "first error wins";
//   - with -DVALIDDIFF_KNOWN, known swashm defects (swashmwrong), so a
//     campaign can look past them until they are fixed.
// The next campaign then reports only new disagreements. Seeds: the
// suites' .wasm files; fuzz/regress/fuzz_validdiff holds one input per
// skip. Run with ASAN_OPTIONS=detect_container_overflow=0, since
// libwabt.a is not instrumented. Not built unless SWASHM_FUZZ_WABT
// (fuzz/CMakeLists.txt). Owner: M1 validdiff.
//
// The swashm side keeps house style; the wabt side is C++ as wabt
// demands, kept to wabtverdict.
//
// This is free and unencumbered software released into the public domain.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../swashm.h"

#include <wabt/binary-reader-ir.h>
#include <wabt/binary-reader.h>
#include <wabt/feature.h>
#include <wabt/ir.h>
#include <wabt/validator.h>

using u8  = unsigned char;
using b32 = decltype(0);
using i32 = decltype(0);
using i64 = decltype(0ll);
using iz  = decltype((u8 *)0 - (u8 *)0);
using uz  = decltype(sizeof(0));

#define countof(a)  (iz)(sizeof(a) / sizeof(*(a)))

enum : i64 {
    MAXLEN = 1<<20,
};

enum {
    WABT_OK,
    WABT_READ,                      // the binary reader failed
    WABT_VALID,                     // the validator failed
};

struct Verdict {
    i32  status;                    // WABT_*
    i64  offset;                    // of a read error, else -1
    char message[256];              // the failing phase's first error
};

// The first error the failing phase added, at errors[from]: wabt also
// records the custom section errors it then ignores.
static void copymsg(Verdict *v, wabt::Errors const &errors, uz from)
{
    v->message[0] = 0;
    v->offset     = -1;
    if (errors.size() > from) {
        char const *s   = errors[from].message.c_str();
        iz          len = (iz)strlen(s);
        len = len<countof(v->message)-1 ? len : countof(v->message)-1;
        memcpy(v->message, s, (uz)len);
        v->message[len] = 0;
    }
    // The IR builder's own errors carry no offset; the reader's
    // "callback failed" that follows them does.
    for (uz i = from; v->status==WABT_READ && i<errors.size(); i++) {
        if (errors[i].loc.offset != (uz)-1) {
            v->offset = (i64)errors[i].loc.offset;
            break;
        }
    }
}

static Verdict wabtverdict(u8 const *data, iz len)
{
    wabt::Features features;
    features.disable_exceptions();
    features.disable_tail_call();
    features.disable_memory64();
    features.disable_multi_memory();
    features.disable_extended_const();
    features.disable_relaxed_simd();
    features.disable_threads();
    features.disable_function_references();
    features.disable_gc();
    features.disable_code_metadata();
    features.disable_custom_page_sizes();
    features.disable_compact_imports();
    features.disable_wide_arithmetic();
    features.enable_mutable_globals();
    features.enable_sat_float_to_int();
    features.enable_sign_extension();
    features.enable_simd();
    features.enable_multi_value();
    features.enable_bulk_memory();
    features.enable_reference_types();

    // Custom sections are not validated by the specification: skip the
    // name section and never fail on a custom section.
    wabt::ReadBinaryOptions options(features, 0, false, true, false);
    wabt::Errors errors;
    wabt::Module module;
    Verdict v = {};
    wabt::Result r = wabt::ReadBinaryIr("input", data, (uz)len, options,
                                        &errors, &module);
    if (wabt::Failed(r)) {
        v.status = WABT_READ;
        copymsg(&v, errors, 0);
        return v;
    }
    uz read = errors.size();
    wabt::ValidateOptions voptions(features);
    r = wabt::ValidateModule(&module, &errors, voptions);
    if (wabt::Failed(r)) {
        v.status = WABT_VALID;
        copymsg(&v, errors, read);
    }
    return v;
}

static b32 contains(char const *s, char const *needle)
{
    return !!strstr(s, needle);
}

static b32 startswith(swashm_Str s, char const *z)
{
    iz len = (iz)strlen(z);
    return s.len>=len && !memcmp(s.data, z, (uz)len);
}

static b32 equals(swashm_Str s, char const *z)
{
    iz len = (iz)strlen(z);
    return s.len==len && !memcmp(s.data, z, (uz)len);
}

// Validation errors wabt's reader reports while reading, which swashm,
// following the specification, reports as INVALID: the reject agrees,
// the category is no disagreement.
static b32 wabtreadinvalid(Verdict *w)
{
    // select with a type vector of length other than one: the binary
    // format decodes any vector, validation requires one type
    // (select.wast: assert_invalid "invalid result arity").
    return contains(w->message, "invalid arity in select instruction");
}

// Whether s is well-formed UTF-8 (RFC 3629).
static b32 utf8ok(u8 const *s, iz len)
{
    for (iz i = 0; i < len;) {
        u8 c  = s[i++];
        iz n  = c<0x80 ? 0 : c<0xc2 ? -1 : c<0xe0 ? 1 : c<0xf0 ? 2
              : c<0xf5 ? 3 : -1;
        u8 lo = c==0xe0 ? 0xa0 : c==0xf0 ? 0x90 : 0x80;
        u8 hi = c==0xed ? 0x9f : c==0xf4 ? 0x8f : 0xbf;
        if (n<0 || n>len-i) {
            return 0;
        }
        for (iz k = 0; k < n; k++, lo = 0x80, hi = 0xbf) {
            u8 b = s[i++];
            if (b<lo || b>hi) {
                return 0;
            }
        }
    }
    return 1;
}

struct Leb {
    i64 value;
    iz  len;                        // 0 when malformed
};

// A u32 LEB128 at s[i], strictly: at most 5 bytes, no unused bits set.
static Leb readleb(u8 const *s, iz len, iz i)
{
    Leb r = {};
    for (i32 shift = 0; shift<35 && i<len; shift += 7) {
        u8 b = s[i++];
        r.value |= (i64)(b & 0x7f) << shift;
        r.len++;
        if (!(b & 0x80)) {
            return shift<28 || b<0x10 ? r : Leb{};
        }
    }
    return {};
}

// Where the first framing problem among the section headers lies when
// it is a custom section's (its size, its name's length, or its name's
// UTF-8): that section's offset, else -1. It stops at the first problem
// in any other section's header.
static iz badcustom(u8 const *w, iz len)
{
    if (len<8 || memcmp(w, "\0asm\1\0\0\0", 8)) {
        return -1;
    }
    for (iz i = 8; i < len;) {
        iz  at   = i;
        u8  id   = w[i++];
        Leb size = readleb(w, len, i);
        if (!size.len || size.value>len-i-size.len) {
            return id ? -1 : at;
        }
        i += size.len;
        iz end = i + (iz)size.value;
        if (!id) {
            Leb n = readleb(w, end, i);
            if (!n.len || n.value>end-i-n.len ||
                !utf8ok(w+i+n.len, (iz)n.value)) {
                return at;
            }
        }
        i = end;
    }
    return -1;
}

// Whether off lies within a custom section's contents, past its name.
static b32 incustom(u8 const *w, iz len, i64 off)
{
    for (iz i = 8; i < len;) {
        u8  id   = w[i++];
        Leb size = readleb(w, len, i);
        if (!size.len || size.value>len-i-size.len) {
            return 0;
        }
        i += size.len;
        iz end = i + (iz)size.value;
        if (!id) {
            Leb n = readleb(w, end, i);
            if (n.len && n.value<=end-i-n.len && off>=i+n.len+n.value &&
                off<=end) {
                return 1;
            }
        }
        i = end;
    }
    return 0;
}

// Whether off lies within a function body's contents, past its first
// byte, up to its end, and the body fits its section: where swashm stops
// decoding at an invalid instruction and never sees a later malformation.
static b32 inbody(u8 const *w, iz len, i64 off, i64 slack)
{
    for (iz i = 8; i < len;) {
        u8  id   = w[i++];
        Leb size = readleb(w, len, i);
        if (!size.len) {
            return 0;
        }
        i += size.len;
        iz end = size.value<len-i ? i+(iz)size.value : len;
        if (id == 10) {
            Leb n  = readleb(w, end, i);
            iz  at = i + n.len;
            for (i64 k = 0; n.len && k<n.value && at<end; k++) {
                Leb body = readleb(w, end, at);
                if (!body.len) {
                    return 0;
                }
                at += body.len;
                if (body.value > end-at) {
                    return 0;           // framing, not contents
                }
                if (off>at && off<=at+body.value+slack) {
                    return 1;
                }
                at += (iz)body.value;
            }
            return 0;
        }
        i = end;
    }
    return 0;
}

// The total local count of the code section body holding off (wabt's
// offset, up to 5 bytes of slack), when its locals vector decodes
// within the body; else -1.
static i64 bodylocals(u8 const *w, iz len, i64 off)
{
    for (iz i = 8; i < len;) {
        u8  id   = w[i++];
        Leb size = readleb(w, len, i);
        if (!size.len) {
            return -1;
        }
        i += size.len;
        iz end = size.value<len-i ? i+(iz)size.value : len;
        if (id != 10) {
            i = end;
            continue;
        }
        Leb n  = readleb(w, end, i);
        iz  at = i + n.len;
        for (i64 k = 0; n.len && k<n.value && at<end; k++) {
            Leb body = readleb(w, end, at);
            if (!body.len || body.value>end-at-body.len) {
                return -1;
            }
            at += body.len;
            iz bend = at + (iz)body.value;
            if (off>at && off<=bend+5) {
                Leb groups = readleb(w, bend, at);
                iz  p      = at + groups.len;
                i64 total  = 0;
                for (i64 g = 0; groups.len && g<groups.value; g++) {
                    Leb c = readleb(w, bend, p);
                    if (!c.len || p+c.len>=bend) {
                        return -1;      // no room for the type
                    }
                    p += c.len + 1;
                    total += c.value;
                }
                return groups.len ? total : -1;
            }
            at = bend;
        }
        return -1;
    }
    return -1;
}

// The type codes wabt decodes with their features off: exnref and the
// GC and typed-reference codes, never 2.0's.
static b32 wabtrefcode(u8 c)
{
    return c==0x69 || (c>=0x6a && c<=0x6e) || (c>=0x71 && c<=0x74) ||
           c==0x63 || c==0x64;
}

// An s32 LEB128 at s[i], loosely, as wabt reads a value type: its value
// when it ends within 5 bytes, else 0 (no type code).
static i64 wabttype(u8 const *s, iz len, iz i)
{
    i64 v = 0;
    for (i32 shift = 0; shift<35 && i<len; shift += 7) {
        u8 b = s[i++];
        v |= (i64)(b & 0x7f) << shift;
        if (!(b & 0x80)) {
            shift += 7;
            return shift<64 && (b&0x40) ? v - ((i64)1<<shift) : v;
        }
    }
    return 0;
}

// Known wabt deviations from the 2.0 specification: a reason when this
// disagreement is wabt's, else null. Each was decided against the spec
// text and the reference interpreter (ref/).
static char const *wabtwrong(swashm_Load *s, Verdict *w, u8 const *data,
                             iz len)
{
    // wabt ignores every error in a custom section, its header and name
    // included, when not failing on custom section errors, and failing
    // on them parses the contents of the tool conventions' sections
    // (linking, reloc.*, dylink), which the specification never checks.
    // A custom section's size and name are malformed like any other
    // (custom.wast, utf8-custom-section-id.wast, binary-leb128.wast).
    iz at = badcustom(data, len);
    if (s->status==SWASHM_MALFORMED && w->status!=WABT_READ && at>=0 &&
        s->offset>=at) {
        return "wabt ignores malformed custom section headers";
    }

    // wabt parses the tool conventions' custom sections (reloc.*,
    // linking, dylink, by name prefix) and fails on some of their errors
    // even when told not to fail on custom sections. Their contents are
    // arbitrary bytes to the specification.
    if (s->status!=SWASHM_MALFORMED && w->status==WABT_READ &&
        incustom(data, len, w->offset)) {
        return "wabt fails on a custom section's contents";
    }

    // wabt decodes exnref and the GC and typed-reference type codes
    // with those features off, leaving them to the validator; 2.0's
    // decoder knows funcref and externref alone.
    if (s->status==SWASHM_MALFORMED && w->status!=WABT_READ &&
        s->offset<len && wabtrefcode(data[s->offset]) &&
        (equals(s->message, "malformed reference type") ||
         equals(s->message, "malformed value type") ||
         equals(s->message, "malformed number type"))) {
        return "wabt decodes 3.0 reference type codes";
    }

    // wabt reads a value type as an s32 LEB128, so an overlong encoding
    // such as ff ff 7f is i32 to it; the reference reads s7, one byte,
    // and fails "integer representation too long" on the second.
    if (s->status==SWASHM_MALFORMED && w->status!=WABT_READ &&
        equals(s->message, "integer representation too long") &&
        s->offset>=1 && s->offset<=len && data[s->offset-1]>=0x80) {
        i64 t = wabttype(data, len, s->offset-1);
        if ((t<=-1 && t>=-5) || t==-16 || t==-17) {
            return "wabt reads value types as LEB128";
        }
    }

    // wabt reads a data segment's kind as flags up to 7, taking 3 to 7
    // as variants of 0 to 2; 2.0 has kinds 0 to 2 alone, and the
    // reference's decoder fails "malformed data segment kind".
    if (s->status==SWASHM_MALFORMED && w->status!=WABT_READ &&
        equals(s->message, "malformed data segment kind")) {
        return "wabt accepts data segment kinds 3 to 7";
    }

    // wabt caps a body's local count below 0x10000000 and fails a read
    // on more; the binary format allows any total under 2^32 (the
    // reference fails "too many locals" only at 2^32), leaving the rest
    // to implementation limits. So the module's other errors decide.
    if (s->status!=SWASHM_MALFORMED && w->status==WABT_READ &&
        contains(w->message, "local count")) {
        i64 total = bodylocals(data, len, w->offset);
        if (total>=0 && total<((i64)1<<32)) {
            return "wabt limits local counts";
        }
    }

    // wabt reads a block type as an s32 LEB128, where the binary format
    // reads s33: a type index from 2^31 to 2^32-1 is well-formed (and
    // invalid, an unknown type), but wabt fails the read. Its offset is
    // the field's start, and a nonnegative s33 of five bytes has the
    // same strict form as a u32 (readleb).
    if (s->status!=SWASHM_MALFORMED && w->status==WABT_READ &&
        contains(w->message, "signature type") && w->offset>=0) {
        Leb t = readleb(data, len, w->offset);
        if (t.len && t.value>=((i64)1<<31)) {
            return "wabt reads block types as s32";
        }
    }

    // wabt decodes wide arithmetic (0xfc 19 to 22) with the feature off,
    // leaving it to the validator; in 2.0 it is an illegal opcode.
    if (s->status==SWASHM_MALFORMED && w->status!=WABT_READ &&
        equals(s->message, "illegal opcode") && s->offset+1<len &&
        data[s->offset]==0xfc) {
        Leb op = readleb(data, len, s->offset+1);
        if (op.len && op.value>=19 && op.value<=22) {
            return "wabt decodes wide arithmetic opcodes";
        }
    }
    return 0;
}

#ifdef VALIDDIFF_KNOWN
// Whether a function body's declared size runs past the input's end.
static b32 truncbody(u8 const *w, iz len)
{
    for (iz i = 8; i < len;) {
        u8  id   = w[i++];
        Leb size = readleb(w, len, i);
        if (!size.len) {
            return 0;
        }
        i += size.len;
        iz end = size.value<len-i ? i+(iz)size.value : len;
        if (id == 10) {
            Leb n  = readleb(w, end, i);
            iz  at = i + n.len;
            for (i64 k = 0; n.len && k<n.value && at<end; k++) {
                Leb body = readleb(w, end, at);
                if (!body.len) {
                    return 0;
                }
                at += body.len;
                if (body.value > len-at) {
                    return 1;
                }
                at += (iz)body.value;
            }
            return 0;
        }
        i = end;
    }
    return 0;
}
#endif

// Known swashm defects, skipped only when built with -DVALIDDIFF_KNOWN
// so that a campaign can look past them until they are fixed: a reason,
// else null. Each is reported against its owner; remove it when fixed.
static char const *swashmwrong(swashm_Load *s, Verdict *w, u8 const *data,
                               iz len)
{
#ifdef VALIDDIFF_KNOWN
    // module.cpp codesection: a body declared longer than the input is
    // clipped, and an invalid instruction in it hides the truncation.
    if (s->status==SWASHM_INVALID && w->status==WABT_READ &&
        truncbody(data, len)) {
        return "invalid body hides a truncated body";
    }

    // module.cpp codesection: after an unknown function type the bodies
    // are framed only, so a malformation inside one goes unseen.
    if (s->status==SWASHM_INVALID && w->status==WABT_READ &&
        s->func<0 && startswith(s->message, "unknown type")) {
        return "unknown function type hides malformed bodies";
    }
#else
    (void)s;
    (void)w;
    (void)data;
    (void)len;
#endif
    return 0;
}

static char const *wabtname(i32 status)
{
    switch (status) {
    case WABT_OK:    return "OK";
    case WABT_READ:  return "read error (MALFORMED)";
    case WABT_VALID: return "validation error (INVALID)";
    }
    return "?";
}

static void report(char const *what, swashm_Load *s, Verdict *w)
{
    fprintf(stderr, "fuzz_validdiff: %s\n", what);
    fprintf(stderr, "  swashm: %.*s: %.*s (offset %lld, func %d)\n",
            (int)swashm_statusname(s->status).len,
            (char *)swashm_statusname(s->status).data,
            (int)s->message.len, (char *)s->message.data,
            (long long)s->offset, s->func);
    fprintf(stderr, "  wabt:   %s: %s (offset %lld)\n", wabtname(w->status),
            w->message, (long long)w->offset);
    __builtin_trap();
}

// Blocks kept between inputs, grown to the largest need so far.
struct Block {
    char *data;
    iz    cap;
};

static Block permblock;
static Block scratchblock;

static char *reserve(Block *b, iz need)
{
    if (b->cap < need) {
        free(b->data);
        b->data = (char *)malloc((uz)need);
        if (!b->data) {
            __builtin_trap();
        }
        b->cap = need;
    }
    return b->data;
}

extern "C" int LLVMFuzzerTestOneInput(u8 const *data, uz size)
{
    if (size > (uz)MAXLEN) {
        return 0;
    }
    iz len = (iz)size;

    iz   permcap    = SWASHM_LOAD_PERM_PER_BYTE*len + SWASHM_LOAD_PERM_FIXED;
    iz   scratchcap = SWASHM_LOAD_SCRATCH_PER_BYTE*len + SWASHM_LOAD_SCRATCH_FIXED;
    char *pb = reserve(&permblock, permcap);
    char *sb = reserve(&scratchblock, scratchcap);
    swashm_Arena      perm    = {pb, pb + permcap};
    swashm_Arena      scratch = {sb, sb + scratchcap};
    swashm_LoadConfig conf    = {};
    conf.features = SWASHM_F_V2;
    swashm_Str  wasm = {(u8 *)data, len};
    swashm_Load s    = swashm_load(&perm, scratch, wasm, &conf);
    if (s.status==SWASHM_LIMIT || s.status==SWASHM_OOM) {
        return 0;
    }

    Verdict w = wabtverdict(data, len);
    b32 sok = s.status == SWASHM_OK;
    b32 wok = w.status == WABT_OK;
    if (sok==wok && (sok || (s.status==SWASHM_MALFORMED) ==
                            (w.status==WABT_READ))) {
        return 0;
    }
    if (wabtwrong(&s, &w, data, len) || swashmwrong(&s, &w, data, len)) {
        return 0;
    }
    if (sok != wok) {
        report(sok ? "swashm accepts, wabt rejects"
                   : "swashm rejects, wabt accepts", &s, &w);
    }
    if (s.status==SWASHM_INVALID && w.status==WABT_READ) {
        if (wabtreadinvalid(&w)) {
            return 0;
        }
        // The first error wins (§5.1): swashm stops decoding a body at
        // an invalid instruction where the reference, decoding the
        // whole binary first, would find a later malformation in it. A
        // deliberate deviation the spec suites never see. Module-level
        // invalid errors are deferred while decoding goes on, so there
        // a malformation must always win; and swashm's offset is not
        // its earliest error (the reference's validation order picks
        // the message), so the body test goes by wabt's offset alone.
        // wabt reports the offset after the field it failed to read,
        // and an instruction's immediates may run past the body's end:
        // up to one LEB128 of slack, but none for the body's own size.
        i64 slack = contains(w.message, "function body size") ? 0 : 5;
        // An unknown function type (import or function section) leaves
        // swashm's bodies framed only, never decoded: no skip there.
        b32 decoded = s.func>=0 || !startswith(s.message, "unknown type");
        if (decoded && inbody(data, len, w.offset, slack)) {
            return 0;
        }
    }
    report("both reject, categories differ", &s, &w);
    return 0;
}
