;; subtype.wast: declared subtypes of function types, sub and sub final
;;
;; runner: --level 3.0
;;
;; The function-only cases of the spec's gc/type-subtyping.wast (gc/ is
;; left out of spec3, and GC is not in M9's scope), each struct partner
;; of a rec group replaced by a function type with the same references,
;; and those of its run-time cases that need no ref.test or ref.cast;
;; then more: a declared supertype must be earlier, not final, and
;; matched (contravariant parameters, covariant results), and every
;; place a value flows accepts a subtype (§11.6): arguments, results,
;; locals, globals, tables, branches, select, call_ref and
;; call_indirect's display test, at load, link and run time.
;;
;; This is free and unencumbered software released into the public domain.

;; Definitions

(module
  (type $x (sub (func)))
  (type $x' (sub $x (func)))

  (type $f1 (sub (func (param (ref $x')) (result funcref))))
  (type $f2 (sub $f1 (func (param (ref $x)) (result (ref func)))))
  (type $f3 (sub $f2 (func (param (ref null $x)) (result (ref $x)))))
  (type $f4 (sub $f3 (func (param (ref null func)) (result (ref $x')))))
)

(module
  (type $e0 (sub (func (result funcref))))
  (type $e1 (sub $e0 (func (result (ref null $e0)))))
  (type $e2 (sub $e1 (func (result (ref $e1)))))
  (type $e3 (sub final $e2 (func (result (ref $e2)))))
)


;; Recursive definitions

(module
  (type $t (sub (func (param funcref))))
  (rec (type $r (sub $t (func (param funcref)))))
  (type $t' (sub $r (func (param funcref))))
)

(module
  (rec
    (type $r1 (sub (func (param i32 (ref $r1)))))
  )
  (rec
    (type $r2 (sub $r1 (func (param i32 (ref $r1)))))
    (type $r3 (sub $r1 (func (param i32 (ref $r1)))))
  )
)


;; Subsumption

(module
  (rec
    (type $t1 (sub (func (param i32 (ref $t3)))))
    (type $t2 (sub $t1 (func (param i32 (ref $t2)))))
    (type $t3 (sub $t2 (func (param i32 (ref $t1)))))
  )

  (func $f1 (param $r (ref $t1))
    (call $f1 (local.get $r))
  )
  (func $f2 (param $r (ref $t2))
    (call $f1 (local.get $r))
    (call $f2 (local.get $r))
  )
  (func $f3 (param $r (ref $t3))
    (call $f1 (local.get $r))
    (call $f2 (local.get $r))
    (call $f3 (local.get $r))
  )
)

(module
  (rec
    (type $t1 (sub (func (result i32 (ref $u1)))))
    (type $u1 (sub (func (result f32 (ref $t1)))))
  )

  (rec
    (type $t2 (sub $t1 (func (result i32 (ref $u3)))))
    (type $u2 (sub $u1 (func (result f32 (ref $t3)))))
    (type $t3 (sub $t1 (func (result i32 (ref $u2)))))
    (type $u3 (sub $u1 (func (result f32 (ref $t2)))))
  )

  (func $f1 (param $r (ref $t1))
    (call $f1 (local.get $r))
  )
  (func $f2 (param $r (ref $t2))
    (call $f1 (local.get $r))
    (call $f2 (local.get $r))
  )
  (func $f3 (param $r (ref $t3))
    (call $f1 (local.get $r))
    (call $f3 (local.get $r))
  )
)

(module
  (rec (type $f1 (sub (func))) (type (func (param (ref $f1)))))
  (rec (type $f2 (sub (func))) (type (func (param (ref $f2)))))
  (rec (type $g1 (sub $f1 (func))) (type (func (param i32))))
  (rec (type $g2 (sub $f2 (func))) (type (func (param i32))))
  (func $g (type $g2))
  (global (ref $g1) (ref.func $g))
)

(module
  (rec (type $f1 (sub (func))) (type $s1 (sub (func (param (ref $f1))
    (result funcref funcref funcref funcref)))))
  (rec (type $f2 (sub (func))) (type $s2 (sub (func (param (ref $f2))
    (result funcref funcref funcref funcref)))))
  (rec
    (type $g1 (sub $f1 (func)))
    (type (sub $s1
      (func (param (ref $f1)) (result (ref $f1) (ref $f2) (ref $f2)
                               (ref $g1)))))
  )
  (rec
    (type $g2 (sub $f2 (func)))
    (type (sub $s2
      (func (param (ref $f1)) (result (ref $f2) (ref $f1) (ref $f2)
                               (ref $g2)))))
  )
  (func $g (type $g2))
  (global (ref $g1) (ref.func $g))
)

(assert_invalid
  (module
    (rec (type $f1 (sub (func))) (type (func (param (ref $f1)))))
    (rec (type $f2 (sub (func))) (type (func (param (ref $f1)))))
    (rec (type $g1 (sub $f1 (func))) (type (func (param i32))))
    (rec (type $g2 (sub $f2 (func))) (type (func (param i32))))
    (func $g (type $g2))
    (global (ref $g1) (ref.func $g))
  )
  "type mismatch"
)

(module
  (rec (type $f1 (sub (func))) (type (func (param (ref $f1)))))
  (rec (type $f2 (sub (func))) (type (func (param (ref $f2)))))
  (rec (type $g (sub $f1 (func))) (type (func (param i32))))
  (func $g (type $g))
  (global (ref $f1) (ref.func $g))
)

(module
  (rec (type $f11 (sub (func (result (ref func)))))
       (type $f12 (sub $f11 (func (result (ref $f11))))))
  (rec (type $f21 (sub (func (result (ref func)))))
       (type $f22 (sub $f21 (func (result (ref $f21))))))
  (func $f11 (type $f11) (unreachable))
  (func $f12 (type $f12) (unreachable))
  (global (ref $f11) (ref.func $f11))
  (global (ref $f21) (ref.func $f11))
  (global (ref $f12) (ref.func $f12))
  (global (ref $f22) (ref.func $f12))
)

(module
  (rec (type $f11 (sub (func (result (ref func)))))
       (type $f12 (sub $f11 (func (result (ref $f11))))))
  (rec (type $f21 (sub (func (result (ref func)))))
       (type $f22 (sub $f21 (func (result (ref $f21))))))
  (rec (type $g11 (sub $f11 (func (result (ref func)))))
       (type $g12 (sub $g11 (func (result (ref $g11))))))
  (rec (type $g21 (sub $f21 (func (result (ref func)))))
       (type $g22 (sub $g21 (func (result (ref $g21))))))
  (func $g11 (type $g11) (unreachable))
  (func $g12 (type $g12) (unreachable))
  (global (ref $f11) (ref.func $g11))
  (global (ref $f21) (ref.func $g11))
  (global (ref $f11) (ref.func $g12))
  (global (ref $f21) (ref.func $g12))
  (global (ref $g11) (ref.func $g11))
  (global (ref $g21) (ref.func $g11))
  (global (ref $g12) (ref.func $g12))
  (global (ref $g22) (ref.func $g12))
)

(assert_invalid
  (module
    (rec (type $f11 (sub (func))) (type $f12 (sub $f11 (func))))
    (rec (type $f21 (sub (func))) (type $f22 (sub $f11 (func))))
    (func $f (type $f21))
    (global (ref $f11) (ref.func $f))
  )
  "type mismatch"
)

(assert_invalid
  (module
    (rec (type $f01 (sub (func))) (type $f02 (sub $f01 (func))))
    (rec (type $f11 (sub (func))) (type $f12 (sub $f01 (func))))
    (rec (type $f21 (sub (func))) (type $f22 (sub $f11 (func))))
    (func $f (type $f21))
    (global (ref $f11) (ref.func $f))
  )
  "type mismatch"
)

;; Subtyping is declared, never structural; finality is part of a type
(assert_invalid
  (module
    (type $t (sub (func)))
    (type $u (sub final (func)))
    (func $f (type $u))
    (global (ref $t) (ref.func $f))
  )
  "type mismatch"
)
(assert_invalid
  (module
    (type $t (sub (func)))
    (type $u (sub $t (func)))
    (func $f (type $t))
    (global (ref $u) (ref.func $f))
  )
  "type mismatch"
)


;; Every place a value flows

(module
  (type $t (sub (func (param i32) (result i32))))
  (type $u (sub $t (func (param i32) (result i32))))
  (type $v (sub final $u (func (param i32) (result i32))))

  (func $inc (type $u) (i32.add (local.get 0) (i32.const 1)))
  (func $dbl (type $v) (i32.mul (local.get 0) (i32.const 2)))
  (global $g (ref $t) (ref.func $dbl))
  (global $h (mut (ref null $u)) (ref.func $inc))
  (table $tab 2 (ref $t) (ref.func $inc))
  (elem (table $tab) (i32.const 1) (ref $v) (ref.func $dbl))

  ;; a (ref $v) argument to a (ref $t) parameter
  (func $apply (param $f (ref $t)) (param i32) (result i32)
    (call_ref $t (local.get 1) (local.get $f))
  )
  (func (export "apply") (param i32) (result i32)
    (call $apply (ref.func $dbl) (local.get 0))
  )

  ;; a (ref $v) result where (ref $t) is declared
  (func $pick (param i32) (result (ref $t))
    (if (result (ref $u)) (local.get 0)
      (then (ref.func $dbl))
      (else (ref.func $inc))
    )
  )
  (func (export "pick") (param i32 i32) (result i32)
    (call_ref $t (local.get 1) (call $pick (local.get 0)))
  )

  ;; typed select of two subtypes, into a supertype's local
  (func (export "select") (param i32 i32) (result i32)
    (local $l (ref null $t))
    (local.set $l
      (select (result (ref $u))
        (ref.func $inc) (ref.func $dbl) (local.get 0)))
    (call_ref $t (local.get 1) (local.get $l))
  )

  ;; br_on_non_null to a label of the supertype, br_on_null passing
  ;; the subtype on
  (func (export "branch") (param i32 i32) (result i32)
    (call_ref $t (local.get 1)
      (block $l (result (ref $t))
        (br_on_non_null $l
          (if (result (ref null $v)) (local.get 0)
            (then (ref.func $dbl))
            (else (ref.null $v))
          )
        )
        (return (i32.const -1))
      )
    )
  )
  (func (export "null") (param i32 i32) (result i32)
    (call_ref $u (local.get 1)
      (block $l (result (ref $u))
        (br_on_null $l (ref.func $dbl) (global.get $h))
        (drop)
        (drop)
        (return (i32.const -1))
      )
    )
  )
  (func (export "clear") (global.set $h (ref.null $v)))

  ;; globals and tables of the supertype holding subtypes
  (func (export "global") (param i32) (result i32)
    (call_ref $t (local.get 0) (global.get $g))
  )
  (func (export "table") (param i32 i32) (result i32)
    (call_ref $t (local.get 1) (table.get $tab (local.get 0)))
  )

  ;; call_indirect's display test: $dbl is a $v, so a $u and a $t too,
  ;; $inc a $u and a $t, never a $v
  (func (export "indirect-t") (param i32 i32) (result i32)
    (call_indirect $tab (type $t) (local.get 1) (local.get 0))
  )
  (func (export "indirect-u") (param i32 i32) (result i32)
    (call_indirect $tab (type $u) (local.get 1) (local.get 0))
  )
  (func (export "indirect-v") (param i32 i32) (result i32)
    (call_indirect $tab (type $v) (local.get 1) (local.get 0))
  )
)

(assert_return (invoke "apply" (i32.const 21)) (i32.const 42))
(assert_return (invoke "pick" (i32.const 1) (i32.const 5)) (i32.const 10))
(assert_return (invoke "pick" (i32.const 0) (i32.const 5)) (i32.const 6))
(assert_return (invoke "select" (i32.const 1) (i32.const 7)) (i32.const 8))
(assert_return (invoke "select" (i32.const 0) (i32.const 7)) (i32.const 14))
(assert_return (invoke "branch" (i32.const 1) (i32.const 3)) (i32.const 6))
(assert_return (invoke "branch" (i32.const 0) (i32.const 3)) (i32.const -1))
(assert_return (invoke "null" (i32.const 0) (i32.const 3)) (i32.const -1))
(invoke "clear")
(assert_return (invoke "null" (i32.const 0) (i32.const 3)) (i32.const 6))
(assert_return (invoke "global" (i32.const 9)) (i32.const 18))
(assert_return (invoke "table" (i32.const 0) (i32.const 9)) (i32.const 10))
(assert_return (invoke "table" (i32.const 1) (i32.const 9)) (i32.const 18))
(assert_trap (invoke "table" (i32.const 2) (i32.const 9))
  "out of bounds table access")
(assert_return (invoke "indirect-t" (i32.const 0) (i32.const 4)) (i32.const 5))
(assert_return (invoke "indirect-t" (i32.const 1) (i32.const 4)) (i32.const 8))
(assert_return (invoke "indirect-u" (i32.const 0) (i32.const 4)) (i32.const 5))
(assert_return (invoke "indirect-u" (i32.const 1) (i32.const 4)) (i32.const 8))
(assert_trap (invoke "indirect-v" (i32.const 0) (i32.const 4))
  "indirect call type mismatch")
(assert_return (invoke "indirect-v" (i32.const 1) (i32.const 4)) (i32.const 8))

;; The other way round never validates
(assert_invalid
  (module
    (type $t (sub (func)))
    (type $u (sub $t (func)))
    (func $f (param (ref $u)))
    (func (param (ref $t)) (call $f (local.get 0)))
  )
  "type mismatch"
)
(assert_invalid
  (module
    (type $t (sub (func)))
    (type $u (sub $t (func)))
    (func (param (ref $t)) (result (ref $u)) (local.get 0))
  )
  "type mismatch"
)
(assert_invalid
  (module
    (type $t (sub (func)))
    (type $u (sub $t (func)))
    (func (param (ref $t)) (local (ref null $u)) (local.set 1 (local.get 0)))
  )
  "type mismatch"
)
(assert_invalid
  (module
    (type $t (sub (func)))
    (type $u (sub $t (func)))
    (func (param (ref $t)) (call_ref $u (local.get 0)))
  )
  "type mismatch"
)
(assert_invalid
  (module
    (type $t (sub (func)))
    (type $u (sub $t (func)))
    (func $f (type $t))
    (table 1 (ref null $u))
    (elem (table 0) (i32.const 0) (ref $t) (ref.func $f))
  )
  "type mismatch"
)
(assert_invalid
  (module
    (type $t (sub (func)))
    (type $u (sub $t (func)))
    (func (param (ref null $t)) (result (ref $u))
      (block $l (result (ref $u))
        (br_on_non_null $l (local.get 0))
        (unreachable)
      )
    )
  )
  "type mismatch"
)
(assert_invalid
  (module
    (type $t (sub (func)))
    (type $u (sub $t (func)))
    (func $f (type $t))
    (global (ref null $u) (ref.func $f))
  )
  "type mismatch"
)


;; Run-time types

(module
  (type $t0 (sub (func (result (ref null func)))))
  (rec (type $t1 (sub $t0 (func (result (ref null $t1))))))
  (rec (type $t2 (sub $t1 (func (result (ref null $t2))))))

  (func $f0 (type $t0) (ref.null func))
  (func $f1 (type $t1) (ref.null $t1))
  (func $f2 (type $t2) (ref.null $t2))
  (table funcref (elem $f0 $f1 $f2))

  (func (export "run")
    (block (result (ref null func)) (call_indirect (type $t0) (i32.const 0)))
    (block (result (ref null func)) (call_indirect (type $t0) (i32.const 1)))
    (block (result (ref null func)) (call_indirect (type $t0) (i32.const 2)))
    (block (result (ref null $t1)) (call_indirect (type $t1) (i32.const 1)))
    (block (result (ref null $t1)) (call_indirect (type $t1) (i32.const 2)))
    (block (result (ref null $t2)) (call_indirect (type $t2) (i32.const 2)))
    (br 0)
  )

  (func (export "fail1")
    (block (result (ref null $t1)) (call_indirect (type $t1) (i32.const 0)))
    (br 0)
  )
  (func (export "fail2")
    (block (result (ref null $t1)) (call_indirect (type $t2) (i32.const 0)))
    (br 0)
  )
  (func (export "fail3")
    (block (result (ref null $t1)) (call_indirect (type $t2) (i32.const 1)))
    (br 0)
  )
)
(assert_return (invoke "run"))
(assert_trap (invoke "fail1") "indirect call")
(assert_trap (invoke "fail2") "indirect call")
(assert_trap (invoke "fail3") "indirect call")

(module
  (type $t1 (sub (func)))
  (type $t2 (sub final (func)))

  (func $f1 (type $t1))
  (func $f2 (type $t2))
  (table funcref (elem $f1 $f2))

  (func (export "fail1")
    (block (call_indirect (type $t1) (i32.const 1)))
  )
  (func (export "fail2")
    (block (call_indirect (type $t2) (i32.const 0)))
  )
)
(assert_trap (invoke "fail1") "indirect call")
(assert_trap (invoke "fail2") "indirect call")

(module
  (type $t1 (sub (func)))
  (type $t2 (sub $t1 (func)))
  (type $t3 (sub $t2 (func)))
  (type $t4 (sub final (func)))

  (func $f2 (type $t2))
  (func $f3 (type $t3))
  (table (ref null $t2) (elem $f2 $f3))

  (func (export "run")
    (call_indirect (type $t1) (i32.const 0))
    (call_indirect (type $t1) (i32.const 1))
    (call_indirect (type $t2) (i32.const 0))
    (call_indirect (type $t2) (i32.const 1))
    (call_indirect (type $t3) (i32.const 1))
  )

  (func (export "fail1")
    (call_indirect (type $t3) (i32.const 0))
  )
  (func (export "fail2")
    (call_indirect (type $t4) (i32.const 0))
  )
)
(assert_return (invoke "run"))
(assert_trap (invoke "fail1") "indirect call")
(assert_trap (invoke "fail2") "indirect call")

;; A deep chain: the display test at every depth, with call_indirect64
;; too (memory64's table64)
(module
  (type $d0 (sub (func (result i32))))
  (type $d1 (sub $d0 (func (result i32))))
  (type $d2 (sub $d1 (func (result i32))))
  (type $d3 (sub $d2 (func (result i32))))
  (type $d4 (sub $d3 (func (result i32))))
  (type $d5 (sub $d4 (func (result i32))))
  (type $d6 (sub $d5 (func (result i32))))
  (type $d7 (sub $d6 (func (result i32))))
  (func $g0 (type $d0) (i32.const 0))
  (func $g3 (type $d3) (i32.const 3))
  (func $g7 (type $d7) (i32.const 7))
  (table $t32 funcref (elem $g0 $g3 $g7))
  (table $t64 i64 3 3 funcref)
  (elem (table $t64) (i64.const 0) func $g0 $g3 $g7)
  (func (export "d0") (param i32) (result i32)
    (call_indirect $t32 (type $d0) (local.get 0))
  )
  (func (export "d3") (param i32) (result i32)
    (call_indirect $t32 (type $d3) (local.get 0))
  )
  (func (export "d5") (param i32) (result i32)
    (call_indirect $t32 (type $d5) (local.get 0))
  )
  (func (export "d7") (param i32) (result i32)
    (call_indirect $t32 (type $d7) (local.get 0))
  )
  (func (export "d4-64") (param i64) (result i32)
    (call_indirect $t64 (type $d4) (local.get 0))
  )
)
(assert_return (invoke "d0" (i32.const 0)) (i32.const 0))
(assert_return (invoke "d0" (i32.const 1)) (i32.const 3))
(assert_return (invoke "d0" (i32.const 2)) (i32.const 7))
(assert_trap (invoke "d3" (i32.const 0)) "indirect call type mismatch")
(assert_return (invoke "d3" (i32.const 1)) (i32.const 3))
(assert_return (invoke "d3" (i32.const 2)) (i32.const 7))
(assert_trap (invoke "d5" (i32.const 1)) "indirect call type mismatch")
(assert_return (invoke "d5" (i32.const 2)) (i32.const 7))
(assert_trap (invoke "d7" (i32.const 0)) "indirect call type mismatch")
(assert_return (invoke "d7" (i32.const 2)) (i32.const 7))
(assert_trap (invoke "d4-64" (i64.const 1)) "indirect call type mismatch")
(assert_return (invoke "d4-64" (i64.const 2)) (i32.const 7))
(assert_trap (invoke "d4-64" (i64.const 3)) "undefined element")


;; Linking

(module
  (type $t0 (sub (func (result (ref null func)))))
  (rec (type $t1 (sub $t0 (func (result (ref null $t1))))))
  (rec (type $t2 (sub $t1 (func (result (ref null $t2))))))

  (func (export "f0") (type $t0) (ref.null func))
  (func (export "f1") (type $t1) (ref.null $t1))
  (func (export "f2") (type $t2) (ref.null $t2))
)
(register "M")

(module
  (type $t0 (sub (func (result (ref null func)))))
  (rec (type $t1 (sub $t0 (func (result (ref null $t1))))))
  (rec (type $t2 (sub $t1 (func (result (ref null $t2))))))

  (func (import "M" "f0") (type $t0))
  (func (import "M" "f1") (type $t0))
  (func (import "M" "f1") (type $t1))
  (func (import "M" "f2") (type $t0))
  (func (import "M" "f2") (type $t1))
  (func (import "M" "f2") (type $t2))
)

(assert_unlinkable
  (module
    (type $t0 (sub (func (result (ref null func)))))
    (rec (type $t1 (sub $t0 (func (result (ref null $t1))))))
    (rec (type $t2 (sub $t1 (func (result (ref null $t2))))))
    (func (import "M" "f0") (type $t1))
  )
  "incompatible import type"
)

(assert_unlinkable
  (module
    (type $t0 (sub (func (result (ref null func)))))
    (rec (type $t1 (sub $t0 (func (result (ref null $t1))))))
    (rec (type $t2 (sub $t1 (func (result (ref null $t2))))))
    (func (import "M" "f0") (type $t2))
  )
  "incompatible import type"
)

(assert_unlinkable
  (module
    (type $t0 (sub (func (result (ref null func)))))
    (rec (type $t1 (sub $t0 (func (result (ref null $t1))))))
    (rec (type $t2 (sub $t1 (func (result (ref null $t2))))))
    (func (import "M" "f1") (type $t2))
  )
  "incompatible import type"
)

(module
  (type $t1 (sub (func)))
  (type $t2 (sub final (func)))
  (func (export "f1") (type $t1))
  (func (export "f2") (type $t2))
)
(register "M2")

(assert_unlinkable
  (module
    (type $t1 (sub (func)))
    (type $t2 (sub final (func)))
    (func (import "M2" "f1") (type $t2))
  )
  "incompatible import type"
)
(assert_unlinkable
  (module
    (type $t1 (sub (func)))
    (type $t2 (sub final (func)))
    (func (import "M2" "f2") (type $t1))
  )
  "incompatible import type"
)

(module
  (rec (type $f2 (sub (func))) (type (func (param (ref $f2)))))
  (rec (type $g2 (sub $f2 (func))) (type (func (param i32))))
  (func (export "g") (type $g2))
)
(register "M3")
(module
  (rec (type $f1 (sub (func))) (type (func (param (ref $f1)))))
  (rec (type $g1 (sub $f1 (func))) (type (func (param i32))))
  (func (import "M3" "g") (type $g1))
)

(module
  (rec (type $f1 (sub (func))) (type (func (param (ref $f1)))))
  (rec (type $f2 (sub (func))) (type (func (param (ref $f1)))))
  (rec (type $g2 (sub $f2 (func))) (type (func (param i32))))
  (func (export "g") (type $g2))
)
(register "M5")
(assert_unlinkable
  (module
    (rec (type $f1 (sub (func))) (type (func (param (ref $f1)))))
    (rec (type $g1 (sub $f1 (func))) (type (func (param i32))))
    (func (import "M5" "g") (type $g1))
  )
  "incompatible import"
)

(module
  (rec (type $f1 (sub (func))) (type (func (param (ref $f1)))))
  (rec (type $f2 (sub (func))) (type (func (param (ref $f2)))))
  (rec (type $g (sub $f1 (func))) (type (func (param i32))))
  (func (export "g") (type $g))
)
(register "M6")
(module
  (rec (type $f1 (sub (func))) (type (func (param (ref $f1)))))
  (rec (type $f2 (sub (func))) (type (func (param (ref $f2)))))
  (rec (type $g (sub $f1 (func))) (type (func (param i32))))
  (func (import "M6" "g") (type $f1))
)

(module
  (rec (type $f11 (sub (func (result (ref func)))))
       (type $f12 (sub $f11 (func (result (ref $f11))))))
  (rec (type $f21 (sub (func (result (ref func)))))
       (type $f22 (sub $f21 (func (result (ref $f21))))))
  (func (export "f11") (type $f11) (unreachable))
  (func (export "f12") (type $f12) (unreachable))
)
(register "M8")
(module
  (rec (type $f11 (sub (func (result (ref func)))))
       (type $f12 (sub $f11 (func (result (ref $f11))))))
  (rec (type $f21 (sub (func (result (ref func)))))
       (type $f22 (sub $f21 (func (result (ref $f21))))))
  (func (import "M8" "f11") (type $f11))
  (func (import "M8" "f11") (type $f21))
  (func (import "M8" "f12") (type $f12))
  (func (import "M8" "f12") (type $f22))
)

(module
  (rec (type $f11 (sub (func))) (type $f12 (sub $f11 (func))))
  (rec (type $f21 (sub (func))) (type $f22 (sub $f11 (func))))
  (func (export "f") (type $f21))
)
(register "M10")
(assert_unlinkable
  (module
    (rec (type $f11 (sub (func))) (type $f12 (sub $f11 (func))))
    (func (import "M10" "f") (type $f11))
  )
  "incompatible import"
)

;; A host-made subtype through an import: the imported function's
;; type is a subtype of the one the importer calls through
(module $H
  (type $t (sub (func (param i32) (result i32))))
  (type $u (sub $t (func (param i32) (result i32))))
  (func $neg (export "neg") (type $u) (i32.sub (i32.const 0) (local.get 0)))
  (table (export "tab") 1 (ref null $t) (ref.func $neg))
)
(register "H" $H)
(module
  (type $t (sub (func (param i32) (result i32))))
  (type $u (sub $t (func (param i32) (result i32))))
  (import "H" "neg" (func $neg (type $t)))
  (import "H" "tab" (table $tab 1 (ref null $t)))
  (func (export "call") (param i32) (result i32)
    (call $neg (local.get 0))
  )
  (func (export "indirect") (param i32) (result i32)
    (call_indirect $tab (type $u) (local.get 0) (i32.const 0))
  )
)
(assert_return (invoke "call" (i32.const 5)) (i32.const -5))
(assert_return (invoke "indirect" (i32.const 6)) (i32.const -6))


;; Finality violation

(assert_invalid
  (module
    (type $t (func))
    (type $s (sub $t (func)))
  )
  "sub type"
)

(assert_invalid
  (module
    (type $t (sub final (func)))
    (type $s (sub $t (func)))
  )
  "sub type"
)

(assert_invalid
  (module
    (type $t (sub (func)))
    (type $s (sub final $t (func)))
    (type $u (sub $s (func)))
  )
  "sub type"
)

(assert_invalid
  (module
    (rec (type $t (func)) (type $s (sub $t (func))))
  )
  "sub type 1 has final super type 0"
)


;; Invalid subtyping definitions

(assert_invalid
  (module
    (type $f0 (sub (func)))
    (type $f1 (sub $f0 (func (param i32))))
  )
  "sub type"
)

(assert_invalid
  (module
    (type $f0 (sub (func (result i32))))
    (type $f1 (sub $f0 (func (result i32 i32))))
  )
  "sub type 1 does not match super type 0"
)

(assert_invalid
  (module
    (type $f0 (sub (func (result i32))))
    (type $f1 (sub $f0 (func (result i64))))
  )
  "sub type 1 does not match super type 0"
)

;; Results are covariant, parameters contravariant
(assert_invalid
  (module
    (type $x (sub (func)))
    (type $y (sub $x (func)))
    (type $f0 (sub (func (result (ref $y)))))
    (type $f1 (sub $f0 (func (result (ref $x)))))
  )
  "sub type 3 does not match super type 2"
)
(assert_invalid
  (module
    (type $x (sub (func)))
    (type $y (sub $x (func)))
    (type $f0 (sub (func (param (ref $x)))))
    (type $f1 (sub $f0 (func (param (ref $y)))))
  )
  "sub type 3 does not match super type 2"
)
(assert_invalid
  (module
    (type $f0 (sub (func (result (ref func)))))
    (type $f1 (sub $f0 (func (result funcref))))
  )
  "sub type 1 does not match super type 0"
)
(assert_invalid
  (module
    (type $f0 (sub (func (param funcref))))
    (type $f1 (sub $f0 (func (param (ref func)))))
  )
  "sub type 1 does not match super type 0"
)
(assert_invalid
  (module
    (type $f0 (sub (func (param externref))))
    (type $f1 (sub $f0 (func (param funcref))))
  )
  "sub type 1 does not match super type 0"
)

;; A supertype must come first
(assert_invalid
  (module
    (rec
      (type $a (sub $b (func)))
      (type $b (sub (func)))
    )
  )
  "forward use of type 1 in sub type definition"
)
(assert_invalid
  (module
    (rec (type $a (sub $a (func))))
  )
  "forward use of type 0 in sub type definition"
)
(assert_invalid
  (module
    (type (sub 1 (func)))
    (type (sub (func)))
  )
  "unknown type"
)
