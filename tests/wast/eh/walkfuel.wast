;; walkfuel.wast: what exception collections pay for what they walk
;;
;; runner: --level 3.0
;;
;; A collection of the exception heap runs in the throw that would take
;; the bytes made since the last one past 64 KiB, here every 4,096
;; exceptions of 16 bytes, and that throw pays its work / 8 (§6.6).
;; Besides the exnrefs it finds, the work counts what it goes through to
;; find them, of which a program can have a lot without one exnref in it:
;;   - 8 per frame, so a unit;
;;   - 1 per value of each live exception's payload, whatever its type.
;; frames takes what a deep call costs where nothing collects off what
;; it costs where something does. payload keeps 400 exceptions of four
;; v128, then 400 of eight i64, which take the same room but count 4
;; values more each.
;;
;; This is free and unencumbered software released into the public domain.

(module
  (import "swashm" "fuel" (func $fuel (result i64)))
  (tag $e)
  (tag $four (param v128 v128 v128 v128))
  (tag $eight (param i64 i64 i64 i64 i64 i64 i64 i64))
  (table $kept 400 exnref)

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

  ;; churn(n) under d more frames
  (func $deep (param $d i32) (param $n i32)
    (if (local.get $d)
      (then (call $deep (i32.sub (local.get $d) (i32.const 1))
                        (local.get $n)))
      (else (call $churn (local.get $n)))))
  (func $cost (param $d i32) (param $n i32) (result i64)
    (local $a i64)
    (local.set $a (call $fuel))
    (call $deep (local.get $d) (local.get $n))
    (i64.sub (local.get $a) (call $fuel)))
  (func (export "frames") (param $d i32) (param $n i32) (result i64)
    (i64.sub
      (i64.sub (call $cost (local.get $d) (local.get $n))
               (call $cost (i32.const 0) (local.get $n)))
      (i64.sub (call $cost (local.get $d) (i32.const 0))
               (call $cost (i32.const 0) (i32.const 0)))))

  (func $throw4
    (throw $four (v128.const i64x2 1 2) (v128.const i64x2 3 4)
                 (v128.const i64x2 5 6) (v128.const i64x2 7 8)))
  (func $throw8
    (throw $eight (i64.const 1) (i64.const 2) (i64.const 3) (i64.const 4)
                  (i64.const 5) (i64.const 6) (i64.const 7) (i64.const 8)))
  ;; 400 new exceptions kept, those before them freed by a collection
  (func $keep (param $eight i32)
    (local $i i32)
    (loop $next
      (table.set $kept (local.get $i)
        (block $h (result exnref)
          (try_table (catch_all_ref $h)
            (if (local.get $eight) (then (call $throw8)))
            (call $throw4))
          (unreachable)))
      (br_if $next
        (i32.lt_u (local.tee $i (i32.add (local.get $i) (i32.const 1)))
                  (i32.const 400))))
    (call $churn (i32.const 4096)))
  (func (export "payload") (param $n i32) (result i64)
    (local $four i64)
    (call $keep (i32.const 0))
    (local.set $four (call $cost (i32.const 0) (local.get $n)))
    (call $keep (i32.const 1))
    (i64.sub (call $cost (i32.const 0) (local.get $n)) (local.get $four)))
)

;; Every 4,096 exceptions are a collection, once the first have filled
;; the heap
(invoke "frames" (i32.const 0) (i32.const 4096))
(assert_return (invoke "frames" (i32.const 1000) (i32.const 8192)) (i64.const 2000))
(assert_return (invoke "frames" (i32.const 500) (i32.const 8192)) (i64.const 1000))
(assert_return (invoke "frames" (i32.const 1000) (i32.const 12288)) (i64.const 3000))
(assert_return (invoke "payload" (i32.const 8192)) (i64.const 400))
(assert_return (invoke "payload" (i32.const 12288)) (i64.const 600))
