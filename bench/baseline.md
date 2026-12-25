# wasm3 baseline for G-perf

Recorded at M2 by the bench agent with `bench/run.py`, 2026-12-06.

- Machine: Apple M4 Max (12 performance and 4 efficiency cores), macOS.
- wasm3 0.9.2, `~/src/wasm3` at 28ecb9a, built by `run.py` with
  Homebrew clang 23.1.6, Release (wasm3's own `-O3 -mcpu=native`, LTO),
  `BUILD_WASI=simple`, `-Dd_m3GuardedMemory=0` (explicit bounds checks).
- Kernels: `bench/kernels/*.wasm` as committed, built by Homebrew clang
  23.1.6 for Wasm 2.0 without SIMD, `-O2 -ffp-contract=off`. Natives:
  the same clang, `-O2 -ffp-contract=off`.
- CPU seconds (user + sys of the process), best of 5, every checksum
  matching the native one in `kernels.txt`.

**The machine was busy**: a background fuzz campaign (34 processes at
niceness 19) and several other agents' builds, with load averages from
50 to over 300. macOS cannot pin a process to a core, and CPU time grows
under contention (shared caches, and runs that land on efficiency
cores), so these times run about 20% above IN §1.13's, which were taken
on an idle machine. Two runs half an hour apart agreed within 1% on the
geometric mean (0.389 s and 0.392 s). The swashm / wasm3 ratio that
G-perf judges is less sensitive than either time, since `run.py`
alternates the engines run by run; still, take the gate's measurements
on an idle machine.

| kernel | n | native | wasm3 | IN §1.13 wasm3 (idle) |
|---|---:|---:|---:|---:|
| fib | 35 | 0.020 | 0.210 | 0.17 |
| sieve | 30 | 0.075 | 0.384 | 0.31 |
| matmul | 20 | 0.044 | 0.304 | 0.24 |
| crc32 | 400 | 0.059 | 0.144 | 0.12 |
| sha256 | 1000 | 0.043 | 0.564 | 0.45 |
| mandel | 1000 | 0.062 | 0.249 | 0.18 |
| heapsort | 20 | 0.110 | 0.868 | 0.69 |
| vm | 30000 | 0.222 | 1.677 | 1.38 |
| nbody | 3000000 | 0.115 | 1.199 | 0.98 |
| memops | 2000000 | 0.065 | 0.099 | 0.08 |
| geomean | | 0.067 | 0.392 | 0.313 |

M2's target (§10.2): swashm's geometric mean at most 1.5x wasm3's, and
no kernel above 2x, measured by `run.py` on the same machine in the same
session. At M2 integration:

    uv run --no-project python bench/run.py

builds both engines under `build/bench/`, measures, and prints the
verdict.

## swashm at M2 integration

Measured by the integrator with `bench/run.py`, best of 5, on the same
machine, 2026-12-06, with the load average about 65 (the fuzz campaign
and other agents' builds again). Every checksum matched.

| kernel | wasm3 | swashm | swashm / wasm3 |
|---|---:|---:|---:|
| fib | 0.208 | 0.123 | 0.59x |
| sieve | 0.328 | 0.450 | 1.38x |
| matmul | 0.265 | 0.321 | 1.21x |
| crc32 | 0.133 | 0.228 | 1.71x |
| sha256 | 0.496 | 0.660 | 1.33x |
| mandel | 0.211 | 0.442 | **2.09x** |
| heapsort | 0.797 | 1.108 | 1.39x |
| vm | 1.495 | 1.930 | 1.29x |
| nbody | 1.033 | 1.395 | 1.35x |
| memops | 0.086 | 0.152 | 1.77x |
| geomean | 0.349 | 0.471 | 1.35x |

**G-perf missed at M2**, narrowly: the geometric mean meets the target
(1.35x, at most 1.5x), but mandel is above 2x. A rerun with `--reps 9`
gave mandel 2.01x, crc32 1.98x and memops 1.77x, so crc32 is at the
line too; across runs mandel was 2.01-2.09x, crc32 1.71-1.98x and
memops 1.75-1.77x. It should be re-measured on an idle machine. What
mandel's IR shows (owners xlat and alu):

- Float compares do not fuse with the branch: `F64LTK`, then `BRNZ` or
  `BRZ`.
- A `CONST32` of 256 executes on every iteration of the inner loop.
- The rest is the f64 handlers' cost per op.

## swashm at the M2 gate

After the G-perf superinstructions (design §6.10 rows 7 to 8e) and
GCC's inlining fix (§1.2), at db82de4. Measured by the integrator with
`bench/run.py --reps 9`, best of 9 CPU times, on the same machine,
2026-12-06, at niceness 0. The fuzz campaign ran at niceness 19 and the
load average was 14.2 at the start of the clang run and 10.7 at the
start of the GCC run (`--cxx g++-16`). Every checksum matched. The
wasm3 column is wasm3's own build in each run, so it differs a little
between the two.

| kernel | n | native | wasm3 | swashm clang 23 | / wasm3 | wasm3 | swashm GCC 16 | / wasm3 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| fib | 35 | 0.018 | 0.191 | 0.126 | 0.66x | 0.186 | 0.105 | 0.57x |
| sieve | 30 | 0.068 | 0.343 | 0.407 | 1.19x | 0.334 | 0.391 | 1.17x |
| matmul | 20 | 0.039 | 0.283 | 0.243 | 0.86x | 0.275 | 0.250 | 0.91x |
| crc32 | 400 | 0.055 | 0.128 | 0.199 | 1.56x | 0.126 | 0.178 | 1.41x |
| sha256 | 1000 | 0.042 | 0.499 | 0.568 | 1.14x | 0.491 | 0.564 | 1.15x |
| mandel | 1000 | 0.058 | 0.219 | 0.246 | 1.12x | 0.215 | 0.259 | 1.20x |
| heapsort | 20 | 0.102 | 0.743 | 0.889 | 1.20x | 0.742 | 0.573 | 0.77x |
| vm | 30000 | 0.198 | 1.469 | 1.904 | 1.30x | 1.450 | 1.613 | 1.11x |
| nbody | 3000000 | 0.104 | 1.044 | 1.208 | 1.16x | 1.035 | 1.196 | 1.16x |
| memops | 2000000 | 0.057 | 0.089 | 0.142 | 1.59x | 0.088 | 0.145 | 1.65x |
| geomean | | 0.061 | 0.348 | 0.398 | **1.14x** | 0.343 | 0.366 | **1.07x** |

The native column is from the clang run. **G-perf passes at M2** under
both compilers: geomean 1.14x (clang) and 1.07x (GCC), at most 1.5x,
and the worst kernel, memops, at 1.59x and 1.65x, under 2x. No kernel
came within 3% of 2x, so no reruns were needed. memops and crc32 are
furthest from M5's targets (§10.2: geomean at most 1.0x, no kernel
above 1.25x).

## The simd kernel (M3)

`bench/kernels/simd.c`, design §10.1's "-msimd128 dot product and
blur": an i16 and an f32 dot product, a 3x3 binomial blur of a 256x128
8-bit image with a sum of absolute differences, and a 3-tap f32 blur,
in plain C. Built with `-msimd128` (2.0 SIMD, never relaxed), clang
vectorizes it: 2,807 bytes using 29 distinct SIMD opcodes
(`v128.load` and `store`, the load-extend, load-zero, load-splat and
store-lane forms, `i8x16.shuffle`, extends and narrows, `i16x8` and
`i32x4` arithmetic and shifts, `i32x4.abs`, `f32x4.mul` and `add`,
splats, lane extracts and replaces). `run.py --build-kernels` refuses
a SIMD kernel that validates without SIMD, so a compiler that stops
vectorizing cannot slip a scalar build in. The native build is the same
source with the same flags, vectorized for NEON: 0.04 s at n 4000, and
0.15 s with `-fno-vectorize -fno-slp-vectorize`.

The checksum doesn't depend on the vector width: integer arithmetic,
and float arithmetic in an order the source fixes (the f32 dot product
keeps eight explicit lanes; nothing reassociates without fast-math).
At n 4000 it is 3290008608 from clang 23 vectorized and scalar, GCC 16
at -O2 and -O3, Apple clang for x86-64 (SSE, under Rosetta), and wabt's
`wasm-interp` on the `.wasm` (24 s); UBSan is clean natively.

**wasm3 has no SIMD**, so it cannot run this kernel (wasm3 0.9.2 at
28ecb9a rejects it while loading, "Error: unknown type"): `run.py`
doesn't try. The kernel is marked `simd*`, its wasm3 and swashm /
wasm3 cells read `n/a`, and it reports swashm against native only (the
`sw/nat` column, which every kernel now has). It is outside every
geomean and the G-perf target, which stay over the ten kernels above,
so the tables here remain comparable. Its n, 4000, is sized by native
time (0.04 s, inside the others' 0.02-0.2 s) since wasm3 cannot time
it; wabt's `wasm-interp` takes 24 s on it, against about 37 s on nbody.

Since M3 swashm executes SIMD, and `simd` is out of
`swashm_bench_pending` in `bench/CMakeLists.txt` (now empty), so an
internal trap on it fails both `run.py` (exit status 1) and the
`bench/simd` smoke CTest (n 4, checksum checked, no timing).

## swashm on the simd kernel at M3

Measured with `run.py --reps 9 simd` on the same machine at m3 97ff61e,
2026-12-06, best of 9 CPU times, at niceness 0, with the fuzz campaign
at niceness 19 and the load average about 65, so take the absolute times
as high, as at M2 integration. The checksum matched. The scalar native
column is the same source and flags plus `-fno-vectorize
-fno-slp-vectorize` (clang 23), best of 9, timed by hand since `run.py`
builds only the vectorized one.

| kernel | n | native | scalar native | swashm clang 23 | sw/nat | sw/scalar | swashm GCC 16 | sw/nat | sw/scalar |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| simd | 4000 | 0.041 | 0.14 | 1.413 | 34.6x | 10.1x | 1.792 | 43.9x | 12.8x |

The integration gate's own run (load 27) gave 1.418 s, 34.4x, and an
earlier run under load 40 gave 28.5x. Native runs each 128-bit op as one
NEON instruction, where swashm dispatches a handler (often calling an
out-of-line helper), so sw/nat is not comparable with the other kernels'
column; against the scalar native build, 10.1x is in line with theirs
(2.5x to 13.5x at the M2 gate, clang). There is no §10.2 target for
simd: it stays outside G-perf and its geomeans. This row is the baseline
for later comparisons: re-measure it, on an idle machine, at each
milestone that touches SIMD execution, and a kernel more than 5% slower
than here is a regression to explain.

## Notes

- **Kernel checksums are native ones, verified on Wasm.** nbody first
  disagreed: clang's default `-ffp-contract=on` let it fold
  `llvm.fmuladd` fused once unrolling made the operands constant, so
  the `.wasm` (and wasm3, and wabt's `wasm-interp`) computed a different
  chaotic trajectory from the native build. Both now build without
  contraction, and `run.py --build-kernels` checks every kernel's smoke
  checksum on `wasm-interp`.
- **vm's checksum** differs from IN §4.14's example (2581162450): that
  was for another n.

## M5's targets at m4 (bbeb5fa)

(Measured with the method before M5's load correction: swashm's time
includes about 20 ms of repeated loads. See "One load per timed run"
below for the same kernels with one load.)

Recorded by the M5 bench agent, 2026-12-07, on the library as m4 left
it: this branch changes `src/` only by the `SWASHM_BENCH_NOFUEL` macro
(off by default, so the default build is m4's). **The Mac was loaded**:
a 2 CPU-hour fuzz campaign (about 42 `fuzz_*` processes at niceness 19)
and other agents' builds, load average 35 to 76, so the absolute Mac
times are provisional and high; the ratios, measured with the engines
or builds alternating run by run, are the meaningful numbers. Every
checksum matched in every run.

How each row was measured (`uv run --no-project python bench/run.py`,
then):

| Target (§10.2) | Command |
|---|---|
| geomean and worst vs wasm3, Mac clang | `--reps 9 --target M5` |
| the same, Mac GCC | `--reps 9 --target M5 --cxx g++-16 --build-dir build/bench-gcc` |
| the same, biron GCC | `--reps 9 --target M5 --host biron.local` (pinned to logical processor 2, a P-core) |
| fuel cost | `--reps 9 --cost fuel` (and with GCC) |
| slice cost | `--reps 9 --cost slice` |
| `-O0` vs `-O2` | `--reps 3 --cost O0` (and with GCC) |
| load linearity, MB/s on big | `--reps 9 --load` |
| verifier share | `bench/vshare.py` (default set, now with `smithbig.wasm`) |

### Summary

| Target | Mac clang 23 | Mac GCC 16 | biron GCC 16 |
|---|---|---|---|
| geomean ≤ 1.0x wasm3 | 1.11x **FAIL** | 1.07x **FAIL** | 0.86x pass |
| no kernel above 1.25x | crc32 1.57x, memops 1.48x, vm 1.29x **FAIL** | memops 1.60x, crc32 1.37x **FAIL** | crc32 1.252x **FAIL** (memops 1.23x) |
| fuel ≤ 3% geomean | 1.9% pass | -0.5% pass | not measured |
| fuel ≤ 10% any kernel | worst hostcall 9.4%, G-perf crc32 6.3% pass | worst hostcall 9.3% pass | not measured |
| default slice ≤ 2% | 0.0% geomean pass (worst sha256 4.5%, noise) | not measured | not measured |
| `-O0` within 5x of `-O2` | geomean 3.80x; nbody 6.98x, matmul 5.33x, simd 14.5x over | geomean 3.85x; nbody 6.93x, simd 9.39x over | not measured |
| load linear within 2x, 781 B to 10 MB | 1.46x pass | | |
| ≥ 10 MB/s on big | 76.7 MB/s pass | | |
| verifier ≤ 25% of load | worst 20.7% (memory_copy.96), big 10.4% pass | | |

The `-O0` target reads two ways: the geomean passes with both
compilers, but nbody (and matmul under clang, and the simd kernel,
which is outside the G-perf set) are past 5x, so "every kernel" fails.

### Against wasm3, per kernel

CPU seconds on the Mac, wall seconds of the pinned process on biron;
best of 9. "M2 gate" is the last per-kernel record above (clang, load
14). hostcall (+) and simd (*) are outside the geomeans.

| kernel | M2 gate clang | Mac clang wasm3 | swashm | / wasm3 | Mac GCC wasm3 | swashm | / wasm3 | biron wasm3 | swashm | / wasm3 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| fib | 0.66x | 0.213 | 0.113 | 0.53x | 0.232 | 0.131 | 0.56x | 0.260 | 0.132 | 0.51x |
| sieve | 1.19x | 0.391 | 0.480 | 1.23x | 0.395 | 0.471 | 1.19x | 0.410 | 0.420 | 1.02x |
| matmul | 0.86x | 0.328 | 0.274 | 0.84x | 0.309 | 0.300 | 0.97x | 0.375 | 0.213 | 0.57x |
| crc32 | 1.56x | 0.146 | 0.228 | **1.57x** | 0.149 | 0.205 | **1.37x** | 0.148 | 0.185 | **1.25x** |
| sha256 | 1.14x | 0.590 | 0.649 | 1.10x | 0.608 | 0.668 | 1.10x | 0.723 | 0.510 | 0.71x |
| mandel | 1.12x | 0.242 | 0.276 | 1.14x | 0.247 | 0.306 | 1.24x | 0.203 | 0.174 | 0.86x |
| heapsort | 1.20x | 0.868 | 0.995 | 1.15x | 0.859 | 0.679 | 0.79x | 0.656 | 0.593 | 0.90x |
| vm | 1.30x | 1.744 | 2.248 | **1.29x** | 1.788 | 2.001 | 1.12x | 1.375 | 1.563 | 1.14x |
| nbody | 1.16x | 1.260 | 1.459 | 1.16x | 1.261 | 1.467 | 1.16x | 1.465 | 1.205 | 0.82x |
| memops | 1.59x | 0.108 | 0.160 | **1.48x** | 0.107 | 0.172 | **1.60x** | 0.113 | 0.140 | 1.23x |
| simd* | | n/a | 0.820 | n/a | n/a | 0.913 | n/a | n/a | 1.462 | n/a |
| hostcall+ | | 0.119 | 0.174 | 1.47x | 0.125 | 0.218 | 1.74x | 0.168 | 0.170 | 1.01x |
| geomean | 1.14x | 0.404 | 0.447 | **1.11x** | 0.410 | 0.439 | **1.07x** | 0.409 | 0.353 | 0.86x |

Load averages at the start: 50.9 (clang), 74.3 (GCC); biron reported
10% CPU load (`Win32_Processor.LoadPercentage`) with the Mac at 57. On
the Mac, wasm3 is built with clang in both runs (`--cc`), as at M2.
On biron run.py builds wasm3 as its CMake Release does for x86-64 (GCC
`-O3 -march=native`, `d_m3GuardedMemory=0`) and swashm with `g++ -O2`,
the library's Release flags; biron's crc32 row was 1.26x in an earlier
run that lost three wasm3 rows to console garbling (fixed since by
wintime's single write). The simd kernel stays at about 20x native on
the Mac (0.82 s, 19.8x; M3 recorded 34.6x under a heavier load).

hostcall, n 20,000,000, costs swashm about 8.7 ns per host call on the
Mac (wasm3 6.0 ns) and 8.5 ns on biron (wasm3 8.4 ns), loop included.

### Fuel and slice costs, per kernel

`--cost fuel`: the default build against `-DSWASHM_BENCH_NOFUEL`, the
same compiler, alternating, best of 9. `--cost slice`: the default
slice (2^20) against `--slice 2^62`, one binary. Ratios under 1.0 are
noise.

| kernel | fuel, clang | fuel, GCC | slice, clang |
|---|---:|---:|---:|
| fib | 1.026x | 1.022x | 0.979x |
| sieve | 1.028x | 0.999x | 1.014x |
| matmul | 1.011x | 0.964x | 0.996x |
| crc32 | 1.063x | 0.958x | 0.994x |
| sha256 | 0.985x | 0.995x | 1.045x |
| mandel | 0.977x | 0.959x | 1.036x |
| heapsort | 1.000x | 1.016x | 0.998x |
| vm | 1.056x | 1.000x | 0.991x |
| nbody | 1.009x | 1.020x | 0.977x |
| memops | 1.041x | 1.024x | 0.969x |
| simd* | 0.960x | 0.977x | 1.011x |
| hostcall+ | 1.094x | 1.093x | 0.974x |
| geomean | 1.019x | 0.995x | 1.000x |

Load averages 64.6 (fuel, clang), 53.7 (fuel, GCC), 50.9 (slice).
The slice costs nothing measurable: a refuel every 2^20 units is
noise, and sha256's 4.5% and mandel's 3.6% are the machine's.
hostcall, the one kernel near the 10% line, matches what each host call
costs only with charges: run() folds the fuel register before the call
(§7.4: `x->fuel += fuel; fuel = 0`), so the next charge goes through
refuel and reruns its handler; without charges it never does.

### `-O0` against `-O2`, per kernel

`--cost O0`: a build of its own type with `-O0` (neither Release's
`-O2` nor Debug's `-Og` and UBSan), best of 3, load 35-39.

| kernel | clang | GCC |
|---|---:|---:|
| fib | 4.71x | 4.02x |
| sieve | 3.25x | 3.14x |
| matmul | **5.33x** | 4.90x |
| crc32 | 2.16x | 2.13x |
| sha256 | 4.71x | 4.81x |
| mandel | 4.32x | 4.25x |
| heapsort | 2.99x | 4.11x |
| vm | 3.55x | 4.10x |
| nbody | **6.98x** | **6.93x** |
| memops | 2.35x | 2.29x |
| simd* | **14.46x** | **9.39x** |
| hostcall+ | 4.74x | 3.14x |
| geomean | 3.80x | 3.85x |

nbody and simd lean on out-of-line float and v128 helpers that `-O2`
inlines.

### Load throughput and linearity

`--load`: `bench/bigwasm.cpp` merges smith's modules (diff
configuration, fixed seed 1) into modules of 1 to 20,000 functions;
the last is `big`, 10,011,198 bytes. swashm-bench `--load-only`, best
of 9 processes, each the mean of loads over about 20 ms; clang, load
34.

| functions | bytes | load s | ns/byte | MB/s |
|---:|---:|---:|---:|---:|
| 1 | 781 | 0.000007 | 9.0 | 111.7 |
| 2 | 1418 | 0.000013 | 9.2 | 108.6 |
| 6 | 4869 | 0.000045 | 9.2 | 109.3 |
| 20 | 6117 | 0.000055 | 9.0 | 111.3 |
| 60 | 31017 | 0.000332 | 10.7 | 93.5 |
| 200 | 99650 | 0.001144 | 11.5 | 87.1 |
| 600 | 288615 | 0.003620 | 12.5 | 79.7 |
| 2000 | 1010122 | 0.012644 | 12.5 | 79.9 |
| 6000 | 3025600 | 0.038743 | 12.8 | 78.1 |
| 20000 | 10011198 | 0.130591 | 13.0 | 76.7 |

ns per byte spreads 1.46x from 781 B to 10 MB (target 2x), and big
loads at 76.7 MB/s (target 10). The rise from 9 to 13 ns/byte follows
the working set out of the caches: perm grows to tens of MB for big.

`bench/vshare.py` (clang, 3 rounds of 7, load 47): every module of its
default set under 25%, the worst memory_copy.96 at 20.7%; the kernels
7.4-14.3%; wabt-made big.wasm 14.7% and bigfn.wasm 13.9%; smithbig
(the `big` above, 2,591,953 cells) 10.4%, 5.0 ns per cell.

## One load per timed run (M5, O3)

A measurement correction, not a speedup. `run.py` takes the CPU time of
the whole process, but `swashm-bench` by default repeats its load for
about 20 ms (at most 10,000 loads) to report a stable mean load time,
while wasm3 loads once. So every swashm row above (and at M2) carried
about 20 ms of extra loads, 4-20% of a kernel's 0.1-0.5 s. Since M5,
`swashm-bench --loads L` loads exactly L times, and `run.py` passes
`--loads 1` on every timed run (the comparison on the Mac, `--host` on
biron, and the `--cost` modes). `run.py --loads 0` restores the old
method, for comparison with earlier records. Load throughput keeps its
20 ms means: `run.py --load` (`--load-only`, no `--loads`) and
`bench/vshare.py` are unchanged and still report the targets
(linearity, MB/s on big, the verifier's share).

Measured 2026-12-07 at m5 (0648c19) plus this change, which touches no
library code: the same `swashm-bench` binary run both ways, old (20 ms
of loads), new (`--loads 1`) and wasm3 taking turns run by run, best of
9 each, every checksum matching. The fuzz campaign was winding down on
the Mac; biron was shared with other agents' pinned runs on logical
processor 2, so this run pinned to 10, another P-core.

| | Mac clang 23 | Mac GCC 16 | biron GCC 16 (pin 10) |
|---|---:|---:|---:|
| load average | 9.7-10.2 | 10.2-11.0 | biron idle but for other agents (Mac 12.9) |
| geomean / wasm3, old | 1.125x | 1.066x | 0.870x |
| geomean / wasm3, new | **1.048x** | **0.981x** | **0.805x** |
| swashm new / old, geomean | 0.932 | 0.920 | 0.926 |

| kernel | clang old | clang new | GCC old | GCC new | biron old | biron new |
|---|---:|---:|---:|---:|---:|---:|
| fib | 0.550x | 0.470x | 0.589x | 0.485x | 0.520x | 0.458x |
| sieve | 1.184x | 1.129x | 1.143x | 1.082x | 1.020x | 0.972x |
| matmul | 0.851x | 0.786x | 0.899x | 0.838x | 0.580x | 0.525x |
| crc32 | 1.619x | **1.435x** | 1.407x | **1.256x** | 1.259x | 1.123x |
| sha256 | 1.082x | 1.051x | 1.135x | 1.089x | 0.711x | 0.682x |
| mandel | 1.158x | 1.065x | 1.252x | 1.152x | 0.862x | 0.762x |
| heapsort | 1.195x | 1.184x | 0.765x | 0.736x | 0.904x | 0.874x |
| vm | 1.319x | **1.310x** | 1.099x | 1.047x | 1.141x | 1.126x |
| nbody | 1.143x | 1.125x | 1.151x | 1.130x | 0.836x | 0.820x |
| memops | 1.597x | **1.365x** | 1.616x | **1.365x** | 1.218x | 1.044x |
| hostcall+ | 1.411x | 1.320x | 1.717x | 1.589x | 1.003x | 0.915x |
| geomean | 1.125x | 1.048x | 1.066x | 0.981x | 0.870x | 0.805x |

The difference is the load loop and nothing else. Per kernel, swashm's
best old minus best new is 15-22 ms on biron (fib and hostcall about 15,
where 10,000 loads finish before 20 ms) and 7-23 ms on the Mac but for
GCC's vm (73 ms; vm runs 1.5 s, and its spread is that size), while
wasm3's times are shared. Run directly (`swashm-bench` alone, both ways,
best of 9, Mac clang), the process CPU difference matches the loop's own
reported total (mean x count, 14-20 ms) and the in-process `run:` time
is unchanged within noise (fib 0.091 s and 0.089 s, memops 0.132 and
0.131, vm 2.050 and 2.047). One exception outside the geomean: simd
loses about 40 ms rather than 20 (34 on biron), and its `run:` line
drops by about 20 ms too (0.695 to 0.674 s): about 700 loads of its
module before the call slow the call itself, probably by the state they
leave in the caches and predictors.

An earlier biron attempt at the default pin 2, restaging every round,
was unusable: other agents were timing on that core, and native fib
ranged 0.022-0.415 s. Keep A/B runs on biron to one staging and check
`tasklist` for other `wintime.exe` first.

## M5 round 1 integration (1e11929)

m5 with E1 (acc), E3 (`--loads 1`), E2 (select branches) and E8
(BRCOPY) merged, 2026-12-07; `run.py --reps 5`, Mac load average
3-7 (the fuzz campaign had ended), biron pinned to logical processor
10 with its CPU load at 1%. Every checksum matched.

| kernel | Mac clang | Mac GCC | biron GCC |
|---|---:|---:|---:|
| fib | 0.45x | 0.48x | 0.40x |
| sieve | 1.08x | 1.10x | 0.98x |
| matmul | 0.79x | 0.81x | 0.53x |
| crc32 | 0.63x | 0.76x | 0.55x |
| sha256 | 0.84x | 0.88x | 0.57x |
| mandel | 1.03x | 1.08x | 0.74x |
| heapsort | 0.66x | 0.69x | 0.84x |
| vm | 1.15x | 1.08x | 1.12x |
| nbody | 1.02x | 1.03x | 0.72x |
| memops | 1.21x | **1.29x** | 1.01x |
| hostcall+ | 1.26x | 1.68x | 0.92x |
| geomean | **0.85x** | **0.89x** | **0.71x** |

| Target (§10.2) | Mac clang 23 | Mac GCC 16 |
|---|---|---|
| geomean ≤ 1.0x, none above 1.25x | 0.85x, worst memops 1.21x pass | 0.89x, memops 1.29x **FAIL** |
| fuel ≤ 3% geomean, ≤ 10% any kernel | 2.4%; memops 14.3%, hostcall 10.5% **FAIL** | 3.1%; memops 17.4%, crc32 13.6% **FAIL** |
| default slice ≤ 2% | -0.7% pass | |
| `-O0` within 5x of `-O2` | geomean 5.35x; nbody 9.3x, sha256 7.3x, simd 16x **FAIL** | geomean 4.72x; nbody 8.4x, simd 10.4x **FAIL** |
| load linear within 2x; MB/s on big | 1.60x, 95.8 MB/s pass | |
| verifier ≤ 25% of load (vshare, 3 rounds) | worst 14.9% (load.0), smithbig 12.5% pass | |

biron passes its rows (geomean 0.71x, worst vm 1.12x). The fuel and
`-O0` ratios read higher than at m4 partly because `--loads 1` no
longer dilutes both arms with 20 ms of loads, and partly because the
-O2 build got faster while charges and -O0 did not.

Merge A/B (Mac, alternating, best of 9; 0648c19 with E3's
swashm-bench.cpp, then 77d6e65 before E8, then the head): clang head /
base 0.45 (crc32) to 0.99 (hostcall), vm 0.868 (E8 adds only -0.7% on
top of E1, against its -7% alone); GCC head / base 0.56 to 1.03, with
vm +3.3% at best of 15 (already +4.0% before E8, so from E1) and
hostcall 1.017 at best of 15 (1.088 in one best of 9).

## M5 round 2 integration (279dcad)

m5 with E10 (`-O0` within 3x) merged, 2026-12-07; `run.py --reps 5
--target M5`, Mac load average 8-10 (the fuzz campaign running, so
absolute times are provisional), biron pinned to logical processor 10.
Every checksum matched. E10 changes only `-O0` builds: the `-O2`
swashm.cpp.o is byte-identical to 4d3cc79's for clang, GCC 16 and
mingw-w64 GCC 16, so the `-O2` rows repeat round 1 within noise and
handler counts (tools/dispatch-baselines.txt) are unchanged.

| kernel | Mac clang | Mac GCC | biron GCC |
|---|---:|---:|---:|
| fib | 0.45x | 0.48x | 0.40x |
| sieve | 1.08x | 1.09x | 0.98x |
| matmul | 0.79x | 0.79x | 0.53x |
| crc32 | 0.67x | 0.71x | 0.55x |
| sha256 | 0.84x | 0.88x | 0.57x |
| mandel | 1.01x | 1.06x | 0.74x |
| heapsort | 0.66x | 0.69x | 0.84x |
| vm | 1.13x | 1.05x | 1.12x |
| nbody | 1.01x | 1.03x | 0.72x |
| memops | 1.21x | **1.29x** | 1.00x |
| hostcall+ | 1.27x | 1.75x | 0.91x |
| geomean | **0.85x** | **0.88x** | **0.71x** |

| Target (§10.2) | Mac clang 23 | Mac GCC 16 |
|---|---|---|
| geomean ≤ 1.0x, none above 1.25x | 0.85x, worst memops 1.21x pass | 0.88x, memops 1.29x **FAIL** |
| fuel ≤ 3% geomean, ≤ 10% any kernel | 2.1%; memops 12.8% **FAIL** | 2.3%; memops 16.1% **FAIL** |
| default slice ≤ 2% | 0.5% pass | 0.3% pass |
| `-O0` within 5x of `-O2` | geomean 2.65x, worst G-perf sha256 4.27x; simd 9.97x **FAIL** | geomean 2.04x, worst G-perf nbody 3.12x; simd 5.32x **FAIL** |
| load linear within 2x; MB/s on big | 1.59x, 90.9 MB/s pass | |
| verifier ≤ 25% of load (vshare) | worst 21.1% (memory_copy.96), smithbig 11.8% pass | |

`-O0` went from 5.35x/4.72x (clang/GCC) to 2.65x/2.04x; every G-perf
kernel and hostcall is now under 5x with both compilers, and only the
simd kernel stays over (E10 recommends judging it outside the 5x
budget: the rest is §7.7 rule 2's out-of-line v128 helpers). biron
passes its rows (geomean 0.71x, worst vm 1.12x).

## M5 round 3 integration (f776d1a)

m5 with E13 (I64STORE2 and I64STORE2_AD, from E11) merged, 2026-12-07;
`run.py --reps 5 --target M5`, Mac load average 6-7 at the start (the
fuzz campaign running, so absolute times are provisional), biron pinned
to logical processor 10. Every checksum matched. The merge's tree equals
3362cec's. It adds two handlers, so tools/dispatch-baselines.txt was
re-recorded on the branch (every row +2, Clang i386 -2; none collapsed),
and the gates pass at the merge without further change.

| kernel | Mac clang | Mac GCC | biron GCC |
|---|---:|---:|---:|
| fib | 0.45x | 0.48x | 0.40x |
| sieve | 1.07x | 1.10x | 0.96x |
| matmul | 0.79x | 0.81x | 0.53x |
| crc32 | 0.65x | 0.74x | 0.55x |
| sha256 | 0.84x | 0.88x | 0.59x |
| mandel | 1.01x | 1.08x | 0.74x |
| heapsort | 0.66x | 0.69x | 0.84x |
| vm | 1.13x | 1.02x | 1.11x |
| nbody | 1.01x | 1.04x | 0.71x |
| memops | 1.02x | 1.10x | 0.94x |
| hostcall+ | 1.27x | 1.74x | 0.90x |
| geomean | **0.83x** | **0.87x** | **0.71x** |

| Target (§10.2) | Mac clang 23 | Mac GCC 16 |
|---|---|---|
| geomean ≤ 1.0x, none above 1.25x | 0.83x, worst vm 1.13x pass | 0.87x, worst memops 1.10x pass |
| fuel ≤ 3% geomean, ≤ 10% any kernel | 0.2%; worst hostcall 8.5% pass | -0.1%; worst heapsort/memops 3.3% pass |
| default slice ≤ 2% | 0.2% pass | 0.5% pass |
| `-O0` within 5x of `-O2` | geomean 2.70x, worst G-perf sha256 4.30x; simd 9.94x **FAIL** | geomean 2.10x, worst G-perf nbody 3.10x; simd 5.28x **FAIL** |
| load linear within 2x; MB/s on big | 1.57x, 96.5 MB/s pass | |
| verifier ≤ 25% of load (vshare) | worst 20.2% (left-to-right.0), smithbig 12.5% pass | |

memops went from 1.21x/1.29x/1.00x to 1.02x/1.10x/0.94x, so Mac GCC
now meets the speed target and memops' fuel cost (12.8%/16.1% in round
2) is gone. biron sha256 moved 0.57x to 0.59x, the +4% E13 measured
for GCC on x86 (within §10.3's 5%). Only the simd kernel's `-O0` ratio
still misses a target.

## M5 target sweep (61c8dc8)

Every §10.2 M5 target on every setup it applies to, measured on m5's
head 61c8dc8 (the library unchanged: this sweep changes only `bench/`),
2026-12-07, by the round-4 experiment E17. The fuzz campaign had
finished (no `fuzz_*` processes), but **the Mac was not idle**: other
experimenters' benchmarks ran alongside, one core each, load average
2.5-7.8. Ratios come from arms alternated run by run, best of N, so
they are the meaningful numbers; absolute Mac times are provisional.
biron was idle except as noted (`Win32_Processor.LoadPercentage`
0-5%). Every checksum matched in every run, on every arm.

New in this sweep: `run.py --host` runs `--cost fuel|slice|O0` and
`--load` on biron, and `bench/vshare.py --host` the verifier's share.
Each builds its arms there with g++ 16.2 (w64devkit) from sources
copied by scp (the build script alone goes on stdin), alternates the
arms run by run, and runs every timed process under `bench/wintime.c`
pinned to one logical processor. Before and after each session run.py
lists the host's `wintime.exe` processes (tasklist) and every process
pinned to fewer than all processors, and stops if one holds the chosen
processor or its hyper-threading sibling. All biron runs here used
`--pin 6` (P-core 3; 2 was left to other experimenters); the check
found no `wintime.exe` before any session, and during two of them
another agent's pinned `wasm3`/`swashm-bench` on logical processor 4
(mask 0x10), a different P-core.

| Target (§10.2) | Command (`uv run --no-project python bench/...`) |
|---|---|
| vs wasm3, Mac clang | `run.py --reps 9 --target M5` |
| vs wasm3, Mac GCC | `run.py --reps 9 --target M5 --cxx /opt/homebrew/bin/g++-16` (wasm3 built with clang, as before) |
| vs wasm3, biron | `run.py --reps 9 --target M5 --host biron.local --pin 6` |
| fuel cost | `run.py --reps 15 --cost fuel` (`--cxx g++-16`; `--host biron.local --pin 6`), then `--reps 31` on the kernels near a line |
| slice cost | `run.py --reps 15 --cost slice` (same three setups) |
| `-O0` vs `-O2` | `run.py --reps 5 --cost O0` (same three setups) |
| load linearity, MB/s on big | `run.py --reps 9 --load` (same three setups) |
| verifier share | `vshare.py --rounds 5` (`--cxx g++-16`; `--host biron.local --pin 6`), default set with `--spec` at a clang-release tree's spec2 |

### Summary

| Target | Mac clang 23 | Mac GCC 16 | biron GCC 16 |
|---|---|---|---|
| geomean ≤ 1.0x wasm3 | 0.84x PASS | 0.87x PASS | 0.71x PASS |
| no kernel above 1.25x | worst vm 1.16x PASS | worst sieve 1.10x PASS | worst vm 1.12x PASS |
| fuel ≤ 3% geomean | 0.0% PASS | 0.7% PASS | 1.4-1.5% PASS |
| fuel ≤ 10% any kernel | hostcall 7.5%, 9.8% PASS (close) | hostcall 9.5% (one run 0.85x, noise); G-perf crc32 5.2% PASS | hostcall 11.1-12.1% **FAIL**; matmul 10.1-10.5% **FAIL**; crc32 9.4-9.8% |
| default slice ≤ 2% | 0.3% PASS | 0.4% PASS | 0.2% PASS |
| `-O0` within 5x, G-perf kernels | worst sha256 4.31x PASS | worst nbody 3.13x PASS | worst nbody 4.01x PASS |
| `-O0` within 5x, simd | 9.93x **FAIL** | 5.28x **FAIL** | 4.74x PASS |
| load linear within 2x (781 B to 10 MB) | 1.58x PASS | 1.64x PASS | 1.81x PASS |
| ≥ 10 MB/s on big | 94.7 MB/s PASS | 87.2 MB/s PASS | 67.8 MB/s PASS |
| verifier ≤ 25% of load | worst 20.9% (left-to-right.0) PASS | worst 24.8% (left-to-right.0) PASS (close) | left-to-right.0 30.5% (31.7% in a 1-round trial), memory_grow.4 25.2% **FAIL** |

The `-O0` row splits as at m4: every G-perf kernel and hostcall is
within 5x on all three setups; the simd kernel is not on the Mac.

### Against wasm3, per kernel

swashm / wasm3, best of 9; load average at the start 7.84 (clang), 6.13
(GCC); biron CPU load 5%, Mac 3.97.

| kernel | Mac clang | Mac GCC | biron GCC |
|---|---:|---:|---:|
| fib | 0.45x | 0.48x | 0.40x |
| sieve | 1.07x | 1.10x | 0.97x |
| matmul | 0.77x | 0.81x | 0.53x |
| crc32 | 0.66x | 0.73x | 0.55x |
| sha256 | 0.84x | 0.89x | 0.59x |
| mandel | 1.03x | 1.05x | 0.73x |
| heapsort | 0.66x | 0.69x | 0.84x |
| vm | 1.16x | 1.03x | 1.12x |
| nbody | 1.02x | 1.04x | 0.71x |
| memops | 1.02x | 1.09x | 0.94x |
| hostcall+ | 1.27x | 1.59x | 0.91x |
| geomean | **0.84x** | **0.87x** | **0.71x** |

simd runs 17.1x native (Mac clang), 20.4x (Mac GCC), 31.3x (biron).

### Fuel and slice costs, per kernel

fuel / nofuel (`-DSWASHM_BENCH_NOFUEL`) and default slice / unlimited
(`--slice 2^62`, one binary), best of 15. Load averages at the start:
fuel 2.52 (clang), 7.05 (GCC); slice 6.52 (clang), 5.52 (GCC); biron
CPU load 1% (fuel), "?" (fuel run 2: the CIM query returned nothing),
0% (slice).

| kernel | fuel clang | fuel GCC | fuel biron | fuel biron, run 2 | slice clang | slice GCC | slice biron |
|---|---:|---:|---:|---:|---:|---:|---:|
| fib | 1.035x | 0.991x | 1.005x | 1.007x | 0.995x | 1.002x | 1.004x |
| sieve | 1.038x | 1.021x | 0.860x | 0.858x | 1.017x | 1.004x | 1.001x |
| matmul | 1.005x | 0.933x | **1.102x** | **1.101x** | 1.005x | 0.999x | 1.001x |
| crc32 | 1.003x | 1.052x | 1.094x | 1.095x | 1.005x | 1.040x | 1.000x |
| sha256 | 1.018x | 0.998x | 1.015x | 1.008x | 1.002x | 0.998x | 0.998x |
| mandel | 1.005x | 1.014x | 1.070x | 1.074x | 1.016x | 1.003x | 1.004x |
| heapsort | 1.022x | 1.036x | 1.016x | 1.013x | 0.997x | 1.004x | 0.999x |
| vm | 0.923x | 0.996x | 1.031x | 1.035x | 1.001x | 0.968x | 1.005x |
| nbody | 0.989x | 1.001x | 1.001x | 0.994x | 0.999x | 1.000x | 1.002x |
| memops | 0.963x | 1.031x | 0.978x | 0.975x | 0.991x | 1.028x | 1.005x |
| simd* | 1.001x | 1.022x | 1.003x | 1.000x | 0.977x | 0.981x | 0.988x |
| hostcall+ | 1.075x | 0.851x | **1.115x** | **1.121x** | 1.004x | 1.011x | 0.997x |
| geomean | 1.000x | 1.007x | 1.015x | 1.014x | 1.003x | 1.004x | 1.002x |

Reruns at best of 31 on the kernels near a line (load 5.44 clang, 4.88
GCC; biron 4%): Mac clang hostcall 1.098x, crc32 1.008x, vm 0.915x,
memops 1.007x; Mac GCC hostcall 1.095x, crc32 1.014x, matmul 0.924x,
heapsort 1.035x; biron matmul **1.105x**, crc32 1.098x, mandel 1.072x,
hostcall **1.113x**, sieve 0.859x. So hostcall sits at 9.5-9.8% on
the Mac (GCC's 0.851x above was its nofuel arm running slow once) and
at 11-12% on biron in all three runs, and biron's matmul is just past
10% in all three.

The slice costs nothing on any setup; GCC's crc32 4.0% and vm 0.968x
on the Mac are noise (one binary against itself). Ratios well under 1
(biron sieve 0.86x, Mac clang vm 0.92x, Mac GCC matmul 0.93x) are code
placement: the nofuel build is a different binary, and its layout
moves some loops by more than fuel costs. That noise works both ways,
so biron's matmul 10.1-10.5% may be partly layout too.

First diagnosis of biron's two failures (not fixed here):

- hostcall (11-12%): as at m4, run()'s host-call exit folds the fuel
  register into `x->fuel` and zeroes it (§7.4), so the first charge
  after every host call misses and goes through refuel (an atomic load
  of `interrupt`, the slice arithmetic, and a second dispatch of the
  charging handler). Without charges none of that runs. At 20,000,000
  calls the 15 ms difference is about 0.75 ns per call on the
  i9-12900, against about 0.5 ns on the M4.
- matmul (10.1-10.5%), crc32 (9.4-9.8%), mandel (7%): x86-64 GCC
  16.2's code for a charged branch (from `x86_64-w64-mingw32-g++ -O2
  -S`, the same compiler as biron's): `movzx eax, WORD PTR 22[rbx]`;
  `mov rdx, rdi`; `sub rdx, rax`; `js refuel`; `mov rdi, rdx`. Fuel
  stays in a register (rdi), but compare-first keeps the difference in
  a second one and copies it back: five instructions per edge, two of
  them moves (FUELPIN, which pins fuel for clang, is not applied to
  GCC). These kernels' inner loops are a few cells long, so a charge
  on every taken back edge and fall-through is a large share of each
  iteration. Why the same charges cost nothing measurable on the M4
  (Mac GCC's matmul is 0.93x) is not established; a guess is the M4's
  wider core absorbing them. A profile on biron would settle it.

### `-O0` against `-O2`, per kernel

Best of 5. Load at the start 3.77 (clang), 4.60 (GCC); biron 2%.

| kernel | clang | GCC | biron GCC |
|---|---:|---:|---:|
| fib | 2.99x | 1.87x | 2.96x |
| sieve | 2.36x | 1.61x | 2.09x |
| matmul | 3.06x | 2.20x | 3.64x |
| crc32 | 3.06x | 2.89x | 3.00x |
| sha256 | 4.31x | 2.31x | 3.56x |
| mandel | 2.37x | 2.01x | 2.97x |
| heapsort | 2.46x | 1.91x | 2.32x |
| vm | 1.82x | 1.89x | 2.32x |
| nbody | 3.65x | 3.13x | 4.01x |
| memops | 1.77x | 1.57x | 1.63x |
| simd* | **9.93x** | **5.28x** | 4.74x |
| hostcall+ | 3.83x | 2.21x | 2.48x |
| geomean | 2.69x | 2.09x | 2.76x |

The simd kernel's diagnosis stands from m4: its v128 helpers stay out
of line at `-O0`, where `-O2` inlines them; on x86-64 GCC the gap is
smaller (biron 4.74x, under the line).

### Load throughput and the verifier's share

`--load`, best of 9 processes, each the mean of loads over about 20 ms;
Mac load 3.50 (clang), 3.46 (GCC); biron 2%.

| functions | bytes | Mac clang ns/byte | Mac GCC ns/byte | biron ns/byte |
|---:|---:|---:|---:|---:|
| 1 | 781 | 7.4 | 7.8 | 9.1 |
| 2 | 1418 | 6.7 | 7.0 | 8.3 |
| 6 | 4869 | 7.4 | 7.5 | 10.0 |
| 20 | 6117 | 7.6 | 7.7 | 10.1 |
| 60 | 31017 | 9.1 | 9.4 | 14.7 |
| 200 | 99650 | 9.9 | 11.0 | 15.1 |
| 600 | 288615 | 10.4 | 11.4 | 14.9 |
| 2000 | 1010122 | 10.6 | 11.6 | 14.7 |
| 6000 | 3025600 | 10.6 | 11.5 | 14.7 |
| 20000 | 10011198 | 10.6 | 11.5 | 14.7 |
| spread, big MB/s | | 1.58x, 94.7 | 1.64x, 87.2 | 1.81x, 67.8 |

`vshare.py --rounds 5` (7 reps each), share = (with - without) / with,
Mac load 3.42 (clang), 3.84 (GCC):

| module | Mac clang | Mac GCC | biron GCC |
|---|---:|---:|---:|
| left-to-right.0 | 20.9% | 24.8% | **30.5%** |
| memory_grow.4 | 16.4% | 19.6% | **25.2%** |
| call_indirect.0 | 16.4% | 20.3% | 24.6% |
| names.2 | 10.7% | 14.2% | 22.3% |
| kernels, range | 7.6-12.4% | 9.7-17.2% | 8.2-15.2% |
| big.wasm (wabt) | 12.3% | 14.6% | 14.3% |
| bigfn.wasm | 11.3% | 11.9% | 11.2% |
| smithbig.wasm (2,591,924 cells) | 12.3%, 4.9 ns/cell | 13.7%, 6.0 | 13.0%, 7.1 |

First diagnosis of biron's verifier failure (not fixed here): it is
the small spec modules, not big. left-to-right.0 is 130 functions of
about 14 cells each, and loads in 42 µs. A `sample` profile of the Mac
GCC build looping on it puts about a quarter of load time in the
verifier: `verify()`'s own code about 19% of samples (mostly two spots
in its per-cell loop), plus `memset` of its per-function scratch,
`vfslots`, `vfnext` and `vfleb` about 5%. The verifier costs 7.2 ns per
cell there on biron against 4.1 on the Mac with clang, while the rest
of the load grows less (29.3 µs against 27.3), so the share rises
with GCC and again on x86. memory_grow.4 (38 functions, 13 µs) is on
the line at 25.2-25.4% in both biron runs.

## M5 round 4 integration (ab9f1ab)

m5 with E16 (VINLINE macros for the hot v128 helpers at `-O0`) merged,
2026-12-07; E18 (AArch64 no-store acc forms) merged and then reverted.
`run.py --reps 5 --target M5`, Mac load average 3.7-4.4 (no fuzz
campaign), biron pinned to logical processor 10. Every checksum
matched. E16 changes only `-O0` builds (the GCC 16 `-O2` swashm.cpp.o
disassembles identically to 61c8dc8's), so handler counts and
tools/dispatch-baselines.txt are unchanged. biron's column was measured
at bf26008 (E16 and E18 merged; neither changes x86-64 `-O2` run()); the
host had dropped off the network when the revert was ready.

| kernel | Mac clang | Mac GCC | biron GCC |
|---|---:|---:|---:|
| fib | 0.46x | 0.48x | 0.39x |
| sieve | 1.08x | 1.09x | 0.97x |
| matmul | 0.78x | 0.80x | 0.53x |
| crc32 | 0.72x | 0.64x | 0.56x |
| sha256 | 0.83x | 0.88x | 0.59x |
| mandel | 1.05x | 1.08x | 0.74x |
| heapsort | 0.66x | 0.70x | 0.84x |
| vm | 1.12x | 1.02x | 1.12x |
| nbody | 1.02x | 1.04x | 0.71x |
| memops | 1.01x | 1.10x | 0.95x |
| hostcall+ | 1.24x | 1.74x | 0.91x |
| geomean | **0.84x** | **0.85x** | **0.71x** |

| Target (§10.2) | Mac clang 23 | Mac GCC 16 |
|---|---|---|
| geomean ≤ 1.0x, none above 1.25x | 0.84x, worst vm 1.12x pass | 0.85x, worst memops 1.10x pass |
| fuel ≤ 3% geomean, ≤ 10% any kernel | -1.7%; hostcall 12.1% (11.8% best of 15) **FAIL** | -1.3%; worst memops 2.7% pass (4.1% best of 15) |
| default slice ≤ 2% | -0.1% pass | 0.4% pass |
| `-O0` within 5x of `-O2` | geomean 2.67x, worst sha256 4.30x; simd 3.33x pass | geomean 2.10x, worst crc32 3.13x; simd 1.69x pass |
| load linear within 2x; MB/s on big | 1.58x, 97.3 MB/s pass | |
| verifier ≤ 25% of load (vshare) | worst 20.2% (memory_copy.96), smithbig 12.1% pass | |

E16 fixes the last `-O0` miss: simd went from 9.94x/5.28x to 3.33x/1.69x.
The clang hostcall fuel cost is pre-existing and marginal (8.5% in round
3 at best of 5): an alternating best-of-25 A/B gave fuel/nofuel 1.082 at
61c8dc8 and 1.092 with E18, so hostcall's per-call charges are the next
fuel item.

E18 was reverted for GCC's fuel cost. It speeds up the GCC nofuel build
more than the fuel build, so `--cost fuel` hostcall read 1.204x (best of
9), 1.109x (best of 25, hostcall/sha256/vm only) and 1.131x (best of 15),
with sha256 at 1.08-1.09x, against 0.99x and 1.01x at 61c8dc8 (best of
25). Alternating A/B of the default (fuel) builds, E18 against 61c8dc8:
clang matmul 0.869, heapsort 0.948, nbody 0.976, others within ±1.2%;
GCC matmul 0.856, heapsort 0.917, hostcall 0.908 (bimodal), but sha256
1.015-1.028 and vm 1.002-1.059 over three A/Bs. Re-admit it after
hostcall's charges are cheaper, and re-check GCC sha256 and vm.

## M5 round 5 integration (c8bc3ab)

m5 with E21 (cheaper per-instruction verifier checks: vfpack in a
compile-time table, no per-function memo; `irformats` in src/defs.cpp
became `constexpr`) merged, 2026-12-07. `run.py --reps 5 --target M5`
on the Mac, load average 2.8-10.3 (fuzz campaign finished; a spike to 22
during clang `--cost fuel`). Every checksum matched. E21 touches only
the verifier: no handler counts changed, tools/dispatch-baselines.txt is
unchanged, and run() is instruction-identical (E21 checked both
compilers), so biron's kernels were not re-timed and its round 4 column
stands.

| kernel | Mac clang | Mac GCC |
|---|---:|---:|
| fib | 0.48x | 0.48x |
| sieve | 1.08x | 1.11x |
| matmul | 0.79x | 0.79x |
| crc32 | 0.64x | 0.68x |
| sha256 | 0.83x | 0.87x |
| mandel | 1.02x | 1.07x |
| heapsort | 0.67x | 0.69x |
| vm | 1.11x | 1.03x |
| nbody | 1.02x | 1.04x |
| memops | 1.02x | 1.10x |
| hostcall+ | 1.25x | 1.58x |
| geomean | **0.84x** | **0.86x** |

| Target (§10.2) | Mac clang 23 | Mac GCC 16 |
|---|---|---|
| geomean ≤ 1.0x, none above 1.25x | 0.84x, worst vm 1.11x pass | 0.86x, worst sieve 1.11x pass |
| fuel ≤ 3% geomean, ≤ 10% any kernel | -1.5%; worst hostcall 9.4% pass | best of 15: 0.8%, worst memops 3.8% pass |
| default slice ≤ 2% | 0.0% pass | 0.3% pass |
| `-O0` within 5x of `-O2` | geomean 2.68x, worst sha256 4.29x; simd 3.31x pass | geomean 2.07x, worst nbody 3.08x; simd 1.78x pass |
| load linear within 2x; MB/s on big | 1.56x, 90.7 MB/s pass | |
| verifier ≤ 25% of load (vshare) | worst 18.9% (left-to-right.0), smithbig 10.5% pass | |

GCC `--cost fuel` at best of 5 (load average 10.4) read crc32 1.118x
FAIL, with hostcall's nofuel time bimodal (0.258 s against 0.152 s
fuel); best of 15 gave crc32 1.012x and the PASS above. E21's own
vshare A/B (in its branch notes) brought biron GCC from a worst of 29.8%
(left-to-right.0, FAIL) to 22.0%, and Mac GCC from 24.9% to 17.7%.
ctest: 3358/3358 clang-release, 3335/3335 gcc-debug (UBSan trap); spec2
52,893/52,893 optimized and `--plain` on both trees.

## M5 gate round 1 (cdcf3e9)

The M5 gate, 2026-12-07, at cdcf3e9 (m5 with E17's harness landed; the
library is the same at 410e963, which adds m4's post-fork fuzz and test
commits). The fuzz campaign had finished; the Mac's load average was
1.1-4.6 (the Ubuntu VM was busy with another project), so the Mac
numbers are close to idle. biron.local (i9-12900, w64devkit GCC 16.2)
was pinned to logical processor 10 with no other pinned process or
`wintime.exe` (run.py's check before and after each session). Every
checksum matched in every run. Logs: the gate's `perf/` directory.

    uv run --no-project python bench/run.py --target M5 --reps 9 [--cxx g++-16]
    ... --reps 15 --cost fuel; --reps 9 --cost slice; --reps 5 --cost O0; --reps 5 --load
    uv run --no-project python bench/vshare.py --rounds 3 [--cxx g++-16]
    ... --host biron.local --pin 10 (the same modes on biron)

swashm / wasm3, best of 9 (Mac: CPU time; biron: wall time of the
pinned process):

| kernel | Mac clang 23 | Mac GCC 16 | biron GCC 16 |
|---|---:|---:|---:|
| fib | 0.45x | 0.47x | 0.40x |
| sieve | 1.08x | 1.11x | 0.97x |
| matmul | 0.78x | 0.81x | 0.53x |
| crc32 | 0.64x | 0.68x | 0.55x |
| sha256 | 0.83x | 0.87x | 0.59x |
| mandel | 1.06x | 1.08x | 0.74x |
| heapsort | 0.66x | 0.70x | 0.84x |
| vm | 1.12x | 1.02x | 1.12x |
| nbody | 1.04x | 1.05x | 0.71x |
| memops | 1.02x | 1.10x | 0.94x |
| hostcall+ | 1.23x | 1.59x | 0.91x |
| simd* (swashm / native) | 17.5x | 21.3x | 31.2x |
| geomean | **0.84x** | **0.86x** | **0.71x** |

| Target (§10.2) | Mac clang 23 | Mac GCC 16 | biron GCC 16 |
|---|---|---|---|
| geomean ≤ 1.0x, none above 1.25x | 0.84x, worst vm 1.12x: pass | 0.86x, worst sieve 1.11x: pass | 0.71x, worst vm 1.12x: pass |
| fuel ≤ 3% geomean (best of 15) | -0.3%: pass | 0.8%: pass | 1.3%, 1.3% (two runs): pass |
| fuel ≤ 10% on any kernel | hostcall 10.6%; 10.5% at best of 31: **FAIL** | worst memops 3.7%: pass | hostcall 10.9%, 11.0%; matmul 10.7%, 10.5%; crc32 9.6%, 9.8%: **FAIL** |
| default slice ≤ 2% (best of 9) | 0.2%: pass | 0.5%: pass | -0.2%: pass |
| `-O0` within 5x of `-O2` (best of 5) | geomean 2.69x, worst sha256 4.19x, simd 3.26x: pass | geomean 2.11x, worst nbody 3.04x, simd 1.72x: pass | geomean 2.75x, worst nbody 4.08x, simd 1.96x: pass |
| load linear within 2x, 781 B to 10 MB | 1.57x: pass | 1.63x: pass | 1.86x: pass |
| ≥ 10 MB/s on big | 103.9 MB/s: pass | 96.6 MB/s: pass | 70.7 MB/s: pass |
| verifier ≤ 25% of load (vshare, 3 rounds) | worst 18.6% (left-to-right.0), smithbig 11.5%: pass | worst 17.6% (left-to-right.0), smithbig 11.1%: pass | worst 22.6% (left-to-right.0), smithbig 10.9%: pass |

Fuel cost per kernel, fuel / `SWASHM_BENCH_NOFUEL`, best of 15:

| kernel | Mac clang | Mac GCC | biron run 1 | biron run 2 |
|---|---:|---:|---:|---:|
| fib | 1.035 | 0.994 | 1.004 | 1.007 |
| sieve | 1.038 | 1.019 | 0.860 | 0.858 |
| matmul | 1.007 | 0.940 | 1.107 | 1.105 |
| crc32 | 1.007 | 1.003 | 1.096 | 1.098 |
| sha256 | 1.019 | 1.013 | 1.008 | 1.009 |
| mandel | 1.035 | 1.019 | 1.069 | 1.068 |
| heapsort | 1.026 | 1.034 | 1.014 | 1.014 |
| vm | 0.927 | 1.020 | 1.034 | 1.034 |
| nbody | 0.991 | 1.006 | 0.991 | 0.991 |
| memops | 0.900 | 1.037 | 0.972 | 0.970 |
| simd* | 1.000 | 1.008 | 1.002 | 1.001 |
| hostcall+ | 1.106 | 0.711 (bimodal nofuel) | 1.109 | 1.110 |
| geomean | 0.997 | 1.008 | 1.013 | 1.013 |

Every M5 target passes on every setup but one: fuel cost on hostcall
(Mac clang, biron) and on matmul (biron), just over the 10% per-kernel
limit. Both were open before the gate: E17's sweep measured biron
hostcall 11.3-12.1% and matmul 10.1-10.5%, and round 4 measured Mac
clang hostcall 11.2-12.1%. E19 (host-call return refill) brought
hostcall to 1-9% but cost biron fib and Mac clang vm 5%; E20 found
biron matmul's cost follows the 16-bit load of the branch cell's cost,
not CHARGE's moves. Neither is merged.

## M5 gate round 2 (8a66895)

The M5 gate, round 2, 2026-12-08, at 8a66895 (round 1's m5, 1e53f04,
plus m5-fix-core-r2: `callhost` folds run()'s fuel register and returns
the next slice, §7.4). The fuzz campaign had finished, and the Mac was
idle (load average 1.1-2.5, every run at niceness 0). biron.local
(i9-12900, w64devkit GCC 16.2) was pinned to logical processor 10 with
no other pinned process or `wintime.exe` (run.py's check before and
after each session). Every checksum matched in every run. Logs: the
gate's `perf/` directory.

    uv run --no-project python bench/run.py --target M5 --reps 9 [--cxx g++-16]
    ... --reps 15 (and 61) --cost fuel; --reps 9 --cost slice; --reps 5 --cost O0; --reps 5 --load
    uv run --no-project python bench/vshare.py --rounds 3 [--cxx g++-16]
    ... --host biron.local --pin 10 (the same modes on biron)

A note on method: zsh starts background jobs at niceness 5 (its
`BG_NICE` option), and round 1's Mac runs, started that way, ran at
niceness 5, where macOS may move a process to an efficiency core. This
round's first Mac pass did too; it was rerun at niceness 0 (`setopt
no_bg_nice`), and only those numbers are below. The verdicts did not
change, but Mac GCC's hostcall in that pass was 1.145x in fuel cost,
the fuel arm never reaching its usual best.

swashm / wasm3, best of 9 (Mac: CPU time; biron: wall time of the
pinned process):

| kernel | Mac clang 23 | Mac GCC 16 | biron GCC 16 |
|---|---:|---:|---:|
| fib | 0.45x | 0.48x | 0.40x |
| sieve | 1.07x | 1.09x | 0.97x |
| matmul | 0.78x | 0.83x | 0.53x |
| crc32 | 0.60x | 0.68x | 0.55x |
| sha256 | 0.82x | 0.88x | 0.58x |
| mandel | 1.02x | 1.07x | 0.74x |
| heapsort | 0.68x | 0.70x | 0.84x |
| vm | 1.07x | 1.03x | 1.12x |
| nbody | 1.01x | 1.04x | 0.71x |
| memops | 1.01x | 1.07x | 0.95x |
| hostcall+ | 1.27x | 1.47x | 0.87x |
| simd* (swashm / native) | 18.1x | 21.1x | 31.4x |
| geomean | **0.82x** | **0.86x** | **0.71x** |

| Target (§10.2) | Mac clang 23 | Mac GCC 16 | biron GCC 16 |
|---|---|---|---|
| geomean ≤ 1.0x, none above 1.25x | 0.82x, worst vm 1.07x: pass | 0.86x, worst sieve 1.09x: pass | 0.71x, worst vm 1.12x: pass |
| fuel ≤ 3% geomean | 1.3% (best of 61): pass | 1.9% (best of 61): pass | 1.0%, 1.0% (best of 15, 31): pass |
| fuel ≤ 10% on any kernel | worst fib 5.5%, hostcall 3.5% (best of 61): pass | worst vm 8.5%, hostcall -5.5% (best of 61): pass | worst crc32 9.4%, 9.8%; hostcall 8.6%, 8.7%: pass |
| default slice ≤ 2% (best of 9) | 0.0%: pass | 0.4%: pass | -0.1%: pass |
| `-O0` within 5x of `-O2` (best of 5) | geomean 2.65x, worst sha256 4.21x, simd 3.29x: pass | geomean 2.11x, worst nbody 3.04x, simd 1.70x: pass | geomean 2.75x, worst nbody 4.09x, simd 1.95x: pass |
| load linear within 2x, 781 B to 10 MB | 1.57x: pass | 1.62x: pass | 1.85x: pass |
| ≥ 10 MB/s on big | 102.1 MB/s: pass | 94.7 MB/s: pass | 71.0 MB/s: pass |
| verifier ≤ 25% of load (vshare, 3 rounds) | worst 18.4% (memory_copy.96), smithbig 11.0%: pass | worst 18.0% (memory_copy.96), smithbig 11.2%: pass | worst 22.5% (left-to-right.0), smithbig 10.9%: pass |

Fuel cost per kernel, fuel / `SWASHM_BENCH_NOFUEL`:

| kernel | Mac clang, best of 61 | Mac GCC, best of 61 | biron, best of 15 | biron, best of 31 |
|---|---:|---:|---:|---:|
| fib | 1.055 | 1.020 | 0.993 | 0.991 |
| sieve | 1.032 | 1.025 | 0.860 | 0.861 |
| matmul | 1.021 | 0.960 | 1.018 | 1.016 |
| crc32 | 1.016 | 1.001 | 1.094 | 1.098 |
| sha256 | 1.025 | 1.016 | 1.031 | 1.030 |
| mandel | 1.036 | 1.026 | 1.065 | 1.065 |
| heapsort | 1.024 | 1.013 | 1.044 | 1.044 |
| vm | 0.940 | 1.085 | 1.034 | 1.034 |
| nbody | 0.990 | 1.008 | 0.977 | 0.973 |
| memops | 0.992 | 1.044 | 1.002 | 1.007 |
| simd* | 1.002 | 0.996 | 1.001 | 1.001 |
| hostcall+ | 1.035 | 0.945 | 1.086 | 1.087 |
| geomean | 1.013 | 1.019 | 1.010 | 1.010 |

The per-kernel fuel limit passes everywhere, but on the Mac with little
margin against run-to-run noise, so the table uses best of 61, the least
noisy form of §10.1's best-of. Single best-of-15 runs at niceness 0
(`--cost fuel`, the full set): clang 3 runs, worst hostcall 1.120x (its
fuel arm's best was 0.123 s, against 0.116-0.118 s in every other run),
hostcall 1.056x and fib 1.043x; GCC 5 runs, worst vm 1.103x, 1.066x,
1.065x, hostcall 1.098x and vm 1.107x. Repeats on the marginal kernels
alone agree with the best-of-61 table: clang hostcall 1.005x, 1.059x,
1.050x (best of 31) and 1.057x (61); GCC vm 1.059x (31), 1.079x, 1.086x,
1.080x (21) and 1.080x (61). Both arms swing: the nofuel arm by more (vm
1.19-1.25 s, hostcall 0.110-0.119 s with clang), whose best moves with
layout, but the fuel arm too (vm 1.29-1.34 s, hostcall 0.116-0.123 s
with clang). The two GCC vm failures paired a slow fuel arm (1.34 s,
against 1.29-1.32 s) with a fast nofuel arm, and clang's hostcall
failure was the fuel arm alone (0.123 s, its nofuel arm a usual 0.110
s). Against round 1 the ratios moved: clang hostcall from 10.5-10.6% to
3.5-5.7%, biron hostcall from 10.9-11.0% to 8.6-8.7%, and biron matmul
from 10.5-10.7% to 1.6-1.8%. Much of that is the nofuel arm rather than
a faster fuel build: clang hostcall's fuel arm is 0.117 s against round
1's 0.118 s while its nofuel arm went from 0.107 s to 0.110-0.117 s, and
biron matmul's fuel build is no faster either (m5-fix-core-r2's report).
biron crc32 is unchanged at 9.4-9.8%. GCC vm's 8.5% is new against round
1 (2.0%, at niceness 5) and likewise comes from the nofuel arm
(1.19-1.25 s, against 1.28 s); its fuel arm (1.29-1.34 s) is round 1's
(1.31 s).

Every M5 target passes on every setup.

## swashm at M5

The gate after the M5 review, 2026-12-08, at ff68029 (round 2's
8a66895 plus the review's eight fix branches; the library changes are
core's `callhostfn` fix and the `calli` field, simd's `VFOP`, and
comments). Every run at niceness 0 (`setopt no_bg_nice`), after every
build, test, matrix and fuzz smoke had finished. The Mac was not idle:
other sessions' builds and a busy Ubuntu VM kept its load average at
2.3-6.9 (each number's load is in its log), against round 2's 1.1-2.5,
and the native kernels themselves ran about 10% slower than in round 2
(vm 0.192 s against 0.170 s), so compare the swashm / native column, not
seconds. biron.local was pinned to logical processor 10, with its CPU
load at 0-4% and no other pinned process or `wintime.exe`. Every
checksum matched in every run. Logs: the review gate's `perf/`
directory.

    uv run --no-project python bench/run.py --target M5 --reps 9 [--cxx g++-16]
    ... --reps 61 --cost fuel; --reps 9 --cost slice; --reps 5 --cost O0; --reps 5 --load
    uv run --no-project python bench/vshare.py --rounds 3 [--cxx g++-16]
    ... --host biron.local --pin 10 (the same modes on biron)

swashm / wasm3, best of 9 (Mac: CPU time; biron: wall time of the
pinned process), and swashm / native:

| kernel | Mac clang 23 | Mac GCC 16 | biron GCC 16 | / native: clang, GCC, biron |
|---|---:|---:|---:|---:|
| fib | 0.45x | 0.47x | 0.40x | 4.88x, 4.98x, 5.10x |
| sieve | 1.09x | 1.11x | 0.97x | 5.47x, 5.49x, 5.59x |
| matmul | 0.79x | 0.83x | 0.53x | 5.64x, 5.78x, 11.16x |
| crc32 | 0.65x | 0.70x | 0.55x | 1.50x, 1.64x, 1.76x |
| sha256 | 0.84x | 0.89x | 0.59x | 10.06x, 10.71x, 9.46x |
| mandel | 1.03x | 1.07x | 0.74x | 3.67x, 4.08x, 2.66x |
| heapsort | 0.66x | 0.68x | 0.84x | 4.79x, 5.02x, 3.93x |
| vm | 1.16x | 1.03x | 1.12x | 8.29x, 7.59x, 6.32x |
| nbody | 1.02x | 1.05x | 0.71x | 10.11x, 10.35x, 9.40x |
| memops | 1.01x | 1.09x | 0.95x | 1.60x, 1.72x, 1.61x |
| hostcall+ | 1.49x | 1.57x | 0.88x | 5.58x, 6.25x, 6.42x |
| simd* | | | | 17.3x, 20.2x, 31.2x |
| geomean | **0.84x** | **0.86x** | **0.71x** | 4.71x, 4.88x, 4.71x |

Clang's vm is 1.16x of wasm3 against round 2's 1.07x, but 8.29x of
native against 8.40x: the machine was slower, not swashm. Clang's
first speed pass (load 4.0-5.4) gave 0.84x, worst vm 1.19x.

| Target (§10.2) | Mac clang 23 | Mac GCC 16 | biron GCC 16 |
|---|---|---|---|
| geomean ≤ 1.0x, none above 1.25x | 0.84x, worst vm 1.16x: pass | 0.86x, worst sieve 1.11x: pass | 0.71x, worst vm 1.12x: pass |
| fuel ≤ 3% geomean (best of 61) | 0.8%: pass | 0.9%: pass | 1.1%: pass |
| fuel ≤ 10% on any kernel (best of 61) | worst hostcall 3.6%: pass (see below) | worst sha256 3.0%: pass | worst crc32 9.9%, hostcall 8.9%: pass |
| default slice ≤ 2% (best of 9) | 0.4%: pass | 0.2%: pass | -0.2%: pass |
| `-O0` within 5x of `-O2` (best of 5) | geomean 2.66x, worst sha256 4.28x, simd 3.32x: pass | geomean 2.08x, worst nbody 3.10x, simd 1.69x: pass | geomean 2.77x, worst nbody 4.09x, simd 1.94x: pass |
| load linear within 2x, 781 B to 10 MB | 1.58x: pass | 1.63x: pass | 1.82x: pass |
| ≥ 10 MB/s on big | 95.9 MB/s: pass | 88.7 MB/s: pass | 68.7 MB/s: pass |
| verifier ≤ 25% of load (vshare, 3 rounds) | worst 19.7% (skip-stack-guard-page.0), smithbig 11.8%: pass | worst 17.0% (left-to-right.0), smithbig 10.1%: pass | worst 22.7% (left-to-right.0), smithbig 11.7%: pass |

Fuel cost per kernel, fuel / `SWASHM_BENCH_NOFUEL`, best of 61:

| kernel | Mac clang, load 5.4-6.9 | Mac clang, load 2.4-3.5 | Mac GCC | biron |
|---|---:|---:|---:|---:|
| fib | 1.048 | 1.030 | 0.986 | 0.990 |
| sieve | 1.023 | 1.025 | 1.023 | 0.863 |
| matmul | 1.029 | 1.027 | 0.988 | 1.020 |
| crc32 | 1.011 | 1.006 | 1.015 | 1.099 |
| sha256 | 1.023 | 1.022 | 1.030 | 1.040 |
| mandel | 1.014 | 1.019 | 1.008 | 1.065 |
| heapsort | 1.019 | 1.023 | 1.026 | 1.041 |
| vm | 0.929 | 0.929 | 0.983 | 1.032 |
| nbody | 0.997 | 0.992 | 1.005 | 0.966 |
| memops | 0.967 | 1.006 | 1.028 | 1.009 |
| simd* | 1.000 | 1.008 | 0.995 | 1.001 |
| hostcall+ | **1.140** | 1.036 | 1.011 | 1.089 |
| geomean | 1.005 | 1.008 | 1.009 | 1.011 |

Clang's first fuel pass ran beside other sessions' compiles (load
average 5.4-6.9) and put hostcall at 1.140x; its arms were 0.126 s and
0.144 s, against 0.112-0.118 s in every quieter run. To tell load from
a regression in core's `callhostfn` change, four alternating rounds of
`--cost fuel --reps 31 hostcall fib` from 63c0979 and ff68029 (load
2.3-3.2) gave hostcall 1.068x, 1.016x, 1.046x, 1.056x before and
1.030x, 1.069x, 1.025x, 1.031x after; the arms moved from 0.110-0.115
s (nofuel) and 0.117-0.120 s (fuel) to 0.116-0.117 s and 0.119-0.124
s, about 3%, inside §10.3's 5%. The rerun at load 2.4-3.5 passes, and
it is the verdict. biron's crc32 is 1.099x at best of 61, against
1.094x and 1.098x in round 2: the thinnest margin of the gate.

## The tailcall kernel (M6)

`bench/kernels/tailcall.c`, design §10.1's "mutual recursion through
`return_call`": the Collatz trajectories of 1 to n, each step a tail
call among four functions of one signature (`step` dispatches to
`even` or `odd`, which tail call `step` again, and at 1 to `next`,
which starts the next trajectory or returns the checksum). Each call is
`musttail` and `noinline`, so built with `-mtail-call` every call in
the module, `run`'s too, is a `return_call`: 529 bytes, 5 functions, 7
`return_call` and no `call`, about 130 tail calls per trajectory, in
one frame that is reused and never grown. Natively the calls are jumps.
`run.py --build-kernels` checks the `.wasm` on wabt's `wasm-interp`
with tail calls enabled (`WABT_TAIL`), every other 3.0 feature off.

Its n, 200000, makes wasm3 (which has tail calls) take about 0.47 s on
the M4, inside the others' range; native takes 0.031 s. The checksum
at n 200000 is 1615704299, and at the smoke n 100 it is 1447884060,
which the `bench/tailcall` CTest checks like every other kernel's
(`swashm_bench_pending` in `bench/CMakeLists.txt` stays empty: on M6's
smith branch, before swashm decoded tail calls, the CTest skipped
through `--skip-internal`'s MALFORMED case instead).

The kernel is marked `tailcall^`. Like `hostcall+` it reports its
swashm / wasm3 ratio but is outside every geomean and the §10.2
targets, which stay over the ten G-perf kernels so that the tables
here remain comparable; it counts for each cost mode's "every kernel".

## swashm at M6

The M6 review gate, 2026-12-09, at 627242d (round 2's library plus the
eleven `m6b-fix-*-r1` merges of the review; `run()` is unchanged but
for whitespace, the new code is load time, resume and 32-bit ARM). Every
Mac run at niceness 0, after every build, test, matrix and fuzz smoke on
the Mac had finished (rat's QEMU matrix ran on its own machine), the
load average 1.2-2.5 (2.30 at the start; each log has its own). Every
checksum matched in every run. Logs: the review gate's `perf/` and
`ab/` directories.

    uv run --no-project python bench/run.py --target M5 --reps 9 [--cxx g++-16]
    ... --reps 61 --cost fuel; --reps 9 --cost slice; --reps 5 --cost O0; --reps 5 --load
    uv run --no-project python bench/vshare.py --rounds 3 [--cxx g++-16]

biron.local did not resolve during this gate or round 2, so its column
is round 1's (2026-12-08, at fe3fe36, pinned to logical processor 10,
its CPU load 1-6%, no other pinned process or `wintime.exe`). Neither
round 2's `TAILHOSTCOPY` (GCC on AArch64 alone) nor the review changed
`run()`'s x86-64 code; biron's G-det and G-perf at the final library are
owed (design §17).

swashm / wasm3, best of 9 (Mac: CPU time; biron: wall time of the
pinned process), and swashm / native:

| kernel | Mac clang 23 | Mac GCC 16 | biron GCC 16 (r1) | / native: clang, GCC, biron |
|---|---:|---:|---:|---:|
| fib | 0.46x | 0.48x | 0.40x | 5.21x, 5.48x, 5.10x |
| sieve | 1.06x | 1.10x | 0.94x | 5.66x, 5.77x, 5.59x |
| matmul | 0.80x | 0.78x | 0.53x | 6.18x, 5.97x, 11.35x |
| crc32 | 0.64x | 0.68x | 0.55x | 1.62x, 1.76x, 1.75x |
| sha256 | 0.83x | 0.85x | 0.59x | 10.40x, 10.68x, 9.75x |
| mandel | 1.02x | 1.07x | 0.74x | 3.96x, 4.07x, 2.76x |
| heapsort | 0.67x | 0.70x | 0.85x | 5.27x, 5.48x, 4.02x |
| vm | 1.10x | 1.01x | 1.11x | 8.38x, 7.89x, 6.37x |
| nbody | 1.03x | 1.04x | 0.70x | 10.59x, 10.77x, 9.30x |
| memops | 1.01x | 1.08x | 0.95x | 1.61x, 1.75x, 1.62x |
| hostcall+ | 1.26x | 1.52x | 0.87x | 5.18x, 6.25x, 6.37x |
| simd* | | | | 18.01x, 21.64x, 31.60x |
| tailcall^ | 0.70x | 0.68x | 0.55x | 10.75x, 10.32x, 9.97x |
| geomean | **0.83x** | **0.85x** | **0.70x** | 4.97x, 5.09x, 4.75x |

tailcall's seconds: clang 0.333, GCC 0.320, biron 0.345 (wasm3 0.473,
0.470, 0.627). Round 2 gave 0.333 s (0.70x) and 0.320 s (0.68x).

| Target (§10.2) | Mac clang 23 | Mac GCC 16 | biron GCC 16 (r1) |
|---|---|---|---|
| geomean ≤ 1.0x, none above 1.25x | 0.83x, worst vm 1.10x: pass | 0.85x, worst sieve 1.10x: pass | 0.70x, worst vm 1.11x: pass |
| fuel ≤ 3% geomean (best of 61) | 1.1%: pass | 0.4%: pass | 1.3%: pass |
| fuel ≤ 10% on any kernel (best of 61) | worst hostcall 4.9%, fib 4.3%: pass | worst memops 4.4%: pass | worst crc32 9.4%, mandel 6.7%: pass |
| default slice ≤ 2% (best of 9) | 0.1%: pass | -1.0%: pass | 0.0%: pass |
| `-O0` within 5x of `-O2` (best of 5) | geomean 2.69x, worst sha256 4.22x: pass | geomean 2.12x, worst crc32 3.06x: pass | geomean 2.77x, worst nbody 4.12x: pass |
| load linear within 2x, 781 B to 10 MB | 1.53x: pass | 1.64x: pass | 1.85x: pass |
| ≥ 10 MB/s on big | 102.0 MB/s: pass | 94.0 MB/s: pass | 68.3 MB/s: pass |
| verifier ≤ 25% of load (vshare, 3 rounds) | worst 20.4% (memory_copy.96), smithbig 10.8%: pass | worst 18.0% (call_indirect.0), smithbig 10.1%: pass | worst 21.2% (left-to-right.0), smithbig 10.0%: pass |

The tailcall kernel in each cost mode (variant / base):

| mode | Mac clang 23 | Mac GCC 16 | biron GCC 16 (r1) |
|---|---:|---:|---:|
| fuel / nofuel, best of 61 | 0.996x | 0.945x | 0.997x |
| default / unlimited slice, best of 9 | 1.022x | 0.991x | 1.009x |
| `-O0` / `-O2`, best of 5 | 2.19x | 1.78x | 2.43x |
| verifier share of load (vshare) | 10.5% | 14.2% | 16.5% |

On the Mac tailcall's fuel arm is no slower than its nofuel arm (GCC
0.322 s with fuel against 0.341 s without, clang 0.322 against 0.323
s): the nofuel arm's best moves with layout, as vm's does (0.948x,
0.994x), so these say only that fuel costs tailcall no more than the
2.0 kernels.

§10.3, swashm only, master 356b950 against m6 from git archives,
alternating, `run.py --only swashm --reps 3`, three rounds, best of
9 (load 1.2-1.7), every 2.0 kernel:

| kernel | clang 23 | GCC 16 |
|---|---:|---:|
| fib | 1.013 | 1.012 |
| sieve | 0.994 | 1.000 |
| matmul | 1.082 | 0.980 |
| crc32 | 0.973 | 0.940 |
| sha256 | 1.000 | 0.965 |
| mandel | 1.000 | 1.000 |
| heapsort | 1.000 | 1.000 |
| vm | 0.990 | 0.965 |
| nbody | 1.012 | 1.000 |
| memops | 0.988 | 1.000 |
| simd* | 1.002 | 1.012 |
| hostcall+ | 0.910 | 0.954 |
| geomean (ten) | 1.005 | 0.986 |

Best of 25 on the marginal kernels (five alternating rounds of 5, load
1.3-3.9): clang crc32 1.000, fib 0.987, hostcall 1.000, matmul 0.995,
vm 0.987; GCC crc32 1.013, fib 1.000, hostcall 0.960, matmul 0.980, vm
0.969. Clang's matmul, then, alone of the 2.0 kernels: m6's best of 3
was 0.211 s in each of the first three rounds against master's
0.195-0.201 s, and 0.194-0.209 s against 0.195-0.202 s in the next
five; 41 more alternating single runs (load 2.0-2.5) gave a best of
0.196 against 0.192 s (1.021x) and medians 0.208 against 0.198 s
(1.051x). Over all 75 runs of each arm the best is 0.194 against
0.192 s (1.010x). Best-of, §10's measure, passes; the median sits at
the line, as the review's A/Bs found (design §17: fuel identical, a
layout shift of `run()`). GCC's hostcall is still bimodal from process
to process: in 30 alternating runs (wall time) m6 had 14 at 0.25 s or
more and a median of 0.20 s, master none and 0.19 s; best 0.14 s
against 0.14 s.

Every M5 target still passes on every Mac setup, and no 2.0 kernel is
more than 5% slower than at M5 by best-of.

## The throw kernel (M10)

`bench/kernels/throw.wat`, design §10.1's "throw/catch and
throw/`catch_ref` loops", hand-written since C has no Wasm exceptions
and assembled by `wasm-tools parse` (337 bytes); `throw.c` computes the
same checksum natively, without throwing. Each round of `run(n)` throws
twice: `$e` from one frame below a `try_table` whose `catch` lands the
payload, on odd rounds only, and `$f` from four frames down to a
`catch_ref`, which makes an exception object that every 16th round
rethrows with `throw_ref` and the rest drop, for the heap to collect.
`run.py --build-kernels` checks it with `wasm-tools validate`: 2.0 plus
exceptions, and not 2.0 alone. Neither wasm3 nor wabt runs exceptions,
so it runs on swashm and natively only.

The checksum at n 1000000 is 289610752, and at the smoke n 1000 it is
2587413856, which the `bench/throw` CTest checks like every other
kernel's. Until master has exceptions, `--cost master` leaves it out:
master's build skips it (`--skip-internal`, a MALFORMED load), its row
reads n/a and no verdict covers it.

The kernel is marked `throw!`: outside every geomean and the §10.2
targets, like `simd*`, and counted in each cost mode's "every kernel".
Its seconds, timed by hand in M10's gate rounds before it joined
`run.py`'s set (design §17, best of the round's runs; no wasm3 column):

| kernel | n | Mac clang 23 | Mac GCC 16 |
|---|---:|---:|---:|
| throw! | 1000000 | 0.066-0.069 s | 0.068-0.074 s |
| throw! | 3000000 | 0.197-0.203 s | 0.208-0.220 s |

## The simdmix kernel (after 0.5.0)

`bench/kernels/simdmix.c` is SIMD as programs write it by hand, with
clang's `wasm_simd128.h`, for ops that the `simd` kernel lacks:
`i8x16.add_sat_s` and `sub_sat_s`, `f32x4.min`, `max`, `nearest` and
`floor`, `i32x4.trunc_sat_f32x4_s` and `i16x8.narrow_i32x4_s`; and for
splats and `replace_lane`, which `simd` has outside its innermost loops
only. A round is 64 vectors of a video deblocking filter, 512 floats to
bytes, 64 points through a matrix and 128 values of noise, a quarter of
the time each, about. It is 2,390 bytes of 2.0 SIMD, never relaxed.
Natively GNU C vectors stand in for the intrinsics, in 0.06 s at n 100000
on the M4, so that n makes it as long as the other kernels.

The checksum is 1370402259 at n 100000 and 1465119594 at the smoke n 4,
from clang 23, GCC 16 and Apple clang for x86-64 (under Rosetta), and
from wabt's `wasm-interp` at the smoke n; ASan and UBSan are clean
natively. Like `simd*` it has no wasm3 time and stays out of the geomeans
and the targets, but counts for each cost mode's "every kernel".

It came with the v128 helpers that take whole vectors (design §7.9). Its
seconds under the helpers before (9253d8dd) and after, best of 5, are
rough: on the Mac others kept the load average at 92 to 127, and biron,
pinned to a P-core, was at 2%:

| kernel | n | Mac clang 23 | Mac GCC 16 | biron GCC 16 | the same, `-msse4.1` |
|---|---:|---:|---:|---:|---:|
| simdmix* | 100000 | 3.09 → 0.48 | 1.51 → 0.50 | 1.88 → 1.05 | 1.84 → 0.72 |

Its `-O0` time is within §10.2's 5x of `-O2`: 4.13x with clang 23 and
1.49x with GCC 16 on the Mac (best of 7, load average 57 to 67), 3.78x
on biron. As calls, its ops' helpers made that 7.7x, 4.05x and 3.90x;
design §7.7 has the inline forms. `simd*` was over the limit with clang,
5.6x in the same runs and at 9253d8dd too, until the debug probe's atomic
load left `run()`: since then `simd*` takes 3.3x there and `simdmix*`
3.1x (best of 7).


## Byte lookups on x86 (after 0.5.0)

`i8x16.swizzle` and `i8x16.shuffle` are `pshufb` where the compiler may
use SSSE3 (design §7.9): with `-mssse3` or `-march=x86-64-v2`, and on Macs
by default. A default x86-64 build for Linux or Windows keeps the loops
over 16 bytes, so it gains nothing: its times are those before the arrow
at `-mssse3`, to 1%. On biron, pinned to a P-core at 4.97 GHz and
otherwise idle, best of 21, in cycles: an instruction with its dispatch,
in a chain of 16, and 16 bytes of a hex encoder, which has two of each. A
`v128.xor` in such a chain takes 7. `simd*` is in milliseconds at n 1000:

| build | swizzle | shuffle | hex | simd* |
|---|---:|---:|---:|---:|
| GCC 16 `-mssse3` | 44 → 7 | 41 → 8 | 180 → 51 | 312 → 232 |
| GCC 16 `-march=x86-64-v2` | 44 → 7 | 41 → 8 | 180 → 54 | 307 → 226 |
| clang 23 `-mssse3` | 317 → 7 | 26 → 8 | 687 → 49 | 332 → 271 |
| clang 23 `-march=x86-64-v2` | 317 → 7 | 26 → 8 | 681 → 56 | 210 → 155 |

`simdmix*` has no such instruction and stays the same.

**Without SSSE3 (after 0.6.0).** Both ops have been one vector expression
of 16 lookups since (`pick`). The helpers alone, called in a chain, on
biron, pinned to a P-core, best of 7, in cycles; the old ones' times are
those before the arrows above:

| build | swizzle | shuffle |
|---|---:|---:|
| GCC 16 x86-64 | 44 → 33 | 41 → 30 |
| clang 23 x86-64 | 317 → 32 | 27 → 27 |
| GCC 16 i686 | 42 → 33 | 40 → 33 |

Eight-byte halves built by shifts take 34 and 30 with GCC and 27 and 24
with clang, but 87 and 86 on i686.


## The selfload kernel (after 0.5.0)

`bench/kernels/selfload.cpp` is swashm itself, all of it, built for wasm32
without SIMD: 441,324 bytes, 420 functions with 335 KB of code. It loads
`wasi/tests/files.wasm`, embedded in it, `n` times: decodes, validates,
translates, verifies and links 127 functions in 50 KB, a C program with
wasi-libc from clang -O2, like what a host loads in practice.

The other kernels are small loops, this is a large program with a flat
profile. A load is 10.2 million dispatches, 14.6% of them `I32LOAD`, 9.5%
`CONST32` and 5.2% `COPY`, and no pair of ops is above 3.0%. What it loads
hardly matters: with a Rust program (0.1 MB) or a Go one (2.5 MB) in place
of `files.wasm`, no op's share changes by more than 0.4 points, so the
small module, which keeps the file at 0.4 MB, stands for large ones.

The checksum is 3075991844 at n 20 and 949250229 at the smoke n 1, from
clang 23, GCC 16 and Apple clang natively, where ASan and UBSan are clean,
and from wabt's `wasm-interp` (smoke n), wasmtime and wasm3. `selfload.wasm`
is `src/` at fc3208be and needn't follow it. A new one, by `run.py
--build-kernels selfload`, has another checksum if the translator's output
has changed since, and needs a new row here.

Its seconds, best of 9 (7 on biron). They are rough on the Mac, where others
kept the load average at 30 to 42; biron, pinned to a P-core, was at 2%:

| kernel | n | | native | wasm3 | swashm | swashm / wasm3 | swashm / native |
|---|---:|---|---:|---:|---:|---:|---:|
| selfload~ | 20 | Mac clang 23 | 0.017 | 0.403 | 0.321 | 0.80x | 18.5x |
| selfload~ | 20 | Mac GCC 16 | 0.018 | 0.401 | 0.337 | 0.84x | 19.0x |
| selfload~ | 20 | biron GCC 16 | 0.020 | 0.458 | 0.359 | 0.78x | 17.8x |

Like `hostcall+` it stays out of the geomeans and the targets, but counts
for each cost mode's "every kernel".
