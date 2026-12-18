;; deep.wast: deep and long GC structures across collections
;;
;; runner: --level 3.0
;;
;; Lists of thousands of nodes and binary trees thousands of nodes deep
;; in total, built while earlier garbage dies, so that collections run
;; (a list of 5000 nodes is 80,000 bytes, past the first threshold of
;; 64 KiB) and move live objects behind dead ones; then each structure
;; is walked and checked against a closed form. Recursion holds the
;; structures in locals and operands of many frames at once, so the
;; collector's roots are frames deep in the stack. The sizes keep the
;; stress mode (every allocation collects) and --chunk 1 to seconds.
;;
;; This is free and unencumbered software released into the public domain.

(module
  (type $node (struct (field $v i32) (field $next (ref null $node))))
  (type $tree (struct (field $l (ref null $tree)) (field $r (ref null $tree))
                      (field $v i32)))
  (type $pair (struct (field $a i64) (field $b f64) (field $n anyref)))

  (global $keep (mut (ref null $node)) (ref.null $node))

  ;; A list of n nodes, values 1..n from the head; garbage every third
  ;; node, a $pair that dies at once
  (func $list (param $n i32) (result (ref null $node))
    (local $l (ref null $node)) (local $i i32)
    (local.set $i (local.get $n))
    (block $done
      (loop $next
        (br_if $done (i32.eqz (local.get $i)))
        (if (i32.eqz (i32.rem_u (local.get $i) (i32.const 3)))
          (then (drop (struct.new $pair (i64.extend_i32_u (local.get $i))
                                        (f64.const 0.5)
                                        (local.get $l)))))
        (local.set $l (struct.new $node (local.get $i) (local.get $l)))
        (local.set $i (i32.sub (local.get $i) (i32.const 1)))
        (br $next)))
    (local.get $l))

  ;; The sum of a list's values, and its length times 2^20
  (func $walk (param $l (ref null $node)) (result i64)
    (local $s i64)
    (block $done
      (loop $next
        (br_if $done (ref.is_null (local.get $l)))
        (local.set $s (i64.add (local.get $s)
          (i64.add (i64.const 0x100000)
                   (i64.extend_i32_u (struct.get $node $v (local.get $l))))))
        (local.set $l (struct.get $node $next (local.get $l)))
        (br $next)))
    (local.get $s))

  (func (export "list") (param $n i32) (result i64)
    (call $walk (call $list (local.get $n))))

  ;; Build k lists of n, keeping only the last, then walk it
  (func (export "churn") (param $k i32) (param $n i32) (result i64)
    (local $l (ref null $node))
    (block $done
      (loop $next
        (br_if $done (i32.eqz (local.get $k)))
        (local.set $l (call $list (local.get $n)))
        (local.set $k (i32.sub (local.get $k) (i32.const 1)))
        (br $next)))
    (call $walk (local.get $l)))

  ;; Keep a list in a global across commands, so collections in later
  ;; calls must keep and move it
  (func (export "keep") (param $n i32)
    (global.set $keep (call $list (local.get $n))))
  (func (export "kept") (result i64)
    (call $walk (global.get $keep)))

  ;; A complete tree of depth d (2^(d+1) - 1 nodes), values counting in
  ;; preorder from v: each subtree is built while its sibling's result
  ;; waits in an operand
  (func $tree (param $d i32) (param $v i32) (result (ref $tree))
    (if (result (ref $tree)) (i32.eqz (local.get $d))
      (then (struct.new $tree (ref.null $tree) (ref.null $tree)
                              (local.get $v)))
      (else
        (struct.new $tree
          (call $tree (i32.sub (local.get $d) (i32.const 1))
                      (i32.add (local.get $v) (i32.const 1)))
          (call $tree (i32.sub (local.get $d) (i32.const 1))
                      (i32.add (local.get $v)
                               (i32.shl (i32.const 1) (local.get $d))))
          (local.get $v)))))

  ;; Nodes, the sum of values, and the depth, folded into an i64
  (func $count (param $t (ref null $tree)) (result i64)
    (if (result i64) (ref.is_null (local.get $t))
      (then (i64.const 0))
      (else
        (i64.add
          (i64.add (i64.const 0x100000000)
                   (i64.extend_i32_u (struct.get $tree $v (local.get $t))))
          (i64.add (call $count (struct.get $tree $l (local.get $t)))
                   (call $count (struct.get $tree $r (local.get $t))))))))

  (func (export "tree") (param $d i32) (result i64)
    (call $count (call $tree (local.get $d) (i32.const 0))))

  ;; k trees of depth d, each built while the previous one is live in a
  ;; local, then both counted
  (func (export "trees") (param $k i32) (param $d i32) (result i64)
    (local $a (ref null $tree)) (local $b (ref null $tree))
    (block $done
      (loop $next
        (br_if $done (i32.eqz (local.get $k)))
        (local.set $a (local.get $b))
        (local.set $b (call $tree (local.get $d) (local.get $k)))
        (local.set $k (i32.sub (local.get $k) (i32.const 1)))
        (br $next)))
    (i64.add (call $count (local.get $a)) (call $count (local.get $b))))

  ;; A chain d frames deep, each frame holding its own node in a local
  ;; across the call below it, which allocates; on the way back up each
  ;; frame checks its node and links the result
  (func $hold (param $d i32) (result (ref null $node))
    (local $mine (ref $node))
    (local.set $mine (struct.new $node (local.get $d) (ref.null $node)))
    (if (i32.eqz (local.get $d))
      (then (return (local.get $mine))))
    (drop (call $list (i32.const 40)))
    (struct.new $node
      (i32.add (struct.get $node $v (local.get $mine)) (i32.const 1000))
      (call $hold (i32.sub (local.get $d) (i32.const 1)))))
  (func (export "hold") (param $d i32) (result i64)
    (call $walk (call $hold (local.get $d))))
)

;; 5000 nodes: sum 1..5000 = 12502500, length 5000 << 20
(assert_return (invoke "list" (i32.const 5000))
               (i64.const 5255382500))
(assert_return (invoke "list" (i32.const 0)) (i64.const 0))
(assert_return (invoke "list" (i32.const 1)) (i64.const 1048577))
;; 20 lists of 2000, about 1 MB of garbage: 2001000 + 2000 << 20
(assert_return (invoke "churn" (i32.const 20) (i32.const 2000))
               (i64.const 2099153000))
(assert_return (invoke "keep" (i32.const 3000)))
;; 3000: 4501500 + 3000 << 20 = 3150229500
(assert_return (invoke "churn" (i32.const 10) (i32.const 1000))
               (i64.const 1049076500))
(assert_return (invoke "kept") (i64.const 3150229500))
(assert_return (invoke "keep" (i32.const 10)))
(assert_return (invoke "churn" (i32.const 10) (i32.const 1000))
               (i64.const 1049076500))
(assert_return (invoke "kept") (i64.const 10485815))

;; Depth 12: 8191 nodes, values 0..8190 each once (preorder numbering),
;; sum 33542145, plus 8191 << 32
(assert_return (invoke "tree" (i32.const 12)) (i64.const 35180110663681))
(assert_return (invoke "tree" (i32.const 0)) (i64.const 4294967296))
;; Three trees of depth 9 (1023 nodes), the last two counted: values
;; v..v+1022 for v = 1 and 2 (built in the order 3, 2, 1)
(assert_return (invoke "trees" (i32.const 3) (i32.const 9))
               (i64.const 8787504136191))
;; 200 frames: frame d links 1000 + d, values 1001..1200, then 0
(assert_return (invoke "hold" (i32.const 200)) (i64.const 210983876))
