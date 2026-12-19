// escape.c: nothing outside the mount is reachable, however named
//
// The mount is the spec's root as "/", and spec.cmake puts a file
// "secret" beside it. The spec's links: "out" -> "../secret", "abs" ->
// that file's absolute host path, "up" -> "..".
#include "check.h"
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

// The errnos that refuse an escape: swashm-wasi says ENOTCAPABLE where
// wasmtime says EPERM, and wasi-libc may resolve a path to one that
// doesn't exist.
static int refused(int e)
{
    return e==ENOTCAPABLE || e==EPERM || e==ENOENT || e==ELOOP;
}

static int denied(char const *path, int flags)
{
    int fd = open(path, flags);
    if (fd >= 0) {
        close(fd);
        return 0;
    }
    return refused(errno);
}

int main(void)
{
    CHECK(denied("../secret", O_RDONLY));
    CHECK(denied("/../secret", O_RDONLY));
    CHECK(denied("a/../../secret", O_RDONLY));
    CHECK(denied("out", O_RDONLY));
    CHECK(denied("abs", O_RDONLY));
    CHECK(denied("up/secret", O_RDONLY));
    CHECK(denied("up/root/out", O_RDONLY));
    CHECK(denied("out", O_WRONLY|O_TRUNC));

    // The links themselves are there to see
    char buf[256];
    CHECK(readlink("out", buf, sizeof(buf)) == 9);
    CHECK(!memcmp(buf, "../secret", 9));
    struct stat st;
    CHECK(!lstat("abs", &st) && S_ISLNK(st.st_mode));
    CHECK(stat("abs", &st) && refused(errno));

    // Made by the guest: relative ones are allowed, but still go nowhere
    CHECK(!symlink("../secret", "made"));
    CHECK(denied("made", O_RDONLY));
    CHECK(symlink("/secret", "made2") && errno==EPERM);
    CHECK(!symlink("loop", "loop"));
    CHECK(open("loop", O_RDONLY)<0 && errno==ELOOP);
    CHECK(!symlink("b", "a") && !symlink("a", "b"));
    CHECK(open("a/x", O_RDONLY)<0 && errno==ELOOP);
    CHECK(rename("../secret", "x") && refused(errno));
    CHECK(link("../secret", "x") && refused(errno));

    // A directory moved while open stays its descriptor's root
    CHECK(!mkdir("d", 0777));
    int d = open("d", O_RDONLY|O_DIRECTORY);
    CHECK(d >= 0);
    CHECK(!rename("d", "moved"));
    int f = openat(d, "inside", O_CREAT|O_WRONLY, 0666);
    CHECK(f >= 0);
    close(f);
    CHECK(!access("moved/inside", F_OK));
    CHECK(openat(d, "../moved/inside", O_RDONLY)<0 && refused(errno));
    close(d);

    puts("ok");
    return 0;
}
