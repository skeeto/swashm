// types.cpp: value types, defined types, rec groups, the canonical
// registry (§4.1-§4.3)
//
// M0 stubs: vtsub knows only identity and VT_BOT, the type section
// fails with SWASHM_LIMIT "not implemented", the registry is empty and
// accepts nothing, and no canonical type converts. Owner: M1 reader,
// then M9 types.
//
// This is free and unencumbered software released into the public domain.

// Is a a subtype of b (§4.1)?
static b32 vtsub(swashm_Module *, ValType a, ValType b)
{
    return a==b || a==VT_BOT;
}

// Decode and canonicalize the type section (§4.2): 1 on success, 0 with
// the error in ld->err.
static i32 typegroups(Loader *ld, Reader *)
{
    fail(&ld->err, SWASHM_LIMIT, "not implemented");
    return 0;
}

// Find a module's rec group in the store's registry, charging probes to
// *budget. Read-only: 0 if absent.
static CanonType *canonfind(swashm_Store *, swashm_Module *, i32, i64 *)
{
    return 0;
}

// An upper bound on the region bytes canonadd takes for all of a
// module's rec groups (§8.1).
static iz canonbytes(swashm_Store *, swashm_Module *)
{
    return 0;
}

// Add a module's rec group to the registry, its space already sized
// (§8.1), so it cannot fail. Unreachable before M2's instantiate.
static CanonType *canonadd(swashm_Store *, swashm_Module *, i32, CanonType **)
{
    affirm(0);
    return 0;
}

// Intern a host function type (swashm_newfunctype): 0 if it can't be.
static CanonType *canonhost(swashm_Store *, swashm_Type *, i32,
                            swashm_Type *, i32)
{
    return 0;
}

// A canonical value type, outside any rec group, as a swashm_Type.
static swashm_Type cvpublic(u64)
{
    return 0;
}

// A host's swashm_Type as a canonical value type, 0 if not valid here.
static u64 cvcheck(swashm_Store *, swashm_Type)
{
    return 0;
}

// A module's value type as a canonical one, through inst->types.
static u64 cvfromvt(ValType, CanonType **)
{
    return 0;
}
