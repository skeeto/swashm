;; gc_array_lin (M11, design §11.8's benchmarks): gc_array.wat's
;; linear-memory twin: a at 0, b at 16384, f at 32768, each of 4096
;; elements; the fill a loop of stores (memory.fill stores bytes), the
;; copy a memory.copy. Hand-written; gc_array.c is the native
;; reference.
;;
;; This is free and unencumbered software released into the public domain.
(module
  (memory 2)

  (func (export "run") (param $n i32) (result i32)
    (local $j i32) (local $k i32) (local $acc i32) (local $o i32)
    (block $done
      (br_if $done (i32.le_s (local.get $n) (i32.const 0)))
      (loop $round
        (local.set $j (i32.const 0))
        (loop $fill
          (i32.store (i32.shl (local.get $j) (i32.const 2)) (local.get $k))
          (br_if $fill (i32.lt_s (local.tee $j (i32.add (local.get $j)
                                                        (i32.const 1)))
                                 (i32.const 4096))))
        (local.set $j (i32.const 0))
        (loop $update
          (local.set $o (i32.shl (local.get $j) (i32.const 2)))
          (i32.store (local.get $o)
            (i32.add (i32.mul (i32.load (local.get $o)) (i32.const 3))
                     (local.get $j)))
          (br_if $update (i32.lt_s (local.tee $j (i32.add (local.get $j)
                                                          (i32.const 1)))
                                   (i32.const 4096))))
        (memory.copy (i32.const 16384) (i32.const 8192) (i32.const 8192))
        (local.set $j (i32.const 0))
        (loop $fold
          (local.set $o (i32.shl (local.get $j) (i32.const 3)))
          (f64.store offset=32768 (local.get $o)
            (f64.add (f64.mul (f64.load offset=32768 (local.get $o))
                              (f64.const 0.5))
                     (f64.convert_i32_u
                       (i32.and (i32.load offset=16384
                                  (i32.shl (local.get $j) (i32.const 2)))
                                (i32.const 0xffff)))))
          (br_if $fold (i32.lt_s (local.tee $j (i32.add (local.get $j)
                                                        (i32.const 1)))
                                 (i32.const 4096))))
        (local.set $acc
          (i32.add (i32.add (i32.mul (local.get $acc) (i32.const 31))
                            (i32.load offset=16384
                              (i32.shl (i32.and (local.get $k)
                                                (i32.const 4095))
                                       (i32.const 2))))
                   (i32.trunc_f64_s
                     (f64.load offset=32768
                       (i32.shl (i32.and (i32.mul (local.get $k)
                                                  (i32.const 7))
                                         (i32.const 4095))
                                (i32.const 3))))))
        (br_if $round (i32.lt_s (local.tee $k (i32.add (local.get $k)
                                                       (i32.const 1)))
                                (local.get $n)))))
    (local.get $acc)))
