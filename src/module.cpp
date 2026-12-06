// module.cpp: sections, imports, exports, limits, constant expressions,
// segments, names, custom sections (§5.1, §5.3)
//
// loadmodule is the whole of swashm_load past argument checks: it
// decodes every section into a swashm_Module in *perm, runs validfunc
// on each body, links every Code with linkcode once the code section is
// done, and runs the FP canary. On failure *perm is left unchanged.
// m->ndatas comes from the data count section, set before the code
// section so verify can bound data indexes; the data section must then
// match it. In SWASHM_TEST builds Loader.plain is testhooks.plain, and
// every load, failed or not, records its work in testwork. M0 stub:
// always SWASHM_LIMIT "not implemented". Owner: M1 reader.
//
// This is free and unencumbered software released into the public domain.

static swashm_Load loadmodule(Arena *, Arena, swashm_Str, swashm_LoadConfig)
{
    swashm_Load r = {};
    r.status  = SWASHM_LIMIT;
    r.func    = -1;
    r.message = cstr("not implemented");
    return r;
}
