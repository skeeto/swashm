// wasi-stdio: swashm-wasi's standard streams, as other programs share them
//
//   wasi-stdio SWASHM-WASI STDIO.wasm DIR
//
// O_APPEND and O_NONBLOCK belong to a file description, which the shell
// and the programs before, beside and after have too. Whatever the guest
// (tests/stdio.c) sets, they must stay as they were, and the guest must
// get what it set even so. This holds the other end of each stream it's
// given: files, pipes, FIFOs, sockets, terminals and /dev/null. DIR, made
// if there is none, is for the files and FIFOs. Not for Windows, whose
// streams have no such flags.
//
// swashm-wasi opens a pipe, FIFO or terminal again where it can. Some
// tests run a second time with streams it can't open: "sealed" ones, of
// mode 0. (Root can, so for root they are the same test twice.)
//
// This is free and unencumbered software released into the public domain.
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>
#if !__linux__
#  define O_DIRECT 0                // no pipe has a packet mode
#endif

enum Kind {
    REGULAR, APPENDED, PIPE, PACKET, FIFO, SOCKET, SMALL, TERMINAL, DEVTTY,
    RAW, MASTER, DEVNULL, KINDS
};

static char const *const kinds[KINDS] = {
    "a file", "a file opened to append", "a pipe", "a pipe in packet mode",
    "a FIFO", "a socket", "a socket with little room", "a terminal",
    "/dev/tty", "a raw terminal", "a pty's master", "/dev/null",
};

struct Stream {
    int guest;                      // its end
    int test;                       // the other end, for a file its content
};

static char const *wasi;
static char const *wasm;
static char const *dir;             // mounted at /
static char        path[4096];      // DIR/stream: the last file or FIFO
static char        test[128];       // the one in progress
static bool        sealed;          // make some that nobody can open
static pid_t       guest;
static int         ctty = -1;       // the terminal to be the guest's own
static int         failures;

static void expect(char const *what, long got, long want)
{
    if (got != want) {
        fprintf(stderr, "%s: %s: got %ld, want %ld\n", test, what, got, want);
        failures++;
    }
}

// For the test's own calls: failing is not the guest's fault.
static int must(int r)
{
    if (r < 0) {
        fprintf(stderr, "%s: errno %d in the test itself\n", test, errno);
        exit(2);
    }
    return r;
}

static void ontimeout(int)
{
    (void)!write(2, test, strlen(test));
    (void)!write(2, ": stuck\n", 8);
    kill(guest, SIGKILL);
    _exit(1);
}

static void begin(char const *name, Kind k)
{
    snprintf(test, sizeof(test), "%s on %s%s", name, kinds[k],
             sealed ? ", sealed" : "");
    alarm(60);
}

// A new stream for the guest to read, or to write if out. A file holds
// "old" and is at its start. A terminal doesn't echo.
static Stream newstream(Kind k, int out)
{
    int ends[2] = {-1, -1};         // to read, to write
    switch (k) {
    case REGULAR:
    case APPENDED:
        unlink(path);
        ends[1] = must(open(path, O_RDWR|O_CREAT|O_EXCL, 0600));
        must((int)write(ends[1], "old\n", 4));
        close(ends[1]);
        ends[!out] = must(open(path, O_RDONLY));
        ends[out]  = must(open(path, O_RDWR|(k==APPENDED ? O_APPEND : 0)));
        break;
    case PIPE:
    case PACKET:
        must(pipe(ends));
        must(k==PACKET ? fcntl(ends[1], F_SETFL, O_WRONLY|O_DIRECT) : 0);
        break;
    case FIFO:
        unlink(path);
        must(mkfifo(path, 0600));
        ends[0] = must(open(path, O_RDONLY|O_NONBLOCK));
        ends[1] = must(open(path, O_WRONLY));
        must(fcntl(ends[0], F_SETFL, 0));
        break;
    case SOCKET:
    case SMALL: {
        must(socketpair(AF_UNIX, SOCK_STREAM, 0, ends));
        int size = 300;             // or the least that Linux gives
        must(k==SMALL ? setsockopt(ends[1], SOL_SOCKET, SO_SNDBUF, &size,
                                   sizeof(size)) : 0);
        break;
    }
    case TERMINAL:
    case DEVTTY:
    case RAW:
    case MASTER: {
        int master = must(posix_openpt(O_RDWR|O_NOCTTY));
        must(grantpt(master));
        must(unlockpt(master));
        int slave = must(open(ptsname(master), O_RDWR|O_NOCTTY));
        struct termios t;
        must(tcgetattr(slave, &t));
        t.c_lflag &= ~(tcflag_t)ECHO;
        if (k==RAW || k==MASTER) {
            cfmakeraw(&t);
        }
        must(tcsetattr(slave, TCSANOW, &t));
        ends[out]  = k==MASTER ? master : slave;
        ends[!out] = k==MASTER ? slave : master;
        ctty       = k==DEVTTY ? slave : ctty;
        break;
    }
    default:
        ends[0] = must(open("/dev/null", O_RDWR));
        ends[1] = must(open("/dev/null", O_RDWR));
    }
    must(fcntl(ends[0], F_SETFD, FD_CLOEXEC));
    must(fcntl(ends[1], F_SETFD, FD_CLOEXEC));
    // Only what was made here: /dev/null and /dev/ptmx are everybody's, and
    // root could. A pipe on macOS has no mode, nor a name to open it by.
    if (sealed && (k==PIPE || k==FIFO || k==TERMINAL || k==RAW)) {
        fchmod(ends[out], 0);
    }
    Stream r = {ends[out], ends[!out]};
    return r;
}

static void closestream(Stream s)
{
    close(s.guest);
    close(s.test);
}

static void start(int in, int out, int err, char const *cmd, char const *arg)
{
    guest = must(fork());
    if (!guest) {
        if (ctty >= 0) {
            if (setsid()<0 || ioctl(ctty, TIOCSCTTY, 0) ||
                dup2(open("/dev/tty", O_RDWR), ctty)<0) {
                _exit(126);
            }
        }
        dup2(in, 0);
        dup2(out, 1);
        dup2(err, 2);
        char mount[4096];
        snprintf(mount, sizeof(mount), "%s::/", dir);
        execl(wasi, wasi, "-r", mount, wasm, cmd, arg, (char *)0);
        _exit(127);
    }
    ctty = -1;
}

static void finish(int want)
{
    int status = 0;
    must(waitpid(guest, &status, 0));
    expect("exit status (a line of stdio.c)",
           WIFEXITED(status) ? WEXITSTATUS(status) : -WTERMSIG(status), want);
}

static void expecttext(char const *got, char const *want)
{
    if (strcmp(got, want)) {
        fprintf(stderr, "%s: got \"%s\", want \"%s\"\n", test, got, want);
        failures++;
    }
}

// Read what the guest wrote, until it's all there or no more comes.
static void expectoutput(int fd, char const *want)
{
    char got[64] = {};
    for (size_t len = 0; len<sizeof(got)-1 && !strstr(got, want);) {
        ssize_t n = read(fd, got+len, sizeof(got)-1-len);
        if (n <= 0) {
            break;
        }
        len += (size_t)n;
    }
    expecttext(got, want);
}

// Read text among zeros, up to want, to the end if there's no want, or
// until nothing more came for 5 s. Whether that was the end.
static bool collect(int fd, char const *want, char (&got)[64])
{
    memset(got, 0, sizeof(got));
    size_t len = 0;
    while (!want || !strstr(got, want)) {
        struct timeval max = {5, 0};
        fd_set         set;         // poll on macOS misses a FIFO's end
        FD_ZERO(&set);
        FD_SET(fd, &set);
        if (select(fd+1, &set, 0, 0, &max) != 1) {
            break;
        }
        static char buf[1<<16];
        ssize_t n = read(fd, buf, sizeof(buf));
        if (n <= 0) {
            return true;
        }
        for (ssize_t i = 0; i < n; i++) {
            if (buf[i] && len<sizeof(got)-1) {
                got[len++] = buf[i];
            }
        }
    }
    return false;
}

// A guest that failed reads no more.
static void put(int fd, char const *s)
{
    (void)!write(fd, s, strlen(s));
}

// The flags read back as set, and nobody else sees them.
static void testflags(Kind k)
{
    begin("flags", k);
    Stream s[3];
    int    before[3];
    for (int i = 0; i < 3; i++) {
        s[i]      = newstream(k, !!i);
        before[i] = must(fcntl(s[i].guest, F_GETFL));
    }
    start(s[0].guest, s[1].guest, s[2].guest, "flags", k==APPENDED ? "a" : "");
    finish(0);
    for (int i = 0; i < 3; i++) {
        expect("the shell's flags", fcntl(s[i].guest, F_GETFL), before[i]);
        closestream(s[i]);
    }
}

static void testwrite(Kind k, char const *how, char const *want)
{
    begin("write", k);
    Stream s = newstream(k, 1);
    start(0, s.guest, 2, "write", how);
    finish(0);
    expectoutput(s.test, want);
    closestream(s);
}

static void testwhole(Kind k)
{
    begin("whole", k);
    Stream in  = newstream(k, 0);
    Stream out = newstream(k, 1);
    must((int)lseek(in.guest, 0, SEEK_END));
    start(in.guest, out.guest, 2, "whole", "");
    finish(0);
    closestream(in);
    closestream(out);
}

static void testpread(Kind k)
{
    begin("pread", k);
    Stream in  = newstream(k, 0);
    Stream out = newstream(k, 1);
    start(in.guest, out.guest, 2, "pread", "");
    finish(0);
    closestream(in);
    closestream(out);
}

// A file in /proc is regular by its type, but Linux can't sync it. That
// mustn't fail a synchronous write, which worked. Only the process itself
// may write to this one.
static void testproc()
{
    #if __linux__
    begin("proc", REGULAR);
    guest = must(fork());
    if (!guest) {
        dup2(open("/proc/self/comm", O_RDWR), 1);
        execl(wasi, wasi, wasm, "write", "s", (char *)0);
        _exit(127);
    }
    finish(0);
    #endif
}

// One stream as stdin and stdout. The guest leads a session on /dev/tty,
// so its exit waits until what it wrote there is read.
static void testempty(Kind k, char const *want)
{
    begin("empty", k);
    Stream s = newstream(k, 1);
    start(s.guest, s.guest, 2, "empty", "");
    expectoutput(s.test, want);
    finish(0);
    closestream(s);
}

// The writer is gone before the guest reads.
static void testend(Kind k)
{
    begin("end", k);
    Stream in = newstream(k, 0);
    put(in.test, "data\n");
    close(in.test);
    start(in.guest, 1, 2, "end", "");
    finish(0);
    close(in.guest);
}

// The guest's streams are open the other way around. A read or write must
// fail at once, not ask to be tried again forever.
static void testwrong(Kind k)
{
    begin("wrong", k);
    Stream in  = newstream(k, 1);
    Stream out = newstream(k, 0);
    start(in.guest, out.guest, 2, "wrong", "");
    finish(0);
    closestream(in);
    closestream(out);
}

// Another FIFO has the name of the guest's, and a writer waits there for a
// reader. The guest must not open it: that would let the writer through.
static void testreplaced()
{
    begin("replaced", FIFO);
    Stream in = newstream(FIFO, 0);
    Stream up = newstream(PIPE, 0);
    unlink(path);
    must(mkfifo(path, 0600));
    pid_t writer = must(fork());
    if (!writer) {
        closestream(in);
        put(up.test, "up");
        signal(SIGALRM, SIG_DFL);
        alarm(60);
        _exit(open(path, O_WRONLY) < 0);
    }
    expectoutput(up.guest, "up");
    usleep(50000);                  // and now it waits
    put(in.test, "data\n");
    close(in.test);
    start(in.guest, 1, 2, "end", "");
    finish(0);
    close(in.guest);
    usleep(50000);                  // if it was let through, it's gone
    expect("writers let through", waitpid(writer, 0, WNOHANG)>0, 0);
    kill(writer, SIGKILL);
    waitpid(writer, 0, 0);
    closestream(up);
}

// This takes the input in the moment that it came, as another reader might.
// The guest may have seen it, but must not wait for more.
static void teststeal()
{
    begin("steal", SOCKET);
    Stream in  = newstream(SOCKET, 0);
    Stream out = newstream(PIPE, 1);
    start(in.guest, out.guest, 2, "try", "");
    close(out.guest);
    static char buf[1<<16];
    for (int i = 0; i < 200; i++) {
        put(in.test, "x");
        (void)!recv(in.guest, buf, 1, MSG_DONTWAIT);
        // First what it wrote until now, then what it wrote since
        (void)!read(out.test, buf, sizeof(buf));
        (void)!read(out.test, buf, sizeof(buf));
    }
    close(in.test);
    while (read(out.test, buf, sizeof(buf)) > 0) {}
    finish(0);
    close(in.guest);
    close(out.test);
}

// The guest must get as much into a stream that nobody reads as a native
// program does, but for a few bytes, and must notice when the reader goes.
static void testfill(Kind k, long few)
{
    begin("fill", k);
    Stream s = newstream(k, 1);
    must(fcntl(s.guest, F_SETFL, fcntl(s.guest, F_GETFL)|O_NONBLOCK));
    char line[80] = {};
    long most     = 0;
    for (ssize_t n; (n = write(s.guest, line, sizeof(line))) > 0; most += n) {}
    closestream(s);

    Stream in  = newstream(PIPE, 0);
    Stream out = newstream(k, 1);
    Stream err = newstream(PIPE, 1);
    start(in.guest, out.guest, err.guest, "fill", "");
    close(out.guest);
    close(err.guest);
    must((int)read(err.test, line, sizeof(line)-1));
    long total = atol(line);
    if (labs(total-most) > few) {
        expect("bytes until it's full", total, most);
    }
    close(out.test);
    close(in.test);
    finish(0);
    close(in.guest);
    close(err.test);
}

// The guest writes on and on, and nobody reads. Ctrl-C must end it, even
// if it waits in the write.
static void testinterrupt(Kind k)
{
    begin("SIGINT", k);
    Stream out = newstream(k, 1);
    Stream err = newstream(DEVNULL, 1);
    start(0, out.guest, err.guest, "flood", "");
    struct pollfd p = {out.test, POLLIN, 0};
    must(poll(&p, 1, -1));          // it runs
    usleep(50000);                  // and most likely filled the stream
    kill(guest, SIGINT);
    finish(130);
    closestream(out);
    closestream(err);
}

static void testwait(Kind k)
{
    begin("wait", k);
    Stream in  = newstream(k, 0);
    Stream out = newstream(PIPE, 1);
    start(in.guest, out.guest, 2, "wait", k==PIPE || k==SOCKET ? "h" : "");
    close(out.guest);
    expectoutput(out.test, "wait\n");
    put(in.test, "data\n");
    expectoutput(out.test, "data\n");
    if (k==TERMINAL || k==DEVTTY) {
        put(in.test, "\4");         // ^D
        finish(0);
        close(in.test);
    } else {
        close(in.test);
        finish(0);
    }
    close(out.test);
    close(in.guest);
}

static void testmany()
{
    begin("many", PIPE);
    Stream file = newstream(REGULAR, 0);    // which it opens by name
    Stream in   = newstream(PIPE, 0);
    start(in.guest, 1, 2, "many", "");
    finish(0);
    closestream(file);
    closestream(in);
}

// The guest writes more than both streams hold, and this echoes it a bit
// at a time, reading no more until the echo is out: a guest that waits
// for room to write waits forever. A pty's master holds little, and on
// macOS it gets one byte at a time.
static void testswap(Kind k)
{
    begin("swap", k);
    Stream in  = newstream(k, 0);
    Stream out = newstream(k, 1);
    start(in.guest, out.guest, 2, "swap", k==MASTER ? "65536" : "1048576");
    close(in.guest);
    close(out.guest);
    char    buf[100];
    ssize_t n;
    while ((n = read(out.test, buf, sizeof(buf))) > 0) {
        for (ssize_t off = 0; off < n;) {
            ssize_t c = write(in.test, buf+off, (size_t)(n - off));
            if (c <= 0) {
                break;
            }
            off += c;
        }
    }
    finish(0);
    close(in.test);
    close(out.test);
}

// Streams that somebody else made non-blocking. The guest didn't, so it
// waits for input, and then for room, and for the end.
static void testcopy(Kind k)
{
    begin("copy", k);
    Stream in  = newstream(k, 0);
    Stream out = newstream(k, 1);
    must(fcntl(in.guest, F_SETFL, O_NONBLOCK));
    must(fcntl(out.guest, F_SETFL, O_NONBLOCK));
    start(in.guest, out.guest, 2, "copy", "");
    close(in.guest);
    close(out.guest);
    static char buf[1<<18];
    for (int i = 0; i < 3; i++) {
        usleep(20000);              // it's reading by now, or passes anyway
        put(in.test, "data\n");
        expectoutput(out.test, "data\n");
    }
    must(fcntl(in.test, F_SETFL, O_NONBLOCK));
    long sent = 0;                  // until both are full
    for (ssize_t n; (n = write(in.test, buf, sizeof(buf))) > 0; sent += n) {
        usleep(1000);
    }
    long got = 0;
    for (ssize_t n; got<sent && (n = read(out.test, buf, sizeof(buf))) > 0;) {
        got += n;
    }
    expect("bytes copied", got, sent);
    usleep(20000);                  // it's reading again
    close(in.test);
    finish(0);
    close(out.test);
}

// The guest closes its stdin and stdout and goes on. Whoever has their
// other ends must notice at once, as if a native program had.
static void testclose(Kind k, char const *how)
{
    begin("close", k);
    Stream in  = newstream(k, 0);
    Stream out = newstream(k, 1);
    Stream err = newstream(SOCKET, 1);      // it waits for this one to end
    start(in.guest, out.guest, err.guest, "close", how);
    close(in.guest);
    close(out.guest);
    close(err.guest);
    char got[64];
    expect("stdout's end seen", collect(out.test, 0, got), 1);
    if (k != TERMINAL) {            // macOS drops what's unread at the last
        expecttext(got, "new\n");   // close, and it takes input for others
        expect("stdin's", write(in.test, "x", 1)<0 && errno==EPIPE, 1);
    }
    close(err.test);
    finish(0);
    close(in.test);
    close(out.test);
}

// The guest closes everything, opens files, and traps. swashm-wasi must say
// so on its stderr, and not in one of those files.
static void testabort()
{
    begin("abort", PIPE);
    Stream err = newstream(PIPE, 1);
    start(0, 1, err.guest, "abort", "");
    close(err.guest);
    char buf[13] = {};
    (void)!read(err.test, buf, 12);
    expect("a message", strcmp(buf, "swashm-wasi:"), 0);
    char rest[1<<10];
    while (read(err.test, rest, sizeof(rest)) > 0) {}
    finish(134);
    close(err.test);
}

// A stderr that somebody else made non-blocking, and that has no room yet.
// What swashm-wasi itself has to say must still get through.
static void testmessage(Kind k)
{
    begin("message", k);
    Stream err = newstream(k, 1);
    must(fcntl(err.guest, F_SETFL, fcntl(err.guest, F_GETFL)|O_NONBLOCK));
    static char buf[1<<16];
    for (size_t n = sizeof(buf); n; n /= 2) {
        while (write(err.guest, buf, n) > 0) {}
    }
    char const *program = wasm;
    wasm = "/nonesuch";
    start(0, 1, err.guest, "", "");
    wasm = program;
    usleep(50000);                  // most likely it's stuck by now
    char        got[64];
    char const *want = "swashm-wasi: cannot read /nonesuch\n";
    collect(err.test, want, got);
    expecttext(got, want);
    finish(125);
    closestream(err);               // not before: see testclose
}

// A guest without a mount there can't list or change a directory that it
// has for its stdin, nor what a file held that it's to append to.
static void testgiven()
{
    begin("given", APPENDED);
    char given[4096], file[4096], other[4096];
    snprintf(given, sizeof(given), "%s/given", dir);
    snprintf(file, sizeof(file), "%s/given/file", dir);
    snprintf(other, sizeof(other), "%s/given/new", dir);
    unlink(file);
    remove(other);                  // an earlier run's, that failed
    rmdir(given);
    must(mkdir(given, 0700));
    int old = must(open(file, O_WRONLY|O_CREAT|O_EXCL, 0600));
    put(old, "old");
    close(old);

    int    in  = must(open(given, O_RDONLY));
    Stream out = newstream(APPENDED, 1);
    start(in, out.guest, 2, "given", "");
    finish(0);
    expectoutput(out.test, "old\nnew\n");
    struct stat st;
    expect("the file's time kept", !fstat(out.guest, &st) && st.st_mtime!=1,
           1);
    expect("the directory's", !fstat(in, &st) && st.st_mtime!=1, 1);
    expect("its file's size", stat(file, &st) ? -1 : (long)st.st_size, 3);
    expect("nothing made there", access(other, F_OK), -1);
    close(in);
    closestream(out);
}

int main(int argc, char **argv)
{
    if (argc != 4) {
        fprintf(stderr, "usage: wasi-stdio SWASHM-WASI STDIO.wasm DIR\n");
        return 2;
    }
    wasi = argv[1];
    wasm = argv[2];
    dir  = argv[3];
    mkdir(dir, 0700);
    snprintf(path, sizeof(path), "%s/stream", dir);
    signal(SIGPIPE, SIG_IGN);
    signal(SIGALRM, ontimeout);

    for (int k = 0; k < KINDS; k++) {
        testflags((Kind)k);
    }

    testwrite(REGULAR,  "",   "new\n");
    testwrite(REGULAR,  "n",  "new\n");
    testwrite(REGULAR,  "a",  "old\nnew\n");
    testwrite(REGULAR,  "an", "old\nnew\n");
    testwrite(REGULAR,  "a0", "new\n");
    testwrite(APPENDED, "",   "old\nnew\n");
    testwrite(APPENDED, "n",  "old\nnew\n");
    testwrite(APPENDED, "0",  "old\nnew\n");
    testwrite(PIPE,     "na", "new\n");
    testwrite(REGULAR,  "s",  "new\n");
    testwrite(PIPE,     "s",  "new\n");
    testwrite(TERMINAL, "s",  "new\r\n");
    testproc();

    testwhole(REGULAR);
    testwhole(DEVNULL);
    testpread(PIPE);

    testfill(PIPE, 0);
    testfill(PACKET, 0);
    testfill(FIFO, 0);
    testfill(SOCKET, 2048);         // macOS's low-water mark
    testswap(MASTER);
    testreplaced();
    teststeal();
    testgiven();
    testabort();

    for (int i = 0; i < 2; i++) {
        sealed = i;
        testempty(TERMINAL, "new\r\n");
        testempty(DEVTTY, "new\r\n");
        testfill(TERMINAL, 1<<16);
        testinterrupt(TERMINAL);
        testinterrupt(MASTER);
        testend(PIPE);
        testend(FIFO);
        testend(SOCKET);
        testwrong(PIPE);
        testwrong(FIFO);
        testwait(PIPE);
        testwait(FIFO);
        testwait(SOCKET);
        testwait(TERMINAL);
        testwait(DEVTTY);
        testswap(PIPE);
        testswap(FIFO);
        testswap(SOCKET);
        testswap(SMALL);
        testswap(RAW);
        testclose(PIPE, "n");
        testclose(FIFO, "n");
        testclose(TERMINAL, "n");
    }
    testfill(PIPE, PIPE_BUF);
    testfill(FIFO, PIPE_BUF);
    sealed = false;
    testmany();

    testcopy(PIPE);
    testcopy(FIFO);
    testcopy(SOCKET);
    testclose(PIPE, "");
    testclose(PIPE, "r");
    testclose(FIFO, "");
    testclose(SOCKET, "");
    testclose(SOCKET, "n");
    testclose(TERMINAL, "");
    testmessage(PIPE);
    testmessage(FIFO);
    testmessage(SOCKET);
    testmessage(RAW);

    if (!failures) {
        puts("all passed");
    }
    return !!failures;
}
