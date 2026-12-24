;; fuelmove.wast: the fuel of values that branches on references carry
;; (§6.6, SWASHM_FUELVERSION 3)
;;
;; runner: --level 3.0
;;
;; ../fuelmove.wast's cases for br_on_null, br_on_non_null, br_on_cast,
;; br_on_cast_fail and return_call_ref: a unit for every 4 slots that the
;; label, or the call, takes, taken or not.
;;
;; This is free and unencumbered software released into the public domain.

(module
  (import "swashm" "fuel" (func $fuel (result i64)))
  (type $four (func (result i32 i32 i32 i32)))
  (type $five (func (param i32 i32 i32 i32 i32)))
  (type $s (struct))
  (elem declare func $sink5)

  ;; br_on_null doesn't carry its operand, the others do. 4 constants,
  ;; the operand, the branch's 1 + 1, and the drops
  (func $null4 (param funcref)
    (block $n (type $four)
      (i32.const 1) (i32.const 2) (i32.const 3) (i32.const 4)
      (br_on_null $n (local.get 0))
      (drop))
    (drop) (drop) (drop) (drop))
  (func $nonnull4 (param funcref)
    (block $n (result i32 i32 i32 (ref func))
      (i32.const 1) (i32.const 2) (i32.const 3)
      (br_on_non_null $n (local.get 0))
      (unreachable))
    (drop) (drop) (drop) (drop))
  (func $cast4 (param anyref)
    (block $n (result i32 i32 i32 (ref null $s))
      (i32.const 1) (i32.const 2) (i32.const 3)
      (br_on_cast $n anyref (ref null $s) (local.get 0))
      (unreachable))
    (drop) (drop) (drop) (drop))
  (func $castfail4 (param anyref)
    (block $n (result i32 i32 i32 anyref)
      (i32.const 1) (i32.const 2) (i32.const 3)
      (br_on_cast_fail $n anyref (ref null $s) (local.get 0))
      (drop) (i32.const 4) (ref.i31))
    (drop) (drop) (drop) (drop))

  ;; 5 constants, the reference, 1 and 5/4
  (func $sink5 (type $five))
  (func $tailref5
    (return_call_ref $five
      (i32.const 1) (i32.const 2) (i32.const 3) (i32.const 4) (i32.const 5)
      (ref.func $sink5)))

  (func (export "null4") (result i64) (local i64)
    (local.set 0 (call $fuel))
    (call $null4 (ref.null func))
    (i64.sub (local.get 0) (call $fuel)))
  (func (export "null4not") (result i64) (local i64)
    (local.set 0 (call $fuel))
    (call $null4 (ref.func $sink5))
    (i64.sub (local.get 0) (call $fuel)))
  (func (export "nonnull4") (result i64) (local i64)
    (local.set 0 (call $fuel))
    (call $nonnull4 (ref.func $sink5))
    (i64.sub (local.get 0) (call $fuel)))
  (func (export "cast4") (result i64) (local i64)
    (local.set 0 (call $fuel))
    (call $cast4 (ref.null any))
    (i64.sub (local.get 0) (call $fuel)))
  (func (export "castfail4") (result i64) (local i64)
    (local.set 0 (call $fuel))
    (call $castfail4 (ref.i31 (i32.const 0)))
    (i64.sub (local.get 0) (call $fuel)))
  (func (export "castfail4not") (result i64) (local i64)
    (local.set 0 (call $fuel))
    (call $castfail4 (ref.null any))
    (i64.sub (local.get 0) (call $fuel)))
  (func (export "tailref5") (result i64) (local i64)
    (local.set 0 (call $fuel))
    (call $tailref5)
    (i64.sub (local.get 0) (call $fuel))))

(assert_return (invoke "null4") (i64.const 11))
(assert_return (invoke "null4not") (i64.const 12))
(assert_return (invoke "nonnull4") (i64.const 10))
(assert_return (invoke "cast4") (i64.const 10))
(assert_return (invoke "castfail4") (i64.const 10))
(assert_return (invoke "castfail4not") (i64.const 13))
(assert_return (invoke "tailref5") (i64.const 8))
