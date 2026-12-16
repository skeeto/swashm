;; tailinplace.wast: tail calls with their arguments in place (§6.4 rule 8)
;;
;; runner: --level 3.0
;;
;; A return_call to a function of the module whose arguments are the
;; caller's locals 0, 1, ... in order passes them where they already are:
;; TCALL base 0, which moves nothing and still zeroes the callee's
;; locals. Here: mutual recursion in four slots, as bench/tailcall's;
;; v128 arguments, two slots each; callee locals the caller dirtied;
;; arguments that are not in place (reordered, repeated, a prefix, an
;; exnref) beside ones that are; a callee with more parameters than the
;; caller has slots, whose arguments overlap the frame; a throw through
;; such frames; the stack exhausted at such a call. The runner's chunked
;; modes stop at every charge, the tail calls' included, and resume.
;; tailcallfuel.wast runs out of fuel at such calls.
;;
;; This is free and unencumbered software released into the public domain.

(module
  (import "swashm" "fuel" (func $fuel (result i64)))
  (tag $e (param i32))
  (tag $ex (param exnref))

  ;; Collatz steps of x through step, even and odd, all in place
  (func $step (param i64 i32 i32 i32) (result i32)
    (local.set 3 (i32.add (i32.mul (local.get 3) (i32.const 31))
                          (local.get 2)))
    (if (result i32) (i64.eq (local.get 0) (i64.const 1))
      (then (i32.xor (local.get 3) (local.get 1)))
      (else
        (if (result i32) (i32.wrap_i64 (i64.and (local.get 0) (i64.const 1)))
          (then
            (return_call $odd
              (local.get 0) (local.get 1) (local.get 2) (local.get 3)))
          (else
            (return_call $even
              (local.get 0) (local.get 1) (local.get 2) (local.get 3)))))))
  (func $even (param i64 i32 i32 i32) (result i32)
    (local.set 0 (i64.shr_u (local.get 0) (i64.const 1)))
    (local.set 2 (i32.add (local.get 2) (i32.const 1)))
    (return_call $step (local.get 0) (local.get 1) (local.get 2) (local.get 3)))
  (func $odd (param i64 i32 i32 i32) (result i32)
    (local.set 0 (i64.add (i64.mul (local.get 0) (i64.const 3)) (i64.const 1)))
    (local.set 2 (i32.add (local.get 2) (i32.const 1)))
    (return_call $step (local.get 0) (local.get 1) (local.get 2) (local.get 3)))
  (func (export "collatz") (param i64 i32 i32 i32) (result i32)
    (return_call $step (local.get 0) (local.get 1) (local.get 2) (local.get 3)))

  ;; The fuel a call of collatz takes, measured from inside
  (func (export "collatz-fuel") (param i64) (result i64)
    (local i64)
    (local.set 1 (call $fuel))
    (drop (call $step (local.get 0) (i32.const 5) (i32.const 0) (i32.const 0)))
    (i64.sub (i64.sub (local.get 1) (call $fuel)) (i64.const 1)))

  ;; v128 in slots 0-1 and 3-4, i32 in 2: n rounds of (a + b, n - 1, b)
  (func $vrec (param v128 i32 v128) (result v128)
    (if (result v128) (i32.eqz (local.get 1))
      (then (local.get 0))
      (else
        (local.set 0 (i32x4.add (local.get 0) (local.get 2)))
        (local.set 1 (i32.sub (local.get 1) (i32.const 1)))
        (return_call $vrec2 (local.get 0) (local.get 1) (local.get 2)))))
  (func $vrec2 (param v128 i32 v128) (result v128)
    (local v128 i32)
    (local.set 3 (i32x4.add (local.get 3) (local.get 2)))
    (local.set 4 (i32.add (local.get 4) (local.get 1)))
    (local.set 0 (i32x4.add (local.get 0) (local.get 3)))
    (return_call $vrec (local.get 0) (local.get 1) (local.get 2)))
  (func (export "vrec") (param i32) (result i32 i32 i32 i32)
    (local v128)
    (local.set 1
      (call $vrec (v128.const i32x4 1 2 3 4) (local.get 0)
                  (v128.const i32x4 10 20 30 40)))
    (i32x4.extract_lane 0 (local.get 1))
    (i32x4.extract_lane 1 (local.get 1))
    (i32x4.extract_lane 2 (local.get 1))
    (i32x4.extract_lane 3 (local.get 1)))

  ;; Locals after the arguments: each function sets its own to -1, and the
  ;; callee must find zeros; acc counts the rounds and sums what it found
  (func $dirty (param i32 i64) (result i64)
    (local i64 i64 i64)
    (local.set 1 (i64.add (local.get 1)
      (i64.add (i64.add (local.get 2) (local.get 3))
               (i64.add (local.get 4) (i64.const 1)))))
    (local.set 2 (i64.const -1))
    (local.set 3 (i64.const -1))
    (local.set 4 (i64.const -1))
    (if (result i64) (i32.eqz (local.get 0))
      (then (local.get 1))
      (else
        (local.set 0 (i32.sub (local.get 0) (i32.const 1)))
        (return_call $dirty (local.get 0) (local.get 1)))))
  (func (export "dirty") (param i32) (result i64)
    (return_call $dirty (local.get 0) (i64.const 0)))

  ;; Not in place: reordered, repeated, the arguments a prefix of the
  ;; params, or a traced exnref, which is never an alias. Each still runs
  (func $sub (param i32 i32) (result i32)
    (i32.sub (local.get 0) (local.get 1)))
  (func (export "swap") (param i32 i32) (result i32)
    (return_call $sub (local.get 1) (local.get 0)))
  (func (export "twice") (param i32 i32) (result i32)
    (return_call $sub (local.get 0) (local.get 0)))
  (func (export "inplace") (param i32 i32) (result i32)
    (return_call $sub (local.get 0) (local.get 1)))
  (func (export "prefix") (param i32 i32 i32) (result i32)
    (return_call $sub (local.get 1) (local.get 2)))
  (func $rethrow (param exnref i32)
    (if (i32.eqz (local.get 1)) (then (throw_ref (local.get 0))))
    (return_call $rethrow2 (local.get 0) (local.get 1)))
  (func $rethrow2 (param exnref i32)
    (return_call $rethrow (local.get 0) (i32.sub (local.get 1) (i32.const 1))))
  (func (export "exnref") (param i32) (result i32)
    (block $h (result i32)
      (try_table (catch $e $h)
        (call $rethrow
          (block $k (result exnref)
            (try_table (catch_all_ref $k) (throw $e (local.get 0)))
            (unreachable))
          (local.get 0)))
      (i32.const -1)))

  ;; More callee params than the caller has slots: the arguments start
  ;; at slot 1 and the callee's frame takes slots 0-3, overlapping them
  (func $four (param i32 i32 i32 i32) (result i32)
    (i32.add (i32.mul (local.get 0) (i32.const 1000))
      (i32.add (i32.mul (local.get 1) (i32.const 100))
        (i32.add (i32.mul (local.get 2) (i32.const 10)) (local.get 3)))))
  (func (export "overlap") (param i32) (result i32)
    (return_call $four
      (i32.add (local.get 0) (i32.const 1)) (i32.const 2)
      (i32.const 3) (i32.const 4)))
  (func (export "overlap-local") (param i32) (result i32)
    (local i32 i32 i32)
    (return_call $four (local.get 0) (local.get 1) (local.get 2)
                       (local.get 3)))

  ;; A throw through in-place frames, caught by the export's caller side
  (func $down (param i32 i32) (result i32)
    (if (i32.eqz (local.get 0)) (then (throw $e (local.get 1))))
    (local.set 0 (i32.sub (local.get 0) (i32.const 1)))
    (local.set 1 (i32.add (local.get 1) (i32.const 2)))
    (return_call $down (local.get 0) (local.get 1)))
  (func (export "throw") (param i32) (result i32)
    (block $h (result i32)
      (try_table (result i32) (catch $e $h)
        (call $down (local.get 0) (i32.const 0)))))

  ;; The stack runs out: each level's in-place tail call needs a frame
  ;; of 200 slots, and the callee recurses with an ordinary call
  (func $small (param i32) (result i32)
    (return_call $big (local.get 0)))
  (func $big (param i32) (result i32)
    (local i64 i64 i64 i64 i64 i64 i64 i64 i64 i64
           i64 i64 i64 i64 i64 i64 i64 i64 i64 i64
           i64 i64 i64 i64 i64 i64 i64 i64 i64 i64
           i64 i64 i64 i64 i64 i64 i64 i64 i64 i64
           i64 i64 i64 i64 i64 i64 i64 i64 i64 i64
           i64 i64 i64 i64 i64 i64 i64 i64 i64 i64
           i64 i64 i64 i64 i64 i64 i64 i64 i64 i64
           i64 i64 i64 i64 i64 i64 i64 i64 i64 i64
           i64 i64 i64 i64 i64 i64 i64 i64 i64 i64
           i64 i64 i64 i64 i64 i64 i64 i64 i64 i64
           i64 i64 i64 i64 i64 i64 i64 i64 i64 i64
           i64 i64 i64 i64 i64 i64 i64 i64 i64 i64
           i64 i64 i64 i64 i64 i64 i64 i64 i64 i64
           i64 i64 i64 i64 i64 i64 i64 i64 i64 i64
           i64 i64 i64 i64 i64 i64 i64 i64 i64 i64
           i64 i64 i64 i64 i64 i64 i64 i64 i64 i64
           i64 i64 i64 i64 i64 i64 i64 i64 i64 i64
           i64 i64 i64 i64 i64 i64 i64 i64 i64 i64
           i64 i64 i64 i64 i64 i64 i64 i64 i64 i64
           i64 i64 i64 i64 i64 i64 i64 i64 i64 i64)
    (i32.add (i32.const 1) (call $small (local.get 0))))
  (func (export "exhaust") (param i32) (result i32)
    (return_call $small (local.get 0)))
)

(assert_return (invoke "collatz" (i64.const 1) (i32.const 0) (i32.const 0)
                                 (i32.const 0))
               (i32.const 0))
(assert_return (invoke "collatz" (i64.const 27) (i32.const 7) (i32.const 0)
                                 (i32.const 1))
               (i32.const 0xea49223e))
(assert_return (invoke "collatz-fuel" (i64.const 27)) (i64.const 3757))
(assert_return (invoke "vrec" (i32.const 0))
               (i32.const 1) (i32.const 2) (i32.const 3) (i32.const 4))
(assert_return (invoke "vrec" (i32.const 3))
               (i32.const 61) (i32.const 122) (i32.const 183) (i32.const 244))
(assert_return (invoke "vrec" (i32.const 100000))
               (i32.const 2000001) (i32.const 4000002) (i32.const 6000003)
               (i32.const 8000004))
(assert_return (invoke "dirty" (i32.const 0)) (i64.const 1))
(assert_return (invoke "dirty" (i32.const 1000000)) (i64.const 1000001))
(assert_return (invoke "swap" (i32.const 7) (i32.const 3)) (i32.const -4))
(assert_return (invoke "twice" (i32.const 7) (i32.const 3)) (i32.const 0))
(assert_return (invoke "inplace" (i32.const 7) (i32.const 3)) (i32.const 4))
(assert_return (invoke "prefix" (i32.const 1) (i32.const 7) (i32.const 3))
               (i32.const 4))
(assert_return (invoke "exnref" (i32.const 0)) (i32.const 0))
(assert_return (invoke "exnref" (i32.const 1000)) (i32.const 1000))
(assert_return (invoke "overlap" (i32.const 0)) (i32.const 1234))
(assert_return (invoke "overlap" (i32.const 5)) (i32.const 6234))
(assert_return (invoke "overlap-local" (i32.const 9)) (i32.const 9000))
(assert_return (invoke "throw" (i32.const 0)) (i32.const 0))
(assert_return (invoke "throw" (i32.const 100000)) (i32.const 200000))
(assert_exhaustion (invoke "exhaust" (i32.const 0)) "call stack exhausted")
(assert_return (invoke "inplace" (i32.const 9) (i32.const 2)) (i32.const 7))
