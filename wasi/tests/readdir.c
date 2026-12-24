// readdir.c: list directories, by cookies too
//
//   readdir fuel       go back and forth over a million entries, for
//                      readdir-fuel.json, whose fuel is short of them
#include "check.h"
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <wasi/api.h>

enum { N = 1000 };

// Make a directory of N files, and open it.
static int make(char const *path)
{
    CHECK(!mkdir(path, 0777));
    int d = open(path, O_RDONLY|O_DIRECTORY);
    CHECK(d >= 0);
    for (int i = 0; i < N; i++) {
        char name[] = {(char)('0' + i/100), (char)('0' + i/10%10),
                       (char)('0' + i%10), 0};
        int fd = openat(d, name, O_CREAT|O_WRONLY, 0666);
        CHECK(fd >= 0);
        close(fd);
    }
    return d;
}

static void fuel(void)
{
    int d = make("d");
    for (int i = 0; i < 2000; i++) {
        uint8_t            buf[24];
        __wasi_size_t      len    = 0;
        __wasi_dircookie_t cookie = i%2 ? 2 : N+1;  // the first, the last
        CHECK(!__wasi_fd_readdir(d, buf, sizeof(buf), cookie, &len));
        CHECK(len == sizeof(buf));
    }
}

int main(int argc, char **argv)
{
    CHECK(argc == 2);
    if (!strcmp(argv[1], "fuel")) {
        fuel();
    } else {
        CHECK(!"a command");
    }
    puts("ok");
    return 0;
}
