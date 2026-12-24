// poll.c: poll_oneoff with very many subscriptions, all on one file
//
//   poll most          more than the host has memory for, which must not
//                      be its end: an error, or as many events
//   poll fuel          a million, for poll-fuel.json, whose fuel is short
//                      of them
#include "check.h"
#include <fcntl.h>
#include <string.h>
#include <wasi/api.h>

enum { MOST = 300000, SOME = 10000 };
static __wasi_subscription_t subs[MOST];
static __wasi_event_t        events[MOST];

int main(int argc, char **argv)
{
    CHECK(argc == 2);
    int fd = open("file", O_RDONLY);
    CHECK(fd >= 0);
    __wasi_size_t n = strcmp(argv[1], "fuel") ? MOST : SOME;
    for (__wasi_size_t i = 0; i < n; i++) {
        subs[i].u.tag = __WASI_EVENTTYPE_FD_READ;
        subs[i].u.u.fd_read.file_descriptor = fd;
    }
    for (int i = 0; i < (n==MOST ? 1 : 100); i++) {
        __wasi_size_t  got = 0;
        __wasi_errno_t e   = __wasi_poll_oneoff(subs, events, n, &got);
        CHECK(e ? n==MOST && e==__WASI_ERRNO_NOMEM : got>0 && got<=n);
    }
    puts("ok");
    return 0;
}
