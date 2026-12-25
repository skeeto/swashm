// unit_fuel.inc: unit tests for fuel: charge sites, FUEL splits, need,
// slices, interrupts (§9.3)
//
// Included by unit.cpp after unit_xlat.inc, whose harness it uses: each
// body is translated in both modes and run on unit_xexec, which charges
// as run() does, so the fuel a run consumes is checked exactly against
// the Wasm instructions it executes (§6.6), and plain against optimized
// (§6.12). Covered: loops, branches taken and not, br_table, calls with
// their zeroing, traps mid-chain (the chain is prepaid), FUEL splits at
// the 65,535 boundary, loop labels and carried values near it, and stops
// at a fuel limit.
// Owner: M2 xlat.
//
// This is free and unencumbered software released into the public domain.

struct XB {                     // a body being written
    u8 *buf;
    iz  len, cap;
};

static void unit_xb(XB *b, u8 v)
{
    if (b->len == b->cap) {
        __builtin_trap();
    }
    b->buf[b->len++] = v;
}

static void unit_xbn(XB *b, u8 *s, iz n)
{
    for (iz i = 0; i < n; i++) {
        unit_xb(b, s[i]);
    }
}

static void unit_xnops(XB *b, i32 n)
{
    for (i32 i = 0; i < n; i++) {
        unit_xb(b, 0x01);
    }
}

// Both modes, as unit_xboth, then a stop: with the limit one short of
// the run's fuel it stops, both modes alike, having charged no more.
static void unit_fstop(XT *x, i32 f, u64 *args, i32 nargs, u64 total)
{
    XRes p = unit_xrun(x, 1, f, args, nargs, total-1);
    XRes o = unit_xrun(x, 0, f, args, nargs, total-1);
    expect(p.status==UNIT_XSTOP && o.status==UNIT_XSTOP);
    expect(p.fuel==o.fuel && o.fuel<total);
    o = unit_xrun(x, 0, f, args, nargs, total);
    expect(o.status==0 && o.fuel==total);
}

// Loops: a counted loop closed by br_if, and one by an unconditional br
// with the exit a br_if to the enclosing block.
static void unit_floops()
{
    XT *x = &unit_xt;
    unit_xinit(x);
    unit_vtype(&x->t, 0, "ii:i");
    XFUNC(x, 1,
        0x00,
        0x02, 0x40,                     // block
        0x03, 0x40,                     //   loop
        0x20, 0x00, 0x45, 0x0d, 0x01,   //     a == 0: out          3
        0x20, 0x00, 0x41, 0x01, 0x6b,   //     a - 1
        0x21, 0x00,                     //     set a                4
        0x20, 0x01, 0x41, 0x03, 0x6a,   //     b + 3
        0x21, 0x01,                     //     set b                4
        0x0c, 0x00,                     //     br 0                 1
        0x0b,
        0x0b,
        0x20, 0x01,                     // b                        1
        0x0b);
    for (u32 a = 0; a < 6; a++) {
        u64 args[2] = {a, 1000};
        u64 want[1] = {1000 + 3*a};
        unit_xboth(x, 1, args, 2, 0, want, 1, 12*(i64)a + 4);
    }
    u64 args[2] = {5, 0};
    unit_fstop(x, 1, args, 2, 12*5 + 4);

    // A loop whose body is all of one chain: br_if back
    unit_xinit(x);
    unit_vtype(&x->t, 0, "i:i");
    XFUNC(x, 1,
        0x01, 0x01, 0x7f,               // (local $n i32)
        0x03, 0x40,                     // loop
        0x20, 0x01, 0x41, 0x02, 0x6a,   //   n + 2
        0x21, 0x01,                     //   set n
        0x20, 0x00, 0x41, 0x7f, 0x6a,   //   a - 1
        0x22, 0x00,                     //   tee a
        0x0d, 0x00,                     //   br_if 0               9
        0x0b,
        0x20, 0x01,                     // n                        1
        0x0b);
    Code *c = x->codes + 1;
    for (u32 a = 1; a < 6; a++) {
        u64 args1[1] = {a};
        u64 want[1]  = {2*a};
        unit_xboth(x, 1, args1, 1, 0, want, 1, 9*(i64)a + 1);
        expect(c->cost == 9);
    }
}

// Branches taken and not, if/else arms of different lengths, br_table
// arms of different lengths.
static void unit_fbranches()
{
    XT *x = &unit_xt;
    unit_xinit(x);
    unit_vtype(&x->t, 0, "i:i");
    XFUNC(x, 1,
        0x00,
        0x02, 0x7f,                     // block (result i32)
        0x41, 0x0a, 0x20, 0x00,         //   i32.const 10 local.get 0
        0x0d, 0x00,                     //   br_if 0               3
        0x1a,                           //   drop
        0x41, 0x14, 0x41, 0x01, 0x6a,   //   20 + 1                4
        0x0b,
        0x41, 0x02, 0x6a,               // + 2                      2
        0x0b);
    u64 t[1]  = {1};
    u64 tw[1] = {12};
    unit_xboth(x, 1, t, 1, 0, tw, 1, 3 + 2);
    u64 n[1]  = {0};
    u64 nw[1] = {23};
    unit_xboth(x, 1, n, 1, 0, nw, 1, 3 + 4 + 2);
    Code *c = x->codes + 1;
    expect(c->cost == 3);

    // if/else: then 1 instruction, else 3, then 2 after
    unit_xinit(x);
    unit_vtype(&x->t, 0, "i:i");
    XFUNC(x, 1,
        0x00,
        0x20, 0x00,                     // local.get 0
        0x04, 0x7f,                     // if (result i32)         2
        0x41, 0x05,                     //   5                      1
        0x05,                           // else
        0x01, 0x41, 0x06, 0x01,         //   nop 6 nop              3
        0x0b,
        0x41, 0x01, 0x6a,               // + 1                      2
        0x0b);
    u64 i1[1] = {7};
    u64 w1[1] = {6};
    unit_xboth(x, 1, i1, 1, 0, w1, 1, 2 + 1 + 2);
    u64 i0[1] = {0};
    u64 w0[1] = {7};
    unit_xboth(x, 1, i0, 1, 0, w0, 1, 2 + 3 + 2);

    // br_table: arms of 2, 4 and 1 instructions
    unit_xinit(x);
    unit_vtype(&x->t, 0, "i:i");
    XFUNC(x, 1,
        0x00,
        0x02, 0x40, 0x02, 0x40, 0x02, 0x40,
        0x20, 0x00,                     // local.get 0
        0x0e, 0x02, 0x00, 0x01, 0x02,   // br_table 0 1 2          2
        0x0b,
        0x41, 0xe4, 0x00, 0x0f,         // 100 return               2
        0x0b,
        0x01, 0x01,                     // nop nop
        0x41, 0xc8, 0x01, 0x0f,         // 200 return               4
        0x0b,
        0x41, 0xac, 0x02,               // 300                      1
        0x0b);
    u64 want[3] = {100, 200, 300};
    i64 cost[3] = {2, 4, 1};
    for (u32 k = 0; k < 5; k++) {
        u32 e      = k<2 ? k : 2;
        u64 a[1]   = {k};
        u64 w[1]   = {want[e]};
        unit_xboth(x, 1, a, 1, 0, w, 1, 2 + cost[e]);
    }
}

// Calls: the callee's entry cost at the call, its zeroing (zcount / 4)
// folded in; recursion; a trap in the callee.
static void unit_fcalls()
{
    XT *x = &unit_xt;

    // fac(n) = n ? n*fac(n-1) : 1: 9n + 4
    unit_xinit(x);
    unit_vtype(&x->t, 0, "i:i");
    XFUNC(x, 1,
        0x00,
        0x20, 0x00, 0x45,               // local.get 0 i32.eqz
        0x04, 0x7f,                     // if (result i32)         3
        0x41, 0x01,                     //   1                      1
        0x05,
        0x20, 0x00, 0x20, 0x00,         //   n
        0x41, 0x01, 0x6b, 0x10, 0x01,   //   fac(n - 1)
        0x6c,                           //   *                      6
        0x0b,
        0x0b);
    u64 f[1]  = {5};
    u64 fw[1] = {120};
    unit_xboth(x, 1, f, 1, 0, fw, 1, 9*5 + 4);
    unit_fstop(x, 1, f, 1, 9*5 + 4);
    u64 f0[1]  = {0};
    u64 fw0[1] = {1};
    unit_xboth(x, 1, f0, 1, 0, fw0, 1, 4);

    // A callee with 9 locals: cost 3 + 9/4, and they read as zero
    unit_xinit(x);
    unit_vtype(&x->t, 0, "i:i");
    XFUNC(x, 1,
        0x00,
        0x20, 0x00, 0x10, 0x02,         // local.get 0 call 2      2
        0x0b);
    XFUNC(x, 2,
        0x01, 0x09, 0x7f,               // (local i32 x 9)
        0x20, 0x00, 0x20, 0x09, 0x6a,   // local.get 0 local.get 9 i32.add
        0x0b);
    u64 z[1]  = {41};
    u64 zw[1] = {41};
    unit_xboth(x, 1, z, 1, 0, zw, 1, 2 + 3 + 2);
    expect(x->codes[2].cost==5 && x->codes[2].zcount==9);
    expect(x->codes[2].frameslots >= 10);

    // A trap in the callee: the caller's chain and the callee's entry
    // are charged, nothing after
    unit_xinit(x);
    unit_vtype(&x->t, 0, "ii:i");
    x->t.functypes[2] = 0;
    XFUNC(x, 1,
        0x00,
        0x20, 0x00, 0x20, 0x01,         // local.get 0 local.get 1
        0x10, 0x02,                     // call 2
        0x41, 0x07, 0x6a,               // + 7                      5
        0x0b);
    XFUNC(x, 2,
        0x00,
        0x20, 0x00, 0x20, 0x01, 0x6e,   // a / b (unsigned)         3
        0x0b);
    u64 d[2]  = {21, 3};
    u64 dw[1] = {14};
    unit_xboth(x, 1, d, 2, 0, dw, 1, 5 + 3);
    u64 d0[2] = {21, 0};
    unit_xboth(x, 1, d0, 2, SWASHM_TRAP_DIVZERO, 0, 0, 5 + 3);
}

// A trap mid-chain forfeits the prepaid rest of the chain.
static void unit_ftraps()
{
    XT *x = &unit_xt;
    unit_xinit(x);
    unit_vtype(&x->t, 0, "ii:i");
    XFUNC(x, 1,
        0x00,
        0x20, 0x00, 0x20, 0x01, 0x6e,   // a / b
        0x41, 0x01, 0x6a,               // + 1
        0x20, 0x00, 0x0d, 0x00,         // br_if 0 (to the function)
        0x41, 0x02, 0x6a,               // + 2
        0x0b);
    u64 ok[2]  = {0, 4};
    u64 okw[1] = {3};
    unit_xboth(x, 1, ok, 2, 0, okw, 1, 7 + 2);
    u64 tk[2]  = {8, 4};
    u64 tkw[1] = {3};
    unit_xboth(x, 1, tk, 2, 0, tkw, 1, 7);
    u64 dz[2]  = {8, 0};
    unit_xboth(x, 1, dz, 2, SWASHM_TRAP_DIVZERO, 0, 0, 7);
    expect(x->codes[1].cost == 7);
}

// FUEL splits: a chain of up to 65,535 needs none; one more splits it.
// A loop label bound near the boundary; a forward label's chain across
// splits; instructions that cost more than a unit, for the values they
// carry.
static void unit_fsplits()
{
    XT *x = &unit_xt;
    static u8 buf[210000];
    static i32 ns[] = {1, 65534, 65535, 65536, 65537, 131070, 131071,
                      131072, 200000};
    for (i32 i = 0; i < countof(ns); i++) {
        i32 n = ns[i];
        XB  b = {buf, 0, countof(buf)};
        unit_xb(&b, 0x00);
        unit_xnops(&b, n);
        u8 tail[] = {0x20, 0x00, 0x0b};
        unit_xbn(&b, tail, countof(tail));
        unit_xinit(x);
        unit_vtype(&x->t, 0, "i:i");
        x->bodies[1] = buf;
        x->lens[1]   = b.len;
        u64  a[1] = {9};
        u64  w[1] = {9};
        XRes o    = unit_xboth(x, 1, a, 1, 0, w, 1, n + 1);
        Code *c   = x->codes + 1;
        i32  nfuel = (n + 1 - 1) / 65535;  // n + 1 ticks
        expect(unit_xcount(c, IR_FUEL) == nfuel);
        expect(c->cost == (u32)(n+1 < 65535 ? n+1 : 65535));
        expect(o.maxcharge <= 65535);
        if (n > 65535) {
            unit_fstop(x, 1, a, 1, n + 1);
            XRes s = unit_xrun(x, 0, 1, a, 1, 65535);
            expect(s.status==UNIT_XSTOP && s.fuel==65535);
        }
    }

    // m nops, then the counting loop of unit_floops: the loop label
    // binds at the boundary, before it (a split first) or after it
    for (i32 m = 65530; m <= 65537; m++) {
        XB b = {buf, 0, countof(buf)};
        unit_xb(&b, 0x00);
        unit_xnops(&b, m);
        u8 loop[] = {
            0x02, 0x40, 0x03, 0x40,
            0x20, 0x00, 0x45, 0x0d, 0x01,
            0x20, 0x00, 0x41, 0x01, 0x6b, 0x21, 0x00,
            0x20, 0x01, 0x41, 0x03, 0x6a, 0x21, 0x01,
            0x0c, 0x00,
            0x0b, 0x0b,
            0x20, 0x01,
            0x0b,
        };
        unit_xbn(&b, loop, countof(loop));
        unit_xinit(x);
        unit_vtype(&x->t, 0, "ii:i");
        x->bodies[1] = buf;
        x->lens[1]   = b.len;
        for (u32 a = 0; a < 4; a++) {
            u64  args[2] = {a, 1};
            u64  want[1] = {1 + 3*a};
            XRes o = unit_xboth(x, 1, args, 2, 0, want, 1, m + 12*(i64)a + 4);
            expect(o.maxcharge <= 65535);
        }
    }

    // m nops, then a loop that starts with a br_if carrying 8 values, 3
    // units. If they don't all fit, the split comes before the label, or
    // the branch back to it would cost nothing (xedgeat's affirm). a is
    // how often the loop goes around: 3 + 9 units, once more at the end
    for (i32 m = 65515; m <= 65537; m++) {
        XB b = {buf, 0, countof(buf)};
        unit_xb(&b, 0x00);
        u8 head[] = {0x02, 0x03};
        unit_xbn(&b, head, countof(head));
        for (u8 v = 1; v <= 8; v++) {
            unit_xb(&b, 0x41);
            unit_xb(&b, v);
        }
        u8 zero[] = {0x41, 0x00};
        unit_xbn(&b, zero, countof(zero));
        unit_xnops(&b, m);
        u8 loop[] = {
            0x03, 0x02, 0x0d, 0x01,                 // br_if $out
            0x20, 0x00, 0x41, 0x01, 0x6b, 0x22, 0x00,
            0x1a, 0x41, 0x00,
            0x20, 0x00, 0x0d, 0x00,                 // br_if $loop
            0x1a, 0x0b, 0x0b, 0x0b,
        };
        unit_xbn(&b, loop, countof(loop));
        unit_xinit(x);
        unit_vtype(&x->t, 0, "i:iiiiiiii");
        unit_vtype(&x->t, 2, "iiiiiiiii:iiiiiiii");
        unit_vtype(&x->t, 3, ":iiiiiiii");
        x->bodies[1] = buf;
        x->lens[1]   = b.len;
        for (u64 a = 1; a < 4; a++) {
            u64  want[8] = {1, 2, 3, 4, 5, 6, 7, 8};
            i64  total   = 9 + m + 13*(i64)a + 1 + 2;
            XRes o       = unit_xboth(x, 1, &a, 1, 0, want, 8, total);
            expect(o.maxcharge <= 65535);
        }
    }

    // A forward label 70,000 instructions on: taken and fall-through
    XB b = {buf, 0, countof(buf)};
    unit_xb(&b, 0x00);
    u8 head[] = {0x02, 0x40, 0x20, 0x00, 0x0d, 0x00};
    unit_xbn(&b, head, countof(head));
    unit_xnops(&b, 70000);
    u8 tail[] = {0x0b, 0x20, 0x00, 0x0b};
    unit_xbn(&b, tail, countof(tail));
    unit_xinit(x);
    unit_vtype(&x->t, 0, "i:i");
    x->bodies[1] = buf;
    x->lens[1]   = b.len;
    u64 t[1] = {1};
    unit_xboth(x, 1, t, 1, 0, t, 1, 2 + 1);
    u64 f[1] = {0};
    XRes o = unit_xboth(x, 1, f, 1, 0, f, 1, 2 + 70000 + 1);
    expect(o.maxcharge <= 65535);
    expect(unit_xcount(x->codes + 1, IR_FUEL) == 1);

    // 8 results at the boundary: carried by the function's end, 2 units,
    // and before it by a br_if to the function's label, 3, taken or not.
    // The split comes before the instruction whose units don't all fit
    for (i32 m = 65520; m <= 65532; m++) {
        for (i32 k = 0; k < 2; k++) {
            b = {buf, 0, countof(buf)};
            unit_xb(&b, 0x00);
            unit_xnops(&b, m);
            for (u8 v = 1; v <= 8; v++) {
                unit_xb(&b, 0x41);
                unit_xb(&b, v);
            }
            u8 br[] = {0x20, 0x00, 0x0d, 0x00};
            unit_xbn(&b, br, k ? countof(br) : 0);
            unit_xb(&b, 0x0b);
            unit_xinit(x);
            unit_vtype(&x->t, 0, "i:iiiiiiii");
            x->bodies[1] = buf;
            x->lens[1]   = b.len;
            u64 want[8] = {1, 2, 3, 4, 5, 6, 7, 8};
            i32 region  = m + 8 + (k ? 1 + 3 : 2);
            for (u64 a = 0; a <= (u64)k; a++) {
                i64 total = region + (k && !a ? 2 : 0);
                o = unit_xboth(x, 1, &a, 1, 0, want, 8, total);
                expect(o.maxcharge <= 65535);
                expect(unit_xcount(x->codes+1, IR_FUEL) == (region>65535));
            }
        }
    }
}

static void unit_fuel()
{
    unit_floops();
    unit_fbranches();
    unit_fcalls();
    unit_ftraps();
    unit_fsplits();
}
