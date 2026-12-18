;; midcall.wast: collections while references wait in frames
;;
;; runner: --level 3.0
;; runner digests: test
;;
;; Collections run (forced by swashm.gc in the test build, and by
;; allocation everywhere) while references wait in locals, in operands
;; under a call, in a call's arguments and multi-value results mixed
;; with numbers, under call_ref, call_indirect and return_call, and in
;; frames below a host function whose nested call allocates (§11.8's
;; call in progress). Integers that look like object words (multiples
;; of 8 past 64 KiB) wait beside them and must come back unchanged: a
;; moving collector rewrites only what the maps say is a reference.
;; Host roots (swashm.hold) keep objects through collections and give
;; back the same object.
;;
;; This is free and unencumbered software released into the public domain.

(module
  (import "swashm" "gc" (func $gc))
  (import "swashm" "reenter" (func $reenter (param funcref i32) (result i32)))
  (import "swashm" "hold" (func $hold (param anyref) (result i32)))
  (import "swashm" "held" (func $held (param i32) (result anyref)))
  (import "swashm" "unhold" (func $unhold (param i32)))

  (type $p (struct (field $a i32) (field $b i64)))
  (type $node (struct (field $v i32) (field $next (ref null $node))))
  (type $cell (struct (field $x (mut anyref))))
  (type $churnt (func (param i32) (result i32)))
  (type $mk (func (param i32 i64) (result (ref $p))))

  (table $t 2 funcref)
  (elem (table $t) (i32.const 0) func $mkp $churn)
  (elem declare func $churn $mkp $alloc-in-reenter)
  (global $g (mut (ref null $node)) (ref.null $node))

  ;; Garbage: n nodes in a list that dies; returns n
  (func $churn (param $n i32) (result i32)
    (local $l (ref null $node)) (local $i i32)
    (block $done
      (loop $next
        (br_if $done (i32.ge_u (local.get $i) (local.get $n)))
        (local.set $l (struct.new $node (local.get $i) (local.get $l)))
        (local.set $i (i32.add (local.get $i) (i32.const 1)))
        (br $next)))
    (call $gc)
    (local.get $n))

  (func $mkp (param $a i32) (param $b i64) (result (ref $p))
    (drop (call $churn (i32.const 5000)))
    (struct.new $p (local.get $a) (local.get $b)))

  ;; References in locals, beside integers that look like words
  (func (export "locals") (result i32 i64 i64 i32)
    (local $x (ref null $p)) (local $fake i64) (local $y (ref null $p))
    (local $fake32 i32)
    (local.set $fake (i64.const 65544))
    (local.set $fake32 (i32.const 0x20008))
    (local.set $x (struct.new $p (i32.const 1) (i64.const 2)))
    (local.set $y (call $mkp (i32.const 3) (i64.const 131080)))
    (drop (call $churn (i32.const 10000)))
    (i32.add (struct.get $p $a (local.get $x)) (struct.get $p $a (local.get $y)))
    (i64.add (struct.get $p $b (local.get $x)) (struct.get $p $b (local.get $y)))
    (local.get $fake)
    (local.get $fake32))

  ;; Operands waiting under calls that collect: struct.new's first
  ;; operand is made before the calls that make the others
  (func (export "operands") (result i32)
    (local $r (ref null $node))
    (local.set $r
      (struct.new $node
        (i32.add (struct.get $p $a (call $mkp (i32.const 10) (i64.const 0)))
                 (call $churn (i32.const 3000)))
        (struct.new $node
          (struct.get $p $a (call $mkp (i32.const 20) (i64.const 0)))
          (struct.new $node (call $churn (i32.const 7)) (ref.null $node)))))
    (i32.add (i32.add (struct.get $node $v (local.get $r))
      (struct.get $node $v (struct.get $node $next (local.get $r))))
      (struct.get $node $v (struct.get $node $next
                             (struct.get $node $next (local.get $r))))))

  ;; Multi-value results mixing references and numbers, made by a callee
  ;; that collects between making them
  (func $multi (param $k i64) (result (ref $p) i64 anyref f64 (ref $p) i32)
    (local $a (ref $p))
    (local.set $a (struct.new $p (i32.const 7) (local.get $k)))
    (drop (call $churn (i32.const 4000)))
    (local.get $a)
    (i64.const 65552)
    (ref.i31 (i32.const 31))
    (f64.const 2.5)
    (call $mkp (i32.const 8) (i64.const 65560))
    (i32.const 0x10010))
  (func (export "multi") (result i32 i64 i32 f64 i64 i32)
    (local $a (ref null $p)) (local $n i64) (local $c anyref)
    (local $d f64) (local $b (ref null $p)) (local $m i32)
    (call $multi (i64.const 100))
    (local.set $m) (local.set $b) (local.set $d) (local.set $c)
    (local.set $n) (local.set $a)
    (drop (call $churn (i32.const 4000)))
    (struct.get $p $a (local.get $a))
    (i64.add (local.get $n) (struct.get $p $b (local.get $a)))
    (i31.get_u (ref.cast (ref i31) (local.get $c)))
    (local.get $d)
    (struct.get $p $b (local.get $b))
    (i32.add (local.get $m) (struct.get $p $a (local.get $b))))

  ;; A callee whose integer params sit where the caller's references
  ;; were made, collecting while its caller waits at the call
  (func $callee (param $x i64) (param $y i64) (param $r anyref) (result i64)
    (local $z i64)
    (local.set $z (i64.const 0x30008))
    (drop (call $churn (i32.const 6000)))
    (i64.add (i64.add (local.get $x) (local.get $y))
             (i64.add (local.get $z)
                      (i64.extend_i32_u (struct.get $p $a
                        (ref.cast (ref $p) (local.get $r)))))))
  (func (export "in-progress") (result i64 i32)
    (local $keep (ref null $p))
    (local.set $keep (struct.new $p (i32.const 9) (i64.const 9)))
    (call $callee (i64.const 65544) (i64.const 65800)
                  (struct.new $p (i32.const 4) (i64.const 0)))
    (struct.get $p $a (local.get $keep)))

  ;; Indirect calls: call_ref and call_indirect to an allocating callee
  (func (export "indirect") (result i64)
    (local $x (ref null $p))
    (local.set $x (struct.new $p (i32.const 1) (i64.const 1000)))
    (i64.add (i64.add
      (struct.get $p $b (call_ref $mk (i32.const 2) (i64.const 20)
                                      (ref.func $mkp)))
      (struct.get $p $b (call_indirect (type $mk) (i32.const 3) (i64.const 300)
                                       (i32.const 0))))
      (struct.get $p $b (local.get $x))))

  ;; return_call passing references down a chain of n tail calls, each
  ;; allocating; the accumulated list's sum
  (func $tail (param $n i32) (param $acc (ref null $node)) (result i64)
    (local $s i64)
    (if (i32.eqz (local.get $n))
      (then
        (block $done
          (loop $next
            (br_if $done (ref.is_null (local.get $acc)))
            (local.set $s (i64.add (local.get $s)
              (i64.extend_i32_u (struct.get $node $v (local.get $acc)))))
            (local.set $acc (struct.get $node $next (local.get $acc)))
            (br $next)))
        (return (local.get $s))))
    (drop (call $churn (i32.const 100)))
    (return_call $tail (i32.sub (local.get $n) (i32.const 1))
      (struct.new $node (local.get $n) (local.get $acc))))
  (func (export "tail") (param $n i32) (result i64)
    (call $tail (local.get $n) (ref.null $node)))

  ;; A host function's nested call allocates while this frame's
  ;; references and its own arguments wait
  (func $alloc-in-reenter (param $n i32) (result i32)
    (global.set $g (struct.new $node (local.get $n) (global.get $g)))
    (call $churn (i32.mul (local.get $n) (i32.const 1000))))
  (func (export "reenter") (result i32 i32 i32)
    (local $x (ref null $p)) (local $y i32)
    (local.set $x (struct.new $p (i32.const 5) (i64.const 0)))
    (local.set $y
      (i32.add (call $reenter (ref.func $alloc-in-reenter) (i32.const 7))
               (call $reenter (ref.func $alloc-in-reenter) (i32.const 3))))
    (struct.get $p $a (local.get $x))
    (local.get $y)
    (i32.add (struct.get $node $v (global.get $g))
             (struct.get $node $v (struct.get $node $next (global.get $g)))))

  ;; Host roots: hold a cell, collect, read it back; the same object
  (global $cellg (mut (ref null $cell)) (ref.null $cell))
  (global $r1 (mut i32) (i32.const 0))
  (global $r2 (mut i32) (i32.const 0))
  (func (export "hold") (result i32)
    (local $c (ref $cell))
    (local.set $c (struct.new $cell (struct.new $p (i32.const 42)
                                                   (i64.const 0))))
    (global.set $cellg (local.get $c))
    (global.set $r1 (call $hold (local.get $c)))
    (i32.ge_s (global.get $r1) (i32.const 1)))
  (func (export "held") (result i32 i32)
    (local $c (ref $cell))
    (drop (call $churn (i32.const 5000)))
    (local.set $c (ref.cast (ref $cell) (call $held (global.get $r1))))
    (struct.get $p $a (ref.cast (ref $p) (struct.get $cell $x (local.get $c))))
    (ref.eq (local.get $c) (global.get $cellg)))
  (func (export "forget")
    (global.set $cellg (ref.null $cell)))
  (func (export "held-only") (result i32)
    (drop (call $churn (i32.const 5000)))
    (struct.get $p $a (ref.cast (ref $p)
      (struct.get $cell $x (ref.cast (ref $cell)
                                     (call $held (global.get $r1)))))))
  (func (export "unhold")
    (call $unhold (global.get $r1)))
  (func (export "hold-i31") (result i32)
    (global.set $r2 (call $hold (ref.i31 (i32.const -4))))
    (i32.ne (global.get $r1) (global.get $r2)))
  (func (export "held-i31") (result i32)
    (drop (call $churn (i32.const 5000)))
    (i31.get_s (ref.cast (ref i31) (call $held (global.get $r2)))))
)

(assert_return (invoke "locals")
               (i32.const 4) (i64.const 131082) (i64.const 65544)
               (i32.const 0x20008))
(assert_return (invoke "operands") (i32.const 3037))
(assert_return (invoke "multi")
               (i32.const 7) (i64.const 65652) (i32.const 31)
               (f64.const 2.5) (i64.const 65560) (i32.const 0x10018))
(assert_return (invoke "in-progress")
               (i64.const 0x5011c) (i32.const 9))
(assert_return (invoke "indirect") (i64.const 1320))
(assert_return (invoke "tail" (i32.const 300)) (i64.const 45150))
(assert_return (invoke "reenter") (i32.const 5) (i32.const 10000)
                                  (i32.const 10))
(assert_return (invoke "hold") (i32.const 1))
(assert_return (invoke "held") (i32.const 42) (i32.const 1))
(assert_return (invoke "forget"))
(assert_return (invoke "held-only") (i32.const 42))
(assert_return (invoke "hold-i31") (i32.const 1))
(assert_return (invoke "held-i31") (i32.const -4))
(assert_return (invoke "unhold"))
(assert_return (invoke "held-i31") (i32.const -4))
