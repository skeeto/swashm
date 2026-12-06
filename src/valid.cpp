// valid.cpp: the per-function loop: decode and validate each
// instruction, then call its translator hook (§5.4, §5.5)
//
// The validator owns the operand and control stacks in Xlat, and calls
// the hooks with the timing defs.cpp states. M0 stubs: every body fails
// with SWASHM_LIMIT "not implemented". Owner: M1 valid.
//
// This is free and unencumbered software released into the public domain.

// Validate and translate one code section entry, after its size.
static void validfunc(Loader *, i32, Reader *body, Code *)
{
    fail(body, SWASHM_LIMIT, "not implemented");
}

// For valid_simd.cpp: check a fixed-signature row's operands and set up
// its hook. Returns whether the hook may run.
static b32 vbegin(Xlat *x, i32)
{
    fail(x->err, SWASHM_LIMIT, "not implemented");
    return 0;
}

// For valid_simd.cpp: pop a row's operands and push its result.
static void vdone(Xlat *, i32)
{
}

// For valid_simd.cpp: read and check a memarg.
static Memarg vmemarg(Xlat *, Reader *r, i32)
{
    fail(r, SWASHM_LIMIT, "not implemented");
    return Memarg{};
}
