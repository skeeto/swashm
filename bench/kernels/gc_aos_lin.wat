;; gc_aos_lin (M11, design §11.8's benchmarks): gc_aos.wat's
;; linear-memory twin: the array of record offsets at 1024 + 4i, record
;; i at 8192 + 24i (position f64 at +0, velocity f64 at +8, hits i32 at
;; +16), stepped the same way through the offsets. Hand-written;
;; gc_aos.c is the native reference.
;;
;; This is free and unencumbered software released into the public domain.
(module
  (memory 1)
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
    (local $i i32) (local $k i32) (local $acc i32) (local $p i32)
    (local $x f64)
    (loop $init
      (local.set $p (i32.add (i32.const 8192)
                             (i32.mul (local.get $i) (i32.const 24))))
      (i32.store offset=1024 (i32.shl (local.get $i) (i32.const 2))
                 (local.get $p))
      (f64.store (local.get $p)
        (f64.convert_i32_u (i32.rem_u (call $rng) (i32.const 1000))))
      (f64.store offset=8 (local.get $p)
        (f64.mul (f64.convert_i32_s
                   (i32.sub (i32.rem_u (call $rng) (i32.const 21))
                            (i32.const 10)))
                 (f64.const 0.25)))
      (i32.store offset=16 (local.get $p) (i32.const 0))
      (br_if $init (i32.lt_s (local.tee $i (i32.add (local.get $i)
                                                    (i32.const 1)))
                             (i32.const 1000))))
    (block $done
      (br_if $done (i32.le_s (local.get $n) (i32.const 0)))
      (loop $step
        (local.set $i (i32.const 0))
        (loop $each
          (local.set $p (i32.load offset=1024
                          (i32.shl (local.get $i) (i32.const 2))))
          (local.set $x (f64.add (f64.load (local.get $p))
                                 (f64.load offset=8 (local.get $p))))
          (if (i32.or (f64.lt (local.get $x) (f64.const 0))
                      (f64.gt (local.get $x) (f64.const 1000)))
            (then
              (f64.store offset=8 (local.get $p)
                         (f64.neg (f64.load offset=8 (local.get $p))))
              (i32.store offset=16 (local.get $p)
                         (i32.add (i32.load offset=16 (local.get $p))
                                  (i32.const 1)))))
          (f64.store (local.get $p) (local.get $x))
          (br_if $each (i32.lt_s (local.tee $i (i32.add (local.get $i)
                                                        (i32.const 1)))
                                 (i32.const 1000))))
        (br_if $step (i32.lt_s (local.tee $k (i32.add (local.get $k)
                                                      (i32.const 1)))
                               (local.get $n)))))
    (local.set $i (i32.const 0))
    (loop $sum
      (local.set $p (i32.load offset=1024
                      (i32.shl (local.get $i) (i32.const 2))))
      (local.set $acc
        (i32.add (i32.add (i32.mul (local.get $acc) (i32.const 31))
                          (i32.mul (i32.load offset=16 (local.get $p))
                                   (i32.const 7)))
                 (i32.trunc_f64_s (f64.load (local.get $p)))))
      (br_if $sum (i32.lt_s (local.tee $i (i32.add (local.get $i)
                                                   (i32.const 1)))
                            (i32.const 1000))))
    (local.get $acc)))
