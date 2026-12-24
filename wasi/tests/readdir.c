// readdir.c: list directories, by cookies too
//
//   readdir change     list directories whose files come and go
//   readdir fuel       go back and forth over a million entries, for
//                      readdir-fuel.json, whose fuel is short of them
//   readdir odd        list "locked", which can be read but not searched,
//                      and a directory removed since it was opened
#include "check.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <wasi/api.h>

enum { N = 1000 };

// Make a directory of N files, and open it.
static int make(char const *path)
{
    CHECK(!mkdir(path, 0777));
    int d = open(path, O_RDONLY|O_DIRECTORY);
    CHECK(d >= 0);
    for (int i = 0; i < N; i++) {
        char name[] = {(char)('0' + i/100), (char)('0' + i/10%10),
                       (char)('0' + i%10), 0};
        int fd = openat(d, name, O_CREAT|O_WRONLY, 0666);
        CHECK(fd >= 0);
        close(fd);
    }
    return d;
}

// Add file i's number in seen to those of the listing's next n entries.
static void see(DIR *d, int n, int seen[N])
{
    struct dirent *e = 0;
    for (errno = 0; n && (e = readdir(d));) {
        if (e->d_name[0] != '.') {
            int i = atoi(e->d_name);
            CHECK(i>=0 && i<N);
            seen[i]++;
            n--;
        }
    }
    CHECK(!errno);
}

static void change(void)
{
    // Remove files as they're read, as rm -r does. Their names are as long
    // as names may be, of 3-byte characters: 255 of those, or 255 bytes.
    static char path[1024];
    CHECK(!mkdir("long", 0777));
    int len = 252;
    for (int i = 0; i < 300; i++) {
        int n = sprintf(path, "long/%03d", i);
        for (int j = 0; j < len; j++) {
            n += sprintf(path+n, "\xe6\xbc\xa2");
        }
        int fd = open(path, O_CREAT|O_WRONLY, 0666);
        if (fd<0 && errno==ENAMETOOLONG && len==252) {
            len = 84;
            i--;
            continue;
        }
        CHECK(fd >= 0);
        close(fd);
    }
    DIR *d = opendir("long");
    CHECK(d);
    for (struct dirent *e; (e = readdir(d));) {
        if (e->d_name[0] != '.') {
            sprintf(path, "long/%s", e->d_name);
            CHECK(!unlink(path));
        }
    }
    closedir(d);
    CHECK(!rmdir("long"));

    // Two listings at once. In the middle of both the directory moves, half
    // of what the first one saw goes, and as much comes
    close(make("two"));
    static int one[N], two[N], before[N];
    d       = opendir("two");
    DIR *d2 = opendir("two");
    CHECK(d && d2);
    see(d, 400, one);
    see(d2, 200, two);
    CHECK(!rename("two", "moved"));
    memcpy(before, one, sizeof(one));
    for (int i = 0; i < N; i++) {
        if (before[i] && i%2) {
            sprintf(path, "moved/%03d", i);
            CHECK(!unlink(path));
        }
    }
    see(d, 300, one);
    see(d2, 100, two);
    for (int i = 0; i < 100; i++) {
        sprintf(path, "moved/.%d", i);
        int fd = open(path, O_CREAT|O_WRONLY, 0666);
        CHECK(fd >= 0);
        close(fd);
    }
    see(d, N, one);
    see(d2, N, two);
    for (int i = 0; i < N; i++) {
        CHECK(one[i] == 1);
        CHECK(two[i]==1 || (before[i] && i%2 && !two[i]));
    }
    closedir(d);
    closedir(d2);
}

static void fuel(void)
{
    int d = make("d");
    for (int i = 0; i < 2000; i++) {
        uint8_t            buf[24];
        __wasi_size_t      len    = 0;
        __wasi_dircookie_t cookie = i%2 ? 2 : N+1;  // the first, the last
        CHECK(!__wasi_fd_readdir(d, buf, sizeof(buf), cookie, &len));
        CHECK(len == sizeof(buf));
    }
}

// The entries of a listing but "." and "..", which must be there too, or
// -1 for an error.
static int count(DIR *d)
{
    int            n   = 0;
    int            dot = 0;
    struct dirent *e;
    for (errno = 0; (e = readdir(d));) {
        int isdot = !strcmp(e->d_name, ".") || !strcmp(e->d_name, "..");
        n   += !isdot;
        dot += isdot;
    }
    CHECK(errno || dot==2);
    return errno ? -1 : n;
}

static void odd(void)
{
    DIR *d = opendir("locked");
    CHECK(d);
    CHECK(count(d) == 3);
    closedir(d);

    CHECK(!mkdir("gone", 0777));
    int fd = open("gone", O_RDONLY|O_DIRECTORY);
    CHECK(fd >= 0);
    CHECK(!rmdir("gone"));
    CHECK((d = fdopendir(fd)));
    CHECK(count(d) == 0);
    closedir(d);
}

int main(int argc, char **argv)
{
    CHECK(argc == 2);
    if (!strcmp(argv[1], "change")) {
        change();
    } else if (!strcmp(argv[1], "fuel")) {
        fuel();
    } else if (!strcmp(argv[1], "odd")) {
        odd();
    } else {
        CHECK(!"a command");
    }
    puts("ok");
    return 0;
}
