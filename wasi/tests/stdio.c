// stdio.c: the standard streams' flags in use, for wasi-stdio, which has
// the streams' other ends (wasi/stdio_test.cpp)
//
//   stdio flags [a]    read and set the flags of 0-2, which came with
//                      APPEND set if a, and leave both on
//   stdio write HOW    write "new" after setting flags: n for NONBLOCK
//                      too, as Go does, a for APPEND, s for SYNC, 0 for
//                      none
//   stdio whole        read to the end, then write SIZE bytes at once
//   stdio pread        positioned transfers, which no pipe has
//   stdio empty        nothing to read, but room to write
//   stdio end          read "data" and then the end, twice
//   stdio wrong        read a stream that's open to write, and write one
//                      that's open to read
//   stdio try          read until the end, and write a byte after each try
//   stdio fill         write lines until there's no room, tell stderr how
//                      much went in, and when stdin ends expect no reader
//   stdio flood        write without end
//   stdio wait [h]     say so when there's nothing to read yet, and wait
//                      for it, until the end, a hangup if h
//   stdio many         wait for a descriptor past select's FD_SETSIZE,
//                      alone and beside thousands of others
//   stdio swap N       write N bytes while reading them back
//   stdio copy         copy without touching a flag
//   stdio close HOW    write "new" and close stdin and stdout, then wait
//                      for stderr's end: after NONBLOCK if HOW is n, and by
//                      moving other descriptors there if it's r
//   stdio abort        close all three and trap
//   stdio given        what takes a mount: list and change stdin, a
//                      directory that holds "file", and change stdout, a
//                      file opened to append, but by a write
//
// The streams may be anything, so a failed check only shows in the exit
// status: its line number.
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <unistd.h>
#include <wasi/api.h>
#include <wasi/libc.h>

#define CHECK(c) do if (!(c)) _exit(__LINE__); while (0)

enum { SIZE = 1<<20, LINE = 80 };  // SIZE is more than two streams hold
static char data[SIZE], buf[SIZE];

static int getflags(int fd)
{
    return fcntl(fd, F_GETFL) & (O_APPEND|O_NONBLOCK);
}

static void setflags(int fd, int flags)
{
    CHECK(!fcntl(fd, F_SETFL, flags));
}

int main(int argc, char **argv)
{
    char const *cmd = argc>1 ? argv[1] : "";
    char const *arg = argc>2 ? argv[2] : "";
    ssize_t n;
    if (!strcmp(cmd, "flags")) {
        int both = O_APPEND|O_NONBLOCK;
        int own  = *arg=='a' ? O_APPEND : 0;
        for (int fd = 0; fd < 3; fd++) {
            CHECK(getflags(fd) == own);
            setflags(fd, both);
            CHECK(getflags(fd) == both);
            setflags(fd, 0);
            CHECK(getflags(fd) == own);
            setflags(fd, both);
        }
    } else if (!strcmp(cmd, "write")) {
        for (; *arg; arg++) {
            setflags(1, *arg=='n' ? getflags(1)|O_NONBLOCK :
                        *arg=='a' ? O_APPEND :
                        *arg=='s' ? O_SYNC   : 0);
        }
        CHECK(write(1, "new\n", 4) == 4);
    } else if (!strcmp(cmd, "whole")) {
        setflags(0, O_NONBLOCK);
        setflags(1, O_NONBLOCK);
        CHECK(read(0, buf, SIZE) == 0);
        CHECK(write(1, data, SIZE) == SIZE);
    } else if (!strcmp(cmd, "pread")) {
        setflags(0, O_NONBLOCK);
        setflags(1, O_NONBLOCK);
        CHECK(pread(0, buf, 1, 0)<0 && errno==ESPIPE);
        CHECK(pwrite(1, buf, 1, 0)<0 && errno==ESPIPE);
    } else if (!strcmp(cmd, "empty")) {
        setflags(0, O_NONBLOCK);
        setflags(1, O_NONBLOCK);
        CHECK(read(0, buf, SIZE)<0 && errno==EAGAIN);
        CHECK(write(1, "new\n", 4) == 4);
    } else if (!strcmp(cmd, "end")) {
        setflags(0, O_NONBLOCK);
        CHECK(read(0, buf, SIZE) == 5);
        CHECK(read(0, buf, SIZE) == 0);
        CHECK(read(0, buf, SIZE) == 0);
    } else if (!strcmp(cmd, "wrong")) {
        setflags(0, O_NONBLOCK);
        setflags(1, O_NONBLOCK);
        CHECK(read(0, buf, 1)<0 && errno==EBADF);
        CHECK(write(1, buf, 1)<0 && errno==EBADF);
    } else if (!strcmp(cmd, "try")) {
        setflags(0, O_NONBLOCK);
        do {
            n = read(0, buf, 1);
            CHECK(n>=0 || errno==EAGAIN);
            CHECK(write(1, buf, 1) == 1);
        } while (n);
    } else if (!strcmp(cmd, "fill")) {
        setflags(1, O_NONBLOCK);
        long total = 0;
        for (; (n = write(1, data, LINE)) > 0; total += n) {}
        CHECK(errno == EAGAIN);
        fprintf(stderr, "%ld\n", total);
        CHECK(read(0, buf, 1) == 0);
        CHECK(write(1, data, LINE)<0 && (errno==EPIPE || errno==EIO));
    } else if (!strcmp(cmd, "flood")) {
        setflags(1, O_NONBLOCK);
        memset(data, '\n', SIZE);
        for (;;) {
            struct pollfd p = {.fd = 1, .events = POLLOUT};
            CHECK(poll(&p, 1, -1) == 1);
            CHECK(write(1, data, SIZE)>0 || errno==EAGAIN);
        }
    } else if (!strcmp(cmd, "wait")) {
        struct pollfd p = {.fd = 0, .events = POLLIN};
        setflags(0, O_NONBLOCK);
        CHECK(read(0, buf, SIZE)<0 && errno==EAGAIN);
        CHECK(poll(&p, 1, 10) == 0);
        CHECK(write(1, "wait\n", 5) == 5);
        do {
            CHECK(poll(&p, 1, -1) == 1);
            CHECK((n = read(0, buf, SIZE)) >= 0);
            CHECK(write(1, buf, (size_t)n) == n);
        } while (n);
        CHECK(*arg!='h' || p.revents&POLLHUP);
    } else if (!strcmp(cmd, "many")) {
        struct pollfd p[] = {{.fd = 0, .events = POLLIN},
                             {.fd = 0, .events = POLLIN}};
        for (int fd = 0; fd>=0 && fd<1100;) {   // or as many as it may
            p[1].fd = fd;
            fd = open("/stream", O_RDONLY);
        }
        CHECK(poll(p, 2, -1)==1 && !p[0].revents && p[1].revents==POLLIN);

        // Too many for poll's own arrays: all on stdin, which is quiet, and
        // a clock. It's the first to be ready, then that descriptor is.
        enum { N = 3000 };
        static __wasi_subscription_t subs[N];
        static __wasi_event_t        events[N];
        __wasi_size_t                got = 0;
        for (int i = 0; i < N-1; i++) {
            subs[i].u.tag = __WASI_EVENTTYPE_FD_READ;
        }
        subs[N-1].u.tag             = __WASI_EVENTTYPE_CLOCK;
        subs[N-1].u.u.clock.id      = __WASI_CLOCKID_MONOTONIC;
        subs[N-1].u.u.clock.timeout = 10*1000*1000;
        CHECK(!__wasi_poll_oneoff(subs, events, N, &got));
        CHECK(got==1 && events[0].type==__WASI_EVENTTYPE_CLOCK);
        subs[N-1].u.u.clock.timeout = 600ull*1000*1000*1000;
        subs[N/2].userdata          = 1;
        subs[N/2].u.u.fd_read.file_descriptor = p[1].fd;
        CHECK(!__wasi_poll_oneoff(subs, events, N, &got));
        CHECK(got==1 && events[0].userdata==1 && !events[0].error);
    } else if (!strcmp(cmd, "swap")) {
        int size = atoi(arg);
        setflags(0, O_NONBLOCK);
        setflags(1, O_NONBLOCK);
        for (int i = 0; i < size; i++) {
            data[i] = (char)(i%251);
        }
        for (ssize_t put = 0, got = 0; got < size;) {
            struct pollfd p[] = {{.fd = 0, .events = POLLIN},
                                 {.fd = 1, .events = POLLOUT}};
            CHECK(poll(p, put<size ? 2 : 1, -1) > 0);
            if (put<size && p[1].revents) {
                size_t left = (size_t)(size - put);
                size_t a = left/7, b = left/2;
                struct iovec v[] = {{data+put, a}, {data+put+a, b-a},
                                    {data+put+b, left-b}};
                n = writev(1, v, 3);
                CHECK((n>0 && n<=size-put) || (n<0 && errno==EAGAIN));
                put += n>0 ? n : 0;
            }
            if (p[0].revents) {
                n = read(0, buf, SIZE);
                CHECK(n>0 && n<=size-got && !memcmp(buf, data+got, n));
                got += n;
            }
        }
    } else if (!strcmp(cmd, "copy")) {
        while ((n = read(0, buf, SIZE)) > 0) {
            for (ssize_t off = 0; off < n;) {
                ssize_t c = write(1, buf+off, (size_t)(n - off));
                CHECK(c > 0);
                off += c;
            }
        }
        CHECK(n == 0);
    } else if (!strcmp(cmd, "close")) {
        if (*arg == 'n') {
            setflags(0, O_NONBLOCK);
            setflags(1, O_NONBLOCK);
        }
        CHECK(write(1, "new\n", 4) == 4);
        for (int fd = 0; fd < 2; fd++) {
            int file = *arg=='r' ? open("/", O_RDONLY|O_DIRECTORY) : -1;
            CHECK(file<0 ? !close(fd) : !__wasilibc_fd_renumber(file, fd));
        }
        CHECK(read(2, buf, 1) == 0);
    } else if (!strcmp(cmd, "abort")) {
        CHECK(!close(0) && !close(1) && !close(2));
        for (int i = 0; i < 4; i++) {
            CHECK(open("/", O_RDONLY|O_DIRECTORY) == i+(i>2));
        }
        __builtin_trap();
    } else if (!strcmp(cmd, "given")) {
        struct timespec t[2] = {{1, 0}, {1, 0}};
        struct stat st;
        CHECK(!fstat(0, &st) && S_ISDIR(st.st_mode));
        CHECK(!fdopendir(0));
        CHECK(fstatat(0, "file", &st, 0));
        CHECK(openat(0, "file", O_RDONLY) < 0);
        CHECK(openat(0, "file", O_WRONLY|O_TRUNC) < 0);
        CHECK(openat(0, "new", O_WRONLY|O_CREAT, 0666) < 0);
        CHECK(mkdirat(0, "new", 0777));
        CHECK(symlinkat("file", 0, "new"));
        CHECK(renameat(0, "file", 0, "new"));
        CHECK(unlinkat(0, "file", 0));
        CHECK(futimens(0, t));
        CHECK(futimens(1, t));
        CHECK(ftruncate(1, 0));
        CHECK(posix_fallocate(1, 0, 100));
        CHECK(pwrite(1, "new", 3, 0)<0 && errno==ESPIPE);
        CHECK(write(1, "new\n", 4) == 4);
    } else {
        CHECK(!"a command");
    }
    return 0;
}
