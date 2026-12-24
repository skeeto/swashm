// pipe.c: standard input as a pipe from another run of this program,
// which goes on once this one has made the file "got"
//
//   pipe send   write "head", wait for the file, then write "tail"
//   pipe read   read "head" as soon as it comes, though it fills the
//               first of two buffers
#include "check.h"
#include <fcntl.h>
#include <string.h>
#include <sys/uio.h>
#include <time.h>
#include <unistd.h>

static void got(void)
{
    int fd = open("got", O_CREAT|O_WRONLY|O_EXCL, 0666);
    CHECK(fd >= 0);
    close(fd);
}

// Half a minute at most: a run that waits for "tail" gets it then.
static void waitgot(void)
{
    struct timespec ts = {0, 10000000};
    for (int i = 0; i<3000 && access("got", F_OK); i++) {
        nanosleep(&ts, 0);
    }
}

int main(int argc, char **argv)
{
    CHECK(argc == 2);
    if (!strcmp(argv[1], "send")) {
        CHECK(write(1, "head", 4) == 4);
        waitgot();
        CHECK(write(1, "tail", 4) == 4);
        return 0;
    }

    char a[4], b[64];
    struct iovec v[2] = {{a, sizeof(a)}, {b, sizeof(b)}};
    CHECK(readv(0, v, 2)==4 && !memcmp(a, "head", 4));
    got();
    CHECK(readv(0, v, 2)==4 && !memcmp(a, "tail", 4));
    CHECK(readv(0, v, 2) == 0);
    puts("ok");
    return 0;
}
