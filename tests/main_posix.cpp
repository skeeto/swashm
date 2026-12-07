// main_posix.cpp: the spec runner's POSIX platform layer (macOS, Linux)
//
// Includes the runner and supplies its platform API. Memory is one
// lazily committed mmap block: 1 GiB on 64-bit hosts, 512 MiB on 32-bit.
// Half of it is the per-file store region (spectest.cpp), so it must
// hold memory_grow.wast's largest memories. --alloc's pages are mmap
// reservations without access, made readable and writable by mprotect.
// tests/CMakeLists.txt builds it as swashm-spectest (the library) and
// swashm-spectest-test (swashm-testlib). Owner: M1 runner, then M4.
//
// This is free and unencumbered software released into the public domain.
#include <errno.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#define SPECTEST_PAGES
#include "spectest.cpp"

#ifndef MAP_NORESERVE
#  define MAP_NORESERVE 0
#endif

struct Os {};

static byte *os_reserve(Os *, iz len)
{
    void *p = mmap(0, (uz)len, PROT_NONE,
                   MAP_PRIVATE|MAP_ANON|MAP_NORESERVE, -1, 0);
    return p==MAP_FAILED ? 0 : (byte *)p;
}

static b32 os_commit(Os *, byte *beg, iz len)
{
    return !mprotect(beg, (uz)len, PROT_READ|PROT_WRITE);
}

static void os_unreserve(Os *, byte *base, iz len)
{
    munmap(base, (uz)len);
}

static char *cpath(Arena *a, Str s)
{
    char *r = alloc<char>(a, s.len+1);
    copybytes(r, s.data, s.len);
    return r;
}

static Str os_read(Os *, Arena *a, Str path)
{
    Arena tmp = *a;
    i32 fd = open(cpath(&tmp, path), O_RDONLY);
    if (fd < 0) {
        return {};
    }
    struct stat st;
    if (fstat(fd, &st) || !S_ISREG(st.st_mode)) {
        close(fd);
        return {};
    }
    if (st.st_size > a->end - a->beg) {
        os_oom();
    }
    Str r  = {};
    r.data = allocbytes(a, (iz)st.st_size);
    while (r.len < st.st_size) {
        iz n = read(fd, r.data+r.len, (uz)(st.st_size - r.len));
        if (n<0 && errno==EINTR) {
            continue;
        } else if (n <= 0) {
            close(fd);
            return {};
        }
        r.len += n;
    }
    close(fd);
    return r;
}

static b32 writeall(i32 fd, Str s)
{
    for (iz off = 0; off < s.len;) {
        iz n = write(fd, s.data+off, (uz)(s.len-off));
        if (n < 0) {
            if (errno == EINTR) continue;
            return 0;
        }
        off += n;
    }
    return 1;
}

static b32 os_write(Os *, i32 fd, Str s)
{
    return writeall(fd, s);
}

[[noreturn]] static void os_oom()
{
    writeall(2, "swashm-spectest: out of memory\n");
    _exit(2);
}

int main(int argc, char **argv)
{
    iz    cap = sizeof(void *)==8 ? (iz)1<<30 : (iz)1<<29;
    byte *mem = (byte *)mmap(0, (uz)cap, PROT_READ|PROT_WRITE,
                             MAP_PRIVATE|MAP_ANON, -1, 0);
    if (mem == MAP_FAILED) {
        writeall(2, "swashm-spectest: cannot reserve memory\n");
        return 2;
    }
    Arena a = {mem, mem+cap};

    Str *args = alloc<Str>(&a, argc);
    for (i32 i = 0; i < argc; i++) {
        args[i].data = (u8 *)argv[i];
        while (args[i].data[args[i].len]) args[i].len++;
    }

    Os os;
    return spectest(&os, a, args, argc);
}
