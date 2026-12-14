;; clauses.wast: try_table's clauses, nesting and payloads
;;
;; runner: --level 3.0
;;
;; Every clause kind, examined in order and outward through nested
;; try_tables; payloads of every number type and v128, bits exact
;; (signaling NaNs included), landing in blocks of several results, in
;; a loop's params (a backward landing), and at the function's own
;; label; labels resolved outside the try_table; empty try_tables and
;; ones with params and results that never throw; tags of one type
;; that stay distinct.
;;
;; This is free and unencumbered software released into the public domain.

(module
  (tag $e0)
  (tag $e1 (param i32))
  (tag $e1b (param i32))
  (tag $e2 (param i64 f32 f64 i32))
  (tag $ev (param v128 i32))

  ;; 0: e0, 1: e1 11, 2: e2, 3: e1b 13, else nothing
  (func $pick (param i32)
    (if (i32.eqz (local.get 0)) (then (throw $e0)))
    (if (i32.eq (local.get 0) (i32.const 1))
      (then (throw $e1 (i32.const 11))))
    (if (i32.eq (local.get 0) (i32.const 2))
      (then (throw $e2 (i64.const 2) (f32.const 2) (f64.const 2)
                       (i32.const 2))))
    (if (i32.eq (local.get 0) (i32.const 3))
      (then (throw $e1b (i32.const 13))))
  )

  ;; The first clause that matches wins
  (func (export "first") (param i32) (result i32)
    (block $all
      (block $c1 (result i32)
        (block $c0
          (try_table (catch $e0 $c0) (catch $e1 $c1) (catch_all $all)
            (call $pick (local.get 0)))
          (return (i32.const 100)))
        (return (i32.const 0)))
      (return))
    (i32.const 200))

  ;; A catch_all first shadows every later clause
  (func (export "shadow") (param i32) (result i32)
    (block $all
      (block $c1 (result i32)
        (try_table (catch_all $all) (catch $e1 $c1)
          (call $pick (local.get 0)))
        (return (i32.const 100)))
      (return))
    (i32.const 200))

  ;; Inner clauses that don't match pass the exception outward
  (func (export "nested") (param i32) (result i32)
    (block $o1 (result i32)
      (block $o0
        (try_table (catch $e0 $o0) (catch $e1 $o1)
          (block $i2 (result i64 f32 f64 i32)
            (block $i1b (result i32)
              (try_table (catch $e1b $i1b) (catch $e2 $i2)
                (call $pick (local.get 0)))
              (return (i32.const 100)))
            (return (i32.add (i32.const 1000))))
          (return (i32.add (i32.const 2000)))))
      (return (i32.const -1)))
    (i32.add (i32.const 400)))

  ;; Every number type, bits exact
  (func (export "payload") (result i64 f32 f64 i32)
    (block $h (result i64 f32 f64 i32)
      (try_table (catch $e2 $h)
        (throw $e2 (i64.const -1) (f32.const 1.5) (f64.const -2.25)
                   (i32.const 7)))
      (unreachable)))
  (func (export "payload-nan") (result i64 f32 f64 i32)
    (block $h (result i64 f32 f64 i32)
      (try_table (catch $e2 $h)
        (throw $e2 (i64.const 0x7ff4000000000001) (f32.const nan:0x200001)
                   (f64.const -nan:0x4000000000001) (i32.const -1)))
      (unreachable)))
  (func (export "payload-v128") (result v128 i32)
    (block $h (result v128 i32)
      (try_table (catch $ev $h)
        (throw $ev (v128.const i32x4 1 -2 0x7fa00001 4) (i32.const 5)))
      (unreachable)))

  ;; Tags of one type are distinct
  (func (export "distinct") (param i32) (result i32)
    (block $b (result i32)
      (block $a (result i32)
        (try_table (catch $e1 $a) (catch $e1b $b)
          (call $pick (local.get 0)))
        (return (i32.const 100)))
      (return (i32.add (i32.const 1000))))
    (i32.add (i32.const 2000)))

  ;; A label is resolved outside the try_table: depth 0 is the block
  ;; around it, and at the top of a body the function's own label
  (func (export "label0") (param i32) (result i32)
    (block (result i32)
      (try_table (catch $e1 0) (call $pick (local.get 0)))
      (i32.const 100)))
  (func (export "funclabel") (param i32) (result i32)
    (try_table (catch $e1 0) (call $pick (local.get 0)))
    (i32.const 100))
  (func (export "funclabel-all") (param i32)
    (try_table (catch_all 0) (call $pick (local.get 0)))
    (unreachable))

  ;; A backward landing: a loop's param, until the payload is 0
  (func (export "loop") (param i32) (result i32)
    (local $n i32)
    (local.get 0)
    (loop $l (param i32)
      (local.set 0)
      (local.set $n (i32.add (local.get $n) (i32.const 1)))
      (try_table (catch $e1 $l)
        (if (local.get 0)
          (then (throw $e1 (i32.sub (local.get 0) (i32.const 1)))))))
    (local.get $n))

  ;; A landing with values under the block, and others between it and
  ;; the try_table, which has a param: the catch discards those above
  ;; the label's base
  (func (export "under") (param i32) (result i32)
    (i32.const 1000)
    (block $h (result i32)
      (i32.const 50)
      (i32.const 4)
      (try_table (param i32) (result i32) (catch $e1 $h)
        (call $pick (local.get 0))
        (i32.const 1)
        (i32.add))
      (i32.add))
    (i32.add))

  ;; try_tables that never throw: empty, typed, with params
  (func (export "quiet") (result i32)
    (block
      (try_table)
      (try_table (catch_all 0)))
    (block $r (result exnref)
      (i32.const 4)
      (try_table (param i32) (result i32) (catch_all_ref $r)
        (i32.const 1)
        (i32.add))
      (return))
    (drop)
    (i32.const -1))
)

(assert_return (invoke "first" (i32.const 0)) (i32.const 0))
(assert_return (invoke "first" (i32.const 1)) (i32.const 11))
(assert_return (invoke "first" (i32.const 2)) (i32.const 200))
(assert_return (invoke "first" (i32.const 3)) (i32.const 200))
(assert_return (invoke "first" (i32.const 4)) (i32.const 100))
(assert_return (invoke "shadow" (i32.const 1)) (i32.const 200))
(assert_return (invoke "shadow" (i32.const 4)) (i32.const 100))
(assert_return (invoke "nested" (i32.const 0)) (i32.const -1))
(assert_return (invoke "nested" (i32.const 1)) (i32.const 411))
(assert_return (invoke "nested" (i32.const 2)) (i32.const 2002))
(assert_return (invoke "nested" (i32.const 3)) (i32.const 1013))
(assert_return (invoke "nested" (i32.const 4)) (i32.const 100))
(assert_return (invoke "payload")
  (i64.const -1) (f32.const 1.5) (f64.const -2.25) (i32.const 7))
(assert_return (invoke "payload-nan")
  (i64.const 0x7ff4000000000001) (f32.const nan:0x200001)
  (f64.const -nan:0x4000000000001) (i32.const -1))
(assert_return (invoke "payload-v128")
  (v128.const i32x4 1 -2 0x7fa00001 4) (i32.const 5))
(assert_return (invoke "distinct" (i32.const 1)) (i32.const 1011))
(assert_return (invoke "distinct" (i32.const 3)) (i32.const 2013))
(assert_exception (invoke "distinct" (i32.const 0)))
(assert_return (invoke "label0" (i32.const 1)) (i32.const 11))
(assert_return (invoke "label0" (i32.const 4)) (i32.const 100))
(assert_exception (invoke "label0" (i32.const 0)))
(assert_return (invoke "funclabel" (i32.const 1)) (i32.const 11))
(assert_return (invoke "funclabel" (i32.const 4)) (i32.const 100))
(assert_return (invoke "funclabel-all" (i32.const 2)))
(assert_trap (invoke "funclabel-all" (i32.const 4)) "unreachable")
(assert_return (invoke "loop" (i32.const 0)) (i32.const 1))
(assert_return (invoke "loop" (i32.const 10)) (i32.const 11))
(assert_return (invoke "loop" (i32.const 1000)) (i32.const 1001))
(assert_return (invoke "under" (i32.const 1)) (i32.const 1011))
(assert_return (invoke "under" (i32.const 4)) (i32.const 1055))
(assert_exception (invoke "under" (i32.const 0)))
(assert_return (invoke "quiet") (i32.const 5))

;; Clause labels, tags and payload types are validated
(assert_invalid
  (module (tag $e (param i32))
    (func (block (try_table (catch $e 0)))))
  "type mismatch")
(assert_invalid
  (module (func (block (try_table (catch_ref 1 0)))))
  "unknown tag")
(assert_invalid
  (module (func (block (result i32) (try_table (catch_all_ref 0)))
                (drop)))
  "type mismatch")
(assert_invalid
  (module (func (try_table (catch_all 1))))
  "unknown label")
