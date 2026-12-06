# Testing digest: spec tests via wast2json, the runner, and CMake/CTest

Research digest for the swashm architects and implementers. It covers
everything needed to build a spec-test runner on top of wabt's `wast2json`
output, and to wire that runner into CMake/CTest. Dated 2026-12-05.

Conventions:

- **3.0 delta:** marks a rule or data shape that differs between Wasm 2.0
  and 3.0.
- *Verified* means checked here by running the tools, or by reading the
  reference interpreter or test sources (file and line are cited).
  *Unverified* means not checked here; treat it as a lead.
- Counts are given as 2.0 / 3.0 unless a column says otherwise.
- Paths are relative to the swashm checkout. `ref/` is read-only reference
  material and is gitignored.

## 0. Summary

- Convert each `.wast` with `wast2json` at build time, run one CTest per file,
  and keep the runner a small program linked against swashm. The runner only
  handles binary modules: it skips text-format modules, so it needs no WAT
  parser.
- **2.0 suite:** `ref/spec-2.0/test/core`, 148 files, 54,006 commands,
  and 52,893 commands a binary-only runner can execute. wabt's own
  `spectest-interp` passes all of it in about 1.3 s.
- **3.0 suite:** `ref/spec-3.0/test/core`, 258 files. 235 of them convert with
  wabt 1.0.42 using `--enable-function-references`, giving 64,216 commands, of
  which 62,990 are runnable. The 23 that fail to convert are 16 of the 17
  `gc/` files and 7 others that use `rec` types, GC or `exn` heap types, or
  annotations (§5.4).
- **Never pass `--enable-all`.** It turns on compact imports (wabt issue
  #2845), which produces binaries that no 2.0 or 3.0 decoder should accept.
  Choose features individually after probing `wast2json --help`. Default-on
  features have only `--disable-X`, default-off features have only `--enable-X`,
  and the defaults shift between releases.
- The tests need exactly one host module, `spectest` (§4). Its table and
  memory are singletons shared by every module within a `.wast` file. All
  other import names are created by the scripts' own `register` commands.
- Value encoding is regular: integers and floats are unsigned decimal
  strings of the bit pattern, and v128 is a lane array. There are three traps
  for the unwary: funcref `"0"` means "any non-null funcref", externref `"0"`
  is a real non-null value, and `nan:canonical` and `nan:arithmetic` are
  patterns, not values (§2.5–2.7).
- 29 binary tests in the 2.0 suite change verdict under 3.0 rules
  (multi-memory, u64 limits, constant-expression rules). The runner must know
  which level it targets, and the engine likely needs a 2.0/3.0 feature mask
  (§5.6).
- Two partial-initialization rules matter for the arena design.
  `linking.wast` requires that segment writes made before an instantiation
  trap persist, and that functions of the failed instance stay callable
  through a shared table (§3.5).
- The CMake design in §6 has been prototyped and verified: 148 + 241 tests,
  unconvertible files reported as *Skipped*, and nothing at all under
  FetchContent.

## 1. Sources and method

| What | Where / version |
|---|---|
| Wasm 2.0 spec and tests | `ref/spec-2.0` (tag wg-2.0, fffc6e12, 2025-08-28) |
| Wasm 3.0 spec and tests | `ref/spec-3.0` (tag wg-3.0, 9d360199, 2025-09-26) |
| Latest flat test suite | `ref/testsuite` (9caf65f1, 2026-12-03) |
| Converter | wabt 1.0.42 (`wast2json`, `spectest-interp`, `wasm-objdump`, `wasm-validate`) |
| Script grammar | `ref/spec-3.0/interpreter/README.md` "Scripts", lines 425–605 (spectest at 516); 2.0: `ref/spec-2.0/interpreter/README.md` lines 365–520 |
| Reference runner | `ref/spec-{2.0,3.0}/interpreter/script/run.ml`; host module `interpreter/host/spectest.ml` |
| wabt feature defaults | `include/wabt/feature.def` and `ir.h` in the wabt 1.0.42 install |
| wasm3 runner (lessons) | `~/src/wasm3/test/run-spec-test.py`, `docs/Testing.md` |

Method:

1. Converted every `.wast` file with several flag sets.
2. Took a census of the JSON with a Python script, plus a byte-level lexer
   pass for the facts in §8.
3. Took an import census with `wasm-objdump -x`.
4. Ran `spectest-interp` as an oracle.
5. Wrote small probe `.wast` files to pin down wast2json quirks.
6. Built a CMake prototype (CMake 4.5.1, Ninja 1.13.2, macOS). wasm-tools is
   not installed, so nothing here covers its `json-from-wast` output.

## 2. The wast2json JSON format

### 2.1 Files and layout

- Invocation: `wast2json [flags] IN.wast -o DIR/NAME.json`. Modules go to
  `DIR/NAME.N.wasm` for binary and `DIR/NAME.N.wat` for text only. N counts
  from 0 in command order across the whole script.
- Each `filename` field is a bare basename. Resolve it against the JSON
  file's directory, never against the current directory.
- Two JSON files with the same NAME in one directory overwrite each other's
  modules. 3.0 has both `memory_grow.wast` and `multi-memory/memory_grow.wast`,
  so the output must mirror the source tree (§6).
- `.wat` files are written only for `module quote` inside `assert_malformed`
  and `assert_invalid`. A top-level `(module quote ...)` is parsed and written
  as `.wasm`, with `"line": 0`. In the suites this happens only for
  `comments.4.wasm`.
- `(module binary ...)` bytes are written verbatim, including non-minimal
  LEBs (verified: `binary-leb128.0.wasm` keeps `82 00`). Text modules are
  re-encoded canonically by wabt, so binary edge cases come only from
  `module binary` tests.
- Top level: exactly `{"source_filename": S, "commands": [...]}` in all 383
  JSON files. `S` is the input path exactly as given on the command line,
  relative or absolute. Use it only in messages.
- wabt's layout is the header on the first line, then one command per line,
  as `  {...}, `. Do not depend on it.
- Stale `NAME.N.wasm` files from an earlier conversion are never deleted.
  This is harmless, because only referenced files are read.
- Volume: 15.4 / 17.3 MB of JSON, plus about 0.4 / 0.5 MB of modules. There
  are 4,581 / 5,653 `.wasm` files and 1,091 / 1,168 `.wat` files.

### 2.2 Command census

| type | 2.0 | 3.0 | notes |
|---|---|---|---|
| assert_return | 45,734 | 52,190 | 3.0: 32 use `either` |
| assert_trap | 2,408 | 4,790 | invoke only. Module traps are `assert_uninstantiable` |
| assert_invalid | 2,146 | 2,623 | 2.0: all binary. 3.0: 2,617 binary + 6 text |
| assert_malformed | 1,810 | 1,873 | 2.0: 719 binary + 1,091 text. 3.0: 711 + 1,162 |
| module | 1,599 | 2,083 | named: 34 / 50. 3.0: 6 are definitions, 2 of them named |
| action | 155 | 325 | bare invoke; results not checked |
| assert_unlinkable | 83 | 188 | all binary |
| assert_uninstantiable | 34 | 54 | all binary |
| register | 22 | 58 | with `name`: 15 / 25 |
| assert_exhaustion | 15 | 15 | |
| assert_exception | 0 | 14 | **3.0 delta** |
| instance | 0 | 3 | **3.0 delta** |
| **total** | 54,006 | 64,216 | |
| runnable (minus text modules and register) | 52,893 | 62,990 | what swashm's runner executes |

Actions: there are 48,301 / 57,323 `invoke`s, of which 100 / 135 name a
module. There are 11 `get`s in both suites, 10 of them qualified, all in
`assert_return`. They occur in `exports.wast` (3) and `linking.wast` (8).

### 2.3 Fields per command type

Key order carries no meaning. wabt writes `type` first and usually `line`
second, but a module definition puts `definition` before `line`. Other
converters differ.

| type | fields after `type`, `line` | meaning |
|---|---|---|
| module | [`name`], `filename`, [`definition`] | `name` is the `$id` including `$`. **3.0 delta:** `"definition": "true"` (a string, never `false`) means decode and validate only |
| instance | `instance`, `definition` | **3.0 delta:** instantiate the definition named `definition` (a `$id`) as instance `instance` (a `$id`). wabt requires both names |
| register | [`name`], `as` | registry name `as` → instance `name`, or the current instance if absent |
| action | `action`, `expected` | `expected` holds types only (always `[]` in the suites) |
| assert_return | `action`, `expected` or `either` | §2.5, §2.6 |
| assert_trap | `action`, `text`, `expected` | `expected` holds result types only. Ignore it |
| assert_exhaustion | `action`, `text`, `expected` | same |
| assert_exception | `action`, `expected` | **3.0 delta.** Types only |
| assert_malformed | `filename`, `text`, `module_type` | `module_type` is `"binary"` or `"text"` |
| assert_invalid | `filename`, `text`, `module_type` | |
| assert_unlinkable | `filename`, `text`, `module_type` | |
| assert_uninstantiable | `filename`, `text`, `module_type` | spelled `(assert_trap (module ...) ...)` in `.wast` |

Action object:

| field | content |
|---|---|
| `type` | `"invoke"` or `"get"` (`get` reads an exported global) |
| `module` | optional `"$Name"`, naming an instance. Absent means the current instance |
| `field` | export name: arbitrary UTF-8, may be empty, may contain NUL |
| `args` | `invoke` only. Up to 17 values (`func.wast:401` "large-sig", which also returns 16 results) |

wast2json type-checks every action against the export's signature, and
rejects unknown exports. So `args` types always match the parameters and
`expected` types match the results (verified with a probe).

### 2.4 Value encoding

| `type` | `value` | example |
|---|---|---|
| i32 | unsigned decimal string, 0..2^32−1 | `-1` → `"4294967295"` |
| i64 | unsigned decimal, 0..2^64−1 | |
| f32 | unsigned decimal of the raw bits; expected values may instead be `"nan:canonical"` or `"nan:arithmetic"` | `nan` → `"2143289344"`, `-nan` → `"4290772992"`, `-0.0` → `"2147483648"` |
| f64 | same, 64-bit | `0x1p-1074` → `"1"` |
| v128 | object `{"type":"v128","lane_type":L,"value":[...]}`, L ∈ i8 i16 i32 i64 f32 f64 → 16/8/4/2/4/2 lane strings | lane 0 first, which is the lowest address in memory |
| externref | `"null"` or an unsigned decimal host handle | `"0"` is a valid non-null reference |
| funcref | `"null"`. In expected values, decimal `"0"` encodes `(ref.func)`, meaning any non-null funcref | 3.0 tests only (21 cases) |
| exnref | `"null"` | **3.0 delta**; no occurrences in the suites |

- v128 lanes are unsigned decimals of each lane's bits. Float lanes may be
  NaN patterns, and patterns can mix with exact lanes in one vector. To build
  the vector, store lane *i* little-endian at byte offset *i* × lane width.
- No other reference type names appear in the converted suites. The GC
  files, which would need them, fail to convert (§5.4).
- wabt prints every integer unsigned. Accept a leading `-` anyway and wrap it
  modulo 2^width. wasm3's runner comments say the 3.0 JSON it downloads
  states integers as signed decimals, presumably from another converter
  (*unverified*).

Value-form counts (2.0):

| type | args | expected (exact) | expected (pattern) |
|---|---|---|---|
| i32 | 10,872 | 13,044 | |
| i64 | 1,136 | 991 | |
| f32 | 11,778 | 2,911 | 466 canonical, 481 arithmetic |
| f64 | 11,959 | 2,954 | 467 canonical, 480 arithmetic |
| v128 i8/i16/i32/i64 | 2,351 / 2,650 / 2,230 / 651 | 1,132 / 1,414 / 4,040 / 3,300 | |
| v128 f32 | 18,496 | 6,051 | 794 vectors with NaN-pattern lanes |
| v128 f64 | 18,493 | 6,052 | 798 vectors with NaN-pattern lanes |
| externref | 31 handles + 8 null | 31 handles + 23 null | |
| funcref | 6 null | 7 null | |

3.0 adds the following. Externref: 58 + 18 args and 69 + 52 expected.
Funcref: 9 null args, plus 13 null and 21 `"0"` expected.

### 2.5 Expected-result patterns

These semantics follow `ref/spec-3.0/interpreter/script/run.ml:373-438`
(`assert_nan_pat` through `assert_results`).

- **Exact match:** bit equality for every scalar. This includes NaN payloads
  and the sign of zero. v128 compares lane by lane, which equals byte
  equality when no lane holds a pattern.
- **`nan:canonical`:**
  - f32: `(b & 0x7fffffff) == 0x7fc00000`
  - f64: `(b & 0x7fffffffffffffff) == 0x7ff8000000000000`
  - Either sign is accepted.
- **`nan:arithmetic`:**
  - f32: `(b & 0x7fc00000) == 0x7fc00000`
  - f64: `(b & 0x7ff8000000000000) == 0x7ff8000000000000`
  - In words: any quiet NaN, of any sign and payload.
- Patterns apply per lane inside f32x4 and f64x2 vectors.
- **`either`** (**3.0 delta**): the command has `either: [v1, v2, ...]`
  instead of `expected`, and passes if the single result matches any
  alternative.
  - In the reference grammar, `either` may stand at any result position.
    wabt accepts it only as the sole result: a probe that mixed it with other
    results was rejected.
  - In the suites, all alternatives are v128 values with the same lane type.
    Some lanes are `nan:canonical`.
  - There are 32 commands in 6 relaxed-SIMD files, with 2/3/4 alternatives in
    17/2/13 of them.
- **References:**
  - `"null"` requires a null.
  - An externref handle requires a non-null host reference carrying that
    handle.
  - funcref `"0"` requires any non-null function reference.
  - In the 3.0 reference, `(ref.null)` with no heap type matches any null.
    wabt writes it with the export's result type, as
    `{"type":"funcref","value":"null"}` (`instance.json`, line 55).
- **Result count:** the number of results must equal the length of
  `expected`. In 2.0, `expected` lengths are 0: 367, 1: 45,319, 2: 40, 3: 7,
  16: 1. Multi-result tests live in block, br, call, call_indirect, func, if
  and loop; 3.0 adds return_call and return_call_indirect.

### 2.6 Quirks and surprises

1. funcref `"0"` is wabt's encoding of `(ref.func)`, meaning any non-null.
   Comparing it literally is wrong. wasm3 had to blacklist
   `br_table.wast meet-funcref` and `select.wast join-funcnull` over this.
2. externref `"0"` is non-null. `ref_is_null.wast:35` stores
   `(ref.extern 0)` and later expects it to test non-null. `table_set.wast`
   uses it at lines 46 and 48, and 3.0's `memory64/table_set64.wast` does
   too. `(ref.extern 2^64−1)` collides with null and becomes `"null"`;
   wabt's `kRefNullBits` is `~uintptr_t(0)`. It is not used by the suites.
3. Bare `action` commands and every non-return assertion carry a
   type-only `expected` array. Ignore it.
4. A bare `action` passes unless it traps, exhausts the stack or throws. The
   reference aborts the script on an uncaught trap.
5. `assert_uninstantiable` is the JSON name for `(assert_trap (module ...))`.
   The `.wast` files never spell `assert_uninstantiable`.
6. wast2json validates modules outside assertions with its own validator,
   which lags 3.0.
   - For 3.0 `data`, `elem` and `global` it prints "initializer expression
     can only reference an imported global", yet exits 0 with complete
     output.
   - `--no-check` silences this without changing any output (verified,
     byte-identical). It does not rescue the 23 parse failures.
7. Module names, `register` names, import module names and export names are
   arbitrary byte strings. Examples: `"not wasm"`, contains a space
   (`imports.wast:654-676`); `""`; NUL and control characters, quotes and
   backslash, 0x7f, and non-ASCII (`names.wast`). Compare them byte-exactly
   as counted strings.
8. No module name or register name is reused within a file, in either suite
   (verified). The 2.0 reference silently rebinds. The 3.0 reference errors
   with "already defined" (`run.ml:304-312`). Re-registering an `as` name
   overwrites in both.
9. The JSON does not record which features were enabled during conversion.
   The runner must be told its target level, e.g. `--level 2.0|3.0` from
   CMake.
10. The legacy commands `assert_return_canonical_nan` and
    `assert_return_arithmetic_nan` are rejected by wast2json 1.0.42 and
    absent from both suites. JSON from old converters may still contain
    them. Treat unknown command types as skips with a warning.

### 2.7 Text modules to skip

| where | 2.0 | 3.0 |
|---|---|---|
| `assert_malformed` with `"module_type": "text"` | 1,091 | 1,162 |
| `assert_invalid` with `"module_type": "text"` | 0 | 6 (`address.wast:214`, `simd/simd_address.wast:144,152`, `table.wast:36,40,44`: offsets or sizes too big for 32-bit) |
| files with nothing runnable | `utf8-invalid-encoding` (176 text), `obsolete-keywords` (11 text) | same |
| many text cases (skipped / total) | `simd_const` (180 / 757), `simd_lane` (106 / 475), `float_literals` (78 / 179), `const` (76 / 778), `token` (23 / 58), `int_literals` (20 / 51) | same, plus `token` (26 / 61), `id` (6 / 7), `simd_const` (181 / 758) |

## 3. Runner semantics

### 3.1 State per .wast file

Use one process per file under CTest, or reset all of this between files.

- **Store and arena:** everything below is allocated in one per-file arena,
  freed when the file finishes. Nothing is freed mid-file (§3.5).
- **spectest:** a fresh host module per file. Its table and memory are
  shared by every importer in that file (§4.2).
- **Registry:** byte-string name → instance (or host module), used to
  resolve imports.
- **Definitions** (**3.0 delta**): `$id` → decoded and validated module.
- **Instances:** `$id` → instance.
- **Current instance:** the last successfully instantiated module, via
  `module` without `definition` or via `instance`. A failed `module` leaves
  a *poisoned* current instance. Every later command addressing it fails
  without being executed, so one failure does not cascade into crashes.
  Defining a `module definition` does not change the current instance
  (`run.ml:545-567`).
- **Counters:** passed, failed, skipped (text, unsupported). Also record the
  first failure's line.

### 3.2 Command handling

| command | runner does | passes when |
|---|---|---|
| module | read `.wasm`; decode and validate at the target level; resolve imports; instantiate; bind `name`; set current | every step succeeds |
| module + definition | decode and validate; bind `name` | valid. Never instantiate: `(memory 65536)` and `(table 0xffff_ffff funcref)` must not be allocated |
| instance | instantiate definition `definition`; bind `instance`; set current | success |
| register | registry[`as`] = instance `name`, or current | not counted as a test |
| action | invoke or get, discarding results | no trap, exhaustion, exception or fuel-out |
| assert_return | invoke or get; compare (§2.5) | count and each value match |
| assert_trap | invoke | traps with a kind matching `text` (§3.4) |
| assert_exhaustion | invoke | call-stack exhaustion. Fuel-out does not count |
| assert_exception | invoke | uncaught Wasm exception (**3.0 delta**) |
| assert_malformed (binary) | decode | decode error |
| assert_invalid (binary) | decode, then validate | decodes, then fails validation. Strict mode is §3.4 |
| assert_unlinkable | decode, validate, link | import resolution fails before any store mutation |
| assert_uninstantiable | decode, validate, link, instantiate | trap in segment initialization or start. Effects already made persist |
| any text module | skip | counted as skipped |

### 3.3 Comparing results

- Keep every value as bits from JSON to engine and back: u32 and u64 for
  floats, 16 bytes for v128.
  - Never pass f32 or f64 through C float types in non-inlined code. On
    i386 the ABI returns floats in x87 `st(0)`, and loading a signaling NaN
    there quiets it.
  - wasm3 documents exactly this breakage: it quiets f32 sNaNs and
    blacklists `float_exprs.wast f32.nonarithmetic_nan_bitpattern`.
- Print failures with hex bits and the lane type, e.g.
  `want f32:0x7fa00000 got f32:0x7fe00000`.

### 3.4 Failure categories and expected texts

These follow the reference mapping in `run.ml`:

| category | assertions | reference exception |
|---|---|---|
| malformed | `assert_malformed` | Decode (binary) or Parse (text) error |
| invalid | `assert_invalid` | `Valid.Invalid` |
| unlinkable | `assert_unlinkable` | `Import.Unknown` or `Eval.Link` |
| uninstantiable | `assert_uninstantiable` | `Eval.Trap` during instantiation |
| trap | `assert_trap` | `Eval.Trap` |
| exhaustion | `assert_exhaustion` | `Eval.Exhaustion` |
| exception | `assert_exception` | `Eval.Exception` (**3.0 delta**) |

- The reference checks the category strictly. A decode error inside
  `assert_invalid` propagates as a script error, not a pass. It matches
  `text` as a *prefix* of its own message (`run.ml:440-448`
  `assert_message`; assertions at `run.ml:452-541`; result count and values
  at `run.ml:430-438`).
- The reference also has `assert_malformed_custom` and
  `assert_invalid_custom` for custom sections and annotations. They appear
  only in files wabt cannot convert.
- Recommendation: check the category strictly. Malformed and invalid are
  distinct, since swashm must follow the spec's decode/validate split.
- Treat message text as advisory: map trap texts to kinds, and offer a
  `--strict-text` mode for decode and validation messages.
- wabt's `spectest-interp` checks only that rejection happens.

Trap texts in `assert_trap`, with counts:

| expected text (prefix) | 2.0 | 3.0 | suggested kind |
|---|---|---|---|
| uninitialized element (one is "uninitialized element 2", `bulk.wast:221`) | 1,765 | 3,565 | null entry hit by `call_indirect` |
| out of bounds memory access | 343 | 823 | memory OOB |
| out of bounds table access | 73 | 140 | table OOB (`table.get/set/fill/copy/init`) |
| unreachable | 71 | 89 | unreachable |
| integer overflow | 41 | 41 | |
| invalid conversion to integer | 40 | 40 | |
| integer divide by zero | 38 | 38 | |
| undefined element | 25 | 28 | `call_indirect` index ≥ table size |
| indirect call type mismatch | 12 | 16 | |
| out of bounds | 0 | 7 | `memory64/bulk64.wast`; accept either OOB kind |
| null function reference | 0 | 2 | `call_ref`, `return_call_ref` (**3.0 delta**) |
| null reference | 0 | 1 | `ref.as_non_null` (**3.0 delta**) |

- The reference appends detail to some messages, e.g. the element index.
  That is why the prefix rule exists.
- GC texts will appear once those files convert: "null structure
  reference", "null array reference", "null i31 reference", "out of bounds
  array access", "cast failure" (from the GC proposal, *unverified* against
  the converted suite).

Other texts:

- `assert_exhaustion`: always "call stack exhausted".
- `assert_unlinkable`: "incompatible import type" (72 / 172) and "unknown
  import" (11 / 16).
- `assert_uninstantiable`: "out of bounds memory access" (17 / 35), "out of
  bounds table access" (15 / 16), "unreachable" (2 / 3).

Decoder and validator texts, for error-message design. These are binary
`assert_malformed` only; the text ones are irrelevant.

- **2.0:**
  - malformed UTF-8 encoding 528; integer too large 35; integer
    representation too long 32; unexpected content after last section 23;
    magic header not detected 16; unexpected end 12; zero byte expected 10;
  - section size mismatch 8; unexpected end of section or function 7;
    unknown binary version 6; malformed section id 6; malformed import kind
    6; malformed memop flags 5; function and code section have inconsistent
    lengths 5;
  - malformed mutability 4; length out of bounds 4; data count and data
    section have inconsistent lengths 4; too many locals 2; illegal opcode 2;
    data count section required 2; malformed reference type 1; END opcode
    expected 1.
- **3.0** drops "zero byte expected" and adds "malformed limits flags" (7)
  and "illegal opcode ff".
- `assert_invalid` (2.0): type mismatch 1,865; alignment must not be larger
  than natural 58; invalid lane index 48; constant expression required 22;
  unknown global 21; duplicate export name 19; unknown local 19; unknown
  label 14; unknown memory 13; plus 21 rarer texts.
- **3.0 delta:** `assert_invalid` adds uninitialized local, offset out of
  range, table size, memory size, immutable global, and unknown tag.

### 3.5 Instantiation order and partial effects

2.0 (`ref/spec-2.0/document/core/exec/modules.rst` §Instantiation, about
line 591):

1. Validate.
2. Match imports. *All failures up to here precede any store mutation.*
3. Evaluate globals and element-segment expressions.
4. Allocate.
5. For each active element segment in order: `table.init`, then `elem.drop`.
   Then `elem.drop` every declarative segment.
6. For each active data segment in order: `memory.init`, then `data.drop`.
7. Run `start`.

A trap in steps 5–7 leaves earlier writes in place.

**3.0 delta:** `$instantiate` (`ref/spec-3.0/specification/wasm-3.0/4.4-execution.modules.spectec:169-194`)
changes the following:

- Globals are evaluated in order, and each may read earlier globals.
- Table initializer expressions are evaluated next.
- Element segments run, then data segments, then start, the same order as
  2.0.

Tests that pin this down (`ref/spec-2.0/test/core/linking.wast`):

- Unknown import, so nothing may be written (lines 252-262, 384-395).
- Element segment at 7 written before a partially out-of-bounds segment
  traps; `$Mt.call 7` then succeeds (lines 264-276). That call runs `$f`
  from the **failed** instance through the shared table. Its function, code
  and module instance must stay alive, so there is no arena rollback on
  instantiation failure.
- Element segments are applied before data segments (lines 278-288).
- Data written before a partially out-of-bounds data segment persists
  (lines 397-407).
- The start function traps after data and elem were applied (lines
  421-453).
- Imported memory grows across tests: the memory "is 5 pages large by the
  time we get here".

External types use *current* sizes.

- Before any growth, `imports.wast:528,562` expect `(import "spectest"
  "memory" (memory 2))` to be unlinkable against the 1-page memory.
- `imports.wast:570-578` then links `(memory 0 3)` against actual max 2,
  and grows it.
- A wabt probe confirmed that after growth to 2 pages, a later
  `(memory 2)` import links.

### 3.6 Resource needs

| need | evidence |
|---|---|
| non-tail call depth of about 205 frames | deepest legitimate recursion: `odd 200` in `call.wast:334`, `call_indirect.wast:582` and 3.0 `call_ref.wast:123`. The reference's limit is 256 frames (`interpreter/main/flags.ml:9`, `exec/eval.ml:1081,1115`), so no suite test needs more |
| deterministic stack exhaustion | 15 `assert_exhaustion`: `call.wast:337-338`, `call_indirect.wast:585-586`, `fac.wast:109` (`fac-rec 1073741824`), `skip-stack-guard-page.wast:2275-2284` (10) |
| byte- or slot-based stack limit | `skip-stack-guard-page`: 1,056 i64 locals (8,448 bytes) per frame, unconditional self-recursion (line 155) |
| tail calls reuse frames (3.0) | 1,000,000-deep loops: `return_call.wast:121-133`, `return_call_ref.wast:195-207`. Up to 200,002 in `return_call_indirect.wast:282-292` |
| about 53 MB of linear memory | 2.0 `memory_grow.wast:41-48` grows one memory to 804 pages (52,690,944 bytes). 3.0: `memory_grow.wast:6-13` and `memory64/memory_grow64.wast:41-46` do the same; the multi-memory files grow only a few pages |
| graceful grow failure | `memory_grow.wast:46-47` (beyond 65,536 pages gives −1); `table_grow.wast:42-50` (0x10 + 0xffff_fff0 elements gives −1) |
| no allocation for definitions | `memory.wast:8`, `table.wast:9`, and the definitions in `memory64.wast` / `table64.wast` |
| many live instances per file | up to 402 modules (`const.wast`), 98 (`float_exprs.wast`). All stay alive until the file ends. Largest initial memory is 3 / 6 pages; largest initial table is 1,000 |
| fuel | no suite action needs a limit. The biggest loops are the 10^6 tail-call loops, roughly 10^7 instructions (estimate, *unverified*). Default to a large per-action fuel (e.g. 2^34), make it configurable, and report fuel-out as its own failure |
| time | `spectest-interp` runs all of 2.0 in about 1.3 s. A per-file CTest TIMEOUT of 300 s only catches hangs |

### 3.7 Reporting and exit codes

- Format failure lines as
  `<source_filename>:<line>: <command>: <detail>`, which editors can jump to.
- End with one summary line per file: passed, failed, skipped.
- Exit codes:
  - 0: all runnable commands passed (skips allowed).
  - 1: any failure.
  - 77: the whole file is unrunnable, e.g. a stub JSON from a failed
    conversion (§6) or an unsupported level. CTest's `SKIP_RETURN_CODE`
    maps this to *Skipped*.
  - 2: usage or I/O error.
- Useful flags:
  - `--line N`: run only up to and including the command at line N, so the
    state is right.
  - `--level`, `--fuel`, `--strict-text`.
  - `-v`: print spectest output and every command.

### 3.8 What the runner needs from the swashm API

The API design itself is a separate question. These needs constrain it:

1. **Decode and validate from bytes**, with distinct *malformed* and
   *invalid* outcomes, a message, and a byte offset. A selectable feature
   level is likely needed (§5.6). Validation must be eager: lazy validation
   would make `assert_invalid` pass for the wrong reason.
2. **Linking:**
   - Resolve imports by (module bytes, field bytes, kind/type), via a
     resolver callback or an explicit import list.
   - *Unknown import* and *incompatible import type* must be
     distinguishable.
   - There must be no side effects on failure.
   - Subtyping and limits matching use current sizes.
3. **Instantiation:**
   - Traps report a kind.
   - Effects already made persist.
   - Objects created by a failed instantiation stay valid.
4. **Exports:**
   - Lookup by counted byte string (names contain NUL).
   - Kind and type queries.
   - Global read.
   - Exported tables and memories must be importable by later instances.
     This is shared identity, not a copy.
5. **Invoke:**
   - Tagged argument and result arrays, with f32 and f64 as bits and v128
     as 16 bytes.
   - Outcomes: OK, trap(kind), exhaustion, fuel-out, exception
     (**3.0 delta**), host error.
6. **Host objects:**
   - Functions with a type and a callback; the spectest `print*` functions
     need nothing more.
   - Immutable globals.
   - A funcref table with limits.
   - A memory with limits.
7. **References:**
   - externref carries a 64-bit host payload, distinct from null even when
     the payload is 0.
   - funcref results need at least a null / non-null test.
8. **Limits:** call depth or stack bytes, fuel, and maximum memory and table
   sizes. Grow returns −1 at a limit; it never aborts.

## 4. spectest and other host modules

### 4.1 spectest exports

| name | kind | type | value / limits |
|---|---|---|---|
| `print` | func | [] → [] | does nothing observable |
| `print_i32` | func | [i32] → [] | |
| `print_i64` | func | [i64] → [] | |
| `print_f32` | func | [f32] → [] | |
| `print_f64` | func | [f64] → [] | |
| `print_i32_f32` | func | [i32 f32] → [] | |
| `print_f64_f64` | func | [f64 f64] → [] | |
| `global_i32` | global | immutable i32 | 666 |
| `global_i64` | global | immutable i64 | 666 |
| `global_f32` | global | immutable f32 | 666.6 rounded to f32: bits 0x4426A666 (1143383654) |
| `global_f64` | global | immutable f64 | 666.6: bits 0x4084D4CCCCCCCCCD (4649074691427585229) |
| `table` | table | funcref, i32 addresses, min 10, max 20 | all null |
| `table64` | table | funcref, i64 addresses, min 10, max 20 | **3.0 delta**: all null. The 3.0 README listing omits it |
| `memory` | memory | i32 addresses, min 1, max 2 pages | zeroed |

Source: `ref/spec-3.0/interpreter/host/spectest.ml:10-64`. 2.0 is the same
minus `table64` (`ref/spec-2.0/interpreter/host/spectest.ml`). The reference
`print*` functions write `value : type` lines to stdout. A runner may print
them only in verbose mode.

### 4.2 Semantics that tests depend on

- **Lookup ignores the requested type.** `lookup name _` returns a fixed
  object.
  - A module importing `spectest.memory` as a function or as a global
    gets a memory, and fails with "incompatible import type"
    (`imports.wast:219, 337`).
  - An unknown field such as `"unknown"` fails with "unknown import"
    (lines 129, 263, 414, 515).
- **The table and memory are singletons.** They are top-level OCaml values
  created once per process, and the reference runs one `.wast` per process.
  So within a file, every importer shares them.
  - A probe confirmed this in wabt: data written by one module, a table
    entry set by another, and growth were all visible to later modules.
  - Example: `imports.wast:570-578` imports `(memory 0 3)` against actual
    max 2. Grow returns 1, 1, 2, −1, 2 in that order.
  - Create fresh ones per file, never per import.
- **Globals and functions are fresh per lookup.** Identity is unobservable,
  since the globals are immutable.
- **666 is load-bearing:**
  - `elem.wast:120-131` places an element at offset `global_i32` in a
    1,000-entry table.
  - `data.wast:66-85` and `158-168` write at offset 666 into a 1-page
    memory, either the module's own or spectest's.
  - `data.wast:230-237` expects offset 666 into an own `(memory 0)` to trap.
  - The bytes written into spectest's memory stay there for the rest of the
    file.

### 4.3 Other module names

- All other import module names are created by the scripts: `register`
  makes an instance's exports importable under `as`.
- The empty name `""` (2.0: global, imports; 3.0: global) and `"env"`
  (3.0: return_call_indirect) appear only in modules that are never linked, i.e.
  `assert_invalid`.
- `"not wasm"` is a registered *empty* module. `imports.wast:654-676` then
  imports the one name "overloaded" from it 16 times, each with a different
  type, and expects "unknown import".
  Duplicate import names must still validate.

`register` names (name → `as`):

| file | registrations |
|---|---|
| elem | `$module1`→module1, `$m`→exporter, `$module4`→module4 |
| imports (2.0) | current→test, current→"not wasm" |
| imports (3.0) | test, test-table-10-inf, test-table-10-20, test-memory-2-inf, test-memory-2-4, "not wasm" |
| linking | `$Mf`→Mf, current→reexport_f, `$Mg`→Mg, `$Mref_ex`→Mref_ex, `$Mt`→Mt, `$G1`→G1, `$Mtable_ex`→Mtable_ex, `$Mm`→Mm, `$Ms`→Ms |
| memory_grow | `$Mgm`→grown-memory, `$Mgim1`→grown-imported-memory |
| table_grow | `$Tgt`→grown-table, `$Tgit1`→grown-imported-table |
| ref_func | current→M |
| simd_linking | current→Mv128 (a v128 global across modules) |
| table_copy, table_init (and the 3.0 `*64` variants) | current→a (120 imports from it in 2.0; 255 in 3.0 with the `*64` files) |
| global (3.0) | current→G |
| instance (3.0) | `$I1`→I1, `$I2`→I2, `$I`→I |
| table (3.0) | current→M |
| memory64/memory64-imports (3.0) | 8 names: test-{table,table64}-10-{inf,20}, test-{memory,memory64}-2-{inf,4} |
| multi-memory/* (3.0) | test, M, M1, M2, Mt, Mm, Ms, grown-memory, grown-imported-memory |

### 4.4 Per-file requirements (2.0)

| file | what it needs beyond plain invoke-and-compare |
|---|---|
| binary, binary-leb128, custom | decoder edge cases: 116 + 58 + 8 binary malformed; `module binary` with non-minimal LEBs; two named modules in binary |
| names | export names with NUL, controls, `"`, `\`, 0x7f and 2,311 raw non-ASCII bytes; empty names. The JSON escapes are §8 |
| utf8-custom-section-id, utf8-import-field, utf8-import-module | 176 malformed UTF-8 cases each: strict UTF-8 validation of names |
| imports | spectest singletons; type-ignoring lookup; 71 unlinkable; registered "test" and "not wasm"; current-size limits matching; the memory grow sequence at lines 570-578 |
| exports | `get` actions; named modules `$Func`, `$Global`, `$Other1`, `$Other2`; qualified invokes |
| linking | 9 registers, 17 named modules, 83 qualified actions (75 invokes, 8 gets), 12 unlinkable, 7 uninstantiable; shared globals, tables and memories; partial-initialization rules (§3.5) |
| data, elem | 14 / 12 uninstantiable; spectest `global_i32` as offset; elem has 3 registers and qualified invokes |
| start | start runs at instantiation and calls `spectest.print_i32`; 1 uninstantiable |
| memory_grow, table_grow | registered grown memories and tables visible across instances; 804 pages; −1 results |
| table_copy, table_init | one exporting module registered as "a"; 1,206 / 582 traps |
| call, call_indirect, fac, skip-stack-guard-page | `assert_exhaustion` |
| bulk, memory_copy, memory_fill, memory_init, memory_redundancy, float_memory, float_exprs, table_copy, table_init, ref_func, ref_is_null, start, table_get, func_ptrs | bare `action` commands that set up state |
| f32, f64, float_exprs, float_misc, conversions, simd_conversions, simd_f32x4{,_arith,_rounding}, simd_f64x2{,_arith,_rounding} | NaN patterns; float_exprs also checks exact NaN payloads |
| f32_bitwise, f64_bitwise, float_exprs:2300-2402, float_misc:636-653, float_memory | bit-exact NaN results: `abs`, `neg` and `copysign` touch only the sign bit, even of an sNaN; loads and stores keep sNaN payloads (`float_memory`); float_exprs checks NaN bits through reinterpret |
| func | 17-parameter, 16-result signature (`func.wast:401`) |

3.0 additions (Appendix B has the full list):

- `instance` (definitions, generative instances, tag import and export,
  multiple memories).
- `memory64/memory64-imports` (30 unlinkable limit cases across i32/i64
  address types).
- `table` (table initializers; a typed-ref global imported across modules).
- `global` (definition order, `global.get` of own globals).
- `exceptions/throw`, `exceptions/throw_ref` (7 `assert_exception` each).
- `relaxed-simd/*` (`either`).
- `return_call*` (deep tail calls).

## 5. Suite composition and conversion

### 5.1 The 2.0 suite (148 files: 90 top-level, 58 under simd/)

| group | files |
|---|---|
| binary format | binary, binary-leb128, custom, names, utf8-custom-section-id, utf8-import-field, utf8-import-module |
| text format (little or nothing runnable) | comments, inline-module, obsolete-keywords, token, type, utf8-invalid-encoding; partly const, float_literals, int_literals |
| control flow | block, br, br_if, br_table, if, loop, labels, nop, return, select, switch, unreachable, unwind, stack, forward, left-to-right |
| functions, locals, globals | call, call_indirect, fac, func, func_ptrs, local_get, local_set, local_tee, global, start, skip-stack-guard-page |
| numerics | i32, i64, int_exprs, int_literals, f32, f32_bitwise, f32_cmp, f64, f64_bitwise, f64_cmp, float_exprs, float_literals, float_misc, conversions, const, traps |
| memory | address, align, load, store, memory, memory_grow, memory_size, memory_trap, memory_redundancy, float_memory, endianness, data |
| bulk memory | bulk, memory_copy, memory_fill, memory_init, table_copy, table_init, elem |
| reference types and tables | ref_func, ref_is_null, ref_null, table, table-sub, table_fill, table_get, table_grow, table_set, table_size |
| validation only | unreached-invalid, unreached-valid (and table-sub) |
| linking | imports, exports, linking |
| SIMD (simd/) | 58 `simd_*` files, including simd_linking (v128 globals) |

### 5.2 The 3.0 suite (258 files)

| directory | files | convert | adds |
|---|---|---|---|
| top level | 97 | 92 | typed refs, tail calls, extended const, tags in imports/exports, module definitions and instances |
| bulk-memory/ | 8 | 8 | the 2.0 bulk files, moved; table-sub now uses typed refs |
| exceptions/ | 4 | 2 | tag, throw, throw_ref, try_table |
| gc/ | 17 | 1 | GC; only binary-gc converts |
| memory64/ | 25 | 25 | 64-bit memories and tables (table64) |
| multi-memory/ | 41 | 41 | multiple memories |
| relaxed-simd/ | 7 | 7 | relaxed SIMD (`either`); i32x4_relaxed_trunc has no assertions |
| simd/ | 59 | 59 | the 2.0 files plus simd_memory-multi (needs multi-memory) |

- New top-level files: annotations, br_on_non_null, br_on_null, call_ref, id,
  instance, local_init, ref, ref_as_non_null, return_call,
  return_call_indirect, return_call_ref, type-canon, type-equivalence,
  type-rec.
- 125 files keep their 2.0 command counts. Appendix B lists every new,
  changed and unconvertible file with the features it needs.
- "Same counts" does not mean identical binaries.
  `--enable-function-references` makes wabt emit element segments in the
  expression form. That form is legal 2.0 (flags 4–7), but it exercises
  different decoder paths.
- `ref/testsuite` is the flat, newer suite (258 `.wast` at top level, plus
  `proposals/`, `legacy/`, `custom/`). With the 3.0 flags, 29 files fail. On
  top of wg-3.0's failures, `call_indirect`, `return_call_indirect`,
  `table_init` and `table_init64` now use GC types; `cast` uses `ref.test`;
  and `names` uses `\u{...}` escapes that wabt rejects ("bad escape").
  **Prefer the wg-3.0 tag for now.**

### 5.3 Conversion flags

wabt 1.0.42 defaults (`feature.def`):

- **On:** exceptions, mutable-globals, saturating-float-to-int,
  sign-extension, simd, multi-value, tail-call, bulk-memory, reference-types,
  annotations, memory64, multi-memory, extended-const, relaxed-simd.
- **Off:** threads, function-references, code-metadata, gc,
  custom-page-sizes, compact-imports, wide-arithmetic.
- Only the opposite flag exists. `--enable-memory64` fails with "unknown
  option" and exit 1.

| target | flags for 1.0.42 | result |
|---|---|---|
| 2.0 | `--disable-exceptions --disable-tail-call --disable-annotations --disable-memory64 --disable-multi-memory --disable-extended-const --disable-relaxed-simd` | identical to default flags: all 148 JSON and 5,672 module files byte-identical (verified) |
| 3.0 | `--enable-function-references` | 235 / 258 convert. Adding `--enable-gc` changes nothing; with defaults only, 40 fail |
| never | `--enable-all` | identical JSON for 2.0, but 207 `.wasm` differ: compact imports plus the elem expression form. `wasm-validate` reports "module uses compact imports, but feature not enabled" |

- About #2845: the compact-import encoding wabt writes declares the import
  vector count as the number of imports (18) where only 3 entries follow,
  while the proposal's tests count entries.
- Either way, a 2.0/3.0 decoder must reject these binaries. `--enable-all`
  silently turns valid tests into malformed ones.
- Probe `--help` at configure time and add `--enable-X` / `--disable-X`
  only when offered (§6.3).

### 5.4 Conversion failures (3.0, `--enable-function-references`)

| file | first wast2json error | needs |
|---|---|---|
| annotations.wast | 14:7 unexpected char | `(@...)` annotation syntax (text only) |
| ref_null.wast | 3:35 unexpected token anyref | GC abstract heap types, exnref |
| type-canon.wast | 2:4 unexpected token "rec" | GC recursive types |
| type-equivalence.wast | 31:4 "rec" | same |
| type-rec.wast | 5:3 unexpected token ( | same |
| exceptions/tag.wast | 31:4 "rec" | rec types (the rest is plain exception handling) |
| exceptions/try_table.wast | 408:42 unexpected token "exn" | `(ref exn)` heap type |
| gc/* (16 of 17) | "struct not allowed", "array type not allowed", "sub", "i31" | GC |

Losing `try_table.wast` and `tag.wast` means core exception handling is
largely untested through wabt. Options are listed in §9.

### 5.5 Oracle baselines (`spectest-interp`)

These counts include every command except `register` and `instance`.

| run | passed |
|---|---|
| 2.0 JSON, 2.0 flags | 53,984 / 53,984 (about 1.3 s for the whole suite) |
| 2.0 JSON, wabt default (3.0-ish) features | 53,952 / 53,984: 23 binary verdict changes (§5.6) plus 9 text cases |
| 3.0 JSON | 64,137 / 64,155. The 18 misses are wabt gaps: data 2, elem 2, global 8 (global.get of own globals), id 1, relaxed_dot_product 3, token 2 |

### 5.6 2.0 tests whose verdict changes under 3.0 rules

| 2.0 test | 2.0 expects | under 3.0 rules | why |
|---|---|---|---|
| `align.wast:949, 968` (align.112, .113) | malformed "malformed memop flags" (flags ≥ 0x40) | decodes: bit 6 now means "memory index follows". 3.0's `align.wast:947-963` asserts "type mismatch" for the 0x41 form | multi-memory |
| `binary-leb128.wast:218, 226` | malformed "integer representation too long" (6-byte limits LEB) | valid | limits are u64 LEB (`5.2-binary.types.spectec:83-87`) |
| `binary-leb128.wast:526, 534, 542, 551` | malformed "integer too large" (high bits set in the 5th byte) | valid | same |
| `binary.wast:126-298` (binary.41–50) | malformed "zero byte expected" (`memory.size` / `memory.grow` reserved byte) | 41 and 46 become invalid (memory 1 unknown); the other 8 are valid (non-minimal LEB 0) | the byte is a memory index |
| `imports.wast:488, 492, 496` | invalid "multiple memories" | valid | multi-memory |
| `memory.wast:10, 11` | invalid "multiple memories" | valid | multi-memory |
| `global.wast:351, 355` | invalid "unknown global" | valid | constant expressions may read earlier immutable globals |
| `data.wast:88, 92` | invalid "unknown global" | valid | same (3.0 `data.wast:89` is now a plain module) |
| `elem.wast:170, 174` | invalid "unknown global" | valid | same |
| text only (skipped anyway) | `address.wast:214`, `simd/simd_address.wast:144,152`, `table.wast:28,32,36`, `memory.wast:80,84,88` | | 64-bit literals now parse |

That is 23 binary tests found by wabt, plus 6 that wabt misses, because it
still rejects `global.get` of non-imported globals: 29 in all.

- The 2.0 tests asserting "constant expression required" (e.g. `f32.neg`,
  `i32.ctz`, mutable imported global) stay invalid in 3.0.
- No 2.0 test uses `i32.add` in a constant expression (verified by grep).
- **Decision needed:**
  - Either the engine takes a feature level and the 2.0 suite runs with 2.0
    rules,
  - or a 3.0-only engine runs the 2.0 suite with an override list keyed by
    `file:line` (the 29 rows above).
  - wasm3 took the second route.
- **3.0 delta, inverse case:** 3.0's own `binary.wast` drops these tests,
  and 3.0's `align.wast` rewrites them.

## 6. CMake/CTest design

### 6.1 Requirements and how they are met

| requirement | design |
|---|---|
| nothing happens under FetchContent | `option(SWASHM_TESTS ... ${PROJECT_IS_TOP_LEVEL})`. Tests, `enable_testing()`, `find_program` and conversion all live behind it. Never `include(CTest)` in the library: it adds `BUILD_TESTING` and Dart targets to the consumer. Never gate on `BUILD_TESTING`, which a consumer may set ON for its own tests |
| graceful without wabt or ref/ | missing `wast2json` or a missing directory gives a STATUS message and no tests. FetchContent consumers never have `ref/` (gitignored) |
| build-time conversion | one `add_custom_command(OUTPUT x.json ...)` per `.wast`, DEPENDS on the `.wast`, the wrapper script and the wast2json executable; one `add_custom_target(... ALL)` per suite |
| one test per .wast | `add_test(NAME spec2/<rel stem> COMMAND swashm-spectest --level 2.0 <json>)`, with LABELS `spec;spec2`, `SKIP_RETURN_CODE 77`, TIMEOUT 300 |
| unconvertible files don't break the build | a wrapper script runs wast2json. On failure it writes a stub JSON with a `swashm_skip` reason, and the runner exits 77 for it |
| directory configurable | cache `SWASHM_SPEC2_DIR`, default `${PROJECT_SOURCE_DIR}/ref/spec-2.0/test/core`; opt-in `SWASHM_SPEC3_DIR`; `SWASHM_SPEC_EXCLUDE` regex, default `^gc/` |
| subdirectories and name collisions | `GLOB_RECURSE ... CONFIGURE_DEPENDS RELATIVE`; outputs mirror the tree under `${CMAKE_CURRENT_BINARY_DIR}/<suite>/` |
| cross builds | `add_test` with a target name prepends `CMAKE_CROSSCOMPILING_EMULATOR` (verified). wast2json runs on the build host |

Minimum CMake versions:

- `PROJECT_IS_TOP_LEVEL`: 3.21. The sketch includes a fallback.
- `GLOB CONFIGURE_DEPENDS`: 3.12.
- `SKIP_RETURN_CODE`: 3.9.
- Requiring 3.16 with the fallback is safe.

### 6.2 Cache variables

| variable | default | meaning |
|---|---|---|
| `SWASHM_TESTS` | `PROJECT_IS_TOP_LEVEL` | build tests and register CTest tests |
| `SWASHM_WAST2JSON` | `find_program(wast2json)` | converter; set it to empty to disable |
| `SWASHM_SPEC2_DIR` | `${PROJECT_SOURCE_DIR}/ref/spec-2.0/test/core` | 2.0 `.wast` tree; empty disables |
| `SWASHM_SPEC3_DIR` | empty | 3.0 `.wast` tree (opt-in) |
| `SWASHM_SPEC_EXCLUDE` | `^gc/` | regex over relative paths |

### 6.3 Sketch (verified as written, with a stand-in runner)

Top-level `CMakeLists.txt` (excerpt):

```cmake
cmake_minimum_required(VERSION 3.16)
project(swashm LANGUAGES C CXX)

if(NOT DEFINED PROJECT_IS_TOP_LEVEL)  # CMake < 3.21
  if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
    set(PROJECT_IS_TOP_LEVEL ON)
  else()
    set(PROJECT_IS_TOP_LEVEL OFF)
  endif()
endif()
option(SWASHM_TESTS "Build swashm tests" ${PROJECT_IS_TOP_LEVEL})

# ... add_library(swashm ...) and add_library(swashm::swashm ALIAS swashm)

if(SWASHM_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
```

`tests/CMakeLists.txt`:

```cmake
add_executable(swashm-spectest spectest.cpp)
target_link_libraries(swashm-spectest PRIVATE swashm::swashm)

find_program(SWASHM_WAST2JSON NAMES wast2json DOC "wabt's wast2json")
set(SWASHM_SPEC2_DIR "${PROJECT_SOURCE_DIR}/ref/spec-2.0/test/core"
    CACHE PATH "Wasm 2.0 .wast tree (empty: no 2.0 spec tests)")
set(SWASHM_SPEC3_DIR ""
    CACHE PATH "Wasm 3.0 .wast tree (empty: no 3.0 spec tests)")
set(SWASHM_SPEC_EXCLUDE "^gc/"
    CACHE STRING "Regex of .wast paths, relative to the tree, to leave out")

# Flags for one feature level, from what this wast2json offers: a feature
# that is on by default has only --disable-X, one that is off only
# --enable-X, and the defaults move between wabt releases. Never use
# --enable-all: it turns on compact imports (wabt issue #2845).
function(swashm_wast2json_flags level out)
  execute_process(COMMAND "${SWASHM_WAST2JSON}" --help
                  OUTPUT_VARIABLE help ERROR_QUIET)
  set(on  mutable-globals saturating-float-to-int sign-extension simd
          multi-value bulk-memory reference-types)
  set(off threads code-metadata gc custom-page-sizes compact-imports
          wide-arithmetic)
  set(v3  exceptions tail-call annotations memory64 multi-memory
          extended-const relaxed-simd function-references)
  if(level STREQUAL "3.0")
    list(APPEND on ${v3})
  else()
    list(APPEND off ${v3})
  endif()
  set(flags "")
  foreach(f IN LISTS on)
    if(help MATCHES "--enable-${f}[ \n]")
      list(APPEND flags "--enable-${f}")
    endif()
  endforeach()
  foreach(f IN LISTS off)
    if(help MATCHES "--disable-${f}[ \n]")
      list(APPEND flags "--disable-${f}")
    endif()
  endforeach()
  set(${out} "${flags}" PARENT_SCOPE)
endfunction()

function(swashm_add_spec_suite name dir level)
  if(dir STREQUAL "")
    return()
  elseif(NOT IS_DIRECTORY "${dir}")
    message(STATUS "swashm: ${name}: ${dir} not found, skipping")
    return()
  endif()
  swashm_wast2json_flags("${level}" flags)
  message(STATUS "swashm: ${name}: wast2json ${flags}")
  file(GLOB_RECURSE wasts CONFIGURE_DEPENDS RELATIVE "${dir}" "${dir}/*.wast")
  list(SORT wasts)
  set(jsons "")
  foreach(rel IN LISTS wasts)
    if(NOT SWASHM_SPEC_EXCLUDE STREQUAL "" AND rel MATCHES "${SWASHM_SPEC_EXCLUDE}")
      continue()
    endif()
    string(REGEX REPLACE "\\.wast$" "" stem "${rel}")
    # Mirror the tree: wast2json names modules after the JSON file, and
    # 3.0 has both memory_grow.wast and multi-memory/memory_grow.wast.
    set(json "${CMAKE_CURRENT_BINARY_DIR}/${name}/${stem}.json")
    add_custom_command(
      OUTPUT "${json}"
      COMMAND "${CMAKE_COMMAND}" "-DWAST2JSON=${SWASHM_WAST2JSON}"
              "-DFLAGS=${flags}" "-DSRC=${dir}/${rel}" "-DOUT=${json}"
              -P "${CMAKE_CURRENT_SOURCE_DIR}/wast2json.cmake"
      DEPENDS "${dir}/${rel}" "${CMAKE_CURRENT_SOURCE_DIR}/wast2json.cmake"
              "${SWASHM_WAST2JSON}"
      COMMENT "wast2json ${name}/${rel}"
      VERBATIM)
    list(APPEND jsons "${json}")
    add_test(NAME "${name}/${stem}"
             COMMAND swashm-spectest --level "${level}" "${json}")
    set_tests_properties("${name}/${stem}" PROPERTIES
      LABELS "spec;${name}" SKIP_RETURN_CODE 77 TIMEOUT 300)
  endforeach()
  add_custom_target(swashm-${name}-json ALL DEPENDS ${jsons})
endfunction()

if(NOT SWASHM_WAST2JSON)
  message(STATUS "swashm: wast2json not found, spec tests disabled")
else()
  swashm_add_spec_suite(spec2 "${SWASHM_SPEC2_DIR}" 2.0)
  swashm_add_spec_suite(spec3 "${SWASHM_SPEC3_DIR}" 3.0)
endif()
```

`tests/wast2json.cmake`:

```cmake
# cmake -DWAST2JSON=exe -DFLAGS=a;b -DSRC=x.wast -DOUT=x.json -P wast2json.cmake
# Converts one .wast. If wast2json fails, writes a stub JSON with a
# "swashm_skip" reason instead: the runner exits 77 (CTest: Skipped), and
# one unconvertible file never breaks the build.
get_filename_component(dir "${OUT}" DIRECTORY)
file(MAKE_DIRECTORY "${dir}")
execute_process(
  COMMAND "${WAST2JSON}" ${FLAGS} "${SRC}" -o "${OUT}"
  RESULT_VARIABLE rc OUTPUT_QUIET ERROR_VARIABLE err)
if(NOT rc EQUAL 0)
  string(REGEX MATCH "error: [^\n]*" why "${err}")
  foreach(v why SRC)
    string(REPLACE "\\" "/" ${v} "${${v}}")
    string(REPLACE "\"" "'" ${v} "${${v}}")
  endforeach()
  file(WRITE "${OUT}" "{\"source_filename\": \"${SRC}\", \"commands\": [], "
                      "\"swashm_skip\": \"wast2json: ${why}\"}\n")
  message(STATUS "wast2json failed on ${SRC}: ${why}")
endif()
```

Notes:

- A list in a quoted `-DFLAGS=a;b` survives `add_custom_command` with
  VERBATIM: Ninja shows `"-DFLAGS=--disable-exceptions;..."`. Inside the
  script, the unquoted `${FLAGS}` expands to separate arguments. Verified:
  the output matches a direct conversion byte for byte, except
  `source_filename`, which becomes absolute.
- The runner must treat a top-level `swashm_skip` key as "print the reason,
  exit 77".
- Re-touching the wrapper or upgrading wast2json reconverts everything;
  touching one `.wast` reconverts one file.
- The runner resolves `filename` against `dirname(json)`, so the mirrored
  tree can be copied elsewhere and still works.

### 6.4 Verified behavior of the prototype

Prototype: the files above plus a stand-in runner. It is in the scratchpad
only and is not part of the repo.

- **2.0 only:** 148 tests (`spec2/address` … `spec2/simd/simd_lane` …). The
  conversion step takes 0.3 s wall (1.1 s CPU) with Ninja.
- **2.0 + 3.0 with the `^gc/` exclusion:** 148 + 241 tests. 7 conversions
  fail, and CTest lists them as *Skipped*:
  - spec3/annotations, exceptions/tag, exceptions/try_table, ref_null,
    type-canon, type-equivalence, type-rec.
  - Without the exclusion there are 258 spec3 tests, 23 of them skipped.
- **FetchContent consumer**
  (`FETCHCONTENT_SOURCE_DIR_SWASHM` pointing at the prototype):
  - `SWASHM_TESTS:BOOL=OFF` in the cache.
  - No wast2json rules in `build.ninja`.
  - Only the consumer's own test is registered.
- **Emulator:** `-DCMAKE_CROSSCOMPILING_EMULATOR=/usr/bin/env` produced
  `add_test(spec2/address "/usr/bin/env" ".../swashm-spectest" ...)`.

### 6.5 Variants and extras

- **Pre-converted JSON.** For hosts without wabt, e.g. Windows w64devkit:
  - Add `SWASHM_SPEC2_JSON_DIR`. When set, glob `*.json` under it and
    register tests without conversion.
  - The mirrored tree is relocatable because every `filename` is relative.
  - Convert on any Unix box with the same function and copy the build
    subdirectory.
- **Ad hoc runs:**
  - `ctest -L spec2 -j"$(nproc)" --output-on-failure`
  - `ctest -R 'spec3/memory64/'`
  - `build/tests/swashm-spectest --level 2.0 build/tests/spec2/address.json --line 104`
- **Sanitizers.** The whole suite is a cheap ASan/UBSan smoke test of the
  engine. Run it in CI under a sanitizer configuration.
- **Fuzz seed corpus.** The converted modules, 4,581 / 5,653 `.wasm`
  including malformed and invalid ones, make a ready seed corpus for
  decoder/validator fuzzing. The JSON runner's own parser is a second
  fuzz target (§8).
- **Own tests.** swashm-specific `.wast` files (fuel, limits, API behavior
  expressible as scripts) can live in `tests/wast/` and go through the same
  function as a third suite.

## 7. Lessons from wasm3's runner (and wabt's)

These summarize `~/src/wasm3/test/run-spec-test.py`; no code is reproduced.

- **Pinned, pre-converted input.** wasm3 downloads a converted archive
  (`wasm3/wasm-core-testsuite`, per spec tag) instead of converting
  locally.
  - Converter output varies by version and flags: the funcref encoding, and
    signed versus unsigned integers.
  - Pin the wabt version in CI, or keep the pre-converted option (§6.5).
- **Process protocol.** wasm3 drives its REPL over a pipe with
  whitespace-separated tokens. That forced blacklists:
  - The empty registration name has no token.
  - Its C strings truncated NUL-containing names (`names.wast`).
  - An in-process C++ runner with counted strings avoids both classes.
- **Eager everything.** wasm3 needs `--spec-repl` (`--repl` plus
  `--compile`) to turn off lazy compilation, or validation failures hide
  until a function is called. It also cannot reject imports from unloaded
  modules eagerly.
  - Its blacklist has `imports.141` (2.0) / `imports.177` (3.0): the
    "not wasm" overload case.
  - swashm must validate fully at load, and resolve every import at
    instantiation.
- **NaN handling.** wasm3 defaults to "relaxed NaN", where any NaN matches,
  because targets differ:
  - x87 and ARM soft-float quieting, the MIPS / SH4 / SPARC / m68k NaN
    conventions, and m68k extended precision.
  - A float bit-handling bug can therefore pass silently.
  - swashm should compare patterns exactly (§2.5), and test on i686 and a
    big-endian target, e.g. ppc under QEMU.
- **Integer handling.** wasm3 masks integers to the type width, because some
  JSON uses signed decimals. Accept both.
- **References.** wasm3 collapses references to null / non-null. It
  recognizes other converters' null spellings (`refnull`, `nullref`,
  `nullfuncref`, `nullexternref`, `nullexnref`) and a value-less `funcref`
  meaning any non-null. Its comments attribute these to the 3.0 JSON it
  downloads. wabt 1.0.42 emits none of them, so that JSON presumably came
  from another converter (*unverified*).
  - Supporting these spellings costs little and future-proofs the runner.
- **Trap texts.** wasm3 maps "uninitialized element 2" to "uninitialized
  element", and expects its own exhaustion and exception texts. Mapping texts
  to kinds (§3.4) is cleaner.
- **Validation tests.** wasm3 checks only that a module is rejected, and
  skips text modules. swashm can do better: check the category strictly.
- **Feature detection.** `--skip-features` must exactly match what the build
  reports. A build that silently loses a feature then fails instead of
  skipping.
  - Mirror this: the runner's `--level` and the engine's compiled-in
    features must agree, or the runner fails loudly.
- **Blacklist granularity.** Blacklist entries are `file:line module.wasm
  command(args)` patterns, so the rest of a file keeps running. If swashm
  needs overrides (§5.6), key them by `file:line`.
- **Known semantic traps from its blacklist:**
  - Multi-memory makes the 2.0 "multiple memories" and "zero byte expected"
    tests obsolete. binary.41 and .46 are still rejected, as invalid.
  - Tail calls need guaranteed frame reuse. wasm3 depends on `musttail` from
    the compiler; swashm's interpreter loop must not.
  - The C compiler's i64→f32 conversion is an ULP off on some targets
    (blacklisted: Win32 x86 under MSVC and Clang; ppc64le under Clang, where
    one instruction rounds twice). Use an exact integer rounding algorithm.
  - Imported tags must alias the exporter's tag, not create a fresh one.
  - Imported globals must refer to the exporter's global. wasm3 never links
    them, so a table initialized from one fills with null.
- **Logging.** wasm3 identifies tests as `source:line wasm func(args)`, has
  `--line N` to run one test, and writes a `spec-test.log`. The same
  ergonomics are worth copying.
- **wabt's spectest-interp** is a useful oracle for the JSON itself: if it
  disagrees with swashm, check it first (§5.5 lists its own gaps).

## 8. Minimal JSON parser requirements (no libc)

Observed input (wabt 1.0.42, both suites):

| property | value |
|---|---|
| largest file | 1,665,162 B (`simd_f32x4_pmin_pmax.json`) / 1,665,237 B |
| nesting depth | max 7: top object → `commands` → command → `action` → `args` → v128 object → lanes |
| strings | max decoded length 257 B. 47 escapes, all `\u00XX` with lowercase hex: 0x00–0x1F, plus `\u0022` for `"` and `\u005c` for `\`, all in `names.json` |
| raw bytes in strings | 2,311 non-ASCII UTF-8 bytes (only `names.json`); 0x7F raw |
| numbers | only `line` values (exactly one per command): non-negative integers ≤ 11,669 |
| literals | no `true`, `false` or `null` (null references are the string `"null"`) |
| whitespace | space and LF only |

Requirements:

- **Whole-file, arena-based.** Read the file through the platform layer into
  the arena. Build a small tree (object members as a linked list of key and
  value) or use a pull lexer. Either is about 200–300 lines.
  - Unescaped strings point into the buffer.
  - Escaped strings decode into the arena.
- **Counted strings throughout.** Decoded names contain NUL.
- **Accept all of RFC 8259**, not just what wabt emits, so other converters
  work:
  - Escapes: `\" \\ \/ \b \f \n \r \t \uXXXX`.
  - Surrogate pairs combine into one 4-byte UTF-8 sequence.
  - Lone surrogates are an error: a Wasm name cannot contain one.
  - Raw control bytes below 0x20 inside strings are an error.
  - Raw UTF-8 passes through. Validate it, or leave validation to name
    comparison.
- **Numbers:** integers, optionally negative, with an overflow check. Reject
  or ignore fractions and exponents; none occur.
  - Wasm values are strings and are parsed separately, by type:
    1. Decimal to u64, with overflow detection.
    2. Optional leading `-`, wrapped to the width.
    3. Range check against the lane or scalar width.
    4. `nan:canonical` and `nan:arithmetic` only where a pattern is allowed.
- **Robustness:**
  - A hard depth limit, e.g. 64, and an error beyond it.
  - Every length bounds-checked.
  - Truncated input is an error, not a crash.
  - Duplicate keys: first wins, or error; wabt never emits them.
  - The parser and runner are fuzzable and should be fuzzed lightly.
- **Forward compatibility:**
  - Ignore unknown keys.
  - Unknown command types are skipped with a warning.
  - Unknown value types make that command a skip.
  - Support the top-level `swashm_skip` key (§6.3).
- **No libc:** use `__builtin_memcpy` / `__builtin_memcmp` as needed. Only
  the runner's platform layer touches files and stdout.

## 9. Open questions and risks for the architects

1. **Feature level.** Does the engine get a 2.0/3.0 (or per-feature) mask?
   §5.6 needs either the mask or a 29-entry override list. The mask also
   fits the "open to 3.0" goal.
2. **Category strictness.** Should malformed and invalid be checked
   strictly? This is recommended, and it is what the reference does.
   Message text could be checked as a prefix for decode and validation, or
   only as trap kinds.
3. **Exception handling and GC coverage.** wabt cannot convert
   `exceptions/try_table.wast`, `exceptions/tag.wast`, `ref_null.wast` or the
   `type-*` files.
   - Option A: `wasm-tools json-from-wast` (format compatibility
     *unverified*; wasm3's comments suggest signed integers and extra
     reference spellings).
   - Option B: the reference interpreter's `wasm -d x.wast -o x.bin.wast`.
     This needs OCaml, plus a script-level S-expression and float-literal
     parser in the runner.
   - Option C: hand-converted excerpts.
4. **Memory growth inside arenas.** The suite needs about 53 MB from one
   memory (804 pages), and hundreds of live instances per file. Decide
   between reserve-and-commit, reallocation within the arena, and a
   separate allocator for linear memories. Grow must return −1 at a
   configured limit, not abort.
5. **Stack limit units.** Use bytes or value slots, not frames.
   `skip-stack-guard-page` needs about 8.4 KB per frame. Legitimate depth
   is about 205 frames. Tail calls need guaranteed frame reuse to 10^6.
6. **Fuel semantics in tests.** Choose the per-action default, and whether
   bulk operations cost per byte (`memory_copy` has 4,320
   `assert_return`s). Fuel-out must never satisfy `assert_exhaustion`.
7. **Failed-instance lifetime.** `linking.wast` keeps calling functions of
   instances whose instantiation trapped. Confirm that the store and arena
   design never rolls back on instantiation failure.
8. **funcref `"0"` and externref `"0"`.** The runner must special-case
   wabt's encoding. A future converter may differ, so the runner needs a
   small compatibility layer.
9. **i686 and x87.** Floats must cross every non-inlined boundary as bits;
   this affects the public C API too. The public value type should hold f32
   and f64 as 32- and 64-bit integers.
10. **Hosts without wabt.** Windows and CI images without wabt need the
    pre-converted JSON option (§6.5) to run spec tests at all.
11. **Which 3.0 tag.** wg-3.0 converts better than the newer `ref/testsuite`
    (23 versus 29 failures). Pin wg-3.0 until GC is in scope.


## Appendix A: per-file census, 2.0 suite

Columns:

- **cmds:** total commands.
- **run:** commands a binary-only runner executes (excluding text modules
  and `register`).
- **skip:** text modules.
- **mod:** `module` commands.
- **ret / trap / inv / mal / link / inst / exh / act / reg:**
  `assert_return`, `assert_trap`, binary `assert_invalid`, binary
  `assert_malformed`, `assert_unlinkable`, `assert_uninstantiable`,
  `assert_exhaustion`, bare `action`, and `register`.
- **flags:**
  - `M`: module-qualified actions.
  - `N`: named modules.
  - `get`: global reads.
  - `multi`: multi-value results.
  - `nan`: NaN patterns.
  - `v128`: vector values.
  - `ext` / `fref`: externref / funcref values.

The simd files live in `simd/`.

| file | cmds | run | skip | mod | ret | trap | inv | mal | link | inst | exh | act | reg | flags |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| address | 260 | 259 | 1 | 4 | 206 | 49 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |  |
| align | 162 | 116 | 46 | 25 | 47 | 1 | 38 | 5 | 0 | 0 | 0 | 0 | 0 |  |
| binary-leb128 | 91 | 91 | 0 | 33 | 0 | 0 | 0 | 58 | 0 | 0 | 0 | 0 | 0 |  |
| binary | 136 | 136 | 0 | 20 | 0 | 0 | 0 | 116 | 0 | 0 | 0 | 0 | 0 | N |
| block | 223 | 208 | 15 | 1 | 52 | 0 | 155 | 0 | 0 | 0 | 0 | 0 | 0 | multi |
| br | 97 | 97 | 0 | 1 | 76 | 0 | 20 | 0 | 0 | 0 | 0 | 0 | 0 | multi |
| br_if | 118 | 118 | 0 | 1 | 88 | 0 | 29 | 0 | 0 | 0 | 0 | 0 | 0 |  |
| br_table | 174 | 174 | 0 | 1 | 149 | 0 | 24 | 0 | 0 | 0 | 0 | 0 | 0 | ext |
| bulk | 117 | 117 | 0 | 13 | 48 | 18 | 0 | 0 | 0 | 0 | 0 | 38 | 0 |  |
| call | 91 | 91 | 0 | 1 | 69 | 1 | 18 | 0 | 0 | 0 | 2 | 0 | 0 | multi |
| call_indirect | 172 | 161 | 11 | 3 | 114 | 18 | 24 | 0 | 0 | 0 | 2 | 0 | 0 | multi |
| comments | 8 | 8 | 0 | 5 | 3 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |  |
| const | 778 | 702 | 76 | 402 | 300 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |  |
| conversions | 619 | 619 | 0 | 1 | 526 | 67 | 25 | 0 | 0 | 0 | 0 | 0 | 0 | nan |
| custom | 11 | 11 | 0 | 3 | 0 | 0 | 0 | 8 | 0 | 0 | 0 | 0 | 0 |  |
| data | 61 | 61 | 0 | 25 | 0 | 0 | 22 | 0 | 0 | 14 | 0 | 0 | 0 |  |
| elem | 98 | 95 | 0 | 31 | 23 | 3 | 26 | 0 | 0 | 12 | 0 | 0 | 3 | M N ext |
| endianness | 69 | 69 | 0 | 1 | 68 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |  |
| exports | 96 | 96 | 0 | 56 | 9 | 0 | 31 | 0 | 0 | 0 | 0 | 0 | 0 | M N get |
| f32 | 2514 | 2512 | 2 | 1 | 2500 | 0 | 11 | 0 | 0 | 0 | 0 | 0 | 0 | nan |
| f32_bitwise | 364 | 364 | 0 | 1 | 360 | 0 | 3 | 0 | 0 | 0 | 0 | 0 | 0 |  |
| f32_cmp | 2407 | 2407 | 0 | 1 | 2400 | 0 | 6 | 0 | 0 | 0 | 0 | 0 | 0 |  |
| f64 | 2514 | 2512 | 2 | 1 | 2500 | 0 | 11 | 0 | 0 | 0 | 0 | 0 | 0 | nan |
| f64_bitwise | 364 | 364 | 0 | 1 | 360 | 0 | 3 | 0 | 0 | 0 | 0 | 0 | 0 |  |
| f64_cmp | 2407 | 2407 | 0 | 1 | 2400 | 0 | 6 | 0 | 0 | 0 | 0 | 0 | 0 |  |
| fac | 8 | 8 | 0 | 1 | 6 | 0 | 0 | 0 | 0 | 0 | 1 | 0 | 0 |  |
| float_exprs | 927 | 927 | 0 | 98 | 819 | 0 | 0 | 0 | 0 | 0 | 0 | 10 | 0 | nan |
| float_literals | 179 | 101 | 78 | 2 | 99 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |  |
| float_memory | 90 | 90 | 0 | 6 | 60 | 0 | 0 | 0 | 0 | 0 | 0 | 24 | 0 |  |
| float_misc | 471 | 471 | 0 | 1 | 470 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | nan |
| forward | 5 | 5 | 0 | 1 | 4 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |  |
| func | 172 | 149 | 23 | 4 | 96 | 0 | 49 | 0 | 0 | 0 | 0 | 0 | 0 | multi |
| func_ptrs | 36 | 36 | 0 | 3 | 19 | 6 | 7 | 0 | 0 | 0 | 0 | 1 | 0 |  |
| global | 110 | 107 | 3 | 5 | 57 | 1 | 40 | 4 | 0 | 0 | 0 | 0 | 0 | ext |
| i32 | 460 | 458 | 2 | 1 | 364 | 10 | 83 | 0 | 0 | 0 | 0 | 0 | 0 |  |
| i64 | 416 | 414 | 2 | 1 | 374 | 10 | 29 | 0 | 0 | 0 | 0 | 0 | 0 |  |
| if | 241 | 217 | 24 | 1 | 123 | 1 | 92 | 0 | 0 | 0 | 0 | 0 | 0 | multi |
| imports | 178 | 160 | 16 | 51 | 26 | 8 | 4 | 0 | 71 | 0 | 0 | 0 | 2 |  |
| inline-module | 1 | 1 | 0 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |  |
| int_exprs | 108 | 108 | 0 | 19 | 75 | 14 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |  |
| int_literals | 51 | 31 | 20 | 1 | 30 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |  |
| labels | 29 | 29 | 0 | 1 | 25 | 0 | 3 | 0 | 0 | 0 | 0 | 0 | 0 |  |
| left-to-right | 96 | 96 | 0 | 1 | 95 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |  |
| linking | 132 | 123 | 0 | 21 | 65 | 18 | 0 | 0 | 12 | 7 | 0 | 0 | 9 | M N get |
| load | 97 | 84 | 13 | 1 | 37 | 0 | 46 | 0 | 0 | 0 | 0 | 0 | 0 |  |
| local_get | 36 | 36 | 0 | 1 | 19 | 0 | 16 | 0 | 0 | 0 | 0 | 0 | 0 |  |
| local_set | 53 | 53 | 0 | 1 | 19 | 0 | 33 | 0 | 0 | 0 | 0 | 0 | 0 |  |
| local_tee | 97 | 97 | 0 | 1 | 55 | 0 | 41 | 0 | 0 | 0 | 0 | 0 | 0 |  |
| loop | 120 | 105 | 15 | 1 | 77 | 0 | 27 | 0 | 0 | 0 | 0 | 0 | 0 | multi |
| memory | 88 | 82 | 6 | 11 | 53 | 0 | 18 | 0 | 0 | 0 | 0 | 0 | 0 |  |
| memory_copy | 4450 | 4450 | 0 | 33 | 4320 | 18 | 64 | 0 | 0 | 0 | 0 | 15 | 0 |  |
| memory_fill | 100 | 100 | 0 | 11 | 14 | 6 | 64 | 0 | 0 | 0 | 0 | 5 | 0 |  |
| memory_grow | 104 | 102 | 0 | 8 | 80 | 7 | 7 | 0 | 0 | 0 | 0 | 0 | 2 | M N |
| memory_init | 240 | 240 | 0 | 24 | 126 | 14 | 67 | 0 | 0 | 0 | 0 | 9 | 0 |  |
| memory_redundancy | 8 | 8 | 0 | 1 | 4 | 0 | 0 | 0 | 0 | 0 | 0 | 3 | 0 |  |
| memory_size | 42 | 42 | 0 | 4 | 36 | 0 | 2 | 0 | 0 | 0 | 0 | 0 | 0 |  |
| memory_trap | 182 | 182 | 0 | 2 | 10 | 170 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |  |
| names | 486 | 486 | 0 | 4 | 482 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |  |
| nop | 88 | 88 | 0 | 1 | 83 | 0 | 4 | 0 | 0 | 0 | 0 | 0 | 0 |  |
| obsolete-keywords | 11 | 0 | 11 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |  |
| ref_func | 17 | 16 | 0 | 3 | 8 | 0 | 3 | 0 | 0 | 0 | 0 | 2 | 1 |  |
| ref_is_null | 16 | 16 | 0 | 1 | 11 | 0 | 2 | 0 | 0 | 0 | 0 | 2 | 0 | ext fref |
| ref_null | 3 | 3 | 0 | 1 | 2 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | ext fref |
| return | 84 | 84 | 0 | 1 | 63 | 0 | 20 | 0 | 0 | 0 | 0 | 0 | 0 |  |
| select | 148 | 148 | 0 | 2 | 116 | 2 | 28 | 0 | 0 | 0 | 0 | 0 | 0 | ext fref |
| simd_address | 49 | 45 | 4 | 3 | 36 | 6 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | v128 |
| simd_align | 100 | 66 | 34 | 46 | 8 | 0 | 12 | 0 | 0 | 0 | 0 | 0 | 0 | v128 |
| simd_bit_shift | 252 | 237 | 15 | 2 | 211 | 0 | 24 | 0 | 0 | 0 | 0 | 0 | 0 | v128 |
| simd_bitwise | 169 | 169 | 0 | 2 | 139 | 0 | 28 | 0 | 0 | 0 | 0 | 0 | 0 | v128 |
| simd_boolean | 277 | 273 | 4 | 2 | 259 | 0 | 12 | 0 | 0 | 0 | 0 | 0 | 0 | v128 |
| simd_const | 757 | 577 | 180 | 312 | 265 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | v128 |
| simd_conversions | 282 | 252 | 30 | 2 | 232 | 0 | 18 | 0 | 0 | 0 | 0 | 0 | 0 | nan v128 |
| simd_f32x4 | 790 | 782 | 8 | 2 | 772 | 0 | 8 | 0 | 0 | 0 | 0 | 0 | 0 | nan v128 |
| simd_f32x4_arith | 1822 | 1822 | 0 | 3 | 1803 | 0 | 16 | 0 | 0 | 0 | 0 | 0 | 0 | nan v128 |
| simd_f32x4_cmp | 2607 | 2601 | 6 | 2 | 2581 | 0 | 18 | 0 | 0 | 0 | 0 | 0 | 0 | v128 |
| simd_f32x4_pmin_pmax | 3887 | 3879 | 8 | 1 | 3872 | 0 | 6 | 0 | 0 | 0 | 0 | 0 | 0 | v128 |
| simd_f32x4_rounding | 201 | 185 | 16 | 1 | 176 | 0 | 8 | 0 | 0 | 0 | 0 | 0 | 0 | nan v128 |
| simd_f64x2 | 803 | 803 | 0 | 2 | 793 | 0 | 8 | 0 | 0 | 0 | 0 | 0 | 0 | nan v128 |
| simd_f64x2_arith | 1825 | 1825 | 0 | 3 | 1806 | 0 | 16 | 0 | 0 | 0 | 0 | 0 | 0 | nan v128 |
| simd_f64x2_cmp | 2685 | 2679 | 6 | 2 | 2659 | 0 | 18 | 0 | 0 | 0 | 0 | 0 | 0 | v128 |
| simd_f64x2_pmin_pmax | 3887 | 3879 | 8 | 1 | 3872 | 0 | 6 | 0 | 0 | 0 | 0 | 0 | 0 | v128 |
| simd_f64x2_rounding | 201 | 185 | 16 | 1 | 176 | 0 | 8 | 0 | 0 | 0 | 0 | 0 | 0 | nan v128 |
| simd_i16x8_arith | 194 | 194 | 0 | 2 | 181 | 0 | 11 | 0 | 0 | 0 | 0 | 0 | 0 | v128 |
| simd_i16x8_arith2 | 172 | 170 | 2 | 2 | 151 | 0 | 17 | 0 | 0 | 0 | 0 | 0 | 0 | v128 |
| simd_i16x8_cmp | 465 | 465 | 0 | 2 | 433 | 0 | 30 | 0 | 0 | 0 | 0 | 0 | 0 | v128 |
| simd_i16x8_extadd_pairwise_i8x16 | 21 | 21 | 0 | 1 | 16 | 0 | 4 | 0 | 0 | 0 | 0 | 0 | 0 | v128 |
| simd_i16x8_extmul_i8x16 | 117 | 117 | 0 | 1 | 104 | 0 | 12 | 0 | 0 | 0 | 0 | 0 | 0 | v128 |
| simd_i16x8_q15mulr_sat_s | 30 | 30 | 0 | 1 | 26 | 0 | 3 | 0 | 0 | 0 | 0 | 0 | 0 | v128 |
| simd_i16x8_sat_arith | 222 | 218 | 4 | 2 | 204 | 0 | 12 | 0 | 0 | 0 | 0 | 0 | 0 | v128 |
| simd_i32x4_arith | 194 | 194 | 0 | 2 | 181 | 0 | 11 | 0 | 0 | 0 | 0 | 0 | 0 | v128 |
| simd_i32x4_arith2 | 149 | 137 | 12 | 2 | 121 | 0 | 14 | 0 | 0 | 0 | 0 | 0 | 0 | v128 |
| simd_i32x4_cmp | 475 | 465 | 10 | 2 | 433 | 0 | 30 | 0 | 0 | 0 | 0 | 0 | 0 | v128 |
| simd_i32x4_dot_i16x8 | 32 | 32 | 0 | 1 | 28 | 0 | 3 | 0 | 0 | 0 | 0 | 0 | 0 | v128 |
| simd_i32x4_extadd_pairwise_i16x8 | 21 | 21 | 0 | 1 | 16 | 0 | 4 | 0 | 0 | 0 | 0 | 0 | 0 | v128 |
| simd_i32x4_extmul_i16x8 | 117 | 117 | 0 | 1 | 104 | 0 | 12 | 0 | 0 | 0 | 0 | 0 | 0 | v128 |
| simd_i32x4_trunc_sat_f32x4 | 107 | 107 | 0 | 1 | 102 | 0 | 4 | 0 | 0 | 0 | 0 | 0 | 0 | v128 |
| simd_i32x4_trunc_sat_f64x2 | 107 | 107 | 0 | 1 | 102 | 0 | 4 | 0 | 0 | 0 | 0 | 0 | 0 | v128 |
| simd_i64x2_arith | 200 | 200 | 0 | 2 | 187 | 0 | 11 | 0 | 0 | 0 | 0 | 0 | 0 | v128 |
| simd_i64x2_arith2 | 25 | 25 | 0 | 2 | 21 | 0 | 2 | 0 | 0 | 0 | 0 | 0 | 0 | v128 |
| simd_i64x2_cmp | 113 | 113 | 0 | 1 | 102 | 0 | 10 | 0 | 0 | 0 | 0 | 0 | 0 | v128 |
| simd_i64x2_extmul_i32x4 | 117 | 117 | 0 | 1 | 104 | 0 | 12 | 0 | 0 | 0 | 0 | 0 | 0 | v128 |
| simd_i8x16_arith | 131 | 131 | 0 | 2 | 121 | 0 | 8 | 0 | 0 | 0 | 0 | 0 | 0 | v128 |
| simd_i8x16_arith2 | 211 | 205 | 6 | 2 | 184 | 0 | 19 | 0 | 0 | 0 | 0 | 0 | 0 | v128 |
| simd_i8x16_cmp | 445 | 445 | 0 | 2 | 413 | 0 | 30 | 0 | 0 | 0 | 0 | 0 | 0 | v128 |
| simd_i8x16_sat_arith | 214 | 202 | 12 | 2 | 188 | 0 | 12 | 0 | 0 | 0 | 0 | 0 | 0 | v128 |
| simd_int_to_int_extend | 253 | 253 | 0 | 1 | 228 | 0 | 24 | 0 | 0 | 0 | 0 | 0 | 0 | v128 |
| simd_lane | 475 | 369 | 106 | 12 | 274 | 0 | 83 | 0 | 0 | 0 | 0 | 0 | 0 | v128 |
| simd_linking | 3 | 2 | 0 | 2 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 1 |  |
| simd_load | 39 | 36 | 3 | 14 | 17 | 0 | 5 | 0 | 0 | 0 | 0 | 0 | 0 | v128 |
| simd_load16_lane | 36 | 36 | 0 | 1 | 32 | 0 | 3 | 0 | 0 | 0 | 0 | 0 | 0 | v128 |
| simd_load32_lane | 24 | 24 | 0 | 1 | 20 | 0 | 3 | 0 | 0 | 0 | 0 | 0 | 0 | v128 |
| simd_load64_lane | 16 | 16 | 0 | 1 | 12 | 0 | 3 | 0 | 0 | 0 | 0 | 0 | 0 | v128 |
| simd_load8_lane | 52 | 52 | 0 | 1 | 48 | 0 | 3 | 0 | 0 | 0 | 0 | 0 | 0 | v128 |
| simd_load_extend | 104 | 98 | 6 | 2 | 72 | 12 | 12 | 0 | 0 | 0 | 0 | 0 | 0 | v128 |
| simd_load_splat | 126 | 122 | 4 | 2 | 80 | 32 | 8 | 0 | 0 | 0 | 0 | 0 | 0 | v128 |
| simd_load_zero | 39 | 33 | 6 | 2 | 23 | 4 | 4 | 0 | 0 | 0 | 0 | 0 | 0 | v128 |
| simd_select | 7 | 7 | 0 | 1 | 6 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | v128 |
| simd_splat | 185 | 184 | 1 | 4 | 158 | 0 | 22 | 0 | 0 | 0 | 0 | 0 | 0 | v128 |
| simd_store | 28 | 25 | 3 | 2 | 17 | 0 | 6 | 0 | 0 | 0 | 0 | 0 | 0 | v128 |
| simd_store16_lane | 36 | 36 | 0 | 1 | 32 | 0 | 3 | 0 | 0 | 0 | 0 | 0 | 0 | v128 |
| simd_store32_lane | 24 | 24 | 0 | 1 | 20 | 0 | 3 | 0 | 0 | 0 | 0 | 0 | 0 | v128 |
| simd_store64_lane | 16 | 16 | 0 | 1 | 12 | 0 | 3 | 0 | 0 | 0 | 0 | 0 | 0 | v128 |
| simd_store8_lane | 52 | 52 | 0 | 1 | 48 | 0 | 3 | 0 | 0 | 0 | 0 | 0 | 0 | v128 |
| skip-stack-guard-page | 11 | 11 | 0 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 10 | 0 | 0 |  |
| stack | 7 | 7 | 0 | 2 | 5 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |  |
| start | 20 | 19 | 1 | 5 | 6 | 0 | 3 | 0 | 0 | 1 | 0 | 4 | 0 |  |
| store | 68 | 61 | 7 | 1 | 9 | 0 | 51 | 0 | 0 | 0 | 0 | 0 | 0 |  |
| switch | 28 | 28 | 0 | 1 | 26 | 0 | 1 | 0 | 0 | 0 | 0 | 0 | 0 |  |
| table-sub | 2 | 2 | 0 | 0 | 0 | 0 | 2 | 0 | 0 | 0 | 0 | 0 | 0 |  |
| table | 19 | 13 | 6 | 9 | 0 | 0 | 4 | 0 | 0 | 0 | 0 | 0 | 0 |  |
| table_copy | 1728 | 1727 | 0 | 52 | 443 | 1206 | 0 | 0 | 0 | 0 | 0 | 26 | 1 |  |
| table_fill | 45 | 45 | 0 | 1 | 32 | 3 | 9 | 0 | 0 | 0 | 0 | 0 | 0 | ext |
| table_get | 16 | 16 | 0 | 1 | 5 | 4 | 5 | 0 | 0 | 0 | 0 | 1 | 0 | ext fref |
| table_grow | 58 | 56 | 0 | 8 | 35 | 6 | 7 | 0 | 0 | 0 | 0 | 0 | 2 | M N ext fref |
| table_init | 780 | 779 | 0 | 35 | 80 | 582 | 67 | 0 | 0 | 0 | 0 | 15 | 1 |  |
| table_set | 26 | 26 | 0 | 1 | 10 | 8 | 7 | 0 | 0 | 0 | 0 | 0 | 0 | ext fref |
| table_size | 39 | 39 | 0 | 1 | 36 | 0 | 2 | 0 | 0 | 0 | 0 | 0 | 0 |  |
| token | 58 | 35 | 23 | 35 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |  |
| traps | 36 | 36 | 0 | 4 | 0 | 32 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |  |
| type | 3 | 1 | 2 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |  |
| unreachable | 64 | 64 | 0 | 1 | 5 | 58 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |  |
| unreached-invalid | 118 | 118 | 0 | 0 | 0 | 0 | 118 | 0 | 0 | 0 | 0 | 0 | 0 |  |
| unreached-valid | 7 | 7 | 0 | 2 | 0 | 5 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |  |
| unwind | 50 | 50 | 0 | 1 | 41 | 8 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |  |
| utf8-custom-section-id | 176 | 176 | 0 | 0 | 0 | 0 | 0 | 176 | 0 | 0 | 0 | 0 | 0 |  |
| utf8-import-field | 176 | 176 | 0 | 0 | 0 | 0 | 0 | 176 | 0 | 0 | 0 | 0 | 0 |  |
| utf8-import-module | 176 | 176 | 0 | 0 | 0 | 0 | 0 | 176 | 0 | 0 | 0 | 0 | 0 |  |
| utf8-invalid-encoding | 176 | 0 | 176 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |  |
| **total** | 54006 | 52893 | 1091 | 1599 | 45734 | 2408 | 2146 | 719 | 83 | 34 | 15 | 155 | 22 | |

## Appendix B: the 3.0 suite against 2.0

Every 3.0 file that is new, changed in command counts, unconvertible, or
in a 3.0-only directory.

- **vs 2.0:** compares with the 2.0 file of the same path. `bulk-memory/X`
  is compared with 2.0's top-level `X`.
- **needs:** the features beyond 2.0 that the file exercises. This comes
  from a keyword scan of each file, with false positives removed by hand.
- **notable commands:** `qualified` means module-qualified actions.

| file | vs 2.0 | cmds | run | skip | needs (beyond 2.0) | notable commands |
|---|---|---|---|---|---|---|
| align.wast | changed (2.0: 162/116) | 165 | 119 | 46 | multi-memory memarg |  |
| annotations.wast | no JSON | - | - | - | annotations (text syntax only) | |
| binary.wast | changed (2.0: 136/136) | 127 | 127 | 0 | 3.0 binary changes |  |
| br_if.wast | changed (2.0: 118/118) | 119 | 119 | 0 | typed refs (1 assert_invalid) |  |
| br_on_non_null.wast | new | 12 | 12 | 0 | typed refs |  |
| br_on_null.wast | new | 10 | 10 | 0 | typed refs |  |
| br_table.wast | changed (2.0: 174/174) | 186 | 186 | 0 | typed refs |  |
| call_ref.wast | new | 35 | 35 | 0 | typed refs |  |
| data.wast | changed (2.0: 61/61) | 65 | 65 | 0 | extended const, global.get of own globals | uninstantiable |
| elem.wast | changed (2.0: 98/95) | 151 | 148 | 0 | typed refs, extended const | qualified register uninstantiable |
| exports.wast | changed (2.0: 96/96) | 97 | 97 | 0 | exceptions (tag export, 1 assert_invalid) | qualified |
| func.wast | changed (2.0: 172/149) | 175 | 152 | 23 | typed refs (non-defaultable locals) |  |
| global.wast | changed (2.0: 110/107) | 124 | 120 | 3 | extended const, global.get of own globals | register |
| id.wast | new | 7 | 1 | 6 | text identifiers (mostly text) |  |
| imports.wast | changed (2.0: 178/160) | 218 | 196 | 16 | exceptions (tags), more limit-matching cases | register unlinkable |
| instance.wast | new | 23 | 20 | 0 | module definition/instance, tags, multi-memory | definition instance register |
| linking.wast | changed (2.0: 132/123) | 163 | 154 | 0 | typed refs | qualified register uninstantiable unlinkable |
| local_init.wast | new | 10 | 10 | 0 | typed refs |  |
| local_tee.wast | changed (2.0: 97/97) | 98 | 98 | 0 | typed refs (1 assert_invalid) |  |
| memory.wast | changed (2.0: 88/82) | 90 | 87 | 3 | module definition (memory 65536) | definition |
| memory_grow.wast | changed (2.0: 104/102) | 106 | 104 | 0 | - | qualified register |
| ref.wast | new | 13 | 13 | 0 | typed refs |  |
| ref_as_non_null.wast | new | 7 | 7 | 0 | typed refs |  |
| ref_is_null.wast | changed (2.0: 16/16) | 22 | 22 | 0 | typed refs |  |
| ref_null.wast | no JSON | - | - | - | GC heap types, exnref | |
| return_call.wast | new | 47 | 47 | 0 | tail calls |  |
| return_call_indirect.wast | new | 79 | 68 | 11 | tail calls |  |
| return_call_ref.wast | new | 51 | 51 | 0 | tail calls, typed refs |  |
| select.wast | changed (2.0: 148/148) | 157 | 157 | 0 | typed refs |  |
| table.wast | changed (2.0: 19/13) | 46 | 39 | 6 | typed refs, table initializers | definition register |
| token.wast | changed (2.0: 58/35) | 61 | 35 | 26 | text only (mostly) |  |
| type-canon.wast | no JSON | - | - | - | GC rec types | |
| type-equivalence.wast | no JSON | - | - | - | GC rec types | |
| type-rec.wast | no JSON | - | - | - | GC rec types | |
| unreached-invalid.wast | changed (2.0: 118/118) | 121 | 121 | 0 | typed refs |  |
| unreached-valid.wast | changed (2.0: 7/7) | 13 | 13 | 0 | typed refs |  |
| bulk-memory/table-sub.wast | changed (2.0: 2/2) | 3 | 3 | 0 | typed refs |  |
| exceptions/tag.wast | no JSON | - | - | - | exceptions, GC rec types | |
| exceptions/throw.wast | new | 13 | 13 | 0 | exceptions | assert_exception |
| exceptions/throw_ref.wast | new | 15 | 15 | 0 | exceptions | assert_exception |
| exceptions/try_table.wast | no JSON | - | - | - | exceptions, typed refs, exnref, tail calls | |
| gc/array.wast | no JSON | - | - | - | GC | |
| gc/array_copy.wast | no JSON | - | - | - | GC | |
| gc/array_fill.wast | no JSON | - | - | - | GC | |
| gc/array_init_data.wast | no JSON | - | - | - | GC | |
| gc/array_init_elem.wast | no JSON | - | - | - | GC | |
| gc/array_new_data.wast | no JSON | - | - | - | GC | |
| gc/array_new_elem.wast | no JSON | - | - | - | GC | |
| gc/binary-gc.wast | new | 1 | 1 | 0 | GC |  |
| gc/br_on_cast.wast | no JSON | - | - | - | GC | |
| gc/br_on_cast_fail.wast | no JSON | - | - | - | GC | |
| gc/extern.wast | no JSON | - | - | - | GC | |
| gc/i31.wast | no JSON | - | - | - | GC | |
| gc/ref_cast.wast | no JSON | - | - | - | GC | |
| gc/ref_eq.wast | no JSON | - | - | - | GC | |
| gc/ref_test.wast | no JSON | - | - | - | GC | |
| gc/struct.wast | no JSON | - | - | - | GC | |
| gc/type-subtyping.wast | no JSON | - | - | - | GC | |
| memory64/address64.wast | new | 242 | 242 | 0 | memory64 |  |
| memory64/align64.wast | new | 157 | 111 | 46 | memory64 |  |
| memory64/binary_leb128_64.wast | new | 2 | 2 | 0 | memory64 |  |
| memory64/bulk64.wast | new | 70 | 70 | 0 | memory64 |  |
| memory64/call_indirect64.wast | new | 2 | 2 | 0 | memory64 |  |
| memory64/endianness64.wast | new | 69 | 69 | 0 | memory64 |  |
| memory64/float_memory64.wast | new | 90 | 90 | 0 | memory64 |  |
| memory64/load64.wast | new | 97 | 84 | 13 | memory64 |  |
| memory64/memory64-imports.wast | new | 78 | 70 | 0 | memory64 | register unlinkable |
| memory64/memory64.wast | new | 69 | 69 | 0 | memory64 | definition |
| memory64/memory_copy64.wast | new | 4450 | 4450 | 0 | memory64 |  |
| memory64/memory_fill64.wast | new | 100 | 100 | 0 | memory64 |  |
| memory64/memory_grow64.wast | new | 49 | 49 | 0 | memory64 |  |
| memory64/memory_init64.wast | new | 240 | 240 | 0 | memory64 |  |
| memory64/memory_redundancy64.wast | new | 8 | 8 | 0 | memory64 |  |
| memory64/memory_trap64.wast | new | 172 | 172 | 0 | memory64 |  |
| memory64/table64.wast | new | 14 | 14 | 0 | memory64 | definition |
| memory64/table_copy64.wast | new | 1728 | 1727 | 0 | memory64 | register |
| memory64/table_copy_mixed.wast | new | 4 | 4 | 0 | memory64 |  |
| memory64/table_fill64.wast | new | 80 | 80 | 0 | memory64 |  |
| memory64/table_get64.wast | new | 11 | 11 | 0 | memory64 |  |
| memory64/table_grow64.wast | new | 22 | 22 | 0 | memory64 |  |
| memory64/table_init64.wast | new | 876 | 875 | 0 | memory64 | register |
| memory64/table_set64.wast | new | 19 | 19 | 0 | memory64 |  |
| memory64/table_size64.wast | new | 37 | 37 | 0 | memory64 |  |
| multi-memory/address0.wast | new | 92 | 92 | 0 | multi-memory |  |
| multi-memory/address1.wast | new | 127 | 127 | 0 | multi-memory |  |
| multi-memory/align0.wast | new | 5 | 5 | 0 | multi-memory |  |
| multi-memory/binary0.wast | new | 7 | 7 | 0 | multi-memory |  |
| multi-memory/data0.wast | new | 7 | 7 | 0 | multi-memory |  |
| multi-memory/data1.wast | new | 14 | 14 | 0 | multi-memory | uninstantiable |
| multi-memory/data_drop0.wast | new | 11 | 11 | 0 | multi-memory |  |
| multi-memory/exports0.wast | new | 8 | 8 | 0 | multi-memory |  |
| multi-memory/float_exprs0.wast | new | 14 | 14 | 0 | multi-memory |  |
| multi-memory/float_exprs1.wast | new | 3 | 3 | 0 | multi-memory |  |
| multi-memory/float_memory0.wast | new | 30 | 30 | 0 | multi-memory |  |
| multi-memory/imports0.wast | new | 8 | 7 | 0 | multi-memory | register unlinkable |
| multi-memory/imports1.wast | new | 5 | 5 | 0 | multi-memory |  |
| multi-memory/imports2.wast | new | 20 | 19 | 0 | multi-memory | register unlinkable |
| multi-memory/imports3.wast | new | 10 | 9 | 0 | multi-memory | register unlinkable |
| multi-memory/imports4.wast | new | 16 | 13 | 0 | multi-memory | qualified register |
| multi-memory/linking0.wast | new | 6 | 5 | 0 | multi-memory | qualified register uninstantiable unlinkable |
| multi-memory/linking1.wast | new | 14 | 13 | 0 | multi-memory | qualified register uninstantiable |
| multi-memory/linking2.wast | new | 11 | 10 | 0 | multi-memory | qualified register |
| multi-memory/linking3.wast | new | 14 | 12 | 0 | multi-memory | qualified register uninstantiable unlinkable |
| multi-memory/load0.wast | new | 3 | 3 | 0 | multi-memory |  |
| multi-memory/load1.wast | new | 18 | 17 | 0 | multi-memory | qualified register |
| multi-memory/load2.wast | new | 38 | 38 | 0 | multi-memory |  |
| multi-memory/memory-multi.wast | new | 6 | 6 | 0 | multi-memory |  |
| multi-memory/memory_copy0.wast | new | 29 | 29 | 0 | multi-memory |  |
| multi-memory/memory_copy1.wast | new | 14 | 14 | 0 | multi-memory |  |
| multi-memory/memory_fill0.wast | new | 16 | 16 | 0 | multi-memory |  |
| multi-memory/memory_grow.wast | new | 51 | 50 | 0 | multi-memory | register |
| multi-memory/memory_init0.wast | new | 13 | 13 | 0 | multi-memory |  |
| multi-memory/memory_size0.wast | new | 8 | 8 | 0 | multi-memory |  |
| multi-memory/memory_size1.wast | new | 15 | 15 | 0 | multi-memory |  |
| multi-memory/memory_size2.wast | new | 21 | 21 | 0 | multi-memory |  |
| multi-memory/memory_size3.wast | new | 2 | 2 | 0 | multi-memory |  |
| multi-memory/memory_size_import.wast | new | 7 | 6 | 0 | multi-memory | register |
| multi-memory/memory_trap0.wast | new | 14 | 14 | 0 | multi-memory |  |
| multi-memory/memory_trap1.wast | new | 168 | 168 | 0 | multi-memory |  |
| multi-memory/start0.wast | new | 9 | 9 | 0 | multi-memory |  |
| multi-memory/store0.wast | new | 5 | 5 | 0 | multi-memory |  |
| multi-memory/store1.wast | new | 13 | 11 | 0 | multi-memory | qualified register |
| multi-memory/store2.wast | new | 25 | 24 | 0 | multi-memory | register |
| multi-memory/traps0.wast | new | 15 | 15 | 0 | multi-memory |  |
| relaxed-simd/i16x8_relaxed_q15mulr_s.wast | new | 3 | 3 | 0 | relaxed SIMD | either |
| relaxed-simd/i32x4_relaxed_trunc.wast | new | 1 | 1 | 0 | relaxed SIMD |  |
| relaxed-simd/i8x16_relaxed_swizzle.wast | new | 6 | 6 | 0 | relaxed SIMD | either |
| relaxed-simd/relaxed_dot_product.wast | new | 11 | 11 | 0 | relaxed SIMD | either |
| relaxed-simd/relaxed_laneselect.wast | new | 12 | 12 | 0 | relaxed SIMD | either |
| relaxed-simd/relaxed_madd_nmadd.wast | new | 19 | 19 | 0 | relaxed SIMD | either |
| relaxed-simd/relaxed_min_max.wast | new | 25 | 25 | 0 | relaxed SIMD | either |
| simd/simd_const.wast | changed (2.0: 757/577) | 758 | 577 | 181 | SIMD (2.0) |  |
| simd/simd_memory-multi.wast | new | 1 | 1 | 0 | SIMD, multi-memory |  |

Unchanged from 2.0 (same command counts, 125 files): address, binary-leb128, block, br, call, call_indirect, comments, const, conversions, custom, endianness, f32, f32_bitwise, f32_cmp, f64, f64_bitwise, f64_cmp, fac, float_exprs, float_literals, float_memory, float_misc, forward, func_ptrs, i32, i64, if, inline-module, int_exprs, int_literals, labels, left-to-right, load, local_get, local_set, loop, memory_redundancy, memory_size, memory_trap, names, nop, obsolete-keywords, ref_func, return, skip-stack-guard-page, stack, start, store, switch, table_get, table_grow, table_set, table_size, traps, type, unreachable, unwind, utf8-custom-section-id, utf8-import-field, utf8-import-module, utf8-invalid-encoding, bulk-memory/bulk, bulk-memory/memory_copy, bulk-memory/memory_fill, bulk-memory/memory_init, bulk-memory/table_copy, bulk-memory/table_fill, bulk-memory/table_init, simd/simd_address, simd/simd_align, simd/simd_bit_shift, simd/simd_bitwise, simd/simd_boolean, simd/simd_conversions, simd/simd_f32x4, simd/simd_f32x4_arith, simd/simd_f32x4_cmp, simd/simd_f32x4_pmin_pmax, simd/simd_f32x4_rounding, simd/simd_f64x2, simd/simd_f64x2_arith, simd/simd_f64x2_cmp, simd/simd_f64x2_pmin_pmax, simd/simd_f64x2_rounding, simd/simd_i16x8_arith, simd/simd_i16x8_arith2, simd/simd_i16x8_cmp, simd/simd_i16x8_extadd_pairwise_i8x16, simd/simd_i16x8_extmul_i8x16, simd/simd_i16x8_q15mulr_sat_s, simd/simd_i16x8_sat_arith, simd/simd_i32x4_arith, simd/simd_i32x4_arith2, simd/simd_i32x4_cmp, simd/simd_i32x4_dot_i16x8, simd/simd_i32x4_extadd_pairwise_i16x8, simd/simd_i32x4_extmul_i16x8, simd/simd_i32x4_trunc_sat_f32x4, simd/simd_i32x4_trunc_sat_f64x2, simd/simd_i64x2_arith, simd/simd_i64x2_arith2, simd/simd_i64x2_cmp, simd/simd_i64x2_extmul_i32x4, simd/simd_i8x16_arith, simd/simd_i8x16_arith2, simd/simd_i8x16_cmp, simd/simd_i8x16_sat_arith, simd/simd_int_to_int_extend, simd/simd_lane, simd/simd_linking, simd/simd_load, simd/simd_load16_lane, simd/simd_load32_lane, simd/simd_load64_lane, simd/simd_load8_lane, simd/simd_load_extend, simd/simd_load_splat, simd/simd_load_zero, simd/simd_select, simd/simd_splat, simd/simd_store, simd/simd_store16_lane, simd/simd_store32_lane, simd/simd_store64_lane, simd/simd_store8_lane.

## Appendix C: reproducing the numbers

The census scripts lived in a session scratchpad and are not kept. This is
the essential procedure.

```sh
# Convert, mirroring the tree (2.0 shown; for 3.0 add --enable-function-references)
src=ref/spec-2.0/test/core out=/tmp/spec2
(cd "$src" && find . -name '*.wast') | while read -r f; do
  mkdir -p "$out/$(dirname "$f")"
  wast2json "$src/$f" -o "$out/${f%.wast}.json" || echo "FAIL $f"
done

# Command census and text-module count
find "$out" -name '*.json' -exec jq -r '.commands[].type' {} + | sort | uniq -c
find "$out" -name '*.json' -exec jq -r \
  '.commands[] | select(.module_type == "text") | .type' {} + | sort | uniq -c

# Trap texts
find "$out" -name '*.json' -exec jq -r \
  '.commands[] | select(.type == "assert_trap") | .text' {} + | sort | uniq -c

# Oracle run (each JSON is run from its own directory)
find "$out" -name '*.json' | while read -r j; do
  (cd "$(dirname "$j")" && spectest-interp "$(basename "$j")")
done | grep -v ' 0/0 '
```

Lexical facts (§8) need a byte-level pass, because `jq` re-escapes strings.
Import facts came from `wasm-objdump -x` on every referenced `.wasm`.
