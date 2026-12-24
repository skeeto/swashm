;; heap.wast: the exception heap under load
;;
;; runner: --level 3.0
;; runner digests: test
;;
;; Long loops of throw and catch_ref whose exceptions mostly die while
;; some escape into a table and a global, so that collections run
;; (forced ones too, swashm.collect in the test build) among live and
;; dead objects of several size classes; a chain of exceptions, each
;; holding the previous one in its payload, kept alive through the
;; payloads alone and walked back after collections; exceptions held
;; only by frames deep in the stack while collections run above them;
;; and some held only by operands, side by side and apart.
;;
;; This is free and unencumbered software released into the public domain.

(module
  (import "swashm" "collect" (func $collect))
  (tag $e1 (param i32))
  (tag $e4 (param i32 i64 i64 i64))
  (tag $big (param v128 v128 v128 v128 v128 v128 v128 v128 i32))
  (tag $link (param exnref i32))
  (table $ring 64 exnref)
  (global $chain (mut exnref) (ref.null exn))

  (func $make1 (param i32) (result exnref)
    (block $h (result i32 exnref)
      (try_table (catch_ref $e1 $h) (throw $e1 (local.get 0)))
      (unreachable))
    (return))
  (func $make4 (param i32) (result exnref)
    (block $h (result exnref)
      (try_table (catch_all_ref $h)
        (throw $e4 (local.get 0) (i64.const 1) (i64.const 2) (i64.const 3)))
      (unreachable)))
  (func $makebig (param i32) (result exnref)
    (block $h (result exnref)
      (try_table (catch_all_ref $h)
        (throw $big (v128.const i64x2 0 0) (v128.const i64x2 0 0)
                    (v128.const i64x2 0 0) (v128.const i64x2 0 0)
                    (v128.const i64x2 0 0) (v128.const i64x2 0 0)
                    (v128.const i64x2 0 0) (v128.const i64x2 0 0)
                    (local.get 0)))
      (unreachable)))

  ;; The i32 payload of an exception of any of the tags
  (func $arg (param exnref) (result i32)
    (block $b (result v128 v128 v128 v128 v128 v128 v128 v128 i32)
      (block $f (result i32 i64 i64 i64)
        (block $o (result i32)
          (try_table (catch $e1 $o) (catch $e4 $f) (catch $big $b)
            (throw_ref (local.get 0)))
          (unreachable))
        (return))
      (drop) (drop) (drop)
      (return))
    (return))

  ;; n rounds, every eighth of which keeps its exception in the ring;
  ;; the sum of the ring's payloads afterwards
  (func (export "ring") (param i32) (result i32)
    (local $i i32)
    (local $x exnref)
    (local $sum i32)
    (block $done
      (loop $l
        (br_if $done (i32.ge_u (local.get $i) (local.get 0)))
        (block $kind
          (block $k2
            (block $k1
              (block $k0
                (br_table $k0 $k1 $k2 (i32.rem_u (local.get $i) (i32.const 3))))
              (local.set $x (call $make1 (local.get $i)))
              (br $kind))
            (local.set $x (call $make4 (local.get $i)))
            (br $kind))
          (local.set $x (call $makebig (local.get $i))))
        (if (i32.eqz (i32.and (local.get $i) (i32.const 7)))
          (then
            (table.set $ring
              (i32.and (i32.shr_u (local.get $i) (i32.const 3)) (i32.const 63))
              (local.get $x))))
        (local.set $i (i32.add (local.get $i) (i32.const 1)))
        (br $l)))
    (call $collect)
    (local.set $i (i32.const 0))
    (block $done
      (loop $l
        (br_if $done (i32.eq (local.get $i) (i32.const 64)))
        (if (i32.eqz (ref.is_null (table.get $ring (local.get $i))))
          (then
            (local.set $sum
              (i32.add (local.get $sum)
                       (call $arg (table.get $ring (local.get $i)))))))
        (local.set $i (i32.add (local.get $i) (i32.const 1)))
        (br $l)))
    (local.get $sum))

  ;; A chain of n links through payloads, the newest in the global
  (func (export "chain") (param i32)
    (local $i i32)
    (block $done
      (loop $l
        (br_if $done (i32.ge_u (local.get $i) (local.get 0)))
        (global.set $chain
          (block $h (result exnref)
            (try_table (catch_all_ref $h)
              (throw $link (global.get $chain) (local.get $i)))
            (unreachable)))
        (drop (call $make4 (local.get $i)))  ;; garbage between links
        (local.set $i (i32.add (local.get $i) (i32.const 1)))
        (br $l))))
  ;; Walk the chain back: the sum of its payloads and its length
  (func (export "walk") (result i32 i32)
    (local $x exnref)
    (local $sum i32)
    (local $n i32)
    (local.set $x (global.get $chain))
    (block $done
      (loop $l
        (br_if $done (ref.is_null (local.get $x)))
        (block $h (result exnref i32)
          (try_table (catch $link $h) (throw_ref (local.get $x)))
          (unreachable))
        (local.set $sum (i32.add (local.get $sum)))
        (local.set $x)
        (local.set $n (i32.add (local.get $n) (i32.const 1)))
        (br $l)))
    (local.get $sum)
    (local.get $n))
  (func (export "collect") (call $collect))
  (func (export "garbage") (param i32)
    (block $done
      (loop $l
        (br_if $done (i32.eqz (local.get 0)))
        (drop (call $makebig (local.get 0)))
        (local.set 0 (i32.sub (local.get 0) (i32.const 1)))
        (br $l))))

  ;; Three exceptions on the operand stack alone, two of them together
  ;; and one behind an i32, while a collection runs; each one's payload
  (func $three (param i32) (result exnref exnref i32 exnref)
    (call $make1 (local.get 0))
    (call $make4 (i32.add (local.get 0) (i32.const 1)))
    (i32.const 7)
    (call $makebig (i32.add (local.get 0) (i32.const 2))))
  (func $args (param exnref exnref i32 exnref) (result i32 i32 i32)
    (call $arg (local.get 0))
    (call $arg (local.get 1))
    (call $arg (local.get 3)))
  (func (export "operands") (param i32) (result i32 i32 i32)
    (call $three (local.get 0))
    (call $collect)
    (call $args))

  ;; Exceptions held only by locals of frames n deep, while each level
  ;; makes garbage and collects
  (func $hold (param i32) (result i32)
    (local $x exnref)
    (local $y exnref)
    (if (i32.eqz (local.get 0)) (then (return (i32.const 0))))
    (local.set $x (call $make1 (local.get 0)))
    (local.set $y (call $makebig (local.get 0)))
    (drop (call $make4 (i32.const 0)))
    (call $collect)
    (i32.add
      (call $hold (i32.sub (local.get 0) (i32.const 1)))
      (i32.add (call $arg (local.get $x)) (call $arg (local.get $y)))))
  (func (export "hold") (param i32) (result i32)
    (call $hold (local.get 0)))
)

(assert_return (invoke "ring" (i32.const 30000)) (i32.const 1903360))
(assert_return (invoke "ring" (i32.const 80000)) (i32.const 5103360))
(invoke "chain" (i32.const 1000))
(invoke "garbage" (i32.const 5000))
(invoke "collect")
(assert_return (invoke "walk") (i32.const 499500) (i32.const 1000))
(invoke "chain" (i32.const 3000))
(invoke "garbage" (i32.const 20000))
(assert_return (invoke "walk") (i32.const 4998000) (i32.const 4000))
(assert_return (invoke "hold" (i32.const 200)) (i32.const 40200))
(assert_return (invoke "hold" (i32.const 3000)) (i32.const 9003000))
(assert_return (invoke "operands" (i32.const 40))
               (i32.const 40) (i32.const 41) (i32.const 42))
