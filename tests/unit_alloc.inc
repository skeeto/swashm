// unit_alloc.inc: unit tests for base.cpp: make, makeback, makebytes,
// OOM injection and the test hooks, msort, strings, the mem* wrappers
// (§9.3)
//
// Included by unit.cpp, which provides expect. Owner: the lead.
//
// This is free and unencumbered software released into the public domain.

struct UnitPair { i32 key, seq; };

static b32 unit_before(UnitPair *x, UnitPair *y)
{
    return x->key < y->key;
}

// Is a sorted by key, with equal keys in their original order?
static b32 unit_stable(UnitPair *a, i32 n)
{
    for (i32 i = 1; i < n; i++) {
        if (a[i-1].key > a[i].key ||
            (a[i-1].key == a[i].key && a[i-1].seq > a[i].seq)) {
            return 0;
        }
    }
    return 1;
}

static void unit_alloc()
{
    alignas(16) byte mem[256];

    // make: aligned, zeroed, from the front
    xset(mem, 0x5a, countof(mem));
    Arena a = {mem+1, mem+countof(mem)};
    u32 *p = make<u32>(&a, 4);
    expect(p == (u32 *)(mem+4));
    expect(a.beg == mem+20);
    expect(p[0]==0 && p[1]==0 && p[2]==0 && p[3]==0);
    expect(mem[20] == 0x5a);

    // A zero count when the free space is smaller than the alignment
    // pad: null, and beg never passes end. u64 is 4-aligned on i386.
    a = {mem+1, mem+3};
    expect(!make<u64>(&a, 0));
    expect(a.beg==mem+1 && a.end==mem+3);
    a = {mem+1, mem+16};
    expect(make<u64>(&a, 0) == (u64 *)(mem+alignof(u64)));
    expect(a.beg == mem+alignof(u64));

    // Counts that don't fit, negative counts, overflowing products
    a = {mem, mem+64};
    expect(!make<u64>(&a, 9));
    expect(!make<u64>(&a, -1));
    expect(!make<u64>(&a, (iz)1 << (sizeof(iz)*8 - 2)));
    expect(a.beg==mem && a.end==mem+64);
    expect(make<u64>(&a, 8) == (u64 *)mem);
    expect(a.beg == a.end);

    // makeback: aligned, zeroed, from the back
    xset(mem, 0x5a, countof(mem));
    a = {mem, mem+61};
    u32 *q = makeback<u32>(&a, 2);
    expect(q == (u32 *)(mem+52));
    expect(a.end == mem+52);
    expect(q[0]==0 && q[1]==0);
    expect(mem[60] == 0x5a);
    expect(!makeback<u32>(&a, 14));
    expect(makeback<u32>(&a, 13) == (u32 *)mem);
    expect(a.beg==mem && a.end==mem);
    a = {mem+1, mem+9};                 // 8 bytes free, no aligned u64
    expect(!makeback<u64>(&a, 1));
    expect(a.end == mem+9);
    expect(!makeback<u64>(&a, -1));
    expect(makeback<u8>(&a, 0) == (u8 *)(mem+9));

    // makebytes: uninitialized, aligned as asked
    a = {mem+1, mem+32};
    expect(makebytes(&a, 3, 1) == mem+1);
    expect(makebytes(&a, 8, 8) == mem+8);
    expect(a.beg == mem+16);
    expect(!makebytes(&a, 17, 1));
    expect(!makebytes(&a, -1, 1));
    expect(makebytes(&a, 16, 16) == mem+16);
    expect(a.beg == a.end);
    a = {mem+1, mem+4};
    expect(!makebytes(&a, 0, 8));
    expect(a.beg == mem+1);

    // Injection: the allocation that brings the countdown to zero fails,
    // once, and changes nothing
    a = {mem, mem+countof(mem)};
    failcountdown = 2;
    expect(make<u64>(&a));
    byte *beg = a.beg;
    expect(!make<u64>(&a));
    expect(a.beg == beg);
    expect(failcountdown == 0);
    expect(make<u64>(&a));
    byte *end = a.end;
    failcountdown = 1;
    expect(!makeback<u64>(&a));
    expect(a.end == end);
    failcountdown = 1;
    expect(!makebytes(&a, 1, 1));
    expect(failcountdown == 0);

    // The same through swashm_testset, which replaces every hook; a null
    // pointer clears them, injection included
    a = {mem, mem+countof(mem)};
    swashm_Test hooks = {};
    hooks.plain     = 1;
    hooks.failafter = 2;
    swashm_testset(&hooks);
    expect(testhooks.plain==1 && !testhooks.chaos);
    expect(make<u64>(&a));
    expect(!make<u64>(&a));
    expect(make<u64>(&a));
    hooks.failafter = 1;
    swashm_testset(&hooks);
    swashm_testset(0);
    expect(make<u64>(&a));
    expect(!testhooks.plain && !testhooks.failafter && !failcountdown);
    testwork = {5, 7};
    swashm_TestWork tw = swashm_testwork();
    expect(tw.used==5 && tw.budget==7);
    testwork = {};

    // msort: stable, ending in a after an odd or even number of passes,
    // with at most n*ceil(log2(n)) comparisons
    UnitPair items[13], tmp[13];
    for (i32 n = 0; n <= 13; n++) {
        for (i32 i = 0; i < n; i++) {
            items[i] = {(i*7) % 5, i};
        }
        iz work = msort(items, tmp, n, unit_before);
        expect(unit_stable(items, n));
        i32 passes = 0;
        for (i32 w = 1; w < n; w *= 2) {
            passes++;
        }
        expect(work <= n*passes);
    }
    for (i32 i = 0; i < 13; i++) {
        items[i] = {13 - i, i};         // reversed
    }
    msort(items, tmp, 13, unit_before);
    expect(unit_stable(items, 13) && items[0].key==1 && items[12].key==13);

    // Strings
    expect(cstr("abc").len == 3);
    expect(cstr("").len == 0);
    expect(cstr(0).len==0 && !cstr(0).data);
    expect(streq(cstr("abc"), cstr("abc")));
    expect(!streq(cstr("abc"), cstr("abd")));
    expect(!streq(cstr("abc"), cstr("ab")));
    expect(streq(swashm_Str{}, cstr("")));
    expect(strorder(cstr("abc"), cstr("abd")) < 0);
    expect(strorder(cstr("abd"), cstr("abc")) > 0);
    expect(strorder(cstr("ab"), cstr("abc")) < 0);
    expect(strorder(cstr("abc"), cstr("ab")) > 0);
    expect(strorder(cstr("abc"), cstr("abc")) == 0);
    expect(strorder(cstr("\xff"), cstr("a")) > 0);     // unsigned bytes

    // The mem* wrappers accept null pointers with zero lengths
    xcpy(0, 0, 0);
    xmov(0, 0, 0);
    xset(0, 0, 0);
    byte s[8] = "abcdefg";
    xmov(s+1, s, 6);
    expect(s[0]=='a' && s[1]=='a' && s[2]=='b' && s[6]=='f' && s[7]==0);
    xcpy(s, s+4, 3);
    expect(s[0]=='d' && s[2]=='f');
}
