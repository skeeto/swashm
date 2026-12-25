// swashm_test.h: test hooks for the runner and the fuzzers
//
// The runner, fuzzers and benchmarks reach the library through swashm.h
// alone (design §12.3). Their oracles need a little more: the plain
// translation (§6.12), OOM injection (§9.5), the chaos hook (§9.5),
// each load's work (§5.5) and the work that fuel should pay for (§9.5),
// and from M10 a forced collection of the exception heap (§11.7) and an
// instance's roots of it in any state, from M11 the GC heap's (§11.8): a
// forced, verified collection and stress mode.
// These functions exist only in a library built with SWASHM_TEST
// (CMake's swashm-testlib), which, unlike a normal build, keeps this
// process-wide state. Owner: the lead.
//
// This is free and unencumbered software released into the public domain.
#ifndef SWASHM_TEST_H
#define SWASHM_TEST_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int    plain;           // nonzero: later loads translate plainly
    int    failafter;       // n > 0: the nth allocation from now fails,
                            //   once, in any arena (OOM injection)
    void (*chaos)(void *ctx, unsigned long long *slots, int nslots);
                            // nonzero: called between instructions with
                            //   the current frame's slots, to scribble on
    void  *chaosctx;
    int    gcstress;        // nonzero (M11): every GC allocation that
                            //   can collect does, and gcverify checks
                            //   the heap before and after. M12: 1, a
                            //   major collection each time (M11's), or
                            //   a minor at some once a store's majors
                            //   have cost it much (gc.cpp);
                            //   2, a minor one each time, majors by
                            //   the trigger; 3, as 2 with every barrier
                            //   overflowing the store buffer, so each
                            //   minor scans the whole old generation.
                            //   In each a mark's stack has 4 entries,
                            //   and none in every other collection
} swashm_Test;

// Replace every hook; a null pointer clears them all. Not thread-safe.
void swashm_testset(swashm_Test *);

typedef struct {
    long long used;         // validation work units charged
    long long budget;       // 16 x module bytes + 2^20
} swashm_TestWork;

// The work of the latest swashm_load, whatever its status.
swashm_TestWork swashm_testwork(void);

struct swashm_Module;       // swashm.h's swashm_Module

// A hash of what a call of each of the module's functions takes before
// its first instruction: its frame's slots, and the fuel that it pays;
// and of its references among the locals, which a collection pays for.
// Every translation of a module, plain, optimized or for debugging, must
// have the same, or the fuel used, and the depth at which the stack runs
// out, would depend on it (§6.12).
unsigned long long swashm_testframes(struct swashm_Module *);

typedef struct {            // work done outside the handlers (§9.5), in
                            //   steps: a round of a loop, or 32 bytes
                            //   moved or cleared at once. Counted where
                            //   it is done, whatever is charged for it
    long long steps;        // for running Wasm code, which has to pay
    long long debt;         // fuel charged for some of that and not yet
                            //   paid, or never, there being too little: a
                            //   collection's, a search's. Negative when
                            //   paid since
    long long refill;       // steps that throws may take for nothing: to
                            //   fill blocks with free cells again, after
                            //   a collection that charged nobody, at an
                            //   outermost call's entry (§3.8) or a
                            //   test's, has emptied them
    long long grow;         // moving a memory, a table or a heap's list
                            //   that grows, and clearing its spare room:
                            //   no fuel pays, but each move takes more of
                            //   the region than it moves
    long long types;        // instantiation: finding its types, which has
                            //   a budget (§4.3), and registering them
    long long init;         //   and the rest of it, up to the start
                            //   function. Nobody pays: what bounds it is
                            //   the module's size, and took
    long long took;         //   the bytes (not steps) that it took of the
                            //   region and the GC heap: a small module's
                            //   initializers can make large objects
    long long host;         // for the host, and free: its own calls, its
                            //   functions' results, the collection of its
                            //   exceptions at an outermost call's entry
                            //   (steps has those where a host function
                            //   returns), a test's own and the heap
                            //   verifier
} swashm_TestSteps;

// The steps counted since the last read, which this one ends.
swashm_TestSteps swashm_teststeps(void);

// What holds for whatever Wasm code runs, in one piece or many, from its
// call's start (§9.5):
//   steps <= SWASHM_STEPFUEL * (fuel used + debt) + refill +
//            SWASHM_STEPBASE
// and debt is above 0 only if no fuel is left, but for what a debug hook
// brings when that is less than a throw needs. The next fuel pays it first,
// until the exec's outermost call ends. Nobody pays what is left then: at
// most a collection and a frame's search for each of the exec's calls that
// was open when the fuel ran out. Only what is up to the host can break
// this (§9.5): calls in a row of a host function with dozens of parameters
// and results; and collections, if it has made calls with many parameters
// that are stopped before their first frame, or are of host functions and
// in progress. The most that a unit buys is 8 of a collection's work, each
// of up to 4 steps: a reference in a frame, with none beside it, takes a
// round of two loops, over the frame's spans and over the references in
// each, to mark and again to rewrite. The base is for what
// comes once in a store. The first exception of each size class takes a
// block, clears it and fills it with free cells, at most 5,950 steps more
// than all these throws pay for; and the first box makes the GC heap's
// cage, 2,048, if no module of the store has a GC type. unit_gc.inc and
// unit_exn.inc derive them.
enum {
    SWASHM_STEPFUEL = 32,
    SWASHM_STEPBASE = 8192
};

struct swashm_Store;        // swashm.h's swashm_Store

typedef struct {            // 3.0 (M10): a store's exception heap
    long long live;         // objects live after the collection
    long long livebytes;    // their size-class bytes
    long long work;         // the collection's work units
    long long collections;  // collections in the store so far, this one
                            //   included
    long long blocks;       // heap blocks taken from the region
} swashm_TestExn;

// Collect the store's exception heap now, from its exact roots, and
// report. Charges no fuel and adds no debt. Call it from the host
// between calls or from inside a host function, never from another
// thread. Zero for anything but a store.
swashm_TestExn swashm_testcollect(struct swashm_Store *);

typedef struct {            // M11: a store's GC heap
    long long livebytes;    // object bytes live after the collection
    long long work;         // the collection's work units
    long long collections;  // collections in the store so far, this one
                            //   included
    long long extent;       // the cage's bytes, GC_PAD included
    int       verified;     // the heap verifier passed, after it
    unsigned char *top;     // the cage's top: an object word w names
                            //   the bytes at top - w (fuzz_chaos's
                            //   scribbles); 0 without a heap
    long long minors;       // M12: minor collections in the store so
                            //   far (among collections)
    long long overflows;    // M12: store buffer overflows so far
                            //   (sbover set: a minor scanning every
                            //   old object)
    long long sbmax;        // M12: the most store buffer entries in
                            //   use at once so far
} swashm_TestGc;

// Collect the store's GC heap now, from its exact roots, verify it and
// report. Charges no fuel and adds no debt; as swashm_testcollect for
// when it may be called. Zero for anything but a store.
swashm_TestGc swashm_testgc(struct swashm_Store *);

// M12: collect the store's young generation only (a minor collection),
// verify the heap and report, as swashm_testgc, except livebytes: the
// object bytes held after it, all old (extent - GC_PAD), including
// objects promoted earlier that have died since; a major frees those.
swashm_TestGc swashm_testgcminor(struct swashm_Store *);

#ifdef __cplusplus
}
#endif
#endif
