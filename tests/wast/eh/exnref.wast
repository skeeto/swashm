;; exnref.wast: exception references as values
;;
;; runner: --level 3.0
;; runner digests: test
;;
;; catch_ref and catch_all_ref give a reference that throw_ref throws
;; again with its identity, tag and payload (any number of times);
;; exnref in locals, params, results, select, br_on_null and
;; br_on_non_null, ref.is_null and ref.as_non_null; throw_ref of null
;; traps; an exception holding exceptions in its payload; exnref
;; globals and tables of every operation, their exceptions kept alive
;; across forced collections (swashm.collect, the test build's) and
;; across thousands of throws that make garbage.
;;
;; This is free and unencumbered software released into the public domain.

(module
  (import "swashm" "collect" (func $collect))
  (tag $e0)
  (tag $e1 (param i32))
  (tag $e2 (param i32 i64))
  (tag $box (param exnref i32 exnref))

  (global $g (mut exnref) (ref.null exn))
  (global $null exnref (ref.null exn))
  (table $t 4 8 exnref)
  (table $u 2 exnref (ref.null exn))
  (elem $nulls exnref (ref.null exn) (global.get $null) (ref.null exn))

  ;; An exception of e1 x, caught
  (func $make (param i32) (result exnref)
    (block $h (result i32 exnref)
      (try_table (catch_ref $e1 $h) (throw $e1 (local.get 0)))
      (unreachable))
    (return))   ;; the i32 under it is left behind
  (func $make2 (param i32) (result exnref)
    (block $h (result exnref)
      (try_table (catch_all_ref $h)
        (throw $e2 (local.get 0) (i64.extend_i32_u (local.get 0))))
      (unreachable)))
  (func $make0 (result exnref)
    (block $h (result exnref)
      (try_table (catch_all_ref $h) (throw $e0))
      (unreachable)))

  ;; e1's payload of an exception, -1 for another tag; null traps
  (func $isone (param exnref) (result i32)
    (block $h (result i32)
      (block $o
        (try_table (catch $e1 $h) (catch_all $o) (throw_ref (local.get 0))))
      (return (i32.const -1)))
    (return))

  (func (export "roundtrip") (param i32) (result i32)
    (call $isone (call $make (local.get 0))))
  (func (export "other") (param i32) (result i32)
    (call $isone (call $make2 (local.get 0))))
  (func (export "e2") (param i32) (result i32 i64)
    (block $h (result i32 i64)
      (try_table (catch $e2 $h) (throw_ref (call $make2 (local.get 0))))
      (unreachable)))
  (func (export "null") (result i32)
    (call $isone (ref.null exn)))
  (func (export "null-direct")
    (throw_ref (ref.null exn)))

  ;; One exception thrown again n times: the same payload each time
  (func (export "again") (param i32 i32) (result i32)
    (local $x exnref)
    (local $sum i32)
    (local.set $x (call $make (local.get 0)))
    (block $done
      (loop $l
        (br_if $done (i32.eqz (local.get 1)))
        (local.set 1 (i32.sub (local.get 1) (i32.const 1)))
        (local.set $sum (i32.add (local.get $sum) (call $isone (local.get $x))))
        (br $l)))
    (local.get $sum))

  ;; catch_ref then throw_ref from an outer try_table: one exception
  (func (export "rethrow") (param i32) (result i32)
    (block $outer (result i32)
      (try_table (catch $e1 $outer)
        (block $h (result i32 exnref)
          (try_table (catch_ref $e1 $h) (throw $e1 (local.get 0)))
          (unreachable))
        (throw_ref))
      (unreachable)))
  (func (export "rethrow-all") (param i32) (result i32)
    (block $outer (result i32)
      (try_table (catch $e1 $outer)
        (block $h (result exnref)
          (try_table (catch_all_ref $h) (throw $e1 (local.get 0)))
          (unreachable))
        (throw_ref))
      (unreachable)))

  ;; exnref through select, br_on_null, br_on_non_null, ref.as_non_null
  (func (export "select") (param i32) (result i32)
    (call $isone
      (select (result exnref) (call $make (i32.const 5)) (ref.null exn)
              (local.get 0))))
  (func (export "brnull") (param i32) (result i32)
    (local $x exnref)
    (if (local.get 0) (then (local.set $x (call $make (local.get 0)))))
    (block $n
      (br_on_null $n (local.get $x))
      (return (call $isone)))
    (i32.const 1000))
  (func (export "brnonnull") (param i32) (result i32)
    (local $x exnref)
    (if (local.get 0) (then (local.set $x (call $make (local.get 0)))))
    (block $nn (result (ref exn))
      (br_on_non_null $nn (local.get $x))
      (return (i32.const 1000)))
    (call $isone))
  (func (export "asnonnull") (param i32) (result i32)
    (local $x exnref)
    (if (local.get 0) (then (local.set $x (call $make (local.get 0)))))
    (call $isone (ref.as_non_null (local.get $x))))
  (func (export "isnull") (param i32) (result i32)
    (local $x exnref)
    (if (local.get 0) (then (local.set $x (call $make (local.get 0)))))
    (ref.is_null (local.get $x)))

  ;; An exception holding two others in its payload, unpacked
  (func (export "box") (param i32 i32) (result i32)
    (local $a exnref)
    (local $b exnref)
    (local $sum i32)
    (block $h (result exnref i32 exnref)
      (try_table (catch $box $h)
        (throw $box (call $make (local.get 0)) (i32.const 1000)
                    (call $make (local.get 1))))
      (unreachable))
    (local.set $b)
    (local.set $sum)
    (local.set $a)
    (drop (call $make (i32.const 0)))   ;; garbage
    (call $collect)
    (i32.add (local.get $sum)
      (i32.add (call $isone (local.get $a)) (call $isone (local.get $b)))))
  (func (export "box-null") (result i32)
    (local $k i32)
    (block $h (result exnref i32 exnref)
      (try_table (catch $box $h)
        (throw $box (ref.null exn) (i32.const 7) (ref.null exn)))
      (unreachable))
    (ref.is_null)
    (local.set $k)
    (i32.add (local.get $k))
    (local.set $k)
    (ref.is_null)
    (i32.add (local.get $k)))

  ;; A global holds an exception across collections and garbage
  (func (export "gset") (param i32) (global.set $g (call $make (local.get 0))))
  (func (export "gget") (result i32) (call $isone (global.get $g)))
  (func (export "gnull") (result i32) (ref.is_null (global.get $g)))
  (func (export "gclear") (global.set $g (ref.null exn)))
  (func (export "churn") (param i32) (result i32)
    (local $sum i32)
    (block $done
      (loop $l
        (br_if $done (i32.eqz (local.get 0)))
        (local.set $sum
          (i32.add (local.get $sum) (call $isone (call $make (local.get 0)))))
        (local.set 0 (i32.sub (local.get 0) (i32.const 1)))
        (br $l)))
    (call $collect)
    (local.get $sum))

  ;; Tables: set, get, grow, fill, copy, init, size
  (func (export "tset") (param i32 i32)
    (table.set $t (local.get 0) (call $make (local.get 1))))
  (func (export "tget") (param i32) (result i32)
    (call $isone (table.get $t (local.get 0))))
  (func (export "tnull") (param i32) (result i32)
    (ref.is_null (table.get $t (local.get 0))))
  (func (export "tgrow") (param i32 i32) (result i32)
    (table.grow $t (call $make (local.get 1)) (local.get 0)))
  (func (export "tfill") (param i32 i32 i32)
    (table.fill $t (local.get 0) (call $make (local.get 1)) (local.get 2)))
  (func (export "tcopy") (param i32 i32 i32)
    (table.copy $t $t (local.get 0) (local.get 1) (local.get 2)))
  (func (export "tinit") (param i32 i32 i32)
    (table.init $t $nulls (local.get 0) (local.get 1) (local.get 2)))
  (func (export "tsize") (result i32) (table.size $t))
  (func (export "u") (param i32) (result i32)
    (table.set $u (i32.const 1) (call $make (local.get 0)))
    (table.copy $t $u (i32.const 0) (i32.const 1) (i32.const 1))
    (table.set $u (i32.const 1) (ref.null exn))
    (call $collect)
    (call $isone (table.get $t (i32.const 0))))
  (func (export "collect") (call $collect))
)

(assert_return (invoke "roundtrip" (i32.const 3)) (i32.const 3))
(assert_return (invoke "other" (i32.const 3)) (i32.const -1))
(assert_return (invoke "e2" (i32.const 9)) (i32.const 9) (i64.const 9))
(assert_trap (invoke "null") "null exception reference")
(assert_trap (invoke "null-direct") "null exception reference")
(assert_return (invoke "again" (i32.const 4) (i32.const 100)) (i32.const 400))
(assert_return (invoke "rethrow" (i32.const 6)) (i32.const 6))
(assert_return (invoke "rethrow-all" (i32.const 7)) (i32.const 7))
(assert_return (invoke "select" (i32.const 1)) (i32.const 5))
(assert_trap (invoke "select" (i32.const 0)) "null exception reference")
(assert_return (invoke "brnull" (i32.const 0)) (i32.const 1000))
(assert_return (invoke "brnull" (i32.const 8)) (i32.const 8))
(assert_return (invoke "brnonnull" (i32.const 0)) (i32.const 1000))
(assert_return (invoke "brnonnull" (i32.const 8)) (i32.const 8))
(assert_return (invoke "asnonnull" (i32.const 8)) (i32.const 8))
(assert_trap (invoke "asnonnull" (i32.const 0)) "null reference")
(assert_return (invoke "isnull" (i32.const 0)) (i32.const 1))
(assert_return (invoke "isnull" (i32.const 1)) (i32.const 0))
(assert_return (invoke "box" (i32.const 10) (i32.const 20)) (i32.const 1030))
(assert_return (invoke "box-null") (i32.const 9))

(assert_return (invoke "gnull") (i32.const 1))
(invoke "gset" (i32.const 42))
(invoke "collect")
(assert_return (invoke "gget") (i32.const 42))
(assert_return (invoke "churn" (i32.const 20000)) (i32.const 200010000))
(assert_return (invoke "gget") (i32.const 42))
(invoke "gclear")
(assert_return (invoke "gnull") (i32.const 1))
(assert_trap (invoke "gget") "null exception reference")

(assert_return (invoke "tsize") (i32.const 4))
(assert_return (invoke "tnull" (i32.const 0)) (i32.const 1))
(invoke "tset" (i32.const 1) (i32.const 11))
(assert_return (invoke "tgrow" (i32.const 3) (i32.const 12)) (i32.const 4))
(assert_return (invoke "tgrow" (i32.const 2) (i32.const 13)) (i32.const -1))
(assert_return (invoke "tsize") (i32.const 7))
(invoke "tfill" (i32.const 2) (i32.const 14) (i32.const 2))
(invoke "collect")
(assert_return (invoke "churn" (i32.const 5000)) (i32.const 12502500))
(assert_return (invoke "tget" (i32.const 1)) (i32.const 11))
(assert_return (invoke "tget" (i32.const 2)) (i32.const 14))
(assert_return (invoke "tget" (i32.const 3)) (i32.const 14))
(assert_return (invoke "tget" (i32.const 4)) (i32.const 12))
(assert_return (invoke "tget" (i32.const 6)) (i32.const 12))
(invoke "tcopy" (i32.const 0) (i32.const 3) (i32.const 2))
(assert_return (invoke "tget" (i32.const 0)) (i32.const 14))
(assert_return (invoke "tget" (i32.const 1)) (i32.const 12))
(invoke "tinit" (i32.const 4) (i32.const 0) (i32.const 3))
(invoke "collect")
(assert_return (invoke "tnull" (i32.const 4)) (i32.const 1))
(assert_return (invoke "tnull" (i32.const 6)) (i32.const 1))
(assert_return (invoke "tget" (i32.const 3)) (i32.const 14))
(assert_trap (invoke "tget" (i32.const 7)) "out of bounds table access")
(assert_trap (invoke "tfill" (i32.const 6) (i32.const 1) (i32.const 2))
  "out of bounds table access")
(assert_return (invoke "u" (i32.const 15)) (i32.const 15))
(assert_return (invoke "tget" (i32.const 1)) (i32.const 12))

;; A table of exnref can't take funcref or externref, and an exnref
;; global needs an exnref initializer
(assert_invalid
  (module (table 1 exnref) (func (table.set 0 (i32.const 0) (ref.null func))))
  "type mismatch")
(assert_invalid
  (module (global exnref (ref.null extern)))
  "type mismatch")
(assert_invalid
  (module (func (result i32) (ref.is_null (i32.const 0))))
  "type mismatch")
