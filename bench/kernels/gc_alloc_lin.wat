;; gc_alloc_lin (M11, design §11.8's benchmarks): gc_alloc.wat's
;; linear-memory twin: objects of two i32 fields from a pool of 8192 at
;; 1024, used round robin, the ring of 16 offsets (0 for none) at 0.
;; Hand-written; gc_alloc.c is the native reference.
;;
;; This is free and unencumbered software released into the public domain.
(module
  (memory 2)

  (func (export "run") (param $n i32) (result i32)
    (local $i i32) (local $acc i32) (local $o i32) (local $q i32)
    (block $done
      (br_if $done (i32.le_s (local.get $n) (i32.const 0)))
      (loop $round
        (local.set $o (i32.add (i32.const 1024)
                               (i32.shl (i32.and (local.get $i)
                                                 (i32.const 8191))
                                        (i32.const 3))))
        (i32.store (local.get $o) (local.get $i))
        (i32.store offset=4 (local.get $o) (local.get $acc))
        (i32.store (i32.shl (i32.and (local.get $i) (i32.const 15))
                            (i32.const 2))
                   (local.get $o))
        (local.set $q (i32.load
                        (i32.shl (i32.and (i32.mul (local.get $i)
                                                   (i32.const 7))
                                          (i32.const 15))
                                 (i32.const 2))))
        (local.set $acc
          (i32.add (i32.add (i32.mul (local.get $acc) (i32.const 31))
                            (i32.load (local.get $o)))
                   (if (result i32) (i32.eqz (local.get $q))
                     (then (i32.const 0))
                     (else (i32.load offset=4 (local.get $q))))))
        (br_if $round (i32.lt_s (local.tee $i (i32.add (local.get $i)
                                                       (i32.const 1)))
                                (local.get $n)))))
    (local.get $acc)))
