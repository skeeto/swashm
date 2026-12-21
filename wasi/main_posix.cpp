// swashm-wasi: the POSIX platform layer, for Linux and macOS
//
// $ c++ -std=c++20 -O2 -fno-exceptions -fno-rtti -o swashm-wasi
//       wasi/main_posix.cpp libswashm.a
//
// Every name goes to an *at call relative to a directory handle, with
// O_NOFOLLOW: the core walks paths and follows symlinks itself. Handles
// for the walk are O_PATH on Linux and O_SEARCH elsewhere, so a search-
// only directory can be passed through.
//
// This is free and unencumbered software released into the public domain.
#define _FILE_OFFSET_BITS 64
#define _TIME_BITS 64
#include "wasi.cpp"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>                  // renameat
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <time.h>
#include <unistd.h>
#if __APPLE__
#  include <sys/random.h>
#endif

extern char **environ;

struct Os {
    pthread_mutex_t lock;           // --dap's mailbox
    pthread_cond_t  cond;
    b32           (*threadfn)(void *);
    void           *threadctx;
};

static volatile sig_atomic_t interrupted;
static b32                   closedstdio[3];   // and held by /dev/null
static swashm_Exec          *interruptexec;

static i32 wasierr(i32 e)
{
    switch (e) {
    case 0:             return 0;
    case E2BIG:         return E_2BIG;
    case EACCES:        return E_ACCES;
    case EADDRINUSE:    return E_ADDRINUSE;
    case EAGAIN:        return E_AGAIN;
    case EBADF:         return E_BADF;
    case EBUSY:         return E_BUSY;
    case EDEADLK:       return E_DEADLK;
    case EDQUOT:        return E_DQUOT;
    case EEXIST:        return E_EXIST;
    case EFAULT:        return E_FAULT;
    case EFBIG:         return E_FBIG;
    case EILSEQ:        return E_ILSEQ;
    case EINTR:         return E_INTR;
    case EINVAL:        return E_INVAL;
    case EIO:           return E_IO;
    case EISDIR:        return E_ISDIR;
    case ELOOP:         return E_LOOP;
    case EMFILE:        return E_MFILE;
    case EMLINK:        return E_MLINK;
    case ENAMETOOLONG:  return E_NAMETOOLONG;
    case ENFILE:        return E_NFILE;
    case ENODEV:        return E_NODEV;
    case ENOENT:        return E_NOENT;
    case ENOLCK:        return E_NOLCK;
    case ENOMEM:        return E_NOMEM;
    case ENOSPC:        return E_NOSPC;
    case ENOSYS:        return E_NOSYS;
    case ENOTDIR:       return E_NOTDIR;
    case ENOTEMPTY:     return E_NOTEMPTY;
    case ENOTSOCK:      return E_NOTSOCK;
    case ENOTSUP:       return E_NOTSUP;
    #if EOPNOTSUPP != ENOTSUP
    case EOPNOTSUPP:    return E_NOTSUP;
    #endif
    case ENOTTY:        return E_NOTTY;
    case ENXIO:         return E_NXIO;
    case EOVERFLOW:     return E_OVERFLOW;
    case EPERM:         return E_PERM;
    case EPIPE:         return E_PIPE;
    case ERANGE:        return E_RANGE;
    case EROFS:         return E_ROFS;
    case ESPIPE:        return E_SPIPE;
    case ESTALE:        return E_STALE;
    case ETIMEDOUT:     return E_TIMEDOUT;
    case ETXTBSY:       return E_TXTBSY;
    case EXDEV:         return E_XDEV;
    }
    return E_IO;
}

// errno as a WASI errno, EINTR only when Ctrl-C asks to stop.
static i32 lasterr()
{
    i32 e = errno;
    return e!=EINTR ? wasierr(e) : interrupted ? E_INTR : 0;
}

static char *cstr(Arena *a, Str s)
{
    char *r = alloc<char>(a, s.len+1);
    copybytes(r, s.data, s.len);
    return r;
}

static Str fromcstr(char *s)
{
    Str r = {};
    r.data = (u8 *)s;
    for (; r.data[r.len]; r.len++) {}
    return r;
}

// A name for an *at call. The core passes single names, never "." or
// "..", a slash or a NUL, and traps here if it ever does. Empty is the
// directory itself.
static char *atname(Arena *a, Str name)
{
    if (name==Str(".") || name==Str("..") || findbyte(name, '/')>=0 ||
        findbyte(name, 0)>=0) {
        __builtin_trap();
    }
    return name.len ? cstr(a, name) : (char *)".";
}

static u8 filetype(mode_t m)
{
    switch (m & S_IFMT) {
    case S_IFDIR:  return FT_DIR;
    case S_IFREG:  return FT_REG;
    case S_IFLNK:  return FT_SYMLINK;
    case S_IFCHR:  return FT_CHAR;
    case S_IFBLK:  return FT_BLOCK;
    case S_IFSOCK: return FT_SOCKET_STREAM;
    }
    return FT_UNKNOWN;              // a FIFO
}

static b32 issymlink(iz dir, char *name)
{
    struct stat st;
    return !fstatat((i32)dir, name, &st, AT_SYMLINK_NOFOLLOW) &&
           S_ISLNK(st.st_mode);
}

static Handle os_open(Os *, Arena a, iz dir, Str name, i32 flags)
{
    Handle r = {};
    char  *n = atname(&a, name);
    i32    o = O_CLOEXEC | O_NOFOLLOW | O_NOCTTY;
    if (flags & OS_SEARCH) {
        #if defined(O_PATH)
        o |= O_PATH | O_DIRECTORY;
        #elif defined(O_SEARCH)
        o |= O_SEARCH | O_DIRECTORY;
        #else
        o |= O_RDONLY | O_DIRECTORY;
        #endif
    } else {
        o |= !(flags&OS_WRITE) ? O_RDONLY :
             flags&OS_READ     ? O_RDWR   : O_WRONLY;
        o |= flags&OS_CREAT    ? O_CREAT     : 0;
        o |= flags&OS_EXCL     ? O_EXCL      : 0;
        o |= flags&OS_TRUNC    ? O_TRUNC     : 0;
        o |= flags&OS_DIR      ? O_DIRECTORY : 0;
        o |= flags&OS_APPEND   ? O_APPEND    : 0;
        o |= flags&OS_NONBLOCK ? O_NONBLOCK  : 0;
    }

    i32 fd;
    do {
        fd = openat((i32)dir, n, o, 0666);
    } while (fd<0 && errno==EINTR && !interrupted);
    if (fd < 0) {
        // A symlink is ELOOP, as most systems say, also where O_PATH
        // and O_DIRECTORY make it ENOTDIR (Linux) or BSDs say EMLINK
        i32 e = errno;
        if ((e==ELOOP || e==ENOTDIR || e==EMLINK) && issymlink(dir, n)) {
            r.err = E_LOOP;
        } else {
            errno = e;
            r.err = lasterr();
            r.err = r.err ? r.err : E_INTR;
        }
        return r;
    }

    struct stat st;
    if (fstat(fd, &st)) {
        r.err = wasierr(errno);
        close(fd);
        return r;
    }
    r.h    = fd;
    r.type = filetype(st.st_mode);
    r.tty  = r.type==FT_CHAR && isatty(fd);
    return r;
}

static void os_close(Os *, iz h)
{
    close((i32)h);
}

static struct iovec *sysiov(Arena *a, Iov *v, i32 n)
{
    struct iovec *r = alloc<struct iovec>(a, n);
    for (i32 i = 0; i < n; i++) {
        r[i].iov_base = v[i].buf;
        r[i].iov_len  = (uz)v[i].len;
    }
    return r;
}

static Count os_read(Os *, Arena a, iz h, Iov *v, i32 n, i64 off)
{
    Count         r   = {};
    struct iovec *iov = sysiov(&a, v, n);
    for (;;) {
        if (interrupted) {
            r.err = E_INTR;
            return r;
        }
        iz c = off<0 ? readv((i32)h, iov, n) : preadv((i32)h, iov, n, off);
        if (c >= 0) {
            r.n = c;
            return r;
        } else if ((r.err = lasterr())) {
            return r;
        }
    }
}

static Count os_write(Os *, Arena a, iz h, Iov *v, i32 n, i64 off)
{
    Count         r   = {};
    struct iovec *iov = sysiov(&a, v, n);
    for (;;) {
        // -2 is an append: the descriptor's O_APPEND does it
        iz c = off<0 ? writev((i32)h, iov, n) : pwritev((i32)h, iov, n, off);
        if (c >= 0) {
            r.n = c;
            return r;
        } else if ((r.err = lasterr())) {
            return r;
        }
    }
}

static Count os_seek(Os *, iz h, i64 off, i32 whence)
{
    Count r = {};
    i32   w = whence==WH_SET ? SEEK_SET : whence==WH_CUR ? SEEK_CUR : SEEK_END;
    off_t p = lseek((i32)h, off, w);
    if (p < 0) {
        r.err = wasierr(errno);
    }
    r.n = p;
    return r;
}

static i32 os_sync(Os *, iz h, b32 dataonly)
{
    #if __linux__
    i32 e = dataonly ? fdatasync((i32)h) : fsync((i32)h);
    #else
    (void)dataonly;
    i32 e = fsync((i32)h);
    #endif
    return e ? wasierr(errno) : 0;
}

static i32 os_truncate(Os *, iz h, i64 size)
{
    i32 e;
    do {
        e = ftruncate((i32)h, size);
    } while (e && errno==EINTR);
    return e ? wasierr(errno) : 0;
}

static i32 os_setflags(Os *, iz h, i32 flags)
{
    i32 fl = fcntl((i32)h, F_GETFL);
    if (fl < 0) {
        return wasierr(errno);
    }
    fl &= ~(O_APPEND | O_NONBLOCK);
    fl |= flags&OS_APPEND   ? O_APPEND   : 0;
    fl |= flags&OS_NONBLOCK ? O_NONBLOCK : 0;
    return fcntl((i32)h, F_SETFL, fl) ? wasierr(errno) : 0;
}

static u64 nsof(struct timespec t)
{
    if (t.tv_sec < 0) {
        return 0;                   // before 1970: none in WASI
    }
    return (u64)t.tv_sec*1000000000 + (u64)t.tv_nsec;
}

static Stat os_stat(Os *, Arena a, iz dir, Str name)
{
    Stat        r = {};
    struct stat st;
    i32         e = name.len ? fstatat((i32)dir, atname(&a, name), &st,
                                       AT_SYMLINK_NOFOLLOW)
                             : fstat((i32)dir, &st);
    if (e) {
        r.err = wasierr(errno);
        return r;
    }
    r.dev   = (u64)st.st_dev;
    r.ino   = (u64)st.st_ino;
    r.nlink = (u64)st.st_nlink;
    r.size  = (u64)st.st_size;
    r.type  = filetype(st.st_mode);
    #if __APPLE__
    r.atim  = nsof(st.st_atimespec);
    r.mtim  = nsof(st.st_mtimespec);
    r.ctim  = nsof(st.st_ctimespec);
    #else
    r.atim  = nsof(st.st_atim);
    r.mtim  = nsof(st.st_mtim);
    r.ctim  = nsof(st.st_ctim);
    #endif
    return r;
}

static struct timespec systime(u64 t, b32 set, b32 now)
{
    struct timespec r = {};
    if (now) {
        r.tv_nsec = UTIME_NOW;
    } else if (set) {
        r.tv_sec  = (time_t)(t / 1000000000);
        r.tv_nsec = (long)(t % 1000000000);
    } else {
        r.tv_nsec = UTIME_OMIT;
    }
    return r;
}

static i32 os_utimes(Os *, Arena a, iz dir, Str name, u64 atim, u64 mtim,
                     u32 fst)
{
    struct timespec ts[2];
    ts[0] = systime(atim, fst&FST_ATIM, fst&FST_ATIM_NOW);
    ts[1] = systime(mtim, fst&FST_MTIM, fst&FST_MTIM_NOW);
    i32 e;
    if (name.len) {
        e = utimensat((i32)dir, atname(&a, name), ts, AT_SYMLINK_NOFOLLOW);
    } else {
        e = futimens((i32)dir, ts);
        if (e && errno==EBADF) {
            e = utimensat((i32)dir, ".", ts, 0);  // a walk's search handle
        }
    }
    return e ? wasierr(errno) : 0;
}

static Link os_readlink(Os *, Arena *a, iz dir, Str name)
{
    Link  r = {};
    char *n = atname(a, name);
    for (iz cap = 256;; cap *= 2) {
        u8 *buf = alloc<u8>(a, cap);
        iz  len = readlinkat((i32)dir, n, (char *)buf, (uz)cap);
        if (len < 0) {
            r.err = wasierr(errno);
            return r;
        } else if (len < cap) {
            r.target = {buf, len};
            return r;
        } else if (cap > PATHMAX) {
            r.err = E_NAMETOOLONG;
            return r;
        }
    }
}

static i32 os_mkdir(Os *, Arena a, iz dir, Str name)
{
    return mkdirat((i32)dir, atname(&a, name), 0777) ? wasierr(errno) : 0;
}

static i32 os_rmdir(Os *, Arena a, iz dir, Str name)
{
    i32 e = unlinkat((i32)dir, atname(&a, name), AT_REMOVEDIR);
    return e ? wasierr(errno) : 0;
}

static i32 os_unlink(Os *, Arena a, iz dir, Str name)
{
    char *n = atname(&a, name);
    if (!unlinkat((i32)dir, n, 0)) {
        return 0;
    }
    i32 e = errno;
    struct stat st;
    if ((e==EPERM || e==EISDIR) &&
        !fstatat((i32)dir, n, &st, AT_SYMLINK_NOFOLLOW) &&
        S_ISDIR(st.st_mode)) {
        return E_ISDIR;             // macOS says EPERM
    }
    return wasierr(e);
}

static i32 os_rename(Os *, Arena a, iz dir, Str name, iz to, Str toname)
{
    char *n = atname(&a, name);
    char *t = atname(&a, toname);
    if (!renameat((i32)dir, n, (i32)to, t)) {
        return 0;
    }
    return errno==EEXIST ? E_NOTEMPTY : wasierr(errno);
}

static i32 os_link(Os *, Arena a, iz dir, Str name, iz to, Str toname)
{
    char *n = atname(&a, name);
    char *t = atname(&a, toname);
    return linkat((i32)dir, n, (i32)to, t, 0) ? wasierr(errno) : 0;
}

static i32 os_symlink(Os *, Arena a, Str target, iz dir, Str name, b32)
{
    char *t = cstr(&a, target);
    char *n = atname(&a, name);
    return symlinkat(t, (i32)dir, n) ? wasierr(errno) : 0;
}

static Dir os_opendir(Os *, iz h)
{
    Dir r  = {};
    i32 fd = openat((i32)h, ".", O_RDONLY|O_DIRECTORY|O_CLOEXEC);
    if (fd < 0) {
        r.err = wasierr(errno);
        return r;
    }
    DIR *d = fdopendir(fd);
    if (!d) {
        r.err = wasierr(errno);
        close(fd);
        return r;
    }
    r.d = (OsDir *)d;
    return r;
}

static Entry os_readdir(Os *, Arena *, OsDir *od)
{
    DIR *d = (DIR *)od;
    for (;;) {
        Entry r = {};
        errno = 0;
        struct dirent *e = readdir(d);
        if (!e) {
            r.err = wasierr(errno);
            return r;
        }
        r.name = fromcstr(e->d_name);
        if (r.name==Str(".") || r.name==Str("..")) {
            continue;
        }
        r.ino = (u64)e->d_ino;
        switch (e->d_type) {
        case DT_DIR:  r.type = FT_DIR;           break;
        case DT_REG:  r.type = FT_REG;           break;
        case DT_LNK:  r.type = FT_SYMLINK;       break;
        case DT_CHR:  r.type = FT_CHAR;          break;
        case DT_BLK:  r.type = FT_BLOCK;         break;
        case DT_SOCK: r.type = FT_SOCKET_STREAM; break;
        case DT_FIFO: r.type = FT_UNKNOWN;       break;
        default:
            struct stat st;
            if (!fstatat(dirfd(d), e->d_name, &st, AT_SYMLINK_NOFOLLOW)) {
                r.type = filetype(st.st_mode);
            }
        }
        return r;
    }
}

static void os_closedir(Os *, OsDir *d)
{
    closedir((DIR *)d);
}

static Handle os_stdio(Os *, i32 fd)
{
    Handle      r = {};
    struct stat st;
    if (closedstdio[fd] || fstat(fd, &st)) {
        r.err = E_BADF;
        return r;
    }
    r.h    = fd;
    r.type = filetype(st.st_mode);
    r.tty  = r.type==FT_CHAR && isatty(fd);
    return r;
}

static Handle os_mount(Os *, Arena a, Str path)
{
    Handle r  = {};
    i32    fd = open(cstr(&a, path), O_RDONLY|O_DIRECTORY|O_CLOEXEC);
    if (fd < 0) {
        r.err = wasierr(errno);
        return r;
    }
    r.h    = fd;
    r.type = FT_DIR;
    return r;
}

static clockid_t sysclock(i32 id)
{
    switch (id) {
    case CLK_REALTIME:  return CLOCK_REALTIME;
    case CLK_MONOTONIC: return CLOCK_MONOTONIC;
    case CLK_PROCESS:   return CLOCK_PROCESS_CPUTIME_ID;
    }
    return CLOCK_THREAD_CPUTIME_ID;
}

static i64 os_clock(Os *, i32 id)
{
    struct timespec ts;
    if (clock_gettime(sysclock(id), &ts)) {
        return -1;
    }
    return (i64)nsof(ts);
}

static i64 os_clockres(Os *, i32 id)
{
    struct timespec ts;
    if (clock_getres(sysclock(id), &ts)) {
        return -1;
    }
    return (i64)nsof(ts);
}

static i32 os_random(Os *, u8 *buf, iz len)
{
    for (iz off = 0; off < len;) {
        iz n = len-off<256 ? len-off : 256;
        if (getentropy(buf+off, (uz)n)) {
            return wasierr(errno);
        }
        off += n;
    }
    return 0;
}

static i32 os_poll(Os *, Arena a, Poll *p, i32 n, i64 timeout)
{
    if (interrupted) {
        return E_INTR;
    } else if (!n) {
        struct timespec ts = {};
        ts.tv_sec  = (time_t)(timeout / 1000000000);
        ts.tv_nsec = (long)(timeout % 1000000000);
        if (nanosleep(&ts, 0)) {
            return lasterr();       // waking early is fine: the core loops
        }
        return 0;
    }

    struct pollfd *fds = alloc<struct pollfd>(&a, n);
    for (i32 i = 0; i < n; i++) {
        fds[i].fd     = (i32)p[i].h;
        fds[i].events = p[i].write ? POLLOUT : POLLIN;
    }
    i64 ms = timeout<0 ? -1 : timeout/1000000 + (timeout%1000000 != 0);
    ms = ms>INT_MAX ? INT_MAX : ms;
    if (poll(fds, (nfds_t)n, (i32)ms) < 0) {
        return lasterr();
    }
    for (i32 i = 0; i < n; i++) {
        p[i].ready  = !!fds[i].revents;
        p[i].hangup = !!(fds[i].revents & POLLHUP);
    }
    return 0;
}

static void os_yield(Os *)
{
    sched_yield();
}

static Str *os_environ(Os *, Arena *a, i32 *n)
{
    i32 count = 0;
    for (; environ[count]; count++) {}
    Str *r = alloc<Str>(a, count);
    for (i32 i = 0; i < count; i++) {
        r[i] = fromcstr(environ[i]);
    }
    *n = count;
    return r;
}

static byte *os_alloc(iz len)
{
    void *p = mmap(0, (uz)len, PROT_READ|PROT_WRITE, MAP_PRIVATE|MAP_ANON,
                   -1, 0);
    return p==MAP_FAILED ? 0 : (byte *)p;
}

static void os_free(byte *p, iz len)
{
    munmap(p, (uz)len);
}

static Str os_readfile(Os *, Arena scratch, Str path)
{
    Str r  = {};
    i32 fd = open(cstr(&scratch, path), O_RDONLY|O_CLOEXEC);
    if (fd < 0) {
        return r;
    }
    struct stat st;
    if (fstat(fd, &st) || !S_ISREG(st.st_mode) ||
        (u64)st.st_size > (uz)-1>>2) {
        close(fd);
        return r;
    }
    iz size = (iz)st.st_size;
    r.data  = (u8 *)os_alloc(size + 1);
    while (r.data && r.len<size) {
        iz n = read(fd, r.data+r.len, (uz)(size - r.len));
        if (n<0 && errno==EINTR) {
            continue;
        } else if (n <= 0) {
            os_free((byte *)r.data, size + 1);
            r.data = 0;
            break;
        }
        r.len += n;
    }
    close(fd);
    return r.data ? r : Str{};
}

static void os_print(Os *, Str s)
{
    for (iz off = 0; !closedstdio[2] && off<s.len;) {
        iz n = write(2, s.data+off, (uz)(s.len - off));
        if (n < 0) {
            if (errno == EINTR) continue;
            return;
        }
        off += n;
    }
}

[[noreturn]] static void os_oom()
{
    os_print(0, "swashm-wasi: out of memory\n");
    _exit(STATUS_FAIL);
}

// swashm_interrupt is a lock-free atomic store, so a signal handler may
// call it. Blocking calls see EINTR and the flag. SA_RESETHAND: the
// second Ctrl-C terminates.
static void onsigint(i32)
{
    interrupted = 1;
    if (interruptexec) {
        swashm_interrupt(interruptexec);
    }
}

static void os_oninterrupt(Os *, swashm_Exec *x)
{
    interruptexec = x;
    struct sigaction sa = {};
    sa.sa_handler = onsigint;
    sa.sa_flags   = SA_RESETHAND;
    sigaction(SIGINT, &sa, 0);
}

// The memory hook: reserve the memory's whole max (at most 8 GiB, or
// 256 MiB on 32-bit hosts), commit min, commit growth in place, release
// it all. The reservation is a function of max alone, so growth and
// release recompute it.
static uz hookreserve(iz max)
{
    uz cap = sizeof(void *)==8 ? (uz)1<<33 : (uz)1<<28;
    uz r   = (uz)max<cap ? (uz)max : cap;
    return r ? r : 1;               // a size-0 max still needs a block
}

static void *os_memhook(void *, void *ptr, iz old, iz size, iz max)
{
    uz reserve = hookreserve(max);
    if (!ptr) {
        if ((uz)size > reserve) {
            return 0;
        }
        i32 flags = MAP_PRIVATE | MAP_ANON;
        #ifdef MAP_NORESERVE
        flags |= MAP_NORESERVE;
        #endif
        void *p = mmap(0, reserve, PROT_NONE, flags, -1, 0);
        if (p == MAP_FAILED) {
            return 0;
        } else if (size && mprotect(p, (uz)size, PROT_READ|PROT_WRITE)) {
            munmap(p, reserve);
            return 0;
        }
        return p;
    } else if (!size) {
        munmap(ptr, reserve);
        return 0;
    }
    if ((uz)size>reserve || mprotect((byte *)ptr+old, (uz)(size - old),
                                     PROT_READ|PROT_WRITE)) {
        return 0;
    }
    return ptr;
}

static i32 os_exitcode(i64 status)
{
    return status==STATUS_TRAP      ? 134 :
           status==STATUS_INTERRUPT ? 130 : (i32)status;
}

// Wait for fd to be ready, if a parent made it non-blocking: the flag is
// the file description's, shared, so it stays. Whether to try again.
static b32 waitready(i32 fd, i32 events)
{
    if (errno==EINTR) {
        return 1;
    } else if (errno!=EAGAIN && errno!=EWOULDBLOCK) {
        return 0;
    }
    pollfd p = {};
    p.fd     = fd;
    p.events = (short)events;
    for (;;) {
        if (poll(&p, 1, -1) >= 0) {
            return 1;
        } else if (errno != EINTR) {
            return 0;
        }
    }
}

static iz os_recv(Os *, u8 *buf, iz cap)
{
    for (;;) {
        iz n = read(0, buf, (uz)cap);
        if (n<0 && waitready(0, POLLIN)) {
            continue;
        }
        return n<0 ? 0 : n;
    }
}

static b32 os_send(Os *, Str s)
{
    for (iz off = 0; off < s.len;) {
        iz n = write(1, s.data+off, (uz)(s.len - off));
        if (n < 0) {
            if (waitready(1, POLLOUT)) continue;
            return 0;
        }
        off += n;
    }
    return 1;
}

static void *threadmain(void *arg)
{
    Os *os = (Os *)arg;
    while (os->threadfn(os->threadctx)) {}
    return 0;
}

static b32 os_thread(Os *os, b32 (*fn)(void *), void *ctx)
{
    pthread_mutex_init(&os->lock, 0);
    pthread_cond_init(&os->cond, 0);
    os->threadfn  = fn;
    os->threadctx = ctx;
    pthread_t      t;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    b32 ok = !pthread_create(&t, &attr, threadmain, os);
    pthread_attr_destroy(&attr);
    return ok;
}

static void os_lock(Os *os)
{
    pthread_mutex_lock(&os->lock);
}

static void os_unlock(Os *os)
{
    pthread_mutex_unlock(&os->lock);
}

static void os_wait(Os *os)
{
    pthread_cond_wait(&os->cond, &os->lock);
}

static void os_wake(Os *os)
{
    pthread_cond_broadcast(&os->cond);
}

int main(int argc, char **argv)
{
    // EPIPE for the guest instead of death, and as many descriptors as
    // the system allows
    signal(SIGPIPE, SIG_IGN);

    // A standard stream closed at the start stays closed to the guest,
    // and /dev/null holds its number, so that no file the guest opens
    // gets it, and then diagnostics meant for stderr
    for (i32 fd = 0; fd < 3; fd++) {
        if (fcntl(fd, F_GETFD) < 0) {
            closedstdio[fd] = 1;
            open("/dev/null", O_RDWR);  // the lowest free: this one
        }
    }
    struct rlimit rl;
    if (!getrlimit(RLIMIT_NOFILE, &rl)) {
        rlim_t max = rl.rlim_max;
        #ifdef OPEN_MAX
        max = max<(rlim_t)OPEN_MAX ? max : (rlim_t)OPEN_MAX;
        #endif
        if (rl.rlim_cur < max) {
            rl.rlim_cur = max;
            setrlimit(RLIMIT_NOFILE, &rl);
        }
    }

    iz    cap = (iz)1 << 26;        // options, descriptors, listings
    byte *mem = os_alloc(cap);
    if (!mem) {
        os_oom();
    }
    Arena a    = {mem, mem+cap};
    Os   *os   = alloc<Os>(&a);
    Str  *args = alloc<Str>(&a, argc);
    for (i32 i = 0; i < argc; i++) {
        args[i] = fromcstr(argv[i]);
    }
    i64 r = run(os, a, args, argc);
    return os_exitcode(r);
}
