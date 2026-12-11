// irops_ctl.inc: IR ops for control: branches, calls, returns, fuel, traps
//
// Rows IR(NAME, FORMAT, WIDTH, FLAGS); irops.inc explains the columns
// and the names. Owner: M2 core; M6 tail adds the tail calls, M7 memh
// CALLI64 and TCALLI64 (rows from M7's contract), M9 call_ref.
//
// This is free and unencumbered software released into the public domain.
//  name     format width flags
IR(BR,      BR,    1, BRANCH|CHARGES|TERMINATOR)           // branch cell 1
IR(BRZ,     BRC,   1, BRANCH|CHARGES)                      // r.a == 0 (i32); r.b unused
IR(BRNZ,    BRC,   1, BRANCH|CHARGES)                      // r.a != 0 (i32)
IR(BRZ64,   BRC,   1, BRANCH|CHARGES)                      // r.a == 0 (i64)
IR(BRNZ64,  BRC,   1, BRANCH|CHARGES)                      // r.a != 0 (i64)
IR(BRM,     BRM,   1, BRANCH|CHARGES|TERMINATOR)           // move r.b slots, then branch
IR(BRCM,    BRCM,  1, BRANCH|CHARGES)                      // br_if with a move: r.c != 0 (i32)
IR(BRTABLE, BRTAB, 1, BRANCH|CHARGES|TERMINATOR)           // cell 2: count k; k+1 branch cells
IR(CALL,    CALL,  1, CALLS|CHARGES|TRAPS|X1CODE)          // generic entry: zeroslots()
IR(CALLZ0,  CALL,  1, CALLS|CHARGES|TRAPS|X1CODE)          // callee zcount == 0 (linker's pick)
IR(CALLZ4,  CALL,  1, CALLS|CHARGES|TRAPS|X1CODE)          // callee zcount <= 4: four stores
IR(CALLX,   CALLX, 1, CALLS|CHARGES|TRAPS|X1FUNC)          // through inst->funcs: import, host
IR(CALLI,   CALLI, 1, CALLS|CHARGES|TRAPS|X1TYPE|X2FTABLE) // w.hi: a funcref table
IR(TCALL,   CALL,  1, CALLS|CHARGES|TRAPS|X1CODE|TERMINATOR)  // reuses the frame (§11.1)
IR(TCALLX,  CALLX, 1, CALLS|CHARGES|TRAPS|X1FUNC)          // then RETN base, R, where a
IR(TCALLI,  CALLI, 1, CALLS|CHARGES|TRAPS|X1TYPE|X2FTABLE) //   host callee returns
IR(CALLI64, CALLI, 1, CALLS|CHARGES|TRAPS|X1TYPE|X2FTABLE) // M7: CALLI and TCALLI on an
IR(TCALLI64,CALLI, 1, CALLS|CHARGES|TRAPS|X1TYPE|X2FTABLE) //   i64 table, the index u64
IR(RETP,    N,     1, TERMINATOR)                          // results already in fp[0..R)
IR(RET1,    A,     1, TERMINATOR)                          // fp[0] = r.a
IR(RETN,    RETN,  1, TERMINATOR)                          // move r.b slots from r.a to fp[0]
IR(ENTER,   D,     1, STUB|CALLS|CHARGES)                  // x->stub[0]: call x->r.target
IR(EXIT,    N,     1, STUB|TERMINATOR)                     // x->stub[2]: return from run()
IR(FUEL,    FUEL,  1, CHARGES)                             // a chain split: charge w.lo
IR(TRAP,    TRAP,  1, TRAPS|TERMINATOR)                    // trap with code w.lo
