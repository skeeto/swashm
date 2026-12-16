// host.cpp: swashm inside a house-style unity build (§1.3)
//
// base.cpp is ssg's house base, copied verbatim. After it come
// SWASHM_HOSTBASE and the whole of swashm, then host code that uses
// both: the host's own names, countof and assert still work, and none
// of swashm's internal macros leak out. Built with ssg's flags plus
// -Werror and swashm's mandatory flags, and linked without the C++
// runtime where the toolchain allows it.
//
// This is free and unencumbered software released into the public domain.
#include "base.cpp"
#define SWASHM_HOSTBASE
#include "../../src/swashm.cpp"

#if defined(affirm) || defined(harden) || defined(SWASHM_AFFIRM)
#  error "swashm leaked affirm or harden"
#endif
#if defined(OA) || defined(OB) || defined(OC) || defined(OD) || \
    defined(NEXT) || defined(JUMP) || defined(CHARGE) || defined(TRAP) || \
    defined(SYNC) || defined(ENTERWASM) || defined(RETURN) || \
    defined(CHAOS) || defined(SWASHM_HWSQRT)
#  error "swashm leaked an internal macro"
#endif
#if !defined(countof) || !defined(assert)
#  error "swashm lost the host's countof or assert"
#endif

// The host's platform layer provides this for ssg's base
[[noreturn]] static void os_oom()
{
    __builtin_trap();
}

int main()
{
    static byte mem[1<<16];
    Arena perm = {mem, mem + countof(mem)};

    // The host's own allocator and strings
    Str *names = alloc<Str>(&perm, 2);
    names[0] = "out of fuel";
    names[1] = clone(&perm, names[0]);

    // The public API, from the same translation unit
    swashm_Str s = swashm_statusname(SWASHM_OUTOFFUEL);
    if (!(Str{s.data, s.len} == names[1])) {
        return 1;
    }
    swashm_Arena p  = {perm.beg, perm.end};
    swashm_Load  ld = swashm_load(&p, swashm_Arena{}, swashm_Str{}, 0);
    if (ld.module || ld.status!=SWASHM_MALFORMED || p.beg!=perm.beg) {
        return 2;
    }

    // The internals are reachable too, in their namespace, and work on
    // the host's Arena, which swashm uses from the global scope
    Arena a = perm;
    using swashm_internal::Cell;
    Cell *c = swashm_internal::make<Cell>(&a, 2);
    if (!c || (byte *)c<perm.beg || a.beg>perm.end) {
        return 3;
    }
    return 0;
}
