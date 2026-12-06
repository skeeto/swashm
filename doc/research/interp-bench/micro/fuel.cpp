// Fuel-accounting and memory-base-caching variants of a musttail, direct-threaded
// register interpreter (same programs as disp.cpp).
//  F0  no fuel
//  F1  fuel in a register argument, decremented by 1 in every handler
//  F2  fuel in a register argument, charged only at taken back-edges by a
//      precomputed per-loop cost immediate (block-based)
//  F3  fuel in a context struct in memory, charged at back-edges
//  F4  fuel in a context struct, decremented in every handler
//  M1  no fuel; memory base/size loaded from a context struct at every access
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
extern "C" __declspec(dllimport) int __stdcall QueryPerformanceCounter(long long *);
extern "C" __declspec(dllimport) int __stdcall QueryPerformanceFrequency(long long *);
#endif

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef int i32;
typedef unsigned long long u64;
typedef long long i64;

#if defined(PN)
#  define CC __attribute__((preserve_none))
#else
#  define CC
#endif
#define MUSTTAIL __attribute__((musttail))
#define NOINLINE __attribute__((noinline))
#define UNLIKELY(x) __builtin_expect(!!(x), 0)

enum { HALT, CONST, ADD, ADDI, MUL, XOR, SHRUI, ANDI, SHLI, LOAD32, STORE32, BRLTU, NOPS };
struct Ins { int op, a, b, c; i32 imm; };
struct DIns { const void *h; u16 a, b; union { struct { u16 c, cost; }; i32 imm; }; };
static_assert(sizeof(DIns) == 8 + sizeof(void *));

struct Ctx { u8 *mem; u64 memsize; i64 fuel; u64 trapped; const DIns *resume; };
static Ctx ctx;

static int prog_alu(Ins *p)
{
    int n = 0;
    p[n++] = {CONST, 1, 0, 0, 0};
    p[n++] = {CONST, 2, 0, 0, 0};
    p[n++] = {CONST, 4, 0, 0, 3};
    int L = n;
    p[n++] = {MUL,   5, 1, 4, 0};
    p[n++] = {ADD,   2, 2, 5, 0};
    p[n++] = {SHRUI, 6, 1, 0, 2};
    p[n++] = {XOR,   2, 2, 6, 0};
    p[n++] = {ADDI,  1, 1, 0, 1};
    p[n++] = {BRLTU, 1, 3, 0, L};
    p[n++] = {HALT,  2, 0, 0, 0};
    return n;
}
static int prog_mem(Ins *p)
{
    int n = 0;
    p[n++] = {CONST, 1, 0, 0, 0};
    int L = n;
    p[n++] = {ANDI,    5, 1, 0, 0x3fff};
    p[n++] = {SHLI,    5, 5, 0, 2};
    p[n++] = {LOAD32,  6, 5, 0, 0};
    p[n++] = {ADD,     6, 6, 1, 0};
    p[n++] = {STORE32, 5, 6, 0, 0};
    p[n++] = {ADDI,    1, 1, 0, 1};
    p[n++] = {BRLTU,   1, 3, 0, L};
    p[n++] = {HALT,    6, 0, 0, 0};
    return n;
}
static inline u32 ld32(u8 *m, u64 ea) { u32 v; __builtin_memcpy(&v, m + ea, 4); return v; }
static inline void st32(u8 *m, u64 ea, u32 v) { __builtin_memcpy(m + ea, &v, 4); }

// Handler set generator: template on the fuel/memory MODE.
#define SIG const DIns *ip, u64 *fp, u8 *mem, u64 memsize, i64 fuel
#define ARGS ip, fp, mem, memsize, fuel
template<int MODE> struct S {
    typedef CC u64 (*H)(SIG);
    static NOINLINE CC u64 oof(SIG) { ctx.resume = ip; ctx.fuel = fuel; return ~0ull; }
    static NOINLINE CC u64 trap(SIG) { ctx.trapped++; return 0; }
#define CHARGE \
    if (MODE == 1) { if (UNLIKELY(--fuel < 0)) MUSTTAIL return oof(ARGS); } \
    if (MODE == 4) { if (UNLIKELY(--ctx.fuel < 0)) MUSTTAIL return oof(ARGS); }
#define NEXT(n) do { ip += (n); MUSTTAIL return ((H)ip->h)(ARGS); } while (0)
    static NOINLINE CC u64 HALT_(SIG)   { return fp[ip->a]; }
    static NOINLINE CC u64 CONST_(SIG)  { CHARGE fp[ip->a] = (u64)(i64)ip->imm; NEXT(1); }
    static NOINLINE CC u64 ADD_(SIG)    { CHARGE fp[ip->a] = fp[ip->b] + fp[ip->c]; NEXT(1); }
    static NOINLINE CC u64 ADDI_(SIG)   { CHARGE fp[ip->a] = fp[ip->b] + (u64)(i64)ip->imm; NEXT(1); }
    static NOINLINE CC u64 MUL_(SIG)    { CHARGE fp[ip->a] = fp[ip->b] * fp[ip->c]; NEXT(1); }
    static NOINLINE CC u64 XOR_(SIG)    { CHARGE fp[ip->a] = fp[ip->b] ^ fp[ip->c]; NEXT(1); }
    static NOINLINE CC u64 SHRUI_(SIG)  { CHARGE fp[ip->a] = fp[ip->b] >> (ip->imm & 63); NEXT(1); }
    static NOINLINE CC u64 ANDI_(SIG)   { CHARGE fp[ip->a] = fp[ip->b] & (u64)(i64)ip->imm; NEXT(1); }
    static NOINLINE CC u64 SHLI_(SIG)   { CHARGE fp[ip->a] = fp[ip->b] << (ip->imm & 63); NEXT(1); }
    static NOINLINE CC u64 LOAD32_(SIG) { CHARGE
        if (MODE == 6) { mem = ctx.mem; memsize = ctx.memsize; }
        u64 ea = (u64)(u32)fp[ip->b] + (u32)ip->imm;
        if (UNLIKELY(ea + 4 > memsize)) MUSTTAIL return trap(ARGS);
        fp[ip->a] = ld32(mem, ea); NEXT(1); }
    static NOINLINE CC u64 STORE32_(SIG) { CHARGE
        if (MODE == 6) { mem = ctx.mem; memsize = ctx.memsize; }
        u64 ea = (u64)(u32)fp[ip->a] + (u32)ip->imm;
        if (UNLIKELY(ea + 4 > memsize)) MUSTTAIL return trap(ARGS);
        st32(mem, ea, (u32)fp[ip->b]); NEXT(1); }
    static NOINLINE CC u64 BRLTU_(SIG)  { CHARGE
        if (fp[ip->a] < fp[ip->b]) {
            if (MODE == 2) { fuel -= ip->cost; if (UNLIKELY(fuel < 0)) MUSTTAIL return oof(ARGS); }
            if (MODE == 3) { ctx.fuel -= ip->cost; if (UNLIKELY(ctx.fuel < 0)) MUSTTAIL return oof(ARGS); }
            NEXT((short)ip->c); }
        NEXT(1); }
#undef CHARGE
#undef NEXT
    static inline const void *const tab[NOPS] = {
        (void*)HALT_, (void*)CONST_, (void*)ADD_, (void*)ADDI_, (void*)MUL_, (void*)XOR_,
        (void*)SHRUI_, (void*)ANDI_, (void*)SHLI_, (void*)LOAD32_, (void*)STORE32_, (void*)BRLTU_,
    };
    static NOINLINE u64 run(const DIns *ip, u64 *fp, u8 *mem, u64 memsize, i64 fuel)
    { return ((H)ip->h)(ARGS); }
};

static void enc(Ins *p, int n, DIns *out, const void *const *tab)
{
    // loop cost = number of instructions in the loop body (branch target..branch)
    for (int i = 0; i < n; i++) {
        DIns d = {};
        d.h = tab[p[i].op]; d.a = (u16)p[i].a; d.b = (u16)p[i].b;
        switch (p[i].op) {
        case ADD: case MUL: case XOR: d.c = (u16)p[i].c; break;
        case BRLTU: d.c = (u16)(short)(p[i].imm - i); d.cost = (u16)(i - p[i].imm + 1); break;
        default: d.imm = p[i].imm; break;
        }
        out[i] = d;
    }
}

static double now(void)
{
    
#ifdef _WIN32
    long long c, f; QueryPerformanceCounter(&c); QueryPerformanceFrequency(&f); return (double)c / (double)f;
#else
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
#endif
#ifndef _WIN32
    return ts.tv_sec + ts.tv_nsec*1e-9;
#endif
}

int main(int argc, char **argv)
{
    u64 N = argc > 1 ? strtoull(argv[1], 0, 10) : 100000000;
    static u8 mem[65536];
    ctx.mem = mem; ctx.memsize = sizeof(mem);
    Ins pa[32], pm[32];
    int na = prog_alu(pa), nm = prog_mem(pm);
    struct V { const char *name; const void *const *tab; u64 (*run)(const DIns*, u64*, u8*, u64, i64); };
    V vs[] = {
        {"F0 none", S<0>::tab, S<0>::run},
        {"F1 reg/insn", S<1>::tab, S<1>::run},
        {"F2 reg/backedge", S<2>::tab, S<2>::run},
        {"F3 mem/backedge", S<3>::tab, S<3>::run},
        {"F4 mem/insn", S<4>::tab, S<4>::run},
        {"M1 mem-from-ctx", S<6>::tab, S<6>::run},
    };
    printf("%-16s %8s %8s  (ns per VM instruction)\n", "variant", "alu", "mem");
    for (auto &v : vs) {
        static DIns da[32], dm[32];
        enc(pa, na, da, v.tab); enc(pm, nm, dm, v.tab);
        double best[2] = {1e9, 1e9};
        u64 chk[2];
        for (int rep = 0; rep < 3; rep++) {
            for (int prog = 0; prog < 2; prog++) {
                u64 fp[64] = {}; fp[3] = N;
                memset(mem, 0, sizeof(mem));
                ctx.fuel = (i64)1 << 62;
                double t0 = now();
                u64 r = v.run(prog ? dm : da, fp, mem, sizeof(mem), (i64)1 << 62);
                double t = now() - t0;
                double per = t * 1e9 / (double)(N * (prog ? 7 : 6));
                if (per < best[prog]) best[prog] = per;
                chk[prog] = r;
            }
        }
        printf("%-16s %8.3f %8.3f  chk=%llx/%llx\n", v.name, best[0], best[1], chk[0], chk[1]);
    }
    return 0;
}
