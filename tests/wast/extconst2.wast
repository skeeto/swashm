;; extconst2.wast: extended constant expressions rejected under 2.0
;;
;; Without SWASHM_F_EXTCONST every verdict is 2.0's (§11, §5.6): the
;; three operators are not constant, global.get names only imported
;; globals, and a table's 0x40 is not a reference type. extconst.wast
;; has the same constructs accepted under 3.0.
;;
;; This is free and unencumbered software released into the public domain.

(assert_invalid
  (module (global i32 (i32.add (i32.const 1) (i32.const 2))))
  "constant expression required")
(assert_invalid
  (module (global i64 (i64.mul (i64.const 1) (i64.const 2))))
  "constant expression required")
(assert_invalid
  (module (memory 1) (data (i32.sub (i32.const 1) (i32.const 1)) ""))
  "constant expression required")
(assert_invalid
  (module
    (table 1 funcref)
    (func $f)
    (elem (i32.add (i32.const 0) (i32.const 0)) $f))
  "constant expression required")
(assert_invalid
  (module (global $a i32 (i32.const 0)) (global i32 (global.get $a)))
  "unknown global 0")
(assert_invalid
  (module
    (import "spectest" "global_i32" (global i32))
    (global i32 (i32.const 0))
    (global i32 (global.get 1)))
  "unknown global 1")
(assert_invalid
  (module (global $a i32 (i32.const 0)) (memory 1) (data (global.get $a) ""))
  "unknown global 0")
(assert_invalid
  (module
    (global $a i32 (i32.const 0))
    (table 1 funcref)
    (func $f)
    (elem (global.get $a) $f))
  "unknown global 0")
;; Two values are still a type mismatch, after the constness check
(assert_invalid
  (module (global i32 i32.const 1 i32.const 2))
  "type mismatch")

;; The imported globals still work
(module
  (import "spectest" "global_i32" (global $i i32))
  (global (export "g") i32 (global.get $i))
  (memory 1)
  (data (global.get $i) "\07")
  (func (export "load") (result i32) (i32.load8_u (i32.const 666)))
)
(assert_return (get "g") (i32.const 666))
(assert_return (invoke "load") (i32.const 7))

;; A table initializer is malformed
(assert_malformed
  (module binary
    "\00asm" "\01\00\00\00"
    "\04\08\01"                             ;; table section, one table
    "\40\00\70\00\01\d0\70\0b")             ;; 40 00: an initializer
  "malformed reference type")
