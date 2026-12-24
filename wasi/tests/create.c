// create.c: O_CREAT with O_DIRECTORY or a trailing slash asks for a
// directory, which open can't make: it fails, and makes nothing else
#include "check.h"
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>

static int refused(char const *path, int flags)
{
    return open(path, O_CREAT|flags, 0666)<0 && errno==EINVAL;
}

int main(void)
{
    CHECK(refused("new", O_RDONLY|O_DIRECTORY));
    CHECK(refused("new", O_RDONLY|O_DIRECTORY|O_EXCL));
    CHECK(refused("new/", O_RDONLY));
    CHECK(refused("new/", O_WRONLY|O_TRUNC));
    struct stat st;
    CHECK(lstat("new", &st) && errno==ENOENT);

    // The same for names that exist, whatever they are
    CHECK(refused("dir", O_RDONLY|O_DIRECTORY));
    CHECK(refused("dir/", O_RDONLY));
    CHECK(refused(".", O_RDONLY|O_DIRECTORY));
    CHECK(refused("file", O_RDONLY|O_DIRECTORY));
    CHECK(refused("file/", O_WRONLY|O_TRUNC));
    CHECK(!stat("file", &st) && st.st_size==5);
    CHECK(open("dir", O_CREAT|O_EXCL|O_WRONLY, 0666)<0 && errno==EEXIST);

    puts("ok");
    return 0;
}
