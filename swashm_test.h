// swashm_test.h: test hooks for the runner and the fuzzers
//
// The runner, fuzzers and benchmarks reach the library through swashm.h
// alone (design §12.3). Their oracles need a little more: the plain
// translation (§6.12), OOM injection (§9.5), the chaos hook (§9.5) and
// each load's work (§5.5), and from M10 a forced collection of the
// exception heap (§11.7) and an instance's roots of it in any state,
// from M11 the GC heap's (§11.8): a forced, verified collection and
// stress mode.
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
                            //   major collection each time (M11's);
                            //   2, a minor one each time, majors by
                            //   the trigger; 3, as 2 with every barrier
                            //   overflowing the store buffer, so each
                            //   minor scans the whole old generation
} swashm_Test;

// Replace every hook; a null pointer clears them all. Not thread-safe.
void swashm_testset(swashm_Test *);

typedef struct {
    long long used;         // validation work units charged
    long long budget;       // 16 x module bytes + 2^20
} swashm_TestWork;

// The work of the latest swashm_load, whatever its status.
swashm_TestWork swashm_testwork(void);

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

struct swashm_Instance;     // swashm.h's swashm_Instance
struct swashm_Table;        // swashm.h's swashm_Table
struct swashm_Global;       // swashm.h's swashm_Global

// The instance's table or global at a module index, imports first, in
// any state: unlike swashm_exportat, also when instantiation failed
// (its start function trapped or threw) or is suspended, whose tables
// and globals stay in the store, roots of its exception heap. Null for
// anything but an instance or an index out of range.
struct swashm_Table  *swashm_testtable(struct swashm_Instance *, int index);
struct swashm_Global *swashm_testglobal(struct swashm_Instance *, int index);

#ifdef __cplusplus
}
#endif
#endif
