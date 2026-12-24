// fuzz_dap: random request streams to swashm-wasi --dap
//
// Built under SWASHM_WASI and SWASHM_FUZZ, with libFuzzer or
// fuzz/main_fuzz.cpp, ASan and UBSan. Each input is a session on a fresh
// fixture (main_test.cpp), its input delivered in chunks of a size the
// input picks, before the program runs or as it does (at each send), to
// a client that may go away after so many sends: a sequence of requests, each from a table of templates
// whose holes the input fills (numbers, names, offsets, expressions),
// or a body of raw input bytes, framed or not. The test programs are
// main_test's, but spin, so that every session ends: each finishes, and
// input that ends at a stop aborts. The platform traps on any violation
// of its side of the API (the lock, the reader's thread, writes from
// the right thread), a sanitizer on any memory error, and here: a
// status other than 0, output that isn't framed JSON, seqs out of
// order, or responses out of their requests' order.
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
    "prog/loud.wasm", "prog/reads.wasm",
    "prog/in.txt", "prog/none.wasm",
};

static Str names[] = {
    "square", "$sum", "sum", "_start", "func[0]", "func[1]", "func[3]",
    "fd_write", "2", "nope", "show", "$thrower", "catcher", "inner",
    "outer", "init", "",
};

static Str exprs[] = {
    "fuel", "fuel = 5", "fuel += 100", "fuel = unlimited", "fuel = x",
    "fuel += -1", "fuel = 99999999999999999999", "1+1", "", " fuel ",
};

static Str filters[] = {
    "trap", "throw", "uncaught", "fuel", "nope",
};

static Str memrefs[] = {
    "mem0", "mem1", "mem", "memx", "0x10", "",
};

// Templates: each % takes a hole from the input. %n a number, %p a
// program, %f a function name, %e an expression, %x a filter, %m a
// memory reference, %b a boolean.
static Str templates[] = {
    "\"command\":\"initialize\",\"arguments\":{}}",
    "\"command\":\"launch\",\"arguments\":{\"program\":%p,"
        "\"stopOnEntry\":%b,\"fuel\":%n}}",
    "\"command\":\"launch\",\"arguments\":{\"program\":%p,"
        "\"stdin\":%p,\"noDebug\":%b,\"args\":[%f],\"mounts\":[\"prog\"]}}",
    "\"command\":\"configurationDone\"}",
    "\"command\":\"threads\"}",
    "\"command\":\"setBreakpoints\",\"arguments\":{\"source\":"
        "{\"sourceReference\":%n},\"breakpoints\":[{\"line\":%n},"
        "{\"line\":%n}]}}",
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
};

static void request(Out *o, Arena scratch, Input *in, i64 seq)
{
    Out *body = newout(&scratch, 1<<10);
    put(body, "{\"seq\":");
    puti64(body, seq);
    put(body, ",\"type\":\"request\",");

    u8 op = (u8)take(in, 1);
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
            case 'p': putname(body, programs, countof(programs), in); break;
            case 'f': putname(body, names, countof(names), in); break;
            case 'e': putname(body, exprs, countof(exprs), in); break;
            case 'x': putname(body, filters, countof(filters), in); break;
            case 'm': putname(body, memrefs, countof(memrefs), in); break;
            case 'b': put(body, take(in, 1)&1 ? Str("true") : "false");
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
    i32 chunk = (i32)take(&in, 1);
    t->os->inchunk   = chunk<0x80 ? 0 : chunk&15;
    t->os->midrun    = chunk>=0x80 && chunk&0x40;
    t->os->failafter = chunk&0x20 ? (i32)take(&in, 1) : 0;

    // Requests built in their own scratch, the stream grown in place
    Arena scratch = {};
    scratch.beg   = alloc<byte>(&a, 1<<16);
    scratch.end   = scratch.beg + (1<<16);
    Out *o = newout(&a, 1<<16);
    for (i64 seq = SEQBASE+1; in.len && seq<=SEQBASE+64; seq++) {
        request(o, scratch, &in, seq);
    }

    // Programs but spin, so that every session ends
    DapRun *r = rundap(t, &a, "-f 1000000", outstr(o), 0);
    if (r->status!=0 || (r->bad && !t->os->failafter && !t->os->sendfail)) {
        __builtin_trap();           // but a gone client's last may be cut
    }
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
