;; gc_array (M11, design §11.8's benchmarks): i32 and f64 arrays. Two
;; i32 arrays a and b and an f64 array f of L elements; each of n
;; rounds fills a with the round number (array.fill), updates it
;; element by element (array.get, array.set), copies its upper half to
;; b's lower half (array.copy) and folds b into f; the checksum samples
;; b and f each round. Hand-written; gc_array_lin.wat is its
;; linear-memory twin, gc_array.c its native reference.
;;
;; This is free and unencumbered software released into the public domain.
(module
  (type $ai (array (mut i32)))
  (type $af (array (mut f64)))

  (func (export "run") (param $n i32) (result i32)
    (local $j i32) (local $k i32) (local $acc i32)
    (local $a (ref $ai)) (local $b (ref $ai)) (local $f (ref $af))
    (local.set $a (array.new_default $ai (i32.const 4096)))
    (local.set $b (array.new_default $ai (i32.const 4096)))
    (local.set $f (array.new_default $af (i32.const 4096)))
    (block $done
      (br_if $done (i32.le_s (local.get $n) (i32.const 0)))
      (loop $round
        (array.fill $ai (local.get $a) (i32.const 0) (local.get $k)
                    (i32.const 4096))
        (local.set $j (i32.const 0))
        (loop $update
          (array.set $ai (local.get $a) (local.get $j)
            (i32.add (i32.mul (array.get $ai (local.get $a) (local.get $j))
                              (i32.const 3))
                     (local.get $j)))
          (br_if $update (i32.lt_s (local.tee $j (i32.add (local.get $j)
                                                          (i32.const 1)))
                                   (i32.const 4096))))
        (array.copy $ai $ai (local.get $b) (i32.const 0)
                    (local.get $a) (i32.const 2048) (i32.const 2048))
        (local.set $j (i32.const 0))
        (loop $fold
          (array.set $af (local.get $f) (local.get $j)
            (f64.add (f64.mul (array.get $af (local.get $f) (local.get $j))
                              (f64.const 0.5))
                     (f64.convert_i32_u
                       (i32.and (array.get $ai (local.get $b) (local.get $j))
                                (i32.const 0xffff)))))
          (br_if $fold (i32.lt_s (local.tee $j (i32.add (local.get $j)
                                                        (i32.const 1)))
                                 (i32.const 4096))))
        (local.set $acc
          (i32.add (i32.add (i32.mul (local.get $acc) (i32.const 31))
                            (array.get $ai (local.get $b)
                              (i32.and (local.get $k) (i32.const 4095))))
                   (i32.trunc_f64_s
                     (array.get $af (local.get $f)
                       (i32.and (i32.mul (local.get $k) (i32.const 7))
                                (i32.const 4095))))))
        (br_if $round (i32.lt_s (local.tee $k (i32.add (local.get $k)
                                                       (i32.const 1)))
                                (local.get $n)))))
    (local.get $acc)))
