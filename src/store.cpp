// store.cpp: stores, execs, functions, memories, tables, globals, tags;
// growth and host reference checks (§3.3, §3.5, §3.6, §4.7)
//
// M0 stubs: growth refuses and no word is a valid funcref. Owner: M2
// embed.
//
// This is free and unencumbered software released into the public domain.

// Grow a memory by pages: the old size in pages, or -1. Allocation only:
// the MEMGROW handler has checked the limits and charged (§6.6), so this
// repeats the check as a backstop and never charges. Likewise tablegrow.
static i64 memgrow(swashm_Store *, swashm_Memory *, u64)
{
    return -1;
}

// Grow a table by n elements set to init: the old size, or -1.
static i64 tablegrow(swashm_Store *, swashm_Table *, u64, u64)
{
    return -1;
}

// Is w a valid funcref word in this store (§4.7)?
static b32 funcword(swashm_Store *, u64)
{
    return 0;
}
