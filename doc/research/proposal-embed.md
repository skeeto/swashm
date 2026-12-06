# swashm architecture proposal: the embedding view

This proposal designs swashm from the host's side inward. The questions
were: what does a C program see, who owns every byte, how execution stops
and resumes, and how 3.0 and GC slot in later without breaking that
interface. The rest of the design follows from the answers, and all twelve
areas are covered concretely: struct definitions, encodings, signatures,
code in the house style, rejected alternatives, and milestones with gates.

It builds on the research digests in this directory and cites them by
section:

- `binary-validation.md` (BV)
- `execution.md` (EX)
- `simd.md` (SIMD)
- `interpreters.md` (IN)
- `testing.md` (TE)

Facts verified while writing this proposal are marked **[verified]**, and
Appendix A lists how to reproduce them.

Vocabulary:

- **Decision**: what this proposal settles.
- **Rejected**: an alternative considered and turned down, with the reason.
- **Flag**: a point where this proposal departs from, or refines, a
  decision the orchestrator already made.


## 0. Decisions at a glance

1. **Three objects, no engine.**
   - A *module* is immutable, independent of any store, and safe to share
     between threads. It comes from `swashm_load(perm, scratch, ...)`.
   - A *store* owns an arena region the host gives it. Instances, memories,
     tables, the stacks, fuel and canonical types all live there.
   - An *instance* lives in one store.
   - There is no global state and no engine object.
2. **One C header, `include/swashm.h`.**
   - Functions are `swashm_` plus lowercase run-together words
     (`swashm_newstore`), types are `Swashm` plus capitalized words
     (`SwashmFuncType`), and constants are `SWASHM_` enumerators.
   - Handles are opaque, results come back in structs, and no `float` type
     appears anywhere.
3. **Imports are positional**: an array in import order.
   - Name resolution is an optional `SwashmLinker`, a hash trie in a host
     arena.
   - Link errors happen before any mutation.
4. **Values.**
   - Host functions get untagged 16-byte `SwashmValue` arrays.
     `swashm_call` takes tagged `SwashmVal` arrays and checks them.
   - f32 and f64 travel as bits, v128 as 16 little-endian bytes, funcref
     and exnref as handles.
   - externref is a 64-bit host payload: 0 is null, and nonzero payloads
     stay below 2^62. The two spare bits are reserved so that GC's
     `any.convert_extern` and `extern.convert_any` need no boxing later.
5. **Host functions** have the type `int32_t f(SwashmCall *)`.
   - They return a status: OK, trap with a message, throw, yield, or out of
     fuel.
   - They may reenter the same store, up to a depth cap.
   - They reach memory through the bounds-checked `swashm_memptr`.
6. **Fuel is always on.**
   - The unit is a Wasm instruction, prepaid one straight-line region at a
     time.
   - The cost rides on the control transfer that enters the region, so
     metering adds no dispatches. A call that completes is charged exactly
     its instruction count.
   - Running out suspends before the region. Execution can resume unless a
     host frame is in the way.
   - Interrupts come from fuel *slicing* and cost nothing on the hot path.
     Host yields reuse the same suspension.
7. **Linear memory comes from the store's arena.**
   - It grows in place when it is the arena's newest allocation, and
     otherwise moves to a geometrically larger block.
   - An optional `lua_Alloc`-style callback can give a fixed base address
     with lazily committed pages.
   - The interpreter reloads the base after a call returns and after
     `memory.grow`.
8. **Running out of memory needs no longjmp and no checks everywhere.**
   - Loading reserves space up front from validated counts, and the
     emitters carry a sticky flag.
   - Instantiation computes its total size and checks once.
   - A failed load leaves `*perm` unchanged. Instantiation is undone only
     if it fails before its first visible effect.
9. **Types.**
   - A `u32` value type holds a 24-bit heap type.
   - Each module gets its own canonical type indexes.
   - Each store keeps hash-consed canonical records keyed by recursion
     group.
   - The `call_indirect` type check is a pointer compare through
     `inst->types[x]`. A supertype display is reserved for GC.
10. **Validation is fused with translation**: one linear pass per function.
    - Validation stops at the first error.
    - Decoding then continues, so that a later malformation wins over an
      earlier invalidity, as in the reference interpreter.
11. **The IR** (IN §4):
    - 8-byte cells and a 16-byte base instruction;
    - u16 operands naming frame slots, with each value's slot equal to its
      depth;
    - `local.get` becomes an alias and `local.set` retargets its producer;
    - branch values move as one span;
    - each `br_table` entry is `{disp, cost, dst}`;
    - caller and callee frames overlap at the call base.
12. **Dispatch** is computed goto with direct threading in one `run()`.
    - Handler fragments are `#include`d into it.
    - `run()` itself hands out its label table.
    - No musttail. `-O0` builds stay usable.
13. **Three stack limits**: value-stack bytes, frame records, and host
    reentry depth. Each reports `SWASHM_EXHAUSTED` ("call stack exhausted"),
    which is never confused with running out of fuel.
14. **Traps** report a status, a trap code and a static message worded like
    the reference interpreter's.
    - The store snapshots a backtrace.
    - Byte offsets come from IR-to-Wasm maps, delta-encoded per function.
15. **Exceptions (3.0)**:
    - each function has an exception table, and each catch clause a
      landing pad;
    - an exception that never became an `exnref` is freed when caught;
    - those that did are reclaimed by a precise mark over exnref stack maps,
      which is groundwork for GC.
16. **Build.**
    - One unity translation unit, `src/swashm.cpp`, built as the static
      library `swashm::swashm` with private flags.
    - Tests are built only when swashm is the top-level project.
    - A C-only consumer links with `cc` and needs no C++ runtime
      **[verified]**.
    - In-source pragmas fix FP contraction even when swashm is compiled
      inside someone else's unity build.
17. **No libm.**
    - Rounding is done with integer operations (SIMD §4.4).
    - Targets without a square-root instruction get a software `sqrt`:
      32-bit PowerPC by default and on G4 lowers `__builtin_sqrt` to a libm
      call even with `-fno-math-errno` **[verified]**.
18. **Testing**:
    - the spec runner, one CTest per file;
    - runner modes that replay the whole suite with chunked fuel and with
      reentry, as oracles for resumption;
    - API tests written in C;
    - load and exec fuzzers, using an in-project generator of valid modules;
    - differential runs against wasm3;
    - a matrix of hosts that includes big-endian ppc32.
19. **Milestones**: M0-M5 cover 2.0, embedding and performance; M6-M9 cover
    the 3.0 features; GC comes later. Each milestone splits files among
    owners so agents can work in parallel.


## 0.1 Orchestrator decisions: agreements, refinements, flags

| Decision | Position |
|---|---|
| Per-feature enable mask; 2.0 suite with 2.0 features; default = all implemented | **Agree.** 2.0 minus SIMD is the base and cannot be masked. Each 3.0 feature and 2.0 SIMD gets one bit, and the GC bit is reserved. A disabled feature behaves like the spec without it: unknown opcodes are malformed, and 2.0's "multiple memories" is invalid. That matches the expected verdicts of the 29 tests that change between 2.0 and 3.0 (TE §5.6). Masking 2.0's merged proposals one by one (sign-ext, multi-value, ...) is rejected: no suite exercises those combinations. |
| Load errors: kind + byte offset + static message | **Agree**, and add the function index. **Refine:** after the first validation error, keep *decoding*, without validating, to the end. A later malformation then replaces the invalid result. The reference decodes the whole binary before it validates (BV), so this gives the same category. It costs a decode-only skipper that runs only on the error path. |
| Validator stops at first error | **Agree**: validation stops there; only decoding continues (previous row). |
| JS API limits as defaults; ≤ 65,535 slots per frame | **Agree on the values; flag "defaults".** Make them fixed, not configurable. The arenas already bound memory, and translation is linear, so per-limit knobs add API surface and protect nothing. Memory and table *sizes* are the exception: they are runtime caps in the store config, while validation applies the spec's own bounds. The JS API's memory64 limits would reject modules the spec calls valid. |
| `-ffp-contract=off`, `-fno-math-errno`, i686 SSE2 with `#error`, no libm | **Agree.** **Add** in-source guards so that swashm stays correct when it is `#include`d into a host's unity build with the host's flags. GCC honours `#pragma GCC optimize("fp-contract=off")` even against its default `fast` **[verified]**. Clang honours `#pragma clang fp contract(off)` under its default `on`, but ignores it under an explicit `-ffp-contract=fast`, which no macro reveals **[verified]**: a unit test catches that case. **New:** 32-bit PowerPC without `_ARCH_PPCSQ` lowers `__builtin_sqrt` to `sqrt@PLT` (Clang 23) or `b sqrt` (GCC 15.2) even with `-fno-math-errno` **[verified]**. swashm therefore needs a software sqrt for such targets (§7.10). |
| Only memcpy/memmove/memset may be referenced from libc | **Agree.** Measured beyond those three **[verified]**: <br>• i686 references `__divdi3`, `__umoddi3` and `_GLOBAL_OFFSET_TABLE_` (PIC); <br>• ppc32 references `__fixsfdi`, `__fixunsdfdi`, `__floatdisf` and `__floatundidf`; <br>• mingw adds the leading underscore on i686, plus `___chkstk_ms` for frames over 4 KiB. <br>The symbol-check allow-list is these patterns (§1.6). |
| GCC 12 / Clang 17 minimum | **Agree.** |
| Values cross every non-inlined boundary as bits, including the C API | **Agree.** The header has no floating-point types at all. |
| FP environment is a host precondition | **Agree.** |
| Big-endian supported | **Agree.** Slots hold integers. Memory and v128 values hold Wasm's little-endian byte image. |
| 32-bit hosts supported | **Agree.** All sizes, addresses and indexes in the API are 64-bit, and they are checked before being narrowed to `iz`. |
| Relaxed SIMD per SIMD §3.5 | **Agree.** |
| NaN canonicalization off by default | **Agree.** It is a *load* flag (`SWASHM_LOAD_CANONNAN`) because translated code belongs to the module. |
| Fuel: Wasm instructions, charged per straight-line region, prepaid | **Agree.** **Refine:** the region's cost rides on the control transfer that enters it (§6.5), not on a separate `fuel` instruction. The accounting is identical and adds no dispatch. |
| Always-on fuel vs a load-time option | **Decided: always on.** The measured cost of metering at back-edges or regions is 0-5% (IN §3.13 F2/F3). Folding the charge into branches removes the extra dispatches. One IR means one set of tests, and no host can run unmetered code by accident. The default fuel is `INT64_MAX`. |
| Out of fuel resumable only without a host frame in between | **Agree.** A nested run that runs out returns to its host function as non-resumable. If that host function then returns normally, the outer run suspends, resumably, at its next charge point (§7.6). |
| Out of fuel must never look like exhaustion | **Agree**: they are distinct statuses. |
| Stack limits in bytes/slots + frame records + host reentry | **Agree.** Defaults: 1 MiB value stack, 16,384 frame records, 32 reentry levels. |
| Tail calls reuse frames; ~205 frames of plain recursion by default | **Agree.** The defaults allow thousands of ordinary frames. |
| Instantiation never rolls back | **Refine.** Never after the first *visible* mutation. If the store runs out of memory while allocating, before anything is visible, the store arena is restored, so a failed instantiation leaves the store unchanged. Link errors happen even earlier. |
| Arenas only grow | **Agree.** The exceptions are the undo of failed transactions (load, and instantiation before its first visible mutation), plus free lists inside the store for exception objects (§7.7) and, later, GC objects. |
| Translated code shared by all instances | **Agree.** Consequences: `call_indirect` reads `inst->types[x]`, globals are reached through `inst->globals`, and code embeds no per-instance constants. |
| Exception objects must not leak in throw/catch loops | Plan in §7.7: free an exception at catch if it never escaped as an `exnref`; reclaim escaped ones with a precise mark that runs when a `throw` crosses a threshold. |
| 3.0 suite pinned to wg-3.0 | **Agree.** |
| Computed goto everywhere | **Agree.** Note: under GCC at `-O0`, musttail measured faster (0.587 against 1.46 ns per instruction on the M4, IN §3.5). But musttail fails on PowerPC, and computed goto at `-O0` is 1.6-4.0x slower than at `-O2` (clang on the M4 is the 4.0x worst case), which is within "a few times". |
| `-O0` builds stay usable | **Agree.** Handlers use operand macros and `always_inline` helpers. **Add a gate:** the `-fstack-usage` size of `run()` at `-O0`. GCC may give every scoped local its own stack slot there, which matters for host reentry and for `___chkstk_ms` on Windows. |

One more departure, from the research rather than from the orchestrator.
IN §3.11 recommends an immutable memory base, reserved at instantiation.
That needs either OS virtual memory, which a library with no system calls
cannot have, or arena space set aside for unbounded memories: up to 402
instances share one store per spec file. Here the default base can move,
and a host gets a fixed base by supplying the allocator callback (§3.3).


## 1. Source layout and build

### 1.1 Files

```
CMakeLists.txt
include/swashm.h          the public C interface, the only installed header
src/swashm.cpp            the unity translation unit: guards, then #includes
src/base.cpp              integer types, Arena, Str, Slice, hash trie, sort (namespace swashm)
src/internal.h            every internal struct of sections 4, 6 and 7: the contract between files
src/ops.h                 IR opcode lists (X-macros per fragment) and cell formats
src/opcodes.h             Wasm opcode table (X-macro): immediates, signature, IR op, feature bit
src/decode.cpp            reader, LEB128, sections, names and UTF-8, constant expressions
src/types.cpp             value types, defined types, rec groups, canonical registries, subtyping
src/valid.cpp             function bodies: operand and control stacks, unreachable code
src/valid_simd.cpp        SIMD validation (3.0 adds valid_ref.cpp, valid_exn.cpp)
src/xlat.cpp              IR emission: aliases, constants, fuel regions, branches, calls
src/xlat_simd.cpp         SIMD translation
src/interp.cpp            run(): hot registers, dispatch, frames, traps, suspension
src/interp_ctl.cpp        handlers: control, calls, returns, fuel        (fragment of run)
src/interp_num.cpp        handlers: scalar numerics                      (fragment of run)
src/interp_mem.cpp        handlers: memory, tables, bulk, references     (fragment of run)
src/interp_simd.cpp       handlers: v128                                 (fragment of run)
src/numeric.cpp           numeric helpers: truncation ranges, rounding, min/max, sqrt
src/simd.cpp              lane helpers, big-endian lane swaps
src/instance.cpp          instantiation: import matching, initializers, segments, start
src/store.cpp             store: memory and table growth, exception heap, fuel bookkeeping
src/api.cpp               the extern "C" entry points: argument checks and conversions
tests/CMakeLists.txt      CTest wiring (only when SWASHM_TESTS)
tests/unit.cpp            unit tests; #includes src/swashm.cpp to reach internals
tests/api.c               API tests, compiled as C99
tests/cconsumer/          a C-only CMake project that pulls swashm in with FetchContent
tests/spectest.cpp        wast2json runner and the spectest host module
tests/json.cpp            arena JSON parser (TE §8)
tests/main_posix.cpp      platform layer for the test tools (file I/O, timing)
tests/main_win32.cpp      the same, CRT-free on Windows
tests/wast2json.cmake     conversion wrapper with skip stubs (TE §6.3)
tests/symcheck.cmake      undefined-symbol allow-list check
fuzz/fuzz_load.cpp  fuzz/fuzz_exec.cpp  fuzz/smith.cpp  fuzz/diff_wasm3.cpp  fuzz/main_fuzz.cpp
bench/swashm-bench.cpp  bench/run.sh     (kernels from doc/research/interp-bench)
cmake/mingw-w64.cmake  cmake/i686-linux.cmake  cmake/ppc-linux.cmake
```

Each fragment of `run()` declares its own opcodes in its own X-macro list in
`ops.h` (`OPS_CTL`, `OPS_NUM`, `OPS_MEM`, `OPS_SIMD`, and later `OPS_REF`,
`OPS_EXN`, `OPS_FUSED`). An agent that owns a fragment therefore edits its
own list, and the concatenated lists produce the opcode enum and the label
table:

```cpp
// ops.h: IR opcodes, one X-macro list per handler fragment.
// X(name, cells): cells is the instruction length, 0 if variable.
#define OPS_CTL(X) \
    X(EXIT, 1)      X(ENTRY, 2)     X(FUEL, 2)      X(TRAP, 2)      \
    X(COPY, 2)      X(COPY2, 2)     X(MOVE, 2)                      \
    X(CONST32, 2)   X(CONST64, 3)   X(CONST128, 4)                  \
    X(BR, 2)        X(BRZ, 3)       X(BRNZ, 3)      X(BRTABLE, 0)   \
    X(CALL, 3)      X(CALLIMPORT, 2) X(CALLINDIRECT, 3)             \
    X(RETURN0, 1)   X(RETURN1, 2)   X(RETURNN, 2)                   \
    X(SELECT, 2)    X(SELECT2, 2)
#define OPS_ALL(X) OPS_CTL(X) OPS_NUM(X) OPS_MEM(X) OPS_SIMD(X)

enum Op : unsigned short {
    #define X(name, cells) OP_##name,
    OPS_ALL(X)
    #undef X
    OP_COUNT
};
```

### 1.2 The unity translation unit

`src/swashm.cpp` is the only file a compiler sees. Its job is to make the
library safe to compile both on its own and inside someone else's C++
unity build:

```cpp
// swashm: WebAssembly interpreter
// $ c++ -std=c++20 -O2 -fno-exceptions -fno-rtti -fno-threadsafe-statics
//       -fno-asynchronous-unwind-tables -ffp-contract=off -fno-math-errno
//       -c src/swashm.cpp
//
// To compile into a C++ unity build: #define SWASHM_API static, then
// include swashm.h and this file. Define SWASHM_HOSTBASE if the host
// already declares the placement operator new template.
//
// This is free and unencumbered software released into the public domain.
#include "../include/swashm.h"

#if defined(__FAST_MATH__)
#  error "swashm must not be compiled with -ffast-math"
#endif
#if defined(__i386__) && !defined(__SSE2_MATH__)
#  error "swashm needs SSE2 floating point on i686: -msse2 -mfpmath=sse"
#endif

#if defined(__clang__)
#  pragma float_control(push)
#  pragma clang fp contract(off)      // ignored under -ffp-contract=fast!
#else
#  pragma GCC push_options
#  pragma GCC optimize("fp-contract=off")
#endif

#pragma push_macro("assert")
#pragma push_macro("countof")
#undef assert
#undef countof
#define assert(c)  while (!(c)) __builtin_unreachable()
#define countof(a) (iz)(sizeof(a) / sizeof(*(a)))

#ifndef SWASHM_HOSTBASE
template<typename T> void *operator new(decltype(sizeof(0)), T *p) noexcept { return p; }
#endif

#include "base.cpp"
#include "internal.h"
#include "types.cpp"
#include "decode.cpp"
#include "valid.cpp"
#include "valid_simd.cpp"
#include "xlat.cpp"
#include "xlat_simd.cpp"
#include "numeric.cpp"
#include "simd.cpp"
#include "interp.cpp"
#include "store.cpp"
#include "instance.cpp"
#include "api.cpp"

#undef countof
#undef assert
#pragma pop_macro("countof")
#pragma pop_macro("assert")
#if defined(__clang__)
#  pragma float_control(pop)
#else
#  pragma GCC pop_options
#endif
```

Why each piece:

- **Internals live in `namespace swashm`.** The host's own `Arena`, `Str`
  and `alloc` never collide with swashm's. That is required anyway,
  because swashm's allocator must never terminate the process (§3.2),
  unlike the base block's `os_oom()`.
- **The placement `operator new` template must be global.** A first
  experiment put it inside a namespace and failed with "'operator new'
  cannot be declared inside a namespace" **[verified]**. It is the only
  global definition, so it is the only thing `SWASHM_HOSTBASE` skips. That
  is the base-block guard from the style guide.
- **`push_macro`/`pop_macro`.** swashm's `assert` means "unreachable".
  Leaked into a host's later code, it would silently change the meaning of
  every `assert` there. A host that included `<assert.h>` first gets its
  own macro back.
- **The FP pragmas** keep unity inclusion correct when the host compiles
  without `-ffp-contract=off`. The clang caveat is tested (§9.1).

### 1.3 CMake

```cmake
cmake_minimum_required(VERSION 3.16...3.31)
project(swashm VERSION 0.1 LANGUAGES CXX)

if(NOT DEFINED PROJECT_IS_TOP_LEVEL)          # before CMake 3.21
    if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
        set(PROJECT_IS_TOP_LEVEL ON)
    else()
        set(PROJECT_IS_TOP_LEVEL OFF)
    endif()
endif()
option(SWASHM_TESTS "Build swashm tests, fuzzers and benchmarks" ${PROJECT_IS_TOP_LEVEL})
set(SWASHM_SANITIZE "" CACHE STRING "Sanitizers for swashm's own test builds, e.g. address;undefined")

add_library(swashm STATIC src/swashm.cpp)
add_library(swashm::swashm ALIAS swashm)
target_include_directories(swashm PUBLIC
    $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>)
target_compile_features(swashm PRIVATE cxx_std_20)   # PRIVATE: the header is C
target_compile_options(swashm PRIVATE
    -fno-exceptions -fno-rtti -fno-threadsafe-statics
    -fno-asynchronous-unwind-tables
    -ffp-contract=off -fno-math-errno
    -Wall -Wextra -Wconversion -Wno-sign-conversion -Wdouble-promotion)
if(CMAKE_SIZEOF_VOID_P EQUAL 4 AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(i.86|x86|x86_64|AMD64)$")
    target_compile_options(swashm PRIVATE -msse2 -mfpmath=sse)
endif()

if(SWASHM_TESTS)
    enable_testing()                  # never include(CTest): it pollutes parents
    add_subdirectory(tests)
    add_subdirectory(fuzz)
    add_subdirectory(bench)
endif()
if(PROJECT_IS_TOP_LEVEL)
    install(TARGETS swashm ARCHIVE)
    install(FILES include/swashm.h TYPE INCLUDE)
endif()
```

The library is `STATIC` explicitly, so a consumer's `BUILD_SHARED_LIBS=ON`
cannot turn it into a DLL that exports nothing. Shared builds can come
later as an option that defines `SWASHM_API` as a visibility or dllexport
attribute. Every flag is `PRIVATE`: no flag leaks into the consumer, and no
`CMAKE_*` variable is set globally. Consumers that link swashm into a
shared object turn on `CMAKE_POSITION_INDEPENDENT_CODE` themselves.

A FetchContent consumer:

```cmake
include(FetchContent)
FetchContent_Declare(swashm GIT_REPOSITORY <repository URL> GIT_TAG v1.0.0)
FetchContent_MakeAvailable(swashm)
target_link_libraries(app PRIVATE swashm::swashm)
```

### 1.4 Consumers in C, C++, unity builds and without CMake

**Pure C.** A scratch experiment (Appendix A) built a stand-in library in
the house style and pulled it into a `project(app LANGUAGES C)` consumer
with FetchContent. The stand-in had a computed-goto loop, the placement new
template, `extern "C"` entry points, and the flags above. **[verified]**
with CMake 4.5.1, Homebrew clang 23.1.6 and Ninja:

- CMake links a C-only project with the C driver
  (`clang main.c.o -o app libmini.a`), and `otool -L app` shows only
  `libSystem`: no C++ runtime.
- `nm -u` on the stand-in's object listed *no* undefined symbols.
- If the consumer project enables C++ (`LANGUAGES C CXX`), CMake links with
  `clang++`, and the binary records an unused `libc++.1.dylib`. Setting
  `LINKER_LANGUAGE C` on the library changes nothing. Setting it on the
  consumer's target makes CMake append `-lc++` explicitly.

That last behaviour is CMake's, not swashm's. It is harmless, since such a
consumer uses C++ anyway, and a consumer that wants to avoid it adds the
link option `-nostdlib++`: swashm needs nothing from the C++ runtime, as
ssg's link check shows for that style. The test `tests/cconsumer/` (§9.3)
reproduces the C-only case and checks the `NEEDED` (ELF) or `LC_LOAD_DYLIB`
(Mach-O) entries.

**Without CMake**:

```
c++ -std=c++20 -O2 -fno-exceptions -fno-rtti -fno-threadsafe-statics \
    -fno-asynchronous-unwind-tables -ffp-contract=off -fno-math-errno \
    -c swashm/src/swashm.cpp
cc -o app app.c swashm.o
```

**Inside a host's C++ unity build:**

```cpp
#define SWASHM_API static
#include "swashm/include/swashm.h"
#include "swashm/src/swashm.cpp"
```

Every API function then has internal linkage, so unused parts are dropped.
The host's flags apply. The pragmas cover FP contraction (except clang with
an explicit `-ffp-contract=fast`). Without `-fno-math-errno`, `sqrt` falls
back to the software routine (§7.10), which is correct but slow; the build
documentation says so. A C host cannot do this, because `swashm.cpp` is
C++.

### 1.5 Windows, mingw, 32-bit and big-endian

- **mingw-w64 (w64devkit GCC 16).** The library builds unchanged. A normal
  link gets `memcpy` and friends from the CRT. CRT-free consumers
  (`-nostdlib`) supply them (w64devkit's `-lmemory`) and link `-lgcc`,
  which provides `___chkstk_ms` (frames over 4 KiB, likely in `run()` at
  `-O0`) and, on i686, the 64-bit division helpers. `cmake/mingw-w64.cmake`
  is ssg's cross toolchain file. MSVC is out: it has no computed goto and
  no vector extensions.
- **i686.** SSE2 math is required (`#error` otherwise), and CMake adds
  `-msse2 -mfpmath=sse` itself. Clang targeting `i686-linux-gnu` defines
  `__SSE2_MATH__` by default, while GCC needs both flags **[verified]**.
- **32-bit in general.** `iz` is 32 bits, so every u64 from Wasm (memory
  sizes, addresses, lengths) is range-checked before it becomes an `iz`
  (§3.3). The default memory cap is 1 GiB on 32-bit hosts.
- **Big-endian.** Slots hold integers, and only memory and v128 values are
  little-endian byte images, so the only byte swaps are in loads, stores
  and v128 lane access (IN §3.16, SIMD). ppc32 (GCC cross plus QEMU on
  rat.local) is a gate for M2, M3 and every 3.0 milestone (§12).

### 1.6 The allowed-symbols check

`tests/symcheck.cmake` runs `${CMAKE_NM} -u` on the archive and fails on any
undefined symbol outside this pattern:

```
^_?_?(memcpy|memmove|memset|_GLOBAL_OFFSET_TABLE_|_?_chkstk_ms|
      __(u?div|u?mod|ashl|ashr|lshr|mul|neg|u?cmp)[sdt]i3|
      __(fix|fixuns)(sf|df)(si|di)|__float(un)?(si|di)(sf|df)|
      __(popcount|clz|ctz|bswap)[sd]i2)$
```

The pattern is written here over several lines and joined in the file. It
runs as a CTest on every host of the matrix. The list was measured
**[verified]** by compiling a representative TU for aarch64, i686 Linux and
mingw, ppc32 and x86-64 mingw at `-O0` and `-O2`. It catches `sqrt`,
`fmod`, `__cxa_*`, `operator delete` and `__stack_chk_fail` sneaking in.
The last of these appears if a distribution's default
`-fstack-protector` applies; the flags add `-fno-stack-protector` only if
the check fails on such a host.

### 1.7 Rejected

- **A single-file header library (`#define SWASHM_IMPLEMENTATION`).** The
  implementation is C++20 but the header must stay C, so a C host could
  not compile it. Unity inclusion gives C++ hosts the same convenience.
- **Several translation units.** Slower full builds, and helpers would lose
  internal linkage and inlining. The house style uses one TU per artifact.
- **Shared library by default.** It needs export macros, a stable ABI, and
  `-fPIC` everywhere. The library is static and built from source by the
  consumer, so source compatibility is what counts (§2.4).
- **`include(CTest)` or gating on `BUILD_TESTING`.** Either way a parent
  project would get swashm's tests and dashboard targets (TE §6).


## 2. The public header

### 2.1 Conventions

- **Names.**
  - Functions are `swashm_` plus lowercase run-together words, the way the
    house style prefixes platform functions (`os_write`). Example:
    `swashm_newhostfunc`.
  - Types are `Swashm` plus capitalized words: `SwashmFuncType`.
  - Constants are `SWASHM_` enumerators, never `#define`.
  - The one function-like macro is lowercase: `swashm_str("env")`.
- **Ownership is explicit in the signatures.**
  - A `SwashmArena *` parameter allocates from its front and advances it,
    and leaves it unchanged on failure.
  - A `SwashmArena` passed by value is scratch space for the duration of
    the call.
  - A store takes a whole region and keeps every runtime object in it.
- **Results come back in structs**, with status 0 meaning success.
  - Functions returning a handle return null on failure.
  - Functions returning an index or size return -1 on failure.
  - Hosts must treat unknown status codes like `SWASHM_TRAP`.
- **No `const`, following the house style.** Inputs swashm never writes to
  are documented as read-only instead. Adding `const` to pointer parameters
  later is source compatible for C and C++ callers. **Flag:** C++ hosts
  holding `const` data pay a cast until then; `swashm_str` already casts.
- **Threads.** A store is single-threaded; distinct stores may run on
  distinct threads. Modules may be shared across threads. Only
  `swashm_interrupt` may be called from another thread.

### 2.2 Draft `include/swashm.h`

```c
// swashm.h: WebAssembly interpreter, C interface
//
// The implementation is src/swashm.cpp (C++20, GCC 12+ or Clang 17+). This
// header is C99 and C++ and needs only <stddef.h> and <stdint.h>. swashm has
// no global state, performs no I/O, and allocates only from memory the host
// passes in: arenas, and optionally a linear-memory allocator.
//
// Values cross this interface as bits: f32 as uint32_t, f64 as uint64_t,
// v128 as 16 bytes in Wasm's little-endian order. Sizes, addresses and table
// indexes are 64-bit everywhere (memory64, table64).
//
// This is free and unencumbered software released into the public domain.
#ifndef SWASHM_H
#define SWASHM_H

#include <stddef.h>
#include <stdint.h>

// Storage class of every function below. Define as "static" to compile
// src/swashm.cpp into the host's own unity translation unit.
#ifndef SWASHM_API
#  define SWASHM_API
#endif

#ifdef __cplusplus
extern "C" {
#endif


// Memory and strings

// Host memory [beg, end). Through a pointer, swashm allocates from the
// front and advances beg, leaving it unchanged on failure. By value, it is
// scratch space used only during the call.
typedef struct {
    char *beg;
    char *end;
} SwashmArena;

// A counted string, not necessarily NUL-terminated. Wasm names may hold
// any bytes, NUL included. Strings from swashm are never modified while
// valid; their lifetime is stated where they are returned.
typedef struct {
    char     *data;
    ptrdiff_t len;
} SwashmStr;

// A SwashmStr from a string literal.
#ifdef __cplusplus
#  define swashm_str(s) SwashmStr{(char *)(s), (ptrdiff_t)sizeof(s)-1}
#else
#  define swashm_str(s) (SwashmStr){(char *)(s), (ptrdiff_t)sizeof(s)-1}
#endif

enum {
    SWASHM_VERSION = 0x000100,  // major<<16 | minor<<8 | patch
};


// Handles

typedef struct SwashmModule   SwashmModule;    // decoded, validated, translated; immutable
typedef struct SwashmStore    SwashmStore;     // owns instances and all runtime state
typedef struct SwashmInstance SwashmInstance;  // an instantiated module
typedef struct SwashmFunc     SwashmFunc;      // a Wasm or host function
typedef struct SwashmTable    SwashmTable;     // a table of references
typedef struct SwashmMemory   SwashmMemory;    // a linear memory
typedef struct SwashmGlobal   SwashmGlobal;    // a global variable (shared cell)
typedef struct SwashmTag      SwashmTag;       // an exception tag (3.0)
typedef struct SwashmExn      SwashmExn;       // an exception (3.0)
typedef struct SwashmFuncType SwashmFuncType;  // a function type, module- or store-owned
typedef struct SwashmLinker   SwashmLinker;    // a (module, name) to extern table
typedef struct SwashmCall     SwashmCall;      // a host function's call, below


// Status

// Outcome of an operation. Later versions may add codes: treat unknown
// ones like SWASHM_TRAP.
enum {
    SWASHM_OK,           // success
    SWASHM_TRAP,         // trapped: SwashmResult.trap says which
    SWASHM_EXHAUSTED,    // "call stack exhausted", or "out of memory" while executing
    SWASHM_OUTOFFUEL,    // fuel ran out before the next region; see SwashmResult.need
    SWASHM_INTERRUPTED,  // stopped by swashm_interrupt
    SWASHM_YIELDED,      // a host function asked to suspend
    SWASHM_EXCEPTION,    // an exception escaped to the host (3.0): swashm_exception
    SWASHM_LINKERR,      // instantiation: import missing or of an incompatible type
    SWASHM_OOM,          // the store's memory cannot hold a new object
    SWASHM_BADCALL,      // API misuse: arity, value kinds, store state, foreign handle
};

// Trap codes and the message reported with each (the reference
// interpreter's wording).
enum {
    SWASHM_TRAP_NONE,
    SWASHM_TRAP_UNREACHABLE,    // "unreachable"
    SWASHM_TRAP_MEMORY,         // "out of bounds memory access"
    SWASHM_TRAP_TABLE,          // "out of bounds table access"
    SWASHM_TRAP_DIVZERO,        // "integer divide by zero"
    SWASHM_TRAP_OVERFLOW,       // "integer overflow"
    SWASHM_TRAP_CONVERSION,     // "invalid conversion to integer"
    SWASHM_TRAP_UNDEFINED,      // "undefined element"
    SWASHM_TRAP_UNINITIALIZED,  // "uninitialized element"
    SWASHM_TRAP_SIGNATURE,      // "indirect call type mismatch"
    SWASHM_TRAP_NULLFUNC,       // "null function reference" (3.0)
    SWASHM_TRAP_NULLREF,        // "null reference" (3.0)
    SWASHM_TRAP_NULLEXN,        // "null exception reference" (3.0)
    SWASHM_TRAP_HOST,           // a host function called swashm_trap
};

// Result of swashm_instantiate, swashm_call and swashm_resume.
typedef struct {
    int32_t         status;     // SWASHM_OK or what stopped execution
    int32_t         trap;       // SWASHM_TRAP_* when status is SWASHM_TRAP
    int32_t         resumable;  // nonzero: swashm_resume continues this execution
    int32_t         import;     // SWASHM_LINKERR: index of the offending import, else -1
    int64_t         need;       // SWASHM_OUTOFFUEL: fuel the next step needs
    SwashmStr       message;    // never null, NUL-terminated; valid until the next call into the store
    SwashmInstance *instance;   // swashm_instantiate: the instance (see there), else null
} SwashmResult;


// Types

// A value type. Numeric, vector and abstract reference types are their
// binary encodings, and SWASHM_NONNULL turns an abstract reference type
// non-nullable: (ref func) is SWASHM_FUNCREF|SWASHM_NONNULL. A concrete
// reference type (3.0) comes from swashm_reftype.
typedef uintptr_t SwashmType;

enum {
    SWASHM_I32       = 0x7f,
    SWASHM_I64       = 0x7e,
    SWASHM_F32       = 0x7d,
    SWASHM_F64       = 0x7c,
    SWASHM_V128      = 0x7b,
    SWASHM_FUNCREF   = 0x70,   // (ref null func)
    SWASHM_EXTERNREF = 0x6f,   // (ref null extern)
    SWASHM_EXNREF    = 0x69,   // (ref null exn), 3.0
    SWASHM_NOFUNC    = 0x73,   // (ref null nofunc), 3.0
    SWASHM_NOEXTERN  = 0x72,   // (ref null noextern), 3.0
    SWASHM_NOEXN     = 0x74,   // (ref null noexn), 3.0
    SWASHM_NONNULL   = 0x100,  // flag for the abstract reference types above
};

// Number of parameters or results of a function type.
SWASHM_API int32_t swashm_paramcount(SwashmFuncType *);
SWASHM_API int32_t swashm_resultcount(SwashmFuncType *);

// The type of parameter or result i (0 <= i < count).
SWASHM_API SwashmType swashm_param(SwashmFuncType *, int32_t i);
SWASHM_API SwashmType swashm_result(SwashmFuncType *, int32_t i);

// The concrete reference type (ref null? $t), 3.0.
SWASHM_API SwashmType swashm_reftype(SwashmFuncType *t, int32_t nullable);

// The heap type of a concrete reference type, or null for any other type.
SWASHM_API SwashmFuncType *swashm_typeref(SwashmType);


// Values

// A v128: bytes[i] is byte i of the little-endian image, so lane k of an
// i32x4 is bytes[4k] (least significant) through bytes[4k+3].
typedef struct {
    uint8_t bytes[16];
} SwashmV128;

// An untagged value; its type comes from context.
typedef union {
    uint32_t    i32;    // i32, or the bits of an f32
    uint64_t    i64;    // i64, or the bits of an f64
    SwashmV128  v128;
    SwashmFunc *func;   // funcref; a null pointer is ref.null
    uint64_t    ext;    // externref host payload; 0 is ref.null, others below 2^62
    SwashmExn  *exn;    // exnref (3.0); a null pointer is ref.null
} SwashmValue;

// A tagged value. kind is SWASHM_I32, SWASHM_I64, SWASHM_F32, SWASHM_F64,
// SWASHM_V128, or the top type of a reference: SWASHM_FUNCREF,
// SWASHM_EXTERNREF or SWASHM_EXNREF.
typedef struct {
    int32_t     kind;
    SwashmValue of;
} SwashmVal;


// Externals

enum {
    SWASHM_EXTERN_NONE,    // nothing: an unresolved import, a missing export
    SWASHM_EXTERN_FUNC,
    SWASHM_EXTERN_TABLE,
    SWASHM_EXTERN_MEMORY,
    SWASHM_EXTERN_GLOBAL,
    SWASHM_EXTERN_TAG,     // 3.0
};

// A reference to a store object of any kind.
typedef struct {
    int32_t kind;              // SWASHM_EXTERN_*
    union {
        void         *any;
        SwashmFunc   *func;
        SwashmTable  *table;
        SwashmMemory *memory;
        SwashmGlobal *global;
        SwashmTag    *tag;
    } of;
} SwashmExtern;

// SwashmExternType flags.
enum {
    SWASHM_HASMAX  = 1 << 0,   // the limits have a maximum
    SWASHM_ADDR64  = 1 << 1,   // i64 addresses or indexes (memory64, table64)
    SWASHM_MUTABLE = 1 << 2,   // the global is mutable
};

// The type of an import, an export or a store object.
typedef struct {
    int32_t         kind;      // SWASHM_EXTERN_*
    int32_t         flags;     // SWASHM_HASMAX, SWASHM_ADDR64, SWASHM_MUTABLE
    SwashmType      type;      // global: value type; table: element type
    SwashmFuncType *functype;  // function or tag: signature
    uint64_t        min;       // table: elements; memory: 64 KiB pages
    uint64_t        max;       // with SWASHM_HASMAX
} SwashmExternType;


// Loading

// Features. Wasm 2.0 without SIMD is always on.
enum {
    SWASHM_F_SIMD        = 1 << 0,   // 2.0 fixed-width SIMD
    SWASHM_F_TAILCALL    = 1 << 1,   // 3.0 tail calls
    SWASHM_F_EXTCONST    = 1 << 2,   // 3.0 extended constant expressions
    SWASHM_F_MULTIMEMORY = 1 << 3,   // 3.0 multiple memories
    SWASHM_F_MEMORY64    = 1 << 4,   // 3.0 memory64 and table64
    SWASHM_F_RELAXEDSIMD = 1 << 5,   // 3.0 relaxed SIMD, deterministic choices
    SWASHM_F_FUNCREFS    = 1 << 6,   // 3.0 typed function references
    SWASHM_F_EXCEPTIONS  = 1 << 7,   // 3.0 exception handling
    SWASHM_F_GC          = 1 << 8,   // 3.0 garbage collection, reserved
    SWASHM_F_WASM20      = 0x001,
    SWASHM_F_WASM30      = 0x1ff,
};

// Load flags.
enum {
    SWASHM_LOAD_BORROW   = 1 << 0,  // module may point into the input: keep it alive, unchanged
    SWASHM_LOAD_CANONNAN = 1 << 1,  // canonicalize NaN results (deterministic profile)
    SWASHM_LOAD_NAMES    = 1 << 2,  // keep function names from the "name" section
    SWASHM_LOAD_CUSTOM   = 1 << 3,  // keep custom sections for swashm_custom
};

// Load configuration; a null pointer or zero fields mean the defaults.
typedef struct {
    uint32_t features;   // allowed SWASHM_F_* bits; 0 means all implemented
    uint32_t flags;      // SWASHM_LOAD_*
} SwashmLoadConfig;

// Load status.
enum {
    SWASHM_LOAD_OK,
    SWASHM_LOAD_MALFORMED,  // not a well-formed binary, e.g. "unexpected end"
    SWASHM_LOAD_INVALID,    // well formed, not valid, e.g. "type mismatch"
    SWASHM_LOAD_LIMIT,      // beyond an implementation limit, e.g. "frame too large"
    SWASHM_LOAD_OOM,        // perm or scratch ran out: "out of memory (perm)"
};

// Result of swashm_load.
typedef struct {
    SwashmModule *module;   // null unless status is SWASHM_LOAD_OK
    int32_t       status;   // SWASHM_LOAD_*
    int32_t       func;     // function index of an error in a body, else -1
    int64_t       offset;   // byte offset of the error in the input
    SwashmStr     message;  // static, NUL-terminated; empty on success
} SwashmLoad;

// Decode, validate and translate a binary module. The module and its code
// come from perm; scratch holds temporaries. On failure perm is unchanged.
// wasm is read-only. Without SWASHM_LOAD_BORROW the module keeps no pointer
// into wasm. The module may be instantiated in any number of stores, on any
// threads, while perm lives.
SWASHM_API SwashmLoad swashm_load(SwashmArena *perm, SwashmArena scratch,
                                  uint8_t *wasm, ptrdiff_t len, SwashmLoadConfig *);

// The SWASHM_F_* features this build implements.
SWASHM_API uint32_t swashm_features(void);

// An import or export, as declared by the module.
typedef struct {
    SwashmStr        module;   // import module name; empty for an export
    SwashmStr        name;     // import or export name
    SwashmExternType type;     // module-owned function types
} SwashmPort;

// Imports, in order. index is 0 <= index < swashm_importcount.
SWASHM_API int32_t    swashm_importcount(SwashmModule *);
SWASHM_API SwashmPort swashm_import(SwashmModule *, int32_t index);

// Exports, in order, and the position of an export by name (-1 if none).
SWASHM_API int32_t    swashm_exportcount(SwashmModule *);
SWASHM_API SwashmPort swashm_exportinfo(SwashmModule *, int32_t index);
SWASHM_API int32_t    swashm_exportindex(SwashmModule *, SwashmStr name);

// Contents of the nth custom section with this name, if loaded with
// SWASHM_LOAD_CUSTOM; empty otherwise. Valid as long as the module.
SWASHM_API SwashmStr swashm_custom(SwashmModule *, SwashmStr name, int32_t nth);


// Stores

// Linear-memory allocator, modeled on lua_Alloc. Return a block whose first
// min(oldsize, newsize) bytes equal those at ptr and whose bytes from oldsize
// to newsize read as zero, or null to refuse (memory.grow then yields -1).
// newsize == 0 frees ptr and returns null. Returning ptr itself keeps the
// memory at a fixed address: commit pages inside a reservation, for example.
typedef void *(*SwashmAlloc)(void *ctx, void *ptr, int64_t oldsize, int64_t newsize);

// Store configuration; a null pointer or zero fields mean the defaults.
typedef struct {
    int64_t     stack;     // value stack bytes; default 1 MiB
    int32_t     frames;    // nested Wasm calls; default 16384
    int32_t     reentry;   // nested host-to-Wasm calls; default 32
    int64_t     memory;    // bytes per linear memory; default 4 GiB (1 GiB on 32-bit hosts)
    int64_t     table;     // elements per table; default 10000000
    int64_t     slice;     // fuel units between interrupt checks; default 2^20
    SwashmAlloc alloc;     // linear-memory allocator; default: the store's region
    void       *allocctx;  // first argument of alloc
    void       *user;      // for the host: swashm_storeuser
} SwashmConfig;

// Create a store from all of *arena, leaving *arena empty: its instances,
// memories, tables, stacks and canonical types live in that region until
// the host reuses it. Null if the region cannot hold the configured stacks.
SWASHM_API SwashmStore *swashm_newstore(SwashmArena *, SwashmConfig *);

// Free the memories obtained from SwashmConfig.alloc. Unnecessary without
// an allocator. The store is unusable afterwards.
SWASHM_API void swashm_release(SwashmStore *);

// SwashmConfig.user.
SWASHM_API void *swashm_storeuser(SwashmStore *);


// Fuel

// Fuel bounds execution. Each Wasm instruction costs 1, except block, loop,
// else, end, nop and try_table, which are free. On top of that, memory and
// table bulk operations cost 1 per 64 bytes or per 8 elements, memory.grow
// 1024 per page, and function entry 1 per 8 slots of locals. Each straight-
// line region is paid for before it starts, so stopping is deterministic:
// the same module, inputs and fuel stop at the same instruction on every
// host. A completed call costs exactly its count. The default is INT64_MAX.
SWASHM_API void    swashm_setfuel(SwashmStore *, int64_t fuel);
SWASHM_API int64_t swashm_fuel(SwashmStore *);   // remaining

// Stop execution within SwashmConfig.slice fuel units, with status
// SWASHM_INTERRUPTED. The only function that may be called from another
// thread, at any time.
SWASHM_API void swashm_interrupt(SwashmStore *);


// Host objects

// A function type owned by the store, for host functions and tags. Equal
// types give equal pointers. Null if out of memory or a type is invalid.
SWASHM_API SwashmFuncType *swashm_newfunctype(SwashmStore *,
                                              SwashmType *params, int32_t nparams,
                                              SwashmType *results, int32_t nresults);

// A call to a host function.
struct SwashmCall {
    SwashmStore    *store;
    SwashmInstance *caller;    // instance whose code called; null if called by swashm_call
    SwashmFunc     *func;      // the host function itself
    void           *user;      // the pointer given to swashm_newhostfunc
    SwashmValue    *args;      // nargs parameters, typed by the function type
    SwashmValue    *results;   // nresults results to fill in
    int32_t         nargs;
    int32_t         nresults;
    int32_t         resumed;   // nonzero when called again after a suspension here
};

// A host function. Write the results and return SWASHM_OK, or return one of:
//   swashm_trap(call, msg)  trap with a message;
//   swashm_throw(call, e)   throw a Wasm exception (3.0);
//   SWASHM_YIELDED          suspend before this call completes;
//   SWASHM_OUTOFFUEL        the same, after swashm_charge failed;
//   a nested call's status  propagate a trap, exhaustion or exception.
// After a suspension, swashm_resume calls the function again with resumed
// set. Never longjmp or throw a C++ exception out of a host function.
typedef int32_t (*SwashmHostFunc)(SwashmCall *);

// A host function of the given type: store-owned or from a module. Null if
// out of memory.
SWASHM_API SwashmFunc *swashm_newhostfunc(SwashmStore *, SwashmFuncType *,
                                          SwashmHostFunc, void *user);

// Record a trap message (up to 255 bytes are kept) and return SWASHM_TRAP.
SWASHM_API int32_t swashm_trap(SwashmCall *, SwashmStr message);

// Charge fuel for host work. Returns SWASHM_OK, or SWASHM_OUTOFFUEL without
// charging; the host function should then return SWASHM_OUTOFFUEL.
SWASHM_API int32_t swashm_charge(SwashmCall *, int64_t fuel);

// Host-created memory, table, global and tag, of the given type. min is
// the initial size; init fills a table or initializes a global. Null if out
// of memory or if the type or value is invalid.
SWASHM_API SwashmMemory *swashm_newmemory(SwashmStore *, SwashmExternType *);
SWASHM_API SwashmTable  *swashm_newtable(SwashmStore *, SwashmExternType *, SwashmVal init);
SWASHM_API SwashmGlobal *swashm_newglobal(SwashmStore *, SwashmExternType *, SwashmVal init);
SWASHM_API SwashmTag    *swashm_newtag(SwashmStore *, SwashmFuncType *);


// Instantiation and linking

// Instantiate a module. imports[i] satisfies import i; nimports must equal
// swashm_importcount. On SWASHM_OK, .instance is the new instance.
// An import of kind SWASHM_EXTERN_NONE gives SWASHM_LINKERR "unknown
// import", a mismatched one "incompatible import type". Either one sets
// .import and changes nothing, and so does SWASHM_OOM. A trap in an
// element or data segment or in the start function gives SWASHM_TRAP and a
// null .instance. Writes to imported memories and tables persist, and
// functions placed in shared tables stay callable. If the start function
// runs out of fuel, is interrupted or yields, .instance is set and the
// result is resumable: finish with swashm_resume before using the instance.
SWASHM_API SwashmResult swashm_instantiate(SwashmStore *, SwashmModule *,
                                           SwashmExtern *imports, int32_t nimports);

// A linker resolves imports by name. Its memory comes from the arenas given
// to these functions. Externs from different stores may be defined, but
// instantiation rejects foreign ones (SWASHM_LINKERR).
SWASHM_API SwashmLinker *swashm_newlinker(SwashmArena *perm);

// Define (module, name), replacing an earlier definition. SWASHM_OK or
// SWASHM_OOM. The names are copied.
SWASHM_API int32_t swashm_define(SwashmLinker *, SwashmArena *perm,
                                 SwashmStr module, SwashmStr name, SwashmExtern);

// Define every export of an instance under one module name (wast's "register").
SWASHM_API int32_t swashm_defineinstance(SwashmLinker *, SwashmArena *perm,
                                         SwashmStr module, SwashmInstance *);

// Fill imports[0..nimports) for a module by name. SWASHM_LINKERR "unknown
// import" sets .import to the first unresolved import. Types are checked
// later, by swashm_instantiate.
SWASHM_API SwashmResult swashm_resolve(SwashmLinker *, SwashmModule *,
                                       SwashmExtern *imports, int32_t nimports);


// Instances and objects

// Export by name, by position in the export section, or any item by index
// space (kind is SWASHM_EXTERN_*). Kind SWASHM_EXTERN_NONE if absent.
SWASHM_API SwashmExtern swashm_export(SwashmInstance *, SwashmStr name);
SWASHM_API SwashmExtern swashm_exportat(SwashmInstance *, int32_t index);
SWASHM_API SwashmExtern swashm_byindex(SwashmInstance *, int32_t kind, int32_t index);

// The module an instance was created from.
SWASHM_API SwashmModule *swashm_module(SwashmInstance *);

// Current type of an extern: memories and tables report their current size
// as min, which is what import matching uses.
SWASHM_API SwashmExternType swashm_externtype(SwashmExtern);

// A function's type, owned by its store.
SWASHM_API SwashmFuncType *swashm_functype(SwashmFunc *);

// Memory index of an instance, typically call->caller; null if none.
SWASHM_API SwashmMemory *swashm_memory(SwashmInstance *, int32_t index);

// Current size in bytes.
SWASHM_API uint64_t swashm_memsize(SwashmMemory *);

// Pointer to len bytes at addr, or null if any of them is out of bounds.
// Valid until Wasm runs in this store again or the memory grows, unless
// SwashmConfig.alloc keeps addresses fixed; always valid until the current
// host function returns, if it makes no nested call.
SWASHM_API uint8_t *swashm_memptr(SwashmMemory *, uint64_t addr, uint64_t len);

// Grow by pages; returns the old size in pages, or -1.
SWASHM_API int64_t swashm_memgrow(SwashmMemory *, uint64_t pages);

// Read a global; write a mutable one (SWASHM_BADCALL if immutable or mistyped).
SWASHM_API SwashmVal swashm_globalget(SwashmGlobal *);
SWASHM_API int32_t   swashm_globalset(SwashmGlobal *, SwashmVal);

// Table size, element access (SWASHM_BADCALL out of range or mistyped), and
// growth (old size, or -1).
SWASHM_API uint64_t swashm_tablesize(SwashmTable *);
SWASHM_API int32_t  swashm_tableget(SwashmTable *, uint64_t index, SwashmVal *out);
SWASHM_API int32_t  swashm_tableset(SwashmTable *, uint64_t index, SwashmVal);
SWASHM_API int64_t  swashm_tablegrow(SwashmTable *, uint64_t delta, SwashmVal init);


// Execution

// Call f. args must match its parameters and nresults its results, else
// SWASHM_BADCALL (checked: count, kinds, null and concrete reference types,
// owning store). Results are written only on SWASHM_OK. Reentrant: a host
// function may call into its own store, up to SwashmConfig.reentry levels.
SWASHM_API SwashmResult swashm_call(SwashmStore *, SwashmFunc *f,
                                    SwashmVal *args, int32_t nargs,
                                    SwashmVal *results, int32_t nresults);

// Continue a suspended execution: a resumable SWASHM_OUTOFFUEL,
// SWASHM_INTERRUPTED or SWASHM_YIELDED. results receive the results of the
// original swashm_call (none for a start function). A store holds at most
// one suspended execution; meanwhile swashm_call returns SWASHM_BADCALL.
SWASHM_API SwashmResult swashm_resume(SwashmStore *, SwashmVal *results, int32_t nresults);

// Discard the suspended execution. Its effects so far persist.
SWASHM_API void swashm_abandon(SwashmStore *);


// Exceptions (3.0)

// A new exception with a payload typed by the tag's parameters. Null if out
// of memory. Host-held exceptions are valid until Wasm next runs in the
// store; pass them on (throw, call argument, global) or copy them out.
SWASHM_API SwashmExn *swashm_newexn(SwashmStore *, SwashmTag *, SwashmValue *args);

// Throw from a host function: returns SWASHM_EXCEPTION.
SWASHM_API int32_t swashm_throw(SwashmCall *, SwashmExn *);

// The exception after a SWASHM_EXCEPTION status, its tag and its payload.
SWASHM_API SwashmExn   *swashm_exception(SwashmStore *);
SWASHM_API SwashmTag   *swashm_exntag(SwashmExn *);
SWASHM_API SwashmValue *swashm_exnargs(SwashmExn *);


// Diagnostics

// One frame of a backtrace.
typedef struct {
    SwashmInstance *instance;  // null for a host function
    int32_t         func;      // function index in the instance's module
    int64_t         offset;    // byte offset of the instruction in the binary
    SwashmStr       name;      // function name with SWASHM_LOAD_NAMES, else empty
} SwashmFrame;

// Innermost-first frames of the last stop: trap, exhaustion, escaped
// exception, or the current suspension. Copies up to max frames and returns
// the number copied. A trap keeps the innermost 32 frames.
SWASHM_API int32_t swashm_backtrace(SwashmStore *, SwashmFrame *frames, int32_t max);

#ifdef __cplusplus
}
#endif
#endif
```

That is the whole surface: about 60 functions. The rest of this section
shows it in use and explains the choices behind it.

### 2.3 Usage

A host function that reads a string from the caller's memory:

```c
// env.log(ptr: i32, len: i32): print a UTF-8 string from caller memory.
static int32_t hostlog(SwashmCall *c)
{
    SwashmMemory *m = swashm_memory(c->caller, 0);
    uint32_t      n = c->args[1].i32;
    uint8_t      *p = m ? swashm_memptr(m, c->args[0].i32, n) : 0;
    if (!p) {
        return swashm_trap(c, swashm_str("log: string out of bounds"));
    }
    fwrite(p, 1, n, stdout);   // the host's I/O, not swashm's
    return SWASHM_OK;
}
```

Loading, linking by name, and calling with a fuel budget, resuming between
slices. All memory comes from three host buffers:

```c
static char permmem[1<<26], scratchmem[1<<24], storemem[1<<28];

static int run(uint8_t *wasm, ptrdiff_t len)
{
    SwashmArena perm    = {permmem, permmem + sizeof(permmem)};
    SwashmArena scratch = {scratchmem, scratchmem + sizeof(scratchmem)};
    SwashmArena region  = {storemem, storemem + sizeof(storemem)};

    SwashmLoad ld = swashm_load(&perm, scratch, wasm, len, 0);
    if (!ld.module) {
        fprintf(stderr, "offset %lld: %s\n", (long long)ld.offset, ld.message.data);
        return 1;
    }

    SwashmStore    *store  = swashm_newstore(&region, 0);
    SwashmType      args[] = {SWASHM_I32, SWASHM_I32};
    SwashmFuncType *ft     = swashm_newfunctype(store, args, 2, 0, 0);
    SwashmExtern    log    = {SWASHM_EXTERN_FUNC, {.func = swashm_newhostfunc(store, ft, hostlog, 0)}};

    SwashmLinker *lk = swashm_newlinker(&perm);
    swashm_define(lk, &perm, swashm_str("env"), swashm_str("log"), log);

    SwashmExtern imports[64];
    int32_t      n = swashm_importcount(ld.module);   // assume n <= 64
    SwashmResult r = swashm_resolve(lk, ld.module, imports, n);
    if (r.status == SWASHM_OK) {
        r = swashm_instantiate(store, ld.module, imports, n);
    }
    if (r.status != SWASHM_OK) {
        fprintf(stderr, "instantiate: %s\n", r.message.data);
        return 1;
    }

    SwashmFunc *f      = swashm_export(r.instance, swashm_str("main")).of.func;
    SwashmVal   res[1] = {0};
    swashm_setfuel(store, 1000000);
    r = swashm_call(store, f, 0, 0, res, 1);
    while (r.status==SWASHM_OUTOFFUEL && r.resumable) {
        // ... service other work, then grant another slice (at least r.need)
        swashm_setfuel(store, r.need>1000000 ? r.need : 1000000);
        r = swashm_resume(store, res, 1);
    }
    return r.status==SWASHM_OK ? (int)res[0].of.i32 : 1;
}
```

A reentrant host function, which calls back into an exported Wasm
function. The values pass straight through, and so does the status:

```c
// env.apply(fidx: i32, x: i32) -> i32: call table[fidx](x) via the "table" export.
static int32_t hostapply(SwashmCall *c)
{
    SwashmTable *t = swashm_export(c->caller, swashm_str("table")).of.table;
    SwashmVal    fn;
    if (!t || swashm_tableget(t, c->args[0].i32, &fn) || !fn.of.func) {
        return swashm_trap(c, swashm_str("apply: no such function"));
    }
    SwashmVal    arg = {SWASHM_I32, {.i32 = c->args[1].i32}};
    SwashmVal    ret = {0};
    SwashmResult r   = swashm_call(c->store, fn.of.func, &arg, 1, &ret, 1);
    if (r.status != SWASHM_OK) {
        return r.status;   // trap, exhaustion, exception: propagate as is
    }
    c->results[0].i32 = ret.of.i32;
    return SWASHM_OK;
}
```

### 2.4 How the interface evolves

- **Additive only.** Functions, enumerators, `SWASHM_F_*` bits, status codes
  and trap codes are only ever added.
- **Configs** are zero-initialized structs passed by pointer, and they gain
  fields only at the end. Zero always means "default", so old source keeps
  compiling and keeps its behaviour.
- **Result structs** are returned by value and gain fields only at the end.
  swashm is a static library built from source by the consumer, so source
  compatibility matters and ABI stability does not. `SWASHM_VERSION`
  identifies the interface.
- **`SwashmType` is final now.** Its encoding already covers everything 3.0
  needs without GC:
  - abstract heap types as binary codes;
  - nullability;
  - concrete references, as a pointer to a canonical type plus the
    nullable bit.

  GC adds abstract codes (`0x6e` any, `0x6d` eq, `0x6c` i31, `0x6b` struct,
  `0x6a` array, `0x71` none) and handle types for struct and array types.
  Those handles point to the same canonical records, so the encoding does
  not change.
- **`SwashmValue` stays 16 bytes.** GC adds a member for anyref and its
  subtypes: the same u64 representation the slots use, opaque to the host.
  It also adds an explicit rooting API (`swashm_root`/`swashm_unroot`) for
  references the host holds across executions.
- **The externref payload limit (below 2^62) is reserved now.** GC can then
  give anyref and externref one representation: a pointer for heap
  objects, a tagged i31, or a tagged host payload. The conversions become
  identities, with no allocation (§11).

### 2.5 Rejected

- **wasm-c-api (`wasm.h`).**
  - Its `wasm_*_vec_t` and `wasm_*_delete` ownership model assumes malloc
    and frees.
  - It needs an engine and a store with destructors.
  - `wasm_val_t` carries floats as C floats, which is the x87 hazard.
  - It has no notion of fuel or resumption.

  A compatibility shim could live outside the core later, at the cost of
  needing an allocator.
- **wasm3-style lookup by name with signature strings.** It parses strings
  at run time, and names cannot express tags or concrete reference types.
- **An engine object (wasmtime's `Engine`).** A module here is already
  self-contained and immutable, so an engine would hold nothing.
- **A resolver callback during instantiation.** It is harder to use from C
  and splits error handling across a callback. The positional array plus
  `swashm_resolve` covers both styles.
- **Typed host signatures (thunks or varargs).** One uniform signature with
  value arrays is enough. A host function costs a native call anyway, and
  copying up to 1,000 16-byte values is cheap next to it.
- **Tagged values for host functions.** The types are fixed by the
  signature, so tags would only waste space and time. `swashm_call` keeps
  tags, because there the host builds argument lists dynamically and a
  check catches mistakes.
- **Slot pointers handed to host functions.** That would freeze the slot
  layout (v128 in two slots, references as u64) into the API.
- **`setjmp`/`longjmp` to trap out of host functions.** setjmp is libc, and
  unwinding through C++ host frames is unsafe. Explicit status returns
  work everywhere.
- **Instances without a store.** Shared memories, tables and globals need a
  common owner. Reentrant calls share stacks and fuel. Canonical types need
  one registry.
- **A process-wide type registry.** That is global state.
- **Per-call arena parameters** for instantiation and host objects. Objects
  in different arenas would point at each other with unrelated lifetimes.
  One region per store makes the lifetime rule a single sentence.


## 3. Memory management

### 3.1 Who allocates what

| Phase | Arena | Contents | Lifetime |
|---|---|---|---|
| `swashm_load` | `*perm` | `Module`, types, imports and exports, the export trie, `Code` per function, IR, offset maps, data segments and names (copied unless `BORROW`), kept custom sections | as long as perm; must outlive every instance of the module |
| `swashm_load` | `scratch` | type canonicalization map; per function: operand, control and alias stacks, label patch lists, the IR buffer before its exact copy into perm | the call |
| `swashm_newstore` | the region | `Store`, value stack, frame records, trap and backtrace buffers | the region |
| `swashm_instantiate` | the region | `Instance`, `Func` objects, globals, tables and memories (contents included unless `alloc`), element segment instances, canonical type records on a module's first instantiation in this store | the region |
| `swashm_instantiate` | free end of the region (scratch) | constant expression stack, type registration keys | the call |
| `swashm_new*` (host objects) | the region | the object | the region |
| `swashm_call`, `swashm_resume` | none | arguments and results live on the value stack. Growth (memory, table, exceptions) allocates from the region or `alloc` | — |
| linker | the host's `*perm` | trie nodes, copied names | that arena |

A store owns its region outright. That gives the host two sentences:
"everything about a store lives in the region it was given, until the host
reuses that region" and "a module lives in the perm it was loaded into, and
must outlive the stores that instantiate it". There is no destructor,
except `swashm_release` when the host supplied an allocator.

### 3.2 Out of memory, without longjmp and without null checks everywhere

swashm has two base-block allocators. `tryalloc` returns null and leaves
the arena unchanged, as `alloc` would. The infallible `take` is for space
that was already reserved:

```cpp
// Allocate count zeroed T from a, or return null and leave a unchanged.
template<typename T>
static T *tryalloc(Arena *a, iz count = 1)
{
    iz size = sizeof(T);
    iz pad  = -(uz)a->beg & (alignof(T) - 1);
    if (count > (a->end - a->beg - pad)/size) {
        return 0;
    }
    T *r = (T *)(a->beg + pad);
    a->beg += pad + count*size;
    for (iz i = 0; i < count; i++) {
        new (r+i) T{};
    }
    return r;
}
```

Three tiers keep the checks few:

1. **Upfront reservations from validated counts.** Every vector count in a
   section is at most the bytes remaining in it, else the module is
   malformed. Each section therefore allocates its arrays once, right after
   reading the count: about a dozen `tryalloc` sites in all of `decode.cpp`.
   Instantiation sums every size it will need, padding included:
   - the instance and its arrays;
   - globals and tables;
   - memories' initial bytes;
   - element segment instances;
   - an upper bound on new canonical type records.

   It checks the total once, then allocates with `take`, which cannot fail
   by construction. If the total does not fit, the result is `SWASHM_OOM`
   with nothing changed.
2. **Sticky flags in the hot emitters.** The translator writes IR, operand
   entries and patch records through a few central functions. Each checks
   capacity once. On failure it sets a flag and redirects writes into a
   small reserved sink, so callers never check. The validator's main loop
   tests the flag once per instruction, next to the reader's sticky error,
   and stops the function:

   ```cpp
   static Cell *emit(Xlat *x, iz ncells)
   {
       if (ncells > x->cap - x->len && !growcode(x, ncells)) {
           x->oom = 1;
           x->len = 0;          // keep writing into the reserved sink
       }
       Cell *r = x->code + x->len;
       x->len += ncells;
       return r;
   }
   ```

3. **Explicit checks at the rare remaining sites**, where failure has a
   defined Wasm meaning:
   - `memory.grow` and `table.grow` return -1;
   - an exception allocation reports `SWASHM_EXHAUSTED` "out of memory";
   - host-object constructors return null.

On failure, `swashm_load` restores `*perm` to its value at entry: a failed
load leaks nothing, which matters for fuzzing loops and for the spec
runner, which loads 2,865 rejected binaries in 2.0. The message says which
arena ran out ("out of memory (scratch)"). The fuzzers run with tiny,
random arena sizes to cover these paths (§9.5).

### 3.3 Linear memory

```cpp
struct Memory {                 // SwashmMemory
    u8    *base;
    u64    size;                // bytes, a multiple of 64 KiB
    u64    cap;                 // bytes usable without moving
    u64    max;                 // bytes: min(declared max, store limit)
    b32    addr64;
    Store *store;
};
```

**Default placement: the store region.** Initial pages come from the
region and are zeroed. `memory.grow`, `swashm_memgrow` and import growth go
through one function:

```cpp
// Grow m to n bytes. New bytes read as zero. Returns 0 on refusal.
static b32 growmemory(Store *s, Memory *m, u64 n)
{
    if (n > m->max || n > (u64)maxiz) {
        return 0;
    }
    if (s->conf.alloc) {
        void *p = s->conf.alloc(s->conf.allocctx, m->base, (i64)m->size, (i64)n);
        if (!p) {
            return 0;
        }
        m->base = (u8 *)p;
        m->cap  = m->size = n;
        return 1;
    }
    if (n > m->cap) {
        Arena *a     = &s->arena;
        iz     extra = (iz)(n - m->cap);
        if (m->base+m->cap==(u8 *)a->beg && extra<=a->end-a->beg) {
            a->beg += extra;                     // newest allocation: extend in place
            m->cap  = n;
        } else {
            u64 cap = n>m->cap*2 ? n : m->cap*2; // relocate geometrically,
            cap = cap<m->max ? cap : m->max;     // never past the maximum
            cap = cap<(u64)maxiz ? cap : n;
            u8 *p = tryallocbytes(a, cap, 16);
            if (!p && cap>n) {
                p   = tryallocbytes(a, n, 16);   // no room to double: exact fit
                cap = n;
            }
            if (!p) {
                return 0;
            }
            __builtin_memcpy(p, m->base, m->size);
            m->base = p;
            m->cap  = cap;
        }
    }
    __builtin_memset(m->base+m->size, 0, n-m->size);   // arena bytes may be dirty
    m->size = n;
    return 1;
}
```

Notes on that function:

- **Relocation wastes the old block**, since arenas only grow. With
  doubling, the waste stays below the final capacity, so peak region use is
  at most about 2x the largest memory, plus everything else. The 2.0 suite
  needs 804 pages (53 MB) in one memory (TE §3.6), which fits a 256 MiB
  region with room to spare.
- **Bounds checks always use `size`, never `cap`**, so bytes past the size
  are invisible to Wasm.
- **The base may move**, so the interpreter treats `mem` as a cached value.
  It reloads it:
  - after `memory.grow`;
  - after every call returns (two loads from the current instance's
    memory 0);
  - after every host function;
  - on resume.

  Hosts holding pointers from `swashm_memptr` must reacquire them after any
  Wasm execution. This is spelled out at `swashm_memptr`.

**With the host allocator, the base can stay fixed and pages can be
committed lazily.**

- The callback has `lua_Alloc`'s signature, with signed sizes.
- New bytes must read as zero, because fresh OS pages already do, and
  zeroing them again would touch, and so commit, every page.
- Recipes the documentation will give:
  - POSIX: reserve the store's per-memory cap with
    `mmap(PROT_NONE, MAP_NORESERVE)` when `ptr` is null, `mprotect` on
    growth, return the same base, and `munmap` on size 0.
  - Windows: `VirtualAlloc(MEM_RESERVE)`, then `MEM_COMMIT` of the delta.
  - Simplest: `realloc` plus a `memset` of the tail.

  The spec runner's Windows platform layer uses the reservation recipe, so
  CI exercises this path (§9.2).
- Fuel charges for growth are the same with or without the allocator
  (1024 per page), which keeps fuel deterministic.

**On 32-bit hosts**, sizes stay u64 inside `Memory`. The `n > maxiz` test
refuses growth the host could not address. memory64 bounds checks are
overflow-safe (§6.7), so a 32-bit host simply refuses large memories.

### 3.4 Tables

Tables are arrays of u64 references in the region: `Func *` widened to 64
bits, an externref payload, or 0 for null. They grow geometrically and
relocate, like memories without the allocator option. Handlers reload the
base and size on every access (`inst->tables[k]`), so relocation costs
nothing extra. They are capped by the store's `table` limit, 10,000,000 by
default, the JS API's figure. `table.grow` fails with -1 at the cap or when
`old + n` reaches 2^32 for 32-bit tables (EX).

### 3.5 Execution stacks

- **Value stack**: `conf.stack` bytes of u64 slots, allocated once in
  `swashm_newstore` and never moved, so frames hold raw pointers.
- **Frame records**: `conf.frames` records of `{ret, fp, inst}`, 24 bytes on
  64-bit hosts, allocated once.
- **Host reentry**: each level is one native `run()` frame plus the host's
  own frames, and is capped by `conf.reentry`. Its native stack cost is
  measured by the `-O0` gate in §12.
- **Host call arguments and results** sit on the value stack above the
  caller's frame, as 16-byte `SwashmValue` arrays. They are checked against
  the stack's end like any frame.
- **Exhaustion.** Running past any of the three limits stops execution with
  `SWASHM_EXHAUSTED` "call stack exhausted" (§7.8).

### 3.6 What the host keeps alive

| Object | Must live at least as long as | Notes |
|---|---|---|
| input bytes to `swashm_load` | the call | or the module, with `SWASHM_LOAD_BORROW` |
| load's perm arena (the module) | every store that instantiated it | immutable, shareable across threads |
| store region | every handle from the store | reuse the region to free everything |
| linker's arena | the linker | linker entries hold store handles: use them with the right store |
| `SwashmResult.message` | the next call into the store | static text for built-in traps and errors |
| `swashm_memptr` pointer | the next Wasm execution or growth | longer with a fixed-address allocator |
| `SwashmExn *` held by the host | the next Wasm execution | unless reachable from Wasm (§7.7) |
| user pointers | as long as the host function or store | swashm never dereferences them |

### 3.7 Rejected

- **Reserving each memory's maximum at instantiation** (IN §3.11). Without
  OS reservations, which a library without system calls cannot make, an
  unbounded memory would take the store's whole cap up front. Hosts that
  want a fixed base supply the allocator.
- **Guard pages.** They need signal handlers, which a library cannot own
  and a 32-bit host cannot afford, and they measured no faster than
  explicit checks (IN §1.13).
- **A malloc for memories.** That is hidden allocation.
- **Moving the value stack on demand.** Every saved `fp` and record would
  need fixing up, and failure would surface mid-call. A fixed size with
  `SWASHM_EXHAUSTED` is simpler and deterministic.


## 4. Internal data structures

### 4.1 Value types

```cpp
// Value type: kind in bits 0-3, nullable in bit 4, heap type in 8-31.
// Abstract heap types are their binary codes (0x69..0x74; GC 0x6a..0x71);
// concrete heap types are HT_CONCRETE + module type index.
using ValType = u32;
enum : u32 {
    VT_I32 = 1, VT_I64, VT_F32, VT_F64, VT_V128, VT_REF,
    VT_BOT      = 15,          // validation only: unknown type in unreachable code
    VT_NULL     = 1 << 4,
    HT_SHIFT    = 8,
    HT_CONCRETE = 0x100,
};

static ValType reftype(u32 heap, b32 nullable)
{
    return VT_REF | (nullable ? VT_NULL : 0) | heap<<HT_SHIFT;
}

static i32 slotwidth(ValType t)
{
    return (t & 15)==VT_V128 ? 2 : 1;
}
```

- The 24-bit heap field holds 16.7 million type indexes, beyond the JS API's
  1,000,000.
- Module-level types use this encoding.
- Store-level types use the public `SwashmType` encoding:
  - abstract code | `SWASHM_NONNULL`; or
  - `CanonType *` | nullable bit.

  The conversion happens once, when a module's types are registered in a
  store, so introspecting store types costs nothing.

### 4.2 Defined types, rec groups, canonicalization

```cpp
struct FuncSig {
    ValType *types;            // params, then results
    i32      nparams;
    i32      nresults;
    i32      paramslots;       // cumulative width: v128 counts 2
    i32      resultslots;
};

struct DefType {               // a SwashmFuncType owned by a module
    u32      owner;            // OWNER_MODULE: tells module and store types apart
    i32      kind;             // DT_FUNC; GC adds DT_STRUCT, DT_ARRAY
    b32      final;            // true for every type outside GC
    i32      super;            // declared supertype's index, or -1
    i32      group;            // index of its rec group's first type
    i32      ngroup;           // rec group size: 1 outside GC
    i32      canon;            // module-local canonical index
    Module  *mod;
    FuncSig  sig;
};

struct CanonType {             // a SwashmFuncType owned by a store
    u32         owner;         // OWNER_STORE
    i32         kind;
    CanonGroup *group;
    i32         index;         // position in its group
    i32         depth;         // supertype chain length
    CanonType **supers;        // display: supers[depth] == this (GC subtyping)
    uz         *types;         // params then results, SwashmType encoding
    i32         nparams;
    i32         nresults;
    u64         hash;
};
```

Canonicalization happens in two places with one algorithm, iso-recursive
equivalence over rec groups. A 2.0 type section is a list of singleton
groups.

1. **At load, per module.**
   - For each rec group in order, hash its structure, encoding each type
     reference in one of two ways:
     - inside the group: the relative index, tagged;
     - to an earlier group: that type's canonical index, which is already
       known.
   - Look the group up in a scratch hash trie, comparing structure on a
     hash hit.
   - A match makes `canon` the matching type's index.
   - Type equality inside a module is then `canon` equality. Validation
     uses it for `call_indirect`, block types and, in 3.0, reference
     subtyping.
2. **At instantiation, per store.**
   - Register the module's groups in order in the store's `TypeMap`, a hash
     trie in the region. The key encodes references to other groups as
     `CanonType` pointers.
   - The result is an array `CanonType **` indexed by module type index.
   - It is cached per (module, store), so a second instance of the same
     module in the same store registers nothing.
   - Host types from `swashm_newfunctype` go through the same registry.

Both checks then become a pointer compare:

- `call_indirect`: `f->type == inst->types[x]`.
- Function import matching: the import's type, `inst->types[t]`, against
  the provided function's `f->type`.

GC adds declared supertypes. A cast or a subtype check is then
`t->depth >= u->depth && t->supers[u->depth] == u`, which takes O(1)
time. `CanonType` reserves `depth` and `supers` now, at depth 0, so GC
changes nothing structural. For non-final types, `call_indirect` falls back
to that test only when the pointers differ, which is the path that would
otherwise trap.

### 4.3 Module

```cpp
struct Limits    { u64 min; u64 max; b32 hasmax; b32 addr64; };
struct ConstExpr { u8 *code; i32 len; };    // validated bytes, evaluated per instance
struct Import    { Str module; Str name; i32 kind; i32 index; };  // index into the kind's space
struct TableDef  { ValType elem; Limits limits; ConstExpr init; };  // init: 3.0
struct GlobalDef { ValType type; b32 mut; ConstExpr init; };
struct ElemDef   { i32 mode; i32 table; ConstExpr offset; ValType type; ConstExpr *items; i32 count; };
struct DataDef   { i32 mode; i32 memory; ConstExpr offset; u8 *bytes; i32 len; };
struct Export    { Str name; i32 kind; i32 index; };

struct Code {                  // one translated body, shared by all instances
    Cell     *ip;              // the entry instruction
    i32       frameslots;      // params + locals + temporaries, in slots
    i32       paramslots;
    i32       resultslots;
    i32       type;            // module type index
    i32       func;            // function index (imports first)
    i64       offset;          // body's byte offset in the binary
    u8       *offmap;          // delta-encoded (cell, wasm offset) pairs
    i32       offmaplen;
    u64      *exnmaps;         // exnref slot bitmaps at safepoints (3.0), or null
    ExnTable *exns;            // try_table ranges and catch clauses (3.0)
    Str       name;            // with SWASHM_LOAD_NAMES
};

struct Module {                // SwashmModule
    DefType   *types;      i32 ntypes;
    Import    *imports;    i32 nimports;
    i32       *functypes;  i32 nfuncs;     // type index per function, imports first
    i32        nifuncs, nitables, nimems, niglobals, nitags;  // imported counts
    Code      *code;                       // nfuncs - nifuncs bodies
    TableDef  *tables;     i32 ntables;
    Limits    *mems;       i32 nmems;
    GlobalDef *globals;    i32 nglobals;
    i32       *tags;       i32 ntags;      // type index per tag
    ElemDef   *elems;      i32 nelems;
    DataDef   *datas;      i32 ndatas;
    Export    *exports;    i32 nexports;
    ExportMap *exportmap;                  // hash trie: name -> export index
    Custom    *customs;    i32 ncustoms;   // with SWASHM_LOAD_CUSTOM
    i32        start;                      // -1 if none
    u32        features;
    u32        flags;
};
```

Every index from the binary is validated at load, so instantiation and
handlers index these arrays without checks. The IR-to-offset map is
delta-encoded as LEB128 pairs, written at each instruction that can trap
or call. It is decoded linearly, and only when a trap or backtrace needs
it, so the cost is about 2-3 bytes per trapping instruction against the
16-plus bytes of the instruction itself.

### 4.4 Store

```cpp
struct Store {                 // SwashmStore
    Arena      arena;          // the region; everything below lives in it
    Config     conf;           // with defaults filled in
    u64       *stack;          // value stack [stack, stackend)
    u64       *stackend;
    Frame     *frames;         // frame records [frames, framesend)
    Frame     *framesend;
    Exec      *exec;           // innermost active run, or the suspended one
    i64        fuel;           // remaining, beyond the running budget (§7.6)
    u32        interrupt;      // set by any thread; __atomic relaxed access
    i32        state;          // ST_IDLE, ST_RUNNING, ST_SUSPENDED
    i32        depth;          // host reentry depth
    TypeMap   *types;          // canonical rec groups
    ModTypes  *modtypes;       // (module -> CanonType ** array) cache
    StopInfo   stop;           // last stop: status, trap code, message buffer, backtrace
    ExnHeap    exns;           // exception objects (3.0): size-class free lists
};
```

**Why a store exists.**

- One owner for objects that instances share (memories, tables, globals,
  functions in tables).
- One registry for canonical types.
- One set of stacks and one fuel counter shared by reentrant calls.
- One place where a suspended execution lives.

**Why there is nothing larger than a store.** Stores never share mutable
state, so they are independent and need no locks. That is also why
cross-store linking is rejected at instantiation (`SWASHM_LINKERR`): every
extern carries its `store`, so the check is one compare.

### 4.5 Instance and runtime objects

```cpp
struct Instance {              // SwashmInstance
    Module     *mod;
    Store      *store;
    CanonType **types;         // module type index -> canonical type
    Func      **funcs;         // function index space, imports first
    Table     **tables;
    Memory    **mems;
    Global    **globals;
    Tag       **tags;
    ElemSeg    *elems;         // per segment; len == 0 once dropped
    DataSeg    *datas;         // per segment; bytes point into the module
    b32         failed;        // initialization trapped: exports disabled
};

struct Func {                  // SwashmFunc
    CanonType     *type;       // what call_indirect and import matching compare
    Instance      *inst;       // null for host functions
    Code          *code;       // null for host functions
    SwashmHostFunc host;
    void          *user;
    Store         *store;
};

struct Global {                // SwashmGlobal: one shared cell
    u64    val[2];             // v128 uses both, in byte-image order
    uz     type;               // SwashmType encoding
    b32    mut;
    Store *store;
};

struct Table {                 // SwashmTable
    u64   *elems;              // references in slot form; 0 is null
    u64    size;
    u64    cap;
    u64    max;
    uz     type;               // element type, SwashmType encoding
    b32    addr64;
    Store *store;
};

struct Tag {                   // SwashmTag: identity is the pointer
    CanonType *type;
    Store     *store;
};

struct ElemSeg { u64 *refs;  u64 len; };
struct DataSeg { u8  *bytes; u64 len; };
```

- **Globals are cells, and instances point at them.** Importing a global
  shares the exporter's cell, as the spec requires for mutable globals.
  `global.get` costs two loads: `inst->globals[k]->val`.
- **Translation can fold immutable globals.** If a non-imported immutable
  global's initializer is a plain constant, the translator embeds the value
  in the IR, which is legal because it is module-level. Other immutable
  globals are read through the cell.
- **Element segments are evaluated at instantiation** into `refs`: function
  pointers or nulls. `elem.drop` sets `len` to 0. Active and declarative
  segments are dropped right after initialization.
- **Data segments point into the module's copy of the bytes.** They are
  never copied per instance, and `data.drop` sets `len` to 0.
- **Function objects are allocated at instantiation**, one per defined
  function, before globals are evaluated, so `ref.func` in initializers has
  a target. Imported functions are the provided objects themselves, which
  keeps identity: `ref.func` of an import yields the same reference the
  exporter gave.

### 4.6 Exports

- **The module keeps a 4-ary hash trie** (the base block's `Map` shape)
  from export name to export index. It is built while decoding the export
  section, where it also detects "duplicate export name".
- **`swashm_export`** hashes the name, finds the export index, then reads
  `inst->funcs[index]` or the equivalent for other kinds, taking O(1)
  expected time.
- **`swashm_exportat`** skips the hash, for hosts that resolve names once,
  through `swashm_exportinfo`, and cache positions.

### 4.7 Rejected

- **Structural signature comparison in `call_indirect`.** It costs O(type
  size) per call.
- **A process-wide canonical registry.** Global state, and locking across
  threads.
- **Per-instance code specialization**: embedding global addresses,
  memory bases and type pointers in the IR. That means re-translating per
  instance, which goes against the decision to share code, and it
  multiplies memory by the number of instances (402 per spec file).
- **A 64-bit `ValType` with a pointer heap type.** Module validation needs
  no pointers, and u32 keeps operand-stack entries small.


## 5. Decoder and validator

### 5.1 Passes

1. **Preamble.** Magic ("magic header not detected"), then version
   ("unknown binary version"). Inputs over 1 GiB give `SWASHM_LOAD_LIMIT`.
2. **Sections, in one forward scan.**
   - Read the id and size, and check the order. Custom sections may appear
     anywhere; known sections must follow type, import, function, table,
     memory, tag (3.0), global, export, start, element, data count, code,
     data.
   - Each section's content must end exactly at its size ("section size
     mismatch").
   - Non-code sections are decoded and validated on the spot, since each
     refers only to earlier sections.
   - `C.refs`, the functions that `ref.func` may name inside bodies, is
     collected from globals, elements and exports, all of which precede the
     code section.
3. **Code section.** Each body is read in three steps:
   - its size;
   - its locals, with the total checked against the 50,000 limit before
     anything is allocated ("too many locals");
   - one fused validate-and-translate pass over its instructions (§5.4),
     emitting into scratch.

   The finished IR is copied into perm at its exact size.
4. **Data section.** Then the cross-section checks:
   - "function and code section have inconsistent lengths";
   - "data count and data section have inconsistent lengths";
   - "data count section required" is checked at each use instead, because
     the data count section precedes the code.
5. **Custom sections.** Only the name is validated ("malformed UTF-8
   encoding"). Contents are kept only with `SWASHM_LOAD_CUSTOM`, or parsed
   for function names with `SWASHM_LOAD_NAMES`; a broken name section is
   ignored, as the spec says.

### 5.2 Errors

```cpp
struct Reader {
    u8         *beg;           // start of input: offsets are p - beg
    u8         *p;
    u8         *end;           // end of the current section or body
    i32         err;           // first error: SWASHM_LOAD_*, 0 if none
    i64         erroff;
    i32         errfunc;
    char const *msg;           // static text in the reference's words
    b32         decodeonly;    // after an INVALID: keep decoding, stop validating
};
```

- **Errors are sticky.** The first error is kept, and readers return zeros
  afterwards, so loops end without checks at every call. The main loops
  test `r->err` once per item.
- **Messages are static strings** in the reference interpreter's wording.
  TE §3.4 lists the ones the suite uses: "integer too large", "unexpected
  end", "type mismatch", "unknown global", "duplicate export name", and so
  on. The runner only warns on a text mismatch.
- **Messages depend on context where the reference's do.** For example, a
  short read is "unexpected end" at the end of the input but "unexpected
  end of section or function" inside a section.
- **Malformed beats invalid** (flag, §0.1). On the first validation error,
  `decodeonly` is set and decoding continues: remaining sections are
  decoded, and remaining bodies are skimmed through the immediate formats
  in `opcodes.h`. A malformation found later replaces the error; otherwise
  the invalid result stands. This costs nothing on valid modules.

A LEB128 reader with the reference's two distinct messages:

```cpp
static u32 readu32(Reader *r)
{
    u32 v = 0;
    for (i32 shift = 0;; shift += 7) {
        if (r->p == r->end) {
            fail(r, SWASHM_LOAD_MALFORMED, endmessage(r));
            return 0;
        }
        u32 b = *r->p++;
        if (shift==28 && b&0x80) {
            fail(r, SWASHM_LOAD_MALFORMED, "integer representation too long");
            return 0;
        }
        if (shift==28 && b&0x70) {
            fail(r, SWASHM_LOAD_MALFORMED, "integer too large");
            return 0;
        }
        v |= (b & 0x7f) << shift;
        if (!(b & 0x80)) {
            return v;
        }
    }
}
```

### 5.3 Implementation limits

| Limit | Value | Source | Why it is safe |
|---|---|---|---|
| module size | 1 GiB | JS API | bounds all other work |
| types, functions, imports, exports, globals, tags | 1,000,000 each | JS API | arrays sized from counts, counts ≤ bytes remaining |
| tables, data segments | 100,000 | JS API | |
| memories | 100 | JS API | |
| element segment entries, table initial size | 10,000,000 | JS API | instantiation allocates per entry |
| params, results | 1,000 each | JS API | host arrays are on the value stack |
| function body | 7,654,321 bytes | JS API | IR at most 32x body (§6.1) |
| locals including params | 50,000 | JS API | "too many locals" (malformed, as the reference) |
| slots per frame | 65,535 | IR operands are u16 | `SWASHM_LOAD_LIMIT` "frame too large". Counts params, locals, constants and the deepest operand stack, with v128 as 2 |
| fuel region | 65,535 instructions | cost fields are u16 | not an error: the translator splits long regions with `FUEL` |
| memory pages | spec: 2^16 (i32), 2^48 (i64) | spec validation | runtime cap is the store's `memory` |
| table size | spec: 2^32−1 (i32), 2^64−1 (i64) | spec validation | runtime cap is the store's `table` |
| control nesting, br_table targets | no extra limit | — | bounded by body size; explicit stacks in scratch |

Validation and translation never recurse: control stacks are arrays, and
constant expressions run on a small explicit stack. Deep nesting therefore
cannot exhaust the native stack, and memory use is bounded by the arenas.

### 5.4 The function-body algorithm

This is the spec appendix's algorithm, with the translator's state in the
same entries:

```cpp
struct Operand {
    ValType type;              // VT_BOT for unknown values in unreachable code
    u8      kind;              // OPD_TEMP, OPD_LOCAL (alias), OPD_CONST
    u32     slot;              // depth slot: cumulative width below it
    i32     local;             // OPD_LOCAL: local index
    i32     next;              // OPD_LOCAL: next alias of the same local, or -1
    u64     imm;               // OPD_CONST: bits
};

struct Ctrl {
    u8      op;                // C_FUNC, C_BLOCK, C_LOOP, C_IF, C_ELSE, C_TRY
    b32     unreachable;       // rest of this frame is unreachable
    b32     dead;              // whole frame inside dead code: no labels, no code
    i32     height;            // operand count at entry, params excluded
    u32     base;              // slot of the label's values
    i32     type;              // block type: module type index, or -1 - valtype
    i32     label;             // label record: patch list, fuel region
    i32     ifbranch;          // C_IF: the conditional branch, patched at else/end
    i32     inits;             // 3.0: local-initialization undo mark
};
```

- **Popping** checks the type against the expected one. In an unreachable
  frame, popping past `height` yields `VT_BOT`, which matches anything.
  `drop` and `select` follow the spec's rules for the unknown type.
- **After `unreachable`, `br`, `br_table`, `return`** (and in 3.0
  `return_call*`, `throw`, `throw_ref`), the frame is marked unreachable
  and the operand stack is cut to `height`. Emission stops.
- **Blocks opened in dead code** push `dead` frames: no label records and
  no patching. The cost is one counter per block.
- **At `end`,** if the fall-through is dead and no branch targets the
  label, the code after it is dead too, and that propagates outward
  (IN §3.9).
- **Block types** are a value type, empty, or a type index giving
  multi-value parameters and results. Branch arities come from the label:
  loop parameters, or block and `if` results.
- **`if` without `else`** must have type `[t*] → [t*]` (validation). The
  implicit else therefore needs no code: parameter slots are result slots.
- **3.0 non-defaultable locals.** A local becomes initialized at
  `local.set`/`local.tee`. Initializations inside a block are undone at its
  `end` through an undo log (`inits` is its mark). `local.get` of an
  uninitialized non-defaultable local is invalid: "uninitialized local".
- **Each instruction is validated first, then translated**, using the same
  operand entries. The translator needs exactly what validation computes:
  types, heights, unreachability, labels. That is why the two are fused.

### 5.5 Linear bounds

Everything is O(body bytes), because each step is charged to bytes it
consumes:

- every instruction is O(1) amortized, except a `br_table` of n targets,
  which takes O(n) time on at least n bytes;
- each alias is created by one `local.get` (at least 2 bytes) and
  materialized at most once, both by `local.set` (it walks only that
  local's alias chain) and at block entry (it walks a list of live
  aliases);
- each forward branch joins one patch list and is patched once;
- each fuel region is closed once (§6.5);
- constant-pool deduplication (version 2) uses a hash.

There are no rescans and no rewinding. A large module generated by smith
(§9.5) is the regression test: translation time per byte must stay flat as
size grows 1000x.

### 5.6 Rejected

- **Lazy validation**, deferring bodies until first call. It would break
  `assert_invalid`, which expects failure at load, and it makes the
  failure point unpredictable for hosts.
- **Separate validation and translation passes.** Twice the decoding, and
  translation would need the validator's state again.
- **A recursive-descent decoder for nested blocks.** Native stack depth
  would scale with nesting, and nesting is attacker-controlled.


## 6. Compiler and IR

This section adopts IN §4's register IR and settles its open details:
encodings, fuel costs, and 3.0 forms. One addition is new: fuel costs carried
on control edges, so metering adds no dispatches.

### 6.1 Cells and instruction formats

```cpp
union Cell {
    void const *h;                              // cell 0: handler label address
    u64         raw;                            // fixes the size at 8 bytes on 32-bit hosts
    struct { u16 a, b, c, d; }          s;      // up to 4 slot operands
    struct { u16 a, b; i32 imm; }       i;      // 2 slots + imm32
    struct { u16 a, b; u32 off; }       m;      // memory: value/dst, address, offset
    struct { i32 disp; u16 cost, dst; } j;      // jump: cells from this instruction, fuel, dst slot
    struct { u16 taken, fall; u32 x; }  k;      // second cell of a conditional branch: costs
    struct { u16 frame, zfrom, zcount, cost; } e;  // ENTRY
    u32         u;                              // counts and type indexes
    void const *p;                              // Code *, constants
};
```

The base instruction is 2 cells (16 bytes). Longer forms:

| Form | Cells | Layout |
|---|---|---|
| 3-operand ALU, compare, convert, copy, select | 2 | `[h][d a b -]` or `[h][d c a b]` (select) |
| ALU with imm32 | 2 | `[h][d a imm32]` |
| load/store, memory 0, i32 address | 2 | `[h][d/v a off32]` |
| load/store, general (`...X`) | 3 | `[h][d/v a mem flags][off64]` |
| `CONST32` / `CONST64` / `CONST128` | 2 / 3 / 4 | `[h][d - -][bits...]` |
| `BR` | 2 | `[h][disp cost -]` |
| `BRZ`, `BRNZ`, compare+branch | 3 | `[h][a b disp][taken fall]` (imm16 compare: `[a k disp]`) |
| `BRTABLE` | 3 + n + 1 | `[h][idx src nslots -][count][disp cost dst] x (count+1)` |
| `ENTRY` | 2 | `[h][frame zfrom zcount cost]` |
| `CALL` | 3 | `[h][base - - -][Code *]` |
| `CALLIMPORT` | 2 | `[h][base funcidx]` |
| `CALLINDIRECT` | 3 | `[h][base idx table -][typeidx]` |
| `RETURN0` / `RETURN1` / `RETURNN` | 1 / 2 / 2 | `[h]` / `[h][a]` / `[h][src n]` |
| `FUEL` | 2 | `[h][- cost -]` |
| `TRAP` | 2 | `[h][code]` |

Notes on the encoding:

- **IR size bound: at most 32 bytes per byte of body, plus 64 bytes.** The
  extremes are a 1-byte `return` or `else` that needs a span move plus a
  branch (4 cells), and a 1-byte binary operator (2 cells). The translator
  grows its scratch buffer through `emit` (§3.2), so the bound only sizes
  the first reservation.
- **Handlers are assigned through encoder functions** (`emitdab`,
  `emitbr`, ...), so the encoding can change in one file. On 32-bit hosts
  `h` occupies the first half of the cell on either byte order.
- **Code is position-dependent.** It holds label addresses from this
  process's `run()`, so it cannot be serialized. Nothing requires
  serialization. Snapshots would store opcode numbers.

### 6.2 Operands, frame layout, constants

```
fp -> [ params ][ locals ][ temporaries, slot = depth ... ]
       0..P-1    P..P+L-1  P+L ...                        < frameslots <= 65535
```

- **Operands are u16 slot indexes from `fp`**, validated at translation, so
  handlers never bounds-check `fp[i]`. The `ENTRY` stack check covers
  `frameslots`.
- **Every operand-stack entry owns the slot equal to its depth**: the total
  width of the entries below it, counting v128 as 2. Block labels therefore
  know their value slots when they open, and branches need no allocator.
- **Every slot write is a full 64 bits.** i32 and f32 are zero-extended, so
  copies are always 8 bytes and store forwarding never fails (IN §4.4).
- **Constants**: `i32.const` and `i64.const` push a `CONST` entry and emit
  nothing.
  - A consumer with an immediate variant folds it: `I32ADDI`, compare with
    imm16, shifts.
  - Anywhere else it is materialized with `CONST32`/`CONST64` straight into
    the slot that needs it: its own depth slot, a branch destination, or a
    local for `local.set`.
  - f32, f64 and v128 constants are materialized.
  - The frame constant pool (IN §4.3, version 2) is a later, measured
    addition.

### 6.3 `local.get` elision and `local.set` retargeting

- **`local.get x` emits nothing.** It pushes `OPD_LOCAL(x)`, linked into
  local x's alias chain: one head per local, a `next` per operand entry.
  Consumers read the local's slot directly.
- **`local.set x` and `local.tee x`**:
  1. materialize every alias on x's chain (`COPY slot, x`), then clear the
     chain;
  2. if the value is a `TEMP` made by the *last emitted* instruction, with
     no label bound since, rewrite that instruction's destination to x.
     Otherwise emit `COPY x, slot`, or `CONST32 x, imm` for a constant;
  3. `tee` then pushes `OPD_LOCAL(x)`.
- **Returns retarget the same way.** If the returned value is the last
  instruction's `TEMP`, its destination becomes slot 0 (the parameters are
  dead by then), and `RETURN0` returns without moving.
- **Labels and calls materialize.** At block, loop and if entry, and before
  a call, every alias and constant that must live in a real slot is
  materialized. A list of live aliases keeps that O(aliases) (IN §4.6).

### 6.4 Control flow

- **`block` emits nothing.** It records the label's base slot, the depth
  of its results.
- **`loop`** binds its label to the current cell. Branches to it carry the
  loop's parameters.
- **`if` emits one branch on the false condition.** It is `BRZ c, else`,
  or the fused inverted compare when the condition was the last emitted
  instruction.
  - At `else`, if the then-arm falls through, move results into place
    (usually they are already there) and emit `BR end`. The `if`'s branch
    is then patched to here.
  - Without an `else`, the branch goes to `end`, and no code is needed:
    the parameter slots are the result slots.
- **`br L` with n value slots** moves the span `[top-n, top)` to L's base,
  then branches.
  - The move is `MOVE dst, src, n`, ascending because branch values only
    move down, or nothing when the two coincide, which is the common case.
  - Constants and aliases among the values are materialized straight into
    their destinations.
- **`br_if` with values:**
  - fused: an inverted conditional branch around `MOVE; BR`;
  - without values: one conditional branch, fused with a preceding compare
    when possible. That includes loop back-edges.
- **`br_table`** takes O(targets) space, as in the table in §6.1.
  - The handler clamps the index, charges the entry's cost, moves
    `nslots` from `src` to the entry's `dst` if they differ, and jumps.
  - There are no stubs and no deduplication. The 16,150-target `br_table`
    of `br_table.wast` costs 16,151 cells.
- **Forward branches wait on a per-label edge list** (in scratch) until
  the label is bound. At that point their displacements are patched; their
  costs are patched when the label's region closes (§6.5).
- **Dead code** emits nothing (§5.4).

### 6.5 Fuel costs on control edges

The unit is the Wasm instruction; `block`, `loop`, `else`, `end`, `nop` and
`try_table` are free. The accounting rests on two definitions:

- A *region* is a maximal straight-line stretch that starts at a *charge
  point* and ends at the next control transfer (branch, `br_table`,
  return, `unreachable`, throw) or `FUEL`.
- Charge points are function entry, every label that some edge targets,
  and the fall-through after a conditional branch.

Calls do *not* end regions. Code after a call was prepaid with the region,
which keeps calls cheap and stays deterministic.

Every edge that enters a region carries the region's cost: `ENTRY.cost`,
`BR.cost`, the two costs of a conditional branch, and each `br_table`
entry's cost. Falling into a label is not an edge, so the region before a
label pays for the label's region too. Costs fit in u16: the translator
emits `FUEL k` to split any region longer than 65,535 instructions.

Closing regions linearly:

- The translator counts Wasm instructions in a running `ninstr`.
- An open region records `ninstr` at its start, plus its list of pending
  cost fields.
- Falling into a label leaves the current regions open and opens one more.
- The next control transfer closes every open region at once: each gets
  cost = `ninstr` − start, patched into its pending fields.

Each region closes once, and each cost field is patched once, so the work
is linear even for long chains like `end end end`, where many labels open
in sequence.

Properties:

- **Exact.** A call that completes is charged exactly the number of
  non-free Wasm instructions it executed, plus the dynamic charges. Only
  traps and exceptions forfeit the unexecuted tail of a prepaid region.
  The exec fuzzer checks this against a counting replay (§9.5).
- **Deterministic and independent of the IR.** Costs count Wasm
  instructions, so fusing, folding and elision never change fuel.
- **Resumable.** Each handler charges *before* doing anything
  irreversible (§7.6). Resuming re-executes the same instruction.
- **Free on the hot path.** No extra dispatches. Each branch does a load
  and a compare that predicts well. IN §3.13's F2 and F3 measured 0-5% for
  similar charging. The M5 gate measures the actual cost against a
  benchmark-only build that compiles charging out.

Dynamic charges are taken in the handler before the work, and they are
whole numbers:

- bulk memory: n/64;
- bulk table: n/8;
- `memory.grow`: 1024 per page;
- host functions: through `swashm_charge`.

Locals zeroing is static (slots/8) and is folded into `ENTRY.cost`.

### 6.6 Calls and returns

- **Call base overlap.** A call's arguments are materialized at depth
  slots starting at `base`. The callee's frame starts there
  (`fp' = fp + base`), so arguments are already in its parameter slots, and
  its results come back in the same slots. Nothing is copied either way.
  The caller's `frameslots` covers `base + max(P, R)`.
- **`CALL base, Code *`** calls a function of the same module. It needs no
  instance switch, so the Code pointer is module-level and shared by every
  instance.
- **`CALLIMPORT base, k`** loads `inst->funcs[k]`. That is either a Wasm
  function, possibly of another instance, or a host function.
- **`CALLINDIRECT base, idx, table, typeidx`** reads the index from slot
  `idx`, above the arguments. It checks bounds, then null, then
  `f->type == inst->types[typeidx]`, and then continues like `CALLIMPORT`.
- **Returns.** `RETURN0` returns with results already in place;
  `RETURN1 a` copies `fp[a]` to `fp[0]`; `RETURNN src, n` copies a span
  downward.
- **3.0 forms:**
  - `CALLREF` adds a null check;
  - `RETURNCALL*` moves the arguments to `fp[0..P')`, ascending, which is
    safe because the destination is lower, and jumps to the callee's
    `ENTRY` without pushing a record (§11).

### 6.7 Memory operations

- **The fast family**: `I32LOAD`, `I64STORE8`, ... for memory 0 with i32
  addresses and offsets below 2^32, which is every 2.0 access. The check
  is `ea = (u64)(u32)addr + off; if (ea + N > memsize) trap;`, which
  cannot overflow (IN §3.11).
- **The general family** (`...X`) has a third cell: memory index, address
  width, and a u64 offset. It serves memory64, multi-memory, and memory64
  offsets of 2^32 or more.
  - For i64 addresses the check is overflow-safe:
    `addr <= size && off <= size - addr && N <= size - addr - off`.
  - Memory k > 0 is read through `inst->mems[k]` on each access.
  - A dedicated fast family for i64 addresses on memory 0 is added in M7
    if memory64 benchmarks call for it.
- **The offset is never folded with an address computed by
  `i32.add const`.** Wrapping would differ.
- **`memory.size` and `memory.grow`** take the memory index. `grow` charges
  fuel, calls `growmemory`, and refreshes `mem`/`memsize`.
- **Bulk operations** check bounds before writing anything (a 2.0 rule),
  charge, then use `memmove`/`memset` semantics. Zero lengths at the end of
  memory are legal.

### 6.8 SIMD

- **A v128 occupies two consecutive slots**, of any parity, holding the
  16-byte little-endian image on every host. `COPY2` moves both, and
  `SELECT2` selects both.
- **`CONST128` and `I8X16SHUFFLE`** carry 16 bytes of immediates (4 cells).
  Lane indexes are validated at load and sit in the operand fields.
- **v128 loads and stores** use the scalar memory forms with width 16, plus
  the load-lane and store-lane variants.
- **Translation lives in `xlat_simd.cpp`**, reached from `xlat.cpp` through
  one hook for the `0xFD` prefix, so the SIMD owner never edits
  `xlat.cpp`.

### 6.9 Superinstructions

The priorities follow IN §4.11 and are measured in M5:

1. compare+branch for every i32 and i64 compare and `eqz`, covering
   `br_if`, inverted `if` and back-edges;
2. compare with imm16 + branch;
3. ALU with imm32;
4. `select`;
5. the frame constant pool;
6. specialized `ENTRY` (no locals, few locals) and `CALL` fused with a small
   entry;
7. f32/f64 compare+branch;
8. store of an immediate;
9. profile-picked pairs.

Each fused handler lives in a new fragment (`interp_fused.cpp`) with its own
X-list, so M5 work does not collide with the base handlers.

### 6.10 Worked examples

Notation: `sN` is slot N, and locals are their slots (annotated). Cell
numbers are absolute; displacements are relative to the branch's own first
cell. Costs are Wasm instructions.

**A loop summing an array**

```wat
(func $sum (param $p i32) (param $n i32) (result i32)
  (local $s i32)
  block $done
    local.get $n  i32.eqz  br_if $done
    loop $top
      local.get $s  local.get $p  i32.load  i32.add  local.set $s
      local.get $p  i32.const 4  i32.add  local.set $p
      local.get $n  i32.const -1  i32.add  local.tee $n
      br_if $top
    end
  end
  local.get $s)
```

```
                                      ; p = s0, n = s1, s = s2, temps from s3
 0  ENTRY    frame 5, zero s2..s2, cost 3        ; local.get, i32.eqz, br_if
 2  BRZ      s1 -> 16, taken 1, fall 14          ; i32.eqz + br_if fused
 5  I32LOAD  s4, s0, +0                          ; L_top
 7  I32ADD   s2, s2, s4                          ; local.set $s retargeted
 9  I32ADDI  s0, s0, 4                           ; local.set $p retargeted
11  I32ADDI  s1, s1, -1                          ; local.tee $n retargeted
13  BRNZ     s1 -> 5, taken 14, fall 1
16  RETURN1  s2                                  ; L_done
```

- **No IR for any `local.get`.** Constants became immediates, and each
  `local.set` or `local.tee` was absorbed into its producer.
- **5 dispatches per iteration.**
- **Fuel.** n = 0 costs 3 + 1 = 4. n = k > 0 costs 3 + 14k + 1. Both are
  exactly the executed count, since `block`, `loop` and `end` are free.
- **How the costs were assigned:**
  - The `BRZ`'s fall-through region contains only the free `loop`, then
    falls into `L_top`. It stays open with `L_top` until `BRNZ` closes
    both, at 14.
  - The region after `BRNZ` falls into `L_done` and closes at the return:
    1.

**`br_table` carrying a value**

```wat
(func $pick (param $i i32) (result i32)
  block $outer (result i32)
    i32.const 1
    block $inner (result i32)
      i32.const 20
      local.get $i
      br_table $inner $outer $inner
    end
    i32.add
  end)
```

```
                                      ; i = s0; $outer's base is s1, $inner's is s2
 0  ENTRY    frame 4, cost 4                     ; two consts, local.get, br_table
 2  CONST32  s2, 20                              ; the carried value, materialized
 4  BRTABLE  index s0, values s2 (1 slot), 2 targets + default
 7           [0]        -> 10  dst s2  cost 1    ; $inner: value already in place
 8           [1]        -> 12  dst s1  cost 0    ; $outer: handler moves s2 to s1
 9           [default]  -> 10  dst s2  cost 1
10  I32ADDI  s1, s2, 1                           ; L_inner: the const 1 below the block folds here
12  RETURN1  s1                                  ; L_outer
```

- **The constant below the inner block stayed virtual**, because constants
  are immutable. It folded into `I32ADDI` after the block, and branching to
  `$outer` simply discarded it.
- **Index 1 returns 20**; any other index returns 21.

**A call**

```wat
(func $sq (param i32) (result i32)
  local.get 0  local.get 0  i32.mul)
(func $sumsq (param $a i32) (param $b i32) (result i32)
  local.get $a  call $sq  local.get $b  call $sq  i32.add)
```

```
$sumsq:                               ; a = s0, b = s1
 0  ENTRY    frame 4, cost 5                     ; calls do not end regions
 2  COPY     s2, s0                              ; argument at the call base
 4  CALL     base 2, $sq.code                    ; result comes back in s2
 7  COPY     s3, s1
 9  CALL     base 3, $sq.code                    ; result in s3
12  I32ADD   s2, s2, s3
14  RETURN1  s2
$sq:
 0  ENTRY    frame 3, cost 3
 2  I32MUL   s0, s0, s0                          ; producer retargeted to the result slot
 4  RETURN0                                      ; results already in place
```

### 6.11 Rejected

- **A separate `FUEL k` per region.** The accounting is the same, but it
  costs one more dispatch per region. Branchy code has regions of 4-6
  instructions, so that would be +15-25% dispatches. wasm3's equivalent
  measured 1.00-1.19x (IN §1.9).
- **Charging only at loop back-edges and entries.** Bounded but inexact:
  fuel would no longer equal instructions executed, which loses the
  property the fuzzer checks.
- **Stack IR** (IN §3.2). It needs 2-3x the dispatches of the register
  form.
- **Folding `i32.add const` into the memarg offset.** It breaks
  wrap-around semantics.
- **Per-target stubs for `br_table`** (wasm3). They take O(labels × values)
  space.


## 7. Interpreter

### 7.1 Dispatch

There is one function, `run()`, and every handler is a label inside it.
Each instruction's first cell is the handler's label address (direct
threading):

```cpp
#define NEXT(n)  do { ip += (n); goto *ip->h; } while (0)
#define SA       fp[ip[1].s.a]
#define SB       fp[ip[1].s.b]
#define SC       fp[ip[1].s.c]
#define TRAP(k)  do { trapcode = (k); goto trap; } while (0)

// Run from x's saved state until the outermost frame of this run returns
// or execution stops. With labels non-null, only report the label table.
static i32 run(Exec *x, void const *const **labels)
{
    static void const *const table[] = {
        #define X(name, cells) &&L_##name,
        OPS_ALL(X)
        #undef X
    };
    if (labels) {
        *labels = table;
        return 0;
    }

    Store      *s       = x->store;
    Cell const *ip      = x->ip;
    u64        *fp      = x->fp;
    Frame      *rec     = x->rec;
    Frame      *recend  = s->framesend;
    u64        *stackend = s->stackend;
    Instance   *inst    = x->inst;
    u8         *mem     = inst->mem0->base;
    u64         memsize = inst->mem0->size;
    i64         fuel    = x->budget;
    i32         status   = 0;           // why execution stopped (cold paths)
    i32         trapcode = 0;
    i64         pending  = 0;           // charge that sent us to refuel
    goto *ip->h;

    #include "interp_ctl.cpp"
    #include "interp_num.cpp"
    #include "interp_mem.cpp"
    #include "interp_simd.cpp"
    #include "interp_stop.cpp"      // trap, exhausted, refuel, suspend: cold paths
}
```

Handlers read like this:

```cpp
L_I32ADD:
    SA = (u32)SB + (u32)SC;         // u32 arithmetic wraps; the write is 64 bits
    NEXT(2);

L_I32DIVS: {
    i32 a = (i32)(u32)SB;
    i32 b = (i32)(u32)SC;
    if (b == 0) TRAP(SWASHM_TRAP_DIVZERO);
    if (a==(i32)0x80000000 && b==-1) TRAP(SWASHM_TRAP_OVERFLOW);
    SA = (u32)(a / b);
    NEXT(2);
}

L_I32LOAD: {
    u64 ea = (u64)(u32)SB + ip[1].m.off;
    if (ea+4 > memsize) TRAP(SWASHM_TRAP_MEMORY);
    u32 v;
    __builtin_memcpy(&v, mem+ea, 4);
    SA = loadle32(v);               // byte swap on big-endian hosts
    NEXT(2);
}
```

- **The label table comes from `run()` itself.** The translator calls
  `run(0, &labels)` once per load. Label addresses are only meaningful
  inside the function that defines them, so they cannot be exported any
  other way (`micro/disp.cpp` does the same).
- **No mutable globals.** The table is a static constant with a constant
  initializer: no guard variable, and nothing initialized at run time.
- **Fragments are plain `#include`s inside the function body.** Each
  defines its labels and nothing else.
- **Cold paths are out of line**: traps, exhaustion, refueling,
  suspension, host-call marshaling.
- **GCC's advice to add `-fno-gcse` for computed goto** is measured in M5.
  If it pays, it applies only to `run()`, through
  `#pragma GCC optimize` push/pop.

### 7.2 Hot state

Locals the compiler can keep in registers:

- `ip`, `fp`;
- `mem` and `memsize` for memory 0 of the current instance;
- `fuel`, the running budget;
- `rec`, the next frame record;
- `inst`.

Read from memory when needed: `stackend`, `recend`, `inst->globals`,
`inst->tables`, and the store. On i686 some of these spill, which is
acceptable.

### 7.3 Frames and stacks

```cpp
struct Frame {                 // one per active Wasm call: 24 bytes on 64-bit hosts
    Cell const *ret;           // caller's next instruction
    u64        *fp;            // caller's frame
    Instance   *inst;          // caller's instance
};

struct Exec {                  // one per run(): the outermost, then one per host reentry
    Store      *store;
    Exec       *outer;         // enclosing run, null for the outermost
    Cell const *ip;            // saved state while a host function runs or when stopped
    u64        *fp;
    Frame      *rec;
    Frame      *base;          // this run's first record; its ret is the store's EXIT
    Instance   *inst;
    u64        *top;           // first free slot above the live frames
    i64         budget;        // running fuel when saved
    i32         resumed;       // re-calling a host function after a suspension
};
```

- **One value stack and one record array per store**, shared by nested
  runs. A nested run starts above `top`.
- **No native recursion except host reentry.** Wasm-to-Wasm calls of any
  depth stay inside one `run()`.

### 7.4 Calls of every kind

```cpp
L_CALL: {                                   // same module: no instance switch
    if (rec == recend) goto exhausted;
    *rec++ = {ip + 3, fp, inst};
    fp += ip[1].s.a;
    ip  = ((Code const *)ip[2].p)->ip;      // ENTRY: stack check, fuel, zero locals
    goto *ip->h;
}

L_ENTRY: {
    if (ip[1].e.frame > stackend - fp) goto exhausted;
    if (fuel < ip[1].e.cost) { pending = ip[1].e.cost; goto refuel; }
    fuel -= ip[1].e.cost;
    for (i32 k = 0; k < ip[1].e.zcount; k++) {
        fp[ip[1].e.zfrom + k] = 0;
    }
    NEXT(2);
}

L_RETURN1:
    fp[0] = SA;
    goto doreturn;
L_RETURN0:
doreturn:
    rec--;
    ip   = rec->ret;
    fp   = rec->fp;
    inst = rec->inst;
    mem     = inst->mem0->base;             // the callee may have grown or moved it
    memsize = inst->mem0->size;
    goto *ip->h;
```

- **Imported and indirect calls** resolve a `Func *f`, then share one path.
  - A host function goes to `callhost`.
  - Otherwise: push the record, set `fp += base`, `inst = f->inst`
    (switching instance when it differs), reload `mem`/`memsize`, and jump
    to `f->code->ip`.
  - `call_indirect` checks in the order the tests require (EX): table
    bounds ("undefined element"), null ("uninitialized element"), then
    type ("indirect call type mismatch").
- **Every instance's `mem0` is valid.** It points at a shared empty memory
  when the instance has none, so the reload needs no branch.
- **Host calls** are the only native calls.
  1. Copy the arguments from slots into a `SwashmValue` array above
     `base + max(P, R)`, checking room against `stackend`.
  2. Save `ip`, `fp`, `rec` and `inst` in `x`, and hand the running budget
     back to the store.
  3. Call `f->host(&call)`.
  4. Reload fuel, `mem` and `memsize`: the host may have charged fuel,
     grown memory, or reentered.
  5. Then act on its status:
     - `SWASHM_OK`: copy the results to slots, advance;
     - `SWASHM_TRAP`: trap with the host's message;
     - `SWASHM_EXCEPTION`: start unwinding;
     - `SWASHM_YIELDED` or `SWASHM_OUTOFFUEL`: suspend with `ip` *at* the
       call (§7.6);
     - a propagated `SWASHM_EXHAUSTED`: stop.
- **The bottom record of every run** returns to a 1-cell `EXIT`
  instruction kept in the store. `EXIT` leaves `run()` with `SWASHM_OK`,
  and the results sit at the run's base.

### 7.5 Traps

`TRAP(k)` jumps to the cold `trap:` code, which:

1. records the code, its static message, and `ip`;
2. walks the frame records of *this run* to fill the backtrace buffer:
   innermost 32 frames, each an (instance, function, IR cell) triple. IR
   cells are mapped to byte offsets lazily, through `Code.offmap`, when the
   host asks;
3. pops this run's frames by resetting `rec = x->base`;
4. returns `SWASHM_TRAP`.

Traps do not unwind native frames, because there are none inside a run.
Inside a nested run, the status returns to the host function, which may
propagate it by returning it. The outer run then traps with the same
message, which is still in the store's buffer.

### 7.6 Fuel, suspension, resumption, interrupts, yields

**Fuel slicing** keeps the counter in a register and makes interrupts free:

- The store holds the *reserve*; `run()` holds a *budget* of at most
  `slice` units. Remaining fuel is reserve + budget.
- Charge sites do `if (fuel < c) { pending = c; goto refuel; } fuel -= c;`.
  The slow path, shared by all of them:

```cpp
refuel: {
    i64 total = s->fuel + fuel;
    if (total < pending) {                           // really out of fuel
        s->fuel = total;
        fuel    = 0;
        status  = SWASHM_OUTOFFUEL;
        goto suspend;                                // ip still at the charging instruction
    }
    if (__atomic_load_n(&s->interrupt, __ATOMIC_RELAXED)) {
        s->fuel = total;
        fuel    = 0;
        status  = SWASHM_INTERRUPTED;
        goto suspend;
    }
    i64 take = pending>s->conf.slice ? pending : s->conf.slice;
    take     = take<total ? take : total;
    s->fuel  = total - take;
    fuel     = take;
    goto *ip->h;                                     // re-run the instruction: now it pays
}
```

- **The handler rule:** do nothing irreversible before the charge. Then
  re-dispatching the instruction after a refill, or after a resume, is
  exact. A conditional branch re-evaluates its unchanged operands, and a
  `br_table` charges before it moves values. A bulk operation checks
  bounds, charges, then writes.
- **Interrupt latency** is at most `slice` units (default 2^20, about a
  millisecond) plus one atomic bulk operation. A dynamic charge larger
  than `slice` also checks the flag first, so even a 4 GiB `memory.fill`
  does not delay an interrupt.
- **`SwashmResult.need`** reports `pending`, so a host that grants fixed
  slices can always make progress, even past one bulk operation that costs
  more than a slice.

**Suspension** (`suspend:`):

1. Save `ip`, `fp`, `rec`, `inst` and the budget in `x`.
2. If `x->outer` is null, there is no host frame between the host's
   `swashm_call` and this point: the store becomes `ST_SUSPENDED`, and the
   status returns with `resumable = 1`.
3. Otherwise this is a nested run. A host frame is in the way, so it cannot
   suspend. Pop this run's frames and return the status with
   `resumable = 0` to the host function that reentered. What happens next
   is up to that function:
   - Returning the status propagates it. The outer run then stops as well,
     not resumable, which is the orchestrator's non-resumable termination.
   - Returning normally lets the outer run continue. With no fuel left, it
     suspends at its next charge point, and *that* suspension is resumable,
     because no host frame lies above it.

**Resumption.** `swashm_resume` checks `ST_SUSPENDED`, moves the reserve
into a fresh budget, and re-enters `run()` at the saved `ip`.
`swashm_abandon` resets the stacks.

- At most one suspended execution per store. While one exists, `swashm_call`
  returns `SWASHM_BADCALL`.
- The host may inspect and change the world meanwhile: memories, globals,
  tables, fuel.

**Yields.** A host function that returns `SWASHM_YIELDED`, or
`SWASHM_OUTOFFUEL` after a failed `swashm_charge`, suspends exactly like
fuel does, with `ip` at the call instruction and `x->resumed = 1`. On
resume the call instruction runs again:

- arguments are re-read from unchanged slots;
- the host function is called again with `resumed` set;
- `CALLINDIRECT` re-reads the table, so a host that changed the table while
  suspended sees its change take effect.

This gives asynchronous hosts cooperative suspension without threads.

**Start functions.** A start function that suspends leaves its instance
"initializing". `swashm_resume` finishes it, and a trap then marks the
instance `failed`, which disables its exports.

### 7.7 Exceptions (3.0)

- **Each `Code` has an exception table** with one entry per `try_table`:
  an IR cell range plus its catch clauses. A clause is a kind (`catch`,
  `catch_ref`, `catch_all`, `catch_all_ref`), a tag index, destination
  slots, and a landing-pad cell. Entering a `try_table` costs nothing.
- **`throw t`**:
  1. allocate an `Exn` and copy the payload;
  2. search the current function's table, innermost first, for an entry
     covering `ip`, comparing tags by `inst->tags[k]` identity;
  3. if none matches, pop the frame, restore the caller's instance, and
     repeat at `rec->ret`.

  Reaching the run's base record returns `SWASHM_EXCEPTION`. The host
  function sees the status of its nested call and may rethrow it with
  `swashm_throw`. Traps are never caught (EX).
- **Delivery** copies the payload, and an exnref for the `_ref` kinds, into
  the clause's destination slots. It then jumps to the clause's *landing
  pad*: a `BR` to the target label that carries the label's region cost.
  Delivery itself never charges fuel, so an out-of-fuel stop happens at
  the pad's `BR`. All state is consistent there, so the stop is resumable.
- **Exception objects live in the store's exception heap.** Size-class free
  lists inside the region give the memory back for reuse without breaking
  "arenas only grow". Two mechanisms keep throw/catch loops from leaking:
  1. **Never exposed, freed at catch.** `exposed` is set when an exnref to
     the object is created: by delivery to a `_ref` clause, or when the
     host sees it. An object caught by `catch` or `catch_all` while
     unexposed returns to its free list at once. Most C++-style code
     throws, cleans up through `catch_all_ref`/`throw_ref` (the same
     object), and finally catches by tag; only the cleanup pass exposes
     objects.
  2. **Exposed objects are reclaimed by a precise mark.** It runs when
     exposed bytes allocated since the last mark pass a threshold: at
     least 64 KiB, and twice the bytes surviving the last mark. The roots:
     - the exnref-typed slots of every live frame, read from per-function
       stack maps at safepoints (`Code.exnmaps`: a bitmap per call and
       throw site, emitted only for functions that have exnref-typed
       values);
     - exnref globals and tables, which the store tracks as lists;
     - the in-flight exception;
     - the exception last reported to the host.

     Collection runs only inside `throw`, where every frame is at a
     safepoint. Host-created exceptions are documented as valid only until
     Wasm next runs.

  This mark is GC's root enumeration in miniature: stack maps, frame
  walking, typed globals and tables (§11).

### 7.8 Stack overflow

There are three explicit limits and no native-stack heuristics:

- the value stack, checked at `ENTRY` against `frameslots` and at host
  calls against the marshaling area;
- frame records, checked at every call;
- host reentry depth, checked in `swashm_call`.

Each produces `SWASHM_EXHAUSTED` "call stack exhausted". Tail calls
(`RETURNCALL*`, 3.0) push no record and check only the value stack, which
the frame they replace already used. A million-deep tail recursion
therefore runs in constant space (`return_call.wast`). Exhaustion can
never be mistaken for running out of fuel: they are different statuses
from different code paths.

### 7.9 Host reentrancy

- **`swashm_call` from a host function** (store `ST_RUNNING`, depth below
  `reentry`):
  1. pushes an `Exec` on the native stack, linked to the current one;
  2. starts its frames at the outer run's `top`;
  3. pushes a base record that returns to `EXIT`;
  4. calls `run()`.
- **Nesting needs no special cases.** The nested run shares the stacks,
  fuel, and exception heap. When it returns, the outer run's host-call
  epilogue reloads everything that might have changed.
- **Nested stops** (out of fuel, interrupts, yields) are not resumable:
  §7.6 says what happens.
- **A host function must not suspend the store itself.** Calling
  `swashm_resume` or `swashm_abandon` while the store is running returns
  `SWASHM_BADCALL`.

### 7.10 Numerics without undefined behavior

The recipes are those of EX and IN §3.17:

- **Integer arithmetic** is done in unsigned types, with shift counts
  masked. Division checks for zero and for INT_MIN/−1. Conversions between
  signed and unsigned are modular, which C++20 guarantees.
- **Float to integer** compares against the range table before converting
  (NaN gives "invalid conversion to integer", out of range "integer
  overflow"). The `trunc_sat` forms clamp.
- **`min`/`max`** follow the spec's NaN and ±0 rules. `abs`, `neg` and
  `copysign` are bit operations, which preserve NaN payloads.
- **u64 to f32** goes through f64 with a sticky bit, to avoid double
  rounding.
- **Loads and stores** use only `__builtin_memcpy`, with byte swaps on
  big-endian hosts.

Floating-point values move between slots and registers through
`__builtin_memcpy`. Floating-point types never cross a non-inlined
boundary. On i686, SSE2 math is required, so x87 never loads a Wasm float,
which would quiet signaling NaNs and round twice.

**No libm.**

- **`trunc`, `floor`, `ceil` and `nearest`** are integer algorithms.
  SIMD §4.4 verified them bit for bit on all 2^32 f32 inputs against
  AArch64's `frint*`.
- **`sqrt`**:

```cpp
static f64 sqrt64(f64 x)
{
#if defined(__NO_MATH_ERRNO__) && (defined(__SSE2_MATH__) || defined(__aarch64__) || \
    (defined(__ARM_FP) && (__ARM_FP & 8)) || defined(_ARCH_PPCSQ) || defined(__s390x__) || \
    defined(__mips_hard_float) || defined(__riscv_fdiv))
    return __builtin_sqrt(x);       // one instruction, no errno path
#else
    return softsqrt64(x);           // integer digit-by-digit, correctly rounded
#endif
}
```

  Both the condition and the fallback are needed **[verified]**:
  - GCC 16 on arm64 macOS keeps a `b _sqrt` errno path unless
    `-fno-math-errno` is given, and `#pragma GCC optimize("no-math-errno")`
    does *not* remove it. Hence the test of `__NO_MATH_ERRNO__`, which both
    compilers define under the flag.
  - Clang 23 and GCC 15.2 for `powerpc-linux-gnu` (default CPU, and
    `-mcpu=7450`) call `sqrt` even with the flag. Clang for 32-bit RISC-V
    without D calls it too. With `-mcpu=970` or `power8`, GCC defines
    `_ARCH_PPCSQ` and emits `fsqrt`.
  - The fallback is tested on every host against hardware results:
    exhaustively for f32, and with random and edge-case inputs for f64.
    The symbol check fails if `sqrt` ever appears.
- **NaN canonicalization** (`SWASHM_LOAD_CANONNAN`) makes the translator
  emit a 2-cell `CANON32`/`CANON64` after each operation that can produce a
  NaN (EX). Default builds pay nothing.

### 7.11 SIMD

This follows SIMD §3-4.

- **Vector extension types**: `u8x16` through `f64x2`, declared with
  `vector_size(16)`.
- **Slots and memory move through `__builtin_memcpy`.** Code never
  dereferences a vector pointer into slots or into Wasm memory.
- **Lane arithmetic.** Integer lane operations use unsigned lanes for
  wrapping, and shift counts are masked. Floats are clamped before
  `__builtin_convertvector`.
- **Big-endian hosts** keep the little-endian image in slots, which is why
  v128 loads and stores are plain copies everywhere. Arithmetic on 16-,
  32- and 64-bit lanes swaps bytes within each lane on the way in and out:

```cpp
static u32x4 getu32x4(u64 *p)
{
    u32x4 v;
    __builtin_memcpy(&v, p, 16);
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    u8x16 b = (u8x16)v;
    v = (u32x4)__builtin_shufflevector(b, b, 3,2,1,0, 7,6,5,4, 11,10,9,8, 15,14,13,12);
#endif
    return v;
}
```

- **Relaxed SIMD** uses the deterministic choices of SIMD §3.5:
  - swizzle for `relaxed_swizzle`;
  - `trunc_sat` for `relaxed_trunc`;
  - unfused `madd`/`nmadd`;
  - bitselect for `laneselect`;
  - IEEE min/max for relaxed min/max;
  - saturation at 32767 for `q15mulr`;
  - an unsigned second operand with saturating i16 pairs for the relaxed
    dot product.

  Most become aliases of existing handlers.
- **Clang-only elementwise builtins** are guarded by `__has_builtin`, with
  portable fallbacks for GCC 12.

### 7.12 Usability at `-O0`

- Handlers use operand macros (`SA`, `SB`, ...) and
  `[[gnu::always_inline]]` helpers. `always_inline` is honoured at `-O0`
  by both compilers, so `-O0` avoids a call per operation.
- There are no templates in handlers.
- **Measured cost at `-O0`**, against `-O2`: computed goto runs at
  1.88-2.00 ns per instruction (clang, M4), 1.46 ns (GCC, M4) and 0.96 ns
  (GCC, i9): 1.6-4.0x slower than `-O2` (IN §3.5).
- **Native frame size.** `run()` at `-O0` may give each handler's locals
  their own stack slots. M2's gate records `-fstack-usage` for `run()` at
  `-O0` and `-O2`. If the `-O0` frame exceeds 8 KiB, handlers move their
  temporaries into a few function-scope variables. At the default reentry
  depth of 32, 8 KiB frames use 256 KiB, which leaves half of a macOS
  secondary thread's 512 KiB stack for host frames.

### 7.13 Rejected

- **musttail threading** (IN's first recommendation). It fails on PowerPC,
  MIPS, and ppc32 with `-fPIC`, and needs a trampoline fallback that is
  1.5-2.6x slower. Computed goto matches it at `-O2` everywhere measured,
  and works on every target.
- **switch dispatch.** 1.15-1.7x slower.
- **Keeping the fuel counter in the store, decremented per instruction.**
  It measured +120-155% on the i9 (IN §3.13, F4).
- **Checking an epoch or interrupt flag at back-edges.** It needs backward
  variants of every fused branch. Slicing gets interrupts from the slow
  path that already exists.
- **Suspending in the middle of a bulk operation**, chunking it. Fuel
  accounting would be unchanged, but the host could observe half-finished
  state, and every bulk handler would need resume logic. It can come
  later without any API change, if interrupt latency demands it.
- **Reference-counted exnrefs.** Every slot copy would need a count
  update.
- **Store-lifetime exceptions.** That leaks in loops.


## 8. Instantiation

### 8.1 Steps

`swashm_instantiate(store, module, imports, n)` runs in four phases.

**Checks, with no mutation:**

1. The store must not be suspended, and `n` must equal the import count.
   Otherwise `SWASHM_BADCALL`.
2. Every import is matched (§8.2). A failure gives `SWASHM_LINKERR` with
   `.import` set: "unknown import" for kind `NONE`, otherwise "incompatible
   import type".

**Allocation, which can still be undone:**

3. Size everything, as in §3.2, and check that the region has room.
   Otherwise `SWASHM_OOM`.
4. Allocate, with the region mark saved. This covers:
   - type registration, cached per (module, store);
   - the instance and its index-space arrays, with imports copied in;
   - `Func` objects for the defined functions;
   - global cells;
   - tables, with their initial elements;
   - memories, from the region or through `alloc`.

   If `alloc` refuses, the memories it already gave are returned to it,
   the mark is restored, and the result is `SWASHM_OOM` with nothing
   changed.

**Initializers, all private to the new instance and none able to trap:**

5. Evaluate globals in order. Under 2.0 only imported globals are visible;
   3.0 also sees earlier globals and adds extended-const arithmetic.
6. Evaluate table initializer expressions (3.0) and fill the tables.
7. Evaluate element segment items into `ElemSeg.refs`.

**Effects others can see.** From here on, nothing is undone:

8. Active element segments, in order. Each behaves like `table.init`: the
   whole range is checked first ("out of bounds table access"), then
   copied, then the segment is dropped. Declarative segments are dropped.
9. Active data segments, in order: `memory.init` semantics ("out of bounds
   memory access"), then `data.drop`.
10. The start function, run like `swashm_call` under the store's fuel.

Segment initialization is not charged fuel: its cost is bounded by the
module's size, which the host controls. The start function is charged.

### 8.2 Import matching

Matching uses the provided object's *current* type: memories and tables
report their current size as their minimum (TE §3.5,
`imports.wast:528-578`).

| Kind | Rule |
|---|---|
| func | `f->type == inst->types[t]`. GC: `subtype(f->type, inst->types[t])` through the display |
| table | element types equal; current size ≥ min; if the import has a max, the table has one and it is ≤; address types equal |
| memory | current pages ≥ min; same max rule; address types equal |
| global | mutability equal. Immutable: the provided type is a subtype (equal in 2.0). Mutable: types equal |
| tag | types equal (canonical pointers) |

Any extern whose `store` differs from the target store is "incompatible
import type". Cross-store linking is never allowed.

### 8.3 Failure semantics

| Failure | Phase | Status | Store changed? | `.instance` |
|---|---|---|---|---|
| wrong import count | 1 | `SWASHM_BADCALL` | no | null |
| unresolved import | 2 | `SWASHM_LINKERR` "unknown import" | no | null |
| mismatched or foreign import | 2 | `SWASHM_LINKERR` "incompatible import type" | no | null |
| region or `alloc` exhausted | 3-4 | `SWASHM_OOM` | no (mark restored) | null |
| segment out of bounds | 8-9 | `SWASHM_TRAP` | yes: earlier segments' writes persist | null |
| start function traps | 10 | `SWASHM_TRAP` | yes | null |
| start function stops (fuel, interrupt, yield) | 10 | `SWASHM_OUTOFFUEL`/`INTERRUPTED`/`YIELDED`, resumable | yes | set, initializing |

After a trap the failed instance stays allocated and is marked `failed`,
which disables its exports. Its functions already placed in shared tables
keep working through their `inst` pointers, exactly as `linking.wast`
requires (TE §3.5). The runner's `assert_unlinkable` maps to
`SWASHM_LINKERR`, `assert_uninstantiable` to `SWASHM_TRAP` (TE §3.4).


## 9. Testing

### 9.1 Unit tests

`tests/unit.cpp` `#include`s `src/swashm.cpp`, so it reaches every internal
function. It is one executable with named groups, and each group is its own
CTest:

- **decoding**: LEB128 edge cases, including all the
  "integer representation too long" and "integer too large" boundaries;
  UTF-8 validity;
- **types**: canonicalization of equivalent and inequivalent rec groups;
  the u32 encoding;
- **numerics**:
  - truncation, conversions, min/max;
  - integer rounding and `softsqrt`, exhaustive over f32 and randomized
    over f64, compared with hardware where it exists;
  - the `fpcontract` self-check: `a*b + c` on volatile inputs chosen so
    that a fused result differs. It catches a clang build with
    `-ffp-contract=fast`, which no macro reveals;
- **IR**: encoder round trips; branch and cost patching on synthetic
  control graphs; `br_table` layout;
- **arenas**: `tryalloc` at exact boundaries; perm rollback in load;
  sticky out-of-memory in the emitters;
- **SIMD lane helpers** on big-endian (they run under QEMU on rat.local).

### 9.2 The spec runner

`tests/spectest.cpp` implements TE §3-4 on the public API, which makes it
the most complete API client:

- the spectest host module;
- the linker for `register`;
- `swashm_call` for actions;
- statuses mapped to assertions.

CTest wiring follows TE §6 exactly:

- `SWASHM_WAST2JSON`, `SWASHM_SPEC2_DIR` and the opt-in `SWASHM_SPEC3_DIR`;
- one test per `.wast`, with `SKIP_RETURN_CODE 77`;
- stub JSON when conversion fails;
- a directory of pre-converted JSON for Windows hosts without wabt.

Runner modes double as oracles for the embedding machinery. Each one is a
CTest label, and each runs the *whole* suite:

| Mode | Label | What it proves |
|---|---|---|
| default, `--features 2.0` | `spec2` | conformance |
| `--chunk Q` (Q = 1, 7, 1000) | `spec2-chunk` | every invoke runs on fuel slices of Q, resuming until done, with identical results: suspension and resume are exact everywhere |
| `--reenter` | `spec2-reenter` | every invoke goes through a host function that reenters: nested runs, value marshaling, status propagation |
| `--alloc` | `spec2-alloc` | memories through a reserve-and-commit allocator (POSIX `mmap` or Windows `VirtualAlloc`): fixed base, lazy commit |
| `--canon-nan` | `spec2-canon` | NaN canonicalization keeps every NaN pattern assertion passing |
| `--features 3.0` on the 3.0 tree | `spec3` | 3.0 conformance; the 2.0 tree with 2.0 features keeps passing |

Fuel use is also logged per action into a digest (`--fuel-digest`). The
digest must be identical across the host matrix, which shows fuel is
deterministic across compilers, optimization levels, word sizes and byte
orders.

### 9.3 API tests in C

- **`tests/api.c`** is compiled as C99 with `-Wall -Wextra -pedantic`. It
  exercises every function in §2.2:
  - host functions of every value kind, v128 and references included;
  - traps with messages;
  - yields and re-calls;
  - `swashm_charge`;
  - reentrancy to the depth cap;
  - memory access through `swashm_memptr`, including a moved base after
    growth;
  - globals and tables;
  - linker resolution and errors;
  - the `BADCALL` paths;
  - backtraces;
  - the allocator callback;
  - interrupts from a second thread, through the platform layer's thread
    start.
- **The header is compiled** as C99, C11 and C++20 with all warnings.
- **`tests/cconsumer/`** is a separate `project(LANGUAGES C)` that pulls
  swashm in with FetchContent. It is built by
  `ctest --build-and-test`, and then its binary's dynamic dependencies are
  checked: no libstdc++ or libc++.

### 9.4 Sanitizers and build variants

- `SWASHM_SANITIZE=address;undefined` instruments the library, unit tests,
  runner and fuzzers.
- Hosts without sanitizer runtimes use `-fsanitize=undefined
  -fsanitize-trap=undefined`, which needs no runtime: ppc32 under QEMU and
  CRT-free Windows.
- Every suite runs at `-O0` and `-O2`, with clang and GCC. M2 and M3 run on
  GCC 12 and Clang 17 as well, on the ubuntu VM, to hold the minimum
  versions.

### 9.5 Fuzzing

**`fuzz_load`** feeds arbitrary bytes to `swashm_load`:

- The first two bytes choose the feature mask and the perm/scratch sizes,
  which covers out-of-memory paths at every allocation site.
- Invariants checked:
  - a module or one error kind, never both;
  - `0 <= offset <= len`;
  - a non-empty message;
  - `*perm` unchanged on failure;
  - identical results when loaded twice;
  - for successful loads, introspection walks every import, export and
    type without error.
- Seeds: every `.wasm` from the converted 2.0 and 3.0 suites, plus the
  benchmark kernels.

**`smith`** (`fuzz/smith.cpp`) is an in-project generator of *valid*
modules from a byte stream:

- When the stream runs dry it reads zeros, which always end generation.
- It writes the house style, with no libc.
- Generation is type-directed: it tracks the operand and control stacks
  as it emits, so every module validates by construction. It covers:
  - all numeric and SIMD instructions;
  - multi-value blocks;
  - `br_table` with values;
  - direct and indirect calls;
  - memory accesses, mostly masked in bounds and sometimes not;
  - bulk operations, globals, tables, reference types;
  - and, as milestones land, tail calls, typed references, exceptions,
    multi-memory and memory64.
- It also emits an *instrumented twin*: the same module with
  `global.get $n; i32.const k; i32.add; global.set $n` at the start of
  every region, where k counts only the original instructions. The twin
  is an oracle for fuel accounting that shares no code with the
  translator.

**`fuzz_exec`** loads a smith module, instantiates it with deterministic
host imports (one of which reenters), and calls every export under a fuel
cap. Oracles:

1. Load accepts every smith module. A rejection is a bug in smith or the
   validator, so fix whichever is wrong.
2. No crash and no UB, under ASan and UBSan.
3. **Determinism**: a fresh store gives the same statuses, results, memory
   hash and fuel.
4. **Resumption**: running in slices of Q, taken from the input, gives the
   same results and the same total fuel.
5. **Exact fuel**: fuel used equals the twin's counter plus dynamic
   charges.
6. **Reentry**: results are the same whether a call goes directly or
   through a reentering host function.

**`diff_wasm3`** runs smith modules restricted to wasm3's feature set in
wasm3, built out of tree from a copy of `~/src/wasm3`, which is read-only.
It compares results with NaN-insensitive equality, trap kinds, and memory
hashes. SIMD gets a slower nightly differential instead: smith emits
`.wast` scripts with expectations computed by swashm, and wabt's
`spectest-interp` checks them.

**Infrastructure.**

- libFuzzer entry points (`LLVMFuzzerTestOneInput`) for clang on macOS and
  the ubuntu VM.
- `main_fuzz.cpp`, a standalone driver for GCC and for replaying a corpus
  on every host, ppc32 and Windows included.
- CI replays the corpora. Long campaigns run on the 12-core ubuntu VM.
- Every fixed bug adds its input to `fuzz/regress/`.

### 9.6 Remote host matrix

| Host | Role |
|---|---|
| macOS arm64 (M4), local | primary: clang 23 and GCC 16 at `-O0`/`-O2`, sanitizers, libFuzzer, benchmarks |
| ubuntu VM, 192.168.64.11 (aarch64) | Linux GCC/Clang, minimum versions (GCC 12, Clang 17), long fuzzing, `cconsumer` with ELF checks |
| rat.local (aarch64 + QEMU) | big-endian gate: ppc32 (static) and ppc64 builds of unit tests, spec runner and corpus replay; x86-64 cross |
| Windows 11 ARM64 VM, 192.168.64.6 | mingw x86-64 and i686 builds (emulated): spec suite from pre-converted JSON, `--alloc` with `VirtualAlloc`, C consumer |
| biron.local (i9, Windows) | native x86-64 performance; i686 SSE2 path; final check on real x86 |
| Windows XP laptop (i686) | smoke test: CRT-free C consumer and a spec subset on the oldest OS |

Remote runs follow test-hosts.md: transfer with `scp`, and never start or
stop the UTM VMs from a shell.


## 10. Performance

### 10.1 Benchmarks

- **The interp-bench kernels** (IN §4.14): fib, sieve, matmul, crc32,
  sha256, mandel, heapsort, vm, nbody, memops.
- **Additions:**
  - host calls per second, into a no-op host function and through Wasm
    call and return;
  - instantiation time for a small module (`const.wast` creates 402);
  - translation throughput on a 50 MB smith module and on a real program,
    such as Lua compiled with the same clang targeting wasm32;
  - fuel overhead, against a benchmark-only build that compiles charges
    out;
  - the `-O0` to `-O2` ratio.
- **The harness**: `bench/swashm-bench.cpp` (load, instantiate, call
  `run(n)`, print the checksum and CPU time) plus `bench/run.sh` and
  `timeit.py` (`uv run --no-project python`), as in the research.

### 10.2 The wasm3 baseline

Measured on the M4 (IN §1.13), in seconds, with the ratio to native:

| fib 35 | sieve 30 | matmul 20 | crc32 400 | sha256 1000 | mandel 1000 | heapsort 20 | vm 30000 | nbody 3e6 | memops 2e6 | geomean |
|---|---|---|---|---|---|---|---|---|---|---|
| 0.17 (10.0x) | 0.31 (5.0x) | 0.24 (5.6x) | 0.12 (2.7x) | 0.45 (12.2x) | 0.18 (4.3x) | 0.69 (7.8x) | 1.38 (7.5x) | 0.98 (10.3x) | 0.08 (1.5x) | 5.7x |

### 10.3 Targets and roadmap

| Stage | Target |
|---|---|
| M2: plain IR, no fusions | geomean within 1.5x of wasm3; no kernel worse than 2x |
| M5: §6.9 priorities 1-6 | geomean at least at parity with wasm3 on M4/clang *and* i9/GCC, and no kernel slower than 1.2x wasm3. Stretch: 1.1-1.5x faster on loop kernels (IN §4.12) |
| always | `-O0` within 4x of `-O2`; translation linear, at least 20 MB/s of code section on the M4 (to be calibrated against wasm3's load time in M5); fuel overhead at most 5% |

After M5, measured one at a time, each kept only if it pays: a frame
constant pool, specialized entry and call, f32/f64 compare+branch, and
caching the top of stack (IN §3.6).


## 11. Wasm 3.0, and room for GC

| Feature | Decoder/validator | IR/interpreter | API | Gate |
|---|---|---|---|---|
| tail calls | `return_call`, `return_call_indirect` (and `return_call_ref` with typed refs); unreachable afterwards | `RETURNCALL*`: span-move arguments to `fp[0..P')`, switch instance if needed, jump to `ENTRY`, no record. A host callee is called, then returned from | none | `return_call*.wast` with 10^6-deep loops |
| extended const | `i32/i64.add/sub/mul` and `global.get` of any earlier global in constant expressions | none: the instantiation evaluator grows | none | top-level 3.0 files (`global`, `data`, `elem`) |
| multi-memory | memarg flag bit 6 then memidx; `memory.size/grow/copy/fill/init` with indexes; "multiple memories" invalid only when disabled | `...X` load/store family; bulk handlers take memory indexes; memory 0 keeps registers | `swashm_memory(inst, k)` already indexed | `multi-memory/` (41 files) |
| memory64 / table64 | limits flags 0x04/0x05 with u64 bounds; i64 address types; offsets < 2^32 for i32 memories ("offset out of range") | `...X` with the overflow-safe check; i64 sizes for `memory.size/grow`; table ops with u64 indexes | sizes and indexes already u64; `SWASHM_ADDR64` | `memory64/` (25 files) |
| relaxed SIMD | `0xFD` 256-275 | deterministic choices; mostly aliases of 2.0 handlers | none | `relaxed-simd/` (7 files) |
| typed function refs | heap types, `(ref null? ht)`, local initialization tracking, `call_ref`, `ref.as_non_null`, `br_on_null`, `br_on_non_null`, table initializers | `CALLREF` (null check then the call path), branches carrying values like `br_if` | `SwashmType` concrete refs and `SWASHM_NONNULL`; `swashm_call` checks reference arguments against concrete types | `call_ref`, `ref_as_non_null`, `br_on_*`, `local_init`, ... |
| exceptions | tag section (13), tag imports and exports, `throw`, `throw_ref`, `try_table` with catch clauses 0x00-0x03, `exnref` | exception tables, landing pads, the exception heap with mark (§7.7) | `SWASHM_EXTERN_TAG`, `swashm_newtag`, `swashm_newexn`, `swashm_throw`, `SWASHM_EXCEPTION` | `exceptions/throw`, `throw_ref`; `try_table` and `tag` through hand-converted excerpts until a converter handles them (TE §9.3) |

Legacy exception handling (`try`, `catch`, `delegate`) is outside the 3.0
standard. If a host ever needs it, it can translate onto the same tables.

**GC fits without redesign.** Each piece of the design above already has a
place for it:

- **Heap types.** The 24-bit heap field already distinguishes abstract
  codes from concrete indexes; GC adds the codes for any, eq, i31, struct,
  array and none. `DefType.kind` gains `DT_STRUCT` and `DT_ARRAY`.
- **Rec groups and subtyping.** Canonicalization is keyed by rec group
  from M1 onward, with singleton groups in 2.0. `CanonType` reserves
  `depth` and `supers`, so casts and `call_indirect` against non-final
  types become O(1) display checks.
- **Reference values.** One u64 slot representation, reserved now:
  - `...00` is a pointer to a heap object;
  - `...x1` is an i31 (the low bit set);
  - `...10` is a host externref payload shifted left by 2.

  This is why payloads stay below 2^62. `extern.convert_any` and
  `any.convert_extern` then become identity operations with no
  allocation. Pointers are 8-byte aligned on every host, and zero-extended
  on 32-bit hosts. Before GC, externref slots simply hold the payload; only
  the boundary conversion changes when GC arrives.
- **Allocation and collection.** The GC heap is a set of chunks taken from
  the store region, managed by a non-moving mark-sweep with size-class free
  lists. It is the exception heap generalized; exception objects become
  ordinary GC objects.
  - **Precise roots**: stack maps at safepoints. Allocation sites and calls
    are the only safepoints, because only allocation collects, and the
    translator knows every slot's type there. The other roots are typed
    globals and tables, and host handles through
    `swashm_root`/`swashm_unroot`.
  - **Arenas only grow** still holds: freed objects are reused, never
    returned to the region.
  - **Non-moving** because host-held handles and slot copies stay valid
    without relocation, and an arena cannot return memory anyway.
- **Fuel.** Allocation charges in proportion to size, which amortizes
  collection. Collection then needs no separate budget and stays
  deterministic: it is triggered by allocation volume, not by time.
- **The API.** New abstract type codes, struct and array type handles,
  value kinds such as `SWASHM_ANYREF`, and rooting. All of them are
  additive (§2.4).


## 12. Milestones

Each milestone has an objective gate. "All hosts" means the matrix of §9.6.
The interface files are frozen at the start of each milestone and change
only by agreement:

- `include/swashm.h`;
- `src/internal.h`;
- `src/ops.h`;
- `src/opcodes.h`.

### M0: skeleton (one agent)

The tree of §1.1, `CMakeLists.txt`, the full `swashm.h` of §2.2 with stub
functions that return errors, `base.cpp`, `internal.h` with the structs of
§4, the initial `ops.h`, the symbol check, `tests/cconsumer`, the unit test
harness, the tools' platform layers, and scripts for the remote hosts.

**Gate:** builds and passes the symbol check on all hosts, at `-O0` and
`-O2`. `cconsumer` links with `cc` and has no C++ runtime dependency. The
header compiles as C99, C11 and C++20.

### M1: decoder and validator (four agents)

| Owner | Files |
|---|---|
| A | `decode.cpp`, `types.cpp` (sections, constant expressions, canonicalization with singleton groups) |
| B | `valid.cpp`, `valid_simd.cpp`, `opcodes.h` rows; `xlat.cpp` as stubs behind the hooks |
| C | `tests/json.cpp`, `tests/spectest.cpp` (module, `assert_malformed`, `assert_invalid`), `tests/CMakeLists.txt`, `tests/wast2json.cmake` |
| D | `fuzz/fuzz_load.cpp`, `fuzz/main_fuzz.cpp`, seed corpus scripts |

**Gate**, with `--features 2.0`:

- all 719 binary `assert_malformed` and 2,146 `assert_invalid` commands
  reject;
- all 1,599 `module` commands load;
- category mismatches against the expected verdict are listed and either
  fixed or justified;
- `fuzz_load` runs 24 hours clean under ASan and UBSan, tiny arenas
  included;
- validation time per byte stays flat across a 1000x size range.

### M2: translator, scalar interpreter, instantiation (five agents)

`ops.h` payload formats are frozen on day 1.

| Owner | Files |
|---|---|
| A | `xlat.cpp` (aliases, constants, regions and costs, branches, calls) |
| B | `interp.cpp`, `interp_ctl.cpp`, `interp_stop.cpp` |
| C | `interp_num.cpp`, `numeric.cpp` (incl. `softsqrt`, exhaustive unit tests) |
| D | `interp_mem.cpp`, `store.cpp` (memories, tables, bulk operations, reference instructions) |
| E | `instance.cpp`, `api.cpp`, runner completion: the spectest module, all commands |

**Gate**:

- all 27,416 runnable commands of the 90 non-SIMD 2.0 files pass, on all
  hosts, at `-O0` and `-O2`, including i686 and ppc32 big-endian;
- the 15 `assert_exhaustion` commands report `SWASHM_EXHAUSTED`;
- performance within 1.5x of wasm3's geomean;
- `-fstack-usage` of `run()` recorded, with the `-O0` frame under 8 KiB
  (§7.12).

### M3: SIMD (three agents)

| Owner | Files |
|---|---|
| A | `interp_simd.cpp`, `simd.cpp` |
| B | `xlat_simd.cpp` |
| C | SIMD unit tests; the nightly differential against `spectest-interp` |

**Gate:** all 25,477 runnable commands of the 58 `simd/` files pass on all
hosts, ppc32 big-endian and i686 included. GCC 12 and Clang 17 build it.

### M4: complete embedding (four agents)

| Owner | Files |
|---|---|
| A | fuel slicing, suspension, resume, interrupt and yield in `interp.cpp`, `interp_stop.cpp`, `store.cpp` |
| B | the rest of `api.cpp`, `tests/api.c`, the allocator recipes, `doc/embedding.md` |
| C | `fuzz/smith.cpp`, `fuzz/fuzz_exec.cpp`, the instrumented-twin oracle |
| D | `fuzz/diff_wasm3.cpp` and its out-of-tree build |

**Gate**:

- `tests/api.c` passes on all hosts;
- the `spec2-chunk` (Q = 1, 7, 1000), `spec2-reenter`, `spec2-alloc` and
  `spec2-canon` runs pass;
- the fuel digest is identical across the matrix;
- `fuzz_exec` runs 24 hours clean, with all six oracles;
- `diff_wasm3` covers 10 million modules with no unexplained mismatch.

### M5: performance (three agents)

| Owner | Files |
|---|---|
| A | fusions and imm variants in `xlat.cpp` |
| B | `interp_fused.cpp` (new fragment and X-list) |
| C | `bench/` harness, translation throughput, profiles |

**Gate:** §10.3's M5 targets, with every earlier suite still green.

### M6-M9: Wasm 3.0

These are parallel where the files allow.

| Milestone | Owner and files | Gate (`--features 3.0`, wg-3.0 suite) |
|---|---|---|
| M6a tail calls | `xlat.cpp` (call forms), `interp_ctl.cpp` | `return_call.wast`, `return_call_indirect.wast` |
| M6b extended const | `decode.cpp` (constant expressions), `instance.cpp` | top-level files using it |
| M6c relaxed SIMD | `valid_simd.cpp`, `xlat_simd.cpp`, `interp_simd.cpp` | `relaxed-simd/` |
| M7 multi-memory + memory64/table64 | one owner: `decode.cpp` limits and memarg, `xlat.cpp` memory forms, `interp_mem.cpp` `...X` family | `multi-memory/`, `memory64/` |
| M8 typed function refs | `types.cpp`, `valid_ref.cpp`, `interp_ref.cpp` (new), `api.cpp` reference checks | `call_ref`, `br_on_*`, `ref_as_non_null`, `local_init`, `return_call_ref`, and the rest of top-level 3.0 |
| M9 exceptions | `decode.cpp` tags, `valid_exn.cpp`, `xlat_exn.cpp`, `interp_exn.cpp`, the exception heap in `store.cpp`, API | `exceptions/` (converted files, plus excerpts for `try_table` and `tag`); a throw/catch loop of 10^7 iterations keeps region use flat |

Every 3.0 milestone also keeps the 2.0 suite passing under
`--features 2.0`, including the 29 tests whose verdicts differ between 2.0
and 3.0 rules. `smith` and the corpora grow with each feature, owned by the
feature's agent in a separate generator file (`smith_tail.cpp`, ...).

Ordering:

- M6a precedes M8: `return_call_ref` needs both.
- M8 precedes M9: `exnref` uses the typed-reference machinery.
- M7 is independent of both.

GC comes after M9 as its own milestone series, starting from §11.

### Interfaces that make the parallel work possible

- **`internal.h`** freezes the structs. A field addition is a small,
  reviewed change.
- **`ops.h`** has one X-list per fragment: owners append to their own.
- **`opcodes.h`** is the Wasm opcode table, seeded from
  `doc/research/opcodes.tsv`. Each row gives the immediate format,
  validation signature (for example `"ii:i"`), IR op, and feature bit. Most
  numeric opcodes need only a row, and feature agents add rows in
  feature-specific blocks.
- **Hook functions** carry prefixed opcodes from the generic code into
  feature files (`xlatsimd`, `validsimd`, `validexn`, ...). They are
  declared once in `internal.h`, so a new feature does not touch the
  generic switch beyond one line.


## 13. Risks

1. **Fuel on edges is subtle.**
   - Region closing, pending cost lists, `FUEL` splitting and landing pads
     must agree on the cost of every edge.
   - *Mitigation*: an independent oracle (the instrumented twin), plus the
     whole-suite chunked runs.
   - *Fallback*: a `FUEL k` per region keeps the same accounting, at the
     cost of more dispatches.
2. **The size of `run()` at `-O0`.** A large native frame would limit
   reentry depth and pull in `___chkstk_ms`.
   - *Mitigation*: the measured gate in M2, and handler temporaries
     hoisted into a few function-scope variables if needed.
3. **A relocating memory base surprises hosts.** Pointers from
   `swashm_memptr` held across Wasm execution go stale. Writes through
   them land in abandoned arena memory: lost silently, though not a crash.
   - *Mitigation*: documentation, the allocator recipes for a fixed base,
     and API tests that move the base on purpose.
4. **Clang with `-ffp-contract=fast` ignores the pragma.** This only
   matters when a host compiles swashm with its own flags.
   - *Mitigation*: the `fpcontract` unit test and documentation. It cannot
     be fixed at compile time.
5. **`softsqrt` performance on ppc32-class targets.** Correct but slow.
   Hosts can build with `-mcpu=970`-class flags to get `_ARCH_PPCSQ`.
6. **The exception mark adds stack maps early (M9).** It is real work, and
   the leak tests must be strong.
   - *Mitigation*: the code is GC groundwork anyway. It is also deferrable:
     a store-wide byte budget on exposed exceptions is a stopgap that
     reports `SWASHM_EXHAUSTED`, which bounds memory but can stop
     legitimate programs.
7. **The malformed-over-invalid continuation** needs a skimmer that agrees
   exactly with the full decoder on immediates.
   - *Mitigation*: both are driven by `opcodes.h`, and `fuzz_load` compares
     verdicts with and without an injected early invalidity.
8. **Converting the 3.0 exception tests.** wabt cannot convert
   `try_table` and `tag` (TE §9.3). Excerpts converted by hand cover them
   until another converter does.
9. **Performance against wasm3 at M2/M5.** The design matches IN's
   estimates, but those were not measured end to end.
   - *Mitigation*: benchmarks from M2 onward, and a fusion roadmap ordered
     by measurement.
10. **The API without `const`.** C++ hosts with const data need casts.
    Adding `const` later is source compatible, so this is reversible
    either way.
11. **Translation memory.** Pathological bodies can use up to 32 bytes of
    IR per input byte. Sticky out-of-memory handling turns that into
    `SWASHM_LOAD_OOM`; hosts that load untrusted modules size scratch
    accordingly.
12. **Interrupt latency.** It depends on `slice` and on one atomic bulk
    operation. Large bulk operations also check the interrupt flag (§7.6),
    and finer granularity would mean chunking bulk operations later.


## Appendix A: experiments behind the [verified] marks

All were run in the scratchpad, with the M4's Homebrew clang 23.1.6 and
GCC 16.2.0, and rat.local's `powerpc-linux-gnu-gcc` 15.2.

- **Pure C consumer.**
  - Setup: a stand-in static library in the house style, with computed
    goto, the global placement new and `extern "C"` entry points, built by
    a `project(mini LANGUAGES CXX)`. It was consumed by a
    `project(app LANGUAGES C)` through FetchContent, built with Ninja and
    CMake 4.5.1.
  - Results:
    - the link line used `clang` (the C driver);
    - `otool -L` listed only `libSystem`;
    - `nm -u` on the library object printed nothing.
  - With `LANGUAGES C CXX`:
    - the link used `clang++`, and the binary recorded `libc++.1.dylib`;
    - `LINKER_LANGUAGE C` on the library changed nothing;
    - on the consumer's target, CMake appended `-lc++`.
- **Placement new in a namespace**: the error "'operator new' cannot be
  declared inside a namespace".
- **Undefined symbols.** A TU with 64-bit division and modulo, float
  conversions in both directions, popcount, clz, `memcpy`/`memmove` of
  variable size, and struct copy and zeroing was compiled at `-O0`/`-O2`
  for `aarch64-linux-gnu`, `i686-linux-gnu`, `powerpc-linux-gnu`,
  `x86_64-w64-mingw32` and `i686-w64-mingw32`, then inspected with
  `llvm-nm -u`. Results:
  - aarch64 and x86-64 mingw: `memcpy`, `memmove`, `memset` only;
  - i686 Linux: plus `_GLOBAL_OFFSET_TABLE_`, `__divdi3`, `__umoddi3`;
  - i686 mingw: underscore-prefixed `___divdi3`, `___umoddi3`, `_memcpy`,
    ...;
  - ppc32: plus `__fixsfdi`, `__fixunsdfdi`, `__floatdisf`,
    `__floatundidf`.
- **sqrt.**
  - `__builtin_sqrt` with `-O2 -fno-math-errno`:
    - clang `-target powerpc-linux-gnu`: `bl sqrt@PLT`;
    - clang for riscv32-elf: `call sqrt`;
    - ppc64, mips and armv7hf: one instruction.
  - GCC 15.2 for ppc32: `b sqrt` by default and with `-mcpu=7450`;
    `fsqrt` with `-mcpu=970` and `-mcpu=power8`. Only the last two define
    `_ARCH_PPCSQ`.
  - GCC 16 on arm64 macOS: `fsqrt` plus a `b _sqrt` errno path, even
    inside `#pragma GCC optimize("no-math-errno")`.
  - Both compilers define `__NO_MATH_ERRNO__` under `-fno-math-errno`.
- **FP contraction.**
  - GCC 16, default `-ffp-contract=fast`: functions inside
    `#pragma GCC push_options` / `optimize("fp-contract=off")` compiled to
    `fmul`+`fadd`, and a function after `pop_options` to `fmadd`.
  - Clang 23: `#pragma float_control(push)` plus `clang fp contract(off)`
    gave `fmul`+`fadd` inside and `fmadd` after `pop`, under the default
    mode. Under an explicit `-ffp-contract=fast`, both were `fmadd`.
  - No predefined macro reveals the mode.
- **SSE math macros.** Clang targeting `i686-linux-gnu` defines
  `__SSE2_MATH__` with no flags. GCC (`x86_64-linux-gnu-gcc -m32`) defines
  it only with `-msse2 -mfpmath=sse`.
