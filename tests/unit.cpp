// unit.cpp: white-box tests: the unity build, then one fragment per area
//
// Includes swashm.cpp with SWASHM_TEST, which turns on OOM injection and
// the other test-build checks, then the unit_*.inc fragments, one owner
// each (§12.1). A fragment defines unit_<area>(), which main() calls. The
// harness is expect(cond): it counts a check, and prints a failure with
// its line to stderr, unbuffered, so a later trap can't lose it. main()
// prints the totals and fails if any check failed.
//
// This file's own tests cover the M0 skeleton: the generated tables,
// run()'s exits and stops on hand-linked IR, the null translator, the
// error helpers and the API stubs.
//
// This is free and unencumbered software released into the public domain.
#include <stdio.h>
#define SWASHM_TEST
#include "../src/swashm.cpp"

// end.inc undefined swashm's countof; the tests use it again
#define countof(a)  (iz)(sizeof(a) / sizeof(*(a)))

static i32 unit_checks;
static i32 unit_failures;

#define expect(c)                                                           \
    do {                                                                    \
        unit_checks++;                                                      \
        if (!(c)) {                                                         \
            unit_failures++;                                                \
            fprintf(stderr, "%s:%d: expect(%s)\n", __FILE__, __LINE__, #c); \
        }                                                                   \
    } while (0)

#include "unit_alloc.inc"
#include "unit_reader.inc"
#include "unit_valid.inc"
#include "unit_simdv.inc"
#include "unit_numeric.inc"
#include "unit_types.inc"
#include "unit_xlat.inc"
#include "unit_verify.inc"
#include "unit_fuel.inc"
#include "unit_store.inc"
#include "unit_exn.inc"


// The X-list tables and the format table agree with each other.
static void unit_tables()
{
    swashm_Str roles = cstr(".vsdnbcil");
    for (i32 f = 0; f < FMT_COUNT; f++) {
        IrFormatInfo info = irformats[f];
        expect(info.cells>=1 && info.cells<=4);
        expect(info.branch<info.cells || (f==FMT_BRTAB && info.branch==3));
        i32 n = 0;
        for (; info.roles[n]; n++) {
            b32 known = 0;
            for (iz i = 0; i < roles.len; i++) {
                known |= info.roles[n] == roles.data[i];
            }
            expect(known);
        }
        expect(n == 4);
    }

    for (i32 op = 0; op < IR_COUNT; op++) {
        IrInfo info = irinfo[op];
        expect(info.format < FMT_COUNT);
        expect(info.width==1 || info.width==2);
        expect(irx1(info.flags)<=XK_TAG && irx2(info.flags)<=XK_TAG);
        expect(!(info.flags & BRANCH) == !irformats[info.format].branch);
    }
    expect(irinfo[IR_ENTER].format==FMT_D && irinfo[IR_EXIT].format==FMT_N);
    expect(irx2(irinfo[IR_CALLI].flags) == XK_FTABLE);   // §4.7's fast path
    expect(streq(cstr(irformats[FMT_LANEMEM].roles), cstr("vsvl")));
    expect(irinfo[IR_TRAP].format == FMT_TRAP);
    expect(irformats[FMT_D].cells + irformats[FMT_N].cells == 3);   // the stub

    expect(WOP_COUNT == 437);
    for (i32 w = 0; w < WOP_COUNT; w++) {
        WasmOp op = wasmops[w];
        expect(wasmoprow(op.prefix, op.code) == w);     // found, and unique
        expect(op.prefix==0 || op.prefix==0xfc || op.prefix==0xfd);
        expect(op.feature==SWASHM_F_MVP || op.feature==SWASHM_F_POSTMVP ||
               op.feature==SWASHM_F_SIMD);
        expect((op.irop>=0 && op.irop<IR_COUNT) || op.irop==IR_NONE ||
               op.irop==IR_RETYPE);
        expect((op.immop>=0 && op.immop<IR_COUNT) || op.immop==IR_NONE);

        // SIG: empty, or "params:results" in i, I, f, F and v
        swashm_Str sig = cstr(op.sig);
        i32 colons = 0;
        b32 vector = 0;
        for (iz i = 0; i < sig.len; i++) {
            u8 c = sig.data[i];
            colons += c == ':';
            vector |= c == 'v';
            expect(c==':' || c=='i' || c=='I' || c=='f' || c=='F' || c=='v');
        }
        expect(sig.len==0 || colons==1);
        expect(op.cls!=WC_SIMPLE || sig.len);
        if (sig.len && op.irop>=0) {
            expect(irinfo[op.irop].width == (vector ? 2 : 1));
        }
    }
    expect(wasmoprow(0, 0x6a) == WOP_I32ADD);
    expect(wasmoprow(0xfc, 17) == WOP_TABLEFILL);
    expect(wasmoprow(0xfd, 12) == WOP_V128CONST);
    expect(wasmoprow(0, 0xff) == -1);
    expect(wasmoprow(0xfd, 0x10000 + 12) == -1);
    expect(wasmops[WOP_I32ADD].immop == IR_I32ADDI);
    expect(wasmops[WOP_I32SUB].immop == IR_NONE);       // ADDI with -k
    expect(wasmops[WOP_F32SUB].immop == IR_F32SUBK);
}


// A hand-built exec around one function, entered through the stub as
// swashm_call will do it (§7.3): parameters at fp[0..2), declared
// locals at fp[2..5), entry cost 3, fuel 100 in slices of 10.
struct RunEnv {
    u64             stack[64];
    Frame           recs[4];
    u8              sentinel[8];
    swashm_Memory   mem0;
    swashm_Instance inst;
    Code            code;
    swashm_Func     func;
    swashm_Exec     x;
};

static void runenv(RunEnv *env, void *const *labels, Cell *ir, i32 len)
{
    *env = RunEnv{};
    for (i32 i = 0; i < countof(env->stack); i++) {
        env->stack[i] = 0xdeadbeef;
    }
    env->mem0.magic      = M_MEM;
    env->mem0.base       = env->sentinel;
    env->inst.magic      = M_INSTANCE;
    env->inst.mem0       = &env->mem0;
    env->code.ir         = ir;
    env->code.len        = len;
    env->code.cost       = 3;
    env->code.pslots     = 2;
    env->code.zfrom      = 2;
    env->code.zcount     = 3;
    env->code.frameslots = 8;
    env->func.magic      = M_FUNC;
    env->func.inst       = &env->inst;
    env->func.code       = &env->code;

    swashm_Exec *x = &env->x;
    x->magic     = M_EXEC;
    x->stack     = env->stack;
    x->stackend  = env->stack + countof(env->stack);
    x->recs      = env->recs;
    x->recend    = env->recs + countof(env->recs);
    x->fuel      = 100;
    x->slice     = 10;
    x->stub[0].h = labels[IR_ENTER];
    x->stub[1].r = {};                  // r.d = 0: the callee's frame at fp
    x->stub[2].h = labels[IR_EXIT];
    x->r.ip      = x->stub;
    x->r.fp      = env->stack;
    x->r.rec     = env->recs;
    x->r.inst    = &env->inst;
    x->r.target  = &env->func;
}

static void unit_run()
{
    void *const *labels = 0;
    expect(run(0, &labels) == 0);
    expect(labels != 0);
    for (i32 op = 0; labels && op < IR_COUNT; op++) {
        expect(labels[op] != 0);
    }
    if (!labels) {
        return;
    }
    expect(labels[IR_ENTER] != labels[IR_EXIT]);
    expect(labels[IR_TRAP]  != labels[IR_EXIT]);

    RunEnv env;
    Cell trap[2] = {};
    trap[0].h    = labels[IR_TRAP];
    trap[1].w.lo = SWASHM_TRAP_UNREACHABLE;

    // ENTER charges the entry from a fresh slice, pushes a record that
    // returns to EXIT, zeroes the locals, and the body traps
    runenv(&env, labels, trap, 2);
    expect(run(&env.x, 0) == SWASHM_TRAP);
    expect(env.x.trap == SWASHM_TRAP_UNREACHABLE);
    expect(env.x.fuel == 97);
    expect(env.x.r.ip == trap);
    expect(env.x.r.fp == env.stack);
    expect(env.x.r.rec == env.recs+1);
    expect(env.x.r.inst == &env.inst);
    expect(env.recs[0].ret == env.x.stub+2);
    expect(env.recs[0].fp == env.stack);
    expect(env.recs[0].inst == &env.inst);
    expect(env.stack[1] == 0xdeadbeef);
    expect(env.stack[2]==0 && env.stack[3]==0 && env.stack[4]==0);
    expect(env.stack[5] == 0xdeadbeef);

    // Another trap code, through w.lo
    trap[1].w.lo = SWASHM_TRAP_MEMORY;
    runenv(&env, labels, trap, 2);
    expect(run(&env.x, 0)==SWASHM_TRAP && env.x.trap==SWASHM_TRAP_MEMORY);
    trap[1].w.lo = SWASHM_TRAP_UNREACHABLE;

    // EXIT returns OK and keeps the fuel
    runenv(&env, labels, trap, 2);
    env.x.r.ip = env.x.stub + 2;
    expect(run(&env.x, 0) == SWASHM_OK);
    expect(env.x.fuel == 100);
    expect(env.x.r.ip == env.x.stub+2);

    // A charge the total can't pay stops at the charging instruction
    // with nothing written, and a resume after refueling reruns it
    runenv(&env, labels, trap, 2);
    env.x.fuel = 2;
    expect(run(&env.x, 0) == SWASHM_OUTOFFUEL);
    expect(env.x.need == 3);
    expect(env.x.fuel == 2);
    expect(env.x.r.ip == env.x.stub);
    expect(env.x.r.rec == env.recs);
    expect(env.stack[2] == 0xdeadbeef);
    env.x.fuel = 5;
    expect(run(&env.x, 0) == SWASHM_TRAP);
    expect(env.x.trap == SWASHM_TRAP_UNREACHABLE);
    expect(env.x.fuel == 2);
    expect(env.x.r.rec == env.recs+1);

    // A slice of 1 still pays a larger charge whole
    runenv(&env, labels, trap, 2);
    env.x.slice = 1;
    expect(run(&env.x, 0)==SWASHM_TRAP && env.x.fuel==97);

    // An interrupt stops at the next refuel and clears the request
    runenv(&env, labels, trap, 2);
    env.x.interrupt = 1;
    expect(run(&env.x, 0) == SWASHM_INTERRUPTED);
    expect(env.x.interrupt == 0);
    expect(env.x.fuel == 100);
    expect(env.x.r.ip == env.x.stub);
    expect(env.x.r.rec == env.recs);

    // A free entry needs no refuel, so a pending interrupt waits
    runenv(&env, labels, trap, 2);
    env.code.cost   = 0;
    env.x.interrupt = 1;
    expect(run(&env.x, 0)==SWASHM_TRAP && env.x.fuel==100);
    expect(env.x.interrupt == 1);

    // A handler not written yet traps with TRAP_INTERNAL
    Cell add[2] = {};
    add[0].h = labels[IR_I32ADD];
    runenv(&env, labels, add, 2);
    expect(run(&env.x, 0) == SWASHM_TRAP);
    expect(env.x.trap == SWASHM_TRAP_INTERNAL);
    expect(env.x.r.ip == add);
    expect(env.x.fuel == 97);

    // Exhaustion: no frame record left, or a frame past the stack's end,
    // found before the charge
    runenv(&env, labels, trap, 2);
    env.x.recend = env.recs;
    expect(run(&env.x, 0) == SWASHM_EXHAUSTED);
    expect(env.x.fuel == 100);
    expect(env.x.r.ip == env.x.stub);
    runenv(&env, labels, trap, 2);
    env.code.frameslots = (u16)(countof(env.stack) + 1);
    expect(run(&env.x, 0) == SWASHM_EXHAUSTED);
    runenv(&env, labels, trap, 2);
    env.code.frameslots = (u16)countof(env.stack);
    expect(run(&env.x, 0) == SWASHM_TRAP);

    // A host target goes through callhost, an M0 stub that traps
    runenv(&env, labels, trap, 2);
    env.func.host = 1;
    expect(run(&env.x, 0) == SWASHM_TRAP);
    expect(env.x.trap == SWASHM_TRAP_INTERNAL);
    expect(env.x.r.ip == env.x.stub);
    expect(env.x.fuel == 100);
}

// The pieces of M0 that later milestones build on: the error helpers,
// the null translator and the API stubs.
static void unit_skeleton()
{
    // fail and failat keep the first error and end the reader
    u8     input[4] = {1, 2, 3, 4};
    Err    err = {};
    Reader r   = {input+1, input+4, input, &err};
    expect(fail(&r, SWASHM_MALFORMED, "first") == 0);
    expect(err.status == SWASHM_MALFORMED);
    expect(err.offset == 1);
    expect(streq(err.message, cstr("first")));
    expect(r.beg == r.end);
    Reader r2 = {input, input+4, input, &err};
    expect(failat(&r2, input+3, SWASHM_INVALID, "second") == 0);
    expect(err.status==SWASHM_MALFORMED && err.offset==1);
    expect(r2.beg == r2.end);
    Err err2 = {};
    expect(fail(&err2, SWASHM_OOM, "out of memory") == 0);
    expect(err2.status==SWASHM_OOM && err2.offset==-1);
    Reader r3 = {input, input+4, input, &err2};
    expect(readu32(&r3)==0 && r3.beg==r3.end && err2.status==SWASHM_OOM);
    Err err3 = {};
    expect(failat(&err3, 9, SWASHM_LIMIT, "third") == 0);
    expect(failat(&err3, 2, SWASHM_OOM, "fourth") == 0);
    expect(err3.status==SWASHM_LIMIT && err3.offset==9);
    expect(streq(err3.message, cstr("third")));

    // Value type helpers
    expect(vtwidth(VT_V128)==2 && vtwidth(VT_I64)==1 && vtwidth(VT_FUNCREF)==1);
    expect(vtisref(VT_FUNCREF) && vtisref(HT_NOEXN) && !vtisref(VT_I32));
    ValType concrete = VT_CONCRETE | 7u<<VT_INDEX;
    expect(vtisref(concrete) && vtindex(concrete)==7);
    expect(vtsub(0, VT_BOT, VT_I32) && vtsub(0, VT_I32, VT_I32));
    expect(!vtsub(0, VT_I32, VT_I64));

    // The null translator: (i32 v128) -> (i64) with locals f32 v128 i32
    ValType vals[3]   = {VT_I32, VT_V128, VT_I64};
    ValType locals[5] = {VT_I32, VT_V128, VT_F32, VT_V128, VT_I32};
    DefType type = {};
    type.nparams  = 2;
    type.nresults = 1;
    type.vals     = vals;
    alignas(8) byte mem[64];
    Arena perm = {mem, mem + countof(mem)};
    Err   xerr = {};
    Code  code = {};
    Xlat  x    = {};
    x.err  = &xerr;
    x.perm = &perm;
    x.code = &code;
    xbegin(&x, &code, &type, locals, 5);
    expect(!xerr.status);
    expect(code.pslots==3 && code.rslots==1);
    expect(code.zfrom==3 && code.zcount==4);
    xfinish(&x);
    expect(!xerr.status);
    expect(code.ir == (Cell *)mem);
    expect(code.len==2 && code.cost==0);
    expect(code.ir[0].op==IR_TRAP && code.ir[1].w.lo==SWASHM_TRAP_INTERNAL);
    expect(code.frameslots == 7);
    expect(perm.beg == mem+16);

    // No declared locals: the frame is padded to zfrom + 4
    code = {};
    xbegin(&x, &code, &type, locals, 2);
    xfinish(&x);
    expect(!xerr.status && code.zcount==0 && code.frameslots==7);

    // Out of perm: OOM, and nothing emitted
    perm = {mem, mem + 15};
    code = {};
    xbegin(&x, &code, &type, locals, 2);
    xfinish(&x);
    expect(xerr.status==SWASHM_OOM && !code.ir && perm.beg==mem);

    // A frame beyond u16 slots: LIMIT, at the offset the validator set
    static ValType big[33000];
    for (i32 i = 0; i < countof(big); i++) {
        big[i] = VT_V128;
    }
    xerr = {};
    code = {};
    x.at = 42;
    xbegin(&x, &code, &type, big, countof(big));
    expect(xerr.status==SWASHM_LIMIT && xerr.offset==42);

    // The stubs of xlat.cpp's internals for xlat_simd.cpp
    Operand opd[2] = {};
    opd[0].slot = 5;
    opd[1].slot = 7;
    x.opd  = opd;
    x.nopd = 2;
    expect(xread(&x, 0)==7 && xread(&x, 1)==5);
    x.sink[1].k = ~0ull;
    Cell *cell = xemit(&x, IR_I32X4SPLAT);
    expect(cell==x.sink && cell[0].op==IR_I32X4SPLAT && cell[1].k==0);
    xtick(&x);

    // vmemarg decodes its memarg, then, with no memory, returns zeros
    // and INVALID at the instruction
    swashm_Module nomem = {};
    Err    verr = {};
    Reader vr   = {input, input+4, input, &verr};
    x.m   = &nomem;
    x.err = &verr;
    x.at  = 1;
    Memarg ma = vmemarg(&x, &vr, 3);
    expect(ma.offset==0 && ma.mem==0 && verr.status==SWASHM_INVALID);
    expect(verr.offset==1 && vr.beg==input+2);
    x.m   = 0;
    x.err = &xerr;

    // The registry refuses without a store; numeric types convert as is
    expect(!canonbytes(0, 0) && !canonhost(0, 0, 0, 0, 0));
    expect(cvpublic(VT_I32)==SWASHM_I32 && cvcheck(0, SWASHM_I32)==VT_I32);
    expect(cvfromvt(VT_I32, 0) == VT_I32);

    // The API's stubs fail safely
    expect(streq(swashm_statusname(SWASHM_OUTOFFUEL), cstr("out of fuel")));
    swashm_Str exhausted = cstr("call stack exhausted");
    expect(streq(swashm_statusname(SWASHM_EXHAUSTED), exhausted));
    expect(streq(swashm_statusname(-1), cstr("unknown status")));
    expect(streq(swashm_statusname(SWASHM_BADCALL+1), cstr("unknown status")));
    for (i32 s = SWASHM_OK; s <= SWASHM_BADCALL; s++) {
        expect(!streq(swashm_statusname(s), cstr("unknown status")));
    }
    char pm[64];
    swashm_Arena p  = {pm, pm + countof(pm)};
    swashm_Load  ld = swashm_load(&p, swashm_Arena{}, swashm_Str{}, 0);
    expect(!ld.module && ld.status==SWASHM_MALFORMED && ld.func==-1);
    expect(streq(ld.message, cstr("unexpected end of section or function")));
    expect(p.beg==pm && p.end==pm+countof(pm));
    ld = swashm_load(0, swashm_Arena{}, swashm_Str{}, 0);
    expect(ld.status == SWASHM_MALFORMED);
    swashm_Result res = swashm_instantiate(0, 0, 0, 0);
    expect(res.status==SWASHM_LIMIT && res.import==-1 && !res.instance);
    expect(!swashm_newstore(0, 0) && !swashm_newexec(0, 0));
    expect(swashm_exportindex(0, swashm_Str{}) == -1);
    expect(swashm_memgrow(0, 1) == -1);
    expect(swashm_tablegrow(0, 1, swashm_Val{}) == -1);
}

// codeat finds a function by any cell of its IR, and the chaos hook
// gets that function's frame.
static u64 *unit_chaosslots;
static i32  unit_chaosn;

static void unit_chaos(void *ctx, u64 *slots, i32 n)
{
    *(i32 *)ctx += 1;
    unit_chaosslots = slots;
    unit_chaosn     = n;
}

static void unit_codeat()
{
    Cell ir[16] = {};
    Code codes[3] = {};
    codes[0].ir = ir+1;  codes[0].len = 4;  codes[0].frameslots = 4;
    codes[1].ir = ir+5;  codes[1].len = 2;  codes[1].frameslots = 9;
    codes[2].ir = ir+9;  codes[2].len = 6;  codes[2].frameslots = 6;
    swashm_Module m = {};
    m.nfuncs       = 4;
    m.nfuncimports = 1;
    m.codes        = codes;
    expect(!codeat(&m, ir));
    expect(codeat(&m, ir+1)==codes && codeat(&m, ir+4)==codes);
    expect(codeat(&m, ir+5)==codes+1 && codeat(&m, ir+6)==codes+1);
    expect(!codeat(&m, ir+7) && !codeat(&m, ir+8));
    expect(codeat(&m, ir+9)==codes+2 && codeat(&m, ir+14)==codes+2);
    expect(!codeat(&m, ir+15));
    expect(!codeat(0, ir+1));
    m.nfuncs = 1;                   // imports only
    expect(!codeat(&m, ir+1));
    m.nfuncs = 4;

    swashm_Instance inst = {};
    inst.module = &m;
    u64 frame[9];
    i32 calls = 0;
    swashm_Test hooks = {};
    hooks.chaos    = unit_chaos;
    hooks.chaosctx = &calls;
    swashm_testset(&hooks);
    testchaos(&inst, ir+6, frame);
    expect(calls==1 && unit_chaosslots==frame && unit_chaosn==9);
    testchaos(&inst, ir+8, frame);
    inst.module = 0;                // a host function's
    testchaos(&inst, ir+6, frame);
    expect(calls == 1);
    swashm_testset(0);
}

// zeroslots stores exactly n zeros.
static void unit_zeroslots()
{
    u64 buf[8];
    for (i32 i = 0; i < countof(buf); i++) {
        buf[i] = ~0ull;
    }
    zeroslots(buf + 1, 5);
    expect(buf[0]==~0ull && buf[6]==~0ull && buf[7]==~0ull);
    for (i32 i = 1; i < 6; i++) {
        expect(buf[i] == 0);
    }
    zeroslots(buf, 0);
    expect(buf[0] == ~0ull);
}

int main()
{
    unit_alloc();
    unit_tables();
    unit_run();
    unit_codeat();
    unit_zeroslots();
    unit_skeleton();
    unit_reader();
    unit_valid();
    unit_simdv();
    unit_numeric();
    unit_types();
    unit_xlat();
    unit_verify();
    unit_fuel();
    unit_store();
    unit_exn();
    printf("unit: %d checks, %d failed\n", unit_checks, unit_failures);
    return unit_failures != 0;
}
