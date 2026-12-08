// h_int.inc: integer handlers
//
// Included by run() in interp.cpp. Handlers use run()'s registers, its
// scratch variables and its macros only, and follow §7.7: operands are
// read before the destination is written, every slot write is 64 bits
// (i32 results zero-extended), and every read truncates again. Signed
// arithmetic goes through unsigned types, so it wraps. Shift and rotate
// counts are masked; division checks zero first, then INT_MIN / -1, and
// rem_s by -1 gives 0 without dividing (§7.8, EX §1.1).
//
// Immediate forms (DAI) take the right operand from ri.i, sign-extended
// for i64. Compare+branch ops (BRC, BRCI) charge the taken edge's cost
// from the branch cell, cell 2, or the fall cost from r.c, then go: they
// decide, then charge, so a refuel reruns them whole (§6.6). BRCI's
// imm16 in r.b is sign-extended to the compared width, for unsigned
// relations too. Owner: M2 alu.
//
// This is free and unencumbered software released into the public domain.

// i32

L_I32EQZ:
    OD = !(u32)OA;
    NEXT(2);
L_I32EQ:
    OD = (u32)OA == (u32)OB;
    NEXT(2);
L_I32NE:
    OD = (u32)OA != (u32)OB;
    NEXT(2);
L_I32LTS:
    OD = (i32)OA < (i32)OB;
    NEXT(2);
L_I32LTU:
    PUT((u32)OA < (u32)OB);
    PUTNEXT(2);
L_I32GTS:
    OD = (i32)OA > (i32)OB;
    NEXT(2);
L_I32GTU:
    OD = (u32)OA > (u32)OB;
    NEXT(2);
L_I32LES:
    OD = (i32)OA <= (i32)OB;
    NEXT(2);
L_I32LEU:
    OD = (u32)OA <= (u32)OB;
    NEXT(2);
L_I32GES:
    OD = (i32)OA >= (i32)OB;
    NEXT(2);
L_I32GEU:
    OD = (u32)OA >= (u32)OB;
    NEXT(2);
L_I32CLZ:
    OD = (u32)OA ? (u32)__builtin_clz((u32)OA) : 32;
    NEXT(2);
L_I32CTZ:
    OD = (u32)OA ? (u32)__builtin_ctz((u32)OA) : 32;
    NEXT(2);
L_I32POPCNT:
    OD = (u32)__builtin_popcount((u32)OA);
    NEXT(2);
L_I32ADD:
    PUT((u32)OA + (u32)OB);
    PUTNEXT(2);
L_I32SUB:
    OD = (u32)OA - (u32)OB;
    NEXT(2);
L_I32MUL:
    PUT((u32)OA * (u32)OB);
    PUTNEXT(2);
L_I32DIVS:
    if (!(u32)OB) TRAP(SWASHM_TRAP_DIVZERO);
    if ((u32)OA==0x80000000u && (i32)OB==-1) TRAP(SWASHM_TRAP_OVERFLOW);
    OD = (u32)((i32)OA / (i32)OB);
    NEXT(2);
L_I32DIVU:
    if (!(u32)OB) TRAP(SWASHM_TRAP_DIVZERO);
    OD = (u32)OA / (u32)OB;
    NEXT(2);
L_I32REMS:
    if (!(u32)OB) TRAP(SWASHM_TRAP_DIVZERO);
    OD = (i32)OB==-1 ? 0 : (u32)((i32)OA % (i32)OB);
    NEXT(2);
L_I32REMU:
    if (!(u32)OB) TRAP(SWASHM_TRAP_DIVZERO);
    OD = (u32)OA % (u32)OB;
    NEXT(2);
L_I32AND:
    PUT((u32)OA & (u32)OB);
    PUTNEXT(2);
L_I32OR:
    OD = (u32)OA | (u32)OB;
    NEXT(2);
L_I32XOR:
    PUT((u32)OA ^ (u32)OB);
    PUTNEXT(2);
L_I32SHL:
    OD = (u32)OA << (OB & 31);
    NEXT(2);
L_I32SHRS:
    OD = (u32)((i32)OA >> (OB & 31));
    NEXT(2);
L_I32SHRU:
    OD = (u32)OA >> (OB & 31);
    NEXT(2);
L_I32ROTL:
    OD = (u32)OA<<(OB & 31) | (u32)OA>>(-OB & 31);
    NEXT(2);
L_I32ROTR:
    OD = (u32)OA>>(OB & 31) | (u32)OA<<(-OB & 31);
    NEXT(2);

// i32 with an imm32 right operand

L_I32ADDI:
    PUT((u32)OA + (u32)ip[1].ri.i);
    PUTNEXT(2);
L_I32MULI:
    OD = (u32)OA * (u32)ip[1].ri.i;
    NEXT(2);
L_I32DIVSI:
    if (!ip[1].ri.i) TRAP(SWASHM_TRAP_DIVZERO);
    if ((u32)OA==0x80000000u && ip[1].ri.i==-1) TRAP(SWASHM_TRAP_OVERFLOW);
    OD = (u32)((i32)OA / ip[1].ri.i);
    NEXT(2);
L_I32DIVUI:
    if (!ip[1].ri.i) TRAP(SWASHM_TRAP_DIVZERO);
    OD = (u32)OA / (u32)ip[1].ri.i;
    NEXT(2);
L_I32REMSI:
    if (!ip[1].ri.i) TRAP(SWASHM_TRAP_DIVZERO);
    OD = ip[1].ri.i==-1 ? 0 : (u32)((i32)OA % ip[1].ri.i);
    NEXT(2);
L_I32REMUI:
    if (!ip[1].ri.i) TRAP(SWASHM_TRAP_DIVZERO);
    OD = (u32)OA % (u32)ip[1].ri.i;
    NEXT(2);
L_I32ANDI:
    PUT((u32)OA & (u32)ip[1].ri.i);
    PUTNEXT(2);
L_I32ORI:
    PUT((u32)OA | (u32)ip[1].ri.i);
    PUTNEXT(2);
L_I32XORI:
    OD = (u32)OA ^ (u32)ip[1].ri.i;
    NEXT(2);
L_I32SHLI:
    PUT((u32)OA << ((u32)ip[1].ri.i & 31));
    PUTNEXT(2);
L_I32SHRSI:
    OD = (u32)((i32)OA >> ((u32)ip[1].ri.i & 31));
    NEXT(2);
L_I32SHRUI:
    PUT((u32)OA >> ((u32)ip[1].ri.i & 31));
    PUTNEXT(2);
L_I32ROTLI:
    PUT((u32)OA<<((u32)ip[1].ri.i & 31) | (u32)OA>>(-(u32)ip[1].ri.i & 31));
    PUTNEXT(2);
L_I32ROTRI:
    OD = (u32)OA>>((u32)ip[1].ri.i & 31) | (u32)OA<<(-(u32)ip[1].ri.i & 31);
    NEXT(2);
L_I32EQI:
    OD = (u32)OA == (u32)ip[1].ri.i;
    NEXT(2);
L_I32NEI:
    OD = (u32)OA != (u32)ip[1].ri.i;
    NEXT(2);
L_I32LTSI:
    OD = (i32)OA < ip[1].ri.i;
    NEXT(2);
L_I32LTUI:
    OD = (u32)OA < (u32)ip[1].ri.i;
    NEXT(2);
L_I32GTSI:
    OD = (i32)OA > ip[1].ri.i;
    NEXT(2);
L_I32GTUI:
    OD = (u32)OA > (u32)ip[1].ri.i;
    NEXT(2);
L_I32LESI:
    OD = (i32)OA <= ip[1].ri.i;
    NEXT(2);
L_I32LEUI:
    OD = (u32)OA <= (u32)ip[1].ri.i;
    NEXT(2);
L_I32GESI:
    OD = (i32)OA >= ip[1].ri.i;
    NEXT(2);
L_I32GEUI:
    OD = (u32)OA >= (u32)ip[1].ri.i;
    NEXT(2);

// i64

L_I64EQZ:
    OD = !OA;
    NEXT(2);
L_I64EQ:
    OD = OA == OB;
    NEXT(2);
L_I64NE:
    OD = OA != OB;
    NEXT(2);
L_I64LTS:
    OD = (i64)OA < (i64)OB;
    NEXT(2);
L_I64LTU:
    OD = OA < OB;
    NEXT(2);
L_I64GTS:
    OD = (i64)OA > (i64)OB;
    NEXT(2);
L_I64GTU:
    OD = OA > OB;
    NEXT(2);
L_I64LES:
    OD = (i64)OA <= (i64)OB;
    NEXT(2);
L_I64LEU:
    OD = OA <= OB;
    NEXT(2);
L_I64GES:
    OD = (i64)OA >= (i64)OB;
    NEXT(2);
L_I64GEU:
    OD = OA >= OB;
    NEXT(2);
L_I64CLZ:
    OD = OA ? (u64)__builtin_clzll(OA) : 64;
    NEXT(2);
L_I64CTZ:
    OD = OA ? (u64)__builtin_ctzll(OA) : 64;
    NEXT(2);
L_I64POPCNT:
    OD = (u64)__builtin_popcountll(OA);
    NEXT(2);
L_I64ADD:
    OD = OA + OB;
    NEXT(2);
L_I64SUB:
    OD = OA - OB;
    NEXT(2);
L_I64MUL:
    PUT(OA * OB);
    PUTNEXT(2);
L_I64DIVS:
    if (!OB) TRAP(SWASHM_TRAP_DIVZERO);
    if (OA==0x8000000000000000u && (i64)OB==-1) TRAP(SWASHM_TRAP_OVERFLOW);
    OD = (u64)((i64)OA / (i64)OB);
    NEXT(2);
L_I64DIVU:
    if (!OB) TRAP(SWASHM_TRAP_DIVZERO);
    OD = OA / OB;
    NEXT(2);
L_I64REMS:
    if (!OB) TRAP(SWASHM_TRAP_DIVZERO);
    OD = (i64)OB==-1 ? 0 : (u64)((i64)OA % (i64)OB);
    NEXT(2);
L_I64REMU:
    if (!OB) TRAP(SWASHM_TRAP_DIVZERO);
    OD = OA % OB;
    NEXT(2);
L_I64AND:
    OD = OA & OB;
    NEXT(2);
L_I64OR:
    OD = OA | OB;
    NEXT(2);
L_I64XOR:
    OD = OA ^ OB;
    NEXT(2);
L_I64SHL:
    OD = OA << (OB & 63);
    NEXT(2);
L_I64SHRS:
    OD = (u64)((i64)OA >> (OB & 63));
    NEXT(2);
L_I64SHRU:
    OD = OA >> (OB & 63);
    NEXT(2);
L_I64ROTL:
    OD = OA<<(OB & 63) | OA>>(-OB & 63);
    NEXT(2);
L_I64ROTR:
    OD = OA>>(OB & 63) | OA<<(-OB & 63);
    NEXT(2);

// i64 with an imm32 right operand

L_I64ADDI:
    OD = OA + (u64)(i64)ip[1].ri.i;
    NEXT(2);
L_I64MULI:
    OD = OA * (u64)(i64)ip[1].ri.i;
    NEXT(2);
L_I64DIVSI:
    if (!ip[1].ri.i) TRAP(SWASHM_TRAP_DIVZERO);
    if (OA==0x8000000000000000u && ip[1].ri.i==-1) TRAP(SWASHM_TRAP_OVERFLOW);
    OD = (u64)((i64)OA / ip[1].ri.i);
    NEXT(2);
L_I64DIVUI:
    if (!ip[1].ri.i) TRAP(SWASHM_TRAP_DIVZERO);
    OD = OA / (u64)(i64)ip[1].ri.i;
    NEXT(2);
L_I64REMSI:
    if (!ip[1].ri.i) TRAP(SWASHM_TRAP_DIVZERO);
    OD = ip[1].ri.i==-1 ? 0 : (u64)((i64)OA % ip[1].ri.i);
    NEXT(2);
L_I64REMUI:
    if (!ip[1].ri.i) TRAP(SWASHM_TRAP_DIVZERO);
    OD = OA % (u64)(i64)ip[1].ri.i;
    NEXT(2);
L_I64ANDI:
    PUT(OA & (u64)(i64)ip[1].ri.i);
    PUTNEXT(2);
L_I64ORI:
    OD = OA | (u64)(i64)ip[1].ri.i;
    NEXT(2);
L_I64XORI:
    OD = OA ^ (u64)(i64)ip[1].ri.i;
    NEXT(2);
L_I64SHLI:
    OD = OA << ((u32)ip[1].ri.i & 63);
    NEXT(2);
L_I64SHRSI:
    OD = (u64)((i64)OA >> ((u32)ip[1].ri.i & 63));
    NEXT(2);
L_I64SHRUI:
    OD = OA >> ((u32)ip[1].ri.i & 63);
    NEXT(2);
L_I64ROTLI:
    PUT(OA<<((u32)ip[1].ri.i & 63) | OA>>(-(u32)ip[1].ri.i & 63));
    PUTNEXT(2);
L_I64ROTRI:
    OD = OA>>((u32)ip[1].ri.i & 63) | OA<<(-(u32)ip[1].ri.i & 63);
    NEXT(2);
L_I64EQI:
    OD = OA == (u64)(i64)ip[1].ri.i;
    NEXT(2);
L_I64NEI:
    OD = OA != (u64)(i64)ip[1].ri.i;
    NEXT(2);
L_I64LTSI:
    OD = (i64)OA < ip[1].ri.i;
    NEXT(2);
L_I64LTUI:
    OD = OA < (u64)(i64)ip[1].ri.i;
    NEXT(2);
L_I64GTSI:
    OD = (i64)OA > ip[1].ri.i;
    NEXT(2);
L_I64GTUI:
    OD = OA > (u64)(i64)ip[1].ri.i;
    NEXT(2);
L_I64LESI:
    OD = (i64)OA <= ip[1].ri.i;
    NEXT(2);
L_I64LEUI:
    OD = OA <= (u64)(i64)ip[1].ri.i;
    NEXT(2);
L_I64GESI:
    OD = (i64)OA >= ip[1].ri.i;
    NEXT(2);
L_I64GEUI:
    OD = OA >= (u64)(i64)ip[1].ri.i;
    NEXT(2);

// Width changes and sign extension. I32WRAPI64 is also i64.extend_i32_u:
// both keep the low half, zero-extended.

L_I32WRAPI64:
    OD = (u32)OA;
    NEXT(2);
L_I64EXTENDI32S:
    OD = (u64)(i64)(i32)OA;
    NEXT(2);
L_I32EXTEND8S:
    OD = (u32)(i32)(i8)OA;
    NEXT(2);
L_I32EXTEND16S:
    OD = (u32)(i32)(i16)OA;
    NEXT(2);
L_I64EXTEND8S:
    OD = (u64)(i64)(i8)OA;
    NEXT(2);
L_I64EXTEND16S:
    OD = (u64)(i64)(i16)OA;
    NEXT(2);
L_I64EXTEND32S:
    OD = (u64)(i64)(i32)OA;
    NEXT(2);

// Compare+branch: an i32 slot against a slot

L_BREQ:
    if ((u32)OA == (u32)OB) {
        CHARGE(ip[2].br.cost);
        JUMP(ip + 2);
    }
    CHARGE(ip[1].r.c);
    NEXT(3);
L_BRNE:
    if ((u32)OA != (u32)OB) {
        CHARGE(ip[2].br.cost);
        JUMP(ip + 2);
    }
    CHARGE(ip[1].r.c);
    NEXT(3);
L_BRLTS:
    if ((i32)OA < (i32)OB) {
        CHARGE(ip[2].br.cost);
        JUMP(ip + 2);
    }
    CHARGE(ip[1].r.c);
    NEXT(3);
L_BRLTU:
    if ((u32)OA < (u32)OB) {
        CHARGE(ip[2].br.cost);
        JUMP(ip + 2);
    }
    CHARGE(ip[1].r.c);
    NEXT(3);
L_BRGTS:
    if ((i32)OA > (i32)OB) {
        CHARGE(ip[2].br.cost);
        JUMP(ip + 2);
    }
    CHARGE(ip[1].r.c);
    NEXT(3);
L_BRGTU:
    if ((u32)OA > (u32)OB) {
        CHARGE(ip[2].br.cost);
        JUMP(ip + 2);
    }
    CHARGE(ip[1].r.c);
    NEXT(3);
L_BRLES:
    if ((i32)OA <= (i32)OB) {
        CHARGE(ip[2].br.cost);
        JUMP(ip + 2);
    }
    CHARGE(ip[1].r.c);
    NEXT(3);
L_BRLEU:
    if ((u32)OA <= (u32)OB) {
        CHARGE(ip[2].br.cost);
        JUMP(ip + 2);
    }
    CHARGE(ip[1].r.c);
    NEXT(3);
L_BRGES:
    if ((i32)OA >= (i32)OB) {
        CHARGE(ip[2].br.cost);
        JUMP(ip + 2);
    }
    CHARGE(ip[1].r.c);
    NEXT(3);
L_BRGEU:
    if ((u32)OA >= (u32)OB) {
        CHARGE(ip[2].br.cost);
        JUMP(ip + 2);
    }
    CHARGE(ip[1].r.c);
    NEXT(3);

// Compare+branch: an i32 slot against an imm16

L_BREQI:
    if ((u32)OA == (u32)(i16)ip[1].r.b) {
        CHARGE(ip[2].br.cost);
        JUMP(ip + 2);
    }
    CHARGE(ip[1].r.c);
    NEXT(3);
L_BRNEI:
    if ((u32)OA != (u32)(i16)ip[1].r.b) {
        CHARGE(ip[2].br.cost);
        JUMP(ip + 2);
    }
    CHARGE(ip[1].r.c);
    NEXT(3);
L_BRLTSI:
    if ((i32)OA < (i16)ip[1].r.b) {
        CHARGE(ip[2].br.cost);
        JUMP(ip + 2);
    }
    CHARGE(ip[1].r.c);
    NEXT(3);
L_BRLTUI:
    if ((u32)OA < (u32)(i16)ip[1].r.b) {
        CHARGE(ip[2].br.cost);
        JUMP(ip + 2);
    }
    CHARGE(ip[1].r.c);
    NEXT(3);
L_BRGTSI:
    if ((i32)OA > (i16)ip[1].r.b) {
        CHARGE(ip[2].br.cost);
        JUMP(ip + 2);
    }
    CHARGE(ip[1].r.c);
    NEXT(3);
L_BRGTUI:
    if ((u32)OA > (u32)(i16)ip[1].r.b) {
        CHARGE(ip[2].br.cost);
        JUMP(ip + 2);
    }
    CHARGE(ip[1].r.c);
    NEXT(3);
L_BRLESI:
    if ((i32)OA <= (i16)ip[1].r.b) {
        CHARGE(ip[2].br.cost);
        JUMP(ip + 2);
    }
    CHARGE(ip[1].r.c);
    NEXT(3);
L_BRLEUI:
    if ((u32)OA <= (u32)(i16)ip[1].r.b) {
        CHARGE(ip[2].br.cost);
        JUMP(ip + 2);
    }
    CHARGE(ip[1].r.c);
    NEXT(3);
L_BRGESI:
    if ((i32)OA >= (i16)ip[1].r.b) {
        CHARGE(ip[2].br.cost);
        JUMP(ip + 2);
    }
    CHARGE(ip[1].r.c);
    NEXT(3);
L_BRGEUI:
    if ((u32)OA >= (u32)(i16)ip[1].r.b) {
        CHARGE(ip[2].br.cost);
        JUMP(ip + 2);
    }
    CHARGE(ip[1].r.c);
    NEXT(3);

// Compare+branch: an i64 slot against a slot

L_BREQ64:
    if (OA == OB) {
        CHARGE(ip[2].br.cost);
        JUMP(ip + 2);
    }
    CHARGE(ip[1].r.c);
    NEXT(3);
L_BRNE64:
    if (OA != OB) {
        CHARGE(ip[2].br.cost);
        JUMP(ip + 2);
    }
    CHARGE(ip[1].r.c);
    NEXT(3);
L_BRLTS64:
    if ((i64)OA < (i64)OB) {
        CHARGE(ip[2].br.cost);
        JUMP(ip + 2);
    }
    CHARGE(ip[1].r.c);
    NEXT(3);
L_BRLTU64:
    if (OA < OB) {
        CHARGE(ip[2].br.cost);
        JUMP(ip + 2);
    }
    CHARGE(ip[1].r.c);
    NEXT(3);
L_BRGTS64:
    if ((i64)OA > (i64)OB) {
        CHARGE(ip[2].br.cost);
        JUMP(ip + 2);
    }
    CHARGE(ip[1].r.c);
    NEXT(3);
L_BRGTU64:
    if (OA > OB) {
        CHARGE(ip[2].br.cost);
        JUMP(ip + 2);
    }
    CHARGE(ip[1].r.c);
    NEXT(3);
L_BRLES64:
    if ((i64)OA <= (i64)OB) {
        CHARGE(ip[2].br.cost);
        JUMP(ip + 2);
    }
    CHARGE(ip[1].r.c);
    NEXT(3);
L_BRLEU64:
    if (OA <= OB) {
        CHARGE(ip[2].br.cost);
        JUMP(ip + 2);
    }
    CHARGE(ip[1].r.c);
    NEXT(3);
L_BRGES64:
    if ((i64)OA >= (i64)OB) {
        CHARGE(ip[2].br.cost);
        JUMP(ip + 2);
    }
    CHARGE(ip[1].r.c);
    NEXT(3);
L_BRGEU64:
    if (OA >= OB) {
        CHARGE(ip[2].br.cost);
        JUMP(ip + 2);
    }
    CHARGE(ip[1].r.c);
    NEXT(3);

// Compare+branch: an i64 slot against an imm16

L_BREQ64I:
    if (OA == (u64)(i16)ip[1].r.b) {
        CHARGE(ip[2].br.cost);
        JUMP(ip + 2);
    }
    CHARGE(ip[1].r.c);
    NEXT(3);
L_BRNE64I:
    if (OA != (u64)(i16)ip[1].r.b) {
        CHARGE(ip[2].br.cost);
        JUMP(ip + 2);
    }
    CHARGE(ip[1].r.c);
    NEXT(3);
L_BRLTS64I:
    if ((i64)OA < (i16)ip[1].r.b) {
        CHARGE(ip[2].br.cost);
        JUMP(ip + 2);
    }
    CHARGE(ip[1].r.c);
    NEXT(3);
L_BRLTU64I:
    if (OA < (u64)(i16)ip[1].r.b) {
        CHARGE(ip[2].br.cost);
        JUMP(ip + 2);
    }
    CHARGE(ip[1].r.c);
    NEXT(3);
L_BRGTS64I:
    if ((i64)OA > (i16)ip[1].r.b) {
        CHARGE(ip[2].br.cost);
        JUMP(ip + 2);
    }
    CHARGE(ip[1].r.c);
    NEXT(3);
L_BRGTU64I:
    if (OA > (u64)(i16)ip[1].r.b) {
        CHARGE(ip[2].br.cost);
        JUMP(ip + 2);
    }
    CHARGE(ip[1].r.c);
    NEXT(3);
L_BRLES64I:
    if ((i64)OA <= (i16)ip[1].r.b) {
        CHARGE(ip[2].br.cost);
        JUMP(ip + 2);
    }
    CHARGE(ip[1].r.c);
    NEXT(3);
L_BRLEU64I:
    if (OA <= (u64)(i16)ip[1].r.b) {
        CHARGE(ip[2].br.cost);
        JUMP(ip + 2);
    }
    CHARGE(ip[1].r.c);
    NEXT(3);
L_BRGES64I:
    if ((i64)OA >= (i16)ip[1].r.b) {
        CHARGE(ip[2].br.cost);
        JUMP(ip + 2);
    }
    CHARGE(ip[1].r.c);
    NEXT(3);
L_BRGEU64I:
    if (OA >= (u64)(i16)ip[1].r.b) {
        CHARGE(ip[2].br.cost);
        JUMP(ip + 2);
    }
    CHARGE(ip[1].r.c);
    NEXT(3);

// Acc variants (irops_acc.inc): AA reads r.a from acc, AB r.b, and so on
L_I32LTU_AA:    PUT((u32)AA < (u32)OB);                              PUTNEXT(2);
L_I32LTU_AB:    PUT((u32)OA < (u32)AB);                              PUTNEXT(2);
L_I32ADD_AA:    PUT((u32)AA + (u32)OB);                              PUTNEXT(2);
L_I32ADD_AB:    PUT((u32)OA + (u32)AB);                              PUTNEXT(2);
L_I32MUL_AA:    PUT((u32)AA * (u32)OB);                              PUTNEXT(2);
L_I32MUL_AB:    PUT((u32)OA * (u32)AB);                              PUTNEXT(2);
L_I32AND_AA:    PUT((u32)AA & (u32)OB);                              PUTNEXT(2);
L_I32AND_AB:    PUT((u32)OA & (u32)AB);                              PUTNEXT(2);
L_I32XOR_AA:    PUT((u32)AA ^ (u32)OB);                              PUTNEXT(2);
L_I32XOR_AB:    PUT((u32)OA ^ (u32)AB);                              PUTNEXT(2);
L_I32ADDI_AA:   PUT((u32)AA + (u32)ip[1].ri.i);                      PUTNEXT(2);
L_I32ANDI_AA:   PUT((u32)AA & (u32)ip[1].ri.i);                      PUTNEXT(2);
L_I32ORI_AA:    PUT((u32)AA | (u32)ip[1].ri.i);                      PUTNEXT(2);
L_I32SHLI_AA:   PUT((u32)AA << ((u32)ip[1].ri.i & 31));              PUTNEXT(2);
L_I32SHRUI_AA:  PUT((u32)AA >> ((u32)ip[1].ri.i & 31));              PUTNEXT(2);
L_I32ROTLI_AA:
    PUT((u32)AA<<((u32)ip[1].ri.i & 31) | (u32)AA>>(-(u32)ip[1].ri.i & 31));
    PUTNEXT(2);
L_I64MUL_AA:    PUT(AA * OB);                                        PUTNEXT(2);
L_I64MUL_AB:    PUT(OA * AB);                                        PUTNEXT(2);
L_I64ANDI_AA:   PUT(AA & (u64)(i64)ip[1].ri.i);                      PUTNEXT(2);
L_I64ROTLI_AA:
    PUT(AA<<((u32)ip[1].ri.i & 63) | AA>>(-(u32)ip[1].ri.i & 63));
    PUTNEXT(2);
