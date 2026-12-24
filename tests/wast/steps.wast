;; steps.wast: what a unit of fuel buys outside the handlers (§9.5)
;;
;; runner: --level 3.0 --steps 5
;;
;; What the library does for running code in loops and copies has to be
;; paid in fuel, but where a charge is missing every result is right. So
;; the test build counts that work in steps, a loop's round or 32 bytes,
;; and its runner fails a command that did more than 5 of them for each
;; unit that it paid, and 8,192 more. Here is the work that an
;; instruction can ask for: the values that a return and a branch carry,
;; 400 slots, which were free up to 0.5.0; the locals that a call clears;
;; and the bulk operations on memories and tables. fuelmove.wast and
;; fuelbulk.wast have what each costs exactly, and steps.wast and
;; rootsteps.wast in eh/ and gc/ the throws and the collections.
;;
;; What a memory or a table held before it grew may have to move, and
;; that is free. The second module has a megabyte each, neither at the
;; region's front, where they would grow in place.
;;
;; This is free and unencumbered software released into the public domain.

(module
  (type $many (func (result
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128)))
  (type $keep (func (param
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128)
    (result
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128)))
  (memory 4)
  (table $t 20000 funcref)
  (table $u i64 20000 funcref)
  (elem $e func
    $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh
    $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh
    $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh
    $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh
    $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh
    $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh
    $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh
    $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh
    $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh
    $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh
    $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh
    $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh
    $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh
    $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh
    $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh
    $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh
    $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh
    $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh
    $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh
    $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh $fresh)
  (global $n (mut i32) (i32.const 0))

  (func $v10 (result v128 v128 v128 v128 v128 v128 v128 v128 v128 v128)
    (local $v v128)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v) (local.get $v))
  (func $v200 (type $many)
    (call $v10) (call $v10) (call $v10) (call $v10) (call $v10) (call $v10)
    (call $v10) (call $v10) (call $v10) (call $v10) (call $v10) (call $v10)
    (call $v10) (call $v10) (call $v10) (call $v10) (call $v10) (call $v10)
    (call $v10) (call $v10))

  ;; $n more frames return the values, each a slot lower than it got them
  (func $return (type $many) (local i32)
    (if (type $many) (global.get $n)
      (then (global.set $n (i32.sub (global.get $n) (i32.const 1)))
            (call $return))
      (else (call $v200))))
  (func (export "return") (param $n i32)
    (global.set $n (local.get $n))
    (block (call $return) (br 0)))

  ;; a loop's parameters, a slot lower each time round
  (func (export "loop") (param $n i32)
    (local $v v128)
    (block
      (call $v200)
      (loop $l (type $keep)
        (local.get $v)
        (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1))))
        (br 1))
      (br 0)))

  (func $fresh (local
    i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64
    i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64
    i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64
    i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64
    i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64
    i64 i64 i64 i64 i64))
  (func (export "locals") (param $n i32)
    (loop $l
      (call $fresh)
      (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1))))))

  (func (export "memory.fill") (param $n i32)
    (loop $l
      (memory.fill (i32.const 1) (i32.const 2) (i32.const 200000))
      (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1))))))
  (func (export "memory.copy") (param $n i32)
    (loop $l
      (memory.copy (i32.const 1) (i32.const 9) (i32.const 200000))
      (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1))))))
  (func (export "table.fill") (param $n i32)
    (loop $l
      (table.fill $t (i32.const 1) (ref.func $fresh) (i32.const 15000))
      (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1))))))
  (func (export "table.copy") (param $n i32)
    (loop $l
      (table.copy $t $t (i32.const 1) (i32.const 9) (i32.const 15000))
      (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1))))))
  (func (export "table.init") (param $n i32)
    (loop $l
      (table.init $t $e (i32.const 1) (i32.const 0) (i32.const 200))
      (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1))))))
  ;; the same for a table of i64 indexes, which has handlers of its own
  (func (export "table64.fill") (param $n i32)
    (loop $l
      (table.fill $u (i64.const 1) (ref.func $fresh) (i64.const 15000))
      (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1))))))
  (func (export "table64.copy") (param $n i32)
    (loop $l
      (table.copy $u $u (i64.const 1) (i64.const 9) (i64.const 15000))
      (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1))))))
  (func (export "table64.init") (param $n i32)
    (loop $l
      (table.init $u $e (i64.const 1) (i32.const 0) (i32.const 200))
      (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1))))))
)

(assert_return (invoke "return" (i32.const 1000)))
(assert_return (invoke "return" (i32.const 1)))
(assert_return (invoke "loop" (i32.const 5000)))
(assert_return (invoke "locals" (i32.const 5000)))
(assert_return (invoke "memory.fill" (i32.const 50)))
(assert_return (invoke "memory.copy" (i32.const 50)))
(assert_return (invoke "table.fill" (i32.const 50)))
(assert_return (invoke "table.copy" (i32.const 50)))
(assert_return (invoke "table.init" (i32.const 2000)))
(assert_return (invoke "table64.fill" (i32.const 50)))
(assert_return (invoke "table64.copy" (i32.const 50)))
(assert_return (invoke "table64.init" (i32.const 2000)))

(module
  (table $t 100000 funcref)
  (memory $m 16)
  (memory $front 1)
  (func (export "memory.grow") (result i32)
    (memory.grow $m (i32.const 1)))
  (func (export "table.grow") (result i32)
    (table.grow $t (ref.null func) (i32.const 1)))
)

(assert_return (invoke "memory.grow") (i32.const 16))
(assert_return (invoke "table.grow") (i32.const 100000))
