// wasi-win32: swashm-wasi's Windows layer, called directly, for what no
// guest and no spec (spec.cmake) can set up: paths too long for the
// system, a call with no memory left, and a pipe with a second reader
//
// $ g++ -std=c++20 -g3 -o wasi-win32 wasi/win32_test.cpp libswashm.a
//       -lkernel32 -lntdll -lbcrypt
//
// This is free and unencumbered software released into the public domain.
#define mainCRTStartup hoststart    // the program's, which never runs
#include "main_win32.cpp"
#undef mainCRTStartup

#include <stdio.h>

enum : u32 {
    PIPE_ACCESS_INBOUND    = 1,
    FLAG_OVERLAPPED        = 0x40000000,
    GENERIC_WRITE          = 0x40000000,
};

W32(uz,     CreateNamedPipeW(c16 *, u32, u32, u32, u32, u32, u32, uz));
W32(b32,    CreatePipe(uz *, uz *, uz, u32));
W32(b32,    SetStdHandle(u32, uz));

static i32 failures;

static void check(b32 ok, i32 line, char const *what)
{
    if (!ok) {
        printf("win32_test.cpp:%d: %s\n", line, what);
        failures++;
    }
}

#define CHECK(c) check(!!(c), __LINE__, #c)

static Str repeat(Arena *a, u8 c, iz len)
{
    Str s = {alloc<u8>(a, len), len};
    __builtin_memset(s.data, c, (uz)len);
    return s;
}

// The length of an open file's path from the top of its volume, 0 if the
// system can't say.
static iz pathlen(Arena a, iz h)
{
    u32  cap = 1<<15;
    c16 *buf = alloc<c16>(&a, cap);
    u32  len = GetFinalPathNameByHandleW((uz)h, buf, cap, VOLUME_NAME_NONE);
    return len<cap ? (iz)len : 0;
}

// How many entries have this name, in just this case.
static i32 lists(Os *os, Arena a, iz dir, Str name)
{
    i32 r = 0;
    Dir d = os_opendir(os, dir);
    if (d.err) {
        return -1;
    }
    for (Entry e; (e = os_readdir(os, &a, d.d)).name.data;) {
        r += e.name == name;
    }
    os_closedir(os, d.d);
    return r;
}

// The system makes a file with a path of 32,767 characters, but can't give
// that path, since it needs room for the volume's name too. Hard links
// there both stay when one is renamed to the other, and a name still
// changes its case. If a run is cut short, few programs can remove what it
// leaves here, but the next run does.
static void testrename(Os *os, Arena a, iz dir)
{
    iz len  = pathlen(a, dir);
    iz left = 32767 - 101 - len;    // for directories, before a name of 100
    CHECK(len && left>=0);
    if (len && left>0) {
        Str name = repeat(&a, 'd', left<253 ? left-1 : 250);
        i32 e    = os_mkdir(os, a, dir, name);
        CHECK(!e || e==E_EXIST);
        iz  h    = os_open(os, a, dir, name, OS_READ|OS_DIR).h;
        testrename(os, a, h);
        os_close(os, h);
        CHECK(!os_rmdir(os, a, dir, name));
        return;
    }

    Str x = repeat(&a, 'x', 100);
    Str X = repeat(&a, 'X', 100);
    Str y = repeat(&a, 'y', 100);
    os_unlink(os, a, dir, x);
    os_unlink(os, a, dir, y);
    Handle f = os_open(os, a, dir, x, OS_CREAT|OS_WRITE);
    CHECK(!f.err && !pathlen(a, f.h));
    os_close(os, f.h);
    CHECK(!os_link(os, a, dir, x, dir, y));
    CHECK(!os_rename(os, a, dir, x, dir, y));
    CHECK(lists(os, a, dir, x)==1 && lists(os, a, dir, y)==1);
    CHECK(!os_unlink(os, a, dir, y));
    CHECK(!os_rename(os, a, dir, x, dir, X));
    CHECK(lists(os, a, dir, X)==1 && lists(os, a, dir, x)==0);
    CHECK(!os_unlink(os, a, dir, X));
}

// A listing takes nothing from the core's arena, since one fd_readdir may
// pass over any number of names. Out of memory would end the test.
static void testlisting(Os *os, Arena a)
{
    Handle h = os_mount(os, a, ".");
    Dir    d = os_opendir(os, h.h);
    CHECK(!h.err && !d.err);
    a.beg = a.end;
    for (iz n = 0;; n++) {
        Entry e = os_readdir(os, &a, d.d);
        CHECK(!e.err);
        if (e.err || !e.name.data) {
            CHECK(n);
            break;
        }
    }
    os_closedir(os, d.d);
    os_close(os, h.h);
}

struct Pipe {
    uz r;
    uz w;
    uz done;                        // an event: the reader may have its byte
};

static u32 __stdcall reader(void *arg)
{
    u8  c;
    u32 n;
    return !ReadFile(((Pipe *)arg)->r, &c, 1, &n, 0);
}

// Waits 5 seconds at most: a call that waits for the reader ends then.
static u32 __stdcall writer(void *arg)
{
    Pipe *p = (Pipe *)arg;
    u8    c = 0;
    u32   n;
    WaitForMultipleObjects(1, &p->done, 0, 5000);
    return !WriteFile(p->w, &c, 1, &n, 0);
}

// What os_poll says of standard input: 1 with something to read, 2 at its
// end, else 0.
static i32 polled(Os *os, Arena a, i64 timeout)
{
    Poll p = {};
    p.h = (iz)os->stdio[0];
    CHECK(!os_poll(os, a, &p, 1, timeout));
    return p.ready + p.hangup;
}

// As one byte comes and goes, and then the writer.
static void testpolls(Os *os, Arena a, Pipe p)
{
    i64 sec = 1000000000;
    u8  c   = 0;
    u32 n;
    CHECK(polled(os, a, 0) == 0);
    CHECK(WriteFile(p.w, &c, 1, &n, 0) && polled(os, a, 5*sec)==1);
    CHECK(ReadFile(p.r, &c, 1, &n, 0) && polled(os, a, 0)==0);
    CloseHandle(p.w);
    CHECK(polled(os, a, 5*sec) == 2);
    CloseHandle(p.r);
}

// To stat or poll a pipe takes no time while something else waits to read
// it, and the polls after that are right.
static void testpipe(Os *os, Arena a)
{
    Pipe p = {};
    CHECK(CreatePipe(&p.r, &p.w, 0, 0));
    CHECK(SetStdHandle((u32)-10, p.r) && !os_stdio(os, 0).err);
    p.done = CreateEventW(0, 1, 0, 0);
    uz threads[] = {
        CreateThread(0, 0, reader, &p, 0, 0),
        CreateThread(0, 0, writer, &p, 0, 0),
    };
    CHECK(WaitForMultipleObjects(1, threads, 0, 200) == WAIT_TIMEOUT_);
    i64  start = os_clock(os, CLK_MONOTONIC);
    Stat s     = os_stat(os, a, (iz)p.r, {});
    CHECK(!s.err && s.type==FT_UNKNOWN);
    CHECK(polled(os, a, 100000000) == 0);
    CHECK(os_clock(os, CLK_MONOTONIC)-start < 2000000000);
    SetEvent(p.done);
    CHECK(WaitForMultipleObjects(2, threads, 1, INFINITE_) == 0);
    testpolls(os, a, p);
}

// A pipe with a handle for overlapped calls, as a parent may give, never
// looks idle once asked.
static void testoverlapped(Os *os, Arena a)
{
    c16 name[] = u"\\\\.\\pipe\\swashm-wasi-????????";
    u8  rnd[8] = {};
    os_random(os, rnd, countof(rnd));
    for (iz i = 0; i < countof(rnd); i++) {
        name[countof(name)-2-i] = (c16)('a' + rnd[i]%26);
    }
    Pipe p = {};
    p.r = CreateNamedPipeW(name, PIPE_ACCESS_INBOUND|FLAG_OVERLAPPED, 0, 1,
                           4096, 4096, 0, 0);
    p.w = CreateFileW(name, GENERIC_WRITE, 0, 0, OPEN_EXISTING, 0, 0);
    CHECK(SetStdHandle((u32)-10, p.r) && !os_stdio(os, 0).err);
    testpolls(os, a, p);
}

int main()
{
    iz    cap = 1<<20;
    byte *mem = os_alloc(cap);
    Arena a   = {mem, mem+cap};
    Os    os  = {};
    QueryPerformanceFrequency(&os.qpf);
    interruptevent = CreateEventW(0, 1, 0, 0);
    testrename(&os, a, os_mount(&os, a, ".").h);
    testlisting(&os, a);
    testpipe(&os, a);
    testoverlapped(&os, a);
    puts(failures ? "failed" : "ok");
    return !!failures;
}
