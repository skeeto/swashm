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
  (func (export "copy50") (param i32) (local i32)  ;; 10, then 10 per iteration
    (nop) (nop) (nop) (nop) (nop) (nop) (nop)
    (block
      (loop
        (br_if 1 (i32.eqz (local.get 0)))
        (local.set 0 (i32.add (local.get 0) (i32.const -1)))
        (local.set 1 (local.get 0))
        (br 0))))                         ;; COPY, BR: fused BRCOPY
  (func (export "copystop") (param i32) (local i32)    ;; 13, then 10 each
    (nop) (nop) (nop) (nop) (nop) (nop) (nop) (nop) (nop) (nop)
    (block
      (loop
        (br_if 1 (i32.eqz (local.get 0)))
        (local.set 0 (i32.add (local.get 0) (i32.const -1)))
        (local.set 1 (local.get 0))
        (br 0))))
  (func (export "copyspin") (local i32 i32)
    (loop $l (local.set 0 (local.get 1)) (br $l)))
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
(assert_return (invoke "copy50" (i32.const 4)))
(assert_trap (invoke "copy50" (i32.const 5)) "out of fuel")
(assert_return (invoke "copystop" (i32.const 3)))
(assert_trap (invoke "copystop" (i32.const 4)) "out of fuel")  ;; at the br
(assert_trap (invoke "copyspin") "out of fuel")
(assert_exhaustion (invoke "rec") "out of fuel")
(assert_return (invoke "nop50"))

(module
  (memory 1 2)
  (func (export "grow") (param i32) (result i32)
    (memory.grow (local.get 0))))
(assert_trap (invoke "grow" (i32.const 1)) "out of fuel")
(assert_return (invoke "grow" (i32.const 0)) (i32.const 1))

;; Running out at the first charge after a host call's return, which
;; run() refills the fuel register for (§7.4): hostloop's br_if, 7 per
;; iteration, and hostfill's n/32, 6 + n/32 in all. Under --chunk each
;; stop there resumes at that charge, never at the call.
(module
  (import "swashm" "fuel" (func $fuel (result i64)))
  (memory 1)
  (func (export "hostloop") (param i32)     ;; 7 per iteration
    (loop $l
      (drop (call $fuel))
      (br_if $l (local.tee 0 (i32.sub (local.get 0) (i32.const 1))))))
  (func (export "hostfill") (param i32)     ;; 6 + n/32
    (drop (call $fuel))
    (memory.fill (i32.const 0) (i32.const 0) (local.get 0))))
(assert_return (invoke "hostloop" (i32.const 7)))
(assert_trap (invoke "hostloop" (i32.const 8)) "out of fuel")
(assert_return (invoke "hostfill" (i32.const 1439)))
(assert_trap (invoke "hostfill" (i32.const 1440)) "out of fuel")
(assert_return (invoke "hostloop" (i32.const 1)))
