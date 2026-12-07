;; yield.wast: the runner's swashm.yield around side effects (§9.2)
;;
;; Effects before a yield happen once, in every mode: the runner
;; resumes the stop, and under --reenter, whose trampoline's nested call
;; cannot resume, the yield returns at once instead of the call being
;; tried again. Each action's fuel is in the digest, which every mode
;; must reproduce (tests/CMakeLists.txt: wast-digest-MODE); "fuel" reads
;; the cost of a yield from inside, as fuel.wast does.
;;
;; This is free and unencumbered software released into the public domain.

(module
  (import "swashm" "yield" (func $yield))
  (import "swashm" "fuel" (func $fuel (result i64)))
  (memory 1)
  (global $g (mut i32) (i32.const 0))

  (func $bump
    (global.set $g (i32.add (global.get $g) (i32.const 1)))
    (i32.store (i32.const 0)
      (i32.add (i32.load (i32.const 0)) (i32.const 1))))

  (func (export "count") (result i32)
    (call $bump)
    (call $yield)
    (global.get $g))
  (func (export "twice") (result i32)
    (call $bump)
    (call $yield)
    (call $bump)
    (call $yield)
    (global.get $g))
  (func (export "loop") (param i32) (result i32)
    (loop $l
      (call $bump)
      (call $yield)
      (br_if $l (local.tee 0 (i32.sub (local.get 0) (i32.const 1)))))
    (global.get $g))
  (func $deep (param i32)
    (call $bump)
    (if (local.get 0)
      (then (call $deep (i32.sub (local.get 0) (i32.const 1))))
      (else (call $yield))))
  (func (export "deep") (param i32) (result i32)
    (call $deep (local.get 0))
    (global.get $g))
  (func $y                                  ;; 1: the call instruction
    (call $yield))
  (func (export "fuel") (result i64)
    (local i64)
    (local.set 0 (call $fuel))
    (call $y)
    (i64.sub (local.get 0) (call $fuel)))
  (func (export "global") (result i32) (global.get $g))
  (func (export "memory") (result i32) (i32.load (i32.const 0))))

(assert_return (invoke "count") (i32.const 1))
(assert_return (invoke "twice") (i32.const 3))
(assert_return (invoke "loop" (i32.const 5)) (i32.const 8))
(assert_return (invoke "deep" (i32.const 3)) (i32.const 12))
(assert_return (invoke "global") (i32.const 12))
(assert_return (invoke "memory") (i32.const 12))
(assert_return (invoke "fuel") (i64.const 1))
(assert_return (invoke "count") (i32.const 13))
