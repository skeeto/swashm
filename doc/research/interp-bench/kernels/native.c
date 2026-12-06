// native driver: cc -O2 -DKERNEL='"x.c"' native.c
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include KERNEL
int main(int argc, char **argv)
{
    int n = atoi(argv[1]);
    struct timespec t0, t1; clock_gettime(CLOCK_MONOTONIC, &t0);
    u32 r = run(n);
    clock_gettime(CLOCK_MONOTONIC, &t1);
    printf("Result: %u\n%.3f s\n", r, (t1.tv_sec - t0.tv_sec) + (t1.tv_nsec - t0.tv_nsec) * 1e-9);
    return 0;
}
