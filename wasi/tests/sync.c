// sync.c: fsync takes a descriptor open only for reading, a directory's
// too, which wasmtime refuses (EBADF)
//
//   sync         all kinds of them
//   sync flush   and it writes out what came through another, by the same
//                mount and by a read-only one of the same directory
#include "check.h"
#include <fcntl.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static int synced(char const *path, int flags)
{
    int fd = open(path, flags);
    CHECK(fd >= 0);
    int r = fsync(fd);
    close(fd);
    return !r;
}

static long long now(void)
{
    struct timespec ts;
    CHECK(!clock_gettime(CLOCK_MONOTONIC, &ts));
    return ts.tv_sec*1000000000LL + ts.tv_nsec;
}

// Write 32 MiB, sync a descriptor that only reads, then the writer. If
// the first sync did its work, the second has little left and takes less
// time. One try in three is enough: the disk may be busy with others.
static int flushes(char const *path)
{
    static char buf[1<<20];
    int w = open("big", O_CREAT|O_WRONLY|O_EXCL, 0666);
    int r = open(path, O_RDONLY);
    CHECK(w>=0 && r>=0);
    int ok = 0;
    for (int i = 0; !ok && i<3; i++) {
        for (int k = 0; k < 32; k++) {
            CHECK(pwrite(w, buf, sizeof(buf), (off_t)k<<20) == sizeof(buf));
        }
        long long t0 = now();
        CHECK(!fsync(r));
        long long t1 = now();
        CHECK(!fsync(w));
        long long t2 = now();
        ok = t1-t0 > t2-t1;
    }
    close(w);
    close(r);
    CHECK(!unlink("big"));
    return ok;
}

int main(int argc, char **argv)
{
    if (argc>1 && !strcmp(argv[1], "flush")) {
        CHECK(flushes("big"));
        CHECK(flushes("/ro/big"));
        puts("ok");
        return 0;
    }

    int fd = open("file", O_WRONLY);
    CHECK(fd>=0 && write(fd, "more", 4)==4);
    CHECK(!fsync(fd) && !fdatasync(fd));
    CHECK(synced("file", O_RDONLY));
    CHECK(synced("dir", O_RDONLY|O_DIRECTORY));
    CHECK(synced("/", O_RDONLY|O_DIRECTORY));

    // Removed, but still open
    int ro = open("file", O_RDONLY);
    CHECK(ro>=0 && !unlink("file") && !fsync(ro) && !fsync(fd));

    CHECK(synced("/ro/file", O_RDONLY));
    CHECK(synced("/ro/dir", O_RDONLY|O_DIRECTORY));
    puts("ok");
    return 0;
}
