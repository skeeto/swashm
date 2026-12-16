// fuzz_verify.cpp: fuzz the IR verifier against an independent checker
// (§9.5)
//
// Includes the unity build (SWASHM_TEST), like tests/unit.cpp, to reach
// Codes, then fuzz/slowverify.cpp, the oracle. Each input gives a module
// and IR for one of its functions:
//   - an input starting with "\0asm" is the module itself, loaded as is;
//     its functions' linked IR is unlinked back to op numbers through
//     run()'s labels, and a hash of the input seeds the mutations;
//   - any other input drives a generator of mostly well-formed IR for a
//     function of a built-in module (below), and then the mutations;
//     after a "\0M7\0" prefix, of the M7 built-in module, with an i64
//     memory, a second and a third memory and a table64; after a
//     "\0EH\0" prefix, of the M10 built-in module, with tags.
// The generator knows the tail calls' rules (§11.1): TCALLX, TCALLI,
// TCALLI64 and TCALLR are usually followed by RETN base, R, and a tail
// callee's results usually take the function's R slots, so variants of
// both pass and their mutants test the rules. Every variant is checked
// in its function's place in m->codes, where it runs.
// Rounds of random mutations follow: bits, fields set to boundary
// values, ops, displacements, Code fields, lengths, offset map bytes.
// Oracles, each an abort after a message and a disassembly on stderr:
//   - verify and slowverify agree on every variant;
//   - verify gives the same verdict with just vfneed(len) bytes of
//     scratch, and with none for at most VF_SMALL cells, but
//     rejects a longer function with none (xfinish reports OOM first);
//   - verify changes nothing it reads.
// Accepted variants, linked into the module in place of the function's
// IR (every Code's IR copied, in order, so codeat still works), then run:
// instantiated in a fresh store and every exported function called with
// zero arguments, little fuel, and the chaos hook scribbling on slots.
// Any outcome but a crash or a sanitizer report passes. Inputs over 64 KiB
// are ignored. Owner: M2 verify; M6 tail adds the tail calls, M7 memx
// MEMX and LANEMEMX (cell 2 any offset, often near 2^32 or 2^64, cell 3
// a memory), TCALLI64 and the M7 built-in module, M9 refx TCALLR. CALLR,
// TCALLR, BRNULL, BRNONNULL and REFASNN come up as any op does; run, they
// meet the chaos hook's slot values, which their handlers must check
// (§4.7: a word called from a slot). M10 exnfront: the exception tables
// (catches, clauses, ref maps and nodes, reflocals) are copied for each
// variant, generated now and then for a generated function (nested
// catch entries with clauses of every kind, a node and the maps it
// needs), and mutated; with the M10 built-in module's tags, generated
// THROWs and tagged clauses pass too (M10 fix round v1).
//
// This is free and unencumbered software released into the public domain.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef SWASHM_TEST
#  define SWASHM_TEST
#endif
#include "../src/swashm.cpp"
using namespace swashm_internal;

#define countof(a)  (iz)(sizeof(a) / sizeof(*(a)))

#include "slowverify.cpp"

enum : i32 {
    MAXINPUT  = 1<<16,
    MAXCELLS  = 1<<16,              // per generated or mutated function
    MAXMAP    = 1<<17,
    MAXTAB    = 1<<16,              // entries per exception table
    ROUNDS    = 24,                 // mutation rounds per input
    MAXRUNS   = 2,                  // accepted variants run per input
};

// The built-in module (fuzz_verify's own WAT, wat2wasm 1.0.42, 2.0
// flags): types (), (i32)->i32, (i32 i64 f32 f64)->i64,
// (v128 i32)->(i32 i32 i32); six functions, all exported, with 0, 6, 2,
// 1, 0 and 0 locals; a funcref and an externref table; one memory; six
// globals; three element segments; two data segments and a data count.
static u8 builtin[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x19, 0x04, 0x60,
    0x00, 0x00, 0x60, 0x01, 0x7f, 0x01, 0x7f, 0x60, 0x04, 0x7f, 0x7e, 0x7d,
    0x7c, 0x01, 0x7e, 0x60, 0x02, 0x7b, 0x7f, 0x03, 0x7f, 0x7f, 0x7f, 0x03,
    0x07, 0x06, 0x00, 0x01, 0x02, 0x03, 0x01, 0x00, 0x04, 0x07, 0x02, 0x70,
    0x00, 0x04, 0x6f, 0x00, 0x02, 0x05, 0x04, 0x01, 0x01, 0x01, 0x02, 0x06,
    0x36, 0x06, 0x7f, 0x01, 0x41, 0x00, 0x0b, 0x7e, 0x01, 0x42, 0x00, 0x0b,
    0x7c, 0x01, 0x44, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0b,
    0x7f, 0x00, 0x41, 0x07, 0x0b, 0x70, 0x01, 0xd0, 0x70, 0x0b, 0x7b, 0x01,
    0xfd, 0x0c, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0b, 0x07, 0x1f, 0x06, 0x02, 0x66,
    0x30, 0x00, 0x00, 0x02, 0x66, 0x31, 0x00, 0x01, 0x02, 0x66, 0x32, 0x00,
    0x02, 0x02, 0x66, 0x33, 0x00, 0x03, 0x02, 0x66, 0x34, 0x00, 0x04, 0x02,
    0x66, 0x35, 0x00, 0x05, 0x09, 0x13, 0x03, 0x00, 0x41, 0x00, 0x0b, 0x04,
    0x00, 0x01, 0x02, 0x03, 0x01, 0x00, 0x02, 0x04, 0x00, 0x03, 0x00, 0x01,
    0x04, 0x0c, 0x01, 0x02, 0x0a, 0x3c, 0x06, 0x02, 0x00, 0x0b, 0x10, 0x06,
    0x01, 0x7f, 0x01, 0x7e, 0x01, 0x7d, 0x01, 0x7c, 0x01, 0x7b, 0x01, 0x7f,
    0x20, 0x00, 0x0b, 0x06, 0x01, 0x02, 0x7f, 0x42, 0x00, 0x0b, 0x0a, 0x01,
    0x01, 0x7e, 0x41, 0x00, 0x41, 0x00, 0x41, 0x00, 0x0b, 0x04, 0x00, 0x20,
    0x00, 0x0b, 0x0f, 0x00, 0x41, 0x00, 0x41, 0x00, 0x41, 0x00, 0xfc, 0x08,
    0x01, 0x00, 0xfc, 0x09, 0x00, 0x0b, 0x0b, 0x14, 0x02, 0x00, 0x41, 0x08,
    0x0b, 0x05, 0x68, 0x65, 0x6c, 0x6c, 0x6f, 0x01, 0x07, 0x70, 0x61, 0x73,
    0x73, 0x69, 0x76, 0x65,
};

// The M7 built-in module (wat2wasm 1.0.42, its defaults): the built-in
// module's types, functions and exports, plus three memories, an i32
// (1, 2), an i64 (1, 2) and an i32 (0, 1); a third table, a funcref table
// with i64 addresses; an active element segment on that table64, and
// active data segments on memories 1 and 2. Its functions load, store,
// copy and init on memory 1, read a lane from it, and call through and
// read the table64, so that the loader's IR for them has M forms. For
// an input with its prefix (fvm7), fvindex gives memory indexes 1 and 2
// and table64 index 2 in range, so accepted MEMX, LANEMEMX, CALLI64,
// TCALLI64 and TABLE*64 variants run against an i64 memory, other
// memories than 0 (memxop's inst->mems[k], k != 0) and a table64.
static u8 builtin7[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x19, 0x04, 0x60,
    0x00, 0x00, 0x60, 0x01, 0x7f, 0x01, 0x7f, 0x60, 0x04, 0x7f, 0x7e, 0x7d,
    0x7c, 0x01, 0x7e, 0x60, 0x02, 0x7b, 0x7f, 0x03, 0x7f, 0x7f, 0x7f, 0x03,
    0x07, 0x06, 0x00, 0x01, 0x02, 0x03, 0x01, 0x00, 0x04, 0x0a, 0x03, 0x70,
    0x00, 0x04, 0x6f, 0x00, 0x02, 0x70, 0x04, 0x03, 0x05, 0x0a, 0x03, 0x01,
    0x01, 0x02, 0x05, 0x01, 0x02, 0x01, 0x00, 0x01, 0x06, 0x36, 0x06, 0x7f,
    0x01, 0x41, 0x00, 0x0b, 0x7e, 0x01, 0x42, 0x00, 0x0b, 0x7c, 0x01, 0x44,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0b, 0x7f, 0x00, 0x41,
    0x07, 0x0b, 0x70, 0x01, 0xd0, 0x70, 0x0b, 0x7b, 0x01, 0xfd, 0x0c, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x0b, 0x07, 0x1f, 0x06, 0x02, 0x66, 0x30, 0x00, 0x00,
    0x02, 0x66, 0x31, 0x00, 0x01, 0x02, 0x66, 0x32, 0x00, 0x02, 0x02, 0x66,
    0x33, 0x00, 0x03, 0x02, 0x66, 0x34, 0x00, 0x04, 0x02, 0x66, 0x35, 0x00,
    0x05, 0x09, 0x1c, 0x04, 0x00, 0x41, 0x00, 0x0b, 0x04, 0x00, 0x01, 0x02,
    0x03, 0x01, 0x00, 0x02, 0x04, 0x00, 0x03, 0x00, 0x01, 0x04, 0x02, 0x02,
    0x42, 0x00, 0x0b, 0x00, 0x02, 0x01, 0x04, 0x0c, 0x01, 0x03, 0x0a, 0x5f,
    0x06, 0x02, 0x00, 0x0b, 0x10, 0x06, 0x01, 0x7f, 0x01, 0x7e, 0x01, 0x7d,
    0x01, 0x7c, 0x01, 0x7b, 0x01, 0x7f, 0x20, 0x00, 0x0b, 0x0a, 0x01, 0x02,
    0x7f, 0x42, 0x08, 0x29, 0x43, 0x01, 0x04, 0x0b, 0x15, 0x01, 0x01, 0x7e,
    0x42, 0x00, 0x20, 0x00, 0xfd, 0x56, 0x42, 0x01, 0x00, 0x02, 0xfd, 0x1b,
    0x02, 0x41, 0x00, 0x41, 0x00, 0x0b, 0x09, 0x00, 0x20, 0x00, 0x42, 0x01,
    0x11, 0x01, 0x02, 0x0b, 0x1e, 0x00, 0x42, 0x00, 0x41, 0x00, 0x41, 0x05,
    0xfc, 0x08, 0x01, 0x01, 0x41, 0x00, 0x42, 0x00, 0x41, 0x00, 0xfc, 0x0a,
    0x02, 0x01, 0x42, 0x00, 0x25, 0x02, 0x1a, 0xfc, 0x09, 0x00, 0x0b, 0x0b,
    0x1b, 0x03, 0x02, 0x01, 0x42, 0x08, 0x0b, 0x05, 0x68, 0x65, 0x6c, 0x6c,
    0x6f, 0x01, 0x07, 0x70, 0x61, 0x73, 0x73, 0x69, 0x76, 0x65, 0x02, 0x02,
    0x41, 0x00, 0x0b, 0x00
};

// The M10 built-in module (wasm-tools 1.264.0, stripped): the built-in
// module plus tags 0 [], 1 [i32], 2 [v128 v128 v128] and 3 [exnref i32]
// (types 0, 4, 5, 6), and a seventh function, f6, with nested
// try_tables, every clause kind, throw and throw_ref, so that unlinking
// it gives real tables. For an input with its prefix (fveh), fvgen
// emits THROW of these tags and fvgenexn tagged clauses.
static u8 builtineh[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x34, 0x09, 0x60,
    0x00, 0x00, 0x60, 0x01, 0x7f, 0x01, 0x7f, 0x60, 0x04, 0x7f, 0x7e, 0x7d,
    0x7c, 0x01, 0x7e, 0x60, 0x02, 0x7b, 0x7f, 0x03, 0x7f, 0x7f, 0x7f, 0x60,
    0x01, 0x7f, 0x00, 0x60, 0x03, 0x7b, 0x7b, 0x7b, 0x00, 0x60, 0x02, 0x69,
    0x7f, 0x00, 0x60, 0x00, 0x02, 0x69, 0x7f, 0x60, 0x00, 0x04, 0x7b, 0x7b,
    0x7b, 0x69, 0x03, 0x08, 0x07, 0x00, 0x01, 0x02, 0x03, 0x01, 0x00, 0x00,
    0x04, 0x07, 0x02, 0x70, 0x00, 0x04, 0x6f, 0x00, 0x02, 0x05, 0x04, 0x01,
    0x01, 0x01, 0x02, 0x0d, 0x09, 0x04, 0x00, 0x00, 0x00, 0x04, 0x00, 0x05,
    0x00, 0x06, 0x06, 0x36, 0x06, 0x7f, 0x01, 0x41, 0x00, 0x0b, 0x7e, 0x01,
    0x42, 0x00, 0x0b, 0x7c, 0x01, 0x44, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x0b, 0x7f, 0x00, 0x41, 0x07, 0x0b, 0x70, 0x01, 0xd0, 0x70,
    0x0b, 0x7b, 0x01, 0xfd, 0x0c, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0b, 0x07, 0x24,
    0x07, 0x02, 0x66, 0x30, 0x00, 0x00, 0x02, 0x66, 0x31, 0x00, 0x01, 0x02,
    0x66, 0x32, 0x00, 0x02, 0x02, 0x66, 0x33, 0x00, 0x03, 0x02, 0x66, 0x34,
    0x00, 0x04, 0x02, 0x66, 0x35, 0x00, 0x05, 0x02, 0x66, 0x36, 0x00, 0x06,
    0x09, 0x13, 0x03, 0x00, 0x41, 0x00, 0x0b, 0x04, 0x00, 0x01, 0x02, 0x03,
    0x01, 0x00, 0x02, 0x04, 0x00, 0x03, 0x00, 0x01, 0x04, 0x0c, 0x01, 0x02,
    0x0a, 0x90, 0x01, 0x07, 0x02, 0x00, 0x0b, 0x10, 0x06, 0x01, 0x7f, 0x01,
    0x7e, 0x01, 0x7d, 0x01, 0x7c, 0x01, 0x7b, 0x01, 0x7f, 0x20, 0x00, 0x0b,
    0x06, 0x01, 0x02, 0x7f, 0x42, 0x00, 0x0b, 0x0a, 0x01, 0x01, 0x7e, 0x41,
    0x00, 0x41, 0x00, 0x41, 0x00, 0x0b, 0x04, 0x00, 0x20, 0x00, 0x0b, 0x0f,
    0x00, 0x41, 0x00, 0x41, 0x00, 0x41, 0x00, 0xfc, 0x08, 0x01, 0x00, 0xfc,
    0x09, 0x00, 0x0b, 0x53, 0x01, 0x01, 0x69, 0x02, 0x69, 0x1f, 0x40, 0x01,
    0x03, 0x00, 0x41, 0x01, 0x08, 0x01, 0x0b, 0x00, 0x0b, 0x21, 0x00, 0x02,
    0x7f, 0x02, 0x40, 0x1f, 0x40, 0x02, 0x00, 0x01, 0x01, 0x02, 0x00, 0x20,
    0x00, 0x0a, 0x0b, 0x0b, 0x41, 0x00, 0x0b, 0x1a, 0x02, 0x07, 0x02, 0x08,
    0x1f, 0x40, 0x02, 0x01, 0x02, 0x00, 0x00, 0x03, 0x01, 0x02, 0x40, 0x1f,
    0x40, 0x01, 0x00, 0x00, 0x00, 0x20, 0x00, 0x41, 0x02, 0x08, 0x03, 0x0b,
    0x0b, 0x08, 0x00, 0x0b, 0x00, 0x0b, 0x1a, 0x1a, 0x1a, 0x1a, 0x0f, 0x0b,
    0x1a, 0x1a, 0x0b, 0x0b, 0x14, 0x02, 0x00, 0x41, 0x08, 0x0b, 0x05, 0x68,
    0x65, 0x6c, 0x6c, 0x6f, 0x01, 0x07, 0x70, 0x61, 0x73, 0x73, 0x69, 0x76,
    0x65
};

struct Fv {                         // the process-wide work areas
    byte *perm;     iz nperm;       // the module
    byte *scratch;  iz nscratch;    // loads and checks
    byte *region;   iz nregion;     // stores, for runs
    Cell *base;                     // the function as generated or unlinked
    Cell *ir;                       // a variant
    Cell *keep;                     // the variant's IR before verify
    u8   *basemap, *map;
    Catch   *catches[2];            // the exception tables: the base's,
    Clause  *clauses[2];            //   then the variant's
    RefMap  *maps[2];
    RefNode *nodes[2];
    RefSpan *locals[2];
};

static Fv fv;

static void fvinit()
{
    if (fv.perm) {
        return;
    }
    fv.nperm    = 16<<20;
    fv.nscratch = 16<<20;
    fv.nregion  = 64<<20;
    fv.perm     = (byte *)malloc((uz)fv.nperm);
    fv.scratch  = (byte *)malloc((uz)fv.nscratch);
    fv.region   = (byte *)malloc((uz)fv.nregion);
    fv.base     = (Cell *)malloc(MAXCELLS * sizeof(Cell));
    fv.ir       = (Cell *)malloc(MAXCELLS * sizeof(Cell));
    fv.keep     = (Cell *)malloc(MAXCELLS * sizeof(Cell));
    fv.basemap  = (u8 *)malloc(MAXMAP);
    fv.map      = (u8 *)malloc(MAXMAP);
    for (i32 i = 0; i < 2; i++) {
        fv.catches[i] = (Catch *)malloc(MAXTAB * sizeof(Catch));
        fv.clauses[i] = (Clause *)malloc(MAXTAB * sizeof(Clause));
        fv.maps[i]    = (RefMap *)malloc(MAXTAB * sizeof(RefMap));
        fv.nodes[i]   = (RefNode *)malloc(MAXTAB * sizeof(RefNode));
        fv.locals[i]  = (RefSpan *)malloc(MAXTAB * sizeof(RefSpan));
        if (!fv.catches[i] || !fv.clauses[i] || !fv.maps[i] ||
            !fv.nodes[i] || !fv.locals[i]) {
            abort();
        }
    }
    if (!fv.perm || !fv.scratch || !fv.region || !fv.base || !fv.ir ||
        !fv.keep || !fv.basemap || !fv.map) {
        abort();
    }
}


// Randomness: input bytes first, then a generator seeded by their hash

struct Rd {
    u8 *p, *end;
    u64 rng;
};

static u64 fvhash(u8 *p, iz len)
{
    u64 h = 0xcbf29ce484222325;
    for (iz i = 0; i < len; i++) {
        h = (h ^ p[i]) * 0x100000001b3;
    }
    return h;
}

static u32 rdbyte(Rd *r)
{
    if (r->p < r->end) {
        return *r->p++;
    }
    r->rng = r->rng*0x3243f6a8885a308d + 1;
    return (u32)(r->rng >> 56);
}

static u32 rdu32(Rd *r)
{
    u32 v = 0;
    for (i32 i = 0; i < 4; i++) {
        v = v<<8 | rdbyte(r);
    }
    return v;
}

// A value in [0, n), n > 0.
static i32 rdbelow(Rd *r, i64 n)
{
    return n<=1 ? 0 : (i32)((rdu32(r) & 0x7fffffff) % (u64)n);
}

// A u32 near the edges of [0, n]: 0, 1, n-1, n, n+1, the top, any.
static u32 rdedge(Rd *r, i64 n)
{
    switch (rdbyte(r) % 10) {
    case 0:  return 0;
    case 1:  return 1;
    case 2:  return (u32)(n - 1);
    case 3:  return (u32)n;
    case 4:  return (u32)(n + 1);
    case 5:  return 0x7fffffff;
    case 6:  return 0x80000000;
    case 7:  return 0xffffffff;
    case 8:  return 0xffff;
    }
    return rdu32(r);
}


// Reporting

static void fvsay(char const *s)
{
    fputs(s, stderr);
}

[[noreturn]] static void fvfail(char const *why, swashm_Module *m, Code *c,
                                b32 fast, b32 slow)
{
    fprintf(stderr, "fuzz_verify: %s: verify %d, slowverify %d\n",
            why, fast, slow);
    fprintf(stderr, "  len %d frame %d P %d R %d zfrom %d zcount %d "
            "cost %u type %u func %u noffmap %d\n",
            c->len, c->frameslots, c->pslots, c->rslots, c->zfrom,
            c->zcount, c->cost, c->typeidx, c->funcidx, c->noffmap);
    for (i32 i = 0; i < c->noffmap; i++) {
        fprintf(stderr, "%s%02x", i ? " " : "  map ", c->offmap[i]);
    }
    fvsay("\n");
    Arena a = {fv.scratch, fv.scratch + fv.nscratch};
    swashm_Str s = disasm(&a, m, c, 0);
    fwrite(s.data, 1, (uz)s.len, stderr);
    abort();
}


// Generation

// Slots a function type's params and results take, the larger, or -1.
static i32 fvspan(swashm_Module *m, u32 t)
{
    if (t >= (u32)m->ntypes) {
        return -1;
    }
    DefType *d = m->types + t;
    i32 p = 0, r = 0;
    for (i32 i = 0; i < d->nparams + d->nresults; i++) {
        (i < d->nparams ? p : r) += vtwidth(d->vals[i]);
    }
    return p>r ? p : r;
}

// Slots a function type's results take, or -1.
static i32 fvrslots(swashm_Module *m, u32 t)
{
    if (t>=(u32)m->ntypes || m->types[t].kind!=DT_FUNC) {
        return -1;
    }
    DefType *d = m->types + t;
    i32 n = 0;
    for (i32 i = d->nparams; i < d->nparams + d->nresults; i++) {
        n += vtwidth(d->vals[i]);
    }
    return n;
}

// Slots tag t's params take, or -1 for no such tag (M10).
static i32 fvtagslots(swashm_Module *m, u32 t)
{
    if (t>=(u32)m->ntags || m->tagtypes[t]>=(u32)m->ntypes) {
        return -1;
    }
    DefType *d = m->types + m->tagtypes[t];
    i32 n = 0;
    for (i32 i = 0; i < d->nparams; i++) {
        n += vtwidth(d->vals[i]);
    }
    return n;
}

// A tail call's callee index of kind k (XK_CODE, XK_FUNC or XK_TYPE),
// from a random start, whose type's results take R slots, as verify
// requires; or i when there is none.
static u32 fvtailee(Rd *r, swashm_Module *m, i32 k, i32 R, u32 i)
{
    i64 n = k==XK_TYPE ? m->ntypes : m->nfuncs;
    i64 b = k==XK_CODE ? m->nfuncimports : 0;
    i64 s = rdbelow(r, n - b);
    for (i64 j = 0; j < n-b; j++) {
        i64 x = b + (s + j)%(n - b);
        u32 t = k==XK_TYPE ? (u32)x : m->functypes[x];
        if (fvrslots(m, t) == R) {
            return (u32)(x - b);
        }
    }
    return i;
}

// A valid index of kind k most of the time.
static u32 fvindex(Rd *r, swashm_Module *m, i32 k)
{
    i64 n = 0;
    switch (k) {
    case XK_FUNC:   n = m->nfuncs;                      break;
    case XK_CODE:   n = m->nfuncs - m->nfuncimports;    break;
    case XK_TYPE:   n = m->ntypes;                      break;
    case XK_TABLE:
    case XK_FTABLE: n = m->ntables;                     break;
    case XK_MEM:    n = m->nmems;                       break;
    case XK_GLOBAL: n = m->nglobals;                    break;
    case XK_ELEM:   n = m->nelems;                      break;
    case XK_DATA:   n = m->ndatas;                      break;
    case XK_TAG:    n = m->ntags;                       break;
    }
    return rdbyte(r)%16 ? (u32)rdbelow(r, n) : rdedge(r, n);
}

// A MEMX or LANEMEMX offset: a u32, any u64, one within a page or two
// (accesses in bounds), or one just under 2^32 or 2^64, where address
// plus offset overflows memxea's u32 or u64.
static u64 fvoffset(Rd *r)
{
    switch (rdbyte(r) % 8) {
    case 0:  return (u64)rdu32(r)<<32 | rdu32(r);
    case 1:  return 0xffffffff - (u64)rdbelow(r, 1<<17);
    case 2:  return ~(u64)0 - (u64)rdbelow(r, 1<<17);
    case 3:
    case 4:  return (u64)rdbelow(r, 1<<17);
    }
    return rdu32(r);
}

// The offset map pairs every TRAPS, CHARGES and CALLS op needs, maybe
// with extras. Returns its length.
static i32 fvmap(Rd *r, Cell *ir, i32 len, u8 *map)
{
    i32 n    = 0;
    i32 prev = 0;
    for (i32 i = 0; i < len && n < MAXMAP-40;) {
        i32 l = irlen(ir+i, len-i);
        if (!l) {
            break;
        }
        b32 need  = (irinfo[ir[i].op].flags & (TRAPS|CHARGES|CALLS)) != 0;
        b32 extra = rdbyte(r)%32 == 0;
        if (need || extra) {
            u64 vals[2] = {(u64)(i - prev), rdu32(r) & 0xfffff};
            for (i32 k = 0; k < 2; k++) {
                u64 v = vals[k];
                do {
                    u8 b = v & 0x7f;
                    v >>= 7;
                    map[n++] = (u8)(b | (v ? 0x80 : 0));
                } while (v);
            }
            prev = i;
        }
        i += l;
    }
    return n;
}

// Generate a function of the module in place of code k: its Code in c,
// its IR in ir. Mostly well formed, and accepted when nothing went
// astray.
static void fvgen(Rd *r, swashm_Module *m, i32 k, Code *c, Cell *ir,
                  u8 *map)
{
    Code *orig = m->codes + k;
    *c = Code{};
    c->typeidx = orig->typeidx;
    c->funcidx = orig->funcidx;
    c->pslots  = orig->pslots;
    c->rslots  = orig->rslots;
    c->zfrom   = orig->pslots;
    i32 frame  = c->zfrom + 4 + rdbelow(r, 28);
    frame = frame>c->rslots ? frame : c->rslots;
    c->frameslots = (u16)frame;
    c->zcount     = (u16)rdbelow(r, frame - c->zfrom + 1);
    c->cost       = (u32)rdbelow(r, 6) + 1;

    i32  n       = 0;
    i32  ninsn   = 1 + rdbelow(r, 48);
    i32 *starts  = (i32 *)fv.keep;      // free until the variant exists
    i32  nstarts = 0;
    for (i32 t = 0; t <= ninsn; t++) {
        i32 op = rdbelow(r, IR_COUNT);
        if (m->ntags && rdbyte(r)%8==0) {   // the M10 module: throws
            op = rdbyte(r)%4 ? IR_THROW : IR_THROWREF;
        }
        if (t == ninsn) {
            i32 ends[] = {IR_RETP, IR_RET1, IR_RETN, IR_TRAP, IR_BR,
                          IR_BRTABLE, IR_BRM, IR_BRCOPY};
            op = ends[rdbelow(r, countof(ends))];
        }
        if (irinfo[op].flags & (STUB|LINKED)) {
            continue;
        }
        IrInfo       in  = irinfo[op];
        IrFormatInfo fmt = irformats[in.format];
        i32 k1    = in.format==FMT_BRTAB ? rdbelow(r, 5) : 0;
        i32 cells = fmt.cells + (in.format==FMT_BRTAB ? k1 + 1 : 0);
        if (n + cells > MAXCELLS-8) {
            break;
        }
        Cell *ip = ir + n;
        for (i32 i = 0; i < cells; i++) {
            ip[i].k = 0;
        }
        ip[0].op = (u64)op;
        starts[nstarts++] = n;

        // Extra cells and indexes first: a call's base needs its span
        i32 base = 0;
        i32 x1   = irx1(in.flags);
        i32 x2   = irx2(in.flags);
        switch (in.format) {
        case FMT_DK: case FMT_DAK:
            ip[2].k = (u64)rdu32(r)<<32 | rdu32(r);
            break;
        case FMT_DV: case FMT_SHUF:
            ip[2].k = (u64)rdu32(r)<<32 | rdu32(r);
            ip[3].k = (u64)rdu32(r)<<32 | rdu32(r);
            break;
        case FMT_DX: case FMT_CALLX:
            ip[1].ri.i = (i32)fvindex(r, m, x1);
            break;
        case FMT_CALL: case FMT_CALLI: case FMT_BULK:
            ip[2].w.lo = x1 ? fvindex(r, m, x1) : 0;
            ip[2].w.hi = x2 ? fvindex(r, m, x2) : 0;
            break;
        case FMT_BRCM:
            ip[2].w.lo = (u32)rdbelow(r, 100);
            break;
        case FMT_BRTAB:
            ip[2].w.lo = (u32)k1;
            break;
        case FMT_FUEL:
            ip[1].w.lo = (u32)rdbelow(r, 70000) + 1;
            break;
        case FMT_TRAP:
            ip[1].w.lo = (u32)rdbelow(r, SWASHM_TRAP_INTERNAL) + 1;
            break;
        case FMT_LANEMEM:
            ip[2].w.lo = rdu32(r);
            break;
        case FMT_MEMX: case FMT_LANEMEMX:
            ip[2].k    = fvoffset(r);
            ip[3].w.lo = fvindex(r, m, x1);
            break;
        case FMT_THROW:
            ip[1].ri.i = (i32)fvindex(r, m, x1);
            break;
        }
        b32 tail = op-(u32)IR_TCALL<3 || op==IR_TCALLI64 || op==IR_TCALLR;
        if (tail && rdbyte(r)%4) {                  // a callee R can take
            if (in.format == FMT_CALLX) {
                ip[1].ri.i = (i32)fvtailee(r, m, x1, c->rslots,
                                           (u32)ip[1].ri.i);
            } else {
                ip[2].w.lo = fvtailee(r, m, x1, c->rslots, ip[2].w.lo);
            }
        }
        switch (in.format) {
        case FMT_CALL:
            base = (u32)ip[2].w.lo<(u32)(m->nfuncs - m->nfuncimports) ?
                   fvspan(m, m->functypes[m->nfuncimports + ip[2].w.lo]) : 0;
            break;
        case FMT_CALLX:
            base = (u32)ip[1].ri.i<(u32)m->nfuncs ?
                   fvspan(m, m->functypes[ip[1].ri.i]) : 0;
            break;
        case FMT_CALLI:
            base = fvspan(m, ip[2].w.lo);
            break;
        case FMT_THROW:
            base = fvtagslots(m, (u32)ip[1].ri.i);
            break;
        }

        // Cell 1 by roles, where they apply
        i32 nf = 4;
        switch (in.format) {
        case FMT_N:
        case FMT_BR:
        case FMT_FUEL:
        case FMT_TRAP:
            nf = 0;
            break;
        case FMT_DAI: case FMT_SAI: case FMT_DI: case FMT_DX: case FMT_CALLX:
        case FMT_THROW:
            nf = 2;
            ip[1].ri.i = in.format==FMT_DX || in.format==FMT_CALLX ||
                         in.format==FMT_THROW ? ip[1].ri.i : (i32)rdu32(r);
            break;
        }
        i32 v[4]  = {};
        i32 span  = 0;
        for (i32 j = 0; j < nf; j++) {
            if (fmt.roles[j] == 'n') {
                span = v[j] = rdbelow(r, frame + 1);
            }
        }
        for (i32 j = 0; j < nf; j++) {
            switch (fmt.roles[j]) {
            case 'v': v[j] = rdbelow(r, frame - in.width + 1);      break;
            case 's': v[j] = rdbelow(r, frame);                     break;
            case 'd': v[j] = rdbelow(r, frame - span + 1);          break;
            case 'b': case 't':
                      v[j] = base<0 ? 0 : rdbelow(r, frame - base + 1);
                      break;
            case 'c': case 'i': case 'l': v[j] = (i32)(rdu32(r) & 0xffff);
                      break;
            }
        }
        if (in.format==FMT_BULK && !(in.flags & PRODUCES)) {
            v[0] = 0;
        }
        if (nf == 4) {
            ip[1].r = {(u16)v[0], (u16)v[1], (u16)v[2], (u16)v[3]};
        } else if (nf == 2) {
            ip[1].ri.d = (u16)v[0];
            ip[1].ri.a = (u16)v[1];
        }
        for (i32 j = fmt.branch; j && j<cells; j++) {
            ip[j].br.x = in.format==FMT_BRTAB ?
                         (u16)rdbelow(r, frame - span + 1) : 0;
        }
        n += cells;

        // CALLR and TCALLR usually call a function: a REFFUNC moved in
        // ahead of them puts one in their reference slot (M9)
        if ((op==IR_CALLR || op==IR_TCALLR) && rdbyte(r)%4) {
            i32 rf = irformats[irinfo[IR_REFFUNC].format].cells;
            for (i32 i = cells-1; i >= 0; i--) {
                ip[rf+i] = ip[i];
            }
            ip[0].k = ip[1].k = 0;
            ip[0].op   = (u64)IR_REFFUNC;
            ip[1].ri.d = ip[rf+1].r.a;
            ip[1].ri.i = (i32)fvindex(r, m, XK_FUNC);
            starts[nstarts++] = n - cells + rf;
            ip += rf;
            n  += rf;
        }

        // TCALLX, TCALLI, TCALLI64 and TCALLR are followed by RETN base, R
        // (§11.1), else verify rejects them, and their rules go untested.
        // Usually more instructions follow, past the pair.
        if (tail && op!=IR_TCALL && rdbyte(r)%8) {
            Cell *rt = ir + n;
            rt[0].k  = rt[1].k = 0;
            rt[0].op = (u64)IR_RETN;
            rt[1].r  = {0, ip[1].r.d, (u16)c->rslots, 0};
            starts[nstarts++] = n;
            n += irformats[irinfo[IR_RETN].format].cells;
        }
    }

    // Branches land on starts; backward ones pay
    for (i32 s = 0; s < nstarts; s++) {
        Cell *ip    = ir + starts[s];
        i32   len   = irlen(ip, n - starts[s]);
        i32   first = irformats[irinfo[ip->op].format].branch;
        for (i32 j = first; j && j<len; j++) {
            i32 cell = starts[s] + j;
            i32 t    = starts[rdbelow(r, nstarts)];
            ip[j].br.disp = t - cell;
            ip[j].br.cost = (u16)(rdbelow(r, 3) + (t<=cell));
        }
    }
    c->ir      = ir;
    c->len     = n;
    c->noffmap = fvmap(r, ir, n, map);
    c->offmap  = c->noffmap ? map : 0;
}


// The exception tables (M10)

// Copy src's tables into work area w for dst. Returns 0 if one is too
// big, or negative, when dst keeps none.
static b32 fvtables(Code *dst, Code *src, i32 w)
{
    i32 n[] = {src->ncatches, src->nclauses, src->nrefmaps,
               src->nrefnodes, src->nreflocals};
    for (i32 i = 0; i < 5; i++) {
        if (n[i]<0 || n[i]>MAXTAB) {
            dst->ncatches = dst->nclauses = dst->nrefmaps = 0;
            dst->nrefnodes = dst->nreflocals = 0;
            return 0;
        }
    }
    if (src->ncatches) {
        memcpy(fv.catches[w], src->catches, (uz)n[0]*sizeof(Catch));
    }
    if (src->nclauses) {
        memcpy(fv.clauses[w], src->clauses, (uz)n[1]*sizeof(Clause));
    }
    if (src->nrefmaps) {
        memcpy(fv.maps[w], src->refmaps, (uz)n[2]*sizeof(RefMap));
    }
    if (src->nrefnodes) {
        memcpy(fv.nodes[w], src->refnodes, (uz)n[3]*sizeof(RefNode));
    }
    if (src->nreflocals) {
        memcpy(fv.locals[w], src->reflocals, (uz)n[4]*sizeof(RefSpan));
    }
    dst->catches   = fv.catches[w];
    dst->clauses   = fv.clauses[w];
    dst->refmaps   = fv.maps[w];
    dst->refnodes  = fv.nodes[w];
    dst->reflocals = fv.locals[w];
    return 1;
}

// Sometimes give a generated function tables that pass: nested catch
// entries over instruction starts, each with up to three clauses of any
// kind landing on starts (tagged ones only with the M10 module's tags),
// a traced span as a node and another as a local, and a map at each
// pause point.
static void fvgenexn(Rd *r, swashm_Module *m, Code *c)
{
    if (rdbyte(r)%4 || c->frameslots<1) {
        return;
    }
    i32 *starts  = (i32 *)fv.keep;      // free until the variant exists
    i32  nstarts = 0;
    for (i32 i = 0; i < c->len;) {
        i32 l = irlen(c->ir+i, c->len-i);
        if (!l) {
            break;
        }
        starts[nstarts++] = i;
        i += l;
    }
    starts[nstarts] = c->len;
    if (!nstarts) {
        return;
    }

    // Entries in start order: each opens at or after the last one's
    // start and the ends of those closed since, within its parent, the
    // innermost open one. Ranges are start indexes, [a, b].
    Catch  *ks    = fv.catches[0];
    Clause *qs    = fv.clauses[0];
    i32     nk    = 0;
    i32     nq    = 0;
    i32     want  = 1 + rdbelow(r, 8);
    i32     at    = 0;
    i32     ends[8];
    i32     open[8];
    i32     nopen = 0;
    for (; nk < want; nk++) {
        while (nopen && (nopen==8 || rdbyte(r)%2 ||
                         at>ends[open[nopen-1]])) {
            i32 o = open[--nopen];
            at = at>ends[o] ? at : ends[o];
        }
        i32 hi = nopen ? ends[open[nopen-1]] : nstarts;
        i32 a  = at + rdbelow(r, hi - at + 1);
        i32 b  = a + rdbelow(r, hi - a + 1);
        i32 nc = rdbelow(r, 4);
        Catch *k = ks + nk;
        *k = Catch{starts[a], starts[b], nopen ? open[nopen-1] : -1, nq, nc};
        for (i32 i = 0; i < nc; i++) {
            Clause *q    = qs + nq++;
            u8      kind = (u8)(rdbyte(r) % 4);
            kind = m->ntags || kind>=CL_CATCHALL ? kind : kind + 2;
            *q = Clause{};
            q->kind = kind;
            i32 span = kind==CL_CATCHREF || kind==CL_CATCHALLREF;
            if (kind < CL_CATCHALL) {
                q->tag = fvindex(r, m, XK_TAG);
                i32 p  = fvtagslots(m, q->tag);
                span  += p<0 ? 0 : p;
            }
            i32 t = starts[rdbelow(r, nstarts)];
            q->br.br.disp = t;
            q->br.br.cost = (u16)(rdbelow(r, 2) + (t<=k->start || t<k->end));
            q->br.br.x    = (u16)(span>c->frameslots ? 0 :
                                  rdbelow(r, c->frameslots - span + 1));
        }
        ends[nk]      = b;
        open[nopen++] = nk;
        at            = a;
    }
    c->ncatches = nk;
    c->nclauses = nq;
    u16 ns = (u16)rdbelow(r, c->frameslots);
    u16 nn = (u16)(1 + rdbelow(r, c->frameslots-ns));
    u16 ls = (u16)rdbelow(r, c->frameslots);
    u16 ln = (u16)(1 + rdbelow(r, c->frameslots-ls));
    fv.nodes[0][0]  = RefNode{ns, nn, -1};
    fv.locals[0][0] = RefSpan{ls, ln};
    c->nrefnodes  = 1;
    c->nreflocals = 1;
    c->nrefmaps   = 0;
    b32 wait = 0;
    for (i32 i = 0; i<c->len && c->nrefmaps<MAXTAB;) {
        i32 l = irlen(c->ir+i, c->len-i);
        if (!l) {
            break;
        }
        u32 fl = irinfo[c->ir[i].op].flags;
        if ((fl & (CHARGES|CALLS)) || wait || rdbyte(r)%16==0) {
            fv.maps[0][c->nrefmaps++] = RefMap{i, rdbyte(r)%2 ? 0 : -1};
        }
        wait = (fl & CALLS) && !(fl & TERMINATOR);
        i += l;
    }
    c->catches   = fv.catches[0];
    c->clauses   = fv.clauses[0];
    c->refmaps   = fv.maps[0];
    c->refnodes  = fv.nodes[0];
    c->reflocals = fv.locals[0];
}

static i32 fvnudge(Rd *r, i32 v)
{
    return (i32)((u32)v + (u32)rdbelow(r, 5) - 2);
}

static void fvmutexn(Rd *r, Code *c)
{
    switch (rdbyte(r) % 8) {
    case 0:
        if (c->ncatches) {
            Catch *k = c->catches + rdbelow(r, c->ncatches);
            i32   *f[] = {&k->start, &k->end, &k->parent, &k->clause,
                          &k->nclauses};
            i32   *p = f[rdbelow(r, 5)];
            *p = fvnudge(r, *p);
        }
        break;
    case 1:
        if (c->nclauses) {
            Clause *q = c->clauses + rdbelow(r, c->nclauses);
            switch (rdbyte(r) % 5) {
            case 0: q->kind = (u8)rdbelow(r, 5);                    break;
            case 1: q->tag  = rdedge(r, rdbelow(r, 4));             break;
            case 2: q->br.br.disp = fvnudge(r, q->br.br.disp);      break;
            case 3: q->br.br.cost = (u16)rdbelow(r, 2);             break;
            case 4: q->br.br.x = (u16)rdedge(r, c->frameslots);     break;
            }
        }
        break;
    case 2:
        if (c->nrefnodes) {
            RefNode *n = c->refnodes + rdbelow(r, c->nrefnodes);
            switch (rdbyte(r) % 3) {
            case 0: n->slot = (u16)rdedge(r, c->frameslots);        break;
            case 1: n->n    = (u16)rdedge(r, c->frameslots);        break;
            case 2: n->up   = fvnudge(r, n->up);                    break;
            }
        }
        break;
    case 3:
        if (c->nrefmaps) {
            RefMap *p = c->refmaps + rdbelow(r, c->nrefmaps);
            if (rdbyte(r) % 2) {
                p->cell = fvnudge(r, p->cell);
            } else {
                p->top = fvnudge(r, p->top);
            }
        }
        break;
    case 4:
        if (c->nreflocals) {
            RefSpan *l = c->reflocals + rdbelow(r, c->nreflocals);
            if (rdbyte(r) % 2) {
                l->slot = (u16)rdedge(r, c->frameslots);
            } else {
                l->n    = (u16)rdedge(r, c->frameslots);
            }
        }
        break;
    case 5:
        switch (rdbyte(r) % 5) {
        case 0: c->ncatches   -= c->ncatches   > 0;                 break;
        case 1: c->nclauses   -= c->nclauses   > 0;                 break;
        case 2: c->nrefmaps   -= c->nrefmaps   > 0;                 break;
        case 3: c->nrefnodes  -= c->nrefnodes  > 0;                 break;
        case 4: c->nreflocals -= c->nreflocals > 0;                 break;
        }
        break;
    case 6:
        if (c->nrefmaps > 1) {              // one map goes from the middle
            i32 i = rdbelow(r, c->nrefmaps);
            memmove(c->refmaps+i, c->refmaps+i+1,
                    (uz)(c->nrefmaps-i-1)*sizeof(RefMap));
            c->nrefmaps--;
        }
        break;
    case 7:
        c->nrefnodes = c->nrefnodes ? 0 : c->nrefnodes;
        break;
    }
}


// Mutation

static void fvmutate(Rd *r, Code *c, i32 cap)
{
    Cell *ir = c->ir;
    i32   n  = c->len;
    if (n < 1) {
        return;
    }
    Cell *p = ir + rdbelow(r, n);
    switch (rdbyte(r) % 16) {
    case 0:  p->k ^= (u64)1 << rdbelow(r, 64);                      break;
    case 1:  p->r.d = (u16)rdedge(r, c->frameslots);                break;
    case 2:  p->r.a = (u16)rdedge(r, c->frameslots);                break;
    case 3:  p->r.b = (u16)rdedge(r, c->frameslots);                break;
    case 4:  p->r.c = (u16)rdedge(r, c->frameslots);                break;
    case 5:  p->op  = (u64)rdbelow(r, IR_COUNT + 3);                break;
    case 6:  p->br.disp = (i32)((u32)p->br.disp + (u32)rdbelow(r, 9) - 4);
             break;
    case 7:  p->br.cost  = (u16)rdbelow(r, 2);                      break;
    case 8:  p->w.lo = rdedge(r, rdbelow(r, 8));                    break;
    case 9:  p->w.hi = rdedge(r, rdbelow(r, 8));                    break;
    case 10: p->br.x = (u16)rdedge(r, c->frameslots);               break;
    case 11:
        switch (rdbyte(r) % 9) {
        case 0: c->frameslots = (u16)rdedge(r, c->frameslots);      break;
        case 1: c->zfrom      = (u16)rdedge(r, c->frameslots - 4);  break;
        case 2: c->zcount     = (u16)rdedge(r, c->frameslots);      break;
        case 3: c->cost       = rdedge(r, 0x7fffffff);              break;
        case 4: c->pslots     = (u16)rdedge(r, c->pslots);          break;
        case 5: c->rslots     = (u16)rdedge(r, c->rslots);          break;
        case 6: c->typeidx    = rdedge(r, c->typeidx);              break;
        case 7: c->funcidx    = rdedge(r, c->funcidx);              break;
        case 8: c->cost       = 0;                                  break;
        }
        break;
    case 12:
        c->len = n - 1 - rdbelow(r, n<4 ? n : 4);
        break;
    case 13:
        if (n < cap-4) {
            for (i32 i = 0; i < 4; i++) {
                ir[n+i].k = (u64)rdu32(r)<<32 | rdu32(r);
            }
            ir[n].op = (u64)rdbelow(r, IR_COUNT);
            c->len   = n + 1 + rdbelow(r, 4);
        }
        break;
    case 14:
        if (c->noffmap) {
            i32 i = rdbelow(r, c->noffmap);
            switch (rdbyte(r) % 3) {
            case 0: c->offmap[i] ^= (u8)(1 << rdbelow(r, 8));       break;
            case 1: c->noffmap--;                                   break;
            case 2: c->offmap[i] = (u8)rdbyte(r);                   break;
            }
        }
        break;
    case 15: {
        Cell *q = ir + rdbelow(r, n);
        Cell  t = *p;
        *p = *q;
        *q = t;
    } break;
    }
    if (rdbyte(r)%4 == 0) {
        fvmutexn(r, c);                 // and the exception tables
    }
}


// Running accepted IR

static void fvchaos(void *ctx, unsigned long long *slots, int nslots)
{
    u64 *rng = (u64 *)ctx;
    *rng = *rng*0x3243f6a8885a308d + 1;
    u64 x = *rng >> 16;
    if (nslots<1 || (x & 31)) {
        return;
    }
    u64 vals[] = {0, 1, ~(u64)0, 0x7fffffff, 0x80000000, 0xffffffff,
                  (u64)1<<63, 0x10000, x * 0x9e3779b97f4a7c15};
    slots[(x>>8) % (u64)nslots] = vals[(x>>20) % countof(vals)];
}

// Link variant v of code k into the module, every Code's IR copied in
// order, instantiate it and call each exported function. Restores the
// module's Codes afterwards.
static void fvrun(swashm_Module *m, i32 k, Code *v, u64 seed)
{
    i32   ncodes = m->nfuncs - m->nfuncimports;
    Code *saved  = (Code *)fv.scratch;      // the Codes as loaded
    if ((iz)ncodes*(iz)sizeof(Code) > fv.nscratch/4) {
        return;
    }
    memcpy(saved, m->codes, (uz)ncodes*sizeof(Code));

    Arena a   = {fv.region, fv.region + fv.nregion};
    b32   fit = 1;
    for (i32 i = 0; i < ncodes && fit; i++) {
        Code *src = i==k ? v : saved+i;
        Cell *ir  = make<Cell>(&a, src->len);
        fit = ir || !src->len;
        if (fit) {
            xcpy(ir, src->ir, (iz)src->len*(iz)sizeof(Cell));
            m->codes[i]    = *src;
            m->codes[i].ir = ir;
        }
    }
    if (fit) {
        void *const *labels = 0;
        run(0, &labels);
        linkcode(m, m->codes+k, labels, 0);

        swashm_Arena region = {(char *)a.beg, (char *)a.end};
        swashm_Store *s = swashm_newstore(&region, 0);
        swashm_ExecConfig ec = {};
        ec.stack  = 1<<16;
        ec.frames = 64;
        swashm_Exec *x = s ? swashm_newexec(s, &ec) : 0;
        swashm_Result res = {};
        if (x) {
            res = swashm_instantiate(x, m, 0, 0);
        }
        if (x && res.status==SWASHM_OK) {
            u64         rng   = seed;
            swashm_Test hooks = {};
            hooks.chaos    = fvchaos;
            hooks.chaosctx = &rng;
            swashm_Size nexports = swashm_exportcount(m);
            for (swashm_Size e = 0; e < nexports; e++) {
                swashm_Port port = swashm_exportinfo(m, e);
                if (port.type.kind != SWASHM_EXTERN_FUNC) {
                    continue;
                }
                swashm_Val args[16]    = {};
                swashm_Val results[16] = {};
                swashm_Signature sig = port.type.sig;
                if (sig.nparams>16 || sig.nresults>16) {
                    continue;
                }
                for (i32 j = 0; j < sig.nparams; j++) {
                    args[j].type = sig.params[j];
                }
                swashm_Func *f = swashm_exportat(res.instance, e).as.func;
                swashm_setfuel(x, 1<<14);
                swashm_testset(&hooks);
                swashm_call(x, f, args, sig.nparams, results, sig.nresults);
                swashm_testset(0);
                swashm_abandon(x);
            }
        }
    }
    memcpy(m->codes, saved, (uz)ncodes*sizeof(Code));
}


// The target

// One variant of code k: both checkers, verify again with the least
// scratch and with none, and verify must leave the IR as it found it.
// The variant is checked in code k's place, where fvrun puts it, since a
// Code in m->codes must sit at its own function's place.
static b32 fvcheck(swashm_Module *m, i32 k, Code *v)
{
    Code  keep = m->codes[k];
    Code *c    = m->codes + k;
    *c = *v;
    Arena a = {fv.scratch, fv.scratch + fv.nscratch};
    if (c->len>0 && c->len<=MAXCELLS) {
        memcpy(fv.keep, c->ir, (uz)c->len*sizeof(Cell));
    }
    b32 fast = verify(m, c, a);
    b32 slow = slowverify(m, c, a);
    if (fast != slow) {
        fvfail("verdicts differ", m, c, fast, slow);
    }
    iz    need  = c->len>0 ? vfneed(c->len) : 0;
    Arena least = {fv.scratch, fv.scratch + need};
    if (need<=fv.nscratch && verify(m, c, least)!=fast) {
        fvfail("verdict differs with the least scratch", m, c, fast, slow);
    }
    if (verify(m, c, Arena{}) != (c->len<=VF_SMALL && fast)) {
        fvfail("verdict differs without scratch", m, c, fast, slow);
    }
    if (c->len>0 && c->len<=MAXCELLS &&
        memcmp(fv.keep, c->ir, (uz)c->len*sizeof(Cell))) {
        fvfail("verify changed the IR", m, c, fast, slow);
    }
    *c = keep;
    return fast;
}

// Unlink code k's IR into ir: labels back to op numbers (the first op
// with that label), Code pointers back to indexes. Returns the length,
// or -1 if it isn't IR this can read.
static i32 fvunlink(swashm_Module *m, Code *c, Cell *ir)
{
    void *const *labels = 0;
    run(0, &labels);
    if (c->len<1 || c->len>MAXCELLS) {
        return -1;
    }
    memcpy(ir, c->ir, (uz)c->len*sizeof(Cell));
    for (i32 i = 0; i < c->len;) {
        i32 op = -1;
        for (i32 o = 0; o < IR_COUNT && op<0; o++) {
            op = c->ir[i].h==labels[o] ? o : -1;
        }
        if (op < 0) {
            return -1;
        }
        if (op == IR_I32LOAD8UBRTABLE) {
            op = IR_I32LOAD8U;              // LINKED: the op it came from
        }
        ir[i].k = 0;
        ir[i].op = (u64)op;
        i32 len = irlen(ir+i, c->len-i);
        if (!len) {
            return -1;
        }
        if (op==IR_CALL || op==IR_CALLZ0 || op==IR_CALLZ4 || op==IR_TCALL) {
            Code *callee = (Code *)c->ir[i+2].p;
            ir[i+2].k = 0;
            ir[i+2].w.lo = (u32)(callee - m->codes);
        }
        i += len;
    }
    return c->len;
}

extern "C" int LLVMFuzzerTestOneInput(u8 const *data, uz size)
{
    if (size > MAXINPUT) {
        return 0;
    }
    fvinit();
    b32 wasm = size>=4 && !memcmp(data, "\0asm", 4);
    Rd  r    = {};
    r.rng = fvhash((u8 *)data, (iz)size);
    b32 fvm7 = !wasm && size>=4 && !memcmp(data, "\0M7\0", 4);
    b32 fveh = !wasm && size>=4 && !memcmp(data, "\0EH\0", 4);
    if (!wasm) {
        r.p   = (u8 *)data + (fvm7||fveh ? 4 : 0);
        r.end = (u8 *)data + size;
    }

    swashm_Arena perm    = {(char *)fv.perm, (char *)fv.perm + fv.nperm};
    swashm_Arena scratch = {(char *)fv.scratch,
                            (char *)fv.scratch + fv.nscratch};
    swashm_Str   input   = wasm ? swashm_Str{(u8 *)data, (iz)size} :
                           fvm7 ? swashm_Str{builtin7, countof(builtin7)} :
                           fveh ? swashm_Str{builtineh, countof(builtineh)} :
                                  swashm_Str{builtin, countof(builtin)};
    swashm_Load  ld      = swashm_load(&perm, scratch, input, 0);
    swashm_Module *m     = ld.module;
    if (!m) {
        if (!wasm) {
            fvsay("fuzz_verify: the built-in module didn't load\n");
            abort();
        }
        return 0;
    }
    if (fvm7 && (m->nmems!=3 || m->ntables!=3 || memaddr(m, 0)!=VT_I32 ||
                 memaddr(m, 1)!=VT_I64 || memaddr(m, 2)!=VT_I32 ||
                 tableaddr(m, 2)!=VT_I64)) {
        fvsay("fuzz_verify: the M7 built-in module lost its shape\n");
        abort();
    }
    if (fveh && (m->ntags!=4 || m->nfuncs!=7)) {
        fvsay("fuzz_verify: the M10 built-in module lost its shape\n");
        abort();
    }
    i32 ncodes = m->nfuncs - m->nfuncimports;
    if (ncodes < 1) {
        return 0;
    }

    // The base: generated, or a function of the input unlinked
    i32  k    = rdbelow(&r, ncodes);
    Code base = {};
    if (wasm) {
        base = m->codes[k];
        i32 len = fvunlink(m, m->codes+k, fv.base);
        if (len < 0 || base.noffmap > MAXMAP) {
            return 0;
        }
        base.ir  = fv.base;
        base.len = len;
        if (base.noffmap) {                 // offmap may be null at 0
            memcpy(fv.basemap, base.offmap, (uz)base.noffmap);
        }
        base.offmap = base.noffmap ? fv.basemap : 0;
        fvtables(&base, m->codes+k, 0);
    } else {
        fvgen(&r, m, k, &base, fv.base, fv.basemap);
        fvgenexn(&r, m, &base);
    }
    i32 runs = 0;
    if (fvcheck(m, k, &base) && runs<MAXRUNS) {
        fvrun(m, k, &base, r.rng);
        runs++;
    }

    // Mutants of the base
    for (i32 round = 0; round < ROUNDS; round++) {
        Code v = base;
        memcpy(fv.ir, base.ir, (uz)base.len*sizeof(Cell));
        memcpy(fv.map, base.offmap ? base.offmap : fv.basemap,
               (uz)base.noffmap);
        v.ir     = fv.ir;
        v.offmap = base.noffmap ? fv.map : 0;
        fvtables(&v, &base, 1);
        i32 nmut = 1 + rdbelow(&r, 4);
        for (i32 i = 0; i < nmut; i++) {
            fvmutate(&r, &v, MAXCELLS);
        }
        if (fvcheck(m, k, &v) && runs<MAXRUNS && v.len<=MAXCELLS) {
            fvrun(m, k, &v, r.rng);
            runs++;
        }
    }
    return 0;
}
