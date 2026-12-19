// time.c: clocks, sleeps, poll timeouts and random bytes
#include "check.h"
#include <poll.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static long long now(clockid_t c)
{
    struct timespec ts;
    CHECK(!clock_gettime(c, &ts));
    return ts.tv_sec*1000000000LL + ts.tv_nsec;
}

int main(void)
{
    CHECK(now(CLOCK_REALTIME) > 1700000000LL*1000000000);
    long long t0 = now(CLOCK_MONOTONIC);
    struct timespec ts = {0, 20000000};
    CHECK(!nanosleep(&ts, 0));
    long long t1 = now(CLOCK_MONOTONIC);
    CHECK(t1-t0 >= 20000000);
    CHECK(poll(0, 0, 30) == 0);
    long long t2 = now(CLOCK_MONOTONIC);
    CHECK(t2-t1 >= 30000000);
    struct timespec res;
    CHECK(!clock_getres(CLOCK_MONOTONIC, &res));
    CHECK(res.tv_sec==0 && res.tv_nsec>0);

    // stdout is ready to write
    struct pollfd p = {1, POLLOUT, 0};
    CHECK(poll(&p, 1, 1000)==1 && p.revents&POLLOUT);

    unsigned char a[64], b[64];
    CHECK(!getentropy(a, sizeof(a)) && !getentropy(b, sizeof(b)));
    CHECK(memcmp(a, b, sizeof(a)));
    puts("ok");
    return 0;
}
