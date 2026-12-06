// Native driver for a kernel, for reference checksums and times:
//   cc -O2 -ffp-contract=off -DKERNEL='"x.c"' -o x native.c && ./x N
// Prints "checksum: C", C unsigned. Without FMA contraction the float
// kernels round as Wasm does.
//
// This is free and unencumbered software released into the public domain.
#include <stdio.h>
#include <stdlib.h>
#include KERNEL
int main(int argc, char **argv)
{
    if (argc != 2) {
        fprintf(stderr, "usage: %s N\n", argv[0]);
        return 2;
    }
    printf("checksum: %u\n", run(atoi(argv[1])));
    return 0;
}
