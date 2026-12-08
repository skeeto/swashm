// h_float.inc: floating point handlers; helpers in numeric.cpp
//
// Included by run() in interp.cpp. Handlers use run()'s registers, its
// scratch variables and its macros only, and follow §7.7: values cross
// into numeric.cpp's helpers as bits, every slot write is 64 bits (f32
// results zero-extended), and every read truncates again. abs, neg and
// copysign are bit operations, so NaN payloads pass exactly (§7.8).
//
// The K forms (DAK) take the right operand's bits from cell 2's k, the
// constant's full pattern: an f32 is its low 32 bits. Trapping
// truncations check first, with status as scratch, then convert as the
// saturating form does. Owner: M2 alu.
//
// This is free and unencumbered software released into the public domain.

// f32

L_F32ABS:
    OD = (u32)OA & F32ABS;
    NEXT(2);
L_F32NEG:
    OD = (u32)OA ^ F32SIGN;
    NEXT(2);
L_F32CEIL:
    OD = f32ceil((u32)OA);
    NEXT(2);
L_F32FLOOR:
    OD = f32floor((u32)OA);
    NEXT(2);
L_F32TRUNC:
    OD = f32trunc((u32)OA);
    NEXT(2);
L_F32NEAREST:
    OD = f32nearest((u32)OA);
    NEXT(2);
L_F32SQRT:
    OD = f32sqrt((u32)OA);
    NEXT(2);
L_F32ADD:
    OD = f32add((u32)OA, (u32)OB);
    NEXT(2);
L_F32SUB:
    OD = f32sub((u32)OA, (u32)OB);
    NEXT(2);
L_F32MUL:
    OD = f32mul((u32)OA, (u32)OB);
    NEXT(2);
L_F32DIV:
    OD = f32div((u32)OA, (u32)OB);
    NEXT(2);
L_F32MIN:
    OD = f32min((u32)OA, (u32)OB);
    NEXT(2);
L_F32MAX:
    OD = f32max((u32)OA, (u32)OB);
    NEXT(2);
L_F32COPYSIGN:
    OD = ((u32)OA & F32ABS) | ((u32)OB & F32SIGN);
    NEXT(2);
L_F32EQ:
    OD = f32eq((u32)OA, (u32)OB);
    NEXT(2);
L_F32NE:
    OD = f32ne((u32)OA, (u32)OB);
    NEXT(2);
L_F32LT:
    OD = f32lt((u32)OA, (u32)OB);
    NEXT(2);
L_F32GT:
    OD = f32gt((u32)OA, (u32)OB);
    NEXT(2);
L_F32LE:
    OD = f32le((u32)OA, (u32)OB);
    NEXT(2);
L_F32GE:
    OD = f32ge((u32)OA, (u32)OB);
    NEXT(2);

// f32 with a constant right operand

L_F32ADDK:
    OD = f32add((u32)OA, (u32)ip[2].k);
    NEXT(3);
L_F32SUBK:
    OD = f32sub((u32)OA, (u32)ip[2].k);
    NEXT(3);
L_F32MULK:
    OD = f32mul((u32)OA, (u32)ip[2].k);
    NEXT(3);
L_F32DIVK:
    OD = f32div((u32)OA, (u32)ip[2].k);
    NEXT(3);
L_F32MINK:
    OD = f32min((u32)OA, (u32)ip[2].k);
    NEXT(3);
L_F32MAXK:
    OD = f32max((u32)OA, (u32)ip[2].k);
    NEXT(3);
L_F32COPYSIGNK:
    OD = ((u32)OA & F32ABS) | ((u32)ip[2].k & F32SIGN);
    NEXT(3);
L_F32EQK:
    OD = f32eq((u32)OA, (u32)ip[2].k);
    NEXT(3);
L_F32NEK:
    OD = f32ne((u32)OA, (u32)ip[2].k);
    NEXT(3);
L_F32LTK:
    OD = f32lt((u32)OA, (u32)ip[2].k);
    NEXT(3);
L_F32GTK:
    OD = f32gt((u32)OA, (u32)ip[2].k);
    NEXT(3);
L_F32LEK:
    OD = f32le((u32)OA, (u32)ip[2].k);
    NEXT(3);
L_F32GEK:
    OD = f32ge((u32)OA, (u32)ip[2].k);
    NEXT(3);

// f64

L_F64ABS:
    OD = OA & F64ABS;
    NEXT(2);
L_F64NEG:
    OD = OA ^ F64SIGN;
    NEXT(2);
L_F64CEIL:
    OD = f64ceil(OA);
    NEXT(2);
L_F64FLOOR:
    OD = f64floor(OA);
    NEXT(2);
L_F64TRUNC:
    OD = f64trunc(OA);
    NEXT(2);
L_F64NEAREST:
    OD = f64nearest(OA);
    NEXT(2);
L_F64SQRT:
    PUT(f64sqrt(OA));
    PUTNEXT(2);
L_F64ADD:
    PUT(f64add(OA, OB));
    PUTNEXT(2);
L_F64SUB:
    PUT(f64sub(OA, OB));
    PUTNEXT(2);
L_F64MUL:
    PUT(f64mul(OA, OB));
    PUTNEXT(2);
L_F64DIV:
    PUT(f64div(OA, OB));
    PUTNEXT(2);
L_F64MIN:
    OD = f64min(OA, OB);
    NEXT(2);
L_F64MAX:
    OD = f64max(OA, OB);
    NEXT(2);
L_F64COPYSIGN:
    OD = (OA & F64ABS) | (OB & F64SIGN);
    NEXT(2);
L_F64EQ:
    OD = f64eq(OA, OB);
    NEXT(2);
L_F64NE:
    OD = f64ne(OA, OB);
    NEXT(2);
L_F64LT:
    OD = f64lt(OA, OB);
    NEXT(2);
L_F64GT:
    OD = f64gt(OA, OB);
    NEXT(2);
L_F64LE:
    OD = f64le(OA, OB);
    NEXT(2);
L_F64GE:
    OD = f64ge(OA, OB);
    NEXT(2);

// f64 with a constant right operand

L_F64ADDK:
    PUT(f64add(OA, ip[2].k));
    PUTNEXT(3);
L_F64SUBK:
    OD = f64sub(OA, ip[2].k);
    NEXT(3);
L_F64MULK:
    PUT(f64mul(OA, ip[2].k));
    PUTNEXT(3);
L_F64DIVK:
    OD = f64div(OA, ip[2].k);
    NEXT(3);
L_F64MINK:
    OD = f64min(OA, ip[2].k);
    NEXT(3);
L_F64MAXK:
    OD = f64max(OA, ip[2].k);
    NEXT(3);
L_F64COPYSIGNK:
    OD = (OA & F64ABS) | (ip[2].k & F64SIGN);
    NEXT(3);
L_F64EQK:
    OD = f64eq(OA, ip[2].k);
    NEXT(3);
L_F64NEK:
    OD = f64ne(OA, ip[2].k);
    NEXT(3);
L_F64LTK:
    OD = f64lt(OA, ip[2].k);
    NEXT(3);
L_F64GTK:
    OD = f64gt(OA, ip[2].k);
    NEXT(3);
L_F64LEK:
    OD = f64le(OA, ip[2].k);
    NEXT(3);
L_F64GEK:
    OD = f64ge(OA, ip[2].k);
    NEXT(3);

// Truncation to integers: trapping, then saturating

L_I32TRUNCF32S:
    status = f32trunctrap((u32)OA, CV_S32);
    if (status) TRAP(status);
    OD = f32truncsat((u32)OA, CV_S32);
    NEXT(2);
L_I32TRUNCF32U:
    status = f32trunctrap((u32)OA, CV_U32);
    if (status) TRAP(status);
    OD = f32truncsat((u32)OA, CV_U32);
    NEXT(2);
L_I32TRUNCF64S:
    status = f64trunctrap(OA, CV_S32);
    if (status) TRAP(status);
    OD = f64truncsat(OA, CV_S32);
    NEXT(2);
L_I32TRUNCF64U:
    status = f64trunctrap(OA, CV_U32);
    if (status) TRAP(status);
    OD = f64truncsat(OA, CV_U32);
    NEXT(2);
L_I64TRUNCF32S:
    status = f32trunctrap((u32)OA, CV_S64);
    if (status) TRAP(status);
    OD = f32truncsat((u32)OA, CV_S64);
    NEXT(2);
L_I64TRUNCF32U:
    status = f32trunctrap((u32)OA, CV_U64);
    if (status) TRAP(status);
    OD = f32truncsat((u32)OA, CV_U64);
    NEXT(2);
L_I64TRUNCF64S:
    status = f64trunctrap(OA, CV_S64);
    if (status) TRAP(status);
    OD = f64truncsat(OA, CV_S64);
    NEXT(2);
L_I64TRUNCF64U:
    status = f64trunctrap(OA, CV_U64);
    if (status) TRAP(status);
    OD = f64truncsat(OA, CV_U64);
    NEXT(2);
L_I32TRUNCSATF32S:
    OD = f32truncsat((u32)OA, CV_S32);
    NEXT(2);
L_I32TRUNCSATF32U:
    OD = f32truncsat((u32)OA, CV_U32);
    NEXT(2);
L_I32TRUNCSATF64S:
    OD = f64truncsat(OA, CV_S32);
    NEXT(2);
L_I32TRUNCSATF64U:
    OD = f64truncsat(OA, CV_U32);
    NEXT(2);
L_I64TRUNCSATF32S:
    OD = f32truncsat((u32)OA, CV_S64);
    NEXT(2);
L_I64TRUNCSATF32U:
    OD = f32truncsat((u32)OA, CV_U64);
    NEXT(2);
L_I64TRUNCSATF64S:
    OD = f64truncsat(OA, CV_S64);
    NEXT(2);
L_I64TRUNCSATF64U:
    OD = f64truncsat(OA, CV_U64);
    NEXT(2);

// Conversions between floats and from integers; NaN canonicalization

L_F32CONVERTI32S:
    OD = f32convs32((u32)OA);
    NEXT(2);
L_F32CONVERTI32U:
    OD = f32convu32((u32)OA);
    NEXT(2);
L_F32CONVERTI64S:
    OD = f32convs64(OA);
    NEXT(2);
L_F32CONVERTI64U:
    OD = f32convu64(OA);
    NEXT(2);
L_F64CONVERTI32S:
    OD = f64convs32((u32)OA);
    NEXT(2);
L_F64CONVERTI32U:
    OD = f64convu32((u32)OA);
    NEXT(2);
L_F64CONVERTI64S:
    OD = f64convs64(OA);
    NEXT(2);
L_F64CONVERTI64U:
    OD = f64convu64(OA);
    NEXT(2);
L_F32DEMOTEF64:
    OD = f32demote(OA);
    NEXT(2);
L_F64PROMOTEF32:
    OD = f64promote((u32)OA);
    NEXT(2);
L_CANONF32:
    OD = f32canon((u32)OA);
    NEXT(2);
L_CANONF64:
    OD = f64canon(OA);
    NEXT(2);

// Acc variants (irops_acc.inc): AA reads r.a from acc, AB r.b, and so on
L_F64SQRT_AA:  PUT(f64sqrt(AA));                      PUTNEXT(2);
L_F64ADD_AA:   PUT(f64add(AA, OB));                   PUTNEXT(2);
L_F64ADD_AB:   PUT(f64add(OA, AB));                   PUTNEXT(2);
L_F64SUB_AA:   PUT(f64sub(AA, OB));                   PUTNEXT(2);
L_F64SUB_AB:   PUT(f64sub(OA, AB));                   PUTNEXT(2);
L_F64MUL_AA:   PUT(f64mul(AA, OB));                   PUTNEXT(2);
L_F64MUL_AB:   PUT(f64mul(OA, AB));                   PUTNEXT(2);
L_F64DIV_AA:   PUT(f64div(AA, OB));                   PUTNEXT(2);
L_F64DIV_AB:   PUT(f64div(OA, AB));                   PUTNEXT(2);
L_F64ADDK_AA:  PUT(f64add(AA, ip[2].k));              PUTNEXT(3);
L_F64MULK_AA:  PUT(f64mul(AA, ip[2].k));              PUTNEXT(3);
