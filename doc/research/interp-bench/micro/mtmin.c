/* Minimal musttail direct-threading test without headers. */
typedef unsigned long long u64;
typedef unsigned short u16;
#if defined(PN)
#  define CC __attribute__((preserve_none))
#else
#  define CC
#endif
#define MUSTTAIL __attribute__((musttail))
struct Ins;
typedef CC u64 (*Handler)(const struct Ins *ip, u64 *fp, char *mem, void *ctx);
struct Ins { Handler h; u16 a, b, c, d; };
#define NEXT(n) do { ip += (n); MUSTTAIL return ip->h(ip, fp, mem, ctx); } while (0)
CC u64 op_halt(const struct Ins *ip, u64 *fp, char *mem, void *ctx) { return fp[ip->a]; }
CC u64 op_add(const struct Ins *ip, u64 *fp, char *mem, void *ctx) { fp[ip->a] = fp[ip->b] + fp[ip->c]; NEXT(1); }
CC u64 op_brlt(const struct Ins *ip, u64 *fp, char *mem, void *ctx) { if (fp[ip->a] < fp[ip->b]) NEXT((short)ip->c); NEXT(1); }
static CC u64 slow(const struct Ins *ip, u64 *fp, char *mem, void *ctx);
CC u64 op_load(const struct Ins *ip, u64 *fp, char *mem, void *ctx) {
    u64 ea = (u64)(unsigned)fp[ip->b] + ip->c;
    if (ea + 4 > *(u64 *)ctx) MUSTTAIL return slow(ip, fp, mem, ctx);
    unsigned v; __builtin_memcpy(&v, mem + ea, 4); fp[ip->a] = v; NEXT(1); }
static CC u64 slow(const struct Ins *ip, u64 *fp, char *mem, void *ctx) { return ~0ull; }
u64 run(const struct Ins *ip, u64 *fp, char *mem, void *ctx) { return ip->h(ip, fp, mem, ctx); }
