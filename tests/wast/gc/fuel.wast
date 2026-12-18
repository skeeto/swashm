;; fuel.wast: what allocation and the bulk array operations cost
;;
;; runner: --level 3.0
;; runner skips: stress
;;
;; An allocation pays its object's bytes / 32, rounded down, on top of
;; its instruction (§11.8, M12's footprint: a struct's 4-byte header
;; then its fields packed, an array's 8-byte header then its elements,
;; the whole rounded up to 4); array.fill, array.copy,
;; array.init_data and array.init_elem pay n x the element's bytes / 32
;; after their bounds checks. Each case measures two runs of one
;; function that differ in a size alone, with swashm.fuel read before
;; and after (the reads' own regions are the same in both), so the
;; difference is the size's cost, however the common instructions are
;; counted:
;;   - struct.new_default of 4, 32, 64 and 1024 bytes: 0, 1, 2, 32;
;;   - struct.new of three i32 and an i64 (24 bytes) against four i64
;;     (36): 1;
;;   - array.new_default, array.new and array.new_data by length and
;;     element size, where rounding up to 4 and down to 32 both show;
;;   - array.init_elem by n, funcref elements 8 bytes each;
;;   - array.fill, array.copy and array.init_data by n, and a trap in
;;     the bounds checks, which pays no n.
;; The file allocates far less than 64 KiB between its measurements, so
;; no collection's debt adds to them; stress mode (every allocation
;; collects) is left out. Under --chunk each allocation may stop for
;; fuel and resume, paying the same. Then allocations across yields,
;; resumed to the same outcome.
;;
;; This is free and unencumbered software released into the public domain.

(module $m
  (import "swashm" "fuel" (func $fuel (result i64)))
  (import "swashm" "yield" (func $yield))
  (type $s8 (struct))
  (type $s32 (struct (field i64 i64 i64 i32)))
  (type $s64 (struct (field i64 i64 i64 i64 i64 i64 i64 i32)))
  (type $s1024 (struct (field v128 v128 v128 v128 v128 v128 v128 v128
                              v128 v128 v128 v128 v128 v128 v128 v128
                              v128 v128 v128 v128 v128 v128 v128 v128
                              v128 v128 v128 v128 v128 v128 v128 v128
                              v128 v128 v128 v128 v128 v128 v128 v128
                              v128 v128 v128 v128 v128 v128 v128 v128
                              v128 v128 v128 v128 v128 v128 v128 v128
                              v128 v128 v128 v128 v128 v128 v128 i64 i32)))
  (type $i3 (struct (field i32 i32 i32 i64)))
  (type $l3 (struct (field i64 i64 i64 i64)))
  (type $a8 (array (mut i8)))
  (type $a16 (array (mut i16)))
  (type $a64 (array (mut i64)))
  (type $aref (array (mut anyref)))
  (type $afn (array (mut funcref)))
  (memory 1)
  (data $d "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef")
  (elem $e func $f $f $f $f $f $f $f $f)
  (func $f)

  (func (export "s8") (result i64)
    (local $a i64) (local.set $a (call $fuel))
    (drop (struct.new_default $s8))
    (i64.sub (local.get $a) (call $fuel)))
  (func (export "s32") (result i64)
    (local $a i64) (local.set $a (call $fuel))
    (drop (struct.new_default $s32))
    (i64.sub (local.get $a) (call $fuel)))
  (func (export "s64") (result i64)
    (local $a i64) (local.set $a (call $fuel))
    (drop (struct.new_default $s64))
    (i64.sub (local.get $a) (call $fuel)))
  (func (export "s1024") (result i64)
    (local $a i64) (local.set $a (call $fuel))
    (drop (struct.new_default $s1024))
    (i64.sub (local.get $a) (call $fuel)))
  (func (export "i3") (result i64)
    (local $a i64) (local.set $a (call $fuel))
    (drop (struct.new $i3 (i32.const 1) (i32.const 2) (i32.const 3)
                       (i64.const 4)))
    (i64.sub (local.get $a) (call $fuel)))
  (func (export "l3") (result i64)
    (local $a i64) (local.set $a (call $fuel))
    (drop (struct.new $l3 (i64.const 1) (i64.const 2) (i64.const 3)
                       (i64.const 4)))
    (i64.sub (local.get $a) (call $fuel)))

  (func (export "new8") (param $n i32) (result i64)
    (local $a i64) (local.set $a (call $fuel))
    (drop (array.new_default $a8 (local.get $n)))
    (i64.sub (local.get $a) (call $fuel)))
  (func (export "new16") (param $n i32) (result i64)
    (local $a i64) (local.set $a (call $fuel))
    (drop (array.new $a16 (i32.const 7) (local.get $n)))
    (i64.sub (local.get $a) (call $fuel)))
  (func (export "newref") (param $n i32) (result i64)
    (local $a i64) (local.set $a (call $fuel))
    (drop (array.new $aref (ref.i31 (i32.const 1)) (local.get $n)))
    (i64.sub (local.get $a) (call $fuel)))
  (func (export "newdata") (param $n i32) (result i64)
    (local $a i64) (local.set $a (call $fuel))
    (drop (array.new_data $a8 $d (i32.const 0) (local.get $n)))
    (i64.sub (local.get $a) (call $fuel)))

  ;; The bulk operations on arrays made beforehand, outside the reads
  (func (export "fill") (param $n i32) (result i64)
    (local $x (ref $a64)) (local $a i64)
    (local.set $x (array.new_default $a64 (i32.const 200)))
    (local.set $a (call $fuel))
    (array.fill $a64 (local.get $x) (i32.const 0) (i64.const 1)
                     (local.get $n))
    (i64.sub (local.get $a) (call $fuel)))
  (func (export "copy") (param $n i32) (result i64)
    (local $x (ref $a16)) (local $a i64)
    (local.set $x (array.new_default $a16 (i32.const 200)))
    (local.set $a (call $fuel))
    (array.copy $a16 $a16 (local.get $x) (i32.const 1) (local.get $x)
                          (i32.const 0) (local.get $n))
    (i64.sub (local.get $a) (call $fuel)))
  (func (export "init") (param $n i32) (result i64)
    (local $x (ref $a8)) (local $a i64)
    (local.set $x (array.new_default $a8 (i32.const 64)))
    (local.set $a (call $fuel))
    (array.init_data $a8 $d (local.get $x) (i32.const 0) (i32.const 0)
                     (local.get $n))
    (i64.sub (local.get $a) (call $fuel)))
  (func (export "init-elem") (param $n i32) (result i64)
    (local $x (ref $afn)) (local $a i64)
    (local.set $x (array.new_default $afn (i32.const 8)))
    (local.set $a (call $fuel))
    (array.init_elem $afn $e (local.get $x) (i32.const 0) (i32.const 0)
                     (local.get $n))
    (i64.sub (local.get $a) (call $fuel)))
  ;; A fill whose bounds check traps pays no n: the action's fuel is in
  ;; the runner's digest, the same in every mode
  (func (export "fill-oob") (param $n i32)
    (array.fill $a64 (array.new_default $a64 (i32.const 4)) (i32.const 1)
                     (i64.const 1) (local.get $n)))

  ;; Allocations between yields: a list of 5 cells, each made after a
  ;; yield, then summed
  (type $node (struct (field $v i32) (field $next (ref null $node))))
  (func (export "yields") (result i32)
    (local $l (ref null $node)) (local $i i32) (local $s i32)
    (block $done
      (loop $next
        (br_if $done (i32.eq (local.get $i) (i32.const 5)))
        (call $yield)
        (local.set $l (struct.new $node (local.get $i) (local.get $l)))
        (local.set $i (i32.add (local.get $i) (i32.const 1)))
        (br $next)))
    (block $done
      (loop $next
        (br_if $done (ref.is_null (local.get $l)))
        (local.set $s (i32.add (i32.mul (local.get $s) (i32.const 10))
                               (struct.get $node $v (local.get $l))))
        (call $yield)
        (local.set $l (struct.get $node $next (local.get $l)))
        (br $next)))
    (local.get $s))
)

(module definition $diff
  (import "swashm" "fuel" (func $fuel (result i64)))
  (import "m" "s8" (func $s8 (result i64)))
  (import "m" "s32" (func $s32 (result i64)))
  (import "m" "s64" (func $s64 (result i64)))
  (import "m" "s1024" (func $s1024 (result i64)))
  (import "m" "i3" (func $i3 (result i64)))
  (import "m" "l3" (func $l3 (result i64)))
  (import "m" "new8" (func $new8 (param i32) (result i64)))
  (import "m" "new16" (func $new16 (param i32) (result i64)))
  (import "m" "newref" (func $newref (param i32) (result i64)))
  (import "m" "newdata" (func $newdata (param i32) (result i64)))
  (import "m" "fill" (func $fill (param i32) (result i64)))
  (import "m" "copy" (func $copy (param i32) (result i64)))
  (import "m" "init" (func $init (param i32) (result i64)))
  (import "m" "init-elem" (func $initelem (param i32) (result i64)))
  (func (export "structs") (result i64 i64 i64 i64)
    (i64.sub (call $s32) (call $s8))
    (i64.sub (call $s64) (call $s8))
    (i64.sub (call $s1024) (call $s8))
    (i64.sub (call $l3) (call $i3)))
  (func (export "new8") (param $n i32) (result i64)
    (i64.sub (call $new8 (local.get $n)) (call $new8 (i32.const 0))))
  (func (export "new16") (param $n i32) (result i64)
    (i64.sub (call $new16 (local.get $n)) (call $new16 (i32.const 0))))
  (func (export "newref") (param $n i32) (result i64)
    (i64.sub (call $newref (local.get $n)) (call $newref (i32.const 0))))
  (func (export "newdata") (param $n i32) (result i64)
    (i64.sub (call $newdata (local.get $n)) (call $newdata (i32.const 0))))
  (func (export "fill") (param $n i32) (result i64)
    (i64.sub (call $fill (local.get $n)) (call $fill (i32.const 0))))
  (func (export "copy") (param $n i32) (result i64)
    (i64.sub (call $copy (local.get $n)) (call $copy (i32.const 0))))
  (func (export "init") (param $n i32) (result i64)
    (i64.sub (call $init (local.get $n)) (call $init (i32.const 0))))
  (func (export "init-elem") (param $n i32) (result i64)
    (i64.sub (call $initelem (local.get $n)) (call $initelem (i32.const 0))))
)
(register "m" $m)
(module instance $d $diff)

;; 4, 32, 64 and 1024 bytes: 0, 1, 2 and 32 against 4's 0; four i64
;; (36 bytes) against three i32 and an i64 (24)
(assert_return (invoke $d "structs") (i64.const 1) (i64.const 2)
                                     (i64.const 32) (i64.const 1))
;; i8: 8 + n rounded up to 4, then / 32 rounded down: n = 20 is 28
;; bytes, 21 is 29 rounded to 32, 48 is 56, 53 is 61 rounded to 64,
;; 1016 is 1024, 1017 is 1028, 1048 is 1056; n = 0 is 8, which pays 0
(assert_return (invoke $d "new8" (i32.const 20)) (i64.const 0))
(assert_return (invoke $d "new8" (i32.const 21)) (i64.const 1))
(assert_return (invoke $d "new8" (i32.const 48)) (i64.const 1))
(assert_return (invoke $d "new8" (i32.const 53)) (i64.const 2))
(assert_return (invoke $d "new8" (i32.const 1016)) (i64.const 32))
(assert_return (invoke $d "new8" (i32.const 1017)) (i64.const 32))
(assert_return (invoke $d "new8" (i32.const 1048)) (i64.const 33))
;; i16: 8 + 2n: n = 10 is 28, 11 is 30 rounded to 32, 500 is 1008
(assert_return (invoke $d "new16" (i32.const 10)) (i64.const 0))
(assert_return (invoke $d "new16" (i32.const 11)) (i64.const 1))
(assert_return (invoke $d "new16" (i32.const 500)) (i64.const 31))
;; anyref elements are 4 bytes: 8 + 4n, n = 5 is 28, 6 is 32, 1000
;; is 4008
(assert_return (invoke $d "newref" (i32.const 5)) (i64.const 0))
(assert_return (invoke $d "newref" (i32.const 6)) (i64.const 1))
(assert_return (invoke $d "newref" (i32.const 1000)) (i64.const 125))
(assert_return (invoke $d "newdata" (i32.const 24)) (i64.const 1))
(assert_return (invoke $d "newdata" (i32.const 64)) (i64.const 2))

;; fill on i64: 8n / 32, rounded down
(assert_return (invoke $d "fill" (i32.const 3)) (i64.const 0))
(assert_return (invoke $d "fill" (i32.const 4)) (i64.const 1))
(assert_return (invoke $d "fill" (i32.const 200)) (i64.const 50))
;; copy on i16: 2n / 32
(assert_return (invoke $d "copy" (i32.const 15)) (i64.const 0))
(assert_return (invoke $d "copy" (i32.const 16)) (i64.const 1))
(assert_return (invoke $d "copy" (i32.const 199)) (i64.const 12))
;; init_data on i8: n / 32
(assert_return (invoke $d "init" (i32.const 31)) (i64.const 0))
(assert_return (invoke $d "init" (i32.const 64)) (i64.const 2))
;; init_elem on funcref, 8 bytes each: 8n / 32
(assert_return (invoke $d "init-elem" (i32.const 3)) (i64.const 0))
(assert_return (invoke $d "init-elem" (i32.const 8)) (i64.const 2))
(assert_trap (invoke $m "fill-oob" (i32.const 1000))
             "out of bounds array access")

(assert_return (invoke $m "yields") (i32.const 43210))
