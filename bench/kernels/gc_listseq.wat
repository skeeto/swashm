;; gc_listseq (M11, design §11.8's benchmarks): a list of L structs
;; linked in allocation order, walked n times; each pass hashes every
;; node's value in order. Hand-written; gc_listseq_lin.wat is its
;; linear-memory twin, gc_listseq.c its native reference.
;;
;; This is free and unencumbered software released into the public domain.
(module
  (type $node (struct (field $val i32) (field $next (mut (ref null $node)))))

  (func (export "run") (param $n i32) (result i32)
    (local $i i32) (local $k i32) (local $s i32) (local $acc i32)
    (local $head (ref null $node)) (local $tail (ref null $node))
    (local $p (ref null $node))
    (local.set $head (struct.new $node (i32.const 0) (ref.null $node)))
    (local.set $tail (local.get $head))
    (local.set $i (i32.const 1))
    (loop $build
      (local.set $p (struct.new $node
                      (i32.mul (local.get $i) (i32.const 0x9e3779b1))
                      (ref.null $node)))
      (struct.set $node $next (local.get $tail) (local.get $p))
      (local.set $tail (local.get $p))
      (br_if $build (i32.lt_s (local.tee $i (i32.add (local.get $i)
                                                     (i32.const 1)))
                              (i32.const 10000))))
    (block $done
      (br_if $done (i32.le_s (local.get $n) (i32.const 0)))
      (loop $pass
        (local.set $s (i32.const 0))
        (local.set $p (local.get $head))
        (loop $walk
          (local.set $s (i32.add (i32.mul (local.get $s) (i32.const 31))
                                 (i32.xor (struct.get $node $val (local.get $p))
                                          (local.get $k))))
          (br_if $walk (i32.eqz (ref.is_null
            (local.tee $p (struct.get $node $next (local.get $p)))))))
        (local.set $acc (i32.add (i32.mul (local.get $acc) (i32.const 31))
                                 (local.get $s)))
        (br_if $pass (i32.lt_s (local.tee $k (i32.add (local.get $k)
                                                      (i32.const 1)))
                               (local.get $n)))))
    (local.get $acc)))
