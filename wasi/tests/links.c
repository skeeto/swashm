// links.c: a symlink's size is the length of the target that it reads as
//
// Of those it makes, and of any it's given: a junction, for one. What isn't a
// link has no target.
#include "check.h"
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static ssize_t size(char const *path)
{
    struct stat st;
    CHECK(!lstat(path, &st) && S_ISLNK(st.st_mode));
    return (ssize_t)st.st_size;
}

int main(int argc, char **argv)
{
    static char buf[1<<16];
    static char const *targets[] = {
        "x", "keep", "../up/and/away", "caf\xc3\xa9/\xf0\x9f\x98\x80",
    };
    for (int i = 0; i < (int)(sizeof(targets)/sizeof(*targets)); i++) {
        ssize_t len = (ssize_t)strlen(targets[i]);
        CHECK(!symlink(targets[i], "link"));
        CHECK(size("link") == len);
        CHECK(readlink("link", buf, sizeof(buf)) == len);
        CHECK(!memcmp(buf, targets[i], (size_t)len));
        CHECK(!unlink("link"));
    }
    int fd = open("plain", O_CREAT|O_WRONLY, 0666);
    CHECK(fd>=0 && !close(fd));
    CHECK(readlink("plain", buf, sizeof(buf))==-1 && errno==EINVAL);
    CHECK(!unlink("plain"));
    for (int i = 1; i < argc; i++) {
        ssize_t len = readlink(argv[i], buf, sizeof(buf));
        CHECK(len>0 && size(argv[i])==len);
    }
    puts("ok");
    return 0;
}
