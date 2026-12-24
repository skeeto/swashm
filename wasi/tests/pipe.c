// pipe.c: standard input as a pipe from another run of this program,
// which goes on once this one has made the file "got"
//
//   pipe send   write "head", wait for the file, then write "tail"
//   pipe read   read "head" as soon as it comes, though it fills the
//               first of two buffers, and nothing at an offset
//   pipe poll   wait for more after "head" with 100,000 subscriptions,
//               until a deadline, on next to no CPU time
#include "check.h"
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/uio.h>
#include <time.h>
#include <unistd.h>
#include <wasi/api.h>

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

static long long now(__wasi_clockid_t id)
{
    __wasi_timestamp_t t;
    CHECK(!__wasi_clock_time_get(id, 1, &t));
    return (long long)t;
}

// Wait to read standard input, that many times over, for ns at most. The
// number of events, the clock's included.
static int waitread(int n, long long ns)
{
    static __wasi_subscription_t subs[100001];
    static __wasi_event_t        events[100001];
    for (int i = 0; i < n; i++) {
        subs[i].u.tag = __WASI_EVENTTYPE_FD_READ;
        subs[i].u.u.fd_read.file_descriptor = 0;
    }
    subs[n].u.tag = __WASI_EVENTTYPE_CLOCK;
    subs[n].u.u.clock.id = __WASI_CLOCKID_MONOTONIC;
    subs[n].u.u.clock.timeout = (__wasi_timestamp_t)ns;
    __wasi_size_t r = 0;
    CHECK(!__wasi_poll_oneoff(subs, events, (__wasi_size_t)n+1, &r));
    return (int)r;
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
    if (!strcmp(argv[1], "poll")) {
        CHECK(read(0, a, 4) == 4);
        int       n    = 100000;
        long long ns   = 500000000;
        long long wall = now(__WASI_CLOCKID_MONOTONIC);
        long long cpu  = now(__WASI_CLOCKID_PROCESS_CPUTIME_ID);
        CHECK(waitread(n, ns) == 1);
        wall = now(__WASI_CLOCKID_MONOTONIC) - wall;
        cpu  = now(__WASI_CLOCKID_PROCESS_CPUTIME_ID) - cpu;
        CHECK(wall>=ns && cpu<ns/3);
        got();
        CHECK(waitread(n, 100*ns) == n);
        puts("ok");
        return 0;
    }

    CHECK(pread(0, a, 1, 0)<0 && errno==ESPIPE);
    CHECK(pwrite(1, "x", 1, 0)<0 && errno==ESPIPE);
    struct iovec v[2] = {{a, sizeof(a)}, {b, sizeof(b)}};
    CHECK(readv(0, v, 2)==4 && !memcmp(a, "head", 4));
    got();
    CHECK(readv(0, v, 2)==4 && !memcmp(a, "tail", 4));
    CHECK(readv(0, v, 2) == 0);
    puts("ok");
    return 0;
}
