// swashm-wasi: run a WASI preview 1 program with swashm
//
// $ c++ -std=c++20 -O2 -fno-exceptions -fno-rtti -o swashm-wasi
//       wasi/main_posix.cpp libswashm.a
// (CMake builds it under SWASHM_WASI, from main_win32.cpp on Windows.)
//
// Usage: swashm-wasi [OPTION]... FILE.wasm [ARG]...
//
//   -d HOST[::GUEST]  mount the directory HOST at GUEST, read-write;
//                     GUEST defaults to HOST, backslashes as slashes
//   -r HOST[::GUEST]  the same, read-only
//   -e NAME[=VALUE]   set an environment variable, or pass the host's
//   -E                pass the host's whole environment
//   -f N              fuel for the whole run (unlimited)
//   -p N              cap on memories, in 64 KiB pages, at least 1
//   -s N              value stack bytes, at least 8 (1 MiB)
//   -R N              store region, MiB (1024; 256 on 32-bit hosts)
//   --dap             serve the Debug Adapter Protocol on stdin and
//                     stdout instead of running FILE.wasm, which with
//                     its ARGs becomes optional: launch's defaults
//   --                end of options
//
// FILE.wasm is a WASI preview 1 command: its wasi_snapshot_preview1
// imports link to this host, then its _start export runs. Its arguments
// are FILE.wasm as given, then the ARGs. Its environment is empty unless
// -e or -E fill it. Descriptors 0-2 are the host's standard streams, and
// the mounts follow from 3, in order.
//
// Mounts are airtight. Guest paths are resolved here, one name at a time
// from open directory handles; the system is never handed a path, so it
// never follows a symlink or a "..". A ".." stops at the directory the
// call started from, symlinks are read and followed here within it, and
// an absolute path or symlink target is refused. A read-only mount
// refuses every change with EROFS. Rights are kept as preview 1 defines
// them, and narrow only.
//
// Exit status: the program's own through proc_exit, or 0 when _start
// returns; 134 (3 on Windows) when it traps, throws, exhausts its stack
// or region, or runs out of fuel, with the status and a backtrace on
// stderr; 130 (Windows: STATUS_CONTROL_C_EXIT) when Ctrl-C stops it;
// 125 when swashm-wasi itself fails: usage, an unreadable FILE or
// mount, a module that fails to load or link, or no _start.
//
// With --dap, swashm-wasi is a debug adapter for one program at a time,
// at the level of Wasm instructions (dap.cpp, doc/wasi.md).
//
// This file is the portable core. main_posix.cpp (Linux, macOS) and
// main_win32.cpp include it and implement the platform API, and
// main_test.cpp implements it in memory for tests and fuzzing. Another
// program can include any of these, and give the guest its standard
// streams (doc/wasi.md's Embedding).
//
// This is free and unencumbered software released into the public domain.
#include "../swashm.h"

using u8   = unsigned char;
using u16  = unsigned short;
using b32  = decltype(0);
using i32  = decltype(0);
using u32  = decltype(0u);
using i64  = decltype(0ll);
using u64  = decltype(0ull);
using iz   = decltype((u8 *)0 - (u8 *)0);
using uz   = decltype(sizeof(0));
using byte = decltype('0');

#define assert(c)   while (!(c)) __builtin_trap()
#define countof(a)  (iz)(sizeof(a) / sizeof(*(a)))

template<typename T>
void *operator new(uz, T *p) noexcept { return p; }

struct Arena {
    byte *beg = {};
    byte *end = {};
};

[[noreturn]] static void os_oom();

// Whether count T fit in the arena, for sizes a guest controls.
template<typename T>
static b32 fits(Arena *a, iz count)
{
    iz pad = -(uz)a->beg & (alignof(T) - 1);
    return count>=0 && count<(a->end - a->beg - pad)/(iz)sizeof(T);
}

template<typename T>
static T *alloc(Arena *a, iz count = 1)
{
    if (!fits<T>(a, count)) {
        os_oom();
    }
    iz pad = -(uz)a->beg & (alignof(T) - 1);
    T *r   = (T *)(a->beg + pad);
    a->beg += pad + count*(iz)sizeof(T);
    for (iz i = 0; i < count; i++) {
        new (r+i) T();
    }
    return r;
}

static void copybytes(void *dst, void *src, iz len)
{
    if (len) __builtin_memcpy(dst, src, (uz)len);
}

struct Str {
    union {
        u8         *data = 0;
        char const *cdata;
    };
    iz len = 0;

    Str() = default;

    constexpr Str(u8 *data, iz len) : data{data}, len{len} {}

    template<iz N>
    constexpr Str(char const (&s)[N]) : cdata{s}, len{N-1} {}

    u8 &operator[](iz i)
    {
        assert(i>=0 && i<len);
        return data[i];
    }

    bool operator==(Str s)
    {
        return len==s.len && (!len || !__builtin_memcmp(data, s.data, (uz)len));
    }
};

static Str cuthead(Str s, iz n)
{
    assert(n>=0 && n<=s.len);
    s.data += n;
    s.len  -= n;
    return s;
}

static Str takehead(Str s, iz n)
{
    assert(n>=0 && n<=s.len);
    s.len = n;
    return s;
}

// Index of the first c in s, or -1.
static iz findbyte(Str s, u8 c)
{
    for (iz i = 0; i < s.len; i++) {
        if (s[i] == c) return i;
    }
    return -1;
}

static Str fromswashm(swashm_Str s)
{
    return {s.data, s.len};
}

static swashm_Str toswashm(Str s)
{
    return {s.data, s.len};
}


// WASI preview 1, numbered as wasip1.h

enum : i32 {
    E_2BIG = 1, E_ACCES, E_ADDRINUSE, E_ADDRNOTAVAIL, E_AFNOSUPPORT, E_AGAIN,
    E_ALREADY, E_BADF, E_BADMSG, E_BUSY, E_CANCELED, E_CHILD, E_CONNABORTED,
    E_CONNREFUSED, E_CONNRESET, E_DEADLK, E_DESTADDRREQ, E_DOM, E_DQUOT,
    E_EXIST, E_FAULT, E_FBIG, E_HOSTUNREACH, E_IDRM, E_ILSEQ, E_INPROGRESS,
    E_INTR, E_INVAL, E_IO, E_ISCONN, E_ISDIR, E_LOOP, E_MFILE, E_MLINK,
    E_MSGSIZE, E_MULTIHOP, E_NAMETOOLONG, E_NETDOWN, E_NETRESET,
    E_NETUNREACH, E_NFILE, E_NOBUFS, E_NODEV, E_NOENT, E_NOEXEC, E_NOLCK,
    E_NOLINK, E_NOMEM, E_NOMSG, E_NOPROTOOPT, E_NOSPC, E_NOSYS, E_NOTCONN,
    E_NOTDIR, E_NOTEMPTY, E_NOTRECOVERABLE, E_NOTSOCK, E_NOTSUP, E_NOTTY,
    E_NXIO, E_OVERFLOW, E_OWNERDEAD, E_PERM, E_PIPE, E_PROTO,
    E_PROTONOSUPPORT, E_PROTOTYPE, E_RANGE, E_ROFS, E_SPIPE, E_SRCH,
    E_STALE, E_TIMEDOUT, E_TXTBSY, E_XDEV, E_NOTCAPABLE,
};

// Host function results that aren't errnos: stop the exec instead.
enum : i32 {
    STOP_FUEL = -1,                 // out of fuel, before any effect
};

enum : u64 {
    R_FD_DATASYNC             = 1ull << 0,
    R_FD_READ                 = 1ull << 1,
    R_FD_SEEK                 = 1ull << 2,
    R_FD_FDSTAT_SET_FLAGS     = 1ull << 3,
    R_FD_SYNC                 = 1ull << 4,
    R_FD_TELL                 = 1ull << 5,
    R_FD_WRITE                = 1ull << 6,
    R_FD_ADVISE               = 1ull << 7,
    R_FD_ALLOCATE             = 1ull << 8,
    R_PATH_CREATE_DIRECTORY   = 1ull << 9,
    R_PATH_CREATE_FILE        = 1ull << 10,
    R_PATH_LINK_SOURCE        = 1ull << 11,
    R_PATH_LINK_TARGET        = 1ull << 12,
    R_PATH_OPEN               = 1ull << 13,
    R_FD_READDIR              = 1ull << 14,
    R_PATH_READLINK           = 1ull << 15,
    R_PATH_RENAME_SOURCE      = 1ull << 16,
    R_PATH_RENAME_TARGET      = 1ull << 17,
    R_PATH_FILESTAT_GET       = 1ull << 18,
    R_PATH_FILESTAT_SET_SIZE  = 1ull << 19,
    R_PATH_FILESTAT_SET_TIMES = 1ull << 20,
    R_FD_FILESTAT_GET         = 1ull << 21,
    R_FD_FILESTAT_SET_SIZE    = 1ull << 22,
    R_FD_FILESTAT_SET_TIMES   = 1ull << 23,
    R_PATH_SYMLINK            = 1ull << 24,
    R_PATH_REMOVE_DIRECTORY   = 1ull << 25,
    R_PATH_UNLINK_FILE        = 1ull << 26,
    R_POLL_FD_READWRITE       = 1ull << 27,

    // The most each kind of descriptor may hold
    R_DIR = R_PATH_CREATE_DIRECTORY | R_PATH_CREATE_FILE |
            R_PATH_LINK_SOURCE | R_PATH_LINK_TARGET | R_PATH_OPEN |
            R_FD_READDIR | R_PATH_READLINK | R_PATH_RENAME_SOURCE |
            R_PATH_RENAME_TARGET | R_PATH_FILESTAT_GET |
            R_PATH_FILESTAT_SET_SIZE | R_PATH_FILESTAT_SET_TIMES |
            R_FD_FILESTAT_GET | R_FD_FILESTAT_SET_TIMES | R_PATH_SYMLINK |
            R_PATH_REMOVE_DIRECTORY | R_PATH_UNLINK_FILE | R_FD_SYNC |
            R_FD_DATASYNC,
    R_FILE = R_FD_DATASYNC | R_FD_READ | R_FD_SEEK | R_FD_FDSTAT_SET_FLAGS |
             R_FD_SYNC | R_FD_TELL | R_FD_WRITE | R_FD_ADVISE |
             R_FD_ALLOCATE | R_FD_FILESTAT_GET | R_FD_FILESTAT_SET_SIZE |
             R_FD_FILESTAT_SET_TIMES | R_POLL_FD_READWRITE,
    R_STDIO = R_FD_DATASYNC | R_FD_READ | R_FD_SEEK | R_FD_FDSTAT_SET_FLAGS |
              R_FD_SYNC | R_FD_TELL | R_FD_WRITE | R_FD_ADVISE |
              R_FD_FILESTAT_GET | R_POLL_FD_READWRITE,  // of any kind: a
                                    // directory's list and change nothing
    R_TTY  = R_FD_READ | R_FD_WRITE | R_FD_FDSTAT_SET_FLAGS |
             R_FD_FILESTAT_GET | R_FD_FILESTAT_SET_TIMES |
             R_POLL_FD_READWRITE,   // wasi-libc's isatty: no seek, no tell
    R_VIRT = R_FD_FDSTAT_SET_FLAGS | R_FD_FILESTAT_GET |
             R_POLL_FD_READWRITE,   // a Stdio's, and to read or write
};

enum : u8 {
    FT_UNKNOWN, FT_BLOCK, FT_CHAR, FT_DIR, FT_REG, FT_SOCKET_DGRAM,
    FT_SOCKET_STREAM, FT_SYMLINK,
};

enum : u32 {
    FDF_APPEND   = 1<<0,
    FDF_DSYNC    = 1<<1,
    FDF_NONBLOCK = 1<<2,
    FDF_RSYNC    = 1<<3,
    FDF_SYNC     = 1<<4,
    FDF_ALL      = (1<<5) - 1,

    OF_CREAT     = 1<<0,
    OF_DIRECTORY = 1<<1,
    OF_EXCL      = 1<<2,
    OF_TRUNC     = 1<<3,
    OF_ALL       = (1<<4) - 1,

    FST_ATIM     = 1<<0,
    FST_ATIM_NOW = 1<<1,
    FST_MTIM     = 1<<2,
    FST_MTIM_NOW = 1<<3,
    FST_ALL      = (1<<4) - 1,

    LOOKUP_FOLLOW = 1<<0,

    WH_SET = 0, WH_CUR, WH_END,

    CLK_REALTIME = 0, CLK_MONOTONIC, CLK_PROCESS, CLK_THREAD,

    EVT_CLOCK = 0, EVT_FD_READ, EVT_FD_WRITE,
    SUBCLOCK_ABSTIME  = 1<<0,
    EVENT_FD_HANGUP   = 1<<0,
};


// Platform API

struct Os;                          // the platform's state
struct OsDir;                       // a platform directory stream

enum {                              // os_open flags
    OS_READ     = 1<<0,
    OS_WRITE    = 1<<1,
    OS_CREAT    = 1<<2,             // never with OS_DIR
    OS_EXCL     = 1<<3,
    OS_TRUNC    = 1<<4,
    OS_DIR      = 1<<5,             // ENOTDIR unless a directory
    OS_SEARCH   = 1<<6,             // only to look up names beneath it
    OS_APPEND   = 1<<7,
    OS_NONBLOCK = 1<<8,
};

struct Handle {
    iz  h;
    i32 err;
    u8  type;                       // FT_*
    u8  tty;                        // a terminal or console
    u8  append;                     // os_stdio: opened to append, as >> does
};

struct Stat {
    u64 dev;
    u64 ino;
    u64 nlink;
    u64 size;
    u64 atim;                       // ns since 1970
    u64 mtim;
    u64 ctim;
    u8  type;
    i32 err;
};

struct Iov {
    u8 *buf;
    iz  len;
};

struct Count {
    i64 n;
    i32 err;
};

struct Link {
    Str target;
    i32 err;
};

struct Entry {
    Str name;                       // null data at the end
    u64 ino;
    u8  type;
    i32 err;
};

struct Dir {
    OsDir *d;
    i32    err;
};

struct Poll {
    iz  h;                          // in
    u8  type;                       // in: its FT_*
    u8  write;                      // in: wait to write, not to read
    u8  ready;                      // out
    u8  hangup;                     // out
};

// The platform layers implement these. Names are single components,
// never ".", "..", or holding a separator or NUL, and empty only where
// noted, for the directory handle itself. Nothing follows a symlink: a
// symlink is opened (ELOOP), statted, renamed or removed as itself.
// Errors are WASI errnos, E_INTR only for Ctrl-C during a wait.
static Handle os_open(Os *, Arena, iz dir, Str name, i32 flags);  // empty
static void   os_close(Os *, iz h);
static Count  os_read(Os *, Arena, iz h, Iov *, i32 n, i64 off);  // -1
static Count  os_write(Os *, Arena, iz h, Iov *, i32 n, i64 off); // at the
                                    // position, -2 at the end (append), -3
                                    // the same, but the position stays
static Count  os_seek(Os *, iz h, i64 off, i32 whence);
static i32    os_sync(Os *, iz h, b32 dataonly);     // EINVAL if h can't
                                    // be synced: a pipe, a file in /proc
static i32    os_truncate(Os *, iz h, i64 size);
static i32    os_setflags(Os *, iz h, i32 flags);    // OS_APPEND, NONBLOCK,
                                    // for this program alone: others share
                                    // the standard streams
static Stat   os_stat(Os *, Arena, iz dir, Str name);        // empty
static i32    os_utimes(Os *, Arena, iz dir, Str name,       // empty
                        u64 atim, u64 mtim, u32 fstflags);
static Link   os_readlink(Os *, Arena *, iz dir, Str name);  // EINVAL if
                                                // not a symlink
static i32    os_mkdir(Os *, Arena, iz dir, Str name);
static i32    os_rmdir(Os *, Arena, iz dir, Str name);
static i32    os_unlink(Os *, Arena, iz dir, Str name);      // not a dir
static i32    os_rename(Os *, Arena, iz dir, Str name, iz to, Str toname);
static i32    os_link(Os *, Arena, iz dir, Str name, iz to, Str toname);
static i32    os_symlink(Os *, Arena, Str target, iz dir, Str name,
                         b32 isdir);        // the target is a directory
static Dir    os_opendir(Os *, iz h);
static Entry  os_readdir(Os *, OsDir *);    // no "." or ".."; the name is
                                    // good until the next call
static void   os_closedir(Os *, OsDir *);
static Handle os_stdio(Os *, i32 fd);       // 0-2; err when closed
static void   os_endstdio(Os *, iz h);      // the program closed it
static Handle os_mount(Os *, Arena, Str path);   // a directory, by host
                                                 // rules
static i64    os_clock(Os *, i32 id);       // ns, -1 if unknown
static i64    os_clockres(Os *, i32 id);
static i32    os_random(Os *, u8 *, iz len);
static i32    os_poll(Os *, Arena, Poll *, i32 n, i64 timeout);  // ns, -1
                                                                 // forever
static void   os_yield(Os *);
static Str   *os_environ(Os *, Arena *, i32 *n);  // NAME=VALUE
static Str    os_readfile(Os *, Arena, Str path);  // or null data
static byte  *os_alloc(iz len);             // zeroed, or 0
static void   os_free(byte *, iz len);      // pages os_alloc gave
static void   os_print(Os *, Str);          // diagnostics, on stderr
static void   os_oninterrupt(Os *, swashm_Exec *);  // Ctrl-C
static void  *os_memhook(void *ctx, void *ptr, iz old, iz size, iz max);
static i32    os_exitcode(i64 status);      // run()'s status as the process's

// For --dap: the channel on the standard streams, and a thread to read
// it. A thread runs fn(ctx) until it returns 0, and os_wait, with the one
// lock held, releases it until an os_wake.
static iz     os_recv(Os *, u8 *, iz cap);  // stdin: bytes, 0 at its end
static b32    os_send(Os *, Str);           // stdout, all of it, or 0
static b32    os_thread(Os *, b32 (*fn)(void *), void *ctx);  // 0: failed
static void   os_lock(Os *);
static void   os_unlock(Os *);
static void   os_wait(Os *);
static void   os_wake(Os *);


// Output: appending, with a sticky error, flushed to stderr

struct Buf {
    u8   *data;
    iz    len;
    iz    cap;
    Os   *os;
    void (*sink)(void *, Str);      // in os_print's place, with sinkctx
    void *sinkctx;
};

static Buf *newbuf(Arena *a, Os *os, iz cap)
{
    Buf *b  = alloc<Buf>(a);
    b->data = alloc<u8>(a, cap);
    b->cap  = cap;
    b->os   = os;
    return b;
}

static void flush(Buf *b)
{
    if (b->len && b->sink) {
        b->sink(b->sinkctx, {b->data, b->len});
    } else if (b->len) {
        os_print(b->os, {b->data, b->len});
    }
    b->len = 0;
}

static void print(Buf *b, Str s)
{
    for (iz off = 0; off < s.len;) {
        iz avail = b->cap - b->len;
        iz n     = avail<s.len-off ? avail : s.len-off;
        copybytes(b->data+b->len, s.data+off, n);
        b->len += n;
        off    += n;
        if (b->len == b->cap) {
            flush(b);
        }
    }
}

static void printu64(Buf *b, u64 x)
{
    u8  tmp[24];
    u8 *end = tmp + countof(tmp);
    u8 *p   = end;
    do {
        *--p = (u8)('0' + x%10);
    } while (x /= 10);
    print(b, {p, end - p});
}

static void printi64(Buf *b, i64 x)
{
    if (x < 0) {
        print(b, "-");
    }
    printu64(b, x<0 ? -(u64)x : (u64)x);
}

static void printhex(Buf *b, u64 x, i32 digits)
{
    u8 tmp[16];
    for (i32 i = digits-1; i >= 0; i--) {
        tmp[i] = (u8)"0123456789abcdef"[x & 15];
        x >>= 4;
    }
    print(b, "0x");
    print(b, {tmp, digits});
}

// A string as text, its control and non-ASCII bytes escaped.
static void printquoted(Buf *b, Str s)
{
    print(b, "\"");
    for (iz i = 0; i < s.len; i++) {
        u8 c = s[i];
        if (c=='"' || c=='\\') {
            u8 e[2] = {'\\', c};
            print(b, {e, 2});
        } else if (c<0x20 || c>=0x7f) {
            u8 e[4] = {'\\', 'x', (u8)"0123456789abcdef"[c>>4],
                       (u8)"0123456789abcdef"[c&15]};
            print(b, {e, 4});
        } else {
            print(b, {&c, 1});
        }
    }
    print(b, "\"");
}


// Guest memory: the instance's linear memory, i32 addresses only

struct Mem {
    u8 *base;
    u64 len;
};

static b32 inrange(Mem m, u64 ptr, u64 len)
{
    return ptr<=m.len && len<=m.len-ptr;
}

// Guest bytes, already checked by inrange.
static Str gstr(Mem m, u64 ptr, u64 len)
{
    return {m.base+ptr, (iz)len};
}

static u16 ld16(u8 *p)
{
    return (u16)(p[0] | p[1]<<8);
}

static u32 ld32(u8 *p)
{
    return (u32)p[0] | (u32)p[1]<<8 | (u32)p[2]<<16 | (u32)p[3]<<24;
}

static u64 ld64(u8 *p)
{
    return ld32(p) | (u64)ld32(p+4)<<32;
}

static void st16(u8 *p, u16 v)
{
    p[0] = (u8)(v >> 0);
    p[1] = (u8)(v >> 8);
}

static void st32(u8 *p, u32 v)
{
    p[0] = (u8)(v >>  0);
    p[1] = (u8)(v >>  8);
    p[2] = (u8)(v >> 16);
    p[3] = (u8)(v >> 24);
}

static void st64(u8 *p, u64 v)
{
    st32(p+0, (u32)(v >>  0));
    st32(p+4, (u32)(v >> 32));
}

// Whether s is UTF-8, generalized to allow surrogates as WTF-8 does, so
// that Windows names round-trip. No overlong forms, nothing past U+10FFFF.
static b32 utf8ok(Str s)
{
    for (iz i = 0; i < s.len;) {
        u8  c  = s[i++];
        i32 n  = 0;
        u8  lo = 0x80;
        u8  hi = 0xbf;
        if (c < 0x80) {
            continue;
        } else if (c>=0xc2 && c<=0xdf) {
            n = 1;
        } else if (c>=0xe0 && c<=0xef) {
            n  = 2;
            lo = c==0xe0 ? 0xa0 : 0x80;
        } else if (c>=0xf0 && c<=0xf4) {
            n  = 3;
            lo = c==0xf0 ? 0x90 : 0x80;
            hi = c==0xf4 ? 0x8f : 0xbf;
        } else {
            return 0;
        }
        if (n>s.len-i || s[i]<lo || s[i]>hi) {
            return 0;
        }
        for (i32 k = 1; k < n; k++) {
            if (s[i+k]<0x80 || s[i+k]>0xbf) {
                return 0;
            }
        }
        i += n;
    }
    return 1;
}


// Descriptors

enum {
    FDMAX   = 1<<16,                // descriptors open at once
    NAMEMAX = 1<<10,                // a directory entry's name, kept to
};                                  //   read it again: at most 765 bytes
                                    //   on Windows, and 1,023 on macOS

struct DirState {                   // a directory's listing in progress
    DirState *next;                 // on the free list
    OsDir    *d;                    // 0 until the first fd_readdir
    u64       pos;                  // the cookie of d's next entry
    u64       cookie;               // the kept entry's, 0 for none
    u64       ino;
    u8        type;
    i32       len;
    u8        name[NAMEMAX];
};

struct Fd {
    iz        h;
    u64       base;                 // rights
    u64       inherit;
    Str       preopen;              // a mount's guest name, or null data
    DirState *dir;                  // its listing, or 0
    u16       flags;                // FDF_*
    u8        type;                 // FT_*
    u8        open;
    u8        ro;                   // in a read-only mount
    u8        tty;                  // no seeking: ESPIPE, not ENOTCAPABLE
    u8        keep;                 // the host's stdio: never os_close'd
    u8        virt;                 // a Stdio's: 1 + its stream, 0-2
    u8        append;               // the host's stdio, opened to append:
                                    //   always does, so APPEND stays set
    // What paygap knows of a file, as long as Wasi.epoch stays the same
    i64       epoch;
    i64       pos;                  // its position, but 0 if that can't be
                                    //   past the end, and -1 to ask for it
    u64       end;                  // its size, at least
};

struct Import;
struct Wasi;

// The guest's standard streams where they aren't the host's: --dap's, or
// those of a program that includes this file. To the guest each is a
// terminal. io runs on the guest's thread, within the guest's call, to
// read, write, wait for input or sleep. It must not call the guest, which
// would take that call's scratch. It gives how many bytes it moved, or an
// errno. It waits up to timeout ns, at most 2^62, and then gives E_AGAIN,
// or, if timeout is -1, for as long as it takes. By stream:
//   0     Into v, what stdin has, or 0 bytes at its end. It waits while
//         there is nothing. With no v (n is 0), it only waits.
//   1, 2  From v, to stdout or stderr. It waits while there is no room, and
//         if timeout is -1 it should until all of v is out, as a pipe does:
//         not every guest looks at how much went. poll_oneoff takes both
//         for ready.
//   -1    Nothing: the guest sleeps, so it only waits.
// While the guest polls files, alone (-1) or with stdin (0), io is asked
// every 10 ms, with a timeout of 0.
// E_INTR stops the exec as Ctrl-C does during a wait, and a resume makes
// the guest's call again, with the same v. If bytes had moved, io goes on
// from there, and counts them with the rest, or forgets them if the exec
// is abandoned. A sleep still ends when it was to.
struct Stdio {
    Count (*io)(void *ctx, i32 stream, Iov *v, i32 n, i64 timeout);
    void   *ctx;
};

struct Bind {
    Wasi        *w;
    Import      *imp;
    swashm_Func *func;              // the host function of this binding
};

struct Strs {                       // the program's arguments or variables
    Str *v;
    i32  n;
    u64  size;                      // in bytes, each with a NUL
};

static Strs newstrs(Str *v, i32 n)
{
    Strs r = {v, n, 0};
    for (i32 i = 0; i < n; i++) {
        r.size += (u64)v[i].len + 1;
    }
    return r;
}

struct Wasi {
    Os            *os;
    Arena          perm;            // the descriptor table, listings
    Arena          scratch;         // each call starts it afresh
    Fd            *fds;
    i32            nfds;            // slots ever used
    i32            cap;
    i32            lowfree;         // no closed slot below this
    DirState      *freedirs;
    Strs           args;
    Strs           env;
    swashm_Memory *memory;          // the export "memory", once ready
    swashm_Call   *call;            // the call in progress, for fuel
    i64            spent;           //   and what it has charged,
    i64            kept;            //   and of that, for work it wouldn't
                                    //   do again
    i64            refund;          // what a call stopped out of fuel had
                                    //   charged, to be charged again
    i32            slicecalls;      // calls left in a slice, or 0
    b32            sliceend;        // a call ended a slice
    b32            outoffuel;       // a call's own charge failed
    b32            unlimited;       // the fuel, so files grow for free
    i64            epoch;           // changes when a file may get smaller
    Bind          *binds;
    u32            exitcode;
    b32            exited;
    Stdio          stdio;           // the guest's streams, if io is set
};

static Fd *getfd(Wasi *w, u32 fd)
{
    if (fd>=(u32)w->nfds || !w->fds[fd].open) {
        return 0;
    }
    return w->fds + fd;
}

// The lowest closed slot, cleared, or -1 when the table is full. It's
// free until its open is set. It may move the table, so pointers from
// getfd are stale afterwards.
static i32 newfd(Wasi *w)
{
    for (i32 i = w->lowfree; i < w->nfds; i++) {
        if (!w->fds[i].open) {
            w->lowfree = i;
            w->fds[i]  = Fd{};
            return i;
        }
    }
    w->lowfree = w->nfds;           // so that a full table is searched once
    if (w->nfds == w->cap) {
        i32 cap = w->cap ? w->cap*2 : 16;
        if (cap>FDMAX || !fits<Fd>(&w->perm, cap)) {
            return -1;
        }
        Fd *fds = alloc<Fd>(&w->perm, cap);
        copybytes(fds, w->fds, w->nfds*(iz)sizeof(Fd));
        w->fds = fds;
        w->cap = cap;
    }
    w->fds[w->nfds] = Fd{};
    return w->nfds++;
}

static void closefd(Wasi *w, i32 fd)
{
    Fd *f = w->fds + fd;
    if (f->dir) {
        if (f->dir->d) {
            os_closedir(w->os, f->dir->d);
        }
        f->dir->next = w->freedirs;
        w->freedirs  = f->dir;
    }
    if (!f->keep) {
        os_close(w->os, f->h);
    } else if (!f->virt) {
        os_endstdio(w->os, f->h);
    }
    *f = Fd{};
    w->lowfree = fd<w->lowfree ? fd : w->lowfree;
}

static u64 typerights(u8 type, b32 tty)
{
    return type==FT_DIR ? R_DIR : tty ? R_TTY : R_FILE;
}

// Fuel for host work, charged before its effects: a unit per 32 bytes,
// as memory.copy pays. A failure stops the call (hostcall), even where
// the function returns an error in STOP_FUEL's place. After one, smaller
// charges fail too, or the call might still go on to its effects.
static i32 charge(Wasi *w, u64 bytes)
{
    if (w->outoffuel ||
        (w->call && swashm_charge(w->call, (long long)(bytes >> 5)))) {
        w->outoffuel = 1;
        return STOP_FUEL;
    }
    w->spent += (i64)(bytes >> 5);
    return 0;
}

// The same for work that a call which stops out of fuel goes on from when
// it runs again, so that this isn't refunded.
static i32 chargekept(Wasi *w, u64 bytes)
{
    i32 e = charge(w, bytes);
    w->kept += e ? 0 : (i64)(bytes >> 5);
    return e;
}


// Paths: walked one name at a time from a directory handle. Handles
// opened on the way form a stack over the borrowed base; ".." pops one
// and fails at the base. A symlink's target is spliced in front of the
// rest of the path, from the directory holding the link.

enum {
    PATHMAX  = 1<<15,               // a path's bytes, symlinks expanded
    LINKMAX  = 40,                  // symlinks expanded in one walk
    DEPTHMAX = 1<<12,               // handles open in one walk
    WALKFUEL = 16,                  // fuel per name walked, or directory
                                    //   opened to list: a system call
};

struct Walk {
    iz  *stack;                     // handles, [0] the borrowed base
    i32  depth;                     // handles above the base, to close
    i32  cap;
    Str  rest;                      // the path left after name
    Str  name;                      // the last component, empty for the
                                    //   directory itself
    b32  slash;                     // a slash followed name
    i32  links;
    i32  err;
};

static iz walkdir(Walk *k)
{
    return k->stack[k->depth];
}

static b32 push(Arena *a, Walk *k, iz h)
{
    if (k->depth+1 == DEPTHMAX) {
        k->err = E_NAMETOOLONG;
        return 0;
    } else if (k->depth+1 == k->cap) {
        iz *s = alloc<iz>(a, k->cap*2);
        copybytes(s, k->stack, k->cap*(iz)sizeof(iz));
        k->stack = s;
        k->cap  *= 2;
    }
    k->stack[++k->depth] = h;
    return 1;
}

// Name c, in the walk's current directory, is a symlink: put its target
// in front of the rest of the path, a slash between when the rest is
// nonempty or slash asks for one.
static b32 expand(Wasi *w, Arena *a, Walk *k, Str c, b32 slash)
{
    if (++k->links > LINKMAX) {
        k->err = E_LOOP;
        return 0;
    }
    Link r = os_readlink(w->os, a, walkdir(k), c);
    Str  t = r.target;
    if (r.err) {
        k->err = r.err;
        return 0;
    } else if (!t.len) {
        k->err = E_NOENT;
        return 0;
    } else if (t[0]=='/' || findbyte(t, 0)>=0) {
        k->err = E_NOTCAPABLE;      // absolute: out of the mount
        return 0;
    }
    slash = slash || k->rest.len;
    iz len = t.len + slash + k->rest.len;
    if (len > PATHMAX) {
        k->err = E_NAMETOOLONG;
        return 0;
    }
    u8 *p = alloc<u8>(a, len);
    copybytes(p, t.data, t.len);
    if (slash) {
        p[t.len] = '/';
    }
    copybytes(p+t.len+slash, k->rest.data, k->rest.len);
    k->rest = {p, len};
    return 1;
}

// Walk the rest of the path to its last component.
static void walknext(Wasi *w, Arena *a, Walk *k)
{
    for (;;) {
        if (charge(w, WALKFUEL<<5)) {
            k->err = STOP_FUEL;     // a long walk pays as it goes
            return;
        }
        Str s = k->rest;
        iz  i = 0;
        for (; i<s.len && s[i]!='/'; i++) {}
        iz  j = i;
        for (; j<s.len && s[j]=='/'; j++) {}
        Str c    = takehead(s, i);
        k->rest  = cuthead(s, j);
        b32 last = !k->rest.len;

        if (c == Str("..")) {
            if (!k->depth) {
                k->err = E_NOTCAPABLE;
                return;
            }
            os_close(w->os, k->stack[k->depth--]);
        } else if (c.len && !(c == Str("."))) {
            if (last) {
                k->name  = c;
                k->slash = j > i;
                return;
            }
            Handle o = os_open(w->os, *a, walkdir(k), c, OS_DIR|OS_SEARCH);
            if (o.err == E_LOOP) {
                if (!expand(w, a, k, c, 1)) return;
                continue;
            } else if (o.err) {
                k->err = o.err;
                return;
            } else if (!push(a, k, o.h)) {
                os_close(w->os, o.h);
                return;
            }
        }
        if (last) {
            k->name  = {};          // the directory itself
            k->slash = j > i;
            return;
        }
    }
}

// Begin a walk of a guest path from base, up to its last component.
static Walk walk(Wasi *w, Arena *a, iz base, Str path)
{
    Walk k     = {};
    k.cap      = 8;
    k.stack    = alloc<iz>(a, k.cap);
    k.stack[0] = base;
    if (!path.len) {
        k.err = E_NOENT;
    } else if (path.len > PATHMAX) {
        k.err = E_NAMETOOLONG;
    } else if (charge(w, (u64)path.len)) {
        k.err = STOP_FUEL;
    } else if (findbyte(path, 0) >= 0) {
        k.err = E_INVAL;
    } else if (!utf8ok(path)) {
        k.err = E_ILSEQ;
    } else if (path[0] == '/') {
        k.err = E_NOTCAPABLE;
    } else {
        k.rest = path;
        walknext(w, a, &k);
    }
    return k;
}

// The walk's last name is a symlink to follow: continue through it.
static void walkfollow(Wasi *w, Arena *a, Walk *k)
{
    Str c   = k->name;
    k->name = {};
    if (expand(w, a, k, c, k->slash)) {
        k->slash = 0;
        walknext(w, a, k);
    }
}

static void walkclose(Wasi *w, Walk *k)
{
    for (; k->depth > 0; k->depth--) {
        os_close(w->os, k->stack[k->depth]);
    }
}

// Stat the walk's last name, following it while it is a symlink and
// follow asks, or a slash follows it.
static Stat walkstat(Wasi *w, Arena *a, Walk *k, b32 follow)
{
    Stat s = {};
    while (!k->err) {
        s = os_stat(w->os, *a, walkdir(k), k->name);
        if (s.err || s.type!=FT_SYMLINK || !(follow || k->slash)) {
            break;
        }
        walkfollow(w, a, k);
    }
    if (k->err) {
        s.err = k->err;
    }
    return s;
}

// The descriptor of a path call's directory, with the rights it needs.
static i32 pathfd(Wasi *w, u32 fd, u64 rights, Fd **out)
{
    Fd *f = getfd(w, fd);
    *out  = f;
    if (!f) {
        return E_BADF;
    } else if (f->type != FT_DIR) {
        return E_NOTDIR;
    } else if ((f->base & rights) != rights) {
        return E_NOTCAPABLE;
    }
    return 0;
}

static i32 checktimes(u32 fst)
{
    if (fst&~FST_ALL || (fst&FST_ATIM && fst&FST_ATIM_NOW) ||
        (fst&FST_MTIM && fst&FST_MTIM_NOW)) {
        return E_INVAL;
    }
    return 0;
}


// The calls, each as Impl: args in slots, an errno or STOP_* out

using Impl = i32 (*)(Wasi *, Mem, Arena, u64 *);

static i32 sizesget(Mem m, Strs s, u32 countp, u32 sizep)
{
    if (!inrange(m, countp, 4) || !inrange(m, sizep, 4)) {
        return E_FAULT;
    } else if (s.size > 0xffffffff) {
        return E_OVERFLOW;
    }
    st32(m.base+countp, (u32)s.n);
    st32(m.base+sizep, (u32)s.size);
    return 0;
}

static i32 strsget(Wasi *w, Mem m, Strs s, u32 ptrs, u32 buf)
{
    u64 len = (u64)s.n * 4;
    if (!inrange(m, ptrs, len) || !inrange(m, buf, s.size)) {
        return E_FAULT;
    }
    i32 e = charge(w, len + s.size);
    if (e) {
        return e;
    }
    u64 off = buf;
    for (i32 i = 0; i < s.n; i++) {
        st32(m.base + ptrs + 4*(u64)i, (u32)off);
        copybytes(m.base+off, s.v[i].data, s.v[i].len);
        m.base[off+(u64)s.v[i].len] = 0;
        off += (u64)s.v[i].len + 1;
    }
    return 0;
}

static i32 argsget(Wasi *w, Mem m, Arena, u64 *a)
{
    return strsget(w, m, w->args, (u32)a[0], (u32)a[1]);
}

static i32 argssizesget(Wasi *w, Mem m, Arena, u64 *a)
{
    return sizesget(m, w->args, (u32)a[0], (u32)a[1]);
}

static i32 environget(Wasi *w, Mem m, Arena, u64 *a)
{
    return strsget(w, m, w->env, (u32)a[0], (u32)a[1]);
}

static i32 environsizesget(Wasi *w, Mem m, Arena, u64 *a)
{
    return sizesget(m, w->env, (u32)a[0], (u32)a[1]);
}

static i32 clockresget(Wasi *w, Mem m, Arena, u64 *a)
{
    u32 id  = (u32)a[0];
    u32 out = (u32)a[1];
    i64 r   = id<=CLK_THREAD ? os_clockres(w->os, (i32)id) : -1;
    if (r < 0) {
        return E_INVAL;
    } else if (!inrange(m, out, 8)) {
        return E_FAULT;
    }
    st64(m.base+out, (u64)r);
    return 0;
}

static i32 clocktimeget(Wasi *w, Mem m, Arena, u64 *a)
{
    u32 id  = (u32)a[0];
    u32 out = (u32)a[2];
    i64 r   = id<=CLK_THREAD ? os_clock(w->os, (i32)id) : -1;
    if (r < 0) {
        return E_INVAL;
    } else if (!inrange(m, out, 8)) {
        return E_FAULT;
    }
    st64(m.base+out, (u64)r);
    return 0;
}

static i32 fdadvise(Wasi *w, Mem, Arena, u64 *a)
{
    Fd *f = getfd(w, (u32)a[0]);
    if (!f) {
        return E_BADF;
    } else if (!(f->base & R_FD_ADVISE)) {
        return E_NOTCAPABLE;
    } else if ((u32)a[3] > 5) {
        return E_INVAL;
    }
    return 0;                       // advice is only advice
}

// Pay for a file to reach off, where a write begins (-1: the position) or
// its new end is: a unit per 32 bytes from its end to there. APFS and ext4
// leave a hole, but NTFS does so only in files marked sparse, and FAT
// never: the system writes them all, which takes a second for a GiB. The
// price is the same everywhere, or a program's fuel would depend on the
// disk.
//
// Asking for the size takes as long as a small write. So a descriptor
// keeps what it learned, and asks again only for an off past that. The
// program's own calls can make a file smaller, through any descriptor: all
// of them forget then. If another program does, what is left out up to the
// old end is free (doc/wasi.md). Unlimited fuel has paid for everything.
static i32 paygap(Wasi *w, Arena a, Fd *f, i64 off)
{
    if (f->type!=FT_REG || w->unlimited) {
        return 0;
    }
    if (f->epoch != w->epoch) {
        f->epoch = w->epoch;
        f->pos   = -1;
        f->end   = 0;
    }
    if (off<0 && f->pos<0) {
        Count c = os_seek(w->os, f->h, 0, WH_CUR);
        f->pos = c.err ? 0 : c.n;
    }
    off = off<0 ? f->pos : off;
    if ((u64)off <= f->end) {
        return 0;
    }
    Stat s = os_stat(w->os, a, f->h, {});
    if (s.err) {
        return s.err;
    }
    f->end = s.size;
    return (u64)off>s.size ? charge(w, (u64)off-s.size) : 0;
}

static i32 fdallocate(Wasi *w, Mem, Arena a, u64 *args)
{
    Fd *f   = getfd(w, (u32)args[0]);
    u64 off = args[1];
    u64 len = args[2];
    if (!f) {
        return E_BADF;
    } else if (!(f->base & R_FD_ALLOCATE)) {
        return E_NOTCAPABLE;
    } else if (!len) {
        return E_INVAL;
    } else if (off>(u64)-1>>1 || len>((u64)-1>>1)-off) {
        return E_FBIG;
    } else if (f->ro) {
        return E_ROFS;
    }
    Stat s = os_stat(w->os, a, f->h, {});
    if (s.err || s.size>=off+len) {
        return s.err;
    }
    i32 e = 0;
    if (f->type==FT_REG && !w->unlimited) {
        e = charge(w, off+len-s.size);      // as paygap
    }
    return e ? e : os_truncate(w->os, f->h, (i64)(off+len));
}

static i32 fdclose(Wasi *w, Mem, Arena, u64 *a)
{
    if (!getfd(w, (u32)a[0])) {
        return E_BADF;
    }
    closefd(w, (i32)(u32)a[0]);
    return 0;
}

static i32 syncfd(Wasi *w, u32 fd, b32 dataonly)
{
    Fd *f = getfd(w, fd);
    if (!f) {
        return E_BADF;
    } else if (!(f->base & (dataonly ? R_FD_DATASYNC : R_FD_SYNC))) {
        return E_NOTCAPABLE;
    }
    // On a read-only mount too: what is there to be synced came from
    // another program, or by another mount
    return os_sync(w->os, f->h, dataonly);
}

static i32 fddatasync(Wasi *w, Mem, Arena, u64 *a)
{
    return syncfd(w, (u32)a[0], 1);
}

static i32 fdsync(Wasi *w, Mem, Arena, u64 *a)
{
    return syncfd(w, (u32)a[0], 0);
}

static i32 fdfdstatget(Wasi *w, Mem m, Arena, u64 *a)
{
    Fd *f   = getfd(w, (u32)a[0]);
    u32 out = (u32)a[1];
    if (!f) {
        return E_BADF;
    } else if (!inrange(m, out, 24)) {
        return E_FAULT;
    }
    u8 *p = m.base + out;
    __builtin_memset(p, 0, 24);
    p[0] = f->type;
    st16(p+2, f->flags);
    st64(p+8, f->base);
    st64(p+16, f->inherit);
    return 0;
}

static i32 fdfdstatsetflags(Wasi *w, Mem, Arena, u64 *a)
{
    Fd *f     = getfd(w, (u32)a[0]);
    u32 flags = (u32)a[1];
    if (!f) {
        return E_BADF;
    } else if (!(f->base & R_FD_FDSTAT_SET_FLAGS)) {
        return E_NOTCAPABLE;
    } else if (flags & ~FDF_ALL) {
        return E_INVAL;
    }
    if (f->append) {
        flags |= FDF_APPEND;
    }
    i32 os = (flags&FDF_APPEND   ? OS_APPEND   : 0) |
             (flags&FDF_NONBLOCK ? OS_NONBLOCK : 0);
    i32 e  = f->virt ? 0 : os_setflags(w->os, f->h, os);
    if (!e) {
        f->flags = (u16)flags;      // the syncs are done here, per write
    }
    return e;
}

static i32 fdfdstatsetrights(Wasi *w, Mem, Arena, u64 *a)
{
    Fd *f       = getfd(w, (u32)a[0]);
    u64 base    = a[1];
    u64 inherit = a[2];
    if (!f) {
        return E_BADF;
    } else if (base&~f->base || inherit&~f->inherit) {
        return E_NOTCAPABLE;        // rights only narrow
    }
    f->base    = base;
    f->inherit = inherit;
    return 0;
}

static void putstat(u8 *p, Stat s)
{
    __builtin_memset(p, 0, 64);
    st64(p+ 0, s.dev);
    st64(p+ 8, s.ino);
    p[16] = s.type;
    st64(p+24, s.nlink);
    st64(p+32, s.size);
    st64(p+40, s.atim);
    st64(p+48, s.mtim);
    st64(p+56, s.ctim);
}

static i32 fdfilestatget(Wasi *w, Mem m, Arena a, u64 *args)
{
    Fd *f   = getfd(w, (u32)args[0]);
    u32 out = (u32)args[1];
    if (!f) {
        return E_BADF;
    } else if (!(f->base & R_FD_FILESTAT_GET)) {
        return E_NOTCAPABLE;
    } else if (!inrange(m, out, 64)) {
        return E_FAULT;
    }
    Stat s = {};
    if (f->virt) {
        s.nlink = 1;                // and the rest unknown
    } else {
        s = os_stat(w->os, a, f->h, {});
    }
    if (s.err) {
        return s.err;
    }
    s.type = f->type;               // as fdstat says, for a console too
    putstat(m.base+out, s);
    return 0;
}

static i32 fdfilestatsetsize(Wasi *w, Mem, Arena a, u64 *args)
{
    Fd *f    = getfd(w, (u32)args[0]);
    u64 size = args[1];
    if (!f) {
        return E_BADF;
    } else if (!(f->base & R_FD_FILESTAT_SET_SIZE)) {
        return E_NOTCAPABLE;
    } else if (size > (u64)-1>>1) {
        return E_FBIG;
    } else if (f->ro) {
        return E_ROFS;
    }
    i32 e = paygap(w, a, f, (i64)size);
    if (e) {
        return e;
    }
    w->epoch++;                     // it may get smaller
    return os_truncate(w->os, f->h, (i64)size);
}

static i32 fdfilestatsettimes(Wasi *w, Mem, Arena a, u64 *args)
{
    Fd *f   = getfd(w, (u32)args[0]);
    u32 fst = (u32)args[3];
    if (!f) {
        return E_BADF;
    } else if (!(f->base & R_FD_FILESTAT_SET_TIMES)) {
        return E_NOTCAPABLE;
    } else if (checktimes(fst)) {
        return E_INVAL;
    } else if (f->ro) {
        return E_ROFS;
    }
    return os_utimes(w->os, a, f->h, {}, args[1], args[2], fst);
}

// A guest iovec array as host buffers, up to IOVMAX of them and IOCAP
// bytes in all: a short read or write is always allowed. Each entry costs
// a unit of fuel, whatever comes, and before it's read, as there may be
// 2^29 that are empty. They are paid for IOVMAX at a time, and then for
// as many as so far: a call that runs out of fuel begins anew, so with
// even steps a long array would take forever in slices.
enum {
    IOVMAX = 1024,
    IOCAP  = 1<<30,
};

struct Iovs {
    Iov *v;
    i32  n;
    u64  total;
    i32  err;
};

static Iovs getiovs(Wasi *w, Mem m, Arena *a, u32 ptr, u32 n)
{
    Iovs r = {};
    if (!inrange(m, ptr, (u64)n*8)) {
        r.err = E_FAULT;
        return r;
    }
    i32 cap  = n<IOVMAX ? (i32)n : IOVMAX;
    u32 paid = 0;
    r.v = alloc<Iov>(a, cap);
    for (u32 i = 0; i<n && r.n<cap && r.total<IOCAP; i++) {
        if (i == paid) {
            u32 step = paid<IOVMAX ? (u32)IOVMAX : paid;
            step  = step<n-paid ? step : n-paid;
            r.err = charge(w, (u64)step<<5);
            if (r.err) {
                return r;
            }
            paid += step;
        }
        u8 *p   = m.base + ptr + 8*(u64)i;
        u32 buf = ld32(p);
        u64 len = ld32(p+4);
        if (!inrange(m, buf, len)) {
            r.err = E_FAULT;
            return r;
        }
        len = len<IOCAP-r.total ? len : IOCAP-r.total;
        if (len) {
            r.v[r.n].buf = m.base + buf;
            r.v[r.n].len = (iz)len;
            r.n++;
            r.total += len;
        }
    }
    return r;
}

// Read (or write, if put) at off: -1 for the position, else positional.
static i32 fdio(Wasi *w, Mem m, Arena a, u64 *args, b32 put, b32 at)
{
    Fd  *f    = getfd(w, (u32)args[0]);
    u32  out  = (u32)args[at ? 4 : 3];
    u64  off  = at ? args[3] : (u64)-1;
    u64  need = (put ? R_FD_WRITE : R_FD_READ) | (at ? R_FD_SEEK : 0ull);
    if (!f) {
        return E_BADF;
    } else if ((f->base & need) != need) {
        return f->tty && at ? E_SPIPE : E_NOTCAPABLE;
    } else if (at && put && f->append) {
        return E_SPIPE;             // on macOS it would write at off
    } else if (at && off>(u64)-1>>1) {
        return E_INVAL;
    }
    Iovs v = getiovs(w, m, &a, (u32)args[1], (u32)args[2]);
    if (v.err) {
        return v.err;
    } else if (!inrange(m, out, 4)) {
        return E_FAULT;
    } else if (put && f->ro) {
        return E_ROFS;
    }
    i32 e = charge(w, v.total);
    if (e) {
        return e;
    }
    Count c = {};
    if (!v.n) {
        // nothing to move
    } else if (f->virt) {
        c = w->stdio.io(w->stdio.ctx, f->virt-1, v.v, v.n,
                        f->flags&FDF_NONBLOCK ? 0 : -1);
    } else if (put) {
        // APPEND ignores an offset: such a write leaves no gap to pay for
        b32 append = f->flags & FDF_APPEND;
        i64 where  = !at ? (append ? -2 : -1)
                   : append && f->type==FT_REG ? -3 : (i64)off;
        e = where<-1 ? 0 : paygap(w, a, f, where);
        if (e) {
            return e;
        }
        c = os_write(w->os, a, f->h, v.v, v.n, where);
        if (c.n) {
            // Appended, it's anywhere
            u64 beg = append ? 0 : at ? off : (u64)f->pos;
            u64 end = beg + (u64)c.n;
            f->end = end>f->end ? end : f->end;
            f->pos = at ? f->pos : 0;
        }
        if (!c.err && f->flags&(FDF_SYNC|FDF_DSYNC)) {
            i32 s = os_sync(w->os, f->h, !(f->flags & FDF_SYNC));
            c.err = s==E_INVAL ? 0 : s;     // nothing there to sync
        }
    } else {
        c = os_read(w->os, a, f->h, v.v, v.n, at ? (i64)off : -1);
    }
    if (c.err) {
        return c.err;
    }
    st32(m.base+out, (u32)c.n);
    return 0;
}

static i32 fdread(Wasi *w, Mem m, Arena a, u64 *args)
{
    return fdio(w, m, a, args, 0, 0);
}

static i32 fdpread(Wasi *w, Mem m, Arena a, u64 *args)
{
    return fdio(w, m, a, args, 0, 1);
}

static i32 fdwrite(Wasi *w, Mem m, Arena a, u64 *args)
{
    return fdio(w, m, a, args, 1, 0);
}

static i32 fdpwrite(Wasi *w, Mem m, Arena a, u64 *args)
{
    return fdio(w, m, a, args, 1, 1);
}

static i32 fdprestatget(Wasi *w, Mem m, Arena, u64 *a)
{
    Fd *f   = getfd(w, (u32)a[0]);
    u32 out = (u32)a[1];
    if (!f || !f->preopen.data) {
        return E_BADF;              // wasi-libc's scan stops here
    } else if (!inrange(m, out, 8)) {
        return E_FAULT;
    }
    __builtin_memset(m.base+out, 0, 8);
    st32(m.base+out+4, (u32)f->preopen.len);
    return 0;
}

static i32 fdprestatdirname(Wasi *w, Mem m, Arena, u64 *a)
{
    Fd *f   = getfd(w, (u32)a[0]);
    u32 buf = (u32)a[1];
    u32 len = (u32)a[2];
    if (!f || !f->preopen.data) {
        return E_BADF;
    } else if ((i64)len < f->preopen.len) {
        return E_NAMETOOLONG;
    } else if (!inrange(m, buf, (u64)f->preopen.len)) {
        return E_FAULT;
    }
    i32 e = charge(w, (u64)f->preopen.len);
    if (e) {
        return e;
    }
    copybytes(m.base+buf, f->preopen.data, f->preopen.len);
    return 0;
}

static DirState *newdirstate(Wasi *w)
{
    DirState *s = w->freedirs;
    if (s) {
        w->freedirs = s->next;
        *s = DirState{};
    } else if (fits<DirState>(&w->perm, 1)) {
        s = alloc<DirState>(&w->perm);
    }
    return s;
}

// The entry with this cookie: "." and ".." first, then the platform's
// entries in its order. A null name at the end. Reading on from the last
// cookie, or re-reading it, needs no rewind. Any other place is found by
// counting, from the start if it's behind: a unit of fuel per entry.
static Entry direntry(Wasi *w, Fd *f, Arena a, u64 cookie)
{
    Entry     r = {};
    DirState *s = f->dir;
    if (!cookie && s) {
        // A listing from the start sees the directory as it is now
        if (s->d) {
            os_closedir(w->os, s->d);
        }
        s->d      = 0;
        s->cookie = 0;
    }
    if (cookie < 2) {
        r.name = cookie ? Str("..") : Str(".");
        r.type = FT_DIR;
        r.ino  = cookie ? 0 : os_stat(w->os, a, f->h, {}).ino;
        return r;
    }

    if (!s) {
        s = f->dir = newdirstate(w);
        if (!s) {
            r.err = E_NOMEM;
            return r;
        }
    }
    if (s->cookie == cookie) {
        r.name = {s->name, s->len};
        r.ino  = s->ino;
        r.type = s->type;
        return r;
    }

    if (!s->d || s->pos>cookie) {
        if (s->d) {
            os_closedir(w->os, s->d);
        }
        s->d      = 0;
        s->cookie = 0;
        r.err     = chargekept(w, WALKFUEL<<5);
        if (r.err) {
            return r;
        }
        Dir d = os_opendir(w->os, f->h);
        if (d.err) {
            r.err = d.err;
            return r;
        }
        s->d   = d.d;
        s->pos = 2;
    }
    for (;;) {
        if (s->pos < cookie) {
            r.err = chargekept(w, 32);
            if (r.err) {
                return r;           // the stream stays where it is
            }
        }
        Entry e = os_readdir(w->os, s->d);
        if (e.err) {
            os_closedir(w->os, s->d);
            s->d   = 0;
            r.err  = e.err;
            return r;
        } else if (!e.name.data) {
            return r;
        }
        u64 c = s->pos++;
        if (c == cookie) {
            s->cookie = e.name.len<=NAMEMAX ? c : 0;
            s->ino    = e.ino;
            s->type   = e.type;
            s->len    = (i32)e.name.len;
            if (s->cookie) {
                copybytes(s->name, e.name.data, e.name.len);
            }
            return e;
        }
    }
}

static i32 fdreaddir(Wasi *w, Mem m, Arena a, u64 *args)
{
    Fd *f      = getfd(w, (u32)args[0]);
    u32 buf    = (u32)args[1];
    u32 len    = (u32)args[2];
    u64 cookie = args[3];
    u32 out    = (u32)args[4];
    if (!f) {
        return E_BADF;
    } else if (!(f->base & R_FD_READDIR)) {
        return E_NOTCAPABLE;
    } else if (!inrange(m, buf, len) || !inrange(m, out, 4)) {
        return E_FAULT;
    }
    i32 e = charge(w, len);
    if (e) {
        return e;
    }
    u32 used = 0;
    for (; used<len && cookie<(u64)1<<62; cookie++) {
        Entry d = direntry(w, f, a, cookie);
        if (d.err) {
            return d.err;           // a short buffer would mean the end
        } else if (!d.name.data) {
            break;
        }
        u8 hdr[24] = {};
        st64(hdr+ 0, cookie+1);
        st64(hdr+ 8, d.ino);
        st32(hdr+16, (u32)d.name.len);
        hdr[20] = d.type;
        u32 n = len-used<24 ? len-used : 24;
        copybytes(m.base+buf+used, hdr, n);
        used += n;
        n = (i64)(len-used)<d.name.len ? len-used : (u32)d.name.len;
        copybytes(m.base+buf+used, d.name.data, n);
        used += n;
    }
    st32(m.base+out, used);
    return 0;
}

static i32 fdrenumber(Wasi *w, Mem, Arena, u64 *a)
{
    u32 from = (u32)a[0];
    u32 to   = (u32)a[1];
    if (!getfd(w, from) || !getfd(w, to)) {
        return E_BADF;
    } else if (from != to) {
        closefd(w, (i32)to);
        w->fds[to]   = w->fds[from];
        w->fds[from] = Fd{};
        w->lowfree   = (i32)from<w->lowfree ? (i32)from : w->lowfree;
    }
    return 0;
}

static i32 seek(Wasi *w, Mem m, u32 fd, i64 off, u32 whence, u32 out)
{
    Fd *f    = getfd(w, fd);
    b32 tell = !off && whence==WH_CUR;
    if (!f) {
        return E_BADF;
    } else if (!(f->base & (tell ? R_FD_TELL|R_FD_SEEK : R_FD_SEEK))) {
        return f->tty ? E_SPIPE : E_NOTCAPABLE;
    } else if (whence > WH_END) {
        return E_INVAL;
    } else if (!inrange(m, out, 8)) {
        return E_FAULT;
    }
    Count c = os_seek(w->os, f->h, off, (i32)whence);
    if (c.err) {
        return c.err;
    } else if (!tell) {
        f->pos    = c.n;
        w->epoch += f->keep;        // streams can share one position
    }
    st64(m.base+out, (u64)c.n);
    return 0;
}

static i32 fdseek(Wasi *w, Mem m, Arena, u64 *a)
{
    return seek(w, m, (u32)a[0], (i64)a[1], (u32)a[2], (u32)a[3]);
}

static i32 fdtell(Wasi *w, Mem m, Arena, u64 *a)
{
    Fd *f = getfd(w, (u32)a[0]);
    if (f && !(f->base & R_FD_TELL)) {
        return f->tty ? E_SPIPE : E_NOTCAPABLE;
    }
    return seek(w, m, (u32)a[0], 0, WH_CUR, (u32)a[1]);
}

static i32 pathcreatedirectory(Wasi *w, Mem m, Arena a, u64 *args)
{
    Fd *d;
    u32 path = (u32)args[1];
    u32 len  = (u32)args[2];
    i32 e    = pathfd(w, (u32)args[0], R_PATH_CREATE_DIRECTORY, &d);
    if (e) {
        return e;
    } else if (!inrange(m, path, len)) {
        return E_FAULT;
    } else if (d->ro) {
        return E_ROFS;
    }
    Walk k = walk(w, &a, d->h, gstr(m, path, len));
    e = k.err ? k.err :
        !k.name.len ? E_EXIST :
        os_mkdir(w->os, a, walkdir(&k), k.name);
    walkclose(w, &k);
    return e;
}

static i32 pathfilestatget(Wasi *w, Mem m, Arena a, u64 *args)
{
    Fd *d;
    u32 flags = (u32)args[1];
    u32 path  = (u32)args[2];
    u32 len   = (u32)args[3];
    u32 out   = (u32)args[4];
    i32 e     = pathfd(w, (u32)args[0], R_PATH_FILESTAT_GET, &d);
    if (e) {
        return e;
    } else if (!inrange(m, path, len) || !inrange(m, out, 64)) {
        return E_FAULT;
    } else if (flags & ~LOOKUP_FOLLOW) {
        return E_INVAL;
    }
    Walk k = walk(w, &a, d->h, gstr(m, path, len));
    Stat s = walkstat(w, &a, &k, flags&LOOKUP_FOLLOW);
    walkclose(w, &k);
    if (!s.err && k.slash && s.type!=FT_DIR) {
        s.err = E_NOTDIR;
    }
    if (s.err) {
        return s.err;
    }
    putstat(m.base+out, s);
    return 0;
}

static i32 pathfilestatsettimes(Wasi *w, Mem m, Arena a, u64 *args)
{
    Fd *d;
    u32 flags = (u32)args[1];
    u32 path  = (u32)args[2];
    u32 len   = (u32)args[3];
    u32 fst   = (u32)args[6];
    i32 e     = pathfd(w, (u32)args[0], R_PATH_FILESTAT_SET_TIMES, &d);
    if (e) {
        return e;
    } else if (!inrange(m, path, len)) {
        return E_FAULT;
    } else if (flags&~LOOKUP_FOLLOW || checktimes(fst)) {
        return E_INVAL;
    } else if (d->ro) {
        return E_ROFS;
    }
    Walk k = walk(w, &a, d->h, gstr(m, path, len));
    Stat s = walkstat(w, &a, &k, flags&LOOKUP_FOLLOW);
    e = s.err ? s.err :
        k.slash && s.type!=FT_DIR ? E_NOTDIR :
        os_utimes(w->os, a, walkdir(&k), k.name, args[4], args[5], fst);
    walkclose(w, &k);
    return e;
}

static i32 pathlink(Wasi *w, Mem m, Arena a, u64 *args)
{
    Fd *d;
    Fd *t;
    u32 flags   = (u32)args[1];
    u32 path    = (u32)args[2];
    u32 len     = (u32)args[3];
    u32 topath  = (u32)args[5];
    u32 tolen   = (u32)args[6];
    i32 e       = pathfd(w, (u32)args[0], R_PATH_LINK_SOURCE, &d);
    e = e ? e : pathfd(w, (u32)args[4], R_PATH_LINK_TARGET, &t);
    if (e) {
        return e;
    } else if (!inrange(m, path, len) || !inrange(m, topath, tolen)) {
        return E_FAULT;
    } else if (flags & ~LOOKUP_FOLLOW) {
        return E_INVAL;
    } else if (d->ro || t->ro) {
        return E_ROFS;
    }

    Walk k = walk(w, &a, d->h, gstr(m, path, len));
    Walk n = walk(w, &a, t->h, gstr(m, topath, tolen));
    if (!k.err && flags&LOOKUP_FOLLOW) {
        e = walkstat(w, &a, &k, 1).err;
    }
    e = e ? e : k.err ? k.err : n.err;
    if (!e && (!k.name.len || k.slash)) {
        Stat s = os_stat(w->os, a, walkdir(&k), k.name);
        e = s.err ? s.err : s.type==FT_DIR ? E_PERM : E_NOTDIR;
    }
    if (!e && (!n.name.len || n.slash)) {
        // nothing of that name may exist, and a directory can't be made
        e = os_stat(w->os, a, walkdir(&n), n.name).err ? E_NOENT : E_EXIST;
    }
    if (!e) {
        e = os_link(w->os, a, walkdir(&k), k.name, walkdir(&n), n.name);
    }
    walkclose(w, &n);
    walkclose(w, &k);
    return e;
}

static i32 pathopen(Wasi *w, Mem m, Arena a, u64 *args)
{
    Fd *d;
    u32 dirflags = (u32)args[1];
    u32 path     = (u32)args[2];
    u32 len      = (u32)args[3];
    u32 oflags   = (u32)args[4];
    u64 base     = args[5];
    u64 inherit  = args[6];
    u32 fdflags  = (u32)args[7];
    u32 out      = (u32)args[8];
    u64 need     = R_PATH_OPEN |
                   (oflags&OF_CREAT ? R_PATH_CREATE_FILE       : 0ull) |
                   (oflags&OF_TRUNC ? R_PATH_FILESTAT_SET_SIZE : 0ull);
    i32 e = pathfd(w, (u32)args[0], need, &d);
    if (e) {
        return e;
    } else if (!inrange(m, path, len) || !inrange(m, out, 4)) {
        return E_FAULT;
    } else if (dirflags&~LOOKUP_FOLLOW || oflags&~OF_ALL ||
               fdflags&~FDF_ALL) {
        return E_INVAL;
    } else if (oflags&OF_CREAT && oflags&OF_DIRECTORY) {
        return E_INVAL;             // Linux before 6.4 would make a file
    }
    i32 fd = newfd(w);              // now, before a file is made or
    if (fd < 0) {                   //   truncated for no descriptor
        return E_MFILE;
    }
    d = getfd(w, (u32)args[0]);

    // Rights come from the directory's inheriting rights, and access
    // follows them. Only FD_WRITE and O_TRUNC ask to write: Go wants the
    // right to set the size even to read. A read-only mount opens nothing
    // for writing. Who may create files beneath a directory may truncate
    // them too: Go leaves that right out when it opens one
    u64 eff   = base & d->inherit;
    if (eff & R_PATH_CREATE_FILE) {
        eff |= d->inherit & R_PATH_FILESTAT_SET_SIZE;
    }
    u64 inh   = inherit & d->inherit;
    b32 ro    = d->ro;
    b32 trunc = oflags & OF_TRUNC;
    b32 write = (eff & R_FD_WRITE) || trunc;
    b32 creat = oflags & OF_CREAT;
    b32 excl  = creat && oflags&OF_EXCL;
    i32 flags = (eff&R_FD_READ        ? OS_READ     : 0) |
                (write                ? OS_WRITE    : 0) |
                (creat                ? OS_CREAT    : 0) |
                (excl                 ? OS_EXCL     : 0) |
                (trunc                ? OS_TRUNC    : 0) |
                (oflags&OF_DIRECTORY  ? OS_DIR      : 0) |
                (fdflags&FDF_APPEND   ? OS_APPEND   : 0) |
                (fdflags&FDF_NONBLOCK ? OS_NONBLOCK : 0);
    if (!write) {
        eff &= ~(R_FD_ALLOCATE | R_FD_FILESTAT_SET_SIZE);
    }

    Walk k = walk(w, &a, d->h, gstr(m, path, len));
    if (!k.err && ro && (write || creat)) {
        // Refuse a change before opening anything, as the system would
        Stat s = walkstat(w, &a, &k, dirflags&LOOKUP_FOLLOW);
        e = k.slash && creat        ? E_INVAL :
            s.err==E_NOENT && creat ? E_ROFS :
            s.err                   ? s.err  :
            s.type==FT_DIR && write ? E_ISDIR :
            excl                    ? E_EXIST :
            write                   ? E_ROFS  : 0;
        if (e) {
            walkclose(w, &k);
            return e;
        }
        flags &= ~(OS_WRITE|OS_CREAT|OS_EXCL|OS_TRUNC);
    }
    w->epoch += !!trunc;
    Handle h = {};
    while (!k.err) {
        i32 f = flags | (k.slash ? OS_DIR : 0);
        if (k.slash && creat) {
            h.err = E_INVAL;        // a slash asks for a directory too
            break;
        } else if (!k.name.len) {
            if (excl) {
                h.err = E_EXIST;
                break;
            } else if (f & OS_TRUNC) {
                h.err = E_ISDIR;
                break;
            }
            f &= ~(OS_CREAT|OS_EXCL);
        }
        h = os_open(w->os, a, walkdir(&k), k.name, f);
        if (h.err==E_LOOP && (dirflags&LOOKUP_FOLLOW || k.slash)) {
            walkfollow(w, &a, &k);
            continue;
        }
        break;
    }
    e = k.err ? k.err : h.err;
    walkclose(w, &k);
    if (e) {
        return e;
    }

    if (h.type==FT_DIR && write) {
        os_close(w->os, h.h);
        return E_ISDIR;
    }
    Fd *f = w->fds + fd;
    f->h       = h.h;
    f->type    = h.type;
    f->tty     = h.tty;
    f->base    = eff & typerights(h.type, h.tty);
    f->inherit = inh;
    f->flags   = (u16)fdflags;
    f->ro      = (u8)ro;
    f->epoch   = w->epoch;
    f->open    = 1;
    st32(m.base+out, (u32)fd);
    return 0;
}

static i32 pathreadlink(Wasi *w, Mem m, Arena a, u64 *args)
{
    Fd *d;
    u32 path   = (u32)args[1];
    u32 len    = (u32)args[2];
    u32 buf    = (u32)args[3];
    u32 buflen = (u32)args[4];
    u32 out    = (u32)args[5];
    i32 e      = pathfd(w, (u32)args[0], R_PATH_READLINK, &d);
    if (e) {
        return e;
    } else if (!inrange(m, path, len) || !inrange(m, buf, buflen) ||
               !inrange(m, out, 4)) {
        return E_FAULT;
    }
    Walk k = walk(w, &a, d->h, gstr(m, path, len));
    Link r = {};
    r.err  = k.err ? k.err : !k.name.len ? E_INVAL : k.slash ? E_NOTDIR : 0;
    if (!r.err) {
        r = os_readlink(w->os, &a, walkdir(&k), k.name);
    }
    walkclose(w, &k);
    if (r.err) {
        return r.err;
    }
    u32 n = r.target.len<(i64)buflen ? (u32)r.target.len : buflen;
    e = charge(w, n);
    if (e) {
        return e;
    }
    copybytes(m.base+buf, r.target.data, n);
    st32(m.base+out, n);
    return 0;
}

// The last name must be a directory when a slash follows it.
static i32 checkslash(Wasi *w, Arena a, Walk *k)
{
    if (k->slash) {
        Stat s = os_stat(w->os, a, walkdir(k), k->name);
        return s.err ? s.err : s.type!=FT_DIR ? E_NOTDIR : 0;
    }
    return 0;
}

static i32 pathremovedirectory(Wasi *w, Mem m, Arena a, u64 *args)
{
    Fd *d;
    u32 path = (u32)args[1];
    u32 len  = (u32)args[2];
    i32 e    = pathfd(w, (u32)args[0], R_PATH_REMOVE_DIRECTORY, &d);
    if (e) {
        return e;
    } else if (!inrange(m, path, len)) {
        return E_FAULT;
    } else if (d->ro) {
        return E_ROFS;
    }
    Walk k = walk(w, &a, d->h, gstr(m, path, len));
    e = k.err ? k.err : !k.name.len ? E_INVAL : checkslash(w, a, &k);
    if (!e) {
        e = os_rmdir(w->os, a, walkdir(&k), k.name);
    }
    walkclose(w, &k);
    return e;
}

static i32 pathrename(Wasi *w, Mem m, Arena a, u64 *args)
{
    Fd *d;
    Fd *t;
    u32 path   = (u32)args[1];
    u32 len    = (u32)args[2];
    u32 topath = (u32)args[4];
    u32 tolen  = (u32)args[5];
    i32 e      = pathfd(w, (u32)args[0], R_PATH_RENAME_SOURCE, &d);
    e = e ? e : pathfd(w, (u32)args[3], R_PATH_RENAME_TARGET, &t);
    if (e) {
        return e;
    } else if (!inrange(m, path, len) || !inrange(m, topath, tolen)) {
        return E_FAULT;
    } else if (d->ro || t->ro) {
        return E_ROFS;
    }
    Walk k = walk(w, &a, d->h, gstr(m, path, len));
    Walk n = walk(w, &a, t->h, gstr(m, topath, tolen));
    e = k.err ? k.err : n.err;
    if (!e && (!k.name.len || !n.name.len)) {
        e = E_INVAL;                // "." or ".." either side
    }
    if (!e && (k.slash || n.slash)) {
        // Slashes mean directories: the source must be one, and so must
        // the destination, if it exists
        Stat s = os_stat(w->os, a, walkdir(&k), k.name);
        Stat u = os_stat(w->os, a, walkdir(&n), n.name);
        e = s.err ? s.err :
            s.type!=FT_DIR ? E_NOTDIR :
            !u.err && u.type!=FT_DIR ? E_NOTDIR : 0;
    }
    if (!e) {
        e = os_rename(w->os, a, walkdir(&k), k.name, walkdir(&n), n.name);
    }
    walkclose(w, &n);
    walkclose(w, &k);
    return e;
}

// Whether a symlink's target, from the link's directory, is a directory
// within the mount: Windows symlinks are of one kind or the other.
static b32 targetisdir(Wasi *w, Arena a, iz base, Str path, Str target)
{
    iz cut = path.len;
    for (; cut>0 && path[cut-1]=='/'; cut--) {}
    for (; cut>0 && path[cut-1]!='/'; cut--) {}
    Str full = {alloc<u8>(&a, cut+target.len), cut+target.len};
    copybytes(full.data, path.data, cut);
    copybytes(full.data+cut, target.data, target.len);
    Walk k = walk(w, &a, base, full);
    Stat s = walkstat(w, &a, &k, 1);
    walkclose(w, &k);
    return !s.err && s.type==FT_DIR;
}

static i32 pathsymlink(Wasi *w, Mem m, Arena a, u64 *args)
{
    Fd *d;
    u32 target    = (u32)args[0];
    u32 targetlen = (u32)args[1];
    u32 path      = (u32)args[3];
    u32 len       = (u32)args[4];
    i32 e         = pathfd(w, (u32)args[2], R_PATH_SYMLINK, &d);
    if (e) {
        return e;
    } else if (!inrange(m, target, targetlen) || !inrange(m, path, len)) {
        return E_FAULT;
    } else if (d->ro) {
        return E_ROFS;
    }
    Str t = gstr(m, target, targetlen);
    if (!t.len) {
        return E_NOENT;
    } else if (t.len > PATHMAX) {
        return E_NAMETOOLONG;
    } else if (charge(w, (u64)t.len)) {
        return STOP_FUEL;
    } else if (findbyte(t, 0) >= 0) {
        return E_INVAL;
    } else if (!utf8ok(t)) {
        return E_ILSEQ;
    } else if (t[0] == '/') {
        return E_PERM;              // never out of the mount
    }
    if (len > PATHMAX) {
        return E_NAMETOOLONG;
    }
    Str  p     = gstr(m, path, len);
    b32  isdir = targetisdir(w, a, d->h, p, t);
    Walk k     = walk(w, &a, d->h, p);
    e = k.err;
    if (!e && (!k.name.len || k.slash)) {
        e = os_stat(w->os, a, walkdir(&k), k.name).err ? E_NOENT : E_EXIST;
    }
    if (!e) {
        e = os_symlink(w->os, a, t, walkdir(&k), k.name, isdir);
    }
    walkclose(w, &k);
    return e;
}

static i32 pathunlinkfile(Wasi *w, Mem m, Arena a, u64 *args)
{
    Fd *d;
    u32 path = (u32)args[1];
    u32 len  = (u32)args[2];
    i32 e    = pathfd(w, (u32)args[0], R_PATH_UNLINK_FILE, &d);
    if (e) {
        return e;
    } else if (!inrange(m, path, len)) {
        return E_FAULT;
    } else if (d->ro) {
        return E_ROFS;
    }
    Walk k = walk(w, &a, d->h, gstr(m, path, len));
    e = k.err ? k.err : !k.name.len ? E_ISDIR : 0;
    if (!e && k.slash) {
        Stat s = os_stat(w->os, a, walkdir(&k), k.name);
        e = s.err ? s.err : s.type==FT_DIR ? E_ISDIR : E_NOTDIR;
    }
    if (!e) {
        e = os_unlink(w->os, a, walkdir(&k), k.name);
    }
    walkclose(w, &k);
    return e;
}

// a+b, at most the largest i64, for any a.
static i64 addsat(i64 a, u64 b)
{
    u64 max = (u64)-1 >> 1;
    return b>max-(u64)a ? (i64)max : (i64)((u64)a + b);
}

enum {
    POLLFUEL = 2,                   // fuel per subscription: a file's takes
                                    //   two system calls
    POLLSTEP = 10000000,            // ns to wait for handles before asking
};                                  //   a Stdio again

struct Sub {
    u64 userdata;
    i64 deadline;                   // monotonic ns
    u64 nbytes;
    i32 poll;                       // index in the Poll array, or -1
    b32 input;                      // to read a Stdio's stdin
    b32 now;                        // ready without asking the system
    u16 err;
    u8  type;
};

static i32 polloneoff(Wasi *w, Mem m, Arena a, u64 *args)
{
    u32 in  = (u32)args[0];
    u32 out = (u32)args[1];
    u32 n   = (u32)args[2];
    u32 np  = (u32)args[3];
    if (!n) {
        return E_INVAL;
    } else if (!inrange(m, in, (u64)n*48) || !inrange(m, out, (u64)n*32) ||
               !inrange(m, np, 4)) {
        return E_FAULT;
    }
    i32 e = charge(w, (u64)n*POLLFUEL<<5);
    if (e) {
        return e;
    } else if (!fits<Sub>(&a, n)) {
        return E_NOMEM;
    }
    Sub *subs = alloc<Sub>(&a, n);
    if (!fits<Poll>(&a, n)) {
        return E_NOMEM;
    }
    Poll *polls = alloc<Poll>(&a, n);
    i32   npoll = 0;
    i64   now   = os_clock(w->os, CLK_MONOTONIC);
    i64   until = -1;               // the first deadline
    b32   ready = 0;                // an event is ready already
    b32   input = 0;                // some wait for a Stdio's stdin

    // When the call was first made: kept in the high halves of two i32
    // arguments, which the rerun of a stopped call finds as it left them
    // (swashm_Call.slots)
    i64 beg = (i64)(args[0]>>32 | args[1]>>32<<32);
    beg     = beg ? beg : now;
    args[0] = in  | (u64)beg<<32;
    args[1] = out | (u64)beg>>32<<32;

    for (u32 i = 0; i < n; i++) {
        u8  *p = m.base + in + 48*(u64)i;
        Sub *s = subs + i;
        s->userdata = ld64(p);
        s->type     = p[8];
        s->poll     = -1;
        s->deadline = -1;
        if (s->type == EVT_CLOCK) {
            u32 id    = ld32(p+16);
            u64 t     = ld64(p+24);
            u32 flags = ld16(p+40);
            i64 dl    = 0;
            if (flags&~SUBCLOCK_ABSTIME ||
                (id!=CLK_REALTIME && id!=CLK_MONOTONIC)) {
                s->err = E_INVAL;
            } else if (!(flags & SUBCLOCK_ABSTIME)) {
                dl = addsat(beg, t);
            } else if (id == CLK_MONOTONIC) {
                dl = t>(u64)-1>>1 ? (i64)((u64)-1>>1) : (i64)t;
            } else {
                i64 real = os_clock(w->os, CLK_REALTIME);
                dl = real<0 || t<=(u64)real ? now : addsat(now, t-(u64)real);
            }
            s->deadline = s->err ? -1 : dl;
            if (!s->err && (until<0 || dl<until)) {
                until = dl;
            }

        } else if (s->type==EVT_FD_READ || s->type==EVT_FD_WRITE) {
            Fd *f = getfd(w, ld32(p+16));
            if (!f) {
                s->err = E_BADF;
            } else if (!(f->base & R_POLL_FD_READWRITE)) {
                s->err = E_NOTCAPABLE;
            } else if (f->virt) {
                s->input = f->virt==1 && s->type==EVT_FD_READ;
                s->now   = !s->input;
                input   |= s->input;
            } else {
                s->poll = npoll;
                Poll *q = polls + npoll++;
                q->h     = f->h;
                q->type  = f->type;
                q->write = s->type == EVT_FD_WRITE;
                if (f->type==FT_REG && !q->write) {
                    Stat  st  = os_stat(w->os, a, f->h, {});
                    Count pos = os_seek(w->os, f->h, 0, WH_CUR);
                    if (!st.err && !pos.err && st.size>(u64)pos.n) {
                        s->nbytes = st.size - (u64)pos.n;
                    }
                }
            }

        } else {
            s->err = E_INVAL;
        }
        ready |= s->err || s->now;
    }

    for (;;) {
        i64 timeout = 0;
        if (!ready && until<0) {
            timeout = -1;
        } else if (!ready && until>now) {
            // At most 146 years, so that io can add it to a clock
            u64 d   = (u64)until - (u64)now;    // no overflow, unlike i64
            timeout = d>(u64)-1>>2 ? (i64)((u64)-1>>2) : (i64)d;
        }
        if (w->stdio.io && (input || timeout)) {
            // io's wait doesn't end for the system's events, nor os_poll's
            // for input or a stop, so with handles they take turns
            e = w->stdio.io(w->stdio.ctx, input ? 0 : -1, 0, 0,
                            npoll ? 0 : timeout).err;
            if (e == E_INTR) {
                return e;
            } else if (input && e!=E_AGAIN) {   // ready, if only to fail
                for (u32 i = 0; i < n; i++) {
                    subs[i].now |= subs[i].input;
                }
                ready   = 1;
                timeout = 0;
            } else if (timeout<0 || timeout>POLLSTEP) {
                timeout = POLLSTEP;
            }
        }
        if (npoll || (timeout && !w->stdio.io)) {
            e = os_poll(w->os, a, polls, npoll, timeout);
            if (e) {
                return e;           // E_INTR stops the exec
            }
        }
        now = os_clock(w->os, CLK_MONOTONIC);
        for (i32 i = 0; i < npoll; i++) {
            ready |= polls[i].ready;
        }
        if (ready || (until>=0 && until<=now)) {
            break;
        }
    }

    u32 count = 0;
    for (u32 i = 0; i < n; i++) {
        Sub *s  = subs + i;
        Poll *q = s->poll>=0 ? polls+s->poll : 0;
        if (!s->err && !s->now && !(q && q->ready) &&
            !(s->deadline>=0 && s->deadline<=now)) {
            continue;
        }
        u8 *p = m.base + out + 32*(u64)count++;
        __builtin_memset(p, 0, 32);
        st64(p, s->userdata);
        st16(p+8, s->err);
        p[10] = s->type;
        if (q) {
            st64(p+16, s->nbytes);
            st16(p+24, q->hangup ? (u16)EVENT_FD_HANGUP : (u16)0);
        }
    }
    st32(m.base+np, count);
    return 0;
}

static i32 procexit(Wasi *w, Mem, Arena, u64 *a)
{
    w->exited   = 1;
    w->exitcode = (u32)a[0];
    return 0;
}

static i32 procraise(Wasi *, Mem, Arena, u64 *)
{
    return E_NOSYS;
}

static i32 schedyield(Wasi *w, Mem, Arena, u64 *)
{
    os_yield(w->os);
    return 0;
}

static i32 randomget(Wasi *w, Mem m, Arena, u64 *a)
{
    u32 buf = (u32)a[0];
    u32 len = (u32)a[1];
    if (!inrange(m, buf, len)) {
        return E_FAULT;
    }
    i32 e = charge(w, len);
    return e ? e : len ? os_random(w->os, m.base+buf, len) : 0;
}

// No sockets: preview 1 can't create any, and none are preopened
static i32 sockany(Wasi *w, Mem, Arena, u64 *a)
{
    return getfd(w, (u32)a[0]) ? E_NOTSOCK : E_BADF;
}


// The host module

struct Import {
    Str  name;
    Str  params;                    // i for i32, I for i64
    i32  results;                   // the errno, or none (proc_exit)
    Impl fn;
};

static Import wasifuncs[] = {
    {"args_get",                "ii",        1, argsget},
    {"args_sizes_get",          "ii",        1, argssizesget},
    {"environ_get",             "ii",        1, environget},
    {"environ_sizes_get",       "ii",        1, environsizesget},
    {"clock_res_get",           "ii",        1, clockresget},
    {"clock_time_get",          "iIi",       1, clocktimeget},
    {"fd_advise",               "iIIi",      1, fdadvise},
    {"fd_allocate",             "iII",       1, fdallocate},
    {"fd_close",                "i",         1, fdclose},
    {"fd_datasync",             "i",         1, fddatasync},
    {"fd_fdstat_get",           "ii",        1, fdfdstatget},
    {"fd_fdstat_set_flags",     "ii",        1, fdfdstatsetflags},
    {"fd_fdstat_set_rights",    "iII",       1, fdfdstatsetrights},
    {"fd_filestat_get",         "ii",        1, fdfilestatget},
    {"fd_filestat_set_size",    "iI",        1, fdfilestatsetsize},
    {"fd_filestat_set_times",   "iIIi",      1, fdfilestatsettimes},
    {"fd_pread",                "iiiIi",     1, fdpread},
    {"fd_prestat_get",          "ii",        1, fdprestatget},
    {"fd_prestat_dir_name",     "iii",       1, fdprestatdirname},
    {"fd_pwrite",               "iiiIi",     1, fdpwrite},
    {"fd_read",                 "iiii",      1, fdread},
    {"fd_readdir",              "iiiIi",     1, fdreaddir},
    {"fd_renumber",             "ii",        1, fdrenumber},
    {"fd_seek",                 "iIii",      1, fdseek},
    {"fd_sync",                 "i",         1, fdsync},
    {"fd_tell",                 "ii",        1, fdtell},
    {"fd_write",                "iiii",      1, fdwrite},
    {"path_create_directory",   "iii",       1, pathcreatedirectory},
    {"path_filestat_get",       "iiiii",     1, pathfilestatget},
    {"path_filestat_set_times", "iiiiIIi",   1, pathfilestatsettimes},
    {"path_link",               "iiiiiii",   1, pathlink},
    {"path_open",               "iiiiiIIii", 1, pathopen},
    {"path_readlink",           "iiiiii",    1, pathreadlink},
    {"path_remove_directory",   "iii",       1, pathremovedirectory},
    {"path_rename",             "iiiiii",    1, pathrename},
    {"path_symlink",            "iiiii",     1, pathsymlink},
    {"path_unlink_file",        "iii",       1, pathunlinkfile},
    {"poll_oneoff",             "iiii",      1, polloneoff},
    {"proc_exit",               "i",         0, procexit},
    {"proc_raise",              "i",         1, procraise},
    {"sched_yield",             "",          1, schedyield},
    {"random_get",              "ii",        1, randomget},
    {"sock_accept",             "iii",       1, sockany},
    {"sock_recv",               "iiiiii",    1, sockany},
    {"sock_send",               "iiiii",     1, sockany},
    {"sock_shutdown",           "ii",        1, sockany},
};

enum {
    CALLFUEL = 1,                   // each call's fuel, data aside
};

// The guest's memory: its export "memory", or while its start function
// runs, its memory 0. A 64-bit memory is none at all.
static Mem guestmem(Wasi *w, swashm_Call *c)
{
    Mem            m   = {};
    swashm_Memory *mem = w->memory;
    if (!mem && c->caller) {
        mem = swashm_memoryof(c->caller, 0);
        swashm_Extern e = {};
        e.kind      = SWASHM_EXTERN_MEMORY;
        e.as.memory = mem;
        mem = mem && !(swashm_externtype(e).flags&SWASHM_ADDR64) ? mem : 0;
    }
    if (mem) {
        swashm_Str b = swashm_membytes(mem);
        m.base = b.data;
        m.len  = (u64)b.len;
    }
    return m;
}

static int hostcall(swashm_Call *c)
{
    Bind *b = (Bind *)c->user;
    Wasi *w = b->w;
    w->refund    = 0;
    w->outoffuel = 0;
    if (w->slicecalls && !--w->slicecalls) {
        w->sliceend = 1;            // before any effect: it runs again
        return SWASHM_OUTOFFUEL;
    } else if (swashm_charge(c, CALLFUEL)) {
        w->outoffuel = 1;
        return SWASHM_OUTOFFUEL;
    }
    w->call  = c;
    w->spent = CALLFUEL;
    w->kept  = 0;
    i32 e = b->imp->fn(w, guestmem(w, c), w->scratch, c->slots);
    w->call = 0;
    if (w->exited) {
        return swashm_trap(c, swashm_str("proc_exit"));
    } else if (e==STOP_FUEL || w->outoffuel) {
        // Out of fuel even if an error stood in for STOP_FUEL: a failed
        // charge comes before any effect, so it all runs again
        w->refund    = w->spent - w->kept;  // a resume runs it again
        w->outoffuel = 1;
        return SWASHM_OUTOFFUEL;
    } else if (e == E_INTR) {
        return SWASHM_INTERRUPTED;  // Ctrl-C during a wait, or a Stdio's
    }
    if (b->imp->results) {
        c->slots[0] = (u32)e;
    }
    return SWASHM_OK;
}

// Define the imports in a linker. Returns a status.
static i32 definewasi(swashm_Linker *l, swashm_Store *s, Wasi *w)
{
    w->binds = alloc<Bind>(&w->perm, countof(wasifuncs));
    for (iz i = 0; i < countof(wasifuncs); i++) {
        Import     *imp = wasifuncs + i;
        swashm_Type params[16];
        swashm_Type result = SWASHM_I32;
        for (iz j = 0; j < imp->params.len; j++) {
            params[j] = imp->params[j]=='I' ? SWASHM_I64 : SWASHM_I32;
        }
        swashm_FuncType *ft = swashm_newfunctype(
            s, params, (int)imp->params.len, &result, imp->results
        );
        w->binds[i] = {w, imp, 0};
        swashm_Func *f = ft ? swashm_newfunc(s, ft, hostcall, w->binds+i) : 0;
        if (!f) {
            return SWASHM_OOM;
        }
        w->binds[i].func = f;
        swashm_Extern e = {};
        e.kind    = SWASHM_EXTERN_FUNC;
        e.as.func = f;
        i32 r = swashm_define(l, swashm_str("wasi_snapshot_preview1"),
                              toswashm(imp->name), e);
        if (r) {
            return r;
        }
    }
    return SWASHM_OK;
}


// The program

enum : i64 {
    STATUS_FAIL      = 125,         // swashm-wasi's own failure
    STATUS_TRAP      = -1,          // 134, or 3 on Windows
    STATUS_INTERRUPT = -2,          // 130, or STATUS_CONTROL_C_EXIT
};

struct Mount {
    Str host;
    Str guest;
    b32 ro;
};

struct Options {
    Mount *mounts;
    i32    nmounts;
    Str   *envs;                    // -e arguments
    i32    nenvs;
    b32    allenv;
    i64    fuel;
    u64    pages;
    iz     stack;
    iz     region;
    Str    path;                    // null data with --dap and no FILE
    Str   *args;                    // the guest's, path first
    i32    nargs;
    b32    dap;
};

static void usage(Buf *err)
{
    print(err,
        "usage: swashm-wasi [OPTION]... FILE.wasm [ARG]...\n"
        "  -d HOST[::GUEST]  mount directory HOST at GUEST, read-write\n"
        "  -r HOST[::GUEST]  the same, read-only\n"
        "  -e NAME[=VALUE]   set a variable, or pass the host's NAME\n"
        "  -E                pass the host's whole environment\n"
        "  -f N              fuel limit (unlimited)\n"
        "  -p N              memory cap in 64 KiB pages, at least 1\n"
        "  -s N              value stack bytes, at least 8 (1 MiB)\n"
        "  -R N              store region in MiB\n"
        "  --dap             debug adapter on stdin and stdout, where\n"
        "                    FILE.wasm and its ARGs become optional\n"
        "  --                end of options\n");
    flush(err);
}

// The value of digit c in base, or -1 if it isn't one.
static i32 digitval(u8 c, i32 base)
{
    i32 v = -1;
    if (c>='0' && c<='9') {
        v = c - '0';
    } else if (base==16 && (c|0x20)>='a' && (c|0x20)<='f') {
        v = (c|0x20) - 'a' + 10;
    }
    return v<base ? v : -1;
}

struct Int {
    u64 bits;
    b32 ok;
};

// A non-negative integer below 2^63: decimal, or 0x hex.
static Int parseint(Str s)
{
    Int r    = {};
    i32 base = 10;
    if (s.len>2 && s[0]=='0' && (s[1]|0x20)=='x') {
        base = 16;
        s    = cuthead(s, 2);
    }
    u64 max = (u64)-1 >> 1;
    u64 v   = 0;
    for (iz i = 0; i < s.len; i++) {
        i32 d = digitval(s[i], base);
        if (d<0 || v>(max - (u64)d)/(u64)base) {
            return r;
        }
        v = v*(u64)base + (u64)d;
    }
    r.bits = v;
    r.ok   = s.len > 0;
    return r;
}

// A mount's guest name when none is given: the host's, backslashes as
// slashes.
static Str guestname(Arena *a, Str host)
{
    Str r = {alloc<u8>(a, host.len), host.len};
    for (iz i = 0; i < host.len; i++) {
        r[i] = host[i]=='\\' ? '/' : host[i];
    }
    return r;
}

// A mount as -d takes it, HOST[::GUEST], read-write.
static Mount parsemount(Arena *a, Str s)
{
    Mount r = {};
    r.host = s;
    for (iz i = 0; i+1 < s.len; i++) {
        if (s[i]==':' && s[i+1]==':') {
            r.host  = takehead(s, i);
            r.guest = cuthead(s, i+2);
            return r;
        }
    }
    r.guest = guestname(a, s);
    return r;
}

struct Parsed {
    Options opt;
    i32     status;                 // -1 to run, else exit with it
};

static Parsed parseargs(Arena *a, Str *argv, i32 argc, Buf *err)
{
    Parsed   r = {};
    Options *o = &r.opt;
    r.status   = (i32)STATUS_FAIL;
    o->fuel    = SWASHM_FUELMAX;
    o->mounts  = alloc<Mount>(a, argc);
    o->envs    = alloc<Str>(a, argc);
    i32 i = 1;
    for (; i < argc; i++) {
        Str arg = argv[i];
        if (arg == Str("--")) {
            i++;
            break;
        } else if (arg.len<2 || arg[0]!='-') {
            break;
        } else if (arg == Str("-E")) {
            o->allenv = 1;
            continue;
        } else if (arg == Str("--dap")) {
            o->dap = 1;
            continue;
        } else if (arg==Str("-h") || arg==Str("--help")) {
            usage(err);
            r.status = 0;
            return r;
        } else if (i+1 == argc) {
            usage(err);
            return r;
        }

        Str v = argv[++i];
        if (arg==Str("-d") || arg==Str("-r")) {
            Mount *mt = o->mounts + o->nmounts++;
            *mt       = parsemount(a, v);
            mt->ro    = arg == Str("-r");
            if (!mt->host.len || !mt->guest.len) {
                usage(err);
                return r;
            }
            continue;
        } else if (arg == Str("-e")) {
            if (!v.len || v[0]=='=') {
                usage(err);
                return r;
            }
            o->envs[o->nenvs++] = v;
            continue;
        }

        // Values are never negative; fuel above the maximum is the
        // maximum, as swashm_setfuel clamps it
        Int n = v.len && v[0]!='-' ? parseint(v) : Int{};
        if (!n.ok || (n.bits>>62 && !(arg == Str("-f")))) {
            usage(err);
            return r;
        } else if (arg == Str("-f")) {
            o->fuel = (i64)n.bits;
        } else if (arg == Str("-p")) {
            o->pages = n.bits;
            if (!n.bits) {          // to swashm, 0 is its default
                usage(err);
                return r;
            }
        } else if (arg == Str("-s")) {
            o->stack = (iz)n.bits;
            if ((u64)o->stack!=n.bits || n.bits<8) {
                usage(err);
                return r;
            }
        } else if (arg == Str("-R")) {
            if (!n.bits || n.bits > ((u64)-1>>1)/2 >> 20 ||
                (u64)(iz)(n.bits<<20) != n.bits<<20) {
                usage(err);
                return r;
            }
            o->region = (iz)(n.bits << 20);
        } else {
            usage(err);
            return r;
        }
    }
    if (i<argc || !o->dap) {
        if (i >= argc) {
            usage(err);
            return r;
        }
        o->path  = argv[i];
        o->args  = argv + i;
        o->nargs = argc - i;
    }
    if (!o->region) {
        iz mib    = sizeof(void *)==8 ? 1024 : 256;
        o->region = mib << 20;
    }
    r.status = -1;
    return r;
}

// The name part of NAME=VALUE.
static Str envname(Str s)
{
    iz i = findbyte(s, '=');
    return i<0 ? s : takehead(s, i);
}

// The guest's environment: the host's with -E, then each -e in order,
// replacing a variable of its name.
static Str *buildenv(Os *os, Arena *a, Options *o, i32 *len)
{
    i32  nhost = 0;
    Str *host  = o->allenv||o->nenvs ? os_environ(os, a, &nhost) : 0;
    Str *env   = alloc<Str>(a, nhost + o->nenvs);
    i32  n     = 0;
    if (o->allenv) {
        for (; n < nhost; n++) {
            env[n] = host[n];
        }
    }
    for (i32 i = 0; i < o->nenvs; i++) {
        Str v    = o->envs[i];
        Str name = envname(v);
        if (name.len == v.len) {    // NAME alone: the host's value
            v = {};
            for (i32 j = 0; j < nhost; j++) {
                if (envname(host[j]) == name) {
                    v = host[j];
                }
            }
            if (!v.data) {
                continue;
            }
        }
        i32 j = 0;
        for (; j<n && !(envname(env[j]) == name); j++) {}
        env[j] = v;
        n += j == n;
    }
    *len = n;
    return env;
}

// swashm_load's bounds: perm per input byte plus a constant, scratch per
// byte of the largest function body plus another. Returns 0 when the
// input is too large to size them on this host.
static iz loadbound(iz len, iz perbyte, iz fixed)
{
    iz max = (iz)((uz)-1 >> 1);
    if (len > (max - fixed)/perbyte) {
        return 0;
    }
    return len*perbyte + fixed;
}

static u32 leb32(Str s, iz *i, b32 *ok)
{
    u32 r = 0;
    for (i32 shift = 0; shift < 35; shift += 7) {
        if (*i >= s.len) {
            break;
        }
        u8 b = s[(*i)++];
        r |= (u32)(b & 0x7f) << shift;
        if (!(b & 0x80)) {
            return r;
        }
    }
    *ok = 0;
    return 0;
}

// The largest function body in a binary module, which sizes swashm_load's
// scratch; the whole input when it doesn't parse, for load to report.
static iz maxbody(Str wasm)
{
    b32 ok = 1;
    for (iz i = 8; ok && i<wasm.len;) {
        u8  id   = wasm[i++];
        u32 size = leb32(wasm, &i, &ok);
        if (!ok || (i64)size>wasm.len-i) {
            break;
        } else if (id == 10) {
            Str code  = {wasm.data+i, (iz)size};
            iz  j     = 0;
            u32 count = leb32(code, &j, &ok);
            iz  max   = 0;
            for (u32 k = 0; ok && k<count; k++) {
                u32 body = leb32(code, &j, &ok);
                if (!ok || (i64)body>code.len-j) {
                    return wasm.len;
                }
                max = (i64)body>max ? (iz)body : max;
                j += body;
            }
            return ok ? max : wasm.len;
        }
        i += size;
    }
    return ok ? 0 : wasm.len;
}

static void printfailure(Buf *err, Str what, swashm_Result r)
{
    print(err, "swashm-wasi: ");
    print(err, what);
    print(err, fromswashm(swashm_statusname(r.status)));
    if (r.message.len && !(fromswashm(r.message) ==
                           fromswashm(swashm_statusname(r.status)))) {
        print(err, ": ");
        print(err, fromswashm(r.message));
    }
    if (r.status == SWASHM_OUTOFFUEL) {
        print(err, " (the next step needs ");
        printi64(err, r.need);
        print(err, ")");
    }
    print(err, "\n");
}

static void printbacktrace(Buf *err, swashm_Exec *x)
{
    swashm_Frame frames[32];
    swashm_Size  n = swashm_backtrace(x, frames, countof(frames));
    for (iz i = 0; i < n && i < countof(frames); i++) {
        swashm_Frame *f = frames + i;
        print(err, "  #");
        printu64(err, (u64)i);
        if (f->funcidx < 0) {
            print(err, " host function\n");
            continue;
        }
        print(err, " func ");
        printu64(err, (u64)f->funcidx);
        if (f->name.len) {
            print(err, " ");
            printquoted(err, fromswashm(f->name));
        }
        if (f->offset >= 0) {
            i32 digits = 1;
            for (u64 v = (u64)f->offset >> 4; v; v >>= 4) {
                digits++;
            }
            print(err, " at offset ");
            printhex(err, (u64)f->offset, digits);
        }
        print(err, "\n");
    }
    if (n > countof(frames)) {
        print(err, "  ... ");
        printi64(err, n - countof(frames));
        print(err, " more\n");
    }
}

static void fail(Buf *err, Str a, Str b)
{
    print(err, "swashm-wasi: ");
    print(err, a);
    print(err, b);
    print(err, "\n");
    flush(err);
}

// Close what the guest has open, but not the host's streams: its state,
// given up.
static void closewasi(Wasi *w)
{
    for (i32 fd = 0; fd < w->nfds; fd++) {
        if (w->fds[fd].open && !w->fds[fd].keep) {
            closefd(w, fd);
        }
    }
}

// The descriptor table: the Stdio's streams at 0-2, or else the host's, a
// closed one closed here too, then the mounts from 3. No mount gives the
// guest what is behind a stream, so its rights are R_STDIO's at most.
static b32 openfds(Wasi *w, Options *o, Arena scratch, Buf *err)
{
    for (i32 i = 0; i < 3; i++) {
        i32    fd = newfd(w);
        Handle s  = w->stdio.io ? Handle{} : os_stdio(w->os, i);
        if (w->stdio.io) {          // no handle
            Fd *f   = w->fds + fd;
            f->h    = -1;
            f->type = FT_CHAR;
            f->tty  = 1;
            f->base = R_VIRT | (i ? R_FD_WRITE : R_FD_READ);
            f->keep = 1;
            f->virt = (u8)(1 + i);  // its stream, wherever fd_renumber
            f->open = 1;            // moves it
        } else if (!s.err) {
            Fd *f     = w->fds + fd;
            f->h      = s.h;
            f->type   = s.type;
            f->tty    = s.tty;
            f->base   = typerights(s.type, s.tty) & R_STDIO;
            f->append = s.append;
            f->keep   = 1;
            f->pos    = -1;
            f->open   = 1;
            if (s.append) {
                f->flags = FDF_APPEND;
            }
        }
        w->lowfree = i + 1;         // a closed one keeps its number
    }
    for (i32 i = 0; i < o->nmounts; i++) {
        Mount *mt = o->mounts + i;
        Handle h  = os_mount(w->os, scratch, mt->host);
        i32    fd = h.err ? -1 : newfd(w);
        if (fd < 0) {
            fail(err, "cannot mount ", mt->host);
            closewasi(w);
            return 0;
        }
        Fd *f      = w->fds + fd;
        f->h       = h.h;
        f->type    = FT_DIR;
        f->base    = R_DIR;
        f->inherit = R_DIR | R_FILE;
        f->preopen = mt->guest;
        f->ro      = (u8)mt->ro;
        f->open    = 1;
    }
    w->lowfree = 0;
    return 1;
}

// The guest's WASI state, with all of perm to grow in, and all of scratch
// for each call. What o points to isn't copied, so it must last as long.
// Returns 0, having said why on err, when a mount fails. An empty stdio
// stands for the host's streams.
static Wasi *newwasi(Os *os, Arena perm, Options *o, Arena scratch, Buf *err,
                     Stdio stdio)
{
    Wasi *w      = alloc<Wasi>(&perm);
    i32   nenv   = 0;
    Str  *env    = buildenv(os, &perm, o, &nenv);
    w->os        = os;
    w->stdio     = stdio;
    w->scratch   = scratch;
    w->args      = newstrs(o->args, o->nargs);
    w->env       = newstrs(env, nenv);
    w->unlimited = o->fuel >= SWASHM_FUELMAX;
    w->perm      = perm;
    return openfds(w, o, scratch, err) ? w : 0;
}

// A program on its way through swashm, from load to its _start.
struct Program {
    Wasi            *w;
    swashm_Module   *module;
    swashm_Store    *store;
    swashm_Exec     *exec;
    swashm_Linker   *linker;
    swashm_Instance *instance;
    iz               maxbody;       // its largest function body, in bytes
    void           (*oninstance)(void *, swashm_Instance *);  // before
    void            *ctx;           //   _start, if set
    b32            (*onslice)(void *);  // if set, runs in slices of fuel,
                                        //   and between them whether to
                                        //   go on (0: interrupted)
    i32            (*onfuel)(void *, i64 need);  // if set, at a host
                                        //   function's charge the fuel
                                        //   can't pay: 1 if now it can, 0
                                        //   if not, -1 to end it
    i64              fuelleft;      // fuel not yet in a slice
    b32              halted;        // onslice or onfuel ended it
};

enum : i64 {
    SLICE      = (i64)1 << 22,      // fuel per slice: a few milliseconds
    SLICECALLS = 1 << 10,           //   or so many host calls, whatever
};                                  //   they cost

// Resume while r is a stop the program goes on from: a slice's end, or
// fuel added at a host function's charge, until the fuel is gone or a
// callback ends it. A host function stopped out of fuel runs again from
// its start, so what it had charged is refunded first: the total is the
// same as unsliced. The refund counts toward r.need, as any fuel does, but
// what the call kept isn't charged again, so r.need is left without it.
static swashm_Result runslices(Program *p, swashm_Result r)
{
    swashm_Exec *x = p->exec;
    Wasi        *w = p->w;
    while (r.status==SWASHM_OUTOFFUEL && r.resumable) {
        b32 sliceend  = w->sliceend;
        b32 hostfuel  = w->outoffuel;   // not Wasm's: the hook had that
        i64 refund    = w->refund;
        w->sliceend   = 0;
        w->outoffuel  = 0;
        w->refund     = 0;
        if (refund) {
            swashm_setfuel(x, swashm_fuel(x) + refund);
            r.need -= w->kept;
        }
        i64 need = r.need;
        i64 left = p->fuelleft + swashm_fuel(x);
        if (sliceend || (p->onslice && need && left>=need)) {
            if (!p->onslice(p->ctx)) {
                p->halted = 1;
                break;
            }
            i64 take       = left<SLICE ? left : SLICE;
            take           = take<need ? need : take;
            p->fuelleft    = left - take;
            w->slicecalls  = SLICECALLS;
            swashm_setfuel(x, take);
        } else if (p->onfuel && hostfuel && need && !p->fuelleft) {
            i32 go = p->onfuel(p->ctx, need);
            if (go <= 0) {
                p->halted = go < 0;
                break;              // declined: out of fuel, as unsliced
            }
        } else {
            break;                  // out of fuel indeed, or a host's own
                                    //   stop, as it would be unsliced
        }
        r = swashm_resume(x);
    }
    return r;
}

// Load wasm (borrowed: it must outlive the module) with flags, then make
// the store, the exec and the linker. Returns -1, or the exit status
// having said why on err.
static i64 setup(Program *p, Options *o, Str wasm, i32 flags, Buf *err)
{
    Wasi *w = p->w;
    Os   *os = w->os;

    // Load with arenas sized from the public bounds, then give back what
    // loading didn't use
    b32   debug      = flags & SWASHM_LOAD_DEBUG;
    iz    permlen    = loadbound(wasm.len,
                                 debug ? SWASHM_LOAD_PERM_PER_BYTE_DEBUG
                                       : SWASHM_LOAD_PERM_PER_BYTE,
                                 SWASHM_LOAD_PERM_FIXED);
    p->maxbody       = maxbody(wasm);
    iz    scratchlen = loadbound(p->maxbody,
                                 debug ? SWASHM_LOAD_SCRATCH_PER_BYTE_DEBUG
                                       : SWASHM_LOAD_SCRATCH_PER_BYTE,
                                 SWASHM_LOAD_SCRATCH_FIXED);
    byte *permmem    = permlen    ? os_alloc(permlen)    : 0;
    byte *loadmem    = scratchlen ? os_alloc(scratchlen) : 0;
    if (!permmem || !loadmem) {
        if (permmem) os_free(permmem, permlen);
        if (loadmem) os_free(loadmem, scratchlen);
        fail(err, "out of memory loading ", o->path);
        return STATUS_FAIL;
    }
    swashm_Arena perm    = {permmem, permmem + permlen};
    swashm_Arena scratch = {loadmem, loadmem + scratchlen};
    swashm_LoadConfig lc = {};
    lc.flags = flags | SWASHM_LOAD_NAMES | SWASHM_LOAD_BORROW;
    swashm_Load ld = swashm_load(&perm, scratch, toswashm(wasm), &lc);
    os_free(loadmem, scratchlen);
    if (!ld.module) {
        os_free(permmem, permlen);  // a failed launch may be retried
        print(err, "swashm-wasi: ");
        print(err, o->path);
        print(err, ": ");
        print(err, fromswashm(swashm_statusname(ld.status)));
        print(err, " at offset ");
        printi64(err, ld.offset);
        print(err, ": ");
        print(err, fromswashm(ld.message));
        print(err, "\n");
        flush(err);
        return STATUS_FAIL;
    }
    uz    page = (uz)1 << 16;
    byte *tail = (byte *)(((uz)perm.beg + page - 1) & -page);
    if (tail < permmem+permlen) {
        os_free(tail, permmem+permlen-tail);
    }
    iz keptlen = (tail<permmem+permlen ? tail : permmem+permlen) - permmem;
    swashm_Module *m = ld.module;
    p->module = m;

    for (iz i = 0; i < swashm_exportcount(m); i++) {
        swashm_Port port = swashm_exportinfo(m, i);
        if (port.type.kind==SWASHM_EXTERN_MEMORY &&
            port.type.flags&SWASHM_ADDR64 &&
            fromswashm(port.name)==Str("memory")) {
            fail(err, o->path, ": memory64 is not wasip1");
            os_free(permmem, keptlen);
            return STATUS_FAIL;
        }
    }

    // The store, an exec, and the imports through a linker
    byte *regionmem = os_alloc(o->region);
    if (!regionmem) {
        fail(err, "out of memory", "");
        os_free(permmem, keptlen);
        return STATUS_FAIL;
    }
    swashm_Arena  region = {regionmem, regionmem + o->region};
    swashm_Config conf   = {};
    conf.mempages = o->pages;
    if (sizeof(void *) == 8) {
        conf.alloc = os_memhook;    // linear memory outside the region
    }
    swashm_Store     *s  = swashm_newstore(&region, &conf);
    swashm_ExecConfig ec = {};
    ec.stack = o->stack;
    swashm_Exec      *x  = s ? swashm_newexec(s, &ec) : 0;
    swashm_Linker    *l  = x ? swashm_newlinker(s) : 0;
    if (!l || definewasi(l, s, w)) {
        fail(err, s && !x ? Str("store region too small for the stack "
                                "(-R, -s)")
                          : Str("store region too small (-R)"), "");
        os_free(regionmem, o->region);
        os_free(permmem, keptlen);
        return STATUS_FAIL;
    }
    swashm_setfuel(x, o->fuel);
    os_oninterrupt(os, x);
    p->store  = s;
    p->exec   = x;
    p->linker = l;
    return -1;
}

// Instantiate the program and run its _start: the exit status, having
// said why on err if it failed.
static i64 start(Program *p, Options *o, Buf *err)
{
    Wasi          *w = p->w;
    swashm_Module *m = p->module;
    swashm_Exec   *x = p->exec;

    if (p->onslice) {
        i64 total   = swashm_fuel(x);
        i64 take    = total<SLICE ? total : SLICE;
        p->fuelleft = total - take;
        swashm_setfuel(x, take);
        w->slicecalls = SLICECALLS;
    }

    iz             nimports = swashm_importcount(m);
    swashm_Extern *externs  = alloc<swashm_Extern>(&w->perm, nimports);
    swashm_Result  r = swashm_resolve(p->linker, m, externs, nimports);
    swashm_Instance *inst = 0;
    if (r.status == SWASHM_OK) {
        r    = swashm_instantiate(x, m, externs, nimports);
        inst = r.instance;
        r    = runslices(p, r);
    }
    if (r.status == SWASHM_LINKERR) {
        swashm_Port port = swashm_importinfo(m, r.import);
        print(err, "swashm-wasi: import ");
        printquoted(err, fromswashm(port.module));
        print(err, " ");
        printquoted(err, fromswashm(port.name));
        print(err, ": ");
        print(err, fromswashm(r.message));
        print(err, "\n");
        flush(err);
        return STATUS_FAIL;
    } else if (r.status==SWASHM_TRAP && w->exited) {
        return w->exitcode;         // proc_exit in the start function
    } else if (p->halted) {
        return STATUS_INTERRUPT;
    } else if (r.status) {
        printfailure(err, "start: ", r);
        printbacktrace(err, x);
        flush(err);
        return r.status==SWASHM_INTERRUPTED ? STATUS_INTERRUPT : STATUS_TRAP;
    }
    p->instance = inst;

    swashm_Extern mem = swashm_export(inst, swashm_str("memory"));
    if (mem.kind == SWASHM_EXTERN_MEMORY) {
        w->memory = mem.as.memory;
    }
    swashm_Extern start = swashm_export(inst, swashm_str("_start"));
    swashm_Signature sig = {};
    if (start.kind == SWASHM_EXTERN_FUNC) {
        sig = swashm_signature(swashm_functypeof(start.as.func));
    }
    if (start.kind!=SWASHM_EXTERN_FUNC || sig.nparams || sig.nresults) {
        fail(err, o->path, ": no _start function of type [] -> []");
        return STATUS_FAIL;
    }
    if (p->oninstance) {
        p->oninstance(p->ctx, inst);
    }

    r = runslices(p, swashm_call(x, start.as.func, 0, 0, 0, 0));
    if (r.status==SWASHM_TRAP && w->exited) {
        return w->exitcode;
    } else if (p->halted) {
        return STATUS_INTERRUPT;
    } else if (r.status) {
        printfailure(err, "", r);
        printbacktrace(err, x);
        flush(err);
        return r.status==SWASHM_INTERRUPTED ? STATUS_INTERRUPT : STATUS_TRAP;
    }
    return 0;
}

#include "listing.cpp"
#include "dap.cpp"

static i64 run(Os *os, Arena a, Str *argv, i32 argc)
{
    Buf   *err = newbuf(&a, os, 1<<12);
    Parsed p   = parseargs(&a, argv, argc, err);
    if (p.status >= 0) {
        return p.status;
    }
    Options *o = &p.opt;
    if (o->dap) {
        return dapmain(os, a, o, err);
    }

    // The guest's state first, so that a bad mount fails before loading,
    // with scratch of its own for each call. The rest of a is its.
    iz    scratchcap = (iz)1 << 24;
    byte *scratchmem = os_alloc(scratchcap);
    if (!scratchmem) {
        fail(err, "out of memory", "");
        return STATUS_FAIL;
    }
    Arena scratch = {scratchmem, scratchmem+scratchcap};
    Wasi *w       = newwasi(os, a, o, scratch, err, {});
    if (!w) {
        return STATUS_FAIL;
    }

    Str wasm = os_readfile(os, w->scratch, o->path);
    if (!wasm.data) {
        fail(err, "cannot read ", o->path);
        return STATUS_FAIL;
    }
    Program prog = {};
    prog.w = w;
    i64 status = setup(&prog, o, wasm, 0, err);
    return status>=0 ? status : start(&prog, o, err);
}
