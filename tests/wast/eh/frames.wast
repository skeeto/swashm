;; frames.wast: exceptions across frames, calls and tail calls
;;
;; runner: --level 3.0
;;
;; A throw unwinds through frames made by call, call_indirect and
;; call_ref, and through frames that return_call, return_call_indirect
;; and return_call_ref replaced, to the innermost matching clause of
;; any frame; clauses that don't match in every frame on the way; deep
;; recursion; an uncaught exception, after which the instance works as
;; before; traps, which no clause catches; a landing in a frame whose
;; callees changed its operand stack above the call.
;;
;; This is free and unencumbered software released into the public domain.

(module
  (type $vi (func (param i32)))
  (type $ii (func (param i32) (result i32)))
  (tag $e0)
  (tag $e1 (param i32))
  (table $t funcref
    (elem $throw1 $tail $tailind $tailref $viacall $viaref $nothrow))

  (func $throw1 (param i32) (throw $e1 (local.get 0)))
  (func $nothrow (param i32))
  (func $tail (param i32) (return_call $throw1 (local.get 0)))
  (func $tailind (param i32)
    (return_call_indirect $t (type $vi) (local.get 0) (i32.const 0)))
  (func $tailref (param i32)
    (return_call_ref $vi (local.get 0) (ref.func $throw1)))
  (func $viacall (param i32) (call $tail (local.get 0)))
  (func $viaref (param i32) (call_ref $vi (local.get 0) (ref.func $tailref)))

  ;; Through the table's function i, the payload x + 1
  (func (export "via") (param i32 i32) (result i32)
    (block $h (result i32)
      (try_table (catch $e1 $h)
        (call_indirect $t (type $vi)
          (i32.add (local.get 1) (i32.const 1)) (local.get 0)))
      (i32.const -1)))

  ;; n frames, each with a try_table whose clause doesn't match, then
  ;; a throw of e1 n; caught at the bottom
  (func $deep (param i32)
    (block $no
      (try_table (catch $e0 $no)
        (if (i32.eqz (local.get 0))
          (then (throw $e1 (i32.const 77))))
        (call $deep (i32.sub (local.get 0) (i32.const 1))))
      (return))
    (unreachable))
  (func (export "deep") (param i32) (result i32)
    (block $h (result i32)
      (try_table (catch $e1 $h) (call $deep (local.get 0)))
      (i32.const -1)))

  ;; The frame at depth k (counting down from n) catches, adds its
  ;; depth, and rethrows a new exception, so every frame lands once
  (func $chain (param i32 i32) (result i32)
    (block $h (result i32)
      (try_table (result i32) (catch $e1 $h)
        (if (i32.eqz (local.get 0))
          (then (throw $e1 (local.get 1))))
        (call $chain (i32.sub (local.get 0) (i32.const 1)) (local.get 1)))
      (return))
    (throw $e1 (i32.add (local.get 0))))
  (func (export "chain") (param i32) (result i32)
    (block $h (result i32)
      (try_table (catch $e1 $h) (drop (call $chain (local.get 0) (i32.const 0))))
      (i32.const -1)))

  ;; Values a caller left on its stack under the call survive a landing
  ;; in a block below them
  (func $mid (param i32) (result i32)
    (i32.const 1)
    (i32.const 2)
    (call $throw1 (local.get 0))
    (i32.add)
    (i32.add (local.get 0)))
  (func (export "stack") (param i32) (result i32)
    (i32.const 1000)
    (block $h (result i32)
      (i32.const 100)
      (try_table (result i32) (catch $e1 $h)
        (i32.const 10)
        (call $mid (local.get 0))
        (i32.add))
      (i32.add))
    (i32.add))

  (func (export "uncaught") (param i32) (result i32)
    (call $throw1 (local.get 0))
    (i32.const 5))
  (func (export "add") (param i32 i32) (result i32)
    (i32.add (local.get 0) (local.get 1)))

  ;; Traps are never caught
  (func (export "trap") (param i32) (result i32)
    (block $h
      (try_table (catch_all $h)
        (drop (i32.div_s (i32.const 1) (local.get 0))))
      (return (i32.const 1)))
    (i32.const 2))
  (func (export "trap-in-callee") (result i32)
    (block $h
      (try_table (catch_all $h) (call $unreach))
      (return (i32.const 1)))
    (i32.const 2))
  (func $unreach (unreachable))
)

(assert_return (invoke "via" (i32.const 0) (i32.const 1)) (i32.const 2))
(assert_return (invoke "via" (i32.const 1) (i32.const 2)) (i32.const 3))
(assert_return (invoke "via" (i32.const 2) (i32.const 3)) (i32.const 4))
(assert_return (invoke "via" (i32.const 3) (i32.const 4)) (i32.const 5))
(assert_return (invoke "via" (i32.const 4) (i32.const 5)) (i32.const 6))
(assert_return (invoke "via" (i32.const 5) (i32.const 6)) (i32.const 7))
(assert_return (invoke "via" (i32.const 6) (i32.const 7)) (i32.const -1))
(assert_trap (invoke "via" (i32.const 7) (i32.const 7)) "undefined element")
(assert_return (invoke "deep" (i32.const 0)) (i32.const 77))
(assert_return (invoke "deep" (i32.const 1)) (i32.const 77))
(assert_return (invoke "deep" (i32.const 1000)) (i32.const 77))
(assert_return (invoke "chain" (i32.const 0)) (i32.const 0))
(assert_return (invoke "chain" (i32.const 3)) (i32.const 6))
(assert_return (invoke "chain" (i32.const 100)) (i32.const 5050))
(assert_return (invoke "stack" (i32.const 5)) (i32.const 1005))
(assert_exception (invoke "uncaught" (i32.const 1)))
(assert_return (invoke "add" (i32.const 1) (i32.const 2)) (i32.const 3))
(assert_exception (invoke "uncaught" (i32.const 2)))
(assert_return (invoke "deep" (i32.const 10)) (i32.const 77))
(assert_trap (invoke "trap" (i32.const 0)) "integer divide by zero")
(assert_return (invoke "trap" (i32.const 1)) (i32.const 1))
(assert_trap (invoke "trap-in-callee") "unreachable")

;; Exhaustion is a trap: no clause catches it
(module
  (tag $e)
  (func $r (call $r))
  (func (export "f") (result i32)
    (block $h
      (try_table (catch_all $h) (call $r))
      (return (i32.const 1)))
    (i32.const 2))
)
(assert_exhaustion (invoke "f") "call stack exhausted")

;; A registered instance's export throws into the runner
(module $m
  (tag $e (export "e") (param i32))
  (func (export "throw") (param i32) (throw $e (local.get 0)))
)
(register "m" $m)
(assert_exception (invoke $m "throw" (i32.const 3)))
