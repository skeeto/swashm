// files.c: files and directories through the usual C interfaces
#include "check.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void put(char const *path, char const *s)
{
    int fd = open(path, O_CREAT|O_WRONLY|O_TRUNC, 0666);
    CHECK(fd >= 0);
    CHECK(write(fd, s, strlen(s)) == (ssize_t)strlen(s));
    close(fd);
}

int main(void)
{
    // Read, write, seek, positional I/O, truncation, append
    int fd = open("f", O_CREAT|O_RDWR|O_TRUNC, 0666);
    CHECK(fd >= 0);
    CHECK(write(fd, "hello world", 11) == 11);
    CHECK(lseek(fd, 0, SEEK_CUR) == 11);
    CHECK(pwrite(fd, "W", 1, 6) == 1);
    CHECK(lseek(fd, 0, SEEK_CUR) == 11);
    char buf[64] = {0};
    CHECK(pread(fd, buf, sizeof(buf), 0) == 11);
    CHECK(!memcmp(buf, "hello World", 11));
    CHECK(lseek(fd, -5, SEEK_END) == 6);
    CHECK(read(fd, buf, 3) == 3 && !memcmp(buf, "Wor", 3));
    CHECK(lseek(fd, -100, SEEK_CUR)<0 && errno==EINVAL);
    CHECK(!ftruncate(fd, 5));
    struct stat st;
    CHECK(!fstat(fd, &st) && st.st_size==5 && S_ISREG(st.st_mode));
    CHECK(!ftruncate(fd, 100000));
    CHECK(pread(fd, buf, 4, 99990) == 4 && !memcmp(buf, "\0\0\0\0", 4));
    close(fd);
    fd = open("f", O_WRONLY|O_APPEND);
    CHECK(fd >= 0);
    CHECK(!ftruncate(fd, 2));
    CHECK(write(fd, "y!", 2) == 2);
    close(fd);
    fd = open("f", O_RDONLY);
    CHECK(read(fd, buf, sizeof(buf)) == 4 && !memcmp(buf, "hey!", 4));
    CHECK(write(fd, "x", 1)<0 && errno==EBADF);
    close(fd);

    // Directories: create, list, remove
    CHECK(!mkdir("d", 0777));
    CHECK(mkdir("d", 0777) && errno==EEXIST);
    CHECK(open("d", O_WRONLY)<0 && errno==EISDIR);
    enum { N = 1000 };
    for (int i = 0; i < N; i++) {
        char name[32];
        snprintf(name, sizeof(name), "d/file%04d", i);
        int f = open(name, O_CREAT|O_WRONLY|O_EXCL, 0666);
        CHECK(f >= 0);
        close(f);
    }
    CHECK(rmdir("d") && errno==ENOTEMPTY);
    // Twice over, the second time after a rewind midway, then from a
    // place telldir marked
    static char seen[N];
    DIR *dir = opendir("d");
    CHECK(dir);
    long mark  = -1;
    int  count = 0, pass = 0, after = 0;
    for (struct dirent *e; (e = readdir(dir));) {
        if (e->d_name[0] == '.') continue;
        int i = atoi(e->d_name+4);
        CHECK(i>=0 && i<N && !seen[i]);
        seen[i] = 1;
        if (++count == 500) {
            mark = telldir(dir);
        }
        if (count==700 && !pass++) {
            rewinddir(dir);
            memset(seen, 0, sizeof(seen));
            count = 0;
        }
    }
    seekdir(dir, mark);
    for (struct dirent *e; (e = readdir(dir));) {
        after += e->d_name[0] != '.';
    }
    closedir(dir);
    CHECK(after == N-500);
    CHECK(count == N);
    for (int i = 0; i < N; i++) {
        char name[32];
        snprintf(name, sizeof(name), "d/file%04d", i);
        CHECK(!unlink(name));
    }
    CHECK(!rmdir("d"));
    CHECK(access("d", F_OK) && errno==ENOENT);

    // Renames, links, and their errors
    CHECK(!rename("f", "g"));
    CHECK(!link("g", "h"));
    CHECK(!stat("h", &st) && st.st_nlink==2);
    CHECK(!unlink("g") && !unlink("h"));
    CHECK(unlink("h") && errno==ENOENT);
    CHECK(open("nonesuch/x", O_RDONLY)<0 && errno==ENOENT);

    // POSIX renames: over a file, over an empty directory, never over a
    // full one or one of the other kind
    put("r1", "one");
    put("r2", "two");
    CHECK(!rename("r1", "r2"));
    CHECK(access("r1", F_OK) && errno==ENOENT);
    fd = open("r2", O_RDONLY);
    CHECK(fd>=0 && read(fd, buf, sizeof(buf))==3 && !memcmp(buf, "one", 3));
    close(fd);
    CHECK(!mkdir("d1", 0777) && !mkdir("d2", 0777) && !mkdir("d3", 0777));
    put("d3/x", "");
    CHECK(!rename("d1", "d2"));
    CHECK(rename("d2", "d3") && (errno==ENOTEMPTY || errno==EEXIST));
    CHECK(rename("r2", "d3") && errno==EISDIR);
    CHECK(rename("d2", "r2") && errno==ENOTDIR);
    CHECK(!unlink("d3/x") && !rmdir("d3") && !rmdir("d2") && !unlink("r2"));

    // A failed rename leaves what it would have replaced
    CHECK(!mkdir("p", 0777) && !mkdir("p/c", 0777));
    CHECK(rename("p", "p/c") && errno==EINVAL);
    CHECK(!access("p/c", F_OK));
    CHECK(!rmdir("p/c") && !rmdir("p"));

    // A name removed while open is free at once
    fd = open("busy", O_CREAT|O_WRONLY, 0666);
    CHECK(fd >= 0);
    CHECK(!unlink("busy"));
    int again = open("busy", O_CREAT|O_EXCL|O_WRONLY, 0666);
    CHECK(again >= 0);
    CHECK(write(fd, "x", 1) == 1);
    close(fd);
    close(again);
    CHECK(!unlink("busy"));

    // A rename that changes only case, as case-insensitive systems do
    put("case", "");
    CHECK(!rename("case", "CASE"));
    int lower = 0, upper = 0;
    dir = opendir(".");
    for (struct dirent *e; (e = readdir(dir));) {
        lower += !strcmp(e->d_name, "case");
        upper += !strcmp(e->d_name, "CASE");
    }
    closedir(dir);
    CHECK(!lower && upper==1);
    CHECK(!unlink("CASE"));

    puts("ok");
    return 0;
}
