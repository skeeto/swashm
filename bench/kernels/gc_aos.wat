;; gc_aos (M11, design §11.8's benchmarks): an array of L references to
;; mutable structs (position f64, velocity f64, hits i32), stepped n
;; times: each step moves every record by its velocity and reverses it
;; at the walls, 0 and 1000, counting the hit; values are multiples of
;; 0.25, so every sum is exact. Hand-written; gc_aos_lin.wat is its
;; linear-memory twin, gc_aos.c its native reference.
;;
;; This is free and unencumbered software released into the public domain.
(module
  (type $p (struct (field $x (mut f64)) (field $v (mut f64))
                   (field $hits (mut i32))))
  (type $ps (array (mut (ref null $p))))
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
    (local $i i32) (local $k i32) (local $acc i32)
    (local $ps (ref null $ps)) (local $p (ref null $p)) (local $x f64)
    (local.set $ps (array.new_default $ps (i32.const 1000)))
    (loop $init
      (array.set $ps (local.get $ps) (local.get $i)
        (struct.new $p
          (f64.convert_i32_u (i32.rem_u (call $rng) (i32.const 1000)))
          (f64.mul (f64.convert_i32_s
                     (i32.sub (i32.rem_u (call $rng) (i32.const 21))
                              (i32.const 10)))
                   (f64.const 0.25))
          (i32.const 0)))
      (br_if $init (i32.lt_s (local.tee $i (i32.add (local.get $i)
                                                    (i32.const 1)))
                             (i32.const 1000))))
    (block $done
      (br_if $done (i32.le_s (local.get $n) (i32.const 0)))
      (loop $step
        (local.set $i (i32.const 0))
        (loop $each
          (local.set $p (array.get $ps (local.get $ps) (local.get $i)))
          (local.set $x (f64.add (struct.get $p $x (local.get $p))
                                 (struct.get $p $v (local.get $p))))
          (if (i32.or (f64.lt (local.get $x) (f64.const 0))
                      (f64.gt (local.get $x) (f64.const 1000)))
            (then
              (struct.set $p $v (local.get $p)
                          (f64.neg (struct.get $p $v (local.get $p))))
              (struct.set $p $hits (local.get $p)
                          (i32.add (struct.get $p $hits (local.get $p))
                                   (i32.const 1)))))
          (struct.set $p $x (local.get $p) (local.get $x))
          (br_if $each (i32.lt_s (local.tee $i (i32.add (local.get $i)
                                                        (i32.const 1)))
                                 (i32.const 1000))))
        (br_if $step (i32.lt_s (local.tee $k (i32.add (local.get $k)
                                                      (i32.const 1)))
                               (local.get $n)))))
    (local.set $i (i32.const 0))
    (loop $sum
      (local.set $p (array.get $ps (local.get $ps) (local.get $i)))
      (local.set $acc
        (i32.add (i32.add (i32.mul (local.get $acc) (i32.const 31))
                          (i32.mul (struct.get $p $hits (local.get $p))
                                   (i32.const 7)))
                 (i32.trunc_f64_s (struct.get $p $x (local.get $p)))))
      (br_if $sum (i32.lt_s (local.tee $i (i32.add (local.get $i)
                                                   (i32.const 1)))
                            (i32.const 1000))))
    (local.get $acc)))
