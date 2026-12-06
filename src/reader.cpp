// reader.cpp: the Reader: bounded sub-readers, LEB128, UTF-8 names (§5.2)
//
// Every reader records its first error in *r->err and returns zeros
// after it, so callers check once per instruction or item. fail and
// failat are complete; the readers are M0 stubs that fail with
// SWASHM_LIMIT "not implemented". Owner: M1 reader.
//
// This is free and unencumbered software released into the public domain.

// Record an error at a byte offset into the input, -1 for none, unless
// one is set already. The message is static.
static i32 failat(Err *err, iz offset, i32 status, char const *msg)
{
    if (!err->status) {
        err->status  = status;
        err->offset  = offset;
        err->message = cstr(msg);
    }
    return 0;
}

static i32 fail(Err *err, i32 status, char const *msg)
{
    return failat(err, -1, status, msg);
}

// Record an error at a position in the input, then end the reader so
// every loop over it terminates.
static i32 failat(Reader *r, u8 *at, i32 status, char const *msg)
{
    failat(r->err, at - r->base, status, msg);
    r->beg = r->end;
    return 0;
}

static i32 fail(Reader *r, i32 status, char const *msg)
{
    return failat(r, r->beg, status, msg);
}

static u32 readu32(Reader *r)
{
    return fail(r, SWASHM_LIMIT, "not implemented");
}

static i32 reads32(Reader *r)
{
    return fail(r, SWASHM_LIMIT, "not implemented");
}

static i64 reads33(Reader *r)
{
    return fail(r, SWASHM_LIMIT, "not implemented");
}

static i64 reads64(Reader *r)
{
    return fail(r, SWASHM_LIMIT, "not implemented");
}

static u64 readu64(Reader *r)
{
    return fail(r, SWASHM_LIMIT, "not implemented");
}

static u8 readbyte(Reader *r)
{
    fail(r, SWASHM_LIMIT, "not implemented");
    return 0;
}

static u8 *readbytes(Reader *r, i32)
{
    fail(r, SWASHM_LIMIT, "not implemented");
    return 0;
}

static Reader readsub(Reader *r, u32)
{
    fail(r, SWASHM_LIMIT, "not implemented");
    return Reader{r->end, r->end, r->base, r->err};
}

static swashm_Str readname(Reader *r)
{
    fail(r, SWASHM_LIMIT, "not implemented");
    return swashm_Str{};
}
