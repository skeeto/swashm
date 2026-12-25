// wasi-posix: swashm-wasi's POSIX layer, called directly, on a system whose
// syncs and seeks are counted, and whose syncs can fail, which no guest and
// no spec can arrange
//
// $ c++ -std=c++20 -g3 -o wasi-posix wasi/posix_test.cpp libswashm.a
//
// This is free and unencumbered software released into the public domain.
#define _FILE_OFFSET_BITS 64        // as in main_posix.cpp
#define _TIME_BITS 64
#define _DARWIN_UNLIMITED_SELECT
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>

static struct {
    int fsyncs;
    int datasyncs;
    int fulls;                      // F_FULLFSYNC, on macOS
    int moves;                      // of a stream's position
    int fsyncerr;                   // the errno that each fails with, or 0
    int fullerr;                    //   to ask the system
} sys;

static int testfsync(int fd)
{
    sys.fsyncs++;
    errno = sys.fsyncerr;
    return errno ? -1 : fsync(fd);
}

template<typename ...T>
static int testfcntl(int fd, int cmd, T ...arg)
{
    #ifdef F_FULLFSYNC
    if (cmd == F_FULLFSYNC) {
        sys.fulls++;
        errno = sys.fullerr;
        return errno ? -1 : fcntl(fd, cmd);
    }
    #endif
    return fcntl(fd, cmd, arg...);
}

static off_t testlseek(int fd, off_t off, int whence)
{
    sys.moves += fd<3 && (off || whence!=SEEK_CUR);
    return lseek(fd, off, whence);
}

#if __linux__
static int testdatasync(int fd)
{
    sys.datasyncs++;
    errno = sys.fsyncerr;
    return errno ? -1 : fdatasync(fd);
}
#  define fdatasync testdatasync
#endif
#define fcntl testfcntl
#define fsync testfsync
#define lseek testlseek
#define main  hostmain              // the program's, which never runs
#include "main_posix.cpp"
#undef main
#undef lseek

#ifdef F_FULLFSYNC
enum { FULL = 1, LASTERRNO = ELAST };
#else
enum { FULL = 0, LASTERRNO = 0 };
#endif

static i32 failures;

static void check(i32 got, i32 want, i32 line, char const *what)
{
    if (got != want) {
        printf("posix_test.cpp:%d: %s: got %d, want %d\n", line, what, got,
               want);
        failures++;
    }
}

#define expect(got, want) check((got), (want), __LINE__, #got)

// A sync on such a system, and how often that was asked in all.
static i32 trysync(iz h, b32 dataonly, i32 fsyncerr, i32 fullerr)
{
    sys = {};
    sys.fsyncerr = fsyncerr;
    sys.fullerr  = fullerr;
    return os_sync(0, h, dataonly);
}

// Append at an offset, which leaves the position, to a file open as h, a
// second time as fd. A stream (below 3) shares its position with others,
// who never see it move.
static void testappend(Os *os, Arena a, i32 fd, i32 h)
{
    u8  text[] = "abcdef";
    Iov v[]    = {{text, 1}, {text+1, 2}, {text+3, 3}};
    expect(ftruncate(fd, 0) || lseek(h, 0, SEEK_SET), 0);
    expect(os_setflags(os, h, OS_APPEND), 0);
    expect(os_write(os, a, h, v, 1, -2).n==1 && lseek(h, 0, SEEK_CUR)==1, 1);
    expect(pwrite(fd, "12", 2, 1)==2, 1);
    sys = {};
    expect(os_write(os, a, h, v, 3, -3).n==6, 1);
    expect(sys.moves, 0);
    expect(lseek(h, 0, SEEK_CUR)==1, 1);
    char got[16];
    expect(pread(fd, got, sizeof(got), 0)==9, 1);
    expect(__builtin_memcmp(got, "a12abcdef", 9), 0);
    expect(os_setflags(os, h, 0), 0);
}

int main()
{
    char const *name = "wasi-posix.tmp";
    i32 file  = open(name, O_RDWR|O_CREAT|O_TRUNC, 0600);
    i32 again = open(name, O_RDWR);
    unlink(name);
    expect(file>2 && again>2, 1);

    static Os   os;
    static byte mem[1<<12];
    Arena       a  = {mem, mem+countof(mem)};
    i32         in = dup(0);
    testappend(&os, a, file, again);
    expect(dup2(again, 0), 0);      // not stdout, for what fails
    testappend(&os, a, file, 0);
    expect(dup2(in, 0), 0);
    expect(write(file, "x", 1)==1, 1);

    // By fsync, and on macOS out of the drive's cache as well. There, for
    // the data alone it's the same
    expect(trysync(file, 0, 0, 0), 0);
    expect(sys.fsyncs, 1);
    expect(sys.fulls, FULL);
    expect(trysync(file, 1, 0, 0), 0);
    expect(sys.fsyncs + sys.datasyncs, 1);
    expect(sys.fulls, FULL);

    // What fsync says stands
    expect(trysync(file, 0, EIO, 0), E_IO);
    expect(trysync(file, 1, ENOSPC, 0), E_NOSPC);
    expect(sys.fulls, 0);
    i32 ends[2];
    expect(pipe(ends), 0);
    expect(trysync(ends[1], 0, 0, 0), E_INVAL);

    // A drive that can't be asked is no error: not every file system has the
    // call, or on a volume that is read-only. A drive that fails is one, and
    // that may be any other errno: ETIMEDOUT, EBUSY, ENOSPC, EDEVERR...
    i32 refusals[] = {EACCES, EINVAL, ENODEV, ENOSYS, ENOTSUP, ENOTTY,
                      EOPNOTSUPP, EROFS};
    for (i32 err = 1; err <= LASTERRNO; err++) {
        i32 want = wasierr(err);
        for (iz i = 0; i < countof(refusals); i++) {
            want = err==refusals[i] ? 0 : want;
        }
        expect(trysync(file, 0, 0, err), want);
        expect(trysync(file, 1, 0, err), want);
    }

    puts(failures ? "failed" : "ok");
    return !!failures;
}
