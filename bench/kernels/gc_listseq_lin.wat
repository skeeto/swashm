;; gc_listseq_lin (M11, design §11.8's benchmarks): gc_listseq.wat's
;; linear-memory twin, the same work on offsets in a memory: node i at
;; 1024 + 8i, its value at +0 and the next node's offset (0 for none)
;; at +4. Hand-written; gc_listseq.c is the native reference.
;;
;; This is free and unencumbered software released into the public domain.
(module
  (memory 2)

  (func (export "run") (param $n i32) (result i32)
    (local $i i32) (local $k i32) (local $s i32) (local $acc i32)
    (local $p i32)
    (loop $build
      (local.set $p (i32.add (i32.const 1024)
                             (i32.shl (local.get $i) (i32.const 3))))
      (i32.store (local.get $p)
                 (i32.mul (local.get $i) (i32.const 0x9e3779b1)))
      (i32.store offset=4 (local.get $p)
                 (select (i32.add (local.get $p) (i32.const 8))
                         (i32.const 0)
                         (i32.lt_s (local.get $i) (i32.const 9999))))
      (br_if $build (i32.lt_s (local.tee $i (i32.add (local.get $i)
                                                     (i32.const 1)))
                              (i32.const 10000))))
    (block $done
      (br_if $done (i32.le_s (local.get $n) (i32.const 0)))
      (loop $pass
        (local.set $s (i32.const 0))
        (local.set $p (i32.const 1024))
        (loop $walk
          (local.set $s (i32.add (i32.mul (local.get $s) (i32.const 31))
                                 (i32.xor (i32.load (local.get $p))
                                          (local.get $k))))
          (br_if $walk (local.tee $p (i32.load offset=4 (local.get $p)))))
        (local.set $acc (i32.add (i32.mul (local.get $acc) (i32.const 31))
                                 (local.get $s)))
        (br_if $pass (i32.lt_s (local.tee $k (i32.add (local.get $k)
                                                      (i32.const 1)))
                               (local.get $n)))))
    (local.get $acc)))
