// wasi-posix: swashm-wasi's POSIX layer, called directly, on a system whose
// syncs are counted and can fail, which no guest and no spec can arrange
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
#define main  hostmain              // the program's, which never runs
#include "main_posix.cpp"
#undef main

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

int main()
{
    char const *name = "wasi-posix.tmp";
    i32 file = open(name, O_RDWR|O_CREAT|O_TRUNC, 0600);
    unlink(name);
    expect(file>2 && write(file, "x", 1)==1, 1);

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
