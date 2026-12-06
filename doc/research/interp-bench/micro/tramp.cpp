// Fallback dispatch for targets without musttail (PowerPC, MIPS, old compilers):
// handlers return the next ip to a driver loop ("call threading" / trampoline).
//  tail_dir  musttail direct threading (reference, same as disp.cpp)
//  tramp_arg trampoline; fp/mem/memsize passed as arguments, handler returns next ip
//  tramp_ctx trampoline; handler loads fp/mem/memsize from a state struct (fp may
//            change at calls, so a real fallback must reload it)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
extern "C" __declspec(dllimport) int __stdcall QueryPerformanceCounter(long long *);
extern "C" __declspec(dllimport) int __stdcall QueryPerformanceFrequency(long long *);
#endif
typedef unsigned char u8; typedef unsigned short u16; typedef unsigned int u32;
typedef int i32; typedef unsigned long long u64; typedef long long i64;
#define MUSTTAIL __attribute__((musttail))
#define NOINLINE __attribute__((noinline))
enum { HALT, CONST, ADD, ADDI, MUL, XOR, SHRUI, ANDI, SHLI, LOAD32, STORE32, BRLTU, NOPS };
struct Ins { int op, a, b, c; i32 imm; };
struct DIns { const void *h; u16 a, b; union { struct { u16 c, pad; }; i32 imm; }; };
static int prog_alu(Ins *p) { int n = 0;
    p[n++] = {CONST,1,0,0,0}; p[n++] = {CONST,2,0,0,0}; p[n++] = {CONST,4,0,0,3}; int L = n;
    p[n++] = {MUL,5,1,4,0}; p[n++] = {ADD,2,2,5,0}; p[n++] = {SHRUI,6,1,0,2}; p[n++] = {XOR,2,2,6,0};
    p[n++] = {ADDI,1,1,0,1}; p[n++] = {BRLTU,1,3,0,L}; p[n++] = {HALT,2,0,0,0}; return n; }
static int prog_mem(Ins *p) { int n = 0;
    p[n++] = {CONST,1,0,0,0}; int L = n;
    p[n++] = {ANDI,5,1,0,0x3fff}; p[n++] = {SHLI,5,5,0,2}; p[n++] = {LOAD32,6,5,0,0}; p[n++] = {ADD,6,6,1,0};
    p[n++] = {STORE32,5,6,0,0}; p[n++] = {ADDI,1,1,0,1}; p[n++] = {BRLTU,1,3,0,L}; p[n++] = {HALT,6,0,0,0}; return n; }
static inline u32 ld32(u8 *m, u64 ea) { u32 v; __builtin_memcpy(&v, m + ea, 4); return v; }
static inline void st32(u8 *m, u64 ea, u32 v) { __builtin_memcpy(m + ea, &v, 4); }
static u64 result, trapped;

#define BODIES(NEXT, TRAP, HALTRET) \
  OP(HALT)   { HALTRET(fp[ip->a]); } \
  OP(CONST)  { fp[ip->a] = (u64)(i64)ip->imm; NEXT(1); } \
  OP(ADD)    { fp[ip->a] = fp[ip->b] + fp[ip->c]; NEXT(1); } \
  OP(ADDI)   { fp[ip->a] = fp[ip->b] + (u64)(i64)ip->imm; NEXT(1); } \
  OP(MUL)    { fp[ip->a] = fp[ip->b] * fp[ip->c]; NEXT(1); } \
  OP(XOR)    { fp[ip->a] = fp[ip->b] ^ fp[ip->c]; NEXT(1); } \
  OP(SHRUI)  { fp[ip->a] = fp[ip->b] >> (ip->imm & 63); NEXT(1); } \
  OP(ANDI)   { fp[ip->a] = fp[ip->b] & (u64)(i64)ip->imm; NEXT(1); } \
  OP(SHLI)   { fp[ip->a] = fp[ip->b] << (ip->imm & 63); NEXT(1); } \
  OP(LOAD32) { u64 ea = (u64)(u32)fp[ip->b] + (u32)ip->imm; if (ea + 4 > memsize) TRAP; \
               fp[ip->a] = ld32(mem, ea); NEXT(1); } \
  OP(STORE32){ u64 ea = (u64)(u32)fp[ip->a] + (u32)ip->imm; if (ea + 4 > memsize) TRAP; \
               st32(mem, ea, (u32)fp[ip->b]); NEXT(1); } \
  OP(BRLTU)  { if (fp[ip->a] < fp[ip->b]) NEXT(ip->imm); NEXT(1); }

// musttail reference
namespace T {
#define SIG const DIns *ip, u64 *fp, u8 *mem, u64 memsize
typedef u64 (*H)(SIG);
static NOINLINE u64 trap(SIG) { trapped++; return 0; }
#define OP(N) static NOINLINE u64 N##_(SIG)
#define NX(n) do { ip += (n); MUSTTAIL return ((H)ip->h)(ip, fp, mem, memsize); } while (0)
#define TR MUSTTAIL return trap(ip, fp, mem, memsize)
#define HR(v) return v
BODIES(NX, TR, HR)
#undef OP
#undef NX
#undef TR
#undef HR
#undef SIG
static const void *const tab[NOPS] = {(void*)HALT_,(void*)CONST_,(void*)ADD_,(void*)ADDI_,(void*)MUL_,(void*)XOR_,(void*)SHRUI_,(void*)ANDI_,(void*)SHLI_,(void*)LOAD32_,(void*)STORE32_,(void*)BRLTU_};
static NOINLINE u64 run(const DIns *ip, u64 *fp, u8 *mem, u64 memsize) { return ((H)ip->h)(ip, fp, mem, memsize); }
}
// trampoline, state as arguments
namespace A {
#define SIG const DIns *ip, u64 *fp, u8 *mem, u64 memsize
typedef const DIns *(*H)(SIG);
#define OP(N) static NOINLINE const DIns *N##_(SIG)
#define NX(n) return ip + (n)
#define TR do { trapped++; return 0; } while (0)
#define HR(v) do { result = (v); return 0; } while (0)
BODIES(NX, TR, HR)
#undef OP
#undef NX
#undef TR
#undef HR
#undef SIG
static const void *const tab[NOPS] = {(void*)HALT_,(void*)CONST_,(void*)ADD_,(void*)ADDI_,(void*)MUL_,(void*)XOR_,(void*)SHRUI_,(void*)ANDI_,(void*)SHLI_,(void*)LOAD32_,(void*)STORE32_,(void*)BRLTU_};
static NOINLINE u64 run(const DIns *ip, u64 *fp, u8 *mem, u64 memsize) { while (ip) ip = ((H)ip->h)(ip, fp, mem, memsize); return result; }
}
// trampoline, state in a struct (reloaded by every handler)
namespace C {
struct St { u64 *fp; u8 *mem; u64 memsize; };
#define SIG const DIns *ip, St *st
typedef const DIns *(*H)(SIG);
#define OP(N) static NOINLINE const DIns *N##_(SIG)
#define NX(n) return ip + (n)
#define TR do { trapped++; return 0; } while (0)
#define HR(v) do { result = (v); return 0; } while (0)
#define fp (st->fp)
#define mem (st->mem)
#define memsize (st->memsize)
BODIES(NX, TR, HR)
#undef fp
#undef mem
#undef memsize
#undef OP
#undef NX
#undef TR
#undef HR
#undef SIG
static const void *const tab[NOPS] = {(void*)HALT_,(void*)CONST_,(void*)ADD_,(void*)ADDI_,(void*)MUL_,(void*)XOR_,(void*)SHRUI_,(void*)ANDI_,(void*)SHLI_,(void*)LOAD32_,(void*)STORE32_,(void*)BRLTU_};
static NOINLINE u64 run(const DIns *ip, u64 *fp, u8 *mem, u64 memsize) { St st = {fp, mem, memsize}; while (ip) ip = ((H)ip->h)(ip, &st); return result; }
}
static void enc(Ins *p, int n, DIns *out, const void *const *tab)
{
    for (int i = 0; i < n; i++) {
        DIns d = {}; d.h = tab[p[i].op]; d.a = (u16)p[i].a; d.b = (u16)p[i].b;
        switch (p[i].op) {
        case ADD: case MUL: case XOR: d.c = (u16)p[i].c; break;
        case BRLTU: d.imm = p[i].imm - i; break;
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
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec + ts.tv_nsec*1e-9;
#endif
}
int main(int argc, char **argv)
{
    u64 N = argc > 1 ? strtoull(argv[1], 0, 10) : 100000000;
    static u8 mem[65536];
    Ins pa[32], pm[32]; int na = prog_alu(pa), nm = prog_mem(pm);
    struct V { const char *name; const void *const *tab; u64 (*run)(const DIns*, u64*, u8*, u64); } vs[] = {
        {"tail_dir", T::tab, T::run}, {"tramp_arg", A::tab, A::run}, {"tramp_ctx", C::tab, C::run} };
    printf("%-10s %8s %8s  (ns per VM instruction)\n", "variant", "alu", "mem");
    for (auto &v : vs) {
        static DIns da[32], dm[32]; enc(pa, na, da, v.tab); enc(pm, nm, dm, v.tab);
        double best[2] = {1e9, 1e9}; u64 chk[2] = {};
        for (int rep = 0; rep < 3; rep++) for (int prog = 0; prog < 2; prog++) {
            u64 fp[64] = {}; fp[3] = N; memset(mem, 0, sizeof(mem));
            double t0 = now(); u64 r = v.run(prog ? dm : da, fp, mem, sizeof(mem)); double t = now() - t0;
            double per = t * 1e9 / (double)(N * (prog ? 7 : 6)); if (per < best[prog]) best[prog] = per; chk[prog] = r;
        }
        printf("%-10s %8.3f %8.3f  chk=%llx/%llx\n", v.name, best[0], best[1], chk[0], chk[1]);
    }
    return 0;
}
