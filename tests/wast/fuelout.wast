;; fuelout.wast: running out of fuel, exactly (§6.6, §7.5)
;;
;; runner: --fuel 50
;;
;; Every action gets 50 units (the line above is read by
;; tests/CMakeLists.txt). A call that completes consumes exactly its
;; non-free instructions plus dynamic charges, so a call costing 50
;; returns and one costing 51 stops with OUTOFFUEL, which the runner
;; expects for the text "out of fuel". Running out is never stack
;; exhaustion, and a stop leaves the exec usable for the next action.
;;
;; This is free and unencumbered software released into the public domain.

(module
  (memory 1 1)
  (func (export "nop50")                    ;; 50
    (nop) (nop) (nop) (nop) (nop) (nop) (nop) (nop) (nop) (nop)
    (nop) (nop) (nop) (nop) (nop) (nop) (nop) (nop) (nop) (nop)
    (nop) (nop) (nop) (nop) (nop) (nop) (nop) (nop) (nop) (nop)
    (nop) (nop) (nop) (nop) (nop) (nop) (nop) (nop) (nop) (nop)
    (nop) (nop) (nop) (nop) (nop) (nop) (nop) (nop) (nop) (nop))
  (func (export "nop51")                    ;; 51
    (nop) (nop) (nop) (nop) (nop) (nop) (nop) (nop) (nop) (nop)
    (nop) (nop) (nop) (nop) (nop) (nop) (nop) (nop) (nop) (nop)
    (nop) (nop) (nop) (nop) (nop) (nop) (nop) (nop) (nop) (nop)
    (nop) (nop) (nop) (nop) (nop) (nop) (nop) (nop) (nop) (nop)
    (nop) (nop) (nop) (nop) (nop) (nop) (nop) (nop) (nop) (nop)
    (nop))
  (func (export "countdown") (param i32)    ;; 5 per iteration
    (loop $l
      (br_if $l (local.tee 0 (i32.sub (local.get 0) (i32.const 1))))))
  (func (export "fill") (param i32)         ;; 4 + n/32
    (memory.fill (i32.const 0) (i32.const 0) (local.get 0)))
  (func (export "grow") (param i32) (result i32)
    (memory.grow (local.get 0)))            ;; 2, + 2048 per page if it fits
  (func (export "spin")
    (loop $l (br $l)))
  (func $rec (call $rec))
  (func (export "rec") (call $rec)))

(assert_return (invoke "nop50"))
(assert_trap (invoke "nop51") "out of fuel")
(assert_return (invoke "countdown" (i32.const 10)))
(assert_trap (invoke "countdown" (i32.const 11)) "out of fuel")
(assert_return (invoke "fill" (i32.const 1503)))
(assert_trap (invoke "fill" (i32.const 1504)) "out of fuel")
(assert_return (invoke "grow" (i32.const 1)) (i32.const -1))
(assert_trap (invoke "spin") "out of fuel")
(assert_exhaustion (invoke "rec") "out of fuel")
(assert_return (invoke "nop50"))

(module
  (memory 1 2)
  (func (export "grow") (param i32) (result i32)
    (memory.grow (local.get 0))))
(assert_trap (invoke "grow" (i32.const 1)) "out of fuel")
(assert_return (invoke "grow" (i32.const 0)) (i32.const 1))
