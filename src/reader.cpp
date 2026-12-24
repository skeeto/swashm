// reader.cpp: the Reader: bounded sub-readers, LEB128, UTF-8 names (§5.2)
//
// Every reader records its first error in *r->err and returns zeros
// after it, so callers check once per instruction or item. A reader
// called once an error is set, by anyone sharing the Err, returns zeros
// at once with r->beg = r->end, so every loop over it ends.
//
// Integers are strict LEB128, decoded as the reference does (BV §1.2).
// On the byte at the maximum length, value bits beyond the type's width
// that are not zero (unsigned) or copies of the sign bit (signed) are
// "integer too large", reported at that byte; a continuation bit there
// is "integer representation too long", reported just past it. The
// first check comes first, as in decode.ml. Reading past r->end is
// "unexpected end of section or function", reported at r->end. No reader
// ever reads past r->end, whatever the input. Owner: M1 reader.
//
// This is free and unencumbered software released into the public domain.

// A static message as a Str. Unlike cstr, the bounded loop is not an
// idiom the optimizer turns into a strlen call, so it is safe on
// messages that are not constant at the call (messages are short).
static swashm_Str msgstr(char const *msg)
{
    swashm_Str r = {(u8 *)msg, 0};
    if (msg) {
        for (; r.len<1024 && msg[r.len]; r.len++) {}
    }
    return r;
}

// Record an error at a byte offset into the input, -1 for none, unless
// one is set already. The message is static.
static i32 failat(Err *err, iz offset, i32 status, char const *msg)
{
    if (!err->status) {
        err->status  = status;
        err->offset  = offset;
        err->message = msgstr(msg);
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

// The input ran out.
static i32 readeof(Reader *r)
{
    return failat(r, r->end, SWASHM_MALFORMED,
                  "unexpected end of section or function");
}

// Has anyone recorded an error? Then the reader ends.
static b32 readstopped(Reader *r)
{
    if (r->err->status) {
        r->beg = r->end;
        return 1;
    }
    return 0;
}

// An unsigned LEB128 of at most bits bits, 1 to 64.
static u64 readuleb(Reader *r, i32 bits)
{
    if (readstopped(r)) {
        return 0;
    }
    u64 v = 0;
    for (i32 shift = 0;; shift += 7) {
        if (r->beg == r->end) {
            return readeof(r);
        }
        u8 *at = r->beg;
        u32 b  = *r->beg++;
        i32 left = bits - shift;            // value bits from this byte on
        if (left < 7) {                     // the last byte allowed
            if ((b & 0x7f) >> left) {
                return failat(r, at, SWASHM_MALFORMED, "integer too large");
            }
            if (b & 0x80) {
                return failat(r, r->beg, SWASHM_MALFORMED,
                              "integer representation too long");
            }
        }
        v |= (u64)(b & 0x7f) << shift;
        if (!(b & 0x80)) {
            return v;
        }
    }
}

// A signed LEB128 of at most bits bits, 2 to 64, sign-extended.
static i64 readsleb(Reader *r, i32 bits)
{
    if (readstopped(r)) {
        return 0;
    }
    u64 v = 0;
    for (i32 shift = 0;; shift += 7) {
        if (r->beg == r->end) {
            return readeof(r);
        }
        u8 *at = r->beg;
        u32 b  = *r->beg++;
        i32 left = bits - shift;
        if (left < 7) {
            u32 mask = ~0u<<(left - 1) & 0x7f;  // the sign bit and above
            if ((b & mask) && (b & mask)!=mask) {
                return failat(r, at, SWASHM_MALFORMED, "integer too large");
            }
            if (b & 0x80) {
                return failat(r, r->beg, SWASHM_MALFORMED,
                              "integer representation too long");
            }
        }
        v |= (u64)(b & 0x7f) << shift;
        if (!(b & 0x80)) {
            shift += 7;
            if (shift<64 && (b & 0x40)) {
                v |= ~0ull << shift;
            }
            return (i64)v;
        }
    }
}

static u32 readu32(Reader *r)
{
    return (u32)readuleb(r, 32);
}

// readu32 for a delta of an offset map, usually a byte: GCC leaves
// readuleb out of line, which takes four times as long here.
static u32 readdelta(Reader *r)
{
    return r->beg<r->end && *r->beg<0x80 ? *r->beg++ : readu32(r);
}

static i32 reads32(Reader *r)
{
    return (i32)(u32)readsleb(r, 32);
}

// Block types: an s33, so a type index may reach 2^32 - 1.
static i64 reads33(Reader *r)
{
    return readsleb(r, 33);
}

static i64 reads64(Reader *r)
{
    return readsleb(r, 64);
}

static u64 readu64(Reader *r)
{
    return readuleb(r, 64);
}

static u8 readbyte(Reader *r)
{
    if (readstopped(r)) {
        return 0;
    }
    if (r->beg == r->end) {
        readeof(r);
        return 0;
    }
    return *r->beg++;
}

// The next len raw bytes, or 0 if fewer remain.
static u8 *readbytes(Reader *r, i32 len)
{
    if (readstopped(r)) {
        return 0;
    }
    if (len<0 || len>r->end-r->beg) {
        readeof(r);
        return 0;
    }
    u8 *p = r->beg;
    r->beg += len;
    return p;
}

// A reader over the next len bytes, which r skips. Empty if they are not
// all there, with the error recorded.
static Reader readsub(Reader *r, u32 len)
{
    Reader sub = {r->end, r->end, r->base, r->err};
    if (readstopped(r)) {
        return sub;
    }
    if (len > (uz)(r->end - r->beg)) {
        readeof(r);
        return sub;
    }
    sub.beg = r->beg;
    sub.end = r->beg + len;
    r->beg  = sub.end;
    return sub;
}

// Is s well-formed UTF-8, as the reference's Utf8.decode requires (BV
// §1.4)? Shortest forms only, no surrogates, nothing past U+10FFFF.
static b32 utf8ok(u8 *s, iz len)
{
    for (iz i = 0; i < len;) {
        u32 b = s[i];
        if (b < 0x80) {
            i++;
            continue;
        }
        i32 n   = 0;
        u32 cp  = 0;
        u32 min = 0;
        if (b < 0xc0) {
            return 0;                       // a bare continuation byte
        } else if (b < 0xe0) {
            n = 1;  cp = b & 0x1f;  min = 0x80;
        } else if (b < 0xf0) {
            n = 2;  cp = b & 0x0f;  min = 0x800;
        } else if (b < 0xf8) {
            n = 3;  cp = b & 0x07;  min = 0x10000;
        } else {
            return 0;
        }
        if (n > len-i-1) {
            return 0;                       // truncated
        }
        for (i32 k = 1; k <= n; k++) {
            u32 c = s[i+k];
            if ((c & 0xc0) != 0x80) {
                return 0;
            }
            cp = cp<<6 | (c & 0x3f);
        }
        if (cp<min || (cp>=0xd800 && cp<0xe000) || cp>=0x110000) {
            return 0;
        }
        i += 1 + n;
    }
    return 1;
}

// A name: a u32 length, then that many bytes of strict UTF-8, borrowed
// from the input. As the reference's len32, a length beyond the rest of
// the reader, counted from the length's first byte, is "length out of
// bounds". Errors leave the result empty.
static swashm_Str readname(Reader *r)
{
    swashm_Str s  = {};
    u8        *at = r->beg;
    u32        len = readu32(r);
    if (r->err->status) {
        return s;
    }
    if (len > (uz)(r->end - at)) {
        failat(r, at, SWASHM_MALFORMED, "length out of bounds");
        return s;
    }
    u8 *p = readbytes(r, (i32)len);
    if (!p) {
        return s;
    }
    if (!utf8ok(p, len)) {
        failat(r, at, SWASHM_MALFORMED, "malformed UTF-8 encoding");
        return s;
    }
    s.data = p;
    s.len  = len;
    return s;
}
