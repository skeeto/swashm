// windows.c: Windows rules, on Windows only
//
// Names Win32 can't use are EINVAL for every call; unpaired surrogates
// survive in names as WTF-8; and a junction, which the spec makes to
// the directory holding the mount (spec.cmake's WORK), is a symlink
// to the guest that goes nowhere.
#include "check.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int created(char const *name)
{
    int fd = open(name, O_CREAT|O_WRONLY|O_EXCL, 0666);
    if (fd < 0) {
        return 0;
    }
    close(fd);
    return !unlink(name);
}

int main(void)
{
    static char const *bad[] = {
        "a:b", "a:", "con", "CON.txt", "Nul", "aux.c.d", "prn ", "com1",
        "LPT9.x", "conin$", "CONOUT$", "com\xc2\xb9", "x.", "x ", "a*b",
        "a?b", "a<b", "a>b", "a|b", "a\"b", "a\\b", "\x01", "tab\t",
    };
    for (int i = 0; i < (int)(sizeof(bad)/sizeof(*bad)); i++) {
        CHECK(!created(bad[i]) && errno==EINVAL);
        CHECK(mkdir(bad[i], 0777) && errno==EINVAL);
        CHECK(rename("keep", bad[i]) && errno==EINVAL);
    }
    static char const *good[] = {
        "console", "com10", "com", "lpt", "x.y", ".x", "x..y", "caf\xc3\xa9",
        "\xf0\x9f\x98\x80", "nul_", "con-1",
    };
    for (int i = 0; i < (int)(sizeof(good)/sizeof(*good)); i++) {
        CHECK(created(good[i]));
    }

    // An unpaired surrogate, U+D800, through creation and listing
    char const lone[] = "\xed\xa0\x80x";
    int fd = open(lone, O_CREAT|O_WRONLY|O_EXCL, 0666);
    CHECK(fd >= 0);
    close(fd);
    int found = 0;
    DIR *d = opendir(".");
    for (struct dirent *e; (e = readdir(d));) {
        found += !strcmp(e->d_name, lone);
    }
    closedir(d);
    CHECK(found == 1);
    CHECK(!unlink(lone));

    // The junction
    struct stat st;
    CHECK(!lstat("jout", &st) && S_ISLNK(st.st_mode));
    CHECK(open("jout/secret", O_RDONLY)<0 && errno==ENOTCAPABLE);
    CHECK(stat("jout", &st) && errno==ENOTCAPABLE);
    char buf[1024];
    ssize_t n = readlink("jout", buf, sizeof(buf));
    CHECK(n>0 && buf[0]=='/');
    CHECK(!unlink("jout"));
    CHECK(lstat("jout", &st) && errno==ENOENT);

    puts("ok");
    return 0;
}
