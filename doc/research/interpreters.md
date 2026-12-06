# Fast WebAssembly interpreters: implementation digest and recommendation

What this covers: how fast Wasm interpreters represent and dispatch code,
measured where possible, and a concrete proposal for swashm's internal
representation (IR), dispatch, frames, control flow and fuel. Decoding and
validation are in `binary-validation.md`; WASI is out of scope.

Parts:

1. wasm3, in depth (read from source).
2. Other designs (WAMR, wasmi, Wizard, CPython 3.14, LuaJIT, papers), mostly
   from memory, with uncertainty stated.
3. The design space, axis by axis, with measurements.
4. The recommendation, a benchmark set, and the wasm3 baseline.
5. Open questions.

**3.0 delta** marks places where Wasm 3.0 changes the picture.

---

## 0. Sources, setup, conventions

| What | Where |
|---|---|
| wasm3 (read-only) | `~/src/wasm3`, HEAD `28ecb9a` ("Implement Atomics"). Main files: `source/m3_exec.h` (ops), `m3_compile.c` (translator), `m3_exec_defs.h`, `m3_config.h`, `m3_config_platforms.h`, `m3_env.c`, `m3_snapshot.c`, `docs/{Interpreter,Performance,Snapshots}.md`, `docs/proposals/Gas Metering.md` |
| Spec, tests | paths relative to `ref/`: `spec-2.0/document/core/...`, `spec-2.0/test/core/*.wast`, 3.0 tests in `testsuite/*.wast` |
| CPython tail-calling interpreter | `~/src/cpython/Python/ceval_macros.h` (about lines 60-150), `Doc/whatsnew/3.14.rst` (about 438-470), `Doc/whatsnew/3.15.rst` (about 2857-2870) |
| GCC `preserve_none` | `~/src/gcc.git`: `9804b23198b3` (x86, 2025-04-13) and `7197d8062fdd` (aarch64, 2025-10-15), both first released in GCC 16.1; documented in `gcc/doc/extend.texi` |
| Not available locally (written from memory) | WAMR, wasmi, Wizard, LuaJIT, JSC IPInt, V8 DrumBrake, Wasmtime/Pulley, and the papers in §2.6 |

**Experiments.** The benchmark sources are copied to `doc/research/interp-bench/`
(see §4.14). The raw runs were done in the session scratchpad, which will be
deleted.

| Machine | Toolchain | Notes |
|---|---|---|
| Apple M4 Max, macOS, arm64 ("M4") | Homebrew clang 23.1.6, GCC 16.2.0 | main machine |
| Intel i9-12900, Windows 11, x86-64 ("i9") | w64devkit GCC 16.2.0 (Win64 ABI) | pinned to a P-core (logical CPU 2) at high priority; unpinned runs drifted onto E-cores and varied up to 2x |
| aarch64 Linux + QEMU user mode | GCC 15.2 cross compilers for i686, armhf, ppc32, ppc64le, riscv64, s390x, x86-64 | correctness only; QEMU timings mean nothing |

**Microbenchmark programs** (`micro/disp.cpp`, `fuel.cpp`, `tramp.cpp`).
There are two register-IR loops:

- ALU: 6 instructions per iteration (mul, add, shr-imm, xor, add-imm,
  branch-if-less-unsigned).
- MEM: 7 instructions (and-imm, shl-imm, bounds-checked load32, add,
  bounds-checked store32, add-imm, branch).

`stack_tos` is the ALU loop written as Wasm-style stack code: 19 instructions
per iteration, because `local.get`/`local.set`/`const` are separate
instructions, with the top of stack cached in a register. All numbers are ns
per VM instruction, best of 3, 10^8 iterations, written ALU/MEM.

---

## TL;DR: the recommendation

1. **Translate, don't interpret in place.** Each function is translated once,
   eagerly, in a single linear pass fused with validation. The target is a
   register IR over 8-byte frame slots.
2. **Encoding.** An instruction is an 8-byte handler cell plus an 8-byte
   payload cell. Wide forms add more cells. Operands are u16 frame-slot
   indices. i32 immediates and branch displacements go inline. A frame may use
   at most 65,535 slots; larger functions are rejected as an implementation
   limit. The conformance suite needs about 1,100.
3. **Dispatch.** Direct threading: handlers are functions that `musttail`-call
   the next handler, with signature `(ip, fp, mem, ctx)`. Add
   `preserve_none` where it works (clang 19+ and GCC 16+, x86-64 and aarch64
   only, not under ASan). For PowerPC, MIPS and old compilers there is a
   trampoline fallback built from the same handler bodies; it measured
   1.5-2.6x slower.
4. **A slot is a stack depth.** The slot index is the cumulative width of the
   stack below a value, so no slot allocator is needed.
   - `local.get` becomes an operand alias.
   - `local.set`/`local.tee` retargets the instruction that produced the value.
   - Branch values move as one contiguous span.
   - `br_table` entries are (displacement, destination) pairs. Size is
     O(targets), with no copy stubs.
5. **No native recursion.** An explicit value stack and an explicit
   frame-record stack live in arena memory. Arguments and results overlap the
   caller's temps, so passing them copies nothing. The only native calls are
   host calls, and reentry from the host is depth-limited.
6. **Every slot write is full width.** i32 and f32 values are zero-extended to
   64 bits. Copies then never need to know the type, and store-to-load
   forwarding always succeeds.
7. **Memory.** Bounds checks are explicit, in u64 arithmetic. The memory base
   never moves because capacity is reserved at instantiation. The current size
   lives in `ctx`.
8. **Fuel.**
   - Units are Wasm instructions.
   - Each straight-line region is charged on entry by a `fuel` instruction,
     emitted only when metering is enabled.
   - On exhaustion, execution stops *before* the region. Resuming is simply
     re-dispatching.
   - Bulk operations charge in proportion to their length.
   - The counter lives in `ctx`. That measured about 0% at region granularity,
     whereas decrementing a counter in memory on every instruction costs
     8-155%.
9. **Fusions to do first:**
   - compare+branch: every i32/i64 compare and `eqz`, forward and backward, and
     also for `if`;
   - compare-with-imm16 + branch;
   - ALU with imm32;
   - load/store with the offset inline;
   - 4-operand `select`;
   - copies;
   - `br` with a span move.

   After that, measure before adding a frame constant pool, compare+select, or
   specialized call/entry/return forms.
10. **Expected speed.** About wasm3's speed for a first version. 1.1-1.5x
    faster than wasm3 on loop-heavy code once loop-latch fusion and a constant
    pool exist. This is an estimate, not a measurement. On this M4, wasm3 is
    1.5-12x slower than native clang -O2 (geometric mean 5.7x) on the
    benchmark set in §4.14.

---

## 1. wasm3 in depth

### 1.1 Code representation

- **Code words.** Code is an array of `code_t` (`void *`) words in code pages
  (`m3_code.c`; `d_m3CodePageAlignSize` is 32 KiB). An op is one
  function-pointer word followed by its immediates. *Every* immediate takes a
  whole word: slot offsets, constants, branch-target and function pointers. On
  64-bit hosts that is 8 bytes each.
- **Page overflow.** When a page fills, `EnsureCodePageNumLines`
  (`m3_compile.c:318`) moves on to a fresh page and links the two with
  `op_Branch`.
- **Else blocks.** An `else` body is compiled onto a separate page
  (`CompileElseBlock`, `:4362`). An `if` that has results but no `else` gets a
  synthesized empty else: the compiler steps the Wasm cursor back
  (`o->wasm--`) and compiles again.
- **Lazy compilation.** A call to an uncompiled function emits `op_Compile`
  (`m3_exec.h:1735`). It compiles the callee on first execution and patches
  itself into `op_Call`.

### 1.2 Dispatch: tail-call threading

- **Op signature** (`m3_exec_defs.h`):
  `m3ret_t op(pc_t _pc, m3stack_t _sp, M3MemoryHeader *_mem, m3reg_t _r0, f64 _fp0)`.
  `nextOp()` is `M3_MUSTTAIL return ((IM3Operation)*_pc)(_pc + 1, _sp, _mem, _r0, _fp0)`.
- **The return value is the control channel**:
  - NULL means "function returned";
  - a C string is a trap;
  - a loop-identity pointer means "continue that loop";
  - sentinels signal suspension and pending exceptions.
- **When musttail is used.** `M3_MUSTTAIL` applies only when the compiler has
  `musttail` and `M3_HAS_TAIL_CALL` is set (`m3_config_platforms.h:86-106`).
  The latter is off for m68k, microblaze, powerpc and sh. Otherwise wasm3 hopes
  the optimizer emits tail calls anyway. Where it doesn't, every op adds a
  native frame until the next return point. `docs/Performance.md` lists
  microcontroller builds without TCO using 8.1-10.6 KB of native stack for
  `fib(24)`, against 1.3 KB with TCO.
- **`preserve_none`.** Added in commit `a5832d6` (2026-08-31), only on
  x86-64/aarch64, only when the tail call is guaranteed, and never under ASan.
  The config comments give the reasons: on AArch64 the convention conflicts
  with x19 as a base pointer, and LLVM refuses it on x86-64 under ASan.
  `d_m3PreloadNextOp` (default 0) can load the next op pointer early.

### 1.3 Register caching (`_r0`, `_fp0`) and variant explosion

- `_r0` (i64) and `_fp0` (f64) hold the stack top when it was just produced.
- Ops are specialized by where their operands live:
  - unary ops have `_r` and `_s` forms;
  - binary ops have `_rs`, `_sr`, `_ss` (commutative ops drop `_sr`);
  - stores have more.

  `docs/Interpreter.md` notes that one extra cached register means about
  10 variants per op.
- The compiler tracks whether the stack top is in a register. Before anything
  that would clobber it (a block boundary, a call, a second producer) it spills
  it (`PreserveRegisterIfOccupied`, `PreserveRegisters` at `:1102`).

### 1.4 Slot mapping of stack values and locals

- **Slot size.** Slots are 4 bytes by default (`d_m3Use32BitSlots=1`). i64 and
  f64 take two aligned slots, v128 takes four. Arguments and returns use
  `c_ioSlotCount=2`.
- **Frame layout.** `[return slots][arg slots][locals][constants][temps]`.
- **Constants.** At most `d_m3MaxConstantTableSize` (120) per function.
  `ReserveConstants` (`:6331`) sizes the area before translation by scanning
  the body's raw bytes for anything that looks like a `*.const` opcode,
  without decoding. Overestimating only wastes slots, and underestimating
  falls back to `op_Const`, so the guess is harmless. `PushConst` (`:1259`)
  deduplicates constants by linear search. `op_Entry` copies
  them into every new frame with `memcpy`, so a constant operand costs nothing
  inside a loop. Once the table is full, constants fall back to
  `op_Const32/64`.
- **Temps** come from a first-fit scan (`AllocateSlotsWithinRange`, `:953`).
  Limits: stack height `d_m3MaxFunctionStackHeight` = 8000, function slots
  `d_m3MaxFunctionSlots` = 16000.
- **`local.get`** pushes an *alias* of the local's slot and emits no code.
- **`local.set`** must first preserve any stack entry that still aliases the
  local. `FindReferencedLocalWithinCurrentBlock` (`:1523`) scans the whole
  stack for this on every `local.set`, which is O(height), and emits a copy.
- **Block entry.** Before every `block`, `loop`, `if` and `else`,
  `PreserveArgsAndLocals` (`:3494`) and `PreserveRegisters` materialize all
  aliases. Materializing at a later `local.set` would be wrong:
  - the copy would not run on every path into the join after `end`, so after
    the join neither the local nor the temp slot would be valid on all paths;
  - inside a loop it would run again on every iteration.
- **Folding** (`d_m3FoldSetLocal=1`). A `local.set` right after the producer
  patches the producer into an `_f` variant that writes the local directly.
  The `_f` variant also keeps the value in `_r0`.
- **Fused branches** (`d_m3FuseBranch=1`, `:620-673`, `:2197`).
  - An i32 compare followed by `br_if` or `if` becomes one op
    (`<T>_BranchIf_<Name>_{rs,sr,ss}`, `<T>_If_<Name>_*`), plus
    `i32_BranchIfEqz_r/_s`.
  - Only i32 and u32 compares are fused, and only for forward targets. A
    `br_if` to a loop label still compiles to a compare into `_r0` followed by
    `op_ContinueLoopIf` (`:2289`).

### 1.5 Branches that carry values, and `br_table`

- **Result slots** are allocated at block entry. `ResolveBlockResults`
  (`:1641`) copies values into them at `end` and at each branch, using
  `CopyStackSlotsR` (`:1582`). That function recurses per value, looks for
  collisions between source and destination slots, and routes through temp
  slots. It is O(n²) in the number of values.
- **`br_if` with values** uses `op_BranchIfPrologue_r/_s`, which jumps over a
  copy prologue when the branch is not taken.
- **`br_table`.** `Compile_BranchTable` (`:2375`) emits `op_BranchTable`
  (`m3_exec.h:3136`): `[slot][count][target pointers...]`.
  - Targets that need copies get stubs (copy sequence plus branch) on a
    separate page.
  - Stubs are deduplicated per label within one `br_table` (commit `d8bc5fc`).
  - Forward targets without values are patched directly.
  - Size is O(distinct labels × values) per `br_table`.
- **Branches to a loop** emit `op_ContinueLoop`, which *returns* the loop's
  identity pointer up to the native frame of `op_Loop` (§1.7).

### 1.6 Calls and frames

- **Argument placement.** `CompileCallArgsAndReturn` (`:2516`) copies the
  arguments into slots above the highest slot in use, 64-bit aligned. The
  callee's frame starts there: its return and argument slots overlap the
  caller's temps.
- **`op_Call`** (`m3_exec.h:946`):
  1. `d_m3CheckNativeStack()`;
  2. a real, non-tail C call `Call(callPC, sp, _mem, ...)`;
  3. on return, reload `_mem` from `memory->mallocated`, because memory may
     have moved;
  4. `nextOp()`.

  So every Wasm call level costs at least one native frame.
- **`op_Entry`** (`:1897`):
  - checks value-stack room with `EntryFits`
    (`_sp + maxStackSlots < _mem->maxStack`) and traps on overflow;
  - zeroes the locals (`memset`) and copies in the constants (`memcpy`);
  - tail-calls into the body.

  `op_Return` returns NULL back up the native chain.
- **Tail calls.** `op_ReturnCall` (`:1116`) `memmove`s the arguments down to
  the frame base and jumps.
- **Host calls.** `op_CallRawFunction` (`:1213`) calls
  `fn(runtime, ctx, sp, memData)`, swapping `runtime->stack` so the host can
  reenter.
- **`call_indirect`** (`:1041`): table bounds check, null check, and a type
  check by comparing `funcType` pointers. It compiles the callee lazily.
- **Switching memory.** Cross-module calls are bracketed by a pair of
  `op_SetMemory` ops that swap `_mem` to the callee module's memory 0 and back
  (`EmitSetMemoryPtr`, `m3_compile.c:2745`, emitted at `:2821` and `:2841`).
  Multi-memory accesses to a memory other than 0 use the same pair around the
  access (`:2956-3066`).

### 1.7 Loops

`op_Loop` (`:1953`) keeps a native frame for as long as the loop runs:

```
do { r = nextOpImpl(); _mem = memory->mallocated; } while (r == _pc);
```

A back-edge returns its loop id through every handler frame up to this point,
which then calls into the body again. So every iteration costs a return plus an
indirect call, on top of the 2 dispatches for the compare and
`op_ContinueLoopIf`. Nested loops nest native frames.

### 1.8 Bounding the native stack

Because calls, loops and `try_table` recurse natively, wasm3 needs a guard:

- Limits: `d_m3MaxNativeStack` = 8 MiB − 128 KiB, and a margin
  `d_m3NativeStackMargin` = 64 KiB.
- `op_Call`, `op_CallIndirect`, `op_Loop` and `op_TryTable` probe
  `__builtin_frame_address(0) < runtime->stackLimit`.
- The limit is set on entry (`RunCodeChecked`, `m3_env.c` around 1906) from
  the current frame address, clamped by `m3_HostStackBase` where that is
  available.

The guard is heuristic: it assumes the native stack is at least
`d_m3MaxNativeStack` deep.

### 1.9 Gas metering (commits `249589f`, 2026-09-03, and `625046b`, 2026-09-25)

- **Costs** come from ewasm's table, in units of 1/10000 gas
  (`m3_compile.c` about 5800-6040):

  | Kind | Cost |
  |---|---|
  | nominal | 1 |
  | arithmetic | 45 |
  | shifts | 67 |
  | branches | 90 |
  | `memory.size` | 100 |
  | memory access | 120 |
  | "heavy" ops | 10000 |
  | division | 36000 |
  | `end` | 0 |
  | each local, at function entry | 1 |

- **Segments.** `MeterOpcode` (`:6000`) sums costs per straight-line segment.
  The total is *prepaid* by an `op_UseGas u32` emitted at the segment start.
  Segments end at `loop`, `if`, `else`, `end`, `br`, `br_if`, `br_table`,
  `return` and `return_call*`.
- **`op_UseGas`** (`m3_exec.h:1833`) subtracts from `runtime->gasRemaining`, an
  i64 in the runtime struct, reached through `_mem`. When the result goes
  negative it either:
  - traps with `m3Err_trapOutOfGas`; or
  - in a suspendable runtime, sets `suspendRequested` and keeps running to the
    next pause point. Pause points are loop back-edges
    (`op_ContinueLoop_Suspendable`) and function entry (`op_EntryCheck`).
- **Instrumentation is decided at compile time.** It is emitted only if a gas
  limit was set before the function was compiled.
- **Resource caps.** `625046b` adds `m3_SetResourceLimit`,
  `m3_GetResourceLimit` and `m3_GetResourceUsage` (memory bytes, table
  elements, gas units, continuations), with `M3_GAS_UNITS_PER_GAS` = 10000.
- **Measured overhead** (bounds-checked build, `--gas-limit 1e12`, CPU time on
  the M4):

| kernel | fib | sieve | matmul | crc32 | sha256 | mandel | heapsort | vm | nbody | memops |
|---|---|---|---|---|---|---|---|---|---|---|
| metered / plain | 1.14 | 1.15 | 1.02 | 1.00 | 1.03 | 1.03 | 1.19 | 1.08 | 1.03 | 1.04 |

Short segments are what cost: fib and heapsort have many small blocks, so they
pay one extra dispatch per segment.

### 1.10 Snapshots and resumption (`m3_snapshot.c`, 3825 lines; `docs/Snapshots.md`)

- **Suspending** unwinds the native stack with `m3Err_continuationSuspended`.
  Each op that holds a native frame (`Call`, `Loop`, `Entry`, `TryTable`)
  records an `M3Frame` as it unwinds (`RecordCallFrame`, `RecordLoopFrame`,
  `RecordEntryFrame`, `RecordTryFrame`).
- **Resuming** rebuilds the native frames recursively (`ReplayFrames`,
  `m3_exec.h` about 2436).
- **Safepoint maps.** The compiler records one per call and per back-edge.
  They translate slot layout into Wasm-level locals and operand stacks, so a
  snapshot is portable across architectures, byte orders and slot widths.
- **Lesson.** All of this complexity exists because Wasm frames live on the
  native stack. An interpreter that keeps all Wasm state in its own stacks gets
  suspension almost for free: save `ip` and `fp`, then return (§4.10).

### 1.11 Memory bounds checking

- **Layout.** `_mem` points to an `M3MemoryHeader` (`length`, `runtime`,
  `maxStack`) that sits immediately before the data:
  `m3MemData(mem) == header + 1`.
- **Check.** `(u64)(u32)addr + offset + size <= _mem->length`, in u64, so it
  cannot overflow. The access is then a `memcpy`, plus `M3_BSWAP_*` on
  big-endian hosts.
- **Guarded mode.** `d_m3GuardedMemory` reserves 8 GiB per memory so that
  out-of-bounds accesses fault and become traps. It is on by default in this
  macOS build. On the M4 it made no measurable difference against explicit
  checks (§1.13).
- **memory64.** `op_CheckAddr64` folds the offset in with an overflow check.
- **Growth.** `memory.grow` (`op_MemGrow`, `:1303`) may reallocate. Every op
  that can call out (`op_Call`, each `op_Loop` iteration) reloads `_mem`.

### 1.12 Weaknesses

| Weakness | Consequence | Severity for swashm's goals |
|---|---|---|
| Native recursion for calls, loops and `try_table` | Native-stack probes with a heuristic limit; back-edge = return + call; suspension needs 3.8 kLOC of frame recording and replay; host stack depth is tied to Wasm call depth | high: "airtight" wants a hard bound, not a heuristic |
| Depends on TCO | Without `musttail` (powerpc in wasm3's config, GCC < 15, clang < 13) the native stack grows per op until the next return point | high |
| Code density | 8 bytes per immediate on 64-bit hosts; `_r`/`_s`/`_rs`/`_sr`/`_ss`/`_f` variants multiply the handler count | medium |
| Superlinear compile steps | alias scan on every `local.set` (O(height)); first-fit slot allocator; `CopyStackSlotsR` O(n²); `br_table` stubs O(labels × values); constant dedup by linear search (bounded at 120); separate else pages; the fake-else re-parse | medium: an attacker controls the input, so translation should be strictly linear |
| Fusion gaps | compare+branch only for i32 and only forward; loop latch = compare + `ContinueLoopIf` + return + call | medium (performance) |
| Dead code | still emitted after `br`/`return` (as read; not measured) | low |

### 1.13 Measured baseline: wasm3 against native

CPU seconds, best of 3, on the M4. "guarded" is the default build;
"checked" adds `-Dd_m3GuardedMemory=0`. Kernels and commands are in §4.14.

| kernel (n) | native clang -O2 | wasm3 guarded | wasm3 checked | checked / native |
|---|---|---|---|---|
| fib (35) | 0.017 | 0.17 | 0.17 | 10.0 |
| sieve (30) | 0.062 | 0.30 | 0.31 | 5.0 |
| matmul (20) | 0.043 | 0.23 | 0.24 | 5.6 |
| crc32 (400) | 0.045 | 0.12 | 0.12 | 2.7 |
| sha256 (1000) | 0.037 | 0.45 | 0.45 | 12.2 |
| mandel (1000) | 0.042 | 0.18 | 0.18 | 4.3 |
| heapsort (20) | 0.089 | 0.68 | 0.69 | 7.8 |
| vm (30000) | 0.184 | 1.44 | 1.38 | 7.5 |
| nbody (3000000) | 0.095 | 0.93 | 0.98 | 10.3 |
| memops (2000000) | 0.054 | 0.08 | 0.08 | 1.5 |

The geometric mean is 5.7x slower than native. Explicit bounds checks cost
nothing measurable here, which supports never using guard pages (§3.11).
The native crc32 run is short (0.045-0.075 s across sessions), so its ratio
is noisy: a later rerun of `run.sh` gave 1.8x. All other ratios reproduced
within about 10%.
`memops` is mostly `memory.copy`/`memory.fill` (LLVM lowers `memcpy` to them
with bulk memory enabled), so it runs at native speed.

---

## 2. Other designs (mostly from memory; verify before relying on numbers)

### 2.1 WAMR: classic and fast interpreters

- **Classic** interprets the original bytecode as a stack machine, decoding
  LEB128 immediates at run time. It computes block end and else addresses
  lazily into a small cache. Dispatch uses labels-as-values with GCC and clang.
- **Fast interpreter** (about 2020) translates at load time into an internal
  code:
  - operands are signed 16-bit slot offsets relative to the frame;
  - handler addresses are stored in the code (direct threading) when
    labels-as-values is available;
  - locals and a per-function constant area are addressed directly, so most
    `local.get`/`const` pushes disappear;
  - like wasm3, it makes "preserve" copies when a local is overwritten while
    still referenced on the stack.
- **Claims.** WAMR's documentation says the fast interpreter is about 2x faster
  than classic (I also remember "150% faster") and uses about 2x the memory for
  code. I am not sure how many fused compare+branch forms it has.
- **2019.** In wasm3's CoreMark table (`docs/Performance.md`), WAMR (classic at
  the time) is 8.1x slower than wasm3.

### 2.2 wasmi: register bytecode (v0.32+, 2024)

- **IR.** Rust enum instructions of about 8 bytes. Register operands are `i16`
  frame indices.
  - Negative indices name per-function constants. I believe they are copied
    into the frame below the registers on each call; not verified.
  - `*Imm16` forms take small constants inline.
  - Fused compare+branch (`BranchI32LtS` and friends), with Imm16 forms.
  - Moves: `Copy`, `Copy2`, `CopySpan`, `CopyMany`.
  - A `local.set` right after a producer replaces the producer's result
    register, like wasm3's fold.
- **Alias tracking.** A per-local reference structure makes the "is this local
  still referenced on the stack?" check cheap. That is the right fix for
  wasm3's O(height) scan.
- **Limits.** Functions that exceed the register space are rejected; I am not
  aware of a fallback.
- **Fuel.** A `ConsumeFuel` instruction at each basic block start, with costs
  set through a `FuelCosts` table (a base cost plus per-item costs for bulk
  ops). Exhaustion traps; I am not sure whether it can resume.
- **Other.** Translation, and optionally validation, can be lazy. Dispatch is a
  Rust `match` loop, since stable Rust has no guaranteed tail calls, so its
  gains come from the IR rather than from dispatch. Its authors reported it
  comparable to or faster than wasm3 on many benchmarks (numbers not recalled).

### 2.3 Wizard's in-place interpreter (Titzer, OOPSLA 2022)

- **Execution.** Runs the original bytes. Dispatch is by opcode byte through a
  table, and LEB128 immediates are decoded inline with a fast path for
  1-byte LEBs.
- **Side table.** Validation builds one entry per branch: pc delta, side-table
  delta, number of values to copy, number to pop. A branch applies its entry;
  `else` and `end` do nothing at run time.
- **Tradeoff.** Startup cost is validation only, and memory is the Wasm bytes
  plus a small side table. Peak speed is lower than translators. My
  recollection is that it fell between WAMR classic and wasm3 or WAMR fast; the
  exact factor is uncertain.
- **Adoption.** JavaScriptCore's IPInt (2023-24) adopted the
  in-place-plus-side-table design for its memory savings.
- **For swashm.** Speed is the priority and arena memory is cheap, so
  translation wins (§3.1).

### 2.4 CPython 3.14's tail-calling interpreter (verified in local source)

- **Dispatch.** Each bytecode handler is a separate function.
  `TAIL_CALL_PARAMS` are `frame, stack_pointer, tstate, next_instr,
  instruction_funcptr_table, oparg`. Dispatch is
  `Py_MUSTTAIL return ((py_tail_call_funcptr *)instruction_funcptr_table)[opcode](TAIL_CALL_ARGS)`.
  This is *indirect* threading with the table passed as an argument, which
  keeps the 16-bit code units compact and lets instrumentation swap the table.
  It needs both `musttail` and `preserve_none`.
- **Results.**
  - 3.14 whatsnew: 3-5% geometric-mean speedup on pyperformance over the
    computed-goto build with clang 19, on x86-64 and AArch64; PGO recommended.
  - 3.15 whatsnew: MSVC 18's tail-calling build is 15-20% (range 14-40%) faster
    than switch dispatch on Windows x86-64.
- **Lesson.** Over computed goto the gain is small and comes from giving each
  handler its own register allocation, not from cheaper dispatch. Over switch
  the gain is large. Both findings match §3.5.

### 2.5 LuaJIT's interpreter (from memory)

- **Implementation.** Assembly per architecture via DynASM.
- **Instructions** are 32 bits: an 8-bit opcode and an 8-bit A, then either a
  16-bit D or 8-bit B and C. Each handler fetches and decodes the *next*
  instruction (opcode, A, D into registers) before finishing its own work,
  hiding decode latency.
- **Dispatch.** The dispatch table base is pinned in a register. Hooks
  (debugging, profiling, trace recording) are installed by swapping the table,
  so the normal path pays nothing for instrumentation.
- **Operand kinds are in the opcode**: `ADDVN` (variable + numeric constant),
  `ADDNV`, `ADDVV`, and `KSHORT` for a 16-bit immediate. Compares (`ISLT` and
  friends) are always followed by a `JMP` whose target the compare reads: a
  fused compare+branch in two instruction slots.
- **Lessons for swashm:**
  - give constant operands their own variants;
  - fuse compare+branch;
  - decide on instrumentation at translation time (emit `fuel` only when
    metering), the direct-threading analogue of swapping the table.

### 2.6 Published results

- **Shi, Gregg, Beatty, Ertl**, "Virtual Machine Showdown: Stack Versus
  Registers" (VEE 2005; TACO 2008). JVM code translated to register form ran
  about 47% fewer VM instructions, with code about 25% larger, and was roughly
  25-32% faster depending on dispatch (approximate).
- **Davis, Beatty, Casey, Gregg, Waldron**, "The Case for Virtual Register
  Machines" (IVME 2003): a similar reduction in instruction count.
- **Ierusalimschy, de Figueiredo, Celes**, "The Implementation of Lua 5.0"
  (JUCS 2005): Lua 5.0 switched to a register VM, with operands indexing frame
  slots and constants as a separate operand kind, and got faster than Lua 4.
- **Ertl & Gregg**, "The Structure and Performance of Efficient Interpreters"
  (JILP 2003): dispatch costs are dominated by indirect-branch mispredictions;
  threaded code helps.
- **Rohou, Swamy, Seznec**, "Branch Prediction and the Performance of
  Interpreters: Don't Trust Folklore" (CGO 2015): with ITTAGE-class predictors
  (Haswell and later), switch mispredictions largely vanish and the advantage
  of threading shrinks.
- **Casey, Ertl, Gregg** (TOPLAS 2007): handler replication and
  superinstructions improve prediction.
- **Proebsting**, "Optimizing an ANSI C Interpreter with Superoperators"
  (POPL 1995).
- **This study** (§3.2): on the same loop, register form was 1.3-2.6x faster
  per iteration than stack form with a cached top of stack.

### 2.7 Others, briefly

- **Wasmtime fuel** (from memory):
  - about 1 unit per operator, with a few structural operators free (I believe
    `nop`, `drop`, `block`, `loop`, `end`, `else`);
  - compiled code keeps the counter in a local and flushes it before calls,
    checking for exhaustion at loop headers and function entry;
  - exhaustion traps, or yields when an async yield interval is set;
  - "epoch interruption" is a cheaper, nondeterministic alternative.
- **Wasmtime Pulley** (2024-25): an interpreter target for Cranelift. Register
  allocation is done by Cranelift, and there are macro-ops. It shows how good
  an interpreter IR can get with an optimizing compiler in front, which a
  single-pass design cannot match.
- **V8 DrumBrake** (2024): a slot-based Wasm interpreter for jitless mode. As I
  recall it is wasm3-inspired, with tail-call-threaded handlers generated by
  V8's builtins machinery. Uncertain.

---

## 3. The design space

### 3.1 In place or translated

| | In place (Wizard, WAMR classic, JSC IPInt) | Translated (wasm3, WAMR fast, wasmi) |
|---|---|---|
| Startup | validation plus side table | plus one translation pass (linear) |
| Memory | Wasm bytes plus a small side table | IR, roughly 4-8x the code bytes (my estimate: 16 bytes per instruction for about 60% of Wasm instructions) |
| Per-instruction work | LEB decoding, table dispatch, one dispatch per `local.get`/`local.set`/`const` | fixed-width operands, direct threading, register addressing |
| Debugging | pc is the Wasm offset | needs a map from IR offsets to Wasm offsets (sparse; only consulted on traps) |

**Choice: translate.** Speed is the stated priority. Keep a sparse map from IR
offsets to Wasm byte offsets, recorded at trapping instructions and calls, for
error reports and backtraces.

### 3.2 Stack IR or register IR

ALU loop, ns per iteration:

| | register IR, direct threaded (6 insns) | stack IR + TOS register (19 insns) | ratio |
|---|---|---|---|
| M4, clang -O2 | 6 × 0.495 = 2.97 | 19 × 0.404 = 7.68 | 2.6x |
| M4, GCC 16 -O2 | 6 × 0.626 = 3.76 | 19 × 0.464 = 8.82 | 2.3x |
| i9, GCC 16 -O2 | 6 × 0.593 = 3.56 | 19 × 0.237 = 4.50 | 1.26x |

- **Why register wins.** Cost per instruction is similar; the win is fewer
  instructions. How much depends on the microarchitecture: the i9 runs simple
  stack ops at about 1.2 cycles each, the M4 needs about 1.8. The register form
  never lost.
- **Why it is easy for Wasm.** Validation fixes the stack height and types at
  every instruction, so stack positions map to frame slots statically.
- **Costs.** Translator complexity (alias tracking, materialization rules,
  §4.6) and wider instructions (up to 3 operands).

**Choice: register IR.**

### 3.3 Operand width

| Width | Max slots | 3-operand payload | Notes |
|---|---|---|---|
| u8 | 255 | 3 bytes (LuaJIT-style) | too small: real functions exceed 255 values |
| u16 | 65,535 | 6 bytes; with a spare u16 or an i32, fits one 8-byte cell | see below |
| u32 | 4G | 12 bytes, so 24-byte instructions | doubles the payload for no practical gain |

Data for u16:

- The largest valid conformance-test function has 1,055 locals
  (`spec-2.0/test/core/skip-stack-guard-page.wast`, found by converting all
  2.0 tests with `wast2json` and scanning with `wasm-objdump`).
- Larger local counts appear only in malformed modules: `binary.wast` lines
  351 and 367, `assert_malformed "too many locals"`.
- Web engines limit functions to 50,000 locals (JS API limits; from memory,
  that section is not in `ref/`).
- The spec allows embedder limits on locals, body size and nesting depth:
  `spec-2.0/document/core/appendix/implementation.rst` §Syntactic Limits /
  Structure.

**Choice: u16 slot indices relative to `fp`.** Reject a function whose frame
needs more than 65,535 slots (params + locals + constant pool + maximum
operand-stack slots + call overlap) with an implementation-limit error at
translation time. If that is ever too small, a second handler set with u32
operands can be instantiated from the same templates (§4.4), at the cost of
twice the handler code.

### 3.4 Instruction encoding

Measured (same handlers, different encoding):

| Encoding | Bytes per typical instruction | M4 clang | i9 GCC |
|---|---|---|---|
| `tail_dir`: 8-byte handler pointer + 8-byte payload | 16 | 0.495/0.503 | 0.593/0.571 |
| `tail_off`: 32-bit handler offset + 2 × u16, extra word for the third operand or imm32 | 8-12 | 0.500/0.494 | 0.680/0.737 |
| `tail_ind`: u16 opcode + 3 × u16 operands, table passed as argument (CPython-style) | 8 | 0.566/0.577 | 0.729/0.701 |

- **Handler offsets** tie on the M4 and are 15-30% slower on the i9: there is
  an extra add, and the 5th argument (the base) goes on the stack under Win64.
- **Indirect threading** costs 14-23% (one more dependent load per dispatch).

**Choice: 16-byte base instructions.** Cell 0 holds the handler pointer (a
union with `u64`, so the layout is the same on 32-bit hosts); cell 1 holds the
payload. Wide forms append cells. Branch displacements count cells. This is the
fastest or tied everywhere, it is simple, and a debugger symbolizes handler
pointers directly. Revisit 8-byte encodings only if IR size becomes a problem;
an encoder API keeps that change local.

Payload layouts (cell 1):

| Form | Fields | Used by |
|---|---|---|
| `DABx` | u16 dst, u16 a, u16 b, u16 spare | 3-operand ALU, compares that produce a value |
| `DAI` | u16 dst, u16 a, i32 imm | ALU with imm32, loads (imm = memarg offset), `const32` (a unused) |
| `ABI` | u16 a, u16 b, i32 imm | stores (a = address, b = value, imm = offset), compare+branch (imm = displacement) |
| `AhI` | u16 a, i16 k, i32 disp | compare-with-imm16 + branch |
| `DCAB` | u16 dst, u16 cond, u16 a, u16 b | `select` |
| `DSN` | u16 dst, u16 src, u16 count, u16 spare | span move; extra cell holds the displacement for `br` with a move |

### 3.5 Dispatch technique

All variants, ns per VM instruction, ALU/MEM, -O2 ("PN" = `preserve_none`):

| Variant | M4 clang | M4 clang PN | M4 GCC 16 | M4 GCC 16 PN | i9 GCC 16 |
|---|---|---|---|---|---|
| switch | 0.745/0.669 | 0.738/0.684 | 0.856/0.954 | 0.944/1.041 | 0.726/0.680 |
| computed goto, indirect (`cgoto_ind`) | 0.581/0.587 | 0.595/0.595 | 0.685/0.708 | 0.730/0.717 | 0.634/0.629 |
| computed goto, direct (`cgoto_dir`) | 0.494/0.496 | 0.497/0.505 | 0.573/0.575 | 0.548/0.549 | 0.588/0.592 |
| musttail, direct (`tail_dir`) | 0.495/0.503 | 0.514/0.515 | 0.626/0.586 | 0.568/0.556 | 0.593/0.571 |
| musttail, indirect (`tail_ind`) | 0.566/0.577 | 0.577/0.587 | 0.651/0.656 | 0.624/0.639 | 0.729/0.701 |
| trampoline, state in arguments | 0.757/0.833 | | 0.773/0.776 | | 1.563/1.451 |
| trampoline, state in a struct | 0.803/0.869 | | 0.788/0.792 | | 1.168/1.080 |

Reading the table:

- **Direct threading is fastest everywhere**, and musttail matches computed
  goto: 0.495 vs 0.494 (M4 clang), 0.593 vs 0.588 (i9). GCC's musttail is
  2-9% behind its computed goto without PN and within 4% with it.
- **Switch** is 1.15-1.7x slower than direct threading.
- **The trampoline** (handlers return the next `ip` to a `while` loop; no tail
  calls needed) is 1.5-1.7x slower on the M4 and 1.9-2.6x on the i9. That is
  acceptable as a portability fallback.
- **`preserve_none` is neutral here**, because these tiny handlers use few
  registers. It pays off in larger handlers that would otherwise save and
  restore callee-saved registers (CPython's 3-5%). On the i9 (Win64) it has no
  effect, because GCC treats it as `no_callee_saved_registers` under the MS ABI
  and leaves the argument registers alone (verified on that host).

**Why musttail rather than computed goto, at equal speed:**

- each handler is its own function and gets its own register allocation;
- handlers can be C++ template instantiations (labels cannot);
- slow paths can be out-of-line functions reached by tail call;
- handlers can be spread over several translation units;
- no single giant function that compilers handle badly;
- the same bodies compile as the trampoline fallback (§4.4).

**Compiler and target support** (verified: compile with `-c`, and run where a
host or QEMU was available):

| | clang (23.1.6 tested) | GCC (16.2 native, 15.2 cross) |
|---|---|---|
| `musttail` exists since | clang 13 | GCC 15 |
| `musttail` through a function pointer works on | x86-64 (Linux, Windows MSVC and MinGW), i686 (Linux, Windows), aarch64 (Linux, Windows), armv7, thumbv7m, riscv32/64, s390x, loongarch64, wasm32 | x86-64, i686 (also `-fPIC`), aarch64, armhf, riscv64, s390x, ppc32 (non-PIC), ppc64le with `-mcpu=power10` (PC-relative) |
| fails on | **all PowerPC** ("indirect calls cannot be tail called on PPC"), **MIPS** (backend error) | **ppc64le without pcrel** and **ppc32 `-fPIC`** ("cannot tail-call: target is not able to optimize the call into a sibling call") |
| at -O0 | real tail jumps (verified: 120M transitions on the M4, no stack growth) | same; cross builds ran 38M transitions at -O0 under QEMU |
| `preserve_none` exists since | clang 19 | GCC 16 (`9804b23198b3` x86, `7197d8062fdd` aarch64); GCC 15 warns "attribute directive ignored" |
| `preserve_none` targets | x86-64 and aarch64 only (clang 23 ignores it with a warning on i686, armv7, riscv64, s390x, loongarch64) | x86-64 and aarch64; MS ABI: callee-saved registers only, argument registers unchanged |
| `preserve_none` caveats | the function-pointer typedef must carry the attribute too, or musttail fails with "incompatible calling convention"; conflicts with ASan (wasm3 disables it) | same idea |
| argument registers under PN | x86-64: r12, r13, r14, r15, rdi, rsi, rdx, rcx, r8, r9, r11, rax; aarch64: x20-x28, x0-x7, x9-x14, plus x15 except on Windows (`clang/include/clang/Basic/AttrDocs.td`, which also calls the ABI "still unstable"; harmless here, since handlers never cross a library boundary) | x86-64 SysV: r12-r15, rdi, rsi; aarch64: the same set as clang (x20-x28, x0-x7, x10-x14, x9, x15) |

**Handler signature.** Win64 passes 4 integer arguments in registers, ARM32
too (r0-r3), and i386 cdecl passes all on the stack. So keep handlers at
**4 arguments**: `(ip, fp, mem, ctx)`. Measurements:

- Reading the memory base *and* size from `ctx` on every access (variant `M1`)
  cost 0-7% on the M4 and nothing on the i9 (§3.13 table).
- The 5-argument `tail_off` was the one encoding that lost on Win64.

**-O0 and debug builds** (M4 unless marked):

| | clang -O0 | GCC -O0 | clang -Og | GCC -Og | i9 GCC -O0 |
|---|---|---|---|---|---|
| `tail_dir` | 2.48/3.46 | 0.587/0.877 | 0.506/0.510 | 0.514/0.498 | 1.033/1.299 |
| `cgoto_dir` | 1.88/2.00 | 1.46/1.48 | | | 0.960/1.171 |
| switch | 1.77/2.01 | 2.20/1.99 | | | 2.342/2.202 |
| trampoline (arguments) | 1.70/2.10 | 2.16/2.60 | | | 1.859/1.981 |

- clang -O0 musttail is 5-7x slower than -O2. GCC -O0 is 1-2.3x.
- `-O1` and `-Og` match `-O2` with both compilers.
- Without guaranteed tail calls, a -O0 build would overflow the native stack.
  `musttail` makes -O0 *correct*, not fast.
- Recommendation: build the interpreter translation unit with at least `-Og`
  in Debug configurations, or document that -O0 is slow (§4.4).

**Sanitizers.** ASan+UBSan builds (without PN) run correctly with musttail at
-O0 and -O1 under both compilers:

| | clang -O0 | GCC -O0 | clang -O1 | GCC -O1 |
|---|---|---|---|---|
| `tail_dir` (ns/insn) | 18.0/18.8 | 5.4/7.9 | 2.35/2.37 | 2.35/2.34 |

-O1 is 4-5x slower than an uninstrumented -O2 build, which is fine for fuzzing.

### 3.6 Caching the top of stack (TOS)

- wasm3 needs `_r0`/`_fp0` because its stack-shaped code would otherwise do a
  store and a load for every value passed between ops. The price is about
  10 variants per op (§1.3).
- In a register IR, operands are addressed directly. A producer's store and the
  consumer's load meet in store-to-load forwarding (a few cycles of latency,
  off the dispatch-bound critical path). The ALU loop runs at about 0.5 ns per
  instruction, which is dispatch-bound, not slot-bound.
- The common TOS use, compare → branch, is better handled by fusion (§3.7).

**Choice: no TOS register.** Possibly revisit for f64 dependency chains after
profiling.

### 3.7 Superinstructions and immediate variants

**Rule:** prefer variants that remove a dispatch over variants that only
shorten code. In order of value:

1. **compare + `br_if` / `if`.** LLVM loop latches are
   `local.tee; local.get; i32.lt_s; br_if 0`. In the register IR this becomes
   `add_imm` (retargeted into the local) plus one fused branch: 2 dispatches,
   against wasm3's 3 dispatches plus a return and a call.
2. **Constant operands.**
   - imm32 ALU forms (sub becomes add of the negation);
   - compare-imm16 + branch;
   - shifts and rotates by a constant;
   - a frame constant pool for everything else, notably f64 constants inside
     loops. Without the pool, each such use costs one `const` dispatch.
3. **Memory offsets.** Inherent: the memarg offset is in the instruction.
4. **`select`** as a single 4-operand instruction.
5. **Moves**: `copy`, `copy2`, span moves.
6. **Specialized entry, return and call** (no locals, one result).

**Pitfall: do not fold `i32.add` of a constant into the memarg offset.**
`i32.add` wraps modulo 2^32 (`spec-2.0/document/core/exec/numerics.rst`,
`iadd`). The effective address `i + offset` does not wrap: it is checked
against the memory length as a wider integer
(`spec-2.0/document/core/exec/instructions.rst` §`exec-load`, step 10). For
example, address 0xFFFFFFF0 plus `i32.const 0x20` wraps to 0x10, which is in
bounds, while the folded form traps. Tests: `address.wast` (offsets up to
4294967295).

**Choosing more fusions.** Profile instruction pairs with a counting build on
the benchmark set and pick the top few. Templates make variants cheap to write,
but every variant needs translator logic and tests.

### 3.8 Branches that carry values, without size blow-up

Invariant: every *materialized* operand-stack entry lives at the slot given by
its depth, that is, the cumulative width of the entries below it. Then:

- **Block results and loop parameters** are a contiguous span starting at the
  slot of the label's base height. That is fixed when the block opens, with no
  allocation and no collisions.
- **`br` to label L carrying n slots** moves the span `[top − n, top)` to
  `[base_L, base_L + n)`. One `move` instruction (memmove semantics, handles
  overlap) or nothing when the two coincide. That is the common case: a block
  result computed at the right depth, or a branch with no values.
- **`br_if` with values** moves only when taken: either one `br_if_move`
  instruction (24 bytes), or the inverted condition followed by `move; br`.
- **`br_table`** layout:
  `[h][idx, src, nslots, _][count][count+1 entries: i32 disp, u16 dst, u16 _]`.
  The handler clamps the index, does `move(fp+dst, fp+src, nslots)` if
  `dst != src`, and jumps. Size is O(targets), with no stubs and no
  deduplication. wasm3's per-label stubs are O(labels × values), so a large
  table with multi-value labels could blow up. `br_table.wast` contains a
  **16,150-target** `br_table` (found by scanning the converted tests).
- **Aliases and pending constants** must be materialized before a span move,
  which costs at most n copies once.
- **Spec references.** Branch to a loop carries the loop's *parameters*;
  branch to a block or `if` carries its results
  (`spec-2.0/document/core/exec/instructions.rst` §`exec-loop`, §`exec-br`,
  §`exec-br_table`). Tests: `loop.wast`, `block.wast`, `br.wast`, `br_if.wast`,
  `br_table.wast` (multi-value forms included).
- **`if` without `else`.** Validation requires its type to be `[t*] → [t*]`
  (`spec-2.0/document/core/valid/instructions.rst` §if; `if.wast`
  `assert_invalid`). Parameter slots are therefore the result slots, so the
  implicit else needs no code. wasm3's fake-else re-parse becomes unnecessary.

### 3.9 Unreachable code

- After `br`, `br_table`, `return`, `unreachable` (and, in 3.0, `return_call*`,
  `throw`, `throw_ref`), emit nothing until the matching `end` or `else`.
  Validation still runs, typing the dead code with the polymorphic stack
  (`spec-2.0/document/core/valid/instructions.rst` §Polymorphism;
  `appendix/algorithm.rst`). Tests: `unreachable.wast`,
  `unreached-valid.wast`, `unreached-invalid.wast`.
- Nested blocks inside dead code need only a depth counter: no labels and no
  patch lists.
- At an `end` whose fall-through is dead and which no branch targets, the code
  after it is dead too. Propagate that outward.

### 3.10 Calls without native recursion

| Concern | Design |
|---|---|
| Frames | One contiguous **value stack** of u64 slots, plus a **frame-record stack** of `{ret_ip, caller_fp, instance}` (24 bytes). Both come from the arena with sizes the embedder sets. |
| Arguments and results | The callee frame starts at the caller's slot for the first argument: `callee_fp = fp + base`. Arguments are already there when they are materialized temps. Results go to `callee_fp[0..R)`, which are the caller's slots for those results, so there is no copy in either direction. The caller reserves `max(P, R)` slots at the call base. |
| Entry | The callee's first instruction is `entry`: check `fp + frame_slots <= stack_end`, zero the locals (Wasm locals start at zero: `spec-2.0/document/core/exec/instructions.rst` §`exec-invoke`), optionally copy the constant pool, optionally charge fuel. One generic `call` handler pushes the record and jumps. |
| Return | Move results to `fp[0..R)` (variants for 0 and 1 slots), pop the record, restore `ip`/`fp`. The bottom record points at an `exit` instruction. |
| Exhaustion | Two hard limits (value stack, frame-record stack) produce a trap. Tests that expect "call stack exhausted": `call.wast`, `call_indirect.wast`, `fac.wast`, `skip-stack-guard-page.wast` (10 `assert_exhaustion`; that file is meant to skip native guard pages, which an explicit stack makes irrelevant). The spec allows the limit: `appendix/implementation.rst` §Execution. |
| `call_indirect` | Read the index slot (above the arguments) first. Then table bounds, null, and type check by comparing canonical type ids. Cross-instance targets switch instance (below). |
| Cross-instance calls | A `Func` carries its instance. On mismatch, push the caller's instance in the record and switch `ctx->inst`, `mem` and `ctx->memsize`. `return` restores them when `record.instance != ctx->inst`, which is one compare. |
| Host calls | The only native calls: `status = f(user, caller, fp + base)`, with arguments and results in place. Save `ip`/`fp` in `ctx` first, for backtraces and reentry. A non-zero status propagates as a trap or host error. |
| Reentry | A host function may call into Wasm. The nested run starts its frames above `fp + base + max(P, R)`, on the same stacks. Limit the nesting depth with a counter, since each level is a native frame. |
| Tail calls (**3.0 delta**) | `return_call*`: span-move the arguments to `fp[0..P')`. A forward copy is safe because the destination is below the source. Jump to the callee's `entry` without pushing a record. No native-stack question arises. Tests: `testsuite/return_call*.wast`. |
| Exceptions (**3.0 delta**) | `throw` walks frame records explicitly. Each function has an exception table (IR ranges → catch clauses: tag, label, destination slots), so entering `try_table` costs nothing. The payload moves into the catch label's slots and execution continues there. No native unwinding, unlike wasm3, where `TryTable` holds a native frame. `exnref` objects need a lifetime story (arena per store, freed at reset) until GC exists. Tests: `testsuite/try_table.wast`, `throw.wast`, `throw_ref.wast`, `tag.wast`. |

### 3.11 Caching memory base and size

- **Make the base immutable.** Reserve capacity at instantiation:
  min(declared max, embedder cap), taken from the arena or embedder-supplied.
  `memory.grow` then only bumps the size, and returns -1 beyond capacity. The
  spec always allows failure: its note under §`exec-memory.grow` in
  `exec/instructions.rst` says failure must happen beyond the declared maximum
  and may happen otherwise. With an immutable base:
  - `mem` changes only on an instance switch;
  - no handler has to refresh it after a call.
- **Size** lives in `ctx->memsize`, updated by `memory.grow` and by instance
  switches. A host or another instance growing a *shared imported* memory
  updates the memory object. Re-read size on return from host calls and
  cross-instance calls. M1 measured reading size from `ctx` on every access at
  0-7%.
- **Guard pages: no.** They are not portable to 32-bit hosts, need signal
  handlers (hostile to a library and to "no libc"), and measured no faster
  than explicit checks (§1.13).
- **The check:** `ea = (u64)(u32)addr + offset; if (ea + N > memsize) trap;`.
  No overflow is possible: ea < 2^33.
- **memory64 (3.0 delta).** The address and offset are both u64, so
  `addr + offset` can overflow. Use `__builtin_add_overflow` or
  `addr <= memsize && offset <= memsize - addr && N <= memsize - addr - offset`.
  Tests: `testsuite/address64.wast`, `memory64.wast`, `float_memory64.wast`.
- **multi-memory (3.0 delta).** Memory 0 stays in `mem`/`ctx->memsize`. Other
  memories use variants that read `ctx->mems[k]`. Test:
  `testsuite/memory-multi.wast`.

### 3.12 v128 in 8-byte slot pairs

- A v128 takes 2 consecutive slots of any parity. Access it with
  `__builtin_memcpy` into a vector-extension type
  (`typedef u8 v128 __attribute__((vector_size(16)))`). Unaligned 16-byte
  loads cost about the same as aligned ones on current x86-64 and AArch64.
- Widths enter slot arithmetic only through "cumulative width", so the
  depth = slot invariant and span moves still hold.
- **Byte order.** Lanes are defined over the little-endian byte image of the
  128-bit value (`spec-2.0/document/core/exec/numerics.rst` §Vectors
  `aux-lanes`, §Storage `aux-littleendian`). Store v128 in slots as that
  memory image, so `v128.load`/`store` are plain copies on every host.
  Big-endian hosts byte-swap within lanes for arithmetic and lane access; that
  costs speed only, and BE is a correctness target.
- `select` needs a v128 variant: 2.0's untyped `select` accepts vector types.

### 3.13 Fuel

| Scheme | M4 clang | i9 GCC (Win64) | Deterministic | Resumable | Notes |
|---|---|---|---|---|---|
| F0: none | 0.521/0.497 | 0.598/0.674 | | | baseline |
| F1: counter in a register argument, −1 per instruction | 0.526/0.493 | 0.702/0.672 | yes, IR-dependent | at any instruction | costs an argument register; +17% ALU on the i9 |
| F2: register counter, charged per loop back-edge (precomputed cost) | 0.521/0.510 | 0.629/0.674 | yes | at back-edges | needs cost immediates |
| F3: counter in `ctx`, charged per back-edge / region | 0.519/0.515 | 0.604/0.647 | yes | at region starts | about free on both |
| F4: counter in `ctx`, −1 per instruction | 0.560/0.559 | **1.527/1.486** | yes, IR-dependent | at any instruction | a loop-carried dependency through memory: +8-12% M4, +120-155% i9 |
| M1: no fuel; base and size read from `ctx` on each access | 0.526/0.531 | 0.598/0.626 | | | §3.11 |

(The fuel benchmark passes 5 arguments. On Win64 the 5th is on the stack,
which inflates F1 and F2 on the i9.)

**Unit.** Count *Wasm* instructions, not IR instructions, so that fusion and
other IR changes never change fuel accounting. A proposed table: 1 per
instruction, with `block`, `loop`, `else`, `end` and `nop` free, as in
wasmtime's scheme (from memory). Plus dynamic charges:

- n-proportional for `memory.fill/copy/init` and `table.fill/copy/init`,
  checked *before* doing the work;
- per page for `memory.grow` (new pages must be zeroed);
- per local at `entry` (zeroing costs O(locals));
- host functions charge through the API.

A fixed cost per bulk operation, which wasm3 uses ("heavy" = 1 gas), does not
bound time.

**Where to charge.** Each straight-line region (from a label to the next label
or branch) is prepaid at its start by `fuel k`, wasm3/wasmi-style:

- *Deterministic*: same module, same input and same fuel stop at the same
  place on every host and compiler.
- *Bounded overshoot*: a region exited early forfeits the rest of its prepaid
  cost.
- *Resumable*: on `ctx->fuel - k < 0`, save `ip` (pointing at the `fuel`
  instruction) and `fp`, and return `OUT_OF_FUEL` *without* charging. Resuming
  re-executes the same `fuel` instruction. No native frames exist to rebuild.
- *Cost*: one dispatch per region, emitted only when metering is enabled at
  translation time (wasm3's equivalent costs 1.00-1.19x, §1.9).
- *Later*: fold the charge of a loop-header region into the fused back-edge
  branch (24-byte variant) and into `entry`, which removes most of the extra
  dispatches.

**Host frames.** Out of fuel inside a *nested* run (host → Wasm reentry)
cannot be resumed, because the host's native frame is in the way. Report it as
a trap there, or forbid metering across reentry. That is an API decision.

### 3.14 Usability at -O0

Covered in §3.5: musttail makes -O0 correct. It is 5-7x slower with clang and
1-2.3x with GCC; `-Og` costs nothing. Two options:

- a CMake option that forces `-Og` (GCC) or `-O1` (clang) on the interpreter
  TU in Debug builds;
- or simply document it.

Handlers written as templates with function-pointer parameters do not inline
at -O0. That is correct but slower, which is acceptable.

### 3.15 Translation speed

- **Single pass, fused with validation.** The validator already maintains the
  type stack, the control stack and the unreachable flags the translator needs.
  Eager validation is required anyway: conformance expects `assert_invalid` to
  fail at load, even though `appendix/implementation.rst` §Validation allows
  deferring it.
- **Translation must be linear in the input**, because the input is untrusted:
  - per-local intrusive alias chains instead of stack scans (§4.6);
  - slot = depth, so no allocator;
  - span moves instead of per-value collision resolution;
  - `br_table` O(targets);
  - unresolved forward branches threaded through their own displacement
    fields (O(1) memory per label);
  - constant-pool dedup by a small hash;
  - no rewinding and no separate else pages.
- **Throughput was not measured.** Neither for wasm3 nor for any design here.
  Add a large synthetic module to the benchmark set when the translator exists.

### 3.16 Big-endian and 32-bit hosts

- **Slots are integers.** Accessors convert through `u64`
  (`(u32)s`, a bit-cast of the low 32 bits for f32), so slot contents are the
  same on every byte order. Only Wasm memory is little-endian: loads and stores
  byte-swap under `__BYTE_ORDER__ == __ORDER_BIG_ENDIAN__`.
- **Handler cell.** A `union { Handler h; u64 pad; }` at offset 0 works on
  32-bit BE and LE alike.
- **Cross-target correctness.** The microbenchmark gave identical checksums on
  i686, armhf, ppc32, riscv64, s390x and x86-64 (GCC 15, -O0 and -O2, QEMU).
  **s390x is the best big-endian target**: 64-bit, and musttail works with
  both compilers. ppc32 works only non-PIC with GCC, and not at all with clang
  (§3.5).
- **i386.**
  - All handler arguments go on the stack (cdecl; GCC musttail verified,
    including `-fPIC`). `regparm(3)` might help; untested.
  - x87 must not touch Wasm floats: build with `-msse2 -mfpmath=sse`.
  - Keep f32/f64 in integer slots, and implement `abs`/`neg`/`copysign` as bit
    operations. The spec defines them on the sign bit and they must preserve
    NaN payloads (`exec/numerics.rst` `fabs`/`fneg`/`fcopysign`;
    `f32_bitwise.wast`, `f64_bitwise.wast`). Loading a signaling NaN into x87
    would quiet it.
- **Address space.** A 32-bit host cannot reserve 4 GiB, so capacity is
  whatever the embedder grants. memory64 addresses beyond the size fail the
  u64 check naturally.

### 3.17 Handler-level hazards (airtightness checklist)

Implemented naively, each of these is either undefined behaviour in C or a
mismatch with the spec, while Wasm defines the outcome (a value or a trap).
Fuzz with UBSan (§3.5).

| Hazard | Required handling |
|---|---|
| integer division | check for zero (trap) and INT_MIN / −1 (trap for `div_s`, result 0 for `rem_s`) before dividing |
| float → int truncation | range-check, trapping on NaN or out of range (`trunc`) or saturating (`trunc_sat`), before converting |
| shifts and rotates | mask the count to the width |
| float min/max | implement the spec's NaN and ±0 rules, not C `fmin`/`fmax` |
| loads and stores | `__builtin_memcpy` only (alignment and aliasing) |
| slot indices | validated at translation time: every operand < frame slots, so handlers do no bounds checks on `fp[i]` |
| bulk memory ops | 2.0 traps *before* writing if any byte is out of bounds (`exec/instructions.rst` §`exec-memory.fill` step 12, `memory.copy`, `memory.init`; tests `memory_fill.wast`, `memory_copy.wast`, `memory_init.wast`) |

---

## 4. Recommendation

### 4.1 Pipeline

```
decode + validate + translate  (one pass per function, eager, at module load;
                                per-module code, shared by every instance)
  -> Func { code, frame_slots, nparams, nlocals, nresults, const pool, type id }
instantiate: memories (reserve capacity), tables, globals, imports; no re-translation
run(ctx, func, args) -> status { OK, TRAP(kind), OUT_OF_FUEL, HOST_ERROR }
resume(ctx) -> status        (after OUT_OF_FUEL; refill ctx->fuel first)
```

- **Per-module code.** Instance data is reached through `ctx->inst`: globals,
  tables, imported functions, the memory object. Direct calls inside a module
  embed the callee's `Func *`. Instances are cheap and code is shared.
- **Global access** costs two loads (`ctx->globals[idx]`). That includes
  `__stack_pointer` in C-compiled code, which is fine.

### 4.2 IR format

```c
typedef union Cell Cell;
typedef SW_CC Status (*Handler)(const Cell *ip, u64 *fp, u8 *mem, Ctx *ctx);
union Cell {
    Handler h;                                   // cell 0 of every instruction
    u64     raw;                                 // keeps 8-byte size/alignment on 32-bit hosts
    struct { u16 a, b, c, d; } s;                // DABx / DCAB / DSN
    struct { u16 a, b; i32 imm; } i;             // DAI / ABI
    struct { u16 a; i16 k; i32 disp; } k;        // AhI
    const void *p;                               // Func*, table entry pointers, ...
};
// instruction = cells[0] handler, cells[1] payload, cells[2..] optional
// branch displacement: in cells, relative to the branch instruction's cell 0
```

- Fixed 2-cell base; longer instructions only where needed: `const64`, `call`
  (Func pointer cell), `br_table`, `move`+`br`, fused branch with a fuel charge.
- Assign handlers through an encoder API (`emit_dab(op, d, a, b)`, ...), so the
  encoding can change in one place later.

### 4.3 Operands and constants

- **Operands are u16 slot indices into the current frame.** Frame layout:

```
fp -> [ params (= caller's args / results) ][ locals ][ const pool ][ operand stack slots ... ]
         0 .. P-1                             P..P+L-1   K slots       depth-indexed temps
```

- **i32 constants** and i64 constants that fit in imm32 become immediates of
  the consuming instruction when a variant exists (§4.11).
- **Everything else, version 1**: a `const32` or `const64` instruction writes
  the constant into its own depth slot just before the consumer, which is what
  Wasm itself does.
- **Constant pool, version 2** (measure first):
  - the pool's size must be known before translation, so that temps can start
    after it. Get it from the validator's count, or use wasm3's blind byte scan
    for const opcodes, which overestimates harmlessly;
  - `entry` copies the pool into the frame (bounded, at most 64 slots, deduped);
  - this removes the `const` dispatches in f64 loops (mandel, nbody), at a
    per-call copy cost. wasm3 does exactly this, with up to 120 constants.

### 4.4 Dispatch and handler conventions

```c
#define SIG   const Cell *ip, u64 *fp, u8 *mem, Ctx *ctx
#define ARGS  ip, fp, mem, ctx
#define NEXT(n)  do { ip += (n); SW_MUSTTAIL return ip->h(ARGS); } while (0)
#define TRAP(k)  SW_MUSTTAIL return sw_trap_##k(ARGS)   /* out of line: records ip/kind, returns status */

template<typename T, typename Op>              // T in {i32,i64,f32,f64}
static SW_CC Status op_bin(SIG) {
    fp[ip[1].s.a] = slot_wr<T>(Op::f(slot_rd<T>(fp[ip[1].s.b]), slot_rd<T>(fp[ip[1].s.c])));
    NEXT(2);
}
template<typename T, typename M>              // T = slot type, M = memory type
static SW_CC Status op_load(SIG) {
    u64 ea = (u64)(u32)fp[ip[1].i.b] + (u32)ip[1].i.imm;
    if (SW_UNLIKELY(ea + sizeof(M) > ctx->memsize)) TRAP(oob);
    M v; __builtin_memcpy(&v, mem + ea, sizeof(M));
    fp[ip[1].i.a] = slot_wr<T>((T)from_le(v));
    NEXT(2);
}
```

- **`SW_MUSTTAIL`** is `__attribute__((musttail))`. **`SW_CC`** is
  `__attribute__((preserve_none))` on clang 19+ / GCC 16+ on x86-64/aarch64,
  except under ASan, with a CMake switch to turn it off. It must be on the
  `Handler` typedef too.
- **`slot_wr<T>`** always writes 64 bits: i32 and f32 are zero-extended. Never
  do a 4-byte store to a slot, or a later 8-byte copy misses store forwarding.
- **Fallback, `SW_DISPATCH=TRAMPOLINE`**, for PowerPC, MIPS, GCC < 15 and
  clang < 13 (detected with `__has_attribute(musttail)` plus a target list
  matching §3.5):
  - `NEXT(n)` becomes `return ip + n`;
  - handlers take `(ip, State *st)`, and `fp`, `mem`, `ctx` are macros for
    `st->...` (`micro/tramp.cpp` does exactly this);
  - the driver is `while (ip) ip = ip->h(ip, &st);`.

  Measured 1.5-2.6x slower; correct everywhere.
- **Debug builds** compile the interpreter TU at `-Og` or `-O1` unless the
  user overrides (§3.14).

### 4.5 Frames and stacks

```
value stack (u64, from arena, grows up)
  ... | caller: [P][L][K][ t0 t1 ... t(d-1) | a0 a1 .. a(P'-1) ]
                                             ^ base = slot(d)
                                             = callee fp: [a0..](=params, later results)[L'][K'][temps']
frame-record stack (from arena): { const Cell *ret; u64 *fp; Instance *inst; }  per active call
ctx: { fuel, memsize, inst, globals, frame-record top/limit, stack limit, saved ip/fp,
       trap info, host-reentry depth }
```

Limits (embedder-configurable): value-stack slots, number of frame records,
host-reentry depth. All three produce "call stack exhausted".

### 4.6 Translation rules (control flow and locals)

**Virtual stack entries** are `{type, kind: TEMP | LOCAL(x) | CONST(c), slot}`,
where `slot` is the entry's own depth slot.

- **`local.get x`**: push `LOCAL(x)` (no code). Link it into local x's alias
  chain: one head index per local, one `next` index per entry.
- **`local.set x` / `local.tee x`**:
  1. Materialize every alias in x's chain (copy local → its slot), then clear
     the chain. That is O(aliases), so the whole function is linear.
  2. If the value is a TEMP produced by the *last emitted* instruction and no
     label has been bound since, patch that instruction's dst to x (retarget).
     Otherwise emit `copy x, slot`.
  3. `tee` then pushes `LOCAL(x)`, so the value stays aliased with no copy.
- **Consuming instructions** read LOCAL and TEMP entries straight from their
  slots. CONST entries go into an immediate variant, the constant pool, or a
  `const` emitted into the entry's slot.
- **Block entry** (`block`, `loop`, `if`):
  - materialize every alias still on the stack;
  - materialize the block's parameters into their slots.

  Keep a list of alias entries, so this is O(1) when there are none and
  amortized linear overall. Constants below the block need nothing, since they
  are immutable and the stack below a label cannot change inside it. This is
  wasm3's `PreserveArgsAndLocals` rule; §1.4 explains why later
  materialization is wrong.
- **`if`**: fuse a preceding compare (or `eqz`) into an *inverted* branch to
  the else/end label. Otherwise emit `brz cond, else`. At `else`, if the then
  arm can fall through, move results into place (usually already there) and
  emit `br end`. Restore the virtual stack to the `if`'s parameter state.
- **`br_if`**: fuse with the compare if it is the last emitted instruction and
  no label intervened. That works for forward targets *and loop back-edges*.
  With values to move, use `br_if_move` or the inverted branch followed by
  `move; br`.
- **`br`, `br_table`, `return`**: span moves as in §3.8, then mark the rest of
  the block unreachable (§3.9).
- **Labels**: forward branches go on a patch list threaded through their
  displacement fields. Binding a label invalidates the retarget and fusion
  candidates.
- **`end` of the function**: implicit `return`.
- **Calls**: materialize the arguments (aliases and constants into their depth
  slots), then emit `call base, Func*`. Results appear at `base..` as TEMP
  entries. Update the frame's maximum slot with `base + max(P, R)`.

### 4.7 Calls

- `call` (same module): push the record, `fp += base`, `ip = f->code`. The
  callee's first instruction is `entry` (stack check, zero locals, constant
  pool, fuel).
- `call_import`: Wasm import (switch instance if it differs) or host import
  (native call).
- `call_indirect`: bounds, null, type id, then as above.
- `return_0`, `return_1`, `return_n`: move the results, pop the record, restore
  `ip`/`fp`, and restore the instance if needed.
- **3.0**:
  - `return_call*` (§3.10);
  - `call_ref` (null check plus the call path);
  - `br_on_null` and `br_on_non_null` (branches with values, like `br_if`);
  - `ref.as_non_null` (trap on null).

### 4.8 Memory access

- The memarg offset is always in the instruction (`DAI`/`ABI`), using the u64
  check of §3.11.
- `memory.size` reads `ctx->memsize`.
- `memory.grow` checks capacity and fuel, zeroes the new pages, and updates
  `ctx->memsize` and the memory object.
- Bulk operations check bounds, then fuel, then do the work. Out-of-bounds
  traps happen before any write (§3.17).

### 4.9 Fuel

- **Off by default.** No fuel instructions at all, zero overhead.
- **When enabled at translation time:**
  - `fuel k` (k = Wasm instructions in the region) at the start of every
    straight-line region, including function entry;
  - dynamic charges as in §3.13;
  - the counter is an i64 in `ctx`;
  - exhaustion returns `OUT_OF_FUEL` before the region runs, and `resume()`
    continues exactly.
- **API sketch:** `sw_call(..., i64 *fuel)` takes the budget and returns what
  is left. A status distinguishes trap, out of fuel (resumable) and out of fuel
  under host reentry (not resumable).
- **Later:** fold loop-header charges into the fused back-edge branch.

### 4.10 Traps, suspension, resumption

- **Traps** tail-call an out-of-line `sw_trap_<kind>`. It records the kind and
  `ip` (mapped to a Wasm offset through the sparse map) and returns the trap
  status. The run function returns it; the stacks are simply reset.
- **Suspension** (`OUT_OF_FUEL`, and possibly a future host-requested pause at
  `fuel` points) saves `ip`/`fp` in `ctx`. The complete Wasm state is then
  already in arena memory: stacks, records, `ctx`. Snapshots, if ever wanted,
  are a serialization of those plus a slot → Wasm-value mapping, which the
  translator can record at `fuel` points. This is the part wasm3 needs 3.8 kLOC
  for.

### 4.11 Variants, in priority order

| Prio | Variant | Why |
|---|---|---|
| 0 | `copy`, `copy2`, `move` (span), `const32`, `const64` | basic register IR |
| 0 | 3-operand ALU and compare for i32/i64/f32/f64; unary ops; conversions | Wasm coverage |
| 0 | loads and stores with inline offset (all widths and extensions) | Wasm coverage, offset folding for free |
| 0 | `br`, `br_move`, `brz`/`brnz`, `br_table` (entries carry dst), `return_0/1/n`, `call`, `call_import`, `call_indirect`, `entry`, `exit`, `fuel` | control |
| 1 | compare + branch, all i32 and i64 compares plus `eqz`, used for `br_if`, `if` (inverted) and back-edges | biggest win (loop latches) |
| 1 | compare with imm16 + branch (i32, i64) | `i < 100`-style latches |
| 1 | ALU with imm32: i32/i64 `add`, `and`, `or`, `xor`, `shl`, `shr_s`, `shr_u`, `rotl`, `rotr`, `mul`; `sub` as `add` of the negation | constant operands without dispatch |
| 1 | `select` (4 operands), `select_v128` | branchless code from LLVM |
| 2 | frame constant pool | f64 constants in loops |
| 2 | compare + `select` fused | after profiling |
| 2 | `entry` specialized (no locals, few locals); `call` fused with a small `entry` | call-heavy code (fib, recursion) |
| 2 | f32/f64 compare + branch | float loops (mandel's escape test) |
| 2 | store of an immediate | initialization code |
| 3 | profile-picked pairs (for example address add + load) | measure first |
| 3 | `fuel` folded into back-edges and `entry` | metered runs |

### 4.12 Expected performance (estimate)

Against wasm3 on the same host:

- **Where swashm gains:**
  - a loop latch is 2 dispatches with no return or call, against wasm3's
    compare, `ContinueLoopIf`, return to `op_Loop`, and an indirect call;
  - i64 and backward branches are fused;
  - no native call per Wasm call;
  - denser code (16 bytes against roughly 24-40 for typical wasm3
    instructions);
  - strictly linear translation.
- **Where wasm3 gains:**
  - `_r0`/`_fp0` caching saves a store and a load per producer-consumer pair
    (modest, given forwarding);
  - constants in frame slots (until version 2);
  - mature variant coverage.
- **Guess:** version 1 lands within ±20% of wasm3. With the priority 1 and 2
  variants, 1.1-1.5x faster on loop-heavy kernels (sieve, matmul, sha256, crc32,
  heapsort) and about even on call-heavy fib. Native would then be about 4-5x
  faster on the geometric mean, against 5.7x for wasm3. Validate with §4.14.

### 4.13 Keeping Wasm 3.0 open

| 3.0 feature | Fit with this design |
|---|---|
| tail calls | trivial with explicit frames (§3.10) |
| exceptions | frame walk plus exception tables; `exnref` lifetime needs an arena-per-store or GC answer |
| typed function refs | `call_ref`, `br_on_*`, non-defaultable locals (validation; zero-init stays harmless) |
| GC | needs precise roots. Slot types are known at every translation point, so emit stack maps (ref-slot bitmaps) at safepoints: calls, allocations, `fuel` points. Frame records identify functions for walking. Still the largest piece of work; nothing in this IR blocks it. |
| memory64 / table64 | u64 address variants with the overflow-safe check (§3.11) |
| multi-memory | memory 0 fast path; memidx variants through `ctx->mems` |
| relaxed SIMD | pick one deterministic behaviour per op |
| extended constant expressions | initializers only, no interpreter impact |

### 4.14 Benchmark set and wasm3 baseline

Files: `doc/research/interp-bench/`.

- `kernels/`: `common.h` plus 10 freestanding C kernels, each exporting
  `run(n)` that returns a u32 checksum:
  - `fib` (calls);
  - `sieve` (1 MiB byte array);
  - `matmul` (160×160 f64);
  - `crc32` (64 KiB, table);
  - `sha256` (16 KiB);
  - `mandel` (400 wide, 256 iterations, f64);
  - `heapsort` (100,000 u32);
  - `vm` (a switch-dispatched bytecode VM, so `br_table`);
  - `nbody` (5 bodies, `sqrt`);
  - `memops` (`memcpy`/`memset`, lowered to `memory.copy`/`memory.fill`).
- `kernels/native.c`: native driver.
- `run.sh`: builds and times everything.
- `timeit.py`: best user+sys CPU of a child process, run via
  `uv run --no-project python`.
- `micro/`: `disp.cpp`, `fuel.cpp`, `tramp.cpp` and `mtmin.c` from §3.

Build commands (all tested on the M4; `clang` there was Homebrew LLVM's,
`/opt/homebrew/opt/llvm/bin/clang`):

```sh
# Wasm (emscripten's clang 24, target wasm32; default features include bulk-memory,
# multivalue, mutable-globals, nontrapping-fptoint, reference-types, sign-ext;
# add -msimd128 / -mtail-call for those proposals)
wasm32-clang -O2 -nostdlib -Wl,--no-entry -o fib.wasm fib.c
# native reference
clang -O2 -DKERNEL='"fib.c"' -o fib.native native.c
# wasm3 baseline: build OUTSIDE ~/src/wasm3 (it is read-only), e.g. in a scratch dir
cmake -G Ninja -S ~/src/wasm3 -B wasm3-build -DBUILD_WASI=simple -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ && ninja -C wasm3-build
cmake -G Ninja -S ~/src/wasm3 -B wasm3-build-bc -DBUILD_WASI=simple -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
      -DCMAKE_C_FLAGS="-Dd_m3GuardedMemory=0" && ninja -C wasm3-build-bc
# run
wasm3-build-bc/wasm3 --func run fib.wasm 35            # prints "Result: <signed i32>" on stderr
wasm3-build-bc/wasm3 --gas-limit 1e12 --func run fib.wasm 35
```

- **Iteration counts** used in §1.13 (0.08-1.4 s under wasm3): fib 35,
  sieve 30, matmul 20, crc32 400, sha256 1000, mandel 1000, heapsort 20,
  vm 30000, nbody 3000000, memops 2000000.
- **Configuring and building wasm3** took about 3 s. The modules are 353-2068
  bytes.
- **Checksums.** wasm3 prints results as *signed* i32 (vm: 2581162450 natively
  shows as −1713804846), so compare modulo 2^32.
- **Missing.** Add a large module (thousands of functions) for translation
  throughput, and a SIMD kernel, once swashm runs them.

Microbenchmarks (`micro/`):

```sh
c++ -std=c++20 -O2 [-DPN] -o disp disp.cpp && ./disp 100000000   # also fuel.cpp, tramp.cpp
clang --target=powerpc64le-linux-gnu -O2 [-DPN] -c -o /dev/null mtmin.c  # musttail acceptance per target
```

- They build with clang and GCC on macOS, Linux and Windows/w64devkit, and on
  32-bit targets.
- On a hybrid-core Windows machine, pin the process (for example PowerShell
  `[Diagnostics.Process]::GetCurrentProcess().ProcessorAffinity = 4` before
  starting it).

---

## 5. Open questions and risks

1. **Fuel semantics.** Is prepaid, region-granular, Wasm-instruction-unit fuel
   acceptable, or must the count be exact per executed instruction? Exact
   counting would mean charging on edges (or worse), plus more cells per branch.
   The cost table (which instructions are free; bulk op rates) also needs to be
   fixed and documented.
2. **Out of fuel under host reentry.** Trap, or forbid? Is resumable fuel
   required at all, or is trapping enough?
3. **Implementation limits.** Is rejecting functions with more than 65,535
   frame slots acceptable? What should the frame-record and value-stack
   defaults be? For comparison, wasm3 allows a function stack height of 8000,
   and its CLI uses a 512 KiB value stack, or 64 KiB for `--spec-repl`
   (`platforms/app/main.c:1238`, `:1261`).
4. **Memory reservation.** Should the memory base never move (capacity
   reserved at instantiation), or may embedders want grow-by-copy, which forces
   refreshing `mem` after every call?
5. **PowerPC and MIPS.** Is the trampoline fallback worth maintaining, or are
   these unsupported? s390x covers big-endian testing with full-speed dispatch.
6. **Unmeasured.** GCC 16 `preserve_none` on x86-64 SysV (only Win64 and
   aarch64 tested), dispatch on an x86-64 Linux host, translation throughput,
   and the constant pool's per-call cost on call-heavy code.
7. **Code sharing.** Per-module code (shared by instances, one extra load for
   globals) or per-instance code (embedded pointers, faster globals, more
   memory)? Recommended: per-module.
