;; once.wast: what comes once in a store, all in one call
;;
;; runner: --level 3.0 --steps 2
;;
;; Besides the steps that its fuel buys, the test runner allows a command
;; 8,192 more (SWASHM_STEPBASE), for what comes once in a store and isn't
;; paid for. The first exception of each size class takes a block of 16
;; KiB, clears it and fills it with free cells. The first reference that
;; needs a box makes the GC heap's cage, if no module has a GC type, and
;; clears 64 KiB of it. Here is all of that in one call, for little fuel:
;; the seven smallest classes, each by its smallest exception, since a
;; larger one pays for its block. A second call does nothing of the kind.
;;
;; This is free and unencumbered software released into the public domain.

(module
  (tag $t0)
  (tag $t1 (param i64))
  (tag $t3 (param v128 i64))
  (tag $t5 (param v128 v128 i64))
  (tag $t7 (param v128 v128 v128 i64))
  (tag $t11 (param v128 v128 v128 v128 v128 i64))
  (tag $t15 (param v128 v128 v128 v128 v128 v128 v128 i64))
  (global $box (mut anyref) (ref.null any))
  (func (export "once") (param $x externref) (local $v v128) (local $i i64)
    (global.set $box (any.convert_extern (local.get $x)))
    (block $h (result exnref)
      (try_table (catch_all_ref $h) (throw $t0))
      (unreachable))
    (block $h (result exnref)
      (try_table (catch_all_ref $h)
        (throw $t1
          (local.get $i)))
      (unreachable))
    (block $h (result exnref)
      (try_table (catch_all_ref $h)
        (throw $t3
          (local.get $v) (local.get $i)))
      (unreachable))
    (block $h (result exnref)
      (try_table (catch_all_ref $h)
        (throw $t5
          (local.get $v) (local.get $v) (local.get $i)))
      (unreachable))
    (block $h (result exnref)
      (try_table (catch_all_ref $h)
        (throw $t7
          (local.get $v) (local.get $v) (local.get $v) (local.get $i)))
      (unreachable))
    (block $h (result exnref)
      (try_table (catch_all_ref $h)
        (throw $t11
          (local.get $v) (local.get $v) (local.get $v) (local.get $v)
          (local.get $v) (local.get $i)))
      (unreachable))
    (block $h (result exnref)
      (try_table (catch_all_ref $h)
        (throw $t15
          (local.get $v) (local.get $v) (local.get $v) (local.get $v)
          (local.get $v) (local.get $v) (local.get $v) (local.get $i)))
      (unreachable))
    (return))
)

(assert_return (invoke "once" (ref.extern 4000000000)))
(assert_return (invoke "once" (ref.extern 4000000000)))
