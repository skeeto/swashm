// rename.c: a rename that changes only a name's case, which a system
// that ignores case must still do, one between two names of one file,
// which does nothing, one to the name of "locked", a file that can't be
// written to, and names that are too long, for other calls too
#include "check.h"
#include <dirent.h>
#include <errno.h>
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

    // A file is replaced whether or not it can be written to, or is open
    struct stat st;
    char        buf[8];
    fd = open("locked", O_RDONLY);
    CHECK(fd >= 0);
    put("new");
    CHECK(!rename("new", "locked"));
    CHECK(access("new", F_OK) && !stat("locked", &st) && !st.st_size);
    CHECK(read(fd, buf, sizeof(buf))==4 && !memcmp(buf, "old\n", 4));
    close(fd);
    fd = open("locked", O_WRONLY);
    CHECK(fd >= 0);
    close(fd);

    // 255 characters are the most, and one more is an error of its own
    char name[257] = {0};
    memset(name, 'n', 255);
    CHECK(!rename("File", name) && !rename(name, "File"));
    name[255] = 'n';
    CHECK(rename("File", name) && errno==ENAMETOOLONG);
    CHECK(rename(name, "File") && errno==ENAMETOOLONG);
    CHECK(link("File", name) && errno==ENAMETOOLONG);
    CHECK(link(name, "new") && errno==ENAMETOOLONG);
    CHECK(symlink("File", name) && errno==ENAMETOOLONG);
    CHECK(mkdir(name, 0777) && errno==ENAMETOOLONG);
    CHECK(open(name, O_CREAT|O_WRONLY, 0666)<0 && errno==ENAMETOOLONG);
    CHECK(lstat(name, &st) && errno==ENAMETOOLONG);
    CHECK(unlink(name) && errno==ENAMETOOLONG);
    CHECK(rmdir(name) && errno==ENAMETOOLONG);
    CHECK(!access("File", F_OK));

    puts("ok");
    return 0;
}
