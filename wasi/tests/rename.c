// rename.c: a rename that changes only a name's case, which a system
// that ignores case must still do, and one between two names of one
// file, which does nothing
#include "check.h"
#include <dirent.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void put(char const *path)
{
    int fd = open(path, O_CREAT|O_WRONLY|O_EXCL, 0666);
    CHECK(fd >= 0);
    close(fd);
}

// Whether a directory lists this name, in just this case.
static int lists(char const *path, char const *name)
{
    int  n = 0;
    DIR *d = opendir(path);
    CHECK(d);
    for (struct dirent *e; (e = readdir(d));) {
        n += !strcmp(e->d_name, name);
    }
    closedir(d);
    return n;
}

int main(void)
{
    // In a subdirectory, beyond ASCII, and of a directory
    CHECK(!mkdir("sub", 0777));
    put("sub/file");
    CHECK(!rename("sub/file", "sub/File"));
    CHECK(lists("sub", "File") && !lists("sub", "file"));
    put("caf\xc3\xa9");
    CHECK(!rename("caf\xc3\xa9", "caf\xc3\x89"));
    CHECK(lists(".", "caf\xc3\x89") && !lists(".", "caf\xc3\xa9"));
    CHECK(!rename("sub", "Sub"));
    CHECK(lists(".", "Sub") && !lists(".", "sub"));
    CHECK(!access("Sub/File", F_OK));

    // To itself, while a file in it is open
    int fd = open("Sub/File", O_RDONLY);
    CHECK(fd >= 0);
    CHECK(!rename("Sub", "Sub"));
    close(fd);

    // Hard links both stay, in one directory and in two
    CHECK(!link("Sub/File", "Sub/link"));
    CHECK(!rename("Sub/File", "Sub/link"));
    CHECK(lists("Sub", "File") && lists("Sub", "link"));
    CHECK(!link("Sub/File", "File"));
    CHECK(!rename("Sub/File", "File"));
    CHECK(lists("Sub", "File") && lists(".", "File"));

    puts("ok");
    return 0;
}
