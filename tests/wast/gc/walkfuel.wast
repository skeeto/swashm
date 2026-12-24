;; walkfuel.wast: what collections pay for the frames and exceptions they walk
;;
;; runner: --level 3.0
;; runner skips: stress
;;
;; A collection's work / 8 is paid as fuel (§6.6). Besides the
;; references it finds, it pays for what it goes through to find them,
;; of which a program can have a lot without one reference in it:
;;   - a unit per frame;
;;   - an eighth per slot of the exception heap, and per value of each
;;     exception's payload, whatever its type, in a major collection or
;;     in a minor one after an exception was made with a young object.
;; Almost all made here is garbage, 64 KiB a round, so every 4 rounds,
;; the default young generation, end in a minor collection. frames takes
;; what a deep call costs where nothing collects off what it costs where
;; something does. An exception's work is a multiple of 8, so no sum is
;; rounded, and too few are made for a collection of their own, so each
;; stays, reachable or not, and later collections pay for it again.
;;
;; This is free and unencumbered software released into the public domain.

(module
  (import "swashm" "fuel" (func $fuel (result i64)))
  (type $s (struct))
  (type $bytes (array (mut i8)))
  (tag $young (param anyref i64 i64 i64 i64 i64))
  (tag $plain (param i64 i64 i64 i64 i64 i64 i64))
  (table $kept 300 exnref)

  ;; n rounds of 64 KiB
  (func $churn (param $n i32)
    (block $done
      (loop $next
        (br_if $done (i32.eqz (local.get $n)))
        (drop (array.new_default $bytes (i32.const 65528)))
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

  ;; The same, but each round first makes a young object, of 4 bytes,
  ;; and an exception with it, for 1 + 6 + 1 of work: its slot, its
  ;; values and the reference
  (func $throws (param $n i32) (result i64)
    (local $a i64)
    (local.set $a (call $fuel))
    (loop $next
      (block $h (result exnref)
        (try_table (catch_all_ref $h)
          (throw $young (struct.new $s) (i64.const 1) (i64.const 2)
                        (i64.const 3) (i64.const 4) (i64.const 5)))
        (unreachable))
      (drop)
      (drop (array.new_default $bytes (i32.const 65524)))
      (br_if $next (local.tee $n (i32.sub (local.get $n) (i32.const 1)))))
    (i64.sub (local.get $a) (call $fuel)))
  ;; n exceptions without a reference, 1 + 7 of work each, kept
  (func (export "keep") (param $n i32)
    (loop $next
      (local.set $n (i32.sub (local.get $n) (i32.const 1)))
      (table.set $kept (local.get $n)
        (block $h (result exnref)
          (try_table (catch_all_ref $h)
            (throw $plain (i64.const 1) (i64.const 2) (i64.const 3)
                          (i64.const 4) (i64.const 5) (i64.const 6)
                          (i64.const 7)))
          (unreachable)))
      (br_if $next (local.get $n))))
  (global $last (mut i64) (i64.const 0))
  ;; what 100 rounds cost more than the 100 before them
  (func (export "more") (result i64)
    (local $was i64)
    (local.set $was (global.get $last))
    (global.set $last (call $throws (i32.const 100)))
    (i64.sub (global.get $last) (local.get $was)))
)

;; 100 rounds are 25 collections, each paying for every frame, once the
;; first calls have filled the young generation
(invoke "frames" (i32.const 0) (i32.const 4))
(assert_return (invoke "frames" (i32.const 1000) (i32.const 100)) (i64.const 25000))
(assert_return (invoke "frames" (i32.const 500) (i32.const 100)) (i64.const 12500))
(assert_return (invoke "frames" (i32.const 1000) (i32.const 200)) (i64.const 50000))

;; 25 collections pay for the 100 exceptions of the rounds before, dead
;; since, then for 300 more. The first call is apart: its first
;; collection has no survivor, and so less to do.
(invoke "more")
(invoke "more")
(assert_return (invoke "more") (i64.const 2500))
(invoke "keep" (i32.const 300))
(assert_return (invoke "more") (i64.const 10000))
