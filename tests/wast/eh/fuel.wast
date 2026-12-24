;; fuel.wast: what a throw costs, and stops and yields around throws
;;
;; runner: --level 3.0
;;
;; A throw pays a unit for every frame it passes and every clause it
;; examines, the landing's region, a unit for every 4 slots of values
;; the clause's label takes, and an object's bytes / 32 when it makes
;; one (§6.6, §11.7, swashm.h). Each case here measures two throws
;; that differ in one of these alone, with swashm.fuel read before and
;; after (the reads' own regions are the same in both), and checks the
;; difference, which doesn't depend on how the frames and clauses
;; common to both are counted:
;;   - two more clauses that don't match: 2;
;;   - one more frame, a callee whose entry region costs 1: 2; one
;;     replaced by a tail call costs its region alone: 1;
;;   - catch_ref against catch, whose landing drops one value more:
;;     1 + the object's bytes / 32 (16 + 8 per payload slot): 1 for an
;;     i32, 3 for six i64 (64 bytes), 5 for fourteen i32 and a v128
;;     (144 bytes); 0 for catch_all_ref against catch_all, whose
;;     landings cost the same, for an object of 16 bytes;
;;   - catch against catch_all, whose landing has no values to drop:
;;     1 + 0 for an i32, 6 + 1 for six i64, 15 + 4 for fourteen i32 and
;;     a v128; and catch_ref against catch where the reference is the
;;     fourth slot: 1 + 1, and 1 for the object of 40 bytes;
;;   - a throw_ref of a caught exception makes no object.
;; The file allocates too little for a collection to run, whose debt
;; would add to a measurement. Under --chunk each throw may stop for
;; fuel and resume, paying the same; under --reenter, --plain and the
;; rest it pays the same too. Then results across yields in try_table
;; bodies and landings, which resume to the same outcome.
;;
;; This is free and unencumbered software released into the public domain.

(module
  (import "swashm" "fuel" (func $fuel (result i64)))
  (import "swashm" "yield" (func $yield))
  (tag $e0)
  (tag $e1 (param i32))
  (tag $e1b (param i32))
  (tag $e3 (param i32 i32 i32))
  (tag $e6 (param i64 i64 i64 i64 i64 i64))
  (tag $e15 (param i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
                   v128))

  (func $t0 (throw $e1 (i32.const 1)))
  (func $t1 (call $t0))
  (func $t2 (return_call $t0))

  ;; Clauses examined
  (func $c1 (result i64)
    (local $f i64)
    (local.set $f (call $fuel))
    (block $h (result i32)
      (try_table (catch $e1 $h) (throw $e1 (i32.const 1)))
      (unreachable))
    (drop)
    (i64.sub (local.get $f) (call $fuel)))
  (func $c3 (result i64)
    (local $f i64)
    (local.set $f (call $fuel))
    (block $h (result i32)
      (try_table (catch $e1b $h) (catch $e1b $h) (catch $e1 $h)
        (throw $e1 (i32.const 1)))
      (unreachable))
    (drop)
    (i64.sub (local.get $f) (call $fuel)))
  (func (export "clauses") (result i64)
    (i64.sub (call $c3) (call $c1)))

  ;; Frames passed
  (func $f0 (result i64)
    (local $f i64)
    (local.set $f (call $fuel))
    (block $h (result i32)
      (try_table (catch $e1 $h) (call $t0))
      (unreachable))
    (drop)
    (i64.sub (local.get $f) (call $fuel)))
  (func $f1 (result i64)
    (local $f i64)
    (local.set $f (call $fuel))
    (block $h (result i32)
      (try_table (catch $e1 $h) (call $t1))
      (unreachable))
    (drop)
    (i64.sub (local.get $f) (call $fuel)))
  (func $f2 (result i64)
    (local $f i64)
    (local.set $f (call $fuel))
    (block $h (result i32)
      (try_table (catch $e1 $h) (call $t2))
      (unreachable))
    (drop)
    (i64.sub (local.get $f) (call $fuel)))
  (func (export "frames") (result i64)
    (i64.sub (call $f1) (call $f0)))
  (func (export "frames-tail") (result i64)
    (i64.sub (call $f2) (call $f0)))

  ;; Objects: catch_ref against catch
  (func $o1 (result i64)
    (local $f i64)
    (local.set $f (call $fuel))
    (block $h (result i32)
      (try_table (catch $e1 $h) (throw $e1 (i32.const 1)))
      (unreachable))
    (drop)
    (i64.sub (local.get $f) (call $fuel)))
  (func $o1ref (result i64)
    (local $f i64)
    (local.set $f (call $fuel))
    (block $h (result i32 exnref)
      (try_table (catch_ref $e1 $h) (throw $e1 (i32.const 1)))
      (unreachable))
    (drop)
    (drop)
    (i64.sub (local.get $f) (call $fuel)))
  (func (export "object-i32") (result i64)
    (i64.sub (call $o1ref) (call $o1)))

  (func $o6 (result i64)
    (local $f i64)
    (local.set $f (call $fuel))
    (block $h (result i64 i64 i64 i64 i64 i64)
      (try_table (catch $e6 $h)
        (throw $e6 (i64.const 1) (i64.const 2) (i64.const 3) (i64.const 4)
                   (i64.const 5) (i64.const 6)))
      (unreachable))
    (drop) (drop) (drop) (drop) (drop) (drop)
    (i64.sub (local.get $f) (call $fuel)))
  (func $o6ref (result i64)
    (local $f i64)
    (local.set $f (call $fuel))
    (block $h (result i64 i64 i64 i64 i64 i64 exnref)
      (try_table (catch_ref $e6 $h)
        (throw $e6 (i64.const 1) (i64.const 2) (i64.const 3) (i64.const 4)
                   (i64.const 5) (i64.const 6)))
      (unreachable))
    (drop) (drop) (drop) (drop) (drop) (drop) (drop)
    (i64.sub (local.get $f) (call $fuel)))
  (func (export "object-6") (result i64)
    (i64.sub (call $o6ref) (call $o6)))

  (func $throw15
    (throw $e15 (i32.const 1) (i32.const 2) (i32.const 3) (i32.const 4)
                (i32.const 5) (i32.const 6) (i32.const 7) (i32.const 8)
                (i32.const 9) (i32.const 10) (i32.const 11) (i32.const 12)
                (i32.const 13) (i32.const 14) (v128.const i64x2 15 16)))
  (func $o15 (result i64)
    (local $f i64)
    (local.set $f (call $fuel))
    (block $h (result i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
                      i32 v128)
      (try_table (catch $e15 $h) (call $throw15))
      (unreachable))
    (drop) (drop) (drop) (drop) (drop) (drop) (drop) (drop) (drop) (drop)
    (drop) (drop) (drop) (drop) (drop)
    (i64.sub (local.get $f) (call $fuel)))
  (func $o15ref (result i64)
    (local $f i64)
    (local.set $f (call $fuel))
    (block $h (result i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
                      i32 v128 exnref)
      (try_table (catch_ref $e15 $h) (call $throw15))
      (unreachable))
    (drop) (drop) (drop) (drop) (drop) (drop) (drop) (drop) (drop) (drop)
    (drop) (drop) (drop) (drop) (drop) (drop)
    (i64.sub (local.get $f) (call $fuel)))
  (func (export "object-15") (result i64)
    (i64.sub (call $o15ref) (call $o15)))

  (func $o0 (result i64)
    (local $f i64)
    (local.set $f (call $fuel))
    (block $h
      (try_table (catch_all $h) (throw $e0))
      (unreachable))
    (nop)
    (i64.sub (local.get $f) (call $fuel)))
  (func $o0ref (result i64)
    (local $f i64)
    (local.set $f (call $fuel))
    (block $h (result exnref)
      (try_table (catch_all_ref $h) (throw $e0))
      (unreachable))
    (drop)
    (i64.sub (local.get $f) (call $fuel)))
  (func (export "object-0") (result i64)
    (i64.sub (call $o0ref) (call $o0)))

  ;; Values carried to the label: catch against catch_all
  (func $a1 (result i64)
    (local $f i64)
    (local.set $f (call $fuel))
    (block $h
      (try_table (catch_all $h) (throw $e1 (i32.const 1)))
      (unreachable))
    (i64.sub (local.get $f) (call $fuel)))
  (func (export "carry-1") (result i64)
    (i64.sub (call $o1) (call $a1)))
  (func $a6 (result i64)
    (local $f i64)
    (local.set $f (call $fuel))
    (block $h
      (try_table (catch_all $h)
        (throw $e6 (i64.const 1) (i64.const 2) (i64.const 3) (i64.const 4)
                   (i64.const 5) (i64.const 6)))
      (unreachable))
    (i64.sub (local.get $f) (call $fuel)))
  (func (export "carry-6") (result i64)
    (i64.sub (call $o6) (call $a6)))
  (func $a15 (result i64)
    (local $f i64)
    (local.set $f (call $fuel))
    (block $h
      (try_table (catch_all $h) (call $throw15))
      (unreachable))
    (i64.sub (local.get $f) (call $fuel)))
  (func (export "carry-15") (result i64)
    (i64.sub (call $o15) (call $a15)))
  (func $o3 (result i64)
    (local $f i64)
    (local.set $f (call $fuel))
    (block $h (result i32 i32 i32)
      (try_table (catch $e3 $h)
        (throw $e3 (i32.const 1) (i32.const 2) (i32.const 3)))
      (unreachable))
    (drop) (drop) (drop)
    (i64.sub (local.get $f) (call $fuel)))
  (func $o3ref (result i64)
    (local $f i64)
    (local.set $f (call $fuel))
    (block $h (result i32 i32 i32 exnref)
      (try_table (catch_ref $e3 $h)
        (throw $e3 (i32.const 1) (i32.const 2) (i32.const 3)))
      (unreachable))
    (drop) (drop) (drop) (drop)
    (i64.sub (local.get $f) (call $fuel)))
  (func (export "carry-ref") (result i64)
    (i64.sub (call $o3ref) (call $o3)))

  ;; A throw_ref makes no object: rethrowing a caught exception to a
  ;; catch_ref costs what a rethrow to a catch does, but for the drop
  (func $make (result exnref)
    (block $h (result i32 exnref)
      (try_table (catch_ref $e1 $h) (throw $e1 (i32.const 1)))
      (unreachable))
    (return))
  (func $r (param exnref) (result i64)
    (local $f i64)
    (local.set $f (call $fuel))
    (block $h (result i32)
      (try_table (catch $e1 $h) (throw_ref (local.get 0)))
      (unreachable))
    (drop)
    (nop)
    (i64.sub (local.get $f) (call $fuel)))
  (func $rref (param exnref) (result i64)
    (local $f i64)
    (local.set $f (call $fuel))
    (block $h (result i32 exnref)
      (try_table (catch_ref $e1 $h) (throw_ref (local.get 0)))
      (unreachable))
    (drop)
    (drop)
    (i64.sub (local.get $f) (call $fuel)))
  (func (export "rethrow") (result i64)
    (local $x exnref)
    (local.set $x (call $make))
    (i64.sub (call $rref (local.get $x)) (call $r (local.get $x))))

  ;; Yields in a try_table's body and in its landing
  (func (export "yields") (param i32) (result i32)
    (block $h (result i32)
      (try_table (catch $e1 $h)
        (call $yield)
        (if (local.get 0) (then (throw $e1 (local.get 0))))
        (call $yield))
      (return (i32.const -1)))
    (call $yield)
    (i32.add (i32.const 100)))
)

(assert_return (invoke "clauses") (i64.const 2))
(assert_return (invoke "frames") (i64.const 2))
(assert_return (invoke "frames-tail") (i64.const 1))
(assert_return (invoke "object-i32") (i64.const 1))
(assert_return (invoke "object-6") (i64.const 3))
(assert_return (invoke "object-15") (i64.const 5))
(assert_return (invoke "object-0") (i64.const 0))
(assert_return (invoke "carry-1") (i64.const 1))
(assert_return (invoke "carry-6") (i64.const 7))
(assert_return (invoke "carry-15") (i64.const 19))
(assert_return (invoke "carry-ref") (i64.const 3))
(assert_return (invoke "rethrow") (i64.const 0))
(assert_return (invoke "yields" (i32.const 0)) (i32.const -1))
(assert_return (invoke "yields" (i32.const 5)) (i32.const 105))
