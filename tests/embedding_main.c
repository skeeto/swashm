// embedding_main.c: run the C blocks of doc/embedding.md, not only
// compile them (the doc-embedding-run CTest)
//
// embedding.cmake extracts the guide's blocks into embedding.c, which
// this file includes. Each recipe then runs on a small module, built
// with wat2wasm and the 2.0 flags from the wat beside its bytes:
// runonce, loadsized and the sandbox, sizedstore, runquanta against a
// bulk operation larger than its budget and beside an exec that takes the
// room its call needs, hostpair in one grant of fuel and in small ones,
// hostprint and report, hostforeach, hostfail (under runquanta, too), the
// memory hooks (mmap or VirtualAlloc, and the buffer pool), on POSIX
// calltimed, loaddebug, tracehook, tracecall and breakat (M14), and M16's
// siteinfunc, suspendhook, showstop, debugrun, starthook,
// instantiatebreaking, printval, printgc and faulthook (dbgwasm, and
// gcwasm from wasm-tools parse). Prints what the recipes print, then a
// count of the checks; exits nonzero if any failed.
//
// This is free and unencumbered software released into the public domain.
#include "embedding.c"

static int checks;
static int failures;

#define EXPECT(c)                                                           \
    do {                                                                    \
        checks++;                                                           \
        if (!(c)) {                                                         \
            failures++;                                                     \
            fprintf(stderr, "%s:%d: EXPECT(%s)\n", __FILE__, __LINE__, #c); \
        }                                                                   \
    } while (0)

// (func (export "f") (param i32) (result i32) local.get 0 local.get 0
//   i32.mul)
static unsigned char squarewasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x06, 0x01, 0x60,
    0x01, 0x7f, 0x01, 0x7f, 0x03, 0x02, 0x01, 0x00, 0x07, 0x05, 0x01, 0x01,
    0x66, 0x00, 0x00, 0x0a, 0x09, 0x01, 0x07, 0x00, 0x20, 0x00, 0x20, 0x00,
    0x6c, 0x0b, 0x00, 0x0a, 0x04, 0x6e, 0x61, 0x6d, 0x65, 0x02, 0x03, 0x01,
    0x00, 0x00,
};

// (import "env" "fail" (func $fail (param i32)))
// (import "env" "failed" (tag $t (param i32)))
// (func $deep (param $depth i32) (param $code i32)
//   (if (local.get $depth)
//     (then (call $deep (i32.sub (local.get $depth) (i32.const 1))
//                       (local.get $code)))
//     (else (call $fail (local.get $code)))))
// (func (export "run") (param $n i32) (result i32) (local $sum i32)
//   (loop $l
//     (block $c (result i32)
//       (try_table (catch $t $c) (call $deep (i32.const 40) (local.get $n)))
//       (unreachable))
//     (local.set $sum (i32.add (local.get $sum)))
//     (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1)))))
//   (local.get $sum)), by
// wasm-tools parse
static unsigned char failwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x0f, 0x03, 0x60,
    0x01, 0x7f, 0x00, 0x60, 0x02, 0x7f, 0x7f, 0x00, 0x60, 0x01, 0x7f, 0x01,
    0x7f, 0x02, 0x1a, 0x02, 0x03, 0x65, 0x6e, 0x76, 0x04, 0x66, 0x61, 0x69,
    0x6c, 0x00, 0x00, 0x03, 0x65, 0x6e, 0x76, 0x06, 0x66, 0x61, 0x69, 0x6c,
    0x65, 0x64, 0x04, 0x00, 0x00, 0x03, 0x03, 0x02, 0x01, 0x02, 0x07, 0x07,
    0x01, 0x03, 0x72, 0x75, 0x6e, 0x00, 0x02, 0x0a, 0x40, 0x02, 0x15, 0x00,
    0x20, 0x00, 0x04, 0x40, 0x20, 0x00, 0x41, 0x01, 0x6b, 0x20, 0x01, 0x10,
    0x01, 0x05, 0x20, 0x01, 0x10, 0x00, 0x0b, 0x0b, 0x28, 0x01, 0x01, 0x7f,
    0x03, 0x40, 0x02, 0x7f, 0x1f, 0x40, 0x01, 0x00, 0x00, 0x00, 0x41, 0x28,
    0x20, 0x00, 0x10, 0x01, 0x0b, 0x00, 0x0b, 0x20, 0x01, 0x6a, 0x21, 0x01,
    0x20, 0x00, 0x41, 0x01, 0x6b, 0x22, 0x00, 0x0d, 0x00, 0x0b, 0x20, 0x01,
    0x0b, 0x00, 0x41, 0x04, 0x6e, 0x61, 0x6d, 0x65, 0x01, 0x0d, 0x02, 0x00,
    0x04, 0x66, 0x61, 0x69, 0x6c, 0x01, 0x04, 0x64, 0x65, 0x65, 0x70, 0x02,
    0x1a, 0x02, 0x01, 0x02, 0x00, 0x05, 0x64, 0x65, 0x70, 0x74, 0x68, 0x01,
    0x04, 0x63, 0x6f, 0x64, 0x65, 0x02, 0x02, 0x00, 0x01, 0x6e, 0x01, 0x03,
    0x73, 0x75, 0x6d, 0x03, 0x09, 0x01, 0x02, 0x02, 0x00, 0x01, 0x6c, 0x01,
    0x01, 0x63, 0x0b, 0x04, 0x01, 0x00, 0x01, 0x74,
};

// (type $b (array (mut i8)))  (type $s (struct))
// (func (export "arrays") (param $n i32)      ;; n of 1 MiB, each dropped
//   (loop
//     (drop (array.new_default $b (i32.const 1048576)))
//     (br_if 0 (local.tee $n (i32.sub (local.get $n) (i32.const 1))))))
// (func (export "struct") (drop (struct.new $s))), by wasm-tools parse
static unsigned char sharewasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x0d, 0x04, 0x5e,
    0x78, 0x01, 0x5f, 0x00, 0x60, 0x01, 0x7f, 0x00, 0x60, 0x00, 0x00, 0x03,
    0x03, 0x02, 0x02, 0x03, 0x07, 0x13, 0x02, 0x06, 0x61, 0x72, 0x72, 0x61,
    0x79, 0x73, 0x00, 0x00, 0x06, 0x73, 0x74, 0x72, 0x75, 0x63, 0x74, 0x00,
    0x01, 0x0a, 0x20, 0x02, 0x17, 0x00, 0x03, 0x40, 0x41, 0x80, 0x80, 0xc0,
    0x00, 0xfb, 0x07, 0x00, 0x1a, 0x20, 0x00, 0x41, 0x01, 0x6b, 0x22, 0x00,
    0x0d, 0x00, 0x0b, 0x0b, 0x06, 0x00, 0xfb, 0x00, 0x01, 0x1a, 0x0b,
};

// (import "env" "pair" (func $pair))
// (import "env" "make" (func $make (param i32)))
// (tag (export "tag") (param i64 i64))
// (func $spin (param $n i32)
//   (loop (br_if 0 (local.tee $n (i32.sub (local.get $n) (i32.const 1))))))
// (func (export "a")
//   (call $spin (i32.const 19985)) (call $make (i32.const 2500)))
// (func (export "b")
//   (call $spin (i32.const 19985)) (call $make (i32.const 0)))
// (func (export "run")
//   (call $pair) (call $pair) (block (br_if 0 (i32.const 0)))), by
// wasm-tools parse and strip -a. a and b each need nearly 100,000 units
static unsigned char pairwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x0d, 0x03, 0x60,
    0x00, 0x00, 0x60, 0x01, 0x7f, 0x00, 0x60, 0x02, 0x7e, 0x7e, 0x00, 0x02,
    0x17, 0x02, 0x03, 0x65, 0x6e, 0x76, 0x04, 0x70, 0x61, 0x69, 0x72, 0x00,
    0x00, 0x03, 0x65, 0x6e, 0x76, 0x04, 0x6d, 0x61, 0x6b, 0x65, 0x00, 0x01,
    0x03, 0x05, 0x04, 0x01, 0x00, 0x00, 0x00, 0x0d, 0x03, 0x01, 0x00, 0x02,
    0x07, 0x15, 0x04, 0x03, 0x74, 0x61, 0x67, 0x04, 0x00, 0x01, 0x61, 0x00,
    0x03, 0x01, 0x62, 0x00, 0x04, 0x03, 0x72, 0x75, 0x6e, 0x00, 0x05, 0x0a,
    0x39, 0x04, 0x0e, 0x00, 0x03, 0x40, 0x20, 0x00, 0x41, 0x01, 0x6b, 0x22,
    0x00, 0x0d, 0x00, 0x0b, 0x0b, 0x0d, 0x00, 0x41, 0x91, 0x9c, 0x01, 0x10,
    0x02, 0x41, 0xc4, 0x13, 0x10, 0x01, 0x0b, 0x0c, 0x00, 0x41, 0x91, 0x9c,
    0x01, 0x10, 0x02, 0x41, 0x00, 0x10, 0x01, 0x0b, 0x0d, 0x00, 0x10, 0x00,
    0x10, 0x00, 0x02, 0x40, 0x41, 0x00, 0x0d, 0x00, 0x0b, 0x0b,
};

// (import "env" "print" (func (param i32 i32)))
// (func (export "f") (param i32) (result i32) local.get 0)
static unsigned char needswasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x0b, 0x02, 0x60,
    0x02, 0x7f, 0x7f, 0x00, 0x60, 0x01, 0x7f, 0x01, 0x7f, 0x02, 0x0d, 0x01,
    0x03, 0x65, 0x6e, 0x76, 0x05, 0x70, 0x72, 0x69, 0x6e, 0x74, 0x00, 0x00,
    0x03, 0x02, 0x01, 0x01, 0x07, 0x05, 0x01, 0x01, 0x66, 0x00, 0x01, 0x0a,
    0x06, 0x01, 0x04, 0x00, 0x20, 0x00, 0x0b, 0x00, 0x0c, 0x04, 0x6e, 0x61,
    0x6d, 0x65, 0x02, 0x05, 0x02, 0x00, 0x00, 0x01, 0x00,
};

// (memory 256) (func (export "f") (param i32) (result i32)
//   (memory.fill (i32.const 0) (i32.const 1) (i32.const 16777216))
//   local.get 0): one step that needs 2^19 fuel
static unsigned char fillwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x06, 0x01, 0x60,
    0x01, 0x7f, 0x01, 0x7f, 0x03, 0x02, 0x01, 0x00, 0x05, 0x04, 0x01, 0x00,
    0x80, 0x02, 0x07, 0x05, 0x01, 0x01, 0x66, 0x00, 0x00, 0x0a, 0x12, 0x01,
    0x10, 0x00, 0x41, 0x00, 0x41, 0x01, 0x41, 0x80, 0x80, 0x80, 0x08, 0xfc,
    0x0b, 0x00, 0x20, 0x00, 0x0b, 0x00, 0x0a, 0x04, 0x6e, 0x61, 0x6d, 0x65,
    0x02, 0x03, 0x01, 0x00, 0x00,
};

// (import "env" "print" (func $p (param i32 i32)))
// (memory 1) (data (i32.const 0) "hi\n")
// (func (export "hello") (param i32) (result i32)
//   i32.const 0 i32.const 3 call $p local.get 0)
// (func $bad (export "bad") (param i32) (result i32)
//   i32.const 0 i32.const 100000 call $p local.get 0)
// (func (export "spin") (param i32) (result i32) (loop br 0) local.get 0)
static unsigned char printwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x0b, 0x02, 0x60,
    0x02, 0x7f, 0x7f, 0x00, 0x60, 0x01, 0x7f, 0x01, 0x7f, 0x02, 0x0d, 0x01,
    0x03, 0x65, 0x6e, 0x76, 0x05, 0x70, 0x72, 0x69, 0x6e, 0x74, 0x00, 0x00,
    0x03, 0x04, 0x03, 0x01, 0x01, 0x01, 0x05, 0x03, 0x01, 0x00, 0x01, 0x07,
    0x16, 0x03, 0x05, 0x68, 0x65, 0x6c, 0x6c, 0x6f, 0x00, 0x01, 0x03, 0x62,
    0x61, 0x64, 0x00, 0x02, 0x04, 0x73, 0x70, 0x69, 0x6e, 0x00, 0x03, 0x0a,
    0x23, 0x03, 0x0a, 0x00, 0x41, 0x00, 0x41, 0x03, 0x10, 0x00, 0x20, 0x00,
    0x0b, 0x0c, 0x00, 0x41, 0x00, 0x41, 0xa0, 0x8d, 0x06, 0x10, 0x00, 0x20,
    0x00, 0x0b, 0x09, 0x00, 0x03, 0x40, 0x0c, 0x00, 0x0b, 0x20, 0x00, 0x0b,
    0x0b, 0x09, 0x01, 0x00, 0x41, 0x00, 0x0b, 0x03, 0x68, 0x69, 0x0a, 0x00,
    0x1b, 0x04, 0x6e, 0x61, 0x6d, 0x65, 0x01, 0x09, 0x02, 0x00, 0x01, 0x70,
    0x02, 0x03, 0x62, 0x61, 0x64, 0x02, 0x09, 0x04, 0x00, 0x00, 0x01, 0x00,
    0x02, 0x00, 0x03, 0x00,
};

// (import "env" "foreach" (func $fe (param i32)))
// (global $sum (mut i32) (i32.const 0))
// (func (export "visit") (param i32)
//   global.get $sum local.get 0 i32.add global.set $sum)
// (func (export "run") (param i32) (result i32)
//   i32.const 0 global.set $sum local.get 0 call $fe global.get $sum)
static unsigned char foreachwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x0a, 0x02, 0x60,
    0x01, 0x7f, 0x00, 0x60, 0x01, 0x7f, 0x01, 0x7f, 0x02, 0x0f, 0x01, 0x03,
    0x65, 0x6e, 0x76, 0x07, 0x66, 0x6f, 0x72, 0x65, 0x61, 0x63, 0x68, 0x00,
    0x00, 0x03, 0x03, 0x02, 0x00, 0x01, 0x06, 0x06, 0x01, 0x7f, 0x01, 0x41,
    0x00, 0x0b, 0x07, 0x0f, 0x02, 0x05, 0x76, 0x69, 0x73, 0x69, 0x74, 0x00,
    0x01, 0x03, 0x72, 0x75, 0x6e, 0x00, 0x02, 0x0a, 0x18, 0x02, 0x09, 0x00,
    0x23, 0x00, 0x20, 0x00, 0x6a, 0x24, 0x00, 0x0b, 0x0c, 0x00, 0x41, 0x00,
    0x24, 0x00, 0x20, 0x00, 0x10, 0x00, 0x23, 0x00, 0x0b, 0x00, 0x1d, 0x04,
    0x6e, 0x61, 0x6d, 0x65, 0x01, 0x05, 0x01, 0x00, 0x02, 0x66, 0x65, 0x02,
    0x07, 0x03, 0x00, 0x00, 0x01, 0x00, 0x02, 0x00, 0x07, 0x06, 0x01, 0x00,
    0x03, 0x73, 0x75, 0x6d,
};

// (memory (export "m") 1 100)
// (func (export "f") (param i32) (result i32) local.get 0 memory.grow)
static unsigned char growwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x06, 0x01, 0x60,
    0x01, 0x7f, 0x01, 0x7f, 0x03, 0x02, 0x01, 0x00, 0x05, 0x04, 0x01, 0x01,
    0x01, 0x64, 0x07, 0x09, 0x02, 0x01, 0x6d, 0x02, 0x00, 0x01, 0x66, 0x00,
    0x00, 0x0a, 0x08, 0x01, 0x06, 0x00, 0x20, 0x00, 0x40, 0x00, 0x0b, 0x00,
    0x0a, 0x04, 0x6e, 0x61, 0x6d, 0x65, 0x02, 0x03, 0x01, 0x00, 0x00,
};

// (global $g (mut i32) (i32.const 0))
// (func $start i32.const 5 global.set $g) (start $start)
// (func $sum (export "sum") (param i32) (result i32) (local i32)
//   block local.get 0 i32.eqz br_if 0
//     loop local.get 1 local.get 0 i32.add local.set 1
//       local.get 0 i32.const 1 i32.sub local.tee 0 br_if 0 end
//   end local.get 1 global.get $g i32.add)
// (func $dead (export "dead") (result i32)
//   i32.const 1 return i32.const 2 drop)
// (func (export "g") (result i32) global.get $g)
// The code section's payload at 0x3f; start's global.set at 0x44; sum's
// entry at 0x47, its block at 0x4b, loop at 0x52 and the loop's first
// instruction at 0x54; dead's dead i32.const 2 at 0x71, g's global.get
// at 0x77.
static unsigned char dbgwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x0d, 0x03, 0x60,
    0x00, 0x00, 0x60, 0x01, 0x7f, 0x01, 0x7f, 0x60, 0x00, 0x01, 0x7f, 0x03,
    0x05, 0x04, 0x00, 0x01, 0x02, 0x02, 0x06, 0x06, 0x01, 0x7f, 0x01, 0x41,
    0x00, 0x0b, 0x07, 0x12, 0x03, 0x03, 0x73, 0x75, 0x6d, 0x00, 0x01, 0x04,
    0x64, 0x65, 0x61, 0x64, 0x00, 0x02, 0x01, 0x67, 0x00, 0x03, 0x08, 0x01,
    0x00, 0x0a, 0x3b, 0x04, 0x06, 0x00, 0x41, 0x05, 0x24, 0x00, 0x0b, 0x24,
    0x01, 0x01, 0x7f, 0x02, 0x40, 0x20, 0x00, 0x45, 0x0d, 0x00, 0x03, 0x40,
    0x20, 0x01, 0x20, 0x00, 0x6a, 0x21, 0x01, 0x20, 0x00, 0x41, 0x01, 0x6b,
    0x22, 0x00, 0x0d, 0x00, 0x0b, 0x0b, 0x20, 0x01, 0x23, 0x00, 0x6a, 0x0b,
    0x08, 0x00, 0x41, 0x01, 0x0f, 0x41, 0x02, 0x1a, 0x0b, 0x04, 0x00, 0x23,
    0x00, 0x0b, 0x00, 0x2b, 0x04, 0x6e, 0x61, 0x6d, 0x65, 0x01, 0x13, 0x03,
    0x00, 0x05, 0x73, 0x74, 0x61, 0x72, 0x74, 0x01, 0x03, 0x73, 0x75, 0x6d,
    0x02, 0x04, 0x64, 0x65, 0x61, 0x64, 0x02, 0x09, 0x04, 0x00, 0x00, 0x01,
    0x00, 0x02, 0x00, 0x03, 0x00, 0x07, 0x04, 0x01, 0x00, 0x01, 0x67,
};

// wasm-tools parse, GC:
// (type $pt (struct (field $x (mut i32)) (field $y i8)
//   (field $next (ref null $pt))))
// (type $bytes (array (mut i16)))
// (func $make (export "make") (result (ref null $pt))
//   (struct.new $pt (i32.const 7) (i32.const 200)
//     (struct.new $pt (i32.const -1) (i32.const 1) (ref.null $pt))))
// (func (export "boom") (local $p (ref null $pt)) (local $a (ref null $bytes))
//   (local.set $p (call $make))
//   (local.set $a (array.new $bytes (i32.const 65535) (i32.const 3)))
//   unreachable)
static unsigned char gcwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x15, 0x04, 0x5f,
    0x03, 0x7f, 0x01, 0x78, 0x00, 0x63, 0x00, 0x00, 0x5e, 0x77, 0x01, 0x60,
    0x00, 0x01, 0x63, 0x00, 0x60, 0x00, 0x00, 0x03, 0x03, 0x02, 0x02, 0x03,
    0x07, 0x0f, 0x02, 0x04, 0x6d, 0x61, 0x6b, 0x65, 0x00, 0x00, 0x04, 0x62,
    0x6f, 0x6f, 0x6d, 0x00, 0x01, 0x0a, 0x2e, 0x02, 0x13, 0x00, 0x41, 0x07,
    0x41, 0xc8, 0x01, 0x41, 0x7f, 0x41, 0x01, 0xd0, 0x00, 0xfb, 0x00, 0x00,
    0xfb, 0x00, 0x00, 0x0b, 0x18, 0x02, 0x01, 0x63, 0x00, 0x01, 0x63, 0x01,
    0x10, 0x00, 0x21, 0x00, 0x41, 0xff, 0xff, 0x03, 0x41, 0x03, 0xfb, 0x06,
    0x01, 0x21, 0x01, 0x00, 0x0b, 0x00, 0x38, 0x04, 0x6e, 0x61, 0x6d, 0x65,
    0x01, 0x07, 0x01, 0x00, 0x04, 0x6d, 0x61, 0x6b, 0x65, 0x02, 0x09, 0x01,
    0x01, 0x02, 0x00, 0x01, 0x70, 0x01, 0x01, 0x61, 0x04, 0x0c, 0x02, 0x00,
    0x02, 0x70, 0x74, 0x01, 0x05, 0x62, 0x79, 0x74, 0x65, 0x73, 0x0a, 0x0f,
    0x01, 0x00, 0x03, 0x00, 0x01, 0x78, 0x01, 0x01, 0x79, 0x02, 0x04, 0x6e,
    0x65, 0x78, 0x74,
};

#define WASM(a) wasmstr(a, sizeof(a))

static swashm_Str wasmstr(unsigned char *data, size_t len)
{
    swashm_Str s = {data, (swashm_Size)len};
    return s;
}

static swashm_Func *exportfn(swashm_Instance *inst, char const *name)
{
    swashm_Str    s = {(unsigned char *)name, (swashm_Size)strlen(name)};
    swashm_Extern e = swashm_export(inst, s);
    return e.kind==SWASHM_EXTERN_FUNC ? e.as.func : 0;
}

static swashm_Val i32val(int v)
{
    swashm_Val r;
    memset(&r, 0, sizeof(r));
    r.type   = SWASHM_I32;
    r.as.i32 = v;
    return r;
}

// runonce with a module of its own, and one with imports it can't give
static void testrunonce(void)
{
    static char  permmem[1<<20];
    swashm_Arena perm    = {permmem, permmem + sizeof(permmem)};
    swashm_Arena scratch = {0, 0};
    swashm_Size  len     = 8<<20;
    char        *mem     = malloc((size_t)len);
    swashm_Arena region  = {mem, mem + len};
    EXPECT(mem);
    if (!mem) {
        return;
    }
    EXPECT(runonce(&perm, scratch, WASM(squarewasm), &region, "f", 7) == 0);
    region.beg = mem;
    region.end = mem + len;
    EXPECT(runonce(&perm, scratch, WASM(needswasm), &region, "f", 7) ==
           SWASHM_BADCALL);
    free(mem);
}

// sizedstore: a region of exactly the bounds' sum holds the store, an
// exec and the instance, and a hundred thousand calls need nothing more
static void testsized(void)
{
    Loaded     ld = loadsized(WASM(squarewasm));
    SizedStore ss;
    memset(&ss, 0, sizeof(ss));
    if (ld.module) {
        ss = sizedstore(ld.module, 1024);
    }
    EXPECT(ss.store && ss.exec && ss.inst);
    if (!ss.inst) {
        free(ss.mem);
        free(ld.mem);
        return;
    }
    swashm_Func *f      = exportfn(ss.inst, "f");
    int          failed = 0;
    for (int i = 0; i < 100000; i++) {
        swashm_Val a = i32val(i & 0xff);
        swashm_Val v;
        swashm_Result r = swashm_call(ss.exec, f, &a, 1, &v, 1);
        failed += r.status!=SWASHM_OK || v.as.i32!=(i&0xff)*(i&0xff);
    }
    EXPECT(!failed);
    free(ss.mem);
    free(ld.mem);
}

// A host function that stops for fuel without saying how much it needs,
// but not forever, or a recipe that never gives up would never end
static int hoststall(swashm_Call *call)
{
    return ++*(int *)call->user<1000 ? SWASHM_OUTOFFUEL : SWASHM_OK;
}

// One with user[0] pieces of work, 100 units each, that goes on from where
// it was, user[1], and so needs less than its stop's need
static int hostpieces(swashm_Call *call)
{
    int *user = call->user;
    for (; user[1] < user[0]; user[1]++) {
        int status = swashm_charge(call, 100);
        if (status) {
            return status;
        }
    }
    return SWASHM_OK;
}

// runquanta keeps to its budget even when one step needs more than a
// quantum, or doesn't say what it needs, and finishes the call when the
// budget allows
static void testrunquanta(void)
{
    Loaded  ld = loadsized(WASM(fillwasm));
    Sandbox sb = newsandbox(80<<20, 1024);
    EXPECT(ld.module && sb.store);
    if (!ld.module || !sb.store) {
        return;
    }
    swashm_Exec  *x = swashm_newexec(sb.store, 0);
    swashm_Result r = swashm_instantiate(x, ld.module, 0, 0);
    EXPECT(r.status == SWASHM_OK);
    if (!r.instance) {
        return;
    }
    swashm_Func *f   = exportfn(r.instance, "f");
    swashm_Str   mem = swashm_membytes(swashm_memoryof(r.instance, 0));
    swashm_Val   a   = i32val(5);
    swashm_Val   v;
    EXPECT(runquanta(x, f, &a, 1, &v, 1, 1000, 10000) == SWASHM_OUTOFFUEL);
    EXPECT(mem.data[0] == 0);           // the fill was never paid for
    swashm_setfuel(x, SWASHM_FUELMAX);
    swashm_Result idle = swashm_call(x, exportfn(r.instance, "f"), &a, 1,
                                     &v, 1);
    EXPECT(idle.status==SWASHM_OK && v.as.i32==5);  // abandoned: idle
    mem.data[0] = 0;
    v = i32val(0);
    EXPECT(runquanta(x, f, &a, 1, &v, 1, 1000, 1<<20) == SWASHM_OK);
    EXPECT(v.as.i32==5 && mem.data[0]==1 && mem.data[(1<<24)-1]==1);
    int calls = 0;
    f = swashm_newfunc(sb.store, swashm_newfunctype(sb.store, 0, 0, 0, 0),
                       hoststall, &calls);
    EXPECT(runquanta(x, f, 0, 0, 0, 0, 1000, 10000) == SWASHM_OUTOFFUEL);
    EXPECT(calls == 10);
    calls = 0;                          // a quantum of nothing ends it, too
    EXPECT(runquanta(x, f, 0, 0, 0, 0, 0, 10000) == SWASHM_OUTOFFUEL);
    EXPECT(calls == 1);

    // need may be more than the rest of the budget, though the work isn't.
    // So the call goes on until that is used up
    int user[2] = {10000, 0};
    f = swashm_newfunc(sb.store, swashm_newfunctype(sb.store, 0, 0, 0, 0),
                       hostpieces, user);
    EXPECT(runquanta(x, f, 0, 0, 0, 0, 10000, 1250000) == SWASHM_OK);
    EXPECT(user[1] == 10000);
    user[1] = 0;
    EXPECT(runquanta(x, f, 0, 0, 0, 0, 10000, 900000) == SWASHM_OUTOFFUEL);
    EXPECT(user[1]>8900 && user[1]<=9000);
    freesandbox(&sb);
    free(ld.mem);
}

// What runquanta runs between two turns: embedding.cmake puts a call of
// this in its comment's place
static struct {
    swashm_Exec *x;
    swashm_Func *f;
    int          runs;
} other;

void otherwork(void)
{
    if (other.x) {
        EXPECT(swashm_call(other.x, other.f, 0, 0, 0, 0).status==SWASHM_OK);
        other.runs++;
    }
}

// Each turn of runquanta gets on, though before it another exec takes the
// room that the call needs: 20 arrays at 2^15 units each, in as many turns
// of a quantum and that much
static void testshare(void)
{
    Loaded  ld = loadsized(WASM(sharewasm));
    Sandbox sb = newsandbox(16<<20, 16);
    EXPECT(ld.module && sb.store);
    if (!ld.module || !sb.store) {
        return;
    }
    swashm_Exec  *x = swashm_newexec(sb.store, 0);
    swashm_Result r = swashm_instantiate(x, ld.module, 0, 0);
    EXPECT(r.status == SWASHM_OK);
    if (!r.instance) {
        return;
    }
    swashm_Val a = i32val(20);
    other.x = swashm_newexec(sb.store, 0);
    other.f = exportfn(r.instance, "struct");
    EXPECT(runquanta(x, exportfn(r.instance, "arrays"), &a, 1, 0, 0, 1000,
                     20*(1000 + (1<<15))) == SWASHM_OK);
    EXPECT(other.runs == 19);           // between the turns
    other.x = 0;
    freesandbox(&sb);
    free(ld.mem);
}

typedef struct {
    swashm_Store *store;
    int           pairs;                // hostpair's calls that had fuel
    int           ends[2];              // calls that a and b got to make
} PairCount;

static int countpair(swashm_Call *call)
{
    PairCount *c = call->user;
    c->pairs += swashm_fuel(call->exec) > 0;
    return hostpair(call);
}

// make(n): n exceptions, garbage at once, whose collections the exec pays
// for when this returns. a asks for some, b for none
static int hostmake(swashm_Call *call)
{
    PairCount    *c   = call->user;
    int           n   = (int)call->slots[0];
    swashm_Extern tag = swashm_export(call->caller, swashm_str("tag"));
    swashm_Val    v[2];
    memset(v, 0, sizeof(v));
    v[0].type = v[1].type = SWASHM_I64;
    c->ends[!n]++;
    for (int i = 0; i < n; i++) {
        if (!swashm_newexn(c->store, tag.as.tag, v, 2)) {
            return SWASHM_OOM;
        }
    }
    return SWASHM_OK;
}

// hostpair's nested calls each have their whole budget, so both get to
// their end whenever they run, though a leaves more to pay than the fuel
// that hostpair puts back, if the grants are small
static void testpair(void)
{
    Loaded  ld = loadsized(WASM(pairwasm));
    Sandbox sb = newsandbox(16<<20, 64);
    EXPECT(ld.module && sb.store);
    if (!ld.module || !sb.store) {
        return;
    }
    swashm_Exec  *x   = swashm_newexec(sb.store, 0);
    swashm_Type   i32 = SWASHM_I32;
    PairCount     c;
    swashm_Extern imports[2];
    memset(&c, 0, sizeof(c));
    c.store = sb.store;
    imports[0].kind    = SWASHM_EXTERN_FUNC;
    imports[0].as.func = swashm_newfunc(
        sb.store, swashm_newfunctype(sb.store, 0, 0, 0, 0), countpair, &c);
    imports[1].kind    = SWASHM_EXTERN_FUNC;
    imports[1].as.func = swashm_newfunc(
        sb.store, swashm_newfunctype(sb.store, &i32, 1, 0, 0), hostmake, &c);
    swashm_Result r = swashm_instantiate(x, ld.module, imports, 2);
    EXPECT(r.status == SWASHM_OK);
    if (!r.instance) {
        return;
    }
    swashm_Func *run = exportfn(r.instance, "run");
    static long long grants[] = {SWASHM_FUELMAX, 0, 1000};
    for (int i = 0; i < 3; i++) {       // 0: just need, each time
        int stops = 0;
        c.pairs = c.ends[0] = c.ends[1] = 0;
        swashm_setfuel(x, grants[i]);
        r = swashm_call(x, run, 0, 0, 0, 0);
        for (; r.status==SWASHM_OUTOFFUEL && stops<10000; stops++) {
            swashm_setfuel(x, grants[i] ? swashm_fuel(x)+grants[i] : r.need);
            r = swashm_resume(x);
        }
        EXPECT(r.status == SWASHM_OK);
        EXPECT(i ? stops>0 : !stops);
        EXPECT(c.ends[0]==c.pairs && c.ends[1]==2);
        if (r.resumable) {
            swashm_abandon(x);
        }
    }

    // Grants of 100 alone would never cover what each run pays for a's
    // garbage, but runquanta gives need, too
    c.pairs = c.ends[0] = c.ends[1] = 0;
    EXPECT(runquanta(x, run, 0, 0, 0, 0, 100, 100000) == SWASHM_OK);
    EXPECT(c.pairs>2 && c.ends[0]==c.pairs && c.ends[1]==2);
    freesandbox(&sb);
    free(ld.mem);
}

// hostprint through instantiatewithprint, report after a trap and a
// stop, and hostforeach under runquanta
static void testhost(void)
{
    Loaded  lp = loadsized(WASM(printwasm));
    Loaded  lf = loadsized(WASM(foreachwasm));
    Sandbox sb = newsandbox(16<<20, 16);
    EXPECT(lp.module && lf.module && sb.store);
    if (!lp.module || !lf.module || !sb.store) {
        return;
    }
    swashm_Exec   *x = swashm_newexec(sb.store, 0);
    swashm_Extern  imports[1];
    swashm_Result  r = instantiatewithprint(x, sb.store, lp.module,
                                            imports, 1);
    EXPECT(r.status == SWASHM_OK);
    if (!r.instance) {
        return;
    }
    swashm_Instance *inst = r.instance;
    swashm_Val       a    = i32val(7);
    swashm_Val       v;
    r = swashm_call(x, exportfn(inst, "hello"), &a, 1, &v, 1);
    EXPECT(r.status==SWASHM_OK && v.as.i32==7);
    r = swashm_call(x, exportfn(inst, "bad"), &a, 1, &v, 1);
    EXPECT(r.status==SWASHM_TRAP && r.trap==SWASHM_TRAP_HOST);
    EXPECT(swashm_backtrace(x, 0, 0) == 2);
    report(x, r);
    swashm_setfuel(x, 0);
    r = swashm_call(x, exportfn(inst, "spin"), &a, 1, &v, 1);
    EXPECT(r.status==SWASHM_OUTOFFUEL && r.resumable);
    EXPECT(swashm_backtrace(x, 0, 0) == 1);
    report(x, r);
    swashm_abandon(x);
    swashm_setfuel(x, SWASHM_FUELMAX);

    // foreach: done in one quantum that covers all the visits, and in a
    // few times the fuel if quanta don't, as each turn pays for the visits
    // before it again (§5); abandoned within budget if that is too small
    swashm_Type      i32  = SWASHM_I32;
    swashm_FuncType *t    = swashm_newfunctype(sb.store, &i32, 1, 0, 0);
    swashm_Extern    fe;
    fe.kind    = SWASHM_EXTERN_FUNC;
    fe.as.func = swashm_newfunc(sb.store, t, hostforeach, 0);
    r = swashm_instantiate(x, lf.module, &fe, 1);
    EXPECT(r.status == SWASHM_OK);
    if (!r.instance) {
        return;
    }
    swashm_Func *run = exportfn(r.instance, "run");
    a = i32val(10);
    EXPECT(runquanta(x, run, &a, 1, &v, 1, 1<<16, 1<<20) == SWASHM_OK);
    EXPECT(v.as.i32 == 45);
    a = i32val(1000);
    swashm_setfuel(x, SWASHM_FUELMAX);
    EXPECT(swashm_call(x, run, &a, 1, &v, 1).status == SWASHM_OK);
    long long whole = SWASHM_FUELMAX - swashm_fuel(x);
    EXPECT(v.as.i32 == 499500);
    EXPECT(runquanta(x, run, &a, 1, &v, 1, 30, 8*whole) == SWASHM_OK);
    EXPECT(v.as.i32 > 499500);          // each rerun adds to the same sum
    EXPECT(runquanta(x, run, &a, 1, &v, 1, 30, whole-1) == SWASHM_OUTOFFUEL);

    // The same in the debugger's loop: turns that double, not one a visit
    Debuggee d;
    memset(&d, 0, sizeof(d));
    d.exec = x;
    r = debugrun(&d, run, &a, 1, &v, 1, 30);
    EXPECT(r.status==SWASHM_OK && v.as.i32>499500);
    EXPECT(!d.stops && d.slices>1 && d.slices<20);
    swashm_setfuel(x, SWASHM_FUELMAX);
    freesandbox(&sb);
    free(lp.mem);
    free(lf.mem);
}

// hostfail's exceptions, caught 40 frames up, under runquanta: a throw
// that a quantum can't pay goes on with the next one, so all of them take
// no more fuel than one grant would, and each is made once
static void testfail(void)
{
    Loaded  ld = loadsized(WASM(failwasm));
    Sandbox sb = newsandbox(16<<20, 64);
    EXPECT(ld.module && sb.store);
    if (!ld.module || !sb.store) {
        return;
    }
    swashm_Exec     *x   = swashm_newexec(sb.store, 0);
    swashm_Type      i32 = SWASHM_I32;
    swashm_FuncType *t   = swashm_newfunctype(sb.store, &i32, 1, 0, 0);
    FailTag          ft  = {sb.store, swashm_newtag(sb.store, t)};
    swashm_Extern    imports[2];
    imports[0].kind    = SWASHM_EXTERN_FUNC;
    imports[0].as.func = swashm_newfunc(sb.store, t, hostfail, &ft);
    imports[1].kind    = SWASHM_EXTERN_TAG;
    imports[1].as.tag  = ft.tag;
    swashm_Result r = swashm_instantiate(x, ld.module, imports, 2);
    EXPECT(r.status == SWASHM_OK);
    if (!r.instance) {
        return;
    }
    swashm_Func *run = exportfn(r.instance, "run");
    swashm_Val   a   = i32val(1000);
    swashm_Val   v;
    swashm_setfuel(x, SWASHM_FUELMAX);
    EXPECT(swashm_call(x, run, &a, 1, &v, 1).status == SWASHM_OK);
    long long whole = SWASHM_FUELMAX - swashm_fuel(x);
    EXPECT(v.as.i32 == 500500);
    static long long quanta[] = {1, 7, 30, 1000, 10000};
    for (int i = 0; i < 5; i++) {
        v = i32val(0);
        // Each turn's second grant replaces what the first left, which
        // is less than its need
        EXPECT(runquanta(x, run, &a, 1, &v, 1, quanta[i], 2*whole) ==
               SWASHM_OK);
        EXPECT(v.as.i32 == 500500);
        EXPECT(runquanta(x, run, &a, 1, &v, 1, quanta[i], whole-1) ==
               SWASHM_OUTOFFUEL);
    }
    freesandbox(&sb);
    free(ld.mem);
}

// A memory from a hook grows in place to its max, and no further
static void testhook(swashm_Store *s, swashm_Module *m, int max)
{
    swashm_Exec  *x = swashm_newexec(s, 0);
    swashm_Result r = swashm_instantiate(x, m, 0, 0);
    EXPECT(r.status == SWASHM_OK);
    if (!r.instance) {
        return;
    }
    swashm_Memory *m0   = swashm_memoryof(r.instance, 0);
    swashm_Func   *grow = exportfn(r.instance, "f");
    swashm_Str     mem  = swashm_membytes(m0);
    swashm_Val     a    = i32val(max - 1);
    swashm_Val     v;
    r = swashm_call(x, grow, &a, 1, &v, 1);
    EXPECT(r.status==SWASHM_OK && v.as.i32==1);
    swashm_Str grown = swashm_membytes(m0);
    EXPECT(grown.data==mem.data && grown.len==(swashm_Size)max<<16);
    EXPECT(grown.data[grown.len-1] == 0);
    grown.data[grown.len-1] = 1;
    a = i32val(1);
    r = swashm_call(x, grow, &a, 1, &v, 1);
    EXPECT(r.status==SWASHM_OK && v.as.i32==-1);
}

static void testhooks(void)
{
    Loaded ld = loadsized(WASM(growwasm));
    EXPECT(ld.module != 0);
    if (!ld.module) {
        return;
    }

    swashm_Config conf;
    memset(&conf, 0, sizeof(conf));
    #ifdef _WIN32
    conf.alloc = virtualhook;
    #else
    conf.alloc = mmaphook;
    #endif
    swashm_Size   len    = 8<<20;      // three execs
    char         *mem    = malloc((size_t)len);
    swashm_Arena  region = {mem, mem + len};
    swashm_Store *s      = mem ? swashm_newstore(&region, &conf) : 0;
    EXPECT(s != 0);
    if (s) {
        testhook(s, ld.module, 100);
        swashm_release(s);
    }

    // Two buffers of 4 pages: two memories, then OOM
    static char   bufs[2<<18];
    unsigned char used[2] = {0, 0};
    BufferPool    pool    = {bufs, used, 2, 4<<16};
    region.beg = mem;
    region.end = mem + len;
    s = mem ? newpoolstore(&region, &pool) : 0;
    EXPECT(s != 0);
    if (s) {
        testhook(s, ld.module, 4);
        testhook(s, ld.module, 4);
        swashm_Exec *x = swashm_newexec(s, 0);
        EXPECT(swashm_instantiate(x, ld.module, 0, 0).status == SWASHM_OOM);
        swashm_release(s);
        EXPECT(!used[0] && !used[1]);
    }
    free(mem);
    free(ld.mem);
}

#ifndef _WIN32
// calltimed resumes through a stale interrupt, and stops a spin
static void testcalltimed(void)
{
    Loaded  ld = loadsized(WASM(printwasm));
    Sandbox sb = newsandbox(16<<20, 16);
    EXPECT(ld.module && sb.store);
    if (!ld.module || !sb.store) {
        return;
    }
    swashm_Exec  *x = swashm_newexec(sb.store, 0);
    swashm_Extern imports[1];
    swashm_Result r = instantiatewithprint(x, sb.store, ld.module, imports, 1);
    EXPECT(r.status == SWASHM_OK);
    if (!r.instance) {
        return;
    }
    swashm_Instance *inst = r.instance;
    swashm_Val       a    = i32val(3);
    swashm_Val       v;
    swashm_interrupt(x);                // stale: no watchdog fired
    r = calltimed(x, exportfn(inst, "hello"), &a, 1, &v, 1, 60);
    EXPECT(r.status==SWASHM_OK && v.as.i32==3);
    r = calltimed(x, exportfn(inst, "spin"), &a, 1, &v, 1, 1);
    EXPECT(r.status == SWASHM_INTERRUPTED);
    r = swashm_call(x, exportfn(inst, "hello"), &a, 1, &v, 1);
    EXPECT(r.status == SWASHM_OK);      // abandoned: idle
    freesandbox(&sb);
    free(ld.mem);
}
#endif

// The debugging recipes on square: a trace stops at its four sites
// (three instructions and the end), a breakpoint at its first, and a
// refill pays a charge its fuel can't
static void testdebug(void)
{
    Loaded  ld = loaddebug(WASM(squarewasm));
    Sandbox sb = newsandbox(8<<20, 16);
    EXPECT(ld.module && sb.store);
    if (!ld.module || !sb.store) {
        free(ld.mem);
        free(sb.mem);
        return;
    }
    swashm_Exec     *x    = swashm_newexec(sb.store, 0);
    swashm_Result    r    = swashm_instantiate(x, ld.module, 0, 0);
    swashm_Instance *inst = r.instance;
    EXPECT(r.status == SWASHM_OK);
    if (!inst) {
        free(sb.mem);
        free(ld.mem);
        return;
    }
    swashm_Func *f = exportfn(inst, "f");

    swashm_Size len = SWASHM_LOAD_SCRATCH_FIXED + 4096;
    char       *mem = malloc((size_t)len);
    Tracer      t;
    memset(&t, 0, sizeof(t));
    t.scratch.beg = mem;
    t.scratch.end = mem + len;
    swashm_Val a = i32val(7);
    swashm_Val v;
    r = tracecall(x, &t, f, &a, 1, &v, 1);
    EXPECT(r.status==SWASHM_OK && v.as.i32==49 && t.sites==4 && !t.faults);

    // A breakpoint, then steps from it
    t.sites = 0;
    EXPECT(breakat(inst, 0));
    swashm_debughook(x, tracehook, &t);
    r = swashm_call(x, f, &a, 1, &v, 1);
    EXPECT(r.status==SWASHM_OK && v.as.i32==49 && t.sites==4);

    // Fuel for one unit only, refilled by the hook
    t.refill = 100;
    swashm_setfuel(x, 1);
    r = swashm_call(x, f, &a, 1, &v, 1);
    EXPECT(r.status==SWASHM_OK && v.as.i32==49);
    swashm_setfuel(x, SWASHM_FUELMAX);
    swashm_debughook(x, 0, 0);

    free(mem);
    free(sb.mem);
    free(ld.mem);
}

// M16's recipes on dbgwasm: a breakpoint in the start function
// suspends instantiate, also after a stop for fuel before the function's
// first site; siteinfunc clamps past dead code; the event loop
// suspends at a loop's first inner site on each iteration, at its own
// once per entry, and steps over from a breakpoint to every site a
// trace sees, also across fuel slices
static void testsuspend(void)
{
    Loaded  ld = loaddebug(WASM(dbgwasm));
    Sandbox sb = newsandbox(8<<20, 16);
    EXPECT(ld.module && sb.store);
    if (!ld.module || !sb.store) {
        free(ld.mem);
        free(sb.mem);
        return;
    }
    swashm_Module   *m      = ld.module;
    swashm_Exec     *x      = swashm_newexec(sb.store, 0);
    swashm_Size      off[1] = {0x44};
    StartBreaks      brk    = {m, off, 1, 0};
    swashm_setfuel(x, 0);
    swashm_Result    r      = instantiatebreaking(x, &brk, 0, 0);
    swashm_Instance *inst   = r.instance;
    EXPECT(r.status==SWASHM_OUTOFFUEL && r.resumable && !brk.instance);
    swashm_setfuel(x, SWASHM_FUELMAX);
    r = swashm_resume(x);
    EXPECT(r.status==SWASHM_DEBUGSTOP && r.resumable && r.instance==inst);
    if (!inst) {
        free(sb.mem);
        free(ld.mem);
        return;
    }
    swashm_Frame bt;
    EXPECT(brk.instance == inst);
    EXPECT(swashm_backtrace(x, &bt, 1)==1 && bt.offset==0x44);
    EXPECT(showstop(x) == 1);
    EXPECT(swashm_globalget(swashm_globalof(inst, 0)).as.i32 == 0);
    r = swashm_resume(x);
    EXPECT(r.status==SWASHM_OK && r.instance==inst);
    EXPECT(swashm_globalget(swashm_globalof(inst, 0)).as.i32 == 5);
    EXPECT(showstop(x) == 0);           // idle: no views
    swashm_debughook(x, 0, 0);

    swashm_DebugInfo info = swashm_debuginfo(m);
    EXPECT(info.code==0x3f && info.nfuncs==4 && !info.nfuncimports &&
           !info.startfunc);
    EXPECT(swashm_debugfuncat(m, 0x3f).funcidx == 0);
    EXPECT(swashm_debugfuncat(m, 0x47).funcidx == 1);
    EXPECT(swashm_debugsite(m, 0x71) == 0x77);  // the next function's
    EXPECT(siteinfunc(m, 0x71) == -1);
    EXPECT(siteinfunc(m, 0x6e) == 0x6e);
    EXPECT(swashm_debugsite(m, 0x52+1) == 0x54);

    swashm_Func *sum = exportfn(inst, "sum");
    swashm_Val   a   = i32val(3);
    swashm_Val   v;
    Debuggee     d;
    memset(&d, 0, sizeof(d));
    d.exec = x;
    EXPECT(swashm_debugmark(inst, 0x54, SWASHM_MARK_BREAK) == 0);
    r = debugrun(&d, sum, &a, 1, &v, 1, SWASHM_FUELMAX);
    EXPECT(r.status==SWASHM_OK && v.as.i32==11 && d.stops==3);
    EXPECT(swashm_debugmark(inst, 0x54, -1) == SWASHM_MARK_BREAK);

    d.stops = 0;
    swashm_debugmark(inst, 0x52, SWASHM_MARK_BREAK);
    r = debugrun(&d, sum, &a, 1, &v, 1, SWASHM_FUELMAX);
    EXPECT(r.status==SWASHM_OK && v.as.i32==11 && d.stops==4);

    d.stops  = 0;                       // slices of 5 between the stops
    d.slices = 0;
    swashm_debugmark(inst, 0x52, 0);
    r = debugrun(&d, sum, &a, 1, &v, 1, 5);
    EXPECT(r.status==SWASHM_OK && v.as.i32==11 && d.stops==3);
    EXPECT(d.slices>0 && !d.nested);

    // Step over from a breakpoint on sum's start: the trace's sites
    swashm_Size len = SWASHM_LOAD_SCRATCH_FIXED + 4096;
    char       *mem = malloc((size_t)len);
    Tracer      t;
    memset(&t, 0, sizeof(t));
    t.scratch.beg = mem;
    t.scratch.end = mem + len;
    swashm_setfuel(x, SWASHM_FUELMAX);
    r = tracecall(x, &t, sum, &a, 1, &v, 1);
    EXPECT(r.status==SWASHM_OK && v.as.i32==11 && t.sites>3);
    swashm_debugmark(inst, 0x54, 0);
    EXPECT(breakat(inst, 1));
    d.stops = 0;
    d.next  = 1;
    r = debugrun(&d, sum, &a, 1, &v, 1, SWASHM_FUELMAX);
    EXPECT(r.status==SWASHM_OK && v.as.i32==11 && d.stops==t.sites);
    swashm_setfuel(x, SWASHM_FUELMAX);

    free(mem);
    freesandbox(&sb);
    free(ld.mem);
}

// The GC readers on gcwasm: printgc on make's struct between calls, its
// fields' types, and faulthook printing boom's locals, a struct and an
// array, under the hook's lock
static void testgcread(void)
{
    Loaded  ld = loaddebug(WASM(gcwasm));
    Sandbox sb = newsandbox(16<<20, 16);
    EXPECT(ld.module && sb.store);
    if (!ld.module || !sb.store) {
        free(ld.mem);
        free(sb.mem);
        return;
    }
    swashm_Store    *s    = sb.store;
    swashm_Exec     *x    = swashm_newexec(s, 0);
    swashm_Result    r    = swashm_instantiate(x, ld.module, 0, 0);
    swashm_Instance *inst = r.instance;
    EXPECT(r.status == SWASHM_OK);
    if (!inst) {
        free(sb.mem);
        free(ld.mem);
        return;
    }
    swashm_Val v;
    r = swashm_call(x, exportfn(inst, "make"), 0, 0, &v, 1);
    EXPECT(r.status == SWASHM_OK);
    swashm_GcInfo info = swashm_gcinfo(s, v.as.ref);
    EXPECT(info.kind==SWASHM_GC_STRUCT && info.len==3);
    EXPECT(swashm_moduletypeof(inst, info.type) == 0);
    EXPECT(swashm_gcget(s, v.as.ref, 1).type == SWASHM_I32);
    EXPECT(swashm_gcget(s, v.as.ref, 1).as.i32 == 200);
    EXPECT(swashm_gcget(s, v.as.ref, 3).type == 0);
    EXPECT(swashm_typefield(s, info.type, 0).mut == 1);
    EXPECT(swashm_typefield(s, info.type, 1).type == SWASHM_I8);
    EXPECT(swashm_modulefield(ld.module, 1, 0).type == SWASHM_I16);
    EXPECT(printgc(s, inst, v.as.ref, 4) == 7);
    fputs("\n", stderr);

    FaultPrinter p = {s, 0};
    swashm_debughook(x, faulthook, &p);
    r = swashm_call(x, exportfn(inst, "boom"), 0, 0, 0, 0);
    EXPECT(r.status==SWASHM_TRAP && r.trap==SWASHM_TRAP_UNREACHABLE);
    EXPECT(p.values == 11);             // 7 and the array's 1 + 3
    swashm_debughook(x, 0, 0);

    freesandbox(&sb);
    free(ld.mem);
}

int main(void)
{
    testrunonce();
    testsized();
    testrunquanta();
    testshare();
    testpair();
    testhost();
    testfail();
    testhooks();
    #ifndef _WIN32
    testcalltimed();
    #endif
    testdebug();
    testsuspend();
    testgcread();
    printf("embedding: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
