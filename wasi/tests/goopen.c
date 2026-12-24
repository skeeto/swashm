// goopen.c: read "file" and "dir/" in argv[1], which may be read-only,
// opened as Go opens them, and create a file beneath that "dir/"
#include "check.h"
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <wasi/api.h>

// path_open as Go calls it for O_RDONLY, or for O_RDWR|O_CREATE|O_TRUNC.
// FD_FILESTAT_SET_SIZE is among the rights: it's PATH_FILESTAT_SET_SIZE
// that Go leaves out of the first.
static int goopen(int dir, char const *path, int create)
{
    __wasi_oflags_t oflags = create ? __WASI_OFLAGS_CREAT |
                                      __WASI_OFLAGS_TRUNC : 0;
    __wasi_rights_t all    = 0x0fffffff;    // but the sockets'
    __wasi_rights_t write  = __WASI_RIGHTS_FD_DATASYNC |
                             __WASI_RIGHTS_FD_WRITE |
                             __WASI_RIGHTS_FD_ALLOCATE |
                             __WASI_RIGHTS_PATH_FILESTAT_SET_SIZE;
    __wasi_fd_t     fd     = 0;
    errno = __wasi_path_open(dir, __WASI_LOOKUPFLAGS_SYMLINK_FOLLOW, path,
                             oflags, create ? all : all&~write, all, 0, &fd);
    return errno ? -1 : (int)fd;
}

int main(int argc, char **argv)
{
    CHECK(argc == 2);
    int dir = open(argv[1], O_RDONLY|O_DIRECTORY);
    CHECK(dir >= 0);

    char buf[16];
    int  fd = goopen(dir, "file", 0);
    CHECK(fd>=0 && read(fd, buf, sizeof(buf))==5);
    CHECK(ftruncate(fd, 0) < 0);
    close(fd);

    struct stat st;
    int sub = goopen(dir, "dir", 0);
    CHECK(sub>=0 && !fstat(sub, &st) && S_ISDIR(st.st_mode));

    // os.Root.Create, on a new file and on the same again
    int ro = !strcmp(argv[1], "/ro");
    for (int i = 0; i < 2; i++) {
        fd = goopen(sub, "made", 1);
        CHECK(ro ? fd<0 && errno==EROFS : fd>=0);
        CHECK(ro || (!fstat(fd, &st) && !st.st_size));
        CHECK(ro || write(fd, "data", 4)==4);
        close(fd);
    }
    close(sub);

    puts("ok");
    return 0;
}
