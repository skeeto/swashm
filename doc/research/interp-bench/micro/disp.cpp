// Dispatch microbenchmark for the swashm interpreter survey.
// Same abstract register program, several encodings and dispatch methods.
//   SWITCH     compact u16 code, switch in a loop
//   CGOTO_IND  compact u16 code, computed goto through a label table
//   CGOTO_DIR  16-byte insns, label address stored in the code (direct threading)
//   TAIL_DIR   16-byte insns, handler function pointer in the code, musttail
//   TAIL_IND   compact u16 code, handler table, musttail
//   TAIL_OFF   8-byte insns: i32 handler offset + 2x u16 operands (+ext word)
//   STACK      Wasm-like stack code, TOS cached in a register, musttail direct
// Build: $CXX -std=c++20 -O2 [-DPN] disp.cpp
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
typedef long iz;

#if defined(PN)
#  define CC __attribute__((preserve_none))
#else
#  define CC
#endif
#define MUSTTAIL __attribute__((musttail))
#define NOINLINE __attribute__((noinline))
#define LIKELY(x) __builtin_expect(!!(x), 1)

enum { HALT, CONST, ADD, ADDI, MUL, XOR, SHRUI, ANDI, SHLI, LOAD32, STORE32, BRLTU, NOPS };

struct Ins { int op, a, b, c; i32 imm; };   // abstract instruction

static u64 trapped;

// ---- abstract programs -------------------------------------------------
static int prog_alu(Ins *p)
{
    int n = 0;
    p[n++] = {CONST, 1, 0, 0, 0};   // i
    p[n++] = {CONST, 2, 0, 0, 0};   // acc
    p[n++] = {CONST, 4, 0, 0, 3};
    int L = n;
    p[n++] = {MUL,   5, 1, 4, 0};
    p[n++] = {ADD,   2, 2, 5, 0};
    p[n++] = {SHRUI, 6, 1, 0, 2};
    p[n++] = {XOR,   2, 2, 6, 0};
    p[n++] = {ADDI,  1, 1, 0, 1};
    p[n++] = {BRLTU, 1, 3, 0, L};   // imm = target index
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

#define BINOP(OPR)  fp[a] = fp[b] OPR fp[c]
static inline u32 ld32(u8 *m, u64 ea) { u32 v; __builtin_memcpy(&v, m + ea, 4); return v; }
static inline void st32(u8 *m, u64 ea, u32 v) { __builtin_memcpy(m + ea, &v, 4); }

// ---- compact u16 encoding: op, a, b, c-or-imm(2 words) ---------------------
// every instruction is 4 u16 words; imm32 occupies words 2..3 (c unused then);
// branch target is a word index stored in imm.
static int enc_compact(Ins *p, int n, u16 *out)
{
    for (int i = 0; i < n; i++) {
        u16 *w = out + 4*i;
        w[0] = (u16)p[i].op; w[1] = (u16)p[i].a; w[2] = (u16)p[i].b;
        w[3] = (u16)p[i].c;
        switch (p[i].op) {
        case CONST: case ADDI: case SHRUI: case ANDI: case SHLI:
        case LOAD32: case STORE32:
            w[2] = (u16)p[i].b; w[3] = (u16)p[i].imm; break;  // imm16 here
        case BRLTU: w[3] = (u16)(4*p[i].imm); break;           // word index
        }
    }
    return 4*n;
}
#define IMM16 ((i32)(short)ip[3])

static NOINLINE u64 run_switch(const u16 *code, u64 *fp, u8 *mem, u64 memsize)
{
    const u16 *ip = code;
    for (;;) {
        u32 a = ip[1], b = ip[2], c = ip[3];
        switch (ip[0]) {
        case HALT:   return fp[a];
        case CONST:  fp[a] = (u64)(i64)IMM16; break;
        case ADD:    BINOP(+); break;
        case ADDI:   fp[a] = fp[b] + (u64)(i64)IMM16; break;
        case MUL:    BINOP(*); break;
        case XOR:    BINOP(^); break;
        case SHRUI:  fp[a] = fp[b] >> (c & 63); break;
        case ANDI:   fp[a] = fp[b] & (u64)(i64)IMM16; break;
        case SHLI:   fp[a] = fp[b] << (c & 63); break;
        case LOAD32: { u64 ea = (u64)(u32)fp[b] + c;
                       if (ea + 4 > memsize) { trapped++; return 0; }
                       fp[a] = ld32(mem, ea); } break;
        case STORE32:{ u64 ea = (u64)(u32)fp[a] + c;
                       if (ea + 4 > memsize) { trapped++; return 0; }
                       st32(mem, ea, (u32)fp[b]); } break;
        case BRLTU:  if (fp[a] < fp[b]) { ip = code + c; continue; } break;
        default: __builtin_unreachable();
        }
        ip += 4;
    }
}

static NOINLINE u64 run_cgoto_ind(const u16 *code, u64 *fp, u8 *mem, u64 memsize)
{
    static void *const tab[NOPS] = {
        &&L_HALT, &&L_CONST, &&L_ADD, &&L_ADDI, &&L_MUL, &&L_XOR, &&L_SHRUI,
        &&L_ANDI, &&L_SHLI, &&L_LOAD32, &&L_STORE32, &&L_BRLTU,
    };
    const u16 *ip = code;
    u32 a, b, c;
#define NEXT(n) do { ip += n; a = ip[1]; b = ip[2]; c = ip[3]; goto *tab[ip[0]]; } while (0)
    NEXT(0);
L_HALT:   return fp[a];
L_CONST:  fp[a] = (u64)(i64)IMM16; NEXT(4);
L_ADD:    BINOP(+); NEXT(4);
L_ADDI:   fp[a] = fp[b] + (u64)(i64)IMM16; NEXT(4);
L_MUL:    BINOP(*); NEXT(4);
L_XOR:    BINOP(^); NEXT(4);
L_SHRUI:  fp[a] = fp[b] >> (c & 63); NEXT(4);
L_ANDI:   fp[a] = fp[b] & (u64)(i64)IMM16; NEXT(4);
L_SHLI:   fp[a] = fp[b] << (c & 63); NEXT(4);
L_LOAD32: { u64 ea = (u64)(u32)fp[b] + c;
            if (ea + 4 > memsize) { trapped++; return 0; }
            fp[a] = ld32(mem, ea); } NEXT(4);
L_STORE32:{ u64 ea = (u64)(u32)fp[a] + c;
            if (ea + 4 > memsize) { trapped++; return 0; }
            st32(mem, ea, (u32)fp[b]); } NEXT(4);
L_BRLTU:  if (fp[a] < fp[b]) { ip = code + c; NEXT(0); } NEXT(4);
#undef NEXT
}

// ---- direct threaded, 16-byte insns: [addr][a:16 b:16 c:16 | imm32 in hi] ----
struct DIns { const void *h; u16 a, b; union { struct { u16 c, pad; }; i32 imm; }; };
static_assert(sizeof(DIns) == 8 + sizeof(void *));

static u64 run_cgoto_dir(const DIns *code, u64 *fp, u8 *mem, u64 memsize, const void ***labels)
{
    static const void *tab[NOPS] = {
        &&L_HALT, &&L_CONST, &&L_ADD, &&L_ADDI, &&L_MUL, &&L_XOR, &&L_SHRUI,
        &&L_ANDI, &&L_SHLI, &&L_LOAD32, &&L_STORE32, &&L_BRLTU,
    };
    if (labels) { *labels = tab; return 0; }
    const DIns *ip = code;
#define NEXT(n) do { ip += n; goto *ip->h; } while (0)
    NEXT(0);
L_HALT:   return fp[ip->a];
L_CONST:  fp[ip->a] = (u64)(i64)ip->imm; NEXT(1);
L_ADD:    fp[ip->a] = fp[ip->b] + fp[ip->c]; NEXT(1);
L_ADDI:   fp[ip->a] = fp[ip->b] + (u64)(i64)ip->imm; NEXT(1);
L_MUL:    fp[ip->a] = fp[ip->b] * fp[ip->c]; NEXT(1);
L_XOR:    fp[ip->a] = fp[ip->b] ^ fp[ip->c]; NEXT(1);
L_SHRUI:  fp[ip->a] = fp[ip->b] >> (ip->imm & 63); NEXT(1);
L_ANDI:   fp[ip->a] = fp[ip->b] & (u64)(i64)ip->imm; NEXT(1);
L_SHLI:   fp[ip->a] = fp[ip->b] << (ip->imm & 63); NEXT(1);
L_LOAD32: { u64 ea = (u64)(u32)fp[ip->b] + (u32)ip->imm;
            if (ea + 4 > memsize) { trapped++; return 0; }
            fp[ip->a] = ld32(mem, ea); } NEXT(1);
L_STORE32:{ u64 ea = (u64)(u32)fp[ip->a] + (u32)ip->imm;
            if (ea + 4 > memsize) { trapped++; return 0; }
            st32(mem, ea, (u32)fp[ip->b]); } NEXT(1);
L_BRLTU:  if (fp[ip->a] < fp[ip->b]) { ip = code + ip->imm; NEXT(0); } NEXT(1);
#undef NEXT
}

static void enc_direct(Ins *p, int n, DIns *out, const void *const *tab)
{
    for (int i = 0; i < n; i++) {
        DIns d = {};
        d.h = tab[p[i].op]; d.a = (u16)p[i].a; d.b = (u16)p[i].b;
        switch (p[i].op) {
        case ADD: case MUL: case XOR: d.c = (u16)p[i].c; d.pad = 0; break;
        default: d.imm = p[i].imm; break;
        }
        out[i] = d;
    }
}

// ---- tail-call threaded handlers --------------------------------------------
#define TSIG const DIns *ip, u64 *fp, u8 *mem, u64 memsize
#define TARGS ip, fp, mem, memsize
typedef CC u64 (*THandler)(TSIG);
#define TNEXT(n) do { ip += n; MUSTTAIL return ((THandler)ip->h)(TARGS); } while (0)
static const DIns *tcode;   // for absolute branch targets (only used by BRLTU)

#define TOP(NAME) static NOINLINE CC u64 t_##NAME(TSIG)
TOP(HALT)   { return fp[ip->a]; }
TOP(CONST)  { fp[ip->a] = (u64)(i64)ip->imm; TNEXT(1); }
TOP(ADD)    { fp[ip->a] = fp[ip->b] + fp[ip->c]; TNEXT(1); }
TOP(ADDI)   { fp[ip->a] = fp[ip->b] + (u64)(i64)ip->imm; TNEXT(1); }
TOP(MUL)    { fp[ip->a] = fp[ip->b] * fp[ip->c]; TNEXT(1); }
TOP(XOR)    { fp[ip->a] = fp[ip->b] ^ fp[ip->c]; TNEXT(1); }
TOP(SHRUI)  { fp[ip->a] = fp[ip->b] >> (ip->imm & 63); TNEXT(1); }
TOP(ANDI)   { fp[ip->a] = fp[ip->b] & (u64)(i64)ip->imm; TNEXT(1); }
TOP(SHLI)   { fp[ip->a] = fp[ip->b] << (ip->imm & 63); TNEXT(1); }
static NOINLINE CC u64 t_trap(TSIG) { trapped++; return 0; }
TOP(LOAD32) { u64 ea = (u64)(u32)fp[ip->b] + (u32)ip->imm;
              if (ea + 4 > memsize) MUSTTAIL return t_trap(TARGS);
              fp[ip->a] = ld32(mem, ea); TNEXT(1); }
TOP(STORE32){ u64 ea = (u64)(u32)fp[ip->a] + (u32)ip->imm;
              if (ea + 4 > memsize) MUSTTAIL return t_trap(TARGS);
              st32(mem, ea, (u32)fp[ip->b]); TNEXT(1); }
// relative branch: imm = delta in instructions
TOP(BRLTU)  { if (fp[ip->a] < fp[ip->b]) TNEXT(ip->imm); TNEXT(1); }
static const void *const ttab[NOPS] = {
    (void*)t_HALT, (void*)t_CONST, (void*)t_ADD, (void*)t_ADDI, (void*)t_MUL,
    (void*)t_XOR, (void*)t_SHRUI, (void*)t_ANDI, (void*)t_SHLI, (void*)t_LOAD32,
    (void*)t_STORE32, (void*)t_BRLTU,
};
static NOINLINE u64 run_tail_dir(const DIns *code, u64 *fp, u8 *mem, u64 memsize)
{
    const DIns *ip = code;
    return ((THandler)ip->h)(TARGS);
}

// ---- tail-call, compact code, handler table (indirect threading) -----------
#define CSIG const u16 *ip, u64 *fp, u8 *mem, u64 memsize, const void *const *tab
#define CARGS ip, fp, mem, memsize, tab
typedef CC u64 (*CHandler)(CSIG);
#define CNEXT(n) do { ip += n; MUSTTAIL return ((CHandler)tab[ip[0]])(CARGS); } while (0)
#define COP(NAME) static NOINLINE CC u64 c_##NAME(CSIG)
#define CA ip[1]
#define CB ip[2]
#define CC_ ip[3]
COP(HALT)   { return fp[CA]; }
COP(CONST)  { fp[CA] = (u64)(i64)IMM16; CNEXT(4); }
COP(ADD)    { fp[CA] = fp[CB] + fp[CC_]; CNEXT(4); }
COP(ADDI)   { fp[CA] = fp[CB] + (u64)(i64)IMM16; CNEXT(4); }
COP(MUL)    { fp[CA] = fp[CB] * fp[CC_]; CNEXT(4); }
COP(XOR)    { fp[CA] = fp[CB] ^ fp[CC_]; CNEXT(4); }
COP(SHRUI)  { fp[CA] = fp[CB] >> (CC_ & 63); CNEXT(4); }
COP(ANDI)   { fp[CA] = fp[CB] & (u64)(i64)IMM16; CNEXT(4); }
COP(SHLI)   { fp[CA] = fp[CB] << (CC_ & 63); CNEXT(4); }
static NOINLINE CC u64 c_trap(CSIG) { trapped++; return 0; }
COP(LOAD32) { u64 ea = (u64)(u32)fp[CB] + CC_;
              if (ea + 4 > memsize) MUSTTAIL return c_trap(CARGS);
              fp[CA] = ld32(mem, ea); CNEXT(4); }
COP(STORE32){ u64 ea = (u64)(u32)fp[CA] + CC_;
              if (ea + 4 > memsize) MUSTTAIL return c_trap(CARGS);
              st32(mem, ea, (u32)fp[CB]); CNEXT(4); }
// relative: c = signed word delta
COP(BRLTU)  { if (fp[CA] < fp[CB]) CNEXT((short)CC_); CNEXT(4); }
static const void *const ctab[NOPS] = {
    (void*)c_HALT, (void*)c_CONST, (void*)c_ADD, (void*)c_ADDI, (void*)c_MUL,
    (void*)c_XOR, (void*)c_SHRUI, (void*)c_ANDI, (void*)c_SHLI, (void*)c_LOAD32,
    (void*)c_STORE32, (void*)c_BRLTU,
};
static NOINLINE u64 run_tail_ind(const u16 *code, u64 *fp, u8 *mem, u64 memsize)
{
    const u16 *ip = code;
    const void *const *tab = ctab;
    return ((CHandler)tab[ip[0]])(CARGS);
}

// ---- tail-call, 8-byte insns with a 32-bit handler offset --------------------
// word: [i32 handler offset from t8_base][u16 a][u16 b]; three-operand and imm
// forms take a second 8-byte word: [u16 c][u16 pad][i32 imm]
struct OIns { i32 off; u16 a, b; };
static_assert(sizeof(OIns) == 8);
#define OSIG const OIns *ip, u64 *fp, u8 *mem, u64 memsize, char *base
#define OARGS ip, fp, mem, memsize, base
typedef CC u64 (*OHandler)(OSIG);
#define ONEXT(n) do { ip += n; MUSTTAIL return ((OHandler)(base + ip->off))(OARGS); } while (0)
#define OOP(NAME) static NOINLINE CC u64 o_##NAME(OSIG)
#define OC  (*(const u16 *)(ip + 1))
#define OIMM (*(const i32 *)((const char *)(ip + 1) + 4))
OOP(HALT)   { return fp[ip->a]; }
OOP(CONST)  { fp[ip->a] = (u64)(i64)OIMM; ONEXT(2); }
OOP(ADD)    { fp[ip->a] = fp[ip->b] + fp[OC]; ONEXT(2); }
OOP(ADDI)   { fp[ip->a] = fp[ip->b] + (u64)(i64)OIMM; ONEXT(2); }
OOP(MUL)    { fp[ip->a] = fp[ip->b] * fp[OC]; ONEXT(2); }
OOP(XOR)    { fp[ip->a] = fp[ip->b] ^ fp[OC]; ONEXT(2); }
OOP(SHRUI)  { fp[ip->a] = fp[ip->b] >> (OIMM & 63); ONEXT(2); }
OOP(ANDI)   { fp[ip->a] = fp[ip->b] & (u64)(i64)OIMM; ONEXT(2); }
OOP(SHLI)   { fp[ip->a] = fp[ip->b] << (OIMM & 63); ONEXT(2); }
static NOINLINE CC u64 o_trap(OSIG) { trapped++; return 0; }
OOP(LOAD32) { u64 ea = (u64)(u32)fp[ip->b] + (u32)OIMM;
              if (ea + 4 > memsize) MUSTTAIL return o_trap(OARGS);
              fp[ip->a] = ld32(mem, ea); ONEXT(2); }
OOP(STORE32){ u64 ea = (u64)(u32)fp[ip->a] + (u32)OIMM;
              if (ea + 4 > memsize) MUSTTAIL return o_trap(OARGS);
              st32(mem, ea, (u32)fp[ip->b]); ONEXT(2); }
OOP(BRLTU)  { if (fp[ip->a] < fp[ip->b]) ONEXT(OIMM); ONEXT(2); }
static NOINLINE CC u64 o_base(OSIG) { return 0; }
static const void *const otab[NOPS] = {
    (void*)o_HALT, (void*)o_CONST, (void*)o_ADD, (void*)o_ADDI, (void*)o_MUL,
    (void*)o_XOR, (void*)o_SHRUI, (void*)o_ANDI, (void*)o_SHLI, (void*)o_LOAD32,
    (void*)o_STORE32, (void*)o_BRLTU,
};
static void enc_off(Ins *p, int n, OIns *out)
{
    char *base = (char *)(void *)o_base;
    for (int i = 0; i < n; i++) {
        OIns *w = out + 2*i;
        w[0].off = (i32)((char *)otab[p[i].op] - base);
        w[0].a = (u16)p[i].a; w[0].b = (u16)p[i].b;
        u16 *x = (u16 *)(w + 1);
        x[0] = (u16)p[i].c; x[1] = 0;
        i32 imm = p[i].imm;
        if (p[i].op == BRLTU) imm = 2*(imm - i);
        memcpy((char *)(w + 1) + 4, &imm, 4);
    }
}
static NOINLINE u64 run_tail_off(const OIns *code, u64 *fp, u8 *mem, u64 memsize)
{
    const OIns *ip = code;
    char *base = (char *)(void *)o_base;
    return ((OHandler)(base + ip->off))(OARGS);
}

// ---- stack machine with TOS in a register (Wasm-like code for prog_alu) -----
enum { S_LGET, S_LSET, S_LTEE, S_CONST, S_ADD, S_MUL, S_SHRU, S_XOR, S_LTU, S_BRIF, S_HALT };
struct SIns { const void *h; i64 x; };
#define SSIG const SIns *ip, u64 *sp, u64 *fp, u64 tos
#define SARGS ip, sp, fp, tos
typedef CC u64 (*SHandler)(SSIG);
#define SNEXT(n) do { ip += n; MUSTTAIL return ((SHandler)ip->h)(SARGS); } while (0)
#define SOP(NAME) static NOINLINE CC u64 s_##NAME(SSIG)
SOP(LGET)  { *++sp = tos; tos = fp[ip->x]; SNEXT(1); }
SOP(LSET)  { fp[ip->x] = tos; tos = *sp--; SNEXT(1); }
SOP(LTEE)  { fp[ip->x] = tos; SNEXT(1); }
SOP(CONST) { *++sp = tos; tos = (u64)ip->x; SNEXT(1); }
SOP(ADD)   { tos = *sp-- + tos; SNEXT(1); }
SOP(MUL)   { tos = *sp-- * tos; SNEXT(1); }
SOP(SHRU)  { tos = *sp-- >> (tos & 63); SNEXT(1); }
SOP(XOR)   { tos = *sp-- ^ tos; SNEXT(1); }
SOP(LTU)   { tos = *sp-- < tos; SNEXT(1); }
SOP(BRIF)  { u64 c = tos; tos = *sp--; if (c) SNEXT(ip->x); SNEXT(1); }
SOP(HALT)  { return fp[ip->x]; }
static const void *const stab[] = {
    (void*)s_LGET, (void*)s_LSET, (void*)s_LTEE, (void*)s_CONST, (void*)s_ADD,
    (void*)s_MUL, (void*)s_SHRU, (void*)s_XOR, (void*)s_LTU, (void*)s_BRIF, (void*)s_HALT,
};
static int prog_stack(SIns *p)
{
    // i=fp[1], acc=fp[2], n=fp[3]
    int n = 0;
#define E(OP, X) (p[n].h = stab[OP], p[n].x = (X), n++)
    E(S_CONST, 0); E(S_LSET, 1);
    E(S_CONST, 0); E(S_LSET, 2);
    int L = n;
    E(S_LGET, 1); E(S_CONST, 3); E(S_MUL, 0); E(S_LGET, 2); E(S_ADD, 0); E(S_LSET, 2);
    E(S_LGET, 2); E(S_LGET, 1); E(S_CONST, 2); E(S_SHRU, 0); E(S_XOR, 0); E(S_LSET, 2);
    E(S_LGET, 1); E(S_CONST, 1); E(S_ADD, 0); E(S_LTEE, 1); E(S_LGET, 3); E(S_LTU, 0);
    E(S_BRIF, 0); p[n-1].x = L - (n-1);
    E(S_HALT, 2);
#undef E
    return n;
}
static NOINLINE u64 run_stack(const SIns *code, u64 *fp)
{
    u64 stk[64];
    const SIns *ip = code; u64 *sp = stk; u64 tos = 0;
    return ((SHandler)ip->h)(SARGS);
}

// ------------------------------------------------------------------------------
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
    u64 memsize = sizeof(mem);
    Ins pa[32], pm[32];
    int na = prog_alu(pa), nm = prog_mem(pm);
    static u16 ca[256], cm[256];
    enc_compact(pa, na, ca); enc_compact(pm, nm, cm);
    // compact encoding uses relative branches for tail_ind; build separate copies
    static u16 ca_rel[256], cm_rel[256];
    memcpy(ca_rel, ca, sizeof(ca)); memcpy(cm_rel, cm, sizeof(cm));
    for (int i = 0; i < na; i++) if (pa[i].op == BRLTU) ca_rel[4*i+3] = (u16)(short)(4*(pa[i].imm - i));
    for (int i = 0; i < nm; i++) if (pm[i].op == BRLTU) cm_rel[4*i+3] = (u16)(short)(4*(pm[i].imm - i));
    const void **ltab; run_cgoto_dir(0, 0, 0, 0, &ltab);
    static DIns da[32], dm[32], ta[32], tm[32];
    enc_direct(pa, na, da, ltab); enc_direct(pm, nm, dm, ltab);
    enc_direct(pa, na, ta, ttab); enc_direct(pm, nm, tm, ttab);
    for (int i = 0; i < na; i++) if (pa[i].op == BRLTU) ta[i].imm = pa[i].imm - i;
    for (int i = 0; i < nm; i++) if (pm[i].op == BRLTU) tm[i].imm = pm[i].imm - i;
    static OIns oa[64], om[64];
    enc_off(pa, na, oa); enc_off(pm, nm, om);
    static SIns sa[64];
    prog_stack(sa);

    struct { const char *name; int kind; } vs[] = {
        {"switch", 0}, {"cgoto_ind", 1}, {"cgoto_dir", 2}, {"tail_dir", 3},
        {"tail_ind", 4}, {"tail_off", 5}, {"stack_tos", 6},
    };
    printf("%-10s %8s %8s   (ns per VM instruction; alu=6 insn/iter, mem=7 insn/iter, stack=19 insn/iter)\n", "variant", "alu", "mem");
    for (auto &v : vs) {
        double best[2] = {1e9, 1e9};
        u64 chk[2] = {0, 0};
        for (int rep = 0; rep < 3; rep++) {
            for (int prog = 0; prog < 2; prog++) {
                if (v.kind == 6 && prog == 1) continue;
                u64 fp[64] = {}; fp[3] = N;
                memset(mem, 0, sizeof(mem));
                double t0 = now();
                u64 r = 0;
                switch (v.kind) {
                case 0: r = run_switch(prog ? cm : ca, fp, mem, memsize); break;
                case 1: r = run_cgoto_ind(prog ? cm : ca, fp, mem, memsize); break;
                case 2: r = run_cgoto_dir(prog ? dm : da, fp, mem, memsize, 0); break;
                case 3: r = run_tail_dir(prog ? tm : ta, fp, mem, memsize); break;
                case 4: r = run_tail_ind(prog ? cm_rel : ca_rel, fp, mem, memsize); break;
                case 5: r = run_tail_off(prog ? om : oa, fp, mem, memsize); break;
                case 6: r = run_stack(sa, fp); break;
                }
                double t = now() - t0;
                double per = t * 1e9 / (double)(N * (v.kind == 6 ? 19 : prog ? 7 : 6));
                if (per < best[prog]) best[prog] = per;
                chk[prog] = r;
            }
        }
        if (v.kind == 6) printf("%-10s %8.3f %8s   chk=%llx\n", v.name, best[0], "-", chk[0]);
        else printf("%-10s %8.3f %8.3f   chk=%llx/%llx\n", v.name, best[0], best[1], chk[0], chk[1]);
    }
    if (trapped) printf("trapped %llu\n", trapped);
    return 0;
}
