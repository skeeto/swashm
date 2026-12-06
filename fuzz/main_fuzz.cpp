// main_fuzz.cpp: AFL++ persistent loop and corpus replayer (§9.5)
//
// Supplies main() for a fuzz target where libFuzzer doesn't: GCC builds
// (fuzz/CMakeLists.txt), and the replayers of every build
// (tests/CMakeLists.txt). Each target defines LLVMFuzzerTestOneInput
// and checks its oracles with traps, so a failure is a crash.
//
// Built with an AFL++ compiler (afl-clang-fast++, afl-g++-fast) and run
// without arguments, it is AFL++'s shared-memory persistent loop:
//
//     afl-fuzz -i seeds -o out -- build/afl/fuzz/fuzz_load
//
// Otherwise it replays: each argument is a file, or a directory whose
// regular files, recursively, are each one input, in directory order;
// with no arguments, standard input is one input. Each input is passed
// in a block of exactly its size, so a sanitizer sees any overread.
// Prints the number of inputs to stderr. Exits 0, or 2 if an argument
// can't be read or yields no input, such as an empty directory, so that
// a replay that silently finds nothing fails. Built with 64-bit
// file offsets: without them, 32-bit glibc's readdir and stat fail with
// EOVERFLOW on 64-bit directory offsets and inode numbers. Owner: M1
// runner.
//
// This is free and unencumbered software released into the public domain.
#define _FILE_OFFSET_BITS 64        // before any include
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

using u8  = unsigned char;
using i32 = decltype(0);
using iz  = decltype((u8 *)0 - (u8 *)0);
using uz  = decltype(sizeof(0));

extern "C" int LLVMFuzzerTestOneInput(u8 const *, uz);

#ifdef __AFL_FUZZ_TESTCASE_LEN
#  include <unistd.h>               // required by AFL++
__AFL_FUZZ_INIT();
#endif

static iz ninputs;

static void run(u8 *data, iz len)
{
    u8 *copy = (u8 *)malloc(len ? (uz)len : 1);
    if (len) memcpy(copy, data, (uz)len);
    LLVMFuzzerTestOneInput(copy, (uz)len);
    free(copy);
    ninputs++;
}

// Run one input read from f to its end. Returns 0 on a read error.
static i32 runstream(FILE *f)
{
    iz  cap  = 1<<16;
    iz  len  = 0;
    u8 *data = (u8 *)malloc((uz)cap);
    for (;;) {
        if (len == cap) {
            cap *= 2;
            data = (u8 *)realloc(data, (uz)cap);
        }
        uz n = fread(data+len, 1, (uz)(cap-len), f);
        len += (iz)n;
        if (!n) {
            break;
        }
    }
    i32 ok = !ferror(f);
    if (ok) {
        run(data, len);
    }
    free(data);
    return ok;
}

static i32 runpath(char *path)
{
    struct stat st;
    if (stat(path, &st)) {
        return 0;
    } else if (S_ISREG(st.st_mode)) {
        FILE *f = fopen(path, "rb");
        if (!f) {
            return 0;
        }
        i32 ok = runstream(f);
        fclose(f);
        return ok;
    } else if (!S_ISDIR(st.st_mode)) {
        return 1;                   // neither: ignore it
    }

    DIR *dir = opendir(path);
    if (!dir) {
        return 0;
    }
    i32 ok = 1;
    while (ok) {
        errno = 0;
        struct dirent *e = readdir(dir);
        if (!e) {
            ok = !errno;            // end of directory, or a read error
            break;
        }
        char *name = e->d_name;
        if (name[0]=='.' && (!name[1] || (name[1]=='.' && !name[2]))) {
            continue;
        }
        uz    plen = strlen(path);
        uz    nlen = strlen(name);
        char *full = (char *)malloc(plen + nlen + 2);
        memcpy(full, path, plen);
        full[plen] = '/';
        memcpy(full+plen+1, name, nlen+1);
        ok = runpath(full);
        free(full);
    }
    closedir(dir);
    return ok;
}

int main(int argc, char **argv)
{
    #ifdef __AFL_FUZZ_TESTCASE_LEN
    if (argc < 2) {
        __AFL_INIT();
        u8 *buf = __AFL_FUZZ_TESTCASE_BUF;  // after __AFL_INIT, per AFL++
        while (__AFL_LOOP(10000)) {
            LLVMFuzzerTestOneInput(buf, (uz)__AFL_FUZZ_TESTCASE_LEN);
        }
        return 0;
    }
    #endif

    if (argc < 2 && !runstream(stdin)) {
        fputs("main_fuzz: cannot read standard input\n", stderr);
        return 2;
    }
    for (i32 i = 1; i < argc; i++) {
        iz before = ninputs;
        if (!runpath(argv[i])) {
            fprintf(stderr, "main_fuzz: cannot read %s\n", argv[i]);
            return 2;
        } else if (ninputs == before) {
            fprintf(stderr, "main_fuzz: no inputs in %s\n", argv[i]);
            return 2;
        }
    }
    fprintf(stderr, "main_fuzz: %ld inputs\n", (long)ninputs);
    return 0;
}
