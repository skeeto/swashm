;; imports.wast: the bottom type at link time, before its hierarchy's
;; concrete types are in the store
;;
;; runner: --level 3.0
;;
;; nofunc is below every function type (the reference's match.ml), so
;; an immutable global of type (ref null nofunc) matches an import of
;; (ref null $u) whether or not anything in the store has registered
;; $u's rec group: phase 1 finds no canonical type for $u, which rules
;; out every concrete provided type but not the abstract bottom. The
;; verdict must not depend on the store's history. A mutable global or
;; a table needs an equal type, and a nullable value never matches a
;; non-nullable import.
;;
;; This is free and unencumbered software released into the public domain.

(module $A
  (global (export "g")  nullfuncref (ref.null nofunc))
  (global (export "gm") (mut nullfuncref) (ref.null nofunc))
  (table  (export "t")  1 nullfuncref)
)
(register "A" $A)

;; $u is in no group the store has seen
(module
  (type $u (func (param i32 i32 i32 i64 f64)))
  (import "A" "g" (global $g (ref null $u)))
  (func (export "isnull") (result i32) (ref.is_null (global.get $g)))
)
(assert_return (invoke "isnull") (i32.const 1))

;; Also when the importer itself defines a function of that type
(module
  (type $v (func (param f64 f64 f64) (result i64 i64)))
  (import "A" "g" (global $g (ref null $v)))
  (func (type $v) (i64.const 0) (i64.const 0))
  (func (export "isnull") (result i32) (ref.is_null (global.get $g)))
)
(assert_return (invoke "isnull") (i32.const 1))

;; A subtype of a declared supertype, neither registered
(module
  (type $p (sub (func (param i64 i64 i64 i64))))
  (type $q (sub $p (func (param i64 i64 i64 i64))))
  (import "A" "g" (global (ref null $q)))
  (import "A" "g" (global (ref null $p)))
)

;; Non-nullable: nothing to match
(assert_unlinkable
  (module
    (type $w (func (param i32 f32 i32 f32)))
    (import "A" "g" (global (ref $w)))
  )
  "incompatible import type"
)

;; A mutable global and a table need equal types
(assert_unlinkable
  (module
    (type $w (func (param i32 f32 i32 f32 i32)))
    (import "A" "gm" (global (mut (ref null $w))))
  )
  "incompatible import type"
)
(assert_unlinkable
  (module
    (type $w (func (param i32 f32 i32 f32 i64)))
    (import "A" "t" (table 1 (ref null $w)))
  )
  "incompatible import type"
)

;; The same import once the group is registered: the same verdicts
(module
  (type $w (func (param i32 f32 i32 f32)))
  (func (export "f") (type $w))
)
(module
  (type $w (func (param i32 f32 i32 f32)))
  (import "A" "g" (global $g (ref null $w)))
  (func (export "isnull") (result i32) (ref.is_null (global.get $g)))
)
(assert_return (invoke "isnull") (i32.const 1))
(assert_unlinkable
  (module
    (type $w (func (param i32 f32 i32 f32)))
    (import "A" "g" (global (ref $w)))
  )
  "incompatible import type"
)
(assert_unlinkable
  (module
    (type $w (func (param i32 f32 i32 f32)))
    (import "A" "gm" (global (mut (ref null $w))))
  )
  "incompatible import type"
)
