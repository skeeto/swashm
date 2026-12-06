# Wasm 2.0 binary decoding and validation: implementation digest

This digest is for a strict decoder and validator for Wasm 2.0. It covers what
to accept, what to reject, and the messages the conformance suite expects. It
has three parts:

1. Binary format, and every malformed condition the tests exercise.
2. Validation, and every `assert_invalid` category.
3. Deltas for Wasm 3.0, each heading marked **3.0 delta**.

The companion file `opcodes.tsv` has one row per instruction, with
immediates, stack types, traps and notes. Its conventions are in §4.

## 0. Sources, authority, terminology

All paths are relative to `ref/`.

| What | Where |
|---|---|
| 2.0 binary grammar | `spec-2.0/document/core/binary/{values,types,instructions,modules}.rst` |
| 2.0 validation | `spec-2.0/document/core/valid/{types,instructions,modules}.rst`, `appendix/algorithm.rst`, `appendix/implementation.rst` |
| 2.0 reference interpreter | `spec-2.0/interpreter/binary/{decode,utf8}.ml`, `valid/valid.ml`, `script/run.ml` |
| 2.0 tests | `spec-2.0/test/core/*.wast` |
| Instruction index (cross-check for opcodes.tsv) | `spec-{2.0,3.0}/document/core/appendix/index-instructions.py` |
| 3.0 sources | the same layout under `spec-3.0/`, plus the SpecTec sources in `spec-3.0/specification/wasm-3.0/*.spectec` |

The 3.0 document is generated from SpecTec through `$${grammar: ...}` splices,
so its rst prose is thin. For 3.0 I relied mostly on the interpreter, the
SpecTec sources and the tests.

Test counts come from converting each .wast file with wast2json and tallying
the messages. I also scanned the .wast files directly. Both methods agree.

**Authority.** In 2.0 the prose, the reference interpreter ("ref-interp") and
the tests agree almost everywhere.
- Where they differ, the difference is flagged inline as a *ref-interp quirk*.
- Follow the prose for what to accept, and the tests for message wording.
- In 3.0, trust the interpreter and the tests over the SpecTec snapshot, which
  has typos (§3.14).

**Message matching.** `script/run.ml` `assert_message` accepts an error when
the actual message *starts with* the expected text. So many tests expect only
a prefix:
- "unexpected end" matches the decoder's single end-of-input message,
  "unexpected end of section or function".
- "illegal opcode" matches "illegal opcode fc 12".
- "unknown memory" matches "unknown memory 0".

An implementation does not have to produce these strings. A runner only needs
the outcome class: malformed, invalid, unlinkable, trap or exhaustion. Still,
two things make it cheap to check results against the suite:
- an error *kind* that keeps malformed separate from invalid, and
- a table of message strings that match the reference ones by prefix.

**Malformed vs invalid.**
- *Malformed* means decoding fails (`assert_malformed`).
- *Invalid* means the module decodes but fails validation (`assert_invalid`).

The ref-interp decodes the whole binary before it validates anything. So a
module that is both malformed and invalid is reported as malformed. §2.10
covers how a single-pass design keeps that classification.

**Which tests apply to a binary-only engine.**
- `assert_malformed` on `(module quote ...)` and on text modules tests the
  text parser. wast2json emits those as `.wat` files with `module_type: text`.
  Skip them.
- All `assert_invalid` modules apply, because wast2json encodes them to
  binary.
- Skip `simd_*.wast` until SIMD exists.

---

# Part 1. Binary format

## 1.1 Reading discipline

**Bounded readers.**
- Use a reader over `[beg, end)`, and give each of these its own sub-reader:
  - each section;
  - each code entry;
  - the payload of each custom section.
- Reading past the end of a sub-reader is malformed ("unexpected end ...").
- Bytes left over when a sub-reader is done are malformed ("section size
  mismatch").

*Ref-interp quirk.* The ref-interp reads from one stream that spans the whole
module. It compares a section's declared size with what it consumed only
after decoding the section. So when a section overruns, the error it reports
is whatever the misread bytes produce. An example from `binary.wast`:
1. The last function lacks its `end`.
2. The decoder takes the next section's id byte `0x0b` as that `end`.
3. It then reports "section size mismatch".

Both designs call the module malformed; only the message differs.

**Vector counts.** Before allocating for a `vec`, require that the count is at
most the number of bytes left in the current sub-reader.
- Every vector element encodes in at least one byte, so this never rejects a
  valid module.
- This is the main defense against a tiny module that declares huge counts
  and exhausts the arena.
- The ref-interp's check (`len32`) is weaker: the count must not exceed the
  bytes left *in the whole module*, otherwise "length out of bounds".
- The one place where a count expands beyond its encoding is compressed
  locals (§1.9).

**Byte order.** Everything is little-endian, with no alignment or padding
between fields.

## 1.2 Integers: LEB128 (`binary/values.rst` §Integers)

An N-bit integer takes at most ceil(N/7) bytes. Non-minimal (padded)
encodings are valid as long as they fit in that many bytes. For example,
`80 00` is 0, `83 00` is 3, and `FE FF 7F` is -2 as an s16. The suite tests
padded encodings in every position.

| Type | Max bytes | Constraint on the byte at max length | Used for (2.0) |
|---|---|---|---|
| u32 | 5 | continuation bit clear and value < 0x10 | counts, sizes, all indices, align, offset, limits, prefix sub-opcodes, element/data flags |
| u64 | 10 | 0x00 or 0x01 | nothing in 2.0 (3.0: limits, memarg offset) |
| s32 | 5 | 0x00–0x07 or 0x78–0x7F (the unused bits must equal the sign bit) | `i32.const` |
| s33 | 5 | 0x00–0x0F or 0x70–0x7F | block type index |
| s64 | 10 | 0x00 or 0x7F | `i64.const` |

**Error rules.**
- A continuation bit on the byte at max length is malformed: "integer
  representation too long".
- Unused high bits that are not zero (unsigned) or not a copy of the sign bit
  (signed) are malformed: "integer too large".
- ref-interp: in `uN`/`sN` in `decode.ml`, the "too large" check runs on the
  last byte before the continuation check. So `90` as the 5th byte of a u32
  reports "too large", and `80` reports "too long". Only the message differs.

**Type bytes.** The ref-interp reads type codes (`7F`, `70`, `60`, ...) as
1-byte signed LEB (`s7`).
- A padded type byte is therefore "integer representation too long". The
  `binary-leb128.wast` case is a functype encoded as `e0 7f`.
- A strict decoder can simply read one byte and match it.

**Tests** (`binary-leb128.wast`, plus `binary.wast` and `custom.wast`).
- Valid padded encodings appear in:
  - memory limits, data memidx, elem tableidx;
  - custom section size and name length;
  - param and result counts;
  - import names and type index, function type index;
  - export name and index;
  - code count;
  - `i32.const` and `i64.const`;
  - the FC sub-opcode (2 to 5 bytes);
  - data and elem flags `80 00` and `82 00`.
- "too long" (one byte too many) appears in:
  - a 6-byte `i32.const` and an 11-byte `i64.const`;
  - a 6-byte align;
  - a 10-byte offset (offset is u32 in 2.0);
  - a 6-byte FC sub-opcode.
- "too large" appears in:
  - a u32 5th byte of `10`, `40` or `70`;
  - s32 tails `70`, `0f`, `1f` and `4f`;
  - s64 10th bytes `7e`, `01`, `02` and `41`.

## 1.3 Floats

`f32` and `f64` are 4 or 8 raw IEEE 754 bytes, little-endian, not LEB. Every
bit pattern is valid. `t.const` must preserve NaN payloads exactly.

## 1.4 Names: UTF-8 (`binary/values.rst` §Names, `interpreter/binary/utf8.ml`)

A `name` is `vec(byte)` that must be well-formed UTF-8. Otherwise it is
malformed: "malformed UTF-8 encoding".

| Lead byte | Length | Valid code point range | Notes |
|---|---|---|---|
| 00–7F | 1 | U+0000–U+007F | NUL is allowed |
| 80–BF | — | — | a bare continuation byte is an error |
| C0–DF | 2 | ≥ U+0080 | so C0 and C1 are always overlong |
| E0–EF | 3 | ≥ U+0800, excluding D800–DFFF | surrogates are rejected |
| F0–F7 | 4 | U+10000–U+10FFFF | F4 90+ and F5–F7 exceed the range |
| F8–FF | — | — | an error |

- Every continuation byte must be `10xxxxxx`.
- The BOM `EF BB BF` is an ordinary valid character.
- Names are compared as raw bytes, for export uniqueness and import matching.
  There is no normalization.

**Tests.** `utf8-custom-section-id.wast`, `utf8-import-field.wast` and
`utf8-import-module.wast` have 176 cases each, all "malformed UTF-8
encoding". They cover:
- bare continuation bytes `80 8f 90 9f a0 bf`;
- truncated 2-, 3- and 4-byte sequences;
- overlong forms after C0/C1/E0/F0;
- a non-continuation byte after a lead byte;
- surrogate halves (`ED A0`+);
- `F4 90`+;
- 5- and 6-byte lead bytes, F5+ and FE/FF;
- UTF-16 and UTF-32 BOMs.

`utf8-invalid-encoding.wast` is text-format only.

## 1.5 Types (`binary/types.rst`)

| Byte | Meaning | Allowed where |
|---|---|---|
| 7F | i32 | valtype, blocktype |
| 7E | i64 | valtype, blocktype |
| 7D | f32 | valtype, blocktype |
| 7C | f64 | valtype, blocktype |
| 7B | v128 | valtype, blocktype |
| 70 | funcref | valtype, reftype |
| 6F | externref | valtype, reftype |
| 60 | function type | start of each type section entry |
| 40 | empty block type | blocktype only |

- **valtype**: any other byte is malformed.
  - The ref-interp tries number, then vector, then reference type, and
    reports the last error, "malformed reference type".
  - Only the reftype position is tested (`binary.wast`: a passive element
    segment with reftype `7f`).
- **functype** = `60 vec(valtype) vec(valtype)`. Any other first byte gives
  "malformed function type" (untested).
- **limits** = `00 min:u32` or `01 min:u32 max:u32`.
  - The flag is exactly one byte, `00` or `01`.
  - *Ref-interp quirk:* it reads the flag as a 1-bit LEB. So `02`, `08` and
    `10` give "integer too large", and `81 00` / `81 01` give "integer
    representation too long" (`binary.wast`, for both tables and memories).
  - Range checks such as min ≤ max are validation, not decoding.
- **tabletype** = `reftype limits`, with the reftype first.
- **memtype** = `limits`.
- **globaltype** = `valtype mut`, where `mut` is a raw byte: `00` const or
  `01` var.
  - Anything else is "malformed mutability" (`global.wast`: `04` and `ff`, in
    both imports and definitions).
- **blocktype** = `40`, or a valtype byte, or an s33 ≥ 0 (a type index). The
  s33 may be padded, e.g. `80 00` is type 0. To decode in one pass:
  1. Peek a byte `b`.
  2. If `b == 0x40`, the block type is empty.
  3. Else if `b` is a valtype byte, the block has that single result.
  4. Otherwise decode an s33 and require it to be ≥ 0.

  The last step rejects the one-byte negatives that are not types
  (`(b & 0xC0) == 0x40`) and all multi-byte negatives.

## 1.6 Preamble (`binary/modules.rst` §Binary Format)

- **Magic**: the raw 4 bytes `00 61 73 6D`.
  - A mismatch is "magic header not detected".
  - `binary.wast` has 16 cases: byte-reversed, upper case `\00ASM`, EBCDIC, a
    UTF-8 BOM before the magic, and so on.
- **Version**: the raw 4 bytes `01 00 00 00`, not LEB.
  - A mismatch is "unknown binary version" (6 cases: `00 00 00 00`, `0d ...`,
    `0e ...`, `00 01 ...`, `00 00 01 ...`, `00 00 00 01`).
- Input shorter than 8 bytes is "unexpected end" (several truncation cases).
- The 8-byte preamble alone is a valid, empty module.

## 1.7 Sections (`binary/modules.rst` §Sections, §Modules)

`section = id:byte size:u32 contents`, where the contents must be exactly
`size` bytes.

**Section ids.** The id is a raw byte.
- Ids greater than 12 are "malformed section id" (5 cases in `binary.wast`:
  `0e 7f 80 81 ff`).
- `custom.wast` has one more case: an oversized custom section swallows bytes
  so that the next header is misread.

**Order.**
- Sections other than custom must appear in this rank order, each at most
  once: 1 type, 2 import, 3 function, 4 table, 5 memory, 6 global, 7 export,
  8 start, 9 element, **12 data count**, 10 code, 11 data.
- Custom sections (id 0) may appear anywhere, any number of times, including
  between any two sections and at the end.
- To check, map id to rank and require each rank to be strictly increasing.
- The ref-interp reads sections in the fixed order and then requires
  end-of-input. So duplicate or out-of-order sections give "unexpected content
  after last section" (23 cases). The cases are:
  - a duplicate of each of the 12 non-custom kinds;
  - the out-of-order pairs import→type, function→import, table→function,
    memory→table, global→memory, export→global, start→export, elem→start,
    datacount→elem, code→datacount and data→code.

**Size.**
- A size larger than the rest of the module is "length out of bounds" in the
  ref-interp.
- A size that does not match the decoded contents is "section size mismatch"
  (8 cases). The usual way to get one is a vector count smaller than the
  number of entries actually present.
- A count that is too large runs off the end of the section: "unexpected end"
  or "length out of bounds".
- These cases appear for the type, import, table, memory, global, export,
  elem and data vectors, and for data byte vectors.

| id | Section | Contents |
|---|---|---|
| 0 | custom | `name:name` then uninterpreted bytes up to the section end |
| 1 | type | `vec(functype)` |
| 2 | import | `vec(module:name field:name importdesc)`; importdesc is `00 typeidx`, `01 tabletype`, `02 memtype` or `03 globaltype` |
| 3 | function | `vec(typeidx)` |
| 4 | table | `vec(tabletype)` |
| 5 | memory | `vec(memtype)` |
| 6 | global | `vec(globaltype expr)` |
| 7 | export | `vec(name exportdesc)`; exportdesc is `00`/`01`/`02`/`03` (func/table/mem/global) then an index (u32) |
| 8 | start | `funcidx` (one index, not a vector) |
| 9 | element | `vec(elem)` (§1.8) |
| 12 | data count | `u32` |
| 10 | code | `vec(code)` (§1.9) |
| 11 | data | `vec(data)` (§1.8) |

**Import and export kinds.** Both are raw bytes.
- A bad import kind is "malformed import kind" (6 cases: `04`, `05`, `80`).
- A bad export kind is "malformed export kind" (untested).

**Custom sections.**
- The name must be valid UTF-8 and must fit inside the section. The payload
  is not checked.
- Valid cases in `custom.wast`:
  - empty names, names containing NUL, a BOM, or ending in U+2323;
  - a nested module as payload;
  - custom sections between every pair of sections.
- Malformed cases in `custom.wast`:
  - a section whose content is just `00` or `00 00` (the name runs off the
    end) is "unexpected end";
  - a size beyond the end of the module is "length out of bounds";
  - two concatenated modules give "length out of bounds";
  - a wrong size that swallows the function section gives the function/code
    count mismatch.
- `appendix/custom.rst` says errors inside a custom section you choose to
  interpret, such as `name`, must not invalidate the module. Never fail on
  custom section contents.

## 1.8 Element and data segments

**Element segments.** The leading flag is a u32, so padded forms like `80 00`
are valid.

| Flag | Encoding after the flag | Mode | Table | Element type | Items |
|---|---|---|---|---|---|
| 0 | `expr vec(funcidx)` | active | 0 | funcref | function indices |
| 1 | `elemkind vec(funcidx)` | passive | — | from elemkind | function indices |
| 2 | `tableidx expr elemkind vec(funcidx)` | active | explicit | from elemkind | function indices |
| 3 | `elemkind vec(funcidx)` | declarative | — | from elemkind | function indices |
| 4 | `expr vec(expr)` | active | 0 | funcref | expressions |
| 5 | `reftype vec(expr)` | passive | — | reftype | expressions |
| 6 | `tableidx expr reftype vec(expr)` | active | explicit | reftype | expressions |
| 7 | `reftype vec(expr)` | declarative | — | reftype | expressions |

- What the flag bits mean:
  - bit 0: passive or declarative;
  - bit 1: an explicit table index (if active) or declarative (if bit 0 is set);
  - bit 2: the items are expressions and a reftype is given.
- `elemkind` must be the byte `00`, meaning funcref. Otherwise it is
  "malformed element kind" (untested).
- A flag greater than 7 is "malformed elements segment kind" (untested).
- Item expressions are full `expr`s, i.e. instructions then `0B`.
  - Decoding accepts any legal instruction.
  - Whether the expression is constant is checked by validation.
  - An illegal opcode is still malformed: `binary.wast` has a passive segment
    whose item contains `f3`, which gives "illegal opcode".

**Data segments.** The leading flag is a u32.

| Flag | Encoding after the flag | Mode |
|---|---|---|
| 0 | `expr vec(byte)` | active, memory 0 |
| 1 | `vec(byte)` | passive |
| 2 | `memidx expr vec(byte)` | active, explicit memory |

Any other flag is "malformed data segment kind" (untested).

**Data count (section 12).** If the section is present, its count must equal
the number of data segments. Otherwise it is "data count and data section have
inconsistent lengths" (4 cases):
- datacount 3 with 2 segments;
- datacount 1 with 2 segments;
- datacount 1 with no data section;
- one case in `custom.wast`.

Datacount 0 with no data section is fine.

## 1.9 Code section (`binary/modules.rst` §Code Section)

- `code = size:u32 func`, and `size` must equal the length of `func`.
- `func = vec(locals) expr`, where `locals = n:u32 valtype`.

**Locals.**
- The total number of *declared* locals, excluding parameters, must be less
  than 2^32. Otherwise it is "too many locals" (2 cases: 0xFFFFFFFF + 2 split
  over two entries, and 4 × 0x40000000).
- Add the counts in 64 bits.
- A single count of 2^32 or more is a u32 overflow: "integer too large".
- An entry with count 0 is fine.
- **Hardening:** never expand the runs naively. Either impose an
  implementation limit while summing (the JS API uses 50,000 locals,
  including parameters), or keep the (count, type) runs and binary-search
  them.

**Function and code counts.** The function section count must equal the code
section count, where an absent section counts as zero. Otherwise it is
"function and code section have inconsistent lengths" (5 cases):
- unequal counts;
- a function section with no code section;
- a code section with no function section;
- one case in `custom.wast`.

**Body.** The body `expr` must end with the `0B` that closes the function, as
the last byte of the code entry.
- Bytes after that `0B` are "section size mismatch".
- Running out of bytes first is "unexpected end of section or function".
- One `binary.wast` case expects "END opcode expected": a function missing its
  `end` is followed by another function.

## 1.10 Instructions (`binary/instructions.rst`; see `opcodes.tsv`)

**Opcodes and prefixes.**
- An opcode is one byte, or a prefix byte followed by a **u32 LEB
  sub-opcode**:
  - `FC` for saturating truncation, bulk memory and table ops;
  - `FD` for SIMD.
- The sub-opcode may be padded up to 5 bytes.
  - `FC 88 80 00` is sub-opcode 8.
  - `FC 80 80 80 80 00` is sub-opcode 0, with 5 bytes after the prefix.
  - `FC 80 80 80 80 80 00` is too long.
- **Illegal single bytes in 2.0:** `06–0A`, `12–19`, `1D–1F`, `27`, `C5–CF`,
  `D3–FB`, `FE`, `FF`.
  - These give "illegal opcode" (the ref-interp says "illegal opcode XX", or
    "illegal opcode fc N" for prefixes).
  - Sub-opcodes `FC 18` and up are illegal.

**Immediates** (all indices are u32):

| Instruction | Immediates (binary order) | Notes |
|---|---|---|
| `block`, `loop`, `if` | blocktype | §1.5 |
| `br`, `br_if` | labelidx | |
| `br_table` | `vec(labelidx) labelidx` | the vector count is bounded by the remaining bytes |
| `call` | funcidx | |
| `call_indirect` | **typeidx then tableidx** | the text format writes the table first; 1.0 required `00` |
| typed `select` (`1C`) | `vec(valtype)` | any length decodes; validation requires exactly 1 |
| `local.*`, `global.*`, `table.get`, `table.set` | index | |
| loads and stores | memarg = `align:u32 offset:u32` | align is a log2 exponent |
| `memory.size`, `memory.grow` | **one raw byte that must be `00`** | `80 00` is rejected |
| `i32.const` / `i64.const` | s32 / s64 | |
| `f32.const` / `f64.const` | 4 / 8 raw bytes | |
| `ref.null` | reftype byte (`70` or `6F`) | otherwise "malformed reference type" |
| `ref.func` | funcidx | |
| `FC 8` memory.init | `dataidx 00` | |
| `FC 9` data.drop | `dataidx` | |
| `FC 10` memory.copy | `00 00` | |
| `FC 11` memory.fill | `00` | |
| `FC 12` table.init | **elemidx then tableidx** | the text format writes the table first |
| `FC 13` elem.drop | `elemidx` | |
| `FC 14` table.copy | dst tableidx, then src tableidx | |
| `FC 15/16/17` table.grow/size/fill | tableidx | |

**Reserved zero bytes.** A non-zero reserved byte is "zero byte expected" (10
cases, for both `memory.size` and `memory.grow`): `01`, `80 00`, `80 80 00`,
`80 80 80 00`, `80 80 80 80 00`.

**Alignment.** Which result a large align gets depends on the suite version:

| align value (u32) | 2.0 prose | 2.0 tests (`align.wast`) | 3.0 |
|---|---|---|---|
| ≤ natural (log2 of the access size) | valid | valid | valid |
| natural+1 … 31 | invalid ("alignment must not be larger than natural") | invalid (e.g. 0x1f) | invalid |
| 32 … 63 | invalid | **malformed** "malformed memop flags" (0x20, 0x21, 0x3f) | invalid |
| 64 … 127 | invalid | **malformed** (0x40, 0x41) | bit 6 means a memidx follows (§3.4) |
| ≥ 128 | invalid | malformed | malformed "malformed memop flags" |

The 2.0 ref-interp requires align < 32 while decoding, ahead of multi-memory.
Recommendation: in a 2.0 build, treat align ≥ 32 as malformed, as the suite
does. Never compute `1 << align`; compare `align` against log2 of the access
size.

**Structure.**
- `expr = instr* 0B`.
- The bodies of `block`, `loop` and `if` end with `0B`. Inside an `if`, at
  most one `05` (else) separates the two arms.
- An `else` anywhere else is a *syntax* error (malformed), not a validation
  error.
- An `end` that closes the function body before the last byte of the code
  entry leaves trailing bytes ("section size mismatch").
- The ref-interp also has "misplaced ELSE opcode", "misplaced END opcode" and
  "ELSE or END opcode expected", but the tests use only "END opcode expected".
- A single-pass validator tracks nesting with its control stack. It must
  report these structural errors as malformed.

**Data count requirement** (the side condition `m? ≠ ε ∨ dataidx(code) = ∅`
in the module grammar).
- If any `memory.init` or `data.drop` appears in the code section, the module
  must have a data count section. Otherwise it is "data count section
  required" (2 cases).
- The data count section comes before code, so check this while decoding the
  instruction.

**Constant expressions while decoding.**
- The ref-interp decodes global initializers and segment expressions as
  ordinary instruction sequences, then validation checks that they are
  constant.
- In `binary.wast`, a global initializer with no `end` swallows the next
  section id `0a`, which is an illegal opcode in 2.0: "illegal opcode".
- A decoder that restricts opcodes in constant expressions should do this:
  - report illegal or unknown opcodes as malformed;
  - report legal but non-constant opcodes as invalid ("constant expression
    required").

## 1.11 Catalog of malformed tests (2.0, binary modules only)

By my tally there are 719 binary `assert_malformed` commands. The message
column is the text the test expects, which may be a prefix of the
ref-interp's message.

| Expected message | Count | Files | Triggers |
|---|---|---|---|
| malformed UTF-8 encoding | 528 | utf8-custom-section-id, utf8-import-field, utf8-import-module | §1.4 |
| integer too large | 35 | binary 6, binary-leb128 29 | unused LEB bits; limits flag `02`/`08`/`10`; local count ≥ 2^32 |
| integer representation too long | 32 | binary 3, binary-leb128 29 | LEB too long; limits flag `81 00`/`81 01`; padded type byte |
| unexpected content after last section | 23 | binary | duplicate or out-of-order sections |
| magic header not detected | 16 | binary | §1.6 |
| unexpected end | 12 | binary 9, custom 3 | truncation; custom name runs past its section; `br_table` declares 1 target but 2 are given |
| zero byte expected | 10 | binary | `memory.size`/`memory.grow` reserved byte |
| section size mismatch | 8 | binary | vector count smaller than its contents; missing final `end` swallows the next section's id |
| unexpected end of section or function | 7 | binary | truncated vectors or bodies; a missing function `end` at end of file |
| malformed import kind | 6 | binary | `04`, `05`, `80` |
| malformed section id | 6 | binary 5, custom 1 | id > 12 |
| unknown binary version | 6 | binary | §1.6 |
| function and code section have inconsistent lengths | 5 | binary 4, custom 1 | §1.9 |
| malformed memop flags | 5 | align | align ≥ 32 (§1.10) |
| data count and data section have inconsistent lengths | 4 | binary 3, custom 1 | §1.8 |
| length out of bounds | 4 | binary 2, custom 2 | a count or size larger than the remaining module |
| malformed mutability | 4 | global | mut byte `04`/`ff` |
| data count section required | 2 | binary | §1.10 |
| illegal opcode | 2 | binary | `f3` in an element expression; `0a` reached because a global initializer has no `end` |
| too many locals | 2 | binary | §1.9 |
| END opcode expected | 1 | binary | missing `end` before the next function |
| malformed reference type | 1 | binary | passive element segment with reftype `7f` |

These ref-interp errors have **no test**:
- "malformed number type", "malformed vector type", "malformed function type";
- "malformed export kind";
- "malformed element kind", "malformed elements segment kind",
  "malformed data segment kind";
- "misplaced ELSE opcode", "misplaced END opcode", "ELSE or END opcode
  expected".

A strict decoder must still reject all of these conditions.

---

# Part 2. Validation

## 2.1 Contexts (`valid/conventions.rst`, `valid/modules.rst`)

The validation context `C` has these fields:

| Field | Contents | Index space order |
|---|---|---|
| types | function types from the type section | |
| funcs | the type of each function | imports, then the function section |
| tables | table types | imports, then definitions |
| mems | memory types | imports, then definitions |
| globals | global types | imports, then definitions |
| elems | the reftype of each element segment | |
| datas | the number of data segments (the datacount, or the data section's count) | |
| refs | the set of *declared* function indices | see below |
| locals | parameters, then declared locals | per function |
| labels | label result types, innermost first | per function |
| return | the function's result types | per function |

**C.refs.** These are the function indices that appear anywhere in the module
*except* in function bodies and the start section. That means:
- global initializers;
- element segments (both funcidx vectors and `ref.func` inside item
  expressions);
- data offsets;
- **exports**.

`ref.func x` in a body is valid only if x is in C.refs ("undeclared function
reference"). `ref_func.wast` declares functions through a global, an export,
active funcidx and expression segments, and passive and declarative segments.
A function referenced only from code or only from start is rejected.

In binary order, globals (6), exports (7) and elements (9) all come before code
(10). So C.refs is complete before the first body.

**C′ for module-level constant expressions.** C′ is C with `globals` cut down
to *imported globals only*. It is used for global initializers and for element
and data offsets and items. This is why a constant expression that refers to a
defined global gives "unknown global".

## 2.2 Types and limits (`valid/types.rst`)

- **Limits within range k**: n ≤ k; if m is present, m ≤ k and n ≤ m.
- **Tables**: k = 2^32−1. This is vacuous for u32 values, so only min ≤ max
  matters ("size minimum must not be greater than maximum"; `table.wast`:
  `1 0` and `0xffff_ffff 0`).
- **Memories**: k = 2^16 pages.
  - "memory size must be at most 65536 pages (4GiB)" (6 cases: 65537, 2^31
    and 2^32−1, each as min and as max).
  - "size minimum must not be greater than maximum" (1 case in
    `memory.wast`).
- Function types and global types are always valid.
- **Block types**: a type index must exist ("unknown type"). The value forms
  `[]` and `[t]` are always valid.

## 2.3 The instruction validation algorithm (`appendix/algorithm.rst`, corrected)

These are the data structures and helpers, in pseudo-code:

```
vals : stack of (valtype | Unknown)
ctrls: stack of frame { op, start_types, end_types, height, unreachable }

pop_val():
  if vals.size == ctrls.top.height:
    if ctrls.top.unreachable: return Unknown
    error "type mismatch"                 # operand stack underflow
  return vals.pop()
pop_val(expect):
  a = pop_val()
  if a != expect and a != Unknown and expect != Unknown: error "type mismatch"
  return a
pop_vals(ts): pop in reverse order and return the popped list
push_ctrl(op, in, out): push frame{op, in, out, vals.size, false}; push_vals(in)
pop_ctrl():
  f = ctrls.top; pop_vals(f.end_types)
  if vals.size != f.height: error "type mismatch"
  ctrls.pop(); return f
label_types(f) = (f.op == loop) ? f.start_types : f.end_types
unreachable(): vals.resize(ctrls.top.height); ctrls.top.unreachable = true
```

**Function bodies.**
- Start with `push_ctrl(block, [], results)`. The locals are parameters
  followed by declared locals.
- The `end` that pops the last frame must be the last byte of the code entry
  (§1.9).

**Per-instruction rules.** The type of each instruction is in `opcodes.tsv`.
The special cases:
- `unreachable`: `unreachable()`.
- `block bt` / `loop bt`, where bt is [t1*]→[t2*]: `pop_vals(t1)`, then
  `push_ctrl(op, t1, t2)`.
- `if bt`: `pop_val(i32)`, `pop_vals(t1)`, then `push_ctrl(if, t1, t2)`.
- `else`: f = `pop_ctrl()`, which must be an `if` frame (if not, the module
  is malformed). Then `push_ctrl(else, f.start, f.end)`.
- `end`: f = `pop_ctrl()`, then `push_vals(f.end)`.
  - **Missing from the appendix:** if f is an `if` frame that never saw
    `else`, then t1* must equal t2*. Otherwise "type mismatch" (`if.wast`
    `$type-no-else-vs-num`).
  - `if (param i32 i32) (result i32 i32) ... (then)` with no else is
    therefore valid.
- `br l`:
  - require `l < ctrls.size` ("unknown label");
  - `pop_vals(label_types(ctrls[l]))`;
  - `unreachable()`.
- `br_if l`:
  - `pop_val(i32)`;
  - `pop_vals(label types)`;
  - push the **label types**, not the popped values. This matters in
    unreachable code (`unreached-invalid.wast` br_if-unreachable).
- `br_table l* lN`:
  - `pop_val(i32)`.
  - Require `lN < ctrls.size`. The appendix writes `ctrls.size() < m` as the
    error condition, but it must be `<=`. The same applies to each l.
  - Every target must have the same arity as lN, **even in unreachable
    code** (`unreached-invalid.wast`).
  - For each target, push back what `pop_vals(label_types(target))` returned.
  - Then `pop_vals(label_types(lN))` and `unreachable()`.
  - With this rule, `unreachable br_table` to an [f32] label and an [f64]
    label is valid (`unreached-valid.wast` meet-bottom). With a known i32 on
    the stack instead, it is "type mismatch".
- `return`: `pop_vals(C.return)`, then `unreachable()`.
- `call x`: require that x exists ("unknown function"). Pop the parameters and
  push the results.
- `call_indirect x y`:
  - table y must exist ("unknown table");
  - type x must exist ("unknown type");
  - the table's element type must be funcref ("type mismatch");
  - `pop_val(i32)`, pop the parameters, push the results.
- `drop`: `pop_val()`.
- **Untyped `select`**:
  1. `pop_val(i32)`, then t1 = `pop_val()`, then t2 = `pop_val()`.
  2. Both must be numeric, or both vector. Unknown counts as either.
  3. If both are known, they must be equal.
  4. Push t1, or t2 if t1 is Unknown. So two Unknowns push Unknown
     (`unreached-valid.wast` "unreachable-ref").

  Reference types are rejected (`select.wast` `$type-externref-implicit`,
  "type mismatch"). **v128 is accepted** in 2.0, both by the prose and by
  `is_vec` in the appendix. The reason references are excluded: with
  subtyping, the result type could not be determined.
- **Typed `select t`**:
  - the vector length must be exactly 1 ("invalid result arity", 2 cases in
    `select.wast`: `(result)` and `(result i32 i32)`);
  - `pop_val(i32)`, `pop_val(t)`, `pop_val(t)`, then push t.
- **Locals**:
  - `local.get`, `local.set` and `local.tee` need the index to exist
    ("unknown local").
- **Globals**:
  - `global.get` and `global.set` need the global to exist ("unknown
    global").
  - `global.set` also needs the global to be mutable ("global is
    immutable").
- **Tables**:
  - every table instruction needs its table ("unknown table").
  - `table.copy x y` needs equal element types.
  - `table.init x y` needs the segment type to equal the table type
    ("type mismatch").
  - `table.init` and `elem.drop` need the segment to exist ("unknown elem
    segment").
- **Memory** (2.0 has only memory 0):
  - loads, stores, `memory.size`, `memory.grow`, `memory.fill`,
    `memory.copy` and `memory.init` need memory 0 ("unknown memory 0" or
    "unknown memory").
  - loads and stores need align ≤ log2(N/8) ("alignment must not be larger
    than natural").
  - `memory.init` and `data.drop` need `x < C.datas` ("unknown data
    segment").
- **References**:
  - `ref.null t` has type []→[t].
  - `ref.is_null` takes any reference type (including Unknown) and gives
    [i32].
  - `ref.func x` needs x to exist ("unknown function") and x ∈ C.refs, and
    gives [funcref].
- Numeric instructions are fixed signatures.

**Stack types in C.** In 2.0 a value type fits in one byte: the 7 valtypes
plus Unknown. In 3.0 reference types carry a heap type index and a
nullability bit, so plan for a 32-bit encoding.

## 2.4 Constant expressions (`valid/instructions.rst` §Constant Expressions)

- **Allowed in 2.0**:
  - `i32.const`, `i64.const`, `f32.const`, `f64.const`, `v128.const`;
  - `ref.null`, `ref.func x`;
  - `global.get x` where x is an immutable global in C′, which means
    imported.
  - Then the closing `end`.
- Anything else is "constant expression required", including `nop`,
  `i32.add` (allowed in 3.0) and `unreachable`.
- The expression must have type exactly [] → [expected].
  - An empty expression is "type mismatch".
  - Two constants are "type mismatch".
  - So is an i64 offset where an i32 is required.
- The ref-interp checks constness before types, so `(i32.const 0) (nop)`
  reports "constant expression required".
- Where constant expressions appear:

  | Position | Expected type |
  |---|---|
  | global initializer | the global's valtype |
  | element offset | i32 |
  | element item expression | the segment's reftype |
  | data offset | i32 |

- **Tests**:
  - "constant expression required" (22): `data.wast` 6, `elem.wast` 7,
    `func_ptrs.wast` 2, `global.wast` 7.
  - In `global.wast`, an imported *mutable* global in an initializer gives
    "constant expression required", and a defined global gives "unknown
    global".
  - In `elem.wast`, `(item (call $f))` gives "constant expression
    required", while `funcref (ref.null extern)` and two-instruction items
    give "type mismatch".

## 2.5 Module validation (`valid/modules.rst`)

| Component | Rule | Message |
|---|---|---|
| import func | the type index exists | unknown type |
| import table/memory | the type is valid (§2.2) | size minimum ... / memory size must be at most ... |
| function | the type index exists; the body is valid under C plus locals, labels and return | (per instruction) |
| table | tabletype valid | size minimum must not be greater than maximum |
| memory | memtype valid; **at most 1 memory, counting imports** | memory size ...; multiple memories are not allowed (yet) — tests expect "multiple memories" (5: imports 3, memory 2) |
| global | init is constant under C′ with type = valtype | constant expression required / type mismatch / unknown global |
| element, active | the table exists; offset is constant i32 under C′; **segment type = table element type** | unknown table / type mismatch |
| element items | funcidx exists; expressions are constant of the segment reftype | unknown function / type mismatch / constant expression required |
| data, active | the memory exists; offset is constant i32 under C′ | unknown memory (0/1) / type mismatch |
| start | function exists; type is []→[] | unknown function / start function must not have parameters or results (tests expect "start function") |
| export | the index exists; **names are pairwise distinct** | unknown function/table/memory/global; duplicate export name (19 in `exports.wast`) |

- The ref-interp (2.0 `valid.ml`) checks in this order: types, globals,
  tables, memories, elems, datas, funcs, start, exports, then the memory
  count. This only affects which message a module with several errors gets.
- For export name uniqueness, use an arena hash trie or sort the names. The
  total length of the names is bounded by the module size.

## 2.6 Import matching (instantiation, not validation; `valid/types.rst` §Import Subtyping)

These checks run at link time. A failure is `assert_unlinkable`, either
"incompatible import type" (72 in `imports.wast` and `linking.wast`) or
"unknown import" (11).

| Import kind | Rule |
|---|---|
| limits | n1 ≥ n2, and either m2 is absent, or m1 is present and m1 ≤ m2 |
| function | the types are identical |
| table | the limits match and the reftypes are identical |
| memory | the limits match |
| global | the types are identical, including mutability |

Here 1 is the provided item and 2 is the import's declared type.

## 2.7 Implementation limits (`appendix/implementation.rst`)

**What the spec allows.** An implementation may limit:
- the number of types, functions, tables, memories, globals, segments,
  imports and exports;
- the number of parameters, results and locals;
- the size of a body;
- the nesting depth;
- the size of a `br_table`;
- segment and name lengths.

It may also reject modules it cannot run. Function validation may be
deferred, but this design need not defer it. The JS API
(`spec-3.0/document/js-api/index.bs`, near line 2216) lists the limits that
browsers enforce. They make reasonable configurable defaults:

| Limit | JS API value |
|---|---|
| module size | 1 GiB |
| types; functions; imports; exports; globals; tags | 1,000,000 each |
| rec groups; types per group (3.0) | 1,000,000 |
| subtype depth (3.0) | 63 |
| data segments; tables | 100,000 |
| table size; table init entries | 10,000,000 |
| memories (3.0) | 100 |
| memory pages | 65,536 (i32); 2^37−1 at validation, 262,144 at runtime (i64) |
| parameters; results | 1,000 each |
| function body size | 7,654,321 bytes |
| locals, including parameters | 50,000 |
| struct fields; `array.new_fixed` operands (3.0) | 10,000 |

**Tests at the edges.**
- `table.wast` validates `(table 0 0xffff_ffff funcref)`. A max is only an
  upper bound.
- `table_grow.wast` grows a table by `0xffff_fff0` and expects -1. Growth
  past an implementation limit must fail softly, not trap or abort.

## 2.8 Catalog of `assert_invalid` tests (2.0)

| Expected message (prefix) | Count | Files |
|---|---|---|
| type mismatch | 1865 | many; the most are in block 155, unreached-invalid 114, if 92 |
| alignment must not be larger than natural | 58 | align 38 (1 binary, align=31), simd_align 12, SIMD lane load/store 8 |
| invalid lane index | 48 | simd_* (SIMD only) |
| unknown global (incl. " 0", " 1") | 25 | data, elem, exports, global, unreached-invalid |
| constant expression required | 22 | data 6, elem 7, func_ptrs 2, global 7 |
| unknown local (incl. " 2") | 20 | local_get/set/tee, simd_load |
| duplicate export name | 19 | exports |
| unknown label | 14 | br, br_if, br_table, switch, unreached-invalid |
| unknown memory | 13 | data, exports, memory 9 |
| unknown table (incl. " 0") | 11 | call_indirect, elem, exports, func_ptrs, table, table_init |
| unknown function (incl. " 7") | 9 | call, call_indirect, exports, start, unreached-invalid, ref_func |
| unknown type | 7 | call_indirect 3, func 1, func_ptrs 2, imports 1 |
| memory size must be at most 65536 pages (4GiB) | 6 | memory |
| multiple memories | 5 | imports 3, memory 2 |
| unknown memory 0 | 4 | data (binary), memory_copy, memory_fill, memory_init |
| unknown memory 1 | 4 | data (binary, flag 2 with memidx 1) |
| size minimum must not be greater than maximum | 3 | memory 1, table 2 |
| unknown data segment (incl. " 1") | 3 | memory_init |
| global is immutable | 2 | global |
| invalid result arity | 2 | select |
| start function | 2 | start |
| undeclared function reference | 2 | ref_func |
| unknown elem segment (" 0", " 4") | 2 | table_init |

**Notable "type mismatch" corners.**
- Data and elem offsets that are `i64.const`, `ref.null`, empty, or two
  constants.
- A funcidx-form segment for an externref table.
- `table.init` with a segment whose type differs from the table's.
- In `unreached-invalid.wast`:
  - known types still clash in unreachable code, e.g. `unreachable i64.const
    i32.const select` with result i32;
  - leftover values at block end (type-unconsumed-poly0/1/2);
  - `br_table` arity mismatches;
  - meet-bottom: externref labels against i32.

## 2.9 Typing table

`opcodes.tsv` columns `pops` and `pushes` give each instruction's type in
stack order. The `notes` column lists context requirements and validation
messages per row.

## 2.10 Single-pass design notes and hardening checklist

1. **Everything is defined before it is used, in binary order.**
   - Types come before functions, imports before everything else, and
     functions before globals, exports and elements (for `ref.func`).
   - C.refs is complete before code.
   - Datacount comes before code.
   - Data (11) comes after code, but bodies only need the data *count*.

   So decoding and validation can be one interleaved pass with no fixups.
2. **Keep the malformed classification.** If validation fails early but a
   later byte is malformed, the spec says the module is malformed. To be
   exact, record the first validation error and continue in **decode-only
   mode**. Then report malformed if decoding fails later, or the recorded
   error otherwise.
   - Decoding is context-free in both 2.0 and 3.0. Decode-only mode needs
     only the immediate formats and a nesting counter that tracks whether
     each `if` has had its `else`.
   - I did not check whether any test actually needs this.
3. **Bound every allocation by the input size.**
   - Vector counts must not exceed the remaining bytes (§1.1).
   - Compressed locals need a limit (§1.9).
   - The control stack depth is at most the body length.
   - The operand stack can grow by up to `max_results` values per 2 to 4
     bytes. For example, `block (type $t) unreachable end` pushes |results|
     values. Cap the number of results per function type, the maximum stack
     height, or both. Record the maximum height for the interpreter's frame
     layout.
4. **No recursion** in the decoder or validator. Nesting depth is controlled
   by the attacker, so use explicit arena stacks.
5. **Use 64-bit arithmetic** for sums and offsets:
   - local counts;
   - section ends (`pos + size`);
   - segment offset plus length at instantiation;
   - effective addresses at runtime (u32 address + u32 offset can exceed
     2^32).
6. **No C undefined behavior on hostile values**:
   - compute the align check without a shift;
   - range-check float-to-int conversions;
   - mask shift counts;
   - handle `clz(0)`;
   - handle INT_MIN / -1 and INT_MIN % -1.

   See the notes in `opcodes.tsv`.
7. **Error result.** Return `{kind: malformed | invalid | limit, offset,
   message}`. Use "limit" for implementation limits, so the test runner can
   tell them apart from spec rejections.

---

# Part 3. 3.0 deltas

Sources: `spec-3.0/interpreter/binary/decode.ml`, `valid/valid.ml`,
`specification/wasm-3.0/{5.*-binary,2.*-validation}*.spectec`, and the tests
under `spec-3.0/test/core/` (including the `memory64/`, `multi-memory/` and
`gc/` subdirectories). 23 of the GC and rec-type .wast files did not convert
with my wast2json, so the GC binary errors below come from `decode.ml`. They
are not checked against tests.

## 3.1 3.0 delta: sections and module structure

**Tag section.**
- It has id 13 and is ranked between memory and global. The full order is
  1 2 3 4 5 **13** 6 7 8 9 12 10 11.
- `tagtype = 00 typeidx`. A non-zero attribute byte is "zero byte expected".
- The type must be a function type with **no results** ("non-empty tag result
  type").

**Imports and exports.**
- Import/export kind `04` is a tag.
- The 3.0 `binary.wast` uses `05` as its bad-kind example.

**Tables.**
- A table entry is `tabletype`, or `40 00 tabletype expr` (with an
  initializer; the 2 bytes are "zero byte expected").
- Without an initializer, elements start as `ref.null` of the heap type, so
  the reftype must be nullable. I did not verify the message when it is not.

**Validation context.**
- There is no memory-count limit (multi-memory).
- The ref-interp checks in this order: types, imports, tags, funcs, memories,
  tables, globals, datas, elems, then bodies, start and exports.
- C.refs still includes exports, as the tests require. The SpecTec snapshot
  leaves them out.

**Global scoping.**
- Globals are validated in sequence. An initializer may use `global.get` of
  any *imported or earlier defined* immutable global.
- Table initializers see only imported globals. In
  `2.4-validation.modules.spectec` `Module_ok`, tables and memories are
  validated under C′, whose globals are the imported ones only. This also
  fits binary order, because the table section comes before globals.
- Element and data segments are validated under C, so they see all globals.
- C.refs is `funcidx_nonfuncs(global* mem* table* elem*)`.

## 3.2 3.0 delta: the type section (GC encoding)

```
rectype  = 4E vec(subtype) | subtype
subtype  = 50 vec(typeidx) comptype      ;; open (non-final)
         | 4F vec(typeidx) comptype      ;; final
         | comptype                      ;; final, no supertypes
comptype = 5E fieldtype                  ;; array
         | 5F vec(fieldtype)             ;; struct
         | 60 resulttype resulttype      ;; func
fieldtype   = storagetype mut
storagetype = valtype | 78 (i8) | 77 (i16)
```

- Errors: "malformed definition type", "malformed storage type".
- Type validation:
  - a rec group is validated as a unit, incrementally;
  - a supertype must be an earlier index;
  - a supertype must not be final;
  - the type must match its supertype.
- Type equivalence is iso-recursive and structural over rec groups.
  Canonicalize (hash-cons) rec groups so that equivalence is one comparison.
- I treat GC as out of scope here beyond encoding. The spec rules are in
  `spec-3.0/specification/wasm-3.0/2.*-validation*.spectec`.

## 3.3 3.0 delta: heap types, reference types, value types

**Heap types.**
- An abstract heap type is one byte:
  `69` exn, `6A` array, `6B` struct, `6C` i31, `6D` eq, `6E` any, `6F` extern,
  `70` func, `71` none, `72` noextern, `73` nofunc, `74` noexn.
- Otherwise a heap type is a type index, encoded as an s33 ≥ 0 ("malformed
  heap type", or "malformed type index" for a negative s33).

**Reference types.**
- `63 ht` is (ref null ht); `64 ht` is (ref ht).
- A bare abstract byte is short for (ref null ht). So `70` is still funcref
  and `6F` is still externref.
- Otherwise: "malformed reference type".

**Subtyping.**
- Every "types equal" check in 2.0 becomes a subtype check (`t1 <: t2`).
- This applies to stack operands, label types, call results,
  segment-vs-table types, and import matching (which also gains subtyping
  for function types and immutable globals).

## 3.4 3.0 delta: limits, memarg, memory and table immediates (memory64, multi-memory)

**Limits.**
- The flags byte must satisfy `flags & 0xFA == 0`, otherwise "malformed
  limits flags". The allowed values are `00`, `01`, `04` and `05`:
  - bit 0 means a max is present;
  - bit 2 means the address type is i64;
  - bit 1 (shared, from threads) is rejected.
- `min` and `max` are **u64** for every address type.
- Validation ranges:
  - i32 memory: 2^16 pages;
  - i64 memory: 2^48 pages;
  - i32 table: 2^32−1;
  - i64 table: 2^64−1.
- I did not verify the wording of the i64 range messages.

**memarg.**
- `memarg = flags:u32 [memidx:u32 if flags bit 6] offset:u64`.
- `flags` must be < 0x80, otherwise "malformed memop flags".
- `align = flags & 0x3F`. An align of 32–63 that exceeds the natural size is
  "alignment must not be larger than natural".
- In the 3.0 `align.wast`, `0x41` decodes a memidx and then fails with "type
  mismatch".
- For an i32-address memory the offset must be < 2^32 ("offset out of
  range").
  - *Ref-interp quirk:* it checks against memory 0's address type rather
    than the addressed memory's.

**Memory immediates.**
- `memory.size x` and `memory.grow x` take a **memidx u32** instead of the
  reserved byte.
- `memory.init` takes `dataidx memidx`, `memory.copy` takes `dst src`, and
  `memory.fill` takes `memidx`.
- As a result, the 2.0 "zero byte expected" tests change category:
  - `01` now names memory 1, which is invalid ("unknown memory 1") unless it
    exists;
  - `80 00` is a padded memidx 0, which is valid.

**Operand types.** Let `at` be the address type of each memory or table.
- Loads, stores, `memory.size` (pushes at) and `memory.grow` (at → at) use at.
- `memory.fill` is [at i32 at]; `memory.copy` is [at1 at2 min(at1,at2)];
  `memory.init` is [at i32 i32].
- `table.get`, `table.set`, `table.size`, `table.fill` and `table.grow` use
  the table's at.
  - `table.grow` returns at. The tests confirm this: `memory64/table_grow64.wast`
    grows an i64 table and gets an i64.
  - The SpecTec snapshot's I32 there is a typo.
- `table.copy` is [at1 at2 min]; `table.init` is [at i32 i32];
  `call_indirect` takes at.
- Active segment offsets have type at.

**Data segments.** Flag 2 may name any memory.

## 3.5 3.0 delta: constant expressions (extended-const and GC)

The constant instructions are:
- 2.0's set;
- `i32.add`, `i32.sub`, `i32.mul`, `i64.add`, `i64.sub`, `i64.mul`;
- `ref.i31`, `struct.new`, `struct.new_default`, `array.new`,
  `array.new_default`, `array.new_fixed`, `any.convert_extern`,
  `extern.convert_any`.

`global.get` scoping is in §3.1.

## 3.6 3.0 delta: tail calls

- The new instructions are `12 return_call x`, `13 return_call_indirect x y`
  and `15 return_call_ref x`.
- They are stack-polymorphic.
- The callee's results must be a subtype of the caller's results.

## 3.7 3.0 delta: typed function references

**New instructions.**
- `14 call_ref x` and `15 return_call_ref x` (x is a function type).
- `D4 ref.as_non_null`.
- `D5 br_on_null l` and `D6 br_on_non_null l`. For `br_on_non_null`, the
  label types must end in a reference type.

**Changed instructions.**
- `ref.null` takes a heaptype.
- `ref.func x` pushes (ref $t), a non-null reference typed by x's type.

**Local initialization.**
- Locals whose type is non-defaultable (non-nullable references) start
  *unset*. Parameters are always set.
- `local.get` of an unset local is "uninitialized local".
- `local.set` and `local.tee` mark the local set.
- These marks are undone at the `end` of the enclosing block. Keep a stack
  of set-local indices, and record its height in each control frame.

**Element segment types.**
- Flags 0–3 with elemkind `00` give (ref func), which is **non-null**.
- Flag 4 gives (ref null func).
- The ref-interp and the 3.0 `elem.wast` (around lines 448–530) agree on
  this.
- An active segment's type must be a *subtype* of the table's type.

## 3.8 3.0 delta: exception handling

**New instructions.**
- `08 throw x` (tag) and `0A throw_ref` (exnref), both stack-polymorphic.
- `1F try_table bt vec(catch) instr* 0B`, with these catch clauses:

  | Byte | Clause | Requirement on the label type |
  |---|---|---|
  | `00 x l` | catch | the tag's params must be a subtype of it |
  | `01 x l` | catch_ref | params followed by (ref exn) |
  | `02 l` | catch_all | [] |
  | `03 l` | catch_all_ref | [(ref exn)] |

  Any other byte is "malformed catch clause".

**Rules.**
- Catch labels are resolved in the context **outside** the try_table, so
  label 0 is the enclosing block.
- The legacy `try`, `catch`, `rethrow` and `delegate` opcodes (`06`, `07`,
  `09`, `18`, `19`) are **not** in 3.0.

## 3.9 3.0 delta: GC instructions

- `D3 ref.eq`, and the `FB` prefix with u32 sub-opcodes 0–30. Their
  immediates and types are in `opcodes.tsv`.
- `br_on_cast` and `br_on_cast_fail` take a flags byte: bit 0 means rt1 is
  nullable and bit 1 means rt2 is nullable. Any other bit is "malformed
  br_on_cast flags".
- `array.new_data` and `array.init_data` use a dataidx, so they also trigger
  the data count requirement.

## 3.10 3.0 delta: opcode space

- **Illegal single bytes in 3.0**: `06`, `07`, `09`, `16–19`, `1D`, `1E`,
  `27`, `C5–CF`, `D7–FA`, `FE`, `FF`.
- `FF` stays reserved, with a test expecting "illegal opcode ff".
- **Relaxed SIMD** uses `FD` sub-opcodes 256–275 (0x100–0x113). They are
  encoded `FD 80 02` … `FD 93 02`, from `relaxed_swizzle` (256) to
  `relaxed_dot_i8x16_i7x16_add_s` (275). These are verified in
  `spec-3.0/document/core/appendix/index-instructions.py`.
- **laneidx**:
  - The SpecTec grammar (`5.3-binary.instructions.spectec`, `Blaneidx`) says
    it is a raw `Bbyte`, as in 2.0.
  - The 3.0 ref-interp decodes it as a u8 **LEB** (`decode.ml`,
    `laneidx = u8`). So it would accept `80 00` as lane 0, where the spec
    reads lane 128, which is invalid.
  - Follow the spec. This matters only once SIMD is implemented.

## 3.11 3.0 delta: new or changed binary errors

These are new strings in 3.0 `decode.ml`:
- "malformed limits flags";
- "malformed heap type", "malformed type index";
- "malformed definition type", "malformed storage type";
- "malformed catch clause", "malformed br_on_cast flags".

"zero byte expected" now applies to the tag attribute and the table-initializer
prefix.

Test changes from 2.0 to 3.0:
- **Limits**: the limits-flag tests (`08`, `10`, `81 00`, `81 01`) expect
  "malformed limits flags", 7 cases in total.
- **Global initializer**: one without an `end` now expects "unexpected end of
  section or function".
- **Alignment**: the memop-flags tests shrink to 2 cases. In 3.0 an align of
  32 or more is invalid, not malformed (§1.10 table).
- **Import kind**: the bad-kind test uses `05`.

## 3.12 3.0 delta: validation messages

The 3.0 additions (from `valid.ml`, not counted against the tests):
- "uninitialized local";
- "non-empty tag result type";
- "offset out of range";
- forward or final supertype errors;
- "type mismatch" variants for subtyping.

## 3.13 3.0 delta: traps

The 3.0 tests add these trap messages:
- "null function reference";
- "null reference";
- "null structure reference", "null array reference", "null i31 reference";
- "out of bounds array access";
- "cast failure".

Some tests expect only the prefixes "cast", "indirect call" or "out of
bounds".

"null exception reference" for `throw_ref` comes from the interpreter. I found
no test for it.

## 3.14 SpecTec snapshot typos (do not trust)

| Item | Snapshot says | Actual (interpreter and tests) |
|---|---|---|
| `i32.const` immediate | `Bu32` | `Bi32` (signed) |
| memarg offset | `Bu32` | `Bu64` |
| UTF-8 code point bound | `< U+11000` | `< U+110000` |
| continuation byte | `0x80 < b` | `0x80 ≤ b < 0xC0` |
| element flag 6 | no reftype | has a reftype |
| `Belemkind` | REF NULL FUNC | (ref func) for flags 0–3 |
| C.refs | no exports | includes exports |
| `table.grow` result | I32 | at |

---

# 4. `opcodes.tsv` conventions

- **Format**: one header line, then one row per instruction. Fields are
  separated by tabs and contain no tabs or quotes. `-` means none.
- **Coverage**:
  - all 201 non-SIMD 2.0 instructions, including the delimiters `else` and
    `end`;
  - the 11 non-GC 3.0 instructions;
  - the 31 `FB` GC instructions plus `ref.eq`.

  That is 243 rows. They were cross-checked by script against
  `appendix/index-instructions.py` in 2.0 and 3.0: same opcodes, same names,
  and stack types that agree.
- **`prefix`**: `-` for one-byte opcodes; otherwise `0xFC` or `0xFB`.
- **`opcode`**: hex (`0x6A`) for one-byte opcodes; the decimal u32 sub-opcode
  when there is a prefix. Remember the sub-opcode is a LEB that may be padded.
- **`name`**: the text-format name.
  - Names repeat for `select` (`0x1B` untyped, `0x1C` typed) and for
    `ref.test`/`ref.cast` (sub-opcodes 20/21 and 22/23, the non-null and
    nullable forms).
  - Key rows by (prefix, opcode).
- **`immediates`**: listed in binary order.
  - Indices are u32.
  - `blocktype` is §1.5 and `memarg` is §1.10.
  - `0x00` is a reserved raw byte.
  - `reftype` is one byte in 2.0.
  - `castflags` is one byte.
- **`pops` and `pushes`**: types in stack order, deepest first, written the
  same way as the spec's [t1*] → [t2*].
  - `t`, `t1*`, `t2*` and `t*` are polymorphic or determined by the
    immediate or context, as the spec uses them.
  - The 2.0 address type `i32` is shown, and the `notes` say where 3.0
    changes it to `at`.
- **`feature`**: the proposal that added the instruction. Some changes do not
  add an instruction; these appear in `notes` instead:
  - multi-value only adds blocktype type indices;
  - ref-types adds call_indirect with a table index other than 0;
  - 3.0-memory64 and 3.0-multi-memory change immediates and types;
  - 3.0-extended-const changes which instructions are constant.
- **`traps`**: the message strings as in the tests (matched by prefix), with
  the condition. Two cases are not traps but are listed: call stack
  exhaustion (`assert_exhaustion`) and a `throw` escaping (`assert_exception`).
- **`notes`**: validation requirements with their messages, 3.0 changes, and
  pitfalls for an implementation in C.
