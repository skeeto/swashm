// wintime: time a Windows command pinned to one logical processor
//
// Usage: wintime CPU PROGRAM [ARG...]
//
// For bench/run.py --host (design §10.1's pinning on biron): starts
// PROGRAM suspended, sets its ProcessorAffinity to logical processor CPU
// alone (pick a P-core on hybrid parts), resumes it, waits, and then
// prints the program's standard output and error, which it collects
// through one pipe, followed by one line, in a single write (an ssh
// session's console reorders and drops characters between two
// writers):
//
//   wintime: WALL CPU STATUS
//
// WALL is the seconds from resuming to exit (QueryPerformanceCounter),
// CPU the process's user plus kernel seconds (GetProcessTimes, which
// has only scheduler-tick resolution, so run.py times by WALL), and
// STATUS its exit code. At most 1 MiB of output is kept. Arguments are
// quoted for CommandLineToArgv, and must not end in a backslash or
// contain quotes. CPU is decimal digits only, less than the bits in a
// pointer.
//
// Exit status: 0 when the program ran (whatever its own status), 2 on a
// usage error, such as a malformed CPU, or when it could not start.
//
//   $ gcc -O2 -o wintime.exe wintime.c
//
// This is free and unencumbered software released into the public domain.
typedef unsigned char      u8;
typedef int                i32;
typedef unsigned           u32;
typedef long long          i64;
typedef unsigned long long u64;
typedef __PTRDIFF_TYPE__   iz;
typedef __SIZE_TYPE__      uz;
typedef int                b32;

enum {
    CREATE_SUSPENDED       = 4,
    HANDLE_FLAG_INHERIT    = 1,
    INFINITE               = -1,
    STARTF_USESTDHANDLES   = 0x100,
};

typedef struct {
    u32 length;
    uz  descriptor;
    b32 inherit;
} SecurityAttributes;

typedef struct {
    u32 cb;
    uz  reserved;
    uz  desktop;
    uz  title;
    u32 x, y, xsize, ysize, xchars, ychars, fill, flags;
    short show, reserved2;
    uz  reserved3;
    uz  stdinput;
    uz  stdoutput;
    uz  stderror;
} StartupInfo;

typedef struct {
    uz  process;
    uz  thread;
    u32 pid;
    u32 tid;
} ProcessInfo;

#define W32(r) __declspec(dllimport) r __stdcall
W32(b32)  CloseHandle(uz);
W32(b32)  CreatePipe(uz *, uz *, SecurityAttributes *, u32);
W32(b32)  CreateProcessA(char *, char *, uz, uz, b32, u32, uz, char *,
                         StartupInfo *, ProcessInfo *);
W32(b32)  GetExitCodeProcess(uz, u32 *);
W32(b32)  GetProcessTimes(uz, u64 *, u64 *, u64 *, u64 *);
W32(uz)   GetStdHandle(u32);
W32(b32)  QueryPerformanceCounter(i64 *);
W32(b32)  QueryPerformanceFrequency(i64 *);
W32(b32)  ReadFile(uz, u8 *, u32, u32 *, uz);
W32(u32)  ResumeThread(uz);
W32(b32)  SetHandleInformation(uz, u32, u32);
W32(b32)  SetProcessAffinityMask(uz, uz);
W32(b32)  TerminateProcess(uz, u32);
W32(u32)  WaitForSingleObject(uz, u32);
W32(b32)  WriteFile(uz, u8 *, u32, u32 *, uz);

typedef struct {
    u8 *buf;
    iz  len;
    iz  cap;
} Out;

static void put(Out *o, char const *s)
{
    for (; *s && o->len<o->cap; s++) {
        o->buf[o->len++] = (u8)*s;
    }
}

static void putu(Out *o, u64 x)
{
    char  tmp[24];
    char *p = tmp + sizeof(tmp);
    *--p = 0;
    do {
        *--p = (char)('0' + x%10);
    } while (x /= 10);
    put(o, p);
}

// Microseconds as seconds with six decimals.
static void putsecs(Out *o, u64 us)
{
    char frac[8] = {0};
    putu(o, us/1000000);
    put(o, ".");
    for (i32 i = 5; i >= 0; i--, us /= 10) {
        frac[i] = (char)('0' + us%10);
    }
    put(o, frac);
}

static void writeout(Out *o, u32 h)
{
    u32 n;
    WriteFile(GetStdHandle(h), o->buf, (u32)o->len, &n, 0);
}

int main(int argc, char **argv)
{
    static u8 buf[1<<20];
    Out err = {buf, 0, sizeof(buf)};
    if (argc < 3) {
        put(&err, "usage: wintime CPU PROGRAM [ARG...]\n");
        writeout(&err, (u32)-12);
        return 2;
    }
    // Digits only, checked before the arithmetic: the bound is a mask
    // bit, so stopping at it leaves no room to overflow.
    u32 cpu = 0;
    b32 bad = !*argv[1];
    for (char *p = argv[1]; *p; p++) {
        if (*p<'0' || *p>'9' || cpu>=8*sizeof(uz)) {
            bad = 1;
            break;
        }
        cpu = cpu*10 + (u32)(*p - '0');
    }
    if (bad || cpu>=8*sizeof(uz)) {
        put(&err, "wintime: CPU must be a logical processor number, 0 to ");
        putu(&err, 8*sizeof(uz) - 1);
        put(&err, "\nusage: wintime CPU PROGRAM [ARG...]\n");
        writeout(&err, (u32)-12);
        return 2;
    }

    static char cmd[1<<15];
    Out c = {(u8 *)cmd, 0, sizeof(cmd)-1};
    for (i32 i = 2; i < argc; i++) {
        put(&c, i>2 ? " \"" : "\"");
        put(&c, argv[i]);
        put(&c, "\"");
    }
    cmd[c.len] = 0;

    uz rd, wr;
    SecurityAttributes sa = {sizeof(sa), 0, 1};
    if (!CreatePipe(&rd, &wr, &sa, 0) ||
            !SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0)) {
        put(&err, "wintime: cannot make a pipe\n");
        writeout(&err, (u32)-12);
        return 2;
    }
    StartupInfo si = {0};
    ProcessInfo pi = {0};
    si.cb        = sizeof(si);
    si.flags     = STARTF_USESTDHANDLES;
    si.stdinput  = GetStdHandle((u32)-10);
    si.stdoutput = wr;
    si.stderror  = wr;
    b32 ok = CreateProcessA(0, cmd, 0, 0, 1, CREATE_SUSPENDED, 0, 0, &si, &pi);
    CloseHandle(wr);                // EOF once the program exits
    if (!ok) {
        put(&err, "wintime: cannot start ");
        put(&err, argv[2]);
        put(&err, "\n");
        writeout(&err, (u32)-12);
        return 2;
    }
    if (!SetProcessAffinityMask(pi.process, (uz)1<<cpu)) {
        TerminateProcess(pi.process, 2);
        put(&err, "wintime: cannot pin to that processor\n");
        writeout(&err, (u32)-12);
        return 2;
    }

    i64 freq, t0, t1;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);
    ResumeThread(pi.thread);
    Out o = {buf, 0, sizeof(buf) - 64};
    for (;;) {
        u8  discard[4096];
        u8 *dst   = o.len<o.cap ? o.buf+o.len : discard;
        u32 avail = o.len<o.cap ? (u32)(o.cap - o.len) : sizeof(discard);
        u32 n     = 0;
        if (!ReadFile(rd, dst, avail, &n, 0) || !n) {
            break;
        }
        o.len += dst==discard ? 0 : (iz)n;
    }
    WaitForSingleObject(pi.process, (u32)INFINITE);
    QueryPerformanceCounter(&t1);
    CloseHandle(rd);

    u32 status = 0;
    u64 created, exited, kernel = 0, user = 0;
    GetExitCodeProcess(pi.process, &status);
    GetProcessTimes(pi.process, &created, &exited, &kernel, &user);
    CloseHandle(pi.thread);
    CloseHandle(pi.process);

    u64 ticks = (u64)(t1 - t0);
    u64 wall  = ticks/(u64)freq*1000000 + ticks%(u64)freq*1000000/(u64)freq;
    o.cap = sizeof(buf);
    if (o.len && o.buf[o.len-1]!='\n') {
        put(&o, "\n");
    }
    put(&o, "wintime: ");
    putsecs(&o, wall);
    put(&o, " ");
    putsecs(&o, (kernel + user)/10);
    put(&o, " ");
    putu(&o, status);
    put(&o, "\n");
    writeout(&o, (u32)-11);
    return 0;
}
