// goopen.c: read "file" and "dir/" in argv[1], which may be read-only,
// opened as Go opens them
#include "check.h"
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <wasi/api.h>

// path_open as Go calls it for O_RDONLY. FD_FILESTAT_SET_SIZE is among the
// rights: it's PATH_FILESTAT_SET_SIZE that Go leaves out.
static int goopen(int dir, char const *path)
{
    __wasi_rights_t all    = 0x0fffffff;    // but the sockets'
    __wasi_rights_t rights = all & ~(__WASI_RIGHTS_FD_DATASYNC |
                                     __WASI_RIGHTS_FD_WRITE |
                                     __WASI_RIGHTS_FD_ALLOCATE |
                                     __WASI_RIGHTS_PATH_FILESTAT_SET_SIZE);
    __wasi_fd_t     fd     = 0;
    int e = __wasi_path_open(dir, __WASI_LOOKUPFLAGS_SYMLINK_FOLLOW, path, 0,
                             rights, all, 0, &fd);
    return e ? -1 : (int)fd;
}

int main(int argc, char **argv)
{
    CHECK(argc == 2);
    int dir = open(argv[1], O_RDONLY|O_DIRECTORY);
    CHECK(dir >= 0);

    char buf[16];
    int  fd = goopen(dir, "file");
    CHECK(fd>=0 && read(fd, buf, sizeof(buf))==5);
    CHECK(ftruncate(fd, 0) < 0);
    close(fd);

    struct stat st;
    fd = goopen(dir, "dir");
    CHECK(fd>=0 && !fstat(fd, &st) && S_ISDIR(st.st_mode));
    close(fd);

    puts("ok");
    return 0;
}
