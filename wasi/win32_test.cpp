// wasi-win32: swashm-wasi's Windows layer, called directly, for what no
// guest and no spec (spec.cmake) can set up: paths too long for the
// system, a pipe with a second reader, and a file system without POSIX
// semantics
//
// $ g++ -std=c++20 -g3 -o wasi-win32 wasi/win32_test.cpp libswashm.a
//       -lkernel32 -lntdll -lbcrypt
//
// Given a directory, it tests only renames there, which is for one on a
// network share. If it can't open that, it exits with 77.
//
// This is free and unencumbered software released into the public domain.

// The layer's calls of this come here, since for what they pass it's a
// better match than the system's
template<typename H, typename S, typename T, typename L, typename C>
static int NtSetInformationFile(H, S *, T *, L, C) noexcept;

#define mainCRTStartup hoststart    // the program's, which never runs
#include "main_win32.cpp"
#undef mainCRTStartup

#include <stdio.h>
#include <string.h>

enum : u32 {
    PIPE_ACCESS_INBOUND    = 1,
    FLAG_OVERLAPPED        = 0x40000000,
    GENERIC_WRITE          = 0x40000000,
};

W32(uz,     CreateNamedPipeW(c16 *, u32, u32, u32, u32, u32, u32, uz));
W32(b32,    CreatePipe(uz *, uz *, uz, u32));
W32(b32,    SetStdHandle(u32, uz));

// What else the system is to behave like, by what it refuses.
enum : i32 {
    LIKE_ITSELF,
    LIKE_1803,                      // Windows 10 before 1809: can't ignore
                                    //   the read-only mark
    LIKE_SMB,                       // no POSIX semantics
    LIKE_FAT,                       // nor those, and it has a status of its
                                    //   own for a read-only file in the way
};
static i32 like;

// Whether to rename h would replace another file, one marked read-only that
// has no more links, as none has on FAT.
static b32 ontomarked(uz h, RenameInfo *ri)
{
    uz    to   = 0;
    Str16 name = {ri->name, (iz)ri->namelen/2};
    if (ntopen(&to, ri->root, name, FILE_READ_ATTRIBUTES, FILE_OPEN, 0)) {
        return 0;
    }
    Stat s = statof(to);
    b32  r = attrtag(to).attrs&ATTR_READONLY && s.nlink<2 &&
             !samefile(h, to, statof(h), s);
    CloseHandle(to);
    return r;
}

template<typename H, typename S, typename T, typename L, typename C>
static int NtSetInformationFile(H h, S *io, T *info, L len, C c) noexcept
{
    u32 flags = c==CLASS_RENAME_EX || c==CLASS_DISPOSITION_EX
              ? *(u32 *)info : 0;
    u32 ro    = c==CLASS_RENAME_EX ? (u32)RENAME_IGNORE_RO
                                   : (u32)DISPOSE_IGNORE_RO;
    if (like==LIKE_1803 ? flags&ro : like && flags) {
        return NT_INVALID_PARAMETER;
    } else if (like==LIKE_FAT && c==CLASS_RENAME &&
               ontomarked((uz)h, (RenameInfo *)info)) {
        return NT_NAME_COLLISION;
    }
    return NtSetInformationFile(h, io, (void *)info, (u32)len, (u32)c);
}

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
static i32 lists(Os *os, iz dir, Str name)
{
    i32 r = 0;
    Dir d = os_opendir(os, dir);
    if (d.err) {
        return -1;
    }
    for (Entry e; (e = os_readdir(os, d.d)).name.data;) {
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
    CHECK(lists(os, dir, x)==1 && lists(os, dir, y)==1);
    CHECK(!os_unlink(os, a, dir, y));
    CHECK(!os_rename(os, a, dir, x, dir, X));
    CHECK(lists(os, dir, X)==1 && lists(os, dir, x)==0);
    CHECK(!os_unlink(os, a, dir, X));
}

// Make a file that holds one byte.
static void put(Os *os, Arena a, iz dir, Str name, u8 c)
{
    Iov    v = {&c, 1};
    Handle f = os_open(os, a, dir, name, OS_CREAT|OS_WRITE|OS_TRUNC);
    CHECK(!f.err && os_write(os, a, f.h, &v, 1, -1).n==1);
    os_close(os, f.h);
}

// What put left there, or the errno below 0.
static i32 get(Os *os, Arena a, iz dir, Str name)
{
    u8     c = 0;
    Iov    v = {&c, 1};
    Handle f = os_open(os, a, dir, name, OS_READ);
    if (f.err) {
        return -f.err;
    }
    CHECK(os_read(os, a, f.h, &v, 1, -1).n == 1);
    os_close(os, f.h);
    return c;
}

// Whether a file is marked read-only, once it's marked so if set.
static b32 readonly(Arena a, iz dir, Str name, b32 set)
{
    u32    access = FILE_READ_ATTRIBUTES | FILE_WRITE_ATTRIBUTES;
    Opened o      = openname(a, dir, name, access, FILE_OPEN, 0);
    CHECK(!o.err);
    if (set) {
        setattrs(o.h, ATTR_READONLY);
    }
    AttrTag t = attrtag(o.h);
    CloseHandle(o.h);
    return t.attrs & ATTR_READONLY;
}

// Remove all that a directory holds. How many entries it had.
static i32 clear(Os *os, Arena a, iz dir)
{
    i32 n = 0;
    Dir d = os_opendir(os, dir);
    CHECK(!d.err);
    for (Entry e; !d.err && (e = os_readdir(os, d.d)).name.data; n++) {
        if (e.type == FT_DIR) {
            iz h = os_open(os, a, dir, e.name, OS_READ|OS_DIR).h;
            clear(os, a, h);
            os_close(os, h);
            CHECK(!os_rmdir(os, a, dir, e.name));
        } else {
            CHECK(!os_unlink(os, a, dir, e.name));
        }
    }
    os_closedir(os, d.d);
    return n;
}

// Renames to a name that is taken, all in a directory of this name. One
// that fails leaves both files, or directories, as they were.
static void testreplace(Os *os, Arena a, iz top, Str name)
{
    i32 e = os_mkdir(os, a, top, name);
    CHECK(!e || e==E_EXIST);
    iz dir = os_open(os, a, top, name, OS_READ|OS_DIR).h;
    clear(os, a, dir);

    put(os, a, dir, "old", 'o');
    put(os, a, dir, "new", 'n');
    CHECK(!os_rename(os, a, dir, "new", dir, "old"));
    CHECK(get(os, a, dir, "old")=='n' && get(os, a, dir, "new")==-E_NOENT);

    // Open elsewhere, it's replaced only with POSIX semantics
    iz h = os_open(os, a, dir, "old", OS_READ).h;
    put(os, a, dir, "new", 'N');
    e = os_rename(os, a, dir, "new", dir, "old");
    CHECK(e==E_ACCES || (!e && like<LIKE_SMB));
    CHECK(get(os, a, dir, "old") == (e ? 'n' : 'N'));
    CHECK(get(os, a, dir, "new") == (e ? 'N' : -E_NOENT));
    os_close(os, h);
    CHECK(!e || !os_rename(os, a, dir, "new", dir, "old"));
    CHECK(get(os, a, dir, "old")=='N' && get(os, a, dir, "new")==-E_NOENT);

    // Marked read-only, it's replaced as well, unless without POSIX
    // semantics another link would lose its mark. What stays keeps it
    CHECK(readonly(a, dir, "old", 1));
    put(os, a, dir, "new", 'r');
    CHECK(!os_rename(os, a, dir, "new", dir, "old"));
    CHECK(get(os, a, dir, "old")=='r' && !readonly(a, dir, "old", 0));
    CHECK(readonly(a, dir, "old", 1));
    h = os_open(os, a, dir, "old", OS_READ).h;
    put(os, a, dir, "new", 'R');
    e = os_rename(os, a, dir, "new", dir, "old");
    CHECK(e==E_ACCES || (!e && like<LIKE_SMB));
    CHECK(get(os, a, dir, "old") == (e ? 'r' : 'R'));
    CHECK(readonly(a, dir, "old", 0) == !!e);
    os_close(os, h);
    CHECK(readonly(a, dir, "old", 1));
    CHECK(!os_link(os, a, dir, "old", dir, "link"));
    put(os, a, dir, "new", 'n');
    e = os_rename(os, a, dir, "new", dir, "old");
    CHECK(e==E_ACCES || (!e && like<LIKE_SMB));
    CHECK(readonly(a, dir, "old", 0)==!!e && readonly(a, dir, "link", 0));

    // To remove one takes the mark off no other link
    CHECK(!e || !os_unlink(os, a, dir, "old"));
    CHECK(readonly(a, dir, "link", 0));
    CHECK(!os_unlink(os, a, dir, "link"));
    CHECK(!e || !os_rename(os, a, dir, "new", dir, "old"));
    CHECK(get(os, a, dir, "old") == 'n');
    CHECK(lists(os, dir, "new")==0 && lists(os, dir, "link")==0);

    // The same file: its name in another case, and its other name
    CHECK(readonly(a, dir, "old", 1));
    CHECK(!os_rename(os, a, dir, "old", dir, "OLD"));
    CHECK(lists(os, dir, "OLD")==1 && lists(os, dir, "old")==0);
    CHECK(readonly(a, dir, "OLD", 0));
    CHECK(!os_link(os, a, dir, "OLD", dir, "link"));
    CHECK(!os_rename(os, a, dir, "OLD", dir, "link"));
    CHECK(lists(os, dir, "OLD")==1 && lists(os, dir, "link")==1);
    CHECK(!os_unlink(os, a, dir, "OLD") && !os_unlink(os, a, dir, "link"));

    // Directories: an empty one is replaced, unless the other can't be
    // moved, as a file in it is open
    CHECK(!os_mkdir(os, a, dir, "from") && !os_mkdir(os, a, dir, "to"));
    CHECK(readonly(a, dir, "to", 1));
    CHECK(!os_rename(os, a, dir, "from", dir, "to"));
    CHECK(lists(os, dir, "from")==0 && lists(os, dir, "to")==1);
    iz to = os_open(os, a, dir, "to", OS_READ|OS_DIR).h;
    put(os, a, to, "file", 'f');
    CHECK(!os_mkdir(os, a, dir, "from"));
    CHECK(os_rename(os, a, dir, "from", dir, "to") == E_NOTEMPTY);
    h = os_open(os, a, to, "file", OS_READ).h;
    os_close(os, to);
    CHECK(os_rename(os, a, dir, "to", dir, "from"));
    CHECK(lists(os, dir, "from")==1 && lists(os, dir, "to")==1);
    os_close(os, h);
    CHECK(!os_rename(os, a, dir, "to", dir, "from"));

    CHECK(clear(os, a, dir) == 1);
    os_close(os, dir);
    CHECK(!os_rmdir(os, a, top, name));
}

// Append to a file open twice, wherever the position is: it moves (-2), or
// stays (-3).
static void testappend(Os *os, Arena a, iz dir)
{
    u8  text[] = "abcdef";
    Iov v[]    = {{text, 1}, {text+1, 2}, {text+3, 3}};
    iz  f      = os_open(os, a, dir, "append",
                         OS_CREAT|OS_TRUNC|OS_READ|OS_WRITE).h;
    iz  g      = os_open(os, a, dir, "append", OS_READ|OS_WRITE).h;
    CHECK(os_write(os, a, g, v+1, 1, -1).n == 2);
    CHECK(os_write(os, a, f, v, 1, -2).n==1);
    CHECK(os_seek(os, f, 0, WH_CUR).n == 3);
    CHECK(os_seek(os, f, 1, WH_SET).n == 1);
    CHECK(os_write(os, a, f, v, 3, -3).n == 6);
    CHECK(os_seek(os, f, 0, WH_CUR).n == 1);
    u8  got[16] = {};
    Iov all     = {got, countof(got)};
    CHECK(os_read(os, a, g, &all, 1, 0).n == 9);
    CHECK(!memcmp(got, "bcaabcdef", 9));
    os_close(os, f);
    os_close(os, g);
    CHECK(!os_unlink(os, a, dir, "append"));
}

// Remove one of a file's two names while the file is open, marked read-only
// or not. With POSIX semantics the name is free at once.
static void testremove(Os *os, Arena a, iz dir)
{
    os_unlink(os, a, dir, "gone");
    os_unlink(os, a, dir, "link");
    for (b32 ro = 0; ro < 2; ro++) {
        put(os, a, dir, "gone", 'g');
        CHECK(!os_link(os, a, dir, "gone", dir, "link"));
        CHECK(!ro || readonly(a, dir, "gone", 1));
        iz h = os_open(os, a, dir, "gone", OS_READ).h;
        CHECK(!os_unlink(os, a, dir, "gone"));
        CHECK(lists(os, dir, "gone") == (like>=LIKE_SMB));
        if (like < LIKE_SMB) {
            put(os, a, dir, "gone", 'n');
            CHECK(!os_unlink(os, a, dir, "gone"));
        }
        os_close(os, h);
        CHECK(lists(os, dir, "gone") == 0);
        CHECK(!!readonly(a, dir, "link", 0) == ro);
        CHECK(get(os, a, dir, "link") == 'g');
        CHECK(!os_unlink(os, a, dir, "link"));
    }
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
    CHECK(!os_poll(os, a, 0, 0, 100000000));    // the answer comes, late
    CHECK(!os_stdio(os, 0).err);                // as for the next guest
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

int main(int argc, char **argv)
{
    iz    cap = 1<<20;
    byte *mem = os_alloc(cap);
    Arena a   = {mem, mem+cap};
    Os    os  = {};
    QueryPerformanceFrequency(&os.qpf);
    interruptevent = CreateEventW(0, 1, 0, 0);
    if (argc > 1) {
        Str    path = {(u8 *)argv[1], (iz)strlen(argv[1])};
        Handle dir  = os_mount(&os, a, path);
        if (dir.err) {
            printf("skipped: errno %d opening %s\n", dir.err, argv[1]);
            return 77;
        }
        testreplace(&os, a, dir.h, "shared");
    } else {
        iz dir = os_mount(&os, a, ".").h;
        testrename(&os, a, dir);
        testappend(&os, a, dir);
        testreplace(&os, a, dir, "replace");
        testremove(&os, a, dir);
        for (like = LIKE_1803; like <= LIKE_FAT; like++) {
            testremove(&os, a, dir);
            testreplace(&os, a, dir, "replace");
        }
        like = LIKE_ITSELF;
        testpipe(&os, a);
        testoverlapped(&os, a);
    }
    puts(failures ? "failed" : "ok");
    return !!failures;
}
