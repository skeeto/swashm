;; cycles.wast: cyclic structures, identity, and garbage cycles
;;
;; runner: --level 3.0
;;
;; Rings closed by struct.set, a doubly linked list, self references, a
;; cycle through two types of one rec group and an array that holds
;; itself: each kept in globals while rings of garbage, cycles that
;; nothing reaches, are made and dropped by the thousand, so that the
;; collector must free cycles and move the live ones. After the churn,
;; walks check the values, and ref.eq that each object is still itself
;; and the cycles still close (identity survives a move).
;;
;; This is free and unencumbered software released into the public domain.

(module
  (rec
    (type $a (struct (field $v (mut i32)) (field $b (mut (ref null $b)))))
    (type $b (struct (field $w (mut i64)) (field $a (mut (ref null $a))))))
  (type $node (struct (field $v i32) (field $next (mut (ref null $node)))))
  (type $dl (struct (field $v i32) (field $prev (mut (ref null $dl)))
                    (field $next (mut (ref null $dl)))))
  (type $box (array (mut anyref)))

  (global $ring (mut (ref null $node)) (ref.null $node))
  (global $ring2 (mut (ref null $node)) (ref.null $node))
  (global $dl (mut (ref null $dl)) (ref.null $dl))
  (global $self (mut (ref null $node)) (ref.null $node))
  (global $a (mut (ref null $a)) (ref.null $a))
  (global $arr (mut (ref null $box)) (ref.null $box))

  ;; A ring of n >= 1 nodes, values 1..n, returning node 1
  (func $ring (param $n i32) (result (ref $node))
    (local $first (ref $node)) (local $last (ref $node)) (local $i i32)
    (local.set $first (struct.new $node (i32.const 1) (ref.null $node)))
    (local.set $last (local.get $first))
    (local.set $i (i32.const 2))
    (block $done
      (loop $next
        (br_if $done (i32.gt_u (local.get $i) (local.get $n)))
        (local.set $last
          (struct.new $node (local.get $i) (local.get $last)))
        (local.set $i (i32.add (local.get $i) (i32.const 1)))
        (br $next)))
    ;; nodes link backwards: n -> n-1 -> ... -> 1; close 1 -> n
    (struct.set $node $next (local.get $first) (local.get $last))
    (local.get $first))

  ;; The sum of k steps' values around a ring from r
  (func $around (param $r (ref null $node)) (param $k i32) (result i64)
    (local $s i64)
    (block $done
      (loop $next
        (br_if $done (i32.eqz (local.get $k)))
        (local.set $s (i64.add (local.get $s)
          (i64.extend_i32_u (struct.get $node $v (local.get $r)))))
        (local.set $r (struct.get $node $next (local.get $r)))
        (local.set $k (i32.sub (local.get $k) (i32.const 1)))
        (br $next)))
    (local.get $s))

  ;; k rings of n nodes that die, each made after the previous one
  ;; became garbage
  (func $churn (param $k i32) (param $n i32)
    (block $done
      (loop $next
        (br_if $done (i32.eqz (local.get $k)))
        (drop (call $ring (local.get $n)))
        (local.set $k (i32.sub (local.get $k) (i32.const 1)))
        (br $next))))
  (func (export "churn") (param $k i32) (param $n i32)
    (call $churn (local.get $k) (local.get $n)))

  (func (export "make-ring") (param $n i32)
    (global.set $ring (call $ring (local.get $n)))
    (global.set $ring2 (struct.get $node $next (global.get $ring))))
  (func (export "around") (param $k i32) (result i64)
    (call $around (global.get $ring) (local.get $k)))
  ;; ring2 is still ring's successor, and n steps from ring is ring
  (func (export "ring-closes") (param $n i32) (result i32)
    (local $r (ref null $node))
    (local.set $r (global.get $ring))
    (block $done
      (loop $next
        (br_if $done (i32.eqz (local.get $n)))
        (local.set $r (struct.get $node $next (local.get $r)))
        (local.set $n (i32.sub (local.get $n) (i32.const 1)))
        (br $next)))
    (i32.and
      (ref.eq (local.get $r) (global.get $ring))
      (ref.eq (struct.get $node $next (global.get $ring))
              (global.get $ring2))))

  ;; A doubly linked list of n, values 1..n; walks forward then back
  (func (export "make-dl") (param $n i32)
    (local $head (ref null $dl)) (local $new (ref $dl))
    (block $done
      (loop $next
        (br_if $done (i32.eqz (local.get $n)))
        (local.set $new (struct.new $dl (local.get $n) (ref.null $dl)
                                        (local.get $head)))
        (if (i32.eqz (ref.is_null (local.get $head)))
          (then (struct.set $dl $prev (local.get $head) (local.get $new))))
        (local.set $head (local.get $new))
        (local.set $n (i32.sub (local.get $n) (i32.const 1)))
        (br $next)))
    (global.set $dl (local.get $head)))
  ;; forward sum * 1000 + backward sum, and whether back ends at head
  (func (export "walk-dl") (result i64 i32)
    (local $p (ref null $dl)) (local $last (ref null $dl))
    (local $f i64) (local $b i64)
    (local.set $p (global.get $dl))
    (block $done
      (loop $next
        (br_if $done (ref.is_null (local.get $p)))
        (local.set $f (i64.add (local.get $f)
          (i64.extend_i32_u (struct.get $dl $v (local.get $p)))))
        (local.set $last (local.get $p))
        (local.set $p (struct.get $dl $next (local.get $p)))
        (br $next)))
    (local.set $p (local.get $last))
    (block $done
      (loop $next
        (local.set $b (i64.add (local.get $b)
          (i64.extend_i32_u (struct.get $dl $v (local.get $p)))))
        (br_if $done (ref.is_null (struct.get $dl $prev (local.get $p))))
        (local.set $p (struct.get $dl $prev (local.get $p)))
        (br $next)))
    (i64.add (i64.mul (local.get $f) (i64.const 1000)) (local.get $b))
    (ref.eq (local.get $p) (global.get $dl)))

  ;; A node whose next is itself
  (func (export "make-self")
    (local $n (ref $node))
    (local.set $n (struct.new $node (i32.const 77) (ref.null $node)))
    (struct.set $node $next (local.get $n) (local.get $n))
    (global.set $self (local.get $n)))
  (func (export "self") (result i32 i32)
    (struct.get $node $v
      (struct.get $node $next (struct.get $node $next (global.get $self))))
    (ref.eq (global.get $self) (struct.get $node $next (global.get $self))))

  ;; $a <-> $b, a cycle through two types of one rec group
  (func (export "make-ab")
    (local $x (ref $a)) (local $y (ref $b))
    (local.set $x (struct.new $a (i32.const 5) (ref.null $b)))
    (local.set $y (struct.new $b (i64.const 6) (local.get $x)))
    (struct.set $a $b (local.get $x) (local.get $y))
    (global.set $a (local.get $x)))
  (func (export "ab") (result i64 i32)
    (local $x (ref null $a))
    (local.set $x (struct.get $b $a (struct.get $a $b (global.get $a))))
    (i64.add (i64.extend_i32_u (struct.get $a $v (local.get $x)))
             (struct.get $b $w (struct.get $a $b (local.get $x))))
    (ref.eq (local.get $x) (global.get $a)))
  ;; mutate through the cycle, both ways
  (func (export "bump-ab")
    (struct.set $a $v (global.get $a)
      (i32.add (struct.get $a $v (global.get $a)) (i32.const 1)))
    (struct.set $b $w (struct.get $a $b (global.get $a))
      (i64.add (struct.get $b $w (struct.get $a $b (global.get $a)))
               (i64.const 10))))

  ;; An array of anyref whose element 0 is itself, element 1 the ring,
  ;; element 2 an i31 and element 3 a fresh $a holding the array's ring
  (func (export "make-arr")
    (local $x (ref $box))
    (local.set $x (array.new $box (ref.null any) (i32.const 4)))
    (array.set $box (local.get $x) (i32.const 0) (local.get $x))
    (array.set $box (local.get $x) (i32.const 1) (global.get $ring))
    (array.set $box (local.get $x) (i32.const 2) (ref.i31 (i32.const -9)))
    (array.set $box (local.get $x) (i32.const 3)
      (struct.new $a (i32.const 8) (ref.null $b)))
    (global.set $arr (local.get $x)))
  (func (export "arr") (result i32 i32 i32 i32)
    (local $x (ref null $box))
    (local.set $x
      (ref.cast (ref $box) (array.get $box (global.get $arr) (i32.const 0))))
    (ref.eq (local.get $x) (global.get $arr))
    (ref.eq (ref.cast eqref (array.get $box (local.get $x) (i32.const 1)))
            (global.get $ring))
    (i31.get_s (ref.cast (ref i31)
      (array.get $box (local.get $x) (i32.const 2))))
    (struct.get $a $v (ref.cast (ref $a)
      (array.get $box (local.get $x) (i32.const 3)))))

  ;; Drop everything but the array, which keeps the ring alive
  (func (export "drop-globals")
    (global.set $ring (ref.null $node))
    (global.set $ring2 (ref.null $node))
    (global.set $dl (ref.null $dl))
    (global.set $self (ref.null $node))
    (global.set $a (ref.null $a)))
  ;; The ring through the array, k steps
  (func (export "arr-around") (param $k i32) (result i64)
    (call $around
      (ref.cast (ref null $node) (array.get $box (global.get $arr)
                                                 (i32.const 1)))
      (local.get $k)))
)

(assert_return (invoke "make-ring" (i32.const 1000)))
(assert_return (invoke "make-dl" (i32.const 500)))
(assert_return (invoke "make-self"))
(assert_return (invoke "make-ab"))
(assert_return (invoke "make-arr"))
;; 400 dead rings of 50 nodes, 16 bytes each: 320,000 bytes of cycles
(assert_return (invoke "churn" (i32.const 400) (i32.const 50)))
;; ring: 1 -> 1000 -> 999 -> ...; 1000 steps visit each value once
(assert_return (invoke "around" (i32.const 1000)) (i64.const 500500))
;; 3 steps: 1 + 1000 + 999
(assert_return (invoke "around" (i32.const 3)) (i64.const 2000))
(assert_return (invoke "ring-closes" (i32.const 1000)) (i32.const 1))
(assert_return (invoke "ring-closes" (i32.const 999)) (i32.const 0))
;; 125250 forward and back
(assert_return (invoke "walk-dl") (i64.const 125375250) (i32.const 1))
(assert_return (invoke "self") (i32.const 77) (i32.const 1))
(assert_return (invoke "ab") (i64.const 11) (i32.const 1))
(assert_return (invoke "bump-ab"))
(assert_return (invoke "churn" (i32.const 200) (i32.const 100)))
(assert_return (invoke "ab") (i64.const 22) (i32.const 1))
(assert_return (invoke "arr") (i32.const 1) (i32.const 1) (i32.const -9)
                              (i32.const 8))
(assert_return (invoke "drop-globals"))
(assert_return (invoke "churn" (i32.const 400) (i32.const 50)))
(assert_return (invoke "arr") (i32.const 1) (i32.const 0) (i32.const -9)
                              (i32.const 8))
(assert_return (invoke "arr-around" (i32.const 2000)) (i64.const 1001000))
(assert_trap (invoke "around" (i32.const 1)) "null structure reference")
