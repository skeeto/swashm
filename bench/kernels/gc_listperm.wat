;; gc_listperm (M11, design §11.8's benchmarks): L structs allocated in
;; order into an array of references, the array shuffled (Fisher-Yates
;; on xorshift32, common.h's rng), the nodes linked in its order, then
;; the list walked n times as gc_listseq's is, jumping about the heap.
;; Hand-written; gc_listperm_lin.wat is its linear-memory twin,
;; gc_listperm.c its native reference.
;;
;; This is free and unencumbered software released into the public domain.
(module
  (type $node (struct (field $val i32) (field $next (mut (ref null $node)))))
  (type $nodes (array (mut (ref null $node))))
  (global $rng (mut i32) (i32.const 0x12345678))

  (func $rng (result i32)
    (local $x i32)
    (local.set $x (global.get $rng))
    (local.set $x (i32.xor (local.get $x)
                           (i32.shl (local.get $x) (i32.const 13))))
    (local.set $x (i32.xor (local.get $x)
                           (i32.shr_u (local.get $x) (i32.const 17))))
    (local.set $x (i32.xor (local.get $x)
                           (i32.shl (local.get $x) (i32.const 5))))
    (global.set $rng (local.get $x))
    (local.get $x))

  (func (export "run") (param $n i32) (result i32)
    (local $i i32) (local $j i32) (local $k i32) (local $s i32)
    (local $acc i32) (local $arr (ref null $nodes))
    (local $p (ref null $node)) (local $t (ref null $node))
    (local.set $arr (array.new_default $nodes (i32.const 10000)))
    (loop $build
      (array.set $nodes (local.get $arr) (local.get $i)
        (struct.new $node (i32.mul (local.get $i) (i32.const 0x9e3779b1))
                          (ref.null $node)))
      (br_if $build (i32.lt_s (local.tee $i (i32.add (local.get $i)
                                                     (i32.const 1)))
                              (i32.const 10000))))
    (local.set $i (i32.const 9999))
    (loop $shuffle
      (local.set $j (i32.rem_u (call $rng)
                               (i32.add (local.get $i) (i32.const 1))))
      (local.set $t (array.get $nodes (local.get $arr) (local.get $i)))
      (array.set $nodes (local.get $arr) (local.get $i)
                 (array.get $nodes (local.get $arr) (local.get $j)))
      (array.set $nodes (local.get $arr) (local.get $j) (local.get $t))
      (br_if $shuffle (i32.gt_s (local.tee $i (i32.sub (local.get $i)
                                                       (i32.const 1)))
                                (i32.const 0))))
    (local.set $i (i32.const 0))
    (loop $link
      (struct.set $node $next
        (array.get $nodes (local.get $arr) (local.get $i))
        (array.get $nodes (local.get $arr)
                   (i32.add (local.get $i) (i32.const 1))))
      (br_if $link (i32.lt_s (local.tee $i (i32.add (local.get $i)
                                                    (i32.const 1)))
                             (i32.const 9999))))
    (local.set $p (array.get $nodes (local.get $arr) (i32.const 0)))
    (local.set $arr (ref.null $nodes))
    (block $done
      (br_if $done (i32.le_s (local.get $n) (i32.const 0)))
      (loop $pass
        (local.set $s (i32.const 0))
        (local.set $t (local.get $p))
        (loop $walk
          (local.set $s (i32.add (i32.mul (local.get $s) (i32.const 31))
                                 (i32.xor (struct.get $node $val (local.get $t))
                                          (local.get $k))))
          (br_if $walk (i32.eqz (ref.is_null
            (local.tee $t (struct.get $node $next (local.get $t)))))))
        (local.set $acc (i32.add (i32.mul (local.get $acc) (i32.const 31))
                                 (local.get $s)))
        (br_if $pass (i32.lt_s (local.tee $k (i32.add (local.get $k)
                                                      (i32.const 1)))
                               (local.get $n)))))
    (local.get $acc)))
