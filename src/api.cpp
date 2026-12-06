// api.cpp: the extern "C" functions of swashm.h: argument checks, results
//
// Each public function checks its arguments, then calls into the files
// that do the work. invoke is the one way into run() from the host side
// (§12.3). M0: swashm_statusname is complete; every other function is a
// stub that fails safely: SWASHM_LIMIT "not implemented" for statuses
// and results, 0 for objects and counts, -1 for indexes and growth, a
// zero kind or type for values. Owners: M1 reader (loading and module
// introspection), M2 embed (the rest).
//
// This is free and unencumbered software released into the public domain.

// The status every stub result carries.
static swashm_Result stubresult()
{
    swashm_Result r = {};
    r.status  = SWASHM_LIMIT;
    r.import  = -1;
    r.message = cstr("not implemented");
    return r;
}

// Call f on x with arguments in args, which also receives the results
// (the swashm_Call slot encoding). x->r.inst starts as f->inst, or for a
// host function &store->hostinst. M0 stub.
static i32 invoke(swashm_Exec *, swashm_Func *, u64 *)
{
    return SWASHM_LIMIT;
}


// Status and traps

swashm_Str swashm_statusname(int status)
{
    switch (status) {
    case SWASHM_OK:          return swashm_str("ok");
    case SWASHM_MALFORMED:   return swashm_str("malformed module");
    case SWASHM_INVALID:     return swashm_str("invalid module");
    case SWASHM_LIMIT:       return swashm_str("implementation limit");
    case SWASHM_OOM:         return swashm_str("out of memory");
    case SWASHM_LINKERR:     return swashm_str("link error");
    case SWASHM_TRAP:        return swashm_str("trap");
    case SWASHM_EXCEPTION:   return swashm_str("uncaught exception");
    case SWASHM_EXHAUSTED:   return swashm_str("call stack exhausted");
    case SWASHM_OUTOFFUEL:   return swashm_str("out of fuel");
    case SWASHM_INTERRUPTED: return swashm_str("interrupted");
    case SWASHM_YIELDED:     return swashm_str("yielded");
    case SWASHM_BADCALL:     return swashm_str("bad call");
    }
    return swashm_str("unknown status");
}


// Loading (M1 reader)

swashm_Load swashm_load(swashm_Arena *perm, swashm_Arena scratch,
                        swashm_Str wasm, swashm_LoadConfig *config)
{
    swashm_LoadConfig conf = {};
    if (config) {
        conf = *config;
    }
    Arena p = {};                   // a null perm is an empty arena
    if (perm) {
        p = Arena{perm->beg, perm->end};
    }
    swashm_Load r = loadmodule(&p, Arena{scratch.beg, scratch.end}, wasm, conf);
    if (perm && r.status==SWASHM_OK) {
        perm->beg = p.beg;          // so a failed load leaves *perm as it
        perm->end = p.end;          //   was by construction
    }
    return r;
}


// Module introspection (M1 reader)

swashm_Size swashm_importcount(swashm_Module *)
{
    return 0;
}

swashm_Port swashm_importinfo(swashm_Module *, swashm_Size)
{
    return swashm_Port{};
}

swashm_Size swashm_exportcount(swashm_Module *)
{
    return 0;
}

swashm_Port swashm_exportinfo(swashm_Module *, swashm_Size)
{
    return swashm_Port{};
}

swashm_Size swashm_exportindex(swashm_Module *, swashm_Str)
{
    return -1;
}

swashm_Signature swashm_modulesig(swashm_Module *, swashm_Size)
{
    return swashm_Signature{};
}

swashm_Size swashm_customcount(swashm_Module *)
{
    return 0;
}

swashm_Custom swashm_customat(swashm_Module *, swashm_Size)
{
    return swashm_Custom{};
}


// Stores and execs (M2 embed)

swashm_Store *swashm_newstore(swashm_Arena *, swashm_Config *)
{
    return 0;
}

void swashm_release(swashm_Store *)
{
}

swashm_Exec *swashm_newexec(swashm_Store *, swashm_ExecConfig *)
{
    return 0;
}

void swashm_setfuel(swashm_Exec *, long long)
{
}

long long swashm_fuel(swashm_Exec *)
{
    return 0;
}

void swashm_interrupt(swashm_Exec *)
{
}


// Host functions (M2 embed)

swashm_FuncType *swashm_newfunctype(swashm_Store *, swashm_Type *, int,
                                    swashm_Type *, int)
{
    return 0;
}

swashm_Signature swashm_signature(swashm_FuncType *)
{
    return swashm_Signature{};
}

swashm_Type swashm_reftype(swashm_FuncType *, int)
{
    return 0;
}

swashm_Func *swashm_newfunc(swashm_Store *, swashm_FuncType *,
                            swashm_HostFunc, void *)
{
    return 0;
}

int swashm_trap(swashm_Call *, swashm_Str)
{
    return SWASHM_TRAP;
}

int swashm_charge(swashm_Call *, long long)
{
    return SWASHM_LIMIT;
}


// Host-made externs (M2 embed)

swashm_Memory *swashm_newmemory(swashm_Store *, swashm_ExternType *)
{
    return 0;
}

swashm_Table *swashm_newtable(swashm_Store *, swashm_ExternType *, swashm_Val)
{
    return 0;
}

swashm_Global *swashm_newglobal(swashm_Store *, swashm_ExternType *, swashm_Val)
{
    return 0;
}

swashm_Tag *swashm_newtag(swashm_Store *, swashm_FuncType *)
{
    return 0;
}


// Instantiation and linking (M2 embed)

swashm_Result swashm_instantiate(swashm_Exec *x, swashm_Module *m,
                                 swashm_Extern *imports, swashm_Size n)
{
    return instantiate(x, m, imports, n);
}

swashm_Linker *swashm_newlinker(swashm_Store *)
{
    return 0;
}

int swashm_define(swashm_Linker *, swashm_Str, swashm_Str, swashm_Extern)
{
    return SWASHM_LIMIT;
}

int swashm_defineinstance(swashm_Linker *, swashm_Str, swashm_Instance *)
{
    return SWASHM_LIMIT;
}

swashm_Result swashm_resolve(swashm_Linker *, swashm_Module *,
                             swashm_Extern *, swashm_Size)
{
    return stubresult();
}

int swashm_instancestate(swashm_Instance *)
{
    return SWASHM_FAILED;
}

swashm_Module *swashm_moduleof(swashm_Instance *)
{
    return 0;
}


// Exports and object access (M2 embed)

swashm_Extern swashm_export(swashm_Instance *, swashm_Str)
{
    return swashm_Extern{};
}

swashm_Extern swashm_exportat(swashm_Instance *, swashm_Size)
{
    return swashm_Extern{};
}

swashm_Memory *swashm_memoryof(swashm_Instance *, int)
{
    return 0;
}

swashm_ExternType swashm_externtype(swashm_Extern)
{
    return swashm_ExternType{};
}

swashm_FuncType *swashm_functypeof(swashm_Func *)
{
    return 0;
}

swashm_Str swashm_membytes(swashm_Memory *)
{
    return swashm_Str{};
}

long long swashm_memgrow(swashm_Memory *, unsigned long long)
{
    return -1;
}

swashm_Val swashm_globalget(swashm_Global *)
{
    return swashm_Val{};
}

int swashm_globalset(swashm_Global *, swashm_Val)
{
    return SWASHM_LIMIT;
}

unsigned long long swashm_tablesize(swashm_Table *)
{
    return 0;
}

swashm_Val swashm_tableget(swashm_Table *, unsigned long long)
{
    return swashm_Val{};
}

int swashm_tableset(swashm_Table *, unsigned long long, swashm_Val)
{
    return SWASHM_LIMIT;
}

long long swashm_tablegrow(swashm_Table *, unsigned long long, swashm_Val)
{
    return -1;
}


// Calls (M2 embed)

swashm_Result swashm_call(swashm_Exec *, swashm_Func *, swashm_Val *, int,
                          swashm_Val *, int)
{
    return stubresult();
}

swashm_Result swashm_callraw(swashm_Exec *, swashm_Func *,
                             unsigned long long *, int)
{
    return stubresult();
}

swashm_Result swashm_resume(swashm_Exec *)
{
    return stubresult();
}

void swashm_abandon(swashm_Exec *)
{
}


// Exceptions, 3.0 (M10)

unsigned long long swashm_newexn(swashm_Store *, swashm_Tag *, swashm_Val *,
                                 int)
{
    return 0;
}

int swashm_throw(swashm_Call *, unsigned long long)
{
    return SWASHM_BADCALL;
}

swashm_Tag *swashm_exntag(swashm_Store *, unsigned long long)
{
    return 0;
}

int swashm_exnargs(swashm_Store *, unsigned long long, swashm_Val *, int)
{
    return -1;
}


// Diagnostics (M2 embed)

swashm_Size swashm_backtrace(swashm_Exec *, swashm_Frame *, swashm_Size)
{
    return 0;
}
