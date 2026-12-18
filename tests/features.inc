// features.inc: the features each spec file needs, and those that work
//
// Data for spectest.cpp (§9.2). A file runs only if every feature it
// needs is in SPEC_RUNS, or under --load in SPEC_LOADS; otherwise it
// exits 77, which CTest reports as Skipped. The milestone that makes a
// feature load or run adds its bit here.
//
// A file needs the union of the rows of its level that match its suite
// path: "" matches every file, "dir/" every file in that subdirectory,
// and "stem" or "dir/stem" one file. The suite path is the JSON file's
// stem, prefixed with its directory when the level has a "dir/" row for
// it (spectest.cpp: suitepath), so a tree may be converted anywhere.
// The 3.0 rows are TE Appendix B's "needs" column; "binary" needs the
// 3.0 binary changes, taken as all of them. Appendix B missed two files
// whose counts did not change: binary-leb128 and memory read limits as
// u64 LEBs (TE §5.6), so without MEMORY64 they get 2.0's message for an
// over-long LEB, and memory a malformed for its invalid "memory size",
// failing --strict-text and --strict-swaps. align needs MEMORY64 too:
// its "offset out of range" cases have u64 offsets (§11.4). tests/wast's
// 3.0 scripts (runner: --level 3.0) have rows here too, by stem: mem64
// and multimem (M7), relaxed and relaxedcanon (M8), and the directory
// types/ (M9: rec groups, subtyping and non-defaultable locals,
// converted by wasm-tools), and eh/ (M10: swashm's own exception
// scripts, converted by wasm-tools, needing EXCEPTIONS, which joins
// SPEC_LOADS and SPEC_RUNS with the M10 library at integration, and
// FUNCREFS, TAILCALL and SIMD, which they throw across and carry).
// M10: exceptions/try_table needs TAILCALL too (return_call and
// return_call_indirect in its try_table bodies); exceptions/ needs
// FUNCREFS only through EXCEPTIONS, which brings it.
// M9 (§9.2): type-canon and type-equivalence need FUNCREFS; type-rec
// defines struct types in 27 of its 42 rec groups and ref_null uses
// anyref, so both need GC; annotations, which wasm-tools converts (its
// 64 text modules skipped), needs nothing more. FUNCREFS joined
// SPEC_LOADS and SPEC_RUNS with the M9 library (the integration merge).
// M11: gc/ is spec3's 17 GC files and tests/wast/gc/, swashm's own
// GC scripts (converted by wasm-tools), whose rows by stem add what
// they also use: v128 fields (fuel, storage), return_call (midcall)
// and exnref (exn).
// Owner: M1 runner; M7 memv adds the M7 bits, M8 relaxed the M8 bit and
// rows; M9 tests the M9 rows; M10 tests the M10 rows; M11 tests the
// M11 rows.
//
// This is free and unencumbered software released into the public domain.

enum : u32 {
    // M1: decoding and validation of 2.0; M6: tail calls, extended
    // constants; M7: multi-memory, memory64; M8: relaxed SIMD; M9: typed
    // function references; M10: exceptions; M11: GC
    SPEC_LOADS = SWASHM_F_V2 | SWASHM_F_TAILCALL | SWASHM_F_EXTCONST |
                 SWASHM_F_MULTIMEMORY | SWASHM_F_MEMORY64 |
                 SWASHM_F_RELAXEDSIMD | SWASHM_F_FUNCREFS |
                 SWASHM_F_EXCEPTIONS | SWASHM_F_GC,
    // M2: MVP | POSTMVP; M3: SIMD; M6-M10: as for loads
    SPEC_RUNS  = SWASHM_F_V2 | SWASHM_F_TAILCALL | SWASHM_F_EXTCONST |
                 SWASHM_F_MULTIMEMORY | SWASHM_F_MEMORY64 |
                 SWASHM_F_RELAXEDSIMD | SWASHM_F_FUNCREFS |
                 SWASHM_F_EXCEPTIONS | SWASHM_F_GC,
};

static SpecNeed specneeds[] = {
    // 2.0: 90 files without SIMD, and 58 SIMD files under simd/
    {20, "",                        SWASHM_F_MVP | SWASHM_F_POSTMVP},
    {20, "simd/",                   SWASHM_F_SIMD},

    // 3.0: every file needs MVP | POSTMVP (M6), and the rows below more
    {30, "",                        SWASHM_F_MVP | SWASHM_F_POSTMVP},
    {30, "bulk-memory/",            0},
    {30, "exceptions/",             SWASHM_F_EXCEPTIONS},
    {30, "exceptions/try_table",    SWASHM_F_TAILCALL},
    {30, "gc/",                     SWASHM_F_GC},
    {30, "gc/exn",                  SWASHM_F_EXCEPTIONS},
    {30, "gc/fuel",                 SWASHM_F_SIMD},
    {30, "gc/midcall",              SWASHM_F_TAILCALL},
    {30, "gc/storage",              SWASHM_F_SIMD},
    {30, "memory64/",               SWASHM_F_MEMORY64},
    {30, "multi-memory/",           SWASHM_F_MULTIMEMORY},
    {30, "relaxed-simd/",           SWASHM_F_RELAXEDSIMD | SWASHM_F_SIMD},
    {30, "simd/",                   SWASHM_F_SIMD},
    {30, "simd/simd_memory-multi",  SWASHM_F_MULTIMEMORY},
    {30, "types/",                  SWASHM_F_FUNCREFS},
    {30, "eh/",                     SWASHM_F_EXCEPTIONS | SWASHM_F_FUNCREFS |
                                    SWASHM_F_TAILCALL | SWASHM_F_SIMD},
    {30, "align",                   SWASHM_F_MULTIMEMORY | SWASHM_F_MEMORY64},
    {30, "binary",                  SWASHM_F_V3},
    {30, "binary-leb128",           SWASHM_F_MEMORY64},
    {30, "br_if",                   SWASHM_F_FUNCREFS},
    {30, "br_on_non_null",          SWASHM_F_FUNCREFS},
    {30, "br_on_null",              SWASHM_F_FUNCREFS},
    {30, "br_table",                SWASHM_F_FUNCREFS},
    {30, "bulk-memory/table-sub",   SWASHM_F_FUNCREFS},
    {30, "call_ref",                SWASHM_F_FUNCREFS},
    {30, "data",                    SWASHM_F_EXTCONST},
    {30, "elem",                    SWASHM_F_FUNCREFS | SWASHM_F_EXTCONST},
    {30, "exports",                 SWASHM_F_EXCEPTIONS},
    {30, "func",                    SWASHM_F_FUNCREFS},
    {30, "global",                  SWASHM_F_EXTCONST},
    {30, "imports",                 SWASHM_F_EXCEPTIONS},
    {30, "instance",                SWASHM_F_EXCEPTIONS | SWASHM_F_MULTIMEMORY},
    {30, "linking",                 SWASHM_F_FUNCREFS},
    {30, "local_init",              SWASHM_F_FUNCREFS},
    {30, "local_tee",               SWASHM_F_FUNCREFS},
    {30, "memory",                  SWASHM_F_MEMORY64},
    {30, "mem64",                   SWASHM_F_MEMORY64 | SWASHM_F_MULTIMEMORY |
                                    SWASHM_F_SIMD | SWASHM_F_TAILCALL},
    {30, "multimem",                SWASHM_F_MULTIMEMORY | SWASHM_F_MEMORY64},
    {30, "ref",                     SWASHM_F_FUNCREFS},
    {30, "relaxed",                 SWASHM_F_RELAXEDSIMD | SWASHM_F_SIMD},
    {30, "relaxedcanon",            SWASHM_F_RELAXEDSIMD | SWASHM_F_SIMD},
    {30, "ref_as_non_null",         SWASHM_F_FUNCREFS},
    {30, "ref_null",                SWASHM_F_FUNCREFS | SWASHM_F_GC},
    {30, "ref_is_null",             SWASHM_F_FUNCREFS},
    {30, "return_call",             SWASHM_F_TAILCALL},
    {30, "return_call_indirect",    SWASHM_F_TAILCALL},
    {30, "return_call_ref",         SWASHM_F_TAILCALL | SWASHM_F_FUNCREFS},
    {30, "select",                  SWASHM_F_FUNCREFS},
    {30, "table",                   SWASHM_F_FUNCREFS},
    {30, "type-canon",              SWASHM_F_FUNCREFS},
    {30, "type-equivalence",        SWASHM_F_FUNCREFS},
    {30, "type-rec",                SWASHM_F_FUNCREFS | SWASHM_F_GC},
    {30, "unreached-invalid",       SWASHM_F_FUNCREFS},
    {30, "unreached-valid",         SWASHM_F_FUNCREFS},
};
