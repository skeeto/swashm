// corpusdigest.cpp: digest of smith's modules from fuzz/corpus (§9.5)
//
//   $ corpusdigest [-0] CORPUS [DIGESTS]
//
// For each target that hands its input to smith, reads every file of
// CORPUS/<target>/ and makes the module as the target does, with its
// SmithConfig (fuzz_oom: from the body after its 7 case bytes when the
// mode byte is even and the input is no raw module). Each input's hash
// covers that module's bytes and the input itself less smith's 3.0 lead
// byte, which the harness's own choices skip too (newstream), so it
// stands for what the target does with the input; inputs without a
// module hash their bytes alone. A target's digest is the count and the
// wrapping sum of its inputs' hashes, so directory order is irrelevant.
// Prints one line per target, "TARGET COUNT DIGEST", or with DIGESTS
// compares them with that file's lines and exits 1 on any difference.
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
// with the targets. Owner: M6 fuzz.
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
};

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
};

// The targets on smith's modules and their configurations
static Target targets[] = {
    {"fuzz_api",    IN_SMITH, 0, 0, SMITH_TAILCALL|SMITH_EXTCONST},
    {"fuzz_chaos",  IN_SMITH, 0, 0, SMITH_M6},
    {"fuzz_diff",   IN_SMITH, 1, 0, SMITH_TAILCALL|SMITH_EXTCONST},
    {"fuzz_oom",    IN_OOM,   0, 0, SMITH_TAILCALL|SMITH_EXTCONST},
    {"fuzz_resume", IN_SMITH, 0, 0, SMITH_M6},
    {"fuzz_run",    IN_SMITH, 0, 0, SMITH_M6},
    {"fuzz_stack",  IN_SMITH, 0, 1, SMITH_M6},
};

static u64 hashbytes(u64 h, u8 *p, iz len)
{
    for (iz i = 0; i < len; i++) {
        h ^= p[i];
        h *= 1111111111111111111u;
    }
    return h;
}

// One input's hash: smith's module from data[off..len), and the input
// less the lead byte, data[off], when the configuration has one.
static u64 hashinput(Arena a, Target *t, b32 legacy, u8 *data, iz len)
{
    iz off = -1;
    if (t->kind == IN_SMITH) {
        off = 0;
    } else if (len>=8 && memcmp(data, "\0asm", 4) && !(data[0]&1)) {
        off = 7;
    }

    u64 h = 0x100;
    if (off >= 0) {
        SmithConfig cfg = {};
        cfg.diff     = t->diff;
        cfg.recurse  = t->recurse;
        cfg.features = legacy ? 0 : t->features;
        Smith sm = smith(&a, data+off, len-off, cfg);
        h = hashbytes(h, sm.wasm, sm.len);
        if (cfg.features && len>off) {
            h = hashbytes(h, data, off);
            h = hashbytes(h, data+off+1, len-off-1);
            return h ^ h>>32;
        }
    }
    h = hashbytes(h, data, len);
    return h ^ h>>32;
}

struct Digest {
    i64 count;
    u64 sum;
};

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
        FILE *f = fopen(path, "rb");
        if (!f) {
            fprintf(stderr, "corpusdigest: cannot read %s\n", path);
            exit(2);
        }
        iz len = (iz)fread(buf, 1, MAXFILE+1, f);
        b32 err = ferror(f);
        fclose(f);
        if (err || len > MAXFILE) {
            fprintf(stderr, "corpusdigest: cannot read %s\n", path);
            exit(2);
        }
        Arena fa    = a;            // reset for each input
        u8   *input = alloc<u8>(&fa, len+1);
        memcpy(input, buf, (uz)len);
        r.count++;
        r.sum += hashinput(fa, t, legacy, input, len);
    }
    closedir(dir);
    return r;
}

int main(int argc, char **argv)
{
    b32   legacy = 0;
    char *corpus = 0;
    char *want   = 0;
    for (i32 i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-0")) {
            legacy = 1;
        } else if (!corpus) {
            corpus = argv[i];
        } else if (!want) {
            want = argv[i];
        } else {
            corpus = 0;
            break;
        }
    }
    if (!corpus) {
        fprintf(stderr, "usage: corpusdigest [-0] CORPUS [DIGESTS]\n");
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

    static char got[4096];
    i32 n = 0;
    for (i32 i = 0; i < countof(targets); i++) {
        Digest d = digestdir(a, targets+i, legacy, corpus);
        n += snprintf(got+n, sizeof(got)-(uz)n, "%s %lld %016llx\n",
                      targets[i].name, (long long)d.count,
                      (unsigned long long)d.sum);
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
    return 0;
}
