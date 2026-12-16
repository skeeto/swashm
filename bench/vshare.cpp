// vshare: time swashm_load on each module, for bench/vshare.py (§6.13)
//
// Usage: vshare REPS FILE...
//
// Includes the library's unity build directly. bench/vshare.py compiles
// it twice: once on the sources as they are, and once on a copy whose
// xfinish skips the verifier, so the difference of the two load times is
// the verifier's share. For each file prints one line:
//
//   PATH BYTES CELLS MICROSECONDS
//
// where CELLS is the IR length summed over the module's functions and
// MICROSECONDS the best of REPS rounds, each round the mean of enough
// loads to take about 20 ms (at most 10,000), as a first load, not
// counted, estimates. A module that fails to load is reported on
// standard error and skipped, and makes the exit status 1.
//
// Exit status: 0 when every module loaded; 1 if one did not; 2 for a
// usage or I/O error.
//
// This is free and unencumbered software released into the public domain.
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "src/swashm.cpp"
using namespace swashm_internal;

static double vsnow()
{
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec*1e-9;
}

int main(int argc, char **argv)
{
    if (argc < 3) {
        fprintf(stderr, "usage: vshare REPS FILE...\n");
        return 2;
    }
    i32   reps = atoi(argv[1]);
    iz    cap  = (iz)1 << 30;
    byte *mem  = (byte *)malloc((uz)cap);
    byte *scr  = (byte *)malloc((uz)cap);
    iz    bcap = (iz)1 << 26;
    u8   *buf  = (u8 *)malloc((uz)bcap);
    if (!mem || !scr || !buf) {
        fprintf(stderr, "vshare: out of memory\n");
        return 2;
    }
    i32 status = 0;
    for (i32 a = 2; a < argc; a++) {
        FILE *f = fopen(argv[a], "rb");
        if (!f) {
            fprintf(stderr, "vshare: cannot open %s\n", argv[a]);
            return 2;
        }
        iz len = (iz)fread(buf, 1, (uz)bcap, f);
        fclose(f);

        swashm_Str w     = {buf, len};
        double     best  = 1e9;
        i64        cells = 0;
        i32        n     = 1;
        b32        ok    = 0;
        for (i32 r = -1; r < reps; r++) {   // round -1 calibrates
            double t0 = vsnow();
            for (i32 i = 0; i < n; i++) {
                swashm_Arena perm = {(char *)mem, (char *)mem+cap};
                swashm_Arena s    = {(char *)scr, (char *)scr+cap};
                swashm_Load  ld   = swashm_load(&perm, s, w, 0);
                if (!ld.module) {
                    break;
                }
                swashm_Module *m = ld.module;
                ok = 1;
                cells = 0;
                for (i32 k = 0; k < m->nfuncs-m->nfuncimports; k++) {
                    cells += m->codes[k].len;
                }
            }
            if (!ok) {
                break;
            }
            double t = (vsnow() - t0) / n;
            if (r < 0) {                // about 20 ms a round
                double k = 0.02 / (t>1e-7 ? t : 1e-7);
                n = k<1 ? 1 : k>10000 ? 10000 : (i32)k;
            } else {
                best = t<best ? t : best;
            }
        }
        if (!ok) {
            fprintf(stderr, "vshare: %s: load failed\n", argv[a]);
            status = 1;
            continue;
        }
        printf("%s %ld %lld %.3f\n", argv[a], (long)len, (long long)cells,
               best*1e6);
        fflush(stdout);
    }
    return status;
}
