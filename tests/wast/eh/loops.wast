;; loops.wast: exnrefs in loop params across collections
;;
;; runner: --level 3.0
;; runner digests: test
;;
;; A loop's exnref param is written by its label's edges (br, br_if,
;; br_table, br_on_non_null) and by clauses landing there (catch_ref,
;; catch_all_ref, catch of a tag carrying an exnref), with no push to
;; follow. Whatever the param entered as, ref.null exn or a nullexnref,
;; the frame's maps must cover it, so collections in the loop, forced
;; (swashm.collect, the test build's) or by allocation volume, keep its
;; exception alive, and the plain and optimized translations scan the
;; same words (M10 fix round v1, VX-1).
;;
;; This is free and unencumbered software released into the public domain.

(module
  (import "swashm" "collect" (func $collect))
  (tag $e (param i32))
  (tag $box (param i32 exnref))
  (table $fns 1 funcref)

  ;; A caught exception of e n
  (func $mk (param i32) (result exnref)
    (block $h (result i32 exnref)
      (try_table (catch_ref $e $h) (throw $e (local.get 0)))
      (unreachable))
    (return))
  ;; The payload of an exception of e, rethrown and caught
  (func $arg (param exnref) (result i32)
    (block $o (result i32)
      (try_table (catch $e $o) (throw_ref (local.get 0)))
      (unreachable)))
  (func $nul (result nullexnref) (ref.null noexn))
  ;; Enough allocations for a collection or two by volume
  (func $churn (local $i i32)
    (loop $c
      (drop (call $mk (i32.const 0)))
      (local.set $i (i32.add (local.get $i) (i32.const 1)))
      (br_if $c (i32.lt_u (local.get $i) (i32.const 3000)))))

  ;; Entered as ref.null exn; br writes the param; forced collections
  (func (export "br") (result i32)
    (local $n i32)
    (ref.null exn)
    (loop $l (param exnref) (result exnref)
      (call $collect)
      (local.set $n (i32.add (local.get $n) (i32.const 1)))
      (block $b (param exnref) (result exnref)
        (br_if $b (i32.ge_u (local.get $n) (i32.const 3)))
        (drop)
        (br $l (call $mk (i32.const 42)))))
    (call $arg))

  ;; Entered as a nullexnref; br_if writes it; collections by volume
  (func (export "br_if") (result i32)
    (local $n i32)
    (call $nul)
    (loop $l (param exnref) (result exnref)
      (call $churn)
      (local.set $n (i32.add (local.get $n) (i32.const 1)))
      (block $b (param exnref) (result exnref)
        (br_if $b (i32.ge_u (local.get $n) (i32.const 3)))
        (drop)
        (call $mk (i32.const 43))
        (br_if $l (i32.const 1))))
    (call $arg))

  ;; br_table to the loop, an i32 and an i64 among the params
  (func (export "br_table") (result i32)
    (local $n i32) (local $x i32)
    (i32.const 7) (ref.null exn) (i64.const 9) (call $nul)
    (loop $l (param i32 exnref i64 exnref) (result i32 exnref i64 exnref)
      (call $collect)
      (call $churn)
      (local.set $n (i32.add (local.get $n) (i32.const 1)))
      (block $b (param i32 exnref i64 exnref)
                (result i32 exnref i64 exnref)
        (br_if $b (i32.ge_u (local.get $n) (i32.const 3)))
        (drop) (drop) (drop) (drop)
        (i32.const 1) (call $mk (i32.const 10)) (i64.const 2)
        (call $mk (i32.const 20))
        (br_table $l $l $b (local.get $n))))
    (local.set $x (call $arg))
    (drop)
    (call $arg)
    (local.get $x)
    (i32.add)
    (i32.add))

  ;; br_on_non_null to the loop
  (func (export "br_on_non_null") (result i32)
    (local $n i32)
    (ref.null exn)
    (loop $l (param exnref) (result exnref)
      (call $collect)
      (local.set $n (i32.add (local.get $n) (i32.const 1)))
      (block $b (param exnref) (result exnref)
        (br_if $b (i32.ge_u (local.get $n) (i32.const 3)))
        (drop)
        (br_on_non_null $l (call $mk (i32.const 43)))
        (ref.null exn)))
    (call $arg))

  ;; catch_all_ref lands at the loop label; collections by volume
  (func (export "catch_all_ref") (result i32)
    (local $n i32)
    (ref.null exn)
    (loop $l (param exnref) (result exnref)
      (call $churn)
      (local.set $n (i32.add (local.get $n) (i32.const 1)))
      (block $b (param exnref) (result exnref)
        (br_if $b (i32.ge_u (local.get $n) (i32.const 3)))
        (drop)
        (try_table (catch_all_ref $l) (throw $e (i32.const 44)))
        (unreachable)))
    (call $arg))

  ;; catch_ref lands its payload and handle at the loop label
  (func (export "catch_ref") (result i32)
    (local $n i32)
    (i32.const 0) (call $nul)
    (loop $l (param i32 exnref) (result i32 exnref)
      (call $collect)
      (local.set $n (i32.add (local.get $n) (i32.const 1)))
      (block $b (param i32 exnref) (result i32 exnref)
        (br_if $b (i32.ge_u (local.get $n) (i32.const 3)))
        (drop) (drop)
        (try_table (catch_ref $e $l) (throw $e (i32.const 45)))
        (unreachable)))
    (call $arg)
    (i32.add))

  ;; catch of a tag carrying an exnref lands it at the loop label
  (func (export "catch") (result i32)
    (local $n i32)
    (i32.const 0) (ref.null exn)
    (loop $l (param i32 exnref) (result i32 exnref)
      (call $churn)
      (call $collect)
      (local.set $n (i32.add (local.get $n) (i32.const 1)))
      (block $b (param i32 exnref) (result i32 exnref)
        (br_if $b (i32.ge_u (local.get $n) (i32.const 3)))
        (drop) (drop)
        (try_table (catch $box $l)
          (throw $box (i32.const 1) (call $mk (i32.const 46))))
        (unreachable)))
    (call $arg)
    (i32.add))
)

(assert_return (invoke "br") (i32.const 42))
(assert_return (invoke "br_if") (i32.const 43))
(assert_return (invoke "br_table") (i32.const 31))
(assert_return (invoke "br_on_non_null") (i32.const 43))
(assert_return (invoke "catch_all_ref") (i32.const 44))
(assert_return (invoke "catch_ref") (i32.const 90))
(assert_return (invoke "catch") (i32.const 47))
