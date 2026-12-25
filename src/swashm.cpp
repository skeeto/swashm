// swashm: WebAssembly interpreter library, unity build root
//
// $ c++ -std=c++20 -O2 -fno-exceptions -fno-rtti -fno-threadsafe-statics
//       -ffp-contract=off -fno-math-errno -c src/swashm.cpp
//
// Include this file in exactly one translation unit of a program; every
// other TU includes swashm.h.
//
// This is free and unencumbered software released into the public domain.
#include "../swashm.h"
#ifdef SWASHM_TEST
#  include "../swashm_test.h"
#endif

#if !defined(__GNUC__)
#  error "swashm: GCC or Clang required"
#endif
#if defined(__clang__) ? __clang_major__ < 17 : __GNUC__ < 12
#  error "swashm: GCC 12 or Clang 17 required"
#endif
#if __cplusplus < 202002L
#  error "swashm: C++20 required"
#endif
#if defined(__FAST_MATH__) || __FINITE_MATH_ONLY__
#  error "swashm: -ffast-math breaks Wasm floating point"
#endif
#if defined(__ASSOCIATIVE_MATH__) || defined(__RECIPROCAL_MATH__) || \
    defined(__NO_SIGNED_ZEROS__)
#  error "swashm: unsafe math optimizations break Wasm floating point"
#endif
static_assert(sizeof(1.0)==8,
              "swashm: -fsingle-precision-constant breaks Wasm floating point");
#if defined(__i386__) && !defined(__SSE2_MATH__)
#  error "swashm: i686 needs -msse2 -mfpmath=sse"
#endif

// Targets known to compile sqrt to one instruction. Others use the
// integer softsqrt: clang for ppc32 and riscv32, and GCC for ppc32
// without fsqrt, all emit a libm call (SI §4.4; embed appendix A).
#if defined(__SSE2_MATH__) || defined(__aarch64__) || \
    defined(__powerpc64__) || defined(_ARCH_PPCSQ) || \
    (defined(__arm__) && defined(__ARM_FP) && (__ARM_FP & 8))
#  define SWASHM_HWSQRT 1
#  if !__has_builtin(__builtin_elementwise_sqrt) && !defined(__NO_MATH_ERRNO__)
#    error "swashm: build with -fno-math-errno"
#  endif
#endif

// clang's unsafe math defines no macro the checks above see, so
// float_control(precise) guards it. clang ignores float_control on ARM32
// and MIPS, with a -Wignored-pragmas warning that -Werror builds must not
// see; there fp contract(off) and the float canaries remain (§17).
#if defined(__clang__)
#  pragma clang diagnostic push
#  pragma clang diagnostic ignored "-Wignored-pragmas"
#  pragma float_control(push)
#  pragma float_control(precise, on)
#  pragma clang diagnostic pop
#  pragma clang fp contract(off)
#else
#  pragma GCC push_options                // no SLP: see interp.cpp's run()
#  pragma GCC optimize("fp-contract=off", "no-tree-slp-vectorize")
#  if defined(__APPLE__)
// The pragma above also turns on section anchors, which GCC leaves off
// on macOS: they reach data through another symbol's address, and the
// linker's -dead_strip then drops or moves it unseen.
#    pragma GCC optimize("no-section-anchors")
#  endif
#  if defined(__SEH__) && defined(__AVX__)
// GCC aligns no stack past 16 bytes for Win64, yet copies 32 or 64 bytes
// to it with moves that fault unless the address is a multiple of that
// (GCC's bug 54412). 128-bit vectors need no more than 16 (gate-avx-pe64).
// A host's -mmove-max=256 overrides this, and no pragma can set that.
#    pragma GCC target("prefer-vector-width=128")
#  endif
#endif
#pragma push_macro("countof")
#undef countof

// Everything internal is in swashm_internal, so that no internal type is
// at global scope with external linkage, where it would meet a host's
// same-named type under LTO (§1.3). Each file starts and ends inside the
// namespace, and leaves it only for swashm.h's names: its opaque structs
// (defs.cpp) and its functions, whose bodies begin with a using-directive.
namespace swashm_internal {
#include "base.cpp"
#include "limits.inc"
#include "defs.cpp"
#include "numeric.cpp"
#include "simd.cpp"
#include "bulk.cpp"
#include "reader.cpp"
#include "types.cpp"
#include "module.cpp"
#include "xlat.cpp"
#include "xlat_simd.cpp"
#include "xlat_exn.cpp"
#include "xlat_gc.cpp"
#include "valid.cpp"
#include "valid_simd.cpp"
#include "valid_exn.cpp"
#include "valid_gc.cpp"
#include "verify.cpp"
#include "interp.cpp"
#include "store.cpp"
#include "exn.cpp"
#include "gc.cpp"
#include "instance.cpp"
#include "api.cpp"
#include "debug.cpp"
}   // namespace swashm_internal
#include "end.inc"
