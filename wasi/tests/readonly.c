// readonly.c: a read-only mount at /ro, holding "file" and "dir/"
#include "check.h"
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

int main(void)
{
    char buf[16] = {0};
    int fd = open("/ro/file", O_RDONLY);
    CHECK(fd>=0 && read(fd, buf, sizeof(buf))==10);
    CHECK(!memcmp(buf, "read only\n", 10));
    CHECK(write(fd, "x", 1) < 0);
    close(fd);
    CHECK(open("/ro/file", O_WRONLY)<0 && errno==EROFS);
    CHECK(open("/ro/file", O_RDWR|O_TRUNC)<0 && errno==EROFS);
    CHECK(open("/ro/new", O_CREAT|O_WRONLY, 0666)<0 && errno==EROFS);
    CHECK(open("/ro/file", O_CREAT|O_EXCL|O_RDONLY, 0666)<0 &&
          errno==EEXIST);
    CHECK(open("/ro/nonesuch", O_RDONLY)<0 && errno==ENOENT);
    CHECK(mkdir("/ro/new", 0777) && errno==EROFS);
    CHECK(unlink("/ro/file") && errno==EROFS);
    CHECK(rmdir("/ro/dir") && errno==EROFS);
    CHECK(rename("/ro/file", "/ro/moved") && errno==EROFS);
    CHECK(rename("/ro/file", "/rw-copy") && errno==EROFS);
    CHECK(symlink("file", "/ro/link") && errno==EROFS);
    CHECK(truncate("/ro/file", 0) && errno==EROFS);
    struct stat st;
    CHECK(!stat("/ro/dir", &st) && S_ISDIR(st.st_mode));

    // The read-write mount beside it still writes
    fd = open("/rw", O_CREAT|O_WRONLY, 0666);
    CHECK(fd>=0 && write(fd, "x", 1)==1);
    close(fd);
    puts("ok");
    return 0;
}
