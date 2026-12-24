;; fuelmove.wast: the fuel that carried values cost (§6.6,
;; SWASHM_FUELVERSION 2)
;;
;; runner: --level 3.0
;;
;; As in fuel.wast, each export measures one callee by two swashm.fuel
;; reads around it. A branch, a return and a function's end that is
;; reached cost n / 4 beyond their instruction (an end has none), for n
;; slots of values, a v128 two: by their types, whether or not the values
;; are in place already, or a conditional branch is taken. A tail call
;; carries its callee's parameters or results, whichever are more. Below
;; 4 slots nothing changes, as in version 1. gc/fuelmove.wast has the
;; branches on references, eh/fuel.wast catches.
;;
;; This is free and unencumbered software released into the public domain.

(module
  (import "swashm" "fuel" (func $fuel (result i64)))
  (type $four (func (result i32 i32 i32 i32)))
  (type $five (func (param i32 i32 i32 i32 i32)))
  (table $t funcref (elem $sink5))

  ;; The function's end: 3 + 0, 4 + 1, 7 + 1, 8 + 2, and 3 + 5/4
  (func $end3 (result i32 i32 i32)
    (i32.const 1) (i32.const 2) (i32.const 3))
  (func $end4 (type $four)
    (i32.const 1) (i32.const 2) (i32.const 3) (i32.const 4))
  (func $end7 (result i32 i32 i32 i32 i32 i32 i32)
    (i32.const 1) (i32.const 2) (i32.const 3) (i32.const 4)
    (i32.const 5) (i32.const 6) (i32.const 7))
  (func $end8 (result i32 i32 i32 i32 i32 i32 i32 i32)
    (i32.const 1) (i32.const 2) (i32.const 3) (i32.const 4)
    (i32.const 5) (i32.const 6) (i32.const 7) (i32.const 8))
  (func $endv (result v128 i64 v128)
    (v128.const i64x2 1 2) (i64.const 3) (v128.const i64x2 4 5))

  ;; 4 + 1 + 1, by return and by a br to the function's label. A br_if
  ;; there costs the same, and the end is reached only if it isn't taken
  (func $return4 (type $four)
    (i32.const 1) (i32.const 2) (i32.const 3) (i32.const 4)
    (return))
  (func $brout4 (type $four)
    (i32.const 1) (i32.const 2) (i32.const 3) (i32.const 4)
    (br 0))
  (func $brifout4 (param i32) (result i32 i32 i32 i32)
    (i32.const 1) (i32.const 2) (i32.const 3) (i32.const 4)
    (br_if 0 (local.get 0)))

  ;; Values of a block: 4, the branch's 1 + 1, and 4 drops; br_if and
  ;; br_table have an operand more. $br4up's values must move
  (func $br4
    (block (type $four)
      (i32.const 1) (i32.const 2) (i32.const 3) (i32.const 4)
      (br 0))
    (drop) (drop) (drop) (drop))
  (func $br4up
    (block (type $four)
      (i32.const 0)
      (i32.const 1) (i32.const 2) (i32.const 3) (i32.const 4)
      (br 0))
    (drop) (drop) (drop) (drop))
  (func $brif4 (param i32)
    (block (type $four)
      (i32.const 1) (i32.const 2) (i32.const 3) (i32.const 4)
      (br_if 0 (local.get 0)))
    (drop) (drop) (drop) (drop))
  (func $brtable4 (param i32)
    (block $a (type $four)
      (block $b (type $four)
        (i32.const 1) (i32.const 2) (i32.const 3) (i32.const 4)
        (br_table $a $b (local.get 0))))
    (drop) (drop) (drop) (drop))

  ;; A loop's parameters, moved down a slot each time round: 7 a turn,
  ;; and 9 around them
  (func $loop4 (param i32)
    (i32.const 1) (i32.const 2) (i32.const 3) (i32.const 4)
    (loop $l (param i32 i32 i32 i32) (result i32 i32 i32 i32)
      (i32.const 9)
      (br_if $l (local.tee 0 (i32.sub (local.get 0) (i32.const 1))))
      (drop))
    (drop) (drop) (drop) (drop))

  ;; Tail calls: 5 constants, 1, and 5/4; and by results, 1 and 8/4 for
  ;; the call, then $end8's 10
  (func $sink5 (type $five))
  (func $tail5
    (return_call $sink5
      (i32.const 1) (i32.const 2) (i32.const 3) (i32.const 4) (i32.const 5)))
  (func $tailindirect5
    (return_call_indirect $t (type $five)
      (i32.const 1) (i32.const 2) (i32.const 3) (i32.const 4) (i32.const 5)
      (i32.const 0)))
  (func $tailinplace5 (type $five)
    (return_call $sink5 (local.get 0) (local.get 1) (local.get 2)
                        (local.get 3) (local.get 4)))
  (func $tail8 (result i32 i32 i32 i32 i32 i32 i32 i32)
    (return_call $end8))

  (func (export "end3") (result i64) (local i64)
    (local.set 0 (call $fuel))
    (call $end3) (drop) (drop) (drop)
    (i64.sub (local.get 0) (call $fuel)))
  (func (export "end4") (result i64) (local i64)
    (local.set 0 (call $fuel))
    (call $end4) (drop) (drop) (drop) (drop)
    (i64.sub (local.get 0) (call $fuel)))
  (func (export "end7") (result i64) (local i64)
    (local.set 0 (call $fuel))
    (call $end7) (drop) (drop) (drop) (drop) (drop) (drop) (drop)
    (i64.sub (local.get 0) (call $fuel)))
  (func (export "end8") (result i64) (local i64)
    (local.set 0 (call $fuel))
    (call $end8) (drop) (drop) (drop) (drop) (drop) (drop) (drop) (drop)
    (i64.sub (local.get 0) (call $fuel)))
  (func (export "endv") (result i64) (local i64)
    (local.set 0 (call $fuel))
    (call $endv) (drop) (drop) (drop)
    (i64.sub (local.get 0) (call $fuel)))
  (func (export "return4") (result i64) (local i64)
    (local.set 0 (call $fuel))
    (call $return4) (drop) (drop) (drop) (drop)
    (i64.sub (local.get 0) (call $fuel)))
  (func (export "brout4") (result i64) (local i64)
    (local.set 0 (call $fuel))
    (call $brout4) (drop) (drop) (drop) (drop)
    (i64.sub (local.get 0) (call $fuel)))
  (func (export "brifout4") (param i32) (result i64) (local i64)
    (local.set 1 (call $fuel))
    (call $brifout4 (local.get 0)) (drop) (drop) (drop) (drop)
    (i64.sub (local.get 1) (call $fuel)))
  (func (export "br4") (result i64) (local i64)
    (local.set 0 (call $fuel))
    (call $br4)
    (i64.sub (local.get 0) (call $fuel)))
  (func (export "br4up") (result i64) (local i64)
    (local.set 0 (call $fuel))
    (call $br4up)
    (i64.sub (local.get 0) (call $fuel)))
  (func (export "brif4") (param i32) (result i64) (local i64)
    (local.set 1 (call $fuel))
    (call $brif4 (local.get 0))
    (i64.sub (local.get 1) (call $fuel)))
  (func (export "brtable4") (param i32) (result i64) (local i64)
    (local.set 1 (call $fuel))
    (call $brtable4 (local.get 0))
    (i64.sub (local.get 1) (call $fuel)))
  (func (export "loop4") (param i32) (result i64) (local i64)
    (local.set 1 (call $fuel))
    (call $loop4 (local.get 0))
    (i64.sub (local.get 1) (call $fuel)))
  (func (export "tail5") (result i64) (local i64)
    (local.set 0 (call $fuel))
    (call $tail5)
    (i64.sub (local.get 0) (call $fuel)))
  (func (export "tailindirect5") (result i64) (local i64)
    (local.set 0 (call $fuel))
    (call $tailindirect5)
    (i64.sub (local.get 0) (call $fuel)))
  (func (export "tailinplace5") (result i64) (local i64)
    (local.set 0 (call $fuel))
    (call $tailinplace5
      (i32.const 1) (i32.const 2) (i32.const 3) (i32.const 4) (i32.const 5))
    (i64.sub (local.get 0) (call $fuel)))
  (func (export "tail8") (result i64) (local i64)
    (local.set 0 (call $fuel))
    (call $tail8) (drop) (drop) (drop) (drop) (drop) (drop) (drop) (drop)
    (i64.sub (local.get 0) (call $fuel))))

(assert_return (invoke "end3") (i64.const 3))
(assert_return (invoke "end4") (i64.const 5))
(assert_return (invoke "end7") (i64.const 8))
(assert_return (invoke "end8") (i64.const 10))
(assert_return (invoke "endv") (i64.const 4))
(assert_return (invoke "return4") (i64.const 6))
(assert_return (invoke "brout4") (i64.const 6))
(assert_return (invoke "brifout4" (i32.const 1)) (i64.const 7))
(assert_return (invoke "brifout4" (i32.const 0)) (i64.const 8))
(assert_return (invoke "br4") (i64.const 10))
(assert_return (invoke "br4up") (i64.const 11))
(assert_return (invoke "brif4" (i32.const 1)) (i64.const 11))
(assert_return (invoke "brif4" (i32.const 0)) (i64.const 11))
(assert_return (invoke "brtable4" (i32.const 0)) (i64.const 11))
(assert_return (invoke "brtable4" (i32.const 1)) (i64.const 11))
(assert_return (invoke "brtable4" (i32.const 9)) (i64.const 11))
(assert_return (invoke "loop4" (i32.const 1)) (i64.const 16))
(assert_return (invoke "loop4" (i32.const 1000)) (i64.const 7009))
(assert_return (invoke "tail5") (i64.const 7))
(assert_return (invoke "tailindirect5") (i64.const 8))
(assert_return (invoke "tailinplace5") (i64.const 7))
(assert_return (invoke "tail8") (i64.const 13))
