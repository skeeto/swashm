# Wasm SIMD: 128-bit vectors (2.0) and relaxed SIMD (3.0)

This note is for implementing the `v128` type and its 0xFD instructions in
swashm's interpreter, in portable GCC/Clang C++ with no libc. It covers:

1. the `v128` type, its encoding and its validation;
2. exact semantics and edge cases, by category;
3. relaxed SIMD (3.0): permitted results, choices, and what the tests accept;
4. writing it with GCC/Clang vector extensions and no libc;
5. the SIMD tests and how they check results.

Open questions are collected in §6.

The companion file `simd-ops.tsv` has one row per instruction: 236 for 2.0
and 20 relaxed, 256 in all. Its columns and notation are in §0.2–0.3.
Notes that apply only to 3.0 are marked **3.0 delta**.

## 0. Sources, method, notation

All spec paths are relative to `ref/`.

| What | Where |
|---|---|
| 2.0 syntax | `spec-2.0/document/core/syntax/instructions.rst` 175–415 |
| 2.0 binary | `spec-2.0/document/core/binary/instructions.rst` 466–840 |
| 2.0 validation | `spec-2.0/document/core/valid/instructions.rst` 255–586 (vector), 1019–1128 (vector memory) |
| 2.0 execution | `spec-2.0/document/core/exec/instructions.rst` 253–1000 (vector), 1721–2167 (memory) |
| 2.0 numerics | `spec-2.0/document/core/exec/numerics.rst` (lanes 166, NaN propagation 1035, the rest per op below) |
| 3.0 numerics | `spec-3.0/document/core/exec/numerics.rst` (NaN rule 1043, dot/extend 2130–2304, relaxed 2306–2575) |
| 3.0 SpecTec | `spec-3.0/specification/wasm-3.0/`: `3.0-numerics.relaxed.spectec`, `3.2-numerics.vector.spectec` 250–420, `5.3-binary.instructions.spectec` 393–808 |
| 3.0 profiles | `spec-3.0/document/core/appendix/profiles.rst` 114–131 |
| Relaxed proposal | `spec-3.0/proposals/relaxed-simd/Overview.md` |
| Reference interpreter | `spec-{2.0,3.0}/interpreter/exec/{v128,eval_vec,ixx,fxx}.ml`, `binary/decode.ml` |
| Tests | `spec-2.0/test/core/simd/` (58 files), `spec-3.0/test/core/{simd,relaxed-simd}/`, `testsuite/` (snapshot of 2026-12-03) |

The spec-3.0 snapshot dates from 2025-09-26. The testsuite snapshot is newer,
and in a few relaxed-SIMD cases the two disagree (§3).

### 0.1 What was verified, and how

- **Opcodes and names.** Five independent sources give the same map:
  - the 2.0 rst binary grammar joined with the 2.0 rst text grammar;
  - the 3.0 SpecTec binary grammar joined with the SpecTec text grammar;
  - the 2.0 and 3.0 interpreter decoders;
  - wabt 1.0.42, which assembled all 256 instructions; I disassembled the
    result and decoded the LEBs.

  The result is 236 instructions in 2.0 and 256 in 3.0, with no
  disagreement. The SpecTec text grammar has no entries for 274/275 (§5.4).
- **Columns 3–5 of the TSV** (immediates, pops, pushes). Every row was
  assembled with wabt using exactly those parameter and result types. Each
  had to validate with the largest legal lane index and alignment. Each had to
  fail with lane = bound, alignment doubled, shuffle index 32, or one operand
  missing. That is 556 assemblies with 0 problems. A deliberately corrupted
  copy of the TSV was caught.
- **The semantics column** is written from the numerics definitions cited
  below and checked by hand. It has not been executed, because there is no
  implementation yet.
- **Compiler claims** in §4 come from small programs compiled with
  `-std=c++20 -O2`:
  - on this Mac (arm64): Homebrew clang 23.1.6, GCC 16.2.0, Apple clang 21;
  - on the ubuntu VM: GCC 11.5, 12.5, 13 and 15, and clang 17, 18, 21, 22;
  - on rat.local: clang 19, GCC 15 for x86-64, and big-endian ppc32 under
    QEMU;
  - x86-64 binaries were run under Rosetta 2.

  "Verified" in §4 means compiled, and where it says so, run.

### 0.2 `simd-ops.tsv` columns

One header line, then one row per instruction, sorted by opcode. Fields are
tab-separated, and `-` means none.

| Column | Content |
|---|---|
| `opcode` | Decimal u32 subopcode after the 0xFD prefix (§1.3) |
| `name` | Text-format name |
| `immediates` | One of the forms below |
| `pops` | Operand types, bottom of stack first |
| `pushes` | Result type, or `-` |
| `shape` | Lane shape operated on, or `dst<-src` for conversions |
| `category` | load, store, const, shuffle, lane, splat, compare, bitwise, test, shift, arith, minmax, convert, narrow, extend, extmul, dot, misc, relaxed |
| `semantics` | Exact, terse rule (notation in §0.3) |
| `feature` | `2.0` or `3.0-relaxed` |

Immediate forms:
- `memarg(a<=k)`: a memarg whose alignment exponent must be ≤ k;
- `memarg(a<=k) lane<L`: a memarg followed by a lane byte < L;
- `lane<L`: one lane byte < L;
- `16 x lane<32`: the 16 shuffle lane bytes;
- `16 bytes (i128 LE)`: the v128.const bytes.

Category choices that were judgment calls:
- `extadd_pairwise` is in `dot`, since it is a pairwise sum;
- `bitmask` is in `misc`;
- `any_true` and `all_true` are in `test`;
- `popcnt`, `abs`, `neg`, rounding and `sqrt` are in `arith`;
- `swizzle` is in `shuffle`.

The address operand is listed as `i32`. **3.0 delta**: it is `i64` for a
64-bit memory (memory64).

### 0.3 Notation (TSV and this note)

- `a`, `b`, `c`: v128 operands in push order, so `a` is deepest.
- `x`: the scalar operand.
- `v`: the v128 operand of a lane load/store or a store.
- `l`: the lane immediate. `r`: the result.
- `a[i]`: lane `i`. Lane 0 is the lowest-addressed bytes (§1.1).
- `ea` = addr + offset, as unsigned integers with no wraparound (33 bits in
  2.0). `len` is the memory size in bytes.
- `sextN`/`zextN`: sign or zero extension to N bits.
- `clamp(x, lo, hi)`: saturation.
- `i16x8<-8x8`: eight 8-bit lanes read from memory and widened to i16x8.
- "NaN rule": §2.1.
- "Det:" (relaxed rows): the deterministic-profile result, R = 0. It is also
  the recommendation, except for 274/275 (§3.5).
- `NaN(a)`: a NaN with `a`'s payload (§3.2).

## 1. The v128 type

### 1.1 Shapes, lanes, reinterpretation

| Shape | Lanes | Lane bits | Scalar for splat/extract/replace | Bytes of lane i |
|---|---|---|---|---|
| i8x16 | 16 | 8 | i32 | i |
| i16x8 | 8 | 16 | i32 | 2i, 2i+1 |
| i32x4 | 4 | 32 | i32 | 4i .. 4i+3 |
| i64x2 | 2 | 64 | i64 | 8i .. 8i+7 |
| f32x4 | 4 | 32 | f32 | 4i .. 4i+3 |
| f64x2 | 2 | 64 | f64 | 8i .. 8i+7 |

- A v128 is a 128-bit value. Its bytes are its little-endian encoding.
  `lanes` (2.0 numerics.rst:166) splits those bytes into consecutive lanes,
  lane 0 first, and each lane is little-endian.
  - So lane i is also bits [i·w, (i+1)·w) of the value read as an unsigned
    128-bit integer.
  - Memory byte `ea+k` of a `v128.load` becomes value byte k.
  - Byte k of the `v128.const` immediate is value byte k.
  - Example: `v128.const i32x4 0x03020100 ...` encodes as `00 01 02 03 ...`.
    As i8x16 its lane 1 is 0x01; as i16x8 its lane 0 is 0x0100.
- **Reinterpretation is free.** The shapes are views of the same 128 bits,
  and no instruction converts between them. An `i32x4.add` result can feed an
  `i8x16.add` directly. The representation must make this a no-op: keep the
  16 bytes in Wasm order (§4.9 covers big-endian hosts).
- Where v128 appears in 2.0:
  - the value stack, locals (default value 0), parameters, results and block
    types;
  - globals, including imported and exported ones (`simd_linking.wast`
    imports a mutable v128 global);
  - untyped `select` (valid/instructions.rst:614–627: "number type or vector
    type"; `simd_select.wast`).
  - Not in tables.
  - The C API needs a 16-byte value kind for imports and exports.

### 1.2 Operand order, and which shapes have which ops

Binary ops pop `b`, then `a`. Shifts and replace_lane have the scalar on top.
Lane loads and stores have the address deeper, then the v128 operand on top.

| Operation | i8x16 | i16x8 | i32x4 | i64x2 |
|---|---|---|---|---|
| add, sub, neg, abs, shl, shr_s, shr_u, eq, ne, all_true, bitmask | ✓ | ✓ | ✓ | ✓ |
| mul | – | ✓ | ✓ | ✓ |
| lt/gt/le/ge `_s` | ✓ | ✓ | ✓ | ✓ |
| lt/gt/le/ge `_u` | ✓ | ✓ | ✓ | – |
| min/max `_s`/`_u` | ✓ | ✓ | ✓ | – |
| add_sat/sub_sat `_s`/`_u`, avgr_u | ✓ | ✓ | – | – |
| popcnt | ✓ | – | – | – |
| q15mulr_sat_s | – | ✓ | – | – |
| extend low/high, extmul low/high (into this shape) | – | from i8x16 | from i16x8 | from i32x4 |
| extadd_pairwise (into this shape) | – | from i8x16 | from i16x8 | – |
| narrow (into this shape) | from i16x8 | from i32x4 | – | – |
| dot (into this shape) | – | – | from i16x8 | – |

Float shapes (f32x4, f64x2) both have: abs, neg, sqrt, add, sub, mul, div,
min, max, pmin, pmax, ceil, floor, trunc, nearest, eq, ne, lt, gt, le, ge.

Conversions:
- `i32x4.trunc_sat_f32x4_{s,u}`, `i32x4.trunc_sat_f64x2_{s,u}_zero`;
- `f32x4.convert_i32x4_{s,u}`, `f64x2.convert_low_i32x4_{s,u}`;
- `f32x4.demote_f64x2_zero`, `f64x2.promote_low_f32x4`.

### 1.3 Binary encoding and validation (2.0)

| Element | Encoding | Validation (2.0 interpreter message) |
|---|---|---|
| Opcode | `FD`, then a u32 LEB subopcode | Unknown subopcode: malformed ("illegal opcode ...") |
| memarg | `align:u32 offset:u32` | 2^align ≤ access bytes ("alignment must not be larger than natural"); memory 0 must exist ("unknown memory 0") |
| Lane immediate | one raw **byte**, not a LEB (binary/instructions.rst:478) | < lane count; shuffle bytes < 32 ("invalid lane index") |
| `v128.const` | 16 raw bytes | – |

About the opcode LEB:
- Subopcodes ≥ 128 take at least 2 bytes. Any u32 LEB encoding is valid,
  including padded ones up to 5 bytes.
- 0–255 holds the 236 2.0 instructions. These 20 values are unused: 154, 162,
  165, 166, 175, 176, 178, 179, 180, 187, 194, 197, 198, 207, 208, 210, 211,
  212, 226, 238.

Access widths that bound the alignment:

| Instructions | Max align |
|---|---|
| `v128.load`, `v128.store` | 16 bytes (a ≤ 4) |
| `load8x8`, `load16x4`, `load32x2` (`_s`, `_u`) | 8 bytes (a ≤ 3) |
| `loadN_splat`, `loadN_zero`, `loadN_lane`, `storeN_lane` | N/8 bytes (a ≤ 0, 1, 2, 3 for N = 8, 16, 32, 64) |

The 2.0 interpreter also rejects align ≥ 32 at decode time, as "malformed
memop flags" (`spec-2.0/interpreter/binary/decode.ml:221`).

### 1.4 3.0 deltas for decoding and validation

- **3.0 delta, memarg flags** (`spec-3.0/interpreter/binary/decode.ml:324`).
  - flags < 64: memory 0;
  - 64 ≤ flags < 128: a memory index follows (multi-memory);
  - flags ≥ 128: malformed ("malformed memop flags");
  - align = flags & 63.

  The text form `v128.load8_lane $m 1 ...` puts the memory index before the
  memarg and the lane (`simd_memory-multi.wast`).
- **3.0 delta, memarg offset**:
  - The interpreter and the memory64 Overview read the offset as a **u64**.
    An offset ≥ 2^32 on a 32-bit memory is invalid, "offset out of range"
    (`spec-3.0/test/core/simd/simd_address.wast:144–157`).
  - The 2.0 test checks the text form instead, as malformed "i32 constant".
  - The SpecTec snapshot writes `m:Bu32` for the offset
    (`5.3-binary.instructions.spectec:85`), which contradicts memory64. I take
    it to be a snapshot error, but I am not certain.
- **3.0 delta, address type**: on an i64 memory the address operand is `i64`,
  and ea needs 65 bits.
- **3.0 delta, relaxed opcodes**: 256–275 are `FD 80 02` … `FD 93 02`. The
  proposal reserves up to 0x12F.
- **3.0 delta, interpreter quirk**: the 3.0 interpreter decodes the lane
  immediate as a u8 *LEB* (`decode.ml:152`). The spec says a raw byte
  (`5.3-binary.instructions.spectec:393`), as does the 2.0 interpreter. Follow
  the spec.

## 2. Semantics by category

The TSV's `semantics` column gives each rule in one line. This section adds
the edge cases and the reasons behind them.

### 2.1 The NaN rule (floating point)

Source: 2.0 numerics.rst:1035; 3.0 numerics.rst:1043–1061.

- **When the result of a float operator is NaN**:
  - its sign is nondeterministic;
  - its payload is canonical if every NaN input is canonical, which includes
    the case of no NaN inputs (so `inf-inf`, `0*inf` and `sqrt(-1)` give a
    canonical NaN);
  - otherwise the payload is any *arithmetic* NaN (quiet bit set, other
    payload bits arbitrary).
- **Applies to**:
  - add, sub, mul, div, sqrt, min, max, ceil, floor, trunc, nearest, demote,
    promote;
  - relaxed_madd/nmadd;
  - relaxed_min/max wherever they return fmin/fmax or "NaN".
- **Does not apply** (bits are copied exactly):
  - abs and neg, which are sign-bit operations even on NaN;
  - pmin and pmax, which return one operand;
  - compares, which produce integers;
  - splat, extract/replace_lane, loads, stores, shuffles and bitwise ops.
- **3.0 delta, deterministic profile**: every NaN produced by an operator
  above is **positive canonical** (`0x7fc00000`, `0x7ff8000000000000`).
- **Host behaviour, verified**:
  - ARM64 produces `0x7fc00000` for invalid operations; x86 SSE produces
    `0xffc00000`.
  - For NaN operands both return a quieted input NaN. *Which* input depends on
    the operand order the compiler emits: on x86 a commuted `mulps` returned
    the second operand's NaN.
  - All of this satisfies 2.0.
- **Host-independent results** (e.g. differential fuzzing, or the 3.0
  deterministic profile) need a per-lane fix-up after these ops:
  `m = r != r; r = m ? canon : r`.

### 2.2 Memory instructions

Sources: 2.0 exec/instructions.rst:1721–2167; numerics `bytes` 195.

- The address operand is read unsigned. `ea = addr + offset` with no
  wraparound. Trap "out of bounds memory access" if `ea + width > len`.
  - A store that traps writes nothing.
  - Alignment never changes behaviour.
  - `simd_address.wast` uses addresses up to −1 (that is, 0xffffffff) and
    offsets up to 65521, on a one-page memory.

| Instruction | Reads/writes | Result |
|---|---|---|
| `v128.load` / `v128.store` | 16 bytes | the bytes, in order |
| `load8x8_s/u` | 8 bytes | 8 × i8 → i16x8, sign- or zero-extended |
| `load16x4_s/u` | 8 bytes | 4 × LE i16 → i32x4 |
| `load32x2_s/u` | 8 bytes | 2 × LE i32 → i64x2 |
| `loadN_splat` | N/8 bytes | the LE value repeated into all 128/N lanes |
| `load32_zero`, `load64_zero` | 4 / 8 bytes | lane 0 = value; all other bits 0 |
| `loadN_lane l` | N/8 bytes | `v` with lane l replaced |
| `storeN_lane l` | N/8 bytes | writes lane l of `v`; nothing pushed |

The 2.0 formal rule for store_lane checks `ea + N ≤ len` where it should be
N/8 (exec/instructions.rst:2157). The prose (step 11) and the interpreter use
N/8.

### 2.3 Constants, splat, lane access

| Instruction | Rule |
|---|---|
| `i8x16.splat`, `i16x8.splat` | the i32 operand, wrapped to 8 or 16 bits |
| `i8x16/i16x8.extract_lane_s/_u` | lane sign- or zero-extended to i32 |
| `i8x16/i16x8.replace_lane` | low 8 or 16 bits of the i32 |
| `i32x4/i64x2` splat, extract, replace | exact |
| `f32x4/f64x2` splat, extract, replace | **bit-exact**, NaN payloads included, signaling NaNs too |

x87 code (i686 without SSE) quiets signaling NaNs on load, which breaks the
bit-exact rows (§4.5).

### 2.4 Shuffle and swizzle

Sources: exec/instructions.rst:380 (swizzle), 415 (shuffle).

- `i8x16.shuffle l0..l15`: `r[i] = (a ‖ b)[l_i]`.
  - Bytes 0–15 are `a` and bytes 16–31 are `b`.
  - Validation guarantees every `l_i < 32`.
  - Since the immediates are constant, an interpreter can classify or
    precompile them at load time.
- `i8x16.swizzle`: `r[i] = b[i] < 16 ? a[b[i]] : 0`.
  - The index is an unsigned byte, so 16–255 all give 0.
  - This is not x86 `pshufb`, which looks only at bit 7 and the low 4 bits.
  - It is exactly NEON `tbl` (§4.8).

### 2.5 Bitwise, tests, bitmask

- `v128.andnot` is `a & ~b`. Watch out: x86 `pandn` computes `~first & second`.
- `v128.bitselect` is `(a & c) | (b & ~c)`. The mask `c` is on top of the
  stack, and set bits take `a`.
- `v128.any_true`: 1 if any of the 128 bits is set.
- `all_true` depends on the shape: 1 if every lane is nonzero. For the same
  bits, `i8x16.all_true` and `i64x2.all_true` can differ.
- `bitmask`: bit i of the i32 is the top bit of lane i; the high bits are 0.
  Results are 16, 8, 4 or 2 bits wide.

### 2.6 Integer arithmetic

Sources: 2.0 numerics.rst: iabs 748, ineg 766, imin/imax 779–833, sat
835–900, iavgr_u 903, iq15mulrsat_s 918, ipopcnt 542.

| Op | Rule | Edge case |
|---|---|---|
| add, sub, mul | mod 2^w; mul keeps the low half | no `i8x16.mul`; `i64x2.mul` exists |
| neg, abs | mod 2^w | `abs(INT_MIN) = neg(INT_MIN) = INT_MIN` |
| add_sat_s, sub_sat_s | exact result, then clamp to the signed range | i8x16, i16x8 only |
| add_sat_u, sub_sat_u | clamp to [0, 2^w−1] (sub: `max(a−b, 0)`) | |
| min/max `_s`/`_u` | signed or unsigned | no i64x2 in 2.0 |
| avgr_u | `(a+b+1) >> 1`, unsigned, in w+1 bits | `avgr_u(255, 255) = 255`; `avgr_u(0, 1) = 1` |
| q15mulr_sat_s | `clamp((a*b + 0x4000) >> 15)`, signed, arithmetic shift | only `−32768 * −32768` saturates, to 32767 |
| popcnt | bits set per byte | i8x16 only |

### 2.7 Shifts

Source: 2.0 numerics.rst: ishl 440, ishr_s 470.

- The count is the i32 operand, unsigned, mod w: `k = x & (w−1)`. So
  `shl(v, −1)` shifts i8 lanes by 7 and i64 lanes by 63.
- i64x2 shifts take an **i32** count.
- shr_s is arithmetic and shr_u is logical.
- In C, a vector shift by ≥ w is target-dependent: on ARM64 a vector shift by
  33 gave 0, while a scalar shift gave `x << 1`. Always mask (§4.6).

### 2.8 Comparisons

Source: 2.0 numerics.rst 1492–1681 for floats.

- Each result lane is all ones (−1) or 0.
- i64x2 has only `eq`, `ne`, and signed `lt/gt/le/ge`.
- Float compares are IEEE: `eq/lt/gt/le/ge` are false if either operand is
  NaN, `ne` is true, and `−0 == +0`.
- GCC/Clang vector comparisons have exactly these rules and produce −1/0 lanes
  (verified at runtime), so they map directly.

### 2.9 Widening, narrowing, dot

Sources: exec/instructions.rst:723 (narrow), 764 (vcvtop), 871 (dot),
912 (extmul), 971 (extadd); numerics.rst narrow 1948/1963.

| Op | Lane mapping | Arithmetic |
|---|---|---|
| `extend_low_*` | `r[i] = ext(a[i])`, i < N (source lanes 0..N−1) | exact |
| `extend_high_*` | `r[i] = ext(a[i+N])` (source lanes N..2N−1) | exact |
| `extmul_low_*` | `r[i] = ext(a[i]) * ext(b[i])` | exact: the product fits in 2w bits |
| `extmul_high_*` | `r[i] = ext(a[i+N]) * ext(b[i+N])` | exact |
| `extadd_pairwise_*` | `r[i] = ext(a[2i]) + ext(a[2i+1])` | exact |
| `i32x4.dot_i16x8_s` | `r[i] = a[2i]*b[2i] + a[2i+1]*b[2i+1]` | signed products; the sum wraps mod 2^32 (only all four = −32768 overflows, giving −2^31) |
| `narrow_*_s` | `r[i] = sat(a[i])` for i < N/2, `sat(b[i−N/2])` after | signed input, signed saturation |
| `narrow_*_u` | same layout | **signed** input, clamped to [0, 2^w−1] (negative → 0) |

Here N is the number of *result* lanes, w is the *result* lane width, and
`ext` is sext for `_s` and zext for `_u`.

### 2.10 Floating point: arithmetic, min/max, pmin/pmax, rounding

Sources: 2.0 numerics.rst: fmin 1237, fmax 1266, fabs/fneg 1295–1356, fsqrt
1357, rounding 1385–1489, fpmin 1684, fpmax 1700.

- add, sub, mul, div and sqrt are IEEE 754 with round-to-nearest-even and
  subnormals kept, then the NaN rule.
  - Never run with flush-to-zero (FTZ) or denormals-are-zero (DAZ) on.
  - `sqrt(−0) = −0`, and `sqrt(x<0) = NaN`.
- neg flips the sign bit and abs clears it, as bit operations. A NaN keeps
  its payload; these ops never canonicalize.

| a, b | min | max | pmin `b<a?b:a` | pmax `a<b?b:a` |
|---|---|---|---|---|
| 1, 2 | 1 | 2 | 1 | 2 |
| NaN, 1 | NaN (rule) | NaN (rule) | `a` (that NaN, bit-exact) | `a` (that NaN) |
| 1, NaN | NaN (rule) | NaN (rule) | 1 | 1 |
| +0, −0 | −0 | +0 | +0 | +0 |
| −0, +0 | −0 | +0 | −0 | −0 |

- pmin/pmax are x86 `minps(b, a)`/`maxps(b, a)`.
- NEON `fmin/fmax` match Wasm min/max, NaN behaviour included: the result is
  a quieted input NaN, as the NaN rule allows (ISA documentation; codegen
  seen, §4.3).
- The pmin/pmax tests (3872 cases per shape) compare **exact bits**,
  including NaN payloads.

| Rounding | Rule | Examples |
|---|---|---|
| ceil | toward +∞ | `ceil(−0.5) = −0` |
| floor | toward −∞ | `floor(0.5) = +0`, `floor(−0.5) = −1` |
| trunc | toward 0 | `trunc(−0.5) = −0` |
| nearest | to nearest, ties to even | `nearest(2.5) = 2`, `nearest(−0.5) = −0`, `nearest(3.5) = 4` |

All four keep zeros and infinities, and return x unchanged when
|x| ≥ 2^23 (f32) or 2^52 (f64), since such values are already integers.

### 2.11 Conversions

Sources: 2.0 numerics.rst: trunc_sat 1817–1858, promote 1861, demote 1880,
convert 1905–1931.

| Input to `trunc_sat_f32x4` | `_s` | `_u` |
|---|---|---|
| NaN | 0 | 0 |
| −∞, −3e9 | −2^31 | 0 |
| −0.9 | 0 | 0 |
| 2147483520.0 (largest f32 < 2^31) | 2147483520 | 2147483520 |
| 2147483648.0 | 2^31−1 | 2147483648 |
| 4294967040.0 (largest f32 < 2^32) | 2^31−1 | 4294967040 |
| 4294967296.0, +∞ | 2^31−1 | 2^32−1 |

- **`trunc_sat_f64x2_{s,u}_zero`**: the same rules on lanes 0–1; result lanes
  2–3 are 0. Example: `trunc_sat_s(−2147483648.9) = −2^31`, which is in range.
- **`convert_i32x4_{s,u}`** rounds to nearest even. u32 examples, verified at
  runtime with `__builtin_convertvector`:
  - 0xffffffff → 2^32;
  - 0x80000001 → 2^31;
  - 16777217 → 16777216.
- **`convert_low_i32x4_{s,u}`** reads source lanes 0–1 and is exact.
- **`demote_f64x2_zero`**:
  - lanes 0–1 are rounded to nearest even, with overflow → ±∞ and underflow to
    subnormal or ±0;
  - the NaN rule applies;
  - lanes 2–3 are +0.
- **`promote_low_f32x4`** reads lanes 0–1 and is exact. Under the NaN rule a
  canonical NaN stays canonical, and a signaling NaN becomes an arithmetic NaN.

## 3. Relaxed SIMD (3.0)

### 3.1 Model

- **Parameters.** Each relaxed op has a parameter `R` chosen by the
  implementation (3.0 numerics.rst:2306–2335;
  `3.0-numerics.relaxed.spectec`): `R_fmadd`, `R_fmin`, `R_fmax`, `R_idot`,
  `R_iq15mulr`, `R_trunc_u`, `R_trunc_s`, `R_swizzle`, `R_laneselect`.
  - `relaxed(R)[A0, A1, ...]` picks `A_R`.
  - `R` is a global constant: it is the same for every execution of the op
    everywhere. That is stricter than "any of these results each time".
  - The `_cmp` functions in the tests run each op twice and check that the
    results are equal.
- **3.0 delta, deterministic profile**: `R = 0` everywhere, so relaxed ops
  have fixed results (profiles.rst:114–131).
- **Constant folding** must use the same choice as runtime
  (`relaxed_madd_nmadd.wast` "test-consistent-nondeterminism").

### 3.2 Per instruction

In the table:
- "Spec" means the formal definition (3.0 numerics.rst and SpecTec);
- "Interp" means the spec-3.0 reference interpreter, `eval_vec.ml`;
- "Tests" means `testsuite/` as of 2026-12-03.

| Instruction | Permitted by spec | Det. (R=0) | Interp | Tests accept |
|---|---|---|---|---|
| `i8x16.relaxed_swizzle` (256) | j<16: `a[j]`; j≥128: 0; 16≤j<128: 0 or `a[j mod 16]` | `i8x16.swizzle` | swizzle | j in 16–31: 0 or `a[j mod 16]`. j in 128–255: 0 **or `a[j mod 16]`**, looser than the spec |
| `i32x4.relaxed_trunc_*` (257–260) | in range: exact trunc; NaN or out of range: `trunc_sat` value or an unspecified value | `trunc_sat` | trunc_sat | **nothing**: `i32x4_relaxed_trunc.wast` defines a module and has no assertions |
| `f32x4/f64x2.relaxed_madd` (261, 263) | `round(round(a*b)+c)` or fused with one rounding | unfused | `Float.fma` (f32: computed in double, then rounded, §3.4) | both alternatives; plus an exact f32 case that rejects double-rounded emulation |
| `relaxed_nmadd` (262, 264) | `relaxed_madd(−a, b, c)` | unfused | `fma(−a, b, c)` | as madd |
| `iNxM.relaxed_laneselect` (265–268) | `bitselect(a,b,c)`, or per lane the top bit of `c[i]` picks `a[i]`/`b[i]` | bitselect | bitselect | both; for **i16x8** also a per-*byte* top-bit select (x86 `pblendvb`), which the spec does not allow |
| `relaxed_min` (269, 271) | a NaN: {fmin, NaN(a), b, b}; else b NaN: {fmin, a, NaN(b), a}; {±0, ∓0}: {fmin, a, b, −0} | `min` | fmin | all four (canonical NaN inputs, `nan:canonical` results) |
| `relaxed_max` (270, 272) | the same with fmax and +0 | `max` | fmax | all four |
| `i16x8.relaxed_q15mulr_s` (273) | as `q15mulr_sat_s`, except −32768·−32768 → 32767 or −32768 | 32767 | saturating | both |
| `i16x8.relaxed_dot_i8x16_i7x16_s` (274) | `sat_s16(Σ a·b')` over pairs; `b'` = b signed or b unsigned | b signed, saturating | b signed, **wrapping** | b signed wrapping, or b unsigned saturating |
| `i32x4.relaxed_dot_i8x16_i7x16_add_s` (275) | `c + extadd_pairwise_s(dot274)` | as 274 | b signed, exact 32-bit sum | 4 alternatives (§3.3) |

Notes on the table:
- **relaxed_trunc.** The spec writes the unspecified value as a bold **R**
  and never defines it (numerics.rst:2457–2492). SpecTec makes
  `relaxed_trunc` a builtin. The proposal's Overview lists these options:

  | Variant | NaN | Below range | Above range |
  |---|---|---|---|
  | `_s` | 0 or INT32_MIN | INT32_MIN | INT32_MIN or INT32_MAX |
  | `_u` | 0 or UINT32_MAX | 0 or UINT32_MAX | UINT32_MAX |

  The Overview's prose says INT32_MAX for a signed NaN, which contradicts its
  own pseudocode.
- **NaN(a)** in relaxed_min/max means a NaN with `a`'s payload. The four
  min alternatives correspond, in order, to:
  1. Wasm min;
  2. `b<a?b:a`;
  3. `a<b?a:b`;
  4. IEEE minimumNumber.

### 3.3 The relaxed dot products: spec, note, interpreter and tests disagree

Only the corner case where a pair is (−128, −128) × (−128, −128) separates
"signed, saturating" from "signed, wrapping". Every choice agrees when all of
`b` is in [0, 127], which is the intended use.

- **Formal spec.** The product is `extend_s(a) * extend_{R_idot}[S,U](b)`, and
  the pair sum is a *signed saturating* 16-bit add. Sources:
  `3.2-numerics.vector.spectec:348–355, 384–395`; numerics.rst:2154–2228.
  - Lane 0 of the test below: 32768 → **32767**.
  - dot_add is `extadd_pairwise_s` of that, plus `c`, mod 2^32 (`vextternop`,
    numerics.rst:2231–2247).
- **Informal note.** numerics.rst:2547–2550 says that in the deterministic profile
  "it behaves like signed dot product". The 2.0 `dot` *wraps*, so the note
  disagrees with the formula.
- **Interpreter** (`v128.ml:386–440`):
  - dot is b signed, with a wrapping i16 add;
  - dot_add is b signed with an exact i32 sum of four products (ARM `sdot`).
- **Tests** (`testsuite/relaxed_dot_product.wast:38–56, 74–103`):

  | Instruction | Inputs | Accepted results |
  |---|---|---|
  | i16x8 dot | a = −128,−128,−128,−128, 127,127,127,127 (twice); b = −128,−128,−127,−127, −128,−128,−1,−1 (twice) | `−32768 32512 −32512 −254` (signed, wrapping) or `−32768 −32768 32512 32767` (unsigned b, saturating) |
  | i32x4 dot_add, c = 1 2 3 4 | similar | `−65535 65026 −65021 −504` (signed, 16-bit wrap), `−65535 −65534 65027 65538` (unsigned, 16-bit saturating), `65537 65026 −65021 −504` (signed, 32-bit), `−65535 −66046 65027 129544` (unsigned, 32-bit) |

  The deterministic-profile results (32767 in i16 lane 0, and 65535 in i32
  lane 0) are **not** accepted. The older copy in
  `spec-3.0/test/core/relaxed-simd/` has a weaker test that does not probe
  this case.
- **The only choice that satisfies both the formal spec and the current
  tests** is `R_idot = 1`: b unsigned, with a signed saturating i16 pair add
  (x86 `pmaddubsw`), and dot_add = `extadd_pairwise_s(dot) + c`.
- **The interpreter's choice** passes the tests but is outside the formal
  definition.

### 3.4 relaxed_madd details

- **The exact test.** The testsuite adds
  `f32x4.relaxed_madd(0x3ff40a3e, 0x3fe158e1, 0xafa0fbff) = 0x4056d1bb`
  (`testsuite/relaxed_madd_nmadd.wast:190–197`). Computed on this Mac:

  | Method | Result |
  |---|---|
  | unfused (f32 multiply, then f32 add) | `0x4056d1bb` |
  | correctly rounded `fmaf` | `0x4056d1bb` |
  | `fma` in double, then rounded to f32 | `0x4056d1ba` (double rounding) |

  So an f32 FMA must never be emulated through a double FMA. The snapshot
  interpreter does exactly that (`fxx.ml:152–156`), so it would fail this
  newer test.
- **Fused versus unfused.** `FLT_MAX*2 − FLT_MAX` gives FLT_MAX fused and +∞
  unfused; the tests accept both. (The test's comment says the unfused result
  is 0; it is +∞.)
- **Compiler fusion.** Unfused code is only unfused if the compiler does not
  contract `a*b + c` (§4.5).

### 3.5 Recommendation

| Instruction | Choice | Reason |
|---|---|---|
| relaxed_swizzle | `i8x16.swizzle` | det; tests pass |
| relaxed_trunc ×4 | the matching `trunc_sat` | det; no tests constrain it |
| relaxed_madd/nmadd | unfused `round(round(a*b)+c)` | det; no libm `fma` needed (baseline x86-64 has no FMA instruction); tests pass |
| relaxed_laneselect | `v128.bitselect` | det; tests pass |
| relaxed_min/max | `min`/`max` | det; tests pass |
| relaxed_q15mulr_s | `q15mulr_sat_s` | det; tests pass |
| relaxed_dot, dot_add | b **unsigned**, saturating i16 pairs; dot_add from it | the only choice inside spec ∩ tests (§3.3); flagged in §6 |

With these choices most relaxed ops are aliases of 2.0 handlers, and the
decoder can map 256–260 and 265–273 straight to them. Only three need new
code:
- madd/nmadd (261–264): an f32x4/f64x2 `mul` and then an `add`, both
  rounded;
- the two dot products (274, 275).

If swashm ever claims the deterministic profile, the dot products must change
to b signed, saturating. That fails the current tests, unless the spec or the
tests change first.

## 4. GCC/Clang without libc

### 4.1 Vector types and operators

```cpp
typedef unsigned char  u8x16 __attribute__((vector_size(16)));
typedef signed char    i8x16 __attribute__((vector_size(16)));
typedef unsigned short u16x8 __attribute__((vector_size(16)));
typedef short          i16x8 __attribute__((vector_size(16)));
typedef unsigned       u32x4 __attribute__((vector_size(16)));
typedef int            i32x4 __attribute__((vector_size(16)));
typedef unsigned long long u64x2 __attribute__((vector_size(16)));
typedef long long      i64x2 __attribute__((vector_size(16)));
typedef float          f32x4 __attribute__((vector_size(16)));
typedef double         f64x2 __attribute__((vector_size(16)));
```

The following work on every compiler tested (GCC 11, 12, 13, 15, 16; clang
17, 18, 19, 21, 22, 23; Apple clang 21):

| Feature | Notes |
|---|---|
| `+ - *` on integer lanes | Use **unsigned** lanes for Wasm's wrapping add, sub and mul (§4.6) |
| `& \| ^ ~` | integer lanes only; float vectors need a bit cast first |
| unary `-` on float lanes | flips the sign bit, NaN payload kept (verified at runtime) |
| `<< >>` with a scalar or vector count | `>>` is arithmetic on signed lanes and logical on unsigned ones; mask the count |
| `== != < > <= >=` | result is a signed integer vector of the same lane width, −1/0. An `f64x2` compare assigns to `i64x2` without a cast |
| `v[i]` with runtime `i` | read and write |
| `m ? a : b` with a vector `m` | per lane, nonzero picks `a`. C++ only |
| scalar operand | broadcast (`v + 1`) |
| C-style cast between 16-byte vector types | reinterprets the bits |

### 4.2 Builtins on both compilers

| Builtin | GCC | Clang | Use |
|---|---|---|---|
| `__builtin_convertvector(v, T)` | 9+ (11 verified) | all | extend, convert, demote/promote. Float→int out of range is **UB** |
| `__builtin_shufflevector(a, b, k...)` | **12+**; GCC 11 lacks it (verified) | all | constant shuffles; may change length (take low half); index −1 = don't care |
| `__builtin_bit_cast(T, v)` | 11+ (verified) | 9+ (per docs; 17+ verified) | reinterpretation |
| `__builtin_memcpy` | all | all | loads and stores, inlined for 16 bytes (§4.7) |
| `__builtin_{sqrt,floor,ceil,trunc,rint,nearbyint,roundeven,fma}{,f}` | yes | yes | scalar lanes; may become libm calls (§4.4) |
| `__builtin_{popcount,ctz,clz,bswap16/32/64}`, `__builtin_*_overflow` | yes | yes | |

### 4.3 Compiler-specific builtins

**GCC only:** `__builtin_shuffle(a, mask)` and `__builtin_shuffle(a, b, mask)`.
- They accept runtime masks; indices wrap mod 16 (or 32 for two sources).
  Verified: `{0,17,33,255,15,16,31,32}` → `0 1 1 15 15 0 15 0`.
- The result has the same length as the inputs.

**Clang only.** Availability by version (verified on 17, 18, 19, 21, 22, 23;
20 was not available):

| Builtin | First version seen | Wasm use |
|---|---|---|
| `__builtin_elementwise_{abs,add_sat,sub_sat,min,max}` | 17 | integer abs, saturating ops, integer min/max (signedness from the lane type) |
| `__builtin_elementwise_{ceil,floor,trunc,roundeven,rint,nearbyint,fma,copysign}` | 17 | rounding (`roundeven` = `nearest`) |
| `__builtin_elementwise_{sqrt,bitreverse}` | 18 | sqrt |
| `__builtin_elementwise_{minimum,maximum}` | 21 (absent in 19) | **Wasm `min`/`max` semantics** (IEEE 754-2019: NaN-propagating, −0 < +0). Lowers to a single `fmin` on ARM64 (seen) |
| `__builtin_elementwise_popcount` | 21 | `i8x16.popcnt` |
| `__builtin_elementwise_canonicalize` | 21 | quiets NaNs. Per the LLVM LangRef it does **not** produce Wasm's canonical payload, so it is not useful here |
| `__builtin_elementwise_{minimumnum,maximumnum}` | 22 (Apple clang 21 lacks them) | min alternative 4 of §3.2; not needed |
| `__builtin_reduce_{add,mul,and,or,xor,min,max}` | 17 | `any_true`/`all_true` |
| `__builtin_reduce_maximum` | 21 | – |
| `__builtin_vectorelements` | 18 | – |

`__builtin_elementwise_min/max` on floats are IEEE *minNum/maxNum*, which
ignore NaNs. They are **not** Wasm min/max.

**Intrinsic headers** (`<arm_neon.h>`, `<tmmintrin.h>`) come with the
compiler.
- `<arm_neon.h>` compiles with `-ffreestanding` on both compilers.
- GCC's x86 headers include `<stdlib.h>` through `mm_malloc.h` and fail under
  `-ffreestanding`. There are two workarounds:
  - define `_MM_MALLOC_H_INCLUDED` before the include;
  - or call the builtin directly, e.g. `__builtin_ia32_pshufb128`, which
    works on both compilers (verified).

### 4.4 Libm calls and errno

A no-libc build must not emit calls to libm. Here is what the scalar builtins
lower to (verified from `-S` output):

| Target and flags | sqrt | floor/ceil/trunc/rint | nearbyint/roundeven | fma |
|---|---|---|---|---|
| x86-64 baseline, clang 23 | inline + **libm call when x<0** (errno) | **libm** | **libm** | **libm** |
| … + `-fno-math-errno` | inline | libm | libm | libm |
| … + `-msse4.1` | inline | inline (`roundss`) | inline | libm |
| … + `-mfma` | inline | inline | inline | inline |
| x86-64 baseline, GCC 15 | errno libm call | inline (SSE2 sequence) | **libm** | **libm** |
| … + `-fno-math-errno -msse4.1` | inline | inline | inline | libm |
| aarch64 Linux (GCC 15, Clang 23); GCC 16 on macOS | errno libm call | inline | inline | inline |
| … + `-fno-math-errno` | inline | inline | inline | inline |
| arm64 macOS, Clang | inline | inline | inline | inline |

- Clang's `__builtin_elementwise_floor`, `_roundeven` and `_fma` on f32x4
  likewise scalarize to 4 libm calls on baseline x86-64.
- So:
  - always build with `-fno-math-errno`;
  - implement rounding without libm;
  - avoid `fma`, which unfused relaxed_madd allows (§3.5).
- **Rounding without libm.** An integer-only f32 trunc/floor/ceil/nearest
  (mask the fraction bits by exponent; round half to even; quiet NaNs with
  `| 0x00400000`) matched the AArch64 `frint*` instructions bit for bit on
  **all 2^32 inputs**, NaNs included (verified exhaustively). f64 is the same
  algorithm with 52/11-bit fields. Alternatively, dispatch to SSE4.1/NEON
  rounding at runtime.

### 4.5 Floating-point flags

| Flag | Why |
|---|---|
| `-ffp-contract=off` | Required. GCC fuses `a*b + c` by default even across statements, in both `-std=c++20` and `gnu++20`: `float t=a*b; return t+c;` became `fmadd`/`fmla` (verified, GCC 16). Clang's default `on` fuses within one expression. With this flag neither fuses |
| `-fno-math-errno` | inline sqrt (§4.4) |
| never `-ffast-math` | it breaks NaN, zero-sign and rounding rules. On x86 Linux it links `crtfastmath.o`, which turns on FTZ/DAZ at startup |
| i686: `-msse2 -mfpmath=sse` | x87 gives excess precision (double rounding) and quiets signaling NaNs on load, which breaks the bit-exact moves |

The default rounding mode (nearest-even) and IEEE exceptions masked are
assumed throughout. Do not call into code that changes MXCSR or FPCR.

### 4.6 Undefined behaviour in vector code

| Construct | Status | What was observed |
|---|---|---|
| signed lane overflow (`+`, `*`, unary `-`) | UB as for scalars | GCC 16 UBSan flags it; **Clang 23 UBSan flagged none** of the vector cases tested (only their scalar versions) |
| shift count ≥ lane width | UB / target-dependent | vector `shl` by 33 → 0 on ARM64; neither sanitizer flags it |
| float→int `__builtin_convertvector` out of range or NaN | UB | not flagged by either sanitizer. x86 gives 0x80000000, ARM saturates |
| integer vector division by zero | UB | not needed by Wasm SIMD |

Rules:
- Do wrapping arithmetic in unsigned lanes.
- Mask shift counts: `x & (w-1)`.
- For trunc_sat, mask NaN and clamp *before* converting, for example
  `a != a ? 0 : a >= 0x1p31f ? 0x7fffffff : a < -0x1p31f ? -0x7fffffff-1 : (int)a`.
  As vector code: compare, convert the clamped value, then select.
- UBSan coverage of vector code is weak, especially in Clang. Add GCC
  `-fsanitize=undefined,float-cast-overflow` builds to the fuzzing matrix.
  GCC needs `float-cast-overflow` named explicitly.

### 4.7 Loads, stores, aliasing, alignment

- `alignof(u8x16) == 16`. Never dereference a vector pointer into Wasm memory,
  or into the interpreter's value slots (8-byte slots, so a v128 occupies two
  and is only 8-aligned). Doing so is UB, and the compiler may emit `movaps`,
  which faults on unaligned addresses.
- Use `__builtin_memcpy(&v, p, 16)`. This compiled to a single `movups`
  (x86-64) or `ldr q`/`str q` (ARM64) on both compilers (verified), and it
  sidesteps strict aliasing.
- The alternative is `typedef u8x16 u8x16u __attribute__((aligned(1), may_alias));`
  (compiles on all tested compilers).
- `v[i]` with a runtime index may spill to the stack. For lane immediates,
  dispatch on the constant or use `memcpy` at byte offset `i*w/8`.

### 4.8 Dynamic shuffles (swizzle)

These variants matched a scalar reference on 4096 vectors covering all 256
index values:

| Variant | Code | Verified on |
|---|---|---|
| portable | `for (i) r[i] = j[i] < 16 ? a[j[i]] : 0;` | all |
| GCC | `__builtin_shuffle(a, j) & (u8x16)(j < 16)` | GCC 16 |
| NEON | `vqtbl1q_u8(a, j)` (out of range → 0, exactly Wasm) | clang 23, GCC 16 |
| SSSE3 | `_mm_shuffle_epi8(a, _mm_adds_epu8(j, _mm_set1_epi8(0x70)))` | clang 23, x86-64 under Rosetta |

`i8x16.shuffle` with immediate indices < 32 can be done three ways:
- a 32-byte table: `memcpy` a then b into `u8 t[32]`, then `r[i] = t[l[i]]`;
- GCC `__builtin_shuffle(a, b, m)`;
- NEON `vqtbl2q_u8`.

Since the indices are known at load time, common patterns (all < 16,
interleaves) can be recognized then.

### 4.9 Big-endian hosts

Verified with `powerpc-linux-gnu-g++ -static` under QEMU. GCC vector element
`[i]` sits at byte offset `i*w/8` on both endiannesses. On big-endian, only
the bytes *within* a lane are reversed:
- the bytes 00..0f loaded into a `u32x4` give `[0] = 0x00010203` (on LE,
  `0x03020100`);
- `__builtin_bit_cast` between shapes is therefore not a Wasm no-op on BE.

There are two consistent representations.

**A. Keep the 16 Wasm (little-endian) bytes everywhere.** Shape-specific
handlers byte-swap each lane after loading from a slot and before storing to
one. The helper is the identity on LE:

```cpp
static u32x4 lanes32(u8x16 b) {   // Wasm bytes -> host u32 lanes
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    b = __builtin_shufflevector(b, b, 3,2,1,0, 7,6,5,4, 11,10,9,8, 15,14,13,12);
#endif
    return __builtin_bit_cast(u32x4, b);
}
```

Bitwise ops, shuffles, swizzles and memory moves need no swap. Verified: the
per-lane swap gives the correct lane values on ppc.

**B. Store the whole 16 bytes reversed** (a host-endian 128-bit integer).
- Lane arithmetic is then native, but Wasm lane i becomes host element
  N−1−i.
- So every lane index, shuffle index, low/high half, narrow order, and bitmask
  bit order must be mirrored.
- Memory ops reverse all 16 bytes.

**Recommendation:** A. It is simple, it is free on LE, and BE speed is not a
goal. Test on rat.local, where ppc32/ppc64 run under QEMU.

### 4.10 What the hardware does natively

From ISA documentation, except where marked; useful when reading generated
code.

| Wasm | x86 (SSE2 unless noted) | ARM64 NEON |
|---|---|---|
| swizzle | `pshufb` (SSSE3) after index fix-up (verified) | `tbl`, exact (verified) |
| q15mulr_sat_s | `pmulhrsw` (SSSE3) gives −32768 for −32768², so it needs a fix-up | `sqrdmulh`, exact |
| dot_i16x8_s | `pmaddwd`, exact (wraps 2^31) | `smull`+`addp` |
| narrow_u | `packuswb` (signed in), exact; i32→i16 `packusdw` is SSE4.1 | `sqxtun`, exact |
| avgr_u | `pavgb`/`pavgw`, exact | `urhadd`, exact |
| trunc_sat_f32x4_s/u | `cvttps2dq` gives 0x80000000 for NaN or overflow, so it needs fix-ups | `fcvtzs`/`fcvtzu`, exact (NaN → 0, saturating) |
| convert_i32x4_u | no instruction; a 7-instruction sequence (seen) | `ucvtf` (seen) |
| unsigned compares | `pmaxub` + `pcmpeqb` trick (seen) | `cmhi` (seen) |
| i64x2.mul | `pmuludq` sequence (seen) | scalar `mul` ×2 (seen) |
| min/max (float) | `minps`/`maxps` plus NaN and zero fix-ups | `fmin`/`fmax` (seen) |
| pmin/pmax | `minps(b,a)`/`maxps(b,a)`, exact | compare + `bsl` |
| bitmask | `pmovmskb`/`movmskps`/`movmskpd` | no instruction; sequence |
| popcnt | none before AVX-512 BITALG | `cnt` |

## 5. Tests

### 5.1 Inventory

The tables below count the `testsuite/` copy. 2.0 has 58 `simd_*.wast`
files; `testsuite/` and spec-3.0 add `simd_memory-multi.wast`.
- Across the 59 `simd_*` files there are 24281 `assert_return`, 54
  `assert_trap`, 671 `assert_invalid` and 517 `assert_malformed`.
- The `assert_malformed` cases are text-format modules (`module quote`).
- Every instruction appears in at least one file.

| Group | Files (assert_return / other notable asserts) |
|---|---|
| Memory | `simd_address` (36 / 6 trap), `simd_align` (8 / 12 invalid, 34 malformed), `simd_load` (17), `simd_store` (17), `simd_load_extend` (72 / 12 trap), `simd_load_splat` (80 / 32 trap), `simd_load_zero` (23 / 4 trap), `simd_load{8,16,32,64}_lane` (48/32/20/12), `simd_store{8,16,32,64}_lane` (48/32/20/12), `simd_memory-multi` (3.0; no asserts, must validate) |
| Constants, lanes | `simd_const` (265 / 181 malformed), `simd_lane` (274 / 83 invalid, 106 malformed), `simd_splat` (158) |
| Bitwise, boolean, shifts | `simd_bitwise` (139), `simd_boolean` (259: any_true, all_true, bitmask), `simd_bit_shift` (211) |
| Integer | `simd_i{8x16,16x8,32x4,64x2}_arith` and `_arith2` (abs, min/max, avgr_u, popcnt…), `simd_i{8x16,16x8}_sat_arith`, `simd_i16x8_q15mulr_sat_s`, `simd_i{8x16,16x8,32x4,64x2}_cmp` |
| Widening, dot | `simd_int_to_int_extend` (228), `simd_i{16x8,32x4}_extadd_pairwise_*`, `simd_i{16x8,32x4,64x2}_extmul_*` (104 each), `simd_i32x4_dot_i16x8` (28) |
| Float | `simd_f32x4`/`simd_f64x2` (772/793: abs, neg, min, max…), `simd_f{32x4,64x2}_arith` (≈1800 each), `simd_f{32x4,64x2}_cmp` (2581/2659), `simd_f{32x4,64x2}_pmin_pmax` (3872 each, exact bits), `simd_f{32x4,64x2}_rounding` (176 each) |
| Conversions | `simd_conversions` (232), `simd_i32x4_trunc_sat_f{32x4,64x2}` (102 each) |
| Other | `simd_select` (6), `simd_linking` (registers a module exporting v128 globals; imports a mutable one) |
| Relaxed (3.0) | `relaxed_dot_product` (11), `relaxed_laneselect` (11), `relaxed_madd_nmadd` (18), `relaxed_min_max` (24), `i8x16_relaxed_swizzle` (5), `i16x8_relaxed_q15mulr_s` (2), `i32x4_relaxed_trunc` (**0**) |

The relaxed files live in `testsuite/` at the top level and in
`spec-3.0/test/core/relaxed-simd/`. In the latter, `relaxed_dot_product` and
`relaxed_madd_nmadd` are older (§3.3, §3.4).

### 5.2 How results are checked

- **`assert_return` with a v128 result** gives a shape and one value per lane:
  `(v128.const f32x4 nan:canonical 0 nan:arithmetic 1.0)`. Each lane is
  checked separately.
  - Exact lanes compare bits.
  - `nan:canonical` accepts either sign with the canonical payload.
  - `nan:arithmetic` accepts any NaN with the quiet bit set.
  - Lanes of one vector can mix the three kinds. For example
    `demote_f64x2_zero(NaN, NaN)` expects `nan:canonical nan:canonical 0 0`
    (`simd_conversions`).
- **NaN patterns** appear only in:
  - `simd_f32x4`, `simd_f64x2`;
  - `simd_f{32x4,64x2}_arith`;
  - `simd_f{32x4,64x2}_rounding`;
  - `simd_conversions`;
  - `relaxed_min_max`.
  
  pmin/pmax, neg/abs and the lane ops always expect exact bits.
- **wast2json** (wabt) turns a v128 into
  `{"type":"v128","lane_type":"f32","value":["nan:canonical","0",...]}`, with
  each lane as an unsigned decimal string.
- **`either`** (relaxed tests only) lists whole-vector alternatives, and the
  result must equal one of them in *every* lane. It does not allow a per-lane
  mix. In wast2json output it is the key `"either"` in place of
  `"expected"`, holding a list of values.
- **Messages in the `simd_*` files**, by occurrence:

  | Message | Count | Kind |
  |---|---|---|
  | "type mismatch" | 600 | invalid |
  | "invalid lane index" | 48 | invalid |
  | "alignment must not be larger than natural" | 20 | invalid |
  | "offset out of range" | 2 | invalid, 3.0 copies only |
  | "unknown local 2" | 1 | invalid |
  | "out of bounds memory access" | 54 | the only trap |
  | "unknown operator" | 356 | text malformed |
  | "unexpected token" | 86 | text malformed |
  | "constant out of range", "i8 constant out of range" | 25, 15 | text malformed |
  | "alignment must be a power of two" | 22 | text malformed |
  | "wrong number of lane literals", "… lane indices" | 8, 5 | text malformed |

- The reference runner matches messages by prefix. See
  `binary-validation.md` §0 for message policy.

### 5.3 Harness notes

- Run `spec-2.0/test/core/simd/` for 2.0 conformance.
- For relaxed SIMD use `testsuite/` (the newer copy).
  - With the §3.5 choices everything there passes.
  - The deterministic-profile dot (b signed, saturating) fails two
    `relaxed_dot_product` assertions.
- The 2.0, 3.0 and testsuite copies of `simd_*` differ only in text-format
  and malformed/invalid message details (`simd_address`, `simd_const`,
  `simd_lane`, new text tests in `simd_store*_lane`).
- The relaxed `_cmp` exports compare two runs of the op and expect all −1.
  They catch an implementation whose choice varies between calls.
- `simd_memory-multi.wast` (3.0) only needs multi-memory memargs to parse and
  validate.
- No SIMD test checks a malformed *binary* encoding: all 517
  `assert_malformed` cases are text. `simd_const` has 4 valid binary modules
  for `v128.const`. Decoder errors need swashm's own tests and fuzzing:
  - unknown or padded subopcodes;
  - truncated lane bytes or `v128.const` bytes;
  - lane bytes ≥ 0x80.

### 5.4 Spec errata noticed

| Where | Problem |
|---|---|
| 2.0 exec/instructions.rst:2157 | store_lane formal rule: `ea + N` should be `ea + N/8` |
| 3.0 binary/instructions.rst:390 | opcode 256 written as `i16x8` relaxed_swizzle; should be `i8x16` |
| 3.0 binary/instructions.rst:393–394 | 259/260 written `_f32x4_*_zero`; should be `_f64x2_*_zero` |
| 3.0 binary/instructions.rst:409, text/instructions.rst:1079 | 275 written with an `i16x8` prefix; should be `i32x4` |
| 3.0 `6.3-text.instructions.spectec` | no text entries for opcodes 274/275 |
| 3.0 exec/numerics.rst:2211, 2264 | `vextbinop` and `vnarrow` use `i'_1` twice where the second should be `i'_2` |
| 3.0 numerics.rst:2547–2550 vs SpecTec | relaxed dot note ("like signed dot product", which wraps) vs the formula (saturates) |
| 3.0 `5.3-binary.instructions.spectec:85` | memarg offset `Bu32`; memory64 says u64 |
| relaxed-simd Overview.md | signed NaN result: prose says INT32_MAX, pseudocode says INT32_MIN; also "0x100 to 0x12F (32 opcodes)" is 48 |

## 6. Open questions

1. **Relaxed dot (274/275).** Pick b unsigned with saturation (spec ∩ tests)
   or the interpreter's b signed with wrapping? The deterministic profile's b
   signed with saturation fails the current tests. Watch the upstream spec.
2. **relaxed_madd.** Unfused is recommended: it is the det choice, needs no
   fma and passes the tests. Fused would only matter for speed on FMA
   hardware.
3. **NaN canonicalization.** 2.0 allows host-dependent NaN signs and payloads
   (x86 and ARM differ). Canonicalizing after arithmetic costs a compare and
   select per op. It makes results host-independent, which helps
   differential fuzzing, and matches the 3.0 deterministic profile. Should it
   be a build option, and what is the default?
4. **Big-endian representation.** Option A (§4.9) is recommended; confirm that
   BE hosts are in scope at all.
5. **Minimum compilers.** `__builtin_shufflevector` needs GCC ≥ 12, and GCC 11
   (Ubuntu 22.04's default) lacks it. The Clang-only elementwise builtins need
   per-version guards, or a generic fallback. Proposed floor: GCC 12 and
   Clang 17, with the generic code paths using no Clang-only builtins.
6. **x86-64 baseline.** Rounding (and `fma`) call libm unless built with
   SSE4.1 (and FMA). Use integer rounding (verified exhaustively for f32), or
   runtime dispatch?
7. **i32x4_relaxed_trunc.wast** has no assertions. Any choice passes, so
   swashm should add its own tests for the chosen behaviour.
8. **Tests looser than the spec.** relaxed_swizzle with indices 128–255 and
   i16x8 relaxed_laneselect per-byte are accepted by the tests but are outside
   the spec. They are irrelevant with the §3.5 choices.
