// header.c: the public headers alone, compiled as C99, C11, C++11 and
// C++20 (§9.3)
//
// The header-* CTests compile this with -fsyntax-only and -Wall -Wextra
// -Wconversion -pedantic -Werror. It includes nothing else, and
// swashm_test.h includes nothing, so each header must stand alone. It
// touches every macro and the structs a host fills in, so each must be
// valid in all four languages.
//
// This is free and unencumbered software released into the public domain.
#include "../swashm_test.h"
#include "../swashm.h"

static void chaos(void *ctx, unsigned long long *slots, int nslots)
{
    if (nslots > 0) {
        slots[0] = ctx ? 1u : 0u;
    }
}

int header_testhooks(void);
int header_testhooks(void)
{
    swashm_Test     hooks = {1, 0, chaos, 0, 0};
    swashm_TestWork work;
    swashm_testset(&hooks);
    work = swashm_testwork();
    swashm_testset(0);
    return (int)(work.used <= work.budget);
}

static int host(swashm_Call *call)
{
    unsigned long long payload = swashm_externpayload(call->slots[0]);
    call->slots[0] = swashm_externref(payload + 1);
    if (!call->resumed) {
        return swashm_charge(call, 1);
    }
    return swashm_trap(call, swashm_str("host trap"));
}

int header_check(swashm_Arena *, swashm_Arena, swashm_Arena *);
int header_check(swashm_Arena *perm, swashm_Arena scratch, swashm_Arena *region)
{
    static unsigned char wasm[8] = {0, 'a', 's', 'm', 1, 0, 0, 0};
    swashm_Str        bytes = {wasm, (swashm_Size)sizeof(wasm)};
    swashm_LoadConfig conf  = {SWASHM_F_V2, SWASHM_LOAD_NAMES};
    swashm_Load       ld    = swashm_load(perm, scratch, bytes, &conf);
    swashm_Config     sconf = {0, 0, 0, 0, 0, 0, 0, 0, 0};
    swashm_Store     *store = swashm_newstore(region, &sconf);
    swashm_Exec      *exec  = swashm_newexec(store, 0);
    swashm_Type       params[2] = {SWASHM_I32, SWASHM_FUNCREF | SWASHM_NONNULL};
    swashm_FuncType  *type  = swashm_newfunctype(store, params, 2, params, 1);
    swashm_Func      *func  = swashm_newfunc(store, type, host, 0);
    swashm_Extern     imports[1];
    swashm_Val        arg;
    swashm_Val        result;
    swashm_Result     r;

    imports[0].kind    = SWASHM_EXTERN_FUNC;
    imports[0].as.func = func;
    r = swashm_instantiate(exec, ld.module, imports, 1);
    arg.type   = SWASHM_I32;
    arg.as.i32 = 35;
    r = swashm_call(exec, func, &arg, 1, &result, 1);
    swashm_setfuel(exec, SWASHM_FUELMAX);
    return r.status + ld.status + (int)sizeof(swashm_Assumptions) +
           (int)swashm_statusname(SWASHM_OK).len + (SWASHM_VERSION[0] == '0') +
           SWASHM_FUELVERSION;
}

int header_sizes(swashm_Module *, swashm_FuncType *);
int header_sizes(swashm_Module *m, swashm_FuncType *type)
{
    swashm_Config     conf = {0, 0, 0, 0, 0, 0, 0, 0, 0};
    swashm_ExecConfig xc   = {0, 0, 0};
    swashm_ExternType et;
    swashm_Size       need;
    et.kind  = SWASHM_EXTERN_FUNC;
    et.flags = 0;
    et.type  = 0;
    et.min   = 0;
    et.max   = 0;
    et.sig   = swashm_signature(type);
    need = swashm_storebytes() + swashm_execbytes(&xc, &conf) +
           swashm_instancebytes(m, &conf) + swashm_externbytes(&et, &conf) +
           swashm_linkerbytes(1, 4) + swashm_exnbytes(1024, 1, 0);
    return need > 0;
}

// GC (3.0): the type and object structs and constants a host reads
int header_gc(swashm_Store *, swashm_Module *, swashm_Call *);
int header_gc(swashm_Store *s, swashm_Module *m, swashm_Call *call)
{
    swashm_TypeInfo  info = swashm_moduletype(m, 0);
    swashm_Type      t    = swashm_storetype(s, m, 0, 1);
    swashm_FuncType *ft   = swashm_importtype(s, m, 0);
    swashm_Object    o    = swashm_newarray(call, t, 4);
    swashm_ArrayView v    = swashm_arrayview(s, o.word);
    int kinds = SWASHM_DEF_FUNC + SWASHM_DEF_STRUCT + SWASHM_DEF_ARRAY;
    int packed = info.elem==SWASHM_I8 || info.elem==SWASHM_I16;
    swashm_Port      port = swashm_importinfo(m, 0);
    return o.status + kinds + packed + info.kind + info.mut + v.size + v.mut +
           (int)info.nfields + (int)v.len + (v.data!=0) + (ft!=0) +
           info.final + (int)info.ngroup + (int)info.super +
           (int)port.typeidx;
}

// Debugging (M14) and M16's additions: the event and info structs a hook
// and a debugger read, the GC object readers and the function readers
static int hook(void *ctx, swashm_DebugEvent *e)
{
    (void)ctx;
    if (e->suspendable && e->marks&SWASHM_MARK_BREAK) {
        return SWASHM_DEBUG_SUSPEND;
    }
    return e->event==SWASHM_EV_FAULT ? SWASHM_DEBUG_ABORT
                                     : SWASHM_DEBUG_CONTINUE;
}

int header_debug(swashm_Exec *, swashm_Instance *, unsigned long long);
int header_debug(swashm_Exec *x, swashm_Instance *inst,
                 unsigned long long word)
{
    swashm_Module    *m     = swashm_moduleof(inst);
    swashm_Store     *s     = 0;
    swashm_DebugInfo  info  = swashm_debuginfo(m);
    swashm_DebugFunc  fn    = swashm_debugfuncat(m, info.code);
    swashm_Frame      frame = swashm_funcinfo(swashm_funcof(inst, 0));
    swashm_GcInfo     gc    = swashm_gcinfo(s, word);
    swashm_Val        v     = swashm_gcget(s, word, 0);
    swashm_Field      f     = swashm_typefield(s, gc.type, 0);
    swashm_Field      mf    = swashm_modulefield(m, 0, 0);
    swashm_Size       t     = swashm_moduletypeof(inst, gc.type);
    swashm_Type       it    = swashm_instancetype(inst, t, 1);
    swashm_Table     *tab   = swashm_tableof(inst, 0);
    swashm_Result     r;
    swashm_debughook(x, hook, 0);
    swashm_debugstep(x, SWASHM_STEP_INTO, SWASHM_MARK_STMT);
    r = swashm_resume(x);
    return (r.status==SWASHM_DEBUGSTOP) + (it!=0) + (tab!=0) + info.debug + (int)info.nsites +
           (int)info.code + info.nfuncs + info.nfuncimports +
           info.startfunc + fn.funcidx + frame.funcidx + gc.kind +
           (int)gc.len + (int)v.type + (int)f.type + f.mut + (int)mf.type +
           mf.mut + (int)t + swashm_debugmark(inst, fn.start, -1) +
           SWASHM_LOAD_PERM_PER_CUSTOM_BYTE;
}
