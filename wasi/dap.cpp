// dap.cpp: swashm-wasi --dap, a debug adapter at the level of Wasm
//
// The Debug Adapter Protocol (DAP) on the standard streams: messages of
// a Content-Length header and a JSON body, for one program a session.
// The program loads with SWASHM_LOAD_DEBUG, and its source is a listing
// of its code, one instruction per line, which breakpoints, frames and
// steps address; disassemble gives the same text by instruction. The
// session: initialize, then launch, which loads the program, answers
// and sends initialized; the breakpoint requests; configurationDone,
// which runs it. A stop (stopped) is at an instruction: a breakpoint (a
// line of the listing, a function's first instruction, or an
// instruction by its offset), a step (into, over or out: next, stepIn,
// stepOut, at instruction granularity whatever is asked), a pause, the
// entry (stopOnEntry), or an exception, as the filters of
// setExceptionBreakpoints choose: a trap ("trap", with stack exhaustion
// and a failed allocation), an exception thrown ("throw", any;
// "uncaught", one no handler in this call awaits) and running out of
// fuel ("fuel"), where evaluate can refuel. Stopped, the views:
// stackTrace (frames, their offsets as instructionPointerReference),
// scopes and variables (each Wasm frame's locals and operand stack, the
// instance's globals and memories, and the fuel), readMemory ("mem0",
// "mem1", ...), exceptionInfo, and evaluate: "fuel", "fuel = N" and
// "fuel += N". The guest's stdout and stderr become output events,
// invalid UTF-8 as U+FFFD; its stdin is launch's file, or empty. At the
// end, exited and terminated. Debugging only observes: no request
// changes the program, but for the fuel.
//
// Two threads. A reader thread only reads the input into a mailbox,
// under the platform's lock, and pauses the program (swashm_debugpause)
// when bytes come while it runs. The program's thread does the rest: it
// frames and parses messages, answers them, and writes every message.
// While the program runs, new input pauses it at its next site, where
// requests are answered in order, and it goes on, unless one was pause
// or disconnect, up to the first that needs a stopped program (a view
// but evaluate, which reads or sets the fuel at any event; a step;
// continue): that one waits for the next stop, and those after it with
// it, unless a pause comes after it with no continue or step between,
// which makes that stop at once. So a script piped in plays the same
// way every time. A request that comes during a long host call
// (poll_oneoff) waits for its return. Fuel that runs out in a host
// call's own charge, which the library makes no event, stops it there
// too, outside the hook, its exec suspended, with the same views (onfuel).
// Under noDebug, with no sites, the program runs in slices of fuel
// (start()'s onslice), and requests are answered between them: those
// that need a stop are refused, since none comes. A failed write means
// the client is gone, and the program is aborted.
//
// Memory: every buffer is a fixed block but the listing's, which is
// measured first. Input is bounded (MSGMAX), so its parse is; names are
// shown cut short (SHOWMAX), so are signatures (SIGMAX), lists (LISTMAX)
// and disassembly's text, so the listing is linear in the program and
// replies fit the send arena, and one that still doesn't is refused as
// too large rather than sent.
//
// Included by wasi.cpp after start(), before run().
//
// This is free and unencumbered software released into the public domain.


// JSON: tests/json.cpp's parser, copied (house style: no shared headers)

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

struct JsonParser {
    Arena *a;
    Str    src;
    iz     off;
    Str    error;
    iz     erroff;
};

static Str jspan(u8 *beg, u8 *end)
{
    return {beg, end - beg};
}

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
static iz utf8seq(Str s, iz i)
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
        iz n = utf8seq(s, p->off);
        if (!n) {
            jsonfail(p, p->off, "invalid UTF-8");
            return {};
        }
        p->off += n;
    }
    Str body = jspan(s.data+beg, s.data+p->off);
    p->off++;                       // the closing quote
    if (!esc) {
        return body;
    }

    // Never longer decoded: an escape of n bytes yields at most n.
    Str r  = {};
    r.data = alloc<u8>(p->a, body.len);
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
    j->str  = jspan(s.data+beg, s.data+p->off);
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
    Str have = jspan(s.data+p->off, s.data+s.len);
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

// A whole document, or null.
static Json *jsonparse(Arena *a, Str src)
{
    JsonParser p = {};
    p.a   = a;
    p.src = src;
    Json *root = jsonvalue(&p, 0);
    if (root) {
        jsonspace(&p);
        if (p.off < src.len) {
            root = 0;
        }
    }
    return root;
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

// A member's string, or null data.
static Str jsonstr(Json *obj, Str key)
{
    Json *j = jsonget(obj, key);
    return j && j->type==JSON_STRING ? j->str : Str{};
}

// A member's integer, or def.
static i64 jsonint(Json *obj, Str key, i64 def)
{
    Json *j = jsonget(obj, key);
    return j && j->type==JSON_NUMBER && j->isint ? j->num : def;
}

static b32 jsonbool(Json *obj, Str key, b32 def)
{
    Json *j = jsonget(obj, key);
    return !j ? def : j->type==JSON_TRUE ? 1 : j->type==JSON_FALSE ? 0 : def;
}


// Output: text growing in one arena, and JSON written into it

struct Out {
    u8    *data;
    iz     len;
    iz     cap;
    Arena *a;                       // to grow in, or 0: fixed
    b32    measure;                 // only count len, writing nothing
    b32    full;                    // it couldn't grow: the rest dropped
    i32    depth;
    b32    key;                     // a key precedes the next value
    u8     comma[JSON_MAXDEPTH];    // a value precedes, at each depth
};

static Out *newout(Arena *a, iz cap)
{
    Out *o  = alloc<Out>(a);
    o->a    = a;
    o->cap  = cap;
    o->data = alloc<u8>(a, cap);
    return o;
}

// Append s. Grows by doubling, in place while it's the arena's last
// allocation, and to what's left there before giving up: full, and
// writing nothing more. A measuring Out counts, up to a cap.
static void put(Out *o, Str s)
{
    if (o->measure) {
        iz max = (iz)((uz)-1 >> 2);
        o->len = s.len>max-o->len ? max : o->len+s.len;
        return;
    } else if (o->full) {
        return;
    } else if (s.len > o->cap-o->len) {
        iz need = o->len + s.len;
        iz cap  = o->cap ? o->cap : 1;
        while (cap < need) {
            cap = cap>(iz)((uz)-1 >> 2) ? need : cap*2;
        }
        Arena *a = o->a;
        if (!a) {
            o->full = 1;
            return;
        } else if ((byte *)(o->data+o->cap) == a->beg) {
            iz room = a->end - a->beg;
            iz more = cap-o->cap<room ? cap-o->cap : need-o->cap;
            if (more >= room) {     // alloc's rule: room to spare
                o->full = 1;
                return;
            }
            alloc<u8>(a, more);     // contiguous: u8 needs no padding
            o->cap += more;
        } else if (fits<u8>(a, cap)) {
            u8 *data = alloc<u8>(a, cap);
            copybytes(data, o->data, o->len);
            o->data = data;
            o->cap  = cap;
        } else {
            o->full = 1;
            return;
        }
    }
    copybytes(o->data+o->len, s.data, s.len);
    o->len += s.len;
}

static void putbyte(Out *o, u8 c)
{
    put(o, {&c, 1});
}

static void putu64(Out *o, u64 x)
{
    u8  tmp[24];
    u8 *end = tmp + countof(tmp);
    u8 *p   = end;
    do {
        *--p = (u8)('0' + x%10);
    } while (x /= 10);
    put(o, {p, end - p});
}

static void puti64(Out *o, i64 x)
{
    if (x < 0) {
        putbyte(o, '-');
    }
    putu64(o, x<0 ? -(u64)x : (u64)x);
}

// 0x and digits hex digits, at least, more if x needs them
static void puthex(Out *o, u64 x, i32 digits)
{
    u8  tmp[16];
    i32 n = 0;
    do {
        tmp[n++] = (u8)"0123456789abcdef"[x & 15];
        x >>= 4;
    } while (x || n<digits);
    put(o, "0x");
    while (n) {
        putbyte(o, tmp[--n]);
    }
}

static Str outstr(Out *o)
{
    return {o->data, o->len};
}

// A JSON string's body: invalid UTF-8 as U+FFFD, controls escaped
static void putesc(Out *o, Str s)
{
    for (iz i = 0; i < s.len;) {
        u8 c = s[i];
        iz n = utf8seq(s, i);
        if (!n) {
            put(o, "\xef\xbf\xbd");
            i++;
        } else if (c=='"' || c=='\\') {
            putbyte(o, '\\');
            putbyte(o, c);
            i++;
        } else if (c == '\n') {
            put(o, "\\n");
            i++;
        } else if (c == '\t') {
            put(o, "\\t");
            i++;
        } else if (c == '\r') {
            put(o, "\\r");
            i++;
        } else if (c < 0x20 || c == 0x7f) {
            put(o, "\\u00");
            putbyte(o, (u8)"0123456789abcdef"[c>>4]);
            putbyte(o, (u8)"0123456789abcdef"[c&15]);
            i++;
        } else {
            put(o, {s.data+i, n});
            i += n;
        }
    }
}

static void jsep(Out *o)
{
    if (o->key) {
        o->key = 0;
    } else if (o->comma[o->depth]) {
        putbyte(o, ',');
    }
    o->comma[o->depth] = 1;
}

static void jopen(Out *o, u8 c)
{
    jsep(o);
    putbyte(o, c);
    o->comma[++o->depth] = 0;
}

static void jclose(Out *o, u8 c)
{
    o->depth--;
    putbyte(o, c);
}

static void jkey(Out *o, Str k)
{
    jsep(o);
    putbyte(o, '"');
    putesc(o, k);
    put(o, "\":");
    o->key = 1;
}

static void jstr(Out *o, Str s)
{
    jsep(o);
    putbyte(o, '"');
    putesc(o, s);
    putbyte(o, '"');
}

static void jint(Out *o, i64 v)
{
    jsep(o);
    puti64(o, v);
}

static void jbool(Out *o, b32 v)
{
    jsep(o);
    put(o, v ? Str("true") : Str("false"));
}

static void jkstr(Out *o, Str k, Str v) { jkey(o, k); jstr(o, v); }
static void jkint(Out *o, Str k, i64 v) { jkey(o, k); jint(o, v); }
static void jkbool(Out *o, Str k, b32 v) { jkey(o, k); jbool(o, v); }

// A JSON string of hex x, as memory and instruction references are
static void jhex(Out *o, u64 x)
{
    jsep(o);
    putbyte(o, '"');
    puthex(o, x, 1);
    putbyte(o, '"');
}


// Floats as decimal text, for display only: 9 significant digits for
// f32, 15 for f64, shortest of them and of exponent form. The platform
// layers have no C library to lean on, and every layer must print the
// same; values carry their exact bits beside. A NaN shows its payload, as
// the text format writes it, unless it's the canonical one. Returns
// whether the text is known to read back as the same bits: for f32, whose
// digits are enough, always.
static b32 putfloat(Out *o, u64 bits, b32 f32)
{
    i32 digits = f32 ? 9 : 15;
    i32 frac   = f32 ? 23 : 52;     // the fraction's bits
    u64 max    = f32 ? 0xff : 0x7ff;
    b32 neg    = bits >> (f32 ? 31 : 63) & 1;
    u64 exp    = bits >> frac & max;
    u64 mant   = bits & (((u64)1<<frac) - 1);
    if (exp == max) {
        put(o, neg ? Str("-") : Str(""));
        put(o, mant ? Str("nan") : Str("inf"));
        if (mant && mant!=(u64)1<<(frac-1)) {
            putbyte(o, ':');
            puthex(o, mant, 1);
        }
        return 1;
    }
    double x;
    if (f32) {
        u32   b = (u32)bits & 0x7fffffff;
        float f;
        __builtin_memcpy(&f, &b, 4);
        x = (double)f;
    } else {
        u64 b = bits & ~((u64)1 << 63);
        __builtin_memcpy(&x, &b, 8);
    }
    if (neg) {
        putbyte(o, '-');
    }
    if (x == 0) {
        putbyte(o, '0');
        return 1;
    }

    // Scale into [1, 10), then take the digits and round the last
    double value = x;
    i32    e10   = 0;
    while (x >= 1e16) { x /= 1e16; e10 += 16; }
    while (x >= 10)   { x /= 10;   e10 += 1;  }
    while (x < 1e-16) { x *= 1e16; e10 -= 16; }
    while (x < 1)     { x *= 10;   e10 -= 1;  }
    u8 d[20];
    for (i32 i = 0; i <= digits; i++) {
        i32 v = (i32)x;
        v     = v>9 ? 9 : v;
        d[i]  = (u8)v;
        x     = (x - v) * 10;
    }
    if (d[digits] >= 5) {
        i32 i = digits - 1;
        for (; i>=0 && d[i]==9; i--) {
            d[i] = 0;
        }
        if (i < 0) {
            d[0] = 1;
            e10++;
        } else {
            d[i]++;
        }
    }
    i32 n = digits;
    while (n>1 && !d[n-1]) {
        n--;
    }

    // Read it back where that takes one rounding: the digits as an integer
    // and powers of ten up to 1e22 are exact
    b32 same = f32;
    i32 k    = e10 - (n - 1);
    if (k>=-22 && k<=22) {
        u64    m = 0;
        double p = 1;
        for (i32 i = 0; i < n; i++) {
            m = m*10 + d[i];
        }
        for (i32 i = k<0 ? -k : k; i > 0; i--) {
            p *= 10;
        }
        same |= (k<0 ? (double)m/p : (double)m*p) == value;
    }

    if (e10>=-5 && e10<digits) {
        if (e10 < 0) {
            put(o, "0.");
            for (i32 i = -1; i > e10; i--) {
                putbyte(o, '0');
            }
            for (i32 i = 0; i < n; i++) {
                putbyte(o, (u8)('0' + d[i]));
            }
        } else {
            for (i32 i = 0; i <= e10; i++) {
                putbyte(o, (u8)('0' + (i<n ? d[i] : 0)));
            }
            if (n > e10+1) {
                putbyte(o, '.');
                for (i32 i = e10+1; i < n; i++) {
                    putbyte(o, (u8)('0' + d[i]));
                }
            }
        }
        return same;
    }
    putbyte(o, (u8)('0' + d[0]));
    if (n > 1) {
        putbyte(o, '.');
        for (i32 i = 1; i < n; i++) {
            putbyte(o, (u8)('0' + d[i]));
        }
    }
    putbyte(o, 'e');
    putbyte(o, e10<0 ? '-' : '+');
    putu64(o, (u64)(e10<0 ? -e10 : e10));
    return same;
}


// The listing: the module's code as text, a line per instruction, with
// the validator's own opcode table (src/wasmops.inc) as its data

enum : u8 {                         // immediates, as src/defs.cpp's IMM_*
    DI_NONE, DI_BLOCKTYPE, DI_LABEL, DI_BRTABLE, DI_FUNC, DI_TYPE,
    DI_CALLI, DI_SELECTT, DI_LOCAL, DI_GLOBAL, DI_TABLE,
    DI_MEMARG0, DI_MEMARG1, DI_MEMARG2, DI_MEMARG3, DI_MEMARG4,
    DI_MEMIDX, DI_I32, DI_I64, DI_F32, DI_F64, DI_REFTYPE, DI_MEMINIT,
    DI_DATA, DI_MEMCOPY, DI_MEMFILL, DI_TABLEINIT, DI_ELEM, DI_TABLECOPY,
    DI_V128, DI_SHUFFLE, DI_LANE16, DI_LANE8, DI_LANE4, DI_LANE2,
    DI_MEMLANE0, DI_MEMLANE1, DI_MEMLANE2, DI_MEMLANE3, DI_TAG,
    DI_TRYTABLE, DI_FIELD, DI_TYPENUM, DI_TYPEDATA, DI_TYPEELEM,
    DI_TYPETYPE, DI_HEAPTYPE, DI_BRCAST,
};

struct OpRow {
    u8          prefix;
    u32         code;
    Str         text;               // sized here: a loop would be strlen
    u8          imm;
};

static OpRow const oprows[] = {
#define WASMOP(NAME, PREFIX, CODE, TEXT, IMM, SIG, FEATURE, IROP, IMMOP, \
               CLASS) {PREFIX, CODE, TEXT, DI_##IMM},
#include "../src/wasmops.inc"
#undef WASMOP
};

enum : u32 {
    OPMAP = 512,                    // codes below this per prefix: all
};

// An index into oprows for each prefix (none, 0xfb, 0xfc, 0xfd) and code
// below OPMAP, plus 1; 0 for none.
struct OpMap {
    u16 rows[4][OPMAP];
};

static i32 prefixslot(u8 prefix)
{
    switch (prefix) {
    case 0:    return 0;
    case 0xfb: return 1;
    case 0xfc: return 2;
    case 0xfd: return 3;
    }
    return -1;
}

static OpMap *newopmap(Arena *a)
{
    OpMap *m = alloc<OpMap>(a);
    for (iz i = 0; i < countof(oprows); i++) {
        i32 s = prefixslot(oprows[i].prefix);
        if (s>=0 && oprows[i].code<OPMAP) {
            m->rows[s][oprows[i].code] = (u16)(i + 1);
        }
    }
    return m;
}

struct Rd {
    Str s;
    iz  at;
    b32 bad;
};

static u8 rdbyte(Rd *r)
{
    if (r->at >= r->s.len) {
        r->bad = 1;
        return 0;
    }
    return r->s[r->at++];
}

static u64 rduleb(Rd *r)
{
    u64 v = 0;
    for (i32 shift = 0; shift < 70; shift += 7) {
        u8 b = rdbyte(r);
        if (shift < 64) {
            v |= (u64)(b & 0x7f) << shift;
        }
        if (!(b & 0x80)) {
            return v;
        }
    }
    r->bad = 1;
    return 0;
}

static i64 rdsleb(Rd *r)
{
    u64 v     = 0;
    i32 shift = 0;
    u8  b     = 0;
    do {
        b = rdbyte(r);
        if (shift < 64) {
            v |= (u64)(b & 0x7f) << shift;
        }
        shift += 7;
    } while (b&0x80 && shift<70);
    if (shift<64 && b&0x40) {
        v |= ~(u64)0 << shift;
    }
    return (i64)v;
}

// An abstract heap type's name by its code, or null data.
static Str heapname(u8 code)
{
    switch (code) {
    case 0x70: return "func";
    case 0x6f: return "extern";
    case 0x69: return "exn";
    case 0x6e: return "any";
    case 0x6d: return "eq";
    case 0x6c: return "i31";
    case 0x6b: return "struct";
    case 0x6a: return "array";
    case 0x71: return "none";
    case 0x72: return "noextern";
    case 0x73: return "nofunc";
    case 0x74: return "noexn";
    }
    return {};
}

static void putheap(Out *o, i64 ht)
{
    Str name = ht<0 ? heapname((u8)(ht & 0x7f)) : Str{};
    if (name.data) {
        put(o, name);
    } else {
        puti64(o, ht);
    }
}

// A nullable reference to the heap type of this code, by its short name:
// the bottom types' are not made from theirs.
static void putnullable(Out *o, u8 code)
{
    Str name = heapname(code);
    switch (code) {
    case 0x71: put(o, "nullref");       return;
    case 0x72: put(o, "nullexternref"); return;
    case 0x73: put(o, "nullfuncref");   return;
    case 0x74: put(o, "nullexnref");    return;
    }
    put(o, name.data ? name       : Str("?"));
    put(o, name.data ? Str("ref") : Str(""));
}

// A binary value type: a code, or 0x63/0x64 and a heap type.
static void putvaltype(Out *o, Rd *r)
{
    u8 b = rdbyte(r);
    switch (b) {
    case 0x7f: put(o, "i32");  return;
    case 0x7e: put(o, "i64");  return;
    case 0x7d: put(o, "f32");  return;
    case 0x7c: put(o, "f64");  return;
    case 0x7b: put(o, "v128"); return;
    case 0x63:
    case 0x64:
        put(o, b==0x63 ? Str("(ref null ") : Str("(ref "));
        putheap(o, rdsleb(r));
        putbyte(o, ')');
        return;
    }
    putnullable(o, b);
}

static void putblocktype(Out *o, Rd *r)
{
    if (r->at >= r->s.len) {
        r->bad = 1;
        return;
    }
    u8 b = r->s[r->at];
    if (b == 0x40) {
        r->at++;
    } else if (!(b&0x80) && b&0x40) {
        put(o, " (result ");
        putvaltype(o, r);
        putbyte(o, ')');
    } else {
        put(o, " (type ");
        puti64(o, rdsleb(r));
        putbyte(o, ')');
    }
}

// A type of the API's (swashm_Type)
static void puttype(Out *o, swashm_Type t)
{
    b32 nonnull = !!(t & SWASHM_NONNULL);
    if (t & SWASHM_CONCRETE) {
        put(o, nonnull ? Str("(ref ") : Str("(ref null "));
        putu64(o, t >> 32);
        putbyte(o, ')');
        return;
    }
    u8 code = (u8)t;
    switch (code) {
    case SWASHM_I32:  put(o, "i32");  return;
    case SWASHM_I64:  put(o, "i64");  return;
    case SWASHM_F32:  put(o, "f32");  return;
    case SWASHM_F64:  put(o, "f64");  return;
    case SWASHM_V128: put(o, "v128"); return;
    }
    if (nonnull) {
        put(o, "(ref ");
        putheap(o, (i64)code - 0x80);
        putbyte(o, ')');
    } else {
        putnullable(o, code);
    }
}

enum : iz {
    SIGMAX = 1<<7,                  // bytes of parameters shown, and of
};                                  //   results, then "..."

// A signature's parameters or results, cut short: an import takes a few
// bytes of a module, and its type, shared, may have a thousand of each.
static void puttypes(Out *o, Str what, swashm_Type *types, i32 n)
{
    iz end = o->len + SIGMAX;
    for (i32 i = 0; i < n; i++) {
        if (o->len > end) {
            put(o, " ...");
            break;
        }
        put(o, i ? Str(" ") : what);
        puttype(o, types[i]);
    }
    put(o, n ? Str(")") : Str(""));
}

static void putsig(Out *o, swashm_Signature sig)
{
    puttypes(o, " (param ",  sig.params,  sig.nparams);
    puttypes(o, " (result ", sig.results, sig.nresults);
}

static void putmemarg(Out *o, Rd *r, u32 natural)
{
    u32 align = (u32)rduleb(r);
    u64 mem   = 0;
    if (align & 0x40) {             // multiple memories: an index follows
        align &= ~0x40u;
        mem    = rduleb(r);
    }
    u64 offset = rduleb(r);
    if (mem) {
        putbyte(o, ' ');
        putu64(o, mem);
    }
    if (offset) {
        put(o, " offset=");
        putu64(o, offset);
    }
    if (align != natural) {
        put(o, " align=");
        putu64(o, align<32 ? (u64)1<<align : 0);
    }
}

// Names from the name section, beyond the API's function names
struct NameMap {                    // ascending indexes, as the section's
    u32 *idx;
    Str *name;
    i64  n;
};

struct Names {
    Str     *funcs;                 // by function index, or empty
    Str     *shows;                 //   and as shown: showname's
    iz       nfuncs;
    iz       nimports;              // functions imported, first
    NameMap *locals;                // by function index
    NameMap  globals;
};

static Str namein(NameMap *m, u32 idx)
{
    for (i64 lo = 0, hi = m->n; lo < hi;) {
        i64 mid = lo + (hi - lo)/2;
        if (m->idx[mid] == idx) {
            return m->name[mid];
        } else if (m->idx[mid] < idx) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return {};
}

enum : iz {
    SHOWMAX   = 1<<8,               // a name's bytes shown, then "..."
    INDENTMAX = 32,                 // the listing's nesting shown
};

// A name as shown: controls as ?, and cut at SHOWMAX bytes, on a UTF-8
// boundary, with "...". The name itself when it needs neither.
static Str showname(Arena *a, Str s)
{
    iz cut = s.len;
    if (cut > SHOWMAX) {
        for (cut = SHOWMAX; cut && (s[cut]&0xc0)==0x80; cut--) {}
    }
    b32 clean = cut == s.len;
    for (iz i = 0; clean && i<s.len; i++) {
        clean = s[i]>=0x20 && s[i]!=0x7f;
    }
    if (clean) {
        return s;
    }
    Str r = {alloc<u8>(a, cut+3), cut};
    for (iz i = 0; i < cut; i++) {
        r[i] = s[i]<0x20 || s[i]==0x7f ? '?' : s[i];
    }
    if (cut < s.len) {
        copybytes(r.data+cut, (u8 *)"...", 3);
        r.len += 3;
    }
    return r;
}

static Str rdname(Rd *r)
{
    u64 len = rduleb(r);
    if (r->bad || len>(u64)(r->s.len-r->at)) {
        r->bad = 1;
        return {};
    }
    Str s = {r->s.data+r->at, (iz)len};
    r->at += (iz)len;
    return s;
}

static NameMap rdnamemap(Arena *a, Rd *r)
{
    NameMap m = {};
    u64     n = rduleb(r);
    if (r->bad || n>(u64)(r->s.len-r->at)) {
        r->bad = 1;
        return m;
    }
    m.idx  = alloc<u32>(a, (iz)n);
    m.name = alloc<Str>(a, (iz)n);
    for (; m.n<(i64)n && !r->bad; m.n++) {
        m.idx[m.n]  = (u32)rduleb(r);
        m.name[m.n] = showname(a, rdname(r));
    }
    m.n -= r->bad;
    return m;
}

// Local and global names from the name section of wasm, if any.
static void parsenames(Arena *a, Str wasm, Names *nm)
{
    nm->locals = alloc<NameMap>(a, nm->nfuncs);
    Rd r = {wasm, 8, 0};
    while (!r.bad && r.at<wasm.len) {
        u8  id   = rdbyte(&r);
        u64 size = rduleb(&r);
        if (r.bad || size>(u64)(wasm.len-r.at)) {
            return;
        }
        Rd  sec  = {{wasm.data, r.at+(iz)size}, r.at, 0};
        r.at    += (iz)size;
        if (id!=0 || !(rdname(&sec) == Str("name"))) {
            continue;
        }
        while (!sec.bad && sec.at<sec.s.len) {
            u8  sub = rdbyte(&sec);
            u64 len = rduleb(&sec);
            if (sec.bad || len>(u64)(sec.s.len-sec.at)) {
                return;
            }
            Rd body = {{sec.s.data, sec.at+(iz)len}, sec.at, 0};
            sec.at += (iz)len;
            if (sub == 2) {         // locals: a name map per function
                u64 n = rduleb(&body);
                for (u64 i = 0; i<n && !body.bad; i++) {
                    u64     f = rduleb(&body);
                    NameMap m = rdnamemap(a, &body);
                    if (f < (u64)nm->nfuncs) {
                        nm->locals[f] = m;
                    }
                }
            } else if (sub == 7) {  // globals
                nm->globals = rdnamemap(a, &body);
            }
        }
        return;
    }
}

// $name, or the index
static void putref(Out *o, Str name, u64 idx)
{
    if (name.len) {
        putbyte(o, '$');
        put(o, name);
    } else {
        putu64(o, idx);
    }
}

struct Shape {
    iz  len;                        // bytes, 0 if it didn't decode
    i32 nest;                       // 1 opens a block, 2 else, 3 end
};

// Text of the instruction at code[at], appended to o.
static Shape disasm(Out *o, OpMap *map, Names *nm, iz func, Str code,
                    iz at)
{
    Shape sh = {};
    Rd  r     = {code, at, 0};
    u8  first = rdbyte(&r);
    i32 slot  = prefixslot(first);
    u32 op    = first;
    if (slot > 0) {
        u64 v = rduleb(&r);
        op    = v<OPMAP ? (u32)v : OPMAP;
    } else {
        slot = 0;
    }
    i32 row = op<OPMAP ? map->rows[slot][op] - 1 : -1;
    if (r.bad || row<0) {
        put(o, "??");
        return sh;
    }
    OpRow *p = (OpRow *)oprows + row;
    Str text = p->text;
    put(o, text);
    if (!slot) {
        switch (op) {
        case 0x02: case 0x03: case 0x04: case 0x1f: sh.nest = 1; break;
        case 0x05:                                   sh.nest = 2; break;
        case 0x0b:                                   sh.nest = 3; break;
        }
    }

    switch (p->imm) {
    case DI_NONE:
        break;
    case DI_BLOCKTYPE:
        putblocktype(o, &r);
        break;
    case DI_TRYTABLE: {
        putblocktype(o, &r);
        u64 n = rduleb(&r);
        for (u64 i = 0; i<n && !r.bad; i++) {
            u8 kind = rdbyte(&r);
            put(o, kind==0 ? Str(" (catch ")     :
                   kind==1 ? Str(" (catch_ref ") :
                   kind==2 ? Str(" (catch_all ") : Str(" (catch_all_ref "));
            if (kind < 2) {
                putu64(o, rduleb(&r));
                putbyte(o, ' ');
            }
            putu64(o, rduleb(&r));
            putbyte(o, ')');
        }
    } break;
    case DI_BRTABLE: {
        u64 n = rduleb(&r);
        for (u64 i = 0; i<=n && !r.bad; i++) {
            putbyte(o, ' ');
            putu64(o, rduleb(&r));
        }
    } break;
    case DI_FUNC: {
        u64 f = rduleb(&r);
        putbyte(o, ' ');
        putref(o, f<(u64)nm->nfuncs ? nm->shows[f] : Str{}, f);
    } break;
    case DI_CALLI: {                // the table first, as in the text
        u64 type  = rduleb(&r);
        u64 table = rduleb(&r);
        if (table) {
            putbyte(o, ' ');
            putu64(o, table);
        }
        put(o, " (type ");
        putu64(o, type);
        putbyte(o, ')');
    } break;
    case DI_SELECTT: {
        u64 n = rduleb(&r);
        put(o, " (result");
        for (u64 i = 0; i<n && !r.bad; i++) {
            putbyte(o, ' ');
            putvaltype(o, &r);
        }
        putbyte(o, ')');
    } break;
    case DI_LOCAL: {
        u64 i = rduleb(&r);
        putbyte(o, ' ');
        putref(o, func>=0 && func<nm->nfuncs ?
                  namein(nm->locals+func, (u32)i) : Str{}, i);
    } break;
    case DI_GLOBAL: {
        u64 i = rduleb(&r);
        putbyte(o, ' ');
        putref(o, namein(&nm->globals, (u32)i), i);
    } break;
    case DI_LABEL: case DI_TYPE: case DI_TABLE:
    case DI_MEMIDX: case DI_DATA: case DI_ELEM:
    case DI_MEMFILL: case DI_TAG:
        putbyte(o, ' ');
        putu64(o, rduleb(&r));
        break;
    case DI_MEMINIT:
    case DI_TABLEINIT: {            // the memory or table first, likewise
        u64 segment = rduleb(&r);
        putbyte(o, ' ');
        putu64(o, rduleb(&r));
        putbyte(o, ' ');
        putu64(o, segment);
    } break;
    case DI_MEMCOPY: case DI_TABLECOPY: case DI_FIELD: case DI_TYPENUM:
    case DI_TYPEDATA: case DI_TYPEELEM: case DI_TYPETYPE:
        putbyte(o, ' ');
        putu64(o, rduleb(&r));
        putbyte(o, ' ');
        putu64(o, rduleb(&r));
        break;
    case DI_MEMARG0: case DI_MEMARG1: case DI_MEMARG2: case DI_MEMARG3:
    case DI_MEMARG4:
        putmemarg(o, &r, (u32)(p->imm - DI_MEMARG0));
        break;
    case DI_MEMLANE0: case DI_MEMLANE1: case DI_MEMLANE2: case DI_MEMLANE3:
        putmemarg(o, &r, (u32)(p->imm - DI_MEMLANE0));
        putbyte(o, ' ');
        putu64(o, rdbyte(&r));
        break;
    case DI_LANE16: case DI_LANE8: case DI_LANE4: case DI_LANE2:
        putbyte(o, ' ');
        putu64(o, rdbyte(&r));
        break;
    case DI_I32:
    case DI_I64:
        putbyte(o, ' ');
        puti64(o, rdsleb(&r));
        break;
    case DI_F32:
    case DI_F64: {
        i32 n    = p->imm==DI_F32 ? 4 : 8;
        u64 bits = 0;
        for (i32 i = 0; i < n; i++) {
            bits |= (u64)rdbyte(&r) << 8*i;
        }
        putbyte(o, ' ');
        if (!putfloat(o, bits, n==4)) {
            put(o, " (;");
            puthex(o, bits, 16);
            put(o, ";)");
        }
    } break;
    case DI_V128:
        put(o, " i32x4");
        for (i32 i = 0; i < 4; i++) {
            u32 lane = 0;
            for (i32 k = 0; k < 4; k++) {
                lane |= (u32)rdbyte(&r) << 8*k;
            }
            putbyte(o, ' ');
            puthex(o, lane, 8);
        }
        break;
    case DI_SHUFFLE:
        for (i32 i = 0; i < 16; i++) {
            putbyte(o, ' ');
            putu64(o, rdbyte(&r));
        }
        break;
    case DI_REFTYPE:
        putbyte(o, ' ');
        putheap(o, rdsleb(&r));
        break;
    case DI_HEAPTYPE:               // two opcodes of one name: the odd
        put(o, op&1 ? Str(" (ref null ") : Str(" (ref "));  // takes null
        putheap(o, rdsleb(&r));
        putbyte(o, ')');
        break;
    case DI_BRCAST: {
        u8 flags = rdbyte(&r);
        putbyte(o, ' ');
        putu64(o, rduleb(&r));
        for (i32 i = 0; i < 2; i++) {
            put(o, flags>>i & 1 ? Str(" (ref null ") : Str(" (ref "));
            putheap(o, rdsleb(&r));
            putbyte(o, ')');
        }
    } break;
    }
    if (!r.bad) {
        sh.len = r.at - at;
    }
    return sh;
}

struct Listing {
    Str *lines;                     // the text of each line
    iz   nlines;
    iz  *ioff;                      // each instruction, in order: offset,
    iz  *iline;                     //   line index (from 0), byte length
    iz  *ilen;                      //   and function
    i32 *ifunc;
    iz   ninsts;
    Str  text;                      // the whole, for the source request
};

// The names for the listing: each function's by index, the name
// section's (defined), or the import's field name, or empty; locals'
// and globals' from the name section of the module's bytes, wasm.
static Names *newnames(Arena *a, swashm_Module *m, Str wasm)
{
    iz ni = 0;
    for (iz i = 0; i < swashm_importcount(m); i++) {
        ni += swashm_importinfo(m, i).type.kind == SWASHM_EXTERN_FUNC;
    }
    iz n = ni;
    while (swashm_debugfunc(m, (i32)n).funcidx >= 0) {
        n++;
    }
    Str *names = alloc<Str>(a, n);
    iz   f     = 0;
    for (iz i = 0; i < swashm_importcount(m); i++) {
        swashm_Port port = swashm_importinfo(m, i);
        if (port.type.kind == SWASHM_EXTERN_FUNC) {
            names[f++] = fromswashm(port.name);
        }
    }
    for (; f < n; f++) {
        names[f] = fromswashm(swashm_debugfunc(m, (i32)f).name);
    }
    Str *shows = alloc<Str>(a, n);
    for (f = 0; f < n; f++) {
        shows[f] = showname(a, names[f]);
    }
    Names *nm    = alloc<Names>(a);
    nm->funcs    = names;
    nm->shows    = shows;
    nm->nfuncs   = n;
    nm->nimports = ni;
    parsenames(a, wasm, nm);
    return nm;
}

// The listing's lines as it's written: each, as it ends, in lines when
// set, counted in n either way.
struct Lines {
    Out *t;
    Str *lines;
    iz   n;
    iz   start;
};

static void endline(Lines *ls, b32 last)
{
    if (ls->lines) {
        Out *t = ls->t;
        ls->lines[ls->n] = {t->data+ls->start, t->len-ls->start};
    }
    ls->n++;
    if (!last) {
        putbyte(ls->t, '\n');
        ls->start = ls->t->len;
    }
}

// Write the listing of m, whose binary is code, named name in its first
// line, and fill l's arrays if l. Its instructions, counted.
static iz writelisting(Lines *ls, Listing *l, OpMap *map, swashm_Module *m,
                       Str code, Str name, Names *nm)
{
    Out *t = ls->t;
    put(t, ";; ");
    put(t, name);
    put(t, ": its code, an instruction a line (swashm-wasi --dap)");
    for (iz i = 0, f = 0; i < swashm_importcount(m); i++) {
        swashm_Port port = swashm_importinfo(m, i);
        if (port.type.kind != SWASHM_EXTERN_FUNC) {
            continue;
        }
        endline(ls, 0);
        put(t, "(import \"");
        putesc(t, fromswashm(port.module));
        put(t, "\" \"");
        putesc(t, fromswashm(port.name));
        put(t, "\" (func");
        if (nm->shows[f].len) {
            put(t, " $");
            put(t, nm->shows[f]);
        }
        put(t, " (;");
        putu64(t, (u64)f++);
        put(t, ";)");
        putsig(t, port.type.sig);
        put(t, "))");
    }

    iz k = 0;
    for (iz f = nm->nimports; f < nm->nfuncs; f++) {
        swashm_DebugFunc df = swashm_debugfunc(m, (i32)f);
        endline(ls, 0);             // a blank line between functions
        endline(ls, 0);
        put(t, "(func");
        if (nm->shows[f].len) {
            put(t, " $");
            put(t, nm->shows[f]);
        }
        put(t, " (;");
        putu64(t, (u64)f);
        put(t, ";)");
        putsig(t, swashm_modulesig(m, df.typeidx));

        i32 depth = 0;
        for (iz at = df.start; at < df.body+df.size;) {
            Out   probe = {};       // its shape first, for the indent
            probe.measure = 1;
            Shape sh = disasm(&probe, map, nm, f, code, at);
            if (!sh.len) {
                break;
            }
            endline(ls, 0);
            i32 indent = depth<(i32)INDENTMAX ? depth : (i32)INDENTMAX;
            for (i32 i = indent + 1 - (sh.nest>=2); i > 0; i--) {
                put(t, "  ");       // bounded: nesting is quadratic
            }
            disasm(t, map, nm, f, code, at);
            depth += sh.nest==1 ? 1 : sh.nest==3 ? -1 : 0;
            depth  = depth<0 ? 0 : depth;
            if (l) {
                l->ioff[k]  = at;
                l->iline[k] = ls->n;
                l->ilen[k]  = sh.len;
                l->ifunc[k] = (i32)f;
            }
            k++;
            at += sh.len;
        }
        putbyte(t, ')');
    }
    endline(ls, 1);
    return k;
}

// The listing of m, whose binary is code, named name in its first line:
// measured, then written into a block of its own of exactly that size.
// Null if that block isn't to be had.
static Listing *newlisting(swashm_Module *m, OpMap *map, Str code, Str name,
                           Names *nm)
{
    Out measure = {};
    measure.measure = 1;
    Lines ls = {};
    ls.t = &measure;
    iz ninsts = writelisting(&ls, 0, map, m, code, name, nm);
    iz nlines = ls.n;
    iz len    = measure.len;

    iz max  = (iz)((uz)-1 >> 2);
    iz each = (iz)(sizeof(Str) + 3*sizeof(iz) + sizeof(i32));
    if (len>=max/16 || nlines>max/2/each) {
        return 0;                   // source() escapes it at 6 bytes a byte
    }
    iz    size = (iz)sizeof(Listing) + (iz)sizeof(Out) + nlines*each +
                 len + 256;
    byte *mem  = os_alloc(size);
    if (!mem) {
        return 0;
    }
    Arena    a = {mem, mem+size};
    Listing *l = alloc<Listing>(&a);
    l->lines   = alloc<Str>(&a, nlines);
    l->ioff    = alloc<iz>(&a, ninsts);
    l->iline   = alloc<iz>(&a, ninsts);
    l->ilen    = alloc<iz>(&a, ninsts);
    l->ifunc   = alloc<i32>(&a, ninsts);
    ls       = {};
    ls.t     = newout(&a, len);
    ls.t->a  = 0;                   // exactly its size: it never grows
    ls.lines = l->lines;
    l->ninsts = writelisting(&ls, l, map, m, code, name, nm);
    l->nlines = ls.n;
    l->text   = outstr(ls.t);
    assert(!ls.t->full && l->ninsts==ninsts && l->nlines==nlines);
    return l;
}

// The instruction at or after offset, or ninsts.
static iz instat(Listing *l, iz offset)
{
    iz lo = 0;
    iz hi = l->ninsts;
    while (lo < hi) {
        iz mid = lo + (hi - lo)/2;
        if (l->ioff[mid] < offset) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo;
}

// The line index of the instruction at offset, or -1.
static iz lineof(Listing *l, iz offset)
{
    iz i = instat(l, offset);
    return i<l->ninsts && l->ioff[i]==offset ? l->iline[i] : -1;
}


// The session

enum : iz {
    MBCAP      = 1<<20,             // the mailbox: input not yet framed
    MSGMAX     = 1<<16,             // a message's body, which with its
                                    //   header must fit the mailbox
    PARSECAP   = 40*MSGMAX,         // a body parsed: at most a 72-byte
                                    //   node per 2 bytes, and strings
    HEADMAX    = 1<<10,             // its header
    QUEUECAP   = 1<<22,             // framed messages waiting
    SCRATCHCAP = 1<<23,             // each request's work
    SENDCAP    = 1<<23,             // each message sent, but source's
    WASIPERM   = 1<<24,             // the guest's WASI state
    WASISCRATCH = 1<<24,            //   and its calls' scratch
    CHUNK      = 1<<16,             // guest output per output event
    LISTMAX    = 1<<12,             // frames, instructions, variables
    OPERANDMAX = 65535,             // a frame's: it has no more slots, and
                                    //   each operand takes one or two
    READMAX    = 1<<20,             // bytes readMemory reads at once
    INSTMAX    = 1<<8,              // disassemble's text per instruction
    BYTESMAX   = 1<<6,              //   and its bytes
    BPMAX      = MSGMAX/2,          // breakpoints in a request, at most
    BPCAP      = BPMAX*(iz)sizeof(i64)*4 + 64,     // a kind's set
    MARKCAP    = 3*BPMAX*(iz)sizeof(iz) + 64,      // the sites marked
};

enum {                              // session states
    S_INIT,                         // before launch
    S_LAUNCHED,                     // loaded, configuring
    S_CONFIGURED,                   // configurationDone: run it
    S_RUNNING,                      // in start()
    S_ENDED,                        // exited and terminated
    S_DONE,                         // disconnected: the session ends
};

enum {                              // where a request is served
    W_IDLE,                         // no program running
    W_RUNNING,                      // the hook, at an event not a stop
    W_STOPPED,                      // the hook, stopped
};

enum {                              // what serving a request asks for
    A_NONE,
    A_RESUME,
    A_PAUSE,
    A_ABORT,
};

enum {                              // stops: stopped's reasons
    WHY_NONE,
    WHY_ENTRY,
    WHY_BREAK,
    WHY_STEP,
    WHY_PAUSE,
    WHY_TRAP,
    WHY_THROW,
    WHY_UNCAUGHT,
    WHY_FUEL,
};

enum {                              // why the program is aborted
    END_EOF = 1,                    // the input ended at a stop or broke,
                                    //   or the client is gone
    END_DISCONNECT,
    END_TERMINATE,
};

struct Msg {
    Msg *next;
    Str  body;
};

struct Req {
    Json *args;                     // its arguments, or null
    Str   command;                  // null data if it isn't a request
    i64   seq;
};

struct Bp {
    i64 id;
    iz  site;                       // the offset it marks, or -1
    Str message;                    // why not, when it marks none
};

struct Bps {
    Bp *bps;
    iz  n;
};

struct Export {
    Str name;
    u32 idx;
    u8  kind;                       // the binary's: 0 function, 3 global
};

struct FuncIndex {
    i32 *slots;
    i32  exp;
};

struct Dap {
    Os           *os;
    Options      *defaults;         // the command line's
    Buf          *err;              // the adapter's own diagnostics
    Buf          *progerr;          // the program's, as output events
    Out          *captured;         // launch's diagnostics, its reply
    Arena         perm;             // the session's
    Arena         scratch;          // each request's, afresh
    byte         *wperm;            // launch's for Wasi, once
    byte         *wscratch;
    byte         *scratchbase;
    Arena         parse;            // each request's JSON, afresh
    byte         *parsebase;
    Arena         bparena[3];       // each kind of breakpoint's set
    Arena         markarena;        // marked, the sites
    byte         *bpbase;
    i64           rseq;             // the response being built, if any:
    Str           rcmd;             //   its request, for a refusal
    b32           inreply;
    Arena         sendarena;        // each message's
    byte         *sendbase;
    Arena         queue;            // framed messages, reset when empty
    byte         *queuebase;
    Msg          *head;
    Msg         **tail;
    b32           drained;          // all queued need a stop: no pause
    i64           seq;              // the last message sent
    iz            sendcap;          // the next message's room, or 0

    // The mailbox, shared with the reader under os_lock
    u8           *mb;
    iz            mblen;
    b32           eof;              // the input ended, or broke framing
    b32           fresh;            // input since the last intake
    b32           running;          // the program runs: pause it for input
    b32           gone;             // a send failed: the client is gone
    b32           lost;             // framing lost: the run ends once
                                    //   what came before is served
    b32           outside;          // stopped in a host function's charge,
                                    //   outside the hook
    u8           *chunk;            // dapio's, CHUNK bytes
    swashm_Exec  *exec;             // to pause, once launched

    // The program
    i32           state;            // S_*
    b32           line1;            // lines and columns counted from 1
    b32           col1;
    Options       opt;              // launch's, over the command line's
    Program       prog;
    Str           wasm;
    Str           srcname;          // its listing's name
    Listing      *listing;
    OpMap        *opmap;
    Names        *names;
    Export       *exports;
    iz            nexports;
    FuncIndex     funcindex;        // functions by name
    iz           *globexps;         // a global's first export, by the
                                    //   global, or -1
    iz            nglobexps;
    swashm_Instance *inst;          // from its first event or instantiate
    Arena         views;            // swashm_debugstack's scratch
    b32           nodebug;
    b32           stoponentry;
    b32           entry;            // no site reached yet
    Bps           lbps;             // by line, by function, by instruction
    Bps           fbps;
    Bps           ibps;
    iz           *marked;           // the sites marked now, ascending
    iz            nmarked;
    i64           nextbp;
    b32           ftrap;            // exception filters
    b32           fthrow;
    b32           funcaught;
    b32           ffuel;
    b32           pausereq;         // pause asked for before the run

    // A step: how, to what depth of Wasm frames (OVER, OUT), and whether
    // the library's step is a re-armed OUT toward it
    i32           stephow;          // SWASHM_STEP_*
    iz            stepto;
    b32           rearmed;

    // A stop, and the end
    swashm_DebugEvent *ev;          // the hook's event, or null
    i32           stop;             // STOP_*
    i32           ending;           // END_*
    i64           endseq;           // the disconnect to answer at the end

    // The guest's stdio
    Str           stdinbytes;
    iz            stdinpos;
    u8            pend[3][4];       // a sequence split between writes
    i32           npend[3];
};

static Str dupstr(Arena *a, Str s)
{
    Str r = {alloc<u8>(a, s.len), s.len};
    copybytes(r.data, s.data, s.len);
    return r;
}

static Str concat(Arena *a, Str x, Str y)
{
    Str r = {alloc<u8>(a, x.len+y.len), x.len+y.len};
    copybytes(r.data, x.data, x.len);
    copybytes(r.data+x.len, y.data, y.len);
    return r;
}


// Messages out

static Out *begin(Dap *d, Str type)
{
    d->inreply       = 0;
    d->sendarena.beg = d->sendbase;
    Out *o = newout(&d->sendarena, d->sendcap ? d->sendcap : 1<<12);
    jopen(o, '{');
    jkint(o, "seq", ++d->seq);
    jkstr(o, "type", type);
    return o;
}

static Out *response(Dap *, Req *, b32);

static void finish(Dap *d, Out *o)
{
    jclose(o, '}');
    if (o->full) {
        // Too large for the send arena: unsent, its seq the refusal's
        d->seq--;
        if (d->inreply) {
            Req r     = {};
            r.seq     = d->rseq;
            r.command = d->rcmd;
            Out *f    = response(d, &r, 0);
            jkstr(f, "message", "response too large");
            finish(d, f);
        }
        return;
    }
    u8  head[64];
    Out h = {};
    h.data = head;
    h.cap  = countof(head);
    put(&h, "Content-Length: ");
    putu64(&h, (u64)o->len);
    put(&h, "\r\n\r\n");
    if (!os_send(d->os, outstr(&h)) || !os_send(d->os, outstr(o))) {
        os_lock(d->os);
        d->eof  = 1;                // the client is gone: end it, at once
        d->gone = 1;                //   if it runs (the guest's output)
        if (d->running && !d->nodebug) {
            swashm_debugpause(d->exec);
        }
        os_unlock(d->os);
    }
}

static Out *response(Dap *d, Req *r, b32 ok)
{
    Out *o = begin(d, "response");
    d->inreply = 1;
    d->rseq    = r->seq;
    d->rcmd    = r->command.data ? r->command : Str("");
    jkint(o, "request_seq", r->seq);
    jkbool(o, "success", ok);
    jkstr(o, "command", r->command.data ? r->command : Str(""));
    return o;
}

// A response with a body, open for its members
static Out *reply(Dap *d, Req *r)
{
    Out *o = response(d, r, 1);
    jkey(o, "body");
    jopen(o, '{');
    return o;
}

static void endreply(Dap *d, Out *o)
{
    jclose(o, '}');
    finish(d, o);
}

static void answer(Dap *d, Req *r)
{
    finish(d, response(d, r, 1));
}

static void refuse(Dap *d, Req *r, Str why)
{
    Out *o = response(d, r, 0);
    jkstr(o, "message", why);
    finish(d, o);
}

// An event, its body open for its members
static Out *event(Dap *d, Str name)
{
    Out *o = begin(d, "event");
    jkstr(o, "event", name);
    jkey(o, "body");
    jopen(o, '{');
    return o;
}

static void output(Dap *d, Str category, Str text)
{
    if (!text.len) {
        return;
    }
    Out *o = event(d, "output");
    jkstr(o, "category", category);
    jkstr(o, "output", text);
    endreply(d, o);
}

// Buf sinks: the program's diagnostics, and launch's for its reply
static void progsink(void *ctx, Str s)
{
    Dap *d = (Dap *)ctx;
    if (!d->ending) {               // an abort's own failure: not news
        output(d, "stderr", s);
    }
}

static void capturesink(void *ctx, Str s)
{
    put((Out *)ctx, s);
}


// Messages in

// The reader thread's loop body: read, then queue under the lock.
static b32 readerstep(void *ctx)
{
    Dap *d = (Dap *)ctx;
    u8   buf[1<<12];
    iz   n = os_recv(d->os, buf, countof(buf));
    os_lock(d->os);
    for (iz off = 0; off<n && !d->eof;) {
        while (d->mblen==MBCAP && !d->eof) {
            os_wait(d->os);
        }
        iz room = MBCAP - d->mblen;
        iz take = room<n-off ? room : n-off;
        copybytes(d->mb+d->mblen, buf+off, take);
        d->mblen += take;
        off      += take;
    }
    if (n <= 0) {
        d->eof = 1;
    }
    d->fresh = 1;
    if (d->running && !d->nodebug) {
        swashm_debugpause(d->exec);  // noDebug: the next slice's end
    }
    os_wake(d->os);
    b32 more = !d->eof;
    os_unlock(d->os);
    return more;
}

static u8 lower(u8 c)
{
    return c>='A' && c<='Z' ? (u8)(c + 32) : c;
}

// The Content-Length in a header (its lines without the blank one), or
// -1 when there is none or it's out of range.
static_assert(MSGMAX + HEADMAX + 4 <= MBCAP, "a message fits the mailbox");
static_assert(sizeof(Json) <= 72, "PARSECAP's node size");
static_assert(sizeof(Bp) <= 4*sizeof(i64), "BPCAP's breakpoint size");
static_assert(MSGMAX + 4096 <= QUEUECAP, "a message fits the empty queue");

static iz contentlength(Str head)
{
    Str want = "content-length:";
    iz  len  = -1;
    for (iz i = 0; i < head.len;) {
        iz end = i;
        while (end<head.len && head[end]!='\r') {
            end++;
        }
        Str line = {head.data+i, end-i};
        b32 match = line.len >= want.len;
        for (iz k = 0; match && k<want.len; k++) {
            match = lower(line[k]) == want[k];
        }
        if (match) {
            iz k = want.len;
            while (k<line.len && line[k]==' ') k++;
            len = k<line.len ? 0 : -1;
            for (; k<line.len && len>=0; k++) {
                u8 c = line[k];
                len = c<'0' || c>'9' || len>MSGMAX ? -1 : len*10 + (c - '0');
            }
        }
        i = end + 2;
    }
    return len>MSGMAX ? -1 : len;
}

// Frame what the mailbox holds into the queue. Holds the lock.
static void intake(Dap *d)
{
    if (!d->head) {
        d->queue.beg = d->queuebase;
    }
    d->fresh = 0;
    iz at = 0;
    for (;;) {
        Str rest = {d->mb+at, d->mblen-at};
        iz  end  = -1;
        for (iz i = 0; i+3<rest.len && i<HEADMAX; i++) {
            if (rest[i]=='\r' && rest[i+1]=='\n' &&
                rest[i+2]=='\r' && rest[i+3]=='\n') {
                end = i;
                break;
            }
        }
        if (end < 0) {
            if (rest.len >= HEADMAX+4) {
                os_print(d->os, "swashm-wasi: --dap: a message without a "
                                "header: the session ends\n");
                d->eof  = 1;        // no header: framing is lost
                d->lost = 1;
                at     = d->mblen;
            }
            break;
        }
        iz  len = contentlength(takehead(rest, end));
        if (len < 0) {
            os_print(d->os, "swashm-wasi: --dap: a message header without "
                            "a Content-Length up to 65536: the session "
                            "ends\n");
            d->eof  = 1;
            d->lost = 1;
            at     = d->mblen;
            break;
        } else if (rest.len-end-4 < len) {
            break;                  // the rest is still to come
        } else if (!fits<u8>(&d->queue, len + (iz)sizeof(Msg) + 16)) {
            break;                  // later, when the queue is empty
        }
        Msg *m    = alloc<Msg>(&d->queue);
        m->body   = dupstr(&d->queue, {rest.data+end+4, (iz)len});
        *d->tail  = m;
        d->tail   = &m->next;
        d->drained = 0;
        at += end + 4 + len;
    }
    if (at) {
        d->mblen -= at;
        if (d->mblen) {
            __builtin_memmove(d->mb, d->mb+at, (uz)d->mblen);
        }
        os_wake(d->os);             // room for the reader
    }
}

// The next queued message, waiting for one if wait, or null when the
// input has ended.
static Msg *nextmsg(Dap *d, b32 wait)
{
    os_lock(d->os);
    if (!d->head) {
        intake(d);
    }
    while (wait && !d->head && !d->eof) {
        os_wait(d->os);
        intake(d);
    }
    Msg *m = d->head;
    if (m) {
        d->head = m->next;
        d->tail = d->head ? d->tail : &d->head;
        m->next = 0;
    }
    os_unlock(d->os);
    return m;
}

static void requeue(Dap *d, Msg *m)
{
    m->next  = 0;
    *d->tail = m;
    d->tail  = &m->next;
}

static Req parsereq(Dap *d, Msg *m)
{
    d->scratch.beg = d->scratchbase;
    d->parse.beg   = d->parsebase;
    Req   r    = {};
    Json *root = jsonparse(&d->parse, m->body);
    r.seq      = jsonint(root, "seq", 0);
    if (jsonstr(root, "type") == Str("request")) {
        r.command = jsonstr(root, "command");
        r.args    = jsonget(root, "arguments");
    }
    return r;
}

static b32 needstop(Str command)
{
    static Str const names[] = {
        "continue", "next", "stepIn", "stepOut", "stackTrace", "scopes",
        "variables", "evaluate", "exceptionInfo", "readMemory",
    };
    for (iz i = 0; i < countof(names); i++) {
        if (command == names[i]) {
            return 1;
        }
    }
    return 0;
}


// Exports from the binary, n of them: the API lists names, not indexes.
static Export *parseexports(Arena *a, Str wasm, iz *n)
{
    *n = 0;
    Rd r = {wasm, 8, 0};
    while (!r.bad && r.at<wasm.len) {
        u8  id   = rdbyte(&r);
        u64 size = rduleb(&r);
        if (r.bad || size>(u64)(wasm.len-r.at)) {
            break;
        } else if (id != 7) {
            r.at += (iz)size;
            continue;
        }
        u64 count = rduleb(&r);
        if (r.bad || count>size) {
            break;
        }
        Export *e = alloc<Export>(a, (iz)count);
        for (u64 i = 0; i<count && !r.bad; i++) {
            u64 len = rduleb(&r);
            if (len > (u64)(wasm.len-r.at)) {
                break;
            }
            e[i].name = {wasm.data+r.at, (iz)len};
            r.at     += (iz)len;
            e[i].kind = rdbyte(&r);
            e[i].idx  = (u32)rduleb(&r);
            *n        = (iz)i + 1;
        }
        return e;
    }
    return 0;
}

// A function's name in frames: $name, or func[N]
static void putfunc(Dap *d, Out *o, i64 f)
{
    if (f>=0 && f<d->names->nfuncs && d->names->shows[f].len) {
        putbyte(o, '$');
        put(o, d->names->shows[f]);
    } else {
        put(o, "func[");
        puti64(o, f);
        putbyte(o, ']');
    }
}

// A host function's name: its WASI function's, as its imports have it
static void puthost(Dap *d, Out *o, swashm_Func *f)
{
    for (iz i = 0; i < countof(wasifuncs); i++) {
        if (d->prog.w->binds[i].func == f) {
            putbyte(o, '$');
            put(o, wasifuncs[i].name);
            put(o, " (host)");
            return;
        }
    }
    put(o, "host function");
}

// An integer from a request, clamped to what this host can index
static iz clampiz(i64 v)
{
    i64 max = (i64)((uz)-1 >> 3);
    return (iz)(v<-max ? -max : v>max ? max : v);
}

static i64 parsenum(Str s)
{
    b32 hex = s.len>2 && s[0]=='0' && (s[1]=='x' || s[1]=='X');
    i64 v   = 0;
    if (hex) {
        s = cuthead(s, 2);
    }
    if (!s.len || s.len>15) {
        return -1;
    }
    for (iz i = 0; i < s.len; i++) {
        u8  c = lower(s[i]);
        i32 k = c>='0' && c<='9' ? c - '0' : hex && c>='a' && c<='f' ?
                c - 'a' + 10 : -1;
        if (k < 0) {
            return -1;
        }
        v = v*(hex ? 16 : 10) + k;
    }
    return v;
}

// SipHash-1-3 with key (0x400, 0): src/base.cpp's WordHash, copied (house
// style: no shared headers). The names are the module's, and a hash that
// it can steer would let it put them all on one search path.
struct NameHash {
    u64 a, b, c, d;
};

static u64 rotl64(u64 x, i32 n)
{
    return x<<n | x>>(64 - n);
}

static void hashround(NameHash *h)
{
    h->a += h->b;  h->b = rotl64(h->b, 13) ^ h->a;  h->a = rotl64(h->a, 32);
    h->c += h->d;  h->d = rotl64(h->d, 16) ^ h->c;
    h->a += h->d;  h->d = rotl64(h->d, 21) ^ h->a;
    h->c += h->b;  h->b = rotl64(h->b, 17) ^ h->c;  h->c = rotl64(h->c, 32);
}

static void hashword(NameHash *h, u64 w)
{
    h->d ^= w;
    hashround(h);
    h->a ^= w;
}

// Over s's length, then its bytes, eight to a word, the first highest.
static u64 hashname(Str s)
{
    NameHash h = {0x736f6d6570736575u ^ 0x400, 0x646f72616e646f6du,
                  0x6c7967656e657261u ^ 0x400, 0x7465646279746573u};
    hashword(&h, (u64)s.len);
    for (iz i = 0; i < s.len;) {
        u64 w = 0;
        for (i32 k = 0; k<8 && i<s.len; k++) {
            w = w<<8 | s[i++];
        }
        hashword(&h, w);
    }
    h.c ^= 0xff;
    hashround(&h);
    hashround(&h);
    hashround(&h);
    return h.a ^ h.b ^ h.c ^ h.d;
}

// Functions by name (FuncIndex), an MSI hash table: each slot 1 + a
// function's index for its name, -1 - an export's for its export name,
// or 0. Names come first, then exports, the first of each name kept.
static Str indexkey(Names *nm, Export *exps, i32 v)
{
    return v>0 ? nm->funcs[v-1] : exps[-1-v].name;
}

// The slot for name: its entry, or the empty slot it would take.
static i32 *indexslot(FuncIndex *x, Names *nm, Export *exps, Str name)
{
    u64 h    = hashname(name);
    u32 mask = ((u32)1 << x->exp) - 1;
    u32 step = (u32)(h >> (64 - x->exp)) | 1;
    for (u32 i = (u32)h;;) {
        i = (i + step) & mask;
        if (!x->slots[i] || indexkey(nm, exps, x->slots[i])==name) {
            return x->slots + i;
        }
    }
}

static FuncIndex newfuncindex(Arena *a, Names *nm, Export *exps, iz nexps)
{
    iz n = nm->nfuncs + nexps;
    FuncIndex x = {};
    x.exp = 4;
    for (; ((iz)1 << x.exp) < n + n/2 + 1; x.exp++) {}
    x.slots = alloc<i32>(a, (iz)1 << x.exp);
    for (iz f = 0; f < nm->nfuncs; f++) {
        if (nm->funcs[f].len) {
            i32 *s = indexslot(&x, nm, exps, nm->funcs[f]);
            *s = *s ? *s : (i32)(f + 1);
        }
    }
    for (iz i = 0; i < nexps; i++) {
        if (exps[i].kind == 0) {
            i32 *s = indexslot(&x, nm, exps, exps[i].name);
            *s = *s ? *s : (i32)(-1 - i);
        }
    }
    return x;
}

// Each global's first export, by the global's index: -1 for none. n
// gets their count, one past the largest index exported.
static iz *newglobexps(Arena *a, Export *exps, iz nexps, iz *n)
{
    iz count = 0;
    for (iz i = 0; i < nexps; i++) {
        if (exps[i].kind==3 && (iz)exps[i].idx>=count) {
            count = (iz)exps[i].idx + 1;    // validated: a global's index
        }
    }
    iz *g = alloc<iz>(a, count);
    for (iz i = 0; i < count; i++) {
        g[i] = -1;
    }
    for (iz i = nexps-1; i >= 0; i--) {     // the first wins
        if (exps[i].kind == 3) {
            g[exps[i].idx] = i;
        }
    }
    *n = count;
    return g;
}

// The first export of global i, or -1.
static iz globexport(Dap *d, u64 i)
{
    return i<(u64)d->nglobexps ? d->globexps[i] : -1;
}

// A function by $name, name, export name, func[N] or N; -1 if none.
static iz findfunc(Dap *d, Str name)
{
    if (name.len && name[0]=='$') {
        name = cuthead(name, 1);
    }
    i64 n = parsenum(name);
    if (name.len>6 && takehead(name, 5)==Str("func[") &&
        name[name.len-1]==']') {
        n = parsenum({name.data+5, name.len-6});
    } else {                        // "" is an export's name too
        i32 v = *indexslot(&d->funcindex, d->names, d->exports, name);
        if (v > 0) {
            return v - 1;
        } else if (v < 0) {
            n = d->exports[-1-v].idx;
        }
    }
    return n<d->names->nfuncs ? (iz)n : -1;
}


// Breakpoints

static void sortsites(iz *a, iz n)
{
    for (iz gap = n/2; gap > 0; gap /= 2) {
        for (iz i = gap; i < n; i++) {
            iz v = a[i];
            iz j = i;
            for (; j>=gap && a[j-gap]>v; j -= gap) {
                a[j] = a[j-gap];
            }
            a[j] = v;
        }
    }
}

// Mark the breakpoints' sites in the instance, unmarking the old ones.
static void applymarks(Dap *d)
{
    if (!d->inst) {
        return;
    }
    for (iz i = 0; i < d->nmarked; i++) {
        swashm_debugmark(d->inst, d->marked[i], 0);
    }
    Bps *sets[] = {&d->lbps, &d->fbps, &d->ibps};
    iz  n      = 0;
    for (i32 s = 0; s < 3; s++) {
        n += sets[s]->n;
    }
    d->markarena.beg = d->bpbase + 3*BPCAP;
    iz *sites = alloc<iz>(&d->markarena, n);
    n = 0;
    for (i32 s = 0; s < 3; s++) {
        for (iz i = 0; i < sets[s]->n; i++) {
            if (sets[s]->bps[i].site >= 0) {
                sites[n++] = sets[s]->bps[i].site;
            }
        }
    }
    sortsites(sites, n);
    iz m = 0;
    for (iz i = 0; i < n; i++) {
        if (!m || sites[m-1]!=sites[i]) {
            sites[m++] = sites[i];
            swashm_debugmark(d->inst, sites[i], SWASHM_MARK_BREAK);
        }
    }
    d->marked  = sites;
    d->nmarked = m;
}

static b32 ismarked(Dap *d, iz site)
{
    for (iz lo = 0, hi = d->nmarked; lo < hi;) {
        iz mid = lo + (hi - lo)/2;
        if (d->marked[mid] == site) {
            return 1;
        } else if (d->marked[mid] < site) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return 0;
}

static void jsource(Dap *d, Out *o)
{
    jkey(o, "source");
    jopen(o, '{');
    jkstr(o, "name", d->srcname);
    jkint(o, "sourceReference", 1);
    jclose(o, '}');
}

// A breakpoint as the responses list it
static void jbp(Dap *d, Out *o, Bp *b)
{
    jopen(o, '{');
    jkint(o, "id", b->id);
    jkbool(o, "verified", b->site >= 0);
    if (b->site >= 0) {
        iz line = lineof(d->listing, b->site);
        if (line >= 0) {
            jkint(o, "line", line + d->line1);
            jsource(d, o);
        }
        jkey(o, "instructionReference");
        jhex(o, (u64)b->site);
    } else {
        jkstr(o, "message", b->message);
    }
    jclose(o, '}');
}

// The arena for a kind of breakpoint's new set (0 lines, 1 functions,
// 2 instructions), emptied: the set it held is replaced. Scratch for a
// set only replied to.
static Arena *bparena(Dap *d, i32 kind, b32 install)
{
    if (!install) {
        return &d->scratch;
    }
    d->bparena[kind].beg = d->bpbase + kind*BPCAP;
    return d->bparena + kind;
}

// Breakpoints for a request: n of them, at most BPMAX (the requests'
// size bounds it), in a.
static Bp *newbps(Dap *d, Arena *a, iz n)
{
    assert(n <= BPMAX);
    Bp *bps = alloc<Bp>(a, n);
    for (iz i = 0; i < n; i++) {
        bps[i].id   = ++d->nextbp;
        bps[i].site = -1;
    }
    return bps;
}

// The site at or after offset in its function, or the reason there is
// none: the rest of a function may never run.
static void resolve(Dap *d, Bp *b, iz offset)
{
    Listing    *l    = d->listing;
    iz          i    = offset<0 ? l->ninsts : instat(l, offset);
    swashm_Size site = -1;
    if (i < l->ninsts) {
        swashm_Module   *m  = d->prog.module;
        swashm_DebugFunc df = swashm_debugfunc(m, l->ifunc[i]);
        site = swashm_debugsite(m, offset);
        site = site < df.body+df.size ? site : -1;
    }
    b->site    = site;
    b->message = site<0 ? Str("no instruction there runs") : Str{};
}

static void setbreakpoints(Dap *d, Req *r)
{
    Json *src   = jsonget(r->args, "source");
    Json *list  = jsonget(r->args, "breakpoints");
    i64   ref   = jsonint(src, "sourceReference", 0);
    b32   ours  = d->listing && (ref==1 ||
                  (!ref && jsonstr(src, "name")==d->srcname));
    iz   n     = list && list->type==JSON_ARRAY ? list->len : 0;
    Bp   *bps   = newbps(d, bparena(d, 0, ours), n);
    Json *j     = n ? list->child : 0;
    for (iz i = 0; i < n; i++, j = j->next) {
        iz line = clampiz(jsonint(j, "line", -1)) - d->line1;
        if (!d->listing) {
            bps[i].message = "no program yet";
        } else if (!ours) {
            bps[i].message = "not swashm-wasi's listing";
        } else if (jsonget(j, "condition") || jsonget(j, "hitCondition") ||
                   jsonget(j, "logMessage")) {
            bps[i].message = "no conditions or log points";
        } else {
            Listing *l = d->listing;
            iz      k = 0;         // the first instruction on the line or after
            for (iz lo = 0, hi = l->ninsts; lo < hi;) {
                iz mid = lo + (hi - lo)/2;
                if (l->iline[mid] < line) {
                    lo = k = mid + 1;
                } else {
                    hi = mid;
                }
            }
            resolve(d, bps+i, k<l->ninsts && line>=0 ? l->ioff[k] : -1);
        }
    }
    if (ours) {
        d->lbps = {bps, n};
        applymarks(d);
    }
    Out *o = reply(d, r);
    jkey(o, "breakpoints");
    jopen(o, '[');
    for (iz i = 0; i < n; i++) {
        jbp(d, o, bps+i);
    }
    jclose(o, ']');
    endreply(d, o);
}

static void setfunctionbreakpoints(Dap *d, Req *r)
{
    Json *list = jsonget(r->args, "breakpoints");
    iz   n    = list && list->type==JSON_ARRAY ? list->len : 0;
    Bp   *bps  = newbps(d, bparena(d, 1, d->listing!=0), n);
    Json *j    = n ? list->child : 0;
    for (iz i = 0; i < n; i++, j = j->next) {
        Str name = jsonstr(j, "name");  // null data if not a string
        iz  f    = d->listing && name.data ? findfunc(d, name) : -1;
        if (!d->listing) {
            bps[i].message = "no program yet";
        } else if (jsonget(j, "condition") || jsonget(j, "hitCondition")) {
            bps[i].message = "no conditions";
        } else if (f < 0) {
            bps[i].message = "no such function";
        } else if (f < d->names->nimports) {
            bps[i].message = "an import, not in Wasm";
        } else {
            resolve(d, bps+i, swashm_debugfunc(d->prog.module, (i32)f).start);
        }
    }
    if (d->listing) {
        d->fbps = {bps, n};
        applymarks(d);
    }
    Out *o = reply(d, r);
    jkey(o, "breakpoints");
    jopen(o, '[');
    for (iz i = 0; i < n; i++) {
        jbp(d, o, bps+i);
    }
    jclose(o, ']');
    endreply(d, o);
}

static void setinstructionbreakpoints(Dap *d, Req *r)
{
    Json *list = jsonget(r->args, "breakpoints");
    iz   n    = list && list->type==JSON_ARRAY ? list->len : 0;
    Bp   *bps  = newbps(d, bparena(d, 2, d->listing!=0), n);
    Json *j    = n ? list->child : 0;
    for (iz i = 0; i < n; i++, j = j->next) {
        iz at = clampiz(parsenum(jsonstr(j, "instructionReference")));
        at    = at<0 ? at : at + clampiz(jsonint(j, "offset", 0));
        if (!d->listing) {
            bps[i].message = "no program yet";
        } else if (jsonget(j, "condition") || jsonget(j, "hitCondition")) {
            bps[i].message = "no conditions";
        } else {
            resolve(d, bps+i, at);
        }
    }
    if (d->listing) {
        d->ibps = {bps, n};
        applymarks(d);
    }
    Out *o = reply(d, r);
    jkey(o, "breakpoints");
    jopen(o, '[');
    for (iz i = 0; i < n; i++) {
        jbp(d, o, bps+i);
    }
    jclose(o, ']');
    endreply(d, o);
}

static void setexceptionbreakpoints(Dap *d, Req *r)
{
    d->ftrap = d->fthrow = d->funcaught = d->ffuel = 0;
    iz   n      = 0;
    Str   keys[] = {"filters", "filterOptions"};
    for (i32 k = 0; k < 2; k++) {
        Json *list = jsonget(r->args, keys[k]);
        for (Json *j = list && list->type==JSON_ARRAY ? list->child : 0;
             j; j = j->next, n++) {
            Str f = k ? jsonstr(j, "filterId") :
                    j->type==JSON_STRING ? j->str : Str{};
            d->ftrap     |= f == Str("trap");
            d->fthrow    |= f == Str("throw");
            d->funcaught |= f == Str("uncaught");
            d->ffuel     |= f == Str("fuel");
        }
    }
    Out *o = reply(d, r);
    jkey(o, "breakpoints");
    jopen(o, '[');
    for (iz i = 0; i < n; i++) {
        jopen(o, '{');
        jkbool(o, "verified", 1);
        jclose(o, '}');
    }
    jclose(o, ']');
    endreply(d, o);
}


// Views, valid while stopped: in the hook, or outside it on an exec
// suspended in a host function

static iz nframes(Dap *d)
{
    return swashm_debugframes(d->exec, 0, 0);
}

// The frames, up to cap of them in scratch, where all fit: an exec has
// 16,384 frame records by default. The count, all.
static swashm_DebugFrame *frames(Dap *d, iz cap, iz *n)
{
    iz all = nframes(d);
    cap    = cap<all ? cap : all;
    swashm_DebugFrame *f = alloc<swashm_DebugFrame>(&d->scratch, cap);
    swashm_debugframes(d->exec, f, cap);
    *n = all;
    return f;
}

// Depth in Wasm frames, as steps count it: host functions aside.
static iz wasmdepth(Dap *d)
{
    Arena keep = d->scratch;
    iz   all  = nframes(d);
    iz   n    = 0;
    if (!fits<swashm_DebugFrame>(&d->scratch, all)) {
        return all;                 // too deep to tell host frames apart
    }
    swashm_DebugFrame *f = frames(d, all, &n);
    iz depth = n;
    for (iz i = 0; i < n; i++) {
        depth -= f[i].frame.funcidx < 0;
    }
    d->scratch = keep;
    return depth;
}

static void putval(Dap *d, Out *o, swashm_Val v)
{
    swashm_Type t = v.type;
    if (t & SWASHM_CONCRETE) {
        iz i = swashm_moduletypeof(d->inst, t);
        t = swashm_moduletype(d->prog.module, i).kind==SWASHM_DEF_FUNC
          ? SWASHM_FUNCREF : SWASHM_ANYREF;
    }
    switch ((u8)t) {
    case SWASHM_I32:
        puti64(o, v.as.i32);
        put(o, " (");
        puthex(o, (u32)v.as.i32, 8);
        putbyte(o, ')');
        return;
    case SWASHM_I64:
        puti64(o, v.as.i64);
        put(o, " (");
        puthex(o, (u64)v.as.i64, 16);
        putbyte(o, ')');
        return;
    case SWASHM_F32:
        putfloat(o, v.as.f32, 1);
        put(o, " (");
        puthex(o, v.as.f32, 8);
        putbyte(o, ')');
        return;
    case SWASHM_F64:
        putfloat(o, v.as.f64, 0);
        put(o, " (");
        puthex(o, v.as.f64, 16);
        putbyte(o, ')');
        return;
    case SWASHM_V128:
        put(o, "i32x4");
        for (i32 i = 0; i < 4; i++) {
            u8 *p = v.as.v128.bytes + 4*i;
            putbyte(o, ' ');
            puthex(o, ld32(p), 8);
        }
        return;
    case SWASHM_FUNCREF:
    case SWASHM_NULLFUNCREF: {      // as frames name it
        i32 f = swashm_funcinfo(v.as.func).funcidx;
        if (!v.as.func) {
            put(o, "null");
        } else if (f >= 0) {
            putfunc(d, o, f);
        } else {
            puthost(d, o, v.as.func);
        }
    } return;
    case SWASHM_EXTERNREF:
        if ((v.as.ref & 3) == 2) {
            put(o, "extern ");
            puthex(o, swashm_externpayload(v.as.ref), 1);
            return;
        }                           // else null, or made from an anyref
        break;
    }
    b32 exn = (u8)t==SWASHM_EXNREF || (u8)t==SWASHM_NULLEXNREF;
    if (!v.as.ref) {
        put(o, "null");
    } else if (!exn && swashm_gckind(d->prog.store, v.as.ref)==SWASHM_GC_I31) {
        put(o, "i31 ");
        puti64(o, swashm_i31value(v.as.ref, 1));
    } else {
        put(o, "ref ");
        puthex(o, v.as.ref, 1);
    }
}

static void jvar(Dap *d, Out *o, Str name, swashm_Val v, Arena *a)
{
    Out *t = newout(a, 128);
    jopen(o, '{');
    jkstr(o, "name", name);
    putval(d, t, v);
    jkstr(o, "value", outstr(t));
    t->len = 0;                     // the type, by the module's index of it
    iz i = swashm_moduletypeof(d->inst, v.type);
    puttype(t, i<0 ? v.type : (u32)v.type | (u64)i<<32);
    jkstr(o, "type", outstr(t));
    jkint(o, "variablesReference", 0);
    jclose(o, '}');
}

static Str numname(Arena *a, Str prefix, i64 i)
{
    Out *t = newout(a, 32);
    put(t, prefix);
    puti64(t, i);
    return outstr(t);
}

static void stacktrace(Dap *d, Req *r)
{
    iz start  = clampiz(jsonint(r->args, "startFrame", 0));
    iz levels = clampiz(jsonint(r->args, "levels", 0));
    iz all    = nframes(d);
    start      = start<0 ? 0 : start>all ? all : start;
    iz count  = levels>0 ? levels : LISTMAX;
    count      = count<all-start ? count : all-start;
    count      = count<LISTMAX ? count : LISTMAX;
    if (!fits<swashm_DebugFrame>(&d->scratch, start+count)) {
        refuse(d, r, "too many frames");
        return;
    }
    swashm_DebugFrame *f = frames(d, start+count, &all);
    Out *o = reply(d, r);
    jkey(o, "stackFrames");
    jopen(o, '[');
    for (iz i = start; i < start+count; i++) {
        swashm_Frame *fr = &f[i].frame;
        Out *name = newout(&d->scratch, 64);
        if (fr->funcidx >= 0) {
            putfunc(d, name, fr->funcidx);
        } else {
            puthost(d, name, fr->func);
        }
        jopen(o, '{');
        jkint(o, "id", i+1);
        jkstr(o, "name", outstr(name));
        iz line = fr->funcidx>=0 && fr->offset>=0 ?
                   lineof(d->listing, fr->offset) : -1;
        if (line >= 0) {
            jsource(d, o);
            jkint(o, "line", line + d->line1);
        } else {
            jkint(o, "line", 0);
        }
        jkint(o, "column", d->col1);
        if (fr->offset >= 0) {
            jkey(o, "instructionPointerReference");
            jhex(o, (u64)fr->offset);
        }
        if (fr->funcidx < 0) {
            jkstr(o, "presentationHint", "label");
        }
        jclose(o, '}');
    }
    jclose(o, ']');
    jkint(o, "totalFrames", all);
    endreply(d, o);
}

enum {                              // variables references: per frame
    V_LOCALS = 1,
    V_STACK,
    V_GLOBALS,
    V_FUEL,
    V_KINDS  = 4,
};

static void scopes(Dap *d, Req *r)
{
    iz id = clampiz(jsonint(r->args, "frameId", 0));
    iz n  = 0;
    swashm_DebugFrame *f = id>0 ? frames(d, id, &n) : 0;
    if (!f || id>n) {
        refuse(d, r, "no such frame");
        return;
    }
    swashm_DebugFrame *fr = f + id - 1;
    iz base = (id - 1)*V_KINDS;
    Out *o   = reply(d, r);
    jkey(o, "scopes");
    jopen(o, '[');
    if (fr->debug && fr->nlocals>=0) {
        jopen(o, '{');
        jkstr(o, "name", "Locals");
        jkstr(o, "presentationHint", "locals");
        jkint(o, "variablesReference", base + V_LOCALS);
        jkint(o, "namedVariables", fr->nlocals);
        jkbool(o, "expensive", 0);
        jclose(o, '}');
        jopen(o, '{');
        jkstr(o, "name", "Stack");
        jkint(o, "variablesReference", base + V_STACK);
        jkbool(o, "expensive", 0);
        jclose(o, '}');
    }
    if (d->inst) {
        jopen(o, '{');
        jkstr(o, "name", "Globals");
        jkint(o, "variablesReference", base + V_GLOBALS);
        jkbool(o, "expensive", 0);
        jclose(o, '}');
    }
    jopen(o, '{');
    jkstr(o, "name", "Fuel");
    jkint(o, "variablesReference", base + V_FUEL);
    jkbool(o, "expensive", 0);
    jclose(o, '}');
    jclose(o, ']');
    endreply(d, o);
}

static i64 fuelof(Dap *d)
{
    return swashm_fuel(d->exec);
}

static void putfuel(Dap *d, Out *o)
{
    if (d->prog.w->unlimited) {
        put(o, "unlimited");
    } else {
        puti64(o, fuelof(d));
    }
}

static void variables(Dap *d, Req *r)
{
    iz ref   = clampiz(jsonint(r->args, "variablesReference", 0));
    iz start = clampiz(jsonint(r->args, "start", 0));
    iz count = clampiz(jsonint(r->args, "count", 0));
    iz frame = (ref - 1) / V_KINDS;
    i32 kind  = (i32)((ref - 1) % V_KINDS) + 1;
    iz n     = 0;
    swashm_DebugFrame *f = ref>0 ? frames(d, frame+1, &n) : 0;
    if (!f || frame>=n) {
        refuse(d, r, "no such variables");
        return;
    }
    iz func = f[frame].frame.funcidx;
    start = start<0 ? 0 : start;
    count = count>0 && count<LISTMAX ? count : LISTMAX;

    Out *o = reply(d, r);
    jkey(o, "variables");
    jopen(o, '[');
    swashm_Val *vals = 0;
    iz         nv   = 0;
    if (kind==V_LOCALS || kind==V_STACK) {
        // Room for what is asked for, or for all there can be: to ask for
        // the count first would validate a long function twice
        iz room = kind==V_LOCALS ? f[frame].nlocals : (iz)OPERANDMAX;
        room = room>0 ? room : 0;
        room = room<start+count ? room : start+count;
        vals = alloc<swashm_Val>(&d->scratch, room);
        nv = kind==V_LOCALS
           ? swashm_debuglocals(d->exec, frame, vals, room)
           : swashm_debugstack(d->exec, frame, vals, room,
                               {d->views.beg, d->views.end});
        nv = nv<room ? nv : room;   // -1 for a frame that has none
        for (iz i = start; i < nv; i++) {
            Arena tmp  = d->scratch;
            Out  *name = newout(&tmp, 64);
            Str   ln   = kind==V_LOCALS && func>=0 && func<d->names->nfuncs
                         ? namein(d->names->locals+func, (u32)i) : Str{};
            putref(name, ln, (u64)i);
            jvar(d, o, outstr(name), vals[i], &tmp);
        }
    } else if (kind == V_GLOBALS) {
        for (iz i = 0; i < (1<<20); i++) {
            swashm_Global *g = swashm_globalof(d->inst, (i32)i);
            if (!g) {
                break;
            } else if (i<start || i>=start+count) {
                continue;
            }
            Arena tmp  = d->scratch;
            Out  *name = newout(&tmp, 64);
            putref(name, namein(&d->names->globals, (u32)i), (u64)i);
            iz k = globexport(d, (u64)i);
            if (k >= 0) {
                put(name, " \"");
                put(name, showname(&tmp, d->exports[k].name));
                putbyte(name, '"');
            }
            jvar(d, o, outstr(name), swashm_globalget(g), &tmp);
        }
        for (i32 i = 0; i < (1<<16); i++) {
            swashm_Memory *mem = swashm_memoryof(d->inst, i);
            if (!mem) {
                break;
            }
            Arena tmp = d->scratch;
            Out  *v   = newout(&tmp, 64);
            u64   len = (u64)swashm_membytes(mem).len;
            putu64(v, len >> 16);
            put(v, " pages");
            jopen(o, '{');
            jkstr(o, "name", numname(&tmp, "memory ", i));
            jkstr(o, "value", outstr(v));
            jkstr(o, "type", "memory");
            jkint(o, "variablesReference", 0);
            jkstr(o, "memoryReference", numname(&tmp, "mem", i));
            jclose(o, '}');
        }
    } else {
        Out *v = newout(&d->scratch, 64);
        putfuel(d, v);
        jopen(o, '{');
        jkstr(o, "name", "fuel");
        jkstr(o, "value", outstr(v));
        jkint(o, "variablesReference", 0);
        jclose(o, '}');
        if (d->stop==WHY_FUEL && d->ev) {
            v->len = 0;
            puti64(v, d->ev->need);
            jopen(o, '{');
            jkstr(o, "name", "need");
            jkstr(o, "value", outstr(v));
            jkint(o, "variablesReference", 0);
            jclose(o, '}');
        }
    }
    jclose(o, ']');
    endreply(d, o);
}

static Str trimspace(Str s)
{
    while (s.len && (s[0]==' ' || s[0]=='\t')) s = cuthead(s, 1);
    while (s.len && (s[s.len-1]==' ' || s[s.len-1]=='\t')) s.len--;
    return s;
}

static void evaluate(Dap *d, Req *r)
{
    Str e = trimspace(jsonstr(r->args, "expression"));
    if (takehead(e, e.len<4 ? e.len : 4) == Str("fuel")) {
        Str rest = trimspace(cuthead(e, 4));
        Str arg  = {};
        i64 add  = -1;
        i64 set  = -1;
        if (rest.len>=2 && rest[0]=='+' && rest[1]=='=') {
            add = parsenum(arg = trimspace(cuthead(rest, 2)));
        } else if (rest.len && rest[0]=='=') {
            set = parsenum(arg = trimspace(cuthead(rest, 1)));
        }
        b32 unlimited = arg == Str("unlimited");
        if (rest.len && add<0 && set<0 && !unlimited) {
            refuse(d, r, "fuel = N, fuel += N or fuel = unlimited");
            return;
        }
        Wasi *w = d->prog.w;
        if (unlimited) {
            w->unlimited = 1;
            swashm_setfuel(d->exec, SWASHM_FUELMAX);
        } else if (add>=0 && !w->unlimited) {
            i64 fuel = fuelof(d);
            swashm_setfuel(d->exec, fuel > SWASHM_FUELMAX-add ?
                                    SWASHM_FUELMAX : fuel+add);
        } else if (set >= 0) {
            w->unlimited = 0;
            swashm_setfuel(d->exec, set);
        }
        Out *v = newout(&d->scratch, 64);
        putfuel(d, v);
        Out *o = reply(d, r);
        jkstr(o, "result", outstr(v));
        jkint(o, "variablesReference", 0);
        endreply(d, o);
        return;
    }
    refuse(d, r, "only fuel, fuel = N and fuel += N");
}

static Str trapname(i32 trap)
{
    switch (trap) {
    case SWASHM_TRAP_UNREACHABLE:   return "unreachable";
    case SWASHM_TRAP_MEMORY:        return "out of bounds memory access";
    case SWASHM_TRAP_TABLE:         return "out of bounds table access";
    case SWASHM_TRAP_UNDEFINED:     return "undefined element";
    case SWASHM_TRAP_UNINITIALIZED: return "uninitialized element";
    case SWASHM_TRAP_SIGNATURE:     return "indirect call type mismatch";
    case SWASHM_TRAP_DIVZERO:       return "integer divide by zero";
    case SWASHM_TRAP_OVERFLOW:      return "integer overflow";
    case SWASHM_TRAP_CONVERSION:    return "invalid conversion to integer";
    case SWASHM_TRAP_NULLFUNC:      return "null function reference";
    case SWASHM_TRAP_NULLREF:       return "null reference";
    case SWASHM_TRAP_NULLEXN:       return "null exception reference";
    case SWASHM_TRAP_CAST:          return "cast failure";
    case SWASHM_TRAP_ARRAY:         return "out of bounds array access";
    case SWASHM_TRAP_NULLSTRUCT:    return "null structure reference";
    case SWASHM_TRAP_NULLARRAY:     return "null array reference";
    case SWASHM_TRAP_NULLI31:       return "null i31 reference";
    }
    return "trap";
}

// The stop's exception, described
static Str describe(Dap *d, Arena *a)
{
    swashm_DebugEvent *e = d->ev;
    Out *o = newout(a, 64);
    switch (d->stop) {
    case WHY_TRAP:
        if (e->status == SWASHM_TRAP) {
            put(o, e->message.len ? fromswashm(e->message)
                                  : trapname(e->trap));
        } else {
            put(o, fromswashm(swashm_statusname(e->status)));
        }
        break;
    case WHY_THROW:
    case WHY_UNCAUGHT: {
        put(o, d->stop==WHY_THROW ? Str("exception thrown")
                                  : Str("exception thrown, uncaught"));
        swashm_Val vals[8];
        iz n = swashm_debugpayload(d->exec, vals, countof(vals));
        for (iz i = 0; i<n && i<countof(vals); i++) {
            put(o, i ? Str(", ") : Str(": "));
            putval(d, o, vals[i]);
        }
        if (n > countof(vals)) {
            put(o, ", ...");
        }
    } break;
    case WHY_FUEL:
        put(o, "out of fuel: the next step needs ");
        puti64(o, e->need);
        break;
    }
    return outstr(o);
}

static Str filtername(i32 stop)
{
    switch (stop) {
    case WHY_TRAP:     return "trap";
    case WHY_THROW:    return "throw";
    case WHY_UNCAUGHT: return "uncaught";
    case WHY_FUEL:     return "fuel";
    }
    return {};
}

static void exceptioninfo(Dap *d, Req *r)
{
    Str id = filtername(d->stop);
    if (!id.data) {
        refuse(d, r, "not stopped at an exception");
        return;
    }
    Out *o = reply(d, r);
    jkstr(o, "exceptionId", id);
    jkstr(o, "description", describe(d, &d->scratch));
    jkstr(o, "breakMode", d->stop==WHY_UNCAUGHT ? Str("unhandled")
                                                 : Str("always"));
    endreply(d, o);
}

static void readmemory(Dap *d, Req *r)
{
    Str ref    = jsonstr(r->args, "memoryReference");
    i64 index  = ref.len>3 && takehead(ref, 3)==Str("mem") ?
                 parsenum(cuthead(ref, 3)) : -1;
    i64 offset = jsonint(r->args, "offset", 0);
    i64 count  = jsonint(r->args, "count", 0);
    swashm_Memory *mem = index>=0 && index<(1<<16) && d->inst ?
                         swashm_memoryof(d->inst, (i32)index) : 0;
    if (!mem) {
        refuse(d, r, "no such memory: mem0, mem1, ...");
        return;
    } else if (offset<0 || count<0 || count>READMAX) {
        refuse(d, r, "offset or count out of range");
        return;
    }
    Str bytes = fromswashm(swashm_membytes(mem));
    i64 have  = offset>=bytes.len ? 0 : bytes.len-offset;
    have      = have<count ? have : count;
    Out *o    = reply(d, r);
    jkey(o, "address");
    jhex(o, (u64)offset);
    jkint(o, "unreadableBytes", count - have);
    jkey(o, "data");
    jsep(o);
    putbyte(o, '"');
    static u8 const b64[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    u8 *p = bytes.data + (have ? offset : 0);
    for (i64 i = 0; i < have; i += 3) {
        u32 v = (u32)p[i] << 16;
        v    |= i+1<have ? (u32)p[i+1] << 8 : 0;
        v    |= i+2<have ? (u32)p[i+2]      : 0;
        u8 q[4] = {b64[v>>18], b64[v>>12 & 63],
                   i+1<have ? b64[v>>6 & 63] : (u8)'=',
                   i+2<have ? b64[v    & 63] : (u8)'='};
        put(o, {q, 4});
    }
    putbyte(o, '"');
    endreply(d, o);
}

static void disassemble(Dap *d, Req *r)
{
    Listing *l     = d->listing;
    iz      at    = clampiz(parsenum(jsonstr(r->args, "memoryReference")));
    iz      count = clampiz(jsonint(r->args, "instructionCount", 0));
    if (at < 0) {
        refuse(d, r, "memoryReference: an offset in the module");
        return;
    }
    at += clampiz(jsonint(r->args, "offset", 0));
    count  = count<0 ? 0 : count<LISTMAX ? count : LISTMAX;
    iz k  = instat(l, at) + clampiz(jsonint(r->args, "instructionOffset", 0));
    iz end = l->ninsts ? l->ioff[l->ninsts-1] + l->ilen[l->ninsts-1] : 0;

    Out *o = reply(d, r);
    jkey(o, "instructions");
    jopen(o, '[');
    for (iz i = 0; i < count; i++, k++) {
        jopen(o, '{');
        if (k<0 || k>=l->ninsts) {
            iz addr = k<0 ? (l->ninsts ? l->ioff[0] : 0) + k
                           : end + (k - l->ninsts);
            jkey(o, "address");
            jhex(o, (u64)(addr<0 ? 0 : addr));
            jkstr(o, "instruction", "");
            jkstr(o, "presentationHint", "invalid");
            jclose(o, '}');
            continue;
        }
        Arena tmp = d->scratch;
        Out  *t   = newout(&tmp, 128);
        jkey(o, "address");
        jhex(o, (u64)l->ioff[k]);
        for (iz b = 0; b < l->ilen[k]; b++) {
            if (b == BYTESMAX) {
                put(t, " ...");
                break;
            } else if (b) {
                putbyte(t, ' ');
            }
            u8 c = d->wasm[l->ioff[k] + b];
            putbyte(t, (u8)"0123456789abcdef"[c>>4]);
            putbyte(t, (u8)"0123456789abcdef"[c&15]);
        }
        jkstr(o, "instructionBytes", outstr(t));
        t->len = 0;
        disasm(t, d->opmap, d->names, l->ifunc[k], d->wasm, l->ioff[k]);
        if (t->len > INSTMAX) {     // br_table's targets, long names
            for (t->len = INSTMAX; (t->data[t->len]&0xc0)==0x80; t->len--) {}
            put(t, "...");
        }
        jkstr(o, "instruction", outstr(t));
        if (!k || l->ifunc[k-1]!=l->ifunc[k]) {
            t->len = 0;
            putfunc(d, t, l->ifunc[k]);
            jkstr(o, "symbol", outstr(t));
        }
        jsource(d, o);
        jkint(o, "line", l->iline[k] + d->line1);
        jclose(o, '}');
    }
    jclose(o, ']');
    endreply(d, o);
}

static void source(Dap *d, Req *r)
{
    i64 ref = jsonint(r->args, "sourceReference", 0);
    ref     = ref ? ref : jsonint(jsonget(r->args, "source"),
                                  "sourceReference", 0);
    if (ref!=1 || !d->listing) {
        refuse(d, r, "no such source");
        return;
    }
    // As big as the listing's text escaped, in a block of its own
    iz    max = (iz)((uz)-1 >> 2);
    if (d->listing->text.len > (max - (1<<12))/12) {
        refuse(d, r, "out of memory for the listing");
        return;
    }
    iz    len = 6*d->listing->text.len + (1<<12);
    byte *mem = os_alloc(2*len);
    if (!mem) {
        refuse(d, r, "out of memory for the listing");
        return;
    }
    Arena keep     = d->sendarena;
    byte *keepbase = d->sendbase;
    d->sendarena   = {mem, mem+2*len};
    d->sendbase    = mem;
    d->sendcap     = len;
    Out *o = reply(d, r);
    jkstr(o, "content", d->listing->text);
    jkstr(o, "mimeType", "text/x-wasm");
    endreply(d, o);
    d->sendarena = keep;
    d->sendbase  = keepbase;
    d->sendcap   = 0;
    os_free(mem, 2*len);
}


// Launch

static Str basename(Str path)
{
    for (iz i = path.len-1; i >= 0; i--) {
        if (path[i]=='/' || path[i]=='\\') {
            return cuthead(path, i+1);
        }
    }
    return path;
}

// Launch's arguments over the command line's, copied into perm. Null
// data on success, else why not.
static Str launchoptions(Dap *d, Json *a, Options *o)
{
    Arena *perm = &d->perm;
    *o = *d->defaults;

    // One of another type would be as good as missing: say so
    static struct {
        Str key;
        u8  type;
        u8  also;
        Str what;
    } types[] = {
        {"program",     JSON_STRING, JSON_NULL,  " is not a string"},
        {"stdin",       JSON_STRING, JSON_NULL,  " is not a string"},
        {"args",        JSON_ARRAY,  JSON_NULL,  " is not an array"},
        {"mounts",      JSON_ARRAY,  JSON_NULL,  " is not an array"},
        {"stopOnEntry", JSON_TRUE,   JSON_FALSE, " is not true or false"},
        {"noDebug",     JSON_TRUE,   JSON_FALSE, " is not true or false"},
    };
    for (iz i = 0; i < countof(types); i++) {
        Json *j = jsonget(a, types[i].key);
        if (j && j->type!=JSON_NULL && j->type!=types[i].type &&
            j->type!=types[i].also) {
            Str r = concat(&d->scratch, "launch: ", types[i].key);
            return concat(&d->scratch, r, types[i].what);
        }
    }

    // Without a program, the command line's, with its arguments unless
    // there are some
    Str   program = jsonstr(a, "program");
    Json *args    = jsonget(a, "args");
    args = args && args->type==JSON_ARRAY ? args : 0;
    if (program.data) {
        o->path = dupstr(perm, program);
    } else if (!o->path.data) {
        return "launch: no program";
    }
    if (program.data || args) {
        o->args    = alloc<Str>(perm, (args ? args->len : 0) + 1);
        o->nargs   = 1;
        o->args[0] = o->path;
        for (Json *j = args ? args->child : 0; j; j = j->next) {
            if (j->type != JSON_STRING) {
                return "launch: args holds a non-string";
            }
            o->args[o->nargs++] = dupstr(perm, j->str);
        }
    }

    Json *mounts = jsonget(a, "mounts");
    if (mounts && mounts->type==JSON_ARRAY) {
        Mount *m = alloc<Mount>(perm, o->nmounts + mounts->len);
        for (i32 i = 0; i < o->nmounts; i++) {
            m[i] = o->mounts[i];
        }
        for (Json *j = mounts->child; j; j = j->next) {
            Mount *mt = m + o->nmounts++;
            if (j->type == JSON_STRING) {
                *mt = parsemount(perm, j->str);
            } else {
                // Not read-write for a readOnly misspelled or misset
                for (Json *k = j->type==JSON_OBJECT ? j->child : 0; k;
                     k = k->next) {
                    b32 str = k->key==Str("host") || k->key==Str("guest");
                    b32 ok  = k->type==JSON_STRING ? str :
                              k->type==JSON_TRUE || k->type==JSON_FALSE ?
                              k->key==Str("readOnly") : k->type==JSON_NULL;
                    if (!ok) {
                        return "launch: a mount takes host and guest, "
                               "strings, and readOnly, true or false";
                    }
                }
                mt->host  = jsonstr(j, "host");
                mt->guest = jsonstr(j, "guest");
                mt->guest = mt->guest.data ? mt->guest
                                           : guestname(perm, mt->host);
                mt->ro    = jsonbool(j, "readOnly", 0);
            }
            if (!mt->host.len || !mt->guest.len) {
                return "launch: a mount needs a host directory";
            }
            mt->host  = dupstr(perm, mt->host);
            mt->guest = dupstr(perm, mt->guest);
        }
        o->mounts = m;
    }

    Json *env = jsonget(a, "env");
    if (env && (env->type==JSON_OBJECT || env->type==JSON_ARRAY)) {
        Str *e = alloc<Str>(perm, o->nenvs + env->len);
        for (i32 i = 0; i < o->nenvs; i++) {
            e[i] = o->envs[i];
        }
        for (Json *j = env->child; j; j = j->next) {
            Str v = j->type==JSON_STRING ? j->str : Str{};
            if (env->type == JSON_OBJECT) {
                if (!j->key.len || j->type==JSON_STRING) {
                    v = concat(perm, concat(perm, j->key, "="), v);
                } else if (j->type == JSON_NULL) {
                    v = j->key;
                } else {
                    return "launch: env values are strings or null";
                }
            }
            if (!v.len || v[0]=='=' || findbyte(v, 0)>=0) {
                return "launch: env holds an invalid variable";
            }
            e[o->nenvs++] = dupstr(perm, v);
        }
        o->envs = e;
    } else if (env && env->type!=JSON_NULL) {
        return "launch: env is not an object";
    }

    // As a path or an argument, cut short there without a word
    b32 nul = findbyte(o->path, 0)>=0 || findbyte(jsonstr(a, "stdin"), 0)>=0;
    for (i32 i = 0; i < o->nargs; i++) {
        nul |= findbyte(o->args[i], 0) >= 0;
    }
    for (i32 i = 0; i < o->nmounts; i++) {
        nul |= findbyte(o->mounts[i].host,  0) >= 0;
        nul |= findbyte(o->mounts[i].guest, 0) >= 0;
    }
    if (nul) {
        return "launch: a path or an argument holds a NUL";
    }

    i64 fuel = jsonint(a, "fuel", -1);
    if (jsonget(a, "fuel") && fuel<0) {
        return "launch: fuel is a non-negative integer";
    } else if (fuel >= 0) {
        o->fuel = fuel;
    }
    return {};
}

// Give back a failed launch's stdin, os_readfile's.
static void dropstdin(Dap *d)
{
    if (d->stdinbytes.data) {
        os_free((byte *)d->stdinbytes.data, d->stdinbytes.len+1);
    }
    d->stdinbytes = {};
}

static Count dapio(void *, i32 stream, Iov *, i32 n, i64 timeout);

// Launch, or say why not. A failed launch gives back what it took, but
// for a listing out of memory: the program set up is kept.
static Str dolaunch(Dap *d, Req *r)
{
    Json   *a = r->args;
    Options o = {};
    Str     why = launchoptions(d, a, &o);
    if (why.data) {
        return why;
    }
    d->opt         = o;
    d->stoponentry = jsonbool(a, "stopOnEntry", 0);
    d->nodebug     = jsonbool(a, "noDebug", 0);

    d->stdinbytes = {};
    d->stdinpos   = 0;
    Str in = jsonstr(a, "stdin");
    if (in.data) {
        d->stdinbytes = os_readfile(d->os, d->scratch, in);
        if (!d->stdinbytes.data) {
            return concat(&d->scratch, "launch: cannot read stdin ", in);
        }
    }

    // The guest's state, diagnostics captured for the reply
    Out *cap = newout(&d->scratch, 256);
    Buf *err = newbuf(&d->perm, d->os, 1<<10);
    err->sink    = capturesink;
    err->sinkctx = cap;
    // Taken once, so that a failed launch leaves them for the next
    d->wperm    = d->wperm    ? d->wperm    : os_alloc(WASIPERM);
    d->wscratch = d->wscratch ? d->wscratch : os_alloc(WASISCRATCH);
    byte *wperm    = d->wperm;
    byte *wscratch = d->wscratch;
    if (!wperm || !wscratch) {
        dropstdin(d);
        return "launch: out of memory";
    }
    Wasi *w = newwasi(d->os, {wperm, wperm+WASIPERM},
                      &d->opt, {wscratch, wscratch+WASISCRATCH}, err,
                      {dapio, d});
    Str wasm = w ? os_readfile(d->os, d->scratch, d->opt.path) : Str{};
    if (w && !wasm.data) {
        fail(err, "cannot read ", d->opt.path);
    }
    d->prog.w = w;
    if (!w || !wasm.data ||
        setup(&d->prog, &d->opt, wasm,
              d->nodebug ? 0 : SWASHM_LOAD_DEBUG, err) >= 0) {
        flush(err);
        if (w) {
            closewasi(w);           // its mounts
        }
        if (wasm.data) {
            os_free((byte *)wasm.data, wasm.len+1);
        }
        dropstdin(d);
        Str text = outstr(cap);
        if (takehead(text, text.len<13 ? text.len : 13) ==
            Str("swashm-wasi: ")) {
            text = cuthead(text, 13);
        }
        while (text.len && text[text.len-1]=='\n') text.len--;
        return concat(&d->scratch, "launch: ", text);
    }
    d->wasm  = wasm;
    os_lock(d->os);
    d->exec  = d->prog.exec;
    os_unlock(d->os);
    d->progerr          = newbuf(&d->perm, d->os, 1<<12);
    d->progerr->sink    = progsink;
    d->progerr->sinkctx = d;
    if (d->nodebug) {
        return {};                  // no listing: nothing stops it
    }

    // The listing, and what serves it
    swashm_Module *m   = d->prog.module;
    // Names, exports, lookups and the opcode map: wasm bounds the names'
    // arrays and maps, about 50 bytes of them per byte of wasm at most,
    // and the lookups, about 30
    iz             cap2 = 96*wasm.len + ((iz)1<<22);
    if (wasm.len > ((iz)((uz)-1 >> 2) - ((iz)1<<22))/96) {
        return "launch: out of memory for the listing";
    }
    byte          *lmem = os_alloc(cap2);
    iz             vlen = loadbound(d->prog.maxbody,
                                    SWASHM_LOAD_PERM_PER_BYTE_DEBUG +
                                    SWASHM_LOAD_SCRATCH_PER_BYTE,
                                    SWASHM_LOAD_SCRATCH_FIXED);
    byte          *vmem = vlen ? os_alloc(vlen) : 0;
    if (!lmem || !vmem) {
        return "launch: out of memory for the listing";
    }
    Arena la     = {lmem, lmem+cap2};
    d->views     = {vmem, vmem+vlen};
    d->opmap     = newopmap(&la);
    d->names     = newnames(&la, m, wasm);
    d->exports   = parseexports(&la, wasm, &d->nexports);
    d->funcindex = newfuncindex(&la, d->names, d->exports, d->nexports);
    d->globexps  = newglobexps(&la, d->exports, d->nexports, &d->nglobexps);
    d->srcname   = concat(&la, showname(&la, basename(d->opt.path)), ".wat");
    d->listing   = newlisting(m, d->opmap, wasm,
                              showname(&la, basename(d->opt.path)), d->names);
    if (!d->listing) {
        return "launch: out of memory for the listing";
    }
    return {};
}


// The hook

static void resume(Dap *d)
{
    os_lock(d->os);
    d->running = 1;
    if (!d->nodebug && (d->fresh || (d->head && !d->drained))) {
        swashm_debugpause(d->exec);
    }
    os_unlock(d->os);
}

static void setstep(Dap *d, i32 how)
{
    // Outside the hook, in a host function: it calls no Wasm, so every step
    // ends at the next site, after it returns
    how        = d->outside && how!=SWASHM_STEP_NONE ? SWASHM_STEP_INTO
                                                     : how;
    d->stephow = how;
    d->rearmed = 0;
    d->stepto  = 0;
    if (how==SWASHM_STEP_OVER || how==SWASHM_STEP_OUT) {
        d->stepto = wasmdepth(d) - (how==SWASHM_STEP_OUT);
    }
    // From before the first site, to it in any case: atentry says there
    // whether to stop
    swashm_debugstep(d->exec, d->entry ? SWASHM_STEP_INTO : how, 0);
}

static i32 serve(Dap *, Req *, i32 where);

// Stopped: say so, then serve requests until one resumes or aborts.
static i32 stopped(Dap *d, i32 stop)
{
    d->stop    = stop;
    d->stephow = SWASHM_STEP_NONE;
    d->rearmed = 0;

    Str reasons[] = {
        "", "entry", "breakpoint", "step", "pause", "exception",
        "exception", "exception", "exception",
    };
    Out *o = event(d, "stopped");
    jkstr(o, "reason", reasons[stop]);
    if (filtername(stop).data) {
        Arena tmp = d->scratch;
        Str   why = describe(d, &tmp);
        jkstr(o, "description", why);
        jkstr(o, "text", why);
    }
    jkint(o, "threadId", 1);
    jkbool(o, "allThreadsStopped", 1);
    if (stop == WHY_BREAK) {
        swashm_DebugFrame f0 = {};
        swashm_debugframes(d->exec, &f0, 1);
        jkey(o, "hitBreakpointIds");
        jopen(o, '[');
        Bps *sets[] = {&d->lbps, &d->fbps, &d->ibps};
        for (i32 s = 0; s < 3; s++) {
            for (i64 i = 0; i < sets[s]->n; i++) {
                if (sets[s]->bps[i].site == f0.frame.offset) {
                    jint(o, sets[s]->bps[i].id);
                }
            }
        }
        jclose(o, ']');
    }
    endreply(d, o);

    for (;;) {
        Msg *m = nextmsg(d, 1);
        if (!m) {
            d->ending = END_EOF;
            return A_ABORT;
        }
        Req r   = parsereq(d, m);
        i32 act = serve(d, &r, W_STOPPED);
        if (act==A_RESUME || act==A_ABORT) {
            d->drained = 0;
            d->stop    = WHY_NONE;
            return act;
        }
    }
}

// At an event the program doesn't stop for: answer requests in order up
// to the first that needs a stop (evaluate doesn't), which waits with all
// after it for the next stop, or makes it now if a pause follows it with
// no continue or step between: a pause after one is for the run it
// starts, while one that waits itself, sent as the program runs, would
// otherwise hold every request, pause and disconnect too, until the
// program stops by itself. A_PAUSE or A_ABORT if one asks.
static b32 isresume(Str c)
{
    return c==Str("continue") || c==Str("next") || c==Str("stepIn") ||
           c==Str("stepOut");
}

static i32 drain(Dap *d)
{
    os_lock(d->os);
    intake(d);
    Msg *list = d->head;
    d->head   = 0;
    d->tail   = &d->head;
    os_unlock(d->os);

    i32 act     = A_NONE;
    b32 wait    = 0;
    b32 resumes = 0;                // a continue or step behind the wait
    for (Msg *m = list, *next; m; m = next) {
        next = m->next;
        if (act != A_NONE) {
            requeue(d, m);
            continue;
        } else if (wait) {
            // Waiting for a stop that a pause behind it asks for: stop
            // now, and serve them all in order
            Str c = parsereq(d, m).command;
            if (c==Str("pause") && !resumes) {
                act = A_PAUSE;
            }
            resumes |= isresume(c);
            requeue(d, m);
            continue;
        }
        Req r = parsereq(d, m);
        if (r.command.data && needstop(r.command) && !d->nodebug &&
            r.command!=Str("evaluate")) {   // the fuel, in the hook
            wait = 1;               // noDebug: refused, as it never stops
            requeue(d, m);
            continue;
        }
        act = serve(d, &r, W_RUNNING);
    }
    d->drained = act == A_NONE;
    return act;
}

// Whether the site the program is at ends the step in progress.
static b32 stepdone(Dap *d)
{
    switch (d->stephow) {
    case SWASHM_STEP_INTO: return 1;
    case SWASHM_STEP_OVER:
    case SWASHM_STEP_OUT:  return wasmdepth(d) <= d->stepto;
    }
    return 0;
}

// The program's first site, which a stop out of fuel may come before. The
// stop it makes, if any.
static i32 atentry(Dap *d)
{
    d->entry = 0;
    swashm_DebugFrame f0 = {};
    swashm_debugframes(d->exec, &f0, 1);
    if (d->stoponentry) {
        d->pausereq = 0;            // the entry stop is that pause
        return WHY_ENTRY;
    } else if (d->pausereq) {       // asked for before it ran
        d->pausereq = 0;
        return WHY_PAUSE;
    } else if (ismarked(d, f0.frame.offset)) {
        return WHY_BREAK;
    }
    return stepdone(d) ? WHY_STEP : WHY_NONE;
}

static i32 stopfor(Dap *d, swashm_DebugEvent *e)
{
    if (e->event<=SWASHM_EV_PAUSE && d->entry) {
        return atentry(d);
    }
    switch (e->event) {
    case SWASHM_EV_BREAK:
        return WHY_BREAK;
    case SWASHM_EV_STEP:
        if (d->stephow==SWASHM_STEP_NONE) {
            return WHY_NONE;
        } else if (!d->rearmed || stepdone(d)) {
            return WHY_STEP;
        }
        swashm_debugstep(d->exec, SWASHM_STEP_OUT, 0);
        return WHY_NONE;
    case SWASHM_EV_PAUSE:
        if (d->pausereq) {
            d->pausereq = 0;
            return WHY_PAUSE;
        }
        return d->stephow!=SWASHM_STEP_NONE && stepdone(d) ? WHY_STEP
                                                          : WHY_NONE;
    case SWASHM_EV_FAULT:
        return d->ftrap && !d->prog.w->exited ? WHY_TRAP : WHY_NONE;
    case SWASHM_EV_THROW:
        if (e->caught) {
            return d->fthrow ? WHY_THROW : WHY_NONE;
        }
        return d->fthrow || d->funcaught ? WHY_UNCAUGHT : WHY_NONE;
    case SWASHM_EV_OUTOFFUEL:
        return d->ffuel ? WHY_FUEL : WHY_NONE;
    }
    return WHY_NONE;
}

// Framing lost, after the event's drain() or stop: the run ends, as
// nothing could stop it after. Requests still queued go unanswered:
// those waiting for a stop, and those behind a continue or step served
// at the stop.
static void lostend(Dap *d)
{
    if (d->lost && !d->ending) {
        d->ending = END_EOF;
    }
}

static int daphook(void *ctx, swashm_DebugEvent *e)
{
    Dap *d = (Dap *)ctx;
    os_lock(d->os);
    d->running = 0;
    os_unlock(d->os);
    if (d->gone && !d->ending) {
        d->ending = END_EOF;
    }
    if (d->ending) {
        return SWASHM_DEBUG_ABORT;
    }

    d->ev = e;
    if (!d->inst) {                 // the first event: the instance that
        swashm_DebugFrame f0 = {};  //   it is in gets the marks
        swashm_debugframes(d->exec, &f0, 1);
        d->inst = f0.frame.instance;
        applymarks(d);
    }
    i32 stop = stopfor(d, e);
    i32 act  = A_NONE;
    if (!stop) {
        act  = drain(d);
        stop = act==A_PAUSE ? WHY_PAUSE : WHY_NONE;
    }
    if (stop) {
        act = stopped(d, stop);
    } else if (act==A_NONE && e->event==SWASHM_EV_PAUSE &&
               d->stephow!=SWASHM_STEP_NONE) {
        // The pause took the place of the step's stop: on toward it
        b32 into   = d->stephow == SWASHM_STEP_INTO;
        d->rearmed = !into;
        swashm_debugstep(d->exec, into ? SWASHM_STEP_INTO
                                       : SWASHM_STEP_OUT, 0);
    }
    d->ev = 0;
    lostend(d);
    if (act==A_ABORT || d->ending) {
        return SWASHM_DEBUG_ABORT;
    }
    resume(d);
    return SWASHM_DEBUG_CONTINUE;
}

// At a host function's charge the fuel can't pay, which the library
// makes no event: stop there, outside the hook, if the fuel filter asks.
// 1 if the fuel now pays it, 0 if not (the run ends out of fuel), -1 if
// the run is to end.
static i32 onfuel(void *ctx, i64 need)
{
    Dap *d = (Dap *)ctx;
    os_lock(d->os);
    d->running = 0;
    os_unlock(d->os);
    if (d->gone && !d->ending) {
        d->ending = END_EOF;
    }
    if (d->ending) {
        return -1;
    } else if (!d->ffuel) {
        lostend(d);                 // no stop: the run ends out of fuel
        return d->ending ? -1 : 0;
    }
    swashm_DebugEvent ev = {};
    ev.exec    = d->exec;
    ev.event   = SWASHM_EV_OUTOFFUEL;
    ev.need    = need;
    d->ev      = &ev;
    d->outside = 1;
    i32 act    = stopped(d, WHY_FUEL);
    d->outside = 0;
    d->ev      = 0;
    lostend(d);
    if (act==A_ABORT || d->ending) {
        return -1;
    }
    resume(d);
    return swashm_fuel(d->exec) >= need;
}

// noDebug, between slices of fuel: serve what came, all of it, since no
// request can wait for a stop that never comes. Whether to go on.
static b32 onslice(void *ctx)
{
    Dap *d = (Dap *)ctx;
    os_lock(d->os);
    b32 news = d->fresh || (d->head && !d->drained);
    os_unlock(d->os);
    i32 act = news ? drain(d) : A_NONE;
    if (d->gone && !d->ending) {
        d->ending = END_EOF;
    }
    lostend(d);
    return act!=A_ABORT && !d->ending;
}

static void oninstance(void *ctx, swashm_Instance *inst)
{
    Dap *d  = (Dap *)ctx;
    d->inst = inst;
    applymarks(d);
    if (d->entry) {
        swashm_debugstep(d->exec, SWASHM_STEP_INTO, 0);
    }
}


// The guest's stdio

// The bytes at the end of p that begin a sequence and lack the rest of
// it: a lead byte that wants more continuation bytes than follow it.
static iz splittail(u8 *p, iz len)
{
    for (iz k = 1; k<=3 && k<=len; k++) {
        u8 b = p[len-k];
        if ((b & 0xc0) == 0x80) {
            continue;
        }
        i32 want = b>=0xf0 ? 4 : b>=0xe0 ? 3 : b>=0xc0 ? 2 : 1;
        return want>k && b>=0xc2 && b<=0xf4 ? k : 0;
    }
    return 0;
}

// The io of the guest's Stdio. Only a sleep waits: stdin is all there, or
// empty.
static Count dapio(void *ctx, i32 stream, Iov *v, i32 n, i64 timeout)
{
    Dap  *d = (Dap *)ctx;
    Count c = {};
    if (stream < 0) {
        c.err = os_poll(d->os, d->scratch, 0, 0, timeout);
        c.err = c.err ? c.err : (i32)E_AGAIN;
        return c;
    } else if (!stream) {
        for (i32 i = 0; i < n; i++) {
            iz left = d->stdinbytes.len - d->stdinpos;
            iz take = v[i].len<left ? v[i].len : left;
            copybytes(v[i].buf, d->stdinbytes.data+d->stdinpos, take);
            d->stdinpos += take;
            c.n         += take;
            if (take < v[i].len) {
                break;
            }
        }
        return c;
    }

    // Chunks of the bytes, after any sequence the last write split, each
    // up to its own last sequence if that one is split: those bytes
    // begin the next chunk, or wait for the next write
    Str  category = stream==1 ? Str("stdout") : Str("stderr");
    u8  *pend     = d->pend[stream];
    i32 *npend    = d->npend + stream;
    u8  *chunk    = d->chunk;       // kept: zeroing it would cost more
    copybytes(chunk, pend, *npend); //   than a small write
    iz len = *npend;
    *npend = 0;
    for (i32 i = 0; i < n; i++) {
        for (iz off = 0; off < v[i].len;) {
            iz take = CHUNK - len;
            take    = take<v[i].len-off ? take : v[i].len-off;
            copybytes(chunk+len, v[i].buf+off, take);
            len  += take;
            off  += take;
            c.n  += take;
            if (len == CHUNK) {
                iz k = splittail(chunk, len);
                output(d, category, {chunk, len-k});
                copybytes(chunk, chunk+len-k, k);
                len = k;
            }
        }
    }
    iz k = splittail(chunk, len);
    copybytes(pend, chunk+len-k, k);
    *npend = (i32)k;
    output(d, category, {chunk, len-k});
    return c;
}

// Write what the guest's streams hold back.
static void flushstdio(Dap *d)
{
    for (i32 fd = 1; fd < 3; fd++) {
        output(d, fd==1 ? Str("stdout") : Str("stderr"),
               {d->pend[fd], d->npend[fd]});
        d->npend[fd] = 0;
    }
}


// Requests

static void initialize(Dap *d, Req *r)
{
    d->line1 = jsonbool(r->args, "linesStartAt1", 1);
    d->col1  = jsonbool(r->args, "columnsStartAt1", 1);
    Out *o   = reply(d, r);
    jkbool(o, "supportsConfigurationDoneRequest", 1);
    jkbool(o, "supportsFunctionBreakpoints", 1);
    jkbool(o, "supportsInstructionBreakpoints", 1);
    jkbool(o, "supportsDisassembleRequest", 1);
    jkbool(o, "supportsReadMemoryRequest", 1);
    jkbool(o, "supportsSteppingGranularity", 1);
    jkbool(o, "supportsExceptionInfoRequest", 1);
    jkbool(o, "supportsExceptionFilterOptions", 1);
    jkbool(o, "supportsTerminateRequest", 1);
    jkey(o, "exceptionBreakpointFilters");
    jopen(o, '[');
    struct {
        Str filter;
        Str label;
        b32 on;
    } filters[] = {
        {"trap",     "Traps",                      1},
        {"throw",    "Exceptions thrown",          0},
        {"uncaught", "Exceptions thrown, uncaught", 1},
        {"fuel",     "Out of fuel",                1},
    };
    for (iz i = 0; i < countof(filters); i++) {
        jopen(o, '{');
        jkstr(o, "filter", filters[i].filter);
        jkstr(o, "label", filters[i].label);
        jkbool(o, "default", filters[i].on);
        jkbool(o, "supportsCondition", 0);
        jclose(o, '}');
    }
    jclose(o, ']');
    endreply(d, o);
}

static i32 serve(Dap *d, Req *r, i32 where)
{
    Str c       = r->command;
    b32 stopped = where == W_STOPPED;
    if (!c.data) {
        refuse(d, r, "not a request");
    } else if (c == Str("initialize")) {
        initialize(d, r);
    } else if (c == Str("launch")) {
        if (d->state != S_INIT) {
            refuse(d, r, "launch: already launched");
            return A_NONE;
        }
        Arena keep = d->perm;       // a failed launch gives it back
        Str   why  = dolaunch(d, r);
        if (why.data) {
            d->perm = keep;
            refuse(d, r, why);
            return A_NONE;
        }
        d->state = S_LAUNCHED;
        answer(d, r);
        endreply(d, event(d, "initialized"));
    } else if (c == Str("configurationDone")) {
        if (d->state != S_LAUNCHED) {
            refuse(d, r, "configurationDone: not launched");
            return A_NONE;
        }
        d->state = S_CONFIGURED;
        answer(d, r);
    } else if (c == Str("setBreakpoints")) {
        setbreakpoints(d, r);
    } else if (c == Str("setFunctionBreakpoints")) {
        setfunctionbreakpoints(d, r);
    } else if (c == Str("setInstructionBreakpoints")) {
        setinstructionbreakpoints(d, r);
    } else if (c == Str("setExceptionBreakpoints")) {
        setexceptionbreakpoints(d, r);
    } else if (c == Str("threads")) {
        Out *o = reply(d, r);
        jkey(o, "threads");
        jopen(o, '[');
        jopen(o, '{');
        jkint(o, "id", 1);
        jkstr(o, "name", "main");
        jclose(o, '}');
        jclose(o, ']');
        endreply(d, o);
    } else if (c == Str("pause")) {
        if (d->nodebug && d->state<S_ENDED) {
            refuse(d, r, "pause: running without debugging");
        } else if (where == W_RUNNING) {
            answer(d, r);
            return A_PAUSE;
        } else if (stopped) {
            answer(d, r);
        } else if (d->state==S_LAUNCHED || d->state==S_CONFIGURED) {
            d->pausereq = 1;
            answer(d, r);
        } else {
            refuse(d, r, "pause: not running");
        }
    } else if (c==Str("continue") || c==Str("next") ||
               c==Str("stepIn") || c==Str("stepOut")) {
        if (!stopped) {
            refuse(d, r, "not stopped");
            return A_NONE;
        }
        i32 how = c==Str("continue") ? SWASHM_STEP_NONE :
                  c==Str("next")     ? SWASHM_STEP_OVER :
                  c==Str("stepIn")   ? SWASHM_STEP_INTO : SWASHM_STEP_OUT;
        setstep(d, how);
        if (how == SWASHM_STEP_NONE) {
            Out *o = reply(d, r);
            jkbool(o, "allThreadsContinued", 1);
            endreply(d, o);
        } else {
            answer(d, r);
        }
        return A_RESUME;
    } else if (needstop(c) && !stopped &&
               (c!=Str("evaluate") || where!=W_RUNNING || d->nodebug)) {
        refuse(d, r, "not stopped");
    } else if (c == Str("stackTrace")) {
        stacktrace(d, r);
    } else if (c == Str("scopes")) {
        scopes(d, r);
    } else if (c == Str("variables")) {
        variables(d, r);
    } else if (c == Str("evaluate")) {
        evaluate(d, r);
    } else if (c == Str("exceptionInfo")) {
        exceptioninfo(d, r);
    } else if (c == Str("readMemory")) {
        readmemory(d, r);
    } else if (c==Str("source") || c==Str("disassemble")) {
        if (!d->listing) {
            refuse(d, r, "no program yet");
        } else if (c == Str("source")) {
            source(d, r);
        } else {
            disassemble(d, r);
        }
    } else if (c == Str("disconnect")) {
        if (where != W_IDLE) {
            d->ending = END_DISCONNECT;
            d->endseq = r->seq;
            return A_ABORT;
        }
        answer(d, r);
        d->state = S_DONE;
    } else if (c == Str("terminate")) {
        answer(d, r);
        if (where != W_IDLE) {
            d->ending = END_TERMINATE;
            return A_ABORT;
        } else if (d->state==S_LAUNCHED || d->state==S_CONFIGURED) {
            endreply(d, event(d, "terminated"));
            d->state = S_ENDED;
        }
    } else {
        refuse(d, r, "unsupported request");
    }
    return A_NONE;
}


// The session's loop

static void runprogram(Dap *d)
{
    d->state = S_RUNNING;
    if (!d->nodebug) {
        swashm_debughook(d->exec, daphook, d);
        d->entry = 1;
        swashm_debugstep(d->exec, SWASHM_STEP_INTO, 0);
    }
    d->prog.oninstance = oninstance;
    d->prog.onslice    = d->nodebug ? onslice : 0;
    d->prog.onfuel     = d->nodebug ? 0 : onfuel;
    d->prog.ctx        = d;
    resume(d);
    i64 status = start(&d->prog, &d->opt, d->progerr);
    os_lock(d->os);
    d->running = 0;
    os_unlock(d->os);
    flush(d->progerr);
    flushstdio(d);

    if (d->ending == END_DISCONNECT) {
        Req r = {};
        r.command = "disconnect";
        r.seq     = d->endseq;
        answer(d, &r);
    }
    if (d->ending==END_DISCONNECT || d->ending==END_EOF) {
        d->state = S_DONE;
        return;
    }
    Out *o = event(d, "exited");
    jkint(o, "exitCode", os_exitcode(status));
    endreply(d, o);
    endreply(d, event(d, "terminated"));
    d->state = S_ENDED;
}

static i64 dapmain(Os *os, Arena a, Options *o, Buf *err)
{
    Dap *d      = alloc<Dap>(&a);
    d->os       = os;
    d->defaults = o;
    d->err      = err;
    d->tail     = &d->head;
    d->line1    = d->col1 = 1;
    d->ftrap    = d->funcaught = d->ffuel = 1;
    d->mb          = (u8 *)os_alloc(MBCAP);
    d->queuebase   = os_alloc(QUEUECAP);
    d->scratchbase = os_alloc(SCRATCHCAP);
    d->sendbase    = os_alloc(SENDCAP);
    d->parsebase   = os_alloc(PARSECAP);
    d->bpbase      = os_alloc(3*BPCAP + MARKCAP + CHUNK);
    if (!d->mb || !d->queuebase || !d->scratchbase || !d->sendbase ||
        !d->parsebase || !d->bpbase) {
        fail(err, "out of memory", "");
        return STATUS_FAIL;
    }
    d->queue     = {d->queuebase,   d->queuebase   + QUEUECAP};
    d->scratch   = {d->scratchbase, d->scratchbase + SCRATCHCAP};
    d->sendarena = {d->sendbase,    d->sendbase    + SENDCAP};
    d->parse     = {d->parsebase,   d->parsebase   + PARSECAP};
    for (i32 k = 0; k < 3; k++) {
        d->bparena[k] = {d->bpbase + k*BPCAP, d->bpbase + (k+1)*BPCAP};
    }
    d->markarena = {d->bpbase + 3*BPCAP, d->bpbase + 3*BPCAP + MARKCAP};
    d->chunk     = (u8 *)(d->bpbase + 3*BPCAP + MARKCAP);
    d->perm      = a;
    if (!os_thread(os, readerstep, d)) {
        fail(err, "cannot start the input thread", "");
        return STATUS_FAIL;
    }

    while (d->state != S_DONE) {
        Msg *m = nextmsg(d, 1);
        if (!m) {
            break;
        }
        Req r = parsereq(d, m);
        serve(d, &r, W_IDLE);
        if (d->state == S_CONFIGURED) {
            runprogram(d);
        }
    }
    return 0;
}
