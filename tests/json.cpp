// json.cpp: an arena JSON parser for the spec runner (TE §8)
//
// jsonparse reads one whole RFC 8259 document into a tree allocated from
// the arena, with counted strings throughout and no libc. A string
// without escapes points into the input; one with escapes is decoded
// into the arena, a surrogate pair joined into one UTF-8 sequence, so
// decoded strings may hold NUL. Each of these is an error, reported with
// its byte offset: invalid UTF-8 anywhere, a lone surrogate, a raw
// control byte in a string, nesting deeper than JSON_MAXDEPTH, a
// truncated document, and anything after it. A number keeps its text,
// and an integer that fits in i64 its value too; fractions and exponents
// parse but are not integers. Object members keep their order,
// duplicates included, and jsonget finds the first.
//
// The tree takes at most 80 bytes per input byte plus 128, success or
// failure: each node (72 bytes, with up to 8 of alignment) begins at a
// distinct input byte, and an escaped string's decoding buffer takes one
// byte per byte of its body. fuzz/fuzz_json.cpp sizes its arena from
// that. Recursion is bounded by the depth limit. Included by
// spectest.cpp after its base, and fuzzed by fuzz_json. Owner: M1 runner.
//
// This is free and unencumbered software released into the public domain.

enum : u8 {
    JSON_NULL = 1,
    JSON_FALSE,
    JSON_TRUE,
    JSON_NUMBER,
    JSON_STRING,
    JSON_ARRAY,
    JSON_OBJECT,
};

enum : i32 {
    JSON_MAXDEPTH = 64,             // nested arrays and objects
};

struct Json {
    Json *next;                     // the next element or member
    Json *child;                    // an array's or object's first
    Str   key;                      // a member's name
    Str   str;                      // a string's value, a number's text
    i64   num;                      // a number's value, when isint
    iz    len;                      // an array's or object's count
    u8    type;                     // JSON_*
    b32   isint;                    // a number that is an integer in i64
};
static_assert(sizeof(Json) <= 72, "the documented bound");

struct JsonResult {
    Json *root;                     // the document, or null on error
    Str   error;                    // what went wrong
    iz    offset;                   // and where, as a byte offset
};

struct JsonParser {
    Arena *a;
    Str    src;
    iz     off;
    Str    error;
    iz     erroff;
};

// Record the first error. Returns null for the caller to return.
static Json *jsonfail(JsonParser *p, iz off, Str msg)
{
    if (!p->error.data) {
        p->error  = msg;
        p->erroff = off;
    }
    return 0;
}

static void jsonspace(JsonParser *p)
{
    for (; p->off < p->src.len; p->off++) {
        u8 c = p->src[p->off];
        if (c!=' ' && c!='\t' && c!='\n' && c!='\r') {
            return;
        }
    }
}

// Length of the well-formed UTF-8 sequence at s[i] (RFC 3629: shortest
// form, no surrogates, at most U+10FFFF), or 0.
static iz utf8len(Str s, iz i)
{
    u8 c  = s[i];
    iz n  = 0;
    u8 lo = 0x80;                   // range of the second byte
    u8 hi = 0xbf;
    if (c < 0x80) {
        return 1;
    } else if (c>=0xc2 && c<=0xdf) {
        n = 2;
    } else if (c == 0xe0) {
        n = 3; lo = 0xa0;
    } else if (c>=0xe1 && c<=0xef) {
        n = 3; hi = c==0xed ? 0x9f : 0xbf;
    } else if (c == 0xf0) {
        n = 4; lo = 0x90;
    } else if (c>=0xf1 && c<=0xf3) {
        n = 4;
    } else if (c == 0xf4) {
        n = 4; hi = 0x8f;
    } else {
        return 0;
    }
    if (n > s.len-i) {
        return 0;
    }
    for (iz k = 1; k < n; k++) {
        u8 b = s[i+k];
        if (b<lo || b>hi) {
            return 0;
        }
        lo = 0x80;
        hi = 0xbf;
    }
    return n;
}

// The value of the four hex digits at s[i], or -1.
static i32 jsonhex4(Str s, iz i)
{
    if (s.len-i < 4) {
        return -1;
    }
    i32 r = 0;
    for (iz k = 0; k < 4; k++) {
        u8  c = s[i+k];
        i32 d = c>='0' && c<='9' ? c - '0'
              : c>='a' && c<='f' ? c - 'a' + 10
              : c>='A' && c<='F' ? c - 'A' + 10
              : -1;
        if (d < 0) {
            return -1;
        }
        r = r<<4 | d;
    }
    return r;
}

static iz jsonutf8(u8 *s, i32 c)
{
    if (c < 0x80) {
        s[0] = (u8)c;
        return 1;
    } else if (c < 0x800) {
        s[0] = (u8)(0xc0 | c>>6);
        s[1] = (u8)(0x80 | (c    & 63));
        return 2;
    } else if (c < 0x10000) {
        s[0] = (u8)(0xe0 | c>>12);
        s[1] = (u8)(0x80 | (c>>6 & 63));
        s[2] = (u8)(0x80 | (c    & 63));
        return 3;
    }
    s[0] = (u8)(0xf0 | c>>18);
    s[1] = (u8)(0x80 | (c>>12 & 63));
    s[2] = (u8)(0x80 | (c>>6  & 63));
    s[3] = (u8)(0x80 | (c     & 63));
    return 4;
}

// A string at its opening quote. On error p->error is set and the result
// is meaningless; a valid empty string has non-null data.
static Str jsonstring(JsonParser *p)
{
    Str s   = p->src;
    iz  beg = ++p->off;
    b32 esc = 0;
    for (;;) {
        if (p->off == s.len) {
            jsonfail(p, p->off, "unterminated string");
            return {};
        }
        u8 c = s[p->off];
        if (c == '"') {
            break;
        } else if (c < 0x20) {
            jsonfail(p, p->off, "control character in string");
            return {};
        } else if (c == '\\') {
            esc = 1;                // checked when decoding, below
            p->off += p->off+1<s.len ? 2 : 1;
            continue;
        }
        iz n = utf8len(s, p->off);
        if (!n) {
            jsonfail(p, p->off, "invalid UTF-8");
            return {};
        }
        p->off += n;
    }
    Str body = span(s.data+beg, s.data+p->off);
    p->off++;                       // the closing quote
    if (!esc) {
        return body;
    }

    // Never longer decoded: an escape of n bytes yields at most n.
    Str r  = {};
    r.data = allocbytes(p->a, body.len);
    for (iz i = 0; i < body.len;) {
        if (body[i] != '\\') {
            r.data[r.len++] = body[i++];
            continue;
        }
        iz at = beg + i;
        u8 c  = body[i+1];          // the scan above put one here
        i += 2;
        switch (c) {
        case '"':
        case '\\':
        case '/': r.data[r.len++] = c;    break;
        case 'b': r.data[r.len++] = '\b'; break;
        case 'f': r.data[r.len++] = '\f'; break;
        case 'n': r.data[r.len++] = '\n'; break;
        case 'r': r.data[r.len++] = '\r'; break;
        case 't': r.data[r.len++] = '\t'; break;
        case 'u': {
            i32 u = jsonhex4(body, i);
            if (u < 0) {
                jsonfail(p, at, "invalid \\u escape");
                return {};
            }
            i += 4;
            if (u>=0xdc00 && u<=0xdfff) {
                jsonfail(p, at, "lone surrogate");
                return {};
            } else if (u>=0xd800 && u<=0xdbff) {
                i32 lo = -1;
                if (body.len-i>=6 && body[i]=='\\' && body[i+1]=='u') {
                    lo = jsonhex4(body, i+2);
                }
                if (lo<0xdc00 || lo>0xdfff) {
                    jsonfail(p, at, "lone surrogate");
                    return {};
                }
                i += 6;
                u = 0x10000 + ((u - 0xd800)<<10) + (lo - 0xdc00);
            }
            r.len += jsonutf8(r.data+r.len, u);
        } break;
        default:
            jsonfail(p, at, "invalid escape");
            return {};
        }
    }
    p->a->beg = (byte *)(r.data + r.len);   // return the unused tail
    return r;
}

static b32 jsondigit(JsonParser *p)
{
    return p->off<p->src.len && p->src[p->off]>='0' && p->src[p->off]<='9';
}

static Json *jsonnumber(JsonParser *p)
{
    Str s   = p->src;
    iz  beg = p->off;
    b32 neg = s[p->off] == '-';
    p->off += neg;
    if (!jsondigit(p)) {
        return jsonfail(p, p->off, "invalid number");
    }

    u64 mag = 0;
    b32 big = 0;
    if (s[p->off] == '0') {
        p->off++;                   // a digit after it is trailing junk
    } else {
        for (; jsondigit(p); p->off++) {
            u32 d = s[p->off] - '0';
            if (mag > (~(u64)0 - d)/10) {
                big = 1;
            } else {
                mag = mag*10 + d;
            }
        }
    }

    b32 isint = 1;
    if (p->off<s.len && s[p->off]=='.') {
        isint = 0;
        p->off++;
        if (!jsondigit(p)) {
            return jsonfail(p, p->off, "invalid number");
        }
        while (jsondigit(p)) p->off++;
    }
    if (p->off<s.len && (s[p->off]=='e' || s[p->off]=='E')) {
        isint = 0;
        p->off++;
        if (p->off<s.len && (s[p->off]=='+' || s[p->off]=='-')) {
            p->off++;
        }
        if (!jsondigit(p)) {
            return jsonfail(p, p->off, "invalid number");
        }
        while (jsondigit(p)) p->off++;
    }

    Json *j = alloc<Json>(p->a);
    j->type = JSON_NUMBER;
    j->str  = span(s.data+beg, s.data+p->off);
    u64 max = ((u64)1<<63) - !neg;
    if (isint && !big && mag<=max) {
        j->isint = 1;
        j->num   = (i64)(neg ? 0-mag : mag);
    }
    return j;
}

static Json *jsonliteral(JsonParser *p, Str word, u8 type)
{
    Str s    = p->src;
    Str have = span(s.data+p->off, s.data+s.len);
    if (have.len<word.len || !(takehead(have, word.len) == word)) {
        return jsonfail(p, p->off, "invalid literal");
    }
    p->off += word.len;
    Json *j = alloc<Json>(p->a);
    j->type = type;
    return j;
}

static Json *jsonvalue(JsonParser *, i32 depth);

static Json *jsonarray(JsonParser *p, i32 depth)
{
    if (depth > JSON_MAXDEPTH) {
        return jsonfail(p, p->off, "nesting too deep");
    }
    Json *j = alloc<Json>(p->a);
    j->type = JSON_ARRAY;
    p->off++;
    jsonspace(p);
    if (p->off<p->src.len && p->src[p->off]==']') {
        p->off++;
        return j;
    }
    for (Json **tail = &j->child;;) {
        Json *e = jsonvalue(p, depth);
        if (!e) {
            return 0;
        }
        *tail = e;
        tail  = &e->next;
        j->len++;
        jsonspace(p);
        if (p->off == p->src.len) {
            return jsonfail(p, p->off, "unexpected end of input");
        }
        u8 c = p->src[p->off++];
        if (c == ']') {
            return j;
        } else if (c != ',') {
            return jsonfail(p, p->off-1, "expected ',' or ']'");
        }
    }
}

static Json *jsonobject(JsonParser *p, i32 depth)
{
    if (depth > JSON_MAXDEPTH) {
        return jsonfail(p, p->off, "nesting too deep");
    }
    Json *j = alloc<Json>(p->a);
    j->type = JSON_OBJECT;
    p->off++;
    jsonspace(p);
    if (p->off<p->src.len && p->src[p->off]=='}') {
        p->off++;
        return j;
    }
    for (Json **tail = &j->child;;) {
        if (p->off == p->src.len) {
            return jsonfail(p, p->off, "unexpected end of input");
        } else if (p->src[p->off] != '"') {
            return jsonfail(p, p->off, "expected a string key");
        }
        Str key = jsonstring(p);
        if (p->error.data) {
            return 0;
        }
        jsonspace(p);
        if (p->off == p->src.len) {
            return jsonfail(p, p->off, "unexpected end of input");
        } else if (p->src[p->off] != ':') {
            return jsonfail(p, p->off, "expected ':'");
        }
        p->off++;
        Json *e = jsonvalue(p, depth);
        if (!e) {
            return 0;
        }
        e->key = key;
        *tail  = e;
        tail   = &e->next;
        j->len++;
        jsonspace(p);
        if (p->off == p->src.len) {
            return jsonfail(p, p->off, "unexpected end of input");
        }
        u8 c = p->src[p->off++];
        if (c == '}') {
            return j;
        } else if (c != ',') {
            return jsonfail(p, p->off-1, "expected ',' or '}'");
        }
        jsonspace(p);
    }
}

static Json *jsonvalue(JsonParser *p, i32 depth)
{
    jsonspace(p);
    if (p->off == p->src.len) {
        return jsonfail(p, p->off, "unexpected end of input");
    }
    u8 c = p->src[p->off];
    switch (c) {
    case '[': return jsonarray(p, depth+1);
    case '{': return jsonobject(p, depth+1);
    case 't': return jsonliteral(p, "true",  JSON_TRUE);
    case 'f': return jsonliteral(p, "false", JSON_FALSE);
    case 'n': return jsonliteral(p, "null",  JSON_NULL);
    case '"': {
        Str s = jsonstring(p);
        if (p->error.data) {
            return 0;
        }
        Json *j = alloc<Json>(p->a);
        j->type = JSON_STRING;
        j->str  = s;
        return j;
    }
    }
    if (c=='-' || (c>='0' && c<='9')) {
        return jsonnumber(p);
    }
    return jsonfail(p, p->off, "unexpected character");
}

static JsonResult jsonparse(Arena *a, Str src)
{
    JsonParser p = {};
    p.a   = a;
    p.src = src;
    Json *root = jsonvalue(&p, 0);
    if (root) {
        jsonspace(&p);
        if (p.off < src.len) {
            root = jsonfail(&p, p.off, "trailing characters");
        }
    }
    JsonResult r = {};
    r.root   = root;
    r.error  = p.error;
    r.offset = p.erroff;
    return r;
}

// The first member of obj named key, or null, also when obj is null or
// not an object.
static Json *jsonget(Json *obj, Str key)
{
    if (!obj || obj->type!=JSON_OBJECT) {
        return 0;
    }
    for (Json *m = obj->child; m; m = m->next) {
        if (m->key == key) {
            return m;
        }
    }
    return 0;
}
