// interrupt.c: swashm_interrupt from another thread (§9.3's TSan row)
//
// A second thread interrupts an exec that spins in Wasm on the main
// thread. Run under TSan (clang -fsanitize=thread) on Linux, this checks
// that swashm_interrupt is the one call that may come from another
// thread: the flag is the only memory the two threads share.
//
//   rounds  spin(2^62) never ends on its own, so each call or resume
//           returns INTERRUPTED exactly when the other thread asks:
//           always resumable, and resuming continues the same loop
//   random  the other thread interrupts at random while a finite spin
//           runs, which resumes until done: the same result and the
//           same total fuel as a run nobody interrupted (§7.5)
//   nested  the interrupt lands in a nested call made by a host
//           function: not resumable there, and passed on, it stops the
//           outer call before the host call, which resuming reruns
//   pause   M14: swashm_debugpause, the second call that may come from
//           another thread, on the same module loaded for debugging:
//           each pause the other thread makes is one PAUSE event in
//           spin(2^62), whose hook asks for the next and, at the last,
//           aborts; then pauses at random during a finite spin leave its
//           result and fuel those of a run nobody paused
//
// POSIX threads only; not built on Windows.
//
// This is free and unencumbered software released into the public domain.
#define _POSIX_C_SOURCE 200809L
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "swashm.h"

// intrwasm, from wat2wasm with the 2.0 flags:
//   (module
//     (import "env" "nest" (func $nest (param i64) (result i64)))
//     (global $n (mut i64) (i64.const 0))
//     (func $spin (export "spin") (param i64) (result i64)
//       loop
//         global.get $n i64.const 1 i64.add global.set $n
//         global.get $n local.get 0 i64.lt_u
//         br_if 0
//       end
//       global.get $n)
//     (func (export "reset") i64.const 0 global.set $n)
//     (func (export "outer") (param i64) (result i64)
//       local.get 0 call $nest i64.const 1 i64.add))
static unsigned char intrwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x09, 0x02, 0x60,
    0x01, 0x7e, 0x01, 0x7e, 0x60, 0x00, 0x00, 0x02, 0x0c, 0x01, 0x03, 0x65,
    0x6e, 0x76, 0x04, 0x6e, 0x65, 0x73, 0x74, 0x00, 0x00, 0x03, 0x04, 0x03,
    0x00, 0x01, 0x00, 0x06, 0x06, 0x01, 0x7e, 0x01, 0x42, 0x00, 0x0b, 0x07,
    0x18, 0x03, 0x04, 0x73, 0x70, 0x69, 0x6e, 0x00, 0x01, 0x05, 0x72, 0x65,
    0x73, 0x65, 0x74, 0x00, 0x02, 0x05, 0x6f, 0x75, 0x74, 0x65, 0x72, 0x00,
    0x03, 0x0a, 0x28, 0x03, 0x15, 0x00, 0x03, 0x40, 0x23, 0x00, 0x42, 0x01,
    0x7c, 0x24, 0x00, 0x23, 0x00, 0x20, 0x00, 0x54, 0x0d, 0x00, 0x0b, 0x23,
    0x00, 0x0b, 0x06, 0x00, 0x42, 0x00, 0x24, 0x00, 0x0b, 0x09, 0x00, 0x20,
    0x00, 0x10, 0x00, 0x42, 0x01, 0x7c, 0x0b,
};

static int checks;
static int failures;

#define EXPECT(c)                                                           \
    do {                                                                    \
        checks++;                                                           \
        if (!(c)) {                                                         \
            failures++;                                                     \
            fprintf(stderr, "%s:%d: EXPECT(%s)\n", __FILE__, __LINE__, #c); \
        }                                                                   \
    } while (0)

#define LOAD(p)      __atomic_load_n(p, __ATOMIC_SEQ_CST)
#define STORE(p, v)  __atomic_store_n(p, v, __ATOMIC_SEQ_CST)

enum { ROUNDS = 1, RANDOM, NESTED, PAUSE, PAUSERANDOM, IDLE, QUIT };

// Shared between the threads, atomically: the interrupter's mode, the
// interrupts the main thread asks for and those made, whether a nested
// call is under way, and the interrupter's acknowledgement of IDLE.
static int          mode;
static swashm_Exec *dbgx;           // pause's exec, set before the thread
static int requested;
static int served;
static int armed;
static int idle;

static void *interrupter(void *arg)
{
    swashm_Exec *x   = arg;
    unsigned     rng = 0x12345;
    for (;;) {
        switch (LOAD(&mode)) {
        case ROUNDS:
        case NESTED:
            if (LOAD(&requested) > LOAD(&served) &&
                (LOAD(&mode)==ROUNDS || LOAD(&armed))) {
                swashm_interrupt(x);
                STORE(&served, LOAD(&served) + 1);
            } else {
                sched_yield();
            }
            break;
        case PAUSE:
            if (LOAD(&requested) > LOAD(&served)) {
                swashm_debugpause(dbgx);
                STORE(&served, LOAD(&served) + 1);
            } else {
                sched_yield();
            }
            break;
        case RANDOM:
        case PAUSERANDOM:
            rng ^= rng << 13;
            rng ^= rng >> 17;
            rng ^= rng << 5;
            for (unsigned i = rng % 8; i; i--) {
                sched_yield();
            }
            if (LOAD(&mode) == RANDOM) {
                swashm_interrupt(x);
            } else {
                swashm_debugpause(dbgx);
            }
            break;
        case IDLE:
            STORE(&idle, 1);
            sched_yield();
            break;
        case QUIT:
            return 0;
        }
    }
}

// Switch the interrupter to IDLE and wait until it is, then consume any
// interrupt it left pending with a call that charges fuel.
static void quiesce(swashm_Exec *x, swashm_Func *reset)
{
    STORE(&idle, 0);
    STORE(&mode, IDLE);
    while (!LOAD(&idle)) {
        sched_yield();
    }
    swashm_Result r = swashm_call(x, reset, 0, 0, 0, 0);
    if (r.status == SWASHM_INTERRUPTED) {
        swashm_abandon(x);
        r = swashm_call(x, reset, 0, 0, 0, 0);
    }
    EXPECT(r.status == SWASHM_OK);
}

static swashm_Func *spinf;
static int          nestcalls;
static int          nestresumed;

// nest(v): call spin(2^62) on the same exec, which only an interrupt
// ends, and pass the status on; rerun after resuming, return v
static int nest(swashm_Call *call)
{
    nestcalls++;
    if (call->resumed) {
        nestresumed++;
        return SWASHM_OK;           // the argument is the result
    }
    swashm_Val    arg;
    swashm_Val    res;
    memset(&arg, 0, sizeof(arg));
    arg.type   = SWASHM_I64;
    arg.as.i64 = SWASHM_FUELMAX;
    STORE(&armed, 1);
    swashm_Result r = swashm_call(call->exec, spinf, &arg, 1, &res, 1);
    STORE(&armed, 0);
    EXPECT(r.status==SWASHM_INTERRUPTED && !r.resumable);
    return r.status;
}

static int pauses;
static int pausemax;                // the hook aborts at this pause

// pause: each PAUSE asks for the next, the frames always spin's
static int pausehook(void *ctx, swashm_DebugEvent *e)
{
    (void)ctx;
    swashm_DebugFrame fr[2];
    EXPECT(e->event == SWASHM_EV_PAUSE);
    EXPECT(swashm_debugframes(e->exec, fr, 2)==1 && fr[0].debug);
    pauses++;
    if (pausemax) {
        if (pauses == pausemax) {
            return SWASHM_DEBUG_ABORT;
        }
        STORE(&requested, LOAD(&requested) + 1);
    }
    return SWASHM_DEBUG_CONTINUE;
}

static swashm_Val i64v(long long v)
{
    swashm_Val r;
    memset(&r, 0, sizeof(r));
    r.type   = SWASHM_I64;
    r.as.i64 = v;
    return r;
}

static swashm_Func *exportfunc(swashm_Instance *inst, char const *name)
{
    swashm_Str    s = {(unsigned char *)name, (swashm_Size)strlen(name)};
    swashm_Extern e = swashm_export(inst, s);
    EXPECT(e.kind == SWASHM_EXTERN_FUNC);
    return e.as.func;
}

int main(void)
{
    static char permmem[1<<20];
    static char regionmem[8<<20];
    swashm_Arena perm    = {permmem, permmem + sizeof(permmem)};
    swashm_Arena scratch = {0, 0};
    swashm_Arena region  = {regionmem, regionmem + sizeof(regionmem)};
    swashm_Str   wasm    = {intrwasm, (swashm_Size)sizeof(intrwasm)};
    swashm_Load  ld      = swashm_load(&perm, scratch, wasm, 0);
    swashm_Store *s      = swashm_newstore(&region, 0);
    swashm_ExecConfig ec;
    memset(&ec, 0, sizeof(ec));
    ec.slice = 4096;                // a short interrupt latency
    swashm_Exec *x  = swashm_newexec(s, &ec);
    swashm_Exec *x2 = swashm_newexec(s, &ec);
    swashm_Exec *x3 = swashm_newexec(s, &ec);
    swashm_LoadConfig conf;
    memset(&conf, 0, sizeof(conf));
    conf.flags = SWASHM_LOAD_DEBUG;
    swashm_Load dld = swashm_load(&perm, scratch, wasm, &conf);
    dbgx = x3;
    if (!ld.module || !dld.module || !x || !x2 || !x3) {
        fprintf(stderr, "interrupt: setup failed\n");
        return 1;
    }
    swashm_Type      i64 = SWASHM_I64;
    swashm_FuncType *ft  = swashm_newfunctype(s, &i64, 1, &i64, 1);
    swashm_Extern    imp;
    imp.kind    = SWASHM_EXTERN_FUNC;
    imp.as.func = swashm_newfunc(s, ft, nest, 0);
    swashm_Result r = swashm_instantiate(x, ld.module, &imp, 1);
    if (r.status) {
        fprintf(stderr, "interrupt: instantiate failed\n");
        return 1;
    }
    spinf = exportfunc(r.instance, "spin");
    swashm_Func *reset = exportfunc(r.instance, "reset");
    swashm_Func *outer = exportfunc(r.instance, "outer");
    swashm_debughook(x3, pausehook, 0);
    r = swashm_instantiate(x3, dld.module, &imp, 1);
    if (r.status) {
        fprintf(stderr, "interrupt: debug instantiate failed\n");
        return 1;
    }
    swashm_Func *dspin  = exportfunc(r.instance, "spin");
    swashm_Func *dreset = exportfunc(r.instance, "reset");

    pthread_t thread;
    STORE(&mode, IDLE);
    if (pthread_create(&thread, 0, interrupter, x)) {
        fprintf(stderr, "interrupt: pthread_create failed\n");
        return 1;
    }

    // rounds: every stop is the other thread's interrupt
    swashm_Val arg = i64v(SWASHM_FUELMAX);
    swashm_Val res;
    STORE(&mode, ROUNDS);
    STORE(&requested, 1);
    r = swashm_call(x, spinf, &arg, 1, &res, 1);
    EXPECT(r.status==SWASHM_INTERRUPTED && r.resumable);
    for (int i = 2; i <= 200; i++) {
        STORE(&requested, i);
        r = swashm_resume(x);
        EXPECT(r.status==SWASHM_INTERRUPTED && r.resumable);
    }
    swashm_abandon(x);
    while (LOAD(&served) < LOAD(&requested)) {
        sched_yield();
    }
    quiesce(x, reset);

    // random: interrupted anywhere, the run completes as if it hadn't
    // been, to the unit of fuel
    long long n = 10000000;
    arg = i64v(n);
    swashm_setfuel(x2, SWASHM_FUELMAX);
    r = swashm_call(x2, spinf, &arg, 1, &res, 1);
    EXPECT(r.status==SWASHM_OK && res.as.i64==n);
    long long want = SWASHM_FUELMAX - swashm_fuel(x2);
    swashm_call(x2, reset, 0, 0, 0, 0);

    swashm_setfuel(x, SWASHM_FUELMAX);
    STORE(&mode, RANDOM);
    int stops = 0;
    r = swashm_call(x, spinf, &arg, 1, &res, 1);
    while (r.status == SWASHM_INTERRUPTED) {
        EXPECT(r.resumable);
        stops++;
        r = swashm_resume(x);
    }
    long long used = SWASHM_FUELMAX - swashm_fuel(x);
    EXPECT(r.status==SWASHM_OK && res.as.i64==n);
    EXPECT(used == want);
    quiesce(x, reset);

    // nested: not resumable inside, resumable outside, rerun on resume
    STORE(&served, 0);
    STORE(&requested, 0);
    STORE(&mode, NESTED);
    STORE(&requested, 1);
    arg = i64v(41);
    r = swashm_call(x, outer, &arg, 1, &res, 1);
    EXPECT(r.status==SWASHM_INTERRUPTED && r.resumable);
    EXPECT(nestcalls==1 && !nestresumed);
    r = swashm_resume(x);
    EXPECT(r.status==SWASHM_OK && res.as.i64==42);
    EXPECT(nestcalls==2 && nestresumed==1);

    quiesce(x, reset);

    // pause: every event is a pause the other thread made, one at a
    // time, until the hook aborts
    STORE(&served, 0);
    STORE(&requested, 0);
    pausemax = 200;
    STORE(&mode, PAUSE);
    STORE(&requested, 1);
    arg = i64v(SWASHM_FUELMAX);
    r = swashm_call(x3, dspin, &arg, 1, &res, 1);
    EXPECT(r.status==SWASHM_INTERRUPTED && !r.resumable);
    EXPECT(pauses == pausemax);
    STORE(&idle, 0);
    STORE(&mode, IDLE);
    while (!LOAD(&idle)) {
        sched_yield();
    }
    swashm_call(x3, dreset, 0, 0, 0, 0);    // takes any pause left

    // pauserandom: paused anywhere, the run uses the fuel of one nobody
    // paused, the debug translation's equal to the default's
    n = 1000000;
    arg = i64v(n);
    swashm_setfuel(x2, SWASHM_FUELMAX);
    r = swashm_call(x2, spinf, &arg, 1, &res, 1);
    EXPECT(r.status==SWASHM_OK && res.as.i64==n);
    want = SWASHM_FUELMAX - swashm_fuel(x2);
    swashm_call(x2, reset, 0, 0, 0, 0);
    pauses   = 0;
    pausemax = 0;
    swashm_setfuel(x3, SWASHM_FUELMAX);
    STORE(&mode, PAUSERANDOM);
    r = swashm_call(x3, dspin, &arg, 1, &res, 1);
    used = SWASHM_FUELMAX - swashm_fuel(x3);
    EXPECT(r.status==SWASHM_OK && res.as.i64==n);
    EXPECT(used == want);

    STORE(&mode, QUIT);
    pthread_join(thread, 0);
    printf("interrupt: %d checks, %d failed, %d random stops, "
           "%d random pauses\n", checks, failures, stops, pauses);
    return failures != 0;
}
