;; gc_listperm_lin (M11, design §11.8's benchmarks): gc_listperm.wat's
;; linear-memory twin: node i at 65536 + 8i (value, next offset), the
;; array of node offsets at 1024 + 4i, shuffled and linked the same
;; way, then walked n times. Hand-written; gc_listperm.c is the native
;; reference.
;;
;; This is free and unencumbered software released into the public domain.
(module
  (memory 3)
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
    (local $acc i32) (local $p i32) (local $t i32)
    (loop $build
      (local.set $p (i32.add (i32.const 65536)
                             (i32.shl (local.get $i) (i32.const 3))))
      (i32.store (local.get $p)
                 (i32.mul (local.get $i) (i32.const 0x9e3779b1)))
      (i32.store offset=4 (local.get $p) (i32.const 0))
      (i32.store offset=1024 (i32.shl (local.get $i) (i32.const 2))
                 (local.get $p))
      (br_if $build (i32.lt_s (local.tee $i (i32.add (local.get $i)
                                                     (i32.const 1)))
                              (i32.const 10000))))
    (local.set $i (i32.const 9999))
    (loop $shuffle
      (local.set $j (i32.rem_u (call $rng)
                               (i32.add (local.get $i) (i32.const 1))))
      (local.set $t (i32.load offset=1024
                      (i32.shl (local.get $i) (i32.const 2))))
      (i32.store offset=1024 (i32.shl (local.get $i) (i32.const 2))
                 (i32.load offset=1024
                   (i32.shl (local.get $j) (i32.const 2))))
      (i32.store offset=1024 (i32.shl (local.get $j) (i32.const 2))
                 (local.get $t))
      (br_if $shuffle (i32.gt_s (local.tee $i (i32.sub (local.get $i)
                                                       (i32.const 1)))
                                (i32.const 0))))
    (local.set $i (i32.const 0))
    (loop $link
      (i32.store offset=4
        (i32.load offset=1024 (i32.shl (local.get $i) (i32.const 2)))
        (i32.load offset=1028 (i32.shl (local.get $i) (i32.const 2))))
      (br_if $link (i32.lt_s (local.tee $i (i32.add (local.get $i)
                                                    (i32.const 1)))
                             (i32.const 9999))))
    (local.set $p (i32.load offset=1024 (i32.const 0)))
    (block $done
      (br_if $done (i32.le_s (local.get $n) (i32.const 0)))
      (loop $pass
        (local.set $s (i32.const 0))
        (local.set $t (local.get $p))
        (loop $walk
          (local.set $s (i32.add (i32.mul (local.get $s) (i32.const 31))
                                 (i32.xor (i32.load (local.get $t))
                                          (local.get $k))))
          (br_if $walk (local.tee $t (i32.load offset=4 (local.get $t)))))
        (local.set $acc (i32.add (i32.mul (local.get $acc) (i32.const 31))
                                 (local.get $s)))
        (br_if $pass (i32.lt_s (local.tee $k (i32.add (local.get $k)
                                                      (i32.const 1)))
                               (local.get $n)))))
    (local.get $acc)))
