;; rec.wast: rec groups of function types, statically and dynamically
;;
;; runner: --level 3.0
;;
;; The function-only cases of the spec's type-rec.wast, which defines
;; struct types in 27 of its 42 rec groups and so needs GC (§9.2,
;; features.inc): each struct partner becomes a function type with the
;; same references as parameters, which keeps every verdict, since rec
;; groups are compared by structure, iso-recursively (§4.2-§4.3). Then
;; more of the same: two types are equal when their groups have the
;; same form and they sit at the same place in it, in a module, across
;; modules at link time, and in call_indirect's run-time check.
;; Converted by wasm-tools (§9.2), so the binary is the reference's.
;;
;; This is free and unencumbered software released into the public domain.

;; Syntax and scoping

(module
  (type (func (param (ref 0)) (result (ref 0))))
  (rec
    (type (func (param (ref 2))))
    (type (func (result (ref 1))))
  )

  (rec)
  (rec (type (func)))
  (rec (type $t (func)))
  (rec (type $t1 (func)) (type (func)) (type $t2 (func)))
  (rec (type $g (func (param (ref $g)) (result (ref $g)))))
  (rec
    (type $h (func (param (ref $k))))
    (type $k (func (result (ref $h))))
  )
)

(assert_invalid
  (module
    (type (func (param (ref 1))))
    (type (func))
  )
  "unknown type"
)
(assert_invalid
  (module
    (rec (type (func (param (ref 1)))))
    (rec (type (func)))
  )
  "unknown type"
)
(assert_invalid
  (module
    (rec (type (func (result (ref null 3)))) (type (func)))
    (type (func))
  )
  "unknown type"
)


;; Implicit function types

(module
  (rec (type $ft (func)) (type (func (param i32))))
  (func $f (type $ft))
  (global (ref $ft) (ref.func $f))
)

(module
  (rec (type $ft (func)))
  (func $f)  ;; the implicit type of $f is $ft
  (global (ref $ft) (ref.func $f))
)

(assert_invalid
  (module
    (rec (type $ft (func)) (type (func)))
    (func $f)  ;; the implicit type of $f is not $ft
    (global (ref $ft) (ref.func $f))
  )
  "type mismatch"
)
(assert_invalid
  (module
    (rec (type (func)) (type $ft (func)))
    (func $f)  ;; the implicit type of $f is not $ft
    (global (ref $ft) (ref.func $f))
  )
  "type mismatch"
)


;; Static matching of recursive types

(module
  (rec (type $f1 (func)) (type (func (param (ref $f1)))))
  (rec (type $f2 (func)) (type (func (param (ref $f2)))))
  (func $f (type $f2))
  (global (ref $f1) (ref.func $f))
)

(module
  (rec (type $f1 (func)) (type (func (param (ref $f1)))))
  (rec (type $f2 (func)) (type (func (param (ref $f2)))))
  (rec
    (type $g1 (func))
    (type (func (param (ref $f1) (ref $f1) (ref $f2) (ref $f2) (ref $g1))))
  )
  (rec
    (type $g2 (func))
    (type (func (param (ref $f1) (ref $f2) (ref $f1) (ref $f2) (ref $g2))))
  )
  (func $g (type $g2))
  (global (ref $g1) (ref.func $g))
)

(assert_invalid
  (module
    (rec (type $f1 (func)) (type (func (param (ref $f1)))))
    (rec (type $f2 (func)) (type (func (param (ref $f1)))))
    (func $f (type $f2))
    (global (ref $f1) (ref.func $f))
  )
  "type mismatch"
)

(assert_invalid
  (module
    (rec (type $f0 (func)) (type (func (param (ref $f0)))))
    (rec (type $f1 (func)) (type (func (param (ref $f0)))))
    (rec (type $f2 (func)) (type (func (param (ref $f1)))))
    (func $f (type $f2))
    (global (ref $f1) (ref.func $f))
  )
  "type mismatch"
)

(assert_invalid
  (module
    (rec (type $f1 (func)) (type (func (param i32))))
    (rec (type (func (param i32))) (type $f2 (func)))
    (global (ref $f1) (ref.func $f))
    (func $f (type $f2))
  )
  "type mismatch"
)

(assert_invalid
  (module
    (rec (type $f1 (func)) (type (func (param i32))))
    (rec (type $f2 (func)) (type (func (param i32))) (type (func)))
    (global (ref $f1) (ref.func $f))
    (func $f (type $f2))
  )
  "type mismatch"
)

;; Nullability and the abstract types take part in the structure
(assert_invalid
  (module
    (rec (type $f1 (func)) (type (func (param (ref $f1)))))
    (rec (type $f2 (func)) (type (func (param (ref null $f2)))))
    (func $f (type $f2))
    (global (ref $f1) (ref.func $f))
  )
  "type mismatch"
)
(assert_invalid
  (module
    (rec (type $f1 (func)) (type (func (param (ref $f1)))))
    (rec (type $f2 (func)) (type (func (param (ref func)))))
    (func $f (type $f2))
    (global (ref $f1) (ref.func $f))
  )
  "type mismatch"
)

;; A reference out of the group is to its canonical type, not its index
(module
  (type $a (func (param i32)))
  (type $b (func (param i32)))
  (rec (type $f1 (func)) (type (func (param (ref $a)))))
  (rec (type $f2 (func)) (type (func (param (ref $b)))))
  (func $f (type $f2))
  (global (ref $f1) (ref.func $f))
)


;; Link-time matching of recursive function types

(module $M
  (rec (type $f1 (func)) (type (func (param i64))))
  (func (export "f") (type $f1))
)
(register "M" $M)

(module
  (rec (type $f2 (func)) (type (func (param i64))))
  (func (import "M" "f") (type $f2))
)

(assert_unlinkable
  (module
    (rec (type (func (param i64))) (type $f2 (func)))
    (func (import "M" "f") (type $f2))
  )
  "incompatible import type"
)

(assert_unlinkable
  (module
    (rec (type $f2 (func)))
    (func (import "M" "f") (type $f2))
  )
  "incompatible import type"
)

(assert_unlinkable
  (module
    (rec (type $f2 (func)) (type (func (param i32))))
    (func (import "M" "f") (type $f2))
  )
  "incompatible import type"
)

;; Globals and tables of concrete types link by their canonical types
(module $N
  (rec (type $f1 (func (result i32))) (type (func (param (ref $f1)))))
  (func $one (type $f1) (i32.const 1))
  (global (export "g") (ref $f1) (ref.func $one))
  (table (export "t") 1 (ref null $f1))
  (elem declare func $one)
)
(register "N" $N)

(module
  (rec (type $f2 (func (result i32))) (type (func (param (ref $f2)))))
  (global $g (import "N" "g") (ref $f2))
  (table $t (import "N" "t") 1 (ref null $f2))
  (func (export "run") (result i32)
    (table.set $t (i32.const 0) (global.get $g))
    (call_ref $f2 (ref.as_non_null (table.get $t (i32.const 0))))
  )
)
(assert_return (invoke "run") (i32.const 1))

(assert_unlinkable
  (module
    (rec (type $f2 (func (result i32))) (type (func (param (ref null $f2)))))
    (global (import "N" "g") (ref $f2))
  )
  "incompatible import type"
)
(assert_unlinkable
  (module
    (rec (type $f2 (func (result i32))) (type (func (param (ref null $f2)))))
    (table (import "N" "t") 1 (ref null $f2))
  )
  "incompatible import type"
)

;; An immutable global imports at a supertype, a table only at its own
(module
  (global (import "N" "g") (ref func))
  (global (import "N" "g") (ref null func))
  (global (import "N" "g") funcref)
)
(assert_unlinkable
  (module (table (import "N" "t") 1 funcref))
  "incompatible import type"
)


;; Dynamic matching of recursive function types

(module
  (rec (type $f1 (func)) (type (func (param f32))))
  (rec (type $f2 (func)) (type (func (param f32))))
  (table funcref (elem $f1))
  (func $f1 (type $f1))
  (func (export "run") (call_indirect (type $f2) (i32.const 0)))
)
(assert_return (invoke "run"))

(module
  (rec (type $f1 (func)) (type (func (param f32))))
  (rec (type (func (param f32))) (type $f2 (func)))
  (table funcref (elem $f1))
  (func $f1 (type $f1))
  (func (export "run") (call_indirect (type $f2) (i32.const 0)))
)
(assert_trap (invoke "run") "indirect call type mismatch")

(module
  (rec (type $f1 (func)) (type (func (param f32))))
  (rec (type $f2 (func)))
  (table funcref (elem $f1))
  (func $f1 (type $f1))
  (func (export "run") (call_indirect (type $f2) (i32.const 0)))
)
(assert_trap (invoke "run") "indirect call type mismatch")

;; The same across instances: the table holds functions of another module
(module $T
  (rec (type $f1 (func (result i32))) (type (func (param (ref $f1)))))
  (rec (type $g1 (func (result i32))))
  (func $a (type $f1) (i32.const 10))
  (func $b (type $g1) (i32.const 20))
  (table (export "tab") funcref (elem $a $b))
)
(register "T" $T)

(module
  (rec (type $f2 (func (result i32))) (type (func (param (ref $f2)))))
  (type $g2 (func (result i32)))
  (table $tab (import "T" "tab") 2 funcref)
  (func (export "f") (param i32) (result i32)
    (call_indirect $tab (type $f2) (local.get 0))
  )
  (func (export "g") (param i32) (result i32)
    (call_indirect $tab (type $g2) (local.get 0))
  )
)
(assert_return (invoke "f" (i32.const 0)) (i32.const 10))
(assert_trap (invoke "f" (i32.const 1)) "indirect call type mismatch")
(assert_trap (invoke "g" (i32.const 0)) "indirect call type mismatch")
(assert_return (invoke "g" (i32.const 1)) (i32.const 20))


;; Implicit function types never pick up non-singleton recursive types

(module
  (rec (type $s (func (param i64))))
  (rec (type $t (func (param (ref $s)))))
  (func $f (param (ref $s)))  ;; okay, type is equivalent to $t
  (global (ref $t) (ref.func $f))
)

(assert_invalid
  (module
    (rec
      (type $s (func (param i64)))
      (type $t (func (param (ref $s))))
    )
    (func $f (param (ref $s)))  ;; type is not equivalent to $t
    (global (ref $t) (ref.func $f))
  )
  "type mismatch"
)

(assert_invalid
  (module
    (rec
      (type (func (param i64)))
      (type $t (func))
    )
    (func $f)  ;; type is not equivalent to $t
    (global (ref $t) (ref.func $f))
  )
  "type mismatch"
)
