// fuzz_dap: random request streams to swashm-wasi --dap
//
// Built under SWASHM_WASI and SWASHM_FUZZ, with libFuzzer or
// fuzz/main_fuzz.cpp, ASan and UBSan. Each input is a session on a fresh
// fixture (main_test.cpp), its input delivered in chunks of a size the
// input picks, before the program runs or as it does (at each send), to
// a client that may go away after so many sends: a sequence of requests,
// each from a table of templates whose holes the input fills (numbers,
// names, offsets, expressions), or a body of raw input bytes, framed or
// not. The test programs are main_test's, but spin, so that every session
// ends: each finishes, and input that ends at a stop aborts. The input
// may also make a program, from one of those with bytes changed and names
// of its own. That may never end, so its sessions have at most FUELMAX
// fuel at a time, and no raw requests, which could ask for more. And an
// allocation may fail. The platform traps on any violation of its side of
// the API (the lock, the reader's thread, writes from the right thread),
// a sanitizer on any memory error, and here: a status other than 0,
// output that isn't framed JSON, seqs out of order, or responses out of
// their requests' order.
//
// This is free and unencumbered software released into the public domain.
#define WASI_FUZZ 1
#include "main_test.cpp"

#include <stdlib.h>

struct Input {
    u8 const *data;
    iz        len;
};

static u64 take(Input *in, i32 bytes)
{
    u64 r = 0;
    for (i32 i = 0; i<bytes && in->len; i++) {
        r |= (u64)*in->data++ << 8*i;
        in->len--;
    }
    return r;
}

static Str programs[] = {
    "prog/calc.wasm", "prog/echo.wasm", "prog/throw.wasm",
    "prog/values.wasm", "prog/start.wasm", "prog/trap.wasm",
    "prog/renum.wasm", "prog/split.wasm", "prog/names.wasm",
    "prog/loud.wasm", "prog/reads.wasm", "prog/casts.wasm",
    "prog/nans.wasm", "prog/sigs.wasm", "prog/refs.wasm",
    "prog/order.wasm", "prog/ops.wasm", "prog/mounts.wasm",
    "prog/deep.wasm", "prog/empty.wasm", "prog/create.wasm",
    "prog/stdio.wasm", "prog/args.wasm",
    "prog/in.txt", "prog/none.wasm",
};

static Str names[] = {
    "square", "$sum", "sum", "_start", "func[0]", "func[1]", "func[3]",
    "fd_write", "2", "nope", "show", "$thrower", "catcher", "inner",
    "outer", "init", "",
};

static Str exprs[] = {
    "fuel", "fuel = 5", "fuel += 100", "fuel = x", "fuel += -1",
    "fuel = 99999999999999999999", "1+1", "", " fuel ", "fuel = unlimited",
};

static Str filters[] = {
    "trap", "throw", "uncaught", "fuel", "nope",
};

static Str memrefs[] = {
    "mem0", "mem1", "mem", "memx", "0x10", "",
};

// Templates: each % takes a hole from the input. %n a number, %u one for
// fuel, %p a program, %f a function name, %e an expression, %x a filter,
// %m a memory reference, %b a boolean, %s a string of up to 15 raw bytes,
// too few to ask for much fuel. reads.wasm runs through several slices of
// fuel without debugging, and then ends.
static Str templates[] = {
    "\"command\":\"initialize\",\"arguments\":{}}",
    "\"command\":\"launch\",\"arguments\":{\"program\":%p,"
        "\"stopOnEntry\":%b,\"fuel\":%u}}",
    "\"command\":\"launch\",\"arguments\":{\"program\":%p,"
        "\"stdin\":%p,\"noDebug\":%b,\"args\":[%f],\"mounts\":[\"prog\"],"
        "\"fuel\":%u}}",
    "\"command\":\"launch\",\"arguments\":{\"program\":%p,"
        "\"env\":{\"A\":%s,%f:null},\"args\":[%s],"
        "\"mounts\":[{\"host\":\"prog\",\"guest\":%s,\"readOnly\":%b}]}}",
    "\"command\":\"launch\",\"arguments\":{\"program\":\"prog/reads.wasm\","
        "\"noDebug\":true,\"fuel\":100000000}}",
    "\"command\":\"configurationDone\"}",
    "\"command\":\"threads\"}",
    "\"command\":\"setBreakpoints\",\"arguments\":{\"source\":"
        "{\"sourceReference\":%n},\"breakpoints\":[{\"line\":%n},"
        "{\"line\":%n}]}}",
    "\"command\":\"setBreakpoints\",\"arguments\":{\"source\":"
        "{\"name\":%s},\"breakpoints\":[{\"line\":%n,\"condition\":%s}]}}",
    "\"command\":\"setFunctionBreakpoints\",\"arguments\":"
        "{\"breakpoints\":[{\"name\":%f},{\"name\":%f}]}}",
    "\"command\":\"setInstructionBreakpoints\",\"arguments\":"
        "{\"breakpoints\":[{\"instructionReference\":\"%n\","
        "\"offset\":%n}]}}",
    "\"command\":\"setExceptionBreakpoints\",\"arguments\":"
        "{\"filters\":[%x,%x],\"filterOptions\":[{\"filterId\":%x}]}}",
    "\"command\":\"continue\",\"arguments\":{\"threadId\":1}}",
    "\"command\":\"next\",\"arguments\":{\"threadId\":1}}",
    "\"command\":\"stepIn\",\"arguments\":{\"threadId\":1}}",
    "\"command\":\"stepOut\",\"arguments\":{\"threadId\":1}}",
    "\"command\":\"pause\",\"arguments\":{\"threadId\":1}}",
    "\"command\":\"stackTrace\",\"arguments\":{\"startFrame\":%n,"
        "\"levels\":%n}}",
    "\"command\":\"scopes\",\"arguments\":{\"frameId\":%n}}",
    "\"command\":\"variables\",\"arguments\":{\"variablesReference\":%n,"
        "\"start\":%n,\"count\":%n}}",
    "\"command\":\"evaluate\",\"arguments\":{\"expression\":%e}}",
    "\"command\":\"exceptionInfo\",\"arguments\":{\"threadId\":1}}",
    "\"command\":\"readMemory\",\"arguments\":{\"memoryReference\":%m,"
        "\"offset\":%n,\"count\":%n}}",
    "\"command\":\"disassemble\",\"arguments\":{\"memoryReference\":"
        "\"%n\",\"offset\":%n,\"instructionOffset\":%n,"
        "\"instructionCount\":%n}}",
    "\"command\":\"source\",\"arguments\":{\"sourceReference\":%n}}",
    "\"command\":\"terminate\"}",
    "\"command\":\"disconnect\"}",
};

static void putname(Out *o, Str *list, iz n, Input *in)
{
    putbyte(o, '"');
    putesc(o, list[take(in, 1)%(u64)n]);
    putbyte(o, '"');
}

// Mostly small numbers, sometimes any 32 or 64 bits, signed
static void putnum(Out *o, Input *in)
{
    u8 sel = (u8)take(in, 1);
    if (sel < 0xc0) {
        puti64(o, sel & 63);
    } else if (sel < 0xe0) {
        puti64(o, (i32)take(in, 4));
    } else {
        puti64(o, (i64)take(in, 8));
    }
}

enum : i64 {
    SEQBASE = 7340033000,           // requests' seqs, above raw ones'
    FUELMAX = 100000,               // for a program that may not end
};

// A program of the input's: one of the tests' with up to seven bytes
// changed, and for its custom sections a name section of the input's
// bytes, which no validation looks at.
static Str newprogram(Arena *a, Input *in)
{
    static Str bases[] = {
        {dap_calc,   countof(dap_calc)},   {dap_echo,  countof(dap_echo)},
        {dap_throw,  countof(dap_throw)},  {dap_start, countof(dap_start)},
        {dap_values, countof(dap_values)}, {dap_trap,  countof(dap_trap)},
        {dap_split,  countof(dap_split)},  {dap_names, countof(dap_names)},
        {dap_casts,  countof(dap_casts)},  {dap_nans,  countof(dap_nans)},
        {dap_sigs,   countof(dap_sigs)},   {dap_refs,  countof(dap_refs)},
        {dap_order,  countof(dap_order)},  {dap_ops,   countof(dap_ops)},
    };
    Str  base = bases[take(in, 1)%countof(bases)];
    Out *o    = newout(a, base.len + (1<<10));
    put(o, takehead(base, 8));
    Rd r = {base, 8, 0};
    while (r.at < base.len) {
        iz  beg  = r.at;
        u8  id   = rdbyte(&r);
        u64 size = rduleb(&r);
        r.at    += (iz)size;
        if (id) {
            put(o, {base.data+beg, r.at-beg});
        }
    }

    u8  sel  = (u8)take(in, 1);
    iz  code = o->len;
    for (i32 n = sel & 7; n; n--) {
        iz at = (iz)(take(in, 2) % (u64)code);
        o->data[at] = (u8)take(in, 1);
    }
    if (sel & 8) {
        iz len = (iz)take(in, 1);
        len = len<in->len ? len : in->len;
        put(o, "\0");
        putbyte(o, (u8)((len + 5)&0x7f) | 0x80);    // two bytes, always
        putbyte(o, (u8)((len + 5) >> 7));
        put(o, "\4name");
        put(o, {(u8 *)in->data, len});
        in->data += len;
        in->len  -= len;
    }
    return outstr(o);
}

static void request(Out *o, Arena scratch, Input *in, i64 seq, b32 own)
{
    Out *body = newout(&scratch, 1<<10);
    put(body, "{\"seq\":");
    puti64(body, seq);
    put(body, ",\"type\":\"request\",");

    u8 op = (u8)take(in, 1);
    op    = (u8)(own && op<0x20 ? op+0x20 : op);
    if (op < 0x10) {
        // Raw bytes, as is, framing and all
        iz len = (iz)take(in, 1);
        len = len<in->len ? len : in->len;
        put(o, {(u8 *)in->data, len});
        in->data += len;
        in->len  -= len;
        return;
    } else if (op < 0x20) {
        // A raw body, framed
        iz len = (iz)take(in, 1);
        len = len<in->len ? len : in->len;
        body->len = 0;
        put(body, {(u8 *)in->data, len});
        in->data += len;
        in->len  -= len;
    } else {
        Str t = templates[op%countof(templates)];
        for (iz i = 0; i < t.len; i++) {
            if (t[i]!='%' || i+1==t.len) {
                putbyte(body, t[i]);
                continue;
            }
            switch (t[++i]) {
            case 'n': putnum(body, in); break;
            case 'u':
                if (own) {
                    puti64(body, (i64)take(in, 3) % FUELMAX);
                } else {
                    putnum(body, in);
                }
                break;
            case 'p':
                if (own && take(in, 1)&1) {
                    put(body, "\"prog/own.wasm\"");
                } else {
                    putname(body, programs, countof(programs), in);
                }
                break;
            case 'f': putname(body, names, countof(names), in); break;
            case 'e':               // the last sets it as unlimited
                putname(body, exprs, countof(exprs)-own, in);
                break;
            case 'x': putname(body, filters, countof(filters), in); break;
            case 'm': putname(body, memrefs, countof(memrefs), in); break;
            case 'b': put(body, take(in, 1)&1 ? Str("true") : "false"); break;
            case 's': {
                iz len = (iz)take(in, 1) & 15;
                len = len<in->len ? len : in->len;
                putbyte(body, '"');
                put(body, {(u8 *)in->data, len});
                putbyte(body, '"');
                in->data += len;
                in->len  -= len;
            } break;
            }
        }
    }
    put(o, "Content-Length: ");
    puti64(o, body->len);
    put(o, "\r\n\r\n");
    put(o, outstr(body));
}

extern "C" int LLVMFuzzerTestOneInput(u8 const *data, uz size)
{
    static byte *heap;
    iz           cap = (iz)1 << 27;
    if (!heap) {
        heap = (byte *)malloc((uz)cap);
    }
    u8 *mem = (u8 *)calloc(1, MEMLEN);

    Arena    a = {heap, heap+cap};
    Fixture *t = newfixture(&a, mem, (iz)1<<19);

    Input in = {data, (iz)size};
    i32 mode  = (i32)take(&in, 1);
    b32 own   = mode & 1;
    allocfail = mode&2 ? 1 + (i32)take(&in, 1)%32 : 0;
    if (own) {
        mknode(t->os, "prog/own.wasm", FT_REG, newprogram(&a, &in));
    }
    i32 chunk = (i32)take(&in, 1);
    t->os->inchunk   = chunk<0x80 ? 0 : chunk&15;
    t->os->midrun    = chunk>=0x80 && chunk&0x40;
    t->os->failafter = chunk&0x20 ? (i32)take(&in, 1) : 0;

    // Requests built in their own scratch, the stream grown in place
    Arena scratch = newarena(&a, 1<<16);
    Out *o = newout(&a, 1<<16);
    for (i64 seq = SEQBASE+1; in.len && seq<=SEQBASE+64; seq++) {
        request(o, scratch, &in, seq, own);
    }

    // Programs but spin, so that every session ends
    DapRun *r = rundap(t, &a, own ? Str("-f 100000") : Str("-f 1000000"),
                       outstr(o), 0);
    if (r->status && !(allocfail && r->status==STATUS_FAIL && !r->nmsgs)) {
        __builtin_trap();           // but the adapter may not have started
    } else if (r->bad && !t->os->failafter && !t->os->sendfail) {
        __builtin_trap();           // but a gone client's last may be cut
    }
    allocfail = 0;
    i64 lastreq = 0;
    for (i32 i = 0; i < r->nmsgs; i++) {
        if (jsonint(r->msgs[i], "seq", 0) != i+1) {
            __builtin_trap();       // seqs from 1, in order
        }
        // Requests made here, unlike raw ones, have seqs of their own
        Str type = jsonstr(r->msgs[i], "type");
        i64 req  = jsonint(r->msgs[i], "request_seq", 0);
        if (type==Str("response") && req>SEQBASE && req<=SEQBASE+64) {
            if (req <= lastreq) {
                __builtin_trap();   // answered in order, once
            }
            lastreq = req;
        }
    }

    closeall(t);
    free(mem);
    return 0;
}
