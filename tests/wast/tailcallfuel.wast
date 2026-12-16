;; tailcallfuel.wast: running out of fuel at tail calls (§6.6, §11.1)
;;
;; runner: --level 3.0 --fuel 50
;;
;; Every action gets 50 units, as in fuelout.wast. A tail call charges
;; its callee's entry cost before it moves anything, so endless tail
;; recursion stops with OUTOFFUEL, never exhaustion, and a chain of tail
;; calls costing exactly 50 returns while one costing more stops, also
;; when the arguments are in place.
;;
;; This is free and unencumbered software released into the public domain.

(module
  (import "swashm" "fuel" (func $fuel (result i64)))
  (type $i-i (func (param i32) (result i32)))
  (type $v (func))
  (table 2 funcref)
  (elem (i32.const 0) func $ti $spin-i)
  (func $spin (export "spin")               ;; 1 per call
    (return_call $spin))
  (func $spin-i (export "spin-i")           ;; 2 per call
    (return_call_indirect (type $v) (i32.const 1)))
  (func $t (param i32) (result i32)         ;; 6n + 3
    (if (result i32) (local.get 0)
      (then (return_call $t (i32.sub (local.get 0) (i32.const 1))))
      (else (i32.const 0))))
  (func (export "t") (param i32) (result i32)   ;; 6n + 8
    (nop) (nop) (nop)
    (return_call $t (local.get 0)))
  (func $ti (param i32) (result i32)        ;; 7n + 3
    (if (result i32) (local.get 0)
      (then
        (return_call_indirect (type $i-i)
          (i32.sub (local.get 0) (i32.const 1)) (i32.const 0)))
      (else (i32.const 0))))
  (func (export "ti") (param i32) (result i32)  ;; 7n + 8
    (nop) (nop)
    (return_call_indirect (type $i-i) (local.get 0) (i32.const 0)))
  (func (export "left") (result i64)        ;; 1, then the host reads
    (return_call $fuel))
  ;; Arguments in place (§6.4 rule 8), TCALL base 0: the same charges
  (func $spin-p (export "spin-p") (param i32)   ;; 2 per call
    (return_call $spin-p (local.get 0)))
  (func $tp (param i32) (result i32)        ;; 8n + 3
    (if (result i32) (local.get 0)
      (then
        (local.set 0 (i32.sub (local.get 0) (i32.const 1)))
        (return_call $tp (local.get 0)))
      (else (i32.const 0))))
  (func (export "tp") (param i32) (result i32)  ;; 8n + 10
    (nop) (nop) (nop) (nop) (nop)
    (return_call $tp (local.get 0))))

(assert_exhaustion (invoke "spin") "out of fuel")
(assert_exhaustion (invoke "spin-i") "out of fuel")
(assert_return (invoke "t" (i32.const 7)) (i32.const 0))
(assert_trap (invoke "t" (i32.const 8)) "out of fuel")
(assert_return (invoke "ti" (i32.const 6)) (i32.const 0))
(assert_trap (invoke "ti" (i32.const 7)) "out of fuel")
(assert_return (invoke "left") (i64.const 49))
(assert_exhaustion (invoke "spin-p" (i32.const 0)) "out of fuel")
(assert_return (invoke "tp" (i32.const 5)) (i32.const 0))
(assert_trap (invoke "tp" (i32.const 6)) "out of fuel")
