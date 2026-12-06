// instance.cpp: linking, instantiation, segments, start (§8)
//
// M0 stub: SWASHM_LIMIT "not implemented", with nothing created or
// changed. Owner: M2 embed.
//
// This is free and unencumbered software released into the public domain.

static swashm_Result instantiate(swashm_Exec *, swashm_Module *,
                                 swashm_Extern *, iz)
{
    swashm_Result r = {};
    r.status  = SWASHM_LIMIT;
    r.import  = -1;
    r.message = cstr("not implemented");
    return r;
}
