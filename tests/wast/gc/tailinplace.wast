;; tailinplace.wast: tail calls with references among their arguments
;;
;; runner: --level 3.0
;; runner digests: test
;;
;; In a GC module a local.get of a reference is an alias as any other
;; (§11.8), so a return_call may leave one where it is, in the caller's
;; parameter, which becomes the callee's (§6.4 rule 8). The callee then
;; collects, which moves the object, and reads it: its own maps must name
;; the slot. Here the arguments are the caller's parameters in order;
;; the same with an i64 wrapped into the i32 beside the reference, whose
;; upper half must not come along; and two references in order, then
;; swapped. Likewise return_call_indirect and return_call_ref, which
;; copy every argument. 1.25 MiB of garbage, all 0x55555, follows each
;; collection, so a stale word reads that.
;;
;; This is free and unencumbered software released into the public domain.

(module
  (import "swashm" "gc" (func $gc))
  (import "swashm" "gcminor" (func $minor))
  (type $box (struct (field i32)))
  (type $junk (array i32))
  (type $one (func (param i32 (ref null $box) i32) (result i64 i32 i64)))
  (type $two (func (param (ref null $box) i32 (ref null $box))
                   (result i32 i64 i32)))
  (table $t funcref (elem $one $two))

  (func $age
    (local $i i32)
    (call $minor)
    (call $gc)
    (loop $next
      (drop (array.new $junk (i32.const 0x55555) (i32.const 1000)))
      (local.set $i (i32.add (local.get $i) (i32.const 1)))
      (br_if $next (i32.lt_u (local.get $i) (i32.const 320)))))
  ;; A box that the next collection moves
  (func $box (param $v i32) (result (ref $box))
    (drop (array.new $junk (i32.const 0x55555) (i32.const 100)))
    (struct.new $box (local.get $v)))

  ;; The callees: every parameter after a collection, i32s as whole slots
  (func $one (type $one)
    (call $age)
    (i64.extend_i32_u (local.get 0))
    (struct.get $box 0 (local.get 1))
    (i64.extend_i32_u (local.get 2)))
  (func $two (type $two)
    (call $age)
    (struct.get $box 0 (local.get 0))
    (i64.extend_i32_u (local.get 1))
    (struct.get $box 0 (local.get 2)))

  ;; return_call
  (func $same (type $one)
    (return_call $one (local.get 0) (local.get 1) (local.get 2)))
  (func $first (param i64 (ref null $box) i32) (result i64 i32 i64)
    (return_call $one
      (i32.wrap_i64 (local.get 0)) (local.get 1) (local.get 2)))
  (func $last (param i32 (ref null $box) i64) (result i64 i32 i64)
    (return_call $one
      (local.get 0) (local.get 1) (i32.wrap_i64 (local.get 2))))
  (func $between (param (ref null $box) i64 (ref null $box))
    (result i32 i64 i32)
    (return_call $two
      (local.get 0) (i32.wrap_i64 (local.get 1)) (local.get 2)))
  (func $swapped (type $two)
    (return_call $two (local.get 2) (local.get 1) (local.get 0)))
  (func (export "same") (param i32 i32 i32) (result i64 i32 i64)
    (call $same (local.get 0) (call $box (local.get 1)) (local.get 2)))
  (func (export "first") (param i64 i32 i32) (result i64 i32 i64)
    (call $first (local.get 0) (call $box (local.get 1)) (local.get 2)))
  (func (export "last") (param i32 i32 i64) (result i64 i32 i64)
    (call $last (local.get 0) (call $box (local.get 1)) (local.get 2)))
  (func (export "between") (param i32 i64 i32) (result i32 i64 i32)
    (call $between
      (call $box (local.get 0)) (local.get 1) (call $box (local.get 2))))
  (func (export "swapped") (param i32 i32 i32) (result i32 i64 i32)
    (call $swapped
      (call $box (local.get 0)) (local.get 1) (call $box (local.get 2))))

  ;; return_call_indirect, its index wrapped too
  (func $same-indirect (param i32 (ref null $box) i32 i64)
    (result i64 i32 i64)
    (return_call_indirect $t (type $one)
      (local.get 0) (local.get 1) (local.get 2)
      (i32.wrap_i64 (local.get 3))))
  (func $last-indirect (param i32 (ref null $box) i64 i64)
    (result i64 i32 i64)
    (return_call_indirect $t (type $one)
      (local.get 0) (local.get 1) (i32.wrap_i64 (local.get 2))
      (i32.wrap_i64 (local.get 3))))
  (func $swapped-indirect (param (ref null $box) i64 (ref null $box) i64)
    (result i32 i64 i32)
    (return_call_indirect $t (type $two)
      (local.get 2) (i32.wrap_i64 (local.get 1)) (local.get 0)
      (i32.wrap_i64 (local.get 3))))
  (func (export "same-indirect") (param i32 i32 i32 i64)
    (result i64 i32 i64)
    (call $same-indirect
      (local.get 0) (call $box (local.get 1)) (local.get 2) (local.get 3)))
  (func (export "last-indirect") (param i32 i32 i64 i64)
    (result i64 i32 i64)
    (call $last-indirect
      (local.get 0) (call $box (local.get 1)) (local.get 2) (local.get 3)))
  (func (export "swapped-indirect") (param i32 i64 i32 i64)
    (result i32 i64 i32)
    (call $swapped-indirect
      (call $box (local.get 0)) (local.get 1) (call $box (local.get 2))
      (local.get 3)))

  ;; return_call_ref
  (func $same-ref (type $one)
    (return_call_ref $one
      (local.get 0) (local.get 1) (local.get 2) (ref.func $one)))
  (func $last-ref (param i32 (ref null $box) i64) (result i64 i32 i64)
    (return_call_ref $one
      (local.get 0) (local.get 1) (i32.wrap_i64 (local.get 2))
      (ref.func $one)))
  (func $swapped-ref (param (ref null $box) i64 (ref null $box))
    (result i32 i64 i32)
    (return_call_ref $two
      (local.get 2) (i32.wrap_i64 (local.get 1)) (local.get 0)
      (ref.func $two)))
  (func (export "same-ref") (param i32 i32 i32) (result i64 i32 i64)
    (call $same-ref (local.get 0) (call $box (local.get 1)) (local.get 2)))
  (func (export "last-ref") (param i32 i32 i64) (result i64 i32 i64)
    (call $last-ref (local.get 0) (call $box (local.get 1)) (local.get 2)))
  (func (export "swapped-ref") (param i32 i64 i32) (result i32 i64 i32)
    (call $swapped-ref
      (call $box (local.get 0)) (local.get 1) (call $box (local.get 2)))))

(assert_return (invoke "same" (i32.const 1) (i32.const 2) (i32.const -3))
               (i64.const 1) (i32.const 2) (i64.const 0xfffffffd))
(assert_return (invoke "first" (i64.const 0x9e3779b600000001)
                               (i32.const 2) (i32.const 3))
               (i64.const 1) (i32.const 2) (i64.const 3))
(assert_return (invoke "last" (i32.const 1) (i32.const 2)
                              (i64.const 0x7f4a7c15ffffffff))
               (i64.const 1) (i32.const 2) (i64.const 0xffffffff))
(assert_return (invoke "between" (i32.const 1) (i64.const 0x9e3779b600000002)
                                 (i32.const 3))
               (i32.const 1) (i64.const 2) (i32.const 3))
(assert_return (invoke "swapped" (i32.const 1) (i32.const 2) (i32.const 3))
               (i32.const 3) (i64.const 2) (i32.const 1))
(assert_return (invoke "same-indirect" (i32.const 1) (i32.const 2)
                                       (i32.const 3)
                                       (i64.const 0x9e3779b600000000))
               (i64.const 1) (i32.const 2) (i64.const 3))
(assert_return (invoke "last-indirect" (i32.const 1) (i32.const 2)
                                       (i64.const 0x7f4a7c1500000003)
                                       (i64.const 0x9e3779b600000000))
               (i64.const 1) (i32.const 2) (i64.const 3))
(assert_return (invoke "swapped-indirect" (i32.const 1)
                                          (i64.const 0x7f4a7c1500000002)
                                          (i32.const 3)
                                          (i64.const 0x9e3779b600000001))
               (i32.const 3) (i64.const 2) (i32.const 1))
(assert_return (invoke "same-ref" (i32.const 1) (i32.const 2) (i32.const 3))
               (i64.const 1) (i32.const 2) (i64.const 3))
(assert_return (invoke "last-ref" (i32.const 1) (i32.const 2)
                                  (i64.const 0x9e3779b600000003))
               (i64.const 1) (i32.const 2) (i64.const 3))
(assert_return (invoke "swapped-ref" (i32.const 1)
                                     (i64.const 0x9e3779b600000002)
                                     (i32.const 3))
               (i32.const 3) (i64.const 2) (i32.const 1))
