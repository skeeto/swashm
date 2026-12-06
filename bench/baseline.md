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
