;; host.wast: the runner's swashm host module (§9.2, spectest.cpp)
;;
;; Host calls through swashm's API: a yield the runner resumes, also
;; inside a start function; host traps with a message from the
;; caller's memory; nested calls through swashm_call (§7.4), with their
;; results, the reentry limit as exhaustion, and a nested trap passed
;; on by its message. Each failure leaves the exec idle for the next
;; command. swashm's own: wabt's spectest-interp has no "swashm".
;;
;; This is free and unencumbered software released into the public domain.

(module
  (import "swashm" "yield" (func $yield))
  (import "swashm" "trap" (func $trap (param i32 i32)))
  (import "swashm" "reenter"
    (func $reenter (param funcref i32) (result i32)))
  (import "spectest" "print_i32" (func $print (param i32)))
  (memory 1)
  (data (i32.const 0) "custom host trap")
  (elem declare func $inc $deep $boom)

  (func $inc (param i32) (result i32)
    (i32.add (local.get 0) (i32.const 1)))

  ;; n nested activations: each level one more run() through reenter
  (func $deep (param i32) (result i32)
    (if (result i32) (i32.eqz (local.get 0))
      (then (i32.const 0))
      (else
        (i32.add
          (call $reenter (ref.func $deep)
                         (i32.sub (local.get 0) (i32.const 1)))
          (i32.const 1)))))

  (func $boom (param i32) (result i32) unreachable)

  (func (export "yield") (result i32)
    (call $yield)
    (i32.const 7))
  (func (export "yield-twice") (result i32)
    (call $yield)
    (call $yield)
    (i32.const 8))
  (func (export "trap")
    (call $trap (i32.const 0) (i32.const 16)))
  (func (export "trap-prefix")
    (call $trap (i32.const 0) (i32.const 6)))
  (func (export "trap-oob")
    (call $trap (i32.const 65530) (i32.const 16)))
  (func (export "reenter") (param i32) (result i32)
    (call $reenter (ref.func $inc) (local.get 0)))
  (func (export "deep") (param i32) (result i32)
    (call $deep (local.get 0)))
  (func (export "boom") (result i32)
    (call $reenter (ref.func $boom) (i32.const 0)))
  (func (export "null") (result i32)
    (call $reenter (ref.null func) (i32.const 0)))
  (func (export "print")
    (call $print (i32.const 42))))

(assert_return (invoke "yield") (i32.const 7))
(assert_return (invoke "yield-twice") (i32.const 8))
(assert_trap (invoke "trap") "custom host trap")
(assert_trap (invoke "trap-prefix") "custom")
(assert_trap (invoke "trap-oob") "host trap")
(assert_return (invoke "reenter" (i32.const 41)) (i32.const 42))
(assert_return (invoke "reenter" (i32.const -1)) (i32.const 0))
(assert_return (invoke "deep" (i32.const 0)) (i32.const 0))
(assert_return (invoke "deep" (i32.const 20)) (i32.const 20))
(assert_exhaustion (invoke "deep" (i32.const 100)) "call stack exhausted")
(assert_return (invoke "deep" (i32.const 5)) (i32.const 5))
(assert_trap (invoke "boom") "unreachable")
(assert_trap (invoke "null") "null function reference")
(assert_return (invoke "print"))
(assert_return (invoke "reenter" (i32.const 1)) (i32.const 2))

;; A yield inside the start function: instantiation resumes it
(module
  (import "swashm" "yield" (func $yield))
  (global $g (mut i32) (i32.const 0))
  (func $start
    (call $yield)
    (global.set $g (i32.const 1)))
  (start $start)
  (func (export "started") (result i32) (global.get $g)))
(assert_return (invoke "started") (i32.const 1))

;; A host trap in the start function fails the instance
(assert_trap
  (module
    (import "swashm" "trap" (func $trap (param i32 i32)))
    (memory 1)
    (data (i32.const 8) "start trap")
    (func $start (call $trap (i32.const 8) (i32.const 10)))
    (start $start))
  "start trap")

;; The linker answers by name, whatever the kind (§8.5)
(assert_unlinkable
  (module (import "swashm" "fuel" (global i64)))
  "incompatible import type")
(assert_unlinkable
  (module (import "swashm" "fuel" (func (result i32))))
  "incompatible import type")
(assert_unlinkable
  (module (import "swashm" "nope" (func)))
  "unknown import")
