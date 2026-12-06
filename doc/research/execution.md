# Wasm execution semantics: an implementer's digest

This digest covers what swashm needs to execute Wasm 2.0 exactly: numerics,
memory, tables, control, instantiation, the `spectest` host module, and the
3.0 changes that affect execution. It assumes C++20 written as C, GCC or
Clang, and no libc.

It does not cover decoding or validation. SIMD lane semantics, including
relaxed SIMD, are in the SIMD digest in `doc/research/`.

## Conventions

| Prefix | Path |
|---|---|
| S2 | `ref/spec-2.0/document/core/` |
| I2 | `ref/spec-2.0/interpreter/` (OCaml reference interpreter) |
| T2 | `ref/spec-2.0/test/core/` |
| S3 | `ref/spec-3.0/document/core/` |
| ST3 | `ref/spec-3.0/specification/wasm-3.0/` (SpecTec source; the 3.0 `.rst` files contain only `$${rule-prose: ...}` placeholders) |
| I3 | `ref/spec-3.0/interpreter/` |
| T3 | `ref/spec-3.0/test/core/` |

- `file:N` is a line number. Spec citations also name the section, in case lines drift.
- Verification tags:
  - [ref]: checked against the reference interpreter's source.
  - [test]: checked against a test file.
  - [probe]: checked by compiling, and usually running, a small program. The toolchains were Homebrew Clang 23.1 on arm64 macOS, and GCC 14.2 cross compilers for x86_64-linux-musl, aarch64-linux-musl and i686-w64-mingw32.
  - [unsure]: not verified; treat it as a lead.
- Values are N-bit patterns, with N = 32 or 64. `s(x)` is the two's-complement reading.
- "Trap `m`" means the tests expect a trap whose message *starts with* `m`. The script runner compares by prefix (I2 `script/run.ml`, `assert_message`).
- **3.0 delta** marks behavior that differs in Wasm 3.0. Section 7 gathers them all.

Contents:
0. Host-level rules
1. Numerics
2. Memory
3. Tables and references
4. Control
5. Instantiation
6. The spectest host module
7. 3.0 deltas
8. Discrepancies and open questions

---

## 0. Host-level rules

### 0.1 Keep every value as bits

Store values as raw bit patterns everywhere: on the operand stack, in locals, in globals, in the C API, and in function return values.

| Wasm type | Storage |
|---|---|
| i32, f32 | `u32` |
| i64, f64 | `u64` |
| v128 | 16 bytes |
| references | a pointer-sized word |

Convert to `float` or `double` only inside a small inlined helper that does a single arithmetic operation, using `__builtin_bit_cast`. There are two reasons:

1. **Many results must match bit for bit, including NaN payloads and signalling NaNs (sNaNs).** This covers `abs`, `neg`, `copysign`, loads and stores, and `reinterpret`. It also covers values that are only moved: through locals, globals, `select`, or calls. [test: T2 `float_misc.wast:636-653`, `float_memory.wast`, `conversions.wast:621-642`, `f32_bitwise.wast`]
2. **On i386, `float` and `double` are returned in x87 `st(0)`.** Loading an sNaN into x87 sets its quiet bit, so any out-of-line function that returns a `float` corrupts the payload. [unsure: x87 load behavior is from the Intel SDM; not executed]

### 0.2 Compiler flags and guards

| Requirement | Reason |
|---|---|
| `-fno-math-errno` | Without it, `__builtin_sqrt` and `__builtin_sqrtf` become libm calls with GCC on x86-64 and aarch64, and with Clang on aarch64. [probe] |
| `-ffp-contract=off` | GCC fuses `a*b + c` into an FMA by default on aarch64, even across statements (`t = a*b; return t + c;`), under both `-std=c++20` and `-std=gnu++20`. Clang fuses within one expression. A superinstruction or an inlined constant folder could then fuse `f32.mul` with `f32.add`. [probe] |
| Never `-ffast-math`, `-ffinite-math-only`, `-fassociative-math` or `-fno-signed-zeros` | These break the `x != x` NaN tests, signed zeros, and the 2^52 rounding trick in section 1.2.4. |
| i686: `-msse2 -mfpmath=sse` | x87 excess precision rounds twice and mishandles subnormals, and x87 loads quiet sNaNs. |
| `-msse4.1` (optional, x86) | Lets `__builtin_trunc`, `floor`, `ceil` and `roundeven` compile to `roundss`/`roundsd` instead of libm calls. [probe] |
| i686 with `-nostdlib`: link `-lgcc` | 64-bit `/` and `%` call `__divdi3`, `__udivdi3`, `__moddi3` and `__umoddi3`. [probe: `__moddi3` and `__udivdi3` were emitted] |

Compile-time guards. The macros were checked on GCC 14 (mingw i686, musl x86-64 and aarch64) and Clang 23. GCC for i686 defines `__SSE2_MATH__` only with `-msse2 -mfpmath=sse`; Clang for i686-linux defines it by default. [probe]

```c++
#if defined(__FAST_MATH__) || __FINITE_MATH_ONLY__
#  error "IEEE semantics required: do not build with -ffast-math"
#endif
#if defined(__i386__) && !defined(__SSE2_MATH__)
#  error "i686 requires -msse2 -mfpmath=sse"
#endif
```

### 0.3 The floating-point environment belongs to the host

The interpreter assumes round-to-nearest, no flush-to-zero (FTZ) or denormals-are-zero (DAZ), and masked FP exceptions. A host process can change all three:
- `fesetround`.
- `feenableexcept`.
- Any object linked with GCC `-ffast-math`, which pulls in `crtfastmath.o`. That sets FTZ and DAZ in MXCSR at startup on x86.

There are two options:
- **Document a precondition.**
- **Force the expected state on every host-to-Wasm entry, and restore the host's state on exit and around host calls.**
  - x86: `__builtin_ia32_stmxcsr()` and `__builtin_ia32_ldmxcsr(m)`. These compile on GCC (x86-64 and i686) and on Clang. [probe]
  - AArch64: `__asm__ volatile("mrs %0, fpcr" : "=r"(x))` and the matching `msr`. These compile on both compilers. GCC also has `__builtin_aarch64_get_fpcr` and `set_fpcr`, but Clang does not. [probe]

### 0.4 Runtime symbols the compiler may still emit

- **64-bit division on i686:** libgcc (section 0.2).
- **Popcount:**
  - GCC on baseline x86-64 calls `__popcountdi2`, even for `__builtin_popcountg`.
  - GCC on i686 calls `__popcountsi2` and `__popcountdi2`.
  - Clang and aarch64 inline it.
  - To avoid libgcc, write a SWAR popcount by hand, or use `-mpopcnt`. [probe]
- **Rounding without SSE4.1:**
  - Clang on x86 calls `ceil`, `floor`, `trunc`, `truncf`, `nearbyint`, `rint` and `roundeven`.
  - GCC on x86-64 calls `nearbyint` and `roundeven`. With `-fno-math-errno` it inlines `trunc`, `floor`, `ceil` and `rint`, but see section 1.2.4.
  - GCC on i686 calls `_ceil`, `_floor`, `_trunc`, `_truncf`, `_nearbyint` and `_roundeven`. [probe]
- **`memcpy`, `memmove`, `memset` and `memcmp`:** GCC and Clang may emit these for struct copies, large initializers and `__builtin_mem*`, even when freestanding. A CRT-free consumer must supply them; w64devkit's `-lmemory` does.

### 0.5 Fuzzing notes

- **Treat non-determinism as such when fuzzing against another engine.** NaN sign and payload, `memory.grow`/`table.grow` failure, and exhaustion depth may all differ. Compare NaNs with the canonical/arithmetic rule in section 1.4, or run both engines in a NaN-canonicalizing mode.
- **Run fuzz builds under `-fsanitize=address,undefined`.** The range checks in section 1.3.1 keep float-to-int casts clear of UBSan's `float-cast-overflow`.
- **Never enable `float-divide-by-zero`,** since IEEE division by zero is required behavior here. [unsure: whether `-fsanitize=undefined` includes it varies by compiler and version]

---

## 1. Numerics

Sources:
- S2 `exec/numerics.rst`: the operator definitions.
- S2 `exec/instructions.rst:15` "Numeric Instructions": the instruction-to-operator mapping.
- I2 `exec/ixx.ml`, `fxx.ml`, `i32_convert.ml`, `i64_convert.ml`, `f32_convert.ml` and `f64_convert.ml`. [ref]

The recipes assume `typedef`s `u8`..`u64`, `i8`..`i64`, `f32` (`float`) and `f64` (`double`).

### 1.1 Integer operators

Line numbers are in S2 `exec/numerics.rst`.

| Instruction(s) | Semantics | Edge cases and traps | C/C++ hazard | Safe approach |
|---|---|---|---|---|
| `add` `sub` `mul` (253, 265, 277) | modulo 2^N | none | signed overflow is UB | compute in `u32`/`u64`; never in a type narrower than `int` (promotion makes it signed) |
| `div_u` (289) | floor(a/b) | b = 0 traps `integer divide by zero` | `x/0` is UB; x86 raises `#DE` | test b first |
| `div_s` (307) | s(a)/s(b), truncated toward 0 | b = 0 traps `integer divide by zero`, tested first; a = 0x80..0 and b = -1 traps `integer overflow` | both are UB; x86 `idiv` raises `#DE` for both | see the recipe below |
| `rem_u` (334) | a - b*floor(a/b) | b = 0 traps | as `div_u` | test b first |
| `rem_s` (355) | the result takes the dividend's sign, and \|r\| < \|b\| | b = 0 traps; **INT_MIN rem -1 = 0 and does not trap** (T2 `i32.wast:109`) | `INT_MIN % -1` is UB (C11 6.5.5p6, C++ [expr.mul]) and raises `#DE` on x86 | `b == -1 ? 0 : a % b` |
| `and` `or` `xor` | bitwise | none | none | none |
| `shl` (442) | a << (b mod N) | the count is masked | a shift count >= width is UB, even in C++20 | `a << (b & (N-1))` on an unsigned type |
| `shr_u` (457) | logical shift right by (b mod N) | masked | as above | `a >> (b & (N-1))` |
| `shr_s` (472) | arithmetic shift right by (b mod N) | masked | as above; C++20 defines `>>` of a negative value as arithmetic | `(u32)((i32)a >> (b & 31))` |
| `rotl` `rotr` (487, 502) | rotate by (b mod N) | k = 0 is the identity | `a >> (N - k)` with k = 0 is UB | `a<<(b&31) \| a>>(-b&31)`; GCC and Clang compile it to `rol`/`ror` |
| `clz` `ctz` (518, 531) | count of leading/trailing zero bits | **input 0 gives N** (T2 `i32.wast`: clz(0) = 32) | `__builtin_clz(0)` is undefined | `a ? __builtin_clz(a) : 32`, or `__builtin_clzg(a, 32)` (GCC 14 and Clang 23 [probe]) |
| `popcnt` (544) | number of set bits | none | a libgcc call (section 0.4) | SWAR or `-lgcc` |
| `eqz` (557), comparisons (570-699) | i32 1 or 0 | none | none | signed comparisons through `(i32)a < (i32)b`; C++20 makes the conversion modular, so it is defined |
| `extend8_s` `extend16_s`, and `extend32_s` (i64) (716) | `extend_s(wrap_M(i))`: sign-extend the low M bits | none | none in C++20 | `(u32)(i32)(i8)a` |
| `i32.wrap_i64` (1754) | the low 32 bits | none | none | `(u32)a` |
| `i64.extend_i32_s`/`_u` (1739, 1723) | sign or zero extension | none | none | `(u64)(i64)(i32)a`, `(u64)a` |

Recipes, shown for N = 32:

```c++
case DIV_S:
    if (b == 0)                      return trap(T_DIVZERO);   // checked first [ref ixx.ml]
    if (a == 0x80000000 && b == ~0u) return trap(T_OVERFLOW);
    r = (u32)((i32)a / (i32)b);
case REM_S:
    if (b == 0) return trap(T_DIVZERO);
    r = b == ~0u ? 0 : (u32)((i32)a % (i32)b);                 // never evaluates INT_MIN % -1
case ROTL:  r = a<<(b & 31) | a>>(-b & 31);
case SHR_S: r = (u32)((i32)a >> (b & 31));
```

The check order matters for the message: T2 `i32.wast` expects INT_MIN / 0 to give `integer divide by zero`.

### 1.2 Floating-point operators

**Rounding and exceptions.** Every operation is IEEE 754 binary32 or binary64, rounding to nearest with ties to even (S2 `exec/numerics.rst:956` "Rounding"). Exception flags are never observable, and quiet and signalling NaN inputs behave the same except for the payload rule below.

**NaN rule** (S2 `exec/numerics.rst:1037` "NaN Propagation"). This applies to every float operator except `fneg`, `fabs` and `fcopysign`. When the result is a NaN:
- Its sign is unspecified.
- If every NaN input is canonical, or there are no NaN inputs, the payload is canonical.
- Otherwise the result may be any *arithmetic* NaN.

Definitions:
- **Canonical NaN:** quiet bit set, all other payload bits clear. f32 `0x7fc00000`/`0xffc00000`; f64 `0x7ff8000000000000`/`0xfff8000000000000`.
- **Arithmetic NaN:** quiet bit set (`0x00400000` for f32, `0x0008000000000000` for f64); other payload bits arbitrary.
- A canonical NaN is also an arithmetic NaN.

Consequences:
- **Hardware that quiets an input NaN or returns a default NaN conforms.** x86 SSE returns the first source operand, quieted, or the default NaN `0xFFC00000`. AArch64 with FPCR.DN=0 propagates the first NaN, quieted, or returns `0x7FC00000`. RISC-V always returns `0x7fc00000`. Signs are free, so x86's negative default NaN is fine. [unsure: hardware NaN rules are from the Intel SDM, ARM ARM and RISC-V manual; not probed]
- **Always producing the positive canonical NaN also conforms.** That is exactly the 3.0 deterministic profile (section 7.7).
- **Legacy MIPS does not conform.** Pre-R6 parts with NaN2008=0 invert the quiet bit and would need software fix-ups.

#### 1.2.1 Arithmetic

Line numbers are in S2 `exec/numerics.rst`.

| Op | Required results and edge cases | Hazard | Approach |
|---|---|---|---|
| `add` (1060) | IEEE sum; (+0)+(-0) = +0; x+(-x) = +0; inf-inf = NaN | x87 double rounding; host FTZ/DAZ (section 0.3) | `x + y` on SSE2 or NEON |
| `sub` (1100) | IEEE; (+0)-(+0) = +0; (-0)-(+0) = -0 | as above | `x - y` |
| `mul` (1147) | IEEE; inf*0 = NaN; the sign is the xor of the signs | FMA contraction | `-ffp-contract=off` |
| `div` (1190) | x/±0 = ±inf for finite x != 0; 0/0 and inf/inf = NaN | ISO C calls float division by zero UB; GCC and Clang follow IEEE (Annex F) | `x / y` |
| `sqrt` (1359) | sqrt(-0) = -0; any negative, including -inf, gives NaN; +inf gives +inf | a libm call unless `-fno-math-errno` | `__builtin_sqrt` |

#### 1.2.2 min and max

S2 `exec/numerics.rst:1239` and `:1268`:
- If either operand is NaN, the result is NaN (under the NaN rule).
- min(±0, ∓0) = -0, and max(±0, ∓0) = +0.
- Otherwise return the smaller (min) or larger (max) value. Infinities follow from this.

Neither C nor SSE matches:
- C `fmin`/`fmax` return the non-NaN operand.
- SSE `minss`/`maxss` return the second operand on a NaN or a zero tie. [unsure: from the SDM]

The recipe below mirrors I2 `fxx.ml`, which uses OR for min and AND for max when the operands compare equal. [ref]

```c++
static u32 f32_min(u32 a, u32 b)
{
    f32 x = __builtin_bit_cast(f32, a), y = __builtin_bit_cast(f32, b);
    if (x != x || y != y) return __builtin_bit_cast(u32, x + y);  // NaN, by the payload rule
    if (x == y)           return a | b;    // differ only as +0/-0: OR gives -0
    return x < y ? a : b;
}
// f32_max: identical, but `a & b` (giving +0) and `x > y`.
// Deterministic profile: return 0x7fc00000 instead of x + y.
```

#### 1.2.3 abs, neg, copysign: bit operations only

S2 `exec/numerics.rst:1313`, `:1337` and `:1297`. These operators are outside the NaN rule, so sNaN payloads must survive exactly. [test: T2 `float_misc.wast:636-653`, `f32_bitwise.wast`, `f64_bitwise.wast`]

| Op | f32 | f64 |
|---|---|---|
| abs | `a & 0x7fffffff` | `a & 0x7fffffffffffffff` |
| neg | `a ^ 0x80000000` | `a ^ 0x8000000000000000` |
| copysign | `(a & 0x7fffffff) \| (b & 0x80000000)` | likewise |

This matches I2 `fxx.ml`: `abs = x & max_int`, `neg = x ^ min_int`, `copysign = abs x | (y & min_int)`. [ref]

#### 1.2.4 ceil, floor, trunc, nearest

S2 `exec/numerics.rst:1387`, `:1412`, `:1437` and `:1465`:
- NaN gives NaN (under the NaN rule). ±inf and ±0 are returned unchanged.
- `ceil`: inputs in (-1, 0) give -0.
- `floor`: inputs in (0, 1) give +0.
- `trunc`: keeps the sign, so (-1, 0) gives -0 and (0, 1) gives +0.
- `nearest`: ties go to even; (0, 0.5] gives +0 and [-0.5, 0) gives -0.

Hazards:
- C `round` rounds ties away from zero. `rint` and `nearbyint` depend on the dynamic rounding mode. `roundeven` is C23.
- **GCC's inline SSE2 `trunc`/`floor`/`ceil` on baseline x86-64 returns NaN inputs unchanged.** It compares `|x|` against 2^52 with `ucomisd`/`jbe`, and an unordered compare takes the "already integral" branch. An sNaN therefore comes back unquieted, which fails the `nan:arithmetic` checks in T2 `f64.wast`. [probe: read from the asm, not executed] musl's `trunc` likewise appears to return NaN unchanged. [unsure: from memory of the musl source]
- **Always test for NaN before using a hardware or builtin rounding instruction.**

On SSE4.1 or aarch64, use the builtins, which compile to single instructions [probe]. Otherwise use this software version:

```c++
static u64 f64_trunc(u64 x)
{
    u64 a = x & 0x7fffffffffffffff;
    if (a > 0x7ff0000000000000) return x | 0x0008000000000000; // NaN: quiet it
    int e = (int)(a >> 52) - 1023;
    if (e >= 52) return x;                                     // integral, or inf
    if (e < 0)   return x & 0x8000000000000000;                // |x| < 1: ±0
    return x & ~(0x000fffffffffffff >> e);
}
static u64 f64_floor(u64 x)    // ceil: `if (r < bitcast(x)) r += 1.0`
{
    f64 r = __builtin_bit_cast(f64, f64_trunc(x));
    if (r > __builtin_bit_cast(f64, x)) r -= 1.0;              // negative non-integers only
    return __builtin_bit_cast(u64, r);
}
static u64 f64_nearest(u64 x)
{
    u64 a = x & 0x7fffffffffffffff;
    if (a > 0x7ff0000000000000) return x | 0x0008000000000000;
    if (a >= 0x4330000000000000) return x;                     // |x| >= 2^52
    f64 r = (__builtin_bit_cast(f64, a) + 0x1p52) - 0x1p52;    // FPU rounds ties to even
    return __builtin_bit_cast(u64, r) | (x & 0x8000000000000000);
}
// f32: bias 127, mantissa mask 0x007fffff, quiet bit 0x00400000,
//      threshold 0x4b000000 (2^23), constant 0x1p23f.
```

- The f32 versions match `__builtin_truncf`, `floorf`, `ceilf` and `roundevenf` on all 2^32 inputs. A NaN output must equal the input with the quiet bit set. [probe: exhaustive, `f32x.c`]
- The f64 versions match on 2×10^7 random inputs plus the edge cases. [probe: `verify.c`]
- The `nearest` trick needs the addition and subtraction done in the target precision, so it needs SSE2 on i686, never x87. The compiler must also not reassociate them (no `-ffast-math`).

#### 1.2.5 Comparisons

S2 `exec/numerics.rst:1494-1685`. `eq`, `ne`, `lt`, `gt`, `le` and `ge` return i32 1 or 0:
- A NaN operand gives 0, except `ne`, which gives 1.
- +0 equals -0.

C comparisons on float values do exactly this, unless `-ffinite-math-only` is in effect. [test: T2 `f32_cmp.wast`, `f64_cmp.wast`]

### 1.3 Conversions

#### 1.3.1 Trapping float-to-int truncation

S2 `exec/numerics.rst:1767` (`trunc_u`) and `:1793` (`trunc_s`); I2 `exec/i32_convert.ml` and `i64_convert.ml`. [ref]
- **NaN traps `invalid conversion to integer`, and is tested first.**
- **Out-of-range values, including ±inf, trap `integer overflow`.**
- After the range check, the C cast is defined. C++ [conv.fpint] makes a cast UB only when the truncated value is unrepresentable.

| Instruction | Valid iff | Trap test (after the NaN test) | Extreme valid inputs |
|---|---|---|---|
| `i32.trunc_f32_s` | -0x1p31 <= x < 0x1p31 | `x >= 0x1p31f \|\| x < -0x1p31f` | 0x1.fffffep30 (2147483520); -0x1p31 |
| `i32.trunc_f32_u` | -1 < x < 0x1p32 | `x >= 0x1p32f \|\| x <= -1.0f` | 0x1.fffffep31 (4294967040); -0x1.fffffep-1 |
| `i32.trunc_f64_s` | -0x1.00000002p31 < x < 0x1p31 | `x >= 0x1p31 \|\| x <= -0x1.00000002p31` | 0x1.fffffffffffffp30 (about 2147483647.9999998); -0x1.00000001fffffp31 (about -2147483648.9999995) |
| `i32.trunc_f64_u` | -1 < x < 0x1p32 | `x >= 0x1p32 \|\| x <= -1.0` | 0x1.fffffffffffffp31; -0x1.fffffffffffffp-1 |
| `i64.trunc_f32_s` | -0x1p63 <= x < 0x1p63 | `x >= 0x1p63f \|\| x < -0x1p63f` | 0x1.fffffep62 (9223371487098961920); -0x1p63 |
| `i64.trunc_f32_u` | -1 < x < 0x1p64 | `x >= 0x1p64f \|\| x <= -1.0f` | 0x1.fffffep63 |
| `i64.trunc_f64_s` | -0x1p63 <= x < 0x1p63 | `x >= 0x1p63 \|\| x < -0x1p63` | 0x1.fffffffffffffp62 (9223372036854774784); -0x1p63 |
| `i64.trunc_f64_u` | -1 < x < 0x1p64 | `x >= 0x1p64 \|\| x <= -1.0` | 0x1.fffffffffffffp63 (18446744073709549568) |

- The trap tests were checked against an exact reference: exhaustively over all f32 inputs, and over ±4000 ulps around every f64 bound. [probe: `trunc.c`]
- T2 `conversions.wast:64-188` exercises these boundaries. [test] Examples:
  - `i32.trunc_f32_s`: 2147483520.0 succeeds; 2147483648.0 and -2147483904.0 trap.
  - `i32.trunc_f64_s`: -2147483648.9 gives -2147483648; -2147483649.0 traps.
  - `i32.trunc_f32_u`: 4294967040.0 gives -256.
  - NaN inputs, including nan:0x200000, trap `invalid conversion to integer`.
- Casts once a value is in range:
  - `(i32)x` and `(i64)x` directly.
  - u32: `(u32)(i64)x`.
  - u64 from x >= 0x1p63: `(u64)(i64)(x - 0x1p63) ^ 0x8000000000000000`. The subtraction is exact (Sterbenz), and this is I2's own method. A plain `(u64)x` is also correct on x86-64, aarch64 and i686 GCC once the input is range-checked; i686 uses x87 `fistpq` inside a control-word save/restore. [probe: asm]

#### 1.3.2 Saturating truncation (`trunc_sat`)

S2 `exec/numerics.rst:1819` and `:1841`; I2 `i32_convert.ml` and `i64_convert.ml` `trunc_sat_*`. [ref]
- NaN gives 0.
- Signed: anything below the valid range, including -inf, gives INT_MIN; anything at or above 2^(N-1), including +inf, gives INT_MAX.
- Unsigned: x <= -1, including -inf, gives 0; x >= 2^N gives all ones. Values in (-1, 0) truncate to 0.
- The bounds are the same as in section 1.3.1: clamp where that table traps.

#### 1.3.3 Int-to-float conversion (`convert`)

S2 `exec/numerics.rst:1907` and `:1920`. The result is a single IEEE rounding of the exact integer.

| Instruction | Safe implementation |
|---|---|
| `f64.convert_i32_s/u` | exact, so any cast works |
| `f32.convert_i32_s` | `(f32)(i32)x`: one rounding |
| `f32.convert_i32_u` | `(f32)(u32)x`. Compilers widen to a signed 64-bit conversion or go through `double`; u32 to f64 is exact, so either way rounds once. [unsure: not probed on every target] |
| `f64.convert_i64_s` | `(f64)(i64)x`: one rounding (`cvtsi2sdq`, `scvtf`, or i686 `fildq` then `fstpl`) |
| `f64.convert_i64_u` | `(f64)x` is fine on x86-64, aarch64 and i686 GCC. That last uses `fildq` and `fadd 2^64`, which rounds once under both x87 precision-control settings [unsure: from analysis]. I2's portable method: if `(i64)x >= 0`, convert directly; otherwise convert `x>>1 \| (x&1)` and multiply by 2. |
| `f32.convert_i64_s/u` | **Rounds twice if done through f64.** See below. |

The double-rounding pitfall: `(f32)(f64)x` is wrong. For example, u64 0x8000008000000001 gives 0x5f000000 (0x1p63) instead of 0x5f000001 (0x1.000002p63). [probe]
- A direct `(f32)x` is correct on x86-64 (`cvtsi2ssq`, plus a sticky halving sequence for u64) and on aarch64 (`ucvtf`/`scvtf`).
- On i686, GCC emits `fildq`, then `fadds 2^64` when the sign bit is set, then `fstps`. For u64 >= 2^63 this rounds twice when x87 precision control is 53-bit. That is the Windows default for new threads (control word 0x27F), and CRT-free programs do not reset it. [probe: asm; the wrong result comes from analysis, not a Windows run]

Portable version, using I2 `f32_convert.ml`'s sticky-bit method:

```c++
static u32 f32_convert_u64(u64 x)
{
    f64 d;
    if (x < (u64)1<<53) {
        d = (f64)(i64)x;                          // exact
    } else {
        u64 r = x>>12 | ((x & 0xfff) != 0);       // keep a sticky bit
        d = (f64)(i64)r * 0x1p12;                 // exact: r < 2^52
    }
    return __builtin_bit_cast(u32, (f32)d);       // the only rounding
}
static u32 f32_convert_s64(i64 x)
{
    u64 m = x < 0 ? -(u64)x : (u64)x;
    f64 d;
    if (m < (u64)1<<53) {
        d = (f64)x;
    } else {
        i64 r = x>>12 | ((x & 0xfff) != 0);       // arithmetic shift (defined in C++20)
        d = (f64)r * 0x1p12;
    }
    return __builtin_bit_cast(u32, (f32)d);
}
```

- Both match hardware `ucvtf`/`scvtf` on 2×10^7 random inputs. [probe: `verify.c`]
- T2 `conversions.wast:454-540` contains the trap vectors. [test]
  - `f32.convert_i64_s`: 0x0020000020000001 gives 0x1.000002p+53, and 0x8000004000000001 gives -0x1.fffffep+62.
  - `f32.convert_i64_u`: 0x8000008000000001 gives 0x1.000002p+63, and 0x7fffffbfffffffff gives 0x1.fffffep+62.
  - `f32.convert_i32_u`: 0x80000081 gives 0x1.000002p+31.
  - `f64.convert_i64_u`: 0x8000000000000401 gives 0x1.0000000000001p+63.

#### 1.3.4 promote and demote

S2 `exec/numerics.rst:1863` (promote) and `:1882` (demote).
- Non-NaN inputs: promote is exact. Demote rounds IEEE-style; overflow gives ±inf, subnormal results are rounded correctly, and ±0 and ±inf are kept.
- NaN inputs: a canonical NaN gives a canonical NaN; any other NaN gives some arithmetic NaN.
- Hardware conforms (`cvtss2sd`/`cvtsd2ss` and AArch64 `fcvt`): it quiets the NaN and keeps the high payload bits, so canonical stays canonical.
- I2 does the same: demote computes `sign | high 23 payload bits | 0x7fc00000`; promote computes `sign | payload<<29 | 0x7ff8000000000000`. [ref]
- Tests: T2 `conversions.wast:560-563` and `:607-610`.

#### 1.3.5 reinterpret

S2 `exec/numerics.rst:1935`: the identity on bits. It is a no-op when values are stored as bits. T2 `conversions.wast:621-642` checks that sNaN patterns survive.

### 1.4 What the tests check for floats

I2 `script/run.ml:374-389` (`assert_nan_pat`, `assert_num_pat`). [ref]

| Expected | Passes when |
|---|---|
| a number | bit-exact equality, so -0 is not +0 and NaN payloads must match |
| `nan:canonical` | f32 bits are `0x7fc00000` or `0xffc00000`; f64 bits are `0x7ff8000000000000` or `0xfff8000000000000` |
| `nan:arithmetic` | f32 `(bits & 0x7fc00000) == 0x7fc00000`; f64 `(bits & 0x7ff8000000000000) == 0x7ff8000000000000` (sign free) |

| File | `nan:canonical` | `nan:arithmetic` |
|---|---|---|
| f32.wast | 446 | 467 |
| f64.wast | 446 | 467 |
| float_exprs.wast | 38 | 25 |
| conversions.wast | 4 | 4 |
| float_misc.wast | 1 | 0 |

- `f32.wast` and `f64.wast` feed sNaN inputs (`nan:0x200000` for f32, where the quiet bit is `0x400000`) to arithmetic, `sqrt`, `min`/`max` and the rounding operators, and expect `nan:arithmetic`. Passing an sNaN through unchanged fails.
- Exact NaN payloads and signs are expected wherever a value is only moved or sign-manipulated: T2 `f32_bitwise.wast`, `f64_bitwise.wast`, `float_misc.wast:636-653`, `float_memory.wast`, `conversions.wast:621-642`.

---

## 2. Memory

### 2.1 Memory instances (2.0)

- **There is at most one memory, index 0** (multi-memory is a 3.0 delta, section 7.2).
- **A memory is a byte vector plus an optional maximum.** Its length is a multiple of a 64 KiB page.
- **Limits must be within 65536 pages, with min <= max** (S2 `valid/types.rst:14` "Limits" and `:131` "Memory Types"). Violations are validation errors: T2 `memory.wast:56-88` expects "memory size must be at most 65536 pages (4GiB)".
- **New memory and grown pages are zeroed** (T2 `memory_grow.wast:64-97`).
- **The byte length can reach 2^32,** so keep it in `u64` (or `size_t` on 64-bit hosts).
- **Allocating the minimum size may fail.** I2 `runtime/memory.ml` raises SizeOverflow above 0x10000 pages. An implementation may also run out of memory at instantiation; T2 `data.wast:222-228` has a commented-out 4 GiB case that expects "either out of memory or out of bounds". So the API needs a resource-failure result for instantiation, distinct from link errors and traps.

### 2.2 Effective address and the bounds check

Loads and stores: S2 `exec/instructions.rst:1724` (`t.load`) and `:2037` (`t.store`).
- **The alignment in `memarg {align, offset}` is only a hint.** Validation requires alignment <= natural, and it has no runtime effect. Unaligned access must work, so use `__builtin_memcpy`, which compiles to one unaligned load or store on x86 and AArch64.
- **ea = i + offset, computed exactly.** i is the popped i32 and offset is u32, so ea can reach 2^33-2 with no wraparound.
- **If ea + N/8 > len, trap `out of bounds memory access`.** A store performs this check before writing anything, so a straddling store writes no bytes. I found no 2.0 test that observes a partial write; the spec rule forbids one.

```c++
u64 ea = (u64)i + offset;                 // < 2^33: cannot overflow
if (ea + size > mem->len) return trap(T_OOB_MEM);   // size = 1, 2, 4, 8 or 16
u8 *p = mem->data + ea;                   // form the pointer only after the check
```

Never compute `mem->data + i + offset` before the check: forming an out-of-bounds pointer is UB even without dereferencing it.

Tests:
- T2 `address.wast:88-211`: `offset=4294967295` traps at i = 0 and i = 1.
- T2 `memory_trap.wast:21-32`: accesses near the end, i = -4 .. 0x80000000, relative to the size.
- T2 `memory_trap.wast:111-231`: accesses straddling 0x10000.
- `load.wast`, `store.wast`, `align.wast`.

Narrow loads and stores:
- `load8_s/u`, `load16_s/u` and the i64 `load32_s/u` sign- or zero-extend the loaded value.
- `store8`, `store16` and `store32` store the low bits.

### 2.3 Byte order

- **Memory is always little-endian** (S2 `exec/numerics.rst:197` "Storage").
- **On a big-endian host, swap after `__builtin_memcpy`.** Use `__builtin_bswap16/32/64` under `#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__`. For f32 and f64, swap the integer bits; never pass them through FPU registers.
- **Byte-granular operations need no swapping:** data segments, `memory.fill`/`copy`/`init`, and v128 byte lanes (see the SIMD digest).
- **Never type-pun a narrower value out of a wider stack or local slot through memory.** Reading an i32 as the first 4 bytes of a `u64` slot breaks on big-endian hosts. Convert with integer casts.
- **Test:** T2 `endianness.wast`. A big-endian run is possible under QEMU user mode (for example powerpc).

### 2.4 memory.size and memory.grow

Sources: S2 `exec/instructions.rst:2172` (size) and `:2201` (grow), and `exec/modules.rst:397` "Growing memories".
- **`memory.size`** pushes the current page count as an i32.
- **`memory.grow`** pops n, a u32 page count, then either:
  - fails: pushes -1 (0xffffffff) and leaves memory unchanged; or
  - succeeds: pushes the old page count and appends n×65536 zero bytes.
- **It must fail if old + n > 65536, or if old + n exceeds the declared maximum.** Compute old + n in u64.
- **It may fail for any other reason,** which is how resource limits are reported.
- **On success, the instance's type min becomes the new size.** This matters for later import matching (section 5.2).
- **I2** (`runtime/memory.ml`): new = old + delta; a u32 wrap raises SizeOverflow, invalid limits raise SizeLimit, and allocation failure raises OutOfMemory. `memory.grow` turns all three into -1. [ref]

Tests:
- T2 `memory_grow.wast:41-48`, starting at 0 pages:

  | Call | Result |
  |---|---|
  | grow 0 | 0 |
  | grow 1 | 0 |
  | grow 0 | 1 |
  | grow 2 | 1 |
  | grow 800 | 3 |
  | grow 0x10000 | -1 |
  | grow 64736 | -1 |
  | grow 1 | 803 |

  **This file needs at least 804 pages (about 52.7 MB) to succeed.**
- T2 `memory_grow.wast:51-62`: max 10.
- T2 `memory_size.wast:29-40`: max 2; grow 3 fails.
- T2 `linking.wast:359-382`: Mm.mem is declared (1 5) but imported as (1 8). The grow results are 1, 1, 3, 3, 4, 5, -1, 5: **the instance's own maximum applies**, not the importer's declaration.

Interpreter consequences:
- **If growing moves the data pointer, reload every cached base and length** after `memory.grow` and after every call. The callee, or a host function re-entering Wasm, may have grown memory.
- **Growing by copying in an arena leaves the old block behind.** Geometric growth keeps the waste below the final size. Alternatively, reserve the declared maximum when it is small.

### 2.5 Bulk memory

S2 `exec/instructions.rst:2265` (fill), `:2341` (copy), `:2458` (init) and `:2549` (`data.drop`). The operands are pushed as d, then val or s, then n, so n is popped first.

| Instruction | Traps `out of bounds memory access` iff (sums in u64) | Effect |
|---|---|---|
| `memory.fill` d val n | d + n > len | n bytes of `val & 0xff` |
| `memory.copy` d s n | s + n > len or d + n > len | memmove (safe with overlap) |
| `memory.init x` d s n | s + n > \|data_x\| or d + n > len | copy from data segment x |
| `data.drop x` | never | data_x becomes empty |

Rules:
- **A trapping bulk operation writes nothing,** because the check happens first (2.0).
- **n = 0 succeeds at exactly the end** (d = len or s = len) **and traps past it.**
- **The spec defines copy element by element,** forward when d <= s and backward otherwise. That is memmove.
- **A dropped segment has length 0,** so after a drop only s = 0 with n = 0 succeeds. `data.drop` is idempotent.
- **Active segments are dropped once instantiation applies them.**

Tests in T2 `bulk.wast`:
- 26-52: fill. The value is truncated to its low byte (35-37: 0xbbaa stores 0xaa). Filling at 0x10000 with n = 0 succeeds; at 0x10001 with n = 0 it traps. A failed fill writes nothing.
- 104-110: copy with n = 0 at 0x10000 succeeds in either position; at 0x10001 it traps.
- 138-150: init. (0xfffe, 0, 3) traps and leaves 0xfffe unchanged. (0x10000, 0, 0) succeeds. (0x10001, 0, 0) and (0, 5, 0) trap.
- 153-176: drop twice; afterwards init with length 0 succeeds and length 1 traps. This holds for passive segments and for active segments after instantiation.

More coverage: T2 `memory_fill.wast`, `memory_copy.wast`, `memory_init.wast`.

Implementation notes:
- **Charge fuel in proportion to n**, so a 4 GiB `memory.fill` is not "one instruction".
- **A drop only zeroes the length.** The bytes can stay in the arena or point into the module binary.

### 2.6 3.0 deltas for memory

These are covered in section 7: multi-memory (7.2) and 64-bit addresses (7.3).

---

## 3. Tables and references

### 3.1 Reference values

Source: S2 `exec/runtime.rst:18` "Values".
- **2.0 has two reference types, `funcref` and `externref`,** each with its own null (`ref.null func`, `ref.null extern`). There is no conversion between them.
- **A `funcref` is null or a function address.** Represent it as a pointer to the function instance, with 0 for null.
- **An `externref` is null or an opaque host value.**
  - The tests pass `ref.extern N` and compare by identity. **`ref.extern 0` is not null** (T2 `ref_is_null.wast:33-41`). [test]
  - So the API's null must be distinct from every host value. One option: a pointer-sized word with 0 meaning null, where the host never passes 0 as a non-null externref. The harness can then map `ref.extern N` to N+1, or to a pointer.
- **2.0 tests check only null funcref results** (`(ref.null func)`). Non-null funcrefs are checked indirectly through `ref.is_null` or `call_indirect`. 3.0 scripts add type patterns (I3 `script/run.ml:406-418`): `(ref.func)` matches any non-null function reference, and `(ref.null)` matches any null. I3's matcher accepts any value at all for `(ref.extern)`.
- **Locals of reference type start as null,** and so do new tables.

### 3.2 Table instructions (2.0)

Sources: S2 `exec/instructions.rst:1203` "Table Instructions", and `exec/modules.rst:361` "Growing tables".
- **Limits are valid within 2^32-1 entries** (T2 `table.wast:8-36`). `(table 0 0xffff_ffff funcref)` must instantiate.
- **Every bounds trap is `out of bounds table access`.** Index comparisons are unsigned: T2 `table_get.wast:36` uses i = -1.

| Instruction (S2 line) | Pushed operands | Trap iff | Effect |
|---|---|---|---|
| `table.get x` (1208) | i | i >= len | push elem[i] |
| `table.set x` (1251) | i, val | i >= len | elem[i] = val |
| `table.size x` (1296) | none | never | push len |
| `table.grow x` (1325) | val, n | never | **fails** (push -1) **if old + n >= 2^32** (computed in u64) **or exceeds max**; may fail otherwise. On success, append n copies of val and push old len. |
| `table.fill x` (1393) | i, val, n | i + n > len | set n entries to val |
| `table.copy x y` (1468) | d, s, n | s + n > len(y) or d + n > len(x) | memmove semantics, including when x = y |
| `table.init x y` (1589) | d, s, n | s + n > \|elem_y\| or d + n > len(x) | copy references from segment y |
| `elem.drop x` (1680) | none | never | elem_x becomes empty |

Tests:
- T2 `table_grow.wast:41-50`: 0x10 + 0xffff_fff0 = 2^32 gives -1.
- T2 `table_grow.wast:67-81`: max 10.
- T2 `bulk.wast:198-239`: an out-of-bounds `table.init` writes nothing. Lines 219-222 then expect `uninitialized element 2` from `call_indirect`. n = 0 succeeds at the end and traps past it.
- T2 `bulk.wast:243-269`: `elem.drop`, which behaves like `data.drop`.
- T2 `elem.wast:340-360`: after instantiation, active **and declarative** segments are dropped, so `table.init` with n = 1 traps.
- Also `table_fill.wast`, `table_copy.wast`, `table_init.wast`.

### 3.3 call_indirect

Source: S2 `exec/instructions.rst:2841`. In 2.0 the form is `call_indirect x y`: x is the table and y is the type.

| Step | Action | Trap if it fails |
|---|---|---|
| 1 | Pop i (i32) | none |
| 2 | Check i < len(table x) | `undefined element` |
| 3 | Load r = elem[i]; check r is not null | `uninitialized element` |
| 4 | Check that the type of function r equals the module's type y | `indirect call type mismatch` |
| 5 | Invoke r | none |

- **I2's messages carry the index:** `undefined element <i>`, `uninitialized element <i>` (`exec/eval.ml`, `func_ref`). [ref] Prefix matching makes the suffix harmless, and T2 `bulk.wast:221` even expects "uninitialized element 2".
- **Type equality is structural:** identical parameter and result sequences, whichever module defined the type. [ref: I2 compares `FuncType` values] **3.0 delta:** see section 7.5.
  - Tests: T2 `linking.wast:134-227` (Mt, Nt and Ot share a table; the type mismatch is at line 189), `call_indirect.wast`, `func_ptrs.wast`.
- **Recipe:** intern function types across the whole store (hash-consing). Then every function instance, host functions included, and every (module, type index) pair maps to one integer, and step 4 is a single integer compare.

### 3.4 Reference instructions

Source: S2 `exec/instructions.rst:190` "Reference Instructions".
- **`ref.null t`** (195): push a null of type t.
- **`ref.is_null`** (206): pop a reference; push 1 if it is null, else 0.
- **`ref.func x`** (232): push the address of the current module's function x. Validation limits x to declared references; there is no runtime check.

---

## 4. Control

Source: S2 `exec/instructions.rst:2579` "Control Instructions".

### 4.1 Blocks and labels

Sources: `block` (2610), `loop` (2638), `if` (2666); "Blocks" (2912).
- **Block types:** empty, a single value type, or a type index [t1\*] -> [t2\*] (multi-value). The params are taken from the operand stack and are visible inside the block.
- **Label arity and continuation:**

  | Construct | Label arity | Continuation |
  |---|---|---|
  | `block`, `if` | number of results | after `end` |
  | `loop` | number of params | the loop start (multi-value loops carry params on back-edges) |

- **`if`** pops an i32 c and runs the then-arm if c != 0, else the else-arm (a missing else is empty).

### 4.2 Branches and return

- **`br l`** (2695): l counts enclosing labels outward from 0. Pop the label's arity values, drop all operands and inner labels down to the label's entry height, push the values back, and jump to the continuation.
- **`br_if l`** (2731): pop an i32. If it is nonzero, do `br l`; otherwise continue with the operands untouched.
- **`br_table l* lN`** (2758): pop an i32 i. Branch to l\*[i] if i < \|l\*\| as **unsigned**, else to lN. Negative indices go to the default (T2 `br_table.wast`).
- **`return`** (2787): branch out of the function's outermost label with the function's result arity.
- **Technique:** validation knows each target's static stack height. Precompute (target pc, arity, height) so that `br` is "copy the arity slots down, set sp, jump".

### 4.3 Calls and frames

Sources: `call` (2821); "Function Calls" (2965), "Returning from a function" (3018), "Host Functions" (3049).
- **`call x`** invokes the current module's function x.
- **Invoking [t1^n] -> [t2^m]:**
  - Pop n arguments.
  - Locals are the arguments, then the declared locals set to zero: i32/i64 0, f32/f64 +0.0, v128 0, references null.
  - Push a frame with arity m and run the body as a block with arity m.
- **A host function may trap, or return values of exactly its result types.** It may extend the store, including by calling back into Wasm, but never remove instances. The C API should type-check host results, or define them as trusted.
- **Evaluation is strictly left to right** (T2 `left-to-right.wast`).

### 4.4 Other control and parametric instructions

- **`unreachable`** (2597) traps `unreachable`. I2's message is "unreachable executed".
- **`nop`, `drop`.**
- **`select`, with or without a type,** pops i32 c, then v2, then v1, and pushes c != 0 ? v1 : v2.
- **`local.get`, `local.set`, `local.tee`, `global.get`, `global.set`** need no runtime checks: validation guarantees the types, and that `global.set` targets a mutable global.

### 4.5 Call depth and stack exhaustion

**Limits.** S2 `appendix/implementation.rst:117` "Execution" lets implementations limit:
- call depth;
- operand stack size;
- label nesting.

Hitting a limit is resource exhaustion, not a trap.

**Exhaustion tests.** The tests use `assert_exhaustion "call stack exhausted"`, 15 times in all:
- `call.wast:337-338`: runaway and mutual-runaway.
- `call_indirect.wast:585-586`.
- `fac.wast:109`: `fac-rec` 2^30.
- `skip-stack-guard-page.wast:2275-2284`: recursion through a function with about 1000 locals, written to jump past native guard pages.

**Depth the passing tests need.** The deepest case I found is `odd(200)` in `call.wast:334` and `call_indirect.wast:582`, about 201 nested frames. I2 and I3 both default to a budget of 256 frames (`main/flags.ml:8` and `:9`). Tail calls consume no budget.

**Design implications:**
- **Run Wasm on an interpreter-managed, arena-bounded stack, not native recursion.** At each call, check `sp + frame_size > limit`, where the frame size is the locals plus the maximum operand height from validation. Exceeding it is exhaustion.
- **Bound host-to-Wasm re-entrancy separately.** Each nesting uses native stack.
- **Cap the local count during validation.**

### 4.6 Trap catalogue (2.0)

These counts come from the wast2json conversion of T2. Every `.err` file was empty.

| Kind | Raised by | Test text (prefix) | Count |
|---|---|---|---|
| unreachable | `unreachable`; a start function | `unreachable` | 71 `assert_trap`, 2 `assert_uninstantiable` |
| divide by zero | integer `div`/`rem` with a zero divisor | `integer divide by zero` | 38 |
| overflow | `div_s` INT_MIN/-1; out-of-range `trunc` (including ±inf) | `integer overflow` | 41 |
| NaN conversion | `trunc` of NaN | `invalid conversion to integer` | 40 |
| memory bounds | load/store, `memory.fill`/`copy`/`init`, active data at instantiation | `out of bounds memory access` | 343 traps, 17 uninstantiable |
| table bounds | `table.get`/`set`/`fill`/`copy`/`init`, active elem at instantiation | `out of bounds table access` | 73 traps, 15 uninstantiable |
| bad index | `call_indirect` index >= table size | `undefined element` | 25 |
| null entry | `call_indirect` on a null entry | `uninitialized element` | 1764, plus 1 with the suffix " 2" |
| signature | `call_indirect` type check | `indirect call type mismatch` | 12 |
| exhaustion (not a trap) | call depth or stack size | `call stack exhausted` | 15 |
| link failure (not a trap) | import resolution or matching | `unknown import` / `incompatible import type` | 11 / 72 |

wast2json turns `(assert_trap (module ...) "msg")` into an `assert_uninstantiable` command.

### 4.7 Fuel (not in the spec)

Suggestions only; this is the architects' call:
- **Charge per instruction or per basic block,** and check at loop back-edges and at calls. Straight-line code is finite, so checking there bounds the work between checks.
- **Charge in proportion to the work done** for bulk memory and table operations (n) and for grows (delta, which covers zeroing). Host calls cost a fixed amount.
- **Running out of fuel is a distinct, non-spec trap kind.** Partial effects remain, as with any trap.

---

## 5. Instantiation

Sources: S2 `exec/modules.rst:591` "Instantiation", `:155-590` "Allocation", and `:757` "Invocation". [ref: I2 `exec/eval.ml`, `init`]

### 5.1 The steps (2.0)

1. **Validate the module.** Failure is an error.
2. **The import count must equal the number of provided external values.** Failure is an error.
3. **Each provided value must be valid, and its type must match the import's type** (section 5.2). A mismatch is an error, `incompatible import type`. Name resolution is the embedder's job; an unresolved name gives `unknown import`.
4. **Evaluate the global initializers.** This uses an auxiliary instance that holds only the imported globals and all functions, both imported and the module's own (pre-allocated). 2.0 constant expressions are:
   - `t.const`;
   - `ref.null`;
   - `ref.func x`;
   - `global.get` of an *imported* global. Validation puts globals, tables, memories, elems and datas under a context with only imported globals: S2 `valid/modules.rst:539` and `:663`.
5. **Evaluate the element segments' expressions** into reference vectors.
6. **Allocate the instance,** in this order: functions; tables (min entries, all null); memories (min pages, zeroed); globals; element instances; data instances; exports (S2 `exec/modules.rst:435-520`).
7. **Run each active element segment i, in index order:** its offset expression, then `i32.const 0`, `i32.const n`, `table.init t i`, `elem.drop i`.
8. **Run `elem.drop i` for each declarative segment.**
9. **Run each active data segment i, in index order:** offset, `0`, `n`, `memory.init i`, `data.drop i`.
10. **If there is a start function, `call` it.**

The formal rule (S2 `exec/modules.rst:700-735`) is `runelem_0 ... runelem_n-1`, then `rundata_0 ... rundata_m-1`, then `(call start)?`.

Partial effects:
- **Steps 1-3 change nothing.** "All failure conditions are checked before any observable mutation of the store takes place."
- **A trap in steps 7-10 leaves every earlier write in place, and every allocated instance stays in the store.** A function from a failed module can remain reachable through a shared table (section 5.3). Instances cannot be freed on failure if they escaped.

### 5.2 Import matching (2.0)

S2 `exec/modules.rst:12` "External Typing"; S2 `valid/types.rst:249` "Limits" (matching), `:287` "Functions" and `:305` "Tables". A provided external type matches an import's type when:

| Kind | Condition |
|---|---|
| func | identical function types |
| table | limits match, and identical reference type |
| memory | limits match |
| global | identical global type: both mutability and value type |

- **Limits match:** provided {n1, m1?} against import {n2, m2?} requires n1 >= n2, and either m2 is absent, or m1 is present with m1 <= m2.
- **The provided min is the *current* size,** after any growth.
- **3.0 delta:** matching becomes subtyping (section 7.8).

### 5.3 What the tests expect

**`linking.wast`** [test]
- 3-20: a re-exported imported function keeps its identity.
- 36-91: an imported global *is* the exporter's global, so a set through one module is visible through the other (79-83). Mutability must match in both directions (86-91).
- 134-227: tables shared across modules; `call_indirect` through imported tables.
- 243-250: an active elem out of bounds on an imported table makes the module uninstantiable.
- 252-262: a link error (`unknown import`) writes nothing.
- 264-276: **partial elem writes persist.** Segment 7 is written; the overflowing segment at 8 (5 entries into a 10-entry table) writes nothing. Entry 7 now holds a function of the failed module, and it is still callable.
- 278-288: an elem is written, then a data segment fails; the elem persists.
- 384-393: a link error writes no data.
- 395-407: **partial data writes persist.** "abc" at 0 survives; the failing segment at 327670 writes nothing.
- 409-418: data persists when a later elem segment fails.
- 420-450: if the start function traps, the store is still modified: memory[0] = 'h' and table[0] holds a function returning 0xdead.

Implementation consequences:
- **Globals, tables and memories are shared by reference.** Imported globals must be indirect, for example through a per-instance pointer table, unless they are known to be immutable.
- **The function instances of a failed instantiation must outlive it.**

**`imports.wast`**
- A "test" module exports functions, globals (`global-i32` = 55, `global-f32` = 44, `global-mut-i64` = 66, mutable), tables and a memory.
- Importing from spectest:
  - Table (10 20): an import with min 12 fails, and (10 15) fails.
  - Memory (1 2): imports declared (2) or (1 1) fail; (0 3) and (1 3) succeed.
- The last module imports `spectest.memory` as (0 3) and grows it to 2 pages. Its grow results are 1, 1, 2, -1, 2: the actual maximum, 2, applies.

**`exports.wast`**
- The same item may be exported under several names.
- Exports of imports keep identity.
- Duplicate names are validation errors.

**`start.wast`**
- The start function runs after data initialization. The memory starts with "A" (65) and the start function increments it three times, so `get` returns 68 (lines 20-45).
- An imported host function, `spectest.print`, can be the start function (80-95).
- A trapping start function makes the module uninstantiable with `unreachable` (97-100).

**`elem.wast`**
- An empty segment at offset = table size succeeds; one past it traps.
- Offsets may come from imported globals.
- Lines 238-337: twelve modules are uninstantiable with `out of bounds table access` (offsets of -1 and -10, and nonempty segments at the size, among others).
- Lines 340-360: active and declarative segments are dropped after instantiation.
- Several modules write the same imported table, including the shared spectest table (around 583-680).
- `externref` segments round-trip `ref.extern` values.

**`data.wast`**
- An empty segment at offset = length succeeds.
- Lines 183-297 are uninstantiable with `out of bounds memory access`:
  - (memory 0) with "a" at 0;
  - an empty segment at 1 on (memory 0);
  - an offset of `spectest.global_i32` (666) on memory 0;
  - offset 0x10000 into the 1-page spectest memory;
  - offsets of -1 and -100.
- **This file assumes spectest.memory is still 1 page,** so the harness needs a fresh spectest per `.wast` file (section 6).

### 5.4 Invocation from the host

S2 `exec/modules.rst:757-800`:
- **The wrong argument count or argument types is a failure, not a trap.** If the embedder API type-checks, no failure other than a trap can occur.
- **A dummy frame is pushed,** then the call proceeds.
- **3.0 delta:** an invocation can also end with an uncaught exception (section 7.6).

### 5.5 Harness notes

- **Commands produced by wast2json:**
  - `module`, `register`, `action`;
  - `assert_return` (with `invoke` or `get`);
  - `assert_trap`, `assert_exhaustion`, `assert_uninstantiable`, `assert_unlinkable`;
  - `assert_invalid`, `assert_malformed`;
  - 3.0 adds `assert_exception`.
- **`register "name" $M`** makes M's exports importable under "name".
- **Never register a module that failed to instantiate.** But note that its side effects on shared objects remain.
- **Use one spectest instance per `.wast` file,** shared by every module in that file.
- **Compare messages by prefix.**

---

## 6. The spectest host module

Sources: I2 `host/spectest.ml` (2.0) and I3 `host/spectest.ml` (3.0). [ref] Usage counts are for T2.

| Name | Kind and type | Value or behavior | T2 uses |
|---|---|---|---|
| `print` | func [] -> [] | prints its arguments | 3 |
| `print_i32` | func [i32] -> [] | prints | 23 |
| `print_i64` | func [i64] -> [] | prints | 2 |
| `print_f32` | func [f32] -> [] | prints | 1 |
| `print_f64` | func [f64] -> [] | prints | 2 |
| `print_i32_f32` | func [i32 f32] -> [] | prints | 1 |
| `print_f64_f64` | func [f64 f64] -> [] | prints | 1 |
| `global_i32` | global, immutable i32 | 666 | 23 |
| `global_i64` | global, immutable i64 | 666 | 2 |
| `global_f32` | global, immutable f32 | 666.6, bits `0x4426a666` | 1 |
| `global_f64` | global, immutable f64 | 666.6, bits `0x4084d4cccccccccd` | 1 |
| `table` | table, funcref, min 10, max 20 | all null | 32 |
| `memory` | memory, min 1, max 2 | zeroed | 33 |
| `table64` (**3.0 delta**) | table, i64 addresses, 10..20, funcref | all null | (T3 only) |

- **Every lookup creates a fresh function or global,** but `table` and `memory` are process-wide singletons. The reference interpreter runs one `.wast` file per process, so in effect they are per file.
- **Tests depend on spectest state persisting within a file:**
  - `imports.wast` grows the memory;
  - `elem.wast` writes the table;
  - `data.wast` needs exactly one page.
- **Any other name gives `unknown import`** (4 uses in T2).
- **Each export has a fixed type,** so importing it at another type gives `incompatible import type`.
- I verified the bit patterns with `struct.pack`. [probe]

---

## 7. 3.0 deltas

### 7.1 Tail calls

Instructions: `return_call x`, `return_call_indirect x y`, and `return_call_ref y` (from typed references).
- **Checks and traps are the same as for the non-tail call.**
- **Then the current frame is removed, along with all its labels and exception handlers,** before the callee runs. The callee's results go to the current function's caller.
- **Sources:**
  - ST3 `4.3-execution.instructions.spectec`: `return_call_ref` pops the label and handler contexts, then replaces the frame; `return_call_indirect` is `table.get`, `ref.cast`, `return_call_ref`.
  - I3 `exec/eval.ml` `ReturningInvoke`.
- **Tests:**
  - T3 `return_call.wast:121-133`: count, even and odd to 1,000,000.
  - `return_call_ref.wast:195-207`: 1,000,000.
  - `return_call_indirect.wast:286`: 100,000.
  - All three require constant stack space.
  - T3 `exceptions/try_table.wast:236-251` and `:310-311`: a `return_call` inside a `try_table` is not covered by that handler, so the callee's exception escapes and `assert_exception` passes.
- **Implementation:** move the arguments to the current frame's base, reset sp, and jump to the callee. A host callee is called, then the current function returns its results.

### 7.2 Multi-memory

- **Every memory instruction takes a memory index,** and data segments name their memory.
- **`memory.copy x y`** copies from memory y to memory x. It traps if d + n > len(x) or s + n > len(y).
- **`memory.init x y`** names memory x and data segment y.
- **Tests:** T3 `multi-memory/*.wast` (37 files).
- **Implementation:** keep a cached base and length per memory, with a fast path for memory 0.

### 7.3 64-bit address space (memory64, table64)

- **Each memory and table has an address type, i32 or i64.** It sets the operand and result types of:
  - loads and stores;
  - `memory.size`, `grow` and `fill`;
  - every table instruction;
  - the `call_indirect` index;
  - data and elem segment offsets.
- **`memarg.offset` is u64.** I3 `valid/valid.ml` (`check_memop`) requires offset < 2^32 for i32 memories.
- **Bounds:** ea = i + offset can exceed 2^64. Use `__builtin_add_overflow(i, offset, &ea) || ea > len || size > len - ea`. For bulk operations, I3 `exec/eval.ml` uses `oob i n j = i+n < i || i+n > j`, unsigned 64-bit.
- **Mixed address types** (ST3 `2.3-validation.instructions.spectec:389-428`):
  - `memory.copy`/`table.copy`: d has the destination's type, s the source's, and n has `$minat` (i32 if either side is i32).
  - `memory.init`/`table.init`: d has the target's type; s and n are i32.
  - Test: T3 `memory64/table_copy_mixed.wast`.
- **A failed `memory.grow`/`table.grow` returns -1 at the address width:** all ones for i64.
- **Limits:**

  | Source | Memory (i32 / i64) | Table (i32 / i64) |
  |---|---|---|
  | I3 `valid/valid.ml:198-215` | 2^16 / 2^48 pages | 2^32-1 / 2^64-1 entries |
  | ST3 `2.1-validation.types.spectec:223-229` | 2^16 pages for both | 2^32-1 for both |

  These disagree (section 8). The tests side with I3:
  - T3 `memory64/memory64.wast:8-9`: 2^48 pages is valid as a `(module definition ...)`, which is validated but not instantiated.
  - `memory64.wast:54-67`: 2^48+1 pages is invalid.
  - `table64.wast:9-10`.
- **At the 2^48-page maximum the byte length is 2^64, which does not fit in a u64.** The implementation's own limit must be lower.
- **Tests:** T3 `memory64/*.wast` (25 files).

### 7.4 Extended constant expressions; global order

- **`i32` and `i64` `add`, `sub` and `mul` become constant instructions,** with wrapping arithmetic and no traps (S3 `appendix/changes.rst` "Extended Constant Expressions"; ST3 `2.3-validation.instructions.spectec:641-685`).
- **`global.get` in a constant expression may name any immutable global defined earlier,** not only imports.
  - A global's initializer sees the imported globals and the module globals before it (ST3 `2.4-validation.modules.spectec:180-186`).
  - Data and elem offsets see every global.
  - Table initializers see only imported globals: ST3 `Module_ok` validates tables under C′, and I3 `valid/valid.ml` (`check_module`) validates tables before globals.
- **Instantiation evaluates globals in order,** each seeing the ones before it (ST3 `4.4-execution.modules.spectec:160-188`, `$evalglobals`).
- **Tests:** T3 `global.wast:17-22`, `data.wast:180-201`, `elem.wast:1062-1103`.

### 7.5 Typed function references

- **Reference types become `(ref null? ht)`,** where ht is `func`, `extern`, or a type index (plus the GC heap types), with subtyping.
- **New instructions:**

  | Instruction | Behavior | Trap |
  |---|---|---|
  | `call_ref y` | call through a typed reference | null: `null function reference` |
  | `return_call_ref y` | tail-call through a typed reference | null: `null function reference` |
  | `ref.as_non_null` | pass a non-null reference through | null: `null reference` |
  | `br_on_null l` | null: drop it and branch; otherwise keep the reference and continue | none |
  | `br_on_non_null l` | null: drop it and continue; otherwise branch with the reference | none |

- **Locals of non-defaultable (non-null) types must be set before use.** Validation tracks this, so execution needs no check (T3 `local_init.wast`).
- **Tables may have an initializer expression,** which is required for non-nullable element types.
- **`call_indirect` checks the type with subtyping, not equality.**
  - I3 `exec/eval.ml` uses `Match.match_deftype`, with the message "indirect call type mismatch, expected ... but got ...".
  - ST3 defines `call_indirect x y` as `table.get x; ref.cast (ref null y); call_ref y`.
  - Without GC `sub` declarations, every type is final, so the check reduces to equality of *canonical* types: the same position in structurally identical recursion groups. A 2.0-style module, with no `rec` groups, gets exactly 2.0's structural equality.
  - If swashm accepts 3.0 type sections, store-wide interning must canonicalize whole `rec` groups.
- **Tests:**
  - T3 `call_ref.wast`, `return_call_ref.wast`, `ref_as_non_null.wast`, `br_on_null.wast`, `br_on_non_null.wast`, `ref.wast`, `local_init.wast`.
  - T3 `type-equivalence.wast`, `type-rec.wast` and `type-canon.wast`. These three failed wast2json conversion.

### 7.6 Exception handling

Additions:
- tags (defined, imported, exported), whose type is a function type with no results;
- `exnref`;
- `throw x`, `throw_ref`;
- `try_table bt catch* instr* end`, with the catch clauses `catch x l`, `catch_ref x l`, `catch_all l` and `catch_all_ref l`.

Semantics (ST3 `4.3-execution.instructions.spectec`; I3 `exec/eval.ml`):
- **`throw x`** pops the tag's parameters, allocates an exception instance {tag address, fields} in the store, and throws it. That is the same as `throw_ref` on the new reference.
- **`throw_ref` on null traps** `null exception reference`.
- **Unwinding** discards operands, labels and frames until it reaches a `try_table` handler.
- **Catch clauses are tried in order:**

  | Clause | Matches | On a match |
  |---|---|---|
  | `catch x l` | the exception's tag address *is* tag x (identity, not type equality; I3 uses `a == tag inst x1`) | push the fields, branch to l |
  | `catch_ref x l` | as `catch` | push the fields and the `exnref`, branch to l |
  | `catch_all l` | anything | branch to l |
  | `catch_all_ref l` | anything | push the `exnref`, branch to l |

- **If no clause matches, unwinding continues.**
- **A `br` or `return` out of a `try_table` simply removes its handler.**
- **Traps are never caught,** not even by `catch_all`.

Tag identity tests (T3 `exceptions/try_table.wast`):
- 3-16 and 205-218, with 304-305: one tag imported under two names is the same tag, so `catch` matches.
- 315-337: a module's own tag of the same type does *not* catch an exception thrown with an imported tag; `catch_all` does, so the result is 3.

Host boundary (S3 `appendix/embedding.rst:42-52`, `:167`, `:328-345`, `:615-667`; S3 `exec/instructions.rst:388-398`):
- **`func_invoke` returns values, `EXCEPTION exnaddr`, or `ERROR`** (a trap).
- **`module_instantiate` can also return `EXCEPTION`,** from the start function.
- **Host functions may trap, throw, or return.**
- **`exn_alloc(tag, vals)`, `exn_tag(exn)` and `exn_read(exn)`** let the host create and inspect exceptions.
- **When an exception escapes Wasm that a host function called,** it reaches that host function as `EXCEPTION`. The host decides whether to throw it on into its own Wasm caller.
- **The C API needs** an exception result code, an `exnref` handle, and a way for host functions to throw.

Arena hazard:
- **Exception instances live in the store, and an `exnref` can be stored in a global or a table,** so their lifetimes are not lexical.
- **Under arena-only allocation, a module that throws in a loop allocates without bound,** which gives adversarial code a way to exhaust resources.
- **Options:**
  - Keep the payload on the Wasm stack while unwinding, and box it only when an `exnref` escapes (`catch_ref`, `catch_all_ref`).
  - Recycle exception objects.
  - Charge fuel or cap the count per throw.

Tests:
- **Converted:** T3 `exceptions/throw.wast` and `throw_ref.wast`, with 14 `assert_exception` commands among the converted files.
- **Failed wast2json conversion:** `tag.wast` and `try_table.wast`.
- **Not part of 3.0:** legacy exception handling (`try`, `catch`, `delegate`, `rethrow`). Its tests are in `ref/spec-3.0/test/legacy/exceptions/core/`.

### 7.7 Relaxed SIMD and the deterministic profile

- **Relaxed SIMD:** see the SIMD digest in `doc/research/`.
- **The deterministic profile** is defined in S3 `appendix/profiles.rst:118-131`:
  - every NaN that floating-point instructions *generate* is positive and canonical;
  - relaxed instructions have a fixed behavior;
  - `memory.grow` and `table.grow` may still fail.

  ST3 models the relaxed choices with `$ND` (`3.0-numerics.relaxed.spectec`).
- **To implement it for scalars,** canonicalize after every operation that can produce a NaN: `add`, `sub`, `mul`, `div`, `sqrt`, `min`, `max`, `ceil`, `floor`, `trunc`, `nearest`, `promote`, `demote`. Write `if (r != r) r = 0x7fc00000`. x86's default NaN is negative, so canonicalization is needed even when every input is canonical.
- **Otherwise the 3.0 scalar numerics are the same as 2.0** (ST3 `3.1-numerics.scalar.spectec`).

### 7.8 Other execution-relevant 3.0 changes

**Instantiation order** (ST3 `4.4-execution.modules.spectec:169-194`):
- Globals are evaluated one at a time, each seeing the earlier ones; then table initializers; then element expressions.
- Allocation order: tags, globals, memories, tables, datas, elems, functions.
- The run order is unchanged: active elems, then active datas, then start. `memory.init y x` now names the memory, and the offset has the memory's address type.
- I3 `exec/eval.ml` (`init`) uses: types, imports (by subtyping), tags, functions, globals, tables, memories, datas, elems, exports.

**Import matching becomes subtyping** (ST3 `2.2-validation.subtyping.spectec:199-247`):

| Kind | Condition |
|---|---|
| func | the provided type is a subtype (deftype subtyping) |
| global, immutable | covariant |
| global, mutable | invariant |
| table | limits match, and the reference types are equivalent (subtypes both ways) |
| memory | limits match, under the same address type |
| tag | equivalent types |

**New trap texts in T3** (I3 `exec/eval.ml`):
- `null function reference` (`call_ref`, `return_call_ref`);
- `null reference` (`ref.as_non_null`);
- `null exception reference` (`throw_ref`);
- `out of bounds`: a shortened prefix used by `memory64/bulk64.wast`;
- GC only: `null structure reference`, `null array reference`, `out of bounds array access`, `cast failure`, `null i31 reference`.

An uncaught exception gives "uncaught exception with args (...)", which the tests check with `assert_exception`.

**GC** (struct, array, i31, casts, `any`/`extern` conversion) is out of scope. Note that GC objects would not fit an arena-only store without a collector.

---

## 8. Discrepancies and open questions

1. **Memory limits for i64.** ST3 `2.1-validation.types.spectec:223-229` uses 2^16 pages and 2^32-1 entries for every address type. I3 `valid/valid.ml:198-215` and T3 `memory64/memory64.wast:8-9` and `:54-67` use 2^48 pages and 2^64-1 entries for i64. Follow I3 and the tests.
2. **`store_lane` bounds.** In S2 `exec/instructions.rst` (`v128.storeN_lane`, from line 2113), the prose (step 11, line 2136) checks `ea + N/8 > len`, which counts bytes. The formal rule (line 2157) requires `ea + N <= len`, which counts bits. I2 uses N/8. ST3's `vstore_lane` rule repeats the `+ N`. No 2.0 test covers the boundary (T2 `simd/simd_store*_lane.wast` has no trap cases). Use N/8.
3. **Table initializers see only imported globals in 3.0,** while global initializers see earlier module globals (section 7.4). It looks deliberate in both ST3 and I3, but it is odd.
4. **I3 `check_memop` looks up memory 0** when checking the offset limit, which may be wrong for multi-memory modules with mixed address types. [unsure]
5. **i686 hazards:**
   - GCC converts u64 to f32 through x87 and rounds twice under 53-bit precision control.
   - `float`/`double` returns go through x87 and quiet sNaNs.
   - Baseline x86-64 rounding builtins call libm (Clang) or skip NaN quieting (GCC inline).

   All are avoided by the recipes in section 1.
6. **The spectest table and memory are shared singletons** that the tests mutate. The harness must create one spectest per `.wast` file.
7. **The exhaustion limit is implementation-defined.** The 2.0 tests need about 201 frames, and the reference uses 256. Choose a byte budget for the value stack, a frame cap, and a host re-entrancy cap.
8. **Under arena-only allocation, three things can grow without bound:** exception instances (section 7.6), copy-on-grow memories and tables (section 2.4), and the function instances of a failed instantiation that escaped into shared tables (section 5.3). The architects need a story for each.
9. **23 T3 files failed wast2json conversion,** among them `data`, `elem`, `global`, `ref_null`, `exceptions/try_table`, `exceptions/tag`, all of `gc/*`, `type-*` and `annotations`. They need another converter, or direct `.wast` handling, including `(module definition ...)`.
