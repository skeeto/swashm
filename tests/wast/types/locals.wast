;; locals.wast: non-defaultable locals (§11.6)
;;
;; runner: --level 3.0
;;
;; A local of a non-nullable reference type has no default, so it may
;; be read only where every path has set it, which validation tracks as
;; the reference does: local.set and local.tee mark it, and the marks
;; made inside a block, loop or if arm are forgotten at its end and an
;; if's then arm's at its else, whatever the arm did (no join, no
;; inference from branches), so each initialization is O(1) with an
;; undo log (Ctl.inits). Parameters are always set, and nullable and
;; numeric locals start zeroed. Beyond the spec's local_init.wast: the
;; undo at every kind of end, nesting, br_table and dead code, locals
;; past 64 (more than one word of the bitset), and the values the set
;; locals carry at run time.
;;
;; This is free and unencumbered software released into the public domain.

(module
  (type $t (func (param i32) (result i32)))
  (func $inc (type $t) (i32.add (local.get 0) (i32.const 1)))
  (func $dbl (type $t) (i32.mul (local.get 0) (i32.const 2)))
  (elem declare func $inc $dbl)

  ;; Set, then read, at the same level
  (func (export "flat") (param i32) (result i32)
    (local $f (ref $t))
    (local.set $f (ref.func $inc))
    (call_ref $t (local.get 0) (local.get $f))
  )

  ;; Set outside, read inside every kind of block
  (func (export "inside") (param i32) (result i32)
    (local $f (ref $t))
    (local.set $f (ref.func $dbl))
    (block (result i32)
      (loop (result i32)
        (if (result i32) (local.get 0)
          (then (call_ref $t (local.get 0) (local.get $f)))
          (else (call_ref $t (i32.const 7) (local.get $f)))
        )
      )
    )
  )

  ;; Set and read inside one block, at any depth; local.tee sets too
  (func (export "nested") (param i32) (result i32)
    (local $f (ref $t))
    (block (result i32)
      (block (result i32)
        (drop (local.tee $f (ref.func $inc)))
        (block (result i32)
          (call_ref $t (local.get 0) (local.get $f))
        )
      )
    )
  )

  ;; Set again after the end that forgot it
  (func (export "again") (param i32) (result i32)
    (local $f (ref $t))
    (block (local.set $f (ref.func $inc)))
    (local.set $f (ref.func $dbl))
    (call_ref $t (local.get 0) (local.get $f))
  )

  ;; A non-null parameter needs no set; nullable and abstract locals
  ;; start null
  (func $param (param $f (ref $t)) (param i32) (result i32)
    (call_ref $t (local.get 1) (local.get $f))
  )
  (func (export "param") (param i32) (result i32)
    (call $param (ref.func $inc) (local.get 0))
  )
  (func (export "nulls") (result i32 i32)
    (local (ref null $t) funcref)
    (ref.is_null (local.get 0))
    (ref.is_null (local.get 1))
  )

  ;; Locals past the first 64 of a function, and a function with many
  ;; of each kind, set out of order
  (func (export "many") (param i32) (result i32)
    (local i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64)
    (local i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64)
    (local i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64)
    (local i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64)
    (local $a (ref $t)) (local $b (ref func)) (local $c (ref $t))
    (local.set $c (ref.func $dbl))
    (local.set $b (ref.func $inc))
    (block
      (local.set $a (ref.func $inc))
      (drop (local.get $a))
    )
    (local.set $a (local.get $c))
    (drop (local.get $b))
    (call_ref $t
      (call_ref $t (local.get 0) (local.get $a))
      (local.get $c)
    )
  )

  ;; br_table out of the block that set it, then set again
  (func (export "table") (param i32) (result i32)
    (local $f (ref $t))
    (block $a
      (block $b
        (local.set $f (ref.func $dbl))
        (br_table $a $b (local.get 0))
      )
      (local.set $f (ref.func $inc))
      (return (call_ref $t (i32.const 10) (local.get $f)))
    )
    (local.set $f (ref.func $dbl))
    (call_ref $t (i32.const 10) (local.get $f))
  )
)

(assert_return (invoke "flat" (i32.const 1)) (i32.const 2))
(assert_return (invoke "inside" (i32.const 3)) (i32.const 6))
(assert_return (invoke "inside" (i32.const 0)) (i32.const 14))
(assert_return (invoke "nested" (i32.const 5)) (i32.const 6))
(assert_return (invoke "again" (i32.const 5)) (i32.const 10))
(assert_return (invoke "param" (i32.const 8)) (i32.const 9))
(assert_return (invoke "nulls") (i32.const 1) (i32.const 1))
(assert_return (invoke "many" (i32.const 3)) (i32.const 12))
(assert_return (invoke "table" (i32.const 0)) (i32.const 20))
(assert_return (invoke "table" (i32.const 1)) (i32.const 11))
(assert_return (invoke "table" (i32.const 2)) (i32.const 11))


;; Reads where some path has not set it

(assert_invalid
  (module
    (type $t (func))
    (func (local (ref $t)) (drop (local.get 0)))
  )
  "uninitialized local"
)
(assert_invalid
  (module
    (func (local (ref func)) (drop (local.get 0)))
  )
  "uninitialized local"
)
(assert_invalid
  (module
    (type $t (func))
    (elem declare func $f)
    (func $f (local (ref $t))
      (block (local.set 0 (ref.func $f)))
      (drop (local.get 0))
    )
  )
  "uninitialized local"
)
(assert_invalid
  (module
    (type $t (func))
    (elem declare func $f)
    (func $f (local (ref $t))
      (loop (local.set 0 (ref.func $f)))
      (drop (local.get 0))
    )
  )
  "uninitialized local"
)
(assert_invalid
  (module
    (type $t (func (param i32)))
    (elem declare func $f)
    (func $f (param i32) (local (ref $t))
      (if (local.get 0) (then (local.set 1 (ref.func $f))))
      (drop (local.get 1))
    )
  )
  "uninitialized local"
)
(assert_invalid
  (module
    (type $t (func (param i32)))
    (elem declare func $f)
    (func $f (param i32) (local (ref $t))
      (if (local.get 0)
        (then (local.set 1 (ref.func $f)))
        (else (local.set 1 (ref.func $f)))
      )
      (drop (local.get 1))
    )
  )
  "uninitialized local"
)
(assert_invalid
  (module
    (type $t (func (param i32)))
    (elem declare func $f)
    (func $f (param i32) (local (ref $t))
      (if (local.get 0)
        (then (local.set 1 (ref.func $f)))
        (else (drop (local.get 1)))
      )
    )
  )
  "uninitialized local"
)
(assert_invalid
  (module
    (type $t (func))
    (elem declare func $f)
    (func $f (local (ref $t))
      (block
        (block (local.set 0 (ref.func $f)))
        (drop (local.get 0))
      )
    )
  )
  "uninitialized local"
)
(assert_invalid
  (module
    (type $t (func))
    (elem declare func $f)
    (func $f (local (ref $t))
      (block (drop (local.tee 0 (ref.func $f))))
      (drop (local.get 0))
    )
  )
  "uninitialized local"
)
;; Dead code is checked as well
(assert_invalid
  (module
    (type $t (func))
    (func (local (ref $t))
      (unreachable)
      (drop (local.get 0))
    )
  )
  "uninitialized local"
)
(assert_invalid
  (module
    (type $t (func))
    (elem declare func $f)
    (func $f (local (ref $t))
      (block (local.set 0 (ref.func $f)) (br 0))
      (drop (local.get 0))
    )
  )
  "uninitialized local"
)
;; Past the first 64 locals
(assert_invalid
  (module
    (type $t (func))
    (elem declare func $f)
    (func $f
      (local i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64)
      (local i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64)
      (local i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64)
      (local i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64)
      (local (ref $t) (ref $t))
      (local.set 64 (ref.func $f))
      (drop (local.get 64))
      (drop (local.get 65))
    )
  )
  "uninitialized local"
)
;; Each function starts afresh
(assert_invalid
  (module
    (type $t (func))
    (elem declare func $f)
    (func $f (local (ref $t)) (local.set 0 (ref.func $f)))
    (func (local (ref $t)) (drop (local.get 0)))
  )
  "uninitialized local"
)

;; A local of an unknown type
(assert_invalid
  (module (func (local (ref 1))))
  "unknown type"
)
(assert_invalid
  (module (type (func)) (func (local (ref null 1))))
  "unknown type"
)

;; A run of zero locals declares none, so its type is never checked, as
;; in the reference (decode.ml flattens the runs before check_local):
;; one run of (ref 5), count 0 then 1, in a module of one type.
;; wasm-tools rejects the first, hence the binary form.
(module binary
  "\00asm\01\00\00\00"
  "\01\04\01\60\00\00"                  ;; type 0: (func)
  "\03\02\01\00"                        ;; func 0: type 0
  "\0a\07\01\05\01\00\64\05\0b"         ;; locals: 0 x (ref 5)
)
(assert_invalid
  (module binary
    "\00asm\01\00\00\00"
    "\01\04\01\60\00\00"
    "\03\02\01\00"
    "\0a\07\01\05\01\01\64\05\0b"       ;; locals: 1 x (ref 5)
  )
  "unknown type"
)
