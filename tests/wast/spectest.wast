;; spectest.wast: the runner's spectest module and linker (§8.5, TE §4)
;;
;; The spectest exports with the values and limits the suite depends on;
;; one memory and one table per file, shared by every importer, growth
;; included, matched on their current sizes; the linker answering by
;; name whatever the requested kind; register; and the value encodings
;; of TE §2.4: externref payload 0, null references, NaN patterns and
;; signaling NaN bits. wabt's spectest-interp passes all of it.
;;
;; The NaN patterns are checked on bits that pass through a global, not
;; on arithmetic, so --canon, which requires every NaN pattern to match a
;; canonical NaN, does not apply (tests/CMakeLists.txt reads this line):
;; runner skips: canon
;;
;; This is free and unencumbered software released into the public domain.

;; The globals: 666, and 666.6 rounded to f32 and f64
(module
  (import "spectest" "global_i32" (global $i32 i32))
  (import "spectest" "global_i64" (global $i64 i64))
  (import "spectest" "global_f32" (global $f32 f32))
  (import "spectest" "global_f64" (global $f64 f64))
  (func (export "i32") (result i32) (global.get $i32))
  (func (export "i64") (result i64) (global.get $i64))
  (func (export "f32") (result i32) (i32.reinterpret_f32 (global.get $f32)))
  (func (export "f64") (result i64) (i64.reinterpret_f64 (global.get $f64))))
(assert_return (invoke "i32") (i32.const 666))
(assert_return (invoke "i64") (i64.const 666))
(assert_return (invoke "f32") (i32.const 0x4426a666))
(assert_return (invoke "f64") (i64.const 0x4084d4cccccccccd))

;; The print functions return nothing and change nothing
(module
  (import "spectest" "print" (func $p))
  (import "spectest" "print_i32" (func $pi32 (param i32)))
  (import "spectest" "print_i64" (func $pi64 (param i64)))
  (import "spectest" "print_f32" (func $pf32 (param f32)))
  (import "spectest" "print_f64" (func $pf64 (param f64)))
  (import "spectest" "print_i32_f32" (func $pif (param i32 f32)))
  (import "spectest" "print_f64_f64" (func $pff (param f64 f64)))
  (func (export "print") (result i32)
    (call $p)
    (call $pi32 (i32.const 1))
    (call $pi64 (i64.const 2))
    (call $pf32 (f32.const 3))
    (call $pf64 (f64.const 4))
    (call $pif (i32.const 5) (f32.const 6))
    (call $pff (f64.const 7) (f64.const 8))
    (i32.const 9)))
(assert_return (invoke "print") (i32.const 9))

;; The memory: 1 page, at most 2, one per file
(module $A
  (import "spectest" "memory" (memory 1 2))
  (func (export "store") (param i32 i32)
    (i32.store (local.get 0) (local.get 1)))
  (func (export "size") (result i32) (memory.size))
  (func (export "grow") (param i32) (result i32)
    (memory.grow (local.get 0))))
(module $B
  (import "spectest" "memory" (memory 1))
  (func (export "load") (param i32) (result i32) (i32.load (local.get 0))))
(invoke $A "store" (i32.const 100) (i32.const 0x12345678))
(assert_return (invoke $B "load" (i32.const 100)) (i32.const 0x12345678))
(assert_return (invoke $A "size") (i32.const 1))
(assert_trap (invoke $B "load" (i32.const 65536)) "out of bounds memory access")
(assert_unlinkable
  (module (import "spectest" "memory" (memory 2)))
  "incompatible import type")
(assert_unlinkable
  (module (import "spectest" "memory" (memory 1 1)))
  "incompatible import type")
(module (import "spectest" "memory" (memory 0 3)))
(assert_return (invoke $A "grow" (i32.const 1)) (i32.const 1))
(assert_return (invoke $A "grow" (i32.const 1)) (i32.const -1))
(assert_return (invoke $A "size") (i32.const 2))
;; Grown, it links as 2 pages, and every importer sees the new page
(module (import "spectest" "memory" (memory 2)))
(assert_return (invoke $B "load" (i32.const 65536)) (i32.const 0))
(assert_return (invoke $B "load" (i32.const 100)) (i32.const 0x12345678))

;; The table: funcref, 10 to 20 elements, one per file
(module $T
  (import "spectest" "table" (table 10 20 funcref))
  (elem declare func $f)
  (func $f (result i32) (i32.const 42))
  (func (export "set") (table.set (i32.const 3) (ref.func $f)))
  (func (export "size") (result i32) (table.size))
  (func (export "grow") (param i32) (result i32)
    (table.grow (ref.null func) (local.get 0))))
(module $U
  (import "spectest" "table" (table 10 funcref))
  (type $r (func (result i32)))
  (func (export "call") (param i32) (result i32)
    (call_indirect (type $r) (local.get 0)))
  (func (export "isnull") (param i32) (result i32)
    (ref.is_null (table.get (local.get 0)))))
(assert_return (invoke $U "isnull" (i32.const 3)) (i32.const 1))
(invoke $T "set")
(assert_return (invoke $U "isnull" (i32.const 3)) (i32.const 0))
(assert_return (invoke $U "call" (i32.const 3)) (i32.const 42))
(assert_trap (invoke $U "call" (i32.const 4)) "uninitialized element")
(assert_trap (invoke $U "call" (i32.const 10)) "undefined element")
(assert_return (invoke $T "size") (i32.const 10))
(assert_unlinkable
  (module (import "spectest" "table" (table 11 funcref)))
  "incompatible import type")
(assert_unlinkable
  (module (import "spectest" "table" (table 10 15 funcref)))
  "incompatible import type")
(module (import "spectest" "table" (table 0 30 funcref)))
(assert_return (invoke $T "grow" (i32.const 10)) (i32.const 10))
(assert_return (invoke $T "grow" (i32.const 1)) (i32.const -1))
(assert_return (invoke $T "size") (i32.const 20))
(assert_return (invoke $U "call" (i32.const 3)) (i32.const 42))
(assert_trap (invoke $U "call" (i32.const 19)) "uninitialized element")

;; Unknown names; the linker returns a name's object whatever the kind
(assert_unlinkable
  (module (import "spectest" "unknown" (func)))
  "unknown import")
(assert_unlinkable
  (module (import "spectest" "memory" (func)))
  "incompatible import type")
(assert_unlinkable
  (module (import "spectest" "print" (global i32)))
  "incompatible import type")
(assert_unlinkable
  (module (import "spectest" "table" (memory 1)))
  "incompatible import type")
(assert_unlinkable
  (module (import "spectest" "global_i32" (global (mut i32))))
  "incompatible import type")
(assert_unlinkable
  (module (import "spectest" "global_i32" (global i64)))
  "incompatible import type")
(assert_unlinkable
  (module (import "spectest" "print_i32" (func (param i64))))
  "incompatible import type")

;; register makes a ready instance's exports importable
(module $R
  (func (export "f") (result i32) (i32.const 5))
  (global (export "g") i32 (i32.const 6)))
(register "R" $R)
(module
  (import "R" "f" (func $f (result i32)))
  (import "R" "g" (global $g i32))
  (func (export "sum") (result i32) (i32.add (call $f) (global.get $g))))
(assert_return (invoke "sum") (i32.const 11))
(assert_return (get $R "g") (i32.const 6))
(assert_unlinkable (module (import "R" "h" (func))) "unknown import")

;; A start function that traps fails the instance, and leaves the
;; current one as it was
(assert_trap
  (module
    (func $boom unreachable)
    (func (export "sum") (result i32) (i32.const 0))
    (start $boom))
  "unreachable")
(assert_return (invoke "sum") (i32.const 11))

;; References: externref payload 0 is not null
(module
  (func (export "id") (param externref) (result externref) (local.get 0))
  (func (export "isnull") (param externref) (result i32)
    (ref.is_null (local.get 0)))
  (func (export "nullfunc") (result funcref) (ref.null func)))
(assert_return (invoke "id" (ref.extern 0)) (ref.extern 0))
(assert_return (invoke "id" (ref.extern 7)) (ref.extern 7))
(assert_return (invoke "id" (ref.null extern)) (ref.null extern))
(assert_return (invoke "isnull" (ref.extern 0)) (i32.const 0))
(assert_return (invoke "isnull" (ref.null extern)) (i32.const 1))
(assert_return (invoke "nullfunc") (ref.null func))

;; NaN patterns, and exact NaN bits through the API
(module
  (func (export "f32") (param i32) (result f32)
    (f32.reinterpret_i32 (local.get 0)))
  (func (export "f64") (param i64) (result f64)
    (f64.reinterpret_i64 (local.get 0)))
  (func (export "bits32") (param f32) (result i32)
    (i32.reinterpret_f32 (local.get 0))))
(assert_return (invoke "f32" (i32.const 0x7fc00000)) (f32.const nan:canonical))
(assert_return (invoke "f32" (i32.const 0xffc00000)) (f32.const nan:canonical))
(assert_return (invoke "f32" (i32.const 0x7fc00001)) (f32.const nan:arithmetic))
(assert_return (invoke "f32" (i32.const 0xffe00000)) (f32.const nan:arithmetic))
(assert_return (invoke "f32" (i32.const 0x7fa00000)) (f32.const nan:0x200000))
(assert_return (invoke "f32" (i32.const 0xff800001)) (f32.const -nan:0x1))
(assert_return (invoke "f32" (i32.const 0x80000000)) (f32.const -0x0p+0))
(assert_return (invoke "f64" (i64.const 0x7ff8000000000001))
               (f64.const nan:arithmetic))
(assert_return (invoke "f64" (i64.const 0x7ff0000000000001))
               (f64.const nan:0x1))
(assert_return (invoke "bits32" (f32.const nan:0x200000)) (i32.const 0x7fa00000))
(assert_return (invoke "bits32" (f32.const -nan)) (i32.const 0xffc00000))
