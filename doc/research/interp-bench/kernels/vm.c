// A small switch-dispatched bytecode VM (exercises br_table and indirect jumps)
#include "common.h"
enum { PUSH, ADD, SUB, DUP, SWAP, JNZ, DEC, ROT, POP, HALT, MUL, XOR };
static const u8 prog[] = {
    PUSH, 0,            // acc
    PUSH, 200,          // counter (outer loop body runs n times via run loop)
    // loop: acc = acc*3 ^ counter ; counter--
    SWAP, PUSH, 3, MUL, ROT, DUP, ROT, XOR, SWAP, DEC, DUP, JNZ, 4, POP, HALT
};
static u32 exec(u32 seed)
{
    u32 st[64]; int sp = 0; u32 pc = 0;
    st[sp++] = seed;
    for (;;) {
        switch (prog[pc++]) {
        case PUSH: st[sp++] = prog[pc++]; break;
        case ADD: sp--; st[sp-1] += st[sp]; break;
        case SUB: sp--; st[sp-1] -= st[sp]; break;
        case MUL: sp--; st[sp-1] *= st[sp]; break;
        case XOR: sp--; st[sp-1] ^= st[sp]; break;
        case DUP: st[sp] = st[sp-1]; sp++; break;
        case SWAP: { u32 t = st[sp-1]; st[sp-1] = st[sp-2]; st[sp-2] = t; } break;
        case ROT: { u32 t = st[sp-3]; st[sp-3] = st[sp-2]; st[sp-2] = st[sp-1]; st[sp-1] = t; } break;
        case DEC: st[sp-1]--; break;
        case POP: sp--; break;
        case JNZ: { u32 t = prog[pc++]; if (st[--sp]) pc = t; } break;
        case HALT: return st[sp-1] + st[0];
        default: return 0;
        }
    }
}
EXPORT u32 run(i32 n) { u32 s = 0; for (i32 i = 0; i < n; i++) s += exec((u32)i); return s; }
