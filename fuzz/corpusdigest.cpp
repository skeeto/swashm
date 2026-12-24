// corpusdigest.cpp: digest of smith's modules from fuzz/corpus (§9.5)
//
//   $ corpusdigest [-0] CORPUS [DIGESTS]
//   $ corpusdigest -7 REGRESS
//   $ corpusdigest -8 REGRESS
//   $ corpusdigest -l REGRESS
//
// For each target that hands its input to smith, reads every file of
// CORPUS/<target>/ and makes the module as the target does, with its
// SmithConfig (fuzz_oom: from the body after its 7 case bytes when the
// mode byte is even and the input is no raw module). Each input's hash
// covers that module's bytes and the input itself less smith's 3.0 lead
// (leadbytes), which the harness's own choices skip too (newstream), so
// it stands for what the target does with the input; inputs without a
// module hash their bytes alone. A target's digest is the count and the
// wrapping sum of its inputs' hashes, so directory order is irrelevant.
// Prints one line per target, "TARGET COUNT DIGEST", or with DIGESTS
// compares them with that file's lines and exits 1 on any difference.
// With DIGESTS it also checks that each 3.0 feature a target configures
// (tail calls, the peer, extended constants, multi-memory, memory64,
// relaxed SIMD, typed function references, exceptions, GC) is used by
// the modules of at least MINUSES of its inputs, or at least MINMORE for
// smith's own later ones (SMITH_MORE), and exits 1 if not: a
// campaign starts from these seeds, so a feature without them is left
// to mutations of the lead byte (M7's corpus had none for its two
// features). Using
// typed function references counts declarations too, so for a target
// configured with them each of the five new instructions must also
// appear, in code that may run (smith_refs.cpp's liverefops: with
// config.recurse, the prologues), in at least MINOPS inputs' modules
// (M9's corpora had 48 inputs using them, and none that ran
// br_on_non_null). Using exceptions means declaring or importing a tag
// (Smith.features); for a target configured with them, throw,
// throw_ref and try_table must also appear in code that may run in at
// least MINOPS inputs' modules (smith_exn.cpp's liveexnops); in
// fuzz_stack, whose bodies never run (config.recurse), throw and
// try_table in its prologues (smith_exn.cpp's exnprologue), not
// throw_ref. The counts go to stderr.
//
// A change to smith's input format, such as M6's lead byte (0 is the
// 2.0 generator, byte for byte), must carry the corpus along: prefixed
// as the format asks, every input makes the module and choices it made
// before, so the digest stays the same; an input left behind lands
// elsewhere and changes it (fuzz-corpus-digest, label fuzz-regress).
// -0 makes the modules as before M6 (config.features 0, no lead byte),
// which recorded fuzz/corpus.digest from the M5 corpus. A deliberate
// change to smith's 2.0 output, or to a corpus, re-records the file
// from this program's output. Keep the configurations below in step
// with the targets.
//
// -7 checks fuzz/regress instead: every target here keeps at least one
// "m7-exec-*" input in REGRESS/<target>/, and each makes, with the
// target's configuration, a module that uses multi-memory or memory64
// (Smith.features), so the fuzz-regress replays run M7's handlers
// (fuzz-regress-m7, label fuzz-regress). They were picked for what they
// execute: memories 1+ and i64 memories, their traps, grows that
// succeed and fail, table64 and CALLI64, and in fuzz_resume a refuel
// inside memx. An input that no longer makes an M7 module (a change to
// smith's input format, or a target configured without M7) fails.
//
// -8 does the same for M8: "m8-exec-*" inputs whose modules use relaxed
// SIMD (fuzz-regress-m8), in every target here but fuzz_stack, whose
// functions recurse first, so its inputs seldom execute any. Each is
// named for the relaxed opcodes (256-275) it executes, found with a
// dispatch probe on each opcode's last IR cell; together a target's
// execute all 20 (fuzz_diff: the 14 that alias 2.0's, all config.diff
// allows). The same inputs are in fuzz/corpus, so a campaign starts
// from them too.
//
// -l checks the lead of every input in REGRESS/<target>/: its reserved
// bits are clear, and setting them changes nothing in the module, so
// that a feature claiming the next bit leaves every finding making the
// module it made (fuzz-regress-lead, label fuzz-regress). A new finding
// with any set clears them first: smith reads them as 0. Since M11's GC
// took bit 7, the last, the lead byte has none, nor has the byte that may
// come before it (SMITH_LEADMORE) since SMITH_WRAPS took bit 2. With
// DIGESTS, the corpus's lead bytes must keep bit 7 clear in every
// target configured without M11, so that its seeds make the modules
// they make should the target take GC up; and in fuzz_gc's they have it
// set, in fuzz_eh's bit 6 (M10), since a module without GC, or without
// exceptions, is not what those targets are for.
// Owner: M6 fuzz; -7, M7 smith; relaxed SIMD and -8, M8 relaxed; -l, M8
// fuzz; exceptions (fuzz_eh's configuration, the M10 checks), M10 tests;
// GC (fuzz_gc's), M11 tests.
//
// This is free and unencumbered software released into the public domain.
#define _FILE_OFFSET_BITS 64        // before any include
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
// The peer's generator serves the harness alone (smith.cpp's SWASHM_H part)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include "smith.cpp"
#pragma GCC diagnostic pop

enum {
    MAXFILE = 1<<20,                // larger inputs are an error
    MINUSES = 32,                   // inputs using each 3.0 feature
    MINMORE = 8,                    //   and each of SMITH_MORE's
    MINOPS  = 8,                    // inputs with each M9 instruction
};

static char const *refopnames[] = {
    "call_ref", "return_call_ref", "ref.as_non_null", "br_on_null",
    "br_on_non_null",
};
static_assert(countof(refopnames) == countof(refopcodes));

// The 3.0 features a target's corpus must use, checked with DIGESTS
static struct {
    u32         bit;
    char const *name;
} checked[] = {
    {SMITH_TAILCALL,    "tailcall"},
    {SMITH_PEER,        "peer"},
    {SMITH_EXTCONST,    "extconst"},
    {SMITH_MULTIMEMORY, "multimemory"},
    {SMITH_MEMORY64,    "memory64"},
    {SMITH_RELAXEDSIMD, "relaxedsimd"},
    {SMITH_FUNCREFS,    "funcrefs"},
    {SMITH_EXCEPTIONS,  "exceptions"},
    {SMITH_GC,          "gc"},
    {SMITH_RECFUNCS,    "recfuncs"},
    {SMITH_SHAPES,      "shapes"},
    {SMITH_WRAPS,       "wraps"},
};

static char const *exnopnames[] = {"throw", "throw_ref", "try_table"};

// Kinds of target input
enum {
    IN_SMITH,                       // all of it is smith's
    IN_OOM,                         // fuzz_oom's cases (see the header)
};

struct Target {
    char const *name;
    i32         kind;
    b32         diff;
    b32         recurse;
    u32         features;
    b32         late;               // fuzz_eh, fuzz_gc, fuzz_debug: no -7
                                    //   and -8 inputs, -l once REGRESS has
                                    //   some
    u8          lead;               // bits its corpus's lead bytes have
};

// The targets on smith's modules and their configurations: every 3.0
// feature, all but the peer (fuzz_api, whose store Q could not resolve
// it), all but the peer, M9's and M10's (fuzz_diff has no oracle for
// them); and with M11's GC, every feature (fuzz_chaos and fuzz_debug,
// whose GC modules smith makes without the peer), all but the peer
// (fuzz_gc, which loads every module with SWASHM_F_GC, as the peer's is
// not, and a store takes modules of one kind) or all but the peer and
// M9's (fuzz_oom, whose values know no concrete types; smith's GC
// modules name only abstract GC types in signatures)
enum : u32 {
    ALL3   = SMITH_M6 | SMITH_M7 | SMITH_M8 | SMITH_M9 | SMITH_M10,
    NOPEER = SMITH_TAILCALL | SMITH_EXTCONST | SMITH_M7 | SMITH_M8,
    API3   = NOPEER | SMITH_M9 | SMITH_M10 | SMITH_WRAPS,
    OOM3   = NOPEER | SMITH_M10 | SMITH_M11,
    CHAOS3 = ALL3 | SMITH_M11,
    GC3    = (ALL3 & ~SMITH_PEER) | SMITH_M11 | SMITH_MORE,
    SHAPE3 = ALL3 | SMITH_SHAPES | SMITH_WRAPS,
};

static Target targets[] = {
    {"fuzz_api",    IN_SMITH, 0, 0, API3, 0, 0},
    {"fuzz_chaos",  IN_SMITH, 0, 0, CHAOS3, 0, 0},
    {"fuzz_debug",  IN_SMITH, 0, 0, CHAOS3, 1, 0},
    {"fuzz_diff",   IN_SMITH, 1, 0, NOPEER, 0, 0},
    {"fuzz_eh",     IN_SMITH, 0, 0, SHAPE3, 1, 1<<6},
    {"fuzz_gc",     IN_SMITH, 0, 0, GC3, 1, 1<<7},
    {"fuzz_oom",    IN_OOM,   0, 0, OOM3, 0, 0},
    {"fuzz_resume", IN_SMITH, 0, 0, SHAPE3, 0, 0},
    {"fuzz_run",    IN_SMITH, 0, 0, SHAPE3, 0, 0},
    {"fuzz_stack",  IN_SMITH, 0, 1, ALL3, 0, 0},
};

static u64 hashbytes(u64 h, u8 *p, iz len)
{
    for (iz i = 0; i < len; i++) {
        h ^= p[i];
        h *= 1111111111111111111u;
    }
    return h;
}

// Where smith's bytes start in a target's input, or -1 for none.
static iz smithoffset(Target *t, u8 *data, iz len)
{
    if (t->kind == IN_SMITH) {
        return 0;
    } else if (len>=8 && memcmp(data, "\0asm", 4) && !(data[0]&1)) {
        return 7;
    }
    return -1;
}

struct Hashed {
    u64 hash;
    u32 features;                   // SMITH_*: the 3.0 ones the module uses
    u32 refops;                     // Smith.refops
    u32 exnops;                     // smith_exn.cpp's liveexnops
    b32 badlead;                    // the lead byte has bit 7 without
                                    //   M11, or lacks one of t->lead
};

// One input's hash: smith's module from data[off..len), and the input
// less the lead byte, data[off], when the configuration has one.
static Hashed hashinput(Arena a, Target *t, b32 legacy, u8 *data, iz len)
{
    Hashed r = {};
    iz off = smithoffset(t, data, len);

    u64 h = 0x100;
    if (off >= 0) {
        SmithConfig cfg = {};
        cfg.diff     = t->diff;
        cfg.recurse  = t->recurse;
        cfg.features = legacy ? 0 : t->features;
        Smith sm = smith(&a, data+off, len-off, cfg);
        r.features = sm.features;
        r.refops   = sm.refops;
        r.exnops   = sm.exnops;
        iz n       = leadbytes(data+off, len-off);
        u8 lead    = n ? data[off+n-1] : 0;
        r.badlead  = cfg.features && n &&
                     ((t->lead & ~lead) ||
                      (lead>>7 && !(cfg.features & SMITH_M11)));
        h = hashbytes(h, sm.wasm, sm.len);
        if (cfg.features && n) {
            h = hashbytes(h, data, off);
            h = hashbytes(h, data+off+n, len-off-n);
            r.hash = h ^ h>>32;
            return r;
        }
    }
    h = hashbytes(h, data, len);
    r.hash = h ^ h>>32;
    return r;
}

struct Digest {
    i64 count;
    u64 sum;
    i64 uses[countof(checked)];     // inputs whose module uses each
    i64 ops[countof(refopcodes)];   // inputs whose module has each
    i64 exnops[countof(exnopnames)];
    i64 badlead;                    // inputs with Hashed.badlead
};

// A file's bytes into buf (MAXFILE+1 bytes), exiting on error.
static iz readinput(u8 *buf, char const *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        fprintf(stderr, "corpusdigest: cannot read %s\n", path);
        exit(2);
    }
    iz  len = (iz)fread(buf, 1, MAXFILE+1, f);
    b32 err = ferror(f);
    fclose(f);
    if (err || len > MAXFILE) {
        fprintf(stderr, "corpusdigest: cannot read %s\n", path);
        exit(2);
    }
    return len;
}

static Digest digestdir(Arena a, Target *t, b32 legacy, char const *corpus)
{
    Digest r = {};
    char   path[4096];
    snprintf(path, sizeof(path), "%s/%s", corpus, t->name);
    DIR *dir = opendir(path);
    if (!dir) {
        fprintf(stderr, "corpusdigest: cannot open %s\n", path);
        exit(2);
    }
    u8 *buf = alloc<u8>(&a, MAXFILE+1);
    for (dirent *e; (e = readdir(dir));) {
        if (e->d_name[0] == '.') {
            continue;
        }
        snprintf(path, sizeof(path), "%s/%s/%s", corpus, t->name, e->d_name);
        iz    len   = readinput(buf, path);
        Arena fa    = a;            // reset for each input
        u8   *input = alloc<u8>(&fa, len+1);
        memcpy(input, buf, (uz)len);
        Hashed h = hashinput(fa, t, legacy, input, len);
        r.count++;
        r.sum += h.hash;
        for (i32 i = 0; i < countof(checked); i++) {
            r.uses[i] += h.features&checked[i].bit ? 1 : 0;
        }
        for (i32 i = 0; i < countof(refopcodes); i++) {
            r.ops[i] += h.refops>>i & 1;
        }
        for (i32 i = 0; i < countof(exnopnames); i++) {
            r.exnops[i] += h.exnops>>i & 1;
        }
        r.badlead += h.badlead;
    }
    closedir(dir);
    return r;
}

// -7 and -8 (m): the m7-exec-* or m8-exec-* inputs of each target's
// regress directory, which must exist and make modules using M7's or
// M8's features; -8 skips fuzz_stack (recurse). Returns the exit status.
static i32 checkexec(Arena a, char const *regress, i32 m)
{
    char const *prefix = m==7 ? "m7-exec-" : "m8-exec-";
    u32         bits   = m==7 ? SMITH_M7 : SMITH_M8;
    iz          plen   = (iz)strlen(prefix);
    i32 bad = 0;
    u8 *buf = alloc<u8>(&a, MAXFILE+1);
    for (i32 i = 0; i < countof(targets); i++) {
        Target *t = targets + i;
        if ((m==8 && t->recurse) || t->late) {
            continue;
        }
        char    path[4096];
        snprintf(path, sizeof(path), "%s/%s", regress, t->name);
        DIR *dir = opendir(path);
        if (!dir) {
            fprintf(stderr, "corpusdigest: cannot open %s\n", path);
            return 2;
        }
        i32 count = 0;
        for (dirent *e; (e = readdir(dir));) {
            if (strncmp(e->d_name, prefix, (uz)plen)) {
                continue;
            }
            snprintf(path, sizeof(path), "%s/%s/%s", regress, t->name,
                     e->d_name);
            iz    len   = readinput(buf, path);
            Arena fa    = a;
            u8   *input = alloc<u8>(&fa, len+1);
            memcpy(input, buf, (uz)len);
            iz off = smithoffset(t, input, len);
            u32 uses = 0;
            if (off >= 0) {
                SmithConfig cfg = {};
                cfg.diff     = t->diff;
                cfg.recurse  = t->recurse;
                cfg.features = t->features;
                uses = smith(&fa, input+off, len-off, cfg).features;
            }
            if (!(uses & bits)) {
                fprintf(stderr, "corpusdigest: %s makes no M%d module\n",
                        path, m);
                bad = 1;
            }
            count++;
        }
        closedir(dir);
        printf("%s %d m%d-exec\n", t->name, count, m);
        if (!count) {
            fprintf(stderr, "corpusdigest: no %s* in %s/%s\n", prefix,
                    regress, t->name);
            bad = 1;
        }
    }
    return bad;
}

// -l: every input of each target's regress directory has its lead's
// reserved bits clear, and smith ignores them. Returns the exit status.
static i32 checklead(Arena a, char const *regress)
{
    i32 bad      = 0;
    u8 *buf      = alloc<u8>(&a, MAXFILE+1);
    for (i32 i = 0; i < countof(targets); i++) {
        Target *t = targets + i;
        char    path[4096];
        snprintf(path, sizeof(path), "%s/%s", regress, t->name);
        DIR *dir = opendir(path);
        if (!dir && t->late) {
            continue;
        } else if (!dir) {
            fprintf(stderr, "corpusdigest: cannot open %s\n", path);
            return 2;
        }
        i32 count = 0;
        for (dirent *e; (e = readdir(dir));) {
            if (e->d_name[0] == '.') {
                continue;
            }
            snprintf(path, sizeof(path), "%s/%s/%s", regress, t->name,
                     e->d_name);
            iz    len   = readinput(buf, path);
            Arena fa    = a;
            u8   *input = alloc<u8>(&fa, len+1);
            memcpy(input, buf, (uz)len);
            iz off = smithoffset(t, input, len);
            if (off<0 || len<=off) {
                continue;
            }
            count++;
            u8 reserved = leadsmore(input[off]) ?
                          (u8)(7 & (0xff << SMITH_MOREBITS)) :
                          (u8)(0xff << SMITH_LEADBITS);
            if (input[off] & reserved) {
                fprintf(stderr, "corpusdigest: %s: lead byte %02x has "
                        "reserved bits set (clear them)\n", path,
                        input[off]);
                bad = 1;
                continue;
            }

            SmithConfig cfg = {};
            cfg.diff     = t->diff;
            cfg.recurse  = t->recurse;
            cfg.features = t->features;
            Smith want = smith(&fa, input+off, len-off, cfg);
            input[off] |= reserved;
            Smith got  = smith(&fa, input+off, len-off, cfg);

            b32 same = want.len==got.len && want.twinlen==got.twinlen &&
                       !memcmp(want.wasm, got.wasm, (uz)want.len) &&
                       !memcmp(want.twin, got.twin, (uz)want.twinlen);
            if (!same) {
                fprintf(stderr, "corpusdigest: %s: smith reads the lead "
                        "byte's reserved bits\n", path);
                bad = 1;
            }
        }
        closedir(dir);
        printf("%s %d lead\n", t->name, count);
    }
    return bad;
}

int main(int argc, char **argv)
{
    b32   legacy = 0;
    i32   exec   = 0;               // -7 or -8
    b32   lead   = 0;
    char *corpus = 0;
    char *want   = 0;
    for (i32 i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-0")) {
            legacy = 1;
        } else if (!strcmp(argv[i], "-7")) {
            exec = 7;
        } else if (!strcmp(argv[i], "-8")) {
            exec = 8;
        } else if (!strcmp(argv[i], "-l")) {
            lead = 1;
        } else if (!corpus) {
            corpus = argv[i];
        } else if (!want) {
            want = argv[i];
        } else {
            corpus = 0;
            break;
        }
    }
    if (!corpus || ((exec || lead) && (legacy || want)) || (exec && lead)) {
        fprintf(stderr, "usage: corpusdigest [-0] CORPUS [DIGESTS]\n"
                        "       corpusdigest -7 REGRESS\n"
                        "       corpusdigest -8 REGRESS\n"
                        "       corpusdigest -l REGRESS\n");
        return 2;
    }

    // Static and volatile: still reachable at exit (see smith.cpp's main)
    static u8 *volatile mem;
    iz cap = 128<<20;
    mem = (u8 *)malloc((uz)cap);
    if (!mem) {
        fprintf(stderr, "corpusdigest: out of memory\n");
        return 2;
    }
    Arena a = {mem, mem+cap};
    if (exec) {
        return checkexec(a, corpus, exec);
    } else if (lead) {
        return checklead(a, corpus);
    }

    static char got[4096];
    i32 n       = 0;
    b32 lacking = 0;
    for (i32 i = 0; i < countof(targets); i++) {
        Target *t = targets + i;
        Digest  d = digestdir(a, t, legacy, corpus);
        n += snprintf(got+n, sizeof(got)-(uz)n, "%s %lld %016llx\n",
                      t->name, (long long)d.count,
                      (unsigned long long)d.sum);
        for (i32 k = 0; want && !legacy && k<countof(checked); k++) {
            if (!(t->features & checked[k].bit)) {
                continue;
            }
            i32 min = checked[k].bit&SMITH_MORE ? MINMORE : MINUSES;
            b32 few = d.uses[k] < min;
            fprintf(stderr, "corpusdigest: %s: %lld inputs use %s%s\n",
                    t->name, (long long)d.uses[k], checked[k].name,
                    few ? " (too few)" : "");
            lacking |= few;
        }
        for (i32 k = 0; want && !legacy && k<countof(refopcodes); k++) {
            if (!(t->features & SMITH_FUNCREFS)) {
                break;
            }
            b32 few = d.ops[k] < MINOPS;
            fprintf(stderr, "corpusdigest: %s: %lld inputs have %s in code "
                    "that may run%s\n", t->name, (long long)d.ops[k],
                    refopnames[k], few ? " (too few)" : "");
            lacking |= few;
        }
        for (i32 k = 0; want && !legacy && k<countof(exnopnames); k++) {
            if (!(t->features & SMITH_EXCEPTIONS)) {
                break;
            } else if (t->recurse && k==1) {
                continue;           // exnprologue throws no exnref
            }
            b32 few = d.exnops[k] < MINOPS;
            fprintf(stderr, "corpusdigest: %s: %lld inputs have %s in code "
                    "that may run%s\n", t->name, (long long)d.exnops[k],
                    exnopnames[k], few ? " (too few)" : "");
            lacking |= few;
        }
        if (want && !legacy && d.badlead) {
            fprintf(stderr, "corpusdigest: %s: %lld inputs' lead bytes "
                    "have bit 7 without M11, or lack %02x\n", t->name,
                    (long long)d.badlead, t->lead);
            lacking = 1;
        }
    }
    if (!want) {
        fputs(got, stdout);
        return 0;
    }

    static char ref[4096];
    FILE *f = fopen(want, "rb");
    iz    len = f ? (iz)fread(ref, 1, sizeof(ref)-1, f) : -1;
    if (f) fclose(f);
    if (len < 0) {
        fprintf(stderr, "corpusdigest: cannot read %s\n", want);
        return 2;
    }
    iz k = 0;                       // without CRs, from a CRLF checkout
    for (iz i = 0; i < len; i++) {
        if (ref[i] != '\r') {
            ref[k++] = ref[i];
        }
    }
    ref[k] = 0;
    if (strcmp(ref, got)) {
        fprintf(stderr, "corpusdigest: %s differs; want:\n%s"
                "got (re-record only for a deliberate change):\n%s",
                want, ref, got);
        return 1;
    }
    if (lacking) {
        fprintf(stderr, "corpusdigest: a 3.0 feature has fewer than %d "
                "inputs in its target's corpus, one of smith's own or an "
                "M9 or M10 instruction fewer than %d, or a lead byte is "
                "not as its target's are\n",
                (i32)MINUSES, (i32)MINOPS);
        return 1;
    }
    return 0;
}
