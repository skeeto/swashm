;; waitfuel.wast: a frame that waits for a call, and the call's results
;;
;; runner: --level 3.0
;;
;; A collection of the exception heap reads the exnrefs of every frame. A
;; frame that waits for a call has none in the slots of the call's
;; results: they are the callee's until it returns. Here the callee
;; leaves the word of an exception that nothing can reach any more in
;; one, by way of a constant that only the plain translation writes to
;; that slot. Read as the caller's, it would keep the exception, and the
;; collection would cost more in one translation than in the other
;; (§6.6, §11.7).
;;
;; This is free and unencumbered software released into the public domain.

(module
  (import "swashm" "fuel" (func $fuel (result i64)))
  (tag $e)
  (tag $big (param i64 i64 i64 i64 i64 i64 i64 i64))
  (global $d (mut i32) (i32.const 0))
  (global $n (mut i32) (i32.const 0))
  (func $sink (param i32))

  ;; n exceptions, all garbage
  (func $churn (param $n i32)
    (block $done
      (loop $next
        (br_if $done (i32.eqz (local.get $n)))
        (block $h (result exnref)
          (try_table (catch_all_ref $h) (throw $e))
          (unreachable))
        (drop)
        (local.set $n (i32.sub (local.get $n) (i32.const 1)))
        (br $next))))
  ;; garbage until a collection, which costs a unit per 8 slots of the
  ;; heap, thousands, where a throw costs a few
  (func $settle
    (local $a i64)
    (loop $next
      (local.set $a (call $fuel))
      (call $churn (i32.const 1))
      (br_if $next
        (i64.lt_u (i64.sub (local.get $a) (call $fuel)) (i64.const 400)))))
  (func $make (result exnref)
    (block $h (result exnref)
      (try_table (catch_all_ref $h)
        (throw $big (i64.const 1) (i64.const 2) (i64.const 3) (i64.const 4)
                    (i64.const 5) (i64.const 6) (i64.const 7) (i64.const 8)))
      (unreachable)))

  ;; Under $d more frames of the same function, churn($n). Slot 0, the
  ;; first operand's as there are no locals, is also the slot of the
  ;; result that the caller waits for.
  (func $stale (result exnref)
    (drop (call $make))
    (i32.const 7)
    (if (global.get $d)
      (then (global.set $d (i32.sub (global.get $d) (i32.const 1)))
            (drop (call $stale)))
      (else (call $churn (global.get $n))))
    (call $sink)
    (ref.null exn))
  ;; The same, but an add writes the slot in every translation
  (func $clean (result exnref)
    (drop (call $make))
    (drop (i32.add (global.get $d) (i32.const 1)))
    (i32.const 7)
    (if (global.get $d)
      (then (global.set $d (i32.sub (global.get $d) (i32.const 1)))
            (drop (call $clean)))
      (else (call $churn (global.get $n))))
    (call $sink)
    (ref.null exn))

  (type $f (func (result exnref)))
  (table $t funcref (elem $stale $clean))
  (func $cost (param $f i32) (param $d i32) (param $n i32) (result i64)
    (local $a i64)
    (call $settle)
    (global.set $d (local.get $d))
    (global.set $n (local.get $n))
    (local.set $a (call $fuel))
    (drop (call_indirect $t (type $f) (local.get $f)))
    (i64.sub (local.get $a) (call $fuel)))
  ;; what the collections in churn(n) cost more under d frames of $stale
  ;; than under as many of $clean
  (func (export "extra") (param $d i32) (param $n i32) (result i64)
    (i64.sub
      (i64.sub (call $cost (i32.const 0) (local.get $d) (local.get $n))
               (call $cost (i32.const 0) (local.get $d) (i32.const 0)))
      (i64.sub (call $cost (i32.const 1) (local.get $d) (local.get $n))
               (call $cost (i32.const 1) (local.get $d) (i32.const 0)))))
)

;; Once the heap has its size
(invoke "extra" (i32.const 400) (i32.const 16384))
(assert_return (invoke "extra" (i32.const 400) (i32.const 8192)) (i64.const 0))
(assert_return (invoke "extra" (i32.const 400) (i32.const 16384)) (i64.const 0))
(assert_return (invoke "extra" (i32.const 200) (i32.const 16384)) (i64.const 0))
