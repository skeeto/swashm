# swashm architecture proposal: performance first

This proposal designs swashm around what makes an interpreter fast. It looks
hardest at the IR, dispatch, register use, fused instructions, fuel, bounds
checks, calls and cache footprint, and it backs each choice with a
measurement. Safety is never traded away: every fast path below stays
airtight against hostile modules.

It builds on the research in this directory (`interpreters.md`,
`execution.md`, `binary-validation.md`, `simd.md`, `testing.md`) and on the
orchestrator's decisions. Where it disagrees with either, it says so in §0.2.

All new experiments were run for this proposal. Their sources are in the
scratchpad (`perf/big.cpp`, `perf/gen.py`, `pairs/pairs.py`,
`static/static.py`, `fp/*.cpp`) and are summarized in §0.3. Code
sketches follow the house style: C++20 as "C with a few templates",
arenas, `static` everything, `0` and `1`, aligned columns.

## Contents

- 0. Decisions, flags, measurements
- 1. Source layout and build
- 2. Public API: `swashm.h`
- 3. Memory management
- 4. Internal data structures
- 5. Decoder and validator
- 6. Translator and IR
- 7. Interpreter
- 8. Instantiation
- 9. Testing
- 10. Performance plan
- 11. Wasm 3.0 roadmap and GC
- 12. Milestones and work split
- 13. Risks

## 0. Decisions, flags, measurements

### 0.1 The decisions

1. **Dispatch.** Direct-threaded computed goto inside one interpreter
   function. Instructions are 16 bytes; the first 4 bytes are a signed
   offset from an anchor label to the handler ("CG4"). The same code runs on
   every GCC/Clang target: PowerPC, MIPS, `-fPIC`, i686 and `-O0` included.
   There is no trampoline fallback and no `musttail` dependency.
2. **Hot state lives in locals, which become registers:** `ip`, `fp`,
   `inst`, `mem`, `memsize`, `fuel`, `stackend`. This is free with computed
   goto and impossible with 4-argument `musttail` handlers on Win64 and i386.
3. **IR.** A register IR over 8-byte slots with u16 operands, where slot =
   stack depth. `local.get` emits nothing (an alias); `local.set` and
   `local.tee` retarget the producer. Every binary op has an immediate form
   (32-bit for integers, 64-bit for floats), so there is no constant pool.
   Compares fuse with branches, and address arithmetic fuses into loads and
   stores. Modeled on traces of the benchmark kernels, this gives **0.46 IR
   dispatches per executed Wasm instruction** (§0.3.6).
4. **Fuel is always on and costs nothing measurable.** It is never a
   separate instruction: charges ride on control transfers that exist
   anyway (taken branches, `br_table` entries, calls). Each region is
   prepaid on entry; a taken conditional edge applies one signed delta, and
   the stop is deterministic, before the region. Measured: within noise on
   the M4 (both compilers) and on an Alder Lake P-core.
5. **Calls.** `call` is fused with function entry: one stack check, the
   fuel charge, local zeroing, and a 3-slot frame record kept *inside the
   callee frame*, so there is no second stack and no second limit check.
   Tail calls reuse the frame; 10^6-deep tail recursion runs in constant
   space.
6. **Memory.** An explicit bounds check (one add, one compare, one branch)
   against a size held in a register. No guard pages, signals or
   `mprotect`. Capacity starts at the initial size (plus an optional
   reserve). Growth beyond capacity reallocates from the instance's arena by
   doubling, so the base rarely moves; the interpreter reloads it after
   `memory.grow`, host calls and instance switches, which cost one load
   each.
7. **Objects.** A `SwModule` is immutable after load, holds the translated
   code for all its instances, and can be shared across threads. A
   `SwExec` is an execution context: value stack, fuel, trap state, its
   instances, an exec-level type intern table, and later the 3.0 heap. An
   instance belongs to exactly one exec. There is no global state.
8. **Type identity across modules.** Function types are interned per exec at
   instantiation. `call_indirect` and import matching then compare
   pointers, including cross-module and (3.0) recursive types. This avoids
   both runtime structural compares and a global registry.
9. **Errors and OOM.** The first error stops the load. It carries a kind,
   the byte offset and a static message worded like the reference
   interpreter. There is no `longjmp` and no `exit`. Allocation happens at a
   few phase boundaries (§3.2), each with one check. Execution never
   allocates, except memory/table growth (failure returns -1, as the spec
   allows) and 3.0 exception objects (a collected exec heap, §11.5).
10. **Build.** One unity translation unit (`swashm.cpp`) behind a CMake
    target `swashm` that works with FetchContent. Tests, fuzzers and
    benchmarks build only when swashm is the top-level project. The source
    defends itself against the embedder's flags:
    - in-source `fp-contract` pragmas (push/pop);
    - `#error` on `-ffast-math`, on x87 math, and on GCC without
      `-fno-math-errno`;
    - software sqrt and rounding on targets without the instructions;
    - a CTest that fails if the library references any symbol beyond
      `memcpy`/`memmove`/`memset` and libgcc helpers.
11. **Testing.**
    - The spec runner works from wast2json output.
    - An in-project "smith" generator produces valid modules.
    - Fuzzers: a load fuzzer, an execution fuzzer that checks fuel and
      resume equivalence, and a differential fuzzer against wasm3 and
      wabt's interpreter.
    - Host matrix: macOS arm64, Linux aarch64, ppc32 big-endian under QEMU,
      Windows x86-64, ARM64 and i686.
12. **Milestones** M0 to M8, each with an objective gate, and GC as a
    deferred M9. The file split gives each work package files no other
    package edits (§12).
13. **3.0 exceptions cost nothing until thrown.** `try_table` emits no
    code; a throw searches catch tables read-only, charges fuel for the
    work, and only then transfers. Exception objects exist only for
    `catch_ref`/`catch_all_ref`. They live in a bounded exec heap with a
    precise, non-moving collector, and GC later reuses that heap (§11).

### 0.2 Flags on the orchestrator's decisions and the research

| Topic | Decision given | This proposal |
|---|---|---|
| Frame-record cap | slot/byte limits plus a frame-record cap plus a host-reentry cap | **The frame-record cap is redundant and is dropped.** Records live in frames, so every frame costs at least 3 slots, and the slot limit already bounds depth deterministically: 131,072 slots (1 MiB) allow at most 43,690 frames. If a depth limit independent of frame size is ever wanted, add a counter in `ex` (one increment per call, one decrement per return). Byte/slot limit and reentry cap are kept. |
| Fuel | always on, or a load-time option? | **Always on**, because folding makes it free (§0.3.3). One translation, one handler set, and no "metered vs unmetered" module flavors to test. Unmetered means fuel = `INT64_MAX`. |
| `-fno-math-errno` mandatory | | GCC cannot honor it from source: `#pragma GCC optimize("no-math-errno")` still left the `sqrt` libcall in place (measured). So swashm `#error`s on GCC unless `__NO_MATH_ERRNO__` is defined. With clang, `__builtin_elementwise_sqrt` emits `fsqrt`/`sqrtsd` even with `-fmath-errno` at `-O0`, so clang needs no flag. |
| `-ffp-contract=off` mandatory | | CMake sets it. The source also brackets itself with `#pragma GCC push_options` + `optimize("fp-contract=off")` (GCC) and `#pragma float_control(push)` + `#pragma clang fp contract(off)` (clang). That protects unity-build embedders in every default mode (measured: no `fmadd` under clang's default `on` or GCC's default `fast`). The one hole: clang with an explicit `-ffp-contract=fast` ignores pragmas. `float_exprs.wast` and a unit canary catch it. |
| No libm calls ever | | Generic ppc32 GCC (the big-endian test host) has **no** `fsqrt`, `frim` or `friz`: `__builtin_sqrt`/`floor`/`trunc` become libm calls (measured). So sqrt is in software (correctly rounded, integer) unless a per-target macro says the instruction exists (`__aarch64__`, `__SSE2_MATH__`, `_ARCH_PPCSQ`, ...). Rounding is integer everywhere except where an instruction is known. A link test enforces it. |
| Dispatch | musttail is unportable; computed goto fast; one mechanism preferred | **Computed goto only.** It ties or beats musttail everywhere measured. clang has one trap, the merging of dispatch blocks; the fix is two `-mllvm` flags plus a CTest that counts indirect branches (§0.3.2, §1.4). |
| Memory base never moves (research §3.11) | | **Capacity grows by reallocation instead of reserving the maximum.** The suite instantiates up to 402 modules per file, and `memory.wast` and `table.wast` require that declaring a 4 GiB maximum allocate nothing. Reserving maxima would need terabytes of address space and cannot work on 32-bit hosts. A moved base costs one reload at the points that already reload `memsize` (§3.3). |
| Fuel stop location | deterministic | Deterministic **for a given swashm version**. Region boundaries are IR boundaries, and the IR may change between versions (for example when a branch is elided). Total consumption is exact: it equals the summed Wasm costs of executed instructions, except prepaid remainders lost to traps and exceptions. |

### 0.3 Measurements

#### 0.3.1 Harness

`perf/big.cpp` is an interpreter skeleton at realistic scale. It has 575
handlers: 15 core handlers plus 560 generated by `gen.py`, cycling through
8 realistic kinds:

- integer division with trap checks;
- f64 arithmetic through bit casts;
- a 128-bit vector op from slot pairs;
- an out-of-line slow-path call with state sync/reload;
- narrow sign-extending loads with bounds checks;
- table access;
- 64-bit rotate plus popcount;
- float→int with NaN/range traps.

So register allocation and code layout resemble a full Wasm interpreter.
The same handler source compiles three ways:

- `CG8`: computed goto, 8-byte label address at +0;
- `CG4`: computed goto, 4-byte offset from an anchor at +0, 12-byte payload;
- `MT`: `musttail` functions, `(ip, fp, mem, ctx)`, 8-byte function
  pointer.

`FUEL` charges on taken back-edges and calls, as the real design does.

The five programs measure ns per IR instruction:

| Program | Body |
|---|---|
| alu | mul, add, shr, xor, add-imm, fused branch |
| mem | and, shl, load32, add, store32, add-imm, fused branch |
| call | add-imm, call, add, add-imm, fused branch; callee: add-imm, ret |
| chain | 8 *dependent* adds through one slot, plus latch |
| indep | 8 independent adds, plus latch |

#### 0.3.2 Dispatch: M4 Max, ns per instruction, `-O2 -ffp-contract=off`

| | alu | mem | call | chain | indep |
|---|---|---|---|---|---|
| clang 23 CG8 | 0.491 | 0.496 | 0.585 | 1.002 | 0.496 |
| clang 23 CG4 | **0.481** | **0.480** | 0.592 | **0.961** | 0.533 |
| clang 23 MT | 0.516 | 0.553 | **1.183** | 1.090 | 0.562 |
| GCC 16 CG8 | 0.505 | 0.511 | 0.700 | 0.824 | 0.510 |
| GCC 16 CG4 | **0.487** | **0.481** | 0.555 | **0.774** | 0.517 |
| GCC 16 MT | 0.497 | 0.534 | **0.537** | 0.817 | 0.533 |

Alder Lake P-core (i9-12900, `biron`, GCC 16 w64devkit, pinned with
`start /affinity 4`, fuel on):

| | alu | mem | call | chain | indep |
|---|---|---|---|---|---|
| CG4 | 0.615 | 0.555 | 0.505 | 1.30 | 0.532 |
| MT | 0.592 | 0.591 | 0.491 | 1.30 | 0.523 |
| CG4 on an E-core (affinity 0x10000) | 1.035 | 1.234 | 2.696 | 3.68 | 3.73 |

Readings:

- **CG4 ties or beats everything,** and it is the smallest handler
  reference. MT ties on GCC and on x86. On clang/M4, MT calls cost 2x
  (1.18 vs 0.59) for reasons not yet understood (§13).
- **Clang merges computed-goto dispatch.** With fuel charges in the
  handlers, clang 23 produced 16 indirect branches for 575 handlers, and
  CG4 alu went from 0.48 to 0.93 ns. Adding
  `-mllvm -tail-dup-pred-size=1000 -mllvm -tail-dup-succ-size=1000`
  restores 575 indirect branches and full speed. GCC always replicates.
  Hence the CMake flag check and the replication CTest (§1.4).
- **Hybrid CPUs:** unpinned runs on the i9 swung from 0.5 to 5 ns as
  Windows moved the thread between P- and E-cores. The benchmark harness
  pins to a P-core and says so in its output.
- **Dependent chains** through a slot cost about 2x a dispatch-bound op:
  0.94-1.0 (M4 clang), 0.77-0.82 (M4 GCC), 1.30 (i9). That is
  store-to-load forwarding latency, about 4.5 cycles on the M4 and 6.5 on
  Golden Cove. A superinstruction that keeps an intermediate in a register
  saves a dispatch **and** a forwarding round trip, so fusions are ranked
  by dependence as well as frequency (§6.9).

#### 0.3.3 Fuel folded into control flow

Clang with the tail-dup flags, two runs each:

| | alu | mem | call | chain | indep |
|---|---|---|---|---|---|
| CG4, no fuel | 0.490/0.484 | 0.500/0.475 | 0.646/0.618 | 0.967/0.938 | 0.523/0.497 |
| CG4, fuel | 0.492/0.496 | 0.486/0.491 | 0.581/0.597 | 0.948/0.938 | 0.509/0.505 |

GCC CG4 with and without fuel was within run-to-run noise (0-10% either
way). In clang's output, a taken back-edge with fuel adds `ldrsw; subs;
b.mi` (load the delta, subtract, branch if negative). The counter stays in
a register (x23); the ADD handler is 11 instructions.

The research measured an unfolded charge in `ctx` at "about free" (F3,
`interpreters.md` §3.13); folding removes even the extra dispatch per
region.

#### 0.3.4 Debug builds

ns per instruction with fuel. "AI" means the operand accessors are marked
`always_inline`.

| | alu | call | chain |
|---|---|---|---|
| clang -O0 CG4 | 3.96 | 4.12 | 5.27 |
| clang -O0 CG4 AI | 3.21 | 3.75 | 3.06 |
| clang -O0 MT AI | 4.16 | 4.29 | 3.71 |
| GCC -O0 CG4 AI | 3.00 | 2.87 | 2.67 |
| GCC -O0 MT AI | 1.62 | 1.85 | 1.61 |
| clang -Og CG4 | 0.75 | 0.62 | 1.52 |
| GCC -Og CG4 | 0.555 | 0.584 | 0.614 |

- `-O0` is 5-7x slower than `-O2`, and correct with both methods. The
  spec suite needs about 10^7 instructions, so that is seconds.
- Operand accessors must be `always_inline` (or macros): that alone is
  1.2-1.7x at clang `-O0`.
- `-Og` is near `-O2`.
- Native stack per interpreter activation:
  - clang `-O0`: 26.9 KiB (every handler's locals get their own slot);
  - GCC `-O2`: 352 bytes.

  This sets the default host-reentry cap (32) and its documentation (§7.9).

#### 0.3.5 Portability of the dispatch

CG4 ran correctly on ppc32 big-endian, static, under QEMU. Builds:
`powerpc-linux-gnu-g++` 15 at `-O0` and `-O2`, each with and without
`-fPIC`. All checksums matched native aarch64. Those are exactly the
configurations where `musttail` fails (`interpreters.md` §3.5).

#### 0.3.6 What the translation rules buy (dynamic model)

Method: `pairs/pairs.py` traced the 10 benchmark kernels with
`wasm-interp --trace` (first 3M instructions each). It then counted the
dispatches swashm's rules would leave:

- `local.get` → 0;
- an integer `const` consumed by a binary op → 0;
- `local.set`/`local.tee` after a producer → 0;
- a compare consumed by `br_if`/`if` → 0;
- everything else → 1.

| kernel | fib | sieve | matmul | crc32 | sha256 | mandel | heapsort | vm | nbody | memops |
|---|---|---|---|---|---|---|---|---|---|---|
| IR per Wasm | 0.44 | 0.46 | 0.50 | 0.46 | 0.48 | 0.45 | 0.41 | 0.53 | 0.50 | 0.41 |

Geometric mean: **0.463**.

Dynamic mix:

| Instruction | Share |
|---|---|
| `local.get` | 25.0% |
| `i32.const` | 17.8% |
| `i32.add` | 10.6% |
| `local.tee` | 9.3% |
| `local.set` | 3.1% |

Top pairs, after removing `local.get`/`const`:

| Pair | Share | Handled by |
|---|---|---|
| `xor → tee` | 7.0% | retargeting |
| `add → tee` | 6.5% | retargeting |
| `lt_u → br_unless` | 2.1% | compare+branch fusion |
| `add → f64.load` | 2.5% | address fusion (§6.9) |
| `add → store8` | 2.0% | address fusion (§6.9) |
| `shl → xor`, `shr_u → xor` | | none; kernel-specific (sha256, crc32) |

#### 0.3.7 Static IR size and handler code size

`static/static.py` applies the same rules to the kernels' *static* code
(`wasm-objdump -d`), at 16 bytes per IR instruction plus 8 per `br_table`
entry:

| kernel | crc32 | fib | heapsort | mandel | matmul | memops | nbody | sha256 | sieve | vm |
|---|---|---|---|---|---|---|---|---|---|---|
| IR per Wasm instruction | 0.41 | 0.31 | 0.38 | 0.40 | 0.42 | 0.39 | 0.67 | 0.42 | 0.34 | 0.42 |
| IR bytes per code byte | 3.01 | 2.35 | 2.77 | 2.58 | 3.19 | 2.80 | 3.19 | 3.32 | 2.54 | 3.55 |

Geometric means: 0.41 IR instructions per Wasm instruction and **2.9 IR
bytes per code-section byte**.

The `run()` function of the 575-handler skeleton on aarch64 at `-O2`
measures:

- 35.5 KB with GCC 16;
- 40.8 KB with clang 23 and the tail-dup flags;
- 28.7 KB with clang 23 without them, the merged and 2x slower form.

That is 62-71 bytes per handler (§10.4).

## 1. Source layout and build

### 1.1 Files

```
CMakeLists.txt
swashm.h              public C API (§2); C99 and C++ compatible
swashm.cpp            unity root: the whole library is this one translation unit
src/base.cpp          guarded base block: types, assert, countof, placement new, Arena
src/util.cpp          make<T>, Str, Map (hash trie), Buf, bit helpers (load16/32/64 LE)
src/num.cpp           numerics: div/rem checks, trunc ranges, rounding, sqrt, min/max, conversions
src/simd.cpp          v128 types and lane helpers, big-endian lane swaps, relaxed-SIMD choices
src/types.cpp         every cross-package struct and enum (a contract file, §12.2); ValType,
                      FuncType, sequence interning, exec-level canonical types
src/read.cpp          byte reader, LEB128, limits, first-error recording
src/module.cpp        section decoders, constant expressions, export map, SwModule
src/valid.cpp         opcode table, operand and control stacks, typing rules
src/xlat.cpp          translator: virtual stack, aliases, retargeting, fusion peephole
src/emit.cpp          IR encoder: one function per format, labels, patch lists, fuel regions
src/ops.inc           X(name, format) list of every IR opcode
src/interp.cpp        run(): dispatch skeleton, shared slow paths (trap, fuel, host call)
src/h_ctl.inc         handlers: branches, br_table, calls, returns, fuel, unreachable
src/h_int.inc         handlers: i32, i64
src/h_float.inc       handlers: f32, f64, conversions
src/h_mem.inc         handlers: loads, stores, bulk memory, memory.size/grow
src/h_ref.inc         handlers: globals, tables, references
src/h_simd.inc        handlers: v128
src/inst.cpp          externs, exec, instantiation, linking
src/api.cpp           the C API entry points (thin wrappers)
src/end.inc           #undef every internal macro, pop pragmas and saved macros
test/unit.cpp         unit-test driver; includes swashm.cpp, so tests reach internals
test/unit/*.inc       unit tests, one file per work package (§12.2)
test/spec.cpp         spec runner: JSON reader, spectest module, commands (§9.2)
test/clink.c          pure C consumer, linked with the C driver
test/unityhost.cpp    includes swashm.cpp into a host TU with its own base block
test/symbols.cmake    fails if the library references a forbidden symbol
test/dispatch.cmake   fails if the interpreter has fewer indirect branches than handlers
test/wast2json.cmake  converts .wast, or writes a stub JSON that the runner skips
test/remote.sh        build and run the tests on a remote host (§9.6)
fuzz/smith.cpp        generator: bytes -> valid module (§9.4)
fuzz/load.cpp         libFuzzer/AFL++ target: load, then instantiate and run with fuel
fuzz/exec.cpp         smith-driven execution with invariants (fuel, resume, determinism)
fuzz/diff.cpp         differential against wasm3 (in process) and wabt's interpreter
fuzz/corpus/          minimized seed corpora
bench/bench.cpp       in-process benchmark harness (§10)
bench/native.c        the same kernels compiled natively, for ratios
bench/compare.py      runs native, wasm3 and swashm; prints the ratio table
bench/kernels/        research kernels plus new ones (call_indirect, SIMD, host calls)
```

**Why this split.** Each file has one owner during parallel work (§12.2).
The handler `.inc` files are separate so that numeric, memory, SIMD and
control work never collide. `ops.inc` is the single contract between the
translator and the interpreter. `num.cpp` and `simd.cpp` are pure functions,
shared by the handlers and the unit tests.

### 1.2 Unity shape

```cpp
// swashm: WebAssembly interpreter, unity build root
// This is free and unencumbered software released into the public domain.
#include "swashm.h"

#if defined(__FAST_MATH__)
#  error "swashm: -ffast-math breaks Wasm floating point"
#endif
#if defined(__i386__) && !defined(__SSE2_MATH__)
#  error "swashm: i686 needs -msse2 -mfpmath=sse (x87 changes results and NaN bits)"
#endif
#if !defined(__clang__) && !defined(__NO_MATH_ERRNO__)
#  error "swashm: GCC needs -fno-math-errno (else sqrt becomes a libm call)"
#endif
#if __clang__
#  pragma float_control(push)
#  pragma clang fp contract(off)
#else
#  pragma GCC push_options
#  pragma GCC optimize("fp-contract=off")
#endif
#pragma push_macro("assert")
#pragma push_macro("countof")
#undef assert
#undef countof

#ifndef SWASHM_HOSTBASE
#  include "src/base.cpp"
#endif
#include "src/util.cpp"
#include "src/num.cpp"
#include "src/simd.cpp"
#include "src/types.cpp"
#include "src/read.cpp"
#include "src/module.cpp"
#include "src/valid.cpp"
#include "src/emit.cpp"
#include "src/xlat.cpp"
#include "src/interp.cpp"
#include "src/inst.cpp"
#include "src/api.cpp"
#include "src/end.inc"        // #undefs, pop_macro, pop pragmas
```

**Inclusion into another unity build:**

```cpp
#define SWASHM_STATIC      // optional: every sw_* function gets internal linkage
#define SWASHM_HOSTBASE    // optional: the host's base block is already defined
#include "swashm/swashm.cpp"
```

- **Prefixing.** Public names are `sw_*` (functions), `Sw*` (types) and
  `SW_*` (constants and macros). Internal structs that mirror public objects
  *are* the public types (`struct SwModule {...}`), so they are prefixed for
  free.
- **Internal names.** Internal helpers and internal-only types stay short
  (`make`, `FuncCode`, `Ctl`), per the house convention. `unityhost.cpp`
  includes the library after a typical skeeto base block plus `Str`, `Map`,
  `Buf` and `upsert`, to catch collisions.
- **Base block guard.** `SWASHM_HOSTBASE` skips swashm's copy of the base
  block. The host promises the same base-block typedefs, `assert`,
  `countof`, the placement `operator new` template and a layout-compatible
  `Arena {char *beg, *end}`.
- **Allocation stays separate from the host's.** The library's allocators
  are not in the guarded block, because their failure semantics differ
  (§3.2). They are `make<T>`/`makebytes`, which return 0, so they never
  clash with a host `alloc` that calls `os_oom`.
- **Macros.** `end.inc` `#undef`s every macro the library defines (`OP`,
  `NEXT`, `A`, `B`, ...) and pops `assert`/`countof`. The host's code after
  the include sees its own definitions again.
- **Flags the host must keep.** Enforced by `#error`:
  - no `-ffast-math`;
  - SSE math on i686;
  - `-fno-math-errno` on GCC.

  Recommended: clang's tail-dup flags. They affect speed only.

### 1.3 CMake

```cmake
cmake_minimum_required(VERSION 3.21)        # PROJECT_IS_TOP_LEVEL
project(swashm VERSION 0.1 LANGUAGES C CXX)

include(CheckCXXCompilerFlag)

add_library(swashm swashm.cpp)               # STATIC by default; SHARED via BUILD_SHARED_LIBS
add_library(swashm::swashm ALIAS swashm)
target_include_directories(swashm PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}> $<INSTALL_INTERFACE:include>)
target_compile_features(swashm PRIVATE cxx_std_20)
set_target_properties(swashm PROPERTIES
  CXX_EXTENSIONS OFF CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)

# No C++ runtime, no libc beyond memcpy/memmove/memset, Wasm-exact floats.
target_compile_options(swashm PRIVATE
  -fno-exceptions -fno-rtti -fno-threadsafe-statics -fno-asynchronous-unwind-tables
  -fno-stack-protector -ffp-contract=off -fno-math-errno
  -Wall -Wextra -Wconversion -Wno-sign-conversion
  -Wno-unused-parameter -Wno-unused-function)

# i686: SSE2 math (the source #errors otherwise).
if(CMAKE_SIZEOF_VOID_P EQUAL 4 AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(i.86|x86|X86|AMD64|x86_64)$")
  target_compile_options(swashm PRIVATE -msse2 -mfpmath=sse)
endif()

# clang merges computed-goto dispatch unless told not to (§0.3.2). SHELL:
# keeps "-mllvm" pairs intact; CMake would otherwise de-duplicate them.
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  check_cxx_compiler_flag("-mllvm -tail-dup-pred-size=1000" SWASHM_HAS_TAILDUP)
  if(SWASHM_HAS_TAILDUP)
    target_compile_options(swashm PRIVATE
      "SHELL:-mllvm -tail-dup-pred-size=1000" "SHELL:-mllvm -tail-dup-succ-size=1000")
  endif()
endif()

# Debug builds trap on undefined behavior (including failed asserts) with no
# sanitizer runtime, so the library stays freestanding.
check_cxx_compiler_flag(-fsanitize-trap SWASHM_HAS_TRAP)
if(SWASHM_HAS_TRAP)
  set(SWASHM_TRAP -fsanitize=undefined -fsanitize-trap)
else()
  set(SWASHM_TRAP -fsanitize=undefined -fsanitize-undefined-trap-on-error)
endif()
target_compile_options(swashm PRIVATE "$<$<CONFIG:Debug>:-g3;${SWASHM_TRAP}>")

option(SWASHM_TESTS "Build tests and the spec runner" ${PROJECT_IS_TOP_LEVEL})
option(SWASHM_BENCH "Build benchmarks"                ${PROJECT_IS_TOP_LEVEL})
option(SWASHM_FUZZ  "Build fuzz targets (clang)"      OFF)
option(SWASHM_SANITIZE "ASan+UBSan on tests and fuzzers" OFF)
set(SWASHM_SPEC2_DIR "${PROJECT_SOURCE_DIR}/ref/spec-2.0/test/core" CACHE PATH "2.0 suite")
set(SWASHM_SPEC3_DIR "${PROJECT_SOURCE_DIR}/ref/spec-3.0/test/core" CACHE PATH "3.0 suite")

if(SWASHM_TESTS)
  enable_testing()
  add_subdirectory(test)
endif()
if(SWASHM_BENCH)
  add_subdirectory(bench)
endif()
if(SWASHM_FUZZ)
  add_subdirectory(fuzz)
endif()
```

Consumers:

```cmake
include(FetchContent)
FetchContent_Declare(swashm GIT_REPOSITORY <url> GIT_TAG v0.1.0)
FetchContent_MakeAvailable(swashm)          # adds only the library target
target_link_libraries(app PRIVATE swashm::swashm)
```

### 1.4 Build guarantees, each a CTest

| Test | What it proves |
|---|---|
| `clink` | `test/clink.c` is compiled as C and linked with `LINKER_LANGUAGE C`, so no libstdc++. It loads, instantiates and calls a tiny embedded module. |
| `symbols` | `nm -u` on the library lists only `memcpy`, `memmove`, `memset` and libgcc/compiler-rt helpers (`__udivdi3`, `__popcountdi2`, `__floatundidf`, ...), with platform underscores allowed. This catches stray `sqrt`, `floor`, `__stack_chk_fail`, `__cxa_*` and `operator new`. Runs on every host and at `-O0` too. |
| `unityhost` | inclusion into a host TU, with and without `SWASHM_HOSTBASE`/`SWASHM_STATIC`, compiles cleanly at `-Wall -Wextra` |
| `dispatch` | Release only. Disassembles the interpreter (`objdump -d`) and requires at least 90% as many indirect branches (`br xN`, `jmp *`, `bctr`) as handlers in `ops.inc`. This guards against clang's dispatch merging returning (a 2x loss, §0.3.2). |
| `fma_canary` | a unit test computing `a*b+c` through the f64 handlers, with operands chosen so that contraction changes the result |

### 1.5 Hosts and flags

- **mingw/w64devkit.** The library has no platform code, so it builds
  unchanged. Tests and the runner use the CRT normally. A CRT-free
  consumer links `-lmemory` (w64devkit) or provides the three mem*
  functions.
- **32-bit hosts.** The IR layout is identical to 64-bit. Pointers sit in
  8-byte fields, zero-extended through `uintptr_t`. 64-bit division and
  `u64↔f64` conversions use libgcc helpers, which are allowed. Linear-memory
  capacity is whatever the arena grants (§3.3).
- **Big-endian.** Slots are integers, so only linear memory and v128 lane
  access swap bytes (§7.12).
- **No `-fno-gcse`.** The old GCC advice for computed goto measured as
  unnecessary.
- **Compile time.** The 575-handler skeleton takes 2.3 s at GCC `-O2` and
  0.9 s at clang. The full library, with about 700 handlers and
  SIMD-heavy bodies, is estimated at 4-8 s for GCC as one TU. This is
  accepted; the alternative of splitting handlers into functions is the
  `musttail` design (§7.1).

## 2. Public API: `swashm.h`

The API is designed around three facts:

- the module is immutable and shared;
- the exec owns all mutable execution state;
- values cross the boundary as bits.

Host functions see arguments and results *in place* in the value stack, as
raw 64-bit slots, so a host call converts nothing and copies nothing.

```c
// swashm: a WebAssembly interpreter library (C API)
//
// Contract:
// - No global state, no hidden allocation, no I/O, no threads. Memory comes
//   only from arenas the caller passes. swashm never frees: release memory
//   by resetting or dropping the arena.
// - Hostile modules are safe. Loading and running any input cannot touch
//   memory out of bounds, invoke undefined behavior, or exhaust the native
//   stack. SwConfig limits bound memory and time.
// - Values cross this API as bits:
//   - f32 and f64 as their IEEE bit patterns;
//   - v128 as 16 bytes in little-endian lane order (the memory image);
//   - references as pointers (0 is null).
// - An SwExec, and every instance and extern created in it, is
//   single-threaded. A loaded SwModule is immutable, and any number of
//   execs, on any threads, may instantiate it at once.
//
// This is free and unencumbered software released into the public domain.
#ifndef SWASHM_H
#define SWASHM_H

#include <stddef.h>   // freestanding: ptrdiff_t
#include <stdint.h>   // freestanding: fixed-width integers

#if defined(SWASHM_STATIC)
#  define SW_API static                    // unity inclusion: internal linkage
#elif defined(__cplusplus)
#  define SW_API extern "C" __attribute__((visibility("default")))
#else
#  define SW_API __attribute__((visibility("default")))
#endif

// ---- Memory and strings --------------------------------------------------

// Caller-owned memory. swashm allocates from beg upward, never past end,
// and never frees. Layout-compatible with the usual {beg, end} arena.
typedef struct SwArena {
    char *beg;
    char *end;
} SwArena;

// Counted string. Not null-terminated. Names that come from a module are
// validated UTF-8.
typedef struct SwStr {
    const char *data;
    ptrdiff_t   len;
} SwStr;

// ---- Opaque objects ------------------------------------------------------

typedef struct SwModule   SwModule;    // loaded, validated and translated module; immutable
typedef struct SwExec     SwExec;      // execution context: stacks, fuel, trap, instances, types
typedef struct SwInstance SwInstance;  // module instance; belongs to one exec
typedef struct SwFunc     SwFunc;      // Wasm or host function; also the funcref value
typedef struct SwTable    SwTable;     // table instance
typedef struct SwMemory   SwMemory;    // linear memory instance
typedef struct SwGlobal   SwGlobal;    // global cell (shared by every importer)
typedef struct SwTag      SwTag;       // exception tag (Wasm 3.0)
typedef struct SwCaller   SwCaller;    // a host function's view of its caller

// ---- Status and errors ---------------------------------------------------

// Result of every fallible call.
typedef enum SwStatus {
    SW_OK = 0,
    SW_MALFORMED,     // load: not a well-formed binary            (assert_malformed)
    SW_INVALID,       // load: fails validation                     (assert_invalid)
    SW_UNSUPPORTED,   // load: over an SwConfig limit, or a feature not implemented
    SW_NOMEM,         // an arena ran out; nothing usable was produced
    SW_UNLINKABLE,    // instantiate: an import is missing or mismatched (assert_unlinkable)
    SW_TRAP,          // execution trapped: see sw_trap_info()     (assert_trap, assert_exhaustion)
    SW_OUT_OF_FUEL,   // suspended before a region it could not pay for; sw_resume continues
    SW_YIELD,         // a host function asked to suspend; sw_resume calls it again
    SW_BADARG,        // API misuse (arity, value type, foreign exec, exec state)
} SwStatus;

// Details of a load or link failure.
typedef struct SwError {
    SwStatus    status;    // SW_MALFORMED, SW_INVALID, SW_UNSUPPORTED, SW_NOMEM or SW_UNLINKABLE
    ptrdiff_t   offset;    // byte offset in the binary where the error was found; -1 if none
    ptrdiff_t   index;     // SW_UNLINKABLE: the offending import's position; otherwise -1
    const char *message;   // static text, worded like the reference interpreter ("type mismatch")
} SwError;

// Why execution trapped.
typedef enum SwTrapCode {
    SW_TRAP_NONE = 0,
    SW_TRAP_UNREACHABLE,        // "unreachable"
    SW_TRAP_MEMORY_OOB,         // "out of bounds memory access"
    SW_TRAP_TABLE_OOB,          // "out of bounds table access"
    SW_TRAP_UNDEFINED_ELEMENT,  // "undefined element" (call_indirect index >= table size)
    SW_TRAP_UNINITIALIZED,      // "uninitialized element" (null entry in call_indirect)
    SW_TRAP_INDIRECT_TYPE,      // "indirect call type mismatch"
    SW_TRAP_DIV_ZERO,           // "integer divide by zero"
    SW_TRAP_INT_OVERFLOW,       // "integer overflow"
    SW_TRAP_BAD_CONVERSION,     // "invalid conversion to integer"
    SW_TRAP_STACK_EXHAUSTED,    // "call stack exhausted" (value stack or host reentry cap)
    SW_TRAP_NULL_REFERENCE,     // "null reference" / "null function reference" (3.0)
    SW_TRAP_UNCAUGHT,           // "uncaught exception" (3.0); see SwTrap.tag/payload
    SW_TRAP_OUT_OF_FUEL,        // fuel ran out under a host frame: not resumable, never "stack exhausted"
    SW_TRAP_HEAP_EXHAUSTED,     // exception (later GC) heap full after collection
    SW_TRAP_HOST,               // a host function trapped; message is the host's
} SwTrapCode;

// Trap details, valid until the exec's next call, resume or cancel.
typedef struct SwTrap {
    SwTrapCode      code;
    const char     *message;   // static text, or the host's string
    const SwFunc   *func;      // innermost Wasm function at the trap; 0 if none
    ptrdiff_t       offset;    // byte offset of the trapping instruction in its module; -1 if unknown
    const SwTag    *tag;       // SW_TRAP_UNCAUGHT: the exception's tag
    const uint64_t *payload;   // SW_TRAP_UNCAUGHT: the exception's values, as slots
} SwTrap;

// ---- Types and values ----------------------------------------------------

// A value type is a 32-bit word. The low byte is the binary type code; a
// reference type with an explicit heap type (3.0) stores the heap type in
// bits 8-31.
typedef uint32_t SwValType;
enum {
    SW_I32       = 0x7f,
    SW_I64       = 0x7e,
    SW_F32       = 0x7d,
    SW_F64       = 0x7c,
    SW_V128      = 0x7b,
    SW_FUNCREF   = 0x70,   // (ref null func)
    SW_EXTERNREF = 0x6f,   // (ref null extern)
    SW_EXNREF    = 0x69,   // (ref null exn), 3.0
    SW_REF       = 0x64,   // (ref ht): heap type in bits 8-31, 3.0
    SW_REFNULL   = 0x63,   // (ref null ht): heap type in bits 8-31, 3.0
};
// Heap types in bits 8-31 (3.0): an abstract heap type's binary code
// (0x70 func, 0x6f extern, 0x69 exn, ...), or 0x80 + a module type index.
#define SW_HEAPTYPE(vt)  ((uint32_t)(vt) >> 8)

// A typed value for sw_call and the extern accessors.
typedef struct SwValue {
    SwValType type;               // checked against the expected type
    uint32_t  reserved;           // zero
    union {
        uint32_t  u32;            // i32, and f32 bits
        uint64_t  u64;            // i64, and f64 bits
        uint8_t   v128[16];       // little-endian byte image
        void     *ref;            // SwFunc* for function references; host pointer for externref;
                                  // exnref (3.0): opaque, valid until the exec's next call,
                                  // resume or cancel, and only null is accepted as input (§11.4)
    } of;
} SwValue;

// A function type. The arrays are owned by whoever made the type.
typedef struct SwFuncType {
    const SwValType *params;
    const SwValType *results;
    ptrdiff_t        nparams;
    ptrdiff_t        nresults;
} SwFuncType;

// Size limits, in pages or elements. max = UINT64_MAX means "no maximum".
typedef struct SwLimits {
    uint64_t min;
    uint64_t max;
} SwLimits;

typedef struct SwTableType {
    SwValType elem;      // a reference type
    SwLimits  limits;    // elements
    int       is64;      // table64 (3.0)
} SwTableType;

typedef struct SwMemoryType {
    SwLimits  limits;    // 64 KiB pages
    int       is64;      // memory64 (3.0)
} SwMemoryType;

typedef struct SwGlobalType {
    SwValType type;
    int       mutable_;  // 1 for var
} SwGlobalType;

// What kind of thing an import or export is.
typedef enum SwExternKind {
    SW_EXTERN_NONE = 0,  // lookup failed
    SW_EXTERN_FUNC,
    SW_EXTERN_TABLE,
    SW_EXTERN_MEMORY,
    SW_EXTERN_GLOBAL,
    SW_EXTERN_TAG,       // 3.0
} SwExternKind;

// A reference to an extern object, as passed to and from instantiation.
typedef struct SwExtern {
    SwExternKind kind;
    union {
        SwFunc   *func;
        SwTable  *table;
        SwMemory *memory;
        SwGlobal *global;
        SwTag    *tag;
    } of;
} SwExtern;

// ---- Configuration -------------------------------------------------------

// Feature bits. A module that uses a disabled feature is rejected exactly
// as a 2.0 implementation would reject it (malformed or invalid).
enum {
    SW_FEATURE_MUTABLE_GLOBALS = 1u << 0,   // 2.0: import/export of mutable globals
    SW_FEATURE_SAT_TRUNC       = 1u << 1,   // 2.0: non-trapping float-to-int
    SW_FEATURE_SIGN_EXT        = 1u << 2,   // 2.0: sign-extension operators
    SW_FEATURE_MULTI_VALUE     = 1u << 3,   // 2.0
    SW_FEATURE_BULK_MEMORY     = 1u << 4,   // 2.0
    SW_FEATURE_REF_TYPES       = 1u << 5,   // 2.0
    SW_FEATURE_SIMD            = 1u << 6,   // 2.0: fixed-width SIMD
    SW_FEATURES_2_0            = 0x7f,      // all of Wasm 2.0
    SW_FEATURE_TAIL_CALL       = 1u << 8,   // 3.0
    SW_FEATURE_EXTENDED_CONST  = 1u << 9,   // 3.0
    SW_FEATURE_MULTI_MEMORY    = 1u << 10,  // 3.0
    SW_FEATURE_MEMORY64        = 1u << 11,  // 3.0: memory64 and table64
    SW_FEATURE_RELAXED_SIMD    = 1u << 12,  // 3.0: deterministic choices (simd.md §3.5)
    SW_FEATURE_FUNCTION_REFS   = 1u << 13,  // 3.0: typed function references
    SW_FEATURE_EXCEPTIONS      = 1u << 14,  // 3.0: exception handling with exnref
    SW_FEATURE_GC              = 1u << 15,  // 3.0: reserved, not implemented
};

// Flags for SwConfig.flags.
enum {
    SW_CONFIG_NO_OFFSETS = 1u << 0,   // skip the IR-to-binary offset map (trap offsets become -1)
};

// Limits and features. Zero-initialize, then set what you need: a zero
// field selects its default. Load limits default to the JS API limits.
typedef struct SwConfig {
    uint32_t features;           // SW_FEATURE_* mask; 0: everything this version implements
    uint32_t flags;              // SW_CONFIG_* mask
    // Load (sw_load)
    int64_t  max_module_bytes;   // 1 GiB
    int32_t  max_types;          // 1,000,000
    int32_t  max_functions;      // 1,000,000
    int32_t  max_imports;        // 1,000,000
    int32_t  max_exports;        // 1,000,000
    int32_t  max_globals;        // 1,000,000
    int32_t  max_tags;           // 1,000,000
    int32_t  max_data_segments;  // 100,000
    int32_t  max_elem_segments;  // 10,000,000 (table init entries)
    int32_t  max_tables;         // 100,000
    int32_t  max_memories;       // 100
    int32_t  max_params;         // 1,000 (also results)
    int32_t  max_locals;         // 50,000 including parameters
    int32_t  max_body_bytes;     // 7,654,321
    uint32_t max_table_elems;    // 10,000,000: declared limits beyond this are SW_UNSUPPORTED
    uint64_t max_memory_pages;   // 65,536 for 32-bit memories; memory64: 262,144 at runtime
    // Execution (sw_exec_new)
    int64_t  stack_bytes;        // value stack: 1 MiB (131,072 slots)
    int32_t  max_reentry;        // nested host-to-Wasm calls: 32
    int64_t  exn_heap_bytes;     // 3.0 exception objects: 1 MiB
    // Instantiation (sw_instantiate, sw_memory_new, sw_table_new)
    uint64_t memory_reserve;     // bytes reserved per memory beyond its minimum: 0
    uint64_t table_reserve;      // elements reserved per table beyond its minimum: 0
} SwConfig;

// ---- Loading and introspection -------------------------------------------

// Decode, validate and translate a binary module.
// - perm receives the module: its IR, names and data segments, but no copy
//   of the binary.
// - scratch holds temporaries; nothing in it outlives the call.
// - On failure: returns 0 and fills *err. What perm already handed out is
//   garbage, and the caller may roll perm back to its earlier state.
// - Linear in the input size: no step is superlinear (§5.4).
SW_API SwModule *sw_load(SwArena *perm, SwArena scratch, const SwConfig *cfg,
                         const void *bytes, ptrdiff_t len, SwError *err);

// Number of imports, in index order.
SW_API ptrdiff_t sw_module_nimports(const SwModule *m);

// Import i: its two names and kind. *type points at the matching type
// struct (SwFuncType, SwTableType, SwMemoryType, SwGlobalType; a tag's
// SwFuncType), which lives as long as the module.
SW_API SwExternKind sw_module_import(const SwModule *m, ptrdiff_t i,
                                     SwStr *module, SwStr *name, const void **type);

// Number of exports, in definition order.
SW_API ptrdiff_t sw_module_nexports(const SwModule *m);

// Export i: its name and kind, with *type as for sw_module_import.
SW_API SwExternKind sw_module_export(const SwModule *m, ptrdiff_t i,
                                     SwStr *name, const void **type);

// Function type number i of the module's type section, for making host
// functions of an exact (3.0 typed) signature. 0 if out of range.
SW_API const SwFuncType *sw_module_functype(const SwModule *m, ptrdiff_t i);

// ---- Execution contexts --------------------------------------------------

// Create an exec in perm: value stack, exception heap, type intern table.
// The config's execution and instantiation fields are copied; load
// fields are ignored. Returns 0 on SW_NOMEM.
SW_API SwExec *sw_exec_new(SwArena *perm, const SwConfig *cfg);

// Set the fuel counter. One unit is one Wasm instruction. block, loop,
// end, else, try_table, nop and drop are free. Bulk operations cost 1 per
// 8 bytes or per element, and memory.grow 8,192 per page. INT64_MAX
// means effectively unmetered.
SW_API void sw_fuel_set(SwExec *ex, int64_t fuel);

// Remaining fuel. Exact while the exec is idle or suspended.
SW_API int64_t sw_fuel_get(const SwExec *ex);

// Details of the most recent SW_TRAP on this exec.
SW_API const SwTrap *sw_trap_info(const SwExec *ex);

// ---- Externs created by the host -----------------------------------------

// Host function signature. Arguments arrive in slots[], in order: one 64-bit
// slot per value, two (low half first) for v128. i32 and f32 bits are
// zero-extended; references are pointers. Write results to slots[] from
// index 0, in the same layout; they overlap the arguments.
// - Return SW_OK.
// - Return sw_caller_trap(...) to trap.
// - Return SW_YIELD or SW_OUT_OF_FUEL to suspend without side effects. The
//   call is retried on resume, so leave slots[] untouched.
// - Any other status is treated as a trap.
typedef SwStatus (*SwHostFn)(SwCaller *caller, void *user, uint64_t *slots);

// Make a host function in exec ex. The type is copied and interned in ex.
// Returns 0 on SW_NOMEM.
SW_API SwFunc *sw_func_new(SwExec *ex, SwArena *perm, const SwFuncType *type,
                           SwHostFn fn, void *user);

// Make a memory. Capacity is limits.min plus config.memory_reserve; growth
// beyond it reallocates from perm, which must outlive the memory.
SW_API SwMemory *sw_memory_new(SwExec *ex, SwArena *perm, const SwMemoryType *type);

// Make a table, filling limits.min entries with init.
SW_API SwTable *sw_table_new(SwExec *ex, SwArena *perm, const SwTableType *type,
                             const SwValue *init);

// Make a global initialized to init (checked against type).
SW_API SwGlobal *sw_global_new(SwExec *ex, SwArena *perm, const SwGlobalType *type,
                               const SwValue *init);

// Make an exception tag with the given parameter types (3.0).
SW_API SwTag *sw_tag_new(SwExec *ex, SwArena *perm, const SwFuncType *type);

// ---- Instantiation and exports -------------------------------------------

// Instantiate m in ex from a positional import array, in import order.
// - SW_UNLINKABLE / SW_NOMEM: *out = 0, err filled, nothing observable
//   changed.
// - SW_OK: *out is ready; the start function, if any, has run.
// - SW_TRAP: an element/data segment or the start function trapped.
//   Earlier segment writes to imported tables and memories remain, per the
//   spec. *out points at the incomplete instance, which should be
//   discarded.
// - SW_OUT_OF_FUEL / SW_YIELD: the start function suspended. *out is
//   valid; instantiation completes when sw_resume returns SW_OK.
// perm receives the instance and must outlive it, and so must every import.
SW_API SwStatus sw_instantiate(SwExec *ex, SwArena *perm, const SwModule *m,
                               const SwExtern *imports, ptrdiff_t nimports,
                               SwInstance **out, SwError *err);

// One named definition for sw_resolve.
typedef struct SwNamedExtern {
    SwStr    module;
    SwStr    name;
    SwExtern ext;
} SwNamedExtern;

// Fill imports[0 .. sw_module_nimports(m)) by looking up each import's
// (module, name) in defs. Types are checked later, by sw_instantiate.
// SW_UNLINKABLE with err->index if a name is missing. Linear time;
// scratch holds the lookup table.
SW_API SwStatus sw_resolve(SwArena scratch, const SwModule *m,
                           const SwNamedExtern *defs, ptrdiff_t ndefs,
                           SwExtern *imports, SwError *err);

// Look up an export by name: O(name length). kind = SW_EXTERN_NONE if absent.
SW_API SwExtern sw_export(const SwInstance *inst, SwStr name);

// Convenience: the exported function, or 0.
SW_API SwFunc *sw_export_func(const SwInstance *inst, SwStr name);

// ---- Calling -------------------------------------------------------------

// Call f with typed arguments, and store typed results. Types and arity are
// checked (SW_BADARG). Callable from a host function on the same exec
// (reentry, capped by max_reentry).
// Returns SW_OK, SW_TRAP, SW_OUT_OF_FUEL or SW_YIELD. Fuel or a yield under
// a host frame cannot suspend: the nested call returns SW_TRAP with
// SW_TRAP_OUT_OF_FUEL.
SW_API SwStatus sw_call(SwExec *ex, const SwFunc *f,
                        const SwValue *args, ptrdiff_t nargs,
                        SwValue *results, ptrdiff_t nresults);

// Fastest call: arguments and results as raw slots, in the SwHostFn
// layout. slots[] must hold max(param slots, result slots). Not
// type-checked, so references must be valid pointers of the right kind
// (trusted host).
SW_API SwStatus sw_call_raw(SwExec *ex, const SwFunc *f, uint64_t *slots);

// Continue a run suspended by SW_OUT_OF_FUEL or SW_YIELD, normally after
// sw_fuel_set. Results are stored as for the suspended call (or, for
// sw_call_raw, into its slots array). Same returns as sw_call.
SW_API SwStatus sw_resume(SwExec *ex, SwValue *results, ptrdiff_t nresults);

// Abandon a suspended run. The exec becomes idle. Instance state changed so
// far stays changed.
SW_API void sw_cancel(SwExec *ex);

// ---- Inside a host function ----------------------------------------------

// The exec running the host function.
SW_API SwExec *sw_caller_exec(SwCaller *c);

// The instance of the calling Wasm function, or 0 when called by the host.
SW_API SwInstance *sw_caller_instance(SwCaller *c);

// Memory i of the calling instance, or 0.
SW_API SwMemory *sw_caller_memory(SwCaller *c, uint32_t i);

// Record a trap message, then return SW_TRAP for the host function to
// return. message must stay valid until the exec's next call.
SW_API SwStatus sw_caller_trap(SwCaller *c, const char *message);

// Consume n fuel on behalf of the host function. SW_OK, or SW_OUT_OF_FUEL
// with nothing consumed: return that status to suspend and be retried
// after a refill.
SW_API SwStatus sw_caller_fuel(SwCaller *c, int64_t n);

// ---- Extern accessors ----------------------------------------------------

// Function type, valid as long as the function's exec.
SW_API const SwFuncType *sw_func_type(const SwFunc *f);

// Base of linear memory. Valid until the next growth (memory.grow by any
// code, or sw_memory_grow), which may move it; re-fetch after calling into
// Wasm. Host accesses must be bounds-checked against sw_memory_size.
SW_API uint8_t *sw_memory_data(SwMemory *mem);

// Current size in bytes.
SW_API uint64_t sw_memory_size(const SwMemory *mem);

// Grow by delta pages. Old size in pages, or UINT64_MAX on failure:
// beyond the maximum or limit, or no arena space.
SW_API uint64_t sw_memory_grow(SwMemory *mem, uint64_t delta);

// Read a global. *out.type receives its value type.
SW_API void sw_global_get(const SwGlobal *g, SwValue *out);

// Write a mutable global. SW_BADARG if immutable or the type differs.
SW_API SwStatus sw_global_set(SwGlobal *g, const SwValue *v);

// Current size in elements.
SW_API uint64_t sw_table_size(const SwTable *t);

// Read element i. SW_BADARG if out of bounds.
SW_API SwStatus sw_table_get(const SwTable *t, uint64_t i, SwValue *out);

// Write element i, type-checked. SW_BADARG if out of bounds or mismatched.
SW_API SwStatus sw_table_set(SwTable *t, uint64_t i, const SwValue *v);

// Grow by delta elements filled with init. Old size, or UINT64_MAX.
SW_API uint64_t sw_table_grow(SwTable *t, uint64_t delta, const SwValue *init);

#endif
```

### 2.1 API decisions and rejected alternatives

- **Arena at the boundary.** `SwArena` is `{char *beg, *end}`, which is
  layout-compatible with the house `Arena`. `perm` is passed by pointer and
  `scratch` by value, as in house libraries.
  - Rejected: a Lua-style allocator callback. It adds an indirect call and
    a failure path per allocation, with no use case arenas lack.
- **The exec as the unit of mutable state.**
  - Instantiation needs an exec anyway: start functions and segment
    initialization run code that needs a stack and fuel.
  - Cross-module type identity (§4.3) and the 3.0 exception heap (§11.5)
    need an owner that every instance shares, and the exec is it.
  - Imports from another exec are rejected (`SW_UNLINKABLE`, "extern
    belongs to another exec").
  - Rejected: a global or process-wide store. It is forbidden.
  - Rejected: per-instance stacks. They need a second limit, and
    cross-instance calls would switch stacks.
- **Host ABI on raw slots.** The interpreter calls
  `fn(caller, user, fp + base)` with the arguments already in place, and
  results land where the caller expects them: no conversion, no copy.
  - Rejected: `SwValue` arrays at host calls. That means a conversion loop
    and a copy in each direction on every call, the dominant cost for
    small host functions such as accessors.
- **`SwValue` carries a type**, so `sw_call` checks arity and types and
  rejects a forged `funcref` with `SW_BADARG`. Type confusion at the
  boundary would be a memory-safety bug: a ref slot holding an integer.
  `sw_call_raw` is the unchecked fast path, for trusted hosts.
- **Yield and out-of-fuel from host functions.** A host function returns
  `SW_YIELD` or `SW_OUT_OF_FUEL` before any side effect. The interpreter
  leaves `ip` at the call instruction, whose arguments are still in their
  slots, and suspends. `sw_resume` re-executes the call. This gives async
  host functions and host-side fuel at zero cost to the fast path. Under
  reentry it becomes `SW_TRAP_OUT_OF_FUEL`, as the orchestrator decided.
- **Instantiation suspends like a call.** A start function that runs out of
  fuel suspends, and `sw_resume` finishes the instantiation. No special case
  remains for "start with limited fuel".
- **Errors are static strings** worded like the reference interpreter, so
  the spec runner can compare prefixes (warning only, per the orchestrator).
  `offset` is a byte offset. `index` locates link errors.
- **Memory pointers may move on growth.** This is the usual engine contract
  (§3.3). `sw_memory_data` documents it.

## 3. Memory management

### 3.1 Perm and scratch

| Call | perm receives | scratch holds (discarded) |
|---|---|---|
| `sw_load` | `SwModule`, its section arrays, `FuncCode` for every function, the IR, offset maps, names, data-segment bytes, element items, export trie | validator stacks, translator virtual stack, alias chains, label and fuel-region bookkeeping, local→slot map, sequence-interning trie, per-function line tables before they are copied |
| `sw_exec_new` | `SwExec`, value stack (`stack_bytes`), exception heap (`exn_heap_bytes`, only if exceptions are enabled) | |
| `sw_instantiate` | `SwInstance` with inline defined globals, function-pointer table, `SwFunc` objects, memories and tables with their initial capacity, exported `SwGlobal` cells, dropped bitsets, exec-level canonical types first seen here | |
| `sw_resolve` | | name trie of the definitions |
| execution | memory/table blocks on growth past capacity, from the arena saved at creation | |

The module is translated once, in its own arena. Many execs and instances
can then share it. A typical embedding:

- keeps modules in a long-lived arena;
- gives each sandbox one arena for its exec, instances and host externs;
- resets that arena when the sandbox ends.

### 3.2 Out of memory without `longjmp`, `exit`, or checks everywhere

`longjmp` is unavailable:

- `__builtin_setjmp` does not exist on clang/arm64;
- libc `setjmp` is forbidden;
- C++ exceptions are off.

Instead, allocation is confined to a few phase boundaries, and each boundary
checks once:

```cpp
// Zeroed array of count T, or 0 when the arena cannot hold it. Never
// aborts: the library has no platform layer to call.
template<typename T>
static T *make(Arena *a, iz count = 1)
{
    iz size = sizeof(T);
    iz pad  = -(uz)a->beg & (alignof(T) - 1);
    if (count<0 || count>=(a->end - a->beg - pad)/size) {
        return 0;
    }
    T *r = (T *)(a->beg + pad);
    a->beg += pad + count*size;
    for (iz i = 0; i < count; i++) {
        new (r+i) T();
    }
    return r;
}

static u8 *makebytes(Arena *a, iz count);   // like make<u8>, not zeroed
```

1. **Module sections: one check per section.**
   - The decoder reads a vector count, then verifies it against the bytes
     left (each element needs at least one byte) and against the configured
     limit.
   - It then allocates the whole array and checks the pointer once.
   - There are 14 such sites in `module.cpp`, one per section kind plus
     names, segments and the export trie.
2. **Function bodies: one check per body.**
   - The validator and translator stacks are sized from the body length,
     because every push consumes at least one input byte. They come from
     scratch, which is reset per function. Worst case: 8 bytes of stack per
     input byte, for a 7.6 MB body about 61 MB of scratch. That is linear,
     and real functions need kilobytes.
3. **IR: no per-write checks.** The emitter writes straight into perm's
   free space and commits the end when the function finishes. `room()` is
   the one capacity check, and it is part of emitting anyway:

   ```cpp
   struct Emit {
       u8 *beg;            // start of this function's IR (perm->beg on entry)
       u8 *out;            // next free byte
       u8 *end;            // perm->end
       u8  sink[64];       // writes land here after OOM; nothing reads them
       b32 oom;
   };

   static u8 *room(Emit *e, iz n)   // n <= 64: the largest single write
   {
       if (e->end-e->out < n) {
           e->oom = 1;
           return e->sink;
       }
       u8 *r = e->out;
       e->out += n;
       return r;
   }
   ```

   - Patching functions return early once `oom` is set.
   - The translator loop already polls the reader's error once per Wasm
     instruction, and `oom` is folded into that same test. So OOM is "one
     more decode error", stopping at the next instruction boundary.
   - Line tables and (3.0) exception tables are built in scratch and copied
     to perm after the IR is committed, so nothing else claims perm while
     the IR streams into it.
4. **Instantiation: one check.**
   - A pure function, `instsize(m, cfg, imports)`, computes the exact
     bytes the instance needs.
   - `sw_instantiate` checks that once, before any side effect, then
     carves everything from that block with an infallible bump. Debug and
     fuzz builds assert that the carve matches the computed size exactly.
   - So `SW_NOMEM` from instantiation never leaves a half-made instance
     behind.
5. **Execution allocates only in two places:**
   - **Growth past capacity.** Allocation failure is just `-1` from
     `memory.grow`/`table.grow`, which the spec permits.
   - **3.0 exception objects.** They come from the exec heap (§11.5);
     failure after a collection traps with `SW_TRAP_HEAP_EXHAUSTED`.

   Nothing in the interpreter ever checks for a null allocation.
6. **Host constructors** (`sw_exec_new`, `sw_func_new`, ...) return 0.

Rejected:

- **A sticky-error arena that returns a dummy block.** A dummy cannot be
  large enough for a counted array, so callers would still have to check
  before touching the memory.
- **Pre-reserving the worst case for the IR**, about 32 bytes per body
  byte. That rejects modules that would fit.

### 3.3 Linear memory

```cpp
struct SwMemory {
    u8    *base;       // capacity bytes; [0, size) is live and initialized
    u64    size;       // bytes; a multiple of 64 KiB
    u64    cap;        // bytes available at base without moving
    u64    max;        // bytes: declared max, clamped to the config limit
    Arena *arena;      // where growth past cap allocates (perm at creation)
    SwExec *owner;
    SwMemoryType type;
};
```

- **Placement.**
  - Capacity at creation is `min(max, initial + config.memory_reserve)`,
    and the reserve defaults to 0.
  - It comes from perm with `makebytes`, unzeroed; then `[0, initial)` is
    zeroed.
  - Declaring a 4 GiB maximum allocates nothing (`memory.wast`,
    `table.wast`, the 64-bit variants). The 402 instances of `const.wast`
    cost what they use.
- **Growth.** `memory.grow` within capacity zeroes the new pages and bumps
  `size`. Past capacity:
  1. allocate `min(max, max(newsize, 2*cap))` from `arena`, falling back to
     exactly `newsize`;
  2. copy the live bytes and zero the new pages;
  3. switch `base`.

  - Doubling makes copying amortized O(1) per byte. Arena use stays under
    twice the final size plus the abandoned blocks (at most once more).
  - Failure returns -1.
  - Fuel charges only the zeroing (8,192 per page), never the copy. Whether
    a copy happens depends on arena state, and fuel must be deterministic.
    The copy is amortized anyway.
- **Who sees a moved base.** The interpreter holds `mem` and `memsize` in
  registers and reloads both at the only points where another party could
  have grown the memory:
  - after `memory.grow` itself;
  - after every host call;
  - on every instance switch (cross-instance call or return);
  - on `sw_resume`.

  `memsize` needed those reloads anyway (§7.6), so a movable base adds one
  load at each, never in a loop. A host holding a `sw_memory_data` pointer
  must re-fetch it after calling into Wasm.
- **No guard pages, no signals, no `mprotect`.** The explicit check is one
  add, one compare and one branch. Guard pages are unportable to 32-bit
  hosts, hostile to a library, and measured no faster in wasm3 (research
  §1.13).
- **Big-endian.** Memory always holds little-endian bytes. Loads and stores
  swap on BE hosts (§7.12).

Rejected: reserving `min(max, cfg)` up front so the base never moves
(research §3.11). The spec suite's instance counts and 4 GiB declarations,
32-bit hosts and committed-memory platforms all argue against it.
`memory_reserve` gets the same effect for embedders who want a fixed base.

### 3.4 Tables

```cpp
struct SwTable {
    void  **elems;     // SwFunc* for funcref, host pointer for externref, exn object (3.0)
    u64     size;
    u64     cap;
    u64     max;
    Arena  *arena;
    SwExec *owner;
    SwTableType type;
};
```

- Same policy as memory: capacity is the initial size plus
  `table_reserve`, and growth doubles. `table_grow.wast`'s
  `0x10 + 0xffff_fff0` request returns -1 without allocating.
- Handlers load `inst->tables[k]` on every access, so a moved `elems` needs
  no reload protocol.
- Elements are pointer-sized: 4 bytes on 32-bit hosts. A table of 10^6
  funcrefs is 8 MB on 64-bit hosts.

### 3.5 The execution stack

- **Value stack.** `stack_bytes / 8` u64 slots from perm at
  `sw_exec_new`, 1 MiB (131,072 slots) by default.
  - Frames are contiguous, `callee fp = caller fp + base` (§7.3).
  - The *only* overflow check is in the call handler:
    `nfp + f->frame > stackend`, where `stackend` lives in a register.
  - Exhaustion traps with `SW_TRAP_STACK_EXHAUSTED`. That is deterministic:
    frame sizes come from the translator, not from the host compiler.
- **Suite requirements.** The suite needs about 205 non-tail frames
  (`odd 200`), which takes about 10 KB of slots at about 6 slots per frame.
  10^6 tail calls run in one frame. `skip-stack-guard-page` (1,056 locals per frame) exhausts after
  about 120 frames, as it should.
- **Host reentry.** Before a host call, the interpreter sets
  `ex->top = fp + base + max(P, R)`. A nested `sw_call` builds its frames
  from `ex->top`, on the same value stack.
  - Each nesting level adds one native `run()` activation: 352 bytes at
    GCC `-O2`, up to 27 KiB at clang `-O0` (§0.3.4).
  - The reentry cap (default 32) therefore bounds native stack use at
    about 1 MiB in the worst `-O0` build. The documented host requirement
    is cap × (run frame + host function frame).
- **Nothing else recurses:** decoding, validation, translation, constant
  expressions, type canonicalization, instantiation and unwinding are all
  iterative with explicit stacks.

### 3.6 Lifetimes

| Object | Lives in | Must outlive |
|---|---|---|
| `SwModule` | `sw_load`'s perm | every instance of it |
| `SwExec` | `sw_exec_new`'s perm | its instances, its host externs |
| `SwInstance` | `sw_instantiate`'s perm (also its growth arena) | nothing; dies with its exec |
| host externs | `sw_*_new`'s perm | every importer |
| exec-level canonical types | the perm of the instantiation or `sw_func_new` that first interned them | the exec (so: reset an exec and all its instances together) |
| trap info, `SwTrap.payload` | exec, value stack | until the exec's next call, resume or cancel |
| exnref handed to the host (3.0) | exec heap | until the next call into the exec, unless stored in a global or table |

- **Instantiation never rolls back.** A trap during segment initialization
  or start leaves its writes to imported tables and memories in place
  (`linking.wast`). The instance's own arena space is reclaimed only when
  the caller resets the arena.
- **`SW_UNLINKABLE` and `SW_NOMEM` are side-effect free.** Matching and the
  size check both happen before anything is written.

## 4. Internal data structures

### 4.1 Value types

The public encoding (§2) is also the internal one. Decoding normalizes the
shorthands, so one rule covers every reference type: `funcref` (0x70)
becomes `(ref null func)`, and likewise `externref` and `exnref`.

```cpp
typedef u32 ValType;      // low byte: binary code; bits 8-31: heap type of a ref
enum : u32 {
    VT_BOT     = 0x00,    // validator only: unknown type from a polymorphic stack
    VT_I32     = 0x7f,
    VT_I64     = 0x7e,
    VT_F32     = 0x7d,
    VT_F64     = 0x7c,
    VT_V128    = 0x7b,
    VT_REF     = 0x64,    // non-null reference; heap type above
    VT_REFNULL = 0x63,    // nullable reference; heap type above
    // reserved for GC storage types: VT_I8 = 0x78, VT_I16 = 0x77
};
enum : u32 {              // abstract heap types: their binary codes
    HT_FUNC   = 0x70, HT_EXTERN   = 0x6f, HT_ANY    = 0x6e, HT_EQ     = 0x6d,
    HT_I31    = 0x6c, HT_STRUCT   = 0x6b, HT_ARRAY  = 0x6a, HT_EXN    = 0x69,
    HT_NONE   = 0x71, HT_NOEXTERN = 0x72, HT_NOFUNC = 0x73, HT_NOEXN  = 0x74,
    HT_IDX    = 0x80,     // HT_IDX + canonical type index: a concrete heap type
};

static ValType reftype(b32 null, u32 ht) { return (null ? VT_REFNULL : VT_REF) | ht<<8; }
static b32     isref(ValType t)          { return (t&0xff)==VT_REF || (t&0xff)==VT_REFNULL; }
static i32     slotsof(ValType t)        { return t==VT_V128 ? 2 : 1; }
```

- **Why 32 bits.** The 2.0 types (one byte) and every 3.0 reference type,
  typed and GC included, fit in one word. Equality is integer compare.
  Subtyping is
  `a==b || a==VT_BOT || (isref(a) && isref(b) && nullok && heapsub(a>>8, b>>8))`.
  `heapsub` walks the abstract lattice, plus declared supertypes once GC
  exists.
- **Concrete heap types** are module-*canonical* indices (§4.3) inside a
  module, so validation compares integers. They become exec-level
  `CanonType` pointers once instantiated.
- Rejected:
  - a byte per type plus side tables for typed refs. It forces a format
    change when 3.0 arrives.
  - pointers to type objects. 8 bytes on the operand stack, and they need
    allocation.

### 4.2 Function types and sequence ids

```cpp
struct FuncType {
    ValType *types;      // params, then results
    i32      nparams;
    i32      nresults;
    i32      pslots;     // parameter slots (v128 counts 2)
    i32      rslots;     // result slots
    i32      pseq;       // interned id of the parameter sequence
    i32      rseq;       // interned id of the result sequence
    i32      canon;      // first structurally equal type index in this module
    u64      hash;       // structural hash (seeded, §4.3)
};
```

`pseq` and `rseq` intern parameter and result *sequences* separately. A
label's types are a block's results or a loop's parameters, and two
different block types can share them. So the 2.0 `br_table` rule "every
target has the same label types" is one integer compare per target (§5.4).
Single-type block types (`(result i32)`) use pre-interned ids.

### 4.3 Canonical types across modules, with no global store

- **Inside a module.** At load, each type gets `canon` = the first index
  with identical structure. The table is a hash trie in scratch, linear in
  the type section. For 3.0 rec groups, the key is the group's structure,
  with in-group references written as relative indices and outside
  references as canonical indices.
- **Across modules, per exec.**

  ```cpp
  struct CanonType {
      CanonType      *child[4];   // the exec's intern trie (house 4-ary hash trie)
      u64             hash;       // structure; references mixed in via their CanonType's hash
      const FuncType *ft;         // representative structure
      const SwModule *mod;        // module that interpreted ft's heap indices
      SwFuncType      pub;        // public view
      // GC: kind (func/struct/array), final, depth, supertype display, rec group + index
  };
  ```

  - Instantiation maps each canonical module type to a `CanonType*`,
    inserting into `ex->types` when it is new, and stores the result in
    `inst->types[]`.
  - Structural comparison during interning compares references by
    `CanonType*`. Rec-group order guarantees that referenced groups were
    interned first, so the cost is linear in the group's size, never
    recursive.
  - A per-exec `(module → CanonType**)` trie makes the second and later
    instantiations of a module O(1) here.
- **Runtime checks are pointer compares.**
  - `call_indirect` (§7.5): `f->type == inst->types[typeidx]`.
  - Import matching: `func->type == inst->types[import's type]`.
  - Host functions are interned by `sw_func_new` into the same table.
  - 3.0 subtyping, once declared supertypes exist (GC), uses a display:
    `t==e || (t->depth > e->depth && t->super[e->depth]==e)`. That is
    O(1).
- **Hash flooding.** The hash is seeded from `perm`'s address, which ASLR
  varies. Any chain of more than 8 full 64-bit collisions fails with
  `SW_UNSUPPORTED` ("type table collision limit"). Work stays bounded
  under attack, and an accidental hit is practically impossible. A wrong
  answer is never possible: equal hashes are always confirmed structurally.
- **Why per exec** and not the research's per-module pointer plus
  hash-then-compare:
  - That approach does a structural compare on *every* cross-module
    `call_indirect` whose hashes match, which is exactly the successful,
    common case.
  - With 3.0 references inside types, the recursive compare can go
    exponential on a DAG of type references
    (`T(n) = func (param (ref T(n-1)) (ref T(n-1)))`).
  - The exec is the natural owner: cross-module interaction only happens
    inside one exec, since imports from another exec are rejected (§2.1).
    And it keeps modules immutable and thread-shareable.

### 4.4 Translated code

```cpp
struct FuncCode {          // one per defined function, inside SwModule
    const u8 *code;        // first IR instruction
    u16       frame;       // frame slots: P + 3 + L + max temps (<= 65,535)
    u16       nparam;      // P: parameter slots; the frame record sits at fp[P]
    u16       nlocal;      // L: declared local slots, zeroed on entry
    u16       fuel;        // C(entry): prepaid cost of the entry region
    FuncType *type;
    u32       index;       // function index
    u32       offset;      // body's byte offset in the binary
    u32       irbytes;     // IR size, for ip -> function lookup
    const u8 *lines;       // IR -> binary offset deltas (varints), 0 with SW_CONFIG_NO_OFFSETS
    // 3.0: Catch *catches; Clause *clauses; i32 ncatches;   (exception table, §11.4)
    //      RefMap *maps; i32 nmaps;   (traced slots per safepoint, §11.5; 0 in most functions)
};
```

- The call handler reads only the first 16 bytes (`code` plus four u16s),
  so one cache line holds four functions' hot data.
- All IR of a module is contiguous, in function order. `ip → FuncCode` is
  a binary search over `code`. It is used only on traps and exception
  unwinding.
- `lines` stores one varint delta per IR instruction, about 1.2 bytes
  each, under 10% of the IR's size. It is decoded linearly only when a
  trap is reported.

### 4.5 Instances, function objects, globals

```cpp
struct SwInstance {
    const SwModule *module;
    SwExec         *exec;
    SwFunc        **funcs;      // function index space, imports first
    SwTable       **tables;     // table index space
    SwMemory      **mems;       // memory index space; mems[0] lives in registers while running
    u64           **gimports;   // imported global cells
    SwTag         **tags;       // tag index space (3.0)
    CanonType     **types;      // module type index -> exec canonical type
    u32            *dropped;    // bitset: element segments, then data segments
    SwInstance     *next;       // exec's instance list (roots for the 3.0 heap)
    // Defined globals follow the struct, inline: u64 cells, v128 takes two.
    // global.get is one load at a translation-time constant offset from inst.
};

enum : u8 { FN_WASM, FN_HOST };
struct SwFunc {
    CanonType  *type;     // exec-canonical; call_indirect compares this pointer
    FuncCode   *code;     // FN_WASM: shared code
    SwInstance *inst;     // FN_WASM: home instance
    SwHostFn    host;     // FN_HOST
    void       *user;     // FN_HOST
    u8          kind;
};

struct SwGlobal {         // the shared cell of an exported or host global
    u64          *cell;   // into the defining instance's inline array, or into store
    SwGlobalType  type;
    CanonType    *ht;     // concrete heap type of a typed reference (3.0), else 0
    SwExec       *owner;
    u64           store[2];
};
```

- **Globals as shared cells.** A defined global lives inline in its
  instance:
  - `global.get` on it is `fp[a] = *(u64 *)((char *)inst + imm)`, one
    load from a register;
  - an exported defined global gets an `SwGlobal` whose `cell` points
    there;
  - an imported global is `*inst->gimports[k]`, three loads, and every
    importer shares the cell.

  The translator knows which case applies and emits `GGET_D` or `GGET_I`.
  The `__stack_pointer` traffic of C programs is the defined case.
- **Function objects.** Each instantiation makes one `SwFunc` per defined
  function in a single array. `funcs[]` points at imported or own objects.
  `ref.func`, tables and exports all hand out these pointers.
  - Hot fields come first, in the order `call_indirect` reads them:
    `type`, `code`, `inst`.
- **Shared tables and memories.** The index-space arrays hold pointers, so
  an import is the exporter's object. Memory 0 is cached in registers
  (§7.2); memories 1 and up (3.0) are read through `inst->mems[k]` on each
  access.

### 4.6 Segments, dropped state, exports

```cpp
enum : u8 { SEG_ACTIVE, SEG_PASSIVE, SEG_DECLARATIVE };

struct DataSeg {
    const u8 *bytes;      // copied into perm at load
    u32       len;
    u32       mem;        // active: memory index
    u8        mode;
    ConstExpr offset;     // active: offset expression
};

struct ElemSeg {
    ValType    type;      // element reference type
    u32        table;     // active: table index
    u32        count;
    u8         mode;
    ConstExpr  offset;
    u32       *funcs;     // function-index form, the common case: plain indices
    ConstExpr *exprs;     // expression form: one validated expression per item
};

struct ConstExpr {        // validated bytes, evaluated by a small iterative stack machine
    const u8 *code;
    u32       len;
};
```

- **Dropped state** is one bit per segment per instance, in
  `inst->dropped`.
  - A dropped segment acts as length 0 for `memory.init`/`table.init`.
  - Active and declarative segments are marked dropped by instantiation,
    as the 2.0 spec says.
- **Element items are evaluated when `table.init` runs, not copied per
  instance.** For 2.0 and 3.0 without GC, an item is one of:
  - `ref.null`;
  - `ref.func`, which always yields the same `SwFunc`;
  - `global.get` of an immutable global, which cannot change;
  - an extended-const expression over immutable globals.

  So lazy evaluation returns exactly the value eager evaluation would have
  produced, and an instance never allocates per-item arrays. GC's
  `struct.new` items break this (identity matters). They will get
  per-instance arrays filled at instantiation (§11.6).
- **Export lookup.** A module-level hash trie maps a name to `{kind,
  index}`. It is built at load, where it also detects "duplicate export
  name" in O(total name length). `sw_export` maps the index through the
  instance's arrays: O(name length), with no per-instance export storage.

### 4.7 The module

```cpp
struct SwModule {
    u32        features;
    FuncType  *types;     i32 ntypes;
    Import    *imports;   i32 nimports;
    u32       *functype;  i32 nfuncs;    i32 nfuncimports;   // type index per function
    FuncCode  *code;                                         // defined functions
    TableDef  *tables;    i32 ntables;   i32 ntableimports;
    MemDef    *mems;      i32 nmems;     i32 nmemimports;
    GlobalDef *globals;   i32 nglobals;  i32 nglobalimports;
    TagDef    *tags;      i32 ntags;     i32 ntagimports;
    Export    *exports;   i32 nexports;
    ExportMap *exportmap;
    ElemSeg   *elems;     i32 nelems;
    DataSeg   *datas;     i32 ndatas;
    i32        start;     // -1 when absent
    const u8  *ir;        iz irbytes;    // all IR, contiguous
    u32        globalbytes;              // inline global area of an instance
};
```

Every field is written once during `sw_load` and never again. That is what
makes a module shareable across execs and threads with no locking.

## 5. Decoder and validator

### 5.1 One pass

`sw_load` reads the binary once, front to back:

- **Module sections** are decoded and validated as they come. Everything is
  defined before it is used (`binary-validation.md` §2.10), so there are no
  fix-ups. Before the code section begins, `FuncCode` objects exist for
  every function, so direct calls can embed callee pointers even to
  functions translated later.
- **Function bodies** are decoded, validated and translated in **one loop
  per body, one Wasm instruction per iteration**:
  1. decode the opcode and its immediates;
  2. run the type rule on the operand/control stacks;
  3. call the translation rule, which reads the same stack entries.

  The validator's operand entry *is* the translator's virtual-stack entry
  (§6.4). Validation costs no extra pass and no extra stack.
- **Custom sections** are skipped after their names are checked for UTF-8.
  A later version may read the `name` section for backtraces.
- **The data section** comes after the code section. Bodies only need the
  data *count* (required for `memory.init`/`data.drop`).

Rejected:

- **Lazy, per-function translation on first call.** Conformance needs eager
  validation anyway (`assert_invalid` must fail at load), and shared code
  means each function is translated once per module, not per instance.
- **A separate validation pass.** It would double the decoding work and
  duplicate the stack machinery.

### 5.2 Errors

```cpp
struct Reader {
    const u8 *beg;       // start of the binary; offsets are relative to it
    const u8 *p;         // cursor
    const u8 *end;       // end of the current section or body
    SwError   err;       // first error; err.status == SW_OK while clean
};

static void fail(Reader *r, SwStatus s, const char *msg)
{
    if (r->err.status == SW_OK) {
        r->err.status  = s;
        r->err.offset  = r->p - r->beg;
        r->err.index   = -1;
        r->err.message = msg;
    }
    r->end = r->p;       // every later read fails at once, as if at end of input
}

static b32 ok(Reader *r) { return r->err.status == SW_OK; }
```

- **The first error wins and stops the load**, as the orchestrator decided.
  Once `fail` has run, every read returns 0 and every loop exits on
  `!ok(r)`, so no code path runs on with bad data.
- **Kinds:**
  - `SW_MALFORMED`: encoding, for example "integer representation too
    long", "unexpected end", "malformed UTF-8 encoding", "section size
    mismatch", "illegal opcode", "zero byte expected".
  - `SW_INVALID`: typing and indices, for example "type mismatch", "unknown
    local", "alignment must not be larger than natural".
  - `SW_UNSUPPORTED`: a limit, or an unimplemented feature such as GC.
  - `SW_NOMEM`: an arena ran out.
- **Messages are copied from the reference interpreter's wording**, using
  `binary-validation.md` §2.8's catalog. The spec runner compares prefixes
  and only warns on mismatch.
- **No decode-only continuation.** Exact malformed-vs-invalid
  classification needs decoding to continue after the first validation
  error (`binary-validation.md` §2.10). The orchestrator ruled that a
  category mismatch is a warning, so swashm stops at once. Decode-only mode
  stays possible later: it is the same loop with the type rules switched
  off.

### 5.3 Limits

| Limit (default) | Enforced where | Why it is safe |
|---|---|---|
| module ≤ 1 GiB | `sw_load` entry | bounds every offset to 31 bits |
| every vector count | before allocating | count ≤ bytes remaining (each element needs ≥ 1 byte) **and** ≤ its config limit, computed in 64-bit, so allocation stays O(input) |
| types, functions, imports, exports, globals, tags ≤ 10^6; data segments, tables ≤ 10^5; memories ≤ 100 | section decoders | JS API values (`binary-validation.md` §2.7) |
| params, results ≤ 1,000 | type section | bounds call-site and label work |
| locals ≤ 50,000 including params | sum of local groups, in 64-bit | rejects `(local 0xffffffff i32)` before any allocation ("too many locals") |
| body ≤ 7,654,321 bytes | code section | bounds per-function scratch (§3.2) |
| **frame ≤ 65,535 slots** | end of each body: `P + 3 + L + max temps` | u16 operand fields. The suite needs about 1,100, but 50,000 v128 locals would need 100,000 slots, so this is `SW_UNSUPPORTED` ("function frame too large"), not invalid |
| table minimum ≤ 10^7 elements | table and import decoders | a maximum is only an upper bound (`table.wast` validates `0 0xffff_ffff`); only the minimum allocates |
| memory pages ≤ 65,536 (i32 memory) | validation rule | spec-mandated ("memory size must be at most 65536 pages (4GiB)") |
| region cost ≤ 65,535 | translator | splits long regions with an explicit charge (§7.7); not an error |
| **validation work ≤ 64 × input + 2^20 units** | counter in the translator | backstop against every superlinear corner left (§5.4); a real module uses about 1-3 units per byte |

Control nesting depth, `br_table` size and operand stack height need no
separate limits. Each costs at least one input byte per unit, and the
stacks are sized from the body length.

### 5.4 The algorithm, unreachable code, and linear bounds

The type rules are the spec appendix algorithm (`spec-2.0/document/core/
appendix/algorithm.rst`, and 3.0's version once subtyping arrives):

- an operand stack of `ValType`;
- a control stack of frames `{opcode, start types, end types, height,
  unreachable}`;
- unreachable code typed with the polymorphic stack: popping past a
  frame's height in an unreachable frame yields `VT_BOT`.

The `Ctl` frame extends this with the translator's label state (§6.4).

**Dead code.**

- After `br`, `br_table`, `return`, `unreachable` (and in 3.0 `throw`,
  `throw_ref`, `return_call*`), the frame is marked unreachable. Its stack
  is cut to `height`, and the translator stops emitting.
- Validation continues, including in nested blocks: they push frames but no
  labels, patches or IR.
- At an `end`, the code after it is live if the fall-through was live
  **or** some live branch targeted the label. `ctl.reached` is set when a
  branch is emitted.
- For `if` without `else`, the false edge always reaches the `end`.

**Linear work**, by construction:

| Step | Cost |
|---|---|
| decode, type rule, translation rule per instruction | O(1) amortized |
| alias materialization (§6.5) | each `local.get` alias is materialized at most once |
| forward-branch patching | each branch patched once, through its own displacement field |
| fuel-region fields | each finalized once, when its later region closes (§7.7) |
| 2.0 `br_table` | O(targets): each target is an arity check plus `rseq`/`pseq` id compare against the default target. Stack types are checked once against the default's sequence. |
| 3.0 `br_table` (subtyping) | each *distinct* label sequence is checked once per `br_table`. A stamp on the interned sequence skips repeats. |
| export names, rec groups, type interning | hash tries, O(bytes) |

Two corners can still go superlinear on hostile input: unreachable-code
`br_table` against many distinct long sequences, and chains of
`block (type $t)` re-checking 1,000 parameters per 2 bytes. Both charge a
**work counter**:

- each byte and each type comparison costs one unit;
- past 64 × input + 2^20 units, the load fails with `SW_UNSUPPORTED`
  ("validation work limit").

Real code stays at 1-3 units per byte, so this only makes the time bound
unconditional.

**Linear memory.**

- Perm use is O(input). Section arrays are proportional to validated
  counts. IR is at most about 32 bytes per body byte, plus 8 per
  `br_table` target, plus one copy per `local.get`.
- Scratch per body is O(body length).
- Nothing is retained across bodies except the IR.

### 5.5 Feature gating

The opcode table (`src/valid.cpp`) is generated once from `opcodes.tsv` and
`simd-ops.tsv` and committed to the repository. Each row holds:

- the opcode;
- the immediate kind;
- the type signature in compact form;
- the feature bit;
- flags (traps, memory access, control).

A disabled feature makes its opcodes illegal ("illegal opcode", malformed).
Its encodings fall back to the 2.0 interpretation: a nonzero memory index
byte is "zero byte expected", and limits flags above 1 are malformed. So a
2.0-only configuration produces the 2.0 suite's verdicts, including the 29
that change under 3.0.

## 6. Translator and IR

### 6.1 Instruction encoding

```
Every IR instruction is 16 bytes, 8-byte aligned, plus 0..n 8-byte extension words.

  +0   i32  h      handler offset: label address - anchor label address
  +4   u16  a      destination slot (value producers), or first operand
  +6   u16  b      first source slot, or a 16-bit immediate
  +8   u16  c      second source        |  +8  i32 imm32: immediate, displacement or memarg offset
  +10  u16  d      third source         |
  +12  i32  x      second immediate: a branch's fuel delta, a count, a type index
  +8   u64  imm64  overlays +8..+16: a 64-bit immediate or a pointer (FuncCode*, ...)
```

| Format | Fields | Used by |
|---|---|---|
| `DA` | a=dst, b=src | unary ops, conversions, `copy`, `ref.is_null` |
| `DAB` | a=dst, b, c | binary ops and compares, register-register |
| `DABC` | a=dst, b, c, d | `select dst, t, f, cond`; scaled-index loads (`d` = shift) |
| `DAI` | a=dst, b=src, imm32 | integer binary ops with an immediate; loads `dst, addr, offset` |
| `SAI` | a=addr, b=value, imm32 | stores |
| `DK` | a=dst, imm64 | `const64` |
| `DAK` | a=dst, b=src, imm64 | f32/f64 binary ops with a constant operand |
| `BR2` | a, b, disp32, fuel32 | fused compare-and-branch |
| `BRI` | a, imm16 in b, disp32, fuel32 | compare with immediate and branch; `brz`, `brnz` |
| `J` | disp32, fuel32 | `br` |
| `CALL` | a=base, ptr64 | direct call (`FuncCode *`) |
| `CALLX` | a=base, imm32=funcidx | call through `inst->funcs` (imports) |
| `CALLI` | a=base, b=index slot, imm32=table, x=type index | `call_indirect` |
| `RET` | a=src, b=slots, c=P | returns |
| `MOVE` | a=dst, b=src, c=slots | span move (memmove semantics) |
| `TAB` | a=index, b=src, c=slots, x=count; then count+1 words `{i32 disp; u16 dst; u16 fuel}` | `br_table` |
| `FUEL` | x=cost | explicit charge point (§7.7) |
| `M24` | as `DAI`/`SAI`, plus a word `{u32 memidx; u32 _}` | 3.0 multi-memory accesses |
| `W24` | a, b, plus a word `u64 offset` | 3.0 memory64 accesses |
| `V32` | a=dst, b, c, plus 16 bytes | `v128.const`, `i8x16.shuffle` |

- **Handler offsets.** `run()` holds the static label table
  `static const void *const labels[] = {&&L_NOP, ...}`. Called in init
  mode, with a null exec, it returns the table, so there is no global
  state.
  - Each `sw_load` turns the table into a scratch array of
    `(char *)labels[op] - (char *)labels[0]` offsets, about 3 KB, and the
    encoder stores 32-bit offsets.
  - The numbers are only valid for the running binary. That is fine:
    modules are not serialized. A serialized form would store opcodes and
    relocate them at load.
- **Uniform destination.** Every value producer has its destination at +4,
  so retargeting and fusion patch one field without knowing the format.
- **The encoder API is the only code that knows the layout:**
  `emit_da(x, op, d, a)`, `emit_dai(x, op, d, a, imm)`,
  `emit_br2(x, op, a, b)`, which returns a patch position, and so on.
  Handlers read fields only through `always_inline` accessors
  (`A`, `B`, `C`, `IMM`, `X`, `IMM64`).
- **Why 16 bytes with a 4-byte handler.** The 12-byte payload holds every
  hot fused form:
  - compare-branch with a full 32-bit displacement *and* a 32-bit fuel
    delta;
  - `const64`;
  - `f64.mul d, a, #k`;
  - a call with an 8-byte pointer;
  - a scaled-index load.

  Measured, CG4 is as fast as or faster than 8-byte handler addresses
  (§0.3.2), with 4 more payload bytes. The layout is identical on 32-bit
  hosts.

### 6.2 Frame layout and operands

```
fp[0 .. P)            parameters: the caller's argument slots; results return to fp[0 .. R)
fp[P .. P+3)          frame record: return ip, caller fp, caller instance (written by the call)
fp[P+3 .. P+3+L)      declared locals, zeroed by the call
fp[S0 .. frame)       operand-stack temps, S0 = P+3+L; an entry's home slot is
                      S0 + the total width (in slots) of the entries below it
```

- Operands are u16 slot indices. `lslot[x]` maps local index → slot (a
  prefix sum of widths: v128 is 2) and lives in scratch during
  translation.
- **Slot = depth.** An operand-stack entry always has the same home slot.
  So:
  - block results and loop parameters have fixed spans;
  - no register allocation is needed;
  - the translator stays linear.
- **The record is unforgeable.** No IR operand ever names a slot in
  `[P, P+3)`. Every `emit_*` asserts `s < P || s >= P+3` in debug and fuzz
  builds. Only the call, return and tail-call handlers touch the record.
  Linear-memory accesses cannot reach the value stack: memory is a
  separate, bounds-checked block.

### 6.3 Constants

- **Integer constants** become `E_CONST` entries on the virtual stack. The
  consumer takes them as an immediate:
  - i32 ops: imm32;
  - i64 ops: imm32 sign-extended, when the value fits;
  - fused branches: imm16;
  - value-producing compares: imm32.

  Commutative ops swap operands; compares invert (`k < x` → `x > k`);
  `x - k` becomes `x + (-k)` for integers.
- **Float constants** use the `DAK` forms. Every f32/f64 binary op has
  `op d, a, #k`, and `sub`/`div` also have `op d, #k, a`. The immediate is
  a full 64-bit pattern, so NaN payloads survive.
- **Materialization** happens when no form fits (a constant on the left of
  `i64.shl`, a constant argument, a constant stored to memory):
  `const32 d, imm` or `const64 d, imm64` into the entry's home slot.
  `v128.const` is 32 bytes.
- Rejected:
  - **A frame constant pool** (research's version 2). It costs a per-call
    copy and a pre-scan to size the pool. Immediate forms remove the same
    dispatches with neither.
  - **Constant folding.** LLVM output almost never has foldable pairs, and
    every fold is a place for a host-dependent float bug. Integer folding
    could be added later behind the same `E_CONST` entries.

### 6.4 Virtual stack and control frames

```cpp
enum : u8 { E_TEMP, E_LOCAL, E_CONST };

struct VEntry {           // one operand: validator type plus translator location
    ValType type;
    u8      kind;         // E_TEMP: in slot; E_LOCAL: alias of a local; E_CONST: in cval
    u16     slot;         // home slot, S0 + depth in slots
    u16     src;          // where to read it now: slot, or the local's slot
    i32     local;        // E_LOCAL: which local
    i32     next;         // E_LOCAL: next older alias of the same local, -1 at the end
    u64     cval;         // E_CONST: the value (v128: index into a side table)
};

enum : u8 { C_FUNC, C_BLOCK, C_LOOP, C_IF, C_ELSE, C_TRY };

struct Ctl {              // one control frame, shared by validator and translator
    u8         op;
    b32        unreachable;  // validator: the rest of this frame is dead
    b32        reached;      // translator: some live branch targets the label
    i32        height;       // operand stack height at entry, in entries
    u16        base;         // slot of the label's values
    FuncType  *bt;           // block type: params and results (one ValType packs into a static type)
    i32        seq;          // interned id of the label types: rseq, or pseq for a loop
    i32        patch;        // forward branches awaiting this label, threaded through their disp32
    i32        head;         // C_LOOP: IR position of the header
    i32        ifbranch;     // C_IF: position of the branch to the else/end label
    i32        region;       // fuel region of the label (§7.7)
    i32        pos;          // fuel: cost from the region start to the label
};

struct Xlat {             // translator state for one body
    Emit     e;
    VEntry  *stk;  i32 nstk;     // sized from the body length (§3.2)
    Ctl     *ctl;  i32 nctl;
    i32     *lhead;              // per local: newest alias entry, -1 if none
    i32     *aliases; i32 naliases;  // entries that were aliases when pushed, in stack order
    i32      last, prev;         // positions of the last two emitted instructions, -1 after a label
    // fuel regions, line table, work counter, ...
};
```

### 6.5 Locals: aliasing and retargeting

- **`local.get x`** pushes `E_LOCAL(x)` and emits nothing. It links the
  entry into `x`'s chain (`next = lhead[x]; lhead[x] = idx`) and onto
  `aliases`. Entries pop in LIFO order and chains are newest-first, so
  popping an alias unlinks the chain head in O(1).
- **`local.set x`**:
  1. **Materialize `x`'s chain:** each alias still on the stack gets
     `copy home, lslot[x]` and becomes `E_TEMP`. Each alias is materialized
     at most once, so this is amortized O(1).
  2. **Store the value:**
     - **TEMP produced by the last instruction, no label since:**
       retarget. Patch that instruction's +4 field to `lslot[x]`. If step 1
       emitted copies after the producer, *hoist* first: lift the producer
       out, emit the copies, re-emit the producer with the new
       destination. This is safe because the copies read `x` and write
       alias home slots, and the producer neither reads those slots nor
       writes `x`'s old value.
     - **CONST:** `const lslot[x], k`.
     - **`E_LOCAL(y)`:** `copy lslot[x], lslot[y]`.
     - **Otherwise:** `copy lslot[x], slot`.
- **`local.tee x`** does the same, then pushes `E_LOCAL(x)`: the value
  stays aliased, at no cost.
- **Block entry** (`block`, `loop`, `if`, `try_table`) materializes every
  entry on `aliases` that is still an alias, plus the block's parameters
  that are constants. Without this, a copy emitted inside one arm would
  leave the other arm's path with a stale temp (wasm3's
  `PreserveArgsAndLocals` rule; `interpreters.md` §1.4, §4.6).
- **Calls do not break aliases.** Wasm cannot modify a caller's locals, and
  callee frames sit above the caller's live slots.

The dynamic model (§0.3.6) shows what this buys: `local.get` is 25% of
executed instructions and `local.set`/`local.tee` 12.4%, almost all of
which become zero dispatches.

### 6.6 Control flow and values

- **Labels.** A block's or `if`'s label values are its results; a loop's
  are its parameters. They occupy `[base, base + slots)`, where `base` is
  the home slot of the first block parameter, or of the entry that would
  be pushed next.
- **`br L` with n values.**
  - The values are the top n entries. Aliases and constants among them are
    materialized *directly into* their destination slots.
  - Temps not already at `base` move with one `move base, src, slots`.
  - Then `br`.
  - In the common case, a value computed at the right depth, nothing moves.
- **`br_if L`.**
  - With no values to move: one fused compare-branch, or `brnz cond`.
  - Otherwise: an inverted branch around `move; br`, which costs only on
    the taken path.
- **`br_table`.**
  - Layout: header, then count+1 entries `{i32 disp, u16 dst, u16 fuel}`.
  - Every target moves the same span (`src`, `slots`), since all labels
    have equal arity and slot widths. Only `dst` differs.
  - Size is O(targets), with no stubs and no deduplication. That handles
    `br_table.wast`'s 16,150 targets in 129 KB of IR.
- **`if`.**
  - A preceding compare (or `eqz`) is fused into an *inverted* branch to
    the else/end label; otherwise `brz cond`.
  - At `else`: if the then-arm can fall through, its results are already
    at `base` (slot = depth), so emit `br end`. Then restore the virtual
    stack to the `if`'s parameters.
  - `if` without `else` has type `[t*]→[t*]`, so the false edge needs no
    code (`interpreters.md` §3.8).
- **`end`.** Bind the label: patch its forward list and set
  `last = prev = -1`, which closes the fusion window. Liveness after
  `end`: §5.4.
- **`return`** and the function's final `end` emit `ret` (§6.7).

### 6.7 Calls and returns

| Wasm | IR | Notes |
|---|---|---|
| `call f` (same module) | `CALL base, FuncCode*` | the callee's code is shared, so the pointer is instance-independent |
| `call f` (imported) | `CALLX base, funcidx` | `inst->funcs[funcidx]`: Wasm in any instance, or a host function |
| `call_indirect t, tab` | `CALLI base, idx, tab, t` | bounds, null and type checks (§7.5) |
| `return_call*` (3.0) | `TCALL`, `TCALLX`, `TCALLI` | reuse the frame (§7.4) |
| `call_ref` (3.0) | `CALLR base, ref` | null check, then the `CALLX` path |
| `return`, final `end` | `RET0`, `RET1 src`, `RETN src, slots`, `RETP` | `c` = P, so the handler finds the record |

- **Arguments** are the top entries. They are materialized into their home
  slots, and `base` is the first one's slot. Results come back as
  `E_TEMP` entries at `base..`, so slot = depth still holds.
- The caller's frame size accounts for `base + max(param slots, result
  slots)`. The callee's record and locals overlay dead caller temps above
  that.
- **`RETP` (results in place).** When the function's last value-producing
  instruction feeds the final `end` or `return` directly, the translator
  retargets it to slot 0 and emits `RETP`, which moves nothing. The
  condition is `R ≤ P`, so results never touch the record. Results above P
  (or P = 0) use `RET1`/`RETN`, which read the record *before* writing
  results.

### 6.8 Memory instructions

- **The memarg offset is always in the instruction:**
  `LOAD32 d, addr, #off` (`DAI`), `STORE32 addr, val, #off` (`SAI`). The
  alignment hint is validated and then ignored. The bounds check is §7.6.
- **Memory index:** memory 0 uses the 16-byte forms. Index k > 0 (3.0) uses
  the `M24` variants, which load `inst->mems[k]` per access.
- **memory64 (3.0):** `W24` variants, with a u64 offset and the
  overflow-safe check.
- **Bulk operations** (`memory.fill/copy/init`, `table.*`) are single
  instructions. They charge their dynamic fuel *before* any side effect, so
  stopping there is resumable. Then they bounds-check, then do the work
  with `__builtin_memmove`/`memset`.

### 6.9 Superinstructions: plan and rules

| Prio | Fusion | Evidence |
|---|---|---|
| v1 | `local.get` alias; `local.set`/`tee` retarget; integer `ri` and float `rk`/`kr` forms; compare+branch (`rr`, `ri16`, `eqz`/`nz`, inverted for `if`); call fused with entry; `RETP` | dispatch model 0.46 per Wasm instruction (§0.3.6); `local.get` 25%, `const` 17.8%, set/tee 12.4% of executed instructions |
| 1 | two-register and scaled-index address: `load d, [a + b] + off`, `load d, [a + (b << k)] + off`, and stores | `add → f64.load` 2.5%, `add → store8` 2.0%, `add → shl` 2.2% of pairs. The fused form also removes a store-forwarding round trip on the address (§0.3.2). Wasm wraps the address add mod 2^32, so the handler computes `(u32)(a + (b << k))`, then adds `off` without wrapping. |
| 1 | `select` fused with a compare | branchless LLVM idioms |
| 1 | f32/f64 compare+branch, both polarities (NaN makes `!(a<b)` differ from `a>=b`) | mandel, nbody escape tests |
| 2 | load-op: `f64.mul d, a, [b + off]` | `f64.load → f64.mul` 1.5% |
| 2 | store immediate; `i32.add` + `local.tee` + compare-branch for loop induction | init code; loop latches |
| 2 | specialized call entries (no locals, ≤ 4 locals) | fib, recursion |
| 3 | profile-picked pairs from a counting build (`SWASHM_PROFILE` counts handler pairs) | measure first |

**Peephole mechanism.** `last` and `prev` are the positions of the last two
emitted instructions. A temp produced by `last` and popped now has no other
reader, because every stack value is consumed exactly once. So rewriting
`prev`+`last`+current into one fused instruction at `prev`'s position is
always safe. Binding a label resets both.

**Admission rule.** A new fused handler must meet all of these:

1. it is at least 1% of dynamic pairs in the kernel set or a real program;
2. it removes a dispatch, *and* ideally a slot round trip on a dependence
   chain;
3. it fits 16 bytes;
4. it adds a test to the smith generator's pattern list (§9.4).

### 6.10 SIMD in the IR

- A v128 occupies two consecutive slots, of any parity. Operands name the
  first slot; handlers `__builtin_memcpy` 16 bytes into a vector-extension
  type and back.
- Lane operations carry the lane in `c`. `i8x16.shuffle` and `v128.const`
  carry 16 bytes in the `V32` form. `v128.load`/`store` use the memory
  forms.
- There is a `select_v128`: 2.0's untyped `select` accepts vectors.

### 6.11 IR examples

**1. A loop summing an array**, as LLVM emits it (rotated loop):

```wat
(func $sum (param $a i32) (param $n i32) (result i32)
  (local $s i32) (local $i i32)
  (block $done
    (br_if $done (i32.le_s (local.get $n) (i32.const 0)))
    (loop $top
      (local.set $s (i32.add (local.get $s)
        (i32.load (i32.add (local.get $a) (i32.shl (local.get $i) (i32.const 2))))))
      (br_if $top (i32.lt_s (local.tee $i (i32.add (local.get $i) (i32.const 1)))
                            (local.get $n)))))
  (local.get $s))
```

P = 2 (`a`=0, `n`=1), record 2-4, L = 2 (`s`=5, `i`=6), S0 = 7.

```
pos  IR                                        fuel delta
  0  BR_LE_SI    n(1), #0      -> 80 L_done    -16   le_s+br_if fused; the taken edge refunds the loop
 16  LOAD32_IDX  t8, [a(0) + i(6)<<2] + 0            L_top. shl+add+load fused (prio 1)
 32  ADD         s(5), s(5), t8                      the add, retargeted by local.set $s
 48  ADDI        i(6), i(6), #1                      retargeted by local.tee $i; i stays aliased
 64  BR_LT_S     i(6), n(1)    -> 16 L_top     +16   lt_s+br_if fused; the back-edge pays one iteration
 80  RET1        s5, P=2                             L_done; s is read in place (alias)
```

- **Per iteration:** 4 dispatches for 16 Wasm instructions, one fuel
  check, and no loads or stores of temporaries except `t8`.
- **Fuel:** the entry region runs from function start to `RET1`:
  4 + 16 + 1 = 21 = `FuncCode.fuel`, charged by the call.
  - Back-edge: C(L_top) − C(after br_if) = 17 − 1 = +16.
  - Early exit: C(L_done) − C(after the first branch) = 1 − 17 = −16.

**2. `br_table` carrying a value to targets with different heights**

```wat
(func $pick (param $x i32) (param $y i32) (result i32)
  (local.get $y)                                ;; depth 0, stays below the blocks
  (block $a (result i32)
    (block $b (result i32)
      (i32.mul (local.get $x) (i32.const 3))    ;; the carried value, depth 1
      (br_table $b $a 2 (local.get $x)))        ;; 2 = the function's own label
    (i32.add (i32.const 10)))                   ;; $b lands here
  (i32.sub))                                    ;; y - value
```

P = 2 (`x`=0, `y`=1), record 2-4, L = 0, S0 = 5.

```
pos  IR
  0  COPY      s5, y(1)                       block entry materializes the alias of y
 16  MULI      s6, x(0), #3                    the carried value, at $b's base
 32  BR_TABLE  idx=x(0), src=s6, slots=1, count=2
 48    [0] disp=+40 -> L_b    dst=s6  fuel=3   dst == src: no move
 56    [1] disp=+56 -> L_a    dst=s6  fuel=1
 64    [2] disp=+72 -> L_ret  dst=s5  fuel=0   default: function label, moves s6 -> s5
 72  ADDI      s6, s6, #10                     L_b
 88  SUB       s5, s5, s6                      L_a
104  RET1      s5, P=2                         L_ret
```

- The index is read in place from `x`'s slot (an alias needs no copy).
- Region costs:
  - entry: 6 (`get y`, `get x`, `const`, `mul`, `get x`, `br_table`);
  - `L_b`: 3 (`const`, `add`, `sub`);
  - `L_a`: 1;
  - `L_ret`: 0.
- The handler:

```cpp
OP(BR_TABLE) {
    u32       n = (u32)X;                           // count; entries = count + 1
    u32       i = (u32)fp[A];
    const u8 *e = ip + 16 + 8*(i<n ? i : n);
    i64       k = load16(e+6);                      // fuel for the target region
    if ((fuel -= k) < 0) {
        fuel += k;
        goto nofuel;                                // ip still at BR_TABLE: re-executable
    }
    u16 dst = load16(e+4);
    if (dst != B) {
        moveslots(fp+dst, fp+B, C);
    }
    NEXT(load32(e));                                // displacement from this instruction
}
```

**3. A call**

```wat
(func $caller (param $p i32) (result i32)
  (i32.mul (call $sq (i32.add (local.get $p) (i32.const 1))) (i32.const 2)))
(func $sq (param $v i32) (result i32)
  (i32.mul (local.get $v) (local.get $v)))
```

```
$caller: P = 1 (p=0), record 1-3, S0 = 4; FuncCode.fuel = 6
  0  ADDI   s4, p(0), #1        argument, at the call base
 16  CALL   base=s4, &sq         result comes back in s4
 32  MULI   s4, s4, #2
 48  RET1   s4, P=1

$sq: P = 1 (v=0), record 1-3; FuncCode.fuel = 3
  0  MUL    v(0), v(0), v(0)    retargeted to slot 0 (R=1 <= P=1: the record is untouched)
 16  RETP   P=1                  results already in place
```

```cpp
OP(CALL) {                                         // a = base, +8 = FuncCode*
    FuncCode *f   = (FuncCode *)loadptr(ip+8);
    u64      *nfp = fp + A;
    if (nfp + f->frame > stackend) {
        TRAP(SW_TRAP_STACK_EXHAUSTED);
    }
    i64 k = f->fuel;                               // the callee's entry region
    if ((fuel -= k) < 0) {
        fuel += k;
        goto nofuel;                               // nothing written yet: re-executable
    }
    u64 *rec = nfp + f->nparam;
    rec[0] = (u64)(uintptr_t)(ip + 16);
    rec[1] = (u64)(uintptr_t)fp;
    rec[2] = (u64)(uintptr_t)inst;
    for (i32 i = 0; i < f->nlocal; i++) {
        rec[3+i] = 0;
    }
    fp = nfp;
    ip = f->code;
    NEXT(0);
}

OP(RETP) {                                         // a = P; results already at fp[0..R)
    u64        *rec   = fp + A;
    SwInstance *rinst = (SwInstance *)(uintptr_t)rec[2];
    ip = (const u8 *)(uintptr_t)rec[0];
    fp = (u64 *)(uintptr_t)rec[1];
    if (rinst != inst) {                           // returning across instances
        inst = rinst;
        RELOADMEM;                                 // mem, memsize from inst->mems[0]
    }
    NEXT(0);
}
```

### 6.12 Rejected alternatives

- **Stack IR / in-place interpretation.** Each `local.get`, `const` and
  `local.set` would be a dispatch: about 2.2x the dispatches of §0.3.6.
- **8-byte cells with variable-length instructions** (1-cell unary ops).
  They are denser, but fused branches need 12 payload bytes, and mixed
  lengths complicate patching. 16 bytes per instruction at 0.46 per Wasm
  instruction is about 7.4 IR bytes per Wasm instruction, which is
  acceptable.
- **A TOS register.** The chain measurements show the cost of slot round
  trips (§0.3.2), but caching one value multiplies handler variants (wasm3:
  about 10 per op). Fusion attacks the same latency where it matters.
  Revisit only for f64 dependence chains after profiling.
- **A 4-byte handler offset relative to each instruction.** It saves
  nothing over an anchor, and it would break the position-independence that
  hoisting and retargeting rely on.

## 7. Interpreter

### 7.1 Dispatch

```cpp
// The interpreter. One function, so the hot state stays in registers across
// every handler. Returns SW_OK (at EXIT), SW_TRAP, SW_OUT_OF_FUEL or
// SW_YIELD. All other state lives in ex.
// Init mode (labelsout != 0) only returns the label table.
static SwStatus run(SwExec *ex, const u8 *ip, u64 *fp, SwInstance *inst,
                    const void *const **labelsout)
{
    #define X(name, fmt) &&L_##name,
    static const void *const labels[] = {
        #include "ops.inc"
    };
    #undef X
    if (labelsout) {
        *labelsout = labels;
        return SW_OK;
    }

    char     *anchor   = (char *)labels[0];
    u8       *mem      = 0;
    u64       memsize  = 0;
    i64       fuel     = ex->fuel;
    u64      *stackend = ex->stackend;
    SwTrapCode trapcode = SW_TRAP_NONE;
    RELOADMEM;                                   // mem, memsize from inst->mems[0], if any

    #define OP(name)    L_##name:
    #define DISPATCH    goto *(void *)(anchor + load32(ip))
    #define NEXT(n)     do { ip += (n); DISPATCH; } while (0)
    #define TRAP(c)     do { trapcode = (c); goto trap; } while (0)
    #define SYNC        (ex->fuel = fuel, ex->ip = ip, ex->fp = fp, ex->inst = inst)
    #define RELOADMEM   do { SwMemory *m0 = inst->mems ? inst->mems[0] : 0;      \
                             mem = m0 ? m0->base : 0;                             \
                             memsize = m0 ? m0->size : 0; } while (0)
    DISPATCH;

    #include "h_ctl.inc"
    #include "h_int.inc"
    #include "h_float.inc"
    #include "h_mem.inc"
    #include "h_ref.inc"
    #include "h_simd.inc"

  nofuel:                                        // ip is at the charging instruction
    SYNC;
    return ex->depth==1 ? SW_OUT_OF_FUEL : settrap(ex, SW_TRAP_OUT_OF_FUEL);
  trap:
    SYNC;
    return settrap(ex, trapcode);
}
```

**Why computed goto, not `musttail`,** at equal speed (§0.3.2):

- **It works everywhere.** It covers every GCC/Clang target: all PowerPC
  (the big-endian test host), MIPS, ppc64le without power10, ppc32 `-fPIC`
  (verified, §0.3.5), and i686, where cdecl `musttail` passes every argument
  on the stack. There is no slower trampoline fallback to build, test and
  keep correct.
- **More registers for state.** Locals give the compiler registers for
  `fuel`, `memsize` and `stackend`. Four handler arguments cannot carry
  them on Win64 (4 register arguments) or i386 (none).
- **Calls are fast on clang:** 0.59 ns vs 1.18 for MT (§0.3.2).
- **The costs, accepted:**
  - one giant function: 2.3 s GCC compile time for 575 handlers;
  - no per-handler templates: shared logic goes in `static`
    `always_inline` helpers;
  - clang's dispatch merging, fixed by flags and guarded by a CTest (§1.4).
- **Hedge.** Handlers are written only against the macros (`OP`, `NEXT`,
  `TRAP`, `A`/`B`/`C`/`IMM`/`X`, `MEMSIZE`, `SYNC`, `RELOADMEM`). The same
  bodies compile as `musttail` functions, exactly as `big.cpp` does, if a
  future measurement ever favors that. Only one mechanism ships.

### 7.2 Hot registers

| Local | Holds | Changes at |
|---|---|---|
| `ip` | current instruction | every dispatch |
| `fp` | frame base | call, return |
| `inst` | current instance | cross-instance call and return |
| `mem` | memory 0 base | `memory.grow`, host calls, instance switches |
| `memsize` | memory 0 size in bytes | same |
| `fuel` | remaining fuel | taken branches, calls, bulk operations |
| `stackend` | value stack limit | never during a run |
| `anchor` | handler base | never (often rematerialized from a PC-relative address) |

That is 8 values. x86-64 and aarch64 keep them all in registers (verified in
clang's aarch64 output: `fp` in x20, `ip` in x22/x23, the anchor in x21,
fuel in x23). i686 spills some, and correctness does not depend on it.

### 7.3 Frames, with no native recursion

```
caller frame                       callee frame (fp' = fp + base)
[ params | rec | locals | temps .. | args ................................ ]
                                   [ params | rec | locals | temps ........ ]
                                     0..P'   P'..P'+3
```

- **One value stack.** Wasm calls never recurse natively: a call is a
  handler that rewrites `fp` and `ip`.
- **The record lives in the callee's frame** at `fp[P..P+3)`:
  `{return ip, caller fp, caller instance}`. The arguments are already the
  callee's parameters (slot = depth). So one bounds check covers the whole
  frame, record included, and there is no second stack pointer or limit.
  - Rejected: a separate record stack (research §4.5). It costs a register,
    a second check per call, and a third limit, for a robustness benefit the
    unforgeable-slot invariant (§6.2) already provides.
- **Entering from the host.** `ex->stub` holds two instructions,
  `ENTER base, SwFunc*` and `EXIT`.
  - `sw_call` writes the arguments at `ex->top` and points `ENTER` at the
    function. It then runs `run(ex, stub, ex->top, f->inst)`.
  - `ENTER` is the ordinary call path, so it does the stack check, the fuel
    charge and the record, with return ip = `EXIT`. A start function that
    cannot pay for its entry region suspends *at `ENTER`*, and resuming
    re-executes it.
  - `EXIT` syncs and returns `SW_OK`. Results are in `ex->top[0..R)`.
- **Every nested run has its own `EXIT`.** Frames nest, so the `EXIT` reached
  is always the one of the innermost `run()` activation.
- **Exec states:**
  - idle: `sw_call` allowed;
  - running at depth n: `sw_call` allowed only from host functions, which
    is reentry;
  - suspended: only `sw_resume` or `sw_cancel` allowed.

### 7.4 Call kinds and returns

| Handler | Path |
|---|---|
| `CALL` | §6.11: check stack, charge `f->fuel`, write record, zero locals, jump |
| `CALLX` | `f = inst->funcs[k]`. A host function goes to the shared host-call block. A Wasm function in the same instance takes the `CALL` path; another instance switches `inst` first and reloads `mem`/`memsize`. |
| `CALLI` | §7.5, then as `CALLX` |
| `CALLR` (3.0) | null check (`SW_TRAP_NULL_REFERENCE`), then as `CALLX` |
| `TCALL*` (3.0) | read the record into registers; check stack and fuel (nothing has moved yet, so it is re-executable); move arguments down to `fp[0..P')` (a forward copy is safe since dst < src); write the record at `fp[P']`; zero locals; jump. The frame is reused, so 10^6-deep tail recursion needs one frame. |
| `RET0/RET1/RETN/RETP` | read the record first, then write results to `fp[0..R)`; restore `fp` and `ip`; if `rinst != inst`, switch and reload. One compare decides the switch. |

- **Host calls share one out-of-line block** (one per interpreter, not per
  handler):
  1. `SYNC`, and set `ex->top = fp + base + max(P, R)`;
  2. call `f->host(&caller, f->user, fp + base)`;
  3. `RELOADMEM` and `fuel = ex->fuel`: the host may have grown memory,
     consumed fuel or reentered.

  `SW_OK` continues. `SW_YIELD`/`SW_OUT_OF_FUEL` suspend at the call (depth
  1) or trap with `SW_TRAP_OUT_OF_FUEL` (depth > 1). Anything else traps.
- **The Wasm call path for `CALLX`/`CALLI`** is a macro expanded in each
  handler, not a shared block. Each keeps its own indirect branch for
  prediction.

### 7.5 `call_indirect`

```cpp
OP(CALLI) {                                      // a = base, b = index slot, imm = table, x = type
    SwTable *t = inst->tables[IMM];
    u64      i = (u32)fp[B];
    if (i >= t->size) {
        TRAP(SW_TRAP_UNDEFINED_ELEMENT);
    }
    SwFunc *f = (SwFunc *)t->elems[i];
    if (!f) {
        TRAP(SW_TRAP_UNINITIALIZED);
    }
    if (f->type != inst->types[X]) {             // exec-canonical: a pointer compare,
        TRAP(SW_TRAP_INDIRECT_TYPE);             // even across modules (§4.3)
    }
    if (f->kind == FN_HOST) {
        HOSTCALL(f, A);
    }
    ENTERWASM(f, A);                             // switches instance if f->inst != inst
}
```

- Loads in order: `tables` → table → size and `elems` → function → type and
  `inst->types[x]`.
- No structural compare ever happens at runtime, including cross-module
  calls and 3.0 recursive types.

### 7.6 Bounds checks

```cpp
OP(I32_LOAD) {                                   // a = dst, b = address, imm = offset
    u64 ea = (u64)(u32)fp[B] + (u32)IMM;         // < 2^33: cannot overflow
    if (ea + 4 > memsize) {
        TRAP(SW_TRAP_MEMORY_OOB);
    }
    fp[A] = (u64)loadle32(mem + ea);             // memcpy; byte swap on big-endian hosts
    NEXT(16);
}
```

- One add, one compare and one branch against a register. Measured in the
  `mem` program (§0.3.2), loads and stores run at the dispatch-bound speed:
  0.48 ns, the same as ALU ops.
- **memory64 (3.0):**
  `__builtin_add_overflow(addr, off, &ea) || ea > size || size - ea < N`.
- **multi-memory (3.0):** variants load `inst->mems[k]`'s base and size.
- **Bulk operations** check the whole range before writing anything, as
  2.0 requires (traps happen before any byte changes).

### 7.7 Fuel: folded, prepaid, deterministic, resumable

**Cost model.**

- 1 per Wasm instruction, except `block`, `loop`, `end`, `else`,
  `try_table`, `nop` and `drop`, which cost 0 (they emit no work).
- `local.get` costs 1 even though it emits no IR, so fuel approximates
  executed instructions, independent of translation.
- Dynamic extras, charged before the work:
  - `memory.fill/copy/init`: `n >> 3` (bytes);
  - `table.fill/copy/init`: `n` (elements);
  - `memory.grow`: 8,192 per page, after the deterministic limit checks
    (a request beyond the maximum returns -1 free);
  - `table.grow`: 1 per element, likewise.
- Function entry adds `L >> 3` for zeroing locals.
- Host functions charge through `sw_caller_fuel`.

**Regions.**

- A region is a maximal straight run of IR from an entry point to the next
  *emitted* unconditional transfer (`br`, `br_table`, `ret*`, tail calls,
  `unreachable`, `throw*`). Conditional branches and labels do not end a
  region; control flows through them.
- Entry points: function entry, a label reached only by branches after a
  dead region, a catch landing (3.0), an explicit `FUEL` split.
- For a point p in region r, let C(p) = total(r) − cost(r.start..p): the
  cost from p to the region's end, assuming fall-through.
- Invariant: **whenever control arrives at p, C(p) has been paid.**

| Edge | Charge |
|---|---|
| fall-through | none: the prepaid amount flows on |
| call into f | `f->fuel` = C(f's entry); the caller's remainder is already paid |
| unconditional `br`, each `br_table` entry, `FUEL` split | C(target), ≥ 0 |
| conditional branch, **taken** | C(target) − C(fall-through), signed: a loop back-edge pays one iteration; an early exit refunds the skipped code |
| conditional branch, not taken | none |
| return | none: the caller's continuation was prepaid with its region |

Fuel never goes negative: a charge that would make it negative is not
applied. A refund never overflows: it returns part of an earlier charge.
Total consumption therefore equals the summed costs of executed
instructions. Only prepaid remainders lost to traps or exception unwinding
are lost (§11.4), and both are deterministic.

**One-pass computation in the translator.** Both C values are only known
once the regions involved close, so each fuel field records two pairs,
(target region, offset) and (fall-through region, offset), on the pending
list of whichever region closes later.

- When a region closes, its list resolves. It writes `total − pos`
  differences into the IR, or into `FuncCode.fuel` for region 0, or moves
  an entry to the other region's list.
- Each field is touched at most twice, so this is linear.
- The common case resolves at once: a backward branch whose target is in
  its own region gets delta = cost of the loop body, known when the branch
  is emitted.

**Cap.** When a region's cost reaches 65,535, the translator emits
`FUEL k`: it closes the region and opens a new one, and k = C(new region).
So every field fits: `FuncCode.fuel` and `br_table` entries are u16, branch
deltas i32. A straight-line function of a million instructions starts
running once 65,535 fuel is available, not 10^6.

**Stop and resume.** The charging handlers are re-executable. On
insufficient fuel they `goto nofuel` *before* any side effect:

- no branch taken;
- no span moved;
- no frame written;
- no bulk byte written.

`ip` still points at the instruction, and the operands are unchanged in
their slots, so `sw_resume` simply re-executes it. Nothing native needs
rebuilding, since all Wasm state is in arena memory. The stop location is
deterministic for a given swashm version and module (§0.2).

**Under host frames** (depth > 1), a stop cannot suspend. It becomes
`SW_TRAP_OUT_OF_FUEL`, which the host function propagates. That is never
"call stack exhausted".

**Unmetered** is fuel = `INT64_MAX`: the same code, about 3,000 years at
10^8 instructions per second.

### 7.8 Traps

- `TRAP(code)` jumps to the single `trap:` block, which syncs `ip`/`fp`
  and records the code.
- `sw_trap_info` computes the function (binary search over `FuncCode`) and
  the byte offset (decoding `lines`) lazily, only when asked.
- The value stack is abandoned and the exec becomes idle. There is nothing
  to unwind.
- Messages are static strings in the reference interpreter's wording.

### 7.9 Stack overflow and host reentry

- **Value stack:** one compare in each call handler (§3.5). It is
  deterministic.
- **Native stack:** only host reentry nests `run()`. `sw_call` checks
  `ex->depth < max_reentry` (default 32) and otherwise returns `SW_TRAP`
  with `SW_TRAP_STACK_EXHAUSTED`. A nested run starts at `ex->top`, above
  the host call's argument slots.
- Measured native frame of `run()`: 352 bytes (GCC `-O2`), 26.9 KiB (clang
  `-O0`, 575 handlers). The documented requirement is max_reentry ×
  (frame + host frame).

### 7.10 SIMD

- **Vector extensions only, in v1:** `typedef u32 u32x4
  __attribute__((vector_size(16)))` and its siblings, plus
  `__builtin_shufflevector` (GCC ≥ 12) for constant shuffles.
  - That is SSE2 on x86-64 baseline, NEON on aarch64, scalar elsewhere.
  - No target intrinsics until a benchmark shows a gap. Candidates: dynamic
    `swizzle` via `pshufb` under `__SSSE3__`; `popcnt`; `q15mulr`; dot
    products.
- **Explicit code where C semantics differ** (`simd.md`):
  - shift counts masked to the lane width;
  - saturating arithmetic;
  - min/max with Wasm's NaN and ±0 rules via integer masks;
  - `trunc_sat` lane-wise;
  - narrowing, extmul, extadd, and lane loads/stores.
- **Relaxed SIMD (3.0):** one deterministic choice per op, as in
  `simd.md` §3.5:
  - unfused `madd`;
  - `trunc_sat` semantics;
  - `swizzle` semantics;
  - `dot` with an unsigned, saturating second operand;
  - `dot_add` as `extadd_pairwise_s(dot) + c`.

  The same results on every host.
- **No NaN canonicalization** (orchestrator decision). A later optional
  deterministic mode would canonicalize at float-producing handlers, behind
  an exec flag tested only on NaN.

### 7.11 Undefined-behavior-free numerics

Every handler computes in integers or through bit casts. The recipes are
`execution.md`'s:

- **Division:** check for zero (trap), then `INT_MIN / -1` (`div_s`
  traps; `rem_s` yields 0 via `b == -1 ? 0 : a % b`).
- **Shifts** use the masked count; rotates are
  `a<<(b&31) | a>>(-b&31)`. `clz`/`ctz` special-case 0.
- **`popcnt`** uses SWAR where `__builtin_popcount` would call libgcc,
  which is allowed but slower.
- **Float→int** checks the range against an exact table first, then
  converts: NaN and out-of-range trap for `trunc` and saturate for
  `trunc_sat`.
- **`u64`→`f32`** uses the sticky-bit method, so it rounds once.
- **min/max:** an equal pair OR/ANDs the sign bits (±0 rules); NaN via
  `x + y`.
- **`abs`, `neg`, `copysign`** are bit operations, so payloads survive
  (`f32_bitwise.wast`).
- **Rounding** (`floor`, `ceil`, `trunc`, `nearest`) is integer code on the
  bit pattern. It uses `__builtin_floor` and friends only where an inline
  instruction is known: `__aarch64__`, `__SSE4_1__`, `__s390x__`,
  `_ARCH_PWR7`. On generic ppc32 those builtins are libm calls (measured).
- **sqrt:**
  - clang: `__builtin_elementwise_sqrt`;
  - GCC: `__builtin_sqrt` with `-fno-math-errno` enforced;
  - both only on targets with the instruction (`__SSE2_MATH__`,
    `__aarch64__`, `_ARCH_PPCSQ`, `__riscv_d`, ...);
  - elsewhere, a correctly rounded integer square root.

  The `symbols` CTest (§1.4) catches any miss.
- **x87 on i686.** It is excluded at compile time (`#error` without
  `__SSE2_MATH__`). The i386 ABI still returns `float`/`double` in x87
  `st(0)`, and loading a signaling NaN there quiets it. That is why every
  non-inlined helper takes and returns **bits** (`u32`/`u64`), never
  `float`/`double`. This is the orchestrator's "values as bits across every
  non-inlined boundary", applied inside the library too.
- **FP environment.** The FP environment (rounding mode, flush-to-zero) is
  a documented host precondition: nearest-even and no FTZ/DAZ. swashm does
  not save or restore MXCSR/FPCR.

### 7.12 Big-endian hosts

- Slots are host integers, so arithmetic is byte-order-agnostic.
- Linear memory is little-endian: `loadle32(p)` is `memcpy` plus
  `__builtin_bswap32` under `__ORDER_BIG_ENDIAN__`, and the same for
  stores.
- v128 slots hold the little-endian memory image. `v128.load`/`store`
  are plain copies, and bitwise ops need no swap. Lane-wise ops and lane
  access swap each lane to native order and back on BE only (`simd.md`
  option A).
- The spec suite runs on ppc32 BE under QEMU in CI (§9.6).

### 7.13 Debug builds (`-O0`)

- Correct by construction: computed goto has no tail-call requirement. The
  only native nesting is host reentry.
- Measured 5-7x slower than `-O2` (§0.3.4), so the spec suite takes
  seconds.
- Operand accessors are `always_inline`, which was worth 1.2-1.7x under
  clang `-O0`. Shared handler helpers are `always_inline` too.
- `-Og` is within 1.0-1.5x of `-O2` and is the recommended way to debug the
  interpreter.

## 8. Instantiation

### 8.1 Order of operations

```
sw_instantiate(ex, perm, m, imports, n, &inst, err)
  1. n == m->nimports, else SW_BADARG.
  2. Match imports, in order (no side effects):
       kind; owner exec (must be ex, or none); type (8.2).
       Mismatch -> SW_UNLINKABLE, err->index = i, "incompatible import type".
  3. size = instsize(m, &ex->cfg, imports): the instance struct and inline
     globals, index-space arrays, SwFunc objects, initial memory and table
     capacity, exported global cells, dropped bitsets, and an upper bound on
     new CanonType nodes. Check once (SW_NOMEM, no side effects), then carve.
  4. Canonical types: map each canonical module type to an exec CanonType
     (cached per module and exec, so later instantiations reuse the array).
  5. Memories and tables: zero the initial memory pages; fill the initial
     table elements with null.
  6. Function objects: one SwFunc per defined function; funcs[] spans the
     whole index space.
  7. Globals, in order: evaluate each initializer (iterative stack machine).
     2.0 allows imported globals and ref.func; 3.0 extended const adds
     arithmetic and earlier immutable globals. Exported globals get their
     SwGlobal cells.
  8. Element segments, in order:
       active:      evaluate the offset; if offset + count > table size, trap
                    ("out of bounds table access"); write the items; mark dropped.
       declarative: mark dropped.
  9. Data segments, in order: active ones as memory.init, then mark dropped;
     out of range traps ("out of bounds memory access").
 10. Start function: through ex->stub (ENTER/EXIT), like any call, so fuel
     stops, yields and traps behave as in sw_call.
```

- Steps 1-3 can fail without side effects: `SW_UNLINKABLE`, `SW_NOMEM`,
  `SW_BADARG`.
- Steps 8-10 can trap. A trap leaves earlier writes in place, including
  writes into *imported* tables and memories, and returns the incomplete
  instance in `*out` (§2).
- Step 3 gives back the unused tail of the reserved CanonType bound: the
  carve pointer becomes `perm->beg` at the end. Nothing else allocated from
  perm in between.

### 8.2 Import matching and subtyping

| Kind | Rule |
|---|---|
| function | `ext->func->type == inst->types[expected type]`: an exec-canonical pointer compare. 3.0 with declared supertypes (GC) uses the display check (§4.3). |
| table | element types equal (tables are mutable, so invariant); `is64` equal; limits: the import's *current* size ≥ expected min. If the expectation has a max, the import must have a max ≤ it. |
| memory | `is64` equal; limits as for tables, with the current size in pages (`imports.wast:570-578` links after growth) |
| global | mutability equal. 2.0: type equal. 3.0: immutable globals are covariant (`t <: expected`), mutable ones invariant. |
| tag (3.0) | canonical type equal |

The current size matters: `imports.wast` grows a memory to 2 pages and then
expects a `(memory 2)` import to link (`testing.md` §3.5). Matching reads
`mem->size`, not the declared minimum.

### 8.3 Partial initialization, `linking.wast`, and why nothing rolls back

`linking.wast` instantiates modules that write functions into an imported
table, then trap in a later segment. It then calls those functions through
the table. The orchestrator decided instantiation never rolls back. This
design makes that natural, not merely tolerated:

- Memories, tables, globals and function objects all exist before step 8.
  A function written into a shared table by a failed instantiation is fully
  callable afterwards.
- Arenas only grow, so the failed instance's objects stay valid until the
  caller resets the arena.

### 8.4 Link errors versus traps

| Outcome | When | Visible effects |
|---|---|---|
| `SW_UNLINKABLE` | a missing import (`sw_resolve`), wrong kind, wrong type, foreign exec | none |
| `SW_NOMEM` | `instsize` > arena space | none |
| `SW_TRAP` | segment bounds (steps 8-9), or a trap in the start function | earlier segment writes stay; `*out` is incomplete |
| `SW_OUT_OF_FUEL` / `SW_YIELD` | start function suspended | `*out` valid; complete after `sw_resume` returns `SW_OK` |

The spec runner maps these to `assert_unlinkable`, `assert_uninstantiable`
(trap) and `module`/`register`.

### 8.5 Cost

Instantiation does no translation and no validation. Its work is
O(imports + definitions + segment bytes), plus O(types) the first time a
module meets an exec. The research measured nothing here. The benchmark
harness adds an instantiate-and-call-once loop (§10.1), because many
embeddings create short-lived instances.

## 9. Testing

### 9.1 Unit tests (`test/unit.cpp`)

`unit.cpp` includes `swashm.cpp`, so it calls internals directly. It
covers:

- **LEB128 edges:** every malformed length, unused-bit and sign-extension
  case.
- **Numerics against references:**
  - **f32 `sqrt`, exhaustive:** the software path checked against hardware
    over all 2^32 inputs on the Mac, in seconds. The same for f32
    rounding.
  - **f64 versions:** 10^8 random inputs plus all specials.
  - **Truncation range tables** at each boundary ±1 ulp.
  - **u64 → f32** at rounding ties.
  - **min/max** on ±0 and NaN pairs.
- **`fma_canary`**, so a contracting build fails at once (§1.4).
- **Encoder** round trips: every format, field limits, and the
  record-zone assertion.
- **Fuel regions:** hand-written bodies with expected per-field deltas and
  entry costs, including the 65,535 split. Each is checked against a
  brute-force reference that counts executed instructions.
- **Canonical types:** structurally equal types from two modules intern to
  one pointer; different ones don't; a forced collision chain hits the
  limit.
- Export trie, sequence ids, dropped bitsets, `instsize` exactness.

### 9.2 Spec runner and CTest wiring

`test/spec.cpp` implements `testing.md`'s runner:

- a small JSON reader;
- commands: `module`, `register`, `action`, `assert_return` (NaN
  patterns, reference quirks: JSON funcref `"0"` means any non-null,
  externref `"0"` is non-null), `assert_trap`, `assert_exhaustion`,
  `assert_invalid`/`assert_malformed` (binary modules only; text modules
  are skipped), `assert_unlinkable`, `assert_uninstantiable`, and
  `assert_exception` (3.0);
- the `spectest` module:
  - `print*` functions that do nothing, so no output;
  - globals 666 / 666.6, as bits;
  - a funcref table 10..20;
  - a memory of 1..2 pages.

Policies:

- **Features.** The 2.0 suite runs with exactly `SW_FEATURES_2_0`. The 3.0
  suite runs with every implemented feature.
- **Fuel.** Each action gets 2^34 fuel. Running out is reported as its own
  failure, never as exhaustion.
- **Messages.** A category mismatch (malformed vs invalid) or a message
  prefix mismatch is a warning, not a failure (orchestrator).
- **Output.** `<file>:<line>: <command>: <detail>`, one summary line per
  file. Exit codes: 0 pass, 1 fail, 77 whole file skipped, 2 runner error.

```cmake
find_program(WAST2JSON wast2json)
function(swashm_spec tag dir flags features)
  file(GLOB_RECURSE wasts RELATIVE ${dir} ${dir}/*.wast)
  foreach(w IN LISTS wasts)
    if(SWASHM_SPEC_EXCLUDE AND w MATCHES "${SWASHM_SPEC_EXCLUDE}")
      continue()
    endif()
    string(REGEX REPLACE "\\.wast$" "" name "${w}")
    set(json ${CMAKE_CURRENT_BINARY_DIR}/${tag}/${name}.json)
    add_custom_command(OUTPUT ${json}
      COMMAND ${CMAKE_COMMAND} -DWAST2JSON=${WAST2JSON} -DIN=${dir}/${w}
              -DOUT=${json} "-DFLAGS=${flags}" -P ${CMAKE_CURRENT_SOURCE_DIR}/wast2json.cmake
      DEPENDS ${dir}/${w} ${CMAKE_CURRENT_SOURCE_DIR}/wast2json.cmake)
    list(APPEND jsons ${json})
    add_test(NAME ${tag}/${name} COMMAND swashm_spec --features ${features} ${json})
    set_tests_properties(${tag}/${name} PROPERTIES
      SKIP_RETURN_CODE 77 TIMEOUT 300 LABELS ${tag})
  endforeach()
  add_custom_target(${tag}_json ALL DEPENDS ${jsons})
endfunction()

set(SWASHM_SPEC_EXCLUDE "^gc/" CACHE STRING "spec files to skip (regex)")
if(WAST2JSON)
  swashm_spec(spec2 ${SWASHM_SPEC2_DIR} "" 2.0)
  swashm_spec(spec3 ${SWASHM_SPEC3_DIR} "--enable-function-references" all)
endif()
```

- `wast2json.cmake` writes `{"swashm_skip": "<reason>"}` when conversion
  fails. wabt cannot convert `try_table`/`tag` files; per `testing.md`,
  235 of 258 3.0 files convert with `--enable-function-references`, and
  `--enable-all` must never be used. The runner turns the stub into exit
  77, so the file shows as skipped, not failed.
- Seven 3.0 files do not convert: `exceptions/try_table`, `exceptions/tag`,
  `ref_null`, `type-rec`, `type-canon`, `type-equivalence` and
  `annotations` (`testing.md` §5.4). The plan for M6, when exceptions land,
  is `testing.md`'s option B: the reference interpreter writes
  `wasm -d x.wast -o x.bin.wast` (modules as binary), and `spec.cpp` gains a
  script-level S-expression reader of a few hundred lines. That is far less
  than a WAT parser. OCaml is needed on the Mac only; the outputs are copied
  to other hosts like the JSON. Hand-converted excerpts (option C) are the
  fallback.

### 9.3 Sanitizers

- **Debug** (default for development): the library is built with UBSan in
  trap mode, which needs no runtime and keeps the freestanding property.
- **`SWASHM_SANITIZE=ON`:** `-fsanitize=address,undefined
  -fno-sanitize-recover=all` on the library, tests and fuzzers.
  - The full 2.0 and 3.0 suites run under it at `-O1` on macOS and Linux
    aarch64.
  - The research measured `-O1` ASan+UBSan at 4-5x an uninstrumented
    `-O2` build, which is fine.
  - Computed goto has no `preserve_none`/ASan conflict.
- **Fuzzers** always build with ASan+UBSan. The execution fuzzer also has a
  variant with only UBSan, which runs about 3x more executions.

### 9.4 Fuzzing

**Load fuzzer (`fuzz/load.cpp`; libFuzzer and AFL++).**

1. Bytes → `sw_load`, with lowered limits so each input stays fast.
2. If it loads: synthesize imports from the import types (host functions
   returning zeros or trapping on a choice byte; memories, tables and
   globals of the right types).
3. Instantiate with fuel 10^5, then call every export with zero arguments
   and fuel 10^5 each.

Invariants:

- no sanitizer report;
- no hang: load is linear, run is fuel-bounded;
- the status is in its allowed set;
- the error offset is within `[0, len]`.

Seeds: every `.wasm` from the converted suites plus the benchmark kernels.
Dictionary: section ids, opcodes, prefix bytes.

**smith (`fuzz/smith.cpp`): a valid-module generator, in project style.**

```cpp
struct Smith {
    const u8 *p, *end;       // fuzzer bytes, read as a stream of choices (0 once exhausted)
    Buf       out;           // module being written
    u32       features;
    // model: types, functions, globals, tables, memories, segments
    // per function: typed operand stack and control stack, as in the validator
};
static i32 choose(Smith *s, i32 n);   // 0 <= r < n, consuming bytes
```

- **Bodies are type-directed.** At each step smith picks, from the *same
  opcode table the validator uses*, an instruction whose operands the
  modeled stack can supply, or opens or closes a block, loop, `if` or
  `try_table`.
- **Branches** target labels whose arity it first satisfies, and
  `br_table` gets random label sets.
- **Calls** go to existing functions; `call_indirect` uses small tables
  with mixed types, so all three trap kinds happen.
- **Memories are small** (1-4 pages), so out-of-bounds accesses are
  common.
- **Loops get counter idioms**, so most terminate, and fuel bounds the
  rest.
- **A pattern list** emits the idioms behind every fusion (compare+branch,
  scaled-index loads, tee chains, constants on both sides). Fused handlers
  are exercised on purpose, not by luck.
- New opcodes are covered automatically, because the table drives both
  validator and generator.

**Execution fuzzer (`fuzz/exec.cpp`).** A smith module runs every export
with fuel F. The observation is: status, results, trap code, a hash of
memories and globals, and fuel left.

| Invariant | Check |
|---|---|
| determinism | a fresh exec and a second run give identical observations |
| resume equivalence | the same call split into random fuel slices (1, 7, 1000, ...), resumed until done, gives the same observation, and total consumption equals the one-shot run's |
| fuel monotonicity | with less fuel, the same outcome or `SW_OUT_OF_FUEL`, never a different trap or result |
| suspension points | every `SW_OUT_OF_FUEL` stops at a charge point (`ip` at a branch, call, `br_table`, `FUEL` or bulk op) |
| no sanitizer reports | ASan + UBSan |

**Differential (`fuzz/diff.cpp`).**

- **Against wasm3, in process.** wasm3 is built from `~/src/wasm3` in the
  fuzz build tree; its checkout is read-only. It covers the MVP, bulk
  memory and multi-value subset, with smith's mask set to match.
- **Against wabt's `wasm-interp`, out of process,** in corpus-replay mode,
  for SIMD and reference types.
- **What is compared:**
  - integer results bit-exact;
  - float results bit-exact except NaN, where both must be NaN of a
    compatible class (canonical/arithmetic);
  - trap kinds by equivalence class;
  - memory and global hashes.
- A mismatch is minimized and saved as `.wasm` plus a generated `.wast`
  assertion, which joins the regression suite.

### 9.5 Corpora and gates

- Seed corpora live in the repository under `fuzz/corpus/`, taken from
  the converted spec modules and minimized with `-merge=1`.
- Each milestone gate (§12) includes a clean fuzzing campaign: 24 hours
  load, 24 hours execution, 72 hours differential, on the Mac's 16 cores
  with AFL++ and libFuzzer in parallel.

### 9.6 Remote host matrix

All runs follow the host notes: copy with `scp` (never an archive piped
into a remote shell), work in `$TMP` or `/tmp`, and leave the UTM VMs to
the user. JSON and `.wasm` files are converted once on the Mac and copied,
so remote hosts need no wabt. `test/remote.sh HOST` builds there, copies,
runs `ctest`, and prints the summary.

| Host | Toolchain | Runs | What it proves |
|---|---|---|---|
| Mac M4 (primary) | clang 23, GCC 16 | everything: unit, spec2/3, sanitizers, fuzzing, `dispatch`, `symbols`, benchmarks | main development |
| ubuntu VM (192.168.64.11) | distro GCC and clang | unit, spec2/3, `-O0` and `-O2`, sanitizers | Linux, ELF, other compiler versions |
| rat.local ppc32 (QEMU) | `powerpc-linux-gnu-g++` 15, static, `-O0`/`-O2`, with and without `-fPIC` | unit, all of spec2, `symbols` | big-endian, 32-bit, the software sqrt/rounding paths, computed goto where `musttail` fails |
| rat.local x86-64 (QEMU) | `x86_64-linux-gnu-g++` | unit, spec2 | x86-64 Linux codegen (slow; sanity only) |
| Windows ARM64 VM (192.168.64.6) | w64devkit GCC 16 | unit, spec2/3; x86-64 builds under emulation | mingw, PE/COFF, Windows ABI |
| biron (i9-12900) | w64devkit GCC 16 | spec2 final check; benchmarks pinned to a P-core | real x86-64; the speed figures in §10 |
| XP laptop (i686) | w64devkit i686 GCC 16, `-msse2 -mfpmath=sse` | unit, spec2 subset (slow link: copy the JSON once) | i686 cdecl, SSE2 math, 64-bit division helpers, an old OS. Its CPU must have SSE2; check first. |

## 10. Performance plan

### 10.1 Benchmarks

| Kernel | Stresses | Source |
|---|---|---|
| fib 35 | calls and returns, tiny frames | research kernel |
| sieve 30 | byte loads and stores, loop latches | research kernel |
| matmul 20 | f64 loads, scaled-index addressing, mul→add chains | research kernel |
| crc32 400 | table lookups, shifts, xor chains | research kernel |
| sha256 1000 | i32 ALU chains, rotates | research kernel |
| mandel 1000 | f64 arithmetic, float compare+branch | research kernel |
| heapsort 20 | data-dependent branches, i32 loads and stores | research kernel |
| vm 30000 | `br_table` (a switch-dispatched bytecode VM) | research kernel |
| nbody 3000000 | f64 chains, `sqrt` | research kernel |
| memops 2000000 | `memory.copy`/`memory.fill` | research kernel |
| calli | C function pointers in a loop, so `call_indirect` with mixed types | new |
| simd | `-msimd128` dot product, byte histogram and blur | new |
| hostcall | a loop calling an imported identity function | new: host-call round trip |
| xlat | `sw_load` of fixed-seed smith modules of 100 KB, 1 MB and 10 MB | new: translation throughput and linearity |
| inst | instantiate the sieve module, call `run(1)`, reset the arena; repeat | new: short-lived instances |
| resume | every kernel with fuel slices of 10^4 and 10^6, resumed until done | new: suspension cost |

The kernels are the research's (`interp-bench/kernels`, `interpreters.md`
§4.14), built with the same commands. The `.wasm` files are committed, so
benchmarking needs no Wasm toolchain.

### 10.2 Harness

`bench/bench.cpp` is a program, not library code, so it uses the OS
directly. It links the `swashm` target with the shipped flags. For each
kernel it:

1. loads and instantiates the module;
2. calls `run(n)` 5 times and keeps the best wall time;
3. compares the checksum with `bench/native.c`'s, modulo 2^32. A mismatch
   aborts the run, so a fast wrong answer is never reported.

It prints ns per run, IR bytes per code byte and load time per code byte.

**Pinning.** The i9 swung 10x unpinned (§0.3.2), so the harness pins and
says how in its output:

- Windows: `SetThreadAffinityMask` to a P-core given by `--cpu`;
- Linux: `sched_setaffinity`;
- macOS has no affinity API, so `QOS_CLASS_USER_INTERACTIVE`, plus a check
  that the 5 runs agree within 3%.

VMs are never used for timing.

**Comparison.** `bench/compare.py` (run with `uv run --no-project python`)
runs native, wasm3 and swashm, and prints the ratio table and geomeans.

- wasm3 is the research's "checked" build (`-Dd_m3GuardedMemory=0`) from a
  scratch build tree, since `~/src/wasm3` is read-only. Checked means
  explicit bounds checks, like swashm. The research measured no
  difference from guarded (`interpreters.md` §1.13).
- Each result records the compilers, flags, host and pinning.

### 10.3 Baseline, prediction and targets

wasm3 checked against native clang `-O2` on the M4 (`interpreters.md`
§1.13):

| fib | sieve | matmul | crc32 | sha256 | mandel | heapsort | vm | nbody | memops | geomean |
|---|---|---|---|---|---|---|---|---|---|---|
| 10.0 | 5.0 | 5.6 | 2.7 | 12.2 | 4.3 | 7.8 | 7.5 | 10.3 | 1.5 | **5.7** |

**Prediction, not a measurement.**

- The research estimated a first version within ±20% of wasm3, and
  1.1-1.5x faster with its priority 1-2 fusions (`interpreters.md` §4.12).
- This design moves several of those into v1: immediate forms instead of a
  constant pool, integer compare+branch, the fused call entry, folded fuel
  and `RETP`. Together they give 0.46 dispatches per Wasm instruction in
  the trace model (§0.3.6).
- wasm3's dispatches per Wasm instruction were never counted, so the model
  alone cannot give a ratio. M3 is expected at or slightly ahead of wasm3,
  and the M5 gate makes that binding.

**Gates** (part of the milestones in §12):

| When | Metric | Target |
|---|---|---|
| M3 | all kernels run with correct checksums; numbers recorded on the M4 (clang, GCC) | none: this is the baseline |
| M3 | spec2 wall time in a `-O0` build on the M4 | ≤ 2 minutes (keeps `-O0` usable) |
| M5 | geomean time against wasm3 checked: M4 with clang and with GCC, i9 P-core with GCC | ≤ 1.0x, and no kernel above 1.25x |
| M5 | fuel overhead: shipped build against the bench-only no-fuel build | ≤ 3% geomean |
| M5 | resume overhead at 10^5-fuel slices | ≤ 2% |
| M5 | translation | time per code byte within 2x across the 100 KB, 1 MB and 10 MB `xlat` modules; throughput recorded |
| M8 | geomean against wasm3 checked on the M4 | ≥ 1.25x faster (≤ 4.6x native); no kernel slower than wasm3 |
| after M5 | regressions | no kernel more than 5% slower than at the previous milestone without a recorded reason |

### 10.4 Footprint and cache

**IR density, static model.**

- Applying the translation rules to the kernels' *static* code
  (`static/static.py`, using `wasm-objdump -d`) gives 0.41 IR instructions
  per Wasm instruction.
- That is **2.9 bytes of IR per byte of code section** (geomean; range 2.3
  for fib to 3.6 for vm). The figure counts 16 bytes per instruction and 8
  per `br_table` entry.
- Block-entry copies and materializations add some. The harness reports
  the real ratio.

**Handler code, measured.**

| `run()` for the 575-handler skeleton, aarch64 `-O2` | Size | Per handler |
|---|---|---|
| GCC 16 | 35.5 KB | 62 bytes |
| clang 23 with the tail-dup flags | 40.8 KB | 71 bytes |
| clang 23 without them (dispatch merged, 2x slower) | 28.7 KB | 50 bytes |

The full 2.0 set should be 700-800 handlers, about 50-60 KB.

- **Apple M4.** A P-core's 192 KB L1i holds the whole interpreter.
- **Golden Cove.** The 32 KB L1i does not, but each kernel uses a few dozen
  handlers, a few KB.
- **Handler order.** `ops.inc` lists handlers by expected frequency: ALU,
  branches, loads and stores, calls first; SIMD and rare conversions last.
  Hot handlers then share lines and pages. A profile-ordered layout is
  experiment 8 (§10.6).

**Data.**

- Frames are compact (slot = depth). A fib frame is about 6-8 slots, so
  35-deep recursion touches about 2 KB.
- Globals are inline in the instance, one load off `inst`.
- Table elements are a contiguous pointer array.

### 10.5 Speed never removes a check

- **A fused handler performs every check of its parts:** bounds, zero
  divisor, overflow, null, signature. Fusion removes dispatches and slot
  round trips, never checks.
- **Check elision needs a local proof.** The only planned case: a load or
  store with a constant address where `addr + offset + size` ≤ the
  memory's declared minimum in bytes. It is always in bounds because
  memory never shrinks, and import matching guarantees current size ≥
  declared minimum (§8.2). The translator applies it only to memory 0 and
  computes in 64 bits.
- **Never used:** guard pages, signals, a "trusted module" mode without
  checks, or a JIT.
- **Landing a performance change requires:**
  - the spec suites green on the Mac, ppc32 and Windows;
  - an hour of smith-pattern execution and differential fuzzing;
  - before and after numbers on the M4 with both compilers.
- **Bench-only builds.** `SWASHM_PROFILE` (counts handler pairs) and the
  no-fuel build exist only to measure. CMake rejects them unless
  `SWASHM_BENCH` is on and swashm is the top-level project.

### 10.6 Optimization queue after M3

| # | Change | Targets | Go/no-go |
|---|---|---|---|
| 1 | priority-1 fusions (§6.9): scaled-index loads and stores, `select` with compare, f32/f64 compare+branch | matmul, sieve, heapsort, mandel, nbody | admission rule (§6.9) |
| 2 | f64 mul-add pair `d = a*b + c`, rounded twice (never an FMA; `fma_canary` checks) | nbody, matmul | ≥ 3% on either |
| 3 | load-op (`f64.mul d, a, [b + off]`), store immediate, loop-induction triple (add-imm + compare + branch) | matmul, init code, every counted loop | admission rule |
| 4 | specialized call entries: no locals; ≤ 4 locals with unrolled zeroing | fib (10x native in wasm3) | ≥ 5% on fib |
| 5 | constant-address loads and stores with the proof above | globals in static data | ≥ 1% of dynamic loads |
| 6 | accumulator variants (wasm3's `_r0`) of the hottest integer handlers | dependent chains (2x a dispatch, §0.3.2) | only if chains still dominate after 1-5; ≥ 10% geomean, since it doubles those handlers |
| 7 | profile-picked pairs from `SWASHM_PROFILE` | kernels plus larger programs | admission rule |
| 8 | profile-ordered handler layout | 32 KB-L1i x86 cores | ≥ 3% on the i9 |
| 9 | target intrinsics where vector extensions fall short: dynamic `swizzle` (`tbl`, `pshufb`), `popcnt`, `q15mulr`, dot products | simd kernel | ≥ 10% on that op's microbenchmark |
| 10 | explain clang's slow `musttail` calls (§0.3.2) | none: it keeps the §7.1 hedge honest | |

### 10.7 What is measured and what is estimated

- **Measured for this proposal:**
  - dispatch costs on the M4 (both compilers) and on one Alder Lake P-core;
  - fuel overhead;
  - `-O0` and `-Og` speed;
  - ppc32 big-endian and PIC correctness;
  - the dynamic and static translation models;
  - handler code size;
  - FP contraction and errno behavior;
  - the ppc32 libm dependencies.
- **Estimated:**
  - speed relative to wasm3, since no swashm exists yet;
  - full-library compile time;
  - the final handler count and size;
  - IR size on large real modules.

  Each estimate becomes a recorded number at M3.

## 11. Wasm 3.0 roadmap and GC

### 11.1 Rules for every 3.0 feature

- **One feature bit each** (§2, bits 8-15). With the bit clear, the 2.0
  verdicts stay exactly as they are (§5.5). After every feature lands, the
  2.0 suite under `SW_FEATURES_2_0` must still pass 100%.
- **A feature is done** when its spec files pass, smith generates it, and
  the execution and differential fuzzers have run on it.
- **No 3.0 feature slows 2.0 code.** New work goes into new handlers,
  translation rules and tables. Shared hot paths (dispatch, `CALL`,
  memory-0 access) do not change.

### 11.2 Order and per-feature design

| Order | Feature | Validation and translation | Interpreter | Tests (`ref/spec-3.0/test/core`) |
|---|---|---|---|---|
| 1 | extended constant expressions | `i32/i64.add/sub/mul` and `global.get` of earlier immutable globals in constant expressions; the iterative evaluator in `module.cpp` grows | none | `global`, `data`, `elem` |
| 2 | tail calls | `return_call*` results must match the caller's results (subtypes later); ends the fuel region | `TCALL`, `TCALLX`, `TCALLI` (§7.4); a tail call to a host function calls it, then returns | `return_call`, `return_call_indirect` (10^6 deep, one frame) |
| 3 | multi-memory | memarg flag bit 6 selects an explicit memory index; per-memory data segments; two indices for `memory.copy` | `M24` forms load `inst->mems[k]`; memory 0 stays in registers | `multi-memory/` (41 files) |
| 4 | memory64, table64 | limits flag 0x04; the address type follows the memory or table; `table_copy_mixed` takes the narrower type for the length | `W24` forms; overflow-safe checks (§7.6); i64 table indices in `CALLI64`, `table.*` | `memory64/` (25 files) |
| 5 | relaxed SIMD | 20 opcodes | one deterministic choice per op (§7.10), the same on every host | `relaxed-simd/` (7 files) |
| 6 | typed function references | `(ref null? ht)`; subtyping (non-null <: nullable, concrete func <: `func`); typed `select`; table initializer expressions; local initialization tracking | `CALLR`, `TCALLR`, `REF_AS_NON_NULL`, `BR_ON_NULL`, `BR_ON_NON_NULL` (fused zero tests) | `call_ref`, `return_call_ref`, `br_on_null`, `br_on_non_null`, `ref_as_non_null`, `local_init`, `ref_null`... |
| 7 | exception handling | tags; `throw`, `throw_ref`, `try_table` with four catch kinds | §11.4, §11.5 | `exceptions/` (4 files), via the reference interpreter conversion (§9.2) |
| 8 | GC (deferred) | rec groups, subtypes, struct and array types, casts | §11.6 | `gc/` (17 files), `type-rec`, `type-canon`, `type-equivalence` |

Dependencies: exception handling needs typed references (`exnref` is
`(ref null exn)`, and `try_table.wast` also uses tail calls). Items 1-5
are independent of each other, so different packages can implement them
in parallel (§12).

**Non-defaultable locals in linear time.** The spec's rule: a
`local.set`/`local.tee` initializes a local until the end of the
enclosing block. The validator keeps one bit per local plus an undo log:

- an initialization records the local in the current `Ctl` frame's log
  segment;
- at `end`, the bits in that segment are cleared again.

So each initialization costs O(1). At run time, locals are zeroed on entry
anyway, which is null, so nothing changes in the interpreter.

### 11.3 What v1 already reserves

| Need | Already in v1 |
|---|---|
| typed and GC reference types | 32-bit `ValType` with the heap type in bits 8-31 (§4.1) |
| cross-module recursive type identity, O(1) casts | exec-level `CanonType` interning, with fields reserved for kind, depth and display (§4.3) |
| frame walking for unwinding and GC roots | in-frame records holding return ip, caller fp and caller instance (§7.3); `ip → FuncCode` by binary search (§4.4) |
| slot types at every point | the validator's stack *is* the translator's stack (§6.4), so reference maps are a by-product |
| null locals | locals are zeroed at entry |
| an owner for heap objects and roots | the exec; `SwInstance.next` lists instances for root scanning |
| pointers in values | 8-byte slots on every host |

### 11.4 Exceptions: zero cost until thrown

**Catch tables, not code.** `try_table` emits no IR. It records an entry
in its function's catch table, and the body translates like a `block`.

```cpp
struct Catch {            // one try_table, in FuncCode.catches, sorted by start
    u32  start, end;      // IR offsets covered, [start, end)
    i32  parent;          // enclosing try_table in this function, -1 at top level
    u32  clause;          // first entry in FuncCode.clauses
    u32  nclause;
};

enum : u8 { K_CATCH, K_CATCH_REF, K_CATCH_ALL, K_CATCH_ALL_REF };
struct Clause {
    u8   kind;
    u32  tag;             // tag index, for K_CATCH and K_CATCH_REF
    u32  target;          // IR offset of label L's continuation
    u16  dst;             // first slot of L's values (slot = depth)
    u16  fuel;            // C(target): a landing is a region entry (§7.7), patched like br_table entries
};
```

**The handler search is read-only and charged before anything moves.**

`throw` and `throw_ref` call one out-of-line routine with
`(ip, fp, inst, tag)`. For each frame from the innermost outward:

1. The frame's instance is known: the current `inst` for the innermost
   frame, then the caller-instance field of each record. So
   `inst->module` and a binary search give the `FuncCode`.
2. Find the innermost `Catch` containing the frame's ip (for a caller,
   `return ip − 1`, which lies inside the call instruction):
   - binary-search the last entry with `start ≤ ip`;
   - follow `parent` links until an entry contains ip. Intervals nest, so
     every entry visited is an ancestor.
3. Check that entry's clauses in order, then its parent's, and so on.
   `catch $t` matches `exn->tag == inst->tags[t]`, a pointer compare: tag
   identity is the defining `SwTag`, and imports share it. `catch_all`
   always matches.
4. If nothing matches, read the record at `fp[P]` and move to the caller.
   Reaching a run activation's `EXIT` stub means uncaught.

The search counts its work, w = clauses examined + frames passed. It
changes nothing. If the clause needs a new exnref, the handler then makes
room in the heap. It may collect, which changes no program state and adds
its work to `ex->debt` (§11.5). If even that leaves no room, it traps with
`SW_TRAP_HEAP_EXHAUSTED`. Then it charges, in one comparison:

    w + Clause.fuel + (an exnref is needed ? object bytes >> 3 : 0) + ex->debt

If fuel is short, it goes to `nofuel` with `ip` still at the throw, the
usual re-executable stop (§7.7). The work per throw is proportional to
what it charges, so a hostile module cannot make throws expensive per unit
of fuel: deep frames and long catch chains are paid for.

**The transfer.**

- **`catch`** copies the payload from the thrower's slots to `dst..`
  (`memmove`; the destination is never above the source). It allocates
  nothing.
- **`catch_ref` and `catch_all_ref`** also need an exnref.
  - After `throw_ref` it is the same object, so identity is preserved and
    nothing is allocated.
  - After `throw`, one object is allocated (§11.5): header plus payload
    slots.
- Then `fp`, `inst` and `ip` take the handler frame's values, followed by
  `RELOADMEM`.
- **The unwound frames' prepaid remainders are forfeited.** Total
  consumption stays deterministic (§0.2). Resume equivalence still holds,
  because a stop happens only before the transfer.

**Uncaught exceptions.**

- At an `EXIT` stub, `run()` returns `SW_TRAP` with `SW_TRAP_UNCAUGHT`.
- `SwTrap.tag` and `SwTrap.payload` point at the thrower's slots, or at
  the object's payload after `throw_ref`. They stay valid until the exec's
  next call, resume or cancel (§3.6).
- **Through host frames.** When a host function returns `SW_TRAP` while
  the exec's trap is still `SW_TRAP_UNCAUGHT` (it is passing along what
  its nested `sw_call` returned), the outer `run()` rethrows the same
  exception at the host call site. So Wasm-host-Wasm sandwiches unwind
  like the spec's JS embedding.
  - A host function that made another call first has replaced the trap,
    and an ordinary trap results.
  - That rethrow cannot be a resumable stop, because re-executing the call
    would rerun the host function. If fuel is short there, it becomes
    `SW_TRAP_OUT_OF_FUEL`.
- **Later API.** A host function can throw a Wasm exception through
  `sw_caller_throw(c, tag, slots)`. It is not part of v1.

**At the boundary.**

- An exnref value leaves the library only as an opaque pointer: in
  results, `sw_global_get` and `sw_table_get`. It is valid until the next
  call, resume or cancel on that exec.
- As input, `sw_call`, `sw_global_set`, `sw_table_set` and
  `sw_table_grow` accept only null exnrefs (`SW_BADARG` otherwise). So a
  host cannot hand back a dangling object.
- `assert_return ... (ref.null exn)` is all the suite needs.
- Host functions whose type mentions exnref receive raw slots, valid for
  the duration of the call, under the trusted raw-ABI rule (§2.1).

### 11.5 The exec heap: exception objects now, GC objects later

"Exception objects must not leak" is met by construction:

- `catch` without `_ref` allocates nothing;
- `throw_ref` reuses its object;
- only `catch_ref`/`catch_all_ref` after `throw` allocate, from a bounded
  heap that a precise collector reclaims.

```cpp
struct Heap {                 // per exec; reserved at sw_exec_new when exceptions are enabled
    u8   *base;               // nblocks blocks of 16 KiB: the largest exception under default
                              // limits is 16 + 2,000*8 bytes (larger ones: block runs, §11.6)
    i32   nblocks;
    u8   *cls;                // per block: size class + 1; 0 = free block
    i32  *freeblk;  i32 nfreeblk;   // free blocks, a stack of indices
    u32   freeslot[NCLASS];   // per class: head of a free-slot list threaded through the slots
    u64  *mstack;   i32 mcap; // bounded mark stack; overflow sets a flag and rescans
    i64   debt;               // collector work not yet charged as fuel
};

struct Exn {                  // an exception object
    const SwTag *tag;         // 0 marks a free slot
    u32          nslots;
    u32          mark;
    u64          payload[];   // slots; references in it are traced by the tag's type
};
```

- **Allocation.**
  - Size classes in about 1.25x steps from 32 bytes to 16 KiB, about 28
    classes. Each block holds one class.
  - An allocation pops the class's free slot, or takes a free block.
  - The default `exn_heap_bytes` is 1 MiB (64 blocks), configurable.
- **Collection.** It runs only when an allocation fails. It is a
  stop-the-world, non-moving mark-sweep with **precise roots**:
  - every frame of every nested run activation, via reference maps
    (below);
  - globals and tables of traced types (exnref now, GC types later), in
    every instance on `ex`'s list plus host-made ones;
  - the in-flight exception.

  The sweep returns dead slots to their class and empty blocks to the
  block stack. If the allocation still fails, the result is
  `SW_TRAP_HEAP_EXHAUSTED`.
- **Reference maps.** Every safepoint gets a map: calls of every kind,
  `throw`/`throw_ref`, and later allocating instructions.
  - A map lists the traced-type slots live there: reference-typed locals
    (per function) plus the virtual stack's reference-typed entries at the
    site, including call arguments, which covers host callees.
  - They are sorted by IR offset in `FuncCode`. A function with no traced
    slots has no maps, which is almost every function.
  - Stale slots above the live stack are never scanned, because the map
    lists only live entries.
- **Why precise, not conservative.**
  - Conservative stack scanning would make heap exhaustion depend on
    addresses (ASLR), so a program could trap on one run and not on the
    next.
  - Precise maps cost the translator a few stores per safepoint in
    functions that use references, and nothing at run time.
  - The allocator works in block indices, never addresses. So when
    collections happen and what they free depend only on the program, and
    stay deterministic.
- **Why non-moving.** Hosts may hold an exnref, or a GC reference later,
  during a host call. A moving collector would invalidate it on reentry.
  Fragmentation is bounded by the size classes and by returning whole
  empty blocks.
- **Fuel.**
  - An allocation charges `bytes >> 3`, as bulk memory does (§7.7).
  - Collector work (roots scanned, objects marked, blocks swept) adds one
    unit per 8 words to `ex->debt`.
  - Order inside an allocating handler: read-only search, make room (may
    collect), charge everything including the debt, commit.
  - A collection has no semantic effect, so if the debt and the operation
    cannot both be paid, the handler stops *before* the operation, with
    the debt kept. On resume the room already exists, and the charge
    includes the old debt.
  - So total consumption is the same however the run is sliced, and fuel
    bounds collector time: thrashing near a full heap is paid for unit by
    unit.
- **Tests.**
  - A unit test runs 10^7 iterations of throw / `catch_ref` / drop in a
    64 KiB heap.
  - The execution fuzzer adds an idle invariant: a forced collection with
    no frames live must keep exactly the objects reachable from globals
    and tables.

### 11.6 GC on the same machinery

GC adds object kinds, casts and field access. It adds no new
infrastructure, because the heap, the marker, the maps and debt-charged
fuel all land with exceptions.

| Topic | Design |
|---|---|
| object header | `{CanonType *rtt; u32 len; u32 flags}`, 16 bytes on every host; fields in declaration order at natural alignment; packed `i8`/`i16` fields (`VT_I8`/`VT_I16` are storage-only codes, §4.1) |
| references | pointer to the header; null is 0; `i31ref` is `(x << 1) \| 1`. Objects are 8-aligned, so the low bit tells them apart. |
| `any.convert_extern` | with GC enabled, host externrefs are boxed at the API boundary (`{rtt = EXTERN_BOX, void *host}`), so a traced slot only ever holds 0, an i31 or a heap pointer. `extern.convert_any` of an internal value keeps the pointer. Without GC, externref stays the raw host pointer. |
| casts | `ref.test`, `ref.cast`, `br_on_cast(_fail)`: null and i31 tests, then the abstract kind from `rtt`, then the display check `t == e \|\| (t->depth > e->depth && t->super[e->depth] == e)` (§4.3), which is O(1) |
| canonicalization | iso-recursive, per exec: rec groups interned as units, in-group references relative (§4.3) |
| large arrays | block runs (first fit, coalesced on sweep) beside the size classes; `array.new*`, `array.fill/copy/init_*` charge per element, check bounds first, and use `memmove` semantics |
| element segments | `struct.new` items make identity observable, so active and passive GC segments are evaluated once per instance into an array that is a root (§4.6) |
| constant expressions | `struct.new`, `array.new*`, `ref.i31`, `any.convert_extern`/`extern.convert_any` allocate at instantiation, under the instance's fuel and the heap's limit |
| cost to non-GC code | none: no write barriers (non-generational, non-incremental), no tag checks in integer, float or memory handlers |
| tests | `gc/` (17 files) and the three `type-*` files. wabt converts 1 of the gc files, so they use the reference-interpreter path (§9.2), and the `^gc/` exclusion is removed. |

Risks specific to GC are stop-the-world pauses proportional to heap and
root size, and the externref boxing cost at the boundary (§13).

## 12. Milestones and work split

### 12.1 Milestones and gates

Every gate is objective: a test count, a fuzzing campaign with no
findings, or a benchmark number. A milestone is done when all of its rows
pass. "Fuzz N h" means N hours on the Mac's 16 cores with ASan+UBSan and
no finding left open.

| Milestone | Scope | Gate |
|---|---|---|
| **M0 skeleton** | CMake; complete `swashm.h` with stubs returning `SW_UNSUPPORTED`; `base`, `util`; `ops.inc` with a few ops; `run()` with dispatch, labels, `ENTER`/`EXIT`; the CTests; a FetchContent consumer | builds with no warnings at `-Wall -Wextra`: the newest compilers (GCC 16, clang 23) on macOS, the Linux VM, w64devkit and ppc32, and the minimum versions (GCC 12, clang 17) on the Linux VM. `clink`, `symbols`, `unityhost` pass on every host; `dispatch` passes on both compilers; the consumer registers only its own tests |
| **M1 decode and validate (2.0)** | `read`, `module`, `valid`, the generated opcode table, limits, error messages; the load fuzzer | every spec2 module command gives the right accept/reject verdict in load-only mode; each category or message mismatch is reviewed and recorded; the 29 verdicts that differ between 2.0 and 3.0 are correct under `SW_FEATURES_2_0`; validation time per byte within 2x from 100 KB to 10 MB; load fuzzing 24 h |
| **M2 core interpreter** | translator (aliases, retargeting, immediates, compare+branch, calls, `RETP`), encoder, fuel regions, all non-SIMD handlers, instantiation, the spec runner, smith without SIMD | spec2 minus `simd_*` passes 100% on macOS (clang and GCC, `-O2` and `-O0`) and on the Linux VM; execution fuzzing (determinism, suspension points) 24 h |
| **M3 complete 2.0** | SIMD with vector extensions; big-endian lanes; benchmark harness and baseline | **spec2 100% (52,893 commands)** on macOS, Linux aarch64, ppc32 big-endian (`-O0`/`-O2`, PIC), Windows ARM64, Windows x86-64 and i686; spec2 at `-O0` ≤ 2 minutes; every benchmark checksum correct; baseline recorded (§10.3) |
| **M4 embedding complete** | resume, yield, reentry cap, `sw_resolve`, every extern constructor and accessor, trap offsets, documentation | API unit tests cover every status path; execution fuzzing with resume equivalence and fuel monotonicity 24 h; differential fuzzing against wasm3 and wabt 72 h |
| **M5 performance 1** | priority-1 fusions, handler order, measurements on the i9 | the M5 rows of §10.3: ≤ 1.0x wasm3 geomean on the M4 (both compilers) and the i9, no kernel above 1.25x; fuel ≤ 3%; resume ≤ 2%; translation linear |
| **M6 3.0, part 1** | extended const, tail calls, multi-memory, memory64/table64, relaxed SIMD (§11.2 items 1-5) | each feature's spec3 files pass; spec2 under `SW_FEATURES_2_0` still 100%; smith generates each feature; execution and differential fuzzing 24 h per feature |
| **M7 3.0, part 2** | typed function references; exception handling with the exec heap and reference maps; reference-interpreter test conversion | every converted spec3 file outside `gc/` passes; the heap unit tests pass (10^7 throw/catch iterations in 64 KiB); the idle-heap fuzz invariant holds; fuzzing 24 h |
| **M8 performance 2** | priority-2/3 fusions, profile-picked pairs, the experiments in §10.6 | ≥ 1.25x faster than wasm3 geomean on the M4; no kernel slower than wasm3; no i9 regression |
| M9 GC (deferred) | §11.6 | `gc/` and `type-*` pass; pause time and boxing cost measured and documented |

### 12.2 Work packages and file ownership

Each source file has exactly one owning package, so parallel work never
edits the same file. Three **contract files** belong to the integrator:

- `swashm.h`;
- `src/ops.inc`: opcode names and formats, and the handler layout order;
- `src/types.cpp`: every struct and enum shared across packages.

They change only through small integrator commits that land before the
work depending on them. Unit tests sit in `test/unit/<package>.inc`, so
tests do not collide either.

| Package | Owns | Interfaces it relies on | Active in |
|---|---|---|---|
| A front end | `src/base.cpp`, `util.cpp`, `read.cpp`, `module.cpp` | `types.cpp` | M0-M1, then the 3.0 sections |
| B validator and translator | `src/valid.cpp`, `xlat.cpp`, `emit.cpp` | `ops.inc` formats; `Reader` (A) | M1-M2; fusions in M5 and M8; 3.0 rules in M6-M7 |
| C interpreter core | `src/interp.cpp`, `h_ctl.inc`, `h_int.inc`, `h_float.inc`, `num.cpp` | `ops.inc`; field accessors; the frame layout (§6.2) | M0 skeleton, M2, M5, M8 |
| D SIMD | `src/simd.cpp`, `h_simd.inc` | `ops.inc`; `num.cpp` helpers | lane semantics in `simd.cpp` and its unit tests from M1, before the interpreter exists; handlers in M3 |
| E runtime | `src/h_mem.inc`, `h_ref.inc`, `inst.cpp`, `api.cpp` | `types.cpp` structs; `run()` entry | M2-M4; exception heap in M7 |
| F tests and build | `CMakeLists.txt`, `test/spec.cpp`, `test/unit.cpp`, `test/*.cmake`, `test/clink.c`, `test/unityhost.cpp`, `test/remote.sh` | public API only | M0 onward; the reference-interpreter path in M7 |
| G fuzzing | `fuzz/*.cpp`, `fuzz/corpus/` | public API; the opcode table (read-only, for smith) | load fuzzer at M1; smith at M2; exec and diff at M4 |
| H benchmarks | `bench/*` | public API | M3, M5, M8 |

**Parallel schedule.**

```
M0  integrator + C (dispatch skeleton) + F (build, CTests)
M1  A, B (validator), D (lane semantics + tests), F (runner skeleton), G (load fuzzer)
M2  B (translator), C, E, F, G (smith)
M3  D (handlers), E, H (baseline), F (host matrix)
M4  E (API), G (exec, diff), F
M5  B + C (fusions), H
M6  five features in parallel: B+A (extended const), B+C (tail calls), B+E (multi-memory,
    memory64), D (relaxed SIMD)
M7  B (typed refs, catch tables, maps), E (heap, unwinding), F (conversion), G
M8  B + C + H
```

**Critical path:** M0 → M1 → M2 → M3 → M4. M5 can overlap M4, because the
fusions touch B and C while M4 touches E and G.

**Integration rules.**

- Every merge passes the unit tests and spec2 on the Mac with both
  compilers.
- Every merge that touches handlers also passes ppc32 and the `dispatch`
  test.
- A failing gate blocks the next milestone's merges into the failing
  package's files, not the whole project.

## 13. Risks

Severity counts safety first: a risk that could break memory safety
outranks any speed risk.

### 13.1 Safety

| Risk | Severity | Mitigation and early warning |
|---|---|---|
| **A translator bug names a frame-record slot.** Wasm could then overwrite a return ip, the cost of keeping records in frames (§7.3). | critical if it happens; unlikely, given the guards | `emit_*` asserts `s < P \|\| s ≥ P+3` for every operand in debug and fuzz builds. Fuzz builds also check each record on return: the caller's fp is below, and the return ip lies inside the module's IR at an instruction boundary. Execution and differential fuzzing exercise every format. If a bug ever escapes, a separate record stack (one register, one check) is the fallback design. |
| **A missed root in the exec heap** (3.0) frees an object that is still referenced: a use-after-free. | critical | Fuzz builds add a stress mode that collects at every allocation, plus a heap check after each collection: every traced slot points at a live object. Freed slots are poisoned (ASan manual poisoning). Reference maps are derived from the validator's own stack, not a second analysis. |
| **The trusted raw ABI.** `sw_call_raw` and host functions read and write raw slots, so a buggy host can forge references. | high, host-caused | Documented as trusted (§2.1). The checked `sw_call` path validates types, and exnref inputs must be null. |
| **Validation work limit.** A legal but exotic module exceeds 64 × input + 2^20 units and is rejected. | low | Real modules use 1-3 units per byte (§5.4). If one is ever hit, expose the factor in `SwConfig`. Either way time stays linear. |
| **Hash flooding of type interning without ASLR.** A known seed lets an attacker build 64-bit collisions. | low: the load fails with `SW_UNSUPPORTED`, never a wrong answer | the collision chain limit (§4.3) |

### 13.2 Performance

| Risk | Impact | Mitigation and early warning |
|---|---|---|
| **clang's dispatch merging comes back.** The fix is two hidden `-mllvm` flags. LLVM may rename them, and unity embedders compiling `swashm.cpp` themselves will not pass them. | 2x slower on clang, still correct | `check_cxx_compiler_flag` plus the `dispatch` CTest (§1.4); the unity instructions name the flags. If the flags disappear: look for a source-level fix first, then the `musttail` hedge (§7.1). |
| **Dependent chains are bound by store forwarding:** about 2x a dispatch, 4.5 cycles on the M4 and 6.5 on Golden Cove (§0.3.2). | sha256 and crc32 could miss the M8 target, since wasm3 caches `_r0` | fusions ranked by dependence; experiment 6 (accumulator variants) is ready, gated on ≥ 10% |
| **Thin x86 evidence:** one Alder Lake P-core, GCC only, no clang or AMD data. E-cores ran 1.7-7x slower. biron stopped resolving during this work. | M5's i9 gate cannot run until an x86 host is back | pinning in the harness; ask for x86 access (biron, or another machine) before M5. Emulated x86 on the ARM64 VM is for correctness only. |
| **clang's slow `musttail` calls are unexplained** (1.18 vs 0.59 ns). | only the hedge | experiment 10 |
| **Compile time and big-function limits.** One 700-800 handler function (estimated 4-8 s with GCC). Compilers may stop optimizing parts of huge functions. | slower builds; possible slowdowns as handlers are added | compile time and the benchmarks tracked at M3, M5 and M8. Cold paths go in `noinline` helpers. The admission rule limits handler growth. |
| **The 32 KB L1i on x86 cores.** The full interpreter (about 50-60 KB) does not fit. | front-end stalls on broad workloads | frequency-ordered `ops.inc`; experiment 8 |
| **Software sqrt and rounding on generic ppc32.** | slow float code on such targets only | per-target macros use the instruction wherever it is known to exist (§7.11) |

### 13.3 Semantics and API

| Risk | Impact | Mitigation |
|---|---|---|
| **Fuel is version-dependent.** Stop locations follow IR regions; prepaid remainders are forfeited on traps and unwinding. | hosts expecting exact instruction counts or cross-version stop points | documented (§0.2, §7.7). Totals are exact apart from forfeits, and resume equivalence is fuzzed. |
| **One non-re-executable charge point breaks resume.** | wrong results after `sw_resume` | the execution fuzzer's resume-equivalence and suspension-point invariants (§9.4) cover every charging handler smith can reach |
| **Memory moves on growth.** Host pointers from `sw_memory_data` go stale after any call into Wasm. Doubling inside an arena that cannot free wastes up to about 2x the final size. | host bugs; arena sizing | documented contract; `memory_reserve`; the suite's largest memory (about 53 MB) needs about 106 MB of arena |
| **The exec owns interned types.** Instances cannot be reset apart from their exec, and a long-lived exec that instantiates many different modules accumulates types. | memory growth in such hosts | documented lifetime rule (§3.6); recycle the exec periodically |
| **The `-O0` reentry cost.** A 27 KiB native frame times a reentry cap of 32 is about 860 KiB of native stack. | stack overflow on small thread stacks in debug builds | documented; lower `max_reentry`; `-Og` |
| **NaN bits differ by host.** There is no canonicalization, so x86 and ARM default NaNs differ in sign. Relaxed SIMD is deterministic. | cross-host replay that compares NaN bits | permitted by the spec; a later deterministic-NaN exec flag (§7.10) |
| **The u16 frame limit.** Frames above 65,535 slots are `SW_UNSUPPORTED`. | rare generated code | the suite needs about 1,100. Widening is a format change, so it is decided at M3 from real modules. |

### 13.4 Build and portability

| Risk | Impact | Mitigation |
|---|---|---|
| **GCC needs `-fno-math-errno`**, which embedders building the unity file must pass (`#error` otherwise). | build friction | CMake sets it; the error message names the flag |
| **clang with an explicit `-ffp-contract=fast` ignores the pragmas** and silently contracts. | wrong float results, still memory-safe | `fma_canary` in our tests. Proposed: `sw_load` runs the canary with volatile operands and fails with `SW_UNSUPPORTED` when contraction is detected. |
| **32-bit hosts.** Arena space limits memory, and growth needs contiguous room. | `memory.grow` returns -1 earlier than on 64-bit hosts | spec-conformant; the XP laptop and ppc32 runs check the suite fits |
| **Tool dependence:** wabt for wast2json, OCaml's reference interpreter for the exception and GC tests, a wasm3 build for baselines. | blocked tests or numbers | pre-converted files copied to hosts; options B and C (§9.2) |

### 13.5 Project

| Risk | Impact | Mitigation |
|---|---|---|
| **The contract files bottleneck at the integrator.** | stalled packages | front-load `types.cpp` structs and `ops.inc` formats at M0; small, fast contract commits |
| **Gates rest on remote hosts that may be down** (the UTM VMs depend on the user; biron is unreachable now). | a delayed M3 or M5 | macOS and ppc32 (rat.local) carry most of the matrix; ask the user early when a host is needed |
