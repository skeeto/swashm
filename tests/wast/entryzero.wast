;; entryzero.wast: a zero set to a declared local on entry (§6.4 rule 7)
;;
;; runner: --level 3.0
;;
;; Entry zeroes the declared locals, so the translator emits nothing for
;; a zero constant set to one before anything is emitted at the top
;; level. Each function here sits on an edge of that rule: a parameter,
;; -0.0 (not all-bits zero), a repeated zero, a tee whose result is used,
;; a nonzero then a zero, a block or an if that writes first, a loop at
;; cell zero that needs its zero every iteration, a reference local, and
;; a self tail call, whose frame entry zeroes again.
;;
;; This is free and unencumbered software released into the public domain.

(module
  (func (export "param") (param i32) (result i32)
    (local.set 0 (i32.const 0))
    (local.get 0))

  (func (export "negzero64") (result i64)
    (local f64)
    (local.set 0 (f64.const -0))
    (i64.reinterpret_f64 (local.get 0)))

  (func (export "negzero32") (result i32)
    (local f32)
    (local.set 0 (f32.const -0))
    (i32.reinterpret_f32 (local.get 0)))

  (func (export "repeat") (param i32) (result i64)
    (local i32 i64)
    (local.set 1 (i32.const 0))
    (local.set 2 (i64.const 0))
    (local.set 1 (i32.const 0))
    (local.set 1 (i32.add (local.get 1) (local.get 0)))
    (i64.add (local.get 2) (i64.extend_i32_u (local.get 1))))

  (func (export "tee") (param i32) (result i32)
    (local i32)
    (i32.add
      (i32.add (local.tee 1 (i32.const 0)) (local.get 0))
      (local.get 1)))

  (func (export "nonzero") (result i32)
    (local i32)
    (local.set 0 (i32.const 5))
    (local.set 0 (i32.const 0))
    (local.get 0))

  (func (export "block") (result i32)
    (local i32)
    (block (local.set 0 (i32.const 3)))
    (local.set 0 (i32.const 0))
    (local.get 0))

  (func (export "if") (param i32) (result i32)
    (local i32)
    (if (local.get 0) (then (local.set 1 (i32.const 9))))
    (local.set 1 (i32.const 0))
    (local.get 1))

  ;; 7 per iteration: a skipped zero would make it 7, 14, 21, ...
  (func (export "loop") (param i32) (result i32)
    (local i32 i32 i32)
    (loop
      (local.set 1 (i32.const 0))
      (local.set 1 (i32.add (local.get 1) (i32.const 7)))
      (local.set 3 (i32.add (local.get 3) (local.get 1)))
      (br_if 0 (i32.lt_u (local.tee 2 (i32.add (local.get 2) (i32.const 1)))
                         (local.get 0))))
    (local.get 3))

  (func (export "ref") (result i32)
    (local funcref)
    (local.set 0 (ref.null func))
    (ref.is_null (local.get 0)))

  ;; The local is stale from the previous frame unless entry zeroes it
  (func $tail (export "tail") (param i32) (result i32)
    (local i32)
    (local.set 1 (i32.const 0))
    (local.set 1 (i32.add (local.get 1) (local.get 0)))
    (if (local.get 0)
      (then (return_call $tail (i32.sub (local.get 0) (i32.const 1)))))
    (local.get 1)))

(assert_return (invoke "param" (i32.const 5)) (i32.const 0))
(assert_return (invoke "negzero64") (i64.const 0x8000000000000000))
(assert_return (invoke "negzero32") (i32.const 0x80000000))
(assert_return (invoke "repeat" (i32.const 6)) (i64.const 6))
(assert_return (invoke "tee" (i32.const 4)) (i32.const 4))
(assert_return (invoke "nonzero") (i32.const 0))
(assert_return (invoke "block") (i32.const 0))
(assert_return (invoke "if" (i32.const 1)) (i32.const 0))
(assert_return (invoke "if" (i32.const 0)) (i32.const 0))
(assert_return (invoke "loop" (i32.const 1)) (i32.const 7))
(assert_return (invoke "loop" (i32.const 3)) (i32.const 21))
(assert_return (invoke "ref") (i32.const 1))
(assert_return (invoke "tail" (i32.const 3)) (i32.const 0))
