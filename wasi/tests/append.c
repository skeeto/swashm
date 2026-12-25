// append.c: a descriptor with FDFLAGS_APPEND appends wherever it is told to
// write, as on Linux: pwrite too, which leaves the position where it was
#include "check.h"
#include <fcntl.h>
#include <string.h>
#include <unistd.h>

static char buf[100];

static int holds(int fd, char const *want)
{
    ssize_t n = pread(fd, buf, sizeof(buf), 0);
    return n==(ssize_t)strlen(want) && !memcmp(buf, want, (size_t)n);
}

int main(void)
{
    int a = open("f", O_CREAT|O_TRUNC|O_RDWR|O_APPEND, 0666);
    int b = open("f", O_RDWR);
    CHECK(a>=0 && b>=0);
    CHECK(write(a, "hello", 5) == 5);
    CHECK(lseek(a, 2, SEEK_SET) == 2);
    CHECK(pwrite(a, "1", 1, 0) == 1);
    CHECK(pwrite(a, "2", 1, 6) == 1);
    CHECK(pwrite(a, "3", 1, 1000) == 1);
    CHECK(pwrite(a, "456", 3, 3) == 3);
    CHECK(holds(a, "hello123456"));
    CHECK(lseek(a, 0, SEEK_CUR) == 2);

    // What another descriptor writes isn't written over
    CHECK(pwrite(b, "7", 1, 11) == 1);
    CHECK(pwrite(a, "8", 1, 0) == 1);
    CHECK(holds(b, "hello12345678"));
    CHECK(read(a, buf, 3)==3 && !memcmp(buf, "llo", 3));

    // Without the flag it writes where it's told to again, and with it
    // set later it appends again
    CHECK(!fcntl(a, F_SETFL, 0));
    CHECK(pwrite(a, "J", 1, 0) == 1);
    CHECK(holds(b, "Jello12345678"));
    CHECK(!fcntl(a, F_SETFL, O_APPEND));
    CHECK(pwrite(a, "9", 1, 0) == 1);
    CHECK(holds(b, "Jello123456789"));
    CHECK(lseek(a, 0, SEEK_CUR) == 5);

    close(a);
    close(b);
    CHECK(!unlink("f"));
    puts("ok");
    return 0;
}
