;; fuelout.wast: running out of fuel in a throw, exactly (§11.7)
;;
;; runner: --level 3.0 --fuel 102
;;
;; Every action gets 102 units. The search for a throw's handler is paid
;; as it goes, so a budget may end in the middle of it, and all of the
;; budget is then spent; or after it, before the landing, whose region is
;; paid whole or not at all. Either way the call stops with OUTOFFUEL,
;; and the fuel it used, which the digests hold, may not depend on the
;; sizes of the grants (--chunk), nor on whether the call is a nested one
;; that can't resume (--reenter). A throw that fuel can just pay lands.
;; The comments below give each call's cost.
;;
;; This is free and unencumbered software released into the public domain.

(module
  (import "swashm" "tag" (tag $ht (param i32)))
  (import "swashm" "throw" (func $hthrow (param i32)))
  (import "swashm" "reenter" (func $reenter (param funcref i32) (result i32)))
  (tag $e)
  (elem declare func $caught)

  ;; n + 1 frames of four try_tables without clauses, the last throwing:
  ;; 6 n + 3 units to get there, 5 for each frame passed
  (func $deep (param $n i32)
    (try_table (try_table (try_table (try_table
      (if (local.get $n)
        (then (call $deep (i32.sub (local.get $n) (i32.const 1))))
        (else (throw $e))))))))
  ;; 4 for the body, $deep's, a clause, the landing's 1: 11 n + 14
  (func $caught (export "caught") (param $n i32) (result i32)
    (block $h
      (try_table (catch_all $h) (call $deep (local.get $n)))
      (return (i32.const 0)))
    (i32.const 1))
  ;; The same with a landing of 20: 11 n + 33
  (func (export "landing") (param $n i32) (result i32)
    (block $h
      (try_table (catch_all $h) (call $deep (local.get $n)))
      (return (i32.const 0)))
    (nop) (nop) (nop) (nop) (nop) (nop) (nop) (nop) (nop) (nop)
    (nop) (nop) (nop) (nop) (nop) (nop) (nop) (nop) (nop)
    (i32.const 1))
  ;; Nobody catches: 11 n + 11, the object's 16 bytes for nothing
  (func (export "uncaught") (param $n i32) (call $deep (local.get $n)))

  ;; n + 1 frames that call or throw after three closed try_tables:
  ;; 7 n + 4 units to get there, 4 for each frame passed
  (func $past (param $n i32)
    (try_table (try_table (catch_all 0) (try_table (nop))))
    (if (local.get $n)
      (then (call $past (i32.sub (local.get $n) (i32.const 1))))
      (else (throw $e))))
  ;; 11 n + 14
  (func (export "closed") (param $n i32) (result i32)
    (block $h
      (try_table (catch_all $h) (call $past (local.get $n)))
      (return (i32.const 0)))
    (i32.const 1))

  ;; $deep with a host function's throw, a call of 2 units
  (func $hdeep (param $n i32)
    (try_table (try_table (try_table (try_table
      (if (local.get $n)
        (then (call $hdeep (i32.sub (local.get $n) (i32.const 1))))
        (else (call $hthrow (local.get $n)))))))))
  ;; 11 n + 16, with the landing's drop
  (func (export "host") (param $n i32) (result i32)
    (block $h (result i32)
      (try_table (catch $ht $h) (call $hdeep (local.get $n)))
      (return (i32.const 0)))
    (drop)
    (i32.const 1))

  ;; $caught as a nested call: 11 n + 17
  (func (export "nested") (param $n i32) (result i32)
    (call $reenter (ref.func $caught) (local.get $n)))
)

(assert_return (invoke "caught" (i32.const 0)) (i32.const 1))
(assert_return (invoke "caught" (i32.const 8)) (i32.const 1))   ;; all 102
(assert_trap (invoke "caught" (i32.const 9)) "out of fuel")     ;; 113
(assert_trap (invoke "caught" (i32.const 12)) "out of fuel")
(assert_trap (invoke "caught" (i32.const 15)) "out of fuel")    ;; 5 left
(assert_trap (invoke "caught" (i32.const 16)) "out of fuel")    ;; no throw

(assert_return (invoke "landing" (i32.const 6)) (i32.const 1))  ;; 99
(assert_trap (invoke "landing" (i32.const 7)) "out of fuel")    ;; uses 90
(assert_trap (invoke "landing" (i32.const 8)) "out of fuel")    ;; uses 101
(assert_trap (invoke "landing" (i32.const 9)) "out of fuel")    ;; uses 102

(assert_exception (invoke "uncaught" (i32.const 8)))            ;; 99
(assert_trap (invoke "uncaught" (i32.const 9)) "out of fuel")

(assert_return (invoke "closed" (i32.const 8)) (i32.const 1))   ;; all 102
(assert_trap (invoke "closed" (i32.const 9)) "out of fuel")
(assert_trap (invoke "closed" (i32.const 13)) "out of fuel")

(assert_return (invoke "host" (i32.const 7)) (i32.const 1))     ;; 93
(assert_trap (invoke "host" (i32.const 8)) "out of fuel")       ;; 104
(assert_trap (invoke "host" (i32.const 12)) "out of fuel")

(assert_return (invoke "nested" (i32.const 7)) (i32.const 1))   ;; 94
(assert_trap (invoke "nested" (i32.const 8)) "out of fuel")     ;; 105
(assert_trap (invoke "nested" (i32.const 12)) "out of fuel")

;; The exec is as good as new
(assert_return (invoke "caught" (i32.const 8)) (i32.const 1))
