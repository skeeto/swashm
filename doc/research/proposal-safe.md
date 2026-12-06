# swashm architecture proposal: safety and simplicity first

Status: proposal, one of several written from different angles. This one
puts airtight safety and simplicity first, and asks of every speed trick
what it costs in risk.

Inputs:
- the research notes in this directory: `binary-validation.md`,
  `execution.md`, `interpreters.md`, `simd.md`, `testing.md`, and
  `opcodes.tsv` / `simd-ops.tsv`;
- the orchestrator's decisions (§14 reviews each one);
- four experiments of my own, run in the scratchpad:
  - **E1:** computed goto with 600 extra handlers;
  - **E2:** a census of the memory reservations the spec suite needs;
  - **E3:** a census of the benchmark kernels, plus a check of libm calls
    on cross targets;
  - **E4:** a dynamic count of fuel dispatches in the fib kernel under
    three charging schemes.

  Their numbers are quoted where they are used.

Contents:

0. Summary
1. The safety model: who is trusted, and the invariants
2. Source layout and build
3. The public header, `swashm.h` (full draft)
4. Memory management and OOM
5. Internal data structures
6. Decoder and validator
7. Translator and IR (with three worked examples)
8. Interpreter
9. Instantiation
10. Testing and fuzzing
11. Performance
12. Wasm 3.0 roadmap, and where GC fits
13. Milestones, gates, and file ownership for parallel agents
14. Review of the orchestrator's decisions
15. Risks
16. Rejected alternatives (index)

---

## 0. Summary

**Thesis: keep the memory-safety core small.**

- Host memory safety rests on:
  - the IR verifier, about 600 lines;
  - the runtime checks inside handlers;
  - the bounds of the exec stacks.
- It does **not** rest on the decoder, the validator, or the translator's
  clever parts:
  - a bug there yields wrong Wasm semantics, or a module rejected with an
    internal error;
  - it never yields an out-of-bounds host access, and never a fuel-free
    loop.
- Fuzzing then attacks the large, clever code: the translator's aliasing,
  retargeting and fusion. It does so differentially, comparing results,
  not crashes.

Key decisions:

1. **One translation unit, unity style.**
   - `src/swashm.cpp` includes the modules in a fixed order.
   - The C API is in `include/swashm.h`.
   - Built as a static library for CMake and FetchContent.
   - The only external symbols are memcpy, memmove and memset, plus
     compiler runtime helpers. CI checks this with `nm`.
2. **Load = decode + validate + translate, fused, single pass, linear.**
   - First error wins: `{kind, offset, static message}`.
   - The module is immutable after load, so one module can be shared by
     stores on different threads.
3. **A register IR over 8-byte frame slots.**
   - Slot = stack depth. `local.get` is an alias, constants are pending,
     and `local.set` retargets the producer.
   - Compare + branch is fused. `br_table` is O(targets).
   - Instructions are 16 bytes, longer only where needed.
4. **A "plain" translator mode, used only for testing.**
   - No aliasing, no retargeting, no fusion.
   - It is the oracle for a bit-exact self-differential fuzzer. Fuel
     accounting is identical in both modes by construction.
5. **An always-on IR verifier, run before linking.** It checks:
   - every slot against the frame size;
   - every index against the module counts;
   - every branch target against the set of instruction starts;
   - that every IR cycle charges at least one unit of fuel.

   It costs one extra linear pass at load, and replaces trust in the
   validator.
6. **Dispatch: one computed-goto `run()` with direct threading.**
   - No musttail, no trampoline.
   - Works on every target, including PowerPC and MIPS.
   - E1: a 600-handler function costs at most about 5% at -O2.
     -O0 is correct and 3-4x slower.
   - Handlers use no block-scoped locals; heavy operations go in static
     helpers. CI gates `run()`'s frame size.
7. **Fuel is always on, counted in Wasm instructions.**
   - Regions are prepaid. The charge is folded into `entry` and into
     branch edges.
   - A `fuel` instruction appears only:
     - at labels reached both by fallthrough and by a branch;
     - at loop entry;
     - after a loop latch.
   - Resumable when no host frame lies between; `SWASHM_HALTED`
     otherwise.
   - Never confused with stack exhaustion.
8. **Memory has an immutable base.**
   - Instantiation reserves min(declared max, `memorypages`) pages from
     the store arena, without zeroing.
   - `memory.grow` zeroes the new pages and charges fuel. It never
     allocates and never moves memory, so host pointers stay valid
     forever.
   - Tables grow by copy-and-double instead; nothing caches a table
     pointer.
9. **References are handles, not pointers.**
   - funcref and exnref are u32 indices into store tables, checked on
     every dereference.
   - A forged reference can name a wrong object of the right kind, never
     wild memory.
10. **OOM is an error, never a crash.**
    - Allocation returns null, and about 25 load and instantiation sites
      check it, through a sticky error.
    - The IR is built in place at the front of the arena; scratch is
      taken from the back.
    - Instantiation allocates everything before its first visible write,
      so OOM leaves no partial effects.
11. **Load work and memory are bounded by the input size.**
    - Memory: a vector count never exceeds the remaining bytes, and the
      operand stack never exceeds 65,535 slots.
    - Time: a deterministic budget of 16 validator operations per input
      byte. This closes a ~1000x amplification through wide multi-value
      calls and `br_table`.
12. **Instantiation is two-phase.**
    - `swashm_instantiate` links, allocates and applies segments.
    - `swashm_start` runs the start function as an ordinary call, so it
      can be resumed.
    - Nothing rolls back.
13. **3.0 exceptions use lazy boxing.**
    - `throw` + `catch` never allocates.
    - `catch_ref` boxes the exception into a fixed pool, which a
      conservative mark-sweep reclaims, charged to fuel.
    - A throw/catch loop cannot leak.
14. **Testing gates are objective and cross-host.**
    - The 2.0 suite: 52,893 runnable commands, on 6 host
      configurations, including PowerPC BE and XP i686.
    - Fuel counts and results are bit-identical across hosts.
    - Eight fuzz targets, including a differential against libwabt, OOM
      injection, and resume determinism.

What this gives up (estimates, quantified in §11):

| Choice | Cost |
|---|---|
| Fuel always on | about 0 on loops; 0-3% on most kernels from `fuel` instructions at joins. fib joins at every return: 12% more dispatches in v1 (E4), 5% or 0% after M4's refinements (§11.3) |
| IR verifier always on | about 10-25% more load time; no run-time cost |
| Explicit bounds checks, no guard pages | about the same speed, as measured in the research |
| Handle dereference check | 1 compare per `call_indirect` |
| Reservation-based memory | needs address space equal to `memorypages` per memory without a declared max |
| Computed goto | about 5% at 600 handlers; a 2-3 s compile of `run()` with GCC |

None of these costs is in the hot path of an ALU loop.

---

## 1. The safety model

### 1.1 Trust boundaries

| Party | Trusted for | Not trusted for |
|---|---|---|
| Module bytes | nothing | anything: every byte is hostile |
| Host (embedder) | memory it hands over, callbacks, API preconditions it can't violate cheaply | — |
| Decoder and validator | Wasm semantics: what is accepted, and what types mean | host memory safety |
| Translator | Wasm semantics: what the IR computes | host memory safety, termination |
| IR verifier, handlers, exec stacks | **host memory safety and termination** | — |

The bottom row is the TCB (trusted computing base). It is roughly:
- `verify.cpp`;
- the bounds and fuel checks in the `h_*.inc` handler files;
- the stack and frame checks in `h_control.inc`;
- the handle checks in `store.cpp`.

That is perhaps 1,500 lines out of an expected 15-20 kLOC.

The host is trusted but fallible. API functions check every cheap
precondition and report `SWASHM_EBADARG` instead of crashing:
- slot counts;
- objects from another store;
- calls on a suspended exec;
- reentry rules.

### 1.2 Invariants the interpreter relies on

Each invariant has one place that establishes it, one check that is
independent of that place, and a test that attacks it.

| # | Invariant | Established by | Independently checked by | Attacked by |
|---|---|---|---|---|
| I1 | every operand slot `< nslots`; a v128 operand's second slot too; span `src+n`, `dst+n <= nslots` | translator (slot = depth) | verifier, at load; in debug and fuzz builds also a dynamic check in the slot accessor | fuzz_run, fuzz_load |
| I2 | every branch displacement, `br_table` entry and handler-table target lands on an instruction start in the same function | translator's patch chains | verifier (bitset of instruction starts) | fuzz_load with verifier negative tests |
| I3 | every opcode `< IR_COUNT`; every instruction ends inside the function; the last instruction is a terminator | encoder | verifier; linking cannot fail after it | unit tests that corrupt IR |
| I4 | every index immediate (global, table, memory, function, import, type, elem, data, tag) is less than the module's count; instance arrays have exactly the module's counts | validator | verifier against `Module` counts; instantiation allocates arrays from the same counts | fuzz_load |
| I5 | `fp + nslots <= stackend` before a frame is used | `entry` handler (runtime) | — (it is the check) | fuzz_stack monotonicity |
| I6 | a frame record is pushed only below `framelimit` | `call*` handlers (runtime) | — | assert_exhaustion tests, fuzz_stack |
| I7 | `(mem, memsize)` is always a pair read from the same Memory at some moment. Memories never shrink and never move, so a stale pair is still in bounds of the host allocation | instance switch, grow, and the reload after host calls | design: immutable base, monotone size | differential fuzzing (a stale pair shows up as a spurious trap) |
| I8 | every memory access is checked: `(u64)(u32)addr + off + N <= memsize`, or the overflow-proof general form | handlers | — | memory_trap.wast, address.wast, fuzz |
| I9 | funcref/exnref handles: `0 < h < count` checked on every dereference; the type is checked by `call_indirect` | handlers (runtime) | — | fuzz_run with type-confusion injection (§10.4) |
| I10 | every IR cycle charges at least one fuel unit; every bulk operation charges in proportion to its length before working; a resume restarts at the charge site | translator's region rules | verifier: every backward edge has cost ≥ 1 or targets a `fuel` instruction with cost ≥ 1 | fuzz_resume, verifier negative tests |
| I11 | handlers read all operands before writing the destination (so retargeting, which makes a destination equal to a source, is safe) | handler-writing rule; helpers take operands by value | plain-vs-optimized differential | fuzz_run (plain vs opt) |
| I12 | i32/f32 values occupy slots zero-extended; v128 occupies two slots holding the 16-byte LE image | slot write helpers | handlers truncate on read (`(u32)`), so a dirty upper half cannot cause an OOB access | fuzz_run |

I4 deserves one more sentence. The validator and the verifier are
different code:
- the verifier is driven by the IR format table (§7.2);
- the validator is driven by the Wasm opcode table.

A bug has to get past both to produce an out-of-bounds index.

### 1.3 Bounds on resources

Every quantity that hostile input can influence has a stated bound, and
debug and fuzz builds assert it.

| Resource | Bound | Enforced by |
|---|---|---|
| load-time memory | ≤ 40 × module bytes + 1 MiB (perm + scratch high-water mark) | vector-count rule; slot cap; IR expansion ≤ 32 bytes per body byte (asserted, fuzzed) |
| load-time work | ≤ 16 × module bytes + 2^20 validator type operations | work counter; exceeding it is `SWASHM_ELIMIT` "module too complex" |
| validator operand stack | ≤ 65,535 entries | frame slot cap (the slot index is the depth) |
| validator control stack | ≤ body bytes / 2 frames, 28 bytes each | input size |
| IR per function | ≤ 32 bytes per body byte + 64 | asserted after each function |
| instance memory | memory reservation ≤ `memorypages` × 64 KiB; table ≤ `tableslots` × 8 B × 2 (doubling garbage) | config |
| runtime allocation | 2.0: only `table.grow` (copy-and-double, bounded by `tableslots`). 3.0: exception pool (fixed) | design |
| value stack, frame records, native reentry | `stackbytes`, `frames`, `reentry` | runtime checks I5, I6, reentry counter |
| time | fuel; a cycle costs ≥ 1; bulk work is charged per 64 bytes; exception unwinding is paid for by the calls that built the frames | I10 |
| native stack | `run()` frame ≤ 512 B at -O2 and ≤ 4 KiB at -O0 (CI gate), times the reentry cap (default 16) | E1 measurements, `-fstack-usage` gate |

---

## 2. Source layout and build

### 2.1 Files

```
include/swashm.h        public C API (§3); the only installed header
src/swashm.cpp          unity root: toolchain guards, then #includes in order
src/base.cpp            types, Arena (front and back allocation), Str, Slice,
                        hash trie, xcpy/xmov/xset, affirm/harden
src/messages.inc        X-macro: error and trap message catalog (static strings)
src/limits.inc          structural limits (JS API values), #ifndef-overridable
src/wasmops.inc         X-macro: Wasm opcodes (byte, prefix, immediates,
                        signature, feature, IR op for "simple" ops)
src/irops.inc           X-macro: IR ops (name, format, operand widths, index kind)
src/types.cpp           ValType encoding, FuncType, store type registry (interning)
src/reader.cpp          Reader: bounded sub-readers, LEB128, floats, UTF-8 names
src/module.cpp          module structure: sections, imports, exports, tables,
                        memories, globals, segments, constant expressions
src/valid.cpp           operand and control stacks, the typing rules, unreachable
src/emit.cpp            IR encoder, virtual stack (aliases, constants), labels and
                        patch chains, fuel regions, br_table, calls, plain mode
src/func.cpp            the fused per-function loop: decode, validate, translate
src/verify.cpp          IR verifier, linker (op number -> label, index -> Code *),
                        disassembler (debug builds)
src/numeric.cpp         scalar numerics on bits: rounding, conversions, min/max,
                        software sqrt
src/simd.cpp            v128 helpers: lanes, BE swapping, integer lane ops
src/simdf.cpp           v128 float lanes, conversions, relaxed choices
src/interp.cpp          run(): registers, dispatch macros, exits; includes h_*.inc
src/h_control.inc       entry, fuel, branches, br_table, calls, returns, traps
src/h_int.inc           i32/i64 ALU, compares, fused compare+branch, imm forms
src/h_float.inc         f32/f64 arithmetic, compares, conversions
src/h_memory.inc        loads, stores, memory.size/grow, bulk memory
src/h_table.inc         tables, references, globals, select, copy/move
src/h_simd_int.inc      v128 integer and memory handlers (bodies call helpers)
src/h_simd_float.inc    v128 float handlers (bodies call simdf.cpp helpers)
src/store.cpp           Store, Exec, Memory/Table/Global/Tag objects, handles,
                        host objects
src/instance.cpp        linking, instantiation, const-expr evaluation, segments
src/api.cpp             extern "C" functions: argument checks, result structs
src/eh.cpp              (3.0) exception pool, unwinding, mark-sweep
tests/CMakeLists.txt    tests, spec suites, fuzzers (only when SWASHM_TESTS)
tests/test.cpp          white-box unit tests: #include "../src/swashm.cpp"
tests/spectest.cpp      spec runner, public API only (§10.2)
tests/json.cpp          arena JSON parser (RFC 8259, depth limit 64)
tests/wast2json.cmake   converter wrapper (from testing.md §6.3, unchanged)
tests/wastsplit.cmake   (3.0) converts the commands wast2json can parse (§12.7)
tests/wast/*.wast       swashm's own scripts: fuel, limits, API behavior
tests/fuzz/*.cpp        fuzz targets (§10.4); tests/fuzz/regress/ minimized finds
tests/fuzz/gen.cpp      generator of valid modules (type-directed)
tests/diff/wabtdiff.cpp in-process differential against libwabt
tools/swashm-run.cpp    CLI: run an export with fuel and limits (manual testing)
tools/stackusage.cmake  run() frame-size gate
tools/symcheck.cmake    undefined-symbol allowlist gate
```

Why this split:

- **Every file has one owner** in the milestone plan (§13), and no two
  agents edit the same file.
- The two X-macro lists are shared. They are split into per-area
  fragments, included from `wasmops.inc` and `irops.inc` in a fixed
  order, so that parallel agents append to different files:
  `wasmops_int.inc`, `irops_simd.inc`, and so on.
- **`run()` must be one function** for computed goto. Its handler bodies
  live in seven `.inc` files, so it can still be divided among agents.

### 2.2 Unity and visibility rules

- `swashm.cpp` is the only translation unit of the library.
- Everything in it is `static`, except the `extern "C"` functions of
  `api.cpp`.
- No `std::` and no standard headers in the core. The public header
  includes only `<stddef.h>` and `<stdint.h>`, for the public types.
- Tests and fuzzers `#define SWASHM_TEST` and `#include
  "../src/swashm.cpp"`, as ariel's fuzzer does. This gives white-box
  access and turns `affirm` into a trap.
- The spec runner links the library like any consumer, so it doubles as
  an API test.
- `SWASHM_HOSTBASE` guards the base typedefs so an includer can supply
  its own. Including swashm into a foreign unity build is not otherwise
  supported:
  - internal names like `Module` or `Arena` would collide;
  - the supported path is the static library, or compiling `swashm.cpp`
    as its own TU.

Two assertion macros:

```cpp
// affirm: internal invariant. Traps in SWASHM_TEST/SWASHM_TRAP builds,
// otherwise an optimization hint. Never on a path hostile input can reach.
#if defined(affirm)
#elif defined(SWASHM_TEST) || defined(SWASHM_TRAP)
#  define affirm(c)  while (!(c)) __builtin_trap()
#else
#  define affirm(c)  while (!(c)) __builtin_unreachable()
#endif

// harden: a cheap check kept in release builds where a violated internal
// invariant would otherwise become an exploitable host memory access
// (handle dereference, frame-record pop). Fail-stop: it crashes the host
// rather than corrupting it. Expected count: under 10 sites.
#define harden(c)  while (!(c)) __builtin_trap()
```

### 2.3 Toolchain guards (top of `swashm.cpp`)

```cpp
#if !defined(__GNUC__)
#  error "swashm requires GCC or Clang"
#endif
#if defined(__clang__) ? (__clang_major__ < 17) : (__GNUC__ < 12)
#  error "swashm requires GCC >= 12 or Clang >= 17"
#endif
#if defined(__FAST_MATH__) || __FINITE_MATH_ONLY__
#  error "IEEE semantics required: do not build with -ffast-math"
#endif
#if defined(__i386__) && !defined(__SSE2_MATH__)
#  error "i686 requires -msse2 -mfpmath=sse"
#endif
#if __FP_FAST_FMA && !defined(SWASHM_FP_CONTRACT_OFF)
// -ffp-contract=off can't be detected by the preprocessor. CMake passes
// -DSWASHM_FP_CONTRACT_OFF next to the flag; a unit test checks that
// a*b+c rounds twice.
#  error "build with -ffp-contract=off (and define SWASHM_FP_CONTRACT_OFF)"
#endif
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
#  define SWASHM_BE 1
#endif
// sqrt: GCC and clang emit a libm call for __builtin_sqrt on 32-bit
// PowerPC without fsqrt (verified, E3), even with -fno-math-errno.
#if defined(__powerpc__) && !defined(__powerpc64__) && !defined(_ARCH_PPCSQ)
#  define SWASHM_SOFTSQRT 1
#endif
```

### 2.4 Flags

Compile options for the library, PRIVATE to the target:

| Flag | Why |
|---|---|
| `-std=c++20 -fno-exceptions -fno-rtti -fno-threadsafe-statics` | the dialect; no runtime dependencies |
| `-ffp-contract=off -DSWASHM_FP_CONTRACT_OFF` | Wasm rounds every operation (mandatory) |
| `-fno-math-errno` | lets `__builtin_sqrt` be an instruction (mandatory) |
| `-msse2 -mfpmath=sse` on i686 | no x87 for Wasm floats (mandatory) |
| `-fno-strict-aliasing`: **not** used | all punning goes through `__builtin_memcpy` / `__builtin_bit_cast` |
| `-fwrapv`: **not** used | arithmetic is unsigned by construction, and `-fwrapv` would hide signed overflow from UBSan |

Build types:

| Configuration | Library flags | Notes |
|---|---|---|
| Release | `-O2` | the default |
| Debug | `-Og -g3 -DSWASHM_TRAP -Wall -Wextra -Wconversion -Wno-sign-conversion -fsanitize=undefined -fsanitize-trap` | `-Og` as in ariel. E1: `-Og` runs at -O2 speed (0.51-0.58 ns/insn) |
| Fuzz | `-O1 -g -DSWASHM_TEST -fsanitize=address,undefined,float-cast-overflow` (+ `fuzzer-no-link` for libFuzzer) | about 4-5x slower than -O2, per the research |
| O0 (supported, untuned) | `-O0` | E1: 1.5-2.3 ns/insn, 3-4x slower; a CI job keeps it working |

Linking:
- On 32-bit x86, `-fno-sanitize=alignment`, because unaligned access is
  by design there (as in ariel).
- With `-nostdlib++` where the compiler accepts it, so a stray libstdc++
  reference fails the build instead of being linked silently.

### 2.5 CMake

```cmake
cmake_minimum_required(VERSION 3.16)
project(swashm VERSION 0.1.0 LANGUAGES CXX)

if(NOT DEFINED PROJECT_IS_TOP_LEVEL)                  # CMake < 3.21
  string(COMPARE EQUAL "${CMAKE_SOURCE_DIR}" "${PROJECT_SOURCE_DIR}"
         PROJECT_IS_TOP_LEVEL)
endif()
option(SWASHM_TESTS "Build swashm tests, spec suites and fuzzers"
       ${PROJECT_IS_TOP_LEVEL})
option(SWASHM_TOOLS "Build swashm-run" ${PROJECT_IS_TOP_LEVEL})

add_library(swashm STATIC src/swashm.cpp)
add_library(swashm::swashm ALIAS swashm)
target_include_directories(swashm PUBLIC
  $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>)
target_compile_features(swashm PRIVATE cxx_std_20)
target_compile_options(swashm PRIVATE
  -fno-exceptions -fno-rtti -fno-threadsafe-statics
  -ffp-contract=off -fno-math-errno
  $<$<CONFIG:Debug>:-Og -g3 -Wall -Wextra -Wconversion -Wno-sign-conversion>)
target_compile_definitions(swashm PRIVATE SWASHM_FP_CONTRACT_OFF
  $<$<CONFIG:Debug>:SWASHM_TRAP>)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(i.86|x86)$")
  target_compile_options(swashm PRIVATE -msse2 -mfpmath=sse)
endif()
include(cmake/sanitize.cmake)        # check_cxx_compiler_flag(-fsanitize-trap) ...

if(SWASHM_TESTS)
  enable_testing()                   # never include(CTest) in the library
  add_subdirectory(tests)
endif()
if(SWASHM_TOOLS)
  add_subdirectory(tools)
endif()
```

Notes:

- **Consumers** use:
  ```cmake
  FetchContent_Declare(swashm GIT_REPOSITORY ... GIT_TAG v0.1.0)
  FetchContent_MakeAvailable(swashm)
  target_link_libraries(app PRIVATE swashm::swashm)
  ```
  Under FetchContent, nothing test-related is configured (verified for
  the same structure in testing.md §6.4).
- **A C program can link the library with a C linker driver.** It
  references no libstdc++ symbol: no `operator new`, no
  `__cxa_*`, and no personality routine, because of
  `-fno-exceptions -fno-rtti` and only placement `new`. The
  `tools/symcheck.cmake` gate (§10.6) enforces this on every host.
- **`-fno-asynchronous-unwind-tables` is left to the consumer.** It
  breaks profilers' DWARF unwinding. The contract instead: host
  callbacks must not throw a C++ exception, or `longjmp`, through
  swashm frames.

---

## 3. The public header

This is the draft of `include/swashm.h`, with a comment on every
declaration. Names follow ariel:
- a `swashm_` prefix;
- run-together lowercase function names;
- capitalized type names;
- `SWASHM_*` constants;
- results returned by value as structs;
- zero-valued config fields meaning "default".

3.0 parts are declared from the start, so the result and value structs
never change shape. Until their milestone, they report
`SWASHM_ELIMIT` / `SWASHM_EBADARG`.

```c
// swashm: a WebAssembly 2.0 interpreter library (3.0 in progress)
//
// Values cross this API as 64-bit "slots", never as C float types:
//   i32, f32    the 32-bit pattern, zero-extended
//   i64, f64    the 64-bit pattern
//   funcref     a handle from swashm_funcref, 0 for null
//   externref   any host value, 0 for null (map a 0 payload elsewhere)
//   exnref      (3.0) a handle, 0 for null
//   v128        TWO consecutive slots holding its 16-byte little-endian
//               image: copy it with memcpy, on any host byte order
//
// Memory: swashm never calls malloc. The host passes arenas, swashm
// allocates from them and never frees, and the host releases everything
// by discarding the block. There is no global state, so separate stores
// may run on separate threads. A loaded module is immutable and may be
// shared by stores on different threads.
//
// The floating-point environment (rounding mode, flush-to-zero, traps)
// belongs to the host and must be the C default whenever swashm runs:
// swashm neither sets nor saves it.
//
// This is free and unencumbered software released into the public domain.
#ifndef SWASHM_H
#define SWASHM_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SWASHM_VERSION "0.1.0"

// Opaque objects. Modules live in the arena they were loaded into; all
// the others live in a store's arena and die with it.
typedef struct swashm_Module   swashm_Module;    // decoded, validated, translated
typedef struct swashm_Store    swashm_Store;     // owner of runtime objects
typedef struct swashm_Exec     swashm_Exec;      // value stack, frames, fuel
typedef struct swashm_Instance swashm_Instance;  // an instantiated module
typedef struct swashm_Func     swashm_Func;      // Wasm or host function
typedef struct swashm_Table    swashm_Table;     // table of references
typedef struct swashm_Memory   swashm_Memory;    // linear memory
typedef struct swashm_Global   swashm_Global;    // global variable
typedef struct swashm_Tag      swashm_Tag;       // exception tag (3.0)
typedef struct swashm_Exn      swashm_Exn;       // exception instance (3.0)

// Result codes, shared by every operation.
enum {
    SWASHM_OK = 0,          // success; a call ran to completion
    SWASHM_EMALFORMED,      // load: not a well-formed binary module
    SWASHM_EINVALID,        // load: well-formed, but fails validation
    SWASHM_ELIMIT,          // exceeds an implementation limit, or uses an
                            // unimplemented feature
    SWASHM_EOOM,            // the arena is too small; nothing visible changed
    SWASHM_EUNKNOWNIMPORT,  // instantiate: a null import entry
    SWASHM_EINCOMPATIBLE,   // instantiate: an import of the wrong kind or type
    SWASHM_EBADARG,         // an API precondition was broken; nothing changed
    SWASHM_TRAPPED,         // execution trapped; see swashm_Result.trap
    SWASHM_EXHAUSTED,       // call stack exhausted (slots, frames, or reentry)
    SWASHM_OUTOFFUEL,       // suspended before an unaffordable region;
                            // add fuel and swashm_resume
    SWASHM_HALTED,          // ran out of fuel under host reentry; cannot
                            // resume (swashm_reset the exec)
    SWASHM_EXCEPTION,       // (3.0) an exception escaped; see swashm_exception
};

// Trap kinds, reported in swashm_Result.trap with code SWASHM_TRAPPED.
// The messages are the reference interpreter's.
enum {
    SWASHM_TRAP_UNREACHABLE = 1,  // "unreachable"
    SWASHM_TRAP_MEMORY,           // "out of bounds memory access"
    SWASHM_TRAP_TABLE,            // "out of bounds table access"
    SWASHM_TRAP_UNDEFINED,        // "undefined element"
    SWASHM_TRAP_UNINITIALIZED,    // "uninitialized element"
    SWASHM_TRAP_SIGNATURE,        // "indirect call type mismatch"
    SWASHM_TRAP_OVERFLOW,         // "integer overflow"
    SWASHM_TRAP_DIVZERO,          // "integer divide by zero"
    SWASHM_TRAP_CONVERSION,       // "invalid conversion to integer"
    SWASHM_TRAP_NULLFUNC,         // "null function reference" (3.0)
    SWASHM_TRAP_NULLREF,          // "null reference" (3.0)
    SWASHM_TRAP_NULLEXN,          // "null exception reference" (3.0)
    SWASHM_TRAP_EXNPOOL,          // "exception pool exhausted" (3.0 limit)
    SWASHM_TRAP_HOST,             // "host function failed"; see hostcode
};

// Feature bits for swashm_Config.disable. Wasm 2.0 is always enabled. A
// disabled feature's syntax is decoded exactly as 2.0 decodes it, so a
// 2.0 suite run uses disable = SWASHM_F_V3.
enum {
    SWASHM_F_TAILCALL  = 1 << 0,  // return_call, return_call_indirect (+_ref)
    SWASHM_F_EXTCONST  = 1 << 1,  // extended constant expressions
    SWASHM_F_MULTIMEM  = 1 << 2,  // multiple memories
    SWASHM_F_MEMORY64  = 1 << 3,  // 64-bit memories and tables
    SWASHM_F_RELAXED   = 1 << 4,  // relaxed SIMD (deterministic choices)
    SWASHM_F_FUNCREFS  = 1 << 5,  // typed function references
    SWASHM_F_EXCEPTION = 1 << 6,  // exception handling (try_table, exnref)
    SWASHM_F_GC        = 1 << 7,  // reserved: not implemented, always ELIMIT
    SWASHM_F_V3        = 0xff,    // every 3.0 feature
};

// Value types: the binary encoding. Values above 0xff are typed
// references (3.0): the low byte is 0x63 (ref null) or 0x64 (ref), and
// the upper bits are the heap type, (typeidx << 1) or (abstract << 1 | 1).
enum {
    SWASHM_I32       = 0x7f,
    SWASHM_I64       = 0x7e,
    SWASHM_F32       = 0x7d,
    SWASHM_F64       = 0x7c,
    SWASHM_V128      = 0x7b,
    SWASHM_FUNCREF   = 0x70,
    SWASHM_EXTERNREF = 0x6f,
    SWASHM_EXNREF    = 0x69,      // 3.0
};

// External kinds, the binary encoding plus 1, so that 0 means "none".
enum {
    SWASHM_EXTERN_FUNC = 1,
    SWASHM_EXTERN_TABLE,
    SWASHM_EXTERN_MEMORY,
    SWASHM_EXTERN_GLOBAL,
    SWASHM_EXTERN_TAG,            // 3.0
};

// Flags for swashm_Limits.
enum {
    SWASHM_LIMITS_MAX = 1 << 0,   // max is present
    SWASHM_LIMITS_I64 = 1 << 1,   // 64-bit addresses or indices (3.0)
};

// Free memory [beg, end). swashm_load takes it by pointer: it allocates
// the module from beg upward, uses the space below end as scratch, and
// restores end before returning. swashm_newstore takes it by value and
// owns it from then on.
typedef struct {
    char *beg;
    char *end;
} swashm_Arena;

// Configuration. A zero field takes the default shown in brackets. The
// structural limits (counts, locals, body size, ...) are fixed at the JS
// API values; see "Limits" in the documentation.
typedef struct {
    uint32_t disable;        // SWASHM_F_* to turn off [0: all implemented]
    int64_t  memorypages;    // per i32 memory: maximum pages, and the cap
                             // on the reservation made at instantiation
                             // [65536 on 64-bit hosts, 4096 on 32-bit]
    int64_t  memory64pages;  // the same for i64 memories [262144; 4096]
    int64_t  tableslots;     // maximum entries per table [10,000,000]
    int64_t  stackbytes;     // value stack of each exec [1 MiB]
    int32_t  frames;         // active Wasm frames per exec [16384]
    int32_t  reentry;        // nested host-to-Wasm calls per store [16]
    int64_t  fuel;           // initial fuel of each new exec [2^34]
    int32_t  exnslots;       // (3.0) exception pool, in 8-byte slots [65536]
} swashm_Config;

// The outcome of an operation.
typedef struct {
    int         code;      // SWASHM_OK or another SWASHM_* code
    int         trap;      // SWASHM_TRAP_* when code is SWASHM_TRAPPED
    int64_t     offset;    // byte offset of the error or the trapping
                           // instruction in its module's binary, or -1
    char const *message;   // static, NUL-terminated, never null; "" on OK
    int         hostcode;  // SWASHM_TRAP_HOST: what the host function returned
} swashm_Result;

// Limits of a table or memory: min and max in pages or entries.
typedef struct {
    uint64_t min;
    uint64_t max;          // meaningful only with SWASHM_LIMITS_MAX
    int      flags;        // SWASHM_LIMITS_*
} swashm_Limits;

// A function type. The arrays belong to the module or store that owns
// the type. Slot counts include the second slot of each v128.
typedef struct {
    uint32_t const *params;
    ptrdiff_t       nparams;
    uint32_t const *results;
    ptrdiff_t       nresults;
    ptrdiff_t       paramslots;
    ptrdiff_t       resultslots;
} swashm_FuncType;

// A reference to an external object, tagged by kind (0: none).
typedef struct {
    int kind;              // SWASHM_EXTERN_* or 0
    union {
        swashm_Func   *func;
        swashm_Table  *table;
        swashm_Memory *memory;
        swashm_Global *global;
        swashm_Tag    *tag;
    } as;
} swashm_Extern;

// Description of a module's import. Strings point into the module and
// are not NUL-terminated (Wasm names may contain NUL).
typedef struct {
    char const     *module;
    ptrdiff_t       modulelen;
    char const     *name;
    ptrdiff_t       namelen;
    int             kind;      // SWASHM_EXTERN_*
    swashm_FuncType functype;  // kind FUNC or TAG
    swashm_Limits   limits;    // kind TABLE or MEMORY
    uint32_t        valtype;   // kind GLOBAL: its type; TABLE: element type
    int             mut;       // kind GLOBAL: 1 if mutable
} swashm_ImportInfo;

// Description of a module's export.
typedef struct {
    char const *name;
    ptrdiff_t   namelen;
    int         kind;          // SWASHM_EXTERN_*
} swashm_ExportInfo;

// A module, or the error that prevented it.
typedef struct {
    swashm_Module *module;     // null unless result.code == SWASHM_OK
    swashm_Result  result;
} swashm_Loaded;

// An instance, or the error that prevented it.
typedef struct {
    swashm_Instance *instance; // null unless result.code == SWASHM_OK
    swashm_Result    result;
} swashm_Instantiated;

// A view of linear memory. data never changes for the life of the memory
// (swashm reserves capacity up front); len changes when it grows. The
// contents are little-endian on every host.
typedef struct {
    uint8_t *data;
    uint64_t len;
} swashm_Bytes;

// A host function. Arguments arrive in slots[0..paramslots); write the
// results to slots[0..resultslots). Return:
//   0                          to return normally;
//   the code of a nested call  (SWASHM_TRAPPED, SWASHM_EXHAUSTED,
//                              SWASHM_HALTED, SWASHM_EXCEPTION) to
//                              propagate that outcome unchanged;
//   a negative value           to trap with SWASHM_TRAP_HOST, reported
//                              as hostcode.
// exec is the running exec: pass it to swashm_call to call back into
// Wasm, or to swashm_caller* to inspect the caller.
typedef int (*swashm_HostFunc)(void *user, swashm_Exec *exec, uint64_t *slots);


// Loading

// Decodes, validates and translates a binary module into arena. The
// module keeps no pointer to wasm, which the host may then free. Errors
// carry a kind, the byte offset of the first error, and a static
// message; the first error wins. On error, arena->beg is unchanged.
swashm_Loaded swashm_load(swashm_Arena *arena, swashm_Config const *config,
                          uint8_t const *wasm, ptrdiff_t len);

// Number of imports, in the order swashm_instantiate expects them.
ptrdiff_t swashm_nimports(swashm_Module *module);

// Describes import i, 0 <= i < swashm_nimports(). Out of range: kind 0.
swashm_ImportInfo swashm_importinfo(swashm_Module *module, ptrdiff_t i);

// Number of exports.
ptrdiff_t swashm_nexports(swashm_Module *module);

// Describes export i, 0 <= i < swashm_nexports(). Out of range: kind 0.
swashm_ExportInfo swashm_exportinfo(swashm_Module *module, ptrdiff_t i);


// Stores

// Creates a store owning all of arena. Returns null if the arena cannot
// hold the store header and its type registry root.
swashm_Store *swashm_newstore(swashm_Arena arena, swashm_Config const *config);

// Bytes still free in the store's arena.
ptrdiff_t swashm_storeavail(swashm_Store *store);

// Creates an exec: a value stack, a frame-record stack and a fuel counter
// (config.fuel). A store may have many execs (one per suspended
// computation), but only one runs at a time. Null on OOM.
swashm_Exec *swashm_newexec(swashm_Store *store);


// Host objects

// Creates a host function of the given type. The type's arrays are
// copied. Null on OOM, or on a type swashm cannot represent.
swashm_Func *swashm_newfunc(swashm_Store *store, swashm_FuncType type,
                            swashm_HostFunc fn, void *user);

// Creates a memory with limits (pages). It reserves min(max,
// config.memorypages) pages up front and zeroes the min pages. Null on
// OOM or invalid limits.
swashm_Memory *swashm_newmemory(swashm_Store *store, swashm_Limits limits);

// Creates a table of reftype with limits, every entry set to init. Null
// on OOM, invalid limits, or an invalid init handle.
swashm_Table *swashm_newtable(swashm_Store *store, uint32_t reftype,
                              swashm_Limits limits, uint64_t init);

// Creates a global of valtype with the initial value in value[0..1] (two
// slots for v128). Null on OOM or an invalid type or handle.
swashm_Global *swashm_newglobal(swashm_Store *store, uint32_t valtype,
                                int mut, uint64_t const *value);

// (3.0) Creates a tag whose type must have no results. Null on OOM.
swashm_Tag *swashm_newtag(swashm_Store *store, swashm_FuncType type);


// Instantiation

// Links module against imports (one entry per swashm_importinfo, in
// order), allocates the instance, and applies the element and data
// segments. It does not run the start function: call swashm_start next.
//   SWASHM_EUNKNOWNIMPORT, SWASHM_EINCOMPATIBLE, SWASHM_EOOM,
//   SWASHM_ELIMIT, SWASHM_EBADARG:
//       nothing visible changed;
//   SWASHM_TRAPPED:
//       a segment was out of bounds. Writes made by earlier segments
//       persist, and objects of the failed instance stay alive (they may
//       now be reachable through shared tables). instance is null.
// Imported tables and memories match on their *current* size.
swashm_Instantiated swashm_instantiate(swashm_Store *store,
                                       swashm_Module *module,
                                       swashm_Extern const *imports,
                                       ptrdiff_t nimports);

// Runs the instance's start function, if any, as an ordinary call on
// exec (fuel, suspension and reentry rules included). SWASHM_OK when
// there is no start function.
swashm_Result swashm_start(swashm_Exec *exec, swashm_Instance *instance);

// Looks up an export by name. kind 0 if absent.
swashm_Extern swashm_export(swashm_Instance *instance,
                            char const *name, ptrdiff_t namelen);


// Execution

// Calls func with arguments in slots[0..paramslots) and, on SWASHM_OK,
// leaves the results in slots[0..resultslots). len must be at least
// max(paramslots, resultslots). Allowed on an idle exec, or, from inside
// a host function, on the exec that is running it (reentry), up to
// config.reentry deep. On SWASHM_OUTOFFUEL, the computation is suspended
// in exec: add fuel and call swashm_resume, or swashm_reset.
swashm_Result swashm_call(swashm_Exec *exec, swashm_Func *func,
                          uint64_t *slots, ptrdiff_t len);

// Continues a computation suspended by SWASHM_OUTOFFUEL. Results go to
// slots, as for the original swashm_call. Not allowed from inside a host
// function.
swashm_Result swashm_resume(swashm_Exec *exec, uint64_t *slots, ptrdiff_t len);

// Abandons a suspended or halted computation, making exec idle. Memory,
// tables and globals keep whatever the computation wrote.
void swashm_reset(swashm_Exec *exec);

// Sets the remaining fuel. One unit is one Wasm instruction (end and else
// are free); bulk operations, memory.grow and local zeroing cost one unit
// per 64 bytes; (3.0) try_table costs 1 plus its catch clauses, and a
// throw one unit per 64 bytes of payload. Regions are prepaid, so the fuel
// left after an early exit can be lower than the instructions actually
// executed. A host function may charge for its own work by lowering it.
void swashm_setfuel(swashm_Exec *exec, int64_t fuel);

// Returns the remaining fuel. (3.0) It can be slightly negative after an
// exception-pool collection, which is charged after the fact; the next
// charge then suspends.
int64_t swashm_fuel(swashm_Exec *exec);

// Inside a host function: the instance of the calling Wasm function, or
// null when a host function was called directly by the host.
swashm_Instance *swashm_callerinstance(swashm_Exec *exec);

// Inside a host function: memory 0 of the calling instance, or null.
swashm_Memory *swashm_callermemory(swashm_Exec *exec);


// Objects

// The type of a function, valid for the life of its owner.
swashm_FuncType swashm_functype(swashm_Func *func);

// The funcref handle of a function (never 0).
uint64_t swashm_funcref(swashm_Func *func);

// The function behind a funcref handle, or null for 0 or an invalid handle.
swashm_Func *swashm_reffunc(swashm_Store *store, uint64_t ref);

// The current bytes of a memory.
swashm_Bytes swashm_memorybytes(swashm_Memory *memory);

// Grows a memory by delta pages, zeroing them. Returns the old size in
// pages, or -1 if the result would exceed its max or its reservation.
int64_t swashm_memorygrow(swashm_Memory *memory, uint64_t delta);

// The number of entries in a table.
uint64_t swashm_tablesize(swashm_Table *table);

// Entry i of a table, or 0 when i is out of range.
uint64_t swashm_tableget(swashm_Table *table, uint64_t i);

// Sets entry i. Returns 1 on success, 0 if i is out of range or ref is
// an invalid handle for the table's type.
int swashm_tableset(swashm_Table *table, uint64_t i, uint64_t ref);

// Grows a table by delta entries set to init. Returns the old size, or
// -1 beyond its max, config.tableslots, or on OOM.
int64_t swashm_tablegrow(swashm_Table *table, uint64_t delta, uint64_t init);

// The value type of a global.
uint32_t swashm_globaltype(swashm_Global *global);

// Writes a global's value to value[0..1] (two slots for v128).
void swashm_globalget(swashm_Global *global, uint64_t *value);

// Sets a mutable global. Returns 0 if it is immutable, or if value holds
// an invalid handle.
int swashm_globalset(swashm_Global *global, uint64_t const *value);


// Exceptions (3.0)

// Inside a host function: throws a new exception of tag with its fields
// in slots. Returns SWASHM_EXCEPTION, for the host function to return.
int swashm_throw(swashm_Exec *exec, swashm_Tag *tag, uint64_t const *slots);

// After a call returned SWASHM_EXCEPTION: the exception. It stays valid
// until the next call, resume or reset on any exec of the store.
swashm_Exn *swashm_exception(swashm_Exec *exec);

// The tag of an exception.
swashm_Tag *swashm_exntag(swashm_Exn *exn);

// Copies an exception's fields to slots (paramslots of its tag's type).
void swashm_exnfields(swashm_Exn *exn, uint64_t *slots);

// Inside a host function: rethrows exn (for example one returned by a
// nested call). Returns SWASHM_EXCEPTION, for the host function to return.
int swashm_rethrow(swashm_Exec *exec, swashm_Exn *exn);

#ifdef __cplusplus
}
#endif
#endif
```

### 3.1 Usage, and why the API looks like this

```c
char *block = ...;                                 // host memory
swashm_Arena a = {block, block + 64<<20};
swashm_Config cfg = {0};
cfg.memorypages = 256;                            // 16 MiB per memory
swashm_Loaded l = swashm_load(&a, &cfg, wasm, wasmlen);
if (l.result.code) { report(l.result); return; }
swashm_Store *s = swashm_newstore(a, &cfg);       // owns the rest of the block
swashm_Exec  *x = swashm_newexec(s);
swashm_Instantiated in = swashm_instantiate(s, l.module, imports, n);
swashm_Result r = swashm_start(x, in.instance);
swashm_Extern f = swashm_export(in.instance, "run", 3);
uint64_t slots[2] = {1000};
swashm_setfuel(x, 1000000000);
r = swashm_call(x, f.as.func, slots, 2);
while (r.code == SWASHM_OUTOFFUEL) {               // preemptive scheduling
    swashm_setfuel(x, 1000000000);
    r = swashm_resume(x, slots, 2);
}
```

Design notes:

- **Slots instead of tagged values.** The function type already says what
  each slot holds, and slots are exactly the internal representation, so
  a call is a copy.
  - Floats are bits on every boundary (decision kept).
  - A v128 as two slots of raw LE bytes needs no conversion on
    big-endian hosts.
- **The import array follows the module's import order, with no resolver
  callback.** Resolution is a host concern (the runner keeps a registry):
  - a null entry means "unknown import";
  - a mismatch means "incompatible import type".
- **Instantiation is two-phase.** `swashm_instantiate` runs no Wasm code,
  so it never needs fuel, an exec, or reentry rules.
  - `swashm_start` is an ordinary call: it can be metered, suspended and
    resumed.
  - The spec runner treats a start trap as `assert_uninstantiable`.
  - wasm3 splits the two steps the same way (`m3_RunStart`).
- **Exec separate from store.** Several suspended computations can coexist
  in one store, which a fuel-based scheduler needs. The reentry limit is
  per store, because the native stack is per thread and a store is
  single-threaded.
- **Total functions.**
  - Out-of-range indices, wrong stores and calls on a suspended exec
    return 0, null or `SWASHM_EBADARG`, never undefined behavior.
  - Every object records its store, so cross-store misuse costs one
    compare.
- **Rejected:**
  - *Tagged `swashm_Value` structs:* they need a type field the type
    already gives, and a conversion per value.
  - *A resolver callback for imports:* extra control flow and lifetime
    questions for no gain.
  - *`malloc`-style allocator callbacks:* the arena model is simpler, and
    an optional reservation hook can be appended to `swashm_Config` later
    without breaking anything (§4.4).
  - *Running start inside instantiate:* it would put fuel and suspension
    inside instantiation.

---

## 4. Memory management and OOM

### 4.1 One arena, two ends

swashm uses one arena type with two allocation directions:
- **permanent** objects come from the front;
- **scratch** comes from the back.

Scratch is released by restoring `end`. This avoids the classic hazard of
a scratch arena copied from perm, which overlaps perm (a pitfall noted in
the skeeto-style reference). It also spares C hosts from sizing a second
arena: scratch and IR share whatever is free.

```cpp
struct Arena {
    byte *beg;   // permanent allocations grow up from here
    byte *end;   // scratch allocations grow down from here
};

// Front allocation, zeroed. Returns null instead of aborting; the call
// site turns that into SWASHM_EOOM (sticky during load).
template<typename T>
static T *alloc(Arena *a, iz count = 1)
{
    iz size = sizeof(T);
    iz pad  = -(uz)a->beg & (alignof(T) - 1);
    if (count < 0 || count >= (a->end - a->beg - pad)/size) {
        return 0;
    }
    T *r = (T *)(a->beg + pad);
    a->beg += pad + count*size;
    xset(r, 0, count*size);
    return r;
}

// Back allocation for scratch, zeroed. Released by restoring a->end.
template<typename T>
static T *allocback(Arena *a, iz count = 1)
{
    iz size  = sizeof(T);
    iz avail = a->end - a->beg;
    if (count < 0 || count >= avail/size) {
        return 0;
    }
    iz off = avail - count*size;                    // relative to a->beg
    off -= (uz)(a->beg + off) & (alignof(T) - 1);
    if (off < 0) {
        return 0;
    }
    a->end = a->beg + off;
    xset(a->end, 0, count*size);
    return (T *)a->end;
}

// Uninitialized front allocation, for memory reservations.
static byte *reservebytes(Arena *a, iz len, iz align);

// Scratch stacks grow by doubling into fresh back space. The old copy is
// garbage until the scratch mark is restored, at most 2x the live size.
template<typename T>
struct Stack {
    T  *data;
    i32 len;
    i32 cap;
};

template<typename T>
static b32 push(Arena *a, Stack<T> *s, T v)
{
    if (s->len == s->cap) {
        if (s->cap > 0x3fffffff) return 0;
        i32 cap = s->cap ? 2*s->cap : 64;
        T *p = allocback<T>(a, cap);
        if (!p) return 0;
        xcpy(p, s->data, (iz)s->len*(iz)sizeof(T));
        s->data = p;
        s->cap  = cap;
    }
    s->data[s->len++] = v;
    return 1;
}
```

`xcpy`, `xmov` and `xset` are ariel's helpers. Each wraps
`__builtin_memcpy` / `memmove` / `memset` and skips the call when the
length is 0, because a null pointer with length 0 is UB for the libc
functions. These three are the only libc symbols the library references.

### 4.2 During load

Arena layout while `swashm_load` runs:

```
beg (moves up)                                                 end (moves down)
 | Module | types | imports | Code[] | IR f0 | map f0 | IR f1 | ... ->   <- scratch
                                              ^ the IR end is arena->beg
scratch: validator operand and control stacks, local-type table, the
pending fuel charge sites, the trap-map buffer, the verifier's bitset.
Reset (end restored) after every function.

after load:   | Module ... IR ... data segments |  beg' ....................  end
```

- **The IR is built in place at the front.** `arena->beg` *is* the IR
  end. Every emit checks against the current `arena->end`, and every
  scratch allocation checks against the current `beg`, so the two cannot
  overlap. No IR size has to be guessed and nothing is copied afterwards.
  - Patching (displacements, retargeting, fuel costs) writes cells
    behind `beg`.
  - Removing a trailing instruction moves `beg` back.
- **Per-function scratch reset.**
  - The validator's stacks, the expanded local types (at most 50,000 ×
    4 bytes), and the trap-map buffer live in scratch, and the scratch
    mark is restored after each function.
  - The trap map is copied to the front after its function's IR.
  - Peak scratch is the largest single function's need, not the sum.
- **Everything the module keeps is copied:** data segments, names, and
  the bytes of constant expressions. The host may free the binary after
  load.
- **Failure restores `arena->beg`**, so a failed load leaves the host's
  arena exactly as it was.

### 4.3 In a store

`swashm_newstore` places the `Store` at the front of the block and owns
the rest. Every allocation in the store comes from the front, and nothing
is freed until the host discards the block.

| Object | Allocated when | Size |
|---|---|---|
| Store, type-registry root | `swashm_newstore` | about 200 B |
| Exec: value stack + frame records | `swashm_newexec` | `stackbytes` + `frames` × 24 B (default 1 MiB + 384 KiB) |
| canonical FuncType | first instantiation that needs it | 32 B + 4 B per value type |
| per-Module type cache entry | first instantiation of that module | 8 B × module types |
| Instance + index arrays | instantiation | 8 B × (types + funcs + tables + mems + globals + tags + elems + datas) |
| Func objects, handles | instantiation, `swashm_newfunc` | 40 B per function; handle table doubles |
| Memory + reservation | instantiation, `swashm_newmemory` | min(max, `memorypages`) × 64 KiB, not zeroed except min pages |
| Table + storage | instantiation, `swashm_newtable`, `table.grow` | 8 B per entry; copy-and-double |
| Global | instantiation, `swashm_newglobal` | 32 B |
| evaluated element segments | instantiation | 8 B per element (handles are per instance) |
| exception pool (3.0) | first instantiation of a module that can box exceptions | `exnslots` × 8 B |

**In 2.0, the interpreter allocates nothing at run time except
`table.grow`.** Memory growth uses the reservation.

### 4.4 Linear memory: an immutable base

**Policy.** At instantiation, or in `swashm_newmemory`, reserve
`min(declared max, memorypages)` pages of address space from the store
arena, without zeroing. Then zero the `min` pages.

`memory.grow` behaves as follows:
- it charges fuel (1 unit per 64 bytes, that is 1,024 per page) before
  doing anything;
- it zeroes the new pages and bumps the size;
- it returns −1 beyond the reservation;
- it never allocates and never moves the memory.

The spec always allows a grow to fail (`exec/instructions.rst`, the note
under `memory.grow`).

Why not copy-on-grow, which wasm3 uses:

1. **Safety.** With a moving base, every handler that can be reached
   after a grow must refresh its cached base pointer:
   - after a call returns;
   - after a host call;
   - after a throw is caught;
   - after `memory.grow` itself.

   One missed refresh writes into *stale arena memory*. ASan cannot see
   that, because every arena byte is addressable. With an immutable base
   the bug class does not exist, and I7 holds by design.
2. **Host pointers stay valid.** `swashm_memorybytes(m).data` never
   changes, so host functions can keep it.
3. **No copying.** No 2x garbage, and no O(size) pause at a grow.

**Cost: address space.** A memory without a declared max reserves
`memorypages` pages. E2 measured what the 2.0 suite needs:
- 1,599 modules are instantiated;
- they declare 296 memories, of which 206 have no max;
- the largest min is 3 pages;
- `memory_grow.wast` grows one memory to 804 pages.

Total reservation in the worst file (`simd/simd_align`) per cap:

| `memorypages` cap | worst file total |
|---|---|
| 65,536 (4 GiB, JS default) | 180 GiB |
| 16,384 | 45 GiB |
| 1,024 | 2.8 GiB (46,081 pages) |
| 64 | 0.2 GiB (2,881 pages) |

Consequences:

- **64-bit POSIX hosts** can hand swashm a large lazily committed block,
  e.g. a 64 GiB `mmap` with `MAP_NORESERVE`. Reserved but untouched pages
  cost nothing, because swashm never writes beyond the current size. The
  default `memorypages` (65,536) is fine there.
- **Windows hosts commit what they allocate.** Use a smaller
  `memorypages`, e.g. 1,024, or a block sized to the workload.
- **32-bit hosts default to 4,096 pages (256 MiB),** since iz cannot even
  express 4 GiB. The spec runner uses 64 pages per file on 32-bit hosts,
  with a per-file override of 1,024 for `memory_grow.wast` (a table in
  `tests/CMakeLists.txt`).
- **Failure is loud.** A reservation that does not fit fails
  instantiation with `SWASHM_EOOM` and the message "cannot reserve linear
  memory: lower memorypages or enlarge the arena". It never degrades
  silently.
- **Deferred:** an optional reservation hook in `swashm_Config` (reserve
  and commit callbacks), for hosts that want each memory in its own
  mapping. It can be appended to the struct later, with zero meaning "use
  the arena", and no existing behavior changes.

### 4.5 Tables: copy-and-double

- No code caches a table's element pointer:
  - `call_indirect` and the table instructions read `t->elems` each time;
  - the host API works by index.
- So tables can move. `table.grow` allocates
  `max(newsize, 2 × capacity)`, capped at `min(max, tableslots)`, copies,
  and abandons the old storage. Arena garbage is bounded by 2x the final
  capacity.
- No reservation is needed. This matters because `table.wast`
  instantiates `(table 0 0xffff_ffff funcref)`, and 73 of the suite's
  267 tables have no max.

### 4.6 OOM handling

**Load.**
- A `Loader` carries a sticky `Err`. Every front or back allocation goes
  through a helper that sets `SWASHM_EOOM` on failure (unless an error is
  already set) and returns null.
- There are about 25 sites: the module arrays, type value arrays, names,
  segments, constant expressions, scratch stacks, the trap map and the
  verifier bitset. Each site checks and returns.
- **Emission never checks.** `emit()` returns a pointer to write the
  instruction to: either the IR end, or, once the arena is exhausted, a
  small `sink` buffer inside the Loader, after setting the sticky error.
- The per-instruction loop checks the sticky error once per Wasm
  instruction.
- Label binding, the only place that reads IR back, is skipped once the
  error is set.

**Instantiation.**
- Steps 1-4 do all the allocation: import matching, type interning,
  allocation of every object, and evaluation of global and element
  initializers.
- Only then do steps 5-6 write to shared objects (segment
  initialization), with no allocation at all.
- So an OOM can only happen before any visible effect. The garbage left
  in the store arena is invisible.
- Interned types may remain, but canonical types have no semantic
  effect.

**Run time.**
- `table.grow` OOM returns −1, which the spec allows.
- The 3.0 exception pool is preallocated, so its exhaustion is a
  resource trap (§12.6), not OOM.
- Creating host objects returns null.

**Rejected:**

| Alternative | Why not |
|---|---|
| `longjmp` / `__builtin_setjmp` on OOM | libc, or a builtin clang does not support on arm64 (skeeto-style pitfall list). It also skips cleanup of partial state, and complicates reasoning about what was written |
| Worst-case reservation up front (e.g. 32 × body size for IR) | wastes or exceeds small arenas; a 7.6 MB body would need about 245 MB of headroom |
| A separate scratch arena argument | C hosts would have to guess its size, and its exhaustion would be independent of perm |

OOM testing is in §10.5: an allocation fault counter, plus arena-size
sweeps over the whole spec corpus.

---

## 5. Internal data structures

### 5.1 Base

The base is the canonical skeeto base, pasted verbatim (from
`~/src/skeeto.github.com/_ssg/base.cpp`) and guarded by
`SWASHM_HOSTBASE`. It provides:
- `u8 i32 u32 i64 u64 iz uz b32 byte`;
- `countof`;
- `Str` with `operator[]` and `operator==`;
- `cut`, `hash`, `clone`, and the `Map<V>` hash trie with
  `upsert(Map **, Str, Arena *)`.

Two changes:
- `alloc` returns null instead of calling `os_oom` (§4.1);
- `assert` is replaced by `affirm` / `harden` (§2.2).

Added: `u16 i16`, the `Stack<T>` above, and `loadle16/32/64` /
`storele*` helpers. On big-endian hosts these do `memcpy` plus
`__builtin_bswap*`; on little-endian hosts they are plain `memcpy`.

### 5.2 Value types

```cpp
// Low byte: the binary code (0x7f i32 ... 0x7b v128, 0x70 funcref, 0x6f
// externref, 0x69 exnref, 0x63/0x64 ref null/ref). Bits 8..31: the heap
// type of a reference, (typeidx << 1) or (abstract code << 1 | 1).
// VT_BOT (0) is the validator's "Unknown" in unreachable code.
using ValType = u32;
enum : u8 { VT_BOT = 0, VT_I32 = 0x7f, VT_I64 = 0x7e, VT_F32 = 0x7d,
            VT_F64 = 0x7c, VT_V128 = 0x7b, VT_FUNCREF = 0x70,
            VT_EXTERNREF = 0x6f, VT_EXNREF = 0x69, VT_REFNULL = 0x63,
            VT_REF = 0x64 };

static i32 vtslots(ValType t) { return (u8)t == VT_V128 ? 2 : 1; }
```

The 2.0 shorthand `funcref` is stored as `0x63 | (FUNC << 1 | 1) << 8`,
so 3.0 subtyping compares one representation. Short forms are expanded
at decode time.

### 5.3 Function types and the store registry

```cpp
struct FuncType {
    ValType *types;        // params, then results
    i32      nparams;
    i32      nresults;
    i32      paramslots;   // v128 counts 2
    i32      resultslots;
    u64      hash;         // over (nparams, nresults, types)
};
```

**Modules are store-independent.** A module's types are module-local
`FuncType`s.

At instantiation, the store interns each one:
- the key is the structure of the type;
- the lookup is a `Map`-style hash trie keyed by the type bytes;
- the result goes into `inst->types[i]`, a canonical `FuncType *`.

A per-Module cache in the store makes the second instantiation of a
module O(1) per type.

`call_indirect` then compares `f->type == inst->types[y]`, one pointer
compare, across any number of instances and modules. That is
`execution.md` §3.3's "intern types".

**3.0:** the registry interns whole `rec` groups, so a type's identity
is (group, index). Without GC `sub` declarations every type is final,
and equality stays a pointer compare (§12.5).

### 5.4 Module and Code

```cpp
struct Code {                // one per defined function, shared by instances
    Cell   *ir;              // first instruction (always ENTRY)
    i32     len;             // in cells
    u16     nslots;          // frame size: params + locals + temporaries
    u16     nparams;         // in slots
    u16     nresults;        // in slots
    u32     type;            // module type index
    u32     offset;          // body offset in the binary (for errors)
    u32    *map;             // pairs (cell index, binary offset) at trapping
    i32     nmap;            // instructions and calls, sorted by cell
    // 3.0: Handler *handlers; i32 nhandlers;   (§12.6)
};

struct ConstExpr {           // validated bytes, evaluated at instantiation
    u8 *code;
    i32 len;
};

struct Import {
    Str module;
    Str name;
    u8  kind;                // EXTERN_*
    u32 index;               // the index within its kind's space
    u32 type;                // func, tag: type index
    ValType vt;              // global: type; table: element type
    b32 mut;
    Limits limits;           // table, memory
};

struct ElemSeg {
    u8        mode;          // ACTIVE, PASSIVE, DECLARATIVE
    u32       table;
    ConstExpr offset;
    ValType   type;
    ConstExpr *items;        // one expression per element
    i32       count;
};

struct DataSeg {
    u8        mode;          // ACTIVE, PASSIVE
    u32       memory;
    ConstExpr offset;
    u8       *bytes;         // copied from the binary
    i64       len;
};

struct Module {
    FuncType  *types;     i32 ntypes;
    Import    *imports;   i32 nimports;
    u32       *functypes; i32 nfuncs;     // type index per function, imports first
    Code      *codes;     i32 ncodes;     // defined functions
    TableDecl *tables;    i32 ntables;    // imports first
    MemDecl   *mems;      i32 nmems;
    GlobDecl  *globals;   i32 nglobals;
    TagDecl   *tags;      i32 ntags;      // 3.0
    Export    *exports;   i32 nexports;
    Map<Export *> *exportmap;             // name -> export, also detects duplicates
    ElemSeg   *elems;     i32 nelems;
    DataSeg   *datas;     i32 ndatas;
    i32        start;                     // -1: none
    i32        nfuncimports, ntableimports, nmemimports, nglobalimports,
               ntagimports;
    u32        features;                  // features enabled at load
    b32        boxesexn;                  // 3.0: needs the exception pool
};
```

**The IR shares nothing mutable.**
- Direct calls embed `Code *`.
- Everything instance-specific is reached through the current instance:
  globals, tables, imported functions, memories, segments.
- Hence one translation serves all instances (decision kept).

### 5.5 Runtime objects

```cpp
struct Func {                // a funcref names one of these by handle
    FuncType *type;          // canonical (store registry)
    Code     *code;          // Wasm function, or null for a host function
    Instance *inst;          // its instance (Wasm), or null
    swashm_HostFunc host;
    void     *user;
    u32       handle;        // index in store->funcs, never 0
    Store    *store;
};

struct Memory {
    u8   *base;              // immutable
    u64   size;              // bytes, only grows
    u64   cap;               // reserved bytes
    u64   max;               // pages
    b32   i64;               // address type (3.0)
    Store *store;
};

struct Table {
    u64  *elems;             // handles (funcref, exnref) or host values (externref)
    u64   size;
    u64   cap;
    u64   max;
    ValType type;
    b32   i64;               // index type (3.0)
    Store *store;
};

struct Global {
    u64     val[2];          // two slots for v128
    ValType type;
    b32     mut;
    Store  *store;
};

struct Instance {
    Module    *module;
    Store     *store;
    FuncType **types;        // canonical, by module type index
    Func     **funcs;        // imports first
    Table    **tables;
    Memory   **mems;
    Global   **globals;
    Tag      **tags;         // 3.0
    u64      **elems;        // evaluated passive segments; null once dropped
    i32       *elemlens;
    b32       *datadropped;
    u8        *mem0;         // mems[0]->base, cached for instance switches
};

struct Store {
    Arena      arena;
    Config     config;       // defaults filled in
    TypeReg    types;        // canonical FuncTypes (hash trie)
    Map<FuncType **> *modcache;  // Module * (as bytes) -> canonical array
    Func     **funcs;        // handle table; funcs[0] = null
    i32        nfuncs, capfuncs;
    i32        depth;        // host-to-Wasm nesting (reentry)
    Exec      *running;      // exec currently running, or null
    ExnPool    exns;         // 3.0
};
```

**Handles.**
- A funcref value is `Func::handle`, a u32 index into `store->funcs`
  with 0 = null.
- Dereferencing is `harden(h < store->nfuncs)` followed by a load.
  `store->funcs` grows by copy-and-double; nothing caches it.
- Cost: one compare and one load per indirect call.
- Payoff: a validator or translator bug that lets an integer flow into a
  funcref (I9) yields a wrong function, whose type `call_indirect` then
  checks, or a fail-stop. Never a wild pointer.
- externref values are opaque host u64s and are never dereferenced.

### 5.6 Exec and frame records

```cpp
struct Frame {               // one per active Wasm call: 24 B (12 B on 32-bit)
    Cell const *ret;         // where the caller continues
    u64        *fp;          // the caller's frame
    Instance   *inst;        // the caller's instance
};

struct Exec {
    i64      fuel;           // hot fields first
    Instance *inst;          // current instance
    u8      *mem;            // inst->mem0
    u64      memsize;        // inst->mems[0]->size (when nmems > 0)
    u64     *stack;          // value stack [stack, stackend)
    u64     *stackend;
    Frame   *frames;         // frame records [frames, framelimit)
    Frame   *frametop;
    Frame   *framelimit;
    Store   *store;
    // suspension and diagnostics
    Cell const *ip;          // saved at OUTOFFUEL, traps, host calls
    u64     *fp;
    u64     *sp;             // base for a nested run (reentry)
    i32      state;          // IDLE, RUNNING, SUSPENDED, HALTED
    i32      trap;           // SWASHM_TRAP_*
    i32      hostcode;
    // 3.0: pending exception: tag + payload buffer (max tag slots)
};
```

The `run()` registers (`ip`, `fp`, `mem`, `memsize`) are copies of the
exec's fields. They are written back only on exits:
- traps;
- `OUTOFFUEL`;
- host calls;
- returning from the bottom frame.

So the exec is consistent exactly at those points.

---

## 6. Decoder and validator

### 6.1 Principles

1. **One pass, in binary order, no recursion, no rewinding.**
   - Every definition precedes its uses in the binary: types, imports,
     functions, then globals, exports and elements, then the data count
     before code (`binary-validation.md` §2.10).
   - So decoding and validation interleave with no fixups.
   - Function bodies are decoded, validated and translated in one loop
     per function (§6.6).
2. **Every read is bounded by a sub-reader,** and every allocation by the
   bytes that encode it (§6.3).
3. **First error wins,** with `{kind, offset, message}`.
   - The kind is decided by the check that fails: malformed if a decoding
     rule fails, invalid if a typing rule fails.
   - Check order is chosen so the category matches the reference
     interpreter wherever the suite can tell (§6.4).
4. **The feature mask is consulted only at decision points:**
   - which opcodes exist;
   - which immediate encodings are legal (limits flags, memarg bit 6,
     memory index bytes);
   - which section ids exist;
   - which typing rules apply (constant expressions, subtyping).

   With `disable = SWASHM_F_V3` the decoder is exactly 2.0, which keeps
   the 29 verdicts that change under 3.0 correct (`testing.md` §5.6).

### 6.2 The reader

```cpp
struct Err {
    i32         kind;      // 0, SWASHM_EMALFORMED, EINVALID, ELIMIT, EOOM
    i64         offset;    // in the binary
    char const *msg;       // from messages.inc
};

struct Reader {
    u8  *base;             // start of the binary, for offsets
    u8  *p;                // next byte
    u8  *end;              // end of this bounded region
    Err *err;              // sticky, shared by all sub-readers
    b32  inner;            // section or function: picks the end-of-input message
};

static void fail(Err *e, i32 kind, i64 offset, char const *msg)
{
    if (!e->kind) {
        e->kind   = kind;
        e->offset = offset;
        e->msg    = msg;
    }
}

// A sub-reader over the next len bytes. Overrunning the parent is
// malformed. The parent skips past the region whatever the child reads.
static Reader sub(Reader *r, u32 len);

// Unsigned LEB128 of at most `bits` bits (32 or 64), with the reference
// interpreter's message order: "too large" before "too long".
static u64 rduleb(Reader *r, i32 bits)
{
    u64 v = 0;
    for (i32 shift = 0;; shift += 7) {
        if (r->p == r->end) {
            fail(r->err, SWASHM_EMALFORMED, r->p - r->base,
                 r->inner ? MSG_UNEXPECTED_END_SECTION : MSG_UNEXPECTED_END);
            return 0;
        }
        u8 b = *r->p++;
        if (shift + 7 >= bits) {                    // byte at maximum length
            if ((b & 0x7f) >> (bits - shift)) {
                fail(r->err, SWASHM_EMALFORMED, r->p - 1 - r->base,
                     MSG_INTEGER_TOO_LARGE);
                return 0;
            }
            if (b & 0x80) {
                fail(r->err, SWASHM_EMALFORMED, r->p - 1 - r->base,
                     MSG_INTEGER_TOO_LONG);
                return 0;
            }
        }
        v |= (u64)(b & 0x7f) << shift;
        if (!(b & 0x80)) {
            return v;
        }
    }
}
```

- **Signed reads.** `rdsleb(r, 32|33|64)` works the same way. At maximum
  length, the unused bits must all equal the sign bit: allowed tails are
  `00-07`/`78-7F` for s32, `00-0F`/`70-7F` for s33, and `00`/`7F` for
  s64.
- **Type bytes** are read as a 1-byte signed LEB, as the reference does.
  A continuation bit gives "integer representation too long", which
  matches `binary-leb128.wast`'s `e0 7f` case by message as well as by
  category.
- **Names** are a `u32` length, then a sub-reader, then UTF-8 validation
  (`binary-validation.md` §1.4). The validation rejects:
  - overlong forms;
  - surrogates (`ED A0..BF`);
  - code points above `F4 8F`;
  - truncated sequences.

  The error is malformed "malformed UTF-8 encoding" (528 cases in 2.0).
- **After an error,** reads return 0 without advancing. Loops whose
  count was read before the error therefore stay bounded by the input,
  and callers check the sticky error only at loop boundaries.

### 6.3 Bounding counts and memory

| Quantity | Rule | Error |
|---|---|---|
| any `vec` count | `count <= r->end - r->p` (each element takes at least 1 byte) | malformed "length out of bounds" |
| module size | `len <= 1 GiB` | limit "module too large" |
| types, functions, imports, exports, globals, tags | each ≤ 1,000,000 (counting imports) | limit |
| data segments, tables | ≤ 100,000 | limit |
| memories | 2.0: ≤ 1 (invalid "multiple memories"); 3.0: ≤ 100 (limit) | |
| params, results per type | ≤ 1,000 each | limit |
| elements per segment | ≤ 10,000,000 | limit |
| body size | ≤ 7,654,321 bytes | limit |
| locals | 64-bit sum: ≥ 2^32 is **malformed** "too many locals" (the spec rule, checked first); > 50,000 including params is **limit** "too many locals" | |
| frame slots | params + locals + max operand depth + call overlap ≤ 65,535 | limit "function frame too large" |
| validator work | ≤ 16 × module bytes + 2^20 type operations | limit "module too complex" |

Notes:

- **The structural limits live in `src/limits.inc`,** at the JS API
  values. Each is `#ifndef`-overridable, so fuzz builds can shrink them
  and reach the limit paths quickly.
- **Locals.** Expanded per-local types (u32 each) go to per-function
  scratch: at most 50,000 × 4 = 200 KB, released after the function.
  That beats binary-searching runs, because `local.get` is the most
  frequent instruction.
- **The work budget closes an amplification the count rules miss.**
  Validation work per instruction is O(arity): `call` pops P and pushes
  R values, and `br_table` checks every target against the default
  label's arity. With P = R = 1,000, a 2-byte `call` costs 2,000 type
  operations, about 1,000 per input byte.
  - A 7.6 MB body of such calls would take seconds, and a 1 GiB module
    of them minutes.
  - The validator counts value pushes, pops and label checks. Normal
    LLVM output is about 1-2 per byte (to be confirmed on the spec
    corpus and kernels in M1: the gate requires every module ≤ 25% of
    budget).
  - So 16 per byte rejects only pathological modules, and does so
    deterministically.
  - It is the only limit here that the spec does not list, so it gets
    its own message.
- **Memory bounds.**
  - The validator's operand stack never exceeds 65,535 entries, because
    the slot index *is* the depth and is capped.
  - The control stack never exceeds body/2 frames of 28 bytes.
  - Together with the IR bound (§7.10), this gives load memory ≤ 40 ×
    module bytes + 1 MiB (§1.3). Fuzz builds assert it from the arena's
    high-water marks.

### 6.4 Errors and messages

- **The message catalog.** All messages are entries of `src/messages.inc`:
  `MSG(TYPE_MISMATCH, "type mismatch")`.
  - Errors carry a `char const *` into that table.
  - The texts are the reference interpreter's, taken from the catalogs in
    `binary-validation.md` §1.11/§2.8 and `testing.md` §3.4.
  - A unit test checks that every catalog entry is used at least once
    (by grepping the sources), so a typo cannot hide.
- **Category alignment** is mostly a matter of check order:
  - the 64-bit locals sum is checked against 2^32 (malformed) before the
    50,000 limit;
  - align ≥ 32 is malformed in 2.0, "malformed memop flags", before the
    natural-alignment rule, invalid "alignment must not be larger than
    natural";
  - an illegal opcode in a constant expression is malformed, while a
    legal non-constant opcode is invalid, "constant expression
    required";
  - `else` outside an `if`, and a missing final `end`, are malformed;
  - bytes after the final `end` are "section size mismatch";
  - running out first is "unexpected end of section or function".
- **No decode-only continuation.**
  - `binary-validation.md` §2.10 suggests that after the first
    *validation* error, decoding should continue in decode-only mode, so
    that a later malformed byte wins (the spec's precedence).
  - I propose not to, and the orchestrator's decision says the same
    (first error wins). It adds a second mode to the hottest loop, and
    the research found no test that needs it.
  - The runner counts malformed↔invalid swaps as warnings (§10.2). If
    any appear, they are a category bug list for M1, and the
    continuation can be revisited then.
- **Offsets** are the position of the failing byte. The runner does not
  compare them; they serve humans and fuzz triage.

### 6.5 Module-level decoding

**Section order.**
- Section ids map to ranks: `1 2 3 4 5 6 7 8 9 12 10 11` (2.0). With
  exceptions enabled, id 13 (tag) ranks between memory and global.
- Ranks must strictly increase; violations are "unexpected content after
  last section".
- An unknown id is "malformed section id".
- Custom sections (id 0) may appear anywhere. Their name must be valid
  UTF-8 and their payload is skipped. The `name` section is not parsed.
- Each section is decoded through `sub()`. Leftover bytes are "section
  size mismatch".

**Cross-section checks.**
- "function and code section have inconsistent lengths": the function
  and code counts must be equal, with an absent section counting 0.
- The data count must equal the data section's count when both exist.
- `memory.init` or `data.drop` require a data count section.

**What each section decodes to.**
- **Types** become module-local `FuncType`s. Each value-type array is
  bounded by its own count rule.
- **Imports:**
  - kinds 0-3, plus 4 (tag) with exceptions enabled; anything else is
    "malformed import kind";
  - type indices are checked against `ntypes`;
  - the limits of tables and memories (§6.5.1);
  - global types, with mutability 0/1 else "malformed mutability".
- **Function section:** type indices.
- **Table, memory, global sections:** as for imports. Global
  initializers are constant expressions (§6.5.2).
- **Exports:**
  - each name goes into `exportmap` through `upsert`, and a second
    insert of the same name is "duplicate export name";
  - indices are checked per kind;
  - every function index is added to `C.refs`.
- **Start:** a valid function index of type `[] -> []`.
- **Elements:** flags 0-7 (`binary-validation.md` §1.8).
  - Function indices and `ref.func` expressions add to `C.refs`.
  - `elemkind` must be `0x00`.
  - The item expressions are constant expressions.
- **Data:** flags 0-2. Bytes are copied.
- **Code:** §6.6.

#### 6.5.1 Limits

- 2.0: flags byte `00` or `01`, then `u32 min [max]`.
  - A memory needs min ≤ 65,536 ("memory size must be at most 65536
    pages (4GiB)") and max ≥ min ("size minimum must not be greater than
    maximum").
  - A table max is only an upper bound: `(table 0 0xffff_ffff)` is
    valid.
- 3.0, with memory64 enabled: `flags & 0xFA` must be 0, otherwise
  "malformed limits flags". Bit 2 means i64, with u64 min and max.
  - Bits 1 and 3 belong to threads and custom page sizes, both rejected
    as unsupported.
- **Sizes are checked against swashm's runtime caps at instantiation,
  not here.** `(module definition (memory 65536))` and
  `(module definition (table 0xffff_ffff funcref))` must validate, and
  must never be allocated (`testing.md` §3.6).

#### 6.5.2 Constant expressions

- They are decoded with the instruction decoder, so illegal opcodes are
  malformed. Then:
  - an allow-list check: `t.const`, `ref.null`, `ref.func`, `global.get`,
    `end`, and with extended-const, i32/i64 `add`/`sub`/`mul`;
  - a type check on a tiny operand stack.
- 2.0 restricts `global.get` to imported immutable globals (C′).
  Extended-const allows any earlier immutable global.
- The validated bytes are copied into the module as a `ConstExpr`.
  Instantiation evaluates them with a 30-line stack evaluator whose
  stack is bounded by the expression's length (each push takes at least
  one byte).
- **Rejected: a pre-decoded tagged-value form.** It is faster but
  duplicates the 3.0 logic for no measurable gain, since instantiation
  is not hot.

### 6.6 Function bodies: the fused loop

Per function:

1. Read the locals.
2. Set up the frame layout: params at slots 0.., then locals, then
   temporaries.
3. Push the function's control frame and emit `ENTRY`.
4. Loop until the control stack is empty, one Wasm instruction per
   iteration.

```cpp
struct Val {                 // one operand-stack entry (validator + translator)
    ValType type;            // VT_BOT in unreachable code
    u16     slot;            // its depth slot: the sum of the widths below it
    u8      kind;            // TEMP, LOCAL (alias), CONST (pending)
    u8      width;           // 1, or 2 for v128
    u32     x;               // LOCAL: local index; CONST: i32/f32 bits, or the
                             // binary offset of a wider immediate
    i32     next;            // LOCAL: the next older alias of the same local
};

struct Ctrl {                // one control frame, 28 bytes
    i32 height;              // operand-stack length at entry (above params)
    u32 type;                // block type: module type index, or packed single
    i32 patch;               // head of the forward-branch patch chain, -1 none
    i32 header;              // loop: cell of the header; if: cell of the else branch
    i32 cost;                // loop: header region cost once known, else -1
    u16 base;                // slot of the label's first value
    u8  op;                  // FUNC, BLOCK, LOOP, IF, ELSE, TRY (3.0)
    u8  flags;               // DEAD (unreachable), BRANCHED (live branch to label)
};

struct Fn {                  // per-function state, all in scratch
    Loader      *L;
    Module      *m;
    Code        *code;
    ValType     *locals;     // types of params + locals
    i32         *aliashead;  // per local: newest LOCAL alias entry, -1 none
    Stack<Val>   vals;
    Stack<Ctrl>  ctrls;
    Stack<u32>   charges;    // byte positions of cost fields to patch (§7.7)
    i32          region;     // cost accumulated in the open fuel region
    i32          lastinsn;   // cell index of the last emitted instruction, -1
    b32          labelsince; // a label was bound after lastinsn
    i32          maxslot;    // high-water mark: becomes nslots
    i64          work;       // validator type operations (budget)
    b32          plain;      // test-only: no aliasing, retargeting, fusion
};

static void function(Fn *F, Reader *r)
{
    while (F->ctrls.len && !F->L->err.kind) {
        i64 at = r->p - r->base;
        u32 op = rdbyte(r);
        if (op == 0xfc || op == 0xfd) {
            op = op<<16 | (u32)rduleb(r, 32);
        }
        WasmOp const *w = lookup(op, F->m->features);
        if (!w) {
            fail(&F->L->err, SWASHM_EMALFORMED, at, MSG_ILLEGAL_OPCODE);
            return;
        }
        F->region += w->fuel;                  // 1, or 0 for end and else
        if (w->sig) {                          // fixed-signature op: table-driven
            simple(F, w, r);
            continue;
        }
        switch (w->kind) {                     // structured and immediate-heavy ops
        case K_BLOCK:  block(F, r);  break;
        case K_LOOP:   loop(F, r);   break;
        case K_IF:     ifop(F, r);   break;
        case K_ELSE:   elseop(F);    break;
        case K_END:    endop(F);     break;
        case K_BR:     br(F, r);     break;
        // ... br_if, br_table, return, call, call_indirect, locals,
        //     globals, memory, tables, select, refs, SIMD lanes, 3.0 ops
        }
    }
    if (!F->L->err.kind && r->p != r->end) {
        fail(&F->L->err, SWASHM_EMALFORMED, r->p - r->base,
             MSG_SECTION_SIZE_MISMATCH);
    }
}
```

**Table-driven ops.**
- About 70% of the opcodes have a fixed signature: numeric, comparison,
  conversion, and most SIMD ops.
- Their `wasmops.inc` row names the signature (for example
  `S_II_I` = `[i32 i32] -> [i32]`) and the IR op.
- `simple()` does four things:
  1. pops and checks the operands;
  2. picks an immediate form when the right operand is a pending
     constant (§7.4);
  3. emits;
  4. pushes the result as `TEMP` at the next depth slot.
- One generic function covers several hundred opcodes. The validator
  logic for them is a data table, and a unit test cross-checks the table
  against `opcodes.tsv` and `simd-ops.tsv` (signature, feature,
  immediate kind).

**The typing rules for special ops** follow `binary-validation.md` §2.3,
including its corrections:

| Rule | Correction to the appendix algorithm |
|---|---|
| `if` without `else` | requires t1* = t2* ("type mismatch") |
| `br_table` label bound | `l <= ctrls.len - 1`, not `<` |
| `br_table` arity | every target has the default label's arity, even in unreachable code |
| `br_if` | pushes the *label types* back, not the popped values |
| untyped `select` | both numeric or both vector (Unknown matches either); references rejected; result t1, or t2 if t1 is Unknown |
| typed `select` | exactly one type ("invalid result arity") |
| `ref.func x` | x ∈ C.refs, which includes exports, elements and global initializers |
| memarg | compare `align` to log2(N); never compute `1 << align` |
| `memory.size/grow` (2.0) | the reserved byte must be `00`, read as a raw byte ("zero byte expected") |
| `call_indirect` | type index, *then* table index; element type must be funcref |

**Unreachable code.**
- After `unreachable`, `br`, `br_table`, `return` (and 3.0's
  `return_call*`, `throw`, `throw_ref`), the frame is marked `DEAD`:
  - the operand stack is truncated to the frame's height;
  - pops below the height yield `VT_BOT`.
- The translator emits nothing until the frame's `else` or `end`.
- Nested frames opened inside dead code inherit `DEAD`. They need no
  labels, patch chains or fuel regions.
- After `end`: if the frame was `DEAD` and `BRANCHED` is clear (no live
  branch targeted its label), the enclosing frame becomes `DEAD` too.

**The work budget** is `F->work += n` inside `pop_vals`/`push_vals` and
per `br_table` target. It is checked against the module budget at each
`end`.

### 6.7 Hardening checklist

All items are verified by review plus UBSan fuzzing:

- 64-bit arithmetic for every sum of untrusted values:
  - local counts;
  - `pos + size` for sections and code entries;
  - segment offset + length at instantiation;
  - effective addresses.
- No shift by an attacker-controlled count:
  - alignment is compared as an exponent;
  - LEB shifts are bounded by the loop;
  - handlers mask shift counts.
- No recursion anywhere in load or instantiation; nesting uses `Stack`s.
- No signed overflow: counters are `i64`; slot arithmetic is checked
  against 65,535 before narrowing to `u16`.
- No `memcpy` with a null pointer: every copy goes through
  `xcpy`/`xmov`/`xset`.
- Every table lookup by an untrusted index is preceded by its bounds
  check in the same function. In particular `lookup(op)` maps unknown
  sub-opcodes to null, never to an out-of-bounds read.
- Strings are counted. Names may contain NUL, and the C API passes
  lengths.

### 6.8 3.0 extension points (feature-gated; detail in §12)

| Feature | Decoder | Validator |
|---|---|---|
| memory64, table64 | limits flag bit 2 with u64 min/max; memarg offset u64 | address type per memory/table; `i64` operands |
| multi-memory | memarg bit 6 means a memidx follows; memory immediates become memidx (no reserved byte) | memory index checks |
| tail calls | `0x12`, `0x13` (and `0x15` with funcrefs) | as `return`, plus the callee's results must match the caller's |
| extended const | — | the constant-expression allow-list grows; any earlier immutable global |
| typed function refs | heap types `0x63`/`0x64` + heap type; new opcodes | `ValType` with heap types; subtyping; non-defaultable local initialization tracking (an undo log of locals set, restored at each `end`) |
| exception handling | section 13; `try_table` catch clauses `00-03`; `throw`, `throw_ref` | tags, catch label typing, `exnref` |
| relaxed SIMD | `FD 0x100-0x113` | fixed signatures (table-driven) |
| GC (deferred) | `0x4E` rec, `0x50`/`0x4F` sub; `FB` prefix | §12.8 |

---

## 7. Translator and IR

### 7.1 Why a register IR, and how its risk is contained

`interpreters.md` §3.2 measured an ALU loop: 6 register-IR instructions
against 19 stack-IR instructions.

| Host | Register IR vs stack IR + TOS |
|---|---|
| M4, clang | 2.6x faster |
| M4, GCC | 2.3x faster |
| i9 | 1.26x faster |

That is the largest single speed lever available without a JIT, so I
keep it. It is also the riskiest code in swashm: aliasing, retargeting
and fusion are where semantic bugs hide.

The containment:

1. **The verifier (§7.11)** makes translator bugs memory-safe and
   fuel-safe.
2. **The plain mode (§7.9)** makes them visible. A bit-exact differential
   between plain and optimized translations of the same module runs on
   every fuzz input.
3. **Fusion is rewrite-in-place of the last emitted instruction only.**
   There is no peephole window, no lookback, and no liveness analysis.
   Every optimization is a local decision with a one-line soundness
   condition (§7.4).

### 7.2 Instruction encoding

```cpp
// Cell 0 of every instruction is the handler: an IR op number until
// linking, then a label address. Payload cells follow.
union Cell {
    void const *label;                   // after linking: computed-goto target
    u64         op;                      // before linking; keeps 8-byte cells on 32-bit
    struct { u16 d, a, b, c; } r;        // register forms
    struct { u16 d, a; i32 i; } ri;      // register + imm32
    struct { u16 x, cost; i32 disp; } br;// a branch cell (always this layout)
    struct { u32 lo, hi; } w;            // indices, counts
    u64         k;                       // 64-bit immediate
    void       *p;                       // Code * after linking
};
```

- **Branch cells.** Every branch target, of every format and every
  `br_table` entry, is described by one *branch cell*
  `{u16 x, u16 cost, i32 disp}`.
  - The displacement counts cells and is relative to the branch cell
    itself.
  - Patch chains, fuel charge sites and the verifier can therefore treat
    all branches alike.
- **Formats** (cell counts include cell 0):

| Format | Cells | Fields | Verifier checks |
|---|---|---|---|
| `NONE` | 2 | — | — |
| `A`, `DA`, `DAB` | 2 | slots d, a, b | slots < nslots (× width) |
| `DAI` / `ABI` | 2 | d, a, imm32 / a, b, imm32 | slots |
| `DI` / `DK` / `DV` | 2 / 3 / 4 | d; imm32 / u64 / 16 bytes | slot |
| `DCAB` | 2 | d, cond, a, b (`select`) | slots |
| `DSN` / `SN` | 2 | span move dst, src, n / return span | `src+n`, `dst+n <= nslots` |
| `DX` | 2 | d, u32 index (globals, tables, segments) | slot; index < module count of its kind |
| `ENTRY` | 2 | nslots, lbeg, lcount, cost | nslots == Code.nslots; `lbeg+lcount <= nslots`; cost ≥ 1 |
| `FUEL` | 2 | cost | — |
| `BR`, `BRA` | 2 | branch cell (x = operand slot for `BRA`) | slot; target; backward ⇒ cost ≥ 1 |
| `BRAB`, `BRAK` | 3 | a, b or imm16; then a branch cell | slots; target |
| `BRMOVE` | 3 | dst, src, n; then a branch cell | spans; target |
| `BRTAB` | 3 + count + 1 | idx, src, n; count; branch cells with x = dst | slot; spans per entry; targets |
| `CALL` | 3 | base; code index (→ `Code *` at link time) | index < ncodes; `base + max(P,R) <= nslots` |
| `CALLX` | 2 | base, import index | index < nfuncimports; base span |
| `CALLI` | 3 | base, index slot; type, table | slot; indices; base span |

- **The X-macro list** drives five things:
  - the `IrOp` enum;
  - the label table inside `run()`;
  - the length and format tables of the verifier and disassembler;
  - which ops have a retargetable destination;
  - which ops can trap (for the trap map).

  A missing handler is a compile error: an undefined label in the table.

```cpp
// src/irops.inc (fragment)
//  name           format  width  index   trap
IR(ENTRY,          ENTRY,  0,     NONE,   0)
IR(FUEL,           FUEL,   0,     NONE,   0)
IR(COPY,           DA,     1,     NONE,   0)
IR(COPY2,          DA,     2,     NONE,   0)   // v128
IR(MOVE,           DSN,    0,     NONE,   0)   // memmove semantics
IR(CONST32,        DI,     1,     NONE,   0)
IR(CONST64,        DK,     1,     NONE,   0)
IR(I32ADD,         DAB,    1,     NONE,   0)
IR(I32ADDI,        DAI,    1,     NONE,   0)
IR(I32DIVS,        DAB,    1,     NONE,   1)
IR(I32LOAD,        DAI,    1,     NONE,   1)   // memory 0, imm = offset
IR(I32STORE,       ABI,    1,     NONE,   1)
IR(GLOBALGET,      DX,     1,     GLOBAL, 0)
IR(BR,             BR,     0,     NONE,   0)
IR(BRZ,            BRA,    0,     NONE,   0)
IR(BRNZ,           BRA,    0,     NONE,   0)
IR(BRLTS32,        BRAB,   0,     NONE,   0)   // fused i32.lt_s + br_if
IR(BRLTS32K,       BRAK,   0,     NONE,   0)   // ... against an imm16
IR(BRTABLE,        BRTAB,  0,     NONE,   0)
IR(CALL,           CALL,   0,     CODE,   1)
IR(CALLX,          CALLX,  0,     IMPORT, 1)
IR(CALLI,          CALLI,  0,     TYPE,   1)
IR(RET,            NONE,   0,     NONE,   0)   // results already in place
IR(RET1,           A,      1,     NONE,   0)
IR(RETN,           SN,     0,     NONE,   0)
IR(UNREACHABLE,    NONE,   0,     NONE,   1)
IR(EXIT,           NONE,   0,     NONE,   0)   // bottom frame's return target
```

- **The encoder API** is the only code that writes cells:
  `emit_dab(F, op, d, a, b)`, `emit_dai(...)`, `emit_br(...)`, and so on.
  Changing an encoding later is local to it (as the research recommends).

### 7.3 Frames and the slot = depth invariant

```
fp -> [ params 0..P-1 ][ locals P..P+L-1 ][ temporaries: depth-indexed slots ... ]
```

- A temporary's slot is its depth: the sum of the widths of the entries
  below it, plus P + L.
  - A v128 takes 2 slots, of any parity.
  - Block results and loop parameters form a contiguous span starting at
    the label's base slot.
  - Branches move spans. No slot allocator exists, and none is needed.
- `nslots` is the high-water mark of `slot + width` over all pushes, and
  of `base + max(P', R')` over all calls. The cap is 65,535.
  - At the cap, "function frame too large" (`SWASHM_ELIMIT`).
  - Because the validator's operand stack is the same stack, the cap
    also bounds validator memory.
- **No constant pool in v1.**
  - The pool is `interpreters.md` §4.3 "version 2": constants copied
    into the frame at entry, removing `const` dispatches in f64 loops.
  - It needs the pool size before translation (a pre-scan of the body),
    plus per-call copying.
  - Deferred to M4 and adopted only if mandel and nbody show it (§11).

### 7.4 The virtual stack: aliases, pending constants, retargeting

Entries are `Val`s (§6.6) of three kinds:
- **TEMP:** the value is in its own slot.
- **LOCAL(x):** an *alias*. The value is in local x's slot, and no code
  was emitted for the `local.get`.
- **CONST(c):** a *pending* constant. No code was emitted.

The rules, each with its soundness condition:

| Event | Action | Why it is sound |
|---|---|---|
| `local.get x` | push LOCAL(x); link into x's alias chain (`aliashead[x]`, `Val.next`) | nothing can change x until a `local.set x`/`tee x`, which materializes the chain first |
| `t.const c` | push CONST(c) | constants are immutable |
| consumer pops LOCAL/CONST | reads the local's slot directly; uses an immediate form if one exists (`I32ADDI`, `BRLTS32K`, …), else materializes the constant into its depth slot | an alias being popped is the head of its chain (newest), so unlinking is O(1) |
| `local.set x` / `tee x` | (1) materialize every alias in x's chain (copy x → alias slot); (2) if the value is a TEMP written by the *last emitted instruction*, that instruction has a destination field, no label was bound since, and x's chain was empty, rewrite its destination to x (**retarget**), else emit `COPY x <- slot`; (3) `tee` pushes LOCAL(x) | (1) runs before the write, so the aliases see the old value. In (2), materialization copies would come after the producer, so retargeting is only allowed when there were none. A label in between would mean another path reaches the value's slot |
| block entry (`block`, `loop`, `if`) | materialize every alias above the alias watermark, then the block's parameters (into their slots); set the watermark to the stack length | code inside a loop may run many times, so a materialization emitted inside it would happen at the wrong time (`interpreters.md` §1.4, wasm3's `PreserveArgsAndLocals`). Constants below the block need nothing |
| branch carrying n values, call arguments, block results at `end`/`else` | materialize those top entries into their own slots | the IR moves spans of slots; everything in them must be real |
| `return` of one value that is a TEMP from the last emitted instruction, with no label since | retarget into slot 0 and emit `RET` | `return` is unconditional, so slot 0 (a parameter) is dead from here on |

- **Handlers must read every operand before writing the destination**
  (I11), because retargeting can make the destination equal to a source:
  `I32ADDI s0 <- s0, 4`.
- Scalar handlers are single expressions. SIMD helpers take operands by
  value and return the result. The plain-vs-optimized differential tests
  this property directly.
- **Fusion is also a rewrite of the last emitted instruction:**
  - a compare (or `eqz`) whose TEMP result is immediately consumed by
    `br_if` or `if`, with no label in between, becomes a fused branch;
    `if` uses the *inverted* condition;
  - it works for forward branches and for loop back-edges alike;
  - the compare's two cells are rewritten in place, plus one appended
    cell for `BRAB`/`BRAK`.
- **Immediate forms:**
  - `i32`/`i64` `add`, `and`, `or`, `xor`, `mul`, and shifts and
    rotates, with an imm32;
  - `sub c` becomes `add -c` (wrapping, so `INT_MIN` is fine);
  - commutative ops swap a left constant to the right; compares swap by
    flipping the condition;
  - i64 forms require the constant to fit as sign-extended imm32;
  - compare + branch forms require an imm16.
- **Never fold `i32.add c` into a memarg offset.** `i32.add` wraps, the
  effective address does not, and `address.wast` would catch it
  (`interpreters.md` §3.7).
- **Linearity:**
  - each alias is materialized at most once, and popped at most once;
  - the watermark rescans only entries pushed since the last block
    entry;
  - each chain unlink is at the head.

  So aliasing costs amortized O(1) per instruction.

### 7.5 Control flow

**Labels and patch chains.**
- A forward branch puts its branch cell on the target frame's chain: the
  `disp` field temporarily holds the cell index of the previous unpatched
  branch cell, or −1.
- Binding walks the chain once, writing real displacements.
- Backward (loop) branches know their target at emission.
- Binding a label clears the retarget and fusion candidate
  (`lastinsn = -1`).
- O(1) memory per label, O(1) work per branch.

**Translation of each structured instruction:**

- **`block bt`:**
  - pop the params, materialize (§7.4), and push a `Ctrl` with
    `base` = the slot of the first param;
  - push the params back as TEMPs at their slots;
  - no code.
- **`loop bt`:** the same, plus:
  - close the current fuel region;
  - emit `FUEL`, which pays the header region on the first entry;
  - record `header` = the IR position after it;
  - open the header region (§7.7).
- **`if bt`:**
  - fuse a preceding compare into an inverted branch, or else emit
    `BRZ cond -> else`;
  - the branch cell is the frame's `header`, used for the else patch.
- **`else`:**
  1. If the then-arm is live: materialize its results and emit `BR` on
     the frame's chain (to the end).
  2. Bind the else label at the current position. It is reached only
     by the `if`'s branch, so the `BRZ`'s cost field becomes the else
     arm's charge site.
  3. Restore the stack to the `if`'s params and clear `DEAD`.
- **`end`, by frame kind:**
  - *block, if, else:* if the fallthrough is live, materialize the
    results into their slots. Then bind:

    | Live branches? | Live fallthrough? | Action |
    |---|---|---|
    | no | yes | nothing: the region continues |
    | yes | no | bind here; the branches' cost fields become the new region's charge sites |
    | yes | yes | close the region, emit `FUEL` at the label, bind the branches to it with cost 0 |

    An `if` without `else` counts its `BRZ` as a live branch to the
    end. Its parameters equal its results (validation), so the false
    path needs no moves.
  - *loop:* no label at `end`; nothing to bind.
  - *function:* emit the return (`RET1`, `RETN`, or retarget + `RET`).
    A `br` to the function's own label is translated as `return`
    directly, so the function frame never has a chain.
- **`br l`:**
  - materialize the top n slots of values;
  - if they already sit at the label's base, emit `BR`, otherwise
    `BRMOVE dst, src, n`;
  - forward: chain; loop: known displacement, and cost = the header
    region's cost (§7.7);
  - then mark `DEAD`.
- **`br_if l`:**
  - fused compare branch, or `BRNZ`;
  - with values that need moving: the inverted branch over `MOVE; BR`
    (two dispatches when taken, none extra when not taken).
- **`br_table`:**
  - materialize the carried values;
  - emit `BRTAB idx, src, n`, then `count + 1` branch cells with
    `x = dst` (the target label's base slot);
  - the handler clamps the index to `count`, does `MOVE` when
    `dst != src`, and jumps;
  - O(targets) size. The 16,150-target `br_table` in `br_table.wast`
    takes 16,154 cells (129 KB).
- **`return`:** materialize the results; emit `RET1 a` / `RETN src, n` /
  `RET`.
- **`unreachable`:** emit `UNREACHABLE`, then mark `DEAD`.

### 7.6 Calls

- **`call f` (defined function):**
  - materialize the P parameter entries into their depth slots;
  - `base` = the slot of the first parameter;
  - emit `CALL base, f`;
  - push the R results as TEMPs at `base`;
  - `nslots = max(nslots, base + max(P, R))`.

  The callee's frame starts at `fp + base`, so arguments and results are
  never copied across the call boundary (`interpreters.md` §3.10).
- **`call f` (imported):** `CALLX base, importindex`. Whether the import
  is a Wasm function of another instance or a host function is decided at
  run time, since instances of one module may import different things.
- **`call_indirect y x`:** the index operand is popped first (it is on
  top), then the parameters, then `CALLI base, idxslot, y, x`. The handler
  does, in order:
  1. bounds check (`undefined element`);
  2. handle 0 (`uninitialized element`);
  3. `harden` on the handle;
  4. canonical type compare (`indirect call type mismatch`);
  5. the call.

### 7.7 Fuel regions

**Unit.** One unit per Wasm instruction; `end` and `else` are free.
- Fusion and aliasing do not change accounting, because costs are added
  per *Wasm* instruction (`F->region += w->fuel`) before translation.
- Dynamic charges, at 1 unit per 64 bytes:
  - `memory.fill/copy/init`, `table.fill/copy/init` (tables at 8 bytes
    per entry): charged after the bounds check, before any write;
  - `memory.grow`: 1,024 units per page zeroed;
  - local zeroing at `ENTRY`: `lcount/8`, static, added to the entry
    region's cost.

**Regions.** A region starts:
- at function entry;
- at a loop header;
- at a label that has at least one live incoming branch;
- after a backward conditional branch (a loop latch's fallthrough).

It ends where the next one starts, at an unconditional transfer, or when
its cost reaches 65,535, where it is split by a `FUEL`. Hence every cost
fits in a u16 field.

**Charge sites.** Every region keeps a list of *charge sites*: positions
of u16 cost fields to patch with the region's cost when it closes.

| Region start | Charge sites (paid when entering through them) |
|---|---|
| function entry | `ENTRY.cost`. The minimum is 1, so every call costs at least 1 |
| loop header | the `FUEL` emitted before the header (first entry), plus every back-edge's branch cell. A back-edge emitted after the header region closed gets the stored cost `Ctrl.cost` immediately |
| label with branches only | the branch cell of every branch to it (including `br_table` entries and an `if`'s `BRZ` for the else arm) |
| label with branches and fallthrough | one `FUEL` at the label; the branches target it with cost 0 |
| after a loop latch | a `FUEL` after the branch |

- **Removal.** A `FUEL` whose region closes with cost 0 while it is
  still the last emitted instruction is removed: `arena->beg` moves back
  one instruction.
  - The next instruction then takes its place, so displacements that
    point at it stay correct.
  - Typical case: a latch followed only by `end`s.

**Properties.**
- **Prepaid and deterministic.** A region is paid in full when entered.
  Leaving early through a forward branch forfeits the rest. The cost is
  a function of the Wasm structure only:
  - identical in plain and optimized translations;
  - identical on every host;
  - identical whatever the fusion set.
- **Stops before the region.** A handler that cannot pay saves `ip` (at
  itself) and returns `SWASHM_OUTOFFUEL` before changing any state.
  - Branch handlers evaluate their condition, then charge, then move or
    jump.
  - Resuming re-executes the same instruction with the same operands, so
    it takes the same decision.
- **Exact for straight paths.** Example 1 below charges `15n + 5` for
  n ≥ 1 iterations, which is exactly the dynamic Wasm instruction count.
- **Terminates.**
  - Every backward branch carries cost ≥ 1: the `loop` instruction is in
    the header region and costs 1.
  - Every `ENTRY` costs ≥ 1.
  - Every dynamic execution cycle crosses one of the two.
  - The verifier checks both (I10), independently of the region logic.
- **Unwinding (3.0)** is paid by the calls that built the frames: each
  frame was paid for at entry and is unwound at most once.

**Overhead** is dispatch-free except for the `FUEL` instructions:
- once per loop entry;
- once per loop exit;
- once per arrival at a label reached by both fallthrough and a branch
  (if/else joins, `block … br_if … end` guards).

E3 counted `block`, `if` and `else`, which bound such labels, in the ten
benchmark kernels compiled with LLVM -O2: 0.4%-4.7% of all instructions
(vm.wasm the highest, 15 blocks in 320 instructions). In vm, the
`br_table` case labels have dead fallthrough, so they are branch-only:
the cost rides on the `br_table` entries. Estimates are in §11.

### 7.8 What gets fused in v1, and what waits

| Priority | Variants | Gate |
|---|---|---|
| v1 (M2) | 3-operand ALU and compares; unary ops and conversions; loads and stores with offsets; `COPY`, `COPY2`, `MOVE`; `CONST32`, `CONST64`; `BR`, `BRZ`, `BRNZ`, `BRMOVE`, `BRTAB`; `RET`, `RET1`, `RETN`; `CALL`, `CALLX`, `CALLI`; `ENTRY`, `FUEL`, `EXIT` | spec suite |
| v1 (M2) | compare + branch for all i32/i64 compares and `eqz`; compare-imm16 + branch; ALU imm32 forms | plain vs opt differential |
| M4 | 4-operand `select`; f32/f64 compare + branch | measured on kernels |
| M4, if measured | frame constant pool; specialized `ENTRY` (no locals); store-immediate; profile-picked pairs | ≥ 3% geomean or ≥ 10% on one kernel each |

**The rule:** a variant must remove a dispatch, and it needs a
differential test of its own (the plain mode covers that automatically).

### 7.9 The plain mode (test oracle)

- `Fn.plain = 1` turns off aliasing, pending constants, retargeting,
  fusion and immediate forms:
  - `local.get` emits `COPY`;
  - `const` emits `CONST*`;
  - `local.set` emits `COPY`;
  - compare then `BRNZ`.
- Region boundaries, costs and all control-flow translation are the
  same code.
- Not reachable through the public API. Tests and fuzzers set it via
  `#include` access, and the spec runner exposes it as `--plain` through
  a test-only hook.
- The whole 2.0 suite runs in both modes in CI.
- `fuzz_run` executes every generated module in both modes, and requires
  bit-identical results (NaN payloads included, same host), identical
  traps, identical memory hashes, and identical remaining fuel.

### 7.10 Bounds: size and time

- **IR size ≤ 32 bytes per body byte + 64.**
  - A 1-byte instruction emits at most one 2-cell instruction (16 bytes)
    of its own.
  - A materialization is charged to the push that created the entry:
    `local.get` (2 bytes) → `COPY` (16 bytes); `f64.const` (9 bytes) →
    `CONST64` (24 bytes).
  - `FUEL` is charged to the label's byte.
  - `br_table` is 8 bytes per 1-byte target.
  - Asserted after each function in debug and fuzz builds. A violation is
    a fuzz finding: the bound or the translator gets fixed.
- **Time:** O(body) translation, plus O(arity) validation bounded by the
  work budget (§6.3).
  - Binding is O(branches), each patched once.
  - Region closing is O(charge sites), each patched once.
  - `br_table` is O(targets).

### 7.11 Verifier and linker

```cpp
// Checks the invariants the interpreter relies on (I1-I4, I10) for one
// function, before linking. Independent of the translator: it reads only
// the IR, the format table and the module's counts.
static b32 verify(Module *m, Code *c, Arena scratch)
{
    i32 n = c->len;
    u8 *starts = allocback<u8>(&scratch, n/8 + 1);
    if (!starts) return 0;                       // caller reports EOOM
    for (i32 i = 0; i < n;) {                    // pass 1: decode and mark
        if (c->ir[i].op >= IR_COUNT) return 0;
        i32 len = irlen(c->ir + i, n - i);       // BRTAB: count read and checked
        if (len < 2 || len > n - i) return 0;
        starts[i>>3] |= (u8)(1 << (i&7));
        if (!checkfields(m, c, i)) return 0;     // slots, spans, indices, callee spans
        i += len;
    }
    for (i32 i = 0; i < n; i += irlen(c->ir + i, n - i)) {   // pass 2: targets
        for (each branch cell b of the instruction at i, at cell j) {
            i64 t = (i64)j + c->ir[j].br.disp;
            if (t < 0 || t >= n || !(starts[t>>3] >> (t&7) & 1)) return 0;
            if (t <= j && c->ir[j].br.cost < 1) return 0;     // I10
        }
    }
    return c->ir[0].op == IR_ENTRY && c->ir[1].r.d == c->nslots
        && c->ir[1].r.c >= 1 && isterminator(lastinsn(c));
}
```

**The linker** runs after verification, so it cannot fail:
- it rewrites `op` → `labels[op]`, with the label table obtained from
  `run(0, &table)`;
- it rewrites `CALL` code indices → `Code *`.

On 32-bit hosts the label occupies half the cell; nothing reads the other
half again.

**A verifier failure is a swashm bug.** The module is rejected with
`SWASHM_ELIMIT` "internal error: IR verification failed", and the fuzzers
abort on that message.

**Cost:** two linear passes and a bitset of n/8 bytes, estimated at
10-25% of load time (to be measured in M2). I propose it always on, even
in release:
- it is what lets the TCB exclude the validator and translator;
- load time is rarely the bottleneck of an interpreter;
- a compile-time `SWASHM_NOVERIFY` exists for hosts that measured and
  disagree.

### 7.12 Worked examples

Notation: `sN` is frame slot N. Cells are numbered from the function's
`ENTRY`. A branch target is the cell number its displacement resolves
to. Costs are fuel units.

#### (a) A loop summing an array

```wasm
(func $sum (param $p i32) (param $n i32) (result i32)
  (local $s i32)                 ;; s0 = $p, s1 = $n, s2 = $s, temps from s3
  block $done
    local.get $n
    i32.eqz
    br_if $done
    loop $top
      local.get $s
      local.get $p
      i32.load
      i32.add
      local.set $s
      local.get $p
      i32.const 4
      i32.add
      local.set $p
      local.get $n
      i32.const -1
      i32.add
      local.tee $n
      br_if $top
    end
  end
  local.get $s)
```

```
cell  op        operands                    from
  0   ENTRY     nslots=5 zero=s2 cost=4     block, local.get, i32.eqz, br_if
  2   BRZ       s1 cost=0 -> 16             i32.eqz + br_if $done, fused in place
  4   FUEL      cost=15                     pays the first pass through the loop
  6   I32LOAD   s4 <- [s0 + 0]              L_top: local.get $s/$p are aliases
  8   I32ADD    s2 <- s2, s4                local.set $s retargeted (was s3)
 10   I32ADDI   s0 <- s0, 4                 local.get $p; i32.const 4; i32.add; local.set $p
 12   I32ADDI   s1 <- s1, -1                ... local.tee $n retargeted; $n stays an alias
 14   BRNZ      s1 cost=15 -> 6             br_if $top pays the next pass
 16   FUEL      cost=1                      L_done: reached by branch and fallthrough
 18   RET1      s2                          local.get $s; end
```

- **Translation steps worth noting:**
  - `block` emits nothing.
  - `i32.eqz` was emitted as `I32EQZ s3 <- s1`. `br_if` found its
    TEMP condition produced by the last instruction, and rewrote that
    instruction into `BRZ s1`.
  - The after-latch `FUEL`, whose region contains only `end end`,
    closed at cost 0 and was removed.
  - `local.get $s` at the end is an alias, read by `RET1` directly.
- **Per iteration:** 5 dispatches for 15 Wasm instructions, with fuel
  folded into the latch. The research's ALU loop runs at about 0.5 ns per
  dispatch, so roughly 2.5 ns per element on the M4.
- **Fuel:**

  | n | Charged | Dynamic Wasm instructions |
  |---|---|---|
  | ≥ 1 | 4 + 15n + 1 | 15n + 5 (exact) |
  | 0 | 4 + 1 | 5 (exact) |

#### (b) `br_table` carrying a value

```wasm
(func $pick (param $i i32) (param $a i64) (result i64)
  block $outer (result i64)      ;; s0 = $i, s1 = $a, temps from s2
    local.get $a                 ;; depth 0 (s2), below $mid's label
    block $mid (result i64)
      local.get $a
      i64.const 7
      i64.mul                    ;; depth 1 (s3): the value carried
      local.get $i
      br_table $mid $outer $mid  ;; $mid's base is s3, $outer's is s2
    end
    i64.add                      ;; $mid result + $a
  end)
```

```
cell  op        operands                    from
  0   ENTRY     nslots=5 cost=8             8 instructions up to br_table
  2   COPY      s2 <- s1                    entering $mid materializes the alias below it
  4   I64MULI   s3 <- s1, 7                 local.get $a; i64.const 7; i64.mul
  6   BRTABLE   idx=s0 src=s3 n=1 count=2   local.get $i is read in place
  9     [0]     dst=s3 cost=1 -> 12         to $mid: no move (dst == src)
 10     [1]     dst=s2 cost=0 -> 14         to $outer: move s3 -> s2
 11     [2]     dst=s3 cost=1 -> 12         default: $mid
 12   I64ADD    s2 <- s2, s3                L_mid (branches only: no FUEL)
 14   RET1      s2                          L_outer; end; end
```

- **L_mid is reached only by `br_table` entries.** Their cost fields
  were its charge sites; its region (`i64.add`) closed with cost 1 when
  L_outer was bound.
- **L_outer is reached by the fallthrough and by entry [1].** A `FUEL`
  was emitted there, and its region (just `end end`) closed with cost 0
  at the function's end. So the `FUEL` was removed and `RET1` took
  cell 14, where entry [1] already pointed.
- **Size:** O(targets). Each entry is 8 bytes and carries its own
  destination, so labels with different base slots cost no stubs.
- **Fuel:** 9 via `$mid` and 8 via `$outer`, both exact.

#### (c) A call

```wasm
(func $f (param i32 i32 i32) (result i32) ...)
(func $caller (param $x i32) (param $y i32) (result i32)
  local.get $x                   ;; s0 = $x, s1 = $y, temps from s2
  i32.const 10
  local.get $y
  call $f
  i32.const 1
  i32.add)
```

```
cell  op        operands                    from
  0   ENTRY     nslots=5 cost=6             6 instructions
  2   COPY      s2 <- s0                    arguments materialized into the depth slots
  4   CONST32   s3 <- 10
  6   COPY      s4 <- s1
  8   CALL      base=s2 -> $f               3 cells; record {ret=11, fp, inst}; fp' = fp+2
 11   I32ADDI   s0 <- s2, 1                 result TEMP at s2; retargeted to the return slot
 13   RET                                   results already in place
```

- **The callee's frame starts at `fp + 2`.** Its parameters are the
  caller's s2..s4 and its result lands in the caller's s2, so nothing is
  copied at the call boundary.
- **`$f`'s `ENTRY` checks `stackend - fp' >= nslots'`** (I5), zeroes its
  locals, and charges its entry region.
- **`CALL` checks the frame-record limit** (I6) before pushing.
- **The three materializations** are what aliasing costs at a call. A
  call taking aliased locals as arguments needs one `COPY` each.
  wasm3 has the same copies.

### 7.13 The trap map

- For each emitted instruction marked `trap` in `irops.inc`, and for
  each call, the translator appends `(cell index, binary offset)` to a
  scratch buffer.
- After the function it is copied to `Code.map`.
- On a trap, `ip` is looked up by binary search for
  `swashm_Result.offset`. Frame records give a backtrace the same way.
- Cost: 8 bytes per trapping instruction, estimated at 15-25% of IR
  bytes.
- **Rejected:** re-translating the function to locate a trap. It costs
  no memory, but needs the binary kept around and adds a mode.

### 7.14 Rejected IR alternatives

| Alternative | Why not |
|---|---|
| stack IR (wasm3-like, or plain Wasm order) | 1.26-2.6x slower (§7.1). The plain mode recovers the oracle value of a simple translation without shipping its speed |
| in-place interpretation (Wizard, WAMR classic) | a LEB decode and a dispatch per `local.get`/`const`, plus side tables for branches. Its safety advantage (no translator) is what the verifier provides at lower cost |
| liveness-based register allocation (wasmi) | better code, but not single-pass-linear, and much harder to verify |
| 8-byte instructions with handler offsets | 15-30% slower on the i9 (`interpreters.md` §3.4) |
| TOS register caching | unnecessary with register operands (`interpreters.md` §3.6); multiplies variants |
| peephole optimizer over a window | lookback breaks the "last instruction only" soundness argument; the gain is unmeasured |

---

## 8. Interpreter

### 8.1 Dispatch: one computed-goto function, direct threading

- Cell 0 of each instruction holds the address of its handler's label,
  and `NEXT` is `goto *ip->label`.
- Agreeing with the orchestrator's "prefer a single mechanism", this is
  the only dispatch mechanism. The research recommended musttail with a
  trampoline fallback.

The evidence (ns per VM instruction, ALU/MEM, -O2):

| Variant (`interpreters.md` §3.5) | M4 clang | M4 GCC 16 | i9 GCC 16 |
|---|---|---|---|
| computed goto, direct | 0.494/0.496 | 0.573/0.575 | 0.588/0.592 |
| musttail, direct | 0.495/0.503 | 0.626/0.586 | 0.593/0.571 |
| switch | 0.745/0.669 | 0.856/0.954 | 0.726/0.680 |
| trampoline | 0.757/0.833 | 0.773/0.776 | 1.563/1.451 |

The research measured tiny functions. E1 asked whether the result
survives a realistic `run()`. It added 600 handlers cycling through ten
realistic kinds (i32/i64/f64 ALU, checked loads and stores, u32x4 and
f32x4 ops, a swizzle loop, `div_s` with traps, a branch) and timed the
same ALU loop:

| Compiler, level | base | +600, locals in handler blocks (A) | +600, heavy ops in static helpers (B) |
|---|---|---|---|
| clang 23 -O2 | 0.505 | 0.532 | 0.514 |
| clang 23 -Og | 0.577 | 0.579 | 0.577 |
| clang 23 -O0 | 2.05 | 2.16 | 2.33 |
| GCC 16 -O2 | 0.554 | 0.579 | 0.511 |
| GCC 16 -Og | 0.517 | 0.516 | 0.514 |
| GCC 16 -O0 | 1.52 | 1.47 | 1.54 |

`run()`'s stack frame in bytes, measured with `-fstack-usage` (A / B):

| Target | -O2 | -O0 | -Og |
|---|---|---|---|
| clang arm64 | 176 / 176 | 16,432 / 1,296 | 3,472 / 2,896 |
| GCC x86-64 | 16 / 16 | 8,976 / 576 | 8 / 48 |
| GCC aarch64 | 48 / 48 | 8,960 / 800 | 48 / 64 |
| GCC armhf | 96 / 96 | 21,040 / 8,280 | 3,000 / 288 |

Conclusions:

- **A big function costs at most 5%,** and style B costs about 0%.
- **-Og is as fast as -O2,** so Debug builds lose nothing.
- **-O0 is correct and usable,** at 3-4x slower. That is the
  orchestrator's requirement, and it holds without musttail. musttail
  makes -O0 *correct* only because tail calls are guaranteed: clang -O0
  musttail is 5-7x slower than -O2.
- **Block-scoped locals blow up the -O0 frame** (16 KiB on clang arm64,
  21 KiB on armhf), because each block gets its own slots. Hence the
  rules in §8.3.
- **It compiles everywhere.** E1 compiled the computed-goto interpreter
  with clang at -O2, with and without `-fPIC`, for:
  - powerpc, powerpc64, powerpc64le, mips, mipsel;
  - i686, x86_64;
  - i686/x86_64 windows-gnu;
  - armv7, riscv64, s390x.

  musttail fails on all PowerPC with clang, on MIPS, on ppc64le GCC
  without power10, and on ppc32 `-fPIC`. The BE test host is PowerPC.
- **Compile time:** E1's 600-handler file took 2.2-2.7 s with GCC -O2
  and 0.9 s with clang. The full set (§7.8, roughly 700-900 handlers with
  SIMD) should take about 3-5 s with GCC. That is acceptable for one TU,
  and listed as a risk.

Rejected:

| Alternative | Why not |
|---|---|
| musttail + trampoline fallback | two mechanisms to test; the fallback (1.5-2.6x slower) would be what the PowerPC BE host exercises |
| switch | 1.15-1.7x slower |
| indirect threading (`goto *labels[op]`) | 14-23% slower (one dependent load) |
| `preserve_none` | neutral in the research's measurements; irrelevant to computed goto |

### 8.2 `run()`

```cpp
// The interpreter loop. With x null, stores the label table in *table:
// label addresses exist only inside this function, and the linker needs
// them. Otherwise runs from x->ip/x->fp until the bottom frame's EXIT,
// a trap, exhaustion, out of fuel, or a failed host call.
static i32 run(Exec *x, void const *const **table)
{
    static void const *const labels[] = {
        #define IR(name, ...) &&op_##name,
        #include "irops.inc"
        #undef IR
    };
    if (!x) {
        *table = labels;
        return 0;
    }

    Cell const *ip      = x->ip;     // registers
    u64        *fp      = x->fp;
    u8         *mem     = x->mem;
    u64         memsize = x->memsize;
    u64         t0, t1;              // handler scratch, function scope (§8.3)
    Func       *fn;
    Table      *tab;
    Cell const *ret;

    #define S(f)        fp[SLOT(ip[1].f)]  // SLOT() bounds-checks in SWASHM_TEST
    #define NEXT(n)     do { ip += (n); goto *ip->label; } while (0)
    #define JUMP(cell)  do { ip = (cell) + (cell)->br.disp; goto *ip->label; } while (0)
    #define CHARGE(n)   do { if (x->fuel < (n)) goto outoffuel; x->fuel -= (n); } while (0)
    #define TRAP(k)     do { x->trap = (k); goto trap; } while (0)

    goto *ip->label;

    #include "h_control.inc"
    #include "h_int.inc"
    #include "h_float.inc"
    #include "h_memory.inc"
    #include "h_table.inc"
    #include "h_simd_int.inc"
    #include "h_simd_float.inc"

  outoffuel:                         // ip is the charging instruction; nothing changed
    x->ip = ip;  x->fp = fp;
    return SWASHM_OUTOFFUEL;
  exhausted:
    x->ip = ip;  x->fp = fp;
    return SWASHM_EXHAUSTED;
  trap:
    x->ip = ip;  x->fp = fp;
    return SWASHM_TRAPPED;
  hostfailed:                        // t0 holds the host function's return value
    x->ip = ip;  x->fp = fp;
    return hostoutcome(x, (i32)t0);  // TRAPPED (host), or a propagated code
}
```

Representative handlers:

```cpp
// h_int.inc
op_I32ADD:                                   // r = {d, a, b}
    S(r.d) = (u32)S(r.a) + (u32)S(r.b);      // u32 result zero-extends (I12)
    NEXT(2);
op_I32ADDI:                                  // ri = {d, a, imm}
    S(ri.d) = (u32)S(ri.a) + (u32)ip[1].ri.i;
    NEXT(2);
op_I32SHL:
    S(r.d) = (u32)S(r.a) << (S(r.b) & 31);
    NEXT(2);
op_I32DIVS:
    t0 = (u32)S(r.a);
    t1 = (u32)S(r.b);
    if (!t1)                                  TRAP(SWASHM_TRAP_DIVZERO);
    if (t0 == 0x80000000 && t1 == 0xffffffff) TRAP(SWASHM_TRAP_OVERFLOW);
    S(r.d) = (u32)((i32)(u32)t0 / (i32)(u32)t1);
    NEXT(2);
op_BRLTS32:                                  // r = {a, b}; ip[2] = branch cell
    if ((i32)S(r.a) < (i32)S(r.b)) {
        CHARGE(ip[2].br.cost);               // condition first, then pay, then jump
        JUMP(ip + 2);
    }
    NEXT(3);

// h_memory.inc
op_I32LOAD:                                  // ri = {d, addr, offset}
    t0 = (u64)(u32)S(ri.a) + (u32)ip[1].ri.i;   // < 2^33: cannot overflow
    if (t0 + 4 > memsize) TRAP(SWASHM_TRAP_MEMORY);
    S(ri.d) = loadle32(mem + t0);
    NEXT(2);

// h_control.inc
op_ENTRY:                                    // r = {nslots, lbeg, lcount, cost}
    if (x->stackend - fp < ip[1].r.d) goto exhausted;     // I5
    CHARGE(ip[1].r.c);
    xset(fp + ip[1].r.a, 0, (iz)ip[1].r.b*8);             // Wasm locals start at 0
    NEXT(2);
op_FUEL:
    CHARGE(ip[1].br.cost);
    NEXT(2);
op_BRTABLE:                                  // r = {idx, src, n}; ip[2].w.lo = count
    t0 = (u32)S(r.d);
    t1 = ip[2].w.lo;
    t0 = t0 < t1 ? t0 : t1;                  // out of range: the default entry
    CHARGE(ip[3 + t0].br.cost);
    if (ip[3 + t0].br.x != ip[1].r.a) {
        xmov(fp + ip[3 + t0].br.x, fp + ip[1].r.a, (iz)ip[1].r.b*8);
    }
    JUMP(ip + 3 + t0);
op_CALL:                                     // r.d = base; ip[2].p = Code *
    if (x->frametop == x->framelimit) goto exhausted;     // I6
    *x->frametop++ = Frame{ip + 3, fp, x->inst};
    fp += ip[1].r.d;
    ip  = ((Code *)ip[2].p)->ir;
    goto *ip->label;
op_CALLI:                                    // r = {base, idx}; ip[2].w = {type, table}
    tab = x->inst->tables[ip[2].w.hi];
    t0  = (u32)S(r.a);
    if (t0 >= tab->size) TRAP(SWASHM_TRAP_UNDEFINED);
    t1  = tab->elems[t0];
    if (!t1)             TRAP(SWASHM_TRAP_UNINITIALIZED);
    harden(t1 < (u64)x->store->nfuncs);                   // I9
    fn  = x->store->funcs[t1];
    if (fn->type != x->inst->types[ip[2].w.lo]) TRAP(SWASHM_TRAP_SIGNATURE);
    ret = ip + 3;
    goto call;
op_CALLX:                                    // ri = {base, _, import index}
    fn  = x->inst->funcs[ip[1].ri.i];
    ret = ip + 2;
    goto call;
  call:                                      // fn, ret; base in ip[1].r.d
    if (fn->host) goto callhost;
    if (x->frametop == x->framelimit) goto exhausted;
    *x->frametop++ = Frame{ret, fp, x->inst};
    fp += ip[1].r.d;
    if (fn->inst != x->inst) {               // cross-instance: switch the pair (I7)
        x->inst = fn->inst;
        mem     = x->mem     = fn->inst->mem0;
        memsize = x->memsize = mem0size(fn->inst);
    }
    ip = fn->code->ir;
    goto *ip->label;
  callhost:
    x->ip = ip;  x->fp = fp;
    t0 = (u64)(u32)callhost(x, fn, fp + ip[1].r.d);       // non-inlined: reentry etc.
    mem = x->mem;  memsize = x->memsize;     // the host may have grown memory
    if (t0) goto hostfailed;
    ip = ret;
    goto *ip->label;
op_RET1:
    fp[0] = S(r.a);
    // fall through
op_RET:
    harden(x->frametop > x->frames);
    x->frametop--;
    ip = x->frametop->ret;
    fp = x->frametop->fp;
    if (x->frametop->inst != x->inst) {
        x->inst = x->frametop->inst;
        mem     = x->mem     = x->inst->mem0;
        memsize = x->memsize = mem0size(x->inst);
    }
    goto *ip->label;
op_EXIT:                                     // the bottom frame record returns here
    x->fp = fp;
    return SWASHM_OK;
```

### 8.3 Handler rules

1. **No named locals inside handlers.**
   - Use the function-scope scratch variables (`t0`, `t1`, `fn`, `tab`,
     `ret`), or single expressions.
   - Anything that needs more state goes in a `static` helper in
     `numeric.cpp`, `simd.cpp` or `simdf.cpp`: conversions, rounding,
     v128 ops, bulk memory, host calls, exception unwinding.
   - E1 style B keeps -O0 frames at 0.6-1.3 KiB on 64-bit targets,
     costs nothing at -O2, and even helped GCC.
2. **Read all operands before writing the destination** (I11).
3. **Floats cross helper boundaries as bits** (`u32`/`u64`), never as
   `float`/`double`.
   - A non-inlined helper (any helper at -O0) returning `float` on i686
     returns through x87 `st(0)`, which quiets signaling NaNs
     (`execution.md` §0.1).
   - Inside a helper, values are converted with `__builtin_bit_cast`.
4. **Every slot write is 64 bits:** zero-extend i32 and f32 (I12).
   Every read truncates (`(u32)S(...)`) even where I12 guarantees a
   clean upper half, so a dirty upper half can never become a large
   address.
5. **Shift and rotate counts are masked;** clz/ctz handle 0. Division
   checks zero first, then `INT_MIN / -1`, and `rem_s` by −1 gives 0.
6. **Debug and fuzz builds bounds-check every slot access** (`SLOT()`
   against the current frame's `nslots`).
   - That needs a debug-only `nslots` field in `Frame` and a register
     set by `ENTRY`.
   - It catches handlers that read a field their format doesn't declare,
     something the verifier cannot see.
   - ASan alone cannot catch it either, because the value stack is
     arena memory and all addressable.
7. **`harden` is used only where a violated invariant becomes a wild
   host access:**
   - handle dereferences;
   - frame-record pops;
   - the exception-handler table walk (3.0).

   CI counts the sites and caps them at 10.

### 8.4 Memory access

- **The fast path** (memory 0, i32 address, u32 offset, the shape of
  essentially all LLVM output) is shown in §8.2:
  `(u64)(u32)addr + offset + N <= memsize`. It is one add and one
  compare, and cannot overflow.
- **The general path** (multi-memory, memory64, or an offset
  ≥ 2^32; 3.0) uses the memory object and an overflow-proof form:
  ```cpp
  // memsize < 2^48 always: a reservation is host address space.
  if ((addr | off) >> 48 || addr + off + N > m->size) TRAP(SWASHM_TRAP_MEMORY);
  ```
- **Byte order.** Loads and stores go through `loadle*`/`storele*`:
  plain `__builtin_memcpy` on little-endian hosts, plus
  `__builtin_bswap*` on big-endian ones. Memory is always little-endian.
  v128 is a 16-byte copy on every host (§8.7).
- **`memory.size`** reads the register `memsize`.
- **`memory.grow`:**
  1. `delta > cap_pages - size_pages` → −1;
  2. charge `delta × 1024`;
  3. zero the new pages;
  4. bump `m->size`, `x->memsize` and the register;
  5. push the old size.

  It never allocates. A failed grow costs only its base unit.
- **Bulk operations** (`memory.fill/copy/init`):
  1. bounds check, computed in u64, trapping before any write
     (`execution.md` §2.5);
  2. charge `ceil(len/64)`;
  3. `xset` / `xmov` / `xcpy`.

  `memory.init` checks the segment against its *current* length, which
  is 0 after `data.drop`.

### 8.5 Numerics

`numeric.cpp` implements `execution.md` §1 to the letter:

| Operation | Implementation |
|---|---|
| `abs`, `neg`, `copysign` | bit operations, NaN payloads kept |
| `min`, `max` | the reference interpreter's rule: NaN if either is NaN; for ±0, OR the bits (min) / AND them (max) |
| `ceil`, `floor`, `trunc`, `nearest` | integer recipes on the bits; f32 verified exhaustively, f64 by randomized and boundary tests |
| trapping truncation | an explicit bounds table on the bits, before any C conversion |
| saturating truncation | clamped the same way |
| `convert` from u64/i64 | sticky-bit rounding in integers. GCC's i686 x87 path would double-round (`execution.md` §8, item 5) |
| `promote`, `demote` | hardware, with the NaN rule |
| `sqrt` | `__builtin_sqrt`, which `-fno-math-errno` makes an instruction, except with `SWASHM_SOFTSQRT` (§2.3) |

`SWASHM_SOFTSQRT` exists because of E3:
- on 32-bit PowerPC, `__builtin_sqrt` became `bl sqrt` with both clang
  and GCC, even under `-fno-math-errno`;
- that was true with the default CPU and with `-mcpu=7450`;
- GCC emits `fsqrt` only with `-mpowerpc-gpopt`, which defines
  `_ARCH_PPCSQ`.

So the orchestrator's "no libm calls ever" needs a software, correctly
rounded square root on such targets:
- digit-by-digit on the integer mantissa, with a sticky bit and
  round-to-nearest-even, about 60 lines;
- f32 tested exhaustively against hardware on hosts that have it, f64
  on randomized and boundary inputs;
- the symbol gate (§10.6) catches any other target that emits a libm
  call.

The NaN rule:
- arithmetic results that are NaN are whatever the hardware produced,
  which is canonical or arithmetic as the spec allows;
- swashm does not canonicalize, the orchestrator's default;
- deterministic-profile canonicalization (3.0) would be *translation-time
  handler variants*, selected when the profile is requested, at zero cost
  otherwise (§12.4).

### 8.6 Calls, instances, host calls, reentry

- **Same-instance `CALL`:** push a record, `fp += base`, jump. No native
  recursion, and no instance work.
- **Instance switching.** The record saves the caller's instance; a
  return compares and restores.
  - `(mem, memsize)` are reloaded together from the new instance (I7).
  - Since memories never move, `mem` changes only on a switch. Since they
    never shrink, a stale `memsize` can cause only a spurious trap, never
    an out-of-bounds access. The differential fuzzer would surface it.
- **Host calls** are the only native calls into foreign code:
  `status = fn(user, exec, fp + base)`, with arguments and results in
  place.
  - Before the call, `x->ip`, `x->fp` and `x->sp` (the base for nested
    runs) are saved.
  - After it, `mem`/`memsize` are reloaded, since the host may grow
    memory.
- **Reentry.** A host function may call `swashm_call` on the running
  exec:
  1. the nested call checks `store->depth < reentry` (otherwise
     `SWASHM_EXHAUSTED`);
  2. it copies the arguments to `x->sp`;
  3. it pushes a bottom record whose `ret` is the exec's `EXIT`
     instruction, then calls `run()` recursively;
  4. on return, it restores the outer `ip`/`fp`/instance/memory pair.

  Native stack per level: one `run()` frame (≤ 512 B at -O2 by the CI
  gate) plus the host's frames.
- **Outcomes crossing a host frame:**

  | Nested call returns | Host function then | Outer run sees |
  |---|---|---|
  | `SWASHM_OUTOFFUEL` | (converted by the nested `swashm_call`: the nested frames are discarded and the code becomes `SWASHM_HALTED`, since a native frame is in the way) | — |
  | `SWASHM_HALTED` | returns it | `SWASHM_HALTED`, not resumable |
  | `SWASHM_TRAPPED`, `SWASHM_EXHAUSTED`, `SWASHM_EXCEPTION` | returns that code | the same outcome, unchanged |
  | any of the above | returns 0 | execution continues; with no fuel left, the outer run suspends at its next charge site, resumably |
  | — | returns a negative value | `SWASHM_TRAPPED` with `SWASHM_TRAP_HOST` |

  Out-of-fuel never maps to `SWASHM_EXHAUSTED`. Distinct codes reach
  the runner, which counts fuel-out as its own failure.

### 8.7 SIMD

- The `h_simd_*.inc` handlers are one line each: load the operands from
  the slot pairs with `__builtin_memcpy`, call a `simd.cpp` or `simdf.cpp`
  helper that takes and returns vector-extension values, store the result.
- On big-endian hosts, v128 stays the LE byte image in memory and in
  slots (option A of `simd.md` §4.9). Lane-wise operations swap within
  lanes through `lanes32()`-style helpers.
  - Loads and stores are plain copies.
  - Bitwise ops need no swap.
- The UB rules of `simd.md` §4.6:
  - unsigned lanes for wrapping arithmetic;
  - masked shift counts;
  - clamping before `__builtin_convertvector` float→int.
- Relaxed SIMD (3.0) maps to 2.0 handlers wherever `simd.md` §3.5
  chooses an alias. New handlers are needed only for:
  - `madd`/`nmadd` (unfused);
  - the two dot products.

### 8.8 Traps, suspension, resumption, reset

- **A trap** records the kind and `ip` and returns.
  - `swashm_call` maps `ip` to a binary offset via the trap map, fills
    the result, and resets the exec's stacks: `frametop` goes back to the
    call's bottom record, and the exec becomes idle.
  - Memory, tables and globals keep their writes, as the spec requires.
- **`OUTOFFUEL`** leaves the exec `SUSPENDED`.
  - `swashm_resume` re-enters `run()` at `x->ip`, the charging
    instruction, after checking the state and depth 0.
  - No native frames exist to rebuild: the whole Wasm state is in arena
    memory (`interpreters.md` §4.10).
- **`swashm_reset`** drops a suspended or halted computation.

---

## 9. Instantiation

### 9.1 Phases

`swashm_instantiate(store, module, imports, n)`:

| Phase | Work | Visible effects | Failure codes |
|---|---|---|---|
| 1. check | `n == nimports`; every non-null import belongs to `store` | none | `SWASHM_EBADARG` |
| 2. match | for each import: null → `SWASHM_EUNKNOWNIMPORT`; kind/type mismatch → `SWASHM_EINCOMPATIBLE` (§9.2). Interns the module's types (per-Module cache) | none (interned types are invisible) | |
| 3. allocate | Instance and its arrays; Func objects and handles; Memory objects with reservations (min pages zeroed); Tables (min entries zeroed or set to their init); Globals; tags; data-dropped flags; exception pool if `module->boxesexn` | none: unreachable garbage on failure | `SWASHM_EOOM`; `SWASHM_ELIMIT` when a declared min exceeds `memorypages`/`tableslots` |
| 4. evaluate | global initializers in order (3.0: each sees the earlier ones); table initializers; element items into per-instance handle arrays; segment offsets | none (new objects only) | none possible (constant expressions don't trap) |
| 5. elements | each active segment in order: bounds check, then `table.init` and `elem.drop`; then drop the declarative ones | **writes to possibly shared tables** | `SWASHM_TRAPPED` "out of bounds table access" |
| 6. data | each active segment in order: bounds check, `memory.init`, `data.drop` | **writes to possibly shared memories** | `SWASHM_TRAPPED` "out of bounds memory access" |
| 7. return | the instance | | |

**The start function runs separately,** in `swashm_start(exec,
instance)`, as an ordinary call (§3.1).

- **No allocation after phase 3.** So `SWASHM_EOOM` and `SWASHM_ELIMIT`
  happen before any visible write.
- **No rollback after phase 4** (decision kept). `linking.wast` requires
  both:
  - segment writes made before a trap persist (lines 264-276, 397-407);
  - functions of the failed instance stay callable through a shared
    table (`$Mt.call 7`).

  The failed instance's objects simply remain in the store arena, which
  only grows, so no lifetime question arises.
- **Repeated failed instantiations** only consume the store arena. That
  is a host-controlled resource; it is not something a module can do to
  itself.
- **Order as the spec gives it.** The 2.0 order is in `execution.md` §5.1.
  The 3.0 allocation order (tags, globals, memories, tables, datas,
  elems, functions) differs in ways no test can observe, since nothing
  is visible before phase 5.

### 9.2 Import matching

| Kind | Rule (2.0; 3.0 deltas in §12) |
|---|---|
| function | `fn->type == inst->types[import.type]`: canonical pointers, so one compare. Host functions' types are interned at `swashm_newfunc` |
| table | element types equal; current size ≥ import min; if the import has a max, the table has one and it is ≤ the import's max |
| memory | the same, in pages, on the *current* size (`imports.wast:528-578` grows the spectest memory, then links against the new size) |
| global | value types equal, mutability equal |
| tag (3.0) | identity of the canonical type; matching by type equivalence |

### 9.3 Constant expressions and segments

- **The evaluator** runs the validated `ConstExpr` bytes on a stack
  bounded by `len`. Each instruction pushes at most one value and takes
  at least one byte.
  - `ref.func x` yields `inst->funcs[x]->handle`.
  - `global.get` reads the instance's global (imported or earlier).
- **Element segments** are evaluated into per-instance handle arrays
  (`u64` each).
  - Active segments are then applied; passive ones stay until
    `elem.drop` sets their length to 0.
  - Dropping frees nothing (the arena only grows), but dropped segments
    can't be read.
- **Data segments** are module-level bytes. Per instance there is only a
  dropped flag.
- **Bounds checks** use u64 arithmetic: `offset + len > size` cannot
  overflow, since offset < 2^32 (2^64 for 3.0's i64 memories, with
  `__builtin_add_overflow`) and len < 2^32.

### 9.4 The spectest host module, in the runner

The runner creates the spectest module once per `.wast` file
(`testing.md` §4), through the public API:

| Export | Created as |
|---|---|
| `print*` | host functions (no-ops, or printing with `-v`) |
| globals | `global_i32` = 666; `global_i64` = 666; `global_f32` = bits 0x4426a666; `global_f64` = bits 0x4084d4cccccccccd |
| `table` | funcref, 10..20 |
| `memory` | 1..2 pages |

The table and memory are singletons shared by every importer in the
file, so mutations carry over between modules as the tests expect.

---

## 10. Testing and fuzzing

### 10.1 Layers

| CTest label | What | When |
|---|---|---|
| `unit` | `tests/test.cpp`, white-box (see the list after this table) | every build |
| `spec2` | 148 files, 52,893 runnable commands, `--level 2.0` (`disable = SWASHM_F_V3`) | every build where wast2json or pre-converted JSON is available |
| `spec2plain` | the same in plain translator mode | CI |
| `spec3` | `ref/spec-3.0/test/core`, `--level 3.0`, excluding `^gc/`; files with unimplemented features are skipped (exit 77) | from M6 |
| `wast` | swashm's own scripts in `tests/wast/` | every build |
| `regress` | minimized fuzz finds, one CTest per file (as ariel's `fuzz.cmake` does) | every build |
| `long` | exhaustive f32 numerics (2^32 inputs per op), OOM sweeps over the corpus | nightly |
| `perf` | benchmark kernels vs wasm3 (§11.5) | on demand, gated per milestone |

The `unit` tests cover:
- reader and LEB edge cases;
- UTF-8;
- each structural limit at n and n+1;
- `messages.inc` coverage;
- `wasmops.inc` cross-checked against `opcodes.tsv` / `simd-ops.tsv`;
- verifier negative tests (§10.4);
- the IR for this document's three examples, compared against expected
  disassembly;
- arena front/back allocation;
- `-ffp-contract=off` (a*b+c rounds twice).

### 10.2 The spec runner

The runner follows `testing.md` §3 and §6, unchanged unless noted:
- one CTest per `.wast`;
- per-file state, with the poisoned current instance after a failed
  module;
- binary modules only (text modules are skipped);
- exit codes 0/1/77/2;
- `swashm_skip` stubs for files wast2json cannot convert;
- relocatable JSON trees.

It uses only the public API, plus `tests/json.cpp` (arena-allocated,
RFC 8259, depth limit 64, fuzzed).

Additions:

- **Category policy.** The orchestrator's "warn only on category or
  message mismatches" is too weak in one place. Results are counted
  like this:

  | swashm's result | Expected | Counted as |
  |---|---|---|
  | `SWASHM_ELIMIT` or `SWASHM_EOOM` | `assert_malformed` or `assert_invalid` | **failure**: an internal limit or OOM must never pass a spec rejection test silently |
  | malformed ↔ invalid swapped | | warning: the category bug list (strict in M1's gate) |
  | message prefix differs | | warning, unless `--strict-text` |
  | trap kind differs | | failure: kinds map 1:1 to the expected texts |
- **Flags:**
  - `--level 2.0|3.0`;
  - `--line N`;
  - `--fuel N` (per action, default 2^34; fuel-out is its own failure
    category);
  - `--frames N`, `--stack BYTES`;
  - `--memcap PAGES` (the per-file table in `tests/CMakeLists.txt`
    supplies it: 64 on 32-bit hosts, 1,024 for `memory_grow.wast`);
  - `--plain`;
  - `--strict-text`;
  - `-v`.
- **externref values.** JSON `ref.extern N` becomes host value N+1, and
  back, since 0 is null in swashm (§3).
- **Pre-converted JSON** (`SWASHM_SPEC2_JSON_DIR`) for hosts without
  wabt: Windows and XP. The tree is converted on the Mac, then copied
  with `tar` + `scp` (about 15 MB of JSON plus 0.4 MB of wasm for 2.0).
- **Determinism report.** `--digest` prints a hash over every command's
  outcome and the fuel remaining after every action. The CI gate
  requires identical digests on all six host configurations (§10.8): a
  cross-host determinism check that costs one line per file.
  - NaN results are hashed by class (canonical or arithmetic, and the
    sign), not by payload. Hardware legitimately differs there: x86's
    default NaN is negative, ARM's is positive.
  - Everything else must match bit for bit.

### 10.3 swashm's own scripts (`tests/wast/`)

Written as `(module binary ...)` where wast2json lacks syntax, and run
through the same CTest function as a third suite:

- **fuel:** exact counts for straight lines, loops, `br_table`, calls,
  bulk operations and `memory.grow`; resumption mid-loop gives the same
  result. These use a runner extension: `(assert_fuel (invoke ...)
  N)`, written as a JSON-level side file.
- **limits:**
  - frames at the limit and one past it;
  - 65,535 slots and one past;
  - `memory.grow` beyond the reservation gives −1;
  - `table.grow` to `tableslots`.
- **references:** an externref with payload 0 from the host maps to 1.
- **reentry:** host → Wasm → host to the reentry cap, then
  `SWASHM_EXHAUSTED`; a nested out-of-fuel gives `SWASHM_HALTED`.

### 10.4 Fuzz targets

All targets build two ways from one source:
- an AFL++ persistent-mode `main` with a stdin fallback (ariel's
  pattern: the macros are shimmed when `__AFL_FUZZ_TESTCASE_LEN` is
  undefined);
- `LLVMFuzzerTestOneInput`.

All `#include "../src/swashm.cpp"` with `SWASHM_TEST`, and run under
ASan + UBSan (+ float-cast-overflow).

**Seeds:**
- the 4,581 converted 2.0 `.wasm` files and the 3.0 ones;
- the ten benchmark kernels;
- an AFL dictionary of opcodes, section ids and LEB edge values.

| Target | Input | Oracle / invariant |
|---|---|---|
| `fuzz_load` | raw bytes; the first byte picks the feature mask | no crash; on success the verifier passed; arena high-water ≤ 40 × len + 1 MiB; work ≤ budget; IR ≤ 32 × body + 64; `arena->beg` restored on failure; loading twice gives the same result and IR size |
| `fuzz_run` | bytes → `gen.cpp` → a valid module, plus call arguments | **plain vs optimized**: identical results (bits, NaN payloads included), traps, memory hash, globals, and remaining fuel |
| `fuzz_resume` | as `fuzz_run`, plus a fuel schedule | running in random fuel chunks (resuming after each `SWASHM_OUTOFFUEL`) matches a one-shot run exactly, including total fuel used |
| `fuzz_stack` | as `fuzz_run`, plus limits | completion with limits (F, S) implies identical completion with (2F, 2S); exhaustion is deterministic; exhaustion never shows up as out-of-fuel, nor the reverse |
| `fuzz_oom` | corpus module + fault index | the k-th allocation fails: result is `SWASHM_EOOM` or success, never a crash; load restores the arena; instantiation leaves imported tables and memories byte-identical |
| `fuzz_diff` | bytes → `gen.cpp` (NaN hygiene on) | swashm vs libwabt's interpreter, in process (`wabt::interp`, from the installed `libwabt.a` and CMake config): results, trap kinds, memory hashes. Exhaustion excluded |
| `fuzz_chaos` | as `fuzz_run`; a hook overwrites random *slot values* before reference-consuming and memory handlers | ASan-clean; only traps or a reported `harden` hit. This tests the claim that handlers are memory-safe for arbitrary slot contents (§1.1) |
| `fuzz_json` | raw bytes | the runner's JSON parser: no crash, depth limit holds |

3.0 adds `fuzz_eh` at M9: generated nested `try_table`s, rethrows,
exnrefs stored in globals and tables, and deep recursion, all under a
small pool. Its oracle checks results against the plain mode. It also
asserts the unwinding work bound and that pool exhaustion is
deterministic (§12.6).

**The generator (`tests/fuzz/gen.cpp`)** is type-directed, about 1,500
lines, written by its own agent.

- It keeps a typed operand stack and a control stack, and picks only
  instructions valid in the current state. Its modules are valid by
  construction, so the run targets reach the interpreter instead of the
  validator.
- It is biased toward the translator's edge cases:
  - aliases that live across block entries;
  - `tee` + `br_if`;
  - `br_table` with values to labels of different base slots;
  - multi-value blocks and loop parameters;
  - v128 at odd slot parity;
  - deep nesting;
  - calls with aliased arguments;
  - cross-instance calls through tables;
  - every trap.
- Loops get explicit trip counters, so programs terminate without
  relying on fuel. wabt has no fuel; swashm runs with a large budget.
- "NaN hygiene" for `fuzz_diff`: after each float op that can produce a
  NaN, it optionally inserts a canonicalizing `select`, so results can be
  compared bit-exactly across engines. `fuzz_run` doesn't need it: same
  engine, same host.
- **Rejected:** depending on `wasm-smith`. No cargo is installed, and
  downloading it needs the user's permission. A swashm-specific
  generator can also target its own edge cases. If the user installs
  wasm-tools later, a `wasm-smith` seed corpus is a cheap addition.

**Verifier negative tests** (unit and fuzz): corrupt valid IR at random
(op numbers, slots, displacements, costs, counts) and require
`verify()` to reject or to accept only IR that still satisfies I1-I4 and
I10. This is checked by an independent slow checker in the test: a plain
interpreter over the IR that bounds-checks everything and counts fuel on
back-edges.

### 10.5 OOM injection

1. **Fault counter.** In `SWASHM_TEST` builds, every `alloc`/`allocback`
   decrements `arena.failat` and fails when it reaches 0. The `long`
   label runs every corpus module with k = 1..N (N = its allocation
   count): load, instantiate, new exec.
   - Every allocation site is hit deterministically, about 25 at load
     and 15 at instantiation.
2. **Size sweeps.** For each module, find the minimal arena size by
   bisection, then try every size in [min − 4 KiB, min] at 8-byte steps.
   This catches alignment and boundary arithmetic that the counter can't.
3. **Monotonicity.** If size N succeeds, every size above N succeeds with
   identical results. Allocation never depends on free space, except that
   it can fail.

### 10.6 Static gates (CI, every host)

- **`tools/symcheck.cmake`:** `nm -u` on `libswashm.a` must show only
  `memcpy`, `memmove`, `memset`, and a per-target allowlist of compiler
  runtime helpers:
  - `__udivdi3`, `__umoddi3`, `__divdi3`, `__moddi3` on i686, armhf and
    ppc32;
  - `__aeabi_*` on ARM;
  - `___chkstk_ms` on MinGW.

  It catches `sqrt`/`sqrtf` (§8.5), `__cxa_*`, `operator new`, unwinder
  references, and `__stack_chk_fail`. Distribution GCCs such as
  Ubuntu's default to `-fstack-protector-strong`, so the library passes
  `-fno-stack-protector`, and the gate guards it.
- **`tools/stackusage.cmake`:** compile with `-fstack-usage` and check
  `run()`:
  - ≤ 512 B at -O2;
  - ≤ 4 KiB at -O0;

  on GCC x86-64, aarch64 and armhf, and on clang arm64 (natively, since
  clang's cross builds emit no `.su`; E1).
- **`harden`:** at most 10 sites (grep).
- **Warnings:** zero, with `-Wall -Wextra -Wconversion
  -Wno-sign-conversion`, on GCC 12 and 16 and clang 17 and 23 (the
  minimum versions are built on the Ubuntu VM).
- **-O0:** a nightly job runs `spec2` on an -O0 build.

### 10.7 Sanitizer matrix

| Configuration | Where | What runs |
|---|---|---|
| ASan + UBSan + float-cast-overflow, clang 23 | Mac | unit, spec2, spec3, all fuzzers |
| ASan + UBSan, GCC 16 | Ubuntu VM | unit, spec2, fuzz campaigns (12 cores) |
| MSan, clang | Ubuntu VM | unit, spec2, fuzz_run. Catches reads of unzeroed arena memory, e.g. a local not zeroed by `ENTRY` |
| UBSan (dynamic, `QEMU_LD_PREFIX`), GCC 15 ppc32 BE | rat.local | spec2 (in the background; QEMU plus sanitizers takes minutes) |
| `-fsanitize=undefined -fsanitize-trap` | Debug builds everywhere | everything |

### 10.8 Host matrix

| Host | Configuration | Runs | Role |
|---|---|---|---|
| Mac (M4) | arm64 macOS; clang 23 and GCC 16 | everything; fuzzing; perf | development |
| Ubuntu VM (192.168.64.11) | aarch64 Linux; distro GCC and clang; GCC 12 and clang 17 minimum builds | spec suites, MSan, long fuzz campaigns | Linux, minimum compilers |
| rat.local | GCC 15 cross to ppc32 BE (static, QEMU) and x86-64 | spec2, unit, `--digest` | **big-endian gate**; 32-bit with `SWASHM_SOFTSQRT` |
| Windows 11 ARM64 VM (192.168.64.6) | w64devkit GCC 16 | spec2 (pre-converted JSON), unit, API tests | Windows (preferred host) |
| biron.local | Windows x86-64, i9, w64devkit GCC 16 | spec2, perf | real x86; benchmarks |
| XP laptop (192.168.1.106) | Windows XP i686, w64devkit GCC 16, `-msse2 -mfpmath=sse` | spec2 (pre-converted JSON, `--memcap 64`), unit | **32-bit gate**; 32-bit iz, slow link |

- Work goes in `$TMP` (Windows) or `/tmp` (Linux). Transfers use `scp`
  of tarballs, never archives piped into a remote shell.
- The VMs are never started or stopped from a shell.
- The XP firewall blocks listening programs, which swashm's tests never
  are.

### 10.9 Gates

The milestone gates (§13) are built from these named checks, all
objective:

| Gate | Passes when |
|---|---|
| G-build | every host configuration of §10.8 builds with zero warnings, including GCC 12 and clang 17 |
| G-sym | `tools/symcheck.cmake` finds only allowlisted undefined symbols (§10.6) |
| G-frame | `run()` frames are within 512 B at -O2 and 4 KiB at -O0 (§10.6) |
| G-spec2 | 52,893 of 52,893 runnable 2.0 commands pass, in optimized and plain modes, on all six host configurations |
| G-det | `--digest` output is identical across the six host configurations |
| G-fuzz | each target has run ≥ 48 core-hours since its code paths last changed (the ledger in `tests/fuzz/`), with zero open findings |
| G-oom | the fail-at-k and size sweeps of §10.5 pass over the corpus |
| G-perf | the milestone's benchmark ratios hold (§11.1) |

Spec command counts must be exact. No gate depends on judgment except
code review.

---

## 11. Performance

### 11.1 Targets

All targets are measured with `run.sh` (§11.5) on the M4 unless noted.
They are estimates until M2 measures them; the gates in §13 use them.

| Quantity | Target | Basis |
|---|---|---|
| v1 speed (M3) | geomean within ±20% of wasm3 (checked build); no kernel slower than 1.5× wasm3 | `interpreters.md` §4.12 |
| tuned speed (M4) | geomean ≤ 0.9× wasm3's time; loop kernels (sieve, matmul, crc32, sha256, heapsort) 1.1-1.5× faster; fib about even | same |
| vs native | about 4-5× slower on the geomean (wasm3: 5.7×) | §1.13 of the research |
| fuel overhead | ≤ 3% geomean, ≤ 10% on any kernel, against a test-only build with charges compiled out | §11.3 |
| load throughput | ≥ 20 MB/s of code section, verifier included (unmeasured; set in M2 from data) | §11.4 |
| -O0 | correct, ≤ 5× slower than -O2 | E1: 3-4× |
| `run()` frame | ≤ 512 B at -O2, ≤ 4 KiB at -O0 | §10.6 gate |

### 11.2 What each safety choice costs

| Choice | Cost | Evidence |
|---|---|---|
| fuel, charges folded into `ENTRY` and branch cells | about 0 on loops: F3 0.519 vs F0 0.521 ns (M4 clang), 0.604 vs 0.598 (i9 GCC) | `interpreters.md` §3.13 |
| fuel, `FUEL` instructions at joins (v1) | 0-3% on most kernels; fib 12% more dispatches (§11.3) | E3, E4 |
| explicit bounds checks instead of guard pages | not measurable: wasm3 guarded and checked builds time the same on all 10 kernels | research §1.13 |
| `memsize` in a register, reloaded after calls | none on the fast path; memories other than 0 read size from memory: 0-7% (M1) on those accesses only | research §3.11 |
| immutable memory base | none at run time; address space at instantiation (§4.4) | design |
| handle check on `call_indirect` and `call_ref` | one compare and one load per indirect call | design |
| verifier | 10-25% of load time (estimate), zero at run time | §7.11 |
| work budget | one counter increment per type operation at load | §6.3 |
| no constant pool in v1 | f64 constants are a `CONST64` dispatch each, in mandel and nbody inner loops; wasm3 keeps constants in slots | §7.3; M4 decides |
| computed goto, one `run()` | ≤ 5% from function size (E1, style A); about 0 with heavy work in helpers (style B) | E1 |
| plain-mode support | none in release: one flag tested per emitted op at load | §7.9 |

None of these costs falls on the ALU loop path except fuel joins inside
loop bodies.

### 11.3 The fuel join overhead, measured

**E3 (static).** Counted the `block`, `if` and `else` that bound
fallthrough-and-branch labels in the ten kernels (LLVM -O2):

| kernel | instructions | block/if/else | loops |
|---|---|---|---|
| fib | 36 | 1 (2.8%) | 1 |
| sieve | 77 | 2 (2.6%) | 3 |
| matmul | 248 | 1 (0.4%) | 6 |
| crc32 | 161 | 1 (0.6%) | 4 |
| sha256 | 350 | 2 (0.6%) | 6 |
| mandel | 160 | 4 (2.5%) | 3 |
| heapsort | 290 | 6 (2.1%) | 6 |
| vm | 319 | 15 (4.7%) | 2 |
| nbody | 503 | 2 (0.4%) | 3 |
| memops | 196 | 2 (1.0%) | 2 |

Static density says little about hot paths. In vm, the 15 blocks are
`br_table` cases whose labels are branch-only, so their cost rides on
the `br_table` entries and adds no dispatch.

**E4 (dynamic, fib).** fib is the worst case: it is call-heavy, and its
LLVM output has a join at every function exit:

```wasm
block
  local.get 0  i32.const 2  i32.lt_s  br_if 0       ;; n < 2: to the join
  loop  ...  call $fib  ...  br_if 0  end           ;; latch
end                                                 ;; join: FUEL here
local.get 0  local.get 1  i32.add
```

I counted IR dispatches for `fib(35)` under the proposed translation. The
method: a C model of fib whose every path adds the IR instructions the
translator would emit there (ENTRY, CONST32, the fused compare-branch,
six per loop iteration, I32ADD, RET1). 14,930,352 calls make 173,461,331
dispatches before any `FUEL`:

| Scheme | `FUEL` dispatches | share of all dispatches |
|---|---|---|
| v1: `FUEL` at loop entry, at fallthrough+branch joins, after latches | 24,157,817 | 12.2% |
| + region inheritance (a fallthrough region prepays the region it falls into) | 9,227,465 | 5.1% |
| + the latch's not-taken path charges inline | 0 | 0% |

A `FUEL` handler is cheap (load, compare, subtract, store, dispatch), so
12.2% of dispatches should be about 5-9% of fib's time. That is near the
10% per-kernel gate. Kernels whose joins are outside inner loops
(matmul, crc32, sha256, nbody, memops) should pay about 0. heapsort has
an if/else inside its sift-down loop: at most one `FUEL` per iteration
of about 15 dispatches.

For comparison, wasm3's own metering costs 1.00-1.19× (fib 1.14,
heapsort 1.19), for the same reason: short segments.

**The two refinements** are designed now and scheduled for M4. They are
adopted if the gate fails, which E4 suggests it may for fib.

1. **Region inheritance.**
   - At a label reached by fallthrough, the open region stays open.
     Every region records the running Wasm-instruction total at its
     start; a chain of open regions closes together, each with cost
     `total - start`.
   - Branches into the label pay only the label's own region.
   - This removes the `FUEL` at loop entry and at joins.
   - Closing stays linear: each region closes once.
   - Plain and optimized translations still share the code, so
     accounting stays identical.
2. **Latch charge.**
   - A fused compare-and-branch (formats `BRAB`, `BRAK`) leaves its
     branch cell's `x` field unused. A latch variant stores the
     not-taken region's cost there and charges it on the fallthrough
     path.
   - Only latches use the variant, so forward conditional branches keep
     their single-path handlers.

Neither refinement touches the TCB: the verifier checks I10 on the
output whatever the region logic did.

### 11.4 Load time

- Load is one pass for decode, validation and translation, then one
  verifier pass and one linker pass over the IR.
- It is linear in the input:
  - work budget (§6.3);
  - IR ≤ 32 B per body byte (§7.10);
  - no backtracking.
- Throughput has not been measured for any engine (research §3.15).
  M2 adds a load benchmark: a generated 10 MB module with 20,000
  functions, plus the largest spec modules. It reports MB/s per phase
  (decode+validate+translate, verify, link), and M4's gate fixes the
  target from it.

### 11.5 Benchmark plan

- **Harness.**
  - `tools/swashm-run.cpp` takes wasm3's command line
    (`swashm-run --func run kernel.wasm N`) and prints `Result: <i32>`.
  - So `ENGINE='swashm-run --func run' run.sh` runs unchanged, with
    checksums compared modulo 2^32.
  - Flags:
    - `--fuel N`;
    - `--plain` (shows the value of the fused IR);
    - `--nofuel`, a test-only build that compiles the charges out, to
      measure fuel overhead.
- **Hosts.**
  - M4: clang 23 and GCC 16, -O2.
  - biron.local: i9-12900, w64devkit GCC 16. The process is pinned to
    one P-core, as the research notes.
  - The UTM VMs are not used for timing.
- **Baseline.**
  - wasm3, guarded and checked builds, measured in the same session as
    swashm.
  - They are built outside `~/src/wasm3`, as in research §4.14.
- **Kernels.** The ten from research §4.14, plus three:
  - `simd`: matmul with `-msimd128`;
  - `fptr`: a `call_indirect`-heavy dispatch loop;
  - the load module of §11.4.
- **Reports:**
  - time per kernel;
  - ratios to native and to wasm3;
  - geomean;
  - fuel on/off;
  - plain/fused;
  - IR bytes per body byte.
- **The fusion rule** (§7.8): a variant stays only if it gains ≥ 3%
  geomean or ≥ 10% on one kernel, and it adds no new handler format
  without verifier support.

### 11.6 Fallbacks, if a target is missed

| Symptom | Response |
|---|---|
| fuel overhead over the gate | §11.3 refinements 1, then 2 |
| f64 kernels pay for `CONST64` | the frame constant pool (§7.3, M4) |
| GCC spills `ip`/`fp` as handlers grow | move more work into static helpers (style B); split cold handlers' bodies out; the frame gate catches the trend |
| load throughput too low | profile first; `SWASHM_NOVERIFY` exists for hosts that measured, and the fuzzers and CI never set it |
| `call_indirect`-heavy code slow | cache the last (handle, type) pair per call site: a 3-cell `CALLI` variant |

---

## 12. Wasm 3.0 roadmap, and where GC fits

### 12.1 Order

| Step | Features | Why this position |
|---|---|---|
| M7 | tail calls, extended constant expressions | small. Tail calls change the call path while it is fresh; extended const touches only the evaluator |
| M7 | multi-memory, memory64, table64 | decoder plus memory handlers; independent of the type system |
| M8 | relaxed SIMD | small, after SIMD; one known spec/test conflict |
| M8 | typed function references | type-system groundwork: heap types, rec groups, subtyping, local initialization |
| M9 | exception handling | needs exnref heap types (M8) and the tail-call rules (M7); builds the collector that GC will reuse |
| after M10 | GC | largest; §12.8 |

The same rules apply to each step:
- A feature lands behind its `SWASHM_F_*` bit.
- The 2.0 suite keeps passing with `disable = SWASHM_F_V3` (the 29
  verdicts of `testing.md` §5.6).
- The generator learns the feature before its gate.
- The digests must match across hosts.

### 12.2 Tail calls and extended constant expressions

**Tail calls.**
- `RETCALL base -> Code *` span-moves the arguments `fp[base..base+P)`
  to `fp[0..P)` (forward copy, destination below source), then jumps to
  the callee's `ENTRY` without pushing a frame record.
  - `ENTRY` re-checks the stack bound for the callee's `nslots` (I5).
  - The frame count does not grow, so the 10^6-deep tail recursion in
    `return_call.wast` runs in constant space.
- The current frame record still holds the original caller's `ret`, `fp`
  and instance, so the callee returns straight there.
  - A cross-instance tail call reloads `inst`/`mem`/`memsize` (I7).
  - The return restores the caller's instance from the record, as for
    any return.
- `return_call_indirect` is `CALLI`'s checks followed by `RETCALL`.
- A tail call to a host function calls it, then returns its results.
- Fuel: `RETCALL` is an unconditional transfer, and the callee's `ENTRY`
  costs ≥ 1. So a tail-call cycle pays, and I10 holds unchanged.
- Validation: the callee's results must match the caller's (subtyping
  in 3.0).
- Verifier: `base + P' <= nslots` and the code index.
- A `return_call` inside a `try_table` is not covered by that handler,
  since the frame is gone (§12.6 needs nothing extra).

**Extended const.**
- The evaluator (§9.3) gains i32/i64 `add`, `sub` and `mul`, all
  wrapping.
- `global.get` may name any earlier immutable global. Table initializers
  see only imported globals (`execution.md` §7.4).
- Globals are evaluated in order.
- No interpreter change.

### 12.3 Multi-memory, memory64, table64

- **Memory 0 with i32 addresses keeps the fast path:** registers `mem`
  and `memsize`, 2-cell loads and stores with an imm32 offset.
- **Every other access uses generic 3-cell forms:**
  - cell 1: `{u16 d|a, u16 a|b, u16 memidx, u16 flags}`;
  - cell 2: the u64 offset.

  The handler reads `Memory *m = x->inst->mems[memidx]` (the verifier
  checks the index against the module's memory count, I4), then:
  - i32 memory: `ea = (u64)(u32)addr + off; if (ea + N > m->size) trap`;
  - i64 memory: `if (addr > m->size || off > m->size - addr ||
    N > m->size - addr - off) trap`. No overflow is possible, and no
    builtin is needed.
- **Bulk operations** take the address type per operand. For
  `memory.copy` and `table.copy` with mixed types, n uses the narrower
  type (`execution.md` §7.3).
- **Grow:**
  - `memory.grow` on an i64 memory returns −1 at 64 bits;
  - `memory64pages` caps the reservation, and is itself capped at 2^32
    pages, so byte sizes stay at most 2^48 and the size arithmetic above
    cannot overflow.
- **Table64:**
  - indices are u64 and compared against `t->size` as u64;
  - `call_indirect` with an i64 index uses the same check;
  - `tableslots` caps growth exactly as for i32 tables.
- **Instances** already hold `mems[]` (§5.5); `mem0` remains the
  switch-time cache.
- **Census.** M7 repeats the E2 census for `memory64/` and
  `multi-memory/`. The runner's per-file caps (`--memcap`) extend to
  them, so 32-bit hosts and Windows stay within their address space.

### 12.4 Relaxed SIMD and the deterministic profile

**Relaxed SIMD** follows `simd.md` §3.5. 14 of the 20 instructions
decode straight to existing 2.0 IR ops:
- swizzle;
- the four truncations;
- laneselect;
- min and max;
- q15mulr.

New handlers are needed for:
- `madd`/`nmadd`, unfused: two roundings, no `fma`, so no libm on
  baseline x86-64;
- the two dot products: b unsigned, saturating i16 pair adds, the only
  choice inside both the formal spec and the current tests (`simd.md`
  §3.3).

**The deterministic profile** is not claimed. If a host ever requests
it (a future `swashm_Config` field), the translator selects *variant IR
ops* at load:
- canonicalizing variants of every float op that can produce a NaN
  (scalar and lane-wise; `execution.md` §7.7);
- the signed, saturating dot product.

Hosts that do not request it pay nothing, not even a flag test. The dot
product variant fails today's `relaxed_dot_product.wast`. That is a
spec/test conflict to resolve upstream before the profile can be
claimed.

### 12.5 Typed function references

- **Types.**
  - `ValType` already encodes heap types (§3, §5.2).
  - The store registry interns whole rec groups. A group is hashed with
    intra-group references encoded as relative indices and outside
    references as canonical pointers, so interning is linear in the
    group's size.
  - A type's identity is (group, index), canonicalized to one pointer.
- **No GC yet.**
  - `sub` (0x50, non-final) is rejected with `SWASHM_ELIMIT` "GC types
    not supported".
  - So are the GC abstract heap types (`any`, `eq`, `i31`, `struct`,
    `array`, `none`).
  - `sub final` with no supertypes is accepted: it is the same as a
    plain type.
  - The decoder still parses the whole GC type grammar (struct, array,
    sub, storage types). Malformed encodings then get their malformed
    verdict, and only well-formed GC types reach the `SWASHM_ELIMIT`.
  - Hence every defined type is final and has no declared supertype.
    `$t1 <: $t2` is pointer equality, `call_indirect` stays one compare,
    and the remaining subtyping is the abstract lattice:
    - `(ref ht) <: (ref null ht)`;
    - `$t <: func`;
    - `nofunc <: $t`;
    - and the same for extern and exn.
- **Instructions.**
  - `call_ref`: a null check (`SWASHM_TRAP_NULLFUNC`), the handle
    dereference (I9), then the same type compare as `call_indirect`.
    The compare can never fail for a valid module, but it keeps I9's
    "a wrong function of the right kind" story identical for both
    indirect call forms.
  - `return_call_ref` = `call_ref`'s checks + `RETCALL`.
  - `br_on_null`, `br_on_non_null`: branch formats with a null test and
    a span move.
  - `ref.as_non_null`: a null check (`SWASHM_TRAP_NULLREF`).
- **Local initialization** (validation only).
  - Non-defaultable locals carry a "set" bit.
  - An undo log records each first set, and every control frame
    records the log's height.
  - At `end`, entries above the height are undone.
  - Cost is O(1) per `local.set`, linear overall.
  - At run time locals are zeroed at `ENTRY` anyway (null = 0), so
    nothing changes there.
- **Tables with initializers** evaluate the expression once and fill
  the table.
- **Import matching** becomes subtyping (`execution.md` §7.8). With
  final types, it is equality plus the abstract lattice.

### 12.6 Exception handling

**Goals:**
- no allocation for `throw` + `catch`;
- no leak for any throw/catch loop;
- no time amplification;
- no fuel stop in the middle of an unwind.

**Translation.**
- `try_table` emits no instruction. It pushes a `Handler`:

  ```cpp
  struct Clause  { u8 kind; u32 tag; Cell br; };  // br: {x = dst slot, cost = 0, disp}
  struct Handler { i32 parent; i32 nclauses; Clause *clauses; };  // parent: enclosing, or -1
  // in Code: Handler *handlers; i32 nhandlers;
  //          u32 (*sites)[2]; i32 nsites;   // (cell of a call/throw, innermost handler)
  ```

  Sites are recorded only inside a `try_table`, sorted by cell.
- **Landing.**
  - Every clause's branch cell has cost 0, and targets an instruction
    that charges:
    - for a forward label, a `FUEL` at the label. A catch target always
      gets one, whatever §11.3 does to other joins, and the label's
      ordinary branches then carry cost 0;
    - for a loop label, a stub `BR cost=c -> header` in the function's
      cold tail.
  - The verifier checks that clause cells have cost 0 and land on an
    instruction start. The stubs are backward branches with cost ≥ 1,
    so I10 covers exceptional cycles too.
- **Fuel:**
  - `try_table` costs 1 + its clause count, so a walk over clauses is
    paid by the instruction that created them;
  - `throw` and `throw_ref` charge 1 unit per 64 bytes of payload
    before unwinding (as bulk operations do).

**Unwinding**, inside the `THROW` handler, atomically:
1. Charge, or stop before the throw (resumable).
2. Record the pending exception in the exec: the tag, the payload span
   (in place, in the thrower's frame) or the box handle, and the slot
   count.
3. For each frame, from the current one:
   1. binary-search `sites` for the current `ip` (or the frame's return
      address) to get the innermost handler;
   2. walk the `parent` links, testing clauses in order:
      - `catch x` matches on tag *identity*:
        `inst->tags[x] == pending.tag`;
      - `catch_all` matches anything.
4. On a match:
   1. memmove the payload into the label's slots (the destination is in
      an older frame, below the source);
   2. for `_ref` clauses, box the exception (or reuse its box) and write
      the handle;
   3. set `fp`, `ip` and the instance pair, and dispatch the landing
      instruction.
5. At the run's bottom record:
   1. box the exception;
   2. make it the store's host-visible exception;
   3. return `SWASHM_EXCEPTION`.

Traps are never caught.

**Why unwinding is time-safe:**
- each frame popped was paid for at its `ENTRY`, and is popped once;
- the per-frame search is O(log sites);
- a non-matching handler visited in the walk is one that control
  leaves, and entering it cost 1 + its clauses. So the walk is paid
  too.

**Boxing: a fixed pool.**
- `exnslots` × 8 B (default 512 KiB) is allocated when the store gets
  its first tag (`Module.boxesexn`: the module declares or imports a
  tag).
- It is an array of 32-byte cells:
  - a head cell holds `{next, nslots|mark}`, the tag (as a store
    index), and 2 payload slots;
  - continuation cells hold 3 slots each.
- A free list links the free cells.
- Cell sizes do not depend on the host's pointer size, so pool behavior
  is identical on every host.
- exnref handles are the head cell index with the magic `0x45584E00`
  in the upper 32 bits:
  - an i32 value can never look like a handle;
  - the dereference checks the magic, the range and "allocated head"
    (I9), so a stale or forged handle names a wrong exception or
    traps.

**Collection:** a mark-sweep, run when the free list cannot satisfy an
allocation.

| Roots | How |
|---|---|
| value stacks of the store's execs (running, suspended, nested) | conservative: any slot equal to a valid handle, up to each top frame's `fp + nslots` |
| exnref globals and tables | precise (typed) |
| the pending exception, including an in-place payload span | precise |
| the host-visible exception | precise, until the next call, resume or reset on the store |
| exnref fields inside boxed payloads | precise, from the tag's type; a mark stack of 4 B × cells is allocated with the pool |

- **Exhaustion.** If, after a collection, the allocation still fails or
  less than 1/8 of the pool is free, the trap is `SWASHM_TRAP_EXNPOOL`.
  - The 1/8 rule bounds collection work to O(8) per cell allocated.
- **Fuel.** The collection charges (slots scanned + cells) / 64 units
  after the fact. Fuel may go negative by that bounded amount, and the
  next charge site stops.
- **Determinism.** Roots are slot values, which are bit-identical
  across hosts (I12), so collections happen at the same points
  everywhere.
- **Conservative scanning** can only retain extra cells. It never frees
  a live one.
- **Host API:**
  - `swashm_exception`, `swashm_exntag` and `swashm_exnfields` read the
    host-visible exception;
  - `swashm_throw` boxes a new one. A full pool makes it return
    `SWASHM_TRAPPED` with `SWASHM_TRAP_EXNPOOL`, which the host function
    returns;
  - a host function that returns `SWASHM_EXCEPTION` from a nested call
    makes the outer run unwind from the `CALLX` site.

  exnref handles that the host holds are valid until its next call on
  the store, exactly like `swashm_Exn` pointers.

**Rejected:**

| Alternative | Why not |
|---|---|
| allocate every exception in the store arena | a throw loop exhausts the arena: the leak the orchestrator forbids |
| reference counting | exnrefs are copied by plain slot moves everywhere (locals, branches, calls); counting every move costs every handler and every translator rule |
| a per-call arena reset | exnrefs escape into globals and tables, so lifetimes are not lexical |
| native unwinding (wasm3's `TryTable` frames) | native recursion, which the design avoids everywhere |
| a linear handler scan per frame | O(handlers) per frame per throw: a million-handler function with deep recursion amplifies time unboundedly per unit of fuel |

### 12.7 The 3.0 suite

- **Pinned** to `ref/spec-3.0` (wg-3.0, 9d360199).
  - 235 of 258 files convert with `--enable-function-references`,
    giving 62,990 runnable commands.
  - Of the 23 that do not, 16 are `gc/`.
- **The runner at `--level 3.0`** enables every implemented feature. A
  per-file feature table, taken from `testing.md` Appendix B's "needs"
  column, makes a file exit 77 (skipped) while one of its features is
  unimplemented. Thus `spec3` can run from M7 onward with honest skip
  counts.
- **Runner additions:**
  - `either`;
  - `assert_exception`;
  - `module definition` (load only);
  - `instance`.
- **The EH conversion gap.** wabt cannot convert `try_table.wast`
  (`(ref exn)`) or `tag.wast` (`rec`). That does not block M7 or M8, but
  it blocks the M9 gate:
  1. `tests/wastsplit.cmake` removes the top-level commands wast2json
     rejects, converts the rest, and records the removed commands as
     skips. Most of `try_table.wast` is plain EH and survives.
  2. The removed cases are rewritten as `(module binary ...)` scripts in
     `tests/wast/`. The binaries are built with the test module encoder
     shared with `gen.cpp`.
  3. Alternatively, convert with the reference interpreter or
     `wasm-tools json-from-wast`. That needs OCaml or cargo installed
     first, which is the user's call.
- **Type canonicalization tests** (`type-canon`, `type-equivalence`,
  `type-rec`) also need `rec`. They get the same treatment at M8,
  limited to function types.

### 12.8 GC: where it fits

GC is deferred. These earlier choices exist so that it fits without
redesign:

| Earlier choice | What GC gets from it |
|---|---|
| references are handles, never pointers (§5.5) | objects can move: handles index an object table, so a compacting collector needs no pointer fixups in slots |
| `ValType` with heap types, rec-group interning (§12.5) | the type system's core; GC adds `sub` declarations and storage types |
| exception pool and mark-sweep (§12.6) | the root scanner, mark stack, fuel charging and exhaustion trap, generalized from one object kind to many |
| handle magic in the upper 32 bits | i31 values and object handles can use distinct tags in one u64 slot, with no allocation for `ref.i31` |
| translator knows every slot's type (slot = depth) | precise stack maps at safepoints (calls, allocations, `FUEL`) can replace conservative scanning later |
| one translation shared by instances; no instance pointers in IR | unchanged: objects carry canonical types, not instance types |

**Sketch:**
- **The heap.** A fixed region of the store arena (a new config field,
  e.g. `gcbytes`).
  - Objects have a header `{canonical type, size, mark}`, followed by
    fields; arrays add a length.
  - An object table maps handles to objects. Its free slots are reused,
    and compaction updates only the table.
- **Roots** in version 1:
  - stacks conservatively, as for exceptions;
  - globals and tables precisely;
  - heap objects precisely, from their types.

  Version 2 replaces stack scanning with stack maps.
- **Casts.** The subtype depth is ≤ 63 (`binary-validation.md` §2.7),
  so each canonical type stores its ancestor display, and
  `ref.test`/`ref.cast` is `t->depth >= s->depth && t->display[s->depth]
  == s`: O(1).
- **Externalization.** `any.convert_extern` boxes the host's u64 in a
  wrapper object; `extern.convert_any` unboxes or wraps.
- **Fuel and time.**
  - Allocation charges per 64 bytes.
  - A collection runs when the bytes allocated since the last one
    exceed max(live, heap/8), so total collection work is O(allocation)
    and the allocation charges pay for it.
- **Exhaustion** after a collection is a resource trap. It is a new
  trap kind, appended to the enum (ABI-compatible).
- **Size estimate:** 4-6 kLOC, the largest single 3.0 piece, so it is
  scheduled after the 3.0 release (M10).

**Rule until then:** nothing may assume references are pointers, or
that roots are found anywhere except the one scanner in `eh.cpp`.

---

## 13. Milestones, gates, and file ownership for parallel agents

### 13.1 Rules for parallel work

- **Agents own files, not features.**
  - Within a milestone, no two agents edit the same file.
  - When a feature crosses files, each owner implements its part
    against the frozen interfaces.
- **Interfaces are frozen at M0.** Changing one needs the integrator's
  approval and a note in `doc/changes.md`. They are:
  - the public header;
  - the structs of §5;
  - the `Cell` union and the IR format table (§7.2);
  - the columns of `wasmops.inc` and `irops.inc`;
  - the encoder (emit) API;
  - `verify()`'s and `run()`'s signatures.
- **Append-only shared files** belong to the integrator (the
  orchestrating agent), which merges one-line entries:
  - `messages.inc`, `limits.inc`;
  - the root lists of `wasmops.inc` and `irops.inc`;
  - the file lists in `tests/CMakeLists.txt`.

  Agents add entries in their own per-area fragments
  (`irops_simd.inc`, ...).
- **Independence where it matters.** The verifier's author never reads
  `emit.cpp`'s internals. The verifier is written from §7.2's format
  table and §1.2's invariants, so that one misunderstanding cannot sit
  in both.
- **Every gate is a command.** `ctest -L <label>` on each host, a
  fuzz-hours ledger (`tests/fuzz/ledger.md`: target, commit, core-hours,
  findings), and `run.sh` output. A gate passes when the numbers say so.

### 13.2 Milestones

| M | Goal | Agents: files |
|---|---|---|
| M0 | skeleton and interfaces | **S:** CMake, `swashm.h`, `swashm.cpp`, `base.cpp`, `limits.inc`, `messages.inc` (catalog from research), `wasmops*.inc` (generated from the TSVs), `irops.inc` root, stubs of every module with the frozen declarations, `tests/` harness, `json.cpp`, `spectest.cpp` (parse and dispatch), `wast2json.cmake`, `tools/*.cmake` |
| M1 | decoder and validator (2.0) | **A** decoder: `reader.cpp`, `module.cpp`, `types.cpp`. **B** validator: `valid.cpp`, `func.cpp` (emit calls go to M0's no-op stubs) |
| M2 | execution core | **C** translator: `emit.cpp`, `irops_core.inc`. **D** verifier: `verify.cpp`. **E** interpreter: `interp.cpp`, `h_control.inc`, `h_int.inc`, `h_memory.inc`. **F** runtime: `store.cpp`, `instance.cpp`, `api.cpp`. **G** fuzzing: `gen.cpp`, `fuzz_run`, `fuzz_resume`, `fuzz_stack` |
| M3 | scalar completion and cross-host | **E:** bulk memory, `h_table.inc`. **H** numerics: `numeric.cpp`, `h_float.inc`. **F:** segments, linking, full host API. **G:** `fuzz_oom`, `fuzz_diff`, `fuzz_chaos` |
| M4 | performance | **C:** M4 fusions, fuel refinements (§11.3), constant pool if measured. **E:** their handlers, `tools/swashm-run.cpp`, kernels |
| M5 | SIMD | **I:** `simd.cpp` (lanes, BE swapping, integer ops), `h_simd_int.inc`, `irops_simd_int.inc`. **J:** `simdf.cpp` (float lanes, conversions), `h_simd_float.inc`, `irops_simd_float.inc`. **G:** v128 in the generator |
| M6 | 2.0 release | integrator: gates, documentation; **G:** campaigns |
| M7 | 3.0, part 1: tail calls, extended const, multi-memory, memory64, table64 | **A:** decoding (limits, memarg, const exprs). **B:** validation. **C:** `RETCALL`, memidx forms. **E:** generic memory handlers. **F:** instances, evaluator, limits. **G:** generator |
| M8 | relaxed SIMD, typed function references | **I/J:** relaxed. **A:** heap types, rec groups (`types.cpp`). **B:** subtyping, local initialization. **C/E:** `call_ref`, `br_on_*`, `ref.as_non_null`. **G:** generator |
| M9 | exception handling | **L:** `eh.cpp` (pool, collector). **A:** tag section. **B:** `try_table` typing. **C:** handlers and landings. **E:** unwinder. **F:** exception API. **G:** `wastsplit.cmake`, hand-converted tests, `fuzz_eh` |
| M10 | 3.0 release | integrator: gates; **G:** campaigns |

M2 has five agents and is the critical path. M1's two agents and M5's
two halves are the other parallel points. Within a milestone, the
generator agent works from the spec, not from swashm's code.

### 13.3 Gates

Every gate also includes (§10.9):
- G-build (zero warnings);
- G-sym;
- G-frame;
- `harden` ≤ 10;
- all earlier gates still green.

| M | Gate (all objective) |
|---|---|
| M0 | builds on all six host configurations (§10.8), with GCC 12 and clang 17 on the Ubuntu VM; a FetchContent consumer links with a C driver; the runner parses all 148 2.0 JSON files and reports each command, with no crash; the `wasmops.inc` vs TSV unit test passes; `fuzz_json` 4 core-hours clean |
| M1 | all 719 binary `assert_malformed` and 2,146 `assert_invalid` commands rejected **with the right category**; message-prefix mismatches listed and ≤ 1%; all 1,599 modules load; every corpus module uses ≤ 25% of its work budget; load memory within 40× + 1 MiB (asserted); `fuzz_load` 24 core-hours clean |
| M2 | the integer/control/memory file list (frozen at M2 start, about 50 files) passes in both modes; §7.12's three examples disassemble exactly as printed; `tests/wast/fuel.wast` exact; 10^6 verifier corruptions with zero I1-I4/I10 violations accepted (checked by the slow reference checker); `fuzz_run` and `fuzz_resume` 24 core-hours each clean |
| M3 | all 90 non-SIMD files (27,416 runnable commands) pass in both modes on all six hosts; digests identical across hosts; exhaustive f32 `sqrt` and 10^9 random f64 on ppc32 (`SWASHM_SOFTSQRT`) match the Mac's hardware; OOM fail-at-k sweep over the corpus clean; `fuzz_diff` 24 core-hours with zero unexplained discrepancies; v1 speed measured and reported |
| M4 | §11.1: geomean ≤ 0.9× wasm3's time on the M4 and ≤ 1.0× on the i9, no kernel above 1.2×; fuel overhead ≤ 3% geomean and ≤ 10% per kernel; -O0 ≤ 5×; load-throughput target fixed and met; fuzzers rerun 24 core-hours each after the last fusion |
| M5 | all 58 SIMD files (25,477 runnable commands) pass in both modes on all six hosts, digests identical (the BE host is the real test); generator emits v128 at odd slot parity; `fuzz_run` and `fuzz_diff` 24 core-hours each clean; GCC -O2 build of `swashm.cpp` ≤ 8 s on the M4; no kernel regresses > 3% |
| M6 | G-spec2: 52,893 / 52,893 in both modes on all six hosts; G-det; G-fuzz: ≥ 48 core-hours per target since its code last changed, zero open findings; G-oom; release tag |
| M7 | the 3.0 files for these features pass: `return_call`, `return_call_indirect`, `global`/`data`/`elem` (3.0), `memory64/*` (25), `multi-memory/*` (41), `align` and `binary` (3.0), `simd_memory-multi`; 2.0 suite still passes with `disable = SWASHM_F_V3`; 10^6 tail calls in constant frames; generator covers the features; 24 core-hours per target |
| M8 | `relaxed-simd/*` (7) pass; the typed-reference files of Appendix B pass (`call_ref`, `return_call_ref`, `ref_as_non_null`, `br_on_null`, `br_on_non_null`, `local_init`, `ref`, and the changed `br_table`, `func`, `select`, `table`, `linking`, `elem`, `unreached-*`, `br_if`, `local_tee`, `table-sub`); own rec-group scripts pass; 24 core-hours per target |
| M9 | `throw`, `throw_ref` and the 3.0 tag parts of `imports`/`exports` pass; the split `try_table.wast`/`tag.wast` and the hand-converted cases pass; 10^8 throw/`catch_ref`/`throw_ref` iterations run in the default pool with no `SWASHM_TRAP_EXNPOOL` and no arena growth; an instrumented build asserts unwinding steps ≤ 64 × fuel consumed; `fuzz_eh` 48 core-hours clean; digests identical across hosts, pool-exhaustion tests included |
| M10 | every runnable command of the 234 convertible non-GC 3.0 files (62,989 per the research census) passes in both modes on all six hosts, except a reviewed skip list (file:line, with reasons) of commands that need GC; G-det; 48 core-hours per target with all features enabled; no 2.0 kernel regresses > 3% from M6 |

### 13.4 Dependencies

```
M0 ─> M1 ─> M2 ─> M3 ─> M4 ─> M6 ─> M7 ─> M8 ─> M9 ─> M10
                    └──> M5 ──┘           (relaxed SIMD in M8 needs M5)
```

M4 and M5 can run in parallel after M3: they touch disjoint files, except
that M4's fusions in `emit.cpp` and M5's SIMD translation rules both
belong to agent C. Agent C schedules them back to back.

---

## 14. Review of the orchestrator's decisions

| # | Decision | Verdict | Reason or adjustment |
|---|---|---|---|
| 1 | per-feature enable mask; the 2.0 suite runs with 2.0 features; default: everything implemented | **agree**, expressed as a *disable* mask | A zero config field means "default" everywhere in the API, so `disable = 0` is "all implemented". `SWASHM_F_GC` is reserved and always `SWASHM_ELIMIT`. Modules record their mask (`Module.features`); modules loaded with different masks may still link |
| 2 | errors {kind, offset, static message}, reference wording; runner warns on category or message mismatches; validator stops at first error | **agree, with two adjustments** | (a) `SWASHM_ELIMIT` or `SWASHM_EOOM` on an `assert_malformed`/`assert_invalid` must count as a **failure**: otherwise a limit or OOM masks a missing check. (b) Category swaps warn during development, but M1's gate requires zero: the reference's categories are deterministic and reachable by check order (§6.4). Message prefixes stay warnings |
| 3 | JS API limits as defaults, plus ≤ 65,535 slots per frame | **agree, as compile-time constants** | The structural limits live in `limits.inc` (overridable with `-D`), not in `swashm_Config`. Otherwise a module's validity depends on the host's config, and the test matrix grows. Add the **work budget** (16 × bytes + 2^20, "module too complex"): the count limits miss a ~1000× amplification (§6.3). Resource caps (`memorypages`, `tableslots`, stacks) do stay in the config, with a 32-bit `memorypages` default of 4,096, since a 4 GiB reservation cannot exist there |
| 4 | `-ffp-contract=off`, `-fno-math-errno`, i686 SSE2 with `#error`, no libm, integer rounding, GCC 12 / clang 17 | **agree, plus three items** | (a) **32-bit PowerPC without `fsqrt` emits a libm `sqrt` call even with `-fno-math-errno`** (E3), so "no libm ever" needs `SWASHM_SOFTSQRT` there. (b) An `nm -u` allowlist gate makes "no libm" checkable on every host. (c) `-fno-stack-protector`, because distribution GCCs otherwise pull in `__stack_chk_fail`. `-ffp-contract=off` cannot be detected by the preprocessor, so CMake defines `SWASHM_FP_CONTRACT_OFF` and a unit test checks double rounding |
| 5 | values as bits across every non-inlined boundary | **agree** | The API is slot-based (§3): floats never cross as C float types |
| 6 | the FP environment is a host precondition | **agree** | Documented in the header; swashm neither sets nor saves it |
| 7 | BE and 32-bit hosts; LE memory; v128 swapped per lane on BE | **agree, made precise** | v128 is the raw 16-byte LE image in slots, in memory and at the API on every host; only lane-wise operations swap, inside `simd.cpp` helpers. Loads, stores, moves and bitwise ops never swap |
| 8 | relaxed SIMD per `simd.md` §3.5; NaN canonicalization off | **agree, with a flag** | The dot product choice (b unsigned, saturating) is the only one inside spec ∩ tests, and it is *not* the deterministic profile's. If that profile is ever claimed, it becomes a translation-time variant (§12.4), and today's test fails |
| 9 | fuel: Wasm-instruction units, prepaid per region, stop before the region, bulk proportional, resumable without an intervening host frame, `SWASHM_HALTED` under reentry, never confused with exhaustion; always-on vs load option is mine to decide | **agree; always on** | Folded charges cost about 0 on loops (F3). A load option would double the translations that must be tested, and an unmetered module in a metered store is a trap for hosts. "Unlimited" is `swashm_setfuel(x, INT64_MAX)`. The real cost is `FUEL` at joins (E4: fib 12.2% of dispatches in v1), with designed fixes (§11.3). Fixed cost table: `end`/`else` free; `try_table` 1 + clauses; throws 1 per 64 B of payload; bulk ops and grow per 64 B; locals `lcount/8` |
| 10 | value-stack, frame-record and reentry caps; tail calls reuse frames (10^6); "about 205 frames by default" | **adjust the default** | 205 is the deepest *legitimate* recursion in the suite (`odd 200`), which is a lower bound, not a good default: real programs recurse far deeper. Defaults: 1 MiB value stack, 16,384 frames, reentry 16. The runner's `--frames 256` mimics the reference interpreter when wanted |
| 11 | instantiation never rolls back | **agree, plus atomic failure before the first write** | All allocation precedes the first visible write (§9.1), so `SWASHM_EOOM` and `SWASHM_ELIMIT` leave nothing behind. Only a segment trap leaves partial effects, as `linking.wast` requires. Start runs separately (`swashm_start`) |
| 12 | translated code shared by all instances | **agree** | The IR embeds `Code *` for direct calls and nothing instance-specific (§5.4) |
| 13 | exception objects must not leak | **agree; design in §12.6** | Lazy boxing (throw + catch never allocates), a fixed pool, a conservative mark-sweep charged to fuel, and a resource trap at exhaustion |
| 14 | 3.0 suite pinned to `ref/spec-3.0`; wabt cannot convert `try_table`/`tag`, not a blocker | **agree for M7-M8; disagree for M9** | Without those files, EH is essentially untested through the suite. M9's gate requires the split conversion plus hand-converted binaries (§12.7) |
| 15 | dispatch: musttail fails on PowerPC clang, MIPS, ppc64le GCC without power10 and ppc32 `-fPIC`; prefer one mechanism; -O0 usable | **agree; the one mechanism is computed goto** | It compiles on every target tried. E1: ≤ 5% cost for a 600-handler function at -O2, -O0 3-4× slower and correct without relying on tail calls. The BE test host is PowerPC, where musttail would leave only a fallback |

**Two decisions I would add:**
- Fix the fuel cost table in the header and version it: a change to it
  changes every recorded fuel count.
- Make "cross-host determinism" a gate, not a hope: identical digests
  over all outcomes and fuel counts on six host configurations
  (§10.2). Arithmetic NaN payloads are the one sanctioned difference,
  and the digest hashes them by class.

---

## 15. Risks

| # | Risk | Likelihood | Impact | Mitigation |
|---|---|---|---|---|
| R1 | translator bugs in aliasing, retargeting or fusion give wrong results | high | medium: wrong semantics, never memory unsafety (verifier) | plain-mode differential on every fuzz input; libwabt differential; generator biased to the edge cases; fusion only by in-place rewrite of the last instruction |
| R2 | a verifier gap lets bad IR through: the one path to host memory unsafety | low | critical | written independently from the format table; verifier negative fuzzing against a slow checker; `fuzz_chaos`; `harden` on handles and frame pops; kept under 600 lines for review |
| R3 | `run()` compile time and register pressure grow with ~900 handlers (SIMD, 3.0) | medium | medium: a slower build, spilled `ip`/`fp` | style B helpers; frame-size gate; build-time gate (≤ 8 s GCC); perf gate per milestone |
| R4 | FUEL dispatches at joins cost more than 10% on call-heavy code (E4: fib 12.2% of dispatches) | medium-high | low-medium | §11.3 refinements, designed and scheduled for M4; the verifier keeps them out of the TCB |
| R5 | reservation-based memory burdens Windows (commit) and 32-bit hosts; the default config fails with `SWASHM_EOOM` on small arenas | high for naive embedders | low: a loud, documented error | explicit message; 32-bit default 4,096 pages; documented `memorypages` guidance; the reservation hook as a later, compatible addition |
| R6 | the exception pool and conservative collector are subtle (roots, payload chains, host lifetimes) | medium | medium: wrong exceptions or a spurious `SWASHM_TRAP_EXNPOOL`, never memory unsafety (handles) | pending payload is a root; the M9 leak and amplification tests; `fuzz_eh`; the host contract is the same as for `swashm_Exn` |
| R7 | 3.0 type canonicalization (rec groups across modules) is harder than function-type interning | medium | medium | linear hashing with relative indices; reject non-final `sub` until GC; rec-group scripts at M8 |
| R8 | the fuel cost table proves unsuitable for users, and changing it changes all counts | medium | low | versioned table; counts are documented as deterministic per version only |
| R9 | wabt cannot convert the EH and type-rec tests, so coverage depends on our own conversion | high | medium | `wastsplit` plus hand-converted binaries; optional reference-interpreter conversion if the user installs OCaml |
| R10 | -O0 builds are 3-4× slower, which some users will notice | high | low | Debug uses `-Og` (as fast as -O2, E1); -O0 kept correct by CI |
| R11 | the relaxed dot-product conflict between spec and tests is resolved upstream the other way | medium | low | isolated in one helper; the deterministic variant designed (§12.4) |
| R12 | the work budget rejects a legitimate large module ("module too complex") | low | medium | corpus census at M1 (≤ 25% of budget); the constant is in `limits.inc`; add large real modules to the census |
| R13 | the ppc32 software `sqrt` is subtly wrong | low | medium | exhaustive f32 and 10^9 f64 comparisons against hardware results (M3); the symbol gate catches any other libm call |
| R14 | the verifier and linker cost more load time than the 10-25% estimate | medium | low | measured at M2; `SWASHM_NOVERIFY` for hosts that measured; never in CI or fuzzing |
| R15 | without decode-only continuation, some malformed/invalid precedence cases mismatch | low | low | the runner lists swaps; M1's zero-swap gate forces a fix or the continuation |
| R16 | fixed JS limits do not suit some embedders | low | low | `-D` overrides in `limits.inc`; runtime config deliberately excluded (§14 #3) |
| R17 | trap maps cost 15-25% of IR memory | medium | low | measured at M4; can compress (delta encoding) without changing the interface |
| R18 | the speed targets are estimates: v1 may miss ±20% of wasm3 | medium | medium | measure from M2; M4 has a list of known levers (§7.8, §11.6) |
| R19 | cross-host digests differ through legitimate NaN payload differences, making G-det noisy | medium | low | digests hash NaNs by class; `fuzz_diff` uses NaN hygiene |
| R20 | five agents in M2 diverge on frozen interfaces | medium | medium | interface freeze at M0; integrator-owned shared lists; per-area fragments; M2's examples gate checks the joint output |

---

## 16. Rejected alternatives (index)

| Alternative | Where | Why not, in one line |
|---|---|---|
| musttail threading with a trampoline fallback | §8.1 | two mechanisms; PowerPC/MIPS would run only the 1.5-2.6× slower fallback |
| `switch` dispatch | §8.1 | 1.15-1.7× slower |
| indirect threading (`goto *labels[op]`) | §8.1 | 14-23% slower |
| stack IR, or interpreting Wasm in place | §7.14 | 1.26-2.6× slower; the verifier gives the safety benefit cheaper |
| liveness-based register allocation | §7.14 | not single-pass linear; hard to verify |
| 8-byte instructions with handler offsets | §7.14 | 15-30% slower on x86 |
| TOS register caching | §7.14 | unnecessary with register operands |
| peephole window optimizer | §7.14 | breaks the last-instruction-only soundness argument |
| re-translating to locate traps | §7.13 | needs the binary kept and a second mode |
| decode-only continuation after a validation error | §6.4 | a second mode in the hottest loop; no test needs it |
| pre-decoded constant expressions | §6.5 | duplicate logic; instantiation is not hot |
| copy-on-grow linear memory | §4.4 | stale-base bugs invisible to ASan; moves host pointers |
| guard pages | §4.4, §8.4 | signals, not portable to 32-bit, no faster |
| `longjmp` on OOM | §4.6 | libc or a builtin not on clang arm64; partial state |
| worst-case reservation up front | §4.6 | wastes or exceeds small arenas |
| a separate scratch arena argument | §4.6 | hosts must guess its size |
| pointers as references | §5.5 | a forged reference would be a wild pointer |
| tagged value structs at the API | §3.1 | redundant with the function type; a conversion per value |
| an import resolver callback | §3.1 | control flow and lifetimes for no gain |
| malloc-style allocator callbacks | §3.1 | the arena model is simpler; a reservation hook can come later |
| running start inside instantiate | §3.1 | puts fuel and suspension inside instantiation |
| rollback on failed instantiation | §9.1 | contradicts `linking.wast` |
| fuel as a load option | §14 #9 | two translations to test; host footgun |
| per-instruction fuel counters (F1, F4) | research §3.13 | up to 2.5× slower on the i9 |
| a 3.0-only engine with a 29-entry override list | §14 #1 | the mask is cleaner and serves the 3.0 goal |
| runtime-configurable structural limits | §14 #3 | module validity would depend on host config |
| `wasm-smith` as the generator | §10.4 | needs cargo (the user's call); misses swashm's edge cases |
| eager exception allocation, refcounting, per-call reset, native unwinding | §12.6 | leak, cost on every move, non-lexical lifetimes, native recursion |
| GC heap with raw pointers | §12.8 | blocks compaction and the handle safety argument |
