;; mirror64.wast: i64 compares with a constant on the left that doesn't
;; fit imm32. The translator mirrors a compare to put a constant on the
;; right as an immediate; where no immediate form applies the operands
;; must go back, or the relation inverts (xlat.cpp xbinary).
;;
;; This is free and unencumbered software released into the public domain.

(module
  (func (export "lt_s") (param i64) (result i32)
    (i64.lt_s (i64.const 0x100000000) (local.get 0)))
  (func (export "gt_s") (param i64) (result i32)
    (i64.gt_s (i64.const -0x100000000) (local.get 0)))
  (func (export "le_u") (param i64) (result i32)
    (i64.le_u (i64.const 0x100000000) (local.get 0)))
  (func (export "ge_u") (param i64) (result i32)
    (i64.ge_u (i64.const 0x100000000) (local.get 0)))
  (func (export "brlt") (param i64) (result i32)
    (block $b (br_if $b (i64.lt_s (i64.const 0x100000000) (local.get 0)))
      (return (i32.const 0)))
    (i32.const 1))
  (func (export "ifge") (param i64) (result i32)
    (if (result i32) (i64.ge_s (i64.const 0x100000000) (local.get 0))
      (then (i32.const 1)) (else (i32.const 0)))))

(assert_return (invoke "lt_s" (i64.const 0)) (i32.const 0))
(assert_return (invoke "lt_s" (i64.const 0x100000000)) (i32.const 0))
(assert_return (invoke "lt_s" (i64.const 0x200000000)) (i32.const 1))
(assert_return (invoke "lt_s" (i64.const -1)) (i32.const 0))
(assert_return (invoke "gt_s" (i64.const 0)) (i32.const 0))
(assert_return (invoke "gt_s" (i64.const -0x200000000)) (i32.const 1))
(assert_return (invoke "le_u" (i64.const 0)) (i32.const 0))
(assert_return (invoke "le_u" (i64.const 0x100000000)) (i32.const 1))
(assert_return (invoke "le_u" (i64.const -1)) (i32.const 1))
(assert_return (invoke "ge_u" (i64.const 0)) (i32.const 1))
(assert_return (invoke "ge_u" (i64.const 0x100000001)) (i32.const 0))
(assert_return (invoke "brlt" (i64.const 0)) (i32.const 0))
(assert_return (invoke "brlt" (i64.const 0x200000000)) (i32.const 1))
(assert_return (invoke "ifge" (i64.const 0)) (i32.const 1))
(assert_return (invoke "ifge" (i64.const 0x100000001)) (i32.const 0))
